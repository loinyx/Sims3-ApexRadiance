// Offline check of relight_budget.h: the order of a lamp edit's maps, the frame's budget, the GPU time estimate, and rounds of
// synthetic maps run through them (their GPU times are made up, not measured in game).
#include "features/relight_budget.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>
using namespace RelightBudget;
static int g_failed = 0, g_checks = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok) g_failed++, std::printf("FAILED: %s\n", what);
}
struct M {
    int story;
    bool floor;
    double ms; // what it takes
    bool dirty = true;
    int shownAt = -1;
    uint64_t since = 0;
    int longest = 0, dirtyFor = 0;
};
// One frame as RtOutdoorLamps' loop does it (every map urgent): its GPU ms
static double Step(std::vector<M>& maps, int frame, uint64_t now, int shown, int drag, size_t& rr, bool old) {
    std::vector<M*> order;
    for (size_t i = 0; i < maps.size(); i++) order.push_back(&maps[(rr + i) % maps.size()]);
    std::stable_sort(order.begin(), order.end(), [&](M* a, M* b) {
        const auto r = [&](M* m) { return old ? (m->floor ? 0 : 1) : Rank(m->dirty, false, now - m->since, m->story == shown, m->floor); };
        return r(a) < r(b);
    });
    double planned = 0;
    int relit = 0;
    for (M* m : order) {
        if (!m->dirty) continue;
        Ask a;
        a.first = !relit, a.urgent = true, a.dragged = old ? drag < 0 || m->story == drag : drag >= 0 && m->story == drag, a.plannedMs = planned, a.estMs = m->ms;
        if (!Goes(a)) continue;
        planned += m->ms, relit++, m->dirty = false, m->shownAt = frame;
    }
    rr += relit;
    return planned;
}
int main() {
    // the order
    Check(Rank(true, false, 0, true, true) < Rank(true, false, 0, true, false), "the floor of the story on show first");
    Check(Rank(true, false, 0, true, false) < Rank(true, false, 0, false, true), "its walls before another story's floor");
    Check(Rank(true, false, 0, false, false) < Rank(false, true, 0, true, true), "an edit's maps before maps that hold its lamp");
    Check(Rank(false, true, 0, false, false) < Rank(false, false, 9999, true, true), "those before the rest");
    Check(Rank(true, false, kUrgentLateMs, false, false) < Rank(true, false, kUrgentLateMs - 1, true, true), "a map that waited too long first");
    // the budget
    Ask a;
    a.first = true, a.estMs = 500, a.cpuMs = 99;
    Check(Goes(a), "the first map always goes");
    a = {}, a.urgent = true, a.plannedMs = 9, a.estMs = 1;
    Check(Goes(a), "an edit's map up to its budget");
    a.estMs = 1.1;
    Check(!Goes(a), "not past it");
    a.dragged = true, a.plannedMs = 500, a.cpuMs = 99;
    Check(Goes(a), "a dragged lamp's story past every budget");
    a.urgent = false;
    Check(!Goes(a), "its other maps are not");
    a = {}, a.plannedMs = 5, a.estMs = 1.1, a.edited = true;
    Check(!Goes(a), "a map not of the edit: the frame's own GPU budget");
    a.estMs = 1, a.cpuMs = 7;
    Check(Goes(a), "a map that holds an edit's lamp: the edit's CPU budget");
    a.edited = false;
    Check(!Goes(a), "the rest: the frame's");
    a.ownLampsChanged = true;
    Check(Goes(a), "its own lamps changed: past the CPU budget");
    a.plannedMs = 6;
    Check(!Goes(a), "within the GPU's");
    // the estimate
    GpuTime g;
    Check(std::fabs(g.Est(1e6, kMsPerUnit) - 2.0) < 1e-9, "not timed: the units at the device's rate");
    g.Add(0.5, 1e5);
    Check(std::fabs(g.Est(13e5, kMsPerUnit) - 6.5) < 1e-9, "one room timed, 13 rooms to draw: 13 times as long");
    g.Add(6.5, 13e5);
    Check(std::fabs(g.Est(1e5, kMsPerUnit) - 0.5) < 1e-9, "and one room again as before");
    GpuTime h;
    h.Add(1, 1e5), h.Add(100, 1e5);
    Check(std::fabs(h.Est(1e5, 0) - 2.5) < 1e-9, "one sample of 100 times the time counts as 4 times");
    h = {}, h.Add(0, 5), h.Add(5, 0);
    Check(h.ms == 0 && h.units == 0, "an empty sample is left out");
    DeviceRate r;
    for (int i = 0; i < 100; i++) r.Add(1.0, 1.0);
    Check(r.msPerUnit <= kMsPerUnit * 8.0 && r.msPerUnit > kMsPerUnit * 7.9, "the device's rate stays within its bounds");
    // a switch: 12 maps of 3 stories, 70 ms in all
    for (const bool old : {true, false}) {
        std::vector<M> maps;
        for (int s = 0; s < 3; s++)
            for (int m = 0; m < 4; m++) maps.push_back({s, m == 1, m == 1 ? 9.0 : 4.0 + m});
        size_t rr = 5;
        double worst = 0;
        int f = 0;
        for (; f < 100 && std::any_of(maps.begin(), maps.end(), [](const M& m) { return m.dirty; }); f++) worst = std::max(worst, Step(maps, f, f * 20, 1, -1, rr, old));
        int own = 0;
        for (const M& m : maps)
            if (m.story == 1) own = std::max(own, m.shownAt);
        std::printf("a switch, %s: longest frame %.0f ms of relight, all maps after %d frames, the story on show after %d\n", old ? "before" : "now", worst, f, own + 1);
        if (!old) Check(worst <= kEditFrameGpuMs && f <= 12 && maps[5].shownAt == 0, "spread within the budget, the shown floor at once");
        else Check(f == 1 && worst > 60, "(before: all in one frame)");
    }
    // a lamp that changes at every frame: no map is left out for long
    {
        std::vector<M> maps;
        for (int s = 0; s < 3; s++)
            for (int m = 0; m < 4; m++) maps.push_back({s, m == 1, 9.0});
        size_t rr = 0;
        int worst = 0;
        for (int f = 0; f < 2000; f++) {
            for (M& m : maps) {
                if (!m.dirty) m.dirty = true, m.since = f * 20;
            }
            Step(maps, f, f * 20, 1, -1, rr, false);
            if (f > 100)
                for (const M& m : maps) worst = std::max(worst, f - m.shownAt);
        }
        std::printf("a lamp that changes every frame: a map shows a state at most %d frames old\n", worst);
        Check(worst <= static_cast<int>(kUrgentLateMs / 20 + maps.size() + 2), "every map gets its turn");
    }
    // a drag: the lamp's story in the frame
    {
        std::vector<M> maps;
        for (int s = 0; s < 3; s++)
            for (int m = 0; m < 4; m++) maps.push_back({s, m == 1, 9.0});
        size_t rr = 0;
        Step(maps, 0, 0, 1, 1, rr, false);
        bool all = true, none = true;
        for (const M& m : maps) (m.story == 1 ? all : none) &= (m.shownAt == 0) == (m.story == 1);
        Check(all && none, "a drag: all maps of its story at once, the others' later");
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
