// Game fix: the game's own "editInGameMode" lookups answer "no" on Apex Launcher's EA app start (see edit_mode_guard.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "edit_mode_guard.h"
#include "apex_log.h"
#include "memory_patch.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <format>
#include <map>
#include <vector>

namespace EditModeGuard {
namespace {

using LookupFn = bool(__cdecl*)(const char* name, int fallback);
LookupFn g_lookup = nullptr;      // the game's config lookup, set before any call is patched
constexpr int kMaxSites = 16;
uintptr_t g_sites[kMaxSites] = {}; // the patched calls (their address)
std::atomic<int> g_told{0};
constexpr int kMaxTold = 64;       // (a world load asks once; the log keeps the first 64 answers)

// Replaces the config lookup at the patched calls: cdecl (the caller pops the name and the default), false = not set.
// It also asks the game's store, on the game's own thread, and logs what it held: the log shows when the switch is in
// the store (the first world loaded from the main menu found it off; a later one found it on) and that it was answered no.
bool __cdecl SwitchOff(const char* name, int fallback) {
    if (g_told.fetch_add(1) < kMaxTold) {
        const uintptr_t from = reinterpret_cast<uintptr_t>(_ReturnAddress()) - 5;
        const bool held = g_lookup(name, fallback);
        LOG_INFO(std::format("[EditModeGuard] The game asked for editInGameMode at {:#010x}: its config said {}; answered no", from,
                             held ? "yes" : "no"));
    }
    return false;
}

// Every offset where `needle` starts in the readable part of the module
std::vector<size_t> FindAll(const BYTE* base, size_t size, const BYTE* needle, size_t n) {
    std::vector<size_t> hits;
    for (size_t i = 0; i + n <= size; ++i)
        if (base[i] == needle[0] && std::memcmp(base + i, needle, n) == 0) hits.push_back(i);
    return hits;
}

uintptr_t CallTarget(const BYTE* at) {
    int32_t rel = 0;
    std::memcpy(&rel, at + 1, 4);
    return reinterpret_cast<uintptr_t>(at) + 5 + rel;
}

} // namespace

void Install(bool apexDirect) {
    if (!apexDirect) return; // (no Apex Launcher start: the switch means what the player or Create a World asked)
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    // the name in the game's data, with its NUL on both sides
    static const BYTE kName[] = "\0editInGameMode";
    const auto names = FindAll(base, size, kName, sizeof kName); // (sizeof: the closing NUL too)
    if (names.size() != 1) {
        LOG_WARNING(std::format("[EditModeGuard] The game's editInGameMode name found {} times: off", names.size()));
        return;
    }
    const uint32_t va = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base) + names[0] + 1);
    BYTE push[5] = {0x68};
    std::memcpy(push + 1, &va, 4);
    const auto pushes = FindAll(base, size, push, sizeof push);
    // the lookup: the target of the calls right after the push (push 0; push name; call lookup)
    std::map<uintptr_t, int> targets;
    for (size_t p : pushes)
        if (p + 10 <= size && base[p + 5] == 0xE8) ++targets[CallTarget(base + p + 5)];
    uintptr_t lookup = 0;
    int most = 0;
    for (const auto& [t, n] : targets)
        if (n > most) lookup = t, most = n;
    if (!lookup || most < 2) {
        LOG_WARNING(std::format("[EditModeGuard] The game's config lookup was not found ({} uses of the name): off", pushes.size()));
        return;
    }
    // each use: the first call to the lookup within 16 bytes of the push (some set up registers in between)
    g_lookup = reinterpret_cast<LookupFn>(lookup);
    int patched = 0, failed = 0;
    std::string where;
    for (size_t p : pushes) {
        for (size_t c = p + 5; c + 5 <= size && c < p + 21; ++c) {
            if (base[c] != 0xE8 || CallTarget(base + c) != lookup) continue;
            const uintptr_t at = reinterpret_cast<uintptr_t>(base + c);
            if (patched + failed >= kMaxSites) break;
            g_sites[patched + failed] = at; // (before the call can reach the stub)
            where += std::format("{}{:#010x}", where.empty() ? "" : ", ", at);
            BYTE bytes[5] = {0xE8};
            const int32_t rel = MemPatch::CalculateRelativeOffset(at, reinterpret_cast<uintptr_t>(&SwitchOff));
            std::memcpy(bytes + 1, &rel, 4);
            (MemPatch::WriteCodeSuspended(at, bytes, sizeof bytes) ? patched : failed)++;
            break;
        }
    }
    LOG_INFO(std::format("[EditModeGuard] Apex Launcher start: {} of the game's {} editInGameMode lookups now answer no (lookup {:#010x}; calls {}){}",
                         patched, pushes.size(), lookup, where, failed ? std::format(", {} could not be patched", failed) : ""));
}

} // namespace EditModeGuard
