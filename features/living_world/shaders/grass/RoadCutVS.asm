vs_3_0
// a road or a pavement where it stands in the picture | c0-3 view, c4-6 its place in the world, c7 where the map's middle lies, a little nearer
def c10, 1, 0, 0, 0
dcl_position v0
dcl_position o0
dcl_texcoord0 o1
rcp r0.w, v0.w
mul r0.xyz, v0, r0.w
mov r0.w, c10.x
dp4 r1.x, r0, c4
dp4 r1.y, r0, c5
dp4 r1.z, r0, c6
mov r1.w, c10.x
add r2.xyz, r1, -c7
mov r2.w, c10.x
dp4 r3.x, r2, c0
dp4 r3.y, r2, c1
dp4 r3.z, r2, c2
dp4 r3.w, r2, c3
mad r3.z, r3.w, -c7.w, r3.z
mov o0, r3
mov o1, c10.x
