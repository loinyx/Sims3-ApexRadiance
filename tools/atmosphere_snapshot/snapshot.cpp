// Draws World > Atmosphere as the menu draws it, in the menu window (header, sidebar, page, footer), and writes each
// page to a PNG: the hub with its Style card and every drill-in page, in four states and two window widths. The pages,
// their helpers and the window's parts are the production code (apex_gui.cpp, extracted by extract.py; sky_light.cpp,
// sun_shadows.cpp, Night Lights' patch, the widgets, theme, icons, fonts and translations compiled as they are). Game
// memory is a small fake world (a loaded world by day, or none); every other game-facing function is a stub
// (stubs.cpp, and autostubs that stop the run if they are ever called). Usage: atmosphere_snapshot.exe <png folder>
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <tuple>
#include <vector>
#include <toml++/toml.hpp>
#include "imgui.h"
#include "imgui_internal.h"
#include "patch_base.h"
#include "apex_config.h"
#include "apex_version.h"
#include "build_flavor.h"
#include "sky_light.h"
#include "sky_style_files.h"
#include "sun_shadows.h"
#include "picture.h"
#include "patches/night_lighting.h"
#include "ui/widgets.h"
#include "ui/violet_theme.h"
#include "ui/icons.h"
#include "ui/i18n.h"
#include "ui/logo.h"
#include "ui/logo_data.h"
#include "fixture.h"

using ApexUi::ButtonKind;
using ApexUi::IconId;
using VioletTheme::Col;

// ---- what the extracted page and window reach in apex_gui.cpp (the menu's state; nothing of the game) ----
char g_search[96] = {};
bool g_focusSearch = false;
std::string g_wnSeries;
bool g_wnTop = false;
bool g_menuGameAaOn = false;
bool Loading() { return false; }
bool WelcomeActive() { return false; }
void HideWelcome() {}
bool WhatsNewUnread() { return false; }
bool PageHasNew(int) { return false; }
bool ChangelogUnseen() { return false; }
void ApplyFeatureStateForgetting(const toml::table&) {}
#include "atmosphere.inc"
#include "chrome.inc"

namespace {
constexpr ImTextureID kFontTex = 1, kLogoTex = 2;
// the logo's pixels (ui/logo_data.h, ARGB) for the rasterizer; ui/logo.cpp makes a D3D9 texture of the same pixels
float TexelAlpha(float u, float v) {
    const int n = ApexUi::LogoData::kSize, x = std::clamp(static_cast<int>(u * n), 0, n - 1), y = std::clamp(static_cast<int>(v * n), 0, n - 1);
    return static_cast<float>(ApexUi::LogoData::kPixels[y * n + x] >> 24);
}
float TexelColor(float u, float v, int channel) { // channel 0 blue, 1 green, 2 red
    const int n = ApexUi::LogoData::kSize, x = std::clamp(static_cast<int>(u * n), 0, n - 1), y = std::clamp(static_cast<int>(v * n), 0, n - 1);
    return static_cast<float>((ApexUi::LogoData::kPixels[y * n + x] >> (channel * 8)) & 0xFF);
}
#include "raster.inc"

bool WritePng(const std::filesystem::path& file, const std::vector<BYTE>& bgr, int width, int height) {
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
              SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(width, height));
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    ok = ok && SUCCEEDED(frame->SetPixelFormat(&format)) && IsEqualGUID(format, GUID_WICPixelFormat24bppBGR);
    std::vector<BYTE> rows;
    if (ok) {
        const UINT stride = (static_cast<UINT>(width) * 3 + 3) & ~3u;
        rows.assign(static_cast<size_t>(stride) * height, 0);
        for (int y = 0; y < height; ++y) std::memcpy(&rows[static_cast<size_t>(y) * stride], &bgr[static_cast<size_t>(y) * width * 3], static_cast<size_t>(width) * 3);
        ok = SUCCEEDED(frame->WritePixels(height, stride, static_cast<UINT>(rows.size()), rows.data())) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    }
    for (IUnknown* p : std::initializer_list<IUnknown*>{frame, encoder, stream, factory})
        if (p) p->Release();
    return ok;
}

// MainWindow's layout (apex_gui.cpp; extract.py checks the sizes it copies), without the parts that need the game:
// keys, peek, compare and the download bar. height: the window's, tall enough for the whole page
float g_pageHeight = 0.0f, g_sidebarHeight = 0.0f; // the page's and the sidebar's heights (last frame)
void Window(float width, float height) {
    const float u = ApexUi::Unit();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool drawn = ImGui::Begin(APEX_PRODUCT_NAME "###ApexWindow", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                                                                                ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    if (drawn) {
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        const bool collapsed = ApexConfig::GetUi().sidebarCollapsed || SidebarCompact(ws.x);
        const float headerH = std::floor(kHeaderH * u), footerH = std::floor(kFooterH * u);
        const float sidebarW = std::floor(collapsed ? 56.0f * u : std::clamp(g_sidebarNeeds, 184.0f * u, std::fmax(184.0f * u, ws.x / 3.0f)));
        const float bodyTop = wp.y + headerH + 1.0f;
        const float footerTop = std::floor(wp.y + ws.y - footerH);
        const float bodyH = std::fmax(footerTop - bodyTop, 60.0f * u);
        Header(wp, ws.x, headerH);
        ChromeHLine(wp.y + headerH);
        ChromeHLine(footerTop);
        ChromeVLine(wp.x + sidebarW, wp.y + headerH, footerTop);
        ImGui::SetCursorScreenPos(ImVec2(wp.x, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ApexUi::kSpace2 * u, ApexUi::kSpace3 * u));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Col(VioletTheme::kSidebarBg));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::BeginChild("##Sidebar", ImVec2(sidebarW, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding, 0);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        Sidebar(collapsed);
        g_sidebarHeight = ImGui::GetCurrentWindow()->DC.CursorMaxPos.y - ImGui::GetWindowPos().y + ImGui::GetScrollY() + ImGui::GetStyle().WindowPadding.y;
        ImGui::EndChild();
        ImGui::SetCursorScreenPos(ImVec2(wp.x + sidebarW + 1.0f, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ApexUi::kSpace4 * u, ApexUi::kSpace3 * u));
        static bool s_contentScrolls = false;
        if (!s_contentScrolls)
            for (ImGuiCol c : {ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered, ImGuiCol_ScrollbarGrabActive}) ImGui::PushStyleColor(c, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("##Content", ImVec2(ws.x - sidebarW - 1.0f, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        if (!s_contentScrolls) ImGui::PopStyleColor(3);
        s_contentScrolls = ImGui::GetScrollMaxY() > 0.0f;
        ImGui::PopStyleVar();
        ImGui::PushID(g_page);
        SkyLightPage();
        ImGui::PopID();
        g_pageHeight = ImGui::GetCurrentWindow()->DC.CursorMaxPos.y - ImGui::GetWindowPos().y + ImGui::GetScrollY() + ImGui::GetStyle().WindowPadding.y;
        ImGui::EndChild();
        StatusBar(ImVec2(wp.x, footerTop + 1.0f), ws.x, footerH - 1.0f, collapsed);
        ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y + ws.y - 1.0f));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        SkyLight::MenuFrame();
        // MainWindow's toast for an Atmosphere change (its Undo is the history's)
        std::string change, english, group;
        size_t depth = 0;
        const bool changed = ApexUi::TakeChange(change, &english, &group);
        if ((changed || !ImGui::IsAnyItemActive()) && SkyLight::TakeHistoryMark(depth) && changed) {
            ShowToast(change, {}, english);
            g_toast.sky = true, g_toast.skyDepth = depth, g_toast.seconds = kSkyToastSeconds;
        }
        DrawToast(footerTop);
    }
    ImGui::End();
}

// The textures as the game's DX9 backend has them: the CPU copy is all the rasterizer needs
void SettleTextures() {
    if (ImVector<ImTextureData*>* textures = ImGui::GetDrawData()->Textures)
        for (ImTextureData* t : *textures)
            if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) {
                t->SetTexID(kFontTex);
                t->SetStatus(ImTextureStatus_OK);
            } else if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames > 0) {
                t->SetTexID(ImTextureID_Invalid);
                t->SetStatus(ImTextureStatus_Destroyed);
            }
}

struct Shot { const char* name; SkyLight::Page page; };
const Shot kShots[] = {
    {"hub", SkyLight::Page::Hub},         {"overall", SkyLight::Page::Overall}, {"sun", SkyLight::Page::Sun},     {"sky-clouds", SkyLight::Page::SkyClouds},
    {"weather", SkyLight::Page::Weather}, {"fog", SkyLight::Page::Fog},         {"water", SkyLight::Page::Water}, {"night", SkyLight::Page::Night},
    {"lamps", SkyLight::Page::Lamps},     {"shadows", SkyLight::Page::Shadows}, {"studio", SkyLight::Page::Hours},
};
const char* const kStates[] = {"default", "changed", "off", "noworld", "style", "game"}; // (style: Lamps only; game: Sun and Overall look only)
// The Hour & weather studio's views: a part (StudioParts' index), a weather (0..3, 4 Any), a moment zoomed to (-1: the
// whole day), the point nearest a clock hour picked (-1: none), menu 1 its ⋯, 2 / 3 the copy dialogs, Put back's
// question, the mouse resting at a spot of the 560-wide window (only that width is drawn then), the fixture's few water
// points, no Seasons. The first is the studio as the hub opens it
struct HoursShot {
    const char* name;
    int part = 7, weather = 4, moment = -1;
    float pick = -1.0f;
    int menu = 0;
    bool confirm = false;
    float mouseX = -1.0f, mouseY = -1.0f;
    bool sparse = false, noSeasons = false;
};
const HoursShot kHoursShots[] = {
    {""},
    {"-point", 7, 4, -1, 18.4f},
    {"-zoomed", 7, 4, 4, 18.4f},
    {"-clear-noon", 7, 0, -1, 12.0f},
    {"-sunlight-night", 0, 4, 0, 2.0f},
    {"-clouds", 9, 2, -1, 9.0f},
    {"-water-few", 17, 0, -1, 12.0f, 0, false, -1.0f, -1.0f, true},
    {"-water-few-confirm", 17, 0, -1, 12.0f, 0, true, -1.0f, -1.0f, true},
    {"-menu", 7, 4, -1, 18.4f, 1},
    {"-copy", 7, 0, -1, -1.0f, 2},
    {"-copy-moment", 7, 0, -1, -1.0f, 3},
    {"-hover", 7, 4, -1, -1.0f, 0, false, 330.0f, 330.0f},
    {"-zoomed-hover", 7, 4, 4, 18.4f, 0, false, 420.0f, 330.0f},
    {"-noseasons", 7, 0, -1, 18.4f, 0, false, -1.0f, -1.0f, false, true},
};
// The header and the menus as the player opens them (default and changed only): the header's ⋯ clicked (every drill-in
// page), the hold eye held down and the mouse resting on the ⋯ (its tooltip) (changed only); on the hub the Style card's ⋯
// and a style's ⋯ in the open list (a style of the player's put in Sky styles for the picture)
struct UiShot { const char* name; int kind; }; // 1 click the ⋯, 2 hold the eye, 3 rest on the ⋯, 4 the Style ⋯, 5 a list item's ⋯
const UiShot kUiShots[] = {{"-more", 1}, {"-held", 2}, {"-tip", 3}, {"-stylemenu", 4}, {"-itemmenu", 5}};

// ---- rect checks: the header's squares and the open menu, measured (screen pixels, half a pixel of slack) ----
int g_rectFails = 0;
void Expect(bool ok, const std::string& shot, const char* what, float got, float want) {
    if (ok) return;
    ++g_rectFails;
    std::printf("RECT %s: %s (%.2f, want %.2f)\n", shot.c_str(), what, got, want);
}
void Near(const std::string& shot, const char* what, float got, float want, float slack = 0.5f) { Expect(std::fabs(got - want) <= slack, shot, what, got, want); }
float Cy(const ApexUi::ProbeRect& r) { return (r.min.y + r.max.y) * 0.5f; }
// The drill-in header: three equal squares centred on the title block, the last on the cards' right edge, kSpace2 apart,
// kSpace3 at least from the text
void CheckHeader(const std::string& shot) {
    const ApexUi::LayoutProbe& p = ApexUi::Probe();
    if (p.back.max.x <= 0.0f) return; // (the hub: no drill-in header)
    const float u = ApexUi::Unit(), side = ApexUi::kHeaderButton * u;
    Near(shot, "back width", p.back.max.x - p.back.min.x, side);
    Near(shot, "back height", p.back.max.y - p.back.min.y, side);
    Near(shot, "back centred on the title block", Cy(p.back), Cy(p.block));
    const ApexUi::ProbeRect* last = nullptr;
    for (const auto& [on, r, name] : {std::tuple{p.hasHold, &p.hold, "hold"}, std::tuple{p.hasMore, &p.more, "more"}}) {
        if (!on) continue;
        Near(shot, (std::string(name) + " width").c_str(), r->max.x - r->min.x, side);
        Near(shot, (std::string(name) + " height").c_str(), r->max.y - r->min.y, side);
        Near(shot, (std::string(name) + " centred with back").c_str(), Cy(*r), Cy(p.back));
        if (last) Near(shot, "gap between the squares", r->min.x - last->max.x, ApexUi::kSpace2 * u);
        last = r;
    }
    if (!last) return;
    Near(shot, "right-most square on the header's right edge", last->max.x, p.contentRight);
    const ApexUi::ProbeRect& first = p.hasHold ? p.hold : p.more;
    Expect(p.title.max.x <= first.min.x - ApexUi::kSpace3 * u + 0.5f, shot, "title clear of the squares", p.title.max.x, first.min.x - ApexUi::kSpace3 * u);
    Expect(p.block.max.x <= first.min.x - ApexUi::kSpace3 * u + 0.5f, shot, "sentence clear of the squares", p.block.max.x, first.min.x - ApexUi::kSpace3 * u);
    // the cards' right edge: every card of the page (children of the content area)
    const ImGuiWindow* content = nullptr;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && w->ParentWindow && !w->ParentWindow->ParentWindow && std::strstr(w->Name, "/##Content_")) content = w;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && content && w->ParentWindow == content && (w->ChildFlags & ImGuiChildFlags_Borders))
            Near(shot, (std::string("card right edge ") + std::strrchr(w->Name, '/')).c_str(), w->Pos.x + w->Size.x, last->max.x);
}
// Every tooltip, menu, list and popover shown stays inside the window, kSpace2 from its edges (a tooltip by the mouse)
void CheckFloating(const std::string& shot, float winW, float winH) {
    const float m = ApexUi::kSpace2 * ApexUi::Unit();
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (!w->Active || w->Hidden || !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup))) continue;
        const std::string what = std::string(w->Flags & ImGuiWindowFlags_Tooltip ? "tooltip" : "popup") + " inside the window";
        Expect(w->Pos.x >= m - 0.5f && w->Pos.y >= m - 0.5f, shot, (what + " (top left)").c_str(), std::fmin(w->Pos.x, w->Pos.y), m);
        Expect(w->Pos.x + w->Size.x <= winW - m + 0.5f, shot, (what + " (right)").c_str(), w->Pos.x + w->Size.x, winW - m);
        Expect(w->Pos.y + w->Size.y <= winH - m + 0.5f, shot, (what + " (bottom)").c_str(), w->Pos.y + w->Size.y, winH - m);
    }
}
// The open action menu: inside the window, one icon and text column, equal rows of at least kMenuRow, the icon on the
// text's line; hung under (or over) the button that opened it, on its side
void CheckMenu(const std::string& shot, float winW, float winH, const ApexUi::ProbeRect* anchor) {
    const ApexUi::LayoutProbe& p = ApexUi::Probe();
    const float u = ApexUi::Unit(), m = ApexUi::kSpace2 * u;
    if (p.items == 0 || p.menu.max.x <= 0.0f) return Expect(false, shot, "a menu is open", 0.0f, 1.0f);
    Expect(p.menu.min.x >= m - 0.5f && p.menu.min.y >= m - 0.5f, shot, "menu inside the window (top left)", std::fmin(p.menu.min.x, p.menu.min.y), m);
    Expect(p.menu.max.x <= winW - m + 0.5f, shot, "menu inside the window (right)", p.menu.max.x, winW - m);
    Expect(p.menu.max.y <= winH - m + 0.5f, shot, "menu inside the window (bottom)", p.menu.max.y, winH - m);
    for (int k = 0; k < p.items; ++k) {
        Near(shot, "item left edge", p.item[k].min.x, p.item[0].min.x);
        Near(shot, "item right edge", p.item[k].max.x, p.item[0].max.x);
        Near(shot, "item inside the menu (right)", std::fmin(p.item[k].max.x, p.menu.max.x - m), p.item[k].max.x);
        Near(shot, "icon column", p.icon[k].min.x, p.icon[0].min.x);
        Near(shot, "text column", p.text[k].min.x, p.text[0].min.x);
        Expect(p.item[k].max.y - p.item[k].min.y >= ApexUi::kMenuRow * u - 0.5f, shot, "item height", p.item[k].max.y - p.item[k].min.y, ApexUi::kMenuRow * u);
        // (one line: the icon and the capitals centred on the row; wrapped: the icon on the first line)
        const bool oneLine = p.text[k].max.y - p.text[k].min.y < ImGui::GetTextLineHeight() * 1.5f && p.item[k].max.y - p.item[k].min.y < ApexUi::kMenuRow * u + 0.5f;
        Near(shot, "icon centred on its row or first line", Cy(p.icon[k]), oneLine ? Cy(p.item[k]) : Cy(p.text[k]), 0.5f);
        Expect(p.text[k].max.x <= p.item[k].max.x - ApexUi::kSpace3 * u + 0.5f, shot, "text inside its row", p.text[k].max.x, p.item[k].max.x - ApexUi::kSpace3 * u);
    }
    if (!anchor) return;
    const bool right = (anchor->min.x + anchor->max.x) * 0.5f > winW * 0.5f;
    Near(shot, "menu on the button's side", right ? p.menu.max.x : p.menu.min.x, right ? anchor->max.x : anchor->min.x);
    const bool below = p.menu.min.y >= anchor->max.y;
    Near(shot, "menu kSpace1 from its button", below ? p.menu.min.y - anchor->max.y : anchor->min.y - p.menu.max.y, ApexUi::kSpace1 * u);
}

// Fog's Advanced: opened (FocusRow on its first row, which stores it open) and with a weather and a part picked
struct OpenShot { SkyLight::Page page; const char* name; int weather, part; };
const OpenShot kOpenShots[] = {{SkyLight::Page::Fog, "-advanced", 0, 0}, {SkyLight::Page::Fog, "-picked", 2, 2}, {SkyLight::Page::Fog, "-picked-night", 4, 4},
                               {SkyLight::Page::Fog, "-night-all", 0, 4}};
// The micro-interactions (changed state, after the page settled): the mouse on a changed row (its "↺ Style"), a drag
// near the style's value (snapped, the value amber), a drag let go (the toast with Undo), a double-click on the row and
// the keys (rect and value checks only: their picture is the settled page), Back to the hub (its row lit for a moment)
enum class Micro { Hover, Snap, Toast, Twice, TwiceTrack, Keys, Back };
struct MicroShot { SkyLight::Page page; const char* name; const char* row; Micro mode; };
const MicroShot kMicroShots[] = {
    {SkyLight::Page::Sun, "-hover", "Sun height", Micro::Hover},     {SkyLight::Page::Lamps, "-hover", "Lamp warmth", Micro::Hover},
    {SkyLight::Page::Sun, "-snap", "Sun height", Micro::Snap},       {SkyLight::Page::Lamps, "-snap", "Lamp warmth", Micro::Snap},
    {SkyLight::Page::Sun, "-toast", "Sun height", Micro::Toast},     {SkyLight::Page::Lamps, "-twice", "Lamp warmth", Micro::Twice},
    {SkyLight::Page::Sun, "-twice-track", "Sun height", Micro::TwiceTrack}, {SkyLight::Page::Sun, "-keys", "Sun height", Micro::Keys},       {SkyLight::Page::Hub, "-back", "Sun", Micro::Back},
};
constexpr int kSettle = 40; // frames before a micro-interaction starts
int g_microFails = 0;
void MicroCheck(bool ok, const std::string& name, const char* what) {
    if (!ok) ++g_microFails, std::printf("FAIL %s: %s\n", name.c_str(), what);
}
float GrabX(const ApexUi::SliderProbe& p, float v) { return p.x0 + (p.x1 - p.x0) * (v - p.min) / (p.max - p.min); }
// One frame of a micro-interaction (f: frames since it started); true when the picture is ready
bool MicroStep(const MicroShot& m, int f, const std::string& name) {
    ImGuiIO& io = ImGui::GetIO();
    const ApexUi::SliderProbe& p = ApexUi::ProbedSlider();
    static ApexUi::SliderProbe rest; // the row before the mouse came
    static size_t depth = 0;         // the undo history's then
    if (f == 0) depth = SkyLight::HistoryDepth();
    const float y = 0.5f * (p.trackMin.y + p.trackMax.y);
    if (m.mode != Micro::Back && f == 0) {
        MicroCheck(p.frame >= 0, name, "the row was not drawn");
        if (p.frame < 0) return true;
        rest = p;
    }
    switch (m.mode) {
    case Micro::Hover: {
        if (f == 0) io.AddMousePosEvent(p.rowMin.x + 2.0f, p.rowMin.y + 2.0f);
        if (f < 3) return false;
        MicroCheck(p.resetMax.x > p.resetMin.x, name, "no Reset on the hovered changed row");
        // (centred on the label's line, inside the row: left of the track beside it, or above the track under it)
        const float rc = 0.5f * (p.resetMin.y + p.resetMax.y);
        MicroCheck(p.resetMin.x >= p.rowMin.x && p.resetMax.x <= p.rowMax.x && rc > p.rowMin.y && (p.resetMax.x <= p.trackMin.x || rc < p.trackMin.y), name,
                   "the Reset is outside its row's label line");
        MicroCheck(p.rowMin.y == rest.rowMin.y && p.rowMax.y == rest.rowMax.y && p.trackMin.x == rest.trackMin.x && p.trackMax.x == rest.trackMax.x, name,
                   "the row moved when hovered");
        return true;
    }
    case Micro::Snap:
    case Micro::Toast: {
        const float to = m.mode == Micro::Snap ? rest.def + 0.02f * (rest.max - rest.min) : rest.value + 0.5f * (rest.def - rest.value); // (halfway to the style's: clear of its snap)
        if (f == 0) io.AddMousePosEvent(GrabX(rest, rest.value), y);
        if (f == 1) io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        if (f >= 2 && f <= 5) io.AddMousePosEvent(GrabX(rest, rest.value + (to - rest.value) * static_cast<float>(f - 1) / 4.0f), y);
        if (m.mode == Micro::Toast && f == 7) io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        if (f < (m.mode == Micro::Toast ? 17 : 9)) return false; // (the toast faded in)
        MicroCheck(p.trackMin.x == rest.trackMin.x && p.trackMax.x == rest.trackMax.x, name, "the track moved while dragged");
        if (m.mode == Micro::Snap) {
            MicroCheck(p.value == rest.def, name, "a drag 2 % from the style's value did not sit on it");
            MicroCheck(p.valueColor != rest.valueColor, name, "the snapped value is not tinted");
        } else {
            MicroCheck(p.value != rest.value && p.value != rest.def, name, "the drag changed nothing");
            MicroCheck(SkyLight::HistoryDepth() == depth + 1, name, "the drag is not one undo step");
            MicroCheck(g_toast.active && g_toast.sky && g_toast.skyDepth == depth, name, "no toast with the history's Undo");
        }
        return true;
    }
    case Micro::Twice:
    case Micro::TwiceTrack: { // (on the track: the first click moves the grab, the second puts it back; one step)
        const bool track = m.mode == Micro::TwiceTrack;
        const float x = track ? GrabX(rest, rest.min + 0.9f * (rest.max - rest.min)) : p.rowMin.x + 2.0f, yl = track ? y : p.rowMin.y + 2.0f;
        if (f == 0) io.AddMousePosEvent(x, yl);
        if (f == 1 || f == 3) io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        if (f == 2 || f == 4) io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        if (f < 7) return false;
        MicroCheck(p.value == rest.def, name, "a double-click on the row did not put the style's value back");
        MicroCheck(SkyLight::HistoryDepth() == depth + 1 && g_toast.active && g_toast.sky && g_toast.skyDepth == depth, name,
                   "the double-click is not one undo step with its toast");
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        return f >= 9;
    }
    case Micro::Keys: {
        // a click on the grab focuses it; Right +1, Shift+Left -10, Home the style's value
        if (f == 0) io.AddMousePosEvent(GrabX(rest, rest.value), y);
        if (f == 1) io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        if (f == 2) io.AddMouseButtonEvent(ImGuiMouseButton_Left, false), io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        static float clicked = 0.0f;
        if (f == 4) clicked = p.value, io.AddKeyEvent(ImGuiKey_RightArrow, true);
        if (f == 5) io.AddKeyEvent(ImGuiKey_RightArrow, false);
        if (f == 7) {
            MicroCheck(p.value == clicked + 1.0f, name, "Right did not add one step");
            io.AddKeyEvent(ImGuiMod_Shift, true), io.AddKeyEvent(ImGuiKey_LeftArrow, true);
        }
        if (f == 8) io.AddKeyEvent(ImGuiKey_LeftArrow, false), io.AddKeyEvent(ImGuiMod_Shift, false);
        if (f == 10) {
            MicroCheck(p.value == clicked - 9.0f, name, "Shift+Left did not take ten steps");
            io.AddKeyEvent(ImGuiKey_Home, true);
        }
        if (f == 11) io.AddKeyEvent(ImGuiKey_Home, false);
        if (f < 13) return false;
        MicroCheck(p.value == rest.def, name, "Home did not put the style's value back");
        return true;
    }
    case Micro::Back:
        if (f == 0) g_skyPage = SkyAt(SkyLight::Page::Hub);
        return f >= 5; // (the slide is over, the row still lit)
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: atmosphere_snapshot.exe <png folder> [name filter]\n");
        return 2;
    }
    const std::filesystem::path out = std::filesystem::absolute(argv[1]);
    const std::string only = argc > 2 ? argv[2] : "";
    std::filesystem::create_directories(out);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 3;
    if (!Fixture::Start()) return 4;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigErrorRecoveryEnableAssert = false;
    io.ConfigErrorRecoveryEnableTooltip = false; // (never in the pictures)
    ImGui::GetCurrentContext()->DebugLogFlags &= ~ImGuiDebugLogFlags_OutputToTTY; // (its errors become one WARN line a picture)
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures; // as the game's DX9 backend: glyphs rasterised on demand
    io.Fonts->TexDesiredFormat = ImTextureFormat_RGBA32;
    VioletTheme::ApplyStyle(ImGui::GetStyle());
    VioletTheme::LoadFonts(io);
    int written = 0, failed = 0, warnings = 0;
    for (const int lang : {0, 1})
        for (const Shot& shot : kShots)
            for (const HoursShot& view : kHoursShots) // (the first view only on the other pages)
            for (int open = -1; open < static_cast<int>(IM_COUNTOF(kOpenShots)); ++open)
            for (int uiAt = -1; uiAt < static_cast<int>(IM_COUNTOF(kUiShots)); ++uiAt)
            for (int micro = -1; micro < static_cast<int>(IM_COUNTOF(kMicroShots)); ++micro)
            for (int state = 0; state < 6; ++state)
                for (const int units : {560, 400}) {
                    if (state == 4 && shot.page != SkyLight::Page::Lamps) continue;
                    if (state == 5 && shot.page != SkyLight::Page::Sun && shot.page != SkyLight::Page::Overall) continue;
                    // By hour and weather's other views: default and changed only
                    if (*view.name && (shot.page != SkyLight::Page::Hours || state > 1)) continue;
                    if (view.sparse && state == 0) continue; // (the few water points are an edit)
                    const OpenShot* opened = open < 0 ? nullptr : &kOpenShots[open];
                    if (opened && (*view.name || opened->page != shot.page || state > 1)) continue;
                    const UiShot* ui = uiAt < 0 ? nullptr : &kUiShots[uiAt];
                    const MicroShot* mi = micro < 0 ? nullptr : &kMicroShots[micro];
                    if (ui && mi) continue; // (one kind of hand per picture)
                    if (mi && (*view.name || opened || mi->page != shot.page || state != 1)) continue;
                    const bool hub = shot.page == SkyLight::Page::Hub, holdless = shot.page == SkyLight::Page::Shadows || shot.page == SkyLight::Page::Lamps;
                    if (ui && (*view.name || opened || state > 1 || (ui->kind >= 4) != hub || (ui->kind == 2 && holdless) || ((ui->kind == 2 || ui->kind == 3) && state != 1)))
                        continue;
                    const std::string name = std::string(shot.name) + view.name + (opened ? opened->name : "") + (ui ? ui->name : "") + (mi ? mi->name : "") + "-" + kStates[state] + "-" + (lang ? "pt" : "en") + "-" + std::to_string(units);
                    if (!only.empty() && name.find(only) == std::string::npos) continue;
                    I18n::SetChoice(lang);
                    VioletTheme::UpdateFonts(io); // the language's script merged, as the menu does between frames
                    SkyLight::OverrideSeasons(view.noSeasons ? 0 : -1);
                    Fixture::SetState(state, view.sparse);
                    g_page = PageSkyLight;
                    g_skyPage = SkyAt(mi && mi->mode == Micro::Back ? SkyLight::Page::Sun : shot.page);
                    g_toast.active = false; // (a micro-interaction's toast is its own picture's)
                    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                    ApexUi::ProbeSlider(mi ? mi->row : "");
                    if (shot.page == SkyLight::Page::Hours) {
                        SkyLight::OpenStudio(SkyLight::Page::Hub, view.part);
                        SkyLight::ShowStudio(view.part, view.weather, view.moment, view.pick, view.menu, view.confirm);
                    }
                    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) w->StateStorage.Clear(); // nothing stays open from the shot before
                    if (ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true);
                    SkyLight::ShowPick(opened ? opened->weather : 0, opened ? opened->part : 0);
                    if (opened) ApexUi::FocusRow("Edit weather");
                    if (ui && ui->kind == 5) { // a style of the player's, for its ⋯ in the list (gone after the picture)
                        SkyLight::StyleFile mine;
                        mine.name = "Golden hour", mine.origin = "mine";
                        std::string stored, why;
                        if (!SkyLight::Files::Store("Golden hour.apexsky", mine, stored, &why)) std::printf("FAIL %s: no style file (%s)\n", name.c_str(), why.c_str());
                    }
                    float height = 640.0f;
                    // (a spot of the 560-wide page: at 400 the same place of the page, whose content runs from 73 to 376 there,
                    // 201 to 536 at 560, and starts one wrapped sentence line lower)
                    const ImVec2 spot = units == 560 ? ImVec2(view.mouseX, view.mouseY) : ImVec2(73.0f + (view.mouseX - 201.0f) * 303.0f / 335.0f, view.mouseY + 17.0f);
                    io.MousePos = view.mouseX >= 0.0f ? (mi ? ImVec2(view.mouseX, view.mouseY) : spot) : ImVec2(-FLT_MAX, -FLT_MAX);
                    io.MouseDown[0] = false;
                    ApexUi::ProbeRect anchor{};
                    io.AddMousePosEvent(io.MousePos.x, io.MousePos.y); // (over a micro-interaction's last mouse event)
                    // (and its keys; a popup opened with no mouse opens where the mouse last was: the same place in every run)
                    ImGui::GetCurrentContext()->NavCursorVisible = false, ImGui::GetCurrentContext()->NavHighlightItemUnderNav = false;
                    ImGui::GetCurrentContext()->MouseLastValidPos = ImVec2(0.0f, 0.0f);
                    ImGuiContext& g = *ImGui::GetCurrentContext();
                    // frames until the toggles' and fades' animations settle (40 at 30 fps) and the window fits the page
                    bool done = false, warned = false;
                    std::vector<double> ms; // each frame's menu time (NewFrame to Render), for the TIME line
                    for (int frame = 0; frame < 90 && !done; ++frame) {
                        io.DisplaySize = ImVec2(static_cast<float>(units), height);
                        io.DeltaTime = 1.0f / 30.0f;
                        if (ui) { // the player's hand: on the button from frame 20, pressed on 21, released on 22 (held: never)
                            const ApexUi::LayoutProbe& pr = ApexUi::Probe();
                            const ApexUi::ProbeRect& target = ui->kind == 2 ? pr.hold : pr.more;
                            if (frame == 20 && ui->kind <= 3) anchor = target, io.MousePos = ImVec2((target.min.x + target.max.x) * 0.5f, Cy(target));
                            if (frame == 20 && ui->kind >= 4) SkyLight::ShowStyleMenu(ui->kind - 3);
                            if (frame == 25 && ui->kind == 5) SkyLight::ShowStyleMenu(3); // (the list in place first)
                            if ((ui->kind == 1 && frame == 21) || (ui->kind == 2 && frame >= 21)) io.MouseDown[0] = true;
                            if (ui->kind == 1 && frame == 22) io.MouseDown[0] = false;
                        }
                        ApexUi::Probe().back = ApexUi::Probe().hold = ApexUi::Probe().more = {}; // (what this frame's header draws)
                        LARGE_INTEGER t0, t1, f;
                        QueryPerformanceCounter(&t0);
                        ImGui::NewFrame();
                        Window(static_cast<float>(units), height);
                        ImGui::Render();
                        QueryPerformanceCounter(&t1);
                        QueryPerformanceFrequency(&f);
                        ms.push_back(static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart));
                        SettleTextures();
                        // an ImGui error is the production code's (as the game's log would show it): the page is still drawn
                        const char* e = std::strstr(g.DebugLogBuf.c_str(), "[imgui-error] ");
                        while (e && !std::strncmp(e + 14, "(current settings", 17)) e = std::strstr(e + 1, "[imgui-error] ");
                        if (e && !warned) {
                            const char* end = std::strchr(e, '\n');
                            std::printf("WARN %s: %.*s\n", name.c_str(), static_cast<int>(end ? end - e : std::strlen(e)), e);
                            warned = true;
                            ++warnings;
                        }
                        g.DebugLogBuf.clear();
                        g.DebugLogIndex.clear();
                        // the whole page and the whole sidebar: header + body + footer, never under the menu's default 640
                        const float u = ApexUi::Unit();
                        const float want = std::fmax(640.0f, std::ceil(std::floor(kHeaderH * u) + 1.0f + std::fmax(g_pageHeight, g_sidebarHeight) + std::floor(kFooterH * u) + 1.0f));
                        // (an opened Advanced: until FocusRow's pulse is over)
                        if (frame < (opened ? 75 : kSettle) || want != height) {
                            height = want;
                            continue;
                        }
                        if (mi && !MicroStep(*mi, frame - kSettle, name)) continue;
                        done = true;
                        const int h = static_cast<int>(height);
                        CheckHeader(name);
                        CheckFloating(name, static_cast<float>(units), height);
                        if (ui && (ui->kind == 1 || ui->kind >= 4)) {
                            const ApexUi::ProbeRect& by = ApexUi::Probe().anchor; // (the header's ⋯: the square clicked)
                            if (ui->kind == 1) Near(name, "menu hangs from the clicked square", by.min.x + by.max.y, anchor.min.x + anchor.max.y);
                            CheckMenu(name, static_cast<float>(units), height, by.max.x > 0.0f ? &by : nullptr);
                            if (by.max.x <= 0.0f) Expect(false, name, "menu hangs from its button", 0.0f, 1.0f);
                        }
                        const auto file = out / (name + ".png");
                        if (WritePng(file, Rasterize(units, h), units, h)) {
                            ++written;
                            std::vector<double> warm(ms.begin() + std::min<size_t>(5, ms.size()), ms.end());
                            std::sort(warm.begin(), warm.end());
                            std::printf("%s  TIME first %.3f ms, median %.3f ms, max %.3f ms\n", file.filename().string().c_str(), ms.front(),
                                        warm.empty() ? 0.0 : warm[warm.size() / 2], warm.empty() ? 0.0 : warm.back());
                        } else
                            std::printf("FAIL %s: the PNG could not be written\n", name.c_str());
                    }
                    if (!done) ++failed;
                    if (ui && ui->kind == 5) {
                        DeleteFileW((SkyLight::Files::Folder() + L"Golden hour.apexsky").c_str());
                        SkyLight::ShowStyleMenu(0); // (the list is read again)
                    }
                    io.MouseDown[0] = false;
                }
    ImGui::DestroyContext();
    std::printf("%d PNG written to %s, %d failed, %d with an ImGui error, %d rect checks failed, %d micro-interaction checks failed\n", written, out.string().c_str(), failed, warnings, g_rectFails, g_microFails);
    return failed || g_rectFails || g_microFails ? 1 : 0;
}
