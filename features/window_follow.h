#pragma once
// A window, a glass door or an arch that is being moved, as Window Sunlight sees it (RtOutdoorLamps FollowWindows). The game posts the cut of its new place at
// once; the old one is only closed, by the same post that closes the windows of a wall the camera looks through (LevelLightShare CutRec::closed), so the rooms keep
// it until they are lit again, seconds later. What tells the two apart is the window's own light, which the game moves with it in the same frame: a closed window
// whose light is no longer in its cell is gone. A window held off the walls lights nothing. Pure (tools/sun_windows_test)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "rt_lamp_proxy.h"

namespace WindowFollow {

constexpr int kMissed = 2;                 // frames a light may be missing: the game takes it out of its lists for one while it goes from a room to the next
constexpr uint64_t kPlacedMs = 10000;      // new glass that stands still off every wall for so long was put there: it is no window in the hand
constexpr uint64_t kHeldMs = 60000;        // (longer for one that was moved: the player may think it over)
constexpr uint64_t kWatchedMs = 600000;    // and still it is looked at for a while
constexpr uint64_t kSettleMs = 600;        // a window that was moved is let go, or held still: the rooms' lamps may follow (before, each step lit every storey again)
constexpr float kBayNear = 0.9f;           // m: a bay's glass stands out from the wall it is set in
constexpr float kWallNear = 0.3f, kAlong = 0.02f, kOverlap = 0.02f, kWallH = 3.0f; // (as LevelLightShare WindowLightIn)

struct Closed { // a cut the game closed: its storey and its cell's side, low end first
    int story = 0;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    bool operator==(const Closed&) const = default;
};
struct Light { // a window light of the game. sized: its rectangle is known (RtLampProxy::GlassPane); else only where it is
    uintptr_t id = 0;
    bool sized = false;
    RtLampProxy::GlassPane pane;
    bool operator==(const Light&) const = default;
};
struct Openings { // what the game says of a lot's openings at this moment (LevelLightShare ReadOpenings)
    uint32_t cuts = 0; // another number once a cut of the lot was added or taken out
    std::vector<Closed> closed;
    std::vector<Light> lights; // (by id)
};
struct Plan { // what the lot is without: the closed cuts nothing stands in, and the glass that hangs in the air
    std::vector<Closed> gone;
    std::vector<RtLampProxy::GlassPane> panes; // (the ones that stay)
    bool operator==(const Plan&) const = default;
};
struct State {
    struct Held { Light light; int missed = 0; };
    struct Loose { uintptr_t id = 0; RtLampProxy::GlassPane at; uint64_t since = 0; };
    struct Bay { Closed cell; Light light; };
    std::vector<Light> settled; // the lights as they stood while nothing was moved
    std::vector<Light> places;  // where a light has been
    std::vector<Closed> dark;   // the windows that had none at rest (some custom ones): a closed one says nothing by having none
    std::vector<Held> last;
    std::vector<Loose> loose;
    std::vector<Bay> bays;      // the windows whose light stands out from their wall
    uint64_t moved = 0;         // when a window that was there was last seen to move (0: none was)
    bool Dragged(uint64_t now) const { return moved && now - moved < kSettleMs; }
    bool InHand(uint64_t now) const { return std::any_of(loose.begin(), loose.end(), [&](const Loose& l) { return now - l.since < kHeldMs; }); }
    bool Busy(uint64_t now) const {
        return std::any_of(loose.begin(), loose.end(), [&](const Loose& l) { return now - l.since < kWatchedMs; }) ||
               std::any_of(last.begin(), last.end(), [](const Held& h) { return h.missed != 0; });
    }
};

inline bool InCell(const RtLampProxy::Edge& e, const Light& l, float within = kWallNear) {
    const float dx = e.x1 - e.x0, dz = e.z1 - e.z0, len = std::sqrt(dx * dx + dz * dz);
    if (!(len > 0.0f)) return false;
    const auto& p = l.pane;
    const float ux = dx / len, uz = dz / len, rx = p.c[0] - e.x0, rz = p.c[2] - e.z0;
    if (std::fabs(rx * uz - rz * ux) > within || p.c[1] < e.base || p.c[1] > e.base + kWallH) return false;
    const float along = rx * ux + rz * uz;
    if (along >= -kAlong && along <= len + kAlong) return true;
    const float half = l.sized ? std::fabs(p.a1[0] * ux + p.a1[2] * uz) * p.h1 + std::fabs(p.a2[0] * ux + p.a2[2] * uz) * p.h2 : 0.0f;
    return half > 0.0f && std::min(along + half, len) - std::max(along - half, 0.0f) > kOverlap;
}
template <class LotT> auto EdgeAt(LotT& lot, const Closed& c) -> decltype(lot.stories.front().edges.data()) {
    for (auto* const stories : {&lot.stories, &lot.basements})
        for (auto& s : *stories) {
            if (s.story != c.story) continue;
            for (auto& e : s.edges)
                if (e.x0 == static_cast<float>(c.x0) && e.z0 == static_cast<float>(c.z0) && e.x1 == static_cast<float>(c.x1) && e.z1 == static_cast<float>(c.z1)) return &e;
        }
    return nullptr;
}
inline bool InWall(const RtLampProxy::Lot& lot, const Light& l) {
    for (const auto* const stories : {&lot.stories, &lot.basements})
        for (const auto& s : *stories)
            for (const auto& e : s.edges)
                if ((e.open || e.kind) && InCell(e, l)) return true;
    return false;
}

inline Closed CellOf(int story, const RtLampProxy::Edge& e) { return {story, static_cast<int>(e.x0), static_cast<int>(e.z0), static_cast<int>(e.x1), static_cast<int>(e.z1)}; }
// The opening a light that is in no wall stands before, as a bay's does: one that is open now, and has no light of its own. False: none, it hangs in the air
inline bool BayOf(const RtLampProxy::Lot& lot, const std::vector<Closed>& closed, const std::vector<Light>& lights, const Light& l, Closed& cell) {
    if (!l.sized) return false;
    const float* side = std::fabs(l.pane.a1[1]) < std::fabs(l.pane.a2[1]) ? l.pane.a1 : l.pane.a2;
    for (const auto* const stories : {&lot.stories, &lot.basements})
        for (const auto& s : *stories)
            for (const auto& e : s.edges) {
                if (!e.open || e.kind == RtLampProxy::kArchCut || !InCell(e, l, kBayNear)) continue;
                const float dx = e.x1 - e.x0, dz = e.z1 - e.z0, len = std::sqrt(dx * dx + dz * dz);
                cell = CellOf(s.story, e);
                if (std::fabs(side[0] * dx + side[2] * dz) > 0.9f * len && std::find(closed.begin(), closed.end(), cell) == closed.end() &&
                    std::none_of(lights.begin(), lights.end(), [&](const Light& o) { return InCell(e, o); })) return true;
            }
    return false;
}

// What stands now is what belongs there
inline void Rest(State& s, const RtLampProxy::Lot& lot, const std::vector<Light>& lights) {
    s.settled = lights, s.loose.clear(), s.dark.clear(), s.bays.clear();
    Closed cell;
    for (const Light& l : lights)
        if (!InWall(lot, l) && BayOf(lot, {}, lights, l, cell)) s.bays.push_back({cell, l});
    for (const auto* const stories : {&lot.stories, &lot.basements})
        for (const auto& st : *stories)
            for (const auto& e : st.edges)
                if (e.open && e.kind != RtLampProxy::kArchCut && std::none_of(lights.begin(), lights.end(), [&](const Light& l) { return InCell(e, l); }) &&
                    std::none_of(s.bays.begin(), s.bays.end(), [&](const State::Bay& b) { return b.cell == CellOf(st.story, e); }))
                    s.dark.push_back(CellOf(st.story, e));
}
// Whether a light hangs off every wall that did not at rest: a window was taken from the catalogue, or one is moved that has no hole to tell of it. lights: by id
inline bool NewInAir(const State& s, const RtLampProxy::Lot& lot, const std::vector<Light>& lights) {
    size_t k = 0;
    return std::any_of(lights.begin(), lights.end(), [&](const Light& l) {
        while (k < s.settled.size() && s.settled[k].id < l.id) k++;
        return !(k < s.settled.size() && s.settled[k] == l) && !InWall(lot, l);
    });
}
// lights: every window light of the lot now, by id. moving: something is being moved, or was a moment ago
inline Plan Step(State& s, const RtLampProxy::Lot& lot, const std::vector<Closed>& closed, const std::vector<Light>& lights, bool moving, uint64_t now) {
    std::vector<State::Held> held; // the lights now, and those of the last look that are missing for a moment; both lists run by id
    held.reserve(lights.size() + 4);
    size_t j = 0;
    const auto missing = [&](const State::Held& h) {
        if (h.missed < kMissed) held.push_back({h.light, h.missed + 1});
    };
    for (const Light& l : lights) {
        while (j < s.last.size() && s.last[j].light.id < l.id) missing(s.last[j++]);
        const bool known = j < s.last.size() && s.last[j].light.id == l.id;
        if (!known || !(s.last[j].light == l)) s.places.push_back(l);
        if (known && !(s.last[j].light == l)) s.moved = now;
        j += known;
        held.push_back({l, 0});
    }
    while (j < s.last.size()) missing(s.last[j++]);
    s.last = std::move(held);
    if (s.places.size() > 4096) s.places.erase(s.places.begin(), s.places.end() - 2048);
    if (!moving) { // (at rest what is missing is gone)
        std::erase_if(s.last, [](const State::Held& h) { return h.missed != 0; });
        Rest(s, lot, lights);
    }
    std::erase_if(s.bays, [&](const State::Bay& b) { return std::none_of(s.last.begin(), s.last.end(), [&](const State::Held& h) { return h.light == b.light; }); });

    Plan plan;
    for (const Closed& c : closed) {
        const RtLampProxy::Edge* const e = EdgeAt(lot, c);
        if (!e || (!e->open && !e->kind)) continue; // (out of the lot already)
        const auto in = [&](const Light& l) { return InCell(*e, l); };
        // (one that no light was ever seen in may have been passed between two frames)
        if (std::none_of(s.last.begin(), s.last.end(), [&](const State::Held& h) { return in(h.light); }) &&
            std::none_of(s.bays.begin(), s.bays.end(), [&](const State::Bay& b) { return b.cell == c; }) &&
            (std::find(s.dark.begin(), s.dark.end(), c) == s.dark.end() || std::any_of(s.places.begin(), s.places.end(), in))) plan.gone.push_back(c);
    }
    std::vector<State::Loose> loose;
    size_t k = 0;
    for (const State::Held& h : s.last) {
        const Light& l = h.light;
        while (k < s.settled.size() && s.settled[k].id < l.id) k++;
        const bool stood = k < s.settled.size() && s.settled[k].id == l.id;
        Closed cell;
        const bool same = stood && s.settled[k] == l, bay = !same && std::any_of(s.bays.begin(), s.bays.end(), [&](const State::Bay& b) { return b.light == l; });
        if (!same && !bay && !InWall(lot, l)) {
            if (BayOf(lot, closed, lights, l, cell)) {
                s.bays.push_back({cell, l}), plan.panes.push_back(l.pane);
                continue;
            }
            const auto was = std::find_if(s.loose.begin(), s.loose.end(), [&](const State::Loose& o) { return o.id == l.id; });
            loose.push_back({l.id, l.pane, was != s.loose.end() && was->at == l.pane ? was->since : now});
            if (now - loose.back().since < (stood ? kHeldMs : kPlacedMs)) continue;
        }
        if (l.sized) plan.panes.push_back(l.pane);
    }
    s.loose = std::move(loose);
    return plan;
}
inline void Apply(RtLampProxy::Lot& lot, const Plan& plan) {
    for (const Closed& c : plan.gone)
        if (RtLampProxy::Edge* const e = EdgeAt(lot, c)) e->open = false, e->glazed = 0, e->kind = 0, e->o = {};
    lot.panes = plan.panes;
}

} // namespace WindowFollow
