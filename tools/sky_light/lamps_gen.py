"""Turn a lighting mod's lamp definitions (LITE, type 0x03B4C61D) into a Sky & Light lamp table header.

Run with: python -I tools/sky_light/lamps_gen.py <package> <game folder> <name> <out.h>
  game folder: the install root ("...\\The Sims 3"); every .package under it is searched for the game's own copy of
  each LITE the mod overrides. name: the C++ namespace (DirectorsCut).
Engine-faithful to TS3W.exe 1.67.2: the LITE reader 0x0069D0B0 (version, a u32, light count u8, occluder count u8,
occluder dwords u16, count x 128-byte records, occluder dwords x 4 bytes) and the light builder 0x006B0EF0 (types 3..11).
Each row holds the FNV-1a 64 hash of the game's records + occluder bytes it applies over (one row per distinct game
copy): the hook (features/sky_light_lamps.cpp) applies a row only when the resource the game loaded hashes the same,
so a Mods-folder package overriding the same lamp wins. Only packages listed in look_header.META are accepted.
The packages are untrusted data: they are only parsed, never executed.
"""
import glob, hashlib, math, os, struct, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # look_convert beside this file (python -I drops it)
from look_convert import T_LITE, read_dbpf, refpack
from look_header import META

REC = 128
OCC = 56  # one occluder: 14 dwords (the blocker builder 0x006B1190 steps 0x38)


def fnv1a64(b, h=0xCBF29CE484222325):
    for c in b:
        h = ((h ^ c) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def chunk(d):  # RCOL wrapper: the LITE chunk's offset / size at +0x24
    off, size = struct.unpack_from('<II', d, 0x24)
    c = d[off:off + size]
    if c[:4] != b'LITE' or len(c) != size:
        raise ValueError('not a LITE chunk')
    return c


def split(c):
    ver, _, n, occ, occ_dw = struct.unpack_from('<IIBBH', c, 4)
    recs = c[16:16 + n * REC]
    tail = c[16 + n * REC:16 + n * REC + occ_dw * 4] if ver > 2 else b''
    if len(recs) != n * REC or len(tail) != (occ_dw * 4 if ver > 2 else 0):
        raise ValueError('short LITE chunk')
    return ver, n, occ, occ_dw, recs, tail


def types(recs):
    return [struct.unpack_from('<I', recs, k * REC)[0] for k in range(len(recs) // REC)]


def check_mod(n, occ, occ_dw, recs, tail, label):
    assert 0 < n < 256, f'{label}: {n} lights'
    assert all(3 <= t <= 11 for t in types(recs)), f'{label}: a type the builder skips'
    assert all(math.isfinite(x) and abs(x) < 1e6 for k in range(n) for x in struct.unpack_from('<31f', recs, k * REC + 4)), f'{label}: a float out of range'
    assert occ_dw * 4 == occ * OCC, f'{label}: {occ} occluders in {occ_dw} dwords'
    assert len(tail) == occ_dw * 4, f'{label}: {occ_dw} occluder dwords but {len(tail)} bytes (version 2 or older)'


def game_lites(root, want):
    """{instance: [(path, group, data)]} of the game's LITE copies, reading each package's index only."""
    found = {}
    for path in sorted(glob.glob(os.path.join(root, '**', '*.package'), recursive=True)):
        if 'Thumbnails' in path:
            continue
        with open(path, 'rb') as fh:
            head = fh.read(96)
            if head[:4] != b'DBPF':
                continue
            cnt, = struct.unpack_from('<I', head, 36)
            isize, = struct.unpack_from('<I', head, 44)
            ioff, = struct.unpack_from('<I', head, 64)
            fh.seek(ioff)
            ix = fh.read(isize)
            flags, = struct.unpack_from('<I', ix, 0)
            p, const = 4, {}
            for k, nm in enumerate(('t', 'g', 'ih')):
                if flags & (1 << k):
                    const[nm], = struct.unpack_from('<I', ix, p); p += 4
            for _ in range(cnt):
                e = {}
                for nm in ('t', 'g', 'ih'):
                    if nm in const: e[nm] = const[nm]
                    else: e[nm], = struct.unpack_from('<I', ix, p); p += 4
                il, off, fs, ms = struct.unpack_from('<IIII', ix, p); p += 16
                comp = 0
                if fs & 0x80000000:
                    comp, = struct.unpack_from('<H', ix, p); p += 4
                fs &= 0x7FFFFFFF
                inst = (e['ih'] << 32) | il
                if e['t'] != T_LITE or inst not in want:
                    continue
                fh.seek(off)
                raw = fh.read(fs)
                if comp == 0xFFFF or (comp == 0 and fs != ms and raw[1:2] == b'\xfb'):
                    data = refpack(raw)
                elif comp == 0x5A42 or (fs != ms and raw[:1] == b'\x78'):
                    data = zlib.decompress(raw)
                else:
                    data = raw
                found.setdefault(inst, []).append((path, e['g'], data))
    return found


def main(src, root, name, dst):
    raw = open(src, 'rb').read()
    sha = hashlib.sha256(raw).hexdigest()
    assert sha in META, f'{src}: not a known lighting mod (sha256 {sha})'
    mod = [r for r in read_dbpf(src) if r['t'] == T_LITE]
    assert mod, 'no LITE resources in the package'
    game = game_lites(root, {r['i'] for r in mod})
    blob, rows, live, missing, kept = b'', [], 0, 0, 0
    for r in sorted(mod, key=lambda r: (r['i'], r['g'])):
        label = f'{r["i"]:016X}'
        mv, mn, mocc, mdw, mrec, mtail = split(chunk(r['data']))
        check_mod(mn, mocc, mdw, mrec, mtail, label)
        # the hook matches (inst, group): a game copy in another group could never match this row
        copies = [c for c in game.get(r['i'], []) if c[1] == r['g']]
        if not copies:
            missing += 1  # (a pack's lamp the game folder lacks: it could never match)
            continue
        at = len(blob)
        blob += mrec + mtail
        bases = {}
        for path, _, data in copies:
            vv, vn, vocc, vdw, vrec, vtail = split(chunk(data))
            # the hook adds the mod's occluders only where the game's have none (the attach skips its blocker build
            # then); where the game has its own, they stay (no 0x006B14FA redirect)
            kept += vocc != 0 and vtail != mtail
            same = vn == mn and types(vrec) == types(mrec) and vtail == mtail
            bases[fnv1a64(vrec + vtail)] = same
        for base, same in sorted(bases.items()):
            rows.append((r['i'], r['g'], base, at, mn, mocc, mdw, same))
            live += same
    assert len(blob) < 1 << 32 and rows
    meta = META[sha]
    with open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write('#pragma once\n')
        f.write("// Generated by tools/sky_light/lamps_gen.py from the style's source package " f'(sha256 {sha}): do not edit.\n')
        f.write(f'// {meta["name"]}\'s lamp definitions (LITE records as the file holds them, then its occluder dwords) and one\n')
        f.write('// row per game copy they apply over. Included by sky_light_lamps.h.\n\n')
        f.write(f'namespace SkyLight::{name}Lamps {{\n\n')
        f.write(f'inline constexpr unsigned char kBlob[{len(blob)}] = {{\n')
        for k in range(0, len(blob), 32):
            f.write('    ' + ','.join(str(b) for b in blob[k:k + 32]) + ',\n')
        f.write('};\n\n// inst, base (FNV-1a 64 of the game\'s records + occluders), group, recOff, recCount, occCount, occDw, live\n')
        f.write('inline constexpr LookLite kLites[] = {\n')
        for i, g, base, at, n, occ, dw, same in rows:
            f.write(f'    {{0x{i:016X}ull, 0x{base:016X}ull, 0x{g:08X}u, {at}u, {n}, {occ}, {dw}, {1 if same else 0}}},\n')
        f.write('};\n')
        f.write(f'inline constexpr LampSet kLamps = {{kLites, {len(rows)}, kBlob, {len(blob)}}};\n\n')
        f.write(f'}} // namespace SkyLight::{name}Lamps\n')
    print(f'{len(mod)} LITE, {len(rows)} rows ({live} same shape), {missing} not in the game folder, {kept} keep the game occluders; '
          f'blob {len(blob)} B (zlib {len(zlib.compress(blob, 9))} B)')


assert fnv1a64(b'') == 0xCBF29CE484222325 and fnv1a64(b'a') == 0xAF63DC4C8601EC8C

if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
