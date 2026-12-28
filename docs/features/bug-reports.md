# Report a problem and screenshots

The **Report a problem** page is one **current report** that fills itself: the first capture the player saves (from
the page or with its key, menu open or not) opens it, every capture after it goes into the same folder, and **Send
report** closes it and opens it in Apex Launcher (**Save report** without the launcher). Three captures are named by what
the player sees: a recording for light that flickers or changes, a lighting snapshot for a lamp or room lit wrong, and
a light capture for one spot. The log, the settings and a recent crash report always go with the report. The reports kept
on this PC are listed under it. The oldest capture folders are removed automatically once the
folder passes its size or count limit. A separate screenshot shortcut saves one filtered PNG, with all Apex effects, to
the game's own Screenshots folder.

## Status

| | |
|---|---|
| Availability | Report a problem: Released in 2.5.0. Post-save title and description: Released in 2.5.5 (title optional); required title and Cancel that deletes the new capture: Released in 2.6.0. Filtered player screenshots: Released in 2.6.0. Light update trace in recordings: Released in 2.7.0. Screenshots to a folder the player chooses: Released in 2.15.1. One named session in the log, captures and crash report, the archived logs, Heartbeat and Detailed log: Released in 4.3.0. Send with Apex Launcher: Released in 4.3.0. The current report that fills itself, Saved reports, no title form, Record a video too, captures without Night Lights: Released in 4.3.1. Crash reports with each call's arguments and the data they point to, ten kept, the device's bad objects logged, Windows' crash record in Send report: Released in 4.3.2. The script methods running on the crashing thread in the crash report, the mods inventory in Send report: Released in 4.3.5. `[Freeze]` lines and the bridge logs folder: Released in 4.3.7 |
| Default | Capture screenshots on (`[ui] capture_screenshot`); screenshot shortcut on, key `F8` (the game's own C is untouched), saved to the game's Screenshots folder, game UI hidden |
| Menu | Help > Report a problem. Capture > Screenshots. Settings > Shortcuts > Report a problem |
| Configuration | `[ui] capture_screenshot`, `capture_video`, `capture_max_mb`, `capture_max_folders`, `screenshot_folder`, `screenshot_custom_folder`, `screenshot_key`, `screenshot_hide_game_ui`, `recorder_key`, `probe_key`, `diagnostics_key` (see [ui.md](../ui.md#shortcuts)) |
| Source | [`features/captures.h`](../../features/captures.h), [`features/captures.cpp`](../../features/captures.cpp), [`apex_gui.cpp`](../../apex_gui.cpp) (`ReportPage`, `ReportCard`, `ReportCaptureCard`, `ReportListCard`, `CaptureNote`, `ScreenshotCaptureCard`) |

## The problem

A lighting bug described in words ("the room goes dark") is rarely reproducible. The evidence that explains it, the
log, the settings, what the lighting modules decided and what the GPU drew, lives in files and internal state that
players cannot find. The game's own screenshot key also saves the image without Apex Radiance's post-processing, so it
does not show what the player saw.

## How Apex Radiance solves it

The developer instruments that explain lighting problems are available to every player, renamed and explained in plain
language:

| Player name | Tool | Shortcut action (Letters / Numbers / F keys) |
|---|---|---|
| Record a problem (a recording) | [Recorder](dev-tools/recorder.md) | Recorder (`X` / `6` / `F6`) |
| Point at an object (a light capture) | [Light Probe](dev-tools/light-probe.md) | Probe (`V` / `4` / `F7`) |
| Save a snapshot (a lighting snapshot) | [Light Diag](dev-tools/light-diag.md) | Diagnostics (`B` / `5` / `F8`) |
| Report | Log, settings and crash file only | None |

Every capture is complete on its own: log, settings, crash file and an explanation of how to zip and send it. While a
recording runs, the lighting modules write their detailed log lines even in normal mode (`Recorder::Verbose()`); only
log lines change, no lighting behaviour depends on them.

The screenshot shortcut reads the game's final back buffer after Ambient Occlusion, Edge Smoothing, Depth Blur and
Picture have rendered, with the Apex menu and notices suppressed and, by default, the game's interface hidden for one
frame.

## Settings

### Report a problem page (in order)

| Card | Controls |
|---|---|
| What went wrong? | One tile per symptom, each with the button that saves its capture into the report, and its key beside the button (in the button's tooltip where the keys do not all fit): *It flickers, stutters or jumps* with *Start recording* (the log, the frame times and what the lighting and effects do; while it records the tile shows the time and its button is *Stop*), *A lamp or room is lit wrong* with *Save a snapshot* (the lighting around you), *One object looks wrong* with *Point at an object* (the menu closes and the next click, or the key, captures what is under the pointer). Only the button takes the click; the tile itself is still |
| Current report | *Current report*, the status ("Nothing captured yet. Your log and settings always go with it", or "N captures since HH:MM") and *Send report* on the right (*Save report* without Apex Launcher). Below, when there is something to show: the crash warning when the game crashed after the last saved report, the report's captures with check marks (the last 6, by the launcher's names), *Open folder* (this report's own folder, also while a capture runs) and *Clear report* (second click within 4 s: "Click again to clear") |
| Before you send | *Compare with the game*, then the switches "Include a screenshot", "Record a video too" (off by default; disabled with the reason when a video cannot be recorded) and "Detailed log" (on by default) |
| Saved reports | Folder icon; the status gives the count and the space used against `capture_max_mb` ("20 saved, 1.5 GB of 2.0 GB; the oldest are removed first"); *Open folder* on the right and a *Delete all* link (second click within 4 s). The reports, newest first (five, then "Show all"), dated "Today at", "Yesterday at" or the date, each with Send (with Apex Launcher) and two icon buttons, Open and Delete (second click within 4 s, the icon lit while it waits) |

Notes inside the current report: "Some files were not saved. Check free disk space" with *Retry saving*; "Apex Launcher did
not open. Your report is saved" with *Open folder*; without the launcher, "Report saved in Captures › <folder>" with *Open
folder* and how to zip and send it. The three captures work with Night Lights on or off: they run in Night Lights' frame
update, and with it off in a frame update of their own (`CapturesWithoutNightLights` in `apex_gui.cpp`, which also finds
the game's lights for the snapshot itself). Every report also gets a copy of the look's preset in use ("Look preset -
<name>.ini"), next to the log that says what the look loaded or failed to compile.

Apex Launcher counts as installed when `%LOCALAPPDATA%\Programs\Apex Launcher\ApexLauncher.exe` exists, or `ApexLauncher.exe` in the folder named by `%LOCALAPPDATA%\Apex Launcher\install-folder.txt` (checked at most every 10 seconds). *Send report* closes the report (`Captures::SendReport`: the session is ended, an empty one is opened first so the log, the settings and a recent crash still go) and starts the launcher with `--report <folder>`. The launcher opens Report a problem with that report ticked; a launcher already open takes the ask over, through its `ops` folder, and shows itself. The start runs on its own thread, as Open, so the menu frame never waits for Windows ([`captures.cpp`](../../features/captures.cpp)); once it started, a note says "Your report is open in Apex Launcher. Press Alt+Tab to send it", as a fullscreen game stays in front.

Buttons are disabled while the game is loading, while files are being saved, while a light capture is running or while
a recording runs (except Stop), and say which of these it is under the pointer; the folder buttons always work. The saved reports are read again every 2 seconds while the page is open, on a
short-lived thread (sizing every file of up to 2 GB of captures on the render thread stuttered the game).

A report left open when the game closed is kept with the saved reports at the next start
(`Captures::CloseLeftoverSessions` writes its `About this session.txt`), so every game starts with an empty report. Every
recording, started from the page or by its key, brings the page back once it is saved (stopped by Stop, the key or the
one-minute limit), ready to send, as Point does. After each capture a note says "Added to your report. Send it from
Report a problem" (the first) or "Added. The report has N captures"; there is no form to fill in the game: the player
says what happened in Apex Launcher.

With "Record a video too" on (`[ui] capture_video`), a recording also keeps `Video.mp4` in its folder: 720p, 30 fps, no
sound, about 1.5 Mbit/s (about 11 MB a minute, so a report stays small), recorded by the Capture page's video encoder
(`ApexCapture::StartReportVideo`). The recording's folder is then made when it starts; the folder counts as saving until
the video is finished (`Captures::HoldWhileWriting`), and a recording cancelled meanwhile leaves nothing. It is not
recorded while a Capture video is already recording, without Windows' Media Feature Pack, or when the game is low on
free memory.

### Capture folder limits

Set in `ApexRadiance.toml` only; the menu has no control for them.

| TOML (`[ui]`) | Type | Default | Range | Effect |
|---|---|---|---|---|
| `capture_max_mb` | int | 2048 | 0 to 1,000,000 | Above this total size of `Captures\`, the oldest capture folders are removed. 0 = no size limit |
| `capture_max_folders` | int | 30 | 0 to 100,000 | Above this many capture folders, the oldest are removed. A session folder counts as one. 0 = no count limit |

### Screenshot settings

| Control | TOML (`[ui]`) | Default | Notes |
|---|---|---|---|
| Include a screenshot (Report page) | `capture_screenshot` | true | Adds `Screenshot.png` to every capture |
| Detailed log (Report page) | `detailed_log` | true | Debug lines also go to the log, and every line names its thread. Applies at once |
| Record a video too (Report page) | `capture_video` | false | A recording also keeps Video.mp4 (720p, 30 fps, no sound, about 11 MB a minute) |
| Save screenshots to | `screenshot_folder` | `game` | `game`: Documents > Electronic Arts > The Sims 3 > Screenshots; `apex`: the Apex Radiance folder > Screenshots; `custom`: the folder in `screenshot_custom_folder` (since 2.15.1) |
| Screenshots folder | `screenshot_custom_folder` | empty | The folder chosen with *Another folder* (Windows' folder dialog; UTF-8 path). Choosing *Another folder* with none set opens the dialog first, and the choice applies once a folder is picked. When the folder cannot be created (a removed drive), the screenshot goes to the game's Screenshots folder with a note. Profiles carry the choice but never the path: a profile with *Another folder* applied where no folder was chosen saves to the game's folder |
| Screenshot key | `screenshot_key` | `F8` | Custom only, not part of the presets; a saved bare letter or digit (e.g. `C`) falls back to the default with a log line |
| Hide game UI in screenshots | `screenshot_hide_game_ui` | true | Hides the game's interface for the shot, then restores it |

## Compatibility and interactions

- Bare F10 always reaches the game (its interface toggle); Compare uses its own key, not bare F10.
- Hiding the game UI posts F10 with `Overlay::PostGameKeyPress`, which bypasses Apex shortcut handling. Apex tracks F10
  presses it sees after its window hook starts; it cannot know an interface state toggled before that.
- The screenshot is the back buffer, not the game's `SceneCaptureManager` photo path, whose handling of
  post-processing is not established.
- Shortcuts do not fire while the game's cheat console is open (Ctrl+Shift+C until Enter or Esc); the bare screenshot
  key passes through while a menu text field is active.
- Captures need a loaded world: the menu and its shortcuts become available only after the world is loaded and settled
  ([ui.md](../ui.md#startup-and-notices)).

## Limitations

- Screenshots are read only from 8-bit `X8R8G8B8` / `A8R8G8B8` back buffers (multisampled ones are resolved first);
  otherwise the capture has no `Screenshot.png` and the log says "No screenshot: the screen format could not be read".
- With the menu open, a capture's screenshot is taken before the menu draws.
- If the game does not process the posted F10 within 2 seconds, the player screenshot is cancelled.
- Captures may contain local paths and session details; nothing is uploaded automatically. Zipping and sending is
  manual.
- Past 30 capture folders or 2,048 MB in `Captures\`, the oldest capture folders are deleted automatically. Raise the
  [limits](#capture-folder-limits), or set them to 0, to keep older captures.
- The crash report's script frames rely on the interpreter's frame and method layout read from the Steam build; they
  are not yet seen in a real crash, nor on the EA app version 1.69 ([validation](../validation/bug-reports.md#open-checks)).

## Technical reference

### Sessions and logs (`framework/apex_session.cpp`, `framework/apex_log.cpp`, `framework/crash_report.cpp`)

Every game process has a session name that ties its files together:

- Apex Launcher names it on Play (`S-yyyyMMdd-HHmmss-XXXX`) and passes it as `APEX_SESSION` and as
  `-apexSession:<name>` on the command line; the EA app start carries it in `cmdParams`, where the environment does not
  reach the game. A game started any other way names itself `G-yyyyMMdd-HHmmss-XXXX`. An outside name is used only
  when it has 4 to 40 letters, digits and dashes.
- `ApexRadiance_LOG.txt` starts with the line `Apex Radiance Log - started <date time>` (unchanged: older readers parse
  it), then `Session`, `Started` (local and UTC), `Process` (exe and pid), `Version`, `Windows` (the kernel's build) and
  `Memory` (RAM and the game's address space, with a note when the exe is not large-address-aware).
- At the next start the log moves to `ApexRadiance_LOG.old.txt` as before, and a copy goes to
  `Logs\<started>_<session>.txt` (the newest 10, 50 MB at most for the older ones; the newest is always kept). A process
  that exits normally ends its log with `Session <name> closed normally after <time>` (`ended in a crash` when a crash
  report was written first); a log without it ended in a crash, a hang or the process being ended.
- `[Main] Features on:` lists the features running after start-up. Every 60 s a `[Heartbeat]` line gives the uptime,
  the address space used, private bytes, working set, free RAM, the frame rate and the longest frame (frames over 1 s
  are counted as freezes; a game in the background counts too; the first line counts from the pump's start, not the
  loading screen). With less than 600 MB of address space left (of 4 GB, or of 2 GB for an exe that is not
  large-address-aware) the line is a warning, once until 200 MB more are free. `[World]` lines mark a world opening and closing (`WorldSession::WorldActive`).
- When no frame is presented for 15 s, the pump suspends the render thread only long enough to read its registers and
  copy its stack, and logs a `[Freeze]` line: its `EIP` and the return addresses on its stack as `module+offset`, with
  the frame trace's last 16 steps. It logs again at 60 s, and a line when frames come back (a long save or a minimized
  window also stops frames). The next start's report reads the RTX Remix bridge's DXVK log from
  `Apex Radiance\Bridge logs` too, where Apex Launcher sends it when `Game\Bin` cannot be written.
- A new day in the log starts with a `------ yyyy-mm-dd ------` line. Errors carry their file, line and thread; with
  Detailed log every line names its thread.
- The crash report adds `Session <name>, <time> after the game started` and the last 50 log lines (kept in a ring of
  64 lines that the crash handler reads without a lock or an allocation). It is also copied to
  `Crashes\Crash_<session>.txt/.dmp`, the newest 10 sessions with this one (a game the restart host started again keeps
  its session: its report is `Crash_<session>_2`). Only a report this crash wrote is copied there.
- The crash report lists the script (Mono interpreter) methods running on the crashing thread, innermost first, as
  `Namespace.Class.Method`, up to 24, so a crash inside a mod's script names the mod (for example a mod's native call
  with nothing registered behind it). The walk starts at the interpreter's thread context in its TLS slot; the slot
  index is found by a signature next to `TlsAlloc` (`GameAddr::Id::MonoInterpTls`, Steam 1.67.2 `0x011F4160`), and each
  frame is read under SEH. A thread with no script running says `none`; one that cannot be read says `not readable`.
- Each capture's `About this capture.txt` names the session.

Apex Launcher writes `Play` lines to `ApexLauncher.log` (the session's name, the copy, the save, the pid, then how it
ended, the exit code, the time played and the memory peak) and keeps `sessions.json` with the name and pid. Health finds
a session's Apex Radiance log by its name (`CrashEvidence.SessionLog`: `Logs\`, the current log or `.old`) and falls back
to its start time for sessions before 4.3.0; a session's own crash report in `Crashes\` counts as a crash. *Send report*
adds the newest 3 session logs, the newest 5 crash reports (text only: a minidump holds the process's memory, which is
not scrubbed) and Windows' own record of the game's crashes and freezes and of the graphics driver's faults of the
last 30 days (`windows/windows-events.txt`, with the module and offset of each crash: Apex Radiance writes no report
when it is not loaded or another filter takes the crash), and lists the last 3 sessions in `manifest.txt`. It also
adds the player's mods inventory, the mods the last game started with and what the launcher moved
([Health](launcher/health.md)), so a report shows a script mod installed twice.

### Capture folders (`features/captures.cpp`)

Root: `Documents\Electronic Arts\The Sims 3\Apex Radiance\Captures\`.

| Capture | Folder | Main file |
|---|---|---|
| Report | `YYYY-MM-DD HH-MM-SS Report\` | Only the copies below |
| Recording | `... Recording\` | `Recording.txt`, `Wall seams.csv` |
| Light capture | `... Light capture\` | `Light capture.txt`, textures and shaders |
| Lighting snapshot | `... Lighting snapshot\` | `Lighting snapshot.txt` |
| Session | `... Session\` holding `HH-MM-SS <kind>\` folders | `About this session.txt` (the list) |

- `NewFolder` / `MakeFolder`: a taken name gets " (2)", " (3)" and so on; a folder is never reused.
- `Finish` copies `ApexRadiance_LOG.txt`, `ApexRadiance.toml` and `ApexRadiance_Crash.txt` when present, writes
  `About this capture.txt` (version, game build, time, what it is, how to zip and send it) and `User notes.txt` when a
  title or description exists, then shows the saved notice. A session gets the same copies when it ends.
- `CopyBridgeLogs` adds the RTX Remix bridge and DXVK logs found in `Game\Bin` (the last 8 MB of each, on a background
  thread) and lists them in the about file ([RTX Remix bridge](rtx-remix-bridge.md#diagnostics)).
- Nothing is overwritten. `Prune` keeps `Captures\` within `[ui] capture_max_mb` and `capture_max_folders` on a
  background thread, at game start and after every capture (including its screenshot and texture dumps). It counts
  only direct children named `YYYY-MM-DD HH-MM-SS <kind>`, removes the oldest first, never removes the open session or a
  capture still being written, and logs `[Captures] Cleanup: removed the N oldest capture folders ...`.
- `Delete` removes only direct children of `Captures\` (never the open
  session, never while saving) and logs `[Captures] Deleted from the menu: Captures\<folder>`. `DeleteAll` skips the
  open session and `.Removed`.
- Reversible removal (`.Removed` and Undo) remains in the API but the menu uses Delete; `.Removed` folders are excluded
  from the list.
- Text that fails to write is retained for `RetrySave` without repeating the measurement; a failed screenshot is taken
  again from the current frame.
- Opening folders runs Explorer on a short-lived thread with COM (`ShowInExplorer`), never inside the menu frame.

### Capture screenshots

`Finish` queues `Screenshot.png` when `[ui] capture_screenshot` is on. The next frame is read:

- Menu closed: at Present (`D3D9Hooks::Priority::First`, hook `CapturesScreenshot`), the frame as shown with Picture
  included; capture notices are not drawn that frame (`ScreenshotPending`).
- Menu open: at `RenderCallbacks::filteredSceneBeforeOverlay`, after Picture and before the Apex menu.

Back buffer -> resolve if multisampled -> `GetRenderTargetData` into SYSTEMMEM -> BGR 24-bit (alpha dropped: it is the
bloom mask) -> PNG with WIC on a short-lived thread. The save receipt waits for the PNG.

### Player screenshot (`RequestPlayerScreenshot`)

1. Dispatched from `RunShortcuts` on the `Screenshot` action.
2. File: `<GameDocuments>\Screenshots\Screenshot_YYYY-MM-DD_HH-MM-SS_mmm.png` (" (2)" on collision). Folder failures
   notify "Could not create the screenshots folder".
3. `QueuePlayerPhoto`: hides the overlay, suppresses capture notices, posts F10 when hiding the UI and it is not already
   hidden (failure: "Could not hide the game interface; screenshot was not taken"), queues the shot with one Present
   skipped. Log `[Captures] Filtered screenshot requested: <file>`.
4. `TakeShots` waits until the posted F10 is observed (`ObserveGameUiKey`); after 2 seconds it logs
   `[Captures] Screenshot cancelled: the UI hide key was not processed in time` and restores.
5. After writing, `RestorePlayerPhoto` posts F10 again if it hid the UI and restores the overlay. Notice
   "Screenshot saved" (Camera icon) or "The screenshot could not be saved" (warning).

### Notices

Each capture start and completion shows a top-center notice (`Captures::Notify`, kinds Info, Success, Warning, Saving,
Screenshot, Probe): for example "Recording saved. Open Report a problem to find your files", "Light capture saved. Open
Report a problem to find your files", "Lighting snapshot saved. Open Report a problem to find your files". Layout and
priority are in [ui.md](../ui.md#startup-and-notices).

### Files and functions

| File | Symbol | Role |
|---|---|---|
| `features/captures.h/.cpp` | `Root`, `NewFolder`, `Finish`, `WriteText`, `SaveReport`, `RecentCrash`, `CopyBridgeLogs` | Folders and completion |
| | `BeginSession`, `EndSession`, `SessionActive`, `SessionItems`, `SessionFolder`, `CloseLeftoverSessions`, `ClearSession`, `SendReport`, `LauncherFailed` | The current report (the open session) |
| | `List`, `Open`, `OpenFolder`, `Delete`, `DeleteAll`, `Prune` | Library and automatic cleanup |
| | `ReadDescription`, `SaveFolderDescription`, `LastSave`, `RetrySave` | Notes and receipts |
| | `QueueShot`, `TakeShots`, `RequestPlayerScreenshot`, `ObserveGameUiKey` | Screenshots |
| | `Notify`, `CurrentNote` | Notices |
| `apex_gui.cpp` | `ReportPage`, `ReportCard`, `ReportCaptureCard`, `ReportListCard`, `ScreenshotCaptureCard`, `RunShortcuts` | UI |
| `framework/overlay.cpp` | `PostGameKeyPress`, `SetCaptureSuppressed` | Key passthrough and notice suppression |

## Rejected approaches

- Guided problem choices and a one-click target as the page's first step
  ([history](../history/bug-reports.md#2026-10-02-guided-capture-preview)).
- A four-stage workspace with a required description
  ([history](../history/bug-reports.md#2026-10-02-visible-stages-and-saved-files-test)).
- Reversible removal into `.Removed` with Undo in the menu
  ([history](../history/bug-reports.md#2026-10-02-restored-capture-page)).
- Opening Explorer from the menu frame
  ([history](../history/bug-reports.md#2026-09-30-explorer-crash-and-layout)).

## See also

- [Validation](../validation/bug-reports.md)
- [History](../history/bug-reports.md)
- [Menu reference](../ui.md), [Recorder](dev-tools/recorder.md), [Light Probe](dev-tools/light-probe.md),
  [Light Diag](dev-tools/light-diag.md)
