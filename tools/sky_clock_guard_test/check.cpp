// Sky clock guard (features/sky_clock_guard.{h,cpp}) offline checks, x86 only:
//   1. Guard::Read: a clock of 0 (or no scene) right after a midday clock keeps that clock until another comes back or
//      kMaxHoldMs pass; a
//      real midnight (last clock within kNearMidnight of it), a sky with no clock yet, another sky and NaN are the game's;
//   2. Scene, called as the game calls 0x006FAD00 (thiscall, no argument): the game's scene for every normal read, the
//      stand-in whose +0x370 holds the kept clock while it is kept, nothing (the game's hour 0) with no history;
//   3. the 0 of Build and Buy mode's day/night button is the game's at once, and until its clock is back;
//   4. --exe <TS3W.exe>: exactly seven clock reads call the scene / clock getter pair, and the button's two fields are found.
//   check.exe [--exe <TS3W.exe>]
#include "../../features/sky_clock_guard.cpp"
#include <cstdio>
#include <cstring>
#include <vector>

namespace ApexLog { void Write(Level, const std::string&, const std::source_location&) noexcept {} }
namespace GameAddr { uintptr_t Get(Id) { return 0; } }
namespace MemPatch {
bool GetModuleInfo(HMODULE, BYTE**, size_t*) { return false; }
int32_t CalculateRelativeOffset(uintptr_t, uintptr_t, size_t) { return 0; }
bool WriteCodeBatchSuspended(const CodeWrite*, size_t) { return false; }
bool ValidateBytes(LPCVOID a, const BYTE* e, size_t n) { return std::memcmp(a, e, n) == 0; }
uintptr_t ScanPattern(const BYTE* base, size_t size, const char* pattern) {
    std::vector<int> pat;
    for (const char* p = pattern; *p;) {
        if (*p == ' ') { p++; continue; }
        if (*p == '?') { pat.push_back(-1); p += 2; continue; }
        pat.push_back(static_cast<int>(std::strtoul(std::string(p, 2).c_str(), nullptr, 16)));
        p += 2;
    }
    for (size_t i = 0; i + pat.size() <= size; i++) {
        size_t k = 0;
        while (k < pat.size() && (pat[k] < 0 || base[i + k] == pat[k])) k++;
        if (k == pat.size()) return reinterpret_cast<uintptr_t>(base + i);
    }
    return 0;
}
} // namespace MemPatch

static int g_fail = 0;
static void Expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fail += !ok;
}

// The game's sky: +0x30 holder, holder+0x1C scene, scene+0x370 clock (seconds)
alignas(16) static uint8_t g_sky[0x40], g_holder[0x20], g_sceneObj[0x380];
static uint8_t* __fastcall FakeScene(uint8_t* sky, void*) {
    const uint8_t* holder = *reinterpret_cast<uint8_t* const*>(sky + 0x30);
    return holder ? *reinterpret_cast<uint8_t* const*>(holder + 0x1C) : nullptr;
}
static void SetClock(float s) { std::memcpy(g_sceneObj + 0x370, &s, 4); }
static float ClockOf(const uint8_t* scene) { float s; std::memcpy(&s, scene + 0x370, 4); return s; }

static void CheckExe(const char* path) {
    const HMODULE h = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    Expect(h != nullptr, "the executable maps as an image");
    if (!h) return;
    const auto* base = reinterpret_cast<const BYTE*>(reinterpret_cast<uintptr_t>(h) & ~uintptr_t{3});
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const uintptr_t imageBase = nt->OptionalHeader.ImageBase, mapped = reinterpret_cast<uintptr_t>(base);
    using namespace SkyClockGuard;
    uintptr_t sites[kSites + 1] = {}, sceneFn = 0;
    const int found = FindSites(base, nt->OptionalHeader.SizeOfImage, sites, sceneFn);
    for (int i = 0; i < found; i++) std::printf("clock read at %#x\n", static_cast<unsigned>(sites[i] - mapped + imageBase));
    std::printf("scene getter %#x\n", sceneFn ? static_cast<unsigned>(sceneFn - mapped + imageBase) : 0u);
    Expect(found == kSites, "exactly seven clock reads call the scene / clock getters");
    const bool button = FindButton(base, nt->OptionalHeader.SizeOfImage);
    std::printf("the view at +%#x, the day/night button at +%#x\n", g_view, g_button);
    Expect(button && g_view == 0x154 && g_button == 0x15C, "the day/night button's test is found once, with its two fields");
    FreeLibrary(h);
}

int main(int argc, char** argv) {
    using namespace SkyClockGuard;
    {
        Guard g;
        float out = -1.0f;
        Expect(!g.Read(1, true, 0.0f, 0, false, out) && out == 0.0f, "a sky with no clock yet reads the game's 0 (world load)");
        Expect(!g.Read(1, true, 38520.0f, 0, false, out) && out == 38520.0f, "10:42 is the game's");
        Expect(g.Read(1, true, 0.0f, 0, false, out) && out == 38520.0f, "00:00 right after 10:42: 10:42 kept");
        Expect(g.Read(1, false, 0.0f, 0, false, out) && out == 38520.0f, "no scene right after 10:42: 10:42 kept");
        Expect(g.Read(1, true, 0.0f, 0, false, out) && out == 38520.0f, "kept while 00:00 stands");
        Expect(!g.Read(1, true, 38530.0f, 0, false, out) && out == 38530.0f, "a clock again: the game's");
        Expect(!g.Read(1, true, 86390.0f, 0, false, out) && !g.Read(1, true, 0.0f, 0, false, out) && out == 0.0f, "a real midnight (23:59 -> 00:00) is the game's");
        Expect(!g.Read(1, true, 10.0f, 0, false, out) && out == 10.0f, "00:00:10 after midnight is the game's");
        Expect(!g.Read(1, true, 1000.0f, 0, false, out) && !g.Read(1, true, 0.0f, 0, false, out), "00:00 after 00:16 is the game's (near midnight)");
        Expect(!g.Read(1, true, 85000.0f, 0, false, out) && !g.Read(1, true, 0.0f, 0, false, out), "00:00 after 23:36 is the game's (near midnight)");
        Expect(!g.Read(1, true, 1800.0f, 0, false, out) && g.Read(1, true, 0.0f, 0, false, out) && out == 1800.0f, "00:00 after 00:30 is kept (the edge)");
        Expect(!g.Read(1, true, 43200.0f, 0, false, out) && !g.Read(2, true, 0.0f, 0, false, out) && out == 0.0f, "another sky starts without a clock");
        Expect(!g.Read(2, true, 43200.0f, 0, false, out) && !g.Read(2, true, std::nanf(""), 0, false, out) && std::isnan(out), "NaN is the game's");
        Expect(g.Read(2, true, 0.0f, 0, false, out) && out == 43200.0f, "NaN is not taken as the last clock");
        Expect(!g.Read(2, true, -5.0f, 0, false, out) && out == -5.0f, "a clock other than 0 is always the game's");
    }
    {
        Guard g;
        float out = -1.0f;
        constexpr unsigned long long t = 1000000;
        g.Read(1, true, 38520.0f, t, false, out);
        Expect(g.Read(1, false, 0.0f, t, false, out) && g.Read(1, false, 0.0f, t + kMaxHoldMs, false, out) && out == 38520.0f, "no scene: kept for kMaxHoldMs");
        Expect(!g.Read(1, false, 0.0f, t + kMaxHoldMs + 1, false, out) && out == 0.0f, "no scene longer than that: the game's 0 (menu, CAS)");
        Expect(!g.Read(1, true, 0.0f, t + kMaxHoldMs + 2, false, out) && out == 0.0f, "and it stays the game's until a clock comes back");
        Expect(!g.Read(1, true, 40000.0f, t + 200000, false, out) && g.Read(1, true, 0.0f, t + 300000, false, out) && out == 40000.0f,
               "a clock back: the next 00:00 is kept again, timed from its own start");
        Expect(g.Read(1, true, 0.0f, t + 300000 + kMaxHoldMs, false, out), "the new hold also lasts kMaxHoldMs");
    }
    {
        Guard g;
        float out = -1.0f;
        g.Read(1, true, 46792.0f, 0, false, out);
        Expect(!g.Read(1, true, 0.0f, 0, true, out) && out == 0.0f, "the day/night button an hour after noon: night at once");
        Expect(!g.Read(1, true, 0.0f, 60000, true, out) && out == 0.0f, "and for as long as it is on");
        Expect(!g.Read(1, true, 0.0f, 60001, false, out) && out == 0.0f, "the button off, its clock not back yet: the game's");
        Expect(!g.Read(1, true, 46792.0f, 60002, false, out) && out == 46792.0f, "the clock back: 13:00");
        Expect(g.Read(1, true, 0.0f, 60003, false, out) && out == 46792.0f, "00:00 without the button is kept again");
        Expect(!g.Read(1, true, 0.0f, 60004, true, out) && out == 0.0f, "the button pressed during a hold: night at once");
        Expect(g.Read(1, false, 0.0f, 60005, true, out) && out == 46792.0f, "no scene is kept with the button on too");
        Expect(!g.Read(1, true, 43200.0f, 60006, true, out) && out == 43200.0f, "the button at night: noon");
        Expect(!g.Read(1, true, 80000.0f, 60007, false, out) && g.Read(1, true, 0.0f, 60008, false, out), "off again: guarded as before");
    }
    {
        uint8_t* const sky = g_sky;
        uint8_t* holder = g_holder;
        uint8_t* scene = g_sceneObj;
        std::memcpy(g_holder + 0x1C, &scene, 4);
        std::memcpy(g_sky + 0x30, &holder, 4);
        g_scene = &FakeScene;
        SetClock(0.0f);
        Expect(Scene(sky, nullptr) == g_sceneObj, "the game's scene for 00:00 with no clock before");
        SetClock(43200.0f);
        Expect(Scene(sky, nullptr) == g_sceneObj, "the game's scene for 12:00");
        SetClock(0.0f);
        const uint8_t* s = Scene(sky, nullptr);
        Expect(s == g_standIn && ClockOf(s) == 43200.0f, "00:00 at midday: the stand-in holding 12:00");
        Expect(ClockOf(g_sceneObj) == 0.0f, "the game's scene is not written");
        uint8_t* none = nullptr;
        std::memcpy(g_sky + 0x30, &none, 4);
        s = Scene(sky, nullptr);
        Expect(s == g_standIn && ClockOf(s) == 43200.0f, "no scene at midday: the stand-in holding 12:00");
        std::memcpy(g_sky + 0x30, &holder, 4);
        SetClock(43260.0f);
        Expect(Scene(sky, nullptr) == g_sceneObj, "the clock back: the game's scene");
        static uint8_t world[0x200] = {};
        static uint8_t* manager = world;
        const auto put = [&](uint32_t at, int v) { std::memcpy(world + at, &v, 4); };
        g_world = reinterpret_cast<uintptr_t>(&manager), g_view = 0x154, g_button = 0x15C;
        put(g_view, 200), put(g_button, kNightOn);
        SetClock(0.0f);
        Expect(Scene(sky, nullptr) == g_standIn, "Live mode: 00:00 is kept whatever the button's field says");
        for (int view : {kBuild, kBuy, kOtherTool}) {
            put(g_view, view), put(g_button, kNightOn), SetClock(0.0f);
            Expect(Scene(sky, nullptr) == g_sceneObj, "Build and Buy mode, the button on: the game's scene");
            put(g_button, 500), SetClock(43260.0f);
            Expect(Scene(sky, nullptr) == g_sceneObj, "the button off: the game's scene");
        }
        manager = nullptr, SetClock(0.0f);
        Expect(Scene(sky, nullptr) == g_standIn, "no world manager: 00:00 is kept");
        manager = world;
        uint8_t other[0x40] = {};
        Expect(Scene(other, nullptr) == nullptr, "another sky with no scene: the game's nothing");
    }
    if (argc == 3 && std::strcmp(argv[1], "--exe") == 0) CheckExe(argv[2]);
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
