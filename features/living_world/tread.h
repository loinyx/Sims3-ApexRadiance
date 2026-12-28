// Where Sims (and pets) walk, the grass is pressed flat; it stands up again after a while, later where many have walked.  A Sim is known by the
// shader that bends its body by its bones; the shader's numbers say where in the world it stands.  What does not move leaves no trace.
#pragma once
static const int TREADN = 1024, TREADT = 32;
static const float TREADM = 256; // the picture of the traces: 256 m wide, one point every 25 cm, repeating
struct TreadTile {
    float p[TREADT * TREADT] = {}, w[TREADT * TREADT] = {}, dx[TREADT * TREADT] = {}, dz[TREADT * TREADT] = {};
    DWORD at = 0;
    bool fresh = true;
};
struct Walker {
    float x, y, z, px, pz;
    DWORD at;
};
struct Tread {
    IDirect3DTexture9* t = 0;
    bool bad = false;
    std::unordered_map<int, TreadTile> tiles;
    std::vector<Walker> who;
    std::vector<std::array<float, 3>> here;
    UINT stamps = 0;
    size_t turn = 0;
};
static Tread g_tr;
static int g_paths = 1;
static float g_pathTime = 1;
static bool g_simShader = false;
static std::unordered_map<void*, char> g_simVS;
// a shader with bones whose numbers are packed as a colour: only Sims, pets and what they wear are drawn so
static bool SimShader(IDirect3DVertexShader9* s) {
    if (!s || !g_paths) return false;
    auto i = g_simVS.find(s);
    if (i != g_simVS.end()) return i->second != 0;
    char& r = g_simVS[s];
    r = 0;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || n < 16 || n > 1 << 18) return false;
    std::vector<DWORD> b(n / 4 + 2);
    if (FAILED(s->GetFunction(b.data(), &n)) || (b[0] >> 16) != 0xFFFE) return false;
    int bone = 0;
    bool packed = false;
    for (size_t k = 1; k < n / 4 && (b[k] & 0xFFFF) != 0xFFFF;) {
        const DWORD o = b[k] & 0xFFFF, l = o == 0xFFFE ? (b[k] >> 16) & 0x7FFF : (b[k] >> 24) & 15;
        if (o == 31 && k + 2 < n / 4) {
            const DWORD t = b[k + 2];
            if (((t >> 28 & 7) | (t >> 8 & 0x18)) == 1) {
                const DWORD u = b[k + 1] & 31;
                if (u == 1) bone |= 1;
                if (u == 2) bone |= 2;
            }
        }
        if (o == 81)
            for (DWORD q = 2; q <= l && k + q < n / 4; q++) {
                float v;
                memcpy(&v, &b[k + q], 4);
                if (v > 764.9f && v < 765.1f) packed = true;
            }
        k += 1 + l;
    }
    r = bone == 3 && packed;
    return r != 0;
}

static void SimSeen(IDirect3DDevice9* d) {
    if (g_tr.here.size() >= 60) return;
    float c[44];
    if (FAILED(d->GetVertexShaderConstantF(184, c, 11))) return;
    for (int at : {32, 0}) {
        const float* W = c + at;
        bool ok = true;
        for (int a = 0; a < 3 && ok; a++)
            for (int b = a; b < 3; b++) {
                const float s = W[a * 4] * W[b * 4] + W[a * 4 + 1] * W[b * 4 + 1] + W[a * 4 + 2] * W[b * 4 + 2];
                if (!(fabsf(s - (a == b)) < .03f)) {
                    ok = false;
                    break;
                }
            }
        if (!ok || !(W[5] > .9f) || fabsf(W[3]) + fabsf(W[11]) < 4 || !(fabsf(W[3]) < 1e5f) || !(fabsf(W[11]) < 1e5f))
            continue; // upright, and somewhere in the world
        for (auto& h : g_tr.here)
            if (fabsf(h[0] - W[3]) < .02f && fabsf(h[2] - W[11]) < .02f) return;
        g_tr.here.push_back({W[3], W[7], W[11]});
        return;
    }
}
static void TreadStamp(float x, float z, float dx, float dz, DWORD now, float wear = .03f) {
    auto& g = g_tr;
    if (!g.t) return;
    g.stamps++;
    const float cell = TREADM / TREADN, R = .38f;
    const int a0 = (int)floorf((x - R) / cell), a1 = (int)floorf((x + R) / cell), b0 = (int)floorf((z - R) / cell), b1 = (int)floorf((z + R) / cell);
    for (int b = b0; b <= b1; b++)
        for (int a = a0; a <= a1; a++) {
            const float u = (a + .5f) * cell - x, v = (b + .5f) * cell - z, r = sqrtf(u * u + v * v) / R;
            if (r >= 1) continue;
            const float k = std::min(1.f, (1 - r) * 2.2f);
            const int A = a & (TREADN - 1), B = b & (TREADN - 1), key = (B / TREADT) * (TREADN / TREADT) + A / TREADT;
            auto i = g.tiles.find(key);
            if (i == g.tiles.end()) {
                if (g.tiles.size() >= 400) return;
                i = g.tiles.emplace(key, TreadTile()).first;
                i->second.at = now;
            }
            TreadTile& T = i->second;
            const int q = (B % TREADT) * TREADT + A % TREADT;
            T.p[q] = std::max(T.p[q], .86f * k);
            T.w[q] += (1 - T.w[q]) * wear * k;
            T.dx[q] += (dx - T.dx[q]) * .4f * k;
            T.dz[q] += (dz - T.dz[q]) * .4f * k;
            T.fresh = true;
        }
}
// one tile: what stood up since the last time, and into the picture with it.  false: nothing is left there
static bool TreadPaint(int key, TreadTile& T, DWORD now) {
    auto& g = g_tr;
    const float dt = std::min((now - T.at) * .001f / g_pathTime, 30.f);
    T.at = now;
    T.fresh = false;
    const int X = key % (TREADN / TREADT) * TREADT, Y = key / (TREADN / TREADT) * TREADT;
    const RECT r = {X, Y, X + TREADT, Y + TREADT};
    D3DLOCKED_RECT l;
    bool any = false;
    const float ep = expf(-dt / 32), ew = expf(-dt / 110);
    const bool lock = SUCCEEDED(g.t->LockRect(0, &l, &r, 0));
    for (int y = 0; y < TREADT; y++)
        for (int x = 0; x < TREADT; x++) {
            const int q = y * TREADT + x;
            float &p = T.p[q], &w = T.w[q];
            p = std::max(0.f, p * ep - dt * .006f);
            w = std::max(0.f, w * ew - dt * .0012f);
            const float v = std::max(p, w);
            any |= v > 0;
            if (lock) {
                auto c = [](float f) { return (DWORD)std::min(255.f, std::max(0.f, f * 255 + .5f)); };
                ((DWORD*)((BYTE*)l.pBits + y * l.Pitch))[x] = 0xFF000000 | c(v) << 16 | c(T.dx[q] * .5f + .5f) << 8 | c(T.dz[q] * .5f + .5f);
            }
        }
    if (lock) g.t->UnlockRect(0);
    return any || !lock;
}
static void TreadFrame() {
    auto& g = g_tr;
    if (!g_paths) {
        g.here.clear();
        return;
    }
    const DWORD now = GetTickCount();
    for (auto& h : g.here) {
        Walker* best = 0;
        float bd = 2.5f;
        for (auto& w : g.who) {
            const float e = sqrtf((w.x - h[0]) * (w.x - h[0]) + (w.z - h[2]) * (w.z - h[2]));
            if (e < bd && w.at != now && fabsf(w.y - h[1]) < 2) {
                bd = e;
                best = &w;
            }
        }
        if (!best) {
            if (g.who.size() < 200) {
                g.who.push_back({h[0], h[1], h[2], h[0], h[2], now});
                static int said = 0;
                if (said++ < 6) Log("someone who can walk: at %.1f, %.1f, %.1f", h[0], h[1], h[2]);
            }
            continue;
        }
        Walker& w = *best;
        if (now - w.at > 3000) {
            w.px = h[0];
            w.pz = h[2];
        }
        w.x = h[0];
        w.y = h[1];
        w.z = h[2];
        w.at = now;
        const float dx = h[0] - w.px, dz = h[2] - w.pz, l = sqrtf(dx * dx + dz * dz);
        if (l < .14f) continue;
        if (l < 2.5f && g.t) {
            const int n = (int)ceilf(l / .16f);
            for (int i = 1; i <= n; i++) TreadStamp(w.px + dx * i / n, w.pz + dz * i / n, dx / l, dz / l, now);
        }
        w.px = h[0];
        w.pz = h[2];
    }
    g.here.clear();
    for (size_t i = 0; i < g.who.size();)
        if (now - g.who[i].at > 10000) {
            g.who[i] = g.who.back();
            g.who.pop_back();
        } else
            i++;
    if (!g.t || g.tiles.empty()) return;
    std::vector<int> gone;
    int done = 0;
    for (auto& i : g.tiles)
        if (i.second.fresh && done < 12) {
            done++;
            TreadPaint(i.first, i.second, now);
        }
    size_t k = 0, n = 0;
    const size_t from = g.turn % g.tiles.size();
    for (auto& i : g.tiles) {
        if (k++ < from) continue;
        if (n++ >= 2) break;
        if (now - i.second.at > 250 && !TreadPaint(i.first, i.second, now)) gone.push_back(i.first);
    }
    g.turn = from + 2 >= g.tiles.size() ? 0 : from + 2;
    for (int x : gone) g.tiles.erase(x);
    static DWORD at = 0;
    static int lines = 0;
    if (now - at > 60000 && lines < 30) {
        at = now;
        lines++;
        Log("paths: %u walkers near, %u steps so far, %u places with traces", (unsigned)g.who.size(), g.stamps, (unsigned)g.tiles.size());
    }
}
static bool TreadMake(IDirect3DDevice9* d) {
    auto& g = g_tr;
    if (g.t) return true;
    if (g.bad || !g_paths) return false;
    g.bad = true;
    IDirect3D9* o = 0;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DDISPLAYMODE dm;
    d->GetDirect3D(&o);
    d->GetCreationParameters(&cp);
    o->GetAdapterDisplayMode(cp.AdapterOrdinal, &dm);
    const bool can =
        SUCCEEDED(o->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format, D3DUSAGE_QUERY_VERTEXTEXTURE, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8));
    o->Release();
    if (!can || FAILED(d->CreateTexture(TREADN, TREADN, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g.t, 0))) {
        g.t = 0;
        Log("no paths in the grass: no picture for them");
        return false;
    }
    D3DLOCKED_RECT r;
    if (SUCCEEDED(g.t->LockRect(0, &r, 0, 0))) {
        for (int y = 0; y < TREADN; y++)
            for (int x = 0; x < TREADN; x++) ((DWORD*)((BYTE*)r.pBits + y * r.Pitch))[x] = 0xFF008080;
        g.t->UnlockRect(0);
    }
    g.bad = false;
    Log("paths in the grass: ready");
    return true;
}
// while the blades are drawn
struct TreadOn {
    IDirect3DDevice9* d;
    float old[4];
    IDirect3DBaseTexture9* t = 0;
    TreadOn(IDirect3DDevice9* d_, State& k, const float* C) : d(d_) {
        d->GetVertexShaderConstantF(28, old, 1);
        d->GetTexture(D3DVERTEXTEXTURESAMPLER3, &t);
        const bool on = TreadMake(d);
        auto fr = [](double v) {
            v /= TREADM;
            return (float)(v - floor(v));
        };
        const float c[4] = {1 / TREADM, fr(C[0]), fr(C[2]), on ? 1.f : 0.f};
        d->SetVertexShaderConstantF(28, c, 1);
        if (on) {
            k.Plain(D3DVERTEXTEXTURESAMPLER3, 2);
            k.S(D3DVERTEXTEXTURESAMPLER3, D3DSAMP_ADDRESSU, 1);
            k.S(D3DVERTEXTEXTURESAMPLER3, D3DSAMP_ADDRESSV, 1);
            d->SetTexture(D3DVERTEXTEXTURESAMPLER3, g_tr.t);
        }
    }
    ~TreadOn() {
        d->SetVertexShaderConstantF(28, old, 1);
        d->SetTexture(D3DVERTEXTEXTURESAMPLER3, t);
        if (t) t->Release();
    }
};
