// Two pages outside the menu, drawn with its own widgets. Model() is a feature's page as it should be written: copy from
// here. Wrong() makes one mistake per design rule, and run.py --self-test stops when a rule misses its own.
#include "model.h"
#include "ui/i18n.h"
#include "ui/widgets.h"
#include <algorithm>
#include <cmath>
#include <string>
#include "imgui_internal.h"

using ApexUi::IconId;

namespace {
struct Settings {
    float strength = 0.7f, reach = 0.4f, softness = 0.5f;
    int quality = 1, method = 0;
    bool lamps = true, walls = false;
};
const Settings kDefaults;
Settings g_now;
bool g_on = true;
} // namespace

void MenuCheck::Model() {
    // 1. The title: the page's icon, its name, one line and the feature's switch. Nothing is drawn above it.
    ApexUi::SetPageIcon(IconId::CloudFog);
    ApexUi::PageHeader("Night haze", "Fine grain and 16-bit color against color steps", &g_on);

    // 2. What the player should know before the settings: one note, under the title
    ApexUi::IconNote(IconId::Info, "Shows the next time you open the map view");

    // 3. The main card: no header, because its name would repeat the page's. While the feature is off it stays readable.
    ImGui::BeginDisabled(!g_on);
    ImGui::PushID("Model");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::OpenIconColumn(); // (a card without a header still keeps the icon column)
        ApexUi::CardGroup("How the shade looks");
        ApexUi::SliderPercent("Strength", &g_now.strength, 0.0f, 1.0f, "How dark the shade gets where things meet", kDefaults.strength);
        ApexUi::SliderPercent("Reach", &g_now.reach, 0.0f, 1.0f, "How far the shade spreads from where things meet", kDefaults.reach);
        static constexpr const char* kQuality[] = {"Low", "Medium", "High"};
        ApexUi::SegmentedRow("Quality", "Lower is lighter on the graphics card", "##Quality", &g_now.quality, kQuality, 3, nullptr, nullptr, kDefaults.quality);
        ApexUi::CardGroup("Lamp light");
        ApexUi::SwitchRow("Lamps light objects", &g_now.lamps, "Lamp-lit and bright spots keep more of their light; 0% shades everything alike", kDefaults.lamps);
        // Rare settings go last, folded
        if (ApexUi::BeginAdvanced("Advanced")) {
            ApexUi::SliderPercent("Softness", &g_now.softness, 0.0f, 1.0f, "The shade fades out beyond this distance; not used in map view", kDefaults.softness);
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
    ImGui::EndDisabled();

    // 4. A second card only for a second subject. It has a header: its own icon, a name and one line.
    ImGui::PushID("Files");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::CardHeader(IconId::Library, "LUTs", "Applies a color treatment defined in a file", nullptr, nullptr);
        ApexUi::CardDivider();
        const float width = ApexUi::ButtonWidth("Open the LUTs folder", true);
        if (ApexUi::BeginControlRow("Folder", nullptr, width)) {
            ApexUi::IconTextButton("Open the LUTs folder", IconId::FolderOpen);
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void MenuCheck::Wrong() {
    const float u = ApexUi::Unit();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kText));
    const float left = ImGui::GetCursorScreenPos().x, width = ImGui::GetContentRegionAvail().x;
    const auto at = [&](float x, float y) { return ImVec2(left + x * u, ImGui::GetCursorScreenPos().y + y * u); };
    const auto card = [&](const char* id, const auto& body) {
        ImGui::PushID(id);
        if (ApexUi::BeginCard("##Card")) body();
        ApexUi::EndCard();
        ImGui::PopID();
    };
    // page-title: nothing in the title's place
    card("rows", [&] {
        ApexUi::OpenIconColumn();
        ApexUi::SwitchRow("Lamps light objects", &g_now.lamps, "Soft shade around houses and trees when the map view is open");
        ImGui::Dummy(ImVec2(1.0f, 14.0f * u)); // row-gap
        ApexUi::SwitchRow("Lamps light walls", &g_now.walls, "Soft shade around houses and trees when the map view is open");
        ImGui::TextUnformatted("Raw text"); // words-column
        ApexUi::DrawIcon(dl, IconId::Sun, at(4.0f, 0.0f), 18.0f * u, ink); // icon-column
        dl->AddRectFilled(ImVec2(left + width - 90.0f * u, at(0, 0).y), ImVec2(left + width - 30.0f * u, at(0, 24).y), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kFieldBg)), 8.0f * u); // right-edge
        ImGui::Dummy(ImVec2(1.0f, 30.0f * u));
    });
    ImGui::Dummy(ImVec2(1.0f, 3.0f * u)); // card-gap
    card("shapes", [&] {
        ApexUi::DrawIcon(dl, IconId::Moon, at(20.0f, 4.0f), 25.0f * u, ink); // icon-size
        dl->AddRectFilled(at(80, 0), at(200, 40), IM_COL32(0, 190, 40, 255), 14.0f * u); // color, corner
        dl->AddRectFilled(ImVec2(at(210, 0).x + 0.4f, at(0, 0).y + 0.4f), at(300, 40), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kFieldBg)), 8.0f * u); // blurry
        dl->AddRectFilled(at(2, 6), at(12, 30), ink); // card-padding
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 310.0f * u);
        ImGui::InvisibleButton("##Small", ImVec2(60.0f * u, 12.0f * u)); // small-target
        ImGui::Dummy(ImVec2(1.0f, 40.0f * u));
    });
    card("words", [&] {
        dl->AddText(ImGui::GetFont(), 20.0f * u, at(64, 200), ink, "Size"); // text-size
        dl->AddText(at(150, 0), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBorder)), "Too dark"); // contrast
        dl->AddText(at(64, 30), ink, "One text over");
        dl->AddText(at(74, 34), ink, "Another text"); // text-overlap
        dl->PushClipRect(at(64, 60), at(120, 80), true);
        dl->AddText(at(64, 60), ink, "Cut by the edge"); // text-cut
        dl->PopClipRect();
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at(64, 90), ink, "Unbreakableword", nullptr, 40.0f * u); // word-cut
        dl->AddText(at(200, 90), ink, I18n::Tr("A text nobody translated")); // untranslated
        ImGui::Dummy(ImVec2(1.0f, 230.0f * u));
    });
    ImGui::PushID("unbalanced"); // imgui-error: a missing PopID
}
