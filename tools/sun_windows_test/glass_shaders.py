#!/usr/bin/env python3
"""Bakes the vertex shaders the game draws glass with into features/glass_shaders.inc.

Window Sunlight tells a window's or a door's glass by its vertex shader. Shaders_Win32.precomp names the techniques and lists the
shaders of each; this takes the ones of GlassForPortals and GlassForObjects, checks that no other technique uses any of them, and
writes their ids. The game's file is only read. Standard library only.

    python tools/sun_windows_test/glass_shaders.py "<game folder>" [--check]

--check compares with the table in the tree and writes nothing.
"""
import argparse
import collections
import hashlib
import os
import re
import struct
import sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "features", "glass_shaders.inc")
VERSIONS = {0xFFFE, 0xFFFF}  # the high half of a vertex and a pixel shader's first token
HEAD = """// The vertex shaders the game draws glass with (Steam 1.67.2, Shaders_Win32.precomp), by id: FNV-1a over the shader's tokens up to the end token, sorted.
// Written by tools/sun_windows_test/glass_shaders.py; no other material uses any of them.
"""


def blobs(data):
    """(offset, size) of every compiled shader, in file order: the passes count them from 1."""
    end, at, out = 16 + struct.unpack_from("<I", data, 12)[0], 16, []
    while at + 8 < end:
        tags = [p for p in (data.find(tag, at, at + 24) for tag in (b"VSHD", b"PSHD")) if p >= 0]
        if not tags:
            break
        size = struct.unpack_from("<I", data, min(tags) + 4)[0]
        out.append((min(tags) + 8, size))
        at = min(tags) + 8 + size
    return out, at


def names(data):
    """FNV-1 of a lowercase name -> the name."""
    at, out = data.rfind(b"KNM "), {}
    count, at = struct.unpack_from("<I", data, at + 12)[0], at + 16
    for _ in range(count):
        key, _, length = struct.unpack_from("<3I", data, at)
        if length > 200:
            break
        out[key] = data[at + 12:at + 12 + length].decode("latin1").rstrip("\0")
        at += 12 + length
    return out


def techniques(data, start):
    """Technique hash -> the vertex shaders (blob numbers) of its passes."""
    out = collections.defaultdict(set)
    at = [m.start() for m in re.finditer(b"TECH", data[start:])]
    for i, rel in enumerate(at):
        here, following = start + rel, start + at[i + 1] if i + 1 < len(at) else len(data)
        key, passes = struct.unpack_from("<2I", data, here + 4)
        if passes > 8 or data.find(b"PASS", here, here + 64) < 0:
            continue
        for m in re.finditer(b"PASS", data[here:following]):
            out[key].add(struct.unpack_from("<I", data, here + m.start() + 12)[0])
    return out


def tokens(data, blob):
    at, size = blob
    for q in range(at, at + 13):
        if struct.unpack_from("<I", data, q)[0] >> 16 in VERSIONS:
            words = struct.unpack_from("<%dI" % ((at + size - q) // 4), data, q)
            return words[:words.index(0xFFFF) + 1] if 0xFFFF in words else words
    return ()


def shader_id(words):
    h = 2166136261
    for b in struct.pack("<%dI" % len(words), *words):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("game")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    with open(os.path.join(args.game, "Game", "Bin", "Shaders_Win32.precomp"), "rb") as f:
        data = f.read()
    every, after = blobs(data)
    named, tech = names(data), techniques(data, after)
    code = lambda i: tokens(data, every[i - 1]) if 0 < i <= len(every) else ()
    seen = {i: hashlib.sha1(struct.pack("<%dI" % len(w), *w)).digest() for i in set().union(*tech.values()) if (w := code(i))}
    users = collections.defaultdict(set)
    for key, shaders in tech.items():
        for i in shaders:
            if i in seen:
                users[seen[i]].add(named.get(key, hex(key)))
    glass, wrong, taken = ("GlassForPortals", "GlassForObjects"), 0, set()
    lists = []
    for name in glass:
        key = next(k for k, n in named.items() if n == name and k in tech)
        first = {seen[i]: i for i in tech[key] if i in seen and seen[i] not in taken}
        taken |= set(first)
        for digest in first:
            if users[digest] - set(glass):
                wrong += 1
                print("also used by", sorted(users[digest] - set(glass)))
        lists.append(sorted(shader_id(code(i)) for i in first.values()))
    print(len(every), "shaders,", len(tech), "techniques;", ", ".join("%s %d" % (n, len(l)) for n, l in zip(glass, lists)))
    text = HEAD
    for name, what, ids in zip(("kPortalGlass", "kObjectGlass"), ("GlassForPortals: windows, doors, glass walls", "GlassForObjects: any object's glass, some doors' and windows' too"), lists):
        text += "constexpr uint32_t %s[] = { // %s\n" % (name, what)
        for i in range(0, len(ids), 12):
            text += "    " + " ".join("0x%08X," % v for v in ids[i:i + 12]) + "\n"
        text += "};\n"
    if args.check:
        with open(OUT, encoding="utf-8") as f:
            same = f.read() == text
        print("the table is up to date" if same else "the table differs")
        return 0 if same and not wrong else 1
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
