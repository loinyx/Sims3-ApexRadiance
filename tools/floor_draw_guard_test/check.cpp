// Floor draw guard (features/floor_draw_guard.cpp) offline checks, x86 only:
//   1. PieceIsLive finds a piece in either of a floor's piece maps (the game's layout) and refuses one that is not there;
//   2. Rebuilt runs the game's function, then points every draw-list slot up to its capacity at the empty piece;
//   3. Pass, called as the game calls the callback (cdecl, one argument), draws live pieces only, stack balanced;
//   4. --exe <TS3W.exe>: every pattern matches once, the call site calls the free function and the draw pushes the
//      pass callback exactly four times.
//   check.exe [--exe <TS3W.exe>]
#include "../../features/floor_draw_guard.cpp"
#include <cstdio>
#include <vector>

namespace ApexLog { void Write(Level, const std::string&, const std::source_location&) noexcept {} }
namespace MemPatch {
bool GetModuleInfo(HMODULE, BYTE**, size_t*) { return false; }
int32_t CalculateRelativeOffset(uintptr_t, uintptr_t, size_t) { return 0; }
bool WriteCodeBatchSuspended(const CodeWrite*, size_t) { return false; }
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

// The game's map node: +8 value, +0x10 next
struct Node {
    uint8_t pad0[8] = {};
    const uint8_t* value = nullptr;
    uint8_t pad1[4] = {};
    Node* next = nullptr;
};
// The level floor object: piece maps at +0x27C / +0x280 and +0x29C / +0x2A0, draw list vector at +0x2E0 / +0x2E4 / +0x2E8
struct Floor {
    uint8_t pad0[0x27C] = {};
    Node** buckets = nullptr;
    uint32_t bucketCount = 0;
    uint8_t pad1[0x29C - 0x284] = {};
    Node** buckets2 = nullptr;
    uint32_t bucketCount2 = 0;
    uint8_t pad2[0x2E0 - 0x2A4] = {};
    const uint8_t** listBegin = nullptr;
    const uint8_t** listEnd = nullptr;
    const uint8_t** listCap = nullptr;
};

static int g_freed = 0, g_drawn = 0;
static void __fastcall FakeFree(uint8_t*, void*) { g_freed++; }
static void __cdecl FakePass(FloorDrawGuard::PassCtx*) { g_drawn++; }

static void CallAsGame(FloorDrawGuard::PassCtx* ctx) {
    using Callback = void(__cdecl*)(void*);
    const auto cb = reinterpret_cast<Callback>(&FloorDrawGuard::Pass);
    uint32_t espBefore, espAfter;
    __asm mov espBefore, esp
    cb(ctx);
    __asm mov espAfter, esp
    Expect(espBefore == espAfter, "stack balanced after the callback");
}

static void CheckExe(const char* path) {
    const HMODULE h = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    Expect(h != nullptr, "the executable maps as an image");
    if (!h) return;
    const auto* base = reinterpret_cast<const BYTE*>(reinterpret_cast<uintptr_t>(h) & ~uintptr_t{3});
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const size_t size = nt->OptionalHeader.SizeOfImage;
    const uintptr_t imageBase = nt->OptionalHeader.ImageBase, mapped = reinterpret_cast<uintptr_t>(base);
    using namespace FloorDrawGuard;
    const uintptr_t freeFn = ScanOnce(base, size, kFreePattern), site = ScanOnce(base, size, kSitePattern);
    const uintptr_t pass = ScanOnce(base, size, kPassPattern), draw = ScanOnce(base, size, kDrawPattern);
    std::printf("free %#x call site %#x pass %#x draw %#x (game addresses)\n", freeFn ? freeFn - mapped + imageBase : 0,
                site ? site - mapped + imageBase : 0, pass ? pass - mapped + imageBase : 0, draw ? draw - mapped + imageBase : 0);
    Expect(freeFn && site && pass && draw, "every pattern matches once");
    if (!(freeFn && site && pass && draw)) return;
    int32_t rel = 0;
    std::memcpy(&rel, reinterpret_cast<const void*>(site + kSiteCall + 1), 4);
    Expect(site + kSiteCall + 5 + rel == freeFn, "the call site calls the free function");
    const uint32_t passVa = static_cast<uint32_t>(pass - mapped + imageBase);
    int pushes = 0;
    for (uintptr_t a = draw; a + 5 <= draw + kDrawLen; a++) {
        uint32_t imm = 0;
        std::memcpy(&imm, reinterpret_cast<const void*>(a + 1), 4);
        pushes += *reinterpret_cast<const BYTE*>(a) == 0x68 && imm == passVa;
    }
    std::printf("pass callback pushes in the draw: %d\n", pushes);
    Expect(pushes == kPushes, "the draw pushes the pass callback four times");
    FreeLibrary(h);
}

int main(int argc, char** argv) {
    using namespace FloorDrawGuard;
    static_assert(offsetof(Floor, buckets) == 0x27C && offsetof(Floor, bucketCount) == 0x280);
    static_assert(offsetof(Floor, buckets2) == 0x29C && offsetof(Floor, bucketCount2) == 0x2A0);
    static_assert(offsetof(Floor, listBegin) == 0x2E0 && offsetof(Floor, listCap) == 0x2E8);
    static_assert(offsetof(Node, value) == 8 && offsetof(Node, next) == 0x10);

    uint8_t pieceA[0x80] = {}, pieceB[0x80] = {}, freed[0x80] = {};
    Node nb, na;
    na.value = pieceA, na.next = &nb, nb.value = pieceB;
    Node* buckets[4] = {nullptr, &na, nullptr, reinterpret_cast<Node*>(&nb)}; // [count] = the end marker, never walked
    Floor floor;
    floor.buckets = buckets, floor.bucketCount = 3;
    const auto* f = reinterpret_cast<const uint8_t*>(&floor);
    Expect(PieceIsLive(f, pieceA) && PieceIsLive(f, pieceB), "pieces in the map are live");
    Expect(!PieceIsLive(f, freed), "a piece not in the map is not live");
    uint8_t pieceC[0x80] = {};
    Node nc;
    nc.value = pieceC;
    Node* buckets2[3] = {&nc, nullptr, &nc};
    Expect(!PieceIsLive(f, pieceC), "a piece of the second map is not found while that map is empty");
    floor.buckets2 = buckets2, floor.bucketCount2 = 2;
    Expect(PieceIsLive(f, pieceC), "a piece of the second map (+0x29C) is live");
    Expect(PieceIsLive(f, g_emptyPiece), "the empty piece passes (the draw skips it)");
    Floor empty;
    Expect(!PieceIsLive(reinterpret_cast<const uint8_t*>(&empty), pieceA), "a floor without a map has no live piece");

    g_free = &FakeFree, g_pass = &FakePass;
    const uint8_t* list[6] = {pieceA, freed, pieceB, freed, freed, freed};
    floor.listBegin = list, floor.listEnd = list + 3, floor.listCap = list + 5;
    Rebuilt(reinterpret_cast<uint8_t*>(&floor), nullptr);
    Expect(g_freed == 1, "the game's function runs once");
    bool all = true;
    for (int i = 0; i < 5; i++) all = all && list[i] == g_emptyPiece;
    Expect(all, "every slot up to the capacity points at the empty piece");
    Expect(list[5] == freed, "nothing is written past the capacity");
    Expect(*reinterpret_cast<const uint32_t*>(g_emptyPiece + 0x78) == 0, "the empty piece has no triangles");

    PassCtx live{f, pieceA}, dead{f, freed};
    CallAsGame(&live);
    Expect(g_drawn == 1, "a live piece is drawn");
    CallAsGame(&dead);
    Expect(g_drawn == 1 && g_skips.load() == 1, "a freed piece is not drawn");

    if (argc == 3 && std::strcmp(argv[1], "--exe") == 0) CheckExe(argv[2]);
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
