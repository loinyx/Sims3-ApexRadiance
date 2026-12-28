ps_3_0
def c1, 0, 1, 0, 0
dcl_texcoord0 v0.xyz
dcl_2d s0
texld r0, v0, s0
dp4_sat r1.w, r0, c1.y
dp4 r1.y, r0, c0
mov r1.xz, c1.x
mov oC0, r1
