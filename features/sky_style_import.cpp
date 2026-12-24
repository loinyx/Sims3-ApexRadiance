// Lighting mod import (see sky_style_import.h): tools/sky_light/look_convert.py's convert() in C++, step for step, so the
// same package gives the same values bit for bit (tools/sky_light_test checks both shipped packages). Credits: @loinyx
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS // (_wfopen: as the project builds it)
#endif
#include "sky_style_import.h"
#include "dbpf_read.h"
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#pragma comment(lib, "bcrypt.lib")

namespace SkyLight::Import {
namespace {

using Dbpf::Bytes;

constexpr uint32_t kTexGroup = 0x0076A684; // the group FUN_00C18880 asks the WorldEnvt textures in
constexpr uint32_t kMaxIni = 1u << 20, kMaxDds = 4u << 20, kMaxResource = 16u << 20;
const char* const kSkyW[5] = {"Clear", "PartlyCloudy", "Overcast", "Stormy", "Custom"};  // Sky_*.ini table 0x01183F9C..
const char* const kTexW[5] = {"Clear", "PartlyCloudy", "Overcast", "Stormy", "Special"}; // WorldEnvt* table 0x01184014..
const char* const kCurve[12] = {"SunColor",     "HaloColor",     "SkyDark",          "SkyLight",   "HorizonDark",  "HorizonLight",
                                "SunMoonLight", "AmbientSkyTop", "AmbientSkyBottom", "WaterColor", "SunMoonColor", "FogDistance"};
const char* const kCloud[5] = {"ColorWRTSunDark", "ColorWRTSunLight", "ColorWRTHorizonDark", "ColorWRTHorizonLight", "ColorWRTShadow"};
// SkyCommon.ini (section, key, exe default) in FUN_00C128C0's order (= the built-ins' kSkyIni order)
struct SkyKey {
    const char* section;
    const char* key;
    double dflt;
};
constexpr SkyKey kSkyCommon[] = {
    {"MiscSkyParams", "SunRadius", 150.0},
    {"MiscSkyParams", "SunHaloRadius", 1200.0},
    {"MiscSkyParams", "MoonRadius", 250.0},
    {"MiscSkyParams", "EnableMoonHalo", 1.0},
    {"MiscSkyParams", "SunDegreeOffset", 30.0},
    {"MiscSkyParams", "MoonDegreeOffset", 10.0},
    {"MiscSkyParams", "StarfieldDegreeOffset", 20.0},
    {"MiscSkyParams", "MoonReflectionFactor", 0.25},
    {"MiscSkyParams", "HorizonLightSkewFactor", 0.25},
    {"MiscSkyParams", "HorizonLightMinimum", 0.15},
    {"MiscSkyParams", "SunsetDimmingSpeed", 5.0},
    {"MiscSkyParams", "SunriseTime", 6.0},
    {"MiscSkyParams", "SunsetTime", 18.0},
    {"MiscSkyParams", "SunDominanceTime", 1.0},
    {"MiscSkyParams", "SunDegreeMovementStep", 5.0},
    {"MiscSkyParams", "SunDegreeMovementBlendThreshold", 1.0},
    {"MiscSkyParams", "WeatherRandomizeInterval", 12.0},
    {"Bloom", "BloomThreshold", -0.97},
    {"Bloom", "BloomSlope", 10.0},
    {"MiscSkyParams", "HeatShimmerDistance", -1.0},
    {"UnderSeaFog", "UnderSeaFogStartDist", 5.0},
    {"UnderSeaFog", "UnderSeaFogEndDist", 30.0},
    {"UnderSeaFog", "UnderSeaFogFalloffPower", 1.0}};
// LightingCommon keys in kLightOff order, with each section's exe default ([Lighting], [Lighting1]; 0x006C3080's tables)
struct LightKey {
    const char* key;
    double dflt[2];
};
constexpr LightKey kLight[kLightingFields] = {{"BloomRampThreshold", {1.3, 0.0}},     {"BloomRampIntensity", {1.0, 1.0}},
                                              {"LightProbeSaturation", {0.4, 0.4}},   {"GrayscaleProbeIntensity", {0.5, 0.5}},
                                              {"AmbientProbeScale", {1.0, 0.3}},      {"SunlightScale", {1.0, 1.95}}};
constexpr LightKey kGamma[3] = {{"GammaCurveRed", {0.4, 1.84}}, {"GammaCurveGreen", {0.4, 0.4}}, {"GammaCurveBlue", {0.4, 0.4}}};

float F32(double d) { return static_cast<float>(d); } // python's f32: round to nearest even (inf past the range)
const float kC255 = F32(1.0 / 255.0);                  // 0x01071AE0

std::string Lower(std::string_view s) {
    std::string o(s);
    for (char& c : o)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return o;
}

// look_convert.wtof: the regex [ \t\r\n]*([+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?) parsed as python's float(); false: no number
bool Wtof(std::string_view s, double& out) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
    const size_t start = i;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i] == '-', i++;
    const size_t num = i;
    const auto digits = [&] {
        const size_t a = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++;
        return i - a;
    };
    const size_t whole = digits();
    if (whole) {
        if (i < s.size() && s[i] == '.') i++, digits();
    } else if (i < s.size() && s[i] == '.') {
        i++;
        if (!digits()) return false;
    } else return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-')) j++;
        size_t k = j;
        while (k < s.size() && s[k] >= '0' && s[k] <= '9') k++;
        if (k > j) i = k;
    }
    (void)start;
    double d = 0.0;
    const auto r = std::from_chars(s.data() + num, s.data() + i, d, std::chars_format::general);
    if (r.ec == std::errc::result_out_of_range) { // (python: inf past the range, 0 under it)
        const std::string_view text = s.substr(num, i - num);
        const size_t e = text.find_first_of("eE");
        d = e != std::string_view::npos && text.size() > e + 1 && text[e + 1] == '-' ? 0.0 : HUGE_VAL;
    } else if (r.ec != std::errc()) return false;
    out = neg ? -d : d;
    return true;
}
double Wtof(std::string_view s) {
    double d;
    return Wtof(s, d) ? d : 0.0;
}

// look_convert.Ini (the engine reader 0x004F0040 family): lines trimmed; ';' lines skipped; [name] up to the first ']';
// key = the text before the first '='; the first section and the first key of a name win; names compared case-insensitively
struct Ini {
    std::map<std::string, std::map<std::string, std::string>> sec;
    int duplicates = 0;
    const std::string* Get(std::string_view s, std::string_view k) const {
        const auto it = sec.find(Lower(s));
        if (it == sec.end()) return nullptr;
        const auto kt = it->second.find(Lower(k));
        return kt == it->second.end() ? nullptr : &kt->second;
    }
    double Num(std::string_view s, std::string_view k, double dflt) const {
        const std::string* v = Get(s, k);
        return v ? Wtof(*v) : dflt;
    }
    bool Has(std::string_view s) const { return sec.count(Lower(s)) != 0; }
};
Ini ParseIni(const Bytes& d) {
    std::string text;
    size_t at = 0;
    if (d.size() >= 2 && d[0] == 0xFF && d[1] == 0xFE) { // UTF-16LE (python would read Latin-1 noise; the engine reads wide text)
        for (size_t i = 2; i + 1 < d.size(); i += 2) text += d[i + 1] ? '?' : static_cast<char>(d[i]);
    } else {
        while (d.size() - at >= 3 && d[at] == 0xEF && d[at + 1] == 0xBB && d[at + 2] == 0xBF) at += 3; // UTF-8 BOMs
        text.assign(d.begin() + static_cast<ptrdiff_t>(at), d.end());
    }
    Ini ini;
    std::map<std::string, std::string>* cur = nullptr;
    size_t p = 0;
    while (p <= text.size()) {
        size_t e = text.find_first_of("\r\n", p);
        if (e == std::string::npos) e = text.size();
        std::string_view line(text.data() + p, e - p);
        p = e + 1;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        if (line.empty() || line[0] == ';') continue;
        if (line[0] == '[') {
            const size_t j = line.find(']');
            cur = nullptr;
            if (j != std::string_view::npos && j >= 2) {
                auto [it, fresh] = ini.sec.try_emplace(Lower(line.substr(1, j - 1)));
                if (fresh) cur = &it->second;
                else ini.duplicates++; // (the engine finds the first one)
            }
            continue;
        }
        const size_t eq = line.find('=');
        if (!cur || eq == std::string_view::npos) continue;
        std::string_view k = line.substr(0, eq), v = line.substr(eq + 1);
        while (!k.empty() && (k.front() == ' ' || k.front() == '\t')) k.remove_prefix(1);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.remove_suffix(1);
        while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.remove_suffix(1);
        cur->try_emplace(Lower(k), std::string(v));
    }
    return ini;
}

Key MakeKey(float t, const float v[4]) { return Key{{v[0], v[1], v[2], v[3]}, t, {}}; }

// FUN_00C17DB0 / FUN_00C17EC0: sections Name1..Name24, up to the first without timeOfDay; then FUN_00C178B0's wrap keys
std::vector<Key> CurveFromIni(const Ini& ini, const char* name, bool fog, std::vector<std::string>& notes, const std::string& file) {
    std::vector<Key> keys;
    int i = 1;
    for (; i <= 24; i++) {
        const std::string sec = std::string(name) + std::to_string(i);
        if (!ini.Get(sec, "timeOfDay")) break;
        float v[4];
        if (fog) { // defaults (300, 2000, 1, 2): x start, y end, z 1, w curve
            v[0] = F32(ini.Num(sec, "start", 300.0)), v[1] = F32(ini.Num(sec, "end", 2000.0)), v[2] = 1.0f, v[3] = F32(ini.Num(sec, "curve", 2.0));
        } else {
            const char* const rgb[3] = {"red", "green", "blue"};
            for (int c = 0; c < 3; c++) {
                const std::string* x = ini.Get(sec, rgb[c]);
                v[c] = x ? F32(Wtof(*x) * static_cast<double>(kC255)) : 0.0f;
            }
            v[3] = F32(ini.Num(sec, "value", 1.0));
        }
        const float t = F32(ini.Num(sec, "timeOfDay", 0.0));
        // FUN_00C17800: inserted before the first key with a later time (stable)
        const auto at = std::find_if(keys.begin(), keys.end(), [t](const Key& k) { return k.t > t; });
        keys.insert(at, MakeKey(t, v));
    }
    if (i <= 24 && ini.Has(std::string(name) + std::to_string(i + 1))) notes.push_back(file + " " + name + ": sections after a gap not read");
    if (keys.empty()) keys.push_back(Key{{0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, {}});
    const Key first = keys.front(), last = keys.back();
    keys.insert(keys.begin(), Key{{last.rgba[0], last.rgba[1], last.rgba[2], last.rgba[3]}, F32(static_cast<double>(last.t) - 24.0), {}});
    keys.push_back(Key{{first.rgba[0], first.rgba[1], first.rgba[2], first.rgba[3]}, F32(static_cast<double>(first.t) + 24.0), {}});
    return keys;
}

// look_convert.sanitize: equal times kept once when their values are equal (two different values at one time: the engine
// would divide by zero there, so that curve stays the game's); a single key duplicated at t + 24. False: left out.
bool Sanitize(std::vector<Key>& keys, std::vector<std::string>& notes, const std::string& label) {
    std::vector<Key> out;
    for (const Key& k : keys) {
        if (!out.empty() && k.t == out.back().t) {
            if (std::memcmp(k.rgba, out.back().rgba, sizeof k.rgba) != 0) {
                notes.push_back(std::format("{}: two keys at {} h with different values: left out (the game's curve)", label, k.t));
                return false;
            }
            notes.push_back(std::format("{}: duplicate time {} h dropped", label, k.t));
            continue;
        }
        out.push_back(k);
    }
    if (out.size() == 1) out.push_back(Key{{out[0].rgba[0], out[0].rgba[1], out[0].rgba[2], out[0].rgba[3]}, F32(static_cast<double>(out[0].t) + 24.0), {}});
    for (size_t i = 0; i < out.size(); i++) {
        // strictly increasing, finite, and values a style file holds (|x| < 1e6)
        bool ok = std::isfinite(out[i].t) && std::fabs(out[i].t) < 1e6f && (i == 0 || out[i - 1].t < out[i].t);
        for (float v : out[i].rgba) ok = ok && std::isfinite(v) && std::fabs(v) < 1e6f;
        if (!ok) {
            notes.push_back(label + ": keys out of order or out of range: left out (the game's curve)");
            return false;
        }
    }
    keys = std::move(out);
    return true;
}

// FUN_00C184A0's row order: (target, row); target 0..10 = a curve, 100 + layer * 5 + c = a cloud colour
std::vector<std::pair<int, int>> TexRows() {
    std::vector<std::pair<int, int>> rows;
    int row = 0;
    for (const auto& grp : {std::vector<int>{6, 7, 8}, std::vector<int>{9, 10}, std::vector<int>{0, 1}, std::vector<int>{3, 5, 2, 4}}) {
        for (int k : grp) rows.push_back({k, row}), row += 2;
        row += 1;
    }
    row += 1; // the 0x400 skip after the colour block
    for (int layer = 0; layer < 2; layer++) {
        for (int c = 0; c < 5; c++) rows.push_back({100 + layer * 5 + c, row}), row += 2;
        row += 1;
    }
    return rows;
}

// FUN_00C17FD0: an A8R8G8B8 texture 128 wide, each row 120 keys at f32(i * 0.2) h of f32(f32(byte / 255) * 1.5)
bool TexCurves(const Bytes& data, std::map<int, std::vector<Key>>& out, std::string& why) {
    if (data.size() < 128 || std::memcmp(data.data(), "DDS ", 4) != 0) return why = "not a DDS", false;
    const uint32_t h = Dbpf::At<uint32_t>(data, 12), w = Dbpf::At<uint32_t>(data, 16), flags = Dbpf::At<uint32_t>(data, 80), bits = Dbpf::At<uint32_t>(data, 88);
    const uint32_t m[4] = {Dbpf::At<uint32_t>(data, 92), Dbpf::At<uint32_t>(data, 96), Dbpf::At<uint32_t>(data, 100), Dbpf::At<uint32_t>(data, 104)};
    if (!(flags & 0x40) || bits != 32 || m[0] != 0xFF0000 || m[1] != 0xFF00 || m[2] != 0xFF || m[3] != 0xFF000000u) return why = "not A8R8G8B8", false;
    if (w != 128 || h < 48) return why = std::format("{}x{}, not 128 wide with 48 rows", w, h), false;
    const auto rows = TexRows();
    int last = 0;
    for (const auto& r : rows) last = std::max(last, r.second);
    if (data.size() - 128 < static_cast<size_t>(last) * 512 + 480) return why = "cut short", false;
    const float k02 = 0.2f, k15 = 1.5f;
    for (const auto& [target, row] : rows) {
        std::vector<Key> keys;
        const unsigned char* px = data.data() + 128 + static_cast<size_t>(row) * 512;
        for (int i = 0; i < 120; i++) {
            const unsigned char* p = px + 4 * i; // b, g, r, a
            const unsigned char c[4] = {p[2], p[1], p[0], p[3]};
            float v[4];
            for (int j = 0; j < 4; j++) v[j] = F32(static_cast<double>(F32(c[j] * static_cast<double>(kC255))) * static_cast<double>(k15));
            keys.push_back(MakeKey(F32(i * static_cast<double>(k02)), v));
        }
        out[target] = std::move(keys);
    }
    return true;
}

// look_pictures.chain: a 128 px A8R8G8B8 picture with 8 levels, every texel grey and opaque, as one byte a texel
bool GreyChain(const Bytes& dds, std::vector<unsigned char>& out) {
    if (dds.size() < 128 || std::memcmp(dds.data(), "DDS ", 4) != 0) return false;
    const uint32_t h = Dbpf::At<uint32_t>(dds, 12), w = Dbpf::At<uint32_t>(dds, 16), mips = Dbpf::At<uint32_t>(dds, 28);
    const uint32_t flags = Dbpf::At<uint32_t>(dds, 80), bits = Dbpf::At<uint32_t>(dds, 88);
    const uint32_t m[4] = {Dbpf::At<uint32_t>(dds, 92), Dbpf::At<uint32_t>(dds, 96), Dbpf::At<uint32_t>(dds, 100), Dbpf::At<uint32_t>(dds, 104)};
    if (w != 128 || h != 128 || mips != 8 || !(flags & 0x40) || bits != 32 || m[0] != 0xFF0000 || m[1] != 0xFF00 || m[2] != 0xFF || m[3] != 0xFF000000u) return false;
    if (dds.size() - 128 < 4 * kPictureChain) return false;
    out.resize(kPictureChain);
    for (size_t k = 0; k < kPictureChain; k++) {
        const unsigned char* p = dds.data() + 128 + 4 * k;
        if (!(p[0] == p[1] && p[1] == p[2] && p[3] == 255)) return false;
        out[k] = p[2];
    }
    return true;
}

bool InRange(float v) { return std::isfinite(v) && std::fabs(v) < 1e6f; }

// The names look_convert.VARIANT_NAMES knows: the DOT (Lucky Palms, Sunlit Tides) and Into the Future skies
void VariantHashes(std::set<uint64_t>& dot, std::set<uint64_t>& itf) {
    for (const char* w : kTexW)
        for (const char* v : {"Dumpster", "Rainbow"}) itf.insert(NameHash(std::format("WorldEnvt_{}_{}", w, v))), itf.insert(NameHash(std::format("WorldEnvtIni_{}_{}", w, v)));
    dot.insert(NameHash("DOT05_WorldEnvtIni_Overcast"));
    for (int w = 2; w < 5; w++) dot.insert(NameHash(std::format("DOT06_WorldEnvt_{}", kTexW[w]))), dot.insert(NameHash(std::format("DOT06_WorldEnvtIni_{}", kTexW[w])));
    itf.insert(NameHash("LightingCommon_Dumpster")), itf.insert(NameHash("LightingCommon_Rainbow"));
    for (const char* w : kSkyW) itf.insert(NameHash(std::format("Sky_{}Sky_Meteor", w)));
}

void AddLeftOut(StyleFile& s, const char* id) {
    if (std::find(s.leftOut.begin(), s.leftOut.end(), id) == s.leftOut.end()) s.leftOut.push_back(id);
}

} // namespace

uint64_t NameHash(std::string_view name) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (char c : name) {
        h *= 0x100000001B3ull;
        h ^= static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return h;
}

std::string Sha256File(const std::wstring& path) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32] = {};
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    std::vector<unsigned char> buf(1 << 16);
    size_t n;
    while (ok && (n = fread(buf.data(), 1, buf.size(), f)) > 0) ok = BCryptHashData(hash, buf.data(), static_cast<ULONG>(n), 0) == 0;
    ok = ok && !ferror(f) && BCryptFinishHash(hash, digest, sizeof digest, 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    fclose(f);
    if (!ok) return {};
    std::string hex;
    for (unsigned char b : digest) hex += std::format("{:02x}", b);
    return hex;
}

bool ScanIndex(const std::wstring& path, bool& sky, std::vector<std::pair<uint64_t, uint32_t>>& lites) {
    static const std::set<uint64_t> kSky = [] {
        std::set<uint64_t> s;
        for (int w = 0; w < 5; w++) {
            s.insert(NameHash(std::string("WorldEnvt_") + kTexW[w])), s.insert(NameHash(std::string("WorldEnvtIni_") + kTexW[w]));
            for (const char* part : {"Sky", "Light", "Sea", "1", "2"}) s.insert(NameHash(std::string("Sky_") + kSkyW[w] + part));
        }
        for (const char* n : {"SkyCommon", "LightingCommon", "Sky_Sun", "Sky_SunHalo"}) s.insert(NameHash(n));
        return s;
    }();
    Dbpf::Packs pk;
    pk.want = [](uint32_t t) { return t == kIniType || t == kTexType || t == kLiteType; };
    if (pk.ReadOne(path) != Dbpf::Opened::Ok) return false;
    sky = false;
    lites.clear();
    for (const auto& [k, e] : pk.index) {
        if (k.t == kLiteType) lites.push_back({k.i, k.g});
        else if (kSky.count(k.i)) sky = true;
    }
    return true;
}

Result FromPackage(const std::wstring& path, const std::string& fileName) {
    Result res;
    std::vector<std::string>& notes = res.notes;
    StyleFile& out = res.style;
    {
        FILE* f = _wfopen(path.c_str(), L"rb");
        long long size = -1;
        if (f) _fseeki64(f, 0, SEEK_END), size = _ftelli64(f), fclose(f);
        if (size < 0 || static_cast<unsigned long long>(size) > kMaxPackageBytes) {
            res.error = Error::Unreadable;
            notes.push_back(size < 0 ? "the file could not be opened" : "the file is larger than 512 MB");
            return res;
        }
    }
    Dbpf::Packs pk;
    pk.firstWins = true; // (python's setdefault)
    pk.maxResource = kMaxResource;
    std::unordered_map<uint64_t, std::string> names;
    pk.names = &names;
    switch (pk.ReadOne(path)) {
    case Dbpf::Opened::NotPackage: res.error = Error::NotPackage; return res;
    case Dbpf::Opened::Damaged: res.error = Error::Unreadable, notes.push_back("the package's index could not be read"); return res;
    default: break;
    }
    // look_convert's `by`: the first copy of a (type, instance), whatever its group
    std::map<std::pair<uint32_t, uint64_t>, std::pair<Dbpf::Key, Dbpf::Entry>> by;
    for (const auto& [k, e] : pk.index) {
        auto [it, fresh] = by.try_emplace({k.t, k.i}, k, e);
        if (!fresh && e.seq < it->second.second.seq) it->second = {k, e};
    }
    std::set<std::pair<uint32_t, uint64_t>> used;
    int unreadable = 0;
    const auto load = [&](const Dbpf::Entry& e, uint32_t cap, const std::string& what) {
        bool bad = false;
        Bytes d = e.mem <= cap && e.size <= cap ? pk.Load(e, &bad) : (bad = true, Bytes{});
        if (bad) unreadable++, notes.push_back(what + ": unreadable (too large, cut short or zlib), left out");
        return d;
    };
    const auto iniRes = [&](const std::string& name) -> std::optional<Ini> {
        const auto it = by.find({kIniType, NameHash(name)});
        if (it == by.end()) return std::nullopt;
        used.insert(it->first);
        const int before = unreadable;
        Ini ini = ParseIni(load(it->second.second, kMaxIni, name + ".ini"));
        if (unreadable != before) return std::nullopt; // (as if it were not there)
        return ini;
    };
    out.name = fileName.size() > 8 && _stricmp(fileName.c_str() + fileName.size() - 8, ".package") == 0 ? fileName.substr(0, fileName.size() - 8) : fileName;
    out.origin = "package";
    out.sourceFile = fileName;
    out.sourceSha256 = Sha256File(path);
    bool any = false;

    for (int w = 0; w < 5; w++) {
        std::optional<std::vector<Key>> curves[12], clouds[2][5];
        std::optional<std::array<float, 4>> misc; // StarIntensity, ManmadeLightIntensity, ProbabilityWeight, DaytimeBloom
        std::optional<float> vis[2], sharp[2], scroll[2][2];
        std::string source = "pass-through";
        const auto readMisc = [&](const Ini& ini) { // FUN_00C17490 with scale flag 1; ProbabilityWeight and DaytimeBloom * 255
            const auto m = [&](const char* key, float dflt) {
                const std::string* v = ini.Get("MiscParams", key);
                return v ? F32(Wtof(*v) * static_cast<double>(kC255)) : dflt;
            };
            misc = {m("StarIntensity", 1.0f), m("ManmadeLightIntensity", F32(0.1)), F32(static_cast<double>(m("ProbabilityWeight", 1.0f)) * 255.0),
                    F32(static_cast<double>(m("DaytimeBloom", 0.0f)) * 255.0)};
        };
        const auto readCloud = [&](const Ini& ini, const std::string& params, const std::string& scrollSec, int layer) {
            const std::string* v = ini.Get(params, "VisibilityThreshold");
            vis[layer] = v ? F32(Wtof(*v) * static_cast<double>(kC255)) : F32(0.5);
            const std::string* s = ini.Get(params, "Sharpness");
            sharp[layer] = s ? F32(Wtof(*s)) : F32(0.97);
            scroll[layer][0] = F32(ini.Num(scrollSec, "texCoordU", 0.0));
            scroll[layer][1] = F32(ini.Num(scrollSec, "texCoordV", 0.0));
        };
        const std::string texName = std::string("WorldEnvt_") + kTexW[w];
        auto tex = by.find({kTexType, NameHash(texName)});
        if (tex != by.end() && tex->second.first.g != kTexGroup) {
            notes.push_back(std::format("{} has group {:#x}, the engine asks {:#x}: ignored", texName, tex->second.first.g, kTexGroup));
            tex = by.end();
        }
        bool hasTex = false;
        if (tex != by.end()) {
            used.insert(tex->first);
            std::map<int, std::vector<Key>> tc;
            std::string why;
            const Bytes dds = load(tex->second.second, kMaxDds, texName + ".dds");
            if (!TexCurves(dds, tc, why)) { // (python stops the whole conversion; here only this weather is the game's)
                notes.push_back(texName + ".dds: " + why + ": this weather left out");
                AddLeftOut(out, "someColors");
                res.weatherSource[w] = source;
                continue;
            }
            hasTex = true;
            for (auto& [target, keys] : tc)
                if (target >= 100) clouds[(target - 100) / 5][(target - 100) % 5] = std::move(keys);
                else curves[target] = std::move(keys);
        }
        const std::optional<Ini> wini = hasTex ? iniRes(std::string("WorldEnvtIni_") + kTexW[w]) : std::nullopt;
        if (hasTex && wini) {
            source = "texture+WorldEnvtIni";
            readMisc(*wini);
            for (int L = 0; L < 2; L++) readCloud(*wini, std::format("CloudLayer{}Params", L + 1), std::format("CloudLayer{}ScrollRate", L + 1), L);
            curves[11] = CurveFromIni(*wini, "FogDistance", true, notes, "WorldEnvtIni_" + std::string(kTexW[w]));
        } else {
            if (hasTex) notes.push_back(texName + ".dds without WorldEnvtIni: the Sky INIs overwrite it, its curves stay where none does"), source = "texture-leftover+sky-ini";
            bool files = false;
            const std::pair<const char*, std::vector<int>> parts[] = {{"Sky", {0, 1, 2, 3, 4, 5}}, {"Light", {6, 7, 8, 11}}, {"Sea", {9, 10}}};
            for (const auto& [part, ks] : parts) {
                const std::string nm = std::string("Sky_") + kSkyW[w] + part;
                const std::optional<Ini> ini = iniRes(nm);
                if (!ini) continue;
                files = true;
                for (int k : ks) curves[k] = CurveFromIni(*ini, kCurve[k], k == 11, notes, nm);
                if (std::strcmp(part, "Sky") == 0) readMisc(*ini);
            }
            for (int L = 0; L < 2; L++) {
                const std::string nm = std::format("Sky_{}{}", kSkyW[w], L + 1);
                const std::optional<Ini> ini = iniRes(nm);
                if (!ini) continue;
                files = true;
                for (int c = 0; c < 5; c++) clouds[L][c] = CurveFromIni(*ini, kCloud[c], false, notes, nm);
                readCloud(*ini, "MiscParams", "TextureOffsetChangeRate", L);
            }
            if (files && source == "pass-through") source = "sky-ini";
        }
        res.weatherSource[w] = source;
        for (int k = 0; k < 12; k++)
            if (curves[k]) {
                if (Sanitize(*curves[k], notes, std::format("{} {}", kSkyW[w], kCurve[k]))) out.curves[1 + w * 26 + 10 + k] = std::move(*curves[k]);
                else AddLeftOut(out, "someColors");
            }
        for (int L = 0; L < 2; L++)
            for (int c = 0; c < 5; c++)
                if (clouds[L][c]) {
                    if (Sanitize(*clouds[L][c], notes, std::format("{} L{} {}", kSkyW[w], L + 1, kCloud[c]))) out.curves[1 + w * 26 + 2 * c + L] = std::move(*clouds[L][c]);
                    else AddLeftOut(out, "someColors");
                }
        // look_header's weather writes: with the misc values only (+0x198 ProbabilityWeight is kept, never applied by default)
        if (misc) {
            std::vector<FieldWrite> v = {{WeatherOff(w, 0x190), (*misc)[0]}, {WeatherOff(w, 0x194), (*misc)[1]}, {WeatherOff(w, kChanceField), (*misc)[2]},
                                         {WeatherOff(w, 0x19C), (*misc)[3]}};
            for (int L = 0; L < 2; L++)
                if (vis[L])
                    v.insert(v.end(), {{WeatherOff(w, 0x160 + L * 4), *vis[L]}, {WeatherOff(w, 0x168 + L * 4), *sharp[L]},
                                       {WeatherOff(w, 0x170 + L * 0x10), *scroll[L][0]}, {WeatherOff(w, 0x174 + L * 0x10), *scroll[L][1]}});
            for (const FieldWrite& f : v)
                if (InRange(f.v)) out.weather.push_back(f);
                else notes.push_back(std::format("{} weather value at +{:#x} out of range: left out", kSkyW[w], f.off));
        }
    }

    if (const std::optional<Ini> sc = iniRes("SkyCommon")) { // every key in INI units; a key the mod does not set: the world's own
        for (const SkyKey& k : kSkyCommon) {
            const float v = F32(sc->Num(k.section, k.key, k.dflt));
            const bool set = sc->Get(k.section, k.key) != nullptr;
            out.sky.push_back(InRange(v) ? SkyIni{k.key, v, set} : SkyIni{k.key, F32(k.dflt), false});
        }
    }
    if (const std::optional<Ini> lc = iniRes("LightingCommon")) {
        out.hasLighting = true;
        for (int n = 0; n < 2; n++) {
            const char* sec = n ? "Lighting1" : "Lighting";
            const bool present = lc->Has(sec);
            const auto val = [&](const LightKey& k) { return F32(present ? lc->Num(sec, k.key, k.dflt[n]) : k.dflt[n]); };
            for (int i = 0; i < kLightingFields; i++) out.lighting[n][i] = val(kLight[i]);
            for (const LightKey& g : kGamma)
                if (val(g) != F32(g.dflt[n])) AddLeftOut(out, "gamma"); // (the full-screen gamma is not written)
        }
        for (int n = 0; n < 2; n++)
            for (int i = 0; i < kLightingFields; i++)
                if (!InRange(out.lighting[n][i])) out.hasLighting = false;
        if (!out.hasLighting) notes.push_back("LightingCommon: a value out of range, left out"), std::memset(out.lighting, 0, sizeof out.lighting);
    }
    // Sea.ini / Pond.ini as a whole file (look_header.water_writes): every key the parser reads, as numbers; else left out
    for (const bool pond : {false, true}) {
        const std::optional<Ini> ini = iniRes(pond ? "pond" : "Sea");
        if (!ini) continue;
        std::vector<FieldWrite>& list = pond ? out.pond : out.sea;
        const char* section = pond ? "LiquidPondParams" : "MiscSeaParams";
        bool ok = true;
        for (const NamedOff& k : pond ? PondKeys() : SeaKeys()) {
            const std::string* text = ini->Get(section, k.name);
            double d;
            if (!text || !Wtof(*text, d)) {
                ok = false;
                break;
            }
            float v = F32(d);
            if (std::strcmp(k.name, "sunstretchfactor") == 0) v = v != 0.0f ? F32(1.0 / static_cast<double>(v)) : HUGE_VALF; // (divss)
            ok = ok && InRange(v);
            list.push_back({k.off, v});
        }
        if (!ok) {
            notes.push_back(std::string(pond ? "Pond" : "Sea") + ".ini lacks a key or holds a value out of range: left out");
            list.clear();
            AddLeftOut(out, "water");
        }
    }
    std::stable_sort(out.weather.begin(), out.weather.end(), [](const FieldWrite& a, const FieldWrite& b) { return a.off < b.off; });
    std::stable_sort(out.sea.begin(), out.sea.end(), [](const FieldWrite& a, const FieldWrite& b) { return a.off < b.off; });
    std::stable_sort(out.pond.begin(), out.pond.end(), [](const FieldWrite& a, const FieldWrite& b) { return a.off < b.off; });

    // the sun pictures (look_pictures.py): group 0 textures, kept only as grey opaque 128 px chains (what the swap draws)
    const std::pair<int, const char*> pics[] = {{kSunPicture, "Sky_Sun"}, {kGlowPicture, "Sky_SunHalo"}};
    for (const auto& [bit, name] : pics) {
        const auto it = pk.index.find({kTexType, 0, NameHash(name)});
        if (it == pk.index.end()) continue;
        used.insert({kTexType, NameHash(name)});
        std::vector<unsigned char> chain;
        if (GreyChain(load(it->second, kMaxDds, std::string(name) + ".dds"), chain)) out.pictures |= 1u << bit, out.pictureData.insert(out.pictureData.end(), chain.begin(), chain.end());
        else notes.push_back(std::string(name) + ".dds is not a grey 128 px picture with 8 levels: left out"), AddLeftOut(out, "sunPictures");
    }

    // lamps (lamps_gen.py): every LITE as the reader takes it; the vanilla copy is unknown here (base 0: see the lamp hook)
    int badLamps = 0;
    for (const auto& [k, e] : pk.index) {
        if (k.t != kLiteType) continue;
        used.insert({k.t, k.i});
        const Bytes d = load(e, kMaxResource, std::format("LITE {:016X}", k.i));
        const uint32_t off = Dbpf::At<uint32_t>(d, 0x24), size = Dbpf::At<uint32_t>(d, 0x28);
        bool ok = d.size() >= 0x2C && off <= d.size() && size <= d.size() - off && size >= 16 && std::memcmp(d.data() + off, "LITE", 4) == 0;
        if (ok) {
            const unsigned char* c = d.data() + off;
            uint32_t ver;
            uint16_t occDw;
            std::memcpy(&ver, c + 4, 4), std::memcpy(&occDw, c + 14, 2);
            const size_t n = c[12], occ = c[13], recBytes = n * 128, tail = ver > 2 ? static_cast<size_t>(occDw) * 4 : 0;
            ok = size >= 16 + recBytes + tail && tail == static_cast<size_t>(occDw) * 4 && ValidLite(c + 16, recBytes + tail, n, occ, occDw);
            if (ok && out.lites.size() < 512) {
                LookLite r{};
                r.inst = k.i, r.base = 0, r.group = k.g, r.recOff = static_cast<uint32_t>(out.lampBlob.size());
                r.recCount = static_cast<uint8_t>(n), r.occCount = static_cast<uint8_t>(occ), r.occDw = occDw, r.live = 0;
                out.lampBlob.insert(out.lampBlob.end(), c + 16, c + 16 + recBytes + tail);
                out.lites.push_back(r);
            } else ok = false;
        }
        badLamps += !ok;
    }
    if (badLamps) notes.push_back(std::format("{} lamps (LITE) not as the game reads them: left out", badLamps)), AddLeftOut(out, "lamps");
    // (FindLites looks rows up by (inst, group); a style file keeps them in that order)
    std::stable_sort(out.lites.begin(), out.lites.end(), [](const LookLite& a, const LookLite& b) { return std::tie(a.inst, a.group) < std::tie(b.inst, b.group); });
    if (!out.lites.empty()) MakeLamps(out);

    // what the loaders never read: named for the player when it changes how the game looks
    std::set<uint64_t> dot, itf;
    VariantHashes(dot, itf);
    for (const char* n : {"Sky_Sun", "Sky_SunHalo", "pond", "Sky_Moon", "Sky_Stars"}) names.try_emplace(NameHash(n), n);
    size_t unread = 0; // (a merged package holds thousands: the log gets the first ones and the count)
    for (const auto& [k, e] : pk.index) {
        if (used.count({k.t, k.i}) || k.t == Dbpf::Packs::kNmap) continue;
        const auto nm = names.find(k.i);
        const std::string name = Lower(nm != names.end() ? nm->second : std::format("{:016X}", k.i));
        if (++unread <= 100) notes.push_back(std::format("{:08X}:{:08X}:{:016X} {}: not read by the lighting loaders", k.t, k.g, k.i, name));
        if (dot.count(k.i)) AddLeftOut(out, "variantsDot");
        else if (itf.count(k.i)) AddLeftOut(out, "variantsItf");
        else if (k.t == kIniType && name == "lotrendersettings") AddLeftOut(out, "lotRender");
        else if (k.t == kTexType && name.find("cloud") != std::string::npos) AddLeftOut(out, "cloudPicture");
        else if (k.t == kTexType && name.find("star") != std::string::npos) AddLeftOut(out, "cubePictures");
    }
    if (unread > 100) notes.push_back(std::format("{} more not read by the lighting loaders", unread - 100));
    any = !out.curves.empty() || !out.weather.empty() || std::any_of(out.sky.begin(), out.sky.end(), [](const SkyIni& k) { return k.set; }) || out.hasLighting || !out.sea.empty() || !out.pond.empty() || out.pictures || !out.lites.empty();
    if (!any) res.error = unreadable ? Error::Unreadable : Error::NoSky;
    return res;
}

} // namespace SkyLight::Import
