# Menu reference (Violet UI)

Apex Radiance has one in-game menu: a dark Violet window with a grouped sidebar on the left, one page at a time on the
right, a search field in the header and a save-status footer. Every feature is a card; main controls are visible and
rare knobs sit in a collapsed **Advanced** section. The menu opens with Ctrl+Shift+F11 by default (other presets
below), only once a world is loaded. It is translated into 21 languages, chosen automatically from the Windows language (see Languages). This page
is the reference for its pages, widgets, shortcuts, profiles and notices; dated design decisions are in
[history/ui.md](history/ui.md) and test evidence in [validation/ui.md](validation/ui.md).

| | |
|---|---|
| Window | `###ApexWindow`, default 560 x 640 units (minimum 400 x 300); layout saved in `Documents\Electronic Arts\The Sims 3\Apex Radiance\apex_radiance_imgui.ini` |
| Settings | `[ui]` table of `ApexRadiance.toml` (keys below) |
| Source | [`apex_gui.cpp`](../apex_gui.cpp) (window, pages, search, profiles, notices), [`ui/widgets.h`](../ui/widgets.h) (`ApexUi`), [`ui/violet_theme.h`](../ui/violet_theme.h), [`ui/icons.h`](../ui/icons.h), [`ui/i18n.h`](../ui/i18n.h), [`hotkeys.cpp`](../hotkeys.cpp), [`framework/overlay.cpp`](../framework/overlay.cpp) |

Visible names come from `apex_version.h` (`APEX_PRODUCT_NAME` = "Apex Radiance", `APEX_PRODUCT_TAGLINE` = "for The
Sims 3"); internal names keep "Apex". Visible text uses `APEX_PRODUCT_NAME`, never "S3SS Apex" or "Apex Edition".

## Layout

- **Header:** the logo (`ui/logo.h`: `ui/apex_logo.png` as a 128x128 texture with mips from `ui/logo_data.h`; a violet
  tile with `APEX_LOGO_LETTER` if the texture cannot be made), the name, the search field (the room left of the pills,
  at most 280 units wide), a Night/Day pill (moon or sun), a frame-time pill (`ms · fps`, as wide as "88.8 ms · 888 fps" at least, so a changing frame rate moves nothing) and Close (tooltip "Close
  (Esc); <key> opens it again"). Narrow windows drop the Night/Day pill, then the frame-time pill, to keep the search
  field at least 120 units wide; below 60 units the field is not drawn.
- **Sidebar:** as wide as its longest name in the menu's language needs (`SidebarItemWidth`), 184 units at least and a third of the window at most, so no name is cut, or a 56-unit icon rail when collapsed (`[ui] sidebar_collapsed`); group labels. The
  collapse button and the version are in the footer. Collapsed items show their name as a tooltip and group labels become
  short hairlines. An item can carry a small violet chip at its right (`SidebarItem`'s `badge`) (no item uses it at the
  moment); collapsed, the chip joins the tooltip.
- **Page:** a scrolling child with the page title, an optional underline tab bar and cards. The selected page and each
  page's tab live while the game runs and are not saved (`Go(page, &tab, n)` opens a page on a tab).
- **Footer:** "All changes saved" (CircleCheck, muted green) or "Saving…" (Save icon) while `ApexConfig::SavePending()`,
  and "Hold <peek key> to hide the menu" on the right when there is room. Sims3SettingsSetter detection lives in Settings >
  Compatibility.

## Page structure (every page follows it)

- **Header first.** Nothing is drawn above a page's title. A feature page uses `ApexUi::PageHeader`: the title and
  subtitle with the feature's own controls on the title line, right-aligned with the cards' switches below ([GPU cost
  chip] [hold to compare] [before / after] [switch]). While the switch is off the subtitle reads "Off · your settings
  are kept". The switch never lives in a card or only on Overview. Pages of independent options (Performance, Display,
  Capture, Report a problem, Settings) have a plain `PageTitle`.
- **Tabs only split a page.** No card title repeats its page or tab name (exceptions: a card whose header is its tab's
  own switch, as Color's group tabs, and Capture's status headers): such a card has no header and opens on its
  first group label (Ambient Occlusion, Depth Blur, Edge Smoothing, Banding Fix, Display, Performance, Lot Streaming, Settings' Menu, Shortcuts and Compatibility tabs).
- **Off is greyed.** While a feature is off its page and every tab stay readable, drawn disabled (Shaders' Installed
  shaders tab stays usable: packs are managed while the look is off); no tab repeats a
  "turn it on" note. Notes with a Turn on button are only for a dependency on another page (`TurnOnNote`), and the
  button turns on exactly what it names.
- **Warnings under the title.** The game's own Edge Smoothing warning is a card on Overview (with the old-copy notice,
  the former Attention page) and one note under the title of each page it affects.
- **One name and one description per feature**, the same in the sidebar, the page title, the Overview row and the
  search crumbs; one name per action ("Refresh lights").
- **Dialogs** use `ApexUi::BeginModal`: 440 units (one field or a question) or 560 (a list or a grid), centred, a
  card's padding and 16-unit corners, opaque `kPopupBg`.
- **Search** lists results in the sidebar's order; a feature's switch is its own row there.

## Pages

| Page (sidebar icon) | Content |
|---|---|
| Presets (bookmark; below Overview) | My presets, then Apex presets; a toolbar with Save current, Import, Export and Open the presets folder ([Presets](#presets)) |
| Overview (layout-dashboard) | Title "Overview", subtitle "How the game is running and what is in use" ("Apex is off; your settings are kept" while turned off); Refresh lighting and Turn off Apex / Turn Apex on beside the title (under it when narrow); the recommendation card when something is missing. **Status** card, two halves split by a hairline, vertical side by side and horizontal when stacked (below 560 units), drawn by the shared `ApexUi::Status*` rows so they line up: *Frame rate* (limit at the right, the rate large with a sparkline of the last 4 minutes, "1% low · varies · hitches in 4 min") and *Game memory* (health state with a dot, the game's use large in GB with two decimals "of 4.00 GB" (refreshed every second while shown), one thin bar in the state colour (violet, amber, red) with Room to save's reserve as a light grey hatched part and the session peak as a tick; "Largest free block · peak" in GB; clicking the half opens Performance). **Effects** card: All effects' switch in the header ("n of m on"), then one row per page in sidebar order, two columns (one when narrow): icon, name (opens the page) over its detail (cost or state; the page's phrase when off or nothing is measured), the page switch. A page switch is on while anything on its page is on; off remembers what was on, on restores exactly that ([overview_restore]). With the menu closed, a card "Memory is getting low: save your game soon" (or "almost full") stays until OK; its switch is in Performance > Memory handling |
| WORLD > Lighting (moon-star) | Night Lights switch and cost on the title line (`PageHeader`); tabs greyed while it is off. Tabs **Overview** (lighting balance Subtle / Soft / Natural / Custom with Undo choice, then *Realistic lamp reach*; Refresh lighting card), **Outside** (Ground & Lots card: group *Where the light goes* with *Lot lamps light the street* and *Walls shade lamp light near the ground*, group *Brightness* with *Ground light* (a note while *Street lamps light lots* is off); Buildings card: groups *Walls* and *Roofs*, each a switch and its brightness; Objects card: *Lamps light objects* and its brightness, *Buildings block lamp light on trees and objects*), **Inside & floors** (Stories card first: *Upper floors light the ground*, *Outdoor light between floors*, then *Indoor light between floors*, *Walls block light on floors* and *Light through doors and windows* (the last also needs *Walls block light on floors*), disabled with a note while *Outdoor light between floors* is off; Rooms at Night card: group *Background light*, group *Lamp light* with *Outdoor light through openings*, *Indoor light through openings*, *Indoor light adds to the ground* (disabled while the option above or *Walls block light on floors* is off), *Doors block light*, *Light bounces between rooms*, disabled with a note while *Outdoor light between floors* is off, then *Shadow softness* (cm) and Refresh the lighting; Light detail card, no badge), **Game fixes** (a muted line, then one card per area: Ground & Lots with *Street lamps light lots*, *Lamp colors stay near lamps*, *Smooth ground light*, *Update at dusk* and its delay; Objects with *Light stairs, railings, columns*, *Doors and windows stay lit*, *Windows take outdoor light*, *Seamless light on pieces* with *Seamless light brightness*, *Fences and stairs catch light* with *Fence brightness*, and *Smooth indoor light*; Stories with *Wall lamps at the right height*, *Seamless walls between floors*, *Every floor in full detail* and *Smooth light maps*, disabled with a note while *Outdoor light between floors* is off). The Game fixes correct game bugs: they are on by default and still switchable, so the other tabs show only the choices that change the look. While Night Lights is off, the other tabs show a note and "Turn on Night Lights". See [Night Lighting](features/night-lighting/README.md) |
| WORLD > Water & Snow (waves-horizontal) | A page with no switch of its own: while Night Lights is off, one note under the title ("Lamp Glow, Water Reflections and Snow need Night Lights", Turn on Night Lights) and the cards greyed. Lamp Glow, Water Reflections (its own switch; "Needs Depth Blur or Ambient Occlusion" with Turn on Depth Blur) and Snow. See [night-lighting](features/night-lighting/README.md) |
| IMAGE > Color (palette) | The master switch, GPU cost, hold to compare and before / after are on the title line (`PageHeader`); Overview: clickable overview rows lead to Basic, Tones, Color, Detail, Filters and LUTs, each with an independent group switch. Basic, Tones, Color and Detail are one card each: the group switch in its header, the rows under it (Color: Tint, Vibrance, then groups *Film tones* and *Color mixer*; Detail: *Vignette size* only while *Vignette* is above 0%). While Color is off, a note "Color is off; your adjustments are kept" and "Turn on Color". Filters: an **In use** card ("<n> of 24 on" or "No filter is on", the names as chips), then six family panels (Film looks, Color and mood, Light and detail, Camera, Retro and style, Accessibility; the label adds "(<n> on)") with down/up adjustment disclosures and switches; filters whose Advanced held one control show it directly. Master off disables and visually turns off dependent switches without clearing saved group preferences; shortcuts belong to presets. See [picture-filters.md](features/picture-filters.md). |
| IMAGE > Shaders (swatch-book; after Color) | Page "Shaders", subtitle "ReShade looks and shaders on the game's picture", the Looks switch at the right of the title line (tooltip: the feature description; reports "Shaders turned on/off"); tabs **Look** and **Installed shaders** (`g_shadersTab`, `Looks::Tab`). **Look**: the look card (Lucide `wand-sparkles`; the title is the look's name, or "ReShade look" when none is chosen; subtitle "<n> shaders · ~<cost> ms", or "Off", "No look chosen", "This look can't be read"; a hold-to-compare eye "Hold to see the game without the look"; no switch of its own; rows *Look* (a dropdown opening leftwards, 420 units: search field, *Favorites*, *My looks*, *GShade*; 34-unit rows with a star, the name and a check on the chosen look; the player's own looks have a ⋯ menu with *Rename* (a name field in the row) and *Delete* (the look leaves the list with a grouped undo toast; the file reaches the Recycle Bin when the toast is gone); *New look*, *Import* and the Looks folder button last; *New look* opens a modal with a name, *Start from* (Start empty / Copy this look) and *Create*), *Strength*, *Interface without shaders* (on by default), Advanced *Order*, and while a LUT is also on an amber row "A LUT is on too" with *Turn off the LUT*), after an import a note card "Imported: <look>" with *Download <pack>* / *Download both* / *Download all* and *Not now*, then **Shaders in this look** (Lucide `sliders-horizontal`; "<on> of <total> on", an ellipsis menu with Put back the look as saved, Open the Shaders folder and Check again; one row per shader with a chevron, name and description (a pack's or the player's .fx names its source: "qUINT · qUINT_mxao.fx", "Your shaders · Mine.fx"; a shader that doubles an Apex effect that is on gets an amber line instead, with *Turn off Apex's*), a ⋯ menu (titled with its name: Put back the look's values, Remove from the look) and its switch, the drag grip on its left for the run order, opening to its parameters (as below). Remove takes the row away at once with a grouped undo toast ("<a> and <b> removed", "<n> shaders removed"); the shader leaves the file at the next save, and until then *Add shaders* lists it under "Removed from this look" with *Restore*. Everything changed here (switches, added, removed, order, values, quality settings) lives in Apex's settings until saved: the *Look* row then shows the changed dot, "Changed here, not saved in the look yet" and, on hover, Reset (= Put back the look as saved); picking another look or Import first asks "Save your changes to <look>?" (Discard them, Cancel, Save; a modal listing the changes). The list's footer has *Save to this look* (Primary, while something changed: a look of the Looks folder is written over; a GShade look is saved in the Looks folder under its name, as Apex writes nowhere else). A shader switched off is saved listed off (`ApexOff=`, ignored by ReShade, not in `Techniques=`). A shader's parameters: each with the control its .fx asks for, in its groups; a player's .fx adds
Advanced *Quality settings (<n>)*, its preprocessor definitions; then the shader's ⋯ menu has the values reset; a shader that cannot run keeps its place in the list as a row with an amber alert icon in the grip's column, an amber line saying what is missing, the ⋯ menu in the other rows' column and *Download*, *Add .fx files…* or a spinner at the row's end, and *Download both* / *Download all* under the list when two packs or more are missing; *Add shaders* at the left and *Save* at the right end the card, *Save as a new look…* is in its ellipsis menu. *Add shaders* opens a modal (search, Kind, groups by source with collapsible headers, "Removed from this look" with *Restore*, then "Downloaded when you add one": a closed group per pack not on this PC, its shaders' *Add* downloading the pack, the group showing the progress; the list's height is what the screen leaves; footer: the online line, *Import .fx…* and *Done*; it stays open for several adds). **Download bar** (`Looks::PacksBar`, drawn by `MainWindow` above the footer on any page, with its height kept free at the page's end and the undo toast above it, right edges aligned): "Downloading <i> of <n> · <pack>" with *Stop* and a progress line, then "<n> downloaded" (or "<i> of <n> downloaded" with the first failure in amber, *Try again*) and *OK*; it clears after 4 s only when nothing failed; its buttons wrap one per line when narrow. **Installed shaders**: **Installed packs** (Lucide `package`; "<n> packs · <size>", *Check again* in the header with its result under it; per pack its name, "<x> of <y> run here · <size>", ⋯ and a trash button; a last quiet row "<n> shaders built into Apex, always available"), then **Your shaders** (`user-round`; the folder button; one row per .fx with what runs or what it needs, *Download* when a pack has the missing header, a trash button; *Import .fx…*). A trash button turns the row into "Remove <name>?" with what the look loses (amber), *Cancel* and a red *Remove* (closed while that pack downloads); the result is the card's quiet line, not the undo toast. Last, **Get more packs** (Lucide `download`; "<n> packs on ReShade's list", a "Search packs" field, per pack its name, "<author> · <n> shaders · <size>", *Download* and ⋯ (Open on GitHub), "Waiting" / "Downloading <n>%" with a spinner while it downloads; left out of the menu search). Developer mode adds *Live counters* to the look card. On the Overview it is the Shaders row (detail: the look's name and cost, "Off" while off). See [looks.md](features/looks.md) |
| IMAGE > Banding Fix (blend) | The Banding Fix card: under the header, a before / after picture (drawn with the draw list, hidden in search: an 8-bit stepped ramp over the ramp as it leaves now, stepped while off or at 0%, grained while on, rounded from the continuous ramp with the High-precision scene) and a one-line caption of the state; while on, the in-card groups *Grain* (Strength) and *Precision* (High-precision scene, with a chip after its label, Active, Starting or Unavailable, and the video memory or the reason in its description); the development build adds the resolves under *Live counters*. See [banding-fix.md](features/banding-fix.md) |
| IMAGE > Ambient Occlusion (contrast) | Scene AO card (groups *How the shade looks*: Strength, Reach, Keep lamp light; *Distance and quality*: Distance, Quality; *Map view*: Also in map view; then Advanced: Fewer directions when far, Steady direction count, Fewer directions in the open) and Sim Occlusion card. Scene AO runs at full resolution; the reduced-resolution and reconstruction controls were removed. See [ambient-occlusion.md](features/ambient-occlusion.md), [sim-occlusion.md](features/sim-occlusion.md) |
| IMAGE > Depth Blur (aperture) | Depth Blur card; mode-specific rows are drawn and searchable only in their mode. See [depth-blur.md](features/depth-blur.md) |
| IMAGE > Edge Smoothing (spline) | FXAA / SMAA controls in two groups, *Method and quality* (Method, its Quality, FXAA Softness and Sensitivity) and *Edges and textures* (Edges from depth, Sharpen textures), and the game-MSAA notice. See [edge-smoothing.md](features/edge-smoothing.md) |
| SYSTEM > Performance (gauge) | One card, no header (the page is its title): groups Camera and lighting, Files and objects, Textures and Sims, Game and scripts. The Lamp lighting card (Classic / Instant (GPU)) is on Lighting > Overview |
| SYSTEM > Lot Streaming (layers) | One card (no header; the page is its title) with *Extended lot detail* (+ *Lot detail distance*), *Keep lot visibility stable* and *Pause lot streaming in map view*, each with the Experimental badge |
| Overview > attention cards | The former Attention page: the game's Edge Smoothing warning card and the old-copy notice, first on Overview while one applies; the welcome's "Fix later" opens Overview |
| TOOLS > Report a problem (bug) | Capture session, Save a capture, Your captures, How to report a problem. See [bug-reports.md](features/bug-reports.md) |
| TOOLS > Developer (wrench) | Developer mode only: tabs Lighting, Performance, Captures, Visual effects, Translations, Tester. Tester holds the always-on parts players have no switch for (fixes, drag measures, caches) and the sub-parts of player options, all on by default; *Restore defaults* turns every one on. See [developer-mode.md](features/developer-mode.md) and [tester.md](features/dev-tools/tester.md) |
| SYSTEM > Display (monitor; first in SYSTEM) | Page "Display", subtitle "Window mode, resolution and frame-rate limit"; one card: Window mode (segmented: Game setting / Window / Borderless / Fullscreen), Resolution (select: Game setting, then the monitor's sizes), Frame-rate limit (select: Off, 30 to 240 fps, the monitor's rate minus 3 "(variable refresh)", Custom; Custom adds a *Custom limit* slider, 20 to 500), In the background (Same limit, 10, 15, 30, 60 fps), Show FPS (switch: a small counter in the top-left corner), Measured (fps and frame-time variation, once the limiter has data); notes when the graphics card refused a mode and when Sims3SettingsSetter's borderless window or limiter is overridden. [Display](features/display.md) |
| TOOLS > Capture (camera; first in TOOLS) | Page "Capture", subtitle "Screenshots and videos with your effects"; tabs Screenshots and Video, one card each. The header shows one status line (the key, the size estimate for videos, "Last: <file>" with a **Show** link once something was saved this session; while recording "Recording m:ss · N MB" in red after a red dot) and one action (**Take one**, **Record** / **Stop**; under the text when narrow). Body, without group labels: Save to (Game / Apex / Other with the folder as its description and an Open the folder icon button; with Other, Folder with Change), Hide game UI, Game sound for videos, Look for screenshots only while a ReShade look is on, Format PNG / JPG or video Quality Smaller / Balanced / Best / Custom, then Advanced (with a summary such as "100% size" or "MP4, H.264") with every other option, the video Look included. While a video cannot start, Record is greyed out and the reason is the Video header's status line, in amber. No on/off switch, not on the Overview. See [screenshots-and-video.md](features/screenshots-and-video.md) |
| TOOLS > Settings (settings) | Tabs **Menu**, **Shortcuts**, **Compatibility**, **About** (below) |

### Settings tabs

| Tab | Cards |
|---|---|
| Menu | **Menu**: Language (select, 220 units), Text size (- / value / + / Reset; 80, 90, 100, 115, 130, 150, 175, 200%), Startup menu hint (`[ui] start_note`). **Settings and maintenance** ("Saving, reset and recovery"): Save now ("Changes also save by themselves after a second"), Enable developer mode, Reset all settings (inline confirmation and Undo; restores features, Picture and every `[ui]` preference; captures, reports and presets stay), Restart Apex ([Graphics recovery](#graphics-recovery)) |
| Shortcuts | **Shortcuts**: Shortcut preset (Letters / Numbers / F keys / Custom, 180 units), Open the menu, Compare with the game, Refresh the lighting, Take a filtered screenshot, Record a video (`[capture.video] record_key`, not in the shortcut presets), Looks on or off (`looks_key`), The other app's key (`[capture.video] external_key`, the only key that may use Win, e.g. Win+Alt+R), note "F10 always hides the game interface"; the capture options themselves are on Image > Capture. **Report a problem**: Recording, Light capture, Lighting snapshot, and Frame Capture in developer mode. **While Apex is open**: Search the settings, Peek at the game behind the menu, Compare the picture without its filters. |
| Compatibility | **Compatibility** card: Game version; Platform (Windows, Steam Deck (Proton), Linux (Proton), macOS (Wine) or Wine); Sims3SettingsSetter Installed / Not installed; DXVK Installed / Not in use (WineD3D) (under Wine without DXVK) / Not installed; Sims 3 Modernization Installed and Sims 3 Performance Patch Installed / Settings to change / Restart the game to apply, each only when loaded (see **Other performance mods** below); RTX Remix bridge Installed (only under the bridge); Features Running / Starting… / Off (old combined build found); on a Steam Deck, a *Steam Deck* group with a note and **Load Performance**, which loads the Performance preset without its lighting part; *Recommended* group while one is missing or the Sims 3 Performance Patch settings should change; an *Optional* group with the RTX Remix bridge (what it does and Download) while DXVK runs inside the game; on Windows, a folded *RTX Remix bridge: how to install* (the steps, the EA app step only under `TS3.exe`, Download and Open Game\Bin) or, once installed, *RTX Remix bridge: how to remove* (removal and where its logs are); Details (the raw S3SS summary and the settings migration note) |
| About | "Apex Radiance for The Sims 3", "Version X" (or "Version X - Developer mode"), a *Credits* group, including the scene update safety contribution by @rodneypantonial, and the folded *Third-party licenses* section |

There is no per-page or per-card reset. Each row with a default shows a changed dot and, on hover, its own Reset
button; Settings > Menu has the whole-mod reset.

## Widgets and conventions

Every card is `PushID(<name>)` + `BeginCard("##Card")` ... `EndCard()` + `PopID()`. Every setting is a row drawn by
`SwitchRow`, `Slider`, `SliderPercent`, `SegmentedRow` or `SelectRow` whose label is its stable id (unique within its
card, with a `##` suffix when two labels read the same, such as `Brightness##Walls`). Search, changed markers and undo
reports hang off these rows. Each page tab's content is its own function in `apex_gui.cpp` (`LampsTabContent`,
`GroundTabContent`, `PictureHeaderCard`, `PictureRows(tab)`, `DepthBlurContent`, `AntiAliasingContent`,
`PerformanceCard`, `MenuTab`, `ShortcutsTab`...), so pages and search results draw the same code. Feature code draws
its own card bodies (`RenderCustomUI`, `Picture::RenderUI(tab)`, the Night Lighting functions in
`patches/night_lighting.h`) and Developer sections.

Rules:

- Main controls visible; tuning in a collapsed **Advanced**; developer tools only on the Developer page.
- Feature switches are inert while features start ("Starting…") or on an unsupported game ("Not available on ...");
  `GetLastError()` shows as an error note; a feature's controls appear only while it is on (Picture's stay visible,
  greyed; search shows them either way).
- The feature description, ending with "Credits: @loinyx", is the hover tooltip of the card title, the card switch and
  the overview name; there are no other visible credit lines.
- Defaults passed to rows come from the code's real defaults (registered setting defaults, `PictureParams{}`, the
  features' `Params{}`, `ApexPatch::IsEnabledByDefault()`), never guessed.
- After adding any option, review the whole menu's organization and run the `apex-menu` audit
  (`perl tools/menu_audit.pl .`).

### Design tokens

All sizes are reference units at 1080p and text size 100%, multiplied by `ApexUi::Unit()` (= `style.FontScaleMain`;
the overlay scales the style by `0.9 * pow(h / 1080, 0.8)` and the text size). Never write a pixel size without `* u`.

| Token | Value |
|---|---|
| Palette (`violet_theme.h`) | The accent follows Apex Launcher's colour theme: the launcher writes accent, accent dark, accent light, the chosen segment and the main button's gradient and ink to `[ui] theme_*` (lightness 0.62, 0.47, 0.86 and 0.29 in OKLCH, the theme's hue and strength), read before the menu is made; without them Amethyst's #7F77DD, #534AB7, #CECBF6, #2A2650 and a plain #534AB7 main button. The main button is the theme's gradient left to right, its words and icon in the theme's ink, a step lighter under the pointer and darker while held. Surfaces are the launcher's neutral greys: window #050505, sidebar #040404, card #111111, border #1F1F1F, selected #1D1D1D, hover #0F0F0F, switch off #2A2A2A, text #FFFFFF, muted #959595; warning #E0A84F, error #E8716B, success #7DBE9A in every theme |
| Disabled | Style alpha 0.5 on the whole row |
| Focus ring | ImGui's nav cursor in accent light, 2 px, rounded like the frame; custom widgets use `InvisibleButton` with `ImGuiButtonFlags_EnableNav` and repaint the cursor above their fills |
| Control heights | Compact 30 (`kControlCompact`), primary 36 (`kControlPrimary`) for profile saving, capture completion, session start/end and the developer confirmation |
| Button geometry | Icon 16 (`kControlIcon`), icon-text gap 6, padding 10 (primary 14); checkboxes 20 |
| Spacing (`kSpace1..4`) | 4 / 8 / 12 / 16; rows `kRowGap` 16 apart with a hairline in the middle; non-row elements keep 8 below a row (12 for a group label) |
| Window and cards | Window padding 12; content 8 x 4; card padding 16 x 12, rounding 16, 12 between cards; window rounding 18, controls 10, popups 12; `CardDivider()` 12 above and below, only when a body follows; 12 under the page title and tab bar |
| Typography | Segoe UI 15 (Bold for titles; ImGui default if missing). Page title 1.3x bold, card title 1.05x bold; descriptions, values, end labels and pills 0.87x muted (`kSmallScale`); group labels 0.8x (`kGroupScale`); sidebar group labels in the regular font, muted, without letter spacing |
| Icons | `kIconSmall` 14 (notes, pills), `kIconMedium` 18 (card headers, sidebar, overview rows); setting rows have no icons |
| Chips | 0.8x text, 6 side padding, 14% fill: muted for GPU cost ("~0.4 ms", tooltip "Measured cost on your GPU per frame"), amber for "Reload save" |
| Changed dot | 3 radius, accent, 6 after the label (after the badge when there is one) |
| Control rows | Sliders and segmented rows put the control on the right of the label in a column of 42% of the row (180 to 280 units), the slider value right of its track in a column at least as wide as "100%" (so every track of a card ends at the same place), when at least 160 units stay for the text; otherwise the control goes under the label. Measure the label/description block before vertical centring; if fewer than 120 units remain for text, the controls move below with an 8-unit gap. Optional measured control height for small chips |

### Components (`ApexUi`, `ui/widgets.h`)

- `PageTitle(title, subtitle)`; `TabBar(id, &tab, labels, n, icons)`: underline tabs (selected = white text and a 2-unit
  accent underline; wraps when narrow).
- `BeginCard` / `EndCard` (always call EndCard); `CardHeader(icon, title, subtitle, tooltip, toggle, toggleEnabled,
  extra, chip)` with `HeaderExtra` for an icon toggle or a hold button (`holdIcon`, `holdTooltip`, `held`); `CardDivider()`.
  `CardStatusHeader(icon, title, status, statusRgb, dot, link, action, actionIcon, kind, enabled)` (Image > Capture):
  one status line (optional dot, optional text link) and one compact button, which moves under the text below a
  160-unit text column; returns 1 for the button, 2 for the link.
- Rows: `SwitchRow(label, v, description, default)`; `Slider(label, v, min, max, SliderOptions)` (format, scale, offset,
  fixed value text, end labels, colour swatch, `defaultValue`, gradient track `trackFrom`/`trackTo` or hue circle
  `hueTrack`); `SliderPercent`; `SegmentedRow(...)`; `SelectRow(label, description, id, current, labels, count, width,
  defaultIndex)` (compact Lucide chevron inside the field); `BeginControlRow(label, description, controlsWidth, icon,
  controlHeight)` / `EndControlRow()` (returns false when search hides it: draw nothing and skip `EndControlRow`);
  `OverviewRow(...)`. Descriptions are always visible. `SliderCommitted()` = released after an edit or its Reset.
  `SetNextRowBadge(text, tooltip, rgb)` puts a chip (amber by default) after the next label, also on control rows;
  `SetNextRowChangedDot(tooltip)` the changed dot without Reset; `SetNextRowUntranslated()` for user data;
  `SetNextRowWarning()` draws the next row's description in amber (Shaders: a doubled effect, a missing shader, a LUT on too).
  `SetNextRowAction(icon, tooltip)` gives the next `SegmentedRow` a one-frame square icon button right of its choices
  (also beside the first line of a vertical list); `RowActionClicked()` reads it. `SetNextRowDefault(changed)` gives the
  next control row the changed dot and the hover Reset; `ControlRowReset()` (between Begin and End) says it was clicked.
  `ColorRow(label, description, rgba, comps, def)`: a control row with a colour swatch and its 0..255 values (widest
  values measured, so the width stays); the swatch opens a colour picker (alpha bar for 4 components) (Shaders: a .fx
  colour).
- `Segmented(id, current, labels, count, tooltips, compact, icons)`: shared width (a vertical list when they do not
  fit); `current = -1` = none selected. The chosen option is a very dark violet (`kSegmentOn`) with white text.
- `BeginDropdown(id, preview, width)`: SelectRow's closed dropdown on its own, for lists built by hand (Shortcuts'
  Key set, the generic setting combos): the preview cut with "…" before the Lucide chevron; ImGui's own arrow is never
  used.
- `BulletLine(text, translate)`: one line of a list, a small muted dot centred on the first line (credits, the game's
  Edge Smoothing notice, a look's unsaved changes); ImGui's bullet is never used.
- `NumberedSteps(steps, count)`: steps as numbered bubbles joined by a thin line (the capture session, How to report a
  problem); a translated step's own "1. " is dropped.
- Icon-only buttons: `IconTextButton("##id", icon, tooltip)` puts the icon in the middle with no text gap (Text size's
  minus and plus).
- `Advanced` is always a card's last row.
- `BeginAdvanced(id, label, summary)` / `EndAdvanced`: hairline (reused when right after `CardDivider`), accent chevron and "Advanced",
  collapsed by default, contents not indented; an optional `summary` (already translated) follows the label, muted
  ("Advanced  ·  MP4, H.264" on Capture). `AdvancedNode` stays for the frame profiler.
- `SectionLabel` and `GroupLabel` share the Overview Lighting heading style above cards: regular Segoe UI at the
  base size, muted text color, no tracking, and identical shared spacing above/below. Card titles retain their hierarchy.
- `CardGroup(text)`: a quiet small muted label that opens a group of rows inside a card (Depth Blur: What stays sharp, How the blur looks, Map view), with the row divider above it.
  `CardGroupToggle(id, text, openByDefault)`: the same label with a small chevron that collapses its group (Shaders: a
  .fx's `ui_category`); in the search results it draws nothing and the group's rows are searched.
- `GroupLabel("Lighting")` (above cards); `IconNote(icon, text, rgb)`: info (Info, muted), warning (TriangleAlert, amber), error
  (TriangleAlert, red), in a 10% tinted box.
- Buttons: `IconTextButton(label, icon, tooltip, ButtonKind)`, `TextButton(label, tooltip, kind, minWidth)`;
  `ButtonKind::Secondary` (neutral, accent border on hover) and `Primary` (accent dark fill). `ControlSizeScope`
  sets compact or primary frame padding for a group and restores it before `EndPopup`. `ButtonWidth` for control
  rows. "Don't show again" stays a text link.
- `IconButton`, `Pill`, `Chip`, `SidebarItem`, `SidebarGroup`, `ToggleSwitch`, `Tooltip`, `MutedText`, `Gap`.
- Search filter `BeginFilter` / `SetFilterCrumb` / `EndFilter` / `FilterActive`; change reports `ReportChange`,
  `SetChangeReporting`, `TakeChange`; drag fade `SliderDragging`, `SetKeepActiveSliderOpaque`.

## Menu behaviour

State lives in `apex_gui.cpp` statics on the render thread unless a `[ui]` key is named; `[ui]` keys go through
`ApexConfig::GetUi` / `SetUi` and are saved a second later. Feature changes go through the features' own paths, so
autosave works as usual.

- **Search:** header field "Search settings" (Ctrl+F hint; Esc or x clears). The search key focuses it while the menu
  has keyboard focus. Every word of the query (case-insensitive) must appear in a row's label or description, in
  English or the shown language. Results are the live controls, each after a breadcrumb link ("Lighting › Ground");
  card headers with a switch become searchable switch rows; collapsed Advanced content is searched; feature bodies are
  searched while the feature is off. Searched, in order (`SearchParts`): the four Lighting tabs, Water & Snow, Banding
  Fix, Color Overview, Color LUTs, Presets, Color Filters, Basic, Tones, Color, Detail, Shaders › Look (the look card's header is the searchable Shaders switch, "ReShade looks and shaders on the game's picture", so "reshade" finds it; shader names and their sliders are searched too), Shaders › Installed shaders, Ambient Occlusion, Depth
  Blur, Edge Smoothing, Display, Capture (Screenshots, Video), Performance, Lot Streaming, Settings > Menu and
  Settings > Shortcuts. Not searched: Overview,
  Developer, Compatibility, About, Report a problem.
- **Changed markers and per-setting Reset:** a dot after the label while the value differs from its default ("Changed
  from the default"); hovering shows a Reset button that restores that one setting through the row's normal change
  path. Sliders compare with a tolerance of 1/10000 of their range. Reset buttons are not keyboard stops.
- **Undo toast:** at the first click or Space / Enter of an interaction, the menu takes
  `ApexConfig::CaptureFeatureState`. Rows, header and overview switches, Reset and "Turn on" buttons report
  "<Label> turned on/off", "<Label> changed" or "<Label> reset" (sliders once, on release). The last report becomes a
  toast at the bottom right with Undo, for 4 s (paused while hovered). Undo applies only sections that differ through
  `ApexConfig::ApplyFeatureState`. Only the last change is undoable, except a group: `ReportChange(text, group)` while
  the toast of that group shows keeps its Undo (the state before the group's first change), replaces its text and
  restarts its 6 s (Shaders: removed shaders, deleted looks); `ChangeGroupOpen` says whether that toast still shows.
  Menu preferences (language, text size, keys,
  sidebar) and the Developer page do not report.
- **Peek:** holding the peek key (default Alt, `[ui] peek_key`) while the pointer is over the menu hides it (opacity
  eased to 0 over about 0.1 s) and makes it inert; the window stays under the pointer, so releasing the key brings it
  back. Not while typing or dragging. While a slider is dragged the window fades to 0.35 and the active row stays opaque.
- **Hold to compare (Color):** the eye button in the Picture header, or holding the picture-compare key (default `B`,
  `[ui] picture_compare_key`) over the menu, calls `Picture::HoldBypass()` and `Looks::HoldBypass()`; Picture and the ReShade look are skipped for 0.15 s after
  the last call and return by themselves. The ReShade look card has its own eye that skips only the look.
- **Hover key capture:** while the pointer is over the menu but the keyboard is not captured, `GuiClient::CaptureKey`
  claims the peek and picture-compare keys (not while typing); the overlay eats their key-down, key-up and character.
  Alt+Tab is handled by Windows first.
- **GPU cost chips:** from `Picture::GpuMs()` and `ApexPatch::GpuCostMs()`; hidden while off, blocked or not yet
  measured.
- **"Reload save" badge:** "Light stairs, railings, columns" (Lighting > Objects) shows an amber chip, tooltip "This
  change shows after you load a save again"; every other Night Lights option applies live.
- **Inline dependencies:** a row or card that needs another option shows an info note and a primary button that turns
  it on (and can be undone): "Turn on Night Lights" (Lighting tabs, Lamp Glow, Water Reflections), "Turn on Depth Blur"
  (Water Reflections), "Turn it on" / "Turn both on" (Lighting > Objects ground options, Snow). The game's own
  anti-aliasing is a game option and stays a plain note.
- **Keyboard:** `ImGuiConfigFlags_NavEnableKeyboard`; arrows and Tab move, Space / Enter toggle and press, sliders
  adjust with the arrows after Space / Enter. Esc (menu focused, no field active, no key being recorded) clears the
  search, else closes the menu.

## Shortcuts

All Apex shortcuts are intercepted by the overlay before the game sees them. Shortcut presets switch the main keys
together and are separate from the settings presets on the Presets page (`[ui] hotkey_preset`: `letters`, `numbers`,
`fkeys`, `mine`; shown as Letters, Numbers, F keys, Custom). A missing preset means F keys. Selecting a preset is explicit and clears per-action overrides; opening Settings never changes a saved key. Recording a key on a row
switches the preset to Custom, which keeps the previous preset (`[ui] mine_base`) as the fallback for unchanged actions.

| Action | TOML (`[ui]`) | Letters | Numbers | F keys |
|---|---|---|---|---|
| Open the menu | `toggle_key` | Ctrl+Shift+R | Ctrl+Shift+1 | Ctrl+Shift+F11 |
| Compare with the game | `compare_key` | Ctrl+Shift+T | Ctrl+Shift+2 | Ctrl+Shift+F10 |
| Refresh the lighting | `refresh_key` | Ctrl+Shift+G | Ctrl+Shift+3 | Ctrl+Shift+F9 |
| Light capture | `probe_key` | Ctrl+Shift+V | Ctrl+Shift+4 | Ctrl+Shift+F7 |
| Lighting snapshot | `diagnostics_key` | Ctrl+Shift+B | Ctrl+Shift+5 | Ctrl+Shift+F8 |
| Recording | `recorder_key` | Ctrl+Shift+X | Ctrl+Shift+6 | Ctrl+Shift+F6 |
| Frame Capture (developer mode) | `frame_capture_key` | Ctrl+Shift+F | Ctrl+Shift+7 | Ctrl+Shift+F5 |

Not part of the presets:

| Action | TOML (`[ui]`) | Default |
|---|---|---|
| Take a filtered screenshot | `screenshot_key`, `screenshot_folder`, `screenshot_custom_folder`, `screenshot_hide_game_ui` | `F8`, `game` (or `apex`, `custom`), hide UI on (a saved bare letter/digit falls back to the default) |
| Search the settings | `search_key` | Ctrl+F |
| Peek at the game behind the menu | `peek_key` | Alt |
| Compare the picture without its filters | `picture_compare_key` | B |
| Looks on or off | `looks_key` | Ctrl+Shift+L |

A per-action key of vk 0 means "use the preset", so older files keep working. Compare turns Night Lights, Ambient
Occlusion, Depth Blur, Edge Smoothing, the ReShade look and Picture off and back without saving, with a notice while off. Refresh runs
`NightLighting::RefreshAll` (terrain, rooms, lots and object rigs).

Recording a key (`ChordProblem`) waits until held keys are released; Esc cancels; recording stops when the editor is not
drawn. Refused: Esc; bare F10 (the game's interface toggle); Windows and Apps keys; bare Insert (Sims3SettingsSetter's
menu); Ctrl+Shift+C (the cheat console); Alt+F4 and Alt+Tab; modifiers on the hold rows (peek, picture compare); bare
letters, digits, Space, Enter, Backspace, Delete, Tab and arrows except on the hold rows; duplicates
("Already used by: <row>"). Key chips are at least 150 units wide (`KeyChipWidth`).

Passthrough: bare F10 down and up always reach the game, even with the menu open. After Ctrl+Shift+C opens the game's
cheat console, no Apex shortcut fires until Enter, Esc or Ctrl+Shift+C closes it; the guess also ends on focus loss,
when the Apex menu opens, on a world change or after 30 s without typing. The game's own C screenshot is never intercepted.

## Presets

The Presets sidebar page ("Save your setup and switch between them") sits immediately below Overview. My presets
(saved by the player) precede Apex presets (built in, `apex_presets.cpp`; no file, no Delete). The menu says
"preset" everywhere; the folder, the files, the `[ui] profile_shortcuts` key, the log lines
and the code (`SaveProfile`, `ReadProfile`) keep the older name "profile". A preset holds parts of the setup in
`Documents\...\Apex Radiance\Profiles\<name>.toml`.

| Bit | Part | Contents | Default when saving |
|---|---|---|---|
| 0 | Lighting | `NightTerrainRelight`, `SplitLevelGroundLight` (Night Lights, Every-Story Ground Light, Water & Snow) | Checked |
| 1 | Color | `[qol]` Picture and `SceneDither` (Banding Fix) | Checked |
| 2 | Depth Blur | `DepthBlur` | Checked |
| 3 | Edge Smoothing | `EdgeSmoothing` | Checked |
| 4 | Reserved | Former window mode; unused so later bits do not shift | - |
| 5 | Performance | Every switch of the Performance page (the 15 of Overview's Performance row) and the lamp lighting mode (`lampLightingMode`, saved in Night Lights' table) | Checked |
| 6 | Shortcuts | `[shortcuts]` (menu key, shortcut preset and its Custom base, action keys, search, peek, picture compare, and the screenshot key, its folder and Hide game UI) | Unchecked |
| 7 | Ambient Occlusion | `AmbientOcclusion` | Checked |
| 8 | Developer | `[developer]` ([developer-mode.md](features/developer-mode.md#profiles)) | Unchecked; shown only when developer mode is requested or active |
| 9 | Capture | `[capture]` (Image > Capture: screenshot and video options), without the custom video folder and the file counter, which keep their current values when applied | Unchecked |
| 10 | Shaders | `Looks` (Image > Shaders: the look, its strength and your changes) plus `packs`, the names of the packs the look needs (written by `CaptureProfileState` from `Looks::NeededPacks`). A `Looks` table without `packs` comes from a 3.3.0 development build, whose Color part carried it: it is kept when Color or Shaders is applied | Checked |

Parts are shown in the order Lighting, Color, Shaders (Lucide `swatch-book`), Ambient Occlusion, Depth Blur, Edge Smoothing, Performance, Shortcuts,
Capture (Lucide `camera`), Developer, in a two-column grid (icon and label left, 20-unit checkbox right) that falls back to one column when
translated labels do not fit.

- A simple toolbar contains Save current, Import, Export and Open the presets folder, without an enclosing card or repeated descriptions.
  It wraps buttons when the available width is narrow. Save current is violet. All preset
  buttons, including modal footers and the folder action, use the compact 30-unit size, matching Apply.
- Save current, Import, Export and Apply use native Violet modals: the existing card header, Lucide icon picker,
  name field, category grid, notes and footer buttons. Shortcuts, Capture and Developer start unchecked. Names keep their
  original spelling. Save asks before replacing an existing preset; Import requires a new name.
- Export keeps the source, name and category checklist visible in the original single form. Label-to-field and
  section spacing use shared tokens; the icon selector, name input and footer retain the compact shared size.
  Export uses current settings or an existing preset. If the selected Color part references a LUT, the output is one
  ZIP containing `profile.toml` and `LUTs/<filename>`, including a currently disabled LUT; a `looks:` or `gshade:` look
  of the Shaders part adds `Looks/<filename>` and the exported reference becomes `looks:<filename>`. When the look uses
  the player's own files (Apex Radiance\Shaders\Shaders and Textures), a checkbox "Include my own .fx files"
  (unchecked) adds them as `Shaders/Shaders/<name>.fx|.fxh` and `Shaders/Textures/<image>`: the .fx files the look
  names, the .fxh they `#include` and the textures they name (`source = "..."`), at most 64 files, 2 MB per .fx/.fxh and
  16 MB per texture. Otherwise it is a `.toml`. The native file picker runs outside the render thread.
- Import accepts legacy `.toml` or an unchanged ZIP exported by Apex. The ZIP uses stored entries, not compression;
  imports reject other archive layouts, traversal, unsupported entries and failed checksums. The preset is saved in
  `Profiles`, the LUT in `LUTs`, the look in `Looks`, shader files in `Shaders\Shaders` and `Shaders\Textures`. Identical LUT, look or
  shader bytes reuse the existing file; a different file with the same name gets a numbered suffix (for a LUT or a look the
  preset reference changes with it; a renamed shader file is not referenced by the look). Existing presets and files are
  never overwritten by import. After the import, packs the preset names that are on ReShade's list and not downloaded are
  offered in a note card "Imported: <preset>" / "This preset uses shaders from <packs>, which you don't have yet" with
  *Download …* and *Not now*, on the Presets page and on Shaders > Look.
- Ellipsis menus share the identified action popup: the preset/filter name appears in a muted header above a divider;
  actions are full-width compact rows with aligned Lucide icons and text, without individual button borders.
  Preset menus use this component, including disabled actions and keyboard navigation.
- Each library row has Apply and an ellipsis menu (also on right-click): for personal presets Update with current
  setup and a divider, then Assign/Change shortcut and Remove shortcut, a divider, then Export and Delete. A matching
  preset shows a success-green "Applied" chip after its name; the last applied one, once changed, shows the changed dot
  ([presets.md](features/presets.md#settings)). An assigned shortcut shows as a tag left of the ellipsis; its modal uses the
  native card header, a full-width read-only key field and right-aligned Cancel then Save
  ([presets.md](features/presets.md#shortcuts)). Apply applies every part the preset has except Shortcuts, Capture and Developer in one click (a preset with only those opens the category modal); "Apply some parts…", first in the ellipsis menu, opens the category modal. Import can
  optionally apply the imported settings after saving. Developer activation still requires its existing confirmation.
- Applying = `ReadProfile` + `KeepProfileParts` + `ApplyFeatureState` (live, autosaved), log
  `[Menu] Profile loaded: <name> (parts 0x..)`, and the undo toast "<name> applied". Names are sanitised
  (`SanitizeProfileName`: allowed characters only, no leading, double or trailing spaces, Windows device names refused);
  files whose names do not survive it are not listed. Retired `[display]` sections are ignored.

## Generated folders

`Profiles`, `LUTs`, `Looks` (created on first use), `Captures` and `Screenshots` keep their existing paths; internal profile keys and part bits are
unchanged. Player settings and logs stay at the root so older builds and report tools remain compatible.
Developer mode writes its per-session files (`MemoryAnalysis`, `GameplayMemory`, `GameCategories`, `AddressOwners`,
`LotLoadAnalysis`, `RoomLampProbe`, plus the `calib_*.bmp` map comparisons) to `Diagnostics\`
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
2. with Night Lights on, `NightLighting::WorldLive()` as well;
3. then 3 s of continuous readiness.

Returning to a loading screen closes the gate again. Depth Blur also defers its pass while the loading UI is attached.

**Startup hint.** Once the menu is available, a top-center pill shows the logo and "Apex Radiance is ready · press <menu
key>" for 8 s on screen (each frame counts at most 100 ms, so a stall does not use it up); opening the menu ends it.
`[ui] start_note` (Settings > Menu > Startup menu hint, or "Show the startup hint next time") turns it on or off.

**Welcome page.** On a new installation (no `[ui]` table yet), the first menu open shows "Welcome to Apex Radiance"
in place of the page: a **Starting profile** card lists the Apex presets (with a Steam Deck recommendation for
Performance there). Clicking one applies it at once, without its Shortcuts and Developer parts, so the game behind
the menu shows it; **Keep my settings** puts back the earlier settings, **Continue** keeps the choice with an Undo
toast. When an Attention item applies, a second step, "Before you play", lists it with **Back**, **Fix later** (opens
the Attention page) and **Start playing**. The first draw sets `[ui] start_profile_done` (a `[ui]` table without the key
counts as done), so the page is shown once; opening another page from the sidebar ends it and keeps a previewed preset with
Undo. Legacy `[ui] welcome_done` and `key_chosen` are kept but unused.

**Room to save question.** Once per installation, the first time the menu is available after the public test
instructions and the welcome page (a new installation or an update to a version with the question), a card at the
notices' top-center anchor asks "Keep Room to save on?" with the menu closed. It is 700 units wide at most, with a
64-unit Save icon compartment like the notice pills, the question in bold, one paragraph (Error 12 in long sessions, the
128 MB kept free and handed back before each save, nothing on screen changing), the place to change it later and
**Turn it off** / **Keep it on** (primary), right-aligned; the note moves above the buttons when a translation does not
fit beside them. The overlay takes the mouse only over the card (`Overlay::SetInteractive`); keys and every other click
stay the game's. Either answer sets `[ui] room_to_save_asked`; Reset all settings keeps it. It is not shown when Room to save is already off. It waits while the menu is
open, while a capture or a startup banner shows, and where Room to save cannot run (game builds other than Steam 1.67.2)
([room-to-save.md](features/performance/room-to-save.md)).

**Other performance mods.** Apex shows Sims 3 Modernization (`ts3native.asi`) and Sims 3 Performance Patch
(`Sims3Performance.asi`) in Settings > Compatibility when they are loaded (`framework/s3pp_settings.cpp`). With both
loaded and `ShortWaitSpin` or `ThreadStackDiet` set to 1 in `[Patches]` of `Sims3Performance.ini` (read once, at the
first look), the Sims 3 Performance Patch row shows Settings to change with an amber triangle, and the RECOMMENDED group
(also on the Overview card) explains why: Sims 3 Modernization's author recommends both off, since spin keeps the CPU
busy while Sims' routes are planned and, with route planning on Sims 3 Modernization's worker thread, can freeze the
simulation for minutes. **Turn off** copies the file to `Sims3Performance.ini.apex-backup`, then writes 0 in
those two values only (every other byte stays, through a temporary file); **Open Sims3Performance.ini** opens it in the
text editor. After the change the item and the row say to restart the game, since Sims 3 Performance Patch reads the
file only at start; a failed write shows how to change it by hand (from the question, the menu opens on that tab). Once per installation, after the Room to save
question, the same choice is asked with the menu closed in the same card layout (Gauge icon, "Turn off Short Wait
Spin?", **Not now** / **Turn off**); either answer sets `[ui] s3pp_spin_asked`, which Reset all
settings keeps. Apex never changes the file without that click.

**Sims3SettingsSetter's uncompressed textures.** Under the RTX Remix bridge (`framework/s3ss_textures.cpp`), when
Sims3SettingsSetter is loaded and Uncompressed Compositor Textures or Uncompressed Sim Textures is on, either in
`S3SS.toml` (`[patches.UncompressedLotTexturesPatch]` / `[patches.UncompressedSimTexturesPatch]` `enabled = true`) or in
the game code now (switched in S3SS's menu during play, saved or not), the RECOMMENDED group shows a Sims3SettingsSetter
item and a card asks "Turn off uncompressed textures?" with the menu closed (Gauge icon, **Not now** / **Turn off**). The
textures are 4 to 8 times bigger and every upload is copied to the bridge's 64-bit process, so the camera stutters.
**Turn off** copies the file to `S3SS.toml.apex-backup` and writes `enabled = false` in those two sections only (every
other byte stays, through a temporary file); S3SS reads the file at start and writes it only when its own menu saves, so
the item then says to restart the game. The card is asked once: either answer sets `[ui] s3ss_textures_asked`. When
both options are off (in the file and in the game code) that answer is forgotten, so turning one on again, in the file
or in S3SS's menu during play, brings the card back once. The item stays in Settings > Compatibility while they are on. Apex reads the two code sites once a second
and the file when its time stamp changes; it never writes the game code there. Offline checks: `tools/s3ss_textures_test`.

**Notices.** Capture, recording, comparison and startup pills share one top-center anchor 20 scaled units below the top,
one at a time: capture or recording first, then compare, then the startup hint. Startup banners suppress routine
notices, and captures hide them in their screenshot. Each pill sets its width from the measured text before `Begin`, so
the full text stays on one line; icon pills are 44 units high with a 48-unit icon compartment, a 20-unit icon, a subtle
separator, a 14-unit gap and an 18-unit right inset. They enter over 140 ms with a small downward fade and leave over
120 ms (alpha and position only).

| Icon | Used for |
|---|---|
| Activity (red, pulsing) | Recording in progress ("Recording N s · press <key> to stop") |
| Crosshair | Light capture and pointer aiming |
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

Click the version in the menu footer to open the latest eight releases, newest first, in a scrollable list. The popover
has a header (gift badge, "What's new", "You have version X, released DATE"); the newest release is open on a card and
marked Installed, each older one is a row with its headline (cut with an ellipsis at the row's end), or for a version
without one a coloured dot and a count per kind ("2 fixed"), that opens on a click.
Every release is a box with a soft outline (around its whole card while open); hovered, a closed one fills a step
lighter, the outline strengthens and the chevron lights (the popover's background is the menu's hover colour, so the
usual hover fill would not show). The popover is as tall as its content, up to the room above the button (at most
560 units), and its bottom stays put, so opening a release grows it upwards; past that only the release list scrolls,
with the menu's thin scrollbar inside the padding, clear of the rounded corners and of the cards; the popover itself
never scrolls. Its height is the header, the list's content and the footer measured apart on the frame before (not
its own content, which depends on its height), so it is laid out unseen for its first three frames (at alpha 0.001:
ImGui skips a window whose alpha is 0) and then rises in over 0.16 s at its final height; a release opens and closes
with a 0.22 s height change while its text fades in. An open release shows its headline, then its highlights as bold
bullets, then "All N changes", folded when it has highlights: every line grouped under its area's name in violet (the
text before ": ", or a full-width colon in CJK; lines without an area last), each line led by a small tinted tag, New,
Better or Fix. The footer reads "The last 8 versions" beside See all versions.

**After an update** nothing pops up over the game: the version in the footer shows a dot until What's new is opened,
which sets `[ui] changelog_seen` (a new installation marks the newest version as seen: no dot).
The release heading comes from `apex_changelog.cpp`; the footer comes from `apex_version.h`. Keep the newest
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
  Depth Blur), `tr_lighting.cpp` (Night Lights, Water & Snow), `tr_features.cpp` (performance features, framework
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

Long translations (German or Finnish compounds, CJK without spaces): labels, descriptions, notes, page, section, card and
profile titles wrap (ImGui breaks a run without spaces at the line's end). Texts in a box of fixed width (tabs,
segments, pills, buttons, sidebar items, group labels, the Advanced row, chips, slider end labels, the dropdown's
chosen item) are drawn whole when they fit, which is always the case in English, and otherwise end with "…" and show
the full text on hover. A tab or pill is never wider than its line, a button never wider than its window, chips and
pills at most 16 em.

## Copy guidelines

- American English, friendly and plain: say what the player will see, not how it works. No jargon outside the
  Developer page (no "per-pixel", "lightmap", "shader", "depth", "bridge", "rig", "story").
- Vocabulary: **lamps**, **lots**, **street**, **ground**, **brightness** (strengths, shown in %), **upper floors**.
  "Night Lights" is the feature name everywhere; "Lighting" is only its page.
- Sentence case for labels, tabs and buttons ("Street lamps light lots"); Title Case only for page and card titles
  ("Ground & Lots", "Lamp Glow").
- Labels: at most about 32 characters, no final period, positive (a switch says what turning it on does).
- Descriptions, notes and tooltips: one short sentence, ideally at most 60 characters (never more than about 90), no
  final period; join two ideas with a semicolon.
- Values: % or named steps (Near / Medium / Far, Low ... Ultra) instead of raw numbers; signed amounts as "+25".
- Notes that point elsewhere name the place: "(Ground tab)", "(Lighting page)", "(Options › Graphics)".
- Prose blocks keep full sentences with periods: feature hover descriptions (ending "Part of Apex Radiance. Credits:
  @loinyx"), the recommendation texts, the startup banners and the credits.

## Icons

Lucide icons (ISC License; license `third_party/lucide/LICENSE`, source SVGs `third_party/lucide/icons/*.svg`),
credited in Settings > About.

- `ui/lucide_data.h`: each icon's SVG elements as data (path `d` strings, circles, rects, lines, `filled` dots). No
  build step: to add one, copy its elements from the `.svg`, append it to `kIcons` and to `ApexUi::IconId` in the same
  order (a `static_assert` checks the count). Ten icons (search, undo-2, chevron-left, chevrons-left, chevrons-right,
  check, gauge, eye, bookmark, trash-2), and later package and library (Image > Shaders), were entered by hand from Lucide's published icons; if one looks off, replace
  its data from the downloaded `.svg`.
- `ui/icons.cpp`: paths are parsed on first use (M L H V C S Q T A Z, absolute and relative; arcs by the SVG
  endpoint-to-centre conversion), flattened to polylines in the 24x24 viewBox and cached. Drawing uses
  `ImDrawList::AddPolyline` with thickness 2/24 of the size (at least 1 px), round caps and joins as small filled
  circles, `AddCircle`, `AddRect`, `AddCircleFilled`. No texture, render thread only.
- API: `DrawIcon(dl, id, pos, size, color)`, `Icon(id, pos, size, color)`, `InlineIcon(id, size, color)`,
  `IconLabel(id, label, color)`.

## Credits (Settings > About)

"Apex Radiance by @loinyx."; "Sims3SettingsSetter by sims3fiend: project origin and framework reference."; "FXAA 3.11:
Timothy Lottes (NVIDIA)."; "FidelityFX CAS: AMD (MIT)."; "Upper-floor ground light: Arro's technique, adapted in Apex
Radiance."; "Lot Streaming and the daytime bloom fixes: research and code by @idavidveiga."; "Thanks to @boringbones
for testing every build."; "Looks and Capture: contributed by @ModestPixels."; "ReShade shaders in Looks: CeeJay.dk
(SweetFX), bacondither, prod80, AMD (FidelityFX CAS), Daodan317081 (RetroTint)."; "ReShade FX compiler: crosire (BSD-3-Clause)."; "Shader packs: downloaded from their authors' GitHub, under each author's licence."; "RTX Remix bridge: NVIDIA (MIT), ported to The Sims 3 by dalexlol and alexvixell35-stack in
sims3-modernization; DXVK by Philip Rebohle (zlib)."; "Libraries and licenses: Dear ImGui (MIT), Microsoft Detours (MIT), toml++ (MIT), SMAA - Jorge Jimenez et
al. (MIT), miniz (MIT), Lucide icons (ISC)." Under them, a folded *Third-party licenses* section shows the full licence texts of
the ReShade shaders (`third_party/reshade_shaders/reshade_licenses.h`, from `LICENSES.md`) and of the ReShade FX compiler
(`third_party/reshadefx/reshadefx_license.h`) and of miniz (`third_party/miniz/miniz_license.h`) as wrapped muted text under wrapped titles, untranslated.
Arro's technique is also credited in the README. Functional notices about official
S3SS's own fix ("Already handled by Sims3SettingsSetter (its Split-Level Lighting Fix is on)") are shown where relevant;
Sims3SettingsSetter also appears in compatibility notices, detection, the recommendation card and the settings migration.

## Graphics recovery

Settings > Compatibility > Recovery uses the existing card header and compact action button. Restart Apex queues resource recreation on the graphics thread while retaining settings; the pending label is visible until Present consumes it. This action does not uninstall the mod. See [graphics recovery](features/graphics-recovery.md).

## Public test instructions

Numbered public experiments show the full version and translated test name in the footer. Once the menu becomes
available, an unacknowledged test opens the menu and its instructions modal automatically. Continue records the full
version in `[ui] test_build_seen`; a restart of the same build does not repeat the notice. A newer test version shows
its own notice. Reset all settings preserves this acknowledgment. The version button reopens the test instructions;
stable release notes keep their existing behaviour in other builds. Captures and startup conflict banners defer the
automatic notice. Instructions use a scrollable body and a fixed primary Continue action at all supported text sizes.
Instructions name the current checks, including stair openings and closed floors in the lighting-guard revision.

## See also

- [Validation](validation/ui.md)
- [History](history/ui.md)
- [Report a problem](features/bug-reports.md), [Developer mode](features/developer-mode.md)
