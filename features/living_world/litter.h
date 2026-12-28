// What lies about after a tornado: shingles, boards, pieces of roof, strips of siding round every house it has struck, twigs and clods round every tree it has
// thrown down. It stays, also in later sessions, until the damage it comes from is repaired.  Every place is one piece of geometry: a call or two each.
#pragma once
struct LitV {
    float p[3], u, v, shade, kind, c[2], E;
};
struct Litter {
    double x, z;
    bool tree, home;
    float down;
    DWORD at;
    UINT seen, tried;
    IDirect3DVertexBuffer9* vb;
    UINT n, nSiding;
    double y;
    std::vector<std::array<float, 4>> big;
};
struct LitGl {
    std::vector<Litter> all;
    IDirect3DVertexShader9* vs = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    bool bad = false;
    DWORD pressed = 0;
};
static LitGl g_lit;
static float g_litter = 1;
static bool LitterAny() { return !g_hurts.empty() || !g_downs.empty() || !g_lit.all.empty(); }
static bool Damaged(double x, double z) {
    for (auto& h : g_hurts)
        if (h.amount > 1.03f && hypot(h.x - x, h.z - z) < 60) return true;
    for (auto& t : g_downs)
        if (hypot(t.x - x, t.z - z) < 30) return true;
    return false;
}
static const LotHere* LitLot(double x, double z) {
    for (auto& l : g_lotsNow)
        if (fabs(l.W[3] - x) < .6 && fabs(l.W[11] - z) < .6) return &l;
    for (auto& t : g_town)
        if (fabs(t.l.W[3] - x) < .6 && fabs(t.l.W[11] - z) < .6) return &t.l;
    return 0;
}
static void LitRoofs(double x, double z, std::vector<const std::vector<RoofV>*>& o) {
    o.clear();
    for (auto& m : g_rf.m)
        if (m.used && !m.v.empty() && fabs(m.lx - x) < .6 && fabs(m.lz - z) < .6) o.push_back(&m.v);
}
static bool UnderRoof(double x, double z) {
    static std::vector<const std::vector<RoofV>*> a;
    auto one = [&](const LotHere& l) {
        const float dx = (float)(x - l.W[3]), dz = (float)(z - l.W[11]);
        if (dx * dx + dz * dz > 90 * 90) return false;
        LitRoofs(l.W[3], l.W[11], a);
        return !a.empty() && RoofOver(a, dx * l.W[0] + dz * l.W[8], dx * l.W[2] + dz * l.W[10]) > -900;
    };
    for (auto& l : g_lotsNow)
        if (one(l)) return true;
    return false;
}
// a flat piece: its middle, the way it lies, half its length, width, thickness
static void LitBoard(std::vector<LitV>& o, const V3& c, float yaw, float pitch, float roll, float a, float b, float t, float kind, float shade, float E,
                     Rnd& g) {
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const V3 u = {cy * cp, sp, sy * cp}, s = {-sy, 0, cy};
    V3 n = Nz(Cross(s, u));
    if (n.y < 0) n = n * -1;
    const V3 w = Nz(s * cosf(roll) + n * sinf(roll));
    n = Nz(Cross(w, u));
    if (n.y < 0) n = n * -1;
    V3 q[8];
    for (int i = 0; i < 8; i++) {
        const float j = (i & 4) ? 1.f : g.U(.88f, 1.f);
        q[i] = c + u * ((i & 1 ? a : -a) * j) + w * (i & 2 ? b : -b) + n * (i & 4 ? t : -t);
    }
    for (int i = 0; i < 4; i++) {
        const float j = g.U(.86f, 1.f);
        const V3 e = u * ((i & 1 ? a : -a) * (j - 1));
        q[i] = q[i & 3] + V3{0, 0, 0};
        q[i + 4] = q[i + 4] + e;
        q[i] = q[i + 4] - n * (2 * t);
    }
    const float uo = g.U(), vo = g.U();
    static const int f[6][4] = {{4, 5, 7, 6}, {0, 2, 3, 1}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    const float sh[6] = {1, .55f, .66f, .74f, .62f, .70f};
    for (int k = 0; k < 6; k++) {
        auto put = [&](int i) {
            LitV v = {};
            v.p[0] = q[i].x;
            v.p[1] = q[i].y;
            v.p[2] = q[i].z;
            v.u = uo + (i & 1 ? a : -a) * .45f;
            v.v = vo + (i & 2 ? b : -b) * (kind < 1.5f ? 2.8f : 1.2f) + (i & 4 ? t : -t);
            v.shade = shade * sh[k];
            v.kind = kind;
            v.c[0] = c.x;
            v.c[1] = c.z;
            v.E = E;
            o.push_back(v);
        };
        for (int i : {0, 1, 2, 0, 2, 3}) put(f[k][i]);
    }
}
static bool LitGive(IDirect3DDevice9* d, Litter& L, const std::vector<LitV>& a, const std::vector<LitV>& s) {
    std::vector<LitV> o = a;
    o.insert(o.end(), s.begin(), s.end());
    if (o.empty()) return false;
    void* p;
    if (FAILED(d->CreateVertexBuffer((UINT)(o.size() * sizeof(LitV)), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &L.vb, 0))) {
        L.vb = 0;
        return false;
    }
    if (FAILED(L.vb->Lock(0, 0, &p, 0))) {
        Rel(L.vb);
        return false;
    }
    memcpy(p, o.data(), o.size() * sizeof(LitV));
    L.vb->Unlock();
    L.n = (UINT)a.size() / 3;
    L.nSiding = (UINT)s.size() / 3;
    return true;
}
static void LitHouse(IDirect3DDevice9* d, Litter& L, const Hurt& h) {
    const LotHere* l = LitLot(L.x, L.z);
    if (!l) return;
    static std::vector<const std::vector<RoofV>*> all;
    LitRoofs(L.x, L.z, all);
    size_t nv = 0;
    V3 mid = {0, 0, 0};
    for (auto* m : all) {
        nv += m->size();
        for (auto& v : *m) mid = mid + V3{v.x, v.y, v.z};
    }
    if (nv < 3) return;
    mid = mid * (1.f / nv);
    L.y = l->W[7];
    Rnd g = {(uint32_t)(h.seed * 7919) | 1};
    g.U();
    std::vector<LitV> a, s;
    const int N = (int)((L.home ? 430 : 270) * g_litter);
    int put = 0;
    for (int i = 0; i < N; i++) {
        float u = 0, w = 0;
        bool ok = false;
        for (int k = 0; k < 14 && !ok; k++) {
            size_t at = (size_t)(g.U() * .99999f * nv);
            const RoofV* v = 0;
            for (auto* m : all) {
                if (at < m->size()) {
                    v = &(*m)[at];
                    break;
                }
                at -= m->size();
            }
            if (!v) break;
            const float out = atan2f(v->z - mid.z, v->x - mid.x) + g.U(-1.2f, 1.2f), r = .5f + 9.5f * powf(g.U(), 1.6f);
            u = v->x + cosf(out) * r + h.wx * 1.2f;
            w = v->z + sinf(out) * r + h.wz * 1.2f;
            ok = RoofOver(all, u, w) < -900;
        }
        if (!ok) continue;
        const float E = (i + .5f) / N;
        V3 c = {l->W[0] * u + l->W[2] * w, 0, l->W[8] * u + l->W[10] * w};
        const float yaw = g.U(0, 6.283f), t = g.U();
        put++;
        auto lie = [&](float a_, float most) {
            const float p = g.U(-most, most);
            c.y = .045f + fabsf(sinf(p)) * a_ * .92f;
            return p;
        };
        if (t < .50f) {
            const float A = g.U(.13f, .20f), p = lie(A, .35f);
            LitBoard(a, c, yaw, p, g.U(-.3f, .3f), A, A * .78f, .009f, 2, g.U(.8f, 1.35f), E, g);
        } // a shingle
        else if (t < .70f) {
            const float A = g.U(.35f, 1.25f), p = lie(A, .16f);
            LitBoard(a, c, yaw, p, g.U(-.5f, .5f), A, g.U(.045f, .075f), .02f, 1, g.U(.8f, 1.2f), E, g);
            if (A > .6f) L.big.push_back({c.x, c.z, yaw, A});
        } // a board
        else if (t < .76f) {
            const float A = g.U(.40f, .85f), B = A * g.U(.55f, .85f), p = lie(A, .20f);
            c.y += .03f;
            LitBoard(a, c, yaw, p, 0, A, B, .012f, 1, g.U(.85f, 1.1f), E, g);
            V3 e = c;
            e.y += .024f;
            if (g.U() < .7f) LitBoard(a, e, yaw, p, 0, A * g.U(.6f, .9f), B * g.U(.6f, .92f), .010f, 2, g.U(.85f, 1.2f), E, g);
            L.big.push_back({c.x, c.z, yaw, A});
        } // a piece of the roof, its covering still on it
        else if (t < .92f) {
            const float A = g.U(.40f, 1.45f), p = lie(A, .13f);
            LitBoard(s, c, yaw, p, g.U(-.7f, .7f), A, .085f, .006f, 1, g.U(.85f, 1.15f), E, g);
            if (A > .7f) L.big.push_back({c.x, c.z, yaw, A});
        } // a strip of siding
        else {
            const float A = g.U(.10f, .30f), p = lie(A, .5f);
            LitBoard(a, c, yaw, p, g.U(-1, 1), A, .018f, .012f, 1, g.U(.9f, 1.25f), E, g);
        }
    }
    if (LitGive(d, L, a, s)) {
        static int said = 0;
        if (said++ < 12) Log("debris lies about the house at %.0f %.0f: %d pieces, %u triangles", L.x, L.z, put, L.n + L.nSiding);
    }
}
static void LitTree(IDirect3DDevice9* d, Litter& L, const Down& t) {
    L.y = t.ground != 0 ? t.ground : t.y;
    Rnd g = {(uint32_t)(int)(t.x * 131 + t.z * 977) | 1};
    g.U();
    std::vector<LitV> a;
    const float dx = cosf(t.yaw), dz = sinf(t.yaw), far_ = t.on > 0 ? std::max(2.f, t.on - 1.f) : t.H * 1.12f;
    const int N = 130;
    for (int i = 0; i < N; i++) {
        const bool clod = i % 4 == 0;
        const float E = (i + .5f) / N;
        V3 c = {0, 0, 0};
        bool ok = false;
        for (int k = 0; k < 8 && !ok; k++) {
            float l, e;
            if (clod) {
                const float w = g.U(0, 6.283f), r = DownPlate(t) * g.U(.9f, 2.2f);
                l = cosf(w) * r;
                e = sinf(w) * r;
            } else {
                l = std::min(far_, t.H * g.U(.22f, 1.12f));
                e = t.H * g.U(-.42f, .42f);
                if (t.on > 0) l = g.U(1.f, far_);
            }
            c.x = dx * l - dz * e;
            c.z = dz * l + dx * e;
            ok = !UnderRoof(t.x + c.x, t.z + c.z);
        }
        if (!ok) continue;
        const float yaw = g.U(0, 6.283f);
        if (clod) {
            const float A = g.U(.05f, .15f);
            c.y = A * .5f;
            LitBoard(a, c, yaw, g.U(-.6f, .6f), g.U(-.6f, .6f), A, A * g.U(.6f, .95f), A * .55f, 2, g.U(.8f, 1.2f), E, g);
        } else {
            const float A = g.U(.18f, 1.05f), p = g.U(-.16f, .16f), th = .007f + .011f * A;
            c.y = .05f + fabsf(sinf(p)) * A;
            LitBoard(a, c, yaw, p, .7f, A, th, th, 1, g.U(.75f, 1.1f), E, g);
            if (A > .35f)
                for (int q = 0; q < 2; q++) {
                    const float at = g.U(-.2f, .7f) * A, y2 = yaw + (q ? -1 : 1) * g.U(.4f, .95f), B = A * g.U(.25f, .45f);
                    V3 e = {c.x + cosf(yaw) * at + cosf(y2) * B, c.y + .03f, c.z + sinf(yaw) * at + sinf(y2) * B};
                    LitBoard(a, e, y2, g.U(-.05f, .25f), .7f, B, th * .6f, th * .6f, 1, g.U(.75f, 1.1f), E, g);
                }
        }
    }
    LitGive(d, L, a, {});
}
static void LitterDraw(IDirect3DDevice9* d, State& k, const float* v) {
    auto& q = g_lit;
    if (q.bad) return;
    auto& g = g_g;
    auto& b = g_br;
    const UINT now = WindNo();
    const DWORD t0 = GetTickCount();
    if (!q.vs) {
        const D3DVERTEXELEMENT9 e[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                       {0, 12, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_TEXCOORD, 0},
                                       {0, 28, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_TEXCOORD, 1},
                                       D3DDECL_END()};
        if (FAILED(d->CreateVertexShader(S_LitterVS, &q.vs)) || FAILED(d->CreateVertexDeclaration(e, &q.decl))) {
            q.bad = true;
            Log("no debris: a shader was refused");
            return;
        }
    }
    auto of = [&](double x, double z, bool tree) -> Litter& {
        for (auto& l : q.all)
            if (l.tree == tree && fabs(l.x - x) < .05 && fabs(l.z - z) < .05) return l;
        Litter l = {};
        l.x = x;
        l.z = z;
        l.tree = tree;
        l.down = -1;
        q.all.push_back(l);
        return q.all.back();
    };
    bool set = false;
    auto lay = [&](Litter& L, float prog, const float* wood, const float* other, const float* siding) {
        L.seen = now;
        const float x = (float)(L.x - g.C[0]), z = (float)(L.z - g.C[2]);
        {
            const float gate = prog * 1.08f;
            if (L.down < 0) L.down = L.at == 0 && prog > .4f ? gate : 0;
            const float dt = L.at ? std::min(.2f, (t0 - L.at) * .001f) : 0;
            L.at = t0 | 1;
            L.down = std::min(gate, std::max(gate - 1 / 14.f, L.down + dt * .09f));
        }
        if (!L.vb || fabsf(x) > HALF - 14 || fabsf(z) > HALF - 14 || prog <= 0) return;
        if (!set) {
            set = true;
            o_svs2(d, q.vs);
            d->SetPixelShader(b.ps);
            d->SetVertexDeclaration(q.decl);
            const float p[4] = {0, 1 / .336f, b.soil ? 1.f : 0, 0};
            d->SetPixelShaderConstantF(1, p, 1);
            d->SetTexture(0, b.soil);
            k.S(0, D3DSAMP_ADDRESSU, 1);
            k.S(0, D3DSAMP_ADDRESSV, 1);
            k.S(0, D3DSAMP_MIPFILTER, 2);
        }
        const float c5[4] = {x, z, (float)(L.y - g.C[1]), L.down}, c6[4] = {-WINDX * 6, -WINDZ * 6, prog * 1.08f, 0};
        d->SetVertexShaderConstantF(5, c5, 1);
        d->SetVertexShaderConstantF(6, c6, 1);
        d->SetStreamSource(0, L.vb, 0, sizeof(LitV));
        d->SetPixelShaderConstantF(2, other, 1);
        if (L.n) {
            d->SetPixelShaderConstantF(0, wood, 1);
            o_dp2(d, D3DPT_TRIANGLELIST, 0, L.n);
        }
        if (L.nSiding) {
            d->SetPixelShaderConstantF(0, siding, 1);
            o_dp2(d, D3DPT_TRIANGLELIST, L.n * 3, L.nSiding);
        }
    };
    bool made = false;
    auto may = [&](Litter& L) {
        if (L.vb || made || (L.tried && now - L.tried < 8)) return false;
        L.tried = now | 1;
        return made = true;
    };
    for (auto& h : g_hurts) {
        if (h.amount < .25f) continue;
        Litter& L = of(h.x, h.z, false);
        L.home = HurtAtHome(h);
        if (may(L)) LitHouse(d, L, h);
        const float a = h.amount, prog = (a <= 1 ? a * .15f : .15f + (a - 1) * .95f) * (g_show < .02f && a < 1 ? 0 : 1);
        static const float bare[4] = {.42f, .345f, .255f, 1}, plain[4] = {.42f, .40f, .36f, 1};
        float tile[4] = {.115f, .115f, .125f, 1};
        if (h.have) {
            int m[3] = {};
            for (int i = 0; i < 16; i++)
                for (int c = 0; c < 3; c++) m[c] += h.sig[i * 3 + 2 - c];
            for (int c = 0; c < 3; c++) tile[c] = std::min(.5f, std::max(.05f, m[c] / (16 * 255.f)));
        }
        const float paint[4] = {h.paint[0], h.paint[1], h.paint[2], 1};
        lay(L, std::min(1.f, prog), bare, tile, h.paint[0] >= 0 ? paint : plain);
    }
    for (auto& t : g_downs) {
        if (!t.hit && t.at && t0 - t.at < 3700) continue;
        Litter& L = of(t.x, t.z, true);
        if (may(L)) LitTree(d, L, t);
        static const float bark[4] = {.27f, .19f, .13f, 1}, soil[4] = {.105f, .070f, .046f, 1};
        lay(L, t.at ? std::min(1.f, (t0 - t.at - 3700) / 700.f) : 1, bark, soil, bark);
    }
    for (size_t i = 0; i < q.all.size();)
        if (q.all[i].seen != now) {
            Rel(q.all[i].vb);
            q.all[i] = q.all.back();
            q.all.pop_back();
        } else
            i++;
    if (t0 - q.pressed > 6000) {
        q.pressed = t0;
        for (auto& L : q.all)
            if (L.home)
                for (size_t i = 0; i < L.big.size() && i < 26; i++) {
                    auto& p = L.big[i];
                    for (float s = -p[3]; s <= p[3]; s += .45f)
                        TreadStamp((float)L.x + p[0] + cosf(p[2]) * s, (float)L.z + p[1] + sinf(p[2]) * s, cosf(p[2]), sinf(p[2]), t0, 0);
                }
    }
}
