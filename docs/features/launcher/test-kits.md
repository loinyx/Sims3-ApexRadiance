# Apex Launcher: Test kits

A player who sent a report with Send report gets the test fix for that report inside the launcher, in
[Your reports](health.md), instead of through Discord. A kit can change Apex Radiance, Sims 3 Modernization's mods
(ts3fixes, ts3native) or both. When a fix exists but is not in the installed release yet, the report says so.

## Status

| | |
|---|---|
| Availability | Released in 4.3.0; a mod replaced where the player has it, kit files locked on the Mods screen, removal that keeps the player's changes: Released in 4.3.5; kits looked for in the report's own repo, signed per repo, built by Build test kit: Released in 4.3.7; Apex Radiance kits with the restart host and the RTX Remix bridge, the question before Play: Released in 4.3.10 |
| Default | Nothing changes until the player presses Install on a kit |
| Menu | Health > Your reports: a block in the report's card; a notice on Home |
| Configuration | `Game\Bin\Apex Radiance backup\kit\` (the record, staged files and backups); `%LOCALAPPDATA%\Apex Launcher\kits\` (`active.json`, one folder per kit); `reports.json` (`Labels`, `Milestone`) |
| Source | [`Kits.cs`](../../../installer/ApexSetup.Core/Kits.cs), [`MainWindow.Kits.cs`](../../../installer/ApexSetup/MainWindow.Kits.cs), [`Reports.cs`](../../../installer/ApexSetup.Core/Reports.cs), [`RelayClient.cs`](../../../installer/ApexSetup.Core/RelayClient.cs), [`KitsTests.cs`](../../../installer/ApexSetup.Tests/KitsTests.cs) |

## The problem

A fix for one player's report used to reach them as a file in a Discord message: copied by hand into `Game\Bin` or the
Mods folder, with no record of what it replaced, no way back, and an Apex Radiance update that could overwrite it
without anyone noticing. Whether it worked came back as a chat message, if at all.

## How Apex Radiance solves it

Kits are built by GitHub Actions and published as public prereleases of the repo the report's issue is in:
`loinyx/Sims3-ApexRadiance` for Apex Radiance and "not sure" reports, `rodneypantonial/sims3-modernization` for Sims 3
Modernization's. Issue numbers repeat across the two repos, so a kit is only ever looked for in its issue's own repo. No
new server: the existing report relay only receives the player's answer.

1. A player sends a report. The relay opens GitHub issue `#N`.
2. Apex Radiance: a maintainer runs **Actions > Build test kit** (`kit-build.yml`) with the issue number, the commit or
   branch, a title and the days until it expires (optional: the Apex Radiance release it needs, the game editions, the
   fix's pull request, and **bridge** when the fix touches the RTX Remix bridge). It builds the public `ApexRadiance.asi`
   and `ts3wrap.exe` on a hosted Windows runner (with **bridge**, also the bridge and its DXVK: `d3d9.dll`, `bridge.conf`,
   `dxvk.conf` and the `.trex` folder), waits for a maintainer's
   approval on the `kits` environment, signs `manifest.json` and publishes the prerelease `kit-<N>-<rev>` (rev: one above
   the highest `kit-<N>-*` tag), never marked latest. Sims 3 Modernization: a maintainer pushes `kit/<N>-<slug>` in
   their repo and their `kit-build.yml` does the same.
3. At start and at most once an hour, the launcher lists the releases (every page) of each repo the player has open
   reports in, keeps the tags `kit-<N>-<rev>` of the player's report numbers in that repo (the highest rev, compared as a number) and reads each kit's
   `manifest.json`. The issues' labels and milestone come with the report states the launcher already reads.
4. The report's card shows the kit between its title and its timeline: **Test fix ready** with what it changes, until
   when, and **Install**; or **Test fix unavailable** with the reason. The timeline's next step reads
   *Next: you test the fix*. Home shows a notice once.
5. Install downloads `kit.zip`, checks it, stages its files in the game's own backup folder
   (`Game\Bin\Apex Radiance backup\kit`) and checks those copies again, backs up every file it replaces there, writes
   the record, then copies. When `Game\Bin` needs administrator rights, a copy of the launcher run as administrator does
   it without a window (one Windows prompt); the record and backups are then as protected as `Game\Bin` itself. A mod
   file the player already has elsewhere in `Mods\Packages` (outside merges) is replaced where it is, never added beside
   it, so the game never loads two copies. The kit's files are locked on the Mods screen: never moved, turned off or
   merged. Install writes what it added and replaced to the launcher log.
6. After each session with the kit, the launcher counts the kit's log checks in the logs that session wrote. The card
   asks *Is the problem gone?* with **Works now** and **Still broken**; Still broken opens Send report with the kit's
   name filled in. Until the player answers, the next Play asks first, the way updates do: *Did the test fix work?* with
   **Works now**, **Still broken** (a box for what still happens, and when) and **Ask me later**; the game starts
   after it either way. The answer, and the counters once they reach their minimum, go to the relay.
7. The kit comes out when the player removes it (the bin icon), when it expires, or when the latest releases hold every
   fix it carries. Removal puts every file back exactly; both survive a launcher restart. A file the player changed
   since, or a place that is gone (a folder renamed, another Documents folder), is left as it is, and the player's
   original from before the kit goes to `Backups\<game>\Kit leftovers` instead of being deleted with the record. Removal
   writes what it restored, deleted or left to the launcher log.

While a kit with an Apex Radiance part is in the game, Apex Radiance's update waits (Components says so); the same for
Sims 3 Modernization's part.

### Release assets

Each `kit-<N>-<rev>` prerelease has:

- `kit.zip`: the files, laid out relative to `Game\Bin` and the Mods folder (see `target`).
- `manifest.json`
- `manifest.json.sig`: Ed25519 signature over the exact bytes of `manifest.json`, base64.

### manifest.json

```json
{
  "schema": 1,
  "kitId": "kit-812-2",
  "report": 812,
  "title": "Speed keys ignored after a direct start",
  "created": "2026-12-03T06:00:00Z",
  "expires": "2026-12-31T00:00:00Z",
  "game": { "editions": ["steam-1.67", "ea-1.69"] },
  "apex": {
    "baseRelease": "4.2.3",
    "repo": "rodneypantonial/Sims3-ApexRadiance",
    "sha": "d149ac66b9c38a42ef994914c26a3d9c2d03980e",
    "pr": "loinyx/Sims3-ApexRadiance#183"
  },
  "ours": {
    "repo": "rodneypantonial/sims3-modernization",
    "sha": "<commit>",
    "switchesOn": ["editmodeclear", "unpausewatch"]
  },
  "files": [
    { "path": "ApexRadiance.asi", "target": "bin", "sha256": "<hex>", "size": 15398912 },
    { "path": "ts3wrap.exe", "target": "bin", "sha256": "<hex>", "size": 412160, "part": "restart-host" },
    { "path": ".trex/d3d9vk_x64.dll", "target": "bin", "sha256": "<hex>", "size": 9123840, "part": "bridge" },
    { "path": "ts3fixes.package", "target": "mods", "sha256": "<hex>", "size": 123456 }
  ],
  "containsFixes": [
    { "repo": "loinyx/Sims3-ApexRadiance", "pr": 183, "sha": "d149ac66b9c38a42ef994914c26a3d9c2d03980e" },
    { "repo": "rodneypantonial/sims3-modernization", "sha": "<commit>" }
  ],
  "confirm": {
    "logChecks": [
      { "file": "ApexRadiance_LOG.txt", "pattern": "The scripts asked for editInGameMode", "min": 1, "meaning": "Apex guard ran" },
      { "file": "ts3fixes.log", "pattern": "\\[UnpauseWatch\\] bypass", "min": 1, "meaning": "blocked unpause was fixed" }
    ]
  }
}
```

- `apex` or `ours` may be absent: a kit can be Apex Radiance only, Sims 3 Modernization only, or both.
- `target`: `bin` = `Game\Bin`, `mods` = `Mods\Packages`. No other value.
- `part` (optional): which piece of Apex Radiance a `bin` file belongs to. Absent or `apex`: always installed;
  `restart-host`: only where `Game\Bin\ts3wrap.exe` exists; `bridge`: only where the RTX Remix bridge is installed
  (`Game\Bin\.trex\d3d9vk_x64.dll`). Files of other parts are skipped, so a kit never adds the bridge to a game
  without it; an unknown part is skipped too. A kit left with no file for the game is refused.
- `path` stays inside its target: absolute paths, drive letters, `..` and anything that resolves outside are refused.
- `game.editions`: `<edition>-<major>.<minor>` of the installed game (`steam-1.67`, `ea-1.69`).
- `containsFixes` is what "already in a release" is checked against: a `pr` merged into the latest release's history,
  else a `sha` that is an ancestor of the latest release's tag (GitHub's compare API across the fork network).
- `logChecks[].pattern` is a .NET regular expression (two-second limit per log). The files are looked for in Apex
  Radiance's Documents folder, `Game\Bin`, `Game\Bin\Apex Radiance` and the game's Documents folder.

### Rules the launcher follows

- It never installs a kit whose signature fails against the public keys built into the launcher, whose files differ in
  size or hash from the manifest, whose paths break the rules above, whose `expires` has passed, or whose
  `game.editions` / `apex.baseRelease` do not match what is installed. The card says why in one line.
- Install and removal run only while The Sims 3 is closed. A kit that expires or is released during a session comes out
  after the game closes.
- One kit at a time; a newer rev for the same report replaces the old one.
- The administrator copy installs only from a folder under `kits\`, checks it again itself, and copies only the files it
  staged and checked in the game's backup folder. Removal reads the game's own record, never the launcher's data, and
  touches only files inside that game's `Game\Bin` and `Mods\Packages`; for the administrator copy a Mods folder that is a
  link to another place (a junction) is refused.
- A finished report whose kit is still in the game keeps its card, so the kit can be removed there.
- Apply, Repair and Uninstall everything respect the kit: Apply and Repair leave the held part alone, and Uninstall
  everything takes the kit out first.

### Notices

| Label / state | Launcher text |
|---|---|
| `fix-in-kit` | Home: *A test fix is ready for your report* |
| `fix-in-experimental` | Timeline: *Fixed in the experimental build* |
| milestone `vX` | Timeline: *Next: the fix ships in vX* |
| closed as fixed, milestone at or below the installed version | Finished list: *Fixed in your installed version* |

A new `fix-in-kit` or `fix-in-experimental` label, or a new milestone, marks the report unread.

### Relay endpoint

`POST /me/reports/<N>/feedback` (signed in, the player's own reports, rate-limited like uploads), body
`{ kitId, repo, source: "counters"|"player", answer: "works"|"broken", note, logChecks: [{ pattern, count }], gameEdition, apexVersion }`.
The relay comments on issue `#N` and sets `kit-works` (Works now, or counters reached without Still broken) or
`kit-fails` (Still broken). Counter-only messages go once per kit; a later button press replaces an earlier one. No log
content leaves the PC.

### Signing

An Ed25519 key pair per repo. The private key (the 32-byte seed, base64) lives only as the GitHub Actions secret
`KIT_SIGNING_KEY` of the `kits` environment, which needs a maintainer's approval to run; the job that builds the
pushed code never sees it. The public keys are a list per repo (`Kits.KeysOf`; Apex Radiance's in `Kits.Keys` since launcher 2.5.7, replaced in 2.5.17: the first seed never reached the secret), so a kit signed for one repo is refused in the other; a new key
ships in a launcher release before the old one is dropped. The launcher verifies with its own RFC 8032 implementation (no extra library), checked against the RFC's test
vectors.

### Build notes (Apex Radiance's side)

- `kit-build.yml` carries `ApexRadiance.asi` only (target `bin`); `containsFixes` is the built commit (and the pull
  request when given), so the kit comes out once a release holds it.
- A kit cannot carry a launcher update: launcher changes reach players through a launcher release.
- `nexus-upload.yml` and `nexus-changelogs.yml` skip `kit-*` tags; the launcher's update check ignores prereleases and
  reads 100 releases so kits cannot push the real ones off the page.

### Build notes (Sims 3 Modernization's side)

- Apex Radiance part: built from the fork commit in `apex.sha` on a GitHub-hosted Windows runner with Apex Radiance's
  own build script.
- Sims 3 Modernization's mods: the managed build needs the game's assemblies, which are never in git or on hosted
  runners. It runs on their self-hosted runner, only for kit branches they push, never for pull requests from forks.
- Kits carry real fixes only, on every session, with light logging.

## Compatibility and interactions

- Works on both editions and with every renderer: a kit only replaces files.
- GitHub allows 60 reads an hour per address without sign-in: one check at start and one an hour stay well below it.

## Limitations

- `Kits.Keys` holds only Apex Radiance's key until Sims 3 Modernization's signing key exists: their kits are refused as
  unsigned until then. Any built-in key is accepted for either repo.
- `POST /me/reports/<N>/feedback` is not on the relay yet; answers stay on the PC and are sent once it answers.
- The relay endpoint is addressed by issue number; the body's `repo` says which repo's issue it is.
- The player's report numbers come from the reports sent from this PC, not from the relay.
- A log that keeps growing across sessions is counted whole again after each session.
- Seen end to end through the launcher's own screens with a test key and a local stand-in for GitHub and the relay:
  listing, download, signature, install (files and record checked by hash), Works now posted to the stand-in, removal
  putting every file back. Not seen: a real kit, key or relay endpoint, the administrator copy's path (it needs a
  Windows prompt), and the counters after a real session (covered by `KitsTests.cs`).

## See also

- [Health](health.md): Report a problem, Your reports, How reports work
- [Elevation](elevation.md): the administrator copy without a window
