vs_3_0
// the whole map | c9.x half a pixel of it
def c10, -1, 0.5, 1, 0
dcl_position v0
dcl_position o0
dcl_texcoord0 o1.xy
mov r0, v0
add o0.xy, r0, c10.x
mov o0.zw, c10.wwwz
mul r1.x, r0.x, c10.y
mad r1.y, r0.y, -c10.y, c10.z
add o1.xy, r1, c9.x
