# Apex Launcher: design system

How the launcher looks, and where each part of the look is defined. Code: `installer/ApexSetup/Design/`.

## Parts

| File | Holds |
|---|---|
| `Tokens.cs` | Distances (`Space`), corners (`Radius`), text sizes (`TextSize`), control sizes (`Size`), times (`Motion`) |
| `Themes.cs` | The colour themes (`Theme.All`) and every colour of a theme in dark and light (`Palette`) |
| `Oklch.cs` | Colours by lightness, strength and hue; WCAG contrast |
| `DesignSystem.cs` | Puts a theme into the app: App.xaml's brushes and the controls' own accent keys, changed in place |
| `IconTile.cs` | The icon at the start of a row or a card |
| `Parts.cs` | The pieces a screen is made of |
| `Dialogs.cs` | The one shape of every dialog |

`App.xaml` declares the brushes (`Apex<Name>Brush`); their written values are what a Windows contrast theme keeps. Code
reads a brush with `Res("ApexCardBrush")` and a colour with `Tone("Card")`. A screen has no colour, distance or text size
of its own.

## Colour

- Surfaces, lines and texts are neutral in every theme. Colour is only in what stands out: the main button, a switch that
  is on, the selected place, links, warnings and errors.
- A theme is the two or three stops of its gradient. The main button, a switch, a checked box and the mark of a choice
  wear the gradient; the ink on it is the one with at least 4.6:1 of contrast on every stop.
- Dark and light follow Windows, or stay as chosen in Settings (`LauncherSettings.Mode`). The theme is
  `LauncherSettings.Theme`; `windows` follows Windows' accent.
- To add a theme, add a line to `Theme.All` and its name to the translations.
- The in-game menu wears the same theme, dark or light. `Palette`'s colours go to the menu's design tokens through
  `MenuColours` (`Themes.cs`), which flattens the translucent ones over the card and writes them as `[ui] theme_ui_*` in
  `ApexRadiance.toml`; the menu's side is in [ui.md](ui.md#design-tokens). A new token needs both sides.

## Space

| Where | Value |
|---|---|
| Page margin | 32 |
| Title to the line under it | 4 |
| Head to body | 24 |
| Between sections | 32; a section's title to its content 12 |
| Card padding | 20, the same on its four sides |
| Cards side by side or stacked | 12 |
| Row | at least 68 high, 20 at both ends, icon tile 40, 16 to the words |
| Install card | 900 wide and up to 680 high at every step; the side with the logo and the steps 280, 32 inside, footer 72 |

Something in a corner of a card stands as far from the top as from the side.

## Parts

A new screen is made of the pieces in `Design/Parts.cs`. A shape drawn twice becomes one of them. The `apex-launcher-ds`
skill (`.claude/skills`, `.agents/skills`) is the checklist for designing and reviewing a screen with them.

| Part | For |
|---|---|
| `Parts.Icon`, `IconBoxed`, `Ghost` | an icon alone (32), the bin of a footer (40), any button with no fill of its own |
| `Parts.OverPicture` | a round button in a picture's corner |
| `Segmented` | two or more choices of one thing, one of them on; `Paint` gives it the ink of a board |
| `ChoiceList` | one choice out of a few, each with a sentence, as rows in one card with the round mark on the right |
| `Parts.SidePanel`, `PanelOf`, `FillFoot` | the rounded panel at a screen's side: mod details, picture, Customise |
| `Parts.Card`, `Title`, `TitleText`, `Heading` | a card in a panel, its title and line, a section's heading |
| `Parts.Chip` | what something is; amber only for what has to be seen |
| `Parts.QuietField` | a value that can be typed over |
| `Parts.SearchField` | a search in a dialog or panel: the search icon inside, one border that takes the accent on focus (as the Mods page's search) |

What is pressed takes `Fill`, `FillOver` and `FillDown`, and `Clear` at rest with no fill: one ink at four strengths, so a fade never
flashes. `DesignSystem.Into` gives them to every button, box and field; a screen does not set them.

`ApexSetup.Tests/DesignTests.cs` reads the screens' source: an icon outside Lucide and Windows' `Transparent` fail, and text sizes,
corners and colours off the scale may only become fewer.

## Dialogs and messages

- `MainWindow.ShowDialog` gives every dialog its shape (`Dialogs.Dress`): an icon tile and a title of 20, the words at 14, three
  widths (440, 560, 680), buttons 40 high at the right with the one that goes on last. A dialog says its icon in `Tag`, with `!`
  before it for what needs care; the keyboard starts on Cancel when the action deletes.
- A body that can be taller than the window goes in `DialogScroll`: it scrolls inside the dialog, its bar in a gutter of
  its own. Make it fit first (a `Segmented` instead of a choice list, rows in two columns); the scroll is the fallback.
- A message (`SetInfo`) is a neutral card with a Lucide icon in its tone. What came of an action floats at the bottom of Mods and
  Saves: a success goes by itself after 7 s, what can be undone and the rest stay until they are closed.
- Menus, tooltips and lists that open share one surface; a field is 36 high, its label at 14 above it.
- A page with nothing in it says so with an icon and one line (`Empty`, `EmptyPlace`).

## Words

A title is a noun, a button an action. A line under a title is one sentence with no final period. One word for one thing:
turn on and off, choose (one), select (several), delete (gone for good) and Move to the Recycle Bin, put back, backup, merge,
split and divide. Every text is in the 21 languages (`Strings.<code>.cs`); a key no screen uses is taken out.

## Rows

Rows one under another are one card: `Join` gives them one outline, a line between them, and corners only on the first and
the last. A page's rows come from `Row` and `Toggle`, Game settings' from `SettingRow`.

## Side pane

Saves, Mods and the gallery have the same pane: 248 wide, the whole height, its own line on the right; a search, then groups
that fold (`SideGroup`) over places 38 high, or 64 with a picture. The place shown has the list's own mark. Under 860 wide
there is no pane and the screen offers a list in its place. Code: `MainWindow.SidePane.cs` (Mods' own is in XAML, on the same
parts).

## A mod's details

A pane 368 wide. A banner 136 high with the picture, close in its top corner and change picture in its bottom one, both 8 from
the edges; the name at 20, badges 32 high; facts 48 high in one card; sections 24 apart; the main action and delete in the
footer, 40 high. A value that can be typed over looks like the other values until the pointer or the keyboard is on it.

## Text

Segoe UI Variable. Title 28 semibold, section 16 semibold, row 14 semibold, detail 13, page line 14, small label 12.

## Icons

Lucide, stroke 1.75, one family everywhere (the side pane, menus and album icons too), filled only for Play. Neutral; a tile takes a hue only for a warning or an error.

## Background light

`Aurora` (install and move to the launcher): quiet pools of the theme's hues, still when Windows' animations are off.
`SoftGlow`: one pool behind a logo or Health's crystal.
