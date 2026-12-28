vs_3_0
// a lot's first layer, with the places of its pictures and its paint | c0 map window | c1-3 world | c4, c5 uv of pictures and paint | c6 where the lot lies, eye height
def c7, 0.5, 0.00390625, -128, 1
dcl_position v0
dcl_position o0
dcl_texcoord0 o1.xyz
dcl_texcoord1 o2.xy
mul r0.xz, v0.xyyw, c7.x
mad r0.y, v0.z, c7.y, v0.w
add r0.y, r0.y, c7.z
mov r0.w, c7.w
dp4 r1.x, r0, c1
dp4 r1.y, r0, c2
dp4 r1.z, r0, c3
add r2.x, r1.x, -c0.x
add r2.y, c0.y, -r1.z
mad o0.x, r2.x, c0.z, -c0.w
mad o0.y, r2.y, c0.z, c0.w
mov o0.zw, c7.xyxw
add r3.xy, r1.xzzw, -c6
mad o1.xy, r3, c4, c4.zwzw
add o1.z, r1.y, -c6.z
mad o2.xy, r3, c5, c5.zwzw
