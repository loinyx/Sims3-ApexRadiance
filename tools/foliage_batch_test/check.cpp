// Plants of an instanced foliage draw (features/foliage_batch.h) against draws built the way the game builds them, and draws
// seen in a game log.
#include "foliage_batch.h"
#include <cstdio>
#include <vector>

static long g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok && ++g_failures < 20) std::printf("FAIL: %s\n", what);
}

int main() {
    using namespace FoliageBatch;
    // lists: a copy has 3 x tris indices; strips: a copy has its indices and two that join it to the next, the last has none
    for (int slots = 1; slots <= kMaxSlots; slots++)
        for (uint32_t size = 4; size < 9000; size += size < 200 ? 1 : 37)
            for (int n = 1; n <= slots; n++) {
                const uint32_t list = 3 * size * static_cast<uint32_t>(slots);
                Check(Drawn(false, 0, size * static_cast<uint32_t>(n), list, slots) == n, "list");
                const uint32_t strip = (size + 2) * static_cast<uint32_t>(slots) - 2;
                const uint32_t used = static_cast<uint32_t>(static_cast<uint64_t>(strip) * static_cast<uint32_t>(n) / static_cast<uint32_t>(slots));
                Check(Drawn(true, 0, used - 2, strip, slots) == n, "strip");
            }
    struct Seen {
        bool strip;
        uint32_t prims, indices;
        int drawn;
    };
    for (const Seen& s : {Seen{false, 864, 2592, 9}, {false, 768, 2592, 8}, {true, 6548, 6550, 9}, {true, 5820, 6550, 8}, {true, 2620, 2950, 8}, {false, 240, 2160, 3}, {true, 501, 1132, 4}, {true, 380, 430, 8},
                          {true, 2043, 6136, 3}, {false, 1060, 14310, 2}, {true, 165, 1510, 1}, {true, 67, 628, 1}})
        Check(Drawn(s.strip, 0, s.prims, s.indices, 9) == s.drawn, "a draw of the game log");
    Check(Drawn(false, 3, 96, 2592, 9) == 0, "another start index is not answered");
    Check(Drawn(false, 0, 100, 2592, 9) == 0, "a primitive count between two plants is not answered");
    Check(Drawn(false, 0, 0, 2592, 9) == 0 && Drawn(false, 0, 96, 2592, 0) == 0 && Drawn(false, 0, 96, 2592, 10) == 0 && Drawn(false, 0, 1, 0, 9) == 0, "empty and impossible input");
    Check(Drawn(false, 0, 1, 9, 9) == 0, "a mesh too small to tell is not answered");
    for (int times : {1, 3})
        for (int slots = 1; slots <= kMaxSlots; slots++) {
            std::vector<uint8_t> v(static_cast<size_t>(slots) * 7 * 40, 0xEE);
            for (int i = 0; i < slots * 7; i++) v[static_cast<size_t>(i) * 40 + 39] = static_cast<uint8_t>(i / 7 * times);
            Check(Slots(v.data(), static_cast<uint32_t>(slots) * 7, 40, 39) == slots, "slots of a mesh");
        }
    std::vector<uint8_t> many(256 * 4);
    for (int i = 0; i < 256; i++) many[static_cast<size_t>(i) * 4 + 3] = static_cast<uint8_t>(i);
    Check(Slots(many.data(), 256, 4, 3) == 0 && Slots(many.data(), 0, 4, 3) == 0, "a byte that is no slot");
    std::printf("Foliage batches: %ld checks, %ld failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
