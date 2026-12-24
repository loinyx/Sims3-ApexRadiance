// Runs the real menu outside the game: apex_gui.cpp is compiled into this file, a script gives it input (README.md, "Scripts")
// and each stop is written as a picture (.png) and as the shapes it drew (.geo, read by rules.py).
#include "apex_gui.cpp"
#include "features/looks_fx.h"
#include "tools/atmosphere_snapshot/fixture.h"
#include "tools/menu_check/model.h"
#include "third_party/miniz/miniz.h"
#include "ui/logo_data.h"
#include <array>

extern bool g_overlayVisible;

namespace MenuCheck {
struct Text {
    std::string text;
    ImVec2 min, max;
};
std::vector<Text> g_texts;                  // the last frame's, to find what a script clicks
std::vector<std::pair<Text, bool>> g_folds; // "Advanced" rows of the last frame: open?
std::string g_geo;                          // the recorded frame's shapes, one per line
std::vector<std::string> g_errors;
bool g_record = false;
int g_lists = 0;                            // dropdowns drawn so far (their chevrons)
ImVec4 g_lastFill;
std::string g_layer;                        // the window being drawn in: a popup is checked on its own

std::string OneLine(const char* begin, const char* end) {
    std::string s(begin, end);
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}
// Is the last item a part of ColorField? What it draws is in the player's color: no theme has it
bool PlayersColor() {
    const ImGuiID id = ImGui::GetCurrentContext()->LastItemData.ID;
    return id && std::ranges::any_of(std::array{"##Swatch", "##Idea", "##Strip", "##Hex"}, [&](const char* part) { return ImGui::GetID(part) == id; });
}
void Line(char kind, ImVec4 box, float size, unsigned color, const ImVec4& clip, const std::string& text) {
    g_geo += std::format("{}\t{:.2f}\t{:.2f}\t{:.2f}\t{:.2f}\t{:.2f}\t{:08x}\t{:.0f},{:.0f},{:.0f},{:.0f}\t{}\t{}\t{}\n", kind, box.x, box.y, box.z, box.w, size,
                         color, clip.x, clip.y, clip.z, clip.w, text, g_layer, PlayersColor() ? "player" : "");
}
bool Recorded(const ImDrawList* dl) {
    if (!g_record) return false;
    const std::string_view owner = dl->_OwnerName ? dl->_OwnerName : "";
    g_layer = owner.substr(0, owner.find('/'));
    for (const char* over : {"##Notice", "##UndoToast"}) // (over the page, each on its own)
        if (owner.find(std::string("/") + over) != owner.npos) g_layer = over;
    if (g_layer == "Page" || g_layer.ends_with("###ApexWindow")) g_layer.clear(); // (else "##Popup_...", "##Tooltip_00", "##Combo_00" or a dialog's name)
    return !owner.starts_with("Debug##"); // (ImGui's own fallback window)
}

// Does a line of a wrapped text end inside a word? Not at a space, after a mark (but the dot of a file's name) or between
// characters of a script without spaces
bool BreaksWord(const char* line, const char* cut, const char* end) {
    if (cut < end && cut[-1] == '.' && std::isalnum(static_cast<unsigned char>(*cut))) return true;
    if (cut >= end || *cut == ' ' || *cut == '\n' || cut[-1] == ' ' || std::strchr(".,;:!?-/\\_)", cut[-1])) return false;
    if (static_cast<unsigned char>(*cut) >= 0xE0) return false;
    for (const char* k = cut - 1; k >= line && k > cut - 4; --k)
        if (static_cast<unsigned char>(*k) >= 0xE0) return false;
    return true;
}
void SeeText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, unsigned color, const char* begin, const char* end, float wrap, const ImVec4* fine) {
    if (!end) end = begin + std::strlen(begin);
    if (!font) font = ImGui::GetFont();
    if (size <= 0.0f) size = ImGui::GetFontSize();
    if (begin == end) return;
    ImVec4 clip = dl->_CmdHeader.ClipRect;
    if (fine) clip = ImVec4(std::max(clip.x, fine->x), std::max(clip.y, fine->y), std::min(clip.z, fine->z), std::min(clip.w, fine->w));
    const ImVec2 area = font->CalcTextSizeA(size, FLT_MAX, wrap, begin, end), max(pos.x + area.x, pos.y + area.y);
    if (max.y > clip.y && pos.y < clip.w && max.x > clip.x && pos.x < clip.z) g_texts.push_back({std::string(begin, end), pos, max});
    if (!Recorded(dl)) return;
    float y = pos.y;
    for (const char* line = begin; line < end; y += size) { // each line on its own: a chip may stand after a short last one
        if (*line == '\n') { ++line; continue; }
        const char* newline = static_cast<const char*>(std::memchr(line, '\n', end - line));
        const char* cut = newline ? newline : end;
        if (wrap > 0.0f) cut = std::max(font->CalcWordWrapPosition(size, line, cut, wrap), line + 1);
        const ImVec4 box(pos.x, y, pos.x + font->CalcTextSizeA(size, FLT_MAX, 0.0f, line, cut).x, y + size);
        Line('T', box, size, color, clip, OneLine(line, cut));
        if (wrap > 0.0f && BreaksWord(line, cut, end)) Line('E', box, size, color, clip, OneLine(begin, end));
        line = cut;
        if (line < end && *line == '\n') ++line;
        else while (line < end && *line == ' ') ++line;
    }
}
void SeeBox(ImDrawList* dl, char kind, ImVec2 min, ImVec2 max, float rounding, unsigned color) {
    if (kind == 'F') g_lastFill = ImVec4(min.x, min.y, max.x, max.y);
    if (Recorded(dl)) Line(kind, ImVec4(min.x, min.y, max.x, max.y), rounding, color, dl->_CmdHeader.ClipRect, "");
}
} // namespace MenuCheck

// The linker sends the menu's drawing calls through these (run.py: --wrap for each name here), so ImGui stays untouched
#define WRAP(result, name, symbol, ...)                                                                                      \
    extern "C" __attribute__((thiscall)) result real_##name(__VA_ARGS__) asm("___real_" symbol);                             \
    extern "C" __attribute__((thiscall)) result wrap_##name(__VA_ARGS__) asm("___wrap_" symbol);                             \
    extern "C" __attribute__((thiscall)) result wrap_##name(__VA_ARGS__)
#define WRAP_FREE(result, name, symbol, ...)                                                                                 \
    extern "C" result real_##name(__VA_ARGS__) asm("___real_" symbol);                                                       \
    extern "C" result wrap_##name(__VA_ARGS__) asm("___wrap_" symbol);                                                       \
    extern "C" result wrap_##name(__VA_ARGS__)

WRAP(void, TextAt, "_ZN10ImDrawList7AddTextERK6ImVec2jPKcS4_", ImDrawList* dl, const ImVec2& pos, ImU32 color, const char* begin, const char* end) {
    MenuCheck::SeeText(dl, nullptr, 0.0f, pos, color, begin, end, 0.0f, nullptr);
    real_TextAt(dl, pos, color, begin, end);
}
WRAP(void, TextWith, "_ZN10ImDrawList7AddTextEP6ImFontfRK6ImVec2jPKcS6_fPK6ImVec4", ImDrawList* dl, ImFont* font, float size, const ImVec2& pos, ImU32 color,
     const char* begin, const char* end, float wrap, const ImVec4* fine) {
    MenuCheck::SeeText(dl, font, size, pos, color, begin, end, wrap, fine);
    real_TextWith(dl, font, size, pos, color, begin, end, wrap, fine);
}
// (what a text field shows)
WRAP(void, TextField, "_ZN6ImFont10RenderTextEP10ImDrawListfRK6ImVec2jRK6ImVec4PKcS9_fi", ImFont* font, ImDrawList* dl, float size, const ImVec2& pos, ImU32 color,
     const ImVec4& clip, const char* begin, const char* end, float wrap, ImDrawTextFlags flags) {
    const bool scrolls = pos.x < clip.x || pos.x + font->CalcTextSizeA(size, FLT_MAX, wrap, begin, end).x > clip.z; // (longer than its field: not cut)
    const bool was = std::exchange(MenuCheck::g_record, MenuCheck::g_record && !scrolls);
    MenuCheck::SeeText(dl, font, size, pos, color, begin, end, wrap, &clip);
    MenuCheck::g_record = was;
    real_TextField(font, dl, size, pos, color, clip, begin, end, wrap, flags);
}
WRAP(void, Outline, "_ZN10ImDrawList7AddRectERK6ImVec2S2_jffi", ImDrawList* dl, const ImVec2& min, const ImVec2& max, ImU32 color, float rounding, float thickness,
     ImDrawFlags flags) {
    MenuCheck::SeeBox(dl, 'S', min, max, rounding, color);
    real_Outline(dl, min, max, color, rounding, thickness, flags);
}
WRAP(void, Fill, "_ZN10ImDrawList13AddRectFilledERK6ImVec2S2_jfi", ImDrawList* dl, const ImVec2& min, const ImVec2& max, ImU32 color, float rounding, ImDrawFlags flags) {
    MenuCheck::SeeBox(dl, color == ImGui::GetColorU32(ImGuiCol_TextSelectedBg) ? 'D' : 'F', min, max, rounding, color); // (a selection lies behind the words, it does not hold them)
    real_Fill(dl, min, max, color, rounding, flags);
}
WRAP(void, Gradation, "_ZN10ImDrawList23AddRectFilledMultiColorERK6ImVec2S2_jjjj", ImDrawList* dl, const ImVec2& min, const ImVec2& max, ImU32 a, ImU32 b, ImU32 c, ImU32 d) {
    for (const ImU32 color : {a, b, c, d}) MenuCheck::SeeBox(dl, 'M', min, max, 0.0f, color);
    real_Gradation(dl, min, max, a, b, c, d);
}
WRAP(void, Disc, "_ZN10ImDrawList15AddCircleFilledERK6ImVec2fji", ImDrawList* dl, const ImVec2& at, float radius, ImU32 color, int segments) {
    MenuCheck::SeeBox(dl, 'D', ImVec2(at.x - radius, at.y - radius), ImVec2(at.x + radius, at.y + radius), radius, color);
    real_Disc(dl, at, radius, color, segments);
}
WRAP(void, Stroke, "_ZN10ImDrawList7AddLineERK6ImVec2S2_jf", ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 color, float thickness) {
    MenuCheck::SeeBox(dl, 'L', ImMin(a, b), ImMax(a, b), thickness, color);
    real_Stroke(dl, a, b, color, thickness);
}
// (a gradient button: its fill, then its two colors over it)
WRAP_FREE(void, Gradient, "_ZN5ImGui38ShadeVertsLinearColorGradientKeepAlphaEP10ImDrawListii6ImVec2S2_jj", ImDrawList* dl, int first, int last, ImVec2 from, ImVec2 to,
          ImU32 a, ImU32 b) {
    const ImVec4 r = MenuCheck::g_lastFill;
    for (const ImU32 color : {a, b}) MenuCheck::SeeBox(dl, 'F', ImVec2(r.x, r.y), ImVec2(r.z, r.w), 0.0f, color);
    real_Gradient(dl, first, last, from, to, a, b);
}
WRAP_FREE(void, Icon, "_ZN6ApexUi8DrawIconEP10ImDrawListNS_6IconIdE6ImVec2fj", ImDrawList* dl, ApexUi::IconId id, ImVec2 pos, float size, ImU32 color) {
    if (id != ApexUi::IconId::None && MenuCheck::Recorded(dl)) { // (None draws nothing)
        const char* name = ApexUi::IconName(id);
        MenuCheck::Line('C', ImVec4(pos.x, pos.y, pos.x + size, pos.y + size), size, color, dl->_CmdHeader.ClipRect, name ? name : "icon");
    }
    MenuCheck::g_lists += id == ApexUi::IconId::ChevronDown;
    if (id == ApexUi::IconId::ChevronRight || id == ApexUi::IconId::ChevronDown)
        MenuCheck::g_folds.push_back({{"", pos, ImVec2(pos.x + size, pos.y + size)}, id == ApexUi::IconId::ChevronDown});
    const bool was = std::exchange(MenuCheck::g_record, false); // (the shapes the icon is made of are not the menu's)
    real_Icon(dl, id, pos, size, color);
    MenuCheck::g_record = was;
}
WRAP_FREE(bool, Item, "_ZN5ImGui7ItemAddERK6ImRectjPS1_i", const ImRect& box, ImGuiID id, const ImRect* nav, ImGuiItemFlags flags) {
    const bool shown = real_Item(box, id, nav, flags);
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (id && MenuCheck::Recorded(window->DrawList))
        MenuCheck::Line('I', ImVec4(box.Min.x, box.Min.y, box.Max.x, box.Max.y), 0.0f, id, window->ClipRect.ToVec4(), window->Name);
    return shown;
}
// (choices too long for the control column become a list)
WRAP_FREE(bool, Choices, "_ZN6ApexUi12SegmentedRowEPKcS1_S1_PiPKS1_iS4_PKNS_6IconIdEi", const char* label, const char* description, const char* id, int* current,
          const char* const* labels, int count, const char* const* tooltips, const ApexUi::IconId* icons, int standard) {
    const int lists = MenuCheck::g_lists;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const bool changed = real_Choices(label, description, id, current, labels, count, tooltips, icons, standard);
    if (count <= 3 && MenuCheck::g_lists > lists && MenuCheck::Recorded(ImGui::GetWindowDrawList()))
        MenuCheck::Line('N', ImVec4(at.x, at.y, at.x + width, ImGui::GetItemRectMax().y), 0.0f, 0, ImGui::GetCurrentWindow()->ClipRect.ToVec4(), std::string(I18n::TrLabel(label)));
    return changed;
}
// I18n notes the texts without a translation only in developer mode, which would also show the developer's pages: on for the
// call alone, and not for a translation handed on to a widget that asks for its translation again
template <class Real> auto Noting(std::string_view text, const Real& real) {
    static std::set<const char*> given;
    const bool was = kPublicBuild.exchange(given.contains(text.data()));
    const auto out = real();
    kPublicBuild = was;
    if (const std::string_view got = out; got.data() != text.data()) given.insert(got.data());
    return out;
}
WRAP_FREE(std::string_view, TrView, "_ZN4I18n2TrESt17basic_string_viewIcSt11char_traitsIcEE", std::string_view text) {
    return Noting(text, [&] { return real_TrView(text); });
}
WRAP_FREE(const char*, TrText, "_ZN4I18n2TrEPKc", const char* text) { return text ? Noting(text, [&] { return real_TrText(text); }) : text; }
WRAP_FREE(std::string_view, TrLabel, "_ZN4I18n7TrLabelEPKc", const char* text) {
    return text ? Noting(text, [&] { return real_TrLabel(text); }) : std::string_view();
}
extern "C" void menu_check_stub(const char* name) { // a function nothing here defines: it returned 0
    static std::set<std::string> seen;
    if (seen.insert(name).second) std::printf("STUB %s\n", name);
}

namespace {
using MenuCheck::Text;

// A feature's switch without its Install and Uninstall, whose hooks are the game's: a click on it in the menu only turns it on
// or off, through a copy of the feature's own table of functions
struct Switch : ApexPatch {
    static void Set(ApexPatch* p, bool on) { static_cast<Switch*>(p)->isEnabled = on; }
    bool On() { return isEnabled = true; }
    bool Off() { return isEnabled = false, true; }
    static void Detach(ApexPatch* p) {
        constexpr int kBefore = 2, kFunctions = 64; // (what the compiler keeps before the functions; more than a feature has)
        const auto value = [](auto member) { std::uintptr_t v; std::memcpy(&v, &member, sizeof v); return v; }; // (a virtual one: its place, plus 1)
        void**& table = *reinterpret_cast<void***>(p);
        void** copy = new void*[kBefore + kFunctions];
        std::copy(table - kBefore, table + kFunctions, copy);
        copy[kBefore + (value(&ApexPatch::Install) - 1) / sizeof(void*)] = reinterpret_cast<void*>(value(&Switch::On));
        copy[kBefore + (value(&ApexPatch::Uninstall) - 1) / sizeof(void*)] = reinterpret_cast<void*>(value(&Switch::Off));
        table = copy + kBefore;
    }
};

ImGuiStyle g_unscaled;
int g_width = 2400, g_height = 2600;
float g_unit = 0.0f;
enum class Drawn { Menu, Model, Wrong } g_drawn = Drawn::Menu;
std::string g_page; // its name
ImVec2 g_pageSize(760.0f, 0.0f); // Model and Wrong; height 0: as tall as the page

void KeepTextures() {
    if (!ImGui::GetDrawData()->Textures) return;
    for (ImTextureData* t : *ImGui::GetDrawData()->Textures) {
        if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) t->SetTexID(1), t->SetStatus(ImTextureStatus_OK);
        else if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames > 0) t->SetTexID(ImTextureID_Invalid), t->SetStatus(ImTextureStatus_Destroyed);
    }
}

void DrawPage() { // a page of model.cpp in a window like the menu's
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f));
    static float content = 900.0f;
    ImGui::SetNextWindowSize(ImVec2(g_pageSize.x * g_unit, g_pageSize.y > 0.0f ? g_pageSize.y * g_unit : content));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f * g_unit, 24.0f * g_unit));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, VioletTheme::Col(VioletTheme::kWindowBg));
    if (ImGui::Begin("Page", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings)) g_drawn == Drawn::Model ? MenuCheck::Model() : MenuCheck::Wrong(g_page);
    content = ImGui::GetCursorPosY() + ImGui::GetScrollY() + 24.0f * g_unit;
    ApexGui::g_windowMin = ImGui::GetWindowPos();
    ApexGui::g_windowMax = ImVec2(ApexGui::g_windowMin.x + ImGui::GetWindowWidth(), ApexGui::g_windowMin.y + ImGui::GetWindowHeight());
    ApexGui::g_tourMax = ImGui::GetScrollMaxY();
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void Frame() {
    ImGuiIO& io = ImGui::GetIO();
    VioletTheme::UpdateFonts(io);
    io.DeltaTime = 1.0f / 60.0f;
    io.DisplaySize = ImVec2(static_cast<float>(g_width), static_cast<float>(g_height));
    const float unit = std::clamp(ApexGui::Client().FontScale(), 0.5f, 3.0f); // (1080p: a unit is a pixel at 100% text size)
    if (unit != g_unit) {
        ImGui::GetStyle() = g_unscaled;
        ImGui::GetStyle().ScaleAllSizes(unit);
        g_unit = unit;
    }
    ImGui::GetStyle().FontScaleMain = unit;
    ImGui::GetStyle().FramePadding.y = std::max(0.0f, (VioletTheme::kControlCompact - VioletTheme::BaseFontSize()) * 0.5f * unit);
    MenuCheck::g_texts.clear();
    MenuCheck::g_folds.clear();
    ImGui::NewFrame();
    ApexGui::g_menuAvailable.store(true);
    ApexGui::g_menuGateCheckedAt = GetTickCount64();
    if (g_drawn != Drawn::Menu) DrawPage();
    else if (g_overlayVisible) ApexGui::Client().Draw();
    ImGui::EndFrame();
    ImGui::Render();
    KeepTextures();
}
void Frames(int count) {
    while (count-- > 0) Frame();
}

// ---- pictures: the frame's triangles, filled here (Wine has no graphics card to ask) ----
using Pixel = std::array<float, 4>;
template <class Get> Pixel Bilinear(float u, float v, int w, int h, const Get& get) {
    const float x = u * w - 0.5f, y = v * h - 0.5f;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    Pixel out{};
    for (int k = 0; k < 4; k++) {
        const Pixel p = get(std::clamp(ix + k % 2, 0, w - 1), std::clamp(iy + k / 2, 0, h - 1));
        const float part = (k % 2 ? x - ix : 1.0f - x + ix) * (k / 2 ? y - iy : 1.0f - y + iy);
        for (int c = 0; c < 4; c++) out[c] += p[c] * part;
    }
    return out;
}
Pixel LogoPixel(float u, float v, float texels) { // the mean over the texels one pixel covers, as the texture's mips
    const int n = ApexUi::LogoData::kSize, r = std::max(0, static_cast<int>(texels * 0.5f)), cx = static_cast<int>(u * n), cy = static_cast<int>(v * n);
    Pixel sum{};
    for (int y = cy - r; y <= cy + r; y++)
        for (int x = cx - r; x <= cx + r; x++) {
            const unsigned p = ApexUi::LogoData::kPixels[std::clamp(y, 0, n - 1) * n + std::clamp(x, 0, n - 1)];
            const float a = static_cast<float>(p >> 24);
            for (int c = 0; c < 3; c++) sum[c] += static_cast<float>(p >> (16 - 8 * c) & 255) * a;
            sum[3] += a;
        }
    if (sum[3] > 0.0f)
        for (int c = 0; c < 3; c++) sum[c] /= sum[3] * 255.0f;
    sum[3] /= static_cast<float>((2 * r + 1) * (2 * r + 1)) * 255.0f;
    return sum;
}
void Triangle(std::vector<float>& image, int left, int top, int width, int height, const ImDrawCmd& cmd, const ImDrawVert* const v[3]) {
    const auto edge = [](const ImVec2& a, const ImVec2& b, double x, double y) { return (b.x - double(a.x)) * (y - a.y) - (b.y - double(a.y)) * (x - a.x); };
    const ImVec2 a = v[0]->pos, b = v[1]->pos, c = v[2]->pos;
    const double area = edge(a, b, c.x, c.y);
    if (std::fabs(area) < 1e-6f) return;
    const ImTextureData* font = ImGui::GetIO().Fonts->TexData;
    const bool logo = cmd.GetTexID() == 2;
    const bool flat = !logo && v[0]->uv.x == v[1]->uv.x && v[0]->uv.y == v[1]->uv.y && v[0]->uv.x == v[2]->uv.x && v[0]->uv.y == v[2]->uv.y;
    const float texels = std::fabs(v[1]->uv.x - v[0]->uv.x) / std::max(1.0f, std::fabs(b.x - a.x) + std::fabs(b.y - a.y)) * ApexUi::LogoData::kSize;
    const int x0 = std::max({left, static_cast<int>(cmd.ClipRect.x), static_cast<int>(std::floor(std::min({a.x, b.x, c.x})))});
    const int y0 = std::max({top, static_cast<int>(cmd.ClipRect.y), static_cast<int>(std::floor(std::min({a.y, b.y, c.y})))});
    const int x1 = std::min({left + width, static_cast<int>(cmd.ClipRect.z), static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))) + 1});
    const int y1 = std::min({top + height, static_cast<int>(cmd.ClipRect.w), static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))) + 1});
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const double px = x + 0.50013, py = y + 0.50029; // (off the pixel's middle: an edge two triangles share is filled once)
            const double first = edge(b, c, px, py) / area, second = edge(c, a, px, py) / area, third = 1.0 - first - second;
            if (first < 0.0 || second < 0.0 || third < 0.0) continue;
            const float k[3] = {static_cast<float>(first), static_cast<float>(second), static_cast<float>(third)};
            const auto mix = [&](const auto& get) { return get(*v[0]) * k[0] + get(*v[1]) * k[1] + get(*v[2]) * k[2]; };
            const float u = mix([](const ImDrawVert& p) { return p.uv.x; }), t = mix([](const ImDrawVert& p) { return p.uv.y; });
            Pixel texel{1.0f, 1.0f, 1.0f, 1.0f};
            if (logo) texel = LogoPixel(u, t, texels);
            else if (!flat)
                texel = Bilinear(u, t, font->Width, font->Height, [&](int fx, int fy) {
                    const unsigned char* p = font->Pixels + (fy * font->Width + fx) * 4;
                    return Pixel{p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
                });
            float color[4];
            for (int q = 0; q < 4; q++) color[q] = mix([q](const ImDrawVert& p) { return static_cast<float>(p.col >> (8 * q) & 255); }) * texel[q];
            float* out = &image[(static_cast<size_t>(y - top) * width + x - left) * 3];
            for (int q = 0; q < 3; q++) out[q] += (color[q] - out[q]) * color[3] / 255.0f;
        }
}
void Photograph(const std::string& name) { // the menu and whatever is open over it, with a little of the ground
    constexpr float kMargin = 12.0f;
    ImVec2 min = ApexGui::g_windowMin, max = ApexGui::g_windowMax;
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && !w->Hidden && !(w->Flags & ImGuiWindowFlags_ChildWindow) && w->Size.x > 1.0f && std::strncmp(w->Name, "Debug##", 7) != 0)
            min = ImMin(min, w->Pos), max = ImMax(max, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y));
    const int left = std::max(0, static_cast<int>(min.x - kMargin)), top = std::max(0, static_cast<int>(min.y - kMargin));
    const int width = std::min(g_width, static_cast<int>(max.x + kMargin)) - left, height = std::min(g_height, static_cast<int>(max.y + kMargin)) - top;
    std::vector<float> image(static_cast<size_t>(width) * height * 3);
    for (size_t i = 0; i < image.size(); i += 3) image[i] = 72.0f, image[i + 1] = 88.0f, image[i + 2] = 104.0f;
    for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
        for (const ImDrawCmd& cmd : list->CmdBuffer)
            for (unsigned i = 0; !cmd.UserCallback && i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawVert* v[3];
                for (unsigned k = 0; k < 3; k++) v[k] = &list->VtxBuffer[cmd.VtxOffset + list->IdxBuffer[cmd.IdxOffset + i + k]];
                Triangle(image, left, top, width, height, cmd, v);
            }
    std::vector<unsigned char> bytes(image.size());
    std::transform(image.begin(), image.end(), bytes.begin(), [](float v) { return static_cast<unsigned char>(std::clamp(v + 0.5f, 0.0f, 255.0f)); });
    size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(bytes.data(), width, height, 3, &size);
    std::ofstream(name + ".png", std::ios::binary).write(static_cast<const char*>(png), static_cast<std::streamsize>(size));
    mz_free(png);
    std::ofstream(name + ".at") << left << ' ' << top << ' ' << width << ' ' << height << '\n'; // (the report marks findings on it)
}

void Shapes(const std::string& name) {
    I18n::ClearMissing();
    MenuCheck::g_geo.clear();
    MenuCheck::g_record = true;
    Frame();
    MenuCheck::g_record = false;
    std::ofstream out(name + ".geo", std::ios::binary);
    const ImVec2 a = ApexGui::g_windowMin, b = ApexGui::g_windowMax;
    // (the last value: how far the page still scrolls)
    out << std::format("W\t{:.1f}\t{:.1f}\t{:.1f}\t{:.1f}\t{:.4f}\t{:.1f}\n", a.x, a.y, b.x, b.y, g_unit, ApexGui::g_tourMax) << MenuCheck::g_geo;
    if (I18n::Current() != I18n::Lang::English) {
        std::istringstream missing(I18n::MissingList(500));
        for (std::string line; std::getline(missing, line);) out << "U\t" << line << '\n';
    }
    for (const std::string& e : std::exchange(MenuCheck::g_errors, {})) out << "G\t" << MenuCheck::OneLine(e.data(), e.data() + e.size()) << '\n';
}

// ---- the script ----
const Text* Find(std::string_view text) { // the whole text first, then its start
    for (const Text& t : MenuCheck::g_texts)
        if (t.text == text) return &t;
    for (const Text& t : MenuCheck::g_texts)
        if (t.text.starts_with(text)) return &t;
    return nullptr;
}
void Click(ImVec2 at, int button = ImGuiMouseButton_Left) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    Frames(2);
    io.AddMouseButtonEvent(button, true);
    Frames(2);
    io.AddMouseButtonEvent(button, false);
    Frames(2);
}
ImVec2 Middle(const Text& t) { return ImVec2((t.min.x + t.max.x) * 0.5f, (t.min.y + t.max.y) * 0.5f); }

bool g_fitted = false; // the script's window has no height of its own: it keeps the whole page in view
float Hidden() { // how much of the page, or of the places beside it, is scrolled away
    float most = ApexGui::g_tourMax;
    for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->Active && std::strstr(w->Name, "##Places")) most = std::max(most, w->ScrollMax.y);
    return most;
}
void Grow() {
    for (int i = 0; i < 4; i++) {
        Frames(3);
        const ImVec2 size = ImGui::FindWindowByName("###ApexWindow")->Size;
        if (Hidden() > 0.0f) ImGui::SetWindowSize("###ApexWindow", ImVec2(size.x, std::min(g_height - 40.0f, size.y + Hidden() + 1.0f)));
    }
    Frames(3);
}
void Fit() { // the window as tall as its page
    ImGui::SetWindowSize("###ApexWindow", ImVec2(ImGui::FindWindowByName("###ApexWindow")->Size.x, 400.0f * g_unit));
    Grow();
}
void Settle() { // after the script's input: what it opened has faded in, the fields' edges have their color, and all of it is in view
    Frames(30);
    if (g_fitted && g_drawn == Drawn::Menu && Hidden() > 0.0f) Grow(), Frames(20);
}
void PointerAway() {
    ImGui::GetIO().AddMousePosEvent(g_width - 10.0f, g_height - 10.0f);
    Frames(20);
}
void OpenFolds() { // every closed "Advanced" of the page
    for (int i = 0; i < 12; i++, PointerAway()) {
        const std::string name = I18n::Tr("Advanced");
        std::optional<ImVec2> closed;
        for (const Text& t : MenuCheck::g_texts)
            for (const auto& [mark, open] : MenuCheck::g_folds)
                if (!open && t.text == name && mark.max.x < t.min.x && t.min.x - mark.max.x < 60.0f * g_unit && std::fabs(Middle(mark).y - Middle(t).y) < 6.0f * g_unit) closed = Middle(t);
        if (!closed) return;
        Click(*closed);
        Frames(20);
        if (g_drawn == Drawn::Menu) Fit();
    }
}
// Every page a player opens is a stop of kTour, which is what the check draws, and every page with settings a part of the
// search. Prints the pages, and the places of the menu that are in neither
bool ListPages() {
    bool all = true;
    for (const ApexGui::TourStop& stop : ApexGui::kTour)
        if (!stop.special && std::strcmp(stop.name, "developer")) std::printf("PAGE %s\n", stop.name);
    int parts = 0;
    const ApexGui::SearchPart* search = ApexGui::SearchParts(parts);
    const auto has = [&](int page, int* tab, int value, const char* name) {
        const auto same = [&](int p, const int* t, int v) { return p == page && (!tab || (t == tab && v == value)); };
        const bool drawn = std::ranges::any_of(ApexGui::kTour, [&](const ApexGui::TourStop& s) { return same(s.page, s.tab, s.value); });
        const bool found = std::any_of(search, search + parts, [&](const ApexGui::SearchPart& s) { return same(s.page, s.tab, s.tabIndex); });
        if (!drawn) std::printf("UNLISTED kTour %s\n", name);
        const bool nothing = page == ApexGui::PageOverview || !std::strcmp(name, "What's new") || !std::strcmp(name, "About"); // (no settings)
        if (!found && !nothing) std::printf("UNLISTED SearchParts %s\n", name);
        all &= drawn && (found || nothing);
    };
    for (const ApexGui::Workspace& w : ApexGui::Workspaces())
        for (const ApexGui::Section& s : w.sections) {
            has(s.page, s.tab, s.value, s.label);
            for (const ApexGui::SectionPart& part : s.parts)
                if (part.value != ApexGui::SkyAt(SkyLight::Page::Hours)) has(s.page, s.partTab, part.value, part.label); // (the studio: the page "studio")
        }
    // (what tools/i18n_check looks for at a release)
    for (const std::string& problems : {I18n::TableProblems(), I18n::PlaceholderProblems()}) {
        std::istringstream lines(problems);
        for (std::string line; std::getline(lines, line); all = false) std::printf("TEXT %s\n", line.c_str());
    }
    return all;
}
bool Go(const std::string& name) {
    ApexGui::g_search[0] = '\0';
    ApexGui::g_welcomeState = name == "welcome"; // (what a new player sees over Home)
    ImGui::ClosePopupsExceptModals();
    g_drawn = name == "model" ? Drawn::Model : name.starts_with("wrong") ? Drawn::Wrong : Drawn::Menu;
    if (g_drawn == Drawn::Menu && name == "studio") {
        ApexGui::Go(ApexGui::PageSkyLight, &ApexGui::g_skyPage, 0);
        SkyLight::OpenStudio(SkyLight::Page::Hub, 7);
    } else if (g_drawn == Drawn::Menu) {
        const auto stop = std::ranges::find_if(ApexGui::kTour, [&](const ApexGui::TourStop& s) { return name == s.name; });
        if (stop == std::end(ApexGui::kTour)) return false;
        ApexGui::Go(stop->page, stop->tab, stop->value);
    }
    g_page = name;
    PointerAway();
    Frames(10);
    MenuCheck::g_errors.clear(); // (the page before's)
    return true;
}

LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    std::printf("FAIL the menu crashed: %08lX at %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress);
    std::fflush(stdout);
    _exit(3);
}
} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    SetUnhandledExceptionFilter(Crashed);
    if (argc < 2) return 1;
    std::ifstream script(argv[1]);
    if (!script) return std::printf("FAIL no script %s\n", argv[1]), 1;
    ApexPaths::EnsureApexDirectory();
    std::ofstream(ApexPaths::ConfigFile()) << (argc > 2 ? (std::stringstream() << std::ifstream(argv[2]).rdbuf()).str() : std::string());
    if (!Fixture::Start()) return 2;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    io.ConfigErrorRecoveryEnableAssert = io.ConfigErrorRecoveryEnableTooltip = false;
    ImGui::GetCurrentContext()->ErrorCallback = [](ImGuiContext*, void*, const char* message) {
        if (std::ranges::find(MenuCheck::g_errors, message) == MenuCheck::g_errors.end()) MenuCheck::g_errors.push_back(message);
    };
    ApexConfig::LoadSettings();
    VioletTheme::TakeColours();
    VioletTheme::ApplyStyle(ImGui::GetStyle());
    g_unscaled = ImGui::GetStyle();
    VioletTheme::LoadFonts(io);
    ApexGui::SetStartup(ApexGui::Startup::Running);
    for (auto& p : PatchManager::Get().GetPatches()) Switch::Detach(p.get());
    Fixture::SetState(1);
    Frames(3);
    ApexGui::MarkWelcomeShown();
    ApexGui::g_welcomeState = 0;
    for (int i = 0; i < 330; i++) { // frames of play, for what the pages measure (the frame rate)
        HRESULT hr = S_OK;
        Screen::AfterPresent(nullptr, hr);
        Sleep(8);
    }
    Frames(3);

    int failures = 0, number = 0;
    for (std::string line; std::getline(script, line);) {
        number++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find(' ');
        const std::string command = line.substr(0, space), rest = space == std::string::npos ? "" : line.substr(space + 1);
        float a = 0.0f, b = 0.0f;
        std::sscanf(rest.c_str(), "%f %f", &a, &b);
        const auto fail = [&](const std::string& why) { std::printf("FAIL line %d: %s\n", number, why.c_str()), failures++; };
        // (a script's picture: "<page>~<the third argument>~<its name>")
        const std::string file = argc > 3 && *argv[3] ? g_page + "~" + argv[3] + "~" + rest : rest;
        const auto ui = [](const auto& change) {
            auto settings = ApexConfig::GetUi();
            change(settings);
            ApexConfig::SetUi(settings);
            Frames(5);
        };
        if (command == "list") failures += !ListPages();
        else if (command == "language") ui([&](auto& s) { s.language = I18n::FromCode(rest); });
        else if (command == "text") ui([&](auto& s) { s.fontScale = a; });
        else if (command == "features") {
            for (auto& p : PatchManager::Get().GetPatches()) Switch::Set(p.get(), rest == "on");
            Frames(3);
        } else if (command == "fresh") { // as a player's first start: every setting and feature at its default
            Fixture::SetState(0);
            for (auto& p : PatchManager::Get().GetPatches()) Switch::Set(p.get(), p->IsEnabledByDefault());
            ui([](auto& s) { s.language = -1, s.fontScale = 1.0f; });
        } else if (command == "feature") {
            const std::string name = rest.substr(0, rest.find(' '));
            if (ApexPatch* p = PatchManager::Get().Find(name)) Switch::Set(p, rest.ends_with(" on")), Frames(3);
            else fail("no feature " + name);
        } else if (command == "seasons") SkyLight::OverrideSeasons(rest == "on"), Frames(3);
        else if (command == "go") {
            if (!Go(rest)) fail("no page " + rest);
        } else if (command == "window") { // width, height (0: as tall as the page)
            g_pageSize = ImVec2(a, b);
            g_fitted = b <= 0.0f;
            if (g_drawn == Drawn::Menu) {
                ImGui::SetWindowPos("###ApexWindow", ImVec2(20.0f, 20.0f));
                ImGui::SetWindowSize("###ApexWindow", ImVec2(a * g_unit, (b > 0.0f ? b : 400.0f) * g_unit));
                Frames(3);
                if (g_fitted) Fit();
            }
            Frames(20);
        } else if (command == "unfold") OpenFolds();
        else if (command == "frames") Frames(static_cast<int>(a));
        else if (command == "click" || command == "rightclick" || command == "hover") {
            const Text* t = Find(rest);
            if (!t) fail("no text \"" + rest + "\"");
            else if (command != "hover") Click(Middle(*t), command == "click" ? ImGuiMouseButton_Left : ImGuiMouseButton_Right), Settle();
            else io.AddMousePosEvent(Middle(*t).x, Middle(*t).y), Frames(40);
        } else if (command == "clickat" || command == "hoverat") {
            ImVec2 at(ApexGui::g_windowMin.x + a * g_unit, ApexGui::g_windowMin.y + b * g_unit);
            if (const std::string row = rest.substr(std::min(rest.find(' '), rest.size() - 1) + 1); !row.empty() && !std::isdigit(static_cast<unsigned char>(row[0]))) {
                const Text* t = Find(row);
                if (!t) { fail("no text \"" + row + "\""); continue; }
                at.y = Middle(*t).y;
            }
            if (command == "clickat") Click(at), Settle();
            else io.AddMousePosEvent(at.x, at.y), Frames(40);
        } else if (command == "search") {
            snprintf(ApexGui::g_search, sizeof ApexGui::g_search, "%s", rest.c_str());
            Settle();
        }
        else if (command == "open") { // a preset saved by the script, as the file chosen for Import
            ApexGui::ReadPresetFile(ApexConfig::ProfilesFolder() + ApexUtil::ToWide(rest + ".toml"));
            for (int i = 0; i < 200 && ApexGui::g_profilePickerBusy; i++) Frame(), Sleep(5);
            Settle();
        } else if (command == "shader") { // a file of the player's own, on the page Installed shaders
            Looks::Fx::EnsureShadersFolder();
            std::ofstream(Looks::Fx::ShadersFolder() + L"Shaders\\" + ApexUtil::ToWide(rest)) << "technique Mine {}\n";
            Looks::Fx::RequestScan();
            for (int i = 0; i < 500 && (Looks::Fx::OwnFiles().empty() || Looks::Fx::Pending(rest)); i++) Looks::Fx::Poll(1920, 1080), Sleep(5);
            Settle();
        } else if (command == "recording") { // the page's Start recording, and its Cancel, which the game's frames answer
            rest == "on" ? Recorder::RequestToggle() : Recorder::RequestCancel();
            Recorder::OnPresent();
            Settle();
        } else if (command == "log") { // held open by another program: a report cannot copy it
            CreateFileW((ApexPaths::ApexDirectory() + L"ApexRadiance_LOG.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); // (until the script ends)
        } else if (command == "wheel") io.AddMouseWheelEvent(0.0f, a), Frames(20);
        else if (command == "type") io.AddInputCharactersUTF8(rest.c_str()), Settle();
        else if (int f = 0; command == "key" && std::sscanf(rest.c_str(), "f%d", &f) == 1) ApexGui::Client().HotkeyDown(VK_F1 + f - 1, false), Settle(); // (a shortcut, as the game's window hands it over)
        else if (command == "key") {
            static const std::map<std::string, ImGuiKey> kKeys{{"esc", ImGuiKey_Escape}, {"enter", ImGuiKey_Enter}, {"tab", ImGuiKey_Tab}, {"space", ImGuiKey_Space},
                {"up", ImGuiKey_UpArrow}, {"down", ImGuiKey_DownArrow}, {"left", ImGuiKey_LeftArrow}, {"right", ImGuiKey_RightArrow}};
            const auto key = kKeys.find(rest);
            if (key == kKeys.end()) { fail("no key " + rest); continue; }
            io.AddKeyEvent(key->second, true), Frames(2);
            io.AddKeyEvent(key->second, false), Settle();
        } else if (command == "expect" || command == "absent") {
            const bool wanted = command == "expect";
            if ((Find(rest) != nullptr) != wanted) { // (what another thread brings: a saved report, a file read)
                for (int i = 0; i < 500 && (Find(rest) != nullptr) != wanted; i++) Frame(), Sleep(10);
                Settle();
            }
            if ((Find(rest) != nullptr) != wanted) fail((wanted ? "missing \"" : "still there: \"") + rest + "\"");
        } else if (command == "texts") {
            for (const Text& t : MenuCheck::g_texts) std::printf("%s\n", t.text.c_str());
        } else if (command == "check") {
            const auto& note = ApexGui::g_captureNoticeMotion; // (a notice comes and goes by the clock, not by the frames)
            while (GetTickCount64() - std::max(note.enteredAt, note.exitedAt) < 400) Frame(), Sleep(10);
            Shapes(file), Photograph(file);
        }
        else if (command == "shapes") Shapes(file);
        else fail("no command " + command);
    }
    std::printf("END %d\n", failures);
    std::fflush(stdout);
    _exit(failures ? 1 : 0); // (without the menu's own shutdown: it belongs to the game)
}
