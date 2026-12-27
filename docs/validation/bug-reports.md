# Report a problem and screenshots: validation

The feature is described in [features/bug-reports.md](../features/bug-reports.md). It must:

- Write every capture into a new folder, never overwrite or delete one by itself, and complete it with the log,
  settings, crash file and explanation.
- Keep files safe while output is pending: no deletion, no session start or end, retry without repeating the
  measurement.
- Save one filtered player screenshot per key press, restore the game's interface and the overlay afterwards, and
  never trigger the game's own unfiltered screenshot as well.

## Automated tests

All in [`tools/report_check`](../../tools/report_check/README.md); build and run as described there (x86 MSVC prompt,
Python 3, the static x86 vcpkg ImGui). They use temporary files and an ImGui context; they do not run the game or
validate its GPU, lighting, loading transitions or the point selection callback.

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `report_check.cpp` | Capture storage, atomic descriptions, collections, removal and Undo, real WIC image failure and retry, the player screenshot target in an isolated game Documents `Screenshots` folder | README | None |
| `menu_253_check.cpp` | The current Report page drawn with the real Violet widgets, fonts, icons and translation tables: EN/PT/ES/FR, normal and narrow layouts, idle, recording, pending save, failure, the post-save notes form; clicks the real buttons; 24 notice cases (four languages, three widths, two font sizes: first-frame centering, full one-line text) | README (`extract_menu.py` first) | ImGui |
| `recorder_check.cpp` | Production request, cancel and deadline bodies | README | None |
| `overlay_check.cpp` | Overlay clock and the extracted loading gate against simulated state | README | None |
| `control_layout_check.cpp` | Profile picker and shared control geometry: popup stack, adjacent heights, text ink centres, EN/PT/ES/FR at two scales | README | ImGui |
| `menu_check.cpp` | Superseded staged redesign; historical only | - | - |

Native PNG previews use CPU rasterization and real WIC output; they do not prove DX9 driver behaviour or performance.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-27 | `fix/stack-guard-pages` | `tools/crash_trace_test/run.ps1` with four new checks (a stale read into the end mark of another thread's stack: by other code the mark stays gone, by Apex's code it is back, twice, and the stack still grows) | Passed, 22 checks, 0 failed | x86 console program |
| 2026-12-27 | `fix/stack-guard-pages` | In game: Steam 1.67.2, RTX Remix bridge, night on a large custom world, 8 minutes, the lights of a house with 17 rooms switched 169 times | Passed: no crash, no error line; the fault itself is random and was not repeated in game | RTX Remix bridge |
| 2026-12-04 | `0c4ae39d` | In-game runner `crash-script-frames` (Steam 1.67.2, a script calls an internal call no ASI registered: crash at EIP 0) | Passed: the report lists `ApexTestAgent.CrashProbe.Missing`, its caller and the game's task frames; nested classes print without their outer class | Steam TS3W |
| 2026-12-04 | `95dfeae9` | Public x86 build with the crash report's script frames | Passed | MSBuild |
| 2026-12-04 | `95dfeae9` | `ApexSetup.Tests` (Send logs: mods inventory, duplicate script assemblies, byte-identical copies, one name in two folders, packages too deep, the launcher's move logs) | All passed, 1410 checks in the whole suite | .NET |
| 2026-12-01 | release/4.3.0, session logs | Public x86 build | Passed | MSBuild |
| 2026-12-01 | release/4.3.0, session logs | `ApexSetup.Tests` | All passed, 6 new session checks (name shape, EA app parameters, log found by name in the current log and in `Logs\`, unknown name, own crash report) | .NET |
| 2026-12-01 | release/4.3.0, session logs | Game started with `APEX_SESSION`, then without | Header with the launcher's name; `Features on`; heartbeat at 1 min (address space, fps, longest frame); after the game was ended, the next start copied its log to `Logs\<started>_<name>.txt`, named itself `G-...` and reported the unclosed session | Steam 1.67.2, RTX Remix bridge |
| 2026-10-02 | `2.5.4-rc-display-report253` | Unified Release x86 build | Passed without reported warnings or errors | MSBuild |
| 2026-10-02 | `2.5.4-rc-display-report253` | `menu_253_check` | 40 native UI cases passed across EN/PT/ES/FR, two widths and font scales (idle, recording, pending save, failure and retry, notes form); existing descriptions preserved; unnamed captures and completed sessions got factual metadata | None |
| 2026-10-02 | `2.5.4-rc-display-report253` | `report_check` | 52 checks passed, including screenshot completion, failure and retry, file-operation protections | None |
| 2026-10-02 | `2.5.4-test-report-library` | `report_check` | 52 checks passed (UTF-8 descriptions, required body validation, atomic edit preservation, collisions and Undo, collections, real WIC failure and retry) | None |
| 2026-10-02 | `2.5.4-test-report-library` | `recorder_check` | 10 request, cancel and auto-save scenarios passed | None |
| 2026-10-02 | `2.5.4-test-report-library` | `overlay_check` | 15 clock and startup-gate checks passed (ImGui averaging after 70 s without a drawn menu, genuine 500 ms frames kept, simulated load and unload) | None |
| 2026-10-02 | `2.5.4-test-report-library` | `menu_check` | 312 frames in four languages and two sizes with no missing translations or ImGui assertions; 18 interaction checks; 120 notice regression cases | None |
| 2026-10-02 | 2.5.4 hotfix | One-click capture and translation checks | Passed | None |

## In-game test plan

1. Load a world, open Report a problem, Save a report. **Expected:** a notice, a new `... Report` folder with log,
   settings and `About this capture.txt`, and the "Capture saved" form.
2. In the form, try Save capture with a blank title. **Expected:** disabled. Enter a title and save. **Expected:**
   `User notes.txt` starts with `Title: <title>`; the list shows the title.
3. Save another capture and press Cancel in the form. **Expected:** that new folder is deleted; older captures stay.
4. Start a session, take a recording, a light capture and a snapshot, end the session. **Expected:** one `... Session`
   folder with `HH-MM-SS <kind>` subfolders and `About this session.txt`; no form while the session was open.
5. Delete a capture (two clicks within 4 s). **Expected:** it disappears; the open session cannot be deleted.
6. Press the screenshot key in game. **Expected:** the interface disappears for one frame, "Screenshot saved", and a PNG
   in `Documents\Electronic Arts\The Sims 3\Screenshots` with Apex effects and without the game interface; the game
   does not save a second, unfiltered shot.
7. Turn "Hide game UI in screenshots" off and repeat. **Expected:** the interface is in the PNG.
8. Press F10 before taking a screenshot (interface hidden). **Expected:** it stays hidden afterwards.
9. With the menu open, save a capture with Include a screenshot on. **Expected:** `Screenshot.png` without the menu.

## Confirmed in game

- 2.5.0 to 2.5.5: the Report page, sessions, captures and their screenshots were used to report and diagnose lighting
  problems.

## Open checks

- 4.3.5 crash report script frames: seen in a real script crash on Steam 1.67.2. Still to check: a crash on a thread
  with no script says `none`; the TLS signature and the frame layout on the EA app version 1.69 (only the Steam 1.67.2
  address is known).

- 4.3.0 session logs: the closing line after a normal quit, a crash report's session line, log tail and `Crashes\`
  copy, the Detailed log switch, Play from Apex Launcher (Steam and the EA app) and the memory warning past 3,500 MB
  not yet seen in game.

- 2.15.1: screenshots to *Another folder* (folder dialog, Change, a removed drive falling back to the game's folder, a
  profile with *Another folder* on a PC without a chosen folder) not yet tested in game.
- Player screenshot in game: message-pump timing of the posted F10, the restored interface state, CC and game visuals,
  and the PNG output.
- Required title, Cancel deletion and the notes form across languages and text sizes in game.
- Loading gates, all capture, recording and cancel flows, GPU screenshots and the earlier reported slowdown, with the
  layouts restored after the staged test.
