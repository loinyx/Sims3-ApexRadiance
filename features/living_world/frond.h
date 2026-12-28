// The pampas grass: the game builds it as flat cards in a vertex of its own (52 bytes: a place in the card, the card's two directions, and where the
// card is held).  A modelled plant takes its place in every pass: hundreds of blades and many plumes, in the colours of the game's own picture.
#pragma once
struct PampasLod {
    UINT nv, ni, sz;
    const BYTE *v, *i;
    IDirect3DVertexBuffer9 *b = 0, *inst[9] = {};
    IDirect3DIndexBuffer9* x = 0;
};
struct Pampas {
    uint32_t hash, size, levels, len;
    float scale;
    const BYTE* pic;
    PampasLod l[3];
    long at = 0;
    size_t bytes = 0;
    std::vector<BYTE> body;
    IDirect3DTexture9* t = 0;
    bool bad = false;
};
static std::vector<Pampas> g_pampas;
static IDirect3DVertexDeclaration9* g_frondDecl;
static unsigned g_pampasDrawn;
// the place of each in the pack: read when first drawn
static void PampasLoad() {
    PackFile file_(PACK_PAMPAS), *f = &file_;
    char m[4];
    uint32_t n;
    if (!*f || fread(m, 1, 4, f) != 4 || memcmp(m, "PAMP", 4) || fread(&n, 4, 1, f) != 1 || n > 16) return;
    for (uint32_t k = 0; k < n; k++) {
        Pampas q;
        q.at = ftell(f);
        if (fread(&q, 4, 5, f) != 5 || fseek(f, (long)q.len, SEEK_CUR)) return;
        for (auto& l : q.l) {
            if (fread(&l, 4, 3, f) != 3 || fseek(f, (long)((size_t)l.nv * l.sz + (((size_t)l.ni * 6 + 3) & ~(size_t)3)), SEEK_CUR)) return;
        }
        q.bytes = (size_t)(ftell(f) - q.at);
        g_pampas.push_back(q);
    }
}
static bool PampasBody(Pampas& q) {
    if (!q.body.empty()) return true;
    q.body.resize(q.bytes);
    if (!PackPart(PACK_PAMPAS, q.at, q.body.data(), q.bytes)) {
        q.body.clear();
        return false;
    }
    const BYTE* p = q.body.data() + 20;
    q.pic = p;
    p += q.len;
    for (auto& l : q.l) {
        p += 12;
        l.v = p;
        p += (size_t)l.nv * l.sz;
        l.i = p;
        p += ((size_t)l.ni * 6 + 3) & ~(size_t)3;
    }
    return true;
}
static int PampasSkin(uint32_t h) {
    for (size_t i = 0; i < g_pampas.size(); i++)
        if (g_pampas[i].hash == h) return -2 - (int)i;
    return -1;
}
// how many triangles one plant has: the first triangles of a list all belong to plant 0
struct FrondList {
    UINT tris, per;
};
static std::unordered_map<uint64_t, FrondList> g_frondOf;
static UINT PerPlant(IDirect3DVertexBuffer9* vb, UINT of, IDirect3DIndexBuffer9* ib, INT base, UINT first, UINT verts, UINT start, UINT tris) try {
    const uint64_t key = ((uint64_t)(size_t)ib << 32 | (uint32_t)(size_t)vb) * 1099511628211ull ^ ((uint64_t)of << 20 | start) ^ ((uint64_t)tris << 44);
    {
        auto i = g_frondOf.find(key);
        if (i != g_frondOf.end() && i->second.tris == tris) return i->second.per;
    }
    if (g_frondOf.size() > 500) g_frondOf.clear();
    UINT per = 0;
    D3DVERTEXBUFFER_DESC s;
    D3DINDEXBUFFER_DESC z;
    void *v, *x;
    if (SUCCEEDED(vb->GetDesc(&s)) && SUCCEEDED(ib->GetDesc(&z)) && s.Pool != D3DPOOL_DEFAULT && z.Pool != D3DPOOL_DEFAULT && z.Format == D3DFMT_INDEX16 &&
        (start + tris * 3) * 2 <= z.Size && SUCCEEDED(vb->Lock(0, 0, &v, D3DLOCK_READONLY))) {
        if (SUCCEEDED(ib->Lock(0, 0, &x, D3DLOCK_READONLY))) {
            const WORD* w = (const WORD*)x + start;
            UINT k = 0;
            for (; k < tris; k++) {
                const size_t at = of + (size_t)(w[3 * k] + base) * 52 + 47;
                if (at >= s.Size) break;
                if (((const BYTE*)v)[at] != 0) break;
            }
            per = k;
            ib->Unlock();
        }
        vb->Unlock();
    }
    if (per && (tris % per || tris / per > 9)) per = 0;
    g_frondOf[key] = {tris, per};
    return per;
} catch (...) { return 0; }
static bool PampasReady(IDirect3DDevice9* d, Pampas& q) try {
    if (q.bad) return false;
    if (q.t && q.l[2].x) return true;
    if (!Room()) return false;
    q.bad = true;
    if (!PampasBody(q)) return false;
    if (!g_frondDecl) {
        const D3DVERTEXELEMENT9 e[] = {{0, 0, 7, 0, 0, 0},  {0, 8, 5, 0, 3, 0},  {0, 12, 7, 0, 5, 0}, {0, 20, 7, 0, 5, 1}, {0, 28, 5, 0, 5, 2},
                                       {0, 32, 5, 0, 5, 3}, {0, 36, 7, 0, 5, 4}, {1, 0, 5, 0, 5, 5},  {0, 48, 6, 0, 5, 6}, D3DDECL_END()};
        if (FAILED(d->CreateVertexDeclaration(e, &g_frondDecl))) return false;
    }
    void* p;
    if (!q.t) {
        if (FAILED(d->CreateTexture(q.size, q.size, q.levels, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &q.t, 0))) return false;
        const BYTE* s = q.pic;
        for (uint32_t l = 0, z = q.size; l < q.levels; l++, z /= 2) {
            D3DLOCKED_RECT r;
            if (FAILED(q.t->LockRect(l, &r, 0, 0))) return false;
            const UINT rows = z / 4 ? z / 4 : 1;
            for (UINT y = 0; y < rows; y++, s += rows * 16) memcpy((BYTE*)r.pBits + y * r.Pitch, s, rows * 16);
            q.t->UnlockRect(l);
        }
    }
    for (auto& l : q.l) {
        if (l.x) continue;
        IDirect3DVertexBuffer9* b = 0;
        IDirect3DIndexBuffer9* x = 0;
        if (FAILED(d->CreateVertexBuffer(l.nv * l.sz, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b, 0))) return false;
        if (FAILED(d->CreateIndexBuffer(l.ni * 6, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &x, 0))) {
            b->Release();
            return false;
        }
        if (SUCCEEDED(b->Lock(0, 0, &p, 0))) {
            memcpy(p, l.v, l.nv * l.sz);
            b->Unlock();
        }
        if (SUCCEEDED(x->Lock(0, 0, &p, 0))) {
            memcpy(p, l.i, l.ni * 6);
            x->Unlock();
        }
        l.b = b;
        l.x = x;
    }
    q.bad = false;
    return true;
} catch (...) { return false; }
static bool PampasInst(IDirect3DDevice9* d, PampasLod& l, UINT k) {
    if (l.inst[k]) return true;
    void* p;
    IDirect3DVertexBuffer9* n = 0;
    if (FAILED(d->CreateVertexBuffer(l.nv * 4, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &n, 0))) return false;
    if (FAILED(n->Lock(0, 0, &p, 0))) {
        n->Release();
        return false;
    }
    BYTE* q = (BYTE*)p;
    const BYTE* v = l.v + 44;
    for (UINT i = 0; i < l.nv; i++, v += l.sz) {
        *q++ = v[0];
        *q++ = v[1];
        *q++ = 0;
        *q++ = (BYTE)(3 * k);
    }
    n->Unlock();
    l.inst[k] = n;
    return true;
}
template <class DRAW> static bool DrawPampas(IDirect3DDevice9* d, int prim, INT base, UINT first, UINT verts, UINT start, UINT tris, DRAW draw, HRESULT& hr) {
    if (prim != D3DPT_TRIANGLELIST || !tris || g_pampas.empty()) return false;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    if (st != 52) {
        vb->Release();
        return false;
    }
    Pampas* q = 0;
    int stage = -1;
    IDirect3DBaseTexture9* old = 0;
    for (int s = 0; s < 2 && !q; s++) {
        IDirect3DBaseTexture9* t = 0;
        d->GetTexture(s, &t);
        if (!t) continue;
        const int k = SkinOf(t);
        if (k <= -2 && -2 - k < (int)g_pampas.size()) {
            q = &g_pampas[-2 - k];
            stage = s;
            old = t;
        } else
            t->Release();
    }
    bool done = false;
    if (q) {
        IDirect3DIndexBuffer9* oi = 0;
        d->GetIndices(&oi);
        const UINT per = oi ? PerPlant(vb, of, oi, base, first, verts, start, tris) : 0, many = per ? tris / per : 0;
        float c0[27 * 4] = {};
        if (per && PampasReady(d, *q) && SUCCEEDED(d->GetVertexShaderConstantF(0, c0, 3 * many))) {
            int use[9];
            bool ok = true;
            for (UINT i = 0; i < many; i++) {
                const float *c = c0 + 12 * i, r = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                int u = stage == 0 ? 1 : r < 20 * q->scale ? 0 : r < 52 * q->scale ? 1 : 2;
                u += 3 - g_detail;
                if (u > 2) u = 2;
                use[i] = c[9] > .9f && c[9] <= 1.5f ? -1 : u;
                if (use[i] >= 0) ok = ok && PampasInst(d, q->l[u], i);
            }
            if (ok) {
                IDirect3DVertexDeclaration9* od = 0;
                d->GetVertexDeclaration(&od);
                IDirect3DVertexBuffer9* o1 = 0;
                UINT of1 = 0, st1 = 0;
                d->GetStreamSource(1, &o1, &of1, &st1);
                DWORD cull = 1;
                d->GetRenderState(D3DRS_CULLMODE, &cull);
                float wind[36];
                const bool blow = g_curWind >= 0 && g_sway > 0 && SUCCEEDED(d->GetVertexShaderConstantF(g_curWind, wind, 9));
                d->SetVertexDeclaration(g_frondDecl);
                d->SetTexture(stage, q->t);
                if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, 1);
                hr = D3D_OK;
                for (UINT i = 0; i < many; i++)
                    if (use[i] >= 0) {
                        PampasLod& l = q->l[use[i]];
                        if (blow) {
                            const float* c = c0 + 12 * i + 4;
                            Breeze(d, g_curWind, c[0] * 3.1f + c[1] * 1.7f + c[4] * 5.3f, 1);
                        }
                        d->SetStreamSource(0, l.b, 0, l.sz);
                        d->SetStreamSource(1, l.inst[i], 0, 4);
                        d->SetIndices(l.x);
                        hr = draw(l.nv, l.ni);
                    }
                if (blow) d->SetVertexShaderConstantF(g_curWind, wind, 9);
                if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, cull);
                d->SetTexture(stage, old);
                d->SetIndices(oi);
                d->SetStreamSource(1, o1, of1, st1);
                d->SetStreamSource(0, vb, of, st);
                if (od) {
                    d->SetVertexDeclaration(od);
                    od->Release();
                }
                if (o1) o1->Release();
                done = true;
                if (!g_pampasDrawn++)
                    Log("pampas grass drawn: %u plants, detail %d, picture %08x, stage %d, wind c%d", many, use[0], q->hash, stage, g_curWind);
            }
        }
        if (!done) {
            static int said = 0;
            if (said < 5) {
                said++;
                Log("pampas grass left as it is: %u triangles, %u to a plant", tris, per);
            }
        }
        if (oi) oi->Release();
    }
    if (old) old->Release();
    vb->Release();
    return done;
}
