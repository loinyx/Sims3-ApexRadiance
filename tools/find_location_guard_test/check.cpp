// Find location guard (features/find_location_guard.cpp) offline checks:
//   1. the pattern found once is patched to test esi,esi / je to the game's NULL check, with the same target as the je
//      it replaces; a pattern found twice is not patched;
//   2. --exe <TS3W.exe>: the pattern matches once in the file and the patched je lands on test esi,esi / je.
//   check.exe [--exe <TS3W.exe>]
#include "../../features/find_location_guard.cpp"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace ApexLog { void Write(Level, const std::string&, const std::source_location&) noexcept {} }

static std::vector<BYTE> g_image;
static int g_writes = 0;
namespace MemPatch {
bool GetModuleInfo(HMODULE, BYTE** base, size_t* size) {
    *base = g_image.data();
    *size = g_image.size();
    return true;
}
bool WriteCodeBatchSuspended(const CodeWrite* w, size_t n) {
    for (size_t i = 0; i < n; i++) std::memcpy(reinterpret_cast<void*>(w[i].address), w[i].bytes, w[i].count);
    g_writes += static_cast<int>(n);
    return true;
}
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

static const BYTE kSig[] = {0x3B, 0x75, 0x08, 0x0F, 0x84, 0x94, 0x00, 0x00, 0x00, 0x83, 0x7D, 0x50, 0x00, 0x74, 0x30, 0x83,
                            0x7D, 0x54, 0x00, 0x74, 0x2A, 0x33, 0xC0, 0x39, 0x45, 0x54, 0x7E, 0x23, 0x8B, 0x4E, 0x08};

// After the patch at sig+15: test esi,esi; je rel8 landing where the old je (sig+19, 74 2A) landed; nop nop; xor eax,eax
static bool PatchedAt(const BYTE* s) {
    const BYTE* p = s + 15;
    const bool shape = p[0] == 0x85 && p[1] == 0xF6 && p[2] == 0x74 && p[4] == 0x90 && p[5] == 0x90 && p[6] == 0x33;
    return shape && (15 + 4 + p[3]) == (19 + 2 + 0x2A) && (13 + 2 + 0x30) == (19 + 2 + 0x2A);
}

int main(int argc, char** argv) {
    g_image.assign(256, 0xCC);
    std::memcpy(g_image.data() + 40, kSig, sizeof kSig);
    FindLocationGuard::Install();
    Expect(g_writes == 1 && PatchedAt(g_image.data() + 40), "pattern found once: test esi,esi / je to the game's NULL check");

    g_image.assign(256, 0xCC);
    std::memcpy(g_image.data() + 20, kSig, sizeof kSig);
    std::memcpy(g_image.data() + 120, kSig, sizeof kSig);
    g_writes = 0;
    FindLocationGuard::Install();
    Expect(g_writes == 0, "pattern found twice: not patched");

    if (argc == 3 && std::strcmp(argv[1], "--exe") == 0) {
        std::ifstream f(argv[2], std::ios::binary);
        g_image.assign(std::istreambuf_iterator<char>(f), {});
        g_writes = 0;
        const auto* at = static_cast<const BYTE*>(nullptr);
        for (size_t i = 0; i + sizeof kSig <= g_image.size() && !at; i++)
            if (std::memcmp(g_image.data() + i, kSig, sizeof kSig) == 0) at = g_image.data() + i;
        if (at) std::printf("     pattern at file offset %#zx\n", static_cast<size_t>(at - g_image.data()));
        FindLocationGuard::Install();
        Expect(at && g_writes == 1 && PatchedAt(at), "--exe: pattern found once and patched");
    }
    std::printf(g_fail ? "%d check(s) failed\n" : "all checks pass\n", g_fail);
    return g_fail ? 1 : 0;
}
