// The game-side pieces captures.cpp calls, inert, for report_check.cpp (compiled and linked beside it with
// framework/apex_util.cpp; see README.md). The player screenshot goes to the isolated game's Documents Screenshots folder.
#include "features/apex_capture.h"
#include "framework/apex_session.h"
#include "framework/crash_report.h"
#include "framework/hook_guard.h"
#include "framework/apex_log.h"
#include "apex_config.h"
#include "ui/i18n.h"
#include <format>

extern std::wstring testGameDirectory;

namespace ApexLog { bool DebugOn() noexcept { return false; } }
namespace I18n { const char* Tr(const char* text) { return text; } }
namespace ApexSession {
const std::string& Id() { static const std::string id = "S-test"; return id; }
std::string Duration(unsigned long long) { return "0 s"; }
unsigned long long UptimeMs() { return 0; }
}
namespace ApexConfig { UiSettings GetUi() { return {}; } }
namespace CrashReport { void ThreadStart() {} }
namespace HookGuard { void Note(const char*) noexcept {} }
namespace ApexCapture {
Settings Get() { return {}; }
std::filesystem::path CaptureFolder(bool, FolderResult& r) {
    r = FolderResult::Ok;
    const std::filesystem::path folder = std::filesystem::path(testGameDirectory) / L"Screenshots";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return folder;
}
std::filesystem::path NewFile(const std::filesystem::path& folder, const std::string&, const char* ext, bool, int, int) {
    static int n = 0;
    return folder / std::format("Screenshot {}.{}", ++n, ext);
}
std::wstring PresetFile() { return {}; }
void PlaySoundFile() {}
void SetLastSaved(bool, const std::filesystem::path&) {}
void WantBefore(bool) {}
bool ReadBefore(IDirect3DDevice9*, std::vector<unsigned char>&, unsigned&, unsigned&) { return false; }
}
