// Tree shadows on plants' caster selection (features/tree_casters.h), offline: a tree the sun list holds at sub-item 0 is
// never added; one it holds at another sub-item is added once; the camera's sub-item-0 trees the sun list lacks are added;
// shrubs and cover never are; a tree that leaves the camera's sub-item 0 stays kHoldPasses passes while a list still holds
// it, then drops; a drawable in neither list is never emitted and leaves the history; empty lists add nothing.
// Part of Apex Radiance. Credits: @loinyx
#include "tree_casters.h"
#include <algorithm>
#include <cstdio>

int main() {
    using namespace TreeCasters;
    int checks = 0, fails = 0;
    const auto check = [&](bool ok, const char* text) {
        ++checks;
        if (!ok) ++fails, std::printf("FAIL: %s\n", text);
    };
    const auto has = [](const std::vector<uintptr_t>& v, uintptr_t d) { return std::count(v.begin(), v.end(), d); };
    std::vector<uintptr_t> out;
    {
        History h;
        const Counts c = Select({}, {}, h, 1, out);
        check(out.empty() && h.empty() && c.Added() == 0, "empty lists: nothing added");
    }
    {
        History h;
        // A held at sub-item 0 (also in the camera), B at sub-item 1 only, C at sub-items 0 and 1, S a shrub at 1, D camera only
        const std::vector<Entry> sun{{0xA, 0, true}, {0xB, 1, true}, {0xB, 2, true}, {0xC, 1, true}, {0xC, 0, true}, {0x5, 1, false}};
        const std::vector<Entry> cam{{0xA, 0, true}, {0xB, 0, true}, {0xD, 0, true}, {0xE, 0, false}};
        const Counts c = Select(sun, cam, h, 1, out);
        check(!has(out, 0xA) && !has(out, 0xC), "a tree the sun list holds at sub-item 0 is never added");
        check(has(out, 0xB) == 1, "a tree the sun list holds at sub-item 1 only is added once (also in the camera)");
        check(has(out, 0xD) == 1, "the camera's sub-item-0 tree the sun list lacks is added");
        check(!has(out, 0x5) && !has(out, 0xE), "shrubs and cover are never added");
        check(c.held == 2 && c.sunLod == 1 && c.camera == 1 && c.kept == 0 && c.inCamera == 3 && out.size() == 2, "counts");
    }
    {
        History h;
        const std::vector<Entry> sun{{0xA, 0, true}};
        Select(sun, {{0xD, 0, true}}, h, 100, out);
        check(has(out, 0xD) == 1, "pass 100: D from the camera");
        // D drops to the camera's billboard: kept while alive, for kHoldPasses passes
        for (uint32_t p = 101; p <= 100 + kHoldPasses; p++) {
            const Counts c = Select(sun, {{0xD, 1, true}}, h, p, out);
            if (!has(out, 0xD) || c.kept != 1) {
                check(false, "D kept within the hold");
                break;
            }
        }
        Select(sun, {{0xD, 1, true}}, h, 101 + kHoldPasses, out);
        check(!has(out, 0xD) && !h.contains(0xD), "D dropped after the hold");
        // back at sub-item 0, then gone from both lists: never emitted, history cleared
        Select(sun, {{0xD, 0, true}}, h, 200, out);
        Select(sun, {}, h, 201, out);
        check(!has(out, 0xD) && !h.contains(0xD), "a drawable in neither list is never emitted");
        // the game takes D at sub-item 0: not added, history cleared
        Select(sun, {{0xD, 0, true}}, h, 300, out);
        Select({{0xD, 0, true}}, {{0xD, 0, true}}, h, 301, out);
        check(!has(out, 0xD) && !h.contains(0xD), "a tree the game holds at sub-item 0 leaves the hold");
        // only the sun list holds D (out of view, sub-item 2): added by the sun rule every pass, no hold needed
        for (uint32_t p = 400; p < 400 + 3 * kHoldPasses; p++) Select({{0xD, 2, true}}, {}, h, p, out);
        check(has(out, 0xD) == 1, "a tree the sun list holds at shadow LOD stays added while the camera moves away");
        // the hold never outlives a pass counter wrap badly: last pass near the top, now wrapped
        History w{{0xF, 0xFFFFFFF0u}};
        Select({}, {{0xF, 1, true}}, w, 5, out);
        check(has(out, 0xF) == 1, "the hold counts across the pass counter's wrap");
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
