"""Cut a lighting mod's sky pictures (Sky_Sun, Sky_SunHalo) into the RCDATA blob a built-in sky style ships.

The game loads them at sky init 0x00C15E80 (type 0x00B2D882, group 0, instance FNV-64 of the lower-case name) into
sky+0x4A8 / +0x4C0; Sky & Light swaps the game's textures for these at SetTexture (features/sky_light.cpp, Pictures).
Output: for each picture in that order, its 8-level 128x128 mip chain as one grey byte per texel (21,845 bytes). The
engine makes an A8R8G8B8 texture of it (r = g = b = the byte, a = 255), so only grey, opaque A8R8G8B8 pictures of that
size are accepted: the result then samples bit for bit as the mod's own file.
Run with: python -I tools/sky_light/look_pictures.py <package> <out.bin>
The package is untrusted data: it is only parsed, never executed.
"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # look_convert beside this file (python -I drops it)
from look_convert import T_TEX, fnv64, read_dbpf

NAMES = ['Sky_Sun', 'Sky_SunHalo']  # Pictures order: sun, glow
SIZE, LEVELS = 128, 8


def chain(dds):
    if len(dds) < 128 or dds[:4] != b'DDS ':
        raise ValueError('not a DDS')
    h, w, mips = struct.unpack_from('<I', dds, 12)[0], struct.unpack_from('<I', dds, 16)[0], struct.unpack_from('<I', dds, 28)[0]
    pf_flags, fourcc, bits = struct.unpack_from('<I4sI', dds, 80)
    masks = struct.unpack_from('<IIII', dds, 92)
    if (w, h, mips) != (SIZE, SIZE, LEVELS) or not pf_flags & 0x40 or bits != 32 or masks != (0xFF0000, 0xFF00, 0xFF, 0xFF000000):
        raise ValueError(f'expected 128x128 A8R8G8B8 with 8 mips, got {w}x{h} mips {mips} flags {pf_flags:#x} bits {bits}')
    n = sum((SIZE >> i) ** 2 for i in range(LEVELS))
    px = dds[128:128 + 4 * n]
    if len(px) != 4 * n:
        raise ValueError('mip chain cut short')
    out = bytearray(n)
    for k in range(n):
        b, g, r, a = px[4 * k:4 * k + 4]
        if not (b == g == r and a == 255):
            raise ValueError(f'texel {k} is not grey and opaque')
        out[k] = r
    return bytes(out)


def main(pkg, out):
    tex = {e['i']: e['data'] for e in read_dbpf(pkg) if e['t'] == T_TEX and e['g'] == 0}
    blob = b''
    for nm in NAMES:
        i = fnv64(nm)
        if i not in tex:
            raise ValueError(f'{nm} ({i:016X}) is not in the package')
        blob += chain(tex[i])
    with open(out, 'wb') as f:
        f.write(blob)
    print(f'{out}: {len(blob)} bytes ({", ".join(NAMES)})')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
