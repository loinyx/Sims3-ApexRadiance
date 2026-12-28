# Ambient Occlusion

Ambient Occlusion adds soft shade where surfaces meet: under furniture, in room corners, where walls touch the floor,
and around houses and trees. It is computed from the scene depth after the game draws the 3D world and before bloom and
the interface, so the game's own lighting, colours and UI are untouched. [Sim Occlusion](sim-occlusion.md) can adjust
the shade on Sims and their hair separately.

## Status

| | |
|---|---|
| Availability | Released in 2.1.0. Distance: Released in 2.6.0. Temporal smoothing, Half resolution, Thin object detail and the wait for the drawn world (never on the main menu or load screens): Released in 2.7.0. Temporal smoothing, Thin object detail and Object thickness are removed in 2.11.1; their legacy keys are ignored. The full-resolution colour copy shared with the other screen passes: Released in 2.15.3. Also in map view with a mod that wraps the map view check (Sims3SettingsSetter): Released in 4.3.8 |
| Default | On for new configurations |
| Menu | Image > Ambient Occlusion |
| Configuration | `[patches.AmbientOcclusion]` in `ApexRadiance.toml` |
| Source | [`patches/ambient_occlusion_patch.cpp`](../../patches/ambient_occlusion_patch.cpp) |

## The problem

The Sims 3 has no screen-space ambient occlusion. Objects resting on the ground and furniture standing against walls
receive the same ambient light as open surfaces, so scenes look flat and objects seem to float. The game's own bloom
and lamp lighting do not add contact shading.

## How Apex Radiance solves it

Apex Radiance runs a full-resolution GTAO (ground-truth ambient occlusion) pass on the game's depth buffer and blends the
result into the finished 3D image. The result is deterministic: a still camera always produces the same image, with no
temporal noise (the option Refine while the camera is still, on by default with Quality Low, is the one exception). The composite keeps lamp-lit and bright surfaces bright and preserves their colour, so the shade does
not leave a grey film.

Each frame:

1. **Copy** the back buffer.
2. **Linearise depth** into a 9-level pyramid of inverse view depth (1/z).
3. **March** the GTAO horizons for every pixel, with a contact radius (0.6 m) and a large radius (2.0 to 2.5 m),
   weighted by the surface normal. A fixed 4x4 pattern varies the directions per pixel, so there is no per-frame
   noise.
4. **Blur** with a depth-aware filter that keeps edges sharp.
5. **Composite** over the copy. Faint shade is dropped, a multi-bounce term keeps bright and coloured surfaces from
   turning grey, and lamp-lit pixels keep a configurable share of their light.

## Settings

The six direction and smoothing options sit under *Advanced* in the card (Distance and quality).

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Ambient Occlusion (card switch) | `enabled` | bool | on | | Turns the effect on |
| Strength | `forca` | float | 158% | 0 to 200% | How dark the shade gets; 0 skips every pass |
| Distance | `distance` | float | 752 m | 25 to 1000 m | View distance where the shade fades out (fade starts at 37.5% of it). Not used in map view |
| Quality | `qualidade` | enum | High | Very Low, Low, Medium, High, Ultra | Directions per pixel: 2, 4, 6, 8, 12. Stored as 4, 0, 1, 2, 3 for compatibility with 2.1.0 |
| Also in map view | `noMapa` | bool | on | | Shades the map view with radii sized for houses and trees (contact 4 m, large 15 m, no distance fade). Needs the map view detection ([camera-and-map-view.md](../engine/camera-and-map-view.md)), which also works when a mod such as Sims3SettingsSetter wraps it |
| Fewer directions when far | `zoomSlices` | bool | on | | One direction count per frame, from the depth at the screen centre: the Quality's count closer than 60 m, 3/4 of it from 60 m, 1/2 from 120 m (at least 2) |
| Steady direction count | `zoomHysteresis` | bool | on | | With Fewer directions when far: the count changes 10% past a threshold and changes back 10% before it (60 m: 66 and 54 m; 120 m: 132 and 108 m) |
| Fewer directions in the open | `blockSlices` | bool | on | | One direction count per 4x4 block of pixels: half the Quality's count where the depth does not bend within reach, the full count elsewhere and one block around |
| Smooth flat surfaces | `blendNormals` | bool | on | | Blended normal reconstruction (XeGTAO's edge weights): no per-pixel pick of the neighbour, so a depth crease along a mesh seam cannot flip the normal pixel by pixel |
| Edge-aware smoothing | `edgeBlur` | bool | on | | The 4x4 box weighs each tap by the AO pass's edge weights instead of the 1/z ratio, and the tent passes are dropped. The AO targets get 4 channels (A16B16G16R16F); without that format the usual blur runs |
| Refine while the camera is still | `temporalStill` | bool | on | | Quality Low only: while the camera is still, each frame uses other directions and joins a history (a plain average of the first 16 frames, then 1/16 per frame). Any camera movement starts again from the fixed pattern |
| Reach | `alcance` | float | 166% | 50 to 200% | Scales all radii |
| Keep lamp light | `protegerLuz` | float | 46% | 0 to 100% | Share of light that bright and lamp-lit pixels keep |
| Developer > Visual effects > Ambient shadows > Show the shade alone | (not saved) | bool | off | | Shows only the shade, in grey (developer mode) |
| (none) | `revisao` | int | 14 | | Settings revision. Older files keep every saved value and only gain missing keys |

All settings apply immediately. Keys from the old combined build (`intensidade`, `raioM`, `visualizar`) are not read.

## Compatibility and interactions

- **Post-scene order:** Ambient Occlusion runs first (order 10), before Edge Smoothing (20) and Depth Blur (30). See
  [architecture.md](../architecture.md).
- **Shared depth:** Depth Blur, Reflections, Edge Smoothing (*depth edges*) and Color's *Emphasize* read the same INTZ
  depth copy; the depth swap stays on while any of them needs it.
- **Picture filters** are applied after the shade, so colour filters also affect it.
- **Compare with the game** (shortcut) turns Ambient Occlusion off together with Night Lighting, Depth Blur and Edge
  Smoothing.
- **Hidden game UI:** when the game UI is hidden, the scene boundary is detected after 20 depth-tested draws, so the
  effect keeps working.
- **Game anti-aliasing:** the effect pauses while the back buffer is multisampled. Use Edge Smoothing instead.
- **Sim Occlusion** adjusts this shade on Sims; see [sim-occlusion.md](sim-occlusion.md).
- **Hardware:** needs R32F texture filtering and G16R16F render targets. Without them the effect stays off and the card
  shows a warning. An option whose own shader or textures cannot be made stays off (logged); the default shade still
  runs. `tools/ao_options_check` checks that the default pass needs none of the options' shaders or textures.

## Limitations

- Surfaces that do not write depth (glass, particles, some transparent materials) show the shade of what is behind them.
- A shorter Distance skips distant GTAO marching, but the copy, pyramid, blur and composite passes still run.

## Technical reference

**Pipeline** (W x H = back buffer):

| Pass | Shader | Output |
|---|---|---|
| Copy | `StretchRect` | Colour copy |
| Linearise | `LinearizePS` | Level 0 of an R32F pyramid of 1/z in 1/m, padded to a multiple of 256 |
| Downsample x8 | `DownPS` | 2x2 average of 1/z (sky excluded) per level |
| GTAO | `GtaoPS` (SLICES 2/4/6/8/12, horizon form) | G16R16F: R = visibility, G = 1/z |
| Blur x4 | `BlurPS` | Box (H, V) then tent, weighted by depth agreement |
| Composite | `CompositePS` | Over the copy, RGB write |

**Depth-aware blur.** Spatial taps are weighted by relative depth agreement. The restored baseline uses a single AO output and does not allocate or sample a separate normal target. There is no temporal history or thin-object thickness pass.

### Full-resolution rendering

The AO pass and blur always use W x H. Half resolution and the unreleased reconstruction option are removed. Old `halfRes` and `reconstruct` keys are ignored,
including when an old profile is applied. Remaining saved settings take precedence as before; built-in presets no
longer request reduced resolution. A player previously using Half resolution will now pay the full-resolution GPU
cost. The horizon, spatial blur, lamp-protection and composite formulas retain their existing full-resolution behavior.

**GTAO details.** Normal from the neighbour with the smaller depth step per axis. Slices at angle `(s + b1) pi / SLICES`,
4 geometric steps per side from 2 px (at 4K, scaled with height) up to the large radius (at most 30% of the height). Each
step reads the pyramid bilinearly at the nearest level to its spacing minus 2 (point mip filter). `b1`, `b2` come from a
4x4 Bayer matrix plus a golden-ratio phase. Contact horizon 0.6 m at strength 1.2; large horizon 2.0 m (near) to 2.5 m
(far) at strength 0.5 to 0.8, blending between 20 and 40 m. XeGTAO falloff (full to 38.5% of the radius). Exact `acos`.
Isolated pixels (leaf edges, thin rails) fade out. Off-screen samples count as sky.

**The march's arithmetic.** With `c` the pixel's view position and `w0`, `ws` the 1/z of the pixel and of a sample, the
vector to the sample times `ws` is `c (w0 - ws) + r D`, where `D` is the march's step per pixel at 1 m and constant along
a slice. The horizon needs only dot products of it, and those follow from `w0 - ws`, `r dot(D, view)` and `r^2 D^2`: no
view position is built per sample. The radius along the march is multiplied from step to step, and the point where a
side leaves the screen is found once per slice. The arc of a horizon `h` is
`(sin h (sin h cos n - cos h sin n) + h sin n) / 2`, equal to GTAO's `(cos n + 2 h sin n - cos(2h - n)) / 4`. The image
is the same as with the vectors written out (offline check: at most 0.25 of a level apart, from the 16-bit target).

**Fewer directions when far** (`zoomSlices`). A 1x1 pass picks the frame's tier (0, 1 or 2) from the 1/z at the screen
centre (pyramid level 7, bilinear). Every pixel reads that tier and picks the same count, so every 4x4 block keeps one
direction set and the box still cancels the interleave (a per-pixel count broke it and looked blotchy; see
[the profile notes](../history/ambient-occlusion.md)). Each count spreads its own angles, `(s + b1) pi / count`.
Thresholds are 60 m and 120 m along the view axis; a count change moves the image by about 0.1 of a level on average
(offline check). Thresholds are not yet tuned in game.

**Steady direction count** (`zoomHysteresis`). The tier pass also reads the last frame's tier (two 1x1 targets, swapped
each frame, no read-back): the view leaves a tier 10% past its threshold and returns 10% before it. Without it, a camera
resting at a threshold can change the count from one frame to the next.

**Smooth flat surfaces** (`blendNormals`). The normal is the sum of the four quadrant normals (left-up, up-right,
right-down, down-left), each weighted by the product of its two edge weights, `saturate(1.25 - e / (0.011 z))` with the
slope-adjusted depth step `e` (XeGTAO, Intel, MIT). On a plane all four are parallel, so the result is the plane.

**Fewer directions in the open** (`blockSlices`). A pass at a quarter of the width and height gives each 4x4
block of pixels (the blocks of the Bayer interleave) a tier, so a count never changes inside a block and each block
keeps one direction set. A block keeps the full count where the depth bends within reach: 1/z is linear across the
screen on a plane, so its second difference over one texel either side is 0 on an open surface. The pass takes it at
pyramid levels 2 to 8 (texels of 4 to 256 px, up to the large radius on screen) and compares the largest with 0.05%
of the block's 1/z. Sky and off-screen neighbours bend nothing; a level whose taps would leave the screen is skipped.
A second pass gives each block the lowest tier of its 3x3 blocks, so the count changes one block away from anything
that bends, and never below the frame's tier. Open blocks use half the count (ASSAO's importance map decides a sample
count the same way, from a low-resolution map that is then spread). Each count spreads its own angles. Offline check
(High, 1080p): 67 to 78% of the blocks at half the count, the image within 0.01 of a level of the default on average,
contact shade 100.0%, and the shade step across block edges where the count changes equal to the default image's.
Objects thinner than about a seventh of their distance to a block (in pixels) can be missed at the coarse levels;
the block then gets the lower Quality's noise, not a different shade. The threshold is not yet tuned in game.

**Edge-aware smoothing** (`edgeBlur`). The option variants of GtaoPS also write two soft edge weights per pixel, towards
the right and the lower neighbour: `saturate(1.25 - e / (0.011 z))` with the slope-adjusted depth step `e` (XeGTAO's
`XeGTAO_CalculateEdges`, Intel, MIT). An edge has one weight, read from its left or upper pixel, so both sides agree
(XeGTAO packs four weights per pixel and multiplies the two sides). The blur keeps the 4x4 box support
(0.5 1 1 1 0.5 across, then down), which the interleave needs, and weighs each tap by the product of the edge weights
on the way to it. The tent passes are dropped: two blur passes instead of four. Offline check (High, 1080p): 0.14 to
0.19 of a level from the default on average, open-floor roughness 0.007 to 0.008 against 0.005 to 0.006 (no interleave
left), contact shade 100 to 104% of the default, and the shade step at silhouettes 10 to 14% larger.

**Refine while the camera is still** (`temporalStill`, Quality Low). Temporal smoothing was removed in 2.11.1 because
it breathed and trailed ([history](../history/ambient-occlusion.md)). This option accumulates only while the camera is
still, so a moving camera always shows the plain deterministic pass:

- The camera counts as still while no point of the view moves more than 0.25 px from the last frame (5 screen points
  at 2 and 200 m through `last view-projection x inverse(this one)`). The first still frame is the fixed pattern and
  starts the history. Any movement empties it.
- Each later frame shifts the slice angle and the step offset by a golden-ratio step and renders the AO as usual. A
  full-screen pass then blends it with the history, before the blur: a plain average of the first 16 frames, then 1/16
  per frame.
- The history is read by reprojecting the pixel with the camera alone, from its 1/z (the game gives no motion vectors).
  It is dropped where its 1/z is more than 2% from the pixel's (something moved there) or it lies off screen.
- The history is clamped to this frame's AO before the blur in the 3x3 pixels around. A shade whose object left is cut
  in one frame; the removed version clamped to an already averaged range and followed the noise.

Offline check (Low, 1080p, 40 m, 32 still frames): 0.08 of a level from Ultra on average against 0.15 for plain Low; a
removed counter leaves 0.00 levels of its shade after one frame; between two late frames the image changes by 0.015 of
a level on average, 0.05% of the pixels by more than 1 level and one pixel by up to 9 levels (thin outlines, where the
clamp moves with the directions). Plain Low does not change at all, so this flicker is the cost to judge in game.
Unverified in game: whether the camera matrix is bit-stable at rest, moving Sims and leaves, and reprojection under a
slow drift (the offline check holds the camera exactly still).

The option variants compile separately from the default pass (bit 0: reads the frame's tier, used by every option
that needs the looped pass; bit 1: Smooth flat surfaces). Their 4-step march is a loop instead of unrolled, to stay
within ps_3_0's 512 instruction slots (default 435 to 437, options 356 to 372). With every option off the AO pass is
the same bytecode as before.

**Composite.** `v = 1 - saturate((1 - ao - 0.05) / 0.95)`, then per channel
`m = MultiBounce(v, min(0.9, colour^2.2))` (Jimenez 2016), then `m = lerp(m, 1, saturate((luma - 0.35) * 2.5) * keep)`.
With the Banding Fix on, `colour x m` then gets the Banding Fix's grain (its Strength and phase, the same clamp-aware
triangular law; [banding-fix.md](banding-fix.md)) only where the shade changed the pixel, from the R2 pattern with its
coefficients swapped, `frac(dot(vPos, (0.5698403, 0.7548777)) + phase)`, which does not correlate with the scene's grain.

**Camera.** Near plane, depth scale and field of view come from `PostScene` (vertex-constant votes over the first 24
scene draws). Fallback: near 0.25, A 1.00008, `tanY = 1/4.293`. See
[engine/camera-and-map-view.md](../engine/camera-and-map-view.md).

**Resources.** R32F pyramid (3840x2304 with 9 levels at 4K) plus 8 one-level targets, two G16R16F targets at full screen size and a colour copy. The colour copy is made and read inside the AO pass only, so
it is the full-resolution copy shared with Edge Smoothing, Depth Blur and Picture (`SceneCopy`,
[architecture.md](../architecture.md#43-post-scene-chain-and-the-intz-depth-share)). No temporal history targets are allocated. Everything is released on
device reset and rebuilt on the next frame.

**Cost** at 3840x2160, native D3D9, RTX 4070 Ti SUPER:

| Quality | Slices | Total |
|---|---|---|
| Very Low | 2 | 1.3 ms |
| Low | 4 | 1.8 to 2.0 ms |
| Medium | 6 | 2.5 to 2.65 ms |
| High | 8 | 3.0 to 3.2 ms |
| Ultra | 12 | 4.1 to 4.5 ms |

About 0.55 ms is fixed (copy and pyramid 0.26, blur 0.2, composite 0.09).

The table is from before the march's arithmetic was shortened and was not measured again on that card. On a laptop RTX
4070 at 2560x1600, clock held at 1500 MHz, the in-game timer went from 2.58 to 2.35 ms at Low, 3.94 to 3.46 ms at High
and 5.47 to 4.75 ms at Ultra (all passes, default options, the old and the new shader in turn in the same paused view).

The pass times itself with timestamp queries read a few frames later (every frame in a developer build, every 250 ms in
a public one). The card shows the smoothed value, and while the pass runs the log gets
`[AO] GPU ms: mean M, max X over N samples (S slices)` every 10 s, from the samples of those 10 s. Not checked under the
Remix bridge: without timestamp data there is no line.

## Rejected approaches

- Half-resolution AO reading one of the four depth pixels: caused the "micro dots" reports. The later reduction path read the 2x2 average instead; both reduction and upsampling are removed in local revision 12.
- Temporal smoothing and visibility-bitmask detail are removed. The AO uses the deterministic horizon path and spatial filtering.
- Radii in near-plane units: shade breathing with zoom.
- HBAO with a plain multiply: dirty and grey, too weak when toned down.
- Fast `acos` approximation: 0.5% bias for no measurable gain.
- Trilinear pyramid filtering: most of the original cost, no visual gain.

Details in [history](../history/ambient-occlusion.md) and [removed-features.md](../removed-features.md).

## See also

- [Sim Occlusion](sim-occlusion.md)
- [Validation](../validation/ambient-occlusion.md)
- [History](../history/ambient-occlusion.md)
- [Architecture: post-scene chain and INTZ depth share](../architecture.md)

## Alternative AO study

HBAO is a separate estimator being studied as an optional future method. It is not included in the release.
The current full-resolution GTAO remains the only scene AO method and the default. No CACAO/FSR implementation is
integrated. The removed reconstruction experiment was an upsampling method, not an alternative AO algorithm.
