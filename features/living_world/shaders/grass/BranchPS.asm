ps_3_0
// c0 bark, 1 | c1 how far gone, 1/the light in a lawn, 1 if the picture is of soil | c2 soil
def c5, 0.3, 0.59, 0.11, 0.45
def c6, 0.25, 1.75, 0, 1
def c7, 913.7, 571.3, 0.55, 0.1
def c8, 1.5, 2.5, 0, 0
def c9, 0.01, 0.002, 0.2, 0.42
def c12, 0.011719, 0.000000, 0, 0
def c13, -0.011719, 0.000000, 0, 0
def c14, 0.000000, 0.011719, 0, 0
def c15, 0.000000, -0.011719, 0, 0
def c16, 0.030469, 0.030469, 0, 0
def c17, -0.030469, 0.030469, 0, 0
def c18, 0.030469, -0.030469, 0, 0
def c19, -0.030469, -0.030469, 0, 0
dcl_texcoord0 v0
dcl_texcoord1 v1.xy
dcl_2d s0
dcl_2d s1
texld r0, v0, s0
mov r1.xy, v1
mov r1.zw, c6.z
texldl r1, r1, s1
// where no lawn lies, the light of the lawns around
mov r6, c6.z
add r7.xy, v1, c12
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c13
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c14
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c15
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c16
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c17
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c18
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
add r7.xy, v1, c19
mov r7.zw, c6.z
texldl r7, r7, s1
add r6, r6, r7
mad r1, r6, c9.x, r1
add r3.w, r1.w, -c9.y
max r2.x, r1.w, c9.y
rcp r2.x, r2.x
mul r1.xyz, r1, r2.x
dp3 r2.y, r1, c5
mul r2.y, r2.y, c1.y
max r2.y, r2.y, c9.z
cmp r2.y, r3.w, r2.y, c9.w // no lawn anywhere near
min r2.y, r2.y, c6.y
// leaves from the picture, wood in one colour
add r3.x, v0.w, -c6.x
cmp r4.xyz, r3.x, c0, r0
add r3.y, v0.w, -c8.x
cmp r4.xyz, r3.y, c2, r4
add r3.z, v0.w, -c8.y
cmp r4.w, r3.x, c6.w, r0.w
add r5.x, r4.w, -c5.w
dp2add r5.y, v0, c7, c6.z
frc r5.y, r5.y
add r5.y, r5.y, -c1.x
min r5.x, r5.x, r5.y
mov r5, r5.x
texkill r5
add r6.xyz, r0, r0
add r6.xyz, r6, -c6.w
mad r6.xyz, r6, c1.z, c6.w
mul r4.xyz, r4, r6
add r6.w, r0.w, r0.w
add r6.w, r6.w, -c6.w
mad r6.w, r6.w, c1.z, c6.w
mul r1.xyz, r1, r6.w
mul r4.xyz, r4, r2.y
cmp r4.xyz, r3.z, r1, r4 // the lawn's own colour
mul r4.xyz, r4, v0.z
mov oC0.xyz, r4
mov oC0.w, c6.w
