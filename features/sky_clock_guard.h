#pragma once
// Game fix: the sky never reads a midday clock as midnight (docs/features/sky-clock-guard.md).
//
// The sky reads the game clock in seven places (Steam 1.67.2: 0x00C117F4, 0x00C1199D, 0x00C11B61, 0x00C122A7,
// 0x00C130C8, 0x00C1503D, 0x00C152B2), each as "call 0x006FAD00 (the sky's scene, *(*(sky+0x30)+0x1C), or 0);
// test eax,eax; je <hour 0>; mov ecx,eax; call 0x006E8910 (fld [scene+0x370], seconds); fmul [1/3600]". The sun and
// moon (0x00C11970), the day / night branch of the light (0x00C15062), the smooth night (0x00C130B0), the light
// manager's hour lightMgr+0xB4 (0x00C11B7D) and the colours all come from it. After wall or floor edits in Build mode
// that read gave 0 (no scene, or a scene at 0 s) for 36 to 56 s while the game hour stood still (10:42): the sky took
// its night branch at midday, the smooth night ran to full night (Sun Shadows logs "Day/night flip (00:00)" in, then
// "(10:42)" out with night level 1.00). While paused the keyframe pass (0x00C14860) runs only on probe captures, so one
// bad pass also stays on screen.
//
// Build and Buy mode's day/night button is a 0 the player asks for: from 6:00 to 18:00 the clock the sky is sent (0x00C5F930)
// is 0 seconds while the button is on. That one is never kept back (Guard::Read, asked).
//
// Fix: the seven calls to 0x006FAD00 go to Apex. A clock of exactly 0 (or no scene) right after the same sky read a
// clock at least kNearMidnight from midnight keeps that last clock (a stand-in scene whose +0x370 holds it), until a
// clock other than 0 comes back or kMaxHoldMs pass (then the game's 0 until a clock comes back, so a sky left without
// a scene in the menus or CAS is not held). Every other read returns the game's scene untouched. Always on, no menu row.
#include <cmath>
#include <cstdint>

namespace SkyClockGuard {

inline constexpr float kDaySeconds = 86400.0f;
inline constexpr float kNearMidnight = 1800.0f; // a real midnight passes 0 with the last clock within half an hour of it
inline constexpr unsigned long long kMaxHoldMs = 120000; // the Build mode glitch lasted 36 to 56 s

// The seconds the sky should read; one per sky (the sky thread only)
struct Guard {
    uintptr_t sky = 0;
    bool have = false;
    float last = 0.0f; // the last clock other than 0 this sky read
    bool holding = false;
    unsigned long long since = 0; // nowMs when the hold began
    bool night = false; // the 0 is the day/night button's; it stays so until a clock comes back (the button goes off a frame earlier)
    // sceneOk: the game found the sky's scene; secs: its clock (seconds); nowMs: a millisecond tick. True when `out` is
    // the kept clock in place of the game's 0; false: the game's read stands (out = secs, or 0 with no scene)
    // asked: Build or Buy mode's day/night button is on
    bool Read(uintptr_t skyAddr, bool sceneOk, float secs, unsigned long long nowMs, bool asked, float& out) {
        if (skyAddr != sky) sky = skyAddr, have = false, holding = false, night = false;
        if (asked) night = true;
        if (sceneOk && secs != 0.0f) {
            if (std::isfinite(secs)) have = true, last = secs;
            holding = false, night = asked;
            out = secs;
            return false;
        }
        if (sceneOk && night) {
            holding = false;
            out = 0.0f;
            return false;
        }
        if (have && last >= kNearMidnight && last <= kDaySeconds - kNearMidnight) {
            if (!holding) holding = true, since = nowMs;
            if (nowMs - since <= kMaxHoldMs) {
                out = last;
                return true;
            }
            have = false, holding = false; // held too long: not the glitch
        }
        out = 0.0f;
        return false;
    }
};

// After GameAddr::Resolve (game code readable). Once per process; logs the result.
void Install();

} // namespace SkyClockGuard
