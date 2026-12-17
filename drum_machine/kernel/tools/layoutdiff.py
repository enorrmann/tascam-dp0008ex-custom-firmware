#!/usr/bin/env python3
"""layoutdiff.py: the C structs whose layout differs between two builds (OPTIMIZATIONS.md §2 rule 7, -malign-int).

    layoutdiff.py OLD NEW [--all]

OLD and NEW: two .o files, or two build directories (each .o of OLD against the same path in NEW), built with -g.
(The kernel's linker script drops .debug*, so a linked ELF has none: give the objects.)  It reads their DWARF (m68k-linux-gnu-readelf --debug-dump=info) and prints,
for each struct / union present in both (by tag, or by the typedef that names an anonymous one), the members whose
offset moved and the size that changed.  What it prints is what to check when a compiler flag changes the layout:
assembly with .set offsets, structs written to files raw, structs shared with the DSP image.
--all: also the structs with the same layout.  Exit status 1 when something differs.
"""
import os
import re
import subprocess
import sys

READELF = "m68k-linux-gnu-readelf"
HDR = re.compile(r"^\s*<(\d+)><([0-9a-f]+)>: Abbrev Number: \d+ \((DW_TAG_\w+)\)")
ATTR = re.compile(r"^\s*<[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$")


def val(s):
    s = re.sub(r"^\((?:data\d|sdata|udata|strp|line_strp|string|strx\d?|ref\d|ref_udata|flag_present|exprloc|implicit_const)\)\s*", "", s.strip())
    m = re.match(r"\((?:indirect (?:line )?string, )?offset: 0x[0-9a-f]+\): (.*)", s)
    if m:
        return m.group(1).strip()
    return s


def dies(path):
    env = dict(os.environ, LC_ALL="C")            # (the headers are translated otherwise)
    out = subprocess.run([READELF, "--debug-dump=info", "-W", path], capture_output=True, text=True, check=True, env=env).stdout
    cur = None
    for line in out.splitlines():
        m = HDR.match(line)
        if m:
            if cur:
                yield cur
            cur = {"depth": int(m.group(1)), "off": int(m.group(2), 16), "tag": m.group(3), "at": {}}
            continue
        m = ATTR.match(line)
        if m and cur:
            cur["at"][m.group(1)] = val(m.group(2))
    if cur:
        yield cur


def layouts(path):
    """name -> set of layouts; a layout = (size, ((member, offset), ...))"""
    agg = {}                     # die offset -> [name, size, members]
    typedefs = {}                # die offset of the struct -> typedef name
    varnames = {}                # die offset of the struct -> the variable of that (anonymous) type
    stack = []                   # (depth, die offset) of the open structs
    for d in dies(path):
        while stack and stack[-1][0] >= d["depth"]:
            stack.pop()
        if d["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type"):
            if d["at"].get("DW_AT_declaration"):
                continue
            agg[d["off"]] = [d["at"].get("DW_AT_name"), d["at"].get("DW_AT_byte_size", "?"), []]
            stack.append((d["depth"], d["off"]))
        elif d["tag"] == "DW_TAG_member" and stack and stack[-1][0] == d["depth"] - 1:
            loc = d["at"].get("DW_AT_data_member_location", "0")
            m = re.search(r"(\d+)", loc)
            bit = d["at"].get("DW_AT_data_bit_offset")
            agg[stack[-1][1]][2].append((d["at"].get("DW_AT_name", "?"), int(m.group(1)) if m else 0, bit))
        elif d["tag"] == "DW_TAG_variable" and d["depth"] == 1:   # an anonymous struct named by its variable
            m = re.search(r"<0x([0-9a-f]+)>", d["at"].get("DW_AT_type", ""))
            if m and d["at"].get("DW_AT_name"):
                varnames.setdefault(int(m.group(1), 16), "(var " + d["at"]["DW_AT_name"] + ")")
        elif d["tag"] == "DW_TAG_typedef":
            t = d["at"].get("DW_AT_type", "")
            m = re.search(r"<0x([0-9a-f]+)>", t)
            if m:
                typedefs.setdefault(int(m.group(1), 16), d["at"].get("DW_AT_name"))
    res = {}
    for off, (name, size, mem) in agg.items():
        name = name or typedefs.get(off) or varnames.get(off)
        if not name:
            continue
        res.setdefault(name, set()).add((size, tuple(mem)))
    return res


def compare(a, b, where, show_all):
    """prints the differences; returns (differing, compared) structs"""
    diff = 0
    for name in sorted(set(a) & set(b)):
        la, lb = a[name], b[name]
        if la == lb:
            if show_all:
                print(f"same  {name}  [{where}]")
            continue
        diff += 1
        if len(la) != 1 or len(lb) != 1:
            print(f"DIFF  {name}: {len(la)} / {len(lb)} definitions (several structs share the tag): check by hand  [{where}]")
            continue
        (sa, ma), (sb, mb) = next(iter(la)), next(iter(lb))
        print(f"DIFF  {name}: size {sa} -> {sb}  [{where}]")
        ob = {m[0]: m for m in mb}
        for m in ma:
            n = ob.get(m[0])
            if n and n[1:] != m[1:]:
                print(f"        .{m[0]}: {m[1]} -> {n[1]}")
    return diff, len(set(a) & set(b))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    show_all = "--all" in sys.argv
    if len(args) != 2:
        print(__doc__.strip())
        return 2
    if os.path.isdir(args[0]):
        pairs = []
        for root, _, files in os.walk(args[0]):
            for f in sorted(files):
                if f.endswith(".o"):
                    rel = os.path.relpath(os.path.join(root, f), args[0])
                    if os.path.exists(os.path.join(args[1], rel)):
                        pairs.append(rel)
        seen, diff, tot = set(), 0, 0
        for rel in sorted(pairs):
            a, b = layouts(os.path.join(args[0], rel)), layouts(os.path.join(args[1], rel))
            for k in list(a):                     # each struct once: in the first object that has it
                if k in seen:
                    del a[k]
            seen |= set(a)
            d, t = compare(a, b, rel, show_all)
            diff, tot = diff + d, tot + t
        if not tot:
            print("no DWARF structs: build with -g")
        print(f"{diff} of {tot} structs differ ({len(pairs)} objects)")
        return 1 if diff else 0
    diff, tot = compare(layouts(args[0]), layouts(args[1]), args[0], show_all)
    if not tot:
        print("no DWARF structs: build with -g")
    print(f"{diff} of {tot} structs differ")
    return 1 if diff else 0


if __name__ == "__main__":
    sys.exit(main())
