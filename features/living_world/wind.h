// A breeze: the plant shaders blend each vertex between its place and a place moved by one of three 3x3 matrices, by the share the
// vertex takes (0 at the ground).  The game only turns them about the trunk by 2 degrees; here they lean and sway with gusts.
#pragma once
static float g_sway = 1.f;
static std::unordered_map<void*, int> g_windAt;
static int g_curWind = -1;
// first register of the three matrices in a plant shader (mul r, p.y, c[K+1+a]; mad with c[K+a] and c[K+2+a]), or -1
static int WindRegister(const std::vector<uint32_t>& t) {
    using namespace LeafPatch;
    std::vector<Ins> v;
    if (!Parse(t, v)) return -1;
    auto rel = [&](const Ins& x, uint32_t k) -> int {
        for (uint32_t i = 2; i <= x.len; i++) {
            uint32_t s = t[x.at + i];
            if (Type(s) == 2 && (s & 0x2000)) {
                if ((int)Num(s) == (int)k && Sw(s) == 0xE4) return 1;
            }
            if (s & 0x2000) i++;
        }
        return 0;
    };
    for (size_t a = 0; a < v.size(); a++) {
        const Ins& x = v[a];
        if (x.op != 5 || Mask(t[x.at + 1]) != 7) continue;
        for (uint32_t i = 2; i <= x.len; i++) {
            uint32_t s = t[x.at + i];
            if (Type(s) == 2 && (s & 0x2000) && Sw(s) == 0xE4 && Num(s) >= 1) {
                const uint32_t K = Num(s) - 1;
                int f = 0, l = 0;
                for (size_t b = a + 1; b < v.size() && b < a + 48; b++)
                    if (v[b].op == 4) {
                        f |= rel(v[b], K);
                        l |= rel(v[b], K + 2);
                    }
                if (f && l) return (int)K;
            }
            if (s & 0x2000) i++;
        }
    }
    return -1;
}
// who: any number that is the same for one plant every frame; strength: 1 for a normal breeze
// top: the share the plant's top takes; far: how far a storm bends it, as a part of its height
static void Breeze(IDirect3DDevice9* d, int K, float who, float strength, float top = .5f, float far_ = .13f) {
    const double t = g_windT; // runs faster in a storm
    struct Key {
        float who, s, top, f, st;
        bool operator==(const Key& o) const { return who == o.who && s == o.s && top == o.top && f == o.f && st == o.st; }
    };
    struct Hash {
        size_t operator()(const Key& k) const {
            uint32_t h = 2166136261u, x[5];
            memcpy(x, &k, 20);
            for (uint32_t v : x) {
                h ^= v;
                h *= 16777619u;
                h ^= h >> 15;
            }
            return h;
        }
    };
    struct Row {
        float m[36];
    };
    extern UINT WindNo();
    static std::unordered_map<Key, Row, Hash> known;
    static UINT no = 0;
    if (no != WindNo() || known.size() > 4000) {
        no = WindNo();
        known.clear();
    }
    const Key key = {who, strength, top, far_, g_storm};
    {
        auto i = known.find(key);
        if (i != known.end()) {
            d->SetVertexShaderConstantF(K, i->second.m, 9);
            return;
        }
    }
    float m[36] = {};
    const float a = g_sway * strength * (1 + .5f * g_storm * g_gust + 1.1f * g_wild);
    const float bend = g_storm > 0 ? g_storm * g_gust * (1 + 1.35f * g_wild) * std::min(1.5f, .4f + .6f * g_sway) * far_ / std::max(.07f, top)
                                   : 0; // in a storm all lean the way the wind blows, and whip back
    for (int i = 0; i < 3; i++) {
        const double p = who * 6.2832 + i * .95, p0 = who * 6.2832;
        const float gust = (float)(.55 + .30 * sin(t * .43 + p * .35) + .15 * sin(t * .97 + 1.3 + p * .2)); // comes and goes over ~15 s
        const float lean = a * gust * (float)(.050 + .085 * sin(t * 1.75 + p) + .026 * sin(t * 3.9 + p * 1.7)),
                    side = a * gust * (float)(.036 * sin(t * 1.31 + p * 1.4 + .8) + .013 * sin(t * 4.7 + p));
        const float lean_ = lean + bend * (float)(.55 + .36 * sin(t * 1.15 + p0) + .17 * sin(t * 2.7 + p0 * 1.7) + .10 * sin(t * 5.1 + i * 2.1 + p0)),
                    side_ = side + bend * (float)(.20 * sin(t * 1.45 + p0 * 1.3) + .09 * sin(t * 4.4 + i * 1.9 + p0));
        const float turn = a * gust * (float)(.044 * sin(t * 1.52 + p * 1.2) + .012 * sin(t * 3.3 + p)),
                    open = a * gust * (float)(.024 * sin(t * 1.13 + p + 2.1));
        float* r = m + 12 * i;
        r[0] = 1 + open;
        r[2] = turn;
        r[4] = WINDX * lean_ - WINDZ * side_;
        r[5] = 1 - std::min(.6f, .5f * (lean_ * lean_ + side_ * side_) * std::min(1.f, top)) * g_storm; /* what bends over also comes down a little */
        r[6] = WINDZ * lean_ + WINDX * side_;
        r[8] = -turn;
        r[10] = 1 + open * .7f;
    }
    memcpy(known[key].m, m, sizeof m);
    d->SetVertexShaderConstantF(K, m, 9);
}
