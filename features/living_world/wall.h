// Siding: a tornado tears strips of it off the outer walls.  The walls' own geometry is drawn over once more, with the places cut out by the game's own
// program, so nothing shows where the game hides a wall
#pragma once
struct Siding {
    float rgb[3] = {.3f, .3f, .3f};
    int state = 0;
    UINT asked = 0;
    float rows = 0, phase = 0, mean = .3f;
};
static std::unordered_map<void*, Siding> g_siding; // 0 new, 1 the colours are asked for, 2 the relief is asked for, 3 siding, 4 something else
struct WallTri {
    float c[3], n[3], lo, hi, y0, y1;
};
struct WallMesh {
    IDirect3DVertexBuffer9* vb;
    IDirect3DIndexBuffer9 *ib, *out;
    UINT of, mi, start, n, nOut, checked, used;
    INT base;
    uint32_t sum;
    bool wide;
    float lx, lz;
    std::vector<WallTri> t;
    std::vector<DWORD> ix;
};
struct WallPiece {
    int mesh, hurt;
    float c[64];
    IDirect3DBaseTexture9 *tex, *rel;
    IDirect3DSurface9 *rt, *ds;
    D3DVIEWPORT9 vp;
    IDirect3DVertexShader9* vs;
    IDirect3DVertexDeclaration9* decl;
    IDirect3DVertexBuffer9 *vb, *v1;
    UINT of, st, o1, s1, mi, nv;
    INT base;
    DWORD bias[2];
};
struct WallGl {
    std::vector<WallMesh> m;
    std::vector<WallPiece> now;
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9 *ps = 0, *cp = 0;
    IDirect3DSurface9 *rt = 0, *sys = 0;
    void* asked = 0;
    bool bad = false, said = false;
    bool fresh = false;
};
static WallGl g_wl;
static bool g_wallShader = false;
static std::unordered_map<void*, char> g_wallVS;
static bool WallShader(IDirect3DVertexShader9* s) {
    if (!s) return false;
    auto i = g_wallVS.find(s);
    if (i != g_wallVS.end()) return i->second != 0;
    char& r = g_wallVS[s];
    r = 0;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || n < 400 || n > 6000) return false;
    std::vector<DWORD> b(n / 4 + 1);
    if (FAILED(s->GetFunction(b.data(), &n))) return false;
    bool cut = false, pos = false;
    for (size_t k = 1; k + 4 < n / 4; k++) {
        cut |= b[k] == 0x0300000Bu && ((b[k + 2] == 0xA0E8000Cu && b[k + 3] == 0x90E80007u) || (b[k + 3] == 0xA0E8000Cu && b[k + 2] == 0x90E80007u));
        pos |= b[k] == 0x03000009u && (b[k + 3] == 0xA0E40007u || b[k + 2] == 0xA0E40007u);
    }
    r = cut && pos;
    if (r) {
        static int said = 0;
        if (said++ < 4) Log("a program for walls is known: %08x", (unsigned)HashB((BYTE*)b.data(), n));
    }
    return r != 0;
}
static void WallDrop() {
    for (auto& p : g_wl.now) {
        Rel(p.tex);
        Rel(p.rel);
        Rel(p.rt);
        Rel(p.ds);
        Rel(p.vs);
        Rel(p.decl);
        Rel(p.vb);
        Rel(p.v1);
    }
    g_wl.now.clear();
}
static void WallLost() {
    WallDrop();
    Rel(g_wl.rt);
    g_wl.asked = 0;
    for (auto& s : g_siding)
        if (s.second.state == 1 || s.second.state == 2) s.second.state = 0;
}
static void WallClear() {
    for (auto& m : g_wl.m) Rel(m.out);
    g_wl.m.clear();
}
// is there a pattern of courses, one above the other, that looks the same all the way along?
static bool SidingRead(const BYTE* p, int pitch, Siding& s, const char* what) {
    const int W = 256, H = 512;
    static float a[512], b[512];
    double in = 0, mean = 0, vert = 0, hori = 0;
    static float l[512][256];
    for (int y = 0; y < H; y++) {
        double m = 0;
        for (int x = 0; x < W; x++) {
            const BYTE* q = p + y * pitch + x * 4;
            l[y][x] = (q[2] * .3f + q[1] * .59f + q[0] * .11f) / 255;
            m += l[y][x];
        }
        a[y] = (float)(m / W);
        mean += m / W / H;
        double v = 0;
        for (int x = 0; x < W; x++) v += (l[y][x] - a[y]) * (l[y][x] - a[y]);
        in += v / W / H;
    }
    for (int y = 1; y < H; y++)
        for (int x = 1; x < W; x++) {
            vert += fabsf(l[y][x] - l[y - 1][x]);
            hori += fabsf(l[y][x] - l[y][x - 1]);
        }
    double across = 0;
    for (int y = 0; y < H; y++) {
        float m = 0;
        int n = 0;
        for (int k = -48; k <= 48; k++)
            if (y + k >= 0 && y + k < H) {
                m += a[y + k];
                n++;
            }
        b[y] = a[y] - m / n;
        across += b[y] * b[y] / H;
    }
    // the step from one course to the next, and how well the courses repeat (the lowest and the highest part may be a skirting or a ledge)
    float best = 0;
    int per = 0;
    for (int k = 9; k <= 96; k++) {
        double u = 0, v = 0, w = 0;
        for (int y = 40; y + k < H - 40; y++) {
            u += b[y] * b[y + k];
            v += b[y] * b[y];
            w += b[y + k] * b[y + k];
        }
        const float c = (float)(u / sqrt(v * w + 1e-12));
        if (c > best + .04f) {
            best = c;
            per = k;
        }
    }
    if (per)
        for (int q = 4; q > 1; q--) {
            const int z = per / q;
            if (z < 13) continue;
            float c1 = 0;
            int at = 0;
            for (int k = z - 1; k <= z + 2; k++) {
                double u = 0, v = 0, w = 0;
                for (int y = 40; y + k < H - 40; y++) {
                    u += b[y] * b[y + k];
                    v += b[y] * b[y];
                    w += b[y + k] * b[y + k];
                }
                const float c = (float)(u / sqrt(v * w + 1e-12));
                if (c > c1) {
                    c1 = c;
                    at = k;
                }
            }
            if (c1 > best * .62f) {
                per = at;
                break;
            }
        } // not two courses at once
    // upright joints, as between bricks: what differs along a row and is still there a few rows further down (in a relief it lies in the fourth channel)
    double joint = 0;
    static float al[512][256];
    const bool relief = strcmp(what, "colours") != 0;
    if (relief)
        for (int y = 0; y < H; y++) {
            float m = 0;
            for (int x = 0; x < W; x++) {
                al[y][x] = p[y * pitch + x * 4 + 3] / 255.f;
                m += al[y][x] / W;
            }
            for (int x = 0; x < W; x++) al[y][x] -= m;
        }
    for (int y = 40; y < H - 46; y++)
        for (int x = 0; x < W; x++) {
            joint += (l[y][x] - a[y]) * (l[y + 5][x] - a[y + 5]);
            if (relief) joint += al[y][x] * al[y + 5][x];
        }
    joint /= (H - 86.) * W;
    const float bond = (float)(joint / (across + 1e-9));
    const float share = (float)(across / (across + in + 1e-9)), depth = (float)sqrt(across), slant = (float)(vert / (hori + 1e-6));
    const bool ok = per >= 13 && best > .42f && share > .40f && bond < .30f && depth > .0045f && slant > 1.5f;
    if (ok) { // finer than a whole row: the courses counted over the whole height; they begin where it is darkest
        float top = 0, fine = (float)per;
        for (float k = per - 1.5f; k <= per + 1.5f; k += .05f) {
            double cs = 0, sn = 0;
            for (int y = 40; y < H - 40; y++) {
                const double w = 6.283185307 * y / k;
                cs += b[y] * cos(w);
                sn += b[y] * sin(w);
            }
            const float e = (float)(cs * cs + sn * sn);
            if (e > top) {
                top = e;
                fine = k;
            }
        }
        if (top <= 0) fine = (float)per;
        float low = 1e9f;
        int at = 0;
        for (int o = 0; o < per; o++) {
            double u = 0;
            int n = 0;
            for (float y = (float)o + 40; y < H - 40; y += fine) {
                u += b[(int)y];
                n++;
            }
            if (n && u / n < low) {
                low = (float)(u / n);
                at = o + 40;
            }
        }
        s.rows = H / fine;
        s.phase = fmodf((float)at, fine) / fine;
    }
    Log("a wall covering (%s): %s; courses of %d in 512, repeat %.2f, alike along %.2f, joints %.2f, depth %.4f, slant %.1f, light %.2f", what,
        ok ? "siding" : "no siding", per, best, share, bond, depth, slant, mean);
    if (!strcmp(what, "colours")) s.mean = std::max(.05f, (float)mean);
    return ok;
}
static void SidingAsk(IDirect3DDevice9* d, State& k, const WallPiece& p) {
    auto& g = g_wl;
    const UINT now = WindNo();
    if (g.asked) {
        auto i = g_siding.find(g.asked);
        if (i == g_siding.end()) {
            g.asked = 0;
            return;
        }
        auto& s = i->second;
        if (now - s.asked < 4) return;
        g.asked = 0;
        D3DLOCKED_RECT q;
        if (FAILED(g.sys->LockRect(&q, 0, D3DLOCK_READONLY))) return;
        if (s.state == 1) {
            double m[3] = {};
            for (int y = 0; y < 512; y += 4)
                for (int x = 0; x < 256; x += 4)
                    for (int c = 0; c < 3; c++) m[c] += ((BYTE*)q.pBits)[y * q.Pitch + x * 4 + 2 - c];
            for (int c = 0; c < 3; c++) s.rgb[c] = (float)(m[c] / (255. * 128 * 64));
        }
        const bool ok = SidingRead((BYTE*)q.pBits, q.Pitch, s, s.state == 1 ? "colours" : "relief");
        g.sys->UnlockRect();
        s.state = ok ? 3 : s.state == 1 ? -1 : 4;
        return;
    }
    auto& s = g_siding[p.tex];
    if (s.state != 0 && s.state != -1) return;
    IDirect3DBaseTexture9* t = s.state ? p.rel : p.tex;
    if (!t) {
        s.state = 4;
        return;
    }
    if ((!g.rt && FAILED(d->CreateRenderTarget(256, 512, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g.rt, 0))) ||
        (!g.sys && FAILED(d->CreateOffscreenPlainSurface(256, 512, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g.sys, 0))))
        return;
    if (!g_rf.svs) return;
    D3DSURFACE_DESC e;
    ((IDirect3DTexture9*)t)->GetLevelDesc(0, &e);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    d->SetDepthStencilSurface(0);
    if (FAILED(d->SetRenderTarget(0, g.rt))) return;
    k.R(D3DRS_ZENABLE, 0);
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 15);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    k.Plain(0, 2);
    k.S(0, D3DSAMP_MIPFILTER, 1);
    d->SetTexture(0, t);
    const float w[4] = {std::max(0.f, log2f(e.Width / 256.f)), 0, 0, 0};
    d->SetPixelShaderConstantF(5, w, 1);
    o_svs2(d, g_rf.svs);
    d->SetPixelShader(g.cp);
    d->SetVertexDeclaration(g_rf.sdecl);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSource(0, g_rf.quad, 0, 16);
    o_dp2(d, D3DPT_TRIANGLESTRIP, 0, 2);
    if (SUCCEEDED(d->GetRenderTargetData(g.rt, g.sys))) {
        s.state = s.state ? 2 : 1;
        s.asked = now;
        g.asked = p.tex;
    }
}
static int WallMeshOf(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, UINT start, UINT n, const float* W) {
    auto& g = g_wl;
    IDirect3DVertexBuffer9* b = 0;
    IDirect3DIndexBuffer9* x = 0;
    UINT of = 0, st = 0;
    int got = -1;
    d->GetStreamSource(0, &b, &of, &st);
    d->GetIndices(&x);
    if (b && x && st == 44 && base >= 0 && n < 30000) {
        const UINT now = WindNo();
        for (size_t i = 0; i < g.m.size(); i++) {
            auto& m = g.m[i];
            if (m.vb == b && m.of == of && m.base == base && m.mi == mi && m.start == start && m.n == n && m.ib == x) got = (int)i;
        }
        if (got < 0 || now - g.m[got].checked > 40) {
            D3DVERTEXBUFFER_DESC vd;
            D3DINDEXBUFFER_DESC id;
            b->GetDesc(&vd);
            x->GetDesc(&id);
            const bool wide = id.Format == D3DFMT_INDEX32;
            const UINT iz = wide ? 4 : 2;
            const size_t from = (size_t)of + (size_t)(base + (INT)mi) * 44;
            void *p = 0, *q = 0;
            if (from + (size_t)nv * 44 <= vd.Size && (start + n * 3) * iz <= id.Size && !(vd.Usage & D3DUSAGE_WRITEONLY && vd.Pool == D3DPOOL_DEFAULT) &&
                SUCCEEDED(b->Lock((UINT)from, nv * 44, &p, D3DLOCK_READONLY))) {
                const uint32_t sum = RoofSum((BYTE*)p, nv * 44);
                if (got >= 0 && g.m[got].sum == sum) g.m[got].checked = now;
                else if (SUCCEEDED(x->Lock(0, 0, &q, D3DLOCK_READONLY))) {
                    if (got < 0) {
                        if (g.m.size() > 500) WallClear();
                        g.m.push_back({});
                        got = (int)g.m.size() - 1;
                    } else
                        Rel(g.m[got].out);
                    auto& m = g.m[got];
                    m.vb = b;
                    m.ib = x;
                    m.of = of;
                    m.base = base;
                    m.mi = mi;
                    m.start = start;
                    m.n = n;
                    m.sum = sum;
                    m.wide = wide;
                    m.checked = now;
                    m.t.clear();
                    m.ix.clear();
                    m.nOut = 0;
                    g.fresh = true;
                    for (UINT i = 0; i < n; i++) {
                        float v[3][3];
                        DWORD e[3];
                        bool ok = true;
                        for (int j = 0; j < 3 && ok; j++) {
                            e[j] = wide ? ((DWORD*)q)[start + i * 3 + j] : ((WORD*)q)[start + i * 3 + j];
                            if (e[j] < mi || e[j] >= mi + nv) {
                                ok = false;
                                break;
                            }
                            const short* h = (short*)((BYTE*)p + (e[j] - mi) * 44);
                            for (int c = 0; c < 3; c++) v[j][c] = h[c] / 256.f;
                        }
                        if (!ok) continue;
                        const BYTE* nb = (BYTE*)p + (e[0] - mi) * 44 + 40;
                        WallTri t = {};
                        float w[3] = {nb[2] / 127.5f - 1, nb[1] / 127.5f - 1, nb[0] / 127.5f - 1};
                        const float hl = sqrtf(w[0] * w[0] + w[2] * w[2]);
                        if (fabsf(w[1]) > .4f || hl < .5f) continue;
                        t.n[0] = w[0] / hl;
                        t.n[2] = w[2] / hl;
                        t.lo = t.y0 = 1e9f;
                        t.hi = t.y1 = -1e9f;
                        for (int j = 0; j < 3; j++) {
                            for (int c = 0; c < 3; c++) t.c[c] += v[j][c] / 3;
                            const float a = v[j][0] * t.n[2] - v[j][2] * t.n[0];
                            t.lo = std::min(t.lo, a);
                            t.hi = std::max(t.hi, a);
                            t.y0 = std::min(t.y0, v[j][1]);
                            t.y1 = std::max(t.y1, v[j][1]);
                        }
                        m.t.push_back(t);
                        for (DWORD z : e) m.ix.push_back(z);
                    }
                    x->Unlock();
                }
                b->Unlock();
            } else
                got = -1;
        }
        if (got >= 0) {
            g.m[got].used = now;
            g.m[got].lx = W[3];
            g.m[got].lz = W[11];
        }
    }
    Rel(b);
    Rel(x);
    return got;
}
// the faces that look out of the house: no other wall looks back at them
static void WallOuter(IDirect3DDevice9* d, float lx, float lz) {
    auto& g = g_wl;
    std::vector<const WallTri*> all;
    const UINT now = WindNo();
    for (auto& m : g.m)
        if (fabsf(m.lx - lx) < .6f && fabsf(m.lz - lz) < .6f && now - m.used < 400)
            for (auto& t : m.t) all.push_back(&t);
    if (all.size() > 9000) return;
    UINT outer = 0;
    for (auto& m : g.m)
        if (fabsf(m.lx - lx) < .6f && fabsf(m.lz - lz) < .6f) {
            std::vector<DWORD> o;
            for (size_t i = 0; i < m.t.size(); i++) {
                const WallTri& t = m.t[i];
                bool in = false;
                for (auto* u : all) {
                    const float f = t.n[0] * u->n[0] + t.n[2] * u->n[2];
                    if (f > -.3f) continue;
                    const float s = ((u->c[0] - t.c[0]) * u->n[0] + (u->c[2] - t.c[2]) * u->n[2]) / f;
                    if (s < .3f || s > 45) continue;
                    const float x = t.c[0] + t.n[0] * s, z = t.c[2] + t.n[2] * s, a = x * u->n[2] - z * u->n[0];
                    if (a > u->lo - .02f && a < u->hi + .02f && t.c[1] > u->y0 - .02f && t.c[1] < u->y1 + .02f) {
                        in = true;
                        break;
                    }
                }
                if (!in)
                    for (int j = 0; j < 3; j++) o.push_back(m.ix[i * 3 + j]);
            }
            Rel(m.out);
            m.nOut = 0;
            void* p;
            if (!o.empty() &&
                SUCCEEDED(d->CreateIndexBuffer((UINT)o.size() * (m.wide ? 4 : 2), D3DUSAGE_WRITEONLY, m.wide ? D3DFMT_INDEX32 : D3DFMT_INDEX16, D3DPOOL_MANAGED,
                                               &m.out, 0)) &&
                SUCCEEDED(m.out->Lock(0, 0, &p, 0))) {
                for (size_t i = 0; i < o.size(); i++)
                    if (m.wide) ((DWORD*)p)[i] = o[i];
                    else
                        ((WORD*)p)[i] = (WORD)o[i];
                m.out->Unlock();
                m.nOut = (UINT)o.size() / 3;
            }
            outer += m.nOut;
        }
    static int said = 0;
    if (said++ < 12) Log("walls of the lot at %.0f %.0f: %u faces, %u look out", lx, lz, (unsigned)all.size(), outer);
}
// a piece of wall has just been drawn
static void WallSeen(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, UINT start, UINT n) {
    auto& g = g_wl;
    if (g.bad || g.now.size() > 300) return;
    DWORD cw = 0, bl = 1;
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &bl);
    if ((cw & 7) != 7 || bl) return;
    float c[64];
    if (FAILED(d->GetVertexShaderConstantF(0, c, 16))) return;
    const float* W = c + 32;
    int at = -1;
    for (size_t i = 0; i < g_hurts.size(); i++)
        if (g_hurts[i].amount > 1.03f && fabsf(g_hurts[i].x - W[3]) < .6f && fabsf(g_hurts[i].z - W[11]) < .6f) at = (int)i;
    if (at < 0) return;
    D3DSURFACE_DESC s;
    if (!MainPicture(d, s)) return;
    const int m = WallMeshOf(d, base, mi, nv, start, n, W);
    if (m < 0) return;
    WallPiece p = {};
    p.mesh = m;
    p.hurt = at;
    memcpy(p.c, c, 256);
    // what it is covered with: the first picture twice as high as wide; its relief: the next of the same size
    UINT w = 0, h = 0;
    for (DWORD i = 1; i < 9 && !p.rel; i++) {
        IDirect3DBaseTexture9* t = 0;
        d->GetTexture(i, &t);
        if (!t) continue;
        D3DSURFACE_DESC e = {};
        if (t->GetType() == D3DRTYPE_TEXTURE) ((IDirect3DTexture9*)t)->GetLevelDesc(0, &e);
        if (!p.tex && e.Width >= 64 && e.Height == e.Width * 2 && !(e.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))) {
            p.tex = t;
            w = e.Width;
            h = e.Height;
        } else if (p.tex && t != p.tex && e.Width == w && e.Height == h)
            p.rel = t;
        else
            t->Release();
    }
    if (!p.tex) {
        Rel(p.rel);
        return;
    }
    d->GetRenderTarget(0, &p.rt);
    d->GetDepthStencilSurface(&p.ds);
    d->GetViewport(&p.vp);
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetVertexShader(&p.vs);
    d->GetVertexDeclaration(&p.decl);
    d->GetStreamSource(0, &p.vb, &p.of, &p.st);
    d->GetStreamSource(1, &p.v1, &p.o1, &p.s1);
    p.mi = mi;
    p.nv = nv;
    p.base = base;
    d->GetRenderState(D3DRS_DEPTHBIAS, &p.bias[0]);
    d->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &p.bias[1]);
    g.now.push_back(p);
}
static void WallFlush(IDirect3DDevice9* d) {
    auto& g = g_wl;
    if (g.now.empty()) return;
    auto& r = g_rf;
    auto& P0 = g.now[0];
    D3DSURFACE_DESC s;
    P0.rt->GetDesc(&s);
    if (!g.vs &&
        (FAILED(d->CreateVertexShader(S_WallVS, &g.vs)) || FAILED(d->CreatePixelShader(S_WallPS, &g.ps)) || FAILED(d->CreatePixelShader(S_CoverPS, &g.cp)))) {
        g.bad = true;
        Log("torn siding cannot be shown here");
        WallDrop();
        return;
    }
    if (!RoofMake(d, s)) {
        WallDrop();
        return;
    }
    if (g.fresh) {
        g.fresh = false;
        std::vector<std::pair<float, float>> o;
        for (auto& p : g.now) {
            auto& m = g.m[p.mesh];
            bool had = false;
            for (auto& q : o) had |= fabsf(q.first - m.lx) < .6f && fabsf(q.second - m.lz) < .6f;
            if (!had) {
                o.push_back({m.lx, m.lz});
                WallOuter(d, m.lx, m.lz);
            }
        }
    }
    {
        bool ask = g.asked != 0;
        const WallPiece* q = &g.now[0];
        if (!ask)
            for (auto& p : g.now) {
                const int t = g_siding[p.tex].state;
                if ((t == 0 || t == -1) && g.m[p.mesh].nOut) {
                    q = &p;
                    ask = true;
                    break;
                }
            }
        if (ask) {
            State k(d);
            SidingAsk(d, k, *q);
        }
    }
    bool any = false;
    for (auto& p : g.now) any |= g_siding[p.tex].state == 3 && g.m[p.mesh].out;
    if (!any) {
        WallDrop();
        return;
    }
    State k(d);
    for (int i = 1; i < 4; i++)
        if (k.rt[i]) d->SetRenderTarget(i, 0);
    d->SetRenderTarget(0, P0.rt);
    d->SetDepthStencilSurface(P0.ds);
    d->SetViewport(&P0.vp);
    if (!HasStencil(P0.ds) || FAILED(d->StretchRect(P0.rt, 0, r.picS, 0, D3DTEXF_NONE))) {
        WallDrop();
        return;
    }
    if (WindNo() - g_lightLate > 90 && WindNo() - g_lightMid > 90) SceneLight(d);
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_FILLMODE, 3);
    k.R(D3DRS_SRGBWRITEENABLE, 0);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_CLIPPLANEENABLE, 0);
    k.R(D3DRS_SCISSORTESTENABLE, 0);
    k.R(D3DRS_TWOSIDEDSTENCILMODE, 0);
    k.R(D3DRS_STENCILENABLE, 1);
    k.R(D3DRS_STENCILREF, 0x80);
    k.R(D3DRS_STENCILMASK, 0x80);
    k.R(D3DRS_STENCILWRITEMASK, 0x80);
    k.R(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
    k.R(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    auto lay = [&](bool on) {
        k.R(D3DRS_COLORWRITEENABLE, 0);
        k.R(D3DRS_ALPHABLENDENABLE, 0);
        k.R(D3DRS_ZFUNC, on ? D3DCMP_EQUAL : D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        k.R(D3DRS_STENCILPASS, on ? D3DSTENCILOP_REPLACE : D3DSTENCILOP_ZERO);
        d->SetPixelShader(r.sps);
        d->SetTexture(0, 0);
        for (auto& p : g.now) {
            auto& m = g.m[p.mesh];
            if (!m.out || g_siding[p.tex].state != 3) continue;
            o_svs2(d, p.vs);
            d->SetVertexDeclaration(p.decl);
            d->SetVertexShaderConstantF(0, p.c, 16);
            d->SetStreamSource(0, p.vb, p.of, p.st);
            d->SetStreamSource(1, p.v1, p.o1, p.s1);
            d->SetIndices(m.out);
            k.R(D3DRS_DEPTHBIAS, p.bias[0]);
            k.R(D3DRS_SLOPESCALEDEPTHBIAS, p.bias[1]);
            o_dip2(d, D3DPT_TRIANGLELIST, p.base, p.mi, p.nv, 0, m.nOut);
        }
    };
    lay(true);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    k.R(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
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
    o_svs2(d, g.vs);
    d->SetPixelShader(g.ps);
    UINT n = 0;
    for (auto& p : g.now) {
        auto& h = g_hurts[p.hurt];
        auto& m = g.m[p.mesh];
        auto& sd = g_siding[p.tex];
        if (!m.out || sd.state != 3) continue;
        memcpy(h.paint, sd.rgb, 12);
        float e[3] = {};
        Solve3(p.c + 16, p.c + 20, p.c + 28, e);
        const float q[28] = {sd.rows,
                             sd.phase,
                             sd.mean,
                             3.f / sd.rows,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             0,
                             e[0],
                             e[1],
                             e[2],
                             h.amount,
                             1.f / s.Width,
                             1.f / s.Height,
                             h.seed,
                             std::min(1.f, g_rain),
                             0,
                             0,
                             1,
                             g_lum > 0 ? g_lum * 3.6f : .6f};
        d->SetPixelShaderConstantF(0, q, 7);
        d->SetVertexShaderConstantF(0, p.c + 16, 4);
        d->SetVertexShaderConstantF(4, p.c + 48, 1);
        d->SetTexture(0, p.tex);
        d->SetVertexDeclaration(p.decl);
        d->SetStreamSource(0, p.vb, p.of, p.st);
        d->SetStreamSource(1, p.v1, p.o1, p.s1);
        d->SetIndices(m.out);
        o_dip2(d, D3DPT_TRIANGLELIST, p.base, p.mi, p.nv, 0, m.nOut);
        n += m.nOut;
    }
    k.R(D3DRS_DEPTHBIAS, 0);
    k.R(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    lay(false);
    k.R(D3DRS_STENCILENABLE, 0);
    if (!g.said) {
        g.said = true;
        Log("torn siding is drawn on %u wall faces, light %.2f", n, g_lum);
    }
    WallDrop();
}
