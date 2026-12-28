"""The names of the game's lamps for Sky & Light's Each lamp list: LITE (instance, group) -> the catalog name of an object
that uses it, in English, Portuguese (Brazil), Spanish and French, as a C++ header.

Run with: python -I tools/sky_light/lamp_names_gen.py <game folder> <out.h>
  game folder: the install root ("...\\The Sims 3"). Its GameData\\Shared Packages and DeltaPackages (base game, then
  every EP / SP folder, later packages win) are read: OBJD (0x319E4F1D) -> its OBJK (same instance) -> the VPXY it names
  -> the LITE that VPXY lists; the OBJD's name is the first 64-bit value in it that is a key of the English string
  table (its CatalogCommon name, which comes before the description). Only LITEs with at least one light are kept; a
  LITE several objects share takes the name most of them have. The packages are untrusted data: only parsed.
"""
import collections, glob, os, struct, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # look_convert beside this file (python -I drops it)
from look_convert import refpack

T_VPXY, T_OBJK, T_OBJD, T_STBL, T_LITE = 0x736884F1, 0x02DC343F, 0x319E4F1D, 0x220557DA, 0x03B4C61D
LOCALES = (0x00, 0x11, 0x13, 0x07)  # string table instance top byte: en-US, pt-BR, es-ES, fr-FR (the menu's four)


def index(path):
    with open(path, 'rb') as fh:
        head = fh.read(96)
        if head[:4] != b'DBPF':
            return []
        cnt, = struct.unpack_from('<I', head, 36)
        isize, = struct.unpack_from('<I', head, 44)
        ioff, = struct.unpack_from('<I', head, 64)
        fh.seek(ioff)
        ix = fh.read(isize)
    if len(ix) < 4:
        return []
    flags, = struct.unpack_from('<I', ix, 0)
    p, const, out = 4, {}, []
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
        e.update(i=(e['ih'] << 32) | il, off=off, fs=fs & 0x7FFFFFFF, ms=ms, comp=comp)
        out.append(e)
    return out


def read(fh, e):
    fh.seek(e['off'])
    raw = fh.read(e['fs'])
    if e['comp'] == 0xFFFF or (e['comp'] == 0 and e['fs'] != e['ms'] and raw[1:2] == b'\xfb'):
        return refpack(raw)
    if e['comp'] == 0x5A42 or (e['fs'] != e['ms'] and raw[:1] == b'\x78'):
        return zlib.decompress(raw)
    return raw


def strings(d):  # STBL: magic, u8 version, u16, u32 count, 6 bytes; then u64 key, u32 length, UTF-16LE text
    if d[:4] != b'STBL':
        return {}
    n, = struct.unpack_from('<I', d, 7)
    p, out = 17, {}
    for _ in range(n):
        k, ln = struct.unpack_from('<QI', d, p); p += 12
        out[k] = d[p:p + 2 * ln].decode('utf-16le', 'replace'); p += 2 * ln
    return out


def keys(d, t):  # (instance, group) of every type / group / instance entry of type t in a resource
    pat, out = struct.pack('<I', t), []
    p = d.find(pat)
    while p >= 0:
        if p + 16 <= len(d):
            g, i = struct.unpack_from('<IQ', d, p + 4)
            out.append((i, g))
        p = d.find(pat, p + 1)
    return out


def packages(root):
    out = []
    for top in [''] + sorted(d for d in os.listdir(root) if d[:2] in ('EP', 'SP')):
        base = os.path.join(root, top, 'GameData', 'Shared')
        out += sorted(glob.glob(os.path.join(base, 'Packages', '*.package')))
        out += sorted(glob.glob(os.path.join(base, 'DeltaPackages', '*', '*.package')))
    return out


def cstr(s):
    out, octal = '', False
    for b in s.encode('utf-8'):
        c = chr(b)
        if octal and '0' <= c <= '9':
            out += '" "'  # (a digit right after an octal escape starts a new literal)
        octal = False
        if c in '\\"': out += '\\' + c
        elif 32 <= b < 127 and c != '?': out += c  # ('?' escaped: no trigraphs)
        else: out, octal = out + '\\%03o' % b, True
    return '"' + out + '"'


def main(root, dst):
    tables = collections.defaultdict(dict)
    vpxy, objk, objd, lights = {}, {}, {}, {}
    for pk in packages(root):
        with open(pk, 'rb') as fh:
            for e in index(pk):
                t = e['t']
                if t == T_STBL and e['i'] >> 56 in LOCALES:
                    tables[e['i'] >> 56].update(strings(read(fh, e)))
                elif t == T_VPXY:
                    l = keys(read(fh, e), T_LITE)
                    if l: vpxy[e['i']] = l
                elif t == T_OBJK:
                    objk[e['i']] = [i for i, _ in keys(read(fh, e), T_VPXY)]
                elif t == T_OBJD:
                    objd[e['i']] = read(fh, e)
                elif t == T_LITE:
                    d = read(fh, e)
                    if len(d) < 0x2C: continue
                    off, size = struct.unpack_from('<II', d, 0x24)
                    c = d[off:off + size]
                    if c[:4] == b'LITE' and len(c) > 12: lights[(e['i'], e['g'])] = c[12]  # light count (u8 at +12)
    en = tables[0]
    votes = collections.defaultdict(collections.Counter)
    for oi, d in objd.items():
        name = next((k for p in range(len(d) - 7) for k in struct.unpack_from('<Q', d, p) if en.get(k, '').strip()), None)
        if name is None:
            continue
        for vi in objk.get(oi, []):
            for lite in vpxy.get(vi, []):
                if lights.get(lite, 0) > 0: votes[lite][name] += 1
    pool, rows = {}, []
    def text(s):
        return pool.setdefault(s, len(pool))
    for (inst, group), c in sorted(votes.items()):
        k = c.most_common(1)[0][0]
        e = en[k].strip()
        rows.append((inst, group, [text(tables[loc].get(k, '').strip() or e) for loc in LOCALES]))
    assert rows and len(pool) < 65536
    with open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write('#pragma once\n')
        f.write('// Generated by tools/sky_light/lamp_names_gen.py from the game\'s packages: do not edit.\n')
        f.write('// The catalog name of the objects that use a lamp (LITE) with lights, for Sky & Light\'s Each lamp list\n')
        f.write('// (English, Portuguese, Spanish, French; kText indexes). Rows sorted by (inst, group).\n')
        f.write('#include <cstdint>\n\nnamespace SkyLight::LampNames {\n\n')
        f.write('struct Name {\n    uint64_t inst;\n    uint32_t group;\n    uint16_t text[4];\n};\n\n')
        f.write('inline constexpr const char* kText[] = {\n')
        for s in pool:
            f.write(f'    {cstr(s)},\n')
        f.write('};\n\ninline constexpr Name kNames[] = {\n')
        for inst, group, t in rows:
            f.write(f'    {{0x{inst:016X}ull, 0x{group:08X}u, {{{t[0]}, {t[1]}, {t[2]}, {t[3]}}}}},\n')
        f.write('};\n\n} // namespace SkyLight::LampNames\n')
    print(f'{len(rows)} lamps named, {len(pool)} texts -> {dst}')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
