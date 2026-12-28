#!/usr/bin/env python3
"""Puts the compiled storm script into LoneCorp_StormDamage.package.

python storm_script/pack.py <LoneCorpStormDamage.dll> <LoneCorp_StormDamage.package>
"""

import struct
import sys


def f(s):
    h = 0xCBF29CE484222325
    for c in s.lower().encode():
        h = (h * 0x100000001B3) & (2**64 - 1) ^ c
    return h


out = sys.argv[2]
dll = open(sys.argv[1], "rb").read()
n = (len(dll) + 511) // 512
dll += bytes(n * 512 - len(dll))
sa = b"\x01" + struct.pack("<I", 0x2BC4F79F) + bytes(64) + struct.pack("<H", n) + bytes(n * 8) + dll
xml = """<?xml version="1.0" encoding="utf-8"?>
<base>
  <Current_Tuning>
    <kInstantiator value="True">
      <!-- Leave this alone. It makes the game load the mod. -->
    </kInstantiator>
    <kRealDamage value="True">
      <!-- A tree that falls on a house lets the rain in. False: only the looks and the fright. -->
    </kRealDamage>
    <kMaxWindows value="0">
      <!-- The most windows one tree can break (0: none). -->
    </kMaxWindows>
    <kMaxAppliances value="0">
      <!-- The most appliances one tree can break (0: none). -->
    </kMaxAppliances>
    <kCameraShake value="True">
      <!-- The camera shakes when a tree strikes. -->
    </kCameraShake>
    <kNoStormFog value="True">
      <!-- True: rain and hail bring no fog; foggy days stay as they are -->
    </kNoStormFog>
    <kFrightAfterStorm value="240">
      <!-- Sim minutes that the fright lasts once the storm is over. -->
    </kFrightAfterStorm>
  </Current_Tuning>
</base>""".encode()
P = "Gameplay/Excel/buffs/BuffList:"
T = {
    "TornadoThrill": "What a Rush!",
    "TornadoThrillDescription": "Everyone else ran for the bathroom. This Sim stood outside and watched a real tornado go by! It does not get better than this.",
    "TerrifiedByStorm": "Terrified by the Storm",
    "TerrifiedByStormDescription": "The wind just tore a whole tree out of the ground! Every crack and gust could be the next one. Nobody will feel safe until this storm is long over.\n(From Heavy Storm)",
    "TerrifiedByStormHelp": "It wears off a few hours after the storm.",
    "TornadoWarning": "Tornado Warning!",
    "TornadoWarningDescription": "The sirens are howling and a tornado is coming! Get to the basement or a bathroom, stay down, and hope it passes by.\n(From Tornado Sirens)",
    "TornadoWarningHelp": "It wears off once the tornado is gone.",
}
st = b"STBL\x02\0\0" + struct.pack("<I", len(T)) + bytes(6)
for k, v in T.items():
    st += struct.pack("<QI", f(P + k), len(v)) + v.encode("utf-16-le")
R = [(0x073FAA07, 0, f("LoneCorpStormDamage"), sa), (0x0333406C, 0, f("LoneCorp.StormDamage.Main"), xml)]
for l in range(23):
    R.append((0x220557DA, 0, l << 56 | (f("LoneCorp_StormDamage_text") & (2**56 - 1)), st))
body = b""
idx = struct.pack("<I", 0)
o = 96
for t, g, i, d in R:
    idx += struct.pack("<IIIIIIIHH", t, g, i >> 32, i & 0xFFFFFFFF, o + len(body), len(d) | 0x80000000, len(d), 0, 1)
    body += d
h = bytearray(96)
h[:4] = b"DBPF"
struct.pack_into("<I", h, 4, 2)
struct.pack_into("<I", h, 36, len(R))
struct.pack_into("<I", h, 44, len(idx))
struct.pack_into("<I", h, 60, 3)
struct.pack_into("<I", h, 64, 96 + len(body))
open(out, "wb").write(bytes(h) + body + idx)
