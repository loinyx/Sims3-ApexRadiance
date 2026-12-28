// Plants whose parts the game holds in fixed places: tufts of grass, lily pads, sunflower heads (a holder: a point and two directions), and the
// leaves of palms and bananas (a bent strip).  Every part gives its place to a modelled one: set into the same holder, or bent along the same curve.
#pragma once
#pragma pack(push, 1)
struct PartV {
    float p[3], n[3], u, v, ao;
};
struct HeldV {
    short p[4];
    BYTE n[4];
    short t[4], s[4];
    BYTE x[4], z[4];
    short a[4];
    BYTE e[4];
    short q[2];
}; // 52 bytes, as the game has them
struct StripV {
    short p[4];
    BYTE n[4];
    short t[4], k[4], m[4];
    BYTE e[4];
}; // 40 bytes
#pragma pack(pop)
struct Part {
    int strip;
    float at[4]; /* the middle of the game's picture for it lies in here: u from, to, v from, to */
    float ref;   /* its reach in the holder the model was made for */
    int once;    /* several strips cross in one stalk: only the first counts */
    int fixed;
    std::vector<PartV> v[3];
    std::vector<WORD> x[3];
};
struct FrondKind {
    uint32_t hash = 0, size = 0, levels = 0, len = 0;
    long at = 0, body = 0;
    bool whole = false;
    float nearD = 20, midD = 50;
    std::vector<Part> part;
    IDirect3DTexture9* t = 0;
    bool bad = false;
    DWORD used = 0;
};
static V3 V3s(const short* a) {
    const float w = a[3] ? (float)a[3] : 1;
    return {a[0] / w, a[1] / w, a[2] / w};
}
static V3 V3b(const BYTE* a) { return {a[0] / 127.f - 1, a[1] / 127.f - 1, a[2] / 127.f - 1}; }
static BYTE Byt(float x) { return (BYTE)Clip((x + 1) * 127 + .5f, 0, 254); }
static bool HasStyle(const FrondKind& k, int strip) {
    for (auto& p : k.part)
        if (p.strip == strip) return true;
    return false;
}
// which of the models: those that fit the picture take turns
static const Part* PartFor(const FrondKind& k, int strip, float u, float v, int turn) {
    std::vector<const Part*> f;
    v -= floorf(v) + 1;
    for (auto& p : k.part)
        if (p.strip == strip && u >= p.at[0] && u <= p.at[1] && v >= p.at[2] && v <= p.at[3]) f.push_back(&p);
    return f.empty() ? 0 : f[turn % f.size()];
}
// one plant, from the vertices and triangles of the game's first; false: something in it is not known, the game draws it as before
static bool GrowHeld(const FrondKind& k, const BYTE* vb, UINT nv, int lod, std::vector<BYTE>& V, std::vector<WORD>& X) {
    V.clear();
    X.clear();
    const HeldV* g = (const HeldV*)vb;
    UINT i = 0;
    int turn = 0;
    while (i < nv && !g[i].e[3]) {
        UINT e = i;
        float u = 0, v = 0, far_ = 0;
        while (e < nv && !g[e].e[3] && !memcmp(g[e].a, g[i].a, 8) && !memcmp(g[e].x, g[i].x, 8) && g[e].e[1] == g[i].e[1]) {
            const float w = g[e].t[3] ? (float)g[e].t[3] : 1;
            u += g[e].t[0] / w;
            v += g[e].t[1] / w;
            const V3 p = V3s(g[e].p);
            far_ = fmaxf(far_, fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z))));
            e++;
        }
        const float n = (float)(e - i);
        const Part* p = PartFor(k, 0, u / n, v / n, turn + (int)g[i].e[1]);
        if (!p || far_ <= 0) return false;
        const auto& M = p->v[lod];
        const auto& I = p->x[lod];
        const size_t base = V.size() / 52;
        if (base + M.size() > 65000) break;
        const float s = far_ / p->ref;
        const V3 ax = Nz(V3b(g[i].x)), az = Nz(V3b(g[i].z)), ay = Cross(az, ax);
        float most = .05f;
        for (auto& q : M)
            for (float c : q.p) most = fmaxf(most, fabsf(c) * s);
        const float w = floorf(fminf(10000, 32000 / most));
        for (auto& q : M) {
            HeldV h = g[i];
            const V3 N = Nz(ax * q.n[0] + ay * q.n[1] + az * q.n[2]);
            for (int c = 0; c < 3; c++) h.p[c] = (short)lrintf(q.p[c] * s * w);
            h.p[3] = (short)w;
            h.n[0] = Byt(N.x);
            h.n[1] = Byt(N.y);
            h.n[2] = Byt(N.z);
            h.n[3] = 127;
            h.t[0] = (short)(q.u * 16384);
            h.t[1] = (short)(q.v * 16384);
            h.t[2] = (short)(Clip(q.ao, .08f, 1.9f) * 16384);
            h.t[3] = 16384;
            V.insert(V.end(), (BYTE*)&h, (BYTE*)&h + 52);
        }
        for (WORD x : I) X.push_back((WORD)(base + x));
        turn++;
        i = e;
    }
    return !X.empty();
}
static bool GrowStrips(const FrondKind& k, const BYTE* vb, UINT nv, const WORD* ix, UINT nx, bool strip, int lod, std::vector<BYTE>& V, std::vector<WORD>& X) {
    V.clear();
    X.clear();
    const StripV* g = (const StripV*)vb;
    std::vector<int> up(nv, -1);
    auto top = [&](int a) {
        while (up[a] != a) {
            up[a] = up[up[a]];
            a = up[a];
        }
        return a;
    };
    for (UINT i = 0; i + 2 < nx; i += strip ? 1 : 3) {
        const WORD a = ix[i], b = ix[i + 1], c = ix[i + 2];
        if (a == b || b == c || a == c) continue;
        if (a >= nv || b >= nv || c >= nv || g[a].e[3]) continue;
        for (WORD z : {a, b, c})
            if (up[z] < 0) up[z] = z;
        up[top(b)] = top(a);
        up[top(c)] = top(a);
    }
    std::vector<std::vector<int>> C;
    std::unordered_map<int, int> no;
    for (UINT i = 0; i < nv; i++)
        if (up[i] >= 0) {
            const int t = top(i);
            auto f = no.find(t);
            if (f == no.end()) {
                no[t] = (int)C.size();
                C.push_back({});
                f = no.find(t);
            }
            C[f->second].push_back((int)i);
        }
    auto uv = [&](int i, int c) { return g[i].t[c] / (g[i].t[3] ? (float)g[i].t[3] : 1); };
    struct Row {
        V3 l, m, r, n;
        float bend, q[2], qr[2], s;
    };
    std::vector<V3> roots;
    int turn = 0;
    float most = .05f;
    std::vector<V3> P;
    for (auto& c : C) {
        float u = 0, v = 0;
        for (int i : c) {
            u += uv(i, 0);
            v += uv(i, 1);
        }
        const Part* p = PartFor(k, 1, u / c.size(), v / c.size(), turn);
        if (!p) return false;
        if (p->fixed == 2) { // a whole plant in one model: where the game's strips stand, as tall as they are
            V3 lo = {1e9f, 1e9f, 1e9f}, hi = {-1e9f, -1e9f, -1e9f};
            float bx = 0, bz = 0, bw = 0;
            for (auto& o : C)
                for (int i : o) {
                    const V3 q = V3s(g[i].p);
                    lo = {fminf(lo.x, q.x), fminf(lo.y, q.y), fminf(lo.z, q.z)};
                    hi = {fmaxf(hi.x, q.x), fmaxf(hi.y, q.y), fmaxf(hi.z, q.z)};
                }
            for (auto& o : C)
                for (int i : o) {
                    const V3 q = V3s(g[i].p);
                    if (q.y < lo.y + (hi.y - lo.y) * .15f) {
                        bx += q.x;
                        bz += q.z;
                        bw++;
                    }
                }
            if (bw < 1) return false;
            const float cx = bx / bw, cz = bz / bw, H = hi.y - fmaxf(0, lo.y);
            const StripV& A = g[c[0]];
            const float bend = A.t[2] / (A.t[3] ? (float)A.t[3] : 1);
            const auto& T = p->v[lod];
            for (auto& q : T) {
                const V3 a = {cx + q.p[0] * H, q.p[1] * H, cz + q.p[2] * H}, N = {q.n[0], q.n[1], q.n[2]};
                P.push_back(a);
                most = fmaxf(most, fmaxf(fabsf(a.x), fmaxf(fabsf(a.y), fabsf(a.z))));
                StripV o = {};
                o.n[0] = Byt(N.x);
                o.n[1] = Byt(N.y);
                o.n[2] = Byt(N.z);
                o.n[3] = 127;
                o.t[0] = (short)(q.u * 16384);
                o.t[1] = (short)(q.v * 16384);
                o.t[2] = (short)(fmaxf(0, bend * Clip(q.p[1], 0, 1)) * 16384);
                o.t[3] = 16384;
                o.k[0] = o.t[0];
                o.k[1] = o.t[1];
                o.k[3] = 16384;
                for (int z = 0; z < 2; z++) o.m[z] = (short)(Clip(A.m[z] / (A.m[3] ? (float)A.m[3] : 1) + q.p[z * 2] * .1f, -1.9f, 1.9f) * 16384);
                o.m[3] = 16384;
                memcpy(o.e, A.e, 4);
                o.t[2] = o.t[2];
                V.insert(V.end(), (BYTE*)&o, (BYTE*)&o + 40);
            }
            for (WORD x : p->x[lod]) X.push_back(x);
            break;
        }
        std::vector<Row> R;
        size_t cols = 1;
        while (cols < c.size() && fabsf(uv(c[cols], 0) - uv(c[0], 0)) > .03f) cols++;
        if (cols < 2 || c.size() % cols) return false;
        for (size_t i = 0; i < c.size();) {
            const size_t e = i + cols;
            int a = c[i], b = c[i];
            for (size_t z = i; z < e; z++) {
                if (uv(c[z], 0) < uv(a, 0)) a = c[z];
                if (uv(c[z], 0) > uv(b, 0)) b = c[z];
            }
            Row w;
            w.l = V3s(g[a].p);
            w.r = V3s(g[b].p);
            w.m = e - i >= 3 ? V3s(g[c[(i + e) / 2]].p) : (w.l + w.r) * .5f;
            const StripV &A = g[a], &B = g[b];
            w.bend = A.t[2] / (A.t[3] ? (float)A.t[3] : 1);
            for (int z = 0; z < 2; z++) {
                w.q[z] = A.m[z] / (A.m[3] ? (float)A.m[3] : 1);
                w.qr[z] = B.m[z] / (B.m[3] ? (float)B.m[3] : 1);
            }
            R.push_back(w);
            i = e;
        }
        if (R.size() < 2) return false;
        if (uv(c.front(), 1) < uv(c.back(), 1)) std::reverse(R.begin(), R.end());
        if (p->once) { // a flower's stalk: two strips cross in it, the head sits exactly at their upper end; from there down to the ground
            const V3 tip = (R.back().l + R.back().r) * .5f, foot = (R[0].l + R[0].r) * .5f;
            bool in = false;
            for (auto& q : roots) {
                const V3 d = q - tip;
                in = in || Dot(d, d) < .0025f;
            }
            if (in) continue;
            roots.push_back(tip);
            const float a = turn * 2.2f, low = fminf(1, foot.y * 1.2f);
            const V3 ground = {foot.x * (1 - low * .75f) + .045f * cosf(a), -.04f, foot.z * (1 - low * .75f) + .045f * sinf(a)},
                     side = {.05f * cosf(a), 0, .05f * sinf(a)};
            Row u = R[0], w = R.back();
            auto put = [&](Row r, V3 m, float bend) {
                r.l = m - side;
                r.r = m + side;
                r.bend = bend;
                for (int z = 0; z < 2; z++) r.q[z] = r.qr[z] = (r.q[z] + r.qr[z]) * .5f;
                return r;
            };
            std::vector<Row> S;
            S.push_back(put(u, ground, 0));
            if (foot.y > .5f) {
                S.push_back(put(u, ground + (foot - ground) * .35f + V3{foot.x - ground.x, 0, foot.z - ground.z} * -.10f, u.bend * .35f));
                S.push_back(put(u, ground + (foot - ground) * .70f + V3{foot.x - ground.x, 0, foot.z - ground.z} * -.06f, u.bend * .75f));
            } else
                S.push_back(put(u, ground + (foot - ground) * .6f, u.bend * .6f));
            S.push_back(put(w, foot + (tip - foot) * .40f, w.bend));
            S.push_back(put(w, tip, w.bend));
            R.swap(S);
        }
        const int n = (int)R.size();
        std::vector<V3> M(n);
        float L = 0, wide = 0;
        for (int i = 0; i < n; i++) {
            M[i] = (R[i].l + R[i].r) * .5f;
            if (i) {
                const V3 d = M[i] - M[i - 1];
                L += sqrtf(Dot(d, d));
            }
            R[i].s = L;
            const V3 d = (R[i].r - R[i].l) * .5f;
            wide += sqrtf(Dot(d, d)) / n;
        }
        for (auto& r : R) r.s /= L > 0 ? L : 1;
        float face = 0;
        for (int i = 0; i < n; i++) {
            const V3 t = M[i < n - 1 ? i + 1 : i] - M[i ? i - 1 : 0];
            V3 z = Nz(Cross(R[i].r - R[i].l, t));
            if (i && Dot(z, R[i - 1].n) < 0) z = z * -1.f;
            R[i].n = z;
            const float q = sqrtf(M[i].x * M[i].x + M[i].z * M[i].z) + .01f;
            face += z.y - .6f * (z.x * M[i].x + z.z * M[i].z) / q;
        }
        if (face < 0)
            for (auto& r : R) r.n = r.n * -1.f; // the upper side looks to the sky and to the trunk
        const auto& T = p->v[lod];
        const size_t base = P.size();
        if (base + T.size() > 65000) break;
        auto mix = [](V3 a, V3 b, V3 c2, V3 d, float f) {
            const V3 A = (c2 - a) * .5f, B = (d - b) * .5f;
            const float f2 = f * f, f3 = f2 * f;
            return b * (2 * f3 - 3 * f2 + 1) + A * (f3 - 2 * f2 + f) + c2 * (3 * f2 - 2 * f3) + B * (f3 - f2);
        };
        for (auto& q : T) {
            const float s = q.p[2];
            int i = 0;
            while (i < n - 2 && s > R[i + 1].s) i++;
            const float f0 = (s - R[i].s) / fmaxf(1e-4f, R[i + 1].s - R[i].s), f = Clip(f0, 0, 1);
            const int h = i ? i - 1 : 0, j = i + 1, e = i + 2 < n ? i + 2 : n - 1;
            V3 m = mix(M[h], M[i], M[j], M[e], f);
            const V3 t = Nz(M[j] - M[i]);
            if (f0 != f) m = m + (M[j] - M[i]) * (f0 - f);
            V3 r = (R[i].r - R[i].l) * (1 - f) + (R[j].r - R[j].l) * f;
            r = Nz(r - t * Dot(r, t));
            V3 y = Nz(R[i].n * (1 - f) + R[j].n * f);
            y = Nz(y - r * Dot(y, r) - t * Dot(y, t));
            const float w = p->fixed ? 1.f : wide;
            const V3 a = m + (r * q.p[0] + y * q.p[1]) * w, N = Nz(r * q.n[0] + y * q.n[1] + t * q.n[2]);
            P.push_back(a);
            most = fmaxf(most, fmaxf(fabsf(a.x), fmaxf(fabsf(a.y), fabsf(a.z))));
            StripV o = {};
            o.n[0] = Byt(N.x);
            o.n[1] = Byt(N.y);
            o.n[2] = Byt(N.z);
            o.n[3] = 127;
            o.t[0] = (short)(q.u * 16384);
            o.t[1] = (short)(q.v * 16384);
            o.t[2] = (short)(fmaxf(0, R[i].bend * (1 - f) + R[j].bend * f) * 16384);
            o.t[3] = 16384;
            o.k[0] = o.t[0];
            o.k[1] = o.t[1];
            o.k[3] = 16384;
            const float c1 = Clip(q.p[0] * .5f + .5f, 0, 1);
            for (int z = 0; z < 2; z++)
                o.m[z] = (short)(Clip((R[i].q[z] * (1 - f) + R[j].q[z] * f) * (1 - c1) + (R[i].qr[z] * (1 - f) + R[j].qr[z] * f) * c1, -1.9f, 1.9f) * 16384);
            o.m[3] = 16384;
            memcpy(o.e, g[c[0]].e, 4);
            V.insert(V.end(), (BYTE*)&o, (BYTE*)&o + 40);
        }
        for (WORD x : p->x[lod]) X.push_back((WORD)(base + x));
        turn++;
    }
    const float w = floorf(fminf(10000, 32000 / most));
    for (size_t i = 0; i < P.size(); i++) {
        short* q = (short*)(V.data() + i * 40);
        q[0] = (short)lrintf(P[i].x * w);
        q[1] = (short)lrintf(P[i].y * w);
        q[2] = (short)lrintf(P[i].z * w);
        q[3] = (short)w;
    }
    return !X.empty();
}
