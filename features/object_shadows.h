#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: furniture and Sims shadows inside the patches, and a mask of the Sims, the method of the TS3Rays mod (its "own sun-view depth
// map" and "sim mask"). Every scene draw of an object's vertex shader (the ids that mod found on Steam 1.67.2: unverified here) is drawn a
// second time into a 2048 x 2048 depth map seen from the sun, around the point the camera looks at, by replacing the draw's clip matrix with
// one that maps the object into that map (the camera's inverse view-projection takes the clip matrix back to the model's world matrix first).
// The patch shader compares each floor point's depth in that map. Sims are also drawn into a screen-sized mask, tested against the scene's
// depth, so the shader can tell a Sim's pixels from the floor.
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
constexpr uint32_t kGlassPs = 0x638E868Au;
constexpr D3DFORMAT kIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

struct Kind {
    uint32_t vs;
    int reg; // the first of the four registers that hold the draw's clip matrix
};
constexpr Kind kKinds[] = {{0xC3F2EB1Cu, 8}, {0x085ED794u, 8}, {0xBB45849Cu, 8}, {0xB92922E5u, 12}, {0x3667E9D7u, 12}, {0x645FA597u, 0},
                           {0xCC57A9BFu, 0}, {0x078C02E8u, 4}, {0x13B0A175u, 188}, {0x81098938u, 188}, {0xF382F399u, 188},
                           {0x5F876748u, 188}, {0xEE69A189u, 188}}; // the last two: found from the log of the scene's draws near the camera's target (unverified)
// ids found in the table of the older TS3Rays.asi beside the eleven above (their registers are not known: the clip matrix is searched for; unverified)
constexpr uint32_t kOlderExtra[] = {0xE7215BF1u, 0x4BEA3029u, 0xD9EC5210u, 0xFA0AA0CAu, 0x19C6F0B4u, 0x813032CDu, 0x7CE2A871u};
// the vertex shader the game's shadow pass draws the furniture's simplified shapes with (about 40 draws of 100 triangles a frame in a lit room;
// from the log of the shadow pass: its clip matrix holds the camera's position, the objects' own matrices lie in the vertices)
constexpr uint32_t kShadowFurnitureVs[] = {0x1EB1B244u};
// the shadow pass's shader with a model matrix of its own in the constants per object (about 30 draws of several hundred triangles a frame)
constexpr bool kReplayGridShapes = false;
constexpr uint32_t kShadowObjectVs[] = {0u}; // (2305ef21, tried: its shapes lay all over the map and put nothing under the plants)
constexpr uint32_t kSimVs[] = {0x13B0A175u, 0x81098938u, 0xF382F399u};

struct State {
    bool wanted = false; // Sun Rays asks for the maps this frame
    uint32_t frame = 0;  // counts Present calls
    // inputs, set by the pass each frame for the next one
    bool haveInputs = false;
    float sunDir[3] = {0, 1, 0};
    double centre[3] = {};
    // the map
    bool tried = false, resourcesOk = false;
    IDirect3DTexture9* tex = nullptr;
    IDirect3DSurface9 *depth = nullptr, *dummy = nullptr;
    float sm[12] = {}; // world -> (u, v, depth in 0..1), three rows of (x y z w)
    uint32_t mapFrame = 0xFFFFFFFFu;
    uint32_t mapDraws = 0, lastDraws = 0;
    // the Sims mask
    bool simTried = false;
    IDirect3DTexture9* simTex = nullptr;
    IDirect3DSurface9* simRt = nullptr;
    IDirect3DPixelShader9* simPs = nullptr;
    UINT simW = 0, simH = 0;
    uint32_t simFrame = 0xFFFFFFFFu;
    // what the device holds
    float vsc[200 * 4] = {};
    bool sceneRt = false;
    std::unordered_map<const void*, bool> rtIsScene;
    bool glassPsSeen = false;
    int logged = 0;
    int furnDump = 0;
    // for the log: what the scene draws per vertex shader (draws, triangles, and how many of them the map took)
    struct VsStat {
        uint32_t draws = 0, tris = 0, taken = 0, generic = 0;
        double genY = 0.0, genD = 0.0;
    };
    std::unordered_map<uint32_t, VsStat> vsStats;
    // for the log: where a vertex shader the map does not take puts its draws (its clip matrix is found by looking for one whose product with the
    // camera's inverse is a world matrix), to tell furniture close to the camera's target from the terrain and the walls
    struct VsProbe {
        int sampled = 0, reg = -1, nearCount = 0, nearTris = 0;
        double nearDist = 1e9;
    };
    std::unordered_map<uint32_t, VsProbe> vsProbes;
    uint32_t statFrames = 0;
    // the game's own shadow pass: the matrices it set this frame (world -> its shadow map), the draws seen there and what became of them
    struct GameMat {
        float m[12];
        double inv[16]; // the shadow map's clip space back to the world
    };
    GameMat gms[6] = {};
    int gmN = 0, gmHit = -1;
    uint32_t gmFrame = 0xFFFFFFFFu;
    std::unordered_map<const void*, bool> dsIsShadow;
    struct SpStat {
        uint32_t seen = 0, taken = 0, rejected = 0, outside = 0, tris = 0;
        int reg = -1;
        std::string diag; // the first draw of the period: for each shadow matrix held, the first block of four registers that is an affine model matrix through it
    };
    std::unordered_map<uint32_t, SpStat> spStats;
    uint32_t spFrames = 0, spPassFrames = 0, spAny = 0, spDs = 0;
    double eye[3] = {};
    double shInv[16] = {}; // the game's shadow pass: its clip space back to the world, read from the constants of its shape draws (c0..c3 and the origin c4)
    bool shInvOk = false;
    uint32_t shInvFrame = 0xFFFFFFFFu;
    // for the log: how many samples each replayed draw really wrote into the map (an occlusion query, read at the end of the frame; a few frames only)
    struct PendQ {
        IDirect3DQuery9* q;
        uint32_t vs;
    };
    std::vector<PendQ> pendQ;
    struct CovStat {
        uint32_t draws = 0, empty = 0;
        uint64_t px = 0;
    };
    std::unordered_map<uint32_t, CovStat> cov;
    uint32_t covFrames = 0, queryNotReady = 0;
};
inline State s;

inline bool MapReady() { return s.resourcesOk && s.mapFrame == s.frame && s.mapDraws > 0; }
inline bool SimMaskReady() { return s.simRt && s.simFrame == s.frame; }
inline const float* Matrix() { return s.sm; } // three rows of four
inline IDirect3DTexture9* MapTexture() { return s.tex; }
inline IDirect3DTexture9* SimTexture() { return s.simTex; }
inline void Want(bool on) { s.wanted = on; }

// The pass tells where the sun is and where the camera looks, for the draws of the next frame
inline void SetInputs(const float sunDir[3], const double centre[3]) {
    for (int i = 0; i < 3; i++) s.sunDir[i] = sunDir[i], s.centre[i] = centre[i];
    s.haveInputs = true;
}

inline void Release() {
    auto rel = [](auto*& p) { if (p) p->Release(); p = nullptr; };
    rel(s.depth);
    rel(s.dummy);
    rel(s.tex);
    rel(s.simRt);
    rel(s.simTex);
    rel(s.simPs);
    s.tried = s.resourcesOk = s.simTried = false;
    s.mapFrame = s.simFrame = 0xFFFFFFFFu;
    s.rtIsScene.clear();
    s.dsIsShadow.clear();
    s.gmN = 0, s.gmHit = -1;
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

// The matrix of the sun's view for this frame (a box 20 m wide and 40 m deep around the point the camera looks at, as TS3Rays used)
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

inline void Replay(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, int reg, uint32_t vs, const double* ivp, const double* fixedT = nullptr) {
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
            if (fixedT) a = fixedT[i * 4 + j];
            else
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
    if (FAILED(dev->GetRenderTarget(0, &rt0)) || !rt0 || FAILED(dev->GetViewport(&vp0))) {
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
        const bool cov = (s.frame % 300) == 0; // (every 300 frames the shapes are also painted into the dummy target, to log where they landed)
        if (s.mapFrame != s.frame) {
            s.mapFrame = s.frame;
            s.mapDraws = 0;
            dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER | (cov ? D3DCLEAR_TARGET : 0), 0, 1.0f, 0);
        }
        DWORD tf0 = 0, cop0 = 0, ca10 = 0, aop0 = 0, cop1 = 0, cw0 = 0;
        if (cov) {
            dev->GetRenderState(D3DRS_TEXTUREFACTOR, &tf0);
            dev->GetTextureStageState(0, D3DTSS_COLOROP, &cop0);
            dev->GetTextureStageState(0, D3DTSS_COLORARG1, &ca10);
            dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &aop0);
            dev->GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
            dev->GetRenderState(D3DRS_COLORWRITEENABLE, &cw0);
            dev->SetRenderState(D3DRS_TEXTUREFACTOR, (vs == kSimVs[0] || vs == kSimVs[1] || vs == kSimVs[2]) ? 0xFF00FF00u : 0xFF0000FFu); // (green: a Sim, blue: any other object)
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        }
        D3D9Hooks::CallOriginalSetPixelShader(dev, nullptr);
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, static_cast<UINT>(reg), nf, 4);
        IDirect3DQuery9* oq = nullptr;
        if (s.frame % 120 == 0 && s.pendQ.size() < 400 && SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_OCCLUSION, &oq)) && oq) oq->Issue(D3DISSUE_BEGIN);
        DrawEachInstance(dev, type, bvi, minV, numV, start, prims);
        if (cov) {
            dev->SetRenderState(D3DRS_TEXTUREFACTOR, tf0);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, cop0);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, ca10);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, aop0);
            dev->SetTextureStageState(1, D3DTSS_COLOROP, cop1);
            dev->SetRenderState(D3DRS_COLORWRITEENABLE, cw0);
        }
        if (oq) {
            oq->Issue(D3DISSUE_END);
            s.pendQ.push_back({oq, vs});
        }
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, static_cast<UINT>(reg), cur, 4);
        D3D9Hooks::CallOriginalSetPixelShader(dev, ps0);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, rt0);
        ExtraHooks::RawSetDepthStencilSurface(dev, ds0);
        D3D9Hooks::CallOriginalSetViewport(dev, &vp0);
    }
    s.mapDraws++;
    if (rt0) rt0->Release();
    if (ds0) ds0->Release();
    if (ps0) ps0->Release();
}

inline bool CreateSimMask(IDirect3DDevice9* dev, UINT w, UINT h) {
    if (s.simTried && s.simW == w && s.simH == h) return s.simRt != nullptr;
    auto rel = [](auto*& p) { if (p) p->Release(); p = nullptr; };
    rel(s.simRt);
    rel(s.simTex);
    s.simTried = true;
    s.simW = w, s.simH = h;
    // ps_2_0: mov oC0, c0 would need a constant; this one writes 1 (def c0, 1, 1, 1, 1 / mov oC0, c0)
    static const DWORD tok[] = {0xFFFF0300u, 0x05000051u, 0xA00F0000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x02000001u, 0x800F0800u, 0xA0E40000u, 0x0000FFFFu};
    if (!s.simPs && FAILED(D3D9Hooks::CallOriginalCreatePixelShader(dev, tok, &s.simPs))) s.simPs = nullptr;
    const bool ok = s.simPs && SUCCEEDED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &s.simTex, nullptr)) && s.simTex &&
                    SUCCEEDED(s.simTex->GetSurfaceLevel(0, &s.simRt)) && s.simRt;
    if (!ok) {
        rel(s.simRt);
        rel(s.simTex);
        LOG_WARNING("[ObjectShadows] the Sims mask could not be made");
        return false;
    }
    LOG_INFO(std::format("[ObjectShadows] the Sims mask was made ({} x {})", w, h));
    return true;
}

// A Sim's draw: the same draw into the mask, tested against the scene's depth (no depth write), white
inline void DrawSimMask(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    IDirect3DSurface9* rt0 = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt0)) || !rt0) return;
    D3DSURFACE_DESC d{};
    rt0->GetDesc(&d);
    if (!CreateSimMask(dev, d.Width, d.Height)) {
        rt0->Release();
        return;
    }
    D3DVIEWPORT9 vp0{};
    if (FAILED(dev->GetViewport(&vp0))) {
        rt0->Release();
        return;
    }
    D3D9Hooks::SettleDeferredShaders(dev);
    IDirect3DPixelShader9* ps0 = D3D9Hooks::BoundPixelShader(dev);
    if (ps0) ps0->AddRef();
    {
        static constexpr D3DRENDERSTATETYPE rs[6] = {D3DRS_ZWRITEENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_SCISSORTESTENABLE};
        static constexpr DWORD val[6] = {FALSE, 0xF, FALSE, FALSE, FALSE, FALSE};
        DWORD old[6] = {};
        for (int i = 0; i < 6; i++) dev->GetRenderState(rs[i], &old[i]);
        for (int i = 0; i < 6; i++) dev->SetRenderState(rs[i], val[i]);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, s.simRt); // (this resets the viewport to the whole target, so the draw's own goes back)
        D3D9Hooks::CallOriginalSetViewport(dev, &vp0);
        if (s.simFrame != s.frame) {
            s.simFrame = s.frame;
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        }
        D3D9Hooks::CallOriginalSetPixelShader(dev, s.simPs);
        D3D9Hooks::CallOriginalDrawIndexedPrimitive(dev, type, bvi, minV, numV, start, prims);
        D3D9Hooks::CallOriginalSetPixelShader(dev, ps0);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, rt0);
        D3D9Hooks::CallOriginalSetViewport(dev, &vp0); // a Sim drawn in a small viewport (the pie menu's portrait) keeps it
        for (int i = 0; i < 6; i++) dev->SetRenderState(rs[i], old[i]);
    }
    if (ps0) ps0->Release();
    rt0->Release();
}

inline D3D9Hooks::HookAction OnVsConstants(D3D9Hooks::DeviceContext&, UINT start, const float* data, UINT count) {
    if (!data || start >= 200) return D3D9Hooks::HookAction::Continue;
    const UINT n = std::min<UINT>(count, 200 - start);
    std::memcpy(&s.vsc[start * 4], data, n * 4 * sizeof(float));
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnSetRt(D3D9Hooks::DeviceContext&, DWORD index, IDirect3DSurface9* surf) {
    if (index != 0) return D3D9Hooks::HookAction::Continue;
    if (!surf) {
        s.sceneRt = false;
        return D3D9Hooks::HookAction::Continue;
    }
    auto it = s.rtIsScene.find(surf);
    if (it == s.rtIsScene.end()) {
        if (s.rtIsScene.size() > 512) s.rtIsScene.clear();
        D3DSURFACE_DESC d{};
        const bool scene = SUCCEEDED(surf->GetDesc(&d)) && d.Width >= WindowBars::kMinSceneWidth && d.Width != d.Height; // (the shadow map is square)
        it = s.rtIsScene.emplace(surf, scene && (d.Usage & D3DUSAGE_RENDERTARGET) != 0).first;
    }
    s.sceneRt = it->second;
    return D3D9Hooks::HookAction::Continue;
}

// Where the replayed shapes landed: the dummy target of a frame that painted them, taken down to 32 x 32 blocks (F object, o Sim, . nothing)
inline void LogMapCoverage(IDirect3DDevice9* dev) {
    if (!s.dummy || s.mapFrame != s.frame || s.mapDraws == 0) return;
    IDirect3DSurface9* sys = nullptr;
    if (FAILED(dev->CreateOffscreenPlainSurface(kMapSize, kMapSize, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || !sys) {
        LOG_INFO("[ObjectShadows] the map coverage could not be read (no system surface)");
        return;
    }
    const HRESULT hr = dev->GetRenderTargetData(s.dummy, sys);
    D3DLOCKED_RECT lr{};
    if (FAILED(hr) || FAILED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
        LOG_INFO(std::format("[ObjectShadows] the map coverage could not be read (hr {:08x})", static_cast<unsigned>(hr)));
        sys->Release();
        return;
    }
    constexpr int G = 32, B = kMapSize / G;
    int red[G][G] = {}, green[G][G] = {};
    long totalR = 0, totalG = 0;
    for (int y = 0; y < kMapSize; y += 2) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch);
        for (int x = 0; x < kMapSize; x += 2) {
            const uint32_t px = row[x];
            if (px & 0x000000FFu) red[y / B][x / B]++, totalR++;
            else if (px & 0x0000FF00u) green[y / B][x / B]++, totalG++;
        }
    }
    sys->UnlockRect();
    sys->Release();
    LOG_INFO(std::format("[ObjectShadows] map coverage: {} object samples, {} Sim samples (of {} per 2 x 2 texels); the map covers {:.1f} m wide around the camera target, rows run from the sun's up to down, columns from its left to right, {} draws this frame", totalR, totalG, kMapSize * kMapSize / 4, 20.0, s.mapDraws));
    for (int gy = 0; gy < G; gy++) {
        std::string line;
        for (int gx = 0; gx < G; gx++) line += red[gy][gx] > green[gy][gx] ? 'F' : (green[gy][gx] > 0 ? 'o' : '.');
        LOG_INFO(std::format("[ObjectShadows] map {:02d} {}", gy, line));
    }
}

inline D3D9Hooks::HookAction OnPresent(D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
    if (!s.pendQ.empty()) { // the occlusion queries of the frame that has just ended
        for (const State::PendQ& pq : s.pendQ) {
            DWORD px = 0;
            const HRESULT hr = pq.q->GetData(&px, sizeof px, D3DGETDATA_FLUSH);
            if (hr != S_OK) s.queryNotReady++;
            if (hr == S_OK) {
                State::CovStat& cs = s.cov[pq.vs];
                cs.draws++;
                cs.px += px;
                if (px == 0) cs.empty++;
            }
            pq.q->Release();
        }
        s.pendQ.clear();
        if (++s.covFrames >= 3) {
            std::vector<std::pair<uint32_t, State::CovStat>> cv(s.cov.begin(), s.cov.end());
            std::sort(cv.begin(), cv.end(), [](const auto& a, const auto& b) { return a.second.px > b.second.px; });
            std::string o;
            for (const auto& e : cv)
                o += std::format(" {:08x}: {} draws, {} wrote nothing, {} samples /", e.first, e.second.draws, e.second.empty, e.second.px);
            LOG_INFO(std::format("[ObjectShadows] what the replayed draws wrote into the sun map (samples that passed the depth test; {} queries not answered):{}", s.queryNotReady, o));
            s.cov.clear();
            s.covFrames = 0;
        }
    }
    if (s.frame % 300 == 0) LogMapCoverage(ctx.device);
    s.frame++;
    if (s.wanted && ++s.statFrames >= 600) { // every 600 frames: the busiest vertex shaders, per frame
        std::vector<std::pair<uint32_t, State::VsStat>> v(s.vsStats.begin(), s.vsStats.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.tris > b.second.tris; });
        std::string out;
        for (size_t i = 0; i < v.size() && i < 14; i++) {
            const auto& e = v[i];
            out += std::format(" {:08x}: {:.1f} draws {:.0f} tris{}", e.first, e.second.draws / 600.0, e.second.tris / 600.0, e.second.taken ? " (in the map)" : "");
            if (e.second.generic) out += std::format(" ({:.1f} near small draws taken)", e.second.generic / 600.0);
            const auto pit = s.vsProbes.find(e.first);
            if (pit != s.vsProbes.end() && pit->second.reg >= 0)
                out += std::format(" [matrix c{}, {} of {} sampled draws within 8 m of the target ({} tris), nearest {:.1f} m]", pit->second.reg, pit->second.nearCount, pit->second.sampled, pit->second.nearTris, pit->second.nearDist);
            out += " /";
        }
        LOG_INFO(std::format("[ObjectShadows] the busiest vertex shaders in the scene, per frame:{}", out));
        std::string ex;
        for (const uint32_t e : kOlderExtra) {
            const auto it = s.vsStats.find(e);
            ex += it == s.vsStats.end() ? std::format(" {:08x}: not drawn /", e) : std::format(" {:08x}: {:.1f} draws {:.0f} tris, {:.1f} taken /", e, it->second.draws / 600.0, it->second.tris / 600.0, it->second.generic / 600.0);
        }
        LOG_INFO(std::format("[ObjectShadows] the extra ids of the older mod, per frame:{}", ex));
        std::string gen;
        for (const auto& e : v)
            if (e.second.generic) gen += std::format(" {:08x}: {:.1f} draws a frame, {:.0f} tris each, {:+.1f} m above the target on average, {:.1f} m away /", e.first, e.second.generic / 600.0, static_cast<double>(e.second.tris) / std::max(1u, e.second.draws), e.second.genY / e.second.generic, e.second.genD / e.second.generic);
        LOG_INFO(std::format("[ObjectShadows] unlisted vertex shaders taken as near small objects:{}", gen));
        s.vsStats.clear();
        s.vsProbes.clear();
        s.statFrames = 0;
    }
    if (s.wanted && ++s.spFrames >= 600) { // every 600 frames: what the game's shadow pass drew and what the map took
        std::vector<std::pair<uint32_t, State::SpStat>> v(s.spStats.begin(), s.spStats.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.tris > b.second.tris; });
        std::string o;
        for (size_t i = 0; i < v.size() && i < 16; i++) {
            const auto& e = v[i];
            o += std::format(" {:08x}: {:.1f} draws {:.0f} tris, {:.1f} taken, {:.1f} outside the furniture zone, {} no matrix, c{}{} /", e.first, e.second.seen / 600.0, e.second.tris / 600.0, e.second.taken / 600.0, e.second.outside / 600.0, e.second.rejected, e.second.reg, e.second.diag);
        }
        LOG_INFO(std::format("[ObjectShadows] the game's shadow pass, per frame: {:.1f} draws made while no scene target was set, {:.1f} of them into a square depth map; shadow matrices held {}; the camera looks at {:.1f} {:.1f} {:.1f} from {:.1f} {:.1f} {:.1f}:{}", s.spAny / 600.0, s.spDs / 600.0, s.gmN, s.centre[0], s.centre[1], s.centre[2], s.eye[0], s.eye[1], s.eye[2], o.empty() ? " nothing drawn there" : o));
        s.spAny = s.spDs = 0;
        s.spStats.clear();
        s.spFrames = 0;
    }
    return D3D9Hooks::HookAction::Continue;
}

inline void ProbeDraw(IDirect3DDevice9* dev, uint32_t vs, UINT prims) {
    State::VsProbe& pr = s.vsProbes[vs];
    if (pr.sampled >= 8) return;
    double ivp[16];
    if (!WindowBars::CameraInverse(ivp)) return;
    float k[200 * 4];
    if (FAILED(dev->GetVertexShaderConstantF(0, k, 200))) return;
    pr.sampled++;
    for (int r = 0; r + 4 <= 200; r++) {
        double T[16];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) {
                double a = 0;
                for (int q = 0; q < 4; q++) a += ivp[i * 4 + q] * k[(r + q) * 4 + j];
                T[i * 4 + j] = a;
            }
        if (std::fabs(T[12]) > 0.02 || std::fabs(T[13]) > 0.02 || std::fabs(T[14]) > 0.02 || std::fabs(T[15] - 1.0) > 0.02) continue;
        bool ok = true;
        for (int c = 0; c < 3 && ok; c++) {
            const double len = std::sqrt(T[c] * T[c] + T[4 + c] * T[4 + c] + T[8 + c] * T[8 + c]);
            ok = len > 0.2 && len < 5.0;
        }
        if (!ok) continue;
        pr.reg = r;
        const double dx = T[3] - s.centre[0], dy = T[7] - s.centre[1], dz = T[11] - s.centre[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        pr.nearDist = std::min(pr.nearDist, d);
        if (d < 8.0) {
            pr.nearCount++;
            pr.nearTris += static_cast<int>(prims);
        }
        return;
    }
}

// A draw of an unlisted vertex shader that looks like a small object near the camera's target: the register of its clip matrix, else -1 (the
// matrix is the one whose product with the camera's inverse is a world matrix of about unit scale, as in ProbeDraw). Unverified: a test
// that takes any such draw into the map.
inline int FindNearObject(IDirect3DDevice9* dev, uint32_t vs, UINT prims, double* height, double* dist) {
    bool extra = false;
    for (const uint32_t e : kOlderExtra) extra = extra || e == vs;
    if (!extra && (prims < 40 || prims > 8000)) return -1; // (the log showed 109b315c, 3360 triangles a draw, 2 to 3 m from the target and not taken at 2500; the log showed floor and wall pieces of 2 to 12 triangles, 50 or more a frame: they shaded the whole floor)
    double ivp[16];
    if (!WindowBars::CameraInverse(ivp)) return -1;
    float k[200 * 4];
    if (FAILED(dev->GetVertexShaderConstantF(0, k, 200))) return -1;
    for (int r = 0; r + 4 <= 200; r++) {
        double T[16];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) {
                double a = 0;
                for (int q = 0; q < 4; q++) a += ivp[i * 4 + q] * k[(r + q) * 4 + j];
                T[i * 4 + j] = a;
            }
        if (std::fabs(T[12]) > 0.02 || std::fabs(T[13]) > 0.02 || std::fabs(T[14]) > 0.02 || std::fabs(T[15] - 1.0) > 0.02) continue;
        bool ok = true;
        for (int c = 0; c < 3 && ok; c++) {
            const double len = std::sqrt(T[c] * T[c] + T[4 + c] * T[4 + c] + T[8 + c] * T[8 + c]);
            ok = len > 0.5 && len < 2.0;
        }
        if (!ok) continue;
        const double dx = T[3] - s.centre[0], dy = T[7] - s.centre[1], dz = T[11] - s.centre[2];
        *height = dy;
        *dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        return (dx * dx + dy * dy + dz * dz < 81.0) ? r : -1;
    }
    return -1;
}

// The game's own shadow pass, the way the TS3Rays mod works: the game draws every object that casts a shadow into its sun shadow map, with a
// clip matrix of world -> that map. Each such draw of the known object shaders is drawn again into our map, its clip matrix taken back to the
// model's world matrix through the game's shadow matrix and then on into our map. The pass holds the objects that cast shadows and nothing else.
constexpr bool kSceneReplay = false; // (only the Sims are drawn again from the scene; replaying the other scene draws put the bedroom patches out)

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
    bool r = false;
    const auto it = s.dsIsShadow.find(ds);
    if (it == s.dsIsShadow.end()) {
        if (s.dsIsShadow.size() > 256) s.dsIsShadow.clear();
        D3DSURFACE_DESC d{};
        r = SUCCEEDED(ds->GetDesc(&d)) && d.Width == d.Height && d.Width >= 2048 && ds != s.depth;
        s.dsIsShadow.emplace(ds, r);
    } else {
        r = it->second;
    }
    ds->Release();
    return r;
}

// Is `cur` (four registers, a clip matrix of the game's shadow pass) a world matrix of about unit scale once taken back through `inv`?
inline bool WorldMatrixOk(const double inv[16], const float* cur, double* pos = nullptr, double lo = 0.3, double hi = 3.0) {
    double T[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double a = 0;
            for (int k = 0; k < 4; k++) a += inv[i * 4 + k] * cur[k * 4 + j];
            T[i * 4 + j] = a;
        }
    if (std::fabs(T[12]) > 0.02 || std::fabs(T[13]) > 0.02 || std::fabs(T[14]) > 0.02 || std::fabs(T[15] - 1.0) > 0.02) return false;
    for (int c = 0; c < 3; c++) {
        const double len = std::sqrt(T[c] * T[c] + T[4 + c] * T[4 + c] + T[8 + c] * T[8 + c]);
        if (!(len > lo && len < hi)) return false;
    }
    if (pos) pos[0] = T[3], pos[1] = T[7], pos[2] = T[11];
    return true;
}

inline D3D9Hooks::HookAction ShadowPassDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, uint32_t vs) {
    IDirect3DDevice9* dev = ctx.device;
    s.spAny++;
    if (s.gmN == 0 || !InGameShadowPass(dev)) return D3D9Hooks::HookAction::Continue;
    s.spDs++;
    int known = -1;
    for (const Kind& k : kKinds)
        if (k.vs == vs) known = k.reg;
    bool extra = false;
    for (const uint32_t e : kOlderExtra) extra = extra || e == vs;
    bool furniture = false;
    for (const uint32_t e : kShadowFurnitureVs) furniture = furniture || e == vs;
    bool objectVs = false;
    for (const uint32_t e : kShadowObjectVs) objectVs = objectVs || e == vs;
    const bool listed = known >= 0 || extra || furniture || objectVs;
    State::SpStat& st = s.spStats[vs];
    st.seen++;
    st.tris += prims;
    if (!listed && st.rejected > 20) return D3D9Hooks::HookAction::Continue; // (no clip matrix found for this shader in the draws so far this period)
    float k[200 * 4];
    if (FAILED(dev->GetVertexShaderConstantF(0, k, 200))) return D3D9Hooks::HookAction::Continue;
    if (st.seen == 1) {
        for (int gi = s.shInvOk ? -1 : 0; gi < s.gmN; gi++) { // (-1: the matrix read from the shape draws)
            const double* iv = gi < 0 ? s.shInv : s.gms[gi].inv;
            bool found = false;
            for (int r = 0; r + 4 <= 200 && !found; r++) {
                double T[16];
                for (int i = 0; i < 4; i++)
                    for (int j = 0; j < 4; j++) {
                        double a = 0;
                        for (int q = 0; q < 4; q++) a += iv[i * 4 + q] * k[(r + q) * 4 + j];
                        T[i * 4 + j] = a;
                    }
                if (std::fabs(T[12]) > 0.02 || std::fabs(T[13]) > 0.02 || std::fabs(T[14]) > 0.02 || std::fabs(T[15] - 1.0) > 0.02) continue;
                found = true;
                const double l0 = std::sqrt(T[0] * T[0] + T[4] * T[4] + T[8] * T[8]), l1 = std::sqrt(T[1] * T[1] + T[5] * T[5] + T[9] * T[9]), l2 = std::sqrt(T[2] * T[2] + T[6] * T[6] + T[10] * T[10]);
                st.diag += std::format(" [G{} c{}: scale {:.2f} {:.2f} {:.2f}, at {:.1f} {:.1f} {:.1f}]", gi, r, l0, l1, l2, T[3], T[7], T[11]);
            }
            if (!found) st.diag += std::format(" [G{}: no affine block]", gi);
        }
    }
    if (furniture) {
        // this shader puts a vertex at (the object's position - c4) + its rotated shape and multiplies that by c0..c3: so its clip matrix is the
        // game's shadow matrix times a translation by c4, the origin the game's shadow pass keeps its coordinates relative to (the log showed it
        // is not the camera's position)
        if (s.shInvFrame != s.frame && std::fabs(k[19] - 1.0f) <= 0.01f) {
            // the game's world -> clip matrix of this pass: its rows c0..c3 applied to a position taken relative to c4
            double G[16];
            for (int i = 0; i < 4; i++) {
                for (int j = 0; j < 3; j++) G[i * 4 + j] = k[i * 4 + j];
                G[i * 4 + 3] = k[i * 4 + 3] - (k[i * 4] * k[16] + k[i * 4 + 1] * k[17] + k[i * 4 + 2] * k[18]);
            }
            s.shInvFrame = s.frame;
            s.shInvOk = Inv4(G, s.shInv);
        }
        if (!kReplayGridShapes) return D3D9Hooks::HookAction::Continue; // (its shapes sit on a whole-metre grid: wall and fence pieces, not furniture; they would block a window's own light)
        double ivpC[16];
        if (!WindowBars::CameraInverse(ivpC)) return D3D9Hooks::HookAction::Continue;
        if (std::fabs(k[19] - 1.0f) > 0.01f) return D3D9Hooks::HookAction::Continue;
        double Tc[16] = {1, 0, 0, k[16], 0, 1, 0, k[17], 0, 0, 1, k[18], 0, 0, 0, 1};
        s.eye[0] = Tc[3], s.eye[1] = Tc[7], s.eye[2] = Tc[11];
        st.reg = 0;
        st.taken++;
        if (!s.logged) {
            s.logged = 1;
            LOG_INFO(std::format("[ObjectShadows] the first furniture draw of the game's shadow pass for the sun-view map: vertex shader {:08x}, {} triangles, origin c4 at {:.1f} {:.1f} {:.1f}", vs, prims, s.eye[0], s.eye[1], s.eye[2]));
        }
        if (s.furnDump < 12) {
            s.furnDump++;
            DWORD zb = 0, ssb = 0, at = 0, cp = 0, fm = 0, cm = 0, ze = 0, zf = 0, ab = 0;
            dev->GetRenderState(D3DRS_DEPTHBIAS, &zb);
            dev->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &ssb);
            dev->GetRenderState(D3DRS_ALPHATESTENABLE, &at);
            dev->GetRenderState(D3DRS_CLIPPLANEENABLE, &cp);
            dev->GetRenderState(D3DRS_FILLMODE, &fm);
            dev->GetRenderState(D3DRS_CULLMODE, &cm);
            dev->GetRenderState(D3DRS_ZENABLE, &ze);
            dev->GetRenderState(D3DRS_ZFUNC, &zf);
            dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
            std::string o = std::format("[ObjectShadows] furniture shape draw {}: {} triangles, {} vertices; depth bias {:08x}, slope bias {:08x}, alpha test {}, clip planes {}, fill {}, cull {}, z {} func {}, blend {};", s.furnDump, prims, numV, zb, ssb, at, cp, fm, cm, ze, zf, ab);
            for (UINT st2 = 0; st2 < 4; st2++) {
                IDirect3DVertexBuffer9* vb = nullptr;
                UINT off = 0, stride = 0, fq = 0;
                dev->GetStreamSourceFreq(st2, &fq);
                if (SUCCEEDED(dev->GetStreamSource(st2, &vb, &off, &stride)) && vb) {
                    D3DVERTEXBUFFER_DESC d{};
                    vb->GetDesc(&d);
                    o += std::format(" [stream {} stride {} offset {} pool {} usage {:x} size {} freq {:x}]", st2, stride, off, static_cast<int>(d.Pool), d.Usage, d.Size, fq);
                    vb->Release();
                }
            }
            {
                // the first copies' own data (the stream with the per-copy data holds each copy's position and turn): as floats, if the game's buffer can be read
                UINT f0 = 1;
                dev->GetStreamSourceFreq(0, &f0);
                IDirect3DVertexBuffer9* vb = nullptr;
                UINT off = 0, stride = 0;
                if ((f0 & D3DSTREAMSOURCE_INDEXEDDATA) && SUCCEEDED(dev->GetStreamSource(1, &vb, &off, &stride)) && vb && stride >= 12 && stride <= 64) {
                    const UINT n = std::min<UINT>(f0 & 0x3FFFFFFFu, 3);
                    void* data = nullptr;
                    const HRESULT lh = vb->Lock(off, n * stride, &data, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE);
                    if (SUCCEEDED(lh) && data) {
                        for (UINT c = 0; c < n; c++) {
                            const float* fl = reinterpret_cast<const float*>(static_cast<const BYTE*>(data) + c * stride);
                            o += std::format(" [copy {}:", c);
                            for (UINT q = 0; q < stride / 4; q++) o += std::format(" {:.3f}", fl[q]);
                            o += "]";
                        }
                        vb->Unlock();
                    } else {
                        o += std::format(" [copy data not readable, hr {:08x}]", static_cast<unsigned>(lh));
                    }
                }
                if (vb) vb->Release();
            }
            LOG_INFO(o);
        }
        Replay(dev, type, bvi, minV, numV, start, prims, 0, vs, ivpC, Tc);
        return D3D9Hooks::HookAction::Continue;
    }
    if (!listed) return D3D9Hooks::HookAction::Continue; // (the other shaders of the pass only go into the log)
    // the matrix of the pass this draw belongs to: the one that worked before first, then the newest; the register: the known one, the one that
    // worked for this shader, else the first block of four that is a sane world matrix through it
    const int on = s.shInvOk ? 1 : s.gmN; // (the matrix read from the shape draws first; else the newest one set: the one of the pass this draw belongs to)
    for (int oi = 0; oi < on; oi++) {
        const double* gmInv = s.shInvOk ? s.shInv : s.gms[on - 1 - oi].inv;
        int reg = -1;
        double pos[3] = {};
        // the matrix of the right shadow map leaves the model at its own scale (a different map of the game's shows it scaled)
        if (known >= 0 && WorldMatrixOk(gmInv, &k[known * 4], pos, 0.9, 1.1)) reg = known;
        if (reg < 0 && st.reg >= 0 && WorldMatrixOk(gmInv, &k[st.reg * 4], pos, 0.9, 1.1)) reg = st.reg;
        for (int r = 0; reg < 0 && r + 4 <= 200; r++)
            if (WorldMatrixOk(gmInv, &k[r * 4], pos, 0.9, 1.1)) reg = r;
        if (reg < 0) continue;
        st.reg = reg;
        st.taken++;
        if (!s.logged) {
            s.logged = 1;
            LOG_INFO(std::format("[ObjectShadows] the first object draw of the game's shadow pass for the sun-view map: vertex shader {:08x}, {} triangles, clip matrix at c{}", vs, prims, reg));
        }
        Replay(dev, type, bvi, minV, numV, start, prims, reg, vs, gmInv);
        return D3D9Hooks::HookAction::Continue;
    }
    st.rejected++;
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnSceneDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (!s.wanted || !s.haveInputs || !s.sceneRt || type != D3DPT_TRIANGLELIST) return D3D9Hooks::HookAction::Continue;
    const uint32_t vs = WindowBars::CurVs();
    if (vs == 0) return D3D9Hooks::HookAction::Continue;
    int reg = -1;
    for (const Kind& k : kKinds)
        if (k.vs == vs) reg = k.reg;
    {
        State::VsStat& st = s.vsStats[vs];
        st.draws++;
        st.tris += prims;
        if (reg >= 0) st.taken++;
    }
    if (reg < 0) ProbeDraw(ctx.device, vs, prims);
    if (reg < 0) {
        double gy = 0.0, gd = 0.0;
        reg = FindNearObject(ctx.device, vs, prims, &gy, &gd);
        if (reg >= 0) {
            State::VsStat& gs = s.vsStats[vs];
            gs.generic++;
            gs.genY += gy;
            gs.genD += gd;
        }
    }
    if (reg < 0) return D3D9Hooks::HookAction::Continue;
    const uint32_t ps = WindowBars::CurPs();
    // a window is never put in the map: its frame and glass would shade the very patch it makes
    if (vs == WindowBars::kWindowVs) return D3D9Hooks::HookAction::Continue;
    (void)ps;
    if (!s.logged) {
        s.logged = 1;
        LOG_INFO(std::format("[ObjectShadows] the first object draw for the sun-view map: vertex shader {:08x}, {} triangles", vs, prims));
    }
    IDirect3DDevice9* dev = ctx.device;
    bool isSim = false;
    for (const uint32_t sim : kSimVs) isSim = isSim || sim == vs;
    if (kSceneReplay || isSim) { // (the Sims are drawn again from the scene: the shadow pass has not given their draws yet)
        double ivpS[16];
        if (WindowBars::CameraInverse(ivpS)) Replay(dev, type, bvi, minV, numV, start, prims, reg, vs, ivpS);
    }
    for (const uint32_t sim : kSimVs)
        if (sim == vs) {
            DrawSimMask(dev, type, bvi, minV, numV, start, prims);
            break;
        }
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (!s.wanted || !s.haveInputs || type != D3DPT_TRIANGLELIST) return D3D9Hooks::HookAction::Continue;
    const uint32_t vs = WindowBars::CurVs();
    if (vs == 0) return D3D9Hooks::HookAction::Continue;
    if (!s.sceneRt) return ShadowPassDraw(ctx, type, bvi, minV, numV, start, prims, vs);
    return OnSceneDraw(ctx, type, bvi, minV, numV, start, prims);
}

inline void Register(const char* name) {
    D3D9Hooks::RegisterSetRenderTarget(name, [](D3D9Hooks::DeviceContext& c, DWORD i, IDirect3DSurface9* sf) { return OnSetRt(c, i, sf); });
    D3D9Hooks::RegisterPresent(name, [](D3D9Hooks::DeviceContext& c, const RECT* a, const RECT* b, HWND h, const RGNDATA* r) { return OnPresent(c, a, b, h, r); });
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT bv, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, bv, mn, nv, st, pr); });
}

} // namespace ObjectShadows
