vs_3_0
// the whole picture
def c10, -1, 0.5, 1, 0
dcl_position v0
dcl_position o0
dcl_texcoord0 o1
mov r0, v0
add o0.xy, r0, c10.x
mov o0.zw, c10.xyyz
mov o1, c10.z
