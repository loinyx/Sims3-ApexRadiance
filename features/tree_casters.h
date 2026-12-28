#pragma once
// Tree shadows on plants: which trees Apex adds to the sun shadow pass (sun_shadows.cpp TreeShadowDraw;
// tools/tree_casters_test/check.cpp checks it). A tree draws its shadow geometry for sub-item 0 only, so each added tree
// is drawn from Apex's own record {drawable, 0} (the game rebuilds its records every frame). Added:
// - the sun list's trees it holds at another sub-item only: the sun's gather culls by position, so this set holds still
//   while the camera moves;
// - the camera list's sub-item-0 trees the sun list does not hold at sub-item 0;
// - for kHoldPasses passes after either, a tree still in one of this pass's lists at any sub-item (but not the sun's at
//   sub-item 0), so a camera LOD change does not drop its shadow for a frame. A tree in neither list drops at once (a step
//   out of view keeps it only when the sun list still holds it, and then the first rule adds it anyway); one held at
//   another camera sub-item past kHoldPasses drops then.
// A tree the sun list holds at sub-item 0 is the game's and is never added; shrubs and cover (+0x537 set) never are; a
// drawable in neither list is never emitted (it may have been freed) and leaves the history.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TreeCasters {

inline constexpr uint32_t kHoldPasses = 30;

struct Entry {
    uintptr_t drawable;
    uint32_t subItem;
    bool tree; // +0x537 == 0 (not a shrub or cover model)
};
struct Counts {
    size_t held = 0, sunLod = 0, camera = 0, inCamera = 0, kept = 0;
    size_t Added() const { return sunLod + camera + kept; }
};
using History = std::unordered_map<uintptr_t, uint32_t>; // drawable -> the last pass it was added by the sun or camera rule

inline Counts Select(const std::vector<Entry>& sun, const std::vector<Entry>& camera, History& history, uint32_t pass, std::vector<uintptr_t>& out) {
    enum : uint8_t { kAlive = 1, kHeld = 2, kAdded = 4 };
    Counts c;
    out.clear();
    // every list tree once with its flags, sorted by drawable; kept between calls so a pass allocates nothing (render thread)
    static thread_local std::vector<std::pair<uintptr_t, uint8_t>> seen;
    seen.clear();
    for (const Entry& e : sun)
        if (e.tree) seen.emplace_back(e.drawable, static_cast<uint8_t>(e.subItem == 0 ? kAlive | kHeld : kAlive));
    for (const Entry& e : camera)
        if (e.tree) {
            seen.emplace_back(e.drawable, uint8_t{kAlive});
            if (e.subItem == 0) ++c.inCamera;
        }
    std::sort(seen.begin(), seen.end());
    size_t n = 0;
    for (size_t i = 0; i < seen.size(); ++i)
        if (n && seen[n - 1].first == seen[i].first) seen[n - 1].second |= seen[i].second;
        else seen[n++] = seen[i];
    seen.resize(n);
    for (const auto& s : seen) c.held += (s.second & kHeld) != 0;
    const auto find = [&](uintptr_t d) -> uint8_t* {
        const auto it = std::lower_bound(seen.begin(), seen.end(), std::pair<uintptr_t, uint8_t>(d, uint8_t{0}));
        return it != seen.end() && it->first == d ? &it->second : nullptr;
    };
    const auto add = [&](uintptr_t d, size_t& count) {
        uint8_t& f = *find(d); // d comes from a list
        if (f & (kHeld | kAdded)) return;
        f |= kAdded, history[d] = pass, out.push_back(d), ++count;
    };
    for (const Entry& e : sun)
        if (e.tree && e.subItem != 0) add(e.drawable, c.sunLod);
    for (const Entry& e : camera)
        if (e.tree && e.subItem == 0) add(e.drawable, c.camera);
    for (auto it = history.begin(); it != history.end();) {
        const uint8_t* s = find(it->first);
        const uint8_t f = s ? *s : 0;
        if (f & kAdded) {
            ++it;
        } else if ((f & kAlive) && !(f & kHeld) && pass - it->second <= kHoldPasses) {
            out.push_back(it->first), ++c.kept, ++it;
        } else {
            it = history.erase(it);
        }
    }
    return c;
}

} // namespace TreeCasters
