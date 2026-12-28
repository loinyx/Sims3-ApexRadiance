vs_3_0
// the simplified block the game draws for a whole lot that is far off, seen from above | c0 map window | c1-3 world | c4.z eye height
def c5, 0, 0.5, 0, 1
dcl_position v0
dcl_texcoord0 v1
dcl_position o0
dcl_texcoord0 o1.xyz
mov r0.xyz, v0
mov r0.w, c5.w
dp4 r1.x, r0, c1
dp4 r1.y, r0, c2
dp4 r1.z, r0, c3
add r2.x, r1.x, -c0.x
add r2.y, c0.y, -r1.z
mad o0.x, r2.x, c0.z, -c0.w
mad o0.y, r2.y, c0.z, c0.w
mov o0.zw, c5.xyyw
mov o1.xy, v1
add o1.z, r1.y, -c4.z
