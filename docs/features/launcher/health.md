# Apex Launcher: Health

Health tells whether the game is ready to play with Apex Radiance and what needs a look. A crystal in the state's
colour (green to red) heads the screen, with one tile per area: Apex Radiance, Mods, Mod loaders, Stability, Graphics,
Saves, Game settings, and Space and caches. Each tile opens its own page with the findings, a fix where one is safe, and
*Ignore* for a notice the player does not want to see. *Blocked* means only that Apex Radiance itself cannot load; the
game still starts without it.

*Send logs* zips the logs of the game (ScriptError and crash files), Sims 3 Modernization (`ts3native` logs and ini),
Apex Radiance, the bridge and Sims3SettingsSetter into `ApexReports\report-<time>.zip` in the game's Documents folder.
The user name, profile path and PC name become `<USER>` and `<PC>`; saves and mods are never included; the newest files
stay within 24 MB and `manifest.txt` names what was left out. The dialog says the logs go to the Apex Radiance / Sims 3
Modernization developers and are kept 30 days. The player signs in first (Discord, or GitHub), the launcher uploads the zip
to a relay and shows the report id and the issue link. The session token is kept encrypted with DPAPI (current Windows
user) in `%LOCALAPPDATA%\Apex Launcher\relay-session.bin`; *Sign out* in the dialog deletes it and ends the session. The relay
address is the `RelayUrl` setting in `settings.json` (default `https://reports.pantonial.dev`, see `RelayClient.DefaultBaseUrl`). The relay is
private infrastructure run by the maintainer, not part of this repository.

The zip is uploaded with the exact headers the relay signs (`upload_headers`: length and the base64 SHA-256 checksum). A repeat of the
same zip within 24 h is answered as already reported, with the existing issue link. If the server cannot open the issue (502)
the launcher asks again once after a few seconds. A 429 is never retried: each one counts against the account, so only the wait is shown.

Failures say what happened (login expired, banned or account too new, report too large, too many reports with the wait,
server full, file rejected, no connection). On any failure the zip stays in `ApexReports` and the launcher offers the
earlier way: a prefilled GitHub issue (Apex Radiance or Sims 3 Modernization) and the zip selected in Explorer.

When the server wants a human check it answers 428; the launcher opens a small window with Microsoft WebView2 (the
Windows 11 runtime) on `<relay>/v1/captcha` (Cloudflare Turnstile), accepts the token only from a page on the relay's own
origin, and sends the report again once with it. A refused token (403 `captcha_failed`) says so and allows one more try. Cancel,
or a PC without the WebView2 runtime, ends the send, keeps the zip and offers the GitHub issue as above.

## Status

| | |
|---|---|
| Availability | Released in 4.1.0; one page per check and ignored notices: Released in 4.1.1 |
| Default | Checked at start and before Play; safe fixes offered before Play (*Apply safe fixes without asking*, off) |
| Menu | Health (a badge on the sidebar entry when something needs a look); the health card on [Home](home-and-play.md) |
| Configuration | `settings.json` `IgnoredFindings`, `IgnoredConflicts`, `FixWithoutAsking`, `RelayUrl`, `LastToolRunAt`; `sessions.json` |
| Source | [`ModernizationTools.cs`](../../../installer/ApexSetup.Core/ModernizationTools.cs), [`MainWindow.Tools.cs`](../../../installer/ApexSetup/MainWindow.Tools.cs), [`MainWindow.Health.cs`](../../../installer/ApexSetup/MainWindow.Health.cs), [`Crystal.cs`](../../../installer/ApexSetup/Crystal.cs), [`Health.cs`](../../../installer/ApexSetup.Core/Health.cs), [`Compat.cs`](../../../installer/ApexSetup.Core/Compat.cs), [`Verify.cs`](../../../installer/ApexSetup.Core/Verify.cs), [`ScriptErrors.cs`](../../../installer/ApexSetup.Core/ScriptErrors.cs), [`CrashTimeline.cs`](../../../installer/ApexSetup.Core/CrashTimeline.cs), [`CrashEvidence.cs`](../../../installer/ApexSetup.Core/CrashEvidence.cs), [`PlaceChecks.cs`](../../../installer/ApexSetup.Core/PlaceChecks.cs), [`GameCaches.cs`](../../../installer/ApexSetup.Core/GameCaches.cs), [`SendLogs.cs`](../../../installer/ApexSetup.Core/SendLogs.cs), [`RelayClient.cs`](../../../installer/ApexSetup.Core/RelayClient.cs) |

## The problem

When a modded game misbehaves, the cause can be anywhere: a second ASI loader, a renamed copy of a mod, a renderer
configured for the wrong exe, two mods replacing the same data, a save growing out of control, a full disk or a graphics
driver reset. The game reports none of it; its crash logs name addresses, not mods.

## How Apex Radiance solves it

1. **Gather** (`Health.Gather`). Each analyser runs on its own, and one that fails is logged without stopping the
   others: installed files (`Verify.Files`), compatibility checks (`Compat.Check`), mod checks, conflicts
   ([Load order and conflicts](load-order-and-conflicts.md)), lost or orphaned merges, saves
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
9. **Caches.** Clearing the game caches is suggested at 2 GB or after a session that did not end normally
   ([Mod tools](mod-tools.md#clear-game-caches)).

## Settings

| Menu label | Key (`settings.json`) | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Apply safe fixes without asking | `FixWithoutAsking` | switch | Off | | Play fixes the fixable compatibility findings without asking; off, it asks; *Repair or remove* can undo them. The earlier `FixSafeAutomatically` (on) is not carried over |

## Compatibility and interactions

- Health's Graphics tile reads the renderer from the scan of `Game\Bin`; its Game settings tile reads `Options.ini` and
  `Resource.cfg`.
- The health card on [Home](home-and-play.md) shows the same state and the first finding.

## Tools

Below the checks, Health lists the tools a source brings: one section per source, one row per tool, a section with no
tool left out. *Apex Radiance tools* come from `apex.tools.json` beside the launcher (shipped with an empty list);
*Sims 3 Modernization tools* come from `Game\Bin	s3native.tools.json` and show only when `Game\Bin	s3native.asi` is there
too. The launcher knows no tool by name: a row shows the manifest's title, description, minutes and options, and *Run*.

```json
{
  "schema": 1,
  "version": "1.0",
  "tools": [
    {
      "id": "gpu-time",                  // unique in the file
      "title": "GPU time",               // shown as written (English)
      "description": "Measures the frame cost of each effect.",
      "minutes": 3,
      "kind": "exe",                     // "ps1" (default, run by powershell.exe) or "exe"
      "runner": "tools/GpuTime.exe",     // relative to the source's folder, no "..", no drive
      "args": ["--launcher"],
      "options": [ { "id": "quick", "label": "Quick", "args": ["--short"] } ],
      "result": "bench-v1",              // any other value: the generic view
      "needsGameClosed": true,
      "drivesGame": true                 // default true; false may run beside another tool
    }
  ]
}
```

(The comments are for this page; the file is plain JSON.)

- **Runner rules.** Runners stay inside their source's folder (Modernization: `Game\Bin`; Apex Radiance: the launcher's
  folder); `ps1` runs `powershell.exe -NoProfile -ExecutionPolicy Bypass -File <runner>`, `exe` runs the file itself. The
  arguments are the tool's `args`, the chosen option's `args`, then `-ResultJson <path>`, always as an argument list.
- **Protocol.** The runner prints `progress: <0-100> <text>` lines and `result: <path>`, writes the result JSON and exits
  0 (passed), 1 (failed) or 2 (cancelled). *Cancel* ends the runner's process tree; the next run tidies up.
- **Result JSON** (schema 1): `status` (`pass`, `fail`, `cancelled`), `reason`, `version`, `started`, `minutes`, `log`,
  `report_zip`, optional `metrics` (`[{"source","name","value","unit"}]`, shown as a table for any tool) and, for
  `"result": "bench-v1"`, `arms` (`name` `on`/`off`, `fps_avg`, `fps_p1`, `hitch_p99_ms`, `hitch_max_ms`, `over_250`,
  `over_1000`), shown as FPS average, 1% low, hitch p99 / max and long freezes, with the difference for two arms. A
  failure shows `reason` and *Open log folder*.
- **One at a time.** Tools that drive the game (`drivesGame`, default true) run one at a time across both sources and not
  while the game runs from Play; Play is off while one runs. A tool takes `Game\Bin	s3tools.lock`
  (`{"pid","tool","started"}`): a live pid is busy, a dead one is stale (the next run tidies up).
- **Adding a tool (Apex Radiance).** Add an entry to `apex.tools.json` and a runner that follows the protocol. A
  measurement that should join the Sims 3 Modernization benchmark is a collector: `Game\Bin\<name>.benchcollector.json`,
  which its benchmark runner calls during the run; its numbers come back as `metrics`.
- The last passed run is kept in `settings.json` (`LastToolRunAt`, `LastToolRunText`) and shown as *Last run*; the result
  file of the last passed benchmark is `LastBenchPath`.
- **A report can carry the benchmark.** In *Report a problem*, *What kind of problem?* (Not sure, Crash or error, Stutter
  or slow, Looks wrong) only steers the benchmark; it is not sent. When a last benchmark result exists, *Attach my last
  benchmark result (date, FPS average)* is shown: ticked by default for *Stutter or slow*, unticked for the others, and the
  player can change it. For *Stutter or slow*, when the Sims 3 Modernization tools offer a `bench-v1` tool, *Run benchmark
  first* closes the dialog, opens Health, runs that tool exactly as its *Run* does (same lock and game-running rules,
  progress and Cancel there), then reopens the report with what was typed and the new result attached. Attached, the result
  JSON goes into the report zip as `benchmark/<file>` (scrubbed like the logs, outside the 24 MB list) and the create
  request gets the optional `bench`: `{"started","version","mode":"quick|compare","noise","arms":[{"name","fps_avg",
  "fps_p1","hitch_p99_ms","hitch_max_ms","over_1000"}]}`. Only fields the result has are sent; `mode` is the result's
  `mode` or compare for two arms; `noise` is the result's `noise` (default false). Unticked, nothing of it is sent.
  Source: [`ReportBench.cs`](../../../installer/ApexSetup.Core/ReportBench.cs).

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

- [installer/README.md](../../../installer/README.md#compatibility-fixes): the full list of compatibility fixes and
  suggestions
- [Validation](../../validation/installer.md)
