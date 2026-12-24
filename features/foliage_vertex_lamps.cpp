// Per-vertex lamp light on instanced foliage (see foliage_vertex_lamps.h). Credits: @loinyx
#include "foliage_vertex_lamps.h"
#include <algorithm>
#include <cstring>
#include <initializer_list>

namespace FoliageVertexLamps {
namespace {

using DWORD = uint32_t;
enum : DWORD { kTemp = 0, kConst = 2, kOutput = 4 };
enum : DWORD { kMov = 0x01, kAdd = 0x02, kMad = 0x04, kMul = 0x05, kRcp = 0x06, kRsq = 0x07, kDp3 = 0x08, kDp4 = 0x09, kMin = 0x0A, kMax = 0x0B,
               kExp = 0x0E, kDcl = 0x1F, kDef = 0x51, kComment = 0xFFFE, kEnd = 0xFFFF };
DWORD Num(DWORD r) { return r & 0x7FF; }
DWORD Type(DWORD r) { return ((r >> 28) & 7) | (((r >> 11) & 3) << 3); }
DWORD Reg(DWORD type, DWORD num) { return 0x80000000u | ((type & 7) << 28) | ((type & 0x18) << 8) | num; }
DWORD Dst(DWORD type, DWORD num, DWORD mask = 0xF) { return Reg(type, num) | (mask << 16); }
DWORD Src(DWORD type, DWORD num, DWORD swz = 0xE4) { return Reg(type, num) | (swz << 16); }
DWORD Op(DWORD op, DWORD len) { return op | (len << 24); }
DWORD Neg(DWORD s) { return s | 0x01000000u; }
DWORD WMask(DWORD d) { return (d >> 16) & 0xF; }
constexpr DWORD X = 0x00, Y = 0x55, Z = 0xAA, W = 0xFF, XYZW = 0xE4;

struct Ins {
    size_t at;
    DWORD op, len;
};
std::vector<Ins> Parse(const std::vector<DWORD>& t) {
    std::vector<Ins> v;
    for (size_t i = 1; i < t.size();) {
        const DWORD op = t[i] & 0xFFFF;
        if (op == kEnd) break;
        const DWORD len = op == kComment ? (t[i] >> 16) & 0x7FFF : (t[i] >> 24) & 0xF;
        if (i + 1 + len > t.size()) return {};
        if (op != kComment) v.push_back({i, op, len});
        i += 1 + len;
    }
    return v;
}
// operand token indices (the address token after a relative source is skipped)
std::vector<size_t> Operands(const std::vector<DWORD>& t, const Ins& x) {
    std::vector<size_t> o;
    for (size_t k = 1; k <= x.len; k++) {
        o.push_back(x.at + k);
        if (k > 1 && (t[x.at + k] & 0x2000u)) k++;
    }
    return o;
}

} // namespace

const char* g_refusal = "";
bool Refuse(const char* why) {
    g_refusal = why;
    return false;
}
const char* LastRefusal() { return g_refusal; }

bool Patch(std::vector<uint32_t>& t, int& base) {
    g_refusal = "";
    base = -1;
    if (t.size() < 2 || t[0] != 0xFFFE0200u) return Refuse("not vs_2_0"); // vs_2_0 only (the captured family)
    const auto ins = Parse(t);
    if (ins.empty()) return Refuse("unreadable");
    int maxTemp = -1, maxConst = -1;
    long dirAt[3] = {-1, -1, -1}, lastPos = -1;
    DWORD addrTok = 0, normal = ~0u, world = ~0u, lampTemp = ~0u;
    for (size_t n = 0; n < ins.size(); n++) {
        const Ins& x = ins[n];
        if (x.op == kDef) {
            if (Num(t[x.at + 1]) != 255) maxConst = std::max<int>(maxConst, static_cast<int>(Num(t[x.at + 1])));
            continue;
        }
        if (x.op == kDcl) continue;
        const auto o = Operands(t, x);
        for (size_t i : o) {
            if (Type(t[i]) == kTemp) maxTemp = std::max<int>(maxTemp, static_cast<int>(Num(t[i])));
            if (Type(t[i]) == kConst && Num(t[i]) != 255 && !(t[i] & 0x2000u)) maxConst = std::max<int>(maxConst, static_cast<int>(Num(t[i])));
        }
        // dp3 rL.c, c27+k[a0.s], rN (either operand order): the per-instance lamp directions
        if (x.op == kDp3 && o.size() == 3 && Type(t[o[0]]) == kTemp) {
            for (int s = 1; s <= 2; s++) {
                const DWORD c = t[o[s]], other = t[o[3 - s]];
                if (Type(c) == kConst && (c & 0x2000u) && Num(c) >= 27 && Num(c) <= 29 && Type(other) == kTemp && !(other & 0x2000u)) {
                    const int k = static_cast<int>(Num(c)) - 27;
                    if (dirAt[k] >= 0) return Refuse("a lamp direction read twice");
                    dirAt[k] = static_cast<long>(n);
                    addrTok = t[o[s] + 1];
                    normal = Num(other);
                    if (lampTemp != ~0u && lampTemp != Num(t[o[0]])) return Refuse("lamp terms in two registers");
                    lampTemp = Num(t[o[0]]);
                    // lamp k is written to component k + 1 (y, z, w), as in every captured shader
                    if (WMask(t[o[0]]) != (2u << k)) return Refuse("lamp terms not in y, z, w");
                }
            }
        }
        // dp4 oPos.c, rW, cK: the (camera-relative) world position
        if (x.op == kDp4 && Type(t[o[0]]) == kOutput && Num(t[o[0]]) == 0 && Type(t[o[1]]) == kTemp) {
            if (world != ~0u && world != Num(t[o[1]])) return Refuse("position in two registers");
            world = Num(t[o[1]]);
            lastPos = static_cast<long>(n);
        }
    }
    for (int k = 0; k < 3; k++)
        if (dirAt[k] < 0) return Refuse("no dp3 with c27..c29");
    if (world == ~0u || normal == ~0u || lampTemp == ~0u || lastPos < 0 || maxTemp < 0 || maxTemp + 6 > 11) return Refuse("no position, normal or free temps"); // 6 new temps
    const long first = std::min({dirAt[0], dirAt[1], dirAt[2]}), last = std::max({dirAt[0], dirAt[1], dirAt[2]});
    if (lastPos > first) return Refuse("position after the lamps"); // the position is computed before the lamps
    // The wrap on the lamp terms (PatchFoliageVs: mad rL.yzw, rL, c255.x, c255.y; max rL.yzw, rL, cZ), right after the dp3s
    long wrapMad = -1, wrapMax = -1;
    for (long i = last + 1; i < static_cast<long>(ins.size()) && (wrapMad < 0 || wrapMax < 0); i++) {
        const Ins& x = ins[i];
        if (x.op == kDcl || x.op == kDef) continue;
        const auto o = Operands(t, x);
        const bool toLamps = !o.empty() && Type(t[o[0]]) == kTemp && Num(t[o[0]]) == lampTemp && (WMask(t[o[0]]) & 0xE);
        if (toLamps && x.op == kMad && wrapMad < 0 && WMask(t[o[0]]) == 0xE) wrapMad = i;
        else if (toLamps && x.op == kMax && wrapMad >= 0 && WMask(t[o[0]]) == 0xE) wrapMax = i;
        else if (toLamps) return Refuse("lamp terms written before the wrap"); // something else writes the lamp terms first
    }
    if (wrapMad < 0 || wrapMax < 0) return Refuse("no wrap");
    // nothing reads the lamp terms between the dp3s and the wrap but the wrap
    for (long i = first; i < wrapMax; i++) {
        if (i == dirAt[0] || i == dirAt[1] || i == dirAt[2] || i == wrapMad) continue;
        const auto o = Operands(t, ins[i]);
        const DWORD op = ins[i].op;
        // a per-component op writing only the lamp term's x (the sun) reads only its x
        if (!o.empty() && Type(t[o[0]]) == kTemp && Num(t[o[0]]) == lampTemp && !(WMask(t[o[0]]) & 0xE) &&
            (op == kMov || op == kAdd || op == kMul || op == kMad || op == kMin || op == kMax))
            continue;
        for (size_t k = 1; k < o.size(); k++)
            if (Type(t[o[k]]) == kTemp && Num(t[o[k]]) == lampTemp) return Refuse("lamp terms read before the wrap");
    }
    // above the per-instance arrays the shader reads relatively (c0..c80: c54 + 3 x 8 + 2), whatever its direct reads
    const DWORD B = static_cast<DWORD>(std::max(maxConst + 1, 81));
    if (B + 82 > 254) return Refuse("no free constants");
    // -1 and 0 from the shader's own defs, else a def at B + 82
    DWORD cM1 = ~0u, sM1 = 0, cZ = ~0u, sZ = 0;
    for (const Ins& x : ins)
        if (x.op == kDef)
            for (DWORD c = 0; c < 4; c++) {
                float v;
                std::memcpy(&v, &t[x.at + 2 + c], 4);
                if (v == -1.0f && cM1 == ~0u) cM1 = Num(t[x.at + 1]), sM1 = c * 0x55;
                if (v == 0.0f && cZ == ~0u) cZ = Num(t[x.at + 1]), sZ = c * 0x55;
            }
    std::vector<DWORD> pre;
    if (cM1 == ~0u || cZ == ~0u) {
        pre = {Op(kDef, 5), Dst(kConst, B + 82), 0xBF800000u /*-1*/, 0u, 0u, 0u};
        cM1 = B + 82, sM1 = X, cZ = B + 82, sZ = Y;
    }
    const DWORD Pos = maxTemp + 1, Dir = Pos + 1, Sc = Pos + 2, P = Pos + 3, K = Pos + 4, Sv = Pos + 5;
    std::vector<DWORD> c;
    struct O {
        DWORD tok;
        bool rel;
    };
    const auto E = [&](DWORD op, std::initializer_list<O> ops) {
        DWORD len = 0;
        for (const O& o : ops) len += o.rel ? 2 : 1;
        c.push_back(Op(op, len));
        for (const O& o : ops) {
            c.push_back(o.tok | (o.rel ? 0x2000u : 0u));
            if (o.rel) c.push_back(addrTok);
        }
    };
    const auto r = [](DWORD n, DWORD s = XYZW) { return O{Src(kTemp, n, s), false}; };
    const auto nr = [](DWORD n, DWORD s = XYZW) { return O{Neg(Src(kTemp, n, s)), false}; };
    const auto d = [](DWORD n, DWORD m) { return O{Dst(kTemp, n, m), false}; };
    const auto ci = [](DWORD n, DWORD s = XYZW) { return O{Src(kConst, n, s), true}; };  // c[n + a0.s]
    const auto cf = [](DWORD n, DWORD s = XYZW) { return O{Src(kConst, n, s), false}; }; // c[n]
    const O one = {Neg(Src(kConst, cM1, sM1)), false}, zero = {Src(kConst, cZ, sZ), false};
    const DWORD cG = B + 81, cWrap = 255;
    // the position, kept right after oPos (shaders reuse its register before the lamps)
    const std::vector<DWORD> keep = {Op(kMov, 2), Dst(kTemp, Pos, 0x7), Src(kTemp, world)};
    // per instance: P = (pos - C) / semi-axes, P.w = |P|^2 - 1; Sv = 1 / semi-axes; Sv.w = rho_g / 2 x (1 - n.y)
    E(kAdd, {d(P, 0x7), r(Pos), O{Neg(Src(kConst, B + 54)), true}});
    E(kMul, {d(P, 0x5), r(P), ci(B + 54, W)});
    E(kMul, {d(P, 0x2), r(P), ci(B + 55, X)});
    E(kDp3, {d(P, 0x8), r(P), r(P)});
    E(kAdd, {d(P, 0x8), r(P, W), cf(cM1, sM1)});
    E(kMov, {d(Sv, 0x5), ci(B + 54, W)});
    E(kMov, {d(Sv, 0x2), ci(B + 55, X)});
    E(kAdd, {d(Sv, 0x8), nr(normal, Y), one});
    E(kMul, {d(Sv, 0x8), r(Sv, W), cf(cG, Y)});
    // law(d^2 = r[src].comp) relative to the law at the colour's point -> Sc.z (scratch K.w); capped: the direct light
    const auto law = [&](DWORD src, DWORD comp, DWORD Q, DWORD Cp, DWORD capComp, bool capped) {
        E(kMul, {d(Sc, 0x4), r(src, comp), ci(Q, X)});
        E(kMad, {d(Sc, 0x4), nr(Sc, Z), r(Sc, Z), one});
        E(kMax, {d(Sc, 0x4), r(Sc, Z), zero});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), r(Sc, Z)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), ci(Cp, W)});
        E(kRcp, {d(K, 0x8), r(src, comp)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), r(K, W)});
        E(kMin, {d(Sc, 0x4), r(Sc, Z), one});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), r(K, W)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), ci(Q, Y)});
        if (capped) E(kMin, {d(Sc, 0x4), r(Sc, Z), ci(B + 56, capComp)});
    };
    for (DWORD k = 0; k < 3; k++) {
        const DWORD Cp = B + k, Q = B + 27 + k, out = 2u << k; // the lamp term's component: y, z, w
        E(kAdd, {d(Dir, 0x7), ci(Cp), nr(Pos)});
        E(kDp3, {d(Dir, 0x8), r(Dir), r(Dir)});
        E(kMax, {d(Dir, 0x8), r(Dir, W), ci(Q, Z)});
        E(kRsq, {d(Sc, 0x8), r(Dir, W)});
        E(kMul, {d(Dir, 0x7), r(Dir), r(Sc, W)});
        E(kDp3, {d(Sc, 0x1), r(Dir), r(normal)});                         // N.l per vertex
        E(kMad, {d(Sc, 0x2), r(Sc, X), cf(cWrap, X), cf(cWrap, Y)});
        E(kMax, {d(Sc, 0x2), r(Sc, Y), zero});                            // the wrap constants (c255)
        E(kMax, {d(Sc, 0x4), nr(Sc, X), zero});
        E(kMad, {d(Sc, 0x2), r(Sc, Z), ci(B + 56, W), r(Sc, Y)});         // + tau/rho x max(-N.l, 0) (per instance: 0 = none)
        law(Dir, W, Q, Cp, k * 0x55, true);
        // Beer-Lambert along the vertex -> lamp segment inside the crown ellipsoid (in its unit-sphere space)
        E(kMul, {d(K, 0x7), r(Dir), r(Sv)});
        E(kDp3, {d(K, 0x8), r(K), r(K)});                                 // a
        E(kDp3, {d(Sc, 0x8), r(P), r(K)});                                // b
        E(kMul, {d(K, 0x1), r(Sc, W), r(Sc, W)});
        E(kMad, {d(K, 0x1), nr(K, W), r(P, W), r(K, X)});                 // b^2 - a c
        E(kMax, {d(K, 0x1), r(K, X), zero});
        E(kRsq, {d(K, 0x1), r(K, X)});
        E(kRcp, {d(K, 0x1), r(K, X)});
        E(kRcp, {d(K, 0x8), r(K, W)});
        E(kAdd, {d(K, 0x2), nr(Sc, W), nr(K, X)});                        // entry
        E(kAdd, {d(K, 0x1), nr(Sc, W), r(K, X)});                         // exit
        E(kMul, {d(K, 0x3), r(K), r(K, W)});
        E(kMax, {d(K, 0x3), r(K), zero});
        E(kRsq, {d(K, 0x4), r(Dir, W)});
        E(kRcp, {d(K, 0x4), r(K, Z)});                                    // the distance to the lamp
        // the path inside between the vertex and the lamp only: max(0, min(exit, d) - min(entry, d)) (a lamp inside the crown,
        // or between a vertex outside it and the crown, crosses only the leaves before it)
        E(kMin, {d(K, 0x3), r(K), r(K, Z)});
        E(kAdd, {d(K, 0x1), r(K, X), nr(K, Y)});
        E(kMax, {d(K, 0x1), r(K, X), zero});
        E(kMul, {d(K, 0x1), r(K, X), O{Neg(Src(kConst, B + 55, Y)), true}});
        E(kExp, {d(K, 0x1), r(K, X)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), r(K, X)});
        E(kMul, {d(lampTemp, out), r(Sc, Y), r(Sc, Z)});                  // the lamp's weight: its colour is applied as before
        if (k != 0) continue;
        // the ground's light under the vertex: law(dg^2) h / dg, x rho_g / 2 (1 - n.y) (strongest lamp only)
        E(kMad, {d(K, 0x1), nr(Dir, Y), r(Dir, Y), one});
        E(kMul, {d(K, 0x1), r(K, X), r(Dir, W)});                         // horizontal distance^2
        E(kMad, {d(K, 0x1), ci(Q, W), ci(Q, W), r(K, X)});
        E(kMax, {d(K, 0x1), r(K, X), ci(Q, Z)});
        law(K, X, Q, Cp, 0, false);
        E(kRsq, {d(K, 0x2), r(K, X)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), r(K, Y)});
        E(kMul, {d(Sc, 0x4), r(Sc, Z), ci(Q, W)});
        E(kMad, {d(lampTemp, out), r(Sc, Z), r(Sv, W), r(lampTemp, Y)});  // + the ground's light
    }
    // Edits: the 3 dp3s and the wrap go; the block computes the three weights where the first dp3 was; the position is
    // kept after the last oPos write.
    struct Edit {
        size_t at, n;
        std::vector<DWORD> code;
    };
    std::vector<Edit> ed;
    for (int k = 0; k < 3; k++) ed.push_back({ins[dirAt[k]].at, ins[dirAt[k]].len + 1, {}});
    ed.push_back({ins[wrapMad].at, ins[wrapMad].len + 1, {}});
    ed.push_back({ins[wrapMax].at, ins[wrapMax].len + 1, {}});
    ed.push_back({ins[first].at, 0, c});
    ed.push_back({ins[lastPos].at + ins[lastPos].len + 1, 0, keep});
    if (!pre.empty()) ed.push_back({1, 0, pre});
    std::sort(ed.begin(), ed.end(), [](const Edit& a, const Edit& b) { return a.at > b.at || (a.at == b.at && a.n > b.n); });
    for (const Edit& e : ed) {
        t.erase(t.begin() + static_cast<long>(e.at), t.begin() + static_cast<long>(e.at + e.n));
        t.insert(t.begin() + static_cast<long>(e.at), e.code.begin(), e.code.end());
    }
    base = static_cast<int>(B);
    return true;
}

// Whether no instruction from `from` on reads the temp before all four of its components are written (any read counts as
// reading all four); straight-line code only
bool DeadFrom(const std::vector<DWORD>& t, const std::vector<Ins>& ins, size_t from, DWORD reg) {
    DWORD written = 0;
    for (size_t n = from; n < ins.size() && written != 0xF; n++) {
        if (ins[n].op == kDcl || ins[n].op == kDef) continue;
        const auto o = Operands(t, ins[n]);
        for (size_t k = 1; k < o.size(); k++)
            if (Type(t[o[k]]) == kTemp && Num(t[o[k]]) == reg) return false;
        if (!o.empty() && Type(t[o[0]]) == kTemp && Num(t[o[0]]) == reg) written |= WMask(t[o[0]]);
    }
    return true;
}

bool PatchTreeShadowVs(std::vector<uint32_t>& t, int& base) {
    g_refusal = "";
    base = -1;
    constexpr DWORD kTexOut = 6, kAbs = 0x23, B = kTreeShadowVsBase;
    if (t.size() < 2 || t[0] != 0xFFFE0200u) return Refuse("not vs_2_0");
    const auto ins = Parse(t);
    if (ins.empty()) return Refuse("unreadable");
    int maxTemp = -1;
    long lastPos = -1;
    DWORD world = ~0u;
    size_t slots = 0;
    const auto ours = [&](DWORD r) { return Type(r) == kConst && Num(r) >= B && Num(r) < B + 5; };
    for (size_t n = 0; n < ins.size(); n++) {
        const Ins& x = ins[n];
        if (x.op == kDcl) continue;
        if (x.op == kDef) {
            if (ours(t[x.at + 1])) return Refuse("c250..c254 in use");
            continue;
        }
        slots++;
        if ((x.op >= 0x19 && x.op <= 0x1E) || (x.op >= 0x26 && x.op <= 0x2D)) return Refuse("flow control");
        const auto o = Operands(t, x);
        for (size_t i : o) {
            if (Type(t[i]) == kTemp) maxTemp = std::max<int>(maxTemp, static_cast<int>(Num(t[i])));
            if (ours(t[i])) return Refuse("c250..c254 in use");
        }
        if (!o.empty() && Type(t[o[0]]) == kTexOut && Num(t[o[0]]) == 5) return Refuse("oT5 already written");
        // dp4 oPos.c, rP, cK: the camera-relative position
        if (x.op == kDp4 && o.size() == 3 && Type(t[o[0]]) == kOutput && Num(t[o[0]]) == 0 && Type(t[o[1]]) == kTemp && !(t[o[1]] & 0x0F000000u) &&
            ((t[o[1]] >> 16) & 0xFF) == XYZW) {
            if (world != ~0u && world != Num(t[o[1]])) return Refuse("position in two registers");
            world = Num(t[o[1]]), lastPos = static_cast<long>(n);
        }
    }
    if (lastPos < 0) return Refuse("no dp4 oPos");
    if (slots + 12 > 256) return Refuse("over 256 slots");
    // two temps free after the position: unused, or dead from there on (the per-vertex lamp copy uses all twelve); never
    // the position itself, which the inserted dp4s read after T's first components are written
    DWORD freeTemps[2], found = 0;
    for (DWORD r = 0; r < 12 && found < 2; r++)
        if (r != world && (static_cast<int>(r) > maxTemp || DeadFrom(t, ins, static_cast<size_t>(lastPos) + 1, r))) freeTemps[found++] = r;
    if (found < 2) return Refuse("no free temps");
    const DWORD T = freeTemps[0], U = freeTemps[1];
    std::vector<DWORD> c;
    const auto I = [&](DWORD op, std::initializer_list<DWORD> ops) {
        c.push_back(Op(op, static_cast<DWORD>(ops.size())));
        for (DWORD v : ops) c.push_back(v);
    };
    for (DWORD k = 0; k < 4; k++) I(kDp4, {Dst(kTemp, T, 1u << k), Src(kTemp, world), Src(kConst, B + k)});
    I(kAdd, {Dst(kTemp, U, 0x3), Src(kTemp, T), Src(kConst, B + 4, X)}); // xy - 0.5
    I(kAbs, {Dst(kTemp, U, 0x3), Src(kTemp, U)});
    I(kMax, {Dst(kTemp, U, 0x1), Src(kTemp, U, X), Src(kTemp, U, Y)});
    I(kMad, {Dst(kTemp, U, 0x1), Src(kTemp, U, X), Src(kConst, B + 4, Y), Src(kConst, B + 4, Z)}); // 4 - 8 m: 1 inside, 0 at the edge
    I(kAdd, {Dst(kTemp, T, 0x4), Src(kTemp, T, Z), Neg(Src(kConst, B + 4, W))});                   // z - bias
    I(kMul, {Dst(kTemp, U, 0x1), Src(kTemp, U, X), Src(kTemp, T, Z)});
    I(kMin, {Dst(kTemp, T, 0x4), Src(kTemp, U, X), Src(kTemp, T, Z)}); // (z - bias) x min(4 - 8 m, 1) for z - bias >= 0; to 0 at the edge
    I(kMov, {Dst(kTexOut, 5), Src(kTemp, T)});
    const Ins& p = ins[lastPos];
    t.insert(t.begin() + static_cast<long>(p.at + p.len + 1), c.begin(), c.end());
    base = static_cast<int>(B);
    return true;
}

bool PatchTreeShadowPs(std::vector<uint32_t>& t, int& base, bool split, bool& leaf) {
    g_refusal = "";
    base = -1;
    leaf = false;
    constexpr DWORD kTexture = 3, kSampler = 10, kTexld = 0x42, kSat = 1u << 20, kMods = 0x0F000000u;
    if (t.size() < 2 || t[0] != 0xFFFF0200u) return Refuse("not ps_2_0");
    const auto ins = Parse(t);
    if (ins.empty()) return Refuse("unreadable");
    int maxTemp = -1, maxConst = -1;
    long sunAt = -1, lightAt = -1, lastDcl = -1;
    size_t texDcl = 0, samplerDcl = 0, t2Dcl = 0;
    // per temp and component: written by "mov_sat rA, t1" with t1.z in that component (the sun's N.l)
    uint8_t sunWeight[12] = {};
    for (size_t n = 0; n < ins.size(); n++) {
        const Ins& x = ins[n];
        if (x.op == kDef) {
            maxConst = std::max<int>(maxConst, static_cast<int>(Num(t[x.at + 1])));
            continue;
        }
        if (x.op == kDcl) {
            lastDcl = static_cast<long>(n);
            const DWORD r = t[x.at + 2];
            if ((Type(r) == kTexture || Type(r) == kSampler) && Num(r) == 5) return Refuse("t5 or s5 already declared");
            if (Type(r) == kTexture && !texDcl) texDcl = x.at; // (copied as t5 with all four components)
            if (Type(r) == kTexture && Num(r) == 2) t2Dcl = x.at + 2;
            if (Type(r) == kSampler && !samplerDcl && ((t[x.at + 1] >> 27) & 0xF) == 2) samplerDcl = x.at; // a 2D sampler's
            continue;
        }
        const auto o = Operands(t, x);
        for (size_t i : o) {
            if (Type(t[i]) == kTemp) maxTemp = std::max<int>(maxTemp, static_cast<int>(Num(t[i])));
            if (Type(t[i]) == kConst) maxConst = std::max<int>(maxConst, static_cast<int>(Num(t[i])));
        }
        if (o.size() == 4 && x.op == kMad && Type(t[o[2]]) == kConst && Num(t[o[2]]) == 0 && !(t[o[2]] & 0x2000u)) {
            const DWORD a = t[o[1]], sw = (a >> 16) & 0xFF, comp = sw & 3, c0 = (t[o[2]] >> 16) & 0xFF;
            // mad rX.xyz, rA.c, c0, rY: the sun's colour x its weight (trunk, frond)
            if (c0 == XYZW && Type(a) == kTemp && Num(a) < 12 && !(a & kMods) && sw == comp * 0x55 && (sunWeight[Num(a)] >> comp & 1)) {
                if (sunAt >= 0) return Refuse("two sun terms");
                sunAt = static_cast<long>(n);
            }
            // mad rX.xyz, rC, c0.w, t2: the ambient cube plus the vertex light (leaves)
            if (c0 == W && Type(t[o[3]]) == kTexture && Num(t[o[3]]) == 2 && ((t[o[3]] >> 16) & 0xFF) == XYZW && !(t[o[3]] & kMods)) {
                if (lightAt >= 0) return Refuse("two leaf lights");
                lightAt = static_cast<long>(n);
            }
        }
        if (!o.empty() && Type(t[o[0]]) == kTemp && Num(t[o[0]]) < 12) {
            const DWORD d = t[o[0]], m = WMask(d);
            uint8_t& w = sunWeight[Num(d)];
            w = static_cast<uint8_t>(w & ~m);
            if (x.op == kMov && (d & kSat) && o.size() == 2 && Type(t[o[1]]) == kTexture && Num(t[o[1]]) == 1 && !(t[o[1]] & kMods))
                for (DWORD k = 0; k < 4; k++)
                    if ((m >> k & 1) && ((t[o[1]] >> (16 + 2 * k)) & 3) == 2) w = static_cast<uint8_t>(w | (1u << k));
        }
    }
    if (sunAt < 0 && lightAt < 0) return Refuse("no sun term (mov_sat t1, mad c0) or leaf light (mad c0.w, t2)");
    if (sunAt >= 0 && lightAt >= 0) return Refuse("both a sun term and a leaf light");
    leaf = lightAt >= 0;
    if (!texDcl || !samplerDcl || lastDcl < 0 || (leaf && !t2Dcl)) return Refuse("no texture, t2 or sampler declaration");
    const DWORD B = static_cast<DWORD>(maxConst + 1);
    if (B + (leaf && split ? 6 : 5) > 32) return Refuse("no free constants");
    if (maxTemp + 5 > 11) return Refuse("no free temps");
    const DWORD N0 = maxTemp + 1, N1 = N0 + 1, N2 = N0 + 2, N3 = N0 + 3, N4 = N0 + 4;
    const auto dclCopy = [&](size_t at, DWORD num) { return std::vector<DWORD>{t[at], t[at + 1], (t[at + 2] & ~0x7FFu) | num}; };
    std::vector<DWORD> dcl = dclCopy(texDcl, 5);
    dcl[2] = (dcl[2] | 0x000F0000u) & ~0x00700000u; // xyzw, full precision (no _pp / centroid from the copied dcl)
    for (DWORD v : dclCopy(samplerDcl, 5)) dcl.push_back(v);
    std::vector<DWORD> c;
    const auto I = [&](DWORD op, std::initializer_list<DWORD> ops, DWORD ctrl = 0) {
        c.push_back(Op(op, static_cast<DWORD>(ops.size())) | (ctrl << 16));
        for (DWORD v : ops) c.push_back(v);
    };
    const DWORD t5 = Src(kTexture, 5), s5 = Src(kSampler, 5);
    // four taps half a texel around the shadow position, hardware compare (texldp on the depth map, as the game's bushes);
    // ps_2_0 allows no arbitrary swizzle, so each tap has its own constant
    I(kAdd, {Dst(kTemp, N0), t5, Src(kConst, B)});
    I(kAdd, {Dst(kTemp, N1), t5, Src(kConst, B + 1)});
    I(kTexld, {Dst(kTemp, N2), Src(kTemp, N0), s5}, 1); // texldp
    I(kTexld, {Dst(kTemp, N3), Src(kTemp, N1), s5}, 1);
    I(kAdd, {Dst(kTemp, N0), t5, Src(kConst, B + 2)});
    I(kAdd, {Dst(kTemp, N1), t5, Src(kConst, B + 3)});
    I(kTexld, {Dst(kTemp, N4), Src(kTemp, N0), s5}, 1);
    I(kTexld, {Dst(kTemp, N0), Src(kTemp, N1), s5}, 1);
    I(kAdd, {Dst(kTemp, N2, 0x1), Src(kTemp, N2, X), Src(kTemp, N3, X)});
    I(kAdd, {Dst(kTemp, N2, 0x1), Src(kTemp, N2, X), Src(kTemp, N4, X)});
    I(kAdd, {Dst(kTemp, N2, 0x1), Src(kTemp, N2, X), Src(kTemp, N0, X)});
    I(kMad, {Dst(kTemp, N1, 0x1), Src(kTemp, N2, X), Src(kConst, B + 4, X), Src(kConst, B + 4, Y)}); // f = D (sh - 1)
    const Ins& at = ins[leaf ? lightAt : sunAt];
    if (!leaf) { // the sun weight x (1 + f)
        const DWORD a = t[at.at + 2];
        I(kMad, {Dst(kTemp, N4, 0x1), a, Src(kTemp, N1, X), a});
        t[at.at + 2] = Src(kTemp, N4, X);
    } else if (!split) { // t2 x (1 + f)
        I(kMad, {Dst(kTemp, N4, 0x7), Src(kTexture, 2), Src(kTemp, N1, X), Src(kTexture, 2)});
        t[at.at + 4] = Src(kTemp, N4);
    } else { // t2 + t2.w x f x sun share
        I(kMul, {Dst(kTemp, N1, 0x1), Src(kTemp, N1, X), Src(kTexture, 2, W)});
        I(kMad, {Dst(kTemp, N4, 0x7), Src(kTemp, N1, X), Src(kConst, B + 5), Src(kTexture, 2)});
        t[at.at + 4] = Src(kTemp, N4);
        t[t2Dcl] |= 0x000F0000u; // dcl t2.xyz -> t2 (the VS copy writes the sun weight in oT2.w)
    }
    // insert (from the back so the indices stay valid): the code before the light, the declarations after the last one
    t.insert(t.begin() + static_cast<long>(at.at), c.begin(), c.end());
    const Ins& d = ins[lastDcl];
    t.insert(t.begin() + static_cast<long>(d.at + d.len + 1), dcl.begin(), dcl.end());
    base = static_cast<int>(B);
    return true;
}

} // namespace FoliageVertexLamps
