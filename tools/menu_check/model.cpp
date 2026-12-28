// Two pages outside the menu, drawn with its own widgets. Model() is a feature's page as it should be written: copy from
// here. Wrong() makes one mistake per design rule, and run.py --self-test stops when a rule misses its own. On its other
// pages a rule has several: what follows "//!" is the rule and words of what it says about the mistake on that line.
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
    float strength = 1.0f, reach = 1.0f, keepLamps = 0.5f;
    int quality = 1;
    bool inMapView = true, smoothEdges = true;
};
const Settings kDefaults;
Settings g_now;
bool g_on = true;

template <class Body> void WrongCard(const char* id, const Body& body) {
    ImGui::PushID(id);
    if (ApexUi::BeginCard("##Card")) body();
    ApexUi::EndCard();
    ImGui::PopID();
}
void Header(IconId icon = IconId::Library) { ApexUi::CardHeader(icon, "LUTs", "Applies a color treatment defined in a file", nullptr, nullptr); }
void ButtonRow() {
    if (ApexUi::BeginControlRow("Folder", nullptr, ApexUi::ButtonWidth("Import", true))) {
        ApexUi::IconTextButton("Import", IconId::Download);
        ApexUi::EndControlRow();
    }
}
void SwitchAt(const char* label, IconId icon = IconId::None) { ApexUi::SwitchRow(label, &g_now.inMapView, "Soft shade around houses and trees when the map view is open", {}, icon); }
void Space(float units) { ImGui::Dummy(ImVec2(1.0f, units * ApexUi::Unit())); }
template <class Body> void Dialog(const char* id, const Body& body) { // (one opens over another)
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    if (ApexUi::BeginModal(id, ApexUi::kModalNarrow)) {
        body();
        ImGui::EndPopup();
    }
}

void WrongPage() {
    ApexUi::TextButton("Copy"); //! page-title: a control on top of the title
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageTitle("Ambient Occlusion", "Soft shade where things meet");
    ApexUi::SetPageIcon(IconId::Image);
    ApexUi::PageTitle("Display", nullptr); //! page-title: "Display" a second title //! page-title: "Display" no line under it
    if (ImGui::BeginChild("##Half", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, 0.0f), ImGuiChildFlags_AutoResizeY)) //! card-shape: units before the window
        WrongCard("half", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); Space(300.0f); });
    ImGui::EndChild();
}
void WrongCards() {
    const float u = ApexUi::Unit();
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageHeader("Ambient Occlusion", "Soft shade where things meet", &g_on);
    ImGui::Indent(24.0f * u);
    ApexUi::IconNote(IconId::Info, "Shows the next time you open the map view"); //! card-shape: starts 24 units after the others
    ImGui::Unindent(24.0f * u);
    WrongCard("headers", [] {
        Header();
        ApexUi::CardDivider();
        ButtonRow();
        ApexUi::Gap(ApexUi::kRowGap);
        ImGui::Unindent(ApexUi::IconColumn());
        ApexUi::CardHeader(IconId::Moon, "Shadows", nullptr, nullptr, nullptr); //! card-shape: a second header in one card
    });
    ImGui::Indent(40.0f * u);
    WrongCard("indented", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); }); //! card-shape: starts 40 units after the others
    ImGui::Unindent(40.0f * u);
    ApexUi::MutedText("Shows the next time you open the map view"); //! words-column: loose between cards
    WrongCard("under words", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); });
    ApexUi::IconTextButton("Import", IconId::FolderOpen);
    WrongCard("under a button", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); }); //! card-gap: units under what is over it
    ImGui::Separator(); //! card-gap: a line between cards
    Space(6.0f);
    WrongCard("under a line", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); });
    ApexUi::Gap(32.0f);
    ApexUi::GalleryHeading(IconId::Image, "Image"); //! card-gap: "Image" a heading
    ApexUi::Gap(24.0f);
    const float width = std::floor((ImGui::GetContentRegionAvail().x - 16.0f * u) / 2.0f), y = ImGui::GetCursorPosY(), x = ImGui::GetCursorPosX();
    for (int i = 0; i < 2; i++) { //! card-gap: not level with the card beside it
        ImGui::SetCursorPos(ImVec2(x + (width + 16.0f * u) * static_cast<float>(i), y));
        if (ImGui::BeginChild(i ? "##Right" : "##Left", ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY))
            WrongCard("beside", [i] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); if (i) SwitchAt("Lamps light walls"); });
        ImGui::EndChild();
    }
    static constexpr const char* kQuality[] = {"Low", "Medium", "High"};
    ApexUi::SelectRow("Quality", nullptr, "##Quality", &g_now.quality, kQuality, 3); //! card-shape: a field outside a card
}
void WrongRows() {
    const float u = ApexUi::Unit();
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageHeader("Ambient Occlusion", "Soft shade where things meet", &g_on);
    WrongCard("header", [&] {
        Header(IconId::Folder);
        ApexUi::CardDivider();
        Space(14.0f); //! row-gap: units from the line between "LUTs" and "Folder"
        ApexUi::SetNextRowIconColor(VioletTheme::kCardBorder); //! contrast: "folder" 1.1:1, at least 1.5:1
        ButtonRow(); //! row-icon: "Folder" has the icon of "LUTs"
        ApexUi::MutedText("Map view"); //! row-gap: "Map view" 8 units between "Folder"
        ApexUi::Gap(ApexUi::kRowGap);
        ApexUi::CardHeader(IconId::Moon, "Shadows", nullptr, nullptr, nullptr); //! words-column: "Shadows" 112 units
    });
    WrongCard("lines", [] {
        Header();
        ApexUi::CardDivider();
        ApexUi::CardDivider(); //! row-gap: two lines under "LUTs"
        SwitchAt("Lamps light objects");
        ApexUi::CardGroup("Map view"); //! row-gap: nothing under "Map view"
    });
    WrongCard("controls", [&] {
        const auto low = [&] { return ImGui::CalcTextSize(I18n::Tr("Low")).x; };
        ApexUi::OpenIconColumn();
        if (ApexUi::BeginControlRow("Lamps light objects", nullptr, 68.0f * u)) {
            ApexUi::ToggleSwitch("##One", &g_now.inMapView);
            ImGui::SameLine(0.0f, 4.0f * u);
            ApexUi::ToggleSwitch("##Two", &g_now.smoothEdges); //! crowded: 4 units from another control
            ApexUi::EndControlRow();
        }
        if (ApexUi::BeginControlRow("Lamps light walls", nullptr, 200.0f * u)) {
            ApexUi::ToggleSwitch("##Adrift", &g_now.inMapView); //! right-edge: 184 units from the card's right side
            ApexUi::EndControlRow();
        }
        static const char* const kLong[] = {"Lamps light objects", "Lamps light walls", "Also in map view"};
        ApexUi::SegmentedRow("Light detail", nullptr, "Detail", &g_now.quality, kLong, 3); //! control: "Light detail" two or three choices drawn as a list
        if (ApexUi::BeginControlRow("Reach", nullptr, low())) {
            ImGui::TextUnformatted(I18n::Tr("Low")); //! row-shape: "Low" 7 units off the middle of its row
            ApexUi::EndControlRow();
        }
        if (ApexUi::BeginControlRow("Quality", nullptr, ApexUi::ChipSize(I18n::Tr("Medium")).x)) {
            ApexUi::Chip(I18n::Tr("Medium")); //! row-shape: "Medium" 6 units off the middle of its row
            ApexUi::EndControlRow();
        }
        SwitchAt("Keep lamp\xE2\x80\xA6", IconId::Moon); //! row-shape: cut short with
        ApexUi::Gap(ApexUi::kRowGap);
        ApexUi::TextButton("Import", nullptr, ApexUi::ButtonKind::Secondary, ImGui::GetContentRegionAvail().x); //! control: as wide as its words is enough
        ApexUi::CardDivider(); //! card-padding: 44 units from the card's bottom
    });
}
void WrongDialogs() {
    const float u = ApexUi::Unit();
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageHeader("Ambient Occlusion", "Soft shade where things meet", &g_on);
    WrongCard("rows", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); Space(700.0f); });
    const auto footer = [](ApexUi::ButtonKind first, ApexUi::ButtonKind last) {
        const float width = ApexUi::ButtonWidth("Save", true);
        const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Copy", false), width);
        ApexUi::TextButton("Copy", nullptr, first);
        ApexUi::ModalLastAction(width, oneRow);
        ApexUi::IconTextButton("Save", IconId::Save, nullptr, last);
    };
    using enum ApexUi::ButtonKind;
    Dialog("##WrongRows", [&] {
        ApexUi::ModalHeader(IconId::Save, "Save", "Applies a color treatment defined in a file");
        SwitchAt("Lamps light walls");
        Space(12.0f);
        SwitchAt("Lamps light objects"); //! row-gap: units between "Lamps light walls" and "Lamps light objects"
        Space(36.0f); //! row-gap: units from the line between "Lamps light objects" and "Copy"
        footer(Primary, Secondary); //! main-button: not the last of its buttons
        Dialog("##WrongHeader", [&] {
            ApexUi::MutedText("Shows the next time you open the map view"); //! page-title: a dialog without a header
            ApexUi::CardDivider();
            ApexUi::IconTextButton("Save", IconId::Save, nullptr, Primary); //! main-button: units from the dialog's right side
            Dialog("##WrongHeight", [&] {
                ApexUi::ModalHeader(IconId::Save, "Save", nullptr);
                Space(1100.0f); //! popup: pixels high
                ApexUi::MutedText("Shows the next time you open the map view");
                ApexUi::TextButton("Save", nullptr, Primary, ImGui::GetContentRegionAvail().x); //! main-button: units under the dialog's words, without a line
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f * u, 4.0f * u));
                if (!ImGui::IsPopupOpen("Raw")) ImGui::OpenPopup("Raw");
                if (ImGui::BeginPopupModal("Raw", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::TextUnformatted(I18n::Tr("Map view")); //! popup: "Map view" 4 units from the popup's side
                    ImGui::EndPopup();
                }
                ImGui::PopStyleVar();
            });
        });
    });
}
void WrongMenu() {
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageHeader("Ambient Occlusion", "Soft shade where things meet", &g_on);
    WrongCard("rows", [] { ApexUi::OpenIconColumn(); SwitchAt("Lamps light objects"); Space(300.0f); });
    if (!ImGui::IsPopupOpen("WrongMenu")) ImGui::OpenPopup("WrongMenu");
    if (ApexUi::BeginActionMenu("WrongMenu", I18n::Tr("Shadows"))) {
        ApexUi::ActionMenuItem("Rename", IconId::Pencil);
        ApexUi::ActionMenuItem("Delete", IconId::Trash2);
        ApexUi::ActionMenuItem("Duplicate", IconId::None); //! row-icon: "Duplicate" has no icon
        ImGui::Selectable(I18n::Tr("Copy")); //! small-target: ##Popup
        ApexUi::MenuSeparator(); //! popup: a line with nothing under it
        ApexUi::EndActionMenu();
    }
}
} // namespace

// (The words are those of Ambient Occlusion and of the LUTs card, which every language has.)
void MenuCheck::Model() {
    // 1. The title: the page's icon, its name, one line and the feature's switch. Nothing is drawn above it.
    //    In apex_gui.cpp, FeaturePageHeader does this for a feature.
    ApexUi::SetPageIcon(IconId::Contrast);
    ApexUi::PageHeader("Ambient Occlusion", "Soft shade where things meet", &g_on);

    // 2. Only when the player has to know something first: one note, under the title
    ApexUi::IconNote(IconId::Info, "Shows the next time you open the map view");

    // 3. The main card: no header, because its name would repeat the page's. While the feature is off it stays readable.
    //    FeatureBody does the card; what is inside is the feature's RenderCustomUI.
    ImGui::BeginDisabled(!g_on);
    ImGui::PushID("Model");
    if (ApexUi::BeginCard("##Card")) {
        ApexUi::OpenIconColumn(); // (a card without a header still keeps the icon column)
        // Rows in groups of one idea, from what matters most. Each passes its default, which gives it the changed dot and Reset.
        ApexUi::CardGroup("How the shade looks");
        ApexUi::SliderPercent("Strength", &g_now.strength, 0.0f, 2.0f, "How dark the shade gets where things meet", kDefaults.strength);
        ApexUi::SliderPercent("Reach", &g_now.reach, 0.5f, 2.0f, "How far the shade spreads from where things meet", kDefaults.reach);
        ApexUi::SliderPercent("Keep lamp light", &g_now.keepLamps, 0.0f, 1.0f, "Lamp-lit and bright spots keep more of their light; 0% shades everything alike", kDefaults.keepLamps);
        ApexUi::CardGroup("Distance and quality");
        static constexpr const char* kQuality[] = {"Low", "Medium", "High"};
        ApexUi::SegmentedRow("Quality", "Lower is lighter on the graphics card", "##Quality", &g_now.quality, kQuality, 3, nullptr, nullptr, kDefaults.quality);
        ApexUi::CardGroup("Map view");
        ApexUi::SwitchRow("Also in map view", &g_now.inMapView, "Soft shade around houses and trees when the map view is open", kDefaults.inMapView);
        // What most players leave alone goes last, folded
        if (ApexUi::BeginAdvanced("Advanced")) {
            ApexUi::SwitchRow("Edge-aware smoothing", &g_now.smoothEdges, "Smooths the shade without letting it bleed across the edges of objects", kDefaults.smoothEdges);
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
        const float width = ApexUi::ButtonWidth("Open the LUTs folder", true); // (with an icon)
        if (ApexUi::BeginControlRow("Folder", nullptr, width)) {
            ApexUi::IconTextButton("Open the LUTs folder", IconId::FolderOpen);
            ApexUi::EndControlRow();
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

void MenuCheck::Wrong(const std::string& page) {
    if (page == "wrong-page") return WrongPage();
    if (page == "wrong-cards") return WrongCards();
    if (page == "wrong-rows") return WrongRows();
    if (page == "wrong-dialogs") return WrongDialogs();
    if (page == "wrong-menu") return WrongMenu();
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
        ApexUi::SwitchRow("Lamps light objects", &g_now.inMapView, "Soft shade around houses and trees when the map view is open");
        ImGui::Dummy(ImVec2(1.0f, 14.0f * u)); // row-gap
        ApexUi::SwitchRow("Lamps light walls", &g_now.smoothEdges, "Soft shade around houses and trees when the map view is open");
        ApexUi::SwitchRow("Lamps light walls", &g_now.inMapView, nullptr, {}); // same-id
        ApexUi::SwitchRow("Also in map view", &g_now.smoothEdges, nullptr, false, IconId::Sofa); // row-icon, changed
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
    card("empty", [&] { ImGui::Dummy(ImVec2(1.0f, 60.0f * u)); }); // card-shape
    card("unlike", [&] {
        const ImU32 field = ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kFieldBg));
        ApexUi::DrawIcon(dl, IconId::Sun, at(27.0f, 8.0f), 14.0f * u, ink); // row-shape
        dl->AddText(at(64, 8), ink, "Icon");
        dl->AddRectFilled(at(150, 0), at(230, 30), field, 8.0f * u);
        dl->AddText(at(165, 12), ink, "Low"); // control
        dl->AddRectFilled(at(232, 0), at(300, 30), field, 8.0f * u); // crowded
        ImGui::Dummy(ImVec2(1.0f, 46.0f * u));
        ApexUi::OpenIconColumn();
        ApexUi::IconTextButton("Import", IconId::FolderOpen, nullptr, ApexUi::ButtonKind::Primary);
        ApexUi::IconTextButton("Copy", IconId::FolderOpen, nullptr, ApexUi::ButtonKind::Primary); // main-button
    });
    ImGui::SetNextWindowPos(ImVec2(left + width - 20.0f * u, at(0, -40).y));
    if (ImGui::BeginTooltip()) { // popup
        ImGui::TextUnformatted("Out of the window");
        ImGui::EndTooltip();
    }
    ImGui::PushID("unbalanced"); // imgui-error: a missing PopID
}
