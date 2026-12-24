// Floor shadow height (features/floor_shadow_height.cpp) offline checks, x86 only:
//   1. PutToZero sets the parameter as the game does: the value, the entry's count of changes, its scope and its place;
//   2. a store that is not there, or a handle not given yet, is left alone;
//   3. the hook puts it right before the pass runs, once, with the pass's own argument;
//   4. --exe <TS3W.exe>: both patterns match once, in one function, and the value a platform gets is 0.1875 m.
//   check.exe [--exe <TS3W.exe>]
#include "../../features/floor_shadow_height.cpp"
#include <cstdio>
#include <vector>

namespace ApexLog { void Write(Level, const std::string&, const std::source_location&) noexcept {} }
namespace CallChain {
std::atomic<void*> g_next[static_cast<int>(Site::Count)][static_cast<int>(Layer::Count)] = {};
bool Install(Site, Layer, void*, std::string*) { return false; }
uintptr_t CallAddress(Site) { return 0; }
} // namespace CallChain
namespace MemPatch {
bool GetModuleInfo(HMODULE, BYTE**, size_t*) { return false; }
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

static float g_drawnWith = -1.0f;
static void* g_drawnBy = nullptr;
static int g_passes = 0;
static FloorShadowHeight::Entry g_entries[4] = {};
static void __fastcall FakePass(void* manager, void*) { g_drawnWith = *g_entries[2].value, g_drawnBy = manager, g_passes++; }

static void CheckExe(const char* path) {
    const HMODULE h = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    Expect(h != nullptr, "the executable maps as an image");
    if (!h) return;
    const auto* base = reinterpret_cast<const BYTE*>(reinterpret_cast<uintptr_t>(h) & ~uintptr_t{3});
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const size_t size = nt->OptionalHeader.SizeOfImage;
    const uintptr_t imageBase = nt->OptionalHeader.ImageBase;
    FloorShadowHeight::Found f;
    const bool found = FloorShadowHeight::Find(base, size, f);
    std::printf("store %#x handle %#x value %#x platform %#x (game addresses)\n", f.store, f.handle, f.value, f.platform);
    Expect(found, "both patterns match once, in one function");
    if (found) Expect(f.platform - imageBase < size && *reinterpret_cast<const float*>(base + (f.platform - imageBase)) == 0.1875f, "a platform's floor gets 0.1875 m");
    if (found) Expect(f.value - imageBase < size && f.handle - imageBase < size && f.store - imageBase < size, "the addresses are in the game");
    FreeLibrary(h);
}

int main(int argc, char** argv) {
    using namespace FloorShadowHeight;
    static float ours = 0.1875f, snow = 0.1875f;
    float was = -1.0f;
    Store store{0, g_entries, 4, {}, 7};
    g_entries[2] = {41, 3, 5, 1, &snow}, g_entries[1] = {9, 9, 5, 1, &snow};
    Expect(PutToZero(&store, 2, &ours, &was) && ours == 0.0f && g_entries[2].value == &ours, "the parameter reads 0");
    Expect(was == 0.1875f, "what was left there is told");
    Expect(g_entries[2].changes == 42 && g_entries[2].scope == 7 && g_entries[2].kind == 5 && g_entries[2].count == 1, "the entry counts one change, in the store's scope");
    Expect(g_entries[1].changes == 9 && g_entries[1].value == &snow, "no other entry is touched");
    Expect(!PutToZero(&store, 0xFFFFFFFFu, &ours, &was) && !PutToZero(&store, 4, &ours, &was) && !PutToZero(nullptr, 2, &ours, &was), "no store, or no handle: nothing is done");

    static Store* at = &store;
    static uint32_t handle = 2;
    g_store = &at, g_handle = &handle, g_value = &ours, ours = 0.1875f;
    CallChain::g_next[static_cast<int>(CallChain::Site::SunPass)][static_cast<int>(CallChain::Layer::FloorShadowHeight)] = reinterpret_cast<void*>(&FakePass);
    int manager = 0;
    Hook_SunPass(&manager, nullptr);
    Expect(g_passes == 1 && g_drawnBy == &manager && g_drawnWith == 0.0f, "the pass runs once, with floors at their own height");
    at = nullptr;
    Hook_SunPass(&manager, nullptr);
    Expect(g_passes == 2, "without a store the pass still runs");

    if (argc == 3 && std::strcmp(argv[1], "--exe") == 0) CheckExe(argv[2]);
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
