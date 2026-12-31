#pragma once
// Copies out of write-combined memory (a locked dynamic vertex buffer). An ordinary load there fetches only its own bytes,
// uncached; the streaming load (MOVNTDQA, SSE4.1) takes a whole 64-byte line at once. On cached memory it is an ordinary
// load. Credits: @loinyx
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <smmintrin.h>

namespace UncachedCopy {

inline bool DetectSse41() {
    int r[4] = {};
    __cpuid(r, 1);
    return (r[2] & (1 << 19)) != 0;
}
inline const bool kSse41 = DetectSse41();

// The 16-byte blocks a copy of n bytes needs at most (the range may start and end inside a block)
constexpr size_t Blocks(size_t n) { return (n + 15) / 16 + 1; }

// Copies [src, src + n) into buf (Blocks(n) blocks) and returns where it starts there: src's offset within a 16-byte block is
// kept. The blocks read are the aligned ones that hold the range, so no read leaves the pages the range lies in.
inline const uint8_t* Copy(__m128i* buf, const void* src, size_t n, bool streaming = kSse41) {
    const uintptr_t at = reinterpret_cast<uintptr_t>(src);
    const size_t head = at & 15;
    uint8_t* const out = reinterpret_cast<uint8_t*>(buf) + head;
    if (!streaming) {
        std::memcpy(out, src, n);
        return out;
    }
    if (!n) return out;
    __m128i* from = reinterpret_cast<__m128i*>(at - head);
    const size_t blocks = (head + n + 15) / 16;
    // Streaming loads are weakly ordered and may be answered from a line fetched earlier: the fence makes them read the memory
    // as it is now
    _mm_mfence();
    for (size_t i = 0; i < blocks; i++) _mm_store_si128(buf + i, _mm_stream_load_si128(from + i));
    return out;
}

} // namespace UncachedCopy
