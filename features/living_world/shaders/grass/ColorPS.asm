ps_3_0
// c0-2 view rows x, y, w | c3 window size, -half, half pixel of the screen | c4 how blurred
def c5, 0, 1, 0.5, 1.04 // a little beyond the screen: the lawn reaches its very edge
def c6, -0.3, 3, 0.0001, -0.5
def c10, 0.00015947, 0.00000000, -0.00020367, 0.00018658
def c11, 0.00003117, -0.00035522, 0.00025672, 0.00033484
def c12, -0.00047110, -0.00008333, 0.00044626, -0.00028388
def c13, -0.00014926, 0.00055528, -0.00028469, -0.00054811
def c14, 0.00061763, 0.00022554, -0.00064253, 0.00026524
def c15, 0.00030972, -0.00066192, 0.00022892, 0.00072974
dcl_texcoord0 v0.xy
dcl_2d s0
dcl_2d s1
dcl_2d s2
mov r9, c5.x
add r1.xy, v0, c10.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c10.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c11.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c11.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c12.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c12.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c13.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c13.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c14.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c14.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c15.xyxy
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
add r1.xy, v0, c15.zwzw
mov r1.zw, c5.x
texldl r2, r1, s0
mad r3.x, r1.x, c3.x, c3.y
mad r3.z, r1.y, c3.x, c3.y
mov r3.y, r2.x
mov r3.w, c5.y
dp4 r4.x, r3, c0
dp4 r4.y, r3, c1
dp4 r4.w, r3, c2
max r4.z, r4.w, c6.z
rcp r4.z, r4.z
mul r4.xy, r4, r4.z
mov r5.xy, r4_abs
max r5.x, r5.x, r5.y
add r5.x, c5.w, -r5.x
cmp r5.x, r5.x, c5.y, c5.x
cmp r5.x, r4.w, r5.x, c5.x
add r5.y, r2.y, c6.x
mul_sat r5.y, r5.y, c6.y
mul r5.x, r5.x, r5.y
mul r6.x, r4.x, c5.z
mul r6.y, -r4.y, c5.z
add r6.xy, r6, c5.z
add r6.xy, r6, c3.zwzw
mov r6.zw, c5.x
texldl r7, r6, s1
texldl r8, r6, s2
mad_sat r5.z, r4.z, c4.x, c6.w
lrp r10, r5.z, r8, r7 // fourth channel: how much of it is lawn and not a wall before it
mad r9, r10, r5.x, r9
max r0.w, r9.w, c6.z
rcp r0.w, r0.w
mul r0.xyz, r9, r0.w
mul_sat r1.w, r9.w, c5.w
add r1.w, r9.w, -c5.z
cmp r1.w, r1.w, c5.y, c5.x
mul oC0.xyz, r0, r1.w
mov oC0.w, r1.w
