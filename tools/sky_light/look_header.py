"""Turn a look JSON (look_convert.py) into a C++ header of Sky & Light look data (features/sky_light_data.h types).

Run with: python -I tools/sky_light/look_header.py <in.json> <name> <out.h>
  name: the C++ namespace of the look (EtherealGlow, DirectorsCut).
Only the packages listed in META are accepted (pinned by sha256); the values are converted to the units the engine
holds (TS3W.exe 1.67.2), so the header is written as is by the hooks.
"""
import json, math, struct, sys

META = {
    '454ba6d27c37d8cb8d633b5c5a97bb373c3e78cd38e42605db347aa71d780908': {
        'name': 'Ethereal Glow'},
    'aea5fc1c79622ec5139ba0e6046bbc361a5363e74ff3044beab03c634e7a74ef': {
        'name': "Director's Cut"},
}
SLOTS = 131


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def bits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


DEG2RAD = struct.unpack('<f', struct.pack('<I', 0x3C8EFA35))[0]  # 0x010740A4


def lit(x):
    x = f32(x)
    assert math.isfinite(x), x
    s = '%.9g' % x
    assert f32(float(s)) == x and bits(f32(float(s))) == bits(x), s
    if 'e' not in s and '.' not in s and 'n' not in s:
        s += '.0'
    return s + 'f'


# Sea.ini [MiscSeaParams] -> the sea object (WorldManager+0x60) as the parser 0x00C0C1E0 stores them; SunStretchFactor
# is held as 1.0f / x (divss) in lane x of +0x1E0. Water bodies (0x00B5F530) take the same keys at sky_light_data.h BodyOff.
SEA = [('level1scaleu', 0x170), ('level1scalev', 0x174), ('level2scaleu', 0x178), ('level2scalev', 0x17C),
       ('noisescaleu', 0x180), ('noisescalev', 0x184), ('miplookupscaleu', 0x188), ('miplookupscalev', 0x18C),
       ('level1timescale', 0x190), ('level2timescale', 0x194), ('level1normalscale', 0x1A0),
       ('level2normalscale', 0x1A4), ('shoredepthstart', 0x1A8), ('shoredepthend', 0x1AC),
       ('level1waterangle', 0x1B0), ('level2waterangle', 0x1B4), ('refractiondistortionscale', 0x1BC),
       ('sunstretchfactor', 0x1E0), ('bigwave1angle', 0x27C), ('bigwave2angle', 0x280), ('bigwave1height', 0x284),
       ('bigwave2height', 0x288), ('bigwave1timescale', 0x28C), ('bigwave2timescale', 0x290),
       ('bigwave1worldscale', 0x294), ('bigwave2worldscale', 0x298), ('waterdepthfactor', 0x29C),
       ('minimumtimerate', 0x2C0), ('clocktimescale', 0x2C4)]
# Pond.ini [LiquidPondParams] -> the lot pond globals, as offsets from 0x011EB800 (0x00AFACD0, 0x00AFAA10)
POND = [('level1timescale', 0x10), ('level2timescale', 0x14), ('level1scaleu', 0x20), ('level1scalev', 0x24),
        ('level2scaleu', 0x28), ('level2scalev', 0x2C), ('level1normalscale', 0x30), ('level2normalscale', 0x34),
        ('minimumtimerate', 0x70), ('clocktimescale', 0x74)]


def water_writes(ini, section, fields):
    """A whole-file override: every key the parser reads must be in the package (a missing one would be the exe's
    default, not the world's), in float32 as wcstod then a float cast gives it."""
    if not ini:
        return []
    sec = {k.lower(): v for k, v in next((v for s, v in ini.items() if s.lower() == section.lower()), {}).items()}
    missing = [k for k, _ in fields if k not in sec]
    assert not missing, f'[{section}] lacks {missing}: a partial file is not supported'
    out = []
    for k, off in fields:
        v = f32(sec[k])
        if k == 'sunstretchfactor':
            v = f32(1.0 / v)  # a float / float quotient rounded once to float: divss
        out.append((off, v))
    return out


def check_curve(keys, label):
    assert len(keys) >= 2, f'{label}: fewer than 2 keys (the evaluator returns red)'
    for k in keys:
        assert len(k) == 5 and all(math.isfinite(v) and f32(v) == v for v in k), f'{label}: bad key {k}'
    assert all(a[0] < b[0] for a, b in zip(keys, keys[1:])), f'{label}: times not strictly increasing'


def sky_writes(sc, defaulted=()):
    """FUN_00C128C0's stores, in float32 as the parser computes them. Never written: 0x9B8 HorizonLightMinimum (Apex
    LiftMoon owns it), 0x9A0 EnableMoonHalo, 0x9A8 MoonDegreeOffset, 0x9E4 HeatShimmerDistance, 0x9DC
    WeatherRandomizeInterval (which weather the game picks, not how it looks), and every key the mod does not set
    (defaulted: the world's own SkyCommon value stays, e.g. Isla Paradiso's under-sea fog)."""
    w = [(0x994, f32(sc['SunRadius'] * f32(10.0))), (0x998, f32(sc['SunHaloRadius'] * f32(10.0))),
         (0x99C, f32(sc['MoonRadius'] * f32(10.0))), (0x9A4, f32(sc['SunDegreeOffset'] * DEG2RAD)),
         (0x9AC, sc['StarfieldDegreeOffset']), (0x9B0, sc['MoonReflectionFactor']),
         (0x9B4, sc['HorizonLightSkewFactor']), (0x9BC, sc['SunsetDimmingSpeed']),
         (0x9C4, sc['SunriseTime']), (0x9C0, sc['SunsetTime']), (0x9D0, sc['SunDominanceTime'])]
    step = f32(sc['SunDegreeMovementStep'] * DEG2RAD)
    x = f32(sc['SunDegreeMovementBlendThreshold'] * DEG2RAD)
    # 0xC12C81..0xC12D26: v = (sign of -0 - x) ? x : 0, then (sign of step - v) ? step : v
    v = x if bits(f32(-0.0 - x)) >> 31 else 0.0
    thr = step if bits(f32(step - v)) >> 31 else v
    w += [(0x9D4, step), (0x9D8, thr), (0x9E8, sc['BloomThreshold']), (0x9EC, sc['BloomSlope']),
          (0x7C0, sc['UnderSeaFogStartDist']), (0x7C4, sc['UnderSeaFogEndDist']),
          (0x7C8, sc['UnderSeaFogFalloffPower'])]
    assert not {o for o, _ in w} & {0x9B8, 0x9A0, 0x9A8, 0x9E4, 0x9DC}
    keys = {0x994: ['SunRadius'], 0x998: ['SunHaloRadius'], 0x99C: ['MoonRadius'], 0x9A4: ['SunDegreeOffset'],
            0x9AC: ['StarfieldDegreeOffset'], 0x9B0: ['MoonReflectionFactor'], 0x9B4: ['HorizonLightSkewFactor'],
            0x9BC: ['SunsetDimmingSpeed'], 0x9C4: ['SunriseTime'], 0x9C0: ['SunsetTime'], 0x9D0: ['SunDominanceTime'],
            0x9D4: ['SunDegreeMovementStep'], 0x9D8: ['SunDegreeMovementStep', 'SunDegreeMovementBlendThreshold'],
            0x9E8: ['BloomThreshold'], 0x9EC: ['BloomSlope'], 0x7C0: ['UnderSeaFogStartDist'],
            0x7C4: ['UnderSeaFogEndDist'], 0x7C8: ['UnderSeaFogFalloffPower']}
    assert set(keys) == {o for o, _ in w}
    return [(o, v) for o, v in w if not all(k in defaulted for k in keys[o])]


LIGHT = [(0x00, 'BloomRampThreshold'), (0x04, 'BloomRampIntensity'), (0x10, 'LightProbeSaturation'),
         (0x14, 'GrayscaleProbeIntensity'), (0x40, 'AmbientProbeScale'), (0x48, 'SunlightScale')]
GAMMA = [(f32(0.4), f32(0.4), f32(0.4)), (f32(1.84), f32(0.4), f32(0.4))]  # exe defaults, sections 0 and 1


def main(src, name, dst):
    o = json.load(open(src, encoding='utf-8'))
    meta = META.get(o.get('sourceSha256'))
    if meta is None:
        sys.exit(f'refused: {o.get("sourceSha256")} is not a known look package')
    slots = [None] * SLOTS
    curves = []  # (slot, keys)
    weather = []
    for W in o['weathers']:
        w = W['index']
        for k, c in enumerate(W['curves']):
            if c is not None:
                check_curve(c, f'w{w} k{k}'); slots[11 + w * 26 + k] = c
        for L in (0, 1):
            for j, c in enumerate(W['clouds'][L]):
                if c is not None:
                    check_curve(c, f'w{w} L{L} c{j}'); slots[1 + w * 26 + 2 * j + L] = c
        if W['misc'] is not None:
            b = 0x10 + w * 0x1A0
            m = W['misc']
            weather += [(b + 0x190, m['StarIntensity']), (b + 0x194, m['ManmadeLightIntensity']),
                        (b + 0x19C, m['DaytimeBloom'])]  # +0x198 ProbabilityWeight: which weather, not its look
            for L in (0, 1):
                weather += [(b + 0x160 + L * 4, W['cloudVis'][L]), (b + 0x168 + L * 4, W['cloudSharp'][L]),
                            (b + 0x170 + L * 0x10, W['scroll'][L][0]), (b + 0x174 + L * 0x10, W['scroll'][L][1])]
    assert slots[0] is None and all(slots[1 + w * 26 + s] is None for w in range(5) for s in range(22, 26))
    sky = sky_writes(o['skyCommon'], o.get('skyCommonDefaulted', ())) if o.get('skyCommon') else []
    light = []
    if o.get('lighting'):
        for n, sec in enumerate(o['lighting']):
            g = (f32(sec['GammaCurveRed']), f32(sec['GammaCurveGreen']), f32(sec['GammaCurveBlue']))
            assert g == GAMMA[n], f'section {n} gamma {g}: the look would need GammaCurve, which is not written'
            light.append([(off, sec[key]) for off, key in LIGHT])
    sea = water_writes(o.get('sea'), 'MiscSeaParams', SEA)
    pond = water_writes(o.get('pond'), 'LiquidPondParams', POND)
    for off, v in weather + sky + [x for s in light for x in s] + sea + pond:
        assert math.isfinite(v) and f32(v) == v, (off, v)

    out = ['#pragma once',
           "// Generated by tools/sky_light/look_header.py from the style's source package " f'(sha256 {o["sourceSha256"]}): do not edit.',
           '// Included by sky_light_data.h.', '', f'namespace SkyLight::{name} {{', '',
           'alignas(16) inline constexpr Key kKeys[] = {']
    starts = {}
    n = 0
    for i, c in enumerate(slots):
        if c is None:
            continue
        starts[i] = (n, n + len(c))
        for t, r, g, b, a in c:
            out.append(f'    {{{{{lit(r)}, {lit(g)}, {lit(b)}, {lit(a)}}}, {lit(t)}, {{}}}},')
        n += len(c)
    out += ['};', f'static_assert(sizeof(kKeys) / sizeof(Key) == {n});', '',
            f'inline constexpr CurveRef kSlots[kSlotCount] = {{']
    for i in range(SLOTS):
        out.append(f'    {{kKeys + {starts[i][0]}, kKeys + {starts[i][1]}}},' if i in starts else '    {nullptr, nullptr},')
    out += ['};', '']
    def table(nm, rows):
        if not rows:
            return [f'inline constexpr FieldWrite {nm}[1] = {{{{0, 0.0f}}}};', f'inline constexpr int {nm}Count = 0;']
        return ([f'inline constexpr FieldWrite {nm}[] = {{'] + [f'    {{0x{off:03X}, {lit(v)}}},' for off, v in rows] +
                ['};', f'inline constexpr int {nm}Count = {len(rows)};'])
    out += table('kWeather', weather) + [''] + table('kSky', sky) + ['']
    out += table('kSea', sea) + [''] + table('kPond', pond) + ['']
    # every SkyCommon value in INI units (set: the package has the key), for SkyWrites and a style's [sky] export
    ini = o.get('skyCommon') or {}
    defaulted = set(o.get('skyCommonDefaulted', ()))
    for k, v in ini.items():
        assert math.isfinite(v) and f32(v) == v, (k, v)
    if ini:
        out += ['inline constexpr SkyIni kSkyIni[] = {'] + [
            f'    {{"{k}", {lit(v)}, {"false" if k in defaulted else "true"}}},' for k, v in ini.items()] + [
            '};', f'inline constexpr int kSkyIniCount = {len(ini)};', '']
    else:
        out += ['inline constexpr SkyIni kSkyIni[1] = {{"", 0.0f, false}};', 'inline constexpr int kSkyIniCount = 0;', '']
    if light:
        out.append('inline constexpr FieldWrite kLighting[2][kLightingFields] = {')
        for s in light:
            out.append('    {' + ', '.join(f'{{0x{off:02X}, {lit(v)}}}' for off, v in s) + '},')
        out += ['};', 'inline constexpr bool kHasLighting = true;']
    else:
        out += ['inline constexpr FieldWrite kLighting[2][kLightingFields] = {};', 'inline constexpr bool kHasLighting = false;']
    out += ['', f'inline constexpr LookMeta kMeta = {{"{meta["name"]}", "{o["sourceSha256"]}", {n}}};', '', f'}} // namespace SkyLight::{name}', '']
    with open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out))
    print(f'{name}: {n} keys, {sum(c is not None for c in slots)} curves, weather {len(weather)}, sky {len(sky)}, '
          f'lighting {len(light)} sections, sea {len(sea)}, pond {len(pond)}')


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
