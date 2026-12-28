// Sun Shadows soft edges (SunShadows::RewritePs, features/sun_shadows.cpp), offline over the game's shaders. Read-only:
// prints to stdout, writes no file.
//   check.exe <Shaders_Win32.precomp>
// Every unique ps_3_0 pixel shader that reads the sun shadow map (s5) goes through the real rewrite:
//  - counted as rewritten (and how many by their own depth test: a plain texld, add, cmp), or left by reason;
//  - every rewritten one assembles (D3DDisassemble, then D3DAssemble: the validator) within 512 slots, and still does with
//    the Banding Fix's dither (ShaderPatches::AddDither) on top.
// Every ExteriorWall ps_3_0 that reads s5 (shaders/wall_lamp_table.h): rewritten with the wall widening, and its outdoor
// scale copy (ShaderPatches::PatchWallScale) rewritten and widened too.
// A new shader at the address of a freed rewritten one answers GetFunction with its own code.
// Fails when a shader is left past the rewrite's limits, no own depth test is found, or any check fails.
// Linked with /FORCE:UNRESOLVED: the feature's game hooks, menu and settings are never called here.
#include "../../features/sun_shadows.cpp"
#include "../../shaders/wall_lamp_table.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>

bool g_creating = false; // (the device makes a pixel shader)
namespace D3D9Hooks { bool CreatingPixelShader() { return g_creating; } void SetPixelShaderRewrite(PixelShaderRewrite, PixelShaderMade, PixelShaderFirstBind) {} bool RewritingGameShader() { return true; } void NewPixelShaderGeneration() {} }
PatchRegistration::PatchRegistration(PatchFactory, FeatureInfo) {}
namespace ApexLog { void Write(Level, const std::string&, const std::source_location&) noexcept {} }
namespace NightLighting { bool NaturalSims() { return false; } bool BodyHairFix() { return false; } bool SimsLoaded() { return true; } }

namespace {
int g_checks = 0, g_failures = 0;
void Check(bool ok, const std::string& what) {
    g_checks++;
    if (!ok && ++g_failures < 40) std::printf("  FAIL %s\n", what.c_str());
}

// ---- Shaders_Win32.precomp (docs/engine/shaders.md): every PSHD blob of the SHDB chunk, once ----
std::vector<DWORD> Trim(const unsigned char* p, size_t n) {
    for (size_t k = 0; k + 4 <= std::min<size_t>(n, 12); k += 4) {
        DWORD v;
        std::memcpy(&v, p + k, 4);
        if ((v & 0xFFFE0000u) != 0xFFFE0000u) continue;
        for (size_t j = k + 4; j + 4 <= n;) {
            DWORD tok;
            std::memcpy(&tok, p + j, 4);
            if (tok == 0x0000FFFFu) {
                std::vector<DWORD> c((j + 4 - k) / 4);
                std::memcpy(c.data(), p + k, c.size() * 4);
                return c;
            }
            j += ((tok & 0xFFFF) == 0xFFFE) ? 4 + 4 * ((tok >> 16) & 0x7FFF) : 4 + 4 * ((tok >> 24) & 0xF);
        }
    }
    return {};
}
std::vector<std::vector<DWORD>> LoadPixelShaders(const std::vector<unsigned char>& d) {
    std::vector<std::vector<DWORD>> out;
    std::set<std::pair<size_t, uint32_t>> seen;
    size_t shdb = std::string::npos;
    for (size_t i = 0; i + 8 <= d.size() && shdb == std::string::npos; i++)
        if (std::memcmp(&d[i], "SHDB", 4) == 0) shdb = i;
    if (shdb == std::string::npos) return out;
    uint32_t size;
    std::memcpy(&size, &d[shdb + 4], 4);
    const size_t end = std::min(d.size(), shdb + 8 + size);
    for (size_t j = shdb + 8; j + 8 <= end;) {
        const bool ps = std::memcmp(&d[j], "PSHD", 4) == 0;
        if (!ps && std::memcmp(&d[j], "VSHD", 4) != 0) { j++; continue; }
        uint32_t n;
        std::memcpy(&n, &d[j + 4], 4);
        if (ps) {
            std::vector<DWORD> c = Trim(&d[j + 8], std::min<size_t>(n, d.size() - j - 8));
            if (!c.empty() && seen.insert({c.size(), ShaderHash(c.data(), c.size() * 4)}).second) out.push_back(std::move(c));
        }
        j += 8 + n;
    }
    return out;
}

// ---- the validator: disassemble, then assemble the text again ----
using AssembleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, UINT, ID3DBlob**, ID3DBlob**);
AssembleFn g_assemble = nullptr;
std::string Valid(const std::vector<DWORD>& code) { // "" when it assembles within 512 slots, else why not
    ID3DBlob* text = nullptr;
    if (FAILED(D3DDisassemble(code.data(), code.size() * 4, 0, nullptr, &text))) return "does not disassemble";
    const std::string s(static_cast<const char*>(text->GetBufferPointer()), text->GetBufferSize());
    text->Release();
    std::smatch m;
    if (std::regex_search(s, m, std::regex("approximately (\\d+) instruction slots used")) && std::stoi(m[1]) > 512) return "over 512 slots";
    ID3DBlob *bin = nullptr, *err = nullptr;
    const HRESULT hr = g_assemble(s.data(), s.size(), nullptr, nullptr, nullptr, 0, &bin, &err);
    std::string why = err ? std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize()) : std::string();
    if (bin) bin->Release();
    if (err) err->Release();
    return SUCCEEDED(hr) ? std::string() : "does not assemble: " + why.substr(0, 160);
}

bool IsWall(const std::vector<DWORD>& c) {
    const size_t bytes = c.size() * 4;
    return std::any_of(std::begin(kWallLampTable), std::end(kWallLampTable),
                       [&](const WallLampEntry& e) { return e.size == bytes && ShaderHash(c.data(), bytes) == e.hash; });
}
} // namespace

// ---- A new shader at the address of a freed rewritten one: its size and code are its own from its first GetFunction, which
// the RTX Remix bridge calls inside CreatePixelShader. The old answer (the freed shader's) sent the server a cut shader ----
struct FakePs : IDirect3DPixelShader9 {
    std::vector<DWORD> code;
    explicit FakePs(std::vector<DWORD> c) : code(std::move(c)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9**) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetFunction(void* data, UINT* size) override {
        if (data) std::memcpy(data, code.data(), code.size() * 4);
        *size = static_cast<UINT>(code.size() * 4);
        return D3D_OK;
    }
};
std::vector<DWORD> Asked(IDirect3DPixelShader9* volatile ps) { // (volatile: through the vtable, as the bridge calls it)
    UINT size = 0;
    if (FAILED(ps->GetFunction(nullptr, &size))) return {};
    std::vector<DWORD> code(size / 4);
    return SUCCEEDED(ps->GetFunction(code.data(), &size)) ? code : std::vector<DWORD>{};
}
void CheckReusedAddress(const std::vector<DWORD>& game, const std::vector<DWORD>& rewritten) {
    alignas(FakePs) static unsigned char place[sizeof(FakePs)];
    auto make = [&](const std::vector<DWORD>& code) { return new (place) FakePs(code); };
    FakePs* ps = make(rewritten);
    SunShadows::ShaderMade(ps, game.data(), true);
    Check(Asked(ps) == game && SunShadows::Rewritten(ps), "a rewritten shader answers with the game's code");
    ps->~FakePs();
    std::vector<DWORD> other = rewritten; // as long as the freed one, another shader
    other[other.size() / 2] ^= 1;
    ps = make(other);
    Check(Asked(ps) == other, "a new shader as long as the freed one answers with its own code");
    ps->~FakePs();
    ps = make(rewritten);
    SunShadows::ShaderMade(ps, game.data(), true);
    ps->~FakePs();
    ps = make(rewritten); // the same code made again there, as when Lighting is turned off and on
    g_creating = true;
    Check(Asked(ps) == rewritten, "a shader made again at its old address answers with the device's code while it is made");
    g_creating = false;
    SunShadows::ShaderMade(ps, game.data(), true);
    Check(Asked(ps) == game, "and with the game's code once it is made");
    ps->~FakePs();
    const std::vector<DWORD> shorter(rewritten.begin(), rewritten.begin() + rewritten.size() / 3);
    ps = make(shorter);
    Check(Asked(ps) == shorter && !SunShadows::Rewritten(ps), "a new shader of another size answers with its own code");
    ps->~FakePs();
}

int main(int argc, char** argv) {
    if (argc < 2) { std::puts("usage: check <Shaders_Win32.precomp>"); return 2; }
    std::ifstream f(argv[1], std::ios::binary);
    const std::vector<unsigned char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const auto shaders = LoadPixelShaders(data);
    g_assemble = reinterpret_cast<AssembleFn>(GetProcAddress(LoadLibraryW(L"d3dcompiler_47.dll"), "D3DAssemble"));
    if (shaders.empty() || !g_assemble) { std::puts("FAIL: no pixel shaders read, or no D3DAssemble"); return 1; }
    using namespace SunShadows;
    g_softWanted = true, g_softSession = 1, g_naturalSession = 0, g_bodyHairSession = 0;
    int receivers = 0, rewritten = 0, walls = 0, wallCopies = 0;
    for (const auto& c : shaders) {
        if (c[0] != 0xFFFF0300) { std::vector<DWORD> none; RewriteSoft(c.data(), none); continue; } // counts the ps_2_x receivers
        if (!ReadsShadowMap(c.data())) continue;
        receivers++;
        const uint32_t widened = g_wallsWidened;
        std::vector<DWORD> out;
        if (!RewritePs(c.data(), out)) {
            Check(!IsWall(c), std::format("an ExteriorWall shader ({} bytes) is left as the game's", c.size() * 4));
            continue;
        }
        rewritten++;
        const std::string hash = std::format("{:08X}", ShaderHash(c.data(), c.size() * 4));
        const std::string why = Valid(out);
        Check(why.empty(), "rewritten " + hash + ": " + why);
        if (rewritten == 1) CheckReusedAddress(c, out);
        std::vector<DWORD> dithered = out;
        if (ShaderPatches::AddDither(dithered) == ShaderPatches::DitherResult::Ok) Check(Valid(dithered).empty(), "rewritten + dither " + hash);
        if (!IsWall(c)) continue;
        walls++;
        Check(g_wallsWidened == widened + 1, "wall " + hash + " widened");
        std::vector<DWORD> copy = c, copyOut;
        ShaderPatches::WallScalePatch wp;
        if (!ShaderPatches::PatchWallScale(copy, wp)) continue;
        wallCopies++;
        const uint32_t w2 = g_wallsWidened;
        Check(RewritePs(copy.data(), copyOut), "wall copy " + hash + " rewritten");
        Check(g_wallsWidened == w2 + 1, "wall copy " + hash + " widened");
        Check(Valid(copyOut).empty(), "wall copy " + hash + ": " + Valid(copyOut));
        if (ShaderPatches::AddDither(copyOut) == ShaderPatches::DitherResult::Ok) Check(Valid(copyOut).empty(), "wall copy + dither " + hash);
    }
    Check(g_skipped == 0, std::format("{} shaders left past the rewrite's limits", g_skipped.load()));
    Check(g_depthTests > 0, "own depth tests found");
    Check(walls > 0 && wallCopies > 0, "ExteriorWall shaders found");
    std::printf("ps_3_0 s5 receivers %d: rewritten %d (%u by their own depth test), past the limits %u, another shadow test %u; "
                "ps_2_x receivers %u (not softened); ExteriorWall %d, outdoor scale copies %d; baked mins %u, walls widened %u\n",
                receivers, rewritten, g_depthTests.load(), g_skipped.load(), g_otherForm.load(), g_ps2Left.load(), walls, wallCopies,
                g_bakedDarkened.load(), g_wallsWidened.load());
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
