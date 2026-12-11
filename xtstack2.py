#!/usr/bin/env python3
"""Worst-case stack depth from a linked Xtensa ELF (plus optional ROM ELF).

Requirements
------------
Analysis ELF built with -g is recommended (enables the DWARF filter) but not
required.  The post-desync filter works without it.

Recommended analysis build:
    -Os -g -fstack-usage     (same -O level as release)

Frame sizes come from GCC's -fstack-usage .su files when present, otherwise
from `entry a1,N` immediates.  -g and -fstack-usage do not change code
generation, so the bound computed here is directly valid for the stripped
release binary at the same -O level.

  xtstack.py --elf build/bareiron.elf -r app_main \
             [--rom-elf esp32_rev0_rom.elf] [--indirect indirect.txt] \
             [--overhead 0] [--objdump ...] [--list-indirect] [--top 10] [--strict]

indirect.txt:
    handlePacket: cs_chat cs_useItemOn cs_playerAction
    I_to_B:                 # empty target list = declared to have none

Code/data filter
----------------
Two independent signals exclude an instruction from call-graph recording:

  1. DWARF: the address has no line info (addr2line returns ??).  Only
     applies when the ELF has -g.
  2. Objdump desync: the instruction appears after objdump emitted a
     .byte / (bad) marker in the same function.  Objdump's linear sweep
     has hit data (jump table, literal pool, alignment) and cannot be
     trusted again until the next function.  This catches the common
     Xtensa case where GCC emits a jump/return-value table inside .text
     with a single .loc spanning the whole range, so DWARF (1) says
     "code" but the bytes are data.

Post-desync instructions are not recorded as calls and do not increment
indirect counts.  The instructions are logged with --verbose-filter and
listed in --sites, so you can audit exactly what was skipped.

--strict exits non-zero if any reachable function has an unresolved
indirect call or if a recursive cycle is reachable.
"""
import argparse, os, re, shutil, subprocess, sys
from collections import deque, defaultdict

HDR    = re.compile(r'^([0-9a-f]+) <([^>]+)>:$')
INSN   = re.compile(r'^\s*([0-9a-f]+):\t(?:[0-9a-f]{2,8} ?)+\s*\t(\S+)\s*(.*)$')
TGT    = re.compile(r'^([0-9a-f]+)(?:\s*<([^>]+)>)?')
OFF    = re.compile(r'[+-]0x[0-9a-f]+$')
L32R   = re.compile(r'^(a\d+|sp),\s*[0-9a-f]+\s*(?:<[^>]*>)?\s*\(([0-9a-f]+)(?:\s*<([^>]+)>)?\)')
PSEUDO = re.compile(r'-0x[0-9a-f]+$')
BAD_OP = re.compile(r'^(?:\.(?:byte|2byte|4byte|word|long|short|half)|\(bad\))$')


class Fn:
    __slots__ = ("addr", "name", "frame", "approx", "frame_note", "calls",
                 "indirect", "src", "size", "sites", "desync", "desync_at",
                 "post_desync_skipped", "filtered", "skipped_sites")
    def __init__(self, addr, name, src):
        self.addr, self.name, self.src = addr, name, src
        self.frame, self.approx, self.frame_note = None, False, ""
        self.calls, self.indirect = [], 0
        self.size, self.sites = 0, []
        self.desync, self.desync_at = False, None
        self.post_desync_skipped, self.filtered = 0, 0
        self.skipped_sites = []       # callx sites that were excluded (for audit)


# ---------------------------------------------------------------- helpers ---

def _find_tool(objdump, suffix):
    if objdump:
        cand = os.path.join(os.path.dirname(objdump),
                            os.path.basename(objdump).replace("objdump", suffix))
        if os.path.isfile(cand):
            return cand
    return shutil.which(suffix)


def check_elf_has_debug(objdump, elf):
    readelf = _find_tool(objdump, "readelf")
    if readelf:
        try:
            r = subprocess.run([readelf, "-S", "-W", elf],
                               capture_output=True, text=True)
            if ".debug_line" in r.stdout:
                return True
        except (OSError, subprocess.SubprocessError):
            pass
    return False


def symbol_sizes(objdump, elf):
    nm = _find_tool(objdump, "nm") or shutil.which("nm")
    if not nm:
        return {}
    try:
        r = subprocess.run([nm, "-S", "--defined-only", elf],
                           capture_output=True, text=True)
    except OSError:
        return {}
    d = {}
    for l in r.stdout.splitlines():
        p = l.split()
        if len(p) == 4 and p[2] in "TtWw":
            d[int(p[0], 16)] = int(p[1], 16)
    return d


def parse_su_line(line):
    line = line.rstrip('\r\n')
    if not line or line.startswith('#'):
        return None
    parts = line.split('\t')
    if len(parts) < 2:
        return None
    try:
        size = int(parts[1].strip())
    except ValueError:
        return None
    qual = parts[2].strip() if len(parts) > 2 else ''
    name = parts[0].rsplit(':', 1)[-1].strip() if ':' in parts[0] else parts[0].strip()
    return (name, size, qual) if name else None


def load_su_map(elf, su_dir=None):
    root_dir = su_dir or os.path.dirname(os.path.abspath(elf))
    if not os.path.isdir(root_dir):
        return {}
    result = {}
    for root, _dirs, files in os.walk(root_dir):
        for f in files:
            if not f.endswith('.su'):
                continue
            try:
                with open(os.path.join(root, f)) as fh:
                    for line in fh:
                        parsed = parse_su_line(line)
                        if not parsed:
                            continue
                        name, size, qual = parsed
                        prev = result.get(name)
                        if prev is None or prev[0] < size:
                            result[name] = (size, qual)
            except OSError:
                continue
    return result


class CodeMap:
    """DWARF line-info oracle via addr2line.  Returns True if addr has line
       info, False if it does not (data/padding), True if unknown (so the
       desync filter remains the primary defense)."""
    BATCH = 200
    def __init__(self, elf, addr2line):
        self.elf, self.addr2line = elf, addr2line
        self.cache = {}
    def prefetch(self, addrs):
        if not self.addr2line:
            return
        todo = [a for a in addrs if a not in self.cache]
        for i in range(0, len(todo), self.BATCH):
            batch = todo[i:i + self.BATCH]
            args = [self.addr2line, "-e", self.elf, "-f", "-C"] + [hex(a) for a in batch]
            try:
                r = subprocess.run(args, capture_output=True, text=True)
            except (OSError, subprocess.SubprocessError):
                continue
            lines = r.stdout.splitlines()
            for j, a in enumerate(batch):
                fi, li = 2 * j, 2 * j + 1
                if li >= len(lines):
                    self.cache[a] = True
                    continue
                fn = lines[fi].strip()
                loc = lines[li].strip()
                self.cache[a] = not (fn == "??" or loc.startswith("??"))
    def is_code(self, addr):
        if addr not in self.cache:
            self.prefetch([addr])
        return self.cache.get(addr, True)


# ------------------------------------------------------------------- parse ---

def parse(objdump, elf, src, code_map, su_map, has_debug, keep_post_desync,
          verbose_filter):
    out = subprocess.run([objdump, "-d", "-w", elf],
                         capture_output=True, text=True, check=True).stdout
    sizes = symbol_sizes(objdump, elf)
    fns, raw = {}, defaultdict(list)
    cur = None
    for line in out.splitlines():
        m = HDR.match(line)
        if m:
            addr, name = int(m.group(1), 16), m.group(2)
            if PSEUDO.search(name) or OFF.search(name):
                cur = None
                continue
            cur = fns.setdefault(addr, Fn(addr, name, src))
            cur.size = sizes.get(addr, 0)
            continue
        if cur is None:
            continue
        m = INSN.match(line)
        if not m:
            continue
        iaddr = int(m.group(1), 16)
        if cur.size and iaddr >= cur.addr + cur.size:
            continue
        raw[cur.addr].append((iaddr, m.group(2), m.group(3), line))

    if has_debug and code_map is not None:
        all_addrs = [insn[0] for insns in raw.values() for insn in insns]
        code_map.prefetch(all_addrs)

    for f in fns.values():
        _process_fn(f, raw[f.addr],
                    code_map if has_debug else None,
                    su_map, keep_post_desync, verbose_filter)
    return fns


def _process_fn(f, insns, code_map, su_map, keep_post_desync, verbose_filter):
    # Frame size: prefer -fstack-usage, fall back to entry a1,N.
    if f.name in su_map:
        su_size, su_qual = su_map[f.name]
        f.frame = su_size
        f.frame_note = "su:" + (su_qual or "static")
        if "dynamic" in su_qual.lower():
            f.approx = True

    should_filter = bool(code_map is not None and insns and code_map.is_code(f.addr))
    if verbose_filter:
        tag = "DWARF filter ON" if should_filter else "DWARF filter OFF (no entry line info)"
        print(f"note: {f.name}@{f.addr:x}: {tag}", file=sys.stderr)

    regs = {}
    prev = deque(maxlen=5)
    desync = False

    for iaddr, op, args, line in insns:
        # Layer 1: DWARF says this address has no line info → it's data.
        if should_filter and not code_map.is_code(iaddr):
            f.filtered += 1
            if verbose_filter:
                print(f"  [dwarf-skip]    {iaddr:x}: {line.strip()}", file=sys.stderr)
            continue

        # Objdump emitted a .byte / (bad) at this offset: linear sweep is off.
        if BAD_OP.match(op):
            desync = True
            f.desync = True
            if f.desync_at is None:
                f.desync_at = iaddr
            regs.clear()
            prev.clear()
            if verbose_filter:
                print(f"  [desync]        {iaddr:x}: {line.strip()}", file=sys.stderr)
            continue

        # Layer 2: post-desync instructions are unreliable.  Do not let them
        # contribute to the call graph.  Record any callx we saw so --sites
        # can display it for audit, but do not count it.
        if desync and not keep_post_desync:
            f.post_desync_skipped += 1
            if op.startswith("callx"):
                f.skipped_sites.append(list(prev) + [line])
            if verbose_filter:
                print(f"  [desync-skip]   {iaddr:x}: {line.strip()}", file=sys.stderr)
            continue

        ctx = list(prev) + [line]
        prev.append(line)

        if op == "l32r":
            m2 = L32R.match(args)
            if m2:
                regs[m2.group(1)] = (int(m2.group(2), 16),
                                     (m2.group(3) or "").strip())
        elif args and not op.startswith("call"):
            regs.pop(args.split(",")[0].strip(), None)

        if op == "entry":
            n = args.split(",")[-1].strip()
            if f.frame is None:
                try:
                    f.frame = int(n, 0)
                    f.frame_note = "entry"
                except ValueError:
                    pass
        elif op in ("addi", "addmi") and f.frame is None:
            a = [x.strip() for x in args.split(",")]
            if len(a) == 3 and a[0] in ("a1", "sp") and a[1] in ("a1", "sp"):
                try:
                    v = int(a[2], 0)
                    if v < 0:
                        f.frame = -v
                        f.frame_note = "addi"
                        f.approx = True
                except ValueError:
                    pass
        elif op.startswith("call") and not op.startswith("callx"):
            t = TGT.match(args)
            if t:
                f.calls.append((int(t.group(1), 16),
                                OFF.sub("", t.group(2) or "")))
            regs = {}
        elif op.startswith("callx"):
            reg = args.strip()
            v = regs.get(reg)
            if v:
                f.calls.append((v[0], OFF.sub("", v[1])))
            else:
                f.indirect += 1
                f.sites.append(ctx)
            regs = {}
        elif op in ("j", "j.l"):
            t = TGT.match(args)
            if t:
                ta, tn = int(t.group(1), 16), t.group(2) or ""
                if ta != f.addr and not OFF.search(tn):
                    f.calls.append((ta, tn))


# -------------------------------------------------------------------- main ---

ap = argparse.ArgumentParser()
ap.add_argument("--elf", required=True)
ap.add_argument("--rom-elf", action="append", default=[])
ap.add_argument("--objdump")
ap.add_argument("-r", "--root", action="append", default=[])
ap.add_argument("--indirect")
ap.add_argument("--overhead", type=int, default=0)
ap.add_argument("--list-indirect", action="store_true")
ap.add_argument("--why", action="append", default=[])
ap.add_argument("--sites", action="append", default=[])
ap.add_argument("--cut", action="append", default=[])
ap.add_argument("--top", type=int, default=0)
ap.add_argument("--su-dir")
ap.add_argument("--strict", action="store_true")
ap.add_argument("--verbose-filter", action="store_true")
ap.add_argument("--keep-post-desync", action="store_true",
                help="do not exclude instructions after objdump desync (old behaviour)")
ap.add_argument("--print-su", action="store_true")
a = ap.parse_args()

CANDIDATES = ["xtensa-esp32s3-elf-objdump", "xtensa-esp32-elf-objdump",
              "xtensa-esp32s2-elf-objdump", "xtensa-esp-elf-objdump"]
if not a.objdump:
    a.objdump = os.environ.get("OBJDUMP") or next(
        (c for c in CANDIDATES if shutil.which(c)), None)
if not a.objdump or not shutil.which(a.objdump):
    sys.exit("objdump not found: " + (a.objdump or "none of " + ", ".join(CANDIDATES)))
print("using", shutil.which(a.objdump), file=sys.stderr)
if not os.path.isfile(a.elf):
    sys.exit(f"ELF not found: {a.elf}")

addr2line = _find_tool(a.objdump, "addr2line")
su_map = load_su_map(a.elf, a.su_dir)
if a.print_su:
    for name, (size, qual) in sorted(su_map.items()):
        print(f"  {size:6d}  {qual:12s}  {name}")
    sys.exit()

app_has_debug = check_elf_has_debug(a.objdump, a.elf)
if not app_has_debug:
    print("note: no .debug_line; DWARF filter disabled (post-desync filter still active)",
          file=sys.stderr)
    print("      rebuild with -g to also enable the DWARF layer", file=sys.stderr)
app_code_map = CodeMap(a.elf, addr2line) if app_has_debug and addr2line else None

fns = parse(a.objdump, a.elf, "app",
            app_code_map, su_map, app_has_debug,
            a.keep_post_desync, a.verbose_filter)

for rom in a.rom_elf:
    rom_has_debug = check_elf_has_debug(a.objdump, rom)
    rom_code_map = CodeMap(rom, addr2line) if rom_has_debug and addr2line else None
    for addr, f in parse(a.objdump, rom, "rom",
                         rom_code_map, {}, rom_has_debug,
                         a.keep_post_desync, False).items():
        if addr not in fns or (fns[addr].frame is None and not fns[addr].calls):
            fns[addr] = f

by_name = defaultdict(list)
for f in fns.values():
    by_name[f.name].append(f)

extra = {}
if a.indirect:
    if not os.path.isfile(a.indirect):
        sys.exit(f"indirect file not found: {a.indirect}")
    for ln in open(a.indirect):
        ln = ln.split("#")[0].strip()
        if ":" not in ln:
            continue
        k, v = ln.split(":", 1)
        k, targets = k.strip(), v.split()
        if not k:
            continue
        extra.setdefault(k, []).extend(targets)

cut = set(a.cut)


def succ(f):
    out, unres, seen = [], set(), set()
    def add(c):
        if c.addr in seen:
            return
        seen.add(c.addr)
        out.append(c)
    for ta, tn in f.calls:
        if tn in cut:
            continue
        c = fns.get(ta)
        if c is None and tn:
            cands = by_name.get(tn)
            if cands:
                c = cands[0]
        if c is None:
            unres.add(tn or hex(ta))
        elif c.name not in cut:
            add(c)
    for tn in extra.get(f.name, []):
        if tn in cut:
            continue
        cands = by_name.get(tn)
        if cands:
            add(cands[0])
        else:
            unres.add(tn + " (from --indirect)")
    return out, unres


def roots():
    r = []
    for n in (a.root or ["app_main"]):
        if by_name.get(n):
            r.append(by_name[n][0])
        else:
            close = [k for k in by_name if n.lower() in k.lower()][:5]
            msg = f" (did you mean: {', '.join(close)}?)" if close else ""
            print(f"root '{n}' not found{msg}", file=sys.stderr)
    return r


def reach(starts):
    pred, todo = {}, []
    for f in starts:
        pred[f.addr] = None
        todo.append(f)
    while todo:
        f = todo.pop(0)
        for c in succ(f)[0]:
            if c.addr not in pred:
                pred[c.addr] = f.addr
                todo.append(c)
    return pred


if a.sites:
    for name in a.sites:
        hits = by_name.get(name, [])
        if not hits:
            print(f"\n{name}: no such function", file=sys.stderr)
            continue
        for f in hits:
            print(f"\n{f.name} @ {f.addr:x}  (symbol size {f.size or 'unknown'}, "
                  f"{len(f.sites)} indirect site(s)):")
            for i, ctx in enumerate(f.sites, 1):
                print(f"  ---- site {i}/{len(f.sites)}")
                for l in ctx:
                    print("   ", l.strip())
            if f.desync:
                print(f"  ---- objdump desync at 0x{f.desync_at:x}: "
                      f"{f.post_desync_skipped} instruction(s) after that offset were excluded")
                for i, ctx in enumerate(f.skipped_sites, 1):
                    print(f"  ---- EXCLUDED post-desync callx #{i} (not counted):")
                    for l in ctx:
                        print("   ", l.strip())
    sys.exit()

if a.list_indirect:
    rts = roots()
    if not rts:
        sys.exit("no root functions; pass -r <name>")
    pred = reach(rts)
    print("reachable functions with indirect calls (callx*):")
    n = 0
    for f in sorted(fns.values(), key=lambda f: f.name):
        if f.indirect and f.name not in extra and f.addr in pred:
            n += 1
            print(f"  {f.name}  ({f.indirect} site(s), {f.src})")
    # Also report functions that *had* callx but were all excluded
    excl = [f for f in fns.values()
            if f.addr in pred and f.name not in extra
            and f.indirect == 0 and f.skipped_sites]
    if excl:
        print("  (all callx excluded as post-desync data; verify with --sites):")
        for f in sorted(excl, key=lambda f: f.name):
            print(f"    {f.name}  (desync@0x{f.desync_at:x}, "
                  f"{len(f.skipped_sites)} excluded)")
    print(f"({len(pred)} reachable; {n} with unresolved indirect calls)")
    sys.exit()

if a.why:
    rts = roots()
    if not rts:
        sys.exit("no root functions; pass -r <name>")
    pred = reach(rts)
    for name in a.why:
        hits = [f for f in by_name.get(name, []) if f.addr in pred]
        if not hits:
            print(f"\n{name}: not reachable from the root(s)")
            continue
        chain, x = [], hits[0].addr
        while x is not None:
            chain.append(fns[x])
            x = pred[x]
        chain.reverse()
        print(f"\nwhy is {name} reachable? shortest call chain:")
        run = 0
        for f in chain:
            run += f.frame or 0
            tags = [f.src]
            if f.frame_note: tags.append(f.frame_note)
            if f.approx: tags.append("approx")
            if f.frame is None: tags.append("no frame info")
            if f.desync: tags.append(f"DESYNC@{f.desync_at:x}")
            print(f"  {f.frame or 0:5d} (sum {run:5d})  {f.name}   [{', '.join(tags)}]")
    sys.exit()


memo, cycles = {}, []
all_ind = set()


def depth(f, stack=()):
    if f.addr in memo:
        return memo[f.addr]
    if f.addr in stack:
        cycles.append([fns[x].name for x in stack[stack.index(f.addr):]] + [f.name])
        return (0, [], set(), set(), set())
    own = f.frame or 0
    best, apx, ind = (0, [], set(), set(), set()), set(), set()
    if f.approx:
        apx.add(f.name)
    targets, unres = succ(f)
    if f.indirect and f.name not in extra:
        ind.add(f.name)
    for c in targets:
        r = depth(c, stack + (f.addr,))
        if r[0] > best[0] or not best[1]:
            best = r
    res = (own + best[0], [f] + best[1], unres | best[2], apx | best[3], ind | best[4])
    memo[f.addr] = res
    return res


roots_list = roots()
if not roots_list:
    sys.exit("no root functions; pass -r <name>")

for r in roots_list:
    total, path, unres, apx, ind = depth(r)
    all_ind |= ind
    print(f"\n{r.name}: worst case {total} bytes "
          f"(+ overhead {a.overhead} = {total + a.overhead}) over {len(path)} frames")
    for f in path:
        tags = [f.src]
        if f.frame_note: tags.append(f.frame_note)
        if f.approx: tags.append("approx")
        if f.frame is None: tags.append("no frame info")
        if f.desync: tags.append(f"DESYNC@{f.desync_at:x}")
        print(f"  {f.frame or 0:5d}  {f.name}   [{', '.join(tags)}]")
    if ind:
        print("  UNRESOLVED indirect calls in (result is only a lower bound):",
              ", ".join(sorted(ind)))
    if unres:
        print("  callees with no body anywhere (counted as 0):", ", ".join(sorted(unres)))
    if apx:
        print("  frames flagged approximate:", ", ".join(sorted(apx)))

if cut:
    print("\ncut (assumed never executed in this task):", ", ".join(sorted(cut)))

if a.top:
    print(f"\ndeepest {a.top} functions:")
    for f in sorted(fns.values(), key=lambda f: depth(f)[0], reverse=True)[:a.top]:
        print(f"  {depth(f)[0]:6d}  {f.name}")

if cycles:
    print(f"\nWARNING: {len(cycles)} recursive cycle(s) reachable; "
          f"bound is NOT sound until they are explained.")
    for c in cycles[:3]:
        print("   " + " -> ".join(c))

if a.strict:
    problems = []
    if all_ind: problems.append(f"{len(all_ind)} unresolved indirect")
    if cycles:  problems.append(f"{len(cycles)} cycle(s)")
    if problems:
        print(f"\n--strict: refusing to certify ({'; '.join(problems)})", file=sys.stderr)
        sys.exit(1)
