vs_3_0
// c4 map: 1/window, half texel, ground height offset | c5 eye | c6 full to, power, fade from, 1/fade length
// c7 height, width, pixel at 1 m, part wanted | c8 time, sway, half pixel of the screen | c9 how much ground counts as grass
def c10, 0.5, 1, 0, 3
def c11, 4, -0.10, -0.35, 5
def c12, 0.55, 0.9, 0.1, 0.0001
def c13, 6.2831853, -3.14159265, 0.7, 0.6
def c14, 2.8, 0.85, 0.25, 1.0
def c30, 0.55, 0.31, 1.3, -0.9
def c16, 1.7, 3.1, 0.15915494, 0.35
def c17, 0.8, 0.6, 0.45, -0.3
def c18, 0.60, 0.92, 0.84, 0.34
def c19, 9, 0.03, 0.05, -0.5
def c20, 0.5, 0.0009, 0, 0
def c24, 0.13, 0.52, 0.88, 0 // how light a blade is: foot, and what is added on the way up
def c21, 0.3, 0.35, 0.999999, 0
def c22, 0.00426, -0.1064, 0, 1 // now from 9 to 49 m // from 8 to 24 m the depth sinks to 15%
def c23, 0.0222222, -3.7777778, 0, 0.80 // and light and dark within a blade come closer together // from 40 to 65 m the lawn seen from afar takes over the shade
dcl_position v0      // root x,z in the patch
dcl_texcoord0 v1     // rank, turn, size, lean
dcl_texcoord1 v2     // side, along, tint
dcl_texcoord2 v3     // where the patch lies
dcl_2d s0
dcl_2d s1 // how uneven the lawn is: height and thickness, the way it lies
dcl_2d s2 // the map once more, smoothed
dcl_2d s3 // where someone has walked: how flat, and which way | c28 1/width, where the map lies, on
def c29, 2, -1.0039216, 0.84, 0.72
def c25, 0.0277778, 0.58, 0.85, 0.55
def c27, 110, 5, 0, 0
def c26, 0.7, 0.91, 0.27, 0.65
dcl_position o0
dcl_texcoord0 o1.xyz
mov r13, v0
add r0.xy, v3, r13
mov r12, c10
mad r1.xy, r0, c4.x, r12.x
add r1.xy, r1, c4.y
mov r1.zw, c10.z
texldl r1, r1, s0
mad r2.xy, r0, c4.x, r12.x
add r2.xy, r2, c4.y
mov r2.zw, c10.z
texldl r2, r2, s2 // how much of the place is pavement, seen finely
mad r2.y, r2.y, c8.z, c8.w
// the edge of a pavement, finer than the map: blades grow right up to it
slt r3.x, r1.y, -c10.x
slt r3.y, c10.z, r2.y
mul r3.z, r3.x, r3.y
add r3.w, c10.y, -r3.z
mad r1.y, r1.y, r3.w, r3.z
add r3.w, c10.y, -r3.x
slt r3.z, r2.y, c10.z
mul r3.z, r3.z, r3.w
add r3.z, c10.y, -r3.z
mul r1.y, r1.y, r3.z
max r1.y, r1.y, c10.z // -1 marks a road
mov r15, c10
mad r10.xy, r0, c4.x, r15.x
add r11.xy, r10, c20.y
mov r11.zw, c10.z
texldl r11, r11, s0
max r11.y, r11.y, c10.z
mov r10.zw, c10.z
add r10.xy, r10, -c20.y
texldl r10, r10, s0
max r10.y, r10.y, c10.z
add r10.w, r11.y, r10.y
mad_sat r10.w, r10.w, c21.y, c21.x
mov r14.w, r10.w
mov r2.x, r0.x
add r2.y, r1.x, c4.z
mov r2.z, r0.y
mov r2.w, c10.y
// uneven: patches and clumps, always at the same place
mov r12, c25
mad r15.xy, r0, r12.x, c9.zwzw
mov r15.zw, c10.z
texldl r15, r15, s1
// how far, how dense, how big
add r3.xyz, r2, -c5
dp3 r3.w, r3, r3
rsq r3.w, r3.w
rcp r4.x, r3.w
mul r3.x, c6.x, r3.w
pow r3.x, r3.x, c6.y
min r3.x, r3.x, c10.y
mul r3.y, r3.x, c7.w
mad_sat r3.z, r15.x, c26.x, c26.w
mul r3.y, r3.y, r3.z
mul r4.w, v1.x, v1.x // the order of a blade, kept finely where only few are drawn
add r4.y, r3.y, -r4.w
mul r4.y, r4.y, c11.x
rcp r4.z, r3.y
mul_sat r4.y, r4.y, r4.z
mad r4.z, v2.z, c11.z, c11.y
add r4.z, r1.y, r4.z
mul_sat r4.z, r4.z, c11.w
mul r4.y, r4.y, r4.z
add r4.z, c6.z, -r4.x
mul_sat r4.z, r4.z, c6.w
mul r4.y, r4.y, r4.z
mul r5.x, v1.z, v1.z
mad r5.x, r5.x, c12.y, c12.x
mad r5.x, v2.z, c12.z, r5.x
mul r5.x, r5.x, c7.x
mad r5.y, r15.x, c25.z, c25.y
mul r5.x, r5.x, r5.y
// far off a blade grows with the distance, so that it keeps its shape on the screen
mul r5.y, r4.x, c7.z
mul r5.y, r5.y, c27.x
max r5.y, r5.y, c10.y
mul r5.x, r5.x, r5.y
mul r5.x, r5.x, r4.y
mul r5.x, r5.x, r14.w
//
// which way it leans
mad r6.x, v1.y, c13.x, c13.y
sincos r7.xy, r6.x
// width: never thinner than a pixel
rcp r5.y, r3.y
pow r5.y, r5.y, c20.x
min r5.y, r5.y, c27.y
mad r5.z, v2.z, c13.w, c13.z
mul r5.y, r5.y, r5.z
mul r5.y, r5.y, c7.y
mul r5.z, r4.x, c7.z
mul r5.z, r5.z, c14.x
max r5.y, r5.y, r5.z
mul r5.w, v2.y, v2.y
mov r12, c10
mad r5.z, r5.w, -c14.y, r12.y
mul r5.y, r5.y, r5.z
mul r5.y, r5.y, c4.w // a blade drawn as a single triangle is a little wider, to cover as much
mul_sat r5.z, r4.y, c10.w
mul r5.y, r5.y, r5.z
// lean and breeze
mad r6.x, v1.w, c14.w, c14.z
mul r6.x, r6.x, r5.x
mul r6.x, r6.x, r5.w
mul r8.xy, r7, r6.x
mad r9.x, r15.y, c13.x, c13.y
sincos r10.xy, r9.x
mul r9.y, r5.x, r5.w
mul r9.y, r9.y, c25.w
mad r8.xy, r10, r9.y, r8
mul r9.x, r0.x, c30.x
mad r9.x, r0.y, c30.y, r9.x
mov r12, c16
mad r9.x, c8.x, r12.x, r9.x
mul r9.y, r0.x, c30.z
mad r9.y, r0.y, c30.w, r9.y
mov r12, c16
mad r9.y, c8.x, r12.y, r9.y
mov r12, c10
mad r9.xy, r9, c16.z, r12.x
add r9.xy, r9, c9 // the breeze belongs to the place, not to the camera
frc r9.xy, r9
mad r9.xy, r9, c13.x, c13.y
sincos r10.y, r9.x
sincos r11.y, r9.y
mul r9.x, r10.y, c10.x
mad r9.x, r11.y, c14.z, r9.x
add r9.x, r9.x, c16.w
mul r9.x, r9.x, c8.y
mul r9.x, r9.x, r5.x
mul r9.x, r9.x, r5.w
mul r9.x, r9.x, c17.z
mad r8.xy, r9.x, c15, r8 // c15: the way the wind blows
// pressed flat by feet: the blade lies along the way they went
mul r11.xy, r0, c28.x
mov r12, c28
add r11.xy, r11, r12.yzyz
mov r11.zw, c10.z
texldl r11, r11, s3
mul r11.x, r11.x, r12.w
mad r11.yz, r11, c29.x, c29.y
mul r9.x, r5.x, r5.w
mul r9.x, r9.x, c29.w
mul r10.xy, r11.yzyz, r9.x
lrp r12.xy, r11.x, r10, r8
mov r8.xy, r12
mad r11.w, r11.x, -c29.z, c10.y
mov r13, v2
mul r9.y, v1.w, r13.y
mov r12, c10
mad r9.y, r9.y, c17.w, r12.y
mul r9.y, r9.y, v2.y
mul r9.y, r9.y, r11.w
mul r9.y, r9.y, r5.x
add r9.z, v2.x, -c10.x
mul r9.z, r9.z, r5.y
mad r6.x, -r7.y, r9.z, r8.x
mad r6.z, r7.x, r9.z, r8.y
mov r6.y, r9.y
add r6.xyz, r6, r2
mov r6.w, c10.y
mad_sat r14.x, r4.x, c22.x, c22.y
mul r14.y, r14.x, c22.z
mul r14.y, r14.y, r9.y
mov r7, r6
add r7.y, r7.y, -r14.y
dp4 r14.z, r7, c2
dp4 r14.w, r7, c3
rcp r14.w, r14.w
mul r14.z, r14.z, r14.w
dp4 r8.x, r6, c0
dp4 r8.y, r6, c1
dp4 r8.w, r6, c3
mul r8.z, r14.z, r8.w
// where the root lies on the map of colours, a little beside it so that neighbours differ
dp4 r9.w, r2, c3
mov r12, c10
mad r9.xy, r0, c4.x, r12.x
mov r10.x, v1.y
mov r10.y, v1.z
add r10.xy, r10, -c10.x
mul r10.xy, r10, c20.y
add o1.xy, r9, r10
mov r13, v2
mul r10.z, r13.y, r13.y
mad r10.x, r13.y, c24.y, c24.x
mad r10.x, r10.z, c24.z, r10.x
mad r10.y, v1.z, c18.w, c18.z
mul r10.x, r10.x, r10.y
mad r10.y, r15.x, c26.z, c26.y
mul r10.x, r10.x, r10.y
add r10.z, c22.w, -r10.x
mul r10.z, r10.z, r14.x
mad r10.x, r10.z, c23.w, r10.x
mad_sat r10.y, r4.x, c23.x, c23.y
add r10.y, c22.w, -r10.y
mul r10.y, r10.y, r14.x
mad r10.y, r10.y, -c23.z, c22.w
mul o1.z, r10.x, r10.y
// not wanted: out of the picture
slt r11.x, c19.y, r4.y
slt r11.y, c19.z, r9.w
mul r11.x, r11.x, r11.y
add r11.y, c10.y, -r11.x
mul r8, r8, r11.x
mov r10, c19.x
mov r10.w, c10.y
mad o0, r10, r11.y, r8
