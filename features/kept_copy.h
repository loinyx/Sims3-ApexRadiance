#pragma once
// GPU room lamps: when a kept room's texels in the copy of a story map are still its last draw's, so that a relight copies them
// back instead of drawing them (docs/features/night-lighting/gpu-room-lamps.md). No game access (tools/kept_copy_test).
#include <cstdint>

namespace KeptCopy {

// A copy as its last full draw left it
struct State {
    uint64_t set = 0;                     // the rooms it held, with their solves
    bool disjoint = false, valid = false; // no two of them write the same place; every one of them was drawn
    uint64_t rules = 0;                   // what every room's draw read beside its own inputs
    const void* out = nullptr;            // the copy drawn into
};

// The copy holds the last draw of every room whose draw inputs did not change since: a room's compose reads its own sum and, at
// the places it leaves as the game's (its restores), the game's map, so its other places do not depend on a write of that map.
// A full relight, which starts from the game's map, may copy them back with other rooms than then (one solved again, new or gone):
// each in its turn among the rooms drawn, so where a new one meets it the later one shows, as in a full draw
inline bool Rooms(const State& c, uint64_t rules, const void* out) { return c.valid && c.disjoint && c.out == out && c.rules == rules; }

// A partial relight draws over the copy as it is: only with the same rooms (the old places of a room solved again would stay)
inline bool Partial(const State& c, uint64_t set, uint64_t rules, const void* out) { return Rooms(c, rules, out) && c.set == set; }

} // namespace KeptCopy
