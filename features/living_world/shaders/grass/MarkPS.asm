ps_3_0
// where a pavement covers more than half of a place, the ground map says -1
def c5, 0.5, 0, -1, 1
dcl_texcoord0 v0.xy
dcl_2d s0
mov r0.xy, v0
mov r0.zw, c5.y
texldl r1, r0, s0
add r1, r1.y, -c5.x
texkill r1
mov oC0, c5.yzyw
