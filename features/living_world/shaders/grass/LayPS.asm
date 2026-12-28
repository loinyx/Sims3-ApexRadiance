ps_3_0
def c1, 0, 0, 0, 0
dcl_texcoord0 v0.xyz
dcl_texcoord1 v1
dcl_2d s0
mov r0, v0.z
texkill r0
rcp r1.w, v1.w
mul r1.xy, v1, r1.w
mov r1.zw, c1.x
texldl r0, r1, s0
mov oC0, r0
