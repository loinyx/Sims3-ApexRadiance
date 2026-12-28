"""Convert a TS3 lighting mod .package into a neutral Apex "Look" preset JSON.

Engine-faithful to TS3W.exe 1.67.2:
  FUN_00C18880 per-weather loader (texture + WorldEnvtIni, else Sky INIs)
  FUN_00C184A0 / FUN_00C17FD0  WorldEnvt_<W>.dds rows -> curves (120 keys, i*0.2 h, byte/255*1.5, no wrap)
  FUN_00C180C0 Sky_<W>{Sky,Light,Sea,1,2}.ini -> curves (<=24 keys, red/green/blue /255, value=alpha raw,
               +-24 h wrap keys added by FUN_00C178B0) and misc / cloud scalars
  FUN_00C128C0 SkyCommon, 0x006C3080 LightingCommon
Run with: python -I tools/sky_light/look_convert.py <package> <out.json>
The package is untrusted data: it is only parsed, never executed.
"""
import hashlib, json, re, struct, sys, zlib

T_INI, T_TEX, T_LITE, T_NMAP = 0x1F886EAD, 0x00B2D882, 0x03B4C61D, 0x0166038C
TEX_GROUP = 0x0076A684
SKY_W = ['Clear', 'PartlyCloudy', 'Overcast', 'Stormy', 'Custom']   # Sky_*.ini table 0x01183F9C..
TEX_W = ['Clear', 'PartlyCloudy', 'Overcast', 'Stormy', 'Special']  # WorldEnvt* table 0x01184014..
CURVE = ['SunColor', 'HaloColor', 'SkyDark', 'SkyLight', 'HorizonDark', 'HorizonLight',
         'SunMoonLight', 'AmbientSkyTop', 'AmbientSkyBottom', 'WaterColor', 'SunMoonColor', 'FogDistance']
CLOUD = ['ColorWRTSunDark', 'ColorWRTSunLight', 'ColorWRTHorizonDark', 'ColorWRTHorizonLight', 'ColorWRTShadow']
SKY_FILE_CURVES = {'Sky': [0, 1, 2, 3, 4, 5], 'Light': [6, 7, 8, 11], 'Sea': [9, 10]}
# FUN_00C184A0 call order: (curve index or ('cloud',layer,c)), with 512-byte row skips between groups
TEX_ROWS = []
def _rows():
    row = 0
    for grp in ([6, 7, 8], [9, 10], [0, 1], [3, 5, 2, 4]):
        for k in grp:
            TEX_ROWS.append((k, row)); row += 2
        row += 1
    row += 1  # 0x400 skip after the colour block = 2 rows total (one already counted)
    for layer in (0, 1):
        for c in range(5):
            TEX_ROWS.append((('cloud', layer, c), row)); row += 2
        row += 1
_rows()
SKYCOMMON = [  # (section, key, exe default) in FUN_00C128C0 order
    ('MiscSkyParams', 'SunRadius', 150.0), ('MiscSkyParams', 'SunHaloRadius', 1200.0),
    ('MiscSkyParams', 'MoonRadius', 250.0), ('MiscSkyParams', 'EnableMoonHalo', 1.0),
    ('MiscSkyParams', 'SunDegreeOffset', 30.0), ('MiscSkyParams', 'MoonDegreeOffset', 10.0),
    ('MiscSkyParams', 'StarfieldDegreeOffset', 20.0), ('MiscSkyParams', 'MoonReflectionFactor', 0.25),
    ('MiscSkyParams', 'HorizonLightSkewFactor', 0.25), ('MiscSkyParams', 'HorizonLightMinimum', 0.15),
    ('MiscSkyParams', 'SunsetDimmingSpeed', 5.0), ('MiscSkyParams', 'SunriseTime', 6.0),
    ('MiscSkyParams', 'SunsetTime', 18.0), ('MiscSkyParams', 'SunDominanceTime', 1.0),
    ('MiscSkyParams', 'SunDegreeMovementStep', 5.0), ('MiscSkyParams', 'SunDegreeMovementBlendThreshold', 1.0),
    ('MiscSkyParams', 'WeatherRandomizeInterval', 12.0), ('Bloom', 'BloomThreshold', -0.97),
    ('Bloom', 'BloomSlope', 10.0), ('MiscSkyParams', 'HeatShimmerDistance', -1.0),
    ('UnderSeaFog', 'UnderSeaFogStartDist', 5.0), ('UnderSeaFog', 'UnderSeaFogEndDist', 30.0),
    ('UnderSeaFog', 'UnderSeaFogFalloffPower', 1.0)]
LIGHTING = [  # key, default for section 0 ("Lighting"), section 1 ("Lighting1"); tables 0xFF45EC..0xFF4630
    ('SunlightScale', 1.0, 1.95), ('AmbientProbeScale', 1.0, 0.3), ('LightProbeSaturation', 0.4, 0.4),
    ('GrayscaleProbeIntensity', 0.5, 0.5), ('BloomRampThreshold', 1.3, 0.0), ('BloomRampIntensity', 1.0, 1.0),
    ('GammaCurveRed', 0.4, 1.84), ('GammaCurveGreen', 0.4, 0.4), ('GammaCurveBlue', 0.4, 0.4)]
DEAD_KEYS = {'gamma', 'lunarcycletime'}
VARIANT_NAMES = ([f'WorldEnvt_{w}_{v}' for w in TEX_W for v in ('Dumpster', 'Rainbow')] +
                 [f'WorldEnvtIni_{w}_{v}' for w in TEX_W for v in ('Dumpster', 'Rainbow')] +
                 ['DOT05_WorldEnvtIni_Overcast'] + [f'DOT06_WorldEnvt_{w}' for w in TEX_W[2:]] +
                 [f'DOT06_WorldEnvtIni_{w}' for w in TEX_W[2:]] +
                 ['LightingCommon_Dumpster', 'LightingCommon_Rainbow'] +
                 [f'Sky_{w}Sky_Meteor' for w in SKY_W])

def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]
C255 = f32(1 / 255.0)  # 0x01071AE0

def fnv64(s):
    h = 0xCBF29CE484222325
    for c in s.lower().encode():
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
        h ^= c
    return h

# ---------------------------------------------------------------- DBPF
def refpack(d):
    i = 6 if d[0] & 0x80 else 5
    out = bytearray()
    while i < len(d):
        c0 = d[i]
        if c0 < 0x80:
            c1 = d[i + 1]; i += 2; n = c0 & 3; out += d[i:i + n]; i += n
            l = ((c0 & 0x1c) >> 2) + 3; off = ((c0 & 0x60) << 3) + c1 + 1
        elif c0 < 0xC0:
            c1, c2 = d[i + 1], d[i + 2]; i += 3; n = (c1 & 0xc0) >> 6; out += d[i:i + n]; i += n
            l = (c0 & 0x3f) + 4; off = ((c1 & 0x3f) << 8) + c2 + 1
        elif c0 < 0xE0:
            c1, c2, c3 = d[i + 1], d[i + 2], d[i + 3]; i += 4; n = c0 & 3; out += d[i:i + n]; i += n
            l = ((c0 & 0x0c) << 6) + c3 + 5; off = ((c0 & 0x10) << 12) + (c1 << 8) + c2 + 1
        elif c0 < 0xFC:
            n = ((c0 & 0x1f) << 2) + 4; i += 1; out += d[i:i + n]; i += n; continue
        else:
            n = c0 & 3; i += 1; out += d[i:i + n]; break
        if off > len(out):
            raise ValueError('bad refpack offset')
        for _ in range(l):
            out.append(out[-off])
    return bytes(out)

def read_dbpf(path):
    f = open(path, 'rb').read()
    if f[:4] != b'DBPF':
        raise ValueError('not a DBPF package')
    cnt, = struct.unpack_from('<I', f, 36)
    ioff, = struct.unpack_from('<I', f, 64)
    flags, = struct.unpack_from('<I', f, ioff); p = ioff + 4
    const = {}
    for k, nm in enumerate(('t', 'g', 'ih')):
        if flags & (1 << k):
            const[nm], = struct.unpack_from('<I', f, p); p += 4
    res = []
    for _ in range(cnt):
        e = {}
        for nm in ('t', 'g', 'ih'):
            if nm in const: e[nm] = const[nm]
            else: e[nm], = struct.unpack_from('<I', f, p); p += 4
        il, off, fs, ms = struct.unpack_from('<IIII', f, p); p += 16
        ext = fs & 0x80000000; fs &= 0x7fffffff
        comp = 0
        if ext:
            comp, = struct.unpack_from('<H', f, p); p += 4
        raw = f[off:off + fs]
        if comp == 0xFFFF or (comp == 0 and fs != ms and raw[1:2] == b'\xfb'):
            data = refpack(raw)
        elif comp == 0x5A42 or (fs != ms and raw[:1] == b'\x78'):
            data = zlib.decompress(raw)
        else:
            data = raw
        e['i'] = (e['ih'] << 32) | il
        e['data'] = data
        res.append(e)
    return res

# ---------------------------------------------------------------- INI (engine reader 0x004F0040 family)
_num = re.compile(r'[ \t\r\n]*([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)')
def wtof(s):
    m = _num.match(s)
    return float(m.group(1)) if m else 0.0

class Ini:
    """Lines trimmed; ';' lines skipped; [name] up to first ']' (trailing text ignored);
    key = text before first '=' (trimmed); first match wins; names compared case-insensitively."""
    def __init__(self, data):
        txt = data.decode('utf-8', 'replace') if data[:3] == b'\xef\xbb\xbf' else data.decode('latin1')
        txt = txt.lstrip('﻿')
        self.sec = {}
        self.order = []
        self.dup_sections = []
        cur = None
        for line in txt.replace('\r', '\n').split('\n'):
            line = line.strip(' \t')
            if not line or line[0] == ';':
                continue
            if line[0] == '[':
                j = line.find(']')
                if j >= 2:
                    name = line[1:j].lower()
                    if name in self.sec:
                        self.dup_sections.append(line[1:j]); cur = None  # engine finds the first one
                    else:
                        cur = self.sec[name] = {}; self.order.append(line[1:j])
                    continue
                cur = None
                continue
            if cur is None or '=' not in line:
                continue
            k, v = line.split('=', 1)
            k = k.strip(' \t').lower()
            cur.setdefault(k, v.strip(' \t'))
        self.read = set()

    def get(self, sec, key):
        s = self.sec.get(sec.lower())
        if s is None or key.lower() not in s:
            return None
        self.read.add((sec.lower(), key.lower()))
        return s[key.lower()]

    def num(self, sec, key, default):
        v = self.get(sec, key)
        return default if v is None else wtof(v)

    def unread(self):
        out = []
        for s in self.order:
            for k in self.sec[s.lower()]:
                if (s.lower(), k) not in self.read:
                    out.append(f'[{s}] {k}')
        return out

def curve_from_ini(ini, name, fog=False):
    """FUN_00C17DB0 / FUN_00C17EC0: sections Name1..Name24, stop at the first without timeOfDay."""
    keys = []
    for i in range(1, 25):
        sec = f'{name}{i}'
        if ini.get(sec, 'timeOfDay') is None:
            # the reader still touches the other keys before failing; they have no effect
            for k in (('start', 'end', 'curve') if fog else ('value', 'red', 'green', 'blue')):
                ini.get(sec, k)
            break
        if fog:  # defaults (300, 2000, 1, 2): x=start y=end z=1 w=curve
            v = [f32(ini.num(sec, 'start', 300.0)), f32(ini.num(sec, 'end', 2000.0)), 1.0,
                 f32(ini.num(sec, 'curve', 2.0))]
        else:
            a = f32(ini.num(sec, 'value', 1.0))
            v = [f32(wtof(x) * C255) if (x := ini.get(sec, c)) is not None else 0.0
                 for c in ('red', 'green', 'blue')] + [a]
        t = f32(ini.num(sec, 'timeOfDay', 0.0))
        # FUN_00C17800: insert before the first key with time > t (stable)
        j = len(keys)
        for n, kk in enumerate(keys):
            if kk[0] > t:
                j = n; break
        keys.insert(j, [t] + v)
    dropped = [s for s in ini.order if re.fullmatch(re.escape(name) + r'(\d+)', s, re.I)
               and (int(re.fullmatch(re.escape(name) + r'(\d+)', s, re.I).group(1)) > len(keys))]
    if not keys:
        keys = [[0.0, 0.0, 0.0, 0.0, 0.0]]
    # FUN_00C178B0: wrap keys (last-24 at front, first+24 at end)
    first, last = keys[0], keys[-1]
    keys = [[f32(last[0] - 24.0)] + last[1:]] + keys + [[f32(first[0] + 24.0)] + first[1:]]
    return keys, dropped

def read_misc(ini, out):
    """FUN_00C17490 with scale flag 1; ProbabilityWeight/DaytimeBloom multiplied back by 255."""
    def m(key, dflt):
        v = ini.get('MiscParams', key)
        return f32(dflt) if v is None else f32(wtof(v) * C255)
    out['misc'] = {'StarIntensity': m('StarIntensity', 1.0),
                   'ManmadeLightIntensity': m('ManmadeLightIntensity', f32(0.1)),
                   'ProbabilityWeight': f32(m('ProbabilityWeight', 1.0) * 255.0),
                   'DaytimeBloom': f32(m('DaytimeBloom', 0.0) * 255.0)}

def read_cloud_params(ini, sec_params, sec_scroll, layer, w):
    vis = ini.get(sec_params, 'VisibilityThreshold')
    w['cloudVis'][layer] = f32(0.5) if vis is None else f32(wtof(vis) * C255)
    sh = ini.get(sec_params, 'Sharpness')
    w['cloudSharp'][layer] = f32(0.97) if sh is None else f32(wtof(sh))
    w['scroll'][layer] = [f32(ini.num(sec_scroll, 'texCoordU', 0.0)), f32(ini.num(sec_scroll, 'texCoordV', 0.0))]

# ---------------------------------------------------------------- DDS (FUN_00C17FD0)
def tex_curves(data):
    if len(data) < 128 or data[:4] != b'DDS ':
        raise ValueError('not a DDS')
    h, wdt = struct.unpack_from('<II', data, 12)
    pf_flags, fourcc, bits, rm, gm, bm, am = struct.unpack_from('<I4sIIIII', data, 80)
    if not (pf_flags & 0x40 and bits == 32 and (rm, gm, bm, am) == (0xFF0000, 0xFF00, 0xFF, 0xFF000000)):
        raise ValueError(f'WorldEnvt texture is not A8R8G8B8 (flags {pf_flags:#x} fourcc {fourcc!r} bits {bits})')
    if wdt != 128 or h < 48:
        raise ValueError(f'WorldEnvt texture is {wdt}x{h}, decoder expects 128 wide and >=48 rows')
    px = data[128:]
    k02, k15 = f32(0.2), f32(1.5)
    out = {}
    for tgt, row in TEX_ROWS:
        o = row * 512
        keys = []
        for i in range(120):
            b, g, r, a = px[o + 4 * i:o + 4 * i + 4]
            keys.append([f32(i * k02)] + [f32(f32(x * C255) * k15) for x in (r, g, b, a)])
        out[tgt] = keys
    return out

# ---------------------------------------------------------------- validation for Apex key arrays
def sanitize(keys, notes, label):
    """Make a curve safe for an Apex-owned key array fed to FUN_00C16DD0.
    <=1 key returns red (1,0,0,1) at 0x00C16DEF, so a single key is duplicated at t+24.
    Equal times can reach FUN_00C165E0 with a zero span (0/0) when the lookup time equals them,
    so later keys with an already-seen time are dropped (the first one, in engine order, is kept)."""
    if len(keys) == 0:
        notes.append(f'{label}: empty curve -> one black key duplicated')
        keys = [[0.0, 0.0, 0.0, 0.0, 0.0]]
    out = []
    for k in keys:
        if out and k[0] == out[-1][0]:
            # the engine keeps both keys (FUN_00C17800 sorted insert): dropping one is exact only when they are equal
            if any(struct.pack('<f', a) != struct.pack('<f', b) for a, b in zip(k[1:], out[-1][1:])):
                raise ValueError(f'{label}: two keys at {k[0]:g} h with different values')
            notes.append(f'{label}: duplicate time {k[0]:g} h dropped '
                         f'(kept {[round(x, 4) for x in out[-1][1:]]}, dropped {[round(x, 4) for x in k[1:]]})')
            continue
        out.append(k)
    if len(out) == 1:
        notes.append(f'{label}: single key duplicated at t+24')
        out.append([f32(out[0][0] + 24.0)] + out[0][1:])
    assert all(a[0] < b[0] for a, b in zip(out, out[1:])), label
    return out

# ---------------------------------------------------------------- main conversion
def convert(path):
    rs = read_dbpf(path)
    by = {}
    for r in rs:
        by.setdefault((r['t'], r['i']), r)
    used = set()

    def ini_res(name):
        r = by.get((T_INI, fnv64(name)))
        if r is None:
            return None
        used.add((T_INI, r['i']))
        return Ini(r['data'])

    out = {'format': 'apex-look/1', 'source': path.replace('\\', '/').split('/')[-1],
           'sourceSha256': hashlib.sha256(open(path, 'rb').read()).hexdigest(),
           'keyLayout': 'keys are [time, x, y, z, w]: colours rgba as the engine holds them; '
                        'FogDistance (k11) is [time, start, end, 1, curve]',
           'curveNames': CURVE, 'cloudCurveNames': CLOUD, 'weathers': [], 'notes': [],
           'unreadKeys': {}, 'ignored': []}
    inis = {}

    for w in range(5):
        W = {'index': w, 'skyName': SKY_W[w], 'texName': TEX_W[w], 'source': 'pass-through', 'files': [],
             'curves': [None] * 12, 'clouds': [[None] * 5, [None] * 5], 'misc': None,
             'cloudVis': [None, None], 'cloudSharp': [None, None], 'scroll': [None, None]}
        tex = by.get((T_TEX, fnv64(f'WorldEnvt_{TEX_W[w]}')))
        if tex is not None and tex['g'] != TEX_GROUP:
            out['notes'].append(f'WorldEnvt_{TEX_W[w]} has group {tex["g"]:#x}, engine asks {TEX_GROUP:#x}: ignored')
            tex = None
        texc = None
        if tex is not None:
            used.add((T_TEX, tex['i']))
            texc = tex_curves(tex['data'])  # FUN_00C18600 decodes before it opens the INI
            for tgt, keys in texc.items():
                if isinstance(tgt, tuple): W['clouds'][tgt[1]][tgt[2]] = keys
                else: W['curves'][tgt] = keys
            W['files'].append(f'WorldEnvt_{TEX_W[w]}.dds')
        wini = ini_res(f'WorldEnvtIni_{TEX_W[w]}') if tex is not None else None
        if tex is not None and wini is not None:
            W['source'] = 'texture+WorldEnvtIni'
            W['files'].append(f'WorldEnvtIni_{TEX_W[w]}.ini')
            read_misc(wini, W)
            for L in (0, 1):
                read_cloud_params(wini, f'CloudLayer{L + 1}Params', f'CloudLayer{L + 1}ScrollRate', L, W)
            W['curves'][11], dr = curve_from_ini(wini, 'FogDistance', fog=True)
            if dr: out['notes'].append(f'{TEX_W[w]} FogDistance sections not read: {dr}')
            inis[f'WorldEnvtIni_{TEX_W[w]}'] = wini
        else:
            if tex is not None:
                out['notes'].append(f'WorldEnvt_{TEX_W[w]}.dds without WorldEnvtIni: engine falls back to Sky INIs; '
                                    'texture curves stay only where no Sky file overwrites them')
                W['source'] = 'texture-leftover+sky-ini'
            for part, ks in SKY_FILE_CURVES.items():
                nm = f'Sky_{SKY_W[w]}{part}'
                ini = ini_res(nm)
                if ini is None:
                    continue
                inis[nm] = ini
                W['files'].append(nm + '.ini')
                for k in ks:
                    W['curves'][k], dr = curve_from_ini(ini, CURVE[k], fog=(k == 11))
                    if dr: out['notes'].append(f'{nm} {CURVE[k]} sections not read (gap or >24): {dr}')
                if part == 'Sky':
                    read_misc(ini, W)
            for L in (0, 1):
                nm = f'Sky_{SKY_W[w]}{L + 1}'
                ini = ini_res(nm)
                if ini is None:
                    continue
                inis[nm] = ini
                W['files'].append(nm + '.ini')
                for c in range(5):
                    W['clouds'][L][c], dr = curve_from_ini(ini, CLOUD[c])
                    if dr: out['notes'].append(f'{nm} {CLOUD[c]} sections not read: {dr}')
                read_cloud_params(ini, 'MiscParams', 'TextureOffsetChangeRate', L, W)
            if W['files'] and W['source'] == 'pass-through':
                W['source'] = 'sky-ini'
        lab = f'{SKY_W[w]}'
        W['curves'] = [None if c is None else sanitize(c, out['notes'], f'{lab} {CURVE[k]}')
                       for k, c in enumerate(W['curves'])]
        W['clouds'] = [[None if c is None else sanitize(c, out['notes'], f'{lab} L{L + 1} {CLOUD[i]}')
                        for i, c in enumerate(layer)] for L, layer in enumerate(W['clouds'])]
        out['weathers'].append(W)

    sc = ini_res('SkyCommon')
    if sc is not None:
        inis['SkyCommon'] = sc
        out['skyCommon'] = {k: f32(sc.num(s, k, d)) for s, k, d in SKYCOMMON}
        out['skyCommonDefaulted'] = [k for s, k, d in SKYCOMMON if sc.get(s, k) is None]
        out['notes'].append('skyCommon.HorizonLightMinimum is owned by Apex LiftMoon: never write sky+0x9B8')
    else:
        out['skyCommon'] = None
    lc = ini_res('LightingCommon')
    if lc is not None:
        inis['LightingCommon'] = lc
        out['lighting'] = []
        for n, sec in enumerate(('Lighting', 'Lighting1')):
            present = sec.lower() in lc.sec
            out['lighting'].append({'section': sec, 'present': present,
                                    **{k: f32(lc.num(sec, k, d[n]) if present else d[n])
                                       for k, *d in LIGHTING}})
    else:
        out['lighting'] = None
    sea = ini_res('Sea')
    if sea is not None:
        inis['Sea'] = sea
        out['sea'] = {s: {k: (wtof(v) if _num.match(v) else v) for k, v in sea.sec[s.lower()].items()}
                      for s in sea.order}
        for s in sea.order:
            for k in sea.sec[s.lower()]: sea.read.add((s.lower(), k))
    else:
        out['sea'] = None
    pond = ini_res('pond')  # Pond.ini: [LiquidPondParams] (0x00AFACD0); [FrozenPondParams] is never read by the exe
    if pond is not None:
        inis['Pond'] = pond
        out['pond'] = {s: {k: (wtof(v) if _num.match(v) else v) for k, v in pond.sec[s.lower()].items()}
                       for s in pond.order}
        for s in pond.order:
            for k in pond.sec[s.lower()]: pond.read.add((s.lower(), k))
            if s.lower() != 'liquidpondparams':
                out['ignored'].append(f'dead section Pond [{s}] (never read by the exe)')
    else:
        out['pond'] = None

    # ---- report: unread keys per file, dead keys, ignored resources
    for nm, ini in inis.items():
        u = ini.unread()
        if u: out['unreadKeys'][nm] = u
        for s in ini.order:
            for k in ini.sec[s.lower()]:
                if k in DEAD_KEYS or k.startswith('frozenpond'):
                    out['ignored'].append(f'dead key {nm} [{s}] {k} (never read by the exe)')
        for d in ini.dup_sections:
            out['notes'].append(f'{nm}: duplicate section [{d}] ignored (engine reads the first)')
    names = {}
    for r in rs:
        if r['t'] == T_NMAP:
            d = r['data']; n, = struct.unpack_from('<I', d, 4); p = 8
            for _ in range(n):
                k, = struct.unpack_from('<Q', d, p); p += 8
                l, = struct.unpack_from('<I', d, p); p += 4
                names[k] = d[p:p + l].decode('latin1'); p += l
    for nm in ['Sky_Sun', 'Sky_SunHalo', 'pond', 'Sky_Moon', 'Sky_Stars'] + VARIANT_NAMES:
        names.setdefault(fnv64(nm), nm)
    lite = 0
    for r in rs:
        if (r['t'], r['i']) in used or r['t'] == T_NMAP:
            continue
        if r['t'] == T_LITE:
            lite += 1; continue
        nm = names.get(r['i'], f'{r["i"]:016X}')
        why = {T_TEX: 'texture (cannot be reproduced by an in-memory preset; keep the package)',
               T_INI: 'INI not read by the lighting loaders (world params, pond, variant or other)'}
        out['ignored'].append(f'{r["t"]:08X}:{r["g"]:08X}:{r["i"]:016X} {nm}: {why.get(r["t"], "other resource")}')
    if lite:
        out['ignored'].append(f'{lite} LITE (03B4C61D) lamp resources: out of scope (lamps phase)')
    return out

def summary(o):
    lines = [o['source']]
    tot = 0
    for W in o['weathers']:
        cs = [len(c) if c else 0 for c in W['curves']]
        cl = [[len(c) if c else 0 for c in L] for L in W['clouds']]
        n = sum(cs) + sum(map(sum, cl)); tot += n
        lines.append(f"  {W['index']} {W['skyName']:<12} {W['source']:<22} keys={n:5d} curves={cs} clouds={cl}")
    lines.append(f'  total keys {tot}')
    return '\n'.join(lines)

if __name__ == '__main__':
    o = convert(sys.argv[1])
    with open(sys.argv[2], 'w', encoding='utf-8') as f:
        json.dump(o, f, indent=1)
    print(summary(o))
