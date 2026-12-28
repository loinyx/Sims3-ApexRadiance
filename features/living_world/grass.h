// Real grass: blades that stand on the ground wherever the game has painted a lawn.  Each frame the ground of the lots is drawn
// once more into a small map seen from above (its height, and how much of it is grass), and the blades are placed from that map.
// Their colour is the ground's own, copied from the picture just before they are drawn, so light, shadow, season and paint match.
#pragma once
#include "roof_sh.h"
static bool g_puddles = false;
static float g_wet = 0, g_puddleOn = 1; // it has rained: there may be puddles
#include "grass_sh.h"
#include "layers.h"
#include "unevenness.h"
#include "groundvs.h"
#include "roadvs.h"
static int g_grass = 1, g_gshade = 1;
static float g_gh = 1, g_gd = 1;
static bool g_grassOn = true;
static std::unordered_map<void*, GroundV> g_groundVS; // what each vertex shader draws of the ground
static GroundV g_gv;                                  // the one in use
static const UINT MAPN = 2048;
static const float HALF = 128; // the map: 256 m wide, one point every 12.5 cm
static const int BLADES = 7200;
static const float PATCH = 2;
static const int BINS = 13;
static const UINT MAXPATCH = 12000;
static const int COARSE = 5; // from this step on a patch lies so far off that a simpler piece of ground does
struct Heights {
    DWORD at;
    float lo[32][32], hi[32][32];
}; // the neighbourhood's ground in squares of 8 m: lowest and highest point
static std::unordered_map<void*, Heights> g_heights;
static void ForgetFall(void*);
static void ForgetImp(void*);
static void ImpClear();
static void ForgetHeights(void* o) {
    g_heights.erase(o);
    ForgetImp(o);
    ForgetFall(o);
}
struct Land {
    float W[12];
    Heights h;
};
struct Road {
    IDirect3DVertexBuffer9* b;
    IDirect3DIndexBuffer9* x;
    UINT of, st, mi, nv, start, n;
    INT base;
    float W[12];
};
struct Lot {
    float W[12];
    float lo, hi;
};
struct Grass {
    IDirect3DPixelShader9 *maskPS = 0, *colFarPS = 0;
    bool boxOk = false, cutOk = false;
    float box[4] = {}, boxEye[3] = {}, boxDir[3] = {}, eyeW[3] = {}, dirW[3] = {}, up = 0, reach = 1e9f;
    RECT cutR = {};
    IDirect3DPixelShader9 *roadPS = 0, *markPS = 0;
    IDirect3DVertexShader9* markVS = 0;
    IDirect3DIndexBuffer9* uib2 = 0;
    IDirect3DVertexShader9* layVS = 0;
    IDirect3DPixelShader9* layPS = 0;
    IDirect3DSurface9 *layMS = 0, *layDS = 0, *layS = 0;
    IDirect3DTexture9* lay = 0;
    UINT layW = 0, layH = 0, layN = 0; // the blades are finished here first
    IDirect3DVertexShader9 *levelVS = 0, *fullVS = 0, *cutVS = 0;
    IDirect3DPixelShader9* levelPS = 0;
    UINT groups = 0, want = 0, between = 0;
    bool run = false;
    int noLate = 0;
    bool byLate = false;
    IDirect3DVertexShader9 *mapVS = 0, *bladeVS = 0, *landVS = 0, *roadVS = 0, *underVS = 0, *lotVS = 0, *colVS = 0;
    IDirect3DPixelShader9* colPS = 0;
    IDirect3DTexture9* col = 0;
    IDirect3DSurface9* colS = 0;
    IDirect3DTexture9* dry = 0;
    IDirect3DSurface9* dryS = 0;
    IDirect3DPixelShader9* wetPS = 0;
    IDirect3DPixelShader9* underPS = 0;
    IDirect3DVertexBuffer9 *uvb = 0, *uvb2 = 0;
    IDirect3DIndexBuffer9* uib = 0;
    IDirect3DPixelShader9* landPS = 0;
    IDirect3DVertexDeclaration9* landD = 0;
    std::vector<Land> lands;
    std::vector<Road> roads;
    IDirect3DPixelShader9 *basePS = 0, *paintPS = 0, *bladePS = 0;
    IDirect3DVertexDeclaration9 *mapD = 0, *bladeD = 0;
    IDirect3DVertexBuffer9 *vb = 0, *inst = 0;
    IDirect3DIndexBuffer9* ib = 0;
    IDirect3DTexture9* road = 0;
    IDirect3DSurface9 *roadS = 0, *roadMS = 0;
    bool roadBad = false;
    IDirect3DTexture9 *map = 0, *rough = 0, *pic = 0, *soft[5] = {};
    IDirect3DSurface9 *mapS = 0, *picS = 0, *softS[5] = {};
    UINT w = 0, h = 0;
    D3DFORMAT f = D3DFMT_UNKNOWN, mapF = D3DFMT_UNKNOWN;
    DWORD wait = 0, drawnAt = 0, shown = 0;
    UINT fails = 0, seen = 0, blades = 0, lit = 0, waited = 0, late = 0;
    bool wasIn = false, sawOff = false;
    const char* why = "";
    bool bad = false, on = false, done = false;
    UINT drawn = 0;
    float P[16], C[3], eye[3];
    std::vector<Lot> lots;
} static g_g;
template <class T> static void Rel(T*& p) {
    if (p) {
        p->Release();
        p = 0;
    }
}
// what the graphics card holds only until the window changes; the game cannot change it while these exist
// how long the graphics card takes for each step, and the processor for all of it: said in the log now and then
struct GpuClock {
    IDirect3DQuery9 *q[4][5] = {}, *dj[4] = {}, *fr[4] = {};
    int at = 0;
    bool bad = false, busy[4] = {}, open = false;
    double sum[4] = {}, cpu = 0;
    UINT n = 0, cn = 0;
};
static GpuClock g_gc;
static void GpuLost() {
    for (int i = 0; i < 4; i++) {
        for (auto& q : g_gc.q[i])
            if (q) {
                q->Release();
                q = 0;
            }
        if (g_gc.dj[i]) {
            g_gc.dj[i]->Release();
            g_gc.dj[i] = 0;
        }
        if (g_gc.fr[i]) {
            g_gc.fr[i]->Release();
            g_gc.fr[i] = 0;
        }
        g_gc.busy[i] = false;
    }
    g_gc.open = false;
}
static void GpuMark(IDirect3DDevice9* d, int k) {
    auto& c = g_gc;
    if (c.bad) return;
    const int i = c.at & 3;
    if (!k) {
        c.open = false;
        if (c.busy[i]) {
            BOOL dj = 0;
            UINT64 f = 0, t[5];
            if (c.dj[i]->GetData(&dj, sizeof dj, 0) != S_OK || c.fr[i]->GetData(&f, 8, 0) != S_OK) return;
            for (int j = 0; j < 5; j++)
                if (c.q[i][j]->GetData(t + j, 8, 0) != S_OK) return;
            c.busy[i] = false;
            if (!dj && f) {
                for (int j = 0; j < 4; j++) c.sum[j] += (double)(t[j + 1] - t[j]) * 1000 / f;
                c.n++;
            }
        }
        if (!c.dj[i]) {
            if (FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &c.dj[i])) || FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &c.fr[i]))) {
                c.bad = true;
                GpuLost();
                return;
            }
            for (auto& q : c.q[i])
                if (FAILED(d->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &q))) {
                    c.bad = true;
                    GpuLost();
                    return;
                }
        }
        c.dj[i]->Issue(D3DISSUE_BEGIN);
        c.open = true;
    }
    if (!c.open) return;
    c.q[i][k]->Issue(D3DISSUE_END);
    if (k == 4) {
        c.fr[i]->Issue(D3DISSUE_END);
        c.dj[i]->Issue(D3DISSUE_END);
        c.busy[i] = true;
        c.open = false;
        c.at++;
    }
}
struct CpuClock {
    LARGE_INTEGER a;
    CpuClock() { QueryPerformanceCounter(&a); }
    ~CpuClock() {
        LARGE_INTEGER b, f;
        QueryPerformanceCounter(&b);
        QueryPerformanceFrequency(&f);
        g_gc.cpu += (double)(b.QuadPart - a.QuadPart) * 1000 / f.QuadPart;
    }
};
static float g_gpuMs = -1; // of the grass, for the menu
static void ClockSay(float, UINT) {
    auto& c = g_gc;
    if (++c.cn < 120) return;
    if (c.n) g_gpuMs = (float)((c.sum[0] + c.sum[1] + c.sum[2] + c.sum[3]) / c.n);
    c.cpu = 0;
    c.cn = c.n = 0;
    for (auto& x : c.sum) x = 0;
}
static void GrassLost() {
    auto& g = g_g;
    GpuLost();
    ImpClear();
    g.boxOk = false;
    Rel(g.roadMS);
    Rel(g.roadS);
    Rel(g.road);
    Rel(g.layMS);
    Rel(g.layDS);
    Rel(g.layS);
    Rel(g.lay);
    g.layW = 0;
    Rel(g.dryS);
    Rel(g.dry);
    Rel(g.colS);
    Rel(g.col);
    Rel(g.mapS);
    Rel(g.map);
    Rel(g.picS);
    Rel(g.pic);
    Rel(g.inst);
    g.w = g.h = 0;
    g.on = false;
    g.lots.clear();
    g.lands.clear();
    for (auto& o : g.roads) {
        Rel(o.b);
        Rel(o.x);
    }
    g.roads.clear();
    for (int i = 0; i < 5; i++) {
        Rel(g.softS[i]);
        Rel(g.soft[i]);
    }
}
static uint32_t CodeHash(const DWORD* f) {
    size_t n = 1;
    while (n < 65536 && (f[n] & 0xFFFF) != 0xFFFF) {
        const DWORD o = f[n] & 0xFFFF;
        n += 1 + (o == 0xFFFE ? (f[n] >> 16) & 0x7FFF : (f[n] >> 24) & 15);
    }
    return HashB(f, (n + 1) * 4);
}
static GroundV ReadVS(const DWORD* f, size_t n) {
    GroundV G = ReadGround((const uint32_t*)f, n);
    if (!G.kind && n && f[0] == 0xFFFE0300u) {
        const uint32_t h = HashB(f, n * 4);
        for (auto& r : g_roadVS)
            if (r.h == h) {
                G.kind = 5;
                G.clip = r.w - 4;
            }
    }
    return G;
}
// read once, when first used, from what the graphics card really has (other mods put changed copies in place of the game's)
static const GroundV& GroundOf(IDirect3DVertexShader9* s) {
    static const GroundV none;
    if (!s) return none;
    auto i = g_groundVS.find(s);
    if (i != g_groundVS.end()) return i->second;
    GroundV& G = g_groundVS[s];
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || !n || n > 1 << 18) return G;
    std::vector<DWORD> b(n / 4 + 1);
    if (SUCCEEDED(s->GetFunction(b.data(), &n))) G = ReadVS(b.data(), n / 4);
    static std::vector<uint32_t> seen;
    if (G.kind && G.kind != 9 && seen.size() < 60) {
        const uint32_t h = HashB(b.data(), n);
        bool old = false;
        for (auto x : seen) old |= x == h;
        if (!old) {
            seen.push_back(h);
            Log("ground kind %d: %08x (numbers from %d, %d)", G.kind, h, G.clip, G.k);
        }
    }
    return G;
}
// what each ground shader paints with, read from the shader itself (as the graphics card has it: other mods may have changed it)
static std::unordered_map<void*, Layers> g_layersOf;
static DWORD g_layersAt = 0;
static std::unordered_map<void*, int> g_lightOf;
static bool LayersOf(IDirect3DDevice9* d, Layers& L) {
    IDirect3DPixelShader9* q = 0;
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetPixelShader(&q);
    if (!q) return false;
    Lock l;
    const DWORD now = GetTickCount();
    if (now - g_layersAt > 10000) {
        g_layersAt = now;
        g_layersOf.clear();
    }
    auto i = g_layersOf.find(q);
    if (i != g_layersOf.end()) {
        L = i->second;
        q->Release();
        return true;
    }
    UINT n = 0;
    q->GetFunction(0, &n);
    if (!n || n > 1 << 18) {
        q->Release();
        return false;
    }
    std::vector<DWORD> b(n / 4 + 1);
    q->GetFunction(b.data(), &n);
    q->Release();
    L = ReadLayers((const uint32_t*)b.data(), n / 4);
    static std::vector<uint32_t> seen;
    const uint32_t h = HashB(b.data(), n);
    bool old = seen.size() > 60;
    for (auto x : seen) old |= x == h;
    if (!old) {
        seen.push_back(h);
        const bool ok = L.paint >= 0 || (L.n && L.mask >= 0) || L.tex[0] >= 0 || L.one >= 0;
        Log("ground shader %08x, kind %d: %s layers %d, pictures %d %d %d %d, paint %d%s", h, g_ground, L.sun ? "outdoors" : "indoors", L.n,
            L.paint >= 0 ? L.by[0] : L.tex[0], L.paint >= 0 ? L.by[1] : L.tex[1], L.paint >= 0 ? L.by[2] : L.tex[2], L.paint >= 0 ? L.by[3] : L.tex[3],
            L.paint >= 0 ? L.paint : L.mask,
            L.one >= 0 ? " (one picture)"
            : ok       ? ""
                       : " (NOT UNDERSTOOD)");
    }
    g_layersOf[q] = L;
    return true;
}
static bool Lawn(IDirect3DBaseTexture9* b);
// Is this piece of a lot out of doors?  In some weather the game draws a lawn and the ground below a room with the very same shader.  The light it
// lays over each piece afterwards does tell: out of doors it comes with texture coordinate 4, in a room only with 5.  Learnt in every frame, used in the next
struct PieceKey {
    void* b;
    UINT start, n;
    bool operator==(const PieceKey& o) const { return b == o.b && start == o.start && n == o.n; }
};
struct PieceHash {
    size_t operator()(const PieceKey& k) const { return (size_t)k.b * 31 + k.start * 7 + k.n; }
};
static std::unordered_map<PieceKey, bool, PieceHash> g_outdoors;
static PieceKey PieceOf(IDirect3DDevice9* d, UINT start, UINT n) {
    IDirect3DVertexBuffer9* b = 0;
    UINT of = 0, st = 0;
    d->GetStreamSource(0, &b, &of, &st);
    PieceKey k = {b, start * (st ? st : 1) + of, n};
    if (b) b->Release();
    return k;
}
static int LightSide(IDirect3DDevice9* d) {
    IDirect3DPixelShader9* q = 0;
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetPixelShader(&q);
    if (!q) return 0;
    auto i = g_lightOf.find(q);
    if (i != g_lightOf.end()) {
        q->Release();
        return i->second;
    }
    int r = 0;
    UINT n = 0;
    q->GetFunction(0, &n);
    if (n && n < 1 << 18) {
        std::vector<DWORD> b(n / 4 + 1);
        if (SUCCEEDED(q->GetFunction(b.data(), &n))) {
            bool t4 = false, t5 = false;
            for (size_t k = 1; k < n / 4 && (b[k] & 0xFFFF) != 0xFFFF;) {
                const DWORD o = b[k] & 0xFFFF, l = o == 0xFFFE ? (b[k] >> 16) & 0x7FFF : (b[k] >> 24) & 15;
                if (o == 31 && l >= 2 && k + 2 < n / 4 && (b[k + 1] & 31) == 5 && ((b[k + 2] >> 28 & 7) | (b[k + 2] >> 8 & 0x18)) == 1) {
                    const DWORD x = b[k + 1] >> 16 & 15;
                    t4 |= x == 4;
                    t5 |= x == 5;
                }
                k += 1 + l;
            }
            r = t4 ? 2 : t5 ? 1 : 0;
        }
    }
    q->Release();
    return g_lightOf[q] = r;
}
static void LearnSide(IDirect3DDevice9* d, UINT start, UINT n) try {
    DWORD bl = 0, sb = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &bl);
    if (!bl) return;
    d->GetRenderState(D3DRS_SRCBLEND, &sb);
    if (sb != D3DBLEND_DESTCOLOR) return;
    Lock l;
    const int r = LightSide(d);
    if (!r) return;
    if (g_outdoors.size() > 4000) g_outdoors.clear();
    g_outdoors[PieceOf(d, start, n)] = r == 2;
} catch (...) {}
static IDirect3DTexture9* TexAt(IDirect3DDevice9* d, int s) {
    if (s < 0 || s > 15) return 0;
    IDirect3DBaseTexture9* b = 0;
    d->GetTexture(s, &b);
    if (b && b->GetType() != D3DRTYPE_TEXTURE) {
        b->Release();
        b = 0;
    }
    return (IDirect3DTexture9*)b;
}
static D3DFORMAT FormatOf(IDirect3DTexture9* t) {
    D3DSURFACE_DESC s = {};
    if (t) t->GetLevelDesc(0, &s);
    return s.Format;
}
// the pictures and the paint of a layered shader, ready for LandPS.  q: 24 numbers; t: 4 pictures and the paint
static bool LandLook(IDirect3DDevice9* d, Layers L, float* q, IDirect3DTexture9** t) {
    memset(q, 0, 96);
    for (int i = 0; i < 5; i++) t[i] = 0;
    if (L.n && L.mask >= 0) {
        for (int i = 0; i < L.n; i++) d->GetPixelShaderConstantF(L.sel[i], q + 4 * i, 1);
        t[4] = TexAt(d, L.mask);
    } else if (L.base4) {
        for (int i = 1; i < 4; i++) q[5 * i] = 1;
        t[4] = TexAt(d, L.mask);
    } // one everywhere, three on top of it by the paint's other channels
    else {
        for (int i = 0; i < 4; i++) q[5 * i] = 1;
        for (int s = 0; s < 16 && !t[4]; s++) {
            t[4] = TexAt(d, s);
            if (FormatOf(t[4]) != D3DFMT_Q8W8V8U8) Rel(t[4]);
            else
                L.mask = s;
        }
        if (t[4] && L.tex[0] < 0) {
            int s = L.mask - 1, n = 0;
            for (; s >= 0 && n < 4; s--) {
                IDirect3DTexture9* x = TexAt(d, s);
                const D3DFORMAT f = FormatOf(x);
                Rel(x);
                if (f != D3DFMT_DXT1 && f != D3DFMT_DXT3 && f != D3DFMT_DXT5) break;
                n++;
            }
            for (int i = 0; i < n; i++) L.tex[i] = L.mask - n + i;
        }
    }
    if (!t[4]) return false;
    for (int i = 0; i < 4; i++)
        if (L.tex[i] >= 0 && (t[i] = TexAt(d, L.tex[i]))) {
            q[16 + i] = Lawn(t[i]);
            q[20 + i] = 1;
        }
    return true;
}
struct State { // everything touched is put back
    IDirect3DDevice9* d;
    std::vector<std::pair<D3DRENDERSTATETYPE, DWORD>> rs;
    struct SS {
        DWORD s;
        D3DSAMPLERSTATETYPE t;
        DWORD v;
    };
    std::vector<SS> ss;
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    IDirect3DVertexBuffer9* b[2] = {};
    UINT of[2], st[2], fr[2];
    IDirect3DIndexBuffer9* ib = 0;
    IDirect3DSurface9 *rt[4] = {}, *ds = 0;
    D3DVIEWPORT9 vp;
    RECT sc;
    IDirect3DBaseTexture9 *t0 = 0, *tv = 0;
    float vc[16 * 4], pc[12 * 4];
    IDirect3DBaseTexture9 *tx[5] = {}, *tw[2] = {};
    bool vf;
    State(IDirect3DDevice9* d_) : d(d_) {
        D3D9Hooks::SettleDeferredShaders(d);
        d->GetVertexShader(&vs);
        d->GetPixelShader(&ps);
        d->GetVertexDeclaration(&decl);
        for (int i = 0; i < 2; i++) {
            d->GetStreamSource(i, &b[i], &of[i], &st[i]);
            d->GetStreamSourceFreq(i, &fr[i]);
        }
        d->GetIndices(&ib);
        for (int i = 0; i < 4; i++) d->GetRenderTarget(i, &rt[i]);
        d->GetDepthStencilSurface(&ds);
        d->GetViewport(&vp);
        d->GetScissorRect(&sc);
        d->GetTexture(0, &t0);
        d->GetTexture(D3DVERTEXTEXTURESAMPLER0, &tv);
        d->GetVertexShaderConstantF(0, vc, 16);
        d->GetPixelShaderConstantF(0, pc, 12);
        for (int i = 0; i < 5; i++) d->GetTexture(1 + i, &tx[i]);
        for (int i = 0; i < 2; i++) d->GetTexture(D3DVERTEXTEXTURESAMPLER1 + i, &tw[i]);
    }
    void R(D3DRENDERSTATETYPE t, DWORD v) {
        DWORD o = 0;
        d->GetRenderState(t, &o);
        if (o != v) {
            rs.push_back({t, o});
            d->SetRenderState(t, v);
        }
    }
    void S(DWORD s, D3DSAMPLERSTATETYPE t, DWORD v) {
        DWORD o = 0;
        d->GetSamplerState(s, t, &o);
        if (o != v) {
            ss.push_back({s, t, o});
            d->SetSamplerState(s, t, v);
        }
    }
    void Plain(DWORD s, DWORD filter) {
        S(s, D3DSAMP_MINFILTER, filter);
        S(s, D3DSAMP_MAGFILTER, filter);
        S(s, D3DSAMP_MIPFILTER, 0);
        S(s, D3DSAMP_ADDRESSU, 3);
        S(s, D3DSAMP_ADDRESSV, 3);
        S(s, D3DSAMP_SRGBTEXTURE, 0);
        S(s, D3DSAMP_MAXMIPLEVEL, 0);
        S(s, D3DSAMP_MIPMAPLODBIAS, 0);
    }
    ~State() {
        for (size_t i = rs.size(); i-- > 0;) d->SetRenderState(rs[i].first, rs[i].second);
        for (size_t i = ss.size(); i-- > 0;) d->SetSamplerState(ss[i].s, ss[i].t, ss[i].v);
        for (int i = 0; i < 4; i++) {
            IDirect3DSurface9* n = 0;
            d->GetRenderTarget(i, &n);
            if (n != rt[i]) d->SetRenderTarget(i, rt[i]);
            if (n) n->Release();
        }
        d->SetDepthStencilSurface(ds);
        d->SetViewport(&vp);
        d->SetScissorRect(&sc);
        o_svs2(d, vs);
        d->SetPixelShader(ps);
        if (decl) d->SetVertexDeclaration(decl);
        for (int i = 0; i < 2; i++) {
            d->SetStreamSourceFreq(i, fr[i]);
            d->SetStreamSource(i, b[i], of[i], st[i]);
            Rel(b[i]);
        }
        d->SetIndices(ib);
        d->SetTexture(0, t0);
        d->SetTexture(D3DVERTEXTEXTURESAMPLER0, tv);
        d->SetVertexShaderConstantF(0, vc, 16);
        d->SetPixelShaderConstantF(0, pc, 12);
        for (int i = 0; i < 5; i++) {
            d->SetTexture(1 + i, tx[i]);
            Rel(tx[i]);
        }
        for (int i = 0; i < 2; i++) {
            d->SetTexture(D3DVERTEXTEXTURESAMPLER1 + i, tw[i]);
            Rel(tw[i]);
        }
        Rel(vs);
        Rel(ps);
        Rel(decl);
        Rel(ib);
        for (auto& r : rt) Rel(r);
        Rel(ds);
        Rel(t0);
        Rel(tv);
    }
};
// how uneven the lawn is, 36 m that repeat without a seam: red = tall and thick or short and thin, green = which way it lies
static bool RoughTexture(IDirect3DDevice9* d, D3DFORMAT f, IDirect3DTexture9** t) {
    const int N = 256;
    if (FAILED(d->CreateTexture(N, N, 1, 0, f, D3DPOOL_MANAGED, t, 0))) return false;
    D3DLOCKED_RECT r;
    if (FAILED((*t)->LockRect(0, &r, 0, 0))) return false;
    auto half = [](float v) -> WORD {
        if (v < 6.2e-5f) return 0;
        int e;
        const float m = frexpf(v, &e);
        return (WORD)(((e + 14) << 10) + (int)((m * 2 - 1) * 1023));
    };
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            const float u = (x + .5f) / N, v = (y + .5f) / N, n = Rough(u, v), w = 1.05f * RoughWave(u, v, 12, 4) + .35f * RoughWave(u, v, 53, 5);
            BYTE* q = (BYTE*)r.pBits + y * r.Pitch;
            if (f == D3DFMT_G32R32F) {
                float* o = (float*)q + 2 * x;
                o[0] = n;
                o[1] = w;
            } else if (f == D3DFMT_A32B32G32R32F) {
                float* o = (float*)q + 4 * x;
                o[0] = n;
                o[1] = w;
                o[2] = 0;
                o[3] = 1;
            } else {
                WORD* o = (WORD*)q + 4 * x;
                o[0] = half(n);
                o[1] = half(w);
                o[2] = 0;
                o[3] = half(1);
            }
        }
    (*t)->UnlockRect(0);
    return true;
}
static bool GrassMake(IDirect3DDevice9* d, const D3DSURFACE_DESC& s) try {
    auto& g = g_g;
    if (g.bad || (g.wait && GetTickCount() - g.wait < 1500)) return false;
    g.wait = 0;
    auto later = [&](const char* w) {
        const HRESULT c = d->TestCooperativeLevel();
        if (g.fails++ < 20) Log("grass waits: %s (%lx), trying again", w, c);
        GrassLost();
        g.wait = GetTickCount() | 1;
        return false;
    };
    if (!g.vb) {
        g.bad = true;
        D3DCAPS9 c;
        d->GetDeviceCaps(&c);
        if (c.VertexShaderVersion < D3DVS_VERSION(3, 0)) {
            Log("no grass: shader model 3 is missing");
            return false;
        }
        IDirect3D9* o = 0;
        D3DDEVICE_CREATION_PARAMETERS cp;
        D3DDISPLAYMODE dm;
        d->GetDirect3D(&o);
        d->GetCreationParameters(&cp);
        o->GetAdapterDisplayMode(cp.AdapterOrdinal, &dm);
        for (D3DFORMAT f : {D3DFMT_G32R32F, D3DFMT_A32B32G32R32F, D3DFMT_A16B16G16R16F})
            if (SUCCEEDED(o->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format,
                                               D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_VERTEXTEXTURE | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, D3DRTYPE_TEXTURE,
                                               f))) {
                g.mapF = f;
                break;
            }
        o->Release();
        if (!g.mapF) {
            Log("no grass: no picture format for the ground map");
            return false;
        }
        if (!RoughTexture(d, g.mapF, &g.rough)) {
            Log("no grass: no picture for the uneven patches");
            return false;
        }
        const D3DVERTEXELEMENT9 m[] = {{0, 0, 5, 0, 0, 0}, D3DDECL_END()}, l[] = {{0, 0, 7, 0, 0, 0}, D3DDECL_END()},
                                b[] = {{0, 0, 1, 0, 0, 0}, {0, 8, 8, 0, 5, 0}, {0, 12, 8, 0, 5, 1}, {1, 0, 1, 0, 5, 2}, D3DDECL_END()};
        HRESULT h1 = d->CreateVertexShader(S_MapVS, &g.mapVS), h2 = d->CreateVertexShader(S_BladeVS, &g.bladeVS),
                h3 = d->CreatePixelShader(S_BasePS, &g.basePS), h4 = d->CreatePixelShader(S_PaintPS, &g.paintPS),
                h5 = d->CreatePixelShader(S_BladePS, &g.bladePS);
        const HRESULT h6 = d->CreateVertexShader(S_LandVS, &g.landVS), h7 = d->CreatePixelShader(S_LandPS, &g.landPS),
                      h8 = d->CreateVertexShader(S_RoadVS, &g.roadVS), h9 = d->CreateVertexShader(S_UnderVS, &g.underVS),
                      h10 = d->CreatePixelShader(S_UnderPS, &g.underPS), h11 = d->CreateVertexShader(S_LotVS, &g.lotVS),
                      h12 = d->CreateVertexShader(S_ColorVS, &g.colVS), h13 = d->CreatePixelShader(S_ColorPS, &g.colPS),
                      h14 = d->CreateVertexShader(S_LevelVS, &g.levelVS), h15 = d->CreatePixelShader(S_LevelPS, &g.levelPS),
                      h16 = d->CreateVertexShader(S_FullVS, &g.fullVS), h17 = d->CreateVertexShader(S_RoadCutVS, &g.cutVS);
        if (FAILED(d->CreateVertexShader(S_LayVS, &g.layVS)) || FAILED(d->CreatePixelShader(S_LayPS, &g.layPS)) ||
            FAILED(d->CreatePixelShader(S_RoadPS, &g.roadPS)) || FAILED(d->CreatePixelShader(S_MarkPS, &g.markPS)) ||
            FAILED(d->CreateVertexShader(S_MarkVS, &g.markVS)) || FAILED(d->CreatePixelShader(S_MaskPS, &g.maskPS)) ||
            FAILED(d->CreatePixelShader(S_ColorFarPS, &g.colFarPS))) {
            Log("no grass: the last step was refused");
            return false;
        }
        if (FAILED(h17) || FAILED(h14) || FAILED(h15) || FAILED(h16) || FAILED(h12) || FAILED(h13) || FAILED(h11) || FAILED(h9) || FAILED(h10) || FAILED(h8) ||
            FAILED(h6) || FAILED(h7) || FAILED(d->CreateVertexDeclaration(l, &g.landD)) || FAILED(h1) || FAILED(h2) || FAILED(h3) || FAILED(h4) || FAILED(h5) ||
            FAILED(d->CreateVertexDeclaration(m, &g.mapD)) || FAILED(d->CreateVertexDeclaration(b, &g.bladeD))) {
            Log("no grass: a shader was refused (%lx %lx %lx %lx %lx %lx %lx)", h1, h2, h3, h4, h5, h6, h7);
            return false;
        }
        void* p;
        IDirect3DVertexBuffer9* v = 0;
        if (FAILED(d->CreateVertexBuffer(BLADES * 5 * 16, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &v, 0)) ||
            FAILED(d->CreateIndexBuffer(BLADES * 12 * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &g.ib, 0)))
            return false;
        uint32_t r = 12345;
        auto R = [&] {
            r = r * 1664525u + 1013904223u;
            r ^= r >> 15;
            return (r >> 8 & 0xFFFF) / 65536.f;
        };
        // evenly strewn: the k-th blade of any prefix lies in a new spot (a low-discrepancy sequence, shaken a little)
        v->Lock(0, 0, &p, 0);
        BYTE* q = (BYTE*)p;
        for (int i = 0; i < BLADES; i++) {
            float x = .5f + i * .7548776662f, z = .5f + i * .5698402910f;
            x += R() * .035f;
            z += R() * .035f;
            x -= floorf(x);
            z -= floorf(z);
            float xz[2] = {x * PATCH, z * PATCH};
            const BYTE a[4] = {(BYTE)(255 * sqrtf(i / (float)BLADES)), (BYTE)(R() * 255), (BYTE)(R() * 255), (BYTE)(R() * 255)}, tint = (BYTE)(R() * 255);
            for (int k = 0; k < 5; k++) {
                memcpy(q, xz, 8);
                memcpy(q + 8, a, 4);
                const float t = k < 2 ? 0 : k < 4 ? .55f : 1;
                q[12] = k == 4 ? 128 : k & 1 ? 255 : 0;
                q[13] = (BYTE)(t * 255);
                q[14] = tint;
                q[15] = 0;
                q += 16;
            }
        }
        v->Unlock();
        g.ib->Lock(0, 0, &p, 0);
        WORD* x = (WORD*)p;
        for (int i = 0; i < BLADES; i++) {
            const WORD o = (WORD)(i * 5),
                       t[9] = {o, (WORD)(o + 1), (WORD)(o + 2), (WORD)(o + 2), (WORD)(o + 1), (WORD)(o + 3), (WORD)(o + 2), (WORD)(o + 3), (WORD)(o + 4)};
            memcpy(x, t, 18);
            x += 9;
        }
        for (int i = 0; i < BLADES; i++) {
            const WORD o = (WORD)(i * 5);
            *x++ = o;
            *x++ = (WORD)(o + 1);
            *x++ = (WORD)(o + 4);
        }
        g.ib->Unlock(); // and once more as single triangles, for blades a few pixels tall
        // the ground of one patch: finely divided for the near ones, simply for the far ones
        for (int U : {16, 4}) {
            auto& vb = U == 16 ? g.uvb : g.uvb2;
            auto& ib = U == 16 ? g.uib : g.uib2;
            if (FAILED(d->CreateVertexBuffer((U + 1) * (U + 1) * 16, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &vb, 0)) ||
                FAILED(d->CreateIndexBuffer(U * U * 12, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, 0)))
                return false;
            vb->Lock(0, 0, &p, 0);
            float* u = (float*)p;
            for (int z = 0; z <= U; z++)
                for (int x = 0; x <= U; x++) {
                    *u++ = x * PATCH / U;
                    *u++ = z * PATCH / U;
                    *u++ = 0;
                    *u++ = 0;
                }
            vb->Unlock();
            ib->Lock(0, 0, &p, 0);
            x = (WORD*)p;
            for (int z = 0; z < U; z++)
                for (int a = 0; a < U; a++) {
                    const WORD o = (WORD)(z * (U + 1) + a), t[6] = {o, (WORD)(o + 1), (WORD)(o + U + 2), o, (WORD)(o + U + 2), (WORD)(o + U + 1)};
                    memcpy(x, t, 12);
                    x += 6;
                }
            ib->Unlock();
        }
        g.vb = v;
        g.bad = false;
        Log("grass: ready (map format %u)", (unsigned)g.mapF);
    }
    if (!g.inst && FAILED(d->CreateVertexBuffer(MAXPATCH * 8, D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0, D3DPOOL_DEFAULT, &g.inst, 0)))
        return later("no room for the list of patches");
    if (!g.map &&
        (FAILED(d->CreateTexture(MAPN, MAPN, 1, D3DUSAGE_RENDERTARGET, g.mapF, D3DPOOL_DEFAULT, &g.map, 0)) || FAILED(g.map->GetSurfaceLevel(0, &g.mapS))))
        return later("no room for the ground map");
    if (!g.col && (FAILED(d->CreateTexture(MAPN, MAPN, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.col, 0)) ||
                   FAILED(g.col->GetSurfaceLevel(0, &g.colS))))
        return later("no room for the map of colours");
    if (!g.pic || g.w != s.Width || g.h != s.Height || g.f != s.Format) {
        Rel(g.picS);
        Rel(g.pic);
        if (FAILED(d->CreateTexture(s.Width, s.Height, 1, D3DUSAGE_RENDERTARGET, s.Format, D3DPOOL_DEFAULT, &g.pic, 0)) ||
            FAILED(g.pic->GetSurfaceLevel(0, &g.picS)))
            return later("no room for the picture");
        g.w = s.Width;
        g.h = s.Height;
        g.f = s.Format;
        for (int i = 0; i < 5; i++) {
            Rel(g.softS[i]);
            Rel(g.soft[i]);
            if (FAILED(d->CreateTexture(std::max(1u, s.Width >> (i + 1)), std::max(1u, s.Height >> (i + 1)), 1, D3DUSAGE_RENDERTARGET, s.Format,
                                        D3DPOOL_DEFAULT, &g.soft[i], 0)) ||
                FAILED(g.soft[i]->GetSurfaceLevel(0, &g.softS[i])))
                return later("no room for the small pictures");
        }
    }
    return true;
} catch (...) {
    g_g.bad = true;
    return false;
}
// is this ground picture a lawn?  known by its contents, looked at once
static bool Lawn(IDirect3DBaseTexture9* b) {
    if (!b || b->GetType() != D3DRTYPE_TEXTURE) return false;
    {
        Lock l;
        auto i = g_lawn.find(b);
        if (i != g_lawn.end()) return i->second > 0;
    }
    IDirect3DTexture9* t = (IDirect3DTexture9*)b;
    D3DSURFACE_DESC s;
    D3DLOCKED_RECT r;
    int k = 0;
    t->GetLevelDesc(0, &s);
    const UINT blk = s.Format == D3DFMT_DXT1                              ? 8
                     : s.Format == D3DFMT_DXT3 || s.Format == D3DFMT_DXT5 ? 16
                                                                          : 0,
               rows = blk ? (s.Height + 3) / 4 : s.Height, len = blk ? (s.Width + 3) / 4 * blk : s.Width * 4;
    if ((blk || s.Format == D3DFMT_A8R8G8B8 || s.Format == D3DFMT_X8R8G8B8) && !(s.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) &&
        s.Pool != D3DPOOL_DEFAULT && SUCCEEDED(t->LockRect(0, &r, 0, D3DLOCK_READONLY))) {
        uint32_t h = 2166136261u;
        double c[3] = {};
        UINT n = 0;
        for (UINT y = 0; y < rows; y++) {
            const BYTE* p = (BYTE*)r.pBits + y * r.Pitch;
            h = Fnv(h, p, len);
            if (blk)
                for (UINT x = blk - 8; x < len; x += blk)
                    for (int e = 0; e < 2; e++) {
                        const WORD v = *(WORD*)(p + x + e * 2);
                        c[0] += (v >> 11) * 8.2;
                        c[1] += (v >> 5 & 63) * 4.05;
                        c[2] += (v & 31) * 8.2;
                        n++;
                    }
            else
                for (UINT x = 0; x < len; x += 4) {
                    c[0] += p[x + 2];
                    c[1] += p[x + 1];
                    c[2] += p[x];
                    n++;
                }
        }
        t->UnlockRect(0);
        if (n) {
            const double R = c[0] / n, G = c[1] / n, B = c[2] / n;
            k = h == 0xea3bc48f || (G > R * 1.08 && G > B * 1.35 && G > 25);
        }
        if (n) Log("ground picture %08x (%ux%u) colour %.0f %.0f %.0f: %s", h, s.Width, s.Height, c[0] / n, c[1] / n, c[2] / n, k ? "lawn" : "no lawn");
    }
    Lock l;
    g_lawn[b] = k;
    return k > 0;
}
static bool MainPicture(IDirect3DDevice9* d, D3DSURFACE_DESC& s) {
    IDirect3DSurface9 *r = 0, *b = 0;
    bool ok = false;
    if (SUCCEEDED(d->GetRenderTarget(0, &r)) && r) {
        r->GetDesc(&s);
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b)) && b) {
            D3DSURFACE_DESC e;
            b->GetDesc(&e);
            ok = e.Width == s.Width && e.Height == s.Height;
            b->Release();
        }
        r->Release();
    }
    return ok;
}
static bool Solve3(const float* a, const float* b, const float* c, float* o) { // a.xyz*o+a.w=0 and so on
    const double A[3][3] = {{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}}, r[3] = {-a[3], -b[3], -c[3]};
    auto D = [](const double m[3][3]) {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    };
    const double q = D(A);
    if (fabs(q) < 1e-9) return false;
    for (int i = 0; i < 3; i++) {
        double m[3][3];
        memcpy(m, A, sizeof m);
        for (int k = 0; k < 3; k++) m[k][i] = r[k];
        o[i] = (float)(D(m) / q);
    }
    return true;
}
// the first ground of this frame: where is the eye, and where does the map lie (c: object to screen, W: object to world)
static bool GrassStart(IDirect3DDevice9* d, const float* c, const float* W) {
    auto& g = g_g;
    float V[16];
    for (int r = 0; r < 4; r++) {
        const float* q = c + 4 * r;
        float* o = V + 4 * r;
        for (int a = 0; a < 3; a++) o[a] = q[0] * W[4 * a] + q[1] * W[4 * a + 1] + q[2] * W[4 * a + 2];
        o[3] = q[3] - (o[0] * W[3] + o[1] * W[7] + o[2] * W[11]);
    }
    float e[3];
    if (!Solve3(V, V + 4, V + 12, e)) return false;
    const float l = sqrtf(V[12] * V[12] + V[13] * V[13] + V[14] * V[14]);
    if (!(l > 1e-6f)) return false;
    g.C[0] = floorf((e[0] + V[12] / l * HALF * .75f) / PATCH) * PATCH;
    g.C[1] = e[1];
    g.C[2] = floorf((e[2] + V[14] / l * HALF * .75f) / PATCH) * PATCH; // whole patches: a blade keeps its place whatever the camera does
    // only the part of the map around what was seen a moment ago is painted; all of it after a jump of the camera
    {
        for (int i = 0; i < 3; i++) {
            g.eyeW[i] = e[i];
            g.dirW[i] = V[12 + i] / l;
        }
        float de = 0, dd = 0;
        for (int i = 0; i < 3; i++) {
            de += (e[i] - g.boxEye[i]) * (e[i] - g.boxEye[i]);
            dd += (g.dirW[i] - g.boxDir[i]) * (g.dirW[i] - g.boxDir[i]);
        }
        g.cutOk = g.boxOk && de < 36 && dd < .02f;
        g.boxOk = false;
        if (g.cutOk) {
            const float q = MAPN / (2 * HALF), m = 26;
            auto f = [&](float w, int a) {
                float v = ((w - g.C[a]) / (2 * HALF) + .5f) * MAPN;
                return (LONG)(v < 0 ? 0 : v > MAPN ? MAPN : v);
            };
            (void)q;
            g.cutR.left = f(g.box[0] - m, 0);
            g.cutR.right = f(g.box[2] + m, 0);
            g.cutR.top = f(g.box[1] - m, 2);
            g.cutR.bottom = f(g.box[3] + m, 2);
            if (g.cutR.right <= g.cutR.left || g.cutR.bottom <= g.cutR.top) g.cutOk = false;
        }
    }
    for (int r = 0; r < 4; r++) {
        float* o = V + 4 * r;
        o[3] += o[0] * g.C[0] + o[1] * g.C[1] + o[2] * g.C[2];
    }
    memcpy(g.P, V, 64);
    if (!Solve3(V, V + 4, V + 12, g.eye)) return false;
    g.lots.clear();
    g.lands.clear();
    // the farthest ground in sight: along the corners of the picture, down to the height the ground had a moment ago
    g.reach = 0;
    for (int i = 0; i < 4; i++) {
        const float sx = i & 1 ? 1 : -1, sy = i & 2 ? 1 : -1;
        float a[3], b[3];
        for (int k = 0; k < 3; k++) {
            a[k] = g.P[k] - sx * g.P[12 + k];
            b[k] = g.P[4 + k] - sy * g.P[12 + k];
        }
        float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        const float L = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (!(L > 1e-12f) || g.up <= 0) {
            g.reach = 1e9f;
            break;
        }
        const float w = r[0] * g.P[12] + r[1] * g.P[13] + r[2] * g.P[14], y = (w < 0 ? -r[1] : r[1]) / L;
        const float t = y < -.02f ? g.up / -y : 1e9f;
        g.reach = std::max(g.reach, t);
    }
    g.on = true;
    return true;
}
static void MapCut(IDirect3DDevice9* d, State& k) {
    auto& g = g_g;
    if (g.cutOk) {
        d->SetScissorRect(&g.cutR);
        k.R(D3DRS_SCISSORTESTENABLE, 1);
    }
}
static bool MapOn(IDirect3DDevice9* d, State& k, bool first) {
    auto& g = g_g;
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    if (FAILED(d->SetRenderTarget(0, g.mapS))) return false;
    d->SetDepthStencilSurface(0);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    k.R(D3DRS_SRGBWRITEENABLE, 0);
    if (first) d->Clear(0, 0, D3DCLEAR_TARGET, 0xFFFF0000, 1, 0);
    k.R(D3DRS_ZENABLE, 0);
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_FILLMODE, 3);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_CLIPPLANEENABLE, 0);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_BLENDOP, 1);
    MapCut(d, k);
    return true;
}
static void MapBlend(State& k, bool on) {
    if (on) {
        k.R(D3DRS_ALPHABLENDENABLE, 1);
        k.R(D3DRS_SRCBLEND, D3DBLEND_ONE);
        k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        k.R(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_GREEN);
    } else
        k.R(D3DRS_ALPHABLENDENABLE, 0);
}
static void MapConst(IDirect3DDevice9* d, const float* W, float ux, float uy) {
    auto& g = g_g;
    const float v[20] = {g.C[0], g.C[2], 1 / HALF, 1.f / MAPN, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7], W[8], W[9], W[10], W[11], ux, uy, g.C[1], 0};
    d->SetVertexShaderConstantF(0, v, 5);
}
// the pictures LandPS reads
static void LandTex(IDirect3DDevice9* d, State& k, IDirect3DTexture9** t) {
    for (int i = 0; i < 4; i++) {
        d->SetTexture(i, t[i]);
        for (auto a : {std::make_pair(D3DSAMP_ADDRESSU, 1), std::make_pair(D3DSAMP_ADDRESSV, 1), std::make_pair(D3DSAMP_MINFILTER, 2),
                       std::make_pair(D3DSAMP_MAGFILTER, 2), std::make_pair(D3DSAMP_MIPFILTER, 2)})
            k.S(i, a.first, a.second);
    }
    d->SetTexture(4, t[4]);
    k.Plain(4, 2);
}
// if the end of a frame is never announced (some overlays hide it), a new picture of the ground after a while is a new frame
static bool GrassDone() {
    auto& g = g_g;
    if (g.done && GetTickCount() - g.shown > 400 && GetTickCount() - g.drawnAt > 12) g.done = g.on = false;
    return g.done;
}
static bool NoColour(IDirect3DDevice9* d) {
    DWORD c = 15;
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &c);
    return !(c & 7);
} // only depth is drawn
// a layer of a lot's ground has just been drawn: the same into the map.  kind 1 the first layer, 2 paint
static void LotSeen(IDirect3DDevice9*, const float*, UINT, UINT);
static void GrassLot(IDirect3DDevice9* d, int kind, UINT start, UINT prims) {
    CpuClock clock;
    auto& g = g_g;
    D3DSURFACE_DESC s;
    if (NoColour(d) || GrassDone() || (kind == 2 && !g.on) || !MainPicture(d, s) || !GrassMake(d, s)) return;
    Layers L;
    if (!LayersOf(d, L)) return;
    if (!L.sun) {
        Lock l;
        auto i = g_outdoors.find(PieceOf(d, start, prims));
        if (i != g_outdoors.end() && i->second) {
            L.sun = true;
            static int said = 0;
            if (said < 3) {
                said++;
                Log("a lawn drawn with the shader of indoor ground: known by its light");
            }
        }
    }
    const int K = g_gv.k * 4;
    float c[96], which[4] = {};
    if (FAILED(d->GetVertexShaderConstantF(0, c, 24)) || K > 80) return;
    const float* W = c + 16;
    if (kind == 2) {
        if (L.paint < 0 || !L.sun) return;
        IDirect3DTexture9* paint = TexAt(d, L.paint);
        if (!paint) return;
        for (int i = 0; i < 4; i++) {
            IDirect3DTexture9* t = TexAt(d, L.by[i]);
            which[i] = Lawn(t);
            Rel(t);
        }
        {
            State k(d);
            if (MapOn(d, k, false)) {
                MapBlend(k, true);
                d->SetTexture(0, paint);
                k.Plain(0, 2);
                o_svs2(d, g.mapVS);
                d->SetPixelShader(g.paintPS);
                d->SetVertexDeclaration(g.mapD);
                MapConst(d, W, c[K], c[K + 1]);
                d->SetPixelShaderConstantF(0, which, 1);
                o_dp2(d, D3DPT_TRIANGLELIST, start, prims);
            } else
                g.on = false;
        }
        Rel(paint);
        return;
    }
    float q[24];
    IDirect3DTexture9* t[5] = {};
    const bool look = L.sun && LandLook(d, L, q, t);
    DWORD blend = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    const bool known = (L.n && L.mask >= 0) || L.tex[0] >= 0;
    if (!known && blend) {
        for (auto& x : t) Rel(x);
        return;
    } // light or shadow over the ground, not the ground itself
    {
        State k(d);
        const bool first = !g.on;
        if (!first || GrassStart(d, c, W)) {
            if (MapOn(d, k, first)) {
                {
                    Lot O;
                    memcpy(O.W, W, 48);
                    if (g.lots.size() < 64) g.lots.push_back(O);
                    LotSeen(d, W, start, prims);
                }
                d->SetVertexDeclaration(g.mapD);
                MapConst(d, W, 0, 0);
                if (blend) {
                    MapBlend(k, false);
                    k.R(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED);
                    o_svs2(d, g.mapVS);
                    d->SetPixelShader(g.basePS);
                    d->SetPixelShaderConstantF(0, which, 1);
                    o_dp2(d, D3DPT_TRIANGLELIST, start, prims);
                } // its height, however thin the layer
                MapBlend(k, blend != 0);
                if (look) {
                    const float v[12] = {c[K], c[K + 1], c[K + 2], c[K + 3], c[K + 4], c[K + 5], c[K + 6], c[K + 7], c[K + 8], c[K + 10], g.C[1], 0};
                    d->SetVertexShaderConstantF(4, v, 3);
                    LandTex(d, k, t);
                    o_svs2(d, g.lotVS);
                    d->SetPixelShader(g.landPS);
                    d->SetPixelShaderConstantF(0, q, 6);
                } else {
                    o_svs2(d, g.mapVS);
                    d->SetPixelShader(g.basePS);
                    d->SetPixelShaderConstantF(0, which, 1);
                }
                o_dp2(d, D3DPT_TRIANGLELIST, start, prims);
            } else
                g.on = false;
        }
    }
    for (auto& x : t) Rel(x);
}
static const Heights* HeightsOf(IDirect3DVertexBuffer9* b, UINT of, const float* sc) {
    Heights& h = g_heights[b];
    const DWORD now = GetTickCount();
    if (h.at && now - h.at < 4000) return &h;
    D3DVERTEXBUFFER_DESC s;
    void* p;
    if (FAILED(b->GetDesc(&s)) || s.Pool == D3DPOOL_DEFAULT || of >= s.Size || FAILED(b->Lock(0, 0, &p, D3DLOCK_READONLY))) {
        if (!h.at) {
            g_heights.erase(b);
            return 0;
        }
        h.at = now ? now : 1;
        return &h;
    }
    for (auto& r : h.lo)
        for (float& v : r) v = 1e9f;
    for (auto& r : h.hi)
        for (float& v : r) v = -1e9f;
    const short* q = (short*)((BYTE*)p + of);
    const UINT n = (s.Size - of) / 8;
    for (UINT i = 0; i < n; i++, q += 4) {
        const float x = q[0] * sc[0] + sc[2], y = q[1] * sc[1] + sc[3], z = q[2] * sc[0] + sc[2];
        const int a = (int)floorf((x + 128) / 8), e = (int)floorf((z + 128) / 8);
        if (a < 0 || e < 0 || a > 31 || e > 31) continue;
        if (y < h.lo[e][a]) h.lo[e][a] = y;
        if (y > h.hi[e][a]) h.hi[e][a] = y;
    }
    b->Unlock();
    for (int pass = 0; pass < 32; pass++) {
        bool gap = false;
        Heights o = h;
        for (int e = 0; e < 32; e++)
            for (int a = 0; a < 32; a++)
                if (o.lo[e][a] > 1e8f) {
                    gap = true;
                    for (int k = 0; k < 4; k++) {
                        const int x = a + (k == 0) - (k == 1), z = e + (k == 2) - (k == 3);
                        if (x < 0 || z < 0 || x > 31 || z > 31 || o.lo[z][x] > 1e8f) continue;
                        h.lo[e][a] = std::min(h.lo[e][a], o.lo[z][x]);
                        h.hi[e][a] = std::max(h.hi[e][a], o.hi[z][x]);
                    }
                }
        if (!gap) break;
    }
    h.at = now ? now : 1;
    return &h;
}
// a layer of the neighbourhood's ground
static void GrassLand(IDirect3DDevice9* d, int prim, INT base, UINT mi, UINT nv, UINT si, UINT pc) {
    CpuClock clock;
    auto& g = g_g;
    D3DSURFACE_DESC s;
    if (NoColour(d) || GrassDone() || !MainPicture(d, s) || !GrassMake(d, s)) return;
    Layers L;
    if (!LayersOf(d, L)) return;
    float c[112];
    if (g_gv.k > 24 || g_gv.k < 2 || FAILED(d->GetVertexShaderConstantF(0, c, 28))) return;
    const float *clip = c + g_gv.clip * 4, *W = clip + 16, *m = c + g_gv.k * 4,
                *uv = m - 8; // m: scale, eye, range; before it where the pictures and the paint lie
    float q[24];
    IDirect3DTexture9* t[5];
    bool look = L.one < 0 && LandLook(d, L, q, t);
    if (L.one >= 0)
        for (auto& x : t) x = 0;
    DWORD blend = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    const bool one = L.one >= 0 && !blend;
    float lawn1[4] = {};
    if (one) {
        IDirect3DTexture9* x = TexAt(d, L.one);
        lawn1[0] = Lawn(x);
        Rel(x);
        look = true;
    }
    if (!look || (blend && !g.on)) {
        for (auto& x : t) Rel(x);
        return;
    }
    if (look || !blend) {
        State k(d);
        const bool first = !g.on;
        if (!first || GrassStart(d, clip, W)) {
            if (MapOn(d, k, first)) {
                if (!blend && k.b[0] && g.lands.size() < 16) {
                    bool have = false;
                    for (auto& o : g.lands) have |= o.W[3] == W[3] && o.W[11] == W[11];
                    if (!have) {
                        Lock l;
                        if (const Heights* h = HeightsOf(k.b[0], k.of[0], m)) {
                            Land O;
                            memcpy(O.W, W, 48);
                            O.h = *h;
                            g.lands.push_back(O);
                        }
                    }
                }
                MapBlend(k, blend != 0);
                const float v[36] = {g.C[0], g.C[2], 1 / HALF, 1.f / MAPN, W[0],        W[1],         W[2],  W[3],
                                     W[4],   W[5],   W[6],     W[7],       W[8],        W[9],         W[10], W[11],
                                     uv[0],  uv[1],  uv[2],    uv[3],      uv[4],       uv[5],        uv[6], uv[7],
                                     m[0],   m[1],   m[2],     m[3],       m[4] - W[3], m[6] - W[11], -m[8], m[9] ? 1 / m[9] : 0,
                                     g.C[1], 0,      0,        0};
                if (!one) LandTex(d, k, t);
                o_svs2(d, g.landVS);
                d->SetPixelShader(one ? g.basePS : g.landPS);
                d->SetVertexDeclaration(g.landD);
                d->SetVertexShaderConstantF(0, v, 9);
                if (one) d->SetPixelShaderConstantF(0, lawn1, 1);
                else
                    d->SetPixelShaderConstantF(0, q, 6);
                o_dip2(d, (D3DPRIMITIVETYPE)prim, base, mi, nv, si, pc);
            } else
                g.on = false;
        }
    }
    for (auto& x : t) Rel(x);
}
// a road or a pavement (drawn after the ground): remembered, and taken out of the lawn before the blades are drawn
static void GrassRoad(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, UINT start, UINT prims) {
    auto& g = g_g;
    D3DSURFACE_DESC s;
    if (!g.on || g.roads.size() > 400 || !MainPicture(d, s)) return;
    Road r;
    r.b = 0;
    r.x = 0;
    if (FAILED(d->GetStreamSource(0, &r.b, &r.of, &r.st)) || !r.b) return;
    if (FAILED(d->GetIndices(&r.x)) || !r.x) {
        Rel(r.b);
        return;
    }
    r.base = base;
    r.mi = mi;
    r.nv = nv;
    r.start = start;
    r.n = prims;
    d->GetVertexShaderConstantF(g_gv.clip + 4, r.W, 3);
    g.roads.push_back(r);
}
static bool HasStencil(IDirect3DSurface9* s) {
    if (!s) return false;
    D3DSURFACE_DESC z;
    s->GetDesc(&z);
    return z.Format == D3DFMT_D24S8 || z.Format == (D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z') || z.Format == D3DFMT_D24FS8;
}
// the outline of the pavements, finer than the ground map: how much of each place they cover
static bool RoadMake(IDirect3DDevice9* d) {
    auto& g = g_g;
    if (g.road) return true;
    if (g.roadBad) return false;
    g.roadBad = true;
    IDirect3D9* o = 0;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DDISPLAYMODE dm;
    d->GetDirect3D(&o);
    d->GetCreationParameters(&cp);
    o->GetAdapterDisplayMode(cp.AdapterOrdinal, &dm);
    const bool can = SUCCEEDED(o->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format, D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_VERTEXTEXTURE,
                                                    D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8));
    o->Release();
    if (!can || FAILED(d->CreateTexture(MAPN, MAPN, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.road, 0)) ||
        FAILED(g.road->GetSurfaceLevel(0, &g.roadS))) {
        Rel(g.road);
        Log("no fine outline for the pavements");
        return false;
    }
    int n = 1;
    for (int k : {4})
        if (SUCCEEDED(d->CreateRenderTarget(MAPN, MAPN, D3DFMT_A8R8G8B8, (D3DMULTISAMPLE_TYPE)k, 0, FALSE, &g.roadMS, 0))) {
            n = k;
            break;
        }
    g.roadBad = false;
    static int said = 0;
    if (!said++) Log("a fine outline for the pavements: %d looks at each place", n);
    return true;
}
static void GrassMark(IDirect3DDevice9* d) {
    auto& g = g_g;
    d->SetVertexDeclaration(g.bladeD);
    o_svs2(d, g.markVS);
    d->SetPixelShader(g.markPS);
    {
        const float c9[4] = {.5f / MAPN};
        d->SetVertexShaderConstantF(9, c9, 1);
    }
    d->SetStreamSource(0, g.uvb, 0, 16);
    d->SetStreamSource(1, g.inst, 0, 8);
    d->SetIndices(g.uib);
    d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 1u);
    d->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
    o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 289, 0, 512);
}
static void GrassRoads(IDirect3DDevice9* d) {
    auto& g = g_g;
    if (g.roads.empty()) return;
    State k(d);
    if (!MapOn(d, k, false)) return;
    MapBlend(k, false);
    d->SetVertexDeclaration(g.landD);
    o_svs2(d, g.roadVS);
    auto all = [&] {
        for (auto& r : g.roads) {
            MapConst(d, r.W, 0, 0);
            d->SetStreamSource(0, r.b, r.of, r.st);
            d->SetIndices(r.x);
            o_dip2(d, D3DPT_TRIANGLELIST, r.base, r.mi, r.nv, r.start, r.n);
        }
    };
    if (!RoadMake(d)) {
        const float no[4] = {HasStencil(k.ds) ? -1.f : 0.f};
        d->SetPixelShader(g.basePS);
        d->SetPixelShaderConstantF(0, no, 1);
        all();
        return;
    }
    // first how much of each place a pavement covers, where it lies above the ground (its rim runs on under the lawn, unseen); then the same into the map
    if (FAILED(d->SetRenderTarget(0, g.roadMS ? g.roadMS : g.roadS))) return;
    k.R(D3DRS_MULTISAMPLEANTIALIAS, 1);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    d->Clear(0, 0, D3DCLEAR_TARGET, 0, 1, 0);
    MapCut(d, k);
    const float c1[4] = {.5f / HALF, .5f - g.C[0] * .5f / HALF + .5f / MAPN, .5f - g.C[2] * .5f / HALF + .5f / MAPN, 0};
    d->SetPixelShaderConstantF(1, c1, 1);
    k.Plain(0, 1);
    d->SetTexture(0, g.map);
    d->SetPixelShader(g.roadPS);
    all();
    if (g.roadMS) d->StretchRect(g.roadMS, 0, g.roadS, 0, D3DTEXF_NONE);
    d->SetTexture(0, g.road);
    d->SetRenderTarget(0, g.mapS);
    MapCut(d, k);
    k.R(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_GREEN);
    GrassMark(d);
}
// a sheet as large as the picture, with smooth edges if the card can: the blades are drawn there
static bool LayMake(IDirect3DDevice9* d, const D3DSURFACE_DESC& s) {
    auto& g = g_g;
    if (g.lay && g.layW == s.Width && g.layH == s.Height) return true;
    Rel(g.layMS);
    Rel(g.layDS);
    Rel(g.layS);
    Rel(g.lay);
    g.layW = 0;
    static bool failed = false;
    if (failed) return false;
    if (FAILED(d->CreateTexture(s.Width, s.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.lay, 0)) ||
        FAILED(g.lay->GetSurfaceLevel(0, &g.layS))) {
        Rel(g.lay);
        failed = true;
        Log("no grass: no room for the blades' sheet");
        return false;
    }
    for (int n : {4, 2, 1}) {
        const D3DMULTISAMPLE_TYPE m = n > 1 ? (D3DMULTISAMPLE_TYPE)n : D3DMULTISAMPLE_NONE;
        if (SUCCEEDED(d->CreateDepthStencilSurface(s.Width, s.Height, D3DFMT_D24S8, m, 0, TRUE, &g.layDS, 0)) &&
            (n == 1 || SUCCEEDED(d->CreateRenderTarget(s.Width, s.Height, D3DFMT_A8R8G8B8, m, 0, FALSE, &g.layMS, 0)))) {
            g.layN = n;
            break;
        }
        Rel(g.layDS);
        Rel(g.layMS);
    }
    if (!g.layDS) {
        Rel(g.layS);
        Rel(g.lay);
        failed = true;
        Log("no grass: no depth for the blades' sheet");
        return false;
    }
    g.layW = s.Width;
    g.layH = s.Height;
    Log("the blades have a sheet of their own: %ux%u, edges smoothed %u times", g.layW, g.layH, g.layN);
    return true;
}

#include "imp.h"
#include "tread.h"
#include "storm.h"
#include "branch.h"
#include "topple.h"
// the ground is finished: now the blades (imp: the second round, for the lots drawn as simple blocks)
static void WaterDraw(IDirect3DDevice9*, State&, const float*, const D3DSURFACE_DESC&);
static void GrassDraw(IDirect3DDevice9* d, bool imp = false) try {
    CpuClock clock;
    auto& g = g_g;
    const float dens = g_gd;
    D3DSURFACE_DESC s;
    if (!MainPicture(d, s)) return;
    if (imp) {
        if (!GrassMake(d, s) || !ImpMap(d)) return;
    } else {
        g.on = false;
        g.done = true;
        g.drawnAt = GetTickCount();
        GrassRoads(d);
    }
    if (!g.inst || !g.pic || g.w != s.Width || g.h != s.Height || g.f != s.Format) return;
    const float* P = g.P;
    const float R0 = 11, PW = 1.55f, FROM = 170, TO = 215;
    // the patches in view, the near ones with every blade, the far ones with fewer
    static std::vector<float> bin[BINS];
    for (auto& b : bin) b.clear();
    size_t n = 0;
    float pl[5][4];
    auto norm = [](float* q) {
        const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        for (int i = 0; i < 4; i++) q[i] /= l;
    };
    for (int i = 0; i < 4; i++) {
        pl[0][i] = P[12 + i] + P[i];
        pl[1][i] = P[12 + i] - P[i];
        pl[2][i] = P[12 + i] + P[4 + i];
        pl[3][i] = P[12 + i] - P[4 + i];
        pl[4][i] = P[12 + i];
    }
    for (auto& q : pl) norm(q);
    const int H = (int)(HALF / PATCH);
    float bx[4] = {1e9f, 1e9f, -1e9f, -1e9f}, gsum = 0;
    UINT gn = 0;
    for (int z = -H; z < H; z++)
        for (int x = -H; x < H; x++) {
            const float c[2] = {(x + .5f) * PATCH, (z + .5f) * PATCH};
            bool on = false;
            float gy = 0;
            float h = 4;
            if (imp) {
                if (!ImpAt(c[0] + g.C[0], c[1] + g.C[2], gy, h)) continue;
                gy -= g.C[1];
                on = true;
            } else
                for (auto& L : g.lands) {
                    const int a = (int)floorf((c[0] + g.C[0] - L.W[3] + 128) / 8), e = (int)floorf((c[1] + g.C[2] - L.W[11] + 128) / 8);
                    if (a < 0 || e < 0 || a > 31 || e > 31) continue;
                    on = true;
                    gy = (L.h.lo[e][a] + L.h.hi[e][a]) * .5f + L.W[7] - g.C[1];
                    h = (L.h.hi[e][a] - L.h.lo[e][a]) * .5f + 1;
                    break;
                }
            if (!on)
                for (auto& L : g.lots) {
                    const float dx = c[0] + g.C[0] - L.W[3], dz = c[1] + g.C[2] - L.W[11], u = dx * L.W[0] + dz * L.W[8], w = dx * L.W[2] + dz * L.W[10];
                    if (u > -1.5f && w > -1.5f && u < 65.5f && w < 65.5f) {
                        on = true;
                        gy = L.W[7] - g.C[1];
                        break;
                    }
                }
            if (!on) continue;
            const float dx = c[0] - g.eye[0], dz = c[1] - g.eye[2];
            float dy = gy - g.eye[1]; // hills: the patch may lie some way above or below
            bool in = true;
            for (auto& q : pl)
                if (q[0] * c[0] + q[1] * gy + q[2] * c[1] + q[3] < -(1.6f + h * fabsf(q[1]))) in = false;
            if (!in) continue;
            bx[0] = std::min(bx[0], c[0]);
            bx[1] = std::min(bx[1], c[1]);
            bx[2] = std::max(bx[2], c[0]);
            bx[3] = std::max(bx[3], c[1]);
            gsum += gy;
            gn++;
            dy = fabsf(dy) > h ? fabsf(dy) - h : 0;
            const float r = sqrtf(dx * dx + dy * dy + dz * dz) - 1.45f;
            if (r > TO) continue;
            const float e = r <= R0 ? 1 : powf(R0 / r, PW);
            int b = (int)ceilf(-log2f(e) * 2 - .0001f);
            b = b <= 0 ? 0 : b - 1;
            if (b >= BINS) b = BINS - 1;
            if (n++ < MAXPATCH) {
                bin[b].push_back(x * PATCH);
                bin[b].push_back(z * PATCH);
            }
        }
    if (gn && !imp) {
        g.up = g.eye[1] - gsum / gn;
        g.boxOk = true;
        g.box[0] = bx[0] + g.C[0];
        g.box[1] = bx[1] + g.C[2];
        g.box[2] = bx[2] + g.C[0];
        g.box[3] = bx[3] + g.C[2];
        memcpy(g.boxEye, g.eyeW, 12);
        memcpy(g.boxDir, g.dirW, 12);
    }
    if (!n) return;
    void* p;
    if (FAILED(g.inst->Lock(0, 0, &p, D3DLOCK_DISCARD))) return;
    {
        BYTE* q = (BYTE*)p;
        for (auto& b : bin)
            if (!b.empty()) {
                memcpy(q, b.data(), b.size() * 4);
                q += b.size() * 4;
            }
    }
    g.inst->Unlock();
    State k(d);
    if (FAILED(d->StretchRect(k.rt[0], 0, g.picS, 0, D3DTEXF_NONE))) return;
    if (!imp) GpuMark(d, 0);
    if (!imp) WaterDraw(d, k, P, s);
    const float now = (float)fmod(g_windT, 3600.);
    const float px = 2 / (sqrtf(P[0] * P[0] + P[1] * P[1] + P[2] * P[2]) * s.Width);
    float v[36];
    memcpy(v, P, 64);
    const float w[20] = {.5f / HALF,
                         0,
                         0,
                         0,
                         g.eye[0],
                         g.eye[1],
                         g.eye[2],
                         0,
                         R0,
                         PW,
                         TO,
                         1 / (TO - FROM),
                         .095f * g_gh,
                         .0135f,
                         px,
                         dens,
                         now,
                         g_sway * (1 + 2.3f * g_storm * g_gust + 3.f * g_wild),
                         .5f / s.Width,
                         .5f / s.Height};
    memcpy(v + 16, w, 80);
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 1);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_FILLMODE, 3);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    k.R(D3DRS_SRGBWRITEENABLE, 0);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_CLIPPLANEENABLE, 0);
    k.R(D3DRS_DEPTHBIAS, 0);
    k.R(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    k.Plain(D3DVERTEXTEXTURESAMPLER0, 1);
    d->SetTexture(D3DVERTEXTEXTURESAMPLER0, g.map);
    k.Plain(D3DVERTEXTEXTURESAMPLER1, 1);
    k.S(D3DVERTEXTEXTURESAMPLER1, D3DSAMP_ADDRESSU, 1);
    k.S(D3DVERTEXTEXTURESAMPLER1, D3DSAMP_ADDRESSV, 1);
    d->SetTexture(D3DVERTEXTEXTURESAMPLER1, g.rough);
    k.Plain(D3DVERTEXTEXTURESAMPLER2, 2);
    const bool fine = !g.roads.empty() && g.road;
    d->SetTexture(D3DVERTEXTEXTURESAMPLER2, fine ? g.road : g.map);
    d->SetVertexDeclaration(g.bladeD);
    d->SetVertexShaderConstantF(0, v, 9);
    const UINT all = (UINT)std::min(n, (size_t)MAXPATCH);
    UINT fine_ = 0;
    for (int b = 0; b < COARSE; b++) fine_ += (UINT)bin[b].size() / 2;
    auto patches = [&](int which = 3) {
        d->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
        if (fine_ && (which & 1)) {
            d->SetStreamSource(0, g.uvb, 0, 16);
            d->SetStreamSource(1, g.inst, 0, 8);
            d->SetIndices(g.uib);
            d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | fine_);
            o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 289, 0, 512);
        }
        if (all > fine_ && (which & 2)) {
            d->SetStreamSource(0, g.uvb2, 0, 16);
            d->SetStreamSource(1, g.inst, fine_ * 8, 8);
            d->SetIndices(g.uib2);
            d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | (all - fine_));
            o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 25, 0, 32);
        }
    };
    { // walls and whatever else stands before the lawn are taken out of the copy first: no blade takes their colour
        const float c7[4] = {v[28], v[29], v[30], 1};
        d->SetVertexShaderConstantF(7, c7, 1);
        for (int i = 1; i < 4; i++)
            if (k.rt[i]) d->SetRenderTarget(i, 0);
        if (SUCCEEDED(d->SetRenderTarget(0, g.picS))) {
            k.R(D3DRS_SCISSORTESTENABLE, 0);
            k.R(D3DRS_ZWRITEENABLE, 0);
            auto quad = [&](D3DBLEND dst, DWORD cw) {
                k.R(D3DRS_ZENABLE, 0);
                k.R(D3DRS_ALPHABLENDENABLE, 1);
                k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
                k.R(D3DRS_BLENDOP, 1);
                k.R(D3DRS_SRCBLEND, D3DBLEND_ZERO);
                k.R(D3DRS_DESTBLEND, dst);
                k.R(D3DRS_COLORWRITEENABLE, cw);
                o_svs2(d, g.fullVS);
                d->SetPixelShader(g.levelPS);
                d->SetStreamSource(0, g.uvb, 0, 16);
                d->SetStreamSource(1, g.inst, 0, 8);
                d->SetIndices(g.uib);
                d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 1u);
                d->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
                o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 289, 0, 512);
            };
            quad(D3DBLEND_ZERO, 8);
            k.R(D3DRS_ZENABLE, 1);
            k.R(D3DRS_ALPHABLENDENABLE, 0);
            k.R(D3DRS_COLORWRITEENABLE, 8);
            o_svs2(d, g.layVS);
            d->SetPixelShader(g.maskPS);
            patches();
            quad(D3DBLEND_DESTALPHA, 15);
        }
        d->SetRenderTarget(0, k.rt[0]);
        for (int i = 1; i < 4; i++)
            if (k.rt[i]) d->SetRenderTarget(i, k.rt[i]);
        d->SetViewport(&k.vp);
        k.R(D3DRS_ZENABLE, 1);
        k.R(D3DRS_ZWRITEENABLE, 1);
        k.R(D3DRS_ALPHABLENDENABLE, 0);
        k.R(D3DRS_COLORWRITEENABLE, 15);
        d->SetVertexShaderConstantF(7, v + 28, 1);
    }
    for (int i = 0; i < 5; i++) d->StretchRect(i ? g.softS[i - 1] : g.picS, 0, g.softS[i], 0, D3DTEXF_LINEAR);
    { // the lawn's own colour, light and shadow, taken from the picture and laid on the ground: always averaged over the same places, so it stays put when the
      // camera moves
        for (int i = 1; i < 4; i++)
            if (k.rt[i]) d->SetRenderTarget(i, 0);
        if (FAILED(d->SetRenderTarget(0, g.colS))) return;
        d->SetDepthStencilSurface(0);
        d->Clear(0, 0, D3DCLEAR_TARGET, 0, 1, 0);
        k.R(D3DRS_ZENABLE, 0);
        k.R(D3DRS_SCISSORTESTENABLE, 0);
        k.Plain(0, 1);
        k.Plain(1, 2);
        k.Plain(2, 2);
        d->SetTexture(0, g.map);
        d->SetTexture(1, g.soft[0]);
        d->SetTexture(2, g.soft[2]);
        const float c9[4] = {1.f / MAPN, 2, 1, .5f};
        d->SetVertexShaderConstantF(9, c9, 1);
        const float q[20] = {P[0],  P[1],  P[2],     P[3],  P[4],          P[5],           P[6],          P[7], P[12], P[13],
                             P[14], P[15], 2 * HALF, -HALF, .5f / s.Width, .5f / s.Height, .2f / 24 / px, 0,    0,     0};
        d->SetPixelShaderConstantF(0, q, 5);
        o_svs2(d, g.colVS);
        d->SetPixelShader(g.colPS);
        patches(1);
        d->SetPixelShader(g.colFarPS);
        patches(2);
        if (g_puddles) {
            if (!g.wetPS && FAILED(d->CreatePixelShader(S_WetPS, &g.wetPS))) g.wetPS = 0;
            if (!g.dry && (FAILED(d->CreateTexture(MAPN, MAPN, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.dry, 0)) ||
                           FAILED(g.dry->GetSurfaceLevel(0, &g.dryS))))
                Rel(g.dry);
            if (g.wetPS && g.dryS && SUCCEEDED(d->StretchRect(g.colS, 0, g.dryS, 0, D3DTEXF_NONE))) {
                d->SetTexture(0, g.dry);
                d->SetPixelShader(g.wetPS);
                patches();
            }
        }
        d->SetTexture(0, 0);
        d->SetTexture(2, 0);
        d->SetRenderTarget(0, k.rt[0]);
        for (int i = 1; i < 4; i++)
            if (k.rt[i]) d->SetRenderTarget(i, k.rt[i]);
        d->SetDepthStencilSurface(k.ds);
        d->SetViewport(&k.vp);
        k.R(D3DRS_ZENABLE, 1);
        d->SetTexture(1, g.col);
    }
    if (!imp) GpuMark(d, 1);
    {
        const float q[4] = {.5f / s.Width, .5f / s.Height, .86f, 0};
        k.R(D3DRS_ZWRITEENABLE, 0);
        k.R(D3DRS_ALPHABLENDENABLE, 1);
        k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
        k.R(D3DRS_BLENDOP, 1);
        k.R(D3DRS_COLORWRITEENABLE, 7);
        // the exact outline of the roads and pavements is marked first: the lawn between the blades runs up to it
        const bool cut = !g.roads.empty() && HasStencil(k.ds);
        if (cut) {
            k.R(D3DRS_COLORWRITEENABLE, 0);
            k.R(D3DRS_TWOSIDEDSTENCILMODE, 0);
            k.R(D3DRS_STENCILENABLE, 1);
            k.R(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
            k.R(D3DRS_STENCILREF, 0x80);
            k.R(D3DRS_STENCILMASK, 0x80);
            k.R(D3DRS_STENCILWRITEMASK, 0x80);
            k.R(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
            k.R(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
            k.R(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
            d->SetVertexDeclaration(g.landD);
            o_svs2(d, g.cutVS);
            d->SetPixelShader(g.levelPS);
            d->SetStreamSourceFreq(0, 1);
            d->SetStreamSourceFreq(1, 1);
            const float m[4] = {g.C[0], g.C[1], g.C[2], .00002f};
            d->SetVertexShaderConstantF(7, m, 1);
            for (auto& o : g.roads) {
                d->SetVertexShaderConstantF(4, o.W, 3);
                d->SetStreamSource(0, o.b, o.of, o.st);
                d->SetIndices(o.x);
                o_dip2(d, D3DPT_TRIANGLELIST, o.base, o.mi, o.nv, o.start, o.n);
            }
            d->SetVertexDeclaration(g.bladeD);
            d->SetVertexShaderConstantF(0, v, 9);
            k.R(D3DRS_COLORWRITEENABLE, 7);
            k.R(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
            k.R(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
        }
        {
            const float c7[4] = {v[28], v[29], v[30], 1};
            d->SetVertexShaderConstantF(7, c7, 1);
        }
        o_svs2(d, g.underVS);
        d->SetPixelShader(g.underPS);
        d->SetPixelShaderConstantF(0, q, 1);
        patches();
        if (cut) {
            k.R(D3DRS_COLORWRITEENABLE, 0);
            k.R(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
            k.R(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
            k.R(D3DRS_ZFUNC, D3DCMP_ALWAYS);
            o_svs2(d, g.fullVS);
            d->SetStreamSource(0, g.uvb, 0, 16);
            d->SetStreamSource(1, g.inst, 0, 8);
            d->SetIndices(g.uib);
            d->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
            d->SetPixelShader(g.levelPS);
            d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | 1u);
            o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 289, 0, 512);
            k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            k.R(D3DRS_STENCILENABLE, 0);
        }
    } // the marks are taken away again
    k.R(D3DRS_ZWRITEENABLE, 1);
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 7); // the fourth channel says how much a place glows: it stays the lawn's own
    d->SetVertexShaderConstantF(7, v + 28, 1);
    {
        const double T = 6.283185307;
        const double a = g.C[0] * .55 + g.C[2] * .31, b = g.C[0] * 1.3 - g.C[2] * .9;
        const float c9[4] = {(float)(a / T - floor(a / T)), (float)(b / T - floor(b / T)), (float)(g.C[0] / 36. - floor(g.C[0] / 36.)),
                             (float)(g.C[2] / 36. - floor(g.C[2] / 36.))};
        d->SetVertexShaderConstantF(9, c9, 1);
    }
    o_svs2(d, g.bladeVS);
    d->SetPixelShader(g.bladePS);
    d->SetStreamSource(0, g.vb, 0, 16);
    d->SetIndices(g.ib);
    if (!imp) GpuMark(d, 2);
    // the blades are drawn on a sheet of their own and laid over the picture: the picture's depth stays the bare lawn's, so soft shade added later
    // (by Apex Radiance, say) sees no crevices, which it can only guess at and which flicker when the camera turns
    if (!LayMake(d, s)) return;
    TreadOn tread(d, k, g.C);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    d->SetDepthStencilSurface(0);
    d->SetRenderTarget(0, g.layMS ? g.layMS : g.layS);
    d->SetDepthStencilSurface(g.layDS);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    k.R(D3DRS_MULTISAMPLEANTIALIAS, 1);
    d->Clear(0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1, 0);
    {
        const float c7[4] = {v[28], v[29], v[30], 1};
        d->SetVertexShaderConstantF(7, c7, 1);
        k.R(D3DRS_COLORWRITEENABLE, 0);
        o_svs2(d, g.levelVS);
        d->SetPixelShader(g.levelPS);
        patches();
        k.R(D3DRS_COLORWRITEENABLE, 15);
        d->SetVertexShaderConstantF(7, v + 28, 1);
    } // the lawn itself hides what is behind a rise
    {
        const float way[4] = {WINDX, WINDZ, 0, 0};
        d->SetVertexShaderConstantF(15, way, 1);
    }
    o_svs2(d, g.bladeVS);
    d->SetPixelShader(g.bladePS);
    d->SetStreamSource(0, g.vb, 0, 16);
    d->SetIndices(g.ib);
    {
        const float c8[4] = {v[32], v[33], fine ? -2.f : 1.f, fine ? 1.f : 0.f};
        d->SetVertexShaderConstantF(8, c8, 1);
    }
#ifndef ONEWIDE
#define ONEWIDE 1.4f
#define SIMPLE 4
#endif
    bool was1 = false;
    {
        const float c4[4] = {v[16], v[17], v[18], 1};
        d->SetVertexShaderConstantF(4, c4, 1);
    }
    UINT at = 0, blades = 0;
    for (int b = 0; b < BINS; b++) {
        const UINT m = (UINT)bin[b].size() / 2;
        if (!m) continue;
        UINT c = (UINT)(BLADES * powf(2, -b * .5f) * (dens < 1 ? dens : 1)) + 8;
        if (c > (UINT)BLADES) c = BLADES;
        d->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | m);
        d->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
        d->SetStreamSource(1, g.inst, at * 8, 8);
        const bool one = b >= SIMPLE;
        if (one != was1) {
            was1 = one;
            const float c4[4] = {v[16], v[17], v[18], one ? ONEWIDE : 1.f};
            d->SetVertexShaderConstantF(4, c4, 1);
        }
        if (one) o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, c * 5, BLADES * 9, c);
        else
            o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, c * 5, 0, c * 3);
        at += m;
        blades += m * c;
    }
    d->SetVertexShaderConstantF(8, v + 32, 1);
    if (!imp) GpuMark(d, 3);
    if (g.layMS) d->StretchRect(g.layMS, 0, g.layS, 0, D3DTEXF_NONE);
    d->SetDepthStencilSurface(0);
    d->SetRenderTarget(0, k.rt[0]);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, k.rt[i]);
    d->SetDepthStencilSurface(k.ds);
    d->SetViewport(&k.vp);
    d->SetTexture(0, g.lay);
    k.Plain(0, 1);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_SRCBLEND, D3DBLEND_ONE);
    k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    {
        const float c7[4] = {v[28], v[29], v[30], 1};
        d->SetVertexShaderConstantF(7, c7, 1);
    }
    o_svs2(d, g.layVS);
    d->SetPixelShader(g.layPS);
    patches();
    if (!imp) BranchDraw(d, k, v);
    if (!imp && !g_hurts.empty() && WindNo() - g_lightLate > 3) {
        SceneLight(d);
        g_lightMid = WindNo();
    } /* the same moment of the picture in rain and after it: otherwise the bare wood leaps in brightness */
    if (!imp) GpuMark(d, 4);
    if (imp) {
        g.blades += blades;
        static int said = 0;
        if (!said++) Log("first grass on lots from afar: %u lots, %u patches, %u blades", (unsigned)g_imps.size(), (unsigned)n, blades);
        return;
    }
    g.blades = blades;
    g.wasIn = true;
    ClockSay(g.up, blades);
    if (!g.drawn++)
        Log("first grass drawn: %u patches, %u blades, %u lots, %u pieces of land, %u roads, picture %ux%u", (unsigned)n, blades, (unsigned)g.lots.size(),
            (unsigned)g.lands.size(), (unsigned)g.roads.size(), s.Width, s.Height);
} catch (...) {}
static void GrassFrame() {
    StormFrame();
    TreadFrame();
    g_impWant = (UINT)g_imps.size();
    g_impDone = false;
    ImpClear(); // the end of a frame; and a word in the log whenever the grass comes or goes
    {
        static UINT all = 0, miss = 0;
        static int lines = 0;
        static UINT before = 0;
        auto& g = g_g;
        if (g_grassOn && g.seen > 3) {
            all++;
            if (!g.wasIn) miss++;
            if (all == 3000) {
                if (miss != before && lines < 20) {
                    lines++;
                    Log("frames without grass: %u of the last 3000", miss);
                }
                before = miss;
                all = miss = 0;
            }
        }
    }
    {
        static int gone = 0, said = 0;
        static bool there = false;
        const bool now = g_g.done;
        gone = now ? 0 : gone + 1;
        if (said < 40 && now != there && (now || gone > 120)) {
            there = now;
            said++;
            Log(now ? "grass in the picture" : "no grass in the picture (switched %s, card %s, %u pieces of ground seen)", g_grassOn ? "on" : "off",
                g_g.wait ? "busy" : "ready", g_g.seen);
        }
        g_g.seen = 0;
    }
    g_g.shown = GetTickCount();
    {
        static int said = 0;
        auto& g = g_g;
        if (g.on || g.done) {
            if (g.byLate && g.late) g.noLate = 600;
            else if (g.noLate > 0)
                g.noLate--;
            if ((g.groups != g.want || g.late) && said < 30) {
                said++;
                Log("the ground came in %u parts (last time %u), %u pieces of it after the grass%s", g.groups, g.want, g.late,
                    g.on       ? "; no grass this once"
                    : g.byLate ? "; grass at the end"
                               : "");
            }
            g.want = g.groups;
        }
        g.groups = g.between = 0;
        g.run = g.byLate = false;
    }
    g_g.on = g_g.done = false;
    g_g.lit = g_g.waited = g_g.late = 0;
    for (auto& o : g_g.roads) {
        Rel(o.b);
        Rel(o.x);
    }
    g_g.roads.clear(); // how long the frames take with each kind of grass: measured only while the game is in front and the ground is in the picture
    g_plantTris = 0;
    g_g.wasIn = g_g.sawOff = false;
}
