// Offline check of uncached_copy.h: what the lamps' instance reads take from the copy is what they took from the locked buffer.
//   - every start within a 64-byte line and every size up to 1100 bytes, larger odd sizes, streaming and plain: the same bytes;
//     nothing written outside the Blocks(n) blocks of the target;
//   - ranges at the very start and end of a page between two pages without access: no read leaves the range's pages;
//   - instance records with NaN (quiet and signalling), -0, infinities and denormals: the keys (HashInstanceBytes and
//     HashInstancePositions of lot_light_bridge.cpp, repeated here) and the positions' bits;
//   - ordinary and write-combined memory; a range that runs into a page without access fails with and without the copy.
#include "features/uncached_copy.h"
#include <windows.h>
#include <cstdio>
#include <random>
#include <vector>
static long g_checks = 0, g_failed = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok && g_failed++ < 20) std::printf("FAILED: %s\n", what);
}
// (each read in a function of its own, called inside __try: a compiler may take a fault only from a call)
static __declspec(noinline) uint64_t BytesKey(const BYTE* p, UINT bytes, uint64_t h) {
    for (UINT i = 0; i + 4 <= bytes; i += 4) h = (h ^ *reinterpret_cast<const uint32_t*>(p + i)) * 1099511628211ull;
    return h;
}
static __declspec(noinline) uint64_t PositionsKey(const BYTE* p, UINT count, UINT stride) {
    uint64_t h = 1469598103934665603ull ^ (static_cast<uint64_t>(count) << 20) ^ stride;
    for (UINT i = 0; i < count; i++) {
        const uint32_t* v = reinterpret_cast<const uint32_t*>(p + static_cast<size_t>(i) * stride);
        for (int k = 0; k < 3; k++) h = (h ^ v[k]) * 1099511628211ull;
    }
    return h;
}
static __declspec(noinline) const BYTE* CopyOf(__m128i* buf, const void* src, size_t n, bool streaming) { return UncachedCopy::Copy(buf, src, n, streaming); }
static bool HashBytes(const BYTE* p, UINT bytes, uint64_t& h) {
    __try {
        h = BytesKey(p, bytes, h);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
static bool CopyGuarded(__m128i* buf, const void* src, size_t n, bool streaming, const BYTE** out) {
    __try {
        *out = CopyOf(buf, src, n, streaming);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
constexpr BYTE kCanary = 0xA7;
static std::vector<__m128i> g_buf;
// The copy of [src, src + n) (ref: the same bytes in ordinary memory), with two blocks of canary on each side of its target
static const BYTE* Copied(const BYTE* src, const BYTE* ref, size_t n, bool streaming) {
    const size_t blocks = UncachedCopy::Blocks(n);
    if (g_buf.size() < blocks + 4) g_buf.resize(blocks + 4);
    std::memset(g_buf.data(), kCanary, (blocks + 4) * 16);
    const BYTE* out = nullptr;
    if (!CopyGuarded(g_buf.data() + 2, src, n, streaming, &out)) return Check(false, "the copy faulted"), nullptr;
    Check(std::memcmp(out, ref, n) == 0, "the copy's bytes differ");
    const BYTE* const b = reinterpret_cast<const BYTE*>(g_buf.data());
    bool clean = out >= b + 32 && out + n <= b + 32 + blocks * 16;
    for (size_t i = 0; i < 32; i++) clean = clean && b[i] == kCanary && b[32 + blocks * 16 + i] == kCanary;
    Check(clean, "written outside the target's blocks");
    return out;
}
static void Sizes(BYTE* mem, const std::vector<BYTE>& ref, bool streaming) {
    for (size_t at = 0; at < 64; at++)
        for (size_t n = 0; n <= 1100; n++) Copied(mem + at, ref.data() + at, n, streaming);
    for (size_t at = 0; at < 64; at += 7)
        for (const size_t n : {4095u, 4097u, 65535u, 65537u, 262143u, 1000003u}) Copied(mem + at, ref.data() + at, n, streaming);
}
static void Records(BYTE* mem, std::vector<BYTE>& ref, bool streaming, std::mt19937& rng) {
    const uint32_t special[] = {0x7FC00000u, 0xFFC12345u, 0x7F800001u, 0xFFBFFFFFu, 0x80000000u, 0u, 0x7F800000u, 0xFF800000u, 1u, 0x807FFFFFu};
    for (int run = 0; run < 4000; run++) {
        const UINT stride = 12 + rng() % 245, count = 1 + rng() % (run % 50 ? 60 : 4096);
        const size_t at = rng() % 64, n = static_cast<size_t>(stride) * count;
        for (size_t i = 0; i + 4 <= n; i += 4) {
            const uint32_t v = rng() % 3 ? rng() : special[rng() % std::size(special)];
            std::memcpy(ref.data() + at + i, &v, 4);
        }
        for (UINT i = 0; i < count; i++) // (the positions themselves: a special value in one of three)
            for (UINT k = 0; k < 3; k++)
                if (const uint32_t v = special[rng() % std::size(special)]; rng() % 3 == 0) std::memcpy(ref.data() + at + static_cast<size_t>(i) * stride + 4 * k, &v, 4);
        std::memcpy(mem + at, ref.data() + at, n);
        const BYTE* const out = Copied(mem + at, ref.data() + at, n, streaming);
        if (!out) continue;
        uint64_t h0 = 77, h1 = 77;
        Check(HashBytes(mem + at, static_cast<UINT>(n), h0) && HashBytes(out, static_cast<UINT>(n), h1) && h0 == h1, "HashInstanceBytes differs");
        Check(PositionsKey(mem + at, count, stride) == PositionsKey(out, count, stride), "HashInstancePositions differs");
        bool same = true;
        for (UINT i = 0; i < count; i++) same = same && !std::memcmp(mem + at + static_cast<size_t>(i) * stride, out + static_cast<size_t>(i) * stride, 12);
        Check(same, "a position's bits differ");
    }
}
static void PageEnds(bool streaming, std::mt19937& rng) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const size_t page = si.dwPageSize;
    BYTE* const m = static_cast<BYTE*>(VirtualAlloc(nullptr, 3 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!m) return Check(false, "no memory for the page test");
    std::vector<BYTE> ref(page);
    for (BYTE& b : ref) b = static_cast<BYTE>(rng());
    std::memcpy(m + page, ref.data(), page);
    DWORD old = 0;
    if (!VirtualProtect(m, page, PAGE_NOACCESS, &old) || !VirtualProtect(m + 2 * page, page, PAGE_NOACCESS, &old)) Check(false, "no page without access");
    for (size_t n = 1; n <= page; n = n < 300 ? n + 1 : n + 61) {
        Copied(m + page, ref.data(), n, streaming);
        Copied(m + 2 * page - n, ref.data() + page - n, n, streaming);
    }
    Copied(m + page, ref.data(), page, streaming);
    // into the page without access: neither way reads it
    std::vector<__m128i> buf(UncachedCopy::Blocks(256));
    for (UINT over = 4; over <= 64; over += 4) {
        const BYTE* const p = m + 2 * page - 128;
        const BYTE* out = nullptr;
        uint64_t h = 1;
        Check(!HashBytes(p, 128 + over, h) && !CopyGuarded(buf.data(), p, 128 + over, streaming, &out), "a range without access was read");
    }
    VirtualFree(m, 0, MEM_RELEASE);
}
int main() {
    std::mt19937 rng(1231);
    constexpr size_t kBytes = (1u << 20) + 4096;
    std::printf("SSE4.1: %s\n", UncachedCopy::kSse41 ? "yes" : "no (the streaming copy is not run)");
    for (const bool combined : {false, true}) {
        BYTE* const mem = static_cast<BYTE*>(VirtualAlloc(nullptr, kBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | (combined ? PAGE_WRITECOMBINE : 0)));
        if (!mem) {
            std::printf("%s memory: SKIP, not given (error %lu)\n", combined ? "write-combined" : "ordinary", GetLastError());
            Check(combined, "no ordinary memory");
            continue;
        }
        std::vector<BYTE> ref(kBytes);
        for (const bool streaming : {false, true}) {
            if (streaming && !UncachedCopy::kSse41) continue;
            const long before = g_failed;
            for (BYTE& b : ref) b = static_cast<BYTE>(rng());
            std::memcpy(mem, ref.data(), kBytes);
            Sizes(mem, ref, streaming);
            Records(mem, ref, streaming, rng);
            std::printf("%s memory, %s copy: %ld failures\n", combined ? "write-combined" : "ordinary", streaming ? "streaming" : "plain", g_failed - before);
        }
        VirtualFree(mem, 0, MEM_RELEASE);
    }
    for (const bool streaming : {false, true})
        if (!streaming || UncachedCopy::kSse41) PageEnds(streaming, rng);
    std::printf("%ld checks, %ld failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
