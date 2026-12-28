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
#include "memory_patch.h"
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
#include "file_dialog.h"
#include "overlay.h"
#include "sun_rays.h"
#include "living_world.h"
#include "living_world_patch.h"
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
#include <set>
#include <span>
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
enum Page : int { PageOverview, PageLighting, PageWaterSnow, PageColor, PageAmbientOcclusion, PageDepthBlur, PageEdgeSmoothing, PagePerformance, PageDeveloper, PageSettings, PageReport, PageBanding, PageLotStreaming, PageProfiles, PageDisplay, PageCapture, PageShaders, PageWhatsNew, PageSkyLight, PageSunRays, PagePlants, PageStorms };
enum LightingTab : int { LightingLamps, LightingOutside, LightingInside, LightingFixes };
enum SettingsTab : int { SettingsMenu, SettingsShortcuts, SettingsProfiles, SettingsCompatibility, SettingsAbout };
int g_page = PageOverview;
unsigned g_menuFrame = 0; // frames the menu was drawn in (ImGui also counts the ones with only the FPS counter or a note)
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
    {"shadows", PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows)}, {"window-sunlight", PageSunRays, nullptr, 0},
    {"plants", PagePlants, nullptr, 0}, {"storms", PageStorms, nullptr, 0},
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
struct OwnState { // ... and what is in no preset part: the menu's own table (keys, screenshots, reports) and Display
    ApexConfig::UiSettings ui;
    Screen::Settings screen;
    OverviewRestore::Memory kept; // what the group switches put back
    static OwnState Now() { return {ApexConfig::GetUi(), Screen::Get(), OverviewRestore::Get()}; }
} g_clickOwn;
struct Toast {
    bool active = false;
    std::string text;    // as shown
    std::string logText; // English, for the log
    toml::table undo; // the state Undo restores
    std::optional<std::pair<OwnState, OwnState>> own; // before and after the change: Undo puts back what differs
    bool allUi = false; // Reset all: the menu's whole table, its preferences too
    double start = 0.0;
    std::string group;  // ApexUi::ReportChange's group: later reports of it join this toast (one Undo for all)
    double seconds = 4.0;
    bool notice = false; // it only says what was done: a check, no Undo
    bool above = false;  // a notice that came while a change's toast showed: over it, where it stays
    bool sky = false;    // an Atmosphere change: Undo goes back to skyDepth of SkyLight's history (Ctrl+Z steps through it)
    size_t skyDepth = 0;
    bool hasPreset = false; // a preset was applied: Undo also puts back which one was the last
    std::string undoPresetKey;
    unsigned undoPresetParts = 0;
};
Toast g_toast, g_notice; // the last change with its Undo; what was done that has none (it never takes the other's place)
void ForgetAppliedPreset(); // below, with the presets
constexpr double kToastSeconds = 10.0, kNoticeSeconds = 4.0;
constexpr double kGroupToastSeconds = 6.0; // a group (removals) stays longer: more to read, more to undo
constexpr double kSkyToastSeconds = 5.0;

void ShowToast(const std::string& text, toml::table undo, const std::string& logText = {}) {
    g_toast.active = true;
    g_toast.own.reset(), g_toast.allUi = false;
    g_toast.text = text;
    g_toast.logText = logText.empty() ? text : logText;
    g_toast.undo = std::move(undo);
    g_toast.start = ImGui::GetTime();
    g_toast.group.clear();
    g_toast.seconds = kToastSeconds;
    g_toast.sky = g_toast.hasPreset = false;
    if (!g_notice.above) g_notice.active = false; // (it stood there)
}

// Undo, for the menu's own table and Display. A preference set since (the language, the text size) stays
void PutBackOwn(const Toast& toast) {
    if (!toast.own) return;
    const auto& [before, after] = *toast.own;
    using Ui = ApexConfig::UiSettings;
    Ui ui = toast.allUi ? before.ui : ApexConfig::GetUi();
    bool put = toast.allUi;
    const auto back = [&](auto... field) { ((before.ui.*field == after.ui.*field ? void() : void((ui.*field = before.ui.*field, put = true))), ...); };
    back(&Ui::hotkeyPreset, &Ui::minePresetBase, &Ui::toggle, &Ui::compareKey, &Ui::refreshKey, &Ui::probeKey, &Ui::diagnosticsKey, &Ui::recorderKey, &Ui::frameCaptureKey,
         &Ui::searchKey, &Ui::peekKey, &Ui::pictureCompareKey, &Ui::looksKey, &Ui::screenshotKey,
         &Ui::screenshotFolder, &Ui::screenshotCustomFolder, &Ui::screenshotHideGameUi, &Ui::captureScreenshot, &Ui::captureVideo, &Ui::detailedLog);
    if (put) ApexConfig::SetUi(ui), Captures::SetScreenshots(ui.captureScreenshot);
    if (before.screen != after.screen) Screen::Set(before.screen);
    OverviewRestore::Set(before.kept);
}

// A toast that only says what was done: nothing to undo
void ShowNotice(const std::string& text) {
    g_notice = {};
    g_notice.active = g_notice.notice = true;
    g_notice.text = text;
    g_notice.start = ImGui::GetTime();
    g_notice.seconds = kNoticeSeconds;
    g_notice.above = g_toast.active;
}

// Opens a page (and one of its tabs)
void Go(int page, int* tabOfPage = nullptr, int tab = 0) {
    g_notice.active = false; // (they are about the page left)
    if (page != g_page || (tabOfPage && *tabOfPage != tab)) g_toast.active = false;
    g_page = page;
    if (tabOfPage) *tabOfPage = tab;
}

// ---- the keyboard's focus in the window ----
// ImGui moves through the rail, the column and the page as if they were one: Down leaves the page for whatever row is
// nearer, and Right finds nothing level with it. So an arrow stays in the area it is in and goes on to the next one from
// its edge. And once the control with the focus is gone (another page, a deleted item, an answered question) ImGui's Tab
// has nowhere to start from: the next control of its place takes the focus; on another page the first in view.
enum class Area { None, Rail, Column, Top, Page, End }; // (the bars over the page, the page, the bars and the toast at its end)
struct {
    Area arrow = Area::None;             // where this frame's arrow key moves (None: no arrow)
    bool on = false;                     // ... and over the edge: among Top, Page and End
    Area to = Area::None;                // the one to take the focus as it is drawn: its open place, or the page's control
    float railEnd = 0.0f;                // where the rail ends and the page starts (screen, last frame)
    ImVec2 pageAt;
    ImGuiWindow* page = nullptr;         // (this frame's, from SeekFocus on)
    ImRect at;                           // the focused control, as last drawn (screen)
    bool inPage = false;                 // ... in the page
    ImRect last;                         // the last one in the page, scrolled by this
    float scroll = 0.0f;
    int gone = 0;                        // frames without it
    bool cardGone = false;               // its card too
    bool top = false;                    // another page since: from its top
    int tries = 0;                       // the places looked at: under its own, over it, the page's top
} g_nav;

// The next item takes the focus. (With another control's id still there, ImGui drops the request when it draws that one
// later, from another window)
void FocusNextItem() {
    ImGui::SetKeyboardFocusHere();
    ImGui::GetCurrentContext()->NavId = 0;
}
// Before the rail's or the column's open place
void FocusIfAsked(Area area) {
    if (g_nav.to == area) g_nav.to = Area::None, FocusNextItem();
}
// Around what is drawn of an area: no stop for an arrow that moves in another one (over the edge: the page is between the
// bars over it and at its end)
void PushNavArea(Area area) { // ... ImGui::PopItemFlag
    const bool next = g_nav.on && g_nav.arrow >= Area::Top && area >= Area::Top && (g_nav.arrow == Area::Page || area == Area::Page);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, g_nav.arrow != Area::None && g_nav.arrow != area && !next);
}
// Where the page's focused control is now, or would be
ImRect FocusPlace() {
    ImRect r = g_nav.last;
    r.TranslateY(g_nav.scroll - g_nav.page->Scroll.y);
    return r;
}

// The menu's window has begun, nothing is drawn in it yet
void BeginNav() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    g_nav.arrow = Area::None;
    if (std::exchange(g_nav.cardGone, false)) g.NavId = 0; // (else ImGui goes on from the last control used outside a card)
    const bool key = g.NavWindow && g.NavWindow->RootWindowForNav == ImGui::GetCurrentWindow() && g.NavMoveScoringItems && !(g.NavMoveFlags & ImGuiNavMoveFlags_FocusApi);
    if (key && g_nav.gone && g_nav.tries < 3) g_nav.to = Area::Page; // (gone under the mouse, or a row scrolled out of sight)
    if (g_nav.to != Area::None) {
        if (key) ImGui::NavMoveRequestCancel();
    } else if (key && !(g.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing)) {
        const ImVec2 at = g_nav.at.GetCenter();
        g_nav.arrow = at.x < g_nav.railEnd ? Area::Rail : at.x < g_nav.pageAt.x ? Area::Column : g_nav.inPage ? Area::Page : at.y < g_nav.pageAt.y ? Area::Top : Area::End;
        g_nav.on = (g.NavMoveFlags & ImGuiNavMoveFlags_Forwarded) != 0;
    }
}

// In the page, before its controls
void SeekFocus() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiWindow* page = g_nav.page = ImGui::GetCurrentWindow();
    if (g_nav.to != Area::Page || (ApexUi::FocusPending() && g_nav.gone < 10)) return; // (a row to show scrolls there first)
    // as Down goes, from the page's left edge just over that height: the leftmost control of the next line; with nothing
    // there, as Up goes from under it (a control of the bars or the toast leaves the page's last one)
    const ImRect place = FocusPlace();
    if (g_nav.top || !(g_nav.inPage || (g_nav.last.GetWidth() > 0.0f && page->InnerRect.Overlaps(place)))) g_nav.tries = std::max(g_nav.tries, 2);
    const int look = g_nav.tries++;
    // (a row shown to the player: its own control)
    const float reach = ApexUi::Px(ApexUi::kSpace3), lit = ApexUi::FocusedRowTop();
    const ImVec2 from(look > 1 && lit >= 0.0f ? ApexUi::FocusedRowLeft() + reach : page->InnerRect.Min.x, look == 1 ? place.Max.y + reach : look && lit >= 0.0f ? lit : (look ? page->InnerRect.Min.y : place.Min.y) - reach);
    const ImGuiDir dir = look == 1 || look == 3 ? ImGuiDir_Up : ImGuiDir_Down; // (3: a greyed row at the end of the page: the control over it)
    ImGui::SetNavWindow(g_nav.page);
    ImGui::NavClearPreferredPosForAxis(ImGuiAxis_X);
    ImGui::NavMoveRequestSubmit(dir, dir, ImGuiNavMoveFlags_None, ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
    g.NavScoringRect = ImRect(from, from);
}

// All of the window is drawn. column: the places or the presets have theirs
void EndNav(bool column) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const Area asked = std::exchange(g_nav.to, Area::None);
    if (!g.NavWindow || g.NavWindow->RootWindowForNav != ImGui::GetCurrentWindow()) return; // (a list or a dialog has it)
    const bool nothing = ImGui::NavMoveRequestButNoResultYet();
    if (g.NavId && g.NavIdIsAlive) {
        g_nav.at = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]);
        g_nav.inPage = ImGui::IsWindowChildOf(g.NavWindow, g_nav.page, false);
        if (g_nav.inPage) g_nav.last = g_nav.at, g_nav.scroll = g_nav.page->Scroll.y;
        g_nav.gone = g_nav.tries = 0, g_nav.top = false;
        if (g_nav.arrow == Area::None || !nothing) return;
        // the arrow is at its area's edge: on to the next one
        if (const ImGuiDir dir = g.NavMoveDir; dir == ImGuiDir_Left) {
            if (g_nav.arrow != Area::Rail) g_nav.to = g_nav.arrow >= Area::Top && column ? Area::Column : Area::Rail;
        } else if (dir == ImGuiDir_Right) {
            if (g_nav.arrow < Area::Top) g_nav.to = g_nav.arrow == Area::Rail && column ? Area::Column : Area::Page, g_nav.top = true;
        } else if (g_nav.arrow >= Area::Top && !g_nav.on) ImGui::NavMoveRequestForward(dir, g.NavMoveClipDir, g.NavMoveFlags, g.NavMoveScrollFlags);
        return;
    }
    if (asked == Area::Page && nothing) { // no control there
        ImGui::NavMoveRequestCancel();
        if (g_nav.tries < (ApexUi::FocusedRowTop() >= 0.0f ? 4 : 3)) g_nav.to = Area::Page;
        else ImGui::SetNavCursorVisible(false); // (the next Tab starts at the window's first control)
        return;
    }
    g_nav.cardGone = !g.NavWindow->Active;
    if (g_nav.at.GetWidth() <= 0.0f || (g.ActiveId && !g_nav.cardGone) || g.OpenPopupStack.Size || g.NavMoveSubmitted || g.NavInitRequest || g.NavInitResult.ID || g.NavNextActivateId) return;
    g_nav.gone++;
    // (a frame's wait: who asked the question may give the focus back; a row scrolled out of sight waits for the next key)
    if (g.NavCursorVisible && g_nav.gone > 1 && g_nav.tries < 3 && (g_nav.top || !g_nav.inPage || g_nav.page->InnerRect.Overlaps(FocusPlace()))) g_nav.to = Area::Page;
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

bool Comparing(); // the Compare shortcut has the effects off (defined with ToggleCompare)
std::string CompareLine(); // and which key turns them back on

// Why a control is greyed (ApexUi::BeginGreyed, PushWhyGreyed); empty: nothing outside it greys it
const char* StartingWhy() { return Loading() ? "Available once Apex has started" : ""; }
std::string FeatureWhy(const ApexPatch* patch, const char* name) { // what keeps its switch still, else that it is off
    if (!patch || patch->IsEnabled()) return {};
    return !patch->IsCompatibleWithCurrentVersion() ? patch->UnavailableReason() : Loading() ? StartingWhy() : Comparing() ? CompareLine() : ApexUi::OffReason(name);
}
std::string SwitchWhy(const ApexPatch* patch) { return !patch || Switchable(patch) ? std::string() : Loading() ? StartingWhy() : patch->UnavailableReason(); }

void ToggleCompare();
// ApexConfig::ApplyFeatureState, plus: what the Overview's switches remembered no longer applies, and Compare ends first
// (the features it paused would come back over the new state)
void ApplyFeatureStateForgetting(const toml::table& state) {
    if (Comparing()) ToggleCompare();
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
        const std::string chip = on ? ApexUi::CostChipText(patch->GpuCostMs()) : std::string();
        ApexUi::PushWhyGreyed(FeatureWhy(patch, title));
        if (ApexUi::CardHeader(icon, title, subtitle, Description(patch), &on, Switchable(patch), extra, chip.c_str())) SetPatch(patch, on);
        ApexUi::PopWhyGreyed();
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
    const std::string chip = on ? ApexUi::CostChipText(patch->GpuCostMs()) : std::string();
    ApexUi::PushWhyGreyed(SwitchWhy(patch));
    if (ApexUi::PageHeader(title, subtitle, &on, Switchable(patch), Description(patch), nullptr, chip.c_str())) SetPatch(patch, on);
    ApexUi::PopWhyGreyed();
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
        ApexUi::BeginGreyed(!patch->IsEnabled(), FeatureWhy(patch, title));
        body(patch);
        ApexUi::EndGreyed();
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
    ApexUi::PushWhyGreyed(SwitchWhy(patch));
    if (ApexUi::NoteAction(IconId::Info, text, label, icon, Switchable(patch))) {
        SetPatch(patch, true);
        ApexUi::ReportChange(changeText); // the undo toast shows it translated, the log in English
    }
    ApexUi::PopWhyGreyed();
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

constexpr float kShoreDefault = 1.0f; // reflexoNoLago's registered default

bool ShoreOn() { return NightLighting::ShoreReflection() > 0.0f; }

void SetShore(bool on) {
    if (on) {
        NightLighting::SetShoreReflection(ApexConfig::LastShoreReflection());
    } else {
        ApexConfig::KeepShoreReflection(NightLighting::ShoreReflection());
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
// The RTX Remix bridge (a folder of the release's manual install): offered in Settings > Compatibility only, with no start note,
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
            if (ApexUi::IconTextButton("Download##Bridge", IconId::Download, "Opens the Apex Radiance releases page on GitHub",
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
        ApexUi::Gap(ApexUi::kSpace4);
        const std::string dontShow = std::string(I18n::Tr("Don't show again")) + "###DontShowS3SS"; // the id stays English
        if (ImGui::TextLink(dontShow.c_str())) DontShowRecommended();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- Overview ----

bool g_menuGameAaOn = false;

constexpr const char* kOverviewMainPatches[] = {
    kNightLighting, "AmbientOcclusion", "SceneDither", "DepthBlur", "EdgeSmoothing", Looks::kPatchName, SunShadows::kName, SkyLight::kName, SunRays::kName,
    LivingWorld::kPlantsName, LivingWorld::kStormsName,
};

constexpr const char* kOverviewPerformancePatches[] = {
    Performance::kResourceCacheName, Performance::kLookupMissesName, Performance::kFileListName,
    Performance::kRoomLightQueueName, Performance::kLotLightingName, Performance::kWallShadingName,
    Performance::kFastTextureName, Performance::kFastCacheName, Performance::kFastCasName,
    Performance::kFastMemoryName, Performance::kSceneBudgetName, Performance::kObjectIndexName,
    Performance::kMemoryGuardName, Performance::kWindowRepaintName, Performance::kUnseenDrawsName, Performance::kScriptMathName,
    Performance::kPickSkipName, Performance::kDeadlineSlicingName,
};
// All of them, with the experimental one Home's switch leaves alone: every count and the recommended setting
constexpr auto kPerformanceOptions = [] {
    std::array<const char*, std::size(kOverviewPerformancePatches) + 1> all{};
    std::copy(std::begin(kOverviewPerformancePatches), std::end(kOverviewPerformancePatches), all.begin());
    all.back() = Performance::kStringTableIndexName;
    return all;
}();
constexpr const char* kOverviewLotPatches[] = {Performance::kLotDetailRangeName, Performance::kLotVisibilityOverrideName,
                                               Performance::kMapViewStreamingBlockerName};

// "12 of 18 on": the Performance options this game version has, and how many of them are on
template <class Names> std::string GroupCountText(const Names& names) {
    int on = 0, total = 0;
    for (const char* name : names) {
        const ApexPatch* patch = Find(name);
        if (!patch || !patch->IsCompatibleWithCurrentVersion()) continue;
        ++total;
        if (patch->IsEnabled()) ++on;
    }
    return I18n::Trf("{} of {} on", on, total);
}
std::string PerformanceCountText() { return GroupCountText(kPerformanceOptions); }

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
    std::string s = ApexUi::CostChipText(patch->GpuCostMs());
    if (const char* summary = patch->OverviewSummary(); summary && *summary && std::strcmp(name, kNightLighting) != 0)
        s = std::string(I18n::Tr(summary)) + (s.empty() ? "" : " \xC2\xB7 ") + s;
    const bool blocked = g_menuGameAaOn && (!std::strcmp(name, "EdgeSmoothing") || !std::strcmp(name, "DepthBlur") || !std::strcmp(name, "AmbientOcclusion") || !std::strcmp(name, SunRays::kName));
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
APEX_PATCH_TILE(WindowSun, SunRays::kName)
APEX_PATCH_TILE(PlantsGrass, LivingWorld::kPlantsName)
APEX_PATCH_TILE(StormsTornadoes, LivingWorld::kStormsName)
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
std::string ColorDetail() { return ColorOn() ? ApexUi::CostChipText(Picture::Get().GpuMs()) : std::string(); }
bool PerfOn() { return GroupAnyOn(kOverviewPerformancePatches); }
void PerfSet(bool on) { SetGroup(kOverviewPerformancePatches, OverviewRestore::Scope::Performance, on); }
bool PerfSwitchable() { return GroupSwitchable(kOverviewPerformancePatches); }
std::string PerfDetail() { return PerformanceCountText(); }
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
    if (const std::string cost = ApexUi::CostChipText(patch->GpuCostMs()); !cost.empty()) s += " \xC2\xB7 " + cost;
    return s;
}

constexpr const char* kSkySubtitle = "Sun, sky, weather, fog and nights";
constexpr const char* kShadowsSubtitle = "How far and how soft the sun's shadows are";
constexpr const char* kWindowSunSubtitle = "The sun shines in through windows and glass doors";
constexpr const char* kPlantsSubtitle = "Real 3D plants and grass that sway in the breeze";
constexpr const char* kStormsSubtitle = "Heavy rain with wind, puddles and a rare tornado";

const OverviewTile* OverviewTiles(int& count) {
    // Each with its page's own subtitle. Display, Water & Snow and Capture have no switch (set = nullptr): Display shows its
    // window mode, and Lighting's switch covers the ponds' glow (Water Reflections keeps its own).
    static const OverviewTile kTiles[] = {
        {"Lighting", IconId::Lightbulb, "Lighting", "Warm lamp light around your lots at night", PageLighting, nullptr, 0, LightsOn, LightsSet, LightsSwitchable, LightsDetail, true},
        {"SkyLight", IconId::CloudSun, "Atmosphere", kSkySubtitle, PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub), SkyOn, SkySet, SkySwitchable, [] { return std::string(); }, true},
        {"Shadows", IconId::SunDim, "Shadows", kShadowsSubtitle, PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows), ShadowsOn, ShadowsSet, ShadowsSwitchable, ShadowsDetail, true},
        {"WindowSunlight", IconId::WindowSun, "Window Sunlight", kWindowSunSubtitle, PageSunRays, nullptr, 0, WindowSunOn, WindowSunSet, WindowSunSwitchable, WindowSunDetail, true},
        {"PlantsGrass", IconId::Sprout, "Plants & Grass", kPlantsSubtitle, PagePlants, nullptr, 0, PlantsGrassOn, PlantsGrassSet, PlantsGrassSwitchable, PlantsGrassDetail, true},
        {"StormsTornadoes", IconId::Wind, "Storms & Tornadoes", kStormsSubtitle, PageStorms, nullptr, 0, StormsTornadoesOn, StormsTornadoesSet, StormsTornadoesSwitchable, StormsTornadoesDetail, true},
        {"Color", IconId::Palette, "Color", "How the game's picture looks", PageColor, nullptr, 0, ColorOn, ColorSet, AlwaysSwitchable, ColorDetail, true},
        {"Shaders", IconId::SwatchBook, "Shaders", "ReShade looks and shaders on the game's picture", PageShaders, nullptr, 0, ShadersOn, ShadersSet, ShadersSwitchable, ShadersLookDetail, true},
        {"Occlusion", IconId::Contrast, "Ambient Occlusion", "Soft shade where things meet", PageAmbientOcclusion, nullptr, 0, OcclusionOn, OcclusionSet, OcclusionSwitchable, OcclusionDetail, true},
        {"Blur", IconId::Aperture, "Depth Blur", "Softly blurs the distant background", PageDepthBlur, nullptr, 0, BlurOn, BlurSet, BlurSwitchable, BlurDetail, true},
        {"Edges", IconId::Spline, "Edge Smoothing", "Clean edges on the world; menus stay sharp", PageEdgeSmoothing, nullptr, 0, EdgesOn, EdgesSet, EdgesSwitchable, EdgesDetail, true},
        {"Banding", IconId::Checkerboard, "Banding Fix", "Smooth light and gradients, with no color steps", PageBanding, nullptr, 0, BandingOn, BandingSet, BandingSwitchable, BandingDetail, true},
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
bool EffectOn(const OverviewTile& t) { return std::string_view(t.id) == "Performance" ? GroupAnyOn(kOverviewPerformancePatches, Performance::kMemoryGuardName) : t.isOn(); }
bool AnyOverviewEffectEnabled() {
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    for (int i = 0; i < n; i++)
        if (tiles[i].inAllEffects && EffectOn(tiles[i])) return true;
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
    g_toast.active = false; // (the button itself is the way back)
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
        if (had("#shore") && !ShoreOn()) SetShore(true); // (on by hand meanwhile: its strength stays)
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

// Before a whole setup is applied (a preset, Reset all) while Apex is off: it lands on the player's own setup, and its
// Undo goes back to that one
void WakeApex() { if (ApexTurnedOff()) SetApexOff(false); }

// The pages by what they are about, in the rail's order, each a tile: a click opens the page, its switch turns it on or off
// (Water & Snow, Display and Capture: the state alone, no switch). A tile as wide as the page switches all of them
void HomeTiles() {
    struct Group { IconId icon; const char* title; std::initializer_list<const char*> ids; };
    static const Group kGroups[] = {
        {IconId::Globe, "World", {"Lighting", "SkyLight", "Shadows", "WindowSunlight", "PlantsGrass", "StormsTornadoes", "Water"}},
        {IconId::Image, "Image", {"Color", "Shaders", "Occlusion", "Blur", "Edges", "Banding"}},
        {IconId::Gamepad2, "Game", {"Performance", "LotStreaming", "Display", "Capture"}},
    };
    const float gap = ApexUi::kSpace3 * ApexUi::Unit();
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    int on = 0, switches = 0; // (only what its switch turns off)
    for (int i = 0; i < n; i++)
        if (tiles[i].inAllEffects) { ++switches; on += EffectOn(tiles[i]) ? 1 : 0; }
    ImGui::PushID("Effects");
    const std::string why = Loading() ? StartingWhy() : ApexTurnedOff() ? ApexUi::OffReason("Apex") : Comparing() ? CompareLine() : std::string(); // (Compare holds the effects off: nothing to remember then)
    const bool locked = !why.empty();
    bool all = AnyOverviewEffectEnabled();
    if (ApexUi::FeatureTile("##All", IconId::Power, "Effects", I18n::Trf("{} of {} on", on, switches).c_str(), &all, !locked, false, ImGui::GetContentRegionAvail().x, nullptr))
        SetAllOverviewEffects(all);
    ApexUi::Tooltip(locked ? why.c_str() : "Turns the effects below on or off, except Lot Streaming; each page remembers its own options");
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ApexUi::kSpace4 * ApexUi::Unit() - ImGui::GetStyle().ItemSpacing.y);
    float w = 0.0f;
    const int columns = ApexUi::TileColumns(290.0f, 2, &w); // (narrower, a tile's words would not fit; the last of an odd group takes its whole line)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    for (const Group& group : kGroups) {
        ApexUi::GalleryHeading(group.icon, group.title);
        const auto each = [&](auto&& draw) {
            for (const char* id : group.ids)
                for (int i = 0; i < n; i++) {
                    const OverviewTile& t = tiles[i];
                    if (std::strcmp(t.id, id) != 0) continue;
                    const bool value = t.isOn();
                    std::string detail = value || !t.set ? t.detail() : std::string();
                    if (detail.empty()) detail = I18n::Tr(t.phrase); // nothing measured or the page is off: what the page does
                    draw(t, value, detail);
                }
        };
        bool tall = false; // (one that takes two lines makes its whole group taller: they stay level)
        each([&](const OverviewTile& t, bool, const std::string& detail) { tall = tall || ApexUi::FeatureTileWraps(detail.c_str(), t.set != nullptr, w); });
        int k = 0;
        each([&](const OverviewTile& t, bool value, const std::string& detail) {
            if (k++ % columns) ImGui::SameLine(0.0f, gap);
            const bool waits = value && t.set && detail == I18n::Tr("Waiting for game settings");
            bool opened = false;
            ApexUi::PushWhyGreyed(locked ? why.c_str() : t.switchable() ? "" : "Not available on this game version");
            if (ApexUi::FeatureTile(t.id, t.icon, t.name, detail.c_str(), t.set ? &value : nullptr, t.switchable() && !locked, waits, k % columns && k != static_cast<int>(group.ids.size()) ? w : ImGui::GetContentRegionAvail().x, &opened, tall)) t.set(value);
            ApexUi::PopWhyGreyed();
            if (opened) Go(t.page, t.tab, t.tabIndex);
        });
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
        // side by side where the line of figures under each fits
        const float gap = 28.0f * u;
        float figures = 0.0f;
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        for (const std::string& line : {I18n::Trf("1% low {} fps \xC2\xB7 varies {} ms \xC2\xB7 hitches in 4 min: {}", "188", "88.8", "88"),
                                        I18n::Trf("Largest free block {} GB \xC2\xB7 peak {} GB", "0.88", "0.88")})
            figures = std::max(figures, ImGui::CalcTextSize(line.c_str()).x);
        ImGui::PopFont();
        const bool two = ImGui::GetContentRegionAvail().x >= std::max(460.0f * u, 2.0f * figures + gap);
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(gap * 0.5f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, Col(VioletTheme::kCardBorder));
        if (ImGui::BeginTable("##Halves", two ? 2 : 1, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX | (two ? ImGuiTableFlags_BordersInnerV : 0))) {
            ImGui::TableNextColumn();
            if (Screen::RenderFpsTile(two)) Go(PageDisplay); // the limit and the window mode live there
            if (!two) { // stacked: a hairline between the two, like the vertical one side by side
                ApexUi::Gap(ApexUi::kSpace4);
                ImGui::PushStyleColor(ImGuiCol_Separator, Col(VioletTheme::kCardBorder));
                ImGui::Separator();
                ImGui::PopStyleColor();
                ApexUi::Gap(ApexUi::kSpace4);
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
    const char* power = off ? "Turn Apex on###Power" : "Turn off Apex###Power"; // (one button: it keeps the keyboard)
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary); // (as every page's title line)
    const float wRefresh = ApexUi::ButtonWidth("Refresh lights", true), wPower = ApexUi::ButtonWidth(power, true);
    const float total = wRefresh + gap + wPower, avail = ImGui::GetContentRegionAvail().x;
    const float titleW = ImGui::CalcTextSize(I18n::Tr("How the game is running and what is in use")).x + (ApexUi::kPageMark + ApexUi::kSpace4) * u; // (after the page's icon)
    const float afterTitle = ImGui::GetCursorPosY();
    const bool beside = titleW + total <= avail, stacked = total > avail; // (a long language in a narrow window: one under the other, both whole)
    if (beside) // beside the title, centred on the title and its subtitle
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + avail - total, titleTop + std::max(0.0f, (titleBottom - titleTop - ImGui::GetFrameHeight()) * 0.5f)));
    const ApexPatch* lighting = Find(kNightLighting);
    ApexUi::BeginGreyed(Loading() || off || !LightsOn(), Loading() ? StartingWhy() : off ? ApexUi::OffReason("Apex") : FeatureWhy(lighting, "Lighting"));
    if (ApexUi::IconTextButton("Refresh lights", IconId::RefreshCw, "Recalculates the lighting of the lots around you")) NightLighting::RefreshAll(); // (one name for this action everywhere)
    ApexUi::EndGreyed();
    if (stacked) ApexUi::Gap(ApexUi::kSpace2);
    else ImGui::SameLine(0.0f, gap);
    ApexUi::BeginGreyed(Loading() || Comparing(), Loading() ? StartingWhy() : CompareLine());
    if (ApexUi::IconTextButton(power, IconId::Power, off ? "Turns back on everything Turn off Apex turned off" : "Turns off every Apex feature, Room to save and Display; your settings are kept",
                               off ? ButtonKind::Primary : ButtonKind::Secondary))
        SetApexOff(!off);
    ApexUi::EndGreyed();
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
        constexpr const char* kHandled = "Already handled by Sims3SettingsSetter (its Split-Level Lighting Fix is on)";
        bool on = true;
        ApexUi::BeginGreyed(true, kHandled);
        ApexUi::SwitchRow(kLabel, &on, kText);
        ApexUi::EndGreyed();
        ApexUi::IconNote(IconId::Info, kHandled);
    } else {
        bool on = patch->IsEnabled();
        ApexUi::BeginGreyed(!Switchable(patch), SwitchWhy(patch));
        if (ApexUi::SwitchRow(kLabel, &on, kText, patch->IsEnabledByDefault())) {
            SetPatch(patch, on);
            NightLighting::RefreshSoon(); // the ground light is baked again with it (any lighting setting refreshes the lighting)
        }
        ApexUi::EndGreyed();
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
    if (ApexUi::FilterActive()) FeatureCardWith(kNightLighting, IconId::Lightbulb, "Lighting", "Lamps light your neighborhood at night", [](ApexPatch*) {}, false);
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
    const std::string chip = on ? ApexUi::CostChipText(ntr->GpuCostMs()) : std::string();
    ApexUi::PushWhyGreyed(SwitchWhy(ntr));
    if (ntr && ApexUi::PageHeader("Lighting", "Warm lamp light around your lots at night", &on, Switchable(ntr), Description(ntr), nullptr, chip.c_str()))
        SetPatch(ntr, on);
    ApexUi::PopWhyGreyed();
    if (!ntr) ApexUi::PageTitle("Lighting", "Warm lamp light around your lots at night");
    if (ntr) StateNotes(ntr);
    static const char* const kTabs[] = {"Lamps & balance", "Outside", "Inside & floors", "Game fixes"};
    if (!g_placesShown) ApexUi::TabBar("##LightingTabs", &g_lightingTab, kTabs, IM_COUNTOF(kTabs));
    ApexUi::BeginGreyed(ntr && !ntr->IsEnabled(), FeatureWhy(ntr, "Lighting"));
    switch (g_lightingTab) {
    case LightingOutside: OutsideTabContent(); break;
    case LightingInside: InsideTabContent(); break;
    case LightingFixes: FixesTabContent(); break;
    default: LampsTabContent(); break;
    }
    ApexUi::EndGreyed();
    // The Sims cards work while Night Lights is off (Sim shader fixes): never greyed with the tabs
    if (g_lightingTab == LightingLamps) {
        NightLighting::DrawSimLightingCard();
        ApexUi::BeginGreyed(ntr && !ntr->IsEnabled(), FeatureWhy(ntr, "Lighting"));
        NightLighting::DrawRefreshCard();
        ApexUi::EndGreyed();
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
        if (needLights) TurnOnNote("Needs Lighting", ntr, "Turn on Lighting", IconId::Lightbulb, "Lighting turned on");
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
                ApexConfig::KeepShoreReflection(v);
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
        else TurnOnNote("Lamp glow, Water reflections and Snow need Lighting", ntr, "Turn on Lighting", IconId::Lightbulb, "Lighting turned on");
        ApexUi::Gap(ApexUi::kSpace4);
    }
    ApexUi::BeginGreyed(!lightsOn, FeatureWhy(ntr, "Lighting"));
    NightLighting::DrawWaterCard();
    WaterReflectionsCard(true);
    NightLighting::DrawSnowCard(); // (cards keep their own distance: no extra gap before this one)
    ApexUi::EndGreyed();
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
    {SkyPage::Overall, IconId::WandSparkles, "Overall look", "Brightness, color and glow of all light",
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
    {SkyPage::Water, IconId::Droplet, "Water", "Color and waves of the sea and lakes",
     "The sea, lakes and ponds; their color shows by day, their waves all the time", SkyPage::Hub, SkyWaterContent},
    {SkyPage::Night, IconId::Moon, "Night", "How dark it gets, moon and stars", "How dark nights get, the moon and the stars; you see them from dusk to dawn",
     SkyPage::Hub, SkyNightContent},
    {SkyPage::Lamps, IconId::LampCeiling, "Lamps", "Street lamps and lamps on lots",
     "Lot lamps and street lamps; you see them most after dark", SkyPage::Hub, SkyLight::DrawLampsPage},
    {SkyPage::Shadows, IconId::SunDim, "Shadows", "Reach, length, softness and darkness", "The sun's and moon's shadows; they are the same in every style",
     SkyPage::Hub, ShadowsContent},
    // (its parent is the page that opened it: SkyParent)
    {SkyPage::Hours, IconId::Clock, "Hour & weather studio", "Change any color at any hour", "Pick a part, then double-click the graph to add a point", SkyPage::Hub,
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
        ApexUi::CardStatusHeader(IconId::CloudMoon, "Moonlight and night color",
                                 I18n::Tr(lit ? "The same in every style" : "Lighting \xC2\xB7 off"), VioletTheme::kTextMuted, false,
                                 nullptr, nullptr, IconId::None, ApexUi::ButtonKind::Secondary, false);
        if (!ApexUi::FilterActive()) ApexUi::CardDivider();
        if (!on) {
            if (!ntr->IsCompatibleWithCurrentVersion()) NotAvailableNote(ntr);
            else TurnOnNote("Moonlight and Night color need Lighting", ntr, "Turn on", IconId::Power, "Lighting turned on");
        }
        ApexUi::BeginGreyed(!on, FeatureWhy(ntr, "Lighting"));
        NightLighting::DrawMoonRows([] {
            Go(PageLighting, &g_lightingTab, LightingInside);
            ApexUi::FocusRow("Follow Night color");
        });
        ApexUi::EndGreyed();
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
    SkyLight::DrawNightPage(ApexUi::FilterActive() ? std::string() : FeatureWhy(p, "Atmosphere"), SkyMoonCard, SkyOffNote);
}

// One part's page (also its search results): greyed while the page is off, but Night's Night Lights rows and Shadows
// (their own switches)
void SkyPartContent(int page) {
    ApexPatch* p = Find(SkyLight::kName);
    const SkyPart* part = FindSkyPart(page);
    if (!p || !part) return;
    if (part->page == SkyPage::Shadows) {
        part->draw();
        return;
    }
    // every slider's style value as a quiet tick, snapped to, and the changed rows' "↺ Style"
    const ApexUi::MarkDefaultsScope ticks;
    ApexUi::BeginGreyed(!p->IsEnabled() && !ApexUi::FilterActive() && part->page != SkyPage::Night, FeatureWhy(p, "Atmosphere"));
    part->draw();
    ApexUi::EndGreyed();
}

// Up to three row names, translated and joined in sentence case ("Reach, shadow length"): a hub row's "Changed · <what>"
std::string SkyChangedList(const std::vector<const char*>& rows) {
    std::string s;
    for (size_t i = 0; i < rows.size() && i < 3; i++) s += i ? ", " + SkyLight::LowerInList(I18n::Tr(rows[i])) : std::string(I18n::Tr(rows[i]));
    return s;
}
// Sun Shadows' rows, the most seen first; group: the card they are in (SunShadows::DrawGroup)
struct CardRow { const char* key; const char* label; int group; };
constexpr CardRow kShadowRows[] = {
    {"reach", "Reach", 0}, {"shadowLength", "Shadow length", 1}, {"mapSize", "Detail", 0}, {"softness", "Softness", 0}, {"darkness", "Shadow darkness", 1},
    {"nightDarkness", "Moon shadow darkness", 1}, {"hairShadows", "Hair shadows", 2}, {"followMoon", "Follow the moon", 1},
    {"mapViewTrees", "Tree shadows in map view", 2}, {"treeCasters", "Tree shadows on plants", 2}, {"bushCasters", "Bush shadows", 2},
    {"treeReceive", "Shadows on trees", 2}};
// Those changed from their defaults, translated ("Reach, Shadow length"; "" when none); group: only that card's, -1 every row
std::string RowChanges(const char* patchName, std::span<const CardRow> all, int group) {
    const ApexPatch* p = Find(patchName);
    if (!p) return {};
    toml::table now, def;
    p->SaveToToml(now);
    p->DefaultsToToml(def);
    std::vector<const char*> rows;
    for (const CardRow& row : all)
        if ((group < 0 || row.group == group) && now[row.key] != def[row.key]) rows.push_back(row.label);
    return SkyChangedList(rows);
}
std::string ShadowsChanges(int group = -1) { return RowChanges(SunShadows::kName, kShadowRows, group); }
// Its cards, one for each group of rows: the header's status says what changed from the defaults ("Changed · …", in the accent), else nothing
struct RowCard { const char* id; IconId icon; const char* title; };
void RowCards(const char* patchName, std::span<const RowCard> cards, std::span<const CardRow> rows, bool on, void (*draw)(int)) {
    for (int i = 0; i < static_cast<int>(cards.size()); i++) {
        if (ApexUi::BeginCard(cards[i].id)) {
            const std::string c = on ? RowChanges(patchName, rows, i) : std::string();
            ApexUi::CardStatusHeader(cards[i].icon, cards[i].title, c.empty() ? "" : I18n::Trf("Changed \xC2\xB7 {}", c).c_str(), VioletTheme::kAccentText, false,
                                     nullptr, nullptr, IconId::None, ApexUi::ButtonKind::Secondary, false);
            if (!ApexUi::FilterActive()) ApexUi::CardDivider();
            draw(i);
        }
        ApexUi::EndCard();
    }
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

// The style's pages, where no places column lists them (their line reads "Changed · <what>" while that page has changes;
// greyed while Atmosphere is off, still to open), and Color while it changes the look
void SkyHubParts(bool off) {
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

// The hub: the style in use, its pages (a narrow window), then every style to choose from
void SkyHubContent() {
    ApexPatch* p = Find(SkyLight::kName);
    if (!p) return;
    // (the search results have no page header: there the Atmosphere switch is its own row, first)
    if (ApexUi::FilterActive()) FeatureCardWith(SkyLight::kName, IconId::CloudSun, "Atmosphere", kSkySubtitle, [](ApexPatch*) {}, false);
    const bool off = !p->IsEnabled() && !ApexUi::FilterActive();
    const std::string why = FeatureWhy(p, "Atmosphere");
    ApexUi::BeginGreyed(off, why);
    SkyLight::DrawStyleCard();
    ApexUi::EndGreyed();
    if (!ApexUi::FilterActive() && !g_placesShown) SkyHubParts(off); // (else the places column lists its pages, a dot on the changed ones)
    ApexUi::BeginGreyed(off, why);
    SkyLight::DrawStyleGallery();
    ApexUi::EndGreyed();
    SkyLight::DrawStyleDialogs();
}

// World > Shadows: the switch and Put back in the page's header, then its cards
void ShadowsPage() {
    ApexPatch* sun = Find(SunShadows::kName);
    if (!sun) {
        ApexUi::PageTitle("Shadows", kShadowsSubtitle);
        return;
    }
    bool on = sun->IsEnabled(), menu = false;
    ApexUi::HeaderExtra extra;
    extra.iconOff = extra.iconOn = IconId::Ellipsis;
    extra.value = &menu;
    extra.tooltip = "More options";
    ApexUi::PushWhyGreyed(SwitchWhy(sun));
    if (ApexUi::PageHeader("Shadows", kShadowsSubtitle, &on, Switchable(sun), Description(sun), &extra, on ? ApexUi::CostChipText(sun->GpuCostMs()).c_str() : nullptr, "Off \xC2\xB7 the game's own shadows")) SetPatch(sun, on);
    ApexUi::PopWhyGreyed();
    if (extra.clicked) ImGui::OpenPopup("ShadowsMenu");
    {
        const ApexUi::ControlSizeScope compact(ApexUi::ControlSize::Compact);
        if (ApexUi::BeginActionMenu("ShadowsMenu", I18n::Tr("Shadows"))) {
            const bool changed = !ShadowsChanges(-1).empty();
            if (ApexUi::ActionMenuItem(I18n::Trf("Put back {}", I18n::Tr("Shadows")).c_str(), IconId::Undo2, changed, FeatureWhy(sun, "Shadows"))) {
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
    static int shown = -1;
    static unsigned lastFrame = 0;
    static float scroll[kCount] = {};
    static ImGuiID openedFrom[kCount] = {}; // the row (and its window) each page was opened from
    static ImGuiWindow* openedIn[kCount] = {};
    bool focusBack = false;
    if (g_menuFrame - lastFrame > 1) shown = -1; // another page drew the shared scroll last frame
    lastFrame = g_menuFrame;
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
            const std::string chip = on ? ApexUi::CostChipText(p->GpuCostMs()) : std::string();
            extra.titleBadge = "Beta";
            ApexUi::PushWhyGreyed(FeatureWhy(p, "Atmosphere"));
            if (ApexUi::PageHeader("Atmosphere", kSkySubtitle, &on, Switchable(p), Description(p), &extra, chip.c_str(), "Off \xC2\xB7 your changes are kept")) SetPatch(p, on);
            ApexUi::PopWhyGreyed();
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
    ApexUi::PushWhyGreyed(FeatureWhy(p, "Atmosphere"));
    const int level = ApexUi::BreadcrumbHeader(parents, g_placesShown ? 0 : count, title.c_str(), I18n::Tr(part.sentence), p ? &extra : nullptr);
    ApexUi::PopWhyGreyed();
    if (p) SkyLight::HoldGameSky(extra.held);
    if (extra.clicked) {
        if (part.page == SkyPage::Hours) SkyLight::OpenHoursMenu();
        else ImGui::OpenPopup("SkyPageMenu");
    }
    {
        const bool changed = p && SkyLight::PageChanged(part.page);
        const ApexUi::ControlSizeScope compact(ApexUi::ControlSize::Compact);
        if (ApexUi::BeginActionMenu("SkyPageMenu", title.c_str())) {
            const std::string putBack = I18n::Trf("Put back {}", I18n::Tr(part.name));
            if (ApexUi::ActionMenuItem(putBack.c_str(), IconId::Undo2, changed, FeatureWhy(p, "Atmosphere"))) {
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
    const std::string chip = p.enabled ? ApexUi::CostChipText(Picture::Get().GpuMs()) : std::string();
    ApexUi::PushWhyGreyed(p.enabled ? std::string() : ApexUi::OffReason("Color"));
    const bool switched = ApexUi::PageHeader("Color", "How the game's picture looks", &on, true, kPictureDescription, &extra, chip.c_str());
    ApexUi::PopWhyGreyed();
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
    const float w = ImGui::GetContentRegionAvail().x, textW = ApexUi::EvenWrap(caption, std::max(w - 2.0f * pad, 1.0f));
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
    const std::string badge = active ? std::string(I18n::Tr(pill)) + " \xC2\xB7 " + I18n::Trf("{} MB", SceneTarget::VideoMemoryMB()) : std::string(pill);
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
    FeatureBodyWith("SceneDither", IconId::Checkerboard, "Banding Fix", "Smooth light and gradients, with no color steps", [](ApexPatch* p) {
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

const char* const kColorGroupNames[]={"Basic","Tones","Tint and mixer","Detail","Filters"};
const char* const kColorGroupDescriptions[]={"Brightness, contrast, saturation, temperature and sharpness",
    "Midtones, shadows, highlights and blacks","Tint, vibrance, film tones and color mixer",
    "Clarity and darker corners","Film looks, light, camera and retro effects"};
const IconId kColorGroupIcons[]={IconId::SlidersHorizontal,IconId::Equalizer,IconId::Palette,IconId::Gem,IconId::Library};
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
        ApexUi::PushWhyGreyed(p.enabled?std::string():ApexUi::OffReason("Color"));
        for(int tab=0;tab<Picture::TabOverview;++tab) {
            bool on=p.enabled && p.Group(tab),clicked=false;
            if(ApexUi::OverviewRow(kColorGroupNames[tab],kColorGroupIcons[tab],kColorGroupNames[tab],kColorGroupDescriptions[tab],
                nullptr,&on,p.enabled,nullptr,&clicked)) {p.Group(tab)=on;changed=true;}
            if(clicked) g_colorTab=tab;
        }
        bool on=p.enabled && p.lut,clicked=false;
        if(ApexUi::OverviewRow("LUTs",IconId::Droplet,"LUTs","Applies a color treatment defined in a file",nullptr,&on,p.enabled,nullptr,&clicked)) {p.lut=on;changed=true;}
        ApexUi::PopWhyGreyed();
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
    if (ApexUi::BeginControlRow("A LUT is on too", "Both change color, so the picture may look too strong", ApexUi::ButtonWidth(off, true))) {
        if (ApexUi::IconTextButton(off, IconId::Power)) {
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
    ApexUi::BeginGreyed(!patch->IsEnabled() && !search, FeatureWhy(patch, "Shaders"));
    ImGui::PushID(Looks::kPatchName);
    if (ApexUi::BeginCard("##Card")) {
        bool on = patch->IsEnabled();
        const std::string name = Looks::LookName();
        const std::string status = Looks::StatusLine(nullptr); // (the cost is on the page header)
        if (search) {
            ApexUi::PushWhyGreyed(SwitchWhy(patch));
            if (ApexUi::CardHeader(IconId::WandSparkles, "Shaders", "ReShade looks and shaders on the game's picture", Description(patch), &on, Switchable(patch)))
                SetPatch(patch, on);
            ApexUi::PopWhyGreyed();
        } else {
            ApexUi::CardHeader(IconId::WandSparkles, name.empty() ? "ReShade look" : name.c_str(), status.c_str(), Description(patch), nullptr, true);
            ApexUi::SetRowCard(I18n::Tr("Shaders"));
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
    ApexUi::EndGreyed();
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
        const std::string chip = on ? ApexUi::CostChipText(patch->GpuCostMs()) : std::string();
        ApexUi::HeaderExtra extra;
        extra.holdIcon = IconId::Eye;
        extra.holdTooltip = "Hold to see the game without the look";
        extra.enabled = on;
        ApexUi::PushWhyGreyed(FeatureWhy(patch, "Shaders"));
        if (ApexUi::PageHeader("Shaders", "ReShade looks and shaders on the game's picture", &on, Switchable(patch), Description(patch), &extra, chip.c_str()))
            SetPatch(patch, on);
        ApexUi::PopWhyGreyed();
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
    ApexUi::Gap(ApexUi::kSpace4);
}

// ---- Atmosphere > Shadows ----

// Three cards, as the other Atmosphere pages: Sun shadows with its switch in the header (Reach, Detail, Softness), then
// Sun and moon, and Trees, plants and hair (RowCards). While off every row stays readable, greyed.
void ShadowsContent() {
    SunShadows::SetMoonlightLink(ShowMoonlight);
    ApexPatch* patch = Find(SunShadows::kName);
    if (!patch) return;
    const ApexUi::MarkDefaultsScope ticks("Default");
    const bool on = patch->IsEnabled();
    // (the search results have no page header: there the switch is its own row, first)
    if (ApexUi::FilterActive()) FeatureCardWith(SunShadows::kName, IconId::SunDim, "Shadows", kShadowsSubtitle, [](ApexPatch*) {}, false);
    ApexUi::BeginGreyed(!on && !ApexUi::FilterActive(), FeatureWhy(patch, "Shadows"));
    static constexpr RowCard kCards[] = {{"##ShadowsReach", IconId::Ruler, "Reach and sharpness"},
        {"##ShadowsSunMoon", IconId::Sun, "Sun and moon"}, {"##ShadowsPlants", IconId::Trees, "Trees, plants and hair"}};
    RowCards(SunShadows::kName, kCards, kShadowRows, on, SunShadows::DrawGroup);
    ApexUi::EndGreyed();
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

// ---- World > Window Sunlight ----

// Why nothing shows while it is on: the first cause only, with its fix where there is one
void WindowSunlightNote() {
    const ApexPatch* patch = Find(SunRays::kName);
    if (!patch || !patch->IsEnabled() || ApexUi::FilterActive()) return;
    ApexPatch* ntr = Find(kNightLighting);
    if (g_menuGameAaOn) {
        GameEdgeSmoothingNote("Window Sunlight");
        return;
    }
    // The openings come from the shadow walls Instant (GPU) keeps
    const std::string unavailable = NightLighting::InstantUnavailable(), inactive = NightLighting::InstantInactive();
    if (!ntr || !ntr->IsCompatibleWithCurrentVersion()) NotAvailableNote(ntr);
    else if (!ntr->IsEnabled()) TurnOnNote("Needs Lighting", ntr, "Turn on Lighting", IconId::Lightbulb, "Lighting turned on");
    else if (!unavailable.empty()) ApexUi::IconNote(IconId::TriangleAlert, unavailable.c_str(), VioletTheme::kWarning);
    else if (NightLighting::LampMode() != 1) {
        ApexUi::PushWhyGreyed(StartingWhy());
        if (ApexUi::NoteAction(IconId::Info, "Needs Lamp updates: Instant (GPU)", "Use Instant (GPU)", IconId::Zap, !Loading())) {
            NightLighting::SetLampMode(1);
            ApexUi::ReportChange(I18n::Trf("{} changed", I18n::Tr("Lamp updates")).c_str());
        }
        ApexUi::PopWhyGreyed();
    } else if (!inactive.empty()) ApexUi::IconNote(IconId::TriangleAlert, inactive.c_str(), VioletTheme::kWarning);
    else if (const std::string depth = DepthShare::Status(); !DepthShare::Texture() && depth.starts_with("ERROR: ")) ApexUi::IconNote(IconId::TriangleAlert, depth.c_str() + 7, VioletTheme::kError); // (as Ambient Occlusion shows it)
    else switch (SunRays::Now()) {
        case SunRays::State::Failed: ApexUi::IconNote(IconId::TriangleAlert, "Your graphics card could not draw the sunlight", VioletTheme::kWarning); break;
        case SunRays::State::NoWindows: ApexUi::IconNote(IconId::Info, "This lot has no windows or glass doors"); break;
        case SunRays::State::Night: ApexUi::IconNote(IconId::Info, "It is night in your game: sunlight comes back at dawn"); break;
        default: return;
        }
    ApexUi::Gap(ApexUi::kSpace4);
}

// Its rows, the most seen first; group: the card they are in (SunRays::DrawGroup)
constexpr CardRow kWindowSunRows[] = {
    {"intensity", "Sunlight brightness", 0}, {"patchLength", "Sunlight length", 0}, {"softEdge", "Sunlight softness", 0}, {"reach", "Sunlight reach", 0},
    {"windowGlow", "Game's window light", 0}, {"blockByWalls", "Walls block the sun", 0}, {"moonlight", "Moonlight through windows", 1},
    {"lampsOutside", "Lamp light outside", 1}, {"lightShafts", "Light shafts", 2}, {"softGlow", "Soft glow", 2}, {"dustAmount", "Dust amount", 2},
    {"dustSpeed", "Dust speed", 2}, {"dustFineness", "Dust fineness", 2}, {"swayAmount", "Sway amount", 2}, {"swaySpeed", "Sway speed", 2},
    {"glowSoftness", "Glow width", 2}, {"glowStretch", "Glow stretch", 2}, {"glowWarmth", "Glow warmth", 2}};

// Three cards, as Shadows: By day, At night, and Light shafts and glow (the sun's and the moon's), each slider with its default as a quiet tick
void WindowSunlightContent() {
    WindowSunlightNote();
    ApexPatch* patch = Find(SunRays::kName);
    if (!patch) return;
    const ApexUi::MarkDefaultsScope ticks("Default");
    // (the search results have no page header: there the switch is its own row, first)
    if (ApexUi::FilterActive()) FeatureCardWith(SunRays::kName, IconId::WindowSun, "Window Sunlight", kWindowSunSubtitle, [](ApexPatch*) {}, false);
    const bool on = patch->IsEnabled();
    ApexUi::BeginGreyed(!on && !ApexUi::FilterActive(), FeatureWhy(patch, "Window Sunlight"));
    static constexpr RowCard kCards[] = {{"##SunlightDay", IconId::Sun, "By day"}, {"##SunlightNight", IconId::MoonStar, "At night"},
                                         {"##SunlightAir", IconId::Sparkles, "Light shafts and glow"}};
    RowCards(SunRays::kName, kCards, kWindowSunRows, on, SunRays::DrawGroup);
    ApexUi::EndGreyed();
}

void WindowSunlightPage() {
    FeaturePageHeader(SunRays::kName, "Window Sunlight", kWindowSunSubtitle);
    WindowSunlightContent();
}

// ---- World > Plants & Grass ----

constexpr CardRow kPlantRows[] = {
    {"models", "3D plants", 0}, {"detail", "Plant detail", 0}, {"breeze", "Breeze", 0}, {"fullDetailDistance", "Full detail distance", 0}, {"leafLayers", "Leaf layers", 0},
    {"grass", "3D grass", 1}, {"grassHeight", "Grass height", 1}, {"grassDensity", "Grass density", 1}, {"grassShade", "Shade in the grass", 1},
    {"wornPaths", "Worn paths", 1}, {"pathTime", "Path recovery time", 1}};

// The cards of a feature with several, each drawn by group: greyed with it, its switch a row of its own in the search
void GroupCards(const char* name, IconId icon, const char* title, const char* subtitle, std::span<const RowCard> cards, std::span<const CardRow> rows, void (*draw)(int)) {
    ApexPatch* patch = Find(name);
    if (!patch) return;
    const ApexUi::MarkDefaultsScope ticks("Default");
    if (ApexUi::FilterActive()) FeatureCardWith(name, icon, title, subtitle, [](ApexPatch*) {}, false);
    const bool on = patch->IsEnabled();
    ApexUi::BeginGreyed(!on && !ApexUi::FilterActive(), FeatureWhy(patch, title));
    RowCards(name, cards, rows, on, draw);
    ApexUi::EndGreyed();
}

void PlantsContent() {
    static constexpr RowCard kCards[] = {{"##Plants", IconId::Trees, "Trees, bushes and flowers"}, {"##Grass", IconId::LandPlot, "Lawns"}};
    GroupCards(LivingWorld::kPlantsName, IconId::Sprout, "Plants & Grass", kPlantsSubtitle, kCards, kPlantRows,
               [](int group) { LivingWorld::DrawPlantsGroup(Find(LivingWorld::kPlantsName), group); });
}

void PlantsPage() {
    FeaturePageHeader(LivingWorld::kPlantsName, "Plants & Grass", kPlantsSubtitle);
    PlantsContent();
}

// ---- World > Storms & Tornadoes ----

// Why nothing shows while it is on: the first cause only, with its fix where there is one
void StormsNote() {
    const ApexPatch* patch = Find(LivingWorld::kStormsName);
    ApexPatch* plants = Find(LivingWorld::kPlantsName);
    if (!patch || !plants || !patch->IsEnabled() || ApexUi::FilterActive()) return;
    if (!SkyLight::SeasonsInstalled()) ApexUi::IconNote(IconId::Info, "Needs the Seasons expansion: storms come with its heavy rain");
    else if (!plants->IsEnabled()) TurnOnNote("Needs Plants & Grass", plants, "Turn on Plants & Grass", IconId::Sprout, "Plants & Grass turned on");
    else if (!LivingWorld::Plants().grass) ApexUi::IconNote(IconId::Info, "Rain puddles, branches and debris need 3D grass, on Plants & Grass");
    else return;
    ApexUi::Gap(ApexUi::kSpace4);
}

constexpr CardRow kStormRows[] = {
    {"stormWind", "Storm wind", 0}, {"puddles", "Real puddles", 0}, {"flyingLeaves", "Flying leaves", 0}, {"brokenBranches", "Broken branches", 0},
    {"volume", "Storm volume", 0}, {"branchMinutes", "Branches stay", 0}, {"tornadoes", "Tornadoes", 1}, {"tornadoChance", "Chance of a tornado", 1},
    {"tornadoWind", "Tornado wind", 1}, {"tornadoSize", "Tornado size", 1}, {"tornadoSpeed", "Tornado speed", 1}, {"flyingDebris", "Flying debris", 1},
    {"sirenSeconds", "Siren before it lands", 1}, {"daysBetween", "Days between tornadoes", 1}, {"fallingTrees", "Falling trees", 2},
    {"houseDamage", "Damaged houses", 2}, {"litter", "Debris on the ground", 2}, {"simsReact", "Sims react to tornadoes", 3},
    {"lightningFlicker", "Lightning flickers the lights", 3}, {"powerCut", "Tornadoes cut the power", 3}, {"crewCost", "Cleanup crew price", 3},
    {"clearRain", "Clear air in rain", 3}, {"cameraShake", "Camera shake", 3}};

void StormsContent() {
    StormsNote();
    static constexpr RowCard kCards[] = {{"##Storms", IconId::CloudRain, "In a storm"}, {"##Tornado", IconId::TriangleAlert, "Tornado"},
                                         {"##Damage", IconId::HousePlot, "Damage"}, {"##Script", IconId::Users, "Your Sims"}};
    GroupCards(LivingWorld::kStormsName, IconId::Wind, "Storms & Tornadoes", kStormsSubtitle, kCards, kStormRows,
               [](int group) { LivingWorld::DrawStormsGroup(Find(LivingWorld::kStormsName), group); });
}

void StormsPage() {
    FeaturePageHeader(LivingWorld::kStormsName, "Storms & Tornadoes", kStormsSubtitle);
    StormsContent();
}

// ---- System > Display ----

bool GameAaBlocksEffects() {
    if (!g_menuGameAaOn) return false;
    const auto active = [](const char* name) { auto* p = Find(name); return p && p->IsEnabled(); };
    return active("EdgeSmoothing") || active("DepthBlur") || active("AmbientOcclusion") || active(SunRays::kName) ||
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
    ApexUi::BeginGreyed(!Switchable(patch), SwitchWhy(patch));
    if (experimental) ApexUi::SetNextRowBadge("Experimental", "Still being tested: if anything looks wrong or the game crashes, turn it off");
    if (ApexUi::SwitchRow(label, &on, text, patch->IsEnabledByDefault())) SetPatch(patch, on);
    ApexUi::EndGreyed();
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
        ApexUi::BeginGreyed(!unavailable.empty() && mode != kInstant, unavailable);
        if (ApexUi::SegmentedRow("Lamp updates", description, "LampLightingMode", &mode, kModes, 2, nullptr, nullptr, kInstant) &&
            (mode != kInstant || unavailable.empty()))
            NightLighting::SetLampMode(mode);
        ApexUi::EndGreyed();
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
            ApexUi::SliderOptions o;
            o.format = "%.0f";
            o.unit = "{} ms";
            o.tooltip = "Time the current lot gets each frame while the camera moves; 15 ms is the game's";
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
            if (ApexUi::SwitchRow("Use several cores", &cores, "Large textures are shared out over several processor cores, with the same result", true))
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
        FeatureSwitchRow(Performance::kUnseenDrawsName, "Skip what's out of view", "Leaves out shadows and water reflections you can't see; nothing on screen changes");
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
    for (const char* name : kPerformanceOptions)
        if (const ApexPatch* p = Find(name); p && Switchable(p)) ++all, differ += p->IsEnabled() != p->IsEnabledByDefault() ? 1 : 0;
    ImGui::PushID("Recommended");
    if (ApexUi::BeginCard("##Card")) {
        bool used = false;
        const std::string text = !differ ? std::string(I18n::Tr("All options are on the recommended setting"))
                                         : differ == 1 ? I18n::Trf("1 of {} options is not as recommended", all) : I18n::Trf("{} of {} options are not as recommended", differ, all);
        ApexUi::PushWhyGreyed(StartingWhy());
        if (ApexUi::CardStatusHeader(differ ? IconId::SlidersHorizontal : IconId::CircleCheck, differ ? "Custom" : "Recommended", text.c_str(), VioletTheme::kTextMuted, false, nullptr,
                                     differ ? "Use recommended" : nullptr, IconId::Check, ApexUi::ButtonKind::Primary, !Loading()) == 1)
            for (const char* name : kPerformanceOptions)
                if (ApexPatch* p = Find(name); p && Switchable(p) && p->IsEnabled() != p->IsEnabledByDefault()) SetPatch(p, p->IsEnabledByDefault()), used = true;
        ApexUi::PopWhyGreyed();
        if (used) ApexUi::ReportChange("Recommended settings used");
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
    std::string confirmDelete; // the question open: a report's folder, "*" (clear this one) or "**" (all the saved ones)
    std::string savedFolder;   // without Apex Launcher: the report just saved, shown until the next capture
    std::string sentFolder;    // the report last handed to Apex Launcher (its folder, when the launcher did not open)
};
ReportState g_report;

std::string SizeText(uint64_t bytes) {
    std::string s = bytes >= (1ull << 30) ? I18n::Trf("{:.1f} GB", static_cast<double>(bytes) / (1ull << 30))
                    : bytes >= (1ull << 20) ? I18n::Trf("{:.1f} MB", static_cast<double>(bytes) / (1ull << 20))
                                            : I18n::Trf("{} KB", (bytes + 1023) / 1024);
    ApexUi::LocaleDecimal(s.data());
    return s;
}

// The key of a capture action, as text ("F6")
std::string CaptureKey(Hotkeys::Action a) { return ApexConfig::KeyChordText(Hotkeys::Key(a)); }

bool CaptureBusy() { return Loading() || Captures::Saving() || LightProbe::Busy() || Recorder::Active(); }
const char* CaptureWhy() {
    return Loading() ? StartingWhy() : Recorder::Active() ? "A recording is running. Stop it first" : CaptureBusy() ? "A capture is being saved. Wait a moment" : "";
}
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
        g_search[0] = '\0';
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
    const auto done = [&] { // (still open: a file was not written, and the card offers to try again)
        if (!Captures::SessionActive()) (launcher ? g_report.sentFolder : g_report.savedFolder) = Captures::LastSave().folder;
        g_report.scannedAt = 0;
    };
    if (ApexUi::BeginCard("##Card")) {
        // "YYYY-MM-DD HH-MM-SS Session": opened at HH:MM
        const std::string since = open.size() > 16 ? open.substr(11, 2) + ":" + open.substr(14, 2) : std::string();
        const std::string status = filled ? (items.size() == 1 ? I18n::Trf("1 capture since {}", since) : I18n::Trf("{} captures since {}", items.size(), since))
                                          : std::string(I18n::Tr("Nothing captured yet; your log and settings always go with it"));
        ApexUi::PushWhyGreyed(CaptureWhy());
        if (ApexUi::CardStatusHeader(IconId::FileText, "Current report", status.c_str(), VioletTheme::kTextMuted, false, nullptr, launcher ? "Send report" : "Save report",
                                     launcher ? IconId::Send : IconId::Save, filled ? ApexUi::ButtonKind::Primary : ApexUi::ButtonKind::Secondary, !CaptureBusy()) == 1) {
            g_report.savedFolder.clear(), g_report.sentFolder.clear(); // (the one before: its note does not stand under this one's)
            Captures::SendReport(launcher);
            done();
        }
        ApexUi::PopWhyGreyed();
        const std::string crash = UnsentCrash();
        const bool failed = Captures::LastSave().failed;
        const bool launchFailed = !filled && !g_report.sentFolder.empty() && Captures::LauncherFailed();
        const bool saved = !filled && !g_report.savedFolder.empty();
        if (filled || !crash.empty() || failed || launchFailed || saved) ApexUi::CardDivider();
        if (!crash.empty()) {
            const std::string note = I18n::Trf("The game crashed on {}. The details are in your report", ApexUi::LocaleDate(crash));
            ApexUi::IconNote(IconId::TriangleAlert, note.c_str(), VioletTheme::kWarning);
        }
        ApexUi::PushWhyGreyed(CaptureWhy());
        if (failed && ApexUi::NoteAction(IconId::TriangleAlert, "Some files were not saved. Check free disk space", "Retry saving", IconId::RotateCcw,
                                         !Captures::Saving() && !Recorder::Active(), VioletTheme::kWarning)) {
            const bool report = Captures::SessionActive();
            Captures::RetrySave();
            if (report) done();
        }
        ApexUi::PopWhyGreyed();
        if (launchFailed && ApexUi::NoteAction(IconId::TriangleAlert, "Apex Launcher did not open. Your report is saved", "Open folder", IconId::FolderOpen, true,
                                               VioletTheme::kWarning))
            Captures::Open(g_report.sentFolder);
        if (saved) {
            const std::string note = I18n::Trf("Report saved in Captures \xE2\x80\xBA {}", g_report.savedFolder);
            if (ApexUi::NoteAction(IconId::CircleCheck, note.c_str(), "Open folder", IconId::FolderOpen, true, VioletTheme::kSuccess))
                Captures::Open(g_report.savedFolder);
            // (installed by hand, without Apex Launcher: how to send it, and the launcher that would do it for them)
            ApexUi::Gap(ApexUi::kSpace2);
            ApexUi::MutedText("Right-click the folder, choose Send to \xE2\x80\xBA Compressed (zipped) folder, and attach the zip to a bug report on Nexus Mods or GitHub");
            ApexUi::Gap(ApexUi::kSpace3);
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
            const bool ask = g_report.confirmDelete == "*";
            if (!ask) { // (the folder opens while a capture runs too)
                ApexUi::Gap(ApexUi::kSpace4);
                if (ApexUi::IconTextButton("Open folder", IconId::FolderOpen, "Shows this report's folder")) Captures::Open(open);
                ApexUi::SameLineIfFits(ApexUi::ButtonWidth("Clear report", true), ApexUi::Px(ApexUi::kSpace2), ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x);
            }
            ApexUi::BeginGreyed(CaptureBusy(), CaptureWhy());
            if (ask) {
                if (const int hit = ApexUi::ConfirmRow(I18n::Tr("Clear this report?"), I18n::Tr("Its captures are deleted for good"), "Clear", IconId::TriangleAlert, true)) {
                    g_report.confirmDelete.clear();
                    if (hit == 2) Captures::ClearSession();
                }
            } else if (ApexUi::IconTextButton("Clear report", IconId::Trash2, "Deletes the captures in this report")) g_report.confirmDelete = "*";
            ApexUi::EndGreyed();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// What went wrong? The three captures by the problem each is for: a tile says the problem in the player's words and what
// Apex does about it, and its button starts (or stops) the capture
struct Problem { const char* id; IconId icon; std::string name, text; const char* action; IconId actionIcon; std::string key, tooltip; bool enabled, live; };
// Where the three tiles have their buttons, the same in each: under the words, or (beside) a column at the tile's right
struct ProblemLayout { float width, left, button, key, words; bool beside; }; // left: where the button starts under the words; button, key: the widest one (key 0: not each has room beside its button); words: the tallest of a row (0 in a list)
float ProblemWords() { return ApexUi::Px(ApexUi::kPageMark); } // where a problem's words start in its tile: after its icon
float SmallTextWidth(const std::string& text) {
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    const float w = ImGui::CalcTextSize(text.c_str()).x;
    ImGui::PopFont();
    return w;
}
struct ProblemBlock { float nameWrap, textWrap, words, height; }; // its name and its line, one block; height: what the whole tile needs
ProblemBlock MeasureProblem(const Problem& t, const ProblemLayout& l) {
    const float u = ApexUi::Unit(), pad = ApexUi::Px(ApexUi::kSpace4), key = l.key > 0.0f ? l.key + ApexUi::Px(ApexUi::kSpace3) : 0.0f;
    const float wrap = l.width - pad - ProblemWords() - (l.beside ? l.button + key + ApexUi::Px(ApexUi::kSpace4) : 0.0f), button = ImGui::GetFrameHeight();
    ProblemBlock b{};
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
    b.nameWrap = ApexUi::EvenWrap(t.name.c_str(), wrap);
    b.words = ImGui::CalcTextSize(t.name.c_str(), nullptr, false, b.nameWrap).y + ApexUi::kLineGap * u;
    ImGui::PopFont();
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    b.textWrap = ApexUi::EvenWrap(t.text.c_str(), wrap);
    b.words += ImGui::CalcTextSize(t.text.c_str(), nullptr, false, b.textWrap).y;
    ImGui::PopFont();
    const float words = std::fmax(b.words, ApexUi::Px(ApexUi::kRowIconBox));
    b.height = std::ceil((l.beside ? std::fmax(words, button) : words + ApexUi::Px(ApexUi::kSpace3) + button) + 2.0f * pad);
    return b;
}
bool ProblemTile(const Problem& t, const ProblemLayout& l, float width, float height) {
    const float u = ApexUi::Unit(), pad = ApexUi::Px(ApexUi::kSpace4), tile = ApexUi::Px(ApexUi::kRowIconBox), is = ApexUi::kIconMedium * u, r = VioletTheme::kRadiusCard * u;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + width, p.y + height);
    const ProblemBlock b = MeasureProblem(t, l);
    ImGui::PushID(t.id);
    ApexUi::BeginGreyed(!t.enabled, CaptureWhy());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // still, as a card: its button is what can be clicked
    dl->AddRectFilled(p, q, ImGui::GetColorU32(Col(VioletTheme::kCardBg)), r);
    dl->AddRect(p, q, ImGui::GetColorU32(Col(t.live ? VioletTheme::kAccent : VioletTheme::kCardBorder)), r, 0, t.live ? 1.5f * u : 1.0f);
    const float words = std::fmax(b.words, l.words), block = l.beside ? height - 2.0f * pad : std::fmax(words, tile); // (in a list the icon, the words and the button share one middle line)
    const ImVec2 a(p.x + pad, p.y + pad + (l.beside ? std::round((block - tile) * 0.5f) : 0.0f));
    dl->AddRectFilled(a, ImVec2(a.x + tile, a.y + tile), ImGui::GetColorU32(Col(VioletTheme::kAccentSoft)), VioletTheme::kRadiusControl * u);
    ApexUi::DrawIcon(dl, t.icon, ImVec2(a.x + (tile - is) * 0.5f, a.y + (tile - is) * 0.5f), is, ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
    float y = p.y + pad + std::round((block - words) * 0.5f); // (centred on its icon, as a card's header; beside each other the names start level)
    const auto line = [&](const std::string& words, unsigned rgb, float wrap) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + ProblemWords(), y), ImGui::GetColorU32(Col(rgb)), words.c_str(), nullptr, wrap);
        y += ImGui::CalcTextSize(words.c_str(), nullptr, false, wrap).y + ApexUi::kLineGap * u;
    };
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
    line(t.name, VioletTheme::kText, b.nameWrap);
    ImGui::PopFont();
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    line(t.text, VioletTheme::kTextMuted, b.textWrap);
    ImGui::PopFont();
    // the button, and its key in quiet words beside it (else in its tooltip)
    const float own = ApexUi::ButtonWidth(t.action, true), h = ImGui::GetFrameHeight(), buttonW = l.beside ? l.button : own; // (in a list they are one column)
    const ImVec2 at(l.beside ? q.x - pad - buttonW : p.x + l.left, l.beside ? p.y + std::round((height - h) * 0.5f) : q.y - pad - h);
    if (l.key > 0.0f) {
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        const float gap = ApexUi::Px(ApexUi::kSpace3), x = l.beside ? at.x - gap - ImGui::CalcTextSize(t.key.c_str()).x : at.x + buttonW + gap;
        dl->AddText(ImVec2(std::round(x), ApexUi::LabelTextY(t.key, at.y + h * 0.5f)), ImGui::GetColorU32(Col(VioletTheme::kTextMuted)), t.key.c_str());
        ImGui::PopFont();
    }
    const std::string tip = l.key > 0.0f || t.key.empty() ? t.tooltip : t.tooltip.empty() ? t.key : t.key + "\n" + t.tooltip;
    ImGui::SetCursorScreenPos(at);
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, ImGui::GetStyle().FramePadding.x + std::max(0.0f, (buttonW - own) * 0.5f));
    const bool clicked = ApexUi::IconTextButton(t.action, t.actionIcon, tip.c_str(), t.live ? ButtonKind::Accent : ButtonKind::Secondary);
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width, height)); // (the tile is the line's item, for SameLine)
    ApexUi::EndGreyed();
    ApexUi::Tooltip(nullptr); // (greyed: the reason anywhere on it)
    ImGui::PopID();
    return clicked;
}

void ProblemTiles() {
    const bool busy = CaptureBusy();
    const int secs = Recorder::SecondsRecorded();
    const bool live = secs >= 0;
    const Problem problems[] = {
        {"##Rec", IconId::Activity, live ? I18n::Trf("Recording {}:{:02}", secs / 60, secs % 60) : std::string(I18n::Tr("It flickers, stutters or jumps")),
         I18n::Tr(!live ? "Apex records what the lighting and effects do while you make it happen, for up to a minute"
                  : Recorder::Settling() ? "Saving in a few seconds. Stop saves it now" : "Make it happen now. Recording stops after a minute"),
         live ? "Stop###Do" : "Start recording###Do", live ? IconId::Square : IconId::CircleDot, CaptureKey(Hotkeys::Action::Recorder),
         live ? "" : I18n::Tr("It records the log and the frame times; it is not a video"), live || !busy, live}, // (one button: it keeps the keyboard)
        {"##Snapshot", IconId::Lamp, I18n::Tr("A lamp or room is lit wrong"), I18n::Tr("Saves every lamp and room around you as they are now"),
         "Save a snapshot", IconId::Save, CaptureKey(Hotkeys::Action::Diagnostics), "", !busy, false},
        {"##Probe", IconId::Crosshair, I18n::Tr("One object looks wrong"), I18n::Tr("A dark wall, a strange texture or a glitch: click it in the game"),
         "Point at an object", IconId::MousePointer2, CaptureKey(Hotkeys::Action::Probe), "", !busy, false},
    };
    if (ApexUi::FilterActive()) { // the search results: a row each
        for (const Problem& t : problems) {
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(t.name.c_str(), t.text.c_str(), ApexUi::ButtonWidth("Open", true))) {
                ImGui::PushID(t.id);
                if (ApexUi::IconTextButton("Open", IconId::ArrowRight)) Go(PageReport), g_search[0] = '\0';
                ImGui::PopID();
                ApexUi::EndControlRow();
            }
        }
        return;
    }
    ApexUi::GalleryHeading(IconId::CircleHelp, "What went wrong?");
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    const float u = ApexUi::Unit(), gap = ApexUi::kSpace3 * u, pad = ApexUi::Px(ApexUi::kSpace4), full = ImGui::GetContentRegionAvail().x;
    ProblemLayout l{};
    int columns = ApexUi::TileColumns(205.0f, 3, &l.width); // (three beside each other from the default window's width)
    float buttons[3];
    for (int i = 0; i < 3; i++) {
        buttons[i] = std::max(ApexUi::ButtonWidth(problems[i].action, true), i ? 0.0f : ApexUi::ButtonWidth("Start recording", true)); // (Stop: nothing moves while it records)
        l.button = std::max(l.button, buttons[i]), l.key = std::max(l.key, SmallTextWidth(problems[i].key));
    }
    if (columns == 2 || l.button > l.width - ProblemWords() - pad) columns = 1; // (three: a row, each button under its words, or a list; never one left over)
    if (columns == 1) l.width = full;
    l.beside = columns == 1 && l.width >= 460.0f * u;
    l.left = l.button <= l.width - ProblemWords() - pad ? ProblemWords() : pad;
    bool keys = !l.beside || l.width - ProblemWords() - l.button - l.key >= 300.0f * u;
    for (int i = 0; i < 3 && !l.beside; i++) keys = keys && l.left + buttons[i] + gap + SmallTextWidth(problems[i].key) <= l.width - pad;
    if (!keys) l.key = 0.0f;
    float tallest = 0.0f; // beside each other they stay level in every language; in a list each is as tall as its words
    for (const Problem& t : problems) {
        const ProblemBlock b = MeasureProblem(t, l);
        tallest = std::max(tallest, b.height);
        if (columns > 1) l.words = std::max(l.words, b.words);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    int clicked = -1;
    for (int i = 0; i < 3; i++) {
        if (i % columns) ImGui::SameLine(0.0f, gap);
        if (ProblemTile(problems[i], l, (i + 1) % columns ? l.width : ImGui::GetContentRegionAvail().x, columns > 1 ? tallest : MeasureProblem(problems[i], l).height)) clicked = i;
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
        if (ApexUi::BeginControlRow("Compare with the game", "Shows the game without Apex; if the problem goes away, it comes from the mod", ApexUi::ButtonWidth("Compare##Compare", true))) {
            const bool compare = ApexUi::IconTextButton("Compare##Compare", IconId::Eye, CaptureKey(Hotkeys::Action::Compare).c_str());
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
            ApexUi::BeginGreyed(why && !ui.captureVideo, why ? why : "");
            if (ApexUi::SwitchRow("Record a video too", &ui.captureVideo,
                                  why ? why : "A recording also keeps a video of the screen, without sound, at about 11 MB a minute", false))
                ApexConfig::SetUi(ui);
            ApexUi::EndGreyed();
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
        if (ApexUi::CardStatusHeader(IconId::Archive, "Saved reports", status.c_str(), VioletTheme::kTextMuted, false, nullptr, "Open folder", IconId::FolderOpen,
                                     ApexUi::ButtonKind::Secondary, true) == 1)
            Captures::OpenFolder();
        const bool busy = Captures::Saving() || Recorder::Active() || LightProbe::Busy();
        if (total) ApexUi::CardDivider();
        static bool showAll = false;
        constexpr size_t kShown = 5;
        size_t shown = 0;
        const ApexUi::ListLinesScope lines;
        const float gap = ApexUi::Px(ApexUi::kSpace2), icon = ApexUi::Px(VioletTheme::kControlCompact);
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
            if (g_report.confirmDelete == e.folder) {
                ApexUi::BeginGreyed(busy, CaptureWhy());
                if (const int hit = ApexUi::ConfirmRow(I18n::Tr("Delete this report?"), (label + " \xC2\xB7 " + detail).c_str(), "Delete", IconId::FileText)) {
                    g_report.confirmDelete.clear();
                    if (hit == 2) Captures::Delete(e.folder), g_report.scannedAt = 0;
                }
                ApexUi::EndGreyed();
                ImGui::PopID();
                continue;
            }
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(label.c_str(), detail.c_str(), column, IconId::FileText)) {
                if (launcher) {
                    if (ApexUi::IconTextButton("Send", IconId::Send, "Opens Apex Launcher with this report ready to send")) {
                        g_report.sentFolder = e.folder;
                        Captures::SendWithLauncher(e.folder);
                    }
                    ImGui::SameLine(0.0f, gap);
                }
                if (ApexUi::IconButton("##Open", IconId::FolderOpen, "Shows this report's folder", false, VioletTheme::kControlCompact)) Captures::Open(e.folder);
                ImGui::SameLine(0.0f, gap);
                ApexUi::BeginGreyed(busy, CaptureWhy());
                if (ApexUi::IconButton("##Delete", IconId::Trash2, "Deletes this report for good", false, VioletTheme::kControlCompact)) g_report.confirmDelete = e.folder;
                ApexUi::EndGreyed();
                ApexUi::EndControlRow();
            }
            ImGui::PopID();
        }
        if (total && !ApexUi::FilterActive()) {
            ApexUi::BeginGreyed(busy, CaptureWhy());
            if (g_report.confirmDelete == "**") {
                if (const int hit = ApexUi::ConfirmRow(I18n::Tr("Delete all saved reports?"), I18n::Tr("This cannot be undone"), "Delete all", IconId::TriangleAlert, true)) {
                    g_report.confirmDelete.clear();
                    if (hit == 2) Captures::DeleteAll(), g_report.scannedAt = 0;
                }
                ApexUi::EndGreyed();
            } else {
                ApexUi::EndGreyed();
                ApexUi::Gap(ApexUi::kSpace4);
                if (total > kShown) {
                    const std::string more = showAll ? std::string(I18n::Tr("Show fewer")) : I18n::Trf("Show all ({})", total);
                    if (ApexUi::IconTextButton(more.c_str(), showAll ? IconId::ChevronUp : IconId::ChevronDown)) showAll = !showAll;
                    ApexUi::SameLineIfFits(ApexUi::ButtonWidth("Delete all", true), gap, ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x);
                }
                ApexUi::BeginGreyed(busy, CaptureWhy());
                if (ApexUi::IconTextButton("Delete all", IconId::Trash2)) g_report.confirmDelete = "**";
                ApexUi::EndGreyed();
            }
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void ReportPage() {
    static int s_drawn = -1; // (another page or a closed menu in between: an open question is over)
    if (const int frame = ImGui::GetFrameCount(); frame - std::exchange(s_drawn, frame) > 1) g_report.confirmDelete.clear();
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
constexpr float kTextSizes[] = {0.8f, 0.9f, 1.0f, 1.15f, 1.3f, 1.5f, 1.75f, 2.0f};
int TextSizeStep() {
    const float scale = ApexConfig::GetUi().fontScale;
    int current = 0;
    for (int i = 0; i < IM_COUNTOF(kTextSizes); i++)
        if (std::fabs(kTextSizes[i] - scale) < std::fabs(kTextSizes[current] - scale)) current = i;
    return current;
}
void StepTextSize(int dir) {
    ApexConfig::UiSettings ui = ApexConfig::GetUi();
    ui.fontScale = kTextSizes[std::clamp(TextSizeStep() + dir, 0, IM_COUNTOF(kTextSizes) - 1)];
    ApexConfig::SetUi(ui);
}
// A step moves its button away from the pointer: until the pointer moves too, a click is the next step (MainWindow)
struct { int dir = 0; ImVec2 at; } g_textStep;

void TextSizeRow() {
    static constexpr const char* kSizeNames[] = {"80%", "90%", "100%", "115%", "130%", "150%", "175%", "200%"};
    static_assert(IM_COUNTOF(kSizeNames) == IM_COUNTOF(kTextSizes));
    const int current = TextSizeStep();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float stepW = ApexUi::ButtonWidth("##TextSmaller", true); // (icon-only buttons, as wide as each other)
    // (the stepper fills the shared control column: - at its start, + at its end, the size centred between)
    const float column = ApexUi::ControlColumnWidth();
    float valueW = std::fmax(ImGui::CalcTextSize("200%").x + 2.0f * ApexUi::kSpace1 * ApexUi::Unit(), column - 2.0f * stepW - 2.0f * gap);
    // (back to 100% is the row's own Reset, as on every other row with a default)
    ImGui::PushID("TextSize");
    ApexUi::SetNextRowDefault(kTextSizes[current] != 1.0f);
    if (!ApexUi::BeginControlRow("Text size", "Makes the whole menu bigger or smaller", 2.0f * stepW + valueW + 2.0f * gap)) { ImGui::PopID(); return; }
    valueW = std::fmax(valueW, ImGui::GetContentRegionAvail().x - 2.0f * stepW - 2.0f * gap); // (under the label: the words' column)
    if (ApexUi::ControlRowReset()) {
        ApexConfig::UiSettings ui = ApexConfig::GetUi();
        ui.fontScale = 1.0f;
        ApexConfig::SetUi(ui);
    }
    const auto step = [](int dir) {
        StepTextSize(dir);
        if (const ImGuiIO& io = ImGui::GetIO(); io.MouseReleased[ImGuiMouseButton_Left]) g_textStep = {dir, io.MousePos}; // (not from the keyboard)
    };
    ImGui::BeginDisabled(current == 0);
    if (ApexUi::IconTextButton("##TextSmaller", IconId::StepDown, "Smaller")) step(-1);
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
    ImGui::BeginDisabled(current == IM_COUNTOF(kTextSizes) - 1);
    if (ApexUi::IconTextButton("##TextLarger", IconId::StepUp, "Larger")) step(1);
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

// An open question: the keyboard goes to its Cancel, and back to the button that asked when it closes
struct Question {
    ImGuiID asked = 0;
    ImGuiWindow* in = nullptr;
    bool open = false;
    double since = 0.0;
    bool Opens(bool asking) { // once a frame; true: it opened and the keys are in use (SetKeyboardFocusHere before Cancel)
        ImGuiContext& g = *ImGui::GetCurrentContext();
        const bool opened = asking && !open;
        if (opened) asked = g.NavCursorVisible ? g.NavId : 0, in = g.NavWindow, since = ImGui::GetTime();
        else if (!asking && open && asked && in && g.NavCursorVisible) ImGui::SetFocusID(asked, in);
        open = asking;
        return opened && asked;
    }
    bool Early() const { return ImGui::GetTime() - since <= ImGui::GetIO().MouseDoubleClickTime; } // the button that commits sits where the one that asked was: a double click does not reach it
};

void ResetAllRow() {
    static int s_drawn = -1; // (another page or a closed menu in between: the question is over)
    static Question s_question;
    if (const int frame = ImGui::GetFrameCount(); frame - std::exchange(s_drawn, frame) > 1) g_confirmResetAll = s_question.open = false;
    const bool opened = s_question.Opens(g_confirmResetAll);
    const float resetW = ApexUi::ButtonWidth("Reset all", !g_confirmResetAll), cancelW = ApexUi::ButtonWidth("Cancel##ResetAll", false);
    const float gap = ApexUi::Px(ApexUi::kSpace2);
    const char* description = g_confirmResetAll ? "Restore the whole mod? Captures, reports and saved presets will stay"
                                                : "Resets features, colors, menu preferences and shortcuts; saved files stay";
    if (g_confirmResetAll) ApexUi::SetNextRowQuestion();
    if (!ApexUi::BeginControlRow("Reset all settings", description, g_confirmResetAll ? resetW + gap + cancelW : resetW)) {
        g_confirmResetAll = s_question.open = false;
        return;
    }
    if (!g_confirmResetAll) {
        ApexUi::BeginGreyed(Loading(), StartingWhy());
        if (ApexUi::IconTextButton("Reset all", IconId::RotateCcw)) g_confirmResetAll = true;
        ApexUi::EndGreyed();
    } else {
        // (Cancel first, the committing action last, as in every confirmation)
        if (opened) ImGui::SetKeyboardFocusHere();
        if (ApexUi::TextButton("Cancel##ResetAll")) g_confirmResetAll = false;
        ImGui::SameLine(0.0f, gap);
        if (ApexUi::TextButton("Reset all##Confirm", nullptr, ButtonKind::Danger) && !s_question.Early()) {
            toml::table before, defaults;
            WakeApex();
            ApexConfig::CaptureFeatureState(before);
            ApexConfig::DefaultFeatureState(defaults);
            const OwnState previous = OwnState::Now();
            const auto& previousUi = previous.ui;
            ApplyFeatureStateForgetting(defaults);
            ApexConfig::UiSettings uiDefaults;
            uiDefaults.startProfileDone = previousUi.startProfileDone; // the welcome is not repeated
            uiDefaults.changelogSeen = previousUi.changelogSeen; // nor the What's new dot
            uiDefaults.newRowsSeen = previousUi.newRowsSeen; // nor the "New" chips
            uiDefaults.testBuildSeen = previousUi.testBuildSeen;
            uiDefaults.roomToSaveAsked = previousUi.roomToSaveAsked; // nor the Room to save question
            uiDefaults.s3ppSpinAsked = previousUi.s3ppSpinAsked; // nor the Sims 3 Performance Patch one
            uiDefaults.s3ssTexturesAsked = previousUi.s3ssTexturesAsked; // nor the Sims3SettingsSetter textures one
            ApexConfig::SetUi(uiDefaults);
            Screen::ResetDefaults(); // Game > Display
            OverviewRestore::Forget(OverviewRestore::Scope::Display); // (its switch has nothing to put back)
            LOG_INFO("[Menu] All settings reset to their defaults");
            ShowToast(I18n::Tr("All settings reset"), std::move(before), "All settings reset");
            g_toast.own.emplace(previous, OwnState::Now());
            g_toast.allUi = true;
            ForgetAppliedPreset();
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
    if (!ApexUi::BeginControlRow(label, nullptr, valueW)) return;
    ApexUi::RowValue(value.c_str(), icon, iconRgb);
    ApexUi::EndControlRow();
}

void CreditLine(const char* text) {
    if (ApexUi::FilterActive()) return;
    text = I18n::Tr(text);
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextSoft));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ApexUi::EvenWrap(text, ImGui::GetContentRegionAvail().x));
    ImGui::TextWrapped("%s", text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

bool g_developerConfirmRequested = false;
toml::table g_developerPendingProfile;
std::string g_developerPendingProfileName;
void DeveloperModeRow() {
    if (!kDevToolsBuild) return; // the players' build has no developer tools
    auto ui = ApexConfig::GetUi();
    bool enabled = ui.developerMode;
    ApexUi::SetChangeReporting(false); // (a menu preference, and turned on only once confirmed)
    const bool clicked = ApexUi::SwitchRow("Enable developer mode", &enabled, "Tools for testing and diagnostics; needs a game restart", false);
    ApexUi::SetChangeReporting(true);
    if (clicked) {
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
        const bool close = ApexUi::ModalHeader(IconId::TriangleAlert, "Enable developer mode?", "Use these tools only when you need to investigate a problem");
        const float words = ApexUi::Px(ApexUi::kPageMark - ApexUi::kSpace4); // (under the title)
        ImGui::Indent(words);
        ApexUi::MutedText("Diagnostic views can temporarily change the image. Measurements and extra checks can reduce performance while running.");
        ApexUi::Gap(ApexUi::kSpace2);
        ApexUi::MutedText("Captures and reports may contain your settings, local file paths and details about the current game session. Review them before sharing. Nothing is sent automatically.");
        ApexUi::Gap(ApexUi::kSpace2);
        ApexUi::MutedText("Restart the game after confirming. Measurements and recordings will not start automatically when you load a preset.");
        ImGui::Unindent(words);
        {
            const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
            const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Cancel", false), ApexUi::ButtonWidth("Enable developer mode", true));
            if (ApexUi::TextButton("Cancel") || close) { g_developerPendingProfile = {}; ImGui::CloseCurrentPopup(); }
            ApexUi::ModalLastAction(ApexUi::ButtonWidth("Enable developer mode", true), oneRow);
            if (ApexUi::IconTextButton("Enable developer mode", IconId::Wrench, nullptr, ButtonKind::Primary)) {
                if (!g_developerPendingProfile.empty()) WakeApex();
                toml::table before; ApexConfig::CaptureFeatureState(before);
                auto ui = ApexConfig::GetUi(); ui.developerMode = true; ApexConfig::SetUi(ui);
                if (!g_developerPendingProfile.empty()) {
                    const OwnState own = OwnState::Now();
                    ApplyFeatureStateForgetting(g_developerPendingProfile);
                    ShowToast(I18n::Trf("{} applied", g_developerPendingProfileName), std::move(before), "Profile loaded: " + g_developerPendingProfileName);
                    g_toast.own.emplace(own, OwnState::Now());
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

// ---- Presets: the list at the left, the chosen one (or a task: save, import, share) at the right ----

struct ProfileItem {
    std::string name;
    IconId icon = IconId::Bookmark;
    unsigned parts = 0; // what the file has (ApexConfig::ProfilePartsOf)
    int builtin = -1;   // ApexPresets index (shipped with the mod, no file, cannot be deleted); -1 = a file in the Profiles folder
    toml::table state;  // as read
    bool applied = false; // its parts match the current setup (PresetDiff)
    std::vector<std::pair<unsigned, toml::table>> byPart = {}; // its state, part by part
    unsigned same = 0;    // the parts whose every value equals the current setup's
    int changes = 0;      // the last one applied: how many of its values were changed since
    bool Whole() const { return !(parts & (kDevToolsBuild ? ~0u : ~ApexConfig::kPartDeveloper) & ~same); } // nothing in it is left to apply
    std::string Key() const { return builtin >= 0 ? std::format("#builtin{}", builtin) : name; } // file names cannot contain '#'
};
// What a part does, in the detail's words: "FXAA → SMAA", "Contrast 100% → 112%" and how many more values differ
struct PartNote {
    struct Change { std::string label, from, to; };
    std::vector<Change> shown;
    int more = 0;        // differing values not in `shown`
    std::string style;   // Atmosphere: the style it brings (its dial)
    bool back = false;   // from the preset to the setup now ("What you changed")
};
struct ProfilesState {
    enum Dialog { None, Save, Import, Export, Exported, kDialogs } dialog = None; // the right side: the preset `open`, or a task
    // What the right side is being set up with. Each view keeps its own while another is looked at
    struct Draft {
        char name[ApexConfig::kProfileNameMax + 1] = {};
        IconId icon = IconId::Bookmark;
        unsigned parts = ApexConfig::kProfilePartsAll & ~ApexConfig::kPartsOptIn; // the parts switched on
        unsigned available = ApexConfig::kProfilePartsAll;
    } drafts[kDialogs];
    Draft& Now() { return drafts[dialog]; }
    std::vector<ProfileItem> list;
    bool listDirty = true;
    uint64_t folderTime = 0;    // the Profiles folder's last change when the list was read
    std::string open;           // the preset shown (Key())
    bool detail = false;        // a narrow window: its page is open instead of the list
    bool renaming = false;
    std::string returnTo;       // "Save my setup first": the preset to come back to, and its parts
    unsigned returnParts = 0;
    std::string message;        // what went wrong with the last action
    std::string confirmDelete, confirmUpdate, confirmReplace; // a preset (or a name that exists) waiting for the bar's answer
    std::string appliedKey;     // the last preset applied this session (Key()) and the parts applied
    unsigned appliedParts = 0;
    double matchedAt = -1.0;    // when the list was last compared with the setup; < 0 = now
    toml::table now;            // the setup then
    PartNote notes[ApexConfig::kProfilePartCount]; // the shown preset's or file's parts against it
    std::string notesFor;
    bool scrollTop = false, focusName = false;
    int focusAction = -1;       // what the keyboard did is done and its button gone: it goes on from this action of the title line
    // Import: the file that was opened (kept until it is added or discarded)
    std::wstring importPath;
    std::wstring readingPath;   // the file being read ("" none)
    ApexConfig::ProfileImport imported;
    bool importStart = false;   // the start page while a file is still open: another one can be looked for
    unsigned importNew = 0;     // the parts whose file has the name of an installed one and other contents
    unsigned importSame = 0;    // the parts of the file equal to the current setup
    bool downloadPacks = true;  // "Download the shader packs it needs"
    // Share
    std::string shareKey;       // the preset shared ("" = the setup now)
    toml::table exportState;
    std::wstring exportedPath;  // Exported: the file just written
    bool withMyShaders = false; // "My own shader files"
    int myShaderFiles = -1;     // the player's shader files the shared look uses (-1 = not counted yet)
};
ProfilesState g_profiles;
void ForgetAppliedPreset() { // Reset all: no preset is the last applied one any more (its Undo brings it back)
    g_toast.hasPreset=true, g_toast.undoPresetKey=std::exchange(g_profiles.appliedKey,{}), g_toast.undoPresetParts=g_profiles.appliedParts;
    g_profiles.matchedAt=-1.0;
}
bool g_presetsColumn = false; // the list has its own column (MainWindow); else it is a page of its own
// The answer of a thread of this page: the file dialog's (path) or a file read (import)
struct ProfilePickerResult { bool save=false; std::wstring path; HRESULT status=S_OK; bool read=false; std::string error; ApexConfig::ProfileImport import; };
std::mutex g_profilePickerLock;
std::optional<ProfilePickerResult> g_profilePickerResult;
std::atomic<bool> g_profilePickerBusy{false}; // a file dialog is open or a file is being read

void PostProfilePicker(ProfilePickerResult&& result) {
    std::lock_guard<std::mutex> lock(g_profilePickerLock);
    g_profilePickerResult=std::move(result); g_profilePickerBusy=false;
}

void PickProfileFile(bool save, bool withLut, std::string name) {
    if(g_profilePickerBusy.exchange(true)) return;
    if(!HookGuard::StartDetached("Profiles: file dialog", [save,withLut,name=std::move(name)] {
        ProfilePickerResult result; result.save=save;
        struct Finish {ProfilePickerResult& result; ~Finish() {PostProfilePicker(std::move(result));}} finish{result};
        result.status=E_FAIL;
        const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(SUCCEEDED(com)) {
            IFileDialog* dialog=nullptr;
            result.status=CoCreateInstance(save?CLSID_FileSaveDialog:CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
            if(SUCCEEDED(result.status)) {
                const auto label=ApexUtil::ToWide(I18n::Tr(save?"Presets":"Presets and lighting mods"));
                const COMDLG_FILTERSPEC types[]={{label.c_str(),save?(withLut?L"*.zip":L"*.toml"):L"*.zip;*.toml;*.ini;*.package;*.apexsky"}};
                dialog->SetFileTypes(1,types);
                DWORD options=0; dialog->GetOptions(&options);
                dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|(save?(FOS_OVERWRITEPROMPT|FOS_STRICTFILETYPES):FOS_FILEMUSTEXIST));
                if(save) {
                    dialog->SetDefaultExtension(withLut?L"zip":L"toml");
                    const auto file=ApexUtil::ToWide(name)+(withLut?L".zip":L".toml"); dialog->SetFileName(file.c_str());
                }
                // over a windowed game, in front of it (exclusive full screen: Windows leaves the game to show it)
                GameFileDialogEvents events; DWORD cookie=0;
                const bool over=Screen::DeviceWindowed() && SUCCEEDED(dialog->Advise(&events,&cookie));
                result.status=dialog->Show(over?Overlay::Window():nullptr);
                if(over) dialog->Unadvise(cookie);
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

// Reads a file to import on its own thread (a large lighting mod takes a while); TakePickedFile gets it
void ReadPresetFile(const std::wstring& path, int choice=0) {
    if(g_profilePickerBusy.exchange(true)) return;
    g_profiles.readingPath=path;
    if(!HookGuard::StartDetached("Presets: read a file", [path,choice] {
        ProfilePickerResult result; result.path=path; result.read=true; result.status=E_FAIL;
        struct Finish {ProfilePickerResult& result; ~Finish() {PostProfilePicker(std::move(result));}} finish{result};
        if(ApexConfig::ReadProfileImport(path,result.import,&result.error,choice)) result.status=S_OK;
    })) {g_profilePickerBusy=false; g_profiles.readingPath.clear();}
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

// Only letters (of any script), digits, space, - and _ can be typed (the file name is the profile name)
int ProfileNameFilter(ImGuiInputTextCallbackData* data) {
    const ImWchar c = data->EventChar;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || c >= 0x80;
    return ok ? 0 : 1;
}

// The order the parts are shown in is independent of the stable category bits
constexpr int kPartOrder[] = {0, 11, 12, 1, 10, 7, 2, 3, 5, 6, 9, 8};
// "Lighting, Atmosphere, Color" in the menu's language
std::string ProfilePartsText(unsigned parts) {
    std::string s;
    for (int i : kPartOrder)
        if (parts & (1u << i)) {
            if (!s.empty()) s += ", ";
            s += I18n::Tr(ApexConfig::ProfilePartName(i));
        }
    return s;
}

constexpr IconId kPartIcons[] = {IconId::Lightbulb, IconId::CloudSun, IconId::SunDim, IconId::Palette, IconId::SwatchBook, IconId::Contrast,
                                 IconId::Aperture, IconId::Spline, IconId::Gauge, IconId::Keyboard, IconId::Camera, IconId::Wrench};
static_assert(std::size(kPartIcons) == std::size(kPartOrder));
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

// The parts a preset is read by default: all it has but the ones to ask for
unsigned PresetParts(unsigned parts) { return parts & ~kPartsExtra; }
std::string PartsCount(int n, const char* one, const char* many) { return n==1?std::string(I18n::Tr(one)):I18n::Trf(many,n); }

// The values a preset has that differ from the current ones ([meta] aside), as paths; numbers within 1/100000, as saved
// TOML round-trips. Keys the current setup does not have (retired settings, ones this build leaves out) cannot be applied
// and are skipped, but in the tables a preset replaces whole (a style's edits, a look's values) they count from both sides.
// Stops at `limit`.
void PresetDiff(const toml::table& current, const toml::table& preset, std::vector<std::string>& out, size_t limit, const std::string& path={}, bool whole=false) {
    static const toml::table none;
    const auto at=[&](const toml::key& key) {return path.empty()?std::string(key.str()):path+"."+std::string(key.str());};
    if(whole) for(const auto& [key,value]:current) if(!preset.contains(key.str())) {if(out.size()>=limit) return; out.push_back(at(key));}
    for(const auto& [key,value]:preset) {
        if(out.size()>=limit) return;
        if(key.str()=="meta" || key.str()=="revisao" || key.str()=="favorites" || key.str()=="deleting") continue; // (bookkeeping, not a choice)
        const toml::node* now=current.get(key.str());
        if(!now && !whole) continue;
        if(const auto* t=value.as_table()) {
            const bool all=whole || key.str()=="edits" || key.str()=="tweaks" || key.str()=="defines" || key.str()=="hair";
            if(now && !now->is_table()) out.push_back(at(key));
            else PresetDiff(now?*now->as_table():none,*t,out,limit,at(key),all);
            continue;
        }
        bool same=now!=nullptr;
        if(!now) {}
        else if(value.is_number() && now->is_number()) {
            const double a=value.value_or(0.0), b=now->value_or(0.0);
            same=std::fabs(a-b)<=1e-5*std::fmax(1.0,std::fabs(a));
        }
        else if(value.type()!=now->type()) same=false;
        else if(const auto* v=value.as_string()) same=v->get()==now->as_string()->get();
        else if(const auto* v=value.as_boolean()) same=v->get()==now->as_boolean()->get();
        else if(const auto* v=value.as_array()) same=*v==*now->as_array();
        if(!same) out.push_back(at(key));
    }
}
bool PresetValuesMatch(const toml::table& current, const toml::table& preset, std::string* mismatch=nullptr) {
    std::vector<std::string> first;
    PresetDiff(current,preset,first,1);
    if(mismatch && !first.empty()) *mismatch=first[0];
    return first.empty();
}
// Color as applying it leaves it: the filters a file does not name go back to their defaults
void FillColor(toml::table& state) {
    if(auto* qol=state["qol"].as_table()) if(PictureParams p; Picture::ParamsFromToml(*qol,p)) Picture::ParamsToToml(p,*qol);
}

// ---- what a part does, in words ----
std::string FileStem(std::string file) {
    file=file.substr(file.find_last_of("\\/:")+1);
    if(const size_t dot=file.rfind('.'); dot!=std::string::npos && dot>0) file.resize(dot);
    return file;
}
// A part in one value: its method, style, look or On / Off ("" = nothing short says it). Keys the state lacks come from `now`
std::string PartValue(int part, const toml::table& state, const toml::table& now) {
    const auto at=[&](const char* path) {auto v=state.at_path(path); return v?v:now.at_path(path);};
    const auto on=[&](const char* path) {return at(path).value_or(false);};
    const auto number=[&](const char* path) {return int(at(path).value_or(int64_t(0)));};
    switch(part) {
    case 0: return I18n::Tr(on("patches.NightTerrainRelight.enabled")?"On":"Off");
    case 1: {
        if(!on("qol.picture.enabled")) return I18n::Tr("Off");
        const std::string lut=at("qol.picture.filters.lut_file").value_or(std::string());
        return on("qol.picture.filters_enabled") && on("qol.picture.filters.lut") && !lut.empty()?FileStem(lut):std::string(I18n::Tr("On"));
    }
    case 2: return I18n::Tr(!on("patches.DepthBlur.enabled")?"Off":on("patches.DepthBlur.focoAuto")?"Automatic focus":"Fixed focus");
    case 3: {
        static const char* const smaa[]={"SMAA \xC2\xB7 Low","SMAA \xC2\xB7 Medium","SMAA \xC2\xB7 High","SMAA \xC2\xB7 Ultra","SMAA \xC2\xB7 Extreme"};
        static const char* const fxaa[]={"FXAA \xC2\xB7 Fast","FXAA \xC2\xB7 Balanced","FXAA \xC2\xB7 High","FXAA \xC2\xB7 Extreme"};
        if(!on("patches.EdgeSmoothing.enabled")) return I18n::Tr("Off");
        return I18n::Tr(number("patches.EdgeSmoothing.metodo")==1?smaa[std::clamp(number("patches.EdgeSmoothing.qualidadeSmaa"),0,4)]:fxaa[std::clamp(number("patches.EdgeSmoothing.qualidade"),0,3)]);
    }
    case 7: {
        static const char* const quality[]={"Low","Medium","High","Ultra","Very low"}; // (the saved indices)
        return I18n::Tr(on("patches.AmbientOcclusion.enabled")?quality[std::clamp(number("patches.AmbientOcclusion.qualidade"),0,4)]:"Off");
    }
    case 10: {
        const std::string look=at("patches.Looks.preset").value_or(std::string());
        return !on("patches.Looks.enabled")?std::string(I18n::Tr("Off")):look.empty()?std::string(I18n::Tr("No look")):FileStem(look);
    }
    case 12: return I18n::Tr(on("patches.SunShadows.enabled")?"On":"Off");
    case 11: return on("patches.SkyLight.enabled")?SkyLight::NameOf(at("patches.SkyLight.style").value_or(std::string("game"))):std::string(I18n::Tr("The game's sky"));
    case 5: { // how many of its features are on
        int n=0, of=0;
        for(const char* name:kPerformanceOptions) if(const ApexPatch* p=Find(name); p && p->IsCompatibleWithCurrentVersion())
            ++of, n+=at(("patches."+std::string(name)+".enabled").c_str()).value_or(p->IsEnabled())?1:0;
        return I18n::Trf("{} of {} on",n,of);
    }
    default: return {};
    }
}
// Settings worth naming when they change; the others are counted
// (the rows that switch a feature: the names a preset's "What changes" gives them; a feature with a page of its own has its page's)
struct SwitchName { const char* patch; const char* label; };
constexpr SwitchName kSwitchNames[]={
    {Performance::kRoomLightQueueName,"Faster room lighting"}, {Performance::kLotLightingName,"Spread lot lighting while moving"}, {Performance::kWallShadingName,"Wall shading waits while moving"},
    {Performance::kSceneBudgetName,"Spread new objects over frames"}, {Performance::kPickSkipName,"Fewer mouse checks when still"}, {Performance::kDeadlineSlicingName,"Delay work in slow frames"},
    {Performance::kResourceCacheName,"Faster game file lookups"}, {Performance::kLookupMissesName,"Remember missing files"}, {Performance::kFileListName,"Faster file lists"},
    {Performance::kObjectIndexName,"Faster object lookups"}, {Performance::kStringTableIndexName,"Faster text lookups"}, {Performance::kFastTextureName,"Faster texture compression"},
    {Performance::kFastCacheName,"Faster cache compression"}, {Performance::kFastCasName,"Faster Sim building"}, {Performance::kFastMemoryName,"Faster memory handling"},
    {Performance::kMemoryGuardName,"Room to save"}, {Performance::kWindowRepaintName,"Lighter window updates"}, {Performance::kUnseenDrawsName,"Skip what's out of view"}, {Performance::kScriptMathName,"Faster scripts"},
    {Performance::kLotDetailRangeName,"Extended lot detail"}, {Performance::kLotVisibilityOverrideName,"Keep lot visibility stable"}, {Performance::kMapViewStreamingBlockerName,"Pause lot streaming in map view"},
    {kUpperFloors,"Upper floors light the ground"},
};
struct NamedSetting { int part; const char* path; const char* label; bool sign; };
constexpr NamedSetting kNamedSettings[]={
    {0,"patches.NightTerrainRelight.luzNoChao","Ground light",false}, {0,"patches.NightTerrainRelight.luar","Moonlight",false},
    {0,"patches.NightTerrainRelight.corDaNoite","Night color",false},
    {1,"qol.picture.contrast","Contrast",false}, {1,"qol.picture.saturation","Saturation",false}, {1,"qol.picture.temperature","Temperature",true},
    {2,"patches.DepthBlur.quantidade","Blur amount",false}, {7,"patches.AmbientOcclusion.forca","Strength",false}, {10,"patches.Looks.mix","Strength",false},
};
// A row of Shadows, as its page shows it
std::string ShadowText(const CardRow& row, const toml::table& state) {
    const auto v=state["patches"][SunShadows::kName][row.key];
    if(const auto* on=v.as_boolean()) return I18n::Tr(on->get()?"On":"Off");
    if(const auto* name=v.as_string()) return name->get()=="game"?I18n::Tr(std::string_view(row.key)=="reach"?"Game":"Game setting"):name->get()=="far"?I18n::Tr("Far"):name->get()=="veryFar"?I18n::Tr("Very far"):name->get();
    return std::format("{:.0f}%",100.0*v.value_or(0.0));
}
PartNote NotePart(int part, const toml::table& now, const toml::table& next) {
    PartNote note;
    std::vector<std::string> paths;
    PresetDiff(now,next,paths,1000);
    const auto drop=[&](std::string_view path) {return std::erase_if(paths,[&](const std::string& p) {return p==path;})>0;};
    const std::string from=part==5?std::string():PartValue(part,now,next), to=part==5?std::string():PartValue(part,next,now); // (Performance names its features)
    const bool ends=to==I18n::Tr("Off") || part==11 && to==I18n::Tr("The game's sky");
    if(part==11) note.style=next.at_path("patches.SkyLight.enabled").value_or(false)?next.at_path("patches.SkyLight.style").value_or(std::string("game")):"game";
    if(from!=to) {
        note.shown.push_back({{},from,to});
        // (what the value was made of)
        static constexpr const char* kIn[]={"patches.NightTerrainRelight.enabled","qol.picture.enabled","qol.picture.filters_enabled","qol.picture.filters.lut","qol.picture.filters.lut_file","patches.DepthBlur.enabled","patches.DepthBlur.focoAuto",
            "patches.EdgeSmoothing.enabled","patches.EdgeSmoothing.metodo","patches.EdgeSmoothing.qualidade","patches.EdgeSmoothing.qualidadeSmaa","patches.AmbientOcclusion.enabled","patches.AmbientOcclusion.qualidade",
            "patches.Looks.enabled","patches.Looks.preset","patches.SkyLight.enabled","patches.SkyLight.style","patches.SunShadows.enabled"};
        for(const char* path:kIn) drop(path);
        if(ends) return note; // (turned off: the rest is not seen)
        if(part==11) return note; // (another style, with its own edits)
        if(part==10) std::erase_if(paths,[](const std::string& p) {return p!="patches.Looks.mix" && p!="patches.Looks.onUi" && p!="patches.Looks.beforeColor";}); // (another look, with its own values)
    }
    if(part==0) { // Lighting balance: one choice that sets several values
        const auto name=[](const toml::table& t) {
            float v[NightLighting::kBalanceValues]; for(int i=0;i<NightLighting::kBalanceValues;++i) v[i]=float(t["patches"]["NightTerrainRelight"][NightLighting::kBalanceKeys[i]].value_or(-1.0));
            return NightLighting::BalanceName(v);
        };
        if(const char *a=name(now), *b=name(next); a!=b) {
            note.shown.push_back({I18n::Tr("Lighting balance"),I18n::Tr(a),I18n::Tr(b)});
            for(const char* key:NightLighting::kBalanceKeys) drop("patches.NightTerrainRelight."+std::string(key));
        }
    }
    for(const NamedSetting& s:kNamedSettings) {
        if(s.part!=part || std::find(paths.begin(),paths.end(),s.path)==paths.end()) continue;
        const auto text=[&](const toml::table& t) {const double v=100.0*t.at_path(s.path).value_or(0.0); return s.sign?std::format("{:+.0f}",v):std::format("{:.0f}%",v);};
        const std::string a=text(now), b=text(next);
        if(a!=b) note.shown.push_back({I18n::Tr(s.label),a,b}),drop(s.path); // (a change too small to read is one of the others)
    }
    if(part==12) for(const CardRow& row:kShadowRows) {
        const std::string a=ShadowText(row,now), b=ShadowText(row,next);
        if(a!=b && drop("patches.SunShadows."+std::string(row.key))) note.shown.push_back({I18n::Tr(row.label),a,b});
    }
    if(const auto* patches=next["patches"].as_table(); patches && (part==5 || part==0 || part==1)) // a part of several features: the ones switched
        for(const auto& [key,value]:*patches) {
            const std::string path="patches."+std::string(key.str())+".enabled";
            if(path=="patches.NightTerrainRelight.enabled" || !drop(path)) continue;
            const ApexPatch* patch=Find(std::string(key.str()).c_str());
            const bool on=value.as_table() && (*value.as_table())["enabled"].value_or(false);
            const auto* row=std::find_if(std::begin(kSwitchNames),std::end(kSwitchNames),[&](const SwitchName& n) {return key.str()==n.patch;});
            if(patch && patch->GetMetadata()) note.shown.push_back({I18n::Tr(row!=std::end(kSwitchNames)?row->label:patch->GetMetadata()->displayName.c_str()),I18n::Tr(on?"Off":"On"),I18n::Tr(on?"On":"Off")});
        }
    note.more=int(paths.size());
    return note;
}

// One line of words in two inks, cut at its room (nothing where not even the "…" fits): Text gives false when a piece did
// not fit whole
struct InkLine {
    ImDrawList* dl; float x, y, right;
    bool Text(std::string_view t, unsigned rgb) {
        const float w=ImGui::CalcTextSize(t.data(),t.data()+t.size()).x;
        if(x+w<=right) {dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(rgb)),t.data(),t.data()+t.size()); x+=w; return true;}
        if(x+ImGui::CalcTextSize("\xE2\x80\xA6").x>right) {x=right; return false;}
        std::string f; ApexUi::FitClosedText(t,right-x,f);
        dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(rgb)),f.c_str()); x=right;
        return false;
    }
    static float ArrowW() {return 24.0f*ApexUi::Unit();}
    void Arrow() {
        const float u=ApexUi::Unit(), s=12.0f*u;
        if(x+ArrowW()<=right) ApexUi::DrawIcon(dl,IconId::ArrowRight,ImVec2(x+6.0f*u,y+(ImGui::GetTextLineHeight()-s)*0.5f),s,ImGui::GetColorU32(Col(VioletTheme::kTextMuted)));
        x+=ArrowW();
    }
};
std::string NoteText(const PartNote& note) { // the whole of it, for the tooltip
    std::string s;
    for(const auto& c:note.shown) {
        const bool back=note.back && !c.from.empty();
        const std::string &value=back?c.from:c.to, &now=back?c.to:c.from;
        s+=(s.empty()?"":"\n")+(c.label.empty()?std::string():c.label+": ")+value+(now.empty()?"":" ("+I18n::Trf("now {}",now)+")");
    }
    if(note.more) s+=(s.empty()?"":"\n")+(note.shown.empty()?PartsCount(note.more,"1 setting changes","{} settings change"):PartsCount(note.more,"and 1 more setting","and {} more settings"));
    return s;
}
// What a part changes, in one line: as many changes as it holds with the count of the others, else how many there are. The
// only change always tells its new value whole; without the room the old value is left out, then its name is cut. true:
// something was left out (the tooltip has it)
bool DrawNote(InkLine line, const PartNote& note) {
    const auto wide=[](const std::string& s) {return ImGui::CalcTextSize(s.c_str()).x;};
    const auto width=[&](const PartNote::Change& c) {return (c.label.empty()?0.0f:wide(c.label+" "))+wide(c.from)+wide(c.to)+InkLine::ArrowW();};
    const std::string dot=" \xC2\xB7 ";
    const auto others=[&](int n) {return dot+PartsCount(n,"and 1 more setting","and {} more settings");};
    int left=note.more+int(note.shown.size()); bool first=true;
    for(const auto& c:note.shown) {
        const bool fits=line.x+(first?0.0f:wide(dot))+width(c)+(left>1?wide(others(left-1)):0.0f)<=line.right;
        if(!fits && (!first || left>1)) break;
        if(!fits) {
            const float value=(c.label.empty()?0.0f:InkLine::ArrowW())+wide(c.to);
            if(!c.label.empty() && line.x+value<line.right) {
                InkLine label=line; label.right-=value;
                label.Text(c.label,VioletTheme::kTextSoft);
                line.x=std::min(label.x,label.right); line.Arrow();
            }
            line.Text(c.to,VioletTheme::kAccentText);
            return true;
        }
        if(!first) line.Text(dot,VioletTheme::kTextMuted);
        if(!c.label.empty()) line.Text(c.label+" ",VioletTheme::kTextSoft);
        line.Text(c.from,VioletTheme::kTextMuted);
        line.Arrow();
        line.Text(c.to,VioletTheme::kAccentText);
        first=false; --left;
    }
    if(!left) return false;
    return !line.Text(first?PartsCount(left,"1 setting changes","{} settings change"):others(left),VioletTheme::kTextMuted) || left>note.more;
}

constexpr unsigned kPartSky=1u<<11;
constexpr float kPartsInset=ApexUi::kSpace2; // the rows' hover fill: as far from the card's top and bottom as from its sides
// The rows of the parts in `which` (last: the card ends with them): icon, name, one line, a switch. notes: what each changes (null: what `state` has)
void PartRows(const char* id, unsigned* parts, unsigned which, const PartNote* notes, const toml::table& state, bool switches, bool last=false) {
    ImGui::PushID(id);
    const float u=ApexUi::Unit(), lead=ApexUi::IconColumn(); // (their icons stand in the card's icon column)
    if(lead>0.0f) ImGui::Unindent(lead);
    const float width=ImGui::GetContentRegionAvail().x, lineH=ImGui::GetTextLineHeight(), smallH=ApexUi::SmallLineHeight();
    const float height=std::round(lineH+ApexUi::kLineGap*u+smallH+ApexUi::kSpace4*u); // (a card row's pitch)
    const ImVec2 sw=ApexUi::ToggleSwitchSize();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing,0.0f);
    for(int index=0;index<IM_COUNTOF(kPartOrder);++index) {
        const int i=kPartOrder[index]; const unsigned bit=1u<<i;
        if(!(which&bit)) continue;
        ImGui::PushID(i);
        const ImVec2 p=ImGui::GetCursorScreenPos();
        const bool end=last && ![&] {for(int k=index+1;k<IM_COUNTOF(kPartOrder);++k) if(which>>kPartOrder[k]&1) return true; return false;}();
        const bool clicked=ImGui::InvisibleButton("##Part",ImVec2(width,end?height-ApexUi::Px(kPartsInset):height),switches?ImGuiButtonFlags_EnableNav:ImGuiButtonFlags_None);
        if(clicked && switches) *parts^=bit;
        const bool hovered=ImGui::IsItemHovered(), on=!switches || (*parts&bit);
        const ImGuiID key=ImGui::GetItemID();
        if(hovered && switches) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect,key);
        const float over=ApexUi::Fade(key,hovered && switches,VioletTheme::kMotionFast);
        ImDrawList* dl=ImGui::GetWindowDrawList();
        const float pad=ApexUi::Px(kPartsInset), is=ApexUi::kIconMedium*u, box=ApexUi::Px(ApexUi::kRowIconBox), x=p.x+box+ApexUi::Px(ApexUi::kSpace3), cy=p.y+height*0.5f;
        if(over>0.0f) dl->AddRectFilled(ImVec2(p.x-pad,p.y),ImVec2(p.x+width+pad,p.y+height),ImGui::GetColorU32(Col(VioletTheme::kText,ApexUi::kHoverAlpha*over)),VioletTheme::kRadiusControl*u);
        ApexUi::DrawIcon(dl,kPartIcons[index],ImVec2(p.x+(box-is)*0.5f,cy-is*0.5f),is,ImGui::GetColorU32(Col(on?VioletTheme::kTextSoft:VioletTheme::kTextMuted)));
        float right=p.x+width-(switches?sw.x+ApexUi::kSpace4*u:0.0f);
        if(switches) ApexUi::DrawSwitch(dl,ImVec2(p.x+width-sw.x,cy-sw.y*0.5f),key+1,on,over);
        const PartNote* note=notes?&notes[i]:nullptr;
        if(note && i==11 && on && !note->style.empty() && width>380.0f*u) { // Atmosphere: the day now, and the one it brings
            const float r=15.0f*u, gap=ApexUi::kSpace5*u; // (as tall as the row's words)
            const ImVec2 b(right-r,cy), a(b.x-2.0f*r-gap,cy);
            SkyLight::DrawStyleDial(a.x,a.y,r);
            SkyLight::DrawDialOf(note->style,b.x,b.y,r);
            const float s=ApexUi::kIconSmall*u; ApexUi::DrawIcon(dl,IconId::ArrowRight,ImVec2((a.x+b.x-s)*0.5f,cy-s*0.5f),s,ImGui::GetColorU32(Col(VioletTheme::kTextMuted)));
            right=a.x-r-ApexUi::kSpace3*u;
        } else if(!note && i==11 && on) {
            const float r=15.0f*u; const std::string style=state.at_path("patches.SkyLight.enabled").value_or(false)?state.at_path("patches.SkyLight.style").value_or(std::string("game")):"game";
            SkyLight::DrawDialOf(style,right-r,cy,r); right-=2.0f*r+ApexUi::kSpace3*u;
        }
        const std::string value=note?std::string():PartValue(i,state,g_profiles.now);
        const bool line=note || !value.empty() || !on;
        const float y=std::round(cy-(lineH+(line?smallH+ApexUi::kLineGap*u:0.0f))*0.5f);
        dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(on?VioletTheme::kText:VioletTheme::kTextMuted)),I18n::Tr(ApexConfig::ProfilePartName(i)));
        ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
        InkLine ink{dl,x,y+lineH+ApexUi::kLineGap*u,right}; bool cut=false;
        if(!on) ink.Text(I18n::Tr(note?"Stays as it is now":"Left out"),VioletTheme::kTextMuted);
        else if(!note) ink.Text(value,VioletTheme::kTextMuted);
        else if(note->shown.empty() && !note->more) ink.Text(I18n::Tr("Same as now"),VioletTheme::kTextMuted);
        else cut=DrawNote(ink,*note);
        ImGui::PopFont();
        if(note && on && hovered && (cut || note->shown.size()>1 || note->more)) ApexUi::Tooltip(NoteText(*note).c_str());
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    if(lead>0.0f) ImGui::Indent(lead);
    ImGui::PopID();
}
// The parts a preset leaves as they are, in one line (under: the ones it changes are over it, a hairline between them)
void StillRow(unsigned parts, bool under) {
    const float u=ApexUi::Unit(), lead=ApexUi::IconColumn(), is=ApexUi::kIconSmall*u, box=ApexUi::Px(ApexUi::kRowIconBox), words=box+ApexUi::Px(ApexUi::kSpace3);
    if(lead>0.0f) ImGui::Unindent(lead);
    const ImVec2 p=ImGui::GetCursorScreenPos();
    const float w=ImGui::GetContentRegionAvail().x, room=w-words;
    const std::string text=I18n::Trf("No change: {}",ProfilePartsText(parts));
    ImDrawList* dl=ImGui::GetWindowDrawList();
    float top=0.0f;
    if(under) { // (the last row's words end 8 over its foot: 12, the hairline from the words on, 12)
        const float line=p.y+ApexUi::Px(ApexUi::kSpace3-kPartsInset);
        dl->AddRectFilled(ImVec2(p.x+words,line),ImVec2(p.x+w,line+1.0f),ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
        top=line+1.0f+ApexUi::Px(ApexUi::kSpace3)-p.y;
    }
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    const float textH=ImGui::CalcTextSize(text.c_str(),nullptr,false,room).y, cy=p.y+top+ImGui::GetTextLineHeight()*0.5f; // (its mark beside the first line)
    ApexUi::DrawIcon(dl,IconId::Check,ImVec2(p.x+(box-is)*0.5f,cy-is*0.5f),is,ImGui::GetColorU32(Col(VioletTheme::kTextMuted)));
    dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(p.x+words,p.y+top),ImGui::GetColorU32(Col(VioletTheme::kTextMuted)),text.c_str(),nullptr,room);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(w,top+textH));
    if(lead>0.0f) ImGui::Indent(lead);
}
// The parts in one card: the ones that change with their switches, the unchanged ones in one line, the ones to ask for
// (shortcuts, capture, developer) folded under them. same: the parts equal to the setup now (notes only)
void PartsCard(const char* title, const char* subtitle, const PartNote* notes, unsigned same, const toml::table& state, bool switches=true, unsigned only=~0u) {
    auto& d=g_profiles.Now();
    if(ApexUi::BeginCard("##Parts")) {
        const unsigned main=PresetParts(d.available)&only, rows=notes?main&~same:switches?main:d.available&(main|kPartsExtra&only), still=main&~rows, extra=switches?d.available&kPartsExtra:0u;
        const bool none=notes && !rows && !(extra&d.parts&~same); // (nothing to choose: only what it holds)
        ApexUi::CardHeader(IconId::Layers,none?"What it holds":title,none?"Same as your setup now":subtitle,nullptr,nullptr);
        ApexUi::CardDivider();
        if(rows) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY()-ApexUi::Px(kPartsInset));
            PartRows("Main",&d.parts,rows,notes,state,switches,!still && !extra);
        }
        if(still) StillRow(still,rows!=0);
        if(extra) {
            const int on=std::popcount(d.parts&extra);
            if(ApexUi::BeginAdvanced("##Extras","Extras",on?I18n::Trf("{} included",on).c_str():I18n::Tr("Left out"),on>0)) {
                PartRows("Extra",&d.parts,extra,notes,state,true);
                ApexUi::EndAdvanced();
            }
        }
    }
    ApexUi::EndCard();
}

void ApplyProfileState(const std::string& name, const std::string& shown, const std::string& key, toml::table state, unsigned parts); // below, with the presets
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
            // (alone they are the dialog's: Tab, the arrows and Enter reach Cancel and Save; none of them makes a shortcut, as in Settings > Shortcuts)
            if (keys.Count() == 1 && (vk == VK_RETURN || vk == VK_TAB || vk == VK_BACK || vk == VK_DELETE || vk == VK_SPACE || (vk >= VK_LEFT && vk <= VK_DOWN))) return false;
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
        Captures::Notify(I18n::Trf("Could not load \"{}\"", shown), 4, Captures::NoteKind::Warning);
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

std::string ComboOwner(const KeyCombo& keys, const std::string& editing); // below, with the menu's own shortcuts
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
            const bool close = ApexUi::ModalHeader(IconId::Keyboard, "Preset shortcut", g_presetKeyEditingName.c_str());
            ApexUi::MutedText(I18n::Tr("Press the keys together, then choose Save"));
            ApexUi::Gap(ApexUi::kSpace3);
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
            // (a field that takes only keys: its edge lit while it listens, as a button of Settings > Shortcuts)
            const bool waiting = text.empty();
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + ImGui::GetContentRegionAvail().x, a.y + ImGui::GetFrameHeight());
            const char* shown = waiting ? I18n::Tr("Press the keys\xE2\x80\xA6") : text.c_str();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(a, b, ImGui::GetColorU32(Col(VioletTheme::kFieldBg)), VioletTheme::kRadiusControl * ApexUi::Unit());
            dl->AddRect(a, b, ImGui::GetColorU32(Col(g_presetKeyRecording.load() ? VioletTheme::kAccent : VioletTheme::kInputBorder)), VioletTheme::kRadiusControl * ApexUi::Unit(), 0, 1.0f);
            dl->AddText(ImVec2(std::round((a.x + b.x - ImGui::CalcTextSize(shown).x) * 0.5f), ApexUi::LabelTextY(shown, (a.y + b.y) * 0.5f)),
                        ImGui::GetColorU32(Col(waiting ? VioletTheme::kTextMuted : VioletTheme::kText)), shown);
            ImGui::Dummy(ImVec2(b.x - a.x, b.y - a.y));
            const std::string owner = ComboOwner(keys, g_presetKeyEditing);
            const bool conflict = !owner.empty() || Hotkeys::ComboReserved(keys);
            const bool typing = keys.TypingOnly();
            if (conflict) ApexUi::IconNote(IconId::TriangleAlert, owner.empty() ? "This shortcut is already in use" : I18n::Trf("Already used by: {}", owner).c_str());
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

const ProfileItem* PresetByKey(const std::string& key) {
    for(const auto& item:g_profiles.list) if(item.Key()==key) return &item;
    return nullptr;
}
const ProfileItem* OpenPreset() { return PresetByKey(g_profiles.open); } // the preset shown (null: gone)
std::string PresetShownName(const ProfileItem& item) { return item.builtin>=0?std::string(I18n::Tr(item.name.c_str())):item.name; }
// The preset the setup matches (the last applied first, else the one with the most parts), or null: the setup is in none.
// After a change to the last one applied, another takes its place only when it holds every part that one did
const ProfileItem* PresetInUse() {
    const ProfileItem *last=PresetByKey(g_profiles.appliedKey), *used=nullptr;
    if(last && last->applied) return last;
    const unsigned held=last?PresetParts(g_profiles.appliedParts):0;
    for(const auto& item:g_profiles.list) if(item.applied && !(held&~item.parts) && (!used || std::popcount(PresetParts(item.parts))>std::popcount(PresetParts(used->parts)))) used=&item;
    return used;
}
const ProfileItem* PresetChanged() { // the last one applied, changed since (null: in use as it is, or none)
    const ProfileItem* last=PresetByKey(g_profiles.appliedKey);
    return last && !PresetInUse()?last:nullptr;
}

// The name a saved or shared setup starts with (a translation too long for a name keeps the English one)
std::string DefaultShareName() {
    const std::string name=I18n::Tr("My setup");
    return ApexConfig::SanitizeProfileName(name)==name?name:"My setup";
}
std::string FreePresetName(const std::string& wanted, const char* fallback) { // the first name not taken
    std::string name=ApexConfig::SanitizeProfileName(wanted);
    if(name.empty()) name=fallback;
    const std::string base=name;
    for(unsigned n=2;ApexConfig::ProfileExists(name);++n) {
        const std::string suffix=" "+std::to_string(n); name=ApexConfig::CutProfileName(base,ApexConfig::kProfileNameMax-suffix.size())+suffix;
    }
    return name;
}
void SetDraft(ProfilesState::Draft& d, const std::string& name, IconId icon, unsigned available) {
    std::snprintf(d.name,sizeof d.name,"%s",name.c_str()); d.icon=icon;
    d.available=kDevToolsBuild?available:available&~ApexConfig::kPartDeveloper;
    d.parts=PresetParts(d.available);
}

// Another view at the right side. Nothing moves while a file dialog is open or a file is read: its answer belongs here
bool ShowPresetView(ProfilesState::Dialog dialog) {
    auto& s=g_profiles;
    if(g_profilePickerBusy) return false;
    g_search[0]='\0'; // (the list stays beside the results)
    s.dialog=dialog; s.scrollTop=true; s.renaming=false; s.message.clear();
    s.confirmDelete.clear(); s.confirmUpdate.clear(); s.confirmReplace.clear();
    s.matchedAt=-1.0; s.importStart=false;
    if(dialog!=ProfilesState::Save) s.returnTo.clear();
    g_notice.active=false;
    return true;
}
bool OpenPresetPage(const ProfileItem& item) {
    if(!ShowPresetView(ProfilesState::None)) return false;
    auto& s=g_profiles;
    s.open=item.Key(); s.detail=true;
    SetDraft(s.Now(),item.name,item.icon,item.parts);
    if(s.open==s.appliedKey && s.appliedParts) s.Now().parts&=s.appliedParts; // (the parts left out stay out)
    return true;
}
void StartPresetSave() {
    if(g_profiles.dialog==ProfilesState::Save) {g_profiles.focusName=true; g_search[0]='\0'; return;} // (what was typed stays)
    if(!ShowPresetView(ProfilesState::Save)) return;
    auto& s=g_profiles;
    SetDraft(s.Now(),FreePresetName(DefaultShareName(),"My setup"),IconId::Bookmark,ApexConfig::kProfilePartsAll&(ApexConfig::GetUi().developerMode?~0u:~ApexConfig::kPartDeveloper));
    s.focusName=true;
}
// The setup shared as it is now: captured again when a Share page stayed open behind another page
void RefreshShareState() {
    auto& s=g_profiles;
    if(!s.shareKey.empty()) return;
    s.exportState.clear(); ApexConfig::CaptureProfileState(s.exportState); s.myShaderFiles=-1;
}
void StartPresetShare(const ProfileItem* item) { // null: the setup now
    toml::table state; std::string error;
    if(item && !(item->builtin>=0?ApexPresets::Read(item->builtin,state,&error):ApexConfig::ReadProfile(item->name,state,&error))) {
        LOG_ERROR("[Profiles] Export source: "+error); g_profiles.message=I18n::Tr("Could not export the preset. Check the selected LUT and folder access."); return;
    }
    const std::string key=item?item->Key():std::string(), name=item?item->name:DefaultShareName();
    const IconId icon=item?item->icon:IconId::Bookmark;
    if(!ShowPresetView(ProfilesState::Export)) return;
    auto& s=g_profiles;
    FillColor(state);
    s.shareKey=key; s.exportState=std::move(state); s.withMyShaders=false; s.myShaderFiles=-1;
    RefreshShareState();
    SetDraft(s.Now(),name,icon,ApexConfig::ProfilePartsOf(s.exportState));
}

// Files on this PC that Import can open: lighting mods in Mods (the engine's own scan) and ReShade presets in the game's
// folder (read on a thread of their own, once a minute at most)
std::mutex g_foundLooksLock;
std::vector<std::pair<std::wstring,std::string>> g_foundLooks;
void FindLooks() {
    static double asked=-1000.0;
    if(ImGui::GetTime()-asked<60.0) return;
    asked=ImGui::GetTime();
    HookGuard::StartDetached("Presets: find ReShade presets",[] {
        auto found=Looks::FindReShadePresets();
        std::lock_guard<std::mutex> lock(g_foundLooksLock); g_foundLooks=std::move(found);
    });
}
void StartPresetImport() {
    if(ShowPresetView(ProfilesState::Import)) g_profiles.importStart=true,FindLooks();
}
void DiscardImport() {
    auto& s=g_profiles;
    s.importPath.clear(); s.imported={}; s.importSame=s.importNew=0;
    SkyLight::PreviewStyle({});
}
// Back from a task (or, in a narrow window, from a preset's page) to the presets
void ClosePresetFlow() {
    auto& s=g_profiles;
    const bool shared=s.dialog>=ProfilesState::Export && !s.shareKey.empty();
    const bool back=shared || !s.returnTo.empty();
    if(ShowPresetView(ProfilesState::None)) s.detail=back; // (to the page it was started from)
}

void ReadPresetList(ProfilesState& s); // below, with the list
void SaveProfileNow(std::string name) {
    auto& s=g_profiles;
    for(const auto& item:s.list) if(item.builtin<0 && ApexConfig::SameProfileName(item.name,name)) name=item.name; // (the preset replaced keeps its spelling, and so its shortcut)
    std::string err;
    const unsigned parts=s.Now().parts;
    if(!ApexConfig::SaveProfile(name,parts,&err,ApexUi::IconName(s.Now().icon))) {s.message=I18n::Trf("Could not save \"{}\"", name); s.confirmReplace.clear(); return;}
    if(PresetParts(parts)) s.appliedKey=name,s.appliedParts=parts; // (Shortcuts or Capture alone: never "in use")
    ReadPresetList(s);
    const std::string back=s.returnTo; const unsigned backParts=s.returnParts;
    if(const auto* item=back.empty()?nullptr:PresetByKey(back)) {if(OpenPresetPage(*item)) s.Now().parts=backParts;} // the setup is safe: on with the preset
    else if(const auto* item=PresetByKey(name)) OpenPresetPage(*item); else ShowPresetView(ProfilesState::None);
    ShowNotice(I18n::Trf("Saved \"{}\"",name));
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
    WakeApex();
    toml::table before;
    ApexConfig::CaptureFeatureState(before);
    const OwnState own = OwnState::Now();
    ApplyFeatureStateForgetting(state);
    LOG_INFO(std::format("[Menu] Profile loaded: {} (parts {:#x})", name, parts));
    ShowToast(I18n::Trf("{} applied", shown), std::move(before), "Profile loaded: " + name);
    g_toast.own.emplace(own, OwnState::Now());
    g_toast.hasPreset = true, g_toast.undoPresetKey = g_profiles.appliedKey, g_toast.undoPresetParts = g_profiles.appliedParts;
    g_profiles.message.clear();
    if (PresetParts(parts)) g_profiles.appliedKey = key, g_profiles.appliedParts = parts;
    g_profiles.matchedAt = -1.0;
}

void LoadProfileItem(const std::string& name, int builtin, unsigned parts) {
    toml::table state; std::string err;
    const std::string shown=builtin>=0?std::string(I18n::Tr(name.c_str())):name;
    if(builtin>=0?ApexPresets::Read(builtin,state,&err):ApexConfig::ReadProfile(name,state,&err)) ApplyProfileState(name,shown,builtin>=0?std::format("#builtin{}",builtin):name,std::move(state),parts);
    else g_profiles.message=I18n::Trf("Could not load \"{}\"", shown);
}
void LoadProfileItem(const ProfileItem& item, unsigned parts) { LoadProfileItem(item.name,item.builtin,parts); }

// Same parts, icon and shortcut (keyed by name); only the values change. The preset in use: only the parts applied, the
// ones left out keep what they held
void UpdatePreset(const ProfileItem& item) {
    auto& s=g_profiles;
    std::string error;
    const unsigned parts=item.Key()==s.appliedKey && !PresetInUse()?item.parts&s.appliedParts:item.parts;
    if(ApexConfig::UpdateProfile(item.name,parts,ApexUi::IconName(item.icon),&error)) {
        ShowNotice(I18n::Trf("Updated \"{}\"",item.name));
        if(PresetParts(parts)) s.appliedKey=item.Key(),s.appliedParts=parts;
        s.message.clear();
    } else s.message=I18n::Trf("Could not save \"{}\"", item.name);
    s.confirmUpdate.clear(); s.listDirty=true;
}
void DeletePreset(const ProfileItem& item) {
    auto& s=g_profiles;
    const std::string key=item.Key();
    std::string error;
    s.confirmDelete.clear(); s.listDirty=true;
    if(!ApexConfig::DeleteProfile(item.name,&error)) {s.message=I18n::Trf("Could not delete \"{}\"", item.name); return;}
    if(!PresetShortcut(key).Empty()) SetPresetShortcut(key,{}); // its shortcut goes with it
    ShowPresetView(ProfilesState::None); s.detail=false; s.open.clear();
    ShowNotice(I18n::Trf("Deleted \"{}\"",key));
}
void RenamePreset(const ProfileItem& item) { // the name and icon in the draft
    auto& s=g_profiles;
    const std::string name=ApexConfig::SanitizeProfileName(s.Now().name), key=item.Key();
    std::string error;
    if(!ApexConfig::RenameProfile(item.name,name,ApexUi::IconName(s.Now().icon),&error)) {s.message=I18n::Trf("Could not save \"{}\"", name); return;}
    if(name!=key) {
        if(const KeyCombo keys=PresetShortcut(key); !keys.Empty()) SetPresetShortcut(key,{}),SetPresetShortcut(name,keys);
        if(s.appliedKey==key) s.appliedKey=name;
        s.open=name;
    }
    s.renaming=false; s.message.clear(); s.listDirty=true;
    g_toast.active=false; // (it may give the old name)
    if(name!=key) ShowNotice(I18n::Trf("Renamed to {}",name)); else g_notice.active=false;
}

// What went wrong with a file, in the player's language
std::string ImportError(const std::string& error) {
    static const char* const kKnown[]={"This file is not a ReShade preset","This file is not a sky style","This file is not a Sims 3 package","This package has no sky or light settings",
                                       "This package could not be read","This ZIP file is damaged","This ZIP has no preset, ReShade preset or lighting mod"};
    for(const char* known:kKnown) if(error==known) return I18n::Tr(known);
    return I18n::Tr("This file could not be opened. Choose a preset, a ReShade preset or a lighting mod");
}
// The answer of the file dialog or of the thread reading a file
void TakePickedFile() {
    auto& s=g_profiles;
    std::optional<ProfilePickerResult> picked;
    {std::lock_guard<std::mutex> lock(g_profilePickerLock); picked=std::move(g_profilePickerResult); g_profilePickerResult.reset();}
    if(!picked) return;
    if(picked->read) {
        const std::string file=ApexUtil::ToUtf8(std::filesystem::path(picked->path).filename().wstring());
        s.readingPath.clear();
        if(FAILED(picked->status)) {LOG_ERROR("[Profiles] Import: "+picked->error); if(s.importPath.empty()) ShowPresetView(ProfilesState::Import); s.message=file+": "+ImportError(picked->error); return;}
        ShowPresetView(ProfilesState::Import);
        s.importPath=picked->path; s.imported=std::move(picked->import); s.downloadPacks=true;
        FillColor(s.imported.state);
        if(s.imported.kind==ApexConfig::ProfileImport::Kind::ReShade) { // the packs its effects come from
            toml::array packs; for(const auto& p:Looks::NeededPacksOf(s.imported.lookBytes)) packs.push_back(p);
            s.imported.state["patches"][Looks::kPatchName].as_table()->insert_or_assign("packs",std::move(packs));
        }
        SkyLight::PreviewStyle(s.imported.skyBytes);
        s.importNew=0;
        for(const unsigned part:{unsigned(ApexConfig::kPartColor),unsigned(ApexConfig::kPartShaders),kPartSky}) if(ApexConfig::ProfileImportFileDiffers(s.imported,part)) s.importNew|=part;
        const auto meta=s.imported.state["meta"];
        const std::string name=s.imported.kind==ApexConfig::ProfileImport::Kind::Apex?meta["profile"].value_or(std::string()):s.imported.name;
        SetDraft(s.Now(),FreePresetName(name,"Imported"),s.imported.kind==ApexConfig::ProfileImport::Kind::ReShade?IconId::SwatchBook:s.imported.kind==ApexConfig::ProfileImport::Kind::Lighting?IconId::Sun
                         :ApexUi::IconFromName(meta["icon"].value_or(std::string("bookmark"))),ApexConfig::ProfilePartsOf(s.imported.state));
        return;
    }
    if(picked->path.empty()) {
        if(FAILED(picked->status) && picked->status!=HRESULT_FROM_WIN32(ERROR_CANCELLED)) s.message=I18n::Tr("Could not open the file dialog");
        return;
    }
    s.message.clear();
    if(!picked->save) {ReadPresetFile(picked->path); return;}
    const auto& d=s.Now();
    auto state=s.exportState; ApexConfig::KeepProfileParts(state,d.parts);
    toml::table meta;
    meta.insert("profile",ApexConfig::SanitizeProfileName(d.name)); meta.insert("icon",ApexUi::IconName(d.icon));
    meta.insert("written_by",APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
    state.insert_or_assign("meta",std::move(meta));
    const bool withMyShaders=s.withMyShaders && (d.parts&ApexConfig::kPartShaders);
    const std::wstring extension=ApexConfig::ProfileUsesPackage(state,withMyShaders)?L".zip":L".toml";
    const auto& path=picked->path;
    std::string error;
    // Never change the destination after Windows has confirmed replacement.
    const bool matchingExtension=path.size()>=extension.size() && _wcsicmp(path.substr(path.size()-extension.size()).c_str(),extension.c_str())==0;
    if(matchingExtension && ApexConfig::ExportProfileFile(path,state,&error,withMyShaders)) {
        s.drafts[ProfilesState::Exported]=d; s.exportedPath=path; s.dialog=ProfilesState::Exported; s.scrollTop=true;
    } else {LOG_ERROR("[Profiles] Export: "+error); s.message=I18n::Tr("Could not export the preset. Check the selected LUT and folder access.");}
}

// The reviewed file goes to the list, applied too when asked
void ImportPresetNow(bool apply) {
    auto& s=g_profiles;
    const auto& d=s.Now();
    const auto name=ApexConfig::SanitizeProfileName(d.name);
    const unsigned parts=d.parts;
    std::string error;
    if(!ApexConfig::SaveImportedProfile(name,s.imported,parts,ApexUi::IconName(d.icon),&error)) {
        LOG_ERROR("[Profiles] Import save: "+error);
        if(error.starts_with(Looks::kShaderNameTaken)) s.message=I18n::Trf("Your Shaders folder already has a different {}. Rename or move it, then import again",error.substr(std::strlen(Looks::kShaderNameTaken)));
        else s.message=I18n::Tr("Could not save the imported preset");
        return;
    }
    // packs the preset's look needs that are not here: the same offer as after a look import
    if(parts&ApexConfig::kPartShaders) {
        const auto packs=ApexConfig::ProfilePacks(s.imported.state);
        if(s.downloadPacks) Looks::DownloadPresetPacks(Looks::MissingPresetPacks(packs));
        else Looks::OfferPresetPacks(name,packs);
    }
    DiscardImport();
    ReadPresetList(s);
    if(const auto* item=PresetByKey(name)) OpenPresetPage(*item); else ShowPresetView(ProfilesState::None);
    if(apply) LoadProfileItem(name,-1,parts);
    else ShowNotice(I18n::Trf("Added \"{}\"",name));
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
// A file in Explorer, selected in its folder
void ShowFileInFolder(const std::wstring& path) {
    HookGuard::StartDetached("Presets: show the exported file", [args=L"/select,\""+path+L"\""] {
        const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr,L"open",L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);
        if(SUCCEEDED(com)) CoUninitialize();
    });
}

void ReadPresetList(ProfilesState& s);
// The list compared with the setup now, twice a second at most. Shortcuts and Developer are left out (Apply leaves them
// unchecked); for the last applied preset only the parts that were applied count
void UpdatePresetMatches(ProfilesState& s) {
    const double now=ImGui::GetTime();
    if(s.matchedAt>=0.0 && now-s.matchedAt<(g_page==PageProfiles?0.5:2.0)) return;
    s.matchedAt=now; s.notesFor.clear();
    WIN32_FILE_ATTRIBUTE_DATA folder{}; // (a preset put in the folder, or taken out, outside the menu)
    if(GetFileAttributesExW(ApexConfig::ProfilesFolder().c_str(),GetFileExInfoStandard,&folder)) {
        const uint64_t time=uint64_t(folder.ftLastWriteTime.dwHighDateTime)<<32|folder.ftLastWriteTime.dwLowDateTime;
        if(std::exchange(s.folderTime,time)!=time) ReadPresetList(s),s.matchedAt=now;
    }
    s.now.clear(); ApexConfig::CaptureProfileState(s.now);
    for(auto& item:s.list) {
        item.same=0; item.changes=0;
        for(const auto& [bit,part]:item.byPart) if(PresetValuesMatch(s.now,part)) item.same|=bit;
        unsigned parts=PresetParts(item.parts);
        const bool last=item.Key()==s.appliedKey;
        if(last) parts&=s.appliedParts;
        item.applied=parts!=0 && !(parts&~item.same);
        if(!last || item.applied) continue;
        std::vector<std::string> paths;
        for(const auto& [bit,part]:item.byPart) {
            if(!(bit&parts&~item.same)) continue;
            PresetDiff(s.now,part,paths,1000);
            toml::table mine=s.now; ApexConfig::KeepProfileParts(mine,bit);
            const PartNote note=NotePart(std::countr_zero(bit),part,mine);
            item.changes+=std::max(1,int(note.shown.size())+note.more); // (as "What you changed" names them)
        }
        // log once what keeps it from matching (a setting that does not apply as saved)
        static std::string logged;
        if(!paths.empty() && logged!=s.appliedKey+paths[0]) {logged=s.appliedKey+paths[0]; LOG_INFO(std::format("[Menu] Preset {} differs from the current setup at {}",item.name,paths[0]));}
    }
}
// What the parts of the shown preset or file change (kept until the next comparison)
// back: the other way round, what the setup has that the preset does not (the preset in use, adjusted)
void UpdateNotes(const std::string& key, const toml::table& state, unsigned available, unsigned* same, bool back=false) {
    auto& s=g_profiles;
    if(s.notesFor==key) return;
    s.notesFor=key;
    for(int i:kPartOrder) {
        s.notes[i]={};
        if(!(available>>i&1)) continue;
        toml::table part=state; ApexConfig::KeepProfileParts(part,1u<<i);
        if(back) {
            toml::table now=s.now; ApexConfig::KeepProfileParts(now,1u<<i);
            s.notes[i]=NotePart(i,part,now); s.notes[i].style.clear(); s.notes[i].back=true;
        } else s.notes[i]=NotePart(i,s.now,part);
        if(same && s.importNew>>i&1 && s.notes[i].shown.empty() && !s.notes[i].more) { // the same name, another file
            const std::string name=PartValue(i,part,s.now); s.notes[i].shown.push_back({{},name,I18n::Trf("{} (from this file)",name)});
        }
        if(i==11 && s.dialog==ProfilesState::Import && !s.imported.skyBytes.empty() && s.notes[i].style.starts_with("file:")) s.notes[i].style=SkyLight::kPreviewStyle;
        if(same) {if(s.notes[i].shown.empty() && !s.notes[i].more) *same|=1u<<i; else *same&=~(1u<<i);}
    }
}

void ReadPresetList(ProfilesState& s) {
    s.list.clear();
    const auto split=[](ProfileItem& item) {
        FillColor(item.state);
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
    if(const auto* last=PresetByKey(s.appliedKey); !last || !(PresetParts(last->parts)&s.appliedParts)) s.appliedKey.clear(); // (gone, or without what was applied: a later one of its name is another)
    s.listDirty=false;
    s.matchedAt=-1.0;
}

std::string PresetWhole(const ProfileItem& item, unsigned missing) { // every part, or all but one: told apart by its Atmosphere
    std::string all=missing?I18n::Trf("All but {}",ProfilePartsText(missing)):I18n::Tr("All parts");
    if(!item.state.at_path("patches.SkyLight.enabled").value_or(false)) return all; // (alone, it breaks between its words)
    for(size_t i=0; (i=all.find(' ',i))!=std::string::npos; ++i) if(!i || all[i-1]!=',') all.replace(i,1,"\xC2\xA0"); // (a row's two lines break at the dot)
    return PartValue(11,item.state,item.state)+" \xC2\xB7 "+all;
}
std::string PresetAbout(const ProfileItem& item) {
    const unsigned parts=PresetParts(item.parts), missing=PresetParts(ApexConfig::kProfilePartsAll)&~parts;
    return item.builtin>=0?std::string(I18n::Tr(ApexPresets::Get(item.builtin).description)):!parts?(item.parts?ProfilePartsText(item.parts):std::string(I18n::Tr("Empty"))):std::popcount(missing)<2?PresetWhole(item,missing):ProfilePartsText(parts);
}
void EditPresetShortcut(const ProfileItem& item) { g_presetKeyEditing=item.Key(); g_presetKeyEditingName=PresetShownName(item); g_presetKeyOpenEditor=true; }

std::string BreakAtComma(std::string line) { // a row's two lines: "In use," and "1 change by you"
    for(size_t i=line.find(", ");i!=std::string::npos && (i=line.find(' ',i+2))!=std::string::npos;) line.replace(i,1,"\xC2\xA0");
    return line;
}

// One line of the list: its icon, name and what it is, and at the right end its key, or Apply while the pointer is on it
float PresetRowWords() { return ApexUi::Px(ApexUi::kSpace2)+ApexUi::Px(ApexUi::kRowIconBox)+ApexUi::Px(ApexUi::kSpace3); } // where its words start
struct PresetRowItem { std::string id; IconId icon; std::string name, line; bool selected=false, on=false, pending=false; std::string key; bool apply=false; };
struct PresetRowResult { bool clicked=false, apply=false, menu=false; };
// Its Apply: its word alone (a check here means in use), or its icon where the words of the rows need the room
float PresetApplyWidth(bool icon) {const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact); return icon?ImGui::GetFrameHeight():ApexUi::ButtonWidth("Apply",false);}
// The room of a row's name and line: beside what stands at its right end, and always beside its Apply, so that pointing at
// it moves nothing
float PresetRowRoom(const PresetRowItem& o, float width, bool icon) {
    const float u=ApexUi::Unit();
    float end=0.0f;
    if(o.on) end=VioletTheme::kControlIcon*u;
    else if(!o.key.empty()) {if(const std::string tag=ShortcutTag(o.key,width*0.4f); !tag.empty()) end=ApexUi::ChipSize(tag.c_str()).x;}
    if(o.apply) end=std::max(end,PresetApplyWidth(icon));
    return width-ApexUi::Px(ApexUi::kSpace2)-end-ApexUi::kSpace2*u-PresetRowWords();
}
int PresetRowLines(const PresetRowItem& o, float width, bool icon) { // the lines its line needs
    const float room=PresetRowRoom(o,width,icon); // (its Apply has the words' size, not the small one)
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    const int lines=int(ImGui::CalcTextSize(o.line.c_str(),nullptr,false,room).y/ImGui::GetTextLineHeight()+0.5f);
    ImGui::PopFont();
    return lines;
}
bool SquareButton(IconId icon, const char* label, ButtonKind kind); // below
// tall: with the room of a two-line row (one of its group needs it: the rows stay level); icon: how its Apply is shown
PresetRowResult PresetRow(const PresetRowItem& o, float width, bool tall, bool icon) {
    PresetRowResult result;
    const float u=ApexUi::Unit(), pad=ApexUi::Px(ApexUi::kSpace2), tile=ApexUi::Px(ApexUi::kRowIconBox);
    const float h=std::max(tile,tall?std::ceil(ImGui::GetTextLineHeight()+ApexUi::kLineGap*u+2.0f*ApexUi::SmallLineHeight()):0.0f)+2.0f*pad;
    ImGui::PushID(o.id.c_str());
    const ImVec2 p=ImGui::GetCursorScreenPos(), q(p.x+width,p.y+h);
    ImGui::SetNextItemAllowOverlap();
    result.clicked=ImGui::InvisibleButton("##Row",ImVec2(width,h),ImGuiButtonFlags_EnableNav);
    ApexUi::Tooltip(nullptr);
    const ImGuiID id=ImGui::GetItemID();
    static ImGuiID s_applyRow=0, s_apply=0; // the Apply drawn last: it stays while the keys are on it
    const auto& g=*ImGui::GetCurrentContext();
    const bool hovered=ImGui::IsItemHovered(), focused=ApexUi::HoverOrFocus() || (g.NavCursorVisible && s_applyRow==id && g.NavId==s_apply);
    const ImRect item=ImGui::GetCurrentContext()->LastItemData.Rect;
    const bool pointed=ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(p,q);
    result.menu=pointed && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if(hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over=ApexUi::Fade(id,hovered || (pointed && o.apply && ImGui::IsWindowHovered()),VioletTheme::kMotionFast), on=ApexUi::Fade(id+1,o.selected,VioletTheme::kMotionFast);
    ImDrawList* dl=ImGui::GetWindowDrawList();
    const float r=VioletTheme::kRadiusControl*u, cy=(p.y+q.y)*0.5f;
    if(const bool held=ImGui::IsItemActive(); (over>0.0f || held) && on<1.0f) dl->AddRectFilled(p,q,ApexUi::NavFill(over*(1.0f-on),held),r);
    if(on>0.0f) dl->AddRectFilled(p,q,ImGui::GetColorU32(Col(VioletTheme::kSelectedBg,on)),r);
    if(o.pending) dl->AddRect(p,q,ImGui::GetColorU32(Col(o.selected?VioletTheme::kAccentLine:VioletTheme::kInputBorder)),r);
    ImGui::RenderNavCursor(item,id); // (over the fills)
    const ImVec2 t(p.x+pad,std::round(cy-tile*0.5f));
    dl->AddRectFilled(t,ImVec2(t.x+tile,t.y+tile),ImGui::GetColorU32(Col(o.on?VioletTheme::kAccentSoft:VioletTheme::kFieldBg)),r);
    const float is=ApexUi::kIconMedium*u;
    ApexUi::DrawIcon(dl,o.icon,ImVec2(t.x+(tile-is)*0.5f,cy-is*0.5f),is,ImGui::GetColorU32(Col(o.on?VioletTheme::kAccentText:o.selected?VioletTheme::kText:VioletTheme::kTextSoft)));
    float right=q.x-pad;
    const bool act=o.apply && (pointed || focused);
    if(act) {} // (its Apply, below)
    else if(o.on) {const float cs=VioletTheme::kControlIcon*u; right-=cs; ApexUi::DrawIcon(dl,IconId::Check,ImVec2(right,cy-cs*0.5f),cs,ImGui::GetColorU32(Col(VioletTheme::kAccentText)));}
    else if(!o.key.empty()) {
        if(const std::string tag=ShortcutTag(o.key,width*0.4f); !tag.empty()) {
            const ImVec2 cs=ApexUi::ChipSize(tag.c_str());
            right-=cs.x;
            const ImVec2 a(right,std::floor(cy-cs.y*0.5f));
            dl->AddRectFilled(a,ImVec2(a.x+cs.x,a.y+cs.y),ImGui::GetColorU32(Col(VioletTheme::kFieldBg)),VioletTheme::kRadiusTag*u);
            dl->AddRect(a,ImVec2(a.x+cs.x,a.y+cs.y),ImGui::GetColorU32(Col(VioletTheme::kInputBorder)),VioletTheme::kRadiusTag*u);
            ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
            dl->AddText(ImVec2(a.x+(cs.x-ImGui::CalcTextSize(tag.c_str()).x)*0.5f,ApexUi::LabelTextY(tag,cy)),ImGui::GetColorU32(Col(VioletTheme::kTextSoft)),tag.c_str());
            ImGui::PopFont();
        }
    }
    const float x=p.x+PresetRowWords(), room=PresetRowRoom(o,width,icon), y2=ImGui::GetTextLineHeight()+ApexUi::kLineGap*u;
    const char *line=o.line.c_str(), *lineEnd=line+o.line.size();
    std::string f;
    const bool nameCut=ApexUi::FitClosedText(o.name,room,f);
    const ImU32 ink=ImGui::GetColorU32(Col(o.on?VioletTheme::kAccentText:VioletTheme::kTextMuted));
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    const float even=ApexUi::EvenWrap(line,room), smallH=ImGui::GetTextLineHeight(), all=ImGui::CalcTextSize(line,nullptr,false,even).y;
    const bool lineCut=all>2.5f*smallH; // (more than its two lines: the second ends in "…")
    const float lineH=lineCut?2.0f*smallH:all, y=std::round(cy-(y2+lineH)*0.5f);
    if(lineCut) {
        const char* rest=ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(),line,lineEnd,room);
        dl->AddText(ImVec2(x,y+y2),ink,line,rest);
        while(*rest==' ') ++rest;
        std::string second; ApexUi::FitClosedText(rest,room,second);
        dl->AddText(ImVec2(x,y+y2+smallH),ink,second.c_str());
    } else dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(x,y+y2),ink,line,lineEnd,even);
    ImGui::PopFont();
    dl->AddText(ImVec2(x,y),ImGui::GetColorU32(Col(VioletTheme::kText)),nameCut?f.c_str():o.name.c_str());
    if((nameCut || lineCut) && focused) ApexUi::ShowFullText(o.name+"\n"+o.line);
    if(act) {
        const float applyW=PresetApplyWidth(icon);
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        ImGui::SetCursorScreenPos(ImVec2(q.x-pad-applyW,std::round(cy-ImGui::GetFrameHeight()*0.5f)));
        result.apply=icon?SquareButton(IconId::Check,"Apply",ButtonKind::Secondary):ApexUi::TextButton("Apply");
        s_applyRow=id; s_apply=ImGui::GetItemID();
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width,h));
    return result;
}

void PresetListHeading(const char* text) {
    ImGui::Dummy(ImVec2(0.0f,ApexUi::Px(ApexUi::kSpace4)));
    ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX()+ApexUi::Px(ApexUi::kSpace2));
    ImGui::PushStyleColor(ImGuiCol_Text,Col(VioletTheme::kTextMuted));
    ImGui::TextUnformatted(I18n::Tr(text));
    ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f,ApexUi::Px(ApexUi::kSpace1)-ImGui::GetStyle().ItemSpacing.y));
}

// Saving and importing, over the list
std::string PickerWhy() { // while a file dialog is open or a file is being read
    if(!g_profilePickerBusy) return {};
    const auto& s=g_profiles;
    if(!s.readingPath.empty()) return I18n::Trf("Reading {}",ApexUtil::ToUtf8(std::filesystem::path(s.readingPath).filename().wstring()));
    return I18n::Tr(s.dialog==ProfilesState::Export?"Choose where to save it in the window that opened":"Choose the file in the window that opened");
}
void PresetListButtons(float w) {
    const float u=ApexUi::Unit(), gap=ApexUi::kSpace2*u;
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing,ApexUi::Px(ApexUi::kLineGap));
    ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
    {
        const float half=std::floor((w-gap)*0.5f), saveW=ApexUi::ButtonWidth("Save setup",true), importW=ApexUi::ButtonWidth("Import",true);
        const bool one=saveW<=half && importW<=half; // (equal halves, else each as wide as its words, else one under the other)
        const bool fits=one || saveW+importW+gap<=w;
        const auto button=[&](const char* label,IconId icon,float width) {
            ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding,ImGui::GetStyle().FramePadding.x+std::max(0.0f,(width-ApexUi::ButtonWidth(label,true))*0.5f));
            const bool hit=ApexUi::IconTextButton(label,icon);
            ImGui::PopStyleVar(); return hit;
        };
        if(button("Save setup",IconId::Save,one?half:fits?saveW:w)) StartPresetSave();
        if(fits) ImGui::SameLine(0.0f,gap); else ImGui::Dummy(ImVec2(0.0f,ApexUi::Px(ApexUi::kLineGap)));
        if(button("Import",IconId::Import,one?w-gap-half:fits?w-gap-saveW:w)) StartPresetImport();
    }
    ApexUi::EndGreyed();
    ImGui::PopStyleVar();
}
// The list: a file being looked at, the player's presets, Apex's
void PresetList(float w) {
    auto& s=g_profiles;
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing,ApexUi::Px(ApexUi::kLineGap));
    ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
    if(!s.importPath.empty()) {
        PresetListHeading("Opened file");
        const auto& d=s.drafts[ProfilesState::Import];
        const std::string name=d.name[0]?d.name:ApexUtil::ToUtf8(std::filesystem::path(s.importPath).filename().wstring());
        const PresetRowItem row{.id="##Opened",.icon=d.icon,.name=name,.line=I18n::Tr("Not added yet"),.selected=s.dialog==ProfilesState::Import && !s.importStart && g_presetsColumn,.pending=true};
        const auto r=PresetRow(row,w,PresetRowLines(row,w,false)>1,false);
        if(r.clicked && (s.dialog!=ProfilesState::Import || s.importStart)) ShowPresetView(ProfilesState::Import);
    }
    const auto keys=ApexConfig::GetUi().profileShortcuts;
    const ProfileItem *used=PresetInUse(), *changed=PresetChanged();
    const bool any=std::any_of(s.list.begin(),s.list.end(),[](const ProfileItem& item) {return item.builtin<0;});
    std::string then; int act=0; // (after the loop: what a click does may read the list again)
    std::vector<std::pair<const ProfileItem*,PresetRowItem>> groups[2]; // the player's, Apex's
    for(const bool mine:{true,false}) {
        auto& rows=groups[mine?0:1];
        if(mine && (!any || (!used && !changed))) // a setup in no preset: said here, one click from being kept
            rows.push_back({nullptr,{.id="##NotSaved",.icon=IconId::SlidersHorizontal,.name=I18n::Tr(used||changed?"No presets yet":"Your setup now"),.line=I18n::Tr(used||changed?"Save your setup to start":"Not saved yet"),
                                     .selected=s.dialog==ProfilesState::Save && g_presetsColumn,.pending=true}});
        for(const auto& item:s.list) {
            if((item.builtin<0)!=mine) continue;
            const std::string key=item.Key();
            const bool on=&item==used || &item==changed;
            const std::string line=&item==used?std::string(I18n::Tr("In use")):on?BreakAtComma(item.changes==1?std::string(I18n::Tr("In use, 1 change by you")):I18n::Trf("In use, {} changes by you",item.changes)):PresetAbout(item);
            const bool shown=s.open==key && (s.dialog==ProfilesState::None || (s.dialog>=ProfilesState::Export && s.shareKey==key)) && g_presetsColumn;
            rows.push_back({&item,{.id=key,.icon=item.icon,.name=PresetShownName(item),.line=line,.selected=shown,.on=on,.key=Hotkeys::ComboText(PresetShortcut(keys,key)),.apply=PresetParts(item.parts) && !Loading() && !item.applied}});
            if(auto& row=rows.back().second; PresetRowLines(row,w,true)>2) // (a phrase wider than the row breaks where it can)
                for(size_t i;(i=row.line.find("\xC2\xA0"))!=std::string::npos;) row.line.replace(i,2," ");
        }
    }
    const auto some=[](const auto& rows,auto&& test) {return std::any_of(rows.begin(),rows.end(),[&](const auto& row) {return test(row.second);});};
    const auto tight=[&](const PresetRowItem& row) {return row.apply && (ImGui::CalcTextSize(row.name.c_str()).x>PresetRowRoom(row,w,false) || PresetRowLines(row,w,false)>2);};
    const bool icon=some(groups[0],tight) || some(groups[1],tight);
    for(const bool mine:{true,false}) {
        const auto& rows=groups[mine?0:1];
        PresetListHeading(mine?"My presets":"Apex presets");
        const bool tall=some(rows,[&](const PresetRowItem& row) {return PresetRowLines(row,w,icon)>1;}); // (one line that takes two makes its whole group taller)
        for(const auto& [at,row]:rows) {
            if(at && row.selected) FocusIfAsked(Area::Column);
            const auto r=PresetRow(row,w,tall,icon);
            if(!at) {if(r.clicked) StartPresetSave(); continue;}
            const ProfileItem& item=*at; const std::string &key=row.id, &combo=row.key;
            const bool can=PresetParts(item.parts) && !Loading();
            if(r.clicked) then=key,act=1;
            if(r.apply) then=key,act=2;
            ImGui::PushID(key.c_str());
            if(r.menu) ImGui::OpenPopup("Actions");
            if(ApexUi::BeginActionMenu("Actions",row.name.c_str())) {
                {
                    const ApexUi::ControlSizeScope menu(ApexUi::ControlSize::Compact);
                    const auto entry=[&](const char* label,IconId icon,int what,bool enabled=true) {if(ApexUi::ActionMenuItem(label,icon,enabled)) then=key,act=what,ImGui::CloseCurrentPopup();};
                    ApexUi::PushWhyGreyed(StartingWhy());
                    entry("Apply",IconId::Check,2,can && (PresetParts(item.parts)&~item.same));
                    ApexUi::PopWhyGreyed();
                    entry(combo.empty()?"Set shortcut":"Change shortcut",IconId::Keyboard,3,item.parts!=0);
                    if(!combo.empty()) entry("Remove shortcut",IconId::X,4);
                    ApexUi::MenuSeparator();
                    entry("Share\xE2\x80\xA6",IconId::Share2,5);
                    if(mine) {entry("Rename",IconId::Pencil,6); entry("Update with your setup now",IconId::Save,7,item.parts!=0 && !(item.applied && item.Whole())); ApexUi::MenuSeparator(); entry("Delete",IconId::Trash2,8);}
                }
                ApexUi::EndActionMenu();
            }
            ImGui::PopID();
        }
    }
    ApexUi::EndGreyed();
    ImGui::PopStyleVar();
    if(const ProfileItem* found=act?PresetByKey(then):nullptr) {
        const ProfileItem item=*found;
        switch(act) {
        case 1: OpenPresetPage(item); break;
        case 2: LoadProfileItem(item,PresetParts(item.parts)); break;
        case 3: EditPresetShortcut(item); break;
        case 4: SetPresetShortcut(then,{}); break;
        case 5: if(OpenPresetPage(item)) StartPresetShare(&item); break;
        case 6: if(OpenPresetPage(item)) s.renaming=s.focusName=true; break;
        case 7: if(OpenPresetPage(item)) s.confirmUpdate=then; break;
        case 8: if(OpenPresetPage(item)) s.confirmDelete=then; break;
        }
    }
}
// The preset to show: the one chosen, else the one in use, else the first
void ChooseOpenPreset() {
    auto& s=g_profiles;
    if(s.list.empty() || OpenPreset()) return;
    const ProfileItem* item=PresetInUse();
    if(!item) item=PresetChanged();
    if(!item) item=&s.list[0];
    s.open=item->Key();
    auto& d=s.drafts[ProfilesState::None];
    SetDraft(d,item->name,item->icon,item->parts);
    if(s.open==s.appliedKey && s.appliedParts) d.parts&=s.appliedParts;
}
// ---- the right side ----
// A button that is only its icon, the words in its tooltip: as tall as the others
bool SquareButton(IconId icon, const char* label, ButtonKind kind) {
    const float fh=ImGui::GetFrameHeight();
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding,std::max(0.0f,(fh-ApexUi::ButtonWidth("",true)+2.0f*ImGui::GetStyle().FramePadding.x)*0.5f));
    const bool hit=ApexUi::IconTextButton("##Icon",icon,label,kind);
    ImGui::PopStyleVar();
    return hit;
}
void PresetTrouble() { // what went wrong, under the page's title
    if(g_profiles.message.empty()) return;
    ApexUi::IconNote(IconId::TriangleAlert,g_profiles.message.c_str(),VioletTheme::kError);
    ApexUi::CardGap();
}
// Its title: the way back (a narrow window), the icon, the name and one line; what can be done with it at the right
struct PresetAction { const char* id; const char* label; IconId icon; bool iconOnly; ButtonKind kind=ButtonKind::Secondary; };
int PresetHeader(IconId icon, const std::string& title, const std::string& line, bool accent, std::initializer_list<PresetAction> actions) {
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary); // (as every page's title line)
    const float u=ApexUi::Unit(), side=ApexUi::Px(ApexUi::kPageTile), mark=ApexUi::Px(ApexUi::kPageMark), gap=ApexUi::Px(ApexUi::kSpace2), w=ImGui::GetContentRegionAvail().x;
    const ImVec2 p=ImGui::GetCursorScreenPos();
    const float fh=ImGui::GetFrameHeight(), x=p.x+mark;
    int hit=-1;
    ImDrawList* dl=ImGui::GetWindowDrawList();
    // the actions, from the right; their words go when the title needs the room; with too little of it even so, they go under
    // the words
    const auto total=[&](bool words) {float t=0.0f; for(const auto& a:actions) t+=(t>0.0f?gap:0.0f)+(a.iconOnly || !words?fh:ApexUi::ButtonWidth(a.label,true)); return t;};
    const float iconsW=total(false), wordsW=total(true); // (in the buttons' font, before the title's)
    ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kPageTitleScale);
    const float titleW=ImGui::CalcTextSize(title.c_str()).x;
    const bool under=actions.size() && p.x+w-iconsW-ApexUi::kSpace3*u-x<std::min(titleW,160.0f*u);
    const bool words=x+(under?0.0f:std::min(titleW,200.0f*u)+ApexUi::kSpace4*u)+wordsW<=p.x+w;
    const float actionsW=words?wordsW:iconsW, right=p.x+w-(actionsW>0.0f && !under?actionsW+ApexUi::kSpace3*u:0.0f), room=std::max(right-x,1.0f);
    const float titleWrap=ApexUi::EvenWrap(title.c_str(),room), titleH=ImGui::CalcTextSize(title.c_str(),nullptr,false,titleWrap).y; // (both wrap, as every page's)
    ImGui::PopFont();
    const float lineWrap=ApexUi::EvenWrap(line.c_str(),room), lineH=line.empty()?0.0f:ApexUi::kLineGap*u+ImGui::CalcTextSize(line.c_str(),nullptr,false,lineWrap).y;
    const float h=std::max(side,titleH+lineH), cy=p.y+std::floor(h*0.5f), y=std::round(cy-(titleH+lineH)*0.5f), ty=std::round(cy-side*0.5f);
    ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
    if(!g_presetsColumn) { // the way back in its icon's place
        ImGui::SetCursorScreenPos(ImVec2(p.x,ty));
        if(ApexUi::HeaderSquare("##Back",IconId::ArrowLeft,"Back to your presets",false,nullptr,ApexUi::kPageTile)) ClosePresetFlow();
    } else {
        dl->AddRectFilled(ImVec2(p.x,ty),ImVec2(p.x+side,ty+side),ImGui::GetColorU32(Col(VioletTheme::kAccentSoft)),VioletTheme::kRadiusCard*u);
        const float is=ApexUi::kIconPage*u;
        ApexUi::DrawIcon(dl,icon,ImVec2(p.x+(side-is)*0.5f,ty+(side-is)*0.5f),is,ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
    }
    ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kPageTitleScale);
    dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(x,y),ImGui::GetColorU32(Col(VioletTheme::kText)),title.c_str(),nullptr,titleWrap);
    ImGui::PopFont();
    dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(x,y+titleH+ApexUi::kLineGap*u),ImGui::GetColorU32(Col(accent?VioletTheme::kAccentText:VioletTheme::kTextMuted)),line.c_str(),nullptr,lineWrap);
    float ax=under?x:p.x+w-actionsW; int n=0;
    const float ay=under?p.y+h+ApexUi::Px(ApexUi::kSpace3):std::round(cy-fh*0.5f);
    const int keyboard=std::exchange(g_profiles.focusAction,-1);
    for(const auto& a:actions) {
        ImGui::SetCursorScreenPos(ImVec2(ax,ay));
        if(n==keyboard) ImGui::SetKeyboardFocusHere();
        ImGui::PushID(a.id);
        if(a.iconOnly || !words) {if(ApexUi::HeaderSquare("##Icon",a.icon,a.label)) hit=n; ax+=fh+gap;}
        else {if(ApexUi::IconTextButton(a.label,a.icon,nullptr,a.kind)) hit=n; ax+=ApexUi::ButtonWidth(a.label,true)+gap;}
        ImGui::PopID(); ++n;
    }
    ApexUi::EndGreyed();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w,under?ay+fh-p.y:h));
    ImGui::Dummy(ImVec2(0.0f,std::max(0.0f,ApexUi::kSpace4*u-2.0f*ImGui::GetStyle().ItemSpacing.y)));
    PresetTrouble();
    return hit;
}

// A preset's icon and name to edit in one line (Enter: true); the icons open under their button
bool PresetNameRow(const char* error) {
    auto& s=g_profiles; auto& d=s.Now();
    const float u=ApexUi::Unit();
    bool enter=false;
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        const float h=ImGui::GetFrameHeight(), w=ImGui::GetContentRegionAvail().x, pick=58.0f*u;
        const ImVec2 p=ImGui::GetCursorScreenPos();
        if(ImGui::InvisibleButton("##Icon",ImVec2(pick,h),ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup("##Icons");
        const bool open=ImGui::IsPopupOpen("##Icons"), hovered=ImGui::IsItemHovered();
        ApexUi::Tooltip("Change the icon");
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect,ImGui::GetItemID());
        if(hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImDrawList* dl=ImGui::GetWindowDrawList();
        const float r=VioletTheme::kRadiusControl*u, cy=p.y+h*0.5f, is=ApexUi::kIconMedium*u, cs=ApexUi::kIconSmall*u;
        dl->AddRectFilled(p,ImVec2(p.x+pick,p.y+h),ImGui::GetColorU32(Col(VioletTheme::kAccentSoft)),r);
        dl->AddRect(p,ImVec2(p.x+pick,p.y+h),ImGui::GetColorU32(Col(hovered||open?VioletTheme::kAccentLine:VioletTheme::kInputBorder)),r);
        ApexUi::DrawIcon(dl,d.icon,ImVec2(p.x+11.0f*u,cy-is*0.5f),is,ImGui::GetColorU32(Col(VioletTheme::kAccentText)));
        ApexUi::DrawIcon(dl,IconId::ChevronDown,ImVec2(p.x+pick-9.0f*u-cs,cy-cs*0.5f),cs,ImGui::GetColorU32(Col(VioletTheme::kTextMuted)));
        ImGui::SetCursorScreenPos(ImVec2(p.x+pick+ApexUi::kSpace2*u,p.y));
        ImGui::SetNextItemWidth(w-pick-ApexUi::kSpace2*u);
        const bool focus=std::exchange(s.focusName,false);
        if(focus) ImGui::ActivateItemByID(ImGui::GetID("##Name")); // (SetKeyboardFocusHere is dropped when the bar, drawn after the page, holds the focus)
        enter=ApexUi::NameField("##Name","Preset name",d.name,sizeof d.name,-1.0f,ImGuiInputTextFlags_AutoSelectAll|ImGuiInputTextFlags_EnterReturnsTrue,ProfileNameFilter);
        if(focus) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        static constexpr IconId choices[]={
            IconId::House, IconId::Armchair, IconId::Fence, IconId::LandPlot, IconId::Trees, IconId::Flower2, IconId::Leaf, IconId::Cat, IconId::Dog, IconId::UserRound,
            IconId::Heart, IconId::Coffee, IconId::Music, IconId::Sun, IconId::Moon, IconId::Cloud, IconId::Snowflake, IconId::Droplet, IconId::Camera, IconId::Image,
            IconId::Palette, IconId::SwatchBook, IconId::Lightbulb, IconId::Diamond, IconId::Bookmark, IconId::Skull, IconId::CloudMoon, IconId::Star, IconId::SunMedium, IconId::Sparkles,
            IconId::Flame, IconId::Bed, IconId::Sofa, IconId::Bath, IconId::Lamp, IconId::LampCeiling, IconId::Waves, IconId::Rainbow, IconId::ChefHat, IconId::Utensils,
            IconId::Cake, IconId::Wine, IconId::Gift, IconId::Baby, IconId::Users, IconId::Shirt, IconId::PawPrint, IconId::Fish, IconId::Sprout, IconId::Guitar,
            IconId::BookOpen, IconId::Briefcase, IconId::GraduationCap, IconId::Car, IconId::PartyPopper, IconId::TreePalm, IconId::Tent, IconId::Sunset, IconId::CloudRain, IconId::Crown};
        const int cols=std::clamp(int((ImGui::GetWindowPos().x+ImGui::GetWindowWidth()-ApexUi::kSpace2*u-p.x-2.0f*ApexUi::kSpace3*u+2.0f*u)/(36.0f*u)),6,10); // (inside the menu)
        const float iconsH=((IM_COUNTOF(choices)+cols-1)/cols*36.0f-2.0f+2.0f*ApexUi::kSpace3)*u; // (all on the screen: over the field where there is no room under it)
        ImGui::SetNextWindowPos(ImVec2(p.x,std::max(0.0f,std::min(p.y+h+4.0f*u,ImGui::GetIO().DisplaySize.y-iconsH-4.0f*u))));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(ApexUi::kSpace3*u,ApexUi::kSpace3*u));
        if(ImGui::BeginPopup("##Icons")) {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(2.0f*u,2.0f*u));
            for(int i=0;i<IM_COUNTOF(choices);++i) {
                if(i%cols) ImGui::SameLine();
                if(ApexUi::IconButton(ApexUi::IconName(choices[i]),choices[i],nullptr,d.icon==choices[i],34.0f)) {d.icon=choices[i]; ImGui::CloseCurrentPopup();}
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    if(error) ApexUi::Gap(ApexUi::kSpace2),ApexUi::IconNote(IconId::TriangleAlert,error,VioletTheme::kWarning);
    ImGui::Dummy(ImVec2(0.0f,std::max(0.0f,ApexUi::kSpace4*u-2.0f*ImGui::GetStyle().ItemSpacing.y)));
    return enter;
}
bool NameTaken(const std::string& name, const std::string& own={}) { return !name.empty() && !ApexConfig::SameProfileName(name,own) && ApexConfig::ProfileExists(name); }

// A preset: what it would change part by part, then its key and keeping it up to date
void PresetPage(const ProfileItem& item) {
    auto& s=g_profiles;
    const std::string key=item.Key(), shown=PresetShownName(item);
    const bool mine=item.builtin<0;
    if(mine && s.renaming) {
        const std::string name=ApexConfig::SanitizeProfileName(s.Now().name);
        PresetHeader(IconId::Pencil,I18n::Tr("Rename preset"),shown,false,{});
        if(PresetNameRow(NameTaken(name,item.name)?"You already have a preset with this name: choose another":nullptr)) {
            if(!name.empty() && !NameTaken(name,item.name)) RenamePreset(item),s.focusAction=1; else s.focusName=true; // (refused: the field stays)
        }
        return;
    }
    const int n=std::popcount(PresetParts(item.parts)&~item.same);
    const ProfileItem* changed=PresetChanged();
    const std::string line=&item==PresetInUse()?std::string(I18n::Tr(item.Whole()?"In use":"In use, some parts left out")):&item==changed?PartsCount(item.changes,"In use, 1 change by you","In use, {} changes by you")
                           :!mine?PresetAbout(item):!item.parts?std::string(I18n::Tr("Empty")):!n?std::string(I18n::Tr("Same as your setup now")):PartsCount(n,"1 part is different from your setup","{} parts are different from your setup");
    const bool on=&item==PresetInUse() || &item==changed;
    const int hit=mine?PresetHeader(item.icon,shown,line,on,{{"share","Share",IconId::Share2,false},{"rename","Rename",IconId::Pencil,true},{"delete","Delete",IconId::Trash2,true}})
                      :PresetHeader(item.icon,shown,line,on,{{"share","Share",IconId::Share2,false}});
    if(hit==0) {StartPresetShare(&item); return;}
    if(hit==1) {SetDraft(s.Now(),item.name,item.icon,item.parts); s.renaming=s.focusName=true; s.confirmDelete.clear(); s.confirmUpdate.clear();}
    if(hit==2) s.confirmDelete=key,s.confirmUpdate.clear();
    Looks::OfferCard(); // after importing a preset whose look needs packs that are not here: Download or Not now
    const bool adjusted=&item==changed;
    UpdateNotes(key,item.state,s.Now().available,nullptr,adjusted);
    if(adjusted) PartsCard("What you changed","Compared with this preset",s.notes,item.same,item.state,false,s.appliedParts);
    else if(item.applied && item.Whole()) PartsCard("What it holds","All of it is in use now",nullptr,0,item.state,false);
    else if(item.parts) PartsCard("What changes","Turn off anything you want to keep as it is",s.notes,item.same,item.state);
    if(ApexUi::BeginCard("##Manage")) {
        ApexUi::OpenIconColumn();
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const float gap=ApexUi::kSpace2*ApexUi::Unit();
        const std::string keys=Hotkeys::ComboText(PresetShortcut(key));
        const char* set=keys.empty()?"Set":"Change";
        ImGui::BeginDisabled(!item.parts);
        ApexUi::SetNextRowMinHeight(ApexUi::Px(ApexUi::kRowIconBox)); // (alone in its card: as high as a header)
        if(ApexUi::BeginControlRow("Shortcut",keys.empty()?"Apply it with a key, even with the menu closed":keys.c_str(),ApexUi::ButtonWidth(set,true)+(keys.empty()?0.0f:ApexUi::ButtonWidth("Remove",true)+gap),IconId::Keyboard)) {
            if(!keys.empty()) {if(ApexUi::IconTextButton("Remove",IconId::X)) SetPresetShortcut(key,{}); ImGui::SameLine(0.0f,gap);}
            if(ApexUi::IconTextButton(set,IconId::Pencil)) EditPresetShortcut(item);
            ApexUi::EndControlRow();
        }
        if(mine && !(item.applied && item.Whole()) && !adjusted && ApexUi::BeginControlRow("Update with your setup now",PresetParts(ApexConfig::kProfilePartsAll)&~item.parts?"Only the parts it already has":"This preset then holds the game as you see it",ApexUi::ButtonWidth("Update",true),IconId::RefreshCw)) {
            if(ApexUi::IconTextButton("Update",IconId::Save)) s.confirmUpdate=key,s.confirmDelete.clear();
            ApexUi::EndControlRow();
        }
        ImGui::EndDisabled();
    }
    ApexUi::EndCard();
}

void SavePage() {
    auto& s=g_profiles; auto& d=s.Now();
    const int hit=PresetHeader(IconId::Save,I18n::Tr("Save your setup"),I18n::Tr("Keep how the game looks now, and come back to it any time"),false,{{"share","Share",IconId::Share2,false}});
    if(hit==0) { // with what was typed and chosen here
        const auto draft=d;
        StartPresetShare(nullptr);
        if(s.dialog==ProfilesState::Export) s.Now()=draft;
        return;
    }
    if(const ProfileItem* changed=PresetChanged(); changed && changed->builtin<0) { // the likelier wish: keep the changes where they were made
        const ProfileItem copy=*changed;
        if(ApexUi::NoteAction(IconId::Pencil,(copy.changes==1?I18n::Trf("You made 1 change to {}",copy.name):I18n::Trf("You made {} changes to {}",copy.changes,copy.name)).c_str(),"Update it",IconId::Save) && OpenPresetPage(copy)) {s.confirmUpdate=copy.name; return;}
        ApexUi::CardGap();
    }
    const std::string name=ApexConfig::SanitizeProfileName(d.name);
    if(PresetNameRow(NameTaken(name)?"You already have a preset with this name; saving replaces it":nullptr)) {
        if(name.empty()) s.focusName=true; // (refused: the field stays)
        else if(d.parts && NameTaken(name) && s.confirmReplace!=name) s.confirmReplace=name;
        else if(d.parts) {SaveProfileNow(name); s.focusAction=0; return;}
    }
    PartsCard("What to save","Applying it changes only these parts",nullptr,0,s.now);
}

// Import, nothing opened yet: what can be opened, the button, and what is already on this PC
void ImportStart() {
    auto& s=g_profiles;
    PresetHeader(IconId::Import,I18n::Tr("Import"),I18n::Tr("You see what a file changes before anything happens"),false,{});
    if(ApexUi::BeginCard("##Kinds")) {
        ApexUi::CardHeader(IconId::FileText,"What you can open","A ZIP with any of these works too",nullptr,nullptr);
        ApexUi::CardDivider();
        ApexUi::FactRow(IconId::Bookmark,"Apex presets",".toml");
        ApexUi::FactRow(IconId::SwatchBook,"ReShade presets",".ini");
        ApexUi::FactRow(IconId::Sun,"Lighting mods",".package, .apexsky");
        ApexUi::CardDivider();
        const std::string reading=ApexUtil::ToUtf8(std::filesystem::path(s.readingPath).filename().wstring());
        const std::string line=!reading.empty()?I18n::Trf("Reading {}",reading):g_profilePickerBusy?std::string(I18n::Tr("Choose the file in the window that opened")):std::string(I18n::Tr("From any folder on this PC"));
        if(ApexUi::BeginControlRow("Open a file",line.c_str(),ApexUi::ButtonWidth("Choose file\xE2\x80\xA6",true),IconId::FileSearch)) {
            ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
            if(ApexUi::IconTextButton("Choose file\xE2\x80\xA6",IconId::FolderOpen,nullptr,ButtonKind::Primary)) PickProfileFile(false,false,{});
            ApexUi::EndGreyed();
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();
    const auto mods=SkyLight::LightingModsInstalled();
    std::vector<std::pair<std::wstring,std::string>> looks;
    {std::lock_guard<std::mutex> lock(g_foundLooksLock); looks=g_foundLooks;}
    if(mods.empty() && looks.empty()) return;
    if(ApexUi::BeginCard("##Found")) {
        ApexUi::CardHeader(IconId::HardDrive,"Already on your PC","Found in the Mods folder and the game's folder",nullptr,nullptr);
        ApexUi::CardDivider();
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
        std::wstring open;
        const auto rows=[&](const auto& files,const char* what,IconId icon) {
            for(size_t i=0;i<files.size() && i<40;++i) {
                ImGui::PushID(what); ImGui::PushID(int(i));
                ApexUi::SetNextRowUntranslated();
                const std::string stem=FileStem(files[i].second);
                if(ApexUi::BeginControlRow(stem.c_str(),what,ApexUi::ButtonWidth("Open",true),icon)) {
                    if(ApexUi::IconTextButton("Open",IconId::FolderOpen)) open=files[i].first;
                    ApexUi::EndControlRow();
                }
                ImGui::PopID(); ImGui::PopID();
            }
        };
        rows(mods,"Lighting mod",IconId::Sun);
        rows(looks,"ReShade preset",IconId::SwatchBook);
        ApexUi::EndGreyed();
        if(!open.empty()) s.message.clear(),ReadPresetFile(open);
    }
    ApexUi::EndCard();
}
// Import, a file opened: what it is and what it changes
void ImportReview() {
    using Kind=ApexConfig::ProfileImport::Kind;
    auto& s=g_profiles; auto& d=s.Now(); const auto& in=s.imported;
    const std::string file=ApexUtil::ToUtf8(std::filesystem::path(s.importPath).filename().wstring());
    PresetHeader(IconId::Import,I18n::Tr(in.kind==Kind::ReShade?"ReShade preset":in.kind==Kind::Lighting?"Lighting mod":"Apex preset"),I18n::Tr("Not added yet"),true,{});
    const std::string name=ApexConfig::SanitizeProfileName(d.name);
    PresetNameRow(NameTaken(name)?"You already have a preset with this name: choose another":nullptr);
    UpdateNotes("#import",in.state,d.available,&s.importSame);
    PartsCard("What changes",in.kind==Kind::Apex?"Turn off anything you want to keep as it is":"The rest of your setup stays as it is",s.notes,s.importSame,in.state,in.kind==Kind::Apex);
    if(ApexUi::BeginCard("##File")) {
        ApexUi::OpenIconColumn();
        ApexUi::SetChangeReporting(false); // (choices of this page, not settings: no Undo toast)
        ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy());
        const std::string what=in.kind==Kind::ReShade?PartsCount(in.effects,"Turns on 1 effect","Turns on {} effects"):std::string(I18n::Tr("The file you opened"));
        ApexUi::SetNextRowUntranslated();
        if(ApexUi::BeginControlRow(file.c_str(),what.c_str(),ApexUi::ButtonWidth("Choose another",true),IconId::FileText)) {
            if(ApexUi::IconTextButton("Choose another",IconId::FolderOpen)) PickProfileFile(false,false,{});
            ApexUi::EndControlRow();
        }
        if(in.choices.size()>1) { // a ZIP with several: which one
            std::vector<const char*> names; for(const auto& c:in.choices) names.push_back(c.c_str());
            int at=in.choice;
            if(ApexUi::SelectRow("File in the ZIP",I18n::Trf("It has {} you can open",names.size()).c_str(),"##Choice",&at,names.data(),int(names.size())) && at!=in.choice) ReadPresetFile(s.importPath,at);
        }
        ApexUi::EndGreyed();
        if(in.kind==Kind::Apex) {
            std::string with; int n=0;
            const auto add=[&](bool has,const char* t) {if(has) with+=(with.empty()?"":", ")+std::string(I18n::Tr(t)),++n;};
            add(!in.lutBytes.empty(),"color file (LUT)"); add(!in.lookBytes.empty(),"ReShade look"); add(!in.skyBytes.empty(),"Atmosphere style"); add(!in.shaderFiles.empty(),"shader files");
            if(n) ApexUi::FactRow(IconId::Package,"Comes with its files",with.c_str());
        }
        if(!in.leftOut.empty()) ApexUi::FactRow(IconId::Info,"Not brought over",SkyLight::LeftOutText(in.leftOut).c_str());
        // shader packs the look needs: downloaded with it unless switched off
        std::string needs;
        if((d.parts&ApexConfig::kPartShaders) && !Looks::MissingPresetPacks(ApexConfig::ProfilePacks(in.state),&needs).empty())
            ApexUi::SwitchRow("Download the shader packs it needs",&s.downloadPacks,needs.c_str(),{},IconId::Download);
        ApexUi::SetChangeReporting(true);
    }
    ApexUi::EndCard();
}

// Share: what the file will hold besides the settings, and what kind of file it is
void ExportFileCard() {
    auto& s=g_profiles; const auto& d=s.Now();
    auto state=s.exportState; ApexConfig::KeepProfileParts(state,d.parts);
    if(s.myShaderFiles<0) s.myShaderFiles=int(ApexConfig::ProfileShaderFiles(s.exportState).size());
    const bool own=s.myShaderFiles>0 && (d.parts&ApexConfig::kPartShaders), lut=ApexConfig::ProfileUsesLut(state), look=ApexConfig::ProfileUsesLook(state), sky=ApexConfig::ProfileUsesSkyStyle(state);
    if(!own && !lut && !look && !sky) return;
    if(ApexUi::BeginCard("##File")) {
        ApexUi::CardHeader(IconId::Package,"Also in the file",nullptr,nullptr,nullptr);
        ApexUi::CardDivider();
        ApexUi::SetChangeReporting(false);
        if(lut) ApexUi::FactRow(IconId::Droplet,"The color file (LUT)",nullptr);
        if(look) ApexUi::FactRow(IconId::SwatchBook,"The ReShade look",nullptr);
        if(sky) ApexUi::FactRow(IconId::CloudSun,"The Atmosphere style",nullptr);
        // the player's own .fx files go in only when asked (shown when the look uses some)
        if(own) ApexUi::SwitchRow("My own shader files",&s.withMyShaders,s.myShaderFiles==1?I18n::Tr("1 .fx file this look uses"):I18n::Trf("{} .fx files this look uses",s.myShaderFiles).c_str(),{},IconId::FileCode);
        if((d.parts&ApexConfig::kPartShaders) && !ApexConfig::ProfilePacks(state).empty()) ApexUi::FactRow(IconId::Download,"Shader packs","Not in the file: Apex offers to download them on the other PC");
        ApexUi::SetChangeReporting(true);
    }
    ApexUi::EndCard();
}
void SharePage() {
    static int s_drawn=-10; // (back from another page or after a preset's key: the setup as it is now, not as it was)
    if(ImGui::GetFrameCount()-std::exchange(s_drawn,ImGui::GetFrameCount())>1) RefreshShareState();
    const ProfileItem* item=PresetByKey(g_profiles.shareKey);
    PresetHeader(IconId::Share2,item?I18n::Trf("Share {}",PresetShownName(*item)):std::string(I18n::Tr("Share your setup")),I18n::Tr("One file another player opens with Import"),false,{});
    ApexUi::BeginGreyed(g_profilePickerBusy,PickerWhy()); // (the open dialog was asked for this file)
    PresetNameRow(nullptr);
    PartsCard("What to share","The other player's remaining settings stay as they are",nullptr,0,g_profiles.exportState);
    ExportFileCard();
    ApexUi::EndGreyed();
}
void SharedPage() {
    auto& s=g_profiles;
    const std::string file=ApexUtil::ToUtf8(std::filesystem::path(s.exportedPath).filename().wstring());
    PresetHeader(IconId::Check,I18n::Tr("Ready to share"),I18n::Tr("Send this file to another player; they open it with Import"),false,{});
    if(ApexUi::BeginCard("##Done")) {
        ApexUi::OpenIconColumn();
        const std::string folder=ApexUtil::ToUtf8(std::filesystem::path(s.exportedPath).parent_path().wstring());
        ApexUi::SetNextRowUntranslated();
        if(ApexUi::BeginControlRow(file.c_str(),folder.c_str(),ApexUi::ButtonWidth("Show in folder",true),s.Now().icon)) {
            if(ApexUi::IconTextButton("Show in folder",IconId::FolderOpen,nullptr,ButtonKind::Primary)) ShowFileInFolder(s.exportedPath);
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();
}

constexpr float kLowWindow = 460.0f;  // a lower window: the section bar scrolls with the page, no version, no subtitles; its bars stay one line
// The bar at the bottom: what is about to happen at the left (and what to know about it), the actions at the right. Every
// question (replace, update, delete) is asked here too. The menu's frame draws it (the page above it scrolls on its own),
// pad: from its sides to the page's column; returns its height
float PresetsFooter(float left, float right, float bottom, float pad, bool shown) {
    auto& s=g_profiles; auto& d=s.Now();
    const float u=ApexUi::Unit();
    struct Button {const char* label; IconId icon; ButtonKind kind; bool enabled; int act;};
    std::vector<Button> buttons; // from the left; the last is the one that commits
    std::string text, small_, brief; // brief: the count alone, where the sentence has no room
    bool warn=false, question=false;
    static int s_drawn=-1; // (another page, the search or a closed menu in between: an open question is over; what was typed stays)
    if(const int frame=ImGui::GetFrameCount(); !shown || frame-s_drawn>1) s.confirmDelete.clear(),s.confirmUpdate.clear(),s.confirmReplace.clear();
    s_drawn=ImGui::GetFrameCount();
    enum {Cancel=1, Apply, Update, AskUpdate, Delete, SaveIt, Rename, ShareIt, Discard, Add, AddApply, Done, SaveNew, SaveFirst, UndoChanges};
    const auto name=ApexConfig::SanitizeProfileName(d.name);
    const int picked=std::popcount(d.parts);
    const ProfileItem* item=OpenPreset();
    unsigned kept=0; // the parts of the setup now that some preset holds
    for(const auto& other:s.list) kept|=other.same;
    const auto unsaved=[&](unsigned change) {return !PresetInUse() || (PresetParts(change)&~kept);};
    if(shown && (g_presetsColumn || s.detail || s.dialog!=ProfilesState::None)) switch(s.dialog) {
    case ProfilesState::None: {
        if(!item) break;
        if(s.confirmDelete==item->Key()) {
            text=I18n::Trf("Delete \"{}\"?",item->name); small_=I18n::Tr("This cannot be undone"); warn=question=true;
            buttons={{"Cancel",IconId::None,ButtonKind::Secondary,true,Cancel},{"Delete",IconId::Trash2,ButtonKind::Danger,true,Delete}};
        } else if(s.confirmUpdate==item->Key()) {
            text=I18n::Trf("Update \"{}\"?",item->name); small_=I18n::Tr("Its settings are replaced with your setup now"); warn=question=true;
            buttons={{"Cancel",IconId::None,ButtonKind::Secondary,true,Cancel},{"Update",IconId::Save,ButtonKind::Danger,true,Update}};
        } else if(s.renaming) {
            const bool taken=NameTaken(name,item->name);
            text=I18n::Tr(name.empty()?"Give it a name":taken?"Choose another name":"Its settings and shortcut stay the same"); warn=taken;
            buttons={{"Cancel",IconId::None,ButtonKind::Secondary,true,Cancel},{"Rename",IconId::Check,ButtonKind::Primary,!name.empty() && !taken,Rename}};
        } else if(const unsigned change=d.parts&~item->same; item->parts && (change || !item->applied)) {
            const int n=std::popcount(change);
            const bool changed=item==PresetChanged();
            text=!n?std::string(I18n::Tr("Nothing to change")):PartsCount(n,"1 part will change","{} parts will change");
            if(n) brief=PartsCount(n,"1 part","{} parts");
            small_=I18n::Tr(unsaved(change)?"Your setup now is not saved":"The others stay as they are");
            if(changed) { // applied, then adjusted: the changes stay in it, or go
                text=item->changes==1?std::string(I18n::Tr("You made 1 change")):I18n::Trf("You made {} changes",item->changes);
                brief=PartsCount(item->changes,"1 change","{} changes");
                small_=I18n::Tr(item->builtin<0?"Save it in this preset or undo it":"Undo it or save it as a preset of yours");
                buttons.push_back({"Undo",IconId::Undo2,ButtonKind::Secondary,!Loading(),UndoChanges});
                buttons.push_back({item->builtin<0?"Save changes":"Save as new",IconId::Save,ButtonKind::Primary,true,item->builtin<0?AskUpdate:SaveNew});
                break;
            }
            if(n && unsaved(change)) buttons.push_back({"Save my setup first",IconId::Save,ButtonKind::Secondary,true,SaveFirst});
            buttons.push_back({"Apply",IconId::Check,ButtonKind::Primary,n>0 && !Loading(),Apply});
        }
        break;
    }
    case ProfilesState::Save: {
        if(!s.confirmReplace.empty() && s.confirmReplace!=name) s.confirmReplace.clear();
        const bool ask=!s.confirmReplace.empty();
        text=ask?I18n::Trf("Replace your preset \"{}\"?",s.confirmReplace):!picked?std::string(I18n::Tr("Choose at least one part")):name.empty()?std::string(I18n::Tr("Give it a name")):PartsCount(picked,"1 part to save","{} parts to save");
        if(ask) small_=I18n::Tr("This cannot be undone"),warn=question=true;
        else if(picked && !name.empty()) brief=PartsCount(picked,"1 part","{} parts");
        buttons={{"Cancel",IconId::None,ButtonKind::Secondary,true,Cancel},{ask?"Replace":"Save preset",IconId::Save,ask?ButtonKind::Danger:ButtonKind::Primary,picked && !name.empty(),SaveIt}};
        break;
    }
    case ProfilesState::Import: {
        if(s.importPath.empty() || s.importStart) break;
        if(g_profilePickerBusy) {
            text=s.readingPath.empty()?std::string(I18n::Tr("Choose the file in the window that opened")):I18n::Trf("Reading {}",ApexUtil::ToUtf8(std::filesystem::path(s.readingPath).filename().wstring()));
            buttons={{"Add and apply",IconId::Check,ButtonKind::Primary,false,AddApply}};
            break;
        }
        const bool taken=NameTaken(name), can=picked && !name.empty() && !taken;
        const int n=std::popcount(d.parts&~s.importSame);
        text=!picked?std::string(I18n::Tr("Choose at least one part")):name.empty()?std::string(I18n::Tr("Give it a name")):taken?std::string(I18n::Tr("Choose another name"))
             :n?PartsCount(n,"1 part will change","{} parts will change"):std::string(I18n::Tr("Nothing to change"));
        warn=taken;
        if(n && !name.empty() && !taken) brief=PartsCount(n,"1 part","{} parts");
        if(picked && !n) { // (the setup has all of it: only keeping it is left)
            buttons={{"Discard",IconId::None,ButtonKind::Secondary,true,Discard},{"Add to my presets",IconId::Plus,ButtonKind::Primary,can,Add}};
            break;
        }
        small_=I18n::Tr(unsaved(d.parts&~s.importSame)?"Your setup now is not saved":"The others stay as they are");
        buttons={{"Discard",IconId::None,ButtonKind::Secondary,true,Discard},{"Add only",IconId::Plus,ButtonKind::Secondary,can,Add},{"Add and apply",IconId::Check,ButtonKind::Primary,can && !Loading(),AddApply}};
        break;
    }
    case ProfilesState::Export:
        text=g_profilePickerBusy?std::string(I18n::Tr("Choose where to save it in the window that opened")):!picked?std::string(I18n::Tr("Choose at least one part")):name.empty()?std::string(I18n::Tr("Give it a name")):PartsCount(picked,"1 part to share","{} parts to share");
        if(!g_profilePickerBusy && picked && !name.empty()) brief=PartsCount(picked,"1 part","{} parts");
        buttons={{"Cancel",IconId::None,ButtonKind::Secondary,!g_profilePickerBusy,Cancel},{"Save file\xE2\x80\xA6",IconId::Share2,ButtonKind::Primary,picked && !name.empty() && !g_profilePickerBusy,ShareIt}};
        break;
    case ProfilesState::Exported:
        text=name; small_=PartsCount(picked,"1 part","{} parts");
        buttons={{"Done",IconId::Check,ButtonKind::Secondary,true,Done}};
        break;
    default: break;
    }
    const bool has=!buttons.empty();
    static Question s_question;
    if(!shown) s_question.open=false; // (over with its page: the keyboard is elsewhere)
    const bool opened=s_question.Opens(question);
    const float t=ApexUi::Fade(ImGui::GetID("##PresetsFooter"),has,VioletTheme::kMotionBase);
    if(!has) return 0.0f;
    int act=0;
    float h=ApexUi::Px(ApexUi::kBottomBar);
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        const float gap=ApexUi::Px(ApexUi::kSpace2), end=right+1.0f-pad-ImGui::GetStyle().ScrollbarSize; // (the page's right edge: right leaves out the window's border)
        size_t tight=0; // the first ones that are their icon alone
        const auto width=[&](const Button& b) {return size_t(&b-buttons.data())<tight?ImGui::GetFrameHeight():ApexUi::ButtonWidth(b.label,b.icon!=IconId::None);};
        const auto all=[&] {float w=0.0f; for(const auto& b:buttons) w+=width(b)+(w>0.0f?gap:0.0f); return w;};
        const auto smallSize=[&](float wrap) {ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale); const ImVec2 v=ImGui::CalcTextSize(small_.c_str(),nullptr,false,wrap); ImGui::PopFont(); return v;};
        // the words and the buttons, side by side; else the words get lines of their own above the buttons. In a low window
        // only a question (or a problem) does: for a count the first buttons are their icons there, then the second line goes,
        // then it is told short; without the room for that either it gets its line too
        const std::string full=small_.empty()?text:text+"\n"+small_; // (its tooltip)
        const auto textW=[&] {return ImGui::CalcTextSize(text.c_str()).x;};
        const float space=end-left-pad, need=std::max(textW(),small_.empty()?0.0f:smallSize(-1.0f).x)+ApexUi::kSpace4*u;
        bool above=need+all()>space && (warn || ImGui::GetWindowHeight()>=kLowWindow*u), told=true; // (told: all of the words)
        float over=above?0.0f:need;
        if(!warn && buttons.size()>1 && buttons[0].act==Cancel && over+all()>space) buttons.erase(buttons.begin()); // (the way back is in the header too)
        while(tight+1<buttons.size() && over+all()>space) ++tight;
        if(over+all()>space) {
            const float room=space-all()-ApexUi::kSpace4*u;
            if(smallSize(-1.0f).x>room) small_.clear(),told=false;
            if(textW()>room) {
                if(!brief.empty()) text=brief,told=false;
                if(textW()>room) small_.clear(),above=true,over=0.0f,tight=0;
                while(tight+1<buttons.size() && over+all()>space) ++tight;
            }
        }
        const float textH=above?ImGui::CalcTextSize(text.c_str(),nullptr,false,space).y:0.0f, smallH=above && !small_.empty()?ApexUi::kLineGap*u+smallSize(space).y:0.0f;
        if(above) h=std::round(2.0f*ApexUi::Px(ApexUi::kSpace3)+textH+smallH+ApexUi::Px(ApexUi::kSpace3)+ImGui::GetFrameHeight());
        const float top=bottom-std::round(h*t);
        ImDrawList* dl=ImGui::GetWindowDrawList();
        ImGui::PushClipRect(ImVec2(left,top),ImVec2(right,bottom),true);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,ImGui::GetStyle().Alpha*t);
        dl->AddRectFilled(ImVec2(left,top),ImVec2(right,bottom),ImGui::GetColorU32(Col(VioletTheme::kCardBg)),ImGui::GetStyle().WindowRounding,ImDrawFlags_RoundCornersBottomRight);
        dl->AddRectFilled(ImVec2(left,top),ImVec2(right,top+1.0f),ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
        ImGui::PushID("PresetsFooter");
        float x=end-all();
        if(above) {
            const ImVec2 at(left+pad,top+ApexUi::Px(ApexUi::kSpace3));
            dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),at,ImGui::GetColorU32(Col(warn?VioletTheme::kWarning:VioletTheme::kTextSoft)),text.c_str(),nullptr,space);
            ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
            if(!small_.empty()) dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),ImVec2(at.x,at.y+textH+ApexUi::kLineGap*u),ImGui::GetColorU32(Col(VioletTheme::kTextMuted)),small_.c_str(),nullptr,space);
            ImGui::PopFont();
        } else {
            const float y2=ImGui::GetTextLineHeight()+ApexUi::kLineGap*u;
            const ImVec2 at(left+pad,small_.empty()?ApexUi::LabelTextY(text,top+h*0.5f):std::round(top+(h-y2-ApexUi::SmallLineHeight())*0.5f));
            dl->AddText(at,ImGui::GetColorU32(Col(warn?VioletTheme::kWarning:VioletTheme::kText)),text.c_str());
            ImGui::PushFont(nullptr,VioletTheme::BaseFontSize()*ApexUi::kSmallScale);
            if(!small_.empty()) dl->AddText(ImVec2(at.x,at.y+y2),ImGui::GetColorU32(Col(VioletTheme::kTextMuted)),small_.c_str());
            ImGui::PopFont();
        }
        if(!told && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(left+pad,top),above?ImVec2(end,top+ApexUi::Px(ApexUi::kSpace3)+textH):ImVec2(x,bottom))) ApexUi::ShowFullText(full);
        for(const auto& b:buttons) {
            ImGui::SetCursorScreenPos(ImVec2(x,above?top+h-ApexUi::Px(ApexUi::kSpace3)-ImGui::GetFrameHeight():std::round(top+(h-ImGui::GetFrameHeight())*0.5f)));
            ApexUi::BeginGreyed(!b.enabled,g_profilePickerBusy?PickerWhy():StartingWhy()); // (what a name or a part misses is in the words)
            ImGui::PushID(b.label);
            if(opened && b.act==Cancel) ImGui::SetKeyboardFocusHere();
            if(size_t(&b-buttons.data())<tight?SquareButton(b.icon==IconId::None?IconId::X:b.icon,b.label,b.kind):b.icon==IconId::None?ApexUi::TextButton(b.label,nullptr,b.kind):ApexUi::IconTextButton(b.label,b.icon,nullptr,b.kind)) act=b.act;
            ImGui::PopID();
            ApexUi::EndGreyed();
            x+=width(b)+gap;
        }
        ImGui::PopID();
        ImGui::PopStyleVar();
        ImGui::PopClipRect();
    }
    if(!act || (question && act!=Cancel && s_question.Early())) return std::round(h*t);
    const ProfileItem copy=item?*item:ProfileItem{}; // (the list may be read again)
    // done with the keyboard: its button goes, so the keys go on from the title line of what is shown then
    const auto next=[&](int action) {if(ImGui::GetCurrentContext()->NavCursorVisible) s.focusAction=action,s_question.asked=0;};
    switch(act) {
    case Cancel: if(!s.confirmReplace.empty()) s.confirmReplace.clear(),s.focusName=true; // (the question only: what was typed and chosen stays)
        else if(s.dialog==ProfilesState::None) s.confirmDelete.clear(),s.confirmUpdate.clear(),s.renaming=false,s.message.clear(); else ClosePresetFlow(); break;
    case Apply: LoadProfileItem(copy,d.parts); break;
    case Update: UpdatePreset(copy); next(0); break;
    case AskUpdate: s.confirmUpdate=copy.Key(); break;
    case Delete: DeletePreset(copy); next(0); break;
    case Rename: RenamePreset(copy); next(1); break;
    case UndoChanges: LoadProfileItem(copy,s.appliedParts); break;
    case SaveNew: StartPresetSave(); break;
    case SaveFirst: {
        const unsigned parts=d.parts;
        StartPresetSave(); s.returnTo=copy.Key(); s.returnParts=parts;
        break;
    }
    case SaveIt: if(NameTaken(name) && s.confirmReplace!=name) s.confirmReplace=name; else SaveProfileNow(name),next(0); break;
    case ShareIt: {
        RefreshShareState(); // (a preset's key may have changed the setup since the page opened)
        auto state=s.exportState; ApexConfig::KeepProfileParts(state,d.parts);
        PickProfileFile(true,ApexConfig::ProfileUsesPackage(state,s.withMyShaders && (d.parts&ApexConfig::kPartShaders)),name);
        break;
    }
    case Discard: DiscardImport(); s.drafts[ProfilesState::Import]={}; ClosePresetFlow(); break;
    case Add: ImportPresetNow(false); break;
    case AddApply: ImportPresetNow(true); break;
    case Done: ClosePresetFlow(); break;
    }
    return std::round(h*t);
}

// Home's first card: the Atmosphere style and the preset in use, each half with its own mark; a click opens its page
void NowTiles() {
    if (ApexUi::FilterActive()) return;
    auto& s = g_profiles;
    if (s.listDirty) ReadPresetList(s);
    UpdatePresetMatches(s);
    const ProfileItem *used = PresetInUse(), *shown = used ? used : PresetChanged();
    const float u = ApexUi::Unit(), pad = ApexUi::kSpace4 * u, width = ImGui::GetContentRegionAvail().x;
    const bool sky = SkyOn();
    const int changes = sky && SkyLight::StyleEdited() ? SkyLight::ChangeCount() : 0;
    const std::string style = sky ? SkyLight::StyleName() : std::string(I18n::Tr("The game's sky"));
    const std::string state = !sky ? I18n::Tr("Off") : !SkyLight::StyleEdited() ? I18n::Tr("In use") : changes == 0 ? I18n::Tr("Changed by you") : changes == 1 ? I18n::Tr("1 change by you") : I18n::Trf("{} changes by you", changes);
    const std::string preset = shown ? PresetShownName(*shown) : std::string(I18n::Tr("Your setup now")), kept = I18n::Tr(used ? "In use" : shown ? "Changed by you" : "Not saved yet");
    // beside each other only where the words of both fit, with the large marks only where they still do; else one under the
    // other
    const float end = ApexUi::Px(VioletTheme::kControlCompact);
    float words = 0.0f;
    const auto widest = [&](ImFont* font, float scale, std::initializer_list<const char*> texts) {
        ImGui::PushFont(font, VioletTheme::BaseFontSize() * scale);
        for (const char* t : texts) words = std::max(words, ImGui::CalcTextSize(t).x);
        ImGui::PopFont();
    };
    widest(nullptr, ApexUi::kSmallScale, {I18n::Tr("Atmosphere"), state.c_str(), I18n::Tr("Preset"), kept.c_str()});
    widest(VioletTheme::BoldFont(), ApexUi::kCardTitleScale, {style.c_str(), preset.c_str()});
    const auto beside = [&](float ring) { return words <= width * 0.5f - 3.0f * pad - 2.0f * ring * u - ApexUi::kSpace1 * u - end; };
    const bool two = width >= 440.0f * u && beside(24.0f), roomy = two && width >= 560.0f * u && beside(40.0f);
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
        const float cy = (p.y + q.y) * 0.5f, x = p.x + pad + 2.0f * r + pad, icon = ApexUi::kIconSmall * u, room = q.x - pad - end - ApexUi::kSpace1 * u - x;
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
        ApexUi::DrawIcon(dl, IconId::ChevronRight, ImVec2(q.x - pad - (end + icon) * 0.5f, cy - icon * 0.5f), icon, // (in the column of the pages' ends below)
                         ImGui::GetColorU32(Col(hovered ? VioletTheme::kText : VioletTheme::kTextMuted)));
        return clicked;
    };
    if (part(0, "##Style", "Atmosphere", style, state, [&](ImVec2 c) {
            if (sky) SkyLight::DrawStyleDial(c.x, c.y, r);
            else DrawPresetRing(c, r, IconId::CloudSun, 0, 0, false); // (off: no day of its own to show)
        }))
        Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub));
    if (part(1, "##Setup", "Preset", preset, kept, [&](ImVec2 c) {
            DrawPresetRing(c, r, shown ? shown->icon : IconId::SlidersHorizontal, shown ? shown->parts : ApexConfig::kProfilePartsAll, shown ? shown->same : 0, used != nullptr);
        })) {
        Go(PageProfiles);
        if (!shown) StartPresetSave(); // (in none: its own page, ready to be saved)
        else if (const ProfileItem item = *shown; OpenPresetPage(item)) s.detail = false; // (a narrow window opens on the list)
    }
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
                ApexUi::BeginGreyed(Loading() || !PresetParts(item.parts),StartingWhy());
                if(ApexUi::IconTextButton("Apply",IconId::Check)) LoadProfileItem(item,PresetParts(item.parts));
                ApexUi::EndGreyed();
                ApexUi::EndControlRow();
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        return;
    }
    TakePickedFile();
    ChooseOpenPreset();
    if(std::exchange(s.scrollTop,false)) {ImGui::SetScrollY(0.0f); ApexUi::StartPageMotion(1);}
    if(!g_presetsColumn && s.dialog==ProfilesState::None && !s.detail) { // a narrow window: the list is the page
        ApexUi::PageTitle("Presets","Save how the game looks now and switch looks in one click");
        PresetTrouble();
        const float w=ImGui::GetContentRegionAvail().x;
        if(std::exchange(s.focusAction,-1)>=0) ImGui::SetKeyboardFocusHere();
        PresetListButtons(w);
        PresetList(w);
        ApexUi::CardGap();
        if(ApexUi::IconTextButton("Open presets folder",IconId::FolderOpen)) OpenProfilesFolder();
        ApexUi::CardGap();
        ImGui::PopID();
        return;
    }
    const ProfileItem* item=OpenPreset();
    switch(s.dialog) {
    case ProfilesState::Save: SavePage(); break;
    case ProfilesState::Import: if(s.importPath.empty() || s.importStart) ImportStart(); else ImportReview(); break;
    case ProfilesState::Export: SharePage(); break;
    case ProfilesState::Exported: SharedPage(); break;
    default: if(item) PresetPage(*item); break;
    }
    ImGui::PopID();
}

// Settings > Menu > Settings and maintenance: the former Recovery card (Compatibility tab) as one row
void RecoveryRow() {
    const bool pending = ApexD3D::EffectsRestartPending();
    const char* label = pending ? "Restart pending" : "Restart Apex";
    if (ApexUi::BeginControlRow("Restart Apex##Recovery", "Restarts graphics resources while keeping your settings",
                                ApexUi::ButtonWidth(label, true))) { // the label shown, so the button stays right-aligned
        ApexUi::BeginGreyed(Loading() || !ApexD3D::Device() || pending, pending ? "" : "Available once Apex has started");
        if (ApexUi::IconTextButton(label, IconId::RefreshCw)) ApexD3D::RequestEffectsRestart();
        ApexUi::EndGreyed();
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
        std::vector<const char*> steps{"Close the game.", "Download Apex-Radiance-X.Y.Z-Manual-install.zip from the releases page.",
                                       "In Game\\Bin, move any d3d9.dll (DXVK) to a backup folder.",
                                       "Copy the files in its RTX Remix bridge folder into Game\\Bin, keeping the .trex folder."};
        if (eaApp) steps.push_back("In both bridge.conf files, set client.targetProcess = TS3.exe");
        steps.push_back("Start the game: this page then shows RTX Remix bridge: Installed.");
        ApexUi::NumberedSteps(steps.data(), static_cast<int>(steps.size()));
        ApexUi::Gap(ApexUi::kSpace4);
        if (ApexUi::IconTextButton("Download##BridgeGuide", IconId::Download, "Opens the Apex Radiance releases page on GitHub",
                                   ButtonKind::Primary))
            OpenPage(kApexReleasesUrl);
        if (!ApexUi::FilterActive()) ImGui::SameLine(0.0f, ApexUi::kSpace3 * ApexUi::Unit()); // (a search hides the button: nothing to stand beside)
    } else {
        static const char* const kRemove[] = {"Close the game, delete d3d9.dll, bridge.conf, dxvk.conf and .trex from Game\\Bin.",
                                              "Then put your old d3d9.dll back, if you had one."};
        ApexUi::NumberedSteps(kRemove, 2);
        ApexUi::IconNote(IconId::Info, "For a bug report, attach rtx-remix\\logs with Apex's log.");
        ApexUi::Gap(ApexUi::kSpace4);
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
                    LoadProfileItem(ApexPresets::Get(0).name, 0, ApexConfig::kPartColor | ApexConfig::kPartDepthBlur | ApexConfig::kPartEdgeSmoothing |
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
                if (ApexUi::IconTextButton("Download##Bridge", IconId::Download, "Opens the Apex Radiance releases page on GitHub",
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
    ImGui::TextWrapped("%s", I18n::Tr(APEX_PRODUCT_TAGLINE));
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
                                 "Window Sunlight: contributed by @LoneCorp.",
                                 "Plants & Grass and Storms & Tornadoes: contributed by @LoneCorp.",
                                 "Thanks to @boringbones for testing every build."}) CreditLine(line);
        ApexUi::CardGroup("Techniques");
        for (const char* line : {"FXAA 3.11: Timothy Lottes (NVIDIA).",
                                 "FidelityFX CAS: AMD (MIT).",
                                 "Smooth flat surfaces in Ambient Occlusion: based on Intel's XeGTAO (MIT).",
                                 "Upper-floor ground light: Arro's technique, adapted in Apex Radiance.",
                                 "Shadows: inspired by LazyDuchess's Shadow Extender.",
                                 "Body hair fix: inspired by LazyDuchess's ShaderTweaks.",
                                 "Restart host: adapted from Dalexlol's wrapper in sims3-modernization."}) CreditLine(line);
        ApexUi::CardGroup("Libraries and shaders");
        for (const char* line : {"RTX Remix bridge: NVIDIA (MIT), ported to The Sims 3 by dalexlol and alexvixell35-stack in sims3-modernization; DXVK by Philip Rebohle (zlib).",
                                 "Built-in ReShade shaders: CeeJay.dk (SweetFX), bacondither, prod80, AMD (FidelityFX CAS), Daodan317081 (RetroTint).",
                                 "ReShade FX compiler: crosire (BSD-3-Clause).",
                                 "Shader packs: downloaded from their authors' GitHub, under each author's license.",
                                 "Libraries and licenses: Dear ImGui (MIT), Microsoft Detours (MIT), toml++ (MIT), SMAA - Jorge Jimenez et al. (MIT), miniz (MIT), Fluent UI icons (MIT)."}) CreditLine(line);
        if (ApexUi::BeginAdvanced("Licenses##About", "Third-party licenses")) {
            // Licence texts stay as written (untranslated); each title wraps too (narrow window, large text)
            auto licence = [](const char* title, const char* text, bool last) {
                ImGui::TextWrapped("%s", title);
                ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
                ImGui::TextWrapped("%s", text);
                ImGui::PopStyleColor();
                if (!last) ApexUi::Gap(ApexUi::kSpace4);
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
        {"Window Sunlight", nullptr, PageSunRays, nullptr, 0, WindowSunlightContent},
        {"Plants & Grass", nullptr, PagePlants, nullptr, 0, PlantsContent},
        {"Storms & Tornadoes", nullptr, PageStorms, nullptr, 0, StormsContent},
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
bool g_focusResults = false; // Enter or Down in the search field: the keyboard goes to the first result
void SearchResults() {
    ApexUi::SetPageIcon(IconId::Search);
    ApexUi::PageTitle("Search", "Pages and settings that match; click a page name to open it");
    ImGui::PushID("SearchResults");
    int clicked = -1, drawn = 0;
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::OpenIconColumn();
        static bool s_any = false; // the last frame had a result
        if (const bool asked = std::exchange(g_focusResults, false); asked && s_any) {
            ImGui::SetNavCursorVisible(true); // (also after a click in the field: the next Enter opens the row)
            FocusNextItem();
        } else if (asked) g_focusSearch = true; // (none: the word can be corrected)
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
        std::string row, card, group;
        drawn = ApexUi::EndFilter(&clicked, &row, &card, &group);
        s_any = drawn || pages;
        if (drawn == 0 && !pages) {
            const std::string none = I18n::Trf("No settings match \"{}\"", static_cast<const char*>(g_search));
            ApexUi::IconNote(IconId::Search, none.c_str(), VioletTheme::kTextMuted);
        }
        if (clicked >= 0 && clicked < count) { // the page, its row scrolled to and pulsed
            Go(parts[clicked].page, parts[clicked].tab, parts[clicked].tabIndex);
            if (parts[clicked].tab == &g_skyPage && parts[clicked].tabIndex == SkyAt(SkyPage::Hours)) SkyLight::OpenStudio(SkyLight::Page::Hub, 7); // (its view from the start; Back: the hub)
            if (!row.empty()) ApexUi::FocusRow(row.c_str(), false, card.c_str(), group.c_str());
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
    const ImU32 ink = ImGui::GetColorU32(Col(launcher ? VioletTheme::kTextMuted : VioletTheme::kTextSoft));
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
        ImGui::PushStyleColor(ImGuiCol_Text, Col(launcher ? VioletTheme::kTextMuted : VioletTheme::kTextSoft));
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

// The title line's version field (the series shown) and its list: the last five series, then every version on GitHub
float SeriesPickerWidth() { // (the same for every version)
    return std::ceil(ImGui::CalcTextSize("88.88").x + (2.0f * ApexUi::kSpace3 + ApexUi::kSpace2 + VioletTheme::kControlIcon) * ApexUi::Unit());
}
void SeriesPicker(float lineTop, float lineH) {
    const float u = ApexUi::Unit();
    const std::vector<ChangeSeries>& all = AllSeries();
    const std::string& shown = g_wnSeries.empty() ? all[0].name : g_wnSeries;
    const ImVec2 back = ImGui::GetCursorPos();
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary); // (as every page's title line)
    const float w = SeriesPickerWidth();
    ImGui::SetCursorPos(ImVec2(back.x + ImGui::GetContentRegionAvail().x - w, std::round(lineTop + (lineH - ImGui::GetFrameHeight()) * 0.5f)));
    if (ApexUi::BeginPickerField("##WnVersion", shown, w)) {
        const int count = std::min<int>(5, static_cast<int>(all.size()));
        for (int i = 0; i < count; ++i) {
            const ChangeSeries& s = all[i];
            const ApexChangelog::Release &base = ApexChangelog::Get(s.last), &newest = ApexChangelog::Get(s.first);
            const char* headline = base.seriesHeadline ? base.seriesHeadline : base.headline;
            const std::string dates = i == 0 ? std::string(I18n::Tr("This version")) + (newest.date[0] ? " \xC2\xB7 " + WordDate(newest.date, false, true) : std::string())
                                             : SeriesDates(s, false) + " \xC2\xB7 " + UpdateCount(s);
            if (ApexUi::PickerRow(s.name.c_str(), headline ? s.name + " \xC2\xB7 " + I18n::Tr(headline) : s.name, dates, s.name == shown) == 0) {
                g_wnSeries = i == 0 ? std::string() : s.name;
                g_wnTop = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ApexUi::MenuSeparator();
        if (ApexUi::ActionMenuItem("Every version on GitHub", IconId::ExternalLink)) {
            OpenPage(kApexReleasesUrl);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndCombo();
    }
    ImGui::SetCursorPos(back);
}

// The featured card of an x.y.0 (5.0: Atmosphere): its icon, name and Beta chip, one line under them, and Open
void FeaturedCard() {
    if (ApexUi::BeginCard("##Featured") &&
        ApexUi::CardStatusHeader(IconId::CloudSun, "Atmosphere", I18n::Tr("Edit the sun, sky, water, nights and lamps"), VioletTheme::kTextMuted, false, nullptr, "Open", IconId::ArrowRight,
                                 ButtonKind::Accent, true, "Beta", "Still being finished: your feedback helps") == 1)
        Go(PageSkyLight, &g_skyPage, SkyAt(SkyPage::Hub));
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
    ApexUi::PageTitle(title.c_str(), sub.c_str(), SeriesPickerWidth() + ApexUi::kSpace3 * ApexUi::Unit());
    SeriesPicker(lineTop, ApexUi::kPageTile * ApexUi::Unit());
    for (int i = s.first; i < s.last; ++i) { // (a patch never gets a featured card or highlights of its own)
        const ApexChangelog::Release& patch = ApexChangelog::Get(i);
        ImGui::PushID(i);
        if (ApexUi::BeginCard("##Patch")) {
            ApexUi::OpenIconColumn(); // (its lines where All changes has them)
            ApexUi::CardGroup(I18n::Trf("In {}", patch.version).c_str());
            ReleaseLines(patch);
        }
        ApexUi::EndCard();
        ImGui::PopID();
    }
    if (base.featured) FeaturedCard();
    if (base.highlights && *base.highlights) {
        ApexUi::GalleryHeading(IconId::Sparkles, I18n::Trf("Also in {}", s.name).c_str());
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
            if (ApexUi::CardStatusHeader(IconId::ListChecks, "All changes", I18n::Trf("{} changes", total).c_str(), VioletTheme::kTextMuted, false, nullptr,
                                         s_open ? "Hide" : "Show", s_open ? IconId::ChevronUp : IconId::ChevronDown, ButtonKind::Secondary, true) == 1) s_open = !s_open;
            if (s_open) ApexUi::CardDivider(), ReleaseLines(base);
        }
        ApexUi::EndCard();
    }
}

// An older series (from the picker): a crumb back to What's new, its updates with their game lines, then the Apex
// Launcher lines folded in their own card
void OlderSeriesPage(const ChangeSeries& s) {
    const char* parents[] = {I18n::Tr("What's new")};
    std::string dates = SeriesDates(s, true);
    for (size_t i = 0; (i = dates.find(' ', i)) != std::string::npos;) dates.replace(i, 1, "\xC2\xA0"); // (two lines break at the dot)
    const std::string sub = UpdateCount(s) + " \xC2\xB7 " + dates;
    const float lineTop = ImGui::GetCursorPosY();
    if (ApexUi::BreadcrumbHeader(parents, 1, s.name.c_str(), sub.c_str(), nullptr, SeriesPickerWidth() + ApexUi::kSpace3 * ApexUi::Unit()) >= 0) {
        g_wnSeries.clear();
        g_wnTop = true;
    }
    SeriesPicker(lineTop, ApexUi::kPageTile * ApexUi::Unit());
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
            ApexUi::OpenIconColumn();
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
            static std::set<std::string, std::less<>> s_open; // (the series whose lines are shown)
            const bool open = s_open.contains(s.name);
            if (ApexUi::CardStatusHeader(IconId::AppWindow, "Apex Launcher", PartsCount(n, "1 change", "{} changes").c_str(), VioletTheme::kTextMuted, false, nullptr,
                                         open ? "Hide" : "Show", open ? IconId::ChevronUp : IconId::ChevronDown, ButtonKind::Secondary, true) == 1) {
                if (open) s_open.erase(s.name);
                else s_open.insert(s.name);
            }
            if (open) ApexUi::CardDivider();
            if (bool first = true; open)
                for (int i = s.first; i <= s.last; ++i) {
                    const ApexChangelog::Release& r = ApexChangelog::Get(i);
                    if (!has(r, true)) continue;
                    if (!std::exchange(first, false)) ApexUi::Gap(ApexUi::kSpace4); // (the first is as far under the label as any group's)
                    UpdateMeta(r);
                    lines(r, true);
                }
        }
        ApexUi::EndCard();
    }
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
             {{PageLighting, nullptr, 0, IconId::Lightbulb, "Lighting", nullptr, &g_lightingTab,
               {{LightingLamps, "Lamps & balance"}, {LightingOutside, "Outside"}, {LightingInside, "Inside & floors"}, {LightingFixes, "Game fixes"}}},
              {PageSkyLight, nullptr, 0, IconId::CloudSun, "Atmosphere", "Beta", &g_skyPage,
               {{SkyAt(SkyPage::Hub), "Style"}, {SkyAt(SkyPage::Overall), "Overall look", IconId::WandSparkles}, {SkyAt(SkyPage::Sun), "Sun", IconId::Sun}, {SkyAt(SkyPage::SkyClouds), "Sky & clouds", IconId::Cloud},
                {SkyAt(SkyPage::Weather), "Weather", IconId::CloudRain}, {SkyAt(SkyPage::Fog), "Fog", IconId::CloudFog}, {SkyAt(SkyPage::Water), "Water", IconId::Droplet}, {SkyAt(SkyPage::Night), "Night", IconId::Moon},
                {SkyAt(SkyPage::Lamps), "Lamps", IconId::LampCeiling}, {SkyAt(SkyPage::Hours), "Hour & weather studio", IconId::Clock}}},
              {PageSkyLight, &g_skyPage, SkyAt(SkyPage::Shadows), IconId::SunDim, "Shadows"},
              {PageSunRays, nullptr, 0, IconId::WindowSun, "Window Sunlight"},
              {PagePlants, nullptr, 0, IconId::Sprout, "Plants & Grass"},
              {PageStorms, nullptr, 0, IconId::Wind, "Storms & Tornadoes"},
              {PageWaterSnow, nullptr, 0, IconId::WavesHorizontal, "Water & Snow"}}},
            {"Image", IconId::Image, "Image",
             {{PageColor, nullptr, 0, IconId::Palette, "Color", nullptr, &g_colorTab,
               {{Picture::TabBasic, "Adjust"}, {Picture::TabFilters, "Filters"}, {Picture::TabLuts, "LUTs"}}},
              {PageShaders, nullptr, 0, IconId::SwatchBook, "Shaders", nullptr, &g_shadersTab, {{Looks::kTabLook, "Look"}, {Looks::kTabInstalled, "Installed shaders"}}},
              {PageAmbientOcclusion, nullptr, 0, IconId::Contrast, "Ambient Occlusion"},
              {PageDepthBlur, nullptr, 0, IconId::Aperture, "Depth Blur"},
              {PageEdgeSmoothing, nullptr, 0, IconId::Spline, "Edge Smoothing"},
              {PageBanding, nullptr, 0, IconId::Checkerboard, "Banding Fix"}}},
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
// Something unread there: What's new, or a page with a setting new in this version not opened yet (seen too: opened or not)
bool SectionHasNew(const Section& s, bool seenToo = false) {
    if (s.page == PageWhatsNew) return seenToo || WhatsNewUnread();
    for (const NewTarget& t : NewTargets()) {
        if (!t.stop || t.stop->page != s.page || (!seenToo && NewTargetSeen(t))) continue;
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
constexpr float kPlacesW = 188.0f;    // the places column (the open workspace's sections and their parts)
constexpr float kPlacesMostW = 280.0f; // ... at most, where a language needs longer names (Spanish: 276)
constexpr float kPlacesFrom = 820.0f; // from this window width on, or where the longest name has its room; a narrower one has the section bar and the pages' tabs
constexpr float kPresetsFrom = kPlacesFrom, kPresetsW = 248.0f, kPresetsMostW = 296.0f; // Presets: its list as a column
constexpr float kTwoRowsFrom = 560.0f; // a lower window: a section bar of two rows scrolls with the page
constexpr float kColumnPad = ApexUi::kSpace3; // beside those columns' rows
constexpr float kTopBarH = 54.0f;     // search, status, close
constexpr float kSectionsGap = ApexUi::kSpace3; // under the section bar
constexpr float kChromeCtrl = 32.0f;  // the top bar's controls and the logo
constexpr float kChromePadX = 16.0f;  // the page's side padding, shared by the bars above it
constexpr float kPageMaxW = 760.0f;   // a wider window centres the page

// Where the search field's words start: after its icon
float SearchWords() { return (ApexUi::kSpace3 + VioletTheme::kControlIcon + ApexUi::kSpace2) * ApexUi::Unit(); }
// The search field in the header: a search icon inside, the "Ctrl+F" hint while empty, a clear button while not.
// Screen position (x, y), size width x h.
void SearchBox(float x, float y, float width, float h) {
    const float u = ApexUi::Unit();
    const float is = VioletTheme::kControlIcon * u;
    const bool hasText = g_search[0] != '\0';
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float words = SearchWords();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(words, std::fmax(0.0f, (h - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, VioletTheme::kRadiusControl * u);
    ImGui::SetNextItemWidth(width);
    if (std::exchange(g_focusSearch, false)) FocusNextItem();
    const char* placeholder = I18n::Tr("Search settings and pages");
    const float room = width - words - ApexUi::kSpace3 * u;
    std::string fitted;
    if (ImGui::CalcTextSize(placeholder).x > room) placeholder = I18n::Tr("Search");
    const bool cut = ApexUi::FitClosedText(placeholder, room, fitted);
    if (hasText) ImGui::SetNextItemAllowOverlap(); // (the clear button lies on it)
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its own border says it has the keyboard)
    ImGui::InputTextWithHint("##Search", cut ? fitted.c_str() : placeholder, g_search, sizeof g_search, ImGuiInputTextFlags_EscapeClearsAll | ImGuiInputTextFlags_AutoSelectAll);
    ImGui::PopStyleColor();
    const bool active = ImGui::IsItemActive();
    if (hasText && (active || ImGui::IsItemDeactivated()) && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_DownArrow, false)))
        g_focusResults = true, g_nav.arrow = Area::None; // on to the first result (ImGui's own Down goes elsewhere)
    const float fh = ImGui::GetItemRectSize().y;
    ImGui::PopStyleVar(2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ApexUi::FieldEdge(dl, p, ImVec2(p.x + width, p.y + fh), ImGui::GetItemID(), ImGui::IsItemHovered(), active);
    const ImU32 muted = ImGui::GetColorU32(Col(VioletTheme::kTextMuted));
    const float cy = p.y + fh * 0.5f;
    ApexUi::DrawIcon(dl, IconId::Search, ImVec2(p.x + ApexUi::kSpace3 * u, cy - is * 0.5f), is, active ? ImGui::GetColorU32(Col(VioletTheme::kAccentText)) : muted);
    if (!hasText && !active) {
        const float placeholderW = ImGui::CalcTextSize(placeholder).x; // (in the field's own font, not the hint's)
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        const char* hint = "Ctrl+F";
        const float hx = p.x + width - ImGui::CalcTextSize(hint).x - ApexUi::kSpace3 * u;
        if (hx > p.x + words + placeholderW + ApexUi::kSpace2 * u) // only when it fits
            dl->AddText(ImVec2(hx, ApexUi::LabelTextY(hint, cy)), muted, hint);
        ImGui::PopFont();
    }
    if (hasText) {
        // The clear button sits inside the field's right end
        const float in = std::floor((fh - ApexUi::Px(ApexUi::kInField)) * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + width - ApexUi::Px(ApexUi::kInField) - in, p.y + in));
        if (ApexUi::IconButton("##ClearSearch", IconId::X, "Clear the search (Esc)", false, ApexUi::kInField)) g_search[0] = '\0', g_focusSearch = true; // (for another word)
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
    float tx = x + ApexUi::kSpace2 * u + std::floor((size.x - own) * 0.5f);
    if (icon != IconId::None) {
        const float s = ApexUi::kIconSmall * u;
        ApexUi::DrawIcon(dl, icon, ImVec2(tx, y + (h - s) * 0.5f), s, col);
        tx += s + ApexUi::kSpace1 * u;
    }
    dl->AddText(ImVec2(tx, ApexUi::LabelTextY(I18n::Tr(text), y + h * 0.5f)), col, I18n::Tr(text));
    ImGui::PopFont();
}

// The save state at the right of the search: an icon, with its words while saving and for 2 s after a save
void SaveState(float x, float y, float h, float room) {
    const float u = ApexUi::Unit(), is = VioletTheme::kControlIcon * u, gap = VioletTheme::kControlIconGap * u;
    const bool saving = ApexConfig::SavePending();
    static bool wasSaving = false;
    static double savedAt = -10.0;
    if (wasSaving && !saving) savedAt = ImGui::GetTime();
    wasSaving = saving;
    const bool justSaved = !saving && ImGui::GetTime() - savedAt < 2.0;
    const char* text = I18n::Tr(saving ? "Saving\xE2\x80\xA6" : "All changes saved");
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::Dummy(ImVec2(is, h));
    ApexUi::Tooltip(text);
    const float t = ApexUi::Fade(ImGui::GetID("##Saved"), saving || justSaved, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(ImLerp(Col(VioletTheme::kTextMuted), Col(saving ? VioletTheme::kTextMuted : VioletTheme::kSuccess), t));
    ApexUi::DrawIcon(dl, saving ? IconId::Save : IconId::CircleCheck, ImVec2(x, y + (h - is) * 0.5f), is, col);
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    if (t > 0.0f && is + gap + ImGui::CalcTextSize(text).x <= room)
        dl->AddText(ImVec2(x + is + gap, ApexUi::LabelTextY(text, y + h * 0.5f)), ImGui::GetColorU32(Col(saving ? VioletTheme::kTextMuted : VioletTheme::kSuccess, t)), text);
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
    const float fps = io.Framerate;
    const auto reading = [](const char* ms, const char* rate) { return I18n::Trf("{} ms", ms) + " \xC2\xB7 " + I18n::Trf("{} fps", rate); };
    char ms[16], rate[16];
    std::snprintf(ms, sizeof ms, "%.1f", fps > 0.0f ? 1000.0f / fps : 0.0f);
    std::snprintf(rate, sizeof rate, "%.0f", fps);
    ApexUi::LocaleDecimal(ms);
    const std::string perf = reading(ms, rate);
    // as wide as the widest usual reading, so the frame rate changing never moves the search field and the pills
    const float perfW = std::fmax(ApexUi::PillSize(perf.c_str(), false).x, ApexUi::PillSize(reading("88.8", "888").c_str(), false).x);
    float level = 0.0f;
    const bool haveLevel = NightLighting::MenuNightLevel(level);
    const bool night = level > 0.5f;
    // (as wide as the wider of the two words, so day turning to night never moves the search field)
    const float dayW = std::fmax(ApexUi::PillSize("Night", true).x, ApexUi::PillSize("Day", true).x);
    const float perfX = std::floor(eyeX - gap - perfW), dayX = std::floor(perfX - gap - dayW);

    // The search field takes what the pills leave (at most 300 units); narrow windows drop the pills first
    const float left = origin.x + std::fmax(pad, searchInset), saveW = (ApexUi::kSpace3 + VioletTheme::kControlIcon) * u;
    const float minSearch = std::clamp(ImGui::CalcTextSize(I18n::Tr("Search settings and pages")).x + SearchWords() + ApexUi::kSpace3 * u, 190.0f * u, 300.0f * u); // (its own words)
    bool showDay = haveLevel, showPerf = true;
    auto edge = [&] { return showDay ? dayX : showPerf ? perfX : eyeX; };
    if (edge() - gap - saveW - left < minSearch) showDay = false;
    if (edge() - gap - saveW - left < minSearch) showPerf = false;
    const float searchW = std::floor(std::fmin(edge() - gap - saveW - left, 300.0f * u));
    if (showDay)
        HeaderPill("##Day", night ? "Night" : "Day", false, night ? IconId::Moon : IconId::Sun, dayX, top, c,
                   I18n::Trf("How dark the game thinks it is: {:.2f} (0 is day, 1 is night)", level).c_str(), dayW); // neutral: the icon says which
    if (showPerf) HeaderPill("##Perf", perf.c_str(), false, IconId::None, perfX, top, c, I18n::Tr("Frame time and frame rate, averaged over recent frames"), perfW);
    if (searchW >= 60.0f * u) {
        SearchBox(std::floor(left), top, searchW, c);
        const float saveX = std::floor(left + searchW + ApexUi::kSpace3 * u);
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

// The rail (screen origin, width w, the window's height h; names: RailNames): the logo, the workspaces, then help, settings and the version
void VersionButton(ImVec2 pos, float w, float h);
// The rail's room under its places, and one height for every place: tall enough for its name when they all fit
// (44 units), else the icons alone
float RailFoot(float h) { return (h >= kLowWindow * ApexUi::Unit() ? 26.0f : ApexUi::kSpace2) * ApexUi::Unit(); }
float RailItemH(float h, bool names) {
    const float u = ApexUi::Unit();
    return std::floor(std::clamp((h - RailFoot(h) - kTopBarH * u) / static_cast<float>(Workspaces().size()) - ApexUi::kLineGap * u, 28.0f * u, (names ? 54.0f : 40.0f) * u));
}
bool RailNames(float h) { return !ApexConfig::GetUi().sidebarCollapsed && RailItemH(h, true) >= 44.0f * ApexUi::Unit(); }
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

    const float top = origin.y + kTopBarH * u, versionH = RailFoot(h), gap = ApexUi::kLineGap * u, itemH = RailItemH(h, names);
    int bottomCount = 0;
    for (const Workspace& ws : all) bottomCount += ws.bottom ? 1 : 0;
    const float bottomTop = std::fmax(top + (count - bottomCount) * (itemH + gap), origin.y + h - versionH - bottomCount * (itemH + gap));
    const float side = ApexUi::Px(6.0f);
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
        markY += (want - markY) * (1.0f - std::exp(-ImGui::GetIO().DeltaTime * VioletTheme::kMotionFollow));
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
        if (i == g_place[0]) FocusIfAsked(Area::Rail);
        if (ApexUi::RailItem(all[i].id, all[i].icon, all[i].label, !elsewhere && i == g_place[0], names, dot, ImVec2(w - 2.0f * side, itemH)))
            OpenSection(all[i].sections[last[i]]);
    }
    if (versionH > 20.0f * u) VersionButton(ImVec2(origin.x, origin.y + h - versionH), w, versionH - 6.0f * u);
}

// A page's switch, as Home's tile has it (null: a page without one); off, it is said beside its name in the places column
const OverviewTile* PageSwitch(const Section& s) {
    int n = 0;
    const OverviewTile* tiles = OverviewTiles(n);
    for (int i = 0; i < n; i++)
        if (tiles[i].page == s.page && tiles[i].set && (s.page == PageSkyLight ? tiles[i].tabIndex == (s.tab ? s.value : SkyAt(SkyPage::Hub)) : !tiles[i].tab)) return &tiles[i];
    return nullptr;
}
bool PageIsOff(const Section& s) {
    const OverviewTile* tile = PageSwitch(s);
    return tile && !tile->isOn();
}
// The list's own column (screen origin, width w, height h)
void PresetsColumn(ImVec2 origin, float w, float h) {
    auto& s=g_profiles;
    if(s.listDirty) ReadPresetList(s);
    UpdatePresetMatches(s);
    ChooseOpenPreset();
    const float u=ApexUi::Unit(), pad=ApexUi::Px(kColumnPad), bottom=origin.y+h-1.0f, top=bottom-ApexUi::Px(ApexUi::kBottomBar), listW=w-1.0f-2.0f*pad;
    ImDrawList* dl=ImGui::GetWindowDrawList();
    ImGui::PushFont(VioletTheme::BoldFont(),VioletTheme::BaseFontSize()*ApexUi::kCardTitleScale);
    dl->AddText(ImVec2(origin.x+pad+ApexUi::kSpace2*u,ApexUi::LabelTextY(I18n::Tr("Presets"),origin.y+kTopBarH*u*0.5f)),ImGui::GetColorU32(Col(VioletTheme::kText)),I18n::Tr("Presets"));
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(origin.x+pad,origin.y+std::floor(kTopBarH*u)+ApexUi::kSpace2*u)); // (beside the page's first line)
    ImGui::PushID("PresetList");
    ImGui::BeginGroup(); PresetListButtons(listW); ImGui::EndGroup();
    ImGui::PopID();
    const float listTop=ImGui::GetItemRectMax().y;
    ImGui::SetCursorScreenPos(ImVec2(origin.x,listTop));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(pad,0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,6.0f*u);
    ImGui::BeginChild("##Presets",ImVec2(w-1.0f,std::fmax(top-listTop,40.0f*u)),ImGuiChildFlags_AlwaysUseWindowPadding|ImGuiChildFlags_NavFlattened);
    ImGui::PushID("PresetList");
    PresetList(listW); // (its bar stands in the margin: nothing moves when the list grows)
    ImGui::PopID();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    dl->AddRectFilled(ImVec2(origin.x,top),ImVec2(origin.x+w-1.0f,top+1.0f),ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
    const float rowH=ApexUi::Px(ApexUi::kMenuRow);
    const ImVec2 p(origin.x+pad,std::round((top+bottom-rowH)*0.5f)), q(p.x+listW,p.y+rowH); // the folder, on the rows' grid
    ImGui::SetCursorScreenPos(p);
    if(ImGui::InvisibleButton("##PresetsFolder",ImVec2(listW,rowH),ImGuiButtonFlags_EnableNav)) OpenProfilesFolder();
    const ImGuiID id=ImGui::GetItemID(); const bool hovered=ImGui::IsItemHovered(), held=ImGui::IsItemActive();
    const ImRect item=ImGui::GetCurrentContext()->LastItemData.Rect;
    if(hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over=ApexUi::Fade(id,hovered,VioletTheme::kMotionFast);
    if(over>0.0f || held) dl->AddRectFilled(p,q,ApexUi::NavFill(over,held),VioletTheme::kRadiusControl*u);
    ImGui::RenderNavCursor(item,id);
    const float is=ApexUi::kIconMedium*u, cy=(p.y+q.y)*0.5f, x=p.x+PresetRowWords();
    const ImU32 ink=ImGui::GetColorU32(ImLerp(Col(VioletTheme::kTextMuted),Col(VioletTheme::kText),over));
    ApexUi::DrawIcon(dl,IconId::FolderOpen,ImVec2(p.x+ApexUi::Px(ApexUi::kSpace2)+(ApexUi::Px(ApexUi::kRowIconBox)-is)*0.5f,cy-is*0.5f),is,ink);
    const float room=q.x-ApexUi::kSpace2*u-x;
    const char* words=I18n::Tr("Open presets folder"); std::string f;
    if(ImGui::CalcTextSize(words).x>room) words=I18n::Tr("Open folder"); // (the narrow column, the longer languages)
    const bool cut=ApexUi::FitClosedText(words,room,f);
    dl->AddText(ImVec2(x,ApexUi::LabelTextY(words,cy)),ink,cut?f.c_str():words);
    if(cut && hovered) ApexUi::ShowFullText(words);
}

// The places column (screen origin, width w, height h): the workspace's name, its sections, and the open one's parts
void Places(ImVec2 origin, float w, float h, const Workspace& ws) {
    const float u = ApexUi::Unit(), pad = ApexUi::Px(kColumnPad);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * ApexUi::kCardTitleScale);
    const char* title = I18n::Tr(ws.label);
    dl->AddText(ImVec2(origin.x + pad + ApexUi::kSpace2 * u, ApexUi::LabelTextY(title, origin.y + kTopBarH * u * 0.5f)), ImGui::GetColorU32(Col(VioletTheme::kText)), title);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + kTopBarH * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f * u);
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, ApexUi::Px(ApexUi::kLineGap));
    ImGui::BeginChild("##Places", ImVec2(w - 1.0f, std::fmax(h - kTopBarH * u - ApexUi::kSpace2 * u, 40.0f * u)), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PushID(ws.id);
    const float rowW = w - 1.0f - 2.0f * pad; // (its bar stands in the margin)
    // (the open row is brought into view when the place changes, not while the player scrolls; a search takes the parts away)
    const Section& now = ws.sections[g_place[1]];
    const std::array<int, 4> openNow = {g_place[0], g_place[1], now.partTab ? *now.partTab : 0, g_search[0] != 0};
    static std::array<int, 4> s_open = {-1, -1, -1, -1};
    const bool show = openNow != std::exchange(s_open, openNow) || ImGui::IsWindowAppearing();
    const auto reveal = [&] { if (show) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent); };
    for (int i = 0; i < static_cast<int>(ws.sections.size()); i++) {
        const Section& s = ws.sections[i];
        const bool open = i == g_place[1] && !g_search[0], parts = open && !s.parts.empty(); // (the results are no place)
        ApexUi::PlaceItem item;
        item.icon = s.icon, item.label = s.label, item.badge = s.badge;
        item.selected = open, item.quiet = parts; // (its part holds the mark)
        item.dot = SectionHasNew(s);
        item.state = PageIsOff(s) ? "Off" : nullptr;
        if (i == g_place[1] && !parts) FocusIfAsked(Area::Column);
        const bool chosen = ApexUi::PlaceRow(item, rowW);
        if (open && !parts) reveal();
        if (chosen) OpenSection(s);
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
            if (child.selected) FocusIfAsked(Area::Column);
            const bool picked = ApexUi::PlaceRow(child, rowW);
            if (child.selected) reveal();
            if (!picked || child.selected) continue;
            if (studio) SkyLight::OpenStudio(SkyLight::Page::Hub, 7);
            else {
                ApexUi::StartPageMotion(part.value > *s.partTab ? 1 : -1);
                *s.partTab = part.value;
            }
        }
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0.0f, ApexUi::Px(ApexUi::kSpace1)));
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
    const bool aa = active("EdgeSmoothing"), blur = active("DepthBlur"), ao = active("AmbientOcclusion"), sun = active(SunRays::kName);
    const bool water = active(kNightLighting) && NightLighting::ShoreReflection() > 0.0f;
    const bool overview = allEffects || g_page == PageOverview;
    const bool relevant = overview ? (aa || blur || ao || sun || water) :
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
        if (overview && sun) ApexUi::BulletLine("Window Sunlight");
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
        g_profiles.message = I18n::Trf("Could not load \"{}\"", I18n::Tr(ApexPresets::Get(index).name));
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
    ApexUi::SetPageIcon(IconId::Sparkles);
    ApexUi::PageTitle("Welcome to " APEX_PRODUCT_NAME, "Choose how you want to start");
    ImGui::PushID("Welcome");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::Bookmark, "Starting preset", "Click a preset to see it right away; change it later on the Presets page",
                           nullptr, nullptr);
        ApexUi::CardDivider();
        if (Platform::SteamDeck()) ApexUi::IconNote(IconId::Gauge, "Steam Deck: the Performance preset is recommended, for a steadier frame rate.");
        ApexUi::BeginGreyed(Loading(), StartingWhy());
        for (int i = 0; i < ApexPresets::kCount; ++i) {
            const ApexPresets::Preset& preset = ApexPresets::Get(i);
            ImGui::PushID(i);
            if (ApexUi::ProfileChoiceRow("Preset", ApexUi::IconFromName(preset.icon), preset.name, preset.description, g_welcomePreviewed == i) &&
                g_welcomePreviewed != i)
                PreviewWelcomePreset(i);
            ImGui::PopID();
        }
        ApexUi::EndGreyed();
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
    ApexUi::SetPageIcon(IconId::TriangleAlert);
    ApexUi::PageTitle("Before you play", "Some game settings stop a few effects; fix them now or later on Home");
    ImGui::PushID("WelcomeAttention");
    GameAaCompatibilityNotice(true);

    OldStandaloneItem();
    const bool pending = HasAttentionItems();
    if (!pending) ApexUi::IconNote(IconId::CircleCheck, "Done: nothing is blocking the effects any more", VioletTheme::kSuccess);
    ApexUi::Gap(ApexUi::kSpace4);
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        if (ApexUi::IconTextButton("Back##WelcomeAttention", IconId::ArrowLeft, "Choose the starting preset again")) {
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
    RefreshGameAa(); // (the option may have changed in the game while the menu was closed on any page)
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
    case PageSunRays: WindowSunlightPage(); break;
    case PagePlants: PlantsPage(); break;
    case PageStorms: StormsPage(); break;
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
    ApexUi::Gap(ApexUi::kSpace3);
    ApexUi::MutedText("Compare pauses, lot loading and RAM use with the previous build. Note any Error 12 and what happened before it.");
    ApexUi::Gap(ApexUi::kSpace3);
    ApexUi::MutedText("Check lamp light near stairs and behind closed floors. Detailed collectors are disabled.");
}
void PublicTestWelcome() {
    if (!kMemoryOptimizationTest) return;
    if (PublicTestPending() && !ImGui::IsPopupOpen("##PublicTestWelcome")) ImGui::OpenPopup("##PublicTestWelcome");
    bool open = true;
    const auto seen = [] { auto ui = ApexConfig::GetUi(); ui.testBuildSeen = APEX_VERSION_STRING; ApexConfig::SetUi(ui); };
    if (ApexUi::BeginModal("##PublicTestWelcome", ApexUi::kModalNarrow, &open)) {
        bool done = ApexUi::ModalHeader(IconId::FlaskConical, "RAM and gameplay test", APEX_VERSION_STRING, "Continue");
        const float words = ApexUi::Px(ApexUi::kPageMark - ApexUi::kSpace4); // (under the title)
        ImGui::Indent(words);
        PublicTestInstructions();
        ImGui::Unindent(words);
        {
            const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
            const float w = ApexUi::ButtonWidth("Continue", true);
            ApexUi::ModalFooter(w, 0.0f);
            done |= ApexUi::IconTextButton("Continue", IconId::Check, nullptr, ButtonKind::Primary);
        }
        if (done) seen(), ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    } else if (!open) seen(); // (Esc)
}
// Room to save, asked once ([ui] room_to_save_asked): the first time the menu is available after installing or updating to
// a version with this question, after the public test instructions and the welcome page, a card at the top of the screen
// (the menu stays closed; the game keeps its keys and every click outside the card) explains the feature and asks whether
// to keep it on. Either answer is remembered; the switch stays on Performance > Memory.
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
    const float compartment = ApexUi::kPageMark * u, pad = ApexUi::kSpace4 * u, iconSize = ApexUi::kIconPage * u, rounding = VioletTheme::kRadiusCard * u;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + (vp->Size.x - width) * 0.5f, vp->Pos.y + margin), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 1.0f), ImVec2(width, vp->Size.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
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
        ApexUi::Icon(icon, ImVec2(pos.x + (compartment - iconSize) * 0.5f, pos.y + pad), iconSize, ImGui::GetColorU32(Col(VioletTheme::kAccent)));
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
        ApexUi::Gap(ApexUi::kSpace4);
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
                ApexUi::Gap(ApexUi::kSpace3);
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
                                    "You can change it later in Performance \xE2\x80\xBA Memory", "Turn it off", "Keep it on");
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
        g_search[0] = '\0';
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
        g_search[0] = '\0';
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
void DrawToast(Toast& toast, float bottomY, float left, float right) {
    if (!toast.active) return;
    const float u = ApexUi::Unit();
    const double now = ImGui::GetTime();
    double elapsed = now - toast.start;
    const double seconds = toast.seconds;
    if (elapsed > seconds) {
        toast.active = false;
        return;
    }
    const float fade = elapsed < VioletTheme::kMotionFast ? static_cast<float>(elapsed / VioletTheme::kMotionFast)
                       : elapsed > seconds - VioletTheme::kMotionSlow ? static_cast<float>((seconds - elapsed) / VioletTheme::kMotionSlow) : 1.0f;
    const float rise = ApexUi::ReduceMotion() ? 0.0f : (1.0f - ApexUi::Smooth(std::clamp(fade, 0.0f, 1.0f))) * ApexUi::kSpace3 * u; // (it rises in and sinks out)
    const float padX = ApexUi::Px(ApexUi::kSpace3), gap = ApexUi::kSpace4 * u;
    const float is = ApexUi::kIconSmall * u;
    const char* undoText = I18n::Tr("Undo");
    const float ig = VioletTheme::kControlIconGap * u;
    const float undoW = is + ig + ImGui::CalcTextSize(undoText).x, lead = toast.notice ? is + ig : 0.0f, around = 2.0f * padX + lead + (toast.notice ? 0.0f : gap + undoW);
    std::string text;
    if (!ApexUi::FitClosedText(toast.text, right - left - 2.0f * ApexUi::kSpace4 * u - around, text)) text = toast.text; // (never wider than the page)
    const float textW = ImGui::CalcTextSize(text.c_str()).x;
    const ImVec2 size(std::ceil(around + textW), ApexUi::Px(VioletTheme::kControlPrimary));
    const float over = toast.above ? size.y + ApexUi::Px(ApexUi::kSpace2) : 0.0f;
    const ImVec2 pos(std::floor(std::fmax(left, (left + right - size.x) * 0.5f)), std::round(bottomY - size.y - ApexUi::kSpace3 * u - over + rise));

    ImGui::SetCursorScreenPos(pos);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::fmin(std::fmax(fade, 0.0f), 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginChild(toast.notice ? "##Notice" : "##UndoToast", size, ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const ImVec2 cp = ImGui::GetCursorScreenPos(), end(pos.x + size.x, pos.y + size.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // (in its own list: ImGui may draw a child's own background into the window under it, behind the page's rows)
        dl->AddRectFilled(pos, end, ImGui::GetColorU32(Col(VioletTheme::kPopupBg)), VioletTheme::kRadiusControl * u);
        dl->AddRect(pos, end, ImGui::GetColorU32(Col(VioletTheme::kInputBorder)), VioletTheme::kRadiusControl * u, 0, 1.0f);
        const float cy = pos.y + size.y * 0.5f, in = ApexUi::Px(ApexUi::kSpace1);
        dl->AddText(ImVec2(cp.x + padX + lead, ApexUi::LabelTextY(text, cy)), ImGui::GetColorU32(Col(VioletTheme::kText)), text.c_str());
        if (toast.notice) ApexUi::DrawIcon(dl, IconId::Check, ImVec2(cp.x + padX, cy - is * 0.5f), is, ImGui::GetColorU32(Col(VioletTheme::kSuccess)));
        const float ux = cp.x + padX + textW + gap;
        if (!toast.notice) ImGui::SetCursorScreenPos(ImVec2(ux - ApexUi::kSpace2 * u, pos.y + in));
        const bool undo = !toast.notice && ImGui::InvisibleButton("##Undo", ImVec2(undoW + 2.0f * ApexUi::kSpace2 * u, size.y - 2.0f * in), ImGuiButtonFlags_EnableNav);
        const bool keyed = !toast.notice && ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        if (!toast.notice) {
            ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
            const ImU32 col = ImGui::GetColorU32(ImLerp(Col(VioletTheme::kAccentText), Col(VioletTheme::kText), ApexUi::Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast)));
            ApexUi::DrawIcon(dl, IconId::Undo2, ImVec2(ux, cy - is * 0.5f), is, col);
            dl->AddText(ImVec2(ux + is + ig, ApexUi::LabelTextY(undoText, cy)), col, undoText);
        }
        if (keyed || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) toast.start = now - std::fmin(elapsed, 1.0); // wait while on it
        if (undo && toast.sky) {
            SkyLight::UndoTo(toast.skyDepth);
            LOG_INFO("[Menu] Undo: " + toast.logText);
            toast.active = false;
        } else if (undo) {
            if (Comparing()) ToggleCompare(); // (the features it paused would come back over the state put back)
            ApexConfig::ApplyFeatureState(toast.undo);
            PutBackOwn(toast); // (with what the group switches and Turn off Apex keep)
            if (toast.hasPreset) g_profiles.appliedKey = toast.undoPresetKey, g_profiles.appliedParts = toast.undoPresetParts;
            g_profiles.matchedAt = -1.0;
            LOG_INFO("[Menu] Undo: " + toast.logText);
            toast.active = false;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

bool HoldShortcutDown(const ApexConfig::KeyChord& key) {
    if (!key.vk || key.ctrl || key.shift || key.alt) return false;
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_SHIFT) & 0x8000)) return false;
    const bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    if (key.vk != VK_MENU && altDown) return false;
    return (GetAsyncKeyState(static_cast<int>(key.vk)) & 0x8000) != 0;
}

void MainWindow() {
    ++g_menuFrame;
    const float u = ApexUi::Unit();
    if (kPublicBuild) {
        if (g_page == PageDeveloper) g_page = PageOverview;
    }
    ImGuiIO& io = ImGui::GetIO();
    bool closeRequested = false;

    // The second click of a double click belongs to the control the first one was on: what has come under the pointer since
    // (the page a tile opened, a dialog, the row behind a toast) never gets it
    static ImGuiID s_clicked = 0;
    if (g_textStep.dir && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)) g_textStep.dir = 0; // (the page scrolls under it)
    if (g_textStep.dir && ImLengthSqr(ImVec2(io.MousePos.x - g_textStep.at.x, io.MousePos.y - g_textStep.at.y)) > 9.0f) g_textStep.dir = 0;
    const bool step = g_textStep.dir && io.MouseClicked[ImGuiMouseButton_Left];
    if (step) StepTextSize(g_textStep.dir);
    if (step || (io.MouseClickedCount[ImGuiMouseButton_Left] > 1 && s_clicked && ImGui::GetCurrentContext()->HoveredIdPreviousFrame != s_clicked)) {
        io.MouseClicked[ImGuiMouseButton_Left] = io.MouseDoubleClicked[ImGuiMouseButton_Left] = io.MouseDown[ImGuiMouseButton_Left] = false;
        io.MouseClickedCount[ImGuiMouseButton_Left] = 0;
        io.MouseDownDuration[ImGuiMouseButton_Left] = -1.0f; // (nor a release)
    }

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
        const bool presetDrill = g_page == PageProfiles && !g_search[0] && (g_profiles.dialog != ProfilesState::None || (g_profiles.detail && !g_presetsColumn)); // a task, or a narrow window's preset
        const auto goUp = [&] {
            if (presetDrill) ClosePresetFlow();
            else if (skyDrill && !(g_skyPage == SkyAt(SkyPage::Hours) && SkyLight::HoursBack())) g_skyPage = SkyParent(g_skyPage);
            else { g_wnSeries.clear(); g_wnTop = true; }
        };
        const bool idle = g_recRow < 0 && !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !popupNow && !popupWas; // (Esc while something is held calls that off)
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && idle) {
            if (g_search[0]) g_search[0] = '\0';
            else if (g_page == PageProfiles && (g_profiles.renaming || !(g_profiles.confirmDelete.empty() && g_profiles.confirmUpdate.empty() && g_profiles.confirmReplace.empty()))) { // an open question first
                if (!g_profiles.confirmReplace.empty()) g_profiles.focusName = true; // (as its Cancel: back in the name)
                g_profiles.confirmDelete.clear(), g_profiles.confirmUpdate.clear(), g_profiles.confirmReplace.clear(), g_profiles.renaming = false;
            }
            else if (g_page == PageReport && !g_report.confirmDelete.empty()) g_report.confirmDelete.clear();
            else if (g_page == PageSettings && g_settingsTab == SettingsMenu && g_confirmResetAll) g_confirmResetAll = false;
            else if (g_page == PageShaders && Looks::CancelQuestion()) {}
            else if (g_page == PageSkyLight && SkyLight::CancelRename()) {}
            else if (skyDrill || wnDrill || presetDrill) goUp();
            else closeRequested = true;
        } else if ((skyDrill || wnDrill || presetDrill) && idle && ((ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !io.WantTextInput) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle + 1))) {
            goUp();
        }
    }
    // Undo: the feature state before a click or a keyboard activation inside the menu (not while a slider is active: the
    // key that ends a keyboard adjustment must not replace the state from before it)
    const bool pointerInMenu = io.MousePos.x >= g_windowMin.x && io.MousePos.y >= g_windowMin.y && io.MousePos.x < g_windowMax.x && io.MousePos.y < g_windowMax.y;
    const auto keyStep = [](bool repeat) { // (a slider's keys)
        for (const ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_Home, ImGuiKey_Delete})
            if (ImGui::IsKeyPressed(key, repeat)) return true;
        return false;
    };
    const bool activation = g_menuFocused && (ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                              ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || keyStep(false));
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && pointerInMenu) MemPatch::ListThreadsAhead(); // (what the press switches writes code)
    if (!peek && !dragging && ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) && pointerInMenu) || activation)) {
        ApexConfig::CaptureFeatureState(g_clickSnapshot);
        g_clickOwn = OwnState::Now();
        g_haveClickSnapshot = true;
    }
    // Opacity: peek hides the whole menu (still there for the pointer, so releasing the key brings it back), dragging a
    // slider 0.35 (the dragged row stays opaque), else 1; eased over about 0.1 s
    const float target = peek ? 0.0f : dragging && ImGui::IsMouseDown(ImGuiMouseButton_Left) ? 0.35f : 1.0f; // (the arrow keys move a slider too: the menu stays)
    g_alpha += (target - g_alpha) * std::fmin(1.0f, io.DeltaTime * VioletTheme::kMotionWindow);
    if (std::fabs(target - g_alpha) < 0.01f || ApexUi::ReduceMotion()) g_alpha = target;
    ApexUi::SetKeepActiveSliderOpaque(dragging && !peek);

    // Another text size (or resolution): the window keeps its size in units, so its layout stays, inside the screen (which may
    // not hold all of it: the size the player gave it is kept for when it does), and it moves only as far as it must
    static float sizedAt = 0.0f;
    static ImVec2 wanted, given; // the size the player gave it, in units; the last one given here
    if (const ImGuiWindow* window = ImGui::FindWindowByName("###ApexWindow"); window && sizedAt > 0.0f) {
        if (window->SizeFull.x != given.x || window->SizeFull.y != given.y) wanted = ImVec2(window->SizeFull.x / sizedAt, window->SizeFull.y / sizedAt);
        const ImVec2 view = ImGui::GetMainViewport()->Size;
        static ImVec2 screen; // the last one seen (none yet: the layout file may be another screen's)
        const bool other = screen.x != view.x || screen.y != view.y;
        screen = view;
        // (another screen: only a window that reaches past it, or one that was cut and has room again)
        if (std::fabs(u - sizedAt) > 0.001f || (other && (window->Pos.x + window->SizeFull.x > view.x || window->Pos.y + window->SizeFull.y > view.y ||
                                                          wanted.x * u > window->SizeFull.x + 1.0f || wanted.y * u > window->SizeFull.y + 1.0f))) {
            const float edge = ApexUi::kSpace4;
            given = ImVec2(std::floor(std::fmin(wanted.x * u, view.x - 2.0f * edge)), std::floor(std::fmin(wanted.y * u, view.y - 2.0f * edge)));
            const auto inside = [&](float at, float size, float screen) { return std::floor(std::fmin(at, std::fmax(screen - edge - size, std::fmin(at, edge)))); };
            ImGui::SetNextWindowSize(given);
            ImGui::SetNextWindowPos(ImVec2(inside(window->Pos.x, given.x, view.x), inside(window->Pos.y, given.y, view.y)));
        }
    } else ImGui::SetNextWindowSize(ImVec2(960.0f * u, 700.0f * u), ImGuiCond_FirstUseEver);
    sizedAt = u;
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
        BeginNav();
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const bool names = RailNames(ws.y), low = ws.y < kLowWindow * u;
        ApexUi::SetLowWindow(low);
        float railW = std::floor((names ? kRailW : kRailNarrowW) * u);
        if (names) { // wide enough for the longest name in this language, up to kRailMostW
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kMicroScale);
            for (const Workspace& w : Workspaces()) railW = std::fmax(railW, std::fmin(std::ceil(ImGui::CalcTextSize(I18n::Tr(w.label)).x + 20.0f * u), std::floor(kRailMostW * u))); // (20: 6 beside a place, 4 beside its name)
            ImGui::PopFont();
        }
        // (the version, links and shortcuts set the page: the place follows it, and a new place's page slides in from its side)
        int place[2] = {};
        CurrentPlace(place[0], place[1]);
        // (a page opens at its top, whatever the last one was scrolled to; the results too, and the page under them is found as
        // it was left. A row to show, and Atmosphere's own memory of its first page, come after and win)
        static int s_part = 0;
        static bool s_search = false;
        static float s_scroll = 0.0f, s_left = 0.0f; // where the page is; where it was when the results covered it
        const Section& here = Workspaces()[place[0]].sections[place[1]];
        const int part = here.partTab ? *here.partTab : 0;
        const bool otherPart = part != std::exchange(s_part, part); // (on its own line: never left for the next frame)
        const bool moved = place[0] != g_place[0] || place[1] != g_place[1] || otherPart, search = g_search[0] != 0;
        if (moved || search != s_search) ApexUi::DropOldFocus();
        float scrollTo = -1.0f;
        if (search != s_search) {
            if (search) s_left = s_scroll;
            scrollTo = search || moved ? 0.0f : s_left;
        } else if (moved) scrollTo = 0.0f;
        if (moved || search != s_search || (g_page == PageProfiles && g_profiles.scrollTop)) g_nav.top = true, g_nav.tries = 0; // (a view of Presets too)
        s_search = search;
        if (place[0] != g_place[0] || place[1] != g_place[1]) {
            ApexUi::StartPageMotion(place[0] != g_place[0] ? (place[0] > g_place[0] ? 1 : -1) : place[1] > g_place[1] ? 1 : -1);
            g_place[0] = place[0], g_place[1] = place[1];
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(wp.x + 1.0f, wp.y + 1.0f), ImVec2(wp.x + railW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kSidebarBg)), ImGui::GetStyle().WindowRounding,
                          ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(wp.x + railW, wp.y + 1.0f), ImVec2(wp.x + railW + 1.0f, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
        PushNavArea(Area::Rail);
        Rail(wp, railW, ws.y, names);
        ImGui::PopItemFlag();

        const bool several = Workspaces()[g_place[0]].sections.size() > 1 && !WelcomeActive(); // (a search leaves the column where it is)
        g_placesShown = several && ws.x >= kPlacesFrom * u;
        float placesW = 0.0f;
        if (g_placesShown) { // wide enough for the longest section in this language, the same in every workspace, while the page keeps its room
            ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
            const float offW = ApexUi::kSpace2 * u + ImGui::CalcTextSize(I18n::Tr("Off")).x;
            ImGui::PopFont();
            const float gap = ApexUi::kSpace2 * u, dotW = 6.0f * u + gap, newW = ApexUi::ChipSize("New").x + gap;
            // (off or not, seen or not: neither a switch nor a visit moves the page. The words of a part that changed have a dot)
            float names = 0.0f, longest = 0.0f; // with "Off" and a dot for something new; with the chips too ("Off" takes the badge's place)
            for (const Workspace& w : Workspaces())
                if (w.sections.size() > 1)
                    for (const Section& s : w.sections) {
                        const float name = ImGui::CalcTextSize(I18n::Tr(s.label)).x, off = PageSwitch(s) ? offW : 0.0f;
                        const bool canBeNew = SectionHasNew(s, true);
                        names = std::fmax(names, name + off + (canBeNew ? dotW : 0.0f));
                        longest = std::fmax(longest, name + std::fmax(off, s.badge ? ApexUi::ChipSize(s.badge).x + gap : 0.0f) + (canBeNew ? newW : 0.0f));
                        for (const SectionPart& part : s.parts) names = std::fmax(names, ImGui::CalcTextSize(I18n::Tr(part.label)).x + (s.page == PageSkyLight ? dotW : 0.0f));
                    }
            const float around = (2.0f * kColumnPad + 3.0f * ApexUi::kSpace2 + ApexUi::kIconMedium) * u + 1.0f; // (a row's insets and its icon)
            const float least = kPlacesW * u, room = std::fmax(least, ws.x - railW - (kPlacesFrom - kRailW - kPlacesW) * u);
            g_placesShown = names + around <= room; // (else the section bar has the names whole)
            if (g_placesShown) placesW = std::floor(std::clamp(std::fmax(names, longest) + around, least, std::fmin(room, kPlacesMostW * u)));
        }
        g_presetsColumn = g_page == PageProfiles && !WelcomeActive() && ws.x >= kPresetsFrom * u;
        if (g_presetsColumn) placesW = std::floor(std::clamp(ws.x * 0.27f, kPresetsW * u, kPresetsMostW * u));
        if (g_placesShown || g_presetsColumn) {
            const float x = wp.x + railW + 1.0f;
            dl->AddRectFilled(ImVec2(x, wp.y + 1.0f), ImVec2(x + placesW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kSidebarBg, 0.45f)));
            dl->AddRectFilled(ImVec2(x + placesW - 1.0f, wp.y + 1.0f), ImVec2(x + placesW, wp.y + ws.y - 1.0f), ImGui::GetColorU32(Col(VioletTheme::kCardBorder)));
            PushNavArea(Area::Column);
            if (g_presetsColumn) PresetsColumn(ImVec2(x, wp.y), placesW, ws.y);
            else Places(ImVec2(x, wp.y), placesW, ws.y, Workspaces()[g_place[0]]);
            ImGui::PopItemFlag();
        }

        const float left = wp.x + railW + 1.0f + placesW, width = ws.x - railW - 1.0f - placesW, topH = std::floor(kTopBarH * u);
        const float padX = std::fmax(ApexUi::Px(kChromePadX), std::floor((width - ImGui::GetStyle().ScrollbarSize - kPageMaxW * u) * 0.5f));
        PushNavArea(Area::Top);
        open = TopBar(ImVec2(left, wp.y), width, topH, padX);
        const Workspace& workspace = Workspaces()[g_place[0]];
        const bool sections = several && !g_placesShown && !g_search[0];
        float bodyTop = wp.y + topH;
        std::vector<ApexUi::SectionItem> items;
        if (sections)
            for (const Section& s : workspace.sections) items.push_back({s.icon, s.label, SectionHasNew(s) ? "New" : s.badge, PageIsOff(s) ? "Off" : nullptr});
        // (it stays in place while the page scrolls, except in a low window, which needs the height; two rows need more of it)
        const float barRoom = width - 2.0f * ApexUi::Px(kChromePadX);
        const bool barScrolls = sections && (low || (ws.y < kTwoRowsFrom * u && ApexUi::SectionBarRows(g_place[1], items.data(), static_cast<int>(items.size()), barRoom) > 1));
        const auto sectionBar = [&](float barW) { // (one or two rows of names)
            if (const int hit = ApexUi::SectionBar(workspace.id, g_place[1], items.data(), static_cast<int>(items.size()), barW); hit >= 0)
                OpenSection(workspace.sections[hit]);
        };
        if (sections && !barScrolls) {
            ImGui::SetCursorScreenPos(ImVec2(left + ApexUi::Px(kChromePadX), bodyTop));
            sectionBar(barRoom);
            bodyTop = std::floor(ImGui::GetItemRectMin().y + kSectionsGap * u);
        }
        ImGui::PopItemFlag();
        PushNavArea(Area::Page);
        static float s_barH = 0.0f; // the bar at the page's end (last frame's: it is drawn after the page, as Tab goes)
        const float bodyBottom = wp.y + ws.y - 1.0f - s_barH, bodyH = std::fmax(bodyBottom - bodyTop, 60.0f * u);
        ImGui::SetCursorScreenPos(ImVec2(left, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, ApexUi::kSpace2 * u));
        // The scrollbar's width is always kept, so a page that grows past the window (a longer list, an opened Advanced)
        // does not narrow every row; its grab shows only while there is something to scroll (last frame's answer)
        static bool s_contentScrolls = false;
        if (!s_contentScrolls)
            for (ImGuiCol c : {ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered, ImGuiCol_ScrollbarGrabActive}) ImGui::PushStyleColor(c, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##Content", ImVec2(width, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        if (!s_contentScrolls) ImGui::PopStyleColor(3);
        s_contentScrolls = ImGui::GetScrollMaxY() > 0.0f;
        if (g_tourScroll >= 0.0f) ImGui::SetScrollY(g_tourScroll); // (developer builds: the menu tour)
        ImGui::PopStyleVar();
        if (scrollTo >= 0.0f && !ApexUi::FocusPending()) ImGui::SetScrollY(scrollTo);
        if (barScrolls) { // (where the fixed one stands: over the page's padding)
            ImGui::SetCursorPosY(0.0f);
            sectionBar(ImGui::GetContentRegionAvail().x);
            ApexUi::Gap(kSectionsGap + ApexUi::kSpace2);
        }
        SeekFocus();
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
        // Room for what floats over the page's end: its last row scrolls above the download bar and, on a page that scrolls,
        // above the toast (always, so nothing moves when one comes or goes; a page that fits gets no scrollbar for it)
        const float barH = Looks::PacksBarHeight(), spacing = ImGui::GetStyle().ItemSpacing.y;
        float room = barH;
        if (ImGui::GetCursorPosY() - spacing + barH + ApexUi::kSpace2 * u > ImGui::GetWindowHeight() + 1.0f)
            room = std::fmax(barH, ApexUi::kSpace1 * u) + (ApexUi::kSpace3 + VioletTheme::kControlPrimary - ApexUi::kSpace2) * u - spacing; // (over the page's own padding)
        if (room > 0.0f) ImGui::Dummy(ImVec2(0.0f, room));
        s_scroll = ImGui::GetScrollY();
        const bool scrolled = s_scroll > 0.0f;
        g_tourMax = ImGui::GetScrollMaxY();
        g_tourView = ImGui::GetWindowHeight();
        ImGui::EndChild();
        ImGui::PopItemFlag();
        PushNavArea(Area::End);
        s_barH = SkyLight::ChangesBar(left, wp.x + ws.x - 1.0f, wp.y + ws.y - 1.0f, padX,
                                      g_page == PageSkyLight && g_skyPage != SkyAt(SkyPage::Shadows) && !g_search[0] && !WelcomeActive()) +
                 PresetsFooter(left, wp.x + ws.x - 1.0f, wp.y + ws.y - 1.0f, padX, g_page == PageProfiles && !g_search[0] && !WelcomeActive());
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
        DrawToast(g_toast, barTop, left, left + width);
        DrawToast(g_notice, barTop, left, left + width);
        ImGui::PopItemFlag();
        DeveloperConfirmation();
        PresetShortcutEditor(); // (here, not on the pages that open it: the search results hide everything but matching rows)
        ImGui::EndDisabled();
        PublicTestWelcome();
        EndNav(g_placesShown || g_presetsColumn);
        g_nav.railEnd = wp.x + railW, g_nav.pageAt = ImVec2(left, bodyTop);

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
    if (io.MouseClickedCount[ImGuiMouseButton_Left] == 1) s_clicked = ImGui::GetCurrentContext()->HoveredId;

    // Peek and hold-to-compare belong to the menu while the pointer is over it; not while typing.
    g_keysOverMenu.store((g_menuHovered || peeking) && !io.WantTextInput);
    g_menuTextInput.store(io.WantTextInput);

    // The last change of the frame becomes the undo toast (with the state from before the click)
    std::string change, changeEnglish, changeGroup;
    const bool changed = ApexUi::TakeChange(change, &changeEnglish, &changeGroup);
    if (changed && changeGroup.empty() && g_menuFocused && keyStep(true)) changeGroup = std::format("Keys{:08x}", ImGui::GetCurrentContext()->NavId); // (its steps are one change)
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
        g_toast.own.emplace(g_clickOwn, OwnState::Now());
        if (!changeGroup.empty()) { g_toast.group = changeGroup; g_toast.seconds = kGroupToastSeconds; }
        g_haveClickSnapshot = false; // the next change takes a new snapshot at its own click
    }
    if (ApexUi::TakeWithdrawn()) g_toast.active = false;
    if (std::string notice; ApexUi::TakeNotice(notice) && !changed) ShowNotice(notice);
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
    const float pulse = recording ? 0.85f + 0.15f * std::abs(std::sin(static_cast<float>(GetTickCount64() % 2000) * 3.14159265f / 2000.0f)) : 1.0f;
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
// What a combination already does, as the menu names it ("" = nothing, but for another than the preset being edited)
std::string ComboOwner(const KeyCombo& keys, const std::string& editing) {
    if (keys.Empty()) return {};
    for (const auto& other : ApexConfig::GetUi().profileShortcuts)
        if (other.preset != editing && other.keys == keys) {
            const ProfileItem* item = PresetByKey(other.preset);
            return item ? PresetShownName(*item) : other.preset;
        }
    for (int r = 0; r < RowCount; r++) {
        if ((r == RowScreenshot && !ApexConfig::GetUi().screenshotShortcutEnabled) || (r == RowFrameCapture && kPublicBuild)) continue;
        if (const ApexConfig::KeyChord c = RowKey(r); c.vk && Hotkeys::ComboOf(c) == keys) return I18n::Tr(RowName(r));
    }
    return {};
}
bool SameChord(const ApexConfig::KeyChord& a, const ApexConfig::KeyChord& b) {
    return a.vk == b.vk && a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt;
}
// Who else has the combination ("Already used by: ..."), empty when no one
std::string ChordTwin(const ApexConfig::KeyChord& c, int row) {
    if (!c.vk) return {};
    for (int r = 0; r < RowCount; r++) {
        if (r == RowScreenshot && !ApexConfig::GetUi().screenshotShortcutEnabled) continue;
        if (r == RowFrameCapture && kPublicBuild) continue;
        if (r != row && SameChord(RowKey(r), c)) return I18n::Trf("Already used by: {}", I18n::Tr(RowName(r)));
    }
    for (const auto& s : ApexConfig::GetUi().profileShortcuts) // (a preset's own keys, unless its file is gone: no row could remove them)
        if (const ProfileItem* item = PresetByKey(s.preset); item && s.keys == Hotkeys::ComboOf(c)) return I18n::Trf("Already used by: {}", PresetShownName(*item));
    return {};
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
    return ChordTwin(c, row);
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
    g_recRow = -1; // (another key set: nothing left to record)
    g_recNote.clear();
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
    if (!rec) ApexUi::Tooltip("Click, then press the new combination (Esc cancels)");
    ImGui::PopID();
}

// A shortcut's row: what it does and its key; while it records, what to do (or why a combination cannot be used) in the
// same line, the row as high as it was
void ShortcutRow(int row) {
    static float heights[RowCount] = {};
    const bool rec = g_recRow == row;
    std::string text = I18n::Tr(RowText(row));
    if (rec) {
        text = !g_recNote.empty() ? g_recNote : I18n::Tr(IsCaptureKeyRow(row) ? "Press the new combination now; Esc cancels, Delete removes the key" : "Press the new combination now; Esc cancels");
        ApexUi::SetNextRowWarning(g_recNote.empty() ? VioletTheme::kAccentText : VioletTheme::kWarning);
        ApexUi::SetNextRowMinHeight(heights[row]);
    } else if (row != RowScreenshot || ApexConfig::GetUi().screenshotShortcutEnabled) { // (another key set or a preset's shortcuts can bring a key twice)
        if (std::string twin = ChordTwin(RowKey(row), row); !twin.empty()) {
            text = std::move(twin);
            ApexUi::SetNextRowWarning(VioletTheme::kWarning);
        }
    }
    if (!ApexUi::BeginControlRow(RowName(row), text.c_str(), KeyChipWidth(row))) return;
    if (!rec) heights[row] = ApexUi::ControlRowHeight();
    KeyChip(row);
    ApexUi::EndControlRow();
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
            if (ApexUi::BeginControlRow(name.c_str(), combo.c_str(), ApexUi::ButtonWidth("Remove", true) + gap + ApexUi::ButtonWidth("Change", true), item.icon)) {
                if (ApexUi::IconTextButton("Remove", IconId::X)) SetPresetShortcut(key, {});
                ImGui::SameLine(0.0f, gap);
                if (ApexUi::IconTextButton("Change", IconId::Pencil)) g_presetKeyEditing = key, g_presetKeyEditingName = name, g_presetKeyOpenEditor = true;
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
        ApexUi::CardHeader(IconId::Gamepad2, "Main shortcuts", "They work while you play", nullptr, nullptr);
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
            ApexUi::BeginGreyed(row == RowScreenshot && !ApexConfig::GetUi().screenshotShortcutEnabled, "This shortcut is turned off in the settings file");
            ShortcutRow(row);
            ApexUi::EndGreyed();
        }
        ShortcutRow(RowExternalKey); // [capture.video] external_key
        ApexUi::IconNote(IconId::Info, "F10 always hides the game interface");
    }
    ApexUi::EndCard();

    PresetShortcutsCard();

    if (ApexUi::BeginCard("##ReportShortcuts")) {
        ApexUi::CardHeader(IconId::Bug, "Report a problem", "The three captures on the Report a problem page", nullptr, nullptr);
        ApexUi::CardDivider();
        for (int row : {RowRecorder, RowProbe, RowDiagnostics}) ShortcutRow(row);
        if (!kPublicBuild) ShortcutRow(RowFrameCapture);
    }
    ApexUi::EndCard();

    // One column like every other card (the side-by-side table and its Personalize card are gone: the startup hint is
    // the Startup menu hint switch on the Menu tab)
    if (ApexUi::BeginCard("##InMenu")) {
        ApexUi::CardHeader(IconId::AppWindow, "While Apex is open", "Quick ways to navigate and compare", nullptr, nullptr);
        ApexUi::CardDivider();
        for (int row : {RowSearch, RowPeek, RowPictureCompare}) ShortcutRow(row);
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
    const auto upperFloors = [] { // (the ground keeps the light it was baked with until it is baked again)
        if (std::find(g_comparePaused.begin(), g_comparePaused.end(), Find(kUpperFloors)) != g_comparePaused.end()) NightLighting::RefreshSoon();
    };
    if (!g_comparing) {
        g_comparePaused.clear();
        for (const char* name : {"NightTerrainRelight", kUpperFloors, "AmbientOcclusion", "SceneDither", "DepthBlur", "EdgeSmoothing", Looks::kPatchName, SunShadows::kName, SkyLight::kName, SunRays::kName, LivingWorld::kPlantsName, LivingWorld::kStormsName})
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
        upperFloors();
        LOG_INFO(std::format("[Menu] Compare: {} features off until the shortcut is pressed again", g_comparePaused.size() + (g_comparePicture ? 1 : 0)));
    } else {
        for (ApexPatch* p : g_comparePaused) p->Install();
        upperFloors();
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
std::string CompareLine() { return I18n::Trf("The game without Apex \xC2\xB7 {} to turn it back on", ApexConfig::KeyChordText(Hotkeys::Key(Hotkeys::Action::Compare))); }
// While comparing: a small note top centre (the game as it looks without Apex)
bool CompareNote(bool drawAllowed = true) {
    static std::string cachedText;
    if (g_comparing) {
        cachedText = CompareLine();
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
        if (stop.special == 4) StartPresetSave();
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
        std::lock_guard<std::recursive_mutex> settings(ApexConfig::SettingsLock());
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
            g_search[0] = '\0';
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
        std::lock_guard<std::recursive_mutex> settings(ApexConfig::SettingsLock()); // (a preset's keys apply it here)
        UpdateMenuAvailability();
        UpdateHint();
        if (!g_menuAvailable.load()) { Overlay::SetVisible(false); return HintVisible() || Screen::FpsCounterShown(); }
        if (!Overlay::IsVisible()) { // a closed menu: an open question is over (ImGui's frame count stands still while nothing shows)
            g_confirmResetAll = false;
            g_report.confirmDelete.clear();
            g_profiles.confirmDelete.clear(), g_profiles.confirmUpdate.clear(), g_profiles.confirmReplace.clear();
            Looks::CancelQuestion();
        }
        if (PublicTestPending() && !BannerNeeded() && !Captures::ScreenshotPending()) Overlay::SetVisible(true);
        RunShortcuts();
        // the capture notes (recording, saved, an open session) show with the menu closed too
        return Screen::FpsCounterShown() || BannerNeeded() || HintVisible() || RoomToSavePending() || S3PPQuestionPending() || S3SSTexturesQuestionPending() || PresetPillVisible() || g_comparing || Recorder::SecondsRecorded() >= 0 || ApexCapture::Recording() || Captures::CurrentNote().visible ||
               NoticeAnimationsPending() || LightProbe::Aiming() || g_returnFromProbe.load();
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
