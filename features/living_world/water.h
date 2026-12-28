// Rain water lying on the roads and pavements: gathers while it rains, dries up slowly afterwards
#pragma once
#include "water_sh.h"
struct Water {
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    bool bad = false, said = false;
};
static Water g_wa;
static void WaterDraw(IDirect3DDevice9* d, State& k, const float* v, const D3DSURFACE_DESC& s) {
    auto& g = g_g;
    auto& w = g_wa;
    if (w.bad || !(g_puddleOn > 0) || g_wet < .03f || g.roads.empty() || !RoofMake(d, s)) return;
    if (!w.ps && (FAILED(d->CreateVertexShader(S_WaterVS, &w.vs)) || FAILED(d->CreatePixelShader(S_WaterPS, &w.ps)))) {
        w.bad = true;
        Log("water on the roads cannot be shown here");
        return;
    }
    if (FAILED(d->StretchRect(k.rt[0], 0, g_rf.picS, 0, D3DTEXF_NONE))) return;
    if (!w.said) {
        w.said = true;
        Log("rain water lies on %u roads and pavements", (unsigned)g.roads.size());
    }
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_SRCBLEND, D3DBLEND_ONE);
    k.R(D3DRS_DESTBLEND, D3DBLEND_SRCALPHA);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_SRGBWRITEENABLE, 0);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_DEPTHBIAS, 0);
    k.R(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    // roads lie over one another where they meet: every spot is wetted once only
    const bool sten = HasStencil(k.ds);
    if (sten) {
        k.R(D3DRS_TWOSIDEDSTENCILMODE, 0);
        k.R(D3DRS_STENCILENABLE, 1);
        k.R(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
        k.R(D3DRS_STENCILREF, 0x80);
        k.R(D3DRS_STENCILMASK, 0x80);
        k.R(D3DRS_STENCILWRITEMASK, 0x80);
        k.R(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        k.R(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
        k.R(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    }
    k.Plain(0, 2);
    d->SetTexture(0, g_rf.pic);
    d->SetVertexDeclaration(g.landD);
    o_svs2(d, w.vs);
    d->SetPixelShader(w.ps);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    const float m[4] = {g.C[0], g.C[1], g.C[2], .00003f};
    d->SetVertexShaderConstantF(0, v, 4);
    d->SetVertexShaderConstantF(7, m, 1);
    const float look[4] = {g.eyeW[0], g.eyeW[1], g.eyeW[2], 0};
    d->SetVertexShaderConstantF(8, look, 1);
    const float q[8] = {g.eyeW[0], g.eyeW[1], g.eyeW[2], g_wet, (float)fmod(Clock(), 900.), std::min(1.f, g_rain * 1.1f), 1.f / s.Width, 1.f / s.Height};
    d->SetPixelShaderConstantF(0, q, 2);
    auto all = [&] {
        for (auto& o : g.roads) {
            d->SetVertexShaderConstantF(4, o.W, 3);
            d->SetStreamSource(0, o.b, o.of, o.st);
            d->SetIndices(o.x);
            o_dip2(d, D3DPT_TRIANGLELIST, o.base, o.mi, o.nv, o.start, o.n);
        }
    };
    all();
    if (sten) {
        k.R(D3DRS_COLORWRITEENABLE, 0);
        k.R(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
        k.R(D3DRS_ZFUNC, D3DCMP_ALWAYS);
        d->SetPixelShader(g.levelPS);
        all();
        k.R(D3DRS_STENCILENABLE, 0);
        k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    }
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    d->SetTexture(0, 0);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, k.rt[i]);
}
