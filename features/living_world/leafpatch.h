// Leaf card vertex shader edit for The Sims 3 (vs_2_0, techniques "leafCard").
// The game turns every leaf card to the camera with three dp3 against ViewToWorldSpaceMatrix.  The edit keeps the card's own
// right/up/depth offsets (wind sway included) and builds a fixed frame from the leaf's place in the plant instead:
//   N = outwards from the trunk, tilted up by at most atan(tilt), with a small fixed variation per leaf; R = Y x N; U = N x R.
// Constant V.xy = (cos a - 1, sin a) turns the card about U; (0,0) is the plain outward card; V.z caps the rise, V.w adds to it (the flatter layer).
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
namespace LeafPatch {
typedef uint32_t U;
static const U kMagic = 0x4C454146; // C1.w
struct Ins {
    size_t at;
    U op, len;
};
inline U Num(U r) { return r & 0x7FF; }
inline U Type(U r) { return ((r >> 28) & 7) | ((r >> 8) & 0x18); }
inline U Sw(U r) { return (r >> 16) & 0xFF; }
inline U Mask(U r) { return (r >> 16) & 15; }
inline U FB(float f) {
    U u;
    memcpy(&u, &f, 4);
    return u;
}
inline bool Parse(const std::vector<U>& t, std::vector<Ins>& v) {
    if (t.size() < 2 || t[0] != 0xFFFE0200u) return false;
    for (size_t i = 1; i < t.size();) {
        U o = t[i] & 0xFFFF;
        if (o == 0xFFFF) return !v.empty();
        U n = o == 0xFFFE ? (t[i] >> 16) & 0x7FFF : (t[i] >> 24) & 15;
        if (i + 1 + n >= t.size() + 0) return false;
        if (o != 0xFFFE) v.push_back({i, o, n});
        i += 1 + n;
    }
    return false;
}
// constant register V of a shader already edited (also of copies other mods made from it), or -1
inline int Marked(const std::vector<U>& t) {
    std::vector<Ins> v;
    if (!Parse(t, v)) return -1;
    for (auto& x : v)
        if (x.op == 81 && t[x.at + 5] == kMagic) return (int)Num(t[x.at + 1]) - 2;
    return -1;
}
inline U ReadMask(U op, U dstMask) { // source components an op looks at, before the swizzle
    switch (op) {
    case 8:
        return 7;
    case 9:
        return 15;
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
    case 10:
    case 11:
    case 12:
    case 13:
    case 18:
    case 19:
    case 35:
    case 46:
        return dstMask;
    default:
        return 15;
    }
}
inline U Comps(U src, U m) {
    U r = 0;
    for (int i = 0; i < 4; i++)
        if (m >> i & 1) r |= 1u << ((Sw(src) >> (2 * i)) & 3);
    return r;
}
inline bool Live(const std::vector<U>& t, const std::vector<Ins>& v, size_t from, U reg, U dead = 0) {
    for (size_t n = from; n < v.size(); n++) {
        const Ins& x = v[n];
        if (x.op == 81 || x.op == 31 || !x.len) continue;
        U d = t[x.at + 1], m = ReadMask(x.op, Mask(d));
        for (U k = 2; k <= x.len; k++) {
            U s = t[x.at + k];
            if (Type(s) == 0 && Num(s) == reg && (Comps(s, m) & ~dead)) return true;
            if (s & 0x2000) k++;
        }
        if (Type(d) == 0 && Num(d) == reg) dead |= Mask(d);
        if (dead == 15) return false;
    }
    return false;
}
// tilt: steepest rise of an outward direction (tangent); vary: 0..1 variation between leaves.  Returns V, or -1 (unchanged).
inline int Patch(std::vector<U>& t, float tilt, float vary, const char** why = nullptr) {
    auto no = [&](const char* w) {
        if (why) *why = w;
        return -1;
    };
    std::vector<Ins> v;
    if (!Parse(t, v)) return no("not vs_2_0");
    if (Marked(t) >= 0) return no("already edited");
    bool lamps = false;
    int maxC = 80, maxT = -1;
    for (auto& x : v) {
        if (x.op == 31) continue;
        if (x.op == 81) {
            maxC = std::max<int>(maxC, Num(t[x.at + 1]));
            continue;
        }
        if (x.op >= 25 && x.op <= 30) return no("flow control");
        if (x.op >= 38 && x.op <= 45) return no("flow control");
        for (U k = 1; k <= x.len; k++) {
            U s = t[x.at + k];
            if (Type(s) == 0) maxT = std::max<int>(maxT, Num(s));
            if (Type(s) == 2) {
                if (s & 0x2000) {
                    if (x.op == 8 && (Num(s) == 27 || Num(s) == 28)) lamps = true;
                    maxC = std::max<int>(maxC, Num(s) + 2);
                } else
                    maxC = std::max<int>(maxC, Num(s));
            }
            if (k > 1 && (s & 0x2000)) k++;
        }
    }
    if (!lamps) return no("no per-plant light array"); // pick and shadow passes
    // position input
    int pos = -1;
    for (auto& x : v)
        if (x.op == 31 && (t[x.at + 1] & 0x1F) == 0 && ((t[x.at + 1] >> 16) & 15) == 0) pos = Num(t[x.at + 2]);
    if (pos < 0) return no("no position");
    size_t f[3], ad = 0;
    U D = 0, E = 0, dst = 0;
    int hits = 0;
    for (size_t k = 0; k < v.size(); k++) {
        const Ins& x = v[k];
        if (x.op != 8 || x.len != 3) continue;
        U a = t[x.at + 1], s = t[x.at + 2], c = t[x.at + 3];
        if (Type(a) || Mask(a) != 1 || Type(s) || Type(c) != 2 || Sw(c) != 0xE4 || (c >> 24 & 15)) continue;
        size_t g[3] = {k, 0, 0};
        for (int q = 1; q < 3; q++)
            for (size_t j = k + 1; j < v.size() && j < k + 24; j++) {
                const Ins& y = v[j];
                if (y.op == 8 && y.len == 3 && t[y.at + 1] == ((a & ~0xF0000u) | (1u << (16 + q))) && t[y.at + 2] == s && t[y.at + 3] == c + q) {
                    g[q] = j;
                    break;
                }
            }
        if (!g[1] || !g[2]) continue;
        size_t last = std::max(g[1], g[2]);
        for (size_t j = last + 1; j < v.size() && j < last + 40; j++) {
            const Ins& y = v[j];
            if (y.op != 2 || Type(t[y.at + 1]) || Mask(t[y.at + 1]) != 7) continue;
            U p = t[y.at + 2], q = t[y.at + 3];
            if (Type(p) || Type(q) || Sw(p) != 0xE4 || Sw(q) != 0xE4 || ((p | q) >> 24 & 15)) continue;
            if (Num(p) == Num(a) || Num(q) == Num(a)) {
                D = Num(a);
                E = Num(p) == D ? Num(q) : Num(p);
                dst = Num(t[y.at + 1]);
                ad = j;
                f[0] = g[0];
                f[1] = g[1];
                f[2] = g[2];
                hits++;
                break;
            }
        }
    }
    if (hits != 1) return no(hits ? "camera turn found twice" : "no camera turn");
    if (Live(t, v, ad + 1, D, 8)) { // D.xyz must be free after the add
        return no("card register still used");
    }
    if (dst != E) return no("unexpected add");
    U s[2];
    int ns = 0;
    for (int r = 0; r <= 11 && ns < 2; r++) {
        if ((U)r == D || (U)r == E) continue;
        if (r > maxT || !Live(t, v, ad + 1, r)) s[ns++] = r;
    }
    if (ns < 2) return no("no free registers");
    const U S = s[0], T = s[1], V = maxC + 1, C0 = V + 1, C1 = V + 2;
    if (C1 > 250) return no("no free constants");
    std::vector<U> c;
    auto tok = [](U ty, U n) { return 0x80000000u | ((ty & 7) << 28) | ((ty & 0x18) << 8) | n; };
    auto dt = [&](U n, U m) { return tok(0, n) | (m << 16); };
    auto sr = [&](U n, U w = 0xE4) { return tok(0, n) | (w << 16); };
    auto ng = [](U r) { return r | 0x01000000u; };
    auto cs = [&](U n, U w = 0xE4) { return tok(2, n) | (w << 16); };
    auto e = [&](U op, std::initializer_list<U> o) {
        c.push_back(op | ((U)o.size() << 24));
        for (U x : o) c.push_back(x);
    };
    enum : U { X = 0, Y = 0x55, Z = 0xAA, W = 0xFF, YZXW = 0xC9 };
    e(5, {dt(T, 7), tok(1, pos) | (YZXW << 16), cs(C1, X)}); // fixed variation per leaf, from its place in the model
    e(19, {dt(T, 7), sr(T)});
    e(4, {dt(T, 7), sr(T), cs(C1, Y), cs(C1, Z)});
    e(4, {dt(S, 7), sr(E), sr(T), cs(C0, Z)}); // from the trunk to the leaf
    e(5, {dt(S, 8), sr(S, X), sr(S, X)});
    e(4, {dt(S, 8), sr(S, Z), sr(S, Z), sr(S, W)});
    e(7, {dt(S, 8), sr(S, W)});
    e(5, {dt(S, 7), sr(S), sr(S, W)});
    e(10, {dt(S, 2), sr(S, Y), cs(V, Z)});
    e(2, {dt(S, 2), sr(S, Y), cs(V, W)}); // H = S.xz (unit), rise t = S.y
    e(4, {dt(T, 8), sr(S, Y), sr(S, Y), cs(C0, X)});
    e(7, {dt(T, 8), sr(T, W)}); // c = 1/sqrt(1+t2)
    // N = c(H.x,t,H.z)  R = (H.z,0,-H.x)  U = c(-tH.x,1,-tH.z)
    e(4, {dt(S, 8), sr(D, X), cs(V, X), sr(D, X)});
    e(4, {dt(T, 4), sr(D, X), cs(V, Y), sr(D, Z)}); // along R, along N
    e(4, {dt(T, 1), ng(sr(S, Y)), sr(D, Y), sr(T, Z)});
    e(4, {dt(T, 2), sr(S, Y), sr(T, Z), sr(D, Y)});
    e(5, {dt(T, 3), sr(T), sr(T, W)});
    e(2, {dt(E, 2), sr(E, Y), sr(T, Y)});
    e(4, {dt(E, 5), sr(S), sr(T, X), sr(E)});
    e(4, {dt(E, 1), sr(S, Z), sr(S, W), sr(E, X)});
    e(4, {dt(E, 4), ng(sr(S, X)), sr(S, W), sr(E, Z)});
    std::vector<U> def = {81u | (5u << 24), cs(C0) & ~0xFF0000u | 0xF0000u, FB(1),          FB(0),    FB(0.001f),          FB(tilt),
                          81u | (5u << 24), cs(C1) & ~0xFF0000u | 0xF0000u, FB(0.6180340f), FB(vary), FB(1 - 0.5f * vary), kMagic};
    int slots = 0;
    for (auto& x : v)
        if (x.op != 81 && x.op != 31) slots += x.op == 18 ? 2 : x.op == 16 ? 1 : 1;
    if (slots - 1 + 21 > 256) return no("too long");
    // the turn: keep the card's own offset in D (mov D.c, A.c)
    std::vector<U> o;
    size_t cur = 0;
    o.push_back(t[0]);
    cur = 1;
    o.insert(o.end(), def.begin(), def.end());
    for (size_t k = 0; k < v.size(); k++) {
        const Ins& x = v[k];
        o.insert(o.end(), t.begin() + cur, t.begin() + x.at);
        int q = k == f[0] ? 0 : k == f[1] ? 1 : k == f[2] ? 2 : -1;
        if (q >= 0) {
            U a = t[x.at + 2], w = (Sw(a) >> (2 * q)) & 3;
            o.push_back(1u | (2u << 24));
            o.push_back(t[x.at + 1]);
            o.push_back((a & ~0xFF0000u) | ((w * 0x55) << 16));
        } else if (k == ad)
            o.insert(o.end(), c.begin(), c.end());
        else
            o.insert(o.end(), t.begin() + x.at, t.begin() + x.at + 1 + x.len);
        cur = x.at + 1 + x.len;
    }
    o.insert(o.end(), t.begin() + cur, t.end());
    t.swap(o);
    return (int)V;
}
} // namespace LeafPatch
