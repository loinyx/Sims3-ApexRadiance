// Game fix: lot floors no longer draw freed pieces (see floor_draw_guard.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "floor_draw_guard.h"
#include "apex_log.h"
#include "memory_patch.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <format>

namespace FloorDrawGuard {
namespace {

// 0x00A89CB0 (thiscall, no argument): release and delete every piece of the floor, make new ones
constexpr const char* kFreePattern = "83 EC 20 53 55 56 57 8B F9 8B 87 7C 02 00 00 8B 30 33 C9 3B F1";
// 0x00A9EE60: mov ecx,[ecx+100h]; call 0x00A89CB0; pop edi; pop esi; pop ebp; pop ebx; mov esp,ebp; pop ebp; ret
constexpr const char* kSitePattern = "8B 89 00 01 00 00 E8 ?? ?? ?? ?? 5F 5E 5D 5B 8B E5 5D C3";
constexpr size_t kSiteCall = 6;
// 0x00A84D00 (cdecl, one argument: {floor, piece, ...}): sets the piece's declaration and stream, draws it
constexpr const char* kPassPattern = "8B 44 24 04 56 8B 70 04 57 E8 ?? ?? ?? ?? 8B 4E 6C 8B F8 51 8B CF E8";
// 0x00A851F0, the floor's draw (vtable slot 6): piece = [floor+2E0h][index]; skipped when [piece+78h] == 0
constexpr const char* kDrawPattern = "83 EC 0C 56 8B F1 8B 86 E0 02 00 00 8B 4C 24 14 57 8B 3C 88 83 7F 78 00";
constexpr size_t kDrawLen = 0x1A0; // the draw ends at 0x00A85389
constexpr int kPushes = 4;         // push 0x00A84D00 at 0x00A85244, 0x00A852E3, 0x00A85324, 0x00A8536F

// The draw list is made (0x00A8A490) from two piece maps: +0x27C / +0x280 and +0x29C / +0x2A0 (buckets, bucket count)
constexpr uint32_t kMaps[2][2] = {{0x27C, 0x280}, {0x29C, 0x2A0}};
constexpr uint32_t kListBegin = 0x2E0, kListCap = 0x2E8;
constexpr uint32_t kNodeValue = 8, kNodeNext = 0x10;
constexpr uint32_t kMaxBuckets = 1u << 16, kMaxNodes = 1u << 16;
constexpr unsigned kLoggedRebuilds = 4, kLoggedSkips = 8;

struct PassCtx {
    const uint8_t* floor;
    const uint8_t* piece;
};

using FnFree = void(__fastcall*)(uint8_t* floor, void* edx);
using FnPass = void(__cdecl*)(PassCtx* ctx);
FnFree g_free = nullptr;
FnPass g_pass = nullptr;

// A piece as the constructor 0x00A88020 leaves it: triangle count 0, so the draw skips it
alignas(16) const uint8_t g_emptyPiece[0x80] = {};

std::atomic<unsigned> g_rebuilds{0}, g_skips{0};

// No C++ object in this function: SEH only
bool InMap(const uint8_t* floor, uint32_t bucketsOff, uint32_t countOff, const uint8_t* piece) {
    __try {
        const auto* const* buckets = *reinterpret_cast<const uint8_t* const* const*>(floor + bucketsOff);
        const uint32_t n = *reinterpret_cast<const uint32_t*>(floor + countOff);
        if (!buckets || n > kMaxBuckets) return false;
        uint32_t nodes = 0;
        for (uint32_t i = 0; i < n; i++)
            for (const uint8_t* node = buckets[i]; node; node = *reinterpret_cast<const uint8_t* const*>(node + kNodeNext)) {
                if (*reinterpret_cast<const uint8_t* const*>(node + kNodeValue) == piece) return true;
                if (++nodes > kMaxNodes) return false;
            }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PieceIsLive(const uint8_t* floor, const uint8_t* piece) {
    if (piece == g_emptyPiece) return true;
    for (const auto& m : kMaps)
        if (InMap(floor, m[0], m[1], piece)) return true;
    return false;
}

// In place of the call at 0x00A9EE66 (thiscall, no argument): __fastcall takes ecx the same way
void __fastcall Rebuilt(uint8_t* floor, void*) {
    g_free(floor, nullptr);
    auto** slot = *reinterpret_cast<const uint8_t***>(floor + kListBegin);
    auto** const cap = *reinterpret_cast<const uint8_t***>(floor + kListCap);
    uint32_t n = 0;
    for (; slot && slot < cap; ++slot, ++n) *slot = g_emptyPiece;
    const unsigned k = g_rebuilds.fetch_add(1, std::memory_order_relaxed) + 1;
    if (k <= kLoggedRebuilds)
        LOG_INFO(std::format("[FloorDrawGuard] Floor {:#010x} remade its pieces: {} draw slots draw nothing until the game "
                             "remakes its list{}",
                             reinterpret_cast<uintptr_t>(floor), n, k == kLoggedRebuilds ? "; further ones are not logged" : ""));
}

// In place of the pass callback 0x00A84D00 in the floor's draw
void __cdecl Pass(PassCtx* ctx) {
    if (PieceIsLive(ctx->floor, ctx->piece)) {
        g_pass(ctx);
        return;
    }
    const unsigned k = g_skips.fetch_add(1, std::memory_order_relaxed) + 1;
    if (k <= kLoggedSkips)
        LOG_WARNING(std::format("[FloorDrawGuard] Floor {:#010x}: piece {:#010x} is in neither of its piece maps, not drawn{}",
                                reinterpret_cast<uintptr_t>(ctx->floor), reinterpret_cast<uintptr_t>(ctx->piece),
                                k == kLoggedSkips ? "; further ones are not logged" : ""));
}

// The only match of `pattern` in [base, base + size), or 0
uintptr_t ScanOnce(const BYTE* base, size_t size, const char* pattern) {
    const uintptr_t a = MemPatch::ScanPattern(base, size, pattern);
    if (!a) return 0;
    const uintptr_t next = a + 1, end = reinterpret_cast<uintptr_t>(base) + size;
    return MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(next), end - next, pattern) ? 0 : a;
}

} // namespace

void Install() {
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    const uintptr_t freeFn = ScanOnce(base, size, kFreePattern), site = ScanOnce(base, size, kSitePattern);
    const uintptr_t pass = ScanOnce(base, size, kPassPattern), draw = ScanOnce(base, size, kDrawPattern);
    int32_t rel = 0;
    if (site) std::memcpy(&rel, reinterpret_cast<const void*>(site + kSiteCall + 1), 4);
    const uintptr_t call = site + kSiteCall;
    if (!freeFn || !site || !pass || !draw || call + 5 + rel != freeFn) {
        LOG_WARNING(std::format("[FloorDrawGuard] Floor piece code not found once in this game build (free {:#x}, call {:#x}, "
                                "pass {:#x}, draw {:#x}): off",
                                freeFn, site, pass, draw));
        return;
    }
    uintptr_t pushes[kPushes] = {};
    int found = 0;
    for (uintptr_t a = draw; a + 5 <= draw + kDrawLen; a++) {
        const auto* p = reinterpret_cast<const BYTE*>(a);
        uint32_t imm = 0;
        std::memcpy(&imm, p + 1, 4);
        if (p[0] != 0x68 || imm != pass) continue;
        if (found == kPushes) {
            found++;
            break;
        }
        pushes[found++] = a;
    }
    if (found != kPushes) {
        LOG_WARNING(std::format("[FloorDrawGuard] The floor draw at {:#010x} pushes its pass callback {} times, not {}: off", draw,
                                found, kPushes));
        return;
    }
    g_free = reinterpret_cast<FnFree>(freeFn);
    g_pass = reinterpret_cast<FnPass>(pass);
    BYTE callBytes[5] = {0xE8};
    const int32_t callRel = MemPatch::CalculateRelativeOffset(call, reinterpret_cast<uintptr_t>(&Rebuilt));
    std::memcpy(callBytes + 1, &callRel, 4);
    BYTE pushBytes[5] = {0x68};
    const uint32_t passImm = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Pass));
    std::memcpy(pushBytes + 1, &passImm, 4);
    MemPatch::CodeWrite writes[1 + kPushes] = {{call, callBytes, 5, 5}};
    for (int i = 0; i < kPushes; i++) writes[1 + i] = {pushes[i], pushBytes, 5, 5};
    if (MemPatch::WriteCodeBatchSuspended(writes, 1 + kPushes))
        LOG_INFO(std::format("[FloorDrawGuard] On: the floor piece rebuild at {:#010x} clears the draw list, the floor draw at "
                             "{:#010x} draws only live pieces",
                             call, draw));
    else
        LOG_WARNING("[FloorDrawGuard] Could not patch the floor piece code: off (part of it may be written)");
}

} // namespace FloorDrawGuard
