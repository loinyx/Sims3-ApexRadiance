#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: furniture and Sims shadows inside the patches. The game draws every object that casts a shadow into its
// own sun shadow map; each such draw of a known object shader (ids seen on Steam 1.67.2, unverified here) is drawn a second time into a
// 2048 x 2048 depth map seen from the sun, around the point the camera looks at: the draw's clip matrix goes back to the model's world matrix
// through the game's shadow matrix, then on into that map. The Sims come from the scene's draws, through the camera's inverse. The patch shader
// compares each floor point's depth in that map.
//
// Render thread only. Draws made here go straight to the device (CallOriginal*), so no other Apex callback sees them.
#include "apex_log.h"
#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"
#include "post_scene.h"
#include "window_bars.h"
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>

namespace ObjectShadows {

constexpr UINT kMapSize = 2048;
constexpr D3DFORMAT kIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

struct Kind {
    uint32_t vs;
    int reg; // the first of the four registers that hold the draw's clip matrix
};
constexpr Kind kKinds[] = {{0xC3F2EB1Cu, 8}, {0x085ED794u, 8}, {0xBB45849Cu, 8}, {0xB92922E5u, 12}, {0x3667E9D7u, 12}, {0x645FA597u, 0},
                           {0xCC57A9BFu, 0}, {0x078C02E8u, 4}, {0x13B0A175u, 188}, {0x81098938u, 188}, {0xF382F399u, 188},
                           {0x5F876748u, 188}, {0xEE69A189u, 188}}; // the last two: found from the log of the scene's draws near the camera's target (unverified)
// more object shaders of the game's shadow pass, whose clip matrix register is not known: it is searched for (unverified)
constexpr uint32_t kSearchedVs[] = {0xE7215BF1u, 0x4BEA3029u, 0xD9EC5210u, 0xFA0AA0CAu, 0x19C6F0B4u, 0x813032CDu, 0x7CE2A871u};
// the vertex shader of the shadow pass that keeps its coordinates relative to an origin (c4): its c0..c3 give the pass's matrix. Its own shapes
// sit on a whole-metre grid (wall and fence pieces, which would block a window's own light), so they are not drawn again
constexpr uint32_t kShadowGridVs = 0x1EB1B244u;
constexpr uint32_t kInputsFrames = 60; // the replays stop this many frames after the pass last ran (the feature idle, no shared depth, a night without patches)
constexpr uint32_t kSimVs[] = {0x13B0A175u, 0x81098938u, 0xF382F399u};
constexpr int kSimReg = 188; // (their row of kKinds)

struct State {
    bool wanted = false; // Sun Rays asks for the maps this frame
    uint32_t frame = 0;  // counts Present calls
    // inputs, set by the pass each frame for the next one
    bool haveInputs = false;
    uint32_t inputsFrame = 0;
    float sunDir[3] = {0, 1, 0};
    double centre[3] = {};
    // the map
    bool tried = false, resourcesOk = false;
    IDirect3DTexture9* tex = nullptr;
    IDirect3DSurface9 *depth = nullptr, *dummy = nullptr;
    float sm[12] = {}; // world -> (u, v, depth in 0..1), three rows of (x y z w)
    uint32_t mapFrame = 0xFFFFFFFFu;
    uint32_t mapDraws = 0;
    bool sceneRt = false; // the target now set is the scene's
    // the game's own shadow pass: the matrices it set this frame (world -> its shadow map)
    struct GameMat {
        float m[12];
        double inv[16]; // the shadow map's clip space back to the world
    };
    GameMat gms[6] = {};
    int gmN = 0;
    uint32_t gmFrame = 0xFFFFFFFFu;
    std::unordered_map<uint32_t, int> regOf; // the clip matrix register that worked for a shader
    double shInv[16] = {}; // the game's shadow pass: its clip space back to the world, read from the constants of its shape draws (c0..c3 and the origin c4)
    bool shInvOk = false;
    uint32_t shInvFrame = 0xFFFFFFFFu;
};
inline State s;

inline bool MapReady() { return s.resourcesOk && s.mapFrame == s.frame && s.mapDraws > 0; }
inline const float* Matrix() { return s.sm; } // three rows of four
inline IDirect3DTexture9* MapTexture() { return s.tex; }
inline void Want(bool on) { s.wanted = on; }
inline bool Wanted() { return s.wanted; }

// The pass ran a short time ago (its maps are read)
inline bool InputsFresh() { return s.haveInputs && s.frame - s.inputsFrame <= kInputsFrames; }
// The pass tells where the sun is and where the camera looks, for the draws of the next frame
inline void SetInputs(const float sunDir[3], const double centre[3]) {
    for (int i = 0; i < 3; i++) s.sunDir[i] = sunDir[i], s.centre[i] = centre[i];
    s.haveInputs = true;
    s.inputsFrame = s.frame;
}

inline void Release() {
    auto rel = [](auto*& p) { if (p) p->Release(); p = nullptr; };
    rel(s.depth);
    rel(s.dummy);
    rel(s.tex);
    s.tried = s.resourcesOk = false;
    s.mapFrame = 0xFFFFFFFFu;
    s.gmN = 0;
    s.regOf.clear();
    s.shInvOk = false;
    s.sceneRt = false;
}

inline bool CreateMap(IDirect3DDevice9* dev) {
    if (s.tried) return s.resourcesOk;
    s.tried = true;
    const bool ok = SUCCEEDED(dev->CreateTexture(kMapSize, kMapSize, 1, D3DUSAGE_DEPTHSTENCIL, kIntz, D3DPOOL_DEFAULT, &s.tex, nullptr)) && s.tex &&
                    SUCCEEDED(s.tex->GetSurfaceLevel(0, &s.depth)) && s.depth &&
                    SUCCEEDED(dev->CreateRenderTarget(kMapSize, kMapSize, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s.dummy, nullptr)) && s.dummy;
    if (!ok) {
        LOG_WARNING("[ObjectShadows] the sun-view depth map could not be made");
        auto rel = [](auto*& p) { if (p) p->Release(); p = nullptr; };
        rel(s.depth);
        rel(s.dummy);
        rel(s.tex);
        return false;
    }
    s.resourcesOk = true;
    LOG_INFO("[ObjectShadows] the sun-view depth map was made (2048 x 2048)");
    return true;
}

inline bool Inv4(const double m[16], double out[16]) {
    double a[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) a[i][j] = m[i * 4 + j], a[i][j + 4] = i == j;
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-14) return false;
        if (p != c)
            for (int j = 0; j < 8; j++) std::swap(a[p][j], a[c][j]);
        const double d = 1.0 / a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] *= d;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) out[i * 4 + j] = a[i][j + 4];
    return true;
}

// The matrix of the sun's view for this frame (a box 20 m wide and 40 m deep around the point the camera looks at)
inline void FrameMatrix() {
    constexpr double R = 10.0, D = 40.0;
    double L[3] = {s.sunDir[0], s.sunDir[1], s.sunDir[2]};
    double rt[3] = {L[2], 0.0, -L[0]};
    double n = rt[0] * rt[0] + rt[2] * rt[2];
    if (n < 1e-6) rt[0] = 1.0, rt[2] = 0.0, n = 1.0;
    n = 1.0 / std::sqrt(n);
    rt[0] *= n, rt[2] *= n;
    const double up[3] = {L[1] * rt[2] - L[2] * rt[1], L[2] * rt[0] - L[0] * rt[2], L[0] * rt[1] - L[1] * rt[0]};
    const double cr = s.centre[0] * rt[0] + s.centre[1] * rt[1] + s.centre[2] * rt[2];
    const double cu = s.centre[0] * up[0] + s.centre[1] * up[1] + s.centre[2] * up[2];
    const double cl = s.centre[0] * L[0] + s.centre[1] * L[1] + s.centre[2] * L[2];
    for (int i = 0; i < 3; i++) {
        s.sm[i] = static_cast<float>(0.5 / R * rt[i]);
        s.sm[4 + i] = static_cast<float>(-0.5 / R * up[i]);
        s.sm[8 + i] = static_cast<float>(-L[i] / (2.0 * D));
    }
    s.sm[3] = static_cast<float>(0.5 - 0.5 * cr / R);
    s.sm[7] = static_cast<float>(0.5 + 0.5 * cu / R);
    s.sm[11] = static_cast<float>(0.5 + cl / (2.0 * D));
}

struct StateGuard { // the render states a replayed draw changes, put back as they were
    IDirect3DDevice9* dev;
    static constexpr D3DRENDERSTATETYPE kRs[12] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS, D3DRS_ALPHATESTENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_FILLMODE};
    DWORD old[12] = {};
    explicit StateGuard(IDirect3DDevice9* d) : dev(d) {
        for (int i = 0; i < 12; i++) dev->GetRenderState(kRs[i], &old[i]);
    }
    ~StateGuard() {
        for (int i = 0; i < 12; i++) dev->SetRenderState(kRs[i], old[i]);
    }
};

// The game draws its furniture shapes instanced (stream 0 holds the shape, a stream with per-instance data holds each copy's position and turn).
// A replay draws one copy at a time, each with its own piece of the instance data, so it does not rely on the instancing state being replayed.
inline void DrawEachInstance(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    UINT f0 = 1;
    dev->GetStreamSourceFreq(0, &f0);
    const UINT count = f0 & 0x3FFFFFFFu;
    if (!(f0 & D3DSTREAMSOURCE_INDEXEDDATA) || count < 2 || count > 512) {
        D3D9Hooks::CallOriginalDrawIndexedPrimitive(dev, type, bvi, minV, numV, start, prims);
        return;
    }
    struct Src {
        UINT stream, off, stride;
        IDirect3DVertexBuffer9* vb;
    } src[4];
    int n = 0;
    for (UINT st = 1; st < 8 && n < 4; st++) {
        UINT f = 1;
        dev->GetStreamSourceFreq(st, &f);
        if (!(f & D3DSTREAMSOURCE_INSTANCEDATA)) continue;
        Src c{st, 0, 0, nullptr};
        if (FAILED(dev->GetStreamSource(st, &c.vb, &c.off, &c.stride)) || !c.vb || c.stride == 0) {
            if (c.vb) c.vb->Release();
            continue;
        }
        src[n++] = c;
    }
    if (n == 0) {
        D3D9Hooks::CallOriginalDrawIndexedPrimitive(dev, type, bvi, minV, numV, start, prims);
        return;
    }
    dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 1u);
    for (UINT i = 0; i < count; i++) {
        for (int k = 0; k < n; k++) dev->SetStreamSource(src[k].stream, src[k].vb, src[k].off + i * src[k].stride, src[k].stride);
        D3D9Hooks::CallOriginalDrawIndexedPrimitive(dev, type, bvi, minV, numV, start, prims);
    }
    for (int k = 0; k < n; k++) {
        dev->SetStreamSource(src[k].stream, src[k].vb, src[k].off, src[k].stride);
        src[k].vb->Release();
    }
    dev->SetStreamSourceFreq(0, f0);
}

inline void Replay(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, int reg, const double* ivp) {
    if (!CreateMap(dev)) return;
    if (s.mapFrame != s.frame) FrameMatrix();
    // the new clip matrix: world -> map clip, applied to the model (the camera's inverse takes the draw's own clip matrix back to the model)
    double SM[16] = {};
    SM[0] = 2.0 * s.sm[0], SM[1] = 2.0 * s.sm[1], SM[2] = 2.0 * s.sm[2], SM[3] = 2.0 * s.sm[3] - 1.0;
    SM[4] = -2.0 * s.sm[4], SM[5] = -2.0 * s.sm[5], SM[6] = -2.0 * s.sm[6], SM[7] = 1.0 - 2.0 * s.sm[7];
    SM[8] = s.sm[8], SM[9] = s.sm[9], SM[10] = s.sm[10], SM[11] = s.sm[11];
    SM[15] = 1.0;
    // the draw's own clip matrix, read from the device (the game or another Apex feature may have set it by a route no hook saw)
    float cur[16] = {};
    if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(reg), cur, 4))) return;
    double T[16], N[16];
    const float* mm = cur;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double a = 0;
            for (int k = 0; k < 4; k++) a += ivp[i * 4 + k] * mm[k * 4 + j];
            T[i * 4 + j] = a;
        }
    float nf[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double a = 0;
            for (int k = 0; k < 4; k++) a += SM[i * 4 + k] * T[k * 4 + j];
            N[i * 4 + j] = a;
            nf[i * 4 + j] = static_cast<float>(a);
            if (!std::isfinite(nf[i * 4 + j])) return;
        }

    D3D9Hooks::SettleDeferredShaders(dev);
    IDirect3DSurface9 *rt0 = nullptr, *ds0 = nullptr;
    IDirect3DPixelShader9* ps0 = D3D9Hooks::BoundPixelShader(dev);
    if (ps0) ps0->AddRef();
    D3DVIEWPORT9 vp0{};
    RECT sc0{}; // (a render target change resets it, as it does the viewport)
    if (FAILED(dev->GetRenderTarget(0, &rt0)) || !rt0 || FAILED(dev->GetViewport(&vp0)) || FAILED(dev->GetScissorRect(&sc0))) {
        if (rt0) rt0->Release();
        if (ps0) ps0->Release();
        return;
    }
    const HRESULT dr = ExtraHooks::RawGetDepthStencilSurface(dev, &ds0);
    (void)dr;
    {
        StateGuard guard(dev);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, s.dummy);
        ExtraHooks::RawSetDepthStencilSurface(dev, s.depth);
        const D3DVIEWPORT9 vpMap = {0, 0, kMapSize, kMapSize, 0.0f, 1.0f};
        D3D9Hooks::CallOriginalSetViewport(dev, &vpMap);
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_DEPTHBIAS, 0); // (the game's shadow pass keeps its own depth bias set; a shape drawn here must not take it)
        dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        if (s.mapFrame != s.frame) {
            s.mapFrame = s.frame;
            s.mapDraws = 0;
            dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        }
        D3D9Hooks::CallOriginalSetPixelShader(dev, nullptr);
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, static_cast<UINT>(reg), nf, 4);
        DrawEachInstance(dev, type, bvi, minV, numV, start, prims);
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, static_cast<UINT>(reg), cur, 4);
        D3D9Hooks::CallOriginalSetPixelShader(dev, ps0);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, rt0);
        ExtraHooks::RawSetDepthStencilSurface(dev, ds0);
        D3D9Hooks::CallOriginalSetViewport(dev, &vp0);
        dev->SetScissorRect(&sc0);
    }
    s.mapDraws++;
    if (rt0) rt0->Release();
    if (ds0) ds0->Release();
    if (ps0) ps0->Release();
}

inline D3D9Hooks::HookAction OnSetRt(D3D9Hooks::DeviceContext&, DWORD index, IDirect3DSurface9* surf) {
    if (index != 0) return D3D9Hooks::HookAction::Continue;
    D3DSURFACE_DESC d{};
    s.sceneRt = surf && SUCCEEDED(surf->GetDesc(&d)) && d.Width >= WindowBars::kMinSceneWidth && d.Width != d.Height && (d.Usage & D3DUSAGE_RENDERTARGET) != 0; // (the shadow map is square)
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnPresent(D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
    s.frame++;
    return D3D9Hooks::HookAction::Continue;
}

// The game's shadow matrix as a 4 x 4 clip matrix (x = 2u - 1, y = 1 - 2v, z = depth) and its inverse.
inline bool GameClipInverse(const float m[12], double inv[16]) {
    double G[16] = {};
    G[0] = 2.0 * m[0], G[1] = 2.0 * m[1], G[2] = 2.0 * m[2], G[3] = 2.0 * m[3] - 1.0;
    G[4] = -2.0 * m[4], G[5] = -2.0 * m[5], G[6] = -2.0 * m[6], G[7] = 1.0 - 2.0 * m[7];
    G[8] = m[8], G[9] = m[9], G[10] = m[10], G[11] = m[11];
    G[15] = 1.0;
    return Inv4(G, inv);
}

// A world-to-shadow-map matrix the game set (its c0..c2, c3 = 0 0 0 1), as the pass sees it set: the last six distinct ones are kept (the game may not set it again while the camera stands still).
inline void NoteGameMatrix(const float c[12]) {
    // the game sets three or four of these a frame (one for each of its sun shadow maps, the last one set is the one the draws that follow use):
    // the list is this frame's, kept as it is when a frame sets none
    if (s.gmFrame != s.frame) s.gmFrame = s.frame, s.gmN = 0;
    for (int i = 0; i < s.gmN; i++) {
        bool same = true;
        for (int k = 0; k < 12 && same; k++) same = std::fabs(s.gms[i].m[k] - c[k]) <= 1.0e-6f * std::fabs(c[k]) + 1.0e-9f;
        if (same) {
            if (i != s.gmN - 1) std::swap(s.gms[i], s.gms[s.gmN - 1]); // (set again: it is the one in use now)
            return;
        }
    }
    State::GameMat gm;
    std::memcpy(gm.m, c, sizeof gm.m);
    if (!GameClipInverse(c, gm.inv)) return;
    if (s.gmN < 6) s.gms[s.gmN++] = gm;
}

// True when the depth surface now bound is the game's shadow map (a square depth target of 2048 or more, not ours).
inline bool InGameShadowPass(IDirect3DDevice9* dev) {
    IDirect3DSurface9* ds = nullptr;
    if (FAILED(ExtraHooks::RawGetDepthStencilSurface(dev, &ds)) || !ds) return false;
    D3DSURFACE_DESC d{};
    const bool r = SUCCEEDED(ds->GetDesc(&d)) && d.Width == d.Height && d.Width >= 2048 && ds != s.depth;
    ds->Release();
    return r;
}

// Is `cur` (four registers, a clip matrix of the game's shadow pass) a world matrix of about unit scale once taken back through `inv`?
inline bool WorldMatrixOk(const double inv[16], const float* cur, double lo = 0.9, double hi = 1.1) {
    double T[16];
    for (int i = 3; i >= 0; i--) { // (the last row first: it turns down almost every block)
        for (int j = 0; j < 4; j++) {
            double a = 0;
            for (int k = 0; k < 4; k++) a += inv[i * 4 + k] * cur[k * 4 + j];
            T[i * 4 + j] = a;
        }
        if (i == 3 && (std::fabs(T[12]) > 0.02 || std::fabs(T[13]) > 0.02 || std::fabs(T[14]) > 0.02 || std::fabs(T[15] - 1.0) > 0.02)) return false;
    }
    for (int c = 0; c < 3; c++) {
        const double len = std::sqrt(T[c] * T[c] + T[4 + c] * T[4 + c] + T[8 + c] * T[8 + c]);
        if (!(len > lo && len < hi)) return false;
    }
    return true;
}

inline bool IsOneOf(uint32_t vs, const uint32_t* ids, size_t n) { return std::find(ids, ids + n, vs) != ids + n; }

// A draw of the game's own sun shadow pass: an object that casts a shadow, and nothing else, is drawn again into our map
inline void ShadowPassDraw(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, uint32_t vs) {
    int known = -1;
    for (const Kind& k : kKinds)
        if (k.vs == vs) known = k.reg;
    const bool grid = vs == kShadowGridVs;
    if (known < 0 && !grid && !IsOneOf(vs, kSearchedVs, std::size(kSearchedVs))) return;
    if (s.gmN == 0 || (grid && s.shInvFrame == s.frame) || !InGameShadowPass(dev)) return;
    float k[200 * 4];
    if (FAILED(dev->GetVertexShaderConstantF(0, k, 200))) return;
    if (grid) {
        // this shader puts a vertex at (the object's position - c4) + its rotated shape and multiplies that by c0..c3: so the pass's world -> clip
        // matrix is c0..c3 applied to a position taken relative to c4
        if (std::fabs(k[19] - 1.0f) > 0.01f) return;
        double G[16];
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 3; j++) G[i * 4 + j] = k[i * 4 + j];
            G[i * 4 + 3] = k[i * 4 + 3] - (k[i * 4] * k[16] + k[i * 4 + 1] * k[17] + k[i * 4 + 2] * k[18]);
        }
        s.shInvFrame = s.frame;
        s.shInvOk = Inv4(G, s.shInv);
        return;
    }
    // the matrix of the pass this draw belongs to: the one read from the grid shapes, else the newest one set first; the register: the known one,
    // the one that worked for this shader, else the first block of four that is a sane world matrix through it
    const int on = s.shInvOk ? 1 : s.gmN;
    for (int oi = 0; oi < on; oi++) {
        const double* gmInv = s.shInvOk ? s.shInv : s.gms[on - 1 - oi].inv;
        const auto kept = s.regOf.find(vs);
        int reg = -1;
        // the matrix of the right shadow map leaves the model at its own scale (a different map of the game's shows it scaled)
        if (known >= 0 && WorldMatrixOk(gmInv, &k[known * 4])) reg = known;
        if (reg < 0 && kept != s.regOf.end() && WorldMatrixOk(gmInv, &k[kept->second * 4])) reg = kept->second;
        for (int r = 0; reg < 0 && r + 4 <= 200; r++)
            if (WorldMatrixOk(gmInv, &k[r * 4])) reg = r;
        if (reg < 0) continue;
        s.regOf[vs] = reg;
        Replay(dev, type, bvi, minV, numV, start, prims, reg, gmInv);
        return;
    }
}

inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (!s.wanted || !InputsFresh() || type != D3DPT_TRIANGLELIST) return D3D9Hooks::HookAction::Continue;
    const uint32_t vs = WindowBars::CurVs();
    if (vs == 0) return D3D9Hooks::HookAction::Continue;
    if (!s.sceneRt) ShadowPassDraw(ctx.device, type, bvi, minV, numV, start, prims, vs);
    else if (IsOneOf(vs, kSimVs, std::size(kSimVs))) { // (the Sims come from the scene: the shadow pass has not given their draws yet)
        double ivp[16];
        if (WindowBars::CameraInverse(ivp)) Replay(ctx.device, type, bvi, minV, numV, start, prims, kSimReg, ivp);
    }
    return D3D9Hooks::HookAction::Continue;
}

inline void Register(const char* name) {
    D3D9Hooks::RegisterSetRenderTarget(name, [](D3D9Hooks::DeviceContext& c, DWORD i, IDirect3DSurface9* sf) { return OnSetRt(c, i, sf); });
    D3D9Hooks::RegisterPresent(name, [](D3D9Hooks::DeviceContext& c, const RECT* a, const RECT* b, HWND h, const RGNDATA* r) { return OnPresent(c, a, b, h, r); });
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT bv, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, bv, mn, nv, st, pr); });
}

} // namespace ObjectShadows
