# Release process

How a version of Apex Radiance is reviewed, documented and published. Building and installing are in
[workflow.md](workflow.md); documentation rules in [DOCUMENTATION-STANDARD.md](DOCUMENTATION-STANDARD.md); public
wording in [PUBLIC-TEXT-POLICY.md](PUBLIC-TEXT-POLICY.md).

## 1. Review

Every release is reviewed on its exact commit before publication.

- **Independent review** of substantive code: a reviewer who did not write the change traces concrete failure cases,
  regressions and missing validation in the combined release diff. Findings are settled with code, reproductions and
  tests; uncertainty without evidence stays recorded as such. Documentation-only changes get a focused direct review.
- **Correctness:** real callers, invalidation and stale caches, resource lifetime, error paths, concurrency, state
  restoration, supported game versions and configuration or profile migrations, traced end to end.
- **Regressions:** behaviour outside the changed path, enable and disable transitions, defaults, loading, device reset,
  resolution changes and interactions with other features.
- **Visual preservation:** intended visual changes are documented. Unchanged features are compared against a verified
  baseline in the same scene, camera and settings. Intensity, quality, resolution, light counts or update latency are
  never reduced as an optimization without an intended, documented visual change.
- **Performance:** repeated work, allocations and synchronization, including work outside the profiler's measured
  region. Frame-time gains are claimed only from representative measurements.
- Each actionable finding has a severity, file and line, trigger, impact and fix or required evidence. Demonstrated
  issues are fixed in small commits and the affected checks rerun. A change added after the review is reviewed before
  publishing.

## 2. Documentation

- Feature pages describe the code at the release commit (defaults, ranges, keys, labels, dependencies, limitations).
- Validation pages record the checks that ran on the release commit in *Latest results*; unverified gameplay stays in
  *Open checks*.
- `docs/releases/<version>.md` follows [releases/README.md](releases/README.md) and is added to its index; released
  features are marked "Released in <version>" in their Status tables and in [README.md](README.md).

### Promoting a development switch

Before tagging, list every use of `DevSwitches::` in the release diff and record a decision for each switch in the
release PR: shipped on (`kShipped`), kept developer-only, or removed. A shipped switch needs its feature page to
describe it (with "No setting" in the Settings table when it has no menu option), its validation page to list its
open checks, and its known blockers either settled or stated in the release notes' known limitations. The table of
switches in [workflow.md](workflow.md#development-switches-dev_build) is updated in the same change.

## 3. In-game What's new

The What's new page (Help), also opened from the version at the end of the menu's rail (`apex_changelog.cpp`):

- The new version goes at the top of `kReleases` with its release date; older versions live on the GitHub releases page.
- Lines come from `docs/releases/<version>.md`, sorted into `added`, `improved` and `fixed`; empty sections are left out.
- Each line is one short sentence in the player's words (about 5 to 15 words), present tense, naming the feature by its
  menu name, with no ending period, internal names, addresses, test counts, marketing adjectives or emoji. A fix line
  states what now works ("Depth Blur waits until the world has loaded"), never "Fixed an issue where…".
- `headline` (optional): one sentence (about 110 characters at most) on what players will see; the version picker shows
  an x.y.0's `headline` when it has no `seriesHeadline`. Nothing pops up after an update: Help on the rail
  shows a dot until What's new is opened.
- A series' x.y.0 carries the page: `highlights`, short titles (about 30 characters) of the main changes, the "Also in
  x.y" rows, with `highlightLines` (one muted line each) and `highlightIcons` (a name from `ui/icons.h` each); `seriesHeadline`, the
  series' line in the version picker (else its `headline`); `featured = true` draws the featured Atmosphere card. A
  patch (x.y.1...) gets only its lines, shown in an "In x.y.z" card above the x.y.0's.
- `targets`, one per highlight in the same order: `"<tour stop>|<row label>"` (`"lighting-fixes|Body hair fix"`; the tour
  stop names are `kTour` in `apex_gui.cpp`, the label is the row's English label), `""` for a highlight with nothing to
  open (that row gets no chevron).
  The target rows get a "New" chip and their page a "New" chip, its workspace a dot, until the player opens that page and part (for the whole
  series: a patch keeps the x.y.0's), so fill them for every highlight that has a menu row; check each row lands on its
  setting in the menu.
- Short lines (43 English characters at most, one line on the page): merge lines on one subject ("doors, arches and glass" in one
  line). Write each as "Area: what changed"; the area is shown muted before the text, so never repeat it in the text.
  Numbers of performance work and internal detail stay in the GitHub notes. A line under `fixed` may name what was wrong
  ("lamp light leaking through floors"): the menu lists it under Fixed. Apex Launcher lines start with "Apex Launcher"
  (an older series' page groups them in their own folded card).
- Every line is translated into all 21 menu languages (`i18n/tr_menu.cpp` and the `lang_<code>.cpp` tables).
- `APEX_VERSION_NUMBER` in `apex_version.h` matches the newest entry; the end of the rail shows it.

## 4. Build and publish

0. Refresh the built-in shaders: start the release build once on Windows with no `ApexRadiance_ShaderCache.bin` in the
   Apex Radiance folder, then copy the file it writes to `resources/ApexRadiance_ShaderCache.bin` and build again; the
   next start must log `N Apex shaders taken from the ones built into the ASI` and `0 to compile`. When the start writes
   no file, every shader was already built in and the resource is current ([steam-deck.md](features/steam-deck.md)).
1. Build the standard flavor (with the developer tools, no `APEX_NO_DEV_TOOLS`) once from the reviewed commit
   ([workflow.md](workflow.md#1-build)); run `tools/i18n_check` and `perl tools/menu_audit.pl .`. Since 2.13.1 the release
   asset is this build: developer mode ships off (`developer_mode = false`, enabling it asks for confirmation), and while it
   is off the build runs and logs as the players' build. (2.13.1 testing: a game session with the `APEX_NO_DEV_TOOLS` build
   behaved differently from the standard one with developer mode off; the cause was not found.)
   Every change to Apex Launcher (formerly Apex Radiance Setup) raises `<Version>` in `installer/ApexSetup/ApexSetup.csproj` in the same change (patch for fixes
   and texts, minor for features): Setup 1.1.0 and later offer a newer version of themselves from the latest release by
   that version, so a change without it never reaches players who already have Setup.
   Build Apex Launcher from the same commit: `dotnet run --project installer/ApexSetup.Tests -c Release`, then
   `dotnet publish installer/ApexSetup -c Release -o installer/publish` (one self-contained exe,
   [workflow.md](workflow.md#apex-launcher), [Apex Launcher](features/launcher/README.md)); `installer/publish/ApexLauncher.exe` is attached to the release twice, as
   `ApexLauncher.exe` and as `ApexRadianceSetup.exe` (the same bytes): Setups before the launcher update themselves only
   to an asset of that name whose product name is "Apex Radiance Setup", which the launcher keeps (`<Product>` in `ApexSetup.csproj`).
2. Test the build in game and record the results in the validation pages.
3. The release PR is titled `release: X.Y.Z`; merging and publishing are maintainer actions.
4. Publish to `loinyx/Sims3-ApexRadiance` as `Apex Radiance X.Y.Z` with these files, each labelled: `ApexLauncher.exe`
   (Apex Launcher, recommended), the same exe as `ApexRadianceSetup.exe` (for Setups before the launcher) and `Apex-Radiance-X.Y.Z-Manual-install.zip`, one folder `Apex Radiance X.Y.Z - Manual install`
   with `How to install.txt` (`.github/scripts/manual-install.txt`, version filled, CRLF), `ApexRadiance.asi`, `ApexRadiance_Plants.bin`, `ts3wrap.exe`
   and `RTX Remix bridge\` (the bridge package of `native/remix-bridge/package.ps1`, unzipped, `.trex` included). Setup 1.1.2
   and later install the ASI, `ts3wrap.exe` and the bridge from that zip; Setups before it need loose files and fail on these
   releases, so the notes ask for the new Setup. The release goes out with
   player-facing notes checked with `python tools/public_text_check.py --text-file`. The Nexus workflow derives its
   changelog and file description from that body, and zips the main Nexus file: `READ ME.txt` (`.github/scripts/nexus-readme.txt`) and `ApexLauncher.exe` at the top
   and a `Manual install` folder with `ApexRadiance.asi` and `How to install.txt` (`.github/scripts/manual-install.txt`;
   a release without the exe zips the ASI alone). When the release also carries `Apex-Radiance-RTX-Remix-bridge.zip`
   (`native/remix-bridge/package.ps1`) and the repository variable `NEXUS_BRIDGE_FILE_ID` is set, the workflow uploads
   the zip as a new version of the bridge's own Nexus file; without the variable the zip stays on GitHub only. The notes
   open with a bold headline (the release's theme in a few words) and one short paragraph on what the player will
   notice, then one `## ` section per menu area the release changes (for example `## Banding Fix`, `## Night Lights`,
   `## Performance`), then `## Fixes`, and end with `## Install`: Apex Launcher first (download
   `ApexLauncher.exe` from the release, run it, pick the game, click Install), then the manual steps of the
   [README](../README.md#installation) (the ASI loader, `ApexRadiance.asi` into `Game\Bin`, the optional renderer,
   updating by replacing the file). No upgrade section; the release title carries the version:

   ```
   **<headline>**

   <one paragraph, two sentences at most, in the player's words>

   ## <menu area>
   - <what the player gets or what looks better>
   ## Fixes
   - <the problem that is gone, in the player's words>
   ## Install
   <Apex Launcher first, then the manual steps>
   ```

   One short line per item, about 5 to 15 words, no ending period, no area prefix inside the lines (the section names
   it), related changes merged into one line. The lines follow the in-game What's new. The tone is natural and warm,
   with a light The Sims flavour (Sims, the lawn, the living room, the neighbourhood at night) and never overdone: no
   puns, Simlish, emoji, exclamation marks or marketing words; say what the player sees, not how it works.
5. After publication, verify that the published asset matches the reviewed build (version and SHA-256) and that the
   Nexus workflow succeeded. Publication does not validate gameplay.

## 5. Beta releases

`tools/development/release.ps1` does the build, the version checks, the packaging and the publishing of a beta or a stable
release; the order of work is in the [`apex-release` skill](../.agents/skills/apex-release/SKILL.md). A beta's release
body is the dialog the launcher shows after installing it.

The beta channel gives players who turn on *Beta versions of Apex Radiance* in Apex Launcher's Settings the next
version before everyone else; the launcher installs it like any update (on Play, when *Install updates when I press
Play* is on), and the launcher's own update comes from the same release.

1. Develop the next version on its release branch as usual; `main` keeps the last stable release.
2. Set `APEX_BETA_BUILD` in `apex_version.h` to the beta's number (1, 2, …) for the version the beta leads to, and
   build as in section 4. The ASI then reports `X.Y.Z-beta.N` at the end of its menu's rail and in ProductVersion, which is how the
   launcher tells one beta from the next. Raise the launcher's `<Version>` for every beta and again for the stable
   release: a launcher updates itself only to a higher version, so a stable build with a beta's number never reaches
   beta players.
3. Publish a GitHub **prerelease** tagged `vX.Y.Z-beta.N` with the same assets as a release (`ApexLauncher.exe`,
   `ApexRadianceSetup.exe`, the manual-install zip). Prereleases never become the repository's latest release, so
   players on the stable channel do not see it; the Nexus workflow skips `-beta.` tags.
4. The stable release of that version sets `APEX_BETA_BUILD` back to 0 and is published as in section 4: beta players
   move to it, since a release is newer than its betas.
5. Before publishing either, check that the ASI's ProductVersion in the manual-install zip matches the tag without its
   `v` (`5.0.0-beta.1` for `v5.0.0-beta.1`, `5.0.0` for `v5.0.0`). A beta built with 0 would keep beta players from the
   stable release; a stable build with a beta number would be offered again at every Play.
