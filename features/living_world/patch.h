// Flower patches from the ornaments' shelf (clover, daisies, phlox and the like): the game lays a flat picture on the ground; here real little
// plants grow on just the same area.  They are ordinary objects, so only the shape and the picture change: shader, light and place stay the game's.
#pragma once
struct PatchClump {
    std::vector<PartV> v[2];
    std::vector<WORD> x[2];
};
struct PatchKind {
    uint32_t hash = 0, size = 0, levels = 0, len = 0;
    long at = 0, body = 0;
    bool whole = false;
    float gap = .1f;
    std::vector<PatchClump> c;
    IDirect3DTexture9* t = 0;
    bool bad = false;
};
struct PatchMesh {
    IDirect3DVertexBuffer9* b[2] = {};
    IDirect3DIndexBuffer9* x[2] = {};
    UINT nv[2] = {}, ni[2] = {};
    int state[2] = {};
    DWORD used = 0;
};
static std::vector<PatchKind> g_pk;
static std::unordered_map<uint64_t, PatchMesh> g_patch;
static bool LoadPatches() {
    PackFile file_(PACK_PATCHES), *f = &file_;
    if (!*f) return false;
    char m[4];
    uint32_t n;
    if (fread(m, 1, 4, f) != 4 || memcmp(m, "P3DG", 4) || fread(&n, 4, 1, f) != 1 || n > 64) return false;
    std::vector<PatchKind> K(n);
    for (auto& k : K) {
        uint32_t c;
        if (fread(&k.hash, 4, 4, f) != 4 || fread(&k.gap, 4, 1, f) != 1 || fread(&c, 4, 1, f) != 1 || !c || c > 32 || k.len > 4000000 || k.gap < .02f)
            return false;
        k.at = ftell(f);
        if (fseek(f, (long)k.len, SEEK_CUR)) return false;
        k.body = ftell(f);
        k.c.resize(c);
        for (auto& p : k.c) {
            (void)p;
            for (int l = 0; l < 2; l++) {
                uint32_t q[2];
                if (fread(q, 4, 2, f) != 2 || !q[0] || q[0] > 9000 || q[1] > 20000 || fseek(f, (long)(q[0] * 36 + q[1] * 6), SEEK_CUR)) return false;
            }
        }
    }
    g_pk.swap(K);
    return true;
}
static bool PatchBody(PatchKind& k) try {
    if (k.whole) return true;
    if (k.bad) return false;
    k.bad = true;
    PackFile file_(PACK_PATCHES), *f = &file_;
    if (!*f || fseek(f, k.body, SEEK_SET)) return false;
    for (auto& p : k.c)
        for (int l = 0; l < 2; l++) {
            uint32_t q[2];
            if (fread(q, 4, 2, f) != 2 || !q[0] || q[0] > 9000 || q[1] > 20000) return false;
            p.v[l].resize(q[0]);
            p.x[l].resize(q[1] * 3);
            if (fread(p.v[l].data(), 36, q[0], f) != q[0] || fread(p.x[l].data(), 6, q[1], f) != q[1]) return false;
            for (WORD x : p.x[l])
                if (x >= q[0]) return false;
        }
    k.bad = false;
    k.whole = true;
    return true;
} catch (...) { return false; }
static int PatchSkin(uint32_t h) {
    for (size_t i = 0; i < g_pk.size(); i++)
        if (g_pk[i].hash == h) return -300 - (int)i;
    return -1;
}
static void GrowPatch(const PatchKind& k, const BYTE* g, UINT nv, const WORD* ix, UINT nx, int lod, std::vector<BYTE>& V, std::vector<WORD>& X) {
    V.clear();
    X.clear();
    std::vector<V3> P(nv);
    for (UINT i = 0; i < nv; i++) P[i] = V3s((const short*)(g + 28 * i));
    std::vector<float> A;
    float all = 0;
    for (UINT i = 0; i + 2 < nx; i += 3) {
        const V3 a = P[ix[i]], b = P[ix[i + 1]], c = P[ix[i + 2]];
        all += fabsf((b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x)) * .5f;
        A.push_back(all);
    }
    if (all < .01f) return;
    Rnd r = {0x2545F491u ^ nv * 977u ^ nx * 31u};
    std::vector<V3> at;
    const int tries = (int)fminf(6000, all / (k.gap * k.gap) * 14 + 40);
    std::vector<V3> O;
    std::vector<V3> N;
    std::vector<std::pair<float, float>> U;
    float most = .05f;
    int turn = 0;
    for (int i = 0; i < tries; i++) {
        const float s = r.U(0, all);
        size_t t = std::lower_bound(A.begin(), A.end(), s) - A.begin();
        if (t >= A.size()) t = A.size() - 1;
        float u = r.U(), v = r.U();
        if (u + v > 1) {
            u = 1 - u;
            v = 1 - v;
        }
        const V3 a = P[ix[3 * t]], b = P[ix[3 * t + 1]], c = P[ix[3 * t + 2]];
        V3 p = a + (b - a) * u + (c - a) * v;
        p.y = 0;
        const float want = k.gap * r.U(.86f, 1.12f);
        bool near_ = false;
        for (auto& q : at) {
            const V3 d = q - p;
            if (d.x * d.x + d.z * d.z < want * want) {
                near_ = true;
                break;
            }
        }
        if (near_) continue;
        at.push_back(p);
        const auto& C = k.c[(turn++ * 7 + (int)(r.U() * 2.99f)) % k.c.size()];
        const float yaw = r.U(0, 6.2832f), cs = cosf(yaw), sn = sinf(yaw), sc = r.U(.84f, 1.18f);
        const size_t base = O.size();
        if (base + C.v[lod].size() > 65000) break;
        for (auto& q : C.v[lod]) {
            const V3 o = {p.x + (q.p[0] * cs - q.p[2] * sn) * sc, q.p[1] * sc, p.z + (q.p[0] * sn + q.p[2] * cs) * sc};
            O.push_back(o);
            most = fmaxf(most, fmaxf(fabsf(o.x), fmaxf(fabsf(o.y), fabsf(o.z))));
            N.push_back({q.n[0] * cs - q.n[2] * sn, q.n[1], q.n[0] * sn + q.n[2] * cs});
            U.push_back({q.u, q.v});
        }
        for (WORD x : C.x[lod]) X.push_back((WORD)(base + x));
    }
    const float w = floorf(fminf(32000, 32000 / most));
    V.resize(O.size() * 28);
    auto B = [](float x) { return (BYTE)Clip(x * 127.5f + 127.5f, 0, 255); };
    for (size_t i = 0; i < O.size(); i++) {
        BYTE* q = V.data() + i * 28;
        memcpy(q, g, 28);
        short* s = (short*)q;
        s[0] = (short)lrintf(O[i].x * w);
        s[1] = (short)lrintf(O[i].y * w);
        s[2] = (short)lrintf(O[i].z * w);
        s[3] = (short)w;
        const V3 n = Nz(N[i]);
        q[8] = B(n.z);
        q[9] = B(n.y);
        q[10] = B(n.x);
        q[11] = 255;
        s[6] = (short)(Clip(U[i].first, 0, 1) * 32767);
        s[7] = (short)(Clip(U[i].second, 0, 1) * 32767);
    }
}
static bool PatchPic(IDirect3DDevice9* d, PatchKind& k) try {
    if (k.t) return true;
    if (k.bad || !Room()) return false;
    k.bad = true;
    std::vector<BYTE> o(k.len);
    const bool ok = PackPart(PACK_PATCHES, k.at, o.data(), k.len);
    IDirect3DTexture9* t = 0;
    if (!ok || FAILED(d->CreateTexture(k.size, k.size, k.levels, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &t, 0))) return false;
    size_t at = 0;
    for (UINT l = 0; l < k.levels; l++) {
        D3DLOCKED_RECT r;
        const UINT w = std::max(1u, k.size >> l), b = (w + 3) / 4 * 16, h = (w + 3) / 4;
        if (at + b * h > o.size() || FAILED(t->LockRect(l, &r, 0, 0))) {
            t->Release();
            return false;
        }
        for (UINT y = 0; y < h; y++) memcpy((BYTE*)r.pBits + y * r.Pitch, o.data() + at + y * b, b);
        t->UnlockRect(l);
        at += b * h;
    }
    k.t = t;
    k.bad = false;
    return true;
} catch (...) { return false; }
template <class DRAW>
static bool DrawPatch(IDirect3DDevice9* d, int prim, INT base, UINT first, UINT verts, UINT start, UINT tris, DRAW draw, HRESULT& hr) try {
    if (prim != D3DPT_TRIANGLELIST || base || first || g_pk.empty() || tris > 200 || verts > 300 || verts < 8) return false;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    struct Let {
        IUnknown* u;
        ~Let() {
            if (u) u->Release();
        }
    } l0{vb};
    if (st != 28) return false;
    PatchKind* k = 0;
    int stage = -1;
    IDirect3DBaseTexture9* old = 0;
    for (int s = 0; s < 2 && !k; s++) {
        IDirect3DBaseTexture9* t = 0;
        d->GetTexture(s, &t);
        if (!t) continue;
        D3DSURFACE_DESC q = {};
        if (t->GetType() == D3DRTYPE_TEXTURE) ((IDirect3DTexture9*)t)->GetLevelDesc(0, &q);
        if (q.Width == 128 && q.Height == 128 && q.Format == D3DFMT_DXT5) {
            const int z = SkinOf(t);
            if (z <= -300 && -300 - z < (int)g_pk.size()) {
                k = &g_pk[-300 - z];
                stage = s;
                old = t;
                continue;
            }
        }
        t->Release();
    }
    Let l1{old};
    if (!k || !PatchBody(*k) || !PatchPic(d, *k)) return false;
    IDirect3DIndexBuffer9* ib = 0;
    d->GetIndices(&ib);
    if (!ib) return false;
    Let l2{ib};
    static std::unordered_map<uint64_t, uint64_t> seen;
    static DWORD wiped;
    const DWORD now = GetTickCount();
    if (now - wiped > 1500) {
        wiped = now;
        seen.clear();
        for (auto i = g_patch.begin(); i != g_patch.end();) {
            if (now - i->second.used > 20000) {
                for (int l = 0; l < 2; l++) {
                    if (i->second.b[l]) i->second.b[l]->Release();
                    if (i->second.x[l]) i->second.x[l]->Release();
                }
                i = g_patch.erase(i);
            } else
                ++i;
        }
    }
    D3DVERTEXBUFFER_DESC vd;
    D3DINDEXBUFFER_DESC id;
    void *p, *q;
    if (FAILED(vb->GetDesc(&vd)) || vd.Pool == D3DPOOL_DEFAULT || of + verts * 28 > vd.Size || FAILED(ib->GetDesc(&id)) || id.Pool == D3DPOOL_DEFAULT ||
        id.Format != D3DFMT_INDEX16 || (start + tris * 3) * 2 > id.Size)
        return false;
    const uint64_t at = ((uint64_t)(size_t)vb * 1099511628211ull ^ (uint64_t)(size_t)ib * 31) + ((uint64_t)of << 33) + ((uint64_t)start << 20) + tris;
    const int l = stage == 0;
    auto f = seen.find(at);
    uint64_t key;
    std::vector<BYTE> g;
    std::vector<WORD> x;
    auto read = [&] {
        if (FAILED(vb->Lock(of, verts * 28, &p, D3DLOCK_READONLY))) return false;
        g.assign((BYTE*)p, (BYTE*)p + verts * 28);
        vb->Unlock();
        if (FAILED(ib->Lock(start * 2, tris * 6, &q, D3DLOCK_READONLY))) return false;
        x.assign((WORD*)q, (WORD*)q + tris * 3);
        ib->Unlock();
        for (WORD z : x)
            if (z >= verts) return false;
        return true;
    };
    if (f == seen.end()) {
        if (!read()) return false;
        key = (uint64_t)Fnv(2166136261u, g.data(), g.size()) << 32 | (k->hash ^ tris * 2654435761u);
        seen.emplace(at, key);
    } else
        key = f->second;
    PatchMesh& m = g_patch[key];
    m.used = now;
    if (!m.state[l]) {
        static DWORD last;
        static int n;
        if (last != now) {
            last = now;
            n = 0;
        }
        if (n++ >= 3 || !Room()) return false;
        m.state[l] = 1;
        if (x.empty() && !read()) return false;
        std::vector<BYTE> V;
        std::vector<WORD> X;
        GrowPatch(*k, g.data(), verts, x.data(), tris * 3, l, V, X);
        if (X.empty()) return false;
        if (FAILED(d->CreateVertexBuffer((UINT)V.size(), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &m.b[l], 0)) ||
            FAILED(d->CreateIndexBuffer((UINT)X.size() * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &m.x[l], 0)))
            return false;
        if (FAILED(m.b[l]->Lock(0, 0, &p, 0))) return false;
        memcpy(p, V.data(), V.size());
        m.b[l]->Unlock();
        if (FAILED(m.x[l]->Lock(0, 0, &p, 0))) return false;
        memcpy(p, X.data(), X.size() * 2);
        m.x[l]->Unlock();
        m.nv[l] = (UINT)V.size() / 28;
        m.ni[l] = (UINT)X.size() / 3;
        m.state[l] = 2;
        static int said = 0;
        if (said++ < 8) Log("flower patch grown: picture %08x, %u triangles%s", k->hash, m.ni[l], l ? " (shadow)" : "");
    }
    if (m.state[l] != 2) return false;
    DWORD cull = 1;
    d->GetRenderState(D3DRS_CULLMODE, &cull);
    if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, 1);
    d->SetTexture(stage, k->t);
    d->SetStreamSource(0, m.b[l], 0, 28);
    d->SetIndices(m.x[l]);
    hr = draw(m.nv[l], m.ni[l]);
    d->SetIndices(ib);
    d->SetStreamSource(0, vb, of, st);
    d->SetTexture(stage, old);
    if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, cull);
    return true;
} catch (...) { return false; }
