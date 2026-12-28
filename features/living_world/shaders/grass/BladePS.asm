ps_3_0
def c1, 0, 0.1, 0, 0
def c2, 1, 0, 0, 0
dcl_texcoord0 v0.xyz
dcl_2d s1
mov r1.xy, v0
mov r1.zw, c1.x
texldl r0, r1, s1
add r2, r0.w, -c1.y
texkill r2
rcp r0.w, r0.w
mul r0.xyz, r0, r0.w
mul r0.xyz, r0, v0.z
mov oC0.xyz, r0
mov oC0.w, c2.x
