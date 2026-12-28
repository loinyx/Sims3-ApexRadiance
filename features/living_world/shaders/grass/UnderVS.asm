vs_3_0
// the ground between the blades: same constants as BladeVS
def c10, 0.5, 1, 0, 0.02
def c11, -1, 0.00001, 1000, 0
def c12, 0.00048828125, -0.00048828125, 0, -0.5
def c15, -0.025, 5.25, 0, 0
def c13, 0.00426, -0.1064, -0.43, 0.12
def c14, 0.0222222, -3.7777778, 0.80, 1
def c16, 0.008, 0, 0, 0
dcl_position v0
dcl_texcoord2 v3
dcl_2d s0
dcl_position o0
dcl_texcoord0 o1
mov r13, v0
add r0.xy, v3, r13
mov r12, c10
mad r1.xy, r0, c4.x, r12.x
add r1.xy, r1, c4.y
mov r1.zw, c10.z
texldl r1, r1, s0
// a corner on a road or a pavement (marked -1) takes the lawn beside it: the road's own outline cuts it off
mov r8, r1
mad r9.xy, r0, c4.x, r12.x
add r9.xy, r9, c4.y
mov r9.zw, c10.z
add r10, r9, c12.xzzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.yzzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.zxzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.zyzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.xxzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.yyzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.xyzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
add r10, r9, c12.yxzz
texldl r10, r10, s0
slt r11.x, r8.y, r10.y
lrp r7.xy, r11.x, r10, r8
mov r8.xy, r7
slt r11.x, r1.y, c12.w
lrp r7.xy, r11.x, r8, r1
mov r1.xy, r7
mov r2.x, r0.x
add r2.y, r1.x, c4.z
add r2.y, r2.y, c10.w
mov r2.z, r0.y
mov r2.w, c10.y
add r3.xyz, r2, -c5
// far off the depth is coarse: for it, the point is moved a little towards the eye, so that the ground never wins
mad r14.xyz, -r3, c16.x, r2
mov r14.w, c10.y
dp3 r3.w, r3, r3
rsq r3.w, r3.w
rcp r4.x, r3.w
mul r3.x, c6.x, r3.w
pow r3.x, r3.x, c6.y
min r3.x, r3.x, c10.y
mov r3.y, c7.w // not how many blades there are: they are fewer but wider further off
mad_sat r4.z, r4.x, c15.x, c15.y // gone before the blades are: the lawn seen from afar is already there
mul r3.y, r3.y, r4.z
dp4 r5.x, r2, c0
dp4 r5.y, r2, c1
dp4 r5.z, r2, c2
dp4 r5.w, r2, c3
dp4 r15.z, r14, c2
dp4 r15.w, r14, c3
rcp r15.w, r15.w
mul r15.z, r15.z, r15.w
mul r5.z, r15.z, r5.w
mov o0, r5
mad r6.xy, r0, c4.x, r12.x
mov o1.xy, r6
// a corner where no ground is known (the map still holds exactly 1 there): nothing may be seen towards it
add r6.x, r1.x, c11.x
mov r6.y, r6_abs.x
slt r6.y, r6.y, c11.y
mul r3.z, r3.y, r1.y
mad o1.z, r6.y, -c11.z, r3.z
mad_sat r6.x, r4.x, c13.x, c13.y
mad r6.x, r6.x, -c13.z, c13.w
mad_sat r6.y, r4.x, c14.x, c14.y
lrp r6.z, r6.y, c14.z, r6.x
mov o1.w, r6.z
