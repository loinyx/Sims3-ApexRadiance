# Window Sunlight's pass

Draws the pass of `patches/sun_rays_patch.cpp` on a real Direct3D 9 device, in a hidden window and without the game. The scene is a room with two
windows, a doorway, furniture, a plant and a Sim, drawn the way the game draws them: matrices in the shaders' registers, int16
vertices, a sun shadow map round the camera, walls cut away toward the camera. `glass`, `arch` and `curtain` put real windows, doors and
arches into the walls and compare every place on the floor with whether the sun's ray gets through the opening, in by one face of its frame
and out by the other. `faults.inc` and `square.inc` hold
one scene for each fault found so far; each fails on the code before its fix. `dust` (`dust.inc`) finds where each mote hangs from two
cameras and looks for it with a third. `rooms` checks the share of the game's own sunbeam the rooms are lit with, while the effect
comes in, draws, loses the depth and goes. With `SUN_RAYS_NIGHT=1` a stand-in for Night Lighting makes the
scene's draws itself, as in the game with it on: run every scene both ways.

```powershell
tools/sun_rays_test/run.ps1                              # every scene
tools/sun_rays_test/run.ps1 -Only patch                  # one: patch, glass, arch, curtain, sim, soft, glow, glowline, shafts, clock, lots, dust, state, time, reset, lamps, rooms,
                                                         # or a scene of faults.inc or square.inc (upstairs, afar, flowers, ...)
tools/sun_rays_test/run.ps1 -Pictures C:/some/folder     # also saves the pictures
```

`-Patch` and `-Features` run the same scenes with another version of the patch and its headers, to compare two versions. `SUN_RAYS_LOG=1`
prints the pass's log. Needs the x86 MSVC toolchain and a card with INTZ depth.

It does not show how the game's own textures, lamps and lots look: that is the in-game test plan in
[docs/validation/sun-rays.md](../../docs/validation/sun-rays.md).
