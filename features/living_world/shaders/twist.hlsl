// The tornado: some sheets of torn cloud, one inside the other, turning about a swaying axis; dust at its foot; and bits of the town carried round
row_major float4x4 V : register(c0);
float4 Foot : register(c4);  // where it stands (x,y,z), time
float4 Shape : register(c5); // radius at the foot, radius at the top, height, how far this sheet lies out (1 = the outermost)
float4 Eye : register(c6);   // the eye, dust (1) or cloud (0)
float4 Lean : register(c7);  // which way the top hangs (x,z), how far it has come down 0..1, all of it 0..1
float2 axis(float h) {
    float t = Foot.w;
    return Lean.xy * h * h + float2(sin(t * .71 + h * 3.1) + .5 * sin(t * 1.63 + h * 7), cos(t * .57 + h * 2.7) + .5 * cos(t * 1.37 - h * 6)) *
                                 (4.5 * h * (1 - .35 * h) + .5 * h);
}
float rad(float h) {
    return lerp(Shape.x, Shape.y, pow(h, 1.9)) * (1 + .16 * sin(h * 9 - Foot.w * 1.3) + .08 * sin(h * 21 - Foot.w * 2.7)) + Shape.x * .35 * exp(-h * 26);
}
void TwistVS(float4 p
             : POSITION, out float4 o
             : POSITION, out float4 a
             : TEXCOORD0, out float3 n
             : TEXCOORD1, out float3 w
             : TEXCOORD2) { // p.x: round 0..1, p.y: up 0..1
    float h = Eye.w > .5 ? p.y : p.y * p.y, s, c;
    sincos(p.x * 6.2831853, s, c);
    float r, y;
    float2 m;
    if (Eye.w > .5) {
        y = h * Shape.z;
        r = Shape.x * (1 + 1.5 * h - 1.1 * h * h);
        m = axis(y / 130);
    } else {
        y = h * Shape.z;
        r = rad(h) * (.52 + .48 * Shape.w);
        m = axis(h);
    }
    float3 P = float3(Foot.x + m.x + c * r, Foot.y + y, Foot.z + m.y + s * r);
    w = P;
    o = float4(dot(float4(P, 1), V[0]), dot(float4(P, 1), V[1]), dot(float4(P, 1), V[2]), dot(float4(P, 1), V[3]));
    a = float4(c, s, h, r);
    float up = Eye.w > .5 ? -.25 : -(Shape.y - Shape.x) * 1.4 * h / Shape.z;
    n = float3(c, up, s);
}
sampler2D Pic : register(s0);
float4 Tint : register(c0); // light (rgb), all of it
float4 Way : register(c1);  // time, sheet, dust, down
float4 Eyes : register(c2);
float4 Size : register(c3); // 1/size of the picture, height, -
float h3(float3 p) {
    p = frac(p * float3(.1031, .1030, .0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}
float n3(float3 p) {
    float3 i = floor(floor(p) + .5), f = saturate(p - i);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(h3(i), h3(i + float3(1, 0, 0)), f.x), lerp(h3(i + float3(0, 1, 0)), h3(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(h3(i + float3(0, 0, 1)), h3(i + float3(1, 0, 1)), f.x), lerp(h3(i + float3(0, 1, 1)), h3(i + 1), f.x), f.y), f.z);
}
float4 TwistPS(float4 a : TEXCOORD0, float3 n : TEXCOORD1, float3 w : TEXCOORD2) : COLOR {
    float h = a.z, t = Way.x;
    float3 v = normalize(Eyes.xyz - w);
    float f = abs(dot(normalize(n), v));
    float spin = t * (Way.z > .5 ? 1.7 : 3.4 - 1.5 * h) + Way.y * 2.1, tw = Way.z > .5 ? h * 2.6 : h * Size.z * (.17 - .09 * h);
    float s, c;
    sincos(spin + tw, s, c);
    float2 q = float2(a.x * c + a.y * s, a.y * c - a.x * s); // the cloud turns and is wound up like a rope
    float y = h * Size.z;
    float3 p = Way.z > .5 ? float3(q * 2.6, y * .42 - t * .55) : float3(q * (2.0 + 1.2 * Way.y), y * (.26 - .16 * h) - t * .55);
    float d0 = n3(p + 11), d1 = n3(p * 2.3 + float3(3, 7, -t * .4)), d2 = n3(p * 5.1 + 5), d3 = n3(p * 11.3 + 2);
    float d = d0 * .44 + d1 * .29 + d2 * .17 + d3 * .10;
    d = saturate((d - .5) * 1.65 + .5); // billows with fine torn edges
    float al;
    float3 col;
    float lum = dot(Tint.rgb, float3(.3, .59, .11));
    float3 dirt = lerp(lum.xxx, Tint.rgb, .4) * float3(1.10, .93, .74) * 1.12, cloud = lerp(Tint.rgb, lum * float3(.86, .95, 1.06), .6) * 1.22;
    float side = .62 + .46 * saturate(dot(normalize(n), normalize(float3(.45, .55, -.35))) * .5 + .5);
    if (Way.z > .5) {
        al = smoothstep(.30, .66, d + .24 * (1 - h) - .10 * h) * pow(f, .9) * saturate((1 - h) * 1.8) * .86;
        col = dirt * (.34 + 1.15 * d) * side * (.80 + .34 * h);
    } else {
        float low = saturate((h - (1 - Way.w)) * 7 + (d - .5) * 1.6);
        al = smoothstep(.20, .62, d + .12 - .12 * h) * pow(saturate(f * 1.2), 1.2) * low * (1 - smoothstep(.72, 1, h));
        al *= .84;
        col = lerp(cloud, dirt, saturate(.85 - h * 5)) * (.26 + 1.30 * d) * side * (.86 + .14 * Way.y);
    }
    float near = saturate((length(Eyes.xyz - w) - 4) / 14);
    al *= near * Tint.w;
    clip(al - .004);
    return float4(col, al);
}
// what is carried round
void BitVS(float4 p : POSITION, float4 c : COLOR0, out float4 o : POSITION, out float4 k : COLOR0) {
    o = float4(dot(float4(p.xyz, 1), V[0]), dot(float4(p.xyz, 1), V[1]), dot(float4(p.xyz, 1), V[2]), dot(float4(p.xyz, 1), V[3]));
    k = c;
}
float4 BitPS(float4 k : COLOR0) : COLOR { return float4(k.rgb * k.rgb * Tint.rgb * 2.2, k.a * Tint.w); }

// a puff of dust or dirt: soft, with torn edges, turned towards the eye
void PuffVS(float4 p : POSITION, float4 c : COLOR0, float4 t : TEXCOORD0, out float4 o : POSITION, out float4 k : COLOR0, out float4 u : TEXCOORD0) {
    o = float4(dot(float4(p.xyz, 1), V[0]), dot(float4(p.xyz, 1), V[1]), dot(float4(p.xyz, 1), V[2]), dot(float4(p.xyz, 1), V[3]));
    k = c;
    u = t;
}
float4 PuffPS(float4 k : COLOR0, float4 u : TEXCOORD0) : COLOR {
    float r = dot(u.xy, u.xy);
    clip(1 - r);
    float3 p = float3(u.xy * 1.7 + u.z * float2(7.3, 3.1), u.z * 5 + u.w * .35);
    float d = n3(p) * .52 + n3(p * 2.3 + 3) * .30 + n3(p * 5.2 + 9) * .18;
    d = saturate((d - .5) * 1.7 + .5);
    float a = smoothstep(.10, .72, (1 - r) * (.42 + .95 * d) - .06) * k.a * Tint.w;
    float lum = dot(Tint.rgb, float3(.3, .59, .11));
    float3 dirt = lerp(lum.xxx, Tint.rgb, .4) * k.rgb * 2.0;
    float up = saturate(.62 + .42 * u.y + .30 * u.x);
    return float4(dirt * (.40 + .95 * d) * (.62 + .55 * up), a);
}
