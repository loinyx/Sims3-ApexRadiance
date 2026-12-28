// How uneven the lawn is: waves that repeat without a seam
#pragma once
static const float ROUGHM = 36; // the uneven patches repeat after 36 m
static float RoughHash(int x, int y, int s) {
    uint32_t h = x * 374761393u + y * 668265263u + s * 2246822519u;
    h = (h ^ h >> 13) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xFFFF) / 65535.f;
}
static float RoughWave(float x, float y, int cells, int s) {
    x *= cells;
    y *= cells;
    const int a = (int)x, b = (int)y;
    float u = x - a, v = y - b;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const int c = (a + 1) % cells, e = (b + 1) % cells;
    return (RoughHash(a, b, s) * (1 - u) + RoughHash(c, b, s) * u) * (1 - v) + (RoughHash(a, e, s) * (1 - u) + RoughHash(c, e, s) * u) * v;
}
static float Rough(float x, float y) {
    float n = .40f * RoughWave(x, y, 15, 1) + .33f * RoughWave(x, y, 41, 2) + .27f * RoughWave(x, y, 101, 3);
    n = (n - .5f) * 2.1f + .5f;
    return n < 0 ? 0 : n > 1 ? 1 : n;
}
