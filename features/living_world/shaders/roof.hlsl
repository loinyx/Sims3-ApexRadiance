// Damage painted on the roof's own surface.  All places are those of the lot (metres), so nothing swims when the camera moves.
row_major float4x4 V : register(c0);
void RoofVS(float4 p
            : POSITION, float3 n
            : NORMAL, float3 uv
            : TEXCOORD0, out float4 o
            : POSITION, out float3 L
            : TEXCOORD0, out float4 N
            : TEXCOORD1, out float2 t
            : TEXCOORD2, out float4 S
            : TEXCOORD3) {
    L = p.xyz;
    N = float4(n, uv.z);
    t = uv.xy;
    o = float4(dot(float4(L, 1), V[0]), dot(float4(L, 1), V[1]), dot(float4(L, 1), V[2]), dot(float4(L, 1), V[3]));
    S = o;
}
// what the roof is covered with, as 4 x 4 plain colours: by it a new covering is known
void SigVS(float4 p : POSITION, out float4 o : POSITION, out float2 t : TEXCOORD0) {
    o = float4(p.xy, 0, 1);
    t = p.zw;
}
sampler2D Roof : register(s0);  // what the roof is covered with
sampler2D Pic : register(s1);   // the picture with the roof as the game has just drawn it: from it comes the light
sampler2D Noise : register(s2); // the hand drawn earth: grain for wood and felt
float4 Hit[2] : register(c0);   // place, radius (0: no hole)
float4 Dir[2] : register(c2);   // the way each trunk came (x,z)
float4 Eye : register(c4);      // the eye, how much was torn off elsewhere
float4 Way : register(c5);      // 1/size of the picture, seed, wet
float4 Fall : register(c6);     // z: 0..1 how far the damage has come
float h1(float2 p) {
    float3 q = frac(float3(p.x, p.y, p.x) * .1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}
float vn(float2 p) {
    float2 i = floor(floor(p) + .5), f = saturate(p - i);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(h1(i), h1(i + float2(1, 0)), f.x), lerp(h1(i + float2(0, 1)), h1(i + float2(1, 1)), f.x), f.y);
}
static const float ROW = .185, TAB = .31;
float dens(float3 P) { // the share of the shingles that is gone here
    float2 q = P.xz + P.y * float2(.37, .61) + Way.z;
    float big = vn(q * .42), mid = vn(q * 1.35 + 7);
    float W = min(Eye.w, 1);
    float d = saturate((big * .68 + mid * .32 - .60) * 5.5) * .88 * W + .010 * W;
    d = max(d, saturate((big * .68 + mid * .32 - .37) * 4.8) * .97 * saturate(Eye.w - 1)); // above 1: a tornado went over it
    for (int i = 0; i < 2; i++)
        if (Hit[i].w > 0) {
            float3 v = P - Hit[i].xyz;
            float a = length(v) / Hit[i].w;
            float along = dot(v.xz, Dir[i].xy);
            float side = length(v.xz - Dir[i].xy * along);
            d = max(d, saturate(1.55 - a * .80));
            d = max(d, .80 * min(Eye.w, 1) * saturate(1.75 - a * .42) * saturate(.25 + mid * 1.1));
            d = max(d, .72 * saturate(1 - side / (Hit[i].w * .95)) * step(-Hit[i].w * 2.6, along) * step(along, Hit[i].w * 3.4));
        } // and the trunk scraped along
    return saturate(d);
}
float4 RoofPS(float3 L : TEXCOORD0, float4 N0 : TEXCOORD1, float2 uv : TEXCOORD2, float4 S : TEXCOORD3) : COLOR {
    float3 n = normalize(N0.xyz);
    clip(dot(Eye.xyz - L, n));
    float3 h = n.y > .995 ? float3(1, 0, 0) : normalize(cross(n, float3(0, 1, 0))), u = normalize(cross(h, n));
    if (u.y < 0) u = -u;
    float a0 = dot(L, h), s0 = dot(L, u), pl = dot(L, n);
    float3 base = n * pl;
    // the shingle this point lies in, those beside it, and the one above, whose lower edge covers this one's head
    float r = floor(floor(s0 / ROW) + .5), ts = frac(s0 / ROW), off = h1(float2(r, 3.1)) * TAB, aa = a0 + off, c = floor(floor(aa / TAB) + .5),
          ta = frac(aa / TAB);
    float key = round(N0.w) * 3.7 + Way.z;
#define GONE(cc, rr, of) (h1(float2((cc) + key, (rr) * 1.7 + key * .3)) < dens(base + h * (((cc) + .5) * TAB - (of)) + u * (((rr) + .5) * ROW)))
    bool me = GONE(c, r, off);
    float off1 = h1(float2(r + 1, 3.1)) * TAB, c1 = floor(floor((a0 + off1) / TAB) + .5);
    bool up = GONE(c1, r + 1, off1);
    bool lf = GONE(c - 1, r, off), rt = GONE(c + 1, r, off);
    float D = dens(L), fade = saturate(1.4 - .012 * S.w);
    float4 g = tex2D(Noise, float2(a0, s0) * .55), g2 = tex2D(Noise, float2(a0 * .35, s0 * 2.6)); // even grain; grain that runs along the boards
    // the light: what the game made of the covering, by what the covering is
    float2 p = (S.xy / S.w * float2(.5, -.5) + .5);
    float3 got = 0;
    float2 q = Way.xy * 2.5;
    got += tex2Dlod(Pic, float4(p, 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(1, .4), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-1, -.4), 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(.4, -1), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-.4, 1), 0, 0)).rgb;
    got *= .2;
    float3 cov = tex2Dlod(Roof, float4(uv, 0, 6)).rgb;
    float lc = dot(cov, float3(.3, .59, .11));
    float3 lit = got / max(lc, .10);
    float li = min(dot(lit, float3(.3, .59, .11)), 1.75);
    li = max(li, min(Fall.w, 1) * (.62 + .38 * saturate(dot(n, normalize(float3(.4, .8, -.3))))));
    lit = lerp(li.xxx, min(lit / max(lit.x + lit.y + lit.z, .01) * 3 * li, 1.9), .35);
    float3 col = 0;
    float alpha = 0;
    // felt, and the boards beneath it where that is torn too
    float seam = frac(s0 / .62), nail = 0;
    float3 felt = .115 + .10 * g.x + .035 * step(.955, seam);
    felt *= float3(1, 1.01, 1.05);
    float board = frac(s0 / .235), bn = floor(s0 / .235);
    float3 wood = lerp(float3(.330, .268, .200), float3(.270, .255, .235), saturate(h1(float2(bn, key + 2)) * .9 + (g.x - .5))) * (.50 + .72 * g2.x) *
                  (.80 + .34 * h1(float2(bn, key)));
    wood *= board < .045 ? .30 : 1;
    wood *= 1 + .40 * saturate(Eye.w - 1);
    {
        float2 w = float2(frac(a0 / .41) - .5, board - .5);
        nail = step(length(w * float2(.41, .235)), .008);
        wood *= 1 - .6 * nail;
    }
    float torn = saturate((D * .95 + .80 * (vn(float2(a0, s0) * 2.3 + 11) - .5) + .30 * (g.x - .5) - .70 + .30 * saturate(Eye.w - 1)) * 9);
    float3 bare = lerp(felt, wood, torn);
    bare *= 1 - .30 * torn * (1 - torn) * 4 * .6;
    if (me) {
        alpha = 1;
        col = bare;
        float sh = 1;
        if (!up) sh = min(sh, .34 + .66 * saturate((1 - ts) * ROW / .050));
        if (!lf) sh = min(sh, .55 + .45 * saturate(ta * TAB / .028));
        if (!rt) sh = min(sh, .62 + .38 * saturate((1 - ta) * TAB / .022));
        col *= sh;
    } else if (h1(float2(c * 1.3 + key, r + 9)) < D * .85) {
        alpha = .62 * (1 - ts) * (1 - ts) + .10;
        col = lerp(.05, .20, ts) * float3(1, 1, 1.02);
    } // loose ones stand up a little: dark below them
    // the hole
    float hole = 0;
    for (int i = 0; i < 2; i++)
        if (Hit[i].w > 0) {
            float3 v = L - Hit[i].xyz;
            float2 d = float2(dot(v, h), dot(v, u));
            float up_ = dot(v, n);
            float R = Hit[i].w;
            float2 fw = normalize(float2(dot(float3(Dir[i].x, 0, Dir[i].y), h), dot(float3(Dir[i].x, 0, Dir[i].y), u)) + 1e-4);
            d = float2(dot(d, fw) * .74, dot(d, float2(-fw.y, fw.x)) * 1.10);
            float e = length(d) / R + .34 * (vn(float2(a0, s0) * 2.1 + i * 5 + Way.z) - .5) + .20 * (vn(float2(a0 * 9, s0 * 3.2) + Way.z) - .5) +
                      saturate(abs(up_) * 2.5 - .35);
            if (e < 1) {
                alpha = 1;
                if (e < .60) {
                    hole = 1;
                    float3 w = normalize(L - Eye.xyz);
                    float va = dot(w, h), vs = dot(w, u), k = 1 / max(-dot(w, n), .16);
                    const float SP = .46, HW = .030, T0 = .022, T1 = .190;
                    float x0 = a0 + va * k * T0, x1 = a0 + va * k * T1, y0 = s0 + vs * k * T0;
                    float cell = floor(x0 / SP + .5), dx0 = x0 - cell * SP;
                    float br = h1(float2(cell, key + 4)), cut = vn(float2(cell * 3.7, Way.z)) * 1.3 - .65;
                    bool gap = br > .42 && abs(dot(L - Hit[i].xyz, u) - cut * R) < .24 * R + .07 * vn(float2(x0 * 40, cell));
                    float3 deep = float3(.030, .027, .025);
                    {
                        float t = 1.1 * k;
                        float2 f = float2(a0 + va * t, s0 + vs * t);
                        deep += float3(.050, .038, .036) * pow(vn(f * 5.5), 2);
                    } // the attic
                    float3 raf = float3(.42, .33, .225) * (.68 + .42 * tex2D(Noise, float2(y0 * .5, x0 * 3)).x);
                    col = deep;
                    if (!gap && abs(dx0) < HW) col = raf * .86;
                    else {
                        float cs = x1 > x0 ? ceil((x0 + HW) / SP) : floor((x0 - HW) / SP);
                        float edge = cs * SP + (x1 > x0 ? -HW : HW);
                        float hb = h1(float2(cs, key + 4)), ct = vn(float2(cs * 3.7, Way.z)) * 1.3 - .65;
                        float tt = (edge - a0) / ((abs(va) < 1e-3 ? 1e-3 : va) * k);
                        float yy = s0 + vs * k * tt;
                        bool gp = hb > .42 && abs(yy - s0 + dot(L - Hit[i].xyz, u) - ct * R) < .24 * R;
                        if (tt > T0 && tt < T1 && !gp) col = raf * lerp(.50, .16, (tt - T0) / (T1 - T0));
                    }
                    col *= .55 + .45 * saturate((.60 - e) * 7);
                } else if (e < .665)
                    col = float3(.52, .42, .29) * (.55 + .62 * g2.x) * (e > .645 ? .55 : 1); // splintered edge of the boards
                else if (e < .80)
                    col = wood * saturate(.55 + (e - .665) * 5);
                else if (!me)
                    alpha = 0;
            }
        }
    col *= 1 - .22 * Way.w;
    col *= lit;
    if (hole > 0) col += .0;
    alpha *= lerp(1, fade, .35);
    clip(alpha * Fall.z - .004);
    return float4(col, alpha * Fall.z);
}
float4 SigPS(float2 t : TEXCOORD0) : COLOR {
    float2 c = floor(t * 4) / 4;
    float3 a = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) a += tex2Dlod(Roof, float4(c + (float2(i, j) + .5) / 16, 0, Way.x)).rgb;
    return float4(a / 16, 1);
}
float4 RawPS(float3 L : TEXCOORD0, float4 N : TEXCOORD1, float2 uv : TEXCOORD2) : COLOR {
    float3 n = normalize(N.xyz);
    clip(dot(Eye.xyz - L, n));
    return float4(tex2D(Roof, uv).rgb * (.35 + .75 * saturate(dot(n, normalize(float3(.4, .8, -.3))))) * Fall.x * 1.5, 1);
}
sampler2D s2 : register(s2);
float4 TestPS(float4 t : TEXCOORD4, float3 n : TEXCOORD0) : COLOR {
    return float4(tex2D(s2, t.xy).rgb * (.35 + .75 * saturate(dot(normalize(n), normalize(float3(.4, .8, -.3))))) * 1.25, 1);
}
// A puddle shows white in the picture that the lawn's colours are taken from: a small, colourless, bright place amid lawn.  There the lawn round about lends
// its colour, a little darker since it is wet, with a glint of the water
float4 WetPS(float2 t : TEXCOORD0) : COLOR {
    float4 c = tex2Dlod(Roof, float4(t, 0, 0));
    float4 a = 0;
    const float M = 1. / 256;
    static const float2 R[12] = {float2(1, 0),  float2(.866, .5),   float2(.5, .866),   float2(0, 1),  float2(-.5, .866), float2(-.866, .5),
                                 float2(-1, 0), float2(-.866, -.5), float2(-.5, -.866), float2(0, -1), float2(.5, -.866), float2(.866, -.5)};
    float4 lo = 0;
    for (int i = 0; i < 12; i++)
        for (int j = 0; j < 2; j++) {
            float4 s = tex2Dlod(Roof, float4(t + R[i] * (j ? 4.6 : 2.7) * M, 0, 0));
            float l = dot(s.rgb, float3(.3, .59, .11));
            float hi = max(s.r, max(s.g, s.b)), mn = min(s.r, min(s.g, s.b));
            float w = s.a * (.02 + (hi - mn) / max(hi, .02));
            a += float4(s.rgb * w, w);
        }
    if (c.a < .5 || a.a < .05) return c;
    float3 r = a.rgb / a.a;
    const float3 L = float3(.3, .59, .11);
    float lc = dot(c.rgb, L), lr = dot(r, L);
    float sc = (max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b))) / max(max(c.r, max(c.g, c.b)), .02),
          sr = (max(r.r, max(r.g, r.b)) - min(r.r, min(r.g, r.b))) / max(max(r.r, max(r.g, r.b)), .02);
    float k = saturate((lc / max(lr, .012) - 1.15) * 3) * saturate((sr * .85 - sc) * 8);
    k = max(k, saturate((lc / max(lr, .012) - 1.45) * 2) * saturate((sr + .05 - sc) * 12));
    return float4(lerp(c.rgb, r * .72 + c.rgb * .10, k), c.a);
}
float4 pmA : register(c0);
float4 pmB : register(c1);
void PmVS(float4 p : POSITION, out float4 o : POSITION, out float4 w : TEXCOORD1, out float4 m : TEXCOORD2, out float2 n : TEXCOORD6) {
    o = float4(p.x * .49 + pmB.x, p.y, 0, 1);
    w = float4(pmA.x + p.x * 6, pmA.y, pmA.z + p.y * 7.4, 1);
    m = float4(p.x * .5 + .5, p.y * .5 + .5, p.x * 6, p.y * 7.4);
    n = .5;
}
// a shingle in the air: its own covering, in the light that lies on the roof where it came from
void TileVS(float4 p : POSITION, float3 n : NORMAL, float3 uv : TEXCOORD0, out float4 o : POSITION, out float3 t : TEXCOORD0, out float4 S : TEXCOORD1) {
    float4 P = float4(p.xyz, 1), Q = float4(n, 1);
    o = float4(dot(P, V[0]), dot(P, V[1]), dot(P, V[2]), dot(P, V[3]));
    S = float4(dot(Q, V[0]), dot(Q, V[1]), 0, dot(Q, V[3]));
    t = uv;
}
float4 TilePS(float3 t : TEXCOORD0, float4 S : TEXCOORD1) : COLOR {
    float2 p = clamp(S.xy / max(S.w, .1) * float2(.5, -.5) + .5, .02, .98);
    float3 got = 0;
    float2 q = Way.xy * 4;
    got += tex2Dlod(Pic, float4(p, 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(1, .4), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-1, -.4), 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(.4, -1), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-.4, 1), 0, 0)).rgb;
    got *= .2;
    float3 own = tex2D(Roof, t.xy).rgb, all = tex2Dlod(Roof, float4(t.xy, 0, 6)).rgb;
    float f = clamp(dot(own, float3(.3, .59, .11)) / max(dot(all, float3(.3, .59, .11)), .04), .55, 1.7);
    return float4(got * f * t.z * 1.25 + .006, 1);
}
// --- walls: siding that a tornado has torn off
float4 Cut : register(c4);
void WallVS(float4 p
            : POSITION, float4 nn
            : NORMAL, float4 u
            : TEXCOORD0, float4 c
            : TEXCOORD5, out float4 o
            : POSITION, out float3 L
            : TEXCOORD0, out float3 N
            : TEXCOORD1, out float2 t
            : TEXCOORD2, out float4 S
            : TEXCOORD3) {
    float2 m = max(Cut.xz, c.xz);
    float k = min(m.x, Cut.y);
    L = float3(p.x / 256, lerp(p.w, p.y, k) / 256, p.z / 256);
    N = nn.xyz * 2 - 1;
    t = float2(u.x / 512, lerp(u.z, u.y, k) / 512 - 8);
    o = float4(dot(float4(L, 1), V[0]), dot(float4(L, 1), V[1]), dot(float4(L, 1), V[2]), dot(float4(L, 1), V[3]));
    o.xyz *= m.y;
    S = o;
}
float4 Sid : register(c0); // courses in one height of the covering, where they begin, how light the covering is by itself, height of a course
float wdens(float3 P) {
    float2 q = float2(P.x + P.z, P.y * 1.15) + Way.z * 3.1;
    float b = vn(q * .52), m = vn(q * 1.6 + 7);
    return saturate((b * .66 + m * .34 - .47) * 5.2) * .97 * saturate((Eye.w - 1) * 1.25);
}
float4 WallPS(float3 L : TEXCOORD0, float3 N0 : TEXCOORD1, float2 uv : TEXCOORD2, float4 S : TEXCOORD3) : COLOR {
    float3 n = normalize(N0);
    clip(dot(Eye.xyz - L, n));
    clip(.5 - abs(n.y));
    n = normalize(float3(n.x, 0, n.z));
    float3 t = float3(n.z, 0, -n.x);
    float a = dot(L, t), R = uv.y * Sid.x - Sid.y;
    float dir = ddx(uv.y) * ddx(L.y) + ddy(uv.y) * ddy(L.y) < 0 ? -1 : 1; // dir: which way the courses count when one goes up
    float r = floor(floor(R) + .5), f = frac(R), ts = dir > 0 ? f : 1 - f;
    float3 at = L - t * a;
    float key = Way.z + round(dot(L, n) * 4) * .37;
#define LEN(rr) (1.3 + 1.5 * h1(float2(rr, key + 1.7)))
#define OFFS(rr) (h1(float2((rr) * 1.3, key + 4.1)) * 3)
#define CELL(rr) (floor(floor((a + OFFS(rr)) / LEN(rr)) + .5))
#define WGONE(cc, rr)                                                                                                                                          \
    (h1(float2((cc) * 1.9 + key, (rr) * 1.7 + 3.3)) <                                                                                                          \
     wdens(float3(at.x + t.x * (((cc) + .5) * LEN(rr) - OFFS(rr)), L.y + ((rr) - r + .5 - f) * dir * Sid.w, at.z + t.z * (((cc) + .5) * LEN(rr) - OFFS(rr)))))
    float c = CELL(r), len = LEN(r), x = frac((a + OFFS(r)) / len) * len, ru = r + dir;
    bool me = WGONE(c, r);
    float cu = CELL(ru);
    bool up = WGONE(cu, ru), lf = WGONE(c - 1, r), rt = WGONE(c + 1, r);
    float D = wdens(L);
    float4 g = tex2D(Noise, float2(a, L.y) * .5), g2 = tex2D(Noise, float2(a * .35, L.y * 2.6));
    float3 col = 0;
    float al = 0;
    if (me) {
        al = 1;
        float wrap = vn(float2(a * .8 + key, L.y * 1.1) * 1.4), tear = saturate((wrap + .35 * (g.x - .5) + .25 * (g2.x - .5) - .36 + .25 * D) * 14);
        float3 paper = float3(.36, .335, .29) * (.86 + .26 * g.x) * (1 - .10 * step(.94, frac(a / .9 + L.y * .21)));
        float bd = frac(L.y / .19), bn = floor(L.y / .19);
        float3 wood = lerp(float3(.400, .315, .225), float3(.315, .290, .255), saturate(h1(float2(bn, key + 2)) * .9 + (g.x - .5))) * (.52 + .74 * g2.x) *
                      (.82 + .34 * h1(float2(bn, key)));
        wood *= bd < .05 ? .30 : 1;
        {
            float2 w = float2(frac(a / .41) - .5, bd - .5);
            wood *= 1 - .6 * step(length(w * float2(.41, .19)), .008);
        }
        col = lerp(paper, wood * 1.25, tear);
        col *= 1 - .35 * tear * (1 - tear) * 4 * .6;
        float sh = 1;
        if (!up) sh = min(sh, .40 + .60 * saturate((1 - ts) * Sid.w / .045));
        if (!lf) sh = min(sh, .60 + .40 * saturate(x / .028));
        if (!rt) sh = min(sh, .66 + .34 * saturate((len - x) / .022));
        col *= sh;
    } else {
        float under = saturate(1 - ts * Sid.w / .022);
        if (WGONE(CELL(r - dir), r - dir)) al = .55 * under;
        col = .03;
    } // the board above a gap ends in a dark edge
    float2 p = (S.xy / S.w * float2(.5, -.5) + .5);
    float3 got = 0;
    float2 q = Way.xy * 2.5;
    got += tex2Dlod(Pic, float4(p, 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(1, .4), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-1, -.4), 0, 0)).rgb + tex2Dlod(Pic, float4(p + q * float2(.4, -1), 0, 0)).rgb +
           tex2Dlod(Pic, float4(p + q * float2(-.4, 1), 0, 0)).rgb;
    got *= .2;
    float K = min(Fall.w, 1) * (.62 + .38 * saturate(dot(n, normalize(float3(.4, .8, -.3))) + .25));
    float li = clamp(dot(got, float3(.3, .59, .11)) / max(Sid.z, .08), .55 * K, 1.35 * K);
    col *= 1 - .18 * Way.w;
    col *= li;
    al *= Fall.z;
    clip(al - .004);
    return float4(col, al);
}
// the covering itself, for the reckoning whether it is siding
float4 CoverPS(float2 t : TEXCOORD0) : COLOR { return tex2Dlod(Roof, float4(t, 0, Way.x)); }
float4 BlackPS() : COLOR { return Hit[0]; }
