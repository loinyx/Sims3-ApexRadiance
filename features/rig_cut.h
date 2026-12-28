#pragma once
// The rig per-light test's luminance cut for a lamp lit through a roofed room's openings (object_light_bridge.cpp KeepOverCut).
// FUN_006bb270 drops a record whose luminance is under its cut ("comiss cut, rec[10]; ja drop", 0x006BB2CB); a lamp through
// an opening has the per-pixel lamps' law as its record, which outdoor objects take with no cut, so a record with at least
// one 8-bit level of light is raised to the cut (kept, last in the rank, its colour untouched). POD, no game reads: the
// offline harness (tools/roofed_openings_test) tests it directly.
#include <cmath>

namespace RigCut {

constexpr float kMinLuma = 1.0f / 255.0f;

// The luminance the record is tested with: `luma` itself, or `cut` when the law's light is visible but under the cut
inline float KeptLuma(float luma, float cut) {
    if (!(luma >= kMinLuma) || !(cut > 0.0f && cut < 1.0f) || luma >= cut) return luma;
    return cut;
}
// The game's test on that luminance: kept unless the cut is above it
inline bool GameKeeps(float luma, float cut) { return !(cut > luma); }
// Smooth lamp light on Sims (ObjectLightBridge ClassColour): a record under the cut is kept as KeptLuma keeps it, its colour
// rec[4..6] scaled by luma / cut, so the lamp's light on the Sim grows from 0 (luma^2 / cut) and meets the game's own value
// at the cut: no step as the Sim walks up to the lamp. rec[10] = luminance. False (rec unchanged) where KeptLuma keeps luma, and for NaN.
// rec[10] becomes cut + 1e-4 x luma, not cut alone: the rig's slot sort (compare 0x006B8807 reads +0x28) still ranks the kept
// lamps by their own luminance, so with the slots full the brighter one keeps its slot.
inline bool SmoothUnderCut(float* rec, float cut) {
    const float kept = KeptLuma(rec[10], cut);
    if (!(kept > rec[10])) return false; // (also NaN)
    const float k = rec[10] / cut;
    for (int c = 4; c < 7; c++) rec[c] *= k;
    rec[10] = kept + 1e-4f * rec[10];
    return true;
}

} // namespace RigCut
