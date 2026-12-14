---
name: apex-release
description: Publish an Apex Radiance release, beta (X.Y.Z-beta.N) or stable. Use when asked to launch, publish or ship a beta or a new version.
---

# Releasing Apex Radiance

`docs/release-process.md` holds the rules; this is the order of work. Publishing needs the maintainer's approval.

## Beta

Players on *Beta* (Apex Radiance's block in Components, or Settings) get the newest `-beta.N` prerelease when it is
newer than the latest release. **The release body is the dialog they must read after installing it**, so write it for a
player: `## New`, `## Fixes`, `## What to test`, short `- ` lines, no internal names. An `## Install` section is hidden
by the launcher.

1. On the version's `release/X.Y.Z` branch, in `apex_version.h` set the version and `APEX_BETA_BUILD` to N (1, 2, ...).
2. Raise `<Version>` in `installer/ApexSetup/ApexSetup.csproj` (every beta, or the launcher never updates itself).
3. First beta of a version: add its What's new entry in `apex_changelog.cpp`, translated (`i18n/TRANSLATING.md`).
4. Write `docs/releases/X.Y.Z-beta.N.md` (the body), commit and push.
5. `powershell -File tools\development\release.ps1 -Version X.Y.Z-beta.N -Notes docs\releases\X.Y.Z-beta.N.md`
   builds and checks everything without publishing. Try the build in game.
6. The same command with `-Publish`. It makes a prerelease: stable players and Nexus do not get it.

## Stable

Same steps with `APEX_BETA_BUILD 0` and `-Version X.Y.Z`, after the review and documentation steps of
`docs/release-process.md`; merge the `release: X.Y.Z` PR first and run the script on `main`. Beta players move to it.

## When the script stops

Each check names what to fix. Do not edit the script to get past one, and do not move or reuse a published tag: a
wrong beta is followed by the next number.
