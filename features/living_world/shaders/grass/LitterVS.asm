vs_3_0
// what lies about after a tornado | c0-3 view | c4 map | c5 the place it is counted from, the height told, how much has come down | c6 the wind while it falls
def c10, 0.5, 1, 0, 0.0005
def c11, 14, 9, -4000, 0
dcl_position v0
dcl_texcoord0 v1
dcl_texcoord1 v2
dcl_2d s0
dcl_position o0
dcl_texcoord0 o1
dcl_texcoord1 o2.xy
add r0.xy, v2, c5
mad r1.xy, r0, c4.x, c10.x
mov r1.zw, c10.z
texldl r1, r1, s0
// where the map knows no ground, the height told
add r2.x, r1.x, -c10.y
mov r2.x, r2_abs.x
slt r2.y, r2.x, c10.w
lrp r3.x, r2.y, c5.z, r1.x
add r4.x, v2.z, -c5.w
mul_sat r4.x, r4.x, c11.x
slt r4.y, c6.z, v2.z
mov r5.x, v0.x
mov r5.z, v0.z
add r5.x, r5.x, c5.x
add r5.z, r5.z, c5.y
mad r5.x, r4.x, c6.x, r5.x
mad r5.z, r4.x, c6.y, r5.z
mad r5.y, r4.x, c11.y, v0.y
mad r5.y, r4.y, c11.z, r5.y
add r5.y, r5.y, r3.x
mov r5.w, c10.y
dp4 r6.x, r5, c0
dp4 r6.y, r5, c1
dp4 r6.z, r5, c2
dp4 r6.w, r5, c3
mov o0, r6
mov o1, v1
mad r7.xy, r0, c4.x, c10.x
mov o2.xy, r7
