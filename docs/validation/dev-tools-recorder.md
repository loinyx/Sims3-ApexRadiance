# Recorder: validation

The feature is described in [features/dev-tools/recorder.md](../features/dev-tools/recorder.md). It must:

- Start and stop exactly once per request, whether it comes from the menu, the shortcut or both in the same frame.
- Stop by itself after 60 seconds and save one capture folder.
- Save nothing when cancelled, even when the deadline is due in the same frame.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/report_check/recorder_check.cpp`](../../tools/report_check/recorder_check.cpp) | The production request, cancel and deadline bodies, extracted by `extract_menu.py` | See the [harness README](../../tools/report_check/README.md) | x86 MSVC |
| [`tools/menu_check`](../../tools/menu_check/README.md), `states/report.txt` | The Report page and the notice while a recording runs, with the real recorder | `python3 tools/menu_check/run.py --page report` | Linux |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-11-05 | `1f76e83` with the 3.0.0 working tree, before the release commit | `recorder_check` | 16 recording request, cancel, settle and auto-save scenarios passed | None |
| Not recorded | PR #2 | `recorder_check` | Prints "10 recording request/cancel/auto-save scenarios passed using production bodies" when it passes | None |

## In-game test plan

1. Night Lights on, indoors. Press the Recorder shortcut (`X`, `6` or `F6`). **Expected:** the notice "Recording N s ·
   press <key> to stop" with a red pulsing icon.
2. Switch floors and back, then wait. **Expected:** the recording stops by itself at 60 s; notice "Recording saved.
   Open Report a problem to find your files".
3. Open the folder. **Expected:** `Recording.txt` with `[solve]`, `[status]`, `[room]` and `[furniture]` lines in time
   order and the settings at the end; `Wall seams.csv` with the header row and wall samples near the floor lines.
4. Start from Report a problem > Record a few seconds > Start, stop with Stop. **Expected:** the same files; other
   capture buttons are disabled while recording.
5. Take a light capture during a recording. **Expected:** a `[probe]` line.

## Confirmed in game

- Recording F6 105204 exposed the shared-cap problem fixed with separate caps ([history](../history/dev-tools-recorder.md)).

## Open checks

- `Wall seams.csv` in game: confirm samples appear on an atrium house and that their values match the seam seen on
  screen.
- No menu control calls `RequestStop` or `RequestCancel`; cancellation is exercised only by the offline check.
- Ground points (`91af563`): a recording started with the mouse on the grass past a lot's edge, Lamp lighting Instant,
  while a lot lamp is dragged. **Expected:** `Ground timeline.csv` follows the lamp (its place, the chunk's versions,
  `excluded` 1 and a stamp state while dragged, back to 0 after the release) and `Screen pixels.csv` has 17
  `luma_ground` columns whose pixels move with the lamp. Not yet seen in a recording.
- Plain camera (2026-11-12): a recording over the park pond with the water in view. **Expected:** `[camera] plain`
  lines, no mirrored-camera `WARNING`, the ground points of `Screen pixels.csv` on the ground around the lamp, and the
  ambient occlusion and Picture effects look the same as before (they still read the voted camera).
- Game marks with no edit (2026-11-12): a recording where a room's solve keeps restarting. **Expected:** a
  `[LampMarkFilter] Light ... with no edit: changed ...` line naming the changing dwords, and no other change.
