#pragma once
// Real-time outdoor lamps: how much of a relight goes in one frame (docs/features/night-lighting/rt-outdoor-lamps.md). The
// order of the maps of a lamp edit, their budget, and the GPU time a map will take. No game access (tools/relight_budget_test).
#include <algorithm>
#include <cstdint>

namespace RelightBudget {

constexpr double kFrameCpuMs = 2.0;      // a frame's relight work stops starting maps past this (the rest next frame)
constexpr double kEditFrameCpuMs = 8.0;  // (GPU room lamps) the maps of a lamp edit taken: relit in one frame up to this
constexpr double kFrameGpuMs = 6.0;      // ... or past this much GPU time as estimated (GpuTime)
constexpr double kEditFrameGpuMs = 10.0; // the same for the maps of a lamp edit not shown there yet, with no lamp dragged
constexpr double kMsPerUnit = 2.0e-6;    // a unit: texel x lamp (outdoor: 7 exact, 1 dragged; physical: 7); about 2 ns of GPU each, tools/rt_lamps_test
constexpr uint64_t kUrgentLateMs = 250;  // an edit's map that waited this long goes before the others: a lamp that changes every
                                         // frame (a slider, a flicker) would leave the last maps of the order out for as long

// ---- the order of a frame's maps (lower first) ----
// The maps of an edit not shown there yet: those that waited too long, then the story on show, its floor first, then the other
// stories'; then the maps that hold a lamp of an edit; then the rest
inline int Rank(bool urgent, bool edited, uint64_t waitedMs, bool shownStory, bool floor) {
    if (!urgent) return edited ? 5 : 6;
    if (waitedMs >= kUrgentLateMs) return 0;
    return (shownStory ? 1 : 3) + (floor ? 0 : 1);
}

// ---- whether a map goes this frame ----
struct Ask {
    bool first = false;           // no map relit this frame yet: always goes, so every map gets its turn
    bool urgent = false;          // of a lamp edit not shown there yet
    bool edited = false;          // holds a lamp of an edit, or its kept rooms changed
    bool dragged = false;         // urgent, of the story of the lamp being dragged: past every budget, the light follows the cursor
    bool ownLampsChanged = false; // its own lamps changed during an edit: past the CPU budget
    double cpuMs = 0;             // the frame's relight work so far
    double plannedMs = 0;         // the GPU time of the maps that went this frame, as estimated
    double estMs = 0;             // this map's
};
inline bool CpuFits(const Ask& a) { return a.cpuMs <= (a.urgent || a.edited ? kEditFrameCpuMs : kFrameCpuMs); }
inline bool Goes(const Ask& a) {
    if (a.first || (a.urgent && a.dragged)) return true;
    return (CpuFits(a) || a.ownLampsChanged) && a.plannedMs + a.estMs <= (a.urgent ? kEditFrameGpuMs : kFrameGpuMs);
}

// ---- the GPU time of a map's relight ----
// Its last timed relights' ms for each unit, times the units of this one: a relight of one changed room and one of all its rooms
// differ by the rooms' count, and the time of the first said nothing of the second
struct GpuTime {
    double ms = 0, units = 0; // means over its timed relights, the last weighs half (0: not timed yet)
    double Est(double now, double msPerUnit) const { return now * (ms > 0.0 && units > 0.0 ? ms / units : msPerUnit); }
    // (one sample counts at most 4 times what was expected: a timestamp pair also spans whatever else the GPU did meanwhile)
    void Add(double sampleMs, double sampleUnits) {
        if (!(sampleMs > 0.0) || !(sampleUnits > 0.0)) return;
        if (ms > 0.0 && units > 0.0) {
            sampleMs = std::min(sampleMs, 4.0 * Est(sampleUnits, 0.0));
            ms = 0.5 * (ms + sampleMs), units = 0.5 * (units + sampleUnits);
        } else
            ms = sampleMs, units = sampleUnits;
    }
};
// The ms for a unit of a map not timed yet: this device's mean over the timed relights, within 1/8 to 8 times kMsPerUnit
struct DeviceRate {
    double msPerUnit = kMsPerUnit;
    void Add(double ms, double units) {
        if (!(ms > 0.0) || !(units > 0.0)) return;
        msPerUnit += 0.1 * (std::clamp(ms / units, kMsPerUnit / 8.0, kMsPerUnit * 8.0) - msPerUnit);
    }
};

} // namespace RelightBudget
