ps_3_0
// c0 brightness
def c1, 0, 0.1, 0, 0
def c2, 2.0, -0.30, 0, 0
def c3, 0.55, 2.4, -1.4, 0
dcl_texcoord0 v0
dcl_2d s1
mov r1.xy, v0
mov r1.zw, c1.x
texldl r0, r1, s1
add r2, r0.w, -c1.y
texkill r2
rcp r0.w, r0.w
mul r0.xyz, r0, r0.w
mad_sat r0.w, v0.z, c2.x, c2.y
mad_sat r1.x, r0.w, c3.y, c3.z
lrp r1.y, r1.x, v0.w, c3.x // between the blades it is dark; where the lawn thins out, not
mul r0.xyz, r0, r1.y
mov oC0, r0
