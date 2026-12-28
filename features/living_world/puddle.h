// The game's puddles, drawn as water: in the same places, at the same moment, with other colours.
#pragma once
#include "puddle_sh.h"
static bool g_puddleShader = false;
struct Puddles {
    IDirect3DPixelShader9* ps[6] = {};
    bool bad = false;
    std::unordered_map<void*, char> known;
    IDirect3DPixelShader9* was = 0;
    float c[4];
    bool said = false;
};
static Puddles g_pd;
static int PuddleKind(IDirect3DPixelShader9* p) {
    auto i = g_pd.known.find(p);
    if (i != g_pd.known.end()) return i->second;
    char& r = g_pd.known[p];
    r = 0;
    UINT n = 0;
    if (FAILED(p->GetFunction(0, &n)) || n < 400 || n > 1100) return 0;
    std::vector<BYTE> b(n);
    if (FAILED(p->GetFunction(b.data(), &n))) return 0;
    const uint32_t h = HashB(b.data(), n);
    const uint32_t all[6] = {0x9d4e28c3u, 0x19df0316u, 0x5b22e034u, 0x46370f01u, 0x7c6fa0bau, 0xb6de0b9fu};
    for (int k = 0; k < 6; k++)
        if (h == all[k]) r = (char)(k + 1);
    if (!r) Log("a puddle's colours are not known: %08x, %u bytes", h, n);
    return r;
}
static bool PuddleBegin(IDirect3DDevice9* d) {
    auto& g = g_pd;
    if (!(g_puddleOn > 0) || g.bad) return false;
    IDirect3DPixelShader9* p = 0;
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetPixelShader(&p);
    if (!p) return false;
    const int k = PuddleKind(p);
    if (!k) {
        p->Release();
        return false;
    }
    if (!g.ps[0]) {
        const DWORD* all[6] = {S_PudDark, S_PudDarkCut, S_PudSky, S_PudSkyCut, S_PudRoom, S_PudRoomCut};
        for (int i = 0; i < 6; i++)
            if (FAILED(d->CreatePixelShader(all[i], &g.ps[i]))) {
                g.bad = true;
                Log("the new puddles cannot be shown here");
                p->Release();
                return false;
            }
    }
    if (!g.said) {
        g.said = true;
        DWORD a = 0, s = 0, e = 0;
        d->GetRenderState(D3DRS_ALPHABLENDENABLE, &a);
        d->GetRenderState(D3DRS_SRCBLEND, &s);
        d->GetRenderState(D3DRS_DESTBLEND, &e);
        Log("puddles are drawn as water (part %d, blend %u %u %u)", k, (unsigned)a, (unsigned)s, (unsigned)e);
    }
    g.was = p;
    d->GetPixelShaderConstantF(28, g.c, 1);
    const float q[4] = {(float)fmod(Clock(), 900.), std::min(1.f, g_rain * 1.2f), 0, 0};
    d->SetPixelShaderConstantF(28, q, 1);
    d->SetPixelShader(g.ps[k - 1]);
    return true;
}
static void PuddleEnd(IDirect3DDevice9* d) {
    auto& g = g_pd;
    d->SetPixelShader(g.was);
    d->SetPixelShaderConstantF(28, g.c, 1);
    g.was->Release();
    g.was = 0;
}

// The game's own rain puddles are part of its programs for lawns, roads and floors: flat round patches, white when seen from above. All of these programs end
// with "how much water = saturate(x * 15)". In a copy of the program, whichever it is, that becomes x * 0, and nothing else is touched: the water is made in
// water.h.
static bool PuddleMend(const DWORD* f, size_t n, std::vector<DWORD>& out) {
    if (n < 8 || (f[0] & 0xffff) != 0x0300) return false;
    std::unordered_map<int, const float*> def;
    std::vector<char> cu(224, 0);
    auto type = [](DWORD t) { return (int)((t >> 28 & 7) | (t >> 8 & 0x18)); };
    auto num = [](DWORD t) { return (int)(t & 0x7ff); };
    size_t at = 0;
    bool noise = false;
    for (size_t i = 1; i < n;) {
        const DWORD t = f[i], o = t & 0xffff;
        if (o == 0xffff) break;
        if (o == 0xfffe) {
            i += 1 + (t >> 16 & 0x7fff);
            continue;
        }
        const UINT a = t >> 24 & 15;
        if (i + a >= n) return false;
        const DWORD* p = f + i + 1;
        if (o == 0x51) {
            if (num(p[0]) < 224) {
                def[num(p[0])] = (const float*)(p + 1);
                cu[num(p[0])] = 1;
            }
            i += 1 + a;
            continue;
        }
        if (o != 0x1f && o != 0x30 && o != 0x2f)
            for (UINT k = 0; k < a; k++) {
                if (!(p[k] & 0x80000000u)) continue;
                if (type(p[k]) == 2 && num(p[k]) < 224) cu[num(p[k])] = 1;
                if (k && (p[k] & 0x2000)) return false;
            }
        auto val = [&](DWORD q, float& v) {
            if (type(q) != 2) return false;
            auto d = def.find(num(q));
            if (d == def.end()) return false;
            v = d->second[q >> 16 & 3];
            return true;
        };
        float v = 0;
        if (o == 4)
            for (UINT k = 1; k < 3; k++)
                if (val(p[k], v) && fabsf(v - .05f) < 1e-4f) noise = true;
        if (o == 5 && a == 3 && (p[0] >> 20 & 1))
            for (UINT k = 1; k < 3; k++)
                if (val(p[k], v) && fabsf(v - 15) < .001f) at = i + 1 + k;
        i += 1 + a;
    }
    if (!at || !noise) return false;
    int c = 223;
    while (c >= 32 && cu[c]) c--;
    if (c < 32) return false;
    out.assign(f, f + 1);
    const DWORD def0[6] = {0x05000051u, 0xa00f0000u | (DWORD)c, 0, 0, 0, 0};
    out.insert(out.end(), def0, def0 + 6);
    out.insert(out.end(), f + 1, f + n);
    out[at + 6] = 0xa0000000u | (DWORD)c;
    return true;
}
static std::unordered_map<IDirect3DPixelShader9*, IDirect3DPixelShader9*> g_mended;
static IDirect3DPixelShader9* PuddleFor(IDirect3DDevice9* d, IDirect3DPixelShader9* p) {
    static IDirect3DPixelShader9 *was = 0, *is = 0;
    if (p == was) return is;
    auto i = g_mended.find(p);
    if (i == g_mended.end()) {
        IDirect3DPixelShader9* m = 0;
        UINT n = 0;
        if (SUCCEEDED(p->GetFunction(0, &n)) && n > 400 && n < 40000) {
            std::vector<DWORD> f(n / 4), o;
            if (SUCCEEDED(p->GetFunction(f.data(), &n)) && PuddleMend(f.data(), f.size(), o)) {
                const HRESULT h = d->CreatePixelShader(o.data(), &m);
                if (FAILED(h)) m = 0;
                static int said = 0;
                if (said++ < 6) Log("rain puddles in the ground's program %08x: %s", HashB(f.data(), n), m ? "taken out" : "could not be taken out");
            }
        }
        p->AddRef();
        i = g_mended.emplace(p, m).first;
    }
    was = p;
    is = i->second;
    return is;
}
