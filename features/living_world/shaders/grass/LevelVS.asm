vs_3_0
// the bare ground again, to put its depth back where blades stand: same constants as BladeVS
def c10, 0.5, 1, 0, 0
def c11, -1, 0.00001, 1000, 0
def c16, 0.0025, 0, 0, 0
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
mov r2.x, r0.x
add r2.y, r1.x, c4.z
add r2.y, r2.y, c10.w
mov r2.z, r0.y
mov r2.w, c10.y
add r3.xyz, r2, -c5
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
mad r2.y, r4.x, -c16.x, r2.y // a little lower far off: it is drawn simply there
dp4 r5.x, r2, c0
dp4 r5.y, r2, c1
dp4 r5.z, r2, c2
dp4 r5.w, r2, c3
mov o0, r5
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
