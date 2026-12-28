vs_3_0
// the neighbourhood's ground | c0 map window | c1-3 world | c4 uv of the pictures | c5 uv of the paint | c6 scale and offset | c7 how the game simplifies it far off | c8 eye height
def c9, 1, 0, 0, 0
dcl_position v0
dcl_position o0
dcl_texcoord0 o1.xyz
dcl_texcoord1 o2.xy
mad r0, v0, c6.xyxy, c6.zwzz
add r1.xy, -r0.xzzw, c7
mov r2.xy, r1_abs
add r2.xy, r2, c7.z
mul r2.xy, r2, c7.w
max r2.x, r2.x, r2.y
mov_sat r2.x, r2.x
mad r3.y, r0.w, r2.x, r0.y
mov r3.xz, r0
mov r3.w, c9.x
dp4 r4.x, r3, c1
dp4 r4.y, r3, c2
dp4 r4.z, r3, c3
add r5.x, r4.x, -c0.x
add r5.y, c0.y, -r4.z
mad o0.x, r5.x, c0.z, -c0.w
mad o0.y, r5.y, c0.z, c0.w
mov o0.zw, c9.yyyx
mad o1.xy, r0.xzzw, c4, c4.zwzw
add o1.z, r4.y, -c8.x
mad o2.xy, r0.xzzw, c5, c5.zwzw
