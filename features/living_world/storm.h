// Bad weather.  The game lets it rain in one column of 10 m before the camera, straight down.  Its rain is known by the way its drops move; how
// hard it rains is among the numbers it is drawn with.  From that come rain all around, slanting with the wind, and a wind that grows with it.
#pragma once
static float g_rain = 0, g_rainNow = 0, g_stormOn = 1;
static bool g_partShader = false;
static std::unordered_map<void*, char> g_partVS;
struct RainBox {
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    IDirect3DVertexBuffer9* vb = 0;
    IDirect3DIndexBuffer9* ib = 0;
    bool bad = false, drawn = false;
    double at[3] = {}, last = 0;
};
static RainBox g_rb;
static const int DROPS = 14000;
static double Clock() {
    static LARGE_INTEGER f, z;
    if (!f.QuadPart) {
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&z);
    }
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return (double)(n.QuadPart - z.QuadPart) / f.QuadPart;
}
static float Gusts(double t) { return (float)(1 + .28 * sin(t * .61) + .20 * sin(t * 1.37 + 1.1) + .14 * sin(t * 2.9 + .4)); }
// once a frame
static float g_leaves = 1;
static double g_leafAt[3] = {};
struct LeafDraw {
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    bool bad = false;
};
static LeafDraw g_lf;
static bool g_weather = true;
static float g_show = 1; // how much of this weather shows
static void BranchFrame(float, float);
static void ToppleFrame(float, float);
float g_stormRaw = 0;
static UINT g_windNo = 1;
UINT WindNo() { return g_windNo; }
static bool g_storms = true;
static void StormIdle();
static void TwistWind(float);
static void StormFrame() {
    float& raw = g_stormRaw;
    g_windNo++;
    static double last = 0;
    const double t = Clock();
    float dt = (float)(t - last);
    last = t;
    if (dt > .25f) dt = .25f;
    if (dt < 0) dt = 0;
    if (!g_storms) {
        g_rainNow = g_rain = g_wet = raw = g_storm = g_wild = 0;
        g_gust = Gusts(t);
        g_windT += dt;
        StormIdle();
        return;
    }
    const float want = g_rainNow;
    g_rainNow = 0;
    g_rain += (want - g_rain) * std::min(1.f, dt * .7f);
    g_wet = g_rain > .05f ? std::min(1.f, g_wet + dt * (.25f + g_rain) / 80) : std::max(0.f, g_wet - dt / 260);
    float s = (g_rain - .52f) / .34f;
    s = s < 0 ? 0 : s > 1 ? 1 : s;
    s = s * s * (3 - 2 * s) * g_stormOn;
    raw += (s - raw) * std::min(1.f, dt * .45f);
    if (raw < .002f && s == 0) raw = 0;
    g_show += ((g_weather ? 1.f : 0.f) > g_show ? 1 : -1) * std::min(dt * 1.4f, fabsf((g_weather ? 1.f : 0.f) - g_show));
    g_storm = raw * g_show;
    g_gust = Gusts(t);
    TwistWind(dt);
    g_windT += dt * (1 + 1.15 * g_storm + 1.1 * g_wild);
    ToppleFrame(dt, raw);
    BranchFrame(dt, raw);
    const float v = (1.2f + 3 * g_rain + 8.5f * g_storm + 9 * g_wild) * (1 + (g_gust - 1) * (.3f + .9f * g_storm));
    g_rb.at[0] += WINDX * v * dt;
    g_rb.at[2] += WINDZ * v * dt;
    g_rb.at[1] -= (17 + 4 * g_storm) * dt;
    g_rb.last = v;
    g_rb.drawn = false;
    g_leafAt[0] += WINDX * v * .95 * dt;
    g_leafAt[2] += WINDZ * v * .95 * dt;
    g_leafAt[1] -= (1.3 - 2.2 * (g_gust - 1)) * dt;
    static int was = 0, lines = 0;
    const int is = g_storm > .5f ? 2 : g_rain > .05f ? 1 : 0;
    if (is != was && lines < 40) {
        lines++;
        was = is;
        Log("weather: %s (rain %.2f, storm %.2f)", is == 2 ? "a storm" : is ? "rain" : "dry", g_rain, g_storm);
    }
}
// the shader of the game's drifting things: many places, directions and a time of birth for each corner
static bool PartShader(IDirect3DVertexShader9* s) {
    if (!s) return false;
    auto i = g_partVS.find(s);
    if (i != g_partVS.end()) return i->second != 0;
    char& r = g_partVS[s];
    r = 0;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || n < 16 || n > 1 << 18) return false;
    std::vector<DWORD> b(n / 4 + 2);
    if (FAILED(s->GetFunction(b.data(), &n)) || (b[0] >> 16) != 0xFFFE) return false;
    int in = 0;
    bool p3 = false, n2 = false, t4 = false;
    for (size_t k = 1; k < n / 4 && (b[k] & 0xFFFF) != 0xFFFF;) {
        const DWORD o = b[k] & 0xFFFF, l = o == 0xFFFE ? (b[k] >> 16) & 0x7FFF : (b[k] >> 24) & 15;
        if (o == 31 && k + 2 < n / 4) {
            const DWORD t = b[k + 2];
            if (((t >> 28 & 7) | (t >> 8 & 0x18)) == 1) {
                in++;
                const DWORD u = b[k + 1] & 31, x = b[k + 1] >> 16 & 15;
                p3 |= u == 0 && x == 3;
                n2 |= u == 3 && x == 2;
                t4 |= u == 5 && x == 4;
            }
        }
        k += 1 + l;
    }
    r = in == 11 && p3 && n2 && t4;
    return r != 0;
}
struct Fall {
    float v;
    bool rain;
};
static std::unordered_map<void*, Fall> g_fall;
static void ForgetFall(void* o) { g_fall.erase(o); }
static bool RainMake(IDirect3DDevice9* d) {
    auto& r = g_rb;
    if (r.vb) return true;
    if (r.bad) return false;
    r.bad = true;
    const D3DVERTEXELEMENT9 e[] = {{0, 0, 2, 0, 0, 0}, {0, 12, 8, 0, 5, 0}, D3DDECL_END()};
    void* p;
    IDirect3DVertexBuffer9* v = 0;
    if (FAILED(d->CreateVertexShader(S_RainVS, &r.vs)) || FAILED(d->CreatePixelShader(S_RainPS, &r.ps)) || FAILED(d->CreateVertexDeclaration(e, &r.decl)) ||
        FAILED(d->CreateVertexBuffer(DROPS * 64, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &v, 0)) ||
        FAILED(d->CreateIndexBuffer(DROPS * 12, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &r.ib, 0))) {
        Log("no rain of our own: something was refused");
        return false;
    }
    uint32_t q = 77;
    auto R = [&] {
        q = q * 1664525u + 1013904223u;
        uint32_t x = q ^ q >> 15;
        return (x >> 8 & 0xFFFF) / 65536.f;
    };
    v->Lock(0, 0, &p, 0);
    BYTE* o = (BYTE*)p;
    for (int i = 0; i < DROPS; i++) {
        const float x[3] = {R(), R(), R()};
        const BYTE a = (BYTE)(R() * 255), b = (BYTE)(i * 255ll / DROPS);
        for (int k = 0; k < 4; k++) {
            memcpy(o, x, 12);
            o[12] = k & 1 ? 255 : 0;
            o[13] = k & 2 ? 255 : 0;
            o[14] = a;
            o[15] = b;
            o += 16;
        }
    }
    v->Unlock();
    r.ib->Lock(0, 0, &p, 0);
    WORD* w = (WORD*)p;
    for (int i = 0; i < DROPS; i++) {
        const WORD k = (WORD)(i * 4), t[6] = {k, (WORD)(k + 1), (WORD)(k + 2), (WORD)(k + 2), (WORD)(k + 1), (WORD)(k + 3)};
        memcpy(w, t, 12);
        w += 6;
    }
    r.ib->Unlock();
    r.vb = v;
    r.bad = false;
    Log("rain all around: ready");
    return true;
}
static void LeavesDraw(IDirect3DDevice9*, State&, const float*, const float*, float);
static void TwistDraw(IDirect3DDevice9*, State&, const float*, const float*);
// c: the numbers the game's own rain is drawn with (all places in them are in the world)
static void RainDraw(IDirect3DDevice9* d, const float* c, const D3DSURFACE_DESC& s) try {
    auto& r = g_rb;
    if (r.drawn || g_show < .02f || !RainMake(d)) return;
    r.drawn = true;
    State k(d);
    const float *P = c, *eye = c + 14 * 4;
    float f[3] = {P[12], P[13], P[14]};
    const float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(l > 1e-6f)) return;
    for (float& x : f) x /= l;
    const float S[3] = {52, 40, 52}, ahead = 24;
    double lo[3];
    float v[24];
    for (int a = 0; a < 3; a++) {
        lo[a] = eye[a] + f[a] * ahead - S[a] * .5;
        const double q = (r.at[a] - lo[a]) / S[a];
        v[a] = (float)(q - floor(q));
    }
    const float px = 2 / (sqrtf(P[0] * P[0] + P[1] * P[1] + P[2] * P[2]) * s.Width), wind = (float)r.last, down = 17 + 4 * g_storm,
                n = sqrtf(wind * wind + down * down);
    v[3] = px * .62f;
    v[4] = S[0];
    v[5] = S[1];
    v[6] = S[2];
    v[7] = 0;
    for (int a = 0; a < 3; a++) v[8 + a] = (float)lo[a];
    v[11] = std::min(1.f, .10f + .95f * g_rain);
    for (int a = 0; a < 3; a++) v[12 + a] = eye[a];
    v[15] = (.34f + .20f * g_storm) * g_show;
    v[16] = WINDX * wind / n;
    v[17] = -down / n;
    v[18] = WINDZ * wind / n;
    v[19] = .75f + .55f * g_storm;
    v[20] = .0055f;
    v[21] = .30f;
    v[22] = v[23] = 0;
    d->SetVertexShaderConstantF(8, v, 6);
    float p[8] = {0, .8f, .6f, .85f, .05f, .055f, .06f, 0};
    d->SetPixelShaderConstantF(0, p, 2);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    k.R(D3DRS_DESTBLEND, D3DBLEND_ONE);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_CULLMODE, 1);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_FOGENABLE, 0);
    k.R(D3DRS_STENCILENABLE, 0);
    o_svs2(d, r.vs);
    d->SetPixelShader(r.ps);
    d->SetVertexDeclaration(r.decl);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    d->SetStreamSource(0, r.vb, 0, 16);
    d->SetIndices(r.ib);
    o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, DROPS * 4, 0, DROPS * 2);
    TwistDraw(d, k, P, eye);
    LeavesDraw(d, k, eye, f, px);
    static int said = 0;
    if (!said++) Log("first rain of our own: eye %.0f %.0f %.0f, wind %.1f, rain %.2f", eye[0], eye[1], eye[2], wind, g_rain);
} catch (...) {}
// a large swarm of drifting things is about to be drawn: is it rain?  true: its numbers were changed and must be put back (into c)
static bool RainSeen(IDirect3DDevice9* d, INT base, UINT mi, UINT nv, float* c) {
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    D3DSURFACE_DESC s;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return false;
    struct R {
        IDirect3DVertexBuffer9* b;
        ~R() { b->Release(); }
    } rel{vb};
    if (st != 168 || !MainPicture(d, s)) return false;
    Fall F = {0, false};
    {
        Lock l;
        auto i = g_fall.find(vb);
        if (i != g_fall.end()) F = i->second;
        else {
            void* p;
            const UINT at = of + (UINT)((base + (INT)mi) * 168);
            if (SUCCEEDED(vb->Lock(at, 168, &p, D3DLOCK_READONLY))) {
                const float* x = (float*)p;
                F.v = x[34];
                F.rain = x[34] < -9 && x[22] > 4;
                vb->Unlock();
            }
            if (g_fall.size() > 500) g_fall.clear();
            g_fall[vb] = F;
            static int said = 0;
            if (said++ < 20) Log("many small things: %u, falling at %.1f, from %.1f high: %s", nv / 4, -F.v, 0.f, F.rain ? "rain" : "not rain");
        }
    }
    if (!F.rain || FAILED(d->GetVertexShaderConstantF(0, c, 28))) return false;
    const float z = c[27 * 4], i = z > .01f ? std::min(1.f, 1 / z) : 0;
    g_rainNow = std::max(g_rainNow, i);
    if (!g_storms || !(g_stormOn > 0) || g_show < .02f) return false;
    const float w[8] = {WINDX * (float)g_rb.last * 50 * g_show, 0, WINDZ * (float)g_rb.last * 50 * g_show, c[103], .02f, c[105], c[106], c[107]};
    d->SetVertexShaderConstantF(25, w, 2);
    return true;
} // the game's own few drops go with the wind
