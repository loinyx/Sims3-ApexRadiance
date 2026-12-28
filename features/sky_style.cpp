// Sky styles: style ids, Edits in TOML, style files, SkyWrites and Compile (see sky_style.h). Credits: @loinyx
#include "sky_style.h"
#include "night_colour.h"
#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <format>
#include <initializer_list>
#include <mutex>
#include <tuple>

namespace SkyLight {
namespace {

constexpr const char* kCurve[12] = {"SunColor",     "HaloColor",     "SkyDark",          "SkyLight",   "HorizonDark",   "HorizonLight",
                                    "SunMoonLight", "AmbientSkyTop", "AmbientSkyBottom", "WaterColor", "SunMoonColor", "FogDistance"};
constexpr const char* kCloud[2][5] = {
    {"clouds1.ColorWRTSunDark", "clouds1.ColorWRTSunLight", "clouds1.ColorWRTHorizonDark", "clouds1.ColorWRTHorizonLight", "clouds1.ColorWRTShadow"},
    {"clouds2.ColorWRTSunDark", "clouds2.ColorWRTSunLight", "clouds2.ColorWRTHorizonDark", "clouds2.ColorWRTHorizonLight", "clouds2.ColorWRTShadow"}};
constexpr std::string_view kBuiltin = "builtin:", kFile = "file:";
constexpr size_t kMaxEntries = 512, kMaxKeys = 256, kMaxText = 200;

bool Num(const toml::node& n, float& out) {
    const auto d = n.value<double>();
    if (!d || !std::isfinite(*d) || std::fabs(*d) >= 1e6 || n.is_boolean()) return false;
    out = static_cast<float>(*d);
    return true;
}
bool Nums(const toml::node& n, float* out, size_t count) {
    const toml::array* a = n.as_array();
    if (!a || a->size() != count) return false;
    for (size_t i = 0; i < count; i++)
        if (!Num(*a->get(i), out[i])) return false;
    return true;
}
std::string Text(const toml::node* n) {
    const auto s = n ? n->value<std::string>() : std::nullopt;
    return s && s->size() <= kMaxText ? *s : std::string();
}

} // namespace

std::string StyleId(std::string_view saved) {
    if (saved.size() > kMaxText) return {};
    if (saved.starts_with(kBuiltin)) return FindBuiltin(saved) ? std::string(saved) : std::string();
    if (saved.starts_with(kFile)) { // a file name in the Sky styles folder, never a path
        const std::string_view name = saved.substr(kFile.size());
        if (name.empty() || name == "." || name == ".." || name.find_first_of("\\/:*?\"<>|") != std::string_view::npos) return {};
        return std::string(saved);
    }
    for (const Look& l : kLooks)
        if (saved == l.id) return std::string(kBuiltin) + l.id;
    return {};
}

const Look* FindBuiltin(std::string_view style) {
    if (!style.starts_with(kBuiltin)) return nullptr;
    style.remove_prefix(kBuiltin.size());
    for (const Look& l : kLooks)
        if (style == l.id) return &l;
    return nullptr;
}

int CurveSlot(std::string_view name) {
    for (int k = 0; k < 12; k++)
        if (name == kCurve[k]) return 10 + k;
    for (int L = 0; L < 2; L++)
        for (int j = 0; j < 5; j++)
            if (name == kCloud[L][j]) return 2 * j + L;
    return -1;
}
const char* CurveName(int slot) {
    if (slot >= 10 && slot < 22) return kCurve[slot - 10];
    if (slot >= 0 && slot < 10) return kCloud[slot & 1][slot / 2];
    return nullptr;
}

bool ValidCurve(const CurveEdit& c) {
    if (c.weather < 0 || c.weather > 4 || !CurveName(c.curve) || c.keys.size() < 2 || c.keys.size() > kMaxKeys - (c.wrap ? 2 : 0)) return false;
    for (size_t i = 0; i < c.keys.size(); i++) {
        const Key& k = c.keys[i];
        if (!std::isfinite(k.t) || (i && !(c.keys[i - 1].t < k.t)) || (c.wrap && !(k.t >= 0.0f && k.t < 24.0f))) return false;
        for (float v : k.rgba)
            if (!std::isfinite(v)) return false;
    }
    return true;
}

namespace {
bool ParseKey(const std::string& s, uint64_t max, uint64_t& out) {
    if (s.empty() || s.size() > 20) return false;
    const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    uint64_t v = 0;
    for (size_t i = hex ? 2 : 0; i < s.size(); i++) {
        const char c = s[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        const uint64_t base = hex ? 16 : 10;
        if (d < 0 || v > (max - static_cast<uint64_t>(d)) / base) return false;
        v = v * base + static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}
std::string HexKey(uint64_t v, int digits) {
    std::string s(static_cast<size_t>(digits), '0');
    for (int i = digits - 1; i >= 0; i--, v >>= 4) s[static_cast<size_t>(i)] = "0123456789ABCDEF"[v & 15];
    return "0x" + s;
}
} // namespace

bool LampKey(const LampEdit& e, uint64_t& inst, uint32_t& group) {
    uint64_t g = 0;
    if (!ParseKey(e.inst, ~0ull, inst) || !ParseKey(e.group.empty() ? "0" : e.group, 0xFFFFFFFFull, g)) return false;
    group = static_cast<uint32_t>(g);
    return true;
}

const LampEdit* FindLampEdit(const Edits& e, uint64_t inst, uint32_t group) {
    const LampEdit* found = nullptr;
    for (const LampEdit& l : e.lamps) { // (the last row of a lamp wins, as Compile)
        uint64_t i;
        uint32_t g;
        if (LampKey(l, i, g) && i == inst && g == group) found = &l;
    }
    return found;
}

void SetLampEdit(Edits& e, uint64_t inst, uint32_t group, const LampEdit* edit) {
    std::erase_if(e.lamps, [&](const LampEdit& l) {
        uint64_t i;
        uint32_t g;
        return LampKey(l, i, g) && i == inst && g == group;
    });
    if (!edit || (!edit->hasColor && edit->brightness == 1.0f && edit->reach == 1.0f)) return;
    LampEdit l = *edit;
    l.inst = HexKey(inst, 16);
    l.group = HexKey(group, 8);
    e.lamps.push_back(std::move(l));
}

Edits EditsFromToml(const toml::table& t) {
    Edits e;
    const auto put = [&](std::string key, const toml::node& n) {
        if (e.values.size() >= kMaxEntries) return;
        Edits::Value v;
        if (const auto b = n.value_exact<bool>()) {
            v.v = {*b ? 1.0f : 0.0f};
            v.isBool = true;
        } else if (const toml::array* a = n.as_array()) {
            if (a->empty() || a->size() > 4) return;
            for (const toml::node& x : *a) {
                float f;
                if (!Num(x, f)) return;
                v.v.push_back(f);
            }
        } else {
            float f;
            if (!Num(n, f)) return;
            v.v = {f};
        }
        e.values.insert_or_assign(std::move(key), std::move(v));
    };
    for (const char* group : {"day", "sky", "weatherChance", "pictures", "lamps"})
        if (const toml::table* g = t[group].as_table())
            for (auto&& [k, n] : *g)
                if (!k.str().empty() && k.str().size() <= kMaxText) put(std::string(group) + "." + std::string(k.str()), n);
    for (const char* k : {"fullMoon", "weatherEvery"})
        if (const toml::node* n = t.get(k)) put(k, *n);
    if (const toml::array* a = t["curve"].as_array())
        for (const toml::node& n : *a) {
            const toml::table* c = n.as_table();
            const toml::array* keys = c ? (*c)["keys"].as_array() : nullptr;
            if (!keys || e.curves.size() >= kMaxEntries || keys->size() > kMaxKeys) continue;
            CurveEdit ce;
            ce.weather = (*c)["weather"].value_or(-1);
            ce.curve = CurveSlot(Text(c->get("curve")));
            ce.wrap = (*c)["wrap"].value_or(false);
            bool ok = true;
            for (const toml::node& k : *keys) {
                float v[5];
                if (!(ok = Nums(k, v, 5))) break;
                ce.keys.push_back({{v[1], v[2], v[3], v[4]}, v[0], {}});
            }
            if (ok && ValidCurve(ce)) e.curves.push_back(std::move(ce));
        }
    if (const toml::array* a = t["lamp"].as_array())
        for (const toml::node& n : *a) {
            const toml::table* l = n.as_table();
            if (!l || e.lamps.size() >= kMaxEntries) continue;
            LampEdit le;
            le.inst = Text(l->get("inst"));
            le.group = Text(l->get("group"));
            const toml::node* col = l->get("color");
            const toml::node* br = l->get("brightness");
            const toml::node* re = l->get("reach");
            if (le.inst.empty() || (col && !Nums(*col, le.color, 3)) || (br && !Num(*br, le.brightness)) || (re && !Num(*re, le.reach))) continue;
            le.hasColor = col != nullptr;
            e.lamps.push_back(std::move(le));
        }
    return e;
}

void KeepListedDeletes(std::vector<std::string>& pending, const toml::array& listed) {
    std::erase_if(pending, [&](const std::string& id) { return std::none_of(listed.begin(), listed.end(), [&](const toml::node& n) { return n.value<std::string>() == id; }); });
}
void AdoptListedDeletes(std::vector<std::string>& pending, const toml::array& listed, std::string_view chosen) {
    // a pending delete means this is not the settings file but an Undo in a session that started without the table
    if (!pending.empty()) return KeepListedDeletes(pending, listed);
    for (const toml::node& n : listed)
        if (const auto id = n.value<std::string>(); id && id->starts_with("file:") && *id != chosen && std::find(pending.begin(), pending.end(), *id) == pending.end())
            pending.push_back(*id);
}
toml::array DeletesToToml(const std::vector<std::string>& pending) {
    toml::array a;
    for (const std::string& id : pending) a.push_back(id);
    return a;
}

toml::table EditsToToml(const Edits& e) {
    toml::table t;
    for (const auto& [key, v] : e.values) {
        toml::table* dst = &t;
        std::string name = key;
        if (const size_t dot = key.find('.'); dot != std::string::npos) {
            const std::string group = key.substr(0, dot);
            if (!t.contains(group)) t.insert(group, toml::table{});
            dst = t[group].as_table();
            name = key.substr(dot + 1);
        }
        if (!dst || v.v.empty()) continue;
        if (v.isBool) dst->insert_or_assign(name, v.v[0] != 0.0f);
        else if (v.v.size() == 1) dst->insert_or_assign(name, static_cast<double>(v.v[0]));
        else {
            toml::array a;
            for (float f : v.v) a.push_back(static_cast<double>(f));
            dst->insert_or_assign(name, std::move(a));
        }
    }
    if (!e.curves.empty()) {
        toml::array curves;
        for (const CurveEdit& c : e.curves) {
            toml::array keys;
            for (const Key& k : c.keys) keys.push_back(toml::array{k.t, k.rgba[0], k.rgba[1], k.rgba[2], k.rgba[3]});
            toml::table row{{"weather", c.weather}, {"curve", CurveName(c.curve) ? CurveName(c.curve) : ""}, {"keys", std::move(keys)}};
            if (c.wrap) row.insert("wrap", true);
            curves.push_back(std::move(row));
        }
        t.insert("curve", std::move(curves));
    }
    if (!e.lamps.empty()) {
        toml::array lamps;
        for (const LampEdit& l : e.lamps) {
            toml::table row{{"inst", l.inst}, {"group", l.group}, {"brightness", l.brightness}, {"reach", l.reach}};
            if (l.hasColor) row.insert("color", toml::array{l.color[0], l.color[1], l.color[2]});
            lamps.push_back(std::move(row));
        }
        t.insert("lamp", std::move(lamps));
    }
    return t;
}

bool SkyWriteAllowed(uint16_t off) { return off != 0x9B8 && off != 0x9A0 && off != 0x9A8 && off != 0x9E4; }

std::vector<FieldWrite> SkyWrites(const SkyIni* ini, int n) {
    const auto at = [&](const char* k) -> const SkyIni* {
        for (int i = 0; i < n; i++)
            if (std::strcmp(ini[i].key, k) == 0) return &ini[i];
        return nullptr;
    };
    const auto v = [&](const char* k) {
        const SkyIni* e = at(k);
        return e ? e->v : 0.0f;
    };
    // float x float is exact in double, so these round as python's f32(double product); DEG2RAD is the exe's 0x010740A4
    const float deg = std::bit_cast<float>(0x3C8EFA35u);
    const float step = v("SunDegreeMovementStep") * deg, x = v("SunDegreeMovementBlendThreshold") * deg;
    const float lo = std::signbit(-0.0f - x) ? x : 0.0f; // 0xC12C81..0xC12D26: only the sign bits decide
    const float thr = std::signbit(step - lo) ? step : lo;
    struct W {
        uint16_t off;
        float value;
        const char* key;
        const char* key2;
    };
    const W w[] = {{0x994, v("SunRadius") * 10.0f, "SunRadius", nullptr},
                   {0x998, v("SunHaloRadius") * 10.0f, "SunHaloRadius", nullptr},
                   {0x99C, v("MoonRadius") * 10.0f, "MoonRadius", nullptr},
                   {0x9A4, v("SunDegreeOffset") * deg, "SunDegreeOffset", nullptr},
                   {0x9AC, v("StarfieldDegreeOffset"), "StarfieldDegreeOffset", nullptr},
                   {0x9B0, v("MoonReflectionFactor"), "MoonReflectionFactor", nullptr},
                   {0x9B4, v("HorizonLightSkewFactor"), "HorizonLightSkewFactor", nullptr},
                   {0x9BC, v("SunsetDimmingSpeed"), "SunsetDimmingSpeed", nullptr},
                   {0x9C4, v("SunriseTime"), "SunriseTime", nullptr},
                   {0x9C0, v("SunsetTime"), "SunsetTime", nullptr},
                   {0x9D0, v("SunDominanceTime"), "SunDominanceTime", nullptr},
                   {0x9D4, step, "SunDegreeMovementStep", nullptr},
                   {0x9D8, thr, "SunDegreeMovementStep", "SunDegreeMovementBlendThreshold"},
                   {0x9E8, v("BloomThreshold"), "BloomThreshold", nullptr},
                   {0x9EC, v("BloomSlope"), "BloomSlope", nullptr},
                   {0x7C0, v("UnderSeaFogStartDist"), "UnderSeaFogStartDist", nullptr},
                   {0x7C4, v("UnderSeaFogEndDist"), "UnderSeaFogEndDist", nullptr},
                   {0x7C8, v("UnderSeaFogFalloffPower"), "UnderSeaFogFalloffPower", nullptr}};
    std::vector<FieldWrite> out;
    for (const W& f : w) {
        const SkyIni* a = at(f.key);
        const SkyIni* b = f.key2 ? at(f.key2) : nullptr;
        if (SkyWriteAllowed(f.off) && ((a && a->set) || (b && b->set))) out.push_back({f.off, f.value});
    }
    return out;
}

std::string DayKey(int slider, int part, int pick) { return std::string("day.") + kDaySliderKey[slider] + "." + kPartKey[part] + "." + kWeatherKey[pick]; }

namespace {
bool DayEntry(const Edits& e, int slider, int part, int pick, float& v) {
    const auto it = e.values.find(DayKey(slider, part, pick));
    if (it == e.values.end() || it->second.isBool || it->second.v.size() != 1) return false;
    v = std::clamp(it->second.v[0], slider == kWarmth ? -1.0f : 0.0f, slider == kWarmth ? 1.0f : 2.0f);
    return true;
}
} // namespace

float DayValue(const Edits& e, int slider, int part, int w) {
    float v = DayNeutral(slider);
    if (slider == kSunlight && part == kNight) return v;
    if (!(w >= 0 && w < 4 && DayEntry(e, slider, part, w + 1, v))) DayEntry(e, slider, part, 0, v);
    return v;
}

float DayShown(const Edits& e, int slider, int part, int pick, bool* differs) {
    if (differs) {
        *differs = false;
        for (int w = 1; w < 4; w++) *differs = *differs || DayValue(e, slider, part, w) != DayValue(e, slider, part, 0);
    }
    if (pick > 0) return DayValue(e, slider, part, pick - 1);
    float v = DayNeutral(slider);
    DayEntry(e, slider, part, 0, v);
    return v;
}

void SetDay(Edits& e, int slider, int part, int pick, float v) {
    if (pick == 0)
        for (int w = 1; w < 5; w++) e.values.erase(DayKey(slider, part, w));
    // a weather's own value equal to all's is not kept either
    float all = DayNeutral(slider);
    if (pick > 0) DayEntry(e, slider, part, 0, all);
    if (v == (pick > 0 ? all : DayNeutral(slider))) e.values.erase(DayKey(slider, part, pick));
    else e.values.insert_or_assign(DayKey(slider, part, pick), Edits::Value{{v}, false});
}

bool DayChanged(const Edits& e, int part, int pick) {
    for (int k = 0; k < kDaySliderCount; k++)
        if (pick == 0 ? e.values.count(DayKey(k, part, 0)) || e.values.count(DayKey(k, part, 1)) || e.values.count(DayKey(k, part, 2)) ||
                            e.values.count(DayKey(k, part, 3)) || e.values.count(DayKey(k, part, 4))
                      : DayValue(e, k, part, pick - 1) != DayNeutral(k))
            return true;
    return false;
}

void ResetDay(Edits& e, int part, int pick) {
    for (int k = 0; k < kDaySliderCount; k++) {
        if (pick == 0)
            for (int w = 0; w < 5; w++) e.values.erase(DayKey(k, part, w));
        else
            SetDay(e, k, part, pick, DayNeutral(k)); // the style's value, also where all weathers differ from it
    }
}

void PartWeights(float c, float w[kPartCount]) {
    c = std::fmod(c, 24.0f);
    if (c < 0.0f) c += 24.0f;
    w[kDawn] = w[kDay] = w[kDusk] = w[kNight] = 0.0f;
    const auto blend = [&](int a, int b, float t0, float t1) {
        const float f = (c - t0) / (t1 - t0);
        w[a] = 1.0f - f;
        w[b] = f;
    };
    if (c < 4.5f || c >= 19.5f) w[kNight] = 1.0f;
    else if (c < 6.0f) blend(kNight, kDawn, 4.5f, 6.0f);
    else if (c < 8.0f) blend(kDawn, kDay, 6.0f, 8.0f);
    else if (c < 16.0f) w[kDay] = 1.0f;
    else if (c < 18.0f) blend(kDay, kDusk, 16.0f, 18.0f);
    else blend(kDusk, kNight, 18.0f, 19.5f);
}

int PartAt(float c) {
    float w[kPartCount];
    PartWeights(c, w);
    return static_cast<int>(std::max_element(w, w + kPartCount) - w);
}

void WarmthFactors(float a, float m[3]) {
    static constexpr float kWarm[3] = {1.25f, 1.00f, 0.72f}, kCool[3] = {0.85f, 0.97f, 1.30f};
    for (int i = 0; i < 3; i++) m[i] = a == 0.0f ? 1.0f : a > 0.0f ? std::pow(kWarm[i], a) : std::pow(kCool[i], -a);
}

void WarmthShift(float* rgb, float a) {
    if (a == 0.0f || !(rgb[0] >= 0.0f && rgb[1] >= 0.0f && rgb[2] >= 0.0f)) return;
    const float y = NightColour::Luma(rgb);
    float m[3], d[3];
    WarmthFactors(a, m);
    for (int i = 0; i < 3; i++) d[i] = rgb[i] * m[i];
    const float y2 = NightColour::Luma(d);
    if (!(y > 0.0f && y2 > 0.0f)) return;
    for (int i = 0; i < 3; i++) rgb[i] = d[i] * (y / y2);
}

float DuskWarp(float c, float speed) {
    if (speed == 1.0f || !(c > 18.0f && c < 21.0f)) return c;
    const float m = std::min(1.5f / std::clamp(speed, 0.5f, 2.0f), 2.5f), u = c - 18.0f;
    return 18.0f + (u <= 1.5f ? u * (m / 1.5f) : m + (u - 1.5f) * ((3.0f - m) / 1.5f));
}

int NightStep(const Edits& e) { return static_cast<int>(std::lround(std::clamp(SkyValue(e, "sky.nightBrightness", 0.0f), -2.0f, 2.0f))); }
void SetNightStep(Edits& e, int step) { SetSky(e, "sky.nightBrightness", static_cast<float>(std::clamp(step, -2, 2)), 0.0f); }

void NightBrightness(Key& key, int w, int k, int step, bool ramp) {
    float part[kPartCount];
    PartWeights(key.t, part);
    if (step == 0 || (k != 7 && k != 8) || w < 0 || w > 4 || !(part[kNight] >= (ramp ? 1e-6f : 1.0f))) return;
    // Director's Cut source night ambient (0..255): its default variant per weather; darker / brighter the same in every weather
    static constexpr int kTop[5] = {45, 45, 40, 40, 40}, kBottom[5] = {30, 30, 35, 30, 30};
    const int b = k == 7 ? kTop[w] : kBottom[w], to = step < 0 ? (k == 7 ? 1 : 0) : (k == 7 ? 95 : 70);
    const float bf = static_cast<float>(b / 255.0), tf = static_cast<float>(to / 255.0), ratio = static_cast<float>(static_cast<double>(to) / b);
    const float a = static_cast<float>(std::min(std::abs(step), 2)) * 0.5f * part[kNight];
    for (int i = 0; i < 3; i++) { // alpha kept
        const float t = key.rgba[i] == bf ? tf : key.rgba[i] * ratio;
        key.rgba[i] = a == 1.0f ? t : key.rgba[i] + (t - key.rgba[i]) * a;
    }
}

bool BakeCurve(const Key* begin, const Key* end, const float gain[kPartCount], const float warm[kPartCount], bool fog, std::vector<Key>& out,
               const BakeMods& mods) {
    const auto valid = [](const std::vector<Key>& keys) {
        bool ok = keys.size() >= 2 && keys.size() <= 4096;
        for (size_t i = 0; ok && i < keys.size(); i++) {
            ok = std::isfinite(keys[i].t) && (!i || keys[i - 1].t < keys[i].t);
            for (float v : keys[i].rgba) ok = ok && std::isfinite(v);
        }
        return ok;
    };
    if (end - begin > 4096) return false;
    out.assign(begin, end);
    if (!valid(out)) return false;
    if (mods.dusk != 1.0f) { // the same re-timing for every day copy of a wrapped curve (c = t mod 24)
        for (Key& k : out) {
            float c = std::fmod(k.t, 24.0f);
            if (c < 0.0f) c += 24.0f;
            k.t += DuskWarp(c, mods.dusk) - c;
        }
        out.erase(std::unique(out.begin(), out.end(), [](const Key& a, const Key& b) { return b.t - a.t < 1e-4f; }), out.end());
        if (!valid(out)) return false;
    }
    bool varies = false, tinted = false, shifted = false;
    for (int p = 0; p < kPartCount; p++)
        for (int i = 0; i < 3; i++) {
            tinted = tinted || mods.part[p][i] != 1.0f, varies = varies || mods.part[p][i] != mods.part[0][i];
            shifted = shifted || mods.shift[p][i] != 0.0f, varies = varies || mods.shift[p][i] != mods.shift[0][i];
        }
    for (int p = 1; p < kPartCount; p++) varies = varies || gain[p] != gain[0] || warm[p] != warm[0];
    if (varies) { // the grade's corners land on keys: the base's value there, as FUN_00C165E0 lerps it
        for (int day = -1; day <= 1; day++)
            for (float knot : kPartKnots) {
                const float t = knot + 24.0f * static_cast<float>(day);
                if (!(t > out.front().t && t < out.back().t)) continue;
                const auto hi = std::lower_bound(out.begin(), out.end(), t, [](const Key& k, float x) { return k.t < x; });
                const auto lo = hi - 1;
                if (std::fabs(hi->t - t) < 1e-4f || std::fabs(lo->t - t) < 1e-4f) continue;
                Key k{};
                const float f = (t - lo->t) / (hi->t - lo->t);
                for (int i = 0; i < 4; i++) k.rgba[i] = f * (hi->rgba[i] - lo->rgba[i]) + lo->rgba[i];
                k.t = t;
                out.insert(hi, k);
            }
    }
    for (Key& k : out) {
        float w[kPartCount];
        PartWeights(k.t, w);
        float g = 0.0f, a = 0.0f;
        for (int p = 0; p < kPartCount; p++) g += w[p] * gain[p], a += w[p] * warm[p];
        if (fog) {
            k.rgba[0] /= std::max(g, 0.05f), k.rgba[1] /= std::max(g, 0.05f); // more haze: nearer fog (.z kept)
            k.rgba[0] *= mods.fogDistance, k.rgba[1] *= mods.fogDistance;
            // .w is the INI `curve` (vanilla 1, Overcast 0.75, loader default 2), not 0..1; FUN_00C13310 hands it on unchanged
            // in FogParams (sky+0x7AC) next to the linear start/end terms
            // shortcut: which way `curve` thickens is decided in the precompiled fog shader, not read yet; check in game
            if (mods.fogThickness != 1.0f) k.rgba[3] = std::max(k.rgba[3] * mods.fogThickness, 0.01f);
        } else {
            for (int i = 0; i < 3; i++) k.rgba[i] *= g, k.rgba[i] *= mods.rgb[i]; // alpha kept
            WarmthShift(k.rgba, a);
            if (shifted) { // each part's own colour, then the blend: a shift on another part's brightness would flare in between
                float sum[3] = {};
                for (int p = 0; p < kPartCount; p++) {
                    if (!(w[p] > 0.0f)) continue;
                    const float q[3] = {k.rgba[0] * mods.part[p][0], k.rgba[1] * mods.part[p][1], k.rgba[2] * mods.part[p][2]};
                    const float y = NightColour::Luma(q);
                    for (int i = 0; i < 3; i++) sum[i] += w[p] * std::max(q[i] + mods.shift[p][i] * y, 0.0f);
                }
                std::copy(sum, sum + 3, k.rgba);
            } else if (tinted) // (only then: the weights' sum is not always exactly 1)
                for (int i = 0; i < 3; i++) {
                    float t = 0.0f;
                    for (int p = 0; p < kPartCount; p++) t += w[p] * mods.part[p][i];
                    k.rgba[i] *= t;
                }
        }
    }
    return valid(out);
}

std::vector<Key> CurveKeys(const CurveEdit& c) {
    if (!c.wrap || c.keys.empty()) return c.keys;
    std::vector<Key> out;
    out.reserve(c.keys.size() + 2);
    out.push_back(c.keys.back());
    out.back().t -= 24.0f;
    out.insert(out.end(), c.keys.begin(), c.keys.end());
    out.push_back(c.keys.front());
    out.back().t += 24.0f;
    return out;
}

void EvalKeys(const Key* begin, const Key* end, float t, float out[4]) {
    const Key* k = begin;
    int hi = static_cast<int>(end - begin) - 1, lo = 0;
    if (hi <= 0) {
        out[0] = 1.0f, out[1] = 0.0f, out[2] = 0.0f, out[3] = 1.0f;
        return;
    }
    if (k[0].t > t) return (void)std::memcpy(out, k[0].rgba, 16);
    if (t > k[hi].t) return (void)std::memcpy(out, k[hi].rgba, 16);
    while (hi - lo > 1) {
        const int mid = (hi + lo) / 2;
        if (k[mid].t > t) hi = mid;
        else if (t > k[mid].t) lo = mid;
        else return (void)std::memcpy(out, k[mid].rgba, 16);
    }
    const float f = (t - k[lo].t) / (k[hi].t - k[lo].t);
    for (int i = 0; i < 4; i++) out[i] = f * (k[hi].rgba[i] - k[lo].rgba[i]) + k[lo].rgba[i];
}

bool HourPoints(const std::vector<Key>& keys, std::vector<Key>& points, bool& wrap, float maxError) {
    const size_t n = keys.size();
    if (n < 2 || n > 4096) return false;
    for (size_t i = 0; i < n; i++) {
        if (!std::isfinite(keys[i].t) || (i && !(keys[i - 1].t < keys[i].t))) return false;
        for (float v : keys[i].rgba)
            if (!std::isfinite(v)) return false;
    }
    // FUN_00C178B0's two copies at the ends, around points inside [0, 24)
    const auto same = [](const Key& a, const Key& b) { return std::memcmp(a.rgba, b.rgba, 16) == 0; };
    wrap = n >= 3 && keys[0].t == keys[n - 2].t - 24.0f && keys[n - 1].t == keys[1].t + 24.0f && same(keys[0], keys[n - 2]) && same(keys[n - 1], keys[1]) &&
           keys[1].t >= 0.0f && keys[n - 2].t < 24.0f;
    const Key* b = keys.data() + (wrap ? 1 : 0);
    const size_t m = n - (wrap ? 2 : 0);
    points.clear();
    if (m == 1) { // (an empty INI curve: one key, the same colour all day)
        Key other = b[0];
        other.t = std::fmod(b[0].t + 12.0f, 24.0f);
        points = other.t < b[0].t ? std::vector<Key>{other, b[0]} : std::vector<Key>{b[0], other};
        return true;
    }
    std::vector<char> keep(m, 0);
    keep[0] = keep[m - 1] = 1;
    std::vector<std::pair<size_t, size_t>> todo{{0, m - 1}};
    while (!todo.empty()) {
        const auto [a, z] = todo.back();
        todo.pop_back();
        float worst = 0.0f;
        size_t at = 0;
        for (size_t i = a + 1; i < z; i++) {
            const float f = (b[i].t - b[a].t) / (b[z].t - b[a].t);
            for (int c = 0; c < 4; c++) {
                const float err = std::fabs(f * (b[z].rgba[c] - b[a].rgba[c]) + b[a].rgba[c] - b[i].rgba[c]);
                if (err > worst) worst = err, at = i;
            }
        }
        if (worst > maxError) {
            keep[at] = 1;
            todo.push_back({a, at});
            todo.push_back({at, z});
        }
    }
    for (size_t i = 0; i < m; i++)
        if (keep[i]) points.push_back(b[i]);
    return true;
}

namespace {
constexpr float kLastTime = 24.0f - 1.0f / 60.0f; // 23:59
}

bool PointRange(const std::vector<Key>& p, size_t i, bool wrap, float& lo, float& hi) {
    const size_t n = p.size();
    if (i >= n) return false;
    // (an unwrapped end point outside [0, 24), as from an INI curve whose wrap copies were not recognised, keeps its side)
    lo = i ? p[i - 1].t + kPointGap : wrap ? std::max(0.0f, p[n - 1].t - 24.0f + kPointGap) : std::min(0.0f, p[0].t);
    hi = i + 1 < n ? p[i + 1].t - kPointGap : wrap ? std::min(kLastTime, p[0].t + 24.0f - kPointGap) : std::max(kLastTime, p[n - 1].t);
    return lo <= hi;
}

float PointTimeOf(float hour, float rise, float set, float t, float lo, float hi) {
    // CurveTimeOf wraps at curve midnight (clock set + (24 - day) / 2, not clock 0 with other sun times): take the copy
    // c, c - 24 or c + 24 nearest [lo, hi], then nearest the point's own time t, before clamping
    const float c = CurveTimeOf(hour, rise, set);
    float best = c, bestD = FLT_MAX, bestT = FLT_MAX;
    for (const float x : {c - 24.0f, c, c + 24.0f}) {
        const float d = std::max({lo - x, 0.0f, x - hi}), dt = std::fabs(x - t);
        if (d < bestD || (d == bestD && dt < bestT)) best = x, bestD = d, bestT = dt;
    }
    return std::clamp(best, lo, hi);
}

float NewPointTime(const std::vector<Key>& p, size_t i, bool wrap) {
    const size_t n = p.size();
    if (i >= n) return -1.0f;
    const float a0 = i ? p[i - 1].t : wrap ? p[n - 1].t - 24.0f : 0.0f, a1 = p[i].t;
    const float b0 = p[i].t, b1 = i + 1 < n ? p[i + 1].t : wrap ? p[0].t + 24.0f : kLastTime;
    const bool before = a1 - a0 > b1 - b0;
    const float lo = before ? a0 : b0, hi = before ? a1 : b1;
    if (!(hi - lo >= 2.0f * kPointGap)) return -1.0f;
    float t = 0.5f * (lo + hi);
    if (wrap) t = std::fmod(t + 24.0f, 24.0f);
    return t;
}

int InsertPoint(std::vector<Key>& points, bool wrap, float t) {
    if (!(t >= 0.0f && t < 24.0f) || points.empty()) return -1;
    const auto at = std::lower_bound(points.begin(), points.end(), t, [](const Key& k, float x) { return k.t < x; });
    if (at != points.end() && at->t == t) return -1;
    const std::vector<Key> keys = CurveKeys({0, 0, points, wrap});
    Key k{};
    EvalKeys(keys.data(), keys.data() + keys.size(), t, k.rgba);
    k.t = t;
    return static_cast<int>(points.insert(at, k) - points.begin());
}

float CurveTimeOf(float hour, float rise, float set) {
    const float day = set - rise;
    if (!(day > 0.0f && day < 24.0f)) return hour;
    float t = hour - rise;
    if (t < 0.0f) t += 24.0f;
    float c = t < day ? t / day * 12.0f + 6.0f : (t - day) / (24.0f - day) * 12.0f + 18.0f;
    if (c > 24.0f) c -= 24.0f;
    return c;
}

float ClockOf(float c, float rise, float set) {
    const float day = set - rise;
    if (!(day > 0.0f && day < 24.0f)) return c;
    float h = c >= 6.0f && c < 18.0f ? rise + (c - 6.0f) / 12.0f * day : set + ((c < 6.0f ? c + 24.0f : c) - 18.0f) / 12.0f * (24.0f - day);
    h = std::fmod(h, 24.0f);
    return h < 0.0f ? h + 24.0f : h;
}

namespace {
constexpr float kDarkPart = 0.02f, kWarmthRange = 0.8f;
float PartLuma(const float* v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; }
// how far the channels stand from the luma, over it: Strength scales exactly this
float PartSat(const float* v) {
    const float l = PartLuma(v);
    return l > 1e-6f ? std::max({std::fabs(v[0] - l), std::fabs(v[1] - l), std::fabs(v[2] - l)}) / l : 0.0f;
}
} // namespace

MomentLook ReadMoment(const float (*y)[3], const float (*s)[3], int n) {
    MomentLook m;
    double b = 0.0, w = 0.0, st = 0.0;
    int nb = 0, nw = 0, ns = 0;
    for (int i = 0; i < n; i++) {
        const float ls = PartLuma(s[i]);
        if (ls < kDarkPart) continue;
        b += PartLuma(y[i]) / ls, nb++;
        if (y[i][0] > 1e-4f && y[i][2] > 1e-4f && s[i][0] > 1e-4f && s[i][2] > 1e-4f)
            w += std::log((y[i][0] / y[i][2]) / (s[i][0] / s[i][2])), nw++;
        if (const float ss = PartSat(s[i]); ss > kDarkPart) st += PartSat(y[i]) / ss, ns++;
    }
    if (nb) m.brightness = static_cast<float>(b / nb);
    if (nw) m.warmth = std::clamp(static_cast<float>(w / nw) / kWarmthRange * 100.0f, -100.0f, 100.0f);
    if (ns) m.strength = static_cast<float>(st / ns);
    // within 1 % of the style reads as the style
    if (std::fabs(m.brightness - 1.0f) < 0.01f) m.brightness = 1.0f;
    if (std::fabs(m.strength - 1.0f) < 0.01f) m.strength = 1.0f;
    if (std::fabs(m.warmth) < 1.0f) m.warmth = 0.0f;
    return m;
}

void ApplyMoment(float (*y)[3], const float (*s)[3], int n, const MomentLook& from, const MomentLook& to) {
    if (to.brightness != from.brightness) {
        const bool none = from.brightness <= 1e-4f; // (every part black: start again from the style's)
        for (int i = 0; i < n; i++)
            for (int c = 0; c < 3; c++)
                y[i][c] = none                          ? s[i][c] * to.brightness
                          : PartLuma(s[i]) < kDarkPart ? y[i][c] + (to.brightness - from.brightness) * s[i][c]
                                                        : y[i][c] * to.brightness / from.brightness;
    }
    if (to.warmth != from.warmth) {
        const float k = (to.warmth - from.warmth) / 100.0f * kWarmthRange;
        for (int i = 0; i < n; i++) {
            const float l0 = PartLuma(y[i]);
            if (l0 <= 0.0f) continue;
            y[i][0] *= std::exp(0.5f * k), y[i][2] *= std::exp(-0.5f * k);
            const float l1 = PartLuma(y[i]);
            for (int c = 0; c < 3 && l1 > 0.0f; c++) y[i][c] *= l0 / l1;
        }
    }
    if (to.strength != from.strength && from.strength > 1e-4f) {
        const float g = to.strength / from.strength;
        for (int i = 0; i < n; i++) {
            const float l = PartLuma(y[i]);
            for (int c = 0; c < 3; c++) y[i][c] = l + (y[i][c] - l) * g;
        }
    }
    for (int i = 0; i < n; i++)
        for (float& v : y[i]) v = std::isfinite(v) ? std::clamp(v, 0.0f, 16.0f) : 0.0f;
}

float SkyValue(const Edits& e, const std::string& key, float neutral) {
    const auto it = e.values.find(key);
    return it == e.values.end() || it->second.v.size() != 1 || !std::isfinite(it->second.v[0]) ? neutral : it->second.v[0];
}
void SetSky(Edits& e, const std::string& key, float v, float neutral) {
    if (v == neutral) e.values.erase(key);
    else e.values.insert_or_assign(key, Edits::Value{{v}, false});
}

bool CurveTintOf(const Edits& e, const char* key, float rgb[3]) {
    rgb[0] = rgb[1] = rgb[2] = 1.0f;
    const auto it = e.values.find(std::string("sky.") + key);
    if (it == e.values.end() || it->second.isBool || it->second.v.size() != 3) return false;
    for (int i = 0; i < 3; i++) rgb[i] = std::isfinite(it->second.v[i]) ? std::clamp(it->second.v[i], 0.0f, kMaxTint) : 1.0f;
    return !(rgb[0] == 1.0f && rgb[1] == 1.0f && rgb[2] == 1.0f);
}
void SetCurveTint(Edits& e, const char* key, const float rgb[3]) {
    const std::string k = std::string("sky.") + key;
    if (rgb[0] == 1.0f && rgb[1] == 1.0f && rgb[2] == 1.0f) e.values.erase(k);
    else e.values.insert_or_assign(k, Edits::Value{{rgb[0], rgb[1], rgb[2]}, false});
}

bool CurveTargetOf(const Edits& e, const char* key, float rgb[3]) {
    const auto it = e.values.find(std::string("sky.") + key + "Target");
    if (it == e.values.end() || it->second.isBool || it->second.v.size() != 3) return false;
    for (int i = 0; i < 3; i++) rgb[i] = std::isfinite(it->second.v[i]) ? std::clamp(it->second.v[i], 0.0f, kMaxTint) : 0.0f;
    return true;
}
void SetCurveTarget(Edits& e, const char* key, const float* rgb) {
    const std::string k = std::string("sky.") + key;
    e.values.erase(k);
    if (!rgb) e.values.erase(k + "Target");
    else e.values.insert_or_assign(k + "Target", Edits::Value{{rgb[0], rgb[1], rgb[2]}, false});
}
float CurveTintHour(const CurveTint& t) {
    static constexpr float kMiddle[kPartCount] = {6.0f, 12.0f, 18.0f, 0.0f};
    if (t.parts >> kDay & 1) return 12.0f;
    int first = 0;
    while (first < kPartCount - 1 && !(t.parts >> first & 1)) first++;
    return kMiddle[first];
}
bool CurveTintShown(const CurveTint& t, const std::vector<Key>& keys, float s[3], float* m) {
    if (keys.size() < 2) return false;
    float v[4];
    EvalKeys(keys.data(), keys.data() + keys.size(), CurveTintHour(t), v);
    const float scale = std::max({1.0f, v[0], v[1], v[2]});
    for (int c = 0; c < 3; c++) s[c] = std::clamp(v[c] / scale, 0.0f, 1.0f);
    if (m) *m = scale;
    return true;
}
float CurveTargetShift(const float s[3], const float p[3], float d[3]) {
    const float ys = NightColour::Luma(s);
    d[0] = d[1] = d[2] = 0.0f;
    if (!(ys > 1e-3f)) return 1.0f;
    float q[3];
    for (int c = 0; c < 3; c++) q[c] = std::clamp(p[c], 0.0f, kMaxTint);
    if (const float yp = NightColour::Luma(q); yp > kMaxTint * ys)
        for (float& c : q) c *= kMaxTint * ys / yp;
    const float yq = NightColour::Luma(q);
    if (!(yq > 1e-6f)) return 0.0f; // (black)
    for (int c = 0; c < 3; c++) d[c] = q[c] / yq - s[c] / ys;
    return yq / ys;
}

std::vector<FieldWrite> MergeWrites(const std::vector<FieldWrite>& style, const std::vector<FieldEdit>& edits, const GameField& game, bool sky) {
    std::vector<FieldWrite> out;
    for (const FieldWrite& w : style)
        if (!sky || SkyWriteAllowed(w.off)) out.push_back(w);
    const size_t own = out.size();
    const auto base = [&](uint16_t off, float& v) {
        for (size_t i = 0; i < own; i++)
            if (out[i].off == off) return v = out[i].v, true;
        return game && game(off, v) && std::isfinite(v);
    };
    float most = -1.0f; // Weather chances: the largest weight of the four weathers
    for (int w = 0; w < 4; w++)
        if (float v; base(WeatherOff(w, kChanceField), v)) most = std::max(most, v);
    if (!(most > 0.0f)) most = 255.0f; // the exe's weight for a weather that sets none
    // every weight 0 would leave the game's weather pick nothing to choose: the chances are left out, the weights stay
    bool anyChance = false, noChance = true;
    for (int w = 0; w < 4 && noChance; w++) {
        const uint16_t off = WeatherOff(w, kChanceField);
        const auto e = std::find_if(edits.begin(), edits.end(), [&](const FieldEdit& f) { return f.off == off && f.op == FieldOp::Chance; });
        float v = 255.0f;
        if (e != edits.end()) anyChance = true, v = e->v;
        else if (!base(off, v)) v = 255.0f;
        noChance = !(v > 0.0f);
    }
    const bool dropChances = anyChance && noChance;
    for (const FieldEdit& e : edits) {
        if (sky && !SkyWriteAllowed(e.off)) continue;
        if (dropChances && e.op == FieldOp::Chance) continue;
        float x = 0.0f;
        if (e.op != FieldOp::Set && e.op != FieldOp::Chance && !base(e.off, x)) continue;
        float v = e.v;
        switch (e.op) {
        case FieldOp::Set: break;
        case FieldOp::Mul: v = x * e.v; break;
        case FieldOp::Add: v = std::max(x + e.v, 0.0f); break;
        case FieldOp::Soften: v = 1.0f - std::clamp((1.0f - x) * e.v, 0.0f, 1.0f); break;
        case FieldOp::Cover: v = e.v <= 1.0f ? 1.0f - std::clamp((1.0f - x) * e.v, 0.0f, 1.0f) : x * std::clamp(2.0f - e.v, 0.0f, 1.0f); break;
        case FieldOp::Divide: v = x / std::max(e.v, 0.05f); break;
        case FieldOp::Chance: v = e.v * most; break;
        }
        if (!std::isfinite(v)) continue;
        const auto at = std::find_if(out.begin(), out.end(), [&](const FieldWrite& f) { return f.off == e.off; });
        if (at != out.end()) at->v = v;
        else out.push_back({e.off, v});
    }
    return out;
}

void ApplyLightEdits(const std::vector<FieldEdit>& edits, float v[kLightingFields]) {
    for (const FieldEdit& e : edits)
        for (int i = 0; i < kLightingFields; i++) {
            if (kLightOff[i] != e.off) continue;
            switch (e.op) {
            case FieldOp::Mul: v[i] *= e.v; break;
            case FieldOp::Add: v[i] = std::max(v[i] + e.v, 0.0f); break;
            case FieldOp::Set: v[i] = e.v; break;
            default: break;
            }
        }
}

namespace {
// The page rows into the three edit lists (a neutral row adds nothing)
void SkyEdits(const Edits& e, CompiledStyle& c) {
    const auto f = [&](const char* k) { return SkyValue(e, std::string("sky.") + k, 1.0f); };
    const auto has = [&](const std::string& k) { return e.values.count(k) != 0; };
    const auto sky = [&](uint16_t off, FieldOp op, float v) { c.skyEdits.push_back({off, op, v}); };
    if (has("sky.sunrise")) sky(kSunriseOff, FieldOp::Set, std::clamp(SkyValue(e, "sky.sunrise", 6.0f), 4.0f, 8.0f));
    if (has("sky.sunset")) sky(kSunsetOff, FieldOp::Set, std::clamp(SkyValue(e, "sky.sunset", 18.0f), 17.0f, 21.0f));
    if (has("sky.sunHeight")) // SunDegreeOffset: the sun's noon elevation is 90 degrees minus it (FUN_00C11900)
        sky(kSunTiltOff, FieldOp::Set, (90.0f - std::clamp(SkyValue(e, "sky.sunHeight", 60.0f), 40.0f, 85.0f)) * std::bit_cast<float>(0x3C8EFA35u));
    if (const float d = f("duskSpeed"); d != 1.0f) sky(0x9BC, FieldOp::Mul, std::clamp(d, 0.5f, 2.0f)); // the moon on water keeps pace
    if (const float v = f("sunSize"); v != 1.0f) sky(kSunSizeOff, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = f("sunGlow"); v != 1.0f) sky(kSunGlowOff, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = f("moonSize"); v != 1.0f) sky(0x99C, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = f("underwaterFog"); v != 1.0f)
        for (const uint16_t off : {uint16_t(0x7C0), uint16_t(0x7C4)}) sky(off, FieldOp::Divide, std::clamp(v, 0.0f, 2.0f)); // thicker: nearer
    if (has("weatherEvery")) sky(kWeatherEveryOff, FieldOp::Set, std::clamp(SkyValue(e, "weatherEvery", 12.0f), 1.0f, 24.0f));
    for (int w = 0; w < 5; w++) {
        const auto wx = [&](int field, FieldOp op, float v) { c.weatherEdits.push_back({WeatherOff(w, field), op, v}); };
        if (const float v = f("stars"); v != 1.0f) wx(kStarField, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
        if (const float v = f("cloudCover"); v != 1.0f)
            for (int L = 0; L < 2; L++) wx(0x160 + 4 * L, FieldOp::Cover, std::clamp(v, 0.0f, 2.0f));
        if (const float v = f("cloudSoftness"); v != 1.0f)
            for (int L = 0; L < 2; L++) wx(0x168 + 4 * L, FieldOp::Soften, std::clamp(v, 0.0f, 2.0f));
        if (const float v = f("wind"); v != 1.0f)
            for (int field : {0x170, 0x174, 0x180, 0x184}) wx(field, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
        if (SkyValue(e, "sky.dayGlow", 1.0f) == 0.0f) wx(kDayGlowField, FieldOp::Set, 0.0f);
        // the player's chances only: a style file's own weights are kept in it, not applied
        if (w < 4 && has(std::string("weatherChance.") + kWeatherKey[w + 1]))
            wx(kChanceField, FieldOp::Chance, std::clamp(SkyValue(e, std::string("weatherChance.") + kWeatherKey[w + 1], 1.0f), 0.0f, 4.0f));
    }
    // Water: Waves on the sea's big-wave heights, Reflection blur on the ripple normal scales (.xy of Level12NormalScale,
    // which Apex's own water reflection reads too), Ripples on the ripple texture scales (finer); ponds have no big waves
    const auto water = [&](const char* key, std::initializer_list<uint16_t> sea, std::initializer_list<uint16_t> pond, float lo = 0.0f) {
        const float v = f(key);
        if (v == 1.0f) return;
        for (const uint16_t off : sea) c.seaEdits.push_back({off, FieldOp::Mul, std::clamp(v, lo, 2.0f)});
        for (const uint16_t off : pond) c.pondEdits.push_back({off, FieldOp::Mul, std::clamp(v, lo, 2.0f)});
    };
    water("waves", {0x284, 0x288}, {});
    water("reflectionBlur", {0x1A0, 0x1A4}, {0x30, 0x34});
    water("ripples", {0x170, 0x174, 0x178, 0x17C}, {0x20, 0x24, 0x28, 0x2C}, 0.25f); // 0 would be one flat tilt
    const auto light = [&](uint16_t off, FieldOp op, float v) { c.lightEdits.push_back({off, op, v}); };
    if (const float v = f("colorful"); v != 1.0f) light(0x10, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = f("greyTone"); v != 1.0f) light(0x14, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = f("glow"); v != 1.0f) light(0x04, FieldOp::Mul, std::clamp(v, 0.0f, 2.0f));
    if (const float v = SkyValue(e, "sky.whatGlows", 0.0f); v != 0.0f) light(0x00, FieldOp::Add, -std::clamp(v, -1.0f, 1.0f)); // More: a lower threshold
}
} // namespace

// ---- style files ----
namespace {

// A weather's values (offsets within its 0x1A0 block), as look_header.py writes them; ProbabilityWeight (which weather
// comes, not how it looks) is kept in the file and never applied
constexpr NamedOff kWeatherValue[] = {{"StarIntensity", 0x190},      {"ManmadeLightIntensity", 0x194}, {"ProbabilityWeight", 0x198},
                                      {"DaytimeBloom", 0x19C},       {"clouds1.visibility", 0x160},    {"clouds2.visibility", 0x164},
                                      {"clouds1.sharpness", 0x168},  {"clouds2.sharpness", 0x16C},     {"clouds1.scrollU", 0x170},
                                      {"clouds1.scrollV", 0x174},    {"clouds2.scrollU", 0x180},       {"clouds2.scrollV", 0x184}};
constexpr const char* kLightName[kLightingFields] = {"BloomRampThreshold", "BloomRampIntensity", "LightProbeSaturation",
                                                     "GrayscaleProbeIntensity", "AmbientProbeScale", "SunlightScale"};
// Sea.ini [MiscSeaParams] and Pond.ini [LiquidPondParams] keys at their engine offsets (look_header.py SEA, POND): the
// engine's units (SunStretchFactor is held as 1 / x)
constexpr NamedOff kSeaName[] = {{"level1scaleu", 0x170},       {"level1scalev", 0x174},       {"level2scaleu", 0x178},
                                 {"level2scalev", 0x17C},       {"noisescaleu", 0x180},        {"noisescalev", 0x184},
                                 {"miplookupscaleu", 0x188},    {"miplookupscalev", 0x18C},    {"level1timescale", 0x190},
                                 {"level2timescale", 0x194},    {"level1normalscale", 0x1A0},  {"level2normalscale", 0x1A4},
                                 {"shoredepthstart", 0x1A8},    {"shoredepthend", 0x1AC},      {"level1waterangle", 0x1B0},
                                 {"level2waterangle", 0x1B4},   {"refractiondistortionscale", 0x1BC}, {"sunstretchfactor", 0x1E0},
                                 {"bigwave1angle", 0x27C},      {"bigwave2angle", 0x280},      {"bigwave1height", 0x284},
                                 {"bigwave2height", 0x288},     {"bigwave1timescale", 0x28C},  {"bigwave2timescale", 0x290},
                                 {"bigwave1worldscale", 0x294}, {"bigwave2worldscale", 0x298}, {"waterdepthfactor", 0x29C},
                                 {"minimumtimerate", 0x2C0},    {"clocktimescale", 0x2C4}};
constexpr NamedOff kPondName[] = {{"level1timescale", 0x10},   {"level2timescale", 0x14},   {"level1scaleu", 0x20}, {"level1scalev", 0x24},
                                  {"level2scaleu", 0x28},      {"level2scalev", 0x2C},      {"level1normalscale", 0x30},
                                  {"level2normalscale", 0x34}, {"minimumtimerate", 0x70},   {"clocktimescale", 0x74}};
// SkyCommon.ini keys: the built-ins' list (both carry every key the parser reads)
static_assert(EtherealGlow::kSkyIniCount == DirectorsCut::kSkyIniCount);
const SkyIni* SkyKeys() { return EtherealGlow::kSkyIni; }
constexpr int kSkyKeyCount = EtherealGlow::kSkyIniCount;
constexpr size_t kMaxLamps = 512, kMaxPictureText = 1u << 20, kMaxLeftOut = 32;
constexpr size_t kRecord = 128, kOccluder = 56; // a LITE record; one occluder (14 dwords)

const char* NameOf(const NamedOff* t, size_t n, uint16_t off) {
    for (size_t i = 0; i < n; i++)
        if (t[i].off == off) return t[i].name;
    return nullptr;
}

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string Base64(const unsigned char* p, size_t n) {
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out += kB64[v >> 18 & 63];
        out += kB64[v >> 12 & 63];
        out += i + 1 < n ? kB64[v >> 6 & 63] : '=';
        out += i + 2 < n ? kB64[v & 63] : '=';
    }
    return out;
}
bool Unbase64(std::string_view s, std::vector<unsigned char>& out, size_t cap) {
    if (s.size() % 4 || s.size() / 4 * 3 > cap + 2) return false;
    out.clear();
    out.reserve(s.size() / 4 * 3);
    for (size_t i = 0; i < s.size(); i += 4) {
        uint32_t v = 0;
        int pad = 0;
        for (size_t j = 0; j < 4; j++) {
            const char c = s[i + j];
            const char* at = c ? std::strchr(kB64, c) : nullptr;
            if (c == '=' && i + 4 == s.size() && j >= 2) pad++, v <<= 6;
            else if (at && !pad) v = v << 6 | static_cast<uint32_t>(at - kB64);
            else return false;
        }
        out.push_back(static_cast<unsigned char>(v >> 16));
        if (pad < 2) out.push_back(static_cast<unsigned char>(v >> 8));
        if (pad < 1) out.push_back(static_cast<unsigned char>(v));
    }
    return out.size() <= cap;
}

// TOML text: floats as their shortest round-trip text (always with a dot or an exponent, so -0 stays a float)
std::string F(float v) {
    std::string s = std::format("{}", v);
    if (s.find_first_of(".en") == std::string::npos) s += ".0";
    return s;
}
std::string Q(std::string_view v) {
    std::string s = "\"";
    for (const char c : v) {
        if (c == '"' || c == '\\') s += '\\', s += c;
        else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) s += std::format("\\u{:04X}", static_cast<unsigned char>(c));
        else s += c;
    }
    return s + "\"";
}
std::string Keys(const std::vector<Key>& keys) {
    std::string s = "[";
    for (size_t i = 0; i < keys.size(); i++) {
        const Key& k = keys[i];
        s += (i ? ", [" : "[") + F(k.t) + ", " + F(k.rgba[0]) + ", " + F(k.rgba[1]) + ", " + F(k.rgba[2]) + ", " + F(k.rgba[3]) + "]";
    }
    return s + "]";
}
std::string EditValue(const Edits::Value& v) {
    if (v.isBool) return v.v[0] != 0.0f ? "true" : "false";
    if (v.v.size() == 1) return F(v.v[0]);
    std::string s = "[";
    for (size_t i = 0; i < v.v.size(); i++) s += (i ? ", " : "") + F(v.v[i]);
    return s + "]";
}
bool Bare(std::string_view k) {
    return !k.empty() && std::all_of(k.begin(), k.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; });
}
std::string KeyText(std::string_view k) { return Bare(k) ? std::string(k) : Q(k); }

// The [edits] table in the settings' schema (EditsFromToml reads it back)
void WriteEdits(const Edits& e, std::string& o) {
    o += "\n[edits]\n";
    for (const auto& [key, v] : e.values) {
        if (v.v.empty()) continue;
        const size_t dot = key.find('.');
        o += dot == std::string::npos ? KeyText(key) : KeyText(std::string_view(key).substr(0, dot)) + "." + KeyText(std::string_view(key).substr(dot + 1));
        o += " = " + EditValue(v) + "\n";
    }
    for (const CurveEdit& c : e.curves)
        if (CurveName(c.curve))
            o += std::format("\n[[edits.curve]]\nweather = {}\ncurve = {}\n{}keys = {}\n", c.weather, Q(CurveName(c.curve)), c.wrap ? "wrap = true\n" : "", Keys(c.keys));
    for (const LampEdit& l : e.lamps) {
        o += "\n[[edits.lamp]]\ninst = " + Q(l.inst) + "\ngroup = " + Q(l.group) + "\nbrightness = " + F(l.brightness) + "\nreach = " + F(l.reach) + "\n";
        if (l.hasColor) o += "color = [" + F(l.color[0]) + ", " + F(l.color[1]) + ", " + F(l.color[2]) + "]\n";
    }
}

} // namespace

bool ValidLite(const unsigned char* p, size_t n, size_t recCount, size_t occCount, size_t occDw) {
    if (recCount < 1 || recCount > 255 || occCount > 255 || occDw > 0xFFFF || occDw * 4 != occCount * kOccluder || n != recCount * kRecord + occDw * 4) return false;
    for (size_t r = 0; r < recCount; r++) {
        uint32_t type;
        std::memcpy(&type, p + r * kRecord, 4);
        if (type < 3 || type > 11) return false;
        for (size_t i = 4; i < kRecord; i += 4) {
            float f;
            std::memcpy(&f, p + r * kRecord + i, 4);
            if (!std::isfinite(f) || std::fabs(f) >= 1e6f) return false;
        }
    }
    return true;
}
namespace {
size_t LiteBytes(const LookLite& r) { return r.recCount * kRecord + r.occDw * 4u; }
// One order for a file's value lists (a built-in's and a parsed file's compare equal)
void ByOffset(std::vector<FieldWrite>& v) {
    std::stable_sort(v.begin(), v.end(), [](const FieldWrite& a, const FieldWrite& b) { return a.off < b.off; });
}

std::mutex g_sourceMx;
StyleSource g_source;

} // namespace

std::span<const NamedOff> SeaKeys() { return kSeaName; }
std::span<const NamedOff> PondKeys() { return kPondName; }

void MakeLamps(StyleFile& s) {
    if (s.lites.empty()) {
        s.lamps.reset();
        return;
    }
    struct Own {
        std::vector<LookLite> lites;
        std::vector<unsigned char> blob;
        LampSet set{};
    };
    auto own = std::make_shared<Own>();
    own->lites = s.lites;
    own->blob = s.lampBlob;
    own->set = {own->lites.data(), static_cast<int>(own->lites.size()), own->blob.data(), static_cast<uint32_t>(own->blob.size())};
    s.lamps = std::shared_ptr<const LampSet>(own, &own->set);
}

StyleFile BuiltinStyle(const Look& l, const unsigned char* pictures, size_t pictureBytes) {
    StyleFile s;
    s.name = l.meta ? l.meta->name : "Game";
    s.copiedFrom = l.id;
    if (l.slots)
        for (int slot = 0; slot < kSlotCount; slot++)
            if (l.slots[slot].begin) s.curves[slot].assign(l.slots[slot].begin, l.slots[slot].end);
    s.weather.assign(l.weather, l.weather + l.weatherCount);
    s.sky.assign(l.skyIni, l.skyIni + l.skyIniCount);
    if (l.lighting) {
        s.hasLighting = true;
        for (int sec = 0; sec < 2; sec++)
            for (int i = 0; i < kLightingFields; i++) s.lighting[sec][i] = l.lighting[sec][i].v; // (kLightOff order, as the generator writes them)
    }
    s.sea.assign(l.sea, l.sea + l.seaCount);
    s.pond.assign(l.pond, l.pond + l.pondCount);
    if (l.pictures && pictures && pictureBytes == static_cast<size_t>(std::popcount(l.pictures)) * kPictureChain) {
        s.pictures = l.pictures;
        s.pictureData.assign(pictures, pictures + pictureBytes);
    }
    ByOffset(s.weather);
    ByOffset(s.sea);
    ByOffset(s.pond);
    if (l.lamps) {
        s.lites.assign(l.lamps->lites, l.lamps->lites + l.lamps->count);
        s.lampBlob.assign(l.lamps->blob, l.lamps->blob + l.lamps->blobSize);
        MakeLamps(s);
    }
    return s;
}

std::string SerializeStyle(const StyleFile& s) {
    std::string o = "# Apex Radiance sky style (Atmosphere). Values in the engine's units; [sky] in SkyCommon.ini's.\n";
    o += std::string("format = ") + Q(kStyleFormat) + "\nname = " + Q(s.name) + "\norigin = " + Q(s.origin == "package" ? "package" : "mine") + "\n";
    if (!s.copiedFrom.empty()) o += "copiedFrom = " + Q(s.copiedFrom) + "\n";
    if (!s.sourceFile.empty() || !s.sourceSha256.empty() || !s.sourceAuthor.empty())
        o += "\n[source]\nfile = " + Q(s.sourceFile) + "\nsha256 = " + Q(s.sourceSha256) + "\nauthor = " + Q(s.sourceAuthor) + "\n";
    if (!s.leftOut.empty()) {
        o += "\n[import]\nleftOut = [";
        for (size_t i = 0; i < s.leftOut.size(); i++) o += (i ? ", " : "") + Q(s.leftOut[i]);
        o += "]\n";
    }
    if (!s.sky.empty()) {
        o += "\n[sky]\n";
        std::string defaulted;
        for (const SkyIni& k : s.sky) {
            o += KeyText(k.key) + " = " + F(k.v) + "\n";
            if (!k.set) defaulted += (defaulted.empty() ? "" : ", ") + Q(k.key);
        }
        if (!defaulted.empty()) o += "defaulted = [" + defaulted + "]\n"; // the exe's own values: the world keeps its
    }
    if (s.hasLighting)
        for (int sec = 0; sec < 2; sec++) {
            o += std::format("\n[lighting.{}]\n", sec);
            for (int i = 0; i < kLightingFields; i++) o += std::string(kLightName[i]) + " = " + F(s.lighting[sec][i]) + "\n";
        }
    for (const auto& [title, list, names, n] : {std::tuple{"sea", &s.sea, kSeaName, std::size(kSeaName)}, std::tuple{"pond", &s.pond, kPondName, std::size(kPondName)}}) {
        if (list->empty()) continue;
        o += std::format("\n[{}]\n", title);
        for (const FieldWrite& w : *list)
            if (const char* name = NameOf(names, n, w.off)) o += std::string(name) + " = " + F(w.v) + "\n";
    }
    if (s.pictures && s.pictureData.size() == static_cast<size_t>(std::popcount(s.pictures)) * kPictureChain) {
        o += "\n[pictures]\n";
        for (int k = 0, at = 0; k < kPictureKinds; k++)
            if (s.pictures >> k & 1)
                o += std::string(kPictureKey[k]) + " = { format = \"L8\", size = 128, mips = 8, data = \"" +
                     Base64(s.pictureData.data() + static_cast<size_t>(at++) * kPictureChain, kPictureChain) + "\" }\n";
    }
    for (int w = 0; w < 5; w++) {
        std::string body;
        for (int sl = 0; sl < 22; sl++)
            if (const auto it = s.curves.find(1 + w * 26 + sl); it != s.curves.end()) body += std::string(CurveName(sl)) + " = " + Keys(it->second) + "\n";
        for (const FieldWrite& f : s.weather)
            if (f.off >= 0x10 && (f.off - 0x10) / 0x1A0 == w)
                if (const char* name = NameOf(kWeatherValue, std::size(kWeatherValue), static_cast<uint16_t>((f.off - 0x10) % 0x1A0))) body += std::string(name) + " = " + F(f.v) + "\n";
        if (!body.empty()) o += std::format("\n[[weather]]\nindex = {}\n", w) + body;
    }
    for (const LookLite& r : s.lites) {
        if (r.recOff + LiteBytes(r) > s.lampBlob.size()) continue;
        o += std::format("\n[[lamp]]\ninst = \"0x{:016X}\"\ngroup = \"0x{:08X}\"\nbase = \"0x{:016X}\"\noccCount = {}\noccDw = {}\nlive = {}\ndata = \"", r.inst, r.group,
                         r.base, r.occCount, r.occDw, r.live ? "true" : "false") +
             Base64(s.lampBlob.data() + r.recOff, LiteBytes(r)) + "\"\n";
    }
    if (!s.edits.Empty()) WriteEdits(s.edits, o);
    return o;
}

bool ParseStyle(std::string_view text, StyleFile& out, std::vector<std::string>* dropped) {
    bool partial = false;
    const auto drop = [&](std::string what) {
        partial = true;
        if (dropped && dropped->size() < 64) dropped->push_back(std::move(what));
    };
    if (text.size() > kMaxStyleBytes) return false;
    toml::table t;
    try {
        t = toml::parse(text);
    } catch (const toml::parse_error&) {
        return false;
    }
    if (t["format"].value_or(std::string()) != kStyleFormat) return false;
    StyleFile s;
    s.name = Text(t.get("name"));
    s.origin = Text(t.get("origin")) == "package" ? "package" : "mine";
    s.copiedFrom = Text(t.get("copiedFrom"));
    if (const toml::table* src = t["source"].as_table()) {
        s.sourceFile = Text(src->get("file"));
        s.sourceSha256 = Text(src->get("sha256"));
        s.sourceAuthor = Text(src->get("author"));
    }
    if (const toml::array* a = t["import"]["leftOut"].as_array())
        for (const toml::node& n : *a) {
            const std::string id = Text(&n);
            if (!id.empty() && id.size() <= 40 && s.leftOut.size() < kMaxLeftOut && Bare(id)) s.leftOut.push_back(id);
        }
    if (const toml::table* sky = t["sky"].as_table()) {
        std::vector<std::string> defaulted;
        if (const toml::array* d = (*sky)["defaulted"].as_array())
            for (const toml::node& n : *d) defaulted.push_back(Text(&n));
        for (int i = 0; i < kSkyKeyCount; i++) {
            const SkyIni& k = SkyKeys()[i];
            float v;
            if (const toml::node* n = sky->get(k.key)) {
                if (Num(*n, v)) s.sky.push_back({k.key, v, std::find(defaulted.begin(), defaulted.end(), k.key) == defaulted.end()});
                else drop(std::string("sky.") + k.key);
            }
        }
    }
    if (const toml::table* li = t["lighting"].as_table()) {
        bool ok = true;
        for (int sec = 0; sec < 2; sec++)
            for (int i = 0; i < kLightingFields; i++) {
                const toml::node* n = (*li)[sec ? "1" : "0"][kLightName[i]].node();
                ok = ok && n && Num(*n, s.lighting[sec][i]);
            }
        if (ok) s.hasLighting = true;
        else drop("lighting"), std::memset(s.lighting, 0, sizeof(s.lighting));
    }
    for (const auto& [title, list, names, n] : {std::tuple{"sea", &s.sea, kSeaName, std::size(kSeaName)}, std::tuple{"pond", &s.pond, kPondName, std::size(kPondName)}})
        if (const toml::table* w = t[title].as_table())
            for (size_t i = 0; i < n; i++)
                if (const toml::node* v = w->get(names[i].name)) {
                    float f;
                    if (Num(*v, f)) list->push_back({names[i].off, f});
                    else drop(std::string(title) + "." + names[i].name);
                }
    if (const toml::table* pics = t["pictures"].as_table()) {
        std::vector<unsigned char> chain[kPictureKinds];
        for (int k = 0; k < kPictureKinds; k++) {
            const toml::table* p = (*pics)[kPictureKey[k]].as_table();
            if (!p) continue;
            const std::string data = (*p)["data"].value_or(std::string());
            // shortcut: only the swap's own format (grey, 128 px, 8 levels); other formats wait for the importer's pictures
            if ((*p)["format"].value_or(std::string()) == "L8" && (*p)["size"].value_or(0) == 128 && (*p)["mips"].value_or(0) == 8 && data.size() <= kMaxPictureText &&
                Unbase64(data, chain[k], kPictureChain) && chain[k].size() == kPictureChain)
                s.pictures |= 1u << k;
            else drop(std::string("pictures.") + kPictureKey[k]);
        }
        for (int k = 0; k < kPictureKinds; k++)
            if (s.pictures >> k & 1) s.pictureData.insert(s.pictureData.end(), chain[k].begin(), chain[k].end());
    }
    if (const toml::array* ws = t["weather"].as_array()) {
        bool seen[5] = {};
        for (const toml::node& wn : *ws) {
            const toml::table* w = wn.as_table();
            const int idx = w ? (*w)["index"].value_or(-1) : -1;
            if (idx < 0 || idx > 4 || seen[idx]) {
                drop("weather");
                continue;
            }
            seen[idx] = true;
            for (int sl = 0; sl < 22; sl++) {
                const toml::node* n = w->at_path(CurveName(sl)).node();
                if (!n) continue;
                CurveEdit c;
                c.weather = idx;
                c.curve = sl;
                bool ok = n->is_array() && n->as_array()->size() <= kMaxKeys;
                if (ok)
                    for (const toml::node& k : *n->as_array()) {
                        float v[5];
                        if (!(ok = Nums(k, v, 5))) break;
                        c.keys.push_back({{v[1], v[2], v[3], v[4]}, v[0], {}});
                    }
                if (ok && ValidCurve(c)) s.curves[1 + idx * 26 + sl] = std::move(c.keys);
                else drop(std::format("weather {} {}", idx, CurveName(sl))); // the game's own curve there
            }
            for (const NamedOff& f : kWeatherValue)
                if (const toml::node* n = w->at_path(f.name).node()) {
                    float v;
                    if (Num(*n, v)) s.weather.push_back({WeatherOff(idx, f.off), v});
                    else drop(std::format("weather {} {}", idx, f.name));
                }
        }
    }
    if (const toml::array* lamps = t["lamp"].as_array()) {
        std::map<std::string, uint32_t> at; // equal records stored once
        for (const toml::node& ln : *lamps) {
            const toml::table* l = ln.as_table();
            if (!l) continue;
            if (s.lites.size() >= kMaxLamps) {
                drop("lamps over 512");
                break;
            }
            uint64_t inst = 0, group = 0, base = 0;
            std::vector<unsigned char> data;
            const int occCount = (*l)["occCount"].value_or(-1), occDw = (*l)["occDw"].value_or(-1);
            const std::string b64 = (*l)["data"].value_or(std::string());
            if (!ParseKey(Text(l->get("inst")), ~0ull, inst) || !ParseKey(Text(l->get("group")), 0xFFFFFFFFull, group) || !ParseKey(Text(l->get("base")), ~0ull, base) ||
                occCount < 0 || occDw < 0 || !Unbase64(b64, data, 255 * kRecord + 0xFFFF * 4) || data.size() < static_cast<size_t>(occDw) * 4 ||
                !ValidLite(data.data(), data.size(), (data.size() - static_cast<size_t>(occDw) * 4) / kRecord, static_cast<size_t>(occCount), static_cast<size_t>(occDw))) {
                drop("lamp " + Text(l->get("inst")));
                continue;
            }
            const std::string key(data.begin(), data.end());
            auto [it, fresh] = at.try_emplace(key, static_cast<uint32_t>(s.lampBlob.size()));
            if (fresh) s.lampBlob.insert(s.lampBlob.end(), data.begin(), data.end());
            LookLite r{};
            r.inst = inst;
            r.base = base;
            r.group = static_cast<uint32_t>(group);
            r.recOff = it->second;
            r.recCount = static_cast<uint8_t>((data.size() - static_cast<size_t>(occDw) * 4) / kRecord);
            r.occCount = static_cast<uint8_t>(occCount);
            r.occDw = static_cast<uint16_t>(occDw);
            r.live = (*l)["live"].value_or(false) ? 1 : 0;
            s.lites.push_back(r);
        }
        const auto less = [](const LookLite& a, const LookLite& b) { return std::tie(a.inst, a.group, a.base) < std::tie(b.inst, b.group, b.base); };
        std::stable_sort(s.lites.begin(), s.lites.end(), less);
        s.lites.erase(std::unique(s.lites.begin(), s.lites.end(), [&](const LookLite& a, const LookLite& b) { return !less(a, b) && !less(b, a); }), s.lites.end());
        MakeLamps(s);
    }
    if (const toml::table* e = t["edits"].as_table()) s.edits = EditsFromToml(*e);
    ByOffset(s.weather);
    ByOffset(s.sea);
    ByOffset(s.pond);
    s.partial = partial;
    out = std::move(s);
    return true;
}

void SetStyleSource(StyleSource source) {
    std::lock_guard l(g_sourceMx);
    g_source = std::move(source);
}

std::shared_ptr<const StyleFile> FileStyle(std::string_view style) {
    if (!style.starts_with(kFile) || StyleId(style).empty()) return nullptr;
    StyleSource source;
    {
        std::lock_guard l(g_sourceMx);
        source = g_source;
    }
    return source ? source(std::string(style.substr(kFile.size()))) : nullptr;
}

Edits SavedEdits(std::string_view style) {
    const auto f = FileStyle(style);
    return f ? f->edits : Edits{};
}

namespace {
// One of l (a built-in) or f (a file style)
std::shared_ptr<const CompiledStyle> CompileFrom(std::string_view style, const Look* l, std::shared_ptr<const StyleFile> f, const Edits& edits,
                                                 const GameCurve& game) {
    if (!l && !f) return nullptr;
    auto c = std::make_shared<CompiledStyle>();
    c->style = style;
    c->edits = edits;
    bool any = false;
    if (f) {
        for (const auto& [slot, keys] : f->curves)
            if (slot > 0 && slot < kSlotCount && keys.size() >= 2) c->slots[slot] = {keys.data(), keys.data() + keys.size()}, any = true;
        for (const FieldWrite& w : f->weather)
            if (w.off < 0x10 || (w.off - 0x10) % 0x1A0 != kChanceField) c->weather.push_back(w); // (its weights stay in the file)
        c->sky = SkyWrites(f->sky.data(), static_cast<int>(f->sky.size()));
        c->sea = f->sea;
        c->pond = f->pond;
        if (f->hasLighting) {
            c->hasLighting = true;
            for (int sec = 0; sec < 2; sec++)
                for (int i = 0; i < kLightingFields; i++) c->lighting[sec][i] = {kLightOff[i], f->lighting[sec][i]};
        }
        c->source = f->sourceFile;
        c->leftOut = f->leftOut;
        c->file = f;
        any = any || !c->weather.empty() || !c->sky.empty() || !c->sea.empty() || !c->pond.empty() || c->hasLighting;
    } else if (l->slots) {
        std::copy(l->slots, l->slots + kSlotCount, c->slots);
        c->meta = l->meta;
        c->weather.assign(l->weather, l->weather + l->weatherCount);
        c->sky = SkyWrites(l->skyIni, l->skyIniCount);
        c->sea.assign(l->sea, l->sea + l->seaCount);
        c->pond.assign(l->pond, l->pond + l->pondCount);
        if (l->lighting) {
            c->hasLighting = true;
            std::memcpy(c->lighting, l->lighting, sizeof(c->lighting));
        }
        any = true;
    }
    if (PictureOn(edits, "lamps.useStyle")) { // (a bool kept only when off, as the picture switches)
        if (l && l->lamps) c->lamps = std::shared_ptr<const LampSet>(l->lamps, [](const LampSet*) {}), any = true; // static data: never freed
        else if (f && f->lamps) c->lamps = f->lamps, any = true;
    }
    c->lampWarmth = std::clamp(SkyValue(edits, "lamps.warmth", 0.0f), -1.0f, 1.0f);
    c->lampBrightness = std::clamp(SkyValue(edits, "lamps.brightness", 1.0f), 0.0f, 2.0f);
    c->lampGlow = std::clamp(SkyValue(edits, "lamps.glow", 1.0f), 0.0f, 2.0f);
    if (c->lampWarmth != 0.0f || c->lampBrightness != 1.0f || c->lampGlow != 1.0f) any = true;
    for (const LampEdit& le : edits.lamps) {
        LampTweakRow r;
        if (!LampKey(le, r.inst, r.group)) continue;
        r.hasColor = le.hasColor;
        for (int i = 0; i < 3; i++) r.color[i] = std::isfinite(le.color[i]) ? std::clamp(le.color[i], 0.0f, 1.0f) : 1.0f;
        if (r.hasColor && r.color[0] + r.color[1] + r.color[2] <= 0.0f) r.hasColor = false; // (no luminance to match)
        r.brightness = std::isfinite(le.brightness) ? std::clamp(le.brightness, 0.0f, 2.0f) : 1.0f;
        r.reach = std::isfinite(le.reach) ? std::clamp(le.reach, kMinLampReach, 2.0f) : 1.0f;
        if (!r.hasColor && r.brightness == 1.0f && r.reach == 1.0f) continue;
        const auto at = std::lower_bound(c->lampTweaks.begin(), c->lampTweaks.end(), r,
                                         [](const LampTweakRow& a, const LampTweakRow& b) { return a.inst < b.inst || (a.inst == b.inst && a.group < b.group); });
        if (at != c->lampTweaks.end() && at->inst == r.inst && at->group == r.group) *at = r; // (a later row of the same lamp wins)
        else c->lampTweaks.insert(at, r);
    }
    if (!c->lampTweaks.empty()) any = true;
    if (const unsigned has = l ? l->pictures : f->pictures; has && PictureOn(edits, "pictures.all")) {
        unsigned on = 0;
        for (int k = 0; k < kPictureKinds; k++)
            if ((has >> k & 1) && PictureOn(edits, std::string("pictures.") + kPictureKey[k])) on |= 1u << k;
        if (on)
            c->pictures = std::make_shared<const Pictures>(Pictures{l ? l->picturesResource : f->picturesId, has, on,
                                                                    f ? std::shared_ptr<const std::vector<unsigned char>>(f, &f->pictureData) : nullptr});
    }
    std::map<int, std::vector<Key>> own; // slot -> its keys (By hour, then graded)
    for (const CurveEdit& e : edits.curves)
        if (ValidCurve(e)) own[1 + e.weather * 26 + e.curve] = CurveKeys(e);
    // Page rows: the scalar rows (applied on the live values), and what is a curve bake: Light contrast (sun x sqrt C,
    // shade / sqrt C) and Light tint (its luma kept) on the lights, Fog distance / thickness on k11, Dusk speed everywhere
    SkyEdits(edits, *c);
    const auto sv = [&](const char* k) { return SkyValue(edits, std::string("sky.") + k, 1.0f); };
    const float contrast = std::sqrt(std::clamp(sv("contrast"), 0.1f, 2.0f)), dusk = std::clamp(sv("duskSpeed"), 0.5f, 2.0f);
    float tint[3] = {1.0f, 1.0f, 1.0f};
    if (const auto it = edits.values.find("sky.tint"); it != edits.values.end() && it->second.v.size() >= 3) {
        float t[3];
        for (int i = 0; i < 3; i++) t[i] = std::clamp(it->second.v[i], 0.0f, 1.0f);
        if (const float y = NightColour::Luma(t); y > 0.01f && !(t[0] == 1.0f && t[1] == 1.0f && t[2] == 1.0f))
            for (int i = 0; i < 3; i++) tint[i] = std::min(t[i] / y, 2.0f); // a saturated pick (blue: x13.8) would blow out
    }
    WarmthFactors(DayShown(edits, kWarmth, kNight, 0), c->nightTint); // (held to its range, as the curves' own)
    for (int i = 0; i < 3; i++) c->nightTint[i] *= tint[i];
    // Day and night: Sky brightness on the sky and cloud colours (s 0..15), Sunlight and Warmth on the sun light and the
    // water glint (k6, k10), Shade and Warmth on the ambient top / bottom (k7, k8), Haze on the fog distances (k11);
    // Night brightness after them on the night keys of k7 / k8. Brightness on all of those but the fog, the colour rows last
    const int night = NightStep(edits);
    const float bright = std::clamp(sv("brightness"), 0.0f, 2.0f);
    // a slot's keys before the bake: By hour's, else the style's, else the game's (false: none yet)
    const auto baseOf = [&](int slot, std::vector<Key>& base) {
        if (const auto it = own.find(slot); it != own.end()) base = it->second;
        else if (c->slots[slot].begin) base.assign(c->slots[slot].begin, c->slots[slot].end);
        else {
            c->gameKeys = true;
            if (!game || !game(slot, base)) {
                c->needGame = true;
                return false;
            }
        }
        return true;
    };
    // the colour rows: a target (a gain and a shift from the style's colour, read off the Clear curve as the row's swatch
    // does) wins over the older factors
    float tints[std::size(kCurveTints)][3], shifts[std::size(kCurveTints)][3] = {};
    bool tintOn[std::size(kCurveTints)], shiftOn[std::size(kCurveTints)] = {};
    for (size_t t = 0; t < std::size(kCurveTints); t++) {
        float p[3], st[3];
        std::vector<Key> keys;
        tintOn[t] = false;
        if (CurveTargetOf(edits, kCurveTints[t].key, p)) {
            if (!baseOf(1 + kCurveTints[t].shown, keys)) any = true; // (kept with needGame: compiled again on the world's keys)
            else if (CurveTintShown(kCurveTints[t], keys, st)) {
                const float r = CurveTargetShift(st, p, shifts[t]);
                for (float& x : tints[t]) x = r;
                tintOn[t] = r != 1.0f;
                shiftOn[t] = shifts[t][0] != 0.0f || shifts[t][1] != 0.0f || shifts[t][2] != 0.0f;
            }
        } else tintOn[t] = CurveTintOf(edits, kCurveTints[t].key, tints[t]);
    }
    for (int w = 0; w < 5; w++)
        for (int s = 0; s < 22; s++) {
            const int k = s - 10;
            const int gainOf = s < 16 ? kSkyBrightness : k == 6 || k == 10 ? kSunlight : k == 7 || k == 8 ? kShade : k == 11 ? kHaze : -1;
            const bool lit = k == 6 || k == 7 || k == 8 || k == 10;
            float gain[kPartCount], warm[kPartCount];
            BakeMods mods;
            mods.dusk = dusk;
            if (lit)
                for (int i = 0; i < 3; i++) mods.rgb[i] = (k == 7 || k == 8 ? tint[i] / contrast : tint[i] * contrast);
            if (bright != 1.0f && (s < 16 || lit))
                for (int i = 0; i < 3; i++) mods.rgb[i] *= bright;
            for (size_t t = 0; t < std::size(kCurveTints); t++)
                if ((tintOn[t] || shiftOn[t]) && s >= kCurveTints[t].first && s <= kCurveTints[t].last)
                    for (int p = 0; p < kPartCount; p++)
                        if (kCurveTints[t].parts >> p & 1)
                            for (int i = 0; i < 3; i++) {
                                if (tintOn[t]) mods.part[p][i] *= tints[t][i];
                                if (shiftOn[t]) mods.shift[p][i] += shifts[t][i];
                            }
            if (k == 11) {
                mods.fogDistance = std::clamp(sv("fogDistance"), 0.25f, 4.0f);
                mods.fogThickness = std::clamp(sv("fogThickness"), 0.0f, 2.0f);
            }
            bool identity = mods.dusk == 1.0f && mods.fogDistance == 1.0f && mods.fogThickness == 1.0f && mods.rgb[0] == 1.0f && mods.rgb[1] == 1.0f && mods.rgb[2] == 1.0f;
            for (int p = 0; p < kPartCount; p++)
                for (int i = 0; i < 3; i++) identity = identity && mods.part[p][i] == 1.0f && mods.shift[p][i] == 0.0f;
            for (int p = 0; p < kPartCount; p++) {
                gain[p] = gainOf < 0 ? 1.0f : DayValue(edits, gainOf, p, w); // k9 WaterColor: Dusk speed only
                warm[p] = lit ? DayValue(edits, kWarmth, p, w) : 0.0f;
                identity = identity && gain[p] == 1.0f && warm[p] == 0.0f;
            }
            const bool nightKeys = night != 0 && (k == 7 || k == 8);
            if (identity && !nightKeys) continue;
            any = true;
            const int slot = 1 + w * 26 + s;
            std::vector<Key> base, baked;
            if (!baseOf(slot, base)) continue;
            // on the style's canonical keys, before Dusk speed re-times them and the grade adds knots (the grade then scales it)
            if (nightKeys)
                for (size_t i = 0; i < base.size(); i++) // (keys less than an hour apart: a step without their share of the ramp)
                    NightBrightness(base[i], w, k, night, (i && base[i].t - base[i - 1].t < 0.99f) || (i + 1 < base.size() && base[i + 1].t - base[i].t < 0.99f));
            if (BakeCurve(base.data(), base.data() + base.size(), gain, warm, k == 11, baked, mods)) own[slot] = std::move(baked);
        }
    if (!FullMoonNights(edits)) c->fullMoonOff = any = true;
    if (!c->weatherEdits.empty() || !c->skyEdits.empty() || !c->lightEdits.empty() || !c->seaEdits.empty() || !c->pondEdits.empty()) any = true;
    size_t n = 0;
    for (const auto& [slot, keys] : own) n += keys.size();
    c->keys.reserve(n); // no reallocation below: the slots point into it
    for (const auto& [slot, keys] : own) {
        const size_t at = c->keys.size();
        c->keys.insert(c->keys.end(), keys.begin(), keys.end());
        c->slots[slot] = {c->keys.data() + at, c->keys.data() + c->keys.size()};
        any = true;
    }
    return any ? c : nullptr;
}
} // namespace

std::shared_ptr<const CompiledStyle> Compile(std::string_view style, const Edits& edits, const GameCurve& game) {
    const Look* l = FindBuiltin(style);
    return CompileFrom(style, l, l ? nullptr : FileStyle(style), edits, game);
}

std::shared_ptr<const CompiledStyle> Recompile(const CompiledStyle& c, const GameCurve& game) {
    return CompileFrom(c.style, c.file ? nullptr : FindBuiltin(c.style), c.file, c.edits, game);
}

std::string FreeCopyName(const std::string& first, const std::function<bool(const std::string&)>& taken) {
    if (!taken(first)) return first;
    for (int n = 2; n < 1000; ++n)
        if (std::string name = first + " (" + std::to_string(n) + ")"; !taken(name)) return name;
    return first;
}

} // namespace SkyLight
