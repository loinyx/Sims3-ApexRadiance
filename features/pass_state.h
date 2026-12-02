#pragma once
// The device state an Apex GPU pass (RtLampGpu, GroundShadeGpu) changes, saved and restored by hand: used under the RTX Remix
// bridge instead of a D3DSBT_ALL state block. The bridge client records state blocks itself and may hold their stream buffers
// and textures without a reference, so Apply could bind a buffer the game had already freed (a crash in the game's next
// SetStreamSource). Get* adds a reference to everything kept here; Restore puts it back and releases it.
// Render targets and the depth-stencil stay with the engines' own Begin / End; Restore runs after them (setting target 0
// resets the viewport and the scissor rect).
#include <d3d9.h>
#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"

namespace PassState {

// every render state either pass sets (rt_lamp_gpu.cpp, ground_shade_gpu.cpp)
constexpr D3DRENDERSTATETYPE kRs[] = {
    D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHABLENDENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLEND,
    D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_CULLMODE,
    D3DRS_FILLMODE, D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE1, D3DRS_SRGBWRITEENABLE, D3DRS_FOGENABLE, D3DRS_CLIPPLANEENABLE,
    D3DRS_DITHERENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS, D3DRS_POINTSPRITEENABLE, D3DRS_POINTSCALEENABLE,
    D3DRS_POINTSIZE, D3DRS_POINTSIZE_MIN};
constexpr D3DSAMPLERSTATETYPE kSs[] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU,
                                       D3DSAMP_ADDRESSV, D3DSAMP_SRGBTEXTURE, D3DSAMP_MAXMIPLEVEL, D3DSAMP_MIPMAPLODBIAS};
constexpr int kRsN = static_cast<int>(sizeof(kRs) / sizeof(kRs[0]));
constexpr int kSsN = static_cast<int>(sizeof(kSs) / sizeof(kSs[0]));
constexpr DWORD kStages = 16, kVertexStages = 4;
constexpr UINT kVsConsts = 5, kPsConsts = 128; // the passes' highest: VS c4, PS c127

struct Saved {
    bool on = false;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    DWORD fvf = 0;
    IDirect3DVertexBuffer9* vb[2] = {};
    UINT vbOffset[2] = {}, vbStride[2] = {}, freq[2] = {1, 1};
    IDirect3DBaseTexture9* tex[kStages + kVertexStages] = {};
    DWORD ss[kStages][kSsN] = {};
    DWORD rs[kRsN] = {};
    float vsc[kVsConsts * 4] = {};
    float psc[kPsConsts * 4] = {};
    D3DVIEWPORT9 vp{};
    RECT scissor{};

    static DWORD Stage(DWORD i) { return i < kStages ? i : D3DVERTEXTEXTURESAMPLER0 + (i - kStages); }

    void Capture(IDirect3DDevice9* dev) {
        Drop(); // (a Begin without its End: nothing kept twice)
        D3D9Hooks::SettleDeferredShaders(dev); // (the shaders read back are the device's)
        dev->GetVertexShader(&vs);
        dev->GetPixelShader(&ps);
        dev->GetVertexDeclaration(&decl);
        dev->GetFVF(&fvf);
        ExtraHooks::UseVertexInputSetLast(decl, fvf);
        for (UINT i = 0; i < 2; i++) {
            if (FAILED(dev->GetStreamSource(i, &vb[i], &vbOffset[i], &vbStride[i]))) vb[i] = nullptr, vbOffset[i] = vbStride[i] = 0;
            if (FAILED(dev->GetStreamSourceFreq(i, &freq[i]))) freq[i] = 1;
        }
        for (DWORD i = 0; i < kStages + kVertexStages; i++)
            if (FAILED(dev->GetTexture(Stage(i), &tex[i]))) tex[i] = nullptr;
        for (DWORD s = 0; s < kStages; s++)
            for (int i = 0; i < kSsN; i++) dev->GetSamplerState(s, kSs[i], &ss[s][i]);
        for (int i = 0; i < kRsN; i++) dev->GetRenderState(kRs[i], &rs[i]);
        dev->GetVertexShaderConstantF(0, vsc, kVsConsts);
        dev->GetPixelShaderConstantF(0, psc, kPsConsts);
        dev->GetViewport(&vp);
        dev->GetScissorRect(&scissor);
        on = true;
    }

    // c: the engine's RtLampGpu::DeviceCalls (the calls Apex's hooks must not see, as the state block's Apply)
    template <class Calls> void Restore(IDirect3DDevice9* dev, const Calls& c) {
        if (!on) return;
        c.SetViewport(dev, &vp);
        dev->SetScissorRect(&scissor);
        for (int i = 0; i < kRsN; i++) dev->SetRenderState(kRs[i], rs[i]);
        for (DWORD s = 0; s < kStages; s++)
            for (int i = 0; i < kSsN; i++) dev->SetSamplerState(s, kSs[i], ss[s][i]);
        for (DWORD i = 0; i < kStages + kVertexStages; i++) c.SetTexture(dev, Stage(i), tex[i]);
        c.SetVsConst(dev, 0, vsc, kVsConsts);
        c.SetPsConst(dev, 0, psc, kPsConsts);
        c.SetVertexShader(dev, vs);
        c.SetPixelShader(dev, ps);
        if (decl) dev->SetVertexDeclaration(decl);
        else dev->SetFVF(fvf);
        for (UINT i = 0; i < 2; i++) {
            dev->SetStreamSource(i, vb[i], vbOffset[i], vbStride[i]); // DrawPrimitiveUP cleared stream 0
            dev->SetStreamSourceFreq(i, freq[i]);
        }
        Drop();
    }

    void Drop() {
        auto rel = [](auto*& p) {
            if (p) p->Release(), p = nullptr;
        };
        rel(vs), rel(ps), rel(decl), rel(vb[0]), rel(vb[1]);
        for (auto*& t : tex) rel(t);
        on = false;
    }
};

} // namespace PassState
