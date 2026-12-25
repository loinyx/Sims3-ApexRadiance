// Real-time outdoor lamps: the GPU side (see rt_lamp_gpu.h). No game access: tools/rt_lamps_test compiles this file.
//
// Part of Apex Radiance. Credits: @loinyx

#include "rt_lamp_gpu.h"
#include "d3d9_hooks.h"
#include "platform.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace RtLampGpu {

// right, up, forward per face (+X, -X, +Y, -Y, +Z, -Z): the same table as shaders/rt_lamps_hlsl.h
const float kFaces[6][3][3] = {
    {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},  {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}}, {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
    {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}},  {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},  {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}},
};
constexpr float kNear = 0.005f; // m: the near plane (a slab 5 cm under a lamp must be in its shadow map)

namespace {
HRESULT DevSetTexture(IDirect3DDevice9* d, DWORD s, IDirect3DBaseTexture9* t) { return d->SetTexture(s, t); }
HRESULT DevSetRt(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) { return d->SetRenderTarget(i, s); }
HRESULT DevSetDs(IDirect3DDevice9* d, IDirect3DSurface9* s) { return d->SetDepthStencilSurface(s); }
HRESULT DevGetDs(IDirect3DDevice9* d, IDirect3DSurface9** s) { return d->GetDepthStencilSurface(s); }
HRESULT DevSetVs(IDirect3DDevice9* d, IDirect3DVertexShader9* s) { return d->SetVertexShader(s); }
HRESULT DevSetPs(IDirect3DDevice9* d, IDirect3DPixelShader9* s) { return d->SetPixelShader(s); }
HRESULT DevVsc(IDirect3DDevice9* d, UINT r, const float* f, UINT n) { return d->SetVertexShaderConstantF(r, f, n); }
HRESULT DevPsc(IDirect3DDevice9* d, UINT r, const float* f, UINT n) { return d->SetPixelShaderConstantF(r, f, n); }
HRESULT DevDraw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT n) { return d->DrawPrimitive(t, s, n); }
HRESULT DevVp(IDirect3DDevice9* d, const D3DVIEWPORT9* v) { return d->SetViewport(v); }

template <class T> void Rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
IDirect3DSurface9* Surf(IDirect3DTexture9* t) {
    IDirect3DSurface9* s = nullptr;
    return t && SUCCEEDED(t->GetSurfaceLevel(0, &s)) ? s : nullptr;
}
constexpr DWORD kQuadFvf = D3DFVF_XYZRHW | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE2(0) | D3DFVF_TEXCOORDSIZE4(1);
struct QuadV {
    float x, y, z, rhw;
    float u, v;
    float r[4];
};
} // namespace

DeviceCalls PlainCalls() {
    DeviceCalls c;
    c.SetTexture = DevSetTexture, c.SetRenderTarget = DevSetRt, c.SetDepthStencil = DevSetDs, c.GetDepthStencil = DevGetDs, c.SetVertexShader = DevSetVs;
    c.SetPixelShader = DevSetPs, c.SetVsConst = DevVsc, c.SetPsConst = DevPsc, c.DrawPrimitive = DevDraw, c.SetViewport = DevVp;
    return c;
}

const char* EntryOf(ShaderId id) {
    static const char* const kNames[kShaderCount] = {"ShadowVS", "TexelVS",   "ShadowPS",  "AccPS",        "ComposePS",    "CopyPS",
                                                     "BlurRowPS", "BlurColPS", "BlockPS",   "AccFastPS",    "AccRlgPS",     "AccRlgFastPS",
                                                     "ComposeRlgPS", "AccKeptPS", "ComposeKeptPS", "CopyAtPS", "BlockKeptPS",
                                                     "AccKept0PS", "AccKept0XPS", "ComposeK0PS", "AccPhysPS", "AccPhysFastPS", "T3dPS", "AccPhysXPS",
                                                     "AccPhysInPS", "AccPhysInFastPS", "T3dDensePS", "GhostKeptPS"};
    return id >= 0 && id < kShaderCount ? kNames[id] : "";
}
bool IsVertex(ShaderId id) { return id == kShadowVs || id == kTexelVs; }
bool IsPhysical(ShaderId id) { return id == kAccPhysPs || id == kAccPhysFastPs || id == kT3dPs || id == kAccPhysXPs || id == kAccPhysInPs || id == kAccPhysInFastPs || id == kT3dDensePs; }

D3DFORMAT SharperFormat(IDirect3DDevice9* dev) {
    IDirect3D9* d3d = nullptr;
    if (FAILED(dev->GetDirect3D(&d3d)) || !d3d) return D3DFMT_A8R8G8B8;
    D3DDEVICE_CREATION_PARAMETERS cp{};
    D3DDISPLAYMODE mode{};
    const bool ok = SUCCEEDED(dev->GetCreationParameters(&cp)) && SUCCEEDED(d3d->GetAdapterDisplayMode(cp.AdapterOrdinal, &mode)) &&
                    d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, mode.Format, D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE, D3DFMT_A16B16G16R16F) == D3D_OK;
    d3d->Release();
    return ok ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8;
}
// c101.y: the target takes the texel as it is (Packed)
float FloatTarget(IDirect3DTexture9* t) {
    D3DSURFACE_DESC d{};
    return t && SUCCEEDED(t->GetLevelDesc(0, &d)) && d.Format == D3DFMT_A16B16G16R16F ? 1.0f : 0.0f;
}


bool Engine::Init(IDirect3DDevice9* dev, void* const* shaders, int face, std::string& err) {
    ReleaseAll();
    if (!dev || !shaders) {
        err = "no device or shaders";
        return false;
    }
    face_ = std::clamp(face, 64, 256);
    tileMaxH_ = tileMaxW_ = 0; // (in tiles of this face size)
    vs_ = static_cast<IDirect3DVertexShader9*>(shaders[kShadowVs]);
    for (int i = 0; i < kShaderCount; i++) {
        if (IsVertex(static_cast<ShaderId>(i))) continue;
        ps_[i] = static_cast<IDirect3DPixelShader9*>(shaders[i]);
        if (!ps_[i] && IsPhysical(static_cast<ShaderId>(i))) continue; // (optional: RelightKeptPhys refuses without them)
        if (!ps_[i]) {
            err = std::format("shader {} missing", EntryOf(static_cast<ShaderId>(i)));
            ReleaseAll();
            return false;
        }
        ps_[i]->AddRef();
    }
    texelVs_ = static_cast<IDirect3DVertexShader9*>(shaders[kTexelVs]);
    if (!vs_ || !texelVs_) {
        vs_ = texelVs_ = nullptr;
        err = "a vertex shader is missing";
        ReleaseAll();
        return false;
    }
    vs_->AddRef();
    texelVs_->AddRef();
    const D3DVERTEXELEMENT9 texel[] = {{0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                                       {0, 16, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
                                       {0, 32, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
                                       {0, 48, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2},
                                       {0, 64, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 3},
                                       {1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 4},
                                       D3DDECL_END()};
    const D3DVERTEXELEMENT9 shadow[] = {{0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                                        {0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0}, D3DDECL_END()};
    if (FAILED(dev->CreateVertexDeclaration(texel, &texelDecl_)) || FAILED(dev->CreateVertexDeclaration(shadow, &shadowDecl_))) {
        err = "CreateVertexDeclaration failed";
        ReleaseAll();
        return false;
    }
    ready_ = true;
    return true;
}

void Engine::ReleaseDefault() {
    for (auto*& t : atlas_) Rel(t);
    Rel(atlasDepth_);
    atlasNow_ = 0, atlasFull_ = false;
    for (auto*& t : acc_) Rel(t);
    for (auto*& t : scratch_) Rel(t);
    scratchW_ = scratchH_ = 0;
    accCur_ = 0;
    Rel(tiles_);
    Rel(tilesDepth_);
    tileRows_ = 0;
    Rel(table_);
    tableRows_ = 0;
    Rel(blk_);
    blkW_ = blkH_ = 0;
    blkBound_.reset();
    Rel(t3_);
    t3W_ = t3H_ = 0;
    Rel(x_);
    xW_ = xH_ = 0;
    Rel(saved_); // (a state block is a device object: made again after a reset)
    for (KeptTex& k : keptCopies_) Rel(k.t);
    keptCopies_.clear();
}
void Engine::ReleaseAll() {
    ReleaseDefault();
    Rel(vs_);
    Rel(texelVs_);
    for (auto*& p : ps_) Rel(p);
    Rel(texelDecl_);
    Rel(shadowDecl_);
    Rel(proxy_);
    Rel(tileProxy_);
    tileProxyTris_ = 0;
    tileProxySet_ = false;
    Rel(blkSys_);
    Rel(zeros_);
    Rel(tableSys_);
    tableCap_ = 0;
    zerosCount_ = 0;
    proxyTris_ = 0;
    for (auto*& s : savedRt_) Rel(s);
    Rel(savedDs_);
    ready_ = false;
}

size_t Engine::DefaultBytes() const {
    size_t b = 0;
    for (const auto* t : atlas_)
        if (t) b += static_cast<size_t>(6 * face_) * kAtlasLamps * face_ * (atlasFmt_ == D3DFMT_G32R32F ? 8 : 4);
    if (atlasDepth_) b += static_cast<size_t>(6 * face_) * kAtlasLamps * face_ * 4; // D24X8
    if (acc_[0]) b += static_cast<size_t>(scratchW_) * scratchH_ * 16 * 2;
    if (scratch_[0]) b += static_cast<size_t>(scratchW_) * scratchH_ * 4 * 5;
    b += static_cast<size_t>(blkW_) * blkH_ * 16 + static_cast<size_t>(t3W_) * t3H_ * 16 + static_cast<size_t>(xW_) * xH_ * 16;
    if (tiles_) b += static_cast<size_t>(6 * face_) * tileCols_ * tilePer_ * face_ * ((tilesFmt_ == D3DFMT_G32R32F ? 8 : 4) + 4); // the kept atlas + D24X8
    return b;
}

bool Engine::SetProxy(IDirect3DDevice9* dev, const RtLampProxy::Mesh& mesh, std::string& err, bool tiles) {
    IDirect3DVertexBuffer9*& vb = tiles ? tileProxy_ : proxy_;
    size_t& count = tiles ? tileProxyTris_ : proxyTris_;
    Rel(vb);
    count = 0;
    if (tiles) tileProxySet_ = true;
    if (mesh.tris.empty()) return true;
    // each vertex: its position and its triangle's normal (the shadow keeps how far the surface's plane passes from the lamp)
    const UINT bytes = static_cast<UINT>(mesh.tris.size() * 3 * 24);
    if (FAILED(dev->CreateVertexBuffer(bytes, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &vb, nullptr)) || !vb) {
        err = "proxy vertex buffer not created";
        return false;
    }
    void* p = nullptr;
    if (FAILED(vb->Lock(0, bytes, &p, 0)) || !p) {
        Rel(vb);
        err = "proxy vertex buffer not locked";
        return false;
    }
    float* out = static_cast<float*>(p);
    for (const RtLampProxy::Tri& t : mesh.tris) {
        const float e1[3] = {t.v[1][0] - t.v[0][0], t.v[1][1] - t.v[0][1], t.v[1][2] - t.v[0][2]};
        const float e2[3] = {t.v[2][0] - t.v[0][0], t.v[2][1] - t.v[0][1], t.v[2][2] - t.v[0][2]};
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (float& c : n) c = l > 1e-12f ? c / l : 0.0f;
        for (int v = 0; v < 3; v++) {
            for (int c = 0; c < 3; c++) *out++ = t.v[v][c];
            for (int c = 0; c < 3; c++) *out++ = n[c];
        }
    }
    vb->Unlock();
    count = mesh.tris.size();
    return true;
}

int Engine::TakeAtlas(IDirect3DDevice9* dev, int batch) {
    atlasNow_ = atlasFull_ ? 0 : std::clamp(batch, 0, kAtlases - 1);
    std::string err;
    if (atlasNow_ && !EnsureAtlas(dev, err)) atlasNow_ = 0, atlasFull_ = true;
    return atlasNow_;
}
bool Engine::EnsureAtlas(IDirect3DDevice9* dev, std::string& err) {
    IDirect3DTexture9*& atlas = atlas_[atlasNow_];
    if (atlas && atlasDepth_) return true;
    Rel(atlas);
    const UINT w = static_cast<UINT>(6 * face_), h = static_cast<UINT>(kAtlasLamps * face_);
    // r = the distance to the lamp / far, g = how far the surface's plane passes from the lamp / far (G16R16F; G32R32F when
    // the card has no 16-bit float target)
    atlasFmt_ = D3DFMT_G16R16F;
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F, D3DPOOL_DEFAULT, &atlas, nullptr)) || !atlas) {
        atlas = nullptr;
        atlasFmt_ = D3DFMT_G32R32F;
        if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G32R32F, D3DPOOL_DEFAULT, &atlas, nullptr)) || !atlas) {
            atlas = nullptr;
            err = std::format("the {}x{} shadow atlas could not be created (G16R16F and G32R32F render targets refused)", w, h);
            return false;
        }
    }
    if (!atlasDepth_ && (FAILED(dev->CreateDepthStencilSurface(w, h, D3DFMT_D24X8, D3DMULTISAMPLE_NONE, 0, TRUE, &atlasDepth_, nullptr)) || !atlasDepth_)) {
        Rel(atlas);
        err = std::format("the {}x{} D24X8 shadow depth could not be created", w, h);
        return false;
    }
    return true;
}
bool Engine::EnsureScratch(IDirect3DDevice9* dev, int w, int h, std::string& err) {
    if (acc_[0] && acc_[1] && scratch_[4] && w <= scratchW_ && h <= scratchH_) return true;
    const int nw = std::max(w, scratchW_), nh = std::max(h, scratchH_);
    for (auto*& t : acc_) Rel(t);
    for (auto*& t : scratch_) Rel(t);
    scratchW_ = scratchH_ = 0;
    for (auto*& t : acc_)
        if (FAILED(dev->CreateTexture(nw, nh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &t, nullptr)) || !t) {
            err = std::format("the {}x{} A32B32G32R32F sum could not be created", nw, nh);
            return false;
        }
    for (auto*& t : scratch_)
        if (FAILED(dev->CreateTexture(nw, nh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t, nullptr)) || !t) {
            err = std::format("the {}x{} scratch map could not be created", nw, nh);
            return false;
        }
    scratchW_ = nw, scratchH_ = nh;
    return true;
}
bool Engine::EnsureZeros(IDirect3DDevice9* dev, UINT count) {
    if (zeros_ && zerosCount_ >= count) return true;
    Rel(zeros_);
    zerosCount_ = 0;
    const UINT n = std::max<UINT>(count, 4096);
    if (FAILED(dev->CreateVertexBuffer(n * sizeof(TexelDyn), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &zeros_, nullptr)) || !zeros_) return false;
    void* p = nullptr;
    if (FAILED(zeros_->Lock(0, 0, &p, 0)) || !p) {
        Rel(zeros_);
        return false;
    }
    std::memset(p, 0, n * sizeof(TexelDyn));
    zeros_->Unlock();
    zerosCount_ = n;
    return true;
}

bool Engine::MakeVb(IDirect3DDevice9* dev, const TexelVertex* v, UINT n, IDirect3DVertexBuffer9** out, bool defaultPool) {
    *out = nullptr;
    if (!n) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    if (FAILED(dev->CreateVertexBuffer(n * sizeof(TexelVertex), D3DUSAGE_WRITEONLY, 0, defaultPool ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, &vb, nullptr)) || !vb) return false;
    void* p = nullptr;
    if (FAILED(vb->Lock(0, 0, &p, 0)) || !p) {
        vb->Release();
        return false;
    }
    std::memcpy(p, v, n * sizeof(TexelVertex));
    vb->Unlock();
    *out = vb;
    return true;
}
bool Engine::MakeDyn(IDirect3DDevice9* dev, const TexelDyn* v, UINT n, IDirect3DVertexBuffer9** out, bool defaultPool) {
    *out = nullptr;
    if (!n) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    // (DEFAULT: dynamic, since GPU lamps for every room writes the floor mask and bounce parts again after it is made)
    if (FAILED(dev->CreateVertexBuffer(n * sizeof(TexelDyn), defaultPool ? D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC : D3DUSAGE_WRITEONLY, 0,
                                       defaultPool ? D3DPOOL_DEFAULT : D3DPOOL_MANAGED, &vb, nullptr)) || !vb)
        return false;
    void* p = nullptr;
    if (FAILED(vb->Lock(0, 0, &p, 0)) || !p) {
        vb->Release();
        return false;
    }
    std::memcpy(p, v, n * sizeof(TexelDyn));
    vb->Unlock();
    *out = vb;
    return true;
}
bool Engine::MakePreblur(IDirect3DDevice9* dev, int w, int h, const uint32_t* px, IDirect3DTexture9** out, bool defaultPool) {
    *out = nullptr;
    IDirect3DTexture9* sys = nullptr;
    if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || !sys) return false;
    D3DLOCKED_RECT lr{};
    if (FAILED(sys->LockRect(0, &lr, nullptr, 0)) || !lr.pBits) {
        sys->Release();
        return false;
    }
    for (int y = 0; y < h; y++) std::memcpy(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y, px + static_cast<size_t>(y) * w, static_cast<size_t>(w) * 4);
    sys->UnlockRect(0);
    // (14/10) MANAGED: only sampled, so it survives a device reset (Real-time outdoor lamps no longer rebuilds every story's
    // maps after an alt-tab or a resolution change); filled through UpdateTexture from the system copy as before
    IDirect3DTexture9* tex = nullptr;
    if (defaultPool) { // (filled from the system copy on the GPU: no copy of it stays in system memory)
        bool okD = SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr)) && tex;
        okD = okD && SUCCEEDED(dev->UpdateTexture(sys, tex));
        sys->Release();
        if (!okD) {
            if (tex) tex->Release();
            return false;
        }
        *out = tex;
        return true;
    }
    bool ok = SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) && tex;
    if (ok) {
        D3DLOCKED_RECT mr{};
        ok = SUCCEEDED(tex->LockRect(0, &mr, nullptr, 0)) && mr.pBits;
        if (ok) {
            for (int y = 0; y < h; y++) std::memcpy(static_cast<BYTE*>(mr.pBits) + static_cast<size_t>(mr.Pitch) * y, px + static_cast<size_t>(y) * w, static_cast<size_t>(w) * 4);
            tex->UnlockRect(0);
        }
    }
    sys->Release();
    if (!ok) {
        if (tex) tex->Release();
        return false;
    }
    *out = tex;
    return true;
}

bool Engine::Begin(IDirect3DDevice9* dev) {
    D3D9Hooks::SettleDeferredShaders(dev);
    if (Platform::RemixBridge()) savedBridge_.Capture(dev);
    else {
        if (!saved_ && (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &saved_)) || !saved_)) return saved_ = nullptr, false; // (nothing to restore: nothing is touched)
        saved_->Capture();
        savedInput_ = ExtraHooks::MarkVertexInput();
    }
    for (DWORD i = 0; i < 4; i++)
        if (FAILED(dev->GetRenderTarget(i, &savedRt_[i]))) savedRt_[i] = nullptr;
    if (!c_.GetDepthStencil || FAILED(c_.GetDepthStencil(dev, &savedDs_))) savedDs_ = nullptr;
    // nothing of ours stays bound while it becomes a render target (the swapped maps are bound by the game's draws)
    for (DWORD s = 0; s < 16; s++) c_.SetTexture(dev, s, nullptr);
    for (DWORD s = D3DVERTEXTEXTURESAMPLER0; s <= D3DVERTEXTEXTURESAMPLER3; s++) c_.SetTexture(dev, s, nullptr);
    return true;
}
void Engine::End(IDirect3DDevice9* dev) {
    c_.SetRenderTarget(dev, 0, savedRt_[0]);
    for (DWORD i = 1; i < 4; i++) c_.SetRenderTarget(dev, i, savedRt_[i]);
    c_.SetDepthStencil(dev, savedDs_);
    if (savedBridge_.on) savedBridge_.Restore(dev, c_); // (after the targets too)
    else if (saved_) saved_->Apply(), ExtraHooks::RestoreVertexInput(savedInput_); // (after the targets: setting target 0 resets the viewport)
    if (c_.StateRestored) c_.StateRestored();
    for (auto*& s : savedRt_) Rel(s);
    Rel(savedDs_);
}

bool Engine::Target(IDirect3DDevice9* dev, IDirect3DTexture9* t, int w, int h) {
    IDirect3DSurface9* s = Surf(t);
    if (!s) return false;
    const bool ok = SUCCEEDED(c_.SetRenderTarget(dev, 0, s));
    s->Release();
    for (DWORD i = 1; i < 4; i++) c_.SetRenderTarget(dev, i, nullptr);
    const D3DVIEWPORT9 vp{0, 0, static_cast<DWORD>(w), static_cast<DWORD>(h), 0.0f, 1.0f};
    c_.SetViewport(dev, &vp);
    return ok;
}

namespace {
void PassStates(IDirect3DDevice9* dev) {
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_DEPTHBIAS, 0);
    dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    dev->SetRenderState(D3DRS_POINTSPRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_POINTSCALEENABLE, FALSE);
    const float one = 1.0f;
    DWORD ps;
    std::memcpy(&ps, &one, 4);
    dev->SetRenderState(D3DRS_POINTSIZE, ps);
    dev->SetRenderState(D3DRS_POINTSIZE_MIN, ps);
    dev->SetStreamSourceFreq(0, 1);
    dev->SetStreamSourceFreq(1, 1);
}
void PointSampler(IDirect3DDevice9* dev, DWORD s) {
    dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
    dev->SetSamplerState(s, D3DSAMP_MAXMIPLEVEL, 0);
    dev->SetSamplerState(s, D3DSAMP_MIPMAPLODBIAS, 0);
}
} // namespace

bool Engine::RenderShadows(IDirect3DDevice9* dev, const float (*pos)[3], int n, float farDist, std::string& err) {
    if (!ready_ || !EnsureAtlas(dev, err)) return false;
    if (!proxy_ || !proxyTris_) n = 0;
    IDirect3DSurface9* s = Surf(atlas_[atlasNow_]);
    if (!s) {
        err = "the shadow atlas has no surface";
        return false;
    }
    c_.SetRenderTarget(dev, 0, s);
    s->Release();
    for (DWORD i = 1; i < 4; i++) c_.SetRenderTarget(dev, i, nullptr);
    c_.SetDepthStencil(dev, atlasDepth_);
    const D3DVIEWPORT9 full{0, 0, static_cast<DWORD>(6 * face_), static_cast<DWORD>(kAtlasLamps * face_), 0.0f, 1.0f};
    c_.SetViewport(dev, &full);
    PassStates(dev);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFFFFFF, 1.0f, 0); // 1 = nothing in the way
    if (n <= 0) return true;
    dev->SetRenderState(D3DRS_ZENABLE, TRUE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetVertexDeclaration(shadowDecl_);
    dev->SetStreamSource(0, proxy_, 0, 24);
    c_.SetVertexShader(dev, vs_);
    c_.SetPixelShader(dev, ps_[kShadowPs]);
    const float A = farDist / (farDist - kNear), B = -kNear * farDist / (farDist - kNear);
    const float proj[4] = {A, B, 0, 0};
    c_.SetVsConst(dev, 4, proj, 1);
    for (int k = 0; k < n && k < kAtlasLamps; k++) {
        const float lamp[4] = {pos[k][0], pos[k][1] - RtLampProxy::kShadowDrop, pos[k][2], 1.0f / farDist}; // (the shadow's origin)
        c_.SetVsConst(dev, 3, lamp, 1);
        for (int f = 0; f < 6; f++) {
            float rows[3][4];
            for (int r = 0; r < 3; r++) rows[r][0] = kFaces[f][r][0], rows[r][1] = kFaces[f][r][1], rows[r][2] = kFaces[f][r][2], rows[r][3] = 0.0f;
            c_.SetVsConst(dev, 0, &rows[0][0], 3);
            const D3DVIEWPORT9 vp{static_cast<DWORD>(f * face_), static_cast<DWORD>(k * face_), static_cast<DWORD>(face_), static_cast<DWORD>(face_), 0.0f, 1.0f};
            c_.SetViewport(dev, &vp);
            c_.DrawPrimitive(dev, D3DPT_TRIANGLELIST, 0, static_cast<UINT>(proxyTris_));
            stats_.shadowDraws++;
        }
        stats_.shadowTiles += 6;
    }
    c_.SetDepthStencil(dev, nullptr);
    return true;
}

bool Engine::Accumulate(IDirect3DDevice9* dev, const Map& m, const RtLampModel::Lamp* lamps, int n, const Params& p, bool first, std::string& err) {
    if (!ready_ || !m.vb || !m.count || m.w <= 0 || m.h <= 0) {
        err = "nothing to relight";
        return false;
    }
    if (!EnsureAtlas(dev, err) || !EnsureScratch(dev, m.w, m.h, err)) return false;
    if (!m.dyn && !EnsureZeros(dev, m.count)) {
        err = "the zero stream could not be created";
        return false;
    }
    n = std::clamp(n, 0, kAtlasLamps);
    const int dst = first ? 0 : 1 - accCur_;
    if (!Target(dev, acc_[dst], m.w, m.h)) {
        err = "the sum could not be targeted";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    float c[101][4] = {};
    for (int i = 0; i < n; i++) { // one array per row kind (the HLSL's gPos .. gMisc), indexed by the lamp
        float rows[5][4];
        GpuLampLaw::Rows(lamps[i].law, rows);
        for (int r = 0; r < 5; r++) std::memcpy(c[r * 16 + i], rows[r], sizeof rows[r]);
        c[80 + i][0] = static_cast<float>(i); // its atlas tile
        c[80 + i][1] = lamps[i].mult;
    }
    c[96][0] = static_cast<float>(n), c[96][1] = p.thr, c[96][2] = p.fade ? 1.0f : 0.0f, c[96][3] = p.reachOn ? 1.0f : 0.0f;
    c[97][0] = p.radius, c[97][1] = static_cast<float>(face_), c[97][2] = 1.0f / static_cast<float>(6 * face_), c[97][3] = 1.0f / static_cast<float>(kAtlasLamps * face_);
    c[98][0] = p.aa, c[98][1] = p.normalOffset, c[98][2] = p.biasM, c[98][3] = p.biasTexels;
    c[99][0] = 1.0f / p.farDist, c[99][1] = p.farDist, c[99][2] = 1.0f / static_cast<float>(scratchW_), c[99][3] = 1.0f / static_cast<float>(scratchH_);
    c[100][0] = first ? 1.0f : 0.0f, c[100][1] = p.mask ? 1.0f : 0.0f, c[100][3] = static_cast<float>(p.debugLamp);
    c_.SetPsConst(dev, 0, &c[0][0], 101);
    std::memcpy(accC_, c, sizeof accC_);
    c_.SetTexture(dev, 0, atlas_[atlasNow_]);
    c_.SetTexture(dev, 1, first ? nullptr : acc_[accCur_]);
    PointSampler(dev, 0);
    PointSampler(dev, 1);
    dev->SetVertexDeclaration(texelDecl_);
    dev->SetStreamSource(0, m.vb, 0, sizeof(TexelVertex));
    dev->SetStreamSource(1, m.dyn ? m.dyn : zeros_, 0, sizeof(TexelDyn));
    TexelTarget(dev, m.w, m.h);
    c_.SetPixelShader(dev, ps_[p.fast ? kAccFastPs : kAccPs]);
    const HRESULT hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, m.count);
    c_.SetTexture(dev, 0, nullptr);
    c_.SetTexture(dev, 1, nullptr);
    dev->SetStreamSource(1, nullptr, 0, 0);
    c_.SetVertexShader(dev, nullptr);
    stats_.accDraws++;
    accCur_ = dst;
    if (FAILED(hr)) {
        err = std::format("the sum's draw failed ({:08X})", static_cast<unsigned>(hr));
        return false;
    }
    return true;
}

// The texel points' vertex shader and its target size (the viewport is the map: w x h)
void Engine::TexelTarget(IDirect3DDevice9* dev, int w, int h) {
    const float t[4] = {2.0f / static_cast<float>(w), -2.0f / static_cast<float>(h), 0, 0};
    c_.SetVsConst(dev, 0, t, 1);
    c_.SetVertexShader(dev, texelVs_);
}
void Engine::Quad(IDirect3DDevice9* dev, int w, int h, float u1, float v1) {
    const float x0 = -0.5f, y0 = -0.5f, x1 = static_cast<float>(w) - 0.5f, y1 = static_cast<float>(h) - 0.5f;
    const QuadV q[4] = {{x0, y0, 0, 1, 0, 0, {}}, {x1, y0, 0, 1, u1, 0, {}}, {x0, y1, 0, 1, 0, v1, {}}, {x1, y1, 0, 1, u1, v1, {}}};
    dev->SetFVF(kQuadFvf);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(QuadV));
}
void Engine::Blocks(IDirect3DDevice9* dev, const Map& m) {
    std::vector<QuadV> v;
    v.reserve(m.blocks.size() * 6);
    for (const Block& b : m.blocks) {
        const float x0 = static_cast<float>(b.x0) - 0.5f, y0 = static_cast<float>(b.y0) - 0.5f, x1 = static_cast<float>(b.x1) + 0.5f, y1 = static_cast<float>(b.y1) + 0.5f;
        const float r[4] = {static_cast<float>(b.x0), static_cast<float>(b.y0), static_cast<float>(b.x1), static_cast<float>(b.y1)};
        const auto P = [&](float x, float y) {
            QuadV q{x, y, 0, 1, x + 0.5f, y + 0.5f, {r[0], r[1], r[2], r[3]}};
            v.push_back(q);
        };
        P(x0, y0), P(x1, y0), P(x0, y1), P(x1, y0), P(x1, y1), P(x0, y1);
    }
    if (v.empty()) return;
    dev->SetFVF(kQuadFvf);
    // DrawPrimitiveUP: at most 65535 primitives a call on some drivers
    for (size_t at = 0; at < v.size(); at += 3 * 60000) {
        const UINT tris = static_cast<UINT>(std::min<size_t>((v.size() - at) / 3, 60000));
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, tris, v.data() + at, sizeof(QuadV));
    }
    stats_.blurDraws++;
}

bool Engine::Compose(IDirect3DDevice9* dev, const Map& m, IDirect3DBaseTexture9* game, IDirect3DTexture9* out, const Params& p, std::string& err,
                     IDirect3DTexture9* scale) {
    return ComposeImpl(dev, m, game, out, p, kComposePs, err, scale);
}
bool Engine::ComposeRlg(IDirect3DDevice9* dev, const Map& m, IDirect3DBaseTexture9* game, IDirect3DTexture9* out, const Params& p, std::string& err) {
    if (!table_ || !tableRows_) {
        err = "no room table";
        return false;
    }
    return ComposeImpl(dev, m, game, out, p, kComposeRlgPs, err);
}
bool Engine::ComposeImpl(IDirect3DDevice9* dev, const Map& m, IDirect3DBaseTexture9* game, IDirect3DTexture9* out, const Params& p, ShaderId psId, std::string& err,
                         IDirect3DTexture9* scale) {
    if (!ready_ || !out || !m.vb || !m.count) {
        err = "nothing to compose";
        return false;
    }
    if (!EnsureScratch(dev, m.w, m.h, err)) return false;
    if (m.blur && (!m.preblur || m.blocks.empty())) {
        err = "a class-2 wall atlas without its blocks";
        return false;
    }
    if (!m.dyn && !EnsureZeros(dev, m.count)) {
        err = "the zero stream could not be created";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    PointSampler(dev, 1);
    c_.SetVertexShader(dev, nullptr);
    if (psId != kComposePs) scale = nullptr;
    // 0. the outdoor scale: 0 (x 1) where no texel of the record lands. A blurred atlas's texels are drawn into a scratch
    // map (its size can pass the map's, and two targets must have one size): its scale into scratch 3 (free until the blur's
    // columns), copied into `scale` after the texels. The scale itself is not blurred (a smooth factor on the blurred colour)
    IDirect3DTexture9* const scaleTarget = !scale ? nullptr : m.blur ? scratch_[3] : scale;
    if (scaleTarget) {
        if (!Target(dev, scaleTarget, m.w, m.h)) {
            err = "the outdoor scale could not be targeted";
            return false;
        }
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    }
    // 1. the game's map as it is (every room of the story writes it; room 0's texels follow)
    if (!Target(dev, out, m.w, m.h)) {
        err = "the relit map could not be targeted";
        return false;
    }
    if (game) {
        c_.SetPixelShader(dev, ps_[kCopyPs]);
        c_.SetTexture(dev, 0, game);
        Quad(dev, m.w, m.h);
        c_.SetTexture(dev, 0, nullptr);
    } else
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    // 2. the texels: straight into the map, or (a blurred atlas) into the copy of the blocks before the blur
    IDirect3DTexture9* target = out;
    if (m.blur) {
        target = scratch_[0];
        if (!Target(dev, target, m.w, m.h)) {
            err = "the map before the blur could not be targeted";
            return false;
        }
        c_.SetPixelShader(dev, ps_[kCopyPs]);
        c_.SetTexture(dev, 0, m.preblur);
        Quad(dev, m.w, m.h);
        c_.SetTexture(dev, 0, nullptr);
    }
    {
        float c[100][4] = {};
        c[99][2] = 1.0f / static_cast<float>(scratchW_), c[99][3] = 1.0f / static_cast<float>(scratchH_);
        c_.SetPsConst(dev, 99, c[99], 1);
        const float flags[4] = {p.maskAllGpu ? 1.0f : 0.0f, FloatTarget(out), psId == kComposePs ? p.inK : 0.0f, p.inSoft ? 1.0f : 0.0f};
        c_.SetPsConst(dev, 101, flags, 1);
        if (psId == kComposePs && p.inK > 0.0f) c_.SetPsConst(dev, 104, &p.inFit[0][0], 4);
    }
    const bool keptX = psId == kComposePs && p.keptX;
    c_.SetPixelShader(dev, ps_[keptX ? kComposeK0Ps : psId]);
    c_.SetTexture(dev, 1, acc_[accCur_]);
    // (bit 8) the rooms' bases now, point sampled at the texel (InBase); none: gIB.z 0, the vertices' bases
    D3DSURFACE_DESC ibd{};
    const bool inBase = psId == kComposePs && p.inBase && SUCCEEDED(p.inBase->GetLevelDesc(0, &ibd));
    {
        const float ib[4] = {inBase ? 1.0f / static_cast<float>(ibd.Width) : 0.0f, inBase ? 1.0f / static_cast<float>(ibd.Height) : 0.0f, inBase ? 1.0f : 0.0f, 0.0f};
        c_.SetPsConst(dev, 127, ib, 1);
    }
    if (inBase) c_.SetTexture(dev, 10, p.inBase), PointSampler(dev, 10);
    if (keptX) {
        if (p.physX && !x_) return err = "no physical second sum", false;
        c_.SetTexture(dev, 3, p.physX ? x_ : acc_[1 - accCur_]);
        PointSampler(dev, 3);
    }
    if (psId == kComposeRlgPs) {
        const float t[4] = {1.0f / static_cast<float>(kTableCols), 1.0f / static_cast<float>(tableRows_), 0, 0};
        c_.SetPsConst(dev, 102, t, 1);
        c_.SetTexture(dev, 2, table_);
        PointSampler(dev, 2);
    }
    TexelTarget(dev, m.w, m.h);
    IDirect3DSurface9* scaleSurf = scaleTarget ? Surf(scaleTarget) : nullptr;
    if (scaleSurf) {
        if (FAILED(c_.SetRenderTarget(dev, 1, scaleSurf))) {
            scaleSurf->Release();
            err = "the outdoor scale could not be a second target";
            return false;
        }
        dev->SetRenderState(D3DRS_COLORWRITEENABLE1, 0xF);
    }
    dev->SetVertexDeclaration(texelDecl_);
    dev->SetStreamSource(0, m.vb, 0, sizeof(TexelVertex));
    dev->SetStreamSource(1, m.dyn ? m.dyn : zeros_, 0, sizeof(TexelDyn));
    const HRESULT hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, m.count);
    if (scaleSurf) {
        c_.SetRenderTarget(dev, 1, nullptr);
        scaleSurf->Release();
    }
    dev->SetStreamSource(1, nullptr, 0, 0);
    c_.SetTexture(dev, 1, nullptr);
    c_.SetTexture(dev, 2, nullptr);
    if (keptX) c_.SetTexture(dev, 3, nullptr);
    if (inBase) c_.SetTexture(dev, 10, nullptr);
    c_.SetVertexShader(dev, nullptr);
    stats_.composeDraws++;
    if (FAILED(hr)) {
        err = std::format("the texels' draw failed ({:08X})", static_cast<unsigned>(hr));
        return false;
    }
    if (scaleSurf && scaleTarget != scale) {
        if (!Target(dev, scale, m.w, m.h)) {
            err = "the outdoor scale could not be targeted";
            return false;
        }
        c_.SetPixelShader(dev, ps_[kCopyPs]);
        c_.SetTexture(dev, 0, scaleTarget);
        Quad(dev, m.w, m.h, static_cast<float>(m.w) / static_cast<float>(scratchW_), static_cast<float>(m.h) / static_cast<float>(scratchH_));
        c_.SetTexture(dev, 0, nullptr);
    }
    if (!m.blur) return true;
    // 3. the game's wall blur: [passes] x (rows, then columns), and apart the rows only (each block's first and last rows)
    const float inv[4] = {1.0f / static_cast<float>(scratchW_), 1.0f / static_cast<float>(scratchH_), 0, 0};
    c_.SetPsConst(dev, 0, inv, 1);
    const auto pass = [&](IDirect3DTexture9* src, IDirect3DTexture9* dst, ShaderId ps) {
        if (!Target(dev, dst, m.w, m.h)) return false;
        c_.SetPixelShader(dev, ps_[ps]);
        c_.SetTexture(dev, 0, src);
        Blocks(dev, m);
        c_.SetTexture(dev, 0, nullptr);
        return true;
    };
    IDirect3DTexture9* rows = scratch_[0];
    for (UINT k = 0; k < m.passes; k++) {
        IDirect3DTexture9* dst = scratch_[1 + (k & 1)];
        if (!pass(rows, dst, kBlurRowPs)) {
            err = "a blur pass could not be targeted";
            return false;
        }
        rows = dst;
    }
    IDirect3DTexture9* full = scratch_[0];
    for (UINT k = 0; k < m.passes; k++) {
        if (!pass(full, scratch_[3], kBlurRowPs) || !pass(scratch_[3], scratch_[4], kBlurColPs)) {
            err = "a blur pass could not be targeted";
            return false;
        }
        full = scratch_[4];
    }
    if (!Target(dev, out, m.w, m.h)) {
        err = "the relit map could not be targeted";
        return false;
    }
    c_.SetPixelShader(dev, ps_[kBlockPs]);
    c_.SetTexture(dev, 0, full);
    c_.SetTexture(dev, 1, rows);
    Blocks(dev, m);
    c_.SetTexture(dev, 0, nullptr);
    c_.SetTexture(dev, 1, nullptr);
    return true;
}

// ---- GPU lamps for every room ----
bool Engine::EnsureTiles(IDirect3DDevice9* dev, int rows, std::string& err, bool* kept) {
    if (kept) *kept = false;
    if (!tileMaxH_) { // (the tiles the device's texture height and width take, once)
        D3DCAPS9 caps{};
        const int face = std::max(face_, 1);
        const bool got = SUCCEEDED(dev->GetDeviceCaps(&caps));
        // (8192 at most: a 15360-texel column rasterized one shadow texel differently, one sum of 2720 off; up to 8192 bit for bit)
        tileMaxH_ = std::max(1, std::min(8192, got ? static_cast<int>(caps.MaxTextureHeight) : 4096) / face);
        tileMaxW_ = std::max(1, std::min(8192, got ? static_cast<int>(caps.MaxTextureWidth) : 4096) / (6 * face));
    }
    rows = std::clamp(rows, 1, std::min(128, tileMaxH_ * tileMaxW_));
    // (an atlas the device could not make, low video memory: a smaller one, not the same size failing every frame with no lamps)
    if (tileFailRows_) rows = std::min(rows, std::max(1, tileFailRows_ * 3 / 4));
    if (tiles_ && tilesDepth_ && tileRows_ == rows) return kept && (*kept = true), true;
    // (grown: the old atlas's tiles copied into the new one, each to its place there, so no lamp's shadow is rendered again; a tile
    // copied holds the texels its render left, which a render in another place gives bit for bit: rt_lamps_test)
    IDirect3DTexture9* old = rows > tileRows_ && tilesDepth_ ? tiles_ : nullptr;
    const int oldRows = tileRows_, oldPer = tilePer_;
    const D3DFORMAT oldFmt = tilesFmt_;
    if (!old) Rel(tiles_);
    tiles_ = nullptr;
    Rel(tilesDepth_);
    tileRows_ = 0;
    const int cols = (rows + tileMaxH_ - 1) / tileMaxH_, per = (rows + cols - 1) / cols; // (as square as the columns let it be)
    const UINT w = static_cast<UINT>(6 * face_ * cols), h = static_cast<UINT>(per * face_);
    tilesFmt_ = D3DFMT_G16R16F;
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F, D3DPOOL_DEFAULT, &tiles_, nullptr)) || !tiles_) {
        tiles_ = nullptr;
        tilesFmt_ = D3DFMT_G32R32F;
        if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G32R32F, D3DPOOL_DEFAULT, &tiles_, nullptr)) || !tiles_) {
            tiles_ = nullptr;
            Rel(old);
            tileFailRows_ = tileFailRows_ ? std::min(tileFailRows_, rows) : rows;
            err = std::format("the {}x{} kept shadow atlas could not be created", w, h);
            return false;
        }
    }
    if (FAILED(dev->CreateDepthStencilSurface(w, h, D3DFMT_D24X8, D3DMULTISAMPLE_NONE, 0, TRUE, &tilesDepth_, nullptr)) || !tilesDepth_) {
        Rel(tiles_);
        Rel(old);
        tileFailRows_ = tileFailRows_ ? std::min(tileFailRows_, rows) : rows;
        err = std::format("the {}x{} D24X8 depth of the kept shadow atlas could not be created", w, h);
        return false;
    }
    tileRows_ = rows, tilePer_ = per, tileCols_ = cols;
    if (old) {
        IDirect3DSurface9 *from = Surf(old), *to = Surf(tiles_);
        bool ok = from && to && oldFmt == tilesFmt_;
        for (int t = 0; ok && t < oldRows; t++) {
            int fc = 0, tr = 0;
            TileAt(t, fc, tr);
            const LONG f = face_, ox = static_cast<LONG>(t / oldPer * 6 * f), oy = static_cast<LONG>(t % oldPer * f);
            const RECT src{ox, oy, ox + 6 * f, oy + f}, dst{fc * f, tr * f, (fc + 6) * f, (tr + 1) * f};
            ok = SUCCEEDED(dev->StretchRect(from, &src, to, &dst, D3DTEXF_NONE));
        }
        if (from) from->Release();
        if (to) to->Release();
        Rel(old);
        if (kept) *kept = ok;
    }
    return true;
}
bool Engine::RenderShadowTile(IDirect3DDevice9* dev, const float pos[3], int tile, float farDist, std::string& err) {
    return RenderShadowTileRanges(dev, pos, tile, farDist, {{0u, static_cast<UINT>(tileProxySet_ ? tileProxyTris_ : proxyTris_)}}, err);
}
bool Engine::RenderShadowTileRanges(IDirect3DDevice9* dev, const float pos[3], int tile, float farDist, const std::vector<std::pair<UINT, UINT>>& ranges, std::string& err) {
    if (!ready_ || !tiles_ || !tilesDepth_ || tile < 0 || tile >= tileRows_) {
        err = "the kept shadow atlas is not ready";
        return false;
    }
    IDirect3DSurface9* s = Surf(tiles_);
    if (!s) {
        err = "the kept shadow atlas has no surface";
        return false;
    }
    c_.SetRenderTarget(dev, 0, s);
    s->Release();
    for (DWORD i = 1; i < 4; i++) c_.SetRenderTarget(dev, i, nullptr);
    c_.SetDepthStencil(dev, tilesDepth_);
    PassStates(dev);
    // the tile: cleared to "nothing in the way" (Clear honours the viewport)
    int fc = 0, tr = 0;
    TileAt(tile, fc, tr);
    const D3DVIEWPORT9 row{static_cast<DWORD>(fc * face_), static_cast<DWORD>(tr * face_), static_cast<DWORD>(6 * face_), static_cast<DWORD>(face_), 0.0f, 1.0f};
    c_.SetViewport(dev, &row);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFFFFFF, 1.0f, 0);
    // (the tiles' own occluders once set: physical indoor lamps' proxy with open tops, none when it is empty; else the outdoor one)
    IDirect3DVertexBuffer9* const vb = tileProxySet_ ? tileProxy_ : proxy_;
    const size_t tris = tileProxySet_ ? tileProxyTris_ : proxyTris_;
    if (vb && tris) {
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        dev->SetVertexDeclaration(shadowDecl_);
        dev->SetStreamSource(0, vb, 0, 24);
        c_.SetVertexShader(dev, vs_);
        c_.SetPixelShader(dev, ps_[kShadowPs]);
        const float A = farDist / (farDist - kNear), B = -kNear * farDist / (farDist - kNear);
        const float proj[4] = {A, B, 0, 0};
        c_.SetVsConst(dev, 4, proj, 1);
        const float lamp[4] = {pos[0], pos[1] - RtLampProxy::kShadowDrop, pos[2], 1.0f / farDist}; // (the shadow's origin)
        c_.SetVsConst(dev, 3, lamp, 1);
        for (int f = 0; f < 6; f++) {
            float rows[3][4];
            for (int r = 0; r < 3; r++) rows[r][0] = kFaces[f][r][0], rows[r][1] = kFaces[f][r][1], rows[r][2] = kFaces[f][r][2], rows[r][3] = 0.0f;
            c_.SetVsConst(dev, 0, &rows[0][0], 3);
            const D3DVIEWPORT9 vp{static_cast<DWORD>((fc + f) * face_), static_cast<DWORD>(tr * face_), static_cast<DWORD>(face_), static_cast<DWORD>(face_), 0.0f, 1.0f};
            c_.SetViewport(dev, &vp);
            for (const auto& [first, count] : ranges) {
                if (!count || first >= tris) continue;
                c_.DrawPrimitive(dev, D3DPT_TRIANGLELIST, first * 3, static_cast<UINT>(std::min<size_t>(count, tris - first)));
                stats_.shadowDraws++;
            }
        }
        stats_.shadowTiles += 6;
    }
    c_.SetDepthStencil(dev, nullptr);
    return true;
}
bool Engine::SetTable(IDirect3DDevice9* dev, const float* rgba, int rows, std::string& err) {
    rows = std::max(rows, 1);
    if (!table_ || !tableSys_ || rows > tableCap_) {
        Rel(table_);
        Rel(tableSys_);
        tableCap_ = 0;
        const int cap = std::max(rows, 64);
        if (FAILED(dev->CreateTexture(kTableCols, cap, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &tableSys_, nullptr)) || !tableSys_ ||
            FAILED(dev->CreateTexture(kTableCols, cap, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &table_, nullptr)) || !table_) {
            Rel(table_);
            Rel(tableSys_);
            err = "the room table (A32B32G32R32F) could not be created";
            return false;
        }
        tableCap_ = cap;
    }
    D3DLOCKED_RECT lr{};
    if (FAILED(tableSys_->LockRect(0, &lr, nullptr, 0)) || !lr.pBits) {
        err = "the room table could not be locked";
        return false;
    }
    for (int y = 0; y < tableCap_; y++) {
        float* dst = reinterpret_cast<float*>(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y);
        if (y < rows) std::memcpy(dst, rgba + static_cast<size_t>(y) * kTableCols * 4, static_cast<size_t>(kTableCols) * 16);
        else std::memset(dst, 0, static_cast<size_t>(kTableCols) * 16);
    }
    tableSys_->UnlockRect(0);
    if (FAILED(dev->UpdateTexture(tableSys_, table_))) {
        err = "the room table could not be uploaded";
        return false;
    }
    tableRows_ = tableCap_;
    return true;
}
bool Engine::SetBlockers(IDirect3DDevice9* dev, const BlockerTable& t, std::string& err) {
    blkBound_.reset();
    const int w = BlockerTable::kMaxWidth, h = BlockerTable::TexHeight(t.rows.size(), blk_ ? blkH_ : 0);
    if (!blk_ || blkW_ != w || blkH_ != h) {
        Rel(blk_);
        Rel(blkSys_);
        blkW_ = blkH_ = 0;
        if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &blk_, nullptr)) || !blk_) {
            blk_ = nullptr;
            return err = std::format("the {}x{} blocker table could not be created", w, h), false;
        }
        blkW_ = w, blkH_ = h;
    }
    if (!blkSys_ && (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &blkSys_, nullptr)) || !blkSys_)) {
        blkSys_ = nullptr;
        return err = "the blocker table's copy could not be created", false;
    }
    D3DLOCKED_RECT lr{};
    bool ok = SUCCEEDED(blkSys_->LockRect(0, &lr, nullptr, 0)) && lr.pBits;
    if (ok) {
        for (int y = 0; y < h; y++) {
            float* dst = reinterpret_cast<float*>(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y);
            const size_t at = static_cast<size_t>(y) * w, n = std::min<size_t>(w, t.rows.size() > at ? t.rows.size() - at : 0);
            if (n) std::memcpy(dst, t.rows.data() + at, n * sizeof(BlockerTable::Row));
            std::memset(dst + n * 4, 0, (w - n) * sizeof(BlockerTable::Row));
        }
        blkSys_->UnlockRect(0);
        ok = SUCCEEDED(dev->UpdateTexture(blkSys_, blk_));
    }
    return ok || (err = "the blocker table could not be uploaded", false);
}
bool Engine::SetBlockers(IDirect3DDevice9* dev, const std::shared_ptr<const BlockerTable>& t, std::string& err) {
    if (!t) return err = "no blocker table", false;
    if (blk_ && t == blkBound_) return true; // (bound already: a room's maps, a relight round after another)
    if (!SetBlockers(dev, *t, err)) return false;
    blkBound_ = t;
    return true;
}
bool Engine::AccumulateRlg(IDirect3DDevice9* dev, const Map& m, const RtLampModel::Lamp* lamps, const int* tiles, int n, const Params& p, bool first, std::string& err,
                           bool phys, const float (*t3From)[3], bool physX) {
    if (!ready_ || (!m.pts && (!m.vb || !m.count)) || m.w <= 0 || m.h <= 0) {
        err = "nothing to relight";
        return false;
    }
    if (!tiles_ || !table_ || (phys && (!blk_ || (!t3From && n > 0)))) {
        err = "the kept shadow atlas, the room table or the blocker table is missing";
        return false;
    }
    if (!EnsureScratch(dev, m.w, m.h, err)) return false;
    if (!m.pts && !m.dyn && !EnsureZeros(dev, m.count)) {
        err = "the zero stream could not be created";
        return false;
    }
    n = std::clamp(n, 0, phys ? kPhysBatch : kAtlasLamps);
    if (phys && (!t3_ || t3W_ != scratchW_ || t3H_ != scratchH_)) { // (the batch's 3D tests: as large as the sums)
        Rel(t3_);
        t3W_ = t3H_ = 0;
        if (FAILED(dev->CreateTexture(scratchW_, scratchH_, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &t3_, nullptr)) || !t3_) {
            t3_ = nullptr;
            err = std::format("the {}x{} A32B32G32R32F 3D tests could not be created", scratchW_, scratchH_);
            return false;
        }
        t3W_ = scratchW_, t3H_ = scratchH_;
    }
    const int dst = first ? 0 : 1 - accCur_;
    if (!Target(dev, phys ? t3_ : acc_[dst], m.w, m.h)) {
        err = "the sum could not be targeted";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    float c[103][4] = {};
    for (int i = 0; i < n; i++) {
        float rows[5][4];
        GpuLampLaw::Rows(lamps[i].law, rows);
        for (int r = 0; r < 5; r++) std::memcpy(c[r * 16 + i], rows[r], sizeof rows[r]);
        int fc = 0, tr = 0;
        TileAt(tiles[i], fc, tr);
        c[80 + i][0] = static_cast<float>(tr), c[80 + i][2] = static_cast<float>(fc); // (its row, its column's first face: Stored)
        c[80 + i][1] = lamps[i].mult;
    }
    c[96][0] = static_cast<float>(n), c[96][1] = p.thr, c[96][2] = p.fade ? 1.0f : 0.0f, c[96][3] = p.reachOn ? 1.0f : 0.0f;
    c[97][0] = p.radius, c[97][1] = static_cast<float>(face_), c[97][2] = 1.0f / static_cast<float>(6 * face_ * tileCols_), c[97][3] = 1.0f / static_cast<float>(tilePer_ * face_);
    c[98][0] = p.aa, c[98][1] = p.normalOffset, c[98][2] = p.biasM, c[98][3] = p.biasTexels;
    c[99][0] = 1.0f / p.farDist, c[99][1] = p.farDist, c[99][2] = 1.0f / static_cast<float>(scratchW_), c[99][3] = 1.0f / static_cast<float>(scratchH_);
    c[100][0] = first ? 1.0f : 0.0f, c[100][1] = p.mask ? 1.0f : 0.0f, c[100][3] = -1.0f;
    c[102][0] = 1.0f / static_cast<float>(kTableCols), c[102][1] = 1.0f / static_cast<float>(tableRows_);
    c_.SetPsConst(dev, 0, &c[0][0], 103);
    c_.SetTexture(dev, 0, tiles_);
    c_.SetTexture(dev, 1, first ? nullptr : acc_[accCur_]);
    c_.SetTexture(dev, 2, table_);
    PointSampler(dev, 0);
    PointSampler(dev, 1);
    PointSampler(dev, 2);
    float k[5][4] = {{static_cast<float>(blkW_), 1.0f / static_cast<float>(blkW_), 1.0f / static_cast<float>(blkH_), p.edgeR}};
    if (phys) {
        for (int i = 0; i < n; i++) std::memcpy(k[1 + i], t3From[i], 3 * sizeof(float)), k[1 + i][3] = GpuLampLaw::TubeStep(lamps[i].law, k[1 + i][1]);
        c_.SetPsConst(dev, 103, &k[0][0], 5);
        const float gl[4] = {p.paneFirst, p.paneCount, 0.0f, std::log2(WallOpenings::kWindowPass)};
        c_.SetPsConst(dev, 111, gl, 1);
        const float bn[4] = {static_cast<float>(p.bounceN), 0.0f, 0.0f, 0.0f};
        if (p.bounceN) c_.SetPsConst(dev, 112, &p.bounceRows[0][0], 12);
        c_.SetPsConst(dev, 124, bn, 1);
        c_.SetTexture(dev, 4, blk_);
        PointSampler(dev, 4);
    }
    HRESULT hr = S_OK;
    if (m.pts) {
        for (int i = 0; i < 4; i++) c_.SetTexture(dev, 6 + i, m.pts->t[i]), PointSampler(dev, 6 + i);
        c_.SetVertexShader(dev, nullptr);
    } else {
        dev->SetVertexDeclaration(texelDecl_);
        dev->SetStreamSource(0, m.vb, 0, sizeof(TexelVertex));
        dev->SetStreamSource(1, m.dyn ? m.dyn : zeros_, 0, sizeof(TexelDyn));
        TexelTarget(dev, m.w, m.h);
    }
    if (phys) { // the batch's 3D tests first (T3dPS), then the lamps over them
        if (m.pts) {
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFFFFFFFF, 1.0f, 0); // (the lamps past the batch, as T3dPS leaves them)
            c_.SetPixelShader(dev, ps_[kT3dDensePs]);
            float q[4] = {1.0f / static_cast<float>(m.pts->w), 1.0f / static_cast<float>(m.pts->h), 0.0f, 0.0f};
            c_.SetPsConst(dev, 109, q, 1); // (a batch of no lamp reads its points too: AccPhysInPS)
            for (int i = 0; i < n; i++) {
                q[2] = static_cast<float>(i);
                c_.SetPsConst(dev, 109, q, 1);
                c_.SetPsConst(dev, 110, k[1 + i], 1);
                const float lot[4] = {lamps[i].law.pos[0], lamps[i].law.pos[1], lamps[i].law.pos[2], 0.0f};
                c_.SetPsConst(dev, 126, lot, 1);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE, 1u << i);
                Blocks(dev, m);
            }
            dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        } else {
            c_.SetPixelShader(dev, ps_[kT3dPs]);
            hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, m.count);
        }
        IDirect3DSurface9* s = Surf(acc_[dst]);
        if (!s || FAILED(c_.SetRenderTarget(dev, 0, s))) hr = E_FAIL;
        if (s) s->Release();
        const D3DVIEWPORT9 vp{0, 0, static_cast<DWORD>(m.w), static_cast<DWORD>(m.h), 0.0f, 1.0f};
        c_.SetViewport(dev, &vp);
        c_.SetTexture(dev, 5, t3_);
        PointSampler(dev, 5);
    }
    c_.SetPixelShader(dev, ps_[phys ? (m.pts ? (p.fast ? kAccPhysInFastPs : kAccPhysInPs) : (p.fast ? kAccPhysFastPs : kAccPhysPs)) : (p.fast ? kAccRlgFastPs : kAccRlgPs)]);
    if (m.pts) Blocks(dev, m);
    else if (SUCCEEDED(hr)) hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, m.count);
    if (SUCCEEDED(hr) && phys && physX) { // (room 0) the batch's floor mask and exit light added into the second sum
        IDirect3DSurface9* s = x_ ? Surf(x_) : nullptr;
        if (!s || FAILED(c_.SetRenderTarget(dev, 0, s))) hr = E_FAIL;
        if (s) s->Release();
        const D3DVIEWPORT9 vp{0, 0, static_cast<DWORD>(m.w), static_cast<DWORD>(m.h), 0.0f, 1.0f};
        c_.SetViewport(dev, &vp);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        c_.SetPixelShader(dev, ps_[kAccPhysXPs]);
        if (SUCCEEDED(hr)) hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, m.count);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        stats_.accDraws++;
    }
    c_.SetTexture(dev, 0, nullptr);
    c_.SetTexture(dev, 1, nullptr);
    c_.SetTexture(dev, 2, nullptr);
    if (phys) c_.SetTexture(dev, 4, nullptr), c_.SetTexture(dev, 5, nullptr);
    if (m.pts)
        for (int i = 0; i < 4; i++) c_.SetTexture(dev, 6 + i, nullptr);
    dev->SetStreamSource(1, nullptr, 0, 0);
    c_.SetVertexShader(dev, nullptr);
    stats_.accDraws++;
    accCur_ = dst;
    if (FAILED(hr)) {
        err = std::format("the sum's draw failed ({:08X})", static_cast<unsigned>(hr));
        return false;
    }
    return true;
}
bool Engine::SeedAcc(IDirect3DDevice9* dev, IDirect3DTexture9* from, int w, int h, std::string& err) {
    if (!ready_ || !from) {
        err = "no kept sum";
        return false;
    }
    if (!EnsureScratch(dev, w, h, err)) return false;
    if (!Target(dev, acc_[0], w, h)) {
        err = "the sum could not be targeted";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    c_.SetVertexShader(dev, nullptr);
    c_.SetPixelShader(dev, ps_[kCopyPs]);
    c_.SetTexture(dev, 0, from);
    Quad(dev, w, h);
    c_.SetTexture(dev, 0, nullptr);
    accCur_ = 0;
    return true;
}
bool Engine::StoreAcc(IDirect3DDevice9* dev, IDirect3DTexture9* to, int w, int h, std::string& err) {
    if (!ready_ || !to || !acc_[accCur_] || w > scratchW_ || h > scratchH_) {
        err = "no sum to keep";
        return false;
    }
    if (!Target(dev, to, w, h)) {
        err = "the kept sum could not be targeted";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    c_.SetVertexShader(dev, nullptr);
    c_.SetPixelShader(dev, ps_[kCopyPs]);
    c_.SetTexture(dev, 0, acc_[accCur_]);
    Quad(dev, w, h, static_cast<float>(w) / static_cast<float>(scratchW_), static_cast<float>(h) / static_cast<float>(scratchH_));
    c_.SetTexture(dev, 0, nullptr);
    return true;
}
bool Engine::ReadTexture(IDirect3DDevice9* dev, IDirect3DTexture9* t, int w, int h, std::vector<uint32_t>& out) {
    if (!t) return false;
    IDirect3DSurface9* src = Surf(t);
    IDirect3DSurface9* sys = nullptr;
    bool ok = src && SUCCEEDED(dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr)) && sys && SUCCEEDED(dev->GetRenderTargetData(src, sys));
    if (ok) {
        D3DLOCKED_RECT lr{};
        ok = SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY));
        if (ok) {
            out.resize(static_cast<size_t>(w) * h);
            for (int y = 0; y < h; y++) std::memcpy(out.data() + static_cast<size_t>(y) * w, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y, static_cast<size_t>(w) * 4);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (src) src->Release();
    return ok;
}

bool Engine::CopyTexture(IDirect3DDevice9* dev, IDirect3DBaseTexture9* src, IDirect3DTexture9* out, int w, int h, std::string& err) {
    if (!ready_ || !src || !out || w <= 0 || h <= 0) {
        err = "nothing to copy";
        return false;
    }
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    c_.SetVertexShader(dev, nullptr);
    if (!Target(dev, out, w, h)) {
        err = "the copy could not be targeted";
        return false;
    }
    c_.SetPixelShader(dev, ps_[kCopyPs]);
    c_.SetTexture(dev, 0, src);
    Quad(dev, w, h);
    c_.SetTexture(dev, 0, nullptr);
    return true;
}

IDirect3DTexture9* Engine::KeepCopy(IDirect3DDevice9* dev, IDirect3DTexture9* src, int w, int h, std::string& err) {
    auto it = std::find_if(keptCopies_.begin(), keptCopies_.end(), [&](const KeptTex& k) { return k.w == w && k.h == h; });
    if (it == keptCopies_.end()) {
        KeptTex k{w, h, nullptr};
        if (w <= 0 || h <= 0 || FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &k.t, nullptr)) || !k.t)
            return err = "the kept copy could not be made", nullptr;
        keptCopies_.push_back(k);
        it = keptCopies_.end() - 1;
    }
    return CopyTexture(dev, src, it->t, w, h, err) ? it->t : nullptr;
}
bool Engine::CopyRects(IDirect3DDevice9* dev, const std::vector<Block>& rects, IDirect3DTexture9* src, IDirect3DTexture9* out, int w, int h, std::string& err) {
    if (rects.empty()) return true;
    if (!ready_ || !src || !out || w <= 0 || h <= 0) return err = "nothing to copy", false;
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    c_.SetVertexShader(dev, nullptr);
    if (!Target(dev, out, w, h)) return err = "the copy could not be targeted", false;
    c_.SetPixelShader(dev, ps_[kCopyPs]);
    c_.SetTexture(dev, 0, src);
    // (as Quad: a texel's centre samples (x + 0.5) / w, the texel itself with the point sampler)
    std::vector<QuadV> v;
    v.reserve(rects.size() * 6);
    const float iw = 1.0f / static_cast<float>(w), ih = 1.0f / static_cast<float>(h);
    for (const Block& b : rects) {
        const float x0 = static_cast<float>(b.x0) - 0.5f, y0 = static_cast<float>(b.y0) - 0.5f, x1 = static_cast<float>(b.x1) + 0.5f, y1 = static_cast<float>(b.y1) + 0.5f;
        const auto P = [&](float x, float y) { v.push_back(QuadV{x, y, 0, 1, (x + 0.5f) * iw, (y + 0.5f) * ih, {}}); };
        P(x0, y0), P(x1, y0), P(x0, y1), P(x1, y0), P(x1, y1), P(x0, y1);
    }
    dev->SetFVF(kQuadFvf);
    bool ok = true;
    for (size_t at = 0; ok && at < v.size(); at += 3 * 60000) { // (DrawPrimitiveUP: at most 65535 primitives a call on some drivers)
        const UINT tris = static_cast<UINT>(std::min<size_t>((v.size() - at) / 3, 60000));
        ok = SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, tris, v.data() + at, sizeof(QuadV)));
    }
    c_.SetTexture(dev, 0, nullptr);
    return ok ? true : (err = "the rects' copy failed", false);
}

bool Engine::ReadFloat4(IDirect3DDevice9* dev, IDirect3DTexture9* t, int w, int h, std::vector<float>& out) {
    if (!t || w <= 0 || h <= 0) return false;
    IDirect3DSurface9* src = Surf(t);
    IDirect3DSurface9* sys = nullptr;
    bool ok = src && SUCCEEDED(dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr)) && sys && SUCCEEDED(dev->GetRenderTargetData(src, sys));
    if (ok) {
        D3DLOCKED_RECT lr{};
        ok = SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY));
        if (ok) {
            try {
                out.resize(static_cast<size_t>(w) * h * 4);
                for (int y = 0; y < h; y++)
                    std::memcpy(out.data() + static_cast<size_t>(y) * w * 4, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y, static_cast<size_t>(w) * 16);
            } catch (...) {
                ok = false;
            }
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (src) src->Release();
    return ok;
}

// ---- GPU room lamps ----
void PhysPoints::Release() {
    for (auto*& x : t) Rel(x);
    w = h = 0;
    rects.clear();
}
void KeptMapGpu::Release() {
    for (IDirect3DVertexBuffer9** v : {&parts, &texels, &walls, &copies, &restores, &texelsHi, &placesHi}) Rel(*v);
    Rel(layout);
    phys.Release(), physHi.Release();
    nTexels = nWalls = nCopies = nRestores = nTexelsHi = nPlacesHi = 0;
    bytes = 0;
}
namespace {
// v's points into g (w x h): false when one falls outside, or a place is left empty or filled twice (a quad draws every place of a rect)
bool MakePhysPoints(IDirect3DDevice9* dev, const std::vector<TexelVertex>& v, int w, int h, PhysPoints& g) {
    if (v.empty()) return true;
    if (w <= 0 || h <= 0) return false;
    std::vector<int> rowW(static_cast<size_t>(h), 0);
    for (const TexelVertex& t : v) {
        const int x = static_cast<int>(t.x), y = static_cast<int>(t.y);
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        rowW[y] = std::max(rowW[y], x + 1);
    }
    size_t filled = 0;
    for (int y = 0; y < h; y++) {
        filled += rowW[y];
        if (rowW[y] && (g.rects.empty() || g.rects.back().x1 != rowW[y] - 1)) g.rects.push_back({0, y, rowW[y] - 1, y});
        else if (rowW[y]) g.rects.back().y1 = y;
    }
    if (filled != v.size()) return false;
    IDirect3DTexture9* sys = nullptr;
    if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || !sys) return false;
    bool ok = true;
    for (int i = 0; ok && i < 4; i++) {
        D3DLOCKED_RECT lr{};
        ok = SUCCEEDED(sys->LockRect(0, &lr, nullptr, 0)) && lr.pBits;
        if (ok) {
            for (const TexelVertex& t : v) {
                const float* src = i == 0 ? t.p : i == 1 ? t.n : i == 2 ? t.mask : t.base;
                std::memcpy(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * static_cast<int>(t.y) + static_cast<size_t>(t.x) * 16, src, 16);
            }
            sys->UnlockRect(0);
        }
        ok = ok && SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &g.t[i], nullptr)) && g.t[i] && SUCCEEDED(dev->UpdateTexture(sys, g.t[i]));
    }
    sys->Release();
    g.w = w, g.h = h;
    return ok;
}
} // namespace
bool Engine::UploadKept(IDirect3DDevice9* dev, const KeptMapData& d, KeptMapGpu& g) {
    g.Release();
    g.w = d.w, g.h = d.h, g.accW = d.accW, g.accH = d.accH, g.layoutW = d.layoutW, g.layoutH = d.layoutH, g.blur = d.blur;
    g.ranges = d.ranges, g.extRects = d.extRects, g.outs = d.outs, g.passes = d.passes;
    const auto vb = [&](const std::vector<TexelVertex>& v, IDirect3DVertexBuffer9*& out, UINT& n) {
        n = static_cast<UINT>(v.size());
        g.bytes += v.size() * sizeof(TexelVertex);
        return v.empty() || MakeVb(dev, v.data(), n, &out, true);
    };
    UINT parts = 0;
    bool ok = vb(d.parts, g.parts, parts) && vb(d.texels, g.texels, g.nTexels) && vb(d.wallTexels, g.walls, g.nWalls) && vb(d.copies, g.copies, g.nCopies) &&
              vb(d.restores, g.restores, g.nRestores) && vb(d.texelsHi, g.texelsHi, g.nTexelsHi) && vb(d.placesHi, g.placesHi, g.nPlacesHi) &&
              MakePhysPoints(dev, d.phys, d.accW, d.accH, g.phys) && MakePhysPoints(dev, d.physHi, 2 * d.accW, 2 * d.accH, g.physHi);
    g.bytes += (static_cast<size_t>(g.phys.w) * g.phys.h + static_cast<size_t>(g.physHi.w) * g.physHi.h) * 64;
    if (ok && !d.layout.empty()) {
        ok = d.layout.size() == static_cast<size_t>(d.layoutW) * d.layoutH && MakePreblur(dev, d.layoutW, d.layoutH, d.layout.data(), &g.layout, true);
        g.bytes += d.layout.size() * 4;
    }
    if (!ok) g.Release();
    return ok;
}
namespace {
// The device adds into an A32B32G32R32F target (post-pixel-shader blending)
bool FloatBlend(IDirect3DDevice9* dev) {
    IDirect3D9* d3d = nullptr;
    D3DDEVICE_CREATION_PARAMETERS cp{};
    D3DDISPLAYMODE dm{};
    if (FAILED(dev->GetDirect3D(&d3d)) || !d3d) return false;
    const bool ok = SUCCEEDED(dev->GetCreationParameters(&cp)) && SUCCEEDED(dev->GetDisplayMode(0, &dm)) &&
                    d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format, D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, D3DRTYPE_TEXTURE,
                                           D3DFMT_A32B32G32R32F) == D3D_OK;
    d3d->Release();
    return ok;
}
} // namespace
// Each range's parts (one lamp) added at their places of the bound target (w x h): mult x fade(law x A) x B, the law the
// GPU's or (lawOk 2) the lamp's colour alone
bool Engine::DrawKeptParts(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, const std::vector<std::pair<UINT, UINT>>& ranges, const GpuLampLaw::Lamp* laws,
                           const char* lawOk, float thr, int w, int h, ShaderId ps) {
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    c_.SetPixelShader(dev, ps_[ps]);
    dev->SetVertexDeclaration(texelDecl_);
    dev->SetStreamSource(0, vb, 0, sizeof(TexelVertex));
    dev->SetStreamSource(1, zeros_, 0, sizeof(TexelDyn));
    TexelTarget(dev, w, h);
    float c[97][4] = {};
    c[96][0] = 1.0f, c[96][1] = thr;
    bool ok = true;
    for (size_t l = 0; ok && l < ranges.size(); l++) {
        if (!lawOk[l] || !ranges[l].second) continue;
        float rows[5][4];
        GpuLampLaw::Rows(laws[l], rows);
        for (int r = 0; r < 5; r++) std::memcpy(c[r * 16], rows[r], sizeof rows[r]);
        c[96][2] = lawOk[l] == 2 ? 1.0f : 0.0f;
        c_.SetPsConst(dev, 0, &c[0][0], 97);
        ok = SUCCEEDED(c_.DrawPrimitive(dev, D3DPT_POINTLIST, ranges[l].first, ranges[l].second));
        stats_.accDraws++;
    }
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetStreamSource(1, nullptr, 0, 0);
    c_.SetVertexShader(dev, nullptr);
    return ok;
}
bool Engine::AddKeptParts(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, const std::vector<std::pair<UINT, UINT>>& ranges, const GpuLampLaw::Lamp* laws,
                          const char* lawOk, float thr, int w, int h, std::string& err, bool extra) {
    if (!ready_ || !vb || !acc_[accCur_] || w > scratchW_ || h > scratchH_) return err = "no sum to add the kept parts to", false;
    if (blendOk_ < 0) blendOk_ = FloatBlend(dev) ? 1 : 0;
    if (!blendOk_) return err = "the device cannot add into an A32B32G32R32F target", false;
    UINT most = 0;
    for (const auto& r : ranges) most = std::max(most, r.first + r.second);
    if (!EnsureZeros(dev, most)) return err = "the zero stream could not be created", false;
    if (!Target(dev, acc_[accCur_], w, h)) return err = "the sum could not be targeted", false;
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    // (each kept lamp's draw sets c0..c96: the batch's are set again after them, which Compose's MaskAll reads with
    // Params::maskAllGpu; it read the last kept lamp's law instead)
    const auto restore = [&] { c_.SetPsConst(dev, 0, &accC_[0][0], 97); };
    if (!DrawKeptParts(dev, vb, ranges, laws, lawOk, thr, w, h, extra ? kAccKept0Ps : kAccKeptPs)) return restore(), err = "the kept parts' draw failed", false;
    if (!extra) return restore(), true;
    // the floor mask's "all" and the exit light into the other sum (free after the last Accumulate; Compose with keptX reads it)
    if (!Target(dev, acc_[1 - accCur_], w, h)) return restore(), err = "the second sum could not be targeted", false;
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    const bool ok = DrawKeptParts(dev, vb, ranges, laws, lawOk, thr, w, h, kAccKept0XPs);
    restore();
    return ok ? true : (err = "the kept parts' second draw failed", false);
}
// 1. the sum: base-less, every lamp's parts added at their texels' places in the sum's layout; 2. the texels composed into the
// map; 3. class-2 walls: composed into the layout over the blocks before the blur, blurred the game's way (BlurWalls: the rows
// lit beyond an edge in the blur, an edge with none along the wall only) and their rows into the map; 4. the tile-edge copies
// (their source texel composed again at the copy's place), and the kept texels a copy of an unkept texel overwrote back from
// the game's map. out is w x h: the room's own map, the working map's top-left corner (texels past it fall outside the viewport)
// (KeptReady: the checks and buffers RelightKept and RelightKeptPhys share)
bool Engine::KeptReady(IDirect3DDevice9* dev, const KeptMapGpu& k, int w, int h, std::string& err) {
    if (!ready_ || w <= 0 || h <= 0 || w > k.w || h > k.h || (k.blur && (w != k.w || h != k.h)) || k.accW <= 0 || k.accH <= 0) return err = "nothing to relight", false;
    if (!EnsureScratch(dev, std::max(k.accW, k.layoutW), std::max(k.accH, k.layoutH), err)) return false;
    UINT most = std::max({k.nTexels, k.nWalls, k.nCopies, k.nRestores});
    for (const auto& r : k.ranges) most = std::max(most, r.first + r.second);
    if (!EnsureZeros(dev, most)) return err = "the zero stream could not be created", false;
    return true;
}
bool Engine::RelightKept(IDirect3DDevice9* dev, const KeptMapGpu& k, const GpuLampLaw::Lamp* laws, const char* lawOk, float thr, IDirect3DBaseTexture9* game,
                         IDirect3DTexture9* out, int w, int h, std::string& err, const float* amb) {
    if (!out) return err = "nothing to relight", false;
    if (!KeptReady(dev, k, w, h, err)) return false;
    if (blendOk_ < 0) blendOk_ = FloatBlend(dev) ? 1 : 0;
    if (!blendOk_) return err = "the device cannot add into an A32B32G32R32F target", false;
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    // 1. the sum
    if (!Target(dev, acc_[0], k.accW, k.accH)) return err = "the sum could not be targeted", false;
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    if (k.parts && !DrawKeptParts(dev, k.parts, k.ranges, laws, lawOk, thr, k.accW, k.accH)) return err = "the sum's draw failed", false;
    accCur_ = 0;
    return ComposeKept(dev, k, game, out, w, h, err, amb);
}
bool Engine::RelightKeptPhys(IDirect3DDevice9* dev, const KeptMapGpu& k, const RtLampModel::Lamp* lamps, const int* tiles, const float (*world)[3], int n,
                             const std::vector<PhysRoom>& rooms, const Params& p, IDirect3DBaseTexture9* game, IDirect3DTexture9* out, int w, int h, std::string& err,
                             bool first, bool compose, const float* amb) {
    if (!out) return err = "nothing to relight", false;
    if (!PhysReady()) return err = "the physical shaders are missing (not in the shader cache, no compiler)", false;
    if (!KeptReady(dev, k, w, h, err)) return false;
    if (!tiles_ || !blk_) return err = "the kept shadow atlas or the blocker table is missing", false;
    if (rooms.empty()) return err = "no room table", false;
    // 1. the sum: every lamp at the phys points
    Map m;
    m.w = k.accW, m.h = k.accH;
    if (k.phys.t[0]) m.pts = &k.phys, m.blocks = k.phys.rects;
    if (!PhysSum(dev, m, lamps, tiles, world, n, rooms, p, first, err, false)) return false;
    return !compose || ComposeKept(dev, k, game, out, w, h, err, amb, &p);
}
// (sharper floors) RelightKeptPhys over k's sub-texels, composed into a 2w x 2h map (rt_lamp_gpu.h)
bool Engine::RelightKeptPhysHi(IDirect3DDevice9* dev, const KeptMapGpu& k, const RtLampModel::Lamp* lamps, const int* tiles, const float (*world)[3], int n,
                               const std::vector<PhysRoom>& rooms, const Params& p, IDirect3DTexture9* out, int w2, int h2, std::string& err, bool first, bool compose,
                               const float* amb) {
    if (!out || !k.physHi.t[0] || !k.texelsHi) return err = "no sub-texels", false;
    if (!PhysReady()) return err = "the physical shaders are missing (not in the shader cache, no compiler)", false;
    if (!ready_ || w2 <= 0 || h2 <= 0 || k.accW <= 0 || k.accH <= 0) return err = "nothing to relight", false;
    if (!tiles_ || !blk_) return err = "the kept shadow atlas or the blocker table is missing", false;
    if (rooms.empty()) return err = "no room table", false;
    if (!EnsureScratch(dev, 2 * k.accW, 2 * k.accH, err)) return false;
    if (!EnsureZeros(dev, k.nTexelsHi)) return err = "the zero stream could not be created", false;
    Map m;
    m.w = 2 * k.accW, m.h = 2 * k.accH, m.pts = &k.physHi, m.blocks = k.physHi.rects;
    if (!PhysSum(dev, m, lamps, tiles, world, n, rooms, p, first, err, false)) return false;
    if (!compose) return true;
    KeptMapGpu v; // (a view of k's sub-texels for ComposeKept's step 2; not released)
    v.texels = k.texelsHi, v.nTexels = k.nTexelsHi;
    return ComposeKept(dev, v, nullptr, out, w2, h2, err, amb, &p);
}
bool Engine::Upsample(IDirect3DDevice9* dev, IDirect3DTexture9* src, IDirect3DTexture9* dst, int w2, int h2, std::string& err) {
    if (!ready_ || !src || !dst || w2 <= 0 || h2 <= 0) return err = "nothing to upsample", false;
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    c_.SetVertexShader(dev, nullptr);
    if (!Target(dev, dst, w2, h2)) return err = "the sharper map could not be targeted", false;
    c_.SetPixelShader(dev, ps_[kCopyPs]);
    c_.SetTexture(dev, 0, src);
    Quad(dev, w2, h2);
    c_.SetTexture(dev, 0, nullptr);
    PointSampler(dev, 0);
    return true;
}
bool Engine::CopyPlaces(IDirect3DDevice9* dev, const KeptMapGpu& k, IDirect3DTexture9* over, IDirect3DTexture9* dst, int w2, int h2, std::string& err) {
    if (!k.placesHi || !k.nPlacesHi) return true;
    if (!ready_ || !over || !dst || w2 <= 0 || h2 <= 0) return err = "nothing to copy", false;
    if (!EnsureZeros(dev, k.nPlacesHi)) return err = "the zero stream could not be created", false;
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    if (!Target(dev, dst, w2, h2)) return err = "the sharper map could not be targeted", false;
    const float inv[4] = {1.0f / static_cast<float>(w2), 1.0f / static_cast<float>(h2), 0, 0};
    c_.SetPsConst(dev, 0, inv, 1);
    c_.SetPixelShader(dev, ps_[kCopyAtPs]);
    c_.SetTexture(dev, 0, over);
    dev->SetVertexDeclaration(texelDecl_);
    dev->SetStreamSource(0, k.placesHi, 0, sizeof(TexelVertex));
    dev->SetStreamSource(1, zeros_, 0, sizeof(TexelDyn));
    TexelTarget(dev, w2, h2);
    const HRESULT hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, 0, k.nPlacesHi);
    dev->SetStreamSource(1, nullptr, 0, 0);
    c_.SetVertexShader(dev, nullptr);
    c_.SetTexture(dev, 0, nullptr);
    return SUCCEEDED(hr) ? true : (err = "the sharper places' draw failed", false);
}
// The lamps at m's phys points, kPhysBatch a draw (the room table's lamp columns are the batch's lamps; x: AccPhysXPS too)
bool Engine::PhysSum(IDirect3DDevice9* dev, const Map& m, const RtLampModel::Lamp* lamps, const int* tiles, const float (*world)[3], int n,
                     const std::vector<PhysRoom>& rooms, const Params& p, bool first, std::string& err, bool x) {
    std::vector<float> table(rooms.size() * kTableCols * 4);
    // (a kept map with bounce and no lamp, a lampless room beside a lit one: one batch of none, or its sum would hold no bounce)
    for (int b = 0; (m.vb || m.pts) && (b < n || (b == 0 && first && p.bounceN)); b += kPhysBatch) {
        const int nb = std::min(kPhysBatch, n - b);
        std::fill(table.begin(), table.end(), 0.0f);
        for (size_t r = 0; r < rooms.size(); r++) {
            float* row = &table[r * kTableCols * 4];
            for (int i = 0; i < nb && static_cast<size_t>(b + i) < rooms[r].lamp.size(); i++) {
                for (int c = 0; c < 3; c++) row[i * 4 + c] = rooms[r].lamp[b + i][c];
                row[i * 4 + 3] = static_cast<size_t>(b + i) < rooms[r].fill.size() ? rooms[r].fill[b + i] : 0.0f;
            }
            row[16 * 4] = rooms[r].header;
        }
        if (!SetTable(dev, table.data(), static_cast<int>(rooms.size()), err) || !AccumulateRlg(dev, m, lamps + b, tiles + b, nb, p, first, err, true, world + b, x)) return false;
        first = false;
    }
    if (first) { // (no lamp: the sum is 0)
        if (!Target(dev, acc_[0], m.w, m.h)) return err = "the sum could not be targeted", false;
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        accCur_ = 0;
    }
    return true;
}
bool Engine::AccumulatePhys(IDirect3DDevice9* dev, const Map& m, const RtLampModel::Lamp* lamps, const int* tiles, const float (*world)[3], int n, const PhysRoom& room,
                            const Params& p, bool first, std::string& err) {
    if (!PhysReady()) return err = "the physical shaders are missing (not in the shader cache, no compiler)", false;
    if (!ready_ || !m.vb || !m.count || m.w <= 0 || m.h <= 0) return err = "nothing to relight", false;
    if (!tiles_ || !blk_) return err = "the kept shadow atlas or the blocker table is missing", false;
    if (blendOk_ < 0) blendOk_ = FloatBlend(dev) ? 1 : 0;
    if (!blendOk_) return err = "the device cannot add into an A32B32G32R32F target", false;
    if (!EnsureScratch(dev, m.w, m.h, err)) return false;
    if (!x_ || xW_ != scratchW_ || xH_ != scratchH_) {
        Rel(x_);
        xW_ = xH_ = 0;
        if (FAILED(dev->CreateTexture(scratchW_, scratchH_, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &x_, nullptr)) || !x_) {
            x_ = nullptr;
            return err = std::format("the {}x{} A32B32G32R32F second sum could not be created", scratchW_, scratchH_), false;
        }
        xW_ = scratchW_, xH_ = scratchH_;
    }
    if (first) {
        c_.SetDepthStencil(dev, nullptr);
        PassStates(dev);
        if (!Target(dev, x_, m.w, m.h)) return err = "the second sum could not be targeted", false;
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    }
    return PhysSum(dev, m, lamps, tiles, world, n, std::vector<PhysRoom>{room}, p, first, err, true);
}
// Steps 2 to 4 of RelightKept over the current sum
bool Engine::ComposeKept(IDirect3DDevice9* dev, const KeptMapGpu& k, IDirect3DBaseTexture9* game, IDirect3DTexture9* out, int w, int h, std::string& err, const float* amb, const Params* phys) {
    c_.SetDepthStencil(dev, nullptr);
    PassStates(dev);
    PointSampler(dev, 0);
    PointSampler(dev, 1);
    IDirect3DTexture9* const sum = acc_[accCur_];
    const auto points = [&](IDirect3DVertexBuffer9* vb, UINT first, UINT n, int tw, int th) {
        dev->SetVertexDeclaration(texelDecl_);
        dev->SetStreamSource(0, vb, 0, sizeof(TexelVertex));
        dev->SetStreamSource(1, zeros_, 0, sizeof(TexelDyn));
        TexelTarget(dev, tw, th);
        const HRESULT hr = c_.DrawPrimitive(dev, D3DPT_POINTLIST, first, n);
        dev->SetStreamSource(1, nullptr, 0, 0);
        c_.SetVertexShader(dev, nullptr);
        return SUCCEEDED(hr);
    };
    const auto fail = [&](const char* why) {
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        c_.SetTexture(dev, 0, nullptr);
        c_.SetTexture(dev, 1, nullptr);
        err = why;
        return false;
    };
    // 2. the texels into the map
    const float d99[4] = {0, 0, 1.0f / static_cast<float>(scratchW_), 1.0f / static_cast<float>(scratchH_)};
    c_.SetPsConst(dev, 99, d99, 1);
    const float g108[4] = {amb ? amb[0] : 1.0f, amb ? amb[1] : 1.0f, amb ? amb[2] : 1.0f, phys && phys->toneSoft ? 1.0f : 0.0f};
    c_.SetPsConst(dev, 108, g108, 1);
    const float none[4] = {};
    c_.SetPsConst(dev, 125, phys && phys->bounceN ? phys->bounceHue : none, 1);
    const float flags[4] = {0, FloatTarget(out), 0, 0};
    c_.SetPsConst(dev, 101, flags, 1);
    if (k.texels) {
        if (!Target(dev, out, w, h)) return fail("the relit map could not be targeted");
        c_.SetTexture(dev, 1, sum);
        c_.SetPixelShader(dev, ps_[kComposeKeptPs]);
        if (!points(k.texels, 0, k.nTexels, w, h)) return fail("the texels' draw failed");
        stats_.composeDraws++;
    }
    // 3. the class-2 walls
    if (k.walls && k.layout && !k.outs.empty()) {
        if (!Target(dev, scratch_[0], k.layoutW, k.layoutH)) return fail("the wall layout could not be targeted");
        c_.SetTexture(dev, 1, nullptr);
        c_.SetPixelShader(dev, ps_[kCopyPs]);
        c_.SetTexture(dev, 0, k.layout);
        Quad(dev, k.layoutW, k.layoutH);
        c_.SetTexture(dev, 0, nullptr);
        c_.SetTexture(dev, 1, sum);
        c_.SetPsConst(dev, 99, d99, 1);
        c_.SetPixelShader(dev, ps_[kComposeKeptPs]);
        if (!points(k.walls, 0, k.nWalls, k.layoutW, k.layoutH)) return fail("the wall texels' draw failed");
        c_.SetTexture(dev, 1, nullptr);
        Map ext;
        ext.blocks = k.extRects;
        const float inv[4] = {1.0f / static_cast<float>(scratchW_), 1.0f / static_cast<float>(scratchH_), 0, 0};
        c_.SetPsConst(dev, 0, inv, 1);
        // the rows lit beyond the blocks' edges follow their edge texels (GhostKeptPS): the solve's layout in scratch 1, the
        // composed one copied to scratch 2, the rows drawn into scratch 0 (an atrium story relit with other lamps)
        std::vector<QuadV> gv;
        for (const KeptBlockOut& b : k.outs)
            for (const int side : {0, 1}) {
                if (!(side ? b.below : b.above)) continue;
                const float edge = static_cast<float>(side ? b.ly1 : b.ly0), y0 = side ? edge + 0.5f : edge - 2.5f, y1 = y0 + 2.0f;
                const float x0 = static_cast<float>(b.lx) - 0.5f, x1 = static_cast<float>(b.lx + b.x1 - b.x0) + 0.5f;
                const auto P = [&](float x, float y) { gv.push_back(QuadV{x, y, 0, 1, x + 0.5f, y + 0.5f, {edge, 0, 0, 0}}); };
                P(x0, y0), P(x1, y0), P(x0, y1), P(x1, y0), P(x1, y1), P(x0, y1);
            }
        if (!gv.empty()) {
            const float u1 = static_cast<float>(k.layoutW) / static_cast<float>(scratchW_), v1 = static_cast<float>(k.layoutH) / static_cast<float>(scratchH_);
            c_.SetPixelShader(dev, ps_[kCopyPs]);
            if (!Target(dev, scratch_[1], k.layoutW, k.layoutH)) return fail("the wall layout could not be targeted");
            c_.SetTexture(dev, 0, k.layout);
            Quad(dev, k.layoutW, k.layoutH);
            if (!Target(dev, scratch_[2], k.layoutW, k.layoutH)) return fail("the wall layout could not be targeted");
            c_.SetTexture(dev, 0, scratch_[0]);
            Quad(dev, k.layoutW, k.layoutH, u1, v1);
            if (!Target(dev, scratch_[0], k.layoutW, k.layoutH)) return fail("the wall layout could not be targeted");
            c_.SetPixelShader(dev, ps_[kGhostKeptPs]);
            c_.SetTexture(dev, 0, scratch_[2]);
            c_.SetTexture(dev, 1, scratch_[1]);
            dev->SetFVF(kQuadFvf);
            for (size_t at = 0; at < gv.size(); at += 3 * 60000)
                dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(std::min<size_t>((gv.size() - at) / 3, 60000)), gv.data() + at, sizeof(QuadV));
            c_.SetTexture(dev, 0, nullptr);
            c_.SetTexture(dev, 1, nullptr);
        }
        const auto pass = [&](IDirect3DTexture9* src, IDirect3DTexture9* dst, ShaderId ps) {
            if (!Target(dev, dst, k.layoutW, k.layoutH)) return false;
            c_.SetPixelShader(dev, ps_[ps]);
            c_.SetTexture(dev, 0, src);
            Blocks(dev, ext);
            c_.SetTexture(dev, 0, nullptr);
            return true;
        };
        IDirect3DTexture9* rows = scratch_[0];
        for (UINT p = 0; p < k.passes; p++) {
            IDirect3DTexture9* dst = scratch_[1 + (p & 1)];
            if (!pass(rows, dst, kBlurRowPs)) return fail("a blur pass could not be targeted");
            rows = dst;
        }
        IDirect3DTexture9* full = scratch_[0];
        for (UINT p = 0; p < k.passes; p++) {
            if (!pass(full, scratch_[3], kBlurRowPs) || !pass(scratch_[3], scratch_[4], kBlurColPs)) return fail("a blur pass could not be targeted");
            full = scratch_[4];
        }
        if (!Target(dev, out, w, h)) return fail("the relit map could not be targeted");
        std::vector<QuadV> v;
        v.reserve(k.outs.size() * 6);
        for (const KeptBlockOut& b : k.outs) {
            const float dx = static_cast<float>(b.lx - b.x0), dy = static_cast<float>(b.ly0 - b.y0);
            const float r[4] = {static_cast<float>(b.ly0), static_cast<float>(b.ly1), b.above ? 1.0f : 0.0f, b.below ? 1.0f : 0.0f};
            const float x0 = static_cast<float>(b.x0) - 0.5f, y0 = static_cast<float>(b.y0) - 0.5f, x1 = static_cast<float>(b.x1) + 0.5f, y1 = static_cast<float>(b.y1) + 0.5f;
            const auto P = [&](float x, float y) { v.push_back(QuadV{x, y, 0, 1, x + 0.5f + dx, y + 0.5f + dy, {r[0], r[1], r[2], r[3]}}); };
            P(x0, y0), P(x1, y0), P(x0, y1), P(x1, y0), P(x1, y1), P(x0, y1);
        }
        c_.SetPixelShader(dev, ps_[kBlockKeptPs]);
        c_.SetTexture(dev, 0, full);
        c_.SetTexture(dev, 1, rows);
        dev->SetFVF(kQuadFvf);
        for (size_t at = 0; at < v.size(); at += 3 * 60000)
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(std::min<size_t>((v.size() - at) / 3, 60000)), v.data() + at, sizeof(QuadV));
        c_.SetTexture(dev, 0, nullptr);
        c_.SetTexture(dev, 1, nullptr);
        stats_.blurDraws++;
    }
    c_.SetTexture(dev, 1, nullptr);
    // 4. the tile-edge copies: each copy's source texel composed again at the copy's place (a source past the own map's corner
    // too: the game copies within the working map before its commit), then the texels the game's copies left as the game's
    if (k.copies) {
        if (!Target(dev, out, w, h)) return fail("the relit map could not be targeted");
        c_.SetTexture(dev, 1, sum);
        c_.SetPsConst(dev, 99, d99, 1);
        c_.SetPixelShader(dev, ps_[kComposeKeptPs]);
        if (!points(k.copies, 0, k.nCopies, w, h)) return fail("the tile-edge copies' draw failed");
        c_.SetTexture(dev, 1, nullptr);
    }
    if (k.restores && game) {
        if (!Target(dev, out, w, h)) return fail("the relit map could not be targeted");
        const float inv[4] = {1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h), 0, 0};
        c_.SetPsConst(dev, 0, inv, 1);
        c_.SetPixelShader(dev, ps_[kCopyAtPs]);
        c_.SetTexture(dev, 0, game);
        if (!points(k.restores, 0, k.nRestores, w, h)) return fail("the restores' draw failed");
        c_.SetTexture(dev, 0, nullptr);
    }
    return true;
}

bool Engine::ReadT3(IDirect3DDevice9* dev, int w, int h, std::vector<float>& out) { return ReadSumOf(dev, t3_, w, h, out); }
bool Engine::ReadSum(IDirect3DDevice9* dev, int w, int h, std::vector<float>& out) { return ReadSumOf(dev, acc_[accCur_], w, h, out); }
bool Engine::ReadSumOf(IDirect3DDevice9* dev, IDirect3DTexture9* t, int w, int h, std::vector<float>& out) {
    if (!t) return false;
    IDirect3DSurface9* src = Surf(t);
    IDirect3DSurface9* sys = nullptr;
    bool ok = src && SUCCEEDED(dev->CreateOffscreenPlainSurface(scratchW_, scratchH_, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr)) && sys &&
              SUCCEEDED(dev->GetRenderTargetData(src, sys));
    if (ok) {
        D3DLOCKED_RECT lr{};
        ok = SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY));
        if (ok) {
            out.resize(static_cast<size_t>(w) * h * 4);
            for (int y = 0; y < h; y++) std::memcpy(out.data() + static_cast<size_t>(y) * w * 4, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(lr.Pitch) * y, static_cast<size_t>(w) * 16);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (src) src->Release();
    return ok;
}

} // namespace RtLampGpu
