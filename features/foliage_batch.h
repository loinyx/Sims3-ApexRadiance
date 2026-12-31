#pragma once
// How many plants an instanced foliage draw really holds. The mesh has one copy of the plant per slot (nine, fewer for a very
// heavy one) and the index buffer the copies one after the other. For a batch that is not full the game lowers the
// primitive count only: the vertex range stays, and the constants of the slots above keep what an earlier draw left there.
// Pure; offline test: tools/foliage_batch_test.
#include <cstdint>

namespace FoliageBatch {

constexpr int kMaxSlots = 9;

// The slots of a mesh: the different values of the slot byte (UBYTE4 .w; some layouts store the slot, some three times the
// slot). 0 = not such a mesh.
inline int Slots(const uint8_t* vertices, uint32_t count, uint32_t stride, uint32_t slotByte) {
    bool seen[256] = {};
    int slots = 0;
    for (uint32_t i = 0; i < count; i++) {
        bool& s = seen[vertices[static_cast<size_t>(i) * stride + slotByte]];
        if (!s && ++slots > kMaxSlots) return 0;
        s = true;
    }
    return slots;
}

// The plants of a draw. The game draws indices x n / slots indices for n plants, rounded down (a strip has two fewer
// than a multiple: the last copy needs no join). 0 = not a draw made that way.
inline int Drawn(bool strip, uint32_t startIndex, uint32_t primitives, uint32_t indices, int slots) {
    if (startIndex || !primitives || slots < 1 || slots > kMaxSlots) return 0;
    int found = 0;
    for (int n = 1; n <= slots; n++) {
        const uint64_t used = static_cast<uint64_t>(indices) * static_cast<uint32_t>(n) / static_cast<uint32_t>(slots);
        if (used < 3 || (strip ? used - 2 : used / 3) != primitives) continue;
        if (found) return 0; // (two counts give the same draw: a mesh too small to tell)
        found = n;
    }
    return found;
}

} // namespace FoliageBatch
