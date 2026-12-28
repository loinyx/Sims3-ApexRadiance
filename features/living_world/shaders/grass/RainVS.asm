vs_3_0
// rain all around: every drop has its own place in a box before the eye that repeats without end
// c0-3 to the screen, c4-7 to the picture of what lies open to the sky | c8 how far fallen, a pixel at 1 m | c9 size of the box | c10 its corner, part wanted
// c11 eye, strength | c12 the way it falls, length | c13 width
def c16, 0.5, 2, 1, 5
def c17, -2.5, 0.3, 0.55, 0.9
dcl_position v0
dcl_texcoord0 v1
dcl_position o0
dcl_texcoord0 o1.xyz
dcl_texcoord1 o2
add r0.xyz, v0, c8
frc r0.xyz, r0
add r5.xyz, r0, -c16.x
mov r5.xyz, r5_abs
mad r5.xyz, r5, -c16.y, c16.z
mul_sat r5.xyz, r5, c16.w
mul r5.w, r5.x, r5.y
mul r5.w, r5.w, r5.z
mad r1.xyz, r0, c9, c10
add r2.xyz, r1, -c11
dp3 r2.w, r2, r2
rsq r2.w, r2.w
mul r3.xyz, r2, r2.w
rcp r2.w, r2.w
crs r4.xyz, r3, c12
dp3 r4.w, r4, r4
max r4.w, r4.w, c17.z
rsq r4.w, r4.w
mul r4.xyz, r4, r4.w
mul r6.x, r2.w, c8.w
max r6.x, r6.x, c13.x
rcp r6.y, r6.x
mul r6.y, r6.y, c13.x
max r6.y, r6.y, c13.y
add r6.z, r2.w, c17.x
mul_sat r6.z, r6.z, c17.y
mul r5.w, r5.w, r6.z
mul r5.w, r5.w, r6.y
mul r5.w, r5.w, c11.w
slt r6.w, v1.w, c10.w
mul r5.w, r5.w, r6.w
mul r6.x, r6.x, r6.w
add r7.xy, v1, -c16.x
mul r7.x, r7.x, r6.x
mul r7.x, r7.x, c16.y
mad r7.z, v1.z, c17.w, c17.z
mul r7.z, r7.z, c12.w
mul r7.y, r7.y, r7.z
mul r7.y, r7.y, r6.w
mad r8.xyz, r4, r7.x, r1
mad r8.xyz, c12, r7.y, r8
mov r8.w, c16.z
dp4 o0.x, r8, c0
dp4 o0.y, r8, c1
dp4 o0.z, r8, c2
dp4 o0.w, r8, c3
mov r1.w, c16.z
dp4 o2.x, r1, c4
dp4 o2.y, r1, c5
dp4 o2.z, r1, c6
dp4 o2.w, r1, c7
mov o1.xy, v1
mov o1.z, r5.w
