---
name: apex-menu
description: Design, build or review anything the player sees in the Apex Radiance in-game menu - a new feature's page, a setting, a card, a dialog, a text, a translation. Use before writing UI code, for every feature that adds a setting, and before reviewing a change or a release that touches the menu.
---

# Apex Radiance menu

The menu has one design. A new feature is made of the parts that already exist, placed as every other page places them,
and proved by a check that draws it. `docs/ui.md` has every measure and part; this skill is the way from a feature to a
finished page.

## 1. No feature ships without its standard pass

A feature with something to see is finished when all of this is true, without waiting to be asked:

1. Its page or rows are copied from `Model()` in `tools/menu_check/model.cpp` and use only the parts in section 4.
2. `perl tools/menu_audit.pl .` ends with 0 in its last two sections, and reports nothing new in the others.
3. `python3 tools/menu_check/run.py` ends with 0 findings.
4. Somebody looked at the page's pictures (section 6): the check measures a page, it does not say whether it is good.
5. The whole page was reviewed, not only the new rows: order, words, repeated ideas, what is now better folded away.
6. The feature's page in `docs/features/`, `docs/ui.md` (when a page or a part changed) and the translations are done.

A finding is fixed in the page, not silenced. A line in `tools/menu_check/accepted.txt`, or a higher count in
`tools/menu_audit.pl`, is a change to the design and needs the maintainer's approval.

## 2. Decide before drawing

- **What does the player get?** Say it in one line without technical words. That line is the page's subtitle and the
  Home tile's.
- **Where does it live?** On the page of what it changes. A setting joins the card it belongs to; a page of its own is
  only for a feature with a switch and settings of its own. Never a page for one setting, never a second place for the
  same setting.
- **What is the least the player must see?** At most five or six rows; what most players leave alone goes under
  **Advanced**; what only helps development goes to the Developer page.
- **What is it called?** One name and one description, the same in the places column, the title, the Home tile and the
  search.

## 3. From feature to page

1. **Settings.** Register each one with its default and range (`RegisterFloatSetting`, `RegisterBoolSetting`), draw the
   rows in `RenderCustomUI` with that same default. "Reset all" then puts them back by itself. A key never changes its
   name or meaning once released.
2. **Page.** Two short functions in `apex_gui.cpp`, as Banding Fix has: `<Name>Page` with `FeaturePageHeader`, and
   `<Name>TabContent` with `FeatureBody` (or `FeatureBodyWith` when the page adds to `RenderCustomUI`). They bring the
   title, the switch, the cost chip, the states "Starting…" and "Not available", the greyed page while it is off and
   the search card.
3. **Places.** In `apex_gui.cpp`: the `Page` enum, its case where the pages are drawn, `Workspaces()` (the menu),
   `SearchParts` (the search), `kTour` (the check and the tour) and, for a feature with a switch, `kTiles` (Home). The
   check fails when the menu has a page that `kTour` or `SearchParts` does not.
4. **Icons.** One for the page and one for each row (section 5).
5. **Words.** In English in the code, then in every language (section 5).
6. **What's new.** `SetNewRows` and the changelog, when the release calls for it.

## 4. Parts

| Need | Part |
|---|---|
| A page's title | `FeaturePageHeader`; `ApexUi::PageHeader` with a switch, `PageTitle` without; `BreadcrumbHeader` for a page inside a page |
| A card | `PushID`, `BeginCard("##Card")` ... `EndCard`, `PopID`; `CardHeader` and `CardDivider` only when its name is not the page's, else `OpenIconColumn` |
| Rows under a name | `CardGroup` |
| On or off | `SwitchRow` |
| An amount | `SliderPercent`; `Slider` for another unit |
| One of two or three | `SegmentedRow` |
| One of four or more | `SelectRow` |
| A color | `ColorField`, `ColorRow` |
| Something to do | `BeginControlRow` with an `IconTextButton`, then `EndControlRow` |
| Rarely changed settings | `BeginAdvanced` ... `EndAdvanced`, the card's last row |
| Something to know first | `IconNote`; `NoteAction` or `TurnOnNote` when a click solves it |
| A question before losing something | `ConfirmRow`; `BeginModal` when it needs a field or a list |
| What just happened | `ReportChange`, which also gives Undo |
| A list of things | `NavRow`, `PickerRow`, `ActionMenuItem` |
| Nothing to show yet | One `MutedText` line and the button that fills it |

Left to the parts, and never written in a page:

- **Positions and gaps.** No `Spacing`, `Dummy`, `NewLine`, `Separator` or `SameLine(x)`. Rows are 16 apart, groups 32,
  cards 16 with 16 inside; words start at 64, icons stand centred at 34, controls end 16 from the side.
- **Colors and sizes.** Only `VioletTheme::k*`, `ApexUi::kSpace*`, `kIcon*` and `k*Scale`, multiplied by
  `ApexUi::Unit()`. The menu follows the launcher's theme, dark and light: a color of one's own breaks one of the two.
- **ImGui's own controls.** `ImGui::Button`, `Checkbox`, `Combo`, `SliderFloat`, `Text*`, `SetTooltip` and the like.
- **Pictures.** No generated or decorative images. A drawing only shows what a setting does, from the setting's own
  values (Banding Fix's gradient, Atmosphere's ring).

When no part fits, change the design in the shared place: add the part to `ui/widgets.h`, document it in `docs/ui.md`
("Components"), use it in `Model()` and, when it brings a rule, add the rule to `tools/menu_check/rules.py` with its
mistake in `Wrong()`.

## 5. Icons and words

- Icons are Fluent UI System Icons, filled. A row's icon is a line in `ui/row_icons.h` (its English label, its
  `IconId`). Choose what the setting acts on, not a generic gear. No two rows of a card share one, nor take the card's
  or their button's. To add an icon, see `docs/ui.md`, "Icons": copy the drawing, add its line, run
  `tools/fluent_icons.py`.
- Words follow `docs/ui.md`, "Copy guidelines": what the player will see, not how it works. A label is a name of up to
  32 characters; a description is one short sentence with no final period. A description that repeats its label is left
  out. The button says what it does ("Save changes"), never "OK".
- Every text goes to `i18n/tr_*.cpp` (English, Brazilian Portuguese, Spanish, French) and to the 17
  `i18n/lang_<code>.cpp`; run `perl tools/i18n_keys.pl` and `tools/i18n_check`. Texts with a value use `I18n::Trf` with
  `{}`, never joined pieces.
- The feature's description, on hover, ends with "Credits: @loinyx".

## 6. Prove it

```sh
perl tools/menu_audit.pl .                             # the code: raw controls, colors, icons, texts, defaults
python3 tools/menu_check/run.py --page <name>          # the page, while working on it
python3 tools/menu_check/run.py                        # the whole menu, before it is done
```

`tools/menu_check/README.md` has the packages it needs and the script commands. Without Linux, the "Menu design" check
of the pull request runs both and keeps the pictures.

Open `outputs/menu_check/report/index.html` and look at every picture of the page: 1280, 960, 820, 560 and 420 units
wide, dark and light, off, in a low window, in German and French with large text, in Russian and in Japanese. Then draw
with a script what a still page does not show: each popup, a confirmation, an empty list, a long name of the player's, a
value changed and put back, a control under the pointer. Ask of each:

- Is the first thing seen the thing that matters, and is there one main action?
- Would a player who never read about the feature know what each row does?
- Does a row stand out for no reason, or repeat another? Can one go?
- Does it look like the page beside it in the menu? Open both.
- In the narrowest picture and the longest language, does it still breathe?

What the check cannot show stays to be seen in the game: the effect itself, real values, the real fonts. Say which of
these were seen and which were not.

## 7. Changing what exists

- Keep every setting, range, key, special value and preset part. List them before a rearrangement and compare after.
- A `ControlSizeScope`, a pushed style or a disabled scope opened inside a popup, card or child ends before it does.
- A popup keeps its size while it is open, and what is around it does not move.
- Developer tools follow the same parts where they can. Measurements stay complete: group them under a named row instead
  of removing them.
