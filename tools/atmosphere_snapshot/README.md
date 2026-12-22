# Atmosphere snapshot

Native PNG pictures of World > Atmosphere as the menu draws it, to review its design without the game. Each picture
is the whole menu window (header, sidebar, page, footer), as tall as the page, so nothing is scrolled away.

    powershell -ExecutionPolicy Bypass -File tools/atmosphere_snapshot/run.ps1 [-OutDir <folder>] [-Only <name part>]

`-OutDir` defaults to `%USERPROFILE%\Projetos\Apex Radiance\Backups\design-5.0.0\renders`; `-Only sun-` (or `-pt-`,
`hub-changed-en-560`) draws only the pictures whose names contain it. A full run builds and draws 344 pictures in
about 20 seconds. It needs Python 3, the static x86 vcpkg packages (`vcpkg_installed`) and Visual Studio 2022 with C++.

## Pictures

`<page>-<state>-<language>-<window width>.png`

- pages: `hub` (the Style card and the parts), `overall`, `sun`, `sky-clouds`, `weather`, `fog`, `water`, `night`,
  `lamps`, `shadows`, `through-the-day` (By hour and weather: Daylight, Clear, opened from Sun)
- states: `default` (every setting at its default, Atmosphere on, a world loaded by day, Seasons installed),
  `changed` (a built-in style with three edits, Sun Shadows off its defaults), `off` (changed, Atmosphere and Sun Shadows off), `noworld`
  (changed, no world loaded), `style` (Lamps only: a style with its own lamps and one lamp kind edited) and `game` (Sun and
  Overall look only: the game's own light, unedited, which has no sun glow and no daytime glow)
- languages: `en` and `pt` for every page
- widths: `560` (the menu's default window) and `400` (its smallest)
- By hour and weather's other views, `default` and `changed` only: `through-the-day-<view>-<state>-…` with views
  `sky-sunset`, `sky-sunset-fine` (Fine-tune open on Horizon), `light-fine` (on Sunlight), `-none` after either (no point
  picked), `water-sunset-fine`, `clouds-dawn-fine`, `water-sunset-few` (changed: the water's Clear curve edited down to
  seven points, so the graph shows them all), `clouds-dawn`, `water-sunset`, `sky-night` and `light-night` (Night light, at Night; `SkyLight::ShowHours`);
  `sky-sunset-hover` and `sky-sunset-fine-hover` rest the mouse on the picture's sky and on the graph (the spot is the
  560-wide window's; at 400 the same place of the page), drawing the hover and the graph's tooltip
- Fog's Advanced, `default` and `changed` only: `fog-advanced-…` (open) and `fog-picked-…` (Partly cloudy, Day picked), `fog-picked-night-…` (Stormy, Night picked), `fog-night-all-…` (All weathers, Night picked: the link to Night;
  `SkyLight::ShowPick`), opened through `ApexUi::FocusRow` and drawn once its pulse is over

- The header and its menus, `default` and `changed` only, opened as the player does: `<page>-more-…` (the header's ⋯
  clicked: the mouse on it, pressed, released), `<page>-held-…` (the hold eye held down, `changed`), `<page>-tip-…` (the
  mouse resting on the ⋯: its tooltip, `changed`); on the hub `hub-stylemenu-…` (the Style card's ⋯) and
  `hub-itemmenu-…` (the style list open, a style of the player's ⋯ open; the style is written to Sky styles for the
  picture and removed after it)

Rect checks: every picture with a drill-in header measures it (`ApexUi::Probe`): back, hold and ⋯ are one
`kHeaderButton` square each, centred on the title block, `kSpace2` apart, the right-most on the cards' right edge (every
bordered card of the page), the title and its sentence `kSpace3` clear of them. Every open action menu is measured too:
inside the window by `kSpace2`, one icon and one text column, equal rows of at least `kMenuRow`, each icon centred on its
row (a wrapped label: on its first line), each label inside its row, the menu `kSpace1` under (or over) the button it
hangs from and on that button's side. Every tooltip, menu, list and popover shown in any picture stays inside the
window by `kSpace2`. A failed check prints a `RECT` line and the run ends with exit code 1.
- The micro-interactions, `changed` only, after the page settled: `sun-hover-…` and `lamps-hover-…` (the mouse on a
  changed row: its "↺ Style"), `sun-snap-…` and `lamps-snap-…` (a drag let 2 % from the style's value: it sits on it,
  the value amber), `sun-toast-…` (a drag let go: the toast with Undo), `lamps-twice-…` and `sun-twice-track-…` (a
  double-click on the label, or two clicks on the track), `sun-keys-…` (Right, Shift+Left, Home) and `hub-back-…` (Back
  from Sun: its hub row lit). Each checks what it shows through `ApexUi::ProbeSlider`: the Reset on the label's line
  inside the row, no row or track moved by the hover or the drag, the value on the style's and tinted, one undo step per
  gesture with its toast, the steps of the keys; a failed check is a `FAIL` line and the run's exit code

A `WARN` line names a picture whose frame raised an ImGui error (the production code's, as the game's log would
show it); the picture is still written.

## What is real

`extract.py` copies out of `apex_gui.cpp` the Atmosphere hub and pages, their helpers, Sun Shadows' card and the
window's header, sidebar, version button, footer and undo toast; it stops when a part it copies moved. `snapshot.cpp`
lays them out as `MainWindow` does (extract.py checks the sizes it copies). `features/sky_light.cpp`, `sky_style*.cpp`,
`sun_shadows.cpp`, `patches/night_terrain_relight_patch.cpp` (Moonlight and Night color), `framework/patch_base.cpp`,
the widgets, theme, icons, Segoe fonts and every translation table are compiled as they are. The CPU rasterizer is
the Report fixture's (`tools/report_check/menu_253_check.cpp`), on ImGui 1.92 textures; WIC writes the PNG.

## What is not

- The game: `fixture.cpp` points the WorldManager global at a small fake world (active, by day); its curves are
  a built-in style's keys standing in for the game's own, its sky values are zero. Features are switched on without
  installing their hooks. Night Lights keeps its built-in settings.
- `stubs.cpp` answers the few game-facing calls the pages make while they draw (paths into the run's own folder,
  the game version, hooks registered at start-up). Everything else the compiled features link to becomes an
  autostub (`run.ps1` writes `autostubs.cpp`): calling one stops the run with its name and the call stack, so a new
  dependency of the pages shows instead of drawing wrong. Give it an answer in `stubs.cpp`.
- No D3D9 device: the style's sky pictures are not drawn; the logo samples `ui/logo_data.h` directly.
- No mouse or keys but the hover, header and micro-interaction views, no focus; the open popups are the views above; the drill-in slide and the hub row's light are drawn once settled (the `hub-back` view: the light still on); By hour and weather's other weathers are not drawn.
- The run's Documents and Apex folders are `<BuildDir>\home`, made fresh each run; the player's are never read.
