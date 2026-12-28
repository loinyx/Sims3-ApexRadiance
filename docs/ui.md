# Menu reference (Violet UI)

Apex Radiance has one in-game menu: a window with a rail of workspaces on the left, the open workspace's sections beside
it, one page at a time and a top bar with the search. Its colours follow Apex Launcher's theme, dark or light. Every
feature is a page of cards; main controls are visible and rare knobs sit in a collapsed **Advanced** section. The menu
opens with Ctrl+Shift+F11 by default (other presets below), only once a world is loaded. It is translated into 21
languages, chosen automatically from the Windows language ([Languages](#languages)). This page is the reference for its
pages, widgets, shortcuts, presets and notices; dated design decisions are in [history/ui.md](history/ui.md) and test
evidence in [validation/ui.md](validation/ui.md).

| | |
|---|---|
| Window | `###ApexWindow`, default 960 x 700 units (minimum 420 x 340); layout saved in `Documents\Electronic Arts\The Sims 3\Apex Radiance\apex_radiance_imgui.ini` |
| Settings | `[ui]` table of `ApexRadiance.toml` (keys below) |
| Source | [`apex_gui.cpp`](../apex_gui.cpp) (window, pages, search, presets, notices), [`ui/widgets.h`](../ui/widgets.h) (`ApexUi`), [`ui/row_icons.h`](../ui/row_icons.h), [`ui/violet_theme.h`](../ui/violet_theme.h), [`ui/icons.h`](../ui/icons.h), [`ui/i18n.h`](../ui/i18n.h), [`hotkeys.cpp`](../hotkeys.cpp), [`framework/overlay.cpp`](../framework/overlay.cpp) |

Visible names come from `apex_version.h` (`APEX_PRODUCT_NAME` = "Apex Radiance", `APEX_PRODUCT_TAGLINE` = "for The
Sims 3"); internal names keep "Apex". Visible text uses `APEX_PRODUCT_NAME`, never "S3SS Apex" or "Apex Edition".

## Layout

`Workspaces()` in `apex_gui.cpp` is the one list of workspaces, their sections and the sections' parts; the rail, the
places column, the section bar and the search's page matches read it.

| Workspace | Sections (parts) |
|---|---|
| Home | Home |
| World | Lighting (Lamps & balance, Outside, Inside & floors, Game fixes); Atmosphere, "Beta" (Style, Overall look, Sun, Sky & clouds, Weather with Seasons, Fog, Water, Night, Lamps, Hour & weather studio); Shadows; Window Sunlight; Plants & Grass; Storms & Tornadoes; Water & Snow |
| Image | Color (Adjust, Filters, LUTs); Shaders (Look, Installed shaders); Ambient Occlusion; Depth Blur; Edge Smoothing; Banding Fix |
| Game | Performance; Lot Streaming; Display |
| Capture | Screenshots; Video |
| Presets | Presets |
| Help (bottom) | What's new; Report a problem |
| Settings (bottom) | Menu; Shortcuts; Compatibility; About |
| Developer (bottom) | Developer mode only |

- **Rail:** 74 units wide, up to 118 when a language's names need it, 52 with icons alone (`[ui] sidebar_collapsed`, or
  a window too low for the names). On top the logo (`ui/logo.h`: `ui/apex_logo.png` as a 128x128 texture with mips from
  `ui/logo_data.h`; a tile with `APEX_LOGO_LETTER` if the texture cannot be made), whose tooltip has the name and
  version; then each workspace, icon over name, the selected fill sliding to the open one; the version at the end
  (hidden under 460 units of height) opens What's new, or a public test build's instructions. A workspace opens on the
  section it was left on. A dot on the icon marks something new inside.
- **Places column** (188 to 280 units; workspaces with two sections or more, in a window at least 820 units wide in which
  the longest name of the language has its room: from about 830 in English, 878 in French and 908 in Spanish): the
  workspace's name, its sections with icons, and the open section's parts under it. A section's row can carry "Beta",
  "New", "Off" while its page is off, and a part a dot while it has changes (Atmosphere; the tooltip says what). The
  name comes first: "New" becomes a dot, then "Off" and the badge are left out (the tooltip says "Off"). The width counts
  them whether they show or not, so neither a switch nor a visit moves the page. While the column
  shows, pages draw no tab bar and no back button. Clicking the open section goes back to its first page (Atmosphere's
  hub, the newest What's new). The Presets column shows from 820 units on.
- **Section bar** (narrower windows): the same sections on top of the page. Without room for all it leaves the icons
  out, then moves "New" and "Off" to the tooltip, then wraps the names to a second row.
- **Low window** (under 460 units of height): the section bar scrolls with the page (one of two rows does from 560 units
  down), page subtitles and the version are not drawn, and the rail shows icons alone where the names do not fit. The
  page has its own tab bar for its parts, and Atmosphere's drill-in pages their back button.
- **Top bar** (54 units): the search field, from the page's left edge, at most 300 units wide; the save state (an icon,
  with "Saving…" while `ApexConfig::SavePending()` and "All changes saved" for 2 s after); a Night / Day pill; a
  frame-time pill (`ms · fps`, as wide as "88.8 ms · 888 fps" at least, so a changing frame rate moves nothing); an
  eye-off button that hides the menu while it is pressed (tooltip "Hold <peek key> to hide the menu"); and Close
  (tooltip "Close (Esc); <key> opens it again"). A narrow window drops the Night / Day pill, then the frame-time pill,
  to keep the search 190 units wide; below 60 units the field is not drawn.
- **Page:** a scrolling child, its column at most 760 units wide and centred, with 16 of padding at the sides. It has a
  page title and cards, and slides in from the side it comes from. A hairline shows under the bars once it is scrolled.
  The selected page and each page's part live while the game runs and are not saved (`Go(page, &tab, n)` opens a page on
  a part). There is no footer; a page with something to commit has a 56-unit bar at the window's bottom
  (`ApexUi::kBottomBar`: `SkyLight::ChangesBar` on Atmosphere, `PresetsFooter` on the preset flows): the words at the
  left, 36-unit buttons at the right on the page's column edge, the committing one last. Where both do not fit on one
  line the words stand above the buttons, which keep theirs. In a low window the bar stays one line: the buttons before
  the last become their icons and a count is told short ("3 changes", the sentence on hover; above the buttons where not
  even that fits), except a question or a problem, which always keeps its whole sentence on lines of its own.
- **Page's end:** a page that scrolls keeps room under its last row for the toast and the download bar, so the row can
  always be scrolled above them; a page that fits gets none, and no scrollbar for it.
- **Size:** the window keeps its size in units, so another text size or resolution keeps the same layout, inside the
  screen; the size the player gave it returns when the screen has room for it again. On another screen, as at
  the first frame with a layout file from a larger one, only a window that reaches past its edges is moved.
- **Scroll:** a page opens at its top. Leaving the search gives back the page where it was scrolled to.

## Page structure (every page follows it)

- **Header first.** Nothing is drawn above a page's title. The title has the page's icon in an accent tile on its left
  (muted while the page is off). A feature page uses `ApexUi::PageHeader`: the title and subtitle with the feature's own
  controls on the title line, right-aligned with the cards' switches below ([GPU cost chip] [hold to compare] [before /
  after or ⋯] [switch]). While the switch is off the subtitle reads "Off · your settings are kept" (not while it cannot
  be switched: an unsupported game keeps the subtitle, with the reason under it). The switch never lives in a card or
  only on Home. Pages of independent options (Performance, Display, Capture, Report a problem, Settings) have a plain
  `PageTitle`.
- **Parts only split a page.** No card title repeats its page or part name; such a card has no header and opens on its
  first group label (Ambient Occlusion, Depth Blur, Edge Smoothing, Banding Fix, Display, Lot Streaming).
- **Off is greyed.** While a feature is off its page and every part stay readable, drawn disabled (Shaders' Installed
  shaders stays usable: packs are managed while the look is off); no part repeats a "turn it on" note. What is greyed
  says why under the pointer: "<name> is off. Turn it on to use this", or what is running or missing. Notes with a Turn
  on button are only for a dependency on another page (`TurnOnNote`), and the button turns on exactly what it names.
- **Rows act.** A row changes something or opens something; no row exists only to point to another page.
- **Warnings under the title.** The game's own Edge Smoothing warning is a card on Home (with the old-copy notice) and
  one note under the title of each page it affects.
- **One name and one description per feature**, the same in the places column, the page title, the Home tile and the
  search crumbs; one name per action ("Refresh lights"). A feature's card in the search may have a line of its own when
  only that line has the word a player looks for ("furniture"): these are named in `tools/menu_audit.pl` (`%own_line`).
- **Dialogs** use `ApexUi::BeginModal`: 440 units (one field or a question) or 560 (a list or a grid), centred on the
  menu, a card's padding and 16-unit corners, opaque `kPopupBg`. Each starts with `ModalHeader` (icon, title, one line,
  the X) and ends with `ModalFooter` (the first button, then the committing one at the right). The X and Esc do what
  Cancel does. A flow with several steps is a page, not a dialog (Presets).
- **Questions.** What Undo can bring back happens at once and shows the toast. What it cannot (a preset, a report, a
  downloaded pack) is asked first, in the row's own place with `ConfirmRow` or in the footer bar: Cancel, then the action
  in red. Nothing asks for a second click on the same button. A question the keyboard asked for has the focus on its
  Cancel and gives it back to the button that asked; the second click of a double click never answers it; it ends when
  its page is left, and what was typed or chosen stays.
- **Icons on buttons.** A button that does something has the icon the same action has everywhere else. Words alone:
  Cancel, Discard, Done and OK, the answers to a question, a key's chip, *Apply* in the list of presets (a check there
  means "in use") and *Turn off Apex's* in a shader's row (no room). The icon alone, with a tooltip, only where the
  action is repeated in a list or the words have no room.
- **No icon twice in a row's reach.** A page's first card does not repeat the page's icon, nor a row the icon of its own
  button (`tools/menu_audit.pl` fails on the second).
- **Search** lists results in the menu's order; a feature's switch is its own row there.

## Pages

| Page (icon) | Content |
|---|---|
| Home (house) | Title "Home", subtitle "How the game is running and what is in use" ("Apex is off; your settings are kept" while turned off); Refresh lights and Turn off Apex / Turn Apex on beside the title (under it when narrow). First, only while they apply: the game's Edge Smoothing warning card, the old-copy notice and the recommendation card. **Style and preset** (`NowTiles`): one card with two halves, *Atmosphere* (the style's day dial and name; "In use", "N changes by you" or "Off") and *Preset* (its ring of parts and name; "In use", "Changed by you" or "Not saved yet"), side by side from 440 units where the words of both fit, with the larger marks from 560; a half opens its page. **Status** card, two halves split by a hairline, side by side from 460 units, drawn by the shared `ApexUi::Status*` rows so they line up: *Frame rate* (limit at the right, the rate large with a sparkline of the last 4 minutes, "1% low · varies · hitches in 4 min"; opens Display) and *Game memory* (health state with a dot, the game's use large in GB with two decimals "of 4.00 GB" (refreshed every second while shown), one thin bar in the state colour with Room to save's reserve as a light grey hatched part and the session peak as a tick; "Largest free block · peak" in GB; opens Performance). **Effects** (`HomeTiles`): a line with all effects' switch ("<n> of <m> on", of the pages it switches), then the galleries World, Image and Game of `FeatureTile`s in two columns (one when narrow): icon, name over its detail (cost or state; the page's phrase when off or nothing is measured) and the page's switch; the tile opens the page. Water & Snow, Display and Capture have no switch. A page switch is on while anything on its page is on; off remembers what was on, on restores exactly that, also after a restart or an Undo ([overview_restore]). All effects leaves Lot Streaming and Display alone. While Turn off Apex is remembered, a feature new in an update (on by default, not yet saved) starts off and comes on with Turn Apex on. With the menu closed, a card "Memory is getting low: save your game soon" (or "almost full") stays until OK; its switch is in Performance > Memory |
| World > Lighting (lightbulb) | The Lighting switch and cost on the title line (`PageHeader`); parts greyed while it is off. **Lamps & balance**: Lighting balance (Subtle / Soft / Natural / Custom; the toast has Undo, then *Realistic lamp reach*); **Lamp lighting** (*Lamp updates*: Classic / Instant (GPU)); **Sims** (*Natural Sim lighting*, a restart note while it waits for one and, while Lighting is off, "Indoors, the room's color on Sims needs Lighting"); last **Refresh lighting**, one row per case: *All lights* (Refresh lights), *Only one part* (Refresh terrain, Refresh lots), *Start over* (Restart lighting). **Outside**: Ground and lots (group *Where the light goes* with *Lot lamps light the street* and *Walls shade lamp light near the ground*, group *Brightness* with *Ground light*, a note while *Street lamps light lots* is off); Buildings (groups *Walls* and *Roofs*, each a switch and its brightness); Objects (*Lamps light objects* and its brightness, *Buildings block lamp light on trees and objects*). **Inside & floors**: Floors first (*Upper floors light the ground*, *Outdoor light between floors*, then *Indoor light between floors*, *Walls block light outdoors* and *Light through doors and windows*, the last also needing *Walls block light outdoors*, disabled with a note while *Outdoor light between floors* is off); Rooms at night (group *Background light*: *Adjust the background light*, *Brightness*, *Follow Night color*, then *Blue tint*, or while following the note "Blue tint follows Night color, on the Atmosphere page" with *Open* (Atmosphere > Night, the Night color row pulsed); `DrawRoomToneRows`, callable from any layout; group *Lamp light*: *Outdoor light through openings*, *Indoor light through openings*, *Indoor light adds to the ground* (disabled while the option above or *Walls block light outdoors* is off), *Doors block light*, *Light bounces between rooms*, disabled with a note while *Outdoor light between floors* is off, *True-size furniture shadows* (needs Instant (GPU)) and *Shadow softness* (cm)); Light detail, no badge. **Game fixes**: a line saying they are on by default, then one card per area: Ground and lots (*Street lamps light lots*, *Lamp colors stay near lamps*, *Smooth ground light*, *Update at dusk* and its delay), Objects (*Light stairs, railings, columns*, *Doors and windows stay lit*, *Windows take outdoor light*, *Seamless light on pieces* with *Lamp light on objects*, *Fences and stairs catch light* with *Fence brightness*, *Smooth indoor light*), Floors (*Wall lamps at the right height*, *Seamless walls between floors*, *Every floor in full detail*, *Smooth light maps*, disabled with a note while *Outdoor light between floors* is off) and Sims (*Body hair fix* and its restart note, *Smooth lamp light on Sims* with "Needs Lighting" while Lighting is off, else "Needs Lamps light objects" or "Needs Doors and windows stay lit"). The two Sims cards are never greyed: the Sim shader fixes work without Lighting. See [Night Lighting](features/night-lighting/README.md) |
| World > Atmosphere (cloud-sun; the accent "Beta" chip on its section and after the hub's title) | A **hub** and one **drill-in page** per part of the world (`SkyLight::Page`, routed by `g_skyPage`; each page opens at its top going down and keeps its own scroll coming back up). **Hub**: title "Atmosphere", subtitle "Sun, sky, weather, fog and nights" (the same on the Home tile and in search); on the title line the cost chip (when measured), the hold eye ("Hold to see the game's own sky": the game's sky while held, a 0.25 s fade) and the page switch; no ⋯. First the **style in use** (`StyleHero`): its **day dial**, two rings of the style's own colours around the clock, the sky's outside and the horizon's inside, noon at the top, with a hand and the time at the game's hour (a click opens the studio); its name, where it comes from and its changes; and a ⋯ menu (Save as my style / Save a copy, Duplicate, Rename, Import a lighting mod or style file, Export, Open the Sky styles folder, Undo changes, then Delete). Under it an amber "<file> is still in Mods" row with *Show the file* and one message slot (busy, then the last result or problem with one fix). Then the **style gallery** (`StyleGallery`): a tile per style with its own dial, under the headings Built in, My styles and From mods, three to a row or one; a click uses it, asking first when the style in use has unsaved changes; right-click or ⋯ has Duplicate, Rename, Export and, after a line, Delete, which works at once (its toast has Undo); a search field from ten styles on. **Add a style** ends it with dashed tiles: the lighting mods waiting in the Sky styles folder, *Import* and *New style*. Only without the places column, **Adjust it** then lists the parts as `NavRow`s (Overall look, Sun, Sky & clouds, Weather with Seasons, Fog, Water, Night, Lamps, Hour & weather studio, and Color while it is on and off its defaults) with "Changed · <up to three rows>" in sentence case (`SkyLight::LowerInList`). **Changes bar** (`SkyLight::ChangesBar`): while the style has unsaved changes, every Atmosphere page has a bar at the window's bottom: "<n> changes to <style>" (their list on hover), *Undo changes* (or *Back to the game's light*) and the primary *Save* / *Save as my style*; then for 4 s "Saved to <style>", or in red why it was not saved with *Open folder*. In the search results the hub is its switch and one *Style* row on the shared picker widgets (`BeginPickerField`, `PickerGroup`, `PickerRow`, `PickerRenameRow`). Off, the hub's subtitle is "Off · your changes are kept", the drill-in pages' phrase. **Drill-in pages** (`ApexUi::BreadcrumbHeader`): without the places column, the 36-unit soft square back button centred on the title and sentence ("Back to <parent> (Esc)"; Esc, Backspace and the mouse's back button go up), the page's name, the hold eye (not on Lamps) and the page's ⋯ (*Put back <Page>*, greyed while unchanged or off; on Sun, Sky & clouds, Water and Night *Adjust by hour in the studio*); under it the page's sentence and at most one state line (off with *Turn on*, no world, or the time of day). Card anatomy on every drill-in: `CardStatusHeader` (18-unit icon, a title naming the thing, a status only when there is something to say: "Changed · <rows>" in the light accent or the card's own fact; none while as the style has it or while off) and `CardDivider`; `CardGroup` labels only when a card has two groups or more; every row has `SetNextRowInfo` (percent rows with "100% is the style as it came"); every slider moved off the style's value (or its default) shows a quiet grey tick there, inside the track's round ends (`MarkDefaultsScope`); every warmth row has the Cool / Warm gradient track, no swatch; a grade row whose style differs by weather or part of the day shows "Mixed" (`SliderPercent`'s value text). **Studio links** (`StudioLink`: a `LinkRow` with the clock, "Adjust daylight / the sky / the clouds / the water / night light by hour in the studio") end Sun's Daylight card, Sky & clouds' Sky and Clouds cards, Water's Color card and Night's Darkness card and open the studio on that part; a colour row changed there has the muted line "Changes at <n> hours in the studio"; those pages have no Advanced. **Advanced** is only on Fog, the last row of the Fog and haze card (haze has no studio part): the pickers *Edit weather* (Seasons only) and *Edit hours* (Dawn to dusk, Dawn, Day, Dusk, Night), both dropdowns stacked under their labels, views with no toast; once one is picked "Haze, as picked" ("Night haze, as picked" for Night in one weather) follows as a plain row (no inset), with "Only in: <where>" in its info; Night in All weathers adds no row, its hint asking for Dawn, Day or Dusk (the card's "Night haze is on the Night page" note has the *Night* button). **Hour & weather studio** (`SkyLight::DrawHoursPage`, a picture page: the search finds it by name; "Hour studio" without Seasons): two cards. The graph card: the row *Color* with the part dropdown (`BeginDropdown`, grouped list with changed dots), the weather tabs (Seasons only: Any, Clear, Cloudy, Overcast, Stormy; the segmented control's look with a changed dot), then the graph (moment names that zoom, *Whole day*, wheel zoom, pan, point drag, keys in a tooltip under it). The **Points** card: one compact row a point in view in fixed columns (changed dot, hour field, a 44 × 28 `ApexUi::ColorBar`, the moment, brightness %, ×; about 8 rows then it scrolls; "<n> more outside <moment>") and one last line (*Add a point*, *Put back the style* with a 4 s Yes / No); its ⋯ holds the copies and the put backs. Undo: one step a gesture, Ctrl+Z / Ctrl+Y. Pages, rows, strings and states: [sky-and-light.md](features/sky-and-light.md#menu). |
| World > Shadows (sun-dim) | "The sun's and moon's shadows; the same in every style". The Sun Shadows switch, cost and a ⋯ menu with *Put back Shadows* on the title line; off, "Off · the game's own shadows". Cards Reach and sharpness, Sun and moon, and Trees, plants and hair. See [sun-shadows.md](features/sun-shadows.md) |
| World > Window Sunlight (window-sun) | "The sun shines in through windows and glass doors". The switch and cost on the title line; under it one note at most, the first thing that keeps it from showing, with its fix (the game's Edge Smoothing, Lighting off, Lamp updates on Classic, no windows, night). Three cards, as Shadows (`RowCards`: the status under a title says what changed from the defaults): *By day* (Sunlight brightness, Sunlight length; Advanced: softness, reach, the game's window light, Walls block the sun), *At night* (Moonlight through windows, Lamp light outside) and *Light shafts and glow* (Light shafts, Soft glow, which the moon takes too; Advanced: the dust, which shows without shafts too, and the sway of the one, the width, stretch and warmth of the other, each greyed while its slider is at 0%; the dust's speed and fineness and the sway's speed while their amount is, and Sunlight length while Sunlight brightness is). A slider off its default shows it as a quiet tick, with "↺ Default" on hover. See [sun-rays.md](features/sun-rays.md) |
| World > Plants & Grass (sprout) | "Real 3D plants and grass that sway in the breeze". The switch and cost on the title line. Two cards (`GroupCards`, as Window Sunlight's): *Trees, bushes and flowers* (3D plants, Plant detail, Breeze; Advanced: Full detail distance, Leaf layers) and *Lawns* (3D grass, Grass height, Grass density; Advanced: Shade in the grass, Worn paths, Path recovery time). See [living-world.md](features/living-world.md) |
| World > Storms & Tornadoes (wind) | "Heavy rain with wind, puddles and a rare tornado". The switch on the title line; under it one note at most, the first thing that keeps it from showing (no Seasons, Plants & Grass off with *Turn on Plants & Grass*, 3D grass off). Four cards: *In a storm* (Storm wind, Real puddles, Flying leaves, Broken branches, Storm volume; Advanced: Branches stay), *Tornado* (Tornadoes, Chance of a tornado, Tornado wind, *Next tornado* with *Call a tornado* or *Cancel*; Advanced: size, speed, Flying debris, Siren before it lands, Days between tornadoes), *Damage* (Falling trees, Damaged houses, Debris on the ground, *Storm damage* with *Repair all*, greyed while nothing is damaged) and *Your Sims* (*Storm script* with *Add to the game*; the rows that need it greyed until it is there: Sims react to tornadoes, Lightning flickers the lights, Tornadoes cut the power, Cleanup crew price; Advanced: Clear air in rain, Camera shake) |
| World > Water & Snow (waves-horizontal) | "Pond lighting, water reflections and sidewalk snow". No switch of its own: while Lighting is off, one note under the title ("Lamp glow, Water reflections and Snow need Lighting", Turn on Lighting) and the cards greyed. Lamp glow, Water reflections (its own switch; "Needs Depth Blur or Ambient Occlusion" with Turn on Depth Blur; its pond reflections also follow Atmosphere > Water's *Reflection blur*, which scales the same ripple normals) and Snow. See [night-lighting](features/night-lighting/README.md) |
| Image > Color (palette) | The master switch, GPU cost, hold to compare and before / after are on the title line (`PageHeader`). **Adjust**: four cards, Basic, Tones, Color (Tint, Vibrance, then groups *Film tones* and *Color mixer*) and Detail (*Vignette size* only while *Vignette* is above 0%), each with its group switch in the header. **Filters**: a card "Filters" with "<n> of 24 on" (or "No filter is on") and the group's switch; each filter in use as a card with its switch, controls and Reset this filter; then the others as tiles by family (Film looks, Color and mood, Light and detail, Camera, Retro and style, Accessibility), where a click adds the filter, turning Color on too, and scrolls to its card. **LUTs**: one card with its switch, the File, Amount, *Open the LUTs folder* and About LUTs. While Color is off, a note "Color is off; your adjustments are kept" and "Turn on Color"; master off disables and visually turns off dependent switches without clearing saved group preferences. See [picture-filters.md](features/picture-filters.md) |
| Image > Shaders (swatch-book) | Page "Shaders", subtitle "ReShade looks and shaders on the game's picture", the Looks switch at the right of the title line (tooltip: the feature description; reports "Shaders turned on/off"); tabs **Look** and **Installed shaders** (`g_shadersTab`, `Looks::Tab`). **Look**: the look card (icon `wand-sparkles`; the title is the look's name, or "ReShade look" when none is chosen; subtitle "<n> shaders · ~<cost> ms", or "Off", "No look chosen", "This look can't be read"; a hold-to-compare eye "Hold to see the game without the look"; no switch of its own; rows *Look* (a dropdown opening leftwards, 420 units: search field, *Favorites*, *My looks*, *GShade*; 36-unit rows with a star (solid when starred), the name and a check on the chosen look; the player's own looks have a ⋯ menu with *Rename* (a name field in the row) and *Delete* (the look leaves the list with a grouped undo toast; the file reaches the Recycle Bin when the toast is gone); *New look*, *Import* and the Looks folder button last; *New look* opens a modal with a name, *Start from* (Start empty / Copy this look) and *Create*), *Strength*, *Interface without shaders* (on by default), Advanced *Order*, and while a LUT is also on an amber row "A LUT is on too" with *Turn off the LUT*), after an import a note card "Imported: <look>" with *Download <pack>* / *Download both* / *Download all* and *Not now*, then **Shaders in this look** (icon `sliders-horizontal`; "<on> of <total> on", an ellipsis menu with Put back the look as saved, Open the Shaders folder and Check again; one row per shader with a chevron, name and description (a pack's or the player's .fx names its source: "qUINT · qUINT_mxao.fx", "Your shaders · Mine.fx"; a shader that doubles an Apex effect that is on gets an amber line instead, with *Turn off Apex's*), a ⋯ menu (titled with its name: Put back the look's values, Remove from the look) and its switch, the drag grip on its left for the run order, opening to its parameters (as below). Remove takes the row away at once with a grouped undo toast ("<a> and <b> removed", "<n> shaders removed"); the shader leaves the file at the next save, and until then *Add shaders* lists it under "Removed from this look" with *Restore*. Everything changed here (switches, added, removed, order, values, quality settings) lives in Apex's settings until saved: the *Look* row then shows the changed dot, "Changed here, not saved in the look yet" and, on hover, Reset (= Put back the look as saved); picking another look or Import first asks "Save your changes to <look>?" (Discard them, Cancel, Save; a modal listing the changes). The list's footer has *Save to this look* (Primary, while something changed: a look of the Looks folder is written over; a GShade look is saved in the Looks folder under its name, as Apex writes nowhere else). A shader switched off is saved listed off (`ApexOff=`, ignored by ReShade, not in `Techniques=`). A shader's parameters: each with the control its .fx asks for, in its groups; a player's .fx adds Advanced *Quality settings (<n>)*, its preprocessor definitions; then the shader's ⋯ menu has the values reset; a shader that cannot run keeps its place in the list as a row with an amber alert icon in the grip's column, an amber line saying what is missing, the ⋯ menu in the other rows' column and *Download*, *Add .fx files…* or a spinner at the row's end, and *Download both* / *Download all* under the list when two packs or more are missing; *Add shaders* at the left and *Save* at the right end the card, *Save as a new look…* is in its ellipsis menu. *Add shaders* opens a modal (search, Kind, groups by source with collapsible headers, "Removed from this look" with *Restore*, then "Downloaded when you add one": a closed group per pack not on this PC, its shaders' *Add* downloading the pack, the group showing the progress; the list's height is what the screen leaves; footer: the online line, *Import .fx…* and *Done*; it stays open for several adds). **Download bar** (`Looks::PacksBar`, drawn by `MainWindow` at the bottom of any page, with its height kept free at the page's end and the undo toast above it, right edges aligned): "Downloading <i> of <n> · <pack>" with *Stop* and a progress line, then "<n> downloaded" (or "<i> of <n> downloaded" with the first failure in amber, *Try again*) and *OK*; it clears after 4 s only when nothing failed; its buttons wrap one per line when narrow. **Installed shaders**: **Installed packs** (icon `package`; "<n> built-in shaders · <n> packs · <size>", *Check again* in the header with its result under it; per pack its name, "<x> of <y> run here · <size>", ⋯ and a trash button), then **Your shaders** (`file-code`; the folder button; one row per .fx with what runs or what it needs, *Download* when a pack has the missing header, a trash button; *Import .fx…*). A trash button turns the row into "Remove <name>?" with what the look loses (amber), *Cancel* and a red *Remove* (closed while that pack downloads); the result is the card's quiet line, not the undo toast. Last, **Get more packs** (icon `download`; "<n> packs on ReShade's list", a "Search packs" field, per pack its name, "<author> · <n> shaders · <size>", a download icon button and ⋯ (Open on GitHub), "Waiting" / "Downloading <n>%" with a spinner while it downloads; left out of the menu search). Developer mode adds *Live counters* to the look card. On Home it is the Shaders tile (detail: the look's name and cost, "Off" while off). See [looks.md](features/looks.md) |
| Image > Banding Fix (checkerboard) | The Banding Fix card: first a before / after picture (drawn with the draw list, hidden in search: an 8-bit stepped ramp over the ramp as it leaves now, stepped while off or at 0%, grained while on, rounded from the continuous ramp with the High-precision scene) and a one-line caption of the state; while on, the in-card groups *Grain* (Strength) and *Precision* (High-precision scene, with a chip after its label, Active and its video memory, Starting or Unavailable, and the reason in a note); the development build adds the resolves under *Live counters*. See [banding-fix.md](features/banding-fix.md) |
| Image > Ambient Occlusion (contrast) | Scene AO card (groups *How the shade looks*: Strength, Reach, Keep lamp light; *Distance and quality*: Distance, Quality; *Map view*: Also in map view; then Advanced: Faster when far away, No flicker while zooming, Faster in open areas) and Sim occlusion card. Scene AO runs at full resolution. See [ambient-occlusion.md](features/ambient-occlusion.md), [sim-occlusion.md](features/sim-occlusion.md) |
| Image > Depth Blur (aperture) | Depth Blur card; mode-specific rows are drawn and searchable only in their mode. See [depth-blur.md](features/depth-blur.md) |
| Image > Edge Smoothing (spline) | FXAA / SMAA controls in two groups, *Method and quality* (Method, its Quality, FXAA Softness and Sensitivity) and *Edges and textures* (Edges from depth, Sharpen textures), and the game-MSAA notice. See [edge-smoothing.md](features/edge-smoothing.md) |
| Game > Performance (gauge) | "Fewer stutters while you play". First a status card, "Recommended" ("All options are on the recommended setting") or "Custom" ("<n> of <m> options are not as recommended") with *Use recommended*; then one card per kind of work: Camera and lighting, Files and objects, Textures and Sims, Memory, Game and scripts. The Lamp lighting card (Classic / Instant (GPU)) is on Lighting > Lamps & balance |
| Game > Lot Streaming (layers) | "How far lots show in full detail". One card with *Extended lot detail* (+ *Lot detail distance*), *Keep lot visibility stable* and *Pause lot streaming in map view*, each with the Experimental badge |
| Game > Display (monitor) | "Window mode, resolution and frame-rate limit"; one card: Window mode (segmented: Game setting / Window / Borderless / Fullscreen), Resolution (select: Game setting, then the monitor's sizes), Frame-rate limit (select: Off, 30 to 240 fps, the monitor's rate minus 3 "(variable refresh)", Custom; Custom adds a *Custom limit* slider, 20 to 500), In the background (Same limit, 10, 15, 30, 60 fps), Show FPS (switch: a small counter in the top-left corner), Measured (fps and frame-time variation, once the limiter has data); notes when the graphics card refused a mode and when Sims3SettingsSetter's borderless window or limiter is overridden. [Display](features/display.md) |
| Capture > Screenshots (camera), Video (video) | Two pages, "Pictures of the game with your effects" and "Record the game with your effects", one card each. The header ("Take a screenshot"; "Record a video", or "Recording") shows one status line ("Press <key> while you play", the size estimate for videos, "Last: <file>" with a **Show** link once something was saved this session; while recording "Recording m:ss · N MB" in red after a red dot) and one action (**Take one**, **Record** / **Stop**; under the text when narrow). Body, without group labels: Save to (Game / Apex / Other with the folder as its description and an Open the folder icon button; with Other, Folder with Change), Hide game UI, Game sound for videos, Look for screenshots only while a ReShade look is on (*Shaders in the picture*: On / Off / Both), Format PNG / JPG or video Quality Smaller / Balanced / Best / Custom, then Advanced (with a summary such as "100% size" or "MP4, H.264") with every other option, *Shaders in the video* (On / Off) included. While a video cannot start, Record is greyed out and the reason is the Video header's status line, in amber. No on/off switch. See [screenshots-and-video.md](features/screenshots-and-video.md) |
| Presets (bookmark) | A list (My presets, Apex presets) and the page of what is chosen in it: a preset, saving, sharing or importing ([Presets](#presets)) |
| Help > What's new (gift) | "What's new in 5.0" with a version picker, the featured card, the series' highlights as rows that open their setting, all of its lines folded; older series as pages of their own ([What's new](#whats-new)) |
| Help > Report a problem (bug) | "Show what went wrong, then send it". **What went wrong?**: one tile per symptom, *It flickers, stutters or jumps* (**Start recording**, then **Stop**), *A lamp or room is lit wrong* (**Save a snapshot**), *One object looks wrong* (**Point at an object**), each a still card with its button and the key beside it (in the button's tooltip where the keys do not all fit), in a row while every button fits under its words, else a list (there the buttons are one column at the right from 460 units); the current report with Send report or Save report, Open folder and Clear report; **Before you send** (Compare with the game, Include a screenshot, Record a video too, Detailed log); the saved reports. See [bug-reports.md](features/bug-reports.md) |
| Settings (settings) | Pages **Menu**, **Shortcuts**, **Compatibility**, **About** (below) |
| Developer (wrench) | Developer mode only: tabs Lighting, Performance, Captures, Visual effects, Translations, Tester. Tester holds the always-on parts players have no switch for (fixes, drag measures, caches) and the sub-parts of player options, all on by default; *Restore defaults* turns every one on. See [developer-mode.md](features/developer-mode.md) and [tester.md](features/dev-tools/tester.md) |

### Settings pages

| Page | Cards |
|---|---|
| Menu | "Language, size and what the menu shows". A card without a header: Language (select, 220 units), Text size (- / value / + / Reset; 80, 90, 100, 115, 130, 150, 175, 200%; the menu grows under the pointer, so until the pointer moves or the page is scrolled each click is another step the same way), Startup menu hint (`[ui] start_note`), Show the sidebar labels (off: the rail with icons alone, `[ui] sidebar_collapsed`). **Saving, reset and recovery**: Save now ("Changes also save by themselves after a second"), Enable developer mode, Reset all settings (inline confirmation and Undo; restores features, Picture and every `[ui]` preference; captures, reports and presets stay), Restart Apex ([Graphics recovery](#graphics-recovery)) |
| Shortcuts | "The keys Apex Radiance listens to". **Main shortcuts**: Key set (Letters / Numbers / F keys / Custom, 180 units), Open the menu, Compare with the game, Refresh lights, Take a screenshot, Record a video (`[capture.video] record_key`, not in the key sets), Shaders on or off (`looks_key`), The other app's key (`[capture.video] external_key`, the only key that may use Win, e.g. Win+Alt+R), note "F10 always hides the game interface"; the capture options themselves are on Capture. **Presets**, only while a preset has a shortcut: each one and its key. **Report a problem**: Record a problem, Point at an object, Save a snapshot, and Frame Capture in developer mode. **While Apex is open**: Search the settings, Peek at the game behind the menu, Compare the picture without its filters |
| Compatibility | "What runs beside Apex Radiance on this PC". One row per program: Apex Radiance (Running / Starting… / Off (old combined build found)); Game (its version); Platform (Windows, Steam Deck (Proton), Linux (Proton), macOS (Wine) or Wine); Sims3SettingsSetter Installed / Not installed and DXVK Installed / Not in use (WineD3D) (under Wine without DXVK) / Not installed, each only while it is not listed under *Recommended*; Sims 3 Modernization Installed and Sims 3 Performance Patch Installed / Settings to change / Restart the game to apply, each only when loaded (see **Other performance mods** below); RTX Remix bridge Installed (only under the bridge); on a Steam Deck, a *Steam Deck* row with **Load Performance**, which loads the Performance preset without its lighting part; *Recommended* group while one is missing or the Sims 3 Performance Patch settings should change; an *Optional* group with the RTX Remix bridge (what it does and Download) while DXVK runs inside the game; on Windows, a folded *RTX Remix bridge: how to install* (the steps, the EA app step only under `TS3.exe`, Download and Open Game\Bin) or, once installed, *RTX Remix bridge: how to remove* (removal and where its logs are); Details (the raw S3SS summary and the settings migration note) |
| About | "Who made it, and with what". The logo, "Apex Radiance", "for The Sims 3" and the version; a **Credits** card ([Credits](#credits-settings--about)) with the folded *Third-party licenses* |

There is no per-page or per-card reset, except Atmosphere's *Put back <Page>* (in each drill-in page's ⋯ menu), Shadows'
*Put back Shadows*, Performance's *Use recommended* and the changes bar's *Undo changes* (a style's unsaved edits). Each
row with a default shows a changed dot and, on hover, its own Reset button; Settings > Menu has the whole-mod reset.

## Widgets and conventions

Every card is `PushID(<name>)` + `BeginCard("##Card")` ... `EndCard()` + `PopID()`. Every setting is a row drawn by
`SwitchRow`, `Slider`, `SliderPercent`, `SegmentedRow` or `SelectRow` whose label is its stable id (unique within its
card, with a `##` suffix when two labels read the same, such as `Brightness##Walls`). Search, changed markers and undo
reports hang off these rows. Each page part's content is its own function in `apex_gui.cpp` (`LampsTabContent`,
`GroundTabContent`, `PictureHeaderCard`, `PictureRows(tab)`, `DepthBlurContent`, `AntiAliasingContent`,
`PerformanceCard`, `MenuTab`, `ShortcutsTab`...), so pages and search results draw the same code. Feature code draws
its own card bodies (`RenderCustomUI`, `Picture::RenderUI(tab)`, the Night Lighting functions in
`patches/night_lighting.h`) and Developer sections.

Rules:

- Main controls visible; tuning in a collapsed **Advanced**; developer tools only on the Developer page.
- Feature switches are inert while features start ("Starting…") or on an unsupported game ("Not available on ...");
  `GetLastError()` shows as an error note; a feature's controls stay visible, greyed, while it is off.
- The feature description, ending with "Credits: @loinyx", is the hover tooltip of the card title and the card or
  page switch; there are no other visible credit lines.
- Defaults passed to rows come from the code's real defaults (registered setting defaults, `PictureParams{}`, the
  features' `Params{}`, `ApexPatch::IsEnabledByDefault()`), never guessed.
- After adding any option, review the whole menu's organization and give it the standard pass below.

### Keeping the design

A new page or row is copied from the model page, `Model()` in `tools/menu_check/model.cpp`: a feature's page as it should
be written, compiled and checked with the menu. The [apex-menu](../.agents/skills/apex-menu/SKILL.md) skill has the steps
from a feature to a finished page. Two tools keep the menu to the tokens and parts below, and both run on every pull
request that touches it:

- `tools/menu_audit.pl` reads the code. Pages use the parts of `ui/widgets.h` and the colors of `VioletTheme`; what still
  draws by hand is counted per file, and the counts only go down. A feature is in every place that lists features, a page
  has one name and one icon in each, a setting is saved, put back, undone and in the presets as its row says, and a text
  is in every language.
- [`tools/menu_check`](../tools/menu_check/README.md) draws the real menu, every page in nine combinations of theme,
  language, text size, height and switches, and what opens after a click (`states/`), and measures it against the scales
  below (`rules.py`). What breaks a rule on purpose is in `accepted.txt` with its reason.

### Design tokens

All sizes are reference units at 1080p and text size 100%, multiplied by `ApexUi::Unit()` (= `style.FontScaleMain`;
the overlay scales the style by `0.9 * pow(h / 1080, 0.8)` and the text size). Never write a pixel size without `* u`,
and never a colour that is not a token (`VioletTheme::k*`).

**One theme with the launcher.** The menu's colours are Apex Launcher's, dark or light: the launcher writes them to
`[ui]` when it starts, when its theme or mode changes and before Play. `ReadThemeColours` hands every `theme*` key to
`VioletTheme::OfferColours`, at the game's start and whenever the file changes while the game runs (looked at once a
second), and `VioletTheme::TakeColours` applies them before the next frame. The set is taken whole or not at all: with a
key missing or malformed the menu keeps its built-in dark colours (Amethyst), with the accents an older launcher wrote
under the former keys (`theme_accent`, `theme_accent_light`, `theme_segment_on`, `theme_accent_dark`,
`theme_gradient_from`, `theme_gradient_to`, `theme_ink`). `theme_ui_mode` is `dark` or `light` (`VioletTheme::g_light`).

| Token | `[ui]` key | Built-in | Use |
|---|---|---|---|
| `kWindowBg` | `theme_ui_content` | #090909 | The page |
| `kSidebarBg` | `theme_ui_pane` | #040404 | The rail |
| `kCardBg`, `kCardBorder` | `theme_ui_card`, `theme_ui_card_border` | #111111, #1F1F1F | Cards and tiles; hairlines |
| `kPopupBg` | `theme_ui_raised` | #1B1B1B | Popups, dialogs, toasts |
| `kHoverBg`, `kSelectedBg` | `theme_ui_hover`, `theme_ui_selected` | #161616, #232323 | Under the pointer; the open place, a chosen segment |
| `kFieldBg` | `theme_ui_pill` | #1D1D1D | Fields, buttons, pills, icon tiles at rest |
| `kInputBorder`, `kInputBorderHover` | `theme_ui_input_border`, `theme_ui_input_border_hover` | #2E2E2E, #484848 | Control outlines; the first is also the track of a switch that is off |
| `kText`, `kTextSoft`, `kTextMuted`, `kTextFaint` | `theme_ui_text`, `theme_ui_soft_text`, `theme_ui_muted`, `theme_ui_icon_muted` | #FFFFFF, #C1C1C1, #959595, #4D4D4D | Words and icons, from names to marks |
| `kAccent`, `kOnAccent`, `kAccentText`, `kAccentSoft`, `kAccentLine` | `theme_ui_accent`, `theme_ui_on_accent`, `theme_ui_accent_text`, `theme_ui_accent_soft`, `theme_ui_accent_line` | #BA92FE, #140D20, #CFB7FD, #25202E, #584576 | A fill that is on and its ink; accent words and icons; the page's icon tile; accent outlines |
| `kGradientFrom`, `kGradientTo`, `kOnGradient` | `theme_ui_gradient_from`, `theme_ui_gradient_to`, `theme_ui_ink` | #9152E3, #6343EE, #FFFFFF | The primary button, left to right, and its ink; a step lighter under the pointer, darker while held |
| `kError`, `kWarning`, `kSuccess` | `theme_ui_error`, `theme_ui_warning`, `theme_ui_success` | #F97676, #EFB656, #5BD295 | States |

| Token | Value |
|---|---|
| Disabled | Style alpha 0.78 on the whole row in the dark, 0.86 in the light: muted text stays near 4:1. `BeginGreyed` with the reason, or `BeginNeeds` with the name of what is off; the reason replaces the control's own tooltip and shows anywhere on its row |
| Focus ring | ImGui's nav cursor in the accent text colour, 2 px, rounded like the frame; custom widgets use `InvisibleButton` with `ImGuiButtonFlags_EnableNav` and repaint the cursor above their fills |
| Corners (the launcher's scale) | Tag 6, control 8, tile 10, card 12, panel and dialog 16 (`kRadius*`) |
| Motion | Fast 0.12 s (hover), base 0.20 s (selection, a switch), slow 0.32 s (`kMotion*`); a page slides 24 units in 0.22 s. With Windows' animations off (`ReduceMotion()`) everything stands at its end |
| Control heights | 30 (`kControlCompact`) for fields, segments and buttons in cards, dialogs and bars; 36 (`kControlPrimary`, `kHeaderButton`) for everything on a page's title line; 32 for the top bar's controls and the sections and tabs over a page; 36 for a line of a menu, a picker or the places column (`kMenuRow`); 24 the least a target may be |
| Button geometry | Icon 16 (`kControlIcon`), icon-text gap 6, padding 10 (primary 14); checkboxes 20 |
| Spacing (`kSpace1..5`) | 4 / 8 / 12 / 16 / 24. A name and the line under it are `kLineGap` 2 apart, tiles and two controls side by side 12 and 8. Rows, notes and cards are `kRowGap` 16 apart, the objects of a list 24, with their hairline in the middle. A group label or "Advanced" starts `kGroupGap` 32 below whatever is over it, and a group label sits 12 over its first row; an open Advanced starts its contents 16 under its row. `Gap(units)` leaves exactly that much between two items |
| Hairlines | `kCardBorder` on cards, `kInputBorder` on popups and dialogs, whose ground is lighter. Under a card's header, from edge to edge; over Advanced; between the objects of a list (`ListLinesScope`, `NavRow`). Two settings have none between them: the row under the pointer lifts a little over its whole width instead |
| Window and cards | Window rounding 16; item spacing 12 x 5; card padding 16 on all four sides, 16 between cards; popups 12, fields 8; scrollbar 8; the dim behind a dialog 0.55 dark, 0.28 light |
| Words' column | In a page's title, a card's header and a card's rows the words start 64 units (`kPageMark`) from the card's edge: 16, an icon tile of 36, 12. The icon alone (18) stands in the middle of the tile's place |
| Typography | Segoe UI 15, Segoe UI Semibold for titles (Bold where it is missing); under Wine and Proton without them, Noto Sans, DejaVu or Liberation from the system. Display 1.73x (the style and preset in use, About), page title 1.5x, card title and gallery heading 1.13x, body 1x, group label 1x in the title weight, small 0.87x (descriptions, values, end labels, pills and chips, muted: `kSmallScale`), micro 0.82x (the rail's names and version) |
| Icons | Solid drawings ([Icons](#icons)): `kIconSmall` 14 (notes, chevrons, pills), 16 in a button, `kIconMedium` 18 (rows, places, tiles, icon buttons), `kIconRail` 20 (workspaces), `kIconPage` 22 in the page's 44-unit accent tile (`kPageTile`). An icon tile in a card is 36 (`kRowIconBox`) with 8-unit corners |
| Fills under the pointer | `HoverFill` for navigation (rail, places, menus, pickers), a lift of 3.5% (`kHoverAlpha`) for a card's rows, an accent outline for a tile |
| Chips | 0.87x text, 6 side padding, 14% fill: muted for GPU cost ("~0.4 ms", tooltip "Measured cost on your GPU per frame"), amber for "Reload save" |
| Changed dot | 3 radius, accent, 6 after the label (after the badge when there is one); then the hover Reset, then the info icon, so the dot never moves |
| Control rows | Sliders and segmented rows put the control on the right of the label in a column of 42% of the row (180 to 280 units), the slider value right of its track in a column at least as wide as "100%" (so every track of a card ends at the same place), when at least 160 units stay for the text; otherwise the control goes under the label, the slider's track 12 below the text in a 24-unit target and its end labels 3 under the grab. Measure the label/description block before vertical centring; the controls of a control row move below the text, 8 under it, when fewer than 120 units remain for it or its description would take more than four lines; controls wider than the shared column too, when the row has a description. Optional measured control height for small chips |
| Wrapping | A word is never cut in the middle, and a number never parts from its unit or its other digits. A text of two to four lines ends evenly (`EvenWrap`), and a separator (a middle dot, a dash) ends the line before it rather than start the next. A page title too narrow for its longest word gets smaller, down to a card title's size (`PageTitleScale`) |

**One icon column.** A row's icon comes from `ui/row_icons.h` (the row's English label to its icon) and stands in one
column under the card header's icon, so every row's words start under the header's words. `CardDivider` opens the column
under a header with an icon; a card without a header opens it with `OpenIconColumn()`. Under 440 units of card width
there is no column. A name of the player's (a preset, a file) never takes a setting's icon (`SetNextRowUntranslated`).
A new row needs its line in that table.

### Components (`ApexUi`, `ui/widgets.h`)

- `PageTitle(title, subtitle)`; `TabBar(id, &tab, labels, n, icons)`: underline tabs (selected = white text and a 2-unit
  accent underline; wraps when narrow).
- `BeginCard` / `EndCard` (always call EndCard); `CardHeader(icon, title, subtitle, tooltip, toggle, toggleEnabled,
  extra, chip)` with `HeaderExtra` for an icon toggle or a hold button (`holdIcon`, `holdTooltip`, `held`);
  `CardDivider()`. `CardStatusHeader(icon, title, status, statusRgb, dot, link, action, actionIcon, kind, enabled, chip,
  chipTip)` (Capture, Performance, Report a problem, What's new): one status line (optional dot, optional text link,
  optional chip after the title) and one compact button, which moves under the text below a 160-unit text column;
  returns 1 for the button, 2 for the link.
- `ConfirmRow(question, detail, action, icon, warn)`: a question in a row's place: 0 while open, 1 for Cancel, 2 for the
  action. It scrolls itself into view, and in the search results it stays until other words are
  typed (`SetNextRowQuestion`, for a question drawn as another row). `LinkRow(icon, text)`: a link as a line of a card, its icon in the icon column
  and a small mark after the words.
- Rows: `SwitchRow(label, v, description, default)`; `Slider(label, v, min, max, SliderOptions)` (format, scale, offset,
  a translated `unit` as "{} ms", fixed value text, end labels, colour swatch, `defaultValue`; the track is filled with the
  accent from its left end to the grab, from zero on a range that crosses it, and the grab is always the accent; gradient track `trackFrom`/`trackTo` or hue circle
  `hueTrack`; inside a `MarkDefaultsScope` every slider moved off its default gets a quiet grey tick at it, Atmosphere's
  style ticks); `SliderPercent` (an optional value text replaces the number: Atmosphere's "Mixed"); `SegmentedRow(...)`
  (choices that do not fit the control column, and four or more text choices, become a dropdown unless
  `SetNextRowSegments()` keeps them as segments under the label, each as wide as its words); `SelectRow(label,
  description, id, current, labels, count, width, defaultIndex)` (compact chevron inside the field; in the shared
  control column, under its label when the row is too narrow for it); `BeginControlRow(label, description,
  controlsWidth, icon, controlHeight)` / `EndControlRow()` (returns false when search hides it: draw nothing and skip
  `EndControlRow`); `OverviewRow(...)` (Color's group switches in the search results). Descriptions are always visible.
  `SliderCommitted()` = released after an edit or its Reset; `SliderWasReset()` = the last `Slider` changed through its
  hover Reset. `SetNextRowBadge(text, tooltip, rgb)` puts a chip (amber by default) after the next label, also on
  control rows; `SetNextRowChangedDot(tooltip)` the changed dot without Reset; `SetNextRowUntranslated()` for user data;
  `SetNextRowWarning()` draws the next row's description in amber (Shaders: a doubled effect, a missing shader, a LUT on
  too). `SetNewRows(labels)` gives the rows with those English labels a "New" chip (What's new); `FocusRow(label)`
  scrolls that row into view and pulses it twice; collapsed Advanced sections and card groups open while it is looked
  for, and only the ones around the row stay open. `FocusCustomRow(label, topLeft, bottom)`, right after a row drawn
  without the row widgets (a list row), lets `FocusRow` find and pulse it the same way. `BeginInsetPanel(id)` ...
  `ImGui::EndChild()` (always, whatever it returned): a rounded block set into the card (an open shader's values),
  window background, hairline border, as tall as its contents. `SetNextRowAction(icon, tooltip)` gives the next
  `SegmentedRow` a one-frame square icon button right of its choices (also beside the first line of a vertical list);
  `RowActionClicked()` reads it. `SetNextRowDefault(changed)` gives the next control row the changed dot and the hover
  Reset; `ControlRowReset()` (between Begin and End) says it was clicked. `ColorRow(label, description, rgba, comps,
  def)`: a control row with a colour swatch and its 0..255 values (widest values measured, so the width stays); the
  swatch opens `ColorField`'s popover with Hue, Strength and Brightness (Opacity too for 4 components), and under Exact
  the hex and the 0..255 values (Shaders: a .fx colour). `ColorField(label, description,
  value, ColorFieldSpec)` (**Color field**, every Atmosphere colour row): the swatch alone (44 × 30, r8; HDR values show
  their hue at full brightness; `ColorBar(label, size, value, spec)` is the same swatch and popover at any size, its
  corners at most half its height, for a list), tooltip "Pick a color"; it opens a 280-unit popover (at most the menu's
  width) under the swatch, right edges lined up, flipped above it when it would cross the page's bottom, kept inside the
  menu window. Inside: the row's label as title (card-title type) and the chosen idea's name on its right; up to 7 idea
  chips (30 × 30, r8), the style's colour first with an amber tick under it, the selected one ringed in the light
  accent; then strips of one look: 16 high, round ends, the colour at each point (Hue and Strength at full brightness,
  so a dark style's hues stay readable); a white ring grab that grows with an accent halo while dragged; the style's
  value as an amber tick under the strip; the value in muted small type, light accent while dragged. The strips are Hue,
  Strength and, where the row owns its brightness (`ColorKind::Surface`), Brightness (luma over the style's, 0–400 %).
  `Held` rows (Sun and Shaded side color) and `Light` rows (a lamp's Color) show a muted line naming the slider that
  owns the brightness instead; `Tint` (Light tint) greys Strength past its ×2 cap (the grab stops there) with the note
  "The grey end is more color than light can take". Under a hairline, the **Exact** disclosure (closed: the hex and, on
  Surface rows, the brightness as a summary) puts a hex field with a chip of the colour (and Brightness on Surface rows)
  in the strips' place. `ColorKind::Exact` (Point color) shows R, G and B strips (0..the curve's scale), a typed
  **Exact** row of the three values and no ideas. With no style colour (`style` null, a curve the menu cannot read)
  there is no style chip, no amber tick and no Brightness %. Strips, chips and the Exact row take the nav focus (arrows
  / D-pad move a focused strip 1 %, Shift 10 %); Esc or a click outside closes it (Esc does not undo). No animation, so
  nothing moves under reduced motion. The arithmetic is `ui/color_math.h` (checked by tools/sky_light_test). A
  shader file's own colors keep `ColorRow`, which opens the same popover.
- `Segmented(id, current, labels, count, tooltips, compact, icons)`: shared width (a vertical list when they do not
  fit); `current = -1` = none selected. The chosen option is the selected fill (the card's own in the light) with an
  outline.
- `BeginDropdown(id, preview, width)`: SelectRow's closed dropdown on its own, for lists built by hand (Shortcuts' Key
  set, the generic setting combos): the preview cut with "…" before the chevron; ImGui's own arrow is never used.
  `DropdownItem(shown, selected)` is one line of an open list, its words right under the closed field's: the chosen one
  on the selected fill with an accent check, its name in the same ink as the others. Every
  dropdown-like button (the Look and Style pickers, What's new's version picker) draws the same chevron: 12 units (9
  from the right edge after a text preview), muted, accent while hovered or open.
- `BulletLine(text, translate)`: one line of a list, a small muted dot centred on the first line (credits, the game's
  Edge Smoothing notice, a look's unsaved changes); ImGui's bullet is never used.
- `NumberedSteps(steps, count)`: steps as numbered bubbles joined by a thin line (RTX Remix bridge: how to install); a
  translated step's own "1. " is dropped.
- Icon-only buttons: `IconTextButton("##id", icon, tooltip)` puts the icon in the middle with no text gap (Text size's
  minus and plus).
- `Advanced` is always a card's last row.
- `BeginAdvanced(id, label, summary)` / `EndAdvanced`: hairline (none right after `CardDivider`), muted chevron and
  "Advanced", collapsed by default, `kGroupGap` under a row; the open contents keep the card's columns; without an
  indent; an optional `summary` (already translated) follows the label, muted ("Advanced  ·  MP4, H.264" on Capture),
  cut with "…" when it does not fit (whole on hover or focus); `summaryChanged` draws it in the light accent
  (Atmosphere's "Changed · <rows>"). `AdvancedNode` stays for the frame profiler.
- `GalleryHeading(icon, text, state)`: a heading for what lies outside a card (tiles, a group of cards): the icon and
  words level with a card's own, an optional muted state, and a hairline to the edge. A heading always has an icon. The
  first one under a page's title stands 24 below it.
- `CardGroup(text)`: a label in the title weight (body size, wrapped) that opens a group of rows inside a card (Depth
  Blur: What stays sharp, How the blur looks, Map view). `CardGroupToggle(id, text, openByDefault)`: the same label with
  a small chevron after it (light accent on hover or focus, a 24-unit target) that collapses its group (Shaders: a .fx's
  `ui_category`); in the search results it draws nothing and the group's rows are searched.
- `IconNote(icon, text, rgb)`: info (Info, muted), warning (TriangleAlert, amber), error (TriangleAlert, red), in a 10%
  tinted box. Its icon and words stand in the columns of what it is in (`ColumnsOfNote`): a card's rows, or the page's
  title and cards for a box on the page; in a dialog they stay close together.
- Buttons: `IconTextButton(label, icon, tooltip, ButtonKind)`, `TextButton(label, tooltip, kind, minWidth)`;
  `ButtonKind::Secondary` (neutral, accent border on hover), `Accent` (the same with a light accent label: the featured
  card's *Open* in What's new), `Primary` (the theme's gradient; a light theme with a pale one, graphite, has its accent
  instead) and `Danger` (solid red, trash icon: the confirming Delete or Remove of something that has no Undo, as a
  preset or a shader pack). A disabled button of any kind is an outline with muted words. Inline confirmations put
  Cancel first and the committing action last (Reset all settings, a preset's Delete and Update, a pack's Remove); a
  confirming button that appears where the arming one was ignores clicks for a double-click time. `ControlSizeScope`
  sets compact or primary frame padding for a group and restores it before `EndPopup`. `ButtonWidth` for control rows.
  "Don't show again" stays a text link.
- `IconButton`, `Pill`, `Chip`, `ToggleSwitch`, `Tooltip`, `MutedText` (keeps a note's spacing), `Gap`. `NoteAction(...,
  busy)` turns its icon into a spinner while work runs; its button is Secondary, so the page's own action keeps the
  accent. `HoverOrFocus()`: hovered, or focused with the focus ring shown; a cut text shows whole then too.
  `ReduceMotion()`: the system's "Show animations in Windows" is off, so pulses stand still, switches jump, spinners
  stop and the menu shows at once.
- Pickers (a dropdown of named files: Shaders' Look, Atmosphere's Style): `BeginPickerField(id, current, width, lead)`
  (the closed field, an optional warning icon before the name; the list opens leftwards from its right edge, 420 units
  at most; between `BeginPickerRows` and `EndPickerRows` only the rows scroll, so the search over them and the buttons
  under them, up to `EndPicker`, always show), `PickerGroup`, `PickerEmpty`, `PickerRow` (36 units, the chosen one with the accent veil and a check, an
  optional lead button and ⋯ menu), `PickerRenameRow` (Cancel / Rename, Esc cancels; why a name cannot be used, under
  the field), `SaveChangesFooter` (the "Save your changes to …?" dialog: Discard them left, Cancel and the save right)
  and `SameLineIfFits` (a wrapping button pair).
- `NavRow(id, icon, name, line, changed, link, tooltip, changedTip, changedLine, end)`: a list row (Atmosphere, What's
  new, the search's pages): icon, name, one muted line and `end` (a chevron), hover fill into the row gap, the whole row
  a button; with `changed` the name gets the changed dot (tooltip "Changed from the style") and the line reads "Changed
  · <what>" with *Changed* in the light accent; the line takes two lines before it is cut, and then shows in full as a
  tooltip, else `tooltip`; `FocusRow` pulses it. `link` false: the same row with nothing to open (no chevron, no hover
  fill, no hand cursor, no tooltip, not focusable).
- `BreadcrumbHeader(parents, count, page, subtitle, extra)`: a drill-in page's title line: a 44-unit soft square back
  button in the place of the page's icon tile (arrow-left, a quiet fill and outline at rest, the accent on hover, tooltip
  "Back to <direct parent> (Esc)"; "Back" without parents), then the page's name in bold at the words' column
  (cut with "…", whole on hover); no parent links. Without parents (`count` 0: the places column shows them) there is no
  back button. The subtitle, the page's one explanatory sentence, starts under the name; `extra` puts hold to compare on
  the right as on `PageHeader` (24-unit buttons centred on the title line). Returns `count - 1` when the back button is
  clicked, else -1. `PageHeader`'s `HeaderExtra` also takes `titleBadge` (a chip after a one-line title) and
  `holdEnabled` (greys hold alone).
- `SetNextRowInfo(effect, key, styleScale)`: the next control row gets a small info icon (24-unit target) after its
  label and changed dot (shown while the row is hovered or the icon focused); its tooltip, under the label, gives the
  effect and, in small muted text, the setting's key; search also matches the key. `styleScale` adds the muted line
  "100% is the style as it came" (Atmosphere's percent rows).
- Search filter `BeginFilter` / `SetFilterCrumb` / `EndFilter` (returns the clicked crumb and the row's English label,
  which the menu scrolls to and pulses with `FocusRow`) / `FilterActive`; change reports `ReportChange`,
  `SetChangeReporting`, `TakeChange`; drag fade `SliderDragging`, `SetKeepActiveSliderOpaque`.
- Shell: `RailItem` (a workspace: icon over name), `PlaceRow(PlaceItem, width)` (a row of the places column: a section or,
  indented on a hairline, a part; badge, "New", "Off", changed dot with its tooltip), `SectionBar(id, current, items, n,
  width)`.
- Tiles, all 12 apart (`TileColumns(minUnits, max, &width)` says how many fit; `ChoiceTileFits(options, width)` whether
  a tile's words do, so a gallery whose words would be cut has one column): `FeatureTile` (Home, from 290 units: a page
  with its state and switch, 64 high, or 76 for all the tiles of a group in which one needs two lines, `kTileTallH`;
  without a page to open the whole tile is its switch, as *Effects*, whose "9 of 10 on" counts only what it switches),
  `ChoiceTile(id, ChoiceTileOptions, width)` (one of a gallery: icon or the caller's own drawing, name, line, chip, a
  check while chosen, ⋯ under the pointer; a name without room is cut before its number, `FitNameEnd`: "Ethereal G… 7";
  dashed for adding one; `bare` for a tile the caller draws), `ProfileChoiceRow` (a choice as a row), `DayRing` (a ring
  of a day's colours). A tile carries no picture and no strip of colours, only an icon, a dial or a ring.
- Cards outside a card's flow: `CardGap()` is the space between two surfaces, for what is not a `BeginCard`.
- `FactRow(icon, name, line)`: a fact in a card, nothing to press (Presets: What goes in the file). `RowValue(text, icon,
  rgb)`: a value to read in a control row, beside the name, or right under it as a description where it does not fit.
- `SetPageIcon(icon)` gives the next page title its tile; `SetNextRowIconColor(rgb)` tints the next row's icon (Color's
  mixer; darkened in the light until it reads), `SetNextRowMinHeight(pixels)`.
- Motion: `Fade(key, on, seconds)`, `Smooth(t)`; `StartPageMotion(dir)` with `PageMotionScope` slides a page in.

## Menu behaviour

State lives in `apex_gui.cpp` statics on the render thread unless a `[ui]` key is named; `[ui]` keys go through
`ApexConfig::GetUi` / `SetUi` and are saved a second later. Feature changes go through the features' own paths, so
autosave works as usual.

- **Search:** top-bar field "Search settings and pages" ("Search" where that does not fit; Ctrl+F hint; Esc or x
  clears). The search key focuses it while the menu has keyboard focus; Enter or Down in the field takes the keyboard to
  the first result. First come the pages and parts whose name matches (`PageMatches`), each a row that opens it; then
  the settings. Every word of the query (case-insensitive) must appear in a row's label or description, in English or
  the shown language. Results are the live controls, each under a breadcrumb link ("Lighting › Outside › Walls", the
  card's group included; too long for the line it loses its first places) that starts at the words' column; the open
  workspace's column stays beside them; the breadcrumb of a row that is greyed ends with "· Off" and its tooltip says
  where to turn it on; card headers with a switch become searchable switch rows; collapsed Advanced content is searched;
  feature bodies are searched while the feature is off. A result's breadcrumb opens its page with the row (or the
  header, for a card's or a page's switch) scrolled to and pulsed, its collapsed Advanced, groups and shader opened when the row is inside one. Searched, in order
  (`SearchParts`): Presets, the four Lighting parts (with their Sims cards), the Atmosphere hub (its switch row first,
  then the Style row), then each Atmosphere page: Overall look, Sun, Sky & clouds, Weather (Weather chances only with
  Seasons), Fog, Water, Night (Moonlight and Night color included) and Lamps; Shadows; every row, Advanced included, the
  conditional ones too (card headers, state lines, links and footers draw nothing in search); Window Sunlight; Plants & Grass; Storms & Tornadoes; Water & Snow; Color ›
  Adjust (the group switches, then Basic, Tones, Color, Detail), Filters and LUTs; Shaders › Look (the look card's
  header is the searchable Shaders switch, "ReShade looks and shaders on the game's picture", so "reshade" finds it;
  shader names and their sliders are searched too) and Installed shaders; Ambient Occlusion; Depth Blur; Edge Smoothing;
  Banding Fix; Display; Performance; Lot Streaming; Capture › Screenshots and Video; Settings › Menu, Shortcuts and
  Compatibility; Report a problem. Found by name only: Home, What's new, About, Developer and the Hour & weather studio.
- **Changed markers and per-setting Reset:** a dot after the label while the value differs from its default ("Changed
  from the default"); hovering shows a Reset button that restores that one setting through the row's normal change path.
  Sliders compare with a tolerance of 1/10000 of their range. Reset buttons are not keyboard stops: a row with the
  keyboard focus shows its Reset, and Delete resets it.
- **Esc during a drag** of a slider, a number, a color strip, a point of the hour graph or a shader's row puts back what
  was there when it was pressed: nothing is reported and no undo step stays (`ApexUi::DragCalledOff()` for a row that
  shows one value for several). The menu never closes and no page is left while the mouse button is held.
- **Undo toast:** at the first click or Space / Enter of an interaction, the menu takes
  `ApexConfig::CaptureFeatureState`. Rows, header and Home switches, Reset and "Turn on" buttons report "<Label> turned
  on/off", "<Label> changed" or "<Label> reset" (sliders once, on release; steps with the arrow keys on one slider, or
  the keys typed into one number, are one change, with one Undo). The last report becomes a toast (corners 8, a control's) centred at the page's
  bottom with Undo, for 10 s (paused while hovered or focused; another page or part, or Turn off Apex, drops it).
  Atmosphere's own changes show for 5 s and undo through its history; a notice with nothing to undo shows for 4 s. Undo
  applies only sections that differ through `ApexConfig::ApplyFeatureState`. Only the last change is undoable, except a
  group: `ReportChange(text, group)` while the toast of that group shows keeps its Undo (the state before the group's
  first change), replaces its text and restarts its 6 s (Shaders: removed shaders, deleted looks); `ChangeGroupOpen`
  says whether that toast still shows. What Undo does not take back (a file renamed, exported or saved) is only told
  (`ReportNotice`): a notice stands above an open toast, never in its place, and a save that leaves an open Undo nothing
  to undo closes it first (`WithdrawChange`). What a click changes outside the features (the Key set, Display, the
  screenshot folder and *Hide game UI*, *Include a screenshot*, *Detailed log*, Reset all settings) is kept beside the
  toast (`OwnState`, before and after), and Undo puts back only the values that click changed. Language, text size, one
  shortcut, the rail and the Developer page do not report.
- **Peek:** holding the peek key (default Alt, `[ui] peek_key`) while the pointer is over the menu hides it (opacity
  eased to 0 over about 0.1 s; at once under reduced motion) and makes it inert; the window stays under the pointer, so
  releasing the key brings it back. The top bar's eye-off button does the same while pressed. Not while typing or
  dragging. While a slider is dragged the window fades to 0.35 and the active row stays opaque.
- **Hold to compare (Color):** the eye button on the Color page's title line, or holding the picture-compare key
  (default `B`, `[ui] picture_compare_key`) over the menu, calls `Picture::HoldBypass()` and `Looks::HoldBypass()`;
  Picture and the ReShade look are skipped for 0.15 s after the last call and return by themselves. The ReShade look
  card has its own eye that skips only the look.
- **Hover key capture:** while the pointer is over the menu but the keyboard is not captured, `GuiClient::CaptureKey`
  claims the peek and picture-compare keys (not while typing); the overlay eats their key-down, key-up and character.
  Alt+Tab is handled by Windows first.
- **GPU cost chips:** from `Picture::GpuMs()` and `ApexPatch::GpuCostMs()`; hidden while off, blocked or not yet
  measured.
- **"Reload save" badge:** "Light stairs, railings, columns" (Lighting > Game fixes) shows an amber chip, tooltip "This
  change shows after you load a save again"; every other Lighting option applies live.
- **Inline dependencies:** a row or card that needs another option shows an info note and a primary button that turns
  it on (and can be undone): "Turn on Lighting" (Water & Snow), "Turn on Depth Blur"
  (Water reflections), "Turn it on" / "Turn both on" (Lighting > Game fixes > Objects, Snow). The game's own
  anti-aliasing is a game option and stays a plain note.
- **Keyboard:** `ImGuiConfigFlags_NavEnableKeyboard`; arrows and Tab move, Space / Enter toggle and press. Up and Down
  stay in the area they are in (the rail, the column beside it, the page with its bar); Right goes from the rail to the
  column and into the page, Left back to the open row. They pass over what stands inside a row (its info mark, a star, a
  ⋯): Tab, Left and Right reach those. When the focused control goes away (a deleted row, an answered question, another
  page) the next one at its place takes the focus, on another page the first in view (`g_nav`); a question opens on its
  safe answer. In a list with a search field Enter chooses the first result. A tooltip of a focused control opens by it,
  not at the parked pointer. A focused slider steps with Left / Right (ten steps with Shift) and Home puts its default
  back. Esc (menu focused, no field active, no key being recorded) closes, in this order, an open popup, the search, an
  open question (Presets, Reset all settings) and a drill-in page (one level up; Backspace and the mouse's back button
  too), then the menu. A question ends when its page is left or the menu closes.
- **Double clicks:** the second click of a double click reaches only the control the first one was on, never what has
  come under the pointer since.

## Shortcuts

All Apex shortcuts are intercepted by the overlay before the game sees them. Key sets (*Key set* in Settings >
Shortcuts) switch the main keys together and are separate from the settings presets on the Presets page (`[ui]
hotkey_preset`: `letters`, `numbers`, `fkeys`, `mine`; shown as Letters, Numbers, F keys, Custom). A missing preset
means F keys. Selecting a preset is explicit and clears per-action overrides; opening Settings never changes a saved
key. Recording a key on a row switches the preset to Custom, which keeps the previous preset (`[ui] mine_base`) as the
fallback for unchanged actions.

| Action | TOML (`[ui]`) | Letters | Numbers | F keys |
|---|---|---|---|---|
| Open the menu | `toggle_key` | Ctrl+Shift+R | Ctrl+Shift+1 | Ctrl+Shift+F11 |
| Compare with the game | `compare_key` | Ctrl+Shift+T | Ctrl+Shift+2 | Ctrl+Shift+F10 |
| Refresh lights | `refresh_key` | Ctrl+Shift+G | Ctrl+Shift+3 | Ctrl+Shift+F9 |
| Point at an object | `probe_key` | Ctrl+Shift+V | Ctrl+Shift+4 | Ctrl+Shift+F7 |
| Save a snapshot | `diagnostics_key` | Ctrl+Shift+B | Ctrl+Shift+5 | Ctrl+Shift+F8 |
| Record a problem | `recorder_key` | Ctrl+Shift+X | Ctrl+Shift+6 | Ctrl+Shift+F6 |
| Frame Capture (developer mode) | `frame_capture_key` | Ctrl+Shift+F | Ctrl+Shift+7 | Ctrl+Shift+F5 |

Not part of the presets:

| Action | TOML (`[ui]`) | Default |
|---|---|---|
| Take a screenshot | `screenshot_key`, `screenshot_folder`, `screenshot_custom_folder`, `screenshot_hide_game_ui` | `F8`, `game` (or `apex`, `custom`), hide UI on (a saved bare letter/digit falls back to the default) |
| Search the settings | `search_key` | Ctrl+F |
| Peek at the game behind the menu | `peek_key` | Alt |
| Compare the picture without its filters | `picture_compare_key` | B |
| Shaders on or off | `looks_key` | Ctrl+Shift+L |

A per-action key of vk 0 means "use the preset", so older files keep working. Compare turns Lighting, Atmosphere,
Shadows, Window Sunlight, Plants & Grass, Storms & Tornadoes, Ambient Occlusion, Depth Blur, Edge Smoothing, Banding Fix, the ReShade look and Picture off and back without
saving, with a notice while off. A preset, Reset all or an Undo ends it first, so what it paused does not come back over
the new setup. Refresh runs `NightLighting::RefreshAll` (terrain, rooms, lots and object rigs).

Recording a key (`ChordProblem`) waits until held keys are released; Esc cancels; recording stops when the editor is not
drawn. The row says what to do, or why the last combination was refused (amber), in its own description line, and keeps
its height. Refused: Esc; bare F10 (the game's interface toggle); Windows and Apps keys; bare Insert (Sims3SettingsSetter's
menu); Ctrl+Shift+C (the cheat console); Alt+F4 and Alt+Tab; modifiers on the hold rows (peek, picture compare); bare
letters, digits, Space, Enter, Backspace, Delete, Tab and arrows except on the hold rows (in the preset shortcut dialog
those last ones work the dialog instead); duplicates
("Already used by: <row>", or the preset that has the keys). A key set or a preset's shortcuts can still bring a key twice:
both rows then say so in the same amber line. Key chips are at least 150 units wide (`KeyChipWidth`).

Passthrough: bare F10 down and up always reach the game, even with the menu open. After Ctrl+Shift+C opens the game's
cheat console, no Apex shortcut fires until Enter, Esc or Ctrl+Shift+C closes it; the guess also ends on focus loss,
when the Apex menu opens, on a world change or after 30 s without typing. The game's own C screenshot is never
intercepted.

## Presets

The Presets workspace is a list and the page of what is chosen in it. The menu says "preset" everywhere; the folder, the
files, the `[ui] profile_shortcuts` key, the log lines and the code (`SaveProfile`, `ReadProfile`) keep the older name
"profile". A preset holds parts of the setup in `Documents\...\Apex Radiance\Profiles\<name>.toml`; the built-in ones are
in `apex_presets.cpp` (no file; not renamed, updated or deleted).

- **The list** (`PresetsColumn`) stands where the other workspaces have their sections, 248 to 296 units wide: *Save setup*
  and *Import* on top, *Open presets folder* at the bottom, and between them the file opened and not added yet, **My
  presets** and **Apex presets**. A row has the preset's icon, its name and one line ("In use", "In use, 2 changes by
  you" or what it holds); the line takes two lines where one is too narrow, and the rows of a group are as tall as each
  other. A click opens its page; *Apply*, on the row under the pointer or the keyboard, applies it in one click (its room
  is always kept, so nothing moves; a check with a tooltip where the word would cut a name); right-click has every
  action. A setup that is in no preset is the first row, "Your setup now: Not saved yet".
- **The page** at the right says what the preset changes, value by value, before it is applied.
- Below 820 units of window width the list is the page, and a preset or a task opens over it with a back button.

| Bit | Part | Contents | Default when saving |
|---|---|---|---|
| 0 | Lighting | `NightTerrainRelight`, `SplitLevelGroundLight`, `SunRays` (Lighting with Moonlight, Night color and the Sims switches, Every-Story Ground Light, Water & Snow, Window Sunlight), `PlantsAndGrass`, `StormsAndTornadoes` | Checked |
| 1 | Color | `[qol]` Picture and `SceneDither` (Banding Fix) | Checked |
| 2 | Depth Blur | `DepthBlur` | Checked |
| 3 | Edge Smoothing | `EdgeSmoothing` | Checked |
| 4 | Reserved | Former window mode; unused so later bits do not shift | - |
| 5 | Performance | Sixteen switches of the Performance page (all but *Fewer mouse checks when still*, *Delay work in slow frames* and *Faster text lookups*) and the lamp lighting mode (`lampLightingMode`, saved in Lighting's table) | Checked |
| 6 | Shortcuts | `[shortcuts]` (menu key, shortcut preset and its Custom base, action keys, search, peek, picture compare, and the screenshot key, its folder and Hide game UI) | Unchecked |
| 7 | Ambient Occlusion | `AmbientOcclusion` | Checked |
| 8 | Developer | `[developer]` ([developer-mode.md](features/developer-mode.md#profiles)) | Unchecked; shown only when developer mode is requested or active |
| 9 | Capture | `[capture]` (Capture: screenshot and video options), without the custom video folder and the file counter, which keep their current values when applied | Unchecked |
| 10 | Shaders | `Looks` (Image > Shaders: the look, its strength and your changes) plus `packs`, the names of the packs the look needs (written by `CaptureProfileState` from `Looks::NeededPacks`). A `Looks` table without `packs` comes from a 3.3.0 development build, whose Color part carried it: it is kept when Color or Shaders is applied | Checked |
| 11 | Atmosphere | `SkyLight` (World > Atmosphere: the page switch, the style id and its unsaved edits; icon `cloud-sun`; a style file goes in the preset ZIP as `Sky styles/<file>` and is stored on import, identical bytes reusing the file). A preset carries it when it has a `SkyLight` table, so older presets, whose Lighting part held that table, show it with no migration | Checked |
| 12 | Shadows | `SunShadows` (World > Shadows: the page switch and its rows; icon `sun-dim`). A preset saved before it has no such table and leaves Shadows as they are | Checked |

Parts are shown in the order Lighting, Atmosphere, Shadows, Color, Shaders (icon `swatch-book`), Ambient Occlusion, Depth Blur,
Edge Smoothing, Performance, Shortcuts, Capture (icon `camera`), Developer, one row each (`PartRows`: icon, name, a line
and a switch); Shortcuts, Capture and Developer are folded under *Extras* when saving. A preset with every other part is
"All parts" in the list, one that lacks a single part "All but Shadows". A row that needs two lines breaks at its dot or
comma ("In use," / "1 change by you"), inside a phrase
only when the phrase is wider than the row.

**What changes.** `NotePart` compares a part with the setup now and names the values that differ ("FXAA · Balanced →
FXAA · High", "and 1 more setting"); the first new value always shows whole, the old one and then the name giving way
(all of it in the tooltip). Shadows names every row that differs, as its page writes it. Atmosphere draws the day of both styles (`SkyLight::DrawDialOf`). Parts equal to the
setup are one line at the end ("No change: ..."). A part turned off "stays as it is now".

**The bar at the window's bottom** (`PresetsFooter`) says what is about to happen in one line, what to know about it in a
second, and has the actions at the right. Every question (replace, update, delete) is asked there, *Cancel* first. Esc
closes an open question, then goes back.

- **A preset's page:** *Share*, *Rename* and *Delete* on the title line; *What changes*, with a switch per part; its
  shortcut; *Update with your setup now*. The bar has *Apply*, and *Save my setup first* while the setup, or a part it
  changes, is in no preset, which comes back to the preset once saved. *Update with your setup now* keeps the parts of the
  preset and says so when it lacks one. When the preset was applied and then adjusted, the card reads *What you
  changed* and the bar offers *Undo* and *Save changes* (*Save as new* for a built-in one).
- **Save your setup:** the icon (its button opens the 60 icons, in as many columns as the menu has room for) and the name, then *What to save*. A name already in use
  asks before it is replaced. *Share* there exports the setup without saving it.
- **Share:** a preset or the setup now, its name, *What to share* and what goes along in the file. If the Color part
  references a LUT, the output is one ZIP containing `profile.toml` and `LUTs/<filename>`, including a currently disabled
  LUT; a `looks:` or `gshade:` look of the Shaders part adds `Looks/<filename>` and the exported reference becomes
  `looks:<filename>`. When the look uses the player's own files (Apex Radiance\Shaders\Shaders and Textures), the switch
  *My own shader files* (off) adds them as `Shaders/Shaders/<name>.fx|.fxh` and `Shaders/Textures/<image>`: the .fx files
  the look names, the .fxh they `#include` and the textures they name (`source = "..."`), at most 64 files, 2 MB per
  .fx/.fxh and 16 MB per texture. Otherwise it is a `.toml`. The native file picker runs outside the render thread. *Save
  file…* ends on a page with *Show in folder* and *Done*.
- **Import:** one button for Apex presets (`.toml`), ReShade presets (`.ini`), lighting mods (`.package`) and
  Atmosphere styles (`.apexsky`), and ZIPs with any of them (an exported Apex ZIP too), plus the ones already on the PC ([presets.md](features/presets.md#import)).
  Nothing is saved until the review is accepted: the icon and name, *What changes*, the file (and which one, when a ZIP has
  several), what was not brought over, and the shader packs it needs with a switch to download them. *Add only* saves
  the preset; *Add and apply* applies it too. An opened file stays in the list until it is added or discarded.
- **Applying** takes every part the preset has except Shortcuts, Capture and Developer; those are chosen on its page.
  Developer activation still requires its existing confirmation. The shortcut editor stays a dialog: a read-only key field
  and right-aligned Cancel then Save ([presets.md](features/presets.md#shortcuts)).
- **Ellipsis menus** share the identified action popup (`BeginActionMenu`): the preset's or filter's name in a muted
  header above a divider; actions are full-width compact rows with aligned icons and text, without individual
  button borders, with disabled actions and keyboard navigation.
- Applying = `ReadProfile` + `KeepProfileParts` + `ApplyFeatureState` (live, autosaved), log
  `[Menu] Profile loaded: <name> (parts 0x..)`, and the undo toast "<name> applied". Names are sanitised
  (`SanitizeProfileName`: letters of any script, digits, spaces, - and _, at most 64 bytes of UTF-8; no leading, double or trailing spaces, Windows device names refused);
  files whose names do not survive it are not listed. Retired `[display]` sections are ignored.

## Generated folders

`Profiles`, `LUTs`, `Looks` (created on first use), `Captures` and `Screenshots` keep their existing paths; internal
profile keys and part bits are unchanged. Player settings and logs stay at the root so older builds and report tools
remain compatible. Developer mode writes its per-session files (`MemoryAnalysis`, `GameplayMemory`, `GameCategories`,
`AddressOwners`, `LotLoadAnalysis`, `RoomLampProbe`, plus the `calib_*.bmp` map comparisons) to `Diagnostics\`
(`ApexPaths::NewSessionFile`, `framework/session_file.h`). Only the newest 10 sessions of each family stay, and copies
that older builds left at the root move there the first time. Refused shaders (`ShadersRecusados`), the shader census
(`Censo`) and depth captures (`Profundidade`) keep their folders at the root; their files are named by content or
number, so they do not pile up. With developer mode off none of these are written. Captures prune themselves
(`Captures\`), and the log, hitch and timeline files keep one `.old` copy.

## Startup and notices

**Availability.** The menu, its shortcuts and the notices become available only after a world is loaded and settled
(`UpdateMenuAvailability`, checked every 200 ms on the render thread; the window procedure reads the cached result):

1. `WorldSession::IsActive()`: the WorldManager global, active flag +0x41, mode +0x1B4 in 1..3, and `LoaderDismissed()`
   (the UI service's root window, vtable +0xF4, no longer has the loading window id 0x95947678, which 0x00EC7DB9 adds
   and 0x00EC7A60 removes) ([world_session.h](../features/world_session.h));
2. with Lighting on, `NightLighting::WorldLive()` as well;
3. then 3 s of continuous readiness.

Returning to a loading screen closes the gate again. Depth Blur also defers its pass while the loading UI is attached.

**Startup hint.** Once the menu is available, a top-center pill shows the logo and "Apex Radiance is ready · press <menu
key>" for 8 s on screen (each frame counts at most 100 ms, so a stall does not use it up); opening the menu ends it.
`[ui] start_note` (Settings > Menu > Startup menu hint, or "Show the startup hint next time") turns it on or off.

**Welcome page.** On a new installation (no `[ui]` table yet), the first menu open shows "Welcome to Apex Radiance" in
place of the page: a **Starting preset** card lists the Apex presets (with a Steam Deck recommendation for Performance
there). Clicking one applies it at once, without its Shortcuts and Developer parts, so the game behind the menu shows
it; **Keep my settings** puts back the earlier settings, **Continue** (greyed until a preset is chosen) keeps the choice
with an Undo toast. When a warning of Home's applies, a second step, "Before you play", lists it with **Back**, **Fix
later** (opens Home) and **Start playing**. The first draw sets `[ui] start_profile_done` (a `[ui]` table without the
key counts as done), so the page is shown once; opening another page from the rail ends it and keeps a previewed preset
with Undo. Legacy `[ui] welcome_done` and `key_chosen` are kept but unused.

**Room to save question.** Once per installation, the first time the menu is available after the public test
instructions and the welcome page (a new installation or an update to a version with the question), a card at the
notices' top-center anchor asks "Keep Room to save on?" with the menu closed. It is 520 units wide at most, with a
64-unit Save icon compartment like the notice pills, the question in bold, one paragraph (Error 12 in long sessions, the
128 MB kept free and handed back before each save, nothing on screen changing), the place to change it later and **Turn
it off** / **Keep it on** (primary), right-aligned; the note moves above the buttons when a translation does not fit
beside them. The overlay takes the mouse only over the card (`Overlay::SetInteractive`); keys and every other click stay
the game's. Either answer sets `[ui] room_to_save_asked`; Reset all settings keeps it. It is not shown when Room to save
is already off. It waits while the menu is open, while a capture or a startup banner shows, and where Room to save
cannot run (game builds other than Steam 1.67.2) ([room-to-save.md](features/performance/room-to-save.md)).

**Other performance mods.** Apex shows Sims 3 Modernization (`ts3native.asi`) and Sims 3 Performance Patch
(`Sims3Performance.asi`) in Settings > Compatibility when they are loaded (`framework/s3pp_settings.cpp`). With both
loaded and `ShortWaitSpin` or `ThreadStackDiet` set to 1 in `[Patches]` of `Sims3Performance.ini` (read once, at the
first look), the Sims 3 Performance Patch row shows Settings to change with an amber triangle, and the Recommended group
(also on Home's card) explains why: Sims 3 Modernization's author recommends both off, since spin keeps the CPU busy
while Sims' routes are planned and, with route planning on Sims 3 Modernization's worker thread, can freeze the
simulation for minutes. **Turn off** copies the file to `Sims3Performance.ini.apex-backup`, then writes 0 in those two
values only (every other byte stays, through a temporary file); **Open Sims3Performance.ini** opens it in the text
editor. After the change the item and the row say to restart the game, since Sims 3 Performance Patch reads the file
only at start; a failed write shows how to change it by hand (from the question, the menu opens on that tab). Once per
installation, after the Room to save question, the same choice is asked with the menu closed in the same card layout
(Gauge icon, "Turn off Short Wait Spin?", **Not now** / **Turn off**); either answer sets `[ui] s3pp_spin_asked`, which
Reset all settings keeps. Apex never changes the file without that click.

**Sims3SettingsSetter's uncompressed textures.** Under the RTX Remix bridge (`framework/s3ss_textures.cpp`), when
Sims3SettingsSetter is loaded and Uncompressed Compositor Textures or Uncompressed Sim Textures is on, either in
`S3SS.toml` (`[patches.UncompressedLotTexturesPatch]` / `[patches.UncompressedSimTexturesPatch]` `enabled = true`) or in
the game code now (switched in S3SS's menu during play, saved or not), the Recommended group shows a Sims3SettingsSetter
item and a card asks "Turn off uncompressed textures?" with the menu closed (Gauge icon, **Not now** / **Turn off**).
The textures are 4 to 8 times bigger and every upload is copied to the bridge's 64-bit process, so the camera stutters.
**Turn off** copies the file to `S3SS.toml.apex-backup` and writes `enabled = false` in those two sections only (every
other byte stays, through a temporary file); S3SS reads the file at start and writes it only when its own menu saves, so
the item then says to restart the game. The card is asked once: either answer sets `[ui] s3ss_textures_asked`. When both
options are off (in the file and in the game code) that answer is forgotten, so turning one on again, in the file or in
S3SS's menu during play, brings the card back once. The item stays in Settings > Compatibility while they are on. Apex
reads the two code sites once a second and the file when its time stamp changes; it never writes the game code there.
Offline checks: `tools/s3ss_textures_test`.

**Notices.** Capture, recording, comparison and startup pills share one top-center anchor 20 scaled units below the top,
one at a time: capture or recording first, then compare, then the startup hint. Startup banners suppress routine
notices, and captures hide them in their screenshot. Each pill sets its width from the measured text before `Begin`, so
the full text stays on one line; icon pills are 44 units high with a 48-unit icon compartment, a 20-unit icon, a subtle
separator, a 14-unit gap and an 18-unit right inset. They enter over 140 ms with a small downward fade and leave over
120 ms (alpha and position only).

| Icon | Used for |
|---|---|
| Activity (red, pulsing) | Recording in progress ("Recording N s · press <key> to stop") |
| Crosshair | Point at an object and pointer aiming |
| CircleCheck | Capture saved |
| TriangleAlert | Warnings |
| Save | Writing files |
| Camera | Screenshot saved |
| Columns2 | Compare ("The game without Apex · <key> to turn it back on") |
| Logo (Sparkles fallback) | Startup hint |

**Startup banners** (drawn even while the menu is closed):

- An old combined build is loaded (`Startup::RefusedOldBuild`): "Apex Radiance is off" (error colour), "An old combined
  build (Sims3SettingsSetter with Apex inside) is also installed:", the module, and "Delete that file from Game\Bin,
  keep the official Sims3SettingsSetter.asi, then restart the game." Features stay off.
- An older standalone `S3SSApex.asi` is loaded too (`ApexGui::SetOldStandaloneNotice`): "An older <module> is also
  installed. Delete it from Game\Bin." (warning colour); features keep running. When the old copy loaded first, Apex
  Radiance idles (no menu, no banner) and only writes an error line to `ApexRadiance_LOG.txt`.

## What's new

The Help workspace's first page (gift icon); clicking the version at the end of the rail opens it too (the public test
build's version opens its welcome note instead). The page shows one series ("5.0": every version 5.0.x), the newest
when it opens (`WhatsNewPage` in `apex_gui.cpp`; the series are cut from `apex_changelog.cpp`, grouped by "major.minor").

- **Title line**: "What's new in 5.0" (the page title), subtitle "Released DATE" ("December 9, 2026" in the menu
  language's words; "Version 5.0.0" while the newest entry has no date). On the right of the title line the version
  field (`BeginPickerField`, 36 high, "5.0" and a chevron) opens a picker with one row per series for the last five (the
  series and its `seriesHeadline`, else its x.y.0's headline, over "This version · DATE" on the newest, "DATE – DATE · N
  updates" on the others, dates as "Dec 2" in the menu language's own order (the Windows pattern of its locale)), then a
  hairline and *Every version on GitHub*, the page's only link there.
- **In 5.0.1** (only when the newest is a patch): one quiet card per patch after the x.y.0, its lines as in All changes.
- **Featured card** (only an x.y.0 with `featured`, 5.0.0): one `CardStatusHeader`: the icon cloud-sun, "Atmosphere"
  with the menu's Beta chip (tooltip "Still being finished: your feedback helps"), "Edit the sun, sky, water, nights and
  lamps" under it and a compact *Open* on the right (`ButtonKind::Accent`), which opens the Atmosphere hub.
- **Also in 5.0**: a gallery heading, then one card of `NavRow`s, one per highlight of the x.y.0 (a patch's own entry
  carries none: the page always reads the x.y.0's): its icon
  (`highlightIcons`), title and muted line (`highlightLines`), a chevron. A row with a target is one button (tooltip
  "Opens the page and points to the setting"): it opens that page and tab (`Go`) and `ApexUi::FocusRow` scrolls the row
  with that English label into view on its first six frames
  (the nearest window that scrolls; a card never does; on a page not drawn before, auto-fit cards settle their height
  over a few frames, so a scroll set once lands short) and pulses it twice over 1.6 s: an accent outline and a faint fill
  6 units outside the row, clear of the dividers. A row that is not drawn within 1.5 s (Lighting off hides
  Moonlight) drops the request. A highlight without a target is the same row with no chevron, no hover and no focus
  (`NavRow(..., link = false)`).
- **All changes**: a card with a `CardStatusHeader`, "All changes" over "<n> changes", and *Show* or *Hide* (folded; open
  when the x.y.0 has no highlights); open, the labels New, Improved and Fixed (each only when it has lines),
  each line a muted dash in a hanging indent, its area ("Shadows:", the text before ": " or a CJK full-width colon, up
  to 48 bytes) muted, then the rest.
- **An older series** (picked in the picker): the drill-in title line (`BreadcrumbHeader`: the back button, "Back to
  What's new (Esc)", and "4.3" in bold) with the version field on the right, subtitle "N updates · Dec 2 – Dec 6,
  2026". Card 1: every update with lines about the mod, its muted "4.3.10 · December 6" then those lines, hairlines
  between updates. Card 2: "Apex Launcher" over "N changes" with *Show* or *Hide*, as All changes (folded; each series
  keeps its own): per update its meta and its lines that start with "Apex Launcher", small and muted, without their
  "Apex Launcher 2.5.x:". The back arrow, the crumb or "5.0" in the picker return; leaving the page (or the menu)
  brings it back to the newest series next time.

The highlight targets are `ApexChangelog::Release::targets` of the newest series' x.y.0, one per highlight: "<tour
stop>|<row label>" ("lighting-fixes|Body hair fix"). While the player has not opened the target's page and part, its
workspace shows a dot on the rail and its section "New", and on the first visit those rows show a small "New" chip after
their label (`ApexUi::SetNewRows`, set by `DrawPage` for the page and tab it draws and cleared after; a row with another
badge keeps it; none in the search results). Opening the page and tab records the targets on it in `[ui] new_rows_seen`
("5.0.0 shadows sky-night lighting-lamps", keyed to the x.y.0, so a patch keeps the list; another series' list counts as
nothing seen), so the chips stay for that visit and are gone on the next: a visit ends when the page or tab changes, or
when the page is not drawn for a frame (menu closed, search shown). A new installation marks every target seen, and
Reset all settings keeps the list.

**After an update** nothing pops up over the game: the rail's Help shows a dot and What's new a "New" chip until the
What's new page is opened, which sets `[ui] changelog_seen` (a new installation marks the newest version as seen: no
dot).
The release heading comes from `apex_changelog.cpp`; the rail's version comes from `apex_version.h`. Keep the newest
release entry aligned with the build version, and include intervening releases rather than skipping their history.
Each player-facing bullet must be translated in all 21 languages, including the seventeen single-language tables.
Regenerate `i18n/keys.tsv` and run the translation checker after adding or updating a release entry.

## Languages

Every language The Sims 3 ships in: English, Portuguese (Brazil), Spanish, French, German, Italian, Dutch, Polish,
Russian, Czech, Hungarian, Greek, Danish, Swedish, Norwegian, Finnish, Japanese, Korean, Chinese (Simplified),
Chinese (Traditional) and Thai (`I18n::Lang`; the first four keep their saved numbers). Settings > Menu > Language lists
"Automatic (<language>)" and then each language by its own name in its own script (a scrolling dropdown).
Automatic follows Windows' display language (`GetUserDefaultUILanguage`; Chinese is Traditional for Taiwan, Hong Kong
and Macao, else Simplified; any other language is English). `[ui] language = "auto"` or the language's code: `en pt es
fr de it nl pl ru cs hu el da sv no fi ja ko zh_hans zh_hant th` (an unknown code reads as automatic).

`ui/i18n.h`: the English text is the key. Two kinds of tables:
- `i18n/tr_*.cpp`: {English, Portuguese, Spanish, French} per entry, one table per part of the menu:
  `tr_widgets.cpp` (texts the widgets write), `tr_menu.cpp` (`apex_gui.cpp`), `tr_image.cpp` (Color, Edge Smoothing,
  Depth Blur), `tr_lighting.cpp` (Lighting, Water & Snow), `tr_features.cpp` (performance features, framework
  notices) and `tr_developer.inc`. They are the list of every key: each new text gets an entry here.
- `i18n/lang_<code>.cpp`: {English, translation} pairs for one of the other seventeen languages, so a language is
  added or updated without touching the four-language tables. `i18n/keys.tsv` (written by `perl tools/i18n_keys.pl`)
  lists every key with its table, the pt/es/fr texts as hints and its placeholders, for the translators.

Widgets translate what they draw; raw ImGui text and run-time text use `I18n::Tr` / `Trf`. ImGui ids stay the English
label, so switching languages keeps the menu state. A missing translation shows English; developer mode lists missing
texts and placeholder mismatches on Developer > Translations. `tools/i18n_check` (run by the release script) fails on
conflicting duplicates, four-language entries missing a language, and translations whose `{}` placeholders or `##id`
differ from the key; it also prints each other language's coverage, its stale keys (translations of English texts that
changed) and whether `keys.tsv` is current. How to add texts: [`i18n/TRANSLATING.md`](../i18n/TRANSLATING.md). Logs and
the Developer page stay English.

Fonts (`ui/violet_theme.cpp`): Segoe UI covers Latin, Greek and Cyrillic. Japanese (Yu Gothic, else Meiryo or MS
Gothic), Korean (Malgun Gothic), Chinese Simplified (Microsoft YaHei, else SimSun), Chinese Traditional (Microsoft
JhengHei, else MingLiU) and Thai (Leelawadee UI, else Tahoma) come from the Windows fonts folder, merged into the regular
and bold fonts (titles in those scripts use the regular weight). ImGui 1.92 rasterises glyphs on demand, but each merged
file stays in memory (CJK: 10-21 MB), so only the scripts in use are merged: the current language's and Windows'
language's, Thai (under 1 MB) always, and Microsoft YaHei plus Malgun Gothic while the language list is open (for the
native names; dropped about two seconds after it closes). The fonts are rebuilt between frames when that set changes.
The current language's font is merged first, so shared Han characters take its regional forms. Merged fonts are scaled
to Segoe UI's em, which keeps CJK and Thai glyphs inside Segoe UI's line height. The log names the files used and any
script without a font.

Long translations (German or Finnish compounds, CJK without spaces): labels, descriptions, notes, page, section and card
titles wrap (ImGui breaks a run without spaces at the line's end). Texts in a box of fixed width (tabs, segments, pills,
buttons, the rail and the places column, tiles, the Advanced row, chips, slider end labels, the dropdown's chosen item)
are drawn whole when they fit, which is always the case in English, and otherwise end with "…" and show the full text on
hover. A tab or pill is never wider than its line, a button never wider than its window, chips and pills at most 16 em.

## Copy guidelines

- American English, friendly and plain: say what the player will see, not how it works. No jargon outside the
  Developer page (no "per-pixel", "lightmap", "shader", "depth", "bridge", "rig", "story").
- Vocabulary: **lamps**, **lots**, **street**, **ground**, **brightness** (strengths, shown in %), **upper floors**.
  "Lighting" is the feature and its page, in every text a player reads. "Night Lights" is its older name, kept in code,
  keys and these pages for the feature's internals; it never appears in a new text.
- Sentence case for labels, parts, buttons, card titles and every other name ("Street lamps light lots", "Ground and
  lots", "Rooms at night", "Lamp glow", "Water reflections", "Night mode"). Only the names of pages with a feature of
  their own keep capitals ("Ambient Occlusion", "Depth Blur", "Lot Streaming", "Water & Snow").
- Labels: at most about 32 characters, no final period, positive (a switch says what turning it on does).
- Descriptions, notes and tooltips: one short sentence, ideally at most 60 characters (never more than about 90), no
  final period; join two ideas with a semicolon.
- Values: % or named steps (Near / Medium / Far, Low ... Ultra) instead of raw numbers; signed amounts as "+25".
- Notes that point elsewhere name the place: "(Game fixes tab)", "(Options › Graphics)".
- Prose blocks keep full sentences with periods: feature hover descriptions (ending "Part of Apex Radiance. Credits:
  @loinyx"), the recommendation texts, the startup banners and the credits.

## Icons

Microsoft's Fluent UI System Icons in the filled style (MIT License; license `third_party/fluent/LICENSE`, drawings
`third_party/fluent/icons/*.svg`), credited in Settings > About. They are the 20-pixel drawings; the signs made of lines
(cross, check, plus, minus, chevrons, the refresh arrows, the arrow of a link) are the 16-pixel ones, whose lines are
heavier. At 1080p a row's 18-unit icon shows a 20-pixel drawing at its own size, with its edges on whole pixels. One icon
is the outline of its family, the star of what is not a favorite yet (a drawing name ending in `_regular`).

- `ui/icons.h`: `ApexUi::IconId`, one line per icon with the name a preset saves and the drawing's file. The saved names
  are those of the set the menu used before (Lucide), so older presets keep their icons; the icon names in this page and
  in the feature pages are these names.
- `ui/fluent_data.h`: the names and a TrueType font with one glyph per icon, written by `tools/fluent_icons.py`, which
  moves a drawing with a badge at its side to the middle of its square. To add an icon, copy its `_20_filled.svg` from
  the `@fluentui/svg-icons` package, add its line to `IconId` and run the script (it needs Python and fontTools; the
  build does not). A `static_assert` checks that the two lists match.
- `ui/icons.cpp`: `VioletTheme::LoadFonts` adds the font to the atlas (`AddIconFont`) and `DrawIcon` draws the glyph in
  the square asked for, on whole pixels. ImGui rasterizes each size when it is first drawn.
- Two rows of a card never share an icon, nor take the card's own or their button's (`tools/menu_audit.pl` fails on it).
- API: `DrawIcon(dl, id, pos, size, color)`, `Icon(id, pos, size, color)`, `InlineIcon(id, size, color)`,
  `IconLabel(id, label, color)`.

## Credits (Settings > About)

One card, "The people and projects behind Apex Radiance", in three groups.

- **People:** "Apex Radiance by @loinyx."; "Sims3SettingsSetter by sims3fiend: project origin and framework reference.";
  "Lot Streaming and the daytime bloom fixes: research and code by @idavidveiga."; "Scene update safety, new Performance
  and Ambient Occlusion options, and RTX Remix bridge fixes: contributions by @rodneypantonial."; "Shaders and Capture:
  contributed by @ModestPixels."; "Thanks to @boringbones for testing every build."
- **Techniques:** "FXAA 3.11: Timothy Lottes (NVIDIA)."; "FidelityFX CAS: AMD (MIT)."; "Smooth flat surfaces in Ambient
  Occlusion: based on Intel's XeGTAO (MIT)."; "Upper-floor ground light: Arro's technique, adapted in Apex Radiance.";
  "Shadows: inspired by LazyDuchess's Shadow Extender."; "Body hair fix: inspired by LazyDuchess's ShaderTweaks.";
  "Restart host: adapted from Dalexlol's wrapper in sims3-modernization."
- **Libraries and shaders:** "RTX Remix bridge: NVIDIA (MIT), ported to The Sims 3 by dalexlol and alexvixell35-stack in
  sims3-modernization; DXVK by Philip Rebohle (zlib)."; "Built-in ReShade shaders: CeeJay.dk (SweetFX), bacondither,
  prod80, AMD (FidelityFX CAS), Daodan317081 (RetroTint)."; "ReShade FX compiler: crosire (BSD-3-Clause)."; "Shader
  packs: downloaded from their authors' GitHub, under each author's license."; "Libraries and licenses: Dear ImGui
  (MIT), Microsoft Detours (MIT), toml++ (MIT), SMAA - Jorge Jimenez et al. (MIT), miniz (MIT), Fluent UI icons (MIT)."

Under them, a folded *Third-party licenses* section shows the full licence texts of the ReShade shaders
(`third_party/reshade_shaders/reshade_licenses.h`, from `LICENSES.md`) and of the ReShade FX compiler
(`third_party/reshadefx/reshadefx_license.h`) and of miniz (`third_party/miniz/miniz_license.h`) as wrapped muted text
under wrapped titles, untranslated. Arro's technique is also credited in the README. Functional notices about official
S3SS's own fix ("Already handled by Sims3SettingsSetter (its Split-Level Lighting Fix is on)") are shown where relevant;
Sims3SettingsSetter also appears in compatibility notices, detection, the recommendation card and the settings
migration.

## Graphics recovery

Settings > Menu > Saving, reset and recovery has *Restart Apex*. It queues resource recreation on the graphics thread
while retaining settings; the pending label is visible until Present consumes it. This action does not uninstall the
mod. See [graphics recovery](features/graphics-recovery.md).

## Public test instructions

Numbered public experiments show their version at the end of the rail, with the translated test name as its tooltip.
Once the menu becomes available, an unacknowledged test opens the menu and its instructions modal automatically.
Continue records the full version in `[ui] test_build_seen`; a restart of the same build does not repeat the notice. A
newer test version shows its own notice. Reset all settings preserves this acknowledgment. The version button reopens
the test instructions; stable release notes keep their existing behaviour in other builds. Captures and startup conflict
banners defer the automatic notice. Instructions use a scrollable body and a fixed primary Continue action at all
supported text sizes. Instructions name the current checks, including stair openings and closed floors in the
lighting-guard revision.

## See also

- [Validation](validation/ui.md)
- [History](history/ui.md)
- [Report a problem](features/bug-reports.md), [Developer mode](features/developer-mode.md)
