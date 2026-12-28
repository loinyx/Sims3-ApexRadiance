vs_3_0
def c5, 0.5, 0.00390625, -128, 1
dcl_position v0
dcl_position o0
dcl_texcoord0 o1.xyz
mul r0.xz, v0.xyyw, c5.x
mad r0.y, v0.z, c5.y, v0.w
add r0.y, r0.y, c5.z
mov r0.w, c5.w
dp4 r1.x, r0, c1
dp4 r1.y, r0, c2
dp4 r1.z, r0, c3
add r2.x, r1.x, -c0.x
add r2.y, c0.y, -r1.z
mad o0.x, r2.x, c0.z, -c0.w
mad o0.y, r2.y, c0.z, c0.w
mov o0.zw, c5.xyxw
mul o1.xy, r0.xzzw, c4
add o1.z, r1.y, -c4.z
