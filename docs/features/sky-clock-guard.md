# Sky Clock Guard

A game fix for night at midday: after wall or floor edits in Build mode the sky could turn to night for up to a minute
while the game clock still said 10:42. With the fix the sky keeps the hour it read last until its clock comes back.
A sky whose clock reads normally is the game's, byte for byte. Build and Buy mode's day/night button works as in the game.

## Status

| | |
|---|---|
| Availability | Released in 5.0.0 |
| Default | Always on; no menu row |
| Menu | None |
| Configuration | None |
| Source | [`features/sky_clock_guard.{h,cpp}`](../../features/sky_clock_guard.cpp) |

## The problem

The sky (Steam 1.67.2) reads the game clock in seven places: `0x00C117F4`, `0x00C1199D` (sun and moon, `0x00C11970`),
`0x00C11B61` (the light manager's hour `lightMgr+0xB4`), `0x00C122A7`, `0x00C130C8` (smooth night `sky+0x780`),
`0x00C1503D` (the day / night branch of the light, `0x00C15062`) and `0x00C152B2`. Each is
`call 0x006FAD00; test eax,eax; je <hour 0>; mov ecx,eax; call 0x006E8910; fmul [1/3600]`: `0x006FAD00` returns the
sky's scene `*(*(sky+0x30)+0x1C)` (or 0), `0x006E8910` its clock in seconds (`fld [scene+0x370]`). No scene means
hour 0.

Logs of three sessions show that read giving 00:00 during Build mode edits ("Lot geometry key ... wall tops or floor
edits" lines just before), for 36 to 56 s, while the game hour stood still (10:42):

- `[SunShadows] Day/night flip (00:00)` in, then `Day/night flip (10:42)` out: the branch read 0, then the real hour.
- The flip out reports night level 1.00: the smooth night, updated every frame from the same read, had run to full
  night, so the clock read 0 the whole time, not for one pass.
- The light manager's hour read 10:42 at the flip in (it is written later in the frame, `0x00C11B7D`).
- While the game is paused the keyframe pass `0x00C14860` (sun, moon, colours, branch) runs only for probe captures
  (`0x00C15D9F`: sim step > 0 or byte `0x01183F70`), so one bad pass also stays on screen until the next one.

Which of the two (no scene, or a scene whose clock is 0) the game gave there is not known; the fix covers both. The logs also
fit the day/night button, below, pressed in Build mode.

**The day/night button.** The clock the sky is sent comes from `0x00C5F930` (thiscall, the WorldManager): its seconds are at
`+0x124`. In Build mode (view `+0x154` = 0xC9), Buy mode (0xCA) and view 0xCC, with the button on (`+0x15C` = 501, else 500), it
gives 0 seconds from 6:00 to 18:00 and 43200 (noon) the rest of the day. So the button's night is a clock of exactly 0 at midday:
the very read this fix holds back. Until 5.0.0-beta.4 it did, and the button showed night only after two minutes.

## How Apex Radiance solves it

1. At start-up the pattern `E8 ?? ?? ?? ?? 85 C0 74 ?? 8B C8 E8 ?? ?? ?? ?? D8 0D` is searched in the whole
   executable. A match counts when its first call lands on `0x006FAD00`'s bytes and its second on `0x006E8910`'s.
   Exactly seven must count; otherwise the fix stays off and logs it.
2. The seven calls to `0x006FAD00` go to Apex, which calls the game's getter, then reads the clock:
   - a clock other than 0: the game's scene is returned and the clock remembered for that sky;
   - 0 while the day/night button is on: the game's scene, at once. It stays so until a clock other than 0 comes back, as the
     button goes off a frame before the sky's clock follows;
   - any other 0, or no scene, right after the same sky read a clock at least 30 minutes from midnight (00:30 to 23:30): Apex
     returns a stand-in whose `+0x370` holds that last clock, so every reader (sun, branch, smooth night, the light
     manager's hour and so Night Lighting's and Sun Shadows' readers of it) sees the same hour. A hold lasts at most
     120 s (the glitch lasted 36 to 56 s); then the game's 0 stands until a clock comes back, so a sky left without a
     scene (main menu, CAS) is not held at the old hour;
   - anything else (a real midnight, a sky with no clock yet, as at world load): the game's read.
3. The button's two fields are read from the game's own test of them (one pattern, which must be found exactly once). A game build
   without it keeps the whole fix off: a guard that cannot tell the button would block it.
4. The game's scene is never written.

The decision is `SkyClockGuard::Guard::Read` (header only), checked offline by `tools/sky_clock_guard_test`.

## Settings

None.

## Compatibility and interactions

- [Sun Shadows](sun-shadows.md): the low-sun handover and the flip log read the branch's hour; they now see the kept
  hour, so no flip is logged for the glitch.
- [Night Lighting](night-lighting/README.md): the Build mode sun times gate (`night_level.h`) reads `lightMgr+0xB4`,
  which now keeps the hour too.
- Captures (`sky+0x884` > 0) skip the clock read at `0x00C1199D` as before.

## What did not work

- Holding every 00:00 read away from midnight (5.0.0-beta.1 to beta.4): it held the day/night button's night as well.

## Limitations

- A clock set to exactly 00:00 by a mod or cheat while the game is paused keeps the hour before it until the clock
  runs. The clock moves off 0 at its first tick.
- The guard state assumes one thread reads the sky's clock; a second thread is logged once (see below).
- The source of the 0 is not found; the fix holds the hour instead of removing the cause.
- EA app 1.69 and retail: the pattern is not checked yet; a build without exactly seven reads, or without
  the button's test, keeps the fix off.

## Technical reference

- Log: `[SkyClockGuard] On: the sky's 7 clock reads (0x... .. 0x...) ...`; once per hold (first eight)
  `[SkyClockGuard] The sky's clock read 00:00 (scene 0x... / no scene, thread N) right after hh:mm: that hour is kept`
  and `[SkyClockGuard] The sky's clock is back after N s` (or `still reads 00:00: hold ended after N s` at 120 s).
  `[SkyClockGuard] The sky's clock is read on thread N as well as M` (warning, once) if a second thread reads it.
- Installed in `InitBody` after the floor draw guard (`apex_main.cpp`), with `MemPatch::WriteCodeBatchSuspended`.

## See also

- [Validation](../validation/sky-clock-guard.md)
