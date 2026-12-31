// Offline check of the inline absolute value (ApexMath::Fabs) in the lamp proxy's triangle tests and in the learned foliage
// places: the same headers compiled with std::fabs (std_abs.cpp) give the same answers, bit for bit.
//   - the three comparisons the value is used in, over every 61st float bit pattern, the neighbours of both limits and the
//     special values (NaN quiet and signalling, -0, infinities, denormals);
//   - SegTri and FirstHit on random, thin, degenerate and edge-on triangles, determinants around 1e-12 and special coordinates;
//   - EyeAnchors: places learned and offsets found with scales around the 0.001 limit and special scales.
#include "lamp_proxy_abs.h"
#include "features/fast_math.h"
#include "features/foliage_vertex_lamps.h"
#include "features/rt_lamp_proxy.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <vector>
static long g_checks = 0, g_failed = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok && g_failed++ < 20) std::printf("FAILED: %s\n", what);
}
static uint32_t Bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
static float Of(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
constexpr uint32_t kSpecial[] = {0x7FC00000u, 0xFFC12345u, 0x7F800001u, 0xFFBFFFFFu, 0x80000000u, 0u, 0x7F800000u, 0xFF800000u, 1u, 0x807FFFFFu, 0x7F7FFFFFu, 0xFF7FFFFFu};
static std::mt19937 g_rng(1231);
static float Rand(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(g_rng); }
static float Special() { return Of(kSpecial[g_rng() % std::size(kSpecial)]); }

static bool SameTests(uint32_t u) {
    const float x = Of(u), a = StdAbs::Fabs(x), b = ApexMath::Fabs(x);
    return (a < 1e-12f) == (b < 1e-12f) && (a < 1e-3f) == (b < 1e-3f) && (a > 1e-3f) == (b > 1e-3f);
}
static void Comparisons() {
    long n = 0, differ = 0;
    for (uint64_t u = 0; u < 0x100000000ull; u += 61) n++, differ += !SameTests(static_cast<uint32_t>(u));
    for (const float limit : {1e-12f, 1e-3f})
        for (const uint32_t sign : {0u, 0x80000000u})
            for (int k = -1000; k <= 1000; k++) n++, differ += !SameTests((Bits(limit) + static_cast<uint32_t>(k)) | sign);
    for (const uint32_t u : kSpecial) n++, differ += !SameTests(u);
    std::printf("comparisons: %ld values, %ld differ\n", n, differ);
    Check(differ == 0, "a comparison differs");
}
// a triangle of one of six kinds
static void MakeTri(float v[9]) {
    const int kind = static_cast<int>(g_rng() % 6);
    for (int i = 0; i < 9; i++) v[i] = Rand(-4.0f, 4.0f);
    if (kind == 1) // a line: its third point on the edge of the others
        for (int k = 0; k < 3; k++) v[6 + k] = v[k] + 0.5f * (v[3 + k] - v[k]);
    if (kind == 2) // small, its determinant around the limit
        for (int i = 3; i < 9; i++) v[i] = v[i % 3] + Rand(-1.0f, 1.0f) * 1e-6f;
    if (kind == 3) // on the grid, as the walls and floors are: exact zeros of both signs
        for (int i = 0; i < 9; i++) v[i] = std::floor(v[i]) * (g_rng() % 2 ? 1.0f : -1.0f) * (g_rng() % 4 ? 1.0f : 0.0f);
    if (kind == 4) v[g_rng() % 9] = Special();
    if (kind == 5) // upright
        v[3] = v[0], v[5] = v[2], v[7] = v[1];
}
static void Point(const float* v, float p[3]) { // near the triangle's plane or anywhere
    const float a = Rand(-0.2f, 1.2f), b = Rand(-0.2f, 1.2f);
    for (int k = 0; k < 3; k++) p[k] = g_rng() % 8 ? v[k] + a * (v[3 + k] - v[k]) + b * (v[6 + k] - v[k]) : Rand(-4.0f, 4.0f);
}
static void Triangles() {
    long hits = 0, refused = 0;
    for (int i = 0; i < 3000000; i++) {
        float v[9], a[3], b[3], d[3];
        MakeTri(v);
        for (float& x : a) x = Rand(-4.0f, 4.0f);
        Point(v, b);
        if (g_rng() % 64 == 0) a[g_rng() % 3] = Special();
        for (int k = 0; k < 3; k++) d[k] = (b[k] - a[k]) * 1.5f;
        if (g_rng() % 16 == 0) d[g_rng() % 3] = -0.0f;
        RtLampProxy::Tri t;
        std::memcpy(t.v, v, sizeof t.v);
        const bool now = RtLampProxy::SegTri(a, d, t, 0.001f, 0.999f);
        Check(now == StdAbs::SegTri(a, d, v, 0.001f, 0.999f), "SegTri differs");
        hits += now, refused += !now;
    }
    std::printf("SegTri: %ld hits, %ld without\n", hits, refused);
    Check(hits > 100000 && refused > 100000, "SegTri: both answers are covered");
    long found = 0, none = 0;
    for (int i = 0; i < 40000; i++) {
        const size_t n = g_rng() % 40;
        std::vector<float> tris(9 * n + 9);
        RtLampProxy::Mesh m;
        for (size_t k = 0; k < n; k++) {
            MakeTri(&tris[9 * k]);
            RtLampProxy::Tri t;
            std::memcpy(t.v, &tris[9 * k], sizeof t.v);
            m.tris.push_back(t);
        }
        float a[3], b[3], t0 = 0, t1 = 0;
        for (float& x : a) x = Rand(-5.0f, 5.0f);
        for (float& x : b) x = Rand(-5.0f, 5.0f);
        if (g_rng() % 32 == 0) b[g_rng() % 3] = a[g_rng() % 3];
        const int now = RtLampProxy::FirstHit(m, a, b, 0.01f, 0.01f, t0), ref = StdAbs::FirstHit(tris.data(), n, a, b, 0.01f, 0.01f, t1);
        Check(now == ref && Bits(t0) == Bits(t1), "FirstHit differs");
        (now >= 0 ? found : none)++;
    }
    std::printf("FirstHit: %ld with a triangle, %ld without\n", found, none);
    Check(found > 1000 && none > 1000, "FirstHit: both answers are covered");
}
static void Anchors() {
    long found = 0, none = 0, kept = 0, learned = 0;
    for (int run = 0; run < 400; run++) {
        FoliageVertexLamps::EyeAnchors now;
        StdAbs::AnchorsReset();
        std::vector<std::array<float, 4>> places;
        const auto scale = [&](float near1) {
            const int kind = static_cast<int>(g_rng() % 8);
            return kind == 0 ? Special() : kind < 4 ? near1 + Rand(-0.002f, 0.002f) : kind == 4 ? near1 + 1e-3f : kind == 5 ? near1 - 1e-3f : near1;
        };
        for (int i = 0; i < 300; i++) {
            std::array<float, 4> p = {Rand(-10.0f, 10.0f), Rand(-1.0f, 3.0f), Rand(-10.0f, 10.0f), Rand(0.5f, 1.5f)};
            if (!places.empty() && g_rng() % 2) p = places[g_rng() % places.size()], p[3] = scale(p[3]); // (a place again, another scale)
            const uint32_t mesh = g_rng() % 2;
            const size_t before = now.Count();
            now.Learn(mesh, p[3], p.data()), StdAbs::Learn(mesh, p[3], p.data());
            Check(now.Count() == StdAbs::Count(), "Learn differs");
            (now.Count() == before ? kept : learned)++;
            places.push_back(p);
        }
        for (int i = 0; i < 300; i++) {
            const int n = 1 + static_cast<int>(g_rng() % 9);
            const float eye[3] = {Rand(-3.0f, 3.0f), Rand(0.0f, 3.0f), Rand(-3.0f, 3.0f)}, drift[3] = {Rand(-1.0f, 1.0f), Rand(-0.2f, 0.2f), Rand(-1.0f, 1.0f)};
            float scales[9] = {}, rel[9][3] = {}, o0[3] = {}, o1[3] = {};
            for (int k = 0; k < n; k++) {
                const auto& p = places[g_rng() % places.size()];
                scales[k] = scale(p[3]);
                for (int c = 0; c < 3; c++) rel[k][c] = p[c] - eye[c] + drift[c];
            }
            const uint32_t mesh = g_rng() % 2;
            const bool a = now.Offset(mesh, scales, rel, n, eye, o0), b = StdAbs::Offset(mesh, scales, rel, n, eye, o1);
            Check(a == b && !std::memcmp(o0, o1, sizeof o0), "Offset differs");
            (a ? found : none)++;
        }
    }
    std::printf("learned places: %ld new, %ld known; offsets: %ld found, %ld not\n", learned, kept, found, none);
    Check(learned > 1000 && kept > 1000 && found > 1000 && none > 1000, "learned places: every answer is covered");
}
int main() {
    Comparisons();
    Triangles();
    Anchors();
    std::printf("%ld checks, %ld failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
