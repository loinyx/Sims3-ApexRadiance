// Shingles that the storm tears off: each one that goes missing on the roof is seen to flap, break loose and tumble away with the wind.
#pragma once
struct Tile {
    float lx, lz, p[3], v[3], h[3], u[3], w[3], site[3], n[3], uv[2], ua[2], us[2], t, flap, q;
    int state;
    IDirect3DBaseTexture9* tex;
};
static std::vector<Tile> g_tiles;
static IDirect3DVertexShader9* g_tileVS = 0;
static IDirect3DPixelShader9* g_tilePS = 0;
static bool g_tileBad = false;
static float Sat(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float Frac(float x) { return x - floorf(x); }
static float Hash1(float x, float y) {
    float a = Frac(x * .1031f), b = Frac(y * .1031f), c = a;
    const float k = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
    a += k;
    b += k;
    c += k;
    return Frac((a + b) * c);
}
static float Vn(float x, float y) {
    const float i = floorf(x), j = floorf(y);
    float f = x - i, g = y - j;
    f = f * f * (3 - 2 * f);
    g = g * g * (3 - 2 * g);
    const float a = Hash1(i, j), b = Hash1(i + 1, j), c = Hash1(i, j + 1), d = Hash1(i + 1, j + 1);
    return (a + (b - a) * f) * (1 - g) + (c + (d - c) * f) * g;
}
// every shingle of the roof, and how far the damage must have come for it to go: the same reckoning as in the colours (roof.hlsl)
static void RoofCells(const std::vector<const std::vector<RoofV>*>& all, const Hurt& H, std::vector<Cell>& out) {
    out.clear();
    const float ROW = .185f, TAB = .31f;
    for (auto* m : all)
        for (size_t i = 0; i + 2 < m->size(); i += 3) {
            const RoofV* V = &(*m)[i];
            const float n[3] = {V->nx, V->ny, V->nz};
            float h[3] = {1, 0, 0};
            if (n[1] <= .995f) {
                const float l = sqrtf(n[0] * n[0] + n[2] * n[2]);
                h[0] = -n[2] / l;
                h[1] = 0;
                h[2] = n[0] / l;
            }
            float u[3] = {h[1] * n[2] - h[2] * n[1], h[2] * n[0] - h[0] * n[2], h[0] * n[1] - h[1] * n[0]};
            if (u[1] < 0)
                for (float& e : u) e = -e;
            const float pl = V->x * n[0] + V->y * n[1] + V->z * n[2], key = floorf(V->key + .5f) * 3.7f + H.seed;
            float a[3], s[3];
            for (int k = 0; k < 3; k++) {
                a[k] = V[k].x * h[0] + V[k].y * h[1] + V[k].z * h[2];
                s[k] = V[k].x * u[0] + V[k].y * u[1] + V[k].z * u[2];
            }
            const float D = (a[1] - a[0]) * (s[2] - s[0]) - (a[2] - a[0]) * (s[1] - s[0]);
            if (fabsf(D) < 1e-6f) continue;
            const float a0 = std::min(a[0], std::min(a[1], a[2])), a1 = std::max(a[0], std::max(a[1], a[2])), s0 = std::min(s[0], std::min(s[1], s[2])),
                        s1 = std::max(s[0], std::max(s[1], s[2]));
            if (a1 - a0 > 60 || s1 - s0 > 60) continue;
            for (float r = floorf(s0 / ROW); r <= s1 / ROW; r += 1) {
                const float off = Hash1(r, 3.1f) * TAB, S = (r + .5f) * ROW;
                if (S < s0 || S > s1) continue;
                for (float c = floorf((a0 + off) / TAB); c <= (a1 + off) / TAB; c += 1) {
                    const float A = (c + .5f) * TAB - off, b1 = ((A - a[0]) * (s[2] - s[0]) - (a[2] - a[0]) * (S - s[0])) / D,
                                b2 = ((a[1] - a[0]) * (S - s[0]) - (A - a[0]) * (s[1] - s[0])) / D;
                    if (b1 < 0 || b2 < 0 || b1 + b2 >= 1) continue;
                    Cell q;
                    for (int k = 0; k < 3; k++) {
                        q.P[k] = n[k] * pl + h[k] * A + u[k] * S;
                        q.h[k] = h[k];
                        q.u[k] = u[k];
                        q.n[k] = n[k];
                    }
                    const float x = q.P[0] + q.P[1] * .37f + H.seed, z = q.P[2] + q.P[1] * .61f + H.seed, big = Vn(x * .42f, z * .42f),
                                mid = Vn(x * 1.35f + 7, z * 1.35f + 7);
                    float grow = Sat((big * .68f + mid * .32f - .60f) * 5.5f) * .88f + .010f, now = 0;
                    for (auto& b : H.blows)
                        for (int j = 0; j < 2; j++)
                            if (b.p[j][3] > 0) {
                                const float R = b.p[j][3], v[3] = {q.P[0] - b.p[j][0], q.P[1] - b.p[j][1], q.P[2] - b.p[j][2]},
                                            e = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / R, al = v[0] * b.dx + v[2] * b.dz,
                                            sd = hypotf(v[0] - b.dx * al, v[2] - b.dz * al);
                                now = std::max(now, Sat(1.55f - e * .80f));
                                if (al > -R * 2.6f && al < R * 3.4f) now = std::max(now, .72f * Sat(1 - sd / (R * .95f)));
                                grow = std::max(grow, .80f * Sat(1.75f - e * .42f) * Sat(.25f + mid * 1.1f));
                            }
                    const float t = Hash1(c + key, r * 1.7f + key * .3f);
                    q.hit = t < now;
                    q.E = q.hit ? 0 : grow > 0 ? t / grow : 9;
                    if (q.E > 1) {
                        const float g2 = Sat((big * .68f + mid * .32f - .37f) * 4.8f) * .97f;
                        q.E = g2 > 0 ? 1 + t / g2 : 9;
                        if (q.E > 2) continue;
                    }
                    for (int k = 0; k < 2; k++) {
                        auto U = [&](const RoofV& w) { return k ? w.v : w.u; };
                        const float d1 = U(V[1]) - U(V[0]), d2 = U(V[2]) - U(V[0]);
                        q.uv[k] = U(V[0]) + d1 * b1 + d2 * b2;
                        q.ua[k] = (d1 * (s[2] - s[0]) - d2 * (s[1] - s[0])) / D;
                        q.us[k] = (d2 * (a[1] - a[0]) - d1 * (a[2] - a[0])) / D;
                    }
                    out.push_back(q);
                }
            }
        }
    std::sort(out.begin(), out.end(), [](const Cell& x, const Cell& y) { return x.E < y.E; });
}
static Rnd g_tileRnd = {0x51ed270b};
static void TileOff(const Hurt& h, const Cell& c, IDirect3DBaseTexture9* tex, const float* from) {
    if (g_tiles.size() >= 160) {
        size_t o = 0;
        bool any = false;
        for (size_t i = 0; i < g_tiles.size(); i++)
            if (g_tiles[i].state == 2 && (!any || g_tiles[i].t > g_tiles[o].t)) {
                o = i;
                any = true;
            }
        if (!any) return;
        Rel(g_tiles[o].tex);
        g_tiles[o] = g_tiles.back();
        g_tiles.pop_back();
    }
    Tile t = {};
    t.lx = h.x;
    t.lz = h.z;
    for (int k = 0; k < 3; k++) {
        t.p[k] = t.site[k] = c.P[k];
        t.h[k] = c.h[k];
        t.u[k] = c.u[k];
        t.n[k] = c.n[k];
    }
    memcpy(t.uv, c.uv, 24);
    t.tex = tex;
    if (tex) tex->AddRef();
    t.q = g_tileRnd.U();
    t.flap = from ? 0 : g_tileRnd.U(.5f, 1.5f);
    t.state = from ? 1 : 0;
    for (int k = 0; k < 3; k++) t.w[k] = g_tileRnd.U(-1, 1);
    const float l = sqrtf(t.w[0] * t.w[0] + t.w[1] * t.w[1] + t.w[2] * t.w[2]) + .01f, s = g_tileRnd.U(5, 15) / l;
    for (float& e : t.w) e *= s;
    if (from) {
        float d = 0;
        for (int k = 0; k < 3; k++) {
            t.v[k] = c.P[k] - from[k];
            d += t.v[k] * t.v[k];
        }
        d = g_tileRnd.U(1.5f, 5) / (sqrtf(d) + .3f);
        for (float& e : t.v) e *= d;
        t.v[1] = fabsf(t.v[1]) + g_tileRnd.U(2.5f, 6);
    }
    g_tiles.push_back(t);
}
static void TileTurn(float* v, const float* w, float dt) {
    const float a = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (a < 1e-4f) return;
    const float x = w[0] / a, y = w[1] / a, z = w[2] / a, c = cosf(a * dt), s = sinf(a * dt), d = (x * v[0] + y * v[1] + z * v[2]) * (1 - c);
    const float r[3] = {v[0] * c + (y * v[2] - z * v[1]) * s + x * d, v[1] * c + (z * v[0] - x * v[2]) * s + y * d,
                        v[2] * c + (x * v[1] - y * v[0]) * s + z * d};
    memcpy(v, r, 12);
}
static void TilesFrame(float dt) {
    for (size_t i = 0; i < g_tiles.size();) {
        auto& t = g_tiles[i];
        t.t += dt;
        Hurt* h = 0;
        for (auto& o : g_hurts)
            if (o.x == t.lx && o.z == t.lz) h = &o;
        bool gone = !h || (t.state != 2 && t.t > 70);
        const float wind = 2.2f + 7.5f * g_storm * g_gust;
        if (!gone && t.state == 0) {
            const float a = t.t / t.flap, th = a * a * (.75f + .55f * sinf(t.t * 23 + t.q * 40) * (.4f + .6f * a));
            if (a >= 1) {
                t.state = 1;
                const float up[3] = {t.u[0] * cosf(th) - t.n[0] * sinf(th), t.u[1] * cosf(th) - t.n[1] * sinf(th), t.u[2] * cosf(th) - t.n[2] * sinf(th)};
                for (int k = 0; k < 3; k++) {
                    t.p[k] = t.site[k] + t.u[k] * .09f + t.n[k] * .03f - up[k] * .09f;
                    t.u[k] = up[k];
                    t.v[k] = t.n[k] * g_tileRnd.U(1.8f, 3.6f);
                }
                t.v[0] += h->wx * wind * .35f;
                t.v[2] += h->wz * wind * .35f;
                t.v[1] += g_tileRnd.U(1.8f, 4.6f);
            }
        } else if (!gone && t.state == 1) {
            const float k = std::min(1.f, dt * (1.1f + .7f * t.q)), lift = 1.2f * sinf(t.t * 5 + t.q * 30);
            t.v[0] += (h->wx * wind - t.v[0]) * k;
            t.v[2] += (h->wz * wind - t.v[2]) * k;
            t.v[1] += (-5.2f + lift * 1.4f - t.v[1] * .55f) * dt;
            for (int c = 0; c < 3; c++) t.p[c] += t.v[c] * dt;
            TileTurn(t.h, t.w, dt);
            TileTurn(t.u, t.w, dt);
            if (t.p[1] < .05f) {
                t.p[1] = .05f;
                t.state = 2;
                t.t = 0;
                const float l = sqrtf(t.h[0] * t.h[0] + t.h[2] * t.h[2]) + 1e-3f;
                t.h[0] /= l;
                t.h[2] /= l;
                t.h[1] = 0;
                t.u[0] = -t.h[2];
                t.u[1] = 0;
                t.u[2] = t.h[0];
            } else if (t.p[1] < -3 || fabsf(t.p[0]) > 120 || fabsf(t.p[2]) > 120)
                gone = true;
        }
        if (gone) {
            Rel(t.tex);
            t = g_tiles.back();
            g_tiles.pop_back();
        } else
            i++;
    }
}
static void TilesClear() {
    for (auto& t : g_tiles) Rel(t.tex);
    g_tiles.clear();
}
// drawn with the roof it comes from; c: the way from the lot to the picture
static void TilesDraw(IDirect3DDevice9* d, State& k, const Hurt& h, const float* c, const float* eye, float w, float hh) {
    if (g_tileBad || g_tiles.empty()) return;
    if (!g_tilePS && (FAILED(d->CreateVertexShader(S_TileVS, &g_tileVS)) || FAILED(d->CreatePixelShader(S_TilePS, &g_tilePS)))) {
        g_tileBad = true;
        Log("flying shingles cannot be shown");
        return;
    }
    static std::vector<RoofV> v;
    v.clear();
    IDirect3DBaseTexture9* tex = 0;
    for (auto& t : g_tiles)
        if (t.lx == h.x && t.lz == h.z) {
            if (!tex) tex = t.tex;
            const float shrink = 1, grown = 1 + .22f * (t.state == 0 ? t.t / t.flap : 1), A = .150f * shrink * grown, B = .120f * shrink * grown;
            float U[3], P[3];
            if (t.state == 0) {
                const float a = t.t / t.flap, th = a * a * (.75f + .55f * sinf(t.t * 23 + t.q * 40) * (.4f + .6f * a));
                for (int q = 0; q < 3; q++) {
                    U[q] = t.u[q] * cosf(th) - t.n[q] * sinf(th);
                    P[q] = t.site[q] + t.u[q] * .09f + t.n[q] * .03f - U[q] * .09f;
                }
            } else {
                memcpy(U, t.u, 12);
                memcpy(P, t.p, 12);
            }
            const float N[3] = {t.h[1] * U[2] - t.h[2] * U[1], t.h[2] * U[0] - t.h[0] * U[2], t.h[0] * U[1] - t.h[1] * U[0]};
            const float back = (N[0] * (eye[0] - P[0]) + N[1] * (eye[1] - P[1]) + N[2] * (eye[2] - P[2])) * (N[1] * 0 + 1),
                        shade = (.62f + .5f * fabsf(N[1])) * (back * (t.state == 1 ? 1 : (N[1] >= 0 ? 1.f : -1.f)) > 0 ? 1.f : 1.75f) *
                                (t.state == 1 ? 1.12f : 1.f);
            RoofV q[4];
            for (int i = 0; i < 4; i++) {
                const float a = i & 1 ? 1.f : -1.f, b = i & 2 ? 1.f : -1.f;
                q[i].x = P[0] + t.h[0] * A * a + U[0] * B * b;
                q[i].y = P[1] + t.h[1] * A * a + U[1] * B * b;
                q[i].z = P[2] + t.h[2] * A * a + U[2] * B * b;
                q[i].nx = t.site[0];
                q[i].ny = t.site[1];
                q[i].nz = t.site[2];
                q[i].u = t.uv[0] + t.ua[0] * A * a + t.us[0] * B * b;
                q[i].v = t.uv[1] + t.ua[1] * A * a + t.us[1] * B * b;
                q[i].key = shade;
            }
            const int o[6] = {0, 1, 2, 2, 1, 3};
            for (int i : o) v.push_back(q[i]);
        }
    if (v.empty()) return;
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_ZWRITEENABLE, 1);
    k.R(D3DRS_ALPHABLENDENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_DEPTHBIAS, 0);
    k.R(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    k.R(D3DRS_CULLMODE, 1);
    o_svs2(d, g_tileVS);
    d->SetPixelShader(g_tilePS);
    d->SetVertexDeclaration(g_rf.decl);
    d->SetVertexShaderConstantF(0, c, 4);
    const float q[4] = {1 / w, 1 / hh, 0, 0};
    d->SetPixelShaderConstantF(5, q, 1);
    d->SetTexture(0, tex);
    d->SetTexture(1, g_rf.pic);
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)v.size() / 3, v.data(), sizeof(RoofV));
}
// what has come loose since last time
static void TilesTear(Hurt& h, const std::vector<const std::vector<RoofV>*>* all, IDirect3DBaseTexture9* tex) {
    if (all) {
        static std::vector<Cell> c;
        RoofCells(*all, h, c);
        h.cells = c;
    }
    if (h.burst && !h.blows.empty() && !h.cells.empty()) {
        h.burst = false;
        const Blow& b = h.blows.back();
        if (b.p[0][3] > 0) {
            int n = 0;
            std::vector<size_t> w;
            for (size_t i = 0; i < h.cells.size() && h.cells[i].hit; i++) w.push_back(i);
            for (size_t i = 0; i < w.size() && n < 55; i++) {
                const size_t j = i + (size_t)(g_tileRnd.U() * .9999f * (w.size() - i));
                std::swap(w[i], w[j]);
                TileOff(h, h.cells[w[i]], tex, b.p[0]);
                n++;
            }
            Log("%d shingles fly off where the tree strikes", n);
        }
        h.torn = std::max(h.torn, .0001f);
    }
    if (h.torn < 0) h.torn = h.amount;
    if (h.amount > h.torn) {
        int n = 0;
        for (auto& c : h.cells)
            if (!c.hit && c.E > h.torn && c.E <= h.amount && n++ < 14) TileOff(h, c, tex, 0);
        h.torn = h.amount;
    }
}
