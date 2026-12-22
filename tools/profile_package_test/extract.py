from pathlib import Path
import sys

# Exercise the actual persistence/package functions without linking the game's patch registry.
s = Path('apex_config.cpp').read_text(encoding='utf-8')
def between(start, end):
    a=s.index(start)
    return s[a:s.index(end,a)]
out = '''#include <windows.h>
#include "apex_config.h"
#include "apex_capture.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "apex_log.h"
#include "apex_version.h"
#include "profile_package.h"
#include "performance.h"
#include "looks.h"
#include "looks_preset.h"
#include "overview_restore.h"
#include "sky_style.h"
#include "sky_style_files.h"
#include "sky_style_import.h"
#include "third_party/miniz/miniz.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <sstream>
#include <stdexcept>
namespace ApexConfig { namespace {
'''
out += between('int ScreenshotFolderMode(', 'std::mutex g_fileLock')
out += between('std::string Serialize(', '// Copies the keys')
out += between('struct NamedKey {', '// A bare letter, digit or Space') # (closes the unnamed namespace)
out += 'namespace {\n' + between('constexpr const char* kLampModeFeature', 'bool IsProfileFeature(') + '}\n'
out += between('const char* ProfilePartName(', 'bool SaveProfile(')
out += s[s.index('bool ReadProfile('):]
Path(sys.argv[1]).write_text(out,encoding='utf-8')
