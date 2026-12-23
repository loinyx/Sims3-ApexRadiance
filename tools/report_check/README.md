# Offline Report checks

These fixtures access temporary capture files and an ImGui context. They do not run the game or validate its GPU, lighting, loading transitions or point selection callback.

`report_check.cpp` (built with `report_check_stubs.cpp` and `framework/apex_util.cpp`, `/DNOMINMAX`, linking `user32 ole32 oleaut32 gdi32 shell32 windowscodecs`; pass a scratch folder) exercises the current report (opened by the first capture, sent, cleared, kept across a restart), capture storage, atomic required descriptions, collections, removal/Undo and real WIC image failure/retry. It also checks that the filtered player screenshot targets an isolated game's Documents `Screenshots` folder. `recorder_check.cpp` exercises the production request/cancel/wait/deadline implementation. `capture_ring_check.cpp` runs the production `screen_watch.cpp` and `capture_video.cpp` (compiled beside it) on a native D3D9 device: sample order, frames without ground points, video frames, dropped frames and a cancelled video, and the reading of a classes frame (`frame_classes.h`); pass a scratch folder. `capture_pack_check.py` runs `tools/capture_pack.py` on a made-up recording. `overlay_check.cpp` checks the clock and extracted loading gate against simulated state.

The page itself (recording, a failed save, the saved reports) and its notices are drawn by
[`tools/menu_check`](../menu_check/README.md), script `states/report.txt`.

`recorder_check.cpp` and `overlay_check.cpp` include code copied out of the production sources. From the repository root,
with Python 3:

```bat
mkdir <scratch>
python tools/report_check/extract_menu.py <scratch>
```

Build each fixture with an x86 Visual Studio developer prompt and the static x86 vcpkg dependencies (`/std:c++20 /utf-8
/EHsc /MT /I. /Iui /Iframework /Ifeatures /I<scratch> /I<vcpkg>/include`). Generated files belong outside the source
tree. These checks do not validate gameplay or GPU performance.
