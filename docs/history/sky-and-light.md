# Sky & Light: history

Dated investigations behind [features/sky-and-light.md](../features/sky-and-light.md). Entries are appended, never
rewritten. The page's menu design steps (tabs, cards, the hub and drill-in pages, What's new) are recorded in
[ui.md](ui.md).

### 2026-12-08: one compiled pipeline for every sky source

**Context:** the first version switched between three fixed looks (Game and two built-in looks), each with its own
write path.

**Finding:** a built-in style, a style file, an imported package and the player's edits all reduce to the same data:
curves per weather, per-weather values, SkyCommon, LightingCommon, water, pictures and lamps.

**Outcome:** `sky_style.cpp` compiles every source into one `CompiledStyle` that the curve thunk and the live writes
read. The saved `look` value became `style` (`builtin:game`, `builtin:etherealGlow`, `builtin:directorsCut`,
`file:<name>.apexsky`); old values load and are not written again (`tools/settings_migration_test`).

### 2026-12-08: the second built-in style in the players' build

**Context:** the second built-in style was first kept to the developer build while its permission was unconfirmed.

**Outcome:** with permission on record it ships in every build as *Director's Cut* (TOML `directorsCut`). Its generated header is
`sky_light_look_directors_cut.h`; the data did not change.

### 2026-12-08: SkyCommon keys a style does not set

**Finding:** writing every SkyCommon key replaced the world's own values with the executable's defaults where a style's
source has no section for them: a style without `[UnderSeaFog]` cut Isla Paradiso's underwater fog from 82 m to 30 m.

**Outcome:** a style leaves out every SkyCommon key its source does not set, so the world's own value stays;
`tools/sky_light_test` asserts it.

### 2026-12-08: writes into a released sky

**Finding:** a style switch could write a sky the release hook had let go while the world manager still pointed at it,
and the pump walked the water bodies while the sea was not ready.

**Outcome:** the switch skips a released sky (a new sky at that address counts once SkyCommon wrote it) and the release
forgets that sky's snapshot; each water body is written as it is parsed. Lamp rows solve the objects' lights again only
on the light messages' thread. `sky+0x9B8` is never written.

### 2026-12-08: Atmosphere menu redesign

**Change:** the area is named Atmosphere for players (internal ids, `[patches.SkyLight]` and the Sky styles folder
unchanged). Per-lamp editing left the menu (the Each lamp list, *Pick in the world* and a lamp's own page); the
`[[lamp]]` engine stays, so saved edits still apply and the Lamps page can put them back.
The Exact colors editor (a curve dropdown, a band of points, Point time / Point color, Add / Remove point and a Keys
table on Sun, Sky & clouds and Water) became the Through the day page, which edits the same `[[curve]]` points through
moments and views. Shadows moved from its own sidebar page into Atmosphere. The drill-in ⋯ (*Put back <page> as saved*)
became a visible *Put back <Page>* footer, and *Weather and hours*' "<row> here" rows became *Edit weather* / *Edit
hours* with "<row>, as picked" rows in one inset panel.

**Outcome:** every control of the old menu has a place in the new one except per-lamp editing, the "For experts" lines
and the hold eye on Lamps (it never held lamps). Details: [sky-and-light.md](../features/sky-and-light.md#menu).
