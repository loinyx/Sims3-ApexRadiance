vs_3_0
// the ground a little raised: the finished blades are laid over the picture with it, behind whatever stands before them | c8.zw half a pixel of the screen
def c10, 0.5, 1, 0, 0.05
def c14, 0.5, -0.5, 0, 0
def c11, -1, 0.00001, 1000, 0
def c16, 0.008, 0, 0, 0
dcl_position v0
dcl_texcoord2 v3
dcl_2d s0
dcl_position o0
dcl_texcoord0 o1
dcl_texcoord1 o2
mov r13, v0
add r0.xy, v3, r13
mov r12, c10
mad r1.xy, r0, c4.x, r12.x
add r1.xy, r1, c4.y
mov r1.zw, c10.z
texldl r1, r1, s0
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
mul r3.y, r3.x, c7.w
add r4.z, c6.z, -r4.x
mul_sat r4.z, r4.z, c6.w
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
mul r7.x, r5.x, c14.x
mul r7.y, r5.y, c14.y
mad r7.xy, r5.w, c14.x, r7
mad o2.xy, r5.w, c8.zwzw, r7
mov o2.zw, r5.w
mad r6.xy, r0, c4.x, r12.x
mov o1.xy, r6
// a corner where no ground is known (the map still holds exactly 1 there): nothing may be seen towards it
add r6.x, r1.x, c11.x
mov r6.y, r6_abs.x
slt r6.y, r6.y, c11.y
max r1.y, r1.y, c10.z // a pavement (-1) counts as bare ground: the blades beside it are seen in full
mul r3.z, r3.y, r1.y
mad o1.z, r6.y, -c11.z, r3.z
mov o1.w, c10.y
