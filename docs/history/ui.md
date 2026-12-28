# Menu UI: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current menu is
described in [ui.md](../ui.md).

### 2026-09-28: Violet menu for players

**Context:** the first standalone menu grew from developer tools and used technical wording.

**Finding:** players needed short plain words, one feature per card and developer items kept apart.

**Outcome:** the menu was reorganised for players with developer items on one Developer page. The same day it got a
design polish (spacing scale, row descriptions, dividers, tinted notes, button styles), a full copy rewrite and the
grouped sidebar with tabbed pages. Later that day, from a mockup: search, changed markers with per-setting
Reset, the undo toast, Profiles, peek, hold to compare, GPU cost chips, "Reload save" badges, inline "Turn on"
dependencies, the status bar, the collapsible sidebar, colour tracks and keyboard use.

### 2026-09-28: Looks presets removed

**Context:** a "Looks" card (Classic / Balanced / Cinematic presets on Overview and in the tour) existed briefly.

**Finding:** applying a look rewrote the player's tuned Night Lights, Picture and Depth Blur values; only the last
change is undoable, so a hand-tuned setup was lost.

**Outcome:** removed. Whole-setup presets are not reintroduced without an explicit request; if they ever return, the
current setup must first be saved as a profile.

### 2026-09-28: colour tracks and "Reload save" badges

**Context:** the Lamp color row (Lighting > Lamps, Pink ... Warm white) and "Light stairs, railings, columns" changed
only after a save loaded again.

**Finding:** players could not tell why nothing changed.

**Outcome:** both rows got an amber "Reload save" chip (tooltip "This change shows after you load a save again"), and
the footer "Some changes show after you reload your save" was removed. The Lamp color row had a gradient track from the
game's pink to warm white and a swatch computed from the real tint math (`LampColourAt` in
`night_terrain_relight_patch.cpp`, the same blend as `ObjectLightBridge::TintStockColour`: stock pink (1, 0.75, 0.79) to
warm white (1, 0.80, 0.62) scaled to the pink's luminance; an approximation of the on-screen colour). Picture's Shadow
and Highlight colors use a hue-circle track. The Lamp color row was later removed from the menu (`LampColourAt` is
unused); only the stairs badge remains.

### 2026-09-29: Stories tab, Rooms at Night card and Performance page

**Context:** story-related options were spread across tabs; the performance features had no page.

**Finding:** everything about stories belonged together.

**Outcome:** Lighting gained the **Stories** tab ("Upper floors light the ground" as the separate
`SplitLevelGroundLight` feature, shown on and disabled with "Already handled by Sims3SettingsSetter ..." when S3SS's
own fix is on; "Outdoor light between floors"; "Seamless walls between floors" and "Indoor light between floors"
(Experimental), disabled with a "Needs ..." note while "Outdoor light between floors" is off), and Buildings gained the
Rooms at Night card ("Darker unlit rooms" + Light left, Blue tint, Soft light on furniture). SYSTEM > Performance was
added with one card of switches.

### 2026-09-30: start note, recommendations and Banding tab

**Context:** a faint brand name in the bottom-right corner was drawn with the terrain, often still under the load
screen, and went unnoticed.

**Finding:** a clear note at every start was more useful.

**Outcome:** the brand note was removed and the "is ready" pill now shows at every start (chosen design: logo, "Apex
Radiance is ready", a dot, "press" and the key in light violet, in a dark rounded pill with a faint violet border).
DXVK (detected by the loaded `d3d9.dll`: not in the Windows folder and containing "dxvk") and official
Sims3SettingsSetter became recommendations: a note in the top-left corner at every start ("Not now" = this session,
"Don't show again" = `[ui] recommend_s3ss = false`, for both), the Overview card and Settings > Compatibility. Color
gained the Banding tab. Profiles gained the Ambient Occlusion part (bit 7) so older masks keep their bits.

### 2026-10-01: page layout before the 2.5.x refinements

**Context:** the page table of the menu as it stood before the later refinements, kept for reference.

**Finding:** Lighting had tabs **Lamps** (Night Lights card: master switch and "Lamp color" Pink ... Warm white with a
colour track, swatch and "Reload save" badge), **Ground** (Ground & Lots: street lamps light lots, lot lamps light the
street, smooth ground light, BRIGHTNESS), **Objects** (groups LAMP LIGHT and DOORS, COUNTERS AND FENCES; the DOORS group
needs two Ground options, with a note naming the missing ones and "Turn it on" / "Turn both on"), **Buildings** (WALLS
and ROOFS; Rooms at Night) and **Stories**. Depth Blur: Focus Auto / Fixed, Blur amount; Auto: Sharp area Small /
Medium / Large; Fixed: Distance Near / Medium / Far, "Fine-tune distance" (0-100% of 0..0.5) and Transition; Sharp in
map view; Advanced: Strength, Quality, Focus speed (Auto only, "0.3 s"), Blur the sky, Glowing lights. Settings > Menu
had the menu key row with Change. The Developer page (development build only) had ImGui tabs Lighting (Night Lights
status, census, diagnostics, light probe, counters, the generic list of every option, Every-Story Ground Light state),
Profiler (Frame Profiler, the Apex shaders line, then a Performance card: resource lookup cache counters with the
"Remember missing files" and file list cache lines, "Check 1 answer in N against the game", "Check every answer for 10
s", lot lighting call / camera / budget lines, wall shading gate lines with the slider "Longest wait of a pass while
moving (ms)" (0-10000, default 2000), texture and cache compression lines, scene node budget lines with "Nodes per frame
while moving" (8-4096, default 512), "ms per frame while moving" (0.1-10, default 2.0) and "Longest wait (ms)" (16-5000,
default 500), and object lookup index lines with "Check 1 answer in N against the game" (default 64) and "Check every
answer for 10 s"; none saved), Capture (Frame Capture) and Debug views (Edge Smoothing status, GPU cost and red pixels;
Depth Blur status, focus mode and depth, GPU cost, "Show blur amount", far plane; Picture's 8-bit note and GPU cost).
The Ambient Occlusion page carried a note to turn off the game's own Edge Smoothing and a performance note ("Heavier on
the graphics card than other effects: lower the Quality if the game slows down"), with "Show the shade alone" (not
saved) under Advanced. Undo snapshots included `[display]` and applied the window mode through `Borderless::SetMode`;
search covered the Display tabs; the status bar showed "Sims3SettingsSetter detected" / "not installed"; developer
items were guarded with `if constexpr (!kPublicBuild)`.

**Outcome:** superseded by the entries below; the current layout is in [ui.md](../ui.md).

### 2026-10-02: Performance grouping (2.5.3)

**Context:** the Performance page was one long card.

**Finding:** four groups read better: Camera and lighting (room queue, moving lot budget, wall shading, scene setup);
Files and objects (resource cache, missing resources, file lists, object index); Textures and Sims (DXT, several cores,
cache compression, Sim sorting); Memory handling.

**Outcome:** four Violet cards; feature descriptions remain on hover; no keys or defaults changed; Experimental badges
removed.

### 2026-10-02: Overview refinement

**Context:** private release candidate.

**Finding:** Overview kept eleven controls: Lighting (Night Lights, Water Reflections, Faster Room Lighting, Lot
Lighting While Moving), Image (Picture, Ambient Occlusion, Banding Fix, Depth Blur, Edge Smoothing), Performance and
screen (Faster File Lookups, Borderless). Switches alone convey state (no repeated "On"); Edge Smoothing showed its
method and quality and Depth Blur its focus mode; the open-menu back-buffer MSAA check supplied "Waiting for game
settings"; unknown or loading state never invented a conflict; long names wrap before the switch.

**Outcome:** a discreet reset icon beside the title restored only the displayed switches, the water reflection amount
and the window mode, with the toast Undo. Later superseded: the window controls were removed, the reset icon was removed
with the other page resets, and the Performance group became one switch.

### 2026-10-02: default activation policy

**Context:** release candidate for new configurations.

**Finding:** normal player features should start on, except Color and Ambient Occlusion.

**Outcome:** Night Lights, Edge Smoothing, Depth Blur, Every-Story Ground Light, Banding Fix and all twelve
performance features default on for missing feature states and new configurations; Color and Ambient Occlusion stay
off; developer mode stays opt-in with confirmation; profiler and capture actions never start automatically; stored
choices are never overwritten; internal diagnostic switches are unchanged. Window and presentation control was removed
for 2.5.5. Reference values copied from a tested saved configuration the same day:

- Ambient Occlusion: strength 1.6693748235702515, reach 1.3028700351715088, light protection 0.5, quality index 2
  (High), map view true; disabled by default; registered defaults and reset parameters agree; revision 5 unchanged.
  (Ambient Occlusion defaults later changed; see [history/ambient-occlusion.md](ambient-occlusion.md).)
- Depth Blur: fixed focus, amount 100%, sharp area Large (auto-focus preference), focus speed 0.1 s, fixed start
  0.318108052, transition 0.287828237, strength 100%, quality Medium, lamp highlights on, sky blur on, sharp map view on;
  far plane 1000; legacy spread 0.800000012 kept but unused; debug view off. Registered defaults, initial state and
  reset state share the same `Params`.

### 2026-10-02: page defaults for every user

**Context:** the shared menu got a reset entry point on every page.

**Finding:** feature pages reset their whole page, including internal tabs, after confirmation; Water & Snow reset only
its four settings; Display reset edge smoothing and the Apex window mode; Settings reset menu preferences and shortcuts
(keeping the Report screenshot preference); Report reset its screenshot preference without deleting files; Overview
and Developer linked to the whole-mod reset. The whole-mod reset restored feature defaults, Picture, the window mode
and UI preferences and shortcuts, with Undo; captures, reports and profiles were never deleted.

**Outcome:** shipped in 2.5.4; page and card resets were removed on 2026-10-03.

### 2026-10-02: Night Lighting balance layout

**Context:** release candidate for the Lighting Overview tab.

**Finding:** a separate Night Lights master card, three intensity choices (Subtle / Soft / Natural), a custom/current
status, an expandable scope explanation, an explicit Undo choice and a pointer to the surface tabs worked best. Soft
kept the ten-value reference: ground .75, roads 1, street lamps .8, lot lamps .8, objects .75, pieces .75, fences .75,
walls 1.5, roofs .45, water .3. Subtle kept the previous -10% variation; Natural the original defaults. Soft Plus and
Balanced were removed. Unmatched values display Custom; no choice is applied on load. The color and moonlight legacy
parameters still serve existing profiles and runtime lighting. A selection changed the ten surface intensities only;
Undo choice restored all ten. The duplicate whole-Night-Lights reset button and its API were removed.

**Outcome:** released in 2.5.5. On 2026-10-04 the presets were scoped to the Lighting page: water was excluded, so each
preset now changes nine values ([night lighting](../features/night-lighting/README.md)).

### 2026-10-02: retired display runtime

**Context:** the Display / fluency page (window mode, V-Sync policy, Apex FPS limit, VRR reports) and its modules
`borderless`, `presentation` and `display_monitor`.

**Finding:** removing an Apex controller does not enable VRR in the driver or certify game scanout; it removes Apex's
policy changes and extra FPS waits.

**Outcome:** the page, the three modules, their project entries, unused vendor SDK headers and their fixture were
deleted, with the S3SS FPS and window detection helpers (general compatibility and split-floor detection remain). The
bootstrap forwards the original presentation parameters and Present has no Apex FPS wait. Old `[display]` values are
kept inert on save but neither applied nor exported; profile bit 4 stays unused. Edge Smoothing became its own page.
See [presentation.md](../features/presentation.md) and [display-fluency.md](../features/display-fluency.md). Release
x86 build, translation checks and legacy profile filtering passed the same day (candidate SHA-256
`75EFF7A869E709D9D1C9698FF00CEC5987D693F69FF2E43DA36BF2D20F8B203B`); gameplay validation was pending.

### 2026-10-02: guided developer diagnosis and consolidated workspace

**Context:** development build.

**Finding:** a Violet guide card at the top of the Developer page (select rooms and floors, camera stutters, dark
objects, visual effects or missing translations, then Prepare / Reproduce / Save evidence) opened the relevant tool
tab without enabling diagnostics; capture-session controls (Begin, Save report, End, Open captures folder) stayed in
the guide; profiler measurements kept their separate report. A later version used horizontal Start here, Lighting,
Performance, Captures, Visual effects and Translations tabs, each task with its explanatory card, without a second
sidebar. Profiler counters were grouped as Files and objects, Camera and lighting, and Textures and compression; the
Language tab became a Translation checks card.

**Outcome:** Start here was later removed and Developer opens in Lighting; see
[history/developer-mode.md](developer-mode.md).

### 2026-10-02: guided Report page, availability gate and compact footer (2.5.4)

**Context:** the 2.5.4 hotfix and the local `2.5.4-test-report-library` tree.

**Finding:** 2.5.4 published a guided Report page (choice / capture / finish card with the original tools in advanced
sections, a temporary Violet target, the configured key and Esc). The local tree made panel opening, shortcuts and
notices wait for a loaded active session plus three seconds of readiness (Night Lights' world-live signal, with a
read-only WorldManager fallback), sampled the overlay delta time every game frame and logged a throttled slow-panel
trace. The footer was reduced to save status and "Hold Alt to peek"; Sims3SettingsSetter detection moved to Settings >
Compatibility; About credits began with Apex Radiance by @loinyx, followed by a short sims3fiend framework attribution.

**Outcome:** the gate and footer are current; the Report page was restored to the 2.5.3 layout
([history/bug-reports.md](bug-reports.md)).

### 2026-10-02: centered notice width, icons and spacing

**Context:** notices were drawn as narrow vertical strips in some languages and used mixed icons.

**Finding:** auto-sizing and wrapping fed back into each other.

**Outcome:** pills set their width from the measured text before `Begin`; icon notices use a separated capsule (44
units high, 48-unit icon compartment, 20-unit icon, 22-unit subtle separator, 14-unit gap, 18-unit right inset);
enter 140 ms, exit 120 ms. Report screenshots with the menu open use the explicit `filteredSceneBeforeOverlay` stage
(PostScene and Picture's scene copy finish, Picture runs once, the screenshot is copied, then the menu draws; the
normal late Picture call does no second pass). The colour-difference UI mask is a heuristic and a reported F10 photo
mismatch was not considered resolved without a matched in-game comparison. Recommendation and key setup headers used
Info and Keyboard.

### 2026-10-02: unified build

**Context:** one ASI for players and developers.

**Finding:** see [history/developer-mode.md](developer-mode.md).

**Outcome:** released in 2.5.5. FXAA is listed first and recommended; SMAA is spatial only; there is no Window page.

### 2026-10-02: synchronization controls (removed before 2.5.5)

**Context:** a release candidate added experimental V-Sync policy, optional Apex FPS limiting and a target slider to
Display > Window beside Borderless, sharing the Window profile part and page reset; "Restore synchronization" reset
those three values; an S3SS FPS conflict blocked pacing with an inline explanation; driver VRR activation and DXVK
overrides were explained inline.

**Finding:** no automatic VRR claim could be made.

**Outcome:** removed with the display runtime ([presentation.md](../features/presentation.md)).

### 2026-10-03: Sim occlusion card and removal of page resets

**Context:** Ambient Occlusion gained a second card.

**Finding:** scene AO first (Strength, Distance, Quality), then Sim Occlusion (body and hair intensity, maximum
darkening, advanced coverage preview), off by default, with the User Round icon and no Experimental badge, controls
hidden while off. Page and card restore-default buttons (Overview, Picture and mixer, Depth Blur, Edge Smoothing and
the others) duplicated the per-row Reset and the global reset.

**Outcome:** page and card resets were removed (commit 1bb2291); row defaults and Settings > Reset all remain.

### 2026-10-03: shortcuts, screenshots and cheat console

**Context:** shortcuts were fixed per preset; the game's screenshot lacked Apex effects.

**Finding:** a QWERTY keyboard map with preset tiles was tried first (commit 53dd565) and then replaced by editable
rows: the map's key geometry, tooltips and per-key action scans were heavy.

**Outcome:** Settings > Shortcuts uses a preset dropdown and single-line editable rows (commit 7eefaf0). The Screenshot
capture card is the second card of Settings > Menu, with the same recorder and validation; choosing another key frees
`C` for the game's native screenshot. Unmodified F10 down and up bypass Apex shortcuts and ImGui keyboard capture,
including with the menu open; synthetic screenshot keys are observed after forwarding and screenshots wait for that
observation (2-second bound); the visibility tracker remains an estimate. With the default `C`, Apex recognises the
forwarded Ctrl+Shift+C cheat-console toggle and passes keys through until Enter, Esc or the toggle (commit 762a002).
Picture and the shared AO / AA / Depth Blur chain defer their passes until registered shader precompilation completes,
using a try-lock that never waits for the compiler; filters can start later during loading.

### 2026-10-03: control sizing

**Context:** controls of different heights sat side by side.

**Finding:** an initial proposal used 36-unit compact and 44-unit primary frames; after the first game test the
sizes went to 34/40, then to 30/36 (compact controls with 18-unit icons, a 6-unit gap and 10-unit padding; primary
groups with 14-unit padding). Popup-local size scopes did not restore frame padding before `EndPopup`, so ImGui
recovered a missing pop and later over-popped the parent style, changing neighbouring heights.

**Outcome:** `ControlSizeScope` restores padding before `EndPopup` (profile icon picker, capture and developer modals);
segmented controls inherit the compact height; search uses the shared 20-unit icon and 12-unit inset; diagnostic
checkboxes keep 20-unit boxes; former SmallButton actions use the compact widget; the profile save group wraps its
action; control rows measure the text block and move controls below when fewer than 120 units remain; custom buttons
and switches repaint the focus cursor; capture-list action widths use the current Delete label and item spacing, and
hairlines end at the card's work rectangle; shortcut chips share `KeyChipWidth` (the former 180-unit reservation around
a 150-unit button was removed). Button icons were later set to 16 units. The external frontend-design guidance was
applied within the existing Segoe UI and Violet direction.

### 2026-10-03: cross-page polish and information hierarchy

**Context:** review of every page after the sizing work.

**Finding:** Settings > Menu reads best as appearance, screenshot capture, then maintenance (saving, developer mode,
reset). Game anti-aliasing prerequisite notes on AO, Depth Blur and Edge Smoothing should appear only while the
conflict is active. Page headings identify the task, card headings the affected area, and row descriptions explain
the result instead of repeating defaults.

**Outcome:** Lighting > Overview keeps the presets and Custom (lamp intensities only; Undo only after an undoable
choice). Ground separates three behaviour switches (and dusk Updates) from four intensity sliders. Objects separates
outdoor objects, connected pieces and indoor objects (Armchair, Fence and Lightbulb icons). Stories keeps the sharing
controls visible, with seam handling and all-floor detail in Floor detail. Color keeps tint and vibrance visible, with
Film tones and the six-channel Color mixer expandable. The AO GPU-cost note shows while world AO is on. Brightness and
startup hint copy were shortened in all four languages. Section labels use the regular font without letter spacing;
Overview headings are Lighting, Image and Performance. Lighting choices share the Overview row typography; the Night
Lights overview header lost its empty divider. The Report capture session uses the Bug icon without a decorative disk,
a quieter border, connected outlined step markers and a divider above Start a session; session start uses Camera and
an active session Activity.

### 2026-10-03: profiles redesign

**Context:** Profiles was one long card.

**Finding:** saving and the saved library are separate tasks.

**Outcome:** two cards; a 30-icon Lucide picker stored as `[meta].icon` by name (Bookmark when missing); an aligned
two-column selection grid (icon and label left, checkbox right, one-column fallback) for saving and applying;
selection labels match the tabs (Lighting, Color, Ambient Occlusion, Depth Blur, Edge Smoothing, Performance, Shortcuts,
Developer), with Lighting keeping its combined part; Apply replaces Load; rows read Delete then Apply, with Apply at the
right edge; category checkboxes use the shared 20-unit geometry with the whole row clickable; applying opens a nested
selection card (8 units below the profile identity, compact header and count, grid, footer with Cancel then Apply,
140 ms smoothstep fade, footer in the small description face); an Advanced section right after `CardDivider` reuses
that divider. Category bits, TOML files, replacement and deletion confirmations and Undo did not change (commits
6ad811b, fd3d0c9, 07ab9a0, 6080a6e).

### 2026-10-03: Developer tool bodies and Refresh lighting

**Context:** follow-up to the Developer hierarchy ([history/developer-mode.md](developer-mode.md)).

**Finding:** cached file answers, object lookups, texture and cache compression and scene budgets read better with
validation controls first and the verbose counters in Live counters; long descriptions must wrap.

**Outcome:** responsive row wrappers keep native integer semantics, bounds and setters; texture-worker readouts got
their own disclosure; shader preparation got a card. Refresh lighting became available without developer mode in
Lighting > Overview below the presets, reusing the terrain and lot request flags, disabled until the world and lighting
are active, never automatic; the same card is reused by Developer. Its Refresh lights button uses the full refresh path
of the Refresh shortcut (terrain, rooms, lots and object rigs). The Sim Occlusion coverage preview uses blue for pixels
adjusted by the Sim controls, green for hair and black for original scene AO (black is outside the separate controls,
not necessarily without AO).

### 2026-10-03: Optimize rendering switch removed

**Context:** published 2.5.6 started System > Performance with an "Optimize rendering" card (`[ui] performance_mode`),
on for missing settings while explicit saved off choices stayed off; its row reset and Reset all restored it to on.

**Finding:** the switch duplicated the individual performance switches and added mode-dependent paths.

**Outcome:** PR #2 removes the card and its mode switch; the existing performance switches remain
([performance.md](../features/performance.md)).

### 2026-10-04: simpler first start

**Context:** first-run welcome tour and key prompt.

**Finding:** a new player should not have to choose a key, install another mod or complete a tour before playing.

**Outcome:** a new installation starts with the feature defaults and Ctrl+Shift+F11; the startup hint is the only
first-run element and the legacy `welcome_done` / `key_chosen` flags no longer gate anything. Settings > Compatibility
keeps the optional DXVK and Sims3SettingsSetter recommendations, which no longer interrupt startup. The language row became a standard select (`SelectRow`, 220 units).

### 2026-10-05: startup notice after the world loads

**Context:** the startup hint appeared two seconds after the first Present, often over the loading screen.

**Finding:** the menu availability gate already knows when a world is loaded and settled.

**Outcome:** the hint starts only once the menu is available, pauses during another load, and counts at most 100 ms per
frame; `WorldSession::LoaderDismissed()` adds the loading-window check, and Depth Blur defers while the loading UI is
attached (commit f575f0a).

### 2026-10-14: player structure for lamp light (2.12.3 + RT)

**Context:** the 2.12.4 parts ported onto 2.12.3 + Real-time outdoor lamps had player rows scattered on the Stories tab
and many developer-only Tester switches; Lamp lighting was Classic by default and Instant carried an Experimental badge.

**Finding:** the approved structure groups what a player sees about lamp light in rooms on one card, keeps one switch per
visible effect and leaves fixes, drag measures and caches without a player switch.

**Outcome:** Performance > Lamp lighting: *Lamp updates* defaults to Instant (GPU), no badge (a saved choice is kept).
Lighting > Buildings > Rooms at Night: groups BACKGROUND LIGHT and LAMP LIGHT (*Outdoor light through openings*, which
covers roofed rooms taking the story below's lamps; *Indoor light through openings*; *Doors block light*; *Shadow
softness*; *Smooth light maps*), moved from the Stories tab. Lighting > Ground: *Walls shade lamp light near the ground*
(new key `paredesSombreiamOChao`, was part of the objects option). Lighting > Objects: *Buildings block lamp light on
trees and objects* (`paredesBloqueiamLuzNosObjetos`, was on Stories). Every default on. Tester switches that share an
option are the option itself or a sub-part of it ([tester.md](../features/dev-tools/tester.md#player-options-and-tester-switches)).
Two approved labels exceed the 32-character guideline (*Walls shade lamp light near the ground*, *Buildings block lamp
light on trees and objects*); kept as approved.

### 2026-12-08: Sky & Light page, Moonlight and Night color moved

**Context:** Sky & Light had one card (*Look*) and no switch of its own; Moonlight and Night color sat at the end of the
Lighting balance card on Lighting > Overview, far from the sky they change.

**Finding:** the page needs a switch, a hold eye and four tabs, the presets named "Sky style" ("Look" stays the
Shaders feature's), and the night rows beside the sky without making them style values.

**Outcome:** the page has the header switch (on by default with the style Game, which writes nothing), the hold eye and
the tabs Style, Sky, Lamps and By hour. Style holds the Sky style card (the Shaders Look row's dropdown, Built in
group) and a Nights card with Moonlight and Night color: still Night Lights' settings and keys, in the Lighting preset
part, never greyed by this page's switch. Lighting > Overview keeps a note with *Open* in their place; Shadows' *Set
moonlight* and the 5.0.0 What's new highlight open Sky & Light > Style. Presets gained part 11, Sky & Light, derived from
the `SkyLight` table, and now carry its switch. The Sky, Lamps and By hour tabs stay empty until their cards land.

### 2026-12-08: Sky & Light > Sky tab

**Context:** the Sky tab was planned as five cards of sliders on top of the chosen style.

**Finding:** most rows are plain engine fields the game reads every frame, so they can be live overrides on the style's
(or the game's) values; some named controls have no engine field to match (Dusk speed, a colour Grey tone, Light
contrast and tint through GammaCurve, which works only in fullscreen).

**Outcome:** the tab holds Sun and moon, Clouds and fog, Weather chances (with Seasons) and Color and glow, all live
next frame (the chances and the interval at the next weather pick). Changes to the planned rows: Cloud cover is a
percentage of the style's; Wind moves the clouds only; Glow is *Light glow* (Color has a Glow card); Grey tone is a
slider; Light contrast, Light tint, Fog and Dusk speed are baked into the curve keys; Sun glow and Glow in daytime show
only where the style has them. The Water card is not there yet.

### 2026-12-08: Sky & Light > Lamps, lamp colour returns

**Context:** the Lamp color row (Lighting > Lamps, Pink ... Warm white, a gradient track with a swatch and a Reload save
chip) was removed from the menu in 2.5.5 ("menu simplification"); its TOML keys and live re-colouring stayed. The
Lamps tab brings lamp colour back on purpose, as *Lamp warmth* on the Lamp light card.

**Finding:** a style's lamps applied only to lights the game built after the change, so the Style row carried the Reload
save chip; the game's own delete-and-place path (detach, attach, move, then the script's values) can rebuild a lamp in
place, and the lamp colour thunks can carry a warmth and a brightness for every lamp, not only the stock pink.

**Outcome:** the Lamps tab has its first card, **Lamp light** (lamp): *Use the style's lamps* (only for a style with
lamps), *Lamp warmth* (Cool ... Warm gradient track with a swatch, the reversal of the 2.5.5 removal, now a style edit on
every lamp, not Night Lights' pink-only tint), *Lamp brightness* and *Street light glow* (0-200 %). All are live:
the recorded lamps are placed again when the style's lamps change, and the colours change once a slider is let go, with
Night Lights on or off. The Reload save chip shows only when lamps cannot be placed again live (not during the few frames
the re-placing takes), and its tooltip stays "This change shows after you load a save again": a planned "or place the
object again" was dropped, as the re-placing does that. The planned *Window and street glow* became *Street light glow*:
window lights (types 7 / 8) carry daylight into rooms, so the rows leave them alone and change nothing by day. *Each
lamp* is not made yet.

### 2026-12-08: Sky & Light page completed

**Context:** the entries above left the Water card, Each lamp and the By hour tab for later; the page also needed
style files, an import of a lighting mod, Pick in the world and a set of page states (Off, Unsupported, empty lists,
narrow and 200 % text).

**Finding:** every planned card could be built on live writes, so nothing on the page needs a restart; the few
limits are the game's (lakes take WaterDepthFactor at their next load, scripts keep the game's sun times, the weather
already picked stays). An unsupported game showed "Off · your settings are kept" under every feature page's title,
although nothing had been turned off.

**Outcome:** the Sky tab has its Water card; the Style tab has the Day and night card, style files (My styles, From
mods, rename, export, delete with undo, the New style and save-question dialogs) and Import; the Lamps tab has Each lamp
with Pick in the world; By hour has the Exact colors card. Director's Cut is in every build, the players'
included. `PageHeader` shows the off subtitle only while its switch can be switched, so an unsupported game keeps the
page's subtitle with the reason under it. The list of what is instant and its limits is in
[sky-and-light.md](../features/sky-and-light.md#what-is-instant).

### 2026-12-08: Shadows > Softness restart note removed

**Context:** the Shadows card showed a note under Softness, "Restart the game for softer and lighter shadows", when the
feature was turned on after the game had made its shaders.

**Finding:** the shadow shaders can be made again at their next draw (a new shader generation), so a restart is no longer
needed.

**Outcome:** the note is gone; Softness, Darkness and Night shadows act live once the switch is turned on.

### 2026-12-08: Sky & Light hub and drill-in pages

**Context:** the four tabs (Style, Sky, Lamps, By hour) held every control of the sky on long cards; rows that graded
several parts of the day showed one changed line per part, and the put back sat on the hub.

**Finding:** a player looks for a part of the world (the sun, the clouds, the water, the lamps), not for a kind of
control, and the search could not say which tab held a row.

**Outcome:** Sky & Light is a hub (the Style card and one row per part with its changed state; a "Beta" chip on the
sidebar item and the title) with drill-in pages: Sun, Sky & clouds, Weather, Fog, Water, Night, Lamps, a page per lamp
and Overall look. Every control moved to its page; search lists each page with its breadcrumb and pulses the found row;
Esc, Backspace and mouse back go up a level. Each page's Advanced ends in Weather and hours (a weather, a part of the day,
"<row> here" rows, the exact colors with a Keys table and Copy to other weathers). Every row has an info icon naming what
it scales and the game key. The drill-in title line has a menu that puts the page back as saved. Rows that grade several
parts show one changed dot and one Reset for all of them. The 5.0.0 What's new highlight opens Sky & Light > Night at
Night color; Shadows' *Set moonlight* opens the Night page.

### 2026-12-08: What's new by series

**Context:** What's new listed every version in one long column.

**Finding:** a player wants the newest series first, with its highlights able to open their setting.

**Outcome:** What's new shows one series at a time ("What's new in 5.0", a version picker with the last five series and
every version on GitHub), a featured Sky & Light card with Beta and Open, "Also in 5.0" rows that open their setting (a
row with nothing to open has no chevron) and All changes folded under New, Improved and Fixed. Older series open as
drill-in pages. The New chips and sidebar dots follow the newest series' x.y.0, so a patch with no highlights keeps them.

### 2026-12-22: Menu redesign and one theme with the launcher

**Context:** the menu was a dark window with one long sidebar of pages, colours of its own beside the launcher's accent,
and controls spread over tabs, dialogs and rows that only led to another page. Apex Launcher had its own design system in
dark and light.

**Finding:** two programs of one mod read as two products, and a list of about twenty pages gave no place to start from.
Tried and dropped during the redesign:

- Strips of colour and pictures on the style tiles: noise at that size, and a picture promises a look the game's own
  scene changes. A dial of the style's own day says the same in one shape.
- Two sliders on one row: too short to aim with, and the labels were cut in long languages.
- Headings floating over the cards with no icon: they read as stray text. A heading outside a card has an icon and a
  hairline.
- Sliders in boxes of their own: a box inside a card's box.
- Presets as tiles with rings, each opening a page: the ring did not say what a preset would change, and choosing
  between two meant going in and out of pages.
- Rows that only pointed to another page (Moonlight and Night color on Lighting, water on Water & Snow): the rail and the
  places column say where things are.

**Outcome:** the menu's colours are design tokens the launcher writes, dark or light, and follow it while the game runs.
A rail of workspaces (Home, World, Image, Game, Capture, Presets, Help, Settings) and a column with the open one's
sections replace the sidebar; a narrow window has them as a bar. Shadows is a section of World. Home leads with the style
and the preset in use; Atmosphere's hub is a gallery of styles with day dials, its unsaved changes in a bar at the
bottom; Color has Adjust, Filters and LUTs; Performance says when it is off the recommended settings; Report a problem
starts from the symptom; Presets is a list with the chosen preset beside it, value by value. Rows carry
icons in one column under the card's own. The feature called "Night Lights" reads "Lighting" in the menu, and names are
in sentence case. The current state is in [ui.md](../ui.md).

### 2026-12-22: Refinement of the redesigned menu

**Context:** the redesign was complete but had grown page by page: the same gap, control height, icon size or radius had
several near values, dialogs and bars were built by hand, and a few states had no answer.

**Finding:** a review of every screen by eight disciplines (tokens, navigation, spacing, components, window sizes,
interaction, functions, visual hierarchy) at 1280 to 420 units, dark and light, gave 111 findings. Most had one cause in a
shared part. Decisions that settled opposing suggestions:

- One spacing scale and one set of icon sizes, heights and radii, on whole pixels; the off-scale values went to the
  nearest step instead of being added to the scale.
- Every card keeps its icon column at every width. Closing it in narrow windows moved the words of each card to another
  edge.
- One breakpoint (820) for every second column, and one low-window rule (460), so nothing changes shape in between.
- Hover over content is a faint fill of the text's colour in one box; the stronger fill and the accent are for places
  and for what is selected.
- A question is asked in the row's own place or in the bar at the bottom, and only for what Undo cannot bring back. The
  second click on the same button ("Click again to delete") is gone everywhere.
- A slider's fill shows the distance from its default. A fill from the left end said "a lot" for values that were
  simply the default. (Changed on 2026-12-23, below.)

**Outcome:** the shared parts carry the rules and the screens were moved onto them; the numbers are in
[ui.md](../ui.md). Dialogs share one header and footer, the two bottom bars one layout, menus open from the button that
was clicked, and French punctuation no longer starts a line.

### 2026-12-22: Independent reviews of the refinement

**Context:** the people who made the refinement could no longer see it fresh, so reviewers who had not worked on it
judged the running menu, in rounds, until a round found nothing that mattered.

**Finding:** the rounds gave 71, 62, 29, 24, 13, 12, 6 and 3 findings. The later ones were less about looks and more about what
happens between two clicks:

- Undo brought back the features but not what a click had changed outside them (the key set, the frame-rate limit, the
  screenshot folder). It now keeps those values from before and after the click and puts back only the ones that differ.
- The arrows jumped from the end bar to a place far from it, and focus was lost when a focused row went away.
- A gallery broke into two columns at a width, whatever its words needed. It now measures the words.
- Three rows of Ambient Occlusion said how the code works (*Fewer directions when far*, *Steady direction count*, *Fewer
  directions in the open*). They now say what the player gets: *Faster when far away*, *No flicker while zooming*,
  *Faster in open areas*.
- The same drawing stood twice at once: a page's icon over its first card, a row's icon in its own button.
- The X of the search fields did nothing with the mouse, because the text field under it took the click.
- Steps with the arrow keys on a slider had no Undo of their own, so the toast of an older change took them back with it.
- Compare said "The game without Apex" with Atmosphere still on. It now pauses it with the others.
- With a look in use, every search showed an empty box per shader of it: the frame round a shader's values was drawn in
  the results too. A search result that is such a value now also opens its shader.
- With Apex turned off, Presets took the switched-off effects for the player's own changes, and applying a preset lost what
  *Turn off Apex* keeps. A preset applied during Compare was undone by its end. Both now end first.
- A page opened for the first time from a search result could stay at its top, and a name that several rows share lit all
  of them. The result now keeps its card and its group, and the page follows until its cards have their size.
- Preset names took only the letters A to Z, so the field stayed empty in Russian, Greek or Japanese.
- In a long list of looks the search and the buttons scrolled away with the rows.
- Undo dropped what *Effects* and the other group switches remember, so the next click turned on every effect. Undo now
  puts that back too. The strength of Water reflections was not saved, so a restart brought it back at 100%.
- Under Wine a rename that only changes the case of a preset's name did nothing and lost its shortcut. The file now goes
  through another name.
- Messages put a name beside a word that has to agree with it ("Equilibrada aplicado"), in ten languages. They now put
  the state after a colon or name the kind of thing; the rule is in [TRANSLATING.md](../../i18n/TRANSLATING.md).
- With Apex turned off, a strength of Water reflections that Undo had taken back returned with *Turn Apex on*.

**Outcome:** the rules went into [ui.md](../ui.md) and, where a script can tell, into `tools/menu_audit.pl`.

### 2026-12-22: Solid Fluent icons

**Context:** the menu's icons were Lucide drawings of thin lines, drawn as strokes. At 16 to 20 pixels a line icon is mostly
background, so rows and tiles looked empty beside the text.

**Finding:** solid drawings read at those sizes. Phosphor's fill weight was tried first; its signs (check, plus, cross)
are plates with a cut-out, a box inside a button. Microsoft's Fluent UI System Icons in the filled style keep signs as
heavy lines, are drawn for 16 and 20 pixels, and are the family of Microsoft's own apps. As glyphs of a font the
drawings are rasterized as the text is, once per size, so they stay sharp at every scale. What the set does not have
changed:

- There is no moon with stars and no lamp: Lighting and lamps use light bulbs, and the crescent moon stays for the night.
- There is no brick wall: walls use a block of fitted pieces. An app of falling blocks and a kanban board, tried first,
  read as what they are.
- The planet with continents looked like a ball at 20 pixels: World uses the globe with its lines.

**Outcome:** 221 drawings in a 48 KB font built from the SVG files by `tools/fluent_icons.py`. The names presets save are
unchanged.

### 2026-12-22: Shadows in presets

**Context:** Sun Shadows became a page of its own in 5.0.0, and no preset part held it. The save page said so in a line.

**Finding:** a preset of a whole look came back with other shadows than it was saved with, and a line that explains a gap
does not fill it.

**Outcome:** a part of its own, bit 12, saved unless switched off. Files need no migration: a preset without the table
leaves Shadows as they are, and the list calls a preset that lacks one part "All but Shadows". The three built-in presets
do not hold it, as with Atmosphere. A change of Shadows also showed that a preset of the other parts still matched and
took over "In use"; now only a preset that holds every part of the last one applied can. For the same reason *Save my setup
first* asks whether each part about to change is in some preset, not whether the setup matches one: every preset made
before this part matched, and none of them held the Shadows an apply would replace.

### 2026-12-22: The design checked by drawing the menu

**Context:** the redesign was measured page by page with a program outside the repository, which draws the menu without the
game. A feature added later had only the written rules, and the skill still described the menu before the redesign.

**Finding:** rules that only a reader applies drift. What the measurements had shown (words at 64 units, icons centred at
34, controls ending 16 from the side, rows 16 apart, the theme's colors) can be checked by a script on what the menu draws.
Comparing pictures with stored ones was not chosen: every deliberate change would need new pictures, and captures do not
belong in the repository.

**Outcome:** `tools/menu_check`, with 19 rules, a list of deliberate exceptions and a page to copy from. Each rule has its
mistake on a second page, so a rule that stops working fails too. `tools/menu_audit.pl` counts what is still drawn by hand,
and both run on pull requests.

**Trial:** a page and three settings were built with nothing but the guide, and about 125 mistakes were made on purpose.
The new page passed every rule and still had a raw color picker, a hole on Home and no word about the expansion it needs;
more than half of the mistakes passed both tools. A popup was never measured, a rule accepted any distance of a long list,
and the audit printed a missing translation without failing. The rules became 28 and know what a row, a header and a button
are; what opens after a click has a script per page in `states/`; the audit fails on anything new and compares the lists a
feature has to be in; the guide says how to choose words, icons and places, where the trial page had failed.

**What opens after a click:** the scripts of 30 pages showed what no still page had: What's new unreadable in the light
theme, a shader's color picker that left the window, a question that vanished from the search results, units in English in
every language. They were corrected in the shared parts. On Home, the last tile of an odd group now takes its whole line, so
a new feature leaves no hole.

**Second trial:** another page made with nothing but the guide had no wrong measure. What it got wrong was meaning: a
subtitle its own default denied, no word about an effect that only shows at night, one word for three things, an action
among settings about something else. The guide now asks about each. Of about 200 more mistakes made on purpose, 127 passed.
Most dialogs were measured as tooltips, Atmosphere > Weather was never drawn because the tool had no Seasons, and the audit
read the settings that register themselves but not the ones saved by hand, Undo, the built-in presets or What's new. All
but 16 are found now; most of the rest needs an eye: whether a note is one too many, or an icon says the wrong thing.

### 2026-12-23: Keys that stayed down for the game

**Context:** a review of the menu's input before 5.0, with the real overlay and a window that logs what it is sent.

**Finding:** the window procedure decided message by message. The game got Ctrl and Shift of the toggle chord pressed, then
the open menu took their releases; the same happened to a camera key or the middle button held while the menu opened. The
other way round, Esc closed the menu on its press and its release went to the game. Questions such as "Restore the whole
mod?" end when ImGui's frame count jumps, but the count stands still while nothing is drawn, so they outlived a closed
menu.

**Rejected:** drawing one more frame after the menu closes. The Atmosphere pages compare the same count to know that
another page used the scroll, so closing the menu to look at a change and opening it again went back to the page's top.

**Outcome:** the overlay remembers which presses the game got and gives it their releases, and keeps the rest of a key the
menu took. The client ends the open questions itself while the menu is closed, and the Atmosphere pages count the menu's
own frames, because with the FPS counter on ImGui keeps counting behind a closed menu. What the game did with a missing
release was not seen: it may read the keys directly, and then nothing showed.

### 2026-12-23: Sliders filled up to the grab

**Context:** a slider's fill showed the distance from its default, so a card with every setting at its default had only
grey tracks.

**Finding:** in play the grey tracks read as sliders that were off, and how much of each was in use could not be seen at a
glance. That a value was changed is said three times without the fill: the dot by the name, the accent grab and the tick at
the default.

**Outcome:** the fill goes from the left end to the grab, whatever the default is. On a range that crosses zero (Fog
distance, Ripples, What glows) it goes from zero, so the neutral value has none.

### 2026-12-23: Greyed controls say why, and the report tiles have buttons

**Context:** what depends on another feature is greyed. Its tooltip still described the control, and the tiles of Report a
problem started a capture from anywhere on them, with the action as colored words.

**Finding:** in play a greyed control was a dead end: nothing said which switch, or which task, it waited for. The tiles
did not read as something to click, and the capture being collected had no way to its folder on the page.

**Rejected:** a note above each greyed group: with everything off a page would open on several of them. A tile that is
clickable and has a button too: two targets for one action, and two stops for the keyboard.

**Outcome:** `BeginGreyed` takes the reason with the greying (`BeginNeeds` writes it from the name of what is off), and the
reason replaces the control's tooltip anywhere on its row; of nested scopes the outermost speaks, as it is the first to turn
on. Limits (the largest text size, nothing changed yet) have none, as the control itself shows them. Each report tile is a
still card with one button and its key beside it, or in the tooltip where the three keys do not all fit; Current report has
*Open folder*, also while a capture runs. The keyboard skips greyed controls, so there the reason is not reachable yet.
