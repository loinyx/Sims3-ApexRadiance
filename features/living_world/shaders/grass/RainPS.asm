ps_3_0
// c0 where to look for the light of the sky | c1 added light, 1 if nothing is known of roofs
def c5, 2, -1, 1, 4
dcl_texcoord0 v0.xyz
dcl_texcoord1 v1
dcl_cube s0
dcl_2d s5
texld r1, v1, s5
max r1.x, r1.x, c1.w
mad r0.x, v0.x, c5.x, c5.y
add r0.x, c5.z, -r0_abs.x
add r0.y, c5.z, -v0.y
mul r0.y, r0.y, v0.y
mul r0.y, r0.y, c5.w
mul r0.x, r0.x, r0.y
mul r0.x, r0.x, v0.z
mul r0.x, r0.x, r1.x
texld r2, c0, s0
mad r2.xyz, r2, c0.w, c1
mov oC0.xyz, r2
mov oC0.w, r0.x
