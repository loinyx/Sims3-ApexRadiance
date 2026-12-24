# Skip What's Out of View: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current behaviour is
described in [features/performance/skip-out-of-view.md](../features/performance/skip-out-of-view.md).

### 2026-12-23: what the shadows and the reflection cost

**Context:** the shadows of 5.0.0 were to be made as cheap as possible, the game's own as well, with no change in the
picture. The passes of the frame function were timed in the game at five views, paused, at 3840 x 2160.

**Finding:** the sun's shadow map takes 0.5 to 2.2 ms of a frame of 7.6 to 15 ms, and the water's reflection 0.7 to 1.7 ms, the
latter in every view tried, most without water. The game tests what it draws into the map against the map's own square,
never against the picture; the sea's tiles lie under dry land too.

**Outcome:** both passes ask first what the picture can show. Reusing the last map, leaving out small things and
stopping the pass at night were looked at and rejected: each changes the picture.

### 2026-12-23: the light of windows went with the reflection

**Context:** pictures with the feature on and off at 13 views were compared pixel by pixel.

**Finding:** wherever the reflection was left out, Window Sunlight was missing. The effects took the camera from the
draws' constants c40..c43, which only some 10 of 7661 shaders read; the one pass that sets them every frame is the
reflection's, so the camera in use had always been its mirrored copy, turned back. A first correction compared the
game's camera with that of the draws and gave way when they differed, which preferred an old camera to the right one.

**Outcome:** the camera is read from the game and checked against its own eye. All 13 views are now the same with the
feature on and off. It also gives the effects a camera where there is no water at all.

### 2026-12-23: review

**Finding:** a window's first picture of its roof could come from a shadow map drawn before the window was known; with
the `shaders` command line switch at a lower tier, pools are kept in another list and would have lost their reflection.

**Outcome:** the first look at the roof is followed by a second one a frame later; at those tiers the reflection is
always drawn. Things the game marks as never tested are always kept.

### 2026-12-24: settings given to the graphics card twice

**Context:** the game sets many device states that are already set; leaving those calls out changes nothing on screen.

**Finding:** counted at four views, 240 to 270 sampler states and 190 to 235 render states a frame repeat what is set. One such call
takes 5.5 ns, so all of them together take under 0.005 ms.

**Outcome:** rejected. A filter in front of every call would cost more than it saves.
