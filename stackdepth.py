#!/usr/bin/env python3
"""Worst-case stack depth from GCC -fcallgraph-info=su (.ci) files.

Usage: stackdepth.py [-d build] [-r main -r other_root ...] [-n 5]

Build with: -fstack-usage -fcallgraph-info=su  (no LTO)
"""
import argparse, glob, re, sys

NODE = re.compile(r'node:\s*\{\s*title:\s*"([^"]+)"\s*label:\s*"([^"]*)"(.*?)\}')
EDGE = re.compile(r'edge:\s*\{\s*sourcename:\s*"([^"]+)"\s*targetname:\s*"([^"]+)"')
SIZE = re.compile(r'(\d+) bytes \(([^)]*)\)')

ap = argparse.ArgumentParser()
ap.add_argument("-d", "--dir", default="build")
ap.add_argument("-r", "--root", action="append", default=[])
ap.add_argument("-n", "--top", type=int, default=5, help="also list N deepest functions")
args = ap.parse_args()

frame = {}      # function -> (bytes, qualifier)
external = set()  # called but no stack info (libc, builtins, indirect)
calls = {}      # function -> set(callees)

files = glob.glob(f"{args.dir}/**/*.ci", recursive=True)
if not files:
    sys.exit(f"no .ci files in {args.dir} (build with -fcallgraph-info=su)")

for path in files:
    text = open(path).read()
    for name, label, rest in NODE.findall(text):
        m = SIZE.search(label)
        if m:
            if name in frame and frame[name][0] != int(m.group(1)):
                print(f"warning: '{name}' defined twice (static in two files?), "
                      f"keeping larger", file=sys.stderr)
            old = frame.get(name, (0, ""))
            frame[name] = max(old, (int(m.group(1)), m.group(2)))
        else:
            external.add(name)
    for src, dst in EDGE.findall(text):
        calls.setdefault(src, set()).add(dst)

memo, cycles = {}, set()

def depth(fn, stack=()):
    """returns (total_bytes, path, unknown_callees_on_path)"""
    if fn in memo:
        return memo[fn]
    if fn in stack:
        cycles.add(fn)
        return (0, [], set())
    own = frame.get(fn, (0, ""))[0]
    best = (0, [], set())
    unknown = set()
    for c in calls.get(fn, ()):
        if c in frame:
            r = depth(c, stack + (fn,))
            if r[0] > best[0] or not best[1]:
                best = r
        else:
            unknown.add(c)
    res = (own + best[0], [fn] + best[1], unknown | best[2])
    memo[fn] = res
    return res

def show(fn):
    total, path, unknown = depth(fn)
    print(f"\n{fn}: worst case {total} bytes over {len(path)} frames")
    for p in path:
        b, q = frame.get(p, (0, "?"))
        print(f"    {b:5d}  {p}" + (f"   [{q}]" if q != "static" else ""))
    if unknown:
        print("    not analyzed (add their stack by hand):", ", ".join(sorted(unknown)))

roots = args.root or ["main"]
for r in roots:
    if r not in frame:
        print(f"root '{r}' not found", file=sys.stderr)
    else:
        show(r)

if args.top:
    ranked = sorted(frame, key=lambda f: depth(f)[0], reverse=True)[:args.top]
    print(f"\nDeepest {args.top} functions by call chain:")
    for f in ranked:
        print(f"  {depth(f)[0]:6d}  {f}")

if "__indirect_call" in external:
    print("\nNOTE: some functions make indirect calls (function pointers); "
          "their targets are NOT in the numbers above.")
if cycles:
    print("\nWARNING: recursion detected via:", ", ".join(sorted(cycles)))
