// What a storm and a fallen tree do to the roof of the home lot, painted on the roof's own surface right after the game has drawn it: it cannot
// float, it is hidden with the roof, and it stays until the roof gets another covering.
#pragma once
#include "roof_sh.h"
#include "roofmesh.h"
struct Cell {
    float E, P[3], h[3], u[3], n[3], uv[2], ua[2], us[2];
    bool hit;
};
struct Hurt {
    float x, z, amount, seed;
    DWORD born;
    BYTE sig[48];
    int have;
    std::vector<Blow> blows;
    float mended;
    BYTE last[48];
    int same, other;
    UINT shape;
    float low;
    float torn = -1, wx = WINDX, wz = WINDZ;
    bool burst = false;
    std::vector<Cell> cells;
    float paint[3] = {-1, 0, 0};
};
static std::vector<Hurt> g_hurts;
static float g_lum = 0;
static IDirect3DSurface9* g_lightS = 0;
static UINT g_lightLate = 0, g_lightMid = 0;
static const float* SceneLight(IDirect3DDevice9* d);
static bool g_roofShader = false, g_roofTrim = false;
static std::unordered_map<void*, char> g_roofVS;
// the game's own program for roofs (1) and for the boards along their edges (2), known by what it consists of
static int RoofShader(IDirect3DVertexShader9* s) {
    if (!s) return 0;
    auto i = g_roofVS.find(s);
    if (i != g_roofVS.end()) return i->second;
    char& r = g_roofVS[s];
    r = 0;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || (n != 1192 && n != 904 && n != 244)) return 0;
    std::vector<BYTE> b(n);
    if (FAILED(s->GetFunction(b.data(), &n))) return 0;
    const uint32_t h = HashB(b.data(), n);
    r = h == 0x580de6eeu ? 1 : h == 0x9f288b30u ? 2 : h == 0x382d0418u ? 3 : 0;
    if (r == 1) Log("the roofs' shader is known");
    return r;
}
static void HurtSave(FILE* f) {
    for (auto& h : g_hurts) {
        fprintf(f, "roof %.2f %.2f %.3f %.3f %.3f %d ", h.x, h.z, h.amount, h.seed, h.low, h.have);
        for (BYTE b : h.sig) fprintf(f, "%02x", b);
        fprintf(f, "\r\n");
        for (auto& b : h.blows) {
            fprintf(f, "blow %.3f %.3f %.5f %.5f %.3f %.3f", b.x, b.z, b.dx, b.dz, b.H, b.A);
            for (auto& q : b.p) fprintf(f, " %.3f %.3f %.3f %.3f", q[0], q[1], q[2], q[3]);
            fprintf(f, "\r\n");
        }
    }
}
static void HurtLoad(const char* l) {
    Hurt h = {};
    char s[120] = "";
    if (sscanf(l, "roof %f %f %f %f %f %d %100s", &h.x, &h.z, &h.amount, &h.seed, &h.low, &h.have, s) == 7 && strlen(s) == 96) {
        for (int i = 0; i < 48; i++) {
            unsigned v = 0;
            sscanf(s + i * 2, "%2x", &v);
            h.sig[i] = (BYTE)v;
        }
        if (g_hurts.size() < 40) g_hurts.push_back(h);
        return;
    }
    Blow b = {};
    if (!g_hurts.empty() &&
        sscanf(l, "blow %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &b.x, &b.z, &b.dx, &b.dz, &b.H, &b.A, &b.p[0][0], &b.p[0][1], &b.p[0][2], &b.p[0][3],
               &b.p[1][0], &b.p[1][1], &b.p[1][2], &b.p[1][3]) == 14 &&
        g_hurts.back().blows.size() < 24)
        g_hurts.back().blows.push_back(b);
}
struct RoofMesh {
    IDirect3DVertexBuffer9* src;
    UINT of, base, start, n;
    uint32_t sum;
    IDirect3DVertexBuffer9* vb;
    std::vector<RoofV> v;
    float lo[3], hi[3];
    UINT checked, used;
    float lx, lz;
};
struct RoofPiece {
    int mesh, hurt;
    float c[16];
    IDirect3DBaseTexture9* tex;
    IDirect3DSurface9 *rt, *ds;
    D3DVIEWPORT9 vp;
    IDirect3DVertexShader9* vs;
    IDirect3DVertexDeclaration9* decl;
    IDirect3DVertexBuffer9* vb;
    IDirect3DIndexBuffer9* ib;
    UINT of, st, mi, nv, start, n;
    INT base;
    DWORD bias[2];
};
struct RoofGl {
    std::vector<RoofMesh> m;
    std::vector<RoofPiece> now;
    IDirect3DVertexShader9 *vs = 0, *svs = 0;
    IDirect3DPixelShader9 *ps = 0, *sps = 0;
    IDirect3DVertexDeclaration9 *decl = 0, *sdecl = 0;
    IDirect3DVertexBuffer9* quad = 0;
    bool bad = false;
    IDirect3DTexture9* pic = 0;
    IDirect3DSurface9 *picS = 0, *sig = 0, *sys = 0;
    UINT w = 0, h = 0;
    D3DFORMAT f = D3DFMT_UNKNOWN;
    UINT asked = 0;
    int askedFor = -1;
    bool drawn = false;
};
static RoofGl g_rf;
static void RoofDrop() {
    for (auto& p : g_rf.now) {
        Rel(p.tex);
        Rel(p.rt);
        Rel(p.ds);
        Rel(p.vs);
        Rel(p.decl);
        Rel(p.vb);
        Rel(p.ib);
    }
    g_rf.now.clear();
}
static void RoofLost() {
    RoofDrop();
    auto& r = g_rf;
    Rel(r.picS);
    Rel(r.pic);
    Rel(r.sig);
    Rel(g_lightS);
    r.w = 0;
    r.askedFor = -1;
}
static uint32_t RoofSum(const BYTE* p, size_t n) {
    uint32_t h = 2166136261u;
    const size_t st = std::max<size_t>(4, (n / 160) & ~(size_t)3);
    for (size_t i = 0; i + 4 <= n; i += st) h = (h ^ *(const uint32_t*)(p + i)) * 16777619u;
    return h;
}
static int RoofMeshOf(IDirect3DDevice9* d, INT base, UINT start, UINT n) {
    auto& r = g_rf;
    IDirect3DVertexBuffer9* b = 0;
    IDirect3DIndexBuffer9* x = 0;
    UINT of = 0, st = 0;
    int got = -1;
    d->GetStreamSource(0, &b, &of, &st);
    d->GetIndices(&x);
    if (b && x && st == 20 && base >= 0 && n < 40000) {
        const UINT now = WindNo();
        for (size_t i = 0; i < r.m.size(); i++)
            if (r.m[i].src == b && r.m[i].of == of && r.m[i].base == (UINT)base && r.m[i].start == start && r.m[i].n == n) got = (int)i;
        if (got < 0 || now - r.m[got].checked > 20) {
            D3DVERTEXBUFFER_DESC vd;
            D3DINDEXBUFFER_DESC id;
            void *p = 0, *q = 0;
            b->GetDesc(&vd);
            x->GetDesc(&id);
            const UINT from = of + base * 20;
            if (from < vd.Size && id.Format == D3DFMT_INDEX16 && (start + n * 3) * 2 <= id.Size &&
                !(vd.Usage & D3DUSAGE_WRITEONLY && vd.Pool == D3DPOOL_DEFAULT) && SUCCEEDED(b->Lock(from, 0, &p, D3DLOCK_READONLY))) {
                const size_t len = std::min<size_t>(vd.Size - from, 65536 * 20) / 20 * 20;
                const uint32_t sum = RoofSum((BYTE*)p, len);
                if (got >= 0 && r.m[got].sum == sum) r.m[got].checked = now;
                else {
                    RoofMesh M = {};
                    if (got < 0) {
                        if (r.m.size() > 1200) {
                            for (auto& o : r.m) Rel(o.vb);
                            r.m.clear();
                        }
                        r.m.push_back(M);
                        got = (int)r.m.size() - 1;
                    } else
                        Rel(r.m[got].vb);
                    auto& o = r.m[got];
                    o.src = b;
                    o.of = of;
                    o.base = base;
                    o.start = start;
                    o.n = n;
                    o.sum = sum;
                    o.checked = now;
                    o.v.clear();
                    if (SUCCEEDED(x->Lock(0, 0, &q, D3DLOCK_READONLY))) {
                        RoofBuild((BYTE*)p, len / 20, (WORD*)q + start, n, o.v);
                        x->Unlock();
                    }
                    for (int k = 0; k < 3; k++) {
                        o.lo[k] = 1e9f;
                        o.hi[k] = -1e9f;
                    }
                    for (auto& e : o.v)
                        for (int k = 0; k < 3; k++) {
                            o.lo[k] = std::min(o.lo[k], (&e.x)[k]);
                            o.hi[k] = std::max(o.hi[k], (&e.x)[k]);
                        }
                    if (!o.v.empty() &&
                        SUCCEEDED(d->CreateVertexBuffer((UINT)(o.v.size() * sizeof(RoofV)), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &o.vb, 0))) {
                        void* w;
                        if (SUCCEEDED(o.vb->Lock(0, 0, &w, 0))) {
                            memcpy(w, o.v.data(), o.v.size() * sizeof(RoofV));
                            o.vb->Unlock();
                        } else
                            Rel(o.vb);
                    }
                }
                b->Unlock();
            } else
                got = -1;
        }
        if (got >= 0) r.m[got].used = now;
    }
    Rel(b);
    Rel(x);
    return got;
}
// every house whose roof has been drawn: the tornado needs to know them also while the camera looks elsewhere
struct TownRoof {
    float x, z;
    UINT seen;
};
static std::vector<TownRoof> g_roofLots;
static void RoofLot(IDirect3DDevice9* d) {
    float W[12];
    if (FAILED(d->GetVertexShaderConstantF(8, W, 3))) return;
    for (auto& t : g_roofLots)
        if (fabsf(t.x - W[3]) < .6f && fabsf(t.z - W[11]) < .6f) {
            t.seen = WindNo();
            return;
        }
    if (g_roofLots.size() >= 64) g_roofLots.erase(g_roofLots.begin());
    g_roofLots.push_back({W[3], W[11], WindNo()});
}
// a piece of roof has just been drawn
static void RoofSeen(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, UINT start, UINT n) {
    const bool may = g_stormRaw > .3f && g_houseHits > 0;
    if ((g_hurts.empty() && !may) || g_rf.bad) return;
    float c[48];
    if (FAILED(d->GetVertexShaderConstantF(0, c, 12))) return;
    const float* W = c + 32;
    int at = -1;
    for (size_t i = 0; i < g_hurts.size(); i++)
        if (fabsf(g_hurts[i].x - W[3]) < .6f && fabsf(g_hurts[i].z - W[11]) < .6f) at = (int)i;
    if (at < 0 && may)
        for (auto& h : g_homes)
            if (fabsf(h.x - W[3]) < .6f && fabsf(h.z - W[11]) < .6f) at = -2;
    if (at == -1 || g_rf.now.size() > 600) return;
    D3DSURFACE_DESC s;
    if (!MainPicture(d, s)) return;
    const int m = RoofMeshOf(d, base, start, n);
    if (m < 0 || g_rf.m[m].v.empty() || !g_rf.m[m].vb) return;
    g_rf.m[m].lx = W[3];
    g_rf.m[m].lz = W[11];
    if (at < 0) return;
    RoofPiece p = {};
    p.mesh = m;
    p.hurt = at;
    memcpy(p.c, c + 16, 64);
    {
        auto& h = g_hurts[at];
        h.wx = WINDX * W[0] + WINDZ * W[8];
        h.wz = WINDX * W[2] + WINDZ * W[10];
    }
    d->GetTexture(2, &p.tex);
    d->GetRenderTarget(0, &p.rt);
    d->GetDepthStencilSurface(&p.ds);
    d->GetViewport(&p.vp);
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetVertexShader(&p.vs);
    d->GetVertexDeclaration(&p.decl);
    d->GetStreamSource(0, &p.vb, &p.of, &p.st);
    d->GetIndices(&p.ib);
    p.mi = mi;
    p.nv = nv;
    p.start = start;
    p.n = n;
    p.base = base;
    d->GetRenderState(D3DRS_DEPTHBIAS, &p.bias[0]);
    d->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &p.bias[1]);
    g_rf.now.push_back(p);
}
static bool RoofMake(IDirect3DDevice9* d, const D3DSURFACE_DESC& s) {
    auto& r = g_rf;
    if (r.bad) return false;
    auto fail = [&](const char* w) {
        r.bad = true;
        Log("roof damage cannot be shown: %s", w);
        return false;
    };
    if (!r.ps) {
        const D3DVERTEXELEMENT9 e[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                       {0, 12, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0},
                                       {0, 24, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_TEXCOORD, 0},
                                       D3DDECL_END()},
                                q[] = {{0, 0, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
        if (FAILED(d->CreateVertexShader(S_RoofVS, &r.vs)) || FAILED(d->CreateVertexShader(S_SigVS, &r.svs)) || FAILED(d->CreatePixelShader(S_SigPS, &r.sps)) ||
            FAILED(d->CreatePixelShader(S_RoofPS, &r.ps)))
            return fail("shaders");
        if (FAILED(d->CreateVertexDeclaration(e, &r.decl)) || FAILED(d->CreateVertexDeclaration(q, &r.sdecl))) return fail("layout");
        const float v[16] = {-1, 1, 0, 0, 1, 1, 1, 0, -1, -1, 0, 1, 1, -1, 1, 1};
        void* w;
        if (FAILED(d->CreateVertexBuffer(64, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &r.quad, 0)) || FAILED(r.quad->Lock(0, 0, &w, 0))) return fail("room");
        memcpy(w, v, 64);
        r.quad->Unlock();
    }
    if (!r.pic || r.w != s.Width || r.h != s.Height || r.f != s.Format) {
        Rel(r.picS);
        Rel(r.pic);
        if (FAILED(d->CreateTexture(s.Width, s.Height, 1, D3DUSAGE_RENDERTARGET, s.Format, D3DPOOL_DEFAULT, &r.pic, 0)) ||
            FAILED(r.pic->GetSurfaceLevel(0, &r.picS))) {
            Rel(r.pic);
            return false;
        }
        r.w = s.Width;
        r.h = s.Height;
        r.f = s.Format;
    }
    return true;
}
// how far from a tree the roof begins on the way it would fall; 0: no roof there that it would strike well
static float RoofReach(const LotHere& l, float x, float z, float w, float H) {
    std::vector<const std::vector<RoofV>*> all;
    const UINT now = WindNo();
    for (auto& m : g_rf.m)
        if (m.used && now - m.used < 200 && fabsf(m.lx - l.W[3]) < .6f && fabsf(m.lz - l.W[11]) < .6f) all.push_back(&m.v);
    if (all.empty()) return 0;
    const float dx = x - l.W[3], dz = z - l.W[11], cx = cosf(w), cz = sinf(w), u = dx * l.W[0] + dz * l.W[8], v = dx * l.W[2] + dz * l.W[10],
                du = cx * l.W[0] + cz * l.W[8], dv = cx * l.W[2] + cz * l.W[10];
    for (float A = 1; A < H * .8f; A += .5f)
        if (RoofOver(all, u + du * A, v + dv * A) > 1.6f) return A >= 2 && RoofOver(all, u + du * (A + 1.5f), v + dv * (A + 1.5f)) > 1.6f ? A : 0;
    return 0;
}
#include "tiles.h"
// the covering, looked at now and then: another one means that the roof was done anew
static void RoofCover(IDirect3DDevice9* d, State& k) {
    auto& r = g_rf;
    const UINT now = WindNo();
    static UINT looked = 0;
    if (r.askedFor >= 0) {
        if (now - r.asked < 6) return;
        const int i = r.askedFor;
        r.askedFor = -1;
        D3DLOCKED_RECT q;
        if (i >= (int)g_hurts.size() || FAILED(r.sys->LockRect(&q, 0, D3DLOCK_READONLY))) return;
        BYTE s[48];
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++) memcpy(s + (y * 4 + x) * 3, (BYTE*)q.pBits + y * q.Pitch + x * 4, 3);
        r.sys->UnlockRect();
        auto far_ = [](const BYTE* a, const BYTE* b) {
            int n = 0;
            for (int i = 0; i < 48; i++) n += abs(a[i] - b[i]);
            return n;
        };
        auto& h = g_hurts[i];
        h.same = far_(s, h.last) < 48 ? h.same + 1 : 0;
        memcpy(h.last, s, 48);
        if (h.same < 2) return;
        if (!h.have) {
            memcpy(h.sig, s, 48);
            h.have = 1;
            DownSave();
            return;
        }
        if (far_(s, h.sig) < 48 * 4) {
            h.other = 0;
            return;
        }
        bool built = g_gridAt && GetTickCount() - g_gridAt < 300000;
        if (++h.other >= (built ? 2 : 25)) {
            Log("the roof has a new covering: its damage is mended");
            g_hurts.erase(g_hurts.begin() + i);
            RoofDrop();
            DownSave();
        }
        return;
    }
    if (now - looked < 20) return;
    looked = now;
    std::unordered_map<IDirect3DBaseTexture9*, UINT> n;
    IDirect3DBaseTexture9* best = 0;
    for (auto& p : r.now)
        if (p.tex && p.hurt == r.now[0].hurt) {
            auto& e = n[p.tex];
            e += r.m[p.mesh].n;
            if (!best || e > n[best]) best = p.tex;
        }
    if (!best || best->GetType() != D3DRTYPE_TEXTURE) return;
    if ((!r.sig && FAILED(d->CreateRenderTarget(4, 4, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &r.sig, 0))) ||
        (!r.sys && FAILED(d->CreateOffscreenPlainSurface(4, 4, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &r.sys, 0))))
        return;
    D3DSURFACE_DESC t;
    ((IDirect3DTexture9*)best)->GetLevelDesc(0, &t);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    d->SetDepthStencilSurface(0);
    if (FAILED(d->SetRenderTarget(0, r.sig))) return;
    k.R(D3DRS_ZENABLE, 0);
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    k.Plain(0, 2);
    k.S(0, D3DSAMP_MIPFILTER, 1);
    d->SetTexture(0, best);
    const float w[4] = {std::max(0.f, log2f(t.Width / 16.f)), 0, 0, 0};
    d->SetPixelShaderConstantF(5, w, 1);
    o_svs2(d, r.svs);
    d->SetPixelShader(r.sps);
    d->SetVertexDeclaration(r.sdecl);
    d->SetStreamSource(0, r.quad, 0, 16);
    o_dp2(d, D3DPT_TRIANGLESTRIP, 0, 2);
    if (SUCCEEDED(d->GetRenderTargetData(r.sig, r.sys))) {
        r.asked = now;
        r.askedFor = r.now[0].hurt;
    }
}
// once the roofs are all there
static void RoofFlush(IDirect3DDevice9* d) {
    auto& r = g_rf;
    if (r.now.empty()) return;
    auto& P0 = r.now[0];
    D3DSURFACE_DESC s;
    P0.rt->GetDesc(&s);
    if (!RoofMake(d, s)) {
        RoofDrop();
        return;
    }
    { // the whole shape seen: where did the trunk strike?
        for (size_t i = 0; i < g_hurts.size(); i++) {
            auto& h = g_hurts[i];
            UINT sum = 1;
            std::vector<const std::vector<RoofV>*> all;
            for (auto& p : r.now)
                if (p.hurt == (int)i) {
                    sum = sum * 31 + r.m[p.mesh].sum;
                    all.push_back(&r.m[p.mesh].v);
                }
            if (all.empty()) continue;
            IDirect3DBaseTexture9* tex = 0;
            for (auto& p : r.now)
                if (p.hurt == (int)i && !tex) tex = p.tex;
            if (sum == h.shape) {
                TilesTear(h, 0, tex);
                continue;
            }
            h.shape = sum;
            bool any = false;
            for (auto& b : h.blows)
                if (RoofSolve(all, b, h.low)) {
                    any = true;
                    Log("the trunk meets the roof %.1f m from the tree; the hole is at %.1f %.1f %.1f in the lot", b.A, b.p[0][0], b.p[0][1], b.p[0][2]);
                }
            if (any) DownSave();
            TilesTear(h, &all, tex);
        }
    }
    State k(d);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    d->SetRenderTarget(0, P0.rt);
    d->SetDepthStencilSurface(P0.ds);
    d->SetViewport(&P0.vp);
    if (FAILED(d->StretchRect(P0.rt, 0, r.picS, 0, D3DTEXF_NONE))) {
        RoofDrop();
        return;
    }
    if (WindNo() - g_lightLate > 90 && WindNo() - g_lightMid > 90)
        SceneLight(d); // no rain, nothing of ours at the end of the picture: what there is by now will do
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_FILLMODE, 3);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_SRGBWRITEENABLE, 0);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_CLIPPLANEENABLE, 0);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    const bool sten = HasStencil(P0.ds);
    if (sten) { // only where the roof itself is to be seen: the game may hide it, whole or in part, in its own way.  Its own geometry is laid over once more,
                // and only what matches to the last digit is marked
        k.R(D3DRS_COLORWRITEENABLE, 0);
        k.R(D3DRS_ZFUNC, D3DCMP_EQUAL);
        k.R(D3DRS_ALPHABLENDENABLE, 0);
        k.R(D3DRS_TWOSIDEDSTENCILMODE, 0);
        k.R(D3DRS_STENCILENABLE, 1);
        k.R(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILREF, 0x80);
        k.R(D3DRS_STENCILMASK, 0x80);
        k.R(D3DRS_STENCILWRITEMASK, 0x80);
        k.R(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        k.R(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
        k.R(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
        d->SetPixelShader(r.sps);
        d->SetTexture(0, 0);
        d->SetStreamSourceFreq(0, 1);
        d->SetStreamSourceFreq(1, 1);
        auto lay = [&] {
            for (auto& p : r.now) {
                o_svs2(d, p.vs);
                d->SetVertexDeclaration(p.decl);
                d->SetVertexShaderConstantF(4, p.c, 4);
                d->SetStreamSource(0, p.vb, p.of, p.st);
                d->SetIndices(p.ib);
                k.R(D3DRS_DEPTHBIAS, p.bias[0]);
                k.R(D3DRS_SLOPESCALEDEPTHBIAS, p.bias[1]);
                o_dip2(d, D3DPT_TRIANGLELIST, p.base, p.mi, p.nv, p.start, p.n);
            }
        };
        lay();
        k.R(D3DRS_COLORWRITEENABLE, 7);
        k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        k.R(D3DRS_ALPHABLENDENABLE, 1);
        k.R(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
        k.R(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    }
    {
        const float z = -.00001f, q = -1.f;
        k.R(D3DRS_DEPTHBIAS, *(DWORD*)&z);
        k.R(D3DRS_SLOPESCALEDEPTHBIAS, *(DWORD*)&q);
    }
    k.Plain(0, 2);
    k.S(0, D3DSAMP_MIPFILTER, 2);
    k.S(0, D3DSAMP_ADDRESSU, 1);
    k.S(0, D3DSAMP_ADDRESSV, 1);
    k.Plain(1, 2);
    k.Plain(2, 2);
    k.S(2, D3DSAMP_MIPFILTER, 2);
    k.S(2, D3DSAMP_ADDRESSU, 1);
    k.S(2, D3DSAMP_ADDRESSV, 1);
    d->SetTexture(1, r.pic);
    BranchMake(d);
    d->SetTexture(2, g_br.soil);
    o_svs2(d, r.vs);
    d->SetPixelShader(r.ps);
    d->SetVertexDeclaration(r.decl);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    UINT n = 0;
    const DWORD now = GetTickCount();
    for (auto& p : r.now) {
        auto& h = g_hurts[p.hurt];
        auto& m = r.m[p.mesh];
        float q[28] = {};
        float e[3] = {};
        Solve3(p.c, p.c + 4, p.c + 12, e);
        const float born = h.born ? std::min(1.f, (now - h.born) / 160.f) : 1;
        { // the two blows that lie nearest to this piece
            struct N {
                float d;
                const Blow* b;
                int i;
            };
            N best[2] = {{1e9f, 0, 0}, {1e9f, 0, 0}};
            for (auto& b : h.blows)
                for (int i = 0; i < 2; i++)
                    if (b.p[i][3] > 0) {
                        float D = 0;
                        for (int c = 0; c < 3; c += 2) {
                            const float x = b.p[i][c], o = std::max(0.f, std::max(m.lo[c] - x, x - m.hi[c]));
                            D += o * o;
                        }
                        D = sqrtf(D) - b.p[i][3] * 2;
                        if (D < best[0].d) {
                            best[1] = best[0];
                            best[0] = {D, &b, i};
                        } else if (D < best[1].d)
                            best[1] = {D, &b, i};
                    }
            for (int j = 0; j < 2; j++)
                if (best[j].b) {
                    memcpy(q + j * 4, best[j].b->p[best[j].i], 16);
                    q[8 + j * 4] = best[j].b->dx;
                    q[9 + j * 4] = best[j].b->dz;
                }
        }
        q[16] = e[0];
        q[17] = e[1];
        q[18] = e[2];
        q[19] = h.amount;
        q[20] = 1.f / s.Width;
        q[21] = 1.f / s.Height;
        q[22] = h.seed;
        q[23] = std::min(1.f, g_rain);
        q[26] = born;
        q[27] = g_lum * 3.6f;
        d->SetPixelShaderConstantF(0, q, 7);
        d->SetVertexShaderConstantF(0, p.c, 4);
        d->SetTexture(0, p.tex);
        d->SetStreamSource(0, m.vb, 0, sizeof(RoofV));
        o_dp2(d, D3DPT_TRIANGLELIST, 0, (UINT)m.v.size() / 3);
        n += (UINT)m.v.size() / 3;
    }
    if (sten) {
        k.R(D3DRS_COLORWRITEENABLE, 0);
        k.R(D3DRS_ALPHABLENDENABLE, 0);
        k.R(D3DRS_ZFUNC, D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
        k.R(D3DRS_DEPTHBIAS, 0);
        k.R(D3DRS_SLOPESCALEDEPTHBIAS, 0);
        d->SetPixelShader(r.sps);
        d->SetTexture(0, 0);
        for (auto& p : r.now) {
            o_svs2(d, p.vs);
            d->SetVertexDeclaration(p.decl);
            d->SetVertexShaderConstantF(4, p.c, 4);
            d->SetStreamSource(0, p.vb, p.of, p.st);
            d->SetIndices(p.ib);
            o_dip2(d, D3DPT_TRIANGLELIST, p.base, p.mi, p.nv, p.start, p.n);
        }
        k.R(D3DRS_STENCILENABLE, 0);
    }
    for (size_t i = 0; i < g_hurts.size(); i++)
        for (auto& p : r.now)
            if (p.hurt == (int)i) {
                float e[3] = {};
                Solve3(p.c, p.c + 4, p.c + 12, e);
                TilesDraw(d, k, g_hurts[i], p.c, e, (float)s.Width, (float)s.Height);
                break;
            }
    if (!r.drawn) {
        r.drawn = true;
        Log("roof damage painted on %u pieces of roof, %u triangles", (unsigned)r.now.size(), n);
    }
    RoofCover(d, k);
    RoofDrop();
}
