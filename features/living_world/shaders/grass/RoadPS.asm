ps_3_0
// a pavement, but only where it lies above the ground: its hidden rim runs on under the lawn | c1 place in the world to place in the map
def c5, 0.04, 1, 0, 0.5
dcl_texcoord0 v0.xyz
dcl_2d s0
mad r0.xy, v0, c1.x, c1.yzzw
mov r0.zw, c5.z
texldl r1, r0, s0
add r2.x, v0.z, c5.x
add r2.x, r2.x, -r1.x
add r2.y, r1.x, -c5.w // exactly 1: no ground known here
cmp r2, r2.y, c5.y, r2.x
texkill r2
mov oC0, c5.y
