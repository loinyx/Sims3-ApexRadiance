// Handmade trees, grown here: the twigs of a species (painted, every leaf on its own) are set round the ends of whatever branches
// the game's plant has, so every size of a tree the game holds gets them, not only the ones seen before.
#pragma once
static const uint32_t TREE = 0x40000000; // group of a skin whose plants are grown; the low bits number the species
struct Species {
    float total[4], length[4]; /* twigs in all, twig length / height: near, middle, far, shadow */
    float share[2];            /* how many turning twigs: plain clumps, turning clumps */
    float turn[2];             /* v range of the picture that shows turning leaves */
    float tone, shrink;
};
struct V3 {
    float x, y, z;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V3 Nz(V3 a) {
    const float l = sqrtf(Dot(a, a));
    return l > 1e-9f ? a * (1 / l) : V3{0, 1, 0};
}
struct Card {
    V3 p;
    float s, v;
    short t4[2];
};
struct Tree {
    uint32_t species, hash;
    std::vector<Card> c;
    V3 mid;
    float H, top, low;
};
struct Rnd {
    uint32_t s;
    float U() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (s >> 8) / 16777216.f;
    }
    float U(float a, float b) { return a + (b - a) * U(); }
    float N(float d) {
        float r = 0;
        for (int i = 0; i < 6; i++) r += U();
        return (r - 3) * 1.4142f * d;
    }
    V3 N3(float d) {
        const float a = N(d), b = N(d), c = N(d);
        return {a, b, c};
    }
};
static float Clip(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
// the flat clumps of the first plant in a buffer of the game (40-byte leaf vertices); false if it holds anything else
static bool ReadCards(const BYTE* p, UINT verts, Tree& t) {
    t.c.clear();
    float lo = 1e9f, hi = -1e9f;
    V3 sum = {0, 0, 0};
    for (UINT i = 0; i + 4 <= verts; i += 4) {
        const BYTE* q = p + i * 40;
        if (q[35]) break;
        int seen = 0;
        float v0 = 0;
        for (int k = 0; k < 4; k++) {
            const BYTE* r = q + k * 40;
            if (r[34] > 3 || r[35]) return false;
            seen |= 1 << r[34];
            v0 += ((const short*)(r + 12))[1] / 16384.f * .25f;
        }
        if (seen != 15) return false;
        const short *a = (const short*)q, *b = (const short*)(q + 16);
        if (!a[3] || !b[3]) return false;
        Card c;
        c.p = {a[0] / (float)a[3], a[1] / (float)a[3], a[2] / (float)a[3]};
        c.s = b[0] / (float)b[3];
        c.v = v0 - floorf(v0);
        memcpy(c.t4, q + 36, 4);
        if (!(c.s > .02f && c.s < 20)) return false;
        t.c.push_back(c);
        sum = sum + c.p;
        lo = c.p.y < lo ? c.p.y : lo;
        hi = c.p.y > hi ? c.p.y : hi;
    }
    if (t.c.size() < 8 || t.c.size() > 2000 || hi < .2f) return false;
    const float n = 1.f / t.c.size();
    t.low = lo;
    t.top = hi;
    t.H = hi;
    t.mid = {sum.x * n, lo + .30f * (hi - lo), sum.z * n};
    return true;
}
static const int kRows[4] = {3, 3, 2, 2};
static const int kBoughs = 5;
static int Boughs(float shrink, int lv) { return shrink < 0 && lv < 2 ? kBoughs : 0; } /* wood only where it can be seen: not far off, not in shadows */
static float Hash01(uint32_t x) {
    x = x * 2654435761u ^ 0x9E3779B9u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    return (x & 0xFFFFFF) / 16777216.f;
}
static UINT Twigs(const Tree& t, const Species& s, int lv) {
    const int n = (int)t.c.size(), k = (int)(s.total[lv] / n + .5f);
    const int least[4] = {6, 4, 3, 2};
    UINT K = k < least[lv] ? least[lv] : k;
    while (K > 1 && (K + Boughs(s.shrink, lv)) * n * kRows[lv] * 3 > 65000) K--;
    return K;
}
static void TreeSize(const Tree& t, const Species& s, int lv, uint32_t& nv, uint32_t& ni) {
    const UINT m = (Twigs(t, s, lv) + Boughs(s.shrink, lv)) * (UINT)t.c.size();
    nv = m * kRows[lv] * 3;
    ni = m * (kRows[lv] - 1) * 4;
}
// vertices (36 bytes), triangles, wind group per vertex: the layout of the model file
static void GrowTree(const Tree& t, const Species& s, int lv, std::vector<BYTE>& out) {
    uint32_t nv, ni;
    TreeSize(t, s, lv, nv, ni);
    out.assign(nv * 36 + ni * 6 + nv, 0);
    const bool fir = s.shrink < 0; /* evergreens: boughs reach out from the trunk instead of round every clump; 2 x (lift+10) is added to the shrink */
    const int lif = fir ? (int)(-s.shrink / 2) : 0;
    const float lift = fir ? (lif - 10) * .1f : 0;
    const bool column = !fir && s.shrink > 1;
    const float shrink = fir      ? -s.shrink - 2 * lif
                         : column ? s.shrink - 1
                                  : s.shrink; /* hedges and columns look outwards at every height, not from one middle */
    const int K = (int)Twigs(t, s, lv), R = kRows[lv];
    const bool cast = lv == 3;
    std::vector<V3> P(nv);
    const V3 up = {0, 1, 0};
    Rnd g = {0x9E3779B9u ^ (uint32_t)(lv * 7919 + 1)};
    size_t at = 0;
    WORD* ix = (WORD*)(out.data() + nv * 36);
    BYTE* wg = out.data() + nv * 36 + ni * 6;
    float most = .01f;
    // Twig by twig, every clump in turn, the bigger ones first: any leading part of the list is the same tree, only thinner, so that
    // a tree can get simpler with distance without a leaf changing its place.
    const int n = (int)t.c.size();
    std::vector<float> A0(n), To(n);
    for (int k = 0; k < n; k++) {
        A0[k] = g.U(0, 6.2832f);
        To[k] = g.U(.72f, 1.14f);
    }
    float rmax = 0;
    for (auto& c : t.c) {
        const float ax = c.p.x - t.mid.x, az = c.p.z - t.mid.z;
        rmax = fmaxf(rmax, sqrtf(ax * ax + az * az));
    }
    const bool pointed = t.top - t.low > rmax * 1.7f; // not the low, spreading ones
    int hop = (int)(K * .618f + .5f);
    auto gcd = [](int a, int b) {
        while (b) {
            const int c = a % b;
            a = b;
            b = c;
        }
        return a;
    };
    while (hop < 1 || (K > 1 && gcd(hop, K) != 1)) hop++;
    int skip = (int)(n * .382f) | 1;
    while (gcd(skip, n) != 1) skip++;
    for (int jj = -Boughs(s.shrink, lv); jj < K; jj++)
        for (int kk = 0; kk < n; kk++) {
            const bool wood = jj < 0;
            const size_t k = (size_t)kk * skip % n;
            const int j = wood ? jj + kBoughs : (int)((long long)jj * hop % K);
            const float rank = wood ? 0 : (jj * (float)n + kk) / ((float)K * n);
            {
                const Card& c = t.c[k];
                V3 rel = c.p - t.mid;
                if (fir) {
                    const float f0 = Clip((c.p.y - t.low) / fmaxf(.01f, t.top - t.low), 0, 1);
                    rel.y = sqrtf(rel.x * rel.x + rel.z * rel.z) * .35f + f0 * f0 * f0 * c.s * .8f + .001f;
                } else if (column)
                    rel.y = c.p.y > t.top - c.s * .5f ? c.s * .45f : 0;
                const V3 oc = Nz({rel.x, rel.y * .9f, rel.z}), loc = Nz(rel), e1 = Nz(Cross(oc, {.13f, .31f, .94f})), e2 = Cross(oc, e1);
                const float a0 = A0[k], tone = To[k];
                const bool turning = c.v >= s.turn[0] && c.v <= s.turn[1];
                {
                    const float y = 1 - (j + .5f) / K * 1.55f, a = j * 2.39996f + a0, r = sqrtf(y * y < 1 ? 1 - y * y : 0);
                    V3 d = Nz(e1 * (r * cosf(a)) + e2 * (r * sinf(a)) + oc * (y * .9f + .12f) + g.N3(.16f));
                    V3 base = c.p + (d * g.U(.02f, .30f) - oc * .08f) * c.s;
                    const float L = s.length[lv] * t.H * g.U(.80f, 1.18f) * (cast ? 1 : 1.34f - .54f * rank) *
                                    (fir && pointed ? 1 - .45f * Clip((c.p.y - (t.top - (t.top - t.low) * .30f)) / ((t.top - t.low) * .30f + .01f), 0, 1) : 1),
                                wd = L * (fir ? .80f : .98f);
                    V3 fl = {0, 0, 0};
                    if (fir) { // every twig grows from a bough, every bough from the trunk: nothing hangs in the air
                        const int bo = wood ? j : j % kBoughs;
                        const float w0 = Hash01(kk * 13 + bo * 5 + 1) * 2 - 1, w1 = Hash01(kk * 7 + bo * 11 + 2) * 2 - 1, w2 = Hash01(kk * 3 + bo * 17 + 3);
                        V3 o = {rel.x, 0, rel.z};
                        const float ro = sqrtf(o.x * o.x + o.z * o.z), az = bo * 2.39996f + a0;
                        o = ro > c.s * .25f ? o * (1 / ro) : V3{cosf(az), 0, sinf(az)};
                        {
                            const float q = w0 * .55f, cq = cosf(q), sq = sinf(q);
                            o = {o.x * cq - o.z * sq, 0, o.x * sq + o.z * cq};
                        }
                        const V3 si = {-o.z, 0, o.x};
                        const float lay = ((bo + .5f) / kBoughs * 2 - 1) * .72f + w1 * .10f,
                                    hy = pointed ? Clip((c.p.y + lay * c.s - (t.top - (t.top - t.low) * .36f)) / ((t.top - t.low) * .36f + .01f), 0, 1) : 0,
                                    na = 1 - .88f * hy, ax = c.p.x - t.mid.x, az_ = c.p.z - t.mid.z;
                        V3 mid0 = c.p - V3{ax, 0, az_} * (.7f * hy) + (si * (w0 * .45f * na) + up * lay) * c.s;
                        if (pointed && lift < .7f) {
                            const float ring = t.H * .058f, y0 = (mid0.y - t.low) / ring, y1 = floorf(y0 + .5f);
                            mid0.y = t.low + ring * (y0 + (y1 - y0) * .72f * Clip(1 - 2.2f * hy, 0, 1));
                        } /* the boughs of a year stand in one ring round the trunk: layers */
                        const float li = lift + 1.5f * hy * hy * hy, reach = (c.s * (.62f + .26f * w2) * na + L * .15f) * (li > .7f ? .55f : 1);
                        const V3 e0 = mid0 + o * reach + up * (li * reach * .55f - .10f * reach),
                                 in0 = {t.mid.x, pointed ? mid0.y - (li - .12f) * (ro + reach) * .35f : mid0.y - (mid0.y - t.low) * .75f, t.mid.z};
                        // the bough: from the trunk by way of the clump's middle to its end
                        auto at_ = [&](float u) {
                            return in0 * ((1 - u) * (1 - u)) + (mid0 - in0 * .25f - e0 * .25f) * (2 * u * (1 - u)) * 2.f + e0 * (u * u);
                        };
                        auto dir_ = [&](float u) { return Nz(at_(u + .03f) - at_(u - .03f)); };
                        const float whole = sqrtf(Dot(e0 - in0, e0 - in0)) + .01f, from = Clip(1 - 3.0f * c.s / whole, .05f, .66f);
                        if (wood) {
                            for (int i = 0; i < R; i++) {
                                const float u = i / (float)(R - 1), q = .02f + .97f * u;
                                const V3 m = at_(q), dd = dir_(q);
                                const V3 x = Nz(Cross(up + o * .4f, dd)), n0 = Nz(Cross(dd, x));
                                const float wd2 = li > .7f ? 0 : t.H * (pointed ? .0015f : .0012f) * (1 - .85f * u);
                                for (int z = -1; z <= 1; z++) {
                                    V3 p = m + x * (wd2 * z) - n0 * (z ? wd2 * .8f : 0) - up * (L * .10f * u);
                                    if (cast) p = t.mid + (p - t.mid) * shrink;
                                    const V3 n = Nz(n0 + x * (.6f * z));
                                    BYTE* q2 = out.data() + at * 36;
                                    P[at] = p;
                                    most = fmaxf(most, fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z))));
                                    q2[8] = (BYTE)Clip((n.x + 1) * 127 + .5f, 0, 254);
                                    q2[9] = (BYTE)Clip((n.y + 1) * 127 + .5f, 0, 254);
                                    q2[10] = (BYTE)Clip((n.z + 1) * 127 + .5f, 0, 254);
                                    q2[11] = (BYTE)Clip(127.5f + 127 * Clip(1.9f / t.H, .08f, .5f) * powf(Clip(p.y / t.H, 0, 1), 1.3f), 127, 250);
                                    short* h = (short*)(q2 + 12);
                                    h[0] = (short)((.75f + .1f * z) * 16384);
                                    h[1] = (short)((.6f + .3f * u) * 16384);
                                    h[2] = h[3] = 0;
                                    h[4] = (short)(Clip(.20f + .16f * u, .1f, 1) * s.tone * 16382);
                                    h[5] = 16382;
                                    h[6] = h[7] = h[8] = 0;
                                    h[9] = 32765;
                                    memcpy(q2 + 32, c.t4, 4);
                                    wg[at++] = 0;
                                }
                            }
                            const WORD first = (WORD)(at - R * 3);
                            for (int i = 0; i < R - 1; i++)
                                for (int z = 0; z < 2; z++) {
                                    const WORD b = (WORD)(first + i * 3 + z);
                                    *ix++ = b;
                                    *ix++ = b + 1;
                                    *ix++ = b + 4;
                                    *ix++ = b;
                                    *ix++ = b + 4;
                                    *ix++ = b + 3;
                                }
                            continue;
                        }
                        const int row = j / kBoughs, rows = (K + kBoughs - 1) / kBoughs;
                        const float u = from + (1 - from) * (row + .6f) / rows, out_ = (u - from) / (1 - from);
                        const int sg = row % 3 == 2 ? 0 : (row + bo) % 2 ? 1 : -1;
                        const V3 dd = dir_(Clip(u, .05f, .96f)), sd = Nz(Cross(dd, up));
                        const float turn = sg * (1.05f - .55f * out_) + g.U(-.16f, .16f), rise = sg ? g.U(-.10f, .20f) : g.U(.10f, .40f);
                        d = Nz(dd * cosf(turn) + sd * sinf(turn) + up * (rise + lift * .35f * (1 - out_)));
                        base = at_(fminf(u, .985f));
                        fl = Nz(up * .80f + o * (.50f + .3f * fmaxf(0, lift)) + sd * (sg * .12f) + g.N3(.13f));
                        if (li > .7f) fl = Nz(o + up * .15f + g.N3(.2f));
                    }
                    V3 f = fir ? fl : Nz(up * (column ? .30f : .62f) + oc * (column ? 1.f : .72f) + g.N3(.30f));
                    d = Nz(d - f * (Dot(d, f) * .72f));
                    const V3 x = Nz(Cross(f, d));
                    f = Cross(d, x);
                    const float dro = g.U(.25f, .75f), fold = g.U(.16f, .34f), shade = g.U(.84f, 1.10f) * tone, sway = g.U(.8f, 1.2f);
                    const bool tn = g.U() < s.share[turning];
                    const int cell = tn ? 2 : g.U() < .5f ? 0 : 1;
                    const float ou = cell == 1 ? .5f : 0, ov = cell == 2 ? .5f : 0;
                    const BYTE group = (BYTE)(3 * (int)(g.U() * 2.999f));
                    const V3 in = base + d * (L * .5f) - c.p;
                    const float ao = Clip(.94f + .16f * Clip(Dot(in, oc) / c.s, -.4f, .6f), .82f, 1.06f) * shade * s.tone;
                    const UINT first = (UINT)at;
                    for (int i = 0; i < R; i++) {
                        const float v = i / (float)(R - 1);
                        const V3 mid = base + d * (L * v * (1 - .10f * dro * v)) - up * (dro * v * v * .42f * L) + f * (sinf(v * 5 + j) * .02f * L);
                        for (int u = -1; u <= 1; u++) {
                            V3 p = mid + x * (wd * .5f * u) - f * ((u ? 1 : 0) * fold * wd * .5f);
                            if (cast) p = t.mid + (p - t.mid) * shrink - up * (.03f * (t.top - t.low));
                            const V3 n = Nz(f * .55f + loc * .60f + x * (.22f * u) + d * ((v - .4f) * .18f));
                            BYTE* q = out.data() + at * 36;
                            P[at] = p;
                            const float m = fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z)));
                            if (m > most) most = m;
                            q[8] = (BYTE)Clip((n.x + 1) * 127 + .5f, 0, 254);
                            q[9] = (BYTE)Clip((n.y + 1) * 127 + .5f, 0, 254);
                            q[10] = (BYTE)Clip((n.z + 1) * 127 + .5f, 0, 254);
                            q[11] =
                                (BYTE)Clip(127.5f + 127 * Clip(1.9f / t.H, .08f, .5f) * powf(Clip(p.y / t.H, 0, 1), 1.3f) * sway * (1 + .35f * v), 127, 250);
                            short* h = (short*)(q + 12);
                            h[0] = (short)((ou + (.5f + .494f * u) * .5f) * 16384);
                            h[1] = (short)((ov + (.994f - .988f * v) * .5f) * 16384);
                            h[2] = h[3] = 0;
                            h[4] = (short)(Clip(ao * (.84f + .20f * v), .10f, 1.15f) * 16382);
                            h[5] = 16382;
                            h[6] = h[7] = h[8] = 0;
                            h[9] = 32765;
                            memcpy(q + 32, c.t4, 4);
                            wg[at++] = group;
                        }
                    }
                    for (int i = 0; i < R - 1; i++)
                        for (int z = 0; z < 2; z++) {
                            const WORD b = (WORD)(first + i * 3 + z);
                            *ix++ = b;
                            *ix++ = b + 1;
                            *ix++ = b + 4;
                            *ix++ = b;
                            *ix++ = b + 4;
                            *ix++ = b + 3;
                        }
                }
            }
        }
    const float w = floorf(fminf(10000, 32000 / most));
    for (size_t i = 0; i < at; i++) {
        short* q = (short*)(out.data() + i * 36);
        q[0] = (short)lrintf(P[i].x * w);
        q[1] = (short)lrintf(P[i].y * w);
        q[2] = (short)lrintf(P[i].z * w);
        q[3] = (short)w;
    }
}

// Real flowers on grown plants: one modelled bloom of the kind, set wherever the outside of the plant is, looking outwards and up.
struct BloomV {
    float p[3], n[3], u, v, ao;
};
struct Bloom {
    float many, plain, size, up, gap;
    std::vector<BloomV> v[2];
    std::vector<WORD> x[2];
}; // blooms to a clump whose picture shows flowers, to another; radius / clump size; how much they look up; how far apart
struct Spot {
    V3 p, n;
    float r;
    int card;
};
static std::vector<Spot> BloomSpots(const Tree& t, const Species& s, const Bloom& b) {
    std::vector<Spot> o;
    Rnd g = {0x51ED270Bu};
    const V3 up = {0, 1, 0};
    const int n = (int)t.c.size();
    if (b.many <= 0 && b.plain <= 0) return o;
    size_t most = b.v[0].size() ? 62000 / b.v[0].size() : 0;
    if (most > 900) most = 900;
    for (int round = 0; round < 14; round++)
        for (int kk = 0; kk < n; kk++) {
            if (o.size() >= most) return o;
            const Card& c = t.c[kk];
            const float want = c.v >= s.turn[0] && c.v <= s.turn[1] ? b.many : b.plain;
            const float rest = want - round;
            if (rest <= 0 || (rest < 1 && g.U() > rest)) continue;
            for (int tries = 0; tries < 7; tries++) {
                const V3 rel = c.p - t.mid, oc = Nz({rel.x, rel.y * .9f, rel.z});
                const bool hang = b.up < -1;
                const V3 d =
                    Nz(V3{oc.x * .75f, oc.y * (hang ? .30f : .75f), oc.z * .75f} + up * (hang ? -.05f : .30f * b.up + .10f) + g.N3(hang ? .34f : .42f));
                const V3 p = c.p + d * (c.s * g.U(hang ? .46f : .43f, hang ? .58f : .56f));
                if (p.y < .04f * t.H) continue;
                bool in = false;
                for (int i = 0; i < n && !in; i++) {
                    if (i == kk) continue;
                    const V3 q = t.c[i].p - p;
                    const float a = Dot(q, d);
                    if (a > t.c[i].s * .16f) {
                        const V3 z = q - d * a;
                        in = Dot(z, z) < t.c[i].s * t.c[i].s * .16f;
                    }
                }
                if (in) continue;
                const float r = b.size * c.s * g.U(.84f, 1.14f);
                for (auto& q : o) {
                    const V3 z = q.p - p;
                    const float w = (q.r + r) * b.gap;
                    if (Dot(z, z) < w * w) {
                        in = true;
                        break;
                    }
                }
                if (in) continue;
                o.push_back({p, hang ? Nz(up * -1.f + d * .22f + g.N3(.12f)) : Nz(d * .8f + up * (.45f * b.up) + g.N3(.15f)), r, kk});
                break;
            }
        }
    return o;
}
static void GrowBlooms(const Tree& t, const Species& s, const Bloom& b, int lod, std::vector<BYTE>& out) {
    const auto S = BloomSpots(t, s, b);
    const auto& V = b.v[lod];
    const auto& X = b.x[lod];
    const uint32_t nv = (uint32_t)(S.size() * V.size()), ni = (uint32_t)(S.size() * X.size() / 3);
    out.assign((size_t)nv * 36 + (size_t)ni * 6 + nv, 0);
    std::vector<V3> P(nv);
    WORD* ix = (WORD*)(out.data() + (size_t)nv * 36);
    BYTE* wg = out.data() + (size_t)nv * 36 + (size_t)ni * 6;
    float most = .01f;
    size_t at = 0;
    Rnd g = {0x2545F491u};
    for (auto& o : S) {
        const Card& c = t.c[o.card];
        const V3 loc = Nz(c.p - t.mid);
        V3 x = Nz(Cross(o.n, {.31f, .2f, .93f})), z = Cross(o.n, x);
        const float a = g.U(0, 6.2832f), shade = g.U(.90f, 1.08f), sway = g.U(.95f, 1.15f);
        const V3 e = x * cosf(a) + z * sinf(a), h = Cross(o.n, e);
        const BYTE group = (BYTE)(3 * (int)(g.U() * 2.999f));
        const size_t first = at;
        for (auto& q : V) {
            const V3 p = o.p + (e * q.p[0] + o.n * q.p[1] + h * q.p[2]) * o.r, n = Nz((e * q.n[0] + o.n * q.n[1] + h * q.n[2]) * .75f + loc * .35f);
            P[at] = p;
            const float m = fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z)));
            if (m > most) most = m;
            BYTE* w = out.data() + at * 36;
            w[8] = (BYTE)Clip((n.x + 1) * 127 + .5f, 0, 254);
            w[9] = (BYTE)Clip((n.y + 1) * 127 + .5f, 0, 254);
            w[10] = (BYTE)Clip((n.z + 1) * 127 + .5f, 0, 254);
            w[11] = (BYTE)Clip(127.5f + 127 * Clip(1.9f / t.H, .08f, .5f) * powf(Clip(o.p.y / t.H, 0, 1), 1.3f) * sway * 1.2f, 127, 250);
            short* k = (short*)(w + 12);
            k[0] = (short)(q.u * 16384);
            k[1] = (short)(q.v * 16384);
            k[4] = (short)(Clip(q.ao * shade * powf(s.tone, .5f), .10f, 1.15f) * 16382);
            k[5] = 16382;
            k[9] = 32765;
            memcpy(w + 32, c.t4, 4);
            wg[at++] = group;
        }
        for (WORD q : X) *ix++ = (WORD)(first + q);
    }
    const float w = floorf(fminf(10000, 32000 / most));
    for (size_t i = 0; i < at; i++) {
        short* q = (short*)(out.data() + i * 36);
        q[0] = (short)lrintf(P[i].x * w);
        q[1] = (short)lrintf(P[i].y * w);
        q[2] = (short)lrintf(P[i].z * w);
        q[3] = (short)w;
    }
}
