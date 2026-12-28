// Lots far off: the game draws such a lot as one simple block with one small picture on it (lawn, paths, house and all), after the ground and
// so after the grass.  The block is known by its shape; its ground is what hangs together with the edge of the lot, and the lawn is what is
// green in the picture.  Once the last block of the frame is drawn, a second and smaller round of grass is drawn for these lots alone.
#pragma once
struct Imp {
    IDirect3DVertexBuffer9* vb = 0;
    void* src = 0;
    UINT ground = 0, other = 0, rim = 0;
    float lo = 0, hi = 0, sx = 0, sz = 0;
};
struct ImpHere {
    IDirect3DVertexBuffer9* vb;
    IDirect3DTexture9* tex;
    UINT ground, other, rim;
    float lo, hi, sx, sz, W[12];
};
static std::unordered_map<uint64_t, Imp> g_impOf;
static std::vector<IDirect3DVertexBuffer9*> g_impDead;
static std::unordered_map<void*, char> g_impVS;
static std::vector<ImpHere> g_imps;
static UINT g_impWant = 0;
static bool g_impDone = false;
static IDirect3DVertexShader9* g_impV = 0;
static IDirect3DPixelShader9* g_impP = 0;
static IDirect3DVertexDeclaration9* g_impD = 0;
static void ForgetImp(void* o) {
    for (auto i = g_impOf.begin(); i != g_impOf.end();)
        if (i->second.src == o) {
            if (i->second.vb) g_impDead.push_back(i->second.vb);
            i = g_impOf.erase(i);
        } else
            ++i;
}
static void ImpClear() {
    for (auto& i : g_imps) {
        if (i.vb) i.vb->Release();
        if (i.tex) i.tex->Release();
    }
    g_imps.clear();
}
// a shader that reads a place, a direction and one place in a picture, and nothing else
static bool ImpShader(IDirect3DVertexShader9* s) {
    if (!s) return false;
    auto i = g_impVS.find(s);
    if (i != g_impVS.end()) return i->second != 0;
    char& r = g_impVS[s];
    r = 0;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || n < 16 || n > 1 << 18) return false;
    std::vector<DWORD> b(n / 4 + 2);
    if (FAILED(s->GetFunction(b.data(), &n)) || b[0] != 0xFFFE0300u) return false;
    int in = 0, good = 0;
    for (size_t k = 1; k < n / 4 && (b[k] & 0xFFFF) != 0xFFFF;) {
        const DWORD o = b[k] & 0xFFFF, l = o == 0xFFFE ? (b[k] >> 16) & 0x7FFF : (b[k] >> 24) & 15;
        if (o == 31 && k + 2 < n / 4) {
            const DWORD t = b[k + 2];
            if (((t >> 28 & 7) | (t >> 8 & 0x18)) == 1) {
                in++;
                const DWORD u = b[k + 1] & 31;
                if (!(b[k + 1] >> 16 & 15) && (u == 0 || u == 3 || u == 5)) good++;
            }
        }
        k += 1 + l;
    }
    r = in == 3 && good == 3;
    return r != 0;
}
// the block's own ground, once
static Imp ImpRead(IDirect3DDevice9* d, IDirect3DVertexBuffer9* vb, UINT of, INT base, UINT mi, UINT nv, UINT si, UINT pc) try {
    Imp I;
    I.src = vb;
    D3DVERTEXBUFFER_DESC bd;
    D3DINDEXBUFFER_DESC xd;
    IDirect3DIndexBuffer9* ib = 0;
    void* p;
    if (FAILED(vb->GetDesc(&bd)) || bd.Pool == D3DPOOL_DEFAULT || FAILED(d->GetIndices(&ib)) || !ib) return I;
    struct R {
        IDirect3DIndexBuffer9* b;
        ~R() { b->Release(); }
    } rel{ib};
    const long long v0 = (long long)of + ((long long)base + mi) * 24;
    if (FAILED(ib->GetDesc(&xd)) || xd.Pool == D3DPOOL_DEFAULT || v0 < 0 || v0 + nv * 24ll > bd.Size) return I;
    std::vector<float> v(nv * 6);
    if (FAILED(vb->Lock(0, 0, &p, D3DLOCK_READONLY))) return I;
    memcpy(v.data(), (BYTE*)p + v0, nv * 24);
    vb->Unlock();
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    for (UINT i = 0; i < nv; i++)
        for (int a = 0; a < 3; a++) {
            const float x = v[i * 6 + a];
            if (!(fabsf(x) < 1000)) return I;
            mn[a] = std::min(mn[a], x);
            mx[a] = std::max(mx[a], x);
        }
    const float sx = mx[0] - .5f, sz = mx[2] - .5f;
    if (fabsf(mn[0] + .5f) > .01f || fabsf(mn[2] + .5f) > .01f || sx < 4 || sz < 4 || sx > 64.1f || sz > 64.1f || fabsf(sx - floorf(sx + .5f)) > .01f ||
        fabsf(sz - floorf(sz + .5f)) > .01f)
        return I; // half a metre beyond a lot of whole metres
    const UINT z = xd.Format == D3DFMT_INDEX32 ? 4 : 2;
    if ((unsigned long long)(si + pc * 3ull) * z > xd.Size) return I;
    std::vector<UINT> t(pc * 3);
    if (FAILED(ib->Lock(0, 0, &p, D3DLOCK_READONLY))) return I;
    for (UINT i = 0; i < pc * 3; i++) t[i] = (z == 4 ? ((DWORD*)p)[si + i] : ((WORD*)p)[si + i]) - mi;
    ib->Unlock();
    for (UINT x : t)
        if (x >= nv) return I;
    // points in the same place are one; the triangles that lie rather flat are joined
    std::unordered_map<uint64_t, int> at;
    std::vector<int> id(nv), par;
    for (UINT i = 0; i < nv; i++) {
        uint64_t k = 0;
        for (int a = 0; a < 3; a++) k = k << 21 | (uint64_t)((int)floorf(v[i * 6 + a] * 50 + .5f) + (1 << 20) & 0x1FFFFF);
        auto r = at.emplace(k, (int)par.size());
        if (r.second) par.push_back((int)par.size());
        id[i] = r.first->second;
    }
    auto top = [&](int x) {
        while (par[x] != x) x = par[x] = par[par[x]];
        return x;
    };
    std::vector<char> flat(pc), edge(par.size());
    for (UINT i = 0; i < pc; i++) {
        const float *a = &v[t[i * 3] * 6], *b = &v[t[i * 3 + 1] * 6], *c = &v[t[i * 3 + 2] * 6];
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]},
                    n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]},
                    l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        bool out = false;
        for (auto* q : {a, b, c}) out |= q[0] < -.25f || q[2] < -.25f || q[0] > sx + .25f || q[2] > sz + .25f;
        if (out || l < 1e-6f || fabsf(n[1]) < .5f * l) continue;
        flat[i] = 1;
        par[top(id[t[i * 3 + 1]])] = top(id[t[i * 3]]);
        par[top(id[t[i * 3 + 2]])] = top(id[t[i * 3]]);
    }
    for (UINT i = 0; i < pc; i++)
        if (flat[i])
            for (int k = 0; k < 3; k++) {
                const float* q = &v[t[i * 3 + k] * 6];
                if (fabsf(q[0]) < .05f || fabsf(q[2]) < .05f || fabsf(q[0] - sx) < .05f || fabsf(q[2] - sz) < .05f) edge[top(id[t[i * 3 + k]])] = 1;
            }
    std::vector<float> o;
    I.lo = 1e9f;
    I.hi = -1e9f;
    for (int pass = 0; pass < 2; pass++)
        for (UINT i = 0; i < pc; i++)
            if (flat[i] && (edge[top(id[t[i * 3]])] != 0) == !pass) {
                (pass ? I.other : I.ground)++;
                for (int k = 0; k < 3; k++) {
                    const float* q = &v[t[i * 3 + k] * 6];
                    o.insert(o.end(), {q[0], q[1], q[2], q[4], q[5]});
                    if (!pass) {
                        I.lo = std::min(I.lo, q[1]);
                        I.hi = std::max(I.hi, q[1]);
                    }
                }
            }
    if (!I.ground) return I;
    for (int q = 0; q < 9; q++)
        if (q != 4) {
            const float u = (q % 3 - 1) * .55f, w = (q / 3 - 1) * .55f;
            for (UINT i = 0; i < I.ground; i++) {
                float f[15];
                memcpy(f, &o[i * 15], 60);
                float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
                for (int k = 0; k < 3; k++) {
                    f[k * 5] += u;
                    f[k * 5 + 2] += w;
                    a0 = std::min(a0, f[k * 5]);
                    a1 = std::max(a1, f[k * 5]);
                    b0 = std::min(b0, f[k * 5 + 2]);
                    b1 = std::max(b1, f[k * 5 + 2]);
                }
                if (a0 > -.01f && b0 > -.01f && a1 < sx + .01f && b1 < sz + .01f) continue;
                o.insert(o.end(), f, f + 15);
                I.rim++;
            }
        }
    if (FAILED(d->CreateVertexBuffer((UINT)o.size() * 4, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &I.vb, 0))) {
        I.vb = 0;
        return I;
    }
    if (FAILED(I.vb->Lock(0, 0, &p, 0))) {
        I.vb->Release();
        I.vb = 0;
        return I;
    }
    memcpy(p, o.data(), o.size() * 4);
    I.vb->Unlock();
    I.sx = sx;
    I.sz = sz;
    static int said = 0;
    if (said++ < 12)
        Log("a lot from afar: %.0f x %.0f m, %u triangles, %u of them its ground (%.1f to %.1f m high), %u stand on it", sx, sz, pc, I.ground, I.lo, I.hi,
            I.other);
    return I;
} catch (...) { return Imp(); }
// a block has just been drawn
static void ImpSeen(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, UINT si, UINT pc) {
    auto& g = g_g;
    if (!(g.on || g.done) || g_imps.size() >= 40 || NoColour(d)) return;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return;
    struct R {
        IDirect3DVertexBuffer9* b;
        ~R() { b->Release(); }
    } rel{vb};
    D3DSURFACE_DESC s;
    if (st != 24 || !MainPicture(d, s)) return;
    float c[32];
    if (FAILED(d->GetVertexShaderConstantF(4, c, 8))) return;
    const float* W = c + 16; // c4-7 to the screen, c8-10 to the world: they must agree with the view of the ground
    for (int r : {0, 1, 3}) {
        const float* P = g.P + 4 * r;
        for (int a = 0; a < 4; a++) {
            float e = a == 3 ? P[3] : 0;
            for (int i = 0; i < 3; i++) e += P[i] * (W[4 * i + a] - (a == 3 ? g.C[i] : 0));
            if (!(fabsf(e - c[4 * r + a]) < .05f + .003f * fabsf(e))) return;
        }
    }
    if (fabsf(W[3] - g.C[0]) > HALF + 92 || fabsf(W[11] - g.C[2]) > HALF + 92) return; // beyond the map
    uint64_t k = 1469598103934665603ull;
    for (uint64_t x : {(uint64_t)(uintptr_t)vb, (uint64_t)of, (uint64_t)(UINT)base, (uint64_t)mi, (uint64_t)nv, (uint64_t)si, (uint64_t)pc}) {
        k ^= x;
        k *= 1099511628211ull;
        k ^= k >> 29;
    }
    Imp I;
    {
        Lock l;
        for (auto* x : g_impDead) x->Release();
        g_impDead.clear();
        auto i = g_impOf.find(k);
        if (i != g_impOf.end()) I = i->second;
        else {
            if (g_impOf.size() > 600) {
                for (auto& x : g_impOf)
                    if (x.second.vb) x.second.vb->Release();
                g_impOf.clear();
            }
            I = ImpRead(d, vb, of, base, mi, nv, si, pc);
            I.src = vb;
            g_impOf[k] = I;
        }
    }
    if (!I.vb) return;
    IDirect3DTexture9* t = TexAt(d, 2);
    if (!t) return;
    ImpHere H;
    H.vb = I.vb;
    I.vb->AddRef();
    H.tex = t;
    H.ground = I.ground;
    H.other = I.other;
    H.rim = I.rim;
    H.lo = I.lo;
    H.hi = I.hi;
    H.sx = I.sx;
    H.sz = I.sz;
    memcpy(H.W, W, 48);
    g_imps.push_back(H);
}
// the map holds these lots alone now
static void ImpBounds();
static bool ImpMap(IDirect3DDevice9* d) {
    auto& g = g_g;
    static bool bad = false;
    if (bad) return false;
    if (!g_impV) {
        const D3DVERTEXELEMENT9 e[] = {{0, 0, 2, 0, 0, 0}, {0, 12, 1, 0, 5, 0}, D3DDECL_END()};
        if (FAILED(d->CreateVertexShader(S_ImpVS, &g_impV)) || FAILED(d->CreatePixelShader(S_ImpPS, &g_impP)) ||
            FAILED(d->CreateVertexDeclaration(e, &g_impD))) {
            bad = true;
            Log("no grass on lots from afar: a shader was refused");
            return false;
        }
    }
    ImpBounds();
    State k(d);
    g.cutOk = false;
    if (!MapOn(d, k, true)) return false;
    MapBlend(k, false);
    d->SetVertexDeclaration(g_impD);
    o_svs2(d, g_impV);
    d->SetPixelShader(g_impP);
    k.Plain(0, 2);
    k.S(0, D3DSAMP_ADDRESSU, 3);
    k.S(0, D3DSAMP_ADDRESSV, 3);
    // the block has a rim half a metre wide around the lot: the lawn at the edge runs on over it (the real ground of all lots comes on top)
    for (auto& i : g_imps)
        if (i.rim) {
            MapConst(d, i.W, 0, 0);
            d->SetTexture(0, i.tex);
            d->SetStreamSource(0, i.vb, 0, 20);
            const float one[4] = {1};
            d->SetPixelShaderConstantF(0, one, 1);
            o_dp2(d, D3DPT_TRIANGLELIST, (i.ground + i.other) * 3, i.rim);
        }
    for (auto& i : g_imps) {
        MapConst(d, i.W, 0, 0);
        d->SetTexture(0, i.tex);
        d->SetStreamSource(0, i.vb, 0, 20);
        float m[4] = {1};
        d->SetPixelShaderConstantF(0, m, 1);
        o_dp2(d, D3DPT_TRIANGLELIST, 0, i.ground);
        if (i.other) {
            m[0] = 0;
            k.R(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_GREEN);
            d->SetPixelShaderConstantF(0, m, 1);
            o_dp2(d, D3DPT_TRIANGLELIST, i.ground * 3, i.other);
            k.R(D3DRS_COLORWRITEENABLE, 15);
        }
    }
    if (!g.roads.empty() && g.road) {
        k.Plain(0, 1);
        d->SetTexture(0, g.road);
        k.R(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_GREEN);
        GrassMark(d);
    } // but not over a pavement
    return true;
}
// which piece of such a lot lies under this patch?
static float g_impBox[4];
static void ImpBounds() {
    g_impBox[0] = g_impBox[1] = 1e9f;
    g_impBox[2] = g_impBox[3] = -1e9f;
    for (auto& i : g_imps)
        for (int c = 0; c < 4; c++) {
            const float u = c & 1 ? i.sx + 1.5f : -1.5f, w = c & 2 ? i.sz + 1.5f : -1.5f, x = i.W[3] + i.W[0] * u + i.W[2] * w,
                        z = i.W[11] + i.W[8] * u + i.W[10] * w;
            g_impBox[0] = std::min(g_impBox[0], x);
            g_impBox[1] = std::min(g_impBox[1], z);
            g_impBox[2] = std::max(g_impBox[2], x);
            g_impBox[3] = std::max(g_impBox[3], z);
        }
}
static bool ImpAt(float x, float z, float& y, float& h) {
    if (x < g_impBox[0] || z < g_impBox[1] || x > g_impBox[2] || z > g_impBox[3]) return false;
    for (auto& i : g_imps) {
        const float dx = x - i.W[3], dz = z - i.W[11], u = dx * i.W[0] + dz * i.W[8], w = dx * i.W[2] + dz * i.W[10];
        if (u > -1.42f && w > -1.42f && u < i.sx + 1.42f && w < i.sz + 1.42f) {
            y = i.W[7] + (i.lo + i.hi) * .5f;
            h = (i.hi - i.lo) * .5f + 1;
            return true;
        }
    }
    return false;
}
