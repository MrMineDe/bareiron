#!/usr/bin/env python3
"""Worst-case stack depth from a linked Xtensa ELF (plus optional ROM ELF).

Frame size of a function = immediate of its `entry a1, N` instruction.
Call graph = direct call0/4/8/12 (and `j` to another function's first byte).
Indirect calls (callx*) are listed and must be resolved with --indirect.

  xtstack.py --elf build/bareiron.elf -r app_main
             [--rom-elf esp32_rev0_rom.elf] [--indirect indirect.txt]
             [--overhead 0] [--objdump xtensa-esp32-elf-objdump]
             [--list-indirect] [--top 10] [--why FUNC] [--sites FUNC]
             [--cut FUNC | --cut CALLER:CALLEE | --cut "A > B > CALLER:CALLEE"]
             [--recursion-depth FUNC=N] [--recursion-path "A > B > ... > A=N"]

indirect.txt:
    # Comments start with '#'. Everything after '#' is stripped.

    handlePacket: cs_chat cs_useItemOn cs_playerAction

    cut: some_unused_function
    cut: lwip_send: lwip_sendto
    cut: send_all > lwip_send > * > * > done_socket: netconn_delete

    # Recursion caps.  A cap on ANY function on a cycle bounds the whole
    # cycle: the detector lets the recursion continue and the cap fires
    # on the next entry to the capped function.  For a cycle where no
    # member has a cap, the detector reports it as unbounded.
    recursion-depth: netconn_drain=2
    recursion-depth: netconn_free=2
    recursion-depth: disconnectClient=16
    recursion-depth: handlePlayerDisconnect=16

    recursion-path: sc_systemChat > writeVarInt > writeByte > send_all > disconnectClient > handlePlayerDisconnect > sc_systemChat=16
"""
import argparse, os, re, shutil, subprocess, sys
from collections import deque
from collections import defaultdict

HDR   = re.compile(r'^([0-9a-f]+) <([^>]+)>:$')
INSN  = re.compile(r'^\s*([0-9a-f]+):\t(?:[0-9a-f]{2,8} ?)+\s*\t(\S+)\s*(.*)$')
TGT   = re.compile(r'^([0-9a-f]+)(?:\s*<([^>]+)>)?')
OFF   = re.compile(r'[+-]0x[0-9a-f]+$')
L32R  = re.compile(r'^(a\d+|sp),\s*[0-9a-f]+\s*(?:<[^>]*>)?\s*\(([0-9a-f]+)(?:\s*<([^>]+)>)?\)')
PSEUDO = re.compile(r'-0x[0-9a-f]+$')

class Fn:
    __slots__ = ("addr", "name", "frame", "approx", "calls", "indirect", "src", "size", "sites")
    def __init__(self, addr, name, src):
        self.addr, self.name, self.src = addr, name, src
        self.frame, self.approx = None, False
        self.calls, self.indirect = [], 0
        self.size, self.sites = 0, []

def symbol_sizes(objdump, elf):
    nm = os.path.join(os.path.dirname(objdump), os.path.basename(objdump).replace("objdump", "nm"))
    r = subprocess.run([nm, "-S", "--defined-only", elf], capture_output=True, text=True)
    d = {}
    for l in r.stdout.splitlines():
        p = l.split()
        if len(p) == 4 and p[2] in "TtWw":
            d[int(p[0], 16)] = int(p[1], 16)
    return d

DATA = re.compile(r'\t(\.byte|\.short|\.word|\.long|\(bad\))')

def data_nearby(f):
    return sum(1 for ctx in f.sites if any(DATA.search(l) for l in ctx))

def parse(objdump, elf, src):
    out = subprocess.run([objdump, "-d", "-w", elf], capture_output=True, text=True, check=True).stdout
    sizes = symbol_sizes(objdump, elf)
    fns, cur, regs, prev = {}, None, {}, deque(maxlen=5)
    for line in out.splitlines():
        m = HDR.match(line)
        if m:
            addr, name = int(m.group(1), 16), m.group(2)
            if PSEUDO.search(name) or OFF.search(name):
                cur = None; continue
            cur = fns.setdefault(addr, Fn(addr, name, src)); cur.size = sizes.get(addr, 0); regs = {}; prev.clear(); continue
        if cur is None: continue
        m = INSN.match(line)
        if not m: continue
        if cur.size and int(m.group(1), 16) >= cur.addr + cur.size:
            continue
        ctx = list(prev) + [line]; prev.append(line)
        op, args = m.group(2), m.group(3)
        if op == "l32r":
            m2 = L32R.match(args)
            if m2: regs[m2.group(1)] = (int(m2.group(2), 16), m2.group(3) or "")
        elif args and not op.startswith("call"):
            regs.pop(args.split(",")[0].strip(), None)
        if op == "entry":
            n = args.split(",")[-1].strip()
            if cur.frame is None: cur.frame = int(n, 0)
        elif op in ("addi", "addmi") and cur.frame is None:
            a = [x.strip() for x in args.split(",")]
            if len(a) == 3 and a[0] in ("a1", "sp") and a[1] in ("a1", "sp"):
                try:
                    v = int(a[2], 0)
                    if v < 0: cur.frame, cur.approx = -v, True
                except ValueError: pass
        elif op.startswith("call") and not op.startswith("callx"):
            t = TGT.match(args)
            if t: cur.calls.append((int(t.group(1), 16), OFF.sub("", t.group(2) or "")))
            regs = {}
        elif op.startswith("callx"):
            reg = args.strip()
            v = regs.get(reg)
            if v:
                cur.calls.append((v[0], OFF.sub("", v[1])))
            else:
                cur.indirect += 1
                cur.sites.append(ctx)
            regs = {}
        elif op in ("j", "j.l"):
            t = TGT.match(args)
            if t:
                ta, tn = int(t.group(1), 16), t.group(2) or ""
                if ta != cur.addr and not OFF.search(tn):
                    cur.calls.append((ta, tn))
    return fns

ap = argparse.ArgumentParser()
ap.add_argument("--elf", required=True)
ap.add_argument("--rom-elf", action="append", default=[])
ap.add_argument("--objdump", help="objdump binary (default: auto-detect from PATH)")
ap.add_argument("-r", "--root", action="append", default=[])
ap.add_argument("--indirect")
ap.add_argument("--overhead", type=int, default=0, help="extra bytes (context frame, interrupts ...)")
ap.add_argument("--list-indirect", action="store_true")
ap.add_argument("--why", action="append", default=[], help="print call chain from root to this function")
ap.add_argument("--sites", action="append", default=[], help="show the instructions around each unresolved indirect call of this function")
ap.add_argument("--cut", action="append", default=[],
                help="FUNC (global function cut), CALLER:CALLEE (global edge cut), "
                     "or 'A > B > CALLER:CALLEE' (context-sensitive edge cut, suffix match, '*' wildcard)")
ap.add_argument("--recursion-depth", action="append", default=[],
                help="FUNC=N: allow FUNC at most N times in the stack (repeatable)")
ap.add_argument("--recursion-path", action="append", default=[],
                help="'A > B > ... > A=N': allow the pattern to appear at most N times "
                     "(N complete cycles; repeatable)")
ap.add_argument("--top", type=int, default=0)
a = ap.parse_args()

CANDIDATES = ["xtensa-esp32s3-elf-objdump", "xtensa-esp32-elf-objdump", "xtensa-esp32s2-elf-objdump",
              "xtensa-esp-elf-objdump"]
if not a.objdump:
    a.objdump = os.environ.get("OBJDUMP") or next((c for c in CANDIDATES if shutil.which(c)), None)
if not a.objdump or not shutil.which(a.objdump):
    sys.exit("objdump not found: " + (a.objdump or "none of " + ", ".join(CANDIDATES)) +
             "\nPATH seen by this script:\n  " + os.environ.get("PATH", "").replace(":", "\n  ") +
             "\nSource export.sh in THIS shell, or pass --objdump /full/path/to/xtensa-esp32s3-elf-objdump")
print("using", shutil.which(a.objdump), file=sys.stderr)
if not os.path.isfile(a.elf):
    sys.exit(f"ELF not found: {a.elf}")
fns = parse(a.objdump, a.elf, "app")
for rom in a.rom_elf:
    for addr, f in parse(a.objdump, rom, "rom").items():
        if addr not in fns or fns[addr].frame is None and not fns[addr].calls:
            fns[addr] = f
by_name = defaultdict(list)
for f in fns.values(): by_name[f.name].append(f)

# ---- cuts and recursion caps ---------------------------------------------
cut = set()
edge_cuts = set()
context_cuts = []
recursion_depth_caps = {}
recursion_paths = []

def _add_cut(spec):
    spec = spec.strip()
    if not spec:
        return
    if ":" not in spec:
        cut.add(spec)
        return
    lhs, rhs = spec.split(":", 1)
    lhs = lhs.strip()
    callees = [c.strip() for c in rhs.split() if c.strip()]
    if not callees:
        print(f"warning: ignoring cut with no callees: {spec}", file=sys.stderr)
        return
    if ">" in lhs:
        path = tuple(p.strip() for p in lhs.split(">") if p.strip())
        if len(path) < 2:
            print(f"warning: context cut path too short (need at least two names): {spec}", file=sys.stderr)
            return
        for callee in callees:
            context_cuts.append((path, callee))
    else:
        for callee in callees:
            edge_cuts.add((lhs, callee))

def _add_recursion_depth(spec):
    for tok in spec.split():
        if "=" not in tok:
            print(f"warning: --recursion-depth needs FUNC=N, got '{tok}'", file=sys.stderr)
            continue
        func, n_str = tok.split("=", 1)
        try:
            recursion_depth_caps[func.strip()] = int(n_str)
        except ValueError:
            print(f"warning: --recursion-depth FUNC=N, bad N: '{tok}'", file=sys.stderr)

def _add_recursion_path(spec):
    if "=" not in spec:
        print(f"warning: --recursion-path needs 'PATH=N', got '{spec}'", file=sys.stderr)
        return
    path_str, n_str = spec.rsplit("=", 1)
    try:
        n = int(n_str)
    except ValueError:
        print(f"warning: --recursion-path bad N in '{spec}'", file=sys.stderr)
        return
    path = tuple(p.strip() for p in path_str.split(">") if p.strip())
    if len(path) < 2:
        print(f"warning: --recursion-path too short (need at least two names): '{spec}'", file=sys.stderr)
        return
    recursion_paths.append((path, n))

for c in a.cut:
    _add_cut(c)
for r in a.recursion_depth:
    _add_recursion_depth(r)
for r in a.recursion_path:
    _add_recursion_path(r)

extra = {}
if a.indirect:
    for raw in open(a.indirect):
        ln = raw.split("#")[0].strip()
        if not ln:
            continue
        low = ln.lower()
        if low.startswith("cut:") or low.startswith("cut "):
            body = ln[3:].strip()
            if body.startswith(":"): body = body[1:].strip()
            _add_cut(body)
        elif low.startswith("recursion-depth:") or low.startswith("recursion-depth "):
            body = ln[len("recursion-depth"):].strip()
            if body.startswith(":"): body = body[1:].strip()
            _add_recursion_depth(body)
        elif low.startswith("recursion-path:") or low.startswith("recursion-path "):
            body = ln[len("recursion-path"):].strip()
            if body.startswith(":"): body = body[1:].strip()
            _add_recursion_path(body)
        elif ":" in ln:
            k, v = ln.split(":", 1)
            extra[k.strip()] = v.split()

# ---- warnings about typos / no-op cuts -----------------------------------
_all_names = {f.name for f in fns.values()}
all_edges = set()
for f in fns.values():
    for ta, tn in f.calls:
        if tn: all_edges.add((f.name, tn))
    for tn in extra.get(f.name, []):
        all_edges.add((f.name, tn))

for (caller, callee) in sorted(edge_cuts):
    if caller not in _all_names:
        print(f"warning: edge-cut caller '{caller}' has no symbol in the ELF", file=sys.stderr)
    if callee not in _all_names:
        print(f"warning: edge-cut callee '{callee}' has no symbol in the ELF", file=sys.stderr)
    if (caller, callee) not in all_edges:
        print(f"warning: edge cut {caller} -> {callee} matches no edge in the call graph (no-op)", file=sys.stderr)

for path, callee in context_cuts:
    for name in path:
        if name != "*" and name not in _all_names:
            print(f"warning: context-cut path element '{name}' has no symbol in the ELF "
                  f"(it may have been inlined; look at the inliner's name instead)", file=sys.stderr)
    if callee not in _all_names:
        print(f"warning: context-cut callee '{callee}' has no symbol in the ELF "
              f"(it may have been inlined; look at the inliner's name instead)", file=sys.stderr)
    last = path[-1]
    if last != "*" and (last, callee) not in all_edges:
        print(f"warning: context cut ... > {last} -> {callee} matches no edge (no-op); "
              f"the last path element must directly call the callee", file=sys.stderr)

for name in recursion_depth_caps:
    if name not in _all_names:
        print(f"warning: --recursion-depth FUNC '{name}' has no symbol in the ELF", file=sys.stderr)

for path, _ in recursion_paths:
    for name in path:
        if name not in _all_names:
            print(f"warning: --recursion-path element '{name}' has no symbol in the ELF", file=sys.stderr)

# ---- context cut progress tracking ---------------------------------------
fired_context_cuts = set()
path_cap_seen = set()
path_cap_hit = set()

def _seg_match(pattern, f_name):
    return pattern == "*" or pattern == f_name

def update_progress(progress, f_name):
    if not context_cuts:
        return ()
    new = []
    for i, (cut_path, _) in enumerate(context_cuts):
        p = progress[i] if i < len(progress) else 0
        if p < len(cut_path) and _seg_match(cut_path[p], f_name):
            new.append(p + 1)
        elif _seg_match(cut_path[0], f_name):
            new.append(1)
        else:
            new.append(0)
    return tuple(new)

def context_cut_active(progress, callee_name):
    if not context_cuts:
        return False
    for i, (cut_path, cut_callee) in enumerate(context_cuts):
        if cut_callee == callee_name and i < len(progress) and progress[i] == len(cut_path):
            fired_context_cuts.add(i)
            return True
    return False

def _increment_path_counts(path_counts, stack, f_name):
    if not recursion_paths:
        return ()
    names_full = [fns[x].name for x in stack] + [f_name]
    new = list(path_counts)
    for i, (path, _) in enumerate(recursion_paths):
        m = len(path)
        if len(names_full) >= m and tuple(names_full[-m:]) == path:
            new[i] += 1
            path_cap_seen.add(i)
    return tuple(new)

def _capped_counts(stack):
    if not recursion_depth_caps:
        return ()
    counts = {name: 0 for name in recursion_depth_caps}
    for x in stack:
        name = fns[x].name
        if name in counts:
            counts[name] += 1
    return tuple(sorted(counts.items()))

# ---- cycle bounding: ANY capped cycle member bounds the cycle -----------
def cycle_has_any_cap(cycle_addrs):
    """True iff at least one function on the cycle has a recursion-depth cap.
    The exact count/cap state is enforced by the cap check at the top of the
    next entry to that function; we do not need to inspect it here."""
    for addr in cycle_addrs:
        if recursion_depth_caps.get(fns[addr].name) is not None:
            return True
    return False

def succ(f, stack, progress):
    out, unres = [], set()
    check_ctx = progress is not None
    for ta, tn in f.calls:
        if tn and tn in cut: continue
        if tn and (f.name, tn) in edge_cuts: continue
        if check_ctx and tn and context_cut_active(progress, tn): continue
        c = fns.get(ta)
        if c is None:
            unres.add(tn or hex(ta))
        elif c.name not in cut and (not tn or (f.name, c.name) not in edge_cuts):
            out.append(c)
    for tn in extra.get(f.name, []):
        if tn in cut: continue
        if (f.name, tn) in edge_cuts: continue
        if check_ctx and context_cut_active(progress, tn): continue
        c = by_name.get(tn)
        if c: out.append(c[0])
        else: unres.add(tn + " (from --indirect)")
    return out, unres

def roots():
    r = []
    for n in (a.root or ["app_main"]):
        if by_name.get(n): r.append(by_name[n][0])
        else: print(f"root '{n}' not found", file=sys.stderr)
    return r

def reach(starts):
    pred, todo = {}, []
    for f in starts:
        pred[f.addr] = None; todo.append(f)
    while todo:
        f = todo.pop(0)
        for c in succ(f, None, None)[0]:
            if c.addr not in pred:
                pred[c.addr] = f.addr; todo.append(c)
    return pred

if a.sites:
    for name in a.sites:
        for f in by_name.get(name, []):
            print(f"\n{f.name} @ {f.addr:x}  (symbol size {f.size or 'unknown'}, "
                  f"{len(f.sites)} unresolved site(s), {data_nearby(f)} look like data):")
            for ctx in f.sites:
                print("  ----")
                for l in ctx: print("   ", l.strip())
    sys.exit()

if a.list_indirect:
    pred = reach(roots())
    print("reachable functions containing unresolved indirect calls (callx*):")
    for f in sorted(fns.values(), key=lambda f: f.name):
        if f.indirect and f.name not in extra and f.addr in pred:
            n = data_nearby(f)
            tag = "" if not n else (f"   [{n}/{f.indirect} site(s) have .byte/(bad) right before them: "
                                    f"probably jump-table data read as code, check with --sites]")
            print(f"  {f.name}  ({f.indirect} site(s), {f.src}){tag}")
    print(f"({len(pred)} functions reachable from the root(s))")
    if context_cuts or recursion_depth_caps or recursion_paths:
        print("(note: context cuts, recursion caps, and recursion paths are ignored in reachability analysis)")
    sys.exit()

if a.why:
    pred = reach(roots())
    if context_cuts:
        print("(note: context-sensitive cuts are ignored here; see the depth run for their effect)",
              file=sys.stderr)
    for name in a.why:
        hits = [f for f in by_name.get(name, []) if f.addr in pred]
        if hits:
            chain, x = [], hits[0].addr
            while x is not None: chain.append(fns[x]); x = pred[x]
            chain.reverse()
            print(f"\nwhy is {name} reachable? shortest call chain:")
            run = 0
            for f in chain:
                run += f.frame or 0
                print(f"  {f.frame or 0:5d} (sum {run:5d})  {f.name}")
            continue

        saved_edge = set(edge_cuts); saved_ctx = list(context_cuts); saved_fn = set(cut)
        edge_cuts.clear(); context_cuts.clear(); cut.clear()
        reachable_without = any(f.addr in reach(roots()) for f in by_name.get(name, []))
        edge_cuts.update(saved_edge); context_cuts[:] = saved_ctx; cut.update(saved_fn)

        if not reachable_without:
            print(f"\n{name}: not reachable from the root(s) even without cuts")
            continue

        print(f"\n{name}: not reachable with current cuts, but reachable without them.")
        print("which cut(s) block it?")
        for c in sorted(saved_edge):
            edge_cuts.discard(c)
            blocked = not any(f.addr in reach(roots()) for f in by_name.get(name, []))
            edge_cuts.add(c)
            if blocked:
                print(f"  -- blocked by edge cut: {c[0]} -> {c[1]}")
        for c in sorted(saved_fn):
            cut.discard(c)
            blocked = not any(f.addr in reach(roots()) for f in by_name.get(name, []))
            cut.add(c)
            if blocked:
                print(f"  -- blocked by function cut: {c}")
    sys.exit()

# ---- worst-case depth ----------------------------------------------------
memo = {}
cycle_seen = set()
cycles = []

def depth(f, stack=(), progress=(), path_counts=None):
    if path_counts is None:
        path_counts = (0,) * len(recursion_paths)

    # Path-cap exhaustion: stop at the top of the recursive call.
    for i, (_, cap) in enumerate(recursion_paths):
        if path_counts[i] >= cap:
            path_cap_hit.add(i)
            return (0, [], set(), set(), set())

    cap = recursion_depth_caps.get(f.name)

    # Cycle detection: only when this function itself has no cap.  If ANY
    # function on the cycle has a recursion-depth cap, the cycle is
    # bounded: fall through, keep exploring, and let the cap check at the
    # capped function's next entry return 0.  This is what makes
    # send_all -> disconnectClient -> ... -> send_all stop after the cap
    # on disconnectClient/handlePlayerDisconnect fires, WITHOUT losing the
    # non-cyclic tail (e.g. send_all -> lwip_send) on the final iteration.
    if cap is None and f.addr in stack:
        idx = stack.index(f.addr)
        cycle_addrs = list(stack[idx:]) + [f.addr]
        if not cycle_has_any_cap(cycle_addrs):
            names = [fns[x].name for x in cycle_addrs]
            canonical = tuple(sorted(set(names)))
            if canonical not in cycle_seen:
                cycle_seen.add(canonical)
                cycles.append(names)
            return (0, [], set(), set(), set())
        # else: bounded cycle, continue exploring

    if cap is not None:
        count = sum(1 for x in stack if x == f.addr)
        if count >= cap:
            return (0, [], set(), set(), set())

    key = (f.addr, progress, path_counts, _capped_counts(stack))
    if key in memo:
        return memo[key]

    new_progress = update_progress(progress, f.name)
    new_path_counts = _increment_path_counts(path_counts, stack, f.name)

    own = f.frame or 0
    best = (0, [], set(), set(), set())
    apx = {f.name} if f.approx else set()

    targets, unres = succ(f, stack, new_progress)
    ind = {f.name} if (f.indirect and f.name not in extra) else set()

    for c in targets:
        r = depth(c, stack + (f.addr,), new_progress, new_path_counts)
        if r[0] > best[0] or not best[1]:
            best = r

    res = (own + best[0], [f] + best[1], unres | best[2], apx | best[3], ind | best[4])
    memo[key] = res
    return res

for r in roots():
    total, path, unres, apx, ind = depth(r)
    print(f"\n{r.name}: worst case {total} bytes (+ overhead {a.overhead} = {total + a.overhead}) "
          f"over {len(path)} frames"
          + ("   [context-sensitive cuts applied]" if context_cuts else "")
          + ("   [recursion bounded by depth caps]" if recursion_depth_caps else ""))
    for f in path:
        print(f"  {f.frame or 0:5d}  {f.name}   "
              f"[{f.src}{', approx' if f.approx else ''}{', no frame info' if f.frame is None else ''}]")
    if ind:   print("  UNRESOLVED indirect calls in (result is only a lower bound):", ", ".join(sorted(ind)))
    if unres: print("  callees with no body anywhere (counted as 0):", ", ".join(sorted(unres)))
    if apx:   print("  frames derived from addi sp (call0 ABI, approximate):", ", ".join(sorted(apx)))

if cut:
    print("\ncut functions (treated as never executed):")
    for c in sorted(cut): print(f"  {c}")
if edge_cuts:
    print("\ncut edges (caller -> callee treated as never taken, anywhere):")
    for (caller, callee) in sorted(edge_cuts):
        print(f"  {caller} -> {callee}")
if context_cuts:
    print("\ncontext-sensitive cut edges (only when the call chain ends with this suffix):")
    for i, (path, callee) in enumerate(context_cuts):
        marker = "" if i in fired_context_cuts else "   [WARNING: never fired]"
        print(f"  {' > '.join(path)} -> {callee}{marker}")
if recursion_depth_caps:
    print("\nrecursion depth caps (max times a function may appear in the stack):")
    for name, c in sorted(recursion_depth_caps.items()):
        print(f"  {name}: {c}")
if recursion_paths:
    print("\nrecursion path caps (max times the pattern may match in the stack):")
    for i, (path, c) in enumerate(recursion_paths):
        if i not in path_cap_seen:
            marker = "   [WARNING: pattern never matched — check the names, or the cycle may be bounded by a depth cap first]"
        elif i not in path_cap_hit:
            marker = "   [note: pattern matched but the cycle was stopped by a recursion-depth cap first]"
        else:
            marker = ""
        print(f"  {' > '.join(path)}: {c}{marker}")

if a.top:
    print(f"\ndeepest {a.top} functions:")
    for f in sorted(fns.values(), key=lambda f: depth(f)[0], reverse=True)[:a.top]:
        print(f"  {depth(f)[0]:6d}  {f.name}")

if cycles:
    print(f"\nWARNING: {len(cycles)} recursive cycle(s) reachable with NO recursion-depth cap on any "
          f"member. The bound is a LOWER BOUND until they are capped. Examples:")
    for c in cycles[:5]:
        print("   " + " -> ".join(c))
    if len(cycles) > 5:
        print(f"   ... and {len(cycles) - 5} more (add a --recursion-depth cap on one function of each)")
