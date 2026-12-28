ps_3_0
// c1 w: 1 if nothing is known of roofs | c2 one colour, 1/the light in a lawn | c3 the other | s1 the lawns below, for their light
def c5, 2, -1, 1, 6
def c6, 0.62, 0.55, 0.13, 4
def c7, 0, 0.01, 0.0025, 1.6
def c8, 0.3, 0.59, 0.11, 0.22
def c9, 0.38, 0.62, 0, 0
def c10, 0.031250, 0.031250, 0, 0
def c11, -0.031250, 0.031250, 0, 0
def c12, 0.031250, -0.031250, 0, 0
def c13, -0.031250, -0.031250, 0, 0
def c14, 0.085938, 0.000000, 0, 0
def c15, -0.085938, 0.000000, 0, 0
def c16, 0.000000, 0.085938, 0, 0
def c17, 0.000000, -0.085938, 0, 0
dcl_texcoord0 v0
dcl_texcoord1 v1
dcl_texcoord2 v2.xy
dcl_2d s1
dcl_2d s5
texld r1, v1, s5
max r1.x, r1.x, c1.w
mad r0.xy, v0, c5.x, c5.y
mad r0.z, r0.y, -r0.y, c5.z
mul r0.z, r0.z, c6.x
add r0.z, r0.z, -r0_abs.x
mul_sat r0.w, r0.z, c5.w
mul r0.w, r0.w, v0.z
mul r0.w, r0.w, r1.x
// a rib down the middle
mul_sat r2.w, r0_abs.x, c6.w
mad r2.w, r2.w, c9.x, c9.y
mov r6.xy, v2
mov r6.zw, c7.x
texldl r6, r6, s1
add r6.w, r6.w, c7.y
add r6.xyz, r6, c7.z
add r7.xy, v2, c10
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c11
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c12
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c13
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c14
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c15
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c16
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
add r7.xy, v2, c17
mov r7.zw, c7.x
texldl r7, r7, s1
mad r6, r7, c5.z, r6
rcp r7.x, r6.w
mul r6.xyz, r6, r7.x
dp3 r3.x, r6, c8
mul r3.x, r3.x, c2.w
max r3.x, r3.x, c8.w
min r3.xyz, r3.x, c7.w
add r4.x, v0.w, -c6.x
cmp r4.xyz, r4.x, c3, c2
mul r3.xyz, r3, r4
mul r3.xyz, r3, r2.w
mov oC0.xyz, r3
mov oC0.w, r0.w
