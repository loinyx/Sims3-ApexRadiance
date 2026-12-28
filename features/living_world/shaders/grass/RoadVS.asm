vs_3_0
def c5, 1, 0, 0, 0
dcl_position v0
dcl_position o0
dcl_texcoord0 o1.xyz
rcp r0.w, v0.w
mul r0.xyz, v0, r0.w
mov r0.w, c5.x
dp4 r1.x, r0, c1
dp4 r1.y, r0, c2
dp4 r1.z, r0, c3
add r2.x, r1.x, -c0.x
add r2.y, c0.y, -r1.z
mad o0.x, r2.x, c0.z, -c0.w
mad o0.y, r2.y, c0.z, c0.w
mov o0.zw, c5.yyyx
mov o1.xy, r1.xzzw
add o1.z, r1.y, -c4.z
