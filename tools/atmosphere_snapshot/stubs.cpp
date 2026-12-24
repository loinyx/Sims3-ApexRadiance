// The game-facing functions the Atmosphere pages reach while they draw, with the answers of a running game that has a
// world loaded (fixture.cpp's fake world). Anything else the compiled features link to is an autostub (run.ps1): it
// stops the run with its name if it is ever called, so a new dependency of the pages shows instead of drawing wrong.
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_config.h"
#include "game_addresses.h"
#include "game_version.h"
#include "overlay.h"
#include "hook_guard.h"
#include "crash_report.h"
#include "hotkeys.h"
#include "d3d9_bootstrap.h"
#include "d3d9_hooks.h"
#include "shader_cache.h"
#include "imgui.h"
#include "ui/logo.h"

uintptr_t FixtureWorldManagerPtr(); // fixture.cpp

namespace {
// A crash names its functions (the build has /Zi): the code that crashed reached something of the game's
LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize(process, nullptr, TRUE);
    std::fprintf(stderr, "FAIL crash 0x%08lX\n", e->ExceptionRecord->ExceptionCode);
    CONTEXT c = *e->ContextRecord;
    STACKFRAME frame{};
    frame.AddrPC = {c.Eip, 0, AddrModeFlat};
    frame.AddrFrame = {c.Ebp, 0, AddrModeFlat};
    frame.AddrStack = {c.Esp, 0, AddrModeFlat};
    for (int i = 0; i < 24 && StackWalk(IMAGE_FILE_MACHINE_I386, process, GetCurrentThread(), &frame, &c, nullptr, SymFunctionTableAccess, SymGetModuleBase, nullptr); ++i) {
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256] = {};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 off = 0;
        IMAGEHLP_LINE line{sizeof(IMAGEHLP_LINE)};
        DWORD lineOff = 0;
        const bool named = SymFromAddr(process, frame.AddrPC.Offset, &off, sym);
        const bool lined = SymGetLineFromAddr(process, static_cast<DWORD>(frame.AddrPC.Offset), &lineOff, &line);
        std::fprintf(stderr, "  %s  %s:%lu\n", named ? sym->Name : "?", lined ? line.FileName : "", lined ? line.LineNumber : 0ul);
    }
    std::fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}
// (before every other static initializer: a feature's own may reach the game too)
#pragma warning(suppress : 4073)
#pragma init_seg(lib)
const struct CrashNames { CrashNames() { SetUnhandledExceptionFilter(Crashed); } } g_crashNames;
} // namespace
// An autostub was called (autostubs.cpp): its name was printed; the stack follows
extern "C" void apex_autostub_called() { RaiseException(0xE0000014, EXCEPTION_NONCONTINUABLE, 0, nullptr); }

namespace ApexLog {
void Write(Level, const std::string&, const std::source_location&) noexcept {}
bool DebugOn() noexcept { return false; }
}

// A folder of the run's own (APEX_SNAPSHOT_HOME, set by run.ps1): never the player's Documents
namespace {
const std::wstring& Home() {
    static const std::wstring home = [] {
        wchar_t buf[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableW(L"APEX_SNAPSHOT_HOME", buf, MAX_PATH);
        std::filesystem::path p = n && n < MAX_PATH ? std::filesystem::path(buf) : std::filesystem::temp_directory_path() / L"apex-atmosphere-snapshot";
        std::error_code ec;
        std::filesystem::create_directories(p / L"Documents" / L"Mods", ec);
        std::filesystem::create_directories(p / L"Apex Radiance", ec);
        return p.wstring() + L"\\";
    }();
    return home;
}
} // namespace
namespace ApexPaths {
const std::wstring& ApexDirectory() {
    static const std::wstring d = Home() + L"Apex Radiance\\";
    return d;
}
const std::wstring& GameDocumentsDirectory() {
    static const std::wstring d = Home() + L"Documents\\";
    return d;
}
bool EnsureApexDirectory() { return true; }
}

// The Steam build the features support, every address found; only the WorldManager global has a value (the fake world)
GameVersion g_gameVersion{};
const char* GetGameVersionName() { return "1.67.2 (Steam)"; }
bool IsVersionSupported(GameVersionMask) { return true; }
namespace GameAddr {
bool Resolved() { return true; }
bool IsFixed() { return true; }
uintptr_t Get(Id id) { return id == Id::WorldManagerPtr ? FixtureWorldManagerPtr() : 0; }
bool Have(std::initializer_list<Id>, std::string*) { return true; }
std::string NotAvailable(const std::string& missing) { return missing; }
bool GroupAvailable(const char*, std::string*) { return true; }
void CheckWorldStructs() {}
}

namespace Overlay {
bool IsVisible() { return true; }
HWND Window() { return nullptr; }
}
// (the hooks the features register when they start; none runs here)
namespace D3D9Hooks { bool CreatingPixelShader() { return false; } void SetPixelShaderRewrite(PixelShaderRewrite, PixelShaderMade, PixelShaderFirstBind) {} }
namespace ShaderCache { Id Add(Desc) { return 0; } }
// no screen effect counts the scene's draws: WorldSession::InWorld opens on the fake world's state alone
namespace PostScene {
int DepthWritesThisFrame() { return 0; }
int DepthWritesLastFrame() { return 0; }
bool Counting() { return false; }
}
namespace HookGuard { void Note(const char*) noexcept {} }
namespace CrashReport { void ThreadStart() {} }
namespace ApexD3D { IDirect3DDevice9* Device() { return nullptr; } }

ApexConfig::UiSettings g_ui;
namespace ApexConfig {
UiSettings GetUi() { return g_ui; }
void SetUi(const UiSettings& u) { g_ui = u; }
void RequestSave() {}
bool SavePending() { return false; }
std::string KeyChordText(const KeyChord& k) {
    std::string s = std::string(k.ctrl ? "Ctrl+" : "") + (k.shift ? "Shift+" : "") + (k.alt ? "Alt+" : "");
    if (k.vk >= VK_F1 && k.vk <= VK_F24) return s + "F" + std::to_string(k.vk - VK_F1 + 1);
    if (k.vk >= 'A' && k.vk <= 'Z') return s + static_cast<char>(k.vk);
    return s + (k.vk == VK_MENU ? "Alt" : k.vk == VK_SPACE ? "Space" : "Key");
}
}
namespace Hotkeys { ApexConfig::KeyChord Key(Action) { return {}; } }

// The logo: ui/logo.cpp makes a D3D9 texture of LogoData's pixels; here the rasterizer samples them (texture id 2)
namespace ApexUi {
bool DrawLogo(ImDrawList* dl, ImVec2 min, ImVec2 max, float alpha) {
    const int a = static_cast<int>(std::fmin(std::fmax(alpha, 0.0f), 1.0f) * 255.0f + 0.5f);
    dl->AddImage(static_cast<ImTextureID>(2), min, max, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32(255, 255, 255, a));
    return true;
}
}

// The Sky styles folder's names and new files (features/looks_preset.cpp): the list item's menu view stores one style
namespace Looks {
bool ValidFileNameWith(const std::string& name, const char* ext) {
    const size_t n = std::strlen(ext);
    return name.size() > n && name.compare(name.size() - n, n, ext) == 0 && name.find_first_of("\\/:*?\"<>|") == std::string::npos;
}
bool StoreFileIn(const std::wstring& dir, const std::string& fileName, const std::string& bytes, size_t cap, std::string& stored, std::wstring* created,
                 std::string* error) {
    FILE* f = bytes.size() <= cap ? _wfopen((dir + std::filesystem::u8path(fileName).wstring()).c_str(), L"wb") : nullptr;
    if (!f) {
        if (error) *error = "not written";
        return false;
    }
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
    stored = fileName;
    if (created) created->clear();
    return true;
}
} // namespace Looks
