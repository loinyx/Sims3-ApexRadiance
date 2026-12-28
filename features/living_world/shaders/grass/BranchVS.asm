vs_3_0
// a branch on the ground, or the roots of a fallen tree | c0-3 view | c4 map | c5 where, height above its place, scale | c6 cos, sin, tilt while falling, 1 on any ground | c7 cos, sin of the fall, where the hinge is, how high it lies
def c10, 0.5, 1, 0, 0.09
def c11, -1, 1, 0.003, 0.4
def c14, 1.5, 0, 0.0005, 0
dcl_position v0
dcl_texcoord0 v1
dcl_2d s0
dcl_position o0
dcl_texcoord0 o1
dcl_texcoord1 o2.xy
mov r12, c5
mad r1.xy, r12, c4.x, c10.x
mov r1.zw, c10.z
texldl r1, r1, s0
// where the map knows no ground at all it holds a plain 1: the height told instead, never the height of the eye
add r8.w, r1.x, -c10.y
mov r8.w, r8_abs.w
slt r8.w, r8.w, c14.z
lrp r9.w, r8.w, c8.x, r1.x
mov r1.x, r9.w
slt r11.x, c11.w, r1.y
mov r13, c6
max r11.x, r11.x, r13.w
min r11.x, r11.x, c11.y
mul r11.x, r11.x, r12.w
mul r2.xyz, v0, r11.x
mad r2.y, r2.x, c6.z, r2.y
add r9.x, r2.x, -c7.z
mul r8.x, r9.x, c7.x
mad r8.x, r2.y, c7.y, r8.x
mul r8.y, r2.y, c7.x
mad r8.y, r9.x, -c7.y, r8.y
add r2.x, r8.x, c7.z
mov r2.y, r8.y
mul r3.x, r2.x, c6.x
mad r3.x, r2.z, -c6.y, r3.x
mul r3.z, r2.x, c6.y
mad r3.z, r2.z, c6.x, r3.z
add r3.x, r3.x, c5.x
add r3.z, r3.z, c5.y
mad r4.xy, r3.xzzw, c4.x, c10.x
mov r4.zw, c10.z
texldl r4, r4, s0
// where no lawn is known beside it, the height of its own place
slt r11.y, r4.y, c11.w
lrp r5.x, r11.y, r1.x, r4.x
// a wound in a roof: its height is told
slt r11.z, r13.w, c14.x
mul r5.x, r5.x, r11.z
add r3.y, r5.x, r2.y
add r3.y, r3.y, c5.z
add r3.y, r3.y, c7.w
mov r3.w, c10.y
dp4 r6.x, r3, c0
dp4 r6.y, r3, c1
dp4 r6.z, r3, c2
dp4 r6.w, r3, c3
mov o0, r6
mov o1, v1
mad r7.xy, r3.xzzw, c4.x, c10.x
mov o2.xy, r7
