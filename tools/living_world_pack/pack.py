#!/usr/bin/env python3
"""Packs the plant models of Plants & Grass into one compressed file, ApexRadiance_Plants.bin.

    python tools/living_world_pack/pack.py <folder with plants_*.bin> <ApexRadiance_Plants.bin> [--leave-out HASH ...]
    python tools/living_world_pack/pack.py --check <ApexRadiance_Plants.bin>

The sources are the model files as the plant tools write them (P3D5 / P3D6 models, P3DF modelled parts, P3DG flower patches, pampas pictures),
the storm sounds and the storm script package. Every model and picture is a block of its own, so the game reads only what is on screen
(features/living_world/pack_file.h; the ids there are the places in FILES).
--leave-out drops a leaf picture, by the hash of its first level, with the models only it uses: custom content is not covered.

Layout: "APXP", u32 version, u32 files, u32 blocks; files {u32 id, u32 size, u32 first block, u32 blocks};
blocks {u32 at in the file, u32 size, u32 packed size, u32 filter, u64 at in the pack}; the packed blocks (zlib, or as they are for filter 0).
Filters: 0 stored, 1 zlib, 2 zlib over a model (36-byte corners as the difference to the one before, byte by byte; indices the same way),
3 zlib over a DXT5 picture, its four kinds of bytes apart.
"""
import argparse
import os
import struct
import sys
import zlib

import numpy as np

FILES = ["models", "models2", "models3", "models4", "models5", "models6", "models7", "fronds", "patches", "pampas"]
OTHERS = ["tree_fall.wav", "branch_1.wav", "branch_2.wav", "branch_3.wav", "siren.wav", "roar.wav", "work.wav", "LoneCorp_StormDamage.package"]
MODEL, SKIN = struct.Struct("<2I2ifi"), struct.Struct("<5I")
TREE, OWN = 0x40000000, 0x80000000


def split_delta(data, stride):
    a = np.frombuffer(data, np.uint8).reshape(-1, stride)
    d = a.copy()
    d[1:] -= a[:-1]
    return d.T.tobytes()


def join_delta(data, stride):
    return np.cumsum(np.frombuffer(data, np.uint8).reshape(stride, -1).T, axis=0, dtype=np.uint8).tobytes()


def split_model(data, nv, ni):
    v, x = nv * 36, ni * 6
    idx = np.frombuffer(data[v:v + x], "<u2")
    d = idx.copy()
    d[1:] -= idx[:-1]
    return struct.pack("<2I", nv, ni) + split_delta(data[:v], 36) + d.view(np.uint8).reshape(-1, 2).T.tobytes() + data[v + x:]


def join_model(data):
    nv, ni = struct.unpack_from("<2I", data)
    v, x = nv * 36, ni * 6
    d = np.frombuffer(data[8 + v:8 + v + x], np.uint8).reshape(2, -1).T.copy().view("<u2").ravel()
    return join_delta(data[8:8 + v], 36) + np.cumsum(d, dtype="<u2").tobytes() + data[8 + v + x:]


PICTURE = ((0, 2), (2, 8), (8, 12), (12, 16))


def split_picture(data):
    a = np.frombuffer(data, np.uint8).reshape(-1, 16)
    return b"".join(a[:, i:j].tobytes() for i, j in PICTURE)


def join_picture(data):
    n, at, parts = len(data) // 16, 0, []
    for i, j in PICTURE:
        parts.append(np.frombuffer(data[at:at + n * (j - i)], np.uint8).reshape(n, j - i))
        at += n * (j - i)
    return np.concatenate(parts, axis=1).tobytes()


def read_models(b, leave_out):
    """The file taken apart: keys, models, pictures and the rest; the pictures to leave out and what only they use are gone."""
    nk, nm, ns = struct.unpack_from("<3I", b, 4)
    keys = [struct.unpack_from("<4I", b, 16 + 16 * i) for i in range(nk)]
    p, models, skins = 16 + 16 * nk, [], []
    for _ in range(nm):
        h = MODEL.unpack_from(b, p)
        size = (h[0] * 37 + h[1] * 6 + 3) & ~3
        models.append((h, b[p + 24:p + 24 + size]))
        p += 24 + size
    for _ in range(ns):
        h = SKIN.unpack_from(b, p)
        skins.append((h, b[p + 20:p + 20 + h[4]]))
        p += 20 + h[4]
    rest, had = b[p:], len(skins)
    skins = [s for s in skins if s[0][0] not in leave_out]
    if len(skins) != had:
        groups = {s[0][3] for s in skins}
        keys = [k for k in keys if k[3] & OWN or k[3] in groups]
        used, todo = set(), [k[2] for k in keys]
        while todo:
            i = todo.pop()
            if i in used or i < 0:
                continue
            used.add(i)
            todo += [models[i][0][2], models[i][0][3], models[i][0][5]]
        new = {old: i for i, old in enumerate(sorted(used))}
        new[-1] = -1
        models = [((h[0], h[1], new[h[2]], new[h[3]], h[4], new[h[5]]), d) for i, (h, d) in enumerate(models) if i in used]
        keys = [(k[0], k[1], new[k[2]], k[3]) for k in keys]
        print(f"  left out: {had - len(skins)} pictures, {nm - len(models)} models")
    return keys, models, skins, rest


def blocks_of(name, b, leave_out):
    """(raw bytes, filter, filtered bytes) in the file's order."""
    if not name.startswith("models"):
        for i in range(0, len(b), 1 << 20):  # read once, from end to end
            part = b[i:i + (1 << 20)]
            yield part, 1, part
        return
    keys, models, skins, rest = read_models(b, leave_out)
    head = b[:4] + struct.pack("<3I", len(keys), len(models), len(skins)) + b"".join(struct.pack("<4I", *k) for k in keys)
    yield head, 0, head
    for h, d in models:
        m = MODEL.pack(*h)
        yield m, 0, m
        yield d, 2, split_model(d, h[0], h[1])
    for h, d in skins:
        s = SKIN.pack(*h)
        yield s, 0, s
        yield d, 3, split_picture(d)
    yield rest, 1, rest


def pack(folder, out, leave_out):
    files, blocks, body = [], [], []
    at = 0
    for i, name in enumerate(FILES + OTHERS):
        with open(os.path.join(folder, name if name in OTHERS else f"plants_{name}.bin"), "rb") as f:
            b = f.read()
        first, size = len(blocks), 0
        for raw, kind, data in blocks_of(name, b, leave_out):
            if not raw:
                continue
            z = data if kind == 0 else zlib.compress(data, 9)
            blocks.append([size, len(raw), len(z), kind, at])
            body.append(z)
            size += len(raw)
            at += len(z)
        files.append((i, size, first, len(blocks) - first))
        print(f"{name}: {size / 1e6:.1f} MB")
    head = 16 + 16 * len(files) + 24 * len(blocks)
    with open(out, "wb") as f:
        f.write(b"APXP" + struct.pack("<3I", 1, len(files), len(blocks)))
        for x in files:
            f.write(struct.pack("<4I", *x))
        for x in blocks:
            f.write(struct.pack("<4IQ", *x[:4], x[4] + head))
        f.writelines(body)
    print(f"{out}: {os.path.getsize(out) / 1e6:.1f} MB, {len(blocks)} blocks")


def unpack(path):
    with open(path, "rb") as f:
        b = f.read()
    assert b[:4] == b"APXP"
    _version, nf, _nb = struct.unpack_from("<3I", b, 4)
    files = [struct.unpack_from("<4I", b, 16 + 16 * i) for i in range(nf)]
    for i, size, first, count in files:
        o = bytearray()
        for k in range(first, first + count):
            at, raw, packed, kind, pos = struct.unpack_from("<4IQ", b, 16 + 16 * nf + 24 * k)
            assert at == len(o), "blocks out of order"
            d = b[pos:pos + packed]
            d = d if kind == 0 else zlib.decompress(d)
            d = join_model(d) if kind == 2 else join_picture(d) if kind == 3 else d
            assert len(d) == raw, "block size"
            o += d
        assert len(o) == size, "file size"
        yield (FILES + OTHERS)[i], bytes(o)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("paths", nargs="+")
    a.add_argument("--leave-out", nargs="*", default=[], type=lambda s: int(s, 16))
    a.add_argument("--check", action="store_true")
    x = a.parse_args()
    if x.check:
        for name, b in unpack(x.paths[0]):
            print(f"{name}: {len(b)} bytes, crc32 {zlib.crc32(b):08x}")
        return 0
    pack(x.paths[0], x.paths[1], set(x.leave_out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
