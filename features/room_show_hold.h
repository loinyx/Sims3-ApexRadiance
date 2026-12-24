#pragma once
// When a room shows the light of its full solve (LevelLightShare's FinalizeHook and its room update).
//
// A story has one set of maps for each class of light (0 quick, 1 and 2 full), and at the end of a solve the game has the room take the maps of the class just
// solved. The quick maps hold the light of the room's lamps. A full solve leaves those lamps to the GPU (GPU room lamps), which has them on the map some frames
// later: data built on a worker, then uploads in small portions. So as a lot just loaded was entered, each room went black for a moment just as its full light
// was ready. Such a room goes on showing its quick light until the GPU has drawn it.
namespace RoomShowHold {
inline constexpr unsigned long kMostMs = 20000; // (a map the GPU never draws. It draws none before room 0 of every story has its full light: some seconds on a large lot just loaded)

// Whether the end of a solve waits. from: the class the room shows (4: none yet), to: the class just solved, awaits: its lamps are the GPU's and not drawn yet
inline bool Holds(int room, int from, int to, bool awaits) { return room > 0 && from == 0 && (to == 1 || to == 2) && awaits; }

enum class Act { Wait, Show, Forget };
// Each frame while a room waits. there: the lot still has that room and it still shows the quick light. solving: the class being solved again (-1: none)
inline Act Next(bool there, int solving, bool awaits, unsigned long ms) {
    if (!there || solving == 0) return Act::Forget; // (from the quick class again: the end of that solve decides)
    return ms < kMostMs && (awaits || solving > 0) ? Act::Wait : Act::Show;
}
} // namespace RoomShowHold
