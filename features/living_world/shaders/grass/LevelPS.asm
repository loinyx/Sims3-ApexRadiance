ps_3_0
// only the depth counts; nothing where no ground is known
dcl_texcoord0 v0.xyz
mov r0, v0.z
texkill r0
mov oC0, r0
