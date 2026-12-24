# Atmosphere

Replaces lighting mods: change sun, sky, water and nights live, with no restart.
The player-facing name is Atmosphere; internal names stay `SkyLight` (`[patches.SkyLight]`, `.apexsky`, the *Sky styles*
folder, the `sky` menu tour stop, which What's new targets can also call `atmosphere`).

Atmosphere gives the sky, the sun and the daylight the look of a lighting mod, with no package installed: the *Sky style*
choice is Game (the game's own), Ethereal Glow or Director's Cut (which also carries its own lamps). A built-in style holds what the game would load from its source mod
(every weather curve, the per-weather sky values, SkyCommon, LightingCommon and the sea and pond water settings), converted once from the mod package and
compiled into Apex Radiance. The game's own curve code evaluates it, so the result matches the installed mod's curves bit
for bit where the game would have read them (see [Deliberate deviations](#deliberate-deviations)).

## Status

| | |
|---|---|
| Availability | Released in 5.0.0 |
| Default | Game (nothing is patched or written) |
| Menu | World > Atmosphere (a "Beta" chip on its section and the hub's title): a hub with the style in use and the style gallery, and a page per part (Overall look, Sun, Sky & clouds, Weather with Seasons, Fog, Water, Night, Lamps, Hour & weather studio), listed in the places column or, in a narrow window, on the hub; the studio also opens from links on Sun, Sky & clouds, Water and Night. See [Menu](#menu); widgets and spacing in [ui.md](../ui.md) |
| Configuration | `[patches.SkyLight]` `enabled`, `style`, `edits` in `ApexRadiance.toml` (Settings below) |
| Source | [`features/sky_light.cpp`](../../features/sky_light.cpp), [`features/sky_light_data.h`](../../features/sky_light_data.h), [`features/sky_style.cpp`](../../features/sky_style.cpp) (styles, edits, `Compile`), the generated [`sky_light_look_ethereal_glow.h`](../../features/sky_light_look_ethereal_glow.h) and [`sky_light_look_directors_cut.h`](../../features/sky_light_look_directors_cut.h), the lamps [`features/sky_light_lamps.cpp`](../../features/sky_light_lamps.cpp) / [`.h`](../../features/sky_light_lamps.h) and the generated [`sky_light_lamps_directors_cut.h`](../../features/sky_light_lamps_directors_cut.h), [`tools/sky_light/`](../../tools/sky_light) |
| Game versions | Steam 1.67.2: every site below is byte-checked, otherwise the page's header switch is disabled and the reason shows under the page title. Other builds (retail, EA app; unverified): the addresses come from the signature scan, groups `SkyLight` / `SkyTextures` / `SkyWater` / `SkyLamps` ([game-versions.md](../engine/game-versions.md#sky--light-addresses)) |

## What is instant

Everything on the page applies in the running world, with no reload or restart, except where the limit says so. None of
these timings has been seen in game yet ([Not verified](#not-verified)).

| Change | When it shows | Limits |
|---|---|---|
| Style, page switch, Turn off Apex | Next sky update; the lighting fades over 5 s; paused too (one forced sky pass) | The exterior probe is captured again (both its captures in one frame, once more at the fade end); room probes, lot ambient and light maps keep the old sky until the game makes them again |
| Hold eye | Next sky update, 0.25 s fade both ways | The sea mesh is not rebuilt for a hold |
| Day and night (Night brightness too), Fog's "…, as picked" row, the pages' colour rows, the Hour & weather studio | Next sky update (a drag at most once per update); lighting rows through a 0.25 s fade | |
| *Full moon nights* off | Next sky update | On Game only once the game has parsed a `[Lighting]` section (a load or a full-moon switch); before that, from the next night's switch |
| *Sunrise* / *Sunset* | Next sky update for the sky, the sun and shadows | Scripts keep the game's sun times (`World_GetSunriseTime`), so gameplay never depends on them |
| *Weather chances*, *Weather changes every* | The game's next weather pick | The weather already picked stays |
| Water rows, a style's sea and ponds | Next frame (the sea's tick) | WaterDepthFactor: the sea mesh is rebuilt from the next frame on, one patch a frame, the ones by the camera first; lakes (the world's water bodies) only at the next load; with another mod's map view open the lakes and the sea mesh rebuild wait for it to close |
| Sky pictures | Next frame | `Sky_Sun` and `Sky_SunHalo` are swapped when each is a grey 128 px, 8-level chain; any other picture stays the game's |
| A style's lamps, *Use the style's lamps* | Placed again live, 16 objects a frame | Lamps the recorder never saw placed (page turned on in a world) wait for a reload; the Lamps page's clock note says when lamps cannot be placed again live |
| Lamp light rows, a style's single-lamp edits (`[[lamp]]`) | Once a slider is let go, or when the style is applied | Reach of light types 9 / 10 keeps the game's |
| Import, a style file | As soon as it is chosen | |
| Night page's Moonlight and Night color | Next frame | Night Lights' settings: they need Night Lights on. Night color also sets the rooms' tone while Lighting > Inside & floors > Rooms at night's *Follow Night color* is on (description "How blue the night is, outdoors and in rooms") |
| Shadows > Softness ([sun-shadows.md](sun-shadows.md)) | Next shadow draw, also when Sun Shadows is turned on after the game made its shaders | |

## Menu

Every page follows one anatomy, the Shaders page's:

- **Hub.** `PageHeader`: "Atmosphere" with the Beta chip, the subtitle "Sun, sky, weather, fog and
  nights", then the cost chip (when measured), the hold eye ("Hold to see the game's own sky"; greyed
  while off, unsupported or on Game unchanged) and the page switch; off, the subtitle is "Off · your changes are kept". No ⋯
  on the title line. Under it the state notes, and
  with no world loaded "Load a save to see your changes; they are kept".
- **Style in use.** Its day dial (the sky's colours outside, the horizon's inside, noon at the top; the game's hour as a
  hand; a click opens the studio), its name (smaller, down to a card title's size, before it is cut), "<source> ·
  <fact>" (source *Built-in*, *My style* or *From a mod*; fact "1 style change" / "<n> style changes" (the rows changed
  on the style's pages), "<n> parts left out", the built-in's own line, "in the Sky styles folder") and, when there is
  something to say, one line: "Left out of this mod: <parts>", while the area is off "Turn Atmosphere on to save or put
  back your changes", or in amber "Its file is no longer in the Sky styles folder, so the game's sky is shown" / "This
  style is not available, so the game's sky is shown" with *Use the game's sky*. Its ⋯ saves a copy, duplicates,
  renames, deletes, imports, exports, opens the folder and undoes the changes; Delete comes last, after a line. While
  the style's package is still in Mods, an amber row "<file> is still in Mods" ("The game loads it too, so the sky
  changes twice") with *Show the file*. One message slot: the open dialog ("Choose the file in the window that opened"
  with Cancel), "Importing <name>…" with a spinner, or the last result or problem (amber with *Try another file* or
  *Open folder*).
- **Style gallery.** Tiles with each style's dial, under *Built in*, *My styles* and *From mods*; a click uses a style, a
  file's ⋯ (or a right-click) has Duplicate, Rename, Export… and, after a line, Delete, which works at once: the toast's
  *Undo* brings the style back. The tiles of a row are equally wide and have room for the names Apex proposes ("Ethereal
  Glow 2"); without that room the gallery is a list. *Add a style* has the lighting mods put in the folder by hand (one
  click converts one), *Import* and *New style*. The Save your changes and New style dialogs are drawn after the gallery,
  never greyed with it.
- **Changes bar.** At the bottom of every page of the area while there is something to commit: "<n> changes to <style>",
  *Undo changes* (*Back to the game's light* on Game) and the primary *Save* (the player's own file) or *Save as my
  style* (a built-in or an import: a copy with the edits goes to My styles, under a numbered name when the style's own
  is taken). A save answers here for 4 s, on any page of the area: a check and "Saved to <style>" or "Saved as <name> in
  My styles". A save that failed says so in red with *Open folder* and *Save* until the style changes. Where the count
  and the buttons do not fit on one line the count stands above them; under 460 units of height the bar stays one line,
  with *Undo changes* as its icon and "<n> changes" (the sentence on hover).
- **Adjust it.** Only without the places column, which lists the same pages with a dot on the changed ones: `NavRow`s
  (greyed while the area is off): *Overall look* "Brightness, color and
  glow of all light", *Sun* "Sunlight, shaded side, the sun and day hours", *Sky & clouds* "Sky color, clouds and wind",
  *Weather* (Seasons only; line "<weather> most often · a new weather every <n> h", "All four equally often · …" or
  "<weather> every time · …"), *Fog* "Fog and haze in the distance", *Water* "Color and waves of the sea and lakes",
  *Night* "How dark it gets, moon and stars", *Lamps* "Street lamps and lamps on lots"; *Hour & weather studio* ("Hour studio" without Seasons; line "Change any color at any hour", changed "<n> parts
  change at certain hours" / "1 part changes at certain hours" with the changed dot); and, only while Color is on and off
  its defaults, *Color* "How the game's picture looks" (it opens Image > Color). A row with changes gets the changed dot
  and "Changed · <up to three rows>" in sentence case ("Reach, softness, darkness"; German keeps its capitals).
- **Drill-in pages.** `BreadcrumbHeader`: without the places column the back arrow ("Back to Atmosphere (Esc)"; Esc, Backspace and the mouse's back
  button go up), the page name, the hold eye (not on Lamps) and the page's ⋯ (*Put back <Page>*, greyed while unchanged or off, and on
  Sun, Sky & clouds, Water and Night *Adjust by hour in the studio*; the studio's own ⋯ is below). Under it the
  page's one sentence, then one state line, first that applies: off "Atmosphere is off, so these rows change nothing yet"
  with *Turn on* (on Night above its second card), no world "Load a save to see your changes; they are kept",
  then the time of day (Sun at night "It is night in your game: these show at dawn"; Night by day "It is day in your game:
  these show after dusk"; Lamps by day "It is day in your game: street lamps come on at dusk"). Every card opens with a
  `CardStatusHeader` (18 icon, a title naming the thing, and a status only when there is something to say: "Changed · <up
  to three rows>" in the light accent, or a card's own fact; nothing while it is as the style has it or while Atmosphere is
  off, which the page's off line already says) and a `CardDivider`; group labels only when a card has two groups or more. Every row has an
  info icon whose tooltip gives the effect and the game key; percent rows add "100% is the style as it came". Every slider on these pages (Night's Lighting rows and
  World > Shadows' too), once moved, has a quiet grey tick on its track at the style's value, or the default (`ApexUi::MarkDefaultsScope`; kept inside the track's round ends), so
  100% reads the same wherever its range puts it. A grade row
  whose style differs by weather or part of the day shows the value "Mixed" (muted, no dot); its info says so and that
  moving it sets them all. *Put back <Page>* is in the page's ⋯ (toast "<Page> put back as saved").
  The studio has none (its ⋯ and footer hold its put backs). While the style has unsaved
  changes every page has the changes bar. Each page keeps its own scroll when you come back up, and
  the keyboard focus goes to the back button going down and to the row you came from going up.
- **Studio links.** A link row with the clock icon opens the studio on the page's part: "Adjust daylight by hour in
  the studio" ends Sun's Daylight card (Sunlight), "Adjust the sky by hour in the studio" Sky & clouds' Sky card
  (Horizon), "Adjust the clouds by hour in the studio" its Clouds card (Lit side), "Adjust the water by hour in the
  studio" Water's Color card (Water) and "Adjust night light by hour in the studio" Night's Darkness card (Sunlight, zoomed
  to Night). The studio's back arrow returns to the page that opened it. A colour row whose curves were changed in the
  studio says so in a muted line under it ("Changes at <n> hours in the studio"). The studio holds every colour and
  brightness by hour and by weather, so these pages have no Advanced. The curve edits count as "Changes by hour" in
  the card statuses and in "Changed · …"; the light's belong to Sun, so *Put back Sun* (not Night) puts back light
  edits made from Night's link.
- **Day warmth:** older menus could set Warmth for the Day hours alone. No row sets it now; a style or preset that holds
  it still applies it, counted as "Warmth" on the Dawn and dusk card's status and on Sun's "Changed · …"; *Put back Sun*
  clears it.
- **Advanced** is only on Fog, the last row of the Fog and haze card: haze is a value per part of the day and weather
  (`day.haze.*`), not a curve's colour, so the studio has no part for it. Its summary is "Haze by weather and
  hour" ("Haze by the hour" without Seasons) or "Changed · <rows>" in the light accent (the haze's own per-weather and
  per-hour values, the night's included). It holds *Edit weather* (Seasons only; a dropdown under its label: All
  weathers, Clear sky, Partly cloudy, Overcast, Stormy; "Every weather; pick one to change it alone" / "The haze below
  changes only in <weather>") and *Edit hours* (the same dropdown under its label: Dawn to dusk, Dawn, Day, Dusk, Night;
  "Dawn to dusk; pick a part to change it alone" / "The haze below changes only in the <part> hours"). Both are views: no
  toast. Once either is picked, "Haze, as picked" ("Haze in the distance, by day") follows as a plain row of the card;
  with Night and one weather picked it is "Night haze, as picked" ("How hazy the distance looks at night"). Night with
  All weathers adds no row (it would be Night's own Night haze row): *Edit hours* then says "Pick Dawn, Day or Dusk to change the haze there" (the note above already points to Night). Its info says "Only in: <where>" and names the main row it overrides. Above Advanced, the note "Night haze is on
  the Night page" has a *Night* button (arrow-right) that opens Night on its Night haze row. Night haze for one weather
  belongs to Fog (its card status says "Night haze", *Put back Fog* clears it); the Night page's Night haze row sets every
  weather again.

Pages, card by card (icon · title: rows):

| Page | Sentence | Cards |
|---|---|---|
| Overall look | "Brightness, color and glow of all light; the same at every hour and in every weather" | **All light** (sun-medium): Brightness (Darker / Brighter), Light contrast, Colorful light (Grey / Vivid), Washed out (Less / More), Light tint (colour field, white is none). **Glow** (sparkles): Light glow, What glows, Glow in daytime (left out where the style has none, the status then "Only at dawn, dusk and night in this style"; found by search there, it is greyed and off: "This style has no glow by day to turn off"). Light glow at 0 %: status "Light glow is at 0%, so nothing glows", the other two greyed. While Color is on and off its defaults, "The Color page is also changing brightness and color" with *Open* in the state slot |
| Sun | "Sunlight, the shaded side and the sun itself; you see them from dawn to dusk" | **Daylight** (contrast): Sunlight, Sun color, Shaded side, Shaded side color, the studio link. **The sun in the sky** (sun; status "<style> · sun and glow pictures", "· no glow", or the picture problem): Sun height, Sun size, Sun glow (left out where the style has none: the status says "· no glow"; found by search there, it is greyed: "This style has no sun glow to change"), for a style with pictures the group *The style's sun pictures* (Style's sun picture, Style's glow picture; "Off: the game's own sun / glow"; a picture problem replaces the group label and greys both; an older save's `pictures.all` off shows both off, and turning one on clears it while the other keeps its own key off). **Dawn and dusk** (sunset): Dawn and dusk warmth (Cool / Warm gradient), Dusk speed (Slow / Fast); its status also counts an older Day warmth. **Day hours** (clock; status "Sun up <rise> to <set> · <n> hours"): Sunrise, Sunset, and while the hours in effect are not 6:00 / 18:00 a street-lamp note worded by direction |
| Sky & clouds | "The sky above you and the clouds crossing it, at every hour and in every weather" | **Sky** (horizon): Sky color, Horizon color, Sunset sky, Sky brightness, then the studio link (Sky). **Clouds** (cloud): Cloud color, Cloud cover, Cloud softness, Wind, then the studio link (Clouds). Weather is its own hub row |
| Weather | "How often each weather comes, and how long it stays" | **Weather mix** (scale; status, accented when changed: "All four equally often", "<weather> most often" or "<weather> every time"): Clear sky, Partly cloudy, Overcast, Stormy (value "1 in <n>", "Always" or "Never"; "Raising one makes the others rarer"; the last weather above 0 stops just above Never: "The last weather left can't go to Never"). **How long it stays** (hourglass; status "A new weather every <n> h"): Weather changes every (1–24 h), "Changes show at the next weather change". Without Seasons only "Needs the Seasons expansion; without it the style's own weather is used". Its ⋯ has *Put back Weather* |
| Fog | "Fog and haze soften the distance; how much depends on the hour and the weather" | **Fog and haze** (cloud-fog): Fog thickness, Fog distance (a ratio scale: 100 % in the middle, 25 % and 400 % at the ends), Haze, then "Night haze is on the Night page" with *Night*, then Advanced: only the weather and hours dropdowns (hours with Night) and "Haze, as picked" (none for Night in All weathers) (no group of its own, no inset); **Under water** (fish): Underwater fog |
| Water | "The sea, lakes and ponds; their color shows by day, their waves all the time" | **Color** (palette): Water color, Water glint, then the studio link. **Water surface** (waves): the busy line when it applies and the status does not already say it (amber "Another mod already changes the water surface, so these three stay as they are", or muted "Waves and ripples can't be changed on this game version"; the status says it when nothing is changed), Waves, Reflection blur (Sharp / Soft), Ripples (Coarse / Fine, 100% in the middle: 25 to 100% on the left half, 100 to 200% on the right), "Water reflections are on Water & Snow" with *Open*. Water & Snow has the reverse note "Water color and waves are on Atmosphere" with *Open* |
| Night | "How dark nights get, the moon and the stars; you see them from dusk to dawn" | Only while the area is off, its off line first. **Darkness** (moon): Night brightness ("How dark streets and lots get"; a dropdown, Darkest … Brightest, under its label when narrow), Night sky brightness, Night warmth (Cool / Warm gradient), Shaded side at night, Night haze, then the studio link (night light). **Moon and stars** (star): Stars, Moon size, Full moon nights. Last, **Moonlight and night color** (moon-star; Night Lights' rows, live whatever this area's switch says; status "The same in every style" or "Night Lights · off" with "Moonlight and Night color need Night Lights" and *Turn on*): Moonlight ("Raise for moonlit nights"), Night color, then the rooms line with *Lighting* (Lighting > Inside & floors, *Follow Night color* pulsed) |
| Lamps | "Lot lamps and street lamps; you see them most after dark" | **Lamp light** (lamp): Lamp warmth (Cool / Warm gradient; "Some kinds of lamp keep this style's own color, so warmth skips them" when the saved style colours some lamps), Lot lamp brightness, Street lamp glow, Use the style's lamps (only on a style with lamps: "This style has its own light for <n> kinds of lamp; off uses the game's"; the clock note "Some lamps change after you load a save again" when they cannot change live), and while the edits hold single-lamp changes that differ from the saved style the info line "<n> kinds of lamp were changed on their own; Put back Lamps clears them" (no button of its own: the header's *Put back Lamps*, shown while they differ, returns them with the rows). On a build without the lamp addresses "Lamps can't be changed on this game version" and the rows greyed. No hold eye (it never held lamps) |
| Shadows | "The sun's and moon's shadows; they are the same in every style" | **Sun shadows** with its switch in the header, then Sun and moon, and Trees, plants and hair ([sun-shadows.md](sun-shadows.md#status)). A card's status is "Changed · <its rows>" in the accent, else empty; while off only the first card says "Off · the game's own shadows". Footer *Put back Shadows* while a row is off its default (greyed while off): every row back to its default, the switch as it is (toast "Shadows put back to their defaults"). No eye, no off line |
| Hour & weather studio | "Pick a part, then double-click the graph to add a point" | See [Hour & weather studio](#hour--weather-studio) |

Per-lamp editing is no longer in the menu; saved single-lamp edits still apply ([Each lamp](#each-lamp)).

### Hour & weather studio

One page for every colour curve (`Page::Hours`, drawn by `SkyLight::DrawHoursPage`; the edits are
[`features/sky_hours.cpp`](../../features/sky_hours.cpp), checked offline by `StudioChecks`). Without Seasons its title
is "Hour studio" and it has no weather tabs. It opens from the hub's second card (on the Horizon), from the studio links
and from a page's ⋯. The search finds the page by its name (it is a picture, so its body is not searched). Picking a
part, a weather, a moment or a point is a view: no toast, nothing stored. A drag on the graph is told once, when it is
let go ("Hour set to <time>, between its neighbors" where the next points stopped it), and Esc while it is held puts it
back. Without Seasons no text names a weather.

- **Header:** back arrow, title, the hold eye and ⋯ (`BeginActionMenu`, titled with the part): *Copy this part to other
  weathers…*, *Copy one moment to other weathers…*, *Make <weather> like Clear* (greyed on Clear and Any), then *Put back
  this part (every weather)* and *Put back everything by hour*. The copies open a dialog ("Copy <part> to other
  weathers", "From <weather>", for a moment a *Moment* dropdown, a checkbox per other weather, Cancel / Copy).
- **Part:** the graph card's first row, *Color*: one dropdown, "<group> · <part>" with the group muted; its list grouped Light (Sunlight, Shade from the
  sky, Shade from the ground), Sky (Sun, Glow, Sky overhead, Overhead away, Horizon, Horizon away), Clouds (lit and dark
  sides, low and high) and Water (Water, Sun on water), a dot on changed parts; Up / Down step it.
- **Weather tabs** (Seasons only): Any · Clear · Cloudy · Overcast · Stormy, a dot on a changed weather. Any shows
  Clear's curve and writes each change into the four weathers on their own keys. Switching part or weather keeps the
  picked hour and crossfades the line. In a narrow window the longest names take the room the short ones leave.
- **The graph card:** the moments' names over their bands (Night 0, Dawn 6, Morning 8, Afternoon 12, Sunset 18, Evening
  19.5 curve hours, drawn at clock hours from the live sunrise and sunset), a click zooms to one, and while zoomed a
  muted *Whole day* link. The plot: the now hairline, the style's line dashed, the part's line, its points (all when 12
  or fewer are in view, else the picked one, the ones near the mouse and the one whose row is pointed at), the picked
  one's chip "20:24 · 74 %" (brightness over the style's at that hour), then the hours. Mouse: a click picks a point,
  a drag moves its hour (5-minute steps) or its brightness, whichever way it moves first, Esc during a drag puts it back;
  a double-click adds a point or opens a point's colour; the wheel zooms around the mouse; a drag on empty space pans.
  Keys while focused: Left / Right pick, with Shift or Ctrl move, Up / Down brightness, Delete removes (the next point
  is picked), Insert adds, Enter opens the colour. The keys show in a tooltip under the card, never over the graph.
  With no world: "Load a save to see the game's colors".
- **Points card:** its header says how many ("<n> through the day"); then one compact row per point in view, in time
  order, in fixed columns: a changed dot, the hour field ("18:24", "1824" or "18.24"; Up / Down move it 5 minutes), the
  colour (a 44 × 28 swatch, the shared colour popover, Exact: R, G, B), the moment's name, the brightness % over the
  style's, ×. The picked row has the accent fill; pointing at a row rings its dot and pointing at a dot lights
  its row; picking with the keys scrolls its row into view. About 8 rows show, then the list scrolls. Zoomed, a muted
  link "<n> more outside <moment>" zooms out. A curve keeps two points ("A curve needs two hours").
- **The card's last line:** *Add a point* at the left (in the widest gap of the hours shown, keeping the curve's look;
  greyed with the reason in its tooltip when the points shown are too close for one more) and at the right *Put back the
  style* (this part in this weather; asks "Put back? Yes / No" for 4 s).
- **Undo:** every gesture is one step (a drag, a typed value, a menu action); Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z while no
  field is being typed in, and the change toast's *Undo*.

The edits are the same `[[curve]]` points as before ([By hour](#how-it-works)); no format changed.

## How it works

Addresses are Steam 1.67.2. WM = `[0x011ECBC4]` (world manager); the weather timeline T = `[WM+0x74] + 0x10`
(`FUN_00580430` is `lea eax,[ecx+10h]`); the sky = `[WM+0x64]`; the LightingCommon blocks sit at G = `0x011D08D0`
(current `+0x00`, fade start `+0x50`, target `+0xA0`, saved for Create a Sim `+0xF0`, each `0x50` bytes; fade length `+0x140`,
time `+0x144`).

- **Curves.** Weather w (Clear, PartlyCloudy, Overcast, Stormy, Custom) is the block B_w = T + 0x10 + w·0x1A0: its 12
  curves (sun, halo, sky, horizon, sun/moon light, ambient top/bottom, water, glint, fog) at B_w + 0xA0 + k·0x10 and its
  10 cloud colours at B_w + 0x20j + 0x10L. The 5-weather blend `FUN_00C170A0` (call `0x00C170F0`) and the cloud colours
  `FUN_00C17140` (call `0x00C1719F`) read them through the key evaluator `FUN_00C16DD0` (thiscall: begin `[ecx]`, end
  `[ecx+4]`; out, time; `ret 8`), with EBX = T at both calls. Both calls go to a naked thunk: slot (ECX − EBX) >> 4 =
  1 + w·26 + s (s = 10 + k for curves, 2j + L for clouds; highest 126) picks the Look's own `{begin, end}`, which is
  handed to the same evaluator. Empty slots, and Game, keep the game's curve. ECX and XMM4 stay as they were.
- **Weather values.** After the per-weather loader `FUN_00C18880` (calls `0x00D6D876` and the reload `0x00C6D7EB`):
  StarIntensity, ManmadeLightIntensity and DaytimeBloom (B_w + 0x190 / 0x194 / 0x19C), cloud visibility (+0x160),
  sharpness (+0x168) and scroll rates (+0x170, U then V).
- **SkyCommon.** After `FUN_00C128C0` (call `0x00C1609D`; the reload call `0x00C6D828` only when its bytes are the game's,
  since another mod may hold it): sun, halo and moon radius (×10, `0x994`, `0x998`, `0x99C`), SunDegreeOffset (degrees ×
  the constant at `0x010740A4`, `0x9A4`), StarfieldDegreeOffset, MoonReflectionFactor, HorizonLightSkewFactor (`0x9B4`),
  SunsetDimmingSpeed, SunriseTime (`0x9C4`), SunsetTime (`0x9C0`), SunDominanceTime, SunDegreeMovementStep (`0x9D4`,
  radians), the blend threshold (`0x9D8` = min(max(radians, 0), `0x9D4`), as `0x00C12C81` computes it), Bloom
  (`0x9E8`, `0x9EC`) and UnderSeaFog (`0x7C0`..`0x7C8`). The generator converts the units in float32 as the parser does
  and leaves out every key the mod's file does not set, so the world's own value stays (Director's Cut's source has no
  `[UnderSeaFog]`: Isla Paradiso keeps its 10 / 82.1 / 0.42).
- **LightingCommon.** After the parser `0x006C3080` (call `0x006C34D1` in `0x006C3480`; args file, n, target G+0xA0):
  BloomRampThreshold / Intensity (`+0x00`, `+0x04`), LightProbeSaturation, GrayscaleProbeIntensity (`+0x10`, `+0x14`),
  AmbientProbeScale (`+0x40`) and SunlightScale (`+0x48`) of section 0 (`[Lighting]`, n ≤ 0) or 1 (`[Lighting1]`, n = 1).
  For n ≥ 2 the game reads `[Lighting<n>]`, which is left alone. The game then fades the current block to the target over
  5 s itself.
- **Scripts' sunrise and sunset.** The copy of sky `0x9C4` / `0x9C0` into WM+0x12C / +0x130 at `0x00C6248B`
  (`FUN_00C10CD0`, read only by `World_GetSunriseTime` / `World_GetSunsetTime`) gets the game's times, so gameplay never
  depends on the Look.
- **Lighting switch.** The script native `0x00786BD0` calls `0x006C4770` (`0x00786BE3`): n = 0 and n = 1 are the sunrise and
  the full moon, n = −1 (Create a Sim opens) saves the current block in G+0xF0 and parses section 0, n = −2 (it closes)
  fades back to the saved block without a parse. Apex notes which section the saved block belongs to, and on a Look
  change gives the saved block the new Look's (or the game's) values of that section. The current block is a mix of two
  while a fade runs, and the game would save that mix and keep the town on it: Apex saves what the fade leads to instead.
- **Snapshots.** Each written float keeps {address, game value, Look value}. A field that still holds the Look's value
  after a load keeps the game value recorded before (a loader that cannot open its file leaves its fields as they were).
  Putting back writes the game value only where the field still holds the Look's: values the game changed since are left.
- **Styles and edits.** Every source of a sky (a built-in Look, a style file ("Style files" below), an import, a preset, Undo) is a style
  id plus the player's edits, made by `Compile()` (`features/sky_style.cpp`) into one immutable `CompiledStyle`: the 131
  slots (a built-in's point into its header, an edited curve into the style's own 16-aligned keys), the weather, `[sky]`
  and LightingCommon writes, and empty places for the pictures, Sea / Pond, lamps and an import's left-out parts. The
  `[sky]` writes are made from the SkyCommon.ini values by a port of `look_header.py`'s `sky_writes`, whose guard never
  writes 0x9B8, 0x9A0, 0x9A8 or 0x9E4. Game with no edits compiles to nothing: no code site is written. Edits apply as By-hour curves (a curve
  replaced) and as the Day and night grade below; the other edit values are kept for the sliders that use them.
- **Day and night** (the grade rows of Sun, Sky & clouds, Fog and Night: each main row sets its own parts in every
  weather; Fog's Advanced sets one weather and part of Haze as "Haze, as picked"; the other rows' values by weather and
  part, set by earlier menus, still apply and show as "Mixed"). Five grades per part of the day
  (Dawn, Day, Dusk, Night) and, with Seasons, per weather, baked into the keys by `Compile` (`BakeCurve`): no per-frame code, the game's evaluator lerps the graded keys.
  The parts are a piecewise-linear partition of unity on the canonical curve time `FUN_00C11970` builds (sunrise is
  always 6, sunset always 18, in every season), knots 4.5 / 6 / 8 / 16 / 18 / 19.5: Night up to 4.5 and from 19.5, Dawn
  at 6, Day 8 to 16, Dusk at 18, linear between. Where a curve's grade differs between parts, keys are added at the knots
  (and their ±24 h copies inside the curve) with the base's value there, lerped as `FUN_00C165E0` does, so the grade's
  corners land on keys. Base keys: a By-hour curve, else the style's, else a copy of the world's own keys (T + 16·slot)
  taken on the thread that reads the curves (a Game grade compiled from the menu waits for them; the switch compiles it
  again with the world, and again after each weather load). Slider map: *Sunlight* scales k6 SunMoonLight and k10 the
  water glint (no night row: Moonlight owns the night's sun light); *Shaded side* k7 / k8 (ambient top and bottom); *Sky
  brightness* k0..k5 and the ten cloud colours; *Haze* divides the k11 fog start and end distances (at most ×20 at 0 %;
  .z and .w kept); *Warmth* multiplies k6, k7, k8 and k10 by pow((1.25, 1, 0.72), a) or pow((0.85, 0.97, 1.30), −a) and
  rescales to the key's Rec. 709 luma (`NightColour::Luma`), so the light's brightness stays, between keys too. k9
  WaterColor has no slider. *Brightness* (Overall look, `sky.brightness`, 0–200 %) multiplies k0..k5, the cloud colours,
  k6, k7, k8 and k10 at every hour, in every weather (not the fog). The colour rows (`kCurveTints`, `sky.<row>` = [r, g, b]
  factors 0..4, white not stored) multiply their curves' red, green and blue after the warmth, blended by the part
  weights over their parts: *Sun color* k6 and *Shaded side color* k7 at dawn, day and dusk; *Sunset sky* k4 / k5 at dusk;
  *Sky color* k2 / k3, *Horizon color* k4 / k5, *Cloud color* the eight ColorWRTSun / ColorWRTHorizon curves, *Water
  color* k9, *Water glint* k10, at every hour. The row's swatch is the curve's Clear colour at noon for every row that covers the day (at dawn the curves pass through the night's dark colours, the glint's through black), *Sunset sky*'s at sunset (18:00)
  (the studio's edits included), S, at the curve's scale m there; a pick stores it as the row's target P (`sky.<row>Target`,
  dropping the factors), which every key of the row's curves takes as r × (c + (P ÷ luma(P) − S ÷ luma(S)) × luma(c)),
  r = luma(P) ÷ luma(S), no channel below 0, blended by the part weights after the factors: exactly P × m at that hour,
  any hue (also one S lacks), the other hours keep their own variation, as much darker or lighter (a darker pick of the
  same hue only scales them). P's luma is held to 4× S's; a black S (luma below 0.001) is left alone. Older factors
  still multiply as before when no target is stored, and the swatch then shows S times them. Two targets on the same
  curve add their shifts (*Sunset sky* and *Horizon color* both move k4 / k5 at dusk), so each swatch shows its own
  pick and not the sum. On Game with no world yet the target is kept and graded once the world's keys are read; the
  menu cannot read S then (nor in search without a curve), so the popover has no style chip, ticks or Brightness %, and
  any pick is stored. Alpha is never touched. Values equal to the style's (100 %, warmth 0) are not stored, so
  neutral sliders give the style's table bit for bit and Game with neutral sliders compiles to nothing. k3 also drives
  window lights and k3 / k6 feed the game's light change probes (`FUN_00C17260`, `FUN_00C17300`): a strong Sky
  brightness or Sunlight change makes those react as they would to a mod's curves. A drag recompiles and republishes
  through the same request path (at most once per sky update).
- **By hour** (the [Hour & weather studio](#hour--weather-studio); before it, By hour and weather and the Exact colors
  rows of Sun, Sky & clouds and Water). One curve of one weather (Clear sky, Partly cloudy, Overcast, Stormy;
  Custom is never edited) as points: `[[curve]]` edits whose keys are the base keys of the Day and night bake (so the
  sliders apply on top). A curve is only drawn until its first edit, from its exact keys (the style's, else the world's
  own); the first edit stores its points, taken from those keys by Ramer-Douglas-Peucker on all four channels with a
  0.5/255 bound (`HourPoints`: every key is within the bound of the points' line at its time, so the curve is too between
  keys; a texture-route curve's 120 keys give fewer points). An INI-route curve keeps its wrap: its two
  `FUN_00C178B0` copies (the last key at t − 24 first, the first at t + 24 last) are taken off and the edit stores
  `wrap = true` with points in [0, 24); `CurveKeys` puts the same two copies back at compile time. A texture-route curve
  has no wrap and keeps clamping past its ends. The editor keeps the evaluator's rules: at least 2 points (*Remove this hour*
  greys at 2) and strictly increasing times (a point moves only between its neighbours ± 10 min and, in the editor, inside 0:00–23:50 (`PointRange` itself stops one minute before midnight), so
  it is never re-sorted and cannot cross midnight). A new point (*Keep this hour*, or any edit at a moment or an in-between hour) takes the colour the curve has
  there (`InsertPoint`, the evaluator's lerp), at least 10 min from its neighbours, so adding never changes the picture. Times are stored in canonical curve hours
  and shown in clock hours through the inverse of `FUN_00C11970` with the live sunrise and sunset (sky `+0x9C4` +
  `+0x974`, `+0x9C0` + `+0x978`; 6 and 18 with no world): `CurveTimeOf` / `ClockOf`. A part's colour field edits the colour itself (its Exact fold in engine values): R, G
  and B each 0 to the curve's scale (the largest of 1, the style's value there and every point's largest channel), so
  each point reaches as high as the curve goes (texture curves 1.5), alpha untouched. The
  list leaves out FogDistance (not a colour) and the clouds' ColorWRTShadow (negative by day). Live: every edit
  recompiles through the same request path as a slider.
- **Night brightness** (Day and night, Night; `sky.nightBrightness`, a step −2..2 shown as Darkest / Darker / Normal /
  Brighter / Brightest). Director's Cut's source comes in three night variants, darker, default and
  brighter, that differ only in the night keys of AmbientSkyTop / AmbientSkyBottom (k7 / k8; on 0..255: default top 45
  in Clear and Partly cloudy, 40 in Overcast, Stormy and Custom, bottom 30, Overcast 35; darker top 1, bottom 0; brighter
  top 95, bottom 70, in every weather). `Compile` bakes the step into k7 / k8 of every weather on the style's own keys,
  before Dusk speed re-times them and before the Day and night grade (`NightBrightness`): the keys whose Night weight is
  1 (canonical time before 4.5 h or from 19.5 h, the keys the source changes; a Dusk key such as Overcast bottom's −6 h is
  left as it is) and, where keys stand less than an hour apart (Ethereal Glow's every 12 minutes, the studio's), the ones
  of the dawn and dusk ramps by their Night weight, else the whole step would come between two of them; no keys added. The grade then scales the result, and the knots it adds at 4.5 h / 19.5 h take the
  value between the changed keys (the source's own ramp toward dawn). ±2 go to the source's darker /
  brighter value, ±1 half way. A channel holding the source's default value of that weather gets the source's value
  exactly, so Director's Cut (byte-identical to the source's default variant with its shadow sky settings) gives the
  darker and brighter variants' night curves bit for bit (`tools/sky_light_test`); any other channel (Ethereal Glow, Game's own keys, an edited curve) is scaled by the same ratio (Darkest about ×0.02 top and ×0 bottom, Brightest about ×2.1
  / ×2.3), so its hue stays. Normal (0) is not stored and bakes nothing: the style's table bit for bit, and Game with
  no other edit writes nothing. On Game the world's own keys are graded as for the Day and night sliders. Darkest and
  Darker together with a low Night Lights *Night color* (less of the game's blue) can make outdoor nights almost black:
  the sky then gives almost no ambient light and only the moon and lamps light the scene.
- **Full moon nights** (Day and night, Night). Off: `[Lighting1]` gets `[Lighting]`'s values (the style's, or on Game
  the game's, known once a parse or a switch at section 0 was seen), in the LightingCommon hook and live (target and the
  block saved for Create a Sim, with the edit fade). Limit: switched off on Game in the middle of a full-moon night before the
  hook has seen a `[Lighting]` parse, it applies from the next night's switch.
- **Sky rows** (live overrides on the style, on the Sun, Sky & clouds, Fog, Water, Night and Overall look pages). Each row compiles (`SkyEdits` in `features/sky_style.cpp`) to a field edit
  {offset, op, value} on the weather timeline, the sky or both LightingCommon sections, or to a bake. At every apply the
  engine makes one merged write list per target (`MergeWrites`): the style's writes, then each edit on the style's value
  where the style writes that field, else on the game's (the snapshot's game value while the field still holds Apex's,
  else the live one, read right after the restore); the old values go back and the merged list is written in the same
  locked call, and the guard drops sky `0x9B8`, `0x9A0`, `0x9A8` and `0x9E4` from it. Rows: *Sunrise* / *Sunset* set
  `0x9C4` / `0x9C0` (4:00–8:00, 17:00–21:00, 10-minute steps; the scripts' copy keeps the game's times as before); since the scripts keep the game's times, street
  lamps keep the game's on and off times, which the row's description says (no hours named: unchecked in game, and a
  Seasons world may move them); *Sun
  height* sets SunDegreeOffset `0x9A4` = 90° − the noon height (40°–85°; the game's 30° offset shows as 60°, both styles
  70°), read every sky update, so shadows follow; *Dusk speed* (50–200 %) re-times every curve of every weather inside
  the bake (`DuskWarp`: canonical 18..21 h, the first 1.5 h of dusk take 1.5 / speed h, at most 2.5 h, the rest fills up
  to 21; 18 and 21 fixed, keys strictly increasing, a key landing within 1e-4 h of its neighbour dropped) and scales
  SunsetDimmingSpeed `0x9BC` so the moon on water keeps pace; *Stars* × StarIntensity (+0x190, every weather); *Sun size*,
  *Sun glow*, *Moon size* × `0x994` / `0x998` / `0x99C`; *Cloud softness* 1 − (1 − x)·R on the cloud
  sharpness (+0x168) of both layers; *Cloud cover* on their visibility threshold (+0x160): the same up to 100 %, then
  x·(2 − R), so 0 % is 1 (no clouds), 200 % is 0 (everywhere) and every step between changes it; *Wind* × the scroll rates (+0x170 / +0x174, +0x180 / +0x184);
  *Fog distance* (25–400 %) × the k11 start and end and *Fog thickness* × k11 .w (the INI `curve`, vanilla 1; kept above 0, not clamped to 1; which way it thickens is not read from the shader yet) in the bake; *Underwater
  fog* divides `0x7C0` / `0x7C4` (at most ×20); *Weather chances* write ProbabilityWeight (+0x198) = chance × the largest
  base weight of the four weathers (shown as each weight over the largest); *Weather changes every* sets
  WeatherRandomizeInterval `0x9DC` (1–24 h); *Colorful light* × LightProbeSaturation (+0x10), *Washed out* ×
  GrayscaleProbeIntensity (+0x14), *Light glow* × BloomRampIntensity (+0x04), *What glows* adds −1..+1 to
  BloomRampThreshold (+0x00, at least 0; the Glow card is grey with its reason while the game's bloom is off: renderer
  byte `[0x011D1860]+0x265`, RenderPostProcessEnabled of `GraphicsRules.sgr`, which the Launcher's *Turn off bloom*
  clears), all in both sections through the edit fade (0.25 s; on Game on top of the game's
  block of that section); *Light contrast* C bakes k6 and k10 × √C and k7 / k8 ÷ √C, *Light tint* bakes k6, k7, k8 and k10
  × tint / luma(tint) (white is none); *Glow in daytime* off writes DaytimeBloom (+0x19C) 0; *Waves* × the sea's and
  the water bodies' big-wave heights (`+0x284` / `+0x288`; ponds have none), *Reflection blur* × the ripple normal
  scales (sea `+0x1A0` / `+0x1A4`, ponds `0x011EB830` .xy: how much the ripples bend the reflection; Apex's own Water
  Reflections read the same constants, so they follow), *Ripples* × the ripple texture scales (sea `+0x170..+0x17C`,
  ponds `0x011EB820`: higher is finer; 25–200 %, since at 0 the normal map is read at one UV and the water is one flat
  tilt). Everything is live next
  frame; the chances and the interval take effect at the game's next weather pick, and the weather already picked stays.
  Only the player's chances are written: a style file's own weights are kept in it, not applied. A row at the style's
  value is not stored, so Game with untouched rows writes nothing.
- **Live switches.** The menu only posts a request (the same style and edits again posts nothing). It is carried out at
  the next curve read, on the thread that reads the curves (the sky update), so the writes never race the game's
  lighting fade or a world teardown; only the newest request is applied, so a drag is applied at most once per sky
  update. With no world loaded (or no curve read for a second) the pump thread does it; the hooks then apply the style at
  the next load. A replaced style is kept 2 s and freed by the sky update's thread, or with no world loaded or no code
  site written (the thunk may still be reading it). Lighting goes to the target block and the game's fade starts
  (`+0x144` = 0, then `+0x140` = 5 s between two styles, 0.25 s for edits of the same style and for the
  page's hold eye, a value still to tune in game), as the parser does. Every step of the game's fade also calls the current
  block's `+0x4C` (`0x006C2270`), which marks each room of the lot to be lit again: for the 5 s of a switch the frames took 17 to 32 ms, and
  Apex solved rooms for light that had hardly moved. While a fade it started runs, Apex puts `RoomsFadeStep` there. It lets the first and the
  last step through, and one between them when the light's scale has moved by 5 % and the rooms marked before have been lit, or
  after 1.25 s, never two within 0.25 s, and puts the game's pointer back with the last. While a style's fade runs, and for 3 s after
  it, the rooms are lit in the background: 4 ms a frame instead of the played lot's 15 (`LotLightingMotion`; not while a lamp is edited). The hold eye shows the game's sky while it is held and
  puts the style back on mouse-up (2 s after the last frame the page drew, if the menu closed while held); the code sites
  stay written meanwhile (the thunks pass the game's values through), so the saved block stays tracked. A style that holds copies of the world's own keys is made again after each weather load. With no
  parse seen yet (a style chosen mid-world) the section is read from the target's GammaCurveRed (+0x20): no style and no
  game file sets it, so 1.84, the exe's `[Lighting1]` default, means section 1; anything else is taken as section 0.
- **ExteriorLightData.** G+0x220 = SunlightScale × 0.35 and G+0x228 = AmbientProbeScale × 0.75 are made only by the
  parser (`0x006C33F9`..`0x006C343F`, the factors read from `0x00FF4634` / `0x00FF4638`). A switch snapshots them,
  writes the style's (the game's go back on Game) and has `[G+0x224]` / `[G+0x22C]` (`0x006C2270`, the sun light update)
  called with G as the parser does. G+0x150 (AmbientProbeScale in the shader vector) needs nothing: the fade callback
  +0x44 (`0x006C28C0` → `0x006C2500`) repacks it from the current block every fade step.
- **Water** (Sea.ini `[MiscSeaParams]`, Pond.ini `[LiquidPondParams]`). Three consumers, each with its parser: the sea
  (`[WM+0x60]`, `0x00C0C1E0` from `0x00C0DC75` at world load, before the sea mesh is built, and `0x00C6D80D`, reload
  kind 1), the water bodies (the pointers in `[WM+0x100, WM+0x104)`, `0x00B5F530` from `0x00B632A2`; the same keys at
  `BodyOff`: +0x1C0 up to `+0x1E0`, +0x1C4 for the big waves and WaterDepthFactor, +0x1A8 for the time rates) and the lot
  ponds (globals `0x011EB810` time scales, `0x011EB820` ripple scales, `0x011EB830` .xy normal scales, `0x011EB870` /
  `0x011EB874` time rates; `0x00AFACD0` from `0x00AFB581` / `0x00AFB598` once per process, and `0x00C6D819`, reload
  kind 3). Each of the six calls goes through a thunk that calls the parser, keeps the snapshot (the parser wrote
  every field, the exe default for a missing key, unless its ini did not open: `0x00C0C20B` / `0x00B5F55B` / `0x00AFACF8`
  skip every write, and a field still holding the style's value keeps the game value recorded before) and, unless the style writes no water, writes the style's values with
  the Water rows on top and keeps the game's. A style's sea table is the mod's whole file (both mods ship all 29 keys);
  SunStretchFactor is held as 1.0f / x in lane x of `+0x1E0` (`divss`, so the generator divides in float). The shaders
  read these fields at every draw (the binders `0x00C0B280`, `0x00B5D610`, `0x00AF9F30` store the field addresses and
  bump the handles themselves), so a write shows at the next draw with no handle bump. A live switch only flags the
  water; a seventh thunk on the sea's tick (`0x00C6D73A`, in WorldManager::Update, every frame while a sea exists; one
  flag test) restores the game's values and writes the new style's there, on the thread that also rebuilds the sea mesh:
  the sea once `sea+8` is set, each water body once `+0x210` is set, the ponds once byte `0x011EB7E4` is set. When the
  tick does not run within a second (another mod's map-view blocker skips WorldManager::Update) the pump writes the sea and the
  ponds once, and only the water bodies wait for the tick (a flag of their own; the pump never walks their list while the game may change it); with no
  sea, or the tick's site taken by another mod, the pump does all of it. The code goes back only once the water is.
  **WaterDepthFactor** (sea `+0x29C`) is read only when the sea mesh is built (`0x00B62900` copies it per chunk; it
  decides how finely the shore is tiled, not the water's colour). When a switch changes it, the tick writes a rect of
  whole metres to `WM+0x114` and sets `WM+0x110` 0 → 1 (compare-exchange), only while `WM+0x1B4` allows a
  rebuild and no rebuild of the game's own is pending (else it tries again next frame); WorldManager::Update
  (`0x00C6D6FB`) rebuilds every sea patch the rect touches on the next frame. All the patches at once (68 in Sunset
  Valley) held one frame for about a quarter of a second, so the rect is a point in the middle of one patch, a patch a
  frame, the ones by the camera first (`features/sea_patches.h`; bounds at patch `+0x220`..`+0x22C`, the list at
  sea `+0x2C8`). The game's setter `0x00C61FE0` is not called (it posts a message). Lakes change at the next load (the water bodies' copy,
  `+0x460`, is never read, and their meshes take the sea's value when built). With another mod's map view open the rebuild waits
  until WorldManager::Update runs again; when the tick cannot run at all, at the next world load. The hold eye's switch
  never rebuilds (it would hitch twice per hold). A world save re-tessellates the sea with the value in place too
  (`0x00C0E4C0`); a load rebuilds it.
- **After a switch** (render thread, at Present, outside the lock: these evaluate the sky, which would re-enter the curve
  thunk; the switch itself, on the curve thread or the pump, only sets flags):
  - the exterior light probe (light manager `[[0x011D1860]+0x1C0]`, probe `+0x64`) is captured again as after a jump of the
    clock: state `+0xB0` = 1, and the game takes both captures, the sky of now and that of the coming hour, in one frame.
    Asked for one after the other (state 2) they took 8 frames each, and the first one done swapped the two: the light
    outside flashed to the coming hour's. Apex first waits until the probe has left the game's queue (`+0x38`): asked
    again while it stands there, the game drops the request for now and takes the coming hour twice, so at dawn and dusk
    the light jumped. At most four times a second, once more when the 5 s fade ends, and when *Night color* changes.
    Force Probe Update (`0x006AEF60`) is not used: its hour for room probes arms full resets. Room probes are left to
    the game. Development builds log each queued refresh.
  - byte `0x01183F70` is set for one sky update (and put back at the next Present): the keyframe, sun, moon and fog pass
    (`0x00C15D9F`) otherwise runs only with a sim step > 0, so a switch made while paused shows at once (unpaused the
    pass runs anyway). The same nudge takes a pending request on the curve thread while paused.
  - if the fade time `+0x144` does not move for 3 frames (paused), it is set just past the length (× 1.001): the next
    fade update (`0x006C2480`, which ends only when time / length > 1) clamps to t = 1, fires the callbacks and zeroes
    `+0x140`, so the fade-end capture follows while still paused.
- **Sky pictures** (Ethereal Glow's sun and its glow): drawn live by swapping textures, never by writing the game's. The
  sky (`0x9F0` bytes, ctor `0x00C12380`, stored at `WM+0x64`) loads `Sky_Sun` into slot `sky+0x4A8` and `Sky_SunHalo`
  into `sky+0x4C0` at its init `0x00C15E80` (loader `0x00C88FB0`, synchronous). A slot's `+0x10` holds the
  TextureResource (0, or low bits set while loading), whose `IDirect3DBaseTexture9*` is at `+0x58` (engine texture object
  `+0x28`, D3D pointer `+0x30`). At each Present, while the applied style draws pictures, Apex reads both pointers from
  the live sky and registers a SetTexture callback (`SkyLightTex`, Late) that binds its own copy in their place
  (`CallOriginalSetTexture`) and skips the game's call; the next frame shows it, paused or not. The copies are
  `A8R8G8B8`, 128 px, 8 levels, managed (they survive a device reset), made from the shipped grey chains so they sample
  bit for bit as the mod's files (every texel of both is grey with alpha 255). The game's binder `0x0060ED60` skips a
  device call while its cache (renderer `+0x120 + stage·4`) says the texture is bound, so on a style change or off the
  stages holding a copy get the game's texture back first (or none when its sky is gone), then the callback is removed
  and the copies released (the stages read through `D3D9Hooks::BoundTexture`). The sky is read from `WM+0x64` at every
  Present (a new world's sky is taken), only while the *sky release* site is written; that hook (vtable[2] `0x00C14840`
  calls the destructor `0x00C12790`, the only path) forgets the sky and its texture pointers before they are freed and
  remembers its address, which is not taken again while `WM+0x64` still holds it, so a texture later made at the same
  address is never swapped. That site goes back last, only after the copies were dropped (the drop needs the game's
  textures alive); without it, or when the copies cannot be made, the menu greys the pictures rows with a muted line. Cost while on: 2 pointer
  compares a SetTexture, about 175 KB of video memory, 44 KB in the ASI; nothing on Game or with the switch off.
- **Turning off** (Game, Turn off Apex): the curve table is dropped first, the values go back, then the code sites. Code
  bytes and every value Apex wrote are restored. Not restored: the fade in progress, the weather the game already picked,
  and at the main menu the current lighting block (G is static; the game fades from it at the next world, as between
  worlds).

Sites (all byte-checked before anything is written; all written in one suspended batch, restored only while they still
hold Apex's call):

| Site | Call | Goes to |
|---|---|---|
| Curves | `0x00C170F0` | curve thunk → `0x00C16DD0` |
| Cloud colours | `0x00C1719F` | curve thunk → `0x00C16DD0` |
| Weather load / reload | `0x00D6D876`, `0x00C6D7EB` | `0x00C18880`, then the weather values |
| SkyCommon load / reload | `0x00C1609D`, `0x00C6D828` (optional) | `0x00C128C0`, then the sky values |
| LightingCommon | `0x006C34D1` | `0x006C3080`, then the lighting values |
| Sunrise / sunset for scripts | `0x00C6248B` | `0x00C10CD0`, then the game's times |
| Full-moon switch | `0x00786BE3` | `0x006C4770`, section bookkeeping |
| Sky release | `0x00C14843` (optional: without it no sky pictures) | the picture swap forgets that sky, then `0x00C12790` |

Composition: Night color redirects `0x00C175F1` (into `FUN_00C170A0`) and the five cloud calls `0x00A51207..0x00A5125E`
(into `FUN_00C17140`), so its grade applies on top of the Look. Moonlight scales the SunlightScale read at `0x00C11B01`,
so it multiplies the Look's. Sun Shadows' low-sun handover reads sky `0x974`/`0x978`/`0x990`/`0x9C0`/`0x9C4`/`0x9D0`
live and follows the Look's sunrise, sunset and dominance time. Shadow length, the moon lift and the moon direction work
on the game's `0x7F0` and `0x9B8`; the Look changes the skew `0x9B4` (Ethereal Glow 0.5, Director's Cut 1.0, game 0.25),
so the sun's height and shadow lengths change as the mods change them. No byte is shared with these features.

### Lamps

A style may carry lamp definitions (LITE, type `0x03B4C61D`): Director's Cut carries the lamps of
its source package (150 lamps). They apply to lights the game **builds** while the style is on: lamps placed in Buy or
Build mode and every lamp of a world loaded afterwards; lamps already in the world are **placed again live** with the new
lamps ([Lamps live](#lamps-live)). While a world is loaded and the lamps in use differ from the ones it holds and the live
re-placing cannot run (the recorder off, or Present not on the light messages' thread; not while it runs), the *Style* row
shows the amber "Reload save" chip ("This change shows after you load a save again") and the Lamps page, under *Use the
style's lamps*, the clock note "Some lamps change after you load a save again". `edits.lamps.useStyle = false`
keeps the game's lamps (Lamps page, *Use the style's lamps*).

- **Apply** (only while a style with lamps is on; Game, Ethereal Glow, the page off and Turn off Apex install nothing):
  an EntryChain layer `SkyLightLamps` on the light object attach `0x006B1430` looks up the ResourceKey (instance, group)
  and keeps its rows thread-local for the call; the attach's CALL of the light builder at `0x006B1539` (→ `0x006B0EF0`,
  which reads only the resource's `+0x2C` count and `+0x30` records) is redirected. The redirect hashes the game's
  records and occluder dwords (FNV-1a 64) and, when a row's hash matches, passes a 0x40-byte copy of the resource with
  the style's count and records; otherwise the original arguments. The game's cached resource is never written, so a
  package in Mods that overrides the same lamp (or another game copy) hashes differently and keeps its own lights.
- **Occluders** (4 lamps add them): the attach builds blockers only when the game's resource has some (`0x006B14E6`),
  so there is no redirect there. After the attach succeeded, when the row matched and the game's resource had none,
  `0x006B1190` (manager; the copy with the style's count, dwords and data at `+0x34` / `+0x38` / `+0x3C`, the record from
  `0x006B0860`) builds them; the game's move then places them. One lamp changes occluders the game already has: those stay
  the game's.
- **Off**: the CALL's bytes go back and the layer is removed (Turn off Apex, the page off, another style). Lights built
  meanwhile keep the style's values until the world loads again.
- **Recorder** (on with the page, whatever the style: the SkyLight patch's Install / Uninstall, so the page off and Turn
  off Apex put the game's bytes back; it changes nothing the game does; it forgets what it kept when it goes off, as it
  no longer sees removals; log `[SkyLight] Lamps: the lamp recorder is on`; other builds need group `SkyLamps`): for every LITE object
  that made a light (the colour thunks list the lights an attach makes; while no one holds the thunks it cannot tell, so
  it keeps every LITE object; objects of a built-in table always) it keeps the ResourceKey (EntryChain
  `SkyLightRecorder` on the attach), the last move's
  matrix and arguments (`0x006B09C0`), the light manager it came to, and the last script colour, intensity, light flag
  and on/off (the light manager handler's CALLs at `0x006B1A10` → `0x006B0B50`, `0x006B1A88` → `0x006B0AB0`,
  `0x006B1A49` → `0x006B0940` (bit 6 of light `+0x100`), `0x006B1A69` → `0x006B0C20`); the object is dropped at its
  removal `0x006C7610`. About 130 bytes per such object (a world of a few thousand lamps: a few hundred KB); none for
  the rest. At 65,536 objects new ones go unrecorded.
  Leaving a world (the first Present out of it) or an attach to another light manager forgets everything kept: object
  ids come back in the next save, so a kept entry would place the wrong object.
  Turned off while lamps wait to be placed again (the page off, Turn off Apex), it goes off after the last one, and the
  lamps count as placed (no "Reload save" chip).

#### Lamps live

A lamp set change (another style, *Use the style's lamps*, the page off, Turn off Apex) queues, in a world, every recorded
object that either set changes (it has rows there) and that the recorder saw placed. At Present, after every other
Present callback (priority 110, so no Apex pass holds a light of this frame past it), on the light messages' own thread
(the attach's; checked, else the lamps wait for the next load), 16 objects a frame are placed again the way deleting and
placing them would:

1. `0x006B0860` (the object's lighting record; none: dropped, it left the world);
2. detach `0x006B1610` (what deleting it in Buy mode runs: the update tree's removal `0x006C4F50` → `0x006C7610`,
   unregister and release of every light and blocker, the record erased);
3. attach `0x006B1430` through its entry, so every layer runs as for the game's message (the style's rows through the
   build redirect and its occluders; object legs; the recorder);
4. move `0x006B09C0` with the recorded matrix (16-byte aligned copy) and arguments: world positions, blockers, and the
   object's re-solve `0x006C4CF0`;
5. the recorded colour `0x006B0B50`, intensity `0x006B0AB0`, light flag `0x006B0940` and on/off `0x006B0C20`, each
   only when the script sent one (a lamp whose script never coloured it keeps its record's colour, as at placement).

The record's entry is then put back as it was (the detach dropped it, the attach recorded it bare). After the last one
the object rigs gather again once. Every light is built by the game's own code, so the Spot cones (x87 `fcos` with
`[0x00FF41F0]` and the 12° penumbra), the record's clamped colour sum at `+0x10` and the occluders are what a load makes,
for all 150 lamps (the 88 of the same shape and the 62 that change type, count or occluders alike), and going back to the
game's lamps is the same path with the game's records. Per object it costs what moving one lamp does.

Apex's caches of lights (object rigs and their lamp colours, lot and room light bridges, the GPU room lamps, outdoor lamp
relights, the lamp mark filter, the tree rig) were checked: each reads the game's light enumeration or registry again,
or drops a light at `0x006C7610`, which the detach runs, as for a lamp deleted in Buy mode. None needed a change.

#### Lamp light card

The Lamps page's *Lamp warmth* (−1..1), *Lot lamp brightness* and *Street lamp glow* (0..2) are style edits
(`edits.lamps.warmth`, `brightness`, `glow`) on the colour of every lamp, made in the colour thunks Night Lights already
has (`ObjectLightBridge`: the seven creation calls of `0x006BDA90` and the script's `0x006BC3E0` at `0x006B0BDE`). The
thunks are shared: Night Lights holds them for its tint of the stock pink, Atmosphere while a row is not neutral, so the
rows work with Night Lights off; the game's code comes back when neither holds them. Per light: Night Lights' tint (only
while it holds them), then the warmth (`WarmthFactors`, the luma put back: Day and night's *Warmth* law), then the gain:
*Street lamp glow* for street lamps (type 11 outside a lot), *Lot lamp brightness* for the rest. Window lights (types 7 / 8,
RectangleWindowLight / CircleWindowLight: daylight into room solves; their constructors `0x006C0870` / `0x006C0E60` write
+0xF0 themselves, so they never pass a creation call) keep the game's colour: the rows change nothing by day. Once a slider is let go, every light of the game's enumeration is re-coloured from its game colour (a light
Apex never coloured is taken with the colour it has), their objects are solved again (`0x006C4CF0` on
`[[[0x011D1860]+0x1C0]+0xD4]`, as after a move) and Night Lights refreshes (when on). All neutral (the default): Atmosphere
holds nothing and writes nothing.

#### Each lamp

Single-lamp edits are no longer made in the menu (the Each lamp list, *Pick in the world* and a lamp's own page were
removed), but the engine keeps them: `[[lamp]]` entries in the settings, presets and style files still load, save,
export and apply, The Lamps page's leftover note "<n> kinds of lamp keep their own changes from before" has its own *Put back*, which returns only them to the style as saved ("Single lamps put back"); the page's *Put back Lamps* returns them with the rows.

Each entry holds up to three values (`[[lamp]]`: `inst`, `group`, then `color` only when set, `brightness`, `reach`),
applied with Night Lights on or off:

- **Color** replaces the stock pink only (the stock lamps' (1, 0.75, 0.79)), scaled to the pink's luma: a colour picked
  in Build mode stays the player's (as Night Lights' tint); Night Lights' tint and *Lamp warmth* leave a lamp with its
  own colour alone. In the same colour thunks as the Lamp light card: the lookup is the attach's key while the attach
  builds the lights (they have no owner yet), else the light's owner id.
- **Brightness** (0–200 %) multiplies the colour written, whatever it is, on top of *Lamp brightness*.
- **Reach** (10–200 %; at 0 the game's falloff would divide by zero) is light `+0x130` (every constructor copies the
  record's `+0x1C` with `fld` / `fstp`): the game's bits are kept from the first change, the light gets them × Reach,
  then its own SetTransform (vtable `+0x14`) with its own matrix (`+0x30`), which unregisters it from the light grid,
  derives its world fields from local ones, recomputes its bounds `+0x134..+0x140` (vtable `+0x50` = `0x006BDDF0`,
  `sqrt(+0x130 / k)`) and registers it again. Only for classes whose `+0x14` was read: Point and street lamps
  `0x006BC6F0`, Spot `0x006BD940`, type 5 `0x006BC850`, type 6 `0x006BCFC0` (each stores the matrix before it reads
  it); types 9 / 10 keep their reach and the row is greyed ("This kind of light keeps its reach"). Lights an attach
  makes take Reach before the game's move computes their bounds. Factor 1 writes the game's bits back and calls
  SetTransform again, so the bounds come out of the game's own code from the same inputs on the same thread. Only on
  the light messages' thread (Present, checked; elsewhere it is logged once and new placements still take it).

After a change, as the Lamp light card: the re-coloured and re-reached lights' objects are solved again
(`0x006C4CF0`), the object rigs gather again and Night Lights refreshes. The style's own lamps (Director's Cut) are the
base; the edits are factors on top. The page off, Game or Turn off Apex drops every edit the same way.

| Site | Where | What |
|---|---|---|
| Light build | `0x006B1539` (only while a style with lamps is on) | `0x006B0EF0` with the style's records on a hash match |
| Attach | `0x006B1430` (EntryChain `SkyLightLamps`, `SkyLightRecorder`) | the rows for the call, the occluder build; the recorder |
| Move, removal | `0x006B09C0`, `0x006C7610` (EntryChain `SkyLightRecorder`) | the recorder |
| Colour, intensity, light flag, on/off | `0x006B1A10`, `0x006B1A88`, `0x006B1A49`, `0x006B1A69` | the recorder |
| Detach, attach, move, script values | calls at Present (`Lamps::Replay`) | placing the recorded lamps again |
| Lamp colour | `ObjectLightBridge` colour thunks (shared with Night Lights) | the Lamp light card's rows; a single lamp's Color and Brightness (`SetLampTweaks`) |
| Light reach | light `+0x130`, then vtable `+0x14` with `+0x30` (`Lamps::FollowReach`, the attach) | a single lamp's Reach |

### Style files

A style of the player's own is a `.apexsky` file (TOML) in `Documents\Electronic Arts\The Sims 3\Apex Radiance\Sky styles\`
(`features/sky_style_files.cpp`; parse, writer and compile in `features/sky_style.cpp`, no windows.h, so the offline check
builds them). `ParseStyle` reads it with toml++; `SerializeStyle` writes it by hand, every float as its shortest
round-trip text (always with a dot or an exponent, so −0 stays a float), and a save reads its text back first and fails
if it would not come back the same. The settings keep `file:<name>.apexsky`; the menu shows the file name.

| Part | Holds |
|---|---|
| top | `format = "apex-sky-style/1"` (anything else is not a style file), `name`, `origin` (`mine` = My styles, `package` = From mods), `copiedFrom` (the built-in a Save copied) |
| `[source]`, `[import]` | an import's package (`file`, `sha256`, `author`) and the ids of the parts it left out (`leftOut`) |
| `[sky]` | SkyCommon.ini keys in INI units, converted by `SkyWrites` as a built-in's `kSkyIni` (0x9B8, 0x9A0, 0x9A8, 0x9E4 never written); `defaulted` lists keys at the exe's default (the world keeps its own; kept for `SunDegreeMovementBlendThreshold`'s dependent write) |
| `[lighting.0]`, `[lighting.1]` | the six LightingCommon fields by name; a section missing one is left out (the game's) |
| `[sea]`, `[pond]` | Sea.ini / Pond.ini keys by name in the engine's units (`sunstretchfactor` is 1 / x) |
| `[pictures]` | `sun`, `glow`, `clouds`, `stars` = `{format = "L8", size = 128, mips = 8, data = "<base64>"}`, the swap's grey chain (21,845 bytes); other formats are left out for now |
| `[[weather]]` | `index` 0..4, the 12 curves and the cloud colours (`clouds1.ColorWRTSunDark` ...) as `[[t, r, g, b, a], ...]`, and `StarIntensity`, `ManmadeLightIntensity`, `DaytimeBloom`, `clouds<L>.visibility` / `.sharpness` / `.scrollU` / `.scrollV`, `ProbabilityWeight` (kept, never applied) |
| `[[lamp]]` | `inst`, `group`, `base` (hex text), `occCount`, `occDw`, `live`, `data` (base64 of the records then the occluder dwords) |
| `[edits]` | the sliders saved with the style, the settings' `edits` schema |

A missing curve or value is the game's own. Untrusted (a player can share one): at most 4 MB, 256 keys a curve, 512
lamps, 1 MB of text a picture, 200 characters a string; floats finite and under 10^6, curve times strictly increasing,
lamps as the builder takes them (1..255 records of types 3..11 with finite floats, 14-dword occluders). What fails is left
out alone and logged; equal lamp records are stored once. A file style compiles like a built-in: its slots, lamps and
pictures point into the parsed file, which the compiled style keeps; `Recompile` (a world's keys, a weather load) uses that
data, so the curve thread never reads a file. The reader caches each file by size and time (looked at once a second); a
file read again gets a new picture id, so the swap remakes its textures. The lamp recorder also keeps lamps of the file
styles used so far. A built-in exported (Export, Save's copy, New style from it) is `BuiltinStyle`: its curves, writes,
pictures (from the RCDATA) and lamp rows; the offline check asserts it reads back and compiles as the built-in, bit for bit.

The Style card's file actions copy Shaders' look files: **Save** writes the edits into the file's `[edits]` (a temporary
file, then an atomic replace); **Save as my style** (a built-in or an import) stores a copy with the edits in My styles
("<Style>", then "<Style> 2" ...; Game's is "My style") and chooses it; the card line says "Saved to <Style>" (no toast:
Undo would not undo a file). **New style** (from the gallery's Add a style): *Current sky* is the chosen style's data
with the edits made here, *Game's sky* an empty style (the world's own sky everywhere); never overwrites, and a built-in
style's name counts as taken, here and in Rename. Its toast's Undo also moves the new file to the Recycle Bin.
**Rename** only moves the file (a taken name fails; the text inside is never rewritten, so parts this build does not
read stay); the choice follows. **Delete** hides it at once with the grouped undo toast; the file goes to the Recycle
Bin when the toast is gone (`deleting` keeps it meanwhile, always written, an empty list too; the chosen one falls back
to Game). A table only takes ids out of `deleting`, never adds one: Undo brings the style back, and a preset or a shared
file can never send a player's style to the Recycle Bin. **Export…** opens the Windows save dialog on its own thread: a
file is copied as it is; a built-in (or a style with unsaved edits, from the card's ⋯) is written as text. Picking
another style while the current one has unsaved edits asks first (Discard them / Cancel / Save, or *Save in My styles*
on a built-in), listing the changed rows; every switch reports "Style changed" with Undo. A file style's saved `[edits]`
come with it when it is picked; the Style row is changed while the edits differ from them, and the card's *Put back*
returns to them. Every row's changed dot and hover Reset also compare with those saved `[edits]` (a built-in's are
none). A preset carrying a file style takes the file in its ZIP as `Sky styles/<file>`; on import it is stored
(identical bytes reuse the file, a clash gets a number) and the preset points at the stored name.

### Import a lighting mod

The picker's [Import] turns a lighting mod (`.package`) into a style of the From mods group, or copies a style file
(`.apexsky`) in, and chooses it (`features/sky_style_import.cpp`; the dialog and the storing in
`features/sky_light.cpp`). The Windows open dialog and the conversion run on a short-lived thread; the result reaches the
card line on the next menu frame ("<name> imported", or "This file is not a Sims 3 package", "This package has no sky or
light settings", "This package could not be read", "This file is not a sky style", "The style could not be saved in the
Sky styles folder"). With unsaved edits the "Save your changes" dialog asks first and the line comes once it closes
(Discard, Save or Cancel); when the Style card is not on screen there is no dialog: the style waits in From mods and the
current one stays. A package with no usable name is stored as "Imported style" (translated). The style is stored like any other
(`Files::Store`: identical bytes reuse the file, so importing the same package again picks the same style) and is
`origin = "package"` with `[source]` (`file`, the package's `sha256`; `author` stays empty: packages carry no reliable
author) and `[import] leftOut`.

The open dialog is owned by the game's window (`Overlay::Window()`), put on top and brought to the front when it opens
(an unowned dialog opened behind a borderless game, out of sight, and [Import] stayed busy). The game's window is enabled
again at once, so the game and the card stay usable: while the dialog is open the Style card shows "Choose the file in the
window that opened" with Cancel, which closes the dialog (a message to its window, or as soon as it exists). Under
exclusive fullscreen (`Screen::DeviceWindowed()` false) no dialog opens; the card line says to put the file in the Sky
styles folder instead.

The dialog-free path: a `.package` put in the Sky styles folder by hand shows in the picker's To import group (the folder
is read each time the picker opens; a package whose name is an imported style's `[source] file` is left out), and one
click converts and chooses it like [Import]; a `.apexsky` put there is a style of My styles at once. The folder button's
tooltip says so.

The conversion is `look_convert.convert()` step for step, plus `look_pictures.py` and `lamps_gen.py`'s checks:

- **Reading the package**: `features/dbpf_read.h`, the plant scan's hardened index reader moved out of
  `features/plant_scan.cpp` (the plant scan keeps its types and its last-copy-wins order). The import keeps the first copy
  of a (type, instance) as python's `setdefault`; a resource is RefPack when the index says `0xFFFF` or (older writers) its
  stored size differs with `0xFB` at byte 1; zlib (`0x5A42`, the Sims 4's) is unreadable, logged and left out. Caps:
  package 512 MB (only its index is read up front), resource 16 MB, INI 1 MB, DDS 4 MB.
- **Per weather** as `FUN_00C18880`: `WorldEnvt_<W>` (group `0x0076A684`, else ignored) with `WorldEnvtIni_<W>`, else the
  `Sky_<W>{Sky,Light,Sea,1,2}` INIs over what the texture left; the texture rows as `FUN_00C17FD0` (A8R8G8B8, 128 wide,
  48 rows; another format leaves only that weather out, where python stops); the INI reader, curves `Name1..24` up to the
  first gap with the ±24 h wrap keys, misc and cloud values, all in the same float32 roundings. Names are FNV-1 64 of the
  lower-case name. A UTF-16 INI (FF FE) is read as wide text (python reads it as Latin-1).
- **Curves** are sanitised as python: one key of equal times kept when the values are equal; two different values at one
  time leave only that curve out (python refuses the package) and name `someColors`, as do keys out of order or a value
  that is not finite or past 10^6 (a style file holds no such value).
- **SkyCommon** keeps every key in INI units with whether the mod sets it (`defaulted`: the world's own value stays); one
  that sets no known key counts as no sky part (a package with nothing else is "This package has no sky or light settings");
  **LightingCommon** both sections with the exe's defaults (a gamma other than the game's is not written: `gamma`);
  **Sea.ini / Pond.ini** only as whole files of numbers, else `water`.
- **Pictures**: `Sky_Sun` and `Sky_SunHalo` when grey, opaque, 128 px with 8 levels (else `sunPictures`).
- **Lamps**: every LITE as the reader takes it (`ValidLite`), stored with `base = 0`: the vanilla copy is not known
  without the game folder. The lamp hook applies a base-0 row to whatever copy the game loaded, but only when the Mods scan
  ended and no Mods package holds that LITE (instance, group), so a Mods lamp keeps the package's. The scan publishes
  the LITE keys before it hashes the sky packages, and a new key set places the active style's lamps again live
  (`Lamps::Replay`), so lamps built while the first scan ran get the style's lights. A LITE that fails the checks:
  `lamps`.
- **Left out and named** by id (translated in the note's tooltip): the DOT05 / DOT06 and Dumpster / Rainbow / Meteor
  variants (`variantsDot`, `variantsItf`), LotRenderSettings (`lotRender`), unread cloud and star textures
  (`cloudPicture`, `cubePictures`). Unread keys and other resources are logged only.
- **Weather chances**: each weather's `ProbabilityWeight` is kept in the file and never applied by default (picking a
  style never changes which weather comes; the Weather chances card is the player's).

**Still in Mods.** A background scan of `Mods\**\*.package` (six folders deep, no links followed; index only, cached by
path, size and time; sha256 only for packages holding a resource the sky loaders read) runs when the page first opens,
after an import, when the picker opens and the last scan is over 60 s old, and when a style with base-0 lamps is applied.
While the page is on with a style other than Game, the page shows one amber note naming the package the style came from
(same sha256; a built-in's package counts) or else any Mods package that changes the sky, with *Show the file*.

## Data and the generator

Each Look is a generated header: `alignas(16)` keys `{rgba, time, pad}` of 32 bytes, a 131-entry slot table of
`{begin, end}` (null = the game's), the weather, SkyCommon, LightingCommon, sea (`kSea`, sea offsets, all 29 keys or
none) and pond (`kPond`, offsets from `0x011EB800`) writes in engine units, and `kSkyIni`, every
SkyCommon.ini value in INI units with whether the package sets it (what `Compile` makes the `[sky]` writes from and a
style export will write; `tools/sky_light_test` checks they give `kSky` bit for bit). Recipe (the
packages are not in the repository; their hashes are pinned in `look_header.py`):

```
python -I tools/sky_light/look_convert.py <package> <temp>/look.json
python -I tools/sky_light/look_header.py <temp>/look.json EtherealGlow features/sky_light_look_ethereal_glow.h
python -I tools/sky_light/look_header.py <temp>/directors-cut.json DirectorsCut features/sky_light_look_directors_cut.h
python -I tools/sky_light/look_pictures.py <Ethereal Glow source package> resources/SkyLight_EtherealGlow_Pictures.bin
python -I tools/sky_light/lamps_gen.py <Director's Cut package> "<...>\The Sims 3" DirectorsCut features/sky_light_lamps_directors_cut.h
```

`lamps_gen.py` reads the mod's LITE resources and each one's copies in the game folder (every `.package` under the
install root, index only): one 32-byte row per (lamp, game copy) with the FNV-1a 64 of that copy's records and occluder
dwords, sorted by (instance, group, hash), and a blob of the mod's records then its occluders. It refuses unknown
packages, light counts outside 1..255, types outside 3..11 (the builder skips them), non-finite or huge values and
occluder dwords other than 14 per occluder. Director's Cut: 150 lamps, 156 rows (6 lamps have two game copies), 22,720
bytes, 89 rows of the same shape as their copy (count, types, occluders).

`lamp_names_gen.py <game folder> features/sky_light_lamp_names.h` names lamps (the former Each lamp list; the table stays for the offline check): every OBJD of
the base game's and each EP / SP's `Packages` and `DeltaPackages` (later ones win) -> its OBJK (same instance) -> the
VPXY it names -> the LITE that VPXY lists; the OBJD's name is the first 64-bit value in it that is a key of the English
string table (CatalogCommon's name comes before its description). Only LITEs with at least one light (`+12` of the
chunk); a LITE several objects share takes the name most have. 531 lamps, 1,968 texts (deduplicated).

`look_pictures.py` takes `Sky_Sun` and `Sky_SunHalo` (type `0x00B2D882`, group 0, instance FNV-64 of the lower-case name)
and writes each one's 128 px, 8-level chain as one grey byte a texel (21,845 bytes each), refusing anything that is not
grey, opaque, 128 px `A8R8G8B8` with 8 levels. The blob is RCDATA 102 in `ApexRadiance.rc`; `Look::pictures` says which
pictures a built-in carries.

| Look | Package sha256 | Keys |
|---|---|---|
| Ethereal Glow | `454ba6d27c37d8cb8d633b5c5a97bb373c3e78cd38e42605db347aa71d780908` | 7,584: 7,560 texture keys (63 curves of 120) + 24 fog keys (6 file keys and 2 wrap keys per weather); Stormy and Custom pass through |
| Director's Cut | `aea5fc1c79622ec5139ba0e6046bbc361a5363e74ff3044beab03c634e7a74ef` | 999: 779 file keys + 220 wrap keys (110 curves × 2) |

The converter follows the engine: per weather `WorldEnvt_<W>` (A8R8G8B8, 120 texels per curve row at i·0.2 h,
byte/255·1.5, `FUN_00C184A0` / `FUN_00C17FD0`) with `WorldEnvtIni_<W>`, else the `Sky_<W>{Sky,Light,Sea,1,2}` INIs (colours
/255, ±24 h wrap keys of `FUN_00C178B0`, the first of duplicate sections). The engine keeps two keys with one time
(sorted insert, `FUN_00C17800`); the converter keeps one and refuses the package when their values differ (Director's Cut's
source has two such pairs, equal). The generator refuses unknown packages, curves with fewer than 2 keys or unsorted times,
non-finite values, and gamma other than the game's defaults.

## Evidence

- All 7,560 Ethereal Glow texture keys are bit-equal to an independent decode; every Director's Cut curve, misc, cloud
  and scroll value, and Ethereal Glow's fog, misc and clouds, are bit-equal to an independent INI reader on both rounding
  paths.
- Samples (in `tools/sky_light_test`): Ethereal Glow Clear sun/moon light at 12 h (86, 90, 95) and 6 h (106, 47, 43) on
  the /255·1.5 scale, the Overcast glint at noon (28, 29, 32), i.e. (42, 43.5, 48) on the 0..255 scale (not 0 as in the
  game), Clear fog constant (200, 2000, 1, 0.5); Director's Cut Clear sun at 6 h (255, 212, 180), SunRadius 310.
- The evaluator port returns every interior key, and the first, bit for bit. At the last key's time the game lerps with
  factor 1 (a + 1·(b − a), which may differ from b by a rounding step); past it the last key exactly.
- The import (`-EtherealGlowPackage`, `-DirectorsCutPackage` of `tools/sky_light_test/run.ps1`; the packages are not committed, the
  check is skipped without them): both packages give the built-ins bit for bit (every curve, weather value, SkyCommon value
  and its set flag, LightingCommon, Sea / Pond, the sun pictures, and each Director's Cut lamp's records and occluders),
  the weathers' sources (Ethereal Glow textures for three, pass-through for Stormy and Custom; Director's Cut INIs for
  all five), the left-out ids (`lotRender` for Ethereal Glow, none for Director's Cut) and a written style reading back
  as written. Bad packages are bounded: not a package, an index past the end, a RefPack stream that does not decode, a
  1 MB INI of small sections, a 1x1 texture, an infinite colour, two different keys at one time.
- Director's Cut converted again from its source's default night variant plus its shadow sky settings (SkyCommon) gives
  `sky_light_look_directors_cut.h` byte for byte except the meta line.
- `tools/sky_light_test/run.ps1` (needs the Visual Studio Installer folder on PATH) checks alignment, counts, sorted finite
  times, the slot math, the samples, the never-written fields and the evaluator over 0..24 h for every slot.

## Deliberate deviations

- A Look reproduces the mod as the engine loads it in Sunset Valley, and in any world without its own `WorldEnvt_<W>`,
  `WorldEnvtIni_<W>`, SkyCommon or LightingCommon. Most EA worlds embed all of these (Twinbrook, Bridgeport, Appaloosa
  Plains, Starlight Shores, Moonlight Falls, Sims University, Oasis Landing, Isla Paradiso, the World Adventures
  destinations and others): there an installed lighting mod's sky curves are never used. The Look applies the mod's
  values in every world on purpose. Development builds log the route the game took per weather (`weather routes`).
- HorizonLightMinimum (Ethereal Glow 1.0, Director's Cut 0.01) is not applied: sky `0x9B8` belongs to the moon lift,
  so the low-sun light height and shadow length follow the game's minimum.
- GammaCurve is not written (fullscreen only, it changes the whole display ramp); both mods keep the game's values.
- ProbabilityWeight and WeatherRandomizeInterval are not written by a style: they change which weather the game picks,
  not how it looks, and a picked weather would outlive the Look. Only the player's *Weather chances* and *Weather changes
  every* rows write them (next pick).
- Sky rows, against the planned rows: *Cloud cover* is 0–200 % of the style's (per-weather values differ, so one absolute
  number could not show the style's value); *Wind* reads "How fast the clouds move" (nothing here moves trees); *Glow*
  is *Light glow* (Color has a Glow card); *Washed out* (once *Grey tone*) is a slider (GrayscaleProbeIntensity is one number), *Light
  contrast* and *Light tint* are curve bakes, not GammaCurve (fullscreen only); *Dusk speed* is a key re-timing (no engine
  field: SunDominanceTime is a hard window, SunsetDimmingSpeed only fades the moon on water), and at 50 % the first part
  of dusk takes 2.5 h, not 3 (which would collapse the rest of the window); *Sun glow* shows only where the style's or
  game's halo radius is above 0 (the game's is 0, so the row is hidden on Game); *Glow in daytime* shows only where the
  style's DaytimeBloom is above 0 (each also while an edit of it is current or saved, so it can be set back). *Shade*,
  *Shade color* and *Night shade* became *Shaded side*, *Shaded side color* and *Shaded side at night* (the Shadows page
  has the cast shadows), and Shadows' *Darkness* and *Night shadows* became *Shadow darkness* and *Moon shadow darkness*
  (Night has a Darkness card); their keys are unchanged. The Water card (decision D3: Water & Snow has no wave or reflection row, only
  Apex's own *Reflection brightness*, so the card stays here): *Ripples* got a description ("How fine the ripples on the
  water are") and Coarse / Fine end labels, and starts at 25 %, not 0 (see above); the card greys with a muted line
  while another mod holds a water settings site; the rows' engine fields are chosen here (above), not in the design.
- Water: a style's sea table is the mod's whole Sea.ini in every world, as the installed mod would be (the mods ship the
  whole file, so Isla Paradiso loses its big swell under either style, as with the mod); the per-world values come back
  on Game. Pond.ini's `[FrozenPondParams]` is never read by the exe and is not carried.
- The Look applies in Into the Future's Dumpster / Rainbow modes and in Lucky Palms / Sunlit Tides too, where an installed
  mod is overridden by those worlds' own resources.

## Excluded

| Part | Why |
|---|---|
| Cloud and star textures, the moon's | Neither built-in style carries any; their slots (stars `+0x3B8`, cube `+0x238`, moons `+0x3D0 + i·0x18`, `+0x4D8`; clouds in the cloud object, `owner+0x68`) come with the first style file that does |
| Pictures other than the grey 128 px chain (style files, imports) | The swap draws only that format; another picture is left out (the game's), an import names it (`sunPictures`) |
| Lamps the recorder never saw placed (the page turned on in a world) | They keep their lights until the world loads again |
| Each lamp's Reach on types 9 / 10 | Their SetTransform was not read |
| Lamp names in languages other than the four tables' | English: the table carries English, Portuguese, Spanish and French only (about 100 KB of text for 531 lamps); no menu shows them since per-lamp editing left it |
| `Gamma`, `LunarCycleTime`, `FrozenPond*` | Never read by the game |
| `[Bloom:Xenon]`, `[Bloom:Ps3]`, LotRenderSettings | Not PC lighting |
| EnableMoonHalo, MoonDegreeOffset, HeatShimmerDistance | Lunar Lakes special case; no reader; live only through its setter |
| Dumpster / Rainbow / DOT05 / DOT06 variants | One Look for every world (above) |

## Settings

| Menu label | TOML key | Type | Default | Values | Effect |
|---|---|---|---|---|---|
| Page switch | `enabled` | bool | `true` | | Off restores the game's sky; Game writes nothing either way |
| Style | `style` | string | `builtin:game` | `builtin:game`, `builtin:etherealGlow`, `builtin:directorsCut`, `file:<name>.apexsky` | The sky and light the game shows. A file style that is missing or does not read shows the game's sky and keeps the id (the row shows the file's name, "This style's file is missing"; Reset goes back to Game); an unknown id is ignored, and its edits with it |
| | `edits` | table | `{}` | `sky` (sky rows: `sunrise`, `sunset` hours; `sunHeight` degrees; `duskSpeed`, `stars`, `sunSize`, `sunGlow`, `moonSize`, `cloudCover`, `fogDistance`, `fogThickness`, `wind`, `cloudSoftness`, `underwaterFog`, `colorful`, `contrast`, `glow`, `greyTone`, `waves`, `reflectionBlur`, `ripples`, `brightness` factors of the style's value; `sunColor`, `shadeColor`, `sunsetSky`, `skyColor`, `horizonColor`, `cloudColor`, `waterColor`, `waterGlint` [r, g, b] factors 0..4 (white not stored; older saves and style files); `<row>Target` for those eight rows (`sunColorTarget` … `waterGlintTarget`) [r, g, b] 0..4: the row's colour in Clear at noon (*Sunset sky*: 18:00), at the curve's own scale, any hue, its luma at most 4× the style's colour; it replaces the row's factors and shifts every hour by (target − style's colour) × that hour's luma ÷ the style colour's luma, no channel below 0; `whatGlows` −1..1; `nightBrightness` −2..2 (Darkest .. Brightest, 0 not stored); `tint` [r, g, b]; `dayGlow` bool), `weatherChance` (`clear` / `partlyCloudy` / `overcast` / `stormy`, 0..4 of the style's largest weight), `weatherEvery` (hours), `day` (`"<slider>.<part>.<weather>" = factor`: slider `sunlight` / `warmth` / `shade` / `sky` / `haze`, part `dawn` / `day` / `dusk` / `night`, weather `all` / `clear` / `partlyCloudy` / `overcast` / `stormy`; gains 0..2, warmth −1..1; the style's value is not stored; Custom follows `all`), `fullMoon` (false = Full moon nights off), `pictures` (`all`, `sun`, `glow`, `clouds`, `stars`: false = that switch off; on is not stored), `lamps` (`useStyle` false = the game's lamps; `warmth` −1..1, `brightness` and `glow` 0..2; neutral not stored), `[[curve]]` (the Hour & weather studio: `weather`, `curve`, `keys = [[t, r, g, b, a], ...]`, `wrap = true` when the keys are points of a curve wrapped across midnight, then in [0, 24) and at most 254), `[[lamp]]` (single lamps, saved by earlier menus; no row sets them now: `inst`, `group` as hex text, `color` [r, g, b] 0..1 only when picked, `brightness` 0..2, `reach` 0.1..2; a lamp with none is not stored) | The player's changes to the style (a file style: its sliders, starting from the file's saved `[edits]`); bounded on load (512 entries, 256 keys a curve, finite values), a bad entry is left out alone |
| Colour rows: *Sun color*, *Shaded side color*, *Sunset sky*, *Sky color*, *Horizon color*, *Cloud color*, *Water color*, *Water glint*; *Light tint*; a single lamp's *Color* (saved edits only); the studio's point colours | in `edits` (`sky.<row>Target`, `sky.tint`, `[[lamp]] color`, the curve's points) | [r, g, b] | the style's colour (nothing stored) | any colour; a target 0..4 per channel, its luma at most 4× the style colour's; *Light tint* 0..1; Point color 0..the curve's scale | Picked in the colour popover (`ApexUi::ColorField`, [ui.md](../ui.md) "Color field"): ideas with the style's colour first, then Hue, Strength and Brightness (luma over the style colour's, 0–400 %; not on Sun color and Shaded side color, whose sliders above own it, nor on Light tint and lamp Color, whose brightness the game drops), and Exact (hex, and Brightness where the row owns it; R, G, B for Point color). *Light tint*'s Strength greys past its ×2 cap. Opening the popover writes nothing; the style's colour idea stores nothing |
| | `deleting` | string array | absent | style ids | Style files waiting for their undo toast to close (then moved to the Recycle Bin); always written in the settings, an empty list too; never in presets (KeepProfileParts drops it) |

Before 5.0.0 the choice was `look` (`game`, `etherealGlow` or Director's Cut's old saved value): it loads, in the settings, presets and
Undo, as `builtin:game`, `builtin:etherealGlow`, `builtin:directorsCut` with no edits, and is not written again.
The switch, the style and its edits travel with presets in their own part, Atmosphere (bit 11, found from the `SkyLight`
table, so presets saved before it show the part with no migration); the built-in presets carry no Atmosphere table and keep it. Reset
and Settings > Reset all go back to Game. The Compare shortcut pauses it with the other effects and
puts it back (not yet checked in the game: the sky fades for about 5 s and the lamps are queued again).

## Not verified

Nothing here has been seen in game yet:

- The page as a whole: Game by default leaving the sky as the game's (the lamp recorder's pass-through hooks are the only
  code written then), a live style switch and its 5 s fade, the hold eye's 0.25 s fade both ways, and the page switch,
  Turn off Apex, Settings > Reset all and a preset's Atmosphere part putting the game's sky, water, pictures and lamps
  back live.
- Night's Moonlight and Night color after the move, live with the page off, and Lighting > Lamps & balance's and
  Shadows' *Open* / *Set moonlight* landing on it with the Moonlight row pulsed.
- Rooms at Night's *Follow Night color*: the rooms retinting live as Night color moves (tone only, their brightness
  unchanged), and its note's *Open* landing here with the Night color row pulsed.
- Other game editions (retail, EA app): the `SkyLight` / `SkyTextures` / `SkyWater` / `SkyLamps` addresses from the
  signature scan.
- Import: the open dialog on its thread (in front of a borderless game, its Cancel on the card), the To import group, a conversion of a mod other than the two shipped ones (the converter is checked
  bit for bit on those two only), an imported style's lamps applied over the game's copy (base 0) and their Mods rule,
  the Mods scan's time on a large Mods folder, the still-in-Mods note and Explorer's selection.
- Style files: the picker's My styles / From mods groups, its ⋯ menu and rename row, the New style and save-question
  dialogs, the save dialog of Export… and Explorer on its thread, the Recycle Bin after the toast, and a file style
  applied in a world (curves, pictures from a file, lamps of a file placed again live). The parse, writer and compile are
  checked offline only.

- The curve thunk has never run: the Look on the next frame, sky and water colours, clouds, fog and window lights.
- Lamps live: placing the recorded lamps again has never run: that Present is the light messages' thread (asserted, the
  lamps wait otherwise), that the detach + attach + move + script values leave a lamp as its script left it (the script is
  not told; a value it set through another message is not replayed), what `0x006B0940`'s flag means, the cost of 16
  objects a frame and of their re-solves.
- Lamp light card: the rows have never run. Whether scaling the colour reads as brightness everywhere (the game's
  shaders, the room solve and Apex's lamp passes all take the colour linearly as far as read), whether every window light
  gets a colour through the two paths (a window light without a script colour is taken at the next re-colour, not at
  creation), and that `0x006C4CF0` re-solves street lamps.
- Single-lamp edits (`[[lamp]]`) have never run in game: that the stock-pink Color reads right on scripted lamps, that SetTransform with the light's own
  matrix leaves `+0x120` and the bounds bit-identical (x87 `fsqrt` with the game's control word: same thread), that the
  room solve takes a new reach through `0x006C4CF0` alone, and how Reach reads, since the game's lamp law multiplies the
  colour by the range too (light-objects-and-rigs.md).
- Lamps: the light build redirect, the occluder build and the recorder have never run. Unknown: whether the lamp script's
  colour (`0x006B0B50`) hides the style's lamp colours, the per-object colour sum at record `+0x10` (the builder's, no
  reader found), the ResourceKey layout at the attach's third argument (taken from the table legs' use), and how the
  halved lamp energy of Director's Cut's lamps looks with Apex's lamp features tuned on the game's ranges.
- The thread that reads the curves is assumed to be the sky update's; a switch may mix two Looks for one frame.
- G+0x220 / G+0x228: the parser takes them from the current block (one parse behind); a live switch writes the style's
  section values at once. Whether that differs visibly from the parser's timing is not checked.
- The exterior probe refresh after a switch: capture cost under the bridge, and whether a capture bakes SunlightScale or
  the probe saturation (hence the refresh at the fade end). Room probes keep the old sky until the game recaptures
  them; lot ambient and light maps keep it until the game rebakes them. A world reload gives the exact look.
- Byte `0x01183F70` (one forced sky pass) has no other known writer; that the fade's time step is 0 while paused.
- The section from GammaCurveRed assumes the game's LightingCommon files set no GammaCurveRed. After every switch to
  Game the hooks are removed, so the section bookkeeping restarts as unknown (it heals at the next parse or full-moon
  switch). The world-load path into the parser (script native `0x00786BD0`) is presumed.
- sky = `[WM+0x64]` at live switches against the SkyCommon hook's ECX (development builds log both).
- Mods-versus-world precedence of WorldEnvt, SkyCommon and LightingCommon.
- Whether any code reads the curve keys at T+0xB0.. without `FUN_00C16DD0`.
- The Hour & weather studio has never run in game: the graph's colours against the sky seen, the now line from
  [T+0] and the clock hours from the live sunrise / sunset with a season or a Sunrise / Sunset edit, zoom, pan, adding,
  moving and removing points with the mouse, the keys and the list, the zoom animation, undo during a drag, the cost of a drag that rewrites every point of a moment in four weathers (All), the world-key copy read
  from the menu thread for an untouched Game curve (copied under SEH; a weather load at that moment shows wrong colours
  for one frame, never stored unless edited in that frame), and how a 0.5/255 simplification of a texture curve reads
  (checked offline only).
- Sunrise and Sunset moved far (5:00 / 21:00) have never run in game on Game and on each style (the sun, shadows and sky
  curves follow the moved times; the scripts' lamps keep the game's on and off times, 18:00 / 6:00 expected, unchecked,
  maybe moved by Seasons), and how they read beside a Seasons world's own sun times.
- The colour popover: its strips, ideas, hex field and placement (above the swatch near the footer, at 400 wide and
  at other UI scales), keyboard and gamepad use, and the swatch against the colour seen in game.
- Brightness and the colour rows (offline compile checks only): their look in game, the swatch's colour against the sky
  seen, and weather weights above the style's largest (up to 4 times) at the game's pick.
- Day and night: the look of each row, the part-of-day blend at the knots, the Warmth colours, Haze at 0 %, the
  world-key copy on Game (T + 16·slot), and Full moon nights off on Game and on a style.
- The hub and drill-in pages (all seen offline only, never in game): the Style card's states, message slot and footer,
  the card status lines, Fog's *Edit weather* / *Edit hours* and its "Haze, as picked" row, "Mixed" values, the header's *Put back
  <Page>* icons, the sliders' style ticks, the state lines (off, no world, time of day), the info icons' tooltips and their width in long
  languages, the links between pages (Night haze, Water & Snow both ways, the rooms note, Set moonlight)
  with their landings, and the scroll and keyboard focus kept per page.
- Night brightness: how each step reads at night on every style (Darkest with Night color low may be near black), the
  five-choice row's width in long languages, and Game's own night keys (only keys whose Night weight is 1 change).
- Seasons is detected as `<root>\EP8\GameData` beside `Game\Bin` (the Steam layout); Fog's *Edit weather*, the studio's weather
  tabs, the hub's Weather row and the Weather page's chances show only then.
- Sky rows: every row's look in game; Cloud cover's direction (that a lower +0x160 threshold means more clouds); the
  meaning of fog .w as thickness; that the Seasons weather manager uses ProbabilityWeight (+0x198) at its pick and
  WeatherRandomizeInterval (`0x9DC`) for the next interval; the 0.25 s fade for lighting rows; Dusk speed's look at
  the ends of its range.
- Whether the weather picked under a Look reaches the save file.
- Water: the offsets and lane order read back in game against the active Sea.ini / Pond.ini (the pond ripple lanes
  were read from the parser's stack moves); that the mod's Sea.ini wins over the world's (in Isla Paradiso with
  the Ethereal Glow source package installed, sea `+0x29C` should read 5); what the `WM+0x100` water bodies are in ordinary worlds; that
  WorldManager::Update runs on the render thread (assumed, so the pump's writes are the only ones off it); how much WaterDepthFactor shows at the shore; the look of Waves, Reflection blur and Ripples.
- The ASI grows by about 275 KB of read-only data, plus 44 KB for the sky pictures.
- Sky pictures: that the sky's draws bind exactly `*(res+0x58)` each frame (development builds log the game's pointers
  and the first frame drawn with the style's), that the sky sampler reads them without sRGB (the copies are `A8R8G8B8` as
  the Ethereal Glow source's files, so they match either way), that the water reflection's sky gets the same swap (as the mod's own
  files would), and the rebind on off while a copy is bound.

## See also

- [Validation](../validation/sky-and-light.md)
- [History](../history/sky-and-light.md)
