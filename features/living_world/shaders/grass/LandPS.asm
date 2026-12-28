ps_3_0
// c0-3 which part of the paint belongs to each layer | c4 which layers are lawn | c5 which layers there are
def c6, 4, 0, 1, 0
dcl_texcoord0 v0.xyz
dcl_texcoord1 v1.xy
dcl_2d s0
dcl_2d s1
dcl_2d s2
dcl_2d s3
dcl_2d s4
texld r0, v1, s4
dp4 r1.x, r0, c0
dp4 r1.y, r0, c1
dp4 r1.z, r0, c2
dp4 r1.w, r0, c3
texld r2, v0, s0
mov r3.x, r2.w
texld r2, v0, s1
mov r3.y, r2.w
texld r2, v0, s2
mov r3.z, r2.w
texld r2, v0, s3
mov r3.w, r2.w
add r1, r1, r3
mul_sat r1, r1, c6.x
mul r1, r1, c5
mul r4.x, r1.x, c4.x
mov r4.y, r1.x
lrp r5.x, r1.y, c4.y, r4.x
lrp r5.y, r1.y, c6.z, r4.y
lrp r4.x, r1.z, c4.z, r5.x
lrp r4.y, r1.z, c6.z, r5.y
lrp r5.x, r1.w, c4.w, r4.x
lrp r5.y, r1.w, c6.z, r4.y
mov r0.x, v0.z
mov r0.y, r5.x
mov r0.z, c6.y
mov r0.w, r5.y
mov oC0, r0
