// Puddles: the same places as the game's own, but as water. First what lies beneath gets darker (Dark..), then the sky is added on top (Sky..)
float4 Now : register(c28); // time, how hard it rains
float4 SunCol : register(c0);
float4 SunDir : register(c1);
float ring(float2 p, float t, float size, float seed, float rain, inout float2 n) {
    float2 q = p / size + seed, i = floor(q), f = q - i - .5;
    float3 a = frac(float3(i.x, i.y, i.x) * .1031 + seed * .37);
    a += dot(a, a.yzx + 33.33);
    float h = frac((a.x + a.y) * a.z);
    float life = t * 1.15 + h * 7, k = floor(life), ph = life - k;
    float3 b = frac(float3(i.x + k * 3.1, i.y + k * 1.7, i.x - k) * .1031);
    b += dot(b, b.yzx + 33.33);
    float2 c = (frac(float2((b.x + b.y) * b.z, (b.x + b.z) * b.y)) - .5) * .42;
    float live = step(frac((b.y + b.z) * b.x), rain);
    float2 v = f - c;
    float d = length(v) + 1e-4, e = d - ph * .30;
    float w = sin(e * 52) * saturate(1 - abs(e) * 9) * (1 - ph) * live;
    n += v / d * w;
    return w;
}
float place(sampler2D A, sampler2D B, sampler2D N, float2 t0, float2 t1, float2 t4) {
    const float r = .30 / 64;
    float a = tex2D(A, t0).x * 2 + tex2D(A, t0 + float2(r, r * .4)).x + tex2D(A, t0 + float2(-r, -r * .4)).x + tex2D(A, t0 + float2(-r * .4, r)).x +
              tex2D(A, t0 + float2(r * .4, -r)).x;
    float b = tex2D(B, t0).x * 2 + tex2D(B, t0 + float2(r, r * .4)).x + tex2D(B, t0 + float2(-r, -r * .4)).x + tex2D(B, t0 + float2(-r * .4, r)).x +
              tex2D(B, t0 + float2(r * .4, -r)).x;
    return max(a * tex2D(N, t1).y, b * tex2D(N, t4).y) * (5. / 6);
}
float4 dark(float g) {
    float water = smoothstep(.90, .97, g), damp = smoothstep(.55, .90, g), deep = smoothstep(.95, 1.9, g);
    float3 c = lerp(1, float3(.84, .84, .86), damp);
    c = lerp(c, lerp(float3(.60, .62, .66), float3(.40, .44, .50), deep), water);
    return float4(c, c.z);
}
float4 sky(samplerCUBE K, float g, float2 p, float3 V, bool sun) {
    float water = smoothstep(.90, .97, g);
    float3 v = normalize(V);
    float2 n = 0;
    float w = ring(p, Now.x, .62, 0, Now.y, n) + ring(p, Now.x * .93 + .4, .41, 5.3, Now.y, n);
    float2 lazy = float2(sin(p.x * 2.1 + p.y * 1.3 + Now.x * .9), sin(p.y * 1.9 - p.x * 1.4 + Now.x * .7));
    n += .10 * lazy * (.4 + .6 * Now.y);
    float3 R = normalize(float3(-v.x + n.x * .42, v.y, -v.z + n.y * .42));
    float3 c = texCUBE(K, R).rgb;
    c /= 1 + dot(c, .34) * 1.5;
    float f = saturate(1 - v.y);
    float F = .24 + .72 * f * f * sqrt(f) + .07 * (lazy.x * lazy.y + .5 * sin(p.x * .9 - p.y * .7));
    float rim = smoothstep(.90, .95, g) * (1 - smoothstep(.97, 1.10, g));
    float3 o = c * (F + w * .30 + rim * .16);
    if (sun) o += SunCol.rgb * .45 * pow(saturate(dot(R, SunDir.xyz)), 240) * saturate(dot(n, n) * 1.6 - .10);
    return float4(max(o, 0) * water, 0);
} // the light glitters on the rings; it never fills the puddle
sampler2D s0 : register(s0);
sampler2D s1 : register(s1);
sampler2D s2 : register(s2);
sampler2D s3 : register(s3);
sampler2D s4 : register(s4);
samplerCUBE k0 : register(s0);
#define IN float2 t0 : TEXCOORD0, float2 t1 : TEXCOORD1, float3 V : TEXCOORD2, float2 t3 : TEXCOORD3, float2 t4 : TEXCOORD4
float4 PudDark(IN) : COLOR { return dark(place(s0, s1, s2, t0, t1, t4)); }
float4 PudDarkCut(IN) : COLOR {
    clip(tex2D(s3, t3).w - .5);
    return dark(place(s0, s1, s2, t0, t1, t4));
}
float4 PudSky(IN) : COLOR { return sky(k0, place(s1, s2, s3, t0, t1, t4), t4, V, true); }
float4 PudSkyCut(IN) : COLOR {
    clip(tex2D(s4, t3).w - .5);
    return sky(k0, place(s1, s2, s3, t0, t1, t4), t4, V, true);
}
float4 PudRoom(IN) : COLOR { return sky(k0, place(s1, s2, s3, t0, t1, t4), t4, V, false); }
float4 PudRoomCut(IN) : COLOR {
    clip(tex2D(s4, t3).w - .5);
    return sky(k0, place(s1, s2, s3, t0, t1, t4), t4, V, false);
}
