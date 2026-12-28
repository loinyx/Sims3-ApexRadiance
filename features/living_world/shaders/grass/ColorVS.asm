vs_3_0
// a patch of the map | c4 1/window | c9 half pixel of the map, 2, 1, 0.5
dcl_position v0
dcl_texcoord2 v3
dcl_position o0
dcl_texcoord0 o1.xy
mov r1, v0
add r0.xy, v3, r1
mul r0.xy, r0, c4.x
mov r2, c9
add o1.xy, r0, r2.w
mul r0.xy, r0, c9.y
mad o0.x, r0.x, r2.z, -r2.x
mad o0.y, -r0.y, r2.z, r2.x
mov o0.z, c9.w
mov o0.w, c9.z
