// Draws the plants of frondgrow.h: what is grown is kept for each buffer of the game, and let go when unused.
#pragma once
#include "frondgrow.h"
static std::vector<FrondKind> g_fk;
static size_t g_heldBytes;
static unsigned g_heldDrawn;
struct Grown {
    UINT nv = 0, ni = 0;
    IDirect3DVertexBuffer9 *b = 0, *inst[9] = {};
    IDirect3DIndexBuffer9* x = 0;
    size_t bytes = 0;
};
struct Held {
    Grown l[3];
    bool bad = false;
    int state[3] = {};
    DWORD used = 0;
    UINT per = 0;
};
static std::unordered_map<uint64_t, Held> g_held;
static IDirect3DVertexDeclaration9* g_stripDecl;
static std::vector<uint32_t> g_hide; // flower beds: the game's upright cards, which the modelled bed makes needless
// only what there is and where: the shapes of a kind are read when a plant with its picture is first drawn, so plants the player does not have cost nothing
static bool LoadFronds() {
    PackFile file_(PACK_FRONDS), *f = &file_;
    if (!*f) return false;
    char m[4];
    uint32_t n;
    if (fread(m, 1, 4, f) != 4 || memcmp(m, "P3DF", 4) || fread(&n, 4, 1, f) != 1 || n > 64) return false;
    std::vector<FrondKind> K(n);
    for (auto& k : K) {
        uint32_t c;
        if (fread(&k.hash, 4, 4, f) != 4 || fread(&k.nearD, 4, 2, f) != 2 || fread(&c, 4, 1, f) != 1 || c > 64 || k.len > 4000000) return false;
        k.part.resize(c);
        k.at = ftell(f);
        if (fseek(f, (long)k.len, SEEK_CUR)) return false;
        k.body = ftell(f);
        for (auto& p : k.part) {
            if (fread(&p.strip, 4, 1, f) != 1 || fread(p.at, 4, 5, f) != 5 || fread(&p.once, 4, 2, f) != 2) return false;
            for (int l = 0; l < 3; l++) {
                uint32_t q[2];
                if (fread(q, 4, 2, f) != 2 || q[0] > 64000 || q[1] > 64000) return false;
                if (fseek(f, (long)(q[0] * 36 + q[1] * 6), SEEK_CUR)) return false;
            }
        }
    }
    for (auto& k : K)
        if (k.part.empty()) g_hide.push_back(k.hash);
    K.erase(std::remove_if(K.begin(), K.end(), [](const FrondKind& k) { return k.part.empty(); }), K.end());
    g_fk.swap(K);
    return true;
}
static bool HeldBody(FrondKind& k) try {
    if (k.whole) return true;
    if (k.bad) return false;
    k.bad = true;
    PackFile file_(PACK_FRONDS), *f = &file_;
    if (!*f || fseek(f, k.body, SEEK_SET)) return false;
    for (auto& p : k.part) {
        if (fseek(f, 32, SEEK_CUR)) return false;
        for (int l = 0; l < 3; l++) {
            uint32_t q[2];
            if (fread(q, 4, 2, f) != 2 || q[0] > 64000 || q[1] > 64000) return false;
            p.v[l].resize(q[0]);
            p.x[l].resize(q[1] * 3);
            if (q[0] && fread(p.v[l].data(), 36, q[0], f) != q[0]) return false;
            if (q[1] && fread(p.x[l].data(), 6, q[1], f) != q[1]) return false;
            for (WORD x : p.x[l])
                if (x >= q[0]) return false;
        }
    }
    k.bad = false;
    k.whole = true;
    return true;
} catch (...) { return false; }
static int HeldSkin(uint32_t h) {
    for (size_t i = 0; i < g_fk.size(); i++)
        if (g_fk[i].hash == h) return -100 - (int)i;
    return -1;
}
static void HeldDrop(Held& h) {
    for (auto& l : h.l) {
        if (l.b) l.b->Release();
        if (l.x) l.x->Release();
        for (auto& i : l.inst)
            if (i) i->Release();
        g_heldBytes -= l.bytes;
        l = Grown();
    }
    for (int& s : h.state) s = 0;
}
static void HeldTidy() {
    if (g_heldBytes < (size_t)24 << 20 && g_held.size() < 400) return;
    const DWORD now = GetTickCount();
    for (auto i = g_held.begin(); i != g_held.end();) {
        if (now - i->second.used > 6000) {
            HeldDrop(i->second);
            i = g_held.erase(i);
        } else
            ++i;
    }
}
static void HeldForget(void*) {} // a buffer made anew at an old address has other contents: the key holds a check of them
static bool HeldPic(IDirect3DDevice9* d, FrondKind& k) try {
    k.used = GetTickCount();
    if (k.t) return true;
    if (k.bad || !Room()) return false;
    k.bad = true;
    std::vector<BYTE> o(k.len);
    const bool ok = PackPart(PACK_FRONDS, k.at, o.data(), k.len);
    IDirect3DTexture9* t = 0;
    if (!ok || FAILED(d->CreateTexture(k.size, k.size, k.levels, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &t, 0))) return false;
    const BYTE* s = o.data();
    for (uint32_t l = 0, z = k.size; l < k.levels; l++, z /= 2) {
        D3DLOCKED_RECT r;
        if (FAILED(t->LockRect(l, &r, 0, 0))) {
            t->Release();
            return false;
        }
        const UINT rows = z / 4 ? z / 4 : 1;
        for (UINT y = 0; y < rows; y++, s += rows * 16) memcpy((BYTE*)r.pBits + y * r.Pitch, s, rows * 16);
        t->UnlockRect(l);
    }
    k.t = t;
    k.bad = false;
    return true;
} catch (...) { return false; }
static bool HeldGrow(IDirect3DDevice9* d, const FrondKind& k, Held& h, int lod, IDirect3DVertexBuffer9* vb, UINT of, UINT st, UINT verts,
                     IDirect3DIndexBuffer9* ib, UINT start, UINT nx, bool strip) try {
    Grown& l = h.l[lod];
    if (l.x) return true;
    if (h.state[lod] || !Room()) return false;
    h.state[lod] = 1;
    D3DVERTEXBUFFER_DESC s;
    D3DINDEXBUFFER_DESC z;
    void *p, *q;
    std::vector<BYTE> V;
    std::vector<WORD> X;
    bool ok = false;
    if (FAILED(vb->GetDesc(&s)) || s.Pool == D3DPOOL_DEFAULT || of >= s.Size || FAILED(ib->GetDesc(&z)) || z.Pool == D3DPOOL_DEFAULT ||
        z.Format != D3DFMT_INDEX16 || (start + nx) * 2 > z.Size)
        return false;
    verts = std::min(verts, (s.Size - of) / st);
    if (FAILED(vb->Lock(0, 0, &p, D3DLOCK_READONLY))) return false;
    if (SUCCEEDED(ib->Lock(0, 0, &q, D3DLOCK_READONLY))) {
        ok = st == 52 ? GrowHeld(k, (BYTE*)p + of, verts, lod, V, X) : GrowStrips(k, (BYTE*)p + of, verts, (WORD*)q + start, nx, strip, lod, V, X);
        ib->Unlock();
    }
    vb->Unlock();
    if (!ok) return false;
    const UINT nv = (UINT)(V.size() / st);
    IDirect3DVertexBuffer9* b = 0;
    IDirect3DIndexBuffer9* x = 0;
    if (FAILED(d->CreateVertexBuffer((UINT)V.size(), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b, 0))) return false;
    if (FAILED(d->CreateIndexBuffer((UINT)X.size() * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &x, 0))) {
        b->Release();
        return false;
    }
    if (SUCCEEDED(b->Lock(0, 0, &p, 0))) {
        memcpy(p, V.data(), V.size());
        b->Unlock();
    }
    if (SUCCEEDED(x->Lock(0, 0, &p, 0))) {
        memcpy(p, X.data(), X.size() * 2);
        x->Unlock();
    }
    l.nv = nv;
    l.ni = (UINT)X.size() / 3;
    l.b = b;
    l.x = x;
    l.bytes = V.size() + X.size() * 2;
    g_heldBytes += l.bytes;
    h.state[lod] = 2;
    return true;
} catch (...) { return false; }
static bool HeldInst(IDirect3DDevice9* d, Grown& l, UINT st, UINT k) {
    if (l.inst[k]) return true;
    void *p, *q;
    IDirect3DVertexBuffer9* n = 0;
    if (FAILED(d->CreateVertexBuffer(l.nv * 4, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &n, 0))) return false;
    const UINT at = st == 52 ? 44 : 36;
    bool ok = false;
    if (SUCCEEDED(l.b->Lock(0, 0, &q, 0))) {
        if (SUCCEEDED(n->Lock(0, 0, &p, 0))) {
            for (UINT i = 0; i < l.nv; i++) {
                memcpy((BYTE*)p + i * 4, (BYTE*)q + i * st + at, 3);
                ((BYTE*)p)[i * 4 + 3] = (BYTE)(3 * k);
            }
            n->Unlock();
            ok = true;
        }
        l.b->Unlock();
    }
    if (!ok) {
        n->Release();
        return false;
    }
    l.inst[k] = n;
    l.bytes += l.nv * 4;
    g_heldBytes += l.nv * 4;
    return true;
}
// how many plants one draw holds: the greatest number any of its corners carries
static UINT HeldMany(IDirect3DVertexBuffer9* vb, UINT of, UINT st, UINT verts, IDirect3DIndexBuffer9* ib, UINT start, UINT nx, uint64_t& key) {
    D3DVERTEXBUFFER_DESC s;
    D3DINDEXBUFFER_DESC z;
    void *p, *q;
    UINT m = 0;
    if (FAILED(vb->GetDesc(&s)) || s.Pool == D3DPOOL_DEFAULT || FAILED(ib->GetDesc(&z)) || z.Pool == D3DPOOL_DEFAULT || z.Format != D3DFMT_INDEX16 ||
        (start + nx) * 2 > z.Size || of >= s.Size || (s.Size - of) < 64 * st || FAILED(vb->Lock(0, 0, &p, D3DLOCK_READONLY)))
        return 0;
    verts = std::min(verts, (s.Size - of) / st);
    const BYTE* b = (const BYTE*)p + of;
    key = Fnv(2166136261u, b, std::min(verts * st, (UINT)4000u)) | (uint64_t)verts << 32;
    if (SUCCEEDED(ib->Lock(0, 0, &q, D3DLOCK_READONLY))) {
        const WORD* w = (const WORD*)q + start;
        for (UINT i = 0; i < nx; i++)
            if (w[i] < verts) m = std::max(m, (UINT)b[w[i] * st + st - (st == 52 ? 5 : 1)]);
        ib->Unlock();
    }
    vb->Unlock();
    m = m / 3 + 1;
    return m > 9 ? 0 : m;
}
// The game's branches reach as far out as its flat leaves did: their ends would stand bare on top of the modelled ones.  Cut where the crown is near its edge.
struct Trim {
    IDirect3DIndexBuffer9* x = 0;
    UINT ni = 0;
    int state = 0;
    DWORD used = 0;
};
static std::unordered_map<uint64_t, Trim> g_trim;
static bool TrimIn(const Tree& t, V3 p) { // is this place so far out in the crown that wood should not be seen there?
    const V3 rel = p - t.mid;
    const float r = sqrtf(Dot(rel, rel));
    if (r < .01f) return false;
    if (p.y < t.low + (t.top - t.low) * .12f && rel.x * rel.x + rel.z * rel.z < t.H * t.H * .0025f) return false; /* the foot of the trunk stays */
    const V3 d = rel * (1 / r);
    float out = 0, near_ = 1e9f, size = 0;
    for (auto& c : t.c) {
        const V3 q = c.p - t.mid;
        const float l = sqrtf(Dot(q, q));
        if (l > .01f && Dot(q, d) > .80f * l && l > out) out = l;
        const V3 z = c.p - p;
        const float n = Dot(z, z);
        if (n < near_) {
            near_ = n;
            size = c.s;
        }
    }
    return near_ < size * size * .55f && r > out * .60f;
}
static bool TrimMake(IDirect3DDevice9* d, Trim& m, uint32_t species, IDirect3DVertexBuffer9* vb, UINT of, UINT verts, IDirect3DIndexBuffer9* ib, UINT start,
                     UINT nx) try {
    D3DVERTEXBUFFER_DESC s;
    D3DINDEXBUFFER_DESC z;
    void *p, *q;
    if (FAILED(vb->GetDesc(&s)) || s.Pool == D3DPOOL_DEFAULT || of >= s.Size || FAILED(ib->GetDesc(&z)) || z.Pool == D3DPOOL_DEFAULT ||
        z.Format != D3DFMT_INDEX16 || (start + nx) * 2 > z.Size)
        return false;
    verts = std::min(verts, (s.Size - of) / 40);
    std::vector<V3> P(verts);
    std::vector<char> gone(verts, 0);
    std::vector<WORD> w(nx), X;
    float top = 0;
    if (FAILED(vb->Lock(0, 0, &p, D3DLOCK_READONLY))) return false;
    for (UINT i = 0; i < verts; i++) {
        P[i] = V3s((short*)((BYTE*)p + of + i * 40));
        top = std::max(top, P[i].y);
    }
    vb->Unlock();
    if (FAILED(ib->Lock(0, 0, &q, D3DLOCK_READONLY))) return false;
    memcpy(w.data(), (WORD*)q + start, nx * 2);
    ib->Unlock();
    const Tree* t = 0;
    float best = .30f;
    for (auto& g : g_tree)
        if (g.species == species) {
            const float e = fabsf(g.H - top) / g.H;
            if (e < best) {
                best = e;
                t = &g;
            }
        }
    if (!t) return false;
    std::map<std::tuple<int, int, int>, char> did;
    for (UINT i = 0; i < verts; i++) {
        const V3 v = P[i];
        const auto k = std::make_tuple((int)(v.x * 500), (int)(v.y * 500), (int)(v.z * 500));
        auto f = did.find(k);
        if (f == did.end()) f = did.emplace(k, TrimIn(*t, v)).first;
        gone[i] = f->second;
    }
    for (UINT i = 0; i + 2 < nx; i++) {
        WORD a = w[i], b = w[i + 1], c = w[i + 2];
        if (a == b || b == c || a == c || a >= verts || b >= verts || c >= verts || gone[a] || gone[b] || gone[c]) continue;
        if (i & 1) std::swap(a, b);
        X.push_back(a);
        X.push_back(b);
        X.push_back(c);
    }
    { // of every branch only the part nearest to the trunk stays: nothing cut off may float in the air
        std::map<std::tuple<int, int, int>, int> id;
        std::vector<int> at(verts);
        std::vector<float> ax;
        for (UINT i = 0; i < verts; i++) {
            const V3 v = P[i];
            auto e = id.emplace(std::make_tuple((int)(v.x * 500), (int)(v.y * 500), (int)(v.z * 500)), (int)id.size());
            at[i] = e.first->second;
            if (e.second) ax.push_back((v.x - t->mid.x) * (v.x - t->mid.x) + (v.z - t->mid.z) * (v.z - t->mid.z));
        }
        std::vector<int> A(id.size()), B_(id.size());
        for (size_t i = 0; i < A.size(); i++) A[i] = B_[i] = (int)i;
        auto root = [](std::vector<int>& u, int i) {
            while (u[i] != i) i = u[i] = u[u[i]];
            return i;
        };
        for (UINT i = 0; i + 2 < nx; i++) {
            const WORD a = w[i], b = w[i + 1], c = w[i + 2];
            if (a == b || b == c || a == c || a >= verts || b >= verts || c >= verts) continue;
            A[root(A, at[a])] = root(A, at[b]);
            A[root(A, at[b])] = root(A, at[c]);
        }
        for (size_t i = 0; i + 2 < X.size(); i += 3) {
            B_[root(B_, at[X[i]])] = root(B_, at[X[i + 1]]);
            B_[root(B_, at[X[i + 1]])] = root(B_, at[X[i + 2]]);
        }
        std::map<int, float> near_;
        for (WORD x : X) {
            const int r = root(B_, at[x]);
            auto e = near_.emplace(r, ax[at[x]]);
            if (!e.second && ax[at[x]] < e.first->second) e.first->second = ax[at[x]];
        }
        const float slack = t->H * t->H * .0009f;
        std::map<int, float> best;
        for (auto& e : near_) {
            auto b = best.emplace(root(A, e.first), e.second);
            if (!b.second && e.second < b.first->second) b.first->second = e.second;
        }
        size_t o = 0;
        for (size_t i = 0; i + 2 < X.size(); i += 3) {
            const int r = root(B_, at[X[i]]);
            if (near_[r] <= best[root(A, r)] + slack) {
                X[o++] = X[i];
                X[o++] = X[i + 1];
                X[o++] = X[i + 2];
            }
        }
        X.resize(o);
        // and a side branch goes with the piece of wood it grew from
        const int n = (int)id.size();
        std::vector<V3> pt(n);
        std::vector<char> used(n, 0);
        for (UINT i = 0; i < verts; i++) pt[at[i]] = P[i];
        for (UINT i = 0; i + 2 < nx; i++) {
            const WORD a = w[i], b = w[i + 1], c = w[i + 2];
            if (a != b && b != c && a != c && a < verts && b < verts && c < verts) used[at[a]] = used[at[b]] = used[at[c]] = 1;
        }
        int foot = -1;
        std::map<int, int> start_;
        for (int i = 0; i < n; i++)
            if (used[i]) {
                if (foot < 0 || pt[i].y + sqrtf(ax[i]) * .5f < pt[foot].y + sqrtf(ax[foot]) * .5f) foot = i;
                auto e = start_.emplace(root(A, i), i);
                if (!e.second && ax[i] < ax[e.first->second]) e.first->second = i;
            }
        if (foot >= 0 && start_.size() < 1500) {
            foot = root(A, foot);
            std::map<int, std::vector<std::pair<float, int>>> par;
            for (auto& s_ : start_)
                if (s_.first != foot) {
                    auto& L = par[s_.first];
                    float d1 = 1e9f;
                    for (int i = 0; i < n; i++)
                        if (used[i] && root(A, i) != s_.first) {
                            const V3 z = pt[i] - pt[s_.second];
                            d1 = fminf(d1, Dot(z, z));
                        }
                    const float lim = d1 * 2.3f + t->H * t->H * .00002f;
                    for (int i = 0; i < n; i++)
                        if (used[i] && root(A, i) != s_.first) {
                            const V3 z = pt[i] - pt[s_.second];
                            const float q = Dot(z, z);
                            if (q <= lim) L.push_back({q, i});
                        }
                }
            for (int turn = 0; turn < 6; turn++) {
                std::vector<char> live(n, 0);
                for (WORD x : X) live[at[x]] = 1;
                std::map<int, bool> off;
                for (auto& p_ : par) {
                    bool any = false;
                    for (auto& q : p_.second) any |= live[q.second] != 0;
                    off[p_.first] = !any;
                }
                size_t o2 = 0;
                for (size_t i = 0; i + 2 < X.size(); i += 3) {
                    if (off[root(A, at[X[i]])]) continue;
                    X[o2++] = X[i];
                    X[o2++] = X[i + 1];
                    X[o2++] = X[i + 2];
                }
                if (o2 == X.size()) break;
                X.resize(o2);
            }
        }
    }
    m.ni = (UINT)X.size() / 3;
    if (!X.empty()) {
        if (FAILED(d->CreateIndexBuffer((UINT)X.size() * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &m.x, 0))) {
            m.x = 0;
            m.state = 1;
            return false;
        }
        if (SUCCEEDED(m.x->Lock(0, 0, &p, 0))) {
            memcpy(p, X.data(), X.size() * 2);
            m.x->Unlock();
        }
    }
    m.state = 2;
    static int said = 0;
    if (said++ < 4) Log("branch ends hidden in the leaves: tree %.1f high, %u of %u triangles stay", t->H, m.ni, nx - 2);
    return true;
} catch (...) { return false; }
template <class DRAW> static bool DrawTrim(IDirect3DDevice9* d, int prim, INT base, UINT first, UINT verts, UINT start, UINT tris, DRAW draw, HRESULT& hr) {
    if (base || first || !tris) return false;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    const bool strip = prim == D3DPT_TRIANGLESTRIP && st == 40;
    if (!strip && st != 52) {
        vb->Release();
        return false;
    }
    int skin = -1;
    for (int s = 0; s < 2 && skin < 0; s++) {
        IDirect3DBaseTexture9* t = 0;
        d->GetTexture(s, &t);
        if (t) {
            skin = SkinOf(t);
            if (skin >= (int)g_skin.size()) skin = -1;
            t->Release();
        }
    }
    bool done = false;
    if (skin >= 0) {
        const uint32_t h = g_skin[skin].hash, g = g_skin[skin].group;
        for (uint32_t z : g_hide)
            if (z == h) {
                hr = D3D_OK;
                done = true;
            }
        if (!done && !strip && (g & (TREE | OWN)) == TREE) {
            hr = D3D_OK;
            done = true;
        } // four trees hold extra flat leaves besides those that are grown anew

        if (!done && strip && (g & (TREE | OWN)) == TREE) {
            IDirect3DIndexBuffer9* ib = 0;
            d->GetIndices(&ib);
            if (ib) {
                static std::unordered_map<uint64_t, uint64_t> seen;
                static DWORD wiped;
                const DWORD now = GetTickCount();
                if (now - wiped > 1500) {
                    wiped = now;
                    seen.clear();
                    for (auto i = g_trim.begin(); i != g_trim.end();) {
                        if (now - i->second.used > 9000) {
                            if (i->second.x) i->second.x->Release();
                            i = g_trim.erase(i);
                        } else
                            ++i;
                    }
                }
                const uint64_t at =
                    ((uint64_t)(size_t)vb * 1099511628211ull ^ (uint64_t)(size_t)ib * 31) + ((uint64_t)of << 33) + ((uint64_t)start << 20) + tris;
                auto f = seen.find(at);
                if (f == seen.end()) {
                    uint64_t k = 0;
                    HeldMany(vb, of, 40, verts, ib, start, tris + 2, k);
                    f = seen.emplace(at, ((k * 31 + h) * 31 + tris) * 31 + start).first;
                }
                Trim& m = g_trim[f->second];
                m.used = now;
                if (!m.state) {
                    static DWORD last;
                    static int n;
                    if (last != now) {
                        last = now;
                        n = 0;
                    }
                    if (n++ < 2) TrimMake(d, m, g & 0xFFFF, vb, of, verts, ib, start, tris + 2);
                }
                if (m.state == 2) {
                    hr = D3D_OK;
                    if (m.x) {
                        d->SetIndices(m.x);
                        hr = draw(verts, m.ni);
                        d->SetIndices(ib);
                    }
                    done = true;
                }
                ib->Release();
            }
        }
    }
    vb->Release();
    return done;
}
template <class DRAW> static bool DrawHeld(IDirect3DDevice9* d, int prim, INT base, UINT first, UINT verts, UINT start, UINT tris, DRAW draw, HRESULT& hr) {
    if ((prim != D3DPT_TRIANGLELIST && prim != D3DPT_TRIANGLESTRIP) || !tris || base || first || g_fk.empty()) return false;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    if (st != 52 && st != 40) {
        vb->Release();
        return false;
    }
    FrondKind* k = 0;
    int stage = -1;
    IDirect3DBaseTexture9* old = 0;
    for (int s = 0; s < 2 && !k; s++) {
        IDirect3DBaseTexture9* t = 0;
        d->GetTexture(s, &t);
        if (!t) continue;
        const int q = SkinOf(t);
        if (q <= -100 && -100 - q < (int)g_fk.size()) {
            k = &g_fk[-100 - q];
            stage = s;
            old = t;
        } else
            t->Release();
    }
    bool done = false;
    IDirect3DIndexBuffer9* oi = 0;
    if (k && HasStyle(*k, st == 40) && HeldBody(*k) && SUCCEEDED(d->GetIndices(&oi)) && oi) {
        const bool strip = prim == D3DPT_TRIANGLESTRIP;
        const UINT nx = strip ? tris + 2 : tris * 3;
        struct Seen {
            UINT many;
            uint64_t key;
            UINT verts;
        };
        static std::unordered_map<uint64_t, Seen> seen;
        static DWORD wiped;
        const DWORD now = GetTickCount();
        if (now - wiped > 1500) {
            wiped = now;
            seen.clear();
            HeldTidy();
        } // the game may use a buffer's address again: looked at anew from time to time
        const uint64_t at = ((uint64_t)(size_t)vb * 1099511628211ull ^ (uint64_t)(size_t)oi * 31) + ((uint64_t)of << 33) + ((uint64_t)start << 20) + tris;
        auto f = seen.find(at);
        if (f == seen.end()) {
            Seen q = {0, 0, verts};
            q.many = HeldMany(vb, of, st, verts, oi, start, nx, q.key);
            q.key = q.key * 31 + k->hash;
            f = seen.emplace(at, q).first;
        }
        const UINT many = f->second.many;
        float c0[27 * 4] = {};
        if (many && HeldPic(d, *k) && SUCCEEDED(d->GetVertexShaderConstantF(0, c0, 3 * many))) {
            Held& h = g_held[f->second.key];
            h.used = now;
            int use[9];
            bool ok = true;
            for (UINT i = 0; i < many && ok; i++) {
                const float *c = c0 + 12 * i, r = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]) / g_farDetail;
                int u = stage == 0 ? 1 : r < k->nearD ? 0 : r < k->midD ? 1 : 2;
                if (stage == 0 && st == 40) u = r < k->nearD ? 0 : r < k->midD ? 1 : 2;
                u = std::min(2, u + 3 - g_detail);
                use[i] = c[9] > .9f && c[9] <= 1.5f ? -1 : u;
                if (use[i] >= 0) ok = HeldGrow(d, *k, h, u, vb, of, st, verts, oi, start, nx, strip) && HeldInst(d, h.l[u], st, i);
            }
            if (ok) {
                IDirect3DVertexDeclaration9* od = 0;
                d->GetVertexDeclaration(&od);
                IDirect3DVertexBuffer9* o1 = 0;
                UINT of1 = 0, st1 = 0;
                d->GetStreamSource(1, &o1, &of1, &st1);
                DWORD cull = 1;
                d->GetRenderState(D3DRS_CULLMODE, &cull);
                if (!g_frondDecl) {
                    const D3DVERTEXELEMENT9 e[] = {{0, 0, 7, 0, 0, 0},  {0, 8, 5, 0, 3, 0},  {0, 12, 7, 0, 5, 0}, {0, 20, 7, 0, 5, 1}, {0, 28, 5, 0, 5, 2},
                                                   {0, 32, 5, 0, 5, 3}, {0, 36, 7, 0, 5, 4}, {1, 0, 5, 0, 5, 5},  {0, 48, 6, 0, 5, 6}, D3DDECL_END()};
                    d->CreateVertexDeclaration(e, &g_frondDecl);
                }
                if (!g_stripDecl) {
                    const D3DVERTEXELEMENT9 e[] = {{0, 0, 7, 0, 0, 0},  {0, 8, 5, 0, 3, 0}, {0, 12, 7, 0, 5, 0}, {0, 20, 7, 0, 5, 1},
                                                   {0, 28, 7, 0, 5, 2}, {1, 0, 5, 0, 5, 3}, D3DDECL_END()};
                    d->CreateVertexDeclaration(e, &g_stripDecl);
                }
                float wind[36];
                const bool blow = st == 52 && !HasStyle(*k, 1) && g_curWind >= 0 && g_sway > 0 && SUCCEEDED(d->GetVertexShaderConstantF(g_curWind, wind, 9));
                d->SetVertexDeclaration(st == 52 ? g_frondDecl : g_stripDecl);
                d->SetTexture(stage, k->t);
                if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, 1);
                hr = D3D_OK;
                for (UINT i = 0; i < many; i++)
                    if (use[i] >= 0) {
                        Grown& l = h.l[use[i]];
                        if (blow) {
                            const float* c = c0 + 12 * i + 4;
                            Breeze(d, g_curWind, c[0] * 3.1f + c[1] * 1.7f + c[4] * 5.3f, 1);
                        }
                        d->SetStreamSource(0, l.b, 0, st);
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
                if (!g_heldDrawn++)
                    Log("first plant with modelled parts drawn: picture %08x, %u in one draw, %u triangles", k->hash, many, h.l[use[0] < 0 ? 0 : use[0]].ni);
            } else {
                static int said = 0;
                if (said < 8) {
                    said++;
                    Log("a plant with parts left as it is: picture %08x, vertex %u, %u triangles", k->hash, st, tris);
                }
            }
        }
    }
    if (oi) oi->Release();
    if (old) old->Release();
    vb->Release();
    return done;
}
