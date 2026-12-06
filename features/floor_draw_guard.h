#pragma once
// Game fix: a lot floor no longer draws pieces the game has already freed (docs/features/floor-draw-guard.md).
//
// A level floor object (vtable 0x01062680, Steam 1.67.2) keeps its pieces (0x80-byte records: +0x68 stride, +0x6C
// vertex declaration, +0x70 vertex buffer, +0x78 triangle count) in two hash maps (+0x27C / +0x280 and +0x29C /
// +0x2A0) and a draw list of pointers to them at +0x2E0 (vector), made from both. Its draw (vtable slot 6, 0x00A851F0)
// takes list[index] and hands it to the pass callback 0x00A84D00, which sets the declaration and draws. When the lot
// rebuilds its floors, 0x00A89CB0 (only call 0x00A9EE66) releases and deletes every piece of the first map and makes
// new ones, but leaves the draw list as it was: only vtable
// slot 18 (0x00A8AAF0 -> 0x00A8A490) remakes it. A draw in between reads freed memory: an access violation at
// 0x0060EFB8 (declaration pointer 1) or inside d3d9 (a garbage declaration).
//
// Root cause: the call at 0x00A9EE66 goes to Apex, which runs the game's function and then points every slot of the
// draw list (up to its capacity) at an empty piece (triangle count 0, which the draw skips) until the game remakes the
// list. Guard: the four pass-callback pushes in the draw take Apex's callback, which draws a piece only when it is in
// one of its floor's piece maps. Always on, no menu row. Found by byte patterns; any not found once: off, logged.
#include <cstdint>

namespace FloorDrawGuard {

// After GameAddr::Resolve (game code readable). Once per process; logs the result.
void Install();

} // namespace FloorDrawGuard
