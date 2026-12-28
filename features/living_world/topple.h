// Very rarely a storm tears a tree out of the ground.  Everything the game draws of it (leaves, trunk, shadows) is turned over the edge of the
// plate of roots; it stays so, also in later sessions, until the tree is sold in build mode.  Only on lots the player has marked as home.
#pragma once
#include "mailbox.h"
struct Home {
    float x, z;
};
static std::vector<Home> g_homes;
static float g_houseHits = 1, g_fallenTrees = 1, g_sound = 100;
static std::wstring g_downFile;
static bool g_toppling = false;
static UINT g_plantsSeen = 0;
static const float DOWNMAX = 1.29f;
static float DownAngle(const Down& t, DWORD now) {
    const float lies = t.rest > 0 ? t.rest : DOWNMAX;
    if (!t.at) return lies;
    const float s = (now - t.at) * .001f;
    const float jolt = s > 1.68f ? .03f * (1 - expf(-(s - 1.68f) * 20)) : 0;
    if (s < 2.f) return jolt + .095f * powf(s / 2, 1.6f) + .022f * sinf(s * 10.5f) * s / 2 + .012f * sinf(s * 23) * s / 2;
    const float u = (s - 2) / 1.75f;
    if (u < 1) return .125f + (lies - .035f - .125f) * powf(u, 2.35f);
    const float v = s - 3.75f;
    return lies - .035f * expf(-.9f * v) - .085f * expf(-2.4f * v) * fabsf(sinf(5.2f * v));
}
static void DownRest(Down&, const int*);
static void DownSave();
static void HurtSave(FILE*);
static void HurtLoad(const char*);
static void DownSave() {
    FILE* f = _wfopen(g_downFile.c_str(), L"wb");
    if (!f) return;
    fprintf(f, "; written by Apex Radiance: home lots and trees that a storm has torn out\r\n");
    for (auto& h : g_homes) fprintf(f, "home %.2f %.2f\r\n", h.x, h.z);
    for (auto& t : g_downs)
        fprintf(f, "tree %.3f %.3f %.3f %.3f %.5f %.5f %.5f %.4f %.3f %.4f %.3f %.3f %.4f %.4f %d %d\r\n", t.x, t.y, t.z, t.H, t.t0, t.t1, t.sz, t.yaw,
                t.ground, t.rest, t.on, t.wy, t.wyaw, t.wtilt, t.roofed, t.away);
    HurtSave(f);
    fclose(f);
}
static void DownLoad() {
    FILE* f = _wfopen(g_downFile.c_str(), L"rb");
    if (!f) return;
    char l[512];
    while (fgets(l, 512, f)) {
        Home h;
        Down t = {};
        if (sscanf(l, "home %f %f", &h.x, &h.z) == 2) g_homes.push_back(h);
        else if (l[0] == 'r' || l[0] == 'b')
            HurtLoad(l);
        else if (sscanf(l, "tree %lf %lf %lf %f %f %f %f %f %f %f %f %f %f %f %d %d", &t.x, &t.y, &t.z, &t.H, &t.t0, &t.t1, &t.sz, &t.yaw, &t.ground, &t.rest,
                        &t.on, &t.wy, &t.wyaw, &t.wtilt, &t.roofed, &t.away) >= 8 &&
                 g_downs.size() < 80) {
            t.step = 9;
            t.hit = true;
            t.skin = -1;
            g_downs.push_back(t);
        }
    }
    fclose(f);
    if (!g_homes.empty() || !g_downs.empty()) Log("home lots: %u, fallen trees: %u", (unsigned)g_homes.size(), (unsigned)g_downs.size());
}
// sounds: 0 the tree, 1-3 a branch
static void Sound(int n, float far_) {
    static BOOL(WINAPI * play)(LPCWSTR, HMODULE, DWORD) = 0;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (HMODULE m = LoadLibraryW(L"winmm.dll")) play = (decltype(play))GetProcAddress(m, "PlaySoundW");
    }
    static DWORD busy = 0;
    const DWORD now = GetTickCount();
    if (!play || g_sound <= 0 || (n && (int)(busy - now) > 0)) return;
    DWORD who = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &who);
    if (who != GetCurrentProcessId()) return;
    static std::vector<BYTE> own[4], out;
    static bool got[4] = {};
    n &= 3;
    auto& w = own[n];
    if (!got[n]) {
        got[n] = true;
        PackAll(PACK_TREE_FALL + n, w);
        if (w.size() < 44 || memcmp(w.data(), "RIFF", 4)) w.clear();
    }
    if (w.empty()) return;
    play(0, 0, 0);
    out = w; // louder near by
    const float v = g_sound * .01f * std::min(1.f, std::max(.8f, 1.2f - far_ / 250));
    bool deep = false;
    for (size_t k = 12; k + 8 <= out.size();) {
        DWORD z;
        memcpy(&z, &out[k + 4], 4);
        if (!memcmp(&out[k], "fmt ", 4) && k + 24 <= out.size()) deep = out[k + 8] == 1 && out[k + 22] == 16;
        if (!memcmp(&out[k], "data", 4)) {
            if (deep)
                for (size_t i = k + 8; i + 2 <= out.size() && i < k + 8 + (size_t)z; i += 2) {
                    short a;
                    memcpy(&a, &out[i], 2);
                    a = (short)(a * v);
                    memcpy(&out[i], &a, 2);
                }
            break;
        }
        k += 8 + (size_t)z + (z & 1);
    }
    play((LPCWSTR)out.data(), 0, 4 | 1 | 2);
    if (!n) busy = now + 7600;
}
// how far a lot reaches, from the corners of its ground
struct Extent {
    float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
};
static Extent LotExtent(IDirect3DDevice9* d, UINT start, UINT prims) {
    static std::unordered_map<uint64_t, Extent> known;
    Extent e;
    IDirect3DVertexBuffer9* vb = 0;
    UINT of = 0, st = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &of, &st)) || !vb) return e;
    const uint64_t k = ((uint64_t)(uintptr_t)vb << 32) ^ ((uint64_t)start << 20) ^ prims ^ of;
    auto i = known.find(k);
    if (i != known.end()) e = i->second;
    else {
        D3DVERTEXBUFFER_DESC s;
        void* p;
        if (st == 8 && SUCCEEDED(vb->GetDesc(&s)) && s.Pool != D3DPOOL_DEFAULT && of + (start + prims * 3) * 8 <= s.Size &&
            SUCCEEDED(vb->Lock(of + start * 8, prims * 24, &p, D3DLOCK_READONLY))) {
            const BYTE* q = (BYTE*)p;
            for (UINT n = 0; n < prims * 3; n++, q += 8) {
                e.a0 = std::min(e.a0, q[0] * .5f);
                e.a1 = std::max(e.a1, q[0] * .5f);
                e.b0 = std::min(e.b0, q[1] * .5f);
                e.b1 = std::max(e.b1, q[1] * .5f);
            }
            vb->Unlock();
        }
        if (known.size() > 800) known.clear();
        known[k] = e;
    }
    vb->Release();
    return e;
}
struct LotHere {
    float W[12], V[16];
    Extent e;
};
static std::vector<LotHere> g_lotsHere, g_lotsNow;
static void LotSeen(IDirect3DDevice9* d, const float* W, UINT start, UINT prims) {
    const Extent e = LotExtent(d, start, prims);
    if (!(e.a1 > e.a0)) return;
    for (auto& l : g_lotsHere)
        if (fabsf(l.W[3] - W[3]) < .1f && fabsf(l.W[11] - W[11]) < .1f) {
            l.e.a0 = std::min(l.e.a0, e.a0);
            l.e.a1 = std::max(l.e.a1, e.a1);
            l.e.b0 = std::min(l.e.b0, e.b0);
            l.e.b1 = std::max(l.e.b1, e.b1);
            return;
        }
    if (g_lotsHere.size() < 64) {
        LotHere l;
        memcpy(l.W, W, 48);
        memcpy(l.V, W - 16, 64);
        l.e = e;
        g_lotsHere.push_back(l);
    }
}
static bool Inside(const LotHere& l, float x, float z, float in) {
    const float dx = x - l.W[3], dz = z - l.W[11], u = dx * l.W[0] + dz * l.W[8], w = dx * l.W[2] + dz * l.W[10];
    return u > l.e.a0 + in && u < l.e.a1 - in && w > l.e.b0 + in && w < l.e.b1 - in;
}
static bool IsHome(const LotHere& l) {
    for (auto& h : g_homes)
        if (fabsf(h.x - l.W[3]) < .6f && fabsf(h.z - l.W[11]) < .6f) return true;
    return false;
}
static DWORD g_gridAt = 0;
#include "roof.h"
// build mode lays its grid over the lot one lives on, seen exactly as that lot's ground is: so the home needs no key.  There is one home, the last lot built on
static void GridSeen(IDirect3DDevice9* d) {
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    g_gridAt = now | 1;
    if (now - last < 250) return;
    IDirect3DBaseTexture9* t = 0;
    d->GetTexture(0, &t);
    D3DSURFACE_DESC s = {};
    if (t && t->GetType() == D3DRTYPE_TEXTURE) ((IDirect3DTexture9*)t)->GetLevelDesc(0, &s);
    if (t) t->Release();
    if (s.Width != 128 || s.Height != 128) return;
    float c[16];
    if (FAILED(d->GetVertexShaderConstantF(0, c, 4))) return;
    for (auto& l : g_lotsHere) {
        bool same = true;
        for (int i = 0; i < 16 && same; i++) same = fabsf(l.V[i] - c[i]) < 1e-3f * (1 + fabsf(c[i]));
        if (!same) continue;
        last = now;
        if (g_homes.size() == 1 && IsHome(l)) return;
        g_homes.clear();
        g_homes.push_back({l.W[3], l.W[11]});
        DownSave();
        Log("home, as build mode shows it: the lot at %.1f %.1f (%.0f x %.0f m)", l.W[3], l.W[11], l.e.a1 - l.e.a0, l.e.b1 - l.e.b0);
        return;
    }
}
// which registers bring a plant to the screen
static int ViewOf(IDirect3DVertexShader9* s) {
    static std::unordered_map<void*, int> known;
    if (!s) return -1;
    UINT n = 0;
    if (FAILED(s->GetFunction(0, &n)) || n < 16 || n > 1 << 18) return -1;
    auto i = known.find(s);
    if (i != known.end() && (i->second >> 16) == (int)(n >> 2 & 0x7FFF)) return (int)(short)(i->second & 0xFFFF);
    std::vector<DWORD> b(n / 4 + 2);
    int out = -1;
    if (SUCCEEDED(s->GetFunction(b.data(), &n))) {
        int last[32][4], pos[4] = {-1, -1, -1, -1}, po = -1;
        memset(last, -1, sizeof last);
        const bool v3 = (b[0] & 0xFFFF) >= 0x300;
        auto ty = [](DWORD t) { return (int)((t >> 28 & 7) | (t >> 8 & 0x18)); };
        for (size_t k = 1; k < n / 4 && (b[k] & 0xFFFF) != 0xFFFF;) {
            const DWORD op = b[k] & 0xFFFF, l = op == 0xFFFE ? (b[k] >> 16) & 0x7FFF : (b[k] >> 24) & 15;
            const DWORD* a = &b[k + 1];
            if (k + l >= n / 4) break;
            if (op == 31) {
                if (v3 && ty(a[1]) == 6 && (a[0] & 31) == 0 && !(a[0] >> 16 & 15)) po = a[1] & 0x7FF;
            } else if (l >= 2 && op != 0xFFFE && op != 81) {
                const int t = ty(a[0]), r = a[0] & 0x7FF, m = a[0] >> 16 & 15;
                const bool toPos = (t == 4 && r == 0) || (v3 && t == 6 && r == po);
                int src = -1;
                if (op == 9 && l >= 3)
                    for (int q = 1; q < 3; q++)
                        if (ty(a[q]) == 2 && !(a[q] & 0x2000)) src = a[q] & 0x7FF;
                for (int c = 0; c < 4; c++)
                    if (m >> c & 1) {
                        int w = src;
                        if (op == 1 && ty(a[1]) == 0 && (a[1] & 0x7FF) < 32) w = last[a[1] & 0x7FF][a[1] >> (16 + 2 * c) & 3];
                        if (toPos) pos[c] = w;
                        else if (t == 0 && r < 32)
                            last[r][c] = w;
                    }
            }
            k += 1 + l;
        }
        if (pos[0] >= 0 && pos[1] == pos[0] + 1 && pos[2] == pos[0] + 2 && pos[3] == pos[0] + 3 && pos[0] < 250) out = pos[0];
    }
    known[s] = (int)((n >> 2 & 0x7FFF) << 16) | (out & 0xFFFF);
    return out;
}
// is one of the plants of this draw a fallen tree?  its place in the list, or -1
static int DownIn(const float* c, int& which, int from = 0) {
    for (int i = 0; i < from; i++)
        if (fabsf(c[12 * i + 3] - 1) > .001f) return -1;
    for (int i = from; i < 9; i++) {
        const float* q = c + 12 * i;
        if (fabsf(q[3] - 1) > .001f) break;
        for (size_t k = 0; k < g_downs.size(); k++) {
            auto& t = g_downs[k];
            const float ex = fabsf(q[0] - (float)(t.x - g_g.eyeW[0])), ey = fabsf(q[1] - (float)(t.y - g_g.eyeW[1])),
                        ez = fabsf(q[2] - (float)(t.z - g_g.eyeW[2]));
            if (ex > 4 || ez > 4 || ey > 6) continue;
            const bool turn = fabsf(q[4] - t.t0) < .002f && fabsf(q[5] - t.t1) < .002f, size = fabsf(q[8] - t.sz) < .002f;
            if ((turn && size && ey < 4) || (ex < .3f && ez < .3f && (turn || size))) {
                which = (int)k;
                return i;
            }
        }
    }
    return -1;
}
static bool IsDown(const float* c) {
    for (auto& t : g_downs)
        if (fabsf(c[4] - t.t0) < .002f && fabsf(c[5] - t.t1) < .002f && fabsf(c[0] - (float)(t.x - g_g.eyeW[0])) < 1.6f &&
            fabsf(c[2] - (float)(t.z - g_g.eyeW[2])) < 1.6f)
            return true;
    return false;
}
// true: drawn.  draw() draws the plants of the call as they are now set
template <class F> static bool Topple(IDirect3DDevice9* d, F draw, HRESULT& hr) {
    float c[108];
    int which = -1;
    if (FAILED(d->GetVertexShaderConstantF(0, c, 27))) return false;
    const int first = DownIn(c, which);
    if (first < 0) return false;
    IDirect3DVertexShader9* s = 0;
    D3D9Hooks::SettleDeferredShaders(d);
    d->GetVertexShader(&s);
    const int V = ViewOf(s);
    if (s) s->Release();
    if (V < 27) {
        static int said = 0;
        if (said++ < 4) Log("a plant shader whose view is not found: that tree cannot be laid down");
        return false;
    }
    // the game draws up to nine plants of a kind at once: first those that stand, then every fallen one by itself
    int hit[9], whose[9], n_ = 0;
    for (int i = first, w = which; i >= 0 && n_ < 9; i = DownIn(c, w, i + 1)) {
        hit[n_] = i;
        whose[n_++] = w;
    }
    int all_ = 0;
    while (all_ < 9 && fabsf(c[12 * all_ + 3] - 1) <= .001f) all_++;
    if (all_ > n_) {
        float z[108];
        memcpy(z, c, sizeof z);
        for (int k = 0; k < n_; k++) z[12 * hit[k] + 8] = 0;
        d->SetVertexShaderConstantF(0, z, 27);
        hr = draw();
    }
    float P[16];
    d->GetVertexShaderConstantF(V, P, 4);
    const float st = g_storm;
    for (int e_ = 0; e_ < n_; e_++) {
        const int i = hit[e_];
        which = whose[e_];
        if (which >= 0)
            // where it stands exactly: from the main picture while the eye is still, as other passes count from a rounded place
            if (which >= 0) {
                static double le[3] = {};
                static UINT frame = 0;
                static bool still = false;
                if (frame != WindNo()) {
                    frame = WindNo();
                    still = true;
                    for (int k = 0; k < 3; k++) {
                        still &= fabs(g_g.eyeW[k] - le[k]) < .0015;
                        le[k] = g_g.eyeW[k];
                    }
                }
                D3DSURFACE_DESC sd;
                if (still && g_g.wasIn && MainPicture(d, sd)) {
                    Down& t = g_downs[which];
                    const double n[3] = {c[12 * i] + g_g.eyeW[0], c[12 * i + 1] + g_g.eyeW[1], c[12 * i + 2] + g_g.eyeW[2]};
                    if (fabs(n[0] - t.x) > .03 || fabs(n[1] - t.y) > .03 || fabs(n[2] - t.z) > .03) {
                        static int said = 0;
                        if (said++ < 20) Log("a fallen tree's place: %.2f %.2f %.2f, before %.2f %.2f %.2f", n[0], n[1], n[2], t.x, t.y, t.z);
                        t.x = n[0];
                        t.y = n[1];
                        t.z = n[2];
                        if (t.hit) DownSave();
                    }
                }
            }
        Down T = {};
        if (which >= 0) {
            T = g_downs[which];
            g_downs[which].missing = 0;
        } else {
            T.H = 12;
            T.yaw = .64f;
        }
        float a = DownAngle(T, GetTickCount());
        const float h = DownPlate(T) * .62f, dx = cosf(T.yaw), dz = sinf(T.yaw), up = T.ground != 0 ? (float)std::max(-.3, std::min(1.6, T.ground - T.y)) : 0,
                    q[3] = {c[12 * i] + dx * h, c[12 * i + 1] + up, c[12 * i + 2] + dz * h}, C = cosf(a), S = sinf(a), ax = dz,
                    az = -dx; // the axis lies on the ground, across the way it falls
        const float R[9] = {C + (1 - C) * ax * ax, -S * az, (1 - C) * ax * az, S * az, C, -S * ax, (1 - C) * ax * az, S * ax, C + (1 - C) * az * az};
        float N[16];
        for (int r = 0; r < 4; r++) {
            const float* p = P + 4 * r;
            for (int k = 0; k < 3; k++) N[4 * r + k] = p[0] * R[k] + p[1] * R[3 + k] + p[2] * R[6 + k];
            N[4 * r + 3] = p[3] + p[0] * q[0] + p[1] * q[1] + p[2] * q[2] - (N[4 * r] * q[0] + N[4 * r + 1] * q[1] + N[4 * r + 2] * q[2]);
        }
        float z[108];
        memcpy(z, c, sizeof z);
        for (int k = 0; k < all_; k++)
            if (k != i) z[12 * k + 8] = 0;
        d->SetVertexShaderConstantF(0, z, 27);
        d->SetVertexShaderConstantF(V, N, 4);
        {
            float w = 0;
            if (T.at) {
                const float v = (GetTickCount() - T.at) * .001f - 3.75f;
                if (v > 0 && v < 6) w = 1.5f * expf(-v * 1.5f);
            }
            g_storm = std::max(st * std::max(.12f, 1 - a * 2), w);
        } /* the crown whips as it strikes */
        hr = draw();
        g_storm = st;
        d->SetVertexShaderConstantF(V, P, 4);
    }
    d->SetVertexShaderConstantF(0, c, 27);
    return true;
}
// how far the trunk comes down until a roof or a wall holds it.  a[4..]: the heights, 12 places in 3 rows, 1.25 m apart from 1 m on
static void DownRest(Down& t, const int* a) {
    const float R = DownPlate(t), h = R * .62f;
    float y[12][3];
    bool any = false;
    for (int i = 0; i < 12; i++)
        for (int r = 0; r < 3; r++) {
            y[i][r] = a[4 + i * 3 + r] * .001f;
            any |= y[i][r] > -900;
        }
    {
        char l[200] = "";
        for (int i = 0; i < 12; i++) sprintf(l + strlen(l), " %.1f", y[i][1] > -900 ? y[i][1] : 0.f);
        Log("roofs along the way, m up:%s (%d asked for, %d points, %d rooms)", l, a[40], a[41], a[42]);
    }
    if (!any) {
        Log("no house where the tree falls");
        return;
    }
    bool mid_ = false;
    for (int i = 0; i < 12; i++) mid_ |= y[i][1] > -900; /* a trunk lands on what lies under it, not on what lies beside it */
    float rest = DOWNMAX;
    int at = -1;
    for (float w = .20f; w < DOWNMAX && at < 0; w += .008f)
        for (int i = 0; i < 12; i++) {
            float top = -1e6f;
            for (int r = 0; r < 3; r++)
                if (mid_ ? r == 1 : true) top = std::max(top, y[i][r]);
            if (top < .4f) continue;
            const float A = 1 + 1.25f * i, L = (A - h * (1 - cosf(w))) / sinf(w);
            if (L < h || L > t.H * .99f) continue;
            if (h * sinf(w) + L * cosf(w) < top - .35f) {
                at = i;
                rest = w;
                break;
            }
        }
    bool crown = false;
    if (at < 0) { // the root plate holds the trunk up; but the crown reaches far below it
        const float w = DOWNMAX;
        for (int i = 0; i < 12 && at < 0; i++) {
            float top = -1e6f;
            for (int r = 0; r < 3; r++) top = std::max(top, y[i][r]);
            if (top < .4f) continue;
            const float A = 1 + 1.25f * i, L = (A - h * (1 - cosf(w))) / sinf(w);
            if (L < h || L > t.H * 1.02f) continue;
            if (h * sinf(w) + L * cosf(w) - top < t.H * .24f) {
                at = i;
                crown = true;
            }
        }
    }
    if (at < 0) {
        Log("the tree misses the house");
        return;
    }
    t.rest = rest;
    if (crown) Log("the crown strikes the house");
    t.on = 1 + 1.25f * at;
    const float mid = y[at][1] > -900 ? y[at][1] : std::max(y[at][0], y[at][2]);
    t.wy = (t.ground != 0 ? t.ground : (float)t.y) + mid;
    auto ok = [&](int i, int r) { return i >= 0 && i < 12 && y[i][r] > -900; };
    float ga = 0, gl = 0;
    if (ok(at + 1, 1) && ok(at - 1, 1)) ga = (y[at + 1][1] - y[at - 1][1]) / 2.5f;
    else if (ok(at + 1, 1) && ok(at, 1))
        ga = (y[at + 1][1] - y[at][1]) / 1.25f;
    if (ok(at, 0) && ok(at, 2)) gl = (y[at][2] - y[at][0]) / 2.4f;
    else if (ok(at, 1) && ok(at, 2))
        gl = (y[at][2] - y[at][1]) / 1.2f;
    else if (ok(at, 1) && ok(at, 0))
        gl = (y[at][1] - y[at][0]) / 1.2f;
    ga = std::max(-1.6f, std::min(1.6f, ga));
    gl = std::max(-1.6f, std::min(1.6f, gl));
    t.wyaw = t.yaw + (ga || gl ? atan2f(gl, ga) : 0);
    t.wtilt = atanf(sqrtf(ga * ga + gl * gl));
    Log("the tree strikes the house %.1f m off, %.1f m up, and stays at %.0f degrees; the roof there is %.0f degrees steep", t.on, mid, rest * 57.3f,
        t.wtilt * 57.3f);
}
static const DWORD OMEN = 30000;
static const float TEAR = 1;
#include "twist.h"
#include "litter.h"
// once a frame.  raw: how strong the storm is
static void ToppleFrame(float dt, float raw) {
    auto& g = g_g;
    const DWORD now = GetTickCount();
    static uint32_t seed = GetTickCount() * 7 + 3;
    static Rnd r = {seed | 1};
    static DWORD began = 0;
    static bool done = false, roll = false, aim_ = false;
    static float gust = 0;
    static DWORD forIt = 0, next = 0, ended = 0;
    if (raw < .05f) {
        if (began) ended = now | 1;
        began = 0;
        done = false;
    } else if (!began && raw > .8f) {
        began = now | 1;
        done = false;
        aim_ = false;
        const bool lull = ended && now - ended < 90000; // a pause in the same rain is no new one
        roll = !lull && r.U(0, 100) < g_twChance && TwistMay();
        Log(lull ? "the heavy rain goes on" : roll ? "a heavy rain that brings a tornado" : "a heavy rain, no tornado (%.0f in 100)", g_twChance);
    }
    if (began && g_twCall && !g_tw.phase && g_show > .5f) {
        g_twCall = false;
        roll = true;
        done = false;
        forIt = 0;
        began = now | 1;
        Log("a tornado is called");
    }
    if (began && roll && forIt != began && !done && g_show > .5f && now - began < 120000 && (int)(now - next) >= 0) {
        next = now + 700;
        if (TwistBegin(r)) forIt = began;
    }
    TwistFrame(dt, r);
    const bool twist = g_tw.phase == 1 || g_tw.phase == 2;
    const bool peak = g_gust > 1.24f && gust <= 1.24f;
    gust = g_gust;
    (void)peak;
    // a storm that will bring a tree down on the house tears at its roof beforehand; every other storm leaves it alone
    static double seen_ = 0;
    static bool omen = false;
    if (!began) omen = false;
    if (g_houseHits > 0 && began && roll && !done && !omen && aim_ && g_boxLive && now - began > 3000 && g_show > .9f && (seen_ += dt) > 1) {
        seen_ = 0;
        for (auto& t : g_tall) {
            if (omen || t.H < 4.5f) continue;
            for (auto& l : g_lotsNow)
                if (!omen && IsHome(l) && Inside(l, t.x, t.z, .3f))
                    for (int k = 0; k < 18 && !omen; k++)
                        if (RoofReach(l, t.x, t.z, k * .349f, t.H) > 0) {
                            omen = true;
                            Hurt* h = 0;
                            for (auto& o : g_hurts)
                                if (fabsf(o.x - l.W[3]) < .6f && fabsf(o.z - l.W[11]) < .6f) h = &o;
                            if (!h && g_hurts.size() < 40) {
                                Hurt n = {};
                                n.x = l.W[3];
                                n.z = l.W[11];
                                n.amount = .002f;
                                n.seed = 1 + floorf(r.U() * 50) + .3f;
                                n.low = 1.6f;
                                n.torn = .002f;
                                g_hurts.push_back(n);
                            }
                            Log("the storm begins to tear at the roof");
                        }
        }
    }
    if (g_fallenTrees > 0 && g_tw.phase == 2 && g_tw.down > .75f && began && !done && roll && g_downs.size() < 80 && g_show > .9f) {
        const NearTree* best = 0;
        float bs = 13.5f, by = 0; // the first tree of one's own that it comes close to; it falls the way the wind throws it, whatever stands there
        for (auto& t : g_tall) {
            if (t.H < 4.5f) continue;
            const float d = hypotf(t.x - g_tw.x, t.z - g_tw.z);
            if (d >= bs) continue;
            bool own = false, lies = false;
            for (auto& l : g_lotsNow) own |= IsHome(l) && Inside(l, t.x, t.z, .3f);
            for (auto& q : g_downs) lies |= fabs(q.x - t.x) < .8 && fabs(q.z - t.z) < .8;
            if (own && !lies) {
                best = &t;
                bs = d;
            }
        }
        if (best) by = TwistPush(best->x, best->z, r);
        if (best) {
            const NearTree& t = *best;
            Down n = {};
            n.x = t.x;
            n.y = t.y;
            n.z = t.z;
            n.H = t.H;
            n.t0 = t.t0;
            n.t1 = t.t1;
            n.sz = t.sz;
            n.yaw = by;
            n.at = (now - 1) | 1;
            n.skin = t.skin;
            n.ground = 0;
            for (auto& l : g_lotsNow)
                if (Inside(l, t.x, t.z, 0) && fabsf(l.W[7] - t.y) < 1.5f) n.ground = l.W[7];
            g_downs.push_back(n);
            done = true;
            DownSave();
            Sound(0, sqrtf((float)((n.x - g.eyeW[0]) * (n.x - g.eyeW[0]) + (n.y - g.eyeW[1]) * (n.y - g.eyeW[1]) + (n.z - g.eyeW[2]) * (n.z - g.eyeW[2]))));
            Log("a tree is torn out: %.0f m high at %.2f %.2f %.2f%s", t.H, t.x, t.y, t.z, "");
        } else if (g_tall.empty()) {
            static int said = 0;
            if (said++ < 5)
                Log("no tree to tear out: %u near, %u lots here, %u marked as home", (unsigned)g_tall.size(), (unsigned)g_lotsNow.size(),
                    (unsigned)g_homes.size());
        }
    }
    BoxStart();
    if (g_boxLive) {
        static int k = 0;
        if (++k % 15 == 0) {
            int v = 1;
            if (BoxRead(g_box + 92, &v, 4)) g_roofSeen = v != 0;
            SceneTalk();
            CrewTalk();
            static int fog = 0;
            if (!fog && BoxRead(g_box + 280, &v, 4) && v) {
                fog = v;
                Log("storm fog is taken away: %s", v == 1 ? "at its source" : "as it comes");
            }
        }
    } else
        g_roofSeen = true;
    for (auto& t : g_downs)
        if (t.step < 9) {
            const DWORD s = now - t.at; // the script is asked how high the roofs are, then told of the blow
            if (t.step == 0) {
                if (s > 1500) t.step = 2;
                else if (BoxAsk(1, t.x, t.ground != 0 ? t.ground : t.y, t.z, t.yaw, t.H, 0, t.asked))
                    t.step = 1;
            } else if (t.step == 1) {
                int a[44];
                if (BoxAnswer(t.asked, a, 44)) {
                    t.step = 2;
                    DownRest(t, a);
                } else if (s > 1900)
                    t.step = 2;
            } else if (t.step == 2 && s > 3745) {
                if (!g_boxLive || s > 9000) t.step = 9;
                else if (BoxAsk(2, t.x, t.ground != 0 ? t.ground : t.y, t.z, t.yaw, t.H, t.on, t.asked)) {
                    t.step = 9;
                    DownSave();
                }
            }
        }
    for (size_t i = 0; i < g_downs.size();) {
        auto& t = g_downs[i];
        if (!t.hit && t.at && now - t.at > 3750) {
            t.hit = true;
            for (int k = 0; k < 3; k++)
                if (g_br.all.size() < 16 && !g_tall.empty()) {
                    int sk = -1;
                    for (auto& n : g_tall)
                        if (fabsf(n.x - (float)t.x) < 1 && fabsf(n.z - (float)t.z) < 1) sk = n.skin;
                    if (sk < 0) break;
                    Fallen f = {};
                    const float w = t.yaw + (k - 1) * .5f, q = t.H * (.75f + .22f * k);
                    f.x = t.x + cosf(w) * q;
                    f.z = t.z + sinf(w) * q;
                    f.yaw = t.yaw + r.U(-1.2f, 1.2f);
                    f.scale = r.U(.8f, 1.3f);
                    f.high = 1.6f;
                    f.left = g_branchTime * r.U(.72f, 1);
                    f.skin = sk;
                    f.shape = k;
                    f.at = now;
                    g_br.all.push_back(f);
                }
        }
        // sold?  it should be in the picture, other plants are, and it is not drawn any more
        const float X = (float)(t.x - g.C[0]), Y = (float)(t.y - g.C[1]) + 2, Z = (float)(t.z - g.C[2]);
        const float *P = g.P, w = P[12] * X + P[13] * Y + P[14] * Z + P[15], u = P[0] * X + P[1] * Y + P[2] * Z + P[3],
                    v = P[4] * X + P[5] * Y + P[6] * Z + P[7];
        const bool building = g_gridAt && now - g_gridAt < 1500;
        bool onLot = false;
        for (auto& l : g_lotsNow) onLot |= Inside(l, (float)t.x, (float)t.z, 0);
        const bool here = g.wasIn && w > 9 && w < (building ? 190 : 75) && fabsf(u) < w * .85f && fabsf(v) < w * .85f && g_plantsSeen > 0 && t.hit && onLot;
        if (here) t.missing += dt;
        else if (!building)
            t.missing = 0;
        if (t.missing > (building ? 1.8f : 5.f)) {
            Log("a fallen tree is gone: %.0f %.0f", t.x, t.z);
            {
                int no;
                BoxAsk(3, t.x, t.y, t.z, 0, 0, 0, no);
            }
            g_downs.erase(g_downs.begin() + i);
            DownSave();
            continue;
        }
        i++;
    }
    if (g_houseHits > 0)
        for (auto& t : g_downs)
            if (t.on > 0 && !t.roofed && t.hit && t.step >= 9)
                for (auto& l : g_lotsNow)
                    if (Inside(l, (float)t.x, (float)t.z, -2)) { // the roof it struck: the damage belongs to the house from now on, not to the tree
                        Hurt* h = 0;
                        for (auto& o : g_hurts)
                            if (fabsf(o.x - l.W[3]) < .6f && fabsf(o.z - l.W[11]) < .6f) h = &o;
                        if (!h && g_hurts.size() < 40) {
                            Hurt n = {};
                            n.x = l.W[3];
                            n.z = l.W[11];
                            n.amount = t.at ? .2f : 1;
                            n.seed = 1 + floorf(r.U() * 50) + .3f;
                            n.low = 1.6f;
                            n.born = t.at ? now | 1 : 0;
                            g_hurts.push_back(n);
                            h = &g_hurts.back();
                        }
                        if (!h) break;
                        const float dx = (float)t.x - l.W[3], dz = (float)t.z - l.W[11], cx = cosf(t.yaw), cz = sinf(t.yaw);
                        Blow b = {};
                        b.x = dx * l.W[0] + dz * l.W[8];
                        b.z = dx * l.W[2] + dz * l.W[10];
                        b.dx = cx * l.W[0] + cz * l.W[8];
                        b.dz = cx * l.W[2] + cz * l.W[10];
                        b.H = t.H;
                        h->shape = 0;
                        h->burst = t.at != 0;
                        if (t.at) h->amount = std::max(h->amount, .2f);
                        if (h->blows.size() >= 24) h->blows.erase(h->blows.begin());
                        h->blows.push_back(b);
                        t.roofed = 1;
                        DownSave();
                        Log("the roof of the lot at %.1f %.1f is damaged: tree at %.1f %.1f of the lot", l.W[3], l.W[11], b.x, b.z);
                        break;
                    }
    if (raw > .3f)
        for (auto& h : g_hurts) {
            const float most = h.blows.empty() ? (omen || done ? .30f : h.amount) : 1;
            if (h.amount < most) {
                const int a = (int)(h.amount * 10);
                h.amount = std::min(most, h.amount + dt * std::max(0.f, g_gust - .80f) * (h.blows.empty() ? .016f : .045f) * TEAR);
                if ((int)(h.amount * 10) != a || h.amount >= 1) DownSave();
            }
        }
    TilesFrame(dt);
    static DWORD pressed = 0;
    if (now - pressed > 5000 && !g_downs.empty()) {
        pressed = now;
        for (auto& t : g_downs)
            if (t.hit)
                for (float q = 1; q < t.H * .95f; q += .32f)
                    for (int s = -1; s <= 1; s++) {
                        const float o = s * (q > t.H * .35f ? .7f : .3f);
                        TreadStamp((float)t.x + cosf(t.yaw) * q - sinf(t.yaw) * o, (float)t.z + sinf(t.yaw) * q + cosf(t.yaw) * o, cosf(t.yaw), sinf(t.yaw),
                                   now, 0);
                    }
    }
    g_lotsNow.swap(g_lotsHere);
    g_lotsHere.clear();
    g_plantsSeen = 0;
}
// leaves blown past, in bad weather only: some all around, a few close to the eye.  They keep out of the houses as the rain does
static void LeavesDraw(IDirect3DDevice9* d, State& k, const float* eye, const float* f, float px) {
    auto& q = g_lf;
    const float st = (g_storm - .25f) / .5f, a = std::min(1.f, st);
    if (!(g_leaves > 0) || a <= 0 || q.bad) return;
    if (!q.ps) {
        q.bad = true;
        if ((!q.vs && FAILED(d->CreateVertexShader(S_LeafVS, &q.vs))) || FAILED(d->CreatePixelShader(S_LeafPS, &q.ps))) return;
        q.bad = false;
    }
    o_svs2(d, q.vs);
    d->SetPixelShader(q.ps);
    k.R(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    const float col[8] = {.215f, .290f, .080f, 1 / .336f, .330f, .225f, .085f, 0};
    d->SetPixelShaderConstantF(2, col, 2);
    k.Plain(1, 2);
    const bool lit = g_g.col && g_g.wasIn;
    d->SetTexture(1, lit ? g_g.col : 0);
    const float B[2][5] = {{60, 40, 60, 27, 800}, {17, 11, 17, 8, 40}};
    UINT from = 0;
    for (int i = 0; i < 2; i++) {
        const float* S = B[i];
        float v[28] = {};
        for (int n = 0; n < 3; n++) {
            const double lo = eye[n] + f[n] * S[3] - S[n] * .5, w = (g_leafAt[n] - lo) / S[n];
            v[n] = (float)(w - floor(w));
            v[4 + n] = S[n];
            v[8 + n] = (float)lo;
            v[12 + n] = eye[n];
        }
        v[3] = px * 1.5f;
        v[15] = a * g_show;
        v[16] = i ? .060f : .115f;
        v[22] = (float)fmod(Clock(), 4000);
        v[23] = 1 / (2 * HALF);
        v[24] = (float)(.5 - g_g.C[0] / (2 * HALF));
        v[25] = (float)(.5 - g_g.C[2] / (2 * HALF));
        d->SetVertexShaderConstantF(8, v, 7);
        const UINT n = std::min<UINT>(4000, (UINT)(S[4] * g_leaves * (.35f + .65f * g_storm)));
        if (n) o_dip2(d, D3DPT_TRIANGLELIST, 0, from * 4, n * 4, from * 6, n * 2);
        from += 4000;
    }
}
