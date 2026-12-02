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
std::atomic<int> g_told{0};
constexpr int kMaxTold = 64;       // (a world load asks once; the log keeps the first 64 answers)

// Replaces the config lookup at the patched calls: cdecl (the caller pops the name and the default). The answer is 0 in
// all of EAX (the callers test AL). A call that asks for another name (a wrong match) gets the game's own answer. It also
// asks the game's store, on the game's own thread, and logs what it held, so the log shows what was changed.
int __cdecl SwitchOff(const char* name, int fallback) {
    if (!name || std::strcmp(name, "editInGameMode") != 0) return g_lookup(name, fallback) ? 1 : 0;
    if (g_told.fetch_add(1) < kMaxTold) {
        const uintptr_t from = reinterpret_cast<uintptr_t>(_ReturnAddress()) - 5;
        const bool held = g_lookup(name, fallback);
        LOG_INFO(std::format("[EditModeGuard] The game asked for editInGameMode at {:#010x}: its config said {}; answered no", from,
                             held ? "yes" : "no"));
    }
    return 0;
}

// Every offset where `needle` starts in the module, in its committed readable regions only (as MemPatch::ScanPattern: a
// reserved or no-access page inside the image would fault)
std::vector<size_t> FindAll(const BYTE* base, size_t size, const BYTE* needle, size_t n) {
    std::vector<size_t> hits;
    const BYTE* p = base;
    const BYTE* end = base + size;
    MEMORY_BASIC_INFORMATION mbi{};
    while (p < end && VirtualQuery(p, &mbi, sizeof mbi)) {
        const BYTE* regionEnd = static_cast<const BYTE*>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd > end) regionEnd = end;
        const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && (mbi.Protect & readable) && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            for (const BYTE* q = p; q + n <= regionEnd; ++q)
                if (*q == needle[0] && std::memcmp(q, needle, n) == 0) hits.push_back(static_cast<size_t>(q - base));
        p = regionEnd;
    }
    return hits;
}

uintptr_t CallTarget(const BYTE* at) {
    int32_t rel = 0;
    std::memcpy(&rel, at + 1, 4);
    return reinterpret_cast<uintptr_t>(at) + 5 + rel;
}

// The scripts' CommandLine.FindSwitch reads the same store through a value lookup (name, default) that returns the
// switch's text or the default. Environment caches FindSwitch("editInGameMode") != null, and with it Gameflow.SetGameSpeed
// drops every speed change the player asks for (pause, 1, 2, 3), so the clock stays stopped.
// The lookup takes UTF-16 names (the game compares wide strings), so the name is not a char string.
using ValueFn = const wchar_t*(__cdecl*)(const wchar_t* name, const wchar_t* fallback);
ValueFn g_value = nullptr;
std::atomic<int> g_scriptAsks{0};

const wchar_t* __cdecl ScriptSwitchOff(const wchar_t* name, const wchar_t* fallback) {
    if (!name || _wcsicmp(name, L"editInGameMode") != 0) return g_value(name, fallback);
    const int n = g_scriptAsks.fetch_add(1) + 1;
    if (n <= kMaxTold)
        LOG_INFO(std::format("[EditModeGuard] The scripts asked for editInGameMode ({} so far): its config said {}; answered no", n,
                             g_value(name, nullptr) ? "yes" : "no"));
    return fallback;
}

// The script call's native finds its value lookup right before it names its profiler scope "Scripting/GameHost/pSwitch"
// (Steam 1.67.2: native 0x00EC2730, call 0x00EC2756 to 0x0058A930, scope stored at 0x00EC2785): the nearest call before
// that store that pops two arguments (call; add esp, 8).
void PatchScriptSwitch(BYTE* base, size_t size) {
    static const BYTE kScope[] = "\0Scripting/GameHost/pSwitch";
    const auto scopes = FindAll(base, size, kScope, sizeof kScope);
    if (scopes.size() != 1) {
        LOG_WARNING(std::format("[EditModeGuard] The scripts' switch lookup scope found {} times: scripts not covered", scopes.size()));
        return;
    }
    const uint32_t va = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base) + scopes[0] + 1);
    BYTE imm[4];
    std::memcpy(imm, &va, 4);
    size_t at = 0;
    int stores = 0;
    for (size_t r : FindAll(base, size, imm, sizeof imm)) {
        if (r < 0x60 || base[r - 4] != 0xC7 || base[r - 3] != 0x44 || base[r - 2] != 0x24) continue; // mov [esp+d8], imm32
        ++stores;
        for (size_t c = r - 9; c > r - 0x60; --c)
            if (base[c] == 0xE8 && base[c + 5] == 0x83 && base[c + 6] == 0xC4 && base[c + 7] == 0x08) {
                at = c;
                break;
            }
    }
    if (stores != 1 || !at) {
        LOG_WARNING(std::format("[EditModeGuard] The scripts' switch lookup was not found ({} scope stores): scripts not covered", stores));
        return;
    }
    const uintptr_t call = reinterpret_cast<uintptr_t>(base + at);
    g_value = reinterpret_cast<ValueFn>(CallTarget(base + at));
    BYTE bytes[5] = {0xE8};
    const int32_t rel = MemPatch::CalculateRelativeOffset(call, reinterpret_cast<uintptr_t>(&ScriptSwitchOff));
    std::memcpy(bytes + 1, &rel, 4);
    const bool ok = MemPatch::WriteCodeSuspended(call, bytes, sizeof bytes);
    LOG_INFO(std::format("[EditModeGuard] Apex Launcher start: the scripts' editInGameMode lookup {} (call {:#010x} to {:#010x})",
                         ok ? "now answers no" : "could not be patched", call, reinterpret_cast<uintptr_t>(g_value)));
}

} // namespace

void Install(bool apexDirect) {
    if (!apexDirect) return; // (no Apex Launcher start: the switch means what the player or Create a World asked)
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    PatchScriptSwitch(base, size);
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
