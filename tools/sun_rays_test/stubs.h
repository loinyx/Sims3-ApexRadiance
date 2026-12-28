// What Window Sunlight's pass takes from the rest of the mod, for the check beside it: the callbacks are kept and called by the pretend game, the device is
// called directly, and the sky object is a block of memory with the fields the pass reads.
#pragma once
namespace Hooks {
struct Draw { std::string name; D3D9Hooks::DrawIndexedPrimitiveHook hook; int priority; };
inline std::vector<Draw> draw; // in the order the mod's chain runs them: by priority, then by who came first
inline std::string observer; // the name that also sees the draws another callback makes itself (D3D9Hooks::ObserveReissuedDraws)
inline std::vector<D3D9Hooks::SetRenderTargetHook> rt;
inline std::vector<D3D9Hooks::SetPixelShaderHook> ps;
inline std::vector<D3D9Hooks::SetVertexShaderHook> vs;
inline std::vector<D3D9Hooks::PresentHook> present;
inline IDirect3DPixelShader9* boundPs = nullptr;
inline void Present() { D3D9Hooks::DeviceContext c{}; for (auto& h : present) h(c, nullptr, nullptr, nullptr, nullptr); }
}
namespace Hooks {
// One draw through the chain, true when the device is still to make it: a callback that made it itself skips the rest. again: made by a callback, only the observer sees it
inline bool Run(D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT b, UINT m, UINT n, UINT s, UINT p, bool again = false) {
    for (auto& d : draw)
        if ((!again || d.name == observer) && d.hook(c, t, b, m, n, s, p) != D3D9Hooks::HookAction::Continue) return false;
    return true;
}
}
namespace Game {
inline IDirect3DTexture9* depth = nullptr;
inline IDirect3DSurface9* depthSurface = nullptr;
inline std::shared_ptr<const RtLampProxy::Lot> lot;
inline uint32_t lotGen = 1;
inline int shownStory = 9;
inline bool moving = false; // the player has a window in hand
inline float vp[4][4] = {};
inline DWORD floorColour = 0;
inline unsigned char root[0x400], mgr[0x400], sky[0xC00], world[0x100], weather[0xA00];
inline uintptr_t rootAt = 0;
inline bool verbose = false, lampOn = false; // (one lamp, at lampAt in the world)
inline float lampAt[3] = {}, lampPower = 4.0f; // (its light at a metre, about a ceiling lamp's in the game)
inline int lampRoom = 0, lampStory = 0;
inline double nightLight[3] = {}; // the game's own light by night, where it does not stand in the moon's place (0: it does)
template <class T> void Put(unsigned char* at, T v) { std::memcpy(at, &v, sizeof v); }
inline void Sky(const double toSun[3]) {
    rootAt = reinterpret_cast<uintptr_t>(root);
    Put(root + 0x1C0, reinterpret_cast<uintptr_t>(mgr));
    Put(mgr + 0xD0, reinterpret_cast<uintptr_t>(sky) + 0x210);
    Put(sky + 0x1F4, reinterpret_cast<uintptr_t>(mgr));
    Put(sky + 0x9C4, 6.5f), Put(sky + 0x9D0, 0.5f), Put(sky + 0x990, 18.0f), Put(sky + 0x9C0, 0.25f); // (6:00 and 18:45 without a season)
    for (int i = 0; i < 3; i++) Put(sky + 0x6B0 + 4 * i, float(toSun[i]));
    Put(sky + 0x21C, reinterpret_cast<uintptr_t>(world)), Put(world + 0x74, reinterpret_cast<uintptr_t>(weather));
}
// The sunlight's colour as the game mixed it, and how much of each weather there is (clear, partly cloudy, overcast, stormy, the world's own)
inline void Light(float r, float g, float b) { const float c[3] = {r, g, b}; for (int i = 0; i < 3; i++) Put(sky + 0x800 + 4 * i, c[i]), Put(sky + 0x810 + 4 * i, c[i]); }
inline void Weather(float clear, float partly, float overcast, float stormy) {
    const float p[5] = {clear, partly, overcast, stormy, 0.0f};
    for (int i = 0; i < 5; i++) Put(weather + 0x840 + 4 * i, p[i]);
    Put(weather + 0x14, clear + partly + overcast + stormy);
}
// The clock, the season's part of the two edges, the light the game takes at that hour and its smooth night. True at night
inline bool Clock(float hour, const double toSun[3], const double toMoon[3], float riseBy = 0.0f, float setBy = 0.0f, float level = -1.0f) {
    const bool night = hour < 6.0f + riseBy || hour > 18.75f + setBy;
    Put(mgr + 0xB4, hour), Put(sky + 0x974, riseBy), Put(sky + 0x978, setBy);
    Put(sky + 0x780, level >= 0.0f ? level : night ? 1.0f : 0.0f), Put(mgr + 0xF0, level >= 0.0f ? level : night ? 1.0f : 0.0f);
    for (int i = 0; i < 3; i++) {
        Put(sky + 0x6B0 + 4 * i, float(toSun[i])), Put(sky + 0x6C0 + 4 * i, float(toMoon[i]));
        Put(sky + 0x7F0 + 4 * i, float((night ? nightLight[1] != 0 ? nightLight : toMoon : toSun)[i])), Put(sky + 0x820 + 4 * i, float((night ? toMoon : toSun)[i]));
    }
    if (night) Light(0.19f, 0.22f, 0.38f); else Light(1.0f, 0.9f, 0.75f);
    return night;
}
}
namespace LotLightBridge {
bool ReadInstances(IDirect3DVertexBuffer9* vb, unsigned off, unsigned n, bool wait, std::vector<unsigned char>& out) {
    void* p = nullptr;
    if (FAILED(vb->Lock(off, n, &p, D3DLOCK_READONLY | (wait ? 0 : D3DLOCK_DONOTWAIT))) || !p) return false;
    out.assign(static_cast<const unsigned char*>(p), static_cast<const unsigned char*>(p) + n);
    return vb->Unlock(), true;
}
}
namespace ApexLog {
void Write(Level, const std::string& s, const std::source_location&) noexcept { if (Game::verbose) std::printf("  log: %s\n", s.c_str()); }
bool DebugOn() noexcept { return false; }
}
namespace HookGuard {
void Note(const char*) noexcept {}
void NoteAt(const char*, const void*) noexcept {}
}
namespace D3D9Hooks {
bool RegisterPresent(const std::string&, PresentHook h, Priority) { Hooks::present.push_back(h); return true; }
bool RegisterSetRenderTarget(const std::string&, SetRenderTargetHook h, Priority) { Hooks::rt.push_back(h); return true; }
bool RegisterDrawIndexedPrimitive(const std::string& n, DrawIndexedPrimitiveHook h, Priority p) { auto at = Hooks::draw.begin(); while (at != Hooks::draw.end() && at->priority <= int(p)) ++at; Hooks::draw.insert(at, {n, h, int(p)}); return true; }
bool RegisterSetPixelShader(const std::string&, SetPixelShaderHook h, Priority) { Hooks::ps.push_back(h); return true; }
bool RegisterSetVertexShader(const std::string&, SetVertexShaderHook h, Priority) { Hooks::vs.push_back(h); return true; }
void UnregisterAll(const std::string&) {}
IDirect3DPixelShader9* BoundPixelShader(IDirect3DDevice9*) { return Hooks::boundPs; }
IDirect3DVertexShader9* BoundVertexShader(IDirect3DDevice9* d) { IDirect3DVertexShader9* s = nullptr; d->GetVertexShader(&s); if (s) s->Release(); return s; }
IDirect3DBaseTexture9* BoundTexture(IDirect3DDevice9* d, DWORD i) { IDirect3DBaseTexture9* t = nullptr; d->GetTexture(i, &t); if (t) t->Release(); return t; }
void SettleDeferredShaders(IDirect3DDevice9*) {}
HRESULT CallOriginalSetRenderTarget(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) { return d->SetRenderTarget(i, s); }
HRESULT CallOriginalSetViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* v) { return d->SetViewport(v); }
HRESULT CallOriginalDrawIndexedPrimitive(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT m, UINT n, UINT s, UINT p) { return d->DrawIndexedPrimitive(t, b, m, n, s, p); }
HRESULT CallOriginalDrawPrimitive(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT p) { return d->DrawPrimitive(t, s, p); }
HRESULT CallOriginalSetVertexShaderConstantF(IDirect3DDevice9* d, UINT s, const float* f, UINT n) { return d->SetVertexShaderConstantF(s, f, n); }
HRESULT CallOriginalSetPixelShaderConstantF(IDirect3DDevice9* d, UINT s, const float* f, UINT n) { return d->SetPixelShaderConstantF(s, f, n); }
HRESULT CallOriginalSetPixelShader(IDirect3DDevice9* d, IDirect3DPixelShader9* s) { return d->SetPixelShader(s); }
HRESULT CallOriginalSetVertexShader(IDirect3DDevice9* d, IDirect3DVertexShader9* s) { return d->SetVertexShader(s); }
HRESULT CallOriginalSetTexture(IDirect3DDevice9* d, DWORD i, IDirect3DBaseTexture9* t) { return d->SetTexture(i, t); }
HRESULT CallOriginalCreateVertexShader(IDirect3DDevice9* d, const DWORD* f, IDirect3DVertexShader9** s) { return d->CreateVertexShader(f, s); }
HRESULT CallOriginalCreatePixelShader(IDirect3DDevice9* d, const DWORD* f, IDirect3DPixelShader9** s) { return d->CreatePixelShader(f, s); }
}
namespace ExtraHooks {
HRESULT RawSetDepthStencilSurface(IDirect3DDevice9* d, IDirect3DSurface9* s) { return d->SetDepthStencilSurface(s); }
HRESULT RawGetDepthStencilSurface(IDirect3DDevice9* d, IDirect3DSurface9** s) { return d->GetDepthStencilSurface(s); }
void UseVertexInputSetLast(IDirect3DVertexDeclaration9*&, DWORD&) {}
}
namespace CrashReport { void ThreadStart() {} }
namespace DepthShare {
IDirect3DTexture9* Texture() { return Game::depth; }
IDirect3DSurface9* Surface() { return Game::depthSurface; }
void SetInternalPass(bool) {}
bool InternalPass() { return false; }
void Request(bool) {}
std::string Status() { return {}; }
}
namespace PostScene {
bool RecentCameraViewProj(float out[4][4]) { std::memcpy(out, Game::vp, sizeof Game::vp); return true; }
int DepthWritesThisFrame() { return 100; }
int DepthWritesLastFrame() { return 100; }
bool Counting() { return false; }
void Add(int, Effect, bool) {}
void Remove(Effect) {}
void WantCamera(bool, bool) {}
void WantRebuiltCamera(bool) {}
}
namespace GameAddr {
uintptr_t Get(Id id) { return id == Id::RootPtr ? reinterpret_cast<uintptr_t>(&Game::rootAt) : 0; }
bool Have(std::initializer_list<Id>, std::string*) { return true; }
}
namespace RtOutdoorLamps {
std::shared_ptr<const RtLampProxy::Lot> ProxyLot(uint32_t& gen, uint32_t* walls, int* shown) {
    gen = Game::lotGen;
    if (shown) *shown = Game::shownStory;
    if (walls) *walls = Game::lotGen;
    return Game::lot;
}
bool WindowsMoving() { return Game::moving; }
bool WindowInHand() { return Game::moving; }
bool OwnLotLaw(uintptr_t, GpuLampLaw::Lamp& l) { l = GpuLampLaw::Lamp{}, l.W = Game::lampPower; for (int i = 0; i < 3; i++) l.pos[i] = Game::lampAt[i], l.colour[i] = 1.0f; return Game::lampOn; }
}
namespace OutdoorDelta { void BasementLamps(std::vector<LotLamp>& v) { if (Game::lampOn && Game::lampStory < 0) v.push_back(LotLamp{}), v.back().light = 1, v.back().home = Game::lampRoom, v.back().story = Game::lampStory; }
uint32_t LotLamps(std::vector<LotLamp>& v, std::vector<uintptr_t>*) { if (Game::lampOn && Game::lampStory >= 0) v.push_back(LotLamp{}), v.back().light = 1, v.back().home = Game::lampRoom; return Game::lampOn; } }
namespace Rooms { inline float glow = 1, beam = 1; inline int solved = 0; } // the share of the window's light the rooms were last told to keep, and how often they were lit again
namespace LevelLightShare { void SetWindowGlow(float v) { Rooms::glow = v; } void SetWindowBeam(float v) { Rooms::beam = v; } void WantPanes(bool) {} }
namespace NightLighting { void RefreshAll(const char*, bool, bool) { Rooms::solved++; } }
namespace ShaderCache {
std::vector<Desc>& All() { static std::vector<Desc> all; return all; }
Id Add(Desc d) { All().push_back(std::move(d)); return static_cast<Id>(All().size() - 1); }
bool PrecompileComplete() { return true; }
bool Bytecode(Id id, std::vector<DWORD>& out, std::string* error) {
    const Desc& s = All()[static_cast<size_t>(id)];
    std::vector<D3D_SHADER_MACRO> m;
    for (const auto& [k, v] : s.macros) m.push_back({k.c_str(), v.c_str()});
    m.push_back({nullptr, nullptr});
    ID3DBlob *code = nullptr, *err = nullptr;
    if (FAILED(D3DCompile(s.source.data(), s.source.size(), s.sourceName, m.data(), nullptr, s.entry, s.target, s.flags, 0, &code, &err))) {
        std::printf("%s: %s\n", s.tag, err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        if (error) *error = "compile";
        return false;
    }
    out.assign(static_cast<const DWORD*>(code->GetBufferPointer()), static_cast<const DWORD*>(code->GetBufferPointer()) + code->GetBufferSize() / 4);
    code->Release();
    return true;
}
Result CreatePixelShader(IDirect3DDevice9* d, Id id, IDirect3DPixelShader9** out, std::string* error) {
    std::vector<DWORD> code;
    if (!Bytecode(id, code, error)) return Result::CompileFailed;
    return SUCCEEDED(d->CreatePixelShader(code.data(), out)) ? Result::Ok : Result::CreateFailed;
}
}
