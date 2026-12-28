// Reads a ground shader and finds out what it paints with: which samplers hold the layers' pictures, which one the paint, and where the
// constants are that choose each layer's part of the paint.  The game has dozens of versions and other mods make their own, so nothing is
// known by heart.
#pragma once
#include <stdint.h>
#include <stddef.h>
struct Layers {
    int n = 0, tex[4] = {-1, -1, -1, -1}, mask = -1, sel[4] = {-1, -1, -1, -1}, paint = -1, by[4] = {-1, -1, -1, -1};
    bool sun = false, base4 = false;
    int one = -1;
}; // one: a single picture everywhere, no paint | // n layers chosen by constants (0: by the paint itself); or paint: one picture per channel; sun: drawn out
   // of doors
static Layers ReadLayers(const uint32_t* w, size_t len) {
    Layers L;
    int org[32];
    for (int& o : org) o = -1;
    int al[4] = {-1, -1, -1, -1};
    struct {
        int p, c, o;
    } mix[16];
    int nm = 0, b4[3] = {-1, -1, -1}, v0a = -1;
    bool v0b = false;
    auto type = [](uint32_t t) { return (int)((t >> 28 & 7) | (t >> 8 & 0x18)); };
    auto num = [](uint32_t t) { return (int)(t & 0x7FF); };
    auto swz = [](uint32_t t) { return (int)(t >> 16 & 255); };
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
        if (op == 31) {
            if (n >= 2 && type(a[1]) == 1 && (a[0] & 31) == 5 && (a[0] >> 16 & 15) >= 4) L.sun = true;
            continue;
        }
        if (op == 81 || op == 48 || op == 47 || n < 2 || !(a[0] >> 31)) continue;
        const bool tmp = type(a[0]) == 0 && num(a[0]) < 32;
        const int d = num(a[0]), wm = a[0] >> 16 & 15;
        auto from = [&](uint32_t t) { return type(t) == 0 && num(t) < 32 ? org[num(t)] : -1; };
        if (op == 66 && n >= 3 && type(a[2]) == 10 && tmp) {
            if (type(a[1]) == 1 && num(a[1]) == 0) {
                if (swz(a[1]) == 0xE4) {
                    if (v0a < 0) v0a = num(a[2]);
                } else if (swz(a[1]) == 0xEE)
                    v0b = true;
            }
            org[d] = num(a[2]);
            continue;
        }
        if (op == 9 && n >= 3) {
            for (int s = 1; s < 3; s++) {
                const uint32_t t = a[s], c = a[3 - s];
                const int o = from(t);
                if (o < 0 || type(c) != 2 || swz(t) != 0xE4) continue;
                if (swz(c) == 0xE4) {
                    int comp = wm & 1 ? 0 : wm & 2 ? 1 : wm & 4 ? 2 : 3;
                    if (L.mask >= 0 && L.mask != o) continue;
                    L.mask = o;
                    if (L.n < 4) {
                        for (int k = 0; k < 4; k++)
                            if (L.sel[k] == num(c)) comp = -1;
                        if (comp >= 0) {
                            L.sel[comp] = num(c);
                            L.n++;
                        }
                    }
                } else if (swz(c) % 85 == 0)
                    L.paint = o;
            }
        }
        if (op == 2 && (wm & 7) == 7 && n >= 3)
            for (int s = 1; s < 3; s++)
                if (swz(a[s]) == 0xF9 && from(a[s]) >= 0 && L.mask < 0) {
                    L.base4 = true;
                    L.mask = from(a[s]);
                    for (int c = 0; c < 3; c++) b4[c] = al[c];
                } // one picture everywhere and three on top, by the paint's y, z, w
        if (op == 1 && (wm == 1 || wm == 2 || wm == 4 || wm == 8) && swz(a[1]) == 0xFF && from(a[1]) >= 0)
            al[wm == 1 ? 0 : wm == 2 ? 1 : wm == 4 ? 2 : 3] = from(a[1]);
        if ((op == 5 || op == 4) && (wm & 7) == 7 && n >= 3)
            for (int s = 1; s < 3; s++) {
                const uint32_t t = a[s], c = a[3 - s];
                if (from(t) >= 0 && from(c) >= 0 && swz(t) == 0xE4 && swz(c) % 85 == 0 && nm < 16) {
                    mix[nm].p = from(c);
                    mix[nm].c = swz(c) & 3;
                    mix[nm++].o = from(t);
                }
            }
        if (tmp && (wm & 7)) org[d] = -1;
    }
    if (!L.n && L.base4) {
        if (b4[0] > 0 && b4[1] > b4[0] && b4[2] > b4[1]) {
            L.tex[0] = b4[0] - 1;
            for (int c = 0; c < 3; c++) L.tex[c + 1] = b4[c];
        } else {
            L.base4 = false;
            L.mask = -1;
        }
    }
    if (L.base4 && !L.n)
        ;
    else if (L.n == 1) {
        int k = 0;
        for (int c = 0; c < 4; c++)
            if (L.sel[c] >= 0) k = L.sel[c];
        L.sel[0] = k;
        L.sel[1] = L.sel[2] = L.sel[3] = -1;
        L.tex[0] = L.mask - 1;
    } else if (L.n > 1)
        for (int c = 0; c < L.n; c++) L.tex[c] = al[c] >= 0 ? al[c] : L.mask - L.n + c;
    else if (al[0] >= 0 && al[1] >= 0 && al[2] >= 0 && al[3] >= 0)
        for (int c = 0; c < 4; c++) L.tex[c] = al[c];
    if (L.n > 1) {
        bool odd = false;
        for (int c = 1; c < L.n; c++) odd |= L.tex[c] <= L.tex[c - 1];
        if (odd)
            for (int c = 0; c < L.n; c++) L.tex[c] = L.mask - L.n + c;
    }
    if (L.paint >= 0) {
        bool any = false;
        for (int k = 0; k < nm; k++)
            if (mix[k].p == L.paint) {
                L.by[mix[k].c] = mix[k].o;
                any = true;
            }
        if (!any) L.paint = -1;
    }
    if (L.n == 0 && L.mask < 0 && L.paint < 0 && L.tex[0] < 0 && v0a >= 0 && v0b) L.one = v0a;
    return L;
}
