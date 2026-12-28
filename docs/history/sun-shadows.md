# Sun Shadows: history

Dated investigations behind [features/sun-shadows.md](../features/sun-shadows.md). Entries are appended, never
rewritten. Menu placement decisions are in [ui.md](ui.md).

### 2026-12-08: dawn and dusk shadows, the low-sun floor

**Context:** from 05:00 to 19:00 the sky holds its light about 0.7° above the horizon while the sun is down, so the
direct term is about 1 % of the ambient and no shadow shows in early morning or late afternoon.

**Finding:** the day and night branches of the sky's light build meet at `0x00C15103`; the light vector `sky+0x7F0` can
be raised there without touching the azimuth or w.

**Outcome:** Sun Shadows raises the light to at least 12°, weighted by the game's light colour (none at 0, so the
05:00 / 19:00 switch stays the game's). `tools/low_sun_test` checks the math.

### 2026-12-08: the day/night flip popped

**Context:** at the game's dawn and dusk edges the day and night branches swap the light's azimuth, Darkness and the
moon colour in one frame: shadows jumped and the ground flickered.

**Finding:** the edges move with Seasons, but the sky's own fields give them every frame. A photo or thumbnail capture
(`0x00C15E00`) sets `sky+0x884` to its own hour while the branch test still reads the live clock.

**Outcome:** the light colour fades to 0 within 15 game minutes of each edge and the direction, Darkness mix and moon
share flip where it is 0; full day and full night are unchanged. Captures with an hour of their own skip the handover.
Inside the fade the low-sun floor takes the colour's weight (at least 1 − share), so the morning twilight keeps its old
floor outside the fade. Developer switch `twilight_handover` (on) for A/B.

### 2026-12-08: Shadow length

**Context:** the midday sun gives short ground shadows, and the game has no setting for a lower sun.

**Finding:** SkyCommon's skew (`0x9B4`) and minimum (`0x9B8`) would do it only where the minimum is under 1; most
worlds set it to 1, so the skew does nothing. Dividing the light's height tangent at the merge point (`0x00C15103`),
before the 12° floor, works in every world.

**Outcome:** *Shadow length* (100 to 300 %) divides the tangent; nothing is written at 100 % and the moon is untouched.
Rejected: writing SkyCommon's skew or minimum (no effect in most worlds; `sky+0x9B8` is never written).

### 2026-12-08: Softness without a restart

**Context:** shaders the game made before Sun Shadows was turned on kept the game's hard edge until the game restarted,
and the menu carried a restart note.

**Outcome:** turning the feature on starts a new shader generation; those shaders go through the first-bind rewrite at
their next bind (at most 16 a frame), flipped at the next BeginScene after the disc constants are uploaded. A refused
new copy keeps the earlier copy. The restart note and its translations were removed.

### 2026-12-08: tree shadows on plants and bush shadows

**Context:** picking extra tree casters from the camera list every pass dropped a tree's shadow for a frame when its
camera LOD changed or it left the view, worst with long shadows. Shrub leaf cards cast facing the light and receive
facing the camera, so bushes shadowed themselves.

**Outcome:** the pick (`features/tree_casters.h`) takes the sun list's trees held only at another sub-item, then the
camera's, and keeps a picked tree for 30 passes while either list holds it (`tools/tree_casters_test`). Shrubs cast last
under a 0.3 m depth bias from the light matrix's depth row, applied only after the lot light bridge has learned the
matrix layout, and the device's bias is put back. Shadows on trees adds the foliage eye-drift offset to the camera eye
(up to 1.7 m of lag while the camera moves).
