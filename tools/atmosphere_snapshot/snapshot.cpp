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
#include <vector>
#include <toml++/toml.hpp>
#include "imgui.h"
#include "imgui_internal.h"
#include "patch_base.h"
#include "apex_config.h"
#include "apex_version.h"
#include "build_flavor.h"
#include "sky_light.h"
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
// Fog's Advanced: opened (FocusRow on its first row, which stores it open) and with a weather and a part picked
struct OpenShot { SkyLight::Page page; const char* name; int weather, part; };
const OpenShot kOpenShots[] = {{SkyLight::Page::Fog, "-advanced", 0, 0}, {SkyLight::Page::Fog, "-picked", 2, 2}, {SkyLight::Page::Fog, "-picked-night", 4, 4},
                               {SkyLight::Page::Fog, "-night-all", 0, 4}};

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
            for (int state = 0; state < 6; ++state)
                for (const int units : {560, 400}) {
                    if (state == 4 && shot.page != SkyLight::Page::Lamps) continue;
                    if (state == 5 && shot.page != SkyLight::Page::Sun && shot.page != SkyLight::Page::Overall) continue;
                    // By hour and weather's other views: default and changed only
                    if (*view.name && (shot.page != SkyLight::Page::Hours || state > 1)) continue;
                    if (view.sparse && state == 0) continue; // (the few water points are an edit)
                    if (view.mouseX >= 0.0f && units != 560) continue;
                    const OpenShot* opened = open < 0 ? nullptr : &kOpenShots[open];
                    if (opened && (*view.name || opened->page != shot.page || state > 1)) continue;
                    const std::string name = std::string(shot.name) + view.name + (opened ? opened->name : "") + "-" + kStates[state] + "-" + (lang ? "pt" : "en") + "-" + std::to_string(units);
                    if (!only.empty() && name.find(only) == std::string::npos) continue;
                    I18n::SetChoice(lang);
                    VioletTheme::UpdateFonts(io); // the language's script merged, as the menu does between frames
                    SkyLight::OverrideSeasons(view.noSeasons ? 0 : -1);
                    Fixture::SetState(state, view.sparse);
                    g_page = PageSkyLight;
                    g_skyPage = SkyAt(shot.page);
                    if (shot.page == SkyLight::Page::Hours) {
                        SkyLight::OpenStudio(SkyLight::Page::Hub, view.part);
                        SkyLight::ShowStudio(view.part, view.weather, view.moment, view.pick, view.menu, view.confirm);
                    }
                    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) w->StateStorage.Clear(); // nothing stays open from the shot before
                    if (ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true);
                    SkyLight::ShowPick(opened ? opened->weather : 0, opened ? opened->part : 0);
                    if (opened) ApexUi::FocusRow("Edit weather");
                    float height = 640.0f;
                    io.MousePos = view.mouseX >= 0.0f ? ImVec2(view.mouseX, view.mouseY) : ImVec2(-FLT_MAX, -FLT_MAX);
                    ImGuiContext& g = *ImGui::GetCurrentContext();
                    // frames until the toggles' and fades' animations settle (40 at 30 fps) and the window fits the page
                    bool done = false, warned = false;
                    std::vector<double> ms; // each frame's menu time (NewFrame to Render), for the TIME line
                    for (int frame = 0; frame < 90 && !done; ++frame) {
                        io.DisplaySize = ImVec2(static_cast<float>(units), height);
                        io.DeltaTime = 1.0f / 30.0f;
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
                        if (frame < (opened ? 75 : 40) || want != height) {
                            height = want;
                            continue;
                        }
                        done = true;
                        const int h = static_cast<int>(height);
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
                }
    ImGui::DestroyContext();
    std::printf("%d PNG written to %s, %d failed, %d with an ImGui error\n", written, out.string().c_str(), failed, warnings);
    return failed ? 1 : 0;
}
