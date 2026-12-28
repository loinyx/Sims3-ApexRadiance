vs_3_0
// leaves the storm carries along: as with the rain, a box before the eye that repeats without end
// c0-3 to the screen, c4-7 to the picture of what lies open to the sky | c8 how far blown, a pixel at 1 m | c9 size of the box | c10 its corner
// c11 eye, strength | c12 size of a leaf | c13 z: the time
def c16, 0.5, 2, 1, 5
def c17, -2.4, 0.5, 6.2831853, -3.14159265
def c18, 0.6, 0.8, 0.9, 0.45
def c19, 7.3, 3.1, 0.35, 0.5
dcl_position v0
dcl_texcoord0 v1
dcl_position o0
dcl_texcoord0 o1
dcl_texcoord1 o2
dcl_texcoord2 o3.xy
add r0.xyz, v0, c8
frc r0.xyz, r0
add r5.xyz, r0, -c16.x
mov r5.xyz, r5_abs
mad r5.xyz, r5, -c16.y, c16.z
mul_sat r5.xyz, r5, c16.w
mul r5.w, r5.x, r5.y
mul r5.w, r5.w, r5.z
mad r1.xyz, r0, c9, c10
// how it turns
mad r9.x, v1.z, c19.x, v0.x
mad r9.z, v0.y, c18.z, c19.z
mad r9.x, r9.z, c13.z, r9.x
mad r9.y, v1.z, c19.y, v0.z
mad r9.w, v0.z, c18.z, c19.w
mad r9.y, r9.w, c13.z, r9.y
frc r9.xy, r9
mad r9.xy, r9, c17.z, c17.w
sincos r10.xy, r9.x
sincos r11.xy, r9.y
// it does not fly straight
mad r1.y, r11.y, c18.x, r1.y
mad r1.x, r10.x, c18.w, r1.x
mad r1.z, r11.x, c18.w, r1.z
add r2.xyz, r1, -c11
dp3 r2.w, r2, r2
rsq r2.w, r2.w
rcp r2.w, r2.w
add r6.z, r2.w, c17.x
mul_sat r6.z, r6.z, c17.y
mul r5.w, r5.w, r6.z
mul r5.w, r5.w, c11.w
mad r6.x, v1.z, c18.y, c18.x
mul r6.x, r6.x, c12.x
mul r6.y, r2.w, c8.w
max r6.x, r6.x, r6.y
add r7.xy, v1, -c16.x
mul r7.xy, r7, c16.y
mul r7.xy, r7, r6.x
mul r3.x, r10.x, r7.x
mov r3.y, -c18.x
mul r3.y, r3.y, -r7.x
mul r3.y, r3.y, r11.y
mul r3.z, r10.y, r7.x
mul r4.x, r10.y, r11.y
mul r4.x, r4.x, -r7.y
mul r4.y, r11.x, r7.y
mul r4.z, r10.x, r11.y
mul r4.z, r4.z, r7.y
add r8.xyz, r1, r3
add r8.xyz, r8, r4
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
mov o1.w, v0.x
mad r7.xy, r1.xzzw, c13.w, c14
mov o3.xy, r7
