// What the menu asks the game and the overlay, answered without either: the supported version, every address found, a
// menu that is open. Linked before the sources that define the same functions (run.py); whatever is still missing after
// that becomes a stub that returns 0.
#include "apex_log.h"
#include "game_addresses.h"
#include "game_version.h"
#include "imgui.h"
#include "overlay.h"
#include "ui/logo.h"
#include <d3d9.h>

uintptr_t FixtureWorldManagerPtr(); // tools/atmosphere_snapshot/fixture.cpp

namespace ApexLog {
void Write(Level, const std::string&, const std::source_location&) noexcept {}
bool DebugOn() noexcept { return false; }
} // namespace ApexLog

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
} // namespace GameAddr

bool g_overlayVisible = true;
namespace Overlay {
void SetClient(Client*) {}
void Init(IDirect3DDevice9*, HWND) {}
void InstallWndProc() {}
void Frame(IDirect3DDevice9*) {}
void BeforeReset() {}
void AfterReset() {}
void Shutdown() {}
bool IsVisible() { return g_overlayVisible; }
float TakeWheel() { return 0.0f; }
bool MouseOverMenu() { return false; }
void SetVisible(bool visible) { g_overlayVisible = visible; }
void SetInteractive(bool) {}
void SetCaptureSuppressed(bool) {}
void RequestFramePicture(FramePicture) {}
bool PostGameKeyPress(WPARAM) { return false; }
HWND Window() { return nullptr; }
bool WndProcInstalled() { return true; }
UINT InputEvents() { return 0; }
void SetMouseHoldGate(bool (*)()) {}
void ReleaseHeldMouse() {}
} // namespace Overlay

namespace ApexUi {
bool DrawLogo(ImDrawList* dl, ImVec2 min, ImVec2 max, float alpha) { // texture 2: driver.cpp reads ui/logo_data.h
    dl->AddImage(static_cast<ImTextureID>(2), min, max, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, static_cast<int>(alpha * 255 + 0.5f)));
    return true;
}
} // namespace ApexUi

namespace LevelLightShare { // (what a recording asks of the rooms)
int DisplayLevels(uint32_t*, int*, int) { return 0; }
std::vector<std::string> TraceRooms(bool) { return {}; }
} // namespace LevelLightShare
