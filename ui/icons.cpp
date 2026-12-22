// Menu icons (see icons.h): one glyph of the Phosphor font per icon.
#include "icons.h"
#include "phosphor_data.h"
#include "violet_theme.h"
#include <cmath>
#include <cstdio>

namespace ApexUi {
namespace {

constexpr int kIconCount = static_cast<int>(IconId::Count);
static_assert(sizeof(PhosphorData::kNames) / sizeof(PhosphorData::kNames[0]) == static_cast<size_t>(kIconCount),
              "run tools/phosphor_icons.py: ui/phosphor_data.h must list the icons of ApexUi::IconId");

} // namespace

ImFont* AddIconFont(ImFontAtlas* atlas) {
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false; // kFont is in the module and is only read
    cfg.OversampleH = cfg.OversampleV = 1; // drawn on whole pixels: extra samples would only soften the edges
    std::snprintf(cfg.Name, sizeof(cfg.Name), "Phosphor");
    return atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(PhosphorData::kFont), sizeof(PhosphorData::kFont), 16.0f, &cfg);
}

void DrawIcon(ImDrawList* dl, IconId id, ImVec2 pos, float sizePx, ImU32 color) {
    const int i = static_cast<int>(id);
    ImFont* font = VioletTheme::IconFont();
    if (!dl || !font || i < 0 || i >= kIconCount || (color & IM_COL32_A_MASK) == 0) return;
    const float size = std::round(sizePx);
    if (size < 1.0f) return;
    // The square keeps its centre when its size is rounded, then sits on whole pixels
    const float x = std::floor(pos.x + (sizePx - size) * 0.5f + 0.5f), y = std::floor(pos.y + (sizePx - size) * 0.5f + 0.5f);
    const unsigned c = PhosphorData::kFirst + static_cast<unsigned>(i);
    const char text[] = {static_cast<char>(0xE0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
    dl->AddText(font, size, ImVec2(x, y), color, text, text + sizeof text);
}

void Icon(IconId id, ImVec2 pos, float sizePx, ImU32 color) { DrawIcon(ImGui::GetWindowDrawList(), id, pos, sizePx, color); }

void InlineIcon(IconId id, float sizePx, ImU32 color) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = std::fmax(sizePx, ImGui::GetTextLineHeight());
    ImGui::Dummy(ImVec2(sizePx, h));
    DrawIcon(ImGui::GetWindowDrawList(), id, ImVec2(p.x, p.y + (h - sizePx) * 0.5f), sizePx, color);
}

void IconLabel(IconId id, const char* label, ImU32 iconColor) {
    const float size = ImGui::GetTextLineHeight();
    InlineIcon(id, size, iconColor);
    ImGui::SameLine(0.0f, size * 0.4f);
    ImGui::TextUnformatted(label);
}

const char* IconName(IconId id) {
    const int index = static_cast<int>(id);
    return index >= 0 && index < static_cast<int>(IconId::Count) ? PhosphorData::kNames[index] : "bookmark";
}

IconId IconFromName(const std::string_view name) {
    for (int i = 0; i < static_cast<int>(IconId::Count); ++i)
        if (name == PhosphorData::kNames[i]) return static_cast<IconId>(i);
    return IconId::Bookmark;
}
} // namespace ApexUi
