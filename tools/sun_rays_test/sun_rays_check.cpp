// Native D3D9 check of Window Sunlight's own pass (patches/sun_rays_patch.cpp up to its feature class): a room with two windows, an inner wall with a doorway,
// furniture, a plant and a Sim, drawn the way the game draws them (world matrices in the shaders' registers, int16 vertices, a sun shadow map round the
// camera). The same places on the floor are looked at from many cameras: their light must not depend on where the camera stands. No game files are used.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "sun_rays_pass.inc"
#include "sun_rays_report.inc"
#include "object_vs.h"
#include "stubs.h"
#include "../../framework/scene_copy.cpp"

// ---- the pretend game ----
constexpr UINT kW = 1280, kH = 720;
constexpr float kLotAt[3] = {1541.0f, 21.55f, 1052.0f};
IDirect3DDevice9* dev = nullptr;
IDirect3DTexture9 *sceneDepth = nullptr, *gameShadow = nullptr, *leafTex = nullptr, *grassTex = nullptr;
IDirect3DSurface9 *sceneDepthS = nullptr, *gameShadowS = nullptr, *scene = nullptr, *gameDummy = nullptr, *blobRt = nullptr, *readback = nullptr;
int checks = 0, failed = 0;
void Check(bool ok, const char* text) { checks++; if (!ok) failed++, std::printf("FAIL: %s\n", text); }

struct Mat { double m[16]; };
Mat Mul(const Mat& a, const Mat& b) { Mat r{}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) r.m[i * 4 + j] += a.m[i * 4 + k] * b.m[k * 4 + j]; return r; }
Mat Place(double x, double y, double z, double turn = 0.0) { // lot space -> world
    const double c = std::cos(turn), s = std::sin(turn);
    return {{c, 0, s, x + kLotAt[0], 0, 1, 0, y + kLotAt[1], -s, 0, c, z + kLotAt[2], 0, 0, 0, 1}};
}
void Unit(double v[3]) { const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); for (int i = 0; i < 3; i++) v[i] /= l; }
void Cross(const double a[3], const double b[3], double o[3]) { o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0]; }
struct Camera { double eye[3], at[3]; }; // lot space
Mat View(const Camera& c, double f = 1.6) {
    double z[3], x[3], y[3], e[3];
    for (int i = 0; i < 3; i++) z[i] = c.at[i] - c.eye[i], e[i] = c.eye[i] + kLotAt[i];
    Unit(z); const double up[3] = {0, 1, 0}; Cross(up, z, x); Unit(x); Cross(z, x, y);
    const double n = 0.25, fr = 3000.0, a = fr / (fr - n), asp = double(kW) / kH;
    const Mat v{{x[0], x[1], x[2], -(x[0] * e[0] + x[1] * e[1] + x[2] * e[2]), y[0], y[1], y[2], -(y[0] * e[0] + y[1] * e[1] + y[2] * e[2]), z[0], z[1], z[2], -(z[0] * e[0] + z[1] * e[1] + z[2] * e[2]), 0, 0, 0, 1}};
    const Mat p{{f / asp, 0, 0, 0, 0, f, 0, 0, 0, 0, a, -n * a, 0, 0, 1, 0}};
    return Mul(p, v);
}

// what the game calls: the callbacks first, then the device
void GameVs(IDirect3DVertexShader9* s) { D3D9Hooks::DeviceContext c{dev}; for (auto& h : Hooks::vs) h(c, s); dev->SetVertexShader(s); }
void GamePs(IDirect3DPixelShader9* s) { D3D9Hooks::DeviceContext c{dev}; for (auto& h : Hooks::ps) h(c, s); Hooks::boundPs = s; dev->SetPixelShader(s); }
void GameVsC(UINT at, const float* d, UINT n) { D3D9Hooks::DeviceContext c{dev}; OnVsConstants(c, at, d, n); dev->SetVertexShaderConstantF(at, d, n); }
void GamePsC(UINT at, const float* d, UINT n) { D3D9Hooks::DeviceContext c{dev}; 
#ifdef READS_PS_CONSTANTS // (a version of the pass from before it read the game's light from the sky)
    OnPsConstants(c, at, d, n);
#endif
    dev->SetPixelShaderConstantF(at, d, n);
}
void GameTex(DWORD s, IDirect3DBaseTexture9* t) { D3D9Hooks::DeviceContext c{dev}; OnSetTexture(c, s, t); dev->SetTexture(s, t); }
void GameRt(IDirect3DSurface9* s) { D3D9Hooks::DeviceContext c{dev}; for (auto& h : Hooks::rt) h(c, 0, s); dev->SetRenderTarget(0, s); }
void GameMatrix(UINT at, const Mat& m, UINT rows = 4) { float f[16]; for (int i = 0; i < 16; i++) f[i] = float(m.m[i]); GameVsC(at, f, rows); }

struct Shape {
    IDirect3DVertexBuffer9* vb = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    UINT stride = 0, verts = 0, tris = 0;
};
void GameDraw(const Shape& s) {
    D3D9Hooks::DeviceContext c{dev};
    dev->SetVertexDeclaration(s.decl); dev->SetStreamSource(0, s.vb, 0, s.stride); dev->SetIndices(s.ib);
    if (Hooks::Run(c, D3DPT_TRIANGLELIST, 0, 0, s.verts, 0, s.tris)) dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, s.verts, 0, s.tris);
}
bool nightLighting = false; // Night Lighting is on: it makes the scene's draws itself, with its own shader, and skips the game's
D3D9Hooks::HookAction NightLightingDraw(D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT b, UINT m, UINT n, UINT s, UINT p) {
    IDirect3DSurface9* rt = nullptr; dev->GetRenderTarget(0, &rt); if (rt) rt->Release();
    if (!nightLighting || rt != scene) return D3D9Hooks::HookAction::Continue;
    if (Hooks::Run(c, t, b, m, n, s, p, true)) dev->DrawIndexedPrimitive(t, b, m, n, s, p);
    return D3D9Hooks::HookAction::Skip;
}
struct Vert { double p[3], n[3], u = 0, v = 0; int bone = 0; };
struct Soup { std::vector<Vert> v; };
void Quad(Soup& s, const double a[3], const double u[3], const double v[3], int bone = 0) {
    double n[3]; Cross(u, v, n); Unit(n);
    const int id[6] = {0, 1, 3, 0, 3, 2};
    for (int i : id) { Vert t; for (int k = 0; k < 3; k++) t.p[k] = a[k] + ((i & 1) ? u[k] : 0) + ((i & 2) ? v[k] : 0), t.n[k] = n[k]; t.u = i & 1, t.v = (i >> 1) & 1, t.bone = bone; s.v.push_back(t); }
}
void Box(Soup& s, double x0, double y0, double z0, double x1, double y1, double z1, int bone = 0) {
    const double X[3] = {x1 - x0, 0, 0}, Y[3] = {0, y1 - y0, 0}, Z[3] = {0, 0, z1 - z0}, a[3] = {x0, y0, z0}, b[3] = {x1, y1, z1}, nX[3] = {x0 - x1, 0, 0}, nY[3] = {0, y0 - y1, 0}, nZ[3] = {0, 0, z0 - z1};
    Quad(s, a, Y, X, bone); Quad(s, a, X, Z, bone); Quad(s, a, Z, Y, bone); Quad(s, b, nX, nY, bone); Quad(s, b, nZ, nX, bone); Quad(s, b, nY, nZ, bone);
}
// an object as the game stores one: four int16 (xyz / w), then normal, uv and bone; or plain floats for the lot's own surfaces
Shape Make(const Soup& s, bool object) {
    Shape r;
    r.verts = UINT(s.v.size()), r.tris = r.verts / 3, r.stride = object ? 36 : 32;
    std::vector<unsigned char> d(size_t(r.verts) * r.stride);
    for (UINT i = 0; i < r.verts; i++) {
        const Vert& t = s.v[i]; unsigned char* p = &d[size_t(i) * r.stride]; float f[8] = {float(t.p[0]), float(t.p[1]), float(t.p[2]), float(t.n[0]), float(t.n[1]), float(t.n[2]), float(t.u), float(t.v)};
        if (object) { const short q[4] = {short(std::lround(t.p[0] * 4096)), short(std::lround(t.p[1] * 4096)), short(std::lround(t.p[2] * 4096)), 4096}; std::memcpy(p, q, 8); std::memcpy(p + 8, f + 3, 20); const unsigned char b[8] = {(unsigned char)t.bone, 0, 0, 0, 255, 0, 0, 0}; std::memcpy(p + 28, b, 8); }
        else std::memcpy(p, f, 32);
    }
    void* m = nullptr;
    dev->CreateVertexBuffer(UINT(d.size()), D3DUSAGE_WRITEONLY * 0, 0, D3DPOOL_MANAGED, &r.vb, nullptr); r.vb->Lock(0, 0, &m, 0); std::memcpy(m, d.data(), d.size()); r.vb->Unlock();
    dev->CreateIndexBuffer(r.verts * 2, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &r.ib, nullptr); r.ib->Lock(0, 0, &m, 0); for (UINT i = 0; i < r.verts; i++) static_cast<unsigned short*>(m)[i] = static_cast<unsigned short>(i); r.ib->Unlock();
    const D3DVERTEXELEMENT9 obj[] = {{0, 0, D3DDECLTYPE_SHORT4, 0, D3DDECLUSAGE_POSITION, 0}, {0, 8, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0}, {0, 20, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, {0, 28, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_BLENDINDICES, 0}, {0, 32, D3DDECLTYPE_UBYTE4N, 0, D3DDECLUSAGE_BLENDWEIGHT, 0}, D3DDECL_END()};
    const D3DVERTEXELEMENT9 flat[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0}, {0, 12, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0}, {0, 24, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END()};
    dev->CreateVertexDeclaration(object ? obj : flat, &r.decl);
    return r;
}

const char* kGameHlsl = R"(
float4 A[4] : register(c0);
float4 K[4] : register(c8);   float4 W[3] : register(c12);   // an object's own
float4 B[180] : register(c0); float4 V[4] : register(c180); float4 VW[3] : register(c184); // a posed one's
struct O { float4 p : POSITION; float3 n : TEXCOORD0; float2 uv : TEXCOORD1; };
float4 D4(float4 m[4], float4 p) { return float4(dot(m[0], p), dot(m[1], p), dot(m[2], p), dot(m[3], p)); }
O LotVs(float3 v : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) { O o; o.p = D4(A, float4(v, 1)); o.n = n; o.uv = uv; return o; }
O ObjVs(float4 v : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) { O o; float4 p = float4(v.xyz * (1.0 / v.w), 1); o.p = D4(K, p); o.n = float3(dot(W[0].xyz, n), dot(W[1].xyz, n), dot(W[2].xyz, n)); o.uv = uv; return o; }
float4 Posed(float4 v, int4 b) { float4 p = float4(v.xyz * (1.0 / v.w), 1); return float4(dot(B[b.x * 3], p), dot(B[b.x * 3 + 1], p), dot(B[b.x * 3 + 2], p), 1); }
O SimVs(float4 v : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0, int4 b : BLENDINDICES) { O o; o.p = D4(V, Posed(v, b)); o.n = float3(dot(VW[0].xyz, n), dot(VW[1].xyz, n), dot(VW[2].xyz, n)); o.uv = uv; return o; }
O SimTopVs(float4 v : POSITION, int4 b : BLENDINDICES) { O o; float4 p = Posed(v, b); float4 w = float4(dot(VW[0], p), dot(VW[1], p), dot(VW[2], p), 1); o.p = D4(V, w); o.n = 0; o.uv = 0; return o; }
O PartVs(float4 v : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0, float3 at : POSITION1, float3 turn : POSITION2) { // one of many in a draw (turn: cosine, climb along its length, sine), in a room: two rows read its light
  O o; float3 p = v.xyz * (1.0 / v.w); p = float3(p.x * turn.x - p.z * turn.z, p.y + p.x * turn.y, p.x * turn.z + p.z * turn.x) + at; o.p = D4(K, float4(p, 1)); o.n = float3(n.x * turn.x - n.z * turn.z, n.y, n.x * turn.z + n.z * turn.x); o.uv = float2(dot(W[0], float4(p, 1)), dot(W[1], float4(p, 1))); return o; }
struct G { float4 p : POSITION; float4 at : TEXCOORD0; float3 n : TEXCOORD1; }; // (glass: it needs its place on the screen too, so its position is worked out aside and copied)
G GlassVs(float4 v : POSITION, float3 n : NORMAL) { G o; float4 p = float4(v.xyz * (1.0 / v.w), 1); o.p = D4(K, p); o.at = float4(o.p.xy / o.p.w * 0.5 + 0.5, 0, 1) * o.p.w; o.n = float3(dot(W[0].xyz, n), dot(W[1].xyz, n), dot(W[2].xyz, n)); return o; }
G Glass2Vs(float4 v : POSITION, float3 n : NORMAL) { G o = GlassVs(v, n); o.n *= 1.01; return o; }
float4 C : register(c8);
sampler2D S : register(s0);
float4 Ps(float3 n : TEXCOORD0) : COLOR { return float4(C.rgb * (0.42 + 0.1 * n.y + 0.06 * n.x), 1); }
float4 GlassPs(float4 at : TEXCOORD0, float3 n : TEXCOORD1) : COLOR { return float4(0.7 + 0.1 * n.x, 0.8, 0.9, 0.0001 * at.w); }
float4 LeafPs(float2 uv : TEXCOORD1) : COLOR { return tex2D(S, uv) * C; }
float4 GrassPs(float2 uv : TEXCOORD1) : COLOR { return float4(tex2D(S, uv * 16).rgb * C.rgb, 1); }
)";
template <class S> S* Build(const char* entry, const char* target) {
    ID3DBlob *code = nullptr, *err = nullptr; S* r = nullptr;
    if (FAILED(D3DCompile(kGameHlsl, std::strlen(kGameHlsl), "game", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err))) { std::printf("%s: %s\n", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "?"); std::exit(2); }
    if constexpr (std::is_same_v<S, IDirect3DVertexShader9>) {
        const auto i = ObjectVs::Analyse(static_cast<const uint32_t*>(code->GetBufferPointer()), code->GetBufferSize() / 4);
        const std::string e = entry; const bool sims = e[0] == 'S';
        Check(e == "LotVs" || e == "PartVs" ? !i.ok : i.ok && i.clip == (sims ? 180 : 8) && i.skinned == sims && i.viaWorld == (e == "SimTopVs"), "an object's shader is read from its code, the lot's own is not one");
        dev->CreateVertexShader(static_cast<const DWORD*>(code->GetBufferPointer()), &r);
    } else dev->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()), &r);
    code->Release();
    return r;
}
IDirect3DVertexShader9 *lotVs, *objVs, *simVs, *simTopVs, *glassVs, *glass2Vs, *partVs;
IDirect3DPixelShader9 *plainPs, *leafPs, *glassPs, *grassPs, *partPs;

struct Thing { Shape shape; Mat at; float colour[4]; bool leaf = false; bool shown = true; bool glass = false; int wall = -1; bool og = false; double from = 0, to = 1e9; }; // wall: it stands in that one, and is not drawn while the camera's side cuts the wall away. og: of glass, but no window's. from, to: how far the camera is while the game draws this model of it
struct Wall { Shape shape; double p[3], n[3]; float colour[4]; bool cut = true, grass = false; }; // n: out of the room; not drawn when the camera is on that side of it
std::vector<Thing> things;
// stairs and railings: many copies of a mesh in one draw, their places (world) and turns in a second stream. The game deals them out to its draws, and fills its buffer, anew
struct Parts { Shape shape; std::vector<std::array<float, 6>> at; float colour[4]; bool shown = true; };
std::vector<Parts> parts;
IDirect3DVertexBuffer9* partsVb = nullptr;
int partsTurn = 0;
std::vector<Wall> walls;
Shape sim, outside, wallShade;
double simAt[3] = {4.7, 0, 4.5}, simTurn = 0.3, simArm = 0.0;
double toSun[3] = {0.35, 0.95, -0.75}, toMoon[3] = {-0.3, 0.7, -0.8}, lightNow[3] = {}; // (lightNow: the one the game has at this hour)
void GameClock(float hour, float riseBy = 0.0f, float setBy = 0.0f, float level = -1.0f) { std::memcpy(lightNow, Game::Clock(hour, toSun, toMoon, riseBy, setBy, level) ? Game::nightLight[1] != 0 ? Game::nightLight : toMoon : toSun, sizeof lightNow); }
bool effectOn = true;

// everything of the device the game could have set, to compare it before and after the pass
std::vector<DWORD> DeviceState() {
    std::vector<DWORD> v;
    const auto add = [&](const void* p, size_t n) { const DWORD* d = static_cast<const DWORD*>(p); v.insert(v.end(), d, d + n / 4); };
    const auto held = [&](IUnknown* u) { v.push_back(static_cast<DWORD>(reinterpret_cast<uintptr_t>(u))); if (u) u->Release(); };
    for (int i = 7; i < 210; i++) { DWORD x = 0; dev->GetRenderState(static_cast<D3DRENDERSTATETYPE>(i), &x); v.push_back(x); }
    for (int i = 0; i < 16; i++) { for (int k = 1; k < 14; k++) { DWORD x = 0; dev->GetSamplerState(i, static_cast<D3DSAMPLERSTATETYPE>(k), &x); v.push_back(x); } IDirect3DBaseTexture9* t = nullptr; dev->GetTexture(i, &t); held(t); }
    for (UINT i = 0; i < 4; i++) { IDirect3DVertexBuffer9* b = nullptr; UINT o = 0, st = 0, f = 0; dev->GetStreamSource(i, &b, &o, &st); dev->GetStreamSourceFreq(i, &f); held(b); v.insert(v.end(), {o, st, f}); }
    float vc[1024], pc[896]; dev->GetVertexShaderConstantF(0, vc, 256); dev->GetPixelShaderConstantF(0, pc, 224); add(vc, sizeof vc), add(pc, sizeof pc);
    IDirect3DVertexShader9* vs = nullptr; IDirect3DPixelShader9* ps = nullptr; IDirect3DVertexDeclaration9* vd = nullptr; IDirect3DIndexBuffer9* ib = nullptr; IDirect3DSurface9 *t = nullptr, *d = nullptr;
    dev->GetVertexShader(&vs), dev->GetPixelShader(&ps), dev->GetVertexDeclaration(&vd), dev->GetIndices(&ib), dev->GetRenderTarget(0, &t), dev->GetDepthStencilSurface(&d);
    held(vs), held(ps), held(vd), held(ib), held(t), held(d);
    D3DVIEWPORT9 vp{}; RECT sc{}; dev->GetViewport(&vp), dev->GetScissorRect(&sc); add(&vp, sizeof vp), add(&sc, sizeof sc);
    return v;
}
bool compareState = false;
int statesCompared = 0, statesChanged = 0;

void Look(const Camera& cam, const Mat& vp) {
    Hooks::Present();
    gGotSmat = false, gSmatCN = 0, WindowBars::NextFrame(Game::moving, Game::moving);
    const double L[3] = {lightNow[0], lightNow[1], lightNow[2]};
    // the game's sun shadow map: 15 m round what the camera looks at, the lot's roof and what stands outside
    double x[3], y[3]; const double up[3] = {0, 1, 0}; Cross(up, L, x); Unit(x); Cross(L, x, y);
    double c[3]; for (int i = 0; i < 3; i++) c[i] = cam.at[i] + kLotAt[i];
    const double r = 7.5, d = 60.0;
    Mat clip{{x[0] / r, x[1] / r, x[2] / r, 0, y[0] / r, y[1] / r, y[2] / r, 0, -L[0] / d, -L[1] / d, -L[2] / d, 0, 0, 0, 0, 1}}, uv = clip;
    for (int i = 0; i < 3; i++) clip.m[i * 4 + 3] = -(clip.m[i * 4] * c[0] + clip.m[i * 4 + 1] * c[1] + clip.m[i * 4 + 2] * c[2]) + (i == 2 ? 0.5 : 0.0);
    for (int i = 0; i < 4; i++) uv.m[i] = 0.5 * clip.m[i] + (i == 3 ? 0.5 : 0), uv.m[4 + i] = -0.5 * clip.m[4 + i] + (i == 3 ? 0.5 : 0), uv.m[8 + i] = clip.m[8 + i];
    dev->SetRenderState(D3DRS_ZENABLE, TRUE); dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE); dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE); dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    GameRt(gameDummy); dev->SetDepthStencilSurface(gameShadowS); dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1, 0);
    const Mat lotAt = Place(0, 0, 0);
    GameVs(lotVs); GamePs(plainPs);
    GameMatrix(0, clip); // (the draws themselves take it with the lot's place in it)
    dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, std::bit_cast<DWORD>(1.5f));
    GameMatrix(0, Mul(clip, lotAt)); GameDraw(outside);
    dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    // the Sim's own soft shadow: seen from straight above, into a small target
    const Mat simWorld = Place(simAt[0], simAt[1], simAt[2], simTurn);
    float bones[6 * 4] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, float(std::cos(simArm)), float(-std::sin(simArm)), float(1.35 * (1 - std::cos(simArm))), 0, float(std::sin(simArm)), float(std::cos(simArm)), float(-1.35 * std::sin(simArm))};
    const Mat top{{0.5, 0, 0, -0.5 * simWorld.m[3], 0, 0, 0.5, -0.5 * simWorld.m[11], 0, -0.1, 0, 0.1 * simWorld.m[7] + 0.5, 0, 0, 0, 1}};
    GameRt(blobRt); dev->SetDepthStencilSurface(nullptr);
    GameVs(simTopVs); GamePs(plainPs); GameVsC(0, bones, 6); GameMatrix(180, top); GameMatrix(184, simWorld, 3); GameDraw(sim);
    // the scene
    GameRt(scene); dev->SetDepthStencilSurface(sceneDepthS); dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF6080A0, 1, 0);
    const float light[8] = {1.0f, 0.9f, 0.7f, 1.0f, float(L[0]), float(L[1]), float(L[2]), 0.0f};
    GamePsC(0, light, 2);
    GameMatrix(0, uv); GameTex(5, gameShadow);
    const Mat lotClip = Mul(vp, lotAt);
    GameVs(lotVs); GamePs(plainPs); GameMatrix(0, lotClip);
    for (const Wall& w : walls) {
        const double side = (cam.eye[0] - w.p[0]) * w.n[0] + (cam.eye[1] - w.p[1]) * w.n[1] + (cam.eye[2] - w.p[2]) * w.n[2];
        if (w.cut && side > 0) continue;
        if (w.grass) GameTex(0, grassTex), GamePs(grassPs);
        dev->SetPixelShaderConstantF(8, w.colour, 1); GameDraw(w.shape);
        if (w.grass) GamePs(plainPs);
    }
    GameTex(0, leafTex);
    for (const Thing& t : things) {
        if (!t.shown) continue;
        { const double d = std::sqrt(std::pow(cam.eye[0] + kLotAt[0] - t.at.m[3], 2) + std::pow(cam.eye[1] + kLotAt[1] - t.at.m[7], 2) + std::pow(cam.eye[2] + kLotAt[2] - t.at.m[11], 2)); if (d < t.from || d >= t.to) continue; }
        if (t.wall >= 0) { const Wall& w = walls[t.wall]; if ((cam.eye[0] - w.p[0]) * w.n[0] + (cam.eye[1] - w.p[1]) * w.n[1] + (cam.eye[2] - w.p[2]) * w.n[2] > 0) continue; }
        const Mat all = Mul(vp, t.at); // (the game leaves out what is off the screen)
        const double w = all.m[15], cx = all.m[3], cy = all.m[7];
        if (w < -1.0 || std::fabs(cx) > w + 3.0 || std::fabs(cy) > w + 3.0) continue;
        GameVs(t.og ? glass2Vs : t.glass ? glassVs : objVs); GamePs(t.glass ? glassPs : t.leaf ? leafPs : plainPs); GameMatrix(8, all); GameMatrix(12, t.at, 3); dev->SetPixelShaderConstantF(8, t.colour, 1);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, t.leaf); dev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER); dev->SetRenderState(D3DRS_ALPHAREF, 128);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, t.glass), dev->SetRenderState(D3DRS_ZWRITEENABLE, !t.glass); dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA), dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        GameDraw(t.shape);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE), dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE), dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE), dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
    }
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    GameVs(partVs); GamePs(partPs); GameMatrix(8, vp);
    for (const Parts& p : parts) {
        const size_t all = p.at.size(), first = partsTurn++ % 3 + 1; // (the first draw takes one, two or three of them, the second the others)
        char* m = nullptr; partsVb->Lock(0, 0, reinterpret_cast<void**>(&m), D3DLOCK_DISCARD); // (a place, and a turn in half floats)
        for (size_t i = 0; i < all; i++, m += 20) { const auto& r = p.at[i]; uint16_t h[4] = {}; for (int k = 0; k < 3; k++) h[k] = uint16_t(RtLampProxy::Half(std::fabs(r[3 + k])) | (r[3 + k] < 0 ? 0x8000 : 0)); std::memcpy(m, r.data(), 12), std::memcpy(m + 12, h, 8); }
        partsVb->Unlock();
        for (size_t from = 0, n = std::min(first, all); p.shown && from < all; from += n, n = all - from) {
            static IDirect3DVertexDeclaration9* decl = nullptr;
            const D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_SHORT4, 0, D3DDECLUSAGE_POSITION, 0}, {0, 8, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0}, {0, 20, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, {1, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 1}, {1, 12, D3DDECLTYPE_FLOAT16_4, 0, D3DDECLUSAGE_POSITION, 2}, D3DDECL_END()};
            if (!decl) dev->CreateVertexDeclaration(el, &decl);
            dev->SetStreamSource(1, partsVb, UINT(from) * 20, 20); dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | UINT(n)); dev->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u); dev->SetPixelShaderConstantF(8, p.colour, 1);
            Shape s = p.shape; s.decl = decl; GameDraw(s);
            dev->SetStreamSourceFreq(0, 1); dev->SetStreamSourceFreq(1, 1); dev->SetStreamSource(1, nullptr, 0, 0);
        }
    }
    const float skin[4] = {0.9f, 0.5f, 0.45f, 1};
    GameVs(simVs); GamePs(plainPs); GameVsC(0, bones, 6); GameMatrix(180, Mul(vp, simWorld)); GameMatrix(184, simWorld, 3); dev->SetPixelShaderConstantF(8, skin, 1); GameDraw(sim);
    GameTex(5, nullptr);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) Game::vp[i][j] = float(vp.m[i * 4 + j]);
    if (!effectOn) return;
    const std::vector<DWORD> before = compareState ? DeviceState() : std::vector<DWORD>();
    DrawSunlight(dev);
    if (compareState) { const auto after = DeviceState(); statesCompared++; for (size_t i = 0; i < after.size(); i++) if (after[i] != before[i]) { if (!statesChanged++) std::printf("  state %zu: %08lX became %08lX\n", i, before[i], after[i]); } }
}

using Picture = std::vector<DWORD>;
Picture Shot(const Camera& cam, bool on) {
    effectOn = on;
    dev->BeginScene(); Look(cam, View(cam)); dev->EndScene();
    if (FAILED(dev->GetRenderTargetData(scene, readback)) || dev->TestCooperativeLevel() != D3D_OK) std::printf("DEVICE LOST: another program changed the display\n"), std::fflush(stdout), std::exit(3);
    D3DLOCKED_RECT lr{}; Picture p(kW * kH);
    readback->LockRect(&lr, nullptr, D3DLOCK_READONLY);
    for (UINT y = 0; y < kH; y++) std::memcpy(&p[size_t(y) * kW], static_cast<const char*>(lr.pBits) + size_t(y) * lr.Pitch, kW * 4);
    readback->UnlockRect();
    return p;
}
void Save(const std::string& name, const Picture& p) {
    if (name.empty()) return;
    BITMAPFILEHEADER f{}; BITMAPINFOHEADER b{}; f.bfType = 0x4D42; f.bfOffBits = sizeof f + sizeof b; f.bfSize = f.bfOffBits + kW * kH * 4;
    b.biSize = sizeof b; b.biWidth = kW; b.biHeight = -LONG(kH); b.biPlanes = 1; b.biBitCount = 32;
    if (FILE* o = std::fopen(name.c_str(), "wb")) std::fwrite(&f, sizeof f, 1, o), std::fwrite(&b, sizeof b, 1, o), std::fwrite(p.data(), 4, p.size(), o), std::fclose(o);
}
// the light at places of the floor (lot space), as a camera shows it: with / without - 1; below 0 where the place is hidden or off the screen
struct Spot { double x, y, z; };
std::vector<float> LightAt(const Camera& cam, const std::vector<Spot>& spots, const Picture& with, const Picture& without) {
    const Mat vp = View(cam); std::vector<float> r;
    for (const Spot& s : spots) {
        const double p[4] = {s.x + kLotAt[0], s.y + kLotAt[1], s.z + kLotAt[2], 1}; double q[4] = {};
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) q[i] += vp.m[i * 4 + j] * p[j];
        const double px = (q[0] / q[3] * 0.5 + 0.5) * kW, py = (0.5 - q[1] / q[3] * 0.5) * kH;
        float v = -1.0f;
        if (q[3] > 0.3 && px > 2 && py > 2 && px < kW - 2 && py < kH - 2) {
            const double fx = px - 0.5, fy = py - 0.5; const int x0 = int(fx), y0 = int(fy); double sum = 0; bool clear = true; // (between the four pixels round it)
            for (int k = 0; k < 4 && clear; k++) {
                const size_t i = size_t(y0 + (k >> 1)) * kW + size_t(x0 + (k & 1)); const double w = ((k & 1) ? fx - x0 : 1 - fx + x0) * ((k >> 1) ? fy - y0 : 1 - fy + y0);
                clear = (without[i] & 0xFFFFFF) == Game::floorColour, sum += w * ((with[i] >> 8) & 255); // (the floor itself, nothing before it)
            }
            if (clear) v = float(sum / ((Game::floorColour >> 8) & 255) - 1.0);
        }
        r.push_back(v);
    }
    return r;
}

int main(int argc, char** argv) {
    Game::verbose = std::getenv("SUN_RAYS_LOG") != nullptr;
    const std::string out = argc > 1 && std::strcmp(argv[1], "-") ? argv[1] : "", only = argc > 2 ? argv[2] : "";
    const HWND window = CreateWindowExW(0, L"STATIC", L"Window Sunlight check", WS_OVERLAPPED, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{}; pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = window; pp.BackBufferWidth = 64; pp.BackBufferHeight = 64; pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    if (!window || !d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev))) return std::printf("no device\n"), 2;
    constexpr D3DFORMAT kIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    if (FAILED(dev->CreateTexture(kW, kH, 1, D3DUSAGE_DEPTHSTENCIL, kIntz, D3DPOOL_DEFAULT, &sceneDepth, nullptr))) return std::printf("no INTZ depth on this card\n"), 2;
    sceneDepth->GetSurfaceLevel(0, &sceneDepthS);
    dev->CreateTexture(2048, 2048, 1, D3DUSAGE_DEPTHSTENCIL, D3DFMT_D24S8, D3DPOOL_DEFAULT, &gameShadow, nullptr); gameShadow->GetSurfaceLevel(0, &gameShadowS);
    dev->CreateRenderTarget(kW, kH, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &scene, nullptr);
    IDirect3DTexture9* sceneTex = nullptr; scene->Release(); dev->CreateTexture(kW, kH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &sceneTex, nullptr); sceneTex->GetSurfaceLevel(0, &scene);
    dev->CreateRenderTarget(2048, 2048, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &gameDummy, nullptr);
    dev->CreateRenderTarget(256, 256, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &blobRt, nullptr);
    dev->CreateOffscreenPlainSurface(kW, kH, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr);
    Game::depth = sceneDepth, Game::depthSurface = sceneDepthS;
    dev->CreateTexture(64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &leafTex, nullptr);
    { D3DLOCKED_RECT l; leafTex->LockRect(0, &l, nullptr, 0); for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { const int u = x % 16 - 8, v = y % 16 - 8; reinterpret_cast<DWORD*>(static_cast<char*>(l.pBits) + y * l.Pitch)[x] = u * u + v * v < 40 ? 0xFF408030 : 0x00408030; } leafTex->UnlockRect(0); }
    dev->CreateTexture(256, 256, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &grassTex, nullptr);
    { // blades: greens and yellows, each a couple of texels wide
        D3DLOCKED_RECT l; grassTex->LockRect(0, &l, nullptr, 0); unsigned r = 7; std::vector<float> n(256 * 256), m(n.size()); for (float& v : n) r = r * 1664525u + 1013904223u, v = float(r >> 16) / 65535.0f;
        for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { float s = 0; for (int i = 0; i < 9; i++) s += n[size_t((y + i / 3) & 255) * 256 + ((x + i % 3) & 255)] / 9; m[size_t(y) * 256 + x] = std::clamp(0.5f + 2.2f * (s - 0.5f), 0.0f, 1.0f); }
        for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { const float v = 0.45f + 0.55f * m[size_t(y) * 256 + x], w = m[size_t((y + 90) & 255) * 256 + ((x + 40) & 255)]; const auto b = [&](float c) { return DWORD(std::clamp(c * v, 0.0f, 1.0f) * 255.0f + 0.5f); }; reinterpret_cast<DWORD*>(static_cast<char*>(l.pBits) + y * l.Pitch)[x] = 0xFF000000 | b(0.55f + 0.35f * w) << 16 | b(0.9f) << 8 | b(0.22f); }
        grassTex->UnlockRect(0);
    }
    lotVs = Build<IDirect3DVertexShader9>("LotVs", "vs_2_0"), objVs = Build<IDirect3DVertexShader9>("ObjVs", "vs_2_0"), simVs = Build<IDirect3DVertexShader9>("SimVs", "vs_2_0"), simTopVs = Build<IDirect3DVertexShader9>("SimTopVs", "vs_2_0"), partVs = Build<IDirect3DVertexShader9>("PartVs", "vs_3_0");
    dev->CreateVertexBuffer(64 * 20, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &partsVb, nullptr);
    glassVs = Build<IDirect3DVertexShader9>("GlassVs", "vs_3_0"), glass2Vs = Build<IDirect3DVertexShader9>("Glass2Vs", "vs_3_0"), glassPs = Build<IDirect3DPixelShader9>("GlassPs", "ps_3_0");
    plainPs = Build<IDirect3DPixelShader9>("Ps", "ps_2_0"), leafPs = Build<IDirect3DPixelShader9>("LeafPs", "ps_2_0"), partPs = Build<IDirect3DPixelShader9>("Ps", "ps_3_0"), grassPs = Build<IDirect3DPixelShader9>("GrassPs", "ps_2_0");
    Unit(toSun), Unit(toMoon);

    // the lot: two rooms side by side (x 2..6 and 6..9, z 2..8), windows in the wall z = 2, a doorway between them, a roof, a porch over part of the second window
    auto lot = std::make_shared<RtLampProxy::Lot>();
    for (int i = 0; i < 3; i++) lot->worldToLot[3][i] = -kLotAt[i];
    RtLampProxy::Story st; st.w = st.h = 12; st.plane = 0; st.floorY.assign(144, 0.0f); st.roofed.assign(144, 0); st.ceil.assign(144, 1e9f);
    const auto edge = [&](float x0, float z0, float x1, float z1, float u0 = 0, float u1 = 0, float sill = 0, float head = 0, bool glass = true) {
        RtLampProxy::Edge e; e.x0 = x0, e.z0 = z0, e.x1 = x1, e.z1 = z1; if (u1 > u0) { e.open = true, e.glazed = glass, e.o.u0 = u0, e.o.u1 = u1, e.o.sill = sill; for (float& h : e.o.head) h = head; } st.edges.push_back(e);
        // the wall the scene shows: 0.16 m thick pieces round the opening
        const float dx = x1 - x0, dz = z1 - z0, l = std::sqrt(dx * dx + dz * dz), t = 0.08f; Soup s;
        const auto piece = [&](float a, float b, float y0, float y1) { if (b - a < 1e-3f || y1 - y0 < 1e-3f) return; if (dz == 0) Box(s, x0 + a * dx, y0, z0 - t, x0 + b * dx, y1, z0 + t); else Box(s, x0 - t, y0, z0 + a * dz, x0 + t, y1, z0 + b * dz); };
        if (u1 > u0) piece(0, u0, 0, 3), piece(u1, 1, 0, 3), piece(u0, u1, 0, sill), piece(u0, u1, head, 3); else piece(0, 1, 0, 3);
        Wall w{Make(s, false), {x0 + dx / 2, 1.5, z0 + dz / 2}, {dz / l, 0, -dx / l}, {0.85f, 0.83f, 0.78f, 1}}; const double in[3] = {5.5 - w.p[0], 0, 5 - w.p[2]};
        if (in[0] * w.n[0] + in[2] * w.n[2] > 0) for (double& n : w.n) n = -n;
        w.cut = !(x0 == 6.0f && x1 == 6.0f); walls.push_back(w);
    };
    edge(2, 2, 6, 2, 0.25f, 0.75f, 0.9f, 2.2f); edge(6, 2, 9, 2, 0.3f, 0.8f, 0.2f, 2.2f); edge(2, 8, 9, 8); edge(2, 2, 2, 8); edge(9, 2, 9, 8); edge(6, 2, 6, 8, 0.4f, 0.6f, 0, 2.1f, false);
    for (int z = 2; z < 8; z++) for (int x = 2; x < 9; x++) st.roofed[z * 12 + x] = 15, st.ceil[z * 12 + x] = 3.0f;
    lot->stories.push_back(st); Game::lot = lot;
    { Soup s; const double a[3] = {-6, 0, -6}, u[3] = {0, 0, 24}, v[3] = {24, 0, 0}; Quad(s, a, u, v); Wall w{Make(s, false), {0, 0, 0}, {0, -1, 0}, {0.55f, 0.55f, 0.55f, 1}}; w.cut = false; walls.push_back(w); }
    { Soup s; Box(s, 2, 3, 2, 9, 3.1, 8); Box(s, 7.6, 2.4, 0.3, 9.2, 2.5, 2); outside = Make(s, false); } // (the game's map: the roof, and a porch only the game knows)
    const auto thing = [&](const std::function<void(Soup&)>& f, double x, double y, double z, double turn, float r, float gg, float b, bool leaf = false) { Soup s; f(s); things.push_back({Make(s, true), Place(x, y, z, turn), {r, gg, b, 1}, leaf}); };
    thing([](Soup& s) { Box(s, -0.6, 0.68, -0.35, 0.6, 0.74, 0.35); for (int i = 0; i < 4; i++) { const double x = (i & 1) ? 0.53 : -0.57, z = (i & 2) ? 0.28 : -0.32; Box(s, x, 0, z, x + 0.05, 0.68, z + 0.05); } }, 3.6, 0, 3.4, 0.2, 0.6f, 0.4f, 0.25f);
    thing([](Soup& s) { Box(s, -0.9, 0.01, -1.1, 0.9, 0.025, 1.1); }, 4.3, 0, 3.9, 0, 0.55f, 0.2f, 0.25f);
    thing([](Soup& s) { Box(s, -0.8, 0, -0.4, 0.8, 0.42, 0.4); Box(s, -0.8, 0.42, 0.2, 0.8, 0.9, 0.4); }, 3.4, 0, 7.2, 0, 0.35f, 0.4f, 0.6f);
    thing([](Soup& s) { Box(s, -0.15, 0, -0.15, 0.15, 0.3, 0.15); }, 5.3, 0, 2.9, 0, 0.5f, 0.3f, 0.2f);
    thing([](Soup& s) { for (int i = 0; i < 3; i++) { const double t = i * 1.047, a[3] = {-0.4 * std::cos(t), 0.3, -0.4 * std::sin(t)}, u[3] = {0.8 * std::cos(t), 0, 0.8 * std::sin(t)}, v[3] = {0, 0.9, 0}; Quad(s, a, u, v); } }, 5.3, 0, 2.9, 0, 1, 1, 1, true);
    { Soup s; Box(s, -0.18, 0, -0.1, -0.03, 0.85, 0.1); Box(s, 0.03, 0, -0.1, 0.18, 0.85, 0.1); Box(s, -0.22, 0.85, -0.12, 0.22, 1.45, 0.12); Box(s, -0.11, 1.5, -0.11, 0.11, 1.75, 0.11); Box(s, 0.22, 0.75, -0.06, 0.33, 1.4, 0.06, 1); Box(s, -0.33, 0.75, -0.06, -0.22, 1.4, 0.06); sim = Make(s, true); }

    D3D9Hooks::RegisterDrawIndexedPrimitive("[LotLightBridge]", NightLightingDraw, D3D9Hooks::Priority::Normal); // (it is installed first)
    WindowBars::Register(kLogName); ObjectShadows::Register(kObjectsHook); ObjectShadows::Want(true);
#ifdef READS_REISSUED_DRAWS // (a version of the pass from before it stood ahead of Night Lighting)
    Hooks::observer = kLogName;
#endif
    nightLighting = std::getenv("SUN_RAYS_NIGHT") != nullptr;
    g.p = Params{.intensity = 0.9f, .softEdge = 0.05f, .patchLength = 0, .lightShafts = 0, .dustAmount = 0, .dustSpeed = 1, .dustFineness = 1.2f, .swayAmount = 1, .swaySpeed = 1, .glowSoftness = 0.5f, .glowStretch = 1.5f, .glowWarmth = 0.6f, .moonlight = 0, .lampsOutside = 0};
    Game::Sky(toSun);
    Game::Weather(1, 0, 0, 0), GameClock(13.0f);
    const Camera front{{4.4, 3.2, -1.2}, {4.4, 0.3, 4.2}}, inside{{4.6, 2.3, 7.4}, {4.2, 0.2, 3.4}}, high{{9.8, 6.5, 9.5}, {5.2, 0.0, 4.4}}, low{{2.5, 1.3, 6.5}, {4.6, 0.2, 3.2}}, second{{8.2, 2.4, 7.2}, {7.4, 0.2, 3.6}};
    for (int i = 0; i < 90; i++) { Shot(inside, true); Sleep(8); } // (the world counts as open after half a second, and meshes are read a few a frame)
    { const Picture q = Shot(high, false); const Mat v = View(high); double w[4] = {}; const double p[4] = {7.5 + kLotAt[0], kLotAt[1], 6.0 + kLotAt[2], 1}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) w[i] += v.m[i * 4 + j] * p[j]; Game::floorColour = q[size_t((0.5 - w[1] / w[3] * 0.5) * kH) * kW + size_t((w[0] / w[3] * 0.5 + 0.5) * kW)] & 0xFFFFFF; }

    std::printf("  %d windows, state %d, floor colour %06lX\n", g.rowCount, static_cast<int>(g.state), Game::floorColour);

#include "scenes.inc"
    // the pass gives back everything it holds when the game changes the resolution
    if (only.empty() || only == "reset") {
        g.p.softGlow = g.p.lightShafts = g.p.dustAmount = 0.6f; settled(inside); OnPreReset(dev);
        Check(SunRays::DiagText().size() > 20, "the report can be written while nothing is read");
        const Picture again = settled(inside); float most = 0; for (const float v : LightAt(inside, spots, again, Shot(inside, false))) most = std::max(most, v);
        Check(most > 0.5f, "after a device reset the windows are read again"); settled(inside); OnPreReset(dev);
        Game::depth = nullptr, Game::depthSurface = nullptr;
        for (IUnknown* u : std::initializer_list<IUnknown*>{sceneDepthS, sceneDepth, gameShadowS, gameShadow, scene, sceneTex, gameDummy, blobRt, partsVb}) u->Release();
        dev->SetRenderTarget(0, nullptr);
        for (int i = 0; i < 16; i++) dev->SetTexture(i, nullptr);
        IDirect3DSurface9* own = nullptr; dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &own); dev->SetRenderTarget(0, own); own->Release(); dev->SetDepthStencilSurface(nullptr);
        const HRESULT hr = dev->Reset(&pp);
        Check(hr == D3D_OK, "nothing is held across a device reset");
    }
    std::printf("%s: %d checks, %d failed\n", failed ? "FAILED" : "PASS", checks, failed);
    return failed ? 1 : 0;
}
