ps_3_0
// its picture shows lawn, paths and earth: only what is green is lawn | c0.x 1 the ground, 0 what stands on it
def c1, 0, 1, 0.02, 0
def c2, 1.04, 1.1, 12, 6
dcl_texcoord0 v0.xyz
dcl_2d s0
texld r0, v0, s0
max r1.w, r0.y, c1.z
rcp r1.w, r1.w
mul r1.xy, r0.xzzw, r1.w
mad r1.xy, r1, -c2, c1.y
mul_sat r1.xy, r1, c2.zwzw
mul r1.x, r1.x, r1.y
mul r2.y, r1.x, c0.x
mov r2.x, v0.z
mov r2.zw, c1.xyxy
mov oC0, r2
