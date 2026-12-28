// Real 3D plant models: when the game draws a plant this file knows, its flat cards are replaced by a modelled mesh, in every
// pass (picture, sun shadow, depth), with the game's own shaders, light and wind.  The mesh uses the game's leaf vertex with a
// card size of 0, so each vertex stands exactly where the model has it.
#pragma once
// What each buffer / texture of the game is, once worked out.  Kept here, never on the object: some d3d9 layers return garbage from
// GetPrivateData.  An address is forgotten whenever the device makes a new object there (H_CVB, H_CT).
// The game keeps every detail level of a plant in ONE buffer, one after the other, so a buffer is known by place too.
static std::unordered_map<void*, std::vector<std::pair<UINT, int>>> g_known;
static bool Known(void* o, UINT at, int& k) {
    Lock l;
    auto i = g_known.find(o);
    if (i == g_known.end()) return false;
    for (auto& q : i->second)
        if (q.first == at) {
            k = q.second;
            return true;
        }
    return false;
}
static void Remember(void* o, UINT at, int k) {
    Lock l;
    auto& v = g_known[o];
    if (v.size() < 64) v.push_back({at, k});
}
static std::unordered_map<void*, std::vector<std::pair<uint64_t, int>>> g_grown;
static std::unordered_map<void*, int> g_lawn; // ground pictures: is it a lawn?
static void ForgetHeights(void*);
static void TreeSeen(const float*, float, int);
static void Forget(void* o) {
    Lock l;
    g_known.erase(o);
    g_grown.erase(o);
    g_lawn.erase(o);
    ForgetHeights(o);
}
struct Key {
    uint32_t hash, tris, mesh, group;
};
#include "grow.h"
static const uint32_t OWN = 0x80000000; // group of the plants that keep the game's own leaf picture
struct Model {
    uint32_t nv, ni;
    int shadow, farther;
    float dist;
    int next; /* next: a further part of the same plant */
    long at;
    IDirect3DVertexBuffer9 *b = 0, *inst[9] = {};
    IDirect3DIndexBuffer9* x = 0;
    IDirect3DVertexBuffer9 *rowB = 0, *rowI = 0;
    IDirect3DIndexBuffer9* rowX = 0;
    bool bad = false, rowBad = false;
    DWORD used = 0;
    size_t bytes = 0;
    int tree = -1, lv = 0, file = 0;
    bool lead = false;
    float top = .5f;
        /* the greatest share of the wind any of its corners takes */ /* the game has a simpler version of the same tree to fade into */ /* grown here instead
                                                                                                                                            of read from the
                                                                                                                                            file */
};
struct Skin {
    uint32_t hash, size, levels, group;
    long at;
    uint32_t len;
    IDirect3DTexture9* t = 0;
    bool bad = false;
    DWORD used = 0;
    int file = 0;
};
static int g_path[9];
static int g_files; // the model files in the pack: only what is on screen is read from it, the game has little memory to spare
static bool ReadPart(int file, long at, size_t n, std::vector<BYTE>& o) {
    o.resize(n);
    return PackPart(g_path[file], at, o.data(), n);
}
static std::vector<Key> g_key;
static std::vector<Model> g_model;
static std::vector<Skin> g_skin;
static std::vector<Species> g_species;
static std::vector<Bloom> g_bloom;
static std::vector<Tree> g_tree;
static IDirect3DVertexDeclaration9* g_decl;
int g_models = 1, g_detail = 3;
static float g_farDetail = 1.5f; /* how much farther than at first the full detail reaches */
static unsigned g_swaps;
static bool Data(const Model& m, std::vector<BYTE>& o) try { // the whole of it: vertices, triangles, wind groups
    static std::vector<BYTE> last;
    static int lt = -1, ll = -1;
    if (m.tree < 0) return ReadPart(m.file, m.at, (size_t)m.nv * 37 + (size_t)m.ni * 6, o);
    if (m.lv >= 10) {
        GrowBlooms(g_tree[m.tree], g_species[g_tree[m.tree].species], g_bloom[g_tree[m.tree].species], m.lv - 10, o);
        return o.size() == (size_t)m.nv * 37 + (size_t)m.ni * 6;
    }
    if (lt != m.tree || ll != m.lv) {
        GrowTree(g_tree[m.tree], g_species[g_tree[m.tree].species], m.lv, last);
        lt = m.tree;
        ll = m.lv;
    }
    o = last;
    return o.size() == (size_t)m.nv * 37 + (size_t)m.ni * 6;
} catch (...) { return false; }
static uint32_t Fnv(uint32_t h, const void* p, size_t n) {
    const BYTE* b = (const BYTE*)p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
static bool LoadModels(int path) { // may be called again for further files: they add to what is there; a file with a fault adds nothing
    if (g_files >= 9) return false;
    const int no = g_files;
    g_path[no] = path;
    PackFile file_(path), *f = &file_;
    if (!*f) return false;
    const long n = f->size;
    std::vector<Key> key;
    std::vector<Model> model;
    std::vector<Skin> skin;
    std::vector<Species> species;
    std::vector<Bloom> bloom;
    const int M = (int)g_model.size();
    const uint32_t Z = (uint32_t)g_species.size();
    uint32_t G = 0;
    for (auto& k : g_key)
        if (!(k.group & (TREE | OWN))) G = std::max(G, k.group);
    for (auto& k : g_skin)
        if (!(k.group & (TREE | OWN))) G = std::max(G, k.group);
    char g[4];
    uint32_t c[3];
    if (fread(g, 1, 4, f) != 4 || (memcmp(g, "P3D5", 4) && memcmp(g, "P3D6", 4)) || fread(c, 4, 3, f) != 3 || c[0] > 4096 || c[1] > 4096 || c[2] > 4096)
        return false;
    key.resize(c[0]);
    if (c[0] && fread(key.data(), 16, c[0], f) != c[0]) return false;
    for (uint32_t k = 0; k < c[1]; k++) {
        Model m;
        if (fread(&m, 24, 1, f) != 1 || !m.nv || m.nv > 65535 || m.ni > 1000000 || m.shadow < 0 || m.shadow >= (int)c[1] || m.farther >= (int)c[1] ||
            (m.next >= 0 && (m.next != (int)k + 1 || m.next >= (int)c[1])))
            return false;
        m.shadow += M;
        if (m.farther >= 0) m.farther += M;
        if (m.next >= 0) m.next += M;
        m.file = no;
        m.at = ftell(f);
        const long z = (long)(((size_t)m.nv * 37 + (size_t)m.ni * 6 + 3) & ~(size_t)3);
        if (z > n - m.at || fseek(f, z, SEEK_CUR)) return false;
        model.push_back(m);
    }
    for (uint32_t k = 0; k < c[2]; k++) {
        Skin s;
        if (fread(&s, 16, 1, f) != 1 || fread(&s.len, 4, 1, f) != 1) return false;
        s.file = no;
        s.at = ftell(f);
        if ((long)s.len > n - s.at || s.len > 8000000 || fseek(f, (long)s.len, SEEK_CUR)) return false;
        skin.push_back(s);
    }
    uint32_t sp = 0;
    if (fread(&sp, 4, 1, f) != 1 || sp > 256) return false;
    species.resize(sp);
    if (sp && fread(species.data(), sizeof(Species), sp, f) != sp) return false;
    bloom.resize(sp);
    if (g[3] == '6')
        for (auto& b : bloom) {
            uint32_t q[4];
            if (fread(&b, 4, 5, f) != 5 || fread(q, 4, 4, f) != 4) return false;
            for (int l = 0; l < 2; l++) {
                if (q[l * 2] > 2000 || q[l * 2 + 1] > 4000) return false;
                b.v[l].resize(q[l * 2]);
                b.x[l].resize(q[l * 2 + 1] * 3);
                if (q[l * 2] && fread(b.v[l].data(), 36, q[l * 2], f) != q[l * 2]) return false;
                if (q[l * 2 + 1] && fread(b.x[l].data(), 6, q[l * 2 + 1], f) != q[l * 2 + 1]) return false;
                for (WORD x : b.x[l])
                    if (x >= q[l * 2]) return false;
            }
        }
    for (auto& s : skin) {
        if ((s.group & TREE) && !(s.group & OWN)) {
            if ((s.group & 0xFFFF) >= sp) return false;
            s.group += Z;
        } else if (!(s.group & OWN))
            s.group += G;
    }
    for (auto& k : key) {
        if (k.mesh >= model.size() || !k.tris) return false;
        k.mesh += M;
        if (!(k.group & (TREE | OWN))) k.group += G;
    }
    for (auto& k : key)
        if (!(k.group & (TREE | OWN)))
            for (auto& o : g_key)
                if (o.hash == k.hash && o.tris == k.tris && !(o.group & (TREE | OWN))) o.hash = o.tris = 0xFFFFFFFF; // a newer version of the same bed
    auto add = [](auto& a, auto& b) { a.insert(a.end(), b.begin(), b.end()); };
    add(g_key, key);
    add(g_model, model);
    add(g_skin, skin);
    add(g_species, species);
    add(g_bloom, bloom);
    g_files++;
    return true;
}
// The game is a 32-bit program with little memory to spare: models not seen lately are let go once they add up, and none are
// loaded while the game itself is short of room (the plant is then drawn from its cards, as if it had no model).
#ifndef BUDGET
#define BUDGET 80
#endif
static size_t g_meshBytes;
static unsigned g_dropped;
static bool g_tight;
static void Drop(Model& m) {
    auto f = [](auto*& o) {
        if (o) {
            o->Release();
            o = 0;
        }
    };
    f(m.b);
    f(m.x);
    for (auto& i : m.inst) f(i);
    f(m.rowB);
    f(m.rowI);
    f(m.rowX);
    g_meshBytes -= m.bytes;
    m.bytes = 0;
    g_dropped++;
}
static void Tidy() {
    for (auto& s : g_skin)
        if (g_meshBytes > (size_t)BUDGET << 20 && s.t && GetTickCount() - s.used > 8000) {
            s.t->Release();
            s.t = 0;
            g_meshBytes -= s.len;
        }
    while (g_meshBytes > (size_t)BUDGET << 20) {
        const DWORD now = GetTickCount();
        Model* old = 0;
        for (auto& m : g_model)
            if (m.bytes && now - m.used > 2000 && (!old || now - m.used > now - old->used)) old = &m;
        if (!old) return;
        Drop(*old);
    }
}
static bool Room() {
    static DWORD at;
    static bool ok = true;
    const DWORD now = GetTickCount();
    if (!at || now - at > 500) {
        at = now ? now : 1;
        MEMORYSTATUSEX s = {sizeof s};
        ok = !GlobalMemoryStatusEx(&s) || s.ullAvailVirtual > ((ULONGLONG)300 << 20);
        if (!ok && !g_tight) {
            g_tight = true;
            Log("the game is short of memory: no further plant models for now (%u MB in use here)", (unsigned)(g_meshBytes >> 20));
        }
    }
    return ok && g_meshBytes < ((size_t)BUDGET * 3 / 2 << 20);
}
static bool Make(IDirect3DDevice9* d, Model& m) try {
    m.used = GetTickCount();
    if (m.b) return true;
    if (m.bad) return false;
    Tidy();
    if (!Room()) return false;
    void* p;
    m.bad = true;
    if (!g_decl) {
        const D3DVERTEXELEMENT9 e[] = {{0, 0, 7, 0, 0, 0},  {0, 8, 5, 0, 3, 0}, {0, 12, 6, 0, 5, 0}, {0, 16, 7, 0, 5, 1},
                                       {0, 24, 7, 0, 5, 2}, {1, 0, 5, 0, 5, 3}, {0, 32, 6, 0, 5, 4}, D3DDECL_END()};
        if (FAILED(d->CreateVertexDeclaration(e, &g_decl))) return false;
    }
    IDirect3DVertexBuffer9* b = 0;
    IDirect3DIndexBuffer9* x = 0;
    std::vector<BYTE> f;
    if (Data(m, f) && SUCCEEDED(d->CreateVertexBuffer(m.nv * 36, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b, 0)) &&
        SUCCEEDED(d->CreateIndexBuffer(m.ni * 6, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &x, 0)) && SUCCEEDED(b->Lock(0, 0, &p, 0))) {
        memcpy(p, f.data(), m.nv * 36);
        b->Unlock();
        {
            int t = 127;
            for (uint32_t i = 0; i < m.nv; i++) t = std::max(t, (int)f[i * 36 + 11]);
            m.top = t / 127.f - 1;
        }
        if (SUCCEEDED(x->Lock(0, 0, &p, 0))) {
            memcpy(p, f.data() + m.nv * 36, m.ni * 6);
            x->Unlock();
            m.b = b;
            m.x = x;
            m.bad = false;
            const size_t z = m.nv * 36 + m.ni * 6;
            m.bytes += z;
            g_meshBytes += z;
            return true;
        }
    }
    if (b) b->Release();
    if (x) x->Release();
    Log("could not make a plant model");
    return false;
} catch (...) { return false; }
// the small second stream: which plant of the draw each vertex belongs to
static bool MakeInst(IDirect3DDevice9* d, Model& m, UINT k) try {
    if (k > 8) return false;
    if (m.inst[k]) return true;
    if (!Room()) return false;
    std::vector<BYTE> f;
    IDirect3DVertexBuffer9* n = 0;
    void* p;
    if (!Data(m, f) || FAILED(d->CreateVertexBuffer(m.nv * 4, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &n, 0))) return false;
    if (FAILED(n->Lock(0, 0, &p, 0))) {
        n->Release();
        return false;
    }
    BYTE* q = (BYTE*)p;
    for (uint32_t i = 0; i < m.nv; i++) {
        *q++ = f[(size_t)m.nv * 36 + (size_t)m.ni * 6 + i];
        *q++ = 0;
        *q++ = 0;
        *q++ = (BYTE)k;
    }
    n->Unlock();
    m.inst[k] = n;
    m.bytes += m.nv * 4;
    g_meshBytes += m.nv * 4;
    return true;
} catch (...) { return false; }
// nine copies of a simple model in one buffer, so that plants standing far off are still drawn together, as the game does
#ifndef ROWS
#define ROWS 2600
#endif
static const UINT ROWMAX = ROWS;
static bool MakeRow(IDirect3DDevice9* d, Model& m) try {
    if (m.rowB) return true;
    if (m.rowBad || m.nv > ROWMAX || m.next >= 0 || !Room()) return false;
    m.rowBad = true;
    std::vector<BYTE> f;
    void* p;
    IDirect3DVertexBuffer9 *b = 0, *n = 0;
    IDirect3DIndexBuffer9* x = 0;
    bool ok = false;
    if (Data(m, f) && SUCCEEDED(d->CreateVertexBuffer(m.nv * 36 * 9, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b, 0)) &&
        SUCCEEDED(d->CreateVertexBuffer(m.nv * 4 * 9, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &n, 0)) &&
        SUCCEEDED(d->CreateIndexBuffer(m.ni * 6 * 9, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &x, 0)) && SUCCEEDED(b->Lock(0, 0, &p, 0))) {
        for (int c = 0; c < 9; c++) memcpy((BYTE*)p + c * m.nv * 36, f.data(), m.nv * 36);
        b->Unlock();
        const BYTE* w = f.data() + m.nv * 36 + m.ni * 6;
        const WORD* ix = (const WORD*)(f.data() + m.nv * 36);
        if (SUCCEEDED(n->Lock(0, 0, &p, 0))) {
            BYTE* q = (BYTE*)p;
            for (int c = 0; c < 9; c++)
                for (uint32_t i = 0; i < m.nv; i++) {
                    *q++ = w[i];
                    *q++ = 0;
                    *q++ = 0;
                    *q++ = (BYTE)c;
                }
            n->Unlock();
            if (SUCCEEDED(x->Lock(0, 0, &p, 0))) {
                WORD* q2 = (WORD*)p;
                for (int c = 0; c < 9; c++)
                    for (uint32_t i = 0; i < m.ni * 3; i++) *q2++ = (WORD)(ix[i] + c * m.nv);
                x->Unlock();
                ok = true;
            }
        }
    }
    if (ok) {
        m.rowB = b;
        m.rowI = n;
        m.rowX = x;
        m.rowBad = false;
        const size_t z = (m.nv * 40 + m.ni * 6) * 9;
        m.bytes += z;
        g_meshBytes += z;
        return true;
    }
    if (b) b->Release();
    if (n) n->Release();
    if (x) x->Release();
    return false;
} catch (...) { return false; }
static bool Make(IDirect3DDevice9* d, Skin& s) try {
    s.used = GetTickCount();
    if (s.t) return true;
    if (s.bad) return false;
    Tidy();
    if (!Room()) return false;
    s.bad = true;
    IDirect3DTexture9* t = 0;
    std::vector<BYTE> f;
    size_t need = 0;
    for (uint32_t l = 0, z = s.size; l < s.levels; l++, z /= 2) need += (size_t)z * z;
    if (need > s.len || !ReadPart(s.file, s.at, s.len, f)) return false;
    if (FAILED(d->CreateTexture(s.size, s.size, s.levels, 0, D3DFMT_DXT5, D3DPOOL_MANAGED, &t, 0))) return false;
    const BYTE* p = f.data();
    for (uint32_t l = 0, z = s.size; l < s.levels; l++, z /= 2) {
        D3DLOCKED_RECT r;
        if (FAILED(t->LockRect(l, &r, 0, 0))) {
            t->Release();
            return false;
        }
        for (uint32_t y = 0; y < z / 4; y++, p += z * 4) memcpy((BYTE*)r.pBits + y * r.Pitch, p, z * 4);
        t->UnlockRect(l);
    }
    s.t = t;
    s.bad = false;
    g_meshBytes += s.len;
    return true;
} catch (...) { return false; }
// Which model / skin an object of the game is: worked out once from its contents and kept on the object itself
static int ModelOf(IDirect3DVertexBuffer9* b, UINT at, UINT verts) {
    int k = -1;
    if (Known(b, at, k)) return k;
    D3DVERTEXBUFFER_DESC s;
    void* p;
    k = -1;
    if (SUCCEEDED(b->GetDesc(&s)) && s.Pool != D3DPOOL_DEFAULT && verts && at < s.Size && s.Size - at >= verts * 40 &&
        SUCCEEDED(b->Lock(0, 0, &p, D3DLOCK_READONLY))) {
        uint32_t h = 2166136261u, h2 = h;
        for (UINT i = 0; i < verts * 40; i += 40) {
            h2 = Fnv(Fnv(h2, (BYTE*)p + at + i, 8), (BYTE*)p + at + i + 12,
                     4); /* only the vertices in use: the game's buffers are often larger, with leftovers after them */
            h = Fnv(h, (BYTE*)p + at + i, 8);
        }
        b->Unlock();
        for (size_t i = 0; i < g_key.size(); i++)
            if (g_key[i].hash == (g_key[i].group == OWN ? h2 : h)) k = (int)i; /* the shape alone: colours of one plant differ in the rest */
    }
    Remember(b, at, k);
    return k;
}
static int HeldSkin(uint32_t);
static int PatchSkin(uint32_t);
static int PampasSkin(uint32_t); // -2 and below: one of the pampas grasses
static int SkinOf(IDirect3DBaseTexture9* b) {
    int k = -1;
    if (Known(b, 0, k)) return k;
    k = -1;
    if (b->GetType() == D3DRTYPE_TEXTURE) {
        IDirect3DTexture9* t = (IDirect3DTexture9*)b;
        D3DSURFACE_DESC s;
        D3DLOCKED_RECT r;
        t->GetLevelDesc(0, &s);
        const UINT rows = s.Format == D3DFMT_DXT1 || s.Format == D3DFMT_DXT3 || s.Format == D3DFMT_DXT5 ? (s.Height + 3) / 4 : s.Height;
        if (!(s.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) && s.Pool != D3DPOOL_DEFAULT && SUCCEEDED(t->LockRect(0, &r, 0, D3DLOCK_READONLY))) {
            uint32_t h = 2166136261u;
            for (UINT y = 0; y < rows; y++) h = Fnv(h, (BYTE*)r.pBits + y * r.Pitch, r.Pitch);
            t->UnlockRect(0);
            for (size_t i = 0; i < g_skin.size(); i++)
                if (g_skin[i].hash == h) k = (int)i;
            if (k < 0) k = PampasSkin(h);
            if (k < 0 && k > -2) k = HeldSkin(h);
            if (k == -1) k = PatchSkin(h);
        }
    }
    Remember(b, 0, k);
    return k;
}
static void Unknown(IDirect3DDevice9* d, IDirect3DVertexBuffer9* b, UINT at, UINT verts);
static bool SameTree(const Tree& a, const Tree& b) { // is a the simpler version of b?
    if (a.c.size() > b.c.size() * .85f || a.H < b.H * .82f || a.H > b.H * 1.08f) return false;
    float s = 0;
    for (auto& x : a.c) {
        float m = 1e9f;
        for (auto& y : b.c) {
            const V3 d = x.p - y.p;
            const float r = Dot(d, d) / (x.s * x.s);
            if (r < m) m = r;
        }
        s += sqrtf(m);
    }
    return s / a.c.size() < .45f;
}
static int TreeOf(IDirect3DVertexBuffer9* b, UINT at, UINT verts, uint32_t species) try {
    const uint64_t w = (uint64_t)at << 16 | species;
    {
        Lock l;
        auto i = g_grown.find(b);
        if (i != g_grown.end())
            for (auto& q : i->second)
                if (q.first == w) return q.second;
    }
    int k = -1;
    D3DVERTEXBUFFER_DESC s;
    void* p;
    Tree t;
    if (SUCCEEDED(b->GetDesc(&s)) && s.Pool != D3DPOOL_DEFAULT && verts && at < s.Size && s.Size - at >= verts * 40 &&
        SUCCEEDED(b->Lock(0, 0, &p, D3DLOCK_READONLY))) {
        const bool ok = ReadCards((BYTE*)p + at, verts, t);
        b->Unlock();
        if (ok) {
            t.species = species;
            t.hash = Fnv(2166136261u, t.c.data(), t.c.size() * sizeof(Card));
            for (size_t i = 0; i < g_key.size() && k < 0; i++)
                if (g_key[i].group == (TREE | species) && g_key[i].hash == t.hash) k = (int)i;
            if (k < 0 && g_tree.size() < 600) {
                const Species& z = g_species[species];
                const int m = (int)g_model.size(), tr = (int)g_tree.size();
                g_tree.push_back(t);
                // the game keeps a simpler version of most trees for the distance: it gets the very same grown tree
                int same = -1, less = -1;
                for (size_t i = 0; i < g_key.size(); i++)
                    if (g_key[i].group == (TREE | species)) {
                        const Model& w = g_model[g_key[i].mesh];
                        if (w.tree < 0 || w.tree == tr) continue;
                        const Tree& o = g_tree[w.tree];
                        if (g_key[i].tris != o.c.size() * 2) continue;
                        if (SameTree(t, o)) same = (int)g_key[i].mesh;
                        else if (SameTree(o, t))
                            less = (int)i;
                    }
                uint32_t mesh = m;
                if (same >= 0) {
                    mesh = same;
                    g_model[same].lead = true;
                } else {
                    for (int lv = 0; lv < 4; lv += 3) {
                        Model q = {};
                        q.tree = tr;
                        q.lv = lv;
                        TreeSize(t, z, lv, q.nv, q.ni);
                        q.shadow = m + 1;
                        q.farther = -1;
                        q.dist = t.H * 3.f + 20;
                        q.next = -1;
                        q.at = 0;
                        g_model.push_back(q);
                    }
                    {
                        const Bloom& b = g_bloom[species];
                        const size_t w = BloomSpots(t, z, b).size();
                        if (w) {
                            for (int l = 0; l < 2; l++) {
                                Model q = {};
                                q.tree = tr;
                                q.lv = 10 + l;
                                q.nv = (uint32_t)(w * b.v[l].size());
                                q.ni = (uint32_t)(w * b.x[l].size() / 3);
                                q.shadow = m + 1;
                                q.farther = -1;
                                q.dist = 8 + t.c[0].s * b.size * 110;
                                q.next = -1;
                                g_model.push_back(q);
                            }
                            g_model[m].next = m + 2;
                        }
                    } // its flowers: near and from afar
                    if (less >= 0) {
                        const uint32_t was = g_key[less].mesh;
                        g_model[m].lead = true;
                        for (auto& y : g_key)
                            if (y.mesh == was && (y.group & TREE)) y.mesh = m;
                    }
                }
                g_key.push_back({t.hash, (uint32_t)t.c.size() * 2, mesh, TREE | species});
                k = (int)g_key.size() - 1;
                Log("tree grown: species %u, %u clumps, %.1f high", species, (unsigned)t.c.size(), t.H);
            }
        }
    }
    Lock l;
    auto& v = g_grown[b];
    if (v.size() < 64) v.push_back({w, k});
    return k;
} catch (...) { return -1; }
// a line in the log for each kind of plant that has no model yet: which picture, how many clumps, how high
static void Unknown(IDirect3DDevice9* d, IDirect3DVertexBuffer9* b, UINT at, UINT verts) try {
    static std::vector<uint64_t> seen;
    static std::unordered_map<void*, UINT> done;
    if (seen.size() >= 150) return;
    {
        Lock l;
        auto i = done.find(b);
        if (i != done.end() && i->second == at + 1) return;
        if (done.size() > 4000) done.clear();
        done[b] = at + 1;
    }
    IDirect3DBaseTexture9* x = 0;
    d->GetTexture(1, &x);
    if (!x) return;
    uint32_t h = 0;
    UINT w = 0, e = 0;
    if (x->GetType() == D3DRTYPE_TEXTURE) {
        IDirect3DTexture9* t = (IDirect3DTexture9*)x;
        D3DSURFACE_DESC s;
        D3DLOCKED_RECT r;
        t->GetLevelDesc(0, &s);
        w = s.Width;
        e = s.Height;
        const UINT rows = s.Format == D3DFMT_DXT1 || s.Format == D3DFMT_DXT3 || s.Format == D3DFMT_DXT5 ? (s.Height + 3) / 4 : s.Height;
        if (!(s.Usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) && s.Pool != D3DPOOL_DEFAULT && SUCCEEDED(t->LockRect(0, &r, 0, D3DLOCK_READONLY))) {
            h = 2166136261u;
            for (UINT y = 0; y < rows; y++) h = Fnv(h, (BYTE*)r.pBits + y * r.Pitch, r.Pitch);
            t->UnlockRect(0);
        }
    }
    x->Release();
    if (!h) return;
    D3DVERTEXBUFFER_DESC s;
    void* p;
    Tree t;
    t.H = 0;
    if (SUCCEEDED(b->GetDesc(&s)) && s.Pool != D3DPOOL_DEFAULT && verts && at < s.Size && s.Size - at >= verts * 40 &&
        SUCCEEDED(b->Lock(0, 0, &p, D3DLOCK_READONLY))) {
        ReadCards((BYTE*)p + at, verts, t);
        b->Unlock();
    }
    const uint64_t k = (uint64_t)h << 16 | (uint64_t)(t.c.size() & 0xFFFF);
    for (auto q : seen)
        if (q == k) return;
    seen.push_back(k);
    Log("no model yet: picture %08x (%ux%u), %u clumps, %.1f high", h, w, e, (unsigned)t.c.size(), t.H);
} catch (...) {}
static int Bl(int w, float r) {
    return g_model[w].lv == 10 && (r > g_model[w].dist || g_detail < 3) ? w + 1 : w;
} // the flowers of a plant some way off are simple ones
// true: the plant was drawn as a model
template <class DRAW>
static bool DrawModel(IDirect3DDevice9* d, int prim, INT base, UINT first, UINT verts, UINT start, UINT tris, int kind, DRAW draw, HRESULT& hr) {
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    bool done = false;
    int k = st == 40 && !base && !first && !start && prim == D3DPT_TRIANGLELIST ? ModelOf(vb, of, verts) : -1;
    if (k < 0 && st == 40 && !base && !first && !start && prim == D3DPT_TRIANGLELIST && !g_species.empty())
        for (int s = 0; s < 2 && k < 0; s++) {
            IDirect3DBaseTexture9* t = 0;
            d->GetTexture(s, &t);
            if (t) {
                const int z = SkinOf(t);
                if (z >= 0 && z < (int)g_skin.size() && (g_skin[z].group & (TREE | OWN)) == TREE) k = TreeOf(vb, of, verts, g_skin[z].group & 0xFFFF);
                t->Release();
            }
        }
    if (k < 0 && kind == 1 && st == 40 && !base && !first && !start && prim == D3DPT_TRIANGLELIST) Unknown(d, vb, of, verts);
    if (k >= 0 && k < (int)g_key.size() && tris && tris % g_key[k].tris == 0 && tris / g_key[k].tris <= 9) {
        const Key key = g_key[k];
        const UINT many = tris / key.tris;
        int stage = -1, skin = -1;
        IDirect3DBaseTexture9* old = 0;
        const bool own = key.group == OWN;
        for (int s = 0; s < 2 && skin < 0 && !own; s++) {
            IDirect3DBaseTexture9* t = 0;
            d->GetTexture(s, &t);
            if (t) {
                skin = SkinOf(t);
                if (skin >= 0 && skin < (int)g_skin.size() && g_skin[skin].group == key.group) {
                    stage = s;
                    old = t;
                } else {
                    skin = -1;
                    t->Release();
                }
            }
        }
        if (skin >= 0 || own) {
            // which detail each plant gets: the game's own choice, or simpler when it stands far off; shadows take a simpler one
            int use[9];
            float part[9], away[9];
            bool ready = own || Make(d, g_skin[skin]);
            float c0[27 * 4] = {};
            const bool got = SUCCEEDED(d->GetVertexShaderConstantF(0, c0, 3 * many)), pos = got && kind == 1;
            for (UINT i = 0; i < many && ready; i++) {
                int u = (int)key.mesh;
                if (kind == 2) u = g_model[u].shadow;
                else
                    for (int z = g_detail; z < 3; z++)
                        if (g_model[u].farther >= 0) u = g_model[u].farther;
                if (pos && g_model[u].tree >= 0) TreeSeen(c0 + 12 * i, g_tree[g_model[u].tree].H, skin);
                if (pos) {
                    const float *q = c0 + 12 * i, r = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) / g_farDetail;
                    while (g_model[u].farther >= 0 && r > g_model[u].dist) u = g_model[u].farther;
                }
                away[i] = 0;
                if (pos) {
                    const float* q = c0 + 12 * i;
                    away[i] = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) / g_farDetail;
                }
                part[i] = 1;
                if (g_model[u].tree >= 0 && kind != 2) {
                    if (pos) {
                        const float *q = c0 + 12 * i, r = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) / g_farDetail, z = g_model[u].dist / (r > 1 ? r : 1);
                        part[i] = z < 1 ? powf(z, .8f) : 1;
                        if (part[i] < .48f) part[i] = .48f;
                    }
                    part[i] *= g_detail > 2 ? 1 : g_detail == 2 ? .62f : .38f;
                }
                use[i] = got && c0[12 * i + 9] > .9f && c0[12 * i + 9] <= 1.5f ? -1 : u; /* nearly faded out: the next detail level is already there */
                for (int w = u; w >= 0 && ready; w = g_model[w].next) {
                    const int e = Bl(w, away[i]);
                    ready = Make(d, g_model[e]) && (use[i] < 0 || (own && MakeRow(d, g_model[e])) || MakeInst(d, g_model[e], i));
                }
            }
            if (ready) {
                IDirect3DVertexDeclaration9* od = 0;
                d->GetVertexDeclaration(&od);
                IDirect3DVertexBuffer9* o1 = 0;
                UINT of1 = 0, st1 = 0;
                d->GetStreamSource(1, &o1, &of1, &st1);
                IDirect3DIndexBuffer9* oi = 0;
                d->GetIndices(&oi);
                DWORD cull = 1;
                d->GetRenderState(D3DRS_CULLMODE, &cull);
                float wind[36];
                const bool blow = g_curWind >= 0 && g_sway > 0 && SUCCEEDED(d->GetVertexShaderConstantF(g_curWind, wind, 9));
                d->SetVertexDeclaration(g_decl);
                if (!own) d->SetTexture(stage, g_skin[skin].t);
                if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, 1);
                hr = D3D_OK;
                int was = -1;
                for (UINT i = 0; i < many; i++) {
                    if (own && use[i] >= 0 &&
                        g_model[use[i]].nv <=
                            ROWMAX) { // simple ones: every neighbour in the list that uses the same model goes in one draw, all in the same phase of the breeze
                        UINT e = i + 1;
                        while (e < many && use[e] == use[i]) e++;
                        Model& m = g_model[use[i]];
                        if (MakeRow(d, m)) {
                            if (blow) Breeze(d, g_curWind, .37f, 1, m.top, .17f);
                            d->SetStreamSource(0, m.rowB, i * m.nv * 36, 36);
                            d->SetStreamSource(1, m.rowI, i * m.nv * 4, 4);
                            d->SetIndices(m.rowX);
                            hr = draw(m.nv * (e - i), m.ni * (e - i));
                            was = -1;
                            i = e - 1;
                            continue;
                        }
                        if (!MakeInst(d, m, i)) continue;
                    }
                    if (blow && use[i] >= 0) {
                        const float* q = c0 + 12 * i + 4;
                        float top = 0;
                        for (int w = use[i]; w >= 0; w = g_model[w].next) top = std::max(top, g_model[w].top);
                        Breeze(d, g_curWind, q[0] * 3.1f + q[1] * 1.7f + q[4] * 5.3f, 1, top, g_model[use[i]].tree >= 0 ? .23f : .17f);
                    } /* its turn and size: the same in every pass */
                    for (int w0 = use[i]; w0 >= 0; w0 = g_model[w0].next) {
                        const int w = Bl(w0, away[i]);
                        Model& m = g_model[w];
                        if (w != was) {
                            d->SetStreamSource(0, m.b, 0, 36);
                            d->SetIndices(m.x);
                            was = w;
                        }
                        d->SetStreamSource(1, m.inst[i], 0, 4);
                        {
                            UINT nv = m.nv, ni = m.ni;
                            if (part[i] < 1 && m.lv < 10) {
                                const UINT tw = (UINT)(m.nv / 9 * part[i]) + 1;
                                if (tw * 9 < nv) {
                                    nv = tw * 9;
                                    ni = tw * 8;
                                }
                            }
                            const bool hold = kind == 1 && got && m.tree >= 0 && g_model[use[i]].lead && c0[12 * i + 9] > .33f && c0[12 * i + 9] <= .9f;
                            if (hold) {
                                float z[4];
                                memcpy(z, c0 + 12 * i + 8, 16);
                                z[1] = .33f;
                                d->SetVertexShaderConstantF(3 * i + 2, z, 1);
                            }
                            hr = draw(nv, ni);
                            if (hold) d->SetVertexShaderConstantF(3 * i + 2, c0 + 12 * i + 8, 1);
                        }
                    }
                }
                if (blow) d->SetVertexShaderConstantF(g_curWind, wind, 9);
                if (cull != 1) d->SetRenderState(D3DRS_CULLMODE, cull);
                if (!own) d->SetTexture(stage, old);
                d->SetIndices(oi);
                d->SetStreamSource(1, o1, of1, st1);
                d->SetStreamSource(0, vb, of, st);
                if (od) d->SetVertexDeclaration(od);
                if (od) od->Release();
                if (o1) o1->Release();
                if (oi) oi->Release();
                done = true;
                if (!g_swaps++) Log("first 3D plant drawn: mesh %d x %u, skin %d, pass %d", use[0], many, skin, kind);
                static unsigned seen;
                if (!(seen >> key.group & 1) && key.group < 32) {
                    seen |= 1u << key.group;
                    Log("3D plant kind %u in use", key.group);
                }
            }
            if (old) old->Release();
        }
    }
    vb->Release();
    return done;
}
