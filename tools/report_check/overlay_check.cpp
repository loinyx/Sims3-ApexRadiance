// Read-only checks: real overlay clock, ImGui FPS averaging and extracted startup gate.
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "framework/overlay_clock.h"
#include "imgui.h"

enum class Startup { Loading, Running, RefusedOldBuild };
std::atomic<Startup> g_startup{Startup::Loading};
struct Patch { bool enabled = true; bool IsEnabled() const { return enabled; } } patch;
const char* kNightLighting = "NightTerrainRelight";
const Patch* Find(const char*) { return &patch; }
bool inWorld = false, loaderDismissed = false;
namespace WorldSession { bool InWorld() { return inWorld; } bool LoaderDismissed() { return loaderDismissed; } }
int sessionChanges = 0;
namespace Captures { void OnWorldSessionChanged() { ++sessionChanges; } }
unsigned long long testTick = 1000;
unsigned long long TestTick() { return testTick; }
#define GetTickCount64 TestTick
#include "startup_gate_under_test.inc"
#undef GetTickCount64

int checks = 0;
void Check(bool okay, const char* name) {
    if (!okay) { std::printf("FAIL: %s\n",name); std::exit(1); }
    ++checks;
}
int main() {
    using Clock = Overlay::FrameClock::Clock;
    Overlay::FrameClock clock;
    auto now = Clock::time_point{};
    Check(std::abs(clock.Step(now) - 1.0f/60.0f) < 0.00001f, "first frame has valid delta");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO(); io.IniFilename = nullptr; io.DisplaySize = {760,1100};
    unsigned char* atlas = nullptr; int w,h;
    io.Fonts->GetTexDataAsRGBA32(&atlas,&w,&h); io.Fonts->SetTexID(1);
    for (int frame=0;frame<10;++frame) {
        now += std::chrono::milliseconds(7); io.DeltaTime = clock.Step(now);
        ImGui::NewFrame(); ImGui::Render();
    }
    // Menu closed for 70 seconds: the game keeps calling Step but no ImGui frame is drawn.
    for (int frame=0;frame<10000;++frame) { now += std::chrono::milliseconds(7); clock.Step(now); }
    now += std::chrono::milliseconds(7); io.DeltaTime = clock.Step(now);
    ImGui::NewFrame(); ImGui::Render();
    Check(io.Framerate > 140 && io.Framerate < 145, "opening after a long idle does not report false low FPS");
    now += std::chrono::milliseconds(500);
    Check(std::abs(clock.Step(now)-0.5f)<0.00001f, "a real 2 FPS frame is not hidden or clamped");
    Check(clock.Step(now)>0, "identical clock sample remains a valid ImGui delta");
    ImGui::DestroyContext();
    UpdateMenuAvailability(); Check(!g_menuAvailable.load(),"first game load is blocked");
    g_startup = Startup::Running; testTick+=250; UpdateMenuAvailability();
    Check(!g_menuAvailable.load(),"the startup loading window is blocked");
    loaderDismissed = true; testTick+=250; UpdateMenuAvailability();
    Check(!g_menuAvailable.load(),"notices wait for the settle delay");
    testTick+=2900; UpdateMenuAvailability(); Check(!g_menuAvailable.load(),"settle delay is not shortened");
    testTick+=250; UpdateMenuAvailability(); Check(g_menuAvailable.load(),"the world selector unlocks after the delay");
    Check(g_worldEpoch.load()==0&&sessionChanges==0,"no world session yet");
    inWorld = true; testTick+=100; UpdateMenuAvailability(); Check(sessionChanges==0,"checked five times a second");
    testTick+=150; UpdateMenuAvailability(); Check(g_menuAvailable.load()&&g_worldEpoch.load()==1&&sessionChanges==1,"a world keeps it open and starts a session");
    inWorld = loaderDismissed = false; testTick+=250; UpdateMenuAvailability();
    Check(!g_menuAvailable.load()&&g_worldEpoch.load()==2&&sessionChanges==2,"unloading immediately revokes cached availability");
    inWorld = true; patch.enabled = false; testTick+=250; UpdateMenuAvailability();
    testTick+=3100; UpdateMenuAvailability();
    Check(g_menuAvailable.load(),"lighting disabled does not hold the menu");
    g_startup = Startup::RefusedOldBuild; patch.enabled = true; testTick+=250; UpdateMenuAvailability();
    Check(g_menuAvailable.load(),"compatibility warnings can appear after loading when features are refused");
    std::printf("%d overlay clock/startup gate checks passed; no game memory or files accessed\n",checks);
}
