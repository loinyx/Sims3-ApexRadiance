# Copies the parts recorder_check.cpp and overlay_check.cpp run out of the production sources, as they are, into the folder given
from pathlib import Path
import sys
out = Path(sys.argv[1])
recorder = Path('features/recorder.cpp').read_text(encoding='utf-8')
out.joinpath('recorder_under_test.inc').write_text(recorder[recorder.index('namespace Recorder {'):], encoding='utf-8')
out.joinpath('recorder_limits_under_test.inc').write_text(
    recorder[recorder.index('constexpr DWORD kMaxMs'):recorder.index('bool g_on = false')], encoding='utf-8')
source = Path('apex_gui.cpp').read_text(encoding='utf-8')
gate = source.index('std::atomic<bool> g_menuAvailable')
out.joinpath('startup_gate_under_test.inc').write_text(source[gate:source.index('bool BannerNeeded()', gate)], encoding='utf-8')
