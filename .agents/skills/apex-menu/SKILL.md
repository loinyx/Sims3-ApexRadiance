---
name: apex-menu
description: Plan or review Apex Radiance in-game menu changes. Use when adding or changing a setting, feature card, menu copy, translation, or before reviewing a release that changes the UI.
---

# Apex Radiance menu

Read only the relevant sections of `docs/ui.md` and the affected feature documentation. Preserve its page and card structure, English source copy, translations, search behavior, settings reset, profile persistence, and documentation. Review the whole affected card after changing it; don't add a page for one setting or repeat nearby labels.

## Adding or changing a setting

- Place it on the page and in the card that match what the player controls. Keep common controls visible; put infrequent tuning in the existing advanced area and developer-only controls behind the developer UI.
- Use the existing `ApexUi` row widgets, stable TOML keys, documented defaults and ranges. Check enabled/disabled dependencies, changed indicators, reset behavior, profiles, presets, and light styles where applicable.
- Write UI copy in English and add Brazilian Portuguese, Spanish, and French entries in `i18n/tr_*.cpp`. Check raw ImGui and runtime text as well as translated row widgets.
- Update the feature's settings table and `docs/ui.md` when the layout changes. Update player-facing release material only when the change affects players.
- Check how the row participates in menu search (`SearchParts`) and how the same card reads as a whole.

## Icons

- Give each new feature or standalone card its own Phosphor icon (fill weight); do not reuse the parent feature's icon or an unrelated card's icon.
- Check the icons in `ui/icons.h` first. If none fits, copy the drawing's `-fill.svg` from the `@phosphor-icons/core` package to `third_party/phosphor/icons/`, add its line to `IconId` in `ui/icons.h` and run `python tools/phosphor_icons.py`, which writes `ui/phosphor_data.h`. Pick a drawing with a solid body: a sign that is a plate with a cut-out reads as a box inside a button.
- Review where the icon is used so it remains distinctive, and verify the enum/data count assertion with a build.

## Audit

Run the read-only audit from any directory, passing the repository root when it cannot be inferred from the script location:

```sh
perl tools/menu_audit.pl .
```

It reports missing translation entries, copy guideline breaks, undocumented settings, and settings omitted from a local `ResetDefaults()`. It is a heuristic: manually check runtime/generated text, reset paths outside the feature file, profile and preset behavior, and whether each report is applicable. Developer-only English is allowed; investigate other findings rather than blindly changing text. Run it again after UI changes.

Use the project's current build instructions and applicable checks for the changed code; do not assume separate development and public binaries exist. Report the menu placement and any copy, labels, or layout changed, along with checks and unresolved findings.

## Typography

Use the existing Segoe UI menu family. Section and sidebar labels use the regular face without manually spaced glyphs or decorative tracking. Keep parallel headings consistently cased (Lighting, Image, Performance). Bold in the same family is reserved for hierarchy and intentional emphasis; do not introduce another display font.

## Alignment and control sizing

- Use `docs/ui.md` and shared widgets as the current design source. Inputs, combos, segmented controls and secondary action buttons use 30 reference units; primary form/action groups use 36. Both follow `Unit()`. Scope an entire group with `ControlSizeScope`, including Cancel and adjacent inputs. Button colour does not choose its size; saved-profile row actions stay compact in confirmation states.
- Buttons use a 16-unit icon, 6-unit icon/text gap and 10-unit compact / 14-unit primary horizontal padding. Calculate widths with `ButtonWidth`; centre text and icons from the submitted item rectangle. Profile icon selectors use these same tokens. Headers (18), notes/pills (14), navigation and small utility icon buttons have their own documented roles; do not enlarge them through a blanket replacement.
- Keep horizontal control gaps at `kSpace3`, label/description gaps at 2 units, and use the existing row/card spacing functions. An icon belonging to a row must be drawn inside that measured row, never submitted as a separate item before `BeginControlRow`; separators retain the full row origin.
- Use the shared diagnostic `Checkbox` to keep its 20-unit box independent of frame padding. Avoid `SmallButton` and new local height/padding formulas. Multiline text fields retain their deliberate content height.
- Check narrow layouts and translated labels before fixing widths: wrap whole action groups when needed, keep paired actions at equal heights, and do not truncate player-facing labels merely to fit a fixed button. Review at more than one UI scale. Static checks do not establish pixel-perfect in-game rendering.

Style lifetimes: a `ControlSizeScope` created inside a popup, modal, child or window must be destroyed before its matching `EndPopup`/`EndChild`/`End`. Use an explicit inner block; restoring a style after closing the window triggers ImGui recovery and can corrupt the outer form height. Regression checks must keep the icon popup open across multiple frames and verify that adjacent input/button rectangles retain their height.
## Organization and diagnostic redesigns

- Refine the existing visual language before inventing another one. Organize each card around a task: a short title, one useful description, related controls, and a clear action area. Remove repeated instructions and redundant sections; avoid putting large primary buttons on every row.
- Treat an approved artifact as a specification for the native implementation, including the contents of each tool. Changing only outer headers and cards while leaving crowded bodies untouched does not complete a redesign. Compare the implemented page with the approved artifact and report any remaining differences.
- Preserve diagnostic information when reorganizing it. Inventory existing counters, units, status messages, validation actions and conditions before editing; compare that inventory afterward. Keep essential state and actions visible, and move detailed measurements into clearly named disclosures such as Live counters. Prefer grouped label/value rows with aligned values and wrapped descriptions to long inline paragraphs. Never drop fields just to make a prototype cleaner.
- Presentation changes must preserve setters, integer semantics, ranges, special zero values, slider flags, profile bits and legacy keys. Use shared diagnostic row helpers rather than introducing per-feature control geometry. Read-only counters must remain read-only.
- Public recovery actions should explain when to use them in player language, such as recalculating lighting that looks wrong or has not updated. Reuse existing execution paths and readiness gates. Distinguish targeted terrain/lot refreshes from the full Refresh lights action; the latter uses the existing shortcut behavior. Share the card implementation between public and developer pages when they expose the same actions.

## Whole-card visual verification

- Align row icons, title/description blocks and action groups within the actual measured row height, including wrapped descriptions. Align secondary actions to the right; place the committing action after Cancel or Delete. Full-width row dividers must use the card content bounds rather than the end of the text column or the width of the last item.
- Keep neighboring input, icon selector and action button heights stable while a popup opens, stays open and closes. Check style-stack balance across those frames and keep modal widths stable; visual polish must not introduce layout feedback or ImGui recovery warnings.
- Verify the whole affected card in collapsed, expanded, disabled and active states, with short and long content, narrow widths, multiple UI scales and supported translations. Native geometry checks are useful evidence, but a successful build or an HTML preview alone does not verify the in-game rendering. State which visual checks were actually performed instead of promising unverified pixel-perfect results.
