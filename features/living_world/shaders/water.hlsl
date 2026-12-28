// Rain water on roads and pavements, all of it made here: where it stands, how it lies, what is mirrored in it
row_major float4x4 V : register(c0);
float4 M0 : register(c4);
float4 M1 : register(c5);
float4 M2 : register(c6);
float4 Mid : register(c7);
float4 Look : register(c8);
void WaterVS(float4 p : POSITION, out float4 o : POSITION, out float3 w : TEXCOORD0, out float4 S : TEXCOORD1) {
    float4 q = float4(p.xyz / p.w, 1);
    w = float3(dot(q, M0), dot(q, M1), dot(q, M2));
    float3 e = Look.xyz - w;
    float4 r = float4(w + e * min(.5, .04 / max(length(e), .1)) - Mid.xyz, 1); /* a little nearer to the eye: some roads of the game lie higher than they say */
    o = float4(dot(r, V[0]), dot(r, V[1]), dot(r, V[2]), dot(r, V[3]));
    o.z -= o.w * Mid.w;
    S = o;
}
sampler2D Pic : register(s0);
float4 Eye : register(c0); // the eye, how much water there is
float4 Now : register(c1); // time, how hard it rains, 1/size of the picture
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
float ring(float2 p, float t, float size, float seed, float rain, float soft, inout float2 n) {
    float2 q = p / size + seed, i = floor(q), f = q - i - .5;
    float h = h1(i + seed * 3), life = t * 1.05 + h * 7, k = floor(life), ph = life - k;
    float2 c = (float2(h1(i + k * 3.1), h1(i - k * 1.7 + 40)) - .5) * .44;
    float live = step(h1(i + k * 5.3 + 80), rain);
    float2 v = f - c;
    float d = length(v) + 1e-4, e = d - ph * .30;
    float w = sin(e * 46) * saturate(1 - abs(e) * 8) * (1 - ph) * (1 - ph) * live * soft;
    n += v / d * w;
    return w;
}
float4 WaterPS(float3 W : TEXCOORD0, float4 S : TEXCOORD1) : COLOR {
    float2 p = W.xz;
    // where it stands: long, frayed, never two alike; the fine edge follows the rough ground
    float2 q = p + (float2(vn(p * .45), vn(p * .45 + 19)) - .5) * 3.0 + (float2(vn(p * 1.6 + 7), vn(p * 1.6 + 31)) - .5) * .55;
    float f = vn(q * float2(.15, .21)) * .60 + vn(q * .52 + 3) * .29 + vn(q * 1.9 + 11) * .09 + .01 + (vn(p * 7) - .5) * .018;
    float g = (f - lerp(.90, .600, Eye.w)) / .030;
    clip(g + 3.2);
    float e = max(fwidth(g), .05), water = smoothstep(0, .25 + e, g), damp = smoothstep(-3.2, .1, g), deep = saturate(g / 3.5);
    float3 v = normalize(Eye.xyz - W);
    float far_ = saturate(1.35 - length(Eye.xyz - W) * .011);
    float2 n = 0;
    float r = ring(p, Now.x, .46, 0, Now.y, far_, n) + ring(p, Now.x * .91 + .4, .31, 5.3, Now.y, far_, n);
    float2 lazy = float2(sin(p.x * 2.3 + p.y * 1.1 + Now.x * 1.1) + sin(p.y * 5.1 - Now.x * 1.7) * .5,
                         sin(p.y * 2.0 - p.x * 1.5 + Now.x * .9) + sin(p.x * 4.7 + Now.x * 1.5) * .5);
    n += lazy * .05 * (.35 + Now.y);
    n *= smoothstep(.1, 1.4, g);
    // the clouds hang over it and move against it when one looks from elsewhere
    float3 R = normalize(float3(-v.x + n.x * .5, max(v.y, .25), -v.z + n.y * .5));
    float2 c = (p + R.xz / R.y * 9 + Now.x * float2(.22, .16)) * float2(.42, .36);
    c += (vn(c * 1.3 + 50) - .5) * .9;
    float cl = vn(c) * .52 + vn(c * 2.3 + 5) * .30 + vn(c * 5.1 + 9) * .18;
    cl = smoothstep(.33, .70, cl);
    float2 s = S.xy / S.w * float2(.5, -.5) + .5;
    float3 L = 0;
    for (int i = 0; i < 4; i++) L += tex2Dlod(Pic, float4(s + Now.zw * float2(i < 2 ? -26 : 26, i % 2 ? -15 : 15), 0, 0)).rgb;
    L = L * .25;
    float l = min(dot(L, float3(.3, .59, .11)), .5);
    float3 day = lerp(l.xxx, L, .35);
    float3 sky = lerp(float3(.26, .33, .45), float3(1.12, 1.24, 1.42), cl) * day;
    float a = 1 - v.y;
    float F = .50 + .46 * a * a * sqrt(a);
    float rim = smoothstep(0, .12 + e, g) * (1 - smoothstep(.22 + e, .75 + e, g));
    float3 add = sky * F * (1 - .18 * deep) + day * (max(r, 0) * .95 + rim * .16) - day * max(-r, 0) * .25;
    float keep = lerp(.44, .24, deep);
    return float4(max(add, 0) * water, lerp(lerp(1, .70, damp), keep, water));
}
