// The Hour & weather studio's edits (sky_hours.h)
#include "sky_hours.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <set>

namespace SkyLight {
namespace {
GameCurve& World() { // (a function's static: set from another file's start-up)
    static GameCurve world;
    return world;
}

constexpr HourPart kParts[] = {
    {"Sunlight", "The light where the sun reaches", {16, -1}, 0},
    {"Shade from the sky", "Shadows, lit by the sky", {17, -1}, 0},
    {"Shade from the ground", "Shadows, lit from below", {18, -1}, 0},
    {"Sun", "The disc", {10, -1}, 1},
    {"Glow around the sun", "Around the disc", {11, -1}, 1},
    {"Sky overhead", "High up, toward the sun", {13, -1}, 1},
    {"Overhead, away from the sun", "High up, the other side", {12, -1}, 1},
    {"Horizon", "The sky low down, toward the sun", {15, -1}, 1},
    {"Horizon, away from the sun", "Low down, the other side", {14, -1}, 1},
    {"Lit side", "Clouds where the sun hits", {2, 3}, 2},
    {"Dark side", "Clouds facing away", {0, 1}, 2},
    {"Horizon lit", "Clouds near the horizon", {6, 7}, 2},
    {"Horizon dark", "Clouds near the horizon", {4, 5}, 2},
    {"Lit side, second layer", "Clouds where the sun hits", {3, -1}, 2},
    {"Dark side, second layer", "Clouds facing away", {1, -1}, 2},
    {"Horizon lit, second layer", "Clouds near the horizon", {7, -1}, 2},
    {"Horizon dark, second layer", "Clouds near the horizon", {5, -1}, 2},
    {"Water", "Sea, lakes and ponds", {19, -1}, 3},
    {"Sun on water", "The glitter path", {20, -1}, 3},
};

bool StylePoint(const HourScope& x, int w, int s, float t) {
    std::vector<Key> sp;
    bool sw = false;
    return PointsOf(x.saved, x.style, w, s, sp, sw) && NearPoint(sp, t, 1e-3f) >= 0;
}
} // namespace

void SetHourWorld(GameCurve world) { World() = std::move(world); }
std::span<const HourPart> StudioParts() { return kParts; }

HourScope MakeScope(std::string style, Edits saved, int weather, float rise, float set) {
    HourScope x;
    x.style = std::move(style);
    x.saved = std::move(saved);
    weather = std::clamp(weather, 0, kAnyWeather);
    x.shown = weather == kAnyWeather ? 0 : weather;
    x.edit = weather == kAnyWeather ? std::vector<int>{0, 1, 2, 3} : std::vector<int>{weather};
    x.rise = rise, x.set = set;
    return x;
}

const CurveEdit* FindCurve(const Edits& e, int w, int s) {
    const CurveEdit* found = nullptr; // (the last one wins, as in Compile)
    for (const CurveEdit& c : e.curves)
        if (c.weather == w && c.curve == s && ValidCurve(c)) found = &c;
    return found;
}
std::vector<Key> StyleKeys(const std::string& style, int slot) {
    if (const Look* l = FindBuiltin(style)) {
        if (l->slots && l->slots[slot].begin) return {l->slots[slot].begin, l->slots[slot].end};
    } else if (const auto f = FileStyle(style)) {
        if (const auto it = f->curves.find(slot); it != f->curves.end() && it->second.size() >= 2) return it->second;
    }
    std::vector<Key> out;
    if (!World() || !World()(slot, out)) out.clear();
    return out;
}
std::vector<Key> HourBase(const Edits& e, const std::string& style, int w, int s) {
    const CurveEdit* c = FindCurve(e, w, s);
    return c ? CurveKeys(*c) : StyleKeys(style, 1 + w * 26 + s);
}
bool PointsOf(const Edits& e, const std::string& style, int w, int s, std::vector<Key>& pts, bool& wrap) {
    if (const CurveEdit* c = FindCurve(e, w, s)) {
        pts = c->keys, wrap = c->wrap;
        return true;
    }
    return HourPoints(HourBase(e, style, w, s), pts, wrap) && pts.size() >= 2;
}
void ValueAt(const Edits& e, const std::string& style, int w, int s, float t, float out[3]) {
    const std::vector<Key> keys = HourBase(e, style, w, s);
    float v[4] = {};
    if (keys.size() >= 2) EvalKeys(keys.data(), keys.data() + keys.size(), t, v);
    std::copy(v, v + 3, out);
}

std::string ClockText(float h) {
    const int m = static_cast<int>(std::lround(WrapHour(h) * 60.0f)) % 1440;
    return std::format("{}:{:02}", m / 60, m % 60);
}
float ParseClock(const char* s) {
    while (*s == ' ') s++;
    int h = 0, m = 0;
    // hours, a separator (: . h), minutes
    size_t i = 0, j = 0;
    while (s[i] >= '0' && s[i] <= '9' && i < 3) h = h * 10 + (s[i] - '0'), i++;
    if (i > 0 && i <= 2 && (s[i] == ':' || s[i] == '.' || s[i] == 'h' || s[i] == 'H')) {
        j = i + 1;
        while (s[j] >= '0' && s[j] <= '9' && j - i <= 2) m = m * 10 + (s[j] - '0'), j++;
        if (j > i + 1 && s[j] == '\0' && h < 24 && m < 60) return static_cast<float>(h) + static_cast<float>(m) / 60.0f;
        return -1.0f;
    }
    h = 0;
    // digits only: "18" is an hour, "924" and "1824" hours and minutes
    size_t len = 0;
    while (s[len] >= '0' && s[len] <= '9') len++;
    if (len == 0 || len > 4 || s[len] != '\0') return -1.0f;
    const int v = std::atoi(s);
    if (len <= 2) h = v, m = 0;
    else h = v / 100, m = v % 100;
    return h < 24 && m < 60 ? static_cast<float>(h) + static_cast<float>(m) / 60.0f : -1.0f;
}
float WrapHour(float t) {
    if (t >= 0.0f && t < 24.0f) return t; // (fmod's answer, without its cost: the studio calls this per point pair)
    t = std::fmod(t, 24.0f);
    return t < 0.0f ? t + 24.0f : t;
}
float HourGap(float a, float b) {
    const float d = std::fabs(WrapHour(a) - WrapHour(b));
    return std::min(d, 24.0f - d);
}
float HourScale(const float* v) { return std::max({1.0f, v[0], v[1], v[2]}); }
float Luma(const float* v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; }
int NearPoint(const std::vector<Key>& pts, float t, float gap) {
    int best = -1;
    float bestD = gap;
    for (size_t i = 0; i < pts.size(); i++)
        if (const float d = HourGap(pts[i].t, t); d < bestD || (d == bestD && best < 0 && d < gap)) best = static_cast<int>(i), bestD = d;
    return best;
}

std::vector<int> MatchPoints(const std::vector<Key>& a, const std::vector<Key>& b, float gap) {
    std::vector<int> out(a.size(), -1);
    if (b.empty()) return out;
    // b by its hour of the day (an end point outside [0, 24) wraps), then the nearest beside each of a's or across midnight
    std::vector<std::pair<float, int>> sb(b.size());
    for (size_t j = 0; j < b.size(); j++) sb[j] = {WrapHour(b[j].t), static_cast<int>(j)};
    std::sort(sb.begin(), sb.end());
    for (size_t i = 0; i < a.size(); i++) {
        const float t = WrapHour(a[i].t);
        const auto at = std::lower_bound(sb.begin(), sb.end(), std::pair{t, -1});
        float best = gap;
        for (const auto it : {at, at == sb.begin() ? sb.end() - 1 : at - 1, sb.begin(), sb.end() - 1}) {
            if (it == sb.end()) continue;
            const float d = std::min(std::fabs(it->first - t), 24.0f - std::fabs(it->first - t)); // (HourGap of the wrapped hours)
            if (d < best || (d == best && d < gap && it->second < out[i])) best = d, out[i] = it->second;
        }
    }
    return out;
}

void StorePoints(Edits& e, const HourScope& x, int w, int s, std::vector<Key> pts, bool wrap) {
    CurveEdit c{w, s, std::move(pts), wrap};
    if (!ValidCurve(c)) return;
    // an edited texture curve gets the INI curves' copies around midnight: its two ends are points of their own now
    const bool inside = c.keys.front().t >= 0.0f && c.keys.back().t < 24.0f && ValidCurve({w, s, c.keys, true}); // (two keys more: room for them)
    std::erase_if(e.curves, [&](const CurveEdit& o) { return o.weather == w && o.curve == s; });
    if (const CurveEdit* sv = FindCurve(x.saved, w, s)) {
        if (c.keys == sv->keys && (c.wrap == sv->wrap || !sv->wrap)) c = *sv;
        else c.wrap = c.wrap || inside;
        e.curves.push_back(std::move(c));
        return;
    }
    std::vector<Key> sp;
    bool sw = false;
    if (HourPoints(HourBase(x.saved, x.style, w, s), sp, sw) && sp == c.keys && (sw == c.wrap || !sw)) return;
    c.wrap = c.wrap || inside;
    e.curves.push_back(std::move(c));
}
bool SetAt(Edits& e, const HourScope& x, int w, int s, float t, const float rgb[3]) {
    std::vector<Key> pts;
    bool wrap = false;
    if (!PointsOf(e, x.style, w, s, pts, wrap)) return false;
    int i = NearPoint(pts, t);
    if (i < 0) i = InsertPoint(pts, wrap, WrapHour(t));
    if (i < 0) return false;
    float* v = pts[static_cast<size_t>(i)].rgba;
    if (v[0] == std::clamp(rgb[0], 0.0f, 16.0f) && v[1] == std::clamp(rgb[1], 0.0f, 16.0f) && v[2] == std::clamp(rgb[2], 0.0f, 16.0f) && FindCurve(e, w, s))
        return true; // (nothing changes: no write)
    for (int c = 0; c < 3; c++) v[c] = std::clamp(rgb[c], 0.0f, 16.0f);
    StorePoints(e, x, w, s, std::move(pts), wrap);
    return true;
}
void PutBackAt(Edits& e, const HourScope& x, int w, int s, float t) {
    std::vector<Key> pts, sp;
    bool wrap = false, sw = false;
    if (!PointsOf(e, x.style, w, s, pts, wrap)) return;
    const int i = NearPoint(pts, t);
    if (i < 0) return;
    const bool styled = PointsOf(x.saved, x.style, w, s, sp, sw);
    if (const int j = styled ? NearPoint(sp, pts[static_cast<size_t>(i)].t, 1e-3f) : -1; j >= 0) pts[static_cast<size_t>(i)] = sp[static_cast<size_t>(j)];
    else if (pts.size() > 2) pts.erase(pts.begin() + i);
    StorePoints(e, x, w, s, std::move(pts), wrap);
}
bool CurveChanged(const Edits& a, const Edits& b, int w, int s) {
    const CurveEdit *x = FindCurve(a, w, s), *y = FindCurve(b, w, s);
    return x && y ? !(x->keys == y->keys && x->wrap == y->wrap) : x != y;
}
float MoveHour(Edits& e, const HourScope& x, std::span<const int> slots, float from, float hour) {
    float moved = from;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            float lo, hi;
            if (!PointsOf(e, x.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, from, 1e-3f);
            if (i < 0 || !PointRange(pts, static_cast<size_t>(i), wrap, lo, hi)) continue;
            const float t = PointTimeOf(hour, x.rise, x.set, pts[static_cast<size_t>(i)].t, lo, hi);
            if (w == x.shown) moved = t;
            if (t == pts[static_cast<size_t>(i)].t) continue; // (clamped where it was: no write)
            pts[static_cast<size_t>(i)].t = t;
            StorePoints(e, x, w, s, std::move(pts), wrap);
        }
    return moved;
}
bool RemoveHour(Edits& e, const HourScope& x, std::span<const int> slots, float t) {
    bool any = false;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, t, 1e-3f);
            if (i < 0 || pts.size() <= 2) continue;
            pts.erase(pts.begin() + i);
            StorePoints(e, x, w, s, std::move(pts), wrap);
            any = true;
        }
    return any;
}
bool KeepHour(Edits& e, const HourScope& x, std::span<const int> slots, float t) {
    bool any = false;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.style, w, s, pts, wrap) || NearPoint(pts, t, 1e-3f) >= 0 || InsertPoint(pts, wrap, WrapHour(t)) < 0) continue;
            StorePoints(e, x, w, s, std::move(pts), wrap);
            any = true;
        }
    return any;
}
void ScaleHour(Edits& e, const HourScope& x, std::span<const int> slots, float t, float f, float grey) {
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, t, 1e-3f);
            if (i < 0) continue;
            float* v = pts[static_cast<size_t>(i)].rgba;
            const bool black = Luma(v) < 1e-5f;
            float n[3];
            for (int c = 0; c < 3; c++) n[c] = std::clamp(black ? grey : v[c] * f, 0.0f, 16.0f);
            if (std::memcmp(n, v, sizeof n) == 0) continue;
            std::copy(n, n + 3, v);
            StorePoints(e, x, w, s, std::move(pts), wrap);
        }
}
void SetPartAt(Edits& e, const HourScope& x, const HourPart& part, float t, const float rgb[3], bool reset) {
    for (int w : x.edit) {
        float old[3];
        ValueAt(e, x.style, w, part.s[0], t, old);
        if (reset) PutBackAt(e, x, w, part.s[0], t);
        else SetAt(e, x, w, part.s[0], t, rgb);
        if (part.s[1] < 0) continue;
        if (reset) {
            PutBackAt(e, x, w, part.s[1], t);
            continue;
        }
        float v[3];
        ValueAt(e, x.style, w, part.s[1], t, v);
        for (int c = 0; c < 3; c++) v[c] = old[c] > 1e-4f ? v[c] * rgb[c] / old[c] : rgb[c];
        SetAt(e, x, w, part.s[1], t, v);
    }
}
void PutBackSlots(Edits& e, const Edits& saved, std::span<const int> slots, std::span<const int> weathers) {
    const auto mine = [&](const CurveEdit& c) {
        return std::find(slots.begin(), slots.end(), c.curve) != slots.end() && std::find(weathers.begin(), weathers.end(), c.weather) != weathers.end();
    };
    std::erase_if(e.curves, mine);
    for (const CurveEdit& c : saved.curves)
        if (mine(c)) e.curves.push_back(c);
}
void PutBackAllHours(Edits& e, const Edits& saved) { e.curves = saved.curves; }
void CopyWeather(Edits& e, const HourScope& x, int from, const bool to[4], std::span<const int> slots) {
    const Edits src = e;
    for (int s : slots) {
        std::vector<Key> pts;
        bool wrap = false;
        if (!PointsOf(src, x.style, from, s, pts, wrap)) continue;
        for (int w = 0; w < 4; w++)
            if (to[w] && w != from) StorePoints(e, x, w, s, pts, wrap);
    }
}
void CopyMoment(Edits& e, const HourScope& x, int from, const bool to[4], std::span<const int> slots, float lo, float hi) {
    const Edits src = e;
    const auto inside = [&](float t) { return lo <= hi ? t >= lo && t < hi : t >= lo || t < hi; };
    for (int s : slots) {
        std::vector<Key> pts;
        bool wrap = false;
        if (!PointsOf(src, x.style, from, s, pts, wrap)) continue;
        std::vector<float> times{WrapHour(lo)};
        for (const Key& k : pts)
            if (inside(WrapHour(k.t)) && HourGap(k.t, lo) > 1e-3f) times.push_back(k.t);
        for (float t : times) {
            float v[3];
            ValueAt(src, x.style, from, s, t, v);
            for (int w = 0; w < 4; w++)
                if (to[w] && w != from) SetAt(e, x, w, s, t, v);
        }
    }
}
float LargestGap(std::vector<float> clocks, float h0, float h1) {
    std::erase_if(clocks, [&](float c) { return c < h0 || c > h1; });
    clocks.push_back(h0), clocks.push_back(h1);
    std::sort(clocks.begin(), clocks.end());
    float best = -1.0f, at = 0.5f * (h0 + h1);
    for (size_t i = 0; i + 1 < clocks.size(); i++)
        if (const float g = clocks[i + 1] - clocks[i]; g > best) best = g, at = 0.5f * (clocks[i] + clocks[i + 1]);
    return at;
}
int ChangedHours(const Edits& e, const Edits& saved, const std::string& style, int slot) {
    std::set<int> minutes;
    for (int w = 0; w < 4; w++) {
        if (!CurveChanged(e, saved, w, slot)) continue;
        std::vector<Key> a, b;
        bool wa = false, wb = false;
        if (!PointsOf(e, style, w, slot, a, wa)) continue;
        const bool hasB = PointsOf(saved, style, w, slot, b, wb);
        const std::vector<int> ab = hasB ? MatchPoints(a, b, 1e-3f) : std::vector<int>(a.size(), -1), ba = MatchPoints(b, a, 1e-3f);
        for (size_t i = 0; i < a.size(); i++) {
            const int j = ab[i];
            if (j < 0 || std::memcmp(b[static_cast<size_t>(j)].rgba, a[i].rgba, 3 * sizeof(float)) != 0) minutes.insert(static_cast<int>(std::lround(WrapHour(a[i].t) * 60.0f)));
        }
        for (size_t k = 0; k < b.size(); k++) // (a style point removed)
            if (ba[k] < 0) minutes.insert(static_cast<int>(std::lround(WrapHour(b[k].t) * 60.0f)));
    }
    return static_cast<int>(minutes.size());
}
bool PartChanged(const Edits& e, const Edits& saved, const HourPart& part, int weather) {
    for (int w = 0; w < 4; w++)
        if (weather == kAnyWeather || weather == w)
            for (int s : part.s)
                if (s >= 0 && CurveChanged(e, saved, w, s)) return true;
    return false;
}
int ChangedParts(const Edits& e, const Edits& saved) {
    if (e.curves == saved.curves) return 0;
    int n = 0;
    for (const HourPart& p : kParts)
        if (!(p.group == 2 && p.s[1] < 0)) n += PartChanged(e, saved, p, kAnyWeather); // (a cloud part counts once, with both its layers)
    return n;
}

bool ClockInView(float h0, float h1, float clock, float& out) {
    for (const float k : {clock, clock - 24.0f, clock + 24.0f})
        if (k >= h0 - 1e-4f && k <= h1 + 1e-4f) return out = k, true;
    return false;
}
std::vector<PointRow> PointRows(const std::vector<Key>& pts, float rise, float set, float h0, float h1) {
    std::vector<PointRow> rows;
    rows.reserve(pts.size());
    for (size_t i = 0; i < pts.size(); i++)
        if (float c; ClockInView(h0, h1, ClockOf(pts[i].t, rise, set), c)) rows.push_back({i, c});
    std::sort(rows.begin(), rows.end(), [](const PointRow& a, const PointRow& b) { return a.clock < b.clock; });
    return rows;
}
float NeighbourOf(const std::vector<Key>& pts, float rise, float set, float t) {
    const std::vector<PointRow> all = PointRows(pts, rise, set, 0.0f, 24.0f - 1e-3f);
    for (size_t k = 0; k < all.size(); k++)
        if (std::fabs(pts[all[k].i].t - t) < 1e-3f) return k + 1 < all.size() ? pts[all[k + 1].i].t : k > 0 ? pts[all[k - 1].i].t : -1.0f;
    return -1.0f;
}

} // namespace SkyLight
