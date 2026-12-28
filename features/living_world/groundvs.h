// Reads a ground vertex shader and finds out what it draws and where its numbers are.  The game has some fifty of them (weather, season, lamps,
// detail) and swaps them all at once.  Every one places its points in one of two ways, and names its constants in the same order.
#pragma once
#include <stdint.h>
#include <stddef.h>
struct GroundV {
    int kind = 0, clip = 0, k = 0;
}; // 1 a lot's first layer (k: where its pictures lie, then the paint, then the lot), 2 a lot's paint (k: scale), 3 the neighbourhood (k: scale), 5 road, 9
   // other ground; clip: object to screen, then object to world
static GroundV ReadGround(const uint32_t* w, size_t len) {
    GroundV G;
    if (len < 8 || w[0] != 0xFFFE0300u) return G;
    int S = -1, tile = -1, paint = -1, paint1 = -1, org = -1, clip = -1, tclip = 99, pos = -1, tc0 = -1, tc1 = -1;
    bool lot = false, direct = false;
    auto type = [](uint32_t t) { return (int)((t >> 28 & 7) | (t >> 8 & 0x18)); };
    auto num = [](uint32_t t) { return (int)(t & 0x7FF); };
    auto swz = [](uint32_t t) { return (int)(t >> 16 & 255); };
    auto neg = [](uint32_t t) { return (t >> 24 & 15) == 1; };
    size_t i = 1;
    while (i < len && (w[i] & 0xFFFF) != 0xFFFF) {
        const uint32_t op = w[i] & 0xFFFF;
        if (op == 0xFFFE) {
            i += 1 + (w[i] >> 16 & 0x7FFF);
            continue;
        }
        const size_t n = w[i] >> 24 & 15;
        const uint32_t* a = w + i + 1;
        i += 1 + n;
        if (i > len) break;
        if (op == 31 && n >= 2) {
            if (type(a[1]) == 6) {
                const int us = a[0] & 31, ix = a[0] >> 16 & 15;
                if (us == 0 && !ix) pos = num(a[1]);
                if (us == 5 && ix == 0) tc0 = num(a[1]);
                if (us == 5 && ix == 1) tc1 = num(a[1]);
            }
            continue;
        }
        if (op == 81 || op == 48 || op == 47 || n < 2) continue;
        const int dt = type(a[0]), dn = num(a[0]), wm = a[0] >> 16 & 15;
        const bool out0 = dt == 6 && dn == tc0 && (wm & 3) == 3 && wm != 15, out1 = dt == 6 && dn == tc1 && (wm & 3) == 3;
        if (op == 4 && n == 4) {
            const bool cc = type(a[2]) == 2 && type(a[3]) == 2 && num(a[2]) == num(a[3]);
            if (type(a[1]) == 1 && num(a[1]) == 0 && swz(a[1]) == 0xE4 && cc && swz(a[2]) == 0x44 && swz(a[3]) == 0xAE) S = num(a[2]);
            if (wm == 8 && type(a[1]) == 1 && num(a[1]) == 0 && swz(a[1]) == 0xAA && type(a[2]) == 2 && type(a[3]) == 1 && num(a[3]) == 0 && swz(a[3]) == 0xFF)
                lot = true;
            if (type(a[1]) == 0 && cc && swz(a[3]) == 0xEE) {
                if (out0) tile = num(a[2]);
                if (out1) direct = true;
            }
        }
        if (op == 5 && n == 3)
            for (int s = 1; s < 3; s++)
                if (type(a[s]) == 2 && swz(a[s]) == 0xE4 && type(a[3 - s]) == 0) {
                    if (out0) paint = num(a[s]);
                    if (out1) paint1 = num(a[s]);
                }
        if (op == 2 && n == 3 && type(a[2]) == 2 && neg(a[2]) && swz(a[2]) == 0xE8 && org < 0) org = num(a[2]);
        if (op == 9 && n == 3 && wm == 8 && type(a[2]) == 2) {
            if (dt == 6 && dn == pos) clip = num(a[2]) - 3;
            else if (dt == 0 && num(a[2]) - 3 < tclip)
                tclip = num(a[2]) - 3;
        }
    }
    if (S < 0 && !lot) return G;
    G.clip = clip >= 0 ? clip : tclip < 99 ? tclip : 0;
    G.kind = 9;
    if (S >= 0) {
        if (tile == S - 2 && (G.clip == 0 || G.clip == 4)) {
            G.kind = 3;
            G.k = S;
        }
    } else if (tile >= 0 && org == tile + 2 && !direct && G.clip == 0) {
        G.kind = 1;
        G.k = tile;
    } else if (paint >= 0 && paint1 == paint + 1 && G.clip == 0) {
        G.kind = 2;
        G.k = paint;
    }
    return G;
}
