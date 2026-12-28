// After a strong gust a broken branch may lie under a tree: a limb with side twigs, with the leaves of the tree it came from.  It drops out of
// the crown, stays while the storm lasts and about an hour of the game longer.
#pragma once
struct NearTree {
    float x, y, z, H;
    int skin;
    float t0, t1, sz;
};
static std::vector<NearTree> g_near, g_tall; /* near: may lose a branch; tall: may be torn out, seen from further away */
struct Fallen {
    double x, z;
    float yaw, scale, high, left;
    int skin, shape;
    DWORD at;
    float gone;
};
struct Branches {
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    IDirect3DVertexBuffer9* vb = 0;
    UINT first[11] = {}, n[11] = {};
    bool bad = false;
    IDirect3DTexture9* soil = 0;
    std::vector<Fallen> all;
    DWORD last = 0, began = 0;
    float gust = 0;
};
static Branches g_br;
// a tree the storm has torn out: the game goes on believing that it stands
struct Down {
    double x, y, z;
    float H, t0, t1, sz, yaw;
    DWORD at;
    float missing;
    bool hit;
    int skin;
    float ground, rest, on, wy, wyaw, wtilt;
    int asked, step, roofed, away;
};
static std::vector<Down> g_downs;
static bool g_roofSeen = true;
static float DownAngle(const Down&, DWORD);
static float DownPlate(const Down& t) { return std::min(2.75f, std::max(1.f, t.H * .15f)); }
static void Sound(int, float);
static float g_branches = 1, g_branchTime = 60;
extern float g_stormRaw;
// a tree has just been drawn: where it stands, seen from the eye
static bool IsDown(const float*);
static void LitterDraw(IDirect3DDevice9*, State&, const float*);
static bool LitterAny();
static bool Damaged(double, double);
static void TreeSeen(const float* c, float H, int skin) {
    if (!g_downs.empty() && IsDown(c)) return;
    if (g_stormRaw < .3f) return;
    const float h = H * c[8];
    if (!(h > 3.5f && h < 60)) return;
    const float d = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    if (!(d < 230)) return;
    NearTree t = {c[0] + g_g.eyeW[0], c[1] + g_g.eyeW[1], c[2] + g_g.eyeW[2], h, skin, c[4], c[5], c[8]};
    auto add = [&](std::vector<NearTree>& v, size_t most) {
        if (v.size() >= most) return;
        for (auto& o : v)
            if (fabsf(o.x - t.x) < .3f && fabsf(o.z - t.z) < .3f) return;
        v.push_back(t);
    };
    if (d < 100 && g_branches > 0) add(g_near, 80);
    if (h >= 4.5f) add(g_tall, 200);
}
static bool BranchMake(IDirect3DDevice9* d) {
    auto& b = g_br;
    if (b.vb) return true;
    if (b.bad) return false;
    b.bad = true;
    const D3DVERTEXELEMENT9 e[] = {{0, 0, 2, 0, 0, 0}, {0, 12, 3, 0, 5, 0}, D3DDECL_END()};
    if (FAILED(d->CreateVertexShader(S_BranchVS, &b.vs)) || FAILED(d->CreatePixelShader(S_BranchPS, &b.ps)) || FAILED(d->CreateVertexDeclaration(e, &b.decl))) {
        Log("no broken branches: a shader was refused");
        return false;
    }
    std::vector<float> o;
    auto put = [&](V3 p, float u, float v, float s, float k) { o.insert(o.end(), {p.x, p.y, p.z, u, v, s, k}); };
    float sag = 0;
    for (int q = 0; q < 4; q++) {
        Rnd g = {(uint32_t)(q * 977 + 4242)};
        b.first[q] = (UINT)o.size() / 7;
        const float L = 1.9f + .35f * q;
        auto tube = [&](V3 a, V3 dir, float len, float r0, float r1, float bend, std::vector<V3>& line) {
            const int S = 5, N = 6;
            V3 p = a, t = Nz(dir);
            line.clear();
            std::vector<V3> ring[2];
            for (int s = 0; s <= S; s++) {
                const float f = s / (float)S, r = r0 + (r1 - r0) * f;
                const V3 x = Nz(Cross(t, {0, 1, .01f})), y = Cross(x, t);
                ring[1].clear();
                for (int i = 0; i < N; i++) {
                    const float w = i * 6.28319f / N;
                    ring[1].push_back(p + x * (cosf(w) * r) + y * (sinf(w) * r));
                }
                if (s)
                    for (int i = 0; i < N; i++) {
                        const int j = (i + 1) % N;
                        const float w = (i + .5f) * 6.28319f / N, sh = .72f + .38f * sinf(w) + g.U(-.07f, .07f), e = s == 1 && len > 1.2f ? 1.5f : 1;
                        put(ring[0][i], .31f + i * .17f, f, sh * e, 1);
                        put(ring[0][j], .48f + i * .17f, f, sh * e, 1);
                        put(ring[1][i], .31f + i * .17f, f + .21f, sh, 1);
                        put(ring[1][i], .31f + i * .17f, f + .21f, sh, 1);
                        put(ring[0][j], .48f + i * .17f, f, sh * e, 1);
                        put(ring[1][j], .48f + i * .17f, f + .21f, sh, 1);
                    }
                ring[0] = ring[1];
                line.push_back(p);
                t = Nz(t + V3{sag * (.4f + s * .4f), g.U(-.10f, .10f), bend + g.U(-.12f, .12f)});
                p = p + t * (len / S);
            }
        };
        auto on2 = [](const std::vector<V3>& l, float f) {
            f *= l.size() - 1;
            const int i = std::min((int)f, (int)l.size() - 2);
            return l[i] + (l[i + 1] - l[i]) * (f - i);
        };
        (void)on2;
        auto twig = [&](V3 a, V3 dir, float len) {
            V3 t = Nz(dir), f = Nz(V3{g.U(-.45f, .45f), 1, g.U(-.45f, .45f)}), x = Nz(Cross(f, t));
            f = Cross(t, x);
            const float W = len * .95f, ou = g.U() < .5f ? 0 : .5f, sh = g.U(.78f, 1.08f), dro = g.U(.1f, .3f);
            V3 r[3][3];
            for (int i = 0; i < 3; i++)
                for (int u = -1; u <= 1; u++) {
                    const float v = i * .5f;
                    V3 p = a + t * (len * v) + x * (W * .5f * u) - f * ((u ? 1 : 0) * W * .10f) - V3{0, dro * v * v * len * .5f, 0};
                    if (p.y < .01f) p.y = .01f + .02f * v;
                    r[i][u + 1] = p;
                }
            auto c = [&](int i, int u) {
                const float v = i * .5f;
                put(r[i][u], (ou + (.5f + .494f * (u - 1)) * .5f), (.994f - .988f * v) * .5f, sh * (.80f + .24f * v), 0);
            };
            for (int i = 0; i < 2; i++)
                for (int u = 0; u < 2; u++) {
                    c(i, u);
                    c(i, u + 1);
                    c(i + 1, u);
                    c(i + 1, u);
                    c(i, u + 1);
                    c(i + 1, u + 1);
                }
        };
        if (q == 3) {
            { // the plate of soil and roots, as it lies in the ground: the trunk stands on its middle, a man's length is about 1.  1 wood, 2 soil, 3 sod
                Rnd g = {99173};
                b.first[3] = (UINT)o.size() / 7;
                const int A = 64, R = 10;
                auto lump = [](float x, float z) {
                    return .5f * sinf(x * 5.1f + 1.3f * sinf(z * 3.7f)) * sinf(z * 4.6f + .7f + sinf(x * 4.1f)) +
                           .32f * sinf(x * 11.3f + z * 4.1f + 2) * sinf(z * 12.7f - x * 3.3f) + .18f * sinf(x * 23.f + 1) * sinf(z * 21.f + x * 5);
                };
                float jag[A];
                for (float& j : jag) j = g.U(-.045f, .045f);
                auto rim = [&](int a) {
                    a %= A;
                    const float w = a * 6.28319f / A;
                    return 1 + .09f * sinf(2 * w + .7f) + .06f * sinf(3 * w + 2) + .045f * sinf(5 * w + 1) + .03f * sinf(9 * w) + jag[a];
                };
                float low[A][R + 1];
                for (int a = 0; a < A; a++)
                    for (int r = 0; r <= R; r++) {
                        const float q = r / (float)R;
                        const float w = a * 6.28319f / A, x = cosf(w) * q, z = sinf(w) * q;
                        low[a][r] = -(.13f + .50f * (1 - q * q)) - .13f * lump(x, z) * (1.15f - .5f * q) - .05f * g.U() - (r == R ? .05f * g.U() : 0);
                    }
                for (int a = 0; a < A; a++) low[a][0] = -.66f;
                auto pt = [&](int a, int r) {
                    const float w = a % A * 6.28319f / A, q = r / (float)R * rim(a);
                    return V3{cosf(w) * q, low[a % A][r], sinf(w) * q};
                };
                auto tri = [&](V3 a, V3 b_, V3 c, float k, float s) {
                    const V3 n = Nz(Cross(b_ - a, c - a));
                    const float l = s * (.70f + .34f * fabsf(n.y * .6f - n.x * .5f + n.z * .35f) + g.U(-.05f, .06f));
                    auto w = [](V3 p, int i) { return i ? p.z * 1.15f + p.y * .55f : p.x * 1.15f + p.y * .75f; };
                    put(a, w(a, 0), w(a, 1), l, k);
                    put(b_, w(b_, 0), w(b_, 1), l, k);
                    put(c, w(c, 0), w(c, 1), l, k);
                };
                for (int a = 0; a < A; a++)
                    for (int r = 0; r < R; r++) {
                        tri(pt(a, r), pt(a + 1, r), pt(a + 1, r + 1), 2, 1);
                        tri(pt(a, r), pt(a + 1, r + 1), pt(a, r + 1), 2, 1);
                    }
                for (int a = 0; a < A; a++) {
                    const V3 p0 = pt(a, R), p1 = pt(a + 1, R), u0 = {p0.x * .98f, -.02f, p0.z * .98f}, u1 = {p1.x * .98f, -.02f, p1.z * .98f};
                    tri(p0, p1, u1, 2, .8f);
                    tri(p0, u1, u0, 2, .8f);
                    for (int r = 0; r < 3; r++) {
                        const float q0 = r / 3.f, q1 = (r + 1) / 3.f;
                        auto up = [&](V3 e, float q) {
                            const float x = e.x * q, z = e.z * q;
                            return V3{x, -.012f + .018f * lump(x * 1.7f, z * 1.7f) * (q < .99f), z};
                        };
                        const V3 a0 = up(u0, q0), a1 = up(u1, q0), b0 = up(u0, q1), b1 = up(u1, q1);
                        const float k = r == 0 ? 2 : 3, q = r == 0 ? .95f : .6f;
                        tri(a0, b1, a1, k, q);
                        tri(a0, b0, b1, k, q);
                    }
                }
                std::vector<V3> l, l2;
                for (int i = 0; i < 78; i++) {
                    const float w = i * 2.39996f, q = .25f + .75f * sqrtf(g.U());
                    const int a = (int)(w / 6.28319f * A) % A;
                    const float r0 = rim(a) * q * .92f;
                    const V3 at = {cosf(w) * r0, -(.14f + .40f * (1 - q * q)), sinf(w) * r0};
                    const bool big = i % 6 == 0;
                    const float len = big ? g.U(.75f, 1.35f) : g.U(.30f, .95f);
                    sag = big ? .035f : .10f;
                    tube(at, {cosf(w) * (.5f + q) + g.U(-.35f, .35f), -g.U(.35f, 1.2f), sinf(w) * (.5f + q) + g.U(-.35f, .35f)}, len,
                         big ? g.U(.055f, .085f) : g.U(.014f, .034f), big ? .012f : .004f, g.U(-.10f, .14f), l);
                    if (big)
                        for (int k = 0; k < 6; k++)
                            tube(on2(l, .28f + .13f * k), {cosf(w) * .7f + g.U(-.9f, .9f), -g.U(.0f, 1.f), sinf(w) * .7f + g.U(-.9f, .9f)}, g.U(.22f, .6f),
                                 .017f, .003f, g.U(-.1f, .1f), l2);
                }
                sag = .13f;
                for (int i = 0; i < 70; i++) {
                    const float w = g.U(0, 6.283f), q = .35f + .65f * sqrtf(g.U());
                    const int a = ((int)(w / 6.28319f * A)) % A;
                    const float r0 = rim(a) * q * .95f;
                    tube({cosf(w) * r0, -(.13f + .38f * (1 - q * q)), sinf(w) * r0},
                         {cosf(w) * .7f + g.U(-.7f, .7f), -g.U(.2f, 1.2f), sinf(w) * .7f + g.U(-.7f, .7f)}, g.U(.14f, .42f), .0075f, .002f, g.U(-.2f, .2f), l);
                }
                sag = 0;
                b.n[3] = (UINT)o.size() / 7 - b.first[3];
                b.first[4] = (UINT)o.size() / 7; // the hole: dark in the middle, loose soil around it, clods
                auto hole = [&](int a, float q) {
                    const float w = a % A * 6.28319f / A, e = rim(a + 7) * q * (q > 1 ? 1 + .05f * sinf(w * 7 + 2) : 1);
                    const float x = cosf(w) * e, z = sinf(w) * e;
                    return V3{x, q < .95f ? .012f : q < 1.15f ? .075f + .055f * lump(x, z) : q < 1.4f ? .035f + .02f * lump(z, x) : .008f, z};
                };
                for (int i = 0; i < 17; i++) {
                    const float w = g.U(0, 6.283f), e = g.U(.80f, 1.12f);
                    tube({cosf(w) * e, .02f, sinf(w) * e},
                         {-cosf(w) * g.U(.1f, .9f) + g.U(-.4f, .4f), g.U(.25f, .9f), -sinf(w) * g.U(.1f, .9f) + g.U(-.4f, .4f)}, g.U(.16f, .52f),
                         g.U(.012f, .042f), .004f, g.U(-.15f, .15f), l);
                } /* torn ends in the ground */
                const float Q[6] = {0, .55f, .93f, 1.08f, 1.34f, 1.62f}, K[5] = {.22f, .34f, .66f, 1.0f, .92f};
                for (int a = 0; a < A; a++)
                    for (int r = 0; r < 5; r++) {
                        const V3 p0 = hole(a, Q[r]), p1 = hole(a + 1, Q[r]), q0 = hole(a, Q[r + 1]), q1 = hole(a + 1, Q[r + 1]);
                        if (r == 4 && (a * 7) % 11 < 3) continue;
                        tri(p0, q1, p1, 2, K[r]);
                        tri(p0, q0, q1, 2, K[r]);
                    }
                for (int i = 0; i < 40; i++) {
                    const float w = g.U(0, 6.283f), r = g.U(1.0f, 2.3f), s = g.U(.03f, .13f) * (r < 1.6f ? 1.2f : .7f);
                    const V3 c = {cosf(w) * r, s * .4f, sinf(w) * r};
                    V3 v[6] = {{c.x + s, c.y, c.z},       {c.x - s * .8f, c.y, c.z + s * .2f}, {c.x, c.y + s * .8f, c.z},
                               {c.x, c.y - s * .4f, c.z}, {c.x + .1f * s, c.y, c.z + s},       {c.x, c.y, c.z - s}};
                    const int f[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {4, 3, 0}, {1, 3, 4}, {5, 3, 1}, {0, 3, 5}};
                    for (auto& t : f) tri(v[t[0]], v[t[1]], v[t[2]], 2, 1.05f);
                }
                b.n[4] = (UINT)o.size() / 7 - b.first[4];
                b.first[5] = (UINT)o.size() / 7;
                {
                    V3 v[6] = {{1, .1f, 0}, {-.8f, 0, .2f}, {.1f, .75f, 0}, {0, -.6f, .1f}, {.15f, 0, .9f}, {-.1f, .1f, -1}};
                    const int f[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {4, 3, 0}, {1, 3, 4}, {5, 3, 1}, {0, 3, 5}};
                    for (auto& t : f) tri(v[t[0]], v[t[1]], v[t[2]], 2, 1.05f);
                }
                b.n[5] = (UINT)o.size() / 7 - b.first[5]; // a clod
                b.first[6] = (UINT)o.size() / 7;
                for (int i = 0; i < 2; i++) {
                    const float w = i * 1.35f, x = cosf(w) * .5f, z = sinf(w) * .5f, y = .10f + .06f * i;
                    const V3 p[4] = {
                        {-x - z * .8f, -y, -z + x * .8f}, {x - z * .8f, y, z + x * .8f}, {x + z * .8f, -y, z - x * .8f}, {-x + z * .8f, y, -z - x * .8f}};
                    const float uo = i * .5f, uv[4][2] = {{uo + .01f, .49f}, {uo + .49f, .49f}, {uo + .49f, .01f}, {uo + .01f, .01f}};
                    for (int k : {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0}) put(p[k], uv[k][0], uv[k][1], .92f, 0);
                }
                b.n[6] = (UINT)o.size() / 7 - b.first[6];
                auto board = [&](V3 c, V3 u, V3 v, float a, float b_, float th, float k, float s) {
                    u = Nz(u);
                    V3 n = Nz(Cross(u, v));
                    v = Cross(n, u);
                    const V3 q[4] = {c - u * a - v * (b_ * g.U(.75f, 1)), c + u * (a * g.U(.7f, 1)) - v * b_, c + u * a + v * (b_ * g.U(.6f, 1)),
                                     c - u * (a * g.U(.8f, 1)) + v * b_};
                    const V3 h = n * th;
                    for (int f = 0; f < 2; f++) {
                        const V3 e = f ? h : h * -1;
                        tri(q[0] + e, q[f ? 1 : 2] + e, q[f ? 2 : 1] + e, k, s);
                        tri(q[0] + e, q[f ? 2 : 3] + e, q[f ? 3 : 2] + e, k, s);
                    }
                    for (int i = 0; i < 4; i++) {
                        const V3 p = q[i], r = q[(i + 1) & 3];
                        tri(p - h, r - h, r + h, k, s * .7f);
                        tri(p - h, r + h, p + h, k, s * .7f);
                    }
                }; // 1 raw wood, 2 what the roof is covered with
                b.first[7] = (UINT)o.size() / 7;
                { // where the trunk went through the roof: x up the slope, y out of it
                    float e[28];
                    for (float& q : e) q = g.U(.62f, 1.02f);
                    auto at = [&](int i, float q, float y) {
                        const float w = (i % 28) * 6.28319f / 28;
                        return V3{cosf(w) * e[i % 28] * q * 1.12f, y, sinf(w) * e[i % 28] * q * .86f};
                    };
                    for (int i = 0; i < 28; i++) { tri(at(i, 0, .035f), at(i + 1, .97f, .035f), at(i, .97f, .035f), 2, .07f); }
                    for (int i = 0; i < 46; i++) {
                        const float w = g.U(0, 6.283f), q = g.U(.80f, 1.22f);
                        const V3 c = {cosf(w) * q * 1.05f, g.U(.05f, .17f), sinf(w) * q * .84f};
                        board(c, {cosf(w) + g.U(-.6f, .6f), g.U(.05f, .75f), sinf(w) + g.U(-.6f, .6f)}, {-sinf(w), g.U(-.3f, .3f), cosf(w)}, g.U(.10f, .20f),
                              g.U(.07f, .13f), .011f, 2, g.U(.8f, 1.15f));
                    }
                    for (int i = 0; i < 7; i++) {
                        const float z = -.72f + .24f * i + g.U(-.04f, .04f), s = i & 1 ? 1.f : -1.f;
                        board({s * g.U(.45f, .80f), g.U(.02f, .12f), z}, {s * 1.f, g.U(.02f, .45f), g.U(-.15f, .15f)}, {0, .2f, 1}, g.U(.25f, .48f), .045f,
                              .035f, 1, g.U(.9f, 1.15f));
                    } // rafters
                    for (int i = 0; i < 34; i++) {
                        const float w = g.U(0, 6.283f), q = g.U(.45f, 1.05f);
                        tube({cosf(w) * q, .02f, sinf(w) * q * .85f}, {cosf(w) * g.U(-.6f, 1), g.U(.25f, 1.1f), sinf(w) * g.U(-.6f, 1)}, g.U(.10f, .42f),
                             g.U(.008f, .022f), .002f, g.U(-.1f, .1f), l);
                    }
                }
                b.n[7] = (UINT)o.size() / 7 - b.first[7];
                b.first[8] = (UINT)o.size() / 7;
                for (int i = 0; i < 44; i++) {
                    const float w = g.U(0, 6.283f), q = 1.5f * sqrtf(g.U());
                    const V3 c = {cosf(w) * q, g.U(.03f, .09f), sinf(w) * q};
                    if (i % 4)
                        board(c, {cosf(w * 3), g.U(-.18f, .18f), sinf(w * 3)}, {-sinf(w * 3), g.U(-.2f, .2f), cosf(w * 3)}, g.U(.09f, .19f), g.U(.06f, .12f),
                              .011f, 2, g.U(.8f, 1.15f));
                    else
                        board(c, {cosf(w * 5), g.U(-.12f, .2f), sinf(w * 5)}, {-sinf(w * 5), .1f, cosf(w * 5)}, g.U(.22f, .6f), .045f, .02f, 1,
                              g.U(.85f, 1.1f));
                }
                b.n[8] = (UINT)o.size() / 7 - b.first[8]; // what lies below
                b.first[9] = (UINT)o.size() / 7;
                board({0, 0, 0}, {1, .1f, 0}, {0, 0, 1}, 1, .68f, .07f, 2, 1);
                b.n[9] = (UINT)o.size() / 7 - b.first[9];
                b.first[10] = (UINT)o.size() / 7;
                board({0, 0, 0}, {1, 0, 0}, {0, 0, 1}, 1.6f, .16f, .10f, 1, 1);
                b.n[10] = (UINT)o.size() / 7 - b.first[10];
            } /* a tile, a splinter */
            break;
        }
        std::vector<V3> main, side;
        tube({-L * .5f, .05f, 0}, {1, .05f, .06f}, L, .052f, .014f, g.U(-.05f, .05f), main);
        auto on = [](const std::vector<V3>& l, float f) {
            f *= l.size() - 1;
            const int i = std::min((int)f, (int)l.size() - 2);
            return l[i] + (l[i + 1] - l[i]) * (f - i);
        };
        for (int s = 0; s < 5; s++) {
            const float f = .34f + .13f * s, h = s & 1 ? 1.f : -1.f;
            const V3 a = on(main, f);
            const float len = (1.05f - .13f * s) * g.U(.8f, 1.1f);
            tube(a, {.75f, g.U(.02f, .30f), h * g.U(.6f, 1.0f)}, len, .024f, .007f, -h * .05f, side);
            for (int k = 0; k < 5; k++) {
                const float v = .30f + .17f * k;
                twig(on(side, std::min(v, .98f)), {.7f + g.U(-.5f, .5f), g.U(-.05f, .45f), h * g.U(-.3f, 1.1f)}, g.U(.40f, .62f));
            }
        }
        for (int k = 0; k < 9; k++) {
            const float f = .42f + .065f * k;
            twig(on(main, std::min(f, .98f)), {.8f, g.U(.05f, .6f), g.U(-.9f, .9f)}, g.U(.42f, .64f));
        }
        b.n[q] = (UINT)o.size() / 7 - b.first[q];
    }
    void* p;
    if (FAILED(d->CreateVertexBuffer((UINT)o.size() * 4, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &b.vb, 0))) {
        b.vb = 0;
        return false;
    }
    if (FAILED(b.vb->Lock(0, 0, &p, 0))) {
        b.vb->Release();
        b.vb = 0;
        return false;
    }
    memcpy(p, o.data(), o.size() * 4);
    b.vb->Unlock();
    if (!b.soil && SUCCEEDED(d->CreateTexture(256, 256, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &b.soil,
                                              0))) { // earth, drawn by hand: crumbs, pits, pebbles, threads of root.  Half bright is the plain colour
        const int N = 256;
        std::vector<float> c(N * N * 3);
        Rnd g = {7717};
        float gr[4][65][65];
        const int F[4] = {8, 16, 32, 64};
        for (int o_ = 0; o_ < 4; o_++)
            for (int y = 0; y <= F[o_]; y++)
                for (int x = 0; x <= F[o_]; x++) gr[o_][y][x] = (x == F[o_]) ? gr[o_][y][0] : (y == F[o_]) ? gr[o_][0][x] : g.U();
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float v = 0;
                const float am[4] = {.30f, .27f, .26f, .24f};
                for (int o_ = 0; o_ < 4; o_++) {
                    const float X = x * F[o_] / (float)N, Y = y * F[o_] / (float)N;
                    const int i = (int)X, j = (int)Y;
                    float a = X - i, b_ = Y - j;
                    a = a * a * (3 - 2 * a);
                    b_ = b_ * b_ * (3 - 2 * b_);
                    auto& G = gr[o_];
                    v += am[o_] * ((G[j][i] * (1 - a) + G[j][i + 1] * a) * (1 - b_) + (G[j + 1][i] * (1 - a) + G[j + 1][i + 1] * a) * b_ - .5f);
                }
                v = .5f + v * .95f + g.U(-.075f, .075f);
                if (v < .36f) v -= .10f;
                for (int q = 0; q < 3; q++) c[(y * N + x) * 3 + q] = v * (q == 0 ? 1.03f : q == 1 ? 1 : .95f);
            }
        auto dot = [&](float px, float py, float r, float R_, float G_, float B_, bool stone) {
            for (int y = (int)(py - r - 2); y <= py + r + 2; y++)
                for (int x = (int)(px - r - 2); x <= px + r + 2; x++) {
                    const float dx = x - px, dy = y - py, e = sqrtf(dx * dx + dy * dy);
                    const float a = std::min(1.f, std::max(0.f, r - e + .5f));
                    float* w = &c[(((y % N + N) % N) * N + ((x % N + N) % N)) * 3];
                    if (stone && a <= 0 && e < r + 2 && dy > 0)
                        for (int q = 0; q < 3; q++) w[q] *= .80f;
                    const float s = stone ? 1 + .22f * (-dy - dx * .5f) / r : 1;
                    const float C[3] = {R_, G_, B_};
                    for (int q = 0; q < 3; q++) w[q] += (C[q] * s - w[q]) * a;
                }
        };
        for (int i = 0; i < 46; i++) {
            const float t = g.U(.55f, .95f);
            dot(g.U(0, 256), g.U(0, 256), 1.2f + 3.6f * g.U() * g.U(), t * 1.0f, t * 1.05f, t * 1.15f, true);
        }
        for (int i = 0; i < 34; i++) {
            float x = g.U(0, 256), y = g.U(0, 256), w = g.U(0, 6.28f);
            const float t = g.U(.75f, 1.0f);
            const int n = 20 + (int)(g.U() * 70);
            for (int k = 0; k < n; k++) {
                dot(x, y, .75f * (1 - .6f * k / n), t * 1.05f, t * .95f, t * .80f, false);
                x += cosf(w);
                y += sinf(w);
                w += g.U(-.28f, .28f);
            }
        }
        std::vector<float> bl(N * N, .30f), b2;
        for (int i = 0; i < 5200; i++) {
            float x = g.U(0, 256), y = g.U(0, 256);
            const float w = 1.2f + g.U(-.75f, .75f), t = g.U(.32f, .88f);
            const int n = 7 + (int)(g.U() * 9);
            for (int k = 0; k < n; k++) {
                const float s = t * (.62f + .38f * k / n);
                const int X = ((int)x % N + N) % N, Y = ((int)y % N + N) % N;
                bl[Y * N + X] = s;
                if (k < n / 2) bl[Y * N + (X + 1) % N] = s * .8f;
                x += cosf(w);
                y += sinf(w);
            }
        } // and turf, seen from above
        std::vector<float> c2;
        int n = N;
        for (UINT m = 0; m < b.soil->GetLevelCount(); m++) {
            D3DLOCKED_RECT r;
            if (SUCCEEDED(b.soil->LockRect(m, &r, 0, 0))) {
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++) {
                        int q[3];
                        for (int k = 0; k < 3; k++) q[k] = (int)(255 * std::min(1.f, std::max(0.f, c[(y * n + x) * 3 + k])));
                        ((DWORD*)((char*)r.pBits + y * r.Pitch))[x] =
                            (DWORD)(255 * std::min(1.f, std::max(0.f, bl[y * n + x]))) << 24 | q[0] << 16 | q[1] << 8 | q[2];
                    }
                b.soil->UnlockRect(m);
            }
            if (n > 1) {
                b2.assign(n / 2 * (n / 2), 0);
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++) b2[y / 2 * (n / 2) + x / 2] += bl[y * n + x] * .25f;
                bl = b2;
                c2.assign(n / 2 * (n / 2) * 3, 0);
                for (int y = 0; y < n; y++)
                    for (int x = 0; x < n; x++)
                        for (int k = 0; k < 3; k++) c2[(y / 2 * (n / 2) + x / 2) * 3 + k] += c[(y * n + x) * 3 + k] * .25f;
                c = c2;
                n /= 2;
            }
        }
    }
    b.bad = false;
    Log("broken branches: ready (%u triangles each)", b.n[0] / 3);
    return true;
}
// once a frame: raw is how strong the storm is, whether shown or not
static void BranchFrame(float dt, float raw) {
    auto& b = g_br;
    static uint32_t seed = GetTickCount() | 1;
    static Rnd g = {seed};
    const DWORD now = GetTickCount();
    if (raw < .05f) b.began = 0;
    else if (!b.began && raw > .8f)
        b.began = now | 1;
    const bool peak = g_gust > 1.22f && b.gust <= 1.22f;
    b.gust = g_gust;
    if (peak && b.began && now - b.began > 4000 && now - b.last > (DWORD)(11000 / std::max(.1f, g_branches)) && !g_near.empty() && b.all.size() < 12 &&
        (b.all.empty() || g.U() < .6f)) {
        const NearTree& t = g_near[(size_t)(g.U() * .9999f * g_near.size())];
        int same = 0;
        for (auto& o : b.all) same += (o.x - t.x) * (o.x - t.x) + (o.z - t.z) * (o.z - t.z) < t.H * t.H * .5;
        if (same < 2) {
            const float w = atan2f(.6f, .8f) + g.U(-1.3f, 1.3f), r = std::min(6.5f, std::max(1.6f, t.H * g.U(.20f, .50f)));
            Fallen f;
            f.x = t.x + cosf(w) * r;
            f.z = t.z + sinf(w) * r;
            f.yaw = atan2f(.6f, .8f) + g.U(-.9f, .9f);
            f.scale = std::min(1.75f, std::max(.75f, t.H / 8.5f)) * g.U(.85f, 1.15f);
            f.high = t.H * .45f;
            f.left = g_branchTime * g.U(.72f, 1);
            f.skin = t.skin;
            f.shape = (int)(g.U() * 2.999f);
            f.at = now;
            f.gone = 0;
            b.all.push_back(f);
            b.last = now;
            Sound(1 + (int)(g.U() * 2.999f), 60);
            static int said = 0;
            if (said++ < 12) Log("a branch breaks off: tree %.0f m high at %.0f %.0f, %u lie on the ground", t.H, t.x, t.z, (unsigned)b.all.size());
        }
    }
    for (size_t i = 0; i < b.all.size();) {
        auto& f = b.all[i];
        if (raw < .05f && !Damaged(f.x, f.z)) f.left -= dt;
        f.gone = f.left < 4 ? 1 - f.left / 4 : 0;
        if (f.left <= 0) {
            b.all[i] = b.all.back();
            b.all.pop_back();
        } else
            i++;
    }
    static DWORD pressed = 0;
    if (g_show > .5f && now - pressed > 4000) {
        pressed = now;
        for (auto& f : b.all)
            if (now - f.at > 900 && f.left > 6)
                for (int k = -3; k <= 3; k++)
                    TreadStamp((float)f.x + cosf(f.yaw) * k * .28f * f.scale, (float)f.z + sinf(f.yaw) * k * .28f * f.scale, cosf(f.yaw), sinf(f.yaw), now, 0);
    }
    g_near.clear();
    g_tall.clear();
}
// v: the view and the map, as the blades have them.  The ground map and the map of colours are still in place
// what flies about: earth as the roots come up, leaves and mud as the crown strikes the ground.  Each piece's way is worked out from its number and the time
// alone
static void Roofing(IDirect3DDevice9* d) {
    const float w[4] = {.42f, .29f, .165f, 1}, t[4] = {.115f, .115f, .125f, 1};
    d->SetPixelShaderConstantF(0, w, 1);
    d->SetPixelShaderConstantF(2, t, 1);
}
static void Earthen(IDirect3DDevice9* d) {
    const float w[4] = {.30f, .205f, .135f, 1}, s[4] = {.105f, .070f, .046f, 1};
    d->SetPixelShaderConstantF(0, w, 1);
    d->SetPixelShaderConstantF(2, s, 1);
}
static void DownBurst(IDirect3DDevice9* d, const Down& t, DWORD now) {
    if (!t.at || (now - t.at > 16000 && (t.away || hypot(t.x - g_g.eyeW[0], t.z - g_g.eyeW[2]) > 70))) return;
    auto& g = g_g;
    auto& b = g_br;
    const float s = (now - t.at) * .001f, R = DownPlate(t), dx = cosf(t.yaw), dz = sinf(t.yaw), ox = (float)(t.x - g.C[0]), oz = (float)(t.z - g.C[2]);
    const bool leaf = t.skin >= 0 && Make(d, g_skin[t.skin]);
    bool earth = true;
    int was = 0;
    const float lay = t.rest > 0 ? t.rest : 1.29f;
    const bool house = t.on > 0;
    const int step = s > 17 ? 6 : 1;
    for (int i = 0; i < (house ? 330 : 230); i += step) {
        Rnd r = {(uint32_t)(i * 7919 + 131)};
        r.U();
        const int k = i < 44 ? 0 : i < 72 ? 1 : i < 150 ? 2 : i < 230 ? 3 : i < 295 ? 4 : 5;
        if (k == 2 && !leaf) continue;
        if (k >= 4 && !g_roofSeen) continue;
        const float t0 = k == 3   ? 3.3f + 8.f * powf(r.U(), 1.7f)
                         : k == 0 ? (i < 14 ? 1.68f + .10f * r.U() : 1.95f + 1.35f * r.U())
                                  : 3.75f + .07f * r.U(),
                    q = s - t0;
        if (q < 0) continue;
        float x, z, h0, vx, vz, vy, G, size;
        if (k == 0) {
            const float w = t.yaw + 3.14159f + r.U(-1.7f, 1.7f), e = R * r.U(.75f, 1.05f), v = r.U(.5f, 2.3f);
            x = cosf(w) * e;
            z = sinf(w) * e;
            h0 = .05f + (t0 - 1.68f) * .5f * R * std::max(0.f, -cosf(w - t.yaw));
            vx = cosf(w) * v;
            vz = sinf(w) * v;
            vy = r.U(1.6f, 4.6f);
            G = 9.8f;
            size = r.U(.07f, .25f);
        } else if (k == 3) {
            const float w = r.U(0, 6.283f), e = R * r.U(.45f, 1.f), lx = cosf(w) * e, lz = sinf(w) * e, ly = -R * r.U(.15f, .40f),
                        a = DownAngle(t, t.at + (DWORD)(t0 * 1000)), h_ = R * .62f, X = h_ + (lx - h_) * cosf(a) + ly * sinf(a);
            h0 = ly * cosf(a) - (lx - h_) * sinf(a);
            if (h0 < .15f) continue;
            x = dx * X - dz * lz;
            z = dz * X + dx * lz;
            vx = -dx * r.U(0, .5f);
            vz = -dz * r.U(0, .5f);
            vy = 0;
            G = 9.8f;
            size = r.U(.018f, .075f);
        } // what goes on crumbling
        else if (k >= 4) {
            const float w = r.U(0, 6.283f), v = r.U(.6f, 3.8f);
            x = dx * (t.on - .3f) + cosf(w) * .6f;
            z = dz * (t.on - .3f) + sinf(w) * .6f;
            h0 = (float)(t.wy - t.ground);
            vx = cosf(w) * v - dx * 1.1f;
            vz = sinf(w) * v - dz * 1.1f;
            vy = r.U(1.8f, 5.6f);
            G = 9.8f;
            size = k == 4 ? r.U(.10f, .19f) : r.U(.08f, .26f);
        } // tiles and splinters
        else if (k == 1) {
            if (house) continue;
            const float l = t.H * r.U(.30f, .95f), e = t.H * .10f * r.U(-1, 1), v = (e < 0 ? -1 : 1) * r.U(1.f, 4.2f);
            x = dx * l - dz * e;
            z = dz * l + dx * e;
            h0 = .05f;
            vx = -dz * v + dx * r.U(-1, 1);
            vz = dx * v + dz * r.U(-1, 1);
            vy = r.U(2.f, 5.2f);
            G = 9.8f;
            size = r.U(.06f, .17f);
        } else {
            const float l0 = t.H * r.U(.42f, 1.06f), l = l0 * sinf(lay), e = t.H * r.U(-.30f, .30f), v = (e < 0 ? -1 : 1) * r.U(.8f, 4.4f);
            x = dx * l - dz * e;
            z = dz * l + dx * e;
            h0 = r.U(.1f, .16f * t.H) + l0 * cosf(lay);
            vx = -dz * v + dx * r.U(-.6f, 2.4f);
            vz = dx * v + dz * r.U(-.6f, 2.4f);
            vy = r.U(1.8f, 5.6f);
            G = 0;
            size = r.U(.28f, .62f);
        }
        float h, run;
        bool lies = false;
        if (G > 0) {
            const float T = (vy + sqrtf(vy * vy + 2 * G * h0)) / G;
            lies = q > T;
            run = std::min(q, T);
            h = lies ? 0 : h0 + vy * q - .5f * G * q * q;
        } else {
            const float D = 2.1f, fall = 1.55f;
            run = (1 - expf(-D * q)) / D;
            h = h0 + (vy + fall) * run - fall * q;
            if (h <= .06f) {
                h = .06f;
                lies = true;
            }
        }
        float wx = 0, wz = 0;
        if (k == 2) {
            const float u = std::min(q, 2.6f);
            wx = WINDX * .55f * u;
            wz = WINDZ * .55f * u;
        }
        const float fades = r.U(), left = t.away || i % 6 ? 1 - std::min(1.f, std::max(0.f, (s - (9.5f + 4.5f * fades)) / 1.5f)) : 1.f;
        if (left <= 0) continue;
        x += ox + vx * run + wx;
        z += oz + vz * run + wz;
        if (fabsf(x) > HALF - 3 || fabsf(z) > HALF - 3) continue;
        const float spin = lies ? r.U(-.25f, .25f) : r.U(-7, 7) * q, turn = r.U(0, 6.28f) + (lies ? 0 : r.U(-3, 3) * q);
        const float c[12] = {x, z, h, size * left * std::min(1.f, .4f + q * 8), cosf(turn), sinf(turn), 0, 1, cosf(spin), sinf(spin), 0, .02f};
        d->SetVertexShaderConstantF(5, c, 3);
        if (k >= 4 && was != k) {
            was = k;
            Roofing(d);
        }
        if (earth != (k != 2)) {
            earth = k != 2;
            const float p[4] = {0, 1 / .336f, earth && b.soil ? 1.f : 0, 0};
            d->SetPixelShaderConstantF(1, p, 1);
            d->SetTexture(0, earth ? b.soil : g_skin[t.skin].t);
        }
        o_dp2(d, D3DPT_TRIANGLELIST, b.first[k == 2 ? 6 : k == 4 ? 9 : k == 5 ? 10 : 5], b.n[k == 2 ? 6 : k == 4 ? 9 : k == 5 ? 10 : 5] / 3);
    }
    if (was) Earthen(d);
}
static void BranchDraw(IDirect3DDevice9* d, State& k, const float* v) {
    auto& b = g_br;
    if ((b.all.empty() && g_downs.empty() && !LitterAny()) || !BranchMake(d)) return;
    auto& g = g_g;
    const DWORD now = GetTickCount();
    bool on = false;
    auto begin = [&] {
        if (on) return;
        on = true;
        k.R(D3DRS_ZENABLE, 1);
        k.R(D3DRS_ZWRITEENABLE, 1);
        k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        k.R(D3DRS_ALPHABLENDENABLE, 0);
        k.R(D3DRS_ALPHATESTENABLE, 0);
        k.R(D3DRS_CULLMODE, 1);
        k.R(D3DRS_COLORWRITEENABLE, 7);
        k.R(D3DRS_STENCILENABLE, 0);
        o_svs2(d, b.vs);
        d->SetPixelShader(b.ps);
        d->SetVertexDeclaration(b.decl);
        d->SetStreamSourceFreq(0, 1);
        d->SetStreamSourceFreq(1, 1);
        d->SetStreamSource(0, b.vb, 0, 28);
        d->SetVertexShaderConstantF(0, v, 4);
        d->SetVertexShaderConstantF(4, v + 16, 1);
        k.Plain(0, 2);
        k.S(0, D3DSAMP_MIPFILTER, 2);
        d->SetTexture(1, g.col);
        k.Plain(1, 2);
        d->SetTexture(D3DVERTEXTEXTURESAMPLER0, g.map);
        const float bark[4] = {.25f, .195f, .145f, 1};
        d->SetPixelShaderConstantF(0, bark, 1);
        const float soil[4] = {.105f, .070f, .046f, 1};
        d->SetPixelShaderConstantF(2, soil, 1);
    };
    auto told = [&](double y) {
        const float c8[4] = {y > -900 ? (float)(y - g.C[1]) : -1000.f, 0, 0, 0};
        d->SetVertexShaderConstantF(8, c8, 1);
    };
    told(-1000);
    for (auto& f : b.all) {
        const float x = (float)(f.x - g.C[0]), z = (float)(f.z - g.C[2]);
        if (fabsf(x) > HALF - 3 || fabsf(z) > HALF - 3 || f.skin < 0 || f.skin >= (int)g_skin.size() || g_show < .02f || !Make(d, g_skin[f.skin])) continue;
        begin();
        const float a = std::min(1.f, (now - f.at) * .001f / .95f), up = f.high * (1 - a * a), yaw = f.yaw + (1 - a) * 1.1f,
                    gone = std::max(f.gone, 1 - g_show), drift = (1 - a) * 1.6f;
        const float c[8] = {x - WINDX * drift, z - WINDZ * drift, up - .12f * f.gone, f.scale, cosf(yaw), sinf(yaw), (1 - a) * .55f, 0};
        d->SetVertexShaderConstantF(5, c, 2);
        const float c7[4] = {1, 0, 0, .09f};
        d->SetVertexShaderConstantF(7, c7, 1);
        const float p[4] = {gone, 1 / .336f, 0, 0};
        d->SetPixelShaderConstantF(1, p, 1);
        d->SetTexture(0, g_skin[f.skin].t);
        o_dp2(d, D3DPT_TRIANGLELIST, b.first[f.shape], b.n[f.shape] / 3);
    }
    for (auto& t : g_downs) {
        const float x = (float)(t.x - g.C[0]), z = (float)(t.z - g.C[2]);
        if (fabsf(x) > HALF - 3 || fabsf(z) > HALF - 3) continue;
        begin();
        const float a = DownAngle(t, now), R = DownPlate(t), up = std::min(1.f, a / .5f);
        if (!(a > .004f)) continue;
        told(t.ground != 0 ? t.ground : t.y);
        const float bark[4] = {.30f, .205f, .135f, 1};
        d->SetPixelShaderConstantF(0, bark, 1);
        const float p[4] = {0, 1 / .336f, b.soil ? 1.f : 0, 0};
        d->SetPixelShaderConstantF(1, p, 1);
        d->SetTexture(0, b.soil);
        k.S(0, D3DSAMP_ADDRESSU, 1);
        k.S(0, D3DSAMP_ADDRESSV, 1);
        k.S(0, D3DSAMP_MIPFILTER, 2);
        k.S(0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
        k.S(0, D3DSAMP_MAXANISOTROPY, 4);
        float c[12] = {x, z, 0, R * std::min(1.f, .12f + 1.1f * up), cosf(t.yaw), sinf(t.yaw), 0, 1, 1, 0, 0, .03f};
        d->SetVertexShaderConstantF(5, c, 3);
        o_dp2(d, D3DPT_TRIANGLELIST, b.first[4], b.n[4] / 3); // the hole
        c[3] = R;
        c[8] = cosf(a);
        c[9] = sinf(a);
        c[10] = R * .62f;
        c[11] = .02f;
        d->SetVertexShaderConstantF(5, c, 3);
        o_dp2(d, D3DPT_TRIANGLELIST, b.first[3], b.n[3] / 3);
        DownBurst(d, t, now);
        if (t.on > 0 && (!t.at || now - t.at > 3730)) { /* the hole itself is painted on the roof: roof.h */
            Roofing(d);
            float q[12] = {x + cosf(t.yaw) * (t.on - 1.9f) - sinf(t.yaw) * .4f,
                           z + sinf(t.yaw) * (t.on - 1.9f) + cosf(t.yaw) * .4f,
                           0,
                           1,
                           cosf(t.yaw + 2),
                           sinf(t.yaw + 2),
                           0,
                           1,
                           1,
                           0,
                           0,
                           .02f};
            d->SetVertexShaderConstantF(5, q, 3);
            o_dp2(d, D3DPT_TRIANGLELIST, b.first[8], b.n[8] / 3);
            Earthen(d);
        }
    }
    if (LitterAny()) {
        begin();
        LitterDraw(d, k, v);
    }
    d->SetVertexShaderConstantF(8, v + 32, 1);
}
