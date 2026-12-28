// Sky & Light look data (features/sky_light_data.h), offline: every curve the thunk can pass to FUN_00C16DD0 is safe
// (16-byte aligned, at least 2 keys, strictly increasing finite times, finite values), the slots sit where the game's
// curve getters look (1 + w*26 + s), the key counts and sampled values are the packages' as the engine decodes them,
// the never-written fields are absent, and a port of FUN_00C16DD0 / FUN_00C165E0 (single-precision SSE) evaluates every
// curve without the red path, exact at the keys the game returns as they are; a saved Look name loads as the patch loads
// it (StyleId); Compile (features/sky_style.cpp) gives each built-in's generated tables bit for bit and
// nothing for Game, the [sky] writes never touch the four fields Sky & Light leaves alone, and edits survive TOML; a style file (.apexsky) reads back every value bit for bit, a built-in exported and read
// again compiles as the built-in, and a bad file is bounded with only its bad parts left out; the lamp
// table (tools/sky_light/lamps_gen.py) has the 32-byte rows, counts and bounds the hook relies on and its FNV-1a 64; in both
// build flavours (run.ps1 builds this with and without APEX_NO_DEV_TOOLS).
// Part of Apex Radiance. Credits: @loinyx
#define _CRT_SECURE_NO_WARNINGS // (getenv: the test reads its package paths)
#include "night_colour.h"
#include "sky_light_data.h"
#include "sky_style.h"
#include "sky_style_import.h"
#include "sky_hours.h"
#include "sea_patches.h"
#include "../ui/color_math.h"
#include <bit>
#include <cmath>
#include <iterator>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <chrono>

using namespace SkyLight;

void EachLampChecks(); // (below main's helpers)
void StyleFileChecks();
void DeleteUndoChecks();
void ImportChecks();
void ByHourChecks();
void StudioChecks();
void MatchChecks();
void HistoryChecks();

namespace {

int g_checks = 0, g_fails = 0;
void Check(bool ok, const char* text) {
    ++g_checks;
    if (!ok) ++g_fails, std::printf("FAIL: %s\n", text);
}
bool Bits(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
bool Bits4(const float* a, const float* b) { return std::memcmp(a, b, 16) == 0; }

// FUN_00C16DD0 and its lerp FUN_00C165E0
void Eval(const CurveRef& c, float t, float out[4]) {
    const Key* k = c.begin;
    int hi = static_cast<int>(c.end - c.begin) - 1, lo = 0;
    if (hi <= 0) { out[0] = 1, out[1] = 0, out[2] = 0, out[3] = 1; return; }
    if (k[0].t > t) { std::memcpy(out, k[0].rgba, 16); return; }
    if (t > k[hi].t) { std::memcpy(out, k[hi].rgba, 16); return; }
    if (hi > 1) {
        do {
            const int mid = (hi + lo) / 2;
            const float m = k[mid].t;
            if (m > t) hi = mid;
            else if (t > m) lo = mid;
            else { std::memcpy(out, k[mid].rgba, 16); return; }
        } while (hi - lo > 1);
    }
    const Key& a = k[lo];
    const Key& b = k[hi];
    const float f = (t - a.t) / (b.t - a.t);
    for (int i = 0; i < 4; i++) out[i] = f * (b.rgba[i] - a.rgba[i]) + a.rgba[i];
}

float Tx(int b) { return (static_cast<float>(b) * (1.0f / 255.0f)) * 1.5f; } // FUN_00C17FD0
float TexTime(int i) { return static_cast<float>(static_cast<double>(i) * static_cast<double>(0.2f)); } // x87 i*0.2f, stored
bool TexKey(const CurveRef& c, int i, int r, int g, int b, int a) {
    const float want[4] = {Tx(r), Tx(g), Tx(b), Tx(a)};
    return c.end - c.begin == 120 && Bits(c.begin[i].t, TexTime(i)) && Bits4(c.begin[i].rgba, want);
}
const CurveRef& Curve(const Look& l, int w, int k) { return l.slots[11 + w * 26 + k]; }
const FieldWrite* Find(const FieldWrite* f, int n, int off) {
    for (int i = 0; i < n; i++)
        if (f[i].off == off) return &f[i];
    return nullptr;
}
bool Is(const FieldWrite* f, int n, int off, float v) {
    const FieldWrite* w = Find(f, n, off);
    return w && Bits(w->v, v);
}

void CheckLook(const Look& l, int keys) {
    int total = 0;
    for (int i = 0; i < kSlotCount; i++) {
        const CurveRef& c = l.slots[i];
        if (!c.begin) { Check(!c.end, "an empty slot has no end"); continue; }
        const long long n = c.end - c.begin;
        total += static_cast<int>(n);
        Check(reinterpret_cast<uintptr_t>(c.begin) % 16 == 0, "keys 16-byte aligned (movaps)");
        Check(n >= 2, "at least 2 keys (else red)");
        for (long long j = 0; j < n; j++) {
            Check(std::isfinite(c.begin[j].t), "finite time");
            for (float v : c.begin[j].rgba) Check(std::isfinite(v), "finite value");
            if (j) Check(c.begin[j - 1].t < c.begin[j].t, "strictly increasing times");
        }
        for (float t = 0.0f; t <= 24.0f; t += 0.1f) { // never red, always finite
            float out[4];
            Eval(c, t, out);
            for (float v : out) Check(std::isfinite(v), "finite evaluation");
        }
        // interior keys and the first (of more than 2) come back as they are; the last only through the lerp at f = 1
        for (long long j = (n > 2 ? 0 : 1); j + 1 < n; j++) {
            float out[4];
            Eval(c, c.begin[j].t, out);
            Check(Bits4(out, c.begin[j].rgba), "a key's time gives the key");
        }
        float out[4], want[4];
        const Key& a = c.begin[n - 2];
        const Key& b = c.begin[n - 1];
        Eval(c, b.t, out);
        for (int i2 = 0; i2 < 4; i2++) want[i2] = 1.0f * (b.rgba[i2] - a.rgba[i2]) + a.rgba[i2];
        Check(Bits4(out, want), "the last key's time is the lerp at 1");
        Eval(c, b.t + 0.5f, out);
        Check(Bits4(out, b.rgba), "past the last key: the last key");
    }
    Check(total == keys && total == l.meta->keyCount, "key total");
    Check(!l.slots[0].begin, "slot 0 is not a curve");
    for (int w = 0; w < 5; w++)
        for (int s = 22; s < 26; s++) Check(!l.slots[1 + w * 26 + s].begin, "slots 22..25 of a weather are not curves");
    for (int i = 0; i < l.skyCount; i++) {
        const int o = l.sky[i].off;
        Check(o != 0x9B8 && o != 0x9A0 && o != 0x9A8 && o != 0x9E4 && o != 0x9DC, "never-written SkyCommon field");
    }
    for (int i = 0; i < l.weatherCount; i++) Check((l.weather[i].off - 0x10) % 0x1A0 != 0x198, "probability is not written");
    Check(Find(l.sky, l.skyCount, 0x9D4) && Find(l.sky, l.skyCount, 0x9D8), "0x9D4 and 0x9D8 together");
    static const uint16_t kOff[kLightingFields] = {0x00, 0x04, 0x10, 0x14, 0x40, 0x48};
    Check(l.lighting != nullptr, "lighting present");
    for (int s = 0; s < 2 && l.lighting; s++)
        for (int i = 0; i < kLightingFields; i++) Check(l.lighting[s][i].off == kOff[i], "lighting field order");
}

bool SameWrites(const std::vector<FieldWrite>& a, const FieldWrite* b, int n) {
    if (static_cast<int>(a.size()) != n) return false;
    for (int i = 0; i < n; i++)
        if (a[i].off != b[i].off || !Bits(a[i].v, b[i].v)) return false;
    return true;
}

void CheckCompile() {
    Check(Compile(kGameStyle, {}) == nullptr, "Game with no edits compiles to nothing (byte-identical)");
    Check(Compile("file:Missing.apexsky", {}) == nullptr && Compile("builtin:nope", {}) == nullptr, "a style that is not there: the game's sky");
    for (int i = 1; i < kLookCount; i++) {
        const Look& l = kLooks[i];
        const auto c = Compile(std::string("builtin:") + l.id, {});
        Check(c != nullptr && c->meta == l.meta && c->keys.empty(), "a built-in compiles, its keys stay in the header");
        if (!c) continue;
        bool same = true;
        for (int s = 0; s < kSlotCount; s++) {
            const CurveRef& a = c->slots[s];
            const CurveRef& b = l.slots[s];
            same = same && a.end - a.begin == b.end - b.begin && (!a.begin || std::memcmp(a.begin, b.begin, (b.end - b.begin) * sizeof(Key)) == 0);
        }
        Check(same, "Compile(built-in) curves equal the generated slots bit for bit");
        Check(SameWrites(c->weather, l.weather, l.weatherCount), "Compile(built-in) weather writes equal kWeather");
        Check(SameWrites(c->sky, l.sky, l.skyCount), "Compile(built-in) sky writes (SkyWrites of kSkyIni) equal kSky");
        Check(c->hasLighting == (l.lighting != nullptr) && (!l.lighting || std::memcmp(c->lighting, l.lighting, sizeof(c->lighting)) == 0),
              "Compile(built-in) lighting equals kLighting");
        Check((c->lamps.get() == l.lamps) && !c->gameKeys, "Compile(built-in) lamps are its table; no world keys");
        Check(SameWrites(c->sea, l.sea, l.seaCount) && SameWrites(c->pond, l.pond, l.pondCount) && c->seaEdits.empty() && c->pondEdits.empty(),
              "Compile(built-in) water writes equal kSea / kPond, no edits");
        // Sea.ini is a whole file: all 29 keys the parser reads, every one at a body offset of the same key
        bool seaOk = l.seaCount == 29, wdf = false;
        for (int k = 0; k < l.seaCount; k++) {
            const uint16_t o = l.sea[k].off, b = BodyOff(o);
            seaOk = seaOk && o >= 0x170 && o <= 0x2C4 && o % 4 == 0 && b - o >= 0x1A8 && b - o <= 0x1C4 && std::isfinite(l.sea[k].v);
            wdf = wdf || o == kWaterDepthOff;
        }
        Check(seaOk && wdf, "a built-in's sea table is the whole file, with WaterDepthFactor");
        float stretch = -1.0f;
        for (int k = 0; k < l.seaCount; k++)
            if (l.sea[k].off == 0x1E0) stretch = l.sea[k].v;
        volatile float one = 1.0f, sf = 1.5f; // both looks' SunStretchFactor; held as 1.0f / x (divss)
        Check(Bits(stretch, one / sf), "SunStretchFactor is stored as its single-precision reciprocal");
        Check(l.pictures ? c->pictures && c->pictures->has == l.pictures && c->pictures->on == l.pictures && c->pictures->resource == l.picturesResource
                         : !c->pictures,
              "a built-in's sky pictures are all drawn by default, and only a style that carries some has them");
        if (!l.pictures) continue;
        Edits e;
        SetPicture(e, "pictures.sun", false);
        auto p = Compile(std::string("builtin:") + l.id, e);
        Check(p && p->pictures && !(p->pictures->on & 1u << kSunPicture) && p->pictures->on == (l.pictures & ~(1u << kSunPicture)), "Sun picture off leaves the others");
        Check(EditsFromToml(EditsToToml(e)) == e, "picture switches round-trip through TOML");
        SetPicture(e, "pictures.sun", true);
        Check(e.Empty(), "a picture switched back on keeps no edit");
        SetPicture(e, "pictures.all", false);
        p = Compile(std::string("builtin:") + l.id, e);
        Check(p && !p->pictures, "Style's sky pictures off: no pictures, the rest of the style stays");
    }
    {
        Edits e;
        SetPicture(e, "pictures.all", false);
        const auto g = Compile(kGameStyle, e);
        Check(!g || !g->pictures, "Game carries no pictures");
    }
    // the guard: every SkyCommon key set, the four fields Sky & Light never writes still are not
    {
        SkyIni all[] = {{"SunRadius", 150, true},       {"HorizonLightMinimum", 0.15f, true}, {"EnableMoonHalo", 1, true},  {"MoonDegreeOffset", 10, true},
                        {"HeatShimmerDistance", -1, true}, {"SunDegreeMovementStep", 5, true}, {"SunDegreeMovementBlendThreshold", 1, true}};
        bool clean = true;
        for (const FieldWrite& w : SkyWrites(all, static_cast<int>(std::size(all)))) clean = clean && SkyWriteAllowed(w.off);
        Check(clean, "SkyWrites never emits a refused field");
        Check(!SkyWriteAllowed(0x9B8) && !SkyWriteAllowed(0x9A0) && !SkyWriteAllowed(0x9A8) && !SkyWriteAllowed(0x9E4) && SkyWriteAllowed(0x994),
              "the sky-write guard refuses 0x9B8, 0x9A0, 0x9A8, 0x9E4");
        SkyIni none[] = {{"SunRadius", 150, false}};
        Check(SkyWrites(none, 1).empty(), "a value the package leaves to the exe default is not written");
    }
    // edits: TOML round trip, bounds, and a By-hour curve on Game
    {
        Edits e;
        e.values["day.sunlight.dusk.all"] = {{1.25f}, false};
        e.values["sky.tint"] = {{1.0f, 1.0f, 1.0f}, false}; // white: no tint, so the curves below are the By-hour and Dusk ones
        e.values["sky.dayGlow"] = {{1.0f}, true};
        e.values["fullMoon"] = {{0.0f}, true};
        e.values["weatherEvery"] = {{12.0f}, false};
        e.curves.push_back({0, CurveSlot("SunMoonLight"), {{{1, 0, 0, 1}, 0.0f, {}}, {{0, 0, 1, 1}, 12.0f, {}}, {{1, 1, 1, 1}, 24.0f, {}}}});
        e.lamps.push_back({"0x1234", "0x0", {1.0f, 0.75f, 0.5f}, 1.5f, 0.5f, true});
        e.lamps.push_back({"0x99", "0x1", {1.0f, 1.0f, 1.0f}, 1.0f, 2.0f, false}); // (no color: none written, none read back)
        const Edits back = EditsFromToml(EditsToToml(e));
        Check(back == e, "edits survive TOML");
        Check(CurveSlot("SunMoonLight") == 16 && CurveSlot("clouds2.ColorWRTShadow") == 9 && CurveSlot("nope") == -1 && std::strcmp(CurveName(9), "clouds2.ColorWRTShadow") == 0,
              "curve names");
        const auto g = Compile(kGameStyle, e);
        const CurveRef& r = g ? g->slots[1 + 16] : CurveRef{};
        // (graded too by Sunlight at Dusk: the 6 knots join its 3 keys, the noon key stays)
        Check(g && r.end - r.begin == 9 && reinterpret_cast<uintptr_t>(r.begin) % 16 == 0 && r.begin[4].t == 12.0f && r.begin[4].rgba[2] == 1.0f,
              "a By-hour curve on Game: its own aligned keys, graded on top");
        Check(g && !g->slots[1 + 26 + 16].begin && g->sky.empty() && !g->hasLighting, "Game with edits writes only the edits");
        const auto x = Compile("builtin:etherealGlow", e);
        Check(x && x->slots[17].begin == x->keys.data() && x->slots[18].begin == kLooks[1].slots[18].begin, "an edited curve replaces the built-in's, the rest stay");

        toml::table bad;
        bad.insert("sky", toml::table{{"stars", std::numeric_limits<double>::infinity()}, {"sunSize", 2.0}, {"tint", toml::array{1, 2, 3, 4, 5}}});
        toml::array keys;
        keys.push_back(toml::array{5.0, 1, 1, 1, 1});
        keys.push_back(toml::array{1.0, 1, 1, 1, 1});
        bad.insert("curve", toml::array{toml::table{{"weather", 0}, {"curve", "SunColor"}, {"keys", keys}}, toml::table{{"weather", 9}, {"curve", "SunColor"}}});
        const Edits b = EditsFromToml(bad);
        Check(b.values.size() == 1 && b.values.count("sky.sunSize") && b.curves.empty(), "bad edits are left out one by one");
    }
}

float Y(const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }
bool SameSlots(const CompiledStyle& c, const CurveRef* want) {
    for (int s = 0; s < kSlotCount; s++) {
        const CurveRef& a = c.slots[s];
        const CurveRef& b = want[s];
        if (a.end - a.begin != b.end - b.begin || (a.begin && std::memcmp(a.begin, b.begin, (b.end - b.begin) * sizeof(Key)) != 0)) return false;
    }
    return true;
}

// Day and night (sky_style.cpp): weights, the bake, the slider map, Full moon nights
void CheckDay() {
    bool sum = true, part = true;
    for (int i = -2400; i <= 4800; i++) {
        float w[kPartCount];
        PartWeights(static_cast<float>(i) * 0.01f, w);
        float t = 0.0f;
        for (float x : w) t += x, part = part && x >= 0.0f && x <= 1.0f;
        sum = sum && std::fabs(t - 1.0f) <= 1e-6f;
    }
    Check(sum && part, "part-of-day weights sum to 1 at every hour");
    Check(PartAt(3.0f) == kNight && PartAt(6.0f) == kDawn && PartAt(12.0f) == kDay && PartAt(18.0f) == kDusk && PartAt(21.0f) == kNight, "PartAt");

    // neutral sliders: nothing on Game, the built-in's table bit for bit
    Edits neutral;
    for (int k = 0; k < kDaySliderCount; k++)
        for (int p = 0; p < kPartCount; p++) neutral.values[DayKey(k, p, 0)] = {{DayNeutral(k)}, false};
    neutral.values["fullMoon"] = {{1.0f}, true};
    Check(Compile(kGameStyle, neutral) == nullptr, "Game with neutral sliders compiles to nothing");
    const auto en = Compile("builtin:etherealGlow", neutral);
    Check(en && SameSlots(*en, kLooks[1].slots) && en->keys.empty(), "neutral sliders: the style's table bit for bit");
    {
        const CurveRef& c = kLooks[1].slots[17];
        const float one[4] = {1, 1, 1, 1}, zero[4] = {};
        std::vector<Key> out;
        Check(BakeCurve(c.begin, c.end, one, zero, false, out) && out.size() == static_cast<size_t>(c.end - c.begin) &&
                  std::memcmp(out.data(), c.begin, out.size() * sizeof(Key)) == 0,
              "a neutral bake gives the base keys bit for bit");
    }

    // Night hides Sunlight
    Edits night;
    SetDay(night, kSunlight, kNight, 0, 2.0f);
    Check(DayValue(night, kSunlight, kNight, 0) == 1.0f && Compile(kGameStyle, night) == nullptr, "Sunlight at Night does nothing (Moonlight's)");

    // warmth keeps the luma at the keys and between them
    {
        const CurveRef& c = kLooks[1].slots[17]; // Ethereal Glow Clear SunMoonLight (texture route)
        const float one[4] = {1, 1, 1, 1}, warm[4] = {0.5f, -0.3f, 1.0f, 0.0f};
        std::vector<Key> out;
        const bool ok = BakeCurve(c.begin, c.end, one, warm, false, out);
        Check(ok && out.size() > static_cast<size_t>(c.end - c.begin), "a part-varying grade adds keys at the knots");
        bool luma = ok, changed = false;
        const CurveRef b{out.data(), out.data() + out.size()};
        for (int i = 0; ok && i <= 2400; i++) {
            const float t = static_cast<float>(i) * 0.01f;
            float x[4], y[4];
            Eval(c, t, x);
            Eval(b, t, y);
            luma = luma && std::fabs(Y(x) - Y(y)) <= 1e-6f * std::max(1.0f, Y(x));
            changed = changed || !Bits(x[0], y[0]);
        }
        Check(luma && changed, "warmth keeps the luma within 1e-6, at and between keys");
        float w[3] = {0.4f, 0.5f, 0.6f};
        WarmthShift(w, 1.0f);
        Check(w[0] > w[2] && std::fabs(Y(w) - 0.4f * 0.2126f - 0.5f * 0.7152f - 0.6f * 0.0722f) < 1e-6f, "warm is warmer, same luma");
    }

    // the slider map on a built-in: Sunlight at Dusk touches k6 and k10 of every weather the style has, nothing else
    {
        Edits e;
        SetDay(e, kSunlight, kDusk, 0, 1.5f);
        const auto c = Compile("builtin:directorsCut", e);
        bool map = c != nullptr && !c->needGame;
        for (int w = 0; map && w < 5; w++)
            for (int s = 0; s < 26; s++) {
                const int slot = 1 + w * 26 + s;
                const bool want = (s == 16 || s == 20) && kLooks[2].slots[slot].begin;
                map = map && (c->slots[slot].begin != kLooks[2].slots[slot].begin) == want;
            }
        Check(map, "Sunlight grades k6 and k10 only");
        // noon keys (Day = 1) stay bit for bit
        bool noon = c != nullptr;
        for (const Key* k = c ? c->slots[17].begin : nullptr; k && k != c->slots[17].end; k++)
            if (k->t >= 8.0f && k->t <= 16.0f)
                for (const Key* g = kLooks[2].slots[17].begin; g != kLooks[2].slots[17].end; g++)
                    if (g->t == k->t) noon = noon && Bits4(g->rgba, k->rgba);
        Check(noon, "a Dusk grade leaves the day's keys as they are");
    }

    // Game: the world's keys, copied by the engine; without them the slot waits
    {
        Edits e;
        SetDay(e, kHaze, kDay, 0, 2.0f);
        const auto wait = Compile(kGameStyle, e);
        Check(wait && wait->needGame && wait->gameKeys && !wait->slots[22].begin, "Game graded with no world: waits for the world's keys");
        const GameCurve world = [](int slot, std::vector<Key>& out) {
            if (slot != 22) return false; // Clear FogDistance only
            out = {{{200, 2000, 1, 0.5f}, -4.0f, {}}, {{200, 2000, 1, 0.5f}, 28.0f, {}}};
            return true;
        };
        const auto g = Compile(kGameStyle, e, world);
        const CurveRef& f = g ? g->slots[22] : CurveRef{};
        bool fog = g && g->gameKeys && g->needGame && f.end - f.begin == 8; // other weathers still wait; 6 knots added
        for (const Key* k = f.begin; fog && k != f.end; k++) {
            float w[kPartCount];
            PartWeights(k->t, w);
            const float d = 1.0f / (w[kDawn] + 2.0f * w[kDay] + w[kDusk] + w[kNight]);
            fog = std::fabs(k->rgba[0] - 200.0f * d) < 1e-3f && std::fabs(k->rgba[1] - 2000.0f * d) < 1e-2f && k->rgba[2] == 1.0f && k->rgba[3] == 0.5f;
        }
        Check(fog, "Haze divides the fog distances, keeps .z and .w");
    }

    // picks, weathers, reset
    {
        Edits e;
        SetDay(e, kShade, kDawn, 0, 1.5f);
        SetDay(e, kShade, kDawn, 3, 0.5f); // Overcast
        bool differs = false;
        Check(DayShown(e, kShade, kDawn, 0, &differs) == 1.5f && differs && DayValue(e, kShade, kDawn, 2) == 0.5f && DayValue(e, kShade, kDawn, 4) == 1.5f,
              "a weather's own value; Custom follows all");
        SetDay(e, kShade, kDawn, 3, 1.5f);
        Check(!e.values.count(DayKey(kShade, kDawn, 3)), "a weather equal to all keeps no value");
        ResetDay(e, kDawn, 2);
        Check(DayValue(e, kShade, kDawn, 1) == 1.0f && DayValue(e, kShade, kDawn, 0) == 1.5f && DayChanged(e, kDawn, 0) && !DayChanged(e, kDawn, 2), "one weather put back as saved");
        ResetDay(e, kDawn, 0);
        Check(e.Empty() && EditsFromToml(EditsToToml(e)).Empty(), "a part put back as saved leaves no edits");
        SetDay(e, kWarmth, kDusk, 0, -0.25f);
        Check(EditsFromToml(EditsToToml(e)) == e, "day edits survive TOML");
    }

    // Full moon nights
    Edits fm;
    fm.values["fullMoon"] = {{0.0f}, true};
    const auto f = Compile(kGameStyle, fm);
    Check(!FullMoonNights(fm) && f && f->fullMoonOff && !f->hasLighting && !f->gameKeys, "Full moon nights off on Game: compiled, nothing else");
}


// Night brightness (sky_style.cpp NightBrightness): Director's Cut gives its source's darker / brighter night
// ambient bit for bit (values from the source's darker / brighter variants as look_header.py writes them),
// only on the night keys; Normal stores nothing; any style's night gets monotonically darker / brighter
void CheckNightBrightness() {
    Edits e;
    SetNightStep(e, 0);
    Check(e.Empty() && NightStep(e) == 0, "Normal is not stored");
    const auto dc = [&](int step) {
        Edits x;
        SetNightStep(x, step);
        return Compile("builtin:directorsCut", x);
    };
    const auto bal = Compile("builtin:directorsCut", e);
    Check(bal && SameSlots(*bal, kLooks[2].slots) && bal->keys.empty(), "Normal: Director's Cut as it is");
    struct Want { int step; float top, bottom; };
    for (const Want& want : {Want{-2, 0.00392156886f, 0.0f}, Want{2, 0.372549027f, 0.274509817f}}) {
        const auto c = dc(want.step);
        bool same = c && !c->needGame, night = same, changed = false;
        for (int slot = 1; same && slot < kSlotCount; slot++) {
            const int s = (slot - 1) % 26;
            const CurveRef& a = c->slots[slot];
            const CurveRef& b = kLooks[2].slots[slot];
            if (s != 17 && s != 18) {
                same = a.begin == b.begin && a.end == b.end;
                continue;
            }
            same = a.end - a.begin == b.end - b.begin;
            for (long long i = 0; same && i < a.end - a.begin; i++) {
                const Key& x = a.begin[i];
                const Key& y = b.begin[i];
                float part[kPartCount];
                PartWeights(y.t, part);
                same = Bits(x.t, y.t) && Bits(x.rgba[3], y.rgba[3]);
                const float to = s == 17 ? want.top : want.bottom;
                // Overcast AmbientSkyBottom's -6 key is canonical 18 h (Dusk): the mod leaves it too
                if (part[kNight] == 1.0f) night = night && Bits(x.rgba[0], to) && Bits(x.rgba[1], to) && Bits(x.rgba[2], to), changed = true;
                else same = same && Bits4(x.rgba, y.rgba);
            }
        }
        Check(same && night && changed, want.step < 0 ? "Darkest: the source's darker nights bit for bit" : "Brightest: the source's brighter nights bit for bit");
    }
    // every step on Game's own keys: night darker to brighter, the day's key untouched, the hue kept
    const GameCurve world = [](int slot, std::vector<Key>& out) {
        if ((slot - 1) % 26 != 17) return false;
        out = {{{0.1f, 0.15f, 0.3f, 1.0f}, 2.0f, {}}, {{0.6f, 0.6f, 0.6f, 1.0f}, 12.0f, {}}, {{0.1f, 0.15f, 0.3f, 1.0f}, 22.0f, {}}};
        return true;
    };
    float blue[kNightSteps] = {};
    bool day = true, hue = true;
    for (int step = -2; step <= 2; step++) {
        Edits x;
        SetNightStep(x, step);
        const auto c = Compile(kGameStyle, x, world);
        if (step == 0) {
            day = day && c == nullptr; // Normal on Game: nothing written
            blue[2] = 0.3f;
            continue;
        }
        const CurveRef& r = c ? c->slots[18] : CurveRef{}; // Clear AmbientSkyTop
        if (r.end - r.begin != 3) {
            day = false;
            continue;
        }
        blue[step + 2] = r.begin[0].rgba[2];
        day = day && r.begin[1].rgba[0] == 0.6f;
        hue = hue && std::fabs(r.begin[0].rgba[2] / r.begin[0].rgba[0] - 3.0f) < 1e-4f && Bits4(r.begin[0].rgba, r.begin[2].rgba);
    }
    const bool rising = blue[0] < blue[1] && blue[1] < blue[2] && blue[2] < blue[3] && blue[3] < blue[4];
    Check(rising && day && hue, "Night brightness on Game's keys: ordered steps, day kept, hue kept");
    // on the style's canonical keys: Dusk speed keeps every night key at Darkest's value, and the grade's 4.5 h knot is
    // Darkest's own ramp there (not a darkened copy of the style's ramp)
    {
        const auto dark = dc(-2);
        Edits x;
        SetNightStep(x, -2);
        SetSky(x, "sky.duskSpeed", 0.5f, 1.0f);
        const auto fast = Compile("builtin:directorsCut", x);
        SetSky(x, "sky.duskSpeed", 1.0f, 1.0f);
        SetDay(x, kWarmth, kDawn, 0, 0.5f);
        const auto warm = Compile("builtin:directorsCut", x);
        const auto at = [](const CurveRef& r, float to) {
            int n = 0;
            for (const Key* k = r.begin; k != r.end; k++) n += Bits(k->rgba[0], to) && Bits(k->rgba[2], to);
            return n;
        };
        const auto all = [&](const CompiledStyle& c) {
            int n = 0;
            for (int w = 0; w < 5; w++) n += at(c.slots[1 + w * 26 + 17], 0.00392156886f) + at(c.slots[1 + w * 26 + 18], 0.0f);
            return n;
        };
        Check(dark && fast && all(*dark) > 0 && all(*fast) == all(*dark),
              "Darkest with Dusk speed: the same night keys at the mod's value");
        bool knot = false;
        if (dark && warm) {
            const CurveRef& d = dark->slots[18];
            for (const Key* k = warm->slots[18].begin; k != warm->slots[18].end; k++) {
                if (std::fabs(k->t - 4.5f) > 1e-4f) continue;
                const Key* hi = d.begin;
                while (hi != d.end && hi->t < 4.5f) hi++;
                if (hi == d.begin || hi == d.end) break;
                const Key* lo = hi - 1;
                const float f = (4.5f - lo->t) / (hi->t - lo->t), want = f * (hi->rgba[0] - lo->rgba[0]) + lo->rgba[0];
                knot = std::fabs(k->rgba[0] - want) <= 1e-6f + 1e-4f * std::fabs(want);
            }
        }
        Check(knot, "Darkest with a Dawn grade: the 4.5 h knot on Darkest's ramp");
    }
    // a style with a key every 12 minutes fades in and out of its darker or brighter night, as Director's Cut does
    for (const int step : {-2, 2}) {
        SetNightStep(e, step);
        const auto c = Compile("builtin:etherealGlow", e), plain = Compile("builtin:etherealGlow", {});
        float worst = 0.0f;
        for (int w = 0; w < 3; w++)
            for (int s : {17, 18})
                for (int i = 0; c && plain && i < 1440; i++) {
                    float at[4], next[4], was[4], then[4];
                    const float t = static_cast<float>(i) / 60.0f;
                    if (t > 23.5f) continue; // (the texture's last key is its own)
                    Eval(c->slots[1 + w * 26 + s], t, at), Eval(c->slots[1 + w * 26 + s], t + 0.2f, next);
                    Eval(plain->slots[1 + w * 26 + s], t, was), Eval(plain->slots[1 + w * 26 + s], t + 0.2f, then);
                    worst = std::max(worst, std::fabs(Y(next) - Y(at)) - std::fabs(Y(then) - Y(was)));
                }
        Check(c && worst < 0.03f, step < 0 ? "Darkest fades in at dusk on every style" : "Brightest fades in at dusk on every style");
    }
    SetNightStep(e, -1);
    Check(EditsFromToml(EditsToToml(e)) == e && NightStep(e) == -1, "Night brightness survives TOML");
}


// Page rows (sky_style.cpp): the merged write lists, their guard, Dusk speed
void CheckSkyTab() {
    // every row set: the sky list never holds a guarded offset, even where a style or an edit names one
    Edits all;
    for (const char* k : {"duskSpeed", "stars", "sunSize", "sunGlow", "moonSize", "cloudCover", "fogDistance", "fogThickness", "wind", "cloudSoftness",
                          "underwaterFog", "colorful", "contrast", "glow", "greyTone"})
        SetSky(all, std::string("sky.") + k, 1.5f, 1.0f);
    SetSky(all, "sky.sunrise", 7.0f, 6.0f);
    SetSky(all, "sky.sunset", 20.0f, 18.0f);
    SetSky(all, "sky.sunHeight", 50.0f, 60.0f);
    SetSky(all, "sky.whatGlows", 0.5f, 0.0f);
    SetSky(all, "weatherEvery", 6.0f, 12.0f);
    SetSky(all, "weatherChance.stormy", 0.5f, 1.0f);
    all.values["sky.dayGlow"] = {{0.0f}, true};
    all.values["sky.tint"] = {{1.0f, 0.8f, 0.6f}, false};
    const GameField game = [](uint16_t, float& v) { return v = 2.0f, true; };
    bool guarded = true;
    for (const char* style : {kGameStyle, "builtin:etherealGlow", "builtin:directorsCut"}) {
        const auto c = Compile(style, all);
        Check(c && !c->skyEdits.empty() && !c->weatherEdits.empty() && !c->lightEdits.empty(), "every Sky row compiles to an edit");
        std::vector<FieldWrite> styleSky = c ? c->sky : std::vector<FieldWrite>{};
        styleSky.push_back({0x9B8, 1.0f}); // as a style file could name it
        std::vector<FieldEdit> edits = c ? c->skyEdits : std::vector<FieldEdit>{};
        for (const uint16_t off : {uint16_t(0x9B8), uint16_t(0x9A0), uint16_t(0x9A8), uint16_t(0x9E4)}) {
            edits.push_back({off, FieldOp::Set, 3.0f});
            edits.push_back({off, FieldOp::Mul, 3.0f});
        }
        for (const FieldWrite& w : MergeWrites(styleSky, edits, game, true)) guarded = guarded && SkyWriteAllowed(w.off);
        for (const FieldEdit& f : c ? c->skyEdits : std::vector<FieldEdit>{}) guarded = guarded && SkyWriteAllowed(f.off);
    }
    Check(guarded, "the sky write list never holds 0x9B8, 0x9A0, 0x9A8 or 0x9E4");

    // Cloud cover: every step of the slider changes every weather a style writes, from none at 0 % to everywhere at 200 %
    {
        bool live = true, ends = true, half = true;
        for (const char* style : {"builtin:etherealGlow", "builtin:directorsCut"})
            for (int w = 0; w < 5; w++)
                for (int L = 0; L < 2; L++) {
                    const uint16_t off = WeatherOff(w, 0x160 + 4 * L);
                    const auto at = [&](float v) {
                        Edits e;
                        SetSky(e, "sky.cloudCover", v, 1.0f);
                        const auto c = Compile(style, e);
                        for (const FieldWrite& f : MergeWrites(c->weather, c->weatherEdits, {}, false))
                            if (f.off == off) return f.v;
                        return -1.0f;
                    };
                    const float x = at(1.0f);
                    if (x < 0.0f) continue; // (the game's)
                    for (int i = 0; i < 40; i++) {
                        const float a = at(static_cast<float>(i) * 0.05f), b = at(static_cast<float>(i + 1) * 0.05f);
                        live = live && (b < a || (i < 20 ? x == 1.0f : x == 0.0f));
                    }
                    ends = ends && at(0.0f) == 1.0f && at(2.0f) == 0.0f;
                    half = half && std::fabs(at(0.5f) - (1.0f - 0.5f * (1.0f - x))) < 1e-6f;
                }
        Check(live && ends && half, "Cloud cover: no dead stretch, none at 0 %, everywhere at 200 %");
    }

    // Water card: sea and pond edits on Game (nothing else); ponds have no big waves
    {
        Edits w;
        SetSky(w, "sky.waves", 0.5f, 1.0f);
        const auto c = Compile(kGameStyle, w);
        Check(c && c->sea.empty() && c->pond.empty() && c->seaEdits.size() == 2 && c->pondEdits.empty() && c->skyEdits.empty() && c->weatherEdits.empty(),
              "Waves on Game: the two big-wave heights only");
        SetSky(w, "sky.reflectionBlur", 1.5f, 1.0f);
        SetSky(w, "sky.ripples", 2.0f, 1.0f);
        const auto d = Compile("builtin:directorsCut", w);
        Check(d && d->seaEdits.size() == 8 && d->pondEdits.size() == 6 && d->pond.empty() && d->sea.size() == 29, "every Water row: sea and pond edits");
        const auto seaW = MergeWrites(d ? d->sea : std::vector<FieldWrite>{}, d ? d->seaEdits : std::vector<FieldEdit>{}, {}, false);
        float h = -1.0f, n = -1.0f;
        for (const FieldWrite& f : seaW) {
            if (f.off == 0x284) h = f.v;
            if (f.off == 0x1A0) n = f.v;
        }
        Check(seaW.size() == 29 && h == 0.1f * 0.5f && n == 0.35f * 1.5f, "Water rows multiply the style's sea values");
        const auto pondW = MergeWrites({}, d ? d->pondEdits : std::vector<FieldEdit>{}, [](uint16_t, float& v) { return v = 0.5f, true; }, false);
        Check(pondW.size() == 6, "Water rows on the game's pond values where the style has none");
        Check(EditsFromToml(EditsToToml(w)) == w, "Water rows round-trip through TOML");
    }

    // Night warmth and Light tint reach Night color (NightColour::g_tint) as the bake put them into the lights
    {
        Edits e;
        SetDay(e, kWarmth, kNight, 0, -0.75f);
        e.values["sky.tint"] = {{1.0f, 0.8f, 0.6f}, false};
        const auto c = Compile("builtin:etherealGlow", e), plain = Compile("builtin:etherealGlow", {});
        float got[4], was[4];
        Eval(c->slots[1 + 16], 1.0f, got), Eval(plain->slots[1 + 16], 1.0f, was);
        NightColour::Regrade(was, c->nightTint);
        const float y = Y(got) / Y(was);
        bool same = true;
        for (int i = 0; i < 3; i++) same = same && std::fabs(was[i] * y - got[i]) < 1e-5f;
        Check(same && plain->nightTint[0] == 1.0f && plain->nightTint[2] == 1.0f, "the night's own tint is what the lights hold");
    }

    // neutral rows: Game compiles to nothing, a built-in to its own table
    Edits neutral;
    SetSky(neutral, "sky.stars", 1.0f, 1.0f);
    SetSky(neutral, "sky.sunrise", 6.0f, 6.0f);
    Check(neutral.Empty() && Compile(kGameStyle, neutral) == nullptr, "Sky rows at the style's value keep nothing; Game writes nothing");

    // merge: on the style's value where it writes the field, else the game's; the chance over the largest weight
    {
        const std::vector<FieldWrite> style = {{0x994, 3800.0f}};
        const std::vector<FieldEdit> e = {{0x994, FieldOp::Mul, 0.5f}, {0x99C, FieldOp::Mul, 0.5f}, {WeatherOff(1, kChanceField), FieldOp::Chance, 0.5f},
                                          {0x7C0, FieldOp::Divide, 0.0f}, {WeatherOff(0, 0x160), FieldOp::Soften, 2.0f}};
        const GameField g = [](uint16_t off, float& v) {
            v = off == WeatherOff(0, kChanceField) ? 100.0f : off == WeatherOff(2, kChanceField) ? 200.0f : off == WeatherOff(0, 0x160) ? 0.75f : 10.0f;
            return true;
        };
        const auto w = MergeWrites(style, e, g, true);
        const auto at = [&](uint16_t off) {
            for (const FieldWrite& f : w)
                if (f.off == off) return f.v;
            return -1.0f;
        };
        Check(at(0x994) == 1900.0f && at(0x99C) == 5.0f && at(WeatherOff(1, kChanceField)) == 100.0f && at(0x7C0) == 200.0f && at(WeatherOff(0, 0x160)) == 0.5f,
              "merged writes: style base, game base, chance, divide, soften");
    }

    // Dusk speed: monotone, 18 and 21 fixed, identity at 100 %
    bool mono = true, ident = true;
    for (float sp : {0.5f, 0.75f, 1.0f, 1.5f, 2.0f}) {
        float prev = -1.0f;
        for (int i = 0; i <= 2400; i++) {
            const float c = static_cast<float>(i) * 0.01f, d = DuskWarp(c, sp);
            mono = mono && d > prev;
            prev = d;
            if (sp == 1.0f || c <= 18.0f || c >= 21.0f) ident = ident && d == c;
        }
    }
    Check(mono && ident, "dusk re-timing is strictly increasing, identity at 100 % and outside 18..21");
    {
        const CurveRef& c = kLooks[2].slots[17]; // Director's Cut Clear SunMoonLight, wrapped (-3 h key)
        const float one[4] = {1, 1, 1, 1}, zero[4] = {};
        bool ok = true;
        for (float sp : {0.5f, 2.0f}) {
            BakeMods m;
            m.dusk = sp;
            std::vector<Key> out;
            ok = ok && BakeCurve(c.begin, c.end, one, zero, false, out, m) && out.size() >= 2;
            for (size_t i = 1; ok && i < out.size(); i++) ok = out[i - 1].t < out[i].t;
        }
        BakeMods m;
        std::vector<Key> out;
        Check(ok && BakeCurve(c.begin, c.end, one, zero, false, out, m) && std::memcmp(out.data(), c.begin, out.size() * sizeof(Key)) == 0,
              "dusk-timed keys stay strictly increasing; 100 % is the base bit for bit");
        Edits d;
        SetSky(d, "sky.duskSpeed", 2.0f, 1.0f);
        const auto dc = Compile("builtin:directorsCut", d);
        Check(dc && dc->slots[17].begin != kLooks[2].slots[17].begin, "Dusk speed re-times the style's curves");
    }
    // Brightness and the colour rows: none stored at the style's value; on the style's keys they scale red, green and blue
    {
        Edits e;
        const float white[3] = {1.0f, 1.0f, 1.0f};
        SetCurveTint(e, "skyColor", white);
        SetSky(e, "sky.brightness", 1.0f, 1.0f);
        const auto none = Compile("builtin:directorsCut", e);
        Check(e.values.empty() && none && none->slots[1 + 13].begin == kLooks[2].slots[1 + 13].begin, "white colour rows and 100 % Brightness store and write nothing");
        SetSky(e, "sky.brightness", 1.5f, 1.0f);
        const auto b = Compile("builtin:directorsCut", e);
        const CurveRef& base = kLooks[2].slots[1 + 13]; // Clear SkyLight
        bool ok = b && b->slots[1 + 13].end - b->slots[1 + 13].begin == base.end - base.begin && b->slots[1 + 21].begin == kLooks[2].slots[1 + 21].begin;
        for (ptrdiff_t i = 0; ok && i < base.end - base.begin; i++)
            ok = b->slots[1 + 13].begin[i].rgba[0] == base.begin[i].rgba[0] * 1.5f && b->slots[1 + 13].begin[i].rgba[3] == base.begin[i].rgba[3];
        Check(ok, "Brightness scales the sky's colours, alpha and the fog kept");
        Edits t;
        const float blue[3] = {0.5f, 1.0f, 2.0f};
        SetCurveTint(t, "waterColor", blue);
        SetCurveTint(t, "sunsetSky", blue);
        const auto c = Compile("builtin:directorsCut", t);
        const CurveRef& water = kLooks[2].slots[1 + 19];
        ok = c && c->slots[1 + 19].end - c->slots[1 + 19].begin == water.end - water.begin && c->slots[1 + 16].begin == kLooks[2].slots[1 + 16].begin;
        for (ptrdiff_t i = 0; ok && i < water.end - water.begin; i++)
            ok = std::fabs(c->slots[1 + 19].begin[i].rgba[2] - water.begin[i].rgba[2] * 2.0f) <= 1e-5f * std::fabs(water.begin[i].rgba[2]) + 1e-6f &&
                 std::fabs(c->slots[1 + 19].begin[i].rgba[0] - water.begin[i].rgba[0] * 0.5f) <= 1e-5f * std::fabs(water.begin[i].rgba[0]) + 1e-6f;
        Check(ok, "Water color tints the water curve at every hour");
        float noon[4], noonBase[4];
        const CurveRef& h = c ? c->slots[1 + 15] : CurveRef{};
        EvalKeys(h.begin, h.end, 12.0f, noon);
        EvalKeys(kLooks[2].slots[1 + 15].begin, kLooks[2].slots[1 + 15].end, 12.0f, noonBase);
        float dusk[4], duskBase[4];
        EvalKeys(h.begin, h.end, 18.0f, dusk);
        EvalKeys(kLooks[2].slots[1 + 15].begin, kLooks[2].slots[1 + 15].end, 18.0f, duskBase);
        Check(c && h.begin && std::fabs(noon[2] - noonBase[2]) <= 1e-5f && std::fabs(dusk[2] - duskBase[2] * 2.0f) <= 1e-4f,
              "Sunset sky tints the horizon at dusk only");
        float back[3];
        Check(CurveTintOf(t, "waterColor", back) && back[2] == 2.0f && !CurveTintOf(t, "skyColor", back), "a colour row reads back");
    }
    // Colour row targets: any colour, a shift from the style's colour scaled by each hour's luma
    {
        const CurveTint& wt = kCurveTints[6]; // waterColor
        const CurveRef& water = kLooks[2].slots[1 + 19];
        const std::vector<Key> wk(water.begin, water.end);
        float st[3], m = 0.0f;
        Check(CurveTintShown(wt, wk, st, &m) && m >= 1.0f && CurveTintHour(wt) == 12.0f, "a colour row's style colour reads off its curve");
        Edits e;
        SetCurveTarget(e, "waterColor", st);
        const auto same = Compile("builtin:directorsCut", e);
        Check(same && same->slots[1 + 19].begin == water.begin, "a target equal to the style's colour writes nothing");
        const float p[3] = {0.12f, 0.15f, 0.05f}; // (this style's water is dark: luma 0.09 at noon, so 0.36 at most)
        float d[3];
        const float r = CurveTargetShift(st, p, d);
        const float yp = NightColour::Luma(p), ys = NightColour::Luma(st);
        Edits t;
        const float kHalf[3] = {0.5f, 1.0f, 2.0f};
        SetCurveTint(t, "waterColor", kHalf);
        SetCurveTarget(t, "waterColor", p);
        float back[3];
        Check(!CurveTintOf(t, "waterColor", back) && CurveTargetOf(t, "waterColor", back) && back[1] == 0.15f, "a target drops the row's factors");
        const auto c = Compile("builtin:directorsCut", t);
        float mid[4];
        if (c) EvalKeys(c->slots[1 + 19].begin, c->slots[1 + 19].end, CurveTintHour(wt), mid);
        bool ok = c && yp <= kMaxTint * ys;
        for (int i = 0; ok && i < 3; i++) ok = std::fabs(mid[i] - p[i] * m) <= 1e-4f;
        Check(ok, "a target is the curve's colour at the row's hour, at the curve's scale");
        ok = c && c->slots[1 + 19].end - c->slots[1 + 19].begin >= water.end - water.begin;
        for (float h = 0.0f; ok && h < 24.0f; h += 0.5f) {
            float a[4], b[4];
            EvalKeys(c->slots[1 + 19].begin, c->slots[1 + 19].end, h, a);
            EvalKeys(water.begin, water.end, h, b);
            const float y = r * NightColour::Luma(b);
            for (int i = 0; ok && i < 4; i++) ok = std::fabs(a[i] - (i < 3 ? std::max(r * b[i] + d[i] * y, 0.0f) : b[3])) <= 1e-4f;
        }
        Check(ok, "every other hour keeps its own variation, alpha kept");
        Check(EditsFromToml(EditsToToml(t)) == t, "a colour row's target survives TOML");
        // a channel the style's colour lacks: blue water reaches red; no channel goes below 0
        const Key blue[2] = {{{0.0f, 0.0f, 1.0f, 1.0f}, 0.0f, {}}, {{0.5f, 0.5f, 0.2f, 1.0f}, 24.0f, {}}};
        const float sb[3] = {0.0f, 0.0f, 1.0f}, red[3] = {1.0f, 0.0f, 0.0f}, one[kPartCount] = {1.0f, 1.0f, 1.0f, 1.0f}, zero[kPartCount] = {};
        BakeMods bm;
        float up = 1.0f;
        for (int q = 0; q < kPartCount; q++) {
            up = CurveTargetShift(sb, red, bm.shift[q]);
            for (float& x : bm.part[q]) x = up;
        }
        std::vector<Key> out;
        Check(BakeCurve(blue, blue + 2, one, zero, false, out, bm) && out.size() == 2 && std::fabs(out[0].rgba[0] - 1.0f) <= 1e-5f &&
                  std::fabs(out[0].rgba[1]) <= 1e-6f && std::fabs(out[0].rgba[2]) <= 1e-5f,
              "a target on blue reaches red");
        Check(out.size() == 2 && out[1].rgba[2] == 0.0f && out[1].rgba[0] > 0.5f * up && std::fabs(out[1].rgba[1] - 0.5f * up) <= 1e-5f, "a target never drives a channel below 0");
        // the factors' ceiling: x4 of the style's luma at most; a black style colour does nothing
        const float white[3] = {1.0f, 1.0f, 1.0f}, black[3] = {};
        const float most = CurveTargetShift(sb, white, d);
        float q[3];
        for (int i = 0; i < 3; i++) q[i] = most * (sb[i] + d[i] * NightColour::Luma(sb));
        Check(std::fabs(NightColour::Luma(q) - kMaxTint * NightColour::Luma(sb)) <= 1e-5f, "a target's luma stops at 4x the style's");
        Check(CurveTargetShift(black, red, d) == 1.0f && d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f, "a black style colour is not divided by");
        // the row's Brightness alone (the same hue, darker): every hour as much darker in its own hue, black at 0
        for (const char* style : {"builtin:etherealGlow", "builtin:directorsCut"})
            for (int row = 2; row < 8; row++) {
                const CurveRef& base = kLooks[style[8] == 'e' ? 1 : 2].slots[1 + kCurveTints[row].shown];
                float own[3];
                CurveTintShown(kCurveTints[row], std::vector<Key>(base.begin, base.end), own);
                for (const float f : {0.5f, 0.1f, 0.0f}) {
                    const float darker[3] = {own[0] * f, own[1] * f, own[2] * f};
                    Edits dark;
                    SetCurveTarget(dark, kCurveTints[row].key, darker);
                    const auto dc = Compile(style, dark);
                    bool hue = dc != nullptr;
                    for (float h = 0.0f; hue && h < 23.8f; h += 0.1f) {
                        float a[4], b[4], w[kPartCount];
                        Eval(dc->slots[1 + kCurveTints[row].shown], h, a), Eval(base, h, b);
                        PartWeights(h, w);
                        if (row == 2 && w[kDusk] < 1.0f) continue; // (Sunset sky: dusk only)
                        for (int i = 0; i < 3; i++) hue = hue && std::fabs(a[i] - b[i] * f) <= 1e-4f;
                    }
                    Check(hue, "a darker pick of the same hue darkens every hour in its own hue");
                }
            }
        // a row of some hours only (Sunset sky at dusk, Sunlight color by day): on the way in and out no channel is above both
        // the style's colour and the picked one's
        for (const char* style : {"builtin:etherealGlow", "builtin:directorsCut"})
            for (int row = 0; row < 3; row++) {
                const CurveTint& tint = kCurveTints[row];
                const CurveRef& base = kLooks[style[8] == 'e' ? 1 : 2].slots[1 + tint.shown];
                const float violet[3] = {0.35f, 0.15f, 0.9f}, pure[3] = {0.0f, 0.0f, 1.0f};
                float own[3], most = 0.0f;
                CurveTintShown(tint, std::vector<Key>(base.begin, base.end), own);
                for (const float* hue : {violet, pure})
                    for (const float f : {1.0f, 0.25f, 0.1f}) {
                        float pick[3], dp[3];
                        for (int i = 0; i < 3; i++) pick[i] = hue[i] * f * NightColour::Luma(own) / NightColour::Luma(hue);
                        const float gain = CurveTargetShift(own, pick, dp);
                        Edits part;
                        SetCurveTarget(part, tint.key, pick);
                        const auto pc = Compile(style, part);
                        for (float h = 0.0f; pc && h < 23.8f; h += 0.05f) {
                            float a[4], b[4];
                            Eval(pc->slots[1 + tint.shown], h, a), Eval(base, h, b);
                            for (int i = 0; i < 3; i++) most = std::max(most, a[i] - std::max(b[i], gain * (b[i] + dp[i] * NightColour::Luma(b))));
                        }
                    }
                Check(most < 0.05f, "a dark pick at some hours never flares in between");
            }
        Edits g;
        SetCurveTarget(g, "waterColor", p);
        const auto wait = Compile(kGameStyle, g);
        Check(wait && wait->needGame && wait->gameKeys, "Game with only a target and no world: waits for the world's keys");
        SetCurveTarget(t, "waterColor", nullptr);
        Check(t.values.empty(), "no target, no factors: nothing stored");
    }
}

// The lamp table the light build redirect reads (features/sky_light_lamps.cpp)
void CheckLamps() {
    Check(Fnv1a64("", 0) == 0xCBF29CE484222325ull && Fnv1a64("a", 1) == 0xAF63DC4C8601EC8Cull && Fnv1a64("foobar", 6) == 0x85944171F73967E8ull, "FNV-1a 64 test vectors");
    Check(Fnv1a64("bar", 3, Fnv1a64("foo", 3)) == Fnv1a64("foobar", 6), "FNV-1a 64 in two parts (records, then occluders)");
    Check(!kLooks[0].lamps && !kLooks[1].lamps && kLooks[2].lamps == &DirectorsCutLamps::kLamps, "only Director's Cut carries lamps");
    const LampSet& s = DirectorsCutLamps::kLamps;
    Check(s.count == 156 && s.blobSize == 22720 && sizeof(DirectorsCutLamps::kBlob) == s.blobSize, "Director's Cut: 156 rows, 22,720 bytes");
    int lites = 0, live = 0, occ = 0;
    bool sorted = true, bounds = true, types = true, finite = true, shared = true;
    for (int i = 0; i < s.count; i++) {
        const LookLite& r = s.lites[i];
        if (i > 0) {
            const LookLite& p = s.lites[i - 1];
            sorted = sorted && (p.inst < r.inst || (p.inst == r.inst && (p.group < r.group || (p.group == r.group && p.base < r.base))));
            if (p.inst == r.inst && p.group == r.group) shared = shared && p.recOff == r.recOff;
            else lites++;
        } else lites++;
        live += r.live, occ += r.occCount != 0;
        bounds = bounds && r.recCount >= 1 && r.occDw * 4 == r.occCount * 56 && r.recOff + r.recCount * 128u + r.occDw * 4u <= s.blobSize;
        for (int k = 0; bounds && k < r.recCount; k++) {
            const unsigned char* rec = s.blob + r.recOff + k * 128;
            uint32_t t;
            std::memcpy(&t, rec, 4);
            types = types && t >= 3 && t <= 11;
            for (int f = 1; f < 32; f++) {
                float v;
                std::memcpy(&v, rec + f * 4, 4);
                finite = finite && std::isfinite(v) && std::fabs(v) < 1e6f;
            }
        }
    }
    Check(sorted, "lamp rows sorted by (inst, group, base), no duplicate");
    Check(lites == 150 && shared, "150 lamps; the rows of one lamp share its records");
    Check(bounds && types && finite, "every row inside the blob, 1..255 lights of types 3..11 with finite values, 14 dwords an occluder");
    Check(live == 89 && occ == 6, "89 rows of the same shape as their game copy, 6 with occluders");
    const LookLite& first = s.lites[0];
    const auto hit = FindLites(s, first.inst, first.group);
    Check(hit.first == s.lites && hit.second > hit.first, "FindLites finds a lamp");
    const auto miss = FindLites(s, first.inst, first.group + 1);
    Check(miss.first == miss.second, "FindLites: another group is not that lamp");
    const auto c = Compile("builtin:directorsCut", {});
    Check(c && c->lamps.get() == &s, "Director's Cut compiles with its lamps");
    Edits off;
    off.values["lamps.useStyle"] = {{0.0f}, true};
    const auto o = Compile("builtin:directorsCut", off);
    Check(o && !o->lamps, "Use the style's lamps off: the game's lamps");
    const auto e = Compile("builtin:etherealGlow", {});
    Check(e && !e->lamps && !Compile(kGameStyle, {}), "Ethereal Glow and Game: the game's lamps");
    // a live switch places again what either set changes, and nothing for the game's lamps on both sides
    const uint32_t key[4] = {static_cast<uint32_t>(first.inst), static_cast<uint32_t>(first.inst >> 32), 0x03B4C61Du, first.group};
    const uint32_t other[4] = {key[0], key[1], key[2], key[3] + 1};
    Check(Changes(&s, key) && !Changes(nullptr, key) && !Changes(&s, other), "Changes: a lamp of the table, not the game's or another group");
    // Lamp light rows: style edits, clamped; Game with only them still compiles (they are applied), and nothing without
    Edits rows;
    rows.values["lamps.warmth"] = {{-3.0f}, false};
    rows.values["lamps.brightness"] = {{0.5f}, false};
    rows.values["lamps.glow"] = {{9.0f}, false};
    const auto g = Compile(kGameStyle, rows);
    Check(g && !g->lamps && g->lampWarmth == -1.0f && g->lampBrightness == 0.5f && g->lampGlow == 2.0f, "Lamp light rows on Game: clamped, no lamp table");
    const auto d = Compile("builtin:directorsCut", {});
    Check(d && d->lampWarmth == 0.0f && d->lampBrightness == 1.0f && d->lampGlow == 1.0f, "Lamp light rows neutral by default");
    // the colour thunks' warmth (object_light_bridge.cpp WantedColour): the factors, then the luma put back = WarmthShift
    bool same = true;
    static const float kColours[2][3] = {{1.0f, 0.75f, 0.79f}, {0.2f, 0.9f, 0.4f}}; // the stock pink, a script colour
    for (float a : {-1.0f, -0.4f, 0.0f, 0.25f, 1.0f})
        for (const float* c0 : kColours) {
            float ref[3] = {c0[0], c0[1], c0[2]}, m[3], d3[3], out[3] = {c0[0], c0[1], c0[2]};
            WarmthShift(ref, a);
            WarmthFactors(a, m);
            for (int i = 0; i < 3; i++) d3[i] = c0[i] * m[i];
            const float y = 0.2126f * c0[0] + 0.7152f * c0[1] + 0.0722f * c0[2], y2 = 0.2126f * d3[0] + 0.7152f * d3[1] + 0.0722f * d3[2];
            if (a != 0.0f)
                for (int i = 0; i < 3; i++) out[i] = d3[i] * (y / y2);
            same = same && Bits(out[0], ref[0]) && Bits(out[1], ref[1]) && Bits(out[2], ref[2]);
        }
    Check(same, "WarmthFactors with the luma put back is WarmthShift, bit for bit");
    EachLampChecks();
}

} // namespace

// Each lamp (Lamps page): its edits in a style, its compiled table, the name table, and Reach put back bit for bit
void EachLampChecks() {
    Edits e;
    LampEdit le;
    le.brightness = 1.5f;
    SetLampEdit(e, 0xF7CF7BB9780CDBECull, 0, &le);
    Check(e.lamps.size() == 1 && e.lamps[0].inst == "0xF7CF7BB9780CDBEC" && e.lamps[0].group == "0x00000000", "SetLampEdit keeps the key as hex text");
    const LampEdit* f = FindLampEdit(e, 0xF7CF7BB9780CDBECull, 0);
    Check(f && f->brightness == 1.5f && !FindLampEdit(e, 0xF7CF7BB9780CDBECull, 1), "FindLampEdit by (inst, group)");
    le.brightness = 1.0f;
    SetLampEdit(e, 0xF7CF7BB9780CDBECull, 0, &le);
    Check(e.lamps.empty(), "an edit equal to none is dropped");
    uint64_t inst;
    uint32_t group;
    Check(LampKey({"4660", "7"}, inst, group) && inst == 4660 && group == 7 && !LampKey({"0x1G"}, inst, group) && !LampKey({"0x1", "0x100000000"}, inst, group) &&
              !LampKey({"0x10000000000000000"}, inst, group),
          "LampKey: hex or decimal, bounded");
    // compiled: sorted, clamped, the last row of a lamp wins, neutral and bad rows left out; Game with only them compiles
    Edits t;
    t.lamps.push_back({"0x20", "0x0", {2.0f, -1.0f, 0.5f}, 9.0f, 0.0f, true});
    t.lamps.push_back({"0x10", "0x0", {}, 0.5f, 1.0f, false});
    t.lamps.push_back({"0x20", "0x0", {0.2f, 0.4f, 0.6f}, 1.0f, 1.0f, true});
    t.lamps.push_back({"0x30", "0x0", {}, 1.0f, 1.0f, false});
    t.lamps.push_back({"nope", "0x0", {}, 0.5f, 1.0f, false});
    t.lamps.push_back({"0x40", "0x0", {0.0f, 0.0f, 0.0f}, 1.0f, 3.0f, true});
    const auto c = Compile(kGameStyle, t);
    Check(c && c->lampTweaks.size() == 3 && c->lampTweaks[0].inst == 0x10 && c->lampTweaks[1].inst == 0x20 && c->lampTweaks[2].inst == 0x40, "lamp edits compiled, sorted");
    Check(c && c->lampTweaks[1].hasColor && c->lampTweaks[1].color[2] == 0.6f && c->lampTweaks[1].brightness == 1.0f, "the last row of a lamp wins");
    Check(c && !c->lampTweaks[2].hasColor && c->lampTweaks[2].reach == 2.0f && c->lampTweaks[0].brightness == 0.5f, "black color dropped, reach clamped");
    Edits low;
    low.lamps.push_back({"0x20", "0x0", {}, 1.0f, 0.0f, false});
    const auto lo = Compile(kGameStyle, low);
    Check(lo && lo->lampTweaks.size() == 1 && lo->lampTweaks[0].reach == kMinLampReach, "reach never under its minimum");
    Check(!Compile(kGameStyle, {}), "Game with no lamp edits writes nothing");
    // names: sorted rows, every text index valid, a known lamp found in each language, an unknown one not
    bool sorted = true, valid = true;
    for (size_t i = 0; i < std::size(LampNames::kNames); i++) {
        const LampNames::Name& n = LampNames::kNames[i];
        if (i) {
            const LampNames::Name& p = LampNames::kNames[i - 1];
            sorted = sorted && (p.inst < n.inst || (p.inst == n.inst && p.group < n.group));
        }
        for (uint16_t x : n.text) valid = valid && x < std::size(LampNames::kText) && LampNames::kText[x][0];
    }
    Check(sorted && valid && std::size(LampNames::kNames) > 100, "lamp names sorted, every text there");
    const LampNames::Name& n0 = LampNames::kNames[0];
    Check(LampName(n0.inst, n0.group, 0) == LampNames::kText[n0.text[0]] && LampName(n0.inst, n0.group, 3) == LampNames::kText[n0.text[3]] &&
              LampName(n0.inst, n0.group, 9) == LampNames::kText[n0.text[0]] && !LampName(n0.inst, n0.group + 1, 0),
          "LampName by key and language");
    // Reach: every factor from the game's bits; factor 1 and a changed game value give the game's bits back exactly
    const uint32_t game = std::bit_cast<uint32_t>(3.7f);
    ReachMark m{game, ReachFor(game, 1.5f)};
    Check(m.written == std::bit_cast<uint32_t>(3.7f * 1.5f) && ReachOrig(m.written, &m) == game, "Reach written from the game's bits");
    const uint32_t again = ReachFor(ReachOrig(m.written, &m), 0.5f);
    Check(again == std::bit_cast<uint32_t>(3.7f * 0.5f), "a new factor starts from the game's bits, not from the written ones");
    Check(ReachFor(ReachOrig(m.written, &m), 1.0f) == game, "factor 1 puts the game's bits back, bit for bit");
    Check(ReachOrig(std::bit_cast<uint32_t>(9.0f), &m) == std::bit_cast<uint32_t>(9.0f) && ReachOrig(game, nullptr) == game, "a value the game changed is the game's");
}

// The colour picker's arithmetic (ui/color_math.h): a colour splits into hue, strength and brightest channel and comes back
// as it was; pure hues are reachable; Light tint's strength stops where its x2 cap starts (blue about 54 %, red 64 %)
void ColorFieldChecks() {
    namespace CM = ApexUi::ColorMath;
    const float samples[][3] = {{1, 0, 0}, {0, 0, 1}, {0.02f, 0.04f, 0.06f}, {3.5f, 1.2f, 0.4f}, {0.5f, 0.5f, 0.5f}, {0.9f, 0.1f, 0.7f}, {0.3f, 1, 0.2f}};
    for (const auto& c : samples) {
        float h = 0.0f, s = 0.0f, m = 0.0f, back[3];
        CM::Split(c, h, s, m);
        CM::Chroma(h, s, back);
        bool same = true;
        for (int i = 0; i < 3; i++) same = same && std::fabs(back[i] * m - c[i]) < 1e-5f;
        Check(same, "color field: split and compose give the colour back");
    }
    float red[3], blue[3];
    CM::Chroma(0.0f, 1.0f, red);
    CM::Chroma(4.0f / 6.0f, 1.0f, blue);
    Check(red[0] == 1.0f && red[1] == 0.0f && red[2] == 0.0f && blue[2] == 1.0f && blue[0] == 0.0f && blue[1] == 0.0f, "color field: pure hues");
    Check(std::fabs(CM::TintMaxStrength(4.0f / 6.0f, 2.0f) - 0.539f) < 0.002f && std::fabs(CM::TintMaxStrength(0.0f, 2.0f) - 0.635f) < 0.002f &&
              CM::TintMaxStrength(2.0f / 6.0f, 2.0f) == 1.0f, "color field: Light tint cap");
    float at[3], scaled[3];
    CM::Chroma(4.0f / 6.0f, CM::TintMaxStrength(4.0f / 6.0f, 2.0f), at);
    for (int i = 0; i < 3; i++) scaled[i] = at[i] / CM::Luma(at);
    Check(std::fabs(std::max({scaled[0], scaled[1], scaled[2]}) - 2.0f) < 1e-4f, "color field: the cap's edge is exactly x2 after the luma divide");
}

// The sea made again a patch at a time: as every patch at once would have (the game's test is SeaPatches::Touched), none twice in a row for nothing, the ones by
// the camera first
void CheckSeaPatches() {
    unsigned seed = 7;
    const auto rnd = [&] { return static_cast<float>((seed = seed * 1103515245u + 12345u) >> 16 & 0x7FFF) / 32768.0f; };
    bool all = true, few = true, near = true, order = true;
    for (int round = 0; round < 200; round++) {
        const int nx = 1 + static_cast<int>(rnd() * 10.0f), nz = 1 + static_cast<int>(rnd() * 10.0f);
        const float size = round % 4 == 0 ? 0.75f : round % 4 == 1 ? 7.3f : 256.0f, x0 = rnd() * 900.0f - 450.0f, z0 = rnd() * 900.0f - 450.0f; // (round 0: smaller than the game's whole metres)
        std::vector<SeaPatches::Patch> patches;
        for (int i = 0; i < nx * nz; i++)
            if (rnd() < 0.8f || i == 0)
                patches.push_back({static_cast<uintptr_t>(0x1000 + i * 4), x0 + size * static_cast<float>(i % nx), z0 + size * static_cast<float>(i / nx), x0 + size * static_cast<float>(i % nx + 1),
                                   z0 + size * static_cast<float>(i / nx + 1)});
        const float ex = x0 + rnd() * size * static_cast<float>(nx), ez = z0 + rnd() * size * static_cast<float>(nz);
        std::vector<SeaPatches::Patch> left = patches;
        SeaPatches::Order(left, ex, ez);
        const auto away = [&](const SeaPatches::Patch& p) { return std::hypot(std::max({p.minX - ex, ex - p.maxX, 0.0f}), std::max({p.minZ - ez, ez - p.maxZ, 0.0f})); };
        for (size_t i = 1; i < left.size(); i++) order = order && away(left[i - 1]) >= away(left[i]) - 1e-3f;
        std::set<uintptr_t> made;
        int asked = 0, r[4];
        while (SeaPatches::Next(left, r) && asked <= 1000) {
            asked++;
            int touched = 0;
            for (const SeaPatches::Patch& p : patches)
                if (SeaPatches::Touched(p, r)) made.insert(p.at), touched++;
            if (asked == 1 && size == 256.0f) near = near && touched == 1;
            few = few && touched <= (size == 256.0f ? 1 : size == 7.3f ? 4 : 16);
        }
        all = all && made.size() == patches.size() && asked <= static_cast<int>(patches.size()) && left.empty();
    }
    Check(all, "every sea patch is made again, in no more turns than there are patches");
    Check(few && near, "a patch of the game's size is made again alone");
    Check(order, "the sea by the camera first");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Check(!SeaPatches::Patch{1, nan, 0, 1, 1}.ok() && !SeaPatches::Patch{1, 0, 0, 0, 1}.ok() && !SeaPatches::Patch{1, 0, 0, 1e30f, 1}.ok() && SeaPatches::Patch{1, -5, -5, 5, 5}.ok(),
          "bounds that are no patch's are known");
}

int main() {
    CheckSeaPatches();
    // slot math of FUN_00C170A0 ((k + 0xB) << 4) + T and FUN_00C17140 ((L + 2j + 1) << 4) + T, curves at T + 0xB0 + w*0x1A0
    for (int w = 0; w < 5; w++) {
        for (int k = 0; k < 12; k++) Check((0xB0 + w * 0x1A0 + k * 0x10) >> 4 == 11 + w * 26 + k, "curve slot");
        for (int j = 0; j < 5; j++)
            for (int L = 0; L < 2; L++) Check((0x10 + w * 0x1A0 + L * 0x10 + j * 0x20) >> 4 == 1 + w * 26 + 2 * j + L, "cloud slot");
    }
    Check(11 + 4 * 26 + 11 == 126 && 126 < kSlotCount, "highest slot");
    { // Duplicate's names: "<name> copy", then " (2)", " (3)"…, past the taken ones only
        std::set<std::string> taken;
        const auto isTaken = [&](const std::string& n) { return taken.count(n) > 0; };
        Check(FreeCopyName("Dusk copy", isTaken) == "Dusk copy", "copy name: free");
        taken = {"Dusk copy"};
        Check(FreeCopyName("Dusk copy", isTaken) == "Dusk copy (2)", "copy name: (2)");
        taken = {"Dusk copy", "Dusk copy (2)", "Dusk copy (4)"};
        Check(FreeCopyName("Dusk copy", isTaken) == "Dusk copy (3)", "copy name: first free number");
        Check(FreeCopyName("Dusk copy", [](const std::string&) { return true; }) == "Dusk copy", "copy name: none free");
    }
    Check(kLooks[0].slots == nullptr && kLooks[0].weatherCount == 0 && kLooks[0].skyCount == 0 && !kLooks[0].lighting, "Game writes nothing");

    const Look& e = kLooks[1];
    CheckLook(e, 7584);
    for (int w = 0; w < 3; w++) {
        int n = 0;
        for (int s = 0; s < 26; s++) n += e.slots[1 + w * 26 + s].begin ? static_cast<int>(e.slots[1 + w * 26 + s].end - e.slots[1 + w * 26 + s].begin) : 0;
        Check(n == 2528, "Ethereal Glow keys per weather");
    }
    for (int w = 3; w < 5; w++)
        for (int s = 0; s < 26; s++) Check(!e.slots[1 + w * 26 + s].begin, "Ethereal Glow Stormy and Custom pass through");
    Check(TexKey(Curve(e, 0, 6), 60, 86, 90, 95, 255), "Ethereal Glow Clear SunMoonLight at 12 h");
    Check(TexKey(Curve(e, 0, 6), 30, 106, 47, 43, 255), "Ethereal Glow Clear SunMoonLight at 6 h");
    Check(TexKey(Curve(e, 0, 3), 90, 71, 28, 23, 255), "Ethereal Glow Clear SkyLight at 18 h");
    Check(TexKey(Curve(e, 1, 3), 90, 56, 31, 30, 255), "Ethereal Glow PartlyCloudy SkyLight at 18 h");
    Check(TexKey(Curve(e, 2, 10), 60, 28, 29, 32, 255), "Ethereal Glow Overcast glint at 12 h");
    {
        const CurveRef& fog = Curve(e, 0, 11);
        const float times[8] = {-4, 1, 6, 8, 16, 18, 20, 25}, v[4] = {200, 2000, 1, 0.5f};
        bool ok = fog.end - fog.begin == 8;
        for (int i = 0; ok && i < 8; i++) ok = fog.begin[i].t == times[i] && Bits4(fog.begin[i].rgba, v);
        Check(ok, "Ethereal Glow Clear fog keys");
        const CurveRef& c = Curve(e, 0, 6);
        const float t = TexTime(60) + 0.1f;
        float out[4], want[4];
        Eval(c, t, out);
        const Key& a = c.begin[60];
        const Key& b = c.begin[61];
        const float f = (t - a.t) / (b.t - a.t);
        for (int i = 0; i < 4; i++) want[i] = f * (b.rgba[i] - a.rgba[i]) + a.rgba[i];
        Check(Bits4(out, want), "Ethereal Glow lerp between two keys");
        Eval(c, 23.9f, out);
        Check(Bits4(out, c.begin[119].rgba), "Ethereal Glow past 23.8 h: the last texel");
    }
    Check(Is(e.sky, e.skyCount, 0x994, 3800.0f) && Is(e.sky, e.skyCount, 0x9C0, 19.0f) && Is(e.sky, e.skyCount, 0x9B4, 0.5f), "Ethereal Glow SkyCommon");
    Check(e.lighting && Bits(e.lighting[0][5].v, 1.6f), "Ethereal Glow SunlightScale");
    Check(Is(e.weather, e.weatherCount, 0x1A0, 0.98039222f), "Ethereal Glow Clear StarIntensity");

    const Look& m = kLooks[2];
    CheckLook(m, 999);
    {
        Check(kLookCount == 3 && m.meta && std::strcmp(m.meta->name, "Director's Cut") == 0, "Director's Cut is the third Look");
        Check(StyleId("directorsCut") == "builtin:directorsCut", "look = \"directorsCut\" loads as Director's Cut");
        Check(StyleId("etherealGlow") == "builtin:etherealGlow" && StyleId("game") == kGameStyle && StyleId("nope").empty(), "other Look names");
        Check(StyleId("builtin:directorsCut") == "builtin:directorsCut" && StyleId("file:Rivervue.apexsky") == "file:Rivervue.apexsky", "style ids as they are");
        Check(StyleId("builtin:whatever").empty() && StyleId("builtin:").empty(), "an unknown built-in id is rejected");
        Check(StyleId("file:../x.apexsky").empty() && StyleId("file:C:\\x").empty() && StyleId("file:").empty(), "a file style is a name, never a path");
        Check(FindBuiltin("builtin:directorsCut") == &kLooks[2] && !FindBuiltin("file:x.apexsky") && !FindBuiltin("directorsCut"), "FindBuiltin");
    }
    const int counts[12] = {8, 9, 8, 15, 8, 16, 17, 12, 10, 10, 10, 9};
    for (int k = 0; k < 12; k++) Check(Curve(m, 0, k).end - Curve(m, 0, k).begin == counts[k], "Director's Cut Clear key counts");
    {
        const CurveRef& c = Curve(m, 0, 0);
        const float c255 = 1.0f / 255.0f;
        const float want[4] = {static_cast<float>(255.0 * c255), static_cast<float>(212.0 * c255), static_cast<float>(180.0 * c255), 1.0f};
        bool found = false;
        for (const Key* k = c.begin; k != c.end; k++)
            if (k->t == 6.0f) found = Bits4(k->rgba, want);
        Check(found, "Director's Cut Clear SunColor at 6 h");
        Check(Curve(m, 0, 6).begin[0].t == -3.0f, "Director's Cut Clear SunMoonLight wrap key");
    }
    Check(Is(m.sky, m.skyCount, 0x994, 3100.0f) && Is(m.sky, m.skyCount, 0x998, 0.0f), "Director's Cut SkyCommon");
    Check(!Find(m.sky, m.skyCount, 0x7C0) && !Find(m.sky, m.skyCount, 0x7C4) && !Find(m.sky, m.skyCount, 0x7C8), "Director's Cut sets no under-sea fog (the world's stays)");
    Check(m.lighting && Bits(m.lighting[0][5].v, 1.35f) && Bits(m.lighting[1][4].v, 0.70f), "Director's Cut LightingCommon");

    // the section of a live switch with no parse seen: the exe's [Lighting1] GammaCurveRed default 1.84 (0x3FEB851F)
    {
        float g184;
        const uint32_t bits = 0x3FEB851Fu;
        std::memcpy(&g184, &bits, 4);
        Check(LightingSection(-1, g184) == 1, "gamma 1.84 with no parse: [Lighting1]");
        Check(LightingSection(-1, 0.4f) == 0 && LightingSection(-1, 1.0f) == 0, "other gamma with no parse: section 0");
        Check(LightingSection(0, g184) == 0 && LightingSection(1, 0.4f) == 1 && LightingSection(2, g184) == 2, "a parsed section wins");
    }

    CheckCompile();
    CheckDay();
    CheckNightBrightness();
    CheckSkyTab();
    CheckLamps();
    StyleFileChecks();
    DeleteUndoChecks();
    ImportChecks();
    ByHourChecks();
    StudioChecks();
    HistoryChecks();
    MatchChecks();
    ColorFieldChecks();
    std::printf("%d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

// ---- style files (features/sky_style.cpp ParseStyle / SerializeStyle): bit-exact round trips, built-in export, caps ----
namespace {
std::vector<unsigned char> ReadRepoFile(const char* rel) {
    std::string root = __FILE__; // <repo>\tools\sky_light_test\check.cpp
    for (int i = 0; i < 3; i++) root.resize(root.find_last_of("\\/"));
    std::vector<unsigned char> out;
    FILE* f = nullptr;
    if (fopen_s(&f, (root + "/" + rel).c_str(), "rb") == 0 && f) {
        unsigned char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.insert(out.end(), buf, buf + n);
        std::fclose(f);
    }
    return out;
}
bool SameRow(const StyleFile& a, const LookLite& x, const StyleFile& b, const LookLite& y) {
    const size_t n = x.recCount * 128u + x.occDw * 4u;
    return x.inst == y.inst && x.group == y.group && x.base == y.base && x.recCount == y.recCount && x.occCount == y.occCount && x.occDw == y.occDw &&
           x.live == y.live && x.recOff + n <= a.lampBlob.size() && y.recOff + n <= b.lampBlob.size() &&
           std::memcmp(a.lampBlob.data() + x.recOff, b.lampBlob.data() + y.recOff, n) == 0;
}
bool SameStyle(const StyleFile& a, const StyleFile& b) {
    bool ok = a.name == b.name && a.origin == b.origin && a.copiedFrom == b.copiedFrom && a.curves == b.curves && a.sky.size() == b.sky.size() &&
              a.weather.size() == b.weather.size() && a.sea.size() == b.sea.size() && a.pond.size() == b.pond.size() && a.hasLighting == b.hasLighting &&
              std::memcmp(a.lighting, b.lighting, sizeof a.lighting) == 0 && a.pictures == b.pictures && a.pictureData == b.pictureData &&
              a.lites.size() == b.lites.size() && a.edits == b.edits && a.leftOut == b.leftOut && a.sourceFile == b.sourceFile;
    for (size_t i = 0; ok && i < a.sky.size(); i++) ok = std::strcmp(a.sky[i].key, b.sky[i].key) == 0 && Bits(a.sky[i].v, b.sky[i].v) && a.sky[i].set == b.sky[i].set;
    for (size_t i = 0; ok && i < a.weather.size(); i++) ok = a.weather[i].off == b.weather[i].off && Bits(a.weather[i].v, b.weather[i].v);
    for (size_t i = 0; ok && i < a.sea.size(); i++) ok = a.sea[i].off == b.sea[i].off && Bits(a.sea[i].v, b.sea[i].v);
    for (size_t i = 0; ok && i < a.pond.size(); i++) ok = a.pond[i].off == b.pond[i].off && Bits(a.pond[i].v, b.pond[i].v);
    for (size_t i = 0; ok && i < a.lites.size(); i++) ok = SameRow(a, a.lites[i], b, b.lites[i]);
    return ok;
}
std::vector<FieldWrite> Sorted(std::vector<FieldWrite> v) {
    std::stable_sort(v.begin(), v.end(), [](const FieldWrite& x, const FieldWrite& y) { return x.off < y.off; });
    return v;
}
bool SameCompiled(const CompiledStyle& ca, const CompiledStyle& cb) {
    CompiledStyle a, b; // (write order does not matter to the engine: compared by offset)
    for (auto [d, s] : {std::pair{&a, &ca}, std::pair{&b, &cb}}) {
        std::copy(s->slots, s->slots + kSlotCount, d->slots);
        d->weather = Sorted(s->weather), d->sky = Sorted(s->sky), d->sea = Sorted(s->sea), d->pond = Sorted(s->pond);
        d->hasLighting = s->hasLighting, d->pictures = s->pictures, d->lamps = s->lamps;
        std::copy(&s->lighting[0][0], &s->lighting[0][0] + 2 * kLightingFields, &d->lighting[0][0]);
    }
    bool ok = a.weather.size() == b.weather.size() && a.sky.size() == b.sky.size() && a.sea.size() == b.sea.size() && a.pond.size() == b.pond.size() &&
              a.hasLighting == b.hasLighting && !a.pictures == !b.pictures && !a.lamps == !b.lamps;
    for (int sec = 0; ok && sec < 2; sec++)
        for (int i = 0; ok && i < kLightingFields; i++) ok = a.lighting[sec][i].off == b.lighting[sec][i].off && Bits(a.lighting[sec][i].v, b.lighting[sec][i].v);
    for (int s = 0; ok && s < kSlotCount; s++) {
        const CurveRef& x = a.slots[s];
        const CurveRef& y = b.slots[s];
        ok = x.end - x.begin == y.end - y.begin && (!x.begin || std::memcmp(x.begin, y.begin, (x.end - x.begin) * sizeof(Key)) == 0);
    }
    for (size_t i = 0; ok && i < a.weather.size(); i++) ok = a.weather[i].off == b.weather[i].off && Bits(a.weather[i].v, b.weather[i].v);
    for (size_t i = 0; ok && i < a.sky.size(); i++) ok = a.sky[i].off == b.sky[i].off && Bits(a.sky[i].v, b.sky[i].v);
    for (size_t i = 0; ok && i < a.sea.size(); i++) ok = a.sea[i].off == b.sea[i].off && Bits(a.sea[i].v, b.sea[i].v);
    for (size_t i = 0; ok && i < a.pond.size(); i++) ok = a.pond[i].off == b.pond[i].off && Bits(a.pond[i].v, b.pond[i].v);
    if (ok && a.pictures) ok = a.pictures->has == b.pictures->has && a.pictures->on == b.pictures->on;
    if (ok && a.lamps) {
        ok = a.lamps->count == b.lamps->count;
        for (int i = 0; ok && i < a.lamps->count; i++) {
            const LookLite& x = a.lamps->lites[i];
            const LookLite& y = b.lamps->lites[i];
            const size_t n = x.recCount * 128u + x.occDw * 4u;
            ok = x.inst == y.inst && x.group == y.group && x.base == y.base && x.recCount == y.recCount && x.occCount == y.occCount && x.occDw == y.occDw &&
                 x.live == y.live && std::memcmp(a.lamps->blob + x.recOff, b.lamps->blob + y.recOff, n) == 0;
        }
    }
    return ok;
}
std::string OneRecordLamp(uint64_t inst, uint32_t type) {
    unsigned char rec[128] = {};
    std::memcpy(rec, &type, 4);
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string b64;
    for (size_t i = 0; i < 128; i += 3) {
        const uint32_t v = rec[i] << 16 | (i + 1 < 128 ? rec[i + 1] << 8 : 0) | (i + 2 < 128 ? rec[i + 2] : 0);
        b64 += k[v >> 18 & 63], b64 += k[v >> 12 & 63], b64 += i + 1 < 128 ? k[v >> 6 & 63] : '=', b64 += i + 2 < 128 ? k[v & 63] : '=';
    }
    char head[160];
    std::snprintf(head, sizeof head, "\n[[lamp]]\ninst = \"0x%016llX\"\ngroup = \"0x00000000\"\nbase = \"0x0\"\noccCount = 0\noccDw = 0\nlive = true\ndata = \"",
                  static_cast<unsigned long long>(inst));
    return head + b64 + "\"\n";
}
} // namespace

void StyleFileChecks() {
    const std::vector<unsigned char> pics = ReadRepoFile("resources/SkyLight_EtherealGlow_Pictures.bin");
    Check(pics.size() == 2 * kPictureChain, "Ethereal Glow's pictures blob (sun and glow)");
    std::map<std::string, std::shared_ptr<const StyleFile>> files;
    SetStyleSource([&](const std::string& name) -> std::shared_ptr<const StyleFile> {
        const auto it = files.find(name);
        return it == files.end() ? nullptr : it->second;
    });
    for (int i = 0; i < kLookCount; i++) {
        const Look& l = kLooks[i];
        const StyleFile b = BuiltinStyle(l, l.pictures ? pics.data() : nullptr, l.pictures ? pics.size() : 0);
        const std::string text = SerializeStyle(b);
        StyleFile p;
        std::vector<std::string> dropped;
        Check(ParseStyle(text, p, &dropped) && dropped.empty(), "a built-in's style file parses with nothing left out");
        Check(!p.partial, "a file with nothing left out is not partial (Save writes over it)");
        Check(SameStyle(b, p), "built-in -> file -> parse: every value bit for bit");
        Check(SerializeStyle(p) == text, "serialise -> parse -> serialise gives the same text");
        Check(text.size() < kMaxStyleBytes, "a built-in's file is under the 4 MB cap");
        const std::string name = std::string(l.id) + ".apexsky";
        files[name] = std::make_shared<const StyleFile>(p);
        const auto fromFile = Compile("file:" + name, {});
        const auto builtin = Compile(std::string("builtin:") + l.id, {});
        Check(!fromFile == !builtin && (!builtin || SameCompiled(*fromFile, *builtin)), "built-in export -> reimport compiles as the built-in");
        if (fromFile && builtin) {
            Check(!fromFile->pictures || (fromFile->pictures->data && *fromFile->pictures->data == pics), "a file's pictures are the built-in's bytes");
            const auto again = Recompile(*fromFile, {});
            Check(again && SameCompiled(*again, *fromFile) && again->lamps == fromFile->lamps, "Recompile keeps a file's data and its lamp set");
        }
    }
    // the sliders travel in [edits] and come back equal
    {
        StyleFile s;
        s.name = "Mine \"quoted\" \\ name";
        s.origin = "package";
        s.sourceFile = "Rivervue.package";
        s.leftOut = {"lamps", "water"};
        SetDay(s.edits, kWarmth, kDusk, 0, 0.25f);
        SetDay(s.edits, kSunlight, kDay, 2, 1.3f);
        SetSky(s.edits, "sky.stars", 0.1f + 0.2f, 1.0f);
        s.edits.values["sky.tint"] = {{1.0f, 0.5f, -0.0f}, false};
        s.edits.values["fullMoon"] = {{0.0f}, true};
        s.edits.curves.push_back({1, 16, {{{0.1f, 0.2f, 0.3f, 1.0f}, 0.0f, {}}, {{1e-7f, 3.4e5f, 0.5f, 1.0f}, 24.0f, {}}}});
        LampEdit le;
        le.inst = "0x0000000000ABCDEF";
        le.group = "0x00000001";
        le.brightness = 1.5f;
        le.hasColor = true;
        le.color[1] = 0.25f;
        s.edits.lamps.push_back(le);
        StyleFile p;
        const std::string text = SerializeStyle(s);
        Check(ParseStyle(text, p) && p.name == s.name && p.origin == "package" && p.sourceFile == s.sourceFile && p.leftOut == s.leftOut,
              "name, origin, source and left-out ids round trip");
        Check(p.edits == s.edits && std::signbit(p.edits.values["sky.tint"].v[2]), "[edits] round trip bit for bit (-0 stays -0)");
        StyleFile empty;
        empty.name = "Empty";
        files["Empty.apexsky"] = std::make_shared<const StyleFile>(empty);
        Check(Compile("file:Empty.apexsky", {}) == nullptr, "an empty style (Game's sky) with no edits writes nothing");
        Check(SavedEdits("file:Empty.apexsky").Empty() && SavedEdits("builtin:etherealGlow").Empty() && SavedEdits("file:None.apexsky").Empty(), "SavedEdits");
    }
    // untrusted files: bounded, and only the bad part is left out
    {
        StyleFile p;
        Check(!ParseStyle(std::string(kMaxStyleBytes + 1, ' '), p), "over 4 MB: not read");
        Check(!ParseStyle("format = \"something/2\"\n", p) && !ParseStyle("not = [toml", p) && !ParseStyle("name = \"x\"\n", p), "not a style file");
        std::string t = "format = \"apex-sky-style/1\"\nname = \"Bad\"\n";
        t += "[sky]\nSunRadius = nan\nSunsetTime = 19.0\nWhatever = 3.0\n";
        t += "[lighting.0]\nBloomRampThreshold = 1.0\n";
        t += "[pictures]\nsun = { format = \"L8\", size = 128, mips = 8, data = \"AAAA\" }\nglow = { format = \"DXT1\", size = 128, mips = 8, data = \"\" }\n";
        t += "\n[[weather]]\nindex = 0\nSunColor = [[0.0, 1.0, 1.0, 1.0, 1.0], [24.0, 1.0, 1.0, 1.0, 1.0]]\nSkyDark = [[5.0, 1, 1, 1, 1], [2.0, 1, 1, 1, 1]]\n";
        t += "HaloColor = [[0.0, inf, 1, 1, 1], [24.0, 1, 1, 1, 1]]\nStarIntensity = 0.5\nDaytimeBloom = 1e9\n";
        t += "\n[[weather]]\nindex = 7\nSunColor = [[0.0, 1, 1, 1, 1], [24.0, 1, 1, 1, 1]]\n";
        t += "\n[[weather]]\nindex = 1\nSunColor = [";
        for (int k = 0; k < 300; k++) t += "[" + std::to_string(k * 0.05) + ", 1, 1, 1, 1],";
        t.back() = ']';
        t += "\n";
        t += OneRecordLamp(1, 3) + OneRecordLamp(2, 99); // type 99: the builder skips it
        std::vector<std::string> dropped;
        Check(ParseStyle(t, p, &dropped), "a file with bad parts still reads");
        Check(p.sky.size() == 1 && std::strcmp(p.sky[0].key, "SunsetTime") == 0 && p.sky[0].set, "a NaN sky value is left out, unknown keys ignored");
        Check(!p.hasLighting, "a LightingCommon section missing values is left out (the game's)");
        Check(p.pictures == 0 && p.pictureData.empty(), "a picture of the wrong size or format is left out");
        Check(p.curves.size() == 1 && p.curves.count(1 + 0 * 26 + 10), "only the valid curve stays: decreasing times, inf and 300 keys left out");
        Check(p.weather.size() == 1 && p.weather[0].off == WeatherOff(0, 0x190), "an out-of-range value (1e9) is left out");
        Check(p.lites.size() == 1 && p.lites[0].inst == 1 && p.lamps && p.lamps->count == 1, "a lamp of a type the builder skips is left out");
        Check(dropped.size() >= 8, "what was left out is named");
        Check(p.partial, "a file with parts left out is partial (Save keeps it and stores a new file)");
        std::string many = "format = \"apex-sky-style/1\"\n";
        for (uint64_t k = 0; k < 600; k++) many += OneRecordLamp(k + 1, 3);
        Check(ParseStyle(many, p) && p.lites.size() == 512 && p.lampBlob.size() == 128, "at most 512 lamps; equal records stored once");
    }
    SetStyleSource({});
}

// ---- the delete toast's `deleting` list (features/sky_light.cpp StyleSetting, apex_config.cpp ApplyFeatureState) ----
// Undo applies the click's snapshot, comparing only the keys it has: the list is always written, and a table only takes
// ids out of it, so a preset or a shared file can never send a player's style to the Recycle Bin.
void DeleteUndoChecks() {
    const std::string a = "file:A.apexsky", b = "file:B.apexsky";
    std::vector<std::string> pending;
    toml::table snapshot; // the click's snapshot, taken before the delete
    snapshot.insert_or_assign("deleting", DeletesToToml(pending));
    pending.push_back(a); // Delete
    toml::table now;
    now.insert_or_assign("deleting", DeletesToToml(pending));
    Check(snapshot.contains("deleting") && *now["deleting"].as_array() != *snapshot["deleting"].as_array(), "the snapshot before a delete differs on `deleting`");
    KeepListedDeletes(pending, *snapshot["deleting"].as_array()); // Undo
    Check(pending.empty(), "Undo of a delete brings the style back");
    toml::array listed;
    listed.push_back(a);
    KeepListedDeletes(pending, listed); // a preset (or the undo of a later change) listing A
    Check(pending.empty(), "a table never adds a style to `deleting`");
    pending = {a, b};
    KeepListedDeletes(pending, listed);
    Check(pending == std::vector<std::string>{a}, "a table keeps only the ids it lists");
    // startup: the settings file's list is adopted (the game quit inside the toast), never the chosen style nor a built-in
    pending.clear();
    toml::array saved;
    for (const char* id : {"file:A.apexsky", "file:B.apexsky", "builtin:game", "file:A.apexsky"}) saved.push_back(id);
    AdoptListedDeletes(pending, saved, b);
    Check(pending == std::vector<std::string>{a}, "startup adopts the listed file styles once, not the chosen one or a built-in");
    // no table at startup (4.x or a fresh install): the first Load is Undo's snapshot, with the delete already pending
    pending = {a};
    AdoptListedDeletes(pending, *snapshot["deleting"].as_array(), b);
    Check(pending.empty(), "Undo in a session that started without the table still brings the style back");

    // Put back after an edit moved a curve or a lamp to the end: the same edits in another order are equal
    Edits x, y;
    for (int w = 0; w < 2; w++) x.curves.push_back({w, 16, {{{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, {}}, {{0.5f, 0.5f, 0.5f, 1.0f}, 12.0f, {}}}, false});
    x.lamps = {{"0x1", "0x2"}, {"0x3", "0x4"}};
    y = x;
    std::rotate(y.curves.begin(), y.curves.begin() + 1, y.curves.end());
    std::rotate(y.lamps.begin(), y.lamps.begin() + 1, y.lamps.end());
    Check(x == y, "edits with their curves and lamps in another order are equal");
    y.curves[0].keys[0].rgba[0] = 0.9f;
    Check(!(x == y), "a changed curve still differs");

    // Weather chances: all four at 0 would leave the game nothing to pick, so the chances are left out
    {
        const GameField game = [](uint16_t, float& v) { return v = 100.0f, true; };
        std::vector<FieldEdit> zero;
        for (int w = 0; w < 4; w++) zero.push_back({WeatherOff(w, kChanceField), FieldOp::Chance, 0.0f});
        Check(MergeWrites({}, zero, game, false).empty(), "four chances at 0 are left out (the weights stay)");
        zero[3].v = 0.5f;
        const auto some = MergeWrites({}, zero, game, false);
        Check(some.size() == 4 && some[3].v == 50.0f && some[0].v == 0.0f, "one chance above 0: every chance is written");
        zero.pop_back();
        Check(MergeWrites({}, zero, game, false).size() == 3, "three at 0 and one left to the game: written");
        Check(MergeWrites({}, zero, [](uint16_t off, float& v) { return v = off == WeatherOff(3, kChanceField) ? 0.0f : 100.0f, true; }, false).empty(),
              "three at 0 and the fourth's own weight 0: left out");
    }
}

// ---- the lighting mod import (features/sky_style_import.cpp, a port of look_convert.py): the two shipped packages give
// the generated built-ins (look_convert -> look_header, look_pictures, lamps_gen) bit for bit; bad packages are bounded ----
namespace {
bool SameKeys(const std::vector<Key>& a, const std::vector<Key>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (!Bits(a[i].t, b[i].t) || !Bits4(a[i].rgba, b[i].rgba)) return false;
    return true;
}
bool SameWrites(std::vector<FieldWrite> a, std::vector<FieldWrite> b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].off != b[i].off || !Bits(a[i].v, b[i].v)) return false;
    return true;
}
void ImportParity(const char* env, const Look& look, const char* source0, const char* source3, const std::vector<std::string>& leftOut) {
    const char* path = std::getenv(env);
    if (!path || !*path) {
        std::printf("skipped: %s not set (the %s package is not committed)\n", env, look.meta->name);
        return;
    }
    std::wstring wpath;
    for (const char* p = path; *p; p++) wpath += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    const Import::Result r = Import::FromPackage(wpath, "Mod.package");
    Check(r.error == Import::Error::None, "the package imports");
    const StyleFile& s = r.style;
    Check(s.sourceSha256 == look.meta->sourceSha256, "the import's sha256 is the built-in's package");
    Check(r.weatherSource[0] == source0 && r.weatherSource[3] == source3, "each weather read from the files the engine reads");
    const std::vector<unsigned char> pics = ReadRepoFile("resources/SkyLight_EtherealGlow_Pictures.bin");
    const StyleFile b = BuiltinStyle(look, look.picturesResource ? pics.data() : nullptr, look.picturesResource ? pics.size() : 0);
    bool curves = s.curves.size() == b.curves.size();
    for (const auto& [slot, keys] : b.curves) curves = curves && s.curves.count(slot) && SameKeys(s.curves.at(slot), keys);
    Check(curves, "every curve bit for bit as the generated header");
    std::vector<FieldWrite> weather;
    for (const FieldWrite& f : s.weather)
        if ((f.off - 0x10) % 0x1A0 != kChanceField) weather.push_back(f);
    Check(SameWrites(weather, b.weather), "the weather values bit for bit (ProbabilityWeight kept besides)");
    Check(s.weather.size() == weather.size() + b.weather.size() / 11, "one ProbabilityWeight per weather read");
    bool sky = s.sky.size() == b.sky.size();
    for (size_t i = 0; sky && i < b.sky.size(); i++) sky = std::strcmp(s.sky[i].key, b.sky[i].key) == 0 && Bits(s.sky[i].v, b.sky[i].v) && s.sky[i].set == b.sky[i].set;
    Check(sky, "SkyCommon in INI units with the keys the mod leaves to the world");
    Check(s.hasLighting == b.hasLighting && std::memcmp(s.lighting, b.lighting, sizeof s.lighting) == 0, "LightingCommon bit for bit");
    Check(SameWrites(s.sea, b.sea) && SameWrites(s.pond, b.pond), "Sea.ini and Pond.ini bit for bit");
    Check(s.pictures == b.pictures && s.pictureData == b.pictureData, "the sun pictures as look_pictures.py cut them");
    bool lamps = !look.lamps || s.lites.size() >= static_cast<size_t>(look.lamps->count) / 2;
    if (look.lamps)
        for (int i = 0; i < look.lamps->count; i++) {
            const LookLite& x = look.lamps->lites[i];
            const auto y = std::find_if(s.lites.begin(), s.lites.end(), [&](const LookLite& l) { return l.inst == x.inst && l.group == x.group; });
            const size_t n = x.recCount * 128u + x.occDw * 4u;
            lamps = lamps && y != s.lites.end() && y->base == 0 && y->recCount == x.recCount && y->occCount == x.occCount && y->occDw == x.occDw &&
                    std::memcmp(s.lampBlob.data() + y->recOff, look.lamps->blob + x.recOff, n) == 0;
        }
    else lamps = lamps && s.lites.empty();
    Check(lamps, "every lamp lamps_gen.py kept, its records and occluders byte for byte (vanilla base unknown: 0)");
    Check(s.leftOut == leftOut, "the parts left out are named");
    for (const std::string& id : s.leftOut) std::printf("  %s left out: %s\n", look.meta->name, id.c_str());
    StyleFile back;
    const std::string text = SerializeStyle(s);
    std::vector<std::string> dropped;
    const bool read = ParseStyle(text, back, &dropped);
    Check(read && SerializeStyle(back) == text, "the imported style reads back as written (Files::Store's check)");
    for (const std::string& d : dropped) std::printf("  dropped on read: %s\n", d.c_str());
    if (std::getenv("APEX_SKY_IMPORT_NOTES"))
        for (const std::string& n : r.notes) std::printf("  note: %s\n", n.c_str());
    std::printf("%s: %zu curves, %zu weather values, %zu lamps, %zu notes\n", look.meta->name, s.curves.size(), s.weather.size(), s.lites.size(), r.notes.size());
}

// A package written here: resources (type, group, instance, bytes, compression flag)
struct Res {
    uint32_t t, g;
    uint64_t i;
    std::string data;
    uint16_t comp = 0;
};
std::wstring WritePackage(const char* name, const std::vector<Res>& rs, uint32_t indexPosOverride = 0) {
    std::string f(96, '\0');
    std::memcpy(f.data(), "DBPF", 4);
    std::vector<uint32_t> offs;
    for (const Res& r : rs) offs.push_back(static_cast<uint32_t>(f.size())), f += r.data;
    std::string ix(4, '\0');
    for (size_t k = 0; k < rs.size(); k++) {
        const uint32_t row[8] = {rs[k].t, rs[k].g, static_cast<uint32_t>(rs[k].i >> 32), static_cast<uint32_t>(rs[k].i), offs[k],
                                 static_cast<uint32_t>(rs[k].data.size()) | 0x80000000u, static_cast<uint32_t>(rs[k].data.size()), rs[k].comp};
        ix.append(reinterpret_cast<const char*>(row), sizeof row);
    }
    const uint32_t count = static_cast<uint32_t>(rs.size()), size = static_cast<uint32_t>(ix.size()), pos = indexPosOverride ? indexPosOverride : static_cast<uint32_t>(f.size());
    std::memcpy(f.data() + 36, &count, 4), std::memcpy(f.data() + 44, &size, 4), std::memcpy(f.data() + 64, &pos, 4);
    f += ix;
    char dir[512] = {};
    const char* tmp = std::getenv("TEMP");
    std::snprintf(dir, sizeof dir, "%s\\%s", tmp ? tmp : ".", name);
    FILE* out = nullptr;
    if (fopen_s(&out, dir, "wb") == 0 && out) std::fwrite(f.data(), 1, f.size(), out), std::fclose(out);
    std::wstring w;
    for (const char* p = dir; *p; p++) w += static_cast<wchar_t>(static_cast<unsigned char>(*p));
    return w;
}
} // namespace

void ImportChecks() {
    // FNV-1 64 of the lower-case name, as look_convert.fnv64 (pond: Ethereal Glow's Pond.ini instance)
    Check(Import::NameHash("pond") == 0xACCBE67EB1D18C2Cull && Import::NameHash("POND") == 0xACCBE67EB1D18C2Cull, "the sky loaders' name hash");
    ImportParity("APEX_SKY_IMPORT_ETHEREAL_GLOW", kLooks[1], "texture+WorldEnvtIni", "pass-through", {"lotRender"});
    ImportParity("APEX_SKY_IMPORT_DIRECTORS_CUT", kLooks[2], "sky-ini", "sky-ini", {});

    const uint32_t ini = Import::kIniType, tex = Import::kTexType;
    // not a package; an index past the end; a RefPack stream that points before its start
    std::string junk = "PK\x03\x04 not a package";
    junk.resize(200);
    {
        const std::wstring p = WritePackage("apex_import_a.package", {});
        FILE* f = nullptr;
        char path[512];
        std::snprintf(path, sizeof path, "%s\\apex_import_a.package", std::getenv("TEMP"));
        if (fopen_s(&f, path, "wb") == 0 && f) std::fwrite(junk.data(), 1, junk.size(), f), std::fclose(f);
        Check(Import::FromPackage(p, "a.package").error == Import::Error::NotPackage, "a file that is not a package");
    }
    Check(Import::FromPackage(WritePackage("apex_import_b.package", {{ini, 0, Import::NameHash("SkyCommon"), "x"}}, 0x7FFFFFF0), "b.package").error == Import::Error::Unreadable,
          "an index past the end of the file");
    Check(Import::FromPackage(WritePackage("apex_import_c.package", {{ini, 0, Import::NameHash("SkyCommon"), std::string("\x10\xFB\x00\x01\x00\x00\x01\x02\x03", 9), 0xFFFF}}), "c.package")
                  .error == Import::Error::Unreadable,
          "a RefPack stream that does not decode");
    Check(Import::FromPackage(WritePackage("apex_import_d.package", {{ini, 0, Import::NameHash("Readme"), "hello"}}), "d.package").error == Import::Error::NoSky,
          "a package without sky or light settings");
    // a 1 MB INI of small sections, a 1x1 WorldEnvt texture, an infinite colour, two different keys at one time
    std::string many;
    for (int k = 0; many.size() < (1u << 20) - 16; k++) many += "[s" + std::to_string(k) + "]\n";
    std::string dds(128, '\0');
    std::memcpy(dds.data(), "DDS ", 4);
    dds[12] = dds[16] = 1;
    const std::string sky = "[SunColor1]\ntimeOfDay=0\nred=1e999\n[HaloColor1]\ntimeOfDay=6\nred=10\n[HaloColor2]\ntimeOfDay=6\nred=20\n[SkyDark1]\ntimeOfDay=3\nred=255\n";
    const Import::Result r = Import::FromPackage(WritePackage("apex_import_e.package", {{ini, 0, Import::NameHash("SkyCommon"), many},
                                                                                       {tex, 0x0076A684, Import::NameHash("WorldEnvt_Overcast"), dds},
                                                                                       {ini, 0, Import::NameHash("Sky_ClearSky"), sky}}),
                                                 "e.package");
    Check(r.error == Import::Error::None && r.style.sky.size() == 23 && r.weatherSource[2] == "pass-through", "a huge INI and a 1x1 texture are bounded");
    Check(!r.style.curves.count(11) && !r.style.curves.count(12) && r.style.curves.count(13) && r.style.curves.at(13).size() == 3,
          "an infinite colour and two different keys at one time leave only those curves out");
    Check(r.style.leftOut == std::vector<std::string>{"someColors"}, "the dropped colours are named");
}

// ---- By hour (features/sky_style.cpp HourPoints, CurveKeys, InsertPoint, CurveTimeOf / ClockOf) ----
namespace {
// The largest channel difference between two key lists as the evaluator reads them over the curve times it is asked for
// (0..24): at every key time of a, the middles, and the day's ends
float CurveGap(const std::vector<Key>& a, const std::vector<Key>& b) {
    float worst = 0.0f;
    for (size_t i = 0; i < a.size(); i++)
        for (float t : {a[i].t, i + 1 < a.size() ? 0.5f * (a[i].t + a[i + 1].t) : 24.0f, 0.0f}) {
            t = std::clamp(t, 0.0f, 24.0f);
            float x[4], y[4];
            EvalKeys(a.data(), a.data() + a.size(), t, x);
            EvalKeys(b.data(), b.data() + b.size(), t, y);
            for (int c = 0; c < 4; c++) worst = std::max(worst, std::fabs(x[c] - y[c]));
        }
    return worst;
}
std::vector<Key> Keys(const CurveRef& c) { return std::vector<Key>(c.begin, c.end); }
} // namespace

void ByHourChecks() {
    // the port of the evaluator agrees with the checks' own
    {
        const std::vector<Key> k = Keys(Curve(kLooks[2], 0, 6));
        bool same = true;
        for (float t = -4.0f; t < 28.0f; t += 0.37f) {
            float a[4], b[4];
            EvalKeys(k.data(), k.data() + k.size(), t, a);
            Eval(Curve(kLooks[2], 0, 6), t, b);
            same = same && Bits4(a, b);
        }
        Check(same, "EvalKeys is FUN_00C16DD0");
    }
    // simplify: every curve of both built-ins stays within 0.5/255 everywhere; INI curves keep their wrap
    {
        const float bound = 0.5f / 255.0f + 1e-6f;
        bool ok = true, fewer = true, wrapIni = true, wrapTex = true;
        for (int l = 1; l <= 2; l++)
            for (int w = 0; w < 5; w++)
                for (int s = 0; s < 22; s++) {
                    const CurveRef& c = kLooks[l].slots[1 + w * 26 + s];
                    if (!c.begin) continue;
                    const std::vector<Key> keys = Keys(c);
                    std::vector<Key> pts;
                    bool wrap = false;
                    if (!HourPoints(keys, pts, wrap)) {
                        ok = false;
                        continue;
                    }
                    const CurveEdit e{w, s, pts, wrap};
                    ok = ok && pts.size() >= 2 && ValidCurve(e) && CurveGap(keys, CurveKeys(e)) <= bound;
                    if (keys.size() == 120 && keys[0].t == 0.0f) fewer = fewer && pts.size() < keys.size(), wrapTex = wrapTex && !wrap;
                    if (keys[0].t < 0.0f) wrapIni = wrapIni && wrap;
                }
        // midnight recoloured in the studio: the texture curve meets itself there, no pop
        {
            const HourScope x = MakeScope("builtin:etherealGlow", {}, 0);
            Edits e;
            const float red[3] = {0.6f, 0.1f, 0.1f};
            const bool set = SetAt(e, x, 0, 17, 0.0f, red);
            const CurveEdit* c = FindCurve(e, 0, 17);
            float a[4] = {}, b[4] = {};
            if (c) {
                const std::vector<Key> k = CurveKeys(*c);
                EvalKeys(k.data(), k.data() + k.size(), 23.999f, a), EvalKeys(k.data(), k.data() + k.size(), 0.0f, b);
            }
            Check(set && c && std::fabs(a[0] - b[0]) < 0.01f && b[0] == 0.6f, "an edit of midnight does not pop as the day turns");
            PutBackAt(e, x, 0, 17, 0.0f);
            Check(e.Empty(), "midnight put back leaves no edit");
            // the same where a style file holds the curve already, saved without the copies
            Edits old;
            CurveEdit was{0, 17, {}, false};
            bool wrap = true;
            const bool points = PointsOf({}, "builtin:etherealGlow", 0, 17, was.keys, wrap);
            old.curves.push_back(was);
            const HourScope y = MakeScope("builtin:etherealGlow", old, 0);
            Edits f = old;
            SetAt(f, y, 0, 17, 0.0f, red);
            Check(points && !wrap && f.curves.size() == 1 && f.curves[0].wrap, "a style file's own curve wraps at its next edit");
            PutBackAt(f, y, 0, 17, 0.0f);
            Check(f == old, "midnight put back is the file's curve again");
        }
        Check(ok, "By hour points stay within 0.5/255 of every built-in curve");
        Check(fewer && wrapTex, "a texture curve gets fewer points and no wrap");
        Check(wrapIni, "an INI curve keeps its wrap");
    }
    // wrap rebuild = FUN_00C178B0: last at t - 24 first, first at t + 24 last, the points between unchanged
    {
        const std::vector<Key> p = {{{0.1f, 0.2f, 0.3f, 1.0f}, 1.0f, {}}, {{0.9f, 0.5f, 0.1f, 1.0f}, 12.0f, {}}, {{0.4f, 0.4f, 0.6f, 0.5f}, 21.5f, {}}};
        const std::vector<Key> k = CurveKeys({0, 16, p, true});
        Check(k.size() == 5 && k[0].t == 21.5f - 24.0f && Bits4(k[0].rgba, p[2].rgba) && k[4].t == 25.0f && Bits4(k[4].rgba, p[0].rgba) &&
                  std::equal(p.begin(), p.end(), k.begin() + 1),
              "wrap keys as FUN_00C178B0");
        std::vector<Key> back;
        bool wrap = false;
        Check(HourPoints(k, back, wrap) && wrap && back == p, "points come back from their wrapped keys");
        Check(CurveKeys({0, 16, p, false}) == p, "no wrap: the keys as they are");
        const Key one[3] = {{{0.2f, 0.2f, 0.2f, 1.0f}, -24.0f, {}}, {{0.2f, 0.2f, 0.2f, 1.0f}, 0.0f, {}}, {{0.2f, 0.2f, 0.2f, 1.0f}, 24.0f, {}}};
        Check(HourPoints(std::vector<Key>(one, one + 3), back, wrap) && wrap && back.size() == 2 && back[0].t == 0.0f && back[1].t == 12.0f,
              "an empty INI curve gets two points");
    }
    // Add point never changes the picture (wrapped, across midnight, and clamped)
    {
        bool ok = true;
        for (const bool wrap : {true, false}) {
            std::vector<Key> p = {{{0.1f, 0.2f, 0.3f, 1.0f}, 2.0f, {}}, {{0.9f, 0.5f, 0.1f, 1.0f}, 12.0f, {}}, {{0.4f, 0.4f, 0.6f, 0.5f}, 20.0f, {}}};
            for (const float t : {0.5f, 7.25f, 13.0f, 23.0f, 1.9f}) {
                const std::vector<Key> before = CurveKeys({0, 16, p, wrap});
                const int at = InsertPoint(p, wrap, t);
                const float gap = CurveGap(before, CurveKeys({0, 16, p, wrap}));
                ok = ok && at >= 0 && p[static_cast<size_t>(at)].t == t && ValidCurve({0, 16, p, wrap}) && gap <= 2e-6f;
            }
            ok = ok && InsertPoint(p, wrap, 12.0f) == -1 && InsertPoint(p, wrap, 24.0f) == -1;
        }
        Check(ok, "Add point keeps the curve");
        const std::vector<Key> p = {{{0, 0, 0, 1}, 1.0f, {}}, {{1, 1, 1, 1}, 1.25f, {}}, {{1, 1, 1, 1}, 20.0f, {}}};
        const float t0 = NewPointTime(p, 0, true), t2 = NewPointTime(p, 2, true);
        Check(t0 == 22.5f && t2 == 0.5f * (1.25f + 20.0f), "Add point takes the larger gap, across midnight");
        Check(NewPointTime({{{0, 0, 0, 1}, 1.0f, {}}, {{0, 0, 0, 1}, 1.2f, {}}}, 0, false) == 0.5f, "no wrap: the gap to the start of the day");
        float lo, hi;
        Check(PointRange(p, 1, true, lo, hi) && lo == 1.0f + kPointGap && hi == 20.0f - kPointGap, "a point moves between its neighbours");
        Check(PointRange(p, 0, true, lo, hi) && lo == 0.0f && hi == 1.25f - kPointGap && PointRange(p, 2, true, lo, hi) && hi == 24.0f - 1.0f / 60.0f,
              "the first and last stay inside the day");
        // a drag past the clock hour of curve midnight (rise 5, set 21: curve 0 = clock 1:00) stays on its side
        const std::vector<Key> q = {{{0, 0, 0, 1}, 0.2f, {}}, {{1, 1, 1, 1}, 12.0f, {}}, {{1, 1, 1, 1}, 20.0f, {}}, {{1, 1, 1, 1}, 23.5f, {}}};
        Check(PointRange(q, 3, false, lo, hi) && PointTimeOf(1.0f + 1.0f / 6.0f, 5.0f, 21.0f, 23.5f, lo, hi) == hi, "the last point dragged past curve midnight goes to its end");
        Check(PointRange(q, 0, false, lo, hi) && PointTimeOf(0.5f, 5.0f, 21.0f, 0.2f, lo, hi) == lo, "the first point slid before curve midnight goes to its start");
        Check(PointRange(q, 1, false, lo, hi) && std::fabs(PointTimeOf(ClockOf(15.0f, 5.0f, 21.0f), 5.0f, 21.0f, 12.0f, lo, hi) - 15.0f) < 1e-4f, "a point inside its range moves there");
        const std::vector<Key> r = {{{0, 0, 0, 1}, -1.0f, {}}, {{1, 1, 1, 1}, 12.0f, {}}, {{1, 1, 1, 1}, 25.0f, {}}};
        Check(PointRange(r, 0, false, lo, hi) && lo == -1.0f && PointRange(r, 2, false, lo, hi) && hi == 25.0f, "unwrapped ends outside the day keep their side");
    }
    // curve time and clock hours, round trip (FUN_00C11970 and its inverse)
    {
        bool ok = true;
        for (const auto& rs : {std::pair{6.0f, 18.0f}, {5.0f, 20.5f}, {7.5f, 16.0f}, {4.0f, 21.0f}}) {
            for (float h = 0.0f; h < 24.0f; h += 1.0f / 6.0f) {
                const float c = CurveTimeOf(h, rs.first, rs.second), back = ClockOf(c, rs.first, rs.second);
                const float d = std::fabs(back - h);
                ok = ok && c >= 0.0f && c <= 24.0f && std::min(d, 24.0f - d) < 1e-4f;
            }
            for (float c = 0.0f; c < 24.0f; c += 0.25f) {
                const float d = std::fabs(CurveTimeOf(ClockOf(c, rs.first, rs.second), rs.first, rs.second) - c);
                ok = ok && std::min(d, 24.0f - d) < 1e-4f;
            }
            ok = ok && std::fabs(CurveTimeOf(rs.first, rs.first, rs.second) - 6.0f) < 1e-5f && std::fabs(CurveTimeOf(rs.second, rs.first, rs.second) - 18.0f) < 1e-5f;
        }
        Check(ok, "clock hours and curve time round trip; sunrise 6, sunset 18");
        Check(CurveTimeOf(9.0f, 6.0f, 18.0f) == 9.0f && ClockOf(21.0f, 6.0f, 18.0f) == 21.0f, "the default sun times: the same hours");
    }
    // a wrapped edit: TOML, style file and the compiled slot are its wrap keys
    {
        Edits e;
        e.curves.push_back({1, CurveSlot("SunMoonLight"), {{{0.5f, 0.5f, 0.5f, 1.0f}, 3.0f, {}}, {{1.0f, 0.9f, 0.8f, 1.0f}, 12.0f, {}}}, true});
        Check(EditsFromToml(EditsToToml(e)) == e, "a wrapped curve survives TOML");
        StyleFile f = BuiltinStyle(kLooks[0], nullptr, 0);
        f.name = "w";
        f.edits = e;
        StyleFile g;
        Check(ParseStyle(SerializeStyle(f), g) && g.edits == e, "a wrapped curve survives a style file");
        const auto c = Compile(kGameStyle, e);
        const CurveRef r = c ? c->slots[1 + 26 + 16] : CurveRef{};
        Check(c && std::vector<Key>(r.begin, r.end) == CurveKeys(e.curves[0]), "Compile uses the wrapped keys");
        CurveEdit bad = e.curves[0];
        bad.keys[1].t = 24.0f;
        Check(!ValidCurve(bad), "a wrapped point at 24 h is refused");
    }
    // By hour and weather's moment sliders: near-black night parts stay dark, every view reads back what was set, and back to
    // the style gives the style's colours
    {
        const float s[3][3] = {{0.002f, 0.002f, 0.004f}, {0.30f, 0.32f, 0.45f}, {0.9f, 0.6f, 0.3f}};
        float y[3][3];
        std::memcpy(y, s, sizeof y);
        const MomentLook style = ReadMoment(y, s, 3);
        Check(style.brightness == 1.0f && style.warmth == 0.0f && style.strength == 1.0f, "the style's colours read as the style");
        MomentLook to = style;
        to.brightness = 3.0f;
        ApplyMoment(y, s, 3, style, to);
        Check(y[0][2] < 0.02f && std::fabs(y[1][1] - 0.96f) < 1e-4f, "Brightness x3: a near-black part stays dark, the others triple");
        Check(std::fabs(ReadMoment(y, s, 3).brightness - 3.0f) < 1e-3f, "Brightness reads back");
        MomentLook w = ReadMoment(y, s, 3);
        MomentLook warm = w;
        warm.warmth = 50.0f;
        const float luma = 0.2126f * y[2][0] + 0.7152f * y[2][1] + 0.0722f * y[2][2];
        ApplyMoment(y, s, 3, w, warm);
        Check(std::fabs(ReadMoment(y, s, 3).warmth - 50.0f) < 0.5f, "Warmth reads back");
        Check(std::fabs(0.2126f * y[2][0] + 0.7152f * y[2][1] + 0.0722f * y[2][2] - luma) < 1e-4f, "Warmth keeps each part's luma");
        MomentLook now = ReadMoment(y, s, 3), plain = now;
        plain.brightness = 1.0f, plain.warmth = 0.0f; // (Warmth moves the strength reading too: keep it)
        ApplyMoment(y, s, 3, now, plain);
        bool back = true;
        for (int i = 0; i < 3; i++)
            for (int c = 0; c < 3; c++) back = back && std::fabs(y[i][c] - s[i][c]) < (i ? 1e-4f : 5e-3f); // (the near-black part: within its own size)
        Check(back, "back to the style's view gives the style's colours");
        MomentLook vivid = style;
        vivid.strength = 1.5f;
        ApplyMoment(y, s, 3, style, vivid);
        Check(std::fabs(ReadMoment(y, s, 3).strength - 1.5f) < 1e-3f, "Color strength reads back");
        float black[1][3] = {{0.0f, 0.0f, 0.0f}};
        const float sb[1][3] = {{0.0f, 0.0f, 0.0f}};
        MomentLook b0, b2;
        b2.brightness = 2.0f;
        ApplyMoment(black, sb, 1, b0, b2);
        Check(black[0][0] == 0.0f && std::isfinite(black[0][1]), "a black part stays black and finite");
    }
}

// ---- the Hour & weather studio's edits (features/sky_hours.cpp) ----
void StudioChecks() {
    const std::string style = "builtin:etherealGlow";
    const int s = 15; // Horizon
    // the world's curves where the style has none (the other weathers): its Clear ones, as a loaded world gives
    SetHourWorld([](int slot, std::vector<Key>& out) {
        const Look* l = FindBuiltin("builtin:etherealGlow");
        const CurveRef& c = l->slots[1 + (slot - 1) % 26];
        if (!c.begin) return false;
        out.assign(c.begin, c.end);
        return true;
    });
    const int slots[] = {s};
    const auto points = [&](const Edits& e, int w) {
        std::vector<Key> p;
        bool wrap = false;
        PointsOf(e, style, w, s, p, wrap);
        return p;
    };
    const float red[3] = {0.9f, 0.1f, 0.1f};
    // Any writes all four weathers, one weather only itself; a value equal to the style's writes nothing
    {
        Edits e;
        const HourScope any = MakeScope(style, {}, kAnyWeather);
        Check(points(e, 0).size() >= 2, "the style's Horizon has points");
        Check(SetAt(e, any, 0, s, 10.25f, red), "a colour in the morning is stored");
        for (int w : any.edit)
            if (w) SetAt(e, any, w, s, 10.25f, red);
        bool all = true;
        for (int w = 0; w < 4; w++) all = all && FindCurve(e, w, s) != nullptr;
        Check(all, "Any: every weather gets the colour");
        Edits one;
        const HourScope stormy = MakeScope(style, {}, 3);
        SetPartAt(one, stormy, StudioParts()[7], 10.25f, red, false);
        Check(FindCurve(one, 3, s) && !FindCurve(one, 0, s) && !FindCurve(one, 1, s) && !FindCurve(one, 2, s), "one weather writes only itself");
        Edits all4;
        SetPartAt(all4, any, StudioParts()[7], 10.25f, red, false);
        bool four = true;
        for (int w = 0; w < 4; w++) four = four && FindCurve(all4, w, s);
        Check(four, "SetPartAt with Any writes all four weathers");
        Edits same;
        float v[3];
        const std::vector<Key> p = points(same, 0);
        std::copy(p[1].rgba, p[1].rgba + 3, v);
        SetAt(same, any, 0, s, p[1].t, v);
        Check(same.curves.empty(), "a point set to the style's own colour leaves no edit");
    }
    // add (no jump), move (kept between its neighbours), remove (two stay), put back
    {
        Edits e;
        const HourScope x = MakeScope(style, {}, 0);
        const std::vector<Key> before = points(e, 0);
        float a[3], b[3];
        ValueAt(e, style, 0, s, 9.1f, a);
        Check(KeepHour(e, x, slots, 9.1f), "Add a point in the morning");
        ValueAt(e, style, 0, s, 9.1f, b);
        Check(std::fabs(a[0] - b[0]) + std::fabs(a[1] - b[1]) + std::fabs(a[2] - b[2]) < 1e-4f, "the added point keeps the curve's colour");
        std::vector<Key> p;
        bool wrap = false;
        PointsOf(e, style, 0, s, p, wrap);
        Check(p.size() == before.size() + 1 && NearPoint(p, 9.1f, 1e-3f) >= 0, "one more point, at its time");
        Edits few;
        few.curves.push_back({0, s, {{{0.1f, 0.1f, 0.1f, 1.0f}, 3.0f, {}}, {{0.5f, 0.5f, 0.5f, 1.0f}, 9.0f, {}}, {{0.6f, 0.5f, 0.5f, 1.0f}, 15.0f, {}}, {{0.2f, 0.2f, 0.3f, 1.0f}, 20.0f, {}}}, false});
        const float late = MoveHour(few, x, slots, 9.0f, 17.0f), early = MoveHour(few, x, slots, late, 2.0f); // (past each neighbour)
        Check(std::fabs(late - (15.0f - kPointGap)) < 1e-4f && std::fabs(early - (3.0f + kPointGap)) < 1e-4f, "a moved point stays between its neighbours");
        const float moved = 9.1f;
        p = points(e, 0);
        const size_t n = p.size();
        Check(RemoveHour(e, x, slots, moved) && points(e, 0).size() == n - 1, "Remove takes one point");
        Edits two;
        two.curves.push_back({0, s, {{{0.1f, 0.1f, 0.1f, 1.0f}, 3.0f, {}}, {{0.5f, 0.5f, 0.5f, 1.0f}, 15.0f, {}}}, false});
        Check(!RemoveHour(two, x, slots, 3.0f) && points(two, 0).size() == 2, "a curve keeps two points");
        static constexpr int kClear[] = {0};
        PutBackSlots(e, {}, slots, kClear);
        Check(e.curves.empty(), "Put back the style: no edit left");
    }
    // copy a weather, make like Clear, copy a moment, put back a part and everything
    {
        Edits e;
        const HourScope clear = MakeScope(style, {}, 0);
        SetAt(e, clear, 0, s, 12.0f, red);
        const bool toStormy[4] = {false, false, false, true};
        CopyWeather(e, clear, 0, toStormy, slots);
        Check(FindCurve(e, 3, s) && FindCurve(e, 3, s)->keys == FindCurve(e, 0, s)->keys, "Copy this part: Stormy has Clear's points");
        Check(!FindCurve(e, 1, s) && !FindCurve(e, 2, s), "the weathers not ticked stay as they were");
        Edits m;
        SetAt(m, clear, 0, s, 12.0f, red);
        const bool toCloudy[4] = {false, true, false, false};
        CopyMoment(m, clear, 0, toCloudy, slots, 12.0f, 18.0f);
        float c0[3], c1[3], d0[3], d1[3];
        ValueAt(m, style, 0, s, 12.0f, c0);
        ValueAt(m, style, 1, s, 12.0f, c1);
        Check(std::fabs(c0[0] - c1[0]) < 1e-4f && std::fabs(c0[1] - c1[1]) < 1e-4f, "Copy one moment: the colour at its start");
        ValueAt(m, style, 0, s, 3.0f, d0);
        ValueAt({}, style, 1, s, 3.0f, d1);
        float e1[3];
        ValueAt(m, style, 1, s, 3.0f, e1);
        Check(std::fabs(e1[0] - d1[0]) < 1e-4f && std::fabs(e1[2] - d1[2]) < 1e-4f, "outside the moment Cloudy keeps its own colours");
        static constexpr int kAll[] = {0, 1, 2, 3};
        Edits saved;
        PutBackSlots(e, saved, slots, kAll);
        Check(e.curves.empty(), "Put back this part (every weather)");
        SetAt(m, clear, 0, 16, 12.0f, red);
        PutBackAllHours(m, saved);
        Check(m.curves == saved.curves, "Put back everything by hour");
        Edits ch;
        SetAt(ch, clear, 0, s, 12.0f, red);
        SetAt(ch, clear, 0, 2, 12.0f, red); // a cloud part (Lit side, both layers count once)
        SetAt(ch, clear, 0, 3, 12.0f, red);
        Check(ChangedParts(ch, {}) == 2, "the hub counts two parts by hour");
        Check(PartChanged(ch, {}, StudioParts()[7], kAnyWeather) && !PartChanged(ch, {}, StudioParts()[7], 2), "a part's changed dot per weather");
    }
    // midnight: rows in view a day away, the list in time order, the neighbour picked after a remove
    {
        const std::vector<Key> p = {{{0, 0, 0, 1}, 23.5f, {}}, {{0, 0, 0, 1}, 0.5f, {}}, {{0, 0, 0, 1}, 12.0f, {}}, {{0, 0, 0, 1}, 6.0f, {}}};
        const std::vector<PointRow> near = PointRows(p, 6.0f, 18.0f, -2.0f, 2.0f);
        Check(near.size() == 2 && near[0].i == 0 && std::fabs(near[0].clock + 0.5f) < 1e-4f && near[1].i == 1, "a view across midnight lists 23:30 first");
        const std::vector<PointRow> day = PointRows(p, 6.0f, 18.0f, 0.0f, 24.0f - 1e-3f);
        bool order = day.size() == 4;
        for (size_t k = 1; k < day.size(); k++) order = order && day[k - 1].clock < day[k].clock;
        Check(order && day[0].i == 1 && day[3].i == 0, "the list is in time order");
        Check(NeighbourOf(p, 6.0f, 18.0f, 6.0f) == 12.0f && NeighbourOf(p, 6.0f, 18.0f, 23.5f) == 12.0f && NeighbourOf(p, 6.0f, 18.0f, 7.0f) == -1.0f,
              "a removed point's next one, else the one before");
        float h = 0;
        Check(ClockInView(22.0f, 26.0f, 1.0f, h) && h == 25.0f && !ClockInView(2.0f, 4.0f, 12.0f, h), "a clock hour a day away is in view");
        const float gap = LargestGap({23.0f, 1.0f}, 22.0f, 26.0f);
        Check(gap > 23.0f && gap < 25.0f, "Add a point goes in the largest gap of the view");
        Check(HourGap(23.9f, 0.1f) < 0.21f && WrapHour(-0.5f) == 23.5f, "hours wrap at midnight");
    }
    // the time field: 18:24, 1824, 18.24, 18; nonsense refused
    {
        const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        Check(near(ParseClock("18:24"), 18.4f) && near(ParseClock("1824"), 18.4f) && near(ParseClock("18.24"), 18.4f) && near(ParseClock("18"), 18.0f),
              "the time field reads 18:24, 1824, 18.24 and 18");
        Check(ParseClock("25:00") < 0.0f && ParseClock("ab") < 0.0f && ParseClock("") < 0.0f && ParseClock("12:61") < 0.0f, "a time that can't be read is refused");
        Check(ClockText(18.4f) == "18:24" && ClockText(0.0f) == "0:00", "clock text");
    }
    // undo and redo: one step per push, redo cleared by a new change, a drag put back forgets its step
    {
        History<int> h;
        int cur = 1;
        h.Push(cur), cur = 2;
        h.Push(cur), cur = 3;
        Check(h.Undo(cur) && cur == 2 && h.Undo(cur) && cur == 1 && !h.Undo(cur), "undo steps back");
        Check(h.Redo(cur) && cur == 2 && h.CanRedo(), "redo steps forward");
        h.Push(cur), cur = 9;
        Check(!h.CanRedo() && h.Depth() == 2, "a new change clears redo");
        h.PutBack({1, {}});
        Check(h.Depth() == 1, "a drag put back forgets its step");
        for (int i = 0; i < 150; i++) h.Push(i);
        Check(h.Kept() == History<int>::kMax && h.Depth() == 151, "the history keeps at most kMax steps (its depth counts them all)");
    }
}

// Atmosphere's undo history (SkyLight::Undo, the toast's Undo): one step per gesture, a new change clears redo, at
// most kMax steps, Truncate drops a cancelled drag's step
void HistoryChecks() {
    // gestures (SetState's SameGesture): a drag is one press; a double-click's second press joins the first
    Check(SameGesture(7, 1.0, 7, 1.0, 0.3), "a drag's frames are one step");
    Check(SameGesture(7, 1.2, 7, 1.0, 0.3), "a double-click's second press joins the first");
    Check(!SameGesture(7, 1.5, 7, 1.0, 0.3), "a later press is a new step");
    Check(!SameGesture(8, 1.0, 7, 1.0, 0.3), "another item is a new step");
    Check(!SameGesture(0, 1.0, 0, 1.0, 0.3), "a key or a menu (no item held) is a step each");
    Check(!SameGesture(7, 0.5, 7, 1.0, 0.3), "an older press is never the last step's");
    History<int> h;
    int cur = 0;
    Check(!h.Undo(cur) && !h.Redo(cur) && cur == 0, "nothing to undo or redo at first");
    for (int v = 1; v <= 3; v++) h.Push(cur), cur = v; // 0 -> 1 -> 2 -> 3
    Check(h.Depth() == 3 && h.Undo(cur) && cur == 2 && h.Undo(cur) && cur == 1, "undo walks back one step at a time");
    Check(h.CanRedo() && h.Redo(cur) && cur == 2, "redo walks forward again");
    h.Push(cur), cur = 9; // a new change after an undo
    Check(!h.CanRedo() && !h.Redo(cur) && cur == 9, "a new change clears redo");
    Check(h.Undo(cur) && cur == 2 && h.Undo(cur) && cur == 1 && h.Undo(cur) && cur == 0 && !h.Undo(cur), "undo reaches the first state and stops");
    History<int> big;
    int b = 0;
    for (int v = 1; v <= static_cast<int>(History<int>::kMax) + 20; v++) big.Push(b), b = v;
    Check(big.Kept() == History<int>::kMax, "at most kMax steps are kept");
    // the toast's Undo with a full history: the depth read before the change still names the state before it
    const size_t mark = big.Depth();
    big.Push(b), b = 999;
    Check(big.Kept() == History<int>::kMax && big.Depth() == mark + 1, "a step on a full history still deepens it");
    while (big.Depth() > mark && big.Undo(b)) {
    }
    Check(b == static_cast<int>(History<int>::kMax) + 20, "undo to a mark taken on a full history undoes the change");
    while (big.Undo(b)) {
    }
    Check(b == 21, "the oldest steps are the ones dropped");
    History<int> drag;
    int d = 5;
    drag.Push(d), d = 6;
    History<int>::Mark before = drag.Here();
    drag.Push(d), d = 7; // a drag Esc cancels: its state back, its step gone
    d = 6, drag.PutBack(std::move(before));
    Check(drag.Depth() == 1 && drag.Undo(d) && d == 5, "a cancelled drag leaves no step");
    // a drag cancelled after an undo: the redo step is back, as if the drag never happened
    Check(drag.Redo(d) && d == 6 && drag.Undo(d) && d == 5, "redo before the drag");
    before = drag.Here();
    drag.Push(d), d = 8;
    d = 5, drag.PutBack(std::move(before));
    Check(drag.CanRedo() && drag.Redo(d) && d == 6, "a cancelled drag keeps the redo steps");
    // a style file renamed: its steps follow it
    History<int> follow;
    int f = 1;
    follow.Push(f), f = 2;
    follow.Each([](int& v) { v = v == 1 ? 7 : v; });
    Check(follow.Undo(f) && f == 7, "every kept state can be rewritten");
}

// Two curves' points matched (MatchPoints, the studio's changed dots and counts): NearPoint's answer for each point, around
// midnight too; and the colour rows' count with every hourly curve of a dense built-in edited in every weather
void MatchChecks() {
    unsigned seed = 12345;
    const auto rnd = [&] { return (seed = seed * 1103515245u + 12345u) / 65536u % 32768u / 32768.0f; };
    bool same = true;
    for (int round = 0; round < 200 && same; round++) {
        std::vector<Key> a, b;
        float t = rnd() * 0.5f - (round % 7 == 0 ? 0.3f : 0.0f); // (some curves start before midnight, unwrapped)
        while (t < 24.0f) {
            Key k{};
            k.t = t;
            a.push_back(k);
            if (rnd() < 0.7f) b.push_back(k); // (most shared, some moved a little)
            else if (rnd() < 0.5f) b.push_back(Key{t + 0.0004f, {}});
            t += 0.002f + rnd() * 0.6f;
        }
        if (round % 5 == 0) b.push_back(Key{24.0f - 0.0002f, {}}), a.insert(a.begin(), Key{-0.0001f, {}}); // (the same hour across midnight)
        std::sort(b.begin(), b.end(), [](const Key& p, const Key& q) { return p.t < q.t; });
        for (const float gap : {1e-3f, 0.25f}) {
            const std::vector<int> m = MatchPoints(a, b, gap);
            for (size_t i = 0; i < a.size(); i++) same = same && m[i] == NearPoint(b, a[i].t, gap);
        }
    }
    Check(same, "two curves' points matched as NearPoint matches each");
    Check(MatchPoints({Key{1.0f, {}}}, {}, 1e-3f) == std::vector<int>{-1}, "no points to match: none");

    const std::string style = "builtin:etherealGlow";
    const Edits saved;
    Edits e;
    const HourScope any = MakeScope(style, saved, kAnyWeather);
    const float grey[3] = {0.5f, 0.5f, 0.5f};
    for (const HourPart& part : StudioParts()) SetPartAt(e, any, part, 10.0f, grey, false);
    const auto t0 = std::chrono::steady_clock::now();
    int most = 0, slots = 0;
    for (int slot = 0; slot < 26; slot++) {
        const int n = ChangedHours(e, saved, style, slot);
        most = std::max(most, n), slots += n > 0;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("TIME changed hours, every hourly curve of etherealGlow edited in every weather: %.2f ms\n", ms);
    Check(slots >= 19 && most >= 1, "every hourly part edited shows in the colour rows' counts");
}
