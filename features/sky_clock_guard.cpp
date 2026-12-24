// Game fix: the sky never reads a midday clock as midnight (see sky_clock_guard.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "sky_clock_guard.h"
#include "apex_log.h"
#include "game_addresses.h"
#include "memory_patch.h"
#include <windows.h>
#include <cstring>
#include <format>

namespace SkyClockGuard {
namespace {

// call <scene>; test eax,eax; je <hour 0>; mov ecx,eax; call <clock>; fmul dword [1/3600]
constexpr const char* kSitePattern = "E8 ?? ?? ?? ?? 85 C0 74 ?? 8B C8 E8 ?? ?? ?? ?? D8 0D";
constexpr int kSites = 7;
// 0x006FAD00: mov eax,[ecx+30h]; test eax,eax; jne +1; ret; mov eax,[eax+1Ch]; ret
constexpr BYTE kSceneFn[] = {0x8B, 0x41, 0x30, 0x85, 0xC0, 0x75, 0x01, 0xC3, 0x8B, 0x40, 0x1C, 0xC3};
// 0x006E8910: fld dword [ecx+370h]; ret
constexpr BYTE kClockFn[] = {0xD9, 0x81, 0x70, 0x03, 0x00, 0x00, 0xC3};
constexpr uint32_t kClock = 0x370;
// 0x00C5F947, the clock the sky is sent: mov eax,[ecx+154h] (the view); cmp eax,0C9h (Build); movss xmm0,[ecx+124h]; movss [esp],xmm0;
// je; cmp eax,0CAh (Buy); je; cmp eax,0CCh; jne; cmp dword [ecx+15Ch],1F5h (the day/night button on). ecx: the WorldManager
constexpr const char* kButtonPattern = "8B 81 ?? ?? ?? ?? 3D C9 00 00 00 F3 0F 10 81 ?? ?? ?? ?? F3 0F 11 04 24 74 ?? 3D CA 00 00 00 74 ?? "
                                       "3D CC 00 00 00 75 ?? 81 B9 ?? ?? ?? ?? F5 01 00 00";
constexpr int kViewAt = 2, kButtonAt = 42; // where the pattern holds the two fields' offsets
constexpr int kBuild = 0xC9, kBuy = 0xCA, kOtherTool = 0xCC, kNightOn = 0x1F5;
constexpr unsigned kLoggedHolds = 8;

using FnScene = uint8_t*(__fastcall*)(uint8_t* sky, void* edx);
FnScene g_scene = nullptr;
Guard g_guard;
// What the sky reads in place of its scene while the last clock is kept: only +0x370 is read (0x006E8910)
alignas(16) uint8_t g_standIn[kClock + 16] = {};
uintptr_t g_world = 0;               // the WorldManager's pointer
uint32_t g_view = 0, g_button = 0;   // its fields: the view, the day/night button
bool g_holding = false;
uintptr_t g_holdScene = 0;
unsigned long long g_holdSince = 0;
unsigned g_holds = 0;

bool ReadClock(const uint8_t* scene, float& secs) {
    __try {
        secs = *reinterpret_cast<const float*>(scene + kClock);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Build or Buy mode's day/night button is on, by the game's own test
bool NightAsked() {
    __try {
        const uint8_t* const world = *reinterpret_cast<const uint8_t* const*>(g_world);
        if (!world) return false;
        const int view = *reinterpret_cast<const int*>(world + g_view);
        return (view == kBuild || view == kBuy || view == kOtherTool) && *reinterpret_cast<const int*>(world + g_button) == kNightOn;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string Clock(float secs) {
    const int m = static_cast<int>(secs / 60.0f);
    return std::format("{:02}:{:02}", m / 60 % 24, m % 60);
}

// back: the clock came back (false: the hold ran out at kMaxHoldMs)
void NoteHold(bool hold, uint8_t* scene, float kept, bool back) {
    if (hold == g_holding) return;
    g_holding = hold;
    const unsigned long long now = GetTickCount64();
    if (hold) {
        g_holdScene = reinterpret_cast<uintptr_t>(scene), g_holdSince = now;
        if (++g_holds <= kLoggedHolds)
            LOG_INFO(std::format("[SkyClockGuard] The sky's clock read 00:00 ({}, thread {}) right after {}: that hour is kept{}",
                                 scene ? std::format("scene {:#010x}", g_holdScene) : std::string("no scene"), GetCurrentThreadId(),
                                 Clock(kept), g_holds == kLoggedHolds ? "; further ones are not logged" : ""));
    } else if (g_holds <= kLoggedHolds) {
        LOG_INFO(std::format("[SkyClockGuard] The sky's clock {} after {:.1f} s", back ? "is back" : "still reads 00:00: hold ended",
                             (now - g_holdSince) / 1000.0));
    }
}

// The guard state is plain globals for one sky thread; a second thread is logged once (not seen so far)
void NoteThread() {
    static DWORD first = 0;
    static bool logged = false;
    const DWORD id = GetCurrentThreadId();
    if (!first) first = id;
    else if (id != first && !logged) {
        logged = true;
        LOG_WARNING(std::format("[SkyClockGuard] The sky's clock is read on thread {} as well as {}", id, first));
    }
}

// In place of the call to 0x006FAD00 at each clock read (thiscall, no argument: __fastcall takes ecx the same way)
uint8_t* __fastcall Scene(uint8_t* sky, void*) {
    uint8_t* const scene = g_scene(sky, nullptr);
    float secs = 0.0f, out = 0.0f;
    if (scene && !ReadClock(scene, secs)) return scene; // the game's read fails the same way
    NoteThread();
    const bool hold = g_guard.Read(reinterpret_cast<uintptr_t>(sky), scene != nullptr, secs, GetTickCount64(), NightAsked(), out);
    NoteHold(hold, scene, out, scene && secs != 0.0f);
    if (!hold) return scene;
    std::memcpy(g_standIn + kClock, &out, sizeof(out));
    return g_standIn;
}

uintptr_t Target(uintptr_t call) {
    int32_t rel = 0;
    std::memcpy(&rel, reinterpret_cast<const void*>(call + 1), 4);
    return call + 5 + rel;
}

// The sky's clock reads in [base, base + size): sites[] (up to kSites + 1) and the scene getter they call; the count
int FindSites(const BYTE* base, size_t size, uintptr_t* sites, uintptr_t& sceneFn) {
    const uintptr_t end = reinterpret_cast<uintptr_t>(base) + size;
    int found = 0;
    for (uintptr_t a = reinterpret_cast<uintptr_t>(base); found <= kSites && a < end; a++) {
        a = MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(a), end - a, kSitePattern);
        if (!a) break;
        const uintptr_t s = Target(a), c = Target(a + 11);
        const auto inside = [&](uintptr_t x, size_t n) { return x >= reinterpret_cast<uintptr_t>(base) && x + n <= end; };
        if (!inside(s, sizeof(kSceneFn)) || !inside(c, sizeof(kClockFn)) ||
            !MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(c), kClockFn, sizeof(kClockFn)) ||
            !MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(s), kSceneFn, sizeof(kSceneFn)))
            continue; // another getter pair
        sceneFn = s;
        sites[found++] = a;
    }
    return found;
}

// The button's fields, from the game's own test of them; false: not found, or found more than once
bool FindButton(const BYTE* base, size_t size) {
    const uintptr_t at = MemPatch::ScanPattern(base, size, kButtonPattern);
    if (!at) return false;
    const uintptr_t next = at + 1, end = reinterpret_cast<uintptr_t>(base) + size;
    if (MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(next), end - next, kButtonPattern)) return false;
    std::memcpy(&g_view, reinterpret_cast<const void*>(at + kViewAt), 4);
    std::memcpy(&g_button, reinterpret_cast<const void*>(at + kButtonAt), 4);
    return g_view < 0x1000 && g_button < 0x1000;
}

} // namespace

void Install() {
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    uintptr_t sites[kSites + 1] = {}, sceneFn = 0;
    const int found = FindSites(base, size, sites, sceneFn);
    if (found != kSites) {
        LOG_WARNING(std::format("[SkyClockGuard] The sky's clock reads: {} found in this game build, not {}: off", found, kSites));
        return;
    }
    g_world = GameAddr::Get(GameAddr::Id::WorldManagerPtr);
    if (!g_world || !FindButton(base, size)) { // the button's night would be kept back as well
        LOG_WARNING("[SkyClockGuard] Build mode's day/night button is not found in this game build: off");
        return;
    }
    g_scene = reinterpret_cast<FnScene>(sceneFn);
    BYTE bytes[kSites][5] = {};
    MemPatch::CodeWrite writes[kSites] = {};
    for (int i = 0; i < kSites; i++) {
        bytes[i][0] = 0xE8;
        const int32_t rel = MemPatch::CalculateRelativeOffset(sites[i], reinterpret_cast<uintptr_t>(&Scene));
        std::memcpy(bytes[i] + 1, &rel, 4);
        writes[i] = {sites[i], bytes[i], 5, 5};
    }
    if (MemPatch::WriteCodeBatchSuspended(writes, kSites))
        LOG_INFO(std::format("[SkyClockGuard] On: the sky's {} clock reads ({:#010x} .. {:#010x}) keep the last clock when it reads 00:00 "
                             "away from midnight",
                             kSites, sites[0], sites[kSites - 1]));
    else
        LOG_WARNING("[SkyClockGuard] Could not patch the sky's clock reads: off (part of it may be written)");
}

} // namespace SkyClockGuard
