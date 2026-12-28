// The tornado.  One comes with those rare storms that tear a tree out at home: first the siren, then the funnel, which goes past the house, through the lots in
// its way and off again
#pragma once
#include "twist_sh.h"
static float TWLEAD = 22; // seconds of siren before it comes down
static float g_twChance = 1;
static bool g_twCall = false;
static float g_windBase = .6435011f, g_windPlay = 0;
static double g_windClock = 0; // in a hundred heavy rains; asked for with the keys; where this storm blows from
static float g_tornado = 1;    // 1: such storms bring one
static float g_twWind = 1, g_twSize = 1, g_twDebris = 1;
static int g_twDays = 7; // how hard it blows, how wide it is, how much flies in it; days between two
struct Twist {
    int phase = 0, no = 0;
    double t = 0;
    float qx = 0, qz = 0, dx = 0, dz = 0, y = 0, x = 0, z = 0, down = 0, all = 0, near_ = 1e9f;
    bool passed = false;
    IDirect3DVertexShader9 *vs = 0, *bv = 0, *pv = 0;
    IDirect3DPixelShader9 *ps = 0, *bp = 0, *pp = 0;
    IDirect3DVertexDeclaration9* pd = 0;
    IDirect3DVertexBuffer9* vb = 0;
    IDirect3DIndexBuffer9* ib = 0;
    IDirect3DVertexDeclaration9 *de = 0, *bd = 0;
    bool bad = false, said = false;
};
static Twist g_tw; // phase 1: the siren, 2: it is here, 3: just gone
// --- sound: two voices mixed by hand, so that nothing else is cut off by them
struct Voice {
    const short* s = 0;
    size_t n = 0, at = 0;
    bool loop = false;
    volatile float want = 0;
    float v = 0;
};
static Voice g_vo[3];
static volatile bool g_voRun = false;
static DWORD WINAPI VoiceRun(void*) {
    HMODULE m = LoadLibraryW(L"winmm.dll");
    if (!m) {
        g_voRun = false;
        return 0;
    }
    auto op = (decltype(&waveOutOpen))GetProcAddress(m, "waveOutOpen");
    auto pr = (decltype(&waveOutPrepareHeader))GetProcAddress(m, "waveOutPrepareHeader");
    auto wr = (decltype(&waveOutWrite))GetProcAddress(m, "waveOutWrite");
    auto re = (decltype(&waveOutReset))GetProcAddress(m, "waveOutReset");
    auto un = (decltype(&waveOutUnprepareHeader))GetProcAddress(m, "waveOutUnprepareHeader");
    auto cl = (decltype(&waveOutClose))GetProcAddress(m, "waveOutClose");
    if (!op || !pr || !wr || !re || !un || !cl) {
        g_voRun = false;
        return 0;
    }
    WAVEFORMATEX f = {};
    f.wFormatTag = 1;
    f.nChannels = 1;
    f.nSamplesPerSec = 22050;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 2;
    f.nAvgBytesPerSec = 44100;
    HWAVEOUT h = 0;
    HANDLE ev = CreateEventA(0, 0, 0, 0);
    if (op(&h, WAVE_MAPPER, &f, (DWORD_PTR)ev, 0, CALLBACK_EVENT) != 0) {
        CloseHandle(ev);
        g_voRun = false;
        return 0;
    }
    const int N = 1764, B = 4;
    static short buf[B][N];
    WAVEHDR hd[B] = {};
    for (int i = 0; i < B; i++) {
        hd[i].lpData = (char*)buf[i];
        hd[i].dwBufferLength = N * 2;
        pr(h, &hd[i], sizeof hd[i]);
        hd[i].dwFlags |= WHDR_DONE;
    }
    int quiet = 0;
    while (quiet < 40) {
        bool any = false;
        for (int i = 0; i < B; i++)
            if (hd[i].dwFlags & WHDR_DONE) {
                DWORD who = 0;
                GetWindowThreadProcessId(GetForegroundWindow(), &who);
                const bool front = who == GetCurrentProcessId();
                bool live = false;
                for (int k = 0; k < N; k++) {
                    float x = 0;
                    for (auto& v : g_vo) {
                        if (!v.s) continue;
                        v.v += ((front ? v.want : 0) - v.v) * .0004f;
                        if (v.at >= v.n) {
                            if (!v.loop) {
                                v.s = 0;
                                continue;
                            }
                            v.at = 0;
                        }
                        x += v.s[v.at++] * v.v;
                        live = true;
                    }
                    buf[i][k] = (short)std::max(-32000.f, std::min(32000.f, x));
                }
                for (auto& v : g_vo)
                    if (v.loop && v.want <= 0 && v.v < .002f) v.s = 0;
                quiet = live ? 0 : quiet + 1;
                hd[i].dwFlags &= ~WHDR_DONE;
                wr(h, &hd[i], sizeof hd[i]);
                any = true;
            }
        if (!any) WaitForSingleObject(ev, 50);
    }
    re(h);
    for (auto& x : hd) un(h, &x, sizeof x);
    cl(h);
    CloseHandle(ev);
    g_voRun = false;
    return 0;
}
static bool VoiceStart(int i, int part, bool loop) {
    auto& v = g_vo[i];
    if (v.s) return true;
    static std::vector<BYTE> own[3];
    auto& w = own[i];
    if (w.empty()) {
        PackAll(part, w);
        if (w.size() < 44 || memcmp(&w[0], "RIFF", 4) || w[22] != 1 || *(DWORD*)&w[24] != 22050 || w[34] != 16) w.clear();
    }
    for (size_t k = 12; k + 8 <= w.size();) {
        DWORD z;
        memcpy(&z, &w[k + 4], 4);
        if (!memcmp(&w[k], "data", 4)) {
            v.n = std::min<size_t>(z, w.size() - k - 8) / 2;
            v.at = 0;
            v.loop = loop;
            v.v = 0;
            v.s = (const short*)&w[k + 8];
            break;
        }
        k += 8 + (size_t)z + (z & 1);
    }
    if (v.s && !g_voRun) {
        g_voRun = true;
        if (HANDLE t = CreateThread(0, 0, VoiceRun, 0, 0, 0)) CloseHandle(t);
        else
            g_voRun = false;
    }
    return v.s != 0;
}
// --- its way
static bool HouseAt(const LotHere& l, float& x, float& z) {
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (auto& m : g_rf.m)
        if (m.used && fabsf(m.lx - l.W[3]) < .6f && fabsf(m.lz - l.W[11]) < .6f && !m.v.empty()) {
            lo[0] = std::min(lo[0], m.lo[0]);
            lo[1] = std::min(lo[1], m.lo[2]);
            hi[0] = std::max(hi[0], m.hi[0]);
            hi[1] = std::max(hi[1], m.hi[2]);
        }
    float u, w;
    const bool ok = hi[0] > lo[0];
    if (ok) {
        u = (lo[0] + hi[0]) * .5f;
        w = (lo[1] + hi[1]) * .5f;
    } else {
        u = (l.e.a0 + l.e.a1) * .5f;
        w = (l.e.b0 + l.e.b1) * .5f;
    }
    x = l.W[3] + l.W[0] * u + l.W[2] * w;
    z = l.W[11] + l.W[8] * u + l.W[10] * w;
    return ok;
}
static Hurt* HurtOf(const LotHere& l, Rnd& r) {
    if (!(g_houseHits > 0)) return 0;
    for (auto& o : g_hurts)
        if (fabsf(o.x - l.W[3]) < .6f && fabsf(o.z - l.W[11]) < .6f) return &o;
    if (g_hurts.size() >= 40) return 0;
    Hurt n = {};
    n.x = l.W[3];
    n.z = l.W[11];
    n.amount = .002f;
    n.seed = 1 + floorf(r.U() * 50) + .3f;
    n.low = 1.6f;
    n.torn = .002f;
    g_hurts.push_back(n);
    return &g_hurts.back();
}
static void TwistStop() {
    auto& w = g_tw;
    w.phase = 0;
    w.all = 0;
    w.near_ = 1e9f;
    for (auto& v : g_vo) v.want = 0;
}
// the houses round about, as last seen: lots that have a roof
struct TownLot {
    LotHere l;
    float x, z, shut;
};
static std::vector<TownLot> g_town;
static void TownSee() {
    for (auto& l : g_lotsNow) {
        bool roof = false;
        for (auto& t : g_roofLots) roof |= fabsf(t.x - l.W[3]) < .6f && fabsf(t.z - l.W[11]) < .6f;
        if (!roof) continue;
        TownLot* o = 0;
        for (auto& t : g_town)
            if (fabsf(t.l.W[3] - l.W[3]) < .6f && fabsf(t.l.W[11] - l.W[11]) < .6f) o = &t;
        if (!o) {
            if (g_town.size() >= 64) g_town.erase(g_town.begin());
            g_town.push_back({});
            o = &g_town.back();
        }
        const float s = o->shut;
        o->l = l;
        o->shut = s;
        HouseAt(l, o->x, o->z);
    }
}
// one tornado is enough: the next can come a week later at the earliest (or in a game loaded anew).  What the script tells: 90 the day, 91 which loading of the
// game this is
static int g_twDay = 0, g_twLoad = 0;
static bool g_twHad = false;
static void TwistDay(int* v) {
    v[0] = v[1] = 0;
    if (!g_boxLive || !BoxRead(g_box + 360, v, 8)) v[0] = v[1] = 0;
}
static bool TwistMay() {
    if (!g_twHad) return true;
    int v[2];
    TwistDay(v);
    if (v[1] && v[1] != g_twLoad) return true;
    return v[0] && g_twDay && (v[0] >= g_twDay + g_twDays || v[0] < g_twDay);
}
// the storm that brings it has begun
static bool TwistBegin(Rnd& r) {
    auto& w = g_tw;
    if (!(g_tornado > 0) || w.phase) return true;
    for (auto& l : g_lotsNow)
        if (IsHome(l)) {
            float x, z;
            HouseAt(l, x, z);
            const float a = r.U(-3.14159f, 3.14159f), off = r.U(-19.f, 19.f);
            w.dx = cosf(a);
            w.dz = sinf(a);
            x -= w.dz * off;
            z += w.dx * off; // from anywhere to anywhere: close by the house, not always over it
            w.qx = x;
            w.qz = z;
            w.y = l.W[7];
            w.t = 0;
            w.no++;
            w.phase = 1;
            {
                int v[2];
                TwistDay(v);
                g_twHad = true;
                g_twDay = v[0];
                g_twLoad = v[1];
            }
            w.passed = false;
            w.down = 0;
            w.all = 0;
            Log("a tornado is on its way: siren now, past %.0f %.0f, towards %.2f %.2f", x, z, w.dx, w.dz);
            if (g_sound > 0 && VoiceStart(0, PACK_SIREN, false)) g_vo[0].want = .62f * g_sound * .01f;
            return true;
        }
    static int said = 0;
    if (said++ < 5) Log("no tornado yet: home is not in sight");
    return false;
}
// the way it throws what stands here: round it as it turns, in towards it, and along with it
static float TwistPush(float x, float z, Rnd& r) {
    auto& w = g_tw;
    const float d = hypotf(w.x - x, w.z - z) + .1f, ox = (w.x - x) / d, oz = (w.z - z) / d, k = Sat(d / 4);
    return atan2f(w.dz * .7f + (ox * .75f + oz * .35f) * k, w.dx * .7f + (-oz * .75f + ox * .35f) * k) + r.U(-.24f, .24f);
}
static float TWV = 7.f;
static const float TWIN = 20, TWOUT = 44; // m/s; seconds until it is at the house, and until it is gone again
static void TwistFrame(float dt, Rnd& r) {
    auto& w = g_tw;
    const DWORD now = GetTickCount();
    {
        static DWORD at = 0;
        if (now - at > 400) {
            at = now;
            TownSee();
        }
    }
    if (!w.phase) return;
    w.t += dt;
    w.near_ = 1e9f;
    if (w.phase == 1 && w.t >= TWLEAD) {
        w.phase = 2;
        Log("the tornado comes down");
        if (g_sound > 0) VoiceStart(1, PACK_ROAR, true);
    }
    if (w.phase == 3) {
        if (w.t > TWLEAD + TWIN + TWOUT + 6) w.phase = 0;
        return;
    }
    if (w.phase != 2) return;
    const float s = (float)(w.t - TWLEAD - TWIN);
    w.x = w.qx + w.dx * TWV * s - w.dz * 5 * sinf(s * .33f);
    w.z = w.qz + w.dz * TWV * s + w.dx * 5 * sinf(s * .33f);
    w.down = Sat((s + TWIN) / 6.5f) * Sat((TWOUT - s) / 11.f);
    w.all = Sat((s + TWIN) / 3) * Sat((TWOUT - s) / 8.f);
    if (w.phase == 2 && s >= TWOUT) {
        w.phase = 3;
        g_vo[1].want = 0;
        {
            int n = 0, o = 0;
            float most = 0;
            for (auto& h : g_hurts) {
                bool hm = false;
                for (auto& q : g_homes) hm |= fabsf(q.x - h.x) < .6f && fabsf(q.z - h.z) < .6f;
                if (hm) most = h.amount;
                else if (h.amount > .3f)
                    n++;
            }
            for (auto& q : g_downs) o += q.away != 0;
            Log("the tornado is gone: home roof %.2f, %d of %u houses near by damaged, %d trees down there", most, n, (unsigned)g_town.size(), o);
        }
        DownSave();
        return;
    }
    const double e[3] = {w.x - g_g.eyeW[0], w.y + 8 - g_g.eyeW[1], w.z - g_g.eyeW[2]};
    const float far_ = (float)sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
    g_vo[1].want = g_sound * .01f * w.all * std::min(.95f, std::max(.10f, 1.15f - far_ / 130));
    if (w.down < .75f) return;
    for (auto& T : g_town) {
        const auto& l = T.l;
        const float x = T.x, z = T.z;
        const float d = hypotf(w.x - x, w.z - z);
        bool home = IsHome(l);
        if (home) w.near_ = std::min(w.near_, d);
        if (d > (home ? 32 : 46)) continue;
        const bool fresh = T.shut != (float)w.no;
        Hurt* h = HurtOf(l, r);
        if (!h) continue;
        if (fresh) {
            T.shut = (float)w.no;
            Log("the tornado reaches the roof of %s at %.0f %.0f, %.0f m away", home ? "home" : "a neighbour", x, z, d);
        } // the roofs near by
        const float lim = home ? 1.92f : 1.18f + .70f * Frac(h->seed * .371f + l.W[3] * .013f) * Sat(1.9f - d / 26);
        if (h->amount < lim) {
            h->amount = std::min(lim, h->amount + dt * (home ? .40f : .42f * Sat(1.6f - d / 32)) * (home ? Sat(1.5f - d / 24) : 1.f));
            const float q = hypotf(w.dx, w.dz) + .01f, ox = (w.x - x) / (d + .1f), oz = (w.z - z) / (d + .1f), wx = (w.dx * .7f - oz * .7f + ox * .35f) / q,
                        wz = (w.dz * .7f + ox * .7f + oz * .35f) / q;
            h->wx = wx * l.W[0] + wz * l.W[8];
            h->wz = wx * l.W[2] + wz * l.W[10];
        }
    }
    // trees on other people's lots
    static DWORD last = 0;
    static int n = 0;
    if (s < -TWIN + 7) n = 0;
    int air = 0;
    for (auto& q : g_downs) air += !q.hit && q.at && now - q.at < 4000;
    if (g_fallenTrees > 0 && n < 10 && air < 2 && now - last > 1800 && g_downs.size() < 60)
        for (auto& t : g_tall)
            if (t.H > 4.5f && hypotf(t.x - w.x, t.z - w.z) < 13.f) {
                bool home = false;
                const LotHere* on = 0;
                for (auto& T : g_town) home |= IsHome(T.l) && Inside(T.l, t.x, t.z, 1.5f);
                for (auto& l : g_lotsNow)
                    if (Inside(l, t.x, t.z, .3f)) {
                        on = &l;
                        home |= IsHome(l);
                    }
                if (home) continue;
                bool dn = false;
                for (auto& q : g_downs) dn |= fabs(q.x - t.x) < .8 && fabs(q.z - t.z) < .8;
                if (dn) continue;
                last = now;
                if (r.U() < .15f) break;
                n++;
                Down q = {};
                q.x = t.x;
                q.y = t.y;
                q.z = t.z;
                q.H = t.H;
                q.t0 = t.t0;
                q.t1 = t.t1;
                q.sz = t.sz;
                q.yaw = TwistPush(t.x, t.z, r);
                q.at = now | 1;
                q.skin = t.skin;
                q.ground = on && fabsf(on->W[7] - t.y) < 1.5f ? on->W[7] : 0;
                q.away = 1;
                if (!on) q.step = 9;
                g_downs.push_back(q);
                DownSave();
                Log("the tornado tears out a tree %s: %.0f %.0f", on ? "in the neighbourhood" : "on open land", t.x, t.z);
                break;
            }
}
// what the storm did elsewhere is put right together with one's own house, while the picture is black
static bool HurtAtHome(const Hurt& h) {
    for (auto& o : g_homes)
        if (fabsf(o.x - h.x) < .6f && fabsf(o.z - h.z) < .6f) return true;
    return false;
}
static int TownCount() {
    int n = 0;
    for (auto& h : g_hurts) n += h.amount > .3f && !HurtAtHome(h);
    for (auto& t : g_downs) n += t.away != 0;
    return n;
}
static void TownMend() {
    size_t n = g_hurts.size() + g_downs.size();
    for (size_t i = 0; i < g_hurts.size();)
        if (HurtAtHome(g_hurts[i])) i++;
        else
            g_hurts.erase(g_hurts.begin() + i);
    for (size_t i = 0; i < g_downs.size();)
        if (g_downs[i].away) g_downs.erase(g_downs.begin() + i);
        else
            i++;
    n -= g_hurts.size() + g_downs.size();
    RoofDrop();
    DownSave();
    Log("the neighbours' damage is repaired: %u things", (unsigned)n);
}
// --- the picture goes black while the crew works: 92 the script asks for it (another number each time), 93 how far it is (1 going dark, 2 black, 3 coming
// back, 0 over), 94 the script has done its part
static const float SCSTEP = .1f;
struct Scene {
    int phase = 0, seen = 0;
    double t = 0;
    DWORD last = 0;
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    bool bad = false, done = false;
};
static Scene g_sc;
static void SceneTalk() {
    auto& s = g_sc;
    int v[3];
    if (!g_boxLive || !BoxRead(g_box + 368, v, 12)) return;
    if (v[0] == 0) s.seen = 0;
    else if (v[0] != s.seen && !s.phase) {
        s.seen = v[0];
        s.phase = 1;
        s.t = 0;
        s.last = GetTickCount();
        s.done = false;
        Log("the crew works: the picture goes black");
        if (g_sound > 0 && VoiceStart(2, PACK_WORK, false)) g_vo[2].want = .95f * g_sound * .01f;
    }
    s.done = s.phase && v[2] != 0;
    const int p = s.phase;
    if (p != v[1]) BoxWrite(g_box + 372, &p, 4);
}
static void SceneDraw(IDirect3DDevice9* d) {
    auto& s = g_sc;
    if (!s.phase) return;
    const DWORD now = GetTickCount();
    s.t += std::min(SCSTEP, (now - s.last) * .001f);
    s.last = now;
    static double back = 0;
    float dark = 1;
    if (s.phase == 1) {
        dark = Sat((float)s.t / 1.7f);
        if (s.t > 1.9) s.phase = 2;
    } else if (s.phase == 2) {
        if ((s.t > 12.6 && s.done) || s.t > 28) {
            s.phase = 3;
            back = s.t;
            Log("the picture comes back after %.1f s%s", s.t, s.done ? "" : " (the script did not answer)");
        }
    } else {
        dark = 1 - Sat((float)(s.t - back) / 2.1f);
        if (dark <= 0) {
            s.phase = 0;
            return;
        }
    }
    dark = dark * dark * (3 - 2 * dark);
    if (s.bad) return;
    const D3DVERTEXELEMENT9 e[] = {{0, 0, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
    if (!s.vs &&
        (FAILED(d->CreateVertexShader(S_SigVS, &s.vs)) || FAILED(d->CreatePixelShader(S_BlackPS, &s.ps)) || FAILED(d->CreateVertexDeclaration(e, &s.decl)))) {
        s.bad = true;
        return;
    }
    IDirect3DSurface9* b = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b))) return;
    {
        State k(d);
        D3DSURFACE_DESC q;
        b->GetDesc(&q);
        for (int i = 1; i < 4; i++)
            if (k.rt[i]) d->SetRenderTarget(i, 0);
        d->SetRenderTarget(0, b);
        d->SetDepthStencilSurface(0);
        const D3DVIEWPORT9 vp = {0, 0, q.Width, q.Height, 0, 1};
        d->SetViewport(&vp);
        const bool own = SUCCEEDED(d->BeginScene());
        k.R(D3DRS_ZENABLE, 0);
        k.R(D3DRS_ALPHABLENDENABLE, 1);
        k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        k.R(D3DRS_BLENDOP, 1);
        k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
        k.R(D3DRS_ALPHATESTENABLE, 0);
        k.R(D3DRS_STENCILENABLE, 0);
        k.R(D3DRS_CULLMODE, 1);
        k.R(D3DRS_FILLMODE, 3);
        k.R(D3DRS_COLORWRITEENABLE, 7);
        k.R(D3DRS_SCISSORTESTENABLE, 0);
        k.R(D3DRS_CLIPPLANEENABLE, 0);
        k.R(D3DRS_FOGENABLE, 0);
        k.R(D3DRS_SRGBWRITEENABLE, 0);
        o_svs2(d, s.vs);
        d->SetPixelShader(s.ps);
        d->SetVertexDeclaration(s.decl);
        d->SetStreamSourceFreq(0, 1);
        d->SetStreamSourceFreq(1, 1);
        const float c[4] = {0, 0, 0, dark}, v[16] = {-1, 1, 0, 0, 1, 1, 1, 0, -1, -1, 0, 1, 1, -1, 1, 1};
        d->SetPixelShaderConstantF(0, c, 1);
        d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, 16);
        if (own) d->EndScene();
    }
    b->Release();
}
// everything bends the way it goes, the more the nearer it is; afterwards the wind turns back to where it always comes from
static void TwistWind(float dt) {
    auto& w = g_tw;
    const bool on = w.phase == 1 || w.phase == 2;
    static uint32_t sd = GetTickCount() * 31 + 17;
    static Rnd wr = {sd | 1};
    static bool wet = false;
    if (!wet && g_rain > .06f) {
        wet = true;
        g_windBase = wr.U(-3.14159f, 3.14159f);
        g_windClock = wr.U(0, 900);
        Log("a new rain: the wind blows towards %.2f %.2f", cosf(g_windBase), sinf(g_windBase));
    } else if (wet && g_rain < .01f)
        wet = false;
    g_windClock += dt;
    g_windPlay += ((wet ? 1.f : 0.f) - g_windPlay) * std::min(1.f, dt * .2f);
    if (!wet && g_windPlay < .002f) g_windPlay = 0;
    float want = 0, a = g_windBase +
                        g_windPlay * (.20f * (float)sin(g_windClock * .021) + .09f * (float)sin(g_windClock * .057 + 1)); /* it veers a little as it goes on */
    if (on) {
        a = atan2f(w.dz, w.dx);
        want = .22f;
        if (w.phase == 2) {
            const double x = w.x - g_g.eyeW[0], z = w.z - g_g.eyeW[2];
            want = .35f + .65f * w.all * Sat(1.45f - (float)sqrt(x * x + z * z) / 110);
        }
    }
    g_wild += (want * g_twWind * g_show - g_wild) * std::min(1.f, dt * .8f);
    if (g_wild < .001f && !on) g_wild = 0;
    const float now = atan2f(WINDZ, WINDX);
    float d = a - now;
    while (d > 3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    const float n = fabsf(d) < .0005f ? a : now + d * std::min(1.f, dt * (on ? .45f : g_storm < .05f ? .35f : .10f));
    WINDX = cosf(n);
    WINDZ = sinf(n);
    if (!on && g_windPlay == 0 && g_windBase == .6435011f && fabsf(d) < .0005f) {
        WINDX = .8f;
        WINDZ = .6f;
    }
}
// --- its looks
static bool TwistMake(IDirect3DDevice9* d) {
    auto& w = g_tw;
    if (w.vb) return true;
    if (w.bad) return false;
    w.bad = true;
    const int A = 56, H = 44;
    const D3DVERTEXELEMENT9 e[] = {{0, 0, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()},
                            b[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                   {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
                                   D3DDECL_END()},
                            q[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                                   {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
                                   {0, 16, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_TEXCOORD, 0},
                                   D3DDECL_END()};
    void* p;
    IDirect3DVertexBuffer9* v = 0;
    if (FAILED(d->CreateVertexShader(S_TwistVS, &w.vs)) || FAILED(d->CreatePixelShader(S_TwistPS, &w.ps)) || FAILED(d->CreateVertexShader(S_BitVS, &w.bv)) ||
        FAILED(d->CreatePixelShader(S_BitPS, &w.bp)) || FAILED(d->CreateVertexShader(S_PuffVS, &w.pv)) || FAILED(d->CreatePixelShader(S_PuffPS, &w.pp)) ||
        FAILED(d->CreateVertexDeclaration(q, &w.pd)) || FAILED(d->CreateVertexDeclaration(e, &w.de)) || FAILED(d->CreateVertexDeclaration(b, &w.bd)) ||
        FAILED(d->CreateVertexBuffer((A + 1) * (H + 1) * 8, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &v, 0)) ||
        FAILED(d->CreateIndexBuffer(A * H * 12, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &w.ib, 0))) {
        Log("the tornado cannot be shown here");
        return false;
    }
    v->Lock(0, 0, &p, 0);
    float* o = (float*)p;
    for (int y = 0; y <= H; y++)
        for (int x = 0; x <= A; x++) {
            *o++ = (float)x / A;
            *o++ = (float)y / H;
        }
    v->Unlock();
    w.ib->Lock(0, 0, &p, 0);
    WORD* i = (WORD*)p;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < A; x++) {
            const WORD a = (WORD)(y * (A + 1) + x), t[6] = {a, (WORD)(a + 1), (WORD)(a + A + 1), (WORD)(a + A + 1), (WORD)(a + 1), (WORD)(a + A + 2)};
            memcpy(i, t, 12);
            i += 6;
        }
    w.ib->Unlock();
    w.vb = v;
    w.bad = false;
    return true;
}
// how light it is: the picture as it stands, taken together (0: not known yet)
static const float* SceneLight(IDirect3DDevice9* d) {
    static float L[3];
    static bool known = false;
    static IDirect3DSurface9* m = 0;
    auto& s = g_lightS;
    static UINT at = 0;
    static int st = 0;
    const UINT now = WindNo();
    if (!s) st = 0;
    if (!s && FAILED(d->CreateRenderTarget(8, 8, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s, 0))) s = 0;
    if (!m && FAILED(d->CreateOffscreenPlainSurface(8, 8, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &m, 0))) m = 0;
    if (s && m) {
        if (st == 1 && now - at > 4) {
            D3DLOCKED_RECT q;
            if (SUCCEEDED(m->LockRect(&q, 0, D3DLOCK_READONLY))) {
                float a[3] = {};
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++)
                        for (int c = 0; c < 3; c++) a[c] += ((BYTE*)q.pBits)[y * q.Pitch + x * 4 + 2 - c] / (255.f * 64);
                m->UnlockRect();
                const float gr = a[0] * .3f + a[1] * .59f + a[2] * .11f;
                for (int c = 0; c < 3; c++) {
                    const float g = (gr * .8f + a[c] * .2f) * 1.35f + .02f;
                    L[c] += (g - L[c]) * (known ? .25f : 1.f);
                }
                if (!known) {
                    known = true;
                    Log("light of the picture: %.2f %.2f %.2f", L[0], L[1], L[2]);
                }
                g_lum = L[0] * .3f + L[1] * .59f + L[2] * .11f;
            }
            st = 0;
        } else if (st == 0 && now - at > 15) {
            IDirect3DSurface9* rt = 0;
            d->GetRenderTarget(0, &rt);
            if (rt) {
                D3DSURFACE_DESC e;
                rt->GetDesc(&e);
                IDirect3DSurface9* from = rt;
                auto& r = g_rf;
                if (e.MultiSampleType != D3DMULTISAMPLE_NONE)
                    from = r.picS && r.w == e.Width && r.h == e.Height && r.f == e.Format && SUCCEEDED(d->StretchRect(rt, 0, r.picS, 0, D3DTEXF_NONE)) ? r.picS
                                                                                                                                                       : 0;
                if (from && SUCCEEDED(d->StretchRect(from, 0, s, 0, D3DTEXF_LINEAR)) && SUCCEEDED(d->GetRenderTargetData(s, m))) st = 1;
                at = now;
                rt->Release();
            }
        }
    }
    return known ? L : 0;
}
static void TwistDraw(IDirect3DDevice9* d, State& k, const float* P, const float* eye) {
    auto& w = g_tw;
    if (!g_hurts.empty() || w.phase == 2) {
        SceneLight(d);
        g_lightLate = WindNo();
    }
    if (w.phase != 2 || w.all * g_show < .01f || !TwistMake(d)) return;
    const float all = w.all * g_show, t = (float)fmod(w.t, 600.);
    const float* L = SceneLight(d);
    static const float L0[3] = {.2f, .2f, .22f};
    if (!L) L = L0;
    if (!w.said) {
        w.said = true;
        Log("the tornado is drawn at %.0f %.0f, light %.2f %.2f %.2f", w.x, w.z, L[0], L[1], L[2]);
    }
    k.R(D3DRS_ZENABLE, 1);
    k.R(D3DRS_ZWRITEENABLE, 0);
    k.R(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    k.R(D3DRS_ALPHABLENDENABLE, 1);
    k.R(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    k.R(D3DRS_BLENDOP, 1);
    k.R(D3DRS_SEPARATEALPHABLENDENABLE, 0);
    k.R(D3DRS_ALPHATESTENABLE, 0);
    k.R(D3DRS_STENCILENABLE, 0);
    k.R(D3DRS_COLORWRITEENABLE, 7);
    k.R(D3DRS_FOGENABLE, 0);
    d->SetStreamSourceFreq(0, 1);
    d->SetStreamSourceFreq(1, 1);
    d->SetVertexShaderConstantF(0, P, 4);
    const float foot[4] = {w.x, w.y - .6f, w.z, t}, ec[4] = {eye[0], eye[1], eye[2], 0}, tint[4] = {L[0], L[1], L[2], all};
    d->SetVertexShaderConstantF(4, foot, 1);
    d->SetPixelShaderConstantF(0, tint, 1);
    d->SetPixelShaderConstantF(2, ec, 1);
    auto sheet = [&](bool dust, int i, bool back) {
        const float out = dust ? 1.f - .3f * i : 1.f - .31f * i,
                    sh[4] = {dust ? (11.f - 3.4f * i) * (.4f + .6f * w.down) * g_twSize : 3.4f * g_twSize, dust ? 0.f : 21.f * g_twSize,
                             dust ? (8.5f + 1.5f * i) * (.3f + .7f * w.down) : 130.f, out},
                    ey[4] = {eye[0], eye[1], eye[2], dust ? 1.f : 0.f}, le[4] = {-w.dx * 13, -w.dz * 13, w.down, all},
                    wa[4] = {t, (float)i, dust ? 1.f : 0.f, w.down}, si[4] = {sh[2], 0, 0, 0};
        k.R(D3DRS_CULLMODE, back ? D3DCULL_CW : D3DCULL_CCW);
        d->SetVertexShaderConstantF(5, sh, 1);
        d->SetVertexShaderConstantF(6, ey, 1);
        d->SetVertexShaderConstantF(7, le, 1);
        d->SetPixelShaderConstantF(1, wa, 1);
        d->SetPixelShaderConstantF(3, si, 1);
        o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, 57 * 45, 0, 56 * 44 * 2);
    };
    auto use = [&] {
        o_svs2(d, w.vs);
        d->SetPixelShader(w.ps);
        d->SetVertexDeclaration(w.de);
        d->SetStreamSource(0, w.vb, 0, 8);
        d->SetIndices(w.ib);
    };
    use();
    const bool foot_ = w.down > .6f;
    // clouds of dirt round its foot, the farther ones first
    struct Q {
        float x, y, z;
        DWORD c;
        float u, v, s, t;
    };
    struct Puff {
        float p[3], r, s, a, far_;
        DWORD c;
    };
    static std::vector<Puff> pf;
    static std::vector<Q> pq;
    float F[3] = {w.x - eye[0], w.y + 6 - eye[1], w.z - eye[2]};
    const float mid = sqrtf(F[0] * F[0] + F[1] * F[1] + F[2] * F[2]) + .01f;
    for (float& e : F) e /= mid;
    const float hr = sqrtf(F[0] * F[0] + F[2] * F[2]) + 1e-4f, RR[3] = {F[2] / hr, 0, -F[0] / hr},
                UU[3] = {F[1] * RR[2] - F[2] * RR[1], F[2] * RR[0] - F[0] * RR[2], F[0] * RR[1] - F[1] * RR[0]};
    const float us = UU[1] < 0 ? -1.f : 1.f;
    pf.clear();
    if (foot_) {
        auto fr = [](float x) { return x - floorf(x); };
        const float g = Sat((w.down - .6f) * 2.8f);
        for (int i = 0; i < 92; i++) {
            const float a = fr(i * .7548f + .11f), b = fr(i * .5698f + .37f), c = fr(i * .3247f + .71f), life = fr(t * (.10f + .07f * b) + c),
                        in = i % 3 ? 1.f : 0.f, h = (in ? life * (3.5f + 7.5f * a) : life * life * (12 + 16 * a)),
                        rr = (in ? (4.6f + 7.5f * b) * (.55f + .75f * life) : (2.7f + h * .12f) + 1.3f * b) * g_twSize,
                        an = a * 6.283f + t * (in ? 1.05f + .5f * c : 2.3f) + life * 1.5f;
            Puff q;
            q.r = (in ? 1.9f + 3.4f * life + 1.2f * c : 1.3f + 2.2f * life) * g;
            q.p[0] = w.x + cosf(an) * rr - w.dx * 13 * (h / 130) * (h / 130);
            q.p[1] = w.y + h + q.r * .35f;
            q.p[2] = w.z + sinf(an) * rr - w.dz * 13 * (h / 130) * (h / 130);
            q.s = a * 9 + i;
            q.a = Sat(life * 7) * Sat((1 - life) * 2.6f) * (in ? .62f : .70f) * g;
            q.far_ = (q.p[0] - eye[0]) * F[0] + (q.p[1] - eye[1]) * F[1] + (q.p[2] - eye[2]) * F[2];
            const float br = .40f + .17f * c;
            const int R_ = (int)(255 * br * 1.08f), G_ = (int)(255 * br * .92f), B_ = (int)(255 * br * .76f);
            q.a *= Sat((q.far_ - 3) / 8);
            q.c = (DWORD)(255 * q.a) << 24 | R_ << 16 | G_ << 8 | B_;
            pf.push_back(q);
        }
        std::sort(pf.begin(), pf.end(), [](const Puff& x, const Puff& y) { return x.far_ > y.far_; });
    }
    auto puffs = [&](bool back) {
        pq.clear();
        for (auto& q : pf) {
            if ((q.far_ > mid) != back || q.a < .01f) continue;
            const float ang = q.s + t * (.25f), ca = cosf(ang) * 0 + 1, sa = 0;
            Q v[4];
            for (int j = 0; j < 4; j++) {
                const float x = j & 1 ? 1.f : -1.f, y = j & 2 ? 1.f : -1.f;
                v[j].x = q.p[0] + (RR[0] * x + UU[0] * us * y) * q.r;
                v[j].y = q.p[1] + (RR[1] * x + UU[1] * us * y) * q.r;
                v[j].z = q.p[2] + (RR[2] * x + UU[2] * us * y) * q.r;
                v[j].c = q.c;
                v[j].u = x;
                v[j].v = y;
                v[j].s = q.s;
                v[j].t = t;
            }
            (void)ca;
            (void)sa;
            const int ix[6] = {0, 1, 2, 2, 1, 3};
            for (int j : ix) pq.push_back(v[j]);
        }
        if (pq.empty()) return;
        k.R(D3DRS_CULLMODE, 1);
        o_svs2(d, w.pv);
        d->SetPixelShader(w.pp);
        d->SetVertexDeclaration(w.pd);
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)pq.size() / 3, pq.data(), sizeof(Q));
    };
    if (foot_) {
        puffs(true);
        use();
    }
    for (int i = 0; i < 3; i++) sheet(false, i, true);
    for (int i = 2; i >= 0; i--) sheet(false, i, false);
    if (foot_) {
        struct V {
            float x, y, z;
            DWORD c;
        };
        static std::vector<V> v;
        v.clear();
        const DWORD col[6] = {0xff6b5b48, 0xff4a463f, 0xff3d5230, 0xff8a8378, 0xff70604a, 0xff3a3a3e};
        auto fr = [](float x) { return x - floorf(x); }; // boards, shingles, leaves, dirt
        const int pieces = (int)(230 * g_twDebris);
        for (int i = 0; i < pieces; i++) {
            const float a = fr(i * .7548f), b = fr(i * .5698f + .3f), c = fr(i * .3247f + .7f), life = fr(t * (.045f + .05f * b) + c),
                        h = life * life * (9 + 26 * a), rr = ((3.4f + h * .14f) * (.8f + 1.1f * c) + 2.2f * a) * g_twSize,
                        an = a * 6.283f + t * (2.9f - 1.4f * c) * (i % 7 ? 1 : .8f),
                        sz = (i % 9 == 0 ? .34f : .09f + .13f * b) * (.35f + .65f * Sat((1 - life) * 5));
            const float lx = -w.dx * 13 * (h / 130) * (h / 130), lz = -w.dz * 13 * (h / 130) * (h / 130), X = w.x + lx + cosf(an) * rr, Y = w.y + .2f + h,
                        Z = w.z + lz + sinf(an) * rr, q = t * (4 + 6 * b) + i, u[3] = {cosf(q) * sz, sinf(q * 1.3f) * sz, sinf(q) * sz},
                        o[3] = {-sinf(q) * sz * .45f, cosf(q * .9f) * sz * .45f, cosf(q) * sz * .45f};
            const DWORD al = (DWORD)(255 * Sat(life * 9) * Sat((1 - life) * 6)), cc = (col[i % 6] & 0xffffff) | al << 24;
            const V p[4] = {{X - u[0] - o[0], Y - u[1] - o[1], Z - u[2] - o[2], cc},
                            {X + u[0] - o[0], Y + u[1] - o[1], Z + u[2] - o[2], cc},
                            {X - u[0] + o[0], Y - u[1] + o[1], Z - u[2] + o[2], cc},
                            {X + u[0] + o[0], Y + u[1] + o[1], Z + u[2] + o[2], cc}};
            const int ix[6] = {0, 1, 2, 2, 1, 3};
            for (int j : ix) v.push_back(p[j]);
        }
        k.R(D3DRS_CULLMODE, 1);
        o_svs2(d, w.bv);
        d->SetPixelShader(w.bp);
        d->SetVertexDeclaration(w.bd);
        d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)v.size() / 3, v.data(), sizeof(V));
        puffs(false);
    }
}
