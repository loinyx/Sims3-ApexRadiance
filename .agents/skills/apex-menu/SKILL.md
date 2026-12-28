---
name: apex-menu
description: Design, build or review anything the player sees in the Apex Radiance in-game menu - a new feature's page, a setting, a card, a dialog, a text, a translation. Use before writing UI code, for every feature that adds a setting, and before reviewing a change or a release that touches the menu.
---

# Apex Radiance menu

The menu has one design. A new feature is made of the parts that already exist, placed as every other page places them,
and proved by a check that draws it. `docs/ui.md` has every measure and part; this skill is the way from a feature to a
finished page. The tools find a wrong measure; the choices in sections 2 and 5 are yours, and that is where a page
usually fails.

## 1. No feature ships without its standard pass

A feature with something to see is finished when all of this is true, without waiting to be asked:

1. Its page or rows are copied from `Model()` in `tools/menu_check/model.cpp` and use only the parts in section 4.
2. `perl tools/menu_audit.pl .` passes: it names what is new or missing, a place in the menu included.
3. `python3 tools/menu_check/run.py` ends with 0 findings, and what opens after a click has its script in
   `tools/menu_check/states/<page>.txt`.
4. Somebody looked at the page's pictures with the questions of section 6. The check measures a page; it does not say
   whether it is good.
5. The whole page was reviewed, not only the new rows: order, words, repeated ideas, what is now better folded away.
6. Every control does what it says. One that does nothing yet stays on the Developer page.
7. The docs are done: the feature, validation and history pages, their lines in `docs/README.md`, and `docs/ui.md` when a
   page or a part changed.

A finding is fixed in the page, not silenced. A line in `tools/menu_check/accepted.txt`, or a higher count in
`tools/menu_audit.pl`, is a change to the design and needs the maintainer's approval.

## 2. Decide before drawing

- **What does the player get?** One line without technical words. It is the page's subtitle, the Home tile's and the
  search's, so it is true for every choice of the page, its defaults first, and a row or a note explains what it promises:
  a page that says "on warm nights" says what warm is.
- **What must the player have?** An expansion, a graphics option, another feature turned on. When it can be missing, the
  page says so first: an `IconNote` (Atmosphere > Weather, for Seasons), or `TurnOnNote` when a click solves it. A note
  about another feature shows only while this one is on. When one row alone needs it, that row is greyed and its
  description says why ("Needs the Seasons expansion", `SkyLight::SeasonsInstalled()`).
- **When can it be seen?** What shows only at night, in rain or in map view says so while it cannot be seen, in an
  `IconNote` under the title ("It is day in your game: these show after dusk", Atmosphere > Night). Without it a player
  moves a slider at noon and sees nothing.
- **Where does it live?** On the page of what it changes, next to the row about the same thing. A page of its own is only
  for a feature with a switch and settings of its own. Never a second place for the same setting.
- **What is the least the player must see?** At most six rows. What most players leave alone goes under **Advanced**; on
  a page that already has six, the new row goes there or an old one does. What only helps development goes to the
  Developer page. A button that repeats what a setting does is left out.
- **What depends on what?** A row that matters only while another is on comes right after it, greyed while it is off
  (`ApexUi::BeginNeeds`, or `BeginGreyed` with the reason in the player's words, never a bare `ImGui::BeginDisabled`):
  nothing moves when the switch is used, and the greyed row says under the pointer what turns it on.
- **Where does an action go?** Right after the thing it acts on, or in a group of its own; never as one more row of
  settings about something else. It counts among the six. One that deletes is the last of its card, before Advanced.
- **What is it called?** One name, the same in the places column, the title, the Home tile and the search. A page's name
  has capitals (Depth Blur); every other label is in sentence case. Read it alone, without its icon: "Rain on Windows"
  is about a PC.

## 3. From feature to page

1. **The feature.** `docs/architecture.md`, section 14: its class, its registration, its line in `ApexRadiance.vcxproj`.
   Without that line neither the mod nor the check has it.
2. **Settings.** Register each one with its default and range: `RegisterFloatSetting`, `RegisterBoolSetting`,
   `RegisterEnumSetting` for a choice (an index: never reorder the names), three floats for a color. "Reset all" then puts
   them back by itself. Keys are English, in camelCase, and never change their name or meaning once released. An option
   added to an existing effect starts at what the effect already did. The feature's page in `docs/features` has each key,
   between backticks, in its settings table.
3. **Rows.** Drawn in `RenderCustomUI`, each with the registered default. A row that returns true calls
   `NotifySettingChanged()`, or the value is not saved.
4. **Page.** Two short functions in `apex_gui.cpp`, as Banding Fix has: `<Name>Page` with `FeaturePageHeader`, and
   `<Name>TabContent` with `FeatureBody` (or `FeatureBodyWith` when the page adds to `RenderCustomUI`). They bring the
   title, the switch, the cost chip, the states "Starting…" and "Not available", the greyed page while it is off and
   the search card.
5. **Places.** All in `apex_gui.cpp` unless said:

   | For | Add |
   |---|---|
   | The menu | The `Page` enum, its case in `DrawPage`, `Workspaces()` |
   | The search, the tour and the check | `SearchParts`, `kTour` |
   | Home | `APEX_PATCH_TILE`, `kTiles`, and the tile's id in `kGroups` of `HomeTiles()`: a tile in no group is not drawn |
   | Turn off Apex, Compare with the game | `kOverviewMainPatches`, the list in `ToggleCompare()` |
   | Presets | `FeaturePart` in `apex_config.cpp`, and its values in `apex_presets.cpp`. Which of the three presets turn a new effect on, and a new part instead of an existing one, need the maintainer's approval |

6. **Icons and words** (section 5).
7. **What's new.** A line under Added in the first entry of `apex_changelog.cpp`, translated. In an x.y.0, a highlight's
   target `<page>|<row label>` gives the page and the row their "New" mark: a new page without one is the only page the
   menu does not point at.

## 4. Parts

| Need | Part |
|---|---|
| A page's title | `FeaturePageHeader`; `ApexUi::PageHeader` with a switch, `PageTitle` without; `BreadcrumbHeader` for a page inside a page |
| A card | `PushID`, `BeginCard("##Card")` ... `EndCard`, `PopID`; `CardHeader` and `CardDivider` only when its name is not the page's, else `OpenIconColumn` |
| Rows under a name | `CardGroup` |
| On or off | `SwitchRow` |
| An amount | `SliderPercent`; `Slider` for another unit |
| One of two or three | `SegmentedRow`. The choices stay in sight only while they are short, about 20 letters together; longer ones become a list, which hides them |
| One of four or more | `SelectRow`. Its list explains no choice, so the names must be enough |
| A color | `ColorField`: `ColorKind::Light` for what only gives light, `Surface` when its brightness counts too; `style` and `styleName` are the default color and its name, `ideas` up to six more. `ColorRow` is only for a shader file's own colors |
| An hour of the game | `Slider` in steps of half an hour, `.valueText` as Atmosphere > Sun writes Sunrise; two rows for a span, each kept from crossing the other |
| Something to do | `BeginControlRow` with an `IconTextButton`, then `EndControlRow`. The description says what the button does and when to press it |
| Rarely changed settings | `BeginAdvanced` ... `EndAdvanced`, the card's last row |
| Something to know first | `IconNote`; `NoteAction` or `TurnOnNote` when a click solves it |
| A question before losing something | `ConfirmRow`, in the row's own place; `BeginModal` when it needs a field or a list |
| What just happened | `ReportChange`, which also gives Undo; `ReportNotice(I18n::Tr(...))` for what Undo cannot bring back |
| A list of things | `NavRow`, `PickerRow`, `ActionMenuItem` |
| Nothing to show yet | One `MutedText` line and the button that fills it |

`ConfirmRow` keeps nothing: the page keeps whether the question is open, ends it when the page was not drawn in the last
frame (`s_drawn` in `ReportPage`), and hands it the question and the detail already translated. The question names what is
lost and how much ("Delete 42 screenshots?"), the detail says where.

Left to the parts, and never written in a page:

- **Positions and gaps.** No `Spacing`, `Dummy`, `NewLine`, `Separator` or `SameLine(x)`. Rows are 16 apart, groups 32,
  cards 16 with 16 inside; words start at 64, icons stand centred at 34, controls end 16 from the side. The one gap a
  page writes is `ApexUi::Gap(ApexUi::kSpace4)` between a note and the card under it.
- **Colors and sizes.** Only `VioletTheme::k*`; `ApexUi::kSpace*` and `kIcon*` times `ApexUi::Unit()`; `k*Scale` times
  `VioletTheme::BaseFontSize()` in `PushFont`. The menu follows the launcher's theme, dark and light: a color of one's
  own breaks one of the two.
- **ImGui's own controls.** `ImGui::Button`, `Checkbox`, `Combo`, `SliderFloat`, `Text*`, `SetTooltip` and the like.
- **Pictures.** No generated or decorative images. A drawing only shows what a setting does, from the setting's own
  values (Banding Fix's gradient, Atmosphere's ring).

When no part fits, change the design in the shared place: add the part to `ui/widgets.h`, document it in `docs/ui.md`
("Components"), use it in `Model()` and, when it brings a rule, add the rule to `tools/menu_check/rules.py` with its
mistake in `Wrong()`; a rule about code goes to `tools/menu_audit.pl`, with its mistake in
`tools/menu_check/audit_wrong.txt`. A shared part that looks wrong on your page is fixed there too, for every page.

## 5. Icons and words

**Icons** are Fluent UI System Icons, filled. A row's icon is a line in `ui/row_icons.h`: its English label, its `IconId`.
To add a drawing, see `docs/ui.md`, "Icons".

- It shows what the setting acts on, not a generic gear. Look at it at 16 units, without its label: would a stranger name
  the subject?
- No two rows of a card share one, nor take the card's or their button's. In the pages beside yours the same icon means
  the same thing, and a page's icon is no row's.
- It never says the opposite of its row. The arrow that turns back is Reset and Undo here, so it does not stand on a row
  that deletes; the trash can is only for deleting something saved.

**Words** follow `docs/ui.md`, "Copy guidelines": what the player will see, not how it works.

- A label is a name of up to 32 characters that still reads well in "<label> changed", the notice of Undo. "Blur when
  high up", not "More blur from above".
- A description is one short sentence with no final period. It says what the setting does, not only what one end of it
  does, and it does not repeat the label, in any language. Two rows of a page must not be able to swap theirs.
- The choices of a list are the same kind of thing and explain themselves. If one needs the description, rename it.
- One word has one meaning on a page ("light" is a lamp's on every page of World). Read all its texts in a row, in
  English, before translating.
- A description names its thing: "How big each firefly looks", not "How big they look". In the search a row stands
  without its page.
- An idea the menu already has keeps its words: "0% is off", "100% is the game's". Search `i18n/tr_*.cpp` first.
- A length of time says whose clock it is: the game's hours or real minutes. A slider's unit is a text with its value,
  `.unit = "{} min"`, not a part of `.format`: ms, MB and fps have translations too.
- A button says what it does ("Save changes"), never "OK".
- A feature's description, on hover, ends with `"Part of " APEX_PRODUCT_NAME ". Credits: @loinyx"`.

**Translations.** Every text goes, in the same change, to the `i18n/tr_*.cpp` of the page beside it (English, Brazilian
Portuguese, Spanish, French) and to the 17 `i18n/lang_<code>.cpp`; then run `perl tools/i18n_keys.pl`. The audit and
`tools/menu_check` fail on a language that lacks one. Texts with a value use `I18n::Trf` with `{}`, never joined pieces. A
text has one translation for the whole menu: before reusing a one-word choice ("Soft", "Medium"), read it in Russian,
Polish and Czech beside your label. When its gender does not agree, use another English word.

## 6. Prove it

```sh
perl tools/menu_audit.pl .                             # the code: parts, colors, icons, texts, defaults, places
python3 tools/menu_check/run.py --page <name>          # the page, with every picture: while working on it
python3 tools/menu_check/run.py                        # the whole menu, before it is done
```

The last one is not a formality: a new place, tile or text also changes the pages beside yours, and a finding there that
was not there before is yours.

`tools/menu_check/README.md` has the packages it needs and the script commands. Without Linux, the "Menu design" check
of the pull request runs all of it and keeps the pictures.

**Still pages.** After `--page`, open `outputs/menu_check/report/index.html` and look at every picture: 1280, 960, 820,
560 and 420 units wide, dark and light, off, in a low window, in German and French with large text, in Russian and in
Japanese. The run of the whole menu then keeps three of each page.

**What opens after a click.** `tools/menu_check/states/<page>.txt` opens it, in both themes, now and on every later
change: each list and popup, a question and what follows its answer, a value changed (its dot, Undo), the pointer on a
control with a tooltip, a row used from the search's results, an empty list, a long name of the player's. Copy the one of
the page nearest to yours.

Ask of each picture:

- Is the first thing seen the thing that matters, and is there one main action?
- Would a player who never read about the feature know what each row does, and what happened after a click?
- Does a row stand out for no reason, or repeat another? Can one go?
- Does it look like the page beside it in the menu? Open both.
- In the narrowest picture and the longest language, does it still breathe?
- In a note, a list or a dialog too: is the space over the first thing the space under the last?

What the check cannot show stays to be seen in the game: the effect itself, real values, the real fonts. Say which of
these were seen and which were not.

## 7. Changing what exists

- Keep every setting, range, key, special value and preset part. List them before a rearrangement and compare after.
- A `ControlSizeScope`, a pushed style or a disabled scope opened inside a popup, card or child ends before it does.
- A popup keeps its size while it is open, and what is around it does not move.
- Developer tools follow the same parts where they can. Measurements stay complete: group them under a named row instead
  of removing them.
