# Apex Launcher: Health

Health tells whether the game is ready to play with Apex Radiance and what needs a look. A crystal in the state's
colour (green to red) heads the screen, with one tile per area: Apex Radiance, Mods, Mod loaders, Stability, Graphics,
Saves, Game settings, and Space and caches. Each tile opens its own page with the findings, a fix where one is safe, and
*Ignore* for a notice the player does not want to see. *Blocked* means only that Apex Radiance itself cannot load; the
game still starts without it.

*Send logs* zips the logs of the game (ScriptError and crash files), Sims 3 Modernization (`ts3native` logs and ini),
Apex Radiance, the bridge and Sims3SettingsSetter into `ApexReports\report-<time>.zip` in the game's Documents folder.
It also takes what the launcher moved and what the game read: `mods/mods-inventory.txt`, the mods the last game
started with (`mods-at-play.txt`), `Mods\Resource.cfg`, the newest 10 merge, split, take-out and put-back logs,
`hunt.txt`, `conflicts.json` and the launcher's three logs. The inventory (`SendLogsMods`) lists every package under
Mods with its folder, size and script assembly (names only, never the files), and puts first what breaks a game most
often: one script assembly in two packages, byte-identical copies, one file name in two folders, and packages more
than 5 folders deep in `Packages`, which `Resource.cfg` does not read.
The user name, profile path and PC name become `<USER>` and `<PC>`; saves and mod files are never included; the newest files
stay within 24 MB of zip and `manifest.txt` names what was left out. The dialog says the logs go to the Apex Radiance / Sims 3
Modernization developers and are kept 30 days. The player signs in first (Discord, or GitHub), the launcher uploads the zip
to a relay and shows the report id and the issue link. The session token is kept encrypted with DPAPI (current Windows
user) in `%LOCALAPPDATA%\Apex Launcher\relay-session.bin`; *Sign out* in the dialog deletes it and ends the session. The relay
address is the `RelayUrl` setting in `settings.json` (default `https://reports.pantonial.dev`, see `RelayClient.DefaultBaseUrl`). The relay is
private infrastructure run by the maintainer, not part of this repository.

The dialog is one field for what happened with the attachments in its tray: the logs (always; their folders open from the
chip), each ticked capture with its ×, and *Add capture*, which turns the dialog into *Choose captures* (newest first by day;
a capture that would add over 24 MB to the zip stays listed, faded, as too large to send). *Done* keeps the ticks, *Cancel* and Esc put back the
earlier ones. The field is required: *Send report* waits until it holds some text (`SendLogs.Described`), and its first
line is the report's title. Sizes are what each part adds to the zip (`SendLogs.Packed`: a text file counts its last 6 MB divided by 4, which logs
always beat; pictures and other files count whole). When the captures and logs pass 24 MB, a line in the field says so and *Send report* waits. A crash on
Home (*The game closed on its own*) offers *Send report* there too. While it sends, the bar shows the upload in percent,
then moves on its own with *Opening the report on GitHub*.

*How reports work* (Your reports, and the report dialog's footer) is a dialog in four pages with *Next* and *Back*, each whole on screen: saving
a capture in the game, drawn as the menu's Report a problem page (`GameMenuPicture`, translated, in the launcher's accent,
the pointer going to *Start*; still while Windows' animations are off), which capture fits, the logs that go along on their own, and what
*Seen*, *Answered* and *Fixed* mean, with the account signed in on this PC and *Sign out*.

The relay's target is `apex` or `modernization` when a recent crash report names the mod, else
`unsure`, which the relay files in Apex Radiance's repository with its own "not sure" line and the `unsure` label. The
relay adds `send-logs` to every issue. A sent report reads as *Seen* only when the issue has the `seen` label (added by a
developer by hand) or an assignee, *Answered* once a developer comments and *Fixed* once it is closed (`SentReports.Read`).

The zip is uploaded with the exact headers the relay signs (`upload_headers`: length and the base64 SHA-256 checksum). A repeat of the
same zip within 24 h is answered as already reported, with the existing issue link. If the server cannot open the issue (502)
the launcher asks again once after a few seconds. A 429 is never retried: each one counts against the account, so only the wait is shown.

Failures say what happened (login expired, banned or account too new, report too large, too many reports with the wait,
server full, file rejected, no connection). One that can work a moment later (no connection, server full, an upload or
issue that failed, a failed human check), a sign-in window closed or left 5 minutes, brings the report back as it was with
the reason on top and *Try again*; the zip of that try is deleted. Any other failure keeps the zip in `ApexReports` and
offers the earlier way: a prefilled GitHub issue (Apex Radiance or Sims 3 Modernization) and the zip selected in
Explorer. Cancel or Esc while it sends stops it and deletes its zip; a report that arrived meanwhile still shows in Health.

When the server wants a human check it answers 428; the launcher opens a small window with Microsoft WebView2 (the
Windows 11 runtime) on `<relay>/v1/captcha` (Cloudflare Turnstile), accepts the token only from a page on the relay's own
origin, and sends the report again once with it. A refused token (403 `captcha_failed`) says so and allows one more try. Cancel,
or a PC without the WebView2 runtime, ends the send, keeps the zip and offers the GitHub issue as above.

## Status

| | |
|---|---|
| Availability | Released in 4.1.0; one page per check and ignored notices: Released in 4.1.1; Report a problem, Your reports and How reports work: Released in 4.3.0; the required description: Released in 4.3.4; [test kits](test-kits.md): Released in 4.3.0; the mods inventory and launcher move logs in Send logs, the same mod installed twice: Released in 4.3.5; duplicate script warnings only for builds that differ, Tiny UI Fix out of date, MonoPatcher's package missing: Released in 4.3.6 |
| Default | Checked at start and before Play; safe fixes offered before Play (*Apply safe fixes without asking*, off) |
| Menu | Health (a badge on the sidebar entry when something needs a look); the health card on [Home](home-and-play.md) |
| Configuration | `settings.json` `IgnoredFindings`, `IgnoredConflicts`, `FixWithoutAsking`, `RelayUrl`; `sessions.json` |
| Source | [`MainWindow.Health.cs`](../../../installer/ApexSetup/MainWindow.Health.cs), [`Crystal.cs`](../../../installer/ApexSetup/Crystal.cs), [`Health.cs`](../../../installer/ApexSetup.Core/Health.cs), [`Compat.cs`](../../../installer/ApexSetup.Core/Compat.cs), [`Verify.cs`](../../../installer/ApexSetup.Core/Verify.cs), [`ScriptErrors.cs`](../../../installer/ApexSetup.Core/ScriptErrors.cs), [`CrashTimeline.cs`](../../../installer/ApexSetup.Core/CrashTimeline.cs), [`CrashEvidence.cs`](../../../installer/ApexSetup.Core/CrashEvidence.cs), [`PlaceChecks.cs`](../../../installer/ApexSetup.Core/PlaceChecks.cs), [`GameCaches.cs`](../../../installer/ApexSetup.Core/GameCaches.cs), [`SendLogs.cs`](../../../installer/ApexSetup.Core/SendLogs.cs), [`SendLogsMods.cs`](../../../installer/ApexSetup.Core/SendLogsMods.cs), [`RelayClient.cs`](../../../installer/ApexSetup.Core/RelayClient.cs) |

## The problem

When a modded game misbehaves, the cause can be anywhere: a second ASI loader, a renamed copy of a mod, a renderer
configured for the wrong exe, two mods replacing the same data, a save growing out of control, a full disk or a graphics
driver reset. The game reports none of it; its crash logs name addresses, not mods.

## How Apex Radiance solves it

1. **Gather** (`Health.Gather`). Each analyser runs on its own, and one that fails is logged without stopping the
   others: installed files (`Verify.Files`), compatibility checks (`Compat.Check`, among them MonoPatcher installed
   without an `ld_MonoPatcher` package in Mods, as after the player turns their own copy off), mod checks, conflicts
   ([Load order and conflicts](load-order-and-conflicts.md)), among them *The same mod installed twice* (one script
   assembly in two mods with different code is said once when the conflict scan ran, and only when its copies differ
   in what loads, see [Mods](mods.md#the-list)) and Tiny UI Fix made for an older build of a mod it patches, lost or
   orphaned merges, saves
   ([Saves and backups](saves-and-backups.md#saves)), places (Documents in OneDrive, under 5 GB free on a drive, the game
   on a network or removable drive), caches, sessions and script errors. Before Play only installed files and
   compatibility are checked. A check that fails keeps the last findings instead of reading as passed.
2. **State** (`Health.StateOf`). *Blocked* when an error with no fix stops Apex Radiance or its ASI loader
   (`Health.StopsApex`); *Needs your attention* for any other finding that is not information; *Ready to play*
   otherwise. The crystal's colour runs from green (nothing) through amber to red (Blocked).
3. **Tiles.** Each shows *All good*, *N to look at*, *N ignored* or (Mods only) *Not checked*, and opens its page.
4. **Fixes.** The compatibility checks fix what they can: a second Apex Radiance or an old combined build moved aside,
   a second ASI loader moved aside (the first kept), a mod ASI found in two places, a missing `Mods\Resource.cfg`
   created, `Resource.cfg` lines added for mods that need them (a copy kept as `.apex-backup`), the RTX Remix bridge's
   `client.targetProcess` and `dxvk.conf` keys corrected. Others are reported with a link. Each fix has its own restore
   point ([Components](../installer.md)). Suggestions (the game's Edge Smoothing, the renderer, Apex's recommended
   settings) have their own *Apply*.
5. **Fixes before Play.** When the game folder can be written without a prompt, Play lists every compatibility finding
   that has a fix and is not a suggestion in *Fix the game's files first?* (*Fix and play*, *Play without fixing*,
   *Cancel*). With *Apply safe fixes without asking* on, it fixes them without the question.
6. **Ignore and show again.** An ignored notice moves to an *Ignored* section (the *Ignored* tab for Mods), with Undo;
   ids mask numbers and dates so a notice stays ignored when only a count changes.
7. **Stability.** A timeline of the last sessions (up to 8 entries): normal end, crash, freeze, or no report. Each crash
   or freeze is matched to Windows' event log (Application Error 1000, Application Hang 1002, graphics driver events),
   the game's `xcpt *.txt` crash log, Apex Radiance's crash report and log, and the RTX Remix and DXVK logs of that
   session, and shows its cause with *How we know*. A graphics driver fault within 90 s takes the blame. Two or more
   crashes in the last 5 sessions are a warning; three crash logs in the same place in a week are a pattern.
8. **Script errors** (`ScriptErrors`): error logs written since the last game start (at most a week back) are tied to a
   mod through their stack frames; a mod is named only when it threw the error or made the call that failed.
9. **Caches.** Clearing the game caches is suggested at 2 GB or after a crash, not after running out of memory
   ([Mod tools](mod-tools.md#game-caches)).
10. **Saves.** A save is not called incomplete while the game runs, and backups whose name differs only in case are
   found ([Saves and backups](saves-and-backups.md)).

## Settings

| Menu label | Key (`settings.json`) | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Apply safe fixes without asking | `FixWithoutAsking` | switch | Off | | Play fixes the fixable compatibility findings without asking; off, it asks; *Repair or remove* can undo them. The earlier `FixSafeAutomatically` (on) is not carried over |

## Compatibility and interactions

- Health's Graphics tile reads the renderer from the scan of `Game\Bin`; its Game settings tile reads `Options.ini` and
  `Resource.cfg`.
- The health card on [Home](home-and-play.md) shows the same state and the first finding.
- Ignoring a duplicate script card on Health's Mods page also clears that mod's mark on the [Mods](mods.md#the-list) screen.

## Limitations

- A finding's tile is chosen from its English text (`Health.AreaOf`, marked as a shortcut in the code); a new finding
  whose text matches no area lands on the Mods tile.
- Crash logs are read for the last 7 days, at most 400 files of up to 4 MB each.
- The Edge Smoothing suggestion reads `Options.ini` `edgesmoothing`; that every value other than 0 means MSAA is
  unverified in game.

## Technical reference

- `CrashEvidence` reads Windows events by querying `wevtutil.exe` for XML; nothing is found when Windows refuses the
  query.
- `SessionHistory.Check` reads the last 5 of the 20 kept sessions.

## Rejected approaches

None recorded.

## See also

- [Test kits](test-kits.md): a report's test fix, installed and answered from Your reports
- [Bug reports](../bug-reports.md): the game's Report a problem page, whose Send starts the launcher with `--report <capture folder>` and opens Report a problem with that capture ticked
- [installer/README.md](../../../installer/README.md#compatibility-fixes): the full list of compatibility fixes and
  suggestions
- [Validation](../../validation/installer.md)
