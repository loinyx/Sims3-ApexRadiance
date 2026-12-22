#include "developer_settings.h"
#include "drag_lite.h"
#include "outdoor_delta.h"
#include "object_light_bridge.h"
#include "perf_toggles.h"
#include "penumbra.h"
// The Apex menu (see apex_gui.h).
#include "apex_gui.h"
#include "apex_config.h"
#include "apex_presets.h"
#include "apex_changelog.h"
#include "apex_version.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "hook_guard.h"
#include "build_flavor.h"
#include "d3d9_bootstrap.h"
#include "frame_profiler.h"
#include "game_version.h"
#include "game_addresses.h"
#include "world_session.h"
#include "night_lighting.h"
#include "patch_base.h"
#include "performance.h"
#include "picture.h"
#include "dev_switches.h"
#include "recorder.h"
#include "captures.h"
#include "apex_capture.h"
#include "looks_preset.h"
#include "light_diag.h"
#include "light_probe.h"
#include "screen_watch.h"
#include "capture_burst.h"
#include "d3d9_hooks.h"
#include "hotkeys.h"
#include "s3pp_settings.h"
#include "s3ss_textures.h"
#include "s3ss_detect.h"
#include "platform.h"
#include "depth_share.h"
#include "unlit_rooms.h"
#include "shader_cache.h"
#include "scene_dither.h"
#include "scene_target.h"
#include "third_party/reshade_shaders/reshade_licenses.h"
#include "third_party/reshadefx/reshadefx_license.h"
#include "third_party/miniz/miniz_license.h"
#include "sim_occlusion.h"
#include "sky_light.h"
#include "sun_shadows.h"
#include "ui/i18n.h"
#include "looks.h"
#include <charconv>
#include "ui/logo.h"
#include "ui/violet_theme.h"
#include "ui/widgets.h"
#include "screen_control.h"
#include "memory_meter.h"
#include "overview_restore.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <toml++/toml.hpp>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cfloat>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <cctype>
#include <fstream>
#include <iterator>
#include <vector>

#pragma comment(lib, "ole32.lib") // CoInitializeEx for ShellExecuteW (shell32.lib is linked by apex_paths.cpp)
#pragma comment(lib, "uuid.lib")

namespace ApexGui {
namespace {

using ApexUi::ButtonKind;
using ApexUi::IconId;
using VioletTheme::Col;

std::atomic<Startup> g_startup{Startup::Loading};
std::mutex g_detailLock;
std::string g_startupDetail;
std::atomic<bool> g_oldStandalone{false}; // an older S3SSApex.asi is loaded too (idle): banner
std::string g_oldStandaloneModule;        // under g_detailLock

// Sidebar pages and the tabs of each page. The selected page and tabs are kept while the game runs (not saved).
enum Page : int { PageOverview, PageLighting, PageWaterSnow, PageColor, PageAmbientOcclusion, PageDepthBlur, PageEdgeSmoothing, PagePerformance, PageDeveloper, PageSettings, PageReport, PageConflicts, PageBanding, PageLotStreaming, PageProfiles, PageDisplay, PageCapture, PageShaders, PageWhatsNew, PageSkyLight };
enum LightingTab : int { LightingLamps, LightingOutside, LightingInside, LightingFixes };
enum SettingsTab : int { SettingsMenu, SettingsShortcuts, SettingsProfiles, SettingsCompatibility, SettingsAbout };
int g_page = PageOverview;
int g_lightingTab = LightingLamps;
// Atmosphere's page (SkyLight::Page): the hub, a part's page or a sub-page
using SkyPage = SkyLight::Page;
constexpr int SkyAt(SkyPage p) { return static_cast<int>(p); }
int g_skyPage = SkyAt(SkyPage::Hub);
int g_colorTab = Picture::TabOverview;
int g_shadersTab = Looks::kTabLook; // the Shaders page's tab (Looks::Tab)
int g_settingsTab = SettingsMenu;
bool g_placesShown = false; // the places column lists the page's parts: no tabs or back button on the page
enum CaptureTab : int { CaptureShots, CaptureVideo };
int g_captureTab = CaptureShots;
bool g_takeShot = false; // Image > Capture: "Take one" was clicked (taken by RunShortcuts at the next frame)

// ---- developer builds: the menu tour ----
// APEX_MENU_TOUR=<folder>: once the menu can open, every page and tab in turn, each scrolled from the top to its end, with
// a picture of the whole frame at each stop (NN-page-k.png), to review the menu's design in the game. Never in a public
// build (Overlay::RequestFramePicture does nothing there).
// special: a state the stop sets up when it starts (TourFrame): 2 search results, 3 the welcome page, 4 the Save preset
// dialog
struct TourStop { const char* name; int page; int* tab; int value; int special = 0; };
const TourStop kTour[] = {
    {"overview", PageOverview, nullptr, 0}, {"whats-new", PageWhatsNew, nullptr, 0},
    {"lighting-lamps", PageLighting, &g_lightingTab, LightingLamps}, {"lighting-outside", PageLighting, &g_lightingTab, LightingOutside},
    {"lighting-inside", PageLighting, &g_lightingTab, LightingInside}, {"lighting-fixes", PageLighting, &g_lightingTab, LightingFixes},
    {"water", PageWaterSnow, nullptr, 0}, {"sky", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub)},
    {"sky-sun", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Sun)}, {"sky-clouds", PageSkyLight, &g_skyPage, SkyAt(SkyPage::SkyClouds)},
    {"sky-weather", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Weather)}, {"sky-fog", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Fog)},
    {"sky-water", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Water)}, {"sky-night", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Night)},
    {"sky-lamps", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Lamps)}, {"sky-overall", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Overall)},
    {"shadows", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows)},
    {"color-overview", PageColor, &g_colorTab, Picture::TabOverview}, {"color-basic", PageColor, &g_colorTab, Picture::TabBasic},
    {"color-tones", PageColor, &g_colorTab, Picture::TabTones}, {"color-color", PageColor, &g_colorTab, Picture::TabColor},
    {"color-detail", PageColor, &g_colorTab, Picture::TabDetail}, {"color-filters", PageColor, &g_colorTab, Picture::TabFilters},
    {"color-luts", PageColor, &g_colorTab, Picture::TabLuts},
    {"ambient-occlusion", PageAmbientOcclusion, nullptr, 0}, {"depth-blur", PageDepthBlur, nullptr, 0},
    {"edge-smoothing", PageEdgeSmoothing, nullptr, 0}, {"banding", PageBanding, nullptr, 0}, {"display", PageDisplay, nullptr, 0},
    {"capture-shots", PageCapture, &g_captureTab, CaptureShots}, {"capture-video", PageCapture, &g_captureTab, CaptureVideo},
    {"shaders-look", PageShaders, &g_shadersTab, Looks::kTabLook}, {"shaders-installed", PageShaders, &g_shadersTab, Looks::kTabInstalled},
    {"performance", PagePerformance, nullptr, 0}, {"lot-streaming", PageLotStreaming, nullptr, 0}, {"profiles", PageProfiles, nullptr, 0},
    {"report", PageReport, nullptr, 0},
    {"settings-menu", PageSettings, &g_settingsTab, SettingsMenu}, {"settings-shortcuts", PageSettings, &g_settingsTab, SettingsShortcuts},
    {"settings-compatibility", PageSettings, &g_settingsTab, SettingsCompatibility}, {"settings-about", PageSettings, &g_settingsTab, SettingsAbout},
    {"developer", PageDeveloper, nullptr, 0},
    {"search", PageOverview, nullptr, 0, 2}, {"welcome", PageOverview, nullptr, 0, 3},
    {"preset-save", PageProfiles, nullptr, 0, 4},
};
std::filesystem::path g_tourDir;  // empty: no tour
std::filesystem::path g_tourFile; // the picture being taken
size_t g_tourStop = 0;
int g_tourShot = 0, g_tourWait = 0, g_tourPictures = 0;
float g_tourScroll = -1.0f, g_tourMax = 0.0f, g_tourView = 0.0f; // the content's scroll to show, as far as it goes, its height
bool g_tourAsked = false;

// ---- menu state (render thread, inside the overlay's ImGui frame) ----
char g_search[96] = {};           // the header's search query; non-empty = the content shows the results
bool g_focusSearch = false;       // Ctrl+F: focus the search field this frame
bool g_menuHovered = false;       // the mouse is over the menu window (last frame)
bool g_menuFocused = false;       // the menu window has keyboard focus (last frame)
ImVec2 g_windowMin{}, g_windowMax{}; // the menu window's rectangle (last frame)
std::atomic<bool> g_keysOverMenu{false}; // Alt / B are the menu's (Client::CaptureKey, window thread)
std::atomic<bool> g_menuTextInput{false}; // bare screenshot letters must remain typeable in menu text fields
float g_alpha = 1.0f;             // the menu's opacity (peek, slider drag fade)
bool g_holdCompare = false;       // the hold-to-compare button is held this frame
int g_recRow = -1;                // Shortcuts: the row whose key is being recorded (-1 = none)
void ShortcutsTab();
void LanguageRow();
void RecoveryRow();

// Undo: the feature state at the last click / key activation in the menu (before any widget saw it), and the toast
toml::table g_clickSnapshot;
bool g_haveClickSnapshot = false;
struct Toast {
    bool active = false;
    std::string text;    // as shown
    std::string logText; // English, for the log
    toml::table undo; // the state Undo restores
    bool restoreUi = false;
    ApexConfig::UiSettings undoUi;
    double start = 0.0;
    std::string group;  // ApexUi::ReportChange's group: later reports of it join this toast (one Undo for all)
    double seconds = 4.0;
    bool notice = false; // it only says what was done: a check, no Undo
    bool sky = false;    // an Atmosphere change: Undo goes back to skyDepth of SkyLight's history (Ctrl+Z steps through it)
    size_t skyDepth = 0;
};
Toast g_toast;
constexpr double kToastSeconds = 10.0, kNoticeSeconds = 4.0;
constexpr double kGroupToastSeconds = 6.0; // a group (removals) stays longer: more to read, more to undo
constexpr double kSkyToastSeconds = 5.0;

void ShowToast(const std::string& text, toml::table undo, const std::string& logText = {}) {
    g_toast.active = true;
    g_toast.restoreUi = false;
    g_toast.text = text;
    g_toast.logText = logText.empty() ? text : logText;
    g_toast.undo = std::move(undo);
    g_toast.start = ImGui::GetTime();
    g_toast.group.clear();
    g_toast.seconds = kToastSeconds;
    g_toast.sky = g_toast.notice = false;
}

// A toast that only says what was done: nothing to undo
void ShowNotice(const std::string& text) {
    ShowToast(text, {});
    g_toast.notice = true;
    g_toast.seconds = kNoticeSeconds;
}

// Opens a page (and one of its tabs)
void Go(int page, int* tabOfPage = nullptr, int tab = 0) {
    if (g_toast.notice) g_toast.active = false; // (a notice is about the page left; Undo stays its time)
    g_page = page;
    if (tabOfPage) *tabOfPage = tab;
}

// Descriptions (hover) of the cards that are not ApexPatch features (the patches carry theirs in their metadata)
constexpr const char* kPictureDescription = "Fine-tune how the world looks: brightness, contrast, color and detail, plus film looks, filters "
                                            "and LUT files. Menus and text keep their normal look. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx";
constexpr const char* kShoreDescription = "Ponds and lakes mirror the trees, houses and lamps along their shore, on top of the game's sky reflection. "
                                          "Needs Lighting, plus Depth Blur or Ambient Occlusion, with the game's own Edge Smoothing off. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx";

constexpr const char* kNightLighting = "NightTerrainRelight";
constexpr const char* kUpperFloors = "SplitLevelGroundLight";

// ---- feature state ----

ApexPatch* Find(const char* name) { return PatchManager::Get().Find(name); }

const char* Description(const ApexPatch* patch) {
    const FeatureInfo* meta = patch ? patch->GetMetadata() : nullptr;
    return meta ? meta->description.c_str() : nullptr;
}

bool Loading() { return g_startup.load() != Startup::Running; }

// Switches are inert while features start and on an unsupported game version
bool Switchable(const ApexPatch* patch) { return patch && patch->IsCompatibleWithCurrentVersion() && !Loading(); }

// ApexConfig::ApplyFeatureState, plus: what the Overview's switches remembered no longer applies
void ApplyFeatureStateForgetting(const toml::table& state) {
    ApexConfig::ApplyFeatureState(state);
    // (the Display settings are not part of a profile: those Turn off Apex kept come back, and the Display switch's
    // own memory stays, ForgetAll leaves it)
    if (int screen[6] = {}; OverviewRestore::Has(OverviewRestore::Scope::Apex) && OverviewRestore::Screen(screen)) {
        Screen::Settings s;
        s.mode = screen[0];
        s.width = screen[1];
        s.height = screen[2];
        s.fps = screen[3];
        s.backgroundFps = screen[4];
        s.showFps = screen[5] != 0;
        Screen::Set(s);
    }
    OverviewRestore::ForgetAll();
}

void SetPatch(ApexPatch* patch, bool on) {
    if (on ? patch->Install() : patch->Uninstall()) PatchManager::Get().SetUnsavedChanges(true);
}

void CardError(const std::string& error) {
    if (error.empty()) return;
    ApexUi::IconNote(IconId::TriangleAlert, I18n::Trf("Error: {}", error).c_str(), VioletTheme::kError);
}

void NotAvailableNote(const ApexPatch* patch) { ApexUi::IconNote(IconId::Info, patch->UnavailableReason().c_str()); }

// Whether StateNotes draws anything
bool HasStateNotes(const ApexPatch* patch) { return !patch->IsCompatibleWithCurrentVersion() || Loading() || !patch->GetLastError().empty(); }

// "Not available on <version>", "StartingÃ¢â‚¬Â¦" and the red error of a feature
void StateNotes(const ApexPatch* patch) {
    if (!patch->IsCompatibleWithCurrentVersion()) NotAvailableNote(patch);
    else if (Loading()) ApexUi::IconNote(IconId::Info, "Starting\xE2\x80\xA6");
    CardError(patch->GetLastError());
}

// The GPU cost chip of a feature ("~0.4 ms"); nullptr while it is off or not measured
template <int N> const char* CostChip(float ms, char (&buf)[N]) { return ApexUi::CostChipText(ms, buf, N) ? buf : nullptr; }

// One feature card: header (icon, title, subtitle; the description, which ends with the credit, on hover) with its
// on/off switch and its GPU cost chip, then (below a divider) its state notes and body(patch) while it is on. In the
// search results the body is searched even while the feature is off.
// bodyWhenOff: the body is also called while the feature is off (it then draws only what it shows while off)
// extra: header buttons (a hold-to-compare eye)
template <typename Body>
void FeatureCardWith(const char* patchName, IconId icon, const char* title, const char* subtitle, Body&& body, bool showDivider = true,
                     bool bodyWhenOff = false, ApexUi::HeaderExtra* extra = nullptr) {
    ApexPatch* patch = Find(patchName);
    if (!patch) return;
    ImGui::PushID(patchName);
    if (ApexUi::BeginCard("##Card")) {
        bool on = patch->IsEnabled();
        char chipBuf[24];
        const char* chip = on ? CostChip(patch->GpuCostMs(), chipBuf) : nullptr;
        if (ApexUi::CardHeader(icon, title, subtitle, Description(patch), &on, Switchable(patch), extra, chip)) SetPatch(patch, on);
        const bool enabled = patch->IsEnabled();
        if (((enabled || bodyWhenOff) && showDivider) || HasStateNotes(patch)) ApexUi::CardDivider();
        StateNotes(patch);
        if (enabled || bodyWhenOff || ApexUi::FilterActive()) body(patch);
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// The same with the feature's own controls (RenderCustomUI)
void FeatureCard(const char* patchName, IconId icon, const char* title, const char* subtitle) {
    FeatureCardWith(patchName, icon, title, subtitle, [](ApexPatch* p) { p->RenderCustomUI(); });
}

// A feature page's header: its switch and GPU cost on the title line (ApexUi::PageHeader), then its state notes
// ("Not available on…", "Starting…", an error)
void FeaturePageHeader(const char* patchName, const char* title, const char* subtitle) {
    ApexPatch* patch = Find(patchName);
    if (!patch) { ApexUi::PageTitle(title, subtitle); return; }
    bool on = patch->IsEnabled();
    char chipBuf[24];
    const char* chip = on ? CostChip(patch->GpuCostMs(), chipBuf) : nullptr;
    if (ApexUi::PageHeader(title, subtitle, &on, Switchable(patch), Description(patch), nullptr, chip)) SetPatch(patch, on);
    StateNotes(patch);
}

// A feature page's body: its controls in one card with no header of its own (the page header is the feature's), greyed
// while the feature is off. In the search results (no page header there) it is the feature card with its switch.
template <typename Body>
void FeatureBodyWith(const char* patchName, IconId icon, const char* title, const char* subtitle, Body&& body) {
    if (ApexUi::FilterActive()) { FeatureCardWith(patchName, icon, title, subtitle, body, true, true); return; }
    ApexPatch* patch = Find(patchName);
    if (!patch) return;
    ImGui::PushID(patchName);
    if (ApexUi::BeginCard("##Card")) {
        ImGui::BeginDisabled(!patch->IsEnabled());
        body(patch);
        ImGui::EndDisabled();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}
void FeatureBody(const char* patchName, IconId icon, const char* title, const char* subtitle) {
    FeatureBodyWith(patchName, icon, title, subtitle, [](ApexPatch* p) { ApexUi::OpenIconColumn(); p->RenderCustomUI(); });
}

// A primary "Turn on <feature>" button (inert while the feature cannot be switched); the change can be undone
// The note that something needs a feature, with its Turn on button inside it on the right
void TurnOnNote(const char* text, ApexPatch* patch, const char* label, IconId icon, const char* changeText) {
    if (ApexUi::NoteAction(IconId::Info, text, label, icon, Switchable(patch))) {
        SetPatch(patch, true);
        ApexUi::ReportChange(changeText); // the undo toast shows it translated, the log in English
    }
}

// Tabs whose options need Night Lights: while it is off, a note and the button to turn it on. True when it is on (and
// always in the search results, where the options are searched even while it is off).
// A Lighting tab draws its cards unless Night Lights cannot run on this game version (the page header says why). While
// Night Lights is off the page greys every tab; its switch is on the title line, so no tab repeats a note.
bool NightLightsReady(const char*) {
    ApexPatch* ntr = Find(kNightLighting);
    return ntr && (ntr->IsCompatibleWithCurrentVersion() || ApexUi::FilterActive());
}

// ---- Water Reflections (the shore reflection of Night Lights' lake pass, reflexoNoLago) ----

float g_lastShore = 1.0f; // strength restored when the switch goes back on
constexpr float kShoreDefault = 1.0f; // reflexoNoLago's registered default

bool ShoreOn() { return NightLighting::ShoreReflection() > 0.0f; }

void SetShore(bool on) {
    if (on) {
        NightLighting::SetShoreReflection(g_lastShore > 0.0f ? g_lastShore : kShoreDefault);
    } else {
        const float v = NightLighting::ShoreReflection();
        if (v > 0.0f) g_lastShore = v;
        NightLighting::SetShoreReflection(0.0f);
    }
}

// ---- recommendations: the RTX Remix bridge (DXVK as its fallback) and official Sims3SettingsSetter (Vulkan helps the mod
// work well; both are suggested at the start when missing; when installed, only Settings shows them) ----

constexpr const char* kRecommendText = APEX_PRODUCT_NAME " works on its own, but it pairs well with Sims3SettingsSetter by sims3fiend: a frame "
                                       "rate limiter, fewer stutters and many extra game settings.";
constexpr const char* kVulkanText = "Runs the game on Vulkan through the RTX Remix bridge: fewer stutters and about 600 MB more free memory for big worlds. "
                                    "If the game misbehaves with it or your graphics card cannot run it, use DXVK.";
constexpr const char* kBridgeText = "Moves DXVK into its own 64-bit process: the game keeps about 600 MB more free memory for long sessions and big worlds.";
constexpr const char* kS3PPText = "With Sims 3 Modernization installed, Short Wait Spin and Thread Stack Diet can freeze your Sims for minutes.";
constexpr const wchar_t* kS3SSReleasesUrl = L"https://github.com/sims3fiend/Sims3SettingsSetter/releases";
constexpr const wchar_t* kDxvkReleasesUrl = L"https://github.com/doitsujin/dxvk/releases";
constexpr const wchar_t* kApexReleasesUrl = L"https://github.com/loinyx/Sims3-ApexRadiance/releases";

bool S3SSMissing() {
    const S3SSDetect::Info info = S3SSDetect::Scan(); // cached after the first scan
    return info.scanned && !info.s3ssLoaded && !info.oldCombinedBuild;
}

// Whether the game draws through DXVK (checked once): DXVK's own export (Platform::DxvkD3D9; Proton loads its DXVK from
// the prefix's system folder, which looked like Windows' own), else a d3d9.dll that is not Windows' own and names DXVK
// inside (a DXVK build without that export)
bool DxvkLoaded() {
    static int cached = -1;
    if (cached >= 0) return cached == 1;
    const HMODULE m = GetModuleHandleW(L"d3d9.dll");
    if (!m) return false; // not loaded yet: ask again later
    cached = 0;
    // (the RTX Remix bridge renders through DXVK in its server process: nothing to recommend)
    if (Platform::DxvkD3D9() || Platform::RemixBridge()) {
        cached = 1;
        LOG_INFO(Platform::DxvkD3D9() ? "[Menu] d3d9.dll: DXVK (by its export)" : "[Menu] d3d9.dll: RTX Remix bridge (DXVK in another process)");
        return true;
    }
    wchar_t path[MAX_PATH] = {}, windows[MAX_PATH] = {};
    if (!GetModuleFileNameW(m, path, MAX_PATH)) return false;
    const UINT wl = GetWindowsDirectoryW(windows, MAX_PATH);
    if (wl && _wcsnicmp(path, windows, wl) == 0) return false; // System32 / SysWOW64: Windows' own
    std::ifstream in(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (char& c : bytes) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    cached = bytes.find("dxvk") != std::string::npos ? 1 : 0;
    LOG_INFO(std::format("[Menu] d3d9.dll: {} ({})", ApexUtil::ToUtf8(path), cached ? "DXVK" : "not DXVK"));
    return cached == 1;
}
// (under Wine / Proton never: Proton ships its DXVK, and a d3d9.dll put in Game\Bin there needs a DLL override)
bool DxvkMissing() { return g_startup.load() != Startup::Loading && !Platform::UnderWine() && !DxvkLoaded(); }
// Sims 3 Performance Patch's spin settings next to sims3-modernization: suggested until the file is changed, and the result
// stays in place of the buttons until the game restarts
bool S3PPShown() { return S3PPSettings::Recommended() || S3PPSettings::Get().turnedOff; }
// Sims3SettingsSetter's uncompressed textures under the RTX Remix bridge: suggested until the file is changed, and the result
// stays in place of the button until the game restarts
bool S3SSTexturesShown() { return S3SSTextures::Recommended() || S3SSTextures::Get().turnedOff; }
bool AnythingRecommended() { return S3SSMissing() || DxvkMissing() || S3PPShown() || S3SSTexturesShown(); }
// The RTX Remix bridge (a separate download of the release): offered in Settings > Compatibility only, with no start note,
// while DXVK runs inside the game's 32-bit process
bool BridgeSuggested() { return g_startup.load() != Startup::Loading && !Platform::UnderWine() && DxvkLoaded() && !Platform::RemixBridge(); }

// Opens a page in the default browser, on a short-lived thread (ShellExecute can take a moment and wants COM on its
// thread; the render thread must not wait for it).
void OpenPage(const wchar_t* url) {
    // (07/10, players' Runtime Error: started and run under HookGuard::StartDetached, so neither can end the game)
    HookGuard::StartDetached("Menu: open a page in the browser", [url] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const HINSTANCE r = ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(r) <= 32) LOG_WARNING(std::format("[Menu] Could not open {} ({})", ApexUtil::ToUtf8(url), reinterpret_cast<INT_PTR>(r)));
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

void DownloadS3SSButton() {
    if (ApexUi::IconTextButton("Download##S3SS", IconId::Download, "Opens the Sims3SettingsSetter releases page on GitHub in your browser"))
        OpenPage(kS3SSReleasesUrl);
}
constexpr const char* kS3SSTexturesText =
    "With the RTX Remix bridge, Sims3SettingsSetter's uncompressed lot and Sim textures make every texture 4 to 8 times bigger, and copying them to the bridge makes the camera stutter. Apex can turn both off in Sims3SettingsSetter's settings; the change applies after a restart.";
// Each recommendation is a control row (name, what it does, its action on the right), as every other setting; a write
// error is a warning note under it
void S3SSTexturesItem() {
    const S3SSTextures::State& s = S3SSTextures::Get();
    const char* off = "Turn off##S3SSTextures";
    if (ApexUi::BeginControlRow("Sims3SettingsSetter", s.turnedOff ? "Turned off. Restart the game to apply." : kS3SSTexturesText,
                                s.turnedOff ? 0.0f : ApexUi::ButtonWidth(off, true))) {
        if (!s.turnedOff && ApexUi::IconTextButton(off, IconId::Check, "Turns off both options in S3SS.toml and keeps a copy of the old file", ButtonKind::Primary))
            S3SSTextures::Apply();
        ApexUi::EndControlRow();
    }
    if (!s.turnedOff && !s.error.empty())
        ApexUi::IconNote(IconId::TriangleAlert, "Could not change S3SS.toml. Open it and set enabled = false under UncompressedLotTexturesPatch and UncompressedSimTexturesPatch.",
                         VioletTheme::kWarning);
}
void S3PPItem() {
    const S3PPSettings::State& s3pp = S3PPSettings::Get();
    const char* off = "Turn off##S3PP";
    const char* open = "Open Sims3Performance.ini";
    const float w = s3pp.turnedOff ? 0.0f : ApexUi::ButtonWidth(open, true) + ImGui::GetStyle().ItemSpacing.x + ApexUi::ButtonWidth(off, true);
    if (ApexUi::BeginControlRow("Sims 3 Performance Patch", s3pp.turnedOff ? "Turned off. Restart the game to apply." : kS3PPText, w)) {
        if (!s3pp.turnedOff) {
            if (ApexUi::IconTextButton(open, IconId::ExternalLink, "Opens the file in your text editor")) OpenPage(s3pp.ini.c_str());
            ImGui::SameLine();
            if (ApexUi::IconTextButton(off, IconId::Check, "Sets ShortWaitSpin and ThreadStackDiet to 0 and keeps a copy of the old file", ButtonKind::Primary))
                S3PPSettings::Apply();
        }
        ApexUi::EndControlRow();
    }
    if (!s3pp.turnedOff && !s3pp.error.empty())
        ApexUi::IconNote(IconId::TriangleAlert, "Could not change Sims3Performance.ini. Open it and set ShortWaitSpin and ThreadStackDiet to 0.", VioletTheme::kWarning);
}
void DownloadDxvkButton() {
    if (ApexUi::IconTextButton("Download##DXVK", IconId::Download, "Opens the DXVK releases page on GitHub in your browser"))
        OpenPage(kDxvkReleasesUrl);
}

// The missing ones, each with its line and Download (Overview and Compatibility settings)
void RecommendedItems() {
    if (DxvkMissing()) {
        if (ApexUi::BeginControlRow("RTX Remix bridge", kVulkanText, ApexUi::ButtonWidth("Download##Bridge", true))) {
            if (ApexUi::IconTextButton("Download##Bridge", IconId::Download, "Opens the Apex Radiance releases page on GitHub, where the bridge is a separate download",
                                       ButtonKind::Primary))
                OpenPage(kApexReleasesUrl);
            ApexUi::EndControlRow();
        }
        if (ApexUi::BeginControlRow("DXVK", nullptr, ApexUi::ButtonWidth("Download##DXVK", true))) {
            DownloadDxvkButton();
            ApexUi::EndControlRow();
        }
    }
    if (S3SSMissing() && ApexUi::BeginControlRow("Sims3SettingsSetter", kRecommendText, ApexUi::ButtonWidth("Download##S3SS", true))) {
        DownloadS3SSButton();
        ApexUi::EndControlRow();
    }
    if (S3PPShown()) S3PPItem();
    if (S3SSTexturesShown()) S3SSTexturesItem();
}
void DontShowRecommended() {
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    ui.recommendS3SS = false; // [ui] recommend_s3ss (both recommendations); Settings > Compatibility keeps the links
    ApexConfig::SetUi(ui);
}

void RecommendS3SSCard() {
    if (!AnythingRecommended() || !ApexConfig::GetUi().recommendS3SS) return;
    ImGui::PushID("RecommendS3SS");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::Puzzle, "Recommended for " APEX_PRODUCT_NAME, "For the mod to work at its best", nullptr, nullptr);
        ApexUi::CardDivider();
        RecommendedItems();
        ApexUi::Gap(ApexUi::kSpace2);
        const std::string dontShow = std::string(I18n::Tr("Don't show again")) + "###DontShowS3SS"; // the id stays English
        if (ImGui::TextLink(dontShow.c_str())) DontShowRecommended();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- Overview ----

bool g_menuGameAaOn = false;

constexpr const char* kOverviewMainPatches[] = {
    kNightLighting, "AmbientOcclusion", "SceneDither", "DepthBlur", "EdgeSmoothing", Looks::kPatchName, SunShadows::kName, SkyLight::kName,
};
bool Comparing(); // the Compare shortcut has the effects off (defined with ToggleCompare)
void ToggleCompare();

constexpr const char* kOverviewPerformancePatches[] = {
    Performance::kResourceCacheName, Performance::kLookupMissesName, Performance::kFileListName,
    Performance::kRoomLightQueueName, Performance::kLotLightingName, Performance::kWallShadingName,
    Performance::kFastTextureName, Performance::kFastCacheName, Performance::kFastCasName,
    Performance::kFastMemoryName, Performance::kSceneBudgetName, Performance::kObjectIndexName,
    Performance::kMemoryGuardName, Performance::kWindowRepaintName, Performance::kScriptMathName,
    Performance::kPickSkipName, Performance::kDeadlineSlicingName,
};
constexpr const char* kOverviewLotPatches[] = {Performance::kLotDetailRangeName, Performance::kLotVisibilityOverrideName,
                                               Performance::kMapViewStreamingBlockerName};

// "12 of 17 on": the Performance options this game version has, and how many of them are on
template <size_t N> std::string GroupCountText(const char* const (&names)[N]) {
    int on = 0, total = 0;
    for (const char* name : names) {
        const ApexPatch* patch = Find(name);
        if (!patch || !patch->IsCompatibleWithCurrentVersion()) continue;
        ++total;
        if (patch->IsEnabled()) ++on;
    }
    return I18n::Trf("{} of {} on", on, total);
}
std::string PerformanceCountText() { return GroupCountText(kOverviewPerformancePatches); }

template <size_t N> bool GroupAnyOn(const char* const (&names)[N], const char* except = nullptr) {
    for (const char* name : names)
        if (except && std::string_view(name) == except) continue;
        else if (const ApexPatch* patch = Find(name); patch && patch->IsEnabled()) return true;
    return false;
}
template <size_t N> bool GroupSwitchable(const char* const (&names)[N]) {
    if (Loading()) return false;
    for (const char* name : names)
        if (!Find(name)) return false;
    return true;
}

// A page's group switch (Performance, Lot Streaming): off remembers the options that were on and turns them off; on turns
// back on exactly those (every option when nothing is remembered). Kept across restarts (OverviewRestore). except = an
// option left as it is (Room to save, when All effects turns the effects off).
template <size_t N> void SetGroup(const char* const (&names)[N], OverviewRestore::Scope scope, bool on, const char* except = nullptr) {
    if (on) {
        const std::vector<std::string> remembered = OverviewRestore::Names(scope);
        // none of the remembered names still in the list (nothing remembered, or only removed options): all of them
        const bool all = std::none_of(std::begin(names), std::end(names), [&](const char* n) {
            return std::find(remembered.begin(), remembered.end(), n) != remembered.end();
        });
        for (const char* name : names) // in list order: an extension after its parent
            if (all || std::find(remembered.begin(), remembered.end(), name) != remembered.end())
                if (ApexPatch* patch = Find(name); patch && Switchable(patch) && !patch->IsEnabled()) SetPatch(patch, true);
        OverviewRestore::Forget(scope);
    } else {
        std::vector<std::string> wasOn;
        for (const char* name : names)
            if (const ApexPatch* patch = Find(name); patch && patch->IsEnabled() && !(except && std::string_view(name) == except)) wasOn.emplace_back(name);
        if (wasOn.empty()) return;
        if (OverviewRestore::Has(scope)) // (e.g. All effects kept Room to save, then the Performance switch turned it off too)
            for (const std::string& n : OverviewRestore::Names(scope))
                if (std::find(wasOn.begin(), wasOn.end(), n) == wasOn.end()) wasOn.push_back(n);
        OverviewRestore::Remember(scope, wasOn);
        for (auto it = std::rbegin(names); it != std::rend(names); ++it) // extensions before their parent
            if (ApexPatch* patch = Find(*it); patch && Switchable(patch) && patch->IsEnabled() && !(except && std::string_view(*it) == except)) SetPatch(patch, false);
    }
}

// Display as a page switch: off keeps its settings and puts the game's own window and no limit back; on restores them
bool DisplayOn() { return !(Screen::Get() == Screen::Settings{}); }
void SetDisplay(bool on) {
    if (on && !OverviewRestore::Has(OverviewRestore::Scope::Display)) { // nothing to restore: choose a mode or a limit there
        Go(PageDisplay);
        return;
    }
    if (on) {
        const std::vector<std::string> v = OverviewRestore::Names(OverviewRestore::Scope::Display);
        if (v.size() == 6) {
            Screen::Settings s;
            s.mode = std::atoi(v[0].c_str());
            s.width = std::atoi(v[1].c_str());
            s.height = std::atoi(v[2].c_str());
            s.fps = std::atoi(v[3].c_str());
            s.backgroundFps = std::atoi(v[4].c_str());
            s.showFps = v[5] == "1";
            Screen::Set(s);
        }
        OverviewRestore::Forget(OverviewRestore::Scope::Display);
    } else {
        const Screen::Settings s = Screen::Get();
        OverviewRestore::Remember(OverviewRestore::Scope::Display, {std::to_string(s.mode), std::to_string(s.width), std::to_string(s.height),
                                                                    std::to_string(s.fps), std::to_string(s.backgroundFps), s.showFps ? "1" : "0"});
        Screen::Set(Screen::Settings{});
    }
}

// ---- the Overview's page tiles: one per page, its switch turns the whole page on or off ----
struct OverviewTile {
    const char* id;
    IconId icon;
    const char* name;
    const char* phrase;
    int page;
    int* tab;
    int tabIndex;
    bool (*isOn)();
    void (*set)(bool on);
    bool (*switchable)();
    std::string (*detail)();
    bool inAllEffects;
};

std::string PatchDetail(const char* name) {
    const ApexPatch* patch = Find(name);
    if (!patch || !patch->IsEnabled()) return {};
    char buf[24];
    std::string s = CostChip(patch->GpuCostMs(), buf) ? buf : "";
    if (const char* summary = patch->OverviewSummary(); summary && *summary && std::strcmp(name, kNightLighting) != 0)
        s = std::string(I18n::Tr(summary)) + (s.empty() ? "" : " \xC2\xB7 ") + s;
    const bool blocked = g_menuGameAaOn && (!std::strcmp(name, "EdgeSmoothing") || !std::strcmp(name, "DepthBlur") || !std::strcmp(name, "AmbientOcclusion"));
    return blocked ? std::string(I18n::Tr("Waiting for game settings")) : s;
}
#define APEX_PATCH_TILE(fn, patchName)                                                                                                     \
    bool fn##On() { const ApexPatch* p = Find(patchName); return p && p->IsEnabled(); }                                                 \
    void fn##Set(bool on) { if (ApexPatch* p = Find(patchName); p && Switchable(p)) SetPatch(p, on); }                                   \
    bool fn##Switchable() { return Switchable(Find(patchName)); }                                                                         \
    std::string fn##Detail() { return PatchDetail(patchName); }
APEX_PATCH_TILE(Lights, kNightLighting)
APEX_PATCH_TILE(Banding, "SceneDither")
APEX_PATCH_TILE(Occlusion, "AmbientOcclusion")
APEX_PATCH_TILE(Blur, "DepthBlur")
APEX_PATCH_TILE(Edges, "EdgeSmoothing")
APEX_PATCH_TILE(Shadows, SunShadows::kName)
APEX_PATCH_TILE(Sky, SkyLight::kName)
#undef APEX_PATCH_TILE

bool WaterSwitchable() { return !Loading(); }
std::string WaterDetail() { return ShoreOn() && g_menuGameAaOn ? std::string(I18n::Tr("Waiting for game settings")) : std::string(); }
bool ColorOn() { return Picture::Get().GetParams().enabled; }
void ColorSet(bool on) {
    PictureParams p = Picture::Get().GetParams();
    if (p.enabled == on) return;
    p.enabled = on;
    Picture::Get().SetParams(p, true);
}
bool AlwaysSwitchable() { return !Loading(); }
std::string ColorDetail() {
    char buf[24];
    return ColorOn() && CostChip(Picture::Get().GpuMs(), buf) ? std::string(buf) : std::string();
}
bool PerfOn() { return GroupAnyOn(kOverviewPerformancePatches); }
void PerfSet(bool on) { SetGroup(kOverviewPerformancePatches, OverviewRestore::Scope::Performance, on); }
bool PerfSwitchable() { return GroupSwitchable(kOverviewPerformancePatches); }
std::string PerfDetail() { return GroupCountText(kOverviewPerformancePatches); }
bool LotOn() { return GroupAnyOn(kOverviewLotPatches); }
void LotSet(bool on) { SetGroup(kOverviewLotPatches, OverviewRestore::Scope::LotStreaming, on); }
bool LotSwitchable() { return GroupSwitchable(kOverviewLotPatches); }
std::string LotDetail() { return GroupCountText(kOverviewLotPatches); }
std::string DisplayDetail() { return Screen::Summary(); }
bool ShadersOn() { const ApexPatch* p = Find(Looks::kPatchName); return p && p->IsEnabled(); }
void ShadersSet(bool on) { if (ApexPatch* p = Find(Looks::kPatchName); p && Switchable(p)) SetPatch(p, on); }
bool ShadersSwitchable() { return Switchable(Find(Looks::kPatchName)); }
// The Shaders row: the look's name and its cost while on ("Off" is the row's phrase)
std::string ShadersLookDetail() {
    const ApexPatch* patch = Find(Looks::kPatchName);
    if (!patch || !patch->IsEnabled()) return {};
    std::string s = Looks::LookName();
    if (s.empty()) return I18n::Tr("No look chosen");
    char buf[24];
    if (CostChip(patch->GpuCostMs(), buf)) s += " \xC2\xB7 " + std::string(buf);
    return s;
}

constexpr const char* kSkySubtitle = "Replaces lighting mods: change sun, sky, water and nights live, with no restart";

const OverviewTile* OverviewTiles(int& count) {
    // Each with its page's own subtitle. Display, Water & Snow and Capture have no switch (set = nullptr): Display shows its
    // window mode, and Lighting's switch covers the ponds' glow (Water Reflections keeps its own).
    static const OverviewTile kTiles[] = {
        {"Lighting", IconId::MoonStar, "Lighting", "Warm lamp light around your lots at night", PageLighting, nullptr, 0, LightsOn, LightsSet, LightsSwitchable, LightsDetail, true},
        {"SkyLight", IconId::CloudSun, "Atmosphere", "Sun, sky, weather, fog and nights", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub), SkyOn, SkySet, SkySwitchable, [] { return std::string(); }, true},
        {"Shadows", IconId::SunDim, "Shadows", "How far and how soft the sun's shadows are", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows), ShadowsOn, ShadowsSet, ShadowsSwitchable, ShadowsDetail, true},
        {"Color", IconId::Palette, "Color", "How the game's picture looks", PageColor, nullptr, 0, ColorOn, ColorSet, AlwaysSwitchable, ColorDetail, true},
        {"Shaders", IconId::SwatchBook, "Shaders", "ReShade looks and shaders on the game's picture", PageShaders, nullptr, 0, ShadersOn, ShadersSet, ShadersSwitchable, ShadersLookDetail, true},
        {"Occlusion", IconId::Contrast, "Ambient Occlusion", "Soft shade where things meet", PageAmbientOcclusion, nullptr, 0, OcclusionOn, OcclusionSet, OcclusionSwitchable, OcclusionDetail, true},
        {"Blur", IconId::Aperture, "Depth Blur", "Softly blurs the distant background", PageDepthBlur, nullptr, 0, BlurOn, BlurSet, BlurSwitchable, BlurDetail, true},
        {"Edges", IconId::Spline, "Edge Smoothing", "Clean edges on the world; menus stay sharp", PageEdgeSmoothing, nullptr, 0, EdgesOn, EdgesSet, EdgesSwitchable, EdgesDetail, true},
        {"Banding", IconId::Blend, "Banding Fix", "Smooth light and gradients, with no color steps", PageBanding, nullptr, 0, BandingOn, BandingSet, BandingSwitchable, BandingDetail, true},
        {"Display", IconId::Monitor, "Display", "Window mode, resolution and frame-rate limit", PageDisplay, nullptr, 0, DisplayOn, nullptr, AlwaysSwitchable, DisplayDetail, false},
        {"Performance", IconId::Gauge, "Performance", "Fewer stutters while you play", PagePerformance, nullptr, 0, PerfOn, PerfSet, PerfSwitchable, PerfDetail, true},
        {"Water", IconId::WavesHorizontal, "Water & Snow", "Pond lighting, water reflections and sidewalk snow", PageWaterSnow, nullptr, 0, ShoreOn, nullptr, WaterSwitchable, WaterDetail, false},
        {"Capture", IconId::Camera, "Capture", "Screenshots and videos with your effects", PageCapture, nullptr, 0, ColorOn, nullptr, AlwaysSwitchable, [] { return std::string(); }, false},
        {"LotStreaming", IconId::Layers, "Lot Streaming", "How far lots show in full detail", PageLotStreaming, nullptr, 0, LotOn, LotSet, LotSwitchable, LotDetail, false},
    };
    count = static_cast<int>(IM_COUNTOF(kTiles));
    return kTiles;
}

// All effects: every page tile but Display. Off remembers which tiles were on (each tile keeps its own options); Room
// to save stays on, as before. On turns back on the remembered tiles (all of them when nothing is remembered).
bool AnyOverviewEffectEnabled() {
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    for (int i = 0; i < n; i++)
        if (tiles[i].inAllEffects && (std::string_view(tiles[i].id) == "Performance" ? GroupAnyOn(kOverviewPerformancePatches, Performance::kMemoryGuardName) : tiles[i].isOn()))
            return true;
    return false;
}
void SetAllOverviewEffects(bool on) {
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    if (on) {
        const std::vector<std::string> remembered = OverviewRestore::Names(OverviewRestore::Scope::Effects);
        const bool all = !OverviewRestore::Has(OverviewRestore::Scope::Effects) || remembered.empty();
        for (int i = 0; i < n; i++) {
            if (!tiles[i].inAllEffects || !(all || std::find(remembered.begin(), remembered.end(), tiles[i].id) != remembered.end())) continue;
            // Performance: Room to save stayed on, so the tile reads on; its other options come back through its own set
            const bool perf = std::string_view(tiles[i].id) == "Performance";
            if (perf ? !GroupAnyOn(kOverviewPerformancePatches, Performance::kMemoryGuardName) : !tiles[i].isOn()) tiles[i].set(true);
        }
        OverviewRestore::Forget(OverviewRestore::Scope::Effects);
    } else {
        std::vector<std::string> wasOn;
        for (int i = 0; i < n; i++)
            if (tiles[i].inAllEffects && (std::string_view(tiles[i].id) == "Performance" ? GroupAnyOn(kOverviewPerformancePatches, Performance::kMemoryGuardName) : tiles[i].isOn()))
                wasOn.emplace_back(tiles[i].id);
        if (wasOn.empty()) return;
        OverviewRestore::Remember(OverviewRestore::Scope::Effects, wasOn);
        for (int i = n - 1; i >= 0; i--) {
            if (!tiles[i].inAllEffects || !tiles[i].isOn()) continue;
            if (std::string_view(tiles[i].id) == "Performance")
                SetGroup(kOverviewPerformancePatches, OverviewRestore::Scope::Performance, false, Performance::kMemoryGuardName);
            else tiles[i].set(false);
        }
    }
}

// Turn off Apex: everything with a switch in the menu off (every page, Room to save, Every-Story Ground Light, Display),
// remembered as it was; Turn Apex on puts it back. Kept across restarts.
bool ApexTurnedOff() { return OverviewRestore::Has(OverviewRestore::Scope::Apex); }
void SetApexOff(bool off) {
    std::vector<const char*> names(std::begin(kOverviewMainPatches), std::end(kOverviewMainPatches));
    names.push_back(kUpperFloors);
    names.insert(names.end(), std::begin(kOverviewPerformancePatches), std::end(kOverviewPerformancePatches));
    names.push_back(Performance::kStringTableIndexName); // (outside Home's Performance switch, but a feature of Apex all the same)
    names.insert(names.end(), std::begin(kOverviewLotPatches), std::end(kOverviewLotPatches));
    if (off) {
        std::vector<std::string> wasOn;
        if (ShoreOn()) wasOn.emplace_back("#shore");
        if (ColorOn()) wasOn.emplace_back("#picture");
        for (const char* name : names)
            if (const ApexPatch* p = Find(name); p && p->IsEnabled()) wasOn.emplace_back(name);
        const Screen::Settings s = Screen::Get();
        const int screen[6] = {s.mode, s.width, s.height, s.fps, s.backgroundFps, s.showFps ? 1 : 0};
        OverviewRestore::RememberScreen(screen);
        OverviewRestore::Remember(OverviewRestore::Scope::Apex, wasOn);
        SetShore(false);
        ColorSet(false);
        for (auto it = names.rbegin(); it != names.rend(); ++it)
            if (ApexPatch* p = Find(*it); p && Switchable(p) && p->IsEnabled()) SetPatch(p, false);
        Screen::Set(Screen::Settings{});
        LOG_INFO(std::format("[Menu] Apex turned off: {} parts off, remembered", wasOn.size()));
    } else {
        const std::vector<std::string> wasOn = OverviewRestore::Names(OverviewRestore::Scope::Apex);
        const auto had = [&](const char* n) { return std::find(wasOn.begin(), wasOn.end(), n) != wasOn.end(); };
        for (const char* name : names)
            if (had(name))
                if (ApexPatch* p = Find(name); p && Switchable(p) && !p->IsEnabled()) SetPatch(p, true);
        for (const std::string& n : wasOn) // (also what LoadFeatures held while Apex was off)
            if (ApexPatch* p = n[0] == '#' ? nullptr : Find(n.c_str()); p && Switchable(p) && !p->IsEnabled()) SetPatch(p, true);
        if (had("#picture")) ColorSet(true);
        if (had("#shore")) SetShore(true);
        int screen[6] = {};
        if (OverviewRestore::Screen(screen)) {
            Screen::Settings s;
            s.mode = screen[0];
            s.width = screen[1];
            s.height = screen[2];
            s.fps = screen[3];
            s.backgroundFps = screen[4];
            s.showFps = screen[5] != 0;
            Screen::Set(s);
        }
        OverviewRestore::Forget(OverviewRestore::Scope::Apex);
        LOG_INFO("[Menu] Apex turned back on");
    }
}

// The pages by what they are about, in the rail's order, each a tile: a click opens the page, its switch turns it on or off
// (Water & Snow, Display and Capture: the state alone, no switch). All effects' switch is on the title's line
void HomeTiles() {
    struct Group { IconId icon; const char* title; std::initializer_list<const char*> ids; };
    static const Group kGroups[] = {
        {IconId::Globe, "World", {"Lighting", "SkyLight", "Shadows", "Water"}},
        {IconId::Image, "Image", {"Color", "Shaders", "Occlusion", "Blur", "Edges", "Banding"}},
        {IconId::Gamepad2, "Game", {"Performance", "LotStreaming", "Display", "Capture"}},
    };
    const float gap = ApexUi::kSpace3 * ApexUi::Unit();
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    int on = 0, switches = 0; // (the tiles with a switch)
    for (int i = 0; i < n; i++)
        if (tiles[i].set) { ++switches; on += tiles[i].isOn() ? 1 : 0; }
    ImGui::PushID("Effects");
    const bool locked = Loading() || ApexTurnedOff() || Comparing(); // (Compare holds the effects off: nothing to remember then)
    bool all = AnyOverviewEffectEnabled();
    if (ApexUi::GroupSwitch(IconId::Power, "Effects", I18n::Trf("{} of {} on", on, switches).c_str(), "Turns every page below on or off; each page remembers its own options", &all, !locked))
        SetAllOverviewEffects(all);
    float w = 0.0f;
    const int columns = ApexUi::TileColumns(190.0f, 2, &w); // (groups of 4, 6 and 4: two columns leave no gap)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    for (const Group& group : kGroups) {
        int with = 0, lit = 0;
        for (const char* id : group.ids)
            for (int i = 0; i < n; i++)
                if (tiles[i].set && std::strcmp(tiles[i].id, id) == 0) ++with, lit += tiles[i].isOn() ? 1 : 0;
        ApexUi::GalleryHeading(group.icon, group.title, I18n::Trf("{} of {} on", lit, with).c_str());
        int k = 0;
        for (const char* id : group.ids)
            for (int i = 0; i < n; i++) {
                const OverviewTile& t = tiles[i];
                if (std::strcmp(t.id, id) != 0) continue;
                if (k++ % columns) ImGui::SameLine(0.0f, gap);
                bool value = t.isOn(), opened = false;
                std::string detail = value || !t.set ? t.detail() : std::string();
                const bool waits = value && t.set && detail == I18n::Tr("Waiting for game settings");
                if (detail.empty()) detail = I18n::Tr(t.phrase); // nothing measured or the page is off: what the page does
                if (ApexUi::FeatureTile(t.id, t.icon, t.name, detail.c_str(), t.set ? &value : nullptr, t.switchable() && !locked, waits, k % columns ? w : ImGui::GetContentRegionAvail().x, &opened)) t.set(value);
                if (opened) Go(t.page, t.tab, t.tabIndex);
            }
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ApexUi::kSpace4 - ApexUi::kSpace3) * ApexUi::Unit()); // (a surface leaves 16 under it, the tiles left 12)
    }
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::PopStyleVar();
    ImGui::PopID();
}

// The status card: Frame rate and Game memory as two halves with a hairline between them (one under the other when
// narrow); both draw the same rows (ApexUi::Status*), so they line up
void OverviewStatusCard() {
    ImGui::PushID("Status");
    if (ApexUi::BeginCard("##Card")) {
        const float u = ApexUi::Unit();
        const bool two = ImGui::GetContentRegionAvail().x >= 460.0f * u;
        const float gap = 28.0f * u;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(gap * 0.5f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, Col(VioletTheme::kCardBorder));
        if (ImGui::BeginTable("##Halves", two ? 2 : 1, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX | (two ? ImGuiTableFlags_BordersInnerV : 0))) {
            ImGui::TableNextColumn();
            if (Screen::RenderFpsTile(two)) Go(PageDisplay); // the limit and the window mode live there
            if (!two) { // stacked: a hairline between the two, like the vertical one side by side
                ApexUi::Gap(ApexUi::kSpace4 * 0.5f);
                ImGui::PushStyleColor(ImGuiCol_Separator, Col(VioletTheme::kCardBorder));
                ImGui::Separator();
                ImGui::PopStyleColor();
                ApexUi::Gap(ApexUi::kSpace4 * 0.5f);
            }
            ImGui::TableNextColumn();
            if (MemoryMeter::RenderTile()) Go(PagePerformance); // Room to save and the low-memory note live there
            ImGui::EndTable();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Header actions: Refresh lights, Turn off Apex (Turn Apex on while it is off), right-aligned on the title's last line;
// under the title when there is no room beside it
void OverviewActions(float titleTop, float titleBottom) {
    const float u = ApexUi::Unit(), gap = ApexUi::kSpace2 * u;
    const bool off = ApexTurnedOff();
    const char* power = off ? "Turn Apex on" : "Turn off Apex";
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    const float wRefresh = ApexUi::ButtonWidth("Refresh lights", true), wPower = ApexUi::ButtonWidth(power, true);
    const float total = wRefresh + gap + wPower, avail = ImGui::GetContentRegionAvail().x;
    const float titleW = ImGui::CalcTextSize(I18n::Tr("How the game is running and what is in use")).x + (64.0f + ApexUi::kSpace4) * u; // (after the page's icon)
    const float afterTitle = ImGui::GetCursorPosY();
    const bool beside = titleW + total <= avail;
    if (beside) // beside the title, centred on the title and its subtitle
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + avail - total, titleTop + std::max(0.0f, (titleBottom - titleTop - ImGui::GetFrameHeight()) * 0.5f)));
    ImGui::BeginDisabled(Loading() || off || !LightsOn());
    if (ApexUi::IconTextButton("Refresh lights", IconId::RefreshCw, "Recalculates the lighting of the lots around you")) NightLighting::RefreshAll(); // (one name for this action everywhere)
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(Loading() || Comparing());
    if (ApexUi::IconTextButton(power, IconId::Power, off ? "Turns back on everything Turn off Apex turned off" : "Turns off every Apex feature, Room to save and Display; your settings are kept",
                               off ? ButtonKind::Primary : ButtonKind::Secondary))
        SetApexOff(!off);
    ImGui::EndDisabled();
    if (beside) ImGui::SetCursorPosY(std::max(afterTitle, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY() +
                                                          ApexUi::kSpace3 * u - ImGui::GetStyle().ItemSpacing.y));
    else ApexUi::CardGap();
}

void GameAaCompatibilityNotice(bool allEffects = false); // below
void OldStandaloneItem();                               // below
void NowTiles(); // below, with the Presets page
void OverviewPage() {
    const char* subtitle = ApexTurnedOff() ? "Apex is off; your settings are kept" : "How the game is running and what is in use";
    const float titleTop = ImGui::GetCursorPosY();
    ApexUi::PageTitle("Home", subtitle);
    const float titleBottom = ImGui::GetCursorPosY() - ApexUi::kSpace4 * ApexUi::Unit();
    ImGui::PushID("Overview");
    OverviewActions(titleTop, titleBottom);
    // What needs a look outside Apex (the former Attention page): first, and only while something applies
    GameAaCompatibilityNotice(true);
    OldStandaloneItem();
    RecommendS3SSCard();
    NowTiles();
    OverviewStatusCard();
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, ApexUi::kSpace4 * ApexUi::Unit() - ImGui::GetStyle().ItemSpacing.y)));
    HomeTiles();
    ImGui::PopID();
}

// ---- World > Lighting ----

// "Upper floors light the ground": the Every-Story Ground Light feature's own switch, first in the Stories card
void UpperFloorRow() {
    ApexPatch* patch = Find(kUpperFloors);
    if (!patch) return;
    constexpr const char* kLabel = "Upper floors light the ground";
    constexpr const char* kText = "Lamps upstairs also light the yard below";
    ImGui::PushID("UpperFloors");
    if (NightLighting::SplitLevelProvidedByS3SS()) {
        // Sims3SettingsSetter's own fix does it: shown on, not switchable here
        bool on = true;
        ImGui::BeginDisabled();
        ApexUi::SwitchRow(kLabel, &on, kText);
        ImGui::EndDisabled();
        ApexUi::IconNote(IconId::Info, "Already handled by Sims3SettingsSetter (its Split-Level Lighting Fix is on)");
    } else {
        bool on = patch->IsEnabled();
        ImGui::BeginDisabled(!Switchable(patch));
        if (ApexUi::SwitchRow(kLabel, &on, kText, patch->IsEnabledByDefault())) {
            SetPatch(patch, on);
            NightLighting::RefreshSoon(); // the ground light is baked again with it (any lighting setting refreshes the lighting)
        }
        ImGui::EndDisabled();
        if (!patch->IsCompatibleWithCurrentVersion()) NotAvailableNote(patch);
        CardError(patch->GetLastError());
    }
    ImGui::PopID();
}

void LampLightingCard(); // below (System > Performance before; a Night Lights setting)
// Atmosphere > Night with its Moonlight row pulsed (Night Lights' Moonlight and Night color live there)
void ShowMoonlight() {
    Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Night));
    ApexUi::FocusRow("Moonlight");
}
// the same page with Night color pulsed (Rooms at Night's tone while the rooms follow it)
void ShowNightColor() {
    Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Night));
    ApexUi::FocusRow("Night color");
}
void LampsTabContent() {
    // (the search results have no page header: there the Night Lights switch is its own row)
    if (ApexUi::FilterActive()) FeatureCardWith(kNightLighting, IconId::MoonStar, "Lighting", "Lamps light your neighborhood at night", [](ApexPatch*) {}, false);
    if (!NightLightsReady("")) return;
    if (ApexUi::BeginCard("##NightBalance")) {
        NightLighting::DrawLightingBalance();
    }
    ApexUi::EndCard();
    LampLightingCard();
}

void OutsideTabContent() {
    if (!NightLightsReady("the ground and lots")) return;
    NightLighting::DrawGroundCard();
    NightLighting::DrawBuildingsCard();
    NightLighting::DrawObjectsCard();
}

// The Stories card first: the rooms below depend on its "Outdoor light between floors"
void InsideTabContent() {
    if (!NightLightsReady("the stories")) return;
    NightLighting::DrawStoriesCard(&UpperFloorRow);
    NightLighting::DrawRoomsCard(ShowNightColor);
    NightLighting::DrawLightDetailCard();
}

void FixesTabContent() {
    if (NightLightsReady("the ground and lots")) NightLighting::DrawGameFixes();
}

void LightingPage() {
    ApexPatch* ntr = Find(kNightLighting);
    bool on = ntr && ntr->IsEnabled();
    char chipBuf[24];
    const char* chip = on ? CostChip(ntr->GpuCostMs(), chipBuf) : nullptr;
    if (ntr && ApexUi::PageHeader("Lighting", "Warm lamp light around your lots at night", &on, Switchable(ntr), Description(ntr), nullptr, chip))
        SetPatch(ntr, on);
    if (!ntr) ApexUi::PageTitle("Lighting", "Warm lamp light around your lots at night");
    if (ntr) StateNotes(ntr);
    static const char* const kTabs[] = {"Lamps & balance", "Outside", "Inside & floors", "Game fixes"};
    if (!g_placesShown) ApexUi::TabBar("##LightingTabs", &g_lightingTab, kTabs, IM_COUNTOF(kTabs));
    ImGui::BeginDisabled(ntr && !ntr->IsEnabled());
    switch (g_lightingTab) {
    case LightingOutside: OutsideTabContent(); break;
    case LightingInside: InsideTabContent(); break;
    case LightingFixes: FixesTabContent(); break;
    default: LampsTabContent(); break;
    }
    ImGui::EndDisabled();
    // The Sims cards work while Night Lights is off (Sim shader fixes): never greyed with the tabs
    if (g_lightingTab == LightingLamps) {
        NightLighting::DrawSimLightingCard();
        ImGui::BeginDisabled(ntr && !ntr->IsEnabled());
        NightLighting::DrawRefreshCard();
        ImGui::EndDisabled();
    }
    if (g_lightingTab == LightingFixes) NightLighting::DrawSimFixesCard();
}

// ---- World > Water & Snow ----

void GameEdgeSmoothingNote(const char* forWhat); // Image > Depth Blur, below

// pageNote: the Water & Snow page already says, once above the cards, that Night Lights is off
void WaterReflectionsCard(bool pageNote = false) {
    ApexPatch* ntr = Find(kNightLighting);
    if (!ntr) return;
    ApexPatch* blur = Find("DepthBlur");
    ImGui::PushID("WaterReflections");
    if (ApexUi::BeginCard("##Card")) {
        bool on = ShoreOn();
        if (ApexUi::CardHeader(IconId::MirrorRound, "Water reflections", "Ponds mirror trees, houses and lamps", kShoreDescription, &on, !Loading())) SetShore(on);
        // The reflection is drawn by Night Lights' water pass and reads the shared scene depth (Depth Blur, Ambient Occlusion
        // or Edge Smoothing's depth edges keep it)
        const bool needLights = !ntr->IsEnabled() && !pageNote, needBlur = blur && !blur->IsEnabled() && !DepthShare::Texture();
        if (needLights || needBlur || on) ApexUi::CardDivider();
        if (needLights) TurnOnNote("Needs Lighting", ntr, "Turn on Lighting", IconId::MoonStar, "Lighting turned on");
        if (needBlur) TurnOnNote("Needs Depth Blur or Ambient Occlusion", blur, "Turn on Depth Blur", IconId::Aperture, "Depth Blur turned on");
        // The reflection reads the scene depth, which the game's own (multisampled) Edge Smoothing does not give
        if (on) GameEdgeSmoothingNote("Water reflections");
        if (on) {
            float v = NightLighting::ShoreReflection();
            ApexUi::SliderOptions o; // (a multiplier: the tick shows where 100%, the default, sits on the track)
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How strongly ponds mirror their shore";
            o.defaultValue = kShoreDefault;
            if (ApexUi::Slider("Reflection brightness", &v, 0.05f, 3.0f, o)) {
                NightLighting::SetShoreReflection(v);
                g_lastShore = v;
            }
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// World > Water & Snow: Lamp Glow, Water Reflections and Snow, all drawn by Night Lights. A page of its own with no switch
// for the whole page (Water Reflections has its own); while Night Lights is off, one note under the title turns it on
// (a dependency on another page) and the cards stay readable, greyed. Its last line opens Atmosphere › Water (the water's
// color and waves)
void WaterSnowContent() {
    ApexPatch* ntr = Find(kNightLighting);
    if (!ntr) return;
    const bool lightsOn = ntr->IsEnabled() || ApexUi::FilterActive();
    if (!lightsOn) {
        if (!ntr->IsCompatibleWithCurrentVersion()) NotAvailableNote(ntr);
        else TurnOnNote("Lamp glow, Water reflections and Snow need Lighting", ntr, "Turn on Lighting", IconId::MoonStar, "Lighting turned on");
        ApexUi::Gap(ApexUi::kSpace1);
    }
    ImGui::BeginDisabled(!lightsOn);
    NightLighting::DrawWaterCard();
    WaterReflectionsCard(true);
    NightLighting::DrawSnowCard(); // (cards keep their own distance: no extra gap before this one)
    ImGui::EndDisabled();
}

// World > Atmosphere: a hub (the page switch, the hold eye and ⋯ on the title line; the Style card; one row per
// part of the world) and a drill-in page per part with a breadcrumb title. The switch is the only off (Apex writes nothing
// to the sky then); Game is a style that writes nothing either. The Night page holds Night Lights' Moonlight and Night
// color: never greyed by this page's switch.

struct SkyPart {
    SkyPage page;
    IconId icon;
    const char* name;
    const char* line;     // the hub row's line
    const char* sentence; // the page's sentence under its title
    SkyPage parent;
    void (*draw)();
};
void SkyNightContent();
void SkyWaterContent();
void ShadowsContent();
std::string ShadowsChanges(int group);
const SkyPart kSkyParts[] = {
    {SkyPage::Overall, IconId::SlidersHorizontal, "Overall look", "Brightness, color and glow of all light",
     "Brightness, color and glow of all light; the same at every hour and in every weather", SkyPage::Hub, SkyLight::DrawOverallPage},
    {SkyPage::Sun, IconId::Sun, "Sun", "Sunlight, shaded side, the sun and day hours",
     "Sunlight, the shaded side and the sun itself; you see them from dawn to dusk",
     SkyPage::Hub, SkyLight::DrawSunPage},
    {SkyPage::SkyClouds, IconId::Cloud, "Sky & clouds", "Sky color, clouds and wind",
     "The sky above you and the clouds crossing it, at every hour and in every weather", SkyPage::Hub, SkyLight::DrawSkyCloudsPage},
    {SkyPage::Weather, IconId::CloudRain, "Weather", nullptr, // (its line: SkyLight::WeatherSummary; only with Seasons)
     "How often each weather comes, and how long it stays", SkyPage::Hub, SkyLight::DrawWeatherPage},
    {SkyPage::Fog, IconId::CloudFog, "Fog", "Fog and haze in the distance",
     "Fog and haze soften the distance; how much depends on the hour and the weather", SkyPage::Hub, SkyLight::DrawFogPage},
    {SkyPage::Water, IconId::Waves, "Water", "Color and waves of the sea and lakes",
     "The sea, lakes and ponds; their color shows by day, their waves all the time", SkyPage::Hub, SkyWaterContent},
    {SkyPage::Night, IconId::Moon, "Night", "How dark it gets, moon and stars", "How dark nights get, the moon and the stars; you see them from dusk to dawn",
     SkyPage::Hub, SkyNightContent},
    {SkyPage::Lamps, IconId::Lamp, "Lamps", "Street lamps and lamps on lots",
     "Lot lamps and street lamps; you see them most after dark", SkyPage::Hub, SkyLight::DrawLampsPage},
    {SkyPage::Shadows, IconId::SunDim, "Shadows", "Reach, length, softness and darkness", "The sun's and moon's shadows; they are the same in every style",
     SkyPage::Hub, ShadowsContent},
    // (its parent is the page that opened it: SkyParent)
    {SkyPage::Hours, IconId::Clock, "Hour & weather studio", "Change any color at any hour", "Pick a part, then click an hour on the graph.", SkyPage::Hub,
     SkyLight::DrawHoursPage},
};
const SkyPart* FindSkyPart(int page) {
    for (const SkyPart& p : kSkyParts)
        if (SkyAt(p.page) == page) return &p;
    return nullptr;
}
// The page above this one (the back arrow, Esc, Backspace and the mouse's back button)
int SkyParent(int page) {
    if (page == SkyAt(SkyPage::Hours)) return SkyAt(SkyLight::HoursFrom());
    const SkyPart* p = FindSkyPart(page);
    return SkyAt(p ? p->parent : SkyPage::Hub);
}

// Night's last card, Night Lights' Moonlight and Night color: usable whatever Atmosphere's switch says
void SkyMoonCard() {
    ApexPatch* ntr = Find(kNightLighting);
    if (!ntr) return;
    ImGui::PushID("SkyNights");
    if (ApexUi::BeginCard("##Moon")) {
        const bool lit = ntr->IsEnabled(), on = lit || ApexUi::FilterActive();
        ApexUi::CardStatusHeader(IconId::MoonStar, "Moonlight and night color",
                                 I18n::Tr(lit ? "The same in every style" : "Lighting \xC2\xB7 off"), VioletTheme::kTextMuted, false,
                                 nullptr, nullptr, IconId::None, ApexUi::ButtonKind::Secondary, false);
        if (!ApexUi::FilterActive()) ApexUi::CardDivider();
        if (!on) {
            if (!ntr->IsCompatibleWithCurrentVersion()) NotAvailableNote(ntr);
            else TurnOnNote("Moonlight and Night color need Lighting", ntr, "Turn on", IconId::Power, "Lighting turned on");
        }
        ImGui::BeginDisabled(!on);
        NightLighting::DrawMoonRows([] {
            Go(PageLighting, &g_lightingTab, LightingInside);
            ApexUi::FocusRow("Follow Night color");
        });
        ImGui::EndDisabled();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}
// Water's note opens Water & Snow (the reflections and their brightness)
void SkyWaterContent() {
    SkyLight::DrawWaterPage();
}
// A drill-in page's line while Atmosphere is off (Night: above its own rows; the Night Lights card at the end stays live)
void SkyOffNote() {
    TurnOnNote("Atmosphere is off, so these rows change nothing yet", Find(SkyLight::kName), "Turn on", IconId::Power, "Atmosphere turned on");
}
void SkyNightContent() {
    const ApexPatch* p = Find(SkyLight::kName);
    SkyLight::DrawNightPage(p && !p->IsEnabled() && !ApexUi::FilterActive(), SkyMoonCard, SkyOffNote);
}

// One part's page (also its search results): greyed while the page is off, but Night's Night Lights rows and Shadows
// (their own switches)
void SkyPartContent(int page) {
    ApexPatch* p = Find(SkyLight::kName);
    const SkyPart* part = FindSkyPart(page);
    if (!p || !part) return;
    // every slider's style (or default) value as a quiet tick, snapped to, and the changed rows' "↺ Style"
    const ApexUi::MarkDefaultsScope ticks(part->page == SkyPage::Shadows ? "Default" : "Style");
    if (part->page == SkyPage::Shadows) {
        part->draw();
        return;
    }
    ImGui::BeginDisabled(!p->IsEnabled() && !ApexUi::FilterActive() && part->page != SkyPage::Night);
    part->draw();
    ImGui::EndDisabled();
}

// Up to three row names, translated and joined in sentence case ("Reach, shadow length"): a hub row's "Changed · <what>"
std::string SkyChangedList(const std::vector<const char*>& rows) {
    std::string s;
    for (size_t i = 0; i < rows.size() && i < 3; i++) s += i ? ", " + SkyLight::LowerInList(I18n::Tr(rows[i])) : std::string(I18n::Tr(rows[i]));
    return s;
}
// Sun Shadows' rows changed from their defaults, translated ("Reach, Shadow length"; "" when none); group: only that
// card's rows (SunShadows::DrawGroup), -1 every row
std::string ShadowsChanges(int group = -1) {
    struct Row { const char* key; const char* label; int group; };
    static constexpr Row kRows[] = {
        {"reach", "Reach", 0}, {"shadowLength", "Shadow length", 1}, {"mapSize", "Detail", 0}, {"softness", "Softness", 0}, {"darkness", "Shadow darkness", 1},
        {"nightDarkness", "Moon shadow darkness", 1}, {"hairShadows", "Hair shadows", 2}, {"followMoon", "Follow the moon", 1},
        {"mapViewTrees", "Tree shadows in map view", 2}, {"treeCasters", "Tree shadows on plants", 2}, {"bushCasters", "Bush shadows", 2},
        {"treeReceive", "Shadows on trees", 2}};
    const ApexPatch* p = Find(SunShadows::kName);
    if (!p) return {};
    toml::table now, def;
    p->SaveToToml(now);
    p->DefaultsToToml(def);
    std::vector<const char*> rows;
    for (const Row& row : kRows)
        if ((group < 0 || row.group == group) && now[row.key] != def[row.key]) rows.push_back(row.label);
    return SkyChangedList(rows);
}
// Color's rows changed from their defaults while Color is on, in the groups that are on, translated ("" when none)
std::string ColorChanges() {
    struct Row { const char* key; const char* label; int tab; };
    static constexpr Row kRows[] = {
        {"exposure", "Brightness", Picture::TabBasic}, {"contrast", "Contrast", Picture::TabBasic}, {"saturation", "Saturation", Picture::TabBasic},
        {"temperature", "Temperature", Picture::TabBasic}, {"sharpen", "Sharpness", Picture::TabBasic}, {"midtones", "Midtones", Picture::TabTones},
        {"shadows", "Shadows", Picture::TabTones}, {"highlights", "Highlights", Picture::TabTones}, {"blacks", "Blacks", Picture::TabTones},
        {"tint", "Tint", Picture::TabColor}, {"vibrance", "Vibrance", Picture::TabColor}, {"shadow_tint", "Film tones", Picture::TabColor},
        {"highlight_tint", "Film tones", Picture::TabColor}, {"mixer", "Color mixer", Picture::TabColor}, {"clarity", "Clarity", Picture::TabDetail},
        {"vignette", "Vignette", Picture::TabDetail}, {"filters", "Filters", Picture::TabFilters}};
    const PictureParams q = Picture::Get().GetParams();
    if (!q.enabled) return {};
    toml::table now, def;
    Picture::ParamsToToml(q, now);
    Picture::ParamsToToml(PictureParams{}, def);
    const toml::table *a = now["picture"].as_table(), *b = def["picture"].as_table();
    if (!a || !b) return {};
    std::vector<const char*> rows;
    for (const Row& r : kRows) {
        if (!q.Group(r.tab) || (!rows.empty() && !std::strcmp(rows.back(), r.label))) continue;
        if ((*a)[r.key] != (*b)[r.key]) rows.push_back(r.label);
    }
    return SkyChangedList(rows);
}

// The hub: the Style card, then two cards: the style's pages (their line reads "Changed · <what>" while that page has
// changes; greyed while the page is off), and the Hour & weather studio with what is the same in every style (Shadows,
// and Color while it changes the look), live while the page is off
void SkyHubContent() {
    ApexPatch* p = Find(SkyLight::kName);
    if (!p) return;
    // (the search results have no page header: there the Atmosphere switch is its own row, first)
    if (ApexUi::FilterActive()) FeatureCardWith(SkyLight::kName, IconId::CloudSun, "Atmosphere", kSkySubtitle, [](ApexPatch*) {}, false);
    const bool off = !p->IsEnabled() && !ApexUi::FilterActive();
    ImGui::BeginDisabled(off);
    SkyLight::DrawStyleCard();
    ImGui::EndDisabled();
    SkyLight::DrawStyleDialogs();
    if (ApexUi::FilterActive() || g_placesShown) return; // (the places column lists its pages, a dot on the changed ones)
    const auto part = [&](const SkyPart& at, const std::string& changed, const char* line, const char* tip) {
        const char* name = at.page == SkyPage::Hours && !SkyLight::SeasonsInstalled() ? "Hour studio" : at.name;
        const bool own = at.page == SkyPage::Shadows; // (its own feature: never greyed with Atmosphere off)
        if (off && !own) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ImGui::GetStyle().DisabledAlpha);
        if (ApexUi::NavRow(name, at.icon, name, line, changed.c_str(), true, nullptr, tip, at.page != SkyPage::Hours)) {
            if (at.page == SkyPage::Hours) SkyLight::OpenStudio(SkyLight::Page::Hub, 7);
            else g_skyPage = SkyAt(at.page);
        }
        if (off && !own) ImGui::PopStyleVar();
    };
    std::vector<std::pair<const SkyPart*, std::string>> parts;
    for (const SkyPart& at : kSkyParts) {
        if (at.page == SkyPage::Shadows) continue; // (a section of its own)
        if (at.page == SkyPage::Weather && !SkyLight::SeasonsInstalled()) continue; // (the game's one weather has nothing to set)
        parts.push_back({&at, at.page == SkyPage::Hours ? (SkyLight::StudioChangedParts() > 0 ? "*" : "") : SkyLight::PageChanges(at.page)});
    }
    ApexUi::GalleryHeading(IconId::SlidersHorizontal, "Adjust it");
    ImGui::PushID("SkyParts");
    if (ApexUi::BeginCard("##Card")) {
        for (const auto& [at, changed] : parts) {
            const int n = at->page == SkyPage::Hours ? SkyLight::StudioChangedParts() : 0;
            const std::string line = at->page == SkyPage::Weather && !at->line ? SkyLight::WeatherSummary()
                                     : n == 1                                  ? std::string(I18n::Tr("1 part changes at certain hours"))
                                     : n > 1                                   ? I18n::Trf("{} parts change at certain hours", n)
                                                                               : std::string(at->line ? at->line : "");
            part(*at, changed, line.c_str(), "Changed from the style");
        }
        if (const std::string colorChanged = ColorChanges(); !colorChanged.empty() &&
            ApexUi::NavRow("Color", IconId::Palette, "Color", "How the game's picture looks", colorChanged.c_str(), true, nullptr, "Changed from its default"))
            Go(PageColor);
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// World > Shadows: the switch and Put back in the page's header, then its cards
void ShadowsPage() {
    ApexPatch* sun = Find(SunShadows::kName);
    constexpr const char* kSubtitle = "The sun's and moon's shadows; the same in every style";
    if (!sun) {
        ApexUi::PageTitle("Shadows", kSubtitle);
        return;
    }
    bool on = sun->IsEnabled(), menu = false;
    char chipBuf[24];
    ApexUi::HeaderExtra extra;
    extra.iconOff = extra.iconOn = IconId::Ellipsis;
    extra.value = &menu;
    extra.tooltip = "More options";
    if (ApexUi::PageHeader("Shadows", kSubtitle, &on, Switchable(sun), Description(sun), &extra, on ? CostChip(sun->GpuCostMs(), chipBuf) : nullptr, "Off \xC2\xB7 the game's own shadows")) SetPatch(sun, on);
    if (extra.clicked) ImGui::OpenPopup("ShadowsMenu");
    {
        const ApexUi::ControlSizeScope compact(ApexUi::ControlSize::Compact);
        if (ApexUi::BeginActionMenu("ShadowsMenu", I18n::Tr("Shadows"))) {
            if (ApexUi::ActionMenuItem(I18n::Trf("Put back {}", I18n::Tr("Shadows")).c_str(), IconId::Undo2, on && !ShadowsChanges(-1).empty())) {
                SunShadows::PutBack();
                ApexUi::ReportChange("Shadows put back to their defaults", "SkyPutBack");
                ImGui::CloseCurrentPopup();
            }
            ApexUi::EndActionMenu();
        }
    }
    StateNotes(sun);
    ShadowsContent();
}

void SkyLightPage() {
    const ApexUi::PageMotionScope motion; // (a switch between its pages below starts it: the new page slides and fades in)
    ApexPatch* p = Find(SkyLight::kName);
    // a page's own link or row (Weather)
    if (SkyPage want; SkyLight::TakePageRequest(want)) g_skyPage = SkyAt(want);
    if (g_skyPage != SkyAt(SkyPage::Shadows)) SkyLight::HistoryKeys(); // Ctrl+Z / Ctrl+Y: the style's changes
    if (!FindSkyPart(g_skyPage)) g_skyPage = SkyAt(SkyPage::Hub);
    // a page opens at its top going down and where it was going back up (from another menu page: the hub where it was).
    // The keyboard focus follows: the back button going down, the row the page was opened from going up
    constexpr int kCount = SkyAt(SkyPage::Count);
    static int shown = -1, lastFrame = -10;
    static float scroll[kCount] = {};
    static ImGuiID openedFrom[kCount] = {}; // the row (and its window) each page was opened from
    static ImGuiWindow* openedIn[kCount] = {};
    bool focusBack = false;
    if (ImGui::GetFrameCount() - lastFrame > 1) shown = -1; // another page drew the shared scroll last frame
    lastFrame = ImGui::GetFrameCount();
    if (shown >= 0) scroll[shown] = ImGui::GetScrollY(); // (every frame: a sidebar click leaves with no frame to save on)
    if (shown != g_skyPage) {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (shown >= 0 && g.OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true); // (a page's menu or dialog stays with it)
        int child = shown; // going up: the page under g_skyPage on the way from `shown`
        while (child >= 0 && child != SkyAt(SkyPage::Hub) && SkyParent(child) != g_skyPage) child = SkyParent(child);
        const bool up = child >= 0 && child != SkyAt(SkyPage::Hub);
        if (shown >= 0 && !ApexUi::FilterActive()) ApexUi::StartPageMotion(up ? -1 : 1); // (back: from the left)
        if (up || shown < 0) {
            if (!ApexUi::FocusPending()) ImGui::SetScrollY(g_skyPage == SkyAt(SkyPage::Hub) || up ? scroll[g_skyPage] : 0.0f);
            if (up && g.NavCursorVisible && openedFrom[child] && openedIn[child]) ImGui::SetFocusID(openedFrom[child], openedIn[child]);
            // back on the hub: the row it came from lights up for a moment (the studio's row reads "Hour studio" without Seasons)
            if (up && g_skyPage == SkyAt(SkyPage::Hub) && !ApexUi::FilterActive())
                ApexUi::FocusRow(child == SkyAt(SkyPage::Hours) && !SkyLight::SeasonsInstalled() ? "Hour studio" : FindSkyPart(child)->name, true);
        } else {
            ImGui::SetScrollY(0.0f);
            // a link from another branch (Fog's Night haze → Night) is not on the page Back returns to
            const bool fromParent = SkyParent(g_skyPage) == shown;
            openedFrom[g_skyPage] = fromParent ? g.NavId : 0, openedIn[g_skyPage] = fromParent ? g.NavWindow : nullptr;
            focusBack = g.NavCursorVisible;
        }
        shown = g_skyPage;
    }
    ApexUi::HeaderExtra extra;
    extra.holdIcon = IconId::Eye;
    extra.holdTooltip = "Hold to see the game's own sky";
    extra.holdEnabled = p && p->IsEnabled() && !SkyLight::GameUnchanged();
    if (g_skyPage == SkyAt(SkyPage::Hub)) {
        if (p) {
            bool on = p->IsEnabled();
            char chipBuf[24];
            const char* chip = on ? CostChip(p->GpuCostMs(), chipBuf) : nullptr;
            extra.titleBadge = "Beta";
            if (ApexUi::PageHeader("Atmosphere", kSkySubtitle, &on, Switchable(p), Description(p), &extra, chip, "Off \xC2\xB7 your changes are kept")) SetPatch(p, on);
            SkyLight::HoldGameSky(extra.held);
            StateNotes(p);
            if (p->IsEnabled()) SkyLight::DrawPageState(SkyPage::Hub); // (no world loaded: the line saying changes are kept)
            SkyLight::DrawPageNotes();
        } else ApexUi::PageTitle("Atmosphere", kSkySubtitle);
        SkyHubContent();
        return;
    }
    if (g_skyPage == SkyAt(SkyPage::Shadows)) { // a page of World's own (drawn here for its scroll and its links)
        ShadowsPage();
        return;
    }
    // a drill-in page: "Atmosphere › <parent> › <page>", the eye on the right, the page's sentence under it
    const SkyPart& part = *FindSkyPart(g_skyPage);
    std::string names[3];
    int chain[3], count = 0;
    for (int at = SkyParent(g_skyPage); count < 3; at = SkyParent(at)) {
        chain[count++] = at;
        if (at == SkyAt(SkyPage::Hub)) break;
    }
    const char* parents[3];
    for (int i = 0; i < count; i++) { // root first
        const int at = chain[count - 1 - i];
        names[i] = I18n::Tr(at == SkyAt(SkyPage::Hub) ? "Atmosphere" : FindSkyPart(at)->name);
        parents[i] = names[i].c_str();
    }
    // (without Seasons the game has one weather: the Hour studio)
    const std::string title = I18n::Tr(part.page == SkyPage::Hours && !SkyLight::SeasonsInstalled() ? "Hour studio" : part.name);
    // (Lamps has no eye: holding it never touched the lamps)
    if (part.page == SkyPage::Lamps) extra.holdIcon = IconId::None;
    // the ⋯ beside the eye, on every page (never an icon that comes and goes): the studio's own menu, else Put back
    // <page> (greyed while nothing changed) and, on pages with hourly parts, the studio
    bool menu = false;
    extra.iconOff = extra.iconOn = IconId::Ellipsis;
    extra.value = &menu;
    extra.tooltip = "More options";
    if (focusBack) ImGui::SetKeyboardFocusHere(); // (the back button is the header's first item)
    const int level = ApexUi::BreadcrumbHeader(parents, g_placesShown ? 0 : count, title.c_str(), I18n::Tr(part.sentence), p ? &extra : nullptr);
    if (p) SkyLight::HoldGameSky(extra.held);
    if (extra.clicked) {
        if (part.page == SkyPage::Hours) SkyLight::OpenHoursMenu();
        else ImGui::OpenPopup("SkyPageMenu");
    }
    {
        const bool live = p && p->IsEnabled(), changed = p && SkyLight::PageChanged(part.page);
        const ApexUi::ControlSizeScope compact(ApexUi::ControlSize::Compact);
        if (ApexUi::BeginActionMenu("SkyPageMenu", title.c_str())) {
            const std::string putBack = I18n::Trf("Put back {}", I18n::Tr(part.name));
            if (ApexUi::ActionMenuItem(putBack.c_str(), IconId::Undo2, changed && live)) {
                SkyLight::PutBackPage(part.page, I18n::Tr(part.name));
                ImGui::CloseCurrentPopup();
            }
            if (SkyLight::PageHasStudio(part.page) && ApexUi::ActionMenuItem("Adjust by hour in the studio", IconId::Clock)) { // (off too: the studio has its Turn on)
                SkyLight::OpenStudioFor(part.page);
                ImGui::CloseCurrentPopup();
            }
            ApexUi::EndActionMenu();
        }
    }
    if (level >= 0) {
        g_skyPage = chain[count - 1 - level];
        return;
    }
    if (p) {
        StateNotes(p);
        // one state line: off (Night draws it above its own rows), else no world or the time of day, else (Overall look)
        // Color while it is off its defaults: it changes brightness and color on top of this page
        if (!p->IsEnabled()) {
            if (part.page != SkyPage::Night) SkyOffNote();
        } else if (!SkyLight::DrawPageState(part.page) && part.page == SkyPage::Overall && !ApexUi::FilterActive() && !ColorChanges().empty() &&
                   ApexUi::NoteAction(IconId::Palette, "The Color page is also changing brightness and color", "Open##ColorNote", IconId::ArrowRight))
            Go(PageColor);
    }
    SkyPartContent(g_skyPage);
}

void WaterSnowPage() {
    ApexUi::PageTitle("Water & Snow", "Pond lighting, water reflections and sidewalk snow");
    WaterSnowContent();
}

// ---- Image > Color ----

// Color's header (the page title line; in the search results its switch row): the switch ([qol.picture] enabled, saved
// at once), the GPU cost chip, hold to compare (the original picture while held; never saved) and before / after (the
// left half without Color; never saved). Its warnings sit right under the title.
void ColorHeader() {
    PictureParams p = Picture::Get().GetParams();
    bool on = p.enabled, compare = p.compare;
    ApexUi::HeaderExtra extra;
    extra.iconOff = IconId::Columns2;
    extra.iconOn = IconId::Columns2;
    extra.value = &compare;
    extra.enabled = p.enabled;
    extra.tooltip = "Before and after: the left half of the screen without Color, the right half with it (not saved)";
    extra.holdIcon = IconId::Eye;
    extra.holdTooltip = "Hold to compare: the game without Color while you hold it";
    char chipBuf[24];
    const char* chip = p.enabled ? CostChip(Picture::Get().GpuMs(), chipBuf) : nullptr;
    const bool switched = ApexUi::PageHeader("Color", "How the game's picture looks", &on, true, kPictureDescription, &extra, chip);
    if (extra.held) g_holdCompare = true;
    if (switched || extra.clicked) {
        p.enabled = on;
        p.compare = compare;
        Picture::Get().SetParams(p, switched);
    }
    if (ApexUi::FilterActive()) return;
    // On but not being applied (and why): also written to the log
    const std::string problem = Picture::Get().Problem(true);
    if (!problem.empty()) ApexUi::IconNote(IconId::TriangleAlert, problem.c_str(), VioletTheme::kWarning);
    else if (Picture::Get().MenusTinted())
        ApexUi::IconNote(IconId::Info, "Color also tints the game's menus here, because the game draws its picture in a way Apex can't split; "
                                       "turning off the game's own Edge Smoothing (Options \xE2\x80\xBA Graphics) usually fixes it");
}

void PictureRows(int tab) {
    ImGui::PushID("PictureRows");
    if (ApexUi::BeginCard("##Card")) Picture::Get().RenderUI(tab); // greyed out while Picture is off
    ApexUi::EndCard();
    ImGui::PopID();
}

// The Banding Fix card's picture: a dark ramp as the game rounds it to 8 bits (stepped) over the same ramp as it leaves
// now. Steps are exaggerated (10 across) to be seen at menu size. The grain is the Banding Fix's own law per cell (R2
// pattern, triangular, Strength x one step); without the High-precision scene every blended pass rounds again, shown as
// one extra half-step rounding before the grain. Drawn with the draw list; nothing in the search results.
void BandingPreview(bool on, float strength, bool highPrecision) {
    if (ApexUi::FilterActive()) return;
    constexpr float kSteps = 10.0f;
    const float u = ApexUi::Unit();
    const bool grain = on && strength > 0.001f;
    const char* caption = I18n::Tr(!on ? "Off: lamp light shows color steps"
                                   : !grain ? "Strength is 0%: the color steps stay"
                                   : highPrecision ? "Drawn in 16-bit and rounded once: the smoothest light"
                                                   : "A fixed, fine grain blends the color steps into a smooth fade");
    const char* labels[2] = {I18n::Tr("Before"), I18n::Tr("After")};
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    const float fontH = ImGui::GetFontSize();
    const float pad = ApexUi::kSpace3 * u, barH = 16.0f * u, gap = ApexUi::kSpace2 * u, rounding = 8.0f * u;
    const float labelW = std::max(ImGui::CalcTextSize(labels[0]).x, ImGui::CalcTextSize(labels[1]).x);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, textW = std::max(w - 2.0f * pad, 1.0f);
    const float captionH = ImGui::CalcTextSize(caption, nullptr, false, textW).y;
    const float h = pad + 2.0f * barH + gap + ApexUi::kSpace3 * u + captionH + pad;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(Col(VioletTheme::kWindowBg)), rounding);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)), rounding);
    const ImVec4 dark = Col(VioletTheme::kWindowBg), light = Col(VioletTheme::kAccent);
    const auto shade = [&](float level) {
        const float t = std::clamp(level / kSteps, 0.0f, 1.0f);
        return ImGui::GetColorU32(ImVec4(dark.x + (light.x - dark.x) * t, dark.y + (light.y - dark.y) * t, dark.z + (light.z - dark.z) * t, 1.0f));
    };
    const float barX = p.x + pad + labelW + ApexUi::kSpace3 * u, barW = std::max(p.x + w - pad - barX, 1.0f);
    const float cell = std::max(2.0f, std::floor(3.0f * u));
    for (int row = 0; row < 2; row++) {
        const float y = p.y + pad + static_cast<float>(row) * (barH + gap);
        dl->AddText(ImVec2(p.x + pad, y + (barH - fontH) * 0.5f), ImGui::GetColorU32(Col(row ? VioletTheme::kText : VioletTheme::kTextMuted)), labels[row]);
        dl->PushClipRect(ImVec2(barX, y), ImVec2(barX + barW, y + barH), true);
        for (float x = 0.0f; x < barW; x += cell) {
            const float s = (x + cell * 0.5f) / barW * kSteps;
            if (row == 0 || !grain) { // stepped: the level rounded once
                dl->AddRectFilled(ImVec2(barX + x, y), ImVec2(barX + x + cell, y + barH), shade(std::round(s)));
                continue;
            }
            const float base = highPrecision ? s : std::round(s * 2.0f) * 0.5f;
            for (float yy = 0.0f; yy < barH; yy += cell) {
                const float r = std::fmod(x / cell * 0.7548777f + yy / cell * 0.5698403f, 1.0f) * 2.0f - 1.0f;
                const float t = std::copysign(1.0f - std::sqrt(1.0f - std::fabs(r)), r); // triangular, as the shader
                dl->AddRectFilled(ImVec2(barX + x, y + yy), ImVec2(barX + x + cell, y + yy + cell), shade(std::round(base + t * strength)));
            }
        }
        dl->PopClipRect();
        dl->AddRect(ImVec2(barX, y), ImVec2(barX + barW, y + barH), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
    }
    dl->AddText(ImGui::GetFont(), fontH, ImVec2(p.x + pad, p.y + h - pad - captionH), ImGui::GetColorU32(Col(VioletTheme::kTextMuted)), caption, nullptr, textW);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(w, h));
}

// The High-precision scene (scene_target.cpp), saved with the Banding Fix: its switch, then its status (a pill: Active,
// Starting, Unavailable or Off, with the video memory or the reason under "Status") and, in the development build, its
// resolves under Live counters
// The switch carries its live state (the former Status row): a chip after the label, and the state in its description
void HighPrecisionSceneRows(ApexPatch* p) {
    static constexpr const char* kDescription = "Smoother light and sky from 16-bit color; uses more video memory";
    if (ApexUi::FilterActive()) {
        if (ApexUi::SwitchRow("High-precision scene", SceneTarget::Setting(), kDescription, true)) p->NotifySettingChanged();
        return;
    }
    using S = SceneTarget::State;
    const S state = SceneTarget::CurrentState();
    const bool active = state == S::Active;
    const char* pill = active ? "Active" : state == S::Off ? "Off" : state == S::Waiting ? "Starting" : "Unavailable";
    // (on: the memory it takes is in the badge, "Active · 63 MB")
    const std::string badge = active ? std::format("{} \xC2\xB7 {} MB", I18n::Tr(pill), SceneTarget::VideoMemoryMB()) : std::string(pill);
    if (state != S::Off) ApexUi::SetNextRowBadge(badge.c_str(), nullptr, active ? VioletTheme::kSuccess : state == S::Waiting ? VioletTheme::kTextMuted : VioletTheme::kWarning);
    if (ApexUi::SwitchRow("High-precision scene", SceneTarget::Setting(), kDescription, true)) p->NotifySettingChanged();
    if (!active && state != S::Off && state != S::Waiting)
        ApexUi::IconNote(IconId::TriangleAlert, state == S::Multisample ? "Unavailable while the game's own Edge Smoothing is on"
                                                : state == S::BackBufferFormat ? "Unavailable with the game's screen format"
                                                : state == S::NoMemory ? "Unavailable: not enough video memory"
                                                                       : "Unavailable on this graphics card", VioletTheme::kWarning);
    if (!kPublicBuild && ApexUi::BeginAdvanced("LiveCounters", "Live counters")) {
        const SceneTarget::Stats s = SceneTarget::ReadStats();
        ImGui::TextDisabled("Resolves: boundary %u, back-buffer copy %u, EndScene %u, Present %u; %.3f ms CPU each", s.atBoundary, s.atCopy, s.atEndScene,
                            s.atPresent, s.resolveMs);
        ApexUi::EndAdvanced();
    }
}

// Image > Banding Fix: the Banding Fix card (scene_dither.cpp): the picture of what it does (also while off), then Grain
// (Strength) and Precision (the High-precision scene) while it is on
void BandingTabContent() {
    FeatureBodyWith("SceneDither", IconId::Blend, "Banding Fix", "Fine grain and 16-bit color against color steps", [](ApexPatch* p) {
        BandingPreview(p->IsEnabled(), SceneDither::Strength(), SceneTarget::CurrentState() == SceneTarget::State::Active);
        ApexUi::OpenIconColumn(); // (the picture keeps the whole width)
        ApexUi::CardGroup("Grain");
        p->RenderCustomUI();
        ApexUi::CardGroup("Precision");
        HighPrecisionSceneRows(p);
    });
}

// Image > Banding Fix (its own page; not part of the built-in profiles)
void BandingPage() {
    FeaturePageHeader("SceneDither", "Banding Fix", "Smooth light and gradients, with no color steps");
    BandingTabContent();
}

const char* const kColorGroupNames[]={"Basic","Tones","Color","Detail","Filters"};
const char* const kColorGroupDescriptions[]={"Brightness, contrast, saturation, temperature and sharpness",
    "Midtones, shadows, highlights and blacks","Tint, vibrance, film tones and color mixer",
    "Clarity and darker corners","Film looks, light, camera and retro effects"};
const IconId kColorGroupIcons[]={IconId::SunMedium,IconId::Contrast,IconId::Palette,IconId::Gem,IconId::Library};
// The group's switch in its card header; Basic, Tones, Color and Detail draw their rows in the same card (they were two
// cards, one holding only the switch). While Color is off, a note turns it on in place.
void ColorGroupHeader(int tab) {
    auto p=Picture::Get().GetParams();
    bool on=p.enabled && p.Group(tab);
    ImGui::PushID(tab);
    if(ApexUi::BeginCard("##ColorGroup")) {
        if(ApexUi::CardHeader(kColorGroupIcons[tab],kColorGroupNames[tab],kColorGroupDescriptions[tab],nullptr,&on)) {
            p.Group(tab)=on; if(on) p.enabled=true; // (turning a part on turns Color on)
            Picture::Get().SetParams(p,true);
        }
        if(tab!=Picture::TabFilters) {ApexUi::CardDivider();Picture::Get().RenderUI(tab);} // greyed out while Color is off
    }
    ApexUi::EndCard();ImGui::PopID();
}
void ColorOverview() {
    if(ApexUi::FilterActive()) ColorHeader(); // (the page header is not drawn in the search results)
    auto p=Picture::Get().GetParams();bool changed=false;
    if(ApexUi::BeginCard("##ColorOverview")) {
        for(int tab=0;tab<Picture::TabOverview;++tab) {
            bool on=p.enabled && p.Group(tab),clicked=false;
            if(ApexUi::OverviewRow(kColorGroupNames[tab],kColorGroupIcons[tab],kColorGroupNames[tab],kColorGroupDescriptions[tab],
                nullptr,&on,p.enabled,nullptr,&clicked)) {p.Group(tab)=on;changed=true;}
            if(clicked) g_colorTab=tab;
        }
        bool on=p.enabled && p.lut,clicked=false;
        if(ApexUi::OverviewRow("LUTs",IconId::Droplet,"LUTs","Applies a color treatment defined in a file",nullptr,&on,p.enabled,nullptr,&clicked)) {p.lut=on;changed=true;}
        if(clicked) g_colorTab=Picture::TabLuts;
    }
    ApexUi::EndCard();if(changed) Picture::Get().SetParams(p,true);
}
// Adjust is one page: its four groups under each other, a card each with its own switch. A stop or a search result that
// names a group (g_colorTab) scrolls to it.
void ColorPage() {
    ColorHeader();
    static const char* const kTabs[] = {"Adjust", "Filters", "LUTs"};
    const int asked = g_colorTab;
    int selected = g_colorTab == Picture::TabFilters ? 1 : g_colorTab == Picture::TabLuts ? 2 : 0;
    if (!g_placesShown) ApexUi::TabBar("##ColorTabs", &selected, kTabs, IM_COUNTOF(kTabs));
    g_colorTab = selected == 1 ? Picture::TabFilters : selected == 2 ? Picture::TabLuts : Picture::TabBasic;
    // (Filters: its card with the group switch and the filters on is drawn by RenderFiltersUI)
    if (selected) { Picture::Get().RenderFiltersUI(selected == 2); return; }
    static int scrollTo = -1, frames = 0; // (two frames: the cards above are measured on the first)
    if (asked > Picture::TabBasic && asked < Picture::TabFilters) scrollTo = asked, frames = 2;
    for (int tab = Picture::TabBasic; tab < Picture::TabFilters; tab++) {
        if (tab == scrollTo) ImGui::SetScrollHereY(0.0f);
        ColorGroupHeader(tab);
    }
    if (scrollTo >= 0 && --frames <= 0) scrollTo = -1;
}

// ---- Image > Shaders ----

bool LookTwin(const std::string& technique, Looks::Twin& out, bool act); // below

// A LUT on too: both change color; an amber row of the look card, before its Advanced, with its one action
void LookLutRow() {
    PictureParams pp = Picture::Get().GetParams();
    if (!pp.enabled || !pp.lut || pp.lutFile.empty() || ApexUi::FilterActive()) return;
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    const char* off = I18n::Tr("Turn off the LUT");
    ApexUi::SetNextRowWarning();
    if (ApexUi::BeginControlRow("A LUT is on too", "Both change color, so the picture may look too strong", ApexUi::ButtonWidth(off, false))) {
        if (ApexUi::TextButton(off)) {
            pp.lut = false;
            Picture::Get().SetParams(pp, true);
            ApexUi::ReportChange("LUT turned off");
        }
        ApexUi::EndControlRow();
    }
}

// Tab Look: the look card (titled with the look; hold the eye to see the game without it; an amber row while a LUT is
// also on), then the import note and the shaders of the look. The area's switch is beside the page title; in the search
// results the card header is that switch, as "Shaders".
void ShadersLookContent() {
    ApexPatch* patch = Find(Looks::kPatchName);
    if (!patch) return;
    const bool search = ApexUi::FilterActive();
    // While Shaders is off the look and its shaders stay readable, greyed (the page header has the switch and the
    // hold-to-compare eye)
    ImGui::BeginDisabled(!patch->IsEnabled() && !search);
    ImGui::PushID(Looks::kPatchName);
    if (ApexUi::BeginCard("##Card")) {
        bool on = patch->IsEnabled();
        const std::string name = Looks::LookName();
        const std::string status = Looks::StatusLine(nullptr); // (the cost is on the page header)
        if (search) {
            if (ApexUi::CardHeader(IconId::WandSparkles, "Shaders", "ReShade looks and shaders on the game's picture", Description(patch), &on, Switchable(patch)))
                SetPatch(patch, on);
        } else {
            ApexUi::CardHeader(IconId::WandSparkles, name.empty() ? "ReShade look" : name.c_str(), status.c_str(), Description(patch), nullptr, true);
        }
        ApexUi::CardDivider();
        StateNotes(patch);
        Looks::SetCardRows(LookLutRow);
        patch->RenderCustomUI();
    }
    ApexUi::EndCard();
    ImGui::PopID();
    Looks::SetTwinCheck(LookTwin); // a shader doubling an Apex effect: an amber line on its row in the list
    Looks::ShadersCard();
    ImGui::EndDisabled();
}

// Tab Installed: Installed packs, Your shaders and Get more packs (ReShade's packs to download)
void ShadersLibraryContent() { Looks::LibraryCards(); }

// A look's shader that does what an Apex effect also does (MXAO and Apex's Ambient Occlusion): twice the shade or blur and
// twice the cost. Its row in the look's list gets the amber line and the button that turns the Apex effect off
bool LookTwin(const std::string& technique, Looks::Twin& out, bool act) {
    struct Twin { const char* feature; const char* shown; const char* note; std::vector<const char*> words; };
    static const Twin kTwins[] = {
        {"AmbientOcclusion", "Ambient Occlusion", "Apex's Ambient Occlusion is on too: the shade is doubled", {"mxao", "ssao", "ssdo", "hbao", "gtao", "ambientocclusion"}},
        {"DepthBlur", "Depth Blur", "Apex's Depth Blur is on too: the blur is doubled", {"dof", "bokeh", "depthoffield"}},
        {"EdgeSmoothing", "Edge Smoothing", "Apex's Edge Smoothing is on too: edges are smoothed twice", {"smaa", "fxaa"}},
    };
    std::string low = technique;
    for (char& c : low) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    for (const Twin& t : kTwins) {
        if (std::none_of(t.words.begin(), t.words.end(), [&](const char* w) { return low.find(w) != std::string::npos; })) continue;
        ApexPatch* apex = Find(t.feature);
        if (!apex || !apex->IsEnabled()) return false;
        if (act) {
            SetPatch(apex, false);
            ApexUi::ReportChange(I18n::Trf("{} turned off", I18n::Tr(t.shown)).c_str());
            return true;
        }
        out.note = I18n::Tr(t.note);
        out.action = I18n::Tr("Turn off Apex's");
        return true;
    }
    return false;
}

void ShadersPage() {
    Looks::BeginMenuFrame(); // also while Shaders is off (no Present hook then): before any card holds a pack
    ApexPatch* patch = Find(Looks::kPatchName);
    // the feature's switch and cost on the title line, as every feature page
    if (patch) {
        bool on = patch->IsEnabled();
        char chipBuf[24];
        const char* chip = on ? CostChip(patch->GpuCostMs(), chipBuf) : nullptr;
        ApexUi::HeaderExtra extra;
        extra.holdIcon = IconId::Eye;
        extra.holdTooltip = "Hold to see the game without the look";
        extra.enabled = on;
        if (ApexUi::PageHeader("Shaders", "ReShade looks and shaders on the game's picture", &on, Switchable(patch), Description(patch), &extra, chip))
            SetPatch(patch, on);
        if (extra.held) Looks::HoldBypass();
    } else ApexUi::PageTitle("Shaders", "ReShade looks and shaders on the game's picture");
    static const char* const kTabs[] = {"Look", "Installed shaders"};
    if (!g_placesShown) ApexUi::TabBar("##ShadersTabs", &g_shadersTab, kTabs, IM_COUNTOF(kTabs));
    if (g_shadersTab == Looks::kTabInstalled) ShadersLibraryContent();
    else ShadersLookContent();
}

// Depth Blur and Edge Smoothing both need the game's own (multisampled) Edge Smoothing off
void GameEdgeSmoothingNote(const char* forWhat) {
    if (!g_menuGameAaOn) return; // Show the prerequisite only while the conflict actually exists.
    const std::string note = I18n::Trf("For {}, turn off the game's own Edge Smoothing (Options \xE2\x80\xBA Graphics)", I18n::Tr(forWhat));
    ApexUi::IconNote(IconId::Info, note.c_str());
    ApexUi::Gap(ApexUi::kSpace1);
}

// ---- Atmosphere > Shadows ----

// Three cards, as the other Atmosphere pages: Sun shadows with its switch in the header (Reach, Detail, Softness), then
// Sun and moon, and Trees, plants and hair. A card's status says what changed from the defaults ("Changed · …", in the
// accent), else nothing; while off only the first card says so. While off every row stays readable, greyed.
void ShadowsContent() {
    SunShadows::SetMoonlightLink(ShowMoonlight);
    ApexPatch* patch = Find(SunShadows::kName);
    if (!patch) return;
    const bool on = patch->IsEnabled();
    const auto status = [&](int group) { const std::string c = ShadowsChanges(group); return !on || c.empty() ? std::string() : I18n::Trf("Changed \xC2\xB7 {}", c); };
    // (the search results have no page header: there the switch is its own row, first)
    if (ApexUi::FilterActive()) FeatureCardWith(SunShadows::kName, IconId::SunDim, "Shadows", "The sun's and moon's shadows; the same in every style", [](ApexPatch*) {}, false);
    ImGui::BeginDisabled(!on && !ApexUi::FilterActive());
    static constexpr struct { const char* id; IconId icon; const char* title; } kCards[] = {{"##ShadowsReach", IconId::Ruler, "Reach and sharpness"},
        {"##ShadowsSunMoon", IconId::MoonStar, "Sun and moon"}, {"##ShadowsPlants", IconId::Trees, "Trees, plants and hair"}};
    for (int i = 0; i < 3; i++) {
        if (ApexUi::BeginCard(kCards[i].id)) {
            const std::string line = status(i);
            ApexUi::CardStatusHeader(kCards[i].icon, kCards[i].title, line.c_str(), VioletTheme::kAccentText, false,
                                     nullptr, nullptr, IconId::None, ApexUi::ButtonKind::Secondary, false);
            if (!ApexUi::FilterActive()) ApexUi::CardDivider();
            SunShadows::DrawGroup(i);
        }
        ApexUi::EndCard();
    }
    ImGui::EndDisabled();
}

// ---- Image > Ambient Occlusion ----

void AmbientOcclusionContent() {
    GameEdgeSmoothingNote("Ambient Occlusion");
    FeatureBody("AmbientOcclusion", IconId::Contrast, "Ambient Occlusion", "Soft shade under furniture, in corners and around houses");
    SimOcclusion::RenderUI(Find("AmbientOcclusion"));
}

void AmbientOcclusionPage() {
    FeaturePageHeader("AmbientOcclusion", "Ambient Occlusion", "Soft shade where things meet");
    AmbientOcclusionContent();
}

// ---- Image > Depth Blur ----

void DepthBlurContent() {
    GameEdgeSmoothingNote("Depth Blur");
    FeatureBody("DepthBlur", IconId::Aperture, "Depth Blur", "Like a camera focused on what you look at");
}

void DepthBlurPage() {
    FeaturePageHeader("DepthBlur", "Depth Blur", "Softly blurs the distant background");
    DepthBlurContent();
}

// ---- System > Display ----

bool GameAaBlocksEffects() {
    if (!g_menuGameAaOn) return false;
    const auto active = [](const char* name) { auto* p = Find(name); return p && p->IsEnabled(); };
    return active("EdgeSmoothing") || active("DepthBlur") || active("AmbientOcclusion") ||
        (active(kNightLighting) && NightLighting::ShoreReflection() > 0.0f);
}

// The Attention page and its sidebar entry exist only while one of its items applies
bool HasAttentionItems() { return GameAaBlocksEffects() || g_oldStandalone.load(); }

void OldStandaloneItem() {
    if (!g_oldStandalone.load()) return;
    std::string oldModule;
    {
        std::lock_guard<std::mutex> lock(g_detailLock);
        oldModule = g_oldStandaloneModule;
    }
    ImGui::PushID("AttentionOldCopy");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::TriangleAlert, "Two copies of the mod",
                           "An old version under the old name is installed too; only one runs, so it stays idle", nullptr, nullptr);
        ApexUi::CardDivider();
        ApexUi::MutedText(I18n::Trf("With the game closed, delete {} from Game\\Bin and keep ApexRadiance.asi. This notice goes away on the next start.", oldModule).c_str());
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void AntiAliasingContent() {
    GameEdgeSmoothingNote("Edge Smoothing");
    FeatureBody("EdgeSmoothing", IconId::Spline, "Edge Smoothing", "Smooths jagged edges on objects, walls and Sims");
}

void EdgeSmoothingPage() {
    FeaturePageHeader("EdgeSmoothing", "Edge Smoothing", "Clean edges on the world; menus stay sharp");
    AntiAliasingContent();
}

// ---- System > Performance ----

// A feature shown as one switch row inside a card (its description, which ends with the credit, on hover), with its
// "Not available" / error notes under it. True while it is on (or in the search results, where its rows are searched).
bool FeatureSwitchRow(const char* patchName, const char* label, const char* text, bool experimental = false) {
    ApexPatch* patch = Find(patchName);
    if (!patch) return false;
    ImGui::PushID(patchName);
    bool on = patch->IsEnabled();
    ImGui::BeginDisabled(!Switchable(patch));
    if (experimental) ApexUi::SetNextRowBadge("Experimental", "Still being tested: if anything looks wrong or the game crashes, turn it off");
    if (ApexUi::SwitchRow(label, &on, text, patch->IsEnabledByDefault())) SetPatch(patch, on);
    ImGui::EndDisabled();
    if (!ApexUi::FilterActive()) {
        ApexUi::Tooltip(Description(patch));
        if (!patch->IsCompatibleWithCurrentVersion()) NotAvailableNote(patch);
        else if (Loading()) ApexUi::IconNote(IconId::Info, "Starting\xE2\x80\xA6");
        CardError(patch->GetLastError());
    }
    ImGui::PopID();
    return patch->IsEnabled() || ApexUi::FilterActive();
}

// Lamp lighting (first card): how lamp edits reach the lot's light. The mode is Night Lighting's (lampLightingMode)
constexpr const char* kLampLightingDescription =
    "How lot lamps update when you switch, recolor or move one. Classic: the game recalculates the rooms' light after each edit, "
    "with all of Apex's corrections. Instant (GPU): your graphics card draws the lot's lamps and their shadows, indoors and out, "
    "so every floor updates within a frame or two. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx";

void LampLightingCard() {
    ImGui::PushID("PerformanceLampLighting");
    if (ApexUi::BeginCard("##Card")) {
        // (14/10: a header and one row; the GPU time of the last edit is on Developer > Tester)
        ApexUi::CardHeader(IconId::Lamp, "Lamp lighting", "How lot lamps update when you switch, recolor or move one", kLampLightingDescription, nullptr);
        ApexUi::CardDivider();
        constexpr int kInstant = 1;
        const std::string unavailable = NightLighting::InstantUnavailable(); // (English: the note translates it)
        int mode = NightLighting::LampMode();
        static const char* const kModes[] = {"Classic", "Instant (GPU)"};
        // (the search reads the label and description: there it names both modes)
        const char* description = ApexUi::FilterActive() ? "Classic or Instant (GPU): how lot lamps relight after you edit one"
                                  : mode == kInstant     ? "Your graphics card updates lamp light instantly; moving lamps may dip FPS a little"
                                                         : "Easier on the graphics card; light updates once you let go of a lamp";
        // Instant (GPU) is the default (14/10; a saved lampLightingMode keeps its choice). Instant cannot be chosen on a device
        // that cannot run it (it stays selectable back to Classic if it was chosen before, or by default; the note says why)
        ImGui::BeginDisabled(!unavailable.empty() && mode != kInstant);
        if (ApexUi::SegmentedRow("Lamp updates", description, "LampLightingMode", &mode, kModes, 2, nullptr, nullptr, kInstant) &&
            (mode != kInstant || unavailable.empty()))
            NightLighting::SetLampMode(mode);
        ImGui::EndDisabled();
        mode = NightLighting::LampMode();
        // only when Instant cannot run on this device (the lamps then work as Classic)
        if (!unavailable.empty()) ApexUi::IconNote(IconId::TriangleAlert, unavailable.c_str(), VioletTheme::kWarning);
        // Instant chosen but doing nothing now (an option it needs is off, or its lamp edits could not start)
        else if (mode == kInstant && !ApexUi::FilterActive()) {
            const std::string inactive = NightLighting::InstantInactive();
            if (!inactive.empty()) ApexUi::IconNote(IconId::TriangleAlert, inactive.c_str(), VioletTheme::kWarning);
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void PerformanceCard() {
    ImGui::PushID("PerformanceLighting");
    // One card for each kind of work (their switches: the Home row counts them)
    bool open = false, first = true;
    const auto group = [&](IconId icon, const char* title, const char* text) {
        if (!first) ApexUi::EndCard();
        first = false;
        open = ApexUi::BeginCard(title);
        if (open) ApexUi::CardHeader(icon, title, text, nullptr, nullptr), ApexUi::CardDivider();
        return open;
    };
    if (group(IconId::Camera, "Camera and lighting", "Steadier frames while the camera moves and lots light up")) {
        if (FeatureSwitchRow(Performance::kRoomLightQueueName, "Faster room lighting", "Rooms light up sooner when you enter a lot or change floors")) {
            bool together = Performance::RoomAllAtOnce();
            if (ApexUi::SwitchRow("Lamp edits all at once", &together, "After a lamp edit, floors change together instead of one by one", true))
                Performance::SetRoomAllAtOnce(together);
            if (!together) { // the other way: an approximate light first, refined room by room
                bool quick = Performance::RoomQuickPass();
                if (ApexUi::SwitchRow("Quick update for lamp switches", &quick, "Switching a lamp shows its new light at once, then refines it", true))
                    Performance::SetRoomQuickPass(quick);
            }
        }
        if (FeatureSwitchRow(Performance::kLotLightingName, "Spread lot lighting while moving", "Lots relight in small steps while the camera moves")) {
            float ms = static_cast<float>(Performance::LotLightingBudgetMs());
            char value[16];
            std::snprintf(value, sizeof value, "%d ms", Performance::LotLightingBudgetMs());
            ApexUi::SliderOptions o;
            o.tooltip = "Time the current lot gets each frame while the camera moves; 15 ms is the game's";
            o.valueText = value;
            o.leftLabel = "Smoother";
            o.rightLabel = "Lights sooner";
            o.defaultValue = static_cast<float>(Performance::kLotLightingBudgetDefault);
            if (ApexUi::Slider("Lot lighting time while moving", &ms, 1.0f, 15.0f, o)) Performance::SetLotLightingBudgetMs(static_cast<int>(std::lround(ms)));
        }
        FeatureSwitchRow(Performance::kWallShadingName, "Wall shading waits while moving", "New lots' walls get their shading when you stop (at most 2 s)");
        FeatureSwitchRow(Performance::kSceneBudgetName, "Spread new objects over frames", "Fewer hitches while a lot streams in; objects may appear a frame later");
        FeatureSwitchRow(Performance::kPickSkipName, "Fewer mouse checks when still", "The game checks what is under the mouse less often while nothing moves");
        FeatureSwitchRow(Performance::kDeadlineSlicingName, "Delay work in slow frames", "While the camera moves, work that can wait continues in the next frame");
    }
    if (group(IconId::Package, "Files and objects", "Fewer stutters when files and objects load")) {
        if (FeatureSwitchRow(Performance::kResourceCacheName, "Faster game file lookups", "Fewer small stutters when objects and textures load"))
            FeatureSwitchRow(Performance::kLookupMissesName, "Remember missing files", "Skips repeated searches for files no package has");
        FeatureSwitchRow(Performance::kFileListName, "Faster file lists", "Fewer stutters when Sims load outfits and shapes");
        FeatureSwitchRow(Performance::kObjectIndexName, "Faster object lookups", "Fewer hitches when lot lights update; less script work");
        FeatureSwitchRow(Performance::kStringTableIndexName, "Faster text lookups", "Pie menus and names show faster with a lot of custom content", true);
    }
    if (group(IconId::Shirt, "Textures and Sims", "Fewer hitches when textures and outfits are made")) {
        if (FeatureSwitchRow(Performance::kFastTextureName, "Faster texture compression", "Fewer hitches when the game builds terrain, Sim and lot textures")) {
            bool cores = Performance::FastTextureSeveralCores();
            if (ApexUi::SwitchRow("Use several cores", &cores, "Large textures are shared out over several processor cores, with the same result"))
                Performance::SetFastTextureSeveralCores(cores);
        }
        FeatureSwitchRow(Performance::kFastCacheName, "Faster cache compression", "Fewer hitches when the game stores Sims and objects in its caches");
        FeatureSwitchRow(Performance::kFastCasName, "Faster Sim building", "Fewer hitches when Sims are edited or change outfits");
    }
    if (group(IconId::Cpu, "Memory", "Less waiting, and enough free memory to save")) {
        FeatureSwitchRow(Performance::kFastMemoryName, "Faster memory handling", "Less waiting when the game hands out and frees memory");
        FeatureSwitchRow(Performance::kMemoryGuardName, "Room to save", "Keeps memory free for saving (Error 12); clears the game's idle cache when low");
    }
    if (group(IconId::Gamepad2, "Game and scripts", "Less work in every frame")) {
        FeatureSwitchRow(Performance::kWindowRepaintName, "Lighter window updates", "Less work for the game each frame; nothing on screen changes");
        FeatureSwitchRow(Performance::kScriptMathName, "Faster scripts", "The game's scripts compare numbers and look up types with less work");
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- System > Lot Streaming (06/10, its own page) ----
void LotStreamingCards() {
    // Lot detail: research and code by idavidveiga's fork (docs/features/performance/lot-streaming.md)
    // Every option here is experimental: its row's badge says it, as on While you play
    const bool badges = true;
    static constexpr const char* kHandled = "Handled by Sims3SettingsSetter, so Apex leaves it alone";
    // One card (the page is its title)
    ImGui::PushID("PerformanceLotDetailStreaming");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::OpenIconColumn();
        const bool rangeOn = FeatureSwitchRow(Performance::kLotDetailRangeName, "Extended lot detail",
                                              "Lots stay in full detail farther away; uses more memory", badges);
        if (rangeOn) {
            float distance = static_cast<float>(Performance::LotDetailDistance());
            char distanceValue[24];
            std::snprintf(distanceValue, sizeof distanceValue, "%d", Performance::LotDetailDistance());
            ApexUi::SliderOptions distanceOptions;
            distanceOptions.tooltip = "How far lots show in full detail"; // (the end labels say 70 is the game's and 300 the tested maximum);
            distanceOptions.valueText = distanceValue;
            distanceOptions.leftLabel = "70 (game)";
            distanceOptions.rightLabel = "300";
            distanceOptions.defaultValue = 300.0f;
            if (ApexUi::Slider("Lot detail distance", &distance, 70.0f, 300.0f, distanceOptions)) {
                const int snappedDistance = std::clamp(70 + static_cast<int>(std::lround((distance - 70.0f) / 10.0f)) * 10, 70, 300);
                Performance::SetLotDetailDistance(snappedDistance);
            }
        }

        const bool visibilityOn = FeatureSwitchRow(Performance::kLotVisibilityOverrideName, "Keep lot visibility stable",
                                                   "Lots switch detail less while the camera moves; a nearer lot may wait", badges);
        if (visibilityOn && Performance::LotVisibilityOverrideHandledByS3SS())
            ApexUi::IconNote(IconId::Info, kHandled);
        else if (visibilityOn && Performance::LotVisibilityOverrideAlreadyExternal())
            ApexUi::IconNote(IconId::Info, "Already applied by another patch: Apex leaves the existing visibility override untouched");

        const bool mapBlockerOn = FeatureSwitchRow(Performance::kMapViewStreamingBlockerName, "Pause lot streaming in map view",
                                                   "No lot detail streaming while the map view is open; it resumes when it closes", badges);
        if (mapBlockerOn && Performance::MapViewStreamingBlockerHandledByS3SS()) ApexUi::IconNote(IconId::Info, kHandled);
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// What Apex recommends (each option's own default), and one click back to it while something differs
void RecommendedCard() {
    if (ApexUi::FilterActive()) return;
    int differ = 0, all = 0;
    // (with the experimental option, which Home's switch leaves alone: on, it differs too)
    std::vector<const char*> names(std::begin(kOverviewPerformancePatches), std::end(kOverviewPerformancePatches));
    names.push_back(Performance::kStringTableIndexName);
    for (const char* name : names)
        if (const ApexPatch* p = Find(name); p && Switchable(p)) ++all, differ += p->IsEnabled() != p->IsEnabledByDefault() ? 1 : 0;
    ImGui::PushID("Recommended");
    if (ApexUi::BeginCard("##Card")) {
        const std::string text = !differ ? std::string(I18n::Tr("All options are on the recommended setting"))
                                         : differ == 1 ? I18n::Trf("1 of {} options is not as recommended", all) : I18n::Trf("{} of {} options are not as recommended", differ, all);
        if (ApexUi::CardStatusHeader(differ ? IconId::SlidersHorizontal : IconId::CircleCheck, differ ? "Custom" : "Recommended", text.c_str(), VioletTheme::kTextMuted, false, nullptr,
                                     differ ? "Use recommended" : nullptr, IconId::Check, ApexUi::ButtonKind::Primary, !Loading()) == 1)
            for (const char* name : names)
                if (ApexPatch* p = Find(name); p && Switchable(p) && p->IsEnabled() != p->IsEnabledByDefault()) SetPatch(p, p->IsEnabledByDefault());
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Pages of independent options (no switch for the whole page; the Overview rows turn their groups on or off)
void PerformancePage() {
    ApexUi::PageTitle("Performance", "Fewer stutters while you play");
    RecommendedCard();
    PerformanceCard();
}

void LotStreamingPage() {
    ApexUi::PageTitle("Lot Streaming", "How far lots show in full detail");
    LotStreamingCards();
}

// System > Display: window mode, resolution and frame-rate limit (features/screen_control.cpp)
void DisplayContent() {
    ImGui::PushID("Display");
    if (ApexUi::BeginCard("##Card")) ApexUi::OpenIconColumn(), Screen::RenderUI();
    ApexUi::EndCard();
    ImGui::PopID();
}

void DisplayPage() {
    ApexUi::PageTitle("Display", "Window mode, resolution and frame-rate limit");
    DisplayContent();
}

// Image > Capture: screenshots and videos (features/apex_capture.cpp)
bool LooksOn() { const ApexPatch* looks = Find(Looks::kPatchName); return looks && looks->IsEnabled(); }
void CaptureShotsContent() {
    ImGui::PushID("CaptureShots");
    if (ApexCapture::ScreenshotCard(LooksOn())) g_takeShot = true;
    ImGui::PopID();
}
void CaptureVideoContent() {
    ImGui::PushID("CaptureVideo");
    ApexCapture::VideoCard(LooksOn(), g_menuGameAaOn);
    ImGui::PopID();
}

void CapturePage() {
    if (g_captureTab == CaptureVideo) {
        ApexUi::PageTitle("Video", "Record the game with your effects");
        CaptureVideoContent();
    } else {
        ApexUi::PageTitle("Screenshots", "Pictures of the game with your effects");
        CaptureShotsContent();
    }
}

// ---- System > Report a problem: one report that fills itself (features/captures.h, docs/features/bug-reports.md) ----
// The current report is the open capture session: the first capture opens it (by its button or its key, menu open or not),
// Send report closes it and opens it in Apex Launcher (Save report without the launcher). The three captures are named by
// what the player sees, each with its key; the reports kept on this PC and the options are folded in a second card.

struct ReportState {
    std::vector<Captures::Entry> list;
    unsigned long long scannedAt = 0;
    std::string confirmDelete; // the folder whose Delete was clicked once ("*" = Clear report)
    unsigned long long confirmAt = 0;
    std::string savedFolder;   // without Apex Launcher: the report just saved, shown until the next capture
    std::string sentFolder;    // the report last handed to Apex Launcher (its folder, when the launcher did not open)
};
ReportState g_report;

std::string SizeText(uint64_t bytes) {
    std::string s = bytes >= (1ull << 30) ? std::format("{:.1f} GB", static_cast<double>(bytes) / (1ull << 30))
                    : bytes >= (1ull << 20) ? std::format("{:.1f} MB", static_cast<double>(bytes) / (1ull << 20))
                                            : std::format("{} KB", (bytes + 1023) / 1024);
    ApexUi::LocaleDecimal(s.data());
    return s;
}

// The key of a capture action, as text ("F6")
std::string CaptureKey(Hotkeys::Action a) { return ApexConfig::KeyChordText(Hotkeys::Key(a)); }

// A button that asks for a second click within 4 s (id = the folder, "*" = the current report); true on the confirming click
bool ConfirmDelete(const char* label, const std::string& id, const char* tooltip, const char* armedLabel = "Click again to delete") {
    const unsigned long long now = GetTickCount64();
    const bool armed = g_report.confirmDelete == id && now - g_report.confirmAt < 4000;
    const std::string text = armed ? std::string(I18n::Tr(armedLabel)) + "##" + id : std::string(I18n::Tr(label)) + "##" + id;
    if (!ApexUi::IconTextButton(text.c_str(), IconId::Trash2, tooltip)) return false;
    if (armed) {
        g_report.confirmDelete.clear();
        return true;
    }
    g_report.confirmDelete = id;
    g_report.confirmAt = now;
    return false;
}

bool CaptureBusy() { return Loading() || Captures::Saving() || LightProbe::Busy() || Recorder::Active(); }
// The three captures run in Night Lights' frame update: with it off they cannot start
bool LightingCapturesAvailable() {
    ApexPatch* nl = Find("NightTerrainRelight");
    return nl && nl->IsEnabled();
}

// The saved reports, read again every 2 s while the page is open, on a short-lived thread: List sizes every file of up to
// 2 GB of captures, which stuttered the game every 2 s on the render thread
std::mutex g_reportListLock;
std::vector<Captures::Entry> g_reportListNext;
std::atomic<bool> g_reportListRunning{false}, g_reportListReady{false};
void RefreshReports() {
    if (g_reportListReady.exchange(false)) {
        std::lock_guard<std::mutex> lk(g_reportListLock);
        g_report.list = std::move(g_reportListNext);
    }
    const unsigned long long t = GetTickCount64();
    if ((g_report.scannedAt && t - g_report.scannedAt <= 2000) || g_reportListRunning.exchange(true)) return;
    g_report.scannedAt = t;
    if (!HookGuard::StartDetached("Report a problem: list the saved reports", [] {
            struct Done { ~Done() { g_reportListRunning = false; } } done; // (also when List throws: the list keeps refreshing)
            std::vector<Captures::Entry> list = Captures::List();
            {
                std::lock_guard<std::mutex> lk(g_reportListLock);
                g_reportListNext = std::move(list);
            }
            g_reportListReady = true;
        }))
        g_reportListRunning = false;
}

// "1 capture" / "3 captures"
std::string CaptureCount(int n) { return n == 1 ? std::string(I18n::Tr("1 capture")) : I18n::Trf("{} captures", n); }

// After every recording (its button or its key): 1 = asked from the page (the recorder starts at its next frame), 2 = seen
// running. Once it is saved the menu opens again on Report a problem, ready to send; an ask that never started is dropped
// after 5 s.
struct ReturnAfter { int state = 0; unsigned long long at = 0; };
ReturnAfter g_returnAfterRecording;
void ReturnAfterRecording() {
    ReturnAfter& r = g_returnAfterRecording;
    if (Recorder::Active()) r.state = 2; // (started here or by its key: stopped by Stop, the key or the one-minute limit, it comes back)
    else if (r.state == 1 && GetTickCount64() - r.at > 5000) r.state = 0;
    else if (r.state == 2 && !Recorder::Active() && !Captures::Saving() && !Captures::ScreenshotPending()) {
        r.state = 0;
        g_page = PageReport;
        Overlay::SetVisible(true);
    }
}

// The recording, the lighting snapshot and the light capture run in Night Lights' frame update. With Night Lights off
// they run in this one instead (each reads the game or its own hooks, not Night Lights'): registered once, idle while
// Night Lights is on. The snapshot finds the game's lights itself (LightDiag::Init, which Night Lights calls when it
// installs).
void CapturesWithoutNightLights() {
    static bool registered = false;
    if (registered) return;
    registered = true;
    D3D9Hooks::RegisterPresent("ReportCaptures", [](D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
        if (LightingCapturesAvailable()) return D3D9Hooks::HookAction::Continue; // (Night Lights' own update runs them)
        static bool diagReady = false, diagTried = false;
        if (!diagTried) { diagTried = true; diagReady = LightDiag::Init(); }
        if (diagReady) HookGuard::Run("Lighting snapshot frame update (Night Lights off)", [] { LightDiag::OnPresent(); });
        HookGuard::Run("Recorder frame update (Night Lights off)", [] { Recorder::OnPresent(); });
        HookGuard::Run("Light Probe frame update (Night Lights off)", [&ctx] { LightProbe::OnPresent(ctx.device); });
        HookGuard::Run("Screen watch frame update (Night Lights off)", [&ctx] { ScreenWatch::OnPresent(ctx.device); });
        HookGuard::Run("Capture burst frame update (Night Lights off)", [&ctx] { CaptureBurst::OnPresent(ctx.device); });
        return D3D9Hooks::HookAction::Continue;
    });
}

// A crash newer than every saved report: the next Send takes its details
std::string UnsentCrash() {
    const std::string crash = Captures::RecentCrash(); // "2026-09-30 21:50"
    if (crash.empty()) return {};
    const std::string open = Captures::SessionFolder();
    for (const auto& e : g_report.list)
        if (e.folder != open && e.kind.rfind("Session", 0) == 0 && e.date + " " + e.time.substr(0, 5) >= crash) return {};
    return crash;
}

// The page in the menu's usual shape (Image > Capture): one card per job, a status header with its main action, then
// rows whose descriptions say when to use each one. Nothing is folded away.

// Current report: what it holds and Send report (Save report without Apex Launcher)
void ReportCard() {
    ImGui::PushID("ReportCurrent");
    const std::string open = Captures::SessionFolder();
    const std::vector<std::string> items = Captures::SessionItems();
    const bool filled = !open.empty() && !items.empty();
    if (filled) g_report.savedFolder.clear(), g_report.sentFolder.clear();
    const bool launcher = Captures::LauncherInstalled();
    if (ApexUi::BeginCard("##Card")) {
        // "YYYY-MM-DD HH-MM-SS Session": opened at HH:MM
        const std::string since = open.size() > 16 ? open.substr(11, 2) + ":" + open.substr(14, 2) : std::string();
        const std::string status = filled ? (items.size() == 1 ? I18n::Trf("1 capture since {}", since) : I18n::Trf("{} captures since {}", items.size(), since))
                                          : std::string(I18n::Tr("Nothing captured yet. Your log and settings always go with it"));
        if (ApexUi::CardStatusHeader(IconId::FileText, "Current report", status.c_str(), VioletTheme::kTextMuted, false, nullptr, launcher ? "Send report" : "Save report",
                                     launcher ? IconId::Send : IconId::Save, ApexUi::ButtonKind::Primary, !CaptureBusy()) == 1) {
            Captures::SendReport(launcher);
            if (!Captures::SessionActive()) (launcher ? g_report.sentFolder : g_report.savedFolder) = Captures::LastSave().folder;
            g_report.scannedAt = 0;
        }
        const std::string crash = UnsentCrash();
        const bool failed = Captures::LastSave().failed;
        const bool launchFailed = !filled && !g_report.sentFolder.empty() && Captures::LauncherFailed();
        const bool saved = !filled && !g_report.savedFolder.empty();
        if (filled || !crash.empty() || failed || launchFailed || saved) ApexUi::CardDivider();
        if (!crash.empty()) {
            const std::string note = I18n::Trf("The game crashed on {}. The details are in your report", ApexUi::LocaleDate(crash));
            ApexUi::IconNote(IconId::TriangleAlert, note.c_str(), VioletTheme::kWarning);
        }
        if (failed && ApexUi::NoteAction(IconId::TriangleAlert, "Some files were not saved. Check free disk space", "Retry saving", IconId::RotateCcw,
                                         !Captures::Saving() && !Recorder::Active(), VioletTheme::kWarning))
            Captures::RetrySave();
        if (launchFailed && ApexUi::NoteAction(IconId::TriangleAlert, "Apex Launcher did not open. Your report is saved", "Open folder", IconId::ExternalLink, true,
                                               VioletTheme::kWarning))
            Captures::Open(g_report.sentFolder);
        if (saved) {
            const std::string note = I18n::Trf("Report saved in Captures \xE2\x80\xBA {}", g_report.savedFolder);
            if (ApexUi::NoteAction(IconId::CircleCheck, note.c_str(), "Open folder", IconId::ExternalLink, true, VioletTheme::kSuccess))
                Captures::Open(g_report.savedFolder);
            // (installed by hand, without Apex Launcher: how to send it, and the launcher that would do it for them)
            ApexUi::MutedText("Right-click the folder, choose Send to \xE2\x80\xBA Compressed (zipped) folder, and attach the zip to a bug report on Nexus Mods or GitHub");
            if (ApexUi::IconTextButton("Get Apex Launcher", IconId::Download, "Apex Launcher sends your reports for you. Opens the Apex Radiance releases page on GitHub"))
                OpenPage(kApexReleasesUrl);
        }
        if (filled) {
            // "HH-MM-SS Recording" -> "HH:MM  Recording", as the session card always listed them
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float u = ApexUi::Unit(), lineH = ImGui::GetTextLineHeight();
            const size_t from = items.size() > 6 ? items.size() - 6 : 0;
            if (from) { // (in the items' text column, past their check icons)
                ImGui::Dummy(ImVec2(ApexUi::kIconSmall * u, lineH));
                ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
                ImGui::TextColored(Col(VioletTheme::kTextMuted), "%s", I18n::Trf("\xE2\x80\xA6 and {} more", from).c_str());
            }
            for (size_t i = from; i < items.size(); i++) {
                const std::string& item = items[i];
                const bool timed = item.size() > 9 && item[2] == '-' && item[5] == '-';
                std::string kind = timed ? item.substr(9) : item;
                if (kind == "Report") kind = "Log and settings";
                const std::string line = timed ? item.substr(0, 2) + ":" + item.substr(3, 2) + "  " + I18n::Tr(kind.c_str()) : std::string(I18n::Tr(kind.c_str()));
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ApexUi::DrawIcon(dl, IconId::Check, ImVec2(at.x, at.y + (lineH - ApexUi::kIconSmall * u) * 0.5f), ApexUi::kIconSmall * u,
                                 ImGui::GetColorU32(Col(VioletTheme::kSuccess)));
                ImGui::Dummy(ImVec2(ApexUi::kIconSmall * u, lineH));
                ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
                ImGui::TextColored(Col(VioletTheme::kText, 0.9f), "%s", line.c_str());
            }
            ApexUi::Gap(ApexUi::kSpace2);
            ImGui::BeginDisabled(CaptureBusy());
            if (ConfirmDelete("Clear report", "*", "Deletes the captures in this report", "Click again to clear")) Captures::ClearSession();
            ImGui::EndDisabled();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// One answer to "What went wrong?": icon, the problem in the player's words, what Apex does about it and its key
bool ProblemTile(const char* id, IconId icon, const char* name, const char* text, const std::string& action, const std::string& tooltip, bool enabled, bool live, float width, float height) {
    const float u = ApexUi::Unit(), pad = ApexUi::kSpace4 * u, is = 24.0f * u;
    ApexUi::ChoiceTileOptions o;
    o.bare = true, o.heightUnits = height / u, o.selected = live;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const ApexUi::ChoiceTileResult r = ApexUi::ChoiceTile(id, o, width);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ApexUi::DrawIcon(dl, icon, ImVec2(p.x + pad, p.y + pad), is, ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
    const float wrap = width - 2.0f * pad;
    float y = p.y + pad + is + ApexUi::kSpace3 * u;
    const auto line = [&](const char* t, unsigned rgb) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + pad, y), ImGui::GetColorU32(Col(rgb)), t, nullptr, wrap);
        y += ImGui::CalcTextSize(t, nullptr, false, wrap).y + 4.0f * u;
    };
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize()), line(name, VioletTheme::kText), ImGui::PopFont();
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    line(text, VioletTheme::kTextMuted);
    std::string shown = action, cut;
    const size_t key = action.rfind(" \xC2\xB7 ");
    const bool noKey = key != std::string::npos && ImGui::CalcTextSize(action.c_str()).x > wrap; // a long language: what it does, the key in the tooltip
    if (noKey) shown.resize(key);
    if (ApexUi::FitClosedText(shown, wrap, cut)) shown = cut;
    dl->AddText(ImVec2(p.x + pad, p.y + height - pad - ImGui::GetTextLineHeight()), ImGui::GetColorU32(Col(VioletTheme::kAccentText)), shown.c_str());
    ImGui::PopFont();
    ImGui::EndDisabled();
    const std::string more = noKey ? tooltip.empty() ? action : action + "\n" + tooltip : tooltip;
    if (r.hovered && !more.empty()) ApexUi::ShowFullText(more);
    return r.clicked;
}

// What went wrong? The three captures by the problem each is for
void ProblemTiles() {
    const bool busy = CaptureBusy();
    const auto withKey = [](const char* action, Hotkeys::Action key) {
        const std::string k = CaptureKey(key);
        return k.empty() ? std::string(I18n::Tr(action)) : std::string(I18n::Tr(action)) + " \xC2\xB7 " + k;
    };
    struct Problem { const char* id; IconId icon; std::string name, text, action, tooltip; bool enabled, live; };
    const int secs = Recorder::SecondsRecorded();
    const bool live = secs >= 0;
    const Problem problems[] = {
        {"##Rec", live ? IconId::CirclePlay : IconId::Activity, live ? I18n::Trf("Recording {}:{:02}", secs / 60, secs % 60) : std::string(I18n::Tr("It flickers, stutters or jumps")),
         I18n::Tr(!live ? "Apex records what the lighting and effects do while you make it happen, for up to a minute"
                  : Recorder::Settling() ? "Saving in a few seconds. Stop saves it now" : "Make it happen now. Recording stops after a minute"),
         withKey(live ? "Stop" : "Start recording", Hotkeys::Action::Recorder), live ? "" : I18n::Tr("It records the log and the frame times; it is not a video"), live || !busy, live},
        {"##Snapshot", IconId::Lamp, I18n::Tr("A lamp or room is lit wrong"), I18n::Tr("Saves every lamp and room around you as they are now"),
         withKey("Save a snapshot", Hotkeys::Action::Diagnostics), "", !busy, false},
        {"##Probe", IconId::Crosshair, I18n::Tr("One object looks wrong"), I18n::Tr("A dark wall, a strange texture or a glitch: click it in the game"),
         withKey("Point at an object", Hotkeys::Action::Probe), "", !busy, false},
    };
    if (ApexUi::FilterActive()) { // the search results: a row each
        for (const Problem& t : problems) {
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(t.name.c_str(), t.text.c_str(), ApexUi::ButtonWidth(I18n::Tr("Open"), false))) {
                ImGui::PushID(t.id);
                if (ApexUi::TextButton("Open")) Go(PageReport), g_search[0] = '\0';
                ImGui::PopID();
                ApexUi::EndControlRow();
            }
        }
        return;
    }
    ApexUi::GalleryHeading(IconId::CircleHelp, "What went wrong?");
    const float u = ApexUi::Unit(), gap = ApexUi::kSpace3 * u, pad = ApexUi::kSpace4 * u;
    float w = 0.0f;
    int columns = ApexUi::TileColumns(190.0f, 3, &w);
    if (columns == 2) columns = 1, w = ImGui::GetContentRegionAvail().x; // (three: a row or a list, never one left over)
    float h = 0.0f; // the tallest one's: they stay level in every language
    for (const Problem& t : problems) {
        ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
        float need = ImGui::CalcTextSize(t.name.c_str(), nullptr, false, w - 2.0f * pad).y;
        ImGui::PopFont();
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        need += ImGui::CalcTextSize(t.text.c_str(), nullptr, false, w - 2.0f * pad).y + ImGui::GetTextLineHeight();
        ImGui::PopFont();
        h = std::max(h, std::ceil(need + 2.0f * pad + (24.0f + 12.0f + 4.0f + 16.0f) * u));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    int clicked = -1;
    for (int i = 0; i < 3; i++) {
        const Problem& t = problems[i];
        if (i % columns) ImGui::SameLine(0.0f, gap);
        if (ProblemTile(t.id, t.icon, t.name.c_str(), t.text.c_str(), t.action, t.tooltip, t.enabled, t.live, (i + 1) % columns ? w : ImGui::GetContentRegionAvail().x, h)) clicked = i;
    }
    ImGui::PopStyleVar();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ApexUi::kSpace4 * u - gap);
    if (clicked == 0) {
        Recorder::RequestToggle();
        if (!live) {
            Overlay::SetVisible(false); // the game in view while it records; its pill shows the time and the key to stop
            g_returnAfterRecording = {1, GetTickCount64()}; // and the page comes back once it is saved, ready to send
        }
    } else if (clicked == 1) LightDiag::RequestDump();
    else if (clicked == 2) {
        LightProbe::Aim(); // the menu closes and the next click (or the key) captures what is under the pointer
        Overlay::SetVisible(false);
    }
}

// Is it Apex?, and what goes with each capture
void ReportCaptureCard() {
    ImGui::PushID("ReportCapture");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::SlidersHorizontal, "Before you send", "Check whether it comes from Apex, and what goes with each capture", nullptr, nullptr);
        ApexUi::CardDivider();
        if (ApexUi::BeginControlRow("Compare with the game", I18n::Trf("Shows the game without Apex Radiance until you press it again. If the problem goes away, it comes from the mod. Key: {}",
                                                                       CaptureKey(Hotkeys::Action::Compare)).c_str(), ApexUi::ButtonWidth(I18n::Tr("Compare##Compare"), true))) {
            const bool compare = ApexUi::IconTextButton("Compare##Compare", IconId::Eye);
            ApexUi::EndControlRow();
            if (compare) {
                ToggleCompare();
                Overlay::SetVisible(false);
            }
        }
        ApexConfig::UiSettings ui = ApexConfig::GetUi();
        if (ApexUi::SwitchRow("Include a screenshot", &ui.captureScreenshot, "Each capture saves a screenshot without this menu to show the problem", true)) {
            ApexConfig::SetUi(ui);
            Captures::SetScreenshots(ui.captureScreenshot);
        }
        {
            // [ui] capture_video: a Recording also keeps a small video of the screen (ApexCapture::StartReportVideo)
            const char* why = ApexCapture::Recording() ? nullptr : ApexCapture::CannotRecordReport();
            ImGui::BeginDisabled(why != nullptr && !ui.captureVideo);
            if (ApexUi::SwitchRow("Record a video too", &ui.captureVideo,
                                  why ? why : "A recording also keeps a video of the screen, without sound, at about 11 MB a minute", false))
                ApexConfig::SetUi(ui);
            ImGui::EndDisabled();
        }
        // [ui] detailed_log: debug lines and each line's thread, for a problem the normal log does not explain
        if (ApexUi::SwitchRow("Detailed log", &ui.detailedLog, "Adds more detail to the log, so your reports show more of what happened", true))
            ApexConfig::SetUi(ui);
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// "Today at HH:MM", "Yesterday at HH:MM", else the date in the menu language's order
std::string ReportWhen(const std::string& date, const std::string& time) {
    if (date.empty()) return {};
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string today = std::format("{:04}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay);
    FILETIME ft;
    SystemTimeToFileTime(&t, &ft);
    ULARGE_INTEGER v{};
    v.LowPart = ft.dwLowDateTime;
    v.HighPart = ft.dwHighDateTime;
    v.QuadPart -= 24ull * 3600ull * 10000000ull;
    ft.dwLowDateTime = v.LowPart;
    ft.dwHighDateTime = v.HighPart;
    FileTimeToSystemTime(&ft, &t);
    const std::string yesterday = std::format("{:04}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay);
    const std::string hm = time.substr(0, 5);
    if (date == today) return I18n::Trf("Today at {}", hm);
    if (date == yesterday) return I18n::Trf("Yesterday at {}", hm);
    return ApexUi::LocaleDate(date) + " " + hm;
}

// Saved reports: the ones kept on this PC, newest first
void ReportListCard() {
    ImGui::PushID("ReportList");
    if (ApexUi::BeginCard("##Card")) {
        const std::string open = Captures::SessionFolder();
        const bool launcher = Captures::LauncherInstalled();
        size_t total = 0;
        uint64_t bytes = 0;
        for (const auto& e : g_report.list)
            if (e.folder != open) total++, bytes += e.bytes;
        const int maxMb = ApexConfig::GetUi().captureMaxMb;
        const std::string status = !total     ? std::string(I18n::Tr("None yet"))
                                   : maxMb > 0 ? I18n::Trf("{} saved, {} of {}; the oldest are removed first", total, SizeText(bytes), SizeText(static_cast<uint64_t>(maxMb) << 20))
                                               : I18n::Trf("{} saved, {} in all; newest first", total, SizeText(bytes));
        const bool allArmed = g_report.confirmDelete == "**" && GetTickCount64() - g_report.confirmAt < 4000;
        const int hit = ApexUi::CardStatusHeader(IconId::FolderOpen, "Saved reports", status.c_str(), VioletTheme::kTextMuted, false,
                                                 total ? (allArmed ? "Click again to delete all" : "Delete all") : nullptr, "Open folder", IconId::ExternalLink,
                                                 ApexUi::ButtonKind::Secondary, true);
        if (hit == 1) Captures::OpenFolder();
        if (hit == 2 && !Captures::Saving() && !Recorder::Active() && !LightProbe::Busy()) {
            if (allArmed) {
                g_report.confirmDelete.clear();
                Captures::DeleteAll();
                g_report.scannedAt = 0;
            } else {
                g_report.confirmDelete = "**";
                g_report.confirmAt = GetTickCount64();
            }
        }
        if (total) ApexUi::CardDivider();
        static bool showAll = false;
        constexpr size_t kShown = 5;
        size_t shown = 0;
        const float u = ApexUi::Unit(), gap = ImGui::GetStyle().ItemSpacing.x, icon = 30.0f * u;
        const float column = (launcher ? ApexUi::ButtonWidth(I18n::Tr("Send"), true) + gap : 0.0f) + icon + gap + icon;
        for (const auto& e : g_report.list) {
            if (e.folder == open) continue;
            if (!showAll && !ApexUi::FilterActive() && shown >= kShown) break;
            shown++;
            ImGui::PushID(e.folder.c_str());
            const bool report = e.kind.rfind("Session", 0) == 0;
            const std::string kind = report ? CaptureCount(e.items) : std::string(I18n::Tr(e.kind == "Report" ? "Log and settings" : e.kind.c_str()));
            const std::string label = e.date.empty() ? e.folder : ReportWhen(e.date, e.time);
            const std::string detail = kind + " \xC2\xB7 " + SizeText(e.bytes);
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(label.c_str(), detail.c_str(), column)) {
                if (launcher) {
                    if (ApexUi::IconTextButton("Send", IconId::Send, "Opens Apex Launcher with this report ready to send")) {
                        g_report.sentFolder = e.folder;
                        Captures::SendWithLauncher(e.folder);
                    }
                    ImGui::SameLine();
                }
                if (ApexUi::IconButton("##Open", IconId::ExternalLink, "Shows this report's folder", false, 30.0f)) Captures::Open(e.folder);
                ImGui::SameLine();
                const bool armed = g_report.confirmDelete == e.folder && GetTickCount64() - g_report.confirmAt < 4000;
                ImGui::BeginDisabled(Captures::Saving() || Recorder::Active() || LightProbe::Busy());
                if (ApexUi::IconButton("##Delete", IconId::Trash2, armed ? "Click again to delete" : "Deletes this report for good", armed, 30.0f)) {
                    if (armed) {
                        g_report.confirmDelete.clear();
                        Captures::Delete(e.folder);
                        g_report.scannedAt = 0;
                    } else {
                        g_report.confirmDelete = e.folder;
                        g_report.confirmAt = GetTickCount64();
                    }
                }
                ImGui::EndDisabled();
                ApexUi::EndControlRow();
            }
            ImGui::PopID();
        }
        if (total > kShown && !ApexUi::FilterActive()) {
            const std::string more = showAll ? std::string(I18n::Tr("Show fewer")) : I18n::Trf("Show all ({})", total);
            if (ApexUi::TextButton(more.c_str())) showAll = !showAll;
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void ReportPage() {
    RefreshReports();
    ApexUi::PageTitle("Report a problem", "Show what went wrong, then send it");
    ProblemTiles();
    ReportCard();
    ReportCaptureCard();
    ReportListCard();
}

// ---- System > Developer (development build) ----

// A developer card: header, then body() (or "Off" while the feature is off)
template <typename Body> void DevCard(const char* id, IconId icon, const char* title, const char* subtitle, bool on, Body&& body) {
    ImGui::PushID(id);
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(icon, title, subtitle, nullptr, nullptr);
        ApexUi::CardDivider();
        if (on) {
            ApexUi::ControlSizeScope compact(ApexUi::ControlSize::Compact);
            body();
        }
        else ApexUi::IconNote(IconId::Info, "Off");
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void DevLightingTab() {
    ApexUi::IconNote(IconId::Info, "Keep the camera fixed. Save the correct state, cause the problem and save again. Refresh only after capturing the incorrect state.");
    ApexPatch* ntr = Find(kNightLighting);
    if (ntr && ntr->IsEnabled()) NightLighting::DrawDeveloper();
    else DevCard("DevNightLighting", IconId::Lightbulb, "Lighting diagnostics", "Turn on Night Lights to inspect lighting", false, [] {});
    if (ApexPatch* upper = Find(kUpperFloors)) {
        if (ApexUi::BeginCard("##GroundProviderCard") && // (in a card, as every disclosure)
            ApexUi::BeginAdvanced("GroundProvider", "Technical reference from the current code")) {
            const char* state = !upper->IsEnabled() ? "off" : NightLighting::SplitLevelProvidedByS3SS() ? "on, provided by Sims3SettingsSetter" : "on (GetLotID 0x6BC020 returns 0)";
            ImGui::TextDisabled("Every-Story Ground Light: %s", state);
            ApexUi::EndAdvanced();
        }
        ApexUi::EndCard();
    }
}

void DevProfilerTab() {
    ApexUi::IconNote(IconId::Info, "Clear old data, reproduce the pause, then stop and save the measurement.");
    ImGui::PushID("FrameProfiler");
    if (ApexUi::BeginCard("##Card")) {
        bool on = FrameProfiler::IsEnabled();
        if (ApexUi::CardHeader(IconId::Activity, "Frame times and stutters", "Find what contributes to the longest pauses", nullptr, &on)) {
            FrameProfiler::SetEnabled(on);
            ApexConfig::RequestSave();
        }
        ApexUi::CardDivider();
        FrameProfiler::RenderUI(false);
    }
    ApexUi::EndCard();
    ImGui::PopID();
    DevCard("ShaderPreparation", IconId::Aperture, "Shader preparation", "Read the current preparation state", true, [] {
        if (ApexUi::BeginAdvanced("ShaderState", "Technical reference")) {
            ImGui::TextWrapped("Apex shaders: %s", ShaderCache::StatusText().c_str());
            ApexUi::EndAdvanced();
        }
    });
    const auto inspect = [](const char* key, const char* title, const char* purpose, const char* id) {
        ApexPatch* p = Find(key);
        DevCard(id, IconId::Gauge, title, purpose, p && p->IsEnabled(), [p] { p->RenderDeveloperUI(); });
    };
    ApexPatch* cache = Find(Performance::kResourceCacheName);
    ApexPatch* lists = Find(Performance::kFileListName);
    const bool cachesOn = (cache && cache->IsEnabled()) || (lists && lists->IsEnabled());
    DevCard("DevCaches", IconId::Search, "File searches and remembered answers",
            "Compare cached file and list answers with the game", cachesOn,
            [cache, lists] { (cache ? cache : lists)->RenderDeveloperUI(); });
    inspect(Performance::kObjectIndexName, "Find objects faster", "Check indexed results and expired entries", "DevObjectIndex");
    inspect(Performance::kLotLightingName, "Lighting while the camera moves", "Inspect deferred lighting work and the camera state", "DevLotLighting");
    inspect(Performance::kWallShadingName, "Wall shading", "Inspect deferred lighting work and the camera state", "DevWallShading");
    inspect(Performance::kSceneBudgetName, "Objects spread across frames", "Inspect pending work and object lifetime checks", "DevSceneObjects");
    inspect(Performance::kFastTextureName, "Texture compression and processor cores", "Compare texture output and processor worker use", "DevTextures");
    inspect(Performance::kFastCacheName, "Compressed game data", "Verify decompressed data matches the original", "DevCompression");
}

void DevDebugViewsTab() {
    ApexUi::IconNote(IconId::Info, "Inspect one effect at a time. Switch off its diagnostic view when finished.");
    const auto inspect = [](const char* key, const char* title, const char* purpose) {
        ApexPatch* p = Find(key);
        DevCard(key, IconId::Eye, title, purpose, p && p->IsEnabled(), [p] { p->RenderDeveloperUI(); });
    };
    inspect("EdgeSmoothing", "Edge smoothing", "Inspect the pixels changed by SMAA or FXAA.");
    inspect("DepthBlur", "Depth blur", "Inspect focus and blur strength. The far-plane value is used only by fixed focus.");
    inspect("AmbientOcclusion", "Ambient shadows", "Show the added shade by itself and save depth and colour for investigation.");
    inspect("SceneDither", "Gradient correction coverage", "Show which surfaces receive the correction and review why some shaders were refused.");
    DevCard("DebugPicture", IconId::Image, "Image adjustments", "Review image precision and the time the effect uses on the graphics card.", true, [] { Picture::Get().RenderDeveloperUI(); });
}

// Developer > Tester: every part ported onto 2.12.3 + Real-time outdoor lamps switched on and off live, so the same scene
// and the same lamp drag can be compared (features/tester_toggles.h). The player options shown here (Outdoor / Indoor light
// through openings, Doors block light, Smooth light maps, Real-time outdoor lamps = Lamp lighting) write their own settings;
// the other switches are saved in [developer.controls.tester]: always-on parts for players (fixes, drag measures, caches)
// or sub-parts of a player option, on by default, that switch one part off inside it (tester_toggles.h lists which).
void TesterSwitch(const char* label, const char* description, std::atomic<bool>& value, TesterToggles::Effect effect) {
    bool on = value.load(std::memory_order_relaxed);
    if (!ApexUi::SwitchRow(label, &on, description, ApexUi::BoolDefault(true))) return;
    value.store(on, std::memory_order_relaxed);
    switch (effect) {
    case TesterToggles::Effect::Rigs: ObjectLightBridge::RequestRigRefresh(); break;
    case TesterToggles::Effect::Grids:
        LevelLightShare::TesterGridsChanged();
        LevelLightShare::RelightAllRooms("Tester switch");
        ObjectLightBridge::RequestRigRefresh();
        break;
    case TesterToggles::Effect::Rooms:
        LevelLightShare::RelightAllRooms("Tester switch");
        ObjectLightBridge::RequestRigRefresh();
        break;
    default: break;
    }
}
void TesterOptionSwitch(const char* label, const char* description, const char* key) {
    bool on = NightLighting::TesterOption(key);
    if (ApexUi::SwitchRow(label, &on, description, ApexUi::BoolDefault(true))) NightLighting::SetTesterOption(key, on);
}
void TesterValueRow(const char* label, const std::string& value) {
    if (ApexUi::BeginControlRow(label, nullptr, ImGui::CalcTextSize(value.c_str()).x)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", value.c_str());
        ApexUi::EndControlRow();
    }
}

void DevTesterTab() {
    using TesterToggles::Effect;
    ApexUi::IconNote(IconId::Info, "Switch each ported part off and on in the same scene to compare its frame time and look. Changes apply at once and are saved.");
    const bool night = Find(kNightLighting) && Find(kNightLighting)->IsEnabled();
    DevCard("TesterReadout", IconId::FlaskConical, "Frame time", "Drag the same lamp with a part on and off", true, [] {
        const float now = DragLite::FrameMs(), avg = DragLite::LastDragAvgMs(), worst = DragLite::LastDragMaxMs();
        const int frames = DragLite::LastDragFrames();
        TesterValueRow("Frame time now", now > 0.0f ? std::format("{:.2f} ms", now) : std::string("-"));
        TesterValueRow("Last drag, average frame", frames ? std::format("{:.2f} ms", avg) : I18n::Tr("No drag yet"));
        TesterValueRow("Last drag, worst frame", frames ? std::format("{:.1f} ms", worst) : I18n::Tr("No drag yet"));
        TesterValueRow("Frames in the last drag", frames ? std::to_string(frames) : I18n::Tr("No drag yet"));
        // (Instant: the room-0 solves kept for the GPU relight, against the active lot's ceiling; outdoor_delta.cpp)
        {
            const float gpuMs = NightLighting::InstantGpuMs(); // (was the Lamp lighting card's chip)
            TesterValueRow("GPU time of the last lamp edit", gpuMs >= 0.0f ? std::format("{:.2f} ms", gpuMs) : std::string("-"));
        }
        TesterValueRow("Instant (GPU) kept data", std::format("{:.1f} / {} MB ({})", static_cast<double>(OutdoorDelta::KeptBytes()) / (1 << 20),
                                                               OutdoorDelta::PinnedBudgetBytes() >> 20, OutdoorDelta::KeptRooms()));
        const float actionsW = ApexUi::ButtonWidth("Restore defaults", true);
        if (ApexUi::BeginControlRow("Every switch of this tab", "On, as in the normal build", actionsW)) {
            if (ApexUi::IconTextButton("Restore defaults", IconId::RotateCcw)) {
                TesterToggles::RestoreDefaults();
                for (const char* key : {"luzDeForaPelasAberturas", "luzInternaPelasAberturas", "portasBloqueiamLuz", "mapasDosComodosSuaves"}) NightLighting::SetTesterOption(key, true);
                if (NightLighting::InstantUnavailable().empty()) NightLighting::SetLampMode(1); // Real-time outdoor lamps (the default)
                LevelLightShare::TesterGridsChanged();
                LevelLightShare::RelightAllRooms("Tester defaults");
                ObjectLightBridge::RequestRigRefresh();
            }
            ApexUi::EndControlRow();
        }
    });
    DevCard("TesterLighting", IconId::Lamp, "Lamp light features", "Ported from 2.12.4", night, [] {
        TesterSwitch("Walls shade ground and curbs", "Lot grass, decks, paths, curbs, stairs and low fences behind a wall stay dark", TesterToggles::groundShade, Effect::None);
        TesterSwitch("Buildings block light on trees and objects", "Trees, bushes and objects behind a building take no garden lamp light", TesterToggles::rigBuildingBlock, Effect::Rigs);
        TesterOptionSwitch("Outdoor light through openings", "Garden lamps light rooms through doors, windows and arches", "luzDeForaPelasAberturas");
        TesterOptionSwitch("Indoor light through openings", "Lit rooms shine through arches and windows onto the garden and the next room", "luzInternaPelasAberturas");
        TesterSwitch("Roofed rooms take lamps from the story below", "A house on a foundation takes the garden posts beside it", TesterToggles::roofedFromBelow, Effect::Rooms);
        TesterOptionSwitch("Doors block light", "Closed doors stop lamp light; windows, arches and glass doors let it through", "portasBloqueiamLuz");
        bool instant = NightLighting::LampMode() == 1;
        if (ApexUi::SwitchRow("Real-time outdoor lamps", &instant, "Lamp lighting set to Instant, as on the Performance page", ApexUi::BoolDefault(true)))
            NightLighting::SetLampMode(instant ? 1 : 0);
    });
    DevCard("TesterFixes", IconId::Wrench, "Fixes", "Ported from 2.12.4", night, [] {
        TesterSwitch("Disabled lamps fix", "Lamps a player disabled no longer light nearby objects", TesterToggles::disabledLampFix, Effect::Rigs);
        TesterSwitch("Foliage by day fix", "Outdoor lamps no longer light foliage by day", TesterToggles::foliageDayFix, Effect::None);
        TesterSwitch("Colonnades on a foundation fix", "Garden lamps reach colonnades and porches on a foundation", TesterToggles::colonnadeFix, Effect::Grids);
        TesterSwitch("Lamps through arches on indoor objects", "An object inside an arcade keeps a garden lamp's dim light", TesterToggles::openingLampCut, Effect::Rigs);
    });
    DevCard("TesterSoft", IconId::Blend, "Soft light", "Ported from 2.12.4", night, [] {
        TesterSwitch("Soft edges from the lamp's size", "Openings, wall ends and balcony edges cast a penumbra as wide as Shadow softness", Penumbra::g_on, Effect::Rooms);
        TesterOptionSwitch("Smooth light maps", "Lamp light in rooms without blocks, bands or rings", "mapasDosComodosSuaves");
        TesterSwitch("Fade at the light cut", "A lamp's light fades out instead of ending in a ring", TesterToggles::smoothCut, Effect::None);
        TesterSwitch("Dither the light maps", "A fine grain instead of 8-bit bands", TesterToggles::smoothDither, Effect::None);
        TesterSwitch("Smooth light map reads", "Room light maps are read as a smooth curve instead of texel steps", TesterToggles::smoothBSpline, Effect::None);
        TesterSwitch("Soft ground shade", "The shade of walls on lot ground has soft edges, without texel steps", TesterToggles::groundSoftEdges, Effect::None);
        TesterSwitch("Ground shade on the GPU", "The shade of walls on the ground follows a dragged lamp at once; off, it is built on a worker thread", TesterToggles::groundShadeGpu, Effect::None);
    });
    DevCard("TesterDrag", IconId::Gauge, "While a lamp is dragged", "Each measure that keeps a drag smooth", night, [] {
        TesterSwitch("Classic: relight only after release", "A dragged lamp's rooms are solved once, after it is let go", TesterToggles::classicAfterRelease, Effect::None);
        TesterSwitch("Classic: show all floors together", "After a lamp edit every floor shows its new light in the same frame", TesterToggles::classicTogether, Effect::None);
        TesterSwitch("Defer extra room sends", "Rooms lit through openings or from another story update once the lamp stops", TesterToggles::dragDeferSends, Effect::None);
        TesterSwitch("Hold rooms solved moments ago", "A room is solved again at most every 400 ms while dragging", TesterToggles::dragRepickThrottle, Effect::None);
        TesterSwitch("Spread the update after the stop", "The rooms that waited take at most 3.5 ms of each frame", TesterToggles::dragSpreadCap, Effect::None);
        TesterSwitch("Keep the terrain rebuild idle", "At night the moved lamps relight the ground locally", TesterToggles::dragTerrainIdle, Effect::None);
        TesterSwitch("Slower lamp refresh while dragging", "Lamp lists and ground light refresh 4 times a second", TesterToggles::dragSlowRefresh, Effect::None);
        TesterSwitch("Fast own-room relight after edits", "The lamp's own rooms update at full speed; only the rooms around it are spread", TesterToggles::fastOwnRelight, Effect::None);
        TesterSwitch("Relight when the lamp is let go", "Releasing the mouse button ends a lamp drag at once, without the 0.4 s wait", TesterToggles::dragLetGo, Effect::None);
        TesterSwitch("Show the lamp's room as soon as it is solved", "Each room around it keeps its light until its own update ends", TesterToggles::ownRoomAtOnce, Effect::None);
        TesterSwitch("Furniture changes with its room", "After any lamp edit, objects keep their light until their room shows the new light", TesterToggles::furnitureWithRoom, Effect::None);
    });
    DevCard("TesterPerf", IconId::SlidersHorizontal, "Per-frame work", "Caches and filters with the same result", true, [] {
        TesterSwitch("Story grid memo", "A story's walls are looked up once per frame", TesterToggles::gridMemo, Effect::None);
        TesterSwitch("Re-issued draw filter", "Only observers run for draws drawn again", PerfToggles::ReissueFilter, Effect::None);
        TesterSwitch("Follow bound shaders", "Shader reads answered without asking the device", PerfToggles::FollowBoundShaders, Effect::None);
        TesterSwitch("Follow bound textures", "Texture reads answered without asking the device", PerfToggles::FollowBoundTextures, Effect::None);
        TesterSwitch("Sampled dispatch timing", "Developer timing measures one call in 16", PerfToggles::SampledDispatchTiming, Effect::None);
        TesterSwitch("Shader precompile answer", "Kept once every job is done", PerfToggles::PrecompileAnswerCache, Effect::None);
        TesterSwitch("Ambient shadows shader cache", "The last shader's answer is kept", PerfToggles::AoLastShaderCache, Effect::None);
        TesterSwitch("Gradient correction front cache", "Shader copies found without a lock", PerfToggles::SceneDitherFrontCache, Effect::None);
        TesterSwitch("Night Lights shader facts", "One lookup per pixel shader change", PerfToggles::NightLightingPsFacts, Effect::None);
        TesterSwitch("Rig mode once per draw", "Read once instead of at every check", PerfToggles::RigModeOncePerDraw, Effect::None);
        TesterSwitch("Indoor object sampler scan", "Only declared samplers are checked", PerfToggles::IndoorSamplerScan, Effect::None);
        TesterSwitch("Writable packages' file lists", "Kept while their counted writes do not change", PerfToggles::KeyListCountedPackages, Effect::None);
        TesterSwitch("Room record lookup cache", "Kept while no room record changed", PerfToggles::SolveInfoCache, Effect::None);
        TesterSwitch("Window light channel memo", "Asked once per sample batch", PerfToggles::WindowChannelMemo, Effect::None);
        TesterSwitch("Paced relight at rest", "With the camera still, room lighting gives way when frames run long", PerfToggles::SteadyRoomPacing, Effect::None);
        TesterSwitch("Paced relight while moving", "After a load or a lamp switch, at the pace the frame rate allows", PerfToggles::MotionPacedRaise, Effect::None);
    });
}

void DeveloperPage() {
    const toml::table preferencesBefore = DeveloperSettings::Capture();
    toml::table profilerBefore; FrameProfiler::SaveToToml(profilerBefore);
    ApexUi::PageTitle("Developer", "Inspect a problem, collect evidence and compare the result");
    static int tab = 0;
    constexpr const char* labels[] = {"Lighting", "Performance", "Captures", "Visual effects", "Translations", "Tester"};
    ApexUi::TabBar("##DeveloperTabs", &tab, labels, 6); // (no icons: as every other tab bar)
    if (tab == 0) DevLightingTab();
    else if (tab == 1) DevProfilerTab();
    else if (tab == 2) {
        ApexUi::IconNote(IconId::Info, "Captures go into the current report. Profiler measurements are saved separately.");
        RefreshReports();
        ReportCard();
        ReportCaptureCard();
        FeatureCard("FrameCapture", IconId::Camera, "Capture two drawn frames", "Save two frames of rendering operations for detailed investigation.");
        ReportListCard();
    } else if (tab == 3) DevDebugViewsTab();
    else if (tab == 5) DevTesterTab();
    else {
        ApexUi::IconNote(IconId::Info, "Open the affected screens in the language you want to check. Save the missing-text list and placeholder errors to the log.");
        DevCard("TranslationReview", IconId::Type, "Review translations", "Collect missing text while visiting menu screens", true, [] {
            LanguageRow();
            const std::string missing = std::to_string(I18n::MissingCount());
            if (ApexUi::BeginControlRow("Missing translations", nullptr, ImGui::CalcTextSize(missing.c_str()).x)) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", missing.c_str());
                ApexUi::EndControlRow();
            }
            const float actionsW = ApexUi::ButtonWidth("Clear collected data", true) + ImGui::GetStyle().ItemSpacing.x + ApexUi::ButtonWidth("Write the list to the log", true);
            if (ApexUi::BeginControlRow("Collected issues", "Save the current list before clearing it", actionsW)) {
                if (ApexUi::IconTextButton("Clear collected data", IconId::RotateCcw)) I18n::ClearMissing();
                ImGui::SameLine();
                if (ApexUi::IconTextButton("Write the list to the log", IconId::Save, nullptr, ButtonKind::Primary)) LOG_INFO("[I18n] Texts without a translation:\n" + I18n::MissingList(4000));
                ApexUi::EndControlRow();
            }
        });
        DevCard("MissingText", IconId::ListChecks, "Missing text", "Collected from the menu", true, [] {
            static ImGuiTextFilter filter;
            filter.Draw(I18n::Tr("Filter collected text"), ImGui::GetContentRegionAvail().x);
            if (I18n::MissingCount()) {
                const std::string list = I18n::MissingList(4000);
                bool found = false;
                for (const char* line = list.c_str(); *line;) {
                    const char* end = std::strchr(line, '\n');
                    if (!end) end = line + std::strlen(line);
                    if (filter.PassFilter(line, end)) { ImGui::TextWrapped("%.*s", static_cast<int>(end - line), line); found = true; }
                    line = *end ? end + 1 : end;
                }
                if (!found) ApexUi::MutedText("No collected text matches this filter");
            } else ApexUi::MutedText("No missing text collected. Visit menu screens to begin.");
        });
        DevCard("PlaceholderChecks", IconId::Scan, "Placeholder checks", "Formatting arguments must match across languages", true, [] {
            const std::string problems = I18n::PlaceholderProblems();
            if (problems.empty()) ApexUi::MutedText("No placeholder errors found");
            else {
                ApexUi::IconNote(IconId::TriangleAlert, "Translation argument errors", VioletTheme::kWarning);
                ImGui::TextWrapped("%s", problems.c_str());
            }
        });
    }
    toml::table profilerAfter; FrameProfiler::SaveToToml(profilerAfter);
    if (preferencesBefore != DeveloperSettings::Capture() || profilerBefore != profilerAfter) ApexConfig::RequestSave();
}

// ---- System > Settings ----

// Fixed steps instead of a slider: a slider would move under the mouse while the text it resizes grows
void TextSizeRow() {
    static constexpr float kSizes[] = {0.8f, 0.9f, 1.0f, 1.15f, 1.3f, 1.5f, 1.75f, 2.0f};
    static constexpr const char* kSizeNames[] = {"80%", "90%", "100%", "115%", "130%", "150%", "175%", "200%"};
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    int current = 0;
    for (int i = 0; i < IM_COUNTOF(kSizes); i++)
        if (std::fabs(kSizes[i] - ui.fontScale) < std::fabs(kSizes[current] - ui.fontScale)) current = i;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float stepW = ApexUi::ButtonWidth("##TextSmaller", true); // (icon-only buttons, as wide as each other)
    // (the stepper fills the shared control column: - at its start, + at its end, the size centred between)
    const float column = ApexUi::ControlColumnWidth();
    const float valueW = std::fmax(ImGui::CalcTextSize("200%").x + 2.0f * ApexUi::kSpace1 * ApexUi::Unit(), column - 2.0f * stepW - 2.0f * gap);
    // (back to 100% is the row's own Reset, as on every other row with a default)
    ImGui::PushID("TextSize");
    ApexUi::SetNextRowDefault(kSizes[current] != 1.0f);
    if (!ApexUi::BeginControlRow("Text size", "Makes the whole menu bigger or smaller", 2.0f * stepW + valueW + 2.0f * gap)) { ImGui::PopID(); return; }
    if (ApexUi::ControlRowReset()) {
        ui.fontScale = 1.0f;
        ApexConfig::SetUi(ui);
    }
    ImGui::BeginDisabled(current == 0);
    if (ApexUi::IconTextButton("##TextSmaller", IconId::Minus, "Smaller")) {
        ui.fontScale = kSizes[current - 1];
        ApexConfig::SetUi(ui);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    {
        // The current size, centred between - and +
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetFrameHeight();
        ImGui::Dummy(ImVec2(valueW, h));
        const ImVec2 ts = ImGui::CalcTextSize(kSizeNames[current]);
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + (valueW - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), kSizeNames[current]);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(current == IM_COUNTOF(kSizes) - 1);
    if (ApexUi::IconTextButton("##TextLarger", IconId::Plus, "Larger")) {
        ui.fontScale = kSizes[current + 1];
        ApexConfig::SetUi(ui);
    }
    ImGui::EndDisabled();
    ApexUi::EndControlRow();
    ImGui::PopID();
}

// Menu language: Automatic (Windows' display language), then every language by its own name in its own script
// (English, Português, ..., 日本語, 한국어, 简体中文, 繁體中文, ไทย), in I18n::Lang order; the list scrolls
void LanguageRow() {
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    // Copies on the heap: the widget looks every label up, and a native name is never a key to translate (a literal
    // without an entry would be listed as a missing translation in the development build)
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (int l = 0; l < static_cast<int>(I18n::Lang::Count); l++) v.emplace_back(I18n::NativeName(static_cast<I18n::Lang>(l)));
        return v;
    }();
    const std::string automatic = I18n::Trf("Automatic ({})", I18n::NativeName(I18n::SystemLanguage()));
    std::vector<const char*> labels;
    labels.reserve(names.size() + 1);
    labels.push_back(automatic.c_str());
    for (const std::string& n : names) labels.push_back(n.c_str());
    const int count = static_cast<int>(labels.size());
    int current = std::clamp(ui.language + 1, 0, count - 1); // -1 automatic -> 0
    ApexUi::SetChangeReporting(false); // a menu preference, not part of the undoable state
    if (ApexUi::SelectRow("Language", "The language of this menu", "##Language", &current, labels.data(), count, 220.0f, 0)) {
        ui.language = current - 1;
        ApexConfig::SetUi(ui);
    }
    // The open list shows Japanese, Korean, Chinese and Thai names: their fonts are merged while it is open
    if (ApexUi::SelectRowOpen()) VioletTheme::RequestAllScripts();
    ApexUi::SetChangeReporting(true);
}

// "Saved to <file>" in the current language (the path is found once)
std::string AutosaveHint() {
    static const std::string path = ApexUtil::ToUtf8(ApexPaths::ConfigFile());
    return I18n::Trf("Saved to {}", path);
}

// Every feature back to its defaults (not the menu's preferences), after an inline confirmation;
// the undo toast brings the previous settings back
bool g_confirmResetAll = false;
double g_resetAllArmedAt = 0.0; // the confirming button sits where Reset all was: a double-click does not reach it

void ResetAllRow() {
    static int s_drawn = -1; // (another page or a closed menu in between: the question is over)
    if (const int frame = ImGui::GetFrameCount(); frame - std::exchange(s_drawn, frame) > 1) g_confirmResetAll = false;
    const float resetW = ApexUi::ButtonWidth("Reset all", true), cancelW = ApexUi::ButtonWidth("Cancel##ResetAll", false);
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const char* description = g_confirmResetAll ? "Restore the whole mod? Captures, reports and saved presets will stay"
                                                : "Restore features, colors, menu preferences and shortcuts. Saved files stay";
    if (!ApexUi::BeginControlRow("Reset all settings", description, g_confirmResetAll ? resetW + gap + cancelW : resetW)) return;
    if (!g_confirmResetAll) {
        ImGui::BeginDisabled(Loading());
        if (ApexUi::IconTextButton("Reset all", IconId::RotateCcw)) { g_confirmResetAll = true; g_resetAllArmedAt = ImGui::GetTime(); }
        ImGui::EndDisabled();
    } else {
        // (Cancel first, the committing action last, as in every confirmation)
        if (ApexUi::TextButton("Cancel##ResetAll")) g_confirmResetAll = false;
        ImGui::SameLine();
        if (ApexUi::IconTextButton("Reset all##Confirm", IconId::RotateCcw, nullptr, ButtonKind::Danger) &&
            ImGui::GetTime() - g_resetAllArmedAt > ImGui::GetIO().MouseDoubleClickTime) {
            toml::table before, defaults;
            ApexConfig::CaptureFeatureState(before);
            ApexConfig::DefaultFeatureState(defaults);
            const auto previousUi = ApexConfig::GetUi();
            ApplyFeatureStateForgetting(defaults);
            ApexConfig::UiSettings uiDefaults;
            uiDefaults.startProfileDone = previousUi.startProfileDone; // the welcome is not repeated
            uiDefaults.changelogSeen = previousUi.changelogSeen; // nor the What's new dot
            uiDefaults.newRowsSeen = previousUi.newRowsSeen; // nor the "New" chips
            uiDefaults.testBuildSeen = previousUi.testBuildSeen;
            uiDefaults.roomToSaveAsked = previousUi.roomToSaveAsked; // nor the Room to save question
            uiDefaults.s3ppSpinAsked = previousUi.s3ppSpinAsked; // nor the Sims 3 Performance Patch one
            ApexConfig::SetUi(uiDefaults);
            Screen::ResetDefaults(); // System > Display (not part of the undo: a device reset follows)
            OverviewRestore::Forget(OverviewRestore::Scope::Display); // (its switch has nothing to put back)
            LOG_INFO("[Menu] All settings reset to their defaults");
            ShowToast(I18n::Tr("All settings reset"), std::move(before), "All settings reset");
            g_toast.restoreUi = true;
            g_toast.undoUi = previousUi;
            g_confirmResetAll = false;
        }
    }
    ApexUi::EndControlRow();
}

void SaveRow() {
    if (!ApexUi::BeginControlRow("Save settings", "Changes also save by themselves after a second", ApexUi::ButtonWidth("Save now", true))) return;
    const std::string hint = AutosaveHint();
    if (ApexUi::IconTextButton("Save now", IconId::Save, hint.c_str())) ApexConfig::Save();
    ApexUi::EndControlRow();
}

// A status row: label on the left, the value (muted, after an optional small icon; translated) on the right
void InfoRow(const char* label, const std::string& english, IconId icon = IconId::None, unsigned iconRgb = VioletTheme::kTextMuted) {
    const std::string value(I18n::Tr(std::string_view(english)));
    const float u = ApexUi::Unit();
    const float is = ApexUi::kIconSmall * u, ig = 6.0f * u;
    const bool withIcon = icon != IconId::None;
    const float valueW = ImGui::CalcTextSize(value.c_str()).x + (withIcon ? is + ig : 0.0f);
    if (!ApexUi::BeginControlRow(label, nullptr, std::min(valueW, ImGui::GetContentRegionAvail().x * 0.6f))) return;
    if (withIcon) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetFrameHeight();
        ImGui::Dummy(ImVec2(is, h));
        ApexUi::DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(p.x, p.y + (h - is) * 0.5f), is, ImGui::GetColorU32(Col(iconRgb)));
        ImGui::SameLine(0.0f, ig);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopStyleColor();
    ApexUi::EndControlRow();
}

void CreditLine(const char* text) {
    if (ApexUi::FilterActive()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextSoft));
    ImGui::TextWrapped("%s", I18n::Tr(text));
    ImGui::PopStyleColor();
}

bool g_developerConfirmRequested = false;
toml::table g_developerPendingProfile;
std::string g_developerPendingProfileName;
void DeveloperModeRow() {
    if (!kDevToolsBuild) return; // the players' build has no developer tools
    auto ui = ApexConfig::GetUi();
    bool enabled = ui.developerMode;
    if (ApexUi::SwitchRow("Enable developer mode", &enabled, "Advanced tools for testing and diagnostics. Requires restarting the game", false)) {
        if (enabled) { g_developerPendingProfile = {}; g_developerPendingProfileName.clear(); g_developerConfirmRequested = true; }
        else { ui.developerMode = false; ApexConfig::SetUi(ui); }
    }
    if (ui.developerMode != !kPublicBuild.load(std::memory_order_relaxed))
        ApexUi::IconNote(IconId::Info, "Restart the game to apply the developer mode change");
}
void DeveloperConfirmation() {
    if (g_developerConfirmRequested) {
        ImGui::OpenPopup("DeveloperModeConfirmation");
        g_developerConfirmRequested = false;
    }
    if (ApexUi::BeginModal("DeveloperModeConfirmation", ApexUi::kModalNarrow)) {
        ApexUi::CardHeader(IconId::TriangleAlert, "Enable developer mode?", "Use these tools only when you need to investigate a problem", nullptr, nullptr);
        ApexUi::CardDivider();
        ApexUi::MutedText("Diagnostic views can temporarily change the image. Measurements and extra checks can reduce performance while running.");
        ApexUi::MutedText("Captures and reports may contain your settings, local file paths and details about the current game session. Review them before sharing. Nothing is sent automatically.");
        ApexUi::MutedText("Restart the game after confirming. Measurements and recordings will not start automatically when you load a preset.");
        {
            const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
            const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Cancel", false), ApexUi::ButtonWidth("Enable developer mode", true));
            if (ApexUi::TextButton("Cancel")) { g_developerPendingProfile = {}; ImGui::CloseCurrentPopup(); }
            ApexUi::ModalLastAction(ApexUi::ButtonWidth("Enable developer mode", true), oneRow);
            if (ApexUi::IconTextButton("Enable developer mode", IconId::Wrench, nullptr, ButtonKind::Primary)) {
                toml::table before; ApexConfig::CaptureFeatureState(before);
                auto ui = ApexConfig::GetUi(); ui.developerMode = true; ApexConfig::SetUi(ui);
                if (!g_developerPendingProfile.empty()) {
                    ApplyFeatureStateForgetting(g_developerPendingProfile);
                    ShowToast(I18n::Trf("{} applied", g_developerPendingProfileName), std::move(before), "Profile loaded: " + g_developerPendingProfileName);
                    g_developerPendingProfile = {};
                }
                ImGui::CloseCurrentPopup();
            }
        } // restore the frame style before EndPopup checks its stack
        ImGui::EndPopup();
    }
}

void MenuTab() {
    ImGui::PushID("Menu");
    if (ApexUi::BeginCard("##Card")) {
        // (the tab is its title: no header repeating it)
        ApexUi::OpenIconColumn();
        LanguageRow();
        TextSizeRow();
        {
            ApexUi::SetChangeReporting(false); // menu preferences, not part of the undoable state
            ApexConfig::UiSettings ui = ApexConfig::GetUi();
            if (ApexUi::SwitchRow("Startup menu hint", &ui.startNote, "Shows the menu shortcut when the game starts", true))
                ApexConfig::SetUi(ui); // [ui] start_note
            bool labels = !ui.sidebarCollapsed;
            if (ApexUi::SwitchRow("Show the sidebar labels", &labels, "Off: icons alone, with more room for the pages", true)) {
                ui.sidebarCollapsed = !labels;
                ApexConfig::SetUi(ui); // [ui] sidebar_collapsed
            }
            ApexUi::SetChangeReporting(true);
        }
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Maintenance")) {
        ApexUi::CardHeader(IconId::Wrench, "Saving, reset and recovery", nullptr, nullptr, nullptr); // (not "Settings": the page's own name)
        ApexUi::CardDivider();
        SaveRow();
        DeveloperModeRow();
        ResetAllRow();
        RecoveryRow();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- Presets: library, portable sharing and native dialogs ----

struct ProfileItem {
    std::string name;
    IconId icon = IconId::Bookmark;
    unsigned parts = 0; // what the file has (ApexConfig::ProfilePartsOf)
    int builtin = -1;   // ApexPresets index (shipped with the mod, no file, cannot be deleted); -1 = a file in the Profiles folder
    toml::table state;  // as read, for the "Applied" chip
    bool applied = false; // its parts match the current setup (PresetMatches)
    std::vector<std::pair<unsigned, toml::table>> byPart = {}; // its state, part by part
    unsigned same = 0;    // the parts whose every value equals the current setup's
    std::string Key() const { return builtin >= 0 ? std::format("#builtin{}", builtin) : name; } // file names cannot contain '#'
};
struct ProfilesState {
    char name[ApexConfig::kProfileNameMax + 1] = {};
    IconId icon = IconId::Bookmark;
    std::vector<ProfileItem> list;
    bool listDirty = true;
    unsigned saveParts = ApexConfig::kProfilePartsAll & ~ApexConfig::kPartsOptIn; // what "Save" writes (shortcuts and capture options: only when picked)
    std::string message; // the result of the last action
    bool messageError = false;
    std::string confirmDelete;  // a profile waiting for "Delete?"
    std::string confirmUpdate;  // a profile waiting for "Update with current setup?"
    std::string appliedKey;     // the last preset applied this session (Key()) and the parts applied
    unsigned appliedParts = 0;
    double matchedAt = -1.0;    // when the "Applied" chips were last computed; < 0 = now
    std::string confirmReplace; // a name that exists, waiting for "Replace?"
    std::string loading;        // a profile whose parts are being picked before "Load"
    unsigned loadParts = 0;
    double applyOpenedAt = 0.0;
    enum Dialog { None, Save, Import, Export, Apply, Exported } dialog = None; // the page shown: the library, or one of its flows (Apply: a preset's own page)
    bool focusName = false;
    bool focusBack = false, focusTile = false; // the keyboard: at a flow's way back, and on the preset it came from
    std::string open;           // Apply: its preset (Key())
    std::wstring exportedPath;  // Exported: the file just written
    bool scrollTop = false;     // a flow opens at its top
    unsigned importSame = 0;    // Import: the parts of the file equal to the current setup
    bool openDialog = false, applyAfterImport = false, downloadPacks = true; // downloadPacks: the import's "Download them now"
    ApexConfig::ProfileImport imported;
    toml::table exportState;
    std::wstring importPath;
    unsigned available = 0;
    ProfileItem selected;
    int exportSource = 0;
    bool withMyShaders = false; // Export: "Include my own .fx files"
    int myShaderFiles = -1;     // the player's shader files the export source's look uses (-1 = not counted yet)
};
ProfilesState g_profiles;
struct ProfilePickerResult { bool save=false; std::wstring path; HRESULT status=S_OK; };
std::mutex g_profilePickerLock;
std::optional<ProfilePickerResult> g_profilePickerResult;
std::atomic<bool> g_profilePickerBusy{false};

void PickProfileFile(bool save, bool withLut, std::string name) {
    if(g_profilePickerBusy.exchange(true)) return;
    if(!HookGuard::StartDetached("Profiles: file dialog", [save,withLut,name=std::move(name)] {
        ProfilePickerResult result; result.save=save;
        struct Finish {
            ProfilePickerResult& result;
            ~Finish() {std::lock_guard<std::mutex> lock(g_profilePickerLock); g_profilePickerResult=std::move(result); g_profilePickerBusy=false;}
        } finish{result};
        result.status=E_FAIL;
        const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(SUCCEEDED(com)) {
            IFileDialog* dialog=nullptr;
            result.status=CoCreateInstance(save?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
            if(SUCCEEDED(result.status)) {
                const auto label=ApexUtil::ToWide(I18n::Tr("Presets"));
                const COMDLG_FILTERSPEC types[]={{label.c_str(),save?(withLut?L"*.zip":L"*.toml"):L"*.zip;*.toml"}};
                dialog->SetFileTypes(1,types);
                DWORD options=0; dialog->GetOptions(&options);
                dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|(save?(FOS_OVERWRITEPROMPT|FOS_STRICTFILETYPES):FOS_FILEMUSTEXIST));
                if(save) {
                    dialog->SetDefaultExtension(withLut?L"zip":L"toml");
                    const auto file=ApexUtil::ToWide(name)+(withLut?L".zip":L".toml"); dialog->SetFileName(file.c_str());
                }
                result.status=dialog->Show(nullptr);
                if(SUCCEEDED(result.status)) {
                    IShellItem* item=nullptr;
                    result.status=dialog->GetResult(&item);
                    if(SUCCEEDED(result.status)) {
                        PWSTR path=nullptr; result.status=item->GetDisplayName(SIGDN_FILESYSPATH,&path);
                        if(SUCCEEDED(result.status)) {result.path=path; CoTaskMemFree(path);} item->Release();
                    }
                }
                dialog->Release();
            }
            CoUninitialize();
        } else result.status=com;
    })) g_profilePickerBusy=false;
}

// ---- Welcome page: a new installation's first menu open offers a built-in profile to start with. Shown once: the first
// draw sets [ui] start_profile_done; it stays on screen this session until answered or another page is opened. When an
// Attention item applies, a second step ("Before you play") lists them after the profile choice. ----
int g_welcomeState = -1;                     // -1 not decided yet, 0 not shown, 1 profile step, 2 Before you play
// (the welcome applies a profile when it is clicked: see g_welcomePreviewed)
bool WelcomeActive() {
    if (g_welcomeState < 0) g_welcomeState = ApexConfig::GetUi().startProfileDone ? 0 : 1;
    return g_welcomeState >= 1;
}
void FinishWelcomePreview(); // below, with the welcome's profile preview
void HideWelcome() {
    FinishWelcomePreview(); // leaving through the sidebar keeps a previewed profile, with Undo
    g_welcomeState = 0;
}

// Only letters, digits, space, - and _ can be typed (the file name is the profile name)
int ProfileNameFilter(ImGuiInputTextCallbackData* data) {
    const ImWchar c = data->EventChar;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
    return ok ? 0 : 1;
}

void ProfileMessage(const std::string& text, bool error) {
    g_profiles.message = text;
    g_profiles.messageError = error;
}

// "Night Lights, Color, Window mode" in the menu's language
std::string ProfilePartsText(unsigned parts) {
    std::string s;
    for (int i = 0; i < ApexConfig::kProfilePartCount; i++)
        if (parts & (1u << i)) {
            if (!s.empty()) s += ", ";
            s += I18n::Tr(ApexConfig::ProfilePartName(i));
        }
    return s;
}

// The order the parts are shown in is independent of the stable category bits
constexpr int kPartOrder[] = {0, 11, 1, 10, 7, 2, 3, 5, 6, 9, 8};
constexpr IconId kPartIcons[] = {IconId::MoonStar, IconId::CloudSun, IconId::Palette, IconId::SwatchBook, IconId::Contrast, IconId::Aperture,
                                 IconId::Spline, IconId::Gauge, IconId::Keyboard, IconId::Camera, IconId::Wrench};
constexpr unsigned kPartsExtra = ApexConfig::kPartsOptIn | ApexConfig::kPartDeveloper; // off until asked for

// A preset as a ring: a segment per part it has, lit where the setup now is the same; its icon inside
void DrawPresetRing(ImVec2 centre, float radius, IconId icon, unsigned parts, unsigned same, bool lit) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float u = ApexUi::Unit(), thick = std::fmax(2.0f * u, radius * 0.12f), r = radius - thick * 0.5f;
    int n = 0, at = 0;
    for (int i : kPartOrder) n += (parts & ~kPartsExtra) >> i & 1;
    dl->AddCircleFilled(centre, radius - thick - 2.0f * u, ImGui::GetColorU32(Col(lit ? VioletTheme::kAccentSoft : VioletTheme::kFieldBg)), 48);
    const float step = 2.0f * IM_PI / static_cast<float>(std::max(n, 1)), gap = n > 1 ? 4.0f * u / r + thick / r * 0.35f : 0.0f;
    for (int i : kPartOrder) {
        if (!((parts & ~kPartsExtra) >> i & 1)) continue;
        const float from = -0.5f * IM_PI + step * static_cast<float>(at++);
        dl->PathArcTo(centre, r, from + gap * 0.5f, from + step - gap * 0.5f, 24);
        dl->PathStroke(ImGui::GetColorU32(Col(same >> i & 1 ? VioletTheme::kAccent : VioletTheme::kInputBorder)), 0, thick);
    }
    if (n == 0) dl->AddCircle(centre, r, ImGui::GetColorU32(Col(VioletTheme::kInputBorder)), 48, thick);
    const float is = std::floor(radius * 0.82f);
    ApexUi::DrawIcon(dl, icon, ImVec2(centre.x - is * 0.5f, centre.y - is * 0.5f), is, ImGui::GetColorU32(Col(lit ? VioletTheme::kAccentText : VioletTheme::kTextSoft)));
}

// The parts of a preset, two to a line (one when a translation needs the room): icon, name, a switch. same: the parts equal
// to the setup now, said under the name (compare false: nothing to compare with)
void PartRows(const char* id, unsigned* parts, unsigned available, unsigned same, bool compare) {
    ImGui::PushID(id);
    const float u = ApexUi::Unit(), gutter = 40.0f * u, lead = ApexUi::IconColumn(); // (their icons stand in the card's icon column)
    if (lead > 0.0f) ImGui::Unindent(lead);
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 sw = ApexUi::ToggleSwitchSize();
    float longest = 0.0f;
    for (int i : kPartOrder)
        if (available >> i & 1) longest = std::max(longest, ImGui::CalcTextSize(I18n::Tr(ApexConfig::ProfilePartName(i))).x);
    const int columns = w >= 2.0f * (longest + sw.x + 64.0f * u) + gutter ? 2 : 1;
    const float width = columns == 2 ? std::floor((w - gutter) * 0.5f) : w;
    const float smallH = compare ? VioletTheme::BaseFontSize() * ApexUi::kSmallScale + 5.0f * u : 0.0f, lineH = ImGui::GetTextLineHeight();
    const float height = std::max(40.0f * u, lineH + smallH + 14.0f * u);
    int shown = 0;
    for (int index = 0; index < IM_COUNTOF(kPartOrder); ++index) {
        const int i = kPartOrder[index];
        const unsigned bit = 1u << i;
        if (!(available & bit)) continue;
        ImGui::PushID(i);
        if (shown++ % columns) ImGui::SameLine(0.0f, gutter);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##Part", ImVec2(width, height), ImGuiButtonFlags_EnableNav)) *parts ^= bit;
        const bool hovered = ImGui::IsItemHovered(), on = (*parts & bit) != 0;
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
        const float over = ApexUi::Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float pad = 8.0f * u, is = ApexUi::kIconMedium * u, box = ApexUi::kRowIconBox * u, x = p.x + box + ApexUi::kSpace3 * u, cy = p.y + height * 0.5f;
        if (over > 0.0f) dl->AddRectFilled(ImVec2(p.x - pad, p.y), ImVec2(p.x + width + pad, p.y + height), ImGui::GetColorU32(Col(VioletTheme::kText, 0.035f * over)), VioletTheme::kRadiusControl * u);
        ApexUi::DrawIcon(dl, kPartIcons[index], ImVec2(p.x + (box - is) * 0.5f, cy - is * 0.5f), is, ImGui::GetColorU32(Col(on ? VioletTheme::kTextSoft : VioletTheme::kTextFaint)));
        const float y = cy - (lineH + smallH) * 0.5f;
        dl->AddText(ImVec2(x, y), ImGui::GetColorU32(Col(on ? VioletTheme::kText : VioletTheme::kTextMuted)), I18n::Tr(ApexConfig::ProfilePartName(i)));
        if (compare) {
            const bool equal = (same & bit) != 0;
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
            dl->AddText(ImVec2(x, y + lineH + 2.0f * u), ImGui::GetColorU32(Col(on && !equal ? VioletTheme::kAccentText : VioletTheme::kTextMuted)),
                        I18n::Tr(equal ? "Same as now" : on ? "Changes your setup" : "Left as it is"));
            ImGui::PopFont();
        }
        ApexUi::DrawSwitch(dl, ImVec2(p.x + width - sw.x, cy - sw.y * 0.5f), ImGui::GetItemID() + 1, on, over);
        ImGui::PopID();
    }
    if (lead > 0.0f) ImGui::Indent(lead);
    ImGui::PopID();
}
// The parts everyone uses in one card, the ones to ask for (shortcuts, capture, developer) folded under it
void PartsCard(const char* title, const char* subtitle, unsigned same, bool compare) {
    auto& s = g_profiles;
    if (ApexUi::BeginCard("##Parts")) {
        ApexUi::CardHeader(IconId::Layers, title, subtitle, nullptr, nullptr);
        ApexUi::CardDivider();
        PartRows("Main", &s.saveParts, s.available & ~kPartsExtra, same, compare);
        if (const unsigned extra = s.available & kPartsExtra) {
            const int on = std::popcount(s.saveParts & extra);
            if (ApexUi::BeginAdvanced("##Extras", "Extras", on ? I18n::Trf("{} included", on).c_str() : I18n::Tr("Not included"), on > 0)) {
                PartRows("Extra", &s.saveParts, extra, same, compare);
                ApexUi::EndAdvanced();
            }
        }
    }
    ApexUi::EndCard();
}

// Opens the Profiles folder in Explorer (to copy profiles to another PC or share them), on a short-lived thread
void OpenProfilesFolder() {
    ApexConfig::EnsureProfilesDirectory();
    HookGuard::StartDetached("Menu: open the Profiles folder", [] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const std::wstring dir = ApexConfig::ProfilesFolder();
        const HINSTANCE r = ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(r) <= 32) LOG_WARNING(std::format("[Menu] Could not open the Profiles folder ({})", reinterpret_cast<INT_PTR>(r)));
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

void SaveProfileNow(const std::string& name) {
    std::string err;
    if (ApexConfig::SaveProfile(name, g_profiles.saveParts, &err, ApexUi::IconName(g_profiles.icon))) {
        ProfileMessage(I18n::Trf("Saved \"{}\"", name), false);
        g_profiles.name[0] = '\0';
    } else {
        ProfileMessage(I18n::Trf("Could not save \"{}\": {}", name, err), true);
    }
    g_profiles.confirmReplace.clear();
    g_profiles.listDirty = true;
}

// name: the file's name or a built-in profile's English name (log); shown: as the menu shows it; key: ProfileItem::Key()
void ApplyProfileState(const std::string& name, const std::string& shown, const std::string& key, toml::table state, unsigned parts) {
    ApexConfig::KeepProfileParts(state, parts);
    if (!kDevToolsBuild) state.erase("developer"); // the players' build: a profile's developer part is not asked about
    if (const auto* d = state["developer"].as_table(); d && (*d)["enabled"].value_or(true) && !ApexConfig::GetUi().developerMode) {
        g_developerPendingProfile = std::move(state);
        g_developerPendingProfileName = name;
        g_developerConfirmRequested = true;
        return;
    }
    toml::table before;
    ApexConfig::CaptureFeatureState(before);
    ApplyFeatureStateForgetting(state);
    LOG_INFO(std::format("[Menu] Profile loaded: {} (parts {:#x})", name, parts));
    ProfileMessage(I18n::Trf("Loaded \"{}\"", shown), false);
    ShowToast(I18n::Trf("{} applied", shown), std::move(before), "Profile loaded: " + name);
    g_profiles.appliedKey = key;
    g_profiles.appliedParts = parts;
    g_profiles.matchedAt = -1.0;
}

void LoadProfileNow(const std::string& name, unsigned parts) {
    toml::table state;
    std::string err;
    if (!ApexConfig::ReadProfile(name, state, &err)) {
        ProfileMessage(I18n::Trf("Could not load \"{}\": {}", name, err), true);
        return;
    }
    ApplyProfileState(name, name, name, std::move(state), parts);
}

void LoadBuiltinProfileNow(int index, unsigned parts) {
    const ApexPresets::Preset& preset = ApexPresets::Get(index);
    toml::table state;
    std::string err;
    if (!ApexPresets::Read(index, state, &err)) {
        ProfileMessage(I18n::Trf("Could not load \"{}\": {}", I18n::Tr(preset.name), err), true);
        return;
    }
    ApplyProfileState(preset.name, I18n::Tr(preset.name), std::format("#builtin{}", index), std::move(state), parts);
}

void LoadProfileItem(const ProfileItem& item, unsigned parts) {
    if (item.builtin >= 0) LoadBuiltinProfileNow(item.builtin, parts);
    else LoadProfileNow(item.name, parts);
}

// The preset's name and icon in one card. Stable Lucide names go in the file; enum positions never do.
void NameCard(const char* error) {
    auto& s = g_profiles;
    if (ApexUi::BeginCard("##Name")) {
        const float u = ApexUi::Unit(), r = 26.0f * u;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawPresetRing(ImVec2(p.x + r, p.y + r), r, s.icon, s.saveParts, s.saveParts, true);
        const float x = p.x + 2.0f * r + ApexUi::kSpace4 * u, lineH = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddText(ImVec2(x, p.y), ImGui::GetColorU32(Col(VioletTheme::kTextMuted)), I18n::Tr("Name"));
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + 2.0f * r - ImGui::GetFrameHeight()));
        (void)lineH;
        ImGui::SetNextItemWidth(-1.0f);
        if (std::exchange(s.focusName, false)) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##Name", I18n::Tr("Preset name"), s.name, sizeof s.name, ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_AutoSelectAll, ProfileNameFilter);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 2.0f * r));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        if (error) { // (under the field it is about)
            ImGui::SetCursorScreenPos(ImVec2(x, p.y + 2.0f * r + ApexUi::kSpace2 * u));
            ApexUi::IconNote(IconId::TriangleAlert, error, VioletTheme::kWarning);
        }
        const auto grid = [&] {
            static constexpr IconId choices[] = {
        IconId::House, IconId::Armchair, IconId::Fence, IconId::LandPlot, IconId::Trees, IconId::Flower2,
        IconId::Leaf, IconId::Cat, IconId::Dog, IconId::UserRound, IconId::Heart, IconId::Coffee,
        IconId::Music, IconId::Sun, IconId::Moon, IconId::Cloud, IconId::Snowflake, IconId::Droplet,
        IconId::Camera, IconId::Image, IconId::Palette, IconId::Lightbulb, IconId::Diamond, IconId::Bookmark,
        IconId::Skull, IconId::CloudMoon, IconId::MoonStar, IconId::SunMedium, IconId::Sparkles, IconId::Flame,
        // home, Sims life and light (2026-10-05)
        IconId::Bed, IconId::Sofa, IconId::Bath, IconId::Lamp, IconId::LampDesk, IconId::LampFloor,
        IconId::LampCeiling, IconId::ChefHat, IconId::Utensils, IconId::Cake, IconId::Wine, IconId::Gift,
        IconId::Baby, IconId::Users, IconId::Shirt, IconId::PawPrint, IconId::Fish, IconId::Sprout,
        IconId::Guitar, IconId::BookOpen, IconId::Briefcase, IconId::GraduationCap, IconId::Car, IconId::PartyPopper,
        IconId::TreePalm, IconId::Tent, IconId::Sunset, IconId::CloudRain, IconId::Crown, IconId::WandSparkles
            };
            const float side = 34.0f * u, room = ImGui::GetContentRegionAvail().x;
            const int columns = std::max(1, static_cast<int>(room / side));
            const float gap = columns > 1 ? std::floor((room - columns * side) / (columns - 1)) : 0.0f;
            ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 2.0f * u);
            for (int i = 0; i < IM_COUNTOF(choices); ++i) {
                if (i % columns) ImGui::SameLine(0.0f, gap);
                if (ApexUi::IconButton(ApexUi::IconName(choices[i]), choices[i], nullptr, s.icon == choices[i], side / u)) s.icon = choices[i];
            }
            ImGui::PopStyleVar();
        };
        if (ApexUi::BeginAdvanced("##Icons", "Change the icon")) {
            grid();
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
}

// The name a saved or shared setup starts with (file names take plain letters only: a translation with others keeps the
// English one)
std::string DefaultShareName() {
    const std::string name=I18n::Tr("My setup");
    return ApexConfig::SanitizeProfileName(name)==name?name:"My setup";
}
void StartPresetDialog(ProfilesState::Dialog dialog, const ProfileItem* item=nullptr) {
    auto& s=g_profiles;
    if(g_profilePickerBusy) return; // (the open file dialog's answer belongs to the flow that asked)
    s.dialog=dialog; s.scrollTop=true; s.focusName=dialog==ProfilesState::Save; s.exportedPath.clear(); s.confirmUpdate.clear(); s.confirmDelete.clear(); s.open=item?item->Key():std::string(); s.message.clear(); s.confirmReplace.clear();
    s.focusBack=dialog!=ProfilesState::Save && ImGui::GetCurrentContext()->NavCursorVisible; // (the keyboard starts at the way back)
    if(g_toast.notice) g_toast.active=false;
    s.applyAfterImport=false; s.downloadPacks=true; s.importPath.clear(); s.imported={};
    s.exportSource=0; s.withMyShaders=false; s.myShaderFiles=-1;
    if(item) {
        s.selected=*item;
        for(size_t i=0;i<s.list.size();++i) if(s.list[i].Key()==item->Key()) s.exportSource=int(i)+1;
    }
    s.available=ApexConfig::kProfilePartsAll & (ApexConfig::GetUi().developerMode ? ~0u : ~ApexConfig::kPartDeveloper);
    s.saveParts=s.available & ~(ApexConfig::kPartsOptIn|ApexConfig::kPartDeveloper);
    if(dialog==ProfilesState::Apply || dialog==ProfilesState::Export) {
        toml::table state;
        if(item) {
            if(item->builtin>=0) ApexPresets::Read(item->builtin,state);
            else ApexConfig::ReadProfile(item->name,state);
            std::snprintf(s.name,sizeof s.name,"%s",item->name.c_str()); s.icon=item->icon;
        } else {ApexConfig::CaptureProfileState(state);std::snprintf(s.name,sizeof s.name,"%s",DefaultShareName().c_str());s.icon=IconId::Bookmark;}
        s.exportState=std::move(state); s.available=ApexConfig::ProfilePartsOf(s.exportState);
        if(!kDevToolsBuild) s.available&=~ApexConfig::kPartDeveloper;
        s.saveParts=s.available & ~(ApexConfig::kPartsOptIn|ApexConfig::kPartDeveloper);
    } else {
        s.name[0]=0; s.icon=IconId::Bookmark;
        if(dialog==ProfilesState::Save) {
            const std::string base=DefaultShareName();
            std::string name=base;
            for(int n=2;ApexConfig::ProfileExists(name);++n) name=std::format("{} {}",base,n); // the first free one, selected to type over
            std::snprintf(s.name,sizeof s.name,"%s",name.c_str());
            toml::table state; ApexConfig::CaptureProfileState(state); s.exportState=std::move(state);}
    }
}

// The answer of the Windows file dialog opened by a flow: the file is read (Import) or written (Export)
void TakePickedFile() {
    auto& s=g_profiles;
    std::optional<ProfilePickerResult> picked;
    {std::lock_guard<std::mutex> lock(g_profilePickerLock); picked=std::move(g_profilePickerResult); g_profilePickerResult.reset();}
    if(picked && !picked->path.empty()) {
        std::string error;
        if(picked->save) {
            auto state=s.exportState; ApexConfig::KeepProfileParts(state,s.saveParts);
            toml::table meta;
            meta.insert("profile",ApexConfig::SanitizeProfileName(s.name)); meta.insert("icon",ApexUi::IconName(s.icon));
            meta.insert("written_by",APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
            state.insert_or_assign("meta",std::move(meta));
            const bool withMyShaders=s.withMyShaders && (s.saveParts&ApexConfig::kPartShaders);
            const std::wstring extension=ApexConfig::ProfileUsesPackage(state,withMyShaders)?L".zip":L".toml";
            const auto& path=picked->path;
            // Never change the destination after Windows has confirmed replacement.
            const bool matchingExtension=path.size()>=extension.size() &&
                _wcsicmp(path.substr(path.size()-extension.size()).c_str(),extension.c_str())==0;
            if(matchingExtension && ApexConfig::ExportProfileFile(path,state,&error,withMyShaders)) {
                s.message.clear(); s.exportedPath=path; s.dialog=ProfilesState::Exported; s.scrollTop=true;
            } else {LOG_ERROR("[Profiles] Export: "+error); ProfileMessage(I18n::Tr("Could not export the preset. Check the selected LUT and folder access."),true);}
        } else if(ApexConfig::ReadProfileImport(picked->path,s.imported,&error)) {
            s.importPath=picked->path; s.message.clear(); s.scrollTop=true;
            s.available=ApexConfig::ProfilePartsOf(s.imported.state);
            if(!kDevToolsBuild) s.available&=~ApexConfig::kPartDeveloper;
            s.saveParts=s.available & ~(ApexConfig::kPartsOptIn|ApexConfig::kPartDeveloper);
            auto name=ApexConfig::SanitizeProfileName(s.imported.state["meta"]["profile"].value_or(std::string()));
            if(name.empty()) name="Imported";
            const auto base=name;
            for(unsigned n=1;ApexConfig::ProfileExists(name);++n) {
                const auto suffix=" "+std::to_string(n); name=base.substr(0,ApexConfig::kProfileNameMax-suffix.size())+suffix;
            }
            std::snprintf(s.name,sizeof s.name,"%s",name.c_str());
            s.icon=ApexUi::IconFromName(s.imported.state["meta"]["icon"].value_or(std::string("bookmark")));
        } else {LOG_ERROR("[Profiles] Import: "+error); ProfileMessage(I18n::Tr("This file could not be opened. Choose a .zip or .toml file exported by Apex"),true);}
    } else if(picked && FAILED(picked->status) && picked->status!=HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        ProfileMessage(I18n::Tr("Could not open the file dialog"),true);
    }
}

// The parts of `state` whose every value equals the setup now
unsigned SameParts(const toml::table& state);

void PresetDetail(const ProfileItem& item);

// Export: another preset (0: the setup now) to share
void ChooseExportSource(int chosen) {
    auto& s=g_profiles;
    toml::table state; std::string error;
    const ProfileItem* item=chosen>0 ? &s.list[size_t(chosen-1)] : nullptr;
    const bool ok=!item || (item->builtin>=0 ? ApexPresets::Read(item->builtin,state,&error) : ApexConfig::ReadProfile(item->name,state,&error));
    if(ok) {
        if(!item) ApexConfig::CaptureProfileState(state);
        s.exportSource=chosen; s.exportState=std::move(state); s.myShaderFiles=-1;
        s.available=ApexConfig::ProfilePartsOf(s.exportState);
        if(!kDevToolsBuild) s.available&=~ApexConfig::kPartDeveloper;
        s.saveParts=s.available & ~(ApexConfig::kPartsOptIn|ApexConfig::kPartDeveloper);
        std::snprintf(s.name,sizeof s.name,"%s",item?item->name.c_str():DefaultShareName().c_str()); s.icon=item?item->icon:IconId::Bookmark;
    } else {LOG_ERROR("[Profiles] Export source: "+error);ProfileMessage(I18n::Tr("Could not export the preset. Check the selected LUT and folder access."),true);}
}

// The Import button of the review: the file's preset goes to the library, applied too when asked
void ImportPresetNow(bool apply) {
    auto& s=g_profiles;
    const auto name=ApexConfig::SanitizeProfileName(s.name);
    std::string error;
    if(!ApexConfig::SaveImportedProfile(name,s.imported,s.saveParts,ApexUi::IconName(s.icon),&error)) {
        LOG_ERROR("[Profiles] Import save: "+error);
        if(error.starts_with(Looks::kShaderNameTaken)) ProfileMessage(I18n::Trf("Your Shaders folder already has a different {}. Rename or move it, then import again",error.substr(std::strlen(Looks::kShaderNameTaken))),true);
        else ProfileMessage(I18n::Tr("Could not save the imported preset"),true);
        return;
    }
    // packs the preset's look needs that are not here: the same offer as after a look import
    if(s.saveParts&ApexConfig::kPartShaders) {
        const auto packs=ApexConfig::ProfilePacks(s.imported.state);
        if(s.downloadPacks) Looks::DownloadPresetPacks(Looks::MissingPresetPacks(packs));
        else Looks::OfferPresetPacks(name,packs);
    }
    if(apply) LoadProfileNow(name,s.saveParts);
    else ShowNotice(I18n::Trf("Added \"{}\"",name));
    s.listDirty=true; s.dialog=ProfilesState::None; s.scrollTop=true; s.message.clear();
}

// A file in Explorer, selected in its folder
void ShowFileInFolder(const std::wstring& path) {
    HookGuard::StartDetached("Presets: show the exported file", [args=L"/select,\""+path+L"\""] {
        const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr,L"open",L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);
        if(SUCCEEDED(com)) CoUninitialize();
    });
}

const ProfileItem* OpenPreset() { // the preset whose page or export is open (null: gone)
    for(const auto& item:g_profiles.list) if(item.Key()==g_profiles.open) return &item;
    return nullptr;
}
std::string PresetShownName(const ProfileItem& item) { return item.builtin>=0?std::string(I18n::Tr(item.name.c_str())):item.name; }

// The bar at the bottom of a flow: what is about to happen at the left, Cancel and the action at the right. The menu's
// frame draws it (the page above it scrolls on its own), pad: from its sides to the page's column; returns its height
void RefreshExportState(); // below, with the Share page
float PresetsFooter(float left, float right, float bottom, float pad, bool shown) {
    auto& s=g_profiles;
    const float u=ApexUi::Unit();
    const bool importReady=s.dialog==ProfilesState::Import && !s.importPath.empty();
    const bool has=shown && (s.dialog==ProfilesState::Save || s.dialog==ProfilesState::Export || s.dialog==ProfilesState::Apply || importReady);
    const float t=ApexUi::Fade(ImGui::GetID("##PresetsFooter"),has,VioletTheme::kMotionBase);
    if(!has) return 0.0f;
    const float h=std::floor(56.0f*u), top=bottom-h*t;
    ImDrawList* dl=ImGui::GetWindowDrawList();
    ImGui::PushClipRect(ImVec2(left,top),ImVec2(right,bottom),true);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*t);
    dl->AddRectFilled(ImVec2(left,top),ImVec2(right,bottom),ImGui::GetColorU32(Col(VioletTheme::kCardBg)),ImGui::GetStyle().WindowRounding,ImDrawFlags_RoundCornersBottomRight);
    dl->AddRectFilled(ImVec2(left,top),ImVec2(right,top+1.0f),ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
    ImGui::PushID("PresetsFooter");
    ImGui::BeginDisabled(g_profilePickerBusy);
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const auto name=ApexConfig::SanitizeProfileName(s.name);
        const bool applying=s.dialog==ProfilesState::Apply, exporting=s.dialog==ProfilesState::Export;
        const int picked=std::popcount(s.saveParts);
        const bool taken=!applying && !exporting && ApexConfig::ProfileExists(name);
        if(!s.confirmReplace.empty() && s.confirmReplace!=name) s.confirmReplace.clear();
        const bool all=(s.saveParts&~kPartsExtra)==(s.available&~kPartsExtra);
        const ProfileItem* shown=applying?OpenPreset():nullptr;
        const bool nothing=shown && s.saveParts && !(s.saveParts&~shown->same); // (every chosen part is as it is now)
        const std::string text=!s.saveParts?std::string(I18n::Tr("Choose at least one part"))
                               :!s.confirmReplace.empty()?I18n::Trf("Replace your preset \"{}\"?",s.confirmReplace)
                               :!applying && name.empty()?std::string(I18n::Tr("Give it a name"))
                               :importReady && taken?std::string(I18n::Tr("Choose another name"))
                               :nothing?std::string(I18n::Tr("Already in use"))
                               :g_profilePickerBusy?std::string(I18n::Tr("Choose the file in the window that opened"))
                               :applying?picked==1?std::string(I18n::Tr("1 part to apply")):I18n::Trf("{} parts to apply",picked)
                               :exporting?picked==1?std::string(I18n::Tr("1 part to share")):I18n::Trf("{} parts to share",picked)
                               :importReady?picked==1?std::string(I18n::Tr("1 part to add")):I18n::Trf("{} parts to add",picked)
                               :picked==1?std::string(I18n::Tr("1 part to save")):I18n::Trf("{} parts to save",picked);
        const char* action=applying?(all?"Apply":"Apply these parts"):exporting?"Save file\xE2\x80\xA6":importReady?"Add and apply":s.confirmReplace.empty()?"Save preset":"Replace";
        const IconId icon=applying?IconId::Check:exporting?IconId::Share2:importReady?IconId::Check:IconId::Save;
        const char* second=importReady?"Add only":"Cancel";
        const float barW=ImGui::GetStyle().ScrollbarSize; // (the page keeps it free beside its column)
        const float gap=ApexUi::kSpace2*u, actionW=ApexUi::ButtonWidth(action,true), secondW=ApexUi::ButtonWidth(second,false);
        const float y=top+(h-ImGui::GetFrameHeight())*0.5f, secondX=right-pad-barW-actionW-gap-secondW, thirdX=importReady?secondX-gap-ApexUi::ButtonWidth("Cancel",false):secondX, room=thirdX-ApexUi::kSpace3*u-left-pad;
        if(room>40.0f*u) {
            std::string fitted;
            const bool cut=ApexUi::FitClosedText(text,room,fitted);
            dl->AddText(ImVec2(left+pad,top+(h-ImGui::GetTextLineHeight())*0.5f),ImGui::GetColorU32(Col(!s.confirmReplace.empty() || (importReady && taken)?VioletTheme::kWarning:VioletTheme::kTextSoft)),(cut?fitted:text).c_str());
        }
        const bool valid=s.saveParts && !Loading() && !nothing && (applying || (!name.empty() && !(importReady && taken)));
        const auto cancel=[&] {s.dialog=ProfilesState::None; s.scrollTop=true; s.message.clear();};
        if(importReady) {ImGui::SetCursorScreenPos(ImVec2(thirdX,y)); if(ApexUi::TextButton("Cancel")) cancel();}
        ImGui::SetCursorScreenPos(ImVec2(secondX,y));
        ImGui::BeginDisabled(importReady && !valid);
        if(ApexUi::TextButton(second)) {if(importReady) ImportPresetNow(false); else cancel();}
        ImGui::EndDisabled();
        ImGui::SetCursorScreenPos(ImVec2(right-pad-barW-actionW,y));
        ImGui::BeginDisabled(!valid);
        if(ApexUi::IconTextButton(action,icon,nullptr,ButtonKind::Primary)) {
            if(applying) {
                if(const ProfileItem* item=OpenPreset()) LoadProfileItem(*item,s.saveParts);
                s.dialog=ProfilesState::None; s.scrollTop=true;
            } else if(exporting) {
                if(s.exportSource==0) RefreshExportState(); // (a preset's key may have changed it since the page opened)
                auto state=s.exportState; ApexConfig::KeepProfileParts(state,s.saveParts);
                PickProfileFile(true,ApexConfig::ProfileUsesPackage(state,s.withMyShaders && (s.saveParts&ApexConfig::kPartShaders)),s.name);
            } else if(importReady) ImportPresetNow(true);
            else if(taken && s.confirmReplace!=name) s.confirmReplace=name;
            else {
                SaveProfileNow(name);
                if(!s.messageError) {
                    s.dialog=ProfilesState::None; s.scrollTop=true; s.message.clear();
                    s.appliedKey=name; s.appliedParts=s.saveParts;
                    ShowNotice(I18n::Trf("Saved \"{}\"",name));
                }
            }
        }
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    ImGui::PopStyleVar();
    ImGui::PopClipRect();
    return std::floor(h*t);
}

// Export: what the file will hold besides the settings, and what kind of file it is
void ExportFileCard() {
    auto& s=g_profiles;
    auto state=s.exportState; ApexConfig::KeepProfileParts(state,s.saveParts);
    if(s.myShaderFiles<0) s.myShaderFiles=int(ApexConfig::ProfileShaderFiles(s.exportState).size());
    const bool own=s.myShaderFiles>0 && (s.saveParts&ApexConfig::kPartShaders), lut=ApexConfig::ProfileUsesLut(state), look=ApexConfig::ProfileUsesLook(state), sky=ApexConfig::ProfileUsesSkyStyle(state);
    const bool zip=ApexConfig::ProfileUsesPackage(state,s.withMyShaders && own);
    if(ApexUi::BeginCard("##File")) {
        ApexUi::CardHeader(IconId::Package,"What goes in the file",zip?"One .zip file with everything the preset needs":"One small .toml file",nullptr,nullptr);
        ApexUi::CardDivider();
        ApexUi::FactRow(IconId::SlidersHorizontal,"Your settings",ProfilePartsText(s.saveParts).c_str());
        if(lut) ApexUi::FactRow(IconId::Droplet,"The color file (LUT)",nullptr);
        if(look) ApexUi::FactRow(IconId::SwatchBook,"The ReShade look",nullptr);
        if(sky) ApexUi::FactRow(IconId::CloudSun,"The Atmosphere style",nullptr);
        // the player's own .fx files go in only when asked (shown when the look uses some)
        if(own) ApexUi::SwitchRow("My own shader files",&s.withMyShaders,s.myShaderFiles==1?I18n::Tr("1 .fx file this look uses"):I18n::Trf("{} .fx files this look uses",s.myShaderFiles).c_str(),{},IconId::FileCode);
    }
    ApexUi::EndCard();
}

// The setup now, captured again for a Share page that stayed open
void RefreshExportState() {
    auto& s=g_profiles;
    toml::table state; ApexConfig::CaptureProfileState(state);
    s.exportState=std::move(state); s.myShaderFiles=-1;
    s.available=ApexConfig::ProfilePartsOf(s.exportState);
    if(!kDevToolsBuild) s.available&=~ApexConfig::kPartDeveloper;
    s.saveParts&=s.available;
}

void ClosePresetFlow(); // below, with the library
// A flow's page: the way back, its title, and its steps; the action is in the bar at the bottom (PresetsFooter)
void PresetFlow() {
    auto& s=g_profiles;
    const float u=ApexUi::Unit();
    const char* parents[]={I18n::Tr("Presets")};
    const ProfileItem* item=s.dialog==ProfilesState::Apply?OpenPreset():nullptr;
    if(s.dialog==ProfilesState::Apply && !item) {s.dialog=ProfilesState::None;return;}
    const std::string itemName=item?PresetShownName(*item):std::string();
    const std::string title=s.dialog==ProfilesState::Save?I18n::Tr("Save your setup"):s.dialog==ProfilesState::Import?I18n::Tr("Import a preset")
                            :s.dialog==ProfilesState::Apply?itemName.c_str():I18n::Tr("Share a preset");
    const std::string about=s.dialog==ProfilesState::Save?I18n::Tr("Name it, and come back to it whenever you like"):s.dialog==ProfilesState::Import?I18n::Tr("Open a file someone shared with you")
                            :s.dialog==ProfilesState::Export?I18n::Tr("One file with everything another player needs"):s.dialog==ProfilesState::Exported?I18n::Tr("Send this file to another player; they open it with Import")
                            :item && item->builtin>=0?I18n::Tr(ApexPresets::Get(item->builtin).description):I18n::Tr("One of your presets");
    if(std::exchange(s.focusBack,false)) ImGui::SetKeyboardFocusHere();
    // sharing the setup now, back from another page or after a preset's key: what it is now, not what it was
    static int s_drawn=-10;
    if(ImGui::GetFrameCount()-std::exchange(s_drawn,ImGui::GetFrameCount())>1 && s.dialog==ProfilesState::Export && s.exportSource==0) RefreshExportState();
    ImGui::BeginDisabled(g_profilePickerBusy);
    const bool back=ApexUi::BreadcrumbHeader(parents,1,title.c_str(),about.c_str())>=0;
    ImGui::EndDisabled();
    if(back) {ClosePresetFlow();return;}
    if(!s.message.empty() && s.messageError) ApexUi::IconNote(IconId::TriangleAlert,s.message.c_str(),VioletTheme::kError),ApexUi::Gap(ApexUi::kSpace2);
    ImGui::BeginDisabled(g_profilePickerBusy);
    switch(s.dialog) {
    case ProfilesState::Save: {
        const std::string name=ApexConfig::SanitizeProfileName(s.name);
        NameCard(!name.empty() && ApexConfig::ProfileExists(name)?"You already have a preset with this name; saving replaces it":nullptr);
        PartsCard("What to save","The preset only ever changes what it holds",0,false);
        break;
    }
    case ProfilesState::Import: {
        if(s.importPath.empty()) { // one clear step: a wide drop-in panel
            const ImVec2 p=ImGui::GetCursorScreenPos();
            const float w=ImGui::GetContentRegionAvail().x,h=236.0f*u;
            ApexUi::ChoiceTileOptions o; o.dashed=true; o.heightUnits=236.0f;
            const auto r=ApexUi::ChoiceTile("##OpenFile",o,w);
            const ImVec2 c(p.x+w*0.5f,p.y+74.0f*u);
            DrawPresetRing(c,34.0f*u,IconId::Download,ApexConfig::kProfilePartsAll,0,true);
            ImDrawList* dl=ImGui::GetWindowDrawList();
            const auto centred=[&](const char* text,float y,unsigned rgb) {const ImVec2 ts=ImGui::CalcTextSize(text,nullptr,false,w-32.0f*u);dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(c.x-ts.x*0.5f,y),ImGui::GetColorU32(Col(rgb)),text,nullptr,w-32.0f*u);};
            ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kCardTitleScale);
            centred(I18n::Tr(g_profilePickerBusy?"Choose the file in the window that opened":"Choose a preset file"),p.y+126.0f*u,VioletTheme::kText);
            ImGui::PopFont();
            centred(I18n::Tr("A .zip or .toml file exported by Apex. You see what is in it before anything changes"),p.y+152.0f*u,VioletTheme::kTextMuted);
            const float bw=ApexUi::ButtonWidth("Choose file\xE2\x80\xA6",true);
            const ImVec2 back=ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(c.x-bw*0.5f,p.y+h-16.0f*u-ImGui::GetFrameHeight()));
            const bool pick=ApexUi::IconTextButton("Choose file\xE2\x80\xA6",IconId::FolderOpen,nullptr,ButtonKind::Primary);
            ImGui::SetCursorScreenPos(back);
            ImGui::Dummy(ImVec2(0.0f,0.0f));
            if(pick || r.clicked) PickProfileFile(false,false,{});
            break;
        }
        const std::string name=ApexConfig::SanitizeProfileName(s.name);
        NameCard(ApexConfig::ProfileExists(name)?"You already have a preset with this name: choose another":nullptr);
        const auto file=ApexUtil::ToUtf8(std::filesystem::path(s.importPath).filename().wstring());
        if(ApexUi::BeginCard("##File")) {
            ApexUi::SetNextRowUntranslated();
            if(ApexUi::BeginControlRow(file.c_str(),"The file you opened",ApexUi::ButtonWidth("Choose another file",true),IconId::FileText)) {
                if(ApexUi::IconTextButton("Choose another file",IconId::FolderOpen)) PickProfileFile(false,false,{});
                ApexUi::EndControlRow();
            }
            // shader packs the preset's look needs: downloaded with it unless switched off
            std::string needs;
            if((s.saveParts&ApexConfig::kPartShaders) && !Looks::MissingPresetPacks(ApexConfig::ProfilePacks(s.imported.state),&needs).empty())
                ApexUi::SwitchRow("Download the shader packs it needs",&s.downloadPacks,needs.c_str(),{},IconId::Download);
        }
        ApexUi::EndCard();
        PartsCard("What it changes","Turn off anything you want to keep as it is",s.importSame,true);
        break;
    }
    case ProfilesState::Export: {
        ApexUi::GalleryHeading(IconId::Share2, "What do you want to share?");
        const int count=int(s.list.size())+1;
        float width=0.0f; const int columns=ApexUi::TileColumns(200.0f,count==4?2:3,&width); // (four: two rows of two)
        for(int i=0;i<count;++i) {
            if(i%columns) ImGui::SameLine(0.0f,ApexUi::kSpace3*u);
            else if(i) ImGui::Dummy(ImVec2(0.0f,std::max(0.0f,ApexUi::kSpace3*u-2.0f*ImGui::GetStyle().ItemSpacing.y)));
            const ProfileItem* at=i?&s.list[size_t(i-1)]:nullptr;
            const std::string shown=at?PresetShownName(*at):std::string(I18n::Tr("Your setup now"));
            ApexUi::ChoiceTileOptions o; o.name=shown.c_str(); o.artUnits=36.0f; o.heightUnits=60.0f; o.selected=s.exportSource==i;
            o.line=I18n::Tr(!at?"As it is on screen":at->builtin>=0?"Apex preset":"My preset");
            const auto r=ApexUi::ChoiceTile(at?at->Key().c_str():"##Now",o,(i+1)%columns==0?ImGui::GetContentRegionAvail().x:width);
            DrawPresetRing(r.art,18.0f*u,at?at->icon:IconId::SlidersHorizontal,at?at->parts:s.exportSource==0?s.available:ApexConfig::kProfilePartsAll,at?at->same:~0u,false);
            if(r.clicked && s.exportSource!=i) ChooseExportSource(i);
        }
        ApexUi::CardGap();
        NameCard(nullptr);
        PartsCard("What to share","The other player's remaining settings stay as they are",0,false);
        ExportFileCard();
        break;
    }
    case ProfilesState::Exported: {
        if(ApexUi::BeginCard("##Done")) {
            const float w=ImGui::GetContentRegionAvail().x;
            const ImVec2 p=ImGui::GetCursorScreenPos();
            DrawPresetRing(ImVec2(p.x+w*0.5f,p.y+46.0f*u),38.0f*u,s.icon,s.saveParts,s.saveParts,true);
            ImGui::Dummy(ImVec2(0.0f,96.0f*u));
            const auto file=ApexUtil::ToUtf8(std::filesystem::path(s.exportedPath).filename().wstring());
            const std::string line=I18n::Trf("{} is ready",file);
            ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kCardTitleScale);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.0f,(w-ImGui::CalcTextSize(line.c_str()).x)*0.5f));
            ImGui::TextWrapped("%s",line.c_str());
            ImGui::PopFont();
            ApexUi::Gap(ApexUi::kSpace3);
            const float gap=ApexUi::kSpace2*u,all=ApexUi::ButtonWidth("Show in folder",true)+gap+ApexUi::ButtonWidth("Done",true);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.0f,(w-all)*0.5f));
            if(ApexUi::IconTextButton("Show in folder",IconId::FolderOpen)) ShowFileInFolder(s.exportedPath);
            ImGui::SameLine(0.0f,gap);
            if(ApexUi::IconTextButton("Done",IconId::Check,nullptr,ButtonKind::Primary)) s.dialog=ProfilesState::None,s.scrollTop=true;
        }
        ApexUi::EndCard();
        break;
    }
    case ProfilesState::Apply: PresetDetail(*item); break;
    default: break;
    }
    ImGui::EndDisabled();
}

// ---- preset shortcuts (Presets page) ----
// A preset can have its own key combination ([ui.profile_shortcuts], the player's settings, not the preset file).
// Pressing it applies the preset's parts, never its keyboard shortcuts or developer settings. The window thread
// records and matches the keys; the render thread applies (RunPresetShortcut). Replaces the
// per-filter shortcuts of 2.11.0, in the same visual style.
constexpr unsigned kPresetKeyParts = ~(ApexConfig::kPartsOptIn | ApexConfig::kPartDeveloper);
std::atomic<bool> g_presetKeyRecording{false}, g_presetKeyCancelled{false}, g_presetKeyPending{false};
std::mutex g_presetKeyLock;
KeyCombo g_presetKeyCaptured;   // the editor's keys (g_presetKeyLock)
std::string g_presetKeyRequest; // the preset whose shortcut was pressed (g_presetKeyLock)
std::string g_presetKeyEditing; // render thread: the preset the editor is for (its Key) ...
std::string g_presetKeyEditingName; // ... and its name as shown
bool g_presetKeyOpenEditor = false;
int g_presetKeyEditorFrame = 0; // the last frame the editor was drawn: recording stops when it is gone (menu closed)
// Render thread: the notice of a preset applied by its keys with the menu closed (PresetPill)
std::string g_presetPillName;
IconId g_presetPillIcon = IconId::Bookmark;
int g_presetPillLeftMs = 0;
unsigned long long g_presetPillLastDraw = 0;
constexpr int kPresetPillMs = 2500;

KeyCombo PresetShortcut(const std::vector<ApexConfig::ProfileShortcut>& list, const std::string& preset) {
    for (const auto& s : list) if (s.preset == preset) return s.keys;
    return {};
}
KeyCombo PresetShortcut(const std::string& preset) { return PresetShortcut(ApexConfig::GetUi().profileShortcuts, preset); }

void SetPresetShortcut(const std::string& preset, const KeyCombo& keys) {
    auto ui = ApexConfig::GetUi();
    auto& list = ui.profileShortcuts;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& s) { return s.preset == preset; }), list.end());
    if (!keys.Empty()) list.push_back({preset, keys});
    ApexConfig::SetUi(ui);
    LOG_INFO(keys.Empty() ? std::format("[Menu] Preset shortcut removed: {}", preset)
                          : std::format("[Menu] Preset shortcut: {} = {}", preset, Hotkeys::ComboText(keys)));
}

// Window thread: true = the key belongs to a preset shortcut (or to the editor while it records)
bool PresetKeyDown(WPARAM vk, bool repeat) {
    if (g_presetKeyRecording.load()) {
        if (vk == VK_ESCAPE) g_presetKeyCancelled = true;
        else if (!repeat) {
            KeyCombo keys = Hotkeys::HeldCombo();
            keys.Add(static_cast<unsigned>(vk));
            if (keys.HasMainKey()) { std::lock_guard<std::mutex> lock(g_presetKeyLock); g_presetKeyCaptured = keys; }
        }
        return true;
    }
    const auto ui = ApexConfig::GetUi();
    const ApexConfig::ProfileShortcut* chosen = nullptr;
    unsigned count = 0;
    for (const auto& s : ui.profileShortcuts) {
        // The combination with the most keys wins: Ctrl+Shift+P over Shift+P
        if (s.keys.Count() > count && s.keys.Matches(static_cast<unsigned>(vk), [](unsigned k) { return GetKeyState(static_cast<int>(k)) < 0; }) &&
            !Hotkeys::ComboReserved(s.keys)) { chosen = &s; count = s.keys.Count(); }
    }
    if (!chosen) return false;
    if (!repeat) {
        std::lock_guard<std::mutex> lock(g_presetKeyLock);
        g_presetKeyRequest = chosen->preset;
        g_presetKeyPending = true;
    }
    return true;
}

// Render thread, every frame (RunShortcuts)
void RunPresetShortcut() {
    // the frame count stops while the overlay is hidden, so a hidden editor also ends the recording
    if (g_presetKeyRecording.load() && (!Overlay::IsVisible() || ImGui::GetFrameCount() - g_presetKeyEditorFrame > 2))
        g_presetKeyRecording = false;
    if (!g_presetKeyPending.exchange(false)) return;
    std::string preset;
    { std::lock_guard<std::mutex> lock(g_presetKeyLock); preset = std::move(g_presetKeyRequest); }
    if (Loading() || preset.empty()) return;
    toml::table state;
    std::string error, logName = preset, shown = preset;
    IconId icon = IconId::Bookmark;
    bool read = false;
    if (preset.starts_with("#builtin")) {
        int index = -1;
        const char* first = preset.data() + 8;
        const char* last = preset.data() + preset.size();
        const auto parsed = std::from_chars(first, last, index);
        if (first != last && parsed.ec == std::errc() && parsed.ptr == last && index >= 0 && index < ApexPresets::kCount) {
            logName = ApexPresets::Get(index).name;
            shown = I18n::Tr(ApexPresets::Get(index).name);
            icon = ApexUi::IconFromName(ApexPresets::Get(index).icon);
            read = ApexPresets::Read(index, state, &error);
        }
    } else {
        read = ApexConfig::ReadProfile(preset, state, &error);
        if (read) icon = ApexUi::IconFromName(state["meta"]["icon"].value_or(std::string("bookmark")));
    }
    if (!read) {
        LOG_WARNING(std::format("[Menu] Preset shortcut: could not load {}: {}", preset, error));
        Captures::Notify(I18n::Trf("Could not load \"{}\": {}", shown, error), 4, Captures::NoteKind::Warning);
        return;
    }
    const unsigned parts = ApexConfig::ProfilePartsOf(state) & kPresetKeyParts;
    if (!parts) return;
    ApplyProfileState(logName, shown, preset, std::move(state), parts);
    LOG_INFO(std::format("[Menu] Preset shortcut applied {}", logName));
    if (!Overlay::IsVisible()) {
        g_presetPillName = shown;
        g_presetPillIcon = icon;
        g_presetPillLeftMs = kPresetPillMs;
        g_presetPillLastDraw = 0;
    }
}

// A key combination shortened at a '+' (with "…") until its tag fits in width; empty when not even one key fits
std::string ShortcutTag(const std::string& keys, float width) {
    std::string tag = keys;
    bool shortened = false;
    while (!tag.empty() && ApexUi::ChipSize((tag + (shortened ? "\xE2\x80\xA6" : "")).c_str()).x > width) {
        const auto cut = tag.find_last_of('+');
        tag = cut == std::string::npos ? std::string() : tag.substr(0, cut);
        shortened = true;
    }
    if (shortened && !tag.empty()) tag += "\xE2\x80\xA6";
    return tag;
}

// The modal that records a preset's shortcut, in the menu's native modal card (Cancel, the close icon and Esc keep the
// previous keys)
void PresetShortcutEditor() {
    if (g_presetKeyOpenEditor) {
        g_presetKeyOpenEditor = false;
        { std::lock_guard<std::mutex> lock(g_presetKeyLock); g_presetKeyCaptured = {}; }
        g_presetKeyCancelled = false;
        g_presetKeyRecording = true;
        g_presetKeyEditorFrame = ImGui::GetFrameCount();
        ImGui::OpenPopup(I18n::Tr("Preset shortcut"));
    }
    bool editorOpen = true;
    if (ApexUi::BeginModal(I18n::Tr("Preset shortcut"), ApexUi::kModalNarrow, &editorOpen)) {
        g_presetKeyEditorFrame = ImGui::GetFrameCount();
        {
            ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
            bool close = false;
            ApexUi::HeaderExtra extra; extra.iconOff = extra.iconOn = IconId::X; extra.value = &close; extra.tooltip = "Cancel";
            ApexUi::CardHeader(IconId::Keyboard, "Preset shortcut", g_presetKeyEditingName.c_str(), nullptr, nullptr, true, &extra);
            ApexUi::CardDivider();
            ApexUi::MutedText(I18n::Tr("Press the keys together, then choose Save"));
            ApexUi::Gap(ApexUi::kSpace2);
            KeyCombo keys;
            { std::lock_guard<std::mutex> lock(g_presetKeyLock); keys = g_presetKeyCaptured; }
            // Live preview: the keys held now, else the recorded combination, one violet chip per key
            KeyCombo held;
            for (unsigned k = 7; k < 256; ++k) {
                if ((k >= VK_LSHIFT && k <= VK_RMENU) || k == VK_ESCAPE) continue;
                if (GetAsyncKeyState(static_cast<int>(k)) & 0x8000) held.Add(k);
            }
            const KeyCombo& preview = held.Empty() || !g_presetKeyRecording.load() ? keys : held;
            const std::string text = Hotkeys::ComboText(preview);
            const float chipH = ApexUi::ChipSize("A").y;
            ImGui::BeginGroup();
            if (text.empty()) {
                ImGui::Dummy(ImVec2(0.0f, (chipH - ImGui::GetTextLineHeight()) * 0.5f));
                ApexUi::MutedText(I18n::Tr("Waiting for keys"));
            } else {
                size_t start = 0;
                for (bool first = true;; first = false) {
                    // a '+' key reads "+" in ComboText: never split at a leading or doubled '+'
                    size_t plus = text.find('+', start + 1);
                    const std::string key = text.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
                    if (!first) ImGui::SameLine(0.0f, ApexUi::kSpace1 * ApexUi::Unit());
                    ApexUi::Chip(key.c_str(), VioletTheme::kAccent);
                    if (plus == std::string::npos) break;
                    start = plus + 1;
                }
            }
            ImGui::EndGroup();
            bool conflict = Hotkeys::ComboReserved(keys);
            for (const auto& other : ApexConfig::GetUi().profileShortcuts)
                if (other.preset != g_presetKeyEditing && !keys.Empty() && other.keys == keys) conflict = true;
            const bool typing = keys.TypingOnly();
            if (conflict) ApexUi::IconNote(IconId::TriangleAlert, "This shortcut is already in use");
            else if (typing) ApexUi::IconNote(IconId::TriangleAlert, "Add Ctrl or Alt to letters, digits and Space");
            const ApexUi::ControlSizeScope footer(ApexUi::ControlSize::Compact);
            const float saveWidth = ApexUi::ButtonWidth("Save", true);
            const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Cancel", false), saveWidth);
            if (ApexUi::TextButton("Cancel") || close || !editorOpen || g_presetKeyCancelled.exchange(false)) {
                g_presetKeyRecording = false;
                ImGui::CloseCurrentPopup();
            }
            ApexUi::ModalLastAction(saveWidth, oneRow);
            ImGui::BeginDisabled(!g_presetKeyRecording.load() || !keys.HasMainKey() || conflict || typing);
            if (ApexUi::IconTextButton("Save", IconId::Save, nullptr, ApexUi::ButtonKind::Primary)) {
                SetPresetShortcut(g_presetKeyEditing, keys);
                g_presetKeyRecording = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
        }
        ImGui::EndPopup();
    } else if (g_presetKeyRecording) {
        g_presetKeyRecording = false;
    }
}

// Every value the preset has equals the current one ([meta] aside); numbers within 1/100000, as saved TOML round-trips.
// Keys the current setup does not have (retired settings, ones this build leaves out) cannot be applied and are skipped.
// mismatch (optional) = the path of the first value that differs.
bool PresetValuesMatch(const toml::table& current, const toml::table& preset, std::string* mismatch=nullptr, const std::string& path={}) {
    for(const auto& [key,value]:preset) {
        if(key.str()=="meta" || key.str()=="revisao") continue; // (a settings revision: rewritten on every save, not a choice)
        const toml::node* now=current.get(key.str());
        if(!now) continue;
        const std::string at=path.empty()?std::string(key.str()):path+"."+std::string(key.str());
        bool same=true;
        if(const auto* t=value.as_table()) {if(!now->is_table() || !PresetValuesMatch(*now->as_table(),*t,mismatch,at)) return false; continue;}
        if(value.is_number() && now->is_number()) {
            const double a=value.value_or(0.0), b=now->value_or(0.0);
            same=std::fabs(a-b)<=1e-5*std::fmax(1.0,std::fabs(a));
        }
        else if(value.type()!=now->type()) same=false;
        else if(const auto* v=value.as_string()) same=v->get()==now->as_string()->get();
        else if(const auto* v=value.as_boolean()) same=v->get()==now->as_boolean()->get();
        else if(const auto* v=value.as_array()) same=*v==*now->as_array();
        if(!same) {if(mismatch) *mismatch=at; return false;}
    }
    return true;
}

// The "Applied" chips: which presets the current setup matches. Shortcuts and Developer are left out (Apply leaves
// them unchecked); for the last applied preset only the parts that were applied count. Twice a second at most.
void UpdatePresetMatches(ProfilesState& s) {
    const double now=ImGui::GetTime();
    if(s.matchedAt>=0.0 && now-s.matchedAt<(g_page==PageProfiles?0.5:2.0)) return;
    s.matchedAt=now;
    toml::table current; ApexConfig::CaptureProfileState(current);
    s.importSame=0;
    if(s.dialog==ProfilesState::Import && !s.importPath.empty())
        for(int i:kPartOrder) if(s.available>>i&1) {toml::table part=s.imported.state; ApexConfig::KeepProfileParts(part,1u<<i); if(PresetValuesMatch(current,part)) s.importSame|=1u<<i;}
    for(auto& item:s.list) {
        item.same=0;
        for(const auto& [bit,part]:item.byPart) if(PresetValuesMatch(current,part)) item.same|=bit;
        unsigned parts=item.parts & ~(ApexConfig::kPartsOptIn | ApexConfig::kPartDeveloper);
        if(item.Key()==s.appliedKey) parts&=s.appliedParts;
        toml::table state=item.state; ApexConfig::KeepProfileParts(state,parts);
        std::string mismatch;
        item.applied=parts!=0 && PresetValuesMatch(current,state,&mismatch);
        // The last applied preset: log once what keeps it from matching (a setting that does not apply as saved)
        static std::string logged;
        if(item.Key()==s.appliedKey && !item.applied && !mismatch.empty() && logged!=s.appliedKey+mismatch) {
            logged=s.appliedKey+mismatch;
            LOG_INFO(std::format("[Menu] Preset {} differs from the current setup at {}",item.name,mismatch));
        }
    }
}

// Same parts, icon and shortcut (keyed by name); only the values change
void UpdatePreset(const ProfileItem& item) {
    auto& s=g_profiles;
    std::string error;
    if(ApexConfig::SaveProfile(item.name,item.parts,&error,ApexUi::IconName(item.icon))) {
        ShowNotice(I18n::Trf("Updated \"{}\"",item.name));
        s.appliedKey=item.Key(); s.appliedParts=item.parts;
    } else ProfileMessage(I18n::Trf("Could not save \"{}\": {}",item.name,error),true);
    s.confirmUpdate.clear(); s.listDirty=true;
}

// A preset's own page: what it changes part by part, then what can be done with it
void PresetDetail(const ProfileItem& item) {
    auto& s=g_profiles;
    const std::string key=item.Key();
    PartsCard("What it changes","Turn off anything you want to keep as it is",item.same,true);
    if(ApexUi::BeginCard("##Manage")) {
        ApexUi::CardHeader(IconId::Bookmark,"This preset",nullptr,nullptr,nullptr);
        ApexUi::CardDivider();
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const float gap=ApexUi::kSpace2*ApexUi::Unit();
        const std::string keys=Hotkeys::ComboText(PresetShortcut(key));
        const char* set=keys.empty()?"Set":"Change";
        const float setW=ApexUi::ButtonWidth(set,false), removeW=keys.empty()?0.0f:ApexUi::ButtonWidth("Remove",false)+gap;
        ImGui::BeginDisabled(!item.parts);
        if(ApexUi::BeginControlRow("Shortcut",keys.empty()?"Apply it with a key, even with the menu closed":keys.c_str(),setW+removeW,IconId::Keyboard)) {
            if(!keys.empty()) {if(ApexUi::TextButton("Remove")) SetPresetShortcut(key,{}); ImGui::SameLine(0.0f,gap);}
            if(ApexUi::TextButton(set)) {g_presetKeyEditing=key;g_presetKeyEditingName=PresetShownName(item);g_presetKeyOpenEditor=true;}
            ApexUi::EndControlRow();
        }
        ImGui::EndDisabled();
        if(ApexUi::BeginControlRow("Share","Make a file another player can open",ApexUi::ButtonWidth("Share\xE2\x80\xA6",false),IconId::Share2)) {
            if(ApexUi::TextButton("Share\xE2\x80\xA6")) {const ProfileItem copy=item; StartPresetDialog(ProfilesState::Export,&copy);}
            ApexUi::EndControlRow();
        }
        if(item.builtin<0) {
            const bool update=s.confirmUpdate==key, del=s.confirmDelete==key;
            const float cancelW=ApexUi::ButtonWidth("Cancel",false)+gap;
            ImGui::BeginDisabled(!item.parts);
            if(ApexUi::BeginControlRow("Update",update?"Its settings are replaced with your setup now":"Replace its settings with your setup now",ApexUi::ButtonWidth("Update",false)+(update?cancelW:0.0f),IconId::Save)) {
                if(update) {if(ApexUi::TextButton("Cancel##Update")) s.confirmUpdate.clear(); ImGui::SameLine(0.0f,gap);}
                if(ApexUi::TextButton("Update##Now",nullptr,update?ButtonKind::Primary:ButtonKind::Secondary)) {
                    if(update) UpdatePreset(item); else s.confirmUpdate=key,s.confirmDelete.clear();
                }
                ApexUi::EndControlRow();
            }
            ImGui::EndDisabled();
            if(ApexUi::BeginControlRow("Delete",del?"This cannot be undone":"Remove it from My presets",ApexUi::ButtonWidth("Delete",false)+(del?cancelW:0.0f),IconId::Trash2)) {
                if(del) {if(ApexUi::TextButton("Cancel##Delete")) s.confirmDelete.clear(); ImGui::SameLine(0.0f,gap);}
                if(ApexUi::TextButton("Delete##Now",nullptr,del?ButtonKind::Danger:ButtonKind::Secondary)) {
                    if(!del) s.confirmDelete=key,s.confirmUpdate.clear();
                    else {
                        std::string error;
                        if(ApexConfig::DeleteProfile(item.name,&error)) {
                            ShowNotice(I18n::Trf("Deleted \"{}\"",item.name));
                            if(!PresetShortcut(key).Empty()) SetPresetShortcut(key,{}); // its shortcut goes with it
                            s.dialog=ProfilesState::None; s.scrollTop=true;
                        } else ProfileMessage(I18n::Trf("Could not delete \"{}\": {}",item.name,error),true);
                        s.confirmDelete.clear(); s.listDirty=true;
                    }
                }
                ApexUi::EndControlRow();
            }
        }
    }
    ApexUi::EndCard();
}

// A preset in the library: its ring, name and what it is for, its shortcut, and Apply. The tile opens its page.
std::string PresetAbout(const ProfileItem& item) {
    return item.builtin>=0?std::string(I18n::Tr(ApexPresets::Get(item.builtin).description)):(item.parts&~kPartsExtra)==(ApexConfig::kProfilePartsAll&~kPartsExtra)?std::string(I18n::Tr("Your whole setup")):ProfilePartsText(item.parts&~kPartsExtra);
}
// (tall: a description of this group needs its second line)
void PresetTile(const ProfileItem& item, float width, const std::string& keys, bool tall) {
    auto& s=g_profiles;
    const float u=ApexUi::Unit(), units=tall?180.0f:164.0f, h=units*u, pad=ApexUi::kSpace4*u, r=24.0f*u;
    const std::string key=item.Key(), name=PresetShownName(item);
    const std::string about=PresetAbout(item);
    ImGui::PushID(key.c_str());
    ApexUi::ChoiceTileOptions o; o.heightUnits=units; o.selected=item.applied; o.bare=true; // (drawn here: the ring over the words)
    const ImVec2 p=ImGui::GetCursorScreenPos();
    if(s.focusTile && s.open==key) ImGui::SetKeyboardFocusHere(), s.focusTile=false; // (back from its page)
    const auto tile=ApexUi::ChoiceTile("##Tile",o,width);
    const bool rightClick=ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(p,ImVec2(p.x+width,p.y+h)) && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    ImDrawList* dl=ImGui::GetWindowDrawList();
    DrawPresetRing(ImVec2(p.x+pad+r,p.y+pad+r),r,item.icon,item.parts,item.same,item.applied);
    // the state, or the shortcut, at the top right
    const float moreS=28.0f*u; float right=p.x+width-pad;
    ImGui::SetCursorScreenPos(ImVec2(right-moreS+6.0f*u,p.y+pad-4.0f*u));
    const bool more=ApexUi::IconButton("##More",IconId::Ellipsis,"More options",false,28.0f);
    right-=moreS;
    if(const std::string tag=keys.empty()?std::string():ShortcutTag(keys,right-(p.x+pad+2.0f*r+8.0f*u)); !tag.empty()) {
        const ImVec2 cs=ApexUi::ChipSize(tag.c_str());
        ApexUi::BadgeChip(dl,ImVec2(right-cs.x,p.y+pad-4.0f*u+(moreS-cs.y)*0.5f),tag.c_str());
    }
    // name, description (two lines at most)
    const float x=p.x+pad, room=width-2.0f*pad;
    float y=p.y+pad+2.0f*r+10.0f*u;
    ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize());
    std::string fitted;
    const bool cut=ApexUi::FitClosedText(name,room,fitted);
    dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(VioletTheme::kText)),(cut?fitted:name).c_str());
    y+=ImGui::GetTextLineHeight()+2.0f*u;
    ImGui::PopFont();
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    std::string_view rest=about;
    if(tall && ImGui::CalcTextSize(about.c_str()).x>room) {
        const char* end=ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(),about.data(),about.data()+about.size(),room);
        dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(VioletTheme::kTextMuted)),about.data(),end);
        y+=ImGui::GetTextLineHeight();
        rest.remove_prefix(size_t(end-about.data()));
        while(!rest.empty() && rest.front()==' ') rest.remove_prefix(1);
    }
    std::string line; const bool shortened=ApexUi::FitClosedText(rest,room,line);
    if(!shortened) line=rest;
    dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(VioletTheme::kTextMuted)),line.c_str());
    ImGui::PopFont();
    // the foot: how much of it is on now, and Apply
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    const unsigned parts=item.parts&~kPartsExtra;
    const int n=std::popcount(parts), same=std::popcount(item.same&parts);
    const float applyW=ApexUi::ButtonWidth("Apply",false), footY=p.y+h-pad+2.0f*u-ImGui::GetFrameHeight();
    const std::string state=item.applied?std::string(I18n::Tr("In use")):key==s.appliedKey?std::string(I18n::Tr("Changed by you")):!n?std::string(I18n::Tr("Empty")):I18n::Trf("{} of {} parts match",same,n);
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    std::string foot; const float footRoom=room-(item.applied?0.0f:applyW+8.0f*u);
    bool footCut=ApexUi::FitClosedText(state,footRoom,foot);
    if(footCut && n && !item.applied && key!=s.appliedKey) foot=std::format("{}/{}",same,n); // (a narrow tile)
    dl->AddText(ImVec2(x,footY+(ImGui::GetFrameHeight()-ImGui::GetTextLineHeight())*0.5f),ImGui::GetColorU32(Col(item.applied||key==s.appliedKey?VioletTheme::kAccentText:VioletTheme::kTextMuted)),(footCut?foot:state).c_str());
    ImGui::PopFont();
    if(!item.applied) {
        ImGui::SetCursorScreenPos(ImVec2(p.x+width-pad-applyW,footY));
        ImGui::BeginDisabled(Loading() || !parts);
        // one click applies the parts everyone uses (not Shortcuts or Developer); Undo is in the toast
        if(ApexUi::TextButton("Apply")) LoadProfileItem(item,parts);
        ImGui::EndDisabled();
    }
    if(shortened && ImGui::IsMouseHoveringRect(p,ImVec2(p.x+width,footY)) && tile.hovered) ApexUi::ShowFullText(name+"\n"+about);
    if(more) ApexUi::OpenActionMenu("Actions");
    else if(rightClick) ImGui::OpenPopup("Actions");
    if(ApexUi::BeginActionMenu("Actions",name.c_str())) {
        {
            const ApexUi::ControlSizeScope menu(ApexUi::ControlSize::Compact);
            const auto done=[] {ImGui::CloseCurrentPopup();};
            const ProfileItem copy=item;
            if(ApexUi::ActionMenuItem("Choose what to apply",IconId::Layers,item.parts!=0 && !Loading())) StartPresetDialog(ProfilesState::Apply,&copy),done();
            if(ApexUi::ActionMenuItem(keys.empty()?"Assign shortcut":"Change shortcut",IconId::Keyboard,item.parts!=0)) g_presetKeyEditing=key,g_presetKeyEditingName=name,g_presetKeyOpenEditor=true,done();
            if(ApexUi::ActionMenuItem("Remove shortcut",IconId::X,!keys.empty())) SetPresetShortcut(key,{}),done();
            ApexUi::MenuSeparator();
            if(ApexUi::ActionMenuItem("Share\xE2\x80\xA6",IconId::Share2)) StartPresetDialog(ProfilesState::Export,&copy),done();
            if(item.builtin<0) { // (both ask on its page)
                if(ApexUi::ActionMenuItem("Update with current setup",IconId::Save,item.parts!=0)) StartPresetDialog(ProfilesState::Apply,&copy),s.confirmUpdate=key,done();
                if(ApexUi::ActionMenuItem("Delete",IconId::Trash2)) StartPresetDialog(ProfilesState::Apply,&copy),s.confirmDelete=key,done();
            }
        }
        ApexUi::EndActionMenu();
    }
    if(tile.clicked) {const ProfileItem copy=item; StartPresetDialog(ProfilesState::Apply,&copy);}
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width,h));
}

// The setup now: the preset it is, or what sets it apart from the last one applied, and how to keep it
void SetupHero() {
    auto& s=g_profiles;
    const ProfileItem *used=nullptr, *last=nullptr;
    for(const auto& item:s.list) {
        if(item.applied && (!used || item.Key()==s.appliedKey)) used=&item;
        if(item.Key()==s.appliedKey) last=&item;
    }
    const float u=ApexUi::Unit(), pad=ApexUi::kSpace4*u, r=34.0f*u, w=ImGui::GetContentRegionAvail().x;
    const bool own=last && last->builtin<0 && !used;
    const char* first=used?"Save a copy":own?"Update preset":"Save as preset";
    const float firstW=ApexUi::ButtonWidth(first,true), secondW=own?ApexUi::ButtonWidth("Save as new",false)+ApexUi::kSpace2*u:0.0f;
    const bool narrow=w-2.0f*pad-2.0f*r-pad-firstW-secondW<170.0f*u;
    const float h=(narrow?152.0f:108.0f)*u;
    const ImVec2 p=ImGui::GetCursorScreenPos(), q(p.x+w,p.y+h);
    ImDrawList* dl=ImGui::GetWindowDrawList();
    dl->AddRectFilled(p,q,ImGui::GetColorU32(Col(VioletTheme::kCardBg)),VioletTheme::kRadiusCard*u);
    dl->AddRect(p,q,ImGui::GetColorU32(Col(VioletTheme::kCardBorder)),VioletTheme::kRadiusCard*u);
    const ProfileItem* shown=used?used:last;
    const float cy=p.y+54.0f*u;
    DrawPresetRing(ImVec2(p.x+pad+r,cy),r,shown?shown->icon:IconId::SlidersHorizontal,shown?shown->parts:ApexConfig::kProfilePartsAll,shown?shown->same:0,used!=nullptr);
    const float x=p.x+pad+2.0f*r+pad, room=(narrow?q.x-pad:q.x-pad-firstW-secondW-pad)-x;
    const std::string name=used?PresetShownName(*used):last?I18n::Trf("{}, with changes",PresetShownName(*last)):std::string(I18n::Tr("Custom setup"));
    const std::string line=used?std::string(I18n::Tr("Your setup matches this preset")):last?I18n::Trf("Different now: {}",ProfilePartsText(last->parts&s.appliedParts&~last->same&~kPartsExtra)):std::string(I18n::Tr("Not saved yet"));
    const float lineH=ImGui::GetTextLineHeight(), boldH=VioletTheme::BaseFontSize()*ApexUi::kDisplayScale*1.36f;
    float y=cy-(2.0f*lineH+boldH+4.0f*u)*0.5f;
    const auto text=[&](const std::string& t,unsigned rgb) {std::string f;const bool cut=ApexUi::FitClosedText(t,room,f);dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(rgb)),(cut?f:t).c_str());};
    text(I18n::Tr("In use now"),VioletTheme::kTextMuted); y+=lineH+2.0f*u;
    ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kDisplayScale);
    text(name,VioletTheme::kText); y+=ImGui::GetTextLineHeight()+2.0f*u;
    ImGui::PopFont();
    text(line,used?VioletTheme::kAccentText:VioletTheme::kTextMuted);
    {
        ImGui::SetCursorScreenPos(ImVec2(q.x-pad-firstW-secondW,narrow?q.y-16.0f*u-ImGui::GetFrameHeight():cy-ImGui::GetFrameHeight()*0.5f));
        if(own) {if(ApexUi::TextButton("Save as new")) StartPresetDialog(ProfilesState::Save); ImGui::SameLine(0.0f,ApexUi::kSpace2*u);}
        if(ApexUi::IconTextButton(first,IconId::Save,nullptr,used?ButtonKind::Secondary:ButtonKind::Primary)) {
            if(own) {const ProfileItem copy=*last; StartPresetDialog(ProfilesState::Apply,&copy); s.confirmUpdate=copy.Key();} else StartPresetDialog(ProfilesState::Save);
        }
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w,h));
    ApexUi::CardGap();
}

void ReadPresetList(ProfilesState& s) {
    s.list.clear();
    const auto split=[](ProfileItem& item) {
        for(int i:kPartOrder) if(item.parts>>i&1) {toml::table part=item.state; ApexConfig::KeepProfileParts(part,1u<<i); item.byPart.push_back({1u<<i,std::move(part)});}
    };
    for(const auto& name:ApexConfig::ListProfiles()) {
        ProfileItem item{name,IconId::Bookmark,0}; toml::table state;
        if(ApexConfig::ReadProfile(name,state)) {item.parts=ApexConfig::ProfilePartsOf(state);item.icon=ApexUi::IconFromName(state["meta"]["icon"].value_or(std::string("bookmark")));item.state=std::move(state);}
        split(item); s.list.push_back(std::move(item));
    }
    for(int i=0;i<ApexPresets::kCount;++i) {
        const auto& preset=ApexPresets::Get(i); toml::table state; ApexPresets::Read(i,state);
        const unsigned parts=ApexConfig::ProfilePartsOf(state);
        ProfileItem item{preset.name,ApexUi::IconFromName(preset.icon),parts,i,std::move(state)};
        split(item); s.list.push_back(std::move(item));
    }
    s.listDirty=false;
    s.matchedAt=-1.0;
}

void ClosePresetFlow() {
    if(g_profilePickerBusy) return;
    g_profiles.dialog=ProfilesState::None; g_profiles.scrollTop=true; g_profiles.message.clear(); g_profiles.confirmReplace.clear();
}

// Home's first card: the Atmosphere style and the preset in use, each half with its own mark; a click opens its page
void NowTiles() {
    if (ApexUi::FilterActive()) return;
    auto& s = g_profiles;
    if (s.listDirty) ReadPresetList(s);
    UpdatePresetMatches(s);
    const ProfileItem *used = nullptr, *last = nullptr;
    for (const auto& item : s.list) {
        if (item.applied && (!used || item.Key() == s.appliedKey)) used = &item;
        if (item.Key() == s.appliedKey) last = &item;
    }
    const float u = ApexUi::Unit(), pad = ApexUi::kSpace4 * u, width = ImGui::GetContentRegionAvail().x;
    const bool two = width >= 440.0f * u, roomy = width >= 560.0f * u; // (one under the other in a narrow window)
    const float r = (roomy ? 40.0f : 24.0f) * u, half = roomy ? 120.0f * u : 80.0f * u, w = two ? width * 0.5f : width, h = two ? half : 2.0f * half;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float round = VioletTheme::kRadiusCard * u;
    dl->AddRectFilled(o, ImVec2(o.x + width, o.y + h), ImGui::GetColorU32(Col(VioletTheme::kCardBg)), round);
    const auto part = [&](int at, const char* id, const char* caption, const std::string& name, const std::string& line, auto&& mark) {
        const ImVec2 p(two ? o.x + at * w : o.x, two ? o.y : o.y + at * half), q(p.x + w, p.y + half);
        ImGui::SetCursorScreenPos(p);
        const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, half), ImGuiButtonFlags_EnableNav), hovered = ImGui::IsItemHovered();
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (const float over = ApexUi::Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast); over > 0.0f)
            dl->AddRectFilled(p, q, ImGui::GetColorU32(ImVec4(Col(VioletTheme::kHoverBg).x, Col(VioletTheme::kHoverBg).y, Col(VioletTheme::kHoverBg).z, Col(VioletTheme::kHoverBg).w * over)), round,
                              two ? at ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft : at ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersTop);
        const float cy = (p.y + q.y) * 0.5f, x = p.x + pad + 2.0f * r + pad, icon = ApexUi::kIconSmall * u, room = q.x - pad - icon - ApexUi::kSpace2 * u - x;
        mark(ImVec2(p.x + pad + r, cy));
        const auto text = [&](const char* t, unsigned rgb, ImFont* font, float scale, float y) {
            ImGui::PushFont(font, VioletTheme::BaseFontSize() * scale);
            std::string f;
            const bool cut = ApexUi::FitClosedText(t, room, f);
            dl->AddText(ImVec2(x, y - ImGui::GetTextLineHeight() * 0.5f), ImGui::GetColorU32(Col(rgb)), cut ? f.c_str() : t);
            if (cut && hovered) ApexUi::ShowFullText(t);
            ImGui::PopFont();
        };
        text(I18n::Tr(caption), VioletTheme::kTextMuted, nullptr, ApexUi::kSmallScale, cy - 22.0f * u);
        text(name.c_str(), VioletTheme::kText, VioletTheme::BoldFont(), ApexUi::kCardTitleScale, cy);
        text(line.c_str(), VioletTheme::kTextMuted, nullptr, ApexUi::kSmallScale, cy + 22.0f * u);
        ApexUi::DrawIcon(dl, IconId::ChevronRight, ImVec2(q.x - pad - icon, cy - icon * 0.5f), icon, ImGui::GetColorU32(Col(hovered ? VioletTheme::kText : VioletTheme::kTextMuted)));
        return clicked;
    };
    const bool sky = SkyOn();
    const int changes = sky && SkyLight::StyleEdited() ? SkyLight::ChangeCount() : 0;
    const std::string state = !sky ? I18n::Tr("Off") : !SkyLight::StyleEdited() ? I18n::Tr("In use") : changes == 0 ? I18n::Tr("Changed by you") : changes == 1 ? I18n::Tr("1 change by you") : I18n::Trf("{} changes by you", changes);
    if (part(0, "##Style", "Atmosphere", sky ? SkyLight::StyleName() : std::string(I18n::Tr("The game's sky")), state, [&](ImVec2 c) { SkyLight::DrawStyleDial(c.x, c.y, r); }))
        Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub));
    const ProfileItem* shown = used ? used : last;
    if (part(1, "##Setup", "Preset", shown ? PresetShownName(*shown) : std::string(I18n::Tr("Custom setup")), I18n::Tr(used ? "In use" : last ? "Changed by you" : "Not saved yet"), [&](ImVec2 c) {
            DrawPresetRing(c, r, shown ? shown->icon : IconId::SlidersHorizontal, shown ? shown->parts : ApexConfig::kProfilePartsAll, shown ? shown->same : 0, used != nullptr);
        }))
        Go(PageProfiles);
    // the hairline between the halves, then the card's outline over their hover fills
    const ImU32 hair = ImGui::GetColorU32(Col(VioletTheme::kCardBorder));
    if (two) dl->AddRectFilled(ImVec2(std::floor(o.x + w), o.y + pad), ImVec2(std::floor(o.x + w) + 1.0f, o.y + h - pad), hair);
    else dl->AddRectFilled(ImVec2(o.x + pad, std::floor(o.y + half)), ImVec2(o.x + width - pad, std::floor(o.y + half) + 1.0f), hair);
    dl->AddRect(o, ImVec2(o.x + width, o.y + h), hair, round);
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(width, h));
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, ApexUi::kSpace4 * u - 2.0f * ImGui::GetStyle().ItemSpacing.y))); // (as between two cards)
}

void ProfilesTab() {
    auto& s=g_profiles;
    if(s.listDirty) ReadPresetList(s);
    UpdatePresetMatches(s);
    ImGui::PushID("Profiles");
    if(ApexUi::FilterActive()) { // the search results: each preset as a row
        for(const auto& item:s.list) {
            if(item.builtin<0) ApexUi::SetNextRowUntranslated();
            ImGui::PushID(item.Key().c_str());
            if(ApexUi::BeginControlRow(item.name.c_str(),item.builtin>=0?ApexPresets::Get(item.builtin).description:"One of your presets",ApexUi::ButtonWidth("Apply",true),item.icon)) {
                ImGui::BeginDisabled(Loading() || !(item.parts&~kPartsExtra));
                if(ApexUi::IconTextButton("Apply",IconId::Check)) LoadProfileItem(item,item.parts&~kPartsExtra);
                ImGui::EndDisabled();
                ApexUi::EndControlRow();
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        return;
    }
    TakePickedFile();
    if(std::exchange(s.scrollTop,false)) {ImGui::SetScrollY(0.0f); s.matchedAt=-1.0; ApexUi::StartPageMotion(s.dialog==ProfilesState::None?-1:1); s.focusTile=s.dialog==ProfilesState::None && ImGui::GetCurrentContext()->NavCursorVisible;}
    if(s.dialog!=ProfilesState::None) {
        PresetFlow();
        ImGui::PopID();
        return;
    }
    const float u=ApexUi::Unit(), gap=ApexUi::kSpace3*u;
    // the title, with the two ways a preset travels beside it
    const float titleTop=ImGui::GetCursorPosY(), content=ImGui::GetContentRegionAvail().x, startX=ImGui::GetCursorPosX();
    const float importW=ApexUi::ButtonWidth("Import",true), shareW=ApexUi::ButtonWidth("Share",true), actions=importW+shareW+ApexUi::kSpace2*u;
    const bool beside=content-actions-gap-(ApexUi::kPageTile+20.0f)*u>=ImGui::CalcTextSize(I18n::Tr("Save how the game looks now and switch looks in one click")).x;
    ApexUi::PageTitle("Presets","Save how the game looks now and switch looks in one click");
    const float after=ImGui::GetCursorPosY();
    if(beside) ImGui::SetCursorPos(ImVec2(startX+content-actions,titleTop+std::max(0.0f,(after-titleTop-ApexUi::kSpace4*u-ImGui::GetFrameHeight())*0.5f)));
    if(ApexUi::IconTextButton("Import",IconId::Download,"Open a preset file someone shared")) StartPresetDialog(ProfilesState::Import);
    ImGui::SameLine(0.0f,ApexUi::kSpace2*u);
    if(ApexUi::IconTextButton("Share",IconId::Share2,"Make a file another player can open")) StartPresetDialog(ProfilesState::Export);
    if(beside) {ImGui::SetCursorPos(ImVec2(startX,after)); ImGui::Dummy(ImVec2(0.0f,0.0f)); ImGui::SetCursorPosY(after);}
    else ApexUi::CardGap();
    if(!s.message.empty() && s.messageError) ApexUi::IconNote(IconId::TriangleAlert,s.message.c_str(),VioletTheme::kError);
    Looks::OfferCard(); // after importing a preset whose look needs packs that are not here: Download or Not now
    SetupHero();
    const auto presetKeys=ApexConfig::GetUi().profileShortcuts;
    float width=0.0f;
    const bool any=std::any_of(s.list.begin(),s.list.end(),[](const ProfileItem& item) {return item.builtin<0;});
    for(const bool mine:{any,!any}) { // the player's own first, once there are some
        ApexUi::GalleryHeading(mine?IconId::Bookmark:IconId::Sparkles,mine?"My presets":"Apex presets");
        if(mine && !any) {ImGui::Indent(ApexUi::kSpace4*u); ApexUi::MutedText("Presets you save or import appear here"); ImGui::Unindent(ApexUi::kSpace4*u); ApexUi::CardGap(); continue;}
        const int columns=ApexUi::TileColumns(150.0f,3,&width);
        ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
        const bool tall=std::any_of(s.list.begin(),s.list.end(),[&](const ProfileItem& item) {return (item.builtin<0)==mine && ImGui::CalcTextSize(PresetAbout(item).c_str()).x>width-2.0f*ApexUi::kSpace4*u;});
        ImGui::PopFont();
        int n=0;
        for(size_t i=0;i<s.list.size() && !s.listDirty && s.dialog==ProfilesState::None;++i) {
            const auto& item=s.list[i];
            if((item.builtin<0)!=mine) continue;
            if(n%columns) ImGui::SameLine(0.0f,gap);
            else if(n) ImGui::Dummy(ImVec2(0.0f,std::max(0.0f,gap-2.0f*ImGui::GetStyle().ItemSpacing.y)));
            ++n;
            PresetTile(item,n%columns==0?ImGui::GetContentRegionAvail().x:width,Hotkeys::ComboText(PresetShortcut(presetKeys,item.Key())),tall);
        }
        ApexUi::CardGap();
    }
    if(ApexUi::IconTextButton("Open folder",IconId::ExternalLink,"The folder with your preset files")) OpenProfilesFolder();
    ApexUi::CardGap();
    ImGui::PopID();
}

// Settings > Menu > Settings and maintenance: the former Recovery card (Compatibility tab) as one row
void RecoveryRow() {
    const bool pending = ApexD3D::EffectsRestartPending();
    const char* label = pending ? "Restart pending" : "Restart Apex";
    if (ApexUi::BeginControlRow("Restart Apex##Recovery", "Restarts graphics resources while keeping your settings. This does not uninstall Apex",
                                ApexUi::ButtonWidth(label, true))) { // the label shown, so the button stays right-aligned
        ImGui::BeginDisabled(Loading() || !ApexD3D::Device() || pending);
        if (ApexUi::IconTextButton(label, IconId::RefreshCw)) ApexD3D::RequestEffectsRestart();
        ImGui::EndDisabled();
        ApexUi::EndControlRow();
    }
}

// The RTX Remix bridge, step by step (README "Optional: RTX Remix bridge"), folded by default: how to install it, or
// how to remove it once installed. Windows only (under Wine / Proton the game's d3d9.dll is Proton's).
void BridgeGuide() {
    const bool installed = Platform::RemixBridge();
    if (!ApexUi::BeginAdvanced("BridgeGuide", installed ? "RTX Remix bridge: how to remove" : "RTX Remix bridge: how to install")) return;
    static const std::wstring bin = [] { // Game\\Bin: the folder of the running exe
        wchar_t path[MAX_PATH] = {};
        const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring p(path, n);
        return p.substr(0, p.find_last_of(L'\\') + 1);
    }();
    static const bool eaApp = [] { // TS3.exe (EA app) instead of TS3W.exe (Steam, disc)
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        const wchar_t* name = wcsrchr(path, L'\\');
        return name && _wcsicmp(name + 1, L"TS3.exe") == 0;
    }();
    if (!installed) {
        ApexUi::MutedText(kBridgeText);
        ApexUi::MutedText("The picture stays the same. It replaces the d3d9.dll in Game\\Bin.");
        std::vector<const char*> steps{"Close the game.", "Download Apex-Radiance-RTX-Remix-bridge.zip from the releases page.",
                                       "In Game\\Bin, move any d3d9.dll (DXVK) to a backup folder.",
                                       "Unzip the package into Game\\Bin, keeping the .trex folder."};
        if (eaApp) steps.push_back("In both bridge.conf files, set client.targetProcess = TS3.exe");
        steps.push_back("Start the game: this page then shows RTX Remix bridge: Installed.");
        ApexUi::NumberedSteps(steps.data(), static_cast<int>(steps.size()));
        ApexUi::Gap(ApexUi::kSpace2);
        if (ApexUi::IconTextButton("Download##BridgeGuide", IconId::Download, "Opens the Apex Radiance releases page on GitHub, where the bridge is a separate download",
                                   ButtonKind::Primary))
            OpenPage(kApexReleasesUrl);
        ImGui::SameLine(0.0f, ApexUi::kSpace3 * ApexUi::Unit());
    } else {
        static const char* const kRemove[] = {"Close the game, delete d3d9.dll, bridge.conf, dxvk.conf and .trex from Game\\Bin.",
                                              "Then put your old d3d9.dll back, if you had one."};
        ApexUi::NumberedSteps(kRemove, 2);
        ApexUi::IconNote(IconId::Info, "For a bug report, attach rtx-remix\\logs with Apex's log.");
        ApexUi::Gap(ApexUi::kSpace2);
    }
    if (ApexUi::IconTextButton("Open Game\\Bin", IconId::ExternalLink, "Opens the game's Bin folder in Explorer")) OpenPage(bin.c_str());
    ApexUi::EndAdvanced();
}

void CompatibilityTab() {
    ImGui::PushID("Compatibility");
    if (ApexUi::BeginCard("##Card")) {
        // (the tab is its title: no header repeating it)
        ApexUi::OpenIconColumn();
        const Startup startup = g_startup.load();
        InfoRow(APEX_PRODUCT_NAME, startup == Startup::Running ? "Running" : startup == Startup::Loading ? "Starting\xE2\x80\xA6" : "Off (old combined build found)",
                startup == Startup::Running ? IconId::CircleCheck : IconId::Info, startup == Startup::Running ? VioletTheme::kSuccess : VioletTheme::kTextMuted);
        InfoRow("Game", GetGameVersionName());
        const std::string& host = Platform::Get().host; // (wine_get_host_version: "Linux ...", "Darwin ..." for macOS)
        InfoRow("Platform", Platform::SteamDeck()               ? "Steam Deck (Proton)"
                            : !Platform::UnderWine()            ? "Windows"
                            : host.starts_with("Linux")         ? "Linux (Proton)"
                            : host.starts_with("Darwin")        ? "macOS (Wine)"
                                                                : "Wine");
        // Detected: a green check before the value; missing: a muted info mark
        const bool s3ssLoaded = S3SSDetect::Scan().s3ssLoaded;
        if (!S3SSMissing() && !S3SSTexturesShown()) InfoRow("Sims3SettingsSetter", s3ssLoaded ? "Installed" : "Not installed", s3ssLoaded ? IconId::CircleCheck : IconId::Info,
                s3ssLoaded ? VioletTheme::kSuccess : VioletTheme::kTextMuted);
        const bool dxvk = DxvkLoaded();
        if (!DxvkMissing()) InfoRow("DXVK", dxvk ? "Installed" : Platform::UnderWine() ? "Not in use (WineD3D)" : "Not installed", dxvk ? IconId::CircleCheck : IconId::Info,
                dxvk ? VioletTheme::kSuccess : VioletTheme::kTextMuted);
        if (Platform::RemixBridge()) InfoRow("RTX Remix bridge", "Installed", IconId::CircleCheck, VioletTheme::kSuccess);
        // other performance mods: a row only when installed (Apex does not suggest them)
        const S3PPSettings::State& s3pp = S3PPSettings::Get();
        if (s3pp.ts3native) InfoRow("Sims 3 Modernization", "Installed", IconId::CircleCheck, VioletTheme::kSuccess);
        if (s3pp.s3pp) {
            const bool change = S3PPSettings::Recommended();
            InfoRow("Sims 3 Performance Patch", s3pp.turnedOff ? "Restart the game to apply" : change ? "Settings to change" : "Installed",
                    change ? IconId::TriangleAlert : IconId::CircleCheck, change ? VioletTheme::kWarning : VioletTheme::kSuccess);
        }
        if (Platform::SteamDeck()) { // the Deck's graphics share its memory bandwidth: the screen effects cost the most there
            if (ApexUi::BeginControlRow("Steam Deck", "The Performance preset turns off Ambient Occlusion, Depth Blur and the picture filters, which cost the most on "
                                                      "the Steam Deck. Lighting stays as it is.", ApexUi::ButtonWidth("Load Performance##Deck", true))) {
                if (ApexUi::IconTextButton("Load Performance##Deck", IconId::SlidersHorizontal, "Loads the Performance preset, without its lighting part"))
                    LoadBuiltinProfileNow(0, ApexConfig::kPartColor | ApexConfig::kPartDepthBlur | ApexConfig::kPartEdgeSmoothing |
                                                 ApexConfig::kPartPerformance | ApexConfig::kPartAmbientOcclusion);
                ApexUi::EndControlRow();
            }
        }
        if (AnythingRecommended()) { // shown even after the Overview card and the start note were dismissed
            ApexUi::CardGroup("Recommended");
            RecommendedItems();
        }
        if (BridgeSuggested()) {
            ApexUi::CardGroup("Optional");
            if (ApexUi::BeginControlRow("RTX Remix bridge", kBridgeText, ApexUi::ButtonWidth("Download##Bridge", true))) {
                if (ApexUi::IconTextButton("Download##Bridge", IconId::Download, "Opens the Apex Radiance releases page on GitHub, where the bridge is a separate download",
                                           ButtonKind::Primary))
                    OpenPage(kApexReleasesUrl);
                ApexUi::EndControlRow();
            }
        }
        if (!Platform::UnderWine()) BridgeGuide();
        if (ApexUi::BeginAdvanced("Details##Compatibility", "Details")) {
            ApexUi::MutedText(("Sims3SettingsSetter: " + S3SSDetect::Summary()).c_str());
            ApexUi::MutedText(I18n::Trf("Settings: {}", ApexConfig::MigrationNote()).c_str());
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// The mod's own face: its logo, its name, what it is and the version
void AboutHero() {
    const float u = ApexUi::Unit(), logo = 72.0f * u, gap = 20.0f * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float top = ImGui::GetCursorPosY(), x = ImGui::GetCursorPosX();
    if (!ApexUi::DrawLogo(ImGui::GetWindowDrawList(), p, ImVec2(p.x + logo, p.y + logo), ImGui::GetStyle().Alpha))
        ApexUi::DrawIcon(ImGui::GetWindowDrawList(), IconId::Sparkles, p, logo, ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
    const float lineH = ImGui::GetTextLineHeight(), nameH = VioletTheme::BaseFontSize() * ApexUi::kDisplayScale * lineH / ImGui::GetFontSize();
    ImGui::Indent(logo + gap);
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 4.0f * u);
    ImGui::SetCursorPosY(top + std::fmax(0.0f, (logo - nameH - 2.0f * lineH - 8.0f * u) * 0.5f));
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * ApexUi::kDisplayScale);
    ImGui::TextWrapped("%s", APEX_PRODUCT_NAME);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextWrapped("%s", APEX_PRODUCT_TAGLINE);
    ImGui::TextWrapped("%s", I18n::Trf(kPublicBuild ? "Version {}" : "Version {} · Developer mode", APEX_VERSION_STRING).c_str());
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::Unindent(logo + gap);
    ImGui::SetCursorPos(ImVec2(x, std::fmax(ImGui::GetCursorPosY(), top + logo)));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}
void AboutTab() {
    ImGui::PushID("About");
    if (ApexUi::BeginCard("##Card") && !ApexUi::FilterActive()) AboutHero();
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Credits")) {
        ApexUi::CardHeader(IconId::Users, "Credits", "The people and projects behind Apex Radiance", nullptr, nullptr);
        ApexUi::CardDivider();
        ApexUi::CardGroup("People");
        for (const char* line : {APEX_PRODUCT_NAME " by @loinyx.",
                                 "Sims3SettingsSetter by sims3fiend: project origin and framework reference.",
                                 "Lot Streaming and the daytime bloom fixes: research and code by @idavidveiga.",
                                 "Scene update safety, new Performance and Ambient Occlusion options, and RTX Remix bridge fixes: contributions by @rodneypantonial.",
                                 "Shaders and Capture: contributed by @ModestPixels.",
                                 "Thanks to @boringbones for testing every build."}) CreditLine(line);
        ApexUi::Gap(ApexUi::kSpace2);
        ApexUi::CardGroup("Techniques");
        for (const char* line : {"FXAA 3.11: Timothy Lottes (NVIDIA).",
                                 "FidelityFX CAS: AMD (MIT).",
                                 "Smooth flat surfaces in Ambient Occlusion: based on Intel's XeGTAO (MIT).",
                                 "Upper-floor ground light: Arro's technique, adapted in Apex Radiance.",
                                 "Shadows: inspired by LazyDuchess's Shadow Extender.",
                                 "Body hair fix: inspired by LazyDuchess's ShaderTweaks.",
                                 "Restart host: adapted from Dalexlol's wrapper in sims3-modernization."}) CreditLine(line);
        ApexUi::Gap(ApexUi::kSpace2);
        ApexUi::CardGroup("Libraries and shaders");
        for (const char* line : {"RTX Remix bridge: NVIDIA (MIT), ported to The Sims 3 by dalexlol and alexvixell35-stack in sims3-modernization; DXVK by Philip Rebohle (zlib).",
                                 "Built-in ReShade shaders: CeeJay.dk (SweetFX), bacondither, prod80, AMD (FidelityFX CAS), Daodan317081 (RetroTint).",
                                 "ReShade FX compiler: crosire (BSD-3-Clause).",
                                 "Shader packs: downloaded from their authors' GitHub, under each author's license.",
                                 "Libraries and licenses: Dear ImGui (MIT), Microsoft Detours (MIT), toml++ (MIT), SMAA - Jorge Jimenez et al. (MIT), miniz (MIT), Lucide icons (ISC)."}) CreditLine(line);
        if (ApexUi::BeginAdvanced("Licenses##About", "Third-party licenses")) {
            // Licence texts stay as written (untranslated); each title wraps too (narrow window, large text)
            auto licence = [](const char* title, const char* text, bool last) {
                ImGui::TextWrapped("%s", title);
                ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
                ImGui::TextWrapped("%s", text);
                ImGui::PopStyleColor();
                if (!last) ApexUi::Gap(ApexUi::kSpace2);
            };
            for (const auto& l : ReShadeShaders::kLicenses) licence(l.title, l.text, false);
            licence(ReShadeFx::kLicenseTitle, ReShadeFx::kLicense, false);
            licence(Miniz::kLicenseTitle, Miniz::kLicense, true);
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void SettingsPage() {
    static const char* const kNames[] = {"Menu", "Shortcuts", "Compatibility", "About"}; // (the section bar's words)
    static const int kValues[] = {SettingsMenu, SettingsShortcuts, SettingsCompatibility, SettingsAbout};
    static const char* const kLines[] = {"Language, size and what the menu shows", "The keys Apex Radiance listens to", "What runs beside Apex Radiance on this PC", "Who made it, and with what"};
    int at = 0;
    for (int i = 0; i < IM_COUNTOF(kNames); i++)
        if (kValues[i] == g_settingsTab) at = i;
    ApexUi::PageTitle(kNames[at], kLines[at]);
    switch (g_settingsTab) {
    case SettingsShortcuts: ShortcutsTab(); break;
    case SettingsProfiles: ProfilesTab(); break;
    case SettingsCompatibility: CompatibilityTab(); break;
    case SettingsAbout: AboutTab(); break;
    default: MenuTab(); break;
    }
}

// ---- search ----
// Every searchable part of the menu, one per page tab, in sidebar order. In the results each part is drawn in filter
// mode (ApexUi::BeginFilter): only its matching rows, each under the part's breadcrumb, which opens that page and tab.

struct SearchPart {
    const char* crumbPage; // the breadcrumb, "Page › Tab" (English keys, shown translated)
    const char* crumbTab;  // nullptr = the page alone
    int page;
    int* tab; // nullptr = a page without tabs
    int tabIndex;
    void (*draw)();
};

const SearchPart* SearchParts(int& count) {
    // In the sidebar's order (a page's results come in its tabs' order)
    static const SearchPart kParts[] = {
        {"Presets", nullptr, PageProfiles, nullptr, 0, ProfilesTab},
        {"Lighting", "Lamps & balance", PageLighting, &g_lightingTab, LightingLamps, [] { LampsTabContent(); NightLighting::DrawSimLightingCard(); NightLighting::DrawRefreshCard(); }},
        {"Lighting", "Outside", PageLighting, &g_lightingTab, LightingOutside, OutsideTabContent},
        {"Lighting", "Inside & floors", PageLighting, &g_lightingTab, LightingInside, InsideTabContent},
        {"Lighting", "Game fixes", PageLighting, &g_lightingTab, LightingFixes, [] { FixesTabContent(); NightLighting::DrawSimFixesCard(); }},
        {"Atmosphere", nullptr, PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub), SkyHubContent},
        {"Atmosphere", "Overall look", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Overall), [] { SkyPartContent(SkyAt(SkyPage::Overall)); }},
        {"Atmosphere", "Sun", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Sun), [] { SkyPartContent(SkyAt(SkyPage::Sun)); }},
        {"Atmosphere", "Sky & clouds", PageSkyLight, &g_skyPage, SkyAt(SkyPage::SkyClouds), [] { SkyPartContent(SkyAt(SkyPage::SkyClouds)); }},
        {"Atmosphere", "Weather", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Weather), [] { SkyPartContent(SkyAt(SkyPage::Weather)); }},
        {"Atmosphere", "Fog", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Fog), [] { SkyPartContent(SkyAt(SkyPage::Fog)); }},
        {"Atmosphere", "Water", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Water), [] { SkyPartContent(SkyAt(SkyPage::Water)); }},
        {"Atmosphere", "Night", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Night), [] { SkyPartContent(SkyAt(SkyPage::Night)); }},
        {"Atmosphere", "Lamps", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Lamps), [] { SkyPartContent(SkyAt(SkyPage::Lamps)); }},
        {"Shadows", nullptr, PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows), [] { SkyPartContent(SkyAt(SkyPage::Shadows)); }},
        {"Atmosphere", "Hour & weather studio", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hours), [] { SkyPartContent(SkyAt(SkyPage::Hours)); }},
        {"Water & Snow", nullptr, PageWaterSnow, nullptr, 0, WaterSnowContent},
        {"Color", "Adjust", PageColor, &g_colorTab, Picture::TabOverview, ColorOverview},
        {"Color", "Adjust", PageColor, &g_colorTab, Picture::TabBasic, [] { PictureRows(Picture::TabBasic); }},
        {"Color", "Adjust", PageColor, &g_colorTab, Picture::TabTones, [] { PictureRows(Picture::TabTones); }},
        {"Color", "Adjust", PageColor, &g_colorTab, Picture::TabColor, [] { PictureRows(Picture::TabColor); }},
        {"Color", "Adjust", PageColor, &g_colorTab, Picture::TabDetail, [] { PictureRows(Picture::TabDetail); }},
        {"Color", "Filters", PageColor, &g_colorTab, Picture::TabFilters, [] { Picture::Get().RenderFiltersUI(); }},
        {"Color", "LUTs", PageColor, &g_colorTab, Picture::TabLuts, [] { Picture::Get().RenderFiltersUI(true); }},
        {"Shaders", "Look", PageShaders, &g_shadersTab, Looks::kTabLook, ShadersLookContent},
        {"Shaders", "Installed shaders", PageShaders, &g_shadersTab, Looks::kTabInstalled, ShadersLibraryContent},
        {"Ambient Occlusion", nullptr, PageAmbientOcclusion, nullptr, 0, AmbientOcclusionContent},
        {"Depth Blur", nullptr, PageDepthBlur, nullptr, 0, DepthBlurContent},
        {"Edge Smoothing", nullptr, PageEdgeSmoothing, nullptr, 0, AntiAliasingContent},
        {"Banding Fix", nullptr, PageBanding, nullptr, 0, BandingTabContent},
        {"Display", nullptr, PageDisplay, nullptr, 0, DisplayContent},
        {"Performance", nullptr, PagePerformance, nullptr, 0, PerformanceCard},
        {"Lot Streaming", nullptr, PageLotStreaming, nullptr, 0, LotStreamingCards},
        {"Capture", "Screenshots", PageCapture, &g_captureTab, CaptureShots, CaptureShotsContent},
        {"Capture", "Video", PageCapture, &g_captureTab, CaptureVideo, CaptureVideoContent},
        {"Settings", "Menu", PageSettings, &g_settingsTab, SettingsMenu, MenuTab},
        {"Settings", "Shortcuts", PageSettings, &g_settingsTab, SettingsShortcuts, ShortcutsTab},
        {"Settings", "Compatibility", PageSettings, &g_settingsTab, SettingsCompatibility, CompatibilityTab},
        {"Report a problem", nullptr, PageReport, nullptr, 0, [] { ProblemTiles(); ReportCaptureCard(); }},
    };
    count = IM_COUNTOF(kParts);
    return kParts;
}

int PageMatches(); // below, with the places
void SearchResults() {
    ApexUi::PageTitle("Search", "Pages and settings that match; click a page name to open it");
    ImGui::PushID("SearchResults");
    int clicked = -1, drawn = 0;
    if (ApexUi::BeginCard("##Card")) {
        const int pages = PageMatches();
        int count = 0;
        const SearchPart* parts = SearchParts(count);
        if (!g_search[0]) count = 0; // a page was just opened: no query matches everything
        ApexUi::BeginFilter(g_search);
        for (int i = 0; i < count; i++) {
            ImGui::PushID(i);
            std::string crumb = I18n::Tr(parts[i].crumbPage);
            if (parts[i].crumbTab) crumb += std::string(" \xE2\x80\xBA ") + I18n::Tr(parts[i].crumbTab);
            ApexUi::SetFilterCrumb(crumb.c_str(), i);
            parts[i].draw();
            ImGui::PopID();
        }
        std::string row;
        drawn = ApexUi::EndFilter(&clicked, &row);
        if (drawn == 0 && !pages) {
            const std::string none = I18n::Trf("No settings match \"{}\"", static_cast<const char*>(g_search));
            ApexUi::MutedText(none.c_str());
        }
        if (clicked >= 0 && clicked < count) { // the page, its row scrolled to and pulsed
            Go(parts[clicked].page, parts[clicked].tab, parts[clicked].tabIndex);
            if (parts[clicked].tab == &g_skyPage && parts[clicked].tabIndex == SkyAt(SkyPage::Hours)) SkyLight::OpenStudio(SkyLight::Page::Hub, 7); // (its view from the start; Back: the hub)
            if (!row.empty()) ApexUi::FocusRow(row.c_str());
            g_search[0] = '\0';
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- What's new ----
// The first section of Help (the version under the rail opens it too): "What's new in 5.0" with a version picker, the
// featured card, the highlights, each a row that opens the setting it is about (Go, then ApexUi::FocusRow scrolls to the
// row and pulses it), then all of the series' lines folded; older series open from the picker as pages of their own
// (docs/ui.md, What's new). While a version's What's new is unread
// ([ui] changelog_seen) Help shows a dot.
// The rows the newest highlights point at get a "New" chip, and their place in the rail and the section bar a dot, until their page and tab are opened
// ([ui] new_rows_seen: the version, then the tour stop names of the targets already seen, "5.0.0 shadows lighting-lamps").

bool WhatsNewUnread() { return ApexConfig::GetUi().changelogSeen != ApexChangelog::Get(0).version; }

// A highlight's target, "<tour stop>|<row label>": the stop (nullptr: none) and the row's English label
const TourStop* TargetStop(std::string_view text, std::string* label) {
    const size_t bar = text.find('|');
    if (bar == std::string_view::npos) return nullptr;
    std::string_view name = text.substr(0, bar);
    if (name == "atmosphere") name = "sky"; // the area's player name; the stop keeps its id
    for (const TourStop& stop : kTour)
        if (!stop.special && name == stop.name) {
            *label = std::string(text.substr(bar + 1));
            return &stop;
        }
    return nullptr;
}

// The series of a version: "5.0" of "5.0.1"
std::string_view SeriesOf(std::string_view version) {
    const size_t a = version.find('.');
    return version.substr(0, a == std::string_view::npos ? a : version.find('.', a + 1));
}
// The changelog cut into series, newest first: the entries [first, last] of one "major.minor" (last = its x.y.0)
struct ChangeSeries {
    std::string name;
    int first = 0, last = 0;
};
const std::vector<ChangeSeries>& AllSeries() {
    static const std::vector<ChangeSeries> all = [] {
        std::vector<ChangeSeries> out;
        for (int i = 0; i < ApexChangelog::Count(); ++i) {
            const std::string_view s = SeriesOf(ApexChangelog::Get(i).version);
            if (out.empty() || out.back().name != s) out.push_back({std::string(s), i, i});
            else out.back().last = i;
        }
        return out;
    }();
    return all;
}
// The newest series' x.y.0: its highlights are the page's rows and the "New" targets (a patch has none of its own)
const ApexChangelog::Release& NewestBase() { return ApexChangelog::Get(AllSeries()[0].last); }

// One per newest highlight (index-aligned): the tour stop of its page and tab, and its row's English label
struct NewTarget {
    const TourStop* stop = nullptr; // nullptr: nothing to open
    std::string label;
};
const std::vector<NewTarget>& NewTargets() {
    static const std::vector<NewTarget> targets = [] {
        std::vector<NewTarget> out;
        const ApexChangelog::Release& r = NewestBase();
        const char* const* t = r.targets;
        for (const char* const* h = r.highlights; h && *h; ++h) {
            NewTarget target;
            if (t && *t) target.stop = TargetStop(*t++, &target.label);
            out.push_back(std::move(target));
        }
        return out;
    }();
    return targets;
}

std::string g_newSeen; // [ui] new_rows_seen, read once
bool g_newSeenRead = false;
bool NewTargetSeen(const NewTarget& t) {
    if (!g_newSeenRead) {
        g_newSeen = ApexConfig::GetUi().newRowsSeen;
        g_newSeenRead = true;
    }
    const std::string version = NewestBase().version;
    if (g_newSeen.rfind(version + " ", 0) != 0) return false; // (another version's list: nothing seen yet)
    return (g_newSeen + " ").find(" " + std::string(t.stop->name) + " ") != std::string::npos;
}
// The tour stop is on screen: its page, and its tab when it has one
bool OnStop(const TourStop& s) { return s.page == g_page && (!s.tab || *s.tab == s.value); }
// The targets on screen are seen; all: every target (a new installation: nothing is new to the player)
void MarkNewSeen(bool all) {
    std::string seen = NewestBase().version;
    bool changed = false;
    for (const NewTarget& t : NewTargets()) {
        if (!t.stop) continue;
        const bool was = NewTargetSeen(t);
        if (!was && !all && !OnStop(*t.stop)) continue;
        changed |= !was;
        if ((seen + " ").find(" " + std::string(t.stop->name) + " ") == std::string::npos) seen += std::string(" ") + t.stop->name;
    }
    if (!changed) return;
    g_newSeen = seen;
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    ui.newRowsSeen = seen; // [ui] new_rows_seen
    ApexConfig::SetUi(ui);
}

int ChangeCount(const ApexChangelog::Release& r) {
    int n = 0;
    for (const char* const* kind : {r.added, r.improved, r.fixed})
        for (const char* const* l = kind; l && *l; ++l) ++n;
    return n;
}

// A line about Apex Launcher (the series pages group them in their own card)
bool LauncherLine(std::string_view english) { return english.rfind("Apex Launcher", 0) == 0; }
int LauncherCount(const ChangeSeries& s, bool launcher) {
    int n = 0;
    for (int i = s.first; i <= s.last; ++i) {
        const ApexChangelog::Release& r = ApexChangelog::Get(i);
        for (const char* const* kind : {r.added, r.improved, r.fixed})
            for (const char* const* l = kind; l && *l; ++l) n += LauncherLine(*l) == launcher;
    }
    return n;
}
// A changelog date ("2026-12-06") in the menu language's words with its locale's own pattern: "December 6", with the year
// "December 6, 2026"; shortMonth: "Dec 6". LocaleDate when the text is no date or Windows has no pattern for it.
std::string WordDate(const char* iso, bool year, bool shortMonth) {
    static constexpr const wchar_t* kLocales[] = {L"en-US", L"pt-BR", L"es-ES", L"fr-FR", L"de-DE", L"it-IT", L"nl-NL",
                                                  L"pl-PL", L"ru-RU", L"cs-CZ", L"hu-HU", L"el-GR", L"da-DK", L"sv-SE",
                                                  L"nb-NO", L"fi-FI", L"ja-JP", L"ko-KR", L"zh-CN", L"zh-TW", L"th-TH"};
    static_assert(std::size(kLocales) == static_cast<size_t>(I18n::Lang::Count));
    SYSTEMTIME t{};
    if (std::sscanf(iso, "%4hu-%2hu-%2hu", &t.wYear, &t.wMonth, &t.wDay) != 3) return ApexUi::LocaleDate(iso);
    const wchar_t* locale = kLocales[static_cast<int>(I18n::Current())];
    wchar_t pattern[96]{};
    if (!GetLocaleInfoEx(locale, year ? LOCALE_SLONGDATE : LOCALE_SMONTHDAY, pattern, 96)) return ApexUi::LocaleDate(iso);
    std::wstring p = pattern;
    if (const size_t w = p.find(L"ddd"); w != std::wstring::npos) { // the long date without its weekday
        size_t b = w, e = w;
        while (e < p.size() && p[e] == L'd') ++e;
        if (w == 0) while (e < p.size() && (p[e] == L',' || p[e] == L' ')) ++e;
        else while (b > 0 && (p[b - 1] == L',' || p[b - 1] == L' ')) --b;
        p.erase(b, e - b);
        if (b > 0 && b < p.size() && p[b - 1] == L'\'' && p[b] == L'\'') p.erase(b - 1, 2); // (Thai: two quoted words would join into a quote)
    }
    if (const size_t m = p.find(L"MMMM"); shortMonth && m != std::wstring::npos) p.erase(m, 1);
    wchar_t out[96]{};
    if (!GetDateFormatEx(locale, 0, &t, p.c_str(), out, 96, nullptr)) return ApexUi::LocaleDate(iso);
    return ApexUtil::ToUtf8(out);
}
// "Dec 2 – Dec 6" (year: "Dec 2 – Dec 6, 2026"): the dates of a series' oldest and newest update
std::string SeriesDates(const ChangeSeries& s, bool year) {
    const char* from = ApexChangelog::Get(s.last).date;
    const char* to = ApexChangelog::Get(s.first).date;
    if (!*to) return from;
    if (!*from || !std::strcmp(from, to)) return WordDate(to, year, true);
    return WordDate(from, year && std::strncmp(from, to, 4) != 0, true) + " \xE2\x80\x93 " + WordDate(to, year, true);
}
std::string UpdateCount(const ChangeSeries& s) {
    const int n = s.last - s.first + 1;
    return n == 1 ? std::string(I18n::Tr("1 update")) : I18n::Trf("{} updates", n);
}

// One change: a muted dash in a hanging indent, then the line with its area ("Shadows:") muted. launcher: the line of a
// series page's Apex Launcher card, small and muted, its "Apex Launcher 2.5.5:" left out
void ChangeLine(const char* english, bool launcher) {
    const float u = ApexUi::Unit();
    std::string_view text = I18n::Tr(english);
    size_t area = 0;
    for (std::string_view sep : {std::string_view(": "), std::string_view("\xEF\xBC\x9A")}) { // also a CJK full-width colon
        const size_t at = text.find(sep);
        if (at != std::string_view::npos && at > 0 && at <= 48) { // (bytes: a Thai or Greek area runs past 32)
            area = at + sep.size();
            break;
        }
    }
    std::string own; // (a launcher line without its "Apex Launcher 2.5.5:" starts with a capital, a sentence of its own)
    if (launcher) {
        if (area && LauncherLine(text)) {
            own.assign(text.substr(area));
            if (!own.empty() && own[0] >= 'a' && own[0] <= 'z') own[0] = static_cast<char>(own[0] - 'a' + 'A');
            text = own;
        }
        area = 0;
    }
    if (launcher) ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    const ImU32 muted = ImGui::GetColorU32(Col(VioletTheme::kTextMuted));
    const ImU32 ink = ImGui::GetColorU32(Col(launcher ? VioletTheme::kTextMuted : 0xD6D6D6));
    const float x0 = ImGui::GetCursorPosX(), right = x0 + ImGui::GetContentRegionAvail().x;
    const char* kDash = "\xE2\x80\x93";
    const float indent = ImGui::CalcTextSize(kDash).x + 6.0f * u;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddText(p, muted, kDash);
    // the first line by hand (its area muted, then the rest), the lines after it wrapped at the same indent
    const char* s = text.data();
    const char* e = s + text.size();
    const char* cut = font->CalcWordWrapPosition(size, s, e, std::fmax(right - x0 - indent, 20.0f * u));
    if (cut <= s) cut = e; // (a word wider than the line: shown whole)
    const char* areaEnd = s + std::min(area, static_cast<size_t>(cut - s));
    float x = p.x + indent;
    if (areaEnd > s) {
        dl->AddText(font, size, ImVec2(x, p.y), muted, s, areaEnd);
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, s, areaEnd).x;
    }
    dl->AddText(font, size, ImVec2(x, p.y), ink, areaEnd, cut);
    while (cut < e && (*cut == ' ' || *cut == '\n')) ++cut;
    if (cut < e) ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
    ImGui::Dummy(ImVec2(right - x0, ImGui::GetTextLineHeight()));
    if (cut < e) {
        ImGui::PopStyleVar();
        ImGui::SetCursorPosX(x0 + indent);
        ImGui::PushTextWrapPos(right);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(launcher ? VioletTheme::kTextMuted : 0xD6D6D6));
        ImGui::TextUnformatted(cut, e);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    if (launcher) ImGui::PopFont();
}
// A version's lines under New, Improved and Fixed (the labels only for kinds it has)
void ReleaseLines(const ApexChangelog::Release& r) {
    const char* const* kinds[] = {r.added, r.improved, r.fixed};
    static const char* const kLabels[] = {"New", "Improved", "Fixed##Changes"}; // ("Fixed" alone is a fixed position)
    for (int k = 0; k < 3; ++k) {
        if (!kinds[k] || !*kinds[k]) continue;
        const std::string_view label = I18n::Tr(kLabels[k]); // (the whole key: TrLabel would look up "Fixed")
        ApexUi::CardGroup(std::string(label.substr(0, label.find("##"))).c_str());
        for (const char* const* line = kinds[k]; *line; ++line) ChangeLine(*line, false);
    }
}
// "4.3.10 · December 6", small and muted: a series page's update
void UpdateMeta(const ApexChangelog::Release& r) {
    const std::string meta = r.date[0] ? std::string(r.version) + " \xC2\xB7 " + WordDate(r.date, false, false) : std::string(r.version);
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextUnformatted(meta.c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

std::string g_wnSeries; // the older series page shown ("4.3"); empty: the newest series
bool g_wnTop = false;    // a series was picked: the page scrolls back to its top

// The title line's version field (the series shown) and its picker: the last five series, a line each, then every
// version on GitHub. The popup spans the page column, so nothing of the page peeks out at its sides.
void SeriesPicker(float lineTop, float lineH) {
    const float u = ApexUi::Unit();
    const std::vector<ChangeSeries>& all = AllSeries();
    const std::string& shown = g_wnSeries.empty() ? all[0].name : g_wnSeries;
    const ImVec2 back = ImGui::GetCursorPos();
    const float colLeft = ImGui::GetCursorScreenPos().x, colW = ImGui::GetContentRegionAvail().x;
    const ApexUi::ControlSizeScope sizeScope(ApexUi::ControlSize::Compact);
    // (the dropdowns' chevron: 12 units, 9 from the right edge, as BeginDropdown)
    const float h = ImGui::GetFrameHeight(), pad = ImGui::GetStyle().FramePadding.x, chev = 12.0f * u, chevInset = 9.0f * u;
    const float w = pad + ImGui::CalcTextSize(shown.c_str()).x + ApexUi::kSpace2 * u + chev + chevInset;
    ImGui::SetCursorPos(ImVec2(back.x + colW - w, lineTop + (lineH - h) * 0.5f));
    const bool open = ImGui::IsPopupOpen("##WnPicker");
    if (ImGui::Button("##WnVersion", ImVec2(w, h))) ImGui::OpenPopup("##WnPicker");
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(ImVec2(a.x + pad, (a.y + b.y - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(Col(VioletTheme::kText)), shown.c_str());
    ApexUi::DrawIcon(dl, IconId::ChevronDown, ImVec2(b.x - chevInset - chev, (a.y + b.y - chev) * 0.5f), chev,
                     ImGui::GetColorU32(Col(open || ImGui::IsItemHovered() ? VioletTheme::kAccent : VioletTheme::kTextMuted)));
    if (open) dl->AddRect(ImVec2(a.x + 1.0f, a.y + 1.0f), ImVec2(b.x - 1.0f, b.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kAccent)), ImGui::GetStyle().FrameRounding, 0, 1.5f * u);
    ImGui::SetNextWindowPos(ImVec2(colLeft - 4.0f * u, b.y + 6.0f * u));
    ImGui::SetNextWindowSize(ImVec2(colW + 8.0f * u, 0.0f));
    if (ImGui::BeginPopup("##WnPicker", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const int count = std::min<int>(5, static_cast<int>(all.size()));
        const float rowH = 48.0f * u, rowW = ImGui::GetContentRegionAvail().x;
        ImDrawList* pl = ImGui::GetWindowDrawList();
        for (int i = 0; i < count; ++i) {
            const ChangeSeries& s = all[i];
            const ApexChangelog::Release& base = ApexChangelog::Get(s.last);
            ImGui::PushID(i);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##Series", ImVec2(rowW, rowH), ImGuiButtonFlags_EnableNav)) {
                g_wnSeries = i == 0 ? std::string() : s.name;
                g_wnTop = true;
                ImGui::CloseCurrentPopup();
            }
            const bool here = s.name == shown, hovered = ImGui::IsItemHovered();
            if (here || hovered) pl->AddRectFilled(p, ImVec2(p.x + rowW, p.y + rowH), ImGui::GetColorU32(Col(VioletTheme::kSelectedBg)), 8.0f * u);
            if (here) pl->AddRectFilled(ImVec2(p.x, p.y + 12.0f * u), ImVec2(p.x + 3.0f * u, p.y + rowH - 12.0f * u), ImGui::GetColorU32(Col(VioletTheme::kAccent)), 1.5f * u);
            const float lineH1 = ImGui::GetTextLineHeight();
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
            const float lineH2 = ImGui::GetTextLineHeight();
            ImGui::PopFont();
            const float y = p.y + (rowH - lineH1 - 2.0f * u - lineH2) * 0.5f, x = p.x + ApexUi::kSpace3 * u, tx = x + 28.0f * u + ApexUi::kSpace2 * u;
            ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
            pl->AddText(ImVec2(x, p.y + (rowH - lineH1) * 0.5f), ImGui::GetColorU32(Col(VioletTheme::kText)), s.name.c_str());
            ImGui::PopFont();
            const char* headline = base.seriesHeadline ? base.seriesHeadline : base.headline;
            std::string text = headline ? I18n::Tr(headline) : "", cut;
            const float textW = p.x + rowW - ApexUi::kSpace3 * u - tx;
            pl->AddText(ImVec2(tx, y), ImGui::GetColorU32(Col(VioletTheme::kText)), ApexUi::FitClosedText(text, textW, cut) ? cut.c_str() : text.c_str());
            const ApexChangelog::Release& newest = ApexChangelog::Get(s.first);
            text = i == 0 ? std::string(I18n::Tr("This version")) + (newest.date[0] ? " \xC2\xB7 " + WordDate(newest.date, false, true) : std::string())
                          : SeriesDates(s, false) + " \xC2\xB7 " + UpdateCount(s);
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
            pl->AddText(ImVec2(tx, y + lineH1 + 2.0f * u), ImGui::GetColorU32(Col(VioletTheme::kTextMuted)), ApexUi::FitClosedText(text, textW, cut) ? cut.c_str() : text.c_str());
            ImGui::PopFont();
            ImGui::PopID();
        }
        const ImVec2 d = ImGui::GetCursorScreenPos();
        pl->AddLine(ImVec2(d.x, d.y), ImVec2(d.x + rowW, d.y), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
        ImGui::Dummy(ImVec2(0.0f, 1.0f));
        if (ApexUi::IconTextButton("Every version on GitHub", IconId::ExternalLink, "Opens the Apex Radiance releases page on GitHub in your browser"))
            OpenPage(kApexReleasesUrl);
        ImGui::EndPopup();
    }
    ImGui::SetCursorPos(back);
}
void ReleasesLink() {
    const char* label = "Every version on GitHub";
    if (ApexUi::IconTextButton(label, IconId::ExternalLink, "Opens the Apex Radiance releases page on GitHub in your browser")) OpenPage(kApexReleasesUrl);
    ApexUi::CardGap();
}

// The featured card of an x.y.0 (5.0: Atmosphere): its icon, name and Beta chip, one line under them, and Open
void FeaturedCard() {
    if (ApexUi::BeginCard("##Featured")) {
        const float u = ApexUi::Unit();
        const ApexUi::ControlSizeScope sizeScope(ApexUi::ControlSize::Compact);
        const float frameH = ImGui::GetFrameHeight(), lineH = ImGui::GetTextLineHeight(), w = ImGui::GetContentRegionAvail().x, col = ApexUi::kRowIconBox * u + ApexUi::kSpace3 * u;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float box = ApexUi::kRowIconBox * u, is = 24.0f * u;
        ApexUi::DrawIcon(dl, IconId::CloudSun, ImVec2(p.x + (box - is) * 0.5f, p.y + (lineH + 2.0f * u + VioletTheme::BaseFontSize() * ApexUi::kSmallScale * 1.3f - is) * 0.5f), is, ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
        const char* title = I18n::Tr("Atmosphere");
        ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
        dl->AddText(ImVec2(p.x + col, p.y + (lineH - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(Col(VioletTheme::kText)), title);
        const float titleW = ImGui::CalcTextSize(title).x;
        ImGui::PopFont();
        const ImVec2 chipAt(p.x + col + titleW + ApexUi::kSpace2 * u, p.y + (lineH - ApexUi::ChipSize("Beta").y) * 0.5f);
        const ImVec2 chip = ApexUi::BadgeChip(dl, chipAt, "Beta");
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(chipAt, ImVec2(chipAt.x + chip.x, chipAt.y + chip.y)))
            ImGui::SetTooltip("%s", I18n::Tr("Still being finished: your feedback helps"));
        ImGui::SetCursorScreenPos(ImVec2(p.x + w - ApexUi::ButtonWidth("Open", false), p.y + (lineH + 2.0f * u + VioletTheme::BaseFontSize() * ApexUi::kSmallScale * 1.3f - frameH) * 0.5f));
        if (ApexUi::TextButton("Open", "Open Atmosphere", ApexUi::ButtonKind::Accent)) Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub));
        ImGui::SetCursorScreenPos(ImVec2(p.x + col, p.y + lineH + 2.0f * u));
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        const std::string line = I18n::Tr("Edit the sun, sky, water, nights and lamps");
        std::string cut;
        const bool cutShort = ApexUi::FitClosedText(line, w - col, cut);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
        ImGui::TextUnformatted(cutShort ? cut.c_str() : line.c_str());
        ImGui::PopStyleColor();
        if (cutShort && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ApexUi::ShowFullText(line);
        ImGui::PopFont();
    }
    ApexUi::EndCard();
}

// The newest series: its title with the picker, the patches after its x.y.0 ("In 5.0.1"), the featured card, the
// highlights ("Also in 5.0"), each a row that opens its setting, and all of the x.y.0's lines folded
void NewestSeriesPage(const ChangeSeries& s) {
    const ApexChangelog::Release& newest = ApexChangelog::Get(s.first);
    const ApexChangelog::Release& base = ApexChangelog::Get(s.last);
    const std::string title = I18n::Trf("What's new in {}", s.name);
    const std::string sub = newest.date[0] ? I18n::Trf("Released {}", WordDate(newest.date, true, false)) : I18n::Trf("Version {}", newest.version);
    const float lineTop = ImGui::GetCursorPosY();
    ApexUi::PageTitle(title.c_str(), sub.c_str());
    SeriesPicker(lineTop, ApexUi::kPageTile * ApexUi::Unit());
    for (int i = s.first; i < s.last; ++i) { // (a patch never gets a featured card or highlights of its own)
        const ApexChangelog::Release& patch = ApexChangelog::Get(i);
        ImGui::PushID(i);
        if (ApexUi::BeginCard("##Patch")) {
            ApexUi::CardGroup(I18n::Trf("In {}", patch.version).c_str());
            ReleaseLines(patch);
        }
        ApexUi::EndCard();
        ImGui::PopID();
    }
    if (base.featured) FeaturedCard();
    if (base.highlights && *base.highlights) {
        ApexUi::GalleryHeading(IconId::Gift, I18n::Trf("Also in {}", s.name).c_str());
        if (ApexUi::BeginCard("##Also")) {
            // (the optional arrays may be shorter than the highlights: each is read up to its own end)
            const char* const* target = base.targets;
            const char* const* icons = base.highlightIcons;
            const char* const* lines = base.highlightLines;
            const auto next = [](const char* const*& a) { return a && *a ? *a++ : nullptr; };
            for (int i = 0; base.highlights[i]; ++i) {
                std::string label;
                const char* targetText = next(target);
                const TourStop* stop = targetText ? TargetStop(targetText, &label) : nullptr;
                const char* iconName = next(icons);
                const IconId icon = iconName ? ApexUi::IconFromName(iconName) : IconId::None;
                ImGui::PushID(i);
                if (ApexUi::NavRow("##Highlight", icon, base.highlights[i], next(lines), nullptr, stop != nullptr,
                                   "Opens the page and points to the setting")) {
                    Go(stop->page, stop->tab, stop->value);
                    ApexUi::FocusRow(label.c_str());
                }
                ImGui::PopID();
            }
        }
        ApexUi::EndCard();
    }
    if (const int total = ChangeCount(base)) {
        if (ApexUi::BeginCard("##AllChanges")) {
            static bool s_open = !base.highlights;
            if (ApexUi::NavRow("##All", IconId::ListChecks, "All changes", I18n::Trf("{} changes", total).c_str(), nullptr, true, nullptr, nullptr, false,
                               s_open ? IconId::ChevronUp : IconId::ChevronDown)) s_open = !s_open;
            if (s_open) ReleaseLines(base);
        }
        ApexUi::EndCard();
    }
    ReleasesLink();
}

// An older series (from the picker): a crumb back to What's new, its updates with their game lines, then the Apex
// Launcher lines folded in their own card
void OlderSeriesPage(const ChangeSeries& s) {
    const char* parents[] = {I18n::Tr("What's new")};
    const std::string sub = UpdateCount(s) + " \xC2\xB7 " + SeriesDates(s, true);
    const float lineTop = ImGui::GetCursorPosY();
    if (ApexUi::BreadcrumbHeader(parents, 1, s.name.c_str(), sub.c_str()) >= 0) {
        g_wnSeries.clear();
        g_wnTop = true;
    }
    SeriesPicker(lineTop, ApexUi::kHeaderButton * ApexUi::Unit());
    const auto lines = [](const ApexChangelog::Release& r, bool launcher) {
        int n = 0;
        for (const char* const* kind : {r.added, r.improved, r.fixed})
            for (const char* const* l = kind; l && *l; ++l)
                if (LauncherLine(*l) == launcher) {
                    ChangeLine(*l, launcher);
                    ++n;
                }
        return n;
    };
    const auto has = [](const ApexChangelog::Release& r, bool launcher) {
        for (const char* const* kind : {r.added, r.improved, r.fixed})
            for (const char* const* l = kind; l && *l; ++l)
                if (LauncherLine(*l) == launcher) return true;
        return false;
    };
    if (LauncherCount(s, false)) { // (a series of Apex Launcher updates alone has no game card)
        if (ApexUi::BeginCard("##Game")) {
            bool first = true;
            for (int i = s.first; i <= s.last; ++i) {
                const ApexChangelog::Release& r = ApexChangelog::Get(i);
                if (!has(r, false)) continue;
                if (!first) ApexUi::CardDivider();
                first = false;
                UpdateMeta(r);
                lines(r, false);
            }
        }
        ApexUi::EndCard();
    }
    if (const int n = LauncherCount(s, true)) {
        if (ApexUi::BeginCard("##Launcher")) {
            const std::string fold = std::string(I18n::Tr("Apex Launcher")) + "  \xC2\xB7  " + I18n::Trf("{} changes", n);
            if (ApexUi::CardGroupToggle("##LauncherLines", fold.c_str(), false))
                for (int i = s.first; i <= s.last; ++i) {
                    const ApexChangelog::Release& r = ApexChangelog::Get(i);
                    if (!has(r, true)) continue;
                    ApexUi::Gap(ApexUi::kSpace1);
                    UpdateMeta(r);
                    lines(r, true);
                }
        }
        ApexUi::EndCard();
    }
    ReleasesLink();
}

void WhatsNewPage() {
    const ApexChangelog::Release& now = ApexChangelog::Get(0);
    if (WhatsNewUnread()) {
        ApexConfig::UiSettings ui = ApexConfig::GetUi();
        ui.changelogSeen = now.version; // [ui] changelog_seen
        ApexConfig::SetUi(ui);
    }
    // (the picker and an older series are for this visit: the page opens on the newest series again)
    static int lastFrame = -10;
    if (ImGui::GetFrameCount() - lastFrame > 1) g_wnSeries.clear();
    lastFrame = ImGui::GetFrameCount();
    if (g_wnTop) {
        ImGui::SetScrollY(0.0f);
        g_wnTop = false;
    }
    ImGui::PushID("WhatsNew");
    const std::vector<ChangeSeries>& all = AllSeries();
    const ChangeSeries* shown = &all[0];
    for (const ChangeSeries& s : all)
        if (s.name == g_wnSeries) shown = &s;
    ImGui::PushID(shown->name.c_str()); // (each series keeps its own folds)
    if (shown == &all[0]) NewestSeriesPage(*shown);
    else OlderSeriesPage(*shown);
    ImGui::PopID();
    ImGui::PopID();
}

// ---- window parts ----

// ---- places: the workspaces of the rail and the sections of each ----
// Every page (and the tabs of Capture and Settings) is one section of one workspace. A link sets g_page and its tab as
// before (Go); the rail and the section bar only read them.
struct SectionPart { // a tab of the page, listed under it in the places column
    int value;
    const char* label;
    IconId icon = IconId::None; // its page's own (None: the section's)
};
struct Section {
    int page;
    int* tab; // nullptr: the page alone
    int value;
    IconId icon;
    const char* label;
    const char* badge = nullptr;
    int* partTab = nullptr; // the page's own tabs, or Atmosphere's pages
    std::vector<SectionPart> parts = {};
};
struct Workspace {
    const char* id;
    IconId icon;
    const char* label;
    std::vector<Section> sections;
    bool bottom = false; // at the rail's end
};
const std::vector<Workspace>& Workspaces() {
    static const std::vector<Workspace> all = [] {
        std::vector<Workspace> w = {
            {"Home", IconId::House, "Home", {{PageOverview, nullptr, 0, IconId::House, "Home"}}},
            {"World", IconId::Globe, "World",
             {{PageLighting, nullptr, 0, IconId::MoonStar, "Lighting", nullptr, &g_lightingTab,
               {{LightingLamps, "Lamps & balance"}, {LightingOutside, "Outside"}, {LightingInside, "Inside & floors"}, {LightingFixes, "Game fixes"}}},
              {PageSkyLight, nullptr, 0, IconId::CloudSun, "Atmosphere", "Beta", &g_skyPage,
               {{SkyAt(SkyPage::Hub), "Style"}, {SkyAt(SkyPage::Overall), "Overall look", IconId::SunMoon}, {SkyAt(SkyPage::Sun), "Sun", IconId::Sun}, {SkyAt(SkyPage::SkyClouds), "Sky & clouds", IconId::Cloud},
                {SkyAt(SkyPage::Weather), "Weather", IconId::CloudRain}, {SkyAt(SkyPage::Fog), "Fog", IconId::CloudFog}, {SkyAt(SkyPage::Water), "Water", IconId::Waves}, {SkyAt(SkyPage::Night), "Night", IconId::Moon},
                {SkyAt(SkyPage::Lamps), "Lamps", IconId::LampFloor}, {SkyAt(SkyPage::Hours), "Hour & weather studio", IconId::Clock}}},
              {PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows), IconId::SunDim, "Shadows"},
              {PageWaterSnow, nullptr, 0, IconId::WavesHorizontal, "Water & Snow"}}},
            {"Image", IconId::Image, "Image",
             {{PageColor, nullptr, 0, IconId::Palette, "Color", nullptr, &g_colorTab,
               {{Picture::TabBasic, "Adjust"}, {Picture::TabFilters, "Filters"}, {Picture::TabLuts, "LUTs"}}},
              {PageShaders, nullptr, 0, IconId::SwatchBook, "Shaders", nullptr, &g_shadersTab, {{Looks::kTabLook, "Look"}, {Looks::kTabInstalled, "Installed shaders"}}},
              {PageAmbientOcclusion, nullptr, 0, IconId::Contrast, "Ambient Occlusion"},
              {PageDepthBlur, nullptr, 0, IconId::Aperture, "Depth Blur"},
              {PageEdgeSmoothing, nullptr, 0, IconId::Spline, "Edge Smoothing"},
              {PageBanding, nullptr, 0, IconId::Blend, "Banding Fix"}}},
            {"Game", IconId::Gamepad2, "Game",
             {{PagePerformance, nullptr, 0, IconId::Gauge, "Performance"},
              {PageLotStreaming, nullptr, 0, IconId::Layers, "Lot Streaming"},
              {PageDisplay, nullptr, 0, IconId::Monitor, "Display"}}},
            {"Capture", IconId::Camera, "Capture",
             {{PageCapture, &g_captureTab, CaptureShots, IconId::Camera, "Screenshots"},
              {PageCapture, &g_captureTab, CaptureVideo, IconId::Video, "Video"}}},
            {"Presets", IconId::Bookmark, "Presets", {{PageProfiles, nullptr, 0, IconId::Bookmark, "Presets"}}},
            {"Help", IconId::CircleHelp, "Help",
             {{PageWhatsNew, nullptr, 0, IconId::Gift, "What's new"}, {PageReport, nullptr, 0, IconId::Bug, "Report a problem"}}, true},
            {"Settings", IconId::Settings, "Settings",
             {{PageSettings, &g_settingsTab, SettingsMenu, IconId::AppWindow, "Menu"},
              {PageSettings, &g_settingsTab, SettingsShortcuts, IconId::Keyboard, "Shortcuts"},
              {PageSettings, &g_settingsTab, SettingsCompatibility, IconId::Puzzle, "Compatibility"},
              {PageSettings, &g_settingsTab, SettingsAbout, IconId::Info, "About"}}, true},
        };
        if (!kPublicBuild) w.push_back({"Developer", IconId::Wrench, "Developer", {{PageDeveloper, nullptr, 0, IconId::Wrench, "Developer"}}, true});
        return w;
    }();
    return all;
}
// (Shadows is a section of its own that Atmosphere's page draws)
bool AtShadows() { return g_page == PageSkyLight && g_skyPage == SkyAt(SkyPage::Shadows); }
bool AtSection(const Section& s) { return s.page == g_page && (s.tab ? *s.tab == s.value : !AtShadows()); }
// The open page's workspace and section (a tab with no section of its own: its page's first)
void CurrentPlace(int& workspace, int& section) {
    const std::vector<Workspace>& all = Workspaces();
    workspace = section = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int w = 0; w < static_cast<int>(all.size()); w++)
            for (int i = 0; i < static_cast<int>(all[w].sections.size()); i++)
                if (pass ? all[w].sections[i].page == g_page : AtSection(all[w].sections[i])) { workspace = w, section = i; return; }
}
// Something unread there: What's new, or a page with a setting new in this version not opened yet
bool SectionHasNew(const Section& s) {
    if (s.page == PageWhatsNew) return WhatsNewUnread();
    for (const NewTarget& t : NewTargets()) {
        if (!t.stop || t.stop->page != s.page || NewTargetSeen(t)) continue;
        // (sections that share a page: only the one with the setting)
        if (s.tab ? !t.stop->tab || (t.stop->tab == s.tab && t.stop->value == s.value)
                  : !(t.stop->tab == &g_skyPage && t.stop->value == SkyAt(SkyPage::Shadows))) return true;
    }
    return false;
}
void OpenSection(const Section& s) {
    if (AtSection(s) && !g_search[0] && !WelcomeActive()) { // the open one again: back to its start (a drill-in's hub, the newest updates)
        if (s.page == PageSkyLight) g_skyPage = SkyAt(SkyPage::Hub);
        if (s.page == PageWhatsNew) g_wnSeries.clear(), g_wnTop = true;
    }
    if (s.page == PageSkyLight && !s.tab && g_skyPage == SkyAt(SkyPage::Shadows)) // (also after Shadows, then another page)
        g_skyPage = SkyAt(SkyPage::Hub);
    Go(s.page, s.tab, s.value);
    HideWelcome(); // another page: the welcome is not shown again
    g_search[0] = '\0'; // leaving the search results
}

// The search's first rows: the pages whose own name matches, each opening its page. How many
int PageMatches() {
    int n = 0;
    const auto row = [&](const Section& s, const char* name, IconId icon, const std::string& where, int part) {
        if (!ApexUi::MatchesQuery(g_search, I18n::Tr(name)) && !ApexUi::MatchesQuery(g_search, name)) return; // (as the rows: in the menu's language or in English)
        ImGui::PushID(n++);
        if (ApexUi::NavRow("##Page", icon, name, where.c_str(), "", true)) {
            OpenSection(s);
            if (part >= 0 && s.page == PageSkyLight && part == SkyAt(SkyPage::Hours)) SkyLight::OpenStudio(SkyLight::Page::Hub, 7); // (as the places column)
            else if (part >= 0) *s.partTab = part;
        }
        ImGui::PopID();
    };
    for (const Workspace& w : Workspaces())
        for (const Section& s : w.sections) {
            row(s, s.label, s.icon, w.sections.size() > 1 ? I18n::Tr(w.label) : "", -1);
            for (const SectionPart& part : s.parts) {
                const bool sky = s.page == PageSkyLight, seasons = SkyLight::SeasonsInstalled();
                if (sky && part.value == SkyAt(SkyPage::Weather) && !seasons) continue;
                row(s, sky && part.value == SkyAt(SkyPage::Hours) && !seasons ? "Hour studio" : part.label, part.icon == IconId::None ? s.icon : part.icon, std::string(I18n::Tr(w.label)) + " \xE2\x80\xBA " + I18n::Tr(s.label), part.value);
            }
        }
    return n;
}

// ---- the window: rail | top bar, section bar, page. Sizes in units (ApexUi::Unit()) ----
constexpr float kRailW = 74.0f;       // the rail with its names
constexpr float kRailMostW = 118.0f;  // with a longer language's names
constexpr float kRailNarrowW = 52.0f; // icons only ([ui] sidebar_collapsed)
constexpr float kPlacesW = 186.0f;    // the places column (the open workspace's sections and their parts)
constexpr float kPlacesMostW = 232.0f; // ... at most, where a language needs longer names
constexpr float kPlacesFrom = 760.0f; // from this window width on; a narrower one has the section bar and the pages' tabs
constexpr float kTopBarH = 54.0f;     // search, status, close
constexpr float kSectionsGap = 10.0f; // under the section bar
constexpr float kChromeCtrl = 32.0f;  // the top bar's controls and the logo
constexpr float kChromePadX = 16.0f;  // the page's side padding, shared by the bars above it
constexpr float kPageMaxW = 760.0f;   // a wider window centres the page

// The search field in the header: a search icon inside, the "Ctrl+F" hint while empty, a clear button while not.
// Screen position (x, y), size width x h.
void SearchBox(float x, float y, float width, float h) {
    const float u = ApexUi::Unit();
    const float is = VioletTheme::kControlIcon * u;
    const bool hasText = g_search[0] != '\0';
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ApexUi::kSpace3 * u + is + ApexUi::kSpace2 * u, std::fmax(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, VioletTheme::kRadiusControl * u);
    ImGui::SetNextItemWidth(width);
    if (g_focusSearch) {
        ImGui::SetKeyboardFocusHere();
        g_focusSearch = false;
    }
    const char* placeholder = I18n::Tr("Search settings and pages");
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its own border says it has the keyboard)
    ImGui::InputTextWithHint("##Search", placeholder, g_search, sizeof g_search, ImGuiInputTextFlags_EscapeClearsAll | ImGuiInputTextFlags_AutoSelectAll);
    ImGui::PopStyleColor();
    const bool active = ImGui::IsItemActive();
    const float fh = ImGui::GetItemRectSize().y;
    ImGui::PopStyleVar(2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float lit = ApexUi::Fade(ImGui::GetItemID(), active, VioletTheme::kMotionFast);
    dl->AddRect(p, ImVec2(p.x + width, p.y + fh), ImGui::GetColorU32(ImLerp(Col(ImGui::IsItemHovered() ? VioletTheme::kInputBorderHover : VioletTheme::kInputBorder), Col(VioletTheme::kAccent), lit)),
                VioletTheme::kRadiusControl * u, 0, 1.0f);
    const ImU32 muted = ImGui::GetColorU32(Col(VioletTheme::kTextMuted));
    ApexUi::DrawIcon(dl, IconId::Search, ImVec2(p.x + ApexUi::kSpace3 * u, std::floor(p.y + (fh - is) * 0.5f)), is,
                     active ? ImGui::GetColorU32(Col(VioletTheme::kAccentText)) : muted);
    if (!hasText && !active) {
        const float placeholderW = ImGui::CalcTextSize(placeholder).x; // (in the field's own font, not the hint's)
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        const char* hint = "Ctrl+F";
        const ImVec2 ts = ImGui::CalcTextSize(hint);
        const float hx = p.x + width - ts.x - ApexUi::kSpace3 * u;
        if (hx > p.x + ApexUi::kSpace3 * u + is + ApexUi::kSpace2 * u + placeholderW + 8.0f * u) // only when it fits
            dl->AddText(ImVec2(hx, std::floor(p.y + (fh - ts.y) * 0.5f)), muted, hint);
        ImGui::PopFont();
    }
    if (hasText) {
        // The clear button sits inside the field's right end
        const float cb = std::floor(fh - 6.0f * u);
        ImGui::SetCursorScreenPos(ImVec2(p.x + width - cb - 3.0f * u, p.y + std::floor((fh - cb) * 0.5f)));
        if (ApexUi::IconButton("##ClearSearch", IconId::X, "Clear the search (Esc)", false, cb / u)) g_search[0] = '\0';
    }
}

// A status pill of the header at the header's control height (the shared Pill is shorter). Screen position.
// id: stable while the text changes (the frame time); width: 0 = the text's own, else the text is centred in it
void HeaderPill(const char* id, const char* text, bool highlighted, IconId icon, float x, float y, float h, const char* tooltip, float width = 0.0f) {
    const float u = ApexUi::Unit();
    const float own = ApexUi::PillSize(text, icon != IconId::None).x;
    const ImVec2 size(std::fmax(own, width), h);
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(id);
    ImGui::InvisibleButton("##HeaderPill", size);
    ImGui::PopID();
    if (tooltip) ApexUi::Tooltip(tooltip);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + size.x, y + h), ImGui::GetColorU32(Col(highlighted ? VioletTheme::kAccentSoft : VioletTheme::kFieldBg)), VioletTheme::kRadiusControl * u);
    const ImU32 col = ImGui::GetColorU32(Col(highlighted ? VioletTheme::kAccentText : VioletTheme::kTextMuted));
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    float tx = x + 9.0f * u + std::floor((size.x - own) * 0.5f);
    if (icon != IconId::None) {
        const float s = ApexUi::kIconSmall * u;
        ApexUi::DrawIcon(dl, icon, ImVec2(tx, std::floor(y + (h - s) * 0.5f)), s, col);
        tx += s + ApexUi::kSpace1 * u;
    }
    dl->AddText(ImVec2(tx, std::floor(y + (h - ImGui::GetFontSize()) * 0.5f)), col, I18n::Tr(text));
    ImGui::PopFont();
}

// The save state at the right of the search: an icon, with its words while saving and for 2 s after a save
void SaveState(float x, float y, float h, float room) {
    const float u = ApexUi::Unit(), is = VioletTheme::kControlIcon * u;
    const bool saving = ApexConfig::SavePending();
    static bool wasSaving = false;
    static double savedAt = -10.0;
    if (wasSaving && !saving) savedAt = ImGui::GetTime();
    wasSaving = saving;
    const bool justSaved = !saving && ImGui::GetTime() - savedAt < 2.0;
    const char* text = I18n::Tr(saving ? "Saving\xE2\x80\xA6" : "All changes saved");
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::Dummy(ImVec2(is + 4.0f * u, h));
    ApexUi::Tooltip(text);
    const float t = ApexUi::Fade(ImGui::GetID("##Saved"), saving || justSaved, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(ImLerp(Col(VioletTheme::kTextFaint), Col(saving ? VioletTheme::kTextMuted : VioletTheme::kSuccess), t));
    ApexUi::DrawIcon(dl, saving ? IconId::Save : IconId::CircleCheck, ImVec2(x, std::floor(y + (h - is) * 0.5f)), is, col);
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    if (t > 0.0f && is + 6.0f * u + ImGui::CalcTextSize(text).x <= room)
        dl->AddText(ImVec2(x + is + 6.0f * u, std::floor(y + (h - ImGui::GetFontSize()) * 0.5f)), ImGui::GetColorU32(Col(saving ? VioletTheme::kTextMuted : VioletTheme::kSuccess, t)), text);
    ImGui::PopFont();
}

bool g_peekButton = false; // the top bar's eye is held down: the menu hides until the mouse button is let go

// The top bar (screen origin, width w, height h): the search field and the save state (left); night or day, the frame
// time, hold to see the game, close (right). Every part has the same height. False when close was pressed
bool TopBar(ImVec2 origin, float w, float h, float searchInset) { // searchInset: the search field on the page's left edge
    const float u = ApexUi::Unit();
    const float pad = kChromePadX * u, c = std::floor(kChromeCtrl * u), gap = ApexUi::kSpace2 * u;
    const float top = std::floor(origin.y + (h - c) * 0.5f);
    const float closeX = std::floor(origin.x + w - pad - c + 4.0f * u), eyeX = closeX - c;
    const ImGuiIO& io = ImGui::GetIO();
    char perf[48];
    const float fps = io.Framerate;
    std::snprintf(perf, sizeof perf, "%.1f ms \xC2\xB7 %.0f fps", fps > 0.0f ? 1000.0f / fps : 0.0f, fps);
    ApexUi::LocaleDecimal(perf);
    // as wide as the widest usual reading, so the frame rate changing never moves the search field and the pills
    const float perfW = std::fmax(ApexUi::PillSize(perf, false).x, ApexUi::PillSize("88.8 ms \xC2\xB7 888 fps", false).x);
    float level = 0.0f;
    const bool haveLevel = NightLighting::MenuNightLevel(level);
    const bool night = level > 0.5f;
    // (as wide as the wider of the two words, so day turning to night never moves the search field)
    const float dayW = std::fmax(ApexUi::PillSize("Night", true).x, ApexUi::PillSize("Day", true).x);
    const float perfX = std::floor(eyeX - gap - perfW), dayX = std::floor(perfX - gap - dayW);

    // The search field takes what the pills leave (at most 300 units); narrow windows drop the pills first
    const float left = origin.x + std::fmax(pad, searchInset), minSearch = 190.0f * u, saveW = 28.0f * u;
    bool showDay = haveLevel, showPerf = true;
    auto edge = [&] { return showDay ? dayX : showPerf ? perfX : eyeX; };
    if (edge() - gap - saveW - left < minSearch) showDay = false;
    if (edge() - gap - saveW - left < minSearch) showPerf = false;
    const float searchW = std::floor(std::fmin(edge() - gap - saveW - left, 300.0f * u));
    if (showDay)
        HeaderPill("##Day", night ? "Night" : "Day", false, night ? IconId::Moon : IconId::Sun, dayX, top, c,
                   I18n::Trf("How dark the game thinks it is: {:.2f} (0 is day, 1 is night)", level).c_str(), dayW); // neutral: the icon says which
    if (showPerf) HeaderPill("##Perf", perf, false, IconId::None, perfX, top, c, I18n::Tr("Frame time and frame rate, averaged over recent frames"), perfW);
    if (searchW >= 60.0f * u) {
        SearchBox(std::floor(left), top, searchW, c);
        const float saveX = std::floor(left + searchW + 10.0f * u);
        SaveState(saveX, top, c, edge() - gap - saveX);
    }
    ImGui::SetCursorScreenPos(ImVec2(eyeX, top));
    ApexUi::IconButton("##Peek", IconId::EyeOff, I18n::Trf("Hold {} to hide the menu", ApexConfig::KeyChordText(ApexConfig::GetUi().peekKey)).c_str(), false, c / u);
    if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_peekButton = true;
    ImGui::SetCursorScreenPos(ImVec2(closeX, top));
    const std::string closeTip = I18n::Trf("Close (Esc); {} opens it again", ApexConfig::KeyChordText(ApexConfig::GetUi().toggle));
    return !ApexUi::IconButton("##Close", IconId::X, closeTip.c_str(), false, c / u);
}

int g_place[2] = {0, 0}; // the workspace and section shown last frame (their order gives a page's motion its side)

// The rail (screen origin, width w, the window's height h): the logo, the workspaces, then help, settings and the version
void VersionButton(ImVec2 pos, float w, float h);
void Rail(ImVec2 origin, float w, float h, bool names) {
    const float u = ApexUi::Unit();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::vector<Workspace>& all = Workspaces();
    const int count = static_cast<int>(all.size());
    // Logo (ui/logo.h); the plain tile with the letter when its texture could not be made
    const float logo = std::floor(kChromeCtrl * u);
    const ImVec2 t0(std::floor(origin.x + (w - logo) * 0.5f), std::floor(origin.y + (kTopBarH * u - logo) * 0.5f)), t1(t0.x + logo, t0.y + logo);
    if (!ApexUi::DrawLogo(dl, t0, t1)) {
        dl->AddRectFilled(t0, t1, ImGui::GetColorU32(Col(VioletTheme::kAccent)), VioletTheme::kRadiusTile * u);
        ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * ApexUi::kCardTitleScale);
        const ImVec2 letter = ImGui::CalcTextSize(APEX_LOGO_LETTER);
        dl->AddText(ImVec2(std::floor(t0.x + (logo - letter.x) * 0.5f), std::floor(t0.y + (logo - letter.y) * 0.5f)), ImGui::GetColorU32(Col(VioletTheme::kOnAccent)), APEX_LOGO_LETTER);
        ImGui::PopFont();
    }
    ImGui::SetCursorScreenPos(t0);
    ImGui::Dummy(ImVec2(logo, logo));
    ApexUi::Tooltip(APEX_PRODUCT_NAME " " APEX_VERSION_STRING);

    // One height for every place: tall enough for its name when they all fit, else the icons alone
    const float top = origin.y + kTopBarH * u, versionH = h >= 460.0f * u ? 26.0f * u : 8.0f * u, gap = 2.0f * u;
    const float room = origin.y + h - versionH - top;
    const float itemH = std::floor(std::clamp(room / count - gap, 28.0f * u, (names ? 54.0f : 40.0f) * u));
    const bool withNames = names && itemH >= 44.0f * u;
    int bottomCount = 0;
    for (const Workspace& ws : all) bottomCount += ws.bottom ? 1 : 0;
    const float bottomTop = std::fmax(top + (count - bottomCount) * (itemH + gap), origin.y + h - versionH - bottomCount * (itemH + gap));
    const float side = 6.0f * u;
    const bool elsewhere = g_search[0] != '\0' || WelcomeActive(); // (the results and the welcome are no place)

    const auto yOf = [&](int i) {
        int before = 0;
        for (int k = 0; k < i; k++) before += all[k].bottom == all[i].bottom ? 1 : 0;
        return (all[i].bottom ? bottomTop : top) + before * (itemH + gap);
    };
    // the chosen place's fill slides there
    static float markY = -1.0f;
    static bool markWas = false;
    if (!elsewhere) {
        const float want = (yOf(g_place[0]) - origin.y) / u;
        if (markY < 0.0f || !markWas || ApexUi::ReduceMotion()) markY = want;
        markY += (want - markY) * (1.0f - std::exp(-ImGui::GetIO().DeltaTime * 20.0f));
        const float y = std::round(origin.y + markY * u);
        dl->AddRectFilled(ImVec2(origin.x + side, y), ImVec2(origin.x + w - side, y + itemH), ImGui::GetColorU32(Col(VioletTheme::kSelectedBg)), VioletTheme::kRadiusTile * u);
    }
    markWas = !elsewhere;
    static std::vector<int> last; // the section each workspace was left on
    last.resize(all.size(), 0);
    last[g_place[0]] = g_place[1];
    for (int i = 0; i < count; i++) {
        bool dot = false;
        for (const Section& s : all[i].sections) dot = dot || SectionHasNew(s);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + side, std::round(yOf(i))));
        if (ApexUi::RailItem(all[i].id, all[i].icon, all[i].label, !elsewhere && i == g_place[0], withNames, dot, ImVec2(w - 2.0f * side, itemH)))
            OpenSection(all[i].sections[last[i]]);
    }
    if (versionH > 20.0f * u) VersionButton(ImVec2(origin.x, origin.y + h - versionH), w, versionH - 6.0f * u);
}

// A page is off (its Home tile's switch): said beside its name in the places column
bool PageIsOff(const Section& s) {
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    for (int i = 0; i < n; i++)
        if (tiles[i].page == s.page && tiles[i].set && (s.page == PageSkyLight ? tiles[i].tabIndex == (s.tab ? s.value : SkyAt(SkyPage::Hub)) : !tiles[i].tab)) return !tiles[i].isOn();
    return false;
}
// The places column (screen origin, width w, height h): the workspace's name, its sections, and the open one's parts
void Places(ImVec2 origin, float w, float h, const Workspace& ws) {
    const float u = ApexUi::Unit(), pad = 10.0f * u;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * ApexUi::kCardTitleScale);
    const char* title = I18n::Tr(ws.label);
    dl->AddText(ImVec2(origin.x + pad + 10.0f * u, std::floor(origin.y + (kTopBarH * u - ImGui::GetTextLineHeight()) * 0.5f)), ImGui::GetColorU32(Col(VioletTheme::kText)), title);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + kTopBarH * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f * u);
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 2.0f * u);
    ImGui::BeginChild("##Places", ImVec2(w, std::fmax(h - kTopBarH * u - 8.0f * u, 40.0f * u)), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushID(ws.id);
    const float rowW = ImGui::GetContentRegionAvail().x;
    for (int i = 0; i < static_cast<int>(ws.sections.size()); i++) {
        const Section& s = ws.sections[i];
        const bool open = i == g_place[1], parts = open && !s.parts.empty();
        ApexUi::PlaceItem item;
        item.icon = s.icon, item.label = s.label, item.badge = s.badge;
        item.selected = open, item.quiet = parts; // (its part holds the mark)
        item.dot = SectionHasNew(s);
        item.state = PageIsOff(s) ? "Off" : nullptr;
        if (ApexUi::PlaceRow(item, rowW)) OpenSection(s);
        if (!parts) continue;
        ImGui::PushID(i);
        for (const SectionPart& part : s.parts) {
            if (s.page == PageSkyLight && part.value == SkyAt(SkyPage::Weather) && !SkyLight::SeasonsInstalled()) continue;
            const bool studio = s.page == PageSkyLight && part.value == SkyAt(SkyPage::Hours);
            ApexUi::PlaceItem child;
            child.label = studio && !SkyLight::SeasonsInstalled() ? "Hour studio" : part.label;
            child.child = true, child.selected = *s.partTab == part.value;
            if (s.page == PageSkyLight && part.value != SkyAt(SkyPage::Hub) && SkyOn()) {
                child.changed = studio ? SkyLight::StudioChangedParts() > 0 ? I18n::Tr("Changed") : "" : SkyLight::PageChanges(static_cast<SkyPage>(part.value));
                if (!studio && !child.changed.empty()) child.changed = I18n::Trf("Changed \xC2\xB7 {}", child.changed);
            }
            if (!ApexUi::PlaceRow(child, rowW) || child.selected) continue;
            if (studio) SkyLight::OpenStudio(SkyLight::Page::Hub, 7);
            else {
                ApexUi::StartPageMotion(part.value > *s.partTab ? 1 : -1);
                *s.partTab = part.value;
            }
        }
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0.0f, 4.0f * u));
    }
    ImGui::PopID();
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
}

// Queried only while drawing the open menu; the backbuffer reflects actual MSAA after reset.
bool RefreshGameAa() {
    g_menuGameAaOn = false;
    if (Loading()) return false;
    auto* device = ApexD3D::Device();
    if (!device) return false;
    IDirect3DSurface9* backbuffer = nullptr;
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)) || !backbuffer) return false;
    D3DSURFACE_DESC desc{};
    const HRESULT result = backbuffer->GetDesc(&desc);
    backbuffer->Release();
    if (FAILED(result) || desc.MultiSampleType == D3DMULTISAMPLE_NONE) return false;
    g_menuGameAaOn = true;
    return true;
}

// allEffects: list every blocked effect, as the Attention page does (the welcome step has no page of its own)
void GameAaCompatibilityNotice(bool allEffects) {
    if (!RefreshGameAa()) return;
    const auto active = [](const char* name) { auto* p = Find(name); return p && p->IsEnabled(); };
    const bool aa = active("EdgeSmoothing"), blur = active("DepthBlur"), ao = active("AmbientOcclusion");
    const bool water = active(kNightLighting) && NightLighting::ShoreReflection() > 0.0f;
    const bool overview = allEffects || g_page == PageOverview || g_page == PageConflicts;
    const bool relevant = overview ? (aa || blur || ao || water) :
        (g_page == PageDepthBlur && blur) || (g_page == PageAmbientOcclusion && ao) ||
        (g_page == PageEdgeSmoothing && aa) || (g_page == PageWaterSnow && water);
    if (!relevant) return;
    ImGui::PushID("GameAaCompatibility");
    if (ApexUi::BeginCard("##Warning", true)) {
        ApexUi::IconLabel(IconId::TriangleAlert, I18n::Tr("Turn off the game's Edge Smoothing"), ImGui::GetColorU32(Col(VioletTheme::kWarning)));
        ImGui::Spacing();
        ImGui::TextWrapped("%s", I18n::Tr("The Sims 3's Edge Smoothing prevents these enabled Apex effects from working:"));
        if (overview ? aa : g_page == PageEdgeSmoothing) ApexUi::BulletLine("Edge Smoothing");
        if (overview ? blur : g_page == PageDepthBlur) ApexUi::BulletLine("Depth Blur");
        if (overview ? ao : g_page == PageAmbientOcclusion) ApexUi::BulletLine("Ambient Occlusion");
        if (overview ? water : g_page == PageWaterSnow) ApexUi::BulletLine("Water reflections");
        static bool instructions = false;
        if (ApexUi::IconTextButton("How to turn it off", IconId::Info, nullptr, ButtonKind::Primary)) instructions = !instructions;
        if (instructions) {
            ApexUi::CardDivider();
            ImGui::TextWrapped("%s", I18n::Tr("1. Open The Sims 3 menu and choose Options > Graphics."));
            ImGui::TextWrapped("%s", I18n::Tr("2. Set Edge Smoothing to Off and apply the change."));
            ImGui::TextWrapped("%s", I18n::Tr("3. Return to the game. Apex will check compatibility again."));
            ImGui::TextWrapped("%s", I18n::Tr("Your Apex settings are kept. This notice disappears when the conflict is resolved."));
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void MarkWelcomeShown() {
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    if (ui.startProfileDone) return;
    ui.startProfileDone = true; // [ui] start_profile_done: never shown again
    ui.changelogSeen = ApexChangelog::Get(0).version; // (no What's new dot after a new installation)
    ApexConfig::SetUi(ui);
    MarkNewSeen(true); // (nor "New" chips: everything is new to a new player)
}

// The content area while the welcome is pending: one card with the built-in profiles (the same choice rows as the
// lighting balance). Choosing a profile applies it at once, so the player sees it in the game behind the menu; "Keep my
// settings" puts back what was there when the welcome opened, "Continue" keeps the profile on screen (Undo is offered).
toml::table g_welcomeBefore;    // the settings when the welcome first drew
bool g_welcomeHaveBefore = false;
int g_welcomePreviewed = -1;    // the profile currently applied by the welcome, -1 = none

// A profile previewed and not answered (the welcome left by another page): it stays, and Undo is offered as by Continue
void FinishWelcomePreview() {
    if (g_welcomePreviewed < 0) return;
    LOG_INFO(std::format("[Menu] Welcome: {} kept on leaving", ApexPresets::Get(g_welcomePreviewed).name));
    ShowToast(I18n::Trf("{} applied", I18n::Tr(ApexPresets::Get(g_welcomePreviewed).name)), g_welcomeBefore, std::string("Profile loaded: ") + ApexPresets::Get(g_welcomePreviewed).name);
    g_welcomePreviewed = -1;
}

void PreviewWelcomePreset(int index) {
    toml::table state;
    std::string err;
    if (!ApexPresets::Read(index, state, &err)) {
        ProfileMessage(I18n::Trf("Could not load \"{}\": {}", I18n::Tr(ApexPresets::Get(index).name), err), true);
        return;
    }
    ApexConfig::KeepProfileParts(state, ApexConfig::ProfilePartsOf(state) & ~(ApexConfig::kPartsOptIn | ApexConfig::kPartDeveloper));
    ApplyFeatureStateForgetting(state);
    g_welcomePreviewed = index;
    LOG_INFO(std::format("[Menu] Welcome: previewing {}", ApexPresets::Get(index).name));
}

void WelcomeProfileStep() {
    MarkWelcomeShown();
    if (!g_welcomeHaveBefore) {
        ApexConfig::CaptureFeatureState(g_welcomeBefore);
        g_welcomeHaveBefore = true;
    }
    ApexUi::PageTitle("Welcome to " APEX_PRODUCT_NAME, "Choose how you want to start");
    ImGui::PushID("Welcome");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::Bookmark, "Starting preset", "Click a preset to see it right away; change it later on the Presets page",
                           nullptr, nullptr);
        ApexUi::CardDivider();
        if (Platform::SteamDeck()) ApexUi::IconNote(IconId::Gauge, "Steam Deck: the Performance preset is recommended, for a steadier frame rate.");
        ImGui::BeginDisabled(Loading());
        for (int i = 0; i < ApexPresets::kCount; ++i) {
            const ApexPresets::Preset& preset = ApexPresets::Get(i);
            ImGui::PushID(i);
            if (ApexUi::ProfileChoiceRow("Preset", ApexUi::IconFromName(preset.icon), preset.name, preset.description, g_welcomePreviewed == i) &&
                g_welcomePreviewed != i)
                PreviewWelcomePreset(i);
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        {
            // (the dialogs' footer: divider, compact buttons on the right, the committing one last)
            const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
            const float continueW = ApexUi::ButtonWidth("Continue##Welcome", true);
            const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Keep my settings", false), continueW);
            if (ApexUi::TextButton("Keep my settings", "Puts back the settings you had before choosing a preset")) {
                if (g_welcomePreviewed >= 0) ApplyFeatureStateForgetting(g_welcomeBefore);
                LOG_INFO("[Menu] Welcome: settings kept");
                g_welcomePreviewed = -1;
                g_welcomeState = 2;
            }
            ApexUi::ModalLastAction(continueW, oneRow);
            // (nothing picked yet: Keep my settings already says what Continue would do)
            ImGui::BeginDisabled(g_welcomePreviewed < 0);
            if (ApexUi::IconTextButton("Continue##Welcome", IconId::Check,
                                       g_welcomePreviewed >= 0 ? "Keeps the preset you chose; Undo puts your settings back" : "Keeps your current settings",
                                       ButtonKind::Primary)) {
                if (g_welcomePreviewed >= 0) {
                    LOG_INFO(std::format("[Menu] Welcome: {} chosen", ApexPresets::Get(g_welcomePreviewed).name));
                    ShowToast(I18n::Trf("{} applied", I18n::Tr(ApexPresets::Get(g_welcomePreviewed).name)), g_welcomeBefore, std::string("Profile loaded: ") + ApexPresets::Get(g_welcomePreviewed).name);
                    g_welcomePreviewed = -1;
                }
                g_welcomeState = 2;
            }
            ImGui::EndDisabled();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void DrawPage();

// The welcome's second step: the Attention items, only when one applies once the profile is chosen. Decided on entry
// (with the chosen profile already applied), then kept until answered, so a fix's result stays readable.
void WelcomeAttentionStep() {
    static int entered = 0; // 0 not yet, 1 shown
    if (!entered) {
        RefreshGameAa();
        if (Loading() || !HasAttentionItems()) {
            HideWelcome(); // nothing to show (or not known yet: the Attention page still lists it later)
            ImGui::PushID(g_page);
            DrawPage();
            ImGui::PopID();
            return;
        }
        entered = 1;
        LOG_INFO("[Menu] Welcome: Before you play shown");
    }
    ApexUi::PageTitle("Before you play", "Some game settings stop a few effects; fix them now or later on Home");
    ImGui::PushID("WelcomeAttention");
    GameAaCompatibilityNotice(true);

    OldStandaloneItem();
    const bool pending = HasAttentionItems();
    if (!pending) ApexUi::IconNote(IconId::CircleCheck, "Done: nothing is blocking the effects any more", VioletTheme::kSuccess);
    ApexUi::Gap(ApexUi::kSpace2);
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        if (ApexUi::TextButton("Back##WelcomeAttention", "Choose the starting preset again")) {
            entered = 0;
            g_welcomeState = 1;
        }
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float actionsW = (pending ? ApexUi::ButtonWidth("Fix later", false) + gap : 0.0f) + ApexUi::ButtonWidth("Start playing", true);
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::fmax(0.0f, ImGui::GetContentRegionAvail().x - actionsW));
        if (pending) {
            if (ApexUi::TextButton("Fix later", "Opens Home, where it stays until everything is fixed")) {
                LOG_INFO("[Menu] Welcome: fix later");
                g_page = PageOverview;
                HideWelcome();
            }
            ImGui::SameLine();
        }
        if (ApexUi::IconTextButton("Start playing", IconId::Check, nullptr, ButtonKind::Primary)) HideWelcome();
    }
    ImGui::PopID();
}

void WelcomePage() {
    if (g_welcomeState == 2) WelcomeAttentionStep();
    else WelcomeProfileStep();
}

void DrawPage() {
    // Pages that became tabs or a card (a saved page, a tour stop or an old link still lands on them)
    if (g_page == PageConflicts) g_page = PageOverview;
    // The rows new in this version on this page and tab get their "New" chip for this visit; they count as seen from now
    // on. A visit ends when the page or tab changes or the page is not drawn for a frame (menu closed, search shown).
    static std::string newVisit;
    static int newFrame = -2;
    static std::vector<std::string> newRows;
    std::string visit = std::to_string(g_page);
    for (const NewTarget& t : NewTargets())
        if (t.stop && OnStop(*t.stop)) visit += std::string(" ") + t.stop->name;
    if (visit != newVisit || ImGui::GetFrameCount() > newFrame + 1) {
        newVisit = visit;
        newRows.clear();
        for (const NewTarget& t : NewTargets())
            if (t.stop && OnStop(*t.stop) && !NewTargetSeen(t)) newRows.push_back(t.label);
        if (!newRows.empty()) MarkNewSeen(false);
    }
    newFrame = ImGui::GetFrameCount();
    ApexUi::SetNewRows(newRows);
    // (nothing is drawn above a page's title: the game's Edge Smoothing warning is a card on Overview and a note under the
    // title of each page it affects)
    {
        int workspace, section;
        CurrentPlace(workspace, section);
        const Section& at = Workspaces()[workspace].sections[section];
        IconId icon = at.icon;
        for (const SectionPart& part : at.parts) if (at.partTab && *at.partTab == part.value && part.icon != IconId::None) icon = part.icon;
        ApexUi::SetPageIcon(icon);
    }
    switch (g_page) {
    case PageLighting: LightingPage(); break;
    case PageWaterSnow: WaterSnowPage(); break;
    case PageSkyLight: SkyLightPage(); break;
    case PageColor: ColorPage(); break;
    case PageShaders: ShadersPage(); break;
    case PageAmbientOcclusion: AmbientOcclusionPage(); break;
    case PageBanding: BandingPage(); break;
    case PageDepthBlur: DepthBlurPage(); break;
    case PageEdgeSmoothing: EdgeSmoothingPage(); break;
    case PagePerformance: PerformancePage(); break;
    case PageLotStreaming: LotStreamingPage(); break;
    case PageDisplay: DisplayPage(); break;
    case PageCapture: CapturePage(); break;
    case PageDeveloper:
        if (!kPublicBuild) {
            ApexUi::SetChangeReporting(false); // developer switches are not part of the undoable state
            DeveloperPage();
            ApexUi::SetChangeReporting(true);
        }
        break;
    case PageProfiles: ProfilesTab(); break; // (its flows have their own titles)
    case PageSettings: SettingsPage(); break;
    case PageReport: ReportPage(); break;
    case PageWhatsNew: WhatsNewPage(); break;
    default: OverviewPage(); break;
    }
    ApexUi::SetNewRows({});
    ApexUi::SetPageIcon(IconId::None);
}

// The test notice is versioned independently of stable release notes.
bool PublicTestPending() {
    return kMemoryOptimizationTest && ApexConfig::GetUi().testBuildSeen != APEX_VERSION_STRING;
}
void PublicTestInstructions() {
    ApexUi::MutedText("Visit several lots for 10 minutes, return to the first lot, wait, then save and reopen that save.");
    ApexUi::Gap(ApexUi::kSpace2);
    ApexUi::MutedText("Compare pauses, lot loading and RAM use with the previous build. Note any Error 12 and what happened before it.");
    ApexUi::Gap(ApexUi::kSpace2);
    ApexUi::MutedText("Check lamp light near stairs and behind closed floors. Detailed collectors are disabled.");
}
void PublicTestWelcome() {
    if (!kMemoryOptimizationTest) return;
    if (PublicTestPending() && !ImGui::IsPopupOpen("##PublicTestWelcome")) ImGui::OpenPopup("##PublicTestWelcome");
    const auto* vp=ImGui::GetMainViewport();
    const float u=ApexUi::Unit();
    const ImVec2 size(std::max(1.f,std::min(560.f*u,vp->Size.x-32.f*u)),
                      std::max(1.f,std::min(440.f*u,vp->Size.y-32.f*u)));
    ImGui::SetNextWindowSize(size,ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x+(vp->Size.x-size.x)*.5f,vp->Pos.y+(vp->Size.y-size.y)*.5f),ImGuiCond_Always);
    if (ImGui::BeginPopupModal("##PublicTestWelcome",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoSavedSettings)) {
        ApexUi::CardHeader(IconId::FlaskConical,"RAM and gameplay test",nullptr,nullptr,nullptr);
        ImGui::TextDisabled("%s",APEX_VERSION_STRING);
        ApexUi::CardDivider();
        const float instructionsHeight=std::max(1.f,ImGui::GetContentRegionAvail().y-52.f*u);
        if (ImGui::BeginChild("##PublicTestInstructions",ImVec2(0,instructionsHeight))) PublicTestInstructions();
        ImGui::EndChild();
        ApexUi::Gap(ApexUi::kSpace2);
        {
            const ApexUi::ControlSizeScope controls(ApexUi::ControlSize::Primary);
            if (ApexUi::IconTextButton("Continue",IconId::Check,nullptr,ButtonKind::Primary)) {
                auto ui=ApexConfig::GetUi();ui.testBuildSeen=APEX_VERSION_STRING;ApexConfig::SetUi(ui);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}
// Room to save, asked once ([ui] room_to_save_asked): the first time the menu is available after installing or updating to
// a version with this question, after the public test instructions and the welcome page, a card at the top of the screen
// (the menu stays closed; the game keeps its keys and every click outside the card) explains the feature and asks whether
// to keep it on. Either answer is remembered; the switch stays on Performance > Memory handling.
bool RoomToSavePending() {
    static bool s_asked = false; // (no copy of the UI settings every frame once answered)
    if (s_asked || PublicTestPending() || WelcomeActive()) return false;
    if (ApexConfig::GetUi().roomToSaveAsked) return !(s_asked = true);
    const ApexPatch* patch = Find(Performance::kMemoryGuardName);
    // a player who turned it off is not asked to keep it on
    return patch && patch->IsEnabled() && patch->IsCompatibleWithCurrentVersion() && Switchable(patch);
}
void RoomToSaveAnswer(bool keep) {
    if (ApexPatch* patch = Find(Performance::kMemoryGuardName); patch && patch->IsEnabled() != keep) SetPatch(patch, keep);
    auto ui = ApexConfig::GetUi();
    ui.roomToSaveAsked = true;
    ApexConfig::SetUi(ui);
    LOG_INFO(std::format("[Menu] Room to save question: {}", keep ? "kept on" : "turned off"));
}
// A one-time question drawn with the menu closed (Draw), at the notices' top-center anchor: an icon compartment as the
// notice pills have, the question in bold, one paragraph, then the place to change it later and the two answers,
// right-aligned. Returns 1 for the primary answer, 0 for the other, -1 while unanswered (English texts, translated here).
int QuestionCard(const char* id, IconId icon, const char* question, const char* text, const char* later, const char* otherAnswer,
                 const char* primaryAnswer) {
    int answer = -1;
    const auto* vp = ImGui::GetMainViewport();
    const float u = ApexUi::Unit();
    const float margin = (ApexUi::kSpace4 + ApexUi::kSpace1) * u;
    const float width = std::max(1.0f, std::min(520.0f * u, vp->Size.x - 2.0f * margin));
    const float compartment = 64.0f * u, pad = 20.0f * u, iconSize = 22.0f * u, rounding = 14.0f * u;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - width) * 0.5f, vp->Pos.y + margin), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 1.0f), ImVec2(width, vp->Size.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 18.0f * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Col(VioletTheme::kCardBg, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_Border, Col(VioletTheme::kCardBorder));
    if (ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove)) {
        const ImVec2 pos = ImGui::GetWindowPos();
        const float height = ImGui::GetWindowHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + compartment, pos.y + height), ImGui::GetColorU32(Col(VioletTheme::kAccentSoft, 0.22f)), rounding,
                          ImDrawFlags_RoundCornersLeft);
        dl->AddLine(ImVec2(pos.x + compartment, pos.y), ImVec2(pos.x + compartment, pos.y + height), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)), 1.0f);
        ApexUi::Icon(icon, ImVec2(pos.x + (compartment - iconSize) * 0.5f, pos.y + 20.0f * u), iconSize, ImGui::GetColorU32(Col(VioletTheme::kAccent)));
        ImGui::Indent(compartment);
        const float right = width - pad; // the content's right edge, in window coordinates
        ImGui::PushTextWrapPos(right);
        ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * ApexUi::kCardTitleScale);
        ImGui::TextUnformatted(I18n::Tr(question));
        ImGui::PopFont();
        ApexUi::Gap(ApexUi::kSpace2);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kText, 0.86f));
        ImGui::TextWrapped("%s", I18n::Tr(text));
        ImGui::PopStyleColor();
        ApexUi::Gap(ApexUi::kSpace3);
        {
            const ApexUi::ControlSizeScope controls(ApexUi::ControlSize::Compact);
            const char* off = otherAnswer ? I18n::Tr(otherAnswer) : nullptr; // nullptr: one answer only (OK)
            const char* keep = I18n::Tr(primaryAnswer);
            const float gap = ApexUi::kSpace3 * u;
            const float buttons = (off ? ApexUi::ButtonWidth(off, false) + gap : 0.0f) + ApexUi::ButtonWidth(keep, false);
            const char* note = I18n::Tr(later);
            const float left = ImGui::GetCursorPosX();
            const bool sameRow = ImGui::CalcTextSize(note).x + gap + buttons <= right - left;
            if (sameRow) {
                const float rowY = ImGui::GetCursorPosY();
                const float buttonH = ImGui::GetFrameHeight();
                ImGui::SetCursorPosY(rowY + (buttonH - ImGui::GetTextLineHeight()) * 0.5f);
                ImGui::TextDisabled("%s", note);
                ImGui::SetCursorPos(ImVec2(right - buttons, rowY));
            } else {
                ImGui::TextDisabled("%s", note);
                ApexUi::Gap(ApexUi::kSpace2);
                ImGui::SetCursorPosX(std::max(left, right - buttons));
            }
            if (off) {
                if (ApexUi::TextButton(off, nullptr, ButtonKind::Secondary)) answer = 0;
                ImGui::SameLine(0.0f, gap);
            }
            if (ApexUi::TextButton(keep, nullptr, ButtonKind::Primary)) answer = 1;
        }
        ImGui::PopTextWrapPos();
        ImGui::Unindent(compartment);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    return answer;
}
void RoomToSaveCard() {
    const int answer = QuestionCard("##RoomToSaveCard", IconId::Save, "Keep Room to save on?",
                                    "Stops saves from failing with Error 12 in long sessions: it keeps 128 MB of the game's memory free and hands it back right before each save. Nothing on screen changes.",
                                    "You can change it later in Performance \xE2\x80\xBA Memory handling", "Turn it off", "Keep it on");
    if (answer >= 0) RoomToSaveAnswer(answer == 1);
}
// Sims 3 Performance Patch's spin next to sims3-modernization, asked once ([ui] s3pp_spin_asked) after the Room to save question;
// the item in Settings > Compatibility stays until the file is changed
bool S3PPQuestionPending() {
    static bool s_done = false;
    if (s_done || PublicTestPending() || WelcomeActive()) return false;
    if (ApexConfig::GetUi().s3ppSpinAsked || !S3PPSettings::Recommended()) return !(s_done = true);
    return true;
}
void S3PPQuestionCard() {
    // (what is on now: Apex Launcher's Health may have turned Short Wait Spin off already, leaving Thread Stack Diet; asking
    // about Short Wait Spin then read as the same question twice)
    const S3PPSettings::State& s3pp = S3PPSettings::Get();
    const bool dietOnly = !s3pp.spin && s3pp.diet;
    const int answer = QuestionCard("##S3PPSpinCard", IconId::Gauge, dietOnly ? "Turn off Thread Stack Diet?" : "Turn off Short Wait Spin?",
                                    dietOnly ? "With Sims 3 Modernization installed, Thread Stack Diet in Sims 3 Performance Patch can freeze your Sims for minutes. Apex can turn it off for you, and the change applies after a restart."
                                             : "With Sims 3 Modernization installed, Short Wait Spin and Thread Stack Diet in Sims 3 Performance Patch can freeze your Sims for minutes. Apex can turn both off for you, and the change applies after a restart.",
                                    "You can change it later in Settings \xE2\x80\xBA Compatibility", "Not now", "Turn off");
    if (answer < 0) return;
    const bool failed = answer == 1 && !S3PPSettings::Apply();
    auto ui = ApexConfig::GetUi();
    ui.s3ppSpinAsked = true;
    ApexConfig::SetUi(ui);
    LOG_INFO(std::format("[Menu] Sims 3 Performance Patch spin question: {}", answer == 0 ? "kept as is" : failed ? "turn off failed" : "turned off"));
    if (failed) { // the reason and the way to change it by hand are in Settings > Compatibility
        g_page = PageSettings;
        g_settingsTab = SettingsCompatibility;
        Overlay::SetVisible(true);
    }
}
// Sims3SettingsSetter's uncompressed textures under the RTX Remix bridge: asked once ([ui] s3ss_textures_asked, set by
// either answer). With both options off (in S3SS.toml and in the game code) the answer is forgotten, so turning one on
// again, in the file or in S3SS's menu during play, asks again. The item in Settings > Compatibility stays while they are on.
int g_s3ssTexturesAsked = -1; // -1: not read from the settings yet
void SetS3SSTexturesAsked(bool asked) {
    g_s3ssTexturesAsked = asked;
    auto ui = ApexConfig::GetUi();
    if (ui.s3ssTexturesAsked == asked) return;
    ui.s3ssTexturesAsked = asked;
    ApexConfig::SetUi(ui);
}
bool S3SSTexturesQuestionPending() {
    S3SSTextures::Refresh(); // (once a second at most: a switch in S3SS's menu during play is seen)
    if (g_s3ssTexturesAsked < 0) g_s3ssTexturesAsked = ApexConfig::GetUi().s3ssTexturesAsked;
    const S3SSTextures::State& s = S3SSTextures::Get();
    if (g_s3ssTexturesAsked && s.s3ss && !s.lot && !s.sim && !s.liveLot && !s.liveSim) {
        SetS3SSTexturesAsked(false);
        LOG_INFO("[Menu] Sims3SettingsSetter uncompressed textures are off: the question comes back if they are turned on again");
    }
    if (g_s3ssTexturesAsked || PublicTestPending() || WelcomeActive()) return false;
    return S3SSTextures::Recommended();
}
void S3SSTexturesQuestionCard() {
    const int answer = QuestionCard("##S3SSTexturesCard", IconId::Gauge, "Turn off uncompressed textures?", kS3SSTexturesText,
                                    "You can change it later in Settings \xE2\x80\xBA Compatibility", "Not now", "Turn off");
    if (answer < 0) return;
    const bool failed = answer == 1 && !S3SSTextures::Apply();
    SetS3SSTexturesAsked(true);
    LOG_INFO(std::format("[Menu] Sims3SettingsSetter uncompressed textures question: {}", answer == 0 ? "not now" : failed ? "turn off failed" : "turned off"));
    if (failed) { // the reason and the way to change it by hand are in Settings > Compatibility
        g_page = PageSettings;
        g_settingsTab = SettingsCompatibility;
        Overlay::SetVisible(true);
    }
}
std::string VisibleVersionLabel(float maxTextWidth=FLT_MAX) {
    const std::string version=std::string("v")+APEX_VERSION_STRING;
    if (kMemoryOptimizationTest) {
        const std::string named=version+" · "+std::string(I18n::Tr("RAM and gameplay test"));
        if (maxTextWidth==FLT_MAX || ImGui::CalcTextSize(named.c_str()).x<=maxTextWidth) return named;
    }
    return version;
}

// The version at the rail's end; opens What's new (the public test build: its welcome note)
void VersionButton(ImVec2 pos, float w, float h) {
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kMicroScale);
    const std::string label = VisibleVersionLabel(w - 4.0f * ApexUi::Unit());
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton("##Version", ImVec2(w, h));
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
    if (ts.x <= w)
        ImGui::GetWindowDrawList()->AddText(ImVec2(std::floor(pos.x + (w - ts.x) * 0.5f), std::floor(pos.y + (h - ts.y) * 0.5f)),
                                            ImGui::GetColorU32(Col(ImGui::IsItemHovered() ? VioletTheme::kText : VioletTheme::kTextMuted)), label.c_str());
    ImGui::PopFont();
    const std::string tip = std::string(I18n::Tr(kMemoryOptimizationTest ? "RAM and gameplay test" : "What's new")) + " \xC2\xB7 " APEX_PRODUCT_NAME " " APEX_VERSION_STRING;
    ApexUi::Tooltip(tip.c_str());
    if (!clicked) return;
    if (kMemoryOptimizationTest) {
        ImGui::OpenPopup("##PublicTestWelcome");
        return;
    }
    g_page = PageWhatsNew;
    HideWelcome();
    g_search[0] = '\0';
}

// The toast in the middle of the page, at its bottom: "<what changed>  Undo" for 10 s, a notice for 4 (fading; the timer
// waits while the mouse or the keyboard is on it). left, right: the page's screen x
void DrawToast(float bottomY, float left, float right) {
    if (!g_toast.active) return;
    const float u = ApexUi::Unit();
    const double now = ImGui::GetTime();
    double elapsed = now - g_toast.start;
    const double seconds = g_toast.seconds;
    if (elapsed > seconds) {
        g_toast.active = false;
        return;
    }
    const float fade = elapsed < 0.15 ? static_cast<float>(elapsed / 0.15) : elapsed > seconds - 0.4 ? static_cast<float>((seconds - elapsed) / 0.4) : 1.0f;
    const float rise = ApexUi::ReduceMotion() ? 0.0f : (1.0f - ApexUi::Smooth(std::clamp(fade, 0.0f, 1.0f))) * 10.0f * u; // (it rises in and sinks out)
    const float padX = 14.0f * u, padY = 10.0f * u, gap = ApexUi::kSpace4 * u;
    const float is = ApexUi::kIconSmall * u;
    const char* undoText = I18n::Tr("Undo");
    const ImVec2 textSize = ImGui::CalcTextSize(g_toast.text.c_str());
    const float ig = VioletTheme::kControlIconGap * u;
    const float undoW = is + ig + ImGui::CalcTextSize(undoText).x, lead = g_toast.notice ? is + ig : 0.0f;
    const float lineH = ImGui::GetTextLineHeight();
    const ImVec2 size(padX + lead + textSize.x + (g_toast.notice ? 0.0f : gap + undoW) + padX, padY + lineH + padY);
    const ImVec2 pos(std::floor(std::fmax(left, (left + right - size.x) * 0.5f)), bottomY - size.y - ApexUi::kSpace2 * u + rise);

    ImGui::SetCursorScreenPos(pos);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::fmin(std::fmax(fade, 0.0f), 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Col(VioletTheme::kPopupBg));
    ImGui::PushStyleColor(ImGuiCol_Border, Col(VioletTheme::kInputBorder));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, VioletTheme::kRadiusTile * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginChild("##UndoToast", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const ImVec2 cp = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(cp.x + padX + lead, cp.y + padY), ImGui::GetColorU32(Col(VioletTheme::kText)), g_toast.text.c_str());
        if (g_toast.notice) ApexUi::DrawIcon(dl, IconId::Check, ImVec2(cp.x + padX, cp.y + padY + (lineH - is) * 0.5f), is, ImGui::GetColorU32(Col(VioletTheme::kSuccess)));
        const ImVec2 up(cp.x + padX + textSize.x + gap, cp.y + padY);
        if (!g_toast.notice) ImGui::SetCursorScreenPos(ImVec2(up.x - 0.5f * gap, cp.y + 3.0f * u));
        const bool undo = !g_toast.notice && ImGui::InvisibleButton("##Undo", ImVec2(undoW + gap, size.y - 6.0f * u), ImGuiButtonFlags_EnableNav);
        const bool keyed = !g_toast.notice && ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        if (!g_toast.notice) {
            ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
            const ImU32 col = ImGui::GetColorU32(Col(ImGui::IsItemHovered() ? VioletTheme::kText : VioletTheme::kAccentText));
            ApexUi::DrawIcon(dl, IconId::Undo2, ImVec2(up.x, up.y + (lineH - is) * 0.5f), is, col);
            dl->AddText(ImVec2(up.x + is + ig, up.y), col, undoText);
        }
        if (keyed || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) g_toast.start = now - std::fmin(elapsed, 1.0); // wait while on it
        if (undo && g_toast.sky) {
            SkyLight::UndoTo(g_toast.skyDepth);
            LOG_INFO("[Menu] Undo: " + g_toast.logText);
            g_toast.active = false;
        } else if (undo) {
            ApplyFeatureStateForgetting(g_toast.undo);
            if (g_toast.restoreUi) ApexConfig::SetUi(g_toast.undoUi);
            LOG_INFO("[Menu] Undo: " + g_toast.logText);
            g_toast.active = false;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

bool HoldShortcutDown(const ApexConfig::KeyChord& key) {
    if (!key.vk || key.ctrl || key.shift || key.alt) return false;
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_SHIFT) & 0x8000)) return false;
    const bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    if (key.vk != VK_MENU && altDown) return false;
    return (GetAsyncKeyState(static_cast<int>(key.vk)) & 0x8000) != 0;
}

void MainWindow() {
    const float u = ApexUi::Unit();
    if (kPublicBuild) {
        if (g_page == PageDeveloper) g_page = PageOverview;
    }
    ImGuiIO& io = ImGui::GetIO();
    bool closeRequested = false;

    // ---- keys and pointer, from the previous frame's hover / focus (before any widget sees this frame's input) ----
    const bool dragging = ApexUi::SliderDragging();
    // The configurable peek key hides the menu and makes it inert (never while typing or dragging).
    const auto uiKeys = ApexConfig::GetUi();
    // It starts over the menu and lasts while the key is held: the hidden window is not hovered, so testing the hover
    // every frame would show it again on the next frame and the menu would blink.
    static bool peeking = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_peekButton = false;
    const bool peek = g_peekButton || ((g_menuHovered || peeking) && HoldShortcutDown(uiKeys.peekKey) &&
                                       !io.WantTextInput && !dragging && !ImGui::IsAnyItemActive());
    peeking = peek;
    // (ImGui's keyboard nav closes a popup on Esc before this runs: an Esc on a frame after one was open is the popup's)
    static bool popupBefore = false;
    const bool popupNow = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId), popupWas = popupBefore;
    popupBefore = popupNow;
    if (g_menuFocused && !peek) {
        // Esc: clears the search, then closes the menu (never while a field is being
        // edited or the menu key is being chosen)
        // (on an Atmosphere drill-in page or an older What's new series Esc goes up a level first, as Backspace and the mouse's back button do)
        const bool skyDrill = g_page == PageSkyLight && g_skyPage != SkyAt(SkyPage::Hub) && !AtShadows() && !g_search[0];
        const bool wnDrill = g_page == PageWhatsNew && !g_wnSeries.empty() && !g_search[0]; // an older series page
        const bool presetDrill = g_page == PageProfiles && g_profiles.dialog != ProfilesState::None && !g_search[0]; // a flow, or a preset's page
        const auto goUp = [&] {
            if (presetDrill) ClosePresetFlow();
            else if (skyDrill && !(g_skyPage == SkyAt(SkyPage::Hours) && SkyLight::HoursBack())) g_skyPage = SkyParent(g_skyPage);
            else { g_wnSeries.clear(); g_wnTop = true; }
        };
        const bool idle = g_recRow < 0 && !ImGui::IsAnyItemActive() && !popupNow && !popupWas;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && idle) {
            if (g_search[0]) g_search[0] = '\0';
            else if (presetDrill && !(g_profiles.confirmDelete.empty() && g_profiles.confirmUpdate.empty() && g_profiles.confirmReplace.empty())) // an open question first
                g_profiles.confirmDelete.clear(), g_profiles.confirmUpdate.clear(), g_profiles.confirmReplace.clear();
            else if (g_confirmResetAll) g_confirmResetAll = false;
            else if (skyDrill || wnDrill || presetDrill) goUp();
            else closeRequested = true;
        } else if ((skyDrill || wnDrill || presetDrill) && idle && ((ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !io.WantTextInput) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle + 1))) {
            goUp();
        }
    }
    // Undo: the feature state before a click or a keyboard activation inside the menu (not while a slider is active: the
    // key that ends a keyboard adjustment must not replace the state from before it)
    const bool pointerInMenu = io.MousePos.x >= g_windowMin.x && io.MousePos.y >= g_windowMin.y && io.MousePos.x < g_windowMax.x && io.MousePos.y < g_windowMax.y;
    const bool activation = g_menuFocused && (ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                              ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    if (!peek && !dragging && ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) && pointerInMenu) || activation)) {
        ApexConfig::CaptureFeatureState(g_clickSnapshot);
        g_haveClickSnapshot = true;
    }
    // Opacity: peek hides the whole menu (still there for the pointer, so releasing the key brings it back), dragging a
    // slider 0.35 (the dragged row stays opaque), else 1; eased over about 0.1 s
    const float target = peek ? 0.0f : dragging ? 0.35f : 1.0f;
    g_alpha += (target - g_alpha) * std::fmin(1.0f, io.DeltaTime * 14.0f);
    if (std::fabs(target - g_alpha) < 0.01f || ApexUi::ReduceMotion()) g_alpha = target;
    ApexUi::SetKeepActiveSliderOpaque(dragging && !peek);

    ImGui::SetNextWindowSize(ImVec2(960.0f * u, 700.0f * u), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f * u, 340.0f * u), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, g_alpha);
    // No window padding: the rail runs from border to border; each part pads itself
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    bool open = true;
    // "###ApexWindow": its own id (S3SS's window is ###S3SSWindow), stable whatever the visible name
    const bool drawn = ImGui::Begin(APEX_PRODUCT_NAME "###ApexWindow", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                                                                                 ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    g_menuHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    g_menuFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    g_windowMin = ImGui::GetWindowPos();
    g_windowMax = ImVec2(g_windowMin.x + ImGui::GetWindowWidth(), g_windowMin.y + ImGui::GetWindowHeight());
    if (drawn) {
        ImGui::BeginDisabled(peek);
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const bool names = !ApexConfig::GetUi().sidebarCollapsed;
        float railW = std::floor((names ? kRailW : kRailNarrowW) * u);
        if (names) { // wide enough for the longest name in this language, up to kRailMostW
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kMicroScale);
            for (const Workspace& w : Workspaces()) railW = std::fmax(railW, std::fmin(std::ceil(ImGui::CalcTextSize(I18n::Tr(w.label)).x + 20.0f * u), std::floor(kRailMostW * u)));
            ImGui::PopFont();
        }
        // (the version, links and shortcuts set the page: the place follows it, and a new place's page slides in from its side)
        int place[2] = {};
        CurrentPlace(place[0], place[1]);
        if (place[0] != g_place[0] || place[1] != g_place[1]) {
            ApexUi::StartPageMotion(place[0] != g_place[0] ? (place[0] > g_place[0] ? 1 : -1) : place[1] > g_place[1] ? 1 : -1);
            g_place[0] = place[0], g_place[1] = place[1];
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(wp.x + 1.0f, wp.y + 1.0f), ImVec2(wp.x + railW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kSidebarBg)), ImGui::GetStyle().WindowRounding,
                          ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(wp.x + railW, wp.y + 1.0f), ImVec2(wp.x + railW + 1.0f, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
        Rail(wp, railW, ws.y, names);

        const bool several = Workspaces()[g_place[0]].sections.size() > 1 && !g_search[0] && !WelcomeActive();
        g_placesShown = several && ws.x >= kPlacesFrom * u;
        float placesW = g_placesShown ? std::floor(kPlacesW * u) : 0.0f;
        if (g_placesShown) { // wide enough for the longest section in this language, the same in every workspace, while the page keeps its room
            float longest = 0.0f;
            for (const Workspace& w : Workspaces())
                if (w.sections.size() > 1)
                    for (const Section& s : w.sections) {
                        longest = std::fmax(longest, ImGui::CalcTextSize(I18n::Tr(s.label)).x);
                        for (const SectionPart& part : s.parts) longest = std::fmax(longest, ImGui::CalcTextSize(I18n::Tr(part.label)).x * 0.93f);
                    }
            const float most = std::fmin(kPlacesMostW * u, ws.x - railW - (kPlacesFrom - kRailW - kPlacesW) * u);
            placesW = std::fmax(placesW, std::floor(std::fmin(longest + 68.0f * u, most))); // (68: the row's padding, icon and gaps)
        }
        if (g_placesShown) {
            const float x = wp.x + railW + 1.0f;
            dl->AddRectFilled(ImVec2(x, wp.y + 1.0f), ImVec2(x + placesW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kSidebarBg, 0.45f)));
            dl->AddRectFilled(ImVec2(x + placesW - 1.0f, wp.y + 1.0f), ImVec2(x + placesW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
            Places(ImVec2(x, wp.y), placesW, ws.y, Workspaces()[g_place[0]]);
        }

        const float left = wp.x + railW + 1.0f + placesW, width = ws.x - railW - 1.0f - placesW, topH = std::floor(kTopBarH * u);
        const float padX = std::fmax(kChromePadX * u, std::floor((width - ImGui::GetStyle().ScrollbarSize - kPageMaxW * u) * 0.5f));
        open = TopBar(ImVec2(left, wp.y), width, topH, padX);
        const Workspace& workspace = Workspaces()[g_place[0]];
        const bool sections = several && !g_placesShown;
        float bodyTop = wp.y + topH;
        if (sections) {
            std::vector<ApexUi::SectionItem> items;
            for (const Section& s : workspace.sections) items.push_back({s.icon, s.label, SectionHasNew(s) ? "New" : s.badge});
            ImGui::SetCursorScreenPos(ImVec2(left + kChromePadX * u, bodyTop));
            if (const int hit = ApexUi::SectionBar(workspace.id, g_place[1], items.data(), static_cast<int>(items.size()), width - 2.0f * kChromePadX * u); hit >= 0)
                OpenSection(workspace.sections[hit]);
            bodyTop = std::floor(ImGui::GetItemRectMin().y + kSectionsGap * u); // (one or two rows of names)
        }
        const float changesH = SkyLight::ChangesBar(left, wp.x + ws.x - 1.0f, wp.y + ws.y - 1.0f, padX,
                                                    g_page == PageSkyLight && g_skyPage != SkyAt(SkyPage::Shadows) && !g_search[0] && !WelcomeActive());
        const float flowH = PresetsFooter(left, wp.x + ws.x - 1.0f, wp.y + ws.y - 1.0f, padX, g_page == PageProfiles && !g_search[0] && !WelcomeActive());
        const float bodyBottom = wp.y + ws.y - 1.0f - changesH - flowH, bodyH = std::fmax(bodyBottom - bodyTop, 60.0f * u);
        ImGui::SetCursorScreenPos(ImVec2(left, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, ApexUi::kSpace2 * u));
        // The scrollbar's width is always kept, so a page that grows past the window (a longer list, an opened Advanced)
        // does not narrow every row; its grab shows only while there is something to scroll (last frame's answer)
        static bool s_contentScrolls = false;
        if (!s_contentScrolls)
            for (ImGuiCol c : {ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered, ImGuiCol_ScrollbarGrabActive}) ImGui::PushStyleColor(c, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##Content", ImVec2(width, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        if (!s_contentScrolls) ImGui::PopStyleColor(3);
        s_contentScrolls = ImGui::GetScrollMaxY() > 0.0f;
        if (g_tourScroll >= 0.0f) ImGui::SetScrollY(g_tourScroll); // (developer builds: the menu tour)
        ImGui::PopStyleVar();
        if (g_search[0]) {
            SearchResults();
        } else if (WelcomeActive()) {
            WelcomePage();
        } else {
            ImGui::PushID(g_page); // each page's widgets get their own ids
            {
                const ApexUi::PageMotionScope motion;
                DrawPage();
            }
            ImGui::PopID();
        }
        // room for the download bar, which floats over the page's end: the last row scrolls above it
        if (const float barH = Looks::PacksBarHeight(); barH > 0.0f) ImGui::Dummy(ImVec2(0.0f, barH));
        const bool scrolled = ImGui::GetScrollY() > 0.0f;
        g_tourMax = ImGui::GetScrollMaxY();
        g_tourView = ImGui::GetWindowHeight();
        ImGui::EndChild();
        // a hairline under the bars once the page runs under them
        if (const float edge = ApexUi::Fade(ImGui::GetID("##Edge"), scrolled, VioletTheme::kMotionFast); edge > 0.0f)
            dl->AddRectFilled(ImVec2(left, bodyTop - 1.0f), ImVec2(wp.x + ws.x - 1.0f, bodyTop), ImGui::GetColorU32(Col(VioletTheme::kCardBorder, edge)));
        // Leave the cursor at the window's end so ImGui does not grow the window
        ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y + ws.y - 1.0f));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        // The download bar floats over the end of the content (while a download runs or has just finished);
        // the undo toast goes above it
        const float barLeft = left + kChromePadX * u;
        const float barRight = wp.x + ws.x - ImGui::GetStyle().ScrollbarSize - ApexUi::kSpace4 * u;
        SkyLight::MenuFrame();
        const float barTop = Looks::PacksBar(barLeft, barRight, bodyBottom - ApexUi::kSpace1 * u);
        DrawToast(barTop, left, left + width);
        DeveloperConfirmation();
        PresetShortcutEditor(); // (here, not on the pages that open it: the search results hide everything but matching rows)
        ImGui::EndDisabled();
        PublicTestWelcome();

        // Hold to compare: the eye button, or the configured key while the pointer is over the menu.
        const bool holdKey = g_menuHovered && !peek && !io.WantTextInput && HoldShortcutDown(uiKeys.pictureCompareKey);
        if (g_holdCompare || holdKey) {
            if (Picture::Get().GetParams().enabled) Picture::Get().HoldBypass();
            Looks::HoldBypass(); // the ReShade look too
        }
    }
    g_holdCompare = false;
    ImGui::End();
    ImGui::PopStyleVar(); // Alpha

    // Peek and hold-to-compare belong to the menu while the pointer is over it; not while typing.
    g_keysOverMenu.store((g_menuHovered || peeking) && !io.WantTextInput);
    g_menuTextInput.store(io.WantTextInput);

    // The last change of the frame becomes the undo toast (with the state from before the click)
    std::string change, changeEnglish, changeGroup;
    const bool changed = ApexUi::TakeChange(change, &changeEnglish, &changeGroup);
    size_t skyDepth = 0;
    // (a drag steps on its first frame and reports on release: its step waits; one nobody reported is no toast's)
    const bool skyStep = (changed || !ImGui::IsAnyItemActive()) && SkyLight::TakeHistoryMark(skyDepth);
    if (changed) LOG_INFO("[Menu] Changed: " + changeEnglish); // with the Undo lines, the log shows what the player did
    if (changed && !changeGroup.empty() && g_toast.active && g_toast.group == changeGroup) {
        // one more of the toast's group: same Undo (the state before its first change), new text, the time again
        g_toast.text = change;
        g_toast.logText = changeEnglish;
        g_toast.start = ImGui::GetTime();
        g_haveClickSnapshot = false;
    } else if (changed && skyStep) {
        // an Atmosphere change (keys and drags too): its Undo is the history's, 5 s
        ShowToast(change, {}, changeEnglish);
        g_toast.sky = true, g_toast.skyDepth = skyDepth, g_toast.seconds = kSkyToastSeconds;
        if (!changeGroup.empty()) g_toast.group = changeGroup;
        g_haveClickSnapshot = false;
    } else if (changed && g_haveClickSnapshot) {
        ShowToast(change, g_clickSnapshot, changeEnglish);
        if (!changeGroup.empty()) { g_toast.group = changeGroup; g_toast.seconds = kGroupToastSeconds; }
        g_haveClickSnapshot = false; // the next change takes a new snapshot at its own click
    }
    ApexUi::SetOpenChangeGroup(g_toast.active ? g_toast.group : std::string());

    if (!open || closeRequested) {
        g_keysOverMenu.store(false);
        Overlay::SetVisible(false);
    }
}

// Read-only session gate, using the resolved WorldManager global and documented active/mode fields.
// The render thread publishes a cached bool; the window thread never reads game memory.
std::atomic<bool> g_menuAvailable{false};
std::atomic<unsigned> g_worldEpoch{0}; // bumped when the world session starts or ends (load, travel, quit)
bool g_lastWorldSession = false;
unsigned long long g_menuLiveAt = 0, g_menuGateCheckedAt = 0;
bool WorldSessionActive() {
    return WorldSession::InWorld(); // the world drawn, not a load screen (06/10: the start note showed on Twinbrook's load screen)
}
void UpdateMenuAvailability() {
    const auto now = GetTickCount64();
    if (g_menuGateCheckedAt && now - g_menuGateCheckedAt < 200) return;
    g_menuGateCheckedAt = now;
    const auto startup = g_startup.load();
    const auto* night = Find(kNightLighting);
    const bool session = WorldSessionActive();
    if (session != g_lastWorldSession) {
        g_lastWorldSession = session;
        g_worldEpoch.fetch_add(1);
        Captures::OnWorldSessionChanged(); // the game shows its UI again after a load
    }
    // The menu and the start note from the world selector on (the startup loading window gone), not only
    // once a world is drawn; the screen effects still wait for the world (WorldSession::InWorld)
    (void)night;
    const bool menuReady = session || WorldSession::LoaderDismissed();
    if ((startup != Startup::Running && startup != Startup::RefusedOldBuild) || !menuReady) {
        g_menuLiveAt = 0;
        g_menuAvailable.store(false);
        return;
    }
    if (!g_menuLiveAt) g_menuLiveAt = now;
    g_menuAvailable.store(now - g_menuLiveAt >= 3000);
}

bool BannerNeeded() { return g_startup.load() == Startup::RefusedOldBuild || g_oldStandalone.load(); }

struct NoticeMotionState {
    bool active = false;
    unsigned long long enteredAt = 0;
    unsigned long long exitedAt = 0;
};
struct NoticeMotion {
    bool draw = false;
    float alpha = 1.0f;
    float yOffset = 0.0f;
};
constexpr unsigned long long kNoticeEnterMs = 140;
constexpr unsigned long long kNoticeExitMs = 120;
NoticeMotionState g_captureNoticeMotion, g_compareNoticeMotion, g_hintNoticeMotion;

NoticeMotion AnimateNotice(NoticeMotionState& state, bool active) {
    const unsigned long long now = GetTickCount64();
    if (active) {
        if (!state.active) {
            state.enteredAt = now;
            state.exitedAt = 0;
        }
        state.active = true;
        const float t = std::clamp(static_cast<float>(now - state.enteredAt) / static_cast<float>(kNoticeEnterMs), 0.0f, 1.0f);
        const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        return {true, eased, -8.0f * (1.0f - eased)};
    }
    if (state.active) {
        state.active = false;
        state.exitedAt = now;
    }
    if (!state.exitedAt || now - state.exitedAt >= kNoticeExitMs) {
        state.exitedAt = 0;
        return {};
    }
    const float t = std::clamp(static_cast<float>(now - state.exitedAt) / static_cast<float>(kNoticeExitMs), 0.0f, 1.0f);
    const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    return {true, 1.0f - eased, -4.0f * eased};
}

bool NoticeAnimationsPending() {
    const auto pending = [](const NoticeMotionState& state) {
        return state.active || (state.exitedAt && GetTickCount64() - state.exitedAt < kNoticeExitMs);
    };
    return pending(g_captureNoticeMotion) || pending(g_compareNoticeMotion) || pending(g_hintNoticeMotion);
}
bool NoticeAnimationPending(const NoticeMotionState& state) {
    return state.active || (state.exitedAt && GetTickCount64() - state.exitedAt < kNoticeExitMs);
}

// Old builds found at startup: the combined build (features off) and/or an older standalone S3SSApex.asi (idle).
// One shared anchor for on-screen notices, irrespective of resolution, scale or notice type.
void PlaceScreenNotice(float yOffset = 0.0f) {
    const auto* vp = ImGui::GetMainViewport();
    const float u = ApexUi::Unit();
    const float margin = (ApexUi::kSpace4 + ApexUi::kSpace1) * u;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + margin + yOffset * u), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(1.0f, 1.0f), ImVec2(std::max(1.0f, vp->Size.x - 2.0f * margin), vp->Size.y));
}

bool BeginNoticePill(const char* id, float contentWidth, float alpha = 1.0f, bool recording = false, unsigned borderTint = VioletTheme::kAccentText, float yOffset = 0.0f, bool iconLayout = true) {
    PlaceScreenNotice(yOffset);
    const float u = ApexUi::Unit();
    const float h = ImGui::GetTextLineHeight();
    const float horizontalPadding = iconLayout ? 0.0f : ApexUi::kSpace3 * u;
    const float verticalPadding = iconLayout ? 0.0f : ApexUi::kSpace2 * u;
    // Wrapped text cannot determine an auto-sized width: it otherwise settles at one glyph.
    // Fix width from actual content before Begin, and allow auto-resize only for height.
    const float margin = (ApexUi::kSpace4 + ApexUi::kSpace1) * u;
    const float width = std::ceil(contentWidth + (iconLayout ? 18.0f * u : 2.0f * horizontalPadding));
    const float height = iconLayout ? std::max(44.0f * u, h + 16.0f * u) : std::round(h * 1.6f) + 2.0f * verticalPadding;
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, height), ImVec2(width, height));
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    {
        const auto* vp = ImGui::GetMainViewport();
        // Explicit size/position avoids first-frame pivot deferral on a new ImGui window.
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - width) * 0.5f, vp->Pos.y + margin + yOffset * u), ImGuiCond_Always);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(horizontalPadding, verticalPadding));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, height * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, h + 2.0f * verticalPadding));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Col(VioletTheme::kWindowBg, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border, Col(recording ? VioletTheme::kError : borderTint, 0.18f));
    return ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                      ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
}

void EndNoticePill() {
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(5);
}

float NoticeContentWidth(const std::string& text) {
    const float u = ApexUi::Unit();
    return ImGui::CalcTextSize(text.c_str()).x + (48.0f + 14.0f) * u;
}

void NoticeText(const std::string& text, IconId icon, bool recording = false, unsigned tint = VioletTheme::kAccentText) {
    const float pulse = recording ? 0.6f + 0.4f * std::abs(std::sin(static_cast<float>(GetTickCount64() % 2000) * 3.14159265f / 2000.0f)) : 1.0f;
    const float u = ApexUi::Unit();
    const ImVec2 start = ImGui::GetWindowPos();
    const float height = ImGui::GetWindowHeight();
    const float iconSize = 20.0f * u;
    const float compartment = 48.0f * u;
    const float textX = compartment + 14.0f * u;
    const std::string& displayText = text;
    const ImVec2 textSize = ImGui::CalcTextSize(displayText.c_str());
    const float iconY = start.y + (height - iconSize) * 0.5f;
    ApexUi::Icon(icon, ImVec2(start.x + (compartment - iconSize) * 0.5f, iconY), iconSize,
                 ImGui::GetColorU32(Col(recording ? VioletTheme::kError : tint, pulse)));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float separatorHalf = 11.0f * u;
    dl->AddLine(ImVec2(start.x + compartment, start.y + height * 0.5f - separatorHalf),
                ImVec2(start.x + compartment, start.y + height * 0.5f + separatorHalf),
                ImGui::GetColorU32(Col(recording ? VioletTheme::kError : tint, 0.25f)), 1.0f * u);
    dl->AddText(ImVec2(start.x + textX, start.y + (height - textSize.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), displayText.c_str());
    ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
}

void Banner() {
    std::string detail, oldModule;
    {
        std::lock_guard<std::mutex> lock(g_detailLock);
        detail = g_startupDetail;
        oldModule = g_oldStandaloneModule;
    }
    const bool refused = g_startup.load() == Startup::RefusedOldBuild;
    PlaceScreenNotice();
    ImGui::SetNextWindowBgAlpha(0.9f);
    if (ImGui::Begin("##ApexBanner", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                              ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        ApexUi::InlineIcon(IconId::TriangleAlert, ApexUi::kIconMedium * ApexUi::Unit(), ImGui::GetColorU32(Col(VioletTheme::kWarning)));
        ImGui::SameLine();
        if (refused) {
            ImGui::TextColored(Col(VioletTheme::kError), "%s", I18n::Tr(APEX_PRODUCT_NAME " is off"));
            ImGui::TextUnformatted(I18n::Tr("An old combined build (Sims3SettingsSetter with Apex inside) is also installed:"));
            ImGui::TextUnformatted(detail.c_str());
            ImGui::TextUnformatted(I18n::Tr("Delete that file from Game\\Bin, keep the official Sims3SettingsSetter.asi, then restart the game."));
        }
        if (g_oldStandalone.load()) {
            if (refused) ImGui::Separator();
            ImGui::TextColored(Col(VioletTheme::kWarning), "%s", I18n::Trf("An older {} is also installed. Delete it from Game\\Bin.", oldModule).c_str());
            ImGui::TextUnformatted(I18n::Tr("It's the previous version of " APEX_PRODUCT_NAME " and stays idle for now. Keep ApexRadiance.asi and the official "
                                            "Sims3SettingsSetter.asi."));
        }
    }
    ImGui::End();
}

// ---- The start note (a compact pill): the logo, "Apex Radiance is ready", a dot, "press" and the
// menu key in light violet, in a dark rounded pill with a faint violet border, top-center, at every start (never
// takes input; fades out). Starts only after the loaded-world/menu gate settles. Each frame counts at most 100 ms
// so a loading stall does not use up the note; opening the menu ends it. ----
constexpr int kHintMs = 4000;
 // 4 s
int g_hintLeftMs = 0;                  // time on screen left (render thread)
bool g_hintStarted = false;            // started once this start
unsigned long long g_hintLastDraw = 0; // the previous Hint() frame

// Render thread, every frame (Client::AlwaysDraw)
void UpdateHint() {
    if (g_startup.load() != Startup::Running) return;
    if (!g_menuAvailable.load()) {
        g_hintLastDraw = 0; // hide and pause a live hint during another load
        return;
    }
    if (!g_hintStarted) {
        g_hintStarted = true;
        if (ApexConfig::GetUi().startNote && !Overlay::IsVisible()) {
            g_hintLeftMs = kHintMs;
            g_hintLastDraw = 0;
        }
    }
}

bool HintVisible() { return g_menuAvailable.load() && (g_hintLeftMs > 0 || NoticeAnimationPending(g_hintNoticeMotion)); }

void Hint() {
    const unsigned long long now = GetTickCount64();
    if (g_hintLastDraw) g_hintLeftMs -= static_cast<int>(std::min<unsigned long long>(now - g_hintLastDraw, 100));
    g_hintLastDraw = now;
    const NoticeMotion motion = AnimateNotice(g_hintNoticeMotion, g_hintLeftMs > 0);
    if (!motion.draw) return;
    const std::string ready = I18n::Tr(APEX_PRODUCT_NAME " is ready");
    const std::string press = I18n::Tr("press");
    const std::string key = ApexConfig::KeyChordText(ApexConfig::GetUi().toggle);
    const float u = ApexUi::Unit();
    const float lineH = ImGui::GetTextLineHeight();
    const float logo = std::round(lineH * 1.6f); // 26 px beside 16 px text, as the mock-up
    const std::string text = ready + " \xC2\xB7 " + press + " " + key;
    if (BeginNoticePill("##ApexHint", ImGui::CalcTextSize(text.c_str()).x + logo + 10.0f * u, motion.alpha, false,
                        VioletTheme::kAccentText, motion.yOffset, false)) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(logo, logo));
        if (!ApexUi::DrawLogo(ImGui::GetWindowDrawList(), p, ImVec2(p.x + logo, p.y + logo), ImGui::GetStyle().Alpha))
            ApexUi::DrawIcon(ImGui::GetWindowDrawList(), IconId::Sparkles, p, logo, ImGui::GetColorU32(Col(VioletTheme::kAccent)));
        ImGui::SameLine(0.0f, 10.0f * u);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (logo - lineH) * 0.5f);
        ImGui::TextUnformatted(text.c_str());
    }
    EndNoticePill();
}

NoticeMotionState g_presetNoticeMotion;
bool PresetPillVisible() { return g_presetPillLeftMs > 0 || NoticeAnimationPending(g_presetNoticeMotion); }

// The preset applied by its keys with the menu closed: its icon and name, in the start note's pill
void PresetPill() {
    const unsigned long long now = GetTickCount64();
    if (g_presetPillLastDraw) g_presetPillLeftMs -= static_cast<int>(std::min<unsigned long long>(now - g_presetPillLastDraw, 100));
    g_presetPillLastDraw = now;
    const NoticeMotion motion = AnimateNotice(g_presetNoticeMotion, g_presetPillLeftMs > 0);
    if (!motion.draw) return;
    const float u = ApexUi::Unit();
    const float lineH = ImGui::GetTextLineHeight();
    const float icon = std::round(lineH * 1.25f);
    const std::string& text = g_presetPillName;
    if (BeginNoticePill("##ApexPresetApplied", ImGui::CalcTextSize(text.c_str()).x + icon + 10.0f * u, motion.alpha, false,
                        VioletTheme::kAccentText, motion.yOffset, false)) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float box = std::round(lineH * 1.6f);
        ImGui::Dummy(ImVec2(icon, box));
        const float inset = (box - icon) * 0.5f;
        ApexUi::DrawIcon(ImGui::GetWindowDrawList(), g_presetPillIcon, ImVec2(p.x, p.y + inset), icon,
                         ImGui::GetColorU32(Col(VioletTheme::kAccent)));
        ImGui::SameLine(0.0f, 10.0f * u);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (box - lineH) * 0.5f);
        ImGui::TextUnformatted(text.c_str());
    }
    EndNoticePill();
}

// Key capture for the optional editor in Settings > Shortcuts.
// The first key pressed now (with the modifiers held at that moment); false while none
bool CaptureChord(ApexConfig::KeyChord& out) {
    for (UINT vk = 0x08; vk <= 0xFE; vk++) {
        switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN: case VK_ESCAPE: case VK_RETURN: case VK_SPACE: case VK_TAB: case VK_CAPITAL: case VK_NUMLOCK:
        case VK_LBUTTON: case VK_RBUTTON: case VK_MBUTTON: case VK_XBUTTON1: case VK_XBUTTON2:
            continue;
        default: break;
        }
        if (!(GetAsyncKeyState(static_cast<int>(vk)) & 0x8000)) continue;
        ApexConfig::KeyChord c;
        c.vk = vk;
        c.ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        c.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        c.alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        if (vk == VK_INSERT && !c.ctrl && !c.shift && !c.alt) continue; // S3SS's own key
        out = c;
        return true;
    }
    return false;
}

// The same, with Space and Enter allowed (the shortcut editor; its checks refuse them alone)
bool CaptureChordAny(ApexConfig::KeyChord& out) {
    for (UINT vk : {static_cast<UINT>(VK_SPACE), static_cast<UINT>(VK_RETURN)})
        if (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) {
            out.vk = vk;
            out.ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            out.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
            out.alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            return true;
        }
    return CaptureChord(out);
}

bool CaptureHoldKey(ApexConfig::KeyChord& out) {
    for (UINT vk = 0x08; vk <= 0xFE; vk++) {
        if (vk == VK_ESCAPE || vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2 ||
            vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT || vk == VK_RSHIFT ||
            vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU ||
            vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL) continue;
        if (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) {
            out = ApexConfig::KeyChord{vk, false, false, false};
            return true;
        }
    }
    // Alt is a useful standalone hold key; Shift and Ctrl are deliberately not accepted as base keys.
    if (GetAsyncKeyState(VK_MENU) & 0x8000) {
        out = ApexConfig::KeyChord{VK_MENU, false, false, false};
        return true;
    }
    return false;
}

// ---- Shortcuts: Settings > Shortcuts ----
// A key is recorded by clicking its chip and pressing the combination: while recording, every key press is eaten
// (Client::HotkeyDown, CaptureKey) so neither the game nor another shortcut sees it; Esc cancels. A combination is refused
// with a note when it is another action's, the game's cheat console (Ctrl+Shift+C), Windows' own (Alt+F4, Alt+Tab),
// Sims3SettingsSetter's menu (Insert alone), or a bare letter, digit or Space (it would stop that key from typing in the game).
enum ShortcutRow : int {
    RowMenu, RowCompare, RowRefresh, RowScreenshot, RowRecorder, RowProbe, RowDiagnostics, RowFrameCapture,
    RowSearch, RowPeek, RowPictureCompare, RowVideo, RowLooks, RowExternalKey, RowCount
};
// The other recorder's key: text in [capture.video] external_key (Win+ allowed)
bool IsCaptureKeyRow(int row) { return row == RowExternalKey; }
UINT g_recHeldVk = 0;       // a refused key still held: ignored until released
bool g_recWaitRelease = false; // recording starts only once every key is up (the click's Enter, a held chord)
int g_recSeenFrame = -1;       // the last frame the editor was drawn: recording stops when it is not (menu closed, page left)
std::string g_recNote;      // why the last combination was refused

ApexConfig::KeyChord RowKey(int row) {
    if (row == RowMenu) return ApexConfig::GetUi().toggle;
    switch (row) {
    case RowCompare: return Hotkeys::Key(Hotkeys::Action::Compare);
    case RowRefresh: return Hotkeys::Key(Hotkeys::Action::Refresh);
    case RowScreenshot: return Hotkeys::Key(Hotkeys::Action::Screenshot);
    case RowRecorder: return Hotkeys::Key(Hotkeys::Action::Recorder);
    case RowProbe: return Hotkeys::Key(Hotkeys::Action::Probe);
    case RowDiagnostics: return Hotkeys::Key(Hotkeys::Action::Diagnostics);
    case RowFrameCapture: return Hotkeys::Key(Hotkeys::Action::FrameCapture);
    case RowSearch: return ApexConfig::GetUi().searchKey;
    case RowPeek: return ApexConfig::GetUi().peekKey;
    case RowLooks: return ApexConfig::GetUi().looksKey;
    case RowVideo: return ApexCapture::Get().video.recordKey;
    case RowExternalKey: { // text; a Win+ key never clashes
        UINT vk = 0; bool c = false, s = false, a = false, w = false;
        if (!ApexCapture::ParseExternalKey(ApexCapture::Get().video.externalKey, vk, c, s, a, w) || w) return {0, false, false, false};
        return {vk, c, s, a};
    }
    default: return ApexConfig::GetUi().pictureCompareKey;
    }
}
const char* RowName(int row) {
    switch (row) {
    case RowMenu: return "Open the menu";
    case RowCompare: return "Compare with the game";
    case RowRefresh: return "Refresh lights";
    case RowScreenshot: return "Take a screenshot";
    case RowRecorder: return "Record a problem"; // (the three captures of the Report page)
    case RowProbe: return "Point at an object";
    case RowDiagnostics: return "Save a snapshot";
    case RowFrameCapture: return "Frame Capture";
    case RowSearch: return "Search the settings";
    case RowPeek: return "Hide the menu while held";
    case RowVideo: return "Record a video";
    case RowLooks: return "Shaders on or off";
    case RowExternalKey: return "The other app's key";
    default: return "Compare without Color";
    }
}
const char* RowText(int row) {
    switch (row) {
    case RowMenu: return "Opens and closes the " APEX_PRODUCT_NAME " menu";
    case RowCompare: return "Turns Apex's effects off and on, to see the difference";
    case RowRefresh: return "Relights the ground, lots and rooms when something loaded wrong";
    case RowScreenshot: return "Saves the finished game image after Apex's visual effects";
    case RowRecorder: return "For flicker, stutter or jumps; up to a minute";
    case RowProbe: return "For one object that looks wrong";
    case RowDiagnostics: return "For a lamp or room that is lit wrong";
    case RowFrameCapture: return "Records draw calls for troubleshooting";
    case RowSearch: return "Opens the search box";
    case RowPeek: return "Hold the key over the menu to hide it and see the game";
    case RowVideo: return "Press once to start, again to stop";
    case RowLooks: return "Turns your shaders off and back on";
    case RowExternalKey: return "Only with Recorder set to Another app: Apex presses it to start Xbox Game Bar, OBS or ShadowPlay";
    default: return "Hold the key over the menu to see the game without Color";
    }
}
bool SameChord(const ApexConfig::KeyChord& a, const ApexConfig::KeyChord& b) {
    return a.vk == b.vk && a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt;
}
// Empty when the combination can be used for `row`, else why not (English, translated where drawn)
std::string ChordProblem(const ApexConfig::KeyChord& c, int row) {
    const bool mods = c.ctrl || c.shift || c.alt;
    if (c.vk == VK_ESCAPE) return "Escape cancels the current action";
    if (c.vk == VK_F10 && !mods) return "F10 is reserved for hiding the game's interface";
    if (c.vk == VK_LWIN || c.vk == VK_RWIN || c.vk == VK_APPS) return "Windows keys are reserved by Windows";
    if (c.vk == VK_INSERT && !mods) return "Insert alone opens Sims3SettingsSetter's menu";
    if (c.vk == 'C' && c.ctrl && c.shift && !c.alt) return "Ctrl+Shift+C is the game's cheat console";
    if ((c.vk == VK_F4 || c.vk == VK_TAB) && c.alt) return "That combination belongs to Windows";
    if ((row == RowPeek || row == RowPictureCompare) && mods) return "Choose one key without modifiers for this hold action";
    if (row != RowPeek && row != RowPictureCompare && !mods && ((c.vk >= 'A' && c.vk <= 'Z') || (c.vk >= '0' && c.vk <= '9') || c.vk == VK_SPACE ||
                  c.vk == VK_RETURN || c.vk == VK_BACK || c.vk == VK_DELETE || c.vk == VK_TAB || (c.vk >= VK_LEFT && c.vk <= VK_DOWN)))
        return "Use it with Ctrl, Shift or Alt: alone it would stop that key from typing in the game";
    for (int r = 0; r < RowCount; r++) {
        if (r == RowScreenshot && !ApexConfig::GetUi().screenshotShortcutEnabled) continue;
        if (r == RowFrameCapture && kPublicBuild) continue;
        if (r != row && SameChord(RowKey(r), c)) return I18n::Trf("Already used by: {}", I18n::Tr(RowName(r)));
    }
    return {};
}
// The other app's key: the text kept in [capture.video] external_key ("" removes the key)
void StoreCaptureKey(int row, const std::string& text) {
    ApexCapture::Settings s = ApexCapture::Get();
    s.video.externalKey = text;
    ApexCapture::Set(s);
    LOG_INFO(std::format("[Menu] {}: {}", RowName(row), text.empty() ? std::string("none") : text));
}
void StoreRowKey(int row, const ApexConfig::KeyChord& c) {
    if (IsCaptureKeyRow(row)) { StoreCaptureKey(row, ApexConfig::KeyChordText(c)); return; }
    if (row == RowVideo) { // kept in [capture.video] record_key, not in the shortcut presets
        ApexCapture::Settings s = ApexCapture::Get();
        s.video.recordKey = c;
        ApexCapture::Set(s);
        LOG_INFO(std::format("[Menu] {}: {}", RowName(row), ApexConfig::KeyChordText(c)));
        return;
    }
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    const int base = ui.hotkeyPreset >= 0 && ui.hotkeyPreset < static_cast<int>(Hotkeys::Preset::Count) ? ui.hotkeyPreset : static_cast<int>(Hotkeys::Preset::FKeys);
    if (ui.hotkeyPreset != Hotkeys::kMine) ui.minePresetBase = base;
    if (row == RowMenu) ui.toggle = c;
    else switch (row) {
    case RowCompare: ui.compareKey = c; break;
    case RowRefresh: ui.refreshKey = c; break;
    case RowScreenshot: ui.screenshotKey = c; break;
    case RowRecorder: ui.recorderKey = c; break;
    case RowProbe: ui.probeKey = c; break;
    case RowDiagnostics: ui.diagnosticsKey = c; break;
    case RowFrameCapture: ui.frameCaptureKey = c; break;
    case RowSearch: ui.searchKey = c; break;
    case RowPeek: ui.peekKey = c; break;
    case RowPictureCompare: ui.pictureCompareKey = c; break;
    case RowLooks: ui.looksKey = c; break;
    default: break;
    }
    ui.hotkeyPreset = Hotkeys::kMine;
    ui.keyChosen = true;
    ApexConfig::SetUi(ui);
    LOG_INFO(std::format("[Menu] {}: {}", RowName(row), ApexConfig::KeyChordText(c)));
}
// Render thread, every frame while a row records
void RecordStep() {
    if (g_recRow < 0) return;
    // not while the editor is not on screen, nor while another window has the keyboard (review 30/09, M1)
    if (!Overlay::IsVisible() || ImGui::GetFrameCount() - g_recSeenFrame > 2) {
        g_recRow = -1;
        g_recNote.clear();
        return;
    }
    DWORD pid = 0;
    const HWND fg = GetForegroundWindow();
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) return;
    if (g_recWaitRelease) {
        for (int vk = 0x08; vk <= 0xFE; vk++)
            if (vk != VK_LBUTTON && vk != VK_RBUTTON && vk != VK_MBUTTON && (GetAsyncKeyState(vk) & 0x8000)) return;
        g_recWaitRelease = false;
    }
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
        g_recRow = -1;
        g_recNote.clear();
        return;
    }
    if (g_recHeldVk) {
        if (GetAsyncKeyState(static_cast<int>(g_recHeldVk)) & 0x8000) return;
        g_recHeldVk = 0;
    }
    const bool modsDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_SHIFT) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000);
    if (IsCaptureKeyRow(g_recRow) && !modsDown && ((GetAsyncKeyState(VK_DELETE) & 0x8000) || (GetAsyncKeyState(VK_BACK) & 0x8000))) {
        StoreCaptureKey(g_recRow, {}); // Delete or Backspace alone: no key
        g_recRow = -1;
        g_recNote.clear();
        return;
    }
    ApexConfig::KeyChord c;
    const bool holdKeyRow = g_recRow == RowPeek || g_recRow == RowPictureCompare;
    if (!(holdKeyRow ? CaptureHoldKey(c) : CaptureChordAny(c))) return;
    // the other app's key may use the Windows key (Win+Alt+R = Xbox Game Bar); no Apex key uses it, so it never clashes
    const bool win = g_recRow == RowExternalKey && ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000));
    if (win) {
        const std::string text = "Win+" + ApexConfig::KeyChordText(c);
        if (!ApexCapture::ExternalKeyAllowed(text)) {
            g_recNote = text + ": " + I18n::Tr("That combination belongs to Windows");
            g_recHeldVk = c.vk;
            return;
        }
        StoreCaptureKey(g_recRow, text);
        g_recRow = -1;
        g_recNote.clear();
        return;
    }
    const std::string problem = ChordProblem(c, g_recRow);
    if (!problem.empty()) {
        g_recNote = ApexConfig::KeyChordText(c) + ": " + I18n::Tr(problem.c_str()); // a text already translated comes back as it is
        g_recHeldVk = c.vk;
        return;
    }
    StoreRowKey(g_recRow, c);
    g_recRow = -1;
    g_recNote.clear();
}
void ApplyPreset(int preset) {
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    ui.hotkeyPreset = preset;
    ui.toggle = Hotkeys::PresetMenu(static_cast<Hotkeys::Preset>(preset));
    ui.compareKey.vk = ui.refreshKey.vk = 0;
    ui.probeKey.vk = ui.diagnosticsKey.vk = ui.recorderKey.vk = ui.frameCaptureKey.vk = 0;
    ui.keyChosen = true;
    ApexConfig::SetUi(ui);
    LOG_INFO(std::format("[Menu] Shortcut preset: {}", Hotkeys::PresetName(static_cast<Hotkeys::Preset>(preset))));
}

std::string KeyChipText(int row) {
    if (g_recRow == row) return std::string(I18n::Tr("Press the keys\xE2\x80\xA6"));
    if (IsCaptureKeyRow(row)) { // as written in the file (Win+ included, trimmed); empty = none
        const std::string t = ApexCapture::Get().video.externalKey;
        return t.empty() ? std::string(I18n::Tr("No key")) : t;
    }
    return ApexConfig::KeyChordText(RowKey(row));
}
// The note under a card while one of its rows records
void RecordNote(bool captureCard) {
    if (g_recRow < 0 || IsCaptureKeyRow(g_recRow) != captureCard) return;
    const char* idle = captureCard ? I18n::Tr("Press the new combination now; Esc cancels, Delete removes the key")
                                   : I18n::Tr("Press the new combination now; Esc cancels");
    ApexUi::IconNote(IconId::Keyboard, g_recNote.empty() ? idle : g_recNote.c_str(), g_recNote.empty() ? VioletTheme::kAccent : VioletTheme::kWarning);
}
float KeyChipWidth(int row) {
    const std::string text = KeyChipText(row);
    // (the shared control column, so the keys start where the preset dropdown above them does)
    const float column = ApexUi::ControlColumnWidth();
    return std::fmax(ImGui::CalcTextSize(text.c_str()).x + 2.0f * ImGui::GetStyle().FramePadding.x, column > 0.0f ? column : 150.0f * ApexUi::Unit());
}

// The key chip of a row: its keys, or the recording prompt; a click starts recording
void KeyChip(int row) {
    ImGui::PushID(row);
    const bool rec = g_recRow == row;
    const std::string text = KeyChipText(row);
    // (inside its row the cursor already stands at the column's start: the key fills the column to the row's end)
    const float w = std::fmax(KeyChipWidth(row), ImGui::GetContentRegionAvail().x);
    if (ApexUi::TextButton((text + "##Chip").c_str(), nullptr, rec ? ButtonKind::Primary : ButtonKind::Secondary, w)) {
        g_recRow = rec ? -1 : row;
        g_recWaitRelease = true;
        g_recNote.clear();
        g_recHeldVk = 0;
    }
    if (ImGui::IsItemHovered() && !rec) ImGui::SetTooltip("%s", I18n::Tr("Click, then press the new combination (Esc cancels)"));
    ImGui::PopID();
}

// The presets with a key of their own: the same Set and Remove as on each preset's page
void PresetShortcutsCard() {
    const auto keys = ApexConfig::GetUi().profileShortcuts;
    if (keys.empty()) return;
    if (g_profiles.listDirty) ReadPresetList(g_profiles);
    if (ApexUi::BeginCard("##PresetShortcuts")) {
        ApexUi::CardHeader(IconId::Bookmark, "Presets", "Each applies its preset, even with the menu closed", nullptr, nullptr);
        ApexUi::CardDivider();
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const float gap = ApexUi::kSpace2 * ApexUi::Unit();
        for (const ProfileItem& item : g_profiles.list) {
            const std::string key = item.Key(), combo = Hotkeys::ComboText(PresetShortcut(keys, key));
            if (combo.empty()) continue;
            const std::string name = PresetShownName(item);
            ImGui::PushID(key.c_str());
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(name.c_str(), combo.c_str(), ApexUi::ButtonWidth("Remove", false) + gap + ApexUi::ButtonWidth("Change", false), item.icon)) {
                if (ApexUi::TextButton("Remove")) SetPresetShortcut(key, {});
                ImGui::SameLine(0.0f, gap);
                if (ApexUi::TextButton("Change")) g_presetKeyEditing = key, g_presetKeyEditingName = name, g_presetKeyOpenEditor = true;
                ApexUi::EndControlRow();
            }
            ImGui::PopID();
        }
    }
    ApexUi::EndCard();
}

// Shared key editor for Settings > Shortcuts.
void ShortcutsTab() {
    ImGui::PushID("Shortcuts");
    g_recSeenFrame = ImGui::GetFrameCount();
    // (the same cards in the search results: their rows hide themselves when they do not match)

    if (ApexUi::BeginCard("##MainShortcuts")) {
        ApexUi::CardHeader(IconId::Keyboard, "Main shortcuts", "They work while you play", nullptr, nullptr);
        ApexUi::CardDivider();
        const auto current = ApexConfig::GetUi();
        const int selected = current.hotkeyPreset < 0 ? static_cast<int>(Hotkeys::Preset::FKeys)
            : std::clamp(current.hotkeyPreset, 0, Hotkeys::kMine);
        static const char* const presets[] = {"Letters", "Numbers", "F keys", "Custom"};
        // (the menu's own dropdown, as Language: Custom is listed only while the player's own keys are in use, and
        // choosing it changes nothing; no default, so no reset button that would wipe the player's own keys)
        int choice = selected;
        if (ApexUi::SelectRow("Key set", "Changes the main shortcuts together", "##MainPreset", &choice, presets,
                              selected == Hotkeys::kMine ? 4 : 3, 180.0f) &&
            choice != Hotkeys::kMine)
            ApplyPreset(choice);
        for (int row : {RowMenu, RowCompare, RowRefresh, RowScreenshot, RowVideo, RowLooks}) {
            ImGui::BeginDisabled(row == RowScreenshot && !ApexConfig::GetUi().screenshotShortcutEnabled);
            if (ApexUi::BeginControlRow(RowName(row), nullptr, KeyChipWidth(row))) {
                KeyChip(row);
                ApexUi::EndControlRow();
            }
            ImGui::EndDisabled();
        }
        if (ApexUi::BeginControlRow(RowName(RowExternalKey), RowText(RowExternalKey), KeyChipWidth(RowExternalKey))) { // [capture.video] external_key
            KeyChip(RowExternalKey);
            ApexUi::EndControlRow();
        }
        RecordNote(false);
        RecordNote(true);
        ApexUi::IconNote(IconId::Info, "F10 always hides the game interface");
    }
    ApexUi::EndCard();

    PresetShortcutsCard();

    if (ApexUi::BeginCard("##ReportShortcuts")) {
        ApexUi::CardHeader(IconId::Bug, "Report a problem", "The three captures on the Report a problem page", nullptr, nullptr);
        ApexUi::CardDivider();
        for (int row : {RowRecorder, RowProbe, RowDiagnostics}) {
            if (!ApexUi::BeginControlRow(RowName(row), RowText(row), KeyChipWidth(row))) continue;
            KeyChip(row);
            ApexUi::EndControlRow();
        }
        if (!kPublicBuild && ApexUi::BeginControlRow(RowName(RowFrameCapture), RowText(RowFrameCapture), KeyChipWidth(RowFrameCapture))) {
            KeyChip(RowFrameCapture);
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();

    // One column like every other card (the side-by-side table and its Personalize card are gone: the startup hint is
    // the Startup menu hint switch on the Menu tab)
    if (ApexUi::BeginCard("##InMenu")) {
        ApexUi::CardHeader(IconId::AppWindow, "While Apex is open", "Quick ways to navigate and compare", nullptr, nullptr);
        ApexUi::CardDivider();
        for (int row : {RowSearch, RowPeek, RowPictureCompare}) {
            if (!ApexUi::BeginControlRow(RowName(row), RowText(row), KeyChipWidth(row))) continue;
            KeyChip(row);
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- Compare with the game (its shortcut): Night Lighting, Ambient Occlusion, Depth Blur, Edge Smoothing and the picture filters off, then
// back as they were. Not saved: the features are installed / removed directly, and the picture filters are set without a
// save (a setting saved meanwhile from the menu could store them off: the menu is closed while comparing, normally).
bool g_comparing = false;
std::vector<ApexPatch*> g_comparePaused;
bool g_comparePicture = false;
bool Comparing() { return g_comparing; }
void ToggleCompare() {
    if (!g_comparing) {
        g_comparePaused.clear();
        for (const char* name : {"NightTerrainRelight", "AmbientOcclusion", "SceneDither", "DepthBlur", "EdgeSmoothing", Looks::kPatchName, SunShadows::kName})
            if (ApexPatch* p = Find(name); p && p->IsEnabled() && p->Uninstall()) g_comparePaused.push_back(p);
        PictureParams pp = Picture::Get().GetParams();
        g_comparePicture = pp.enabled;
        if (pp.enabled) {
            pp.enabled = false;
            Picture::Get().SetParams(pp, false);
        }
        {
            std::vector<std::string> names;
            for (ApexPatch* p : g_comparePaused) names.push_back(p->GetName());
            ApexConfig::SetCompareOverride(names, g_comparePicture); // never saved as off (review H2)
        }
        g_comparing = true;
        LOG_INFO(std::format("[Menu] Compare: {} features off until the shortcut is pressed again", g_comparePaused.size() + (g_comparePicture ? 1 : 0)));
    } else {
        for (ApexPatch* p : g_comparePaused) p->Install();
        g_comparePaused.clear();
        if (g_comparePicture) {
            PictureParams pp = Picture::Get().GetParams();
            pp.enabled = true;
            Picture::Get().SetParams(pp, false);
        }
        ApexConfig::SetCompareOverride({}, false);
        g_comparing = false;
        LOG_INFO("[Menu] Compare: features back on");
    }
}
// While comparing: a small note top centre (the game as it looks without Apex)
bool CompareNote(bool drawAllowed = true) {
    static std::string cachedText;
    if (g_comparing) {
        const std::string key = ApexConfig::KeyChordText(Hotkeys::Key(Hotkeys::Action::Compare));
        cachedText = I18n::Trf("The game without Apex \xC2\xB7 {} to turn it back on", key);
    }
    const NoticeMotion motion = AnimateNotice(g_compareNoticeMotion, g_comparing);
    if (!motion.draw || !drawAllowed) return false;
    if (BeginNoticePill("##ApexCompareNote", NoticeContentWidth(cachedText), motion.alpha, false,
                        VioletTheme::kAccentText, motion.yOffset))
        NoticeText(cachedText, IconId::Columns2);
    EndNoticePill();
    return true;
}
// The looks key: the same as the feature card's switch (Install / Uninstall, saved by the autosave), with a short pill
void ToggleFeatureByKey(const char* patchName, const char* shown, IconId icon) {
    ApexPatch* patch = Find(patchName);
    if (!patch || !Switchable(patch)) return;
    const bool want = !patch->IsEnabled();
    SetPatch(patch, want);
    const bool now = patch->IsEnabled();
    LOG_INFO(std::format("[Menu] Shortcut: {} {}", patchName, now ? "on" : "off"));
    g_presetPillName = I18n::Trf(now ? "{} turned on" : "{} turned off", I18n::Tr(shown));
    if (now != want && !patch->GetLastError().empty()) g_presetPillName += " \xC2\xB7 " + patch->GetLastError();
    g_presetPillIcon = icon;
    g_presetPillLeftMs = kPresetPillMs;
    g_presetPillLastDraw = 0;
}
// Render thread, every frame: the shortcuts that are not the menu key
void RunShortcuts() {
    RecordStep();
    ApexCapture::Poll(); // a recording asked for by its key or the menu
    if (Hotkeys::Take(Hotkeys::Action::Compare)) ToggleCompare();
    if (Hotkeys::Take(Hotkeys::Action::Refresh)) NightLighting::RefreshAll();
    const bool menuShot = std::exchange(g_takeShot, false); // Image > Capture's "Take one" (the F8 path)
    if (Hotkeys::Take(Hotkeys::Action::Screenshot) || menuShot)
        Captures::RequestPlayerScreenshot(ApexConfig::GetUi().screenshotHideGameUi);
    if (Hotkeys::Take(Hotkeys::Action::LooksToggle)) ToggleFeatureByKey(Looks::kPatchName, "Look", IconId::SwatchBook); // "Look turned on", with the card's icon
    RunPresetShortcut();
}

// The capture notes (Report a problem, both builds): a pill at the top center in the start note's style; shown instead of the start note when
// both show, never taking input. While a recording runs: a red dot, its seconds and the key to stop; then "Saved ..." (or
// the other captures' start / saved notes, Captures::Notify) for a few seconds; while a capture session is open and
// nothing else shows: the session and its count, so it is not forgotten.
bool CaptureNote(bool drawAllowed = true) {
    static std::string cachedText;
    static IconId cachedIcon = IconId::Info;
    static bool cachedDot = false;
    static unsigned cachedTint = VioletTheme::kAccentText;
    const int secs = Recorder::SecondsRecorded();
    const Captures::Note note = Captures::CurrentNote();
    std::string text;
    bool dot = false;
    if (LightProbe::Aiming()) {
        text = I18n::Trf("Click the problem to capture it, or press {}. Esc cancels", CaptureKey(Hotkeys::Action::Probe));
    } else if (secs >= 0 && !Recorder::Settling()) {
        text = I18n::Trf("Recording {} s \xC2\xB7 press {} to stop", secs, ApexConfig::KeyChordText(Hotkeys::Key(Hotkeys::Action::Recorder)));
        dot = true;
    } else if (note.visible) {
        text = note.text; // translated when it was made (Captures::Notify callers)
    }
    IconId icon = IconId::Info;
    unsigned tint = VioletTheme::kAccentText;
    if (dot) { icon = IconId::Activity; tint = VioletTheme::kError; }
    else if (LightProbe::Aiming() || note.kind == Captures::NoteKind::Probe) { icon = IconId::Crosshair; }
    else switch (note.kind) {
        case Captures::NoteKind::Success: icon = IconId::CircleCheck; tint = VioletTheme::kSuccess; break;
        case Captures::NoteKind::Warning: icon = IconId::TriangleAlert; tint = VioletTheme::kWarning; break;
        case Captures::NoteKind::Saving: icon = IconId::Save; break;
        case Captures::NoteKind::Screenshot: icon = IconId::Camera; tint = VioletTheme::kSuccess; break;
        case Captures::NoteKind::Info:
        case Captures::NoteKind::Probe: break;
    }
    const bool active = LightProbe::Aiming() || secs >= 0 || note.visible;
    if (active) {
        cachedText = text;
        cachedIcon = icon;
        cachedDot = dot;
        cachedTint = tint;
    }
    const NoticeMotion motion = AnimateNotice(g_captureNoticeMotion, active);
    if (!motion.draw || !drawAllowed) return false;
    if (BeginNoticePill("##ApexCaptureNote", NoticeContentWidth(cachedText), motion.alpha, cachedDot, cachedTint, motion.yOffset))
        NoticeText(cachedText, cachedIcon, cachedDot, cachedTint);
    EndNoticePill();
    return true;
}

// A pixel target only: confirming click is consumed; no per-frame scene scans (a lamp pick tests the lamps once, at its click).
void CaptureTarget() {
    if (!LightProbe::Aiming()) return;
    if (Overlay::IsVisible()) { LightProbe::CancelAim(); return; }
    POINT p{};
    const HWND window = GetForegroundWindow();
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process != GetCurrentProcessId() || !GetCursorPos(&p) || !ScreenToClient(window, &p)) return;
    RECT client{};
    if (!GetClientRect(window, &client) || !PtInRect(&client, p)) return;
    const auto* vp = ImGui::GetMainViewport();
    const float x = vp->Pos.x + p.x * vp->Size.x / std::max<LONG>(1, client.right);
    const float y = vp->Pos.y + p.y * vp->Size.y / std::max<LONG>(1, client.bottom);
    const float r = 9.0f * ApexUi::Unit();
    auto* draw = ImGui::GetForegroundDrawList();
    const ImU32 color = ImGui::GetColorU32(Col(VioletTheme::kAccentText));
    draw->AddCircle(ImVec2(x, y), r, ImGui::GetColorU32(Col(VioletTheme::kWindowBg)), 24, 4.0f);
    draw->AddCircle(ImVec2(x, y), r, color, 24, 1.5f);
    draw->AddLine(ImVec2(x - r - 4, y), ImVec2(x - r + 3, y), color, 1.5f);
    draw->AddLine(ImVec2(x + r - 3, y), ImVec2(x + r + 4, y), color, 1.5f);
    draw->AddLine(ImVec2(x, y - r - 4), ImVec2(x, y - r + 3), color, 1.5f);
    draw->AddLine(ImVec2(x, y + r - 3), ImVec2(x, y + r + 4), color, 1.5f);
}

void TourPictureTaken(const unsigned char* bgr, unsigned width, unsigned height) {
    if (Captures::WritePng(g_tourFile, bgr, width, height)) ++g_tourPictures;
    else LOG_WARNING("[Menu tour] could not write " + ApexUtil::ToUtf8(g_tourFile.wstring()));
}

// (developer builds) one step of the menu tour a frame: show the stop, let it settle, take its picture, scroll or move on
void TourFrame() {
    if constexpr (!kDevToolsBuild) return;
    static bool read = false;
    if (!read) {
        read = true;
        if (const wchar_t* dir = _wgetenv(L"APEX_MENU_TOUR"); dir && *dir) {
            g_tourDir = dir;
            std::error_code ec;
            std::filesystem::create_directories(g_tourDir, ec);
            LOG_INFO("[Menu tour] " + std::to_string(IM_COUNTOF(kTour)) + " pages into " + ApexUtil::ToUtf8(g_tourDir.wstring()));
        }
    }
    if (g_tourDir.empty() || g_tourStop >= IM_COUNTOF(kTour)) return;
    static int settle = 600; // (the game and Apex settle first: about ten seconds)
    if (settle > 0) { --settle; return; }
    if (!Overlay::IsVisible()) Overlay::SetVisible(true);
    const TourStop& stop = kTour[g_tourStop];
    g_page = stop.page;
    if (stop.tab) *stop.tab = stop.value;
    if (g_tourScroll < 0.0f) {
        // a new stop: what the last one opened is closed, then this one's own state is set up
        if (ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true); // (asserts on an empty stack)
        g_search[0] = 0;
        g_welcomeState = stop.special == 3 ? 1 : 0;
        if (stop.special == 2) std::snprintf(g_search, sizeof g_search, "%s", I18n::Tr("Brightness"));
        if (stop.special == 4) StartPresetDialog(ProfilesState::Save);
        g_tourScroll = 0.0f; g_tourShot = 0; g_tourWait = 45; g_tourAsked = false;
        return;
    }
    if (g_tourWait > 0) { --g_tourWait; return; }
    if (!g_tourAsked) {
        char name[96];
        std::snprintf(name, sizeof name, "%02u-%s-%d.png", static_cast<unsigned>(g_tourStop + 1), stop.name, g_tourShot + 1);
        g_tourFile = g_tourDir / name;
        Overlay::RequestFramePicture(&TourPictureTaken);
        g_tourAsked = true;
        g_tourWait = 3;
        return;
    }
    g_tourAsked = false;
    if (g_tourScroll + 1.0f < g_tourMax) {
        g_tourScroll = std::fmin(g_tourMax, g_tourScroll + g_tourView * 0.8f);
        ++g_tourShot;
        g_tourWait = 20;
        return;
    }
    g_tourScroll = -1.0f;
    if (++g_tourStop >= IM_COUNTOF(kTour)) {
        if (ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true); // (asserts on an empty stack)
        g_search[0] = 0;
        g_welcomeState = 0;
        LOG_INFO("[Menu tour] done: " + std::to_string(g_tourPictures) + " pictures");
        Overlay::SetVisible(false);
    }
}

std::atomic<bool> g_returnFromProbe{false};
class GuiClient final : public Overlay::Client {
    bool eatProbeMouseUp = false; // window thread only: the confirming click must not also select/place a game object
    // Window thread only: the game's cheat console is inferred from Ctrl+Shift+C, so the guess must not stick. It ends on
    // Enter/Esc, focus loss, the Apex menu opening, a world change, or 30 s without typing.
    bool cheatConsoleGuess = false;
    unsigned long long cheatConsoleInputAt = 0;
    unsigned cheatConsoleEpoch = 0;
    bool CheatConsoleOpen() {
        if (cheatConsoleGuess && (Overlay::IsVisible() || cheatConsoleEpoch != g_worldEpoch.load() ||
                                  GetTickCount64() - cheatConsoleInputAt > 30000))
            cheatConsoleGuess = false;
        return cheatConsoleGuess;
    }
  public:
    void Draw() override {
        if (Screen::FpsCounterShown() && !Captures::ScreenshotPending()) Screen::DrawFpsCounter(); // System > Display
        if (!g_menuAvailable.load()) {
            Overlay::SetInteractive(false);
            if (HintVisible() && !Captures::ScreenshotPending()) Hint();
            return;
        }
        TourFrame();
        ReturnAfterRecording();
        if (g_returnFromProbe.load() && !LightProbe::Busy() && !Captures::ScreenshotPending() && !Captures::Saving()) {
            g_returnFromProbe.store(false);
            g_page = PageReport;
            Overlay::SetVisible(true);
        }
        Captures::SetScreenshots(ApexConfig::GetUi().captureScreenshot); // [ui] capture_screenshot
        // The recording, snapshot and light capture keys run in Night Lights' frame update: with it off a press would wait
        // there and start a capture whenever Night Lights came back. Taken here, with a note instead.
        CapturesWithoutNightLights();
        static bool s_pruned = false;
        if (!s_pruned) { s_pruned = true; Captures::CloseLeftoverSessions(); Captures::Prune(); } // game start: keep Captures\ within [ui] capture_max_mb / capture_max_folders
        bool noticeShown = false;
        const bool noticesAllowed = !BannerNeeded() && !Captures::ScreenshotPending();
        if (!Captures::ScreenshotPending()) {
            CaptureTarget();
        }
        ApexCapture::DrawTimer(); // [capture.video] timer and red frame while a video records
        noticeShown = CaptureNote(noticesAllowed); // never in the capture's own screenshot
        const bool compareShown = CompareNote(noticesAllowed && !noticeShown);
        if (!noticeShown) noticeShown = compareShown;
        if (BannerNeeded()) { Banner(); noticeShown = true; }
        // the Room to save question: with the menu closed, before the routine pills (the overlay takes the mouse over it)
        const bool roomCard = !Overlay::IsVisible() && noticesAllowed && !noticeShown && RoomToSavePending();
        const bool s3ppCard = !Overlay::IsVisible() && noticesAllowed && !noticeShown && !roomCard && S3PPQuestionPending();
        const bool texCard = !Overlay::IsVisible() && noticesAllowed && !noticeShown && !roomCard && !s3ppCard && S3SSTexturesQuestionPending();
        Overlay::SetInteractive(roomCard || s3ppCard || texCard); // (low memory shows only in Overview > Game memory)
        if (roomCard) { RoomToSaveCard(); noticeShown = true; }
        if (s3ppCard) { S3PPQuestionCard(); noticeShown = true; }
        if (texCard) { S3SSTexturesQuestionCard(); noticeShown = true; }
        if (!Overlay::IsVisible()) {
            if (!noticeShown && PresetPillVisible() && !Captures::ScreenshotPending()) { PresetPill(); noticeShown = true; }
            if (!noticeShown && HintVisible() && !Captures::ScreenshotPending()) Hint();
            return;
        }
        g_presetPillLeftMs = 0;
        AnimateNotice(g_presetNoticeMotion, false);
        g_hintLeftMs = 0; // opening the menu ends the start note
        AnimateNotice(g_hintNoticeMotion, false);
        MainWindow();
    }

    bool AlwaysDraw() override {
        UpdateMenuAvailability();
        UpdateHint();
        if (!g_menuAvailable.load()) { Overlay::SetVisible(false); return HintVisible() || Screen::FpsCounterShown(); }
        if (PublicTestPending() && !BannerNeeded() && !Captures::ScreenshotPending()) Overlay::SetVisible(true);
        RunShortcuts();
        // the capture notes (recording, saved, an open session) show with the menu closed too
        return Screen::FpsCounterShown() || BannerNeeded() || HintVisible() || RoomToSavePending() || S3PPQuestionPending() || S3SSTexturesQuestionPending() || PresetPillVisible() || g_comparing || Recorder::SecondsRecorded() >= 0 || ApexCapture::Recording() || Captures::CurrentNote().visible ||
               NoticeAnimationsPending() || (!g_profiles.loading.empty() && ImGui::GetTime() - g_profiles.applyOpenedAt < 0.14) || LightProbe::Aiming() || g_returnFromProbe.load();
    }

    bool IsToggleKey(WPARAM vk) override {
        if (CheatConsoleOpen()) return false; // the game's cheat console owns all keys until Enter, Esc or Ctrl+Shift+C
        if (g_recRow >= 0 || g_presetKeyRecording.load()) return false; // being recorded as a shortcut
        const ApexConfig::KeyChord c = ApexConfig::GetUi().toggle;
        if (vk != c.vk) return false;
        const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        return ctrl == c.ctrl && shift == c.shift && alt == c.alt;
    }

    float FontScale() override { return ApexConfig::GetUi().fontScale; }
    bool CanOpen() override { return g_menuAvailable.load(); }

    bool OnWindowMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) override {
        if (Screen::OnWindowMessage(hwnd, msg, wp, lp, result)) return true; // Settings > Display: the window's style and position
        if (msg == WM_CLOSE || msg == WM_DESTROY || (msg == WM_ENDSESSION && wp)) ApexCapture::OnGameClosing(); // a playable video file
        if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && !wp)) {
            eatProbeMouseUp = false;
            cheatConsoleGuess = false;
            LightProbe::CancelAim();
        }
        if ((msg == WM_CHAR || msg == WM_KEYDOWN) && cheatConsoleGuess) cheatConsoleInputAt = GetTickCount64();
        if (msg == WM_LBUTTONUP && eatProbeMouseUp) {
            eatProbeMouseUp = false;
            *result = 0;
            return true;
        }
        if (!Overlay::IsVisible() && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) && LightProbe::Aiming()) {
            const POINT pixel{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            RECT client{};
            if (GetForegroundWindow() == hwnd && GetClientRect(hwnd, &client) && PtInRect(&client, pixel) && LightProbe::ConfirmAim(pixel)) {
                eatProbeMouseUp = true;
                if (LightProbe::AimOwner() == LightProbe::AimFor::Probe) g_returnFromProbe.store(true); // (a lamp pick brings the menu back on a hit)
                *result = 0;
                return true;
            }
        }
        return false;
    }

    void GameKeyDown(WPARAM vk, bool repeat) override {
        Captures::ObserveGameUiKey(vk, repeat);
        if (repeat) return;
        const bool cheatConsoleChord = vk == 'C' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0 &&
                                       GetKeyState(VK_MENU) >= 0;
        if (cheatConsoleChord) {
            cheatConsoleGuess = !CheatConsoleOpen();
            cheatConsoleInputAt = GetTickCount64();
            cheatConsoleEpoch = g_worldEpoch.load();
        } else if (cheatConsoleGuess && (vk == VK_RETURN || vk == VK_ESCAPE)) {
            cheatConsoleGuess = false;
        }
    }

    // The configurable peek and hold-to-compare keys belong to the menu while the pointer is over it.
    bool CaptureKey(WPARAM vk) override {
        const auto ui = ApexConfig::GetUi();
        const ApexConfig::KeyChord screenshot = Hotkeys::Key(Hotkeys::Action::Screenshot);
        const bool bareScreenshotKey = ui.screenshotShortcutEnabled && screenshot.vk == vk &&
                                       !screenshot.ctrl && !screenshot.shift && !screenshot.alt;
        const bool holdKey = vk == ui.peekKey.vk && HoldShortcutDown(ui.peekKey);
        const bool pictureKey = vk == ui.pictureCompareKey.vk && HoldShortcutDown(ui.pictureCompareKey);
        return (g_keysOverMenu.load() && (holdKey || pictureKey)) ||
               (Overlay::IsVisible() && !CheatConsoleOpen() && !g_menuTextInput.load() && bareScreenshotKey);
    }

    // While a shortcut records, every key press is eaten (no shortcut fires, the game sees nothing)
    bool HotkeyDown(WPARAM vk, bool repeat) override {
        if (!g_menuAvailable.load()) return false;
        if (g_presetKeyRecording.load()) return PresetKeyDown(vk, repeat);
        if (CheatConsoleOpen()) return false; // don't steal letters from a cheat being typed
        if (vk == VK_ESCAPE && LightProbe::Aiming()) { LightProbe::CancelAim(); return true; }
        const auto ui = ApexConfig::GetUi();
        const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        if (g_recRow < 0 && Overlay::IsVisible() && g_menuFocused && !g_menuTextInput.load() && vk == ui.searchKey.vk &&
            ui.searchKey.ctrl == ctrl && ui.searchKey.shift == shift && ui.searchKey.alt == alt) {
            g_focusSearch = true;
            return true;
        }
        const ApexConfig::KeyChord screenshot = Hotkeys::Key(Hotkeys::Action::Screenshot);
        if (g_recRow < 0 && Overlay::IsVisible() && g_menuTextInput.load() && screenshot.vk == vk &&
            !screenshot.ctrl && !screenshot.shift && !screenshot.alt)
            return false; // let ImGui handle typing; its keyboard capture still keeps the key from reaching the game
        if (g_recRow < 0 && !g_menuTextInput.load() && ApexCapture::KeyDown(vk, repeat)) return true; // [capture.video] record_key
        const bool aiming = LightProbe::Aiming() && LightProbe::AimOwner() == LightProbe::AimFor::Probe;
        const bool handled = g_recRow >= 0 || Hotkeys::OnKeyDown(vk, repeat) ||
            ((!Overlay::IsVisible() || !g_menuTextInput.load()) && PresetKeyDown(vk, repeat));
        if (aiming && handled && vk == Hotkeys::Key(Hotkeys::Action::Probe).vk) g_returnFromProbe.store(true);
        return handled;
    }
};

GuiClient g_client;

} // namespace

Overlay::Client& Client() { return g_client; }

void SetStartup(Startup state, const std::string& detail) {
    {
        std::lock_guard<std::mutex> lock(g_detailLock);
        g_startupDetail = detail;
    }
    g_startup.store(state);
}

Startup GetStartup() { return g_startup.load(); }

void SetOldStandaloneNotice(const std::string& module) {
    {
        std::lock_guard<std::mutex> lock(g_detailLock);
        g_oldStandaloneModule = module.empty() ? std::string("S3SSApex.asi") : module;
    }
    g_oldStandalone.store(true);
}

} // namespace ApexGui
