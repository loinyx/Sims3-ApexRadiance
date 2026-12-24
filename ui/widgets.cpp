// Widgets of the Violet menu (see widgets.h).
#include "widgets.h"
#include "row_icons.h"
#include "violet_theme.h"
#include "color_math.h"
#include "i18n.h"
#include "imgui_internal.h"
#include <windows.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <string_view>
#include <vector>

namespace ApexUi {
namespace {

using VioletTheme::Col;

// The text in the menu's language (i18n.h): every text a widget draws goes through these
inline const char* T(const char* s) { return I18n::Tr(s); }


ImU32 U32(unsigned rgb, float alpha = 1.0f) { return ImGui::GetColorU32(Col(rgb, alpha)); }

// A packed colour with the current style alpha applied (disabled rows, the menu's fade), like GetColorU32 does
ImU32 WithStyleAlpha(ImU32 c) {
    const float a = static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f * ImGui::GetStyle().Alpha;
    return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::lround(std::fmin(std::fmax(a, 0.0f), 1.0f) * 255.0f)) << IM_COL32_A_SHIFT);
}

// ---- search filter (BeginFilter / EndFilter) ----
struct FilterState {
    bool active = false;
    std::vector<std::string> words; // lower case
    std::string crumb;
    int crumbId = -1;
    int clicked = -1;
    int drawn = 0;
    std::string row;        // the English label of the row whose breadcrumb is being drawn
    std::string clickedRow; // the row under the clicked breadcrumb
    std::string clickedCard, clickedGroup; // and its card, and its group there
};
FilterState g_filter;
std::string g_rowCard;  // the card the next rows are in (its header's title, as shown), in a page and in the results: a result's crumb and its place in the page
std::string g_rowGroup; // the group of the card they are in (CardGroup)
bool g_inControlRow = false; // between BeginControlRow (visible) and EndControlRow: its buttons are part of the row
bool g_nextRaw = false;      // SetNextRowUntranslated: the next row's label is shown as it is
bool g_rowRaw = false;       // the current row's label is shown as it is
bool g_nextAsks = false;     // SetNextRowQuestion: the next row is a question in the place of its own row
struct Asked { std::vector<std::string> words; int frame = -10; } g_asked; // the search it was asked in (none: on its page), and when it was last there

char LowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

// The search compares texts folded: lower case and without accents ("Ç" and "ç" find "c", "é" finds "e"), for the
// Latin-1 letters Portuguese, Spanish and French use (UTF-8 C3 80..C3 BF) and "œ"; other characters stay as they are.
const char* FoldLatin1(unsigned char second) {
    static const char* const kFold[64] = {
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",  // C0..CF
        "d", "n", "o", "o", "o", "o", "o", nullptr, "o", "u", "u", "u", "u", "y", "th", "ss", // D0..DF
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",  // E0..EF
        "d", "n", "o", "o", "o", "o", "o", nullptr, "o", "u", "u", "u", "u", "y", "th", "y",  // F0..FF
    };
    return second >= 0x80 && second <= 0xBF ? kFold[second - 0x80] : nullptr;
}

void AppendLower(std::string& out, const char* s, const char* end = nullptr) {
    if (!s) return;
    for (const char* c = s; end ? c < end : *c; ++c) {
        const unsigned char b = static_cast<unsigned char>(*c);
        const bool second = end ? c + 1 < end : c[1] != '\0';
        if (second) {
            const unsigned char n = static_cast<unsigned char>(c[1]);
            const char* folded = b == 0xC3 ? FoldLatin1(n) : (b == 0xC5 && (n == 0x92 || n == 0x93)) ? "oe" : nullptr;
            if (folded) {
                out += folded;
                ++c;
                continue;
            }
        }
        out.push_back(LowerAscii(*c));
    }
}

void SplitWords(const char* query, std::vector<std::string>& out) {
    out.clear();
    std::string word;
    for (const char* c = query ? query : ""; ; ++c) {
        if (*c == '\0' || *c == ' ' || *c == '\t') {
            if (!word.empty()) out.push_back(word);
            word.clear();
            if (*c == '\0') break;
        } else {
            // one UTF-8 character at a time, folded like the texts searched
            const char* next = c + 1;
            while ((static_cast<unsigned char>(*next) & 0xC0) == 0x80) ++next;
            AppendLower(word, c, next);
            c = next - 1;
        }
    }
}

bool WordsIn(const std::vector<std::string>& words, const std::string& hay) {
    for (const std::string& w : words)
        if (hay.find(w) == std::string::npos) return false;
    return true;
}

// Elements that are not rows draw nothing in filter mode (buttons inside a visible control row still draw)
bool Hidden() { return g_filter.active && !g_inControlRow; }

// ---- change reports ----
bool g_reportOn = true;
bool g_changePending = false;
std::string g_changeText;    // as shown (menu language)
std::string g_changeEnglish; // for the log
std::string g_changeGroup;   // ReportChange's group of this frame's report ("" for none)
std::string g_openChangeGroup; // the group of the toast on screen
std::string g_notice;          // ReportNotice's text of this frame
bool g_withdrawn = false;      // WithdrawChange: the open toast goes

// ---- next row badge ----
const char* g_nextBadge = nullptr;
const char* g_nextBadgeTip = nullptr;
unsigned g_nextBadgeRgb = VioletTheme::kWarning;
const char* g_nextDotTip = nullptr;
const char* g_nextInfo = nullptr;    // SetNextRowInfo
const char* g_nextInfoKey = nullptr;
const char* g_rowInfoKey = nullptr;  // the current row's INI key: RowVisible searches it too
IconId g_nextAction = IconId::None;     // SetNextRowAction
const char* g_nextActionTip = nullptr;
bool g_actionClicked = false;           // RowActionClicked
float g_segReserve = 0.0f;              // Segmented leaves this much room on its right (the row's action button)
bool g_nextSegments = false;            // SetNextRowSegments

// ---- slider drag state ----
int g_sliderActiveFrame = -10;
bool g_keepActiveOpaque = false;

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

// A colour's relative luminance, 0..1 (about: a 2.2 gamma)
float Luminance(unsigned rgb) {
    const auto lin = [](unsigned v) { return std::pow(v / 255.0f, 2.2f); };
    return 0.2126f * lin(rgb >> 16 & 255) + 0.7152f * lin(rgb >> 8 & 255) + 0.0722f * lin(rgb & 255);
}

// The edge of an empty thing that is to be chosen or clicked (a ring, a well): between a field's border and the muted text
ImU32 EmptyEdge() { return ImGui::GetColorU32(Mix(Col(VioletTheme::kInputBorderHover), Col(VioletTheme::kTextMuted), 0.5f)); }

// Pushes a font at a multiple of the base size (1.92: the size is before the global scale factors); nullptr = the
// current font
void PushSized(ImFont* font, float factor) { ImGui::PushFont(font, VioletTheme::BaseFontSize() * factor); }

// End of the visible part of a label ("Text##id" shows "Text")
const char* VisibleEnd(const char* label) {
    const char* hash = std::strstr(label, "##");
    return hash ? hash : label + std::strlen(label);
}

// ---- What's new marks (SetNewRows, FocusRow) ----
std::vector<std::string> g_newRows; // English labels that get the "New" chip
std::string g_focus;                // FocusRow's label ("" = none)
double g_focusAsked = 0.0, g_focusStart = -1.0; // when FocusRow was called; when its row was first drawn (-1: not yet)
std::string g_focusCard, g_focusGroup; // FocusRow's card and group: which one of the rows with its name; the card answers for a row that is not drawn (FocusCustomRow)
bool g_focusPlaced = false;         // they are given and not given up
float g_focusLeft = 0.0f;           // where the row starts (screen x)
int g_focusFrame = 0;               // the frame FocusRow was called
int g_focusFrames = 0;              // frames the focused row has been drawn (its scroll is set again on the first few)
constexpr double kFocusPulse = 1.6; // seconds: two soft pulses
constexpr double kFocusBrief = 1.0; // seconds: FocusRow(brief)'s one highlight fading out
bool g_focusBrief = false;
float g_focusTop = -1.0f;           // where the row is drawn now (screen y; -1: not found yet)
constexpr double kFocusWait = 1.5;  // seconds the row is looked for before the request is dropped (its row may be hidden)

bool IsNewRow(const char* label) {
    if (g_newRows.empty()) return false;
    const std::string_view english(label, VisibleEnd(label) - label);
    return std::find(g_newRows.begin(), g_newRows.end(), english) != g_newRows.end();
}

// A FocusRow whose row was not drawn on the page's first frames: it may sit in a collapsed Advanced or group, which
// opens for it (BeginAdvanced, CardGroupToggle) without being stored. The ones around the row when it is found stay
// open (FocusPulse); the others close again
bool FocusOpensGroups() { return !g_focus.empty() && g_focusStart < 0.0 && ImGui::GetFrameCount() - g_focusFrame >= 2 && ImGui::GetFrameCount() - g_focusFrame <= 14; } // (not there: they do not stay open until the search is given up)
struct FocusGroup { ImGuiStorage* storage; ImGuiID key; bool advanced; }; // (storage null: it was open already)
std::vector<FocusGroup> g_focusGroups; // the groups the rows now drawn are inside, while FocusOpensGroups (this frame)
int g_focusGroupsFrame = -1;

// A group or Advanced while a FocusRow is pending: open (a collapsed one for this frame only, not stored)
bool FocusOpensGroup(ImGuiStorage* storage, ImGuiID key, bool open, bool advanced) {
    if (!FocusOpensGroups()) return open;
    if (g_focusGroupsFrame != ImGui::GetFrameCount()) { g_focusGroups.clear(); g_focusGroupsFrame = ImGui::GetFrameCount(); }
    if (!advanced) // a card group ends where the next one starts
        g_focusGroups.erase(std::remove_if(g_focusGroups.begin(), g_focusGroups.end(), [](const FocusGroup& g) { return !g.advanced; }), g_focusGroups.end());
    g_focusGroups.push_back({open ? nullptr : storage, key, advanced});
    return true;
}

bool IsFocusRow(const char* label) {
    if (g_focus.empty()) return false;
    if (g_focusStart < 0.0 && ImGui::GetTime() - g_focusAsked > kFocusWait) { g_focus.clear(); return false; }
    if (g_focusStart < 0.0 && ImGui::GetFrameCount() - g_focusFrame > 12) g_focusPlaced = false; // (not there: any row with its name)
    return std::string_view(label, VisibleEnd(label) - label) == g_focus && (!g_focusPlaced || (g_rowGroup == g_focusGroup && (g_rowCard == g_focusCard || g_rowCard.empty() || g_focusCard.empty())));
}

float Spacing() { return ImGui::GetStyle().ItemSpacing.y; }

// Screen y -> window-local y (the space of GetCursorPosY / SetCursorPosY)
float LocalY(float screenY) {
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    return screenY - w->Pos.y + w->Scroll.y;
}

constexpr float kSwitchW = 32.0f, kSwitchH = 18.0f;

bool g_lastSliderCommitted = false;
bool g_markDefaults = false; // MarkDefaultsScope
const char* g_resetText = "Style"; // MarkDefaultsScope: what a changed row's text Reset puts back ("Style", "Default")
bool g_lastSliderReset = false; // the last Slider's hover Reset was clicked (SliderWasReset)

// ---- Esc during a drag ----
// Esc while a slider or a color strip is held calls the drag off: the value of the press comes back, nothing is reported.
// The key is the item's from the press until it is let go, so nothing else (the menu, a popup) closes with it.
ImGuiID g_calledOff = 0;      // the item called off this frame, held until it is drawn again: one gesture, for its row's undo step too
bool g_lastCalledOff = false; // DragCalledOff
enum class Drag { None, Began, CalledOff };
// Before the item: the drag called off in the frame before ends, without an edit
void EndCalledOffDrag(ImGuiID id) {
    if (g_calledOff != id) return;
    g_calledOff = 0;
    if (ImGui::GetActiveID() == id) ImGui::ClearActiveID();
}
// After it
Drag FollowDrag() {
    const ImGuiID id = ImGui::GetItemID();
    if (!ImGui::IsItemActive() || ImGui::TempInputIsActive(id)) return Drag::None; // (a number typed in it has an Esc of its own)
    ImGui::SetKeyOwner(ImGuiKey_Escape, id, ImGuiInputFlags_LockUntilRelease);
    if (ImGui::IsItemActivated()) { g_calledOff = 0; return Drag::Began; }
    if (g_calledOff || !ImGui::IsKeyPressed(ImGuiKey_Escape, ImGuiInputFlags_None, id)) return Drag::None;
    g_calledOff = id;
    GImGui->ActiveIdHasBeenEditedBefore = false;
    return Drag::CalledOff;
}
// The dragged slider: the widest value it showed (its value column and label never narrow mid-drag), and when it last
// sat snapped on its default (MarkDefaultsScope: the value fades from amber after)
ImGuiID g_dragSlider = 0;
float g_dragValueW = 0.0f;
ImGuiID g_snapSlider = 0;
double g_snapTime = -1.0;
constexpr float kSnapShare = 0.03f;   // MarkDefaultsScope: a drag this close to the default (share of the range) sits on it
constexpr double kSnapFade = 0.4;     // seconds the amber value takes to fade once off the default
std::string g_probeLabel; // ProbeSlider
SliderProbe g_sliderProbe;
bool Probed(const char* label) { return !g_probeLabel.empty() && label && std::string_view(label, VisibleEnd(label) - label) == g_probeLabel; }

// ---- row stacking ----
// Rows (switch, slider, segmented, control and overview rows) that follow each other directly are kRowGap apart with a
// hairline divider in the middle. Where the last row of this window ended, this frame (window-local y).
ImGuiID g_rowWindow = 0;
int g_rowFrame = -1;
float g_rowEndY = 0.0f;

bool FollowsRow(float y) {
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (g_rowWindow != w->ID || g_rowFrame != ImGui::GetFrameCount()) return false;
    return std::fabs(y - (g_rowEndY + Spacing())) <= 1.0f;
}

// A divider's color: a card's own line; on a popup's or a dialog's raised ground, where that one does not show, the fields'
ImU32 DividerColor() { return U32(ImGui::GetCurrentWindow()->RootWindow->Flags & ImGuiWindowFlags_Popup ? VioletTheme::kInputBorder : VioletTheme::kCardBorder); }

// A 1 px hairline across the content width at window-local y (x from the cursor's line start)
void HairlineAt(float localY) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float y = std::floor(w->Pos.y - w->Scroll.y + localY);
    const float x0 = w->Pos.x - w->Scroll.x + ImGui::GetCursorPosX();
    const float x1 = w->WorkRect.Max.x;
    w->DrawList->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + 1.0f), DividerColor());
}

// Where the last note (IconNote, NoteAction, a link) ended: a row right under one is kRowGap away, as under a row
ImGuiID g_noteWindow = 0;
int g_noteFrame = -1;
float g_noteEndY = 0.0f;
void NoteFinish(float bottom) {
    g_noteWindow = ImGui::GetCurrentWindow()->ID;
    g_noteFrame = ImGui::GetFrameCount();
    g_noteEndY = bottom;
}

bool FollowsNote(float y) {
    return g_noteWindow == ImGui::GetCurrentWindow()->ID && g_noteFrame == ImGui::GetFrameCount() && std::fabs(y - (g_noteEndY + Spacing())) <= 1.0f;
}

// Where a card's body starts: under its header's divider (CardDivider) or inside an open Advanced (BeginAdvanced)
struct BodyStart {
    ImGuiID window = 0;
    int frame = -1;
    float y = 0.0f;
    void Mark() { window = ImGui::GetCurrentWindow()->ID, frame = ImGui::GetFrameCount(), y = ImGui::GetCursorPosY(); }
    bool At(float at) const { return frame == ImGui::GetFrameCount() && window == ImGui::GetCurrentWindow()->ID && std::fabs(at - y) < 0.5f; }
};
BodyStart g_cardBody, g_advancedBody;
BodyStart g_exactGap; // after Gap and a group's label: what follows starts right there
BodyStart g_pageBody; // under a page's title: a heading there needs less space of its own
bool g_headerIcon = false; // that header had an icon
BodyStart g_headerEnd; // a CardHeader's end: a CardDivider right there runs from edge to edge

float g_lastRowTop = 0.0f; // the last RowTop (window-local y): the focused row's pulse starts there
float g_crumbTop = -1.0f;   // the breadcrumb drawn over the next row (window-local y; -1: none): the row's light starts there
bool g_listLines = false;   // ListLinesScope: the rows are objects of a list, a hairline between them
float RowTopImpl();
float ListRowTop(bool icon);
float RowTop() { return g_lastRowTop = std::round(RowTopImpl()); }
// Where a row's content starts: kRowGap below the previous row or note when it follows one directly, else at the cursor
float RowTopImpl() {
    const float y = ImGui::GetCursorPosY();
    const float gap = Px(kRowGap);
    if (FollowsNote(y)) return g_noteEndY + gap;
    if (!FollowsRow(y)) // (under anything else the same distance; the first thing of a window, a card's body or a group starts where it is)
        return g_filter.active || y <= ImGui::GetCursorStartPos().y + 0.5f || g_cardBody.At(y) || g_advancedBody.At(y) || g_exactGap.At(y) ? y : y - Spacing() + gap;
    // A line parts the objects of a list, never two settings: those are told apart by the space between them
    if (g_listLines) {
        HairlineAt(g_rowEndY + Px(kSpace3));
        return g_rowEndY + 2.0f * Px(kSpace3);
    }
    return g_rowEndY + gap;
}


// The icon column: under a header with an icon, a card's body starts at the header's words, and a row's icon stands in the
// column left of them, under the header's own, at every width.
ImVec2 ToScreen(float localX, float localY);
IconId IconOfRow(const char* label) {
    if (g_rowRaw) return IconId::None; // (data: a file, a pack or a player's own name never takes a setting's icon)
    const std::string_view key(label, VisibleEnd(label) - label);
    for (const auto& [name, icon] : kRowIcons)
        if (key == name || label == name) return icon; // (a label with its "##" part, for one of two rows of the same name)
    return IconId::None;
}
constexpr float kIconColumn = kRowIconBox + kSpace3;
ImGuiID g_columnWindow = 0;
int g_columnFrame = -1;
bool InIconColumn() { return g_columnWindow == ImGui::GetCurrentWindow()->ID && g_columnFrame == ImGui::GetFrameCount(); }
// Where a row's words start, for a row at startX with (or without) an icon
float RowTextX(float startX, bool hasIcon) { return startX + (hasIcon && !InIconColumn() ? Px(kIconColumn) : 0.0f); }
// The small icon of a line that is not a row (a note, a link, "Advanced"), size pixels: in the column with the rows' icons, its
// words over the rows' words; without a column its words follow it. MarkX: where the icon stands, MarkWords: how far from
// the line's start its words are
float MarkX(float startX, float size) { return InIconColumn() ? startX - Px(kIconColumn) + std::floor((Px(kRowIconBox) - size) * 0.5f) : startX; }
float MarkWords(float size) { return InIconColumn() ? 0.0f : size + Px(kSpace2); }
float ListRowTop(bool icon) { // a row that is an object of a list (a page to open, a choice); the line starts at its words
    const ListLinesScope lines;
    const float x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(RowTextX(x, icon));
    const float top = RowTop();
    ImGui::SetCursorPosX(x);
    return top;
}
void DrawRowIcon(IconId icon, float startX, float top, float height, unsigned rgb) {
    if (icon == IconId::None) return;
    const float u = Unit(), is = kIconMedium * u, x = InIconColumn() ? startX - Px(kIconColumn) : startX;
    if (VioletTheme::g_light) // a light hue (the color mixer's yellow) is darkened until it reads on the white card, about 3:1
        for (int i = 0; i < 12; i++) {
            if (Luminance(rgb) < 0.3f) break;
            rgb = (rgb >> 16 & 255) * 9 / 10 << 16 | (rgb >> 8 & 255) * 9 / 10 << 8 | (rgb & 255) * 9 / 10;
        }
    DrawIcon(ImGui::GetWindowDrawList(), icon, ToScreen(x + (Px(kRowIconBox) - is) * 0.5f, top + (height - is) * 0.5f), is, U32(rgb));
}

// Where a group label or "Advanced" starts: kGroupGap under a row or a note (line: a hairline in the middle, for
// "Advanced") or any other element, at the cursor as the first item of a card, its body or an open Advanced
float GroupTop(bool line = false) {
    const float y = ImGui::GetCursorPosY();
    float top = y;
    if (FollowsRow(y) || FollowsNote(y)) {
        const float end = FollowsRow(y) ? g_rowEndY : g_noteEndY;
        if (line) HairlineAt(end + Px(kGroupGap * 0.5f));
        top = end + Px(kGroupGap);
    } else if (y > ImGui::GetCursorStartPos().y + 0.5f && !g_cardBody.At(y) && !g_advancedBody.At(y) && !g_exactGap.At(y)) {
        top = y - Spacing() + Px(kGroupGap);
    }
    return g_lastRowTop = std::round(top);
}

// BeginGreyed's open scopes, outermost first. They are kept (not freed) from frame to frame; a frame an exception ended
// early starts from none
std::vector<std::string> g_greyed;
size_t g_greyedDepth = 0;
int g_greyedFrame = -1, g_whyFrame = -1, g_tipFrame = -1; // the frame of the last scope, of the last reason shown, of the last tooltip
struct { std::string why; ImGuiID id = 0; ImVec2 at; int frame = -1; } g_closed; // the last item of the last scope closed: a Tooltip after EndGreyed is still its own
const char* WhyGreyed() {
    if (g_greyedFrame == ImGui::GetFrameCount())
        for (size_t i = 0; i < g_greyedDepth; i++)
            if (!g_greyed[i].empty()) return g_greyed[i].c_str();
    return nullptr;
}
void ShowWhy(const char* why) { // (once a frame: a control and its row both ask)
    if (std::exchange(g_whyFrame, ImGui::GetFrameCount()) != ImGui::GetFrameCount()) ShowTooltip(why);
}

void FocusPulse(float startX, float bottom, float width = 0.0f); // width: its own, else to the end of the row
void RowHover(float bottom);
bool g_rowFocused = false; // the row being drawn is the one FocusRow named
bool g_rowStill = false; // the row says something and does nothing: no light under the pointer
bool g_rowHeld = false;  // the row is one button and it is pressed

// Ends a row whose content reaches `bottom` (window-local y): the next item starts right below it
void RowFinish(float startX, float bottom) {
    bottom = std::round(bottom);
    if (std::exchange(g_rowFocused, false)) FocusPulse(startX, bottom);
    RowHover(bottom);
    ImGui::SetCursorPos(ImVec2(startX, bottom));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_rowWindow = ImGui::GetCurrentWindow()->ID;
    g_rowFrame = ImGui::GetFrameCount();
    g_rowEndY = bottom;
}

// Anything that is not a row keeps `units` of space from a row (a line of the card: from a note too) right above it
void PadAfterRow(float units = kSpace2, bool afterNote = false) {
    const float y = ImGui::GetCursorPosY();
    if (!FollowsRow(y) && !(afterNote && FollowsNote(y))) return;
    ImGui::SetCursorPosY((FollowsRow(y) ? g_rowEndY : g_noteEndY) + Px(units) - Spacing());
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

// Sliders and segmented rows put their control on the right of the label, in a column of this width (pixels), when the
// row leaves at least 160 units for the text; 0 = too narrow, the control goes under the label
// Half a slider grab plus ImGui's fixed 2 px: how far the drawn track's ends sit inside the slider item
float kGrabHalf() { return ImGui::GetStyle().GrabMinSize * 0.5f + 2.0f; }
// A slider under its label: the track's centre this far below the text, in an item this tall (units)
constexpr float kStackedTrack = 12.0f, kStackedHit = 24.0f;

float InlineControlWidth(float rowWidth) {
    const float u = Unit();
    const float w = std::floor(std::clamp(rowWidth * 0.42f, 180.0f * u, 280.0f * u));
    return rowWidth - w - kSpace4 * u < 160.0f * u ? 0.0f : w;
}

// The description under a row's label: smaller, muted, wrapped at wrapX (window coordinates)
unsigned g_nextDescRgb = 0; // SetNextRowWarning: the next row's description colour (0: muted)
unsigned g_nextIconRgb = 0; // SetNextRowIconColor: the next control row's leading icon (0: accent)
float g_nextMinHeight = 0.0f; // SetNextRowMinHeight: the next SwitchRow's least height (pixels)
// The widest word of a shown text in the current font. Scripts written without spaces break anywhere and give 0
float WidestWord(const char* text) {
    float widest = 0.0f;
    for (const char* at = text ? text : ""; *at;) {
        const char* end = at;
        bool breaks = false;
        for (; *end && *end != ' '; end++) breaks |= static_cast<unsigned char>(*end) >= 0xE0; // (Thai, Chinese, Japanese, Korean)
        if (!breaks) widest = std::fmax(widest, ImGui::CalcTextSize(at, end).x);
        at = *end ? end + 1 : end;
    }
    return std::ceil(widest);
}
// A little wider (up to `most`), else narrower, where a line would break inside a number, a file's or a Latin name, or start with a
// sign that closes the line before it: Chinese and Japanese lines break anywhere
float KeepWhole(const char* text, float wrap, float most) {
    const auto parts = [](const char* at) { // a separator ends the line before it (the break stands at the blank before the sign)
        while (*at == ' ') at++;
        return std::strncmp(at, "·", 2) == 0 || std::strncmp(at, "—", 3) == 0 || std::strncmp(at, "–", 3) == 0;
    };
    const auto joined = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '%' || c == '@'; };
    const auto closes = [](const char* at) {
        if (std::strchr(".,:;!?)", *at)) return true;
        for (const char* sign = "、。，．：；！？）」』】》…ー％"; *sign; sign += 3) if (std::strncmp(at, sign, 3) == 0) return true; // (3 bytes each)
        return false;
    };
    const char* const end = text + std::strlen(text);
    const float step = ImGui::GetFontSize() * 0.5f;
    const auto whole = [&](float width) {
        for (const float slack : {0.0f, 0.5f}) // (some texts are drawn half a pixel wider)
            for (const char* at = text; at < end;) {
                const char* line = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), at, end, width + slack);
                if (line <= at) break;
                if (line < end && (((joined(line[-1]) || line[-1] == '.') && joined(*line)) || closes(line) || parts(line))) return false; // (".ini": ImGui breaks after its dot)
                for (at = line; at < end && (*at == ' ' || *at == '\n'); at++) {}
            }
        return true;
    };
    for (float width = wrap; width <= most; width += step) if (whole(width)) return width;
    for (int i = 1; i < 12; i++) if (whole(wrap - step * i)) return wrap - step * i;
    return wrap;
}
} // namespace
float EvenWrap(const char* text, float avail) {
    const float h = ImGui::CalcTextSize(text, nullptr, false, avail).y;
    const int lines = static_cast<int>(h / ImGui::GetFontSize() + 0.5f);
    if (lines < 2) return avail;
    // (drawn half a pixel wider than it is measured: a text that takes a line less there is measured there, or its row keeps an empty line)
    if (ImGui::CalcTextSize(text, nullptr, false, avail + 0.5f).y < h - 0.5f) return EvenWrap(text, avail + 0.5f);
    const float most = avail * (lines > 3 ? 0.9f : 0.8f); // (four lines fill their last one with a tenth less)
    if (lines > 4 || ImGui::CalcTextSize(text, nullptr, false, most).y > h + 0.5f) return KeepWhole(text, avail, avail);
    float lo = std::fmax(avail * 0.5f, WidestWord(text)), hi = most; // (never through a word)
    if (lo >= hi) return KeepWhole(text, avail, avail);
    for (int i = 0; i < 7; i++) {
        const float mid = (lo + hi) * 0.5f;
        (ImGui::CalcTextSize(text, nullptr, false, mid).y > h + 0.5f ? lo : hi) = mid;
    }
    return KeepWhole(text, hi + 1.0f, avail);
}
namespace {
float EvenWrapX(const char* text, float wrapX) {
    const float x = ImGui::GetCursorPosX();
    return wrapX > x ? x + EvenWrap(text, wrapX - x) : wrapX;
}

void RowDescription(const char* text, float wrapX) {
    if (!text || !*text) return;
    PushSized(nullptr, kSmallScale);
    text = T(text);
    wrapX = EvenWrapX(text, wrapX);
    ImGui::PushTextWrapPos(wrapX);
    ImGui::PushStyleColor(ImGuiCol_Text, Col(g_nextDescRgb ? g_nextDescRgb : VioletTheme::kTextMuted));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
}

// Where a row's label ended (screen coordinates): right end of its text, top of its first line, line height
struct LabelInfo {
    float right = 0.0f;
    float top = 0.0f;
    float lineH = 0.0f;
    float limit = 0.0f; // screen x the decorations after the label may reach (0: not given)
};

// Single-line action text is centred by its visible glyph bounds, including translated accents.
float CenteredTextY(std::string_view shown, float cy) {
    float inkTop = ImGui::GetFontSize(), inkBottom = 0.0f;
    ImFontBaked* baked = ImGui::GetFontBaked();
    const float fontScale = ImGui::GetFontSize() / baked->Size;
    for (const char* at = shown.data(), *end = at + shown.size(); at < end;) {
        unsigned codepoint = 0;
        const int bytes = ImTextCharFromUtf8(&codepoint, at, end);
        if (bytes <= 0) break;
        at += bytes;
        const ImFontGlyph* glyph = baked->FindGlyph(static_cast<ImWchar>(codepoint));
        if (glyph && glyph->Visible) {
            inkTop = std::fmin(inkTop, glyph->Y0 * fontScale);
            inkBottom = std::fmax(inkBottom, glyph->Y1 * fontScale);
        }
    }
    return std::round(inkBottom > inkTop ? cy - (inkTop + inkBottom) * 0.5f : cy - ImGui::GetTextLineHeight() * 0.5f);
}

// ---- text that may not fit (long translations: German compounds, Finnish, CJK without spaces) ----
// Single-line texts in a box of fixed width (tabs, segments, buttons, sidebar items, group labels, slider end labels)
// are drawn whole when they fit, which is always the case in English, so the English look does not change. A longer
// translation is cut at a character boundary and ends with "…"; the caller shows the full text as a tooltip.

// The widest a self-sized control may be here: the content region's free width, or no limit in a window that grows to
// fit its content (popups, tooltips, auto-resizing children), whose free width only reflects the previous frame's size
float FitLimit() {
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    if ((w->Flags & (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_Tooltip)) || (w->ChildFlags & ImGuiChildFlags_AutoResizeX) || w->AutoFitFramesX > 0)
        return FLT_MAX;
    return ImGui::GetContentRegionAvail().x;
}

// The part of `text` to draw in maxW pixels with the current font: the text itself when it fits (returns false), else
// its longest prefix that fits with "…" appended, into `cut` (returns true)
bool FitText(std::string_view text, float maxW, std::string& cut) {
    const char* b = text.data();
    const char* e = b + text.size();
    if (ImGui::CalcTextSize(b, e).x <= maxW + 0.5f) return false;
    static constexpr const char kEllipsis[] = "\xE2\x80\xA6";
    ImFontBaked* baked = ImGui::GetFontBaked();
    const float scale = ImGui::GetFontSize() / baked->Size;
    const float room = maxW - ImGui::CalcTextSize(kEllipsis).x;
    float w = 0.0f;
    const char* end = b;
    for (const char* s = b; s < e;) {
        unsigned c = 0;
        const int n = ImTextCharFromUtf8(&c, s, e);
        if (n <= 0) break;
        w += baked->GetCharAdvance(static_cast<ImWchar>(c)) * scale;
        if (w > room) break;
        s += n;
        end = s;
    }
    while (end > b && end[-1] == ' ') --end; // "Lumière au…", not "Lumière au …"
    cut.assign(b, end);
    cut += kEllipsis;
    return true;
}

// Draws `text` at pos, fitted into maxW (see FitText); true when it was cut
bool DrawFitted(ImDrawList* dl, ImVec2 pos, ImU32 col, std::string_view text, float maxW) {
    std::string cut;
    if (!FitText(text, maxW, cut)) {
        dl->AddText(pos, col, text.data(), text.data() + text.size());
        return false;
    }
    dl->AddText(pos, col, cut.c_str());
    return true;
}

// The full text of a cut label, as a tooltip (appended to the item's own tooltip when it has one)
} // namespace

float LabelTextY(std::string_view shown, float cy) {
    bool capitals = !shown.empty();
    for (const char* at = shown.data(), *end = at + shown.size(); capitals && at < end;) {
        unsigned cp = 0;
        const int bytes = ImTextCharFromUtf8(&cp, at, end);
        if (bytes <= 0) break;
        at += bytes;
        capitals = cp < 0x530 || (cp >= 0x2000 && cp < 0x2100); // (and dashes, quotes, the ellipsis)
    }
    return CenteredTextY(capitals ? std::string_view("H") : shown, cy);
}
float SmallLineHeight() {
    PushSized(nullptr, kSmallScale);
    const float h = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    return h;
}
// The light of navigation (the rail, the sections, the places, a list beside a page), which lies on the window's own ground: half of
// the chosen one's fill under the pointer (over 0..1), all of it while pressed
unsigned NavFill(float over, bool held) { return held ? U32(VioletTheme::kSelectedBg) : U32(VioletTheme::kSelectedBg, 0.5f * over); }
// A tile's surface: a card's, lit under the pointer, a step more while pressed
static ImVec4 TileFill(unsigned rest, float over, bool held) { return held ? Col(VioletTheme::kSelectedBg) : Mix(Col(rest), Col(VioletTheme::kHoverBg), over); }

unsigned RestFill() {
    const ImGuiWindow* root = ImGui::GetCurrentWindow()->RootWindow;
    return root->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Modal) ? VioletTheme::kSelectedBg : VioletTheme::kFieldBg;
}

// A tooltip stays inside the menu window: it wraps at the window's width less a margin and, placed by the mouse as ImGui
// does (or where the caller put it with SetNextWindowPos), moves in from the window's edges (by its size of the last
// frame: one frame late at worst). Returns the wrap width
float PlaceTooltip() {
    const float u = Unit(), m = kSpace2 * u, wrap = ImGui::GetFontSize() * 28.0f;
    const ImGuiWindow* menu = ImGui::FindWindowByName("###ApexWindow");
    if (!menu || !menu->WasActive || menu->Hidden) return wrap;
    const ImVec2 pad = ImGui::GetStyle().WindowPadding, lo(menu->Pos.x + m, menu->Pos.y + m), hi(menu->Pos.x + menu->Size.x - m, menu->Pos.y + menu->Size.y - m);
    const float fits = std::max(kSpace4 * u, hi.x - lo.x - 2.0f * pad.x);
    ImGuiContext& g = *ImGui::GetCurrentContext();
    char name[32];
    ImFormatString(name, IM_COUNTOF(name), "##Tooltip_%02d", g.TooltipOverrideCount);
    const ImGuiWindow* last = ImGui::FindWindowByName(name);
    const ImVec2 size = last ? last->Size : ImVec2(0.0f, 0.0f), mouse = ImGui::GetIO().MousePos;
    ImVec2 pos;
    if (g.NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasPos) { // (the caller's spot, its pivot applied)
        const ImGuiNextWindowData& n = g.NextWindowData;
        pos = ImVec2(n.PosVal.x - n.PosPivotVal.x * size.x, n.PosVal.y - n.PosPivotVal.y * size.y);
    } else if (g.NavCursorVisible && ImGui::IsItemFocused() && !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_NoNavOverride)) {
        pos = ImVec2(g.LastItemData.Rect.Min.x, g.LastItemData.Rect.Max.y + kSpace1 * u); // (the keyboard's: by the item, not by the parked mouse)
    } else {
        if (!(mouse.x > -FLT_MAX * 0.5f)) return std::min(wrap, fits);
        // (under the control it is about, so its neighbours stay in sight; by the pointer over something tall)
        const ImRect& item = g.LastItemData.Rect;
        const bool low = item.Contains(mouse) && item.GetHeight() <= kTileH * u;
        pos = ImVec2(mouse.x + (low ? 0.0f : kSpace4 * u), low ? item.Max.y + kSpace1 * u : mouse.y + kSpace3 * u);
        if (pos.x + size.x > hi.x) pos.x = low ? hi.x - size.x : mouse.x - size.x - kSpace1 * u;
        if (pos.y + size.y > hi.y) pos.y = (low ? item.Min.y : mouse.y) - size.y - kSpace1 * u;
    }
    pos.x = std::clamp(pos.x, lo.x, std::max(lo.x, hi.x - size.x));
    pos.y = std::clamp(pos.y, lo.y, std::max(lo.y, hi.y - size.y));
    ImGui::SetNextWindowPos(pos);
    return std::min(wrap, fits);
}

// (its own padding, whatever the window it is shown over has pushed)
static bool BeginTip() {
    g_tipFrame = ImGui::GetFrameCount();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(VioletTheme::kControlPadding), Px(kSpace2)));
    const bool shown = ImGui::BeginTooltip();
    ImGui::PopStyleVar();
    return shown;
}

void ShowTooltip(const char* text) {
    if (!text || !*text) return;
    const float wrap = PlaceTooltip();
    if (!BeginTip()) return;
    ImGui::PushTextWrapPos(wrap);
    ImGui::TextUnformatted(T(text));
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}
namespace {

void FullTextTooltip(std::string_view text) {
    const float wrap = PlaceTooltip();
    if (!BeginTip()) return;
    ImGui::PushTextWrapPos(wrap);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// For drawn text that is not an item: the full text while the mouse is over the cut text's box
void FullTextTooltipAt(ImVec2 pos, float width, std::string_view text) {
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + width, pos.y + ImGui::GetFontSize())))
        FullTextTooltip(text);
}

// Window-local position -> screen
ImVec2 ToScreen(float localX, float localY) {
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    return ImVec2(w->Pos.x - w->Scroll.x + localX, w->Pos.y - w->Scroll.y + localY);
}

// The focused row (FocusRow): on its first frames the page scrolls it into view (the nearest window with a scrollbar: a
// card has none). The scroll is set again on each of the first few frames: on a page or tab not drawn before, auto-fit
// cards are measured from the previous frame, so the row's y and the page's scroll range settle only after a few frames.
// Then an accent outline and a faint fill pulse twice around it, a little outside the row (inside the card's padding,
// clear of the dividers), and the request ends
void FocusPulse(float startX, float bottom, float width) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float u = Unit();
    const double now = ImGui::GetTime();
    const ImVec2 a = ToScreen(startX - 6.0f * u, g_lastRowTop - 6.0f * u);
    const ImVec2 b((width > 0.0f ? ToScreen(startX + width, 0.0f).x : w->WorkRect.Max.x) + 6.0f * u, ToScreen(0.0f, bottom + 6.0f * u).y);
    g_focusTop = a.y, g_focusLeft = a.x;
    if (g_focusStart < 0.0) {
        g_focusStart = now;
        g_focusFrames = 0;
        if (g_focusGroupsFrame == ImGui::GetFrameCount())
            for (const FocusGroup& g : g_focusGroups) if (g.storage) g.storage->SetBool(g.key, true); // the groups around the row stay open
        g_focusGroups.clear();
    }
    if (g_focusFrames++ < 6) { // (one frame per nested auto-fit child, with room to spare)
        ImGuiWindow* s = w;
        while ((s->Flags & ImGuiWindowFlags_ChildWindow) && (s->Flags & ImGuiWindowFlags_NoScrollbar) && s->ParentWindow) s = s->ParentWindow;
        // (brief: the page kept its scroll; once it settled, only a row out of sight is brought in)
        if (!g_focusBrief || (g_focusFrames == 3 && (a.y < s->InnerRect.Min.y || b.y > s->InnerRect.Max.y)))
            ImGui::SetScrollFromPosY(s, (a.y + b.y) * 0.5f - s->Pos.y, 0.4f);
    }
    const float t = static_cast<float>((now - g_focusStart) / (g_focusBrief ? kFocusBrief : kFocusPulse));
    if (t >= 1.0f) { g_focus.clear(); return; }
    const float k = ReduceMotion() ? 1.0f : g_focusBrief ? 1.0f - t * t : 0.5f - 0.5f * std::cos(t * 4.0f * IM_PI); // 0 -> 1 -> 0, twice
    w->DrawList->AddRectFilled(a, b, U32(VioletTheme::kAccent, 0.10f * k), 10.0f * u);
    w->DrawList->AddRect(a, b, U32(VioletTheme::kAccent, 0.6f * k), 10.0f * u, 0, 1.5f * u);
}

// A change report from an English format ("{} turned on") and the row's visible label, both translated
void ReportLabel(const char* label, const char* format) {
    if (!g_reportOn) return;
    const std::string english(label, VisibleEnd(label));
    const std::string shown(g_rowRaw ? std::string_view(english) : I18n::TrLabel(label));
    g_changeText = I18n::Trf(format, shown);
    g_changeEnglish = std::vformat(format, std::make_format_args(english));
    g_changeGroup.clear();
    g_changePending = true;
}

// The breadcrumb link above a matching row in the search results (and a hairline between results). It works for a row that
// does not: the page it opens is where a greyed setting is turned on
void FilterCrumb() {
    const float u = Unit();
    if (g_filter.drawn > 0 || FollowsRow(ImGui::GetCursorPosY())) { // (a page's row above the first result)
        const float y = ImGui::GetCursorPosY() - Spacing();
        HairlineAt(y + Px(kSpace3));
        ImGui::SetCursorPosY(y + 2.0f * Px(kSpace3) - Spacing());
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    g_filter.drawn++;
    if (g_filter.crumb.empty()) return;
    // "Lighting › Outside › Ground & Lots": the card tells apart rows with the same name (three "Brightness"); not when it
    // repeats the crumb's last part
    std::string crumb = g_filter.crumb;
    if (!g_rowCard.empty()) {
        const size_t sep = crumb.rfind("\xE2\x80\xBA");
        const std::string_view last = sep == std::string::npos ? std::string_view(crumb) : std::string_view(crumb).substr(sep + 4); // (the separator and its space)
        if (last != g_rowCard) crumb += " \xE2\x80\xBA " + g_rowCard;
    }
    if (!g_rowGroup.empty() && g_rowGroup != g_rowCard) crumb += " \xE2\x80\xBA " + g_rowGroup; // ("Walls" and "Roofs" both have a "Brightness")
    PushSized(nullptr, kSmallScale);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    g_crumbTop = ImGui::GetCursorPosY();
    // a greyed row's says why it is grey
    const bool greyed = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    const std::string off = greyed ? std::string(" \xC2\xB7 ") + T("Off") : std::string();
    // too long for the line: without its first places ("… › Sunlight"), the last ones tell the rows apart
    const std::string whole = crumb;
    const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(off.c_str()).x;
    for (size_t sep; ImGui::CalcTextSize(crumb.c_str()).x > room && (sep = crumb.find("\xE2\x80\xBA ", crumb.starts_with("\xE2\x80\xA6") ? 7 : 0)) != std::string::npos;)
        crumb = "\xE2\x80\xA6 " + crumb.substr(sep);
    if (std::string cut; FitText(crumb, room, cut)) crumb = cut;
    const bool fitted = crumb != whole;
    crumb += off;
    const ImVec2 ts = ImGui::CalcTextSize(crumb.c_str());
    if (greyed) ImGui::BeginDisabledOverrideReenable();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
    ImGui::PushID("##Crumb");
    ImGui::PushID(g_filter.drawn);
    const float over = Px(kSpace2); // (the link reaches from near the hairline to the row's name: 24 units to click, not its words alone)
    ImGui::SetCursorPosY(g_crumbTop - over);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0u); // (the ring goes around the words, not over the name)
    const bool clicked = ImGui::InvisibleButton("##Link", ImVec2(std::fmax(ts.x, 1.0f), over + ts.y + kSpace1 * u), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    ImGui::RenderNavCursor(ImRect(p, ImVec2(p.x + ts.x, p.y + ts.y)), ImGui::GetItemID());
    ImGui::PopID();
    ImGui::PopID();
    ImGui::PopStyleVar();
    const bool hovered = ImGui::IsItemHovered();
    const ImU32 col = hovered ? U32(VioletTheme::kAccentText) : U32(VioletTheme::kTextMuted);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(p, col, crumb.c_str());
    if (hovered) dl->AddLine(ImVec2(p.x, p.y + ts.y), ImVec2(p.x + ts.x, p.y + ts.y), col, 1.0f);
    ImGui::PopFont();
    const char* const does = greyed ? "Turned off: open this page to turn it on" : "Open this page";
    Tooltip(!fitted ? does : greyed ? (whole + "\n" + T(does)).c_str() : whole.c_str());
    if (greyed) ImGui::EndDisabledOverrideReenable();
    if (clicked) g_filter.clicked = g_filter.crumbId, g_filter.clickedRow = g_filter.row, g_filter.clickedCard = g_rowCard, g_filter.clickedGroup = g_rowGroup;
}

// Rows call it first: false = the search filter hides this row (draw nothing). A matching row gets its breadcrumb.
bool RowVisible(const char* label, const char* description) {
    g_rowRaw = g_nextRaw;
    g_nextRaw = false;
    // a question is not searched: it does not have the words that found its row. It stays while the search does
    const bool asks = std::exchange(g_nextAsks, false);
    if (asks) {
        const std::vector<std::string> words = g_filter.active ? g_filter.words : std::vector<std::string>();
        const int frame = ImGui::GetFrameCount();
        if (frame - std::exchange(g_asked.frame, frame) > 1) g_asked.words = words;
        else if (g_filter.active && words != g_asked.words) return false;
    }
    if (!g_filter.active) {
        g_rowInfoKey = nullptr;
        g_rowFocused = IsFocusRow(label);
        return true;
    }
    std::string hay;
    AppendLower(hay, label, VisibleEnd(label));
    hay.push_back(' ');
    AppendLower(hay, description);
    if (const char* key = std::exchange(g_rowInfoKey, nullptr)) {
        hay.push_back(' ');
        AppendLower(hay, key);
    }
    if (I18n::Current() != I18n::Lang::English) { // the search finds a row by its English or its shown text
        const std::string_view shown = g_rowRaw ? std::string_view(label, VisibleEnd(label) - label) : I18n::TrLabel(label);
        hay.push_back(' ');
        AppendLower(hay, shown.data(), shown.data() + shown.size());
        hay.push_back(' ');
        AppendLower(hay, T(description));
    }
    if (!asks && !WordsIn(g_filter.words, hay)) return false;
    g_filter.row.assign(label, VisibleEnd(label));
    FilterCrumb();
    return true;
}

// What a row shows after its label: the "Reload save" style badge, the changed dot and (on hover) its Reset button
struct RowDecor {
    const char* badge = nullptr;
    const char* badgeTip = nullptr;
    unsigned badgeRgb = VioletTheme::kWarning;
    const char* dotTip = nullptr; // SetNextRowChangedDot: a dot without Reset
    const char* info = nullptr;   // SetNextRowInfo
    const char* infoKey = nullptr;
    bool infoScale = false;       // SetNextRowInfo's styleScale
    const char* label = nullptr;  // the row's label (the info icon's ID)
    bool hasDefault = false;
    bool changed = false;
};

bool g_nextInfoScale = false; // SetNextRowInfo's styleScale
int g_nextDefault = -1;   // SetNextRowDefault: -1 none, 0 at the default, 1 changed
bool g_ctrlReset = false; // ControlRowReset

// Takes the pending SetNextRowBadge / SetNextRowChangedDot / SetNextRowDefault (every row consumes them, drawn or not);
// a row named by SetNewRows gets the "New" chip when it has no other badge
RowDecor TakeDecor(const char* label = nullptr) {
    RowDecor d;
    d.hasDefault = g_nextDefault >= 0;
    d.changed = g_nextDefault == 1;
    g_nextDefault = -1;
    d.badge = g_nextBadge;
    d.badgeTip = g_nextBadgeTip;
    d.badgeRgb = g_nextBadgeRgb;
    d.dotTip = g_nextDotTip;
    d.info = g_nextInfo;
    d.infoScale = std::exchange(g_nextInfoScale, false);
    d.label = label;
    d.infoKey = g_rowInfoKey = g_nextInfoKey;
    g_nextBadge = g_nextBadgeTip = g_nextDotTip = g_nextInfo = g_nextInfoKey = nullptr;
    g_nextBadgeRgb = VioletTheme::kWarning;
    if (!d.badge && label && !g_filter.active && IsNewRow(label)) {
        d.badge = "New";
        d.badgeTip = "New in this version";
        d.badgeRgb = VioletTheme::kAccentText;
    }
    return d;
}

constexpr float kResetButton = 18.0f; // units, as drawn
constexpr float kLeastTarget = 24.0f; // units: what is drawn smaller still takes a click this far

// MarkDefaultsScope's Reset: "↺ Style" as a small accent text (the icon, kSpace1, the word); its width in pixels
float ResetTextWidth() {
    static float w = 0.0f; // (once a frame and text: every row with a default asks)
    static int frame = -1;
    static const char* text = nullptr;
    if (frame != ImGui::GetFrameCount() || text != g_resetText) {
        PushSized(nullptr, kSmallScale);
        w = kIconSmall * Unit() + kSpace1 * Unit() + ImGui::CalcTextSize(T(g_resetText)).x;
        ImGui::PopFont();
        frame = ImGui::GetFrameCount(), text = g_resetText;
    }
    return w;
}
bool ResetText(const char* id, float cy, float labelTop) {
    const float u = Unit(), is = kIconSmall * u, h = kLeastTarget * u, w = ResetTextWidth();
    const ImVec2 p(ImGui::GetCursorScreenPos().x, cy - h * 0.5f);
    ImGui::SetCursorScreenPos(p);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h)); // (hover only: out of keyboard navigation, Delete does it)
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    Tooltip(std::strcmp(g_resetText, "Style") ? "Put back the default" : "Put back the style's value");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = U32(hovered ? VioletTheme::kText : VioletTheme::kAccentText);
    DrawIcon(dl, IconId::RotateCcw, ImVec2(p.x, std::round(cy - is * 0.5f)), is, col); // (on whole pixels: a crisp glyph)
    const float ascent = ImGui::GetFontBaked()->Ascent; // (on the label's baseline: the smaller word reads as one line with it)
    PushSized(nullptr, kSmallScale);
    const char* text = T(g_resetText);
    dl->AddText(ImVec2(p.x + is + kSpace1 * u, std::round(labelTop + ascent - ImGui::GetFontBaked()->Ascent)), col, text);
    ImGui::PopFont();
    return clicked;
}

// Room the decorations need after the label (pixels). Reset is not in it: it shows only under the pointer, and takes the
// changed dot's place where the line is full
float DecorWidth(const RowDecor& d) {
    const float u = Unit();
    float w = 0.0f;
    if (d.info) w += 6.0f * u + kIconSmall * u + 5.0f * u; // (5: the half of its 24-unit target past the glyph)
    if (d.badge) w += 6.0f * u + ChipSize(d.badge).x;
    if (d.hasDefault || d.dotTip) w += 6.0f * u + 6.0f * u;
    return w;
}

float ChipHeight() { return ChipSize("New").y; }
// A row's label in `room` pixels, with `decor` pixels of a chip, a dot or an icon after its last line; they take a line of
// their own where that one is full
struct LabelFit {
    float wrap = 0.0f;  // the label's width
    float last = 0.0f;  // its last line's
    int lines = 1;
    bool under = false; // the decorations' own line
};
LabelFit FitLabel(std::string_view shown, float room, float decor, bool chip) {
    LabelFit fit;
    const char* const begin = shown.data(), *const end = begin + shown.size();
    const auto measure = [&](float wrap) {
        fit.wrap = wrap, fit.lines = 0, fit.last = 0.0f;
        for (const char* at = begin; at < end;) {
            const char* line = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), at, end, wrap + 0.5f); // (the half pixel it is drawn with)
            if (line <= at) line = end;
            fit.last = ImGui::CalcTextSize(at, line).x, fit.lines++;
            for (at = line; at < end && *at == ' '; at++) {}
        }
    };
    measure(room = std::fmax(room, 1.0f));
    if (fit.lines < 2 && fit.last + decor <= room) return fit;
    const std::string text(shown);
    if (fit.last + decor > room) {
        const int lines = fit.lines;
        measure(std::clamp(std::fmax(room - decor, WidestWord(text.c_str())), 1.0f, room)); // (narrower, never through a word)
        if (chip && (fit.lines > lines || fit.last + decor > room)) measure(room), fit.under = true;
    }
    if (fit.lines > 1) { // (lines of one length, as the words under it have, while what follows the last one still fits)
        const LabelFit was = fit;
        measure(EvenWrap(text.c_str(), was.wrap));
        if (fit.lines != was.lines || (!was.under && fit.last + decor > room)) fit = was;
    }
    return fit;
}
// Its last line, for what follows it (min: the label's top left on the screen)
LabelInfo LastLine(const LabelFit& fit, ImVec2 min, float limit) {
    const float lineH = ImGui::GetTextLineHeight();
    LabelInfo info{min.x + fit.last, min.y + (fit.lines - 1) * lineH, lineH, limit};
    if (fit.under) info.right = min.x - 6.0f * Unit(), info.top = min.y + fit.lines * lineH + std::round(kSpace1 * Unit() + (ChipHeight() - lineH) * 0.5f);
    return info;
}
float UnderLabel(const LabelFit& fit) { return fit.under ? Px(kSpace1) + ChipHeight() : 0.0f; }

float RowText(const char* label, const char* description, float wrapX, const RowDecor& d, LabelInfo* info = nullptr, float minimumHeight = 0.0f) {
    const float top = ImGui::GetCursorScreenPos().y;
    const std::string_view shown = g_rowRaw ? std::string_view(label, VisibleEnd(label) - label) : I18n::TrLabel(label);
    const LabelFit fit = FitLabel(shown, wrapX - ImGui::GetCursorPosX(), DecorWidth(d), d.badge != nullptr);
    if (minimumHeight > 0.0f) {
        const float x = ImGui::GetCursorPosX();
        float height = fit.lines * ImGui::GetTextLineHeight() + UnderLabel(fit);
        if (description && *description) {
            PushSized(nullptr, kSmallScale);
            height += kLineGap * Unit() + ImGui::CalcTextSize(T(description), nullptr, false, std::fmax(1.0f, wrapX - x)).y;
            ImGui::PopFont();
        }
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::fmax(0.0f, std::floor((minimumHeight - height) * 0.5f)));
    }
    ImGui::BeginGroup();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * Unit());
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fit.wrap + 0.5f);
    ImGui::TextWrapped("%.*s", static_cast<int>(shown.size()), shown.data());
    ImGui::PopTextWrapPos();
    if (info) *info = LastLine(fit, ImGui::GetItemRectMin(), ToScreen(wrapX, 0.0f).x);
    if (fit.under) ImGui::Dummy(ImVec2(0.0f, UnderLabel(fit) - kLineGap * Unit()));
    RowDescription(description, wrapX);
    g_nextDescRgb = 0;
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    return ImGui::GetItemRectMax().y - top;
}

bool IconButtonImpl(const char* id, IconId icon, const char* tooltip, bool active, float sizeUnits);
void ChipImpl(const char* text, unsigned rgb);
bool MenuOpenFromLastItem();

// The keyboard focus (with its ring shown) is on an item of this window inside rowMin..rowMax (screen): the row's control,
// its info icon or a button of a control row
bool RowHasFocus(ImVec2 rowMin, ImVec2 rowMax) {
    ImGuiContext& g = *GImGui;
    if (!g.NavCursorVisible || g.NavId == 0 || g.NavWindow != ImGui::GetCurrentWindow()) return false;
    const ImVec2 c = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]).GetCenter();
    return c.x >= rowMin.x && c.x <= rowMax.x && c.y >= rowMin.y && c.y <= rowMax.y;
}

// Draws the decorations after the label (li) of a row spanning rowMin..rowMax (screen). True when Reset was clicked, or
// Delete was pressed while the row has the keyboard focus. Submits items at their own positions: call it before RowFinish
// (which puts the cursor back).
bool RowDecorations(const RowDecor& d, const LabelInfo& li, ImVec2 rowMin, ImVec2 rowMax) {
    const bool resettable = d.hasDefault && d.changed;
    if (!d.badge && !resettable && !d.dotTip && !d.info) return false;
    const float u = Unit();
    float x = li.right + 6.0f * u;
    const float cy = li.top + li.lineH * 0.5f;
    const bool rowFocused = RowHasFocus(rowMin, rowMax);
    const bool rowHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(rowMin, rowMax, false);
    ImGui::PushID(d.label ? d.label : "");
    const ImGuiID infoId = ImGui::GetID("##RowInfo");
    ImGui::PopID();
    const bool infoFocused = d.info && GImGui->NavId == infoId && GImGui->NavCursorVisible;
    // In order after the label: the badge, the changed dot, Reset (while the row is hovered or focused), the info icon.
    // What is always shown comes first, so the dot sits right after the label and nothing moves while it is hidden.
    // MarkDefaultsScope: Reset comes last, as "↺ Style" where the label's line has room for it (else its icon alone)
    if (d.badge) {
        const ImVec2 cs = ChipSize(d.badge);
        ImGui::SetCursorScreenPos(ImVec2(x, cy - cs.y * 0.5f));
        ChipImpl(d.badge, d.badgeRgb);
        Tooltip(d.badgeTip);
        x += cs.x + 6.0f * u;
    }
    bool reset = false;
    if (resettable || d.dotTip) {
        const float r = 3.0f * u;
        // (no room after the dot: Reset stands in its place)
        const bool swapped = resettable && (rowHovered || rowFocused) && li.limit > 0.0f && x + 2.0f * r + kSpace1 * u + kResetButton * u > li.limit;
        if (!swapped) {
            // (the light accent: with a red theme the full accent next to a label read as an error)
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(x + r, cy), r, U32(VioletTheme::kAccentText));
            ImGui::SetCursorScreenPos(ImVec2(x, cy - r));
            ImGui::Dummy(ImVec2(2.0f * r, 2.0f * r));
            Tooltip(resettable ? "Changed from the default" : d.dotTip);
            x += 2.0f * r + kSpace1 * u;
        } else x -= 6.0f * u;
        if (resettable && rowFocused && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) reset = true;
    }
    auto resetButton = [&](bool text) {
        if (!resettable || (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled)) return; // (a greyed row takes no click)
        if (rowHovered || rowFocused) {
            ImGui::SetCursorScreenPos(ImVec2(x, std::round(cy - kResetButton * u * 0.5f)));
            if (text ? ResetText("##ResetRow", cy, li.top) : IconButtonImpl("##ResetRow", IconId::RotateCcw, "Reset to default", false, kResetButton)) reset = true;
            if (Probed(d.label)) g_sliderProbe.resetMin = ImGui::GetItemRectMin(), g_sliderProbe.resetMax = ImGui::GetItemRectMax();
        }
        x += kResetButton * u + 6.0f * u;
    };
    if (!g_markDefaults) resetButton(false);
    if (d.info) {
        // the info icon: always an item with a 24-unit target, drawn only while the row is hovered or it has focus. Tab stops
        // at it; the arrows go from control to control, and leave it as from its whole row (so Right finds a switch)
        const float s = kIconSmall * u, hit = std::fmax(24.0f * u, s), off = (hit - s) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(x - off, cy - hit * 0.5f));
        ImGui::PushID(d.label ? d.label : "");
        ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its ring is drawn below)
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, GImGui->NavId != infoId && GImGui->NavMoveScoringItems && !(GImGui->NavMoveFlags & ImGuiNavMoveFlags_IsTabbing));
        ImGui::InvisibleButton("##RowInfo", ImVec2(hit, hit), ImGuiButtonFlags_EnableNav);
        ImGui::PopItemFlag();
        ImGui::PopStyleColor();
        ImGui::PopID();
        if (GImGui->NavId == infoId) {
            const ImRect sign = GImGui->LastItemData.Rect;
            ImGuiWindow* window = ImGui::GetCurrentWindow();
            window->NavRectRel[window->DC.NavLayerCurrent] = ImGui::WindowRectAbsToRel(window, ImRect(sign.Min.x, rowMin.y, sign.Max.x, rowMax.y));
        }
        const bool over = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        const bool focused = infoFocused;
        if (rowHovered || over || focused || rowFocused)
            DrawIcon(ImGui::GetWindowDrawList(), IconId::Info, ImVec2(x, cy - s * 0.5f), s, U32(over || focused ? VioletTheme::kAccentText : VioletTheme::kTextMuted));
        // (the ring around the sign alone: around its target it ran through the name's last letter)
        const float ring = std::round(s * 0.5f + 3.0f * u);
        ImGui::RenderNavCursor(ImRect(x + s * 0.5f - ring, cy - ring, x + s * 0.5f + ring, cy + ring), ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
        if (over || focused) {
            // below the label line and that ring, so it never covers the rows above
            ImGui::SetNextWindowPos(ImVec2(rowMin.x, std::fmax(li.top + li.lineH, cy + ring) + kSpace1 * u));
            const float wrap = std::min(PlaceTooltip(), ImGui::GetStyle().WindowPadding.x + 250.0f * u);
            if (BeginTip()) {
                ImGui::PushTextWrapPos(wrap);
                ImGui::TextUnformatted(T(d.info));
                if (d.infoScale || (d.infoKey && *d.infoKey)) {
                    PushSized(nullptr, kSmallScale);
                    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
                    if (d.infoScale) ImGui::TextUnformatted(T("100% is the style as it came"));
                    if (d.infoKey && *d.infoKey) ImGui::TextUnformatted(d.infoKey);
                    ImGui::PopStyleColor();
                    ImGui::PopFont();
                }
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }
        x += s + off + kSpace1 * u; // (past its target)
    }
    if (g_markDefaults) resetButton(li.limit > 0.0f && x + ResetTextWidth() <= li.limit);
    return reset;
}

// Section labels use the regular menu font without artificial glyph tracking.
void SectionLabelText(const char* text, float indent, float extraBelow) {
    text = T(text);
    PushSized(VioletTheme::RegularFont(), 1.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float maxW = std::fmax(FitLimit() - indent, 1.0f);
    const ImVec2 size = ImGui::CalcTextSize(text);
    const ImVec2 at(p.x + indent, p.y);
    if (DrawFitted(ImGui::GetWindowDrawList(), at, U32(VioletTheme::kTextMuted), text, maxW)) FullTextTooltipAt(at, maxW, text);
    ImGui::Dummy(ImVec2(indent + std::fmin(size.x, maxW), size.y + extraBelow));
    ImGui::PopFont();
}

// Control rows (BeginControlRow / EndControlRow)
float g_ctrlStartX = 0.0f;
float g_ctrlBottom = 0.0f;
float g_ctrlTopScreen = 0.0f; // LastControlRow
float g_ctrlTop = 0.0f;       // ControlRowHeight (window-local)
bool g_ctrlStacked = false;

} // namespace

static bool DrawnForFocus(bool visible);
bool BeginInsetPanel(const char* id) {
    const float u = Unit();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, VioletTheme::Col(VioletTheme::kWindowBg));
    ImGui::PushStyleColor(ImGuiCol_Border, VioletTheme::Col(VioletTheme::kCardBorder));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, VioletTheme::kRadiusTile * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(kSpace3), Px(kSpace3)));
    const bool visible = ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return DrawnForFocus(visible);
}

bool SearchField(const char* id, const char* hint, char* buf, size_t size, bool* entered) {
    if (Hidden()) return false;
    PadAfterRow();
    const float u = Unit();
    const float is = VioletTheme::kControlIcon * u;
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kSpace3 * u + is + kSpace2 * u, ImGui::GetStyle().FramePadding.y));
    if (buf[0]) ImGui::SetNextItemAllowOverlap(); // (its clear button lies on it)
    bool changed = NameField("##Field", hint, buf, size, width, ImGuiInputTextFlags_EscapeClearsAll);
    const bool active = ImGui::IsItemActive();
    if (entered) *entered = buf[0] && ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    const float fh = ImGui::GetItemRectSize().y;
    ImGui::PopStyleVar();
    DrawIcon(ImGui::GetWindowDrawList(), IconId::Search, ImVec2(p.x + kSpace3 * u, std::floor(p.y + (fh - is) * 0.5f)), is,
             U32(active ? VioletTheme::kAccentText : VioletTheme::kTextMuted));
    if (buf[0]) {
        const float in = std::floor((fh - Px(kInField)) * 0.5f);
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(p.x + width - Px(kInField) - in, p.y + in));
        if (IconButton("##Clear", IconId::X, "Clear the search (Esc)", false, kInField)) {
            buf[0] = '\0';
            changed = true;
        }
        ImGui::SetCursorScreenPos(after);
    }
    ImGui::PopID();
    if ((ImGui::GetCurrentWindow()->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Modal)) == ImGuiWindowFlags_Popup) Gap(kSpace2); // (over a dropdown's entries)
    return changed;
}

bool NameField(const char* id, const char* hint, char* buf, size_t size, float width, ImGuiInputTextFlags flags, int (*filter)(ImGuiInputTextCallbackData*)) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (width > 0.0f) ImGui::SetNextItemWidth(width);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its own edge says it has the keyboard)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Col(RestFill()));
    // (at rest a long text ends in an ellipsis inside the padding, as a closed dropdown's)
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    const float room = ImGui::CalcItemWidth() - 2.0f * pad.x;
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
    const bool cut = ImGui::GetActiveID() != ImGui::GetID(id) && ImGui::CalcTextSize(buf).x > room + 0.5f;
    if (cut) ImGui::PushStyleColor(ImGuiCol_Text, 0u);
    const bool result = ImGui::InputTextWithHint(id, hint ? T(hint) : "", buf, size, filter ? flags | ImGuiInputTextFlags_CallbackCharFilter : flags, filter);
    if (cut) {
        ImGui::PopStyleColor();
        DrawFitted(ImGui::GetWindowDrawList(), ImVec2(p.x + pad.x, p.y + pad.y), ink, buf, room);
    }
    ImGui::PopStyleColor(2);
    const ImVec2 q = ImGui::GetItemRectMax();
    FieldEdge(ImGui::GetWindowDrawList(), p, q, ImGui::GetItemID(), ImGui::IsItemHovered(), ImGui::IsItemActive());
    return result;
}

float ControlColumnWidth() { return InlineControlWidth(ImGui::GetContentRegionAvail().x); }

std::string LocaleDate(std::string_view text) {
    const auto digits = [&](size_t at, size_t n) {
        if (text.size() < at + n) return false;
        for (size_t i = 0; i < n; i++) if (text[at + i] < '0' || text[at + i] > '9') return false;
        return true;
    };
    if (!digits(0, 4) || text.size() < 10 || text[4] != '-' || !digits(5, 2) || text[7] != '-' || !digits(8, 2)) return std::string(text);
    const std::string_view y = text.substr(0, 4), m = text.substr(5, 2), d = text.substr(8, 2), rest = text.substr(10);
    using L = I18n::Lang;
    std::string date;
    switch (I18n::Current()) {
    case L::English: case L::Swedish: case L::Japanese: case L::Korean: case L::ChineseSimplified: case L::ChineseTraditional:
        return std::string(text);
    case L::German: case L::Polish: case L::Russian: case L::Danish: case L::Norwegian: case L::Finnish: case L::Czech:
        date = std::format("{}.{}.{}", d, m, y); break;
    case L::Hungarian: date = std::format("{}. {}. {}.", y, m, d); break;
    case L::Dutch: date = std::format("{}-{}-{}", d, m, y); break;
    default: date = std::format("{}/{}/{}", d, m, y); break; // Portuguese, Spanish, French, Italian, Greek, Thai
    }
    return date + std::string(rest);
}

void LocaleDecimal(char* s) {
    using L = I18n::Lang;
    const L lang = I18n::Current();
    if (lang == L::English || lang == L::Japanese || lang == L::Korean || lang == L::ChineseSimplified || lang == L::ChineseTraditional ||
        lang == L::Thai)
        return;
    for (char* c = s; *c; ++c)
        if (*c == '.' && c > s && c[-1] >= '0' && c[-1] <= '9' && c[1] >= '0' && c[1] <= '9') *c = ',';
}

// For a custom control's closed text (the Looks picker): `text` cut with "…" to maxW, as the select rows do; true when cut
bool FitClosedText(std::string_view text, float maxW, std::string& out) {
    if (!FitText(text, maxW, out)) { out.assign(text); return false; }
    return true;
}
void ShowFullText(std::string_view text) { FullTextTooltip(text); }

float Unit() {
    const float s = ImGui::GetStyle().FontScaleMain;
    return s > 0.0f ? s : 1.0f;
}
float Px(float units) { return std::round(units * Unit()); }

// ---- badges, search filter, change reports, slider drag state ----

void SetNewRows(std::vector<std::string> labels) { g_newRows = std::move(labels); }
std::string SetRowCard(std::string card) { g_rowGroup.clear(); return std::exchange(g_rowCard, std::move(card)); }
void FocusRow(const char* label, bool brief, const char* card, const char* group) {
    g_focusBrief = brief;
    g_focus = label ? label : "";
    g_focusCard = card ? card : "", g_focusGroup = group ? group : "", g_focusPlaced = card != nullptr;
    g_focusAsked = ImGui::GetTime();
    g_focusFrame = ImGui::GetFrameCount();
    g_focusStart = -1.0;
    g_focusTop = -1.0f;
}
void FocusCustomRow(const char* label, ImVec2 localTopLeft, float localBottom, float width) {
    if (g_filter.active || (!IsFocusRow(label) && !(FocusPending() && g_focusCard == I18n::TrLabel(label)))) return;
    g_lastRowTop = localTopLeft.y;
    FocusPulse(localTopLeft.x, localBottom, width);
}
bool FocusPending() { return !g_focus.empty(); }
void DropOldFocus() { if (ImGui::GetFrameCount() - g_focusFrame > 2) g_focus.clear(); } // (one asked for a frame ago is the new page's)
float FocusedRowTop() { return FocusPending() ? g_focusTop : -1.0f; }
float FocusedRowLeft() { return g_focusLeft; }
static bool FocusSettling() { // it is looked for, or the page still scrolls to it
    return !g_focus.empty() && (g_focusStart < 0.0 || g_focusFrames < 6); }
// BeginChild's answer for a card or a panel: while a row is looked for or scrolled to, one out of sight draws its rows too
// (on a page's first frames the cards have no size yet: the row's card then moves out of sight, and the page would not follow)
static bool DrawnForFocus(bool visible) {
    if (!visible && FocusSettling()) GImGui->CurrentWindow->SkipItems = false, visible = true;
    return visible;
}
void SetNextRowUntranslated() { g_nextRaw = true; }
void SetNextRowQuestion() { g_nextAsks = true; }
void SetNextRowWarning(unsigned rgb) { g_nextDescRgb = rgb; }
void SetNextRowIconColor(unsigned rgb) { g_nextIconRgb = rgb; }
void SetNextRowMinHeight(float px) { g_nextMinHeight = px; }

void SetNextRowBadge(const char* text, const char* tooltip, unsigned rgb) {
    g_nextBadge = text;
    g_nextBadgeTip = tooltip;
    g_nextBadgeRgb = rgb;
}

void SetNextRowChangedDot(const char* tooltip) { g_nextDotTip = tooltip; }
void SetNextRowInfo(const char* effect, const char* key, bool styleScale) {
    g_nextInfoScale = styleScale;
    g_nextInfo = effect;
    g_nextInfoKey = key;
}
void SetNextRowAction(IconId icon, const char* tooltip) { g_nextAction = icon; g_nextActionTip = tooltip; }
bool RowActionClicked() { return g_actionClicked; }

void BeginFilter(const char* query) {
    g_filter.active = true;
    SplitWords(query, g_filter.words);
    g_filter.crumb.clear();
    g_filter.crumbId = -1;
    g_filter.clicked = -1;
    g_filter.drawn = 0;
    g_inControlRow = false;
}

void SetFilterCrumb(const char* crumb, int id) {
    g_rowCard.clear(), g_rowGroup.clear(); // (a new part: the last part's card is not this one's)
    g_filter.crumb = crumb ? crumb : "";
    g_filter.crumbId = id;
}

int EndFilter(int* clickedCrumb, std::string* clickedRow, std::string* clickedCard, std::string* clickedGroup) {
    if (clickedGroup) *clickedGroup = g_filter.clickedGroup;
    if (clickedCrumb) *clickedCrumb = g_filter.clicked;
    if (clickedRow) *clickedRow = g_filter.clickedRow;
    if (clickedCard) *clickedCard = g_filter.clickedCard;
    const int drawn = g_filter.drawn;
    g_filter = FilterState{};
    g_inControlRow = false;
    return drawn;
}

bool FilterActive() { return g_filter.active; }

bool MatchesQuery(const char* query, const char* text) {
    std::vector<std::string> words;
    SplitWords(query, words);
    std::string hay;
    AppendLower(hay, text);
    return WordsIn(words, hay);
}

void ReportChange(const char* text, const char* group) {
    if (!g_reportOn || !text || !*text) return;
    g_changeText = T(text);
    g_changeEnglish = text;
    g_changeGroup = group ? group : "";
    g_changePending = true;
}

void ReportNotice(std::string text) { g_notice = std::move(text); }
bool TakeNotice(std::string& text) { return !(text = std::exchange(g_notice, {})).empty(); }
void WithdrawChange(const char* group) { g_withdrawn |= !group || ChangeGroupOpen(group); }
bool TakeWithdrawn() { return std::exchange(g_withdrawn, false); }
bool ChangeGroupOpen(const char* group) { return group && *group && g_openChangeGroup == group; }
void SetOpenChangeGroup(const std::string& group) { g_openChangeGroup = group; }

void SetChangeReporting(bool on) { g_reportOn = on; }

bool TakeChange(std::string& text, std::string* english, std::string* group) {
    if (!g_changePending) return false;
    g_changePending = false;
    text = g_changeText;
    if (english) *english = g_changeEnglish;
    if (group) *group = g_changeGroup;
    return true;
}

bool SliderDragging() { return g_sliderActiveFrame >= ImGui::GetFrameCount() - 1; }

void SetKeepActiveSliderOpaque(bool on) { g_keepActiveOpaque = on; }

// ---- text ----

bool ReduceMotion() {
    // (read again when the menu comes back after frames without it: the menu was closed)
    static bool reduce = false;
    static int lastFrame = -10;
    const int frame = ImGui::GetFrameCount();
    if (frame - lastFrame > 1) {
        BOOL animate = TRUE;
        reduce = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate;
    }
    lastFrame = frame;
    return reduce;
}

// Eases 0..1 towards on, kept per item in the window's storage; still (at its end) with ReduceMotion
float Fade(ImGuiID key, bool on, float seconds) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const float target = on ? 1.0f : 0.0f, step = ImGui::GetIO().DeltaTime / std::fmax(seconds, 0.001f);
    float t = storage->GetFloat(key, target);
    t = ReduceMotion() ? target : t < target ? std::fmin(target, t + step) : std::fmax(target, t - step);
    storage->SetFloat(key, t);
    return t;
}
// The edge of a field: quiet, lighter under the pointer, the accent while it is typed in or its list is open
void FieldEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, ImGuiID key, bool hovered, bool active) {
    const float over = Fade(key + 1, hovered, VioletTheme::kMotionFast), on = Fade(key + 2, active, VioletTheme::kMotionFast);
    dl->AddRect(a, b, ImGui::GetColorU32(Mix(Mix(Col(VioletTheme::kInputBorder), Col(VioletTheme::kInputBorderHover), over), Col(VioletTheme::kAccent), on)),
                VioletTheme::kRadiusControl * Unit(), 0, 1.0f);
}
float Smooth(float t) { return t * t * (3.0f - 2.0f * t); }

// ---- drill-in motion (PageMotionScope) ----
double g_motionStart = -1.0;
float g_motionDir = 0.0f;
ImGuiWindow* g_motionWindow = nullptr;
int g_motionVtx = 0, g_motionCmd = 0; // the scope's first vertex and command in its window's draw list

void StartPageMotion(int dir) {
    if (ReduceMotion()) return;
    g_motionStart = ImGui::GetTime();
    g_motionDir = static_cast<float>(dir);
}
// Moves dx and fades to alpha a list's vertices from vtx and its commands from cmd (their clip rects too, kept inside clip)
void MoveDrawn(ImDrawList* dl, int vtx, int cmd, float dx, float a, const ImRect& clip) {
    for (ImDrawVert* v = dl->VtxBuffer.Data + vtx; v < dl->VtxBuffer.Data + dl->VtxBuffer.Size; ++v) {
        v->pos.x += dx;
        v->col = (v->col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(static_cast<float>(v->col >> IM_COL32_A_SHIFT) * a + 0.5f) << IM_COL32_A_SHIFT);
    }
    for (ImDrawCmd* c = dl->CmdBuffer.Data + cmd; c < dl->CmdBuffer.Data + dl->CmdBuffer.Size; ++c) {
        c->ClipRect.x = std::fmax(c->ClipRect.x + dx, clip.Min.x);
        c->ClipRect.z = std::fmin(c->ClipRect.z + dx, clip.Max.x);
    }
}
void MoveChildren(const ImGuiWindow* w, float dx, float a, const ImRect& clip) {
    for (ImGuiWindow* c : w->DC.ChildWindows)
        if (c->Active && !c->Hidden) {
            MoveDrawn(c->DrawList, 0, 0, dx, a, clip);
            MoveChildren(c, dx, a, clip);
        }
}
int g_motionDepth = 0;
PageMotionScope::PageMotionScope() {
    if (g_motionDepth++) return; // (a page's own scope inside the window's: the outer one moves it all)
    g_motionWindow = ImGui::GetCurrentWindow();
    ImDrawList* dl = g_motionWindow->DrawList;
    dl->AddDrawCmd(); // (the page's own command from here: the window's scrollbar and what came before stay)
    g_motionVtx = dl->VtxBuffer.Size, g_motionCmd = dl->CmdBuffer.Size - 1;
}
PageMotionScope::~PageMotionScope() {
    if (--g_motionDepth) return;
    if (g_motionStart < 0.0 || ImGui::GetCurrentWindow() != g_motionWindow) return;
    const double t = (ImGui::GetTime() - g_motionStart) / VioletTheme::kMotionPage;
    if (t >= 1.0 || ReduceMotion()) { g_motionStart = -1.0; return; }
    const float e = 1.0f - std::exp2(-10.0f * static_cast<float>(std::fmax(t, 0.0))); // expo-out
    const float dx = std::round(g_motionDir * kSpace5 * Unit() * (1.0f - e));
    MoveDrawn(g_motionWindow->DrawList, g_motionVtx, g_motionCmd, dx, e, g_motionWindow->ClipRect);
    MoveChildren(g_motionWindow, dx, e, g_motionWindow->ClipRect);
}

bool HoverOrFocus() {
    return ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) || (ImGui::IsItemFocused() && GImGui->NavCursorVisible);
}

ListLinesScope::ListLinesScope() : was_(g_listLines) { g_listLines = true; }
ListLinesScope::~ListLinesScope() { g_listLines = was_; }

void SetNextRowSegments() { g_nextSegments = true; }

void BeginGreyed(bool greyed, std::string_view why) {
    ImGui::BeginDisabled(greyed);
    PushWhyGreyed(greyed ? why : std::string_view());
}
void BeginNeeds(bool on, const char* name) { BeginGreyed(!on, on ? std::string() : OffReason(name)); }
void EndGreyed() {
    PopWhyGreyed();
    ImGui::EndDisabled();
}
void PushWhyGreyed(std::string_view why) {
    if (std::exchange(g_greyedFrame, ImGui::GetFrameCount()) != ImGui::GetFrameCount()) g_greyedDepth = 0;
    if (g_greyedDepth == g_greyed.size()) g_greyed.emplace_back();
    g_greyed[g_greyedDepth++] = why;
}
void PopWhyGreyed() {
    if (const auto& item = GImGui->LastItemData; item.ItemFlags & ImGuiItemFlags_Disabled)
        if (const char* why = WhyGreyed()) g_closed = {why, item.ID, item.Rect.Min, ImGui::GetFrameCount()};
    if (g_greyedDepth) --g_greyedDepth;
}
std::string OffReason(const char* name) { return I18n::Trf("{} is off. Turn it on to use this", std::string(I18n::TrLabel(name))); }

void Tooltip(const char* text) {
    if (const auto& item = GImGui->LastItemData; item.ItemFlags & ImGuiItemFlags_Disabled) {
        const char* why = WhyGreyed();
        if (!why && g_closed.frame == ImGui::GetFrameCount() && item.ID == g_closed.id && item.Rect.Min.x == g_closed.at.x && item.Rect.Min.y == g_closed.at.y) why = g_closed.why.c_str();
        if (why) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) ShowWhy(why);
            return;
        }
    }
    if (g_whyFrame == ImGui::GetFrameCount()) return;
    if (!text || !*text || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) return;
    if (const ImGuiContext& g = *ImGui::GetCurrentContext(); g.ActiveId && g.ActiveId == ImGui::GetItemID() && g.InputTextState.ID == g.ActiveId) return; // (typing in it)
    ShowTooltip(text);
}

void PageSubtitle(const char* text);

IconId g_pageIcon = IconId::None; // SetPageIcon
void SetPageIcon(IconId icon) { g_pageIcon = icon; }
static_assert(kPageMark == kSpace4 + kIconColumn); // (over the rows' words: card padding + icon column)
bool g_lowWindow = false; // SetLowWindow
void SetLowWindow(bool low) { g_lowWindow = low; }

// The page's icon left of its title, the one tile in the accent; returns how far the words start from the page's edge
// (unlit while the page is off)
float PageMark(ImVec2 p, float wordsH, bool lit = true) {
    const IconId icon = std::exchange(g_pageIcon, IconId::None);
    if (icon == IconId::None) return 0.0f;
    const float u = Unit(), side = Px(kPageTile), is = kIconPage * u;
    p.y += std::fmax(0.0f, std::floor((wordsH - side) * 0.5f));
    const float on = Fade(ImGui::GetID("##PageMark"), lit, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + side, p.y + side), ImGui::GetColorU32(Mix(Col(VioletTheme::kFieldBg), Col(VioletTheme::kAccentSoft), on)), VioletTheme::kRadiusCard * u);
    DrawIcon(dl, icon, ImVec2(p.x + (side - is) * 0.5f, p.y + (side - is) * 0.5f), is, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kAccentText), on)));
    return kPageMark * u;
}
// A page title's size: smaller where a long word would be cut in `room` pixels
float PageTitleScale(const char* title, float room) {
    PushSized(VioletTheme::BoldFont(), kPageTitleScale);
    const float word = WidestWord(T(title));
    ImGui::PopFont();
    return word > room ? std::fmax(kCardTitleScale, kPageTitleScale * room / word * 0.98f) : kPageTitleScale;
}
// The height of a page's title and subtitle in `room` pixels
float PageWordsHeight(const char* title, const char* subtitle, float room) {
    PushSized(VioletTheme::BoldFont(), PageTitleScale(title, room));
    float h = ImGui::CalcTextSize(T(title), nullptr, false, room).y;
    ImGui::PopFont();
    if (subtitle && *subtitle) h += kLineGap * Unit() + ImGui::CalcTextSize(T(subtitle), nullptr, false, room).y;
    return h;
}

void PageTitle(const char* title, const char* subtitle, float reserve) {
    if (Hidden()) return;
    if (g_lowWindow) subtitle = nullptr;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY(), mark = g_pageIcon != IconId::None ? Px(kPageMark) : 0.0f;
    const float room = std::fmax(ImGui::GetContentRegionAvail().x - mark - reserve, 1.0f), wordsH = PageWordsHeight(title, subtitle, room);
    PageMark(ImGui::GetCursorScreenPos(), wordsH);
    if (mark > 0.0f) {
        ImGui::SetCursorPosY(startY + std::fmax(0.0f, std::floor((Px(kPageTile) - wordsH) * 0.5f)));
        ImGui::Indent(mark);
    }
    // The spacing below an item is the one in effect when it is submitted: tight under the title only
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
    PushSized(VioletTheme::BoldFont(), PageTitleScale(title, room));
    ImGui::PushTextWrapPos(startX + mark + room);
    ImGui::TextWrapped("%s", T(title)); // a long translated title wraps instead of running past the page
    ImGui::PopFont();
    ImGui::PopStyleVar();
    if (subtitle && *subtitle) PageSubtitle(subtitle);
    ImGui::PopTextWrapPos();
    if (mark > 0.0f) {
        ImGui::Unindent(mark);
        ImGui::SetCursorPos(ImVec2(startX, std::fmax(ImGui::GetCursorPosY(), startY + Px(kPageTile) + Spacing())));
    }
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, Px(kSpace4) - 2.0f * Spacing())));
    g_pageBody.Mark();
}

// Esc closes the dialog on top, as its X does. Dear ImGui keeps a modal open. The first Esc is for what is open or typed in
// inside it: a dropdown it just closed, a field it just left
static bool ModalEscape() {
    static int depth = 0, frame = -1; // (the open popups when last asked)
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const int now = g.OpenPopupStack.Size, frames = g.FrameCount;
    const bool top = now == g.BeginPopupStack.Size, closedOne = frame == frames - 1 && depth > now;
    if (top || frame != frames) depth = now, frame = frames;
    const ImGuiID field = g.ActiveId ? g.ActiveId : g.ActiveIdPreviousFrame;
    const ImGuiInputTextState& text = g.InputTextState;
    // (a field nothing was typed in has nothing to leave: the dialog that opens in it closes at once)
    const bool free = !field || (text.ID == field && text.TextA.Data && text.TextToRevertTo.Data && !std::strcmp(text.TextA.Data, text.TextToRevertTo.Data));
    return top && !closedOne && free && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
}

bool BeginModal(const char* id, float widthUnits, bool* open) {
    const float u = Unit();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    float width = std::min(widthUnits * u, display.x - 32.0f);
    if (const ImGuiWindow* menu = ImGui::FindWindowByName("###ApexWindow"); menu && menu->WasActive && !menu->Hidden) // (inside the menu, however narrow)
        width = std::min(width, std::max(menu->Size.x - 2.0f * kSpace4 * u, 360.0f * u));
    width = std::floor(std::max(1.0f, width));
    // (only the height follows the content: full-width fields must not feed back into the next frame's width)
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, std::max(1.0f, display.y - 32.0f)));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
    // Centred on the menu (the menu's window, ###ApexWindow), as it grows; on the screen when the menu is not shown
    ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    if (const ImGuiWindow* menu = ImGui::FindWindowByName("###ApexWindow"); menu && menu->WasActive && !menu->Hidden)
        centre = ImVec2(menu->Pos.x + menu->Size.x * 0.5f, menu->Pos.y + menu->Size.y * 0.5f);
    if (const ImGuiWindow* self = ImGui::FindWindowByName(id)) { // (whole on the screen, wherever the menu is)
        const ImVec2 half(self->Size.x * 0.5f + 16.0f, self->Size.y * 0.5f + 16.0f);
        centre = ImVec2(std::clamp(centre.x, half.x, std::max(half.x, display.x - half.x)), std::clamp(centre.y, half.y, std::max(half.y, display.y - half.y)));
    }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // (a card's padding; a screen under 800 px high keeps the 12 of a row's spacing so a long dialog still fits)
    const float pad = Px(display.y < 800.0f ? kSpace3 : kSpace4);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, VioletTheme::kRadiusPanel * u);
    // (no scrollbar of its own: it grew a stray one while fitting its content; a long body scrolls in its own list)
    const bool shown = ImGui::BeginPopupModal(id, open, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                                        ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(2);
    if (shown && ModalEscape()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (open) *open = false;
        return false;
    }
    return shown;
}

bool ModalHeader(IconId icon, const char* title, const char* line, const char* closeTip) {
    bool close = false;
    HeaderExtra extra;
    extra.iconOff = extra.iconOn = IconId::X, extra.value = &close, extra.tooltip = closeTip;
    CardHeader(icon, title, line, nullptr, nullptr, true, &extra);
    CardDivider();
    return close;
}

bool ModalFooter(float firstWidth, float lastWidth) {
    CardDivider();
    const float available = ImGui::GetContentRegionAvail().x;
    const float total = firstWidth + (lastWidth > 0.0f ? Px(kSpace2) + lastWidth : 0.0f);
    const bool oneRow = total <= available;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, available - (oneRow ? total : firstWidth)));
    return oneRow;
}
void ModalLastAction(float lastWidth, bool oneRow) {
    if (oneRow) ImGui::SameLine(0.0f, Px(kSpace2));
    else ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - lastWidth),
                                    ImGui::GetCursorPosY() + std::fmax(0.0f, Px(kSpace2) - ImGui::GetStyle().ItemSpacing.y))); // (as far apart as side by side)
}

bool PageHeader(const char* title, const char* subtitle, bool* toggle, bool toggleEnabled, const char* tooltip, HeaderExtra* extra,
                const char* chip, const char* offSubtitle) {
    if (extra) extra->clicked = extra->held = false;
    if (Hidden()) {
        // Search: the feature's switch, as a row of its own
        if (!toggle) { g_pageIcon = IconId::None; return false; }
        ImGui::BeginDisabled(!toggleEnabled);
        const bool clicked = SwitchRow(title, toggle, subtitle, {}, std::exchange(g_pageIcon, IconId::None)); // (the page's icon)
        ImGui::EndDisabled();
        return clicked;
    }
    if (g_lowWindow) subtitle = nullptr, offSubtitle = offSubtitle ? "" : nullptr;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY();
    const float width = ImGui::GetContentRegionAvail().x;
    // The right cluster, from the switch leftwards; it ends where the cards' switches end (their padding inside)
    const ImVec2 sw = ToggleSwitchSize();
    const float bs = Px(kHeaderButton);
    float x = std::round(startX + width - (toggle ? kSpace4 * u : 0.0f)); // (squares alone: on the cards' edge)
    float toggleX = 0.0f, extraX = 0.0f, holdX = 0.0f, chipX = 0.0f;
    if (toggle) { toggleX = x - sw.x; x = toggleX - Px(kSpace3); }
    const bool hasExtra = extra && extra->value, hasHold = extra && extra->holdIcon != IconId::None;
    const ImVec2 chipSize = chip && *chip ? ChipSize(chip) : ImVec2(0.0f, 0.0f);
    const float extrasW = (hasExtra ? bs + Px(kSpace2) : 0.0f) + (hasHold ? bs + Px(kSpace2) : 0.0f) + (chipSize.x > 0.0f ? chipSize.x + Px(kSpace2) : 0.0f);
    const bool offNow = toggle && !*toggle && toggleEnabled && offSubtitle && *offSubtitle;
    const float mark = g_pageIcon != IconId::None ? Px(kPageMark) : 0.0f;
    // A long word that would be cut beside the squares sends them to a line of their own, under the words
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    const float titleWord = WidestWord(T(title));
    ImGui::PopFont();
    const bool under = extrasW > 0.0f && std::fmax(titleWord, WidestWord(T(offNow ? offSubtitle : subtitle))) > x - extrasW - startX - mark;
    if (under) {
        x = startX + mark;
        if (hasHold) { holdX = x; x += bs + Px(kSpace2); }
        if (hasExtra) { extraX = x; x += bs + Px(kSpace2); }
        chipX = x;
        x = toggle ? toggleX - Px(kSpace3) : startX + width;
    } else {
        if (hasExtra) { extraX = x - bs; x = extraX - Px(kSpace2); }
        if (hasHold) { holdX = x - bs; x = holdX - Px(kSpace2); }
        if (chipSize.x > 0.0f) { chipX = x - chipSize.x; x = chipX - Px(kSpace2); }
    }
    const float clusterW = startX + width - x;

    // Title (wraps short of the cluster) and subtitle, right of the page's icon
    const float room = std::fmax(width - mark - clusterW, 1.0f), wordsH = PageWordsHeight(title, offNow ? offSubtitle : subtitle, room);
    PushSized(VioletTheme::BoldFont(), PageTitleScale(title, room));
    const float titleH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    PageMark(ImGui::GetCursorScreenPos(), wordsH, !toggle || *toggle);
    if (mark > 0.0f) {
        ImGui::SetCursorPosY(startY + std::fmax(0.0f, std::floor((Px(kPageTile) - wordsH) * 0.5f)));
        ImGui::Indent(mark);
    }
    const float middle = mark > 0.0f ? std::fmax(Px(kPageTile), wordsH) * 0.5f : titleH * 0.5f;
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
    PushSized(VioletTheme::BoldFont(), PageTitleScale(title, room));
    ImGui::PushTextWrapPos(startX + width - (clusterW > kSpace4 * u + 1.0f ? clusterW : 0.0f));
    ImGui::TextWrapped("%s", T(title));
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::PopStyleVar();
    if (extra && extra->titleBadge) { // after a one-line title, when it fits before the cluster
        const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax(), cs = ChipSize(extra->titleBadge);
        if (mx.y - mn.y < titleH * 1.5f && mx.x + kSpace2 * u + cs.x <= ToScreen(startX + width - clusterW, 0.0f).x)
            BadgeChip(ImGui::GetWindowDrawList(), ImVec2(mx.x + kSpace2 * u, mn.y + std::round((titleH - cs.y) * 0.5f)), extra->titleBadge);
    }
    // (not while the switch is inert: an unsupported game or features starting, where nothing was turned off)
    const char* shown = offNow ? offSubtitle : subtitle;
    if (shown && *shown) { // (short of the cluster, which is centred on both lines beside the icon)
        if (mark > 0.0f) ImGui::PushTextWrapPos(startX + width - clusterW);
        PageSubtitle(shown);
        if (mark > 0.0f) ImGui::PopTextWrapPos();
    }
    if (mark > 0.0f) ImGui::Unindent(mark);
    float after = std::fmax(ImGui::GetCursorPosY(), mark > 0.0f ? startY + Px(kPageTile) + Spacing() : 0.0f);
    const float underY = std::round(after + Px(kSpace3) - Spacing());
    if (under) after = underY + (hasExtra || hasHold ? bs : chipSize.y) + Spacing();

    // The cluster, centred on the words (without an icon: on the title's first line)
    const auto at = [&](float px, float h, bool extras = true) {
        ImGui::SetCursorPos(ImVec2(px, under && extras ? underY + (hasExtra || hasHold ? std::round((bs - h) * 0.5f) : 0.0f) : std::round(startY + middle - h * 0.5f)));
    };
    if (chipSize.x > 0.0f) {
        at(chipX, chipSize.y);
        ChipImpl(chip, VioletTheme::kTextMuted);
        Tooltip(extra && extra->chipTooltip ? extra->chipTooltip : kCostChipTooltip);
    }
    if (hasHold) {
        at(holdX, bs);
        ImGui::BeginDisabled(!extra->enabled || !extra->holdEnabled);
        bool down = false;
        HeaderSquare("##PageHold", extra->holdIcon, extra->holdTooltip, false, &down);
        extra->held = extra->enabled && extra->holdEnabled && down;
        ImGui::EndDisabled();
    }
    if (hasExtra) {
        at(extraX, bs);
        ImGui::BeginDisabled(!extra->enabled);
        extra->clicked = HeaderSquare("##PageExtra", *extra->value ? extra->iconOn : extra->iconOff, extra->tooltip, *extra->value);
        if (extra->clicked) *extra->value = !*extra->value;
        ImGui::EndDisabled();
    }
    bool clicked = false;
    if (toggle) {
        at(toggleX, sw.y, false);
        ImGui::BeginDisabled(!toggleEnabled);
        clicked = ToggleSwitch("##PageOn", toggle);
        ImGui::EndDisabled();
        Tooltip(tooltip);
        if (IsFocusRow(title) && (g_focusCard.empty() || g_focusCard == T(title))) g_lastRowTop = startY, FocusPulse(startX, after - Spacing()); // (a search result: the page's switch)
        if (clicked) ReportLabel(title, *toggle ? "{} turned on" : "{} turned off");
    }
    ImGui::SetCursorPos(ImVec2(startX, after));
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, Px(kSpace4) - 2.0f * Spacing())));
    g_pageBody.Mark();
    return clicked;
}

// A page title's subtitle: MutedText with its lines even (EvenWrapX)
void PageSubtitle(const char* text) {
    if (Hidden()) return;
    const float set = ImGui::GetCurrentWindow()->DC.TextWrapPos, edge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::PushTextWrapPos(EvenWrapX(T(text), set > 0.0f ? std::fmin(set, edge) : edge));
    MutedText(text);
    ImGui::PopTextWrapPos();
}

void MutedText(const char* text) {
    if (Hidden()) return;
    PadAfterRow();
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextWrapped("%s", T(text));
    ImGui::PopStyleColor();
    NoteFinish(ImGui::GetCursorPosY() - Spacing());
}

void BulletLine(const char* text, bool translate) {
    if (Hidden()) return;
    const float u = Unit(), indent = kSpace4 * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + kSpace1 * u, p.y + ImGui::GetTextLineHeight() * 0.5f), 2.0f * u, U32(VioletTheme::kTextMuted), 12);
    ImGui::Indent(indent);
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextWrapped("%s", translate ? T(text) : text);
    ImGui::PopStyleColor();
    ImGui::Unindent(indent);
}

void NumberedSteps(const char* const* steps, int count) {
    if (Hidden()) return;
    const float u = Unit(), lineH = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 previous{};
    for (int i = 0; i < count; i++) {
        const ImVec2 b = ImGui::GetCursorScreenPos();
        const float br = std::max(9.0f * u, lineH * 0.45f);
        const ImVec2 center(b.x + br, b.y + lineH * 0.5f);
        if (i) dl->AddLine(ImVec2(previous.x, previous.y + br), ImVec2(center.x, center.y - br), U32(VioletTheme::kAccent, 0.3f), u);
        dl->AddCircleFilled(center, br, U32(VioletTheme::kAccentSoft), 24);
        previous = center;
        const std::string n = std::to_string(i + 1);
        const float numberSize = ImGui::GetFontSize() * 0.85f;
        const ImVec2 ns = ImGui::GetFont()->CalcTextSizeA(numberSize, FLT_MAX, 0.0f, n.c_str());
        dl->AddText(ImGui::GetFont(), numberSize, ImVec2(center.x - ns.x * 0.5f, center.y - ns.y * 0.5f), U32(VioletTheme::kText), n.c_str());
        ImGui::Dummy(ImVec2(2.0f * br, lineH));
        ImGui::SameLine(0.0f, kSpace3 * u);
        std::string_view words = T(steps[i]);
        if (const size_t dot = words.find(". "); dot != std::string_view::npos && dot > 0 && dot <= 2 &&
            words.substr(0, dot).find_first_not_of("0123456789") == std::string_view::npos)
            words.remove_prefix(dot + 2);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kText, 0.9f));
        ImGui::TextWrapped("%.*s", static_cast<int>(words.size()), words.data());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        if (i < count - 1) Gap(kRowGap);
    }
}

namespace {
// The turning arc (still with ReduceMotion) on a faint ring of radius r around c
void DrawSpinner(ImDrawList* dl, ImVec2 c, float r) {
    const float u = Unit(), a = ReduceMotion() ? -0.5f * IM_PI : static_cast<float>(ImGui::GetTime()) * 6.0f;
    dl->AddCircle(c, r - u, ImGui::GetColorU32(Col(VioletTheme::kAccentText, 0.25f)), 24, 2.0f * u);
    dl->PathArcTo(c, r - u, a, a + 1.6f, 12);
    dl->PathStroke(ImGui::GetColorU32(Col(VioletTheme::kAccentText)), 0, 2.0f * u);
}
} // namespace

void BusySpinner(bool frameLine) {
    if (Hidden()) return;
    const float u = Unit(), r = kSpinnerSize * 0.5f * u, h = frameLine ? ImGui::GetFrameHeight() : ImGui::GetTextLineHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(2.0f * r, h));
    DrawSpinner(ImGui::GetWindowDrawList(), ImVec2(p.x + r, p.y + h * 0.5f), r);
    ImGui::SameLine(0.0f, kSpace2 * u);
}

void CardGroup(const char* text) {
    g_rowGroup = I18n::TrLabel(text);
    if (Hidden()) return;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX();
    ImGui::SetCursorPos(ImVec2(startX, GroupTop()));
    PushSized(VioletTheme::BoldFont(), 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kText));
    const std::string_view shown = I18n::TrLabel(text);
    ImGui::PushTextWrapPos(startX + ImGui::GetContentRegionAvail().x);
    ImGui::TextWrapped("%.*s", static_cast<int>(shown.size()), shown.data());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    // The first row starts right under the label: not a row end, so it draws no divider of its own
    ImGui::SetCursorPos(ImVec2(startX, LocalY(ImGui::GetItemRectMax().y) + kSpace3 * u - ImGui::GetStyle().ItemSpacing.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_exactGap.Mark();
}

bool CardGroupToggle(const char* id, const char* text, bool openByDefault) {
    g_rowGroup = I18n::TrLabel(text);
    if (Hidden()) return true; // search: the group's rows are searched, without the label
    const float u = Unit();
    ImGui::PushID(id);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID("##GroupOpen");
    bool open = storage->GetBool(key, openByDefault);
    open = FocusOpensGroup(storage, key, open, false);
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const float top = GroupTop();
    PushSized(VioletTheme::BoldFont(), 1.0f);
    const float lineH = ImGui::GetTextLineHeight(), h = std::fmax(lineH, 24.0f * u);
    const float is = kIconSmall * u, gap = VioletTheme::kControlIconGap * u;
    // (the label where CardGroup's is; the 24-unit target reaches into the gaps above and below it)
    ImGui::SetCursorPos(ImVec2(startX, top - std::floor((h - lineH) * 0.5f)));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##Group", ImVec2(width, h), ImGuiButtonFlags_EnableNav)) {
        open = !open;
        storage->SetBool(key, open);
    }
    const bool hot = HoverOrFocus();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string_view shown = I18n::TrLabel(text);
    const float textY = p.y + std::floor((h - lineH) * 0.5f), room = std::fmax(width - is - gap, 1.0f);
    if (DrawFitted(dl, ImVec2(p.x, textY), U32(VioletTheme::kText), shown, room) && hot) FullTextTooltip(shown);
    const float textW = std::fmin(ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x, room);
    DrawIcon(dl, open ? IconId::ChevronDown : IconId::ChevronRight, ImVec2(p.x + textW + gap, textY + (lineH - is) * 0.5f), is,
             U32(hot ? VioletTheme::kAccentText : VioletTheme::kTextMuted));
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    ImGui::PopFont();
    ImGui::PopID();
    // The first row starts right under the label (as CardGroup); a closed group leaves the same gap before what follows
    ImGui::SetCursorPos(ImVec2(startX, LocalY(textY + lineH) + kSpace3 * u - ImGui::GetStyle().ItemSpacing.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_exactGap.Mark();
    return open;
}

// The cards' windows (BeginCard): a note inside one is drawn as a line of the card, never a box inside the box
std::vector<ImGuiID> g_cardWindows;
bool InCard() {
    for (const ImGuiWindow* w = ImGui::GetCurrentWindow(); w && (w->Flags & ImGuiWindowFlags_ChildWindow); w = w->ParentWindow)
        if (std::find(g_cardWindows.begin(), g_cardWindows.end(), w->ID) != g_cardWindows.end()) return true;
    return false;
}

namespace {
// A greyed row says why (BeginGreyed) while the pointer rests anywhere on it, as soon as a control's tooltip would. Its info
// icon and a cut name show their own instead
void RowWhyGreyed(ImVec2 a, ImVec2 b) {
    static ImGuiID s_row = 0;
    static double s_since = 0.0;
    static int s_frame = -1;
    static bool s_rested = false;
    const ImGuiContext& g = *GImGui;
    if (!(g.CurrentItemFlags & ImGuiItemFlags_Disabled) || !ImGui::IsWindowHovered() || !ImGui::IsMouseHoveringRect(a, b)) return;
    const char* why = WhyGreyed();
    if (!why) return;
    const ImGuiWindow* w = g.CurrentWindow;
    const ImGuiID row = ImGui::GetID("##WhyGreyed") + static_cast<ImGuiID>(g_lastRowTop - w->DC.CursorStartPos.y + w->Pos.y);
    const int frame = std::exchange(s_frame, g.FrameCount);
    if (std::exchange(s_row, row) != row || g.FrameCount - frame > 1) s_since = g.Time, s_rested = false;
    s_rested = s_rested || (g.Time - s_since >= g.Style.HoverDelayShort && g.MouseStationaryTimer >= g.Style.HoverStationaryDelay);
    if (s_rested && g_tipFrame != g.FrameCount) ShowWhy(why);
}
// The row under the pointer lifts a little over its whole width: the eye goes from its name to the control at the far end
void RowHover(float bottom) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const bool held = std::exchange(g_rowHeld, false);
    const float crumb = std::exchange(g_crumbTop, -1.0f), top = crumb >= 0.0f ? crumb : g_lastRowTop; // (a search result lifts with its breadcrumb)
    const float u = Unit(), pad = Px(kSpace2), reach = pad - 1.0f; // (up to the hairline between two rows of a list)
    RowWhyGreyed(ImVec2(w->InnerRect.Min.x + pad, w->Pos.y - w->Scroll.y + g_lastRowTop - (crumb >= 0.0f ? 0.0f : reach)), // (its breadcrumb has a tooltip of its own)
                 ImVec2(w->InnerRect.Max.x - pad, w->Pos.y - w->Scroll.y + bottom + reach));
    if (std::exchange(g_rowStill, false) || !InCard()) return;
    const ImVec2 a(w->InnerRect.Min.x + pad, w->Pos.y - w->Scroll.y + top - reach), b(w->InnerRect.Max.x - pad, w->Pos.y - w->Scroll.y + bottom + reach);
    const bool on = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(a, b);
    const float t = Fade(ImGui::GetID("##RowHover") + static_cast<ImGuiID>(g_lastRowTop - w->DC.CursorStartPos.y + w->Pos.y), on, VioletTheme::kMotionFast);
    if (t > 0.0f) w->DrawList->AddRectFilled(a, b, U32(VioletTheme::kText, kHoverAlpha * (held ? 2.0f : 1.0f) * t), VioletTheme::kRadiusControl * u);
}
} // namespace

// Every note (IconNote, NoteAction) is at least a compact button plus kSpace1 above and below high, so a note with an
// action and one without line up when they sit side by side or one after another
float NoteMinHeight() {
    ControlSizeScope compact(ControlSize::Compact);
    return ImGui::GetFrameHeight() + 2.0f * kSpace1 * Unit();
}

// Where a note's icon and words stand: inside a card, its rows' columns; a page's box, the same columns as the title and the
// cards around it; a dialog's box, close together
struct NoteColumns { float pad, words, mark; };
static NoteColumns ColumnsOfNote(bool card, float icon) {
    if (card) return {0.0f, MarkWords(icon), MarkX(0.0f, icon)};
    if (RestFill() != VioletTheme::kFieldBg) return {Px(kSpace3), icon + Px(kSpace2), 0.0f};
    return {Px(kSpace4), Px(kIconColumn), std::round((Px(kRowIconBox) - icon) * 0.5f)};
}
// A warning's or an error's words: a step towards the text on a light ground, where the colour alone is too pale
static ImVec4 InkOf(unsigned rgb) { return VioletTheme::g_light && rgb != VioletTheme::kTextMuted ? Mix(Col(rgb), Col(VioletTheme::kText), 0.25f) : Col(rgb); }

void IconNote(IconId icon, const char* text, unsigned rgb) {
    if (Hidden()) return;
    text = T(text);
    const float u = Unit();
    const float s = kIconSmall * u;
    // (inside a card: a line of the card, aligned with its rows, no box; on a page: the tinted box)
    const bool card = InCard();
    PadAfterRow(card ? kRowGap : kSpace2, card);
    const auto [padX, words, markX] = ColumnsOfNote(card, s);
    const float padY = card ? 0.0f : Px(kSpace2);
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float lineH = ImGui::GetTextLineHeight();
    const float textW = EvenWrap(text, std::fmax(width - 2.0f * padX - words, 20.0f * u));
    const ImU32 ink = ImGui::GetColorU32(InkOf(rgb));
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, textW);
    const float h = card ? std::fmax(ts.y, lineH) + 2.0f * padY : std::fmax(std::fmax(ts.y, lineH) + 2.0f * padY, NoteMinHeight());

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!card) dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), U32(rgb, 0.10f), VioletTheme::kRadiusTile * u);
    if(ts.y <= lineH + 0.5f) {
        const float cy=p.y+h*0.5f;
        DrawIcon(dl,icon,ImVec2(p.x+padX+markX,cy-s*0.5f),s,ink);
        dl->AddText(ImVec2(p.x+padX+words,LabelTextY(text,cy)),ink,text);
    } else {
        // (the icon on the first line's capitals: a line box's centre sits above them)
        const float firstCy = p.y + padY + lineH * 0.5f, middle = firstCy - LabelTextY(text, firstCy);
        DrawIcon(dl, icon, ImVec2(p.x + padX + markX, p.y + padY + middle - s * 0.5f), s, ink);
        ImGui::SetCursorPos(ImVec2(startX + padX + words, startY + padY));
        ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 0.0f);
        // Multiline notes keep normal line spacing and their own text baseline.
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(startX + padX + words + textW + 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, InkOf(rgb));
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::PopStyleVar();
        ImGui::EndGroup();
    }
    // The whole box is the item (hover it for a tooltip)
    ImGui::SetCursorPos(ImVec2(startX, startY));
    ImGui::Dummy(ImVec2(width, h));
    NoteFinish(startY + h);
}

// A way to a related place: the words and an arrow after them, one target, no button (text: translated)
// (a sentence, then what a click does in the accent)
static bool LinkLine(IconId icon, const char* text, const char* action) {
    // (the 24-unit target reaches into the gaps above and below the words, which stand where a row's would)
    PadAfterRow(kRowGap, true);
    const float u = Unit(), is = kIconSmall * u, gap = Px(kSpace2);
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY(), width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string_view label = I18n::TrLabel(action);
    const std::string name(label.substr(0, label.find("##")));
    const bool card = InCard();
    const float words = card ? MarkWords(is) : is + gap, markX = card ? MarkX(0.0f, is) : 0.0f;
    const float wrap = std::fmax(width - words, 40.0f * u), lineH = ImGui::GetTextLineHeight(), nameW = ImGui::CalcTextSize(name.c_str()).x;
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, wrap);
    const bool beside = ts.y < lineH * 1.5f && words + ts.x + gap + nameW + gap + is <= width; // (else under the sentence)
    const float h = ts.y + (beside ? 0.0f : lineH + Px(kLineGap)), right = words + (beside ? ts.x + gap + nameW : std::fmax(ts.x, nameW)) + gap + is;
    const float pad = std::ceil(std::fmax(kSpace1 * u, (24.0f * u - h) * 0.5f));
    ImGui::PushID(text);
    ImGui::SetCursorPos(ImVec2(startX + markX, startY - pad));
    const float below = ImGui::GetCurrentWindow()->DC.CursorMaxPos.y; // (the target's reach under the words is not the card's height)
    const bool clicked = ImGui::InvisibleButton("##Link", ImVec2(std::fmin(width, right) - markX, h + 2.0f * pad), ImGuiButtonFlags_EnableNav);
    ImGui::GetCurrentWindow()->DC.CursorMaxPos.y = below;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over = Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over));
    const float line = p.y + lineH * 0.5f, cy = line + (line - LabelTextY(text, line)) - lineH * 0.5f; // (on the first line's capitals)
    DrawIcon(dl, icon, ImVec2(p.x + markX, cy - is * 0.5f), is, ink);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + words, p.y), ink, text, nullptr, wrap);
    const ImVec2 at(p.x + words + (beside ? ts.x + gap : 0.0f), p.y + (beside ? 0.0f : ts.y + Px(kLineGap)));
    dl->AddText(at, U32(VioletTheme::kAccentText), name.c_str());
    DrawIcon(dl, IconId::ArrowRight, ImVec2(at.x + nameW + (kSpace1 + 3.0f * over) * u, at.y + (cy - p.y) - is * 0.5f), is, U32(VioletTheme::kAccentText));
    ImGui::SetCursorPos(ImVec2(startX, startY));
    ImGui::Dummy(ImVec2(width, h));
    NoteFinish(startY + h);
    return clicked;
}
bool LinkRow(IconId icon, const char* text) {
    if (Hidden()) return false;
    PadAfterRow(kRowGap, true);
    const float u = Unit(), is = kIconSmall * u, gap = Px(kSpace2);
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY(), width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const std::string shown(I18n::TrLabel(text));
    const bool card = InCard();
    const float words = card ? MarkWords(is) : is + gap, markX = card ? MarkX(0.0f, is) : 0.0f;
    const float wrap = EvenWrap(shown.c_str(), std::fmax(width - words - gap - is, 40.0f * u)), lineH = ImGui::GetTextLineHeight();
    const ImVec2 ts = ImGui::CalcTextSize(shown.c_str(), nullptr, false, wrap);
    const char *const end = shown.c_str() + shown.size(), *last = shown.c_str(); // the last line, which the arrow follows
    for (const char* at = last; at < end;) {
        last = at, at = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), at, end, wrap);
        if (at <= last) break;
        while (at < end && (*at == ' ' || *at == '\n')) at++;
    }
    const float pad = std::ceil(std::fmax(kSpace1 * u, (24.0f * u - ts.y) * 0.5f));
    ImGui::PushID(text);
    ImGui::SetCursorPos(ImVec2(startX + markX, startY - pad));
    const float below = ImGui::GetCurrentWindow()->DC.CursorMaxPos.y; // (as LinkLine's)
    const bool clicked = ImGui::InvisibleButton("##LinkRow", ImVec2(words + ts.x + gap + is - markX, ts.y + 2.0f * pad), ImGuiButtonFlags_EnableNav);
    ImGui::GetCurrentWindow()->DC.CursorMaxPos.y = below;
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over = Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(Mix(Col(VioletTheme::kAccentText), Col(VioletTheme::kText), over));
    const float line = p.y + lineH * 0.5f, cy = line + (line - LabelTextY(shown, line)) - lineH * 0.5f; // (on the first line's capitals)
    DrawIcon(dl, icon, ImVec2(p.x + markX, cy - is * 0.5f), is, ink);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + words, p.y), ink, shown.c_str(), nullptr, wrap);
    DrawIcon(dl, IconId::ArrowRight, ImVec2(p.x + words + ImGui::CalcTextSize(last).x + (kSpace1 + 3.0f * over) * u, cy + ts.y - lineH - is * 0.5f), is, ink);
    ImGui::SetCursorPos(ImVec2(startX, startY));
    ImGui::Dummy(ImVec2(width, ts.y));
    NoteFinish(startY + ts.y);
    return clicked;
}
bool NoteAction(IconId icon, const char* text, const char* action, IconId actionIcon, bool enabled, unsigned rgb, bool busy) {
    if (Hidden()) return false;
    text = T(text);
    const float u = Unit();
    const float s = kIconSmall * u;
    if (actionIcon == IconId::ArrowRight && enabled && !busy) return LinkLine(icon, text, action);
    const bool card = InCard(); // (inside a card: a line of the card with its button, no box)
    PadAfterRow(card ? kRowGap : kSpace2, card);
    const auto [padX, words, markX] = ColumnsOfNote(card, s);
    const float padY = card ? 0.0f : Px(kSpace1);
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ControlSizeScope compact(ControlSize::Compact);
    const float frameH = ImGui::GetFrameHeight(), lineH = ImGui::GetTextLineHeight();
    const float buttonW = ButtonWidth(action, true);
    // (the words take what the button leaves; a narrow note puts the button under them, where they start)
    const float besideW = width - 2.0f * padX - words - buttonW - kSpace3 * u;
    const bool beside = besideW >= 160.0f * u;
    const float textW = EvenWrap(text, beside ? besideW : std::fmax(width - 2.0f * padX - words, 20.0f * u));
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, textW);
    const float textH = std::fmax(ts.y, lineH);
    const float over = card ? 0.0f : Px(kSpace2), below = card ? 0.0f : Px(kSpace3); // (the button's edge as far from the box as the words' ink)
    const float h = beside ? std::fmax(textH + 2.0f * over, frameH + 2.0f * padY) : over + textH + Px(kSpace2) + frameH + below;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!card) dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), U32(rgb, 0.10f), VioletTheme::kRadiusTile * u);
    const float textTop = std::round(beside ? p.y + (h - textH) * 0.5f : p.y + over);
    const float noteCy = textTop + lineH * 0.5f, noteInk = noteCy - LabelTextY(text, noteCy); // (on the first line's capitals)
    if (busy) DrawSpinner(dl, ImVec2(p.x + padX + markX + s * 0.5f, textTop + noteInk), s * 0.5f);
    else DrawIcon(dl, icon, ImVec2(p.x + padX + markX, textTop + noteInk - s * 0.5f), s, ImGui::GetColorU32(InkOf(rgb)));
    ImGui::SetCursorScreenPos(ImVec2(p.x + padX + words, textTop));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW + 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, InkOf(rgb));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(beside ? p.x + width - padX - buttonW : p.x + padX + std::fmin(words, std::fmax(0.0f, width - 2.0f * padX - buttonW)), std::round(beside ? p.y + (h - frameH) * 0.5f : p.y + h - below - frameH)));
    ImGui::BeginDisabled(!enabled);
    // (a note is a side step: a quiet button, so the page's own action keeps the accent)
    const bool clicked = IconTextButton(action, actionIcon, nullptr, ButtonKind::Secondary);
    ImGui::EndDisabled();
    ImGui::SetCursorPos(ImVec2(startX, startY));
    ImGui::Dummy(ImVec2(width, h));
    NoteFinish(startY + h);
    return clicked;
}

void FactRow(const char* const* labels, const char* const* values, int count) {
    if (Hidden() || count <= 0) return;
    PadAfterRow();
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY();
    const float width = ImGui::GetContentRegionAvail().x;
    const float gap = kSpace3 * u;
    // Side by side while each column keeps 90 units; else one under the other
    const bool stacked = (width - gap * static_cast<float>(count - 1)) / static_cast<float>(count) < 90.0f * u;
    const float colW = stacked ? width : (width - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    float y = startY, bottom = startY;
    for (int i = 0; i < count; i++) {
        const float x = stacked ? startX : startX + static_cast<float>(i) * (colW + gap);
        ImGui::SetCursorPos(ImVec2(x, stacked ? y : startY));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(x + colW);
        PushSized(nullptr, kSmallScale);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
        ImGui::TextWrapped("%s", T(labels[i]));
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::TextWrapped("%s", T(values[i]));
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        bottom = std::fmax(bottom, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY());
        y = bottom + kSpace1 * u;
    }
    ImGui::SetCursorPos(ImVec2(startX, startY));
    ImGui::Dummy(ImVec2(width, bottom - startY));
}

void Gap(float units) {
    if (Hidden()) return;
    const float y = ImGui::GetCursorPosY();
    if (g_cardBody.At(y)) return; // (a card's first item has the card's own padding above it)
    ImGui::SetCursorPosY(std::round(y + units * Unit() - 2.0f * Spacing())); // (the spacing after the item above and after this one)
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_exactGap.Mark();
}

// ---- controls ----

ImVec2 ToggleSwitchSize() { return ImVec2(Px(kSwitchW), Px(kSwitchH)); }

float IconColumn() { return InIconColumn() ? Px(kIconColumn) : 0.0f; }

void DrawSwitch(ImDrawList* dl, ImVec2 p, ImGuiID key, bool on, float over) {
    const float u = Unit();
    const ImVec2 size = ToggleSwitchSize();
    // Off: a quiet outlined track with a small muted knob; on: the accent with a larger knob in the ink that reads on it
    const float t = Smooth(Fade(key, on, VioletTheme::kMotionBase));
    const float r = size.y * 0.5f;
    const ImVec4 off = Mix(Col(VioletTheme::kFieldBg), Col(VioletTheme::kSelectedBg), over), lit = Mix(Col(VioletTheme::kAccent), Col(VioletTheme::kAccentText), over * 0.6f);
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(Mix(off, lit, t)), r);
    if (t < 1.0f) dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(Mix(Col(VioletTheme::kInputBorderHover, 1.0f - t), Col(VioletTheme::kTextMuted, 1.0f - t), over)), r, 0, 1.0f * u);
    const float knobR = r - (4.5f - 1.5f * t - 0.5f * over) * u;
    dl->AddCircleFilled(ImVec2(p.x + r + (size.x - 2.0f * r) * t, p.y + r), knobR, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kOnAccent), t)));
}

bool ToggleSwitch(const char* id, bool* v) {
    const float u = Unit();
    const ImVec2 size = ToggleSwitchSize();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    bool hovered = ImGui::IsItemHovered();
    // (laid out at its drawn size; the 3 units above and below it are clickable too)
    if (!hovered && !(GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) && ImGui::IsWindowHovered() && !GImGui->HoveredIdPreviousFrame &&
        !ImGui::IsAnyItemActive() &&
        ImGui::IsMouseHoveringRect(ImVec2(p.x, p.y - 3.0f * u), ImVec2(p.x + size.x, p.y + size.y + 3.0f * u))) {
        hovered = true;
        clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    }
    if (clicked) *v = !*v;

    Tooltip(nullptr); // (why it is greyed)
    DrawSwitch(ImGui::GetWindowDrawList(), p, ImGui::GetItemID(), *v, Fade(ImGui::GetItemID() + 1, hovered, VioletTheme::kMotionFast) * (ImGui::IsItemActive() ? 1.6f : 1.0f));
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

bool SwitchRow(const char* label, bool* v, const char* tooltip, BoolDefault def, IconId icon) {
    RowDecor d = TakeDecor(label);
    const float minHeight = std::exchange(g_nextMinHeight, 0.0f);
    if (!RowVisible(label, tooltip)) return false;
    d.hasDefault = def.value >= 0;
    d.changed = d.hasDefault && (*v != (def.value == 1));
    const float u = Unit();
    const ImVec2 sw = ToggleSwitchSize();
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const float top = RowTop();

    // Label (after the optional icon) with its description below, both wrapped short of the switch
    float textX = startX;
    if (icon == IconId::None) icon = IconOfRow(label);
    textX = RowTextX(startX, icon != IconId::None);
    const float wrapX = startX + width - sw.x - kSpace3 * u;
    ImGui::SetCursorPos(ImVec2(textX, top));
    LabelInfo li;
    // with a least height (SetNextRowMinHeight) the text block is centred in it, as a slider row's label beside its track
    const float rowH = std::fmax(std::fmax(RowText(label, tooltip, wrapX, d, &li, minHeight), sw.y), minHeight);

    DrawRowIcon(icon, startX, top, rowH, VioletTheme::kTextSoft);
    // The switch, centred on the text block
    ImGui::SetCursorPos(ImVec2(startX + width - sw.x, std::round(top + (rowH - sw.y) * 0.5f)));
    ImGui::PushID(label);
    bool clicked = ToggleSwitch("##Switch", v);
    const ImVec2 rowMin = ToScreen(startX, top);
    if (RowDecorations(d, li, rowMin, ImVec2(rowMin.x + width, rowMin.y + rowH))) {
        *v = def.value == 1;
        clicked = true;
        ReportLabel(label, "{} reset");
    } else if (clicked) {
        ReportLabel(label, *v ? "{} turned on" : "{} turned off");
    }
    ImGui::PopID();

    RowFinish(startX, top + rowH);
    return clicked;
}

bool BeginControlRow(const char* label, const char* description, float controlsWidth, IconId icon, float controlsHeight) {
    const RowDecor d = TakeDecor(label);
    const unsigned iconRgb = std::exchange(g_nextIconRgb, 0u);
    if (!RowVisible(label, description)) { g_nextDescRgb = 0; return false; }
    g_inControlRow = true;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const float top = RowTop();
    const float frameH = controlsHeight > 0.0f ? controlsHeight : ImGui::GetFrameHeight();
    const float minimumHeight = ImGui::GetFrameHeight();
    // (controls wider than the shared control column go under the text, on the right: a row of three buttons squeezed
    // its description into a narrow column)
    const float column = InlineControlWidth(width);
    if (icon == IconId::None) icon = IconOfRow(label);
    const float textX = RowTextX(startX, icon != IconId::None);
    // (a name alone, with a value or a button: beside it while both fit)
    const std::string_view name = g_rowRaw ? std::string_view(label, VisibleEnd(label) - label) : I18n::TrLabel(label);
    const float least = description && *description ? 120.0f * u : ImGui::CalcTextSize(name.data(), name.data() + name.size()).x + DecorWidth(d);
    const float beside = startX + width - textX - controlsWidth - kSpace3 * u;
    bool stacked = beside < least || (description && *description && column > 0.0f && controlsWidth > column + 1.0f);
    if (!stacked && description && *description) { // (and under a description it would squeeze into more than four lines)
        PushSized(nullptr, kSmallScale);
        stacked = ImGui::CalcTextSize(T(description), nullptr, false, beside).y > 4.5f * ImGui::GetFontSize();
        ImGui::PopFont();
    }
    const float wrapX = stacked ? startX + width : startX + width - controlsWidth - kSpace3 * u;
    // Keep the divider and right cluster anchored to the full row; only the text is indented.
    ImGui::SetCursorPos(ImVec2(textX, top));
    const float textWrapX = std::fmax(wrapX, textX + 40.0f * u);
    LabelInfo li;
    const float rowH = std::fmax(RowText(label, description, textWrapX, d, &li,
                                         stacked ? 0.0f : minimumHeight), stacked ? 0.0f : minimumHeight);
    g_ctrlReset = RowDecorations(d, li, ToScreen(startX, top), ToScreen(startX + width, top + rowH)); // Reset: SetNextRowDefault
    DrawRowIcon(icon, startX, top, rowH, iconRgb ? iconRgb : VioletTheme::kTextSoft);
    g_ctrlStartX = startX;
    g_ctrlTopScreen = ToScreen(startX, top).y;
    g_ctrlTop = top;
    g_ctrlStacked = stacked;
    // (under the text the controls start at the words, as every stacked control does; wider than that room, they end at the edge)
    const float controlsTop = std::round(stacked ? top + rowH + kSpace2 * u : top + (rowH - frameH) * 0.5f);
    g_ctrlBottom = stacked ? controlsTop + frameH : top + rowH;
    const float rightX = startX + std::fmax(0.0f, width - controlsWidth);
    ImGui::SetCursorPos(ImVec2(std::floor(stacked ? std::fmin(textX, rightX) : rightX), controlsTop));
    return true;
}

void SkipControlRow(const char* label, const char* description, float height) {
    TakeDecor();
    if (!RowVisible(label, description)) return;
    const float startX = ImGui::GetCursorPosX();
    RowFinish(startX, RowTop() + height); // RowTop's hairline is drawn where the row would be: outside the clip rect
}

void RowValue(const char* text, IconId icon, unsigned iconRgb) {
    if (g_ctrlStacked) { // (a line under the name, not a control: as close as a description)
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(kSpace2) + kLineGap * Unit());
        g_ctrlBottom = ImGui::GetCursorPosY() + ImGui::GetTextLineHeight();
    }
    const float u = Unit(), h = g_ctrlStacked ? ImGui::GetTextLineHeight() : ImGui::GetFrameHeight(), is = kIconSmall * u;
    if (icon != IconId::None) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(p.x, p.y + (h - is) * 0.5f), is, U32(iconRgb));
        ImGui::Dummy(ImVec2(is, h));
        ImGui::SameLine(0.0f, VioletTheme::kControlIconGap * u);
    }
    if (!g_ctrlStacked) ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

float ControlRowHeight() { return g_ctrlBottom - g_ctrlTop; }

void SetNextRowDefault(bool changed) { g_nextDefault = changed ? 1 : 0; }
bool ControlRowReset() { return g_ctrlReset; }

// ---- ColorField, ColorRow: a colour row and its popover ----
namespace {
namespace CM = ColorMath;
constexpr int kStripSteps = 48;

// The open popover's own state: hue, strength and brightness survive a drag through grey or black (the value alone
// would lose the hue there); re-split whenever the value changes from outside (Reset, Undo, an idea)
struct FieldState {
    ImGuiID id = 0;
    float h = 0.0f, s = 0.0f, b = 1.0f; // b: Surface / Held, the luma over the style's; Plain, the brightest channel
    float last[3] = {-1.0f, -1.0f, -1.0f};
    bool exact = false;
    char hex[8] = {};
    float height = 0.0f; // the popover's height last frame (flip above the swatch)
    bool up = false;     // it is above the swatch, and stays there while it fits (Exact makes it shorter)
};
FieldState g_field;

bool Lit(ColorKind k) { return k == ColorKind::Surface || k == ColorKind::Held; } // the value carries a brightness
float StyleLuma(const ColorFieldSpec& sp) { return std::fmax(sp.style ? CM::Luma(sp.style) : 1.0f, 1e-3f); }
float TintLimit(const ColorFieldSpec& sp, float h) { return sp.kind == ColorKind::Tint ? CM::TintMaxStrength(h, sp.capAfterLuma) : 1.0f; }

// What a swatch shows: past 1 (a bright curve) the hue at full brightness
ImU32 Shown(const float rgb[3]) {
    const float m = std::fmax(1.0f, std::fmax(rgb[0], std::fmax(rgb[1], rgb[2])));
    return WithStyleAlpha(ImGui::ColorConvertFloat4ToU32(
        ImVec4(std::clamp(rgb[0] / m, 0.0f, 1.0f), std::clamp(rgb[1] / m, 0.0f, 1.0f), std::clamp(rgb[2] / m, 0.0f, 1.0f), 1.0f)));
}

void Compose(const ColorFieldSpec& sp, float h, float s, float b, float out[3]) {
    CM::Chroma(h, s, out);
    if (!Lit(sp.kind) && sp.kind != ColorKind::Plain) return;
    const float k = sp.kind == ColorKind::Plain ? b : std::fmin(b * StyleLuma(sp) / CM::Luma(out), sp.maxValue); // (Chroma's luma is at least blue's)
    for (int c = 0; c < 3; c++) out[c] *= k;
}

void SplitInto(const ColorFieldSpec& sp, const float v[3]) {
    float m = 0.0f;
    CM::Split(v, g_field.h, g_field.s, m);
    if (Lit(sp.kind)) g_field.b = CM::Luma(v) / StyleLuma(sp);
    else if (sp.kind == ColorKind::Plain) g_field.b = m;
    std::copy(v, v + 3, g_field.last);
}

int ByteOf(float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }

void HexOf(const float v[3], char out[8]) {
    const float m = std::fmax(1.0f, std::fmax(v[0], std::fmax(v[1], v[2])));
    std::snprintf(out, 8, "%02X%02X%02X", ByteOf(v[0] / m), ByteOf(v[1] / m), ByteOf(v[2] / m));
}

bool Same(const float* a, const float* b) {
    for (int c = 0; c < 3; c++)
        if (std::fabs(a[c] - b[c]) > 1e-4f) return false;
    return true;
}

Drag g_stripDrag = Drag::None; // what a strip's drag did this frame (SwatchPopover: the color of the press)

// One strip (Hue, Strength, Brightness, R, G, B): the label and its value on one line, then the colours at every point
// (cols: kStripSteps + 1), the style's value as an amber tick under it (tick < 0: none). Past `limit` the strip is dim and
// the grab stops there. Mouse drag, or arrows / D-pad when focused (1 %, Shift 10 %). True when t changed.
bool Strip(const char* label, const char* value, float* t, const ImU32* cols, float tick, float limit = 1.0f) {
    const float u = Unit(), w = ImGui::GetContentRegionAvail().x, h = 16.0f * u, r = h * 0.5f;
    ImGui::PushID(label);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float lineH = ImGui::GetTextLineHeight();
    const ImVec2 a(p.x, p.y + lineH + kSpace2 * u), b(p.x + w, p.y + lineH + kSpace2 * u + h);
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y - kSpace1 * u)); // (a little taller than the strip: easier to grab)
    EndCalledOffDrag(ImGui::GetID("##Strip"));
    ImGui::InvisibleButton("##Strip", ImVec2(w, h + 3.0f * kSpace1 * u), ImGuiButtonFlags_EnableNav);
    if (const Drag drag = FollowDrag(); drag != Drag::None) g_stripDrag = drag;
    const ImGuiID id = ImGui::GetItemID();
    const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    const float x0 = a.x + r, x1 = b.x - r;
    float nt = *t;
    bool moved = false;
    if (active && !g_calledOff && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) nt = (ImGui::GetIO().MousePos.x - x0) / (x1 - x0), moved = true;
    if (ImGui::IsItemFocused()) { // (left / right move the grab here instead of the menu's focus)
        const float step = ImGui::GetIO().KeyShift ? 0.1f : 0.01f;
        for (const ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight}) {
            ImGui::SetKeyOwner(k, id);
            if (ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, id))
                nt += k == ImGuiKey_LeftArrow || k == ImGuiKey_GamepadDpadLeft ? -step : step, moved = true;
        }
    }
    if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    nt = std::clamp(nt, 0.0f, std::fmax(limit, 0.0f));
    const bool changed = moved && nt != *t;
    if (changed) *t = nt;

    // label, value (accent while dragged)
    dl->AddText(p, ImGui::GetColorU32(ImGuiCol_Text), T(label));
    if (value) {
        PushSized(nullptr, kSmallScale);
        const ImVec2 vs = ImGui::CalcTextSize(value);
        dl->AddText(ImVec2(b.x - vs.x, p.y + (lineH - vs.y) * 0.5f), U32(active ? VioletTheme::kAccentText : VioletTheme::kTextMuted), value);
        ImGui::PopFont();
    }
    // the colours (round ends), the dim part past the limit with a hard edge
    const float xl = limit >= 1.0f ? b.x : x0 + (x1 - x0) * std::fmax(limit, 0.0f);
    dl->PushClipRect(a, ImVec2(xl, b.y), true);
    dl->AddRectFilled(a, ImVec2(x0 + 1.0f, b.y), cols[0], r, ImDrawFlags_RoundCornersLeft);
    dl->AddRectFilled(ImVec2(x1 - 1.0f, a.y), b, cols[kStripSteps], r, ImDrawFlags_RoundCornersRight);
    for (int i = 0; i < kStripSteps; i++) {
        const float xa = x0 + (x1 - x0) * static_cast<float>(i) / kStripSteps, xb = x0 + (x1 - x0) * static_cast<float>(i + 1) / kStripSteps;
        dl->AddRectFilledMultiColor(ImVec2(xa, a.y), ImVec2(xb + 0.5f, b.y), cols[i], cols[i + 1], cols[i + 1], cols[i]);
    }
    dl->PopClipRect();
    if (xl < b.x) dl->AddRectFilled(ImVec2(xl, a.y), b, U32(VioletTheme::kInputBorder), r, ImDrawFlags_RoundCornersRight); // (Light tint past its cap: the row cannot take it)
    dl->AddRect(a, b, U32(VioletTheme::kInputBorder), r); // (a pale strip ends somewhere on a white dialog too)
    if (tick >= 0.0f && tick <= 1.0f) {
        const float mx = x0 + (x1 - x0) * tick;
        dl->AddRectFilled(ImVec2(mx - 1.0f * u, b.y + 2.0f * u), ImVec2(mx + 1.0f * u, b.y + 6.0f * u), U32(VioletTheme::kWarning));
    }
    // the grab: a white ring on the colour it sits on; dragged, larger with an accent halo
    const ImVec2 c(x0 + (x1 - x0) * std::clamp(*t, 0.0f, 1.0f), (a.y + b.y) * 0.5f);
    const float gr = (active ? 10.0f : 8.0f) * u;
    if (active) dl->AddCircleFilled(c, gr + 6.0f * u, U32(VioletTheme::kAccent, 0.28f));
    dl->AddCircleFilled(c, gr, cols[std::clamp(static_cast<int>(std::lround(*t * kStripSteps)), 0, kStripSteps)]);
    dl->AddCircle(c, gr - 1.5f * u, WithStyleAlpha(IM_COL32_WHITE), 0, 3.0f * u);
    dl->AddCircle(c, gr + 0.5f * u, WithStyleAlpha(IM_COL32(0, 0, 0, 153)), 0, 1.0f * u);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, id);
    ImGui::PopID();
    return changed;
}

// A muted line with an info icon (in the popover: IconNote is a card's line)
void FieldNote(const char* text) {
    const float u = Unit(), s = kIconSmall * u, gap = kSpace2 * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    PushSized(nullptr, kSmallScale);
    const float lineH = ImGui::GetTextLineHeight();
    DrawIcon(ImGui::GetWindowDrawList(), IconId::Info, ImVec2(p.x, p.y + (lineH - s) * 0.5f), s, U32(VioletTheme::kTextMuted));
    ImGui::SetCursorScreenPos(ImVec2(p.x + s + gap, p.y));
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(T(text));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// The popover's body; true when value changed
bool FieldBody(const char* label, float v[3], const ColorFieldSpec& sp) {
    const float u = Unit(), w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool changed = false;
    const bool exact = g_field.exact; // (a click on it counts from the next frame: never both parts at once, as tall as the two)
    const auto put = [&](const float p[3]) {
        if (Same(p, v)) return;
        std::copy(p, p + 3, v);
        std::copy(p, p + 3, g_field.last);
        changed = true;
    };
    const auto compose = [&] {
        float p[3];
        Compose(sp, g_field.h, std::fmin(g_field.s, TintLimit(sp, g_field.h)), g_field.b, p); // (s: the asked strength, kept past a capped hue)
        put(p);
    };
    const bool exactKind = sp.kind == ColorKind::Exact, plain = sp.kind == ColorKind::Plain;
    const float* style = sp.style ? sp.style : exactKind ? sp.def : nullptr;

    // the ideas: the style's colour first (amber tick under it), then the row's own; each keeps the brightness
    struct Chip { const char* name; float rgb[3]; };
    Chip chips[7];
    int n = 0;
    if (!exactKind && style) {
        chips[n].name = sp.styleName;
        std::copy(style, style + 3, chips[n++].rgb);
    }
    for (int i = 0; i < sp.ideaCount && n < 7; i++) {
        float h = 0.0f, s = 0.0f, m = 0.0f;
        CM::Split(sp.ideas[i].rgb, h, s, m);
        if (s > TintLimit(sp, h) + 1e-3f) continue; // (Light tint: past its cap)
        chips[n].name = sp.ideas[i].name;
        Compose(sp, h, s, g_field.b, chips[n++].rgb);
    }
    const char* chosen = nullptr;
    for (int i = 0; i < n && !chosen; i++)
        if (Same(chips[i].rgb, v)) chosen = chips[i].name;

    // title, the chosen idea's name on its right
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        PushSized(VioletTheme::BoldFont(), kCardTitleScale);
        const float th = ImGui::GetTextLineHeight();
        const std::string_view title = g_rowRaw ? std::string_view(label, VisibleEnd(label)) : I18n::TrLabel(label);
        const float chosenW = chosen ? ImGui::CalcTextSize(T(chosen)).x * kSmallScale / kCardTitleScale + kSpace3 * u : 0.0f;
        if (DrawFitted(dl, p, ImGui::GetColorU32(ImGuiCol_Text), title, w - chosenW)) FullTextTooltipAt(p, w - chosenW, title);
        ImGui::PopFont();
        if (chosen) {
            PushSized(nullptr, kSmallScale);
            const ImVec2 cs = ImGui::CalcTextSize(T(chosen));
            dl->AddText(ImVec2(p.x + w - cs.x, p.y + (th - cs.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), T(chosen));
            ImGui::PopFont();
        }
        ImGui::Dummy(ImVec2(w, th));
    }
    if (n) {
        ImGui::Dummy(ImVec2(0.0f, kSpace3 * u));
        const float cs = 30.0f * u, step = (w - cs) / 6.0f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        for (int i = 0; i < n; i++) {
            const ImVec2 c0(p.x + step * static_cast<float>(i), p.y), c1(c0.x + cs, c0.y + cs);
            ImGui::SetCursorScreenPos(c0);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##Idea", ImVec2(cs, cs), ImGuiButtonFlags_EnableNav)) {
                put(chips[i].rgb);
                SplitInto(sp, v);
            }
            const bool hov = ImGui::IsItemHovered();
            Tooltip(chips[i].name);
            dl->AddRectFilled(c0, c1, Shown(chips[i].rgb), VioletTheme::kRadiusControl * u);
            dl->AddRect(c0, c1, hov ? U32(VioletTheme::kAccent) : EmptyEdge(), VioletTheme::kRadiusControl * u, 0, hov ? 1.5f * u : 1.0f);
            if (chips[i].name == chosen) { // (a check on it, in the ink that reads on it: the ring around one is the keyboard's)
                const float is = kIconMedium * u;
                const ImVec4 on = ImGui::ColorConvertU32ToFloat4(Shown(chips[i].rgb));
                DrawIcon(dl, IconId::Check, ImVec2((c0.x + c1.x - is) * 0.5f, (c0.y + c1.y - is) * 0.5f), is, WithStyleAlpha(0.299f * on.x + 0.587f * on.y + 0.114f * on.z > 0.55f ? IM_COL32(0, 0, 0, 255) : IM_COL32_WHITE));
            }
            if (i == 0 && style) dl->AddRectFilled(ImVec2(c0.x + cs * 0.5f - 6.0f * u, c1.y + 8.0f * u), ImVec2(c0.x + cs * 0.5f + 6.0f * u, c1.y + 10.0f * u), U32(VioletTheme::kWarning), 1.0f * u);
            ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + cs));
        ImGui::Dummy(ImVec2(w, 10.0f * u));
    }
    ImGui::Dummy(ImVec2(0.0f, kSpace3 * u));

    // the style's own hue, strength and brightness: the amber ticks
    float sh = g_field.h, ss = 0.0f, sm = 0.0f;
    if (style) CM::Split(style, sh, ss, sm);
    const bool hasStyle = style != nullptr;
    char text[24];
    ImU32 cols[kStripSteps + 1];
    const auto stripAt = [&](float hh, float s, float b, int i) { // b < 0: at full brightness (a dark water's hues stay readable)
        float p[3];
        if (b < 0.0f) CM::Chroma(hh, s, p);
        else Compose(sp, hh, s, b, p);
        cols[i] = Shown(p);
    };
    const auto brightness = [&] {
        std::snprintf(text, sizeof text, "%.0f%%", g_field.b * 100.0f);
        for (int i = 0; i <= kStripSteps; i++) stripAt(g_field.h, g_field.s, sp.maxValue * static_cast<float>(i) / kStripSteps, i);
        float t = g_field.b / sp.maxValue;
        if (Strip("Brightness", sp.style || plain ? text : nullptr, &t, cols, hasStyle ? 1.0f / sp.maxValue : -1.0f)) {
            g_field.b = t * sp.maxValue;
            compose();
        }
    };
    if (exactKind) {
        static const char* const kChannel[3] = {"Red", "Green", "Blue"};
        for (int c = 0; c < 3; c++) {
            if (c) ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
            for (int i = 0; i <= kStripSteps; i++) {
                float p[3] = {v[0], v[1], v[2]};
                p[c] = sp.maxValue * static_cast<float>(i) / kStripSteps;
                cols[i] = Shown(p);
            }
            std::snprintf(text, sizeof text, "%.2f", v[c]);
            LocaleDecimal(text);
            float t = v[c] / sp.maxValue;
            if (Strip(kChannel[c], text, &t, cols, hasStyle ? style[c] / sp.maxValue : -1.0f)) {
                float p[3] = {v[0], v[1], v[2]};
                p[c] = t * sp.maxValue;
                put(p);
            }
        }
        // typed: each channel's exact value
        ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
        const ControlSizeScope size(ControlSize::Compact);
        const char* exactLabel = T("Exact");
        const float lw = ImGui::CalcTextSize(exactLabel).x, gap = kSpace2 * u;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddText(ImVec2(p.x, LabelTextY(exactLabel, p.y + ImGui::GetFrameHeight() * 0.5f)), U32(VioletTheme::kTextMuted), exactLabel);
        ImGui::SetCursorScreenPos(ImVec2(p.x + lw + gap, p.y));
        ImGui::SetNextItemWidth(std::fmax(w - lw - gap, 120.0f * u));
        float typed[3] = {v[0], v[1], v[2]};
        if (ImGui::InputFloat3("##Exact", typed, "%.2f")) {
            for (float& c : typed) c = std::isfinite(c) ? std::clamp(c, 0.0f, sp.maxValue) : 0.0f;
            put(typed);
        }
        return changed;
    }
    if (!exact) {
        for (int i = 0; i <= kStripSteps; i++) stripAt(static_cast<float>(i) / kStripSteps, std::fmax(g_field.s, 0.35f), -1.0f, i);
        float t = g_field.h;
        if (Strip("Hue", nullptr, &t, cols, hasStyle && ss > 1e-3f ? sh : -1.0f)) {
            g_field.h = t;
            compose();
        }
        ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
        const float lim = TintLimit(sp, g_field.h);
        t = std::fmin(g_field.s, lim); // (Light tint: a hue whose cap is lower takes the most it can)
        std::snprintf(text, sizeof text, "%.0f%%", t * 100.0f);
        for (int i = 0; i <= kStripSteps; i++) stripAt(g_field.h, static_cast<float>(i) / kStripSteps, -1.0f, i);
        if (Strip("Strength", text, &t, cols, hasStyle ? ss : -1.0f, lim)) {
            g_field.s = t;
            compose();
        }
        if (lim < 1.0f) {
            ImGui::Dummy(ImVec2(0.0f, kSpace2 * u));
            FieldNote("The grey end is more color than light can take");
        }
        if (sp.kind == ColorKind::Surface || plain) {
            ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
            brightness();
        } else if (sp.heldBy) {
            ImGui::Dummy(ImVec2(0.0f, kSpace2 * u));
            FieldNote(sp.heldBy);
        }
        if (sp.alpha) {
            ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
            float alpha = std::clamp(*sp.alpha, 0.0f, 1.0f);
            std::snprintf(text, sizeof text, "%.0f%%", alpha * 100.0f);
            const ImVec4 ground = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg), full = ImGui::ColorConvertU32ToFloat4(Shown(v));
            for (int i = 0; i <= kStripSteps; i++) cols[i] = ImGui::ColorConvertFloat4ToU32(Mix(ground, full, static_cast<float>(i) / kStripSteps));
            if (Strip("Opacity", text, &alpha, cols, -1.0f)) *sp.alpha = alpha, changed = true;
        }
    }

    // Exact: the colour as hex (and Brightness where the row owns it), in the strips' place
    ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
    {
        const ImGuiWindow* win = ImGui::GetCurrentWindow();
        const float y = std::floor(ImGui::GetCursorScreenPos().y);
        dl->PushClipRect(win->Pos, ImVec2(win->Pos.x + win->Size.x, win->Pos.y + win->Size.y), false); // (full width, past the padding)
        dl->AddRectFilled(ImVec2(win->Pos.x + 1.0f, y), ImVec2(win->Pos.x + win->Size.x - 1.0f, y + 1.0f), DividerColor());
        dl->PopClipRect();
    }
    ImGui::Dummy(ImVec2(0.0f, kSpace2 * u));
    char hex[8];
    HexOf(v, hex);
    {
        const float rowH = Px(kMenuRow), is = kIconSmall * u;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##Exact", ImVec2(w, rowH), ImGuiButtonFlags_EnableNav)) g_field.exact = !exact;
        if (ImGui::IsItemHovered()) dl->AddRectFilled(ImVec2(p.x - kSpace2 * u, p.y), ImVec2(p.x + w + kSpace2 * u, p.y + rowH), U32(VioletTheme::kText, kHoverAlpha), VioletTheme::kRadiusControl * u);
        const float cy = p.y + rowH * 0.5f;
        DrawIcon(dl, exact ? IconId::ChevronDown : IconId::ChevronRight, ImVec2(p.x, cy - is * 0.5f), is, U32(VioletTheme::kTextMuted));
        dl->AddText(ImVec2(p.x + is + kSpace2 * u, LabelTextY(T("Exact"), cy)), ImGui::GetColorU32(ImGuiCol_Text), T("Exact"));
        if (!exact) {
            char summary[32];
            if (sp.kind == ColorKind::Surface && sp.style) std::snprintf(summary, sizeof summary, "#%s  %.0f%%", hex, g_field.b * 100.0f);
            else std::snprintf(summary, sizeof summary, "#%s", hex);
            PushSized(nullptr, kSmallScale);
            const ImVec2 ss2 = ImGui::CalcTextSize(summary);
            dl->AddText(ImVec2(p.x + w - ss2.x, cy - ss2.y * 0.5f), U32(VioletTheme::kTextMuted), summary);
            ImGui::PopFont();
        }
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    }
    if (exact) {
        ImGui::Dummy(ImVec2(0.0f, kSpace2 * u));
        const ControlSizeScope size(ControlSize::Compact);
        const float fh = ImGui::GetFrameHeight(), gap = kSpace2 * u;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const char* hexLabel = T("Hex");
        const char* channels = sp.alpha ? "RGBA" : "RGB";
        const float lw = std::fmax(ImGui::CalcTextSize(hexLabel).x, plain ? ImGui::CalcTextSize(channels).x : 0.0f); // (one column for both rows)
        dl->AddText(ImVec2(p.x, LabelTextY(hexLabel, p.y + fh * 0.5f)), U32(VioletTheme::kTextMuted), hexLabel);
        ImGui::SetCursorScreenPos(ImVec2(p.x + lw + gap, p.y));
        const bool typed = NameField("##Hex", "RRGGBB", g_field.hex, 7, std::fmax(w - lw - fh - 2.0f * gap, 60.0f * u), ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase);
        if (!ImGui::IsItemActive()) std::memcpy(g_field.hex, hex, 7);
        else if (typed && std::strlen(g_field.hex) == 6) {
            unsigned x = 0;
            std::sscanf(g_field.hex, "%x", &x);
            const float X[3] = {static_cast<float>(x >> 16 & 0xFF) / 255.0f, static_cast<float>(x >> 8 & 0xFF) / 255.0f, static_cast<float>(x & 0xFF) / 255.0f};
            if (sp.kind == ColorKind::Surface) { // the colour itself at the shown scale (as HexOf took it), its luma held to the style's x maxValue (the engine's ceiling)
                const float m = std::fmax(1.0f, std::fmax(v[0], std::fmax(v[1], v[2])));
                float P[3] = {X[0] * m, X[1] * m, X[2] * m};
                if (const float y = CM::Luma(P), most = sp.maxValue * StyleLuma(sp); y > most)
                    for (float& c : P) c *= most / y;
                put(P);
                SplitInto(sp, v);
            } else if (plain) { // the whole color
                put(X);
                SplitInto(sp, v);
            } else if (X[0] + X[1] + X[2] > 0.0f) { // hue and strength (black has neither)
                float m = 0.0f;
                CM::Split(X, g_field.h, g_field.s, m);
                g_field.s = std::fmin(g_field.s, TintLimit(sp, g_field.h));
                compose();
            }
        }
        const ImVec2 c0(p.x + w - fh, p.y);
        dl->AddRectFilled(ImVec2(c0.x + 1.0f, c0.y + 1.0f), ImVec2(c0.x + fh - 1.0f, c0.y + fh - 1.0f), Shown(v), VioletTheme::kRadiusControl * u - 1.0f);
        dl->AddRect(c0, ImVec2(c0.x + fh, c0.y + fh), U32(VioletTheme::kInputBorder), VioletTheme::kRadiusControl * u);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + fh));
        ImGui::Dummy(ImVec2(w, 0.0f));
        if (plain) { // the channels as numbers, 0..255
            ImGui::Dummy(ImVec2(0.0f, kSpace2 * u));
            const float y = ImGui::GetCursorScreenPos().y;
            const int count = sp.alpha ? 4 : 3;
            const float between = Px(kSpace1), cw = std::floor((w - lw - gap - between * static_cast<float>(count - 1)) / static_cast<float>(count));
            dl->AddText(ImVec2(p.x, LabelTextY(channels, y + fh * 0.5f)), U32(VioletTheme::kTextMuted), channels);
            for (int c = 0; c < count; c++) {
                ImGui::SetCursorScreenPos(ImVec2(p.x + lw + gap + static_cast<float>(c) * (cw + between), y));
                ImGui::SetNextItemWidth(cw);
                ImGui::PushID(c);
                int byte = ByteOf(c < 3 ? v[c] : *sp.alpha);
                const bool set = ImGui::InputInt("##Channel", &byte, 0);
                FieldEdge(dl, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetItemID(), ImGui::IsItemHovered(), ImGui::IsItemActive());
                ImGui::PopID();
                if (!set) continue;
                const float to = static_cast<float>(std::clamp(byte, 0, 255)) / 255.0f;
                if (c == 3) { *sp.alpha = to, changed = true; continue; }
                float P[3] = {v[0], v[1], v[2]}; // (the others keep what a byte rounds)
                P[c] = to;
                put(P);
                SplitInto(sp, v);
            }
        }
        if (sp.kind == ColorKind::Surface) {
            ImGui::Dummy(ImVec2(0.0f, kSpace4 * u));
            brightness();
        }
    }
    return changed;
}
} // namespace

namespace {
bool g_openNextSwatch = false; // OpenNextColorBar
// The swatch at the cursor (size in pixels) and its popover; true on a change in the popover
bool SwatchPopover(const char* label, ImVec2 size, float value[3], const ColorFieldSpec& spec) {
    const float u = Unit();
    bool changed = g_lastCalledOff = false;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
    const ImGuiID popup = ImGui::GetID("##ColorField");
    if (ImGui::InvisibleButton("##Swatch", size, ImGuiButtonFlags_EnableNav) || std::exchange(g_openNextSwatch, false)) {
        g_field = FieldState{};
        g_field.id = popup;
        SplitInto(spec, value);
        ImGui::OpenPopup("##ColorField");
    }
    const bool hovered = ImGui::IsItemHovered();
    Tooltip("Pick a color");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = std::fmin(VioletTheme::kRadiusControl * u, size.y * 0.5f);
    // the fill one pixel inside the border: on the same rect its corners showed past the border's rounding
    dl->AddRectFilled(ImVec2(p.x + 1.0f, p.y + 1.0f), ImVec2(q.x - 1.0f, q.y - 1.0f), Shown(value), r - 1.0f);
    dl->AddRect(p, q, hovered ? U32(VioletTheme::kAccent) : EmptyEdge(), r, 0, 1.0f);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    if (ImGui::IsPopupOpen("##ColorField")) {
        // under the swatch, right edges lined up (left ones where that would leave the page, as for a swatch that opens its
        // row); above it when it would run past the page's bottom (the footer); inside
        // the menu window. Wide UI scales: at most the window's width.
        const ImGuiWindow* host = ImGui::GetCurrentWindow();
        while (host->ParentWindow && (host->ParentWindow->Flags & ImGuiWindowFlags_ChildWindow)) host = host->ParentWindow; // (out of an inset panel: the page)
        const ImRect root = host->RootWindow->Rect(), page = host->InnerClipRect;
        const float margin = kSpace2 * u, toCard = q.x - host->ContentRegionRect.Min.x; // (a card nearly as wide keeps it inside)
        const float pw = std::fmin(toCard >= 240.0f * u ? std::fmin(280.0f * u, toCard) : 280.0f * u, root.GetWidth() - 2.0f * margin);
        const float ph = g_field.id == popup && g_field.height > 0.0f ? g_field.height : 300.0f * u;
        const float below = q.y + kSpace1 * u, above = p.y - kSpace1 * u - ph;
        const bool fitsUnder = below + ph <= page.Max.y, fitsOver = above >= root.Min.y + margin;
        const bool up = g_field.id == popup && g_field.up ? fitsOver || !fitsUnder : fitsOver && !fitsUnder;
        if (g_field.id == popup && g_field.height > 0.0f) g_field.up = up;
        float y = up ? above : below;
        y = std::clamp(y, root.Min.y + margin, std::fmax(root.Min.y + margin, root.Max.y - margin - ph));
        const ImRect& cards = host->ContentRegionRect; // (inside the cards' column where it fits)
        const bool fits = cards.GetWidth() >= pw;
        const float left = fits ? cards.Min.x : root.Min.x + margin, right = fits ? cards.Max.x : root.Max.x - margin;
        const float x = std::clamp(q.x - pw < page.Min.x ? p.x : q.x - pw, left, std::fmax(left, right - pw));
        ImGui::SetNextWindowPos(ImVec2(x, y));
        ImGui::SetNextWindowSize(ImVec2(pw, 0.0f));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kSpace4 * u, kSpace4 * u));
    const bool open = ImGui::BeginPopup("##ColorField", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (open) {
        if (g_field.id != popup || !Same(g_field.last, value)) { // (Reset, Undo or a profile changed it under the popover)
            const bool same = g_field.id == popup, exact = same && g_field.exact, up = same && g_field.up;
            g_field = FieldState{};
            g_field.id = popup;
            g_field.exact = exact;
            g_field.up = up;
            SplitInto(spec, value);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        static FieldState s_field; // as it was at the press of a strip, with its color
        static float s_pressed[4] = {}; // (and its alpha)
        static bool s_told = false; // that drag's change is on the toast
        const FieldState field = g_field;
        const float before[4] = {value[0], value[1], value[2], spec.alpha ? *spec.alpha : 1.0f};
        g_stripDrag = Drag::None;
        const bool edited = FieldBody(label, value, spec);
        if (g_stripDrag == Drag::Began) s_field = field, std::copy(before, before + 4, s_pressed), s_told = false;
        if (g_stripDrag == Drag::CalledOff) {
            g_field = s_field;
            std::copy(s_pressed, s_pressed + 3, value);
            if (spec.alpha) *spec.alpha = s_pressed[3];
            changed = g_lastCalledOff = s_told;
            g_withdrawn |= s_told;
        } else if (edited) {
            changed = s_told = true;
            ReportLabel(label, "{} changed");
        }
        ImGui::PopStyleVar();
        g_field.height = ImGui::GetWindowHeight();
        ImGui::EndPopup();
    }
    return changed;
}
} // namespace

bool ColorField(const char* label, const char* description, float value[3], const ColorFieldSpec& spec) {
    const float u = Unit();
    if (spec.def) SetNextRowDefault(!Same(value, spec.def));
    const float swatchW = 44.0f * u;
    ImGui::PushID(label);
    if (!BeginControlRow(label, description, swatchW)) {
        ImGui::PopID();
        return false;
    }
    bool changed = false;
    if (g_ctrlReset && spec.def) {
        std::copy(spec.def, spec.def + 3, value);
        changed = true;
        ReportLabel(label, "{} reset");
    }
    if (SwatchPopover(label, ImVec2(swatchW, ImGui::GetFrameHeight()), value, spec)) changed = true;
    EndControlRow();
    ImGui::PopID();
    return changed;
}

bool ColorRow(const char* label, const char* description, float* rgba, int comps, const float* def) {
    const float u = Unit();
    comps = std::clamp(comps, 3, 4);
    if (def) {
        bool diff = false;
        for (int c = 0; c < comps; ++c) diff |= std::fabs(rgba[c] - def[c]) > 1e-4f;
        SetNextRowDefault(diff);
    }
    // the values measured at their widest, so the row keeps its width while the colour changes
    PushSized(nullptr, kSmallScale);
    const float textW = ImGui::CalcTextSize(comps > 3 ? "255, 255, 255, 255" : "255, 255, 255").x;
    ImGui::PopFont();
    const float swatchW = 44.0f * u, gap = kSpace2 * u;
    ImGui::PushID(label);
    if (!BeginControlRow(label, description, swatchW + gap + textW)) {
        ImGui::PopID();
        return false;
    }
    bool changed = false;
    if (g_ctrlReset && def) {
        for (int c = 0; c < comps; ++c) rgba[c] = def[c];
        changed = true;
        ReportLabel(label, "{} reset");
    }
    char values[48];
    if (comps > 3) std::snprintf(values, sizeof values, "%d, %d, %d, %d", ByteOf(rgba[0]), ByteOf(rgba[1]), ByteOf(rgba[2]), ByteOf(rgba[3]));
    else std::snprintf(values, sizeof values, "%d, %d, %d", ByteOf(rgba[0]), ByteOf(rgba[1]), ByteOf(rgba[2]));
    const float fh = ImGui::GetFrameHeight();
    // the swatch where every colour row has it, at the right edge (under the text: at the words), its values on the inner side
    const ImVec2 p = ImGui::GetCursorScreenPos(), swatch(g_ctrlStacked ? p.x : p.x + textW + gap, p.y);
    PushSized(nullptr, kSmallScale);
    ImGui::GetWindowDrawList()->AddText(ImVec2(g_ctrlStacked ? swatch.x + swatchW + gap : swatch.x - gap - ImGui::CalcTextSize(values).x, p.y + (fh - ImGui::GetFontSize()) * 0.5f),
                                        U32(VioletTheme::kTextMuted), values);
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(swatch);
    ColorFieldSpec spec;
    spec.kind = ColorKind::Plain;
    spec.maxValue = 1.0f;
    spec.alpha = comps > 3 ? rgba + 3 : nullptr;
    if (SwatchPopover(label, ImVec2(swatchW, fh), rgba, spec)) changed = true;
    EndControlRow();
    ImGui::PopID();
    return changed;
}

bool ColorBar(const char* label, ImVec2 size, float value[3], const ColorFieldSpec& spec) {
    ImGui::PushID(label);
    const bool changed = SwatchPopover(label, size, value, spec);
    ImGui::PopID();
    return changed;
}

void LastControlRow(float* topScreenY, bool* stacked) {
    if (topScreenY) *topScreenY = g_ctrlTopScreen;
    if (stacked) *stacked = g_ctrlStacked;
}

void EndControlRow() {
    g_inControlRow = false;
    RowFinish(g_ctrlStartX, g_ctrlBottom);
}

namespace {
constexpr float kChipPadX = 6.0f; // units
}

// A chip's text is at most this many em wide (far above any English chip); a longer translation is cut with "…"
// so a badge cannot push a row's label or a card's title into a sliver
constexpr float kChipMaxEm = 16.0f;

ImVec2 ChipSize(const char* text) {
    const float u = Unit();
    PushSized(nullptr, kSmallScale);
    ImVec2 ts = ImGui::CalcTextSize(T(text));
    ts.x = std::fmin(ts.x, kChipMaxEm * ImGui::GetFontSize());
    const float h = ImGui::GetFontSize() + 4.0f * u;
    ImGui::PopFont();
    return ImVec2(ts.x + 2.0f * kChipPadX * u, h);
}

namespace {
void ChipImpl(const char* text, unsigned rgb) {
    const float u = Unit();
    const ImVec2 size = ChipSize(text);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), U32(rgb, 0.14f), size.y * 0.5f);
    PushSized(nullptr, kSmallScale);
    if (DrawFitted(dl, ImVec2(p.x + kChipPadX * u, p.y + (size.y - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(VioletTheme::g_light ? Mix(Col(rgb), Col(VioletTheme::kText), 0.25f) : Col(rgb)), T(text), size.x - 2.0f * kChipPadX * u)) {
        ImGui::PopFont();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(T(text));
        return;
    }
    ImGui::PopFont();
}
} // namespace

void Chip(const char* text, unsigned rgb) {
    if (Hidden()) return;
    ChipImpl(text, rgb);
}

// ---- Overview status halves ----
namespace {
constexpr float kStatusHeaderGap = kSpace2, kStatusValueGap = kSpace2, kStatusBand = 4.0f, kStatusBandGap = kSpace2;
} // namespace

void StatusHeader(const char* label, const char* right, unsigned rightRgb, bool dot) {
    if (Hidden()) return;
    const float u = Unit(), y = ImGui::GetCursorPosY();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float rightEdge = start.x + ImGui::GetContentRegionAvail().x; // the column's right edge (a table cell or the card)
    PushSized(nullptr, kSmallScale);
    const float h = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(start, U32(VioletTheme::kTextMuted), T(label));
    if (right && *right) {
        const char* text = T(right);
        const float dotW = dot ? 12.0f * u : 0.0f; // a 6-unit dot and a 6-unit gap
        const float x = rightEdge - ImGui::CalcTextSize(text).x - dotW;
        if (dot) dl->AddCircleFilled(ImVec2(x + 3.0f * u, start.y + h * 0.5f), 3.0f * u, U32(rightRgb));
        dl->AddText(ImVec2(x + dotW, start.y), U32(rightRgb), text);
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, h));
    ImGui::SetCursorPosY(y + h + kStatusHeaderGap * u);
}

float StatusValue(const char* value, const char* unit, ImVec2* lineMin) {
    if (Hidden()) return 0.0f;
    const float u = Unit(), y = ImGui::GetCursorPosY();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize() * kDisplayScale);
    const float bigH = ImGui::GetTextLineHeight();
    const float valueW = ImGui::CalcTextSize(value).x;
    ImGui::GetWindowDrawList()->AddText(p, U32(VioletTheme::kText), value);
    ImGui::PopFont();
    if (unit && *unit) { // on the value's baseline (both fonts put the baseline at ~80% of the line)
        PushSized(nullptr, kSmallScale);
        const float smallH = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + valueW + 6.0f * u, p.y + bigH * 0.8f - smallH * 0.8f), U32(VioletTheme::kTextMuted), T(unit));
        ImGui::PopFont();
    }
    if (lineMin) *lineMin = p;
    ImGui::Dummy(ImVec2(valueW, bigH));
    ImGui::SetCursorPosY(y + bigH + kStatusValueGap * u);
    return bigH;
}

ImVec2 StatusBand() {
    const float u = Unit(), y = ImGui::GetCursorPosY();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (Hidden()) return p;
    ImGui::Dummy(ImVec2(0.0f, kStatusBand * u));
    ImGui::SetCursorPosY(y + (kStatusBand + kStatusBandGap) * u);
    return p;
}

float StatusBandHeight() { return kStatusBand * Unit(); }

void StatusFooter(const std::string& text) {
    if (Hidden()) return;
    PushSized(nullptr, kSmallScale);
    const float h = ImGui::GetTextLineHeight(), w = ImGui::GetContentRegionAvail().x;
    const ImVec2 q = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, h));
    const bool cut = DrawFitted(ImGui::GetWindowDrawList(), q, U32(VioletTheme::kTextMuted), text, w);
    ImGui::PopFont();
    if (cut) FullTextTooltipAt(q, w, text);
}

void StatColumns(const char* const* labels, const char* const* values, const unsigned* colours, int count) {
    if (Hidden() || count <= 0) return;
    const float w = ImGui::GetContentRegionAvail().x / static_cast<float>(count);
    const float x0 = ImGui::GetCursorPosX(), y = ImGui::GetCursorPosY();
    float bottom = y;
    for (int i = 0; i < count; i++) {
        ImGui::SetCursorPos(ImVec2(x0 + w * static_cast<float>(i), y));
        ImGui::BeginGroup();
        PushSized(nullptr, kSmallScale);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
        ImGui::TextUnformatted(I18n::Tr(labels[i]));
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, Col(colours ? colours[i] : VioletTheme::kText));
        ImGui::TextUnformatted(values[i]);
        ImGui::PopStyleColor();
        ImGui::EndGroup();
        bottom = std::max(bottom, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY());
    }
    ImGui::SetCursorPos(ImVec2(x0, bottom));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

std::string CostChipText(float ms) {
    if (!(ms >= 0.0f)) return {};
    char number[24];
    std::snprintf(number, sizeof number, ms < 0.1f ? "~%.2f" : "~%.1f", ms);
    LocaleDecimal(number);
    return I18n::Trf("{} ms", number);
}

ImVec2 PillSize(const char* text, bool withIcon) {
    const float u = Unit();
    PushSized(nullptr, kSmallScale);
    float w = std::fmin(ImGui::CalcTextSize(T(text)).x, kChipMaxEm * ImGui::GetFontSize()); // same cap as chips
    if (withIcon) w += kIconSmall * u + kSpace1 * u;
    const float h = ImGui::GetFontSize() + 6.0f * u;
    ImGui::PopFont();
    return ImVec2(w + 2.0f * kSpace2 * u, h);
}

void Pill(const char* text, bool highlighted, IconId icon) {
    if (Hidden()) return;
    const float u = Unit();
    const bool withIcon = icon != IconId::None;
    const ImVec2 size = PillSize(text, withIcon);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), highlighted ? U32(VioletTheme::kAccentSoft) : U32(VioletTheme::kSelectedBg), size.y * 0.5f);
    const ImU32 textCol = highlighted ? U32(VioletTheme::kAccentText) : U32(VioletTheme::kTextMuted);
    PushSized(nullptr, kSmallScale);
    const float y = p.y + (size.y - ImGui::GetFontSize()) * 0.5f;
    float x = p.x + kSpace2 * u;
    if (withIcon) {
        const float s = kIconSmall * u;
        DrawIcon(dl, icon, ImVec2(x, p.y + (size.y - s) * 0.5f), s, textCol);
        x += s + kSpace1 * u;
    }
    const bool fitted = DrawFitted(dl, ImVec2(x, y), textCol, T(text), p.x + size.x - kSpace2 * u - x);
    ImGui::PopFont();
    if (fitted && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(T(text));
}

bool IconButton(const char* id, IconId icon, const char* tooltip, bool active, float sizeUnits) {
    if (Hidden()) return false;
    return IconButtonImpl(id, icon, tooltip, active, sizeUnits);
}

namespace {
// A question in a row's place (ConfirmRow) that the keyboard asked for: the button that asked, and the question's own two.
// Its Cancel takes the focus, and the button that asked gets it back when it is drawn again
struct Question { ImGuiID asker = 0, cancel = 0, act = 0; int frame = -10; } g_question; // (frame: it was last drawn)
// The keyboard goes to the item just drawn, its ring shown
void FocusLastItem() {
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    GImGui->NavCursorVisible = GImGui->NavIdIsAlive = true;
}
void FocusBackToAsker() {
    if (!g_question.asker || ImGui::GetItemID() != g_question.asker || g_question.frame == ImGui::GetFrameCount()) return; // (its action may have the asker's name)
    const ImGuiID now = GImGui->NavId; // (0: Esc let go of it)
    if (GImGui->NavCursorVisible && ImGui::GetFrameCount() - g_question.frame <= 1 && (!now || now == g_question.cancel || now == g_question.act)) FocusLastItem();
    g_question = {};
}

bool IconButtonImpl(const char* id, IconId icon, const char* tooltip, bool active, float sizeUnits) {
    const float u = Unit();
    const float s = Px(sizeUnits), hit = std::fmax(s, kLeastTarget * u), off = (hit - s) * 0.5f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x - off, p.y - off));
    // The small in-row Reset buttons (under 20 units) appear on hover only: kept out of keyboard navigation
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(hit, hit), sizeUnits >= 20.0f ? ImGuiButtonFlags_EnableNav : ImGuiButtonFlags_None);
    FocusBackToAsker();
    const bool hovered = ImGui::IsItemHovered() || MenuOpenFromLastItem(), held = ImGui::IsItemActive(); // (lit while its menu is open)
    Tooltip(tooltip);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float over = Fade(ImGui::GetItemID(), hovered || held, VioletTheme::kMotionFast);
    if (active && sizeUnits >= 32.0f) { // (one chosen out of a grid)
        const float r = VioletTheme::kRadiusControl * u;
        dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), U32(VioletTheme::kAccentSoft), r);
        dl->AddRect(p, ImVec2(p.x + s, p.y + s), U32(VioletTheme::kAccent), r, 0, 1.5f * u);
    } else if (over > 0.0f) dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), U32(held ? VioletTheme::kInputBorder : VioletTheme::kSelectedBg, over), (sizeUnits < kLeastTarget ? VioletTheme::kRadiusTag : VioletTheme::kRadiusControl) * u);
    const bool disabled = (ImGui::GetCurrentContext()->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
    const ImU32 col = disabled ? U32(VioletTheme::kTextMuted) : active ? U32(VioletTheme::kAccentText) : ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over));
    const float is = (sizeUnits > kInField ? kIconMedium : sizeUnits == kInField ? VioletTheme::kControlIcon : kIconSmall) * u;
    DrawIcon(dl, icon, ImVec2(p.x + (s - is) * 0.5f, p.y + (s - is) * 0.5f), is, col);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}
} // namespace

ControlSizeScope::ControlSizeScope(ControlSize size) {
    const float height = Px(size == ControlSize::Primary ? VioletTheme::kControlPrimary : VioletTheme::kControlCompact);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2((size == ControlSize::Primary ? VioletTheme::kPrimaryPadding : VioletTheme::kControlPadding) * Unit(), std::fmax(0.0f, (height - ImGui::GetFontSize()) * 0.5f)));
}

ControlSizeScope::~ControlSizeScope() { ImGui::PopStyleVar(); }

// The edge of an empty box or ring, all that marks it: 3:1 against its card

// The launcher's checkbox: a rounded square, the accent filled with a tick while on, a quiet
// outline while off; the label after it, the whole line the click target
void DrawCheckBox(ImDrawList* dl, ImVec2 a, float box, bool on, bool hovered) {
    const float u = Unit(), r = VioletTheme::kRadiusTag * u;
    const ImVec2 b(a.x + box, a.y + box);
    if (on) {
        dl->AddRectFilled(a, b, U32(hovered ? VioletTheme::kAccentText : VioletTheme::kAccent), r);
        const ImVec2 pts[3] = {ImVec2(a.x + box * 0.27f, a.y + box * 0.52f), ImVec2(a.x + box * 0.43f, a.y + box * 0.68f), ImVec2(a.x + box * 0.74f, a.y + box * 0.34f)};
        dl->AddPolyline(pts, 3, U32(VioletTheme::kOnAccent), ImDrawFlags_None, 2.0f * u);
    } else {
        dl->AddRectFilled(a, b, U32(hovered ? VioletTheme::kSelectedBg : VioletTheme::kFieldBg), r);
        dl->AddRect(a, b, hovered ? U32(VioletTheme::kTextSoft) : EmptyEdge(), r, 0, 1.0f * u);
    }
}

bool Checkbox(const char* label, bool* value) {
    const float u = Unit(), box = VioletTheme::kCheckboxSize * u, gap = kSpace2 * u;
    const char* end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    const float h = std::fmax(box, ImGui::GetTextLineHeight());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##Check", ImVec2(box + (ts.x > 0.0f ? gap + ts.x : 0.0f), h), ImGuiButtonFlags_EnableNav);
    ImGui::PopID();
    if (clicked) *value = !*value;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a(p.x, p.y + (h - box) * 0.5f), b(a.x + box, a.y + box);
    DrawCheckBox(dl, a, box, *value, hovered);
    if (ts.x > 0.0f) dl->AddText(ImVec2(b.x + gap, LabelTextY(std::string_view(label, end - label), p.y + h * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), label, end);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

bool DiagnosticIntRow(const char* label, int* value, int min, int max, const char* description, ImGuiSliderFlags flags) {
    const float width = 180.0f * Unit();
    if (!BeginControlRow(label, description, width)) return false;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(width);
    static int s_pressed = 0; // the value of the press
    const int before = *value;
    EndCalledOffDrag(ImGui::GetID("##Value"));
    bool changed = ImGui::SliderInt("##Value", value, min, max, "%d", flags);
    if (const Drag drag = FollowDrag(); drag == Drag::Began) s_pressed = before;
    else if (drag == Drag::CalledOff) *value = s_pressed, changed = true;
    ImGui::PopID();
    EndControlRow();
    return changed;
}

bool DragNumber(const char* id, float* v, float speed, float min, float max, const char* format, ImGuiSliderFlags flags) {
    static float s_pressed = 0.0f; // the value of the press, and whether the drag changed it
    static bool s_moved = false;
    const float before = *v;
    EndCalledOffDrag(ImGui::GetID(id));
    bool changed = ImGui::DragFloat(id, v, speed, min, max, format, flags);
    const Drag drag = FollowDrag();
    if (drag == Drag::Began) s_pressed = before, s_moved = false;
    g_lastCalledOff = drag == Drag::CalledOff;
    if (g_lastCalledOff) *v = s_pressed, changed = s_moved;
    else s_moved |= changed;
    return changed;
}

float ButtonWidth(const char* label, bool withIcon, float minWidth) {
    const float u = Unit();
    const std::string_view shown = I18n::TrLabel(label);
    float w = 2.0f * ImGui::GetStyle().FramePadding.x + ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x;
    if (withIcon && shown.empty()) return std::fmax(ImGui::GetFrameHeight(), minWidth); // (an icon alone: a square)
    if (withIcon) w += (VioletTheme::kControlIcon + VioletTheme::kControlIconGap) * u;
    return std::ceil(std::fmax(w, minWidth));
}

namespace {
bool DrawButton(const char* label, IconId icon, const char* tooltip, ButtonKind kind, float minWidth) {
    if (Hidden()) return false;
    PadAfterRow();
    const float u = Unit();
    const bool withIcon = icon != IconId::None;
    std::string_view shown = I18n::TrLabel(label);
    const float is = VioletTheme::kControlIcon * u, gap = VioletTheme::kControlIconGap * u;
    const float padX = ImGui::GetStyle().FramePadding.x;
    // A button never runs past the edge of its window: a translation wider than the free space is cut with "…"
    // (callers lay buttons out with ButtonWidth, so this only happens when even the stacked control row is too narrow)
    const float limit = FitLimit();
    const float natural = ButtonWidth(label, withIcon, minWidth);
    const float minimum = 2.0f * padX + (withIcon ? is + gap : 0.0f) + ImGui::GetFontSize() * 2.0f;
    const ImVec2 size(natural > limit && limit >= minimum ? limit : natural, ImGui::GetFrameHeight());
    std::string cut;
    const bool fitted = size.x < natural && FitText(shown, size.x - 2.0f * padX - (withIcon ? is + gap : 0.0f), cut);
    const std::string_view full = shown;
    if (fitted) shown = cut;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##Button", size, ImGuiButtonFlags_EnableNav);
    ImGui::PopID();
    FocusBackToAsker();
    const bool hovered = ImGui::IsItemHovered() || MenuOpenFromLastItem(), held = ImGui::IsItemActive();
    const float over = Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
    if (fitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(full);
    Tooltip(tooltip);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    const float r = ImGui::GetStyle().FrameRounding;
    ImU32 textCol, iconCol;
    if (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) { // (cannot be pressed: no surface, whatever its kind)
        dl->AddRect(p, q, U32(VioletTheme::kInputBorder), r, 0, 1.0f);
        textCol = iconCol = U32(VioletTheme::kTextMuted);
    } else if (kind == ButtonKind::Danger) {
        // (solid, as the primary it stands in for; its words in whichever ink reads better on this theme's red)
        const bool darkInk = Luminance(VioletTheme::kError) > 0.18f;
        dl->AddRectFilled(p, q, ImGui::GetColorU32(Mix(Col(VioletTheme::kError), darkInk ? ImVec4(1, 1, 1, 1) : ImVec4(0, 0, 0, 1), held ? 0.24f : 0.12f * over)), r);
        textCol = iconCol = ImGui::GetColorU32(darkInk ? IM_COL32(20, 8, 8, 255) : IM_COL32_WHITE);
    } else if (kind == ButtonKind::Primary) {
        // the theme's gradient, left to right (the rounded rectangle's vertices shaded, so the corners stay round); a step
        // further under the pointer, more while held
        // (away from its words: white ink keeps its contrast on a darker gradient, dark ink on a lighter one)
        // (as pale as the light ground around it: an edge; pale and without a color of its own, graphite's, it reads as one
        // more quiet button: the accent then)
        const float ground = Luminance(VioletTheme::kCardBg) + 0.05f;
        const auto pale = [&](unsigned rgb) { return ground < 1.6f * (Luminance(rgb) + 0.05f); };
        const auto grey = [](unsigned rgb) { const ImVec4 c = Col(rgb); return std::max({c.x, c.y, c.z}) - std::min({c.x, c.y, c.z}) < 0.06f; };
        const bool faint = VioletTheme::g_light && (pale(VioletTheme::kGradientFrom) || pale(VioletTheme::kGradientTo));
        const bool plain = faint && grey(VioletTheme::kGradientFrom) && grey(VioletTheme::kGradientTo);
        const unsigned from = plain ? VioletTheme::kAccent : VioletTheme::kGradientFrom, to = plain ? VioletTheme::kAccentText : VioletTheme::kGradientTo;
        const unsigned ink = plain ? VioletTheme::kOnAccent : VioletTheme::kOnGradient;
        const bool lightInk = Luminance(ink) > 0.5f;
        const float k = lightInk ? (held ? -0.18f : -0.08f * over) : held ? -0.14f : VioletTheme::g_light ? -0.06f * over : 0.12f * over;
        const auto shade = [&](unsigned rgb) { return ImGui::GetColorU32(k >= 0.0f ? Mix(Col(rgb), ImVec4(1, 1, 1, 1), k) : Mix(Col(rgb), ImVec4(0, 0, 0, 1), -k)); };
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(p, q, ImGui::GetColorU32(IM_COL32_WHITE), r); // (white times the style's alpha: the shade keeps that alpha)
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, p, ImVec2(q.x, p.y), shade(from), shade(to));
        if (faint && !plain) dl->AddRect(p, q, U32(VioletTheme::kInputBorderHover), r, 0, 1.0f);
        textCol = iconCol = U32(ink);
    } else {
        const bool accent = kind == ButtonKind::Accent;
        const unsigned fill = RestFill(); // (one step above its surface, and one more under the pointer)
        const ImVec4 rest = Col(accent ? VioletTheme::kAccentSoft : fill), lit = accent ? Mix(rest, Col(VioletTheme::kAccent), 0.14f) : Col(fill == VioletTheme::kFieldBg ? VioletTheme::kSelectedBg : VioletTheme::kInputBorder);
        dl->AddRectFilled(p, q, ImGui::GetColorU32(held && !accent ? Col(VioletTheme::kAccentSoft) : Mix(rest, lit, over)), r);
        dl->AddRect(p, q, ImGui::GetColorU32(accent ? Col(VioletTheme::kAccentLine, 0.5f + 0.5f * over) : held ? Col(VioletTheme::kAccentLine) : Mix(Col(VioletTheme::kInputBorder), Col(VioletTheme::kInputBorderHover), over)), r, 0, 1.0f);
        textCol = U32(accent ? VioletTheme::kAccentText : VioletTheme::kText);
        iconCol = accent ? textCol : ImGui::GetColorU32(Mix(Col(VioletTheme::kTextSoft), Col(VioletTheme::kText), over));
    }
    const ImVec2 ts = ImGui::CalcTextSize(shown.data(), shown.data() + shown.size());
    const float iconGap = shown.empty() ? 0.0f : gap; // (an icon-only button: the icon in the middle)
    const float contentW = ts.x + (withIcon ? is + iconGap : 0.0f);
    float x = p.x + (size.x - contentW) * 0.5f;
    const float cy = p.y + size.y * 0.5f;
    if (withIcon) {
        DrawIcon(dl, icon, ImVec2(x, cy - is * 0.5f), is, iconCol);
        x += is + iconGap;
    }
    dl->AddText(ImVec2(std::round(x), LabelTextY(shown, cy)), textCol, shown.data(), shown.data() + shown.size());
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}
} // namespace

namespace {
float g_actionMenuMost = 4096.0f; // the open action menu's widest (BeginActionMenu): longer items wrap
ImRect g_menuAnchor;              // the button that opened the next action menu (OpenActionMenu, a header square)
int g_menuAnchorFrame = -100;
int g_menuAnchorKept = -1;        // the frame a tile set the anchor itself (ChoiceTile)
ImGuiID g_anchoredMenu = 0;       // the open menu hangs from g_menuAnchor
bool g_anchoredBelow = true;
LayoutProbe g_probe;
ProbeRect ToProbe(const ImRect& r) { return {r.Min, r.Max}; }
// The last item opened the action menu that is open now (it stays lit while it is)
bool MenuOpenFromLastItem() {
    const ImRect& r = ImGui::GetCurrentContext()->LastItemData.Rect;
    if (!g_anchoredMenu || r.Min.x != g_menuAnchor.Min.x || r.Min.y != g_menuAnchor.Min.y || r.Max.x != g_menuAnchor.Max.x || r.Max.y != g_menuAnchor.Max.y) return false;
    for (const ImGuiPopupData& d : ImGui::GetCurrentContext()->OpenPopupStack)
        if (d.PopupId == g_anchoredMenu) return true;
    return false;
}
bool MenuOpenFrom(ImVec2 at) { // the button at `at` opened the menu that is open now
    if (!g_anchoredMenu || at.x != g_menuAnchor.Min.x || at.y != g_menuAnchor.Min.y) return false;
    for (const ImGuiPopupData& d : ImGui::GetCurrentContext()->OpenPopupStack)
        if (d.PopupId == g_anchoredMenu) return true;
    return false;
}
void NoteMenuAnchor() {
    g_menuAnchor = ImGui::GetCurrentContext()->LastItemData.Rect;
    g_menuAnchorFrame = ImGui::GetFrameCount();
}
} // namespace

LayoutProbe& Probe() { return g_probe; }

namespace {
// A row of a popup (a menu's action, a dropdown's choice, a picker's file): its button and its light, a rounded fill under
// the pointer; the caller draws its icon and words. The rows follow each other without a gap
bool PopupRow(const char* id, ImVec2 size, bool selected = false) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    for (const ImGuiCol c : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive, ImGuiCol_NavCursor}) ImGui::PushStyleColor(c, 0);
    const bool clicked = ImGui::Selectable(id, false, ImGuiSelectableFlags_NoPadWithHalfSpacing, size);
    ImGui::PopStyleColor(4);
    Tooltip(nullptr);
    const float over = Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast);
    const float r = VioletTheme::kRadiusControl * Unit();
    if (over > 0.0f || selected || ImGui::IsItemActive())
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::IsItemActive() ? U32(VioletTheme::kInputBorder) : U32(VioletTheme::kSelectedBg, selected ? 1.0f : over), r);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + size.y));
    return clicked;
}

// How far a popup row's icon or words stand from its light's edge. A dropdown's: as far as its closed field's from the field
ImGuiID g_dropdownList = 0;
float g_dropdownInset = 0.0f;
float PopupInset() { return g_dropdownList && ImGui::GetCurrentWindow()->ID == g_dropdownList ? g_dropdownInset : Px(kSpace3); }

// The quiet line over a popup's rows (a menu's name, a group's), level with their icons or words (text: as it is shown)
void ListCaption(const char* text) {
    const float inset = PopupInset(), width = ImGui::GetContentRegionAvail().x, wrap = std::max(1.0f, width - 2.0f * inset);
    PushSized(nullptr, kSmallScale);
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, wrap);
    const float height = std::max(Px(VioletTheme::kControlCompact), std::round(ts.y + 2.0f * kSpace2 * Unit()));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(std::fmin(width, ts.x + 2.0f * inset), height));
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + inset, std::round(p.y + (height - ts.y) * 0.5f)), U32(VioletTheme::kTextMuted), text, nullptr, wrap);
    ImGui::PopFont();
}
} // namespace

void OpenActionMenu(const char* id) {
    if (g_menuAnchorKept != ImGui::GetFrameCount()) NoteMenuAnchor(); // (a tile named its own: its "…" button, or the pointer)
    ImGui::OpenPopup(id);
}

bool BeginActionMenu(const char* id, const char* title, float minimumWidth) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const float u = Unit();
    const ImGuiID pid = ImGui::GetID(id);
    const ImGuiWindow* root = ImGui::FindWindowByName("###ApexWindow"); // (the menu window, also from inside a list's popup)
    if (!root || !root->WasActive) root = ImGui::GetCurrentWindow()->RootWindow;
    const float most = root ? std::max(minimumWidth * u, root->Size.x - 2 * kSpace4 * u) : 4096.0f;
    g_actionMenuMost = most;
    if (root && ImGui::IsPopupOpen(pid, ImGuiPopupFlags_None)) {
        // inside the menu window, kSpace2 from its edges
        const ImVec2 lo(root->Pos.x + kSpace2 * u, root->Pos.y + kSpace2 * u), hi(root->Pos.x + root->Size.x - kSpace2 * u, root->Pos.y + root->Size.y - kSpace2 * u);
        const ImVec2 c(root->Pos.x + root->Size.x * .5f, root->Pos.y + root->Size.y * .75f); // (in the lowest quarter it opens upwards)
        char name[20];
        ImFormatString(name, IM_COUNTOF(name), "##Popup_%08x", pid);
        const ImGuiWindow* w = ImGui::FindWindowByName(name);
        if (!w || !w->WasActive) { // opening: by the button that opened it, else where it was opened (the click, the focused item)
            g_anchoredMenu = g.FrameCount - g_menuAnchorFrame <= 2 ? pid : 0; // (a menu may open the frame after the click)
            ImVec2 at, pivot;
            if (g_anchoredMenu) {
                const ImRect& a = g_menuAnchor;
                const bool right = a.GetCenter().x > root->Pos.x + root->Size.x * .5f;
                g_anchoredBelow = a.GetCenter().y < c.y;
                at = ImVec2(right ? a.Max.x : a.Min.x, g_anchoredBelow ? a.Max.y + kSpace1 * u : a.Min.y - kSpace1 * u);
                pivot = ImVec2(right ? 1.0f : 0.0f, g_anchoredBelow ? 0.0f : 1.0f);
            } else
                for (const ImGuiPopupData& d : g.OpenPopupStack)
                    if (d.PopupId == pid) at = d.OpenPopupPos, pivot = ImVec2(at.x > root->Pos.x + root->Size.x * .5f ? 1.0f : 0.0f, at.y > c.y ? 1.0f : 0.0f);
            ImGui::SetNextWindowPos(ImVec2(std::clamp(at.x, lo.x, hi.x), std::clamp(at.y, lo.y, hi.y)), ImGuiCond_Always, pivot);
        } else { // its size known (from the first, hidden frame): placed again by its button (no room under it: above it); never
                 // out of the window
            ImVec2 pos = w->Pos;
            if (g_anchoredMenu == pid) {
                const ImRect& a = g_menuAnchor;
                const bool right = a.GetCenter().x > root->Pos.x + root->Size.x * .5f;
                const float under = a.Max.y + kSpace1 * u, over = a.Min.y - kSpace1 * u - w->Size.y;
                pos.x = right ? a.Max.x - w->Size.x : a.Min.x;
                pos.y = (g_anchoredBelow && (under + w->Size.y <= hi.y || over < lo.y)) || (!g_anchoredBelow && over < lo.y && under + w->Size.y <= hi.y) ? under : over;
            }
            pos.x = std::clamp(pos.x, lo.x, std::max(lo.x, hi.x - w->Size.x));
            pos.y = std::clamp(pos.y, lo.y, std::max(lo.y, hi.y - w->Size.y));
            if (pos.x != w->Pos.x || pos.y != w->Pos.y) ImGui::SetNextWindowPos(pos);
        }
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(Px(minimumWidth), 0), ImVec2(most, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(kSpace2), Px(kSpace2)));
    const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse); // (sized to its items: it never scrolls)
    ImGui::PopStyleVar();
    if (open) {
        const ImGuiWindow* w = ImGui::GetCurrentWindow();
        g_probe.menu = {w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y)};
        g_probe.anchor = g_anchoredMenu == pid ? ToProbe(g_menuAnchor) : ProbeRect{};
        g_probe.items = 0;
        // Keep spacing scoped to the popup body, rather than restoring the
        // page's row spacing immediately after BeginPopup.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ListCaption(title);
        MenuSeparator();
    }
    return open;
}

bool ActionMenuItem(const char* label, IconId icon, bool enabled, std::string_view why) {
    if (!enabled) why = {};
    enabled = enabled && why.empty();
    const auto shown = I18n::TrLabel(label);
    const float u = Unit(), is = VioletTheme::kControlIcon * u, inset = Px(kSpace3), left = inset + is + Px(kSpace2);
    // (a label longer than the menu can grow wraps under itself; the icon stays on its first line's centre)
    const float textMax = std::max(kSpace4 * u, g_actionMenuMost - 2 * kSpace2 * u - left - inset);
    const ImVec2 ts = ImGui::CalcTextSize(shown.data(), shown.data() + shown.size(), false, textMax);
    const float lineH = ImGui::GetTextLineHeight();
    const float width = std::max(ImGui::GetContentRegionAvail().x, std::ceil(std::min(ts.x, textMax) + left + inset));
    const float height = std::max(Px(kMenuRow), std::round(ts.y + 2.0f * kSpace2 * u));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(label);
    BeginGreyed(!enabled, why);
    const bool clicked = PopupRow("##Action", ImVec2(width, height));
    const ImRect row = ImGui::GetCurrentContext()->LastItemData.Rect;
    const float cy = (row.Min.y + row.Max.y) * 0.5f;
    auto* draw = ImGui::GetWindowDrawList();
    const bool wrapped = ts.y > lineH * 1.5f;
    const float firstY = wrapped ? std::round(cy - ts.y * .5f) : 0.0f;
    const ImVec2 iconAt(p.x + inset, wrapped ? firstY + (lineH - is) * .5f : cy - is * .5f);
    DrawIcon(draw, icon, iconAt, is, U32(enabled ? VioletTheme::kTextSoft : VioletTheme::kTextMuted));
    const float ty = wrapped ? firstY : LabelTextY(shown, cy);
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + left, ty), U32(enabled ? VioletTheme::kText : VioletTheme::kTextMuted), shown.data(), shown.data() + shown.size(), textMax);
    if (g_probe.items < static_cast<int>(IM_COUNTOF(g_probe.item))) {
        const int k = g_probe.items++;
        g_probe.item[k] = ToProbe(row);
        g_probe.icon[k] = {iconAt, ImVec2(iconAt.x + is, iconAt.y + is)};
        g_probe.text[k] = {ImVec2(p.x + left, ty), ImVec2(p.x + left + std::min(ts.x, textMax), ty + lineH)};
    }
    EndGreyed();
    ImGui::PopID();
    return clicked;
}

void OpenNextColorBar() { g_openNextSwatch = true; }

void MenuSeparator() {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float gap = Px(kSpace1), width = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2(1.0f, 2.0f * gap + 1.0f));
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + gap), ImVec2(p.x + width, p.y + gap + 1.0f), U32(VioletTheme::kInputBorder));
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 2.0f * gap + 1.0f));
}

void EndActionMenu() {ImGui::PopStyleVar();ImGui::EndPopup();}

bool IconTextButton(const char* label, IconId icon, const char* tooltip, ButtonKind kind) { return DrawButton(label, icon, tooltip, kind, 0.0f); }

bool TextButton(const char* label, const char* tooltip, ButtonKind kind, float minWidth) { return DrawButton(label, IconId::None, tooltip, kind, minWidth); }

std::string FitNameEnd(std::string_view text, float width) {
    std::string cut;
    if (!FitText(text, width, cut)) return std::string(text);
    const bool bracket = text.back() == ')';
    const size_t digits = text.size() - (bracket ? 1 : 0);
    size_t at = digits;
    while (at > 0 && text[at - 1] >= '0' && text[at - 1] <= '9') --at;
    if (at == digits || (bracket && (at == 0 || text[--at] != '(')) || at < 2 || text[at - 1] != ' ') return cut;
    const std::string_view end = text.substr(at - 1); // (" 7", " (7)")
    const float room = width - ImGui::CalcTextSize(end.data(), end.data() + end.size()).x;
    std::string head; // (at least a letter or two of the name's own, else its beginning says more)
    return room > 3.0f * ImGui::GetFontSize() && FitText(text.substr(0, at - 1), room, head) ? head + std::string(end) : cut;
}

ImVec2 BadgeChip(ImDrawList* dl, ImVec2 c, const char* badge) {
    const float u = Unit();
    const ImVec2 cs = ChipSize(badge);
    dl->AddRectFilled(c, ImVec2(c.x + cs.x, c.y + cs.y), U32(VioletTheme::kAccentText, 0.14f), cs.y * 0.5f);
    PushSized(nullptr, kSmallScale);
    DrawFitted(dl, ImVec2(c.x + kChipPadX * u, c.y + (cs.y - ImGui::GetFontSize()) * 0.5f), U32(VioletTheme::kAccentText), T(badge), cs.x - 2.0f * kChipPadX * u);
    ImGui::PopFont();
    return cs;
}

// A place of the rail: the icon over its short name (the name is the tooltip when the rail is too low or narrow for it).
// The chosen one's fill is the rail's own (it slides between places), so only the hover is drawn here
bool RailItem(const char* id, IconId icon, const char* label, bool selected, bool withLabel, bool dot, ImVec2 size) {
    const float u = Unit();
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
    const bool clicked = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    const bool hovered = ImGui::IsItemHovered();
    const float over = Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast), on = Fade(ImGui::GetItemID() + 1, selected, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool held = ImGui::IsItemActive();
    if ((over > 0.0f || held) && !selected) dl->AddRectFilled(p, q, NavFill(over, held), VioletTheme::kRadiusTile * u);
    const float is = kIconRail * u, fs = ImGui::GetFontSize() * kMicroScale, gap = kSpace1 * u;
    std::string_view shown = I18n::TrLabel(label);
    std::string cut;
    bool fitted = false;
    if (withLabel) {
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * kMicroScale);
        fitted = FitText(shown, size.x - kSpace1 * u, cut);
        ImGui::PopFont();
        if (fitted) shown = cut;
    }
    const float top = withLabel ? p.y + (size.y - is - gap - fs) * 0.5f : p.y + (size.y - is) * 0.5f;
    const ImVec4 rest = Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over);
    DrawIcon(dl, icon, ImVec2(p.x + (size.x - is) * 0.5f, top), is, ImGui::GetColorU32(Mix(rest, Col(VioletTheme::kAccentText), on)));
    if (dot) { // (a ring of what is under it, so it reads on the icon's corner)
        const ImVec2 c(p.x + (size.x + is) * 0.5f + 2.0f * u, top + 1.0f * u);
        const ImVec4 under = Mix(Mix(Col(VioletTheme::kSidebarBg), Col(VioletTheme::kSelectedBg), held ? 1.0f : 0.5f * over), Col(VioletTheme::kSelectedBg), on);
        dl->AddCircleFilled(c, 6.0f * u, ImGui::GetColorU32(under));
        dl->AddCircleFilled(c, 4.0f * u, U32(VioletTheme::kAccent));
    }
    if (withLabel) {
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * kMicroScale);
        const ImVec2 ts = ImGui::CalcTextSize(shown.data(), shown.data() + shown.size());
        dl->AddText(ImVec2(std::round(p.x + (size.x - ts.x) * 0.5f), std::round(top + is + gap)), ImGui::GetColorU32(Mix(rest, Col(VioletTheme::kText), on)), shown.data(), shown.data() + shown.size());
        ImGui::PopFont();
    }
    if (!withLabel || fitted) Tooltip(label);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

// The places of one workspace in a row, each its icon, name and state. A narrower bar keeps the chosen one's icon alone,
// then leaves the states to the tooltips, then takes a second row, as even as they can be. The chosen one's fill slides from the last. The clicked one, or -1
// Widths that do not fit one line of `room`: the row of each, as few rows as they need and as even as they can be
static std::vector<int> EvenRows(const std::vector<float>& w, float gap, float room) {
    const auto fill = [&](float most) {
        std::vector<int> row(w.size(), 0);
        float x = 0.0f;
        int r = 0;
        for (size_t i = 0; i < w.size(); i++) {
            if (i && x + gap + w[i] > most + 0.5f) r++, x = w[i];
            else x += (i ? gap : 0.0f) + w[i];
            row[i] = r;
        }
        return row;
    };
    std::vector<int> best = fill(room);
    float cap = room, widest = 0.0f;
    for (const float one : w) widest = std::fmax(widest, one);
    for (size_t a = 0; a < w.size(); a++) {
        float sum = -gap;
        for (size_t b = a; b < w.size(); b++) {
            sum += gap + w[b];
            if (sum >= cap || sum < widest) continue;
            if (std::vector<int> t = fill(sum); t.back() == best.back()) cap = sum, best = std::move(t);
        }
    }
    return best;
}

namespace {
struct SectionLayout {
    bool icons = false, states = false; // every icon, or the chosen one's alone; what a section says ("Off")
    std::vector<float> w;               // each one's width, at rest
    std::vector<int> row;
};
SectionLayout LayOutSections(int current, const SectionItem* items, int count, float width) {
    const float u = Unit(), is = VioletTheme::kControlIcon * u, padX = Px(VioletTheme::kControlPadding), ig = VioletTheme::kControlIconGap * u, gap = Px(kSpace1);
    PushSized(nullptr, kSmallScale);
    float stateW = 0.0f; // (the one word they say)
    for (int i = 0; i < count; i++)
        if (items[i].state) stateW = std::fmax(stateW, ImGui::CalcTextSize(T(items[i].state)).x + ig);
    ImGui::PopFont();
    const auto words = [&](int i, bool states) {
        return ImGui::CalcTextSize(T(items[i].label)).x + (items[i].badge ? ChipSize(items[i].badge).x + ig : 0.0f) + (states && items[i].state ? stateW : 0.0f);
    };
    const auto line = [&](bool icons, bool states) {
        float natural = -gap;
        for (int i = 0; i < count; i++) natural += 2.0f * padX + words(i, states) + (icons || i == current ? is + ig : 0.0f) + gap;
        return natural;
    };
    SectionLayout l;
    l.icons = line(true, true) <= width, l.states = l.icons || line(false, true) <= width;
    for (int i = 0; i < count; i++) l.w.push_back(std::fmin(2.0f * padX + words(i, l.states) + (l.icons || i == current ? is + ig : 0.0f), width));
    // (room for the chosen one's icon is kept on every row: which one is chosen moves none to another row)
    std::vector<float> rest = l.w;
    if (!l.icons && current >= 0 && current < count) rest[current] -= is + ig;
    l.row = EvenRows(rest, gap, l.icons ? width : width - is - ig);
    return l;
}
} // namespace

int SectionBarRows(int current, const SectionItem* items, int count, float width) { return count > 0 ? LayOutSections(current, items, count, width).row.back() + 1 : 0; }

int SectionBar(const char* id, int current, const SectionItem* items, int count, float width) {
    if (count <= 0) return -1;
    const float u = Unit(), h = Px(kSectionH), is = VioletTheme::kControlIcon * u, padX = Px(VioletTheme::kControlPadding), ig = VioletTheme::kControlIconGap * u, gap = Px(kSpace1);
    ImGui::PushID(id);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const SectionLayout layout = LayOutSections(current, items, count, width);
    const bool icons = layout.icons, states = layout.states;
    const std::vector<int>& row = layout.row;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float k = ReduceMotion() ? 1.0f : 1.0f - std::exp(-ImGui::GetIO().DeltaTime * VioletTheme::kMotionFollow);
    int clicked = -1;
    // first where everything is, so the mark lies under the words
    std::vector<float> at(static_cast<size_t>(count)), w(static_cast<size_t>(count)), top(static_cast<size_t>(count)), mark(static_cast<size_t>(count));
    for (int i = 0; i < count; i++) {
        const ImGuiID key = ImGui::GetID(items[i].label);
        const float to = icons || i == current ? 1.0f : 0.0f;
        float now = storage->GetFloat(key, to);
        now += (to - now) * k;
        if (std::fabs(to - now) < 0.02f) now = to;
        storage->SetFloat(key, now);
        mark[i] = now;
        w[i] = std::fmin(layout.w[i] + (now - to) * (is + ig), width);
    }
    float x = o.x;
    for (int i = 0; i < count; i++) {
        if (i && row[i] != row[i - 1]) x = o.x;
        at[i] = std::round(x), top[i] = o.y + static_cast<float>(row[i]) * (h + gap);
        x += w[i] + gap;
    }
    if (current >= 0 && current < count) {
        const ImGuiID mx = ImGui::GetID("##MarkX"), my = ImGui::GetID("##MarkY"), mw = ImGui::GetID("##MarkW");
        const auto follow = [&](ImGuiID key, float to) {
            float now = storage->GetFloat(key, to);
            now += (to - now) * k;
            storage->SetFloat(key, now);
            return now;
        };
        const float sy = follow(my, (top[current] - o.y) / u), sx = follow(mx, (at[current] - o.x) / u), sw = follow(mw, w[current] / u);
        const ImVec2 a(o.x + sx * u, o.y + sy * u), b(a.x + sw * u, a.y + h);
        dl->AddRectFilled(a, b, U32(VioletTheme::kSelectedBg), VioletTheme::kRadiusControl * u);
    }
    for (int i = 0; i < count; i++) {
        ImGui::SetCursorScreenPos(ImVec2(at[i], top[i]));
        ImGui::PushID(items[i].label);
        if (ImGui::InvisibleButton("##Section", ImVec2(w[i], h), ImGuiButtonFlags_EnableNav)) clicked = i;
        ImGui::PopID();
        const bool selected = i == current, held = ImGui::IsItemActive();
        const float over = Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast);
        const ImVec2 a(at[i], top[i]), b(at[i] + w[i], top[i] + h);
        if ((over > 0.0f || held) && !selected) dl->AddRectFilled(a, b, NavFill(over, held), VioletTheme::kRadiusControl * u);
        const ImU32 ink = ImGui::GetColorU32(selected ? Col(VioletTheme::kText) : Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over));
        dl->PushClipRect(a, b, true);
        if (mark[i] > 0.0f) DrawIcon(dl, items[i].icon, ImVec2(a.x + padX, a.y + (h - is) * 0.5f), is, selected ? U32(VioletTheme::kAccentText, mark[i]) : ImGui::GetColorU32(ink, mark[i]));
        const char* shown = T(items[i].label);
        const float tx = a.x + padX + mark[i] * (is + ig);
        const bool hidden = DrawFitted(dl, ImVec2(tx, LabelTextY(shown, a.y + h * 0.5f)), ink, shown, layout.w[i] < width ? 4096.0f : b.x - padX - tx);
        float after = tx + ImGui::CalcTextSize(shown).x + ig;
        if (items[i].badge) {
            const ImVec2 cs = ChipSize(items[i].badge);
            BadgeChip(dl, ImVec2(after, a.y + std::round((h - cs.y) * 0.5f)), items[i].badge);
            after += cs.x + ig;
        }
        const bool stateLeftOut = items[i].state && !states;
        if (items[i].state && states) {
            PushSized(nullptr, kSmallScale);
            dl->AddText(ImVec2(after, LabelTextY(T(items[i].state), a.y + h * 0.5f)), U32(VioletTheme::kTextMuted), T(items[i].state));
            ImGui::PopFont();
        }
        dl->PopClipRect();
        if ((hidden || stateLeftOut) && HoverOrFocus()) FullTextTooltip(stateLeftOut ? std::string(shown) + " \xC2\xB7 " + T(items[i].state) : std::string(shown));
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + static_cast<float>(row.back()) * (h + gap) + h));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    return clicked;
}

// The last tile of a line ends on the page's edge, whatever the rounding of the others left
static float TileWidth(float width) {
    const float rest = ImGui::GetContentRegionAvail().x;
    return rest > width && rest - width < 4.0f ? rest : width;
}

namespace {
// The room of a choice's words: beside its icon and, at the right end, its check, its sign or its menu button
float ChoiceTileRoom(const ChoiceTileOptions& o, float width) {
    const bool ends = o.selected || o.more || o.trailing != IconId::None;
    return width - 2.0f * Px(kSpace4) - Px(kRowIconBox) - Px(kSpace3) - (ends ? Px(VioletTheme::kControlCompact) + kSpace1 * Unit() : 0.0f);
}
} // namespace

bool ChoiceTileFits(const ChoiceTileOptions& o, float width) {
    const float room = ChoiceTileRoom(o, width);
    if (ImGui::CalcTextSize(o.name).x > room) return false;
    PushSized(nullptr, kSmallScale);
    const bool fits = ImGui::CalcTextSize(o.line, nullptr, false, o.wrap ? room : -1.0f).y < (o.wrap ? 2.5f : 1.5f) * ImGui::GetTextLineHeight() && (o.wrap || ImGui::CalcTextSize(o.line).x <= room);
    ImGui::PopFont();
    return fits;
}

ChoiceTileResult ChoiceTile(const char* id, const ChoiceTileOptions& o, float width) {
    ChoiceTileResult result;
    if (Hidden()) return result;
    width = TileWidth(width);
    const float u = Unit(), h = Px(o.heightUnits), pad = Px(kSpace4), more = Px(VioletTheme::kControlCompact);
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + width, p.y + h);
    const ImVec2 moreAt(q.x - pad - more, p.y + std::round((h - more) * 0.5f)); // (its icon on the line of the cards' trailing icons)
    ImGui::SetNextItemAllowOverlap(); // (the menu button lies on it)
    result.clicked = ImGui::InvisibleButton("##Choice", ImVec2(width, h), ImGuiButtonFlags_EnableNav);
    Tooltip(nullptr);
    const ImGuiID key = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered(), focused = HoverOrFocus();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (o.more && ImGui::IsItemClicked(ImGuiMouseButton_Right)) result.more = true, g_menuAnchorFrame = -100, g_menuAnchorKept = ImGui::GetFrameCount(); // (at the pointer)
    const bool held = ImGui::IsItemActive();
    const ImRect item = ImGui::GetCurrentContext()->LastItemData.Rect;
    const bool pointed = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(p, q);
    const float over = Fade(key, hovered, VioletTheme::kMotionFast), on = Fade(key + 1, o.selected, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = VioletTheme::kRadiusCard * u;
    result.surface = ImGui::GetColorU32(TileFill(o.dashed ? VioletTheme::kWindowBg : VioletTheme::kCardBg, over, held));
    dl->AddRectFilled(p, q, result.surface, r);
    ImGui::RenderNavCursor(item, key);
    const ImVec4 line = Mix(Mix(Col(VioletTheme::kCardBorder), Col(VioletTheme::kInputBorderHover), over), Col(VioletTheme::kAccent), on);
    if (!o.dashed) dl->AddRect(p, q, ImGui::GetColorU32(line), r, 0, 1.0f + 0.5f * u * on);
    else { // dashes along the rounded outline
        dl->PathRect(ImVec2(p.x + 0.5f, p.y + 0.5f), ImVec2(q.x - 0.5f, q.y - 0.5f), r);
        const ImVector<ImVec2> path = dl->_Path;
        dl->PathClear();
        const float dash = 5.0f * u;
        const ImU32 ink = ImGui::GetColorU32(Mix(Col(VioletTheme::kInputBorder), Col(VioletTheme::kInputBorderHover), over));
        float at = 0.0f;
        for (int i = 0; i < path.Size; i++) {
            const ImVec2 a = path[i], b = path[(i + 1) % path.Size];
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            for (float d = 0.0f; d < len;) {
                const float phase = std::fmod(at + d, 2.0f * dash), left = std::fmin((phase < dash ? dash : 2.0f * dash) - phase + 0.01f, len - d);
                if (phase < dash) dl->AddLine(ImVec2(a.x + (b.x - a.x) * d / len, a.y + (b.y - a.y) * d / len), ImVec2(a.x + (b.x - a.x) * (d + left) / len, a.y + (b.y - a.y) * (d + left) / len), ink, 1.0f);
                d += left;
            }
            at += len;
        }
    }
    result.hovered = hovered;
    if (o.bare) {
        ImGui::PopID();
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(width, h));
        return result;
    }
    const bool plain = o.artUnits <= 0.0f;
    const float box = Px(kRowIconBox), art = plain ? box : o.artUnits * u, is = kIconMedium * u, cy = std::round((p.y + q.y) * 0.5f);
    result.art = ImVec2(p.x + pad + box * 0.5f, cy); // (centred on the icons' line: a drawing a little larger reaches out to both sides)
    if (plain && o.icon != IconId::None) {
        const ImVec2 a(p.x + pad, p.y + std::round((h - box) * 0.5f));
        dl->AddRectFilled(a, ImVec2(a.x + box, a.y + box), ImGui::GetColorU32(Mix(Col(VioletTheme::kFieldBg), Col(VioletTheme::kAccentSoft), on)), VioletTheme::kRadiusControl * u);
        DrawIcon(dl, o.icon, ImVec2(a.x + (box - is) * 0.5f, a.y + (box - is) * 0.5f), is,
                 ImGui::GetColorU32(o.warning ? Col(VioletTheme::kWarning) : Mix(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over), Col(VioletTheme::kAccentText), on)));
    }
    // the right end: the check, or the menu button over it; else the sign of what a click does
    const float x = p.x + pad + box + Px(kSpace3);
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool showMore = o.more && (pointed || focused || MenuOpenFrom(moreAt) || (g.NavCursorVisible && g.NavId == ImGui::GetID("##ChoiceMore"))); // (while it has the keyboard too)
    if (const IconId sign = o.selected ? IconId::Check : o.trailing; sign != IconId::None && !showMore) {
        const float ss = (o.selected ? VioletTheme::kControlIcon : kIconMedium) * u;
        DrawIcon(dl, sign, ImVec2(moreAt.x + (more - ss) * 0.5f, moreAt.y + (more - ss) * 0.5f), ss,
                 o.selected ? U32(VioletTheme::kAccentText) : ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kAccentText), over)));
    }
    const float room = std::fmax(ChoiceTileRoom(o, width), 8.0f * u);
    PushSized(nullptr, kSmallScale);
    const bool wraps = o.wrap && o.line && *o.line && ImGui::CalcTextSize(o.line).x > room;
    const bool longer = wraps && ImGui::CalcTextSize(o.line, nullptr, false, room).y > 2.0f * ImGui::GetTextLineHeight() + 1.0f; // (the second line ends in "...")
    const float smallH = o.line && *o.line ? ImGui::GetTextLineHeight() * (wraps ? 2.0f : 1.0f) : 0.0f;
    ImGui::PopFont();
    const float lineH = ImGui::GetTextLineHeight(), y = std::round(cy - (lineH + (smallH > 0.0f ? smallH + kLineGap * u : 0.0f)) * 0.5f);
    const ImVec2 chip = o.chip ? ChipSize(o.chip) : ImVec2(0.0f, 0.0f);
    const float nameRoom = room - (o.chip ? chip.x + VioletTheme::kControlIconGap * u : 0.0f);
    const std::string name = FitNameEnd(o.name, nameRoom);
    bool cut = name != o.name;
    dl->AddText(ImVec2(x, y), U32(VioletTheme::kText), name.c_str());
    if (o.chip) BadgeChip(dl, ImVec2(x + std::fmin(ImGui::CalcTextSize(name.c_str()).x, nameRoom) + VioletTheme::kControlIconGap * u, y + std::round((lineH - chip.y) * 0.5f)), o.chip);
    if (smallH > 0.0f) {
        PushSized(nullptr, kSmallScale);
        if (longer) {
            const char* end = o.line + std::strlen(o.line);
            const char* next = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), o.line, end, room);
            dl->AddText(ImVec2(x, y + lineH + kLineGap * u), U32(VioletTheme::kTextMuted), o.line, next);
            while (next < end && *next == ' ') next++;
            cut = DrawFitted(dl, ImVec2(x, y + lineH + kLineGap * u + ImGui::GetTextLineHeight()), U32(VioletTheme::kTextMuted), std::string_view(next, static_cast<size_t>(end - next)), room) || cut;
        } else if (wraps) dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y + lineH + kLineGap * u), U32(VioletTheme::kTextMuted), o.line, nullptr, EvenWrap(o.line, room));
        else cut = DrawFitted(dl, ImVec2(x, y + lineH + kLineGap * u), U32(o.warning ? VioletTheme::kWarning : o.lineAccent ? VioletTheme::kAccentText : VioletTheme::kTextMuted), o.line, room) || cut;
        ImGui::PopFont();
    }
    if (cut && focused) FullTextTooltip(std::string(o.name) + "\n" + o.line);
    if (showMore) {
        ImGui::SetCursorScreenPos(moreAt);
        if (IconButton("##ChoiceMore", IconId::Ellipsis, "More options", false, VioletTheme::kControlCompact)) {
            NoteMenuAnchor(); // (the menu hangs from the button, not from the tile)
            result.more = true, g_menuAnchorKept = ImGui::GetFrameCount();
        }
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width, h)); // (the tile is the line's item, for SameLine)
    return result;
}

int TileColumns(float minUnits, int max, float* width) {
    const float u = Unit(), gap = Px(kSpace3), w = ImGui::GetContentRegionAvail().x;
    const int n = std::clamp(static_cast<int>((w + gap) / (minUnits * u + gap)), 1, max);
    *width = std::floor((w - (n - 1) * gap) / n);
    return n;
}

void GalleryHeading(IconId icon, const char* text, const char* state) {
    if (Hidden()) return;
    const float u = Unit(), y = ImGui::GetCursorPosY(), x = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x, is = kIconMedium * u;
    const bool first = y <= ImGui::GetCursorStartPos().y + 0.5f;
    // 32 under a surface (its own 16 are there already) and 24 under a page's title, its icon and words on the cards' columns
    ImGui::SetCursorPos(ImVec2(x, first ? y : y + Px(g_pageBody.At(y) ? kSpace2 : kSpace4)));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float pad = Px(kSpace4), box = Px(kRowIconBox), left = p.x + pad + box + Px(kSpace3), right = p.x + width, most = right - pad - left;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    const float h = ImGui::GetTextLineHeight(), cy = p.y + h * 0.5f, nameW = std::fmin(ImGui::CalcTextSize(T(text)).x, most);
    const bool cut = DrawFitted(dl, ImVec2(left, p.y), U32(VioletTheme::kText), T(text), most);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(width, h));
    if (cut) Tooltip(text);
    DrawIcon(dl, icon, ImVec2(p.x + pad + (box - is) * 0.5f, cy - is * 0.5f), is, U32(VioletTheme::kTextSoft));
    float end = left + nameW;
    if (state && *state) {
        PushSized(nullptr, kSmallScale);
        if (const float sw = ImGui::CalcTextSize(state).x; end + kSpace3 * u + sw < right - pad) {
            dl->AddText(ImVec2(end + kSpace3 * u, LabelTextY(state, cy)), U32(VioletTheme::kTextMuted), state);
            end += kSpace3 * u + sw;
        }
        ImGui::PopFont();
    }
    // a hairline from the words to the edge: the heading belongs to what is under it
    if (const float from = end + kSpace3 * u; from < right) dl->AddRectFilled(ImVec2(from, std::floor(cy)), ImVec2(right, std::floor(cy) + 1.0f), U32(VioletTheme::kCardBorder));
    Gap(kSpace3);
}

void DayRing(ImDrawList* dl, ImVec2 centre, float radius, float thickness, const ImU32* colours, int count) {
    if (count < 2) return;
    const float aa = 0.75f;
    const float at[4] = {radius - thickness - aa, radius - thickness + aa, radius - aa, radius + aa};
    const int steps = std::max(count, 64);
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(steps * 18, (steps + 1) * 4);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i <= steps; i++) {
        const float t = static_cast<float>(i) / steps, f = t * count;
        const int c0 = static_cast<int>(f) % count, c1 = (c0 + 1) % count;
        const ImU32 c = ImGui::GetColorU32(ImLerp(ImGui::ColorConvertU32ToFloat4(colours[c0]), ImGui::ColorConvertU32ToFloat4(colours[c1]), f - std::floor(f)));
        const float a = t * 2.0f * IM_PI + 0.5f * IM_PI, cs = std::cos(a), sn = std::sin(a); // (clockwise from the bottom)
        for (int k = 0; k < 4; k++) dl->PrimWriteVtx(ImVec2(centre.x + cs * at[k], centre.y + sn * at[k]), uv, k == 0 || k == 3 ? c & ~IM_COL32_A_MASK : c);
    }
    for (int i = 0; i < steps; i++)
        for (int k = 0; k < 3; k++) {
            const unsigned v = base + i * 4 + k;
            for (const unsigned x : {v, v + 1, v + 5, v, v + 5, v + 4}) dl->PrimWriteIdx(static_cast<ImDrawIdx>(x));
        }
}

void FactRow(IconId icon, const char* name, const char* line) {
    if (Hidden()) return;
    const float u = Unit(), startX = ImGui::GetCursorPosX(), w = ImGui::GetContentRegionAvail().x, top = RowTop(), x = RowTextX(startX, true) - startX;
    const ImVec2 p = ToScreen(startX, top);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float lineH = ImGui::GetTextLineHeight();
    float h = lineH;
    dl->AddText(ImVec2(p.x + x, p.y), U32(VioletTheme::kText), T(name));
    if (line && *line) {
        PushSized(nullptr, kSmallScale);
        const float wrap = std::fmax(w - x, 40.0f * u);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + x, p.y + lineH + kLineGap * u), U32(VioletTheme::kTextMuted), line, nullptr, wrap);
        h += kLineGap * u + ImGui::CalcTextSize(line, nullptr, false, wrap).y;
        ImGui::PopFont();
    }
    DrawRowIcon(icon, startX, top, h, VioletTheme::kTextSoft);
    g_rowStill = true;
    RowFinish(startX, top + h);
}

bool PlaceRow(const PlaceItem& item, float width) {
    const float u = Unit(), h = Px(item.child ? VioletTheme::kControlCompact : kMenuRow), is = kIconMedium * u, inset = Px(kSpace2);
    ImGui::PushID(item.label);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float textX = o.x + inset + is + inset; // (a section's words and its parts' start together)
    const ImVec2 a(item.child ? std::round(textX - inset) : o.x, o.y), b(o.x + width, o.y + h);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its ring is drawn below, inside the column)
    const bool clicked = ImGui::InvisibleButton("##Place", ImVec2(b.x - a.x, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const ImGuiID key = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), told = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
    const float over = Fade(key, hovered, VioletTheme::kMotionFast), on = Fade(key + 1, item.selected && !item.quiet, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = (a.y + b.y) * 0.5f;
    if (item.child) {
        const float guide = std::floor(o.x + inset + is * 0.5f);
        dl->AddRectFilled(ImVec2(guide, a.y - kLineGap * u), ImVec2(guide + 1.0f, b.y), U32(VioletTheme::kCardBorder));
    }
    if (over > 0.0f || on > 0.0f || held) {
        const float alpha = held ? 1.0f : std::fmax(on, 0.5f * over);
        dl->AddRectFilled(a, b, U32(VioletTheme::kSelectedBg, alpha), VioletTheme::kRadiusControl * u);
    }
    const ImVec4 rest = Col(item.selected ? VioletTheme::kText : item.child ? VioletTheme::kTextMuted : VioletTheme::kTextSoft);
    const ImU32 ink = ImGui::GetColorU32(Mix(rest, Col(VioletTheme::kText), over));
    if (!item.child) DrawIcon(dl, item.icon, ImVec2(o.x + inset, cy - is * 0.5f), is, item.selected ? U32(VioletTheme::kAccentText) : ink);
    // the right end: the dot, "Off", the badge, one gap apart. The name comes first: what would cut it gives way
    const float gap = kSpace2 * u, nameEnd = textX + ImGui::CalcTextSize(T(item.label)).x + gap;
    const char* const state = item.state ? T(item.state) : nullptr;
    float right = b.x - inset, stateW = 0.0f;
    if (state) {
        PushSized(nullptr, kSmallScale);
        stateW = ImGui::CalcTextSize(state).x;
        ImGui::PopFont();
    }
    if (item.dot) { // something unread there (a dot on a row means changed)
        const ImVec2 cs = ChipSize("New");
        if (nameEnd + cs.x + (state ? gap + stateW : 0.0f) + (item.changed.empty() ? 0.0f : gap + 6.0f * u) <= right) {
            right -= cs.x;
            BadgeChip(dl, ImVec2(right, std::round(cy - cs.y * 0.5f)), "New");
        } else { // (the name matters more than the word: a dot, as the rail's)
            right -= 6.0f * u;
            dl->AddCircleFilled(ImVec2(right + 3.0f * u, cy), 3.0f * u, U32(VioletTheme::kAccentText));
        }
        right -= gap;
    }
    const float changedX = right - 3.0f * u; // (in the column of the other rows' ends)
    if (!item.changed.empty()) right -= 6.0f * u + gap;
    const bool stateLeftOut = state && nameEnd + stateW > right;
    if (state && !stateLeftOut) {
        PushSized(nullptr, kSmallScale);
        right -= stateW;
        dl->AddText(ImVec2(std::round(right), LabelTextY(state, cy)), U32(VioletTheme::kTextMuted), state);
        right -= gap;
        ImGui::PopFont();
    }
    if (item.badge) {
        const ImVec2 cs = ChipSize(item.badge);
        if (nameEnd + cs.x <= right) right -= cs.x, BadgeChip(dl, ImVec2(right, std::round(cy - cs.y * 0.5f)), item.badge), right -= gap;
    }
    const bool cut = DrawFitted(dl, ImVec2(textX, LabelTextY(T(item.label), cy)), ink, T(item.label), right - textX);
    if (!item.changed.empty()) dl->AddCircleFilled(ImVec2(changedX, cy), 3.0f * u, U32(VioletTheme::kAccentText));
    ImGui::RenderNavCursor(ImRect(a, b), key, ImGuiNavRenderCursorFlags_Compact); // (inside the row: the next one is drawn after it)
    if ((cut || stateLeftOut || !item.changed.empty()) && told) {
        std::string tip = !item.changed.empty() ? item.changed : T(item.label);
        if (stateLeftOut) tip += std::string(" \xC2\xB7 ") + state;
        FullTextTooltip(tip);
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(width, h));
    return clicked;
}

bool TabBar(const char* id, int* current, const char* const* labels, int count, const IconId* icons) {
    if (count <= 0 || Hidden()) return false;
    const float u = Unit();
    ImGui::PushID(id);
    const float avail = ImGui::GetContentRegionAvail().x;
    const float padX = Px(VioletTheme::kControlPadding), h = Px(VioletTheme::kControlCompact);
    const float is = VioletTheme::kControlIcon * u, iconGap = VioletTheme::kControlIconGap * u;
    auto hasIcon = [&](int i) { return icons && icons[i] != IconId::None; };

    // Layout first (which tabs share a line; two lines as even as they can be), so the hairline goes under the underlines
    std::vector<float> widths(static_cast<size_t>(count));
    for (int i = 0; i < count; i++) // (a tab wider than the whole line, a long translation, takes the line and cuts its label)
        widths[i] = std::fmin(ImGui::CalcTextSize(T(labels[i])).x + 2.0f * padX + (hasIcon(i) ? is + iconGap : 0.0f), std::fmax(avail, 1.0f));
    const std::vector<int> row = EvenRows(widths, 0.0f, avail);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float bottom = origin.y + static_cast<float>(row.back() + 1) * h;
    dl->AddRectFilled(ImVec2(origin.x, bottom - 1.0f), ImVec2(origin.x + avail, bottom), U32(VioletTheme::kCardBorder));

    bool changed = false;
    float x = origin.x;
    for (int i = 0; i < count; i++) {
        if (i && row[i] != row[i - 1]) x = origin.x;
        const ImVec2 a(std::round(x), origin.y + static_cast<float>(row[i]) * h), b(std::round(x + widths[i]), a.y + h);
        x += widths[i];
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("##Tab", ImVec2(b.x - a.x, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopID();
        if (clicked && *current != i) {
            *current = i;
            changed = true;
        }
        const bool selected = *current == i, held = ImGui::IsItemActive();
        const float over = Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast);
        if ((over > 0.0f || held) && !selected) dl->AddRectFilled(a, ImVec2(b.x, b.y - kSpace1 * u), NavFill(over, held), VioletTheme::kRadiusControl * u);
        const ImU32 col = selected ? U32(VioletTheme::kText) : ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over));
        const float cy = a.y + (h - kSpace1 * u) * 0.5f; // (over the underline)
        float tx = a.x + padX;
        if (hasIcon(i)) {
            DrawIcon(dl, icons[i], ImVec2(tx, cy - is * 0.5f), is, selected ? U32(VioletTheme::kAccentText) : col);
            tx += is + iconGap;
        }
        if (DrawFitted(dl, ImVec2(tx, LabelTextY(T(labels[i]), cy)), col, T(labels[i]), b.x - padX - tx) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(T(labels[i]));
        const float line = Fade(ImGui::GetItemID() + 1, selected, VioletTheme::kMotionBase);
        if (line > 0.0f) dl->AddRectFilled(ImVec2(a.x + padX, b.y - Px(kLineGap)), ImVec2(b.x - padX, b.y), U32(VioletTheme::kAccent, line), 1.0f * u);
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom));
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, Px(kSpace4) - Spacing())));
    g_pageBody.Mark();
    return changed;
}

namespace {
float g_segPad = -1.0f; // SegmentedRow, where its choices only fit with less room around their words (pixels)
float SegmentPad() { return g_segPad >= 0.0f ? g_segPad : ImGui::GetStyle().FramePadding.x; }
float SegmentsWidth(const char* const* labels, int count, const IconId* icons, float padX) {
    float natural = 0.0f;
    for (int i = 0; i < count; i++)
        natural += std::ceil(ImGui::CalcTextSize(T(labels[i])).x + 2.0f * padX +
                             (icons && icons[i] != IconId::None ? (VioletTheme::kControlIcon + VioletTheme::kControlIconGap) * Unit() : 0.0f));
    return natural;
}
} // namespace

bool Segmented(const char* id, int* current, const char* const* labels, int count, const char* const* tooltips, bool compact, const IconId* icons) {
    if (count <= 0) return false;
    const float u = Unit();
    ImGui::PushID(id);
    const float avail = std::fmax(1.0f, ImGui::GetContentRegionAvail().x - g_segReserve);
    const float padX = SegmentPad();
    const float h = ImGui::GetFrameHeight();
    const float is = VioletTheme::kControlIcon * u, iconGap = VioletTheme::kControlIconGap * u;
    auto hasIcon = [&](int i) { return icons && icons[i] != IconId::None; };
    std::vector<float> widths(static_cast<size_t>(count));
    float natural = 0.0f;
    for (int i = 0; i < count; i++) {
        widths[i] = std::ceil(ImGui::CalcTextSize(T(labels[i])).x + 2.0f * padX + (hasIcon(i) ? is + iconGap : 0.0f));
        natural += widths[i];
        if (compact) widths[i] = std::fmin(widths[i], std::fmax(avail, 1.0f)); // a pill never wider than the line
    }
    const bool vertical = !compact && count > 1 && natural > avail + 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool changed = false;

    // the mark of the chosen one slides from the last (one row on a track); it is drawn under the words
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID markX = ImGui::GetID("##MarkX"), markW = ImGui::GetID("##MarkW");
    const auto mark = [&](ImVec2 a, ImVec2 b, float rounding) {
        dl->AddRectFilled(a, b, U32(VioletTheme::g_light ? VioletTheme::kCardBg : VioletTheme::kSelectedBg), rounding);
        dl->AddRect(a, b, U32(VioletTheme::kInputBorderHover), rounding, 0, 1.0f);
    };
    const bool sliding = !vertical && !compact;
    auto segment = [&](int i, ImVec2 size, float rounding) {
        ImGui::PushID(i);
        const bool clicked = ImGui::InvisibleButton("##Segment", size, ImGuiButtonFlags_EnableNav);
        ImGui::PopID();
        const bool hovered = ImGui::IsItemHovered();
        Tooltip(tooltips ? tooltips[i] : nullptr);
        if (clicked && *current != i) {
            *current = i;
            changed = true;
        }
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const bool selected = *current == i, held = ImGui::IsItemActive();
        const float over = Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
        const float inset = vertical ? 0.0f : Px(kLineGap);
        const ImVec2 sa(a.x + inset, a.y + inset), sb(b.x - inset, b.y - inset);
        if (selected && !sliding) mark(sa, sb, rounding);
        else if ((over > 0.0f || held) && !selected) dl->AddRectFilled(sa, sb, U32(VioletTheme::kText, kHoverAlpha * (held ? 2.0f : over)), rounding);
        const ImU32 textCol = selected ? U32(VioletTheme::kText) : ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over));
        // A label longer than its segment (only possible one per line or as a lone pill wider than the line) is cut
        // with "…" and shown whole on hover
        std::string_view shown = T(labels[i]);
        std::string cut;
        const bool fitted = FitText(shown, b.x - a.x - 2.0f * padX - (hasIcon(i) ? is + iconGap : 0.0f), cut);
        if (fitted) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(shown);
            shown = cut;
        }
        const ImVec2 ts = ImGui::CalcTextSize(shown.data(), shown.data() + shown.size());
        const float contentW = ts.x + (hasIcon(i) ? is + iconGap : 0.0f);
        float tx = vertical ? a.x + padX : a.x + (b.x - a.x - contentW) * 0.5f;
        if (hasIcon(i)) {
            DrawIcon(dl, icons[i], ImVec2(tx, a.y + (b.y - a.y - is) * 0.5f), is, textCol);
            tx += is + iconGap;
        }
        dl->AddText(ImVec2(std::round(tx), LabelTextY(shown, (a.y + b.y) * 0.5f)), textCol, shown.data(), shown.data() + shown.size());
    };

    if (compact) {
        // Pills at their own width, flowing onto the next row when the line is full
        const float gap = Px(kSpace1);
        float lineW = 0.0f;
        for (int i = 0; i < count; i++) {
            if (i > 0 && lineW + gap + widths[i] <= avail) {
                ImGui::SameLine(0.0f, gap);
                lineW += gap + widths[i];
            } else {
                lineW = widths[i];
            }
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(p, ImVec2(p.x + widths[i], p.y + h), U32(VioletTheme::kFieldBg), h * 0.5f);
            segment(i, ImVec2(widths[i], h), h * 0.5f);
        }
    } else if (!vertical) {
        // One row on a rounded track; the segments share the whole width
        const float extra = (avail - natural) / static_cast<float>(count);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(origin, ImVec2(origin.x + avail, origin.y + h), U32(VioletTheme::kFieldBg), VioletTheme::kRadiusControl * u);
        dl->AddRect(origin, ImVec2(origin.x + avail, origin.y + h), U32(VioletTheme::kInputBorder), VioletTheme::kRadiusControl * u, 0, 1.0f);
        if (*current >= 0 && *current < count) {
            float x = 0.0f;
            for (int i = 0; i < *current; i++) x += widths[i] + extra;
            const float w = widths[*current] + extra, k = ReduceMotion() ? 1.0f : 1.0f - std::exp(-ImGui::GetIO().DeltaTime * VioletTheme::kMotionFollow);
            // (in units of the track, so a resized window does not set it moving)
            float sx = storage->GetFloat(markX, x / avail), sw = storage->GetFloat(markW, w / avail);
            sx += (x / avail - sx) * k, sw += (w / avail - sw) * k;
            storage->SetFloat(markX, sx), storage->SetFloat(markW, sw);
            const float in = Px(kLineGap);
            mark(ImVec2(std::round(origin.x + sx * avail) + in, origin.y + in), ImVec2(std::round(origin.x + (sx + sw) * avail) - in, origin.y + h - in), VioletTheme::kRadiusTag * u);
        }
        float edge = 0.0f;
        for (int i = 0; i < count; i++) {
            if (i > 0) ImGui::SameLine(0.0f, 0.0f);
            const float from = edge;
            edge += widths[i] + extra;
            segment(i, ImVec2(std::round(edge) - std::round(from), h), VioletTheme::kRadiusTag * u); // (whole pixels, adding up to the track)
        }
    } else {
        // Too wide for one row: one choice per line
        ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Px(kLineGap));
        for (int i = 0; i < count; i++) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(p, ImVec2(p.x + avail, p.y + h), U32(VioletTheme::kFieldBg), VioletTheme::kRadiusControl * u);
            segment(i, ImVec2(avail, h), VioletTheme::kRadiusControl * u);
        }
        ImGui::PopStyleVar();
    }
    ImGui::PopID();
    return changed;
}

bool SegmentedRow(const char* label, const char* description, const char* id, int* current, const char* const* labels, int count,
                  const char* const* tooltips, const IconId* icons, int defaultIndex) {
    // (2-3 short choices are segmented: beside the label where they fit the control column, under it where the row is too narrow
    // for a column; four or more, and choices wider than the column, are a dropdown, as every other row's control. A row with an
    // action button beside its choices keeps them)
    const bool keepSegments = std::exchange(g_nextSegments, false);
    const float pad = ImGui::GetStyle().FramePadding.x;
    if (g_nextAction == IconId::None && !keepSegments) {
        const float width = ImGui::GetContentRegionAvail().x, natural = SegmentsWidth(labels, count, icons, pad), column = InlineControlWidth(width);
        const bool iconChoices = icons && icons[0] != IconId::None;
        const bool inRange = *current >= 0 && *current < count; // (-1: none of them, e.g. a fine-tuned value: no dropdown pick)
        const bool under = column <= 0.0f && count <= 3 && natural <= width - RowTextX(0.0f, IconOfRow(label) != IconId::None);
        if (inRange && !under && (column <= 0.0f || natural > column || (count >= 4 && !iconChoices))) {
            const std::string comboId = std::string_view(id).find("##") == std::string_view::npos ? std::string("##") + id : std::string(id);
            return SelectRow(label, description, comboId.c_str(), current, labels, count, 220.0f, defaultIndex);
        }
    }
    RowDecor d = TakeDecor(label);
    const IconId action = g_nextAction;
    const char* actionTip = g_nextActionTip;
    g_nextAction = IconId::None;
    g_nextActionTip = nullptr;
    g_actionClicked = false;
    if (!RowVisible(label, description)) return false;
    d.hasDefault = defaultIndex != kNoDefaultIndex;
    d.changed = d.hasDefault && *current != defaultIndex;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const float top = RowTop();
    // the action button: one frame high and wide, kSpace2 right of the choices
    const float actionW = action != IconId::None ? ImGui::GetFrameHeight() : 0.0f;
    const float reserve = actionW > 0.0f ? actionW + Px(kSpace2) : 0.0f;
    // On the right of the label when the choices fit the control column at their natural width (beside an action button, with a
    // little less room around their words)
    float ctrlW = InlineControlWidth(width);
    if (ctrlW > 0.0f && SegmentsWidth(labels, count, icons, pad) > ctrlW - reserve) {
        g_segPad = Px(kSpace2);
        if (actionW <= 0.0f || SegmentsWidth(labels, count, icons, g_segPad) > ctrlW - reserve) ctrlW = 0.0f, g_segPad = -1.0f;
    }
    const float textRight = ctrlW > 0.0f ? startX + width - ctrlW - kSpace4 * u : startX + width;
    const IconId icon = IconOfRow(label);
    const float textX = RowTextX(startX, icon != IconId::None), frameH = ImGui::GetFrameHeight();
    ImGui::SetCursorPos(ImVec2(textX, top));
    LabelInfo li;
    const float textH = RowText(label, description, textRight, d, &li, ctrlW > 0.0f ? frameH : 0.0f);
    const float textBlock = ctrlW > 0.0f ? std::fmax(textH, frameH) : textH;
    DrawRowIcon(icon, startX, top, textBlock, VioletTheme::kTextSoft);
    ImGui::PushID(label);
    float rowBottom = 0.0f;
    if (ctrlW > 0.0f) {
        ImGui::SetCursorPos(ImVec2(startX + width - ctrlW, std::round(top + (textBlock - frameH) * 0.5f)));
        rowBottom = top + textBlock;
    } else ImGui::SetCursorPos(ImVec2(textX, std::round(top + textH + kSpace2 * u))); // (under the words)
    const ImVec2 segOrigin = ImGui::GetCursorScreenPos();
    const float segRight = segOrigin.x + ImGui::GetContentRegionAvail().x;
    g_segReserve = reserve;
    bool changed = Segmented(id, current, labels, count, tooltips, false, icons);
    g_segReserve = 0.0f, g_segPad = -1.0f;
    float bottom = std::fmax(LocalY(ImGui::GetItemRectMax().y), rowBottom);
    if (actionW > 0.0f) { // beside the first line of the choices (a vertical list keeps it on its first line too)
        ImGui::SetCursorScreenPos(ImVec2(segRight - actionW, segOrigin.y));
        g_actionClicked = IconButtonImpl("##RowAction", action, actionTip, false, actionW / u);
        bottom = std::fmax(bottom, LocalY(ImGui::GetItemRectMax().y));
    }
    const ImVec2 rowMin = ToScreen(startX, top);
    if (RowDecorations(d, li, rowMin, ImVec2(rowMin.x + width, ToScreen(startX, bottom).y))) {
        *current = defaultIndex;
        changed = true;
        ReportLabel(label, "{} reset");
    } else if (changed) {
        ReportLabel(label, "{} changed");
    }
    ImGui::PopID();
    RowFinish(startX, bottom);
    return changed;
}

namespace {
bool g_selectOpen = false; // SelectRowOpen
}

bool SelectRowOpen() { return g_selectOpen; }

// The closed field of every list (a select, a dropdown, a picker) and the list it opens: the text cut with "…" before the
// chevron and whole on hover; the list kSpace1 under the field, listW wide (at least the field) and ending with it, at most
// listH high, `pad` around its rows (kSpace1, a dropdown's: its words start where the field's do). True while it is open:
// then its rows, and ImGui::EndCombo()
static float g_listMax = 0.0f, g_listFoot = 0.0f, g_listFootTop = 0.0f; // the open list's greatest height, and what is under its rows (BeginPickerRows)
static bool ListField(const char* id, const char* preview, float width, float listW, float listH, float pad, IconId lead = IconId::None, unsigned leadRgb = 0, bool openNow = false) {
    const float u = Unit(), padX = ImGui::GetStyle().FramePadding.x, h = ImGui::GetFrameHeight(), end = Px(VioletTheme::kControlCompact), chevron = kIconSmall * u;
    const float is = VioletTheme::kControlIcon * u, leadW = lead != IconId::None ? is + VioletTheme::kControlIconGap * u : 0.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + width, p.y + h);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, h), ImGuiButtonFlags_EnableNav);
    Tooltip(nullptr);
    const ImGuiID key = ImGui::GetItemID(), popup = ImHashStr("##ComboPopup", 0, key);
    if (pressed || openNow) ImGui::OpenPopupEx(popup);
    const bool open = ImGui::IsPopupOpen(popup, ImGuiPopupFlags_None), hovered = ImGui::IsItemHovered();
    const float over = Fade(key, hovered || open, VioletTheme::kMotionFast);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const unsigned rest = RestFill();
    dl->AddRectFilled(p, q, ImGui::GetColorU32(Mix(Col(rest), Col(rest == VioletTheme::kFieldBg ? VioletTheme::kSelectedBg : VioletTheme::kInputBorder), over)), VioletTheme::kRadiusControl * u);
    FieldEdge(dl, p, q, key, hovered, open);
    const float cy = p.y + h * 0.5f;
    if (leadW > 0.0f) DrawIcon(dl, lead, ImVec2(p.x + padX, cy - is * 0.5f), is, U32(leadRgb));
    const float textX = p.x + padX + leadW;
    if (DrawFitted(dl, ImVec2(textX, LabelTextY(preview, cy)), U32(VioletTheme::kText), preview, q.x - end - textX) && !open && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) FullTextTooltip(preview);
    // (on the line of the cards' trailing icons)
    DrawIcon(dl, IconId::ChevronDown, ImVec2(q.x - (end + chevron) * 0.5f, cy - chevron * 0.5f), chevron, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over)));
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, key);
    if (!open) return false;
    const float gap = Px(kSpace1);
    // (as high as the larger room over or under the field: taller than both, it opened on the field itself)
    const float room = std::fmax(ImGui::GetIO().DisplaySize.y - q.y, p.y) - gap - ImGui::GetStyle().DisplaySafeAreaPadding.y - 1.0f;
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::fmax(width, listW), 0.0f), ImVec2(std::fmax(width, listW), std::fmin(listH, std::fmax(room, 4.0f * Px(kMenuRow)))));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(pad, ImGui::GetStyle().FramePadding.y)); // (the popup's side padding)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    // (the list's own width up to the field's right edge: over the field it ends there too)
    const bool shown = ImGui::BeginComboPopup(popup, ImRect(q.x - std::fmax(width, listW), p.y - gap, q.x, q.y + gap), ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_PopupAlignLeft);
    ImGui::PopStyleVar(2);
    if (shown) g_listMax = std::fmin(listH, std::fmax(room, 4.0f * Px(kMenuRow)));
    if (shown) g_dropdownList = pad < Px(kSpace2) ? ImGui::GetCurrentWindow()->ID : 0, g_dropdownInset = padX - pad;
    return shown;
}
// Eight rows of a dropdown's list, and its padding
static float ListHeight() { return 8.0f * Px(kMenuRow) + 2.0f * Px(kSpace1); }

bool BeginDropdown(const char* id, const char* preview, float width) {
    if (Hidden()) return false;
    const float w = width < 0.0f ? ImGui::GetContentRegionAvail().x : width;
    return ListField(id, preview, w, w, ListHeight(), Px(kSpace1));
}

bool DropdownItem(const char* shown, bool selected) {
    const float u = Unit(), is = VioletTheme::kControlIcon * u, pad = PopupInset(), h = Px(kMenuRow), w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(shown);
    const bool clicked = PopupRow("##Item", ImVec2(w, h), selected);
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = p.y + h * 0.5f, checkW = selected ? is + kSpace2 * u : 0.0f;
    if (DrawFitted(dl, ImVec2(p.x + pad, LabelTextY(shown, cy)), U32(VioletTheme::kText), shown, w - 2.0f * pad - checkW) && HoverOrFocus()) FullTextTooltip(shown);
    if (selected) DrawIcon(dl, IconId::Check, ImVec2(p.x + w - pad - is, cy - is * 0.5f), is, U32(VioletTheme::kAccentText));
    return clicked;
}

bool SelectRow(const char* label, const char* description, const char* id, int* current, const char* const* labels, int count,
               float controlWidth, int defaultIndex, bool stacked) {
    g_selectOpen = false;
    RowDecor d = TakeDecor(label);
    const bool forced = d.changed; // SetNextRowDefault(true): the state differs from the default beyond the index
    if (!RowVisible(label, description)) return false;
    if (!current || !labels || count <= 0) return false;
    *current = std::clamp(*current, 0, count - 1);
    d.hasDefault = defaultIndex != kNoDefaultIndex;
    d.changed = d.hasDefault && (forced || *current != defaultIndex);
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    const float top = RowTop();
    // (the shared control column, so dropdowns, segmented choices and slider tracks start at one edge; a row too narrow
    // for it puts the field under its words, from there to the row's end, rather than squeezing the label beside a narrow field)
    static_cast<void>(controlWidth);
    const float column = InlineControlWidth(width);
    if (column <= 0.0f) stacked = true;
    const IconId icon = IconOfRow(label);
    const float textX = RowTextX(startX, icon != IconId::None), frameH = ImGui::GetFrameHeight();
    const float comboX = stacked ? textX : startX + width - column, comboWidth = startX + width - comboX;
    const float wrapX = stacked ? startX + width : comboX - kSpace4 * u;
    ImGui::SetCursorPos(ImVec2(textX, top));
    LabelInfo li;
    const float textH = RowText(label, description, wrapX, d, &li, stacked ? 0.0f : frameH);
    const float block = stacked ? textH : std::fmax(textH, frameH);
    DrawRowIcon(icon, startX, top, block, VioletTheme::kTextSoft);
    const float comboY = std::round(stacked ? top + textH + kSpace2 * u : top + (block - frameH) * 0.5f);
    const float rowH = stacked ? comboY + frameH - top : block;
    ImGui::SetCursorPos(ImVec2(comboX, comboY));
    ImGui::PushID(label);
    bool changed = false;
    // The list is as wide as the field; an entry that needs more widens it leftwards, at most over the card
    float listW = comboWidth;
    for (int i = 0; i < count; ++i) listW = std::fmax(listW, ImGui::CalcTextSize(I18n::Tr(labels[i])).x + 2.0f * ImGui::GetStyle().FramePadding.x + (VioletTheme::kControlIcon + kSpace2) * u);
    listW = std::ceil(std::fmin(listW + (count > 8 ? ImGui::GetStyle().ScrollbarSize : 0.0f), std::fmax(comboWidth, width)));
    const bool comboOpen = ListField(id, I18n::Tr(labels[*current]), comboWidth, listW > comboWidth + ImGui::GetStyle().ScrollbarSize + 0.5f ? listW : comboWidth, ListHeight(), Px(kSpace1));
    g_selectOpen = comboOpen;
    if (comboOpen) {
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            if (DropdownItem(I18n::Tr(labels[i]), *current == i)) {
                changed = *current != i;
                *current = i;
            }
            if (*current == i) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    d.changed = d.hasDefault && ((forced && !changed) || *current != defaultIndex);
    const ImVec2 rowMin = ToScreen(startX, top);
    if (RowDecorations(d, li, rowMin, ImVec2(rowMin.x + width, rowMin.y + rowH))) {
        *current = defaultIndex;
        changed = true;
        ReportLabel(label, "{} reset");
    } else if (changed) {
        ReportLabel(label, "{} changed");
    }
    ImGui::PopID();
    RowFinish(startX, top + rowH);
    return changed;
}

bool BeginAdvanced(const char* id, const char* label, const char* summary, bool summaryChanged) {
    g_rowGroup.clear();
    if (Hidden()) return true; // search: the contents are searched too, without the header
    const float u = Unit();
    ImGui::PushID(id);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID("##AdvancedOpen");
    bool open = storage->GetBool(key, false); // collapsed by default
    open = FocusOpensGroup(storage, key, open, true);

    // A hairline above: the row divider when it follows a row, else kSpace2 above and below it
    const float startX = ImGui::GetCursorPosX();
    const float width = ImGui::GetContentRegionAvail().x;
    float top;
    if (g_cardBody.At(ImGui::GetCursorPosY())) {
        top = ImGui::GetCursorPosY(); // the card header already supplied the divider
    } else if (FollowsRow(ImGui::GetCursorPosY()) || FollowsNote(ImGui::GetCursorPosY())) {
        top = GroupTop(true);
    } else {
        const float end = ImGui::GetCursorPosY() - Spacing();
        HairlineAt(end + Px(kGroupGap * 0.5f));
        top = std::round(end + Px(kGroupGap));
    }

    const float is = kIconSmall * u, markX = MarkX(0.0f, is), words = MarkWords(is);
    const float lineH = ImGui::GetTextLineHeight(), hit = std::floor(std::fmax(0.0f, 28.0f * u - lineH) * 0.5f);
    const ImVec2 p = ToScreen(startX, top);
    ImGui::SetCursorPos(ImVec2(startX + markX, top - hit)); // (the target reaches into the gaps above and below the words)
    if (ImGui::InvisibleButton("##Advanced", ImVec2(width - markX, lineH + 2.0f * hit), ImGuiButtonFlags_EnableNav)) {
        open = !open;
        storage->SetBool(key, open);
    }
    const bool hovered = HoverOrFocus();
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // (a quiet disclosure: muted, the light accent on hover; the theme's accent can be a red that reads as an error)
    const ImU32 col = ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kAccentText), Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast)));
    const std::string_view shown = I18n::TrLabel(label);
    const float cy = p.y + lineH * 0.5f, textY = LabelTextY(shown, cy);
    DrawIcon(dl, open ? IconId::ChevronDown : IconId::ChevronRight, ImVec2(p.x + markX, cy - is * 0.5f), is, col);
    const float textX = p.x + words;
    bool cut = DrawFitted(dl, ImVec2(textX, textY), col, shown, width - words);
    std::string all(shown);
    if (summary && *summary && !cut) {
        const std::string tail = std::string("  \xC2\xB7  ") + summary;
        const float sx = textX + ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x;
        const float room = p.x + width - sx;
        all += tail;
        if (room >= ImGui::CalcTextSize("  \xC2\xB7  \xE2\x80\xA6").x) cut = DrawFitted(dl, ImVec2(sx, textY), U32(summaryChanged ? VioletTheme::kAccentText : VioletTheme::kTextMuted), tail, room);
        else cut = true; // too little room for any of it: whole in the tooltip
    }
    if (cut && HoverOrFocus()) FullTextTooltip(all);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    ImGui::SetCursorPos(ImVec2(startX, top + lineH));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    if (open) {
        // the contents keep the card's columns, a row's distance under the header
        ImGui::SetCursorPosY(std::round(top + lineH + Px(kRowGap) - Spacing()));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        g_advancedBody.Mark();
    } else NoteFinish(top + lineH); // (what follows a closed one keeps a row's distance)
    return open;
}

void EndAdvanced() {
    while (!g_focusGroups.empty() && !g_focusGroups.back().advanced) g_focusGroups.pop_back(); // (the groups in it end with it)
    if (!g_focusGroups.empty()) g_focusGroups.pop_back();
}
bool OpensForFocus(ImGuiID key, bool open) { return FocusOpensGroup(ImGui::GetStateStorage(), key, open, true); }

bool AdvancedNode(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kAccent));
    const bool open = ImGui::TreeNode(label);
    ImGui::PopStyleColor();
    return open;
}

bool Slider(const char* label, float* v, float min, float max, const SliderOptions& o) {
    RowDecor d = TakeDecor(label);
    g_lastSliderReset = g_lastCalledOff = false;
    if (!RowVisible(label, o.tooltip)) return false;
    const bool forced = d.changed; // SetNextRowDefault(true): changed beyond the value shown
    d.hasDefault = !std::isnan(o.defaultValue);
    d.changed = d.hasDefault && (forced || std::fabs(*v - o.defaultValue) > std::fmax(std::fabs(max - min) * 1e-4f, 1e-6f));
    const float u = Unit();
    ImGui::PushID(label);
    // While the menu fades for a drag, the dragged slider's row stays fully opaque
    const bool opaque = g_keepActiveOpaque && ImGui::GetActiveID() == ImGui::GetID("##Slider");
    if (opaque) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.0f);
    const float startX = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x, top = RowTop();
    ImGui::SetCursorPos(ImVec2(startX, top));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    static float s_opaqueH = 0.0f; // (the dragged row's height, from the frame before; its ground stays too)
    if (opaque && s_opaqueH > 0.0f) {
        const ImVec2 a = ToScreen(startX - (InIconColumn() ? Px(kIconColumn) : 0.0f) - Px(kSpace2), top - Px(kSpace2) + 1.0f), b = ToScreen(startX + width + Px(kSpace2), top + s_opaqueH + Px(kSpace2) - 1.0f);
        dl->AddRectFilled(a, b, U32(VioletTheme::kCardBg), VioletTheme::kRadiusControl * u);
    }
    const ImVec2 lineP = ImGui::GetCursorScreenPos();
    const float lineH = ImGui::GetTextLineHeight();

    // The value (muted, right-aligned on the label's line; drawn, not an item) and its optional swatch. A translated
    // value text is copied whole (a fixed buffer could cut a UTF-8 character of a long CJK or Greek name in half).
    char number[48];
    std::string amount; // the number in its unit
    if (!o.valueText) {
        std::snprintf(number, sizeof number, o.format ? o.format : "%.2f", *v * o.displayScale + o.displayOffset);
        LocaleDecimal(number);
        if (o.unit) amount = I18n::Trf(o.unit, number);
    }
    const char* value = o.valueText ? T(o.valueText) : o.unit ? amount.c_str() : number;
    const float valueW = ImGui::CalcTextSize(value).x;
    // while dragged, the widest value it showed: the track and the label never move under the pointer
    const ImGuiID sliderId = ImGui::GetID("##Slider");
    if (ImGui::GetActiveID() == sliderId) {
        if (g_dragSlider != sliderId) g_dragSlider = sliderId, g_dragValueW = 0.0f;
        g_dragValueW = std::fmax(g_dragValueW, valueW);
    }
    const float roomW = g_dragSlider == sliderId && ImGui::GetActiveID() == sliderId ? g_dragValueW : valueW;
    // (the value's column, one width for every slider: tracks end at the same place on every page; a longer value only
    // takes more room for itself)
    const float slotW = std::fmax(roomW, ImGui::CalcTextSize("0000 ms").x);
    const IconId icon = o.icon != IconId::None ? o.icon : IconOfRow(label);
    const bool swatch = o.swatch && icon == IconId::None; // (with an icon, the icon takes the colour)
    const float swatchS = swatch ? lineH * 0.7f : 0.0f;
    const float swatchW = swatch ? swatchS + kSpace2 * u : 0.0f;
    const float right = lineP.x + width;
    // Wide rows: the track and its value on the right of the label (InlineControlWidth); narrow ones keep the track
    // under the label with the value on the label's line
    const float ctrlW = InlineControlWidth(width);
    const bool inl = ctrlW > 0.0f;
    const ImVec4 valueRest = Col(VioletTheme::kTextSoft);
    ImU32 valueCol = ImGui::GetColorU32(valueRest);
    auto drawValue = [&](float y, float at) { // at: the value's right edge
        if (swatch)
            dl->AddRectFilled(ImVec2(at - valueW - swatchW, y + (lineH - swatchS) * 0.5f), ImVec2(at - valueW - swatchW + swatchS, y + (lineH + swatchS) * 0.5f),
                              WithStyleAlpha(o.swatch), 3.0f * u);
        dl->AddText(ImVec2(at - valueW, y), valueCol, value);
    };
    const float textRight = inl ? startX + width - ctrlW - kSpace4 * u : startX + width;

    // Label (after the optional icon), the description under it
    float textX = startX;
    textX = RowTextX(startX, icon != IconId::None); // (the icon itself once the row's height is known)
    ImGui::SetCursorPosX(textX);
    LabelInfo li;
    {
        const std::string_view shown = g_rowRaw ? std::string_view(label, VisibleEnd(label) - label) : I18n::TrLabel(label);
        // A label with no description, shorter than the track beside it, is centred on the track (it sat on the row's top
        // with the track centred below it)
        const float labelRight = inl ? textRight : startX + width - roomW - swatchW - kSpace3 * u;
        const LabelFit fit = FitLabel(shown, labelRight - textX, DecorWidth(d), d.badge != nullptr);
        if (inl && (!o.tooltip || !*o.tooltip)) {
            const float labelH = fit.lines * lineH + UnderLabel(fit);
            const float frameH = ImGui::GetFrameHeight();
            if (labelH < frameH) ImGui::SetCursorPosY(top + (frameH - labelH) * 0.5f);
        }
        ImGui::BeginGroup();
        ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
        ImGui::PushTextWrapPos(textX + fit.wrap + 0.5f);
        ImGui::TextWrapped("%.*s", static_cast<int>(shown.size()), shown.data());
        ImGui::PopTextWrapPos();
        li = LastLine(fit, ImGui::GetItemRectMin(), ToScreen(labelRight, 0.0f).x);
        if (fit.under) ImGui::Dummy(ImVec2(0.0f, UnderLabel(fit) - kLineGap * u));
        RowDescription(o.tooltip, textRight);
        ImGui::PopStyleVar();
        ImGui::EndGroup();
    }
    const float textBottom = LocalY(ImGui::GetItemRectMax().y);

    // The stock slider does the input (drag, keyboard, deactivate-after-edit); only its look is replaced
    const bool endLabels = (o.leftLabel || o.rightLabel) && !inl; // (beside the label the description says it, and every track stays on its row's middle)
    float trackW = width, rowBottom = 0.0f;
    if (inl) {
        PushSized(nullptr, kSmallScale);
        const float endH = endLabels ? ImGui::GetFontSize() : 0.0f;
        ImGui::PopFont();
        const float blockH = ImGui::GetFrameHeight() + endH;
        const float rowH = std::fmax(textBottom - top, blockH);
        trackW = std::fmax(ctrlW - slotW - swatchW - kSpace3 * u, 60.0f * u);
        ImGui::SetCursorPos(ImVec2(startX + width - ctrlW - kGrabHalf(), top + (rowH - blockH) * 0.5f));
        trackW += 2.0f * kGrabHalf();
        rowBottom = top + rowH;
    } else {
        // Under the text: the track kStackedTrack below it in an item kStackedHit tall (a full control frame left a gap
        // above the track and a deeper one below it than any other row has)
        ImGui::SetCursorPos(ImVec2(textX - kGrabHalf(), textBottom + (kStackedTrack - 0.5f * kStackedHit) * u)); // (from the words to the edge)
        trackW = startX + width - textX + 2.0f * kGrabHalf();
    }
    const ImGuiCol hidden[] = {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive};
    for (ImGuiCol c : hidden) ImGui::PushStyleColor(c, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (!inl) ImGui::PushStyleVarY(ImGuiStyleVar_FramePadding, std::fmax(0.0f, 0.5f * (kStackedHit * u - ImGui::GetFontSize())));
    ImGui::SetNextItemWidth(trackW);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f); // (the track is drawn by hand: no field around it)
    static float s_pressed = 0.0f; // the value of the press (one drag at a time), and whether the drag changed it
    static bool s_moved = false;
    const float before = *v;
    EndCalledOffDrag(sliderId);
    bool changed = ImGui::SliderFloat("##Slider", v, min, max, "", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopStyleVar(inl ? 1 : 2);
    ImGui::PopStyleColor(IM_COUNTOF(hidden));
    g_lastSliderCommitted = ImGui::IsItemDeactivatedAfterEdit();
    const Drag drag = FollowDrag();
    if (drag == Drag::Began) s_pressed = before, s_moved = false;
    g_lastCalledOff = drag == Drag::CalledOff;
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    if (active) g_sliderActiveFrame = ImGui::GetFrameCount();
    // MarkDefaultsScope (Atmosphere): a drag near the default sits on it (its value amber, fading once off it). Focused, every
    // slider steps with Left / Right (Shift x10) and Home puts its default back
    const bool defaultOnTrack = d.hasDefault && max > min && o.defaultValue >= min && o.defaultValue <= max;
    if (g_lastCalledOff) *v = s_pressed, changed = s_moved;
    else if (g_markDefaults && defaultOnTrack && active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (*v != o.defaultValue && std::fabs(*v - o.defaultValue) <= (max - min) * kSnapShare) *v = o.defaultValue, changed = true;
        if (*v == o.defaultValue) g_snapSlider = sliderId, g_snapTime = ImGui::GetTime();
    }
    if (active && changed) s_moved = true;
    if (!active && ImGui::IsItemFocused() && max > min) {
        const float step = o.step > 0.0f ? o.step : o.format && std::strstr(o.format, ".0f") ? 1.0f / o.displayScale : (max - min) / 100.0f;
        const float steps = ImGui::GetIO().KeyShift ? 10.0f : 1.0f;
        float nv = *v;
        for (const ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight}) {
            ImGui::SetKeyOwner(k, sliderId);
            if (ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, sliderId)) // (on the step's grid from min: 1.034 + 1 % is 1.04)
                nv = min + (std::round((nv - min) / step) + (k == ImGuiKey_LeftArrow || k == ImGuiKey_GamepadDpadLeft ? -steps : steps)) * step;
        }
        ImGui::SetKeyOwner(ImGuiKey_Home, sliderId);
        if (defaultOnTrack && ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, sliderId)) nv = o.defaultValue;
        nv = std::clamp(nv, min, max);
        if (nv != *v) *v = nv, changed = true, g_lastSliderCommitted = true;
    }
    if (g_snapSlider == sliderId) {
        const double since = ImGui::GetTime() - g_snapTime;
        const float k = ReduceMotion() && since > 0.0 ? 0.0f : static_cast<float>(std::clamp(1.0 - since / kSnapFade, 0.0, 1.0));
        if (k > 0.0f) valueCol = ImGui::GetColorU32(ImLerp(valueRest, Col(VioletTheme::kWarning), k));
        else g_snapSlider = 0;
    }
    if (!inl) drawValue(lineP.y, right);

    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float cy = (a.y + b.y) * 0.5f;
    // Same mapping as ImGui's slider: the grab centre travels between half a grab from each end (plus its fixed 2 px
    // padding), so the drawn grab sits exactly where ImGui's hit-tested grab is
    const float grabHalf = kGrabHalf();
    const float x0 = a.x + grabHalf, x1 = b.x - grabHalf;
    const float t = max > min ? std::fmin(std::fmax((*v - min) / (max - min), 0.0f), 1.0f) : 0.0f;
    const float gx = x0 + (x1 - x0) * t;
    const float track = 2.0f * u;
    // a coloured track: its pieces and its round ends meet on whole pixels (between two, the smooth ends and the plain
    // middle differ by one)
    const float thick = std::round(6.0f * u), ya = std::round(cy - 0.5f * thick), yb = ya + thick, end = std::ceil(0.5f * thick), xa = std::round(x0), xb = std::round(x1);
    if (o.hueTrack) {
        // The hue circle over the whole track (red, yellow, green, cyan, blue, magenta, red)
        // softened with a third of grey, as the swatch beside it
        static const ImU32 kHues[7] = {IM_COL32(233, 68, 68, 255), IM_COL32(233, 233, 68, 255), IM_COL32(68, 233, 68, 255), IM_COL32(68, 233, 233, 255),
                                       IM_COL32(68, 68, 233, 255), IM_COL32(233, 68, 233, 255), IM_COL32(233, 68, 68, 255)};
        const auto at = [&](int i) { return std::round(xa + end + (xb - xa - 2.0f * end) * static_cast<float>(i) / 6.0f); };
        for (int i = 0; i < 6; i++) {
            const ImU32 ca = WithStyleAlpha(kHues[i]), cb = WithStyleAlpha(kHues[i + 1]);
            dl->AddRectFilledMultiColor(ImVec2(at(i), ya), ImVec2(at(i + 1), yb), ca, cb, cb, ca);
        }
        dl->AddRectFilled(ImVec2(xa, ya), ImVec2(xa + end, yb), WithStyleAlpha(kHues[0]), end, ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(xb - end, ya), ImVec2(xb, yb), WithStyleAlpha(kHues[6]), end, ImDrawFlags_RoundCornersRight);
    } else if (o.trackFrom && o.trackTo) {
        // A colour gradient over the whole track: one rounded shape, shaded (as the primary button)
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(ImVec2(xa, ya), ImVec2(xb, yb), WithStyleAlpha(IM_COL32_WHITE), end);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(xa, ya), ImVec2(xb, ya), o.trackFrom, o.trackTo);
    } else {
        dl->AddRectFilled(ImVec2(x0, cy - track), ImVec2(x1, cy + track), U32(VioletTheme::kInputBorderHover), track);
        // the fill runs from the left end to the grab, whatever the default is; on a range that crosses zero, from zero
        const float from = min < 0.0f && max > 0.0f ? x0 + (x1 - x0) * (-min / (max - min)) : x0;
        if (std::fabs(gx - from) > 1.0f)
            dl->AddRectFilled(ImVec2(std::fmin(from, gx), cy - track), ImVec2(std::fmax(from, gx), cy + track), U32(VioletTheme::kAccent), track);
    }
    // (only while moved off it: on it the grab covers it, and a greyed grab would show it through)
    if (d.changed && d.hasDefault && max > min) {
        const float td = (o.defaultValue - min) / (max - min);
        if (td >= 0.0f && td <= 1.0f) {
            // (kept inside the track's round ends: at an end it would read as a stray cap)
            const float inset = 2.0f * track;
            const float mx = std::clamp(x0 + (x1 - x0) * td, x0 + inset, x1 - inset);
            // (quiet: a reference point, not a warning)
            dl->AddRectFilled(ImVec2(mx - 1.0f * u, cy - 5.0f * u), ImVec2(mx + 1.0f * u, cy + 5.0f * u), U32(VioletTheme::kTextMuted));
        }
    }
    const float grabR = std::fmax(ImGui::GetStyle().GrabMinSize * 0.5f, 6.0f * u) + (active ? 1.0f : hovered ? 0.5f : 0.0f) * u;
    if (o.hueTrack || (o.trackFrom && o.trackTo)) {
        if (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) // (greyed, the track does not show through it)
            dl->AddCircleFilled(ImVec2(gx, cy), grabR + 1.0f * u, ImGui::ColorConvertFloat4ToU32(Col(VioletTheme::kCardBg, GImGui->DisabledAlphaBackup)));
        dl->AddCircle(ImVec2(gx, cy), grabR + 1.0f * u, WithStyleAlpha(IM_COL32(0, 0, 0, 90)), 0, 1.5f * u); // readable on light colours
        dl->AddCircleFilled(ImVec2(gx, cy), grabR, WithStyleAlpha(IM_COL32_WHITE)); // (on a colour: white in either mode)
    } else { // a knob in the accent, as its fill, with a ring of the card around it; a soft halo while it is held
        const float t = Fade(ImGui::GetID("##Grab"), hovered || active, VioletTheme::kMotionFast), held = Fade(ImGui::GetID("##Held"), active, VioletTheme::kMotionFast);
        if (held > 0.0f) dl->AddCircleFilled(ImVec2(gx, cy), grabR + 6.0f * u * held, U32(VioletTheme::kAccent, 0.22f * held));
        dl->AddCircleFilled(ImVec2(gx, cy), grabR + 2.5f * u, U32(VioletTheme::kCardBg, 1.0f - held));
        dl->AddCircleFilled(ImVec2(gx, cy), grabR + t * u, ImGui::GetColorU32(Mix(Col(VioletTheme::kAccent), Col(VioletTheme::kAccentText), t)));
    }
    if (inl) drawValue(cy - lineH * 0.5f, right); // beside the track, centred on it

    // End labels under the track
    if (endLabels) {
        // Right under the track (the slider frame's own padding is the gap)
        PushSized(nullptr, kSmallScale);
        const float fs = ImGui::GetFontSize();
        // (stacked: just under the grab, inside the item's lower half)
        const float labelY = inl ? b.y : std::floor(cy + std::fmax(ImGui::GetStyle().GrabMinSize * 0.5f, 6.0f * u) + 3.0f * u);
        ImGui::SetCursorScreenPos(ImVec2(a.x, labelY));
        ImGui::Dummy(ImVec2(trackW, fs));
        const ImU32 col = U32(VioletTheme::kTextMuted);
        // Long translations of the two end labels must not run into each other: when both do not fit with a gap,
        // each gets half the track and is cut with "…" (full text on hover)
        const char* left = o.leftLabel ? T(o.leftLabel) : nullptr;
        const char* right = o.rightLabel ? T(o.rightLabel) : nullptr;
        const float leftW = left ? ImGui::CalcTextSize(left).x : 0.0f, rightW = right ? ImGui::CalcTextSize(right).x : 0.0f;
        const float gapW = kSpace3 * u, trackW = x1 - x0; // (under the drawn track's ends)
        const bool crowded = leftW + rightW + (left && right ? gapW : 0.0f) > trackW;
        const float half = left && right ? (trackW - gapW) * 0.5f : trackW;
        if (left) {
            const float maxW = crowded ? half : leftW;
            if (DrawFitted(dl, ImVec2(x0, labelY), col, left, maxW)) FullTextTooltipAt(ImVec2(x0, labelY), maxW, left);
        }
        if (right) {
            std::string cut;
            std::string_view shown = right;
            const bool fitted = crowded && FitText(shown, half, cut);
            if (fitted) shown = cut;
            const ImVec2 at(x1 - ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x, labelY); // right-aligned
            dl->AddText(at, col, shown.data(), shown.data() + shown.size());
            if (fitted) FullTextTooltipAt(at, x1 - at.x, right);
        }
        ImGui::PopFont();
    }
    const ImVec2 dragMin = a, dragMax = b;
    const float bottom = std::fmax(LocalY(ImGui::GetItemRectMax().y), rowBottom);
    // in the icon column, centred on the row (under its label: on the words)
    DrawRowIcon(icon, startX, top, (inl ? bottom : textBottom) - top, o.swatch ? (o.swatch & 255) << 16 | (o.swatch >> 8 & 255) << 8 | (o.swatch >> 16 & 255) : VioletTheme::kTextSoft);
    if (ImGui::GetActiveID() == sliderId) s_opaqueH = bottom - top;
    if (g_lastSliderCommitted) ReportLabel(label, "{} changed");
    const ImVec2 rowMin = ToScreen(startX, top), rowMax(rowMin.x + width, ToScreen(startX, bottom).y);
    // MarkDefaultsScope: a double-click on the row (not on its info icon) puts the default back too
    const bool twice = g_markDefaults && d.hasDefault && d.changed && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                       ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(rowMin, rowMax, false) &&
                       (!ImGui::IsAnyItemHovered() || ImGui::GetHoveredID() == sliderId) && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
    if (Probed(label)) g_sliderProbe.resetMin = g_sliderProbe.resetMax = ImVec2(0.0f, 0.0f);
    if (RowDecorations(d, li, rowMin, rowMax) || twice) {
        *v = o.defaultValue;
        changed = true;
        g_lastSliderCommitted = true; // callers that save on release save now
        g_lastSliderReset = true;
        ReportLabel(label, "{} reset");
    }
    if (Probed(label)) {
        g_sliderProbe.rowMin = rowMin, g_sliderProbe.rowMax = rowMax, g_sliderProbe.trackMin = dragMin, g_sliderProbe.trackMax = dragMax;
        g_sliderProbe.x0 = x0, g_sliderProbe.x1 = x1, g_sliderProbe.min = min, g_sliderProbe.max = max, g_sliderProbe.value = *v, g_sliderProbe.def = o.defaultValue;
        g_sliderProbe.valueColor = valueCol, g_sliderProbe.frame = ImGui::GetFrameCount();
    }
    RowFinish(startX, bottom);
    if (opaque) ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

void ProbeSlider(const char* label) { g_probeLabel = label ? label : "", g_sliderProbe = {}; }
const SliderProbe& ProbedSlider() { return g_sliderProbe; }

bool SliderCommitted() { return g_lastSliderCommitted; }
bool SliderWasReset() { return g_lastSliderReset; }
bool DragCalledOff() { return g_lastCalledOff; }

MarkDefaultsScope::MarkDefaultsScope(const char* resetText) : was_(g_markDefaults), wasText_(g_resetText) {
    g_markDefaults = true;
    g_resetText = resetText;
}
MarkDefaultsScope::~MarkDefaultsScope() { g_markDefaults = was_, g_resetText = wasText_; }

bool SliderPercent(const char* label, float* v, float min, float max, const char* tooltip, float def, IconId icon, const char* valueText) {
    SliderOptions o;
    o.valueText = valueText;
    o.format = "%.0f%%";
    o.displayScale = 100.0f;
    o.tooltip = tooltip;
    o.icon = icon;
    o.defaultValue = def;
    return Slider(label, v, min, max, o);
}

bool SliderFloat(const char* label, float* v, float min, float max, const char* format) {
    SliderOptions o;
    o.format = format;
    return Slider(label, v, min, max, o);
}

// ---- cards ----

// A card's icon on its neutral tile: colour is for what is chosen or on, not for what a card is about
void IconTile(ImDrawList* dl, IconId icon, ImVec2 p, float side, bool muted) {
    const float s = (side > Px(kRowIconBox) + 1.0f ? kIconPage : kIconMedium) * Unit();
    dl->AddRectFilled(p, ImVec2(p.x + side, p.y + side), U32(RestFill()), VioletTheme::kRadiusControl * Unit());
    DrawIcon(dl, icon, ImVec2(p.x + (side - s) * 0.5f, p.y + (side - s) * 0.5f), s, U32(muted ? VioletTheme::kTextMuted : VioletTheme::kText));
}

bool BeginCard(const char* id, bool warning) {
    g_rowCard.clear(), g_rowGroup.clear();
    if (Hidden()) return true; // search: no frame, the rows go straight into the results
    const float u = Unit();
    // a page note right above: kSpace4 apart, as two cards (the row gap alone left them touching)
    if (!InCard() && FollowsNote(ImGui::GetCursorPosY())) ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, kSpace4 * u - 2.0f * Spacing())));
    ImVec4 background = Col(VioletTheme::kCardBg), border = Col(VioletTheme::kCardBorder);
    if (warning) {
        const ImVec4 tint = Col(VioletTheme::kWarning);
        background.x += (tint.x - background.x) * 0.12f;
        background.y += (tint.y - background.y) * 0.12f;
        background.z += (tint.z - background.z) * 0.12f;
        border.x += (tint.x - border.x) * 0.35f;
        border.y += (tint.y - border.y) * 0.35f;
        border.z += (tint.z - border.z) * 0.35f;
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, VioletTheme::kRadiusCard * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(kSpace4), Px(kSpace4)));
    // Wheel scrolling goes on to the page (the card never scrolls itself); the keyboard goes through its rows as through the page's
    const bool visible = ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (const ImGuiID cardId = ImGui::GetCurrentWindow()->ID; std::find(g_cardWindows.begin(), g_cardWindows.end(), cardId) == g_cardWindows.end())
        g_cardWindows.push_back(cardId); // (a note in it is a line of the card)
    // Read by BeginChild; popped at once so popups, tooltips and nested children opened inside keep the theme
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return DrawnForFocus(visible);
}

void EndCard() {
    g_focusGroups.clear(); // (a card's groups end with it)
    g_rowCard.clear(), g_rowGroup.clear(); // (rows after the card are not in it)
    if (Hidden()) return;
    ImGui::EndChild();
    // kSpace4 between cards, the row gap (the spacing after the card and after this dummy make up the rest)
    CardGap();
}
void CardGap() {
    if (!Hidden()) ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, kSpace4 * Unit() - 2.0f * Spacing())));
}

void OpenIconColumn() {
    if (Hidden() || !InCard() || InIconColumn()) return;
    ImGui::Indent(Px(kIconColumn));
    g_columnWindow = ImGui::GetCurrentWindow()->ID, g_columnFrame = ImGui::GetFrameCount();
}

void CardDivider() {
    if (Hidden()) return;
    const float u = Unit();
    // under a header, and in a dialog: from edge to edge, so the header (the buttons) reads as its own band
    const ImGuiWindow* w = ImGui::GetCurrentWindow();
    const bool header = g_headerEnd.At(ImGui::GetCursorPosY()) && InCard(), band = header || (w->Flags & ImGuiWindowFlags_Modal);
    const float lineY = std::round(ImGui::GetCursorPosY() - Spacing() + kSpace4 * u);
    if (band) {
        const float y = std::floor(ToScreen(0.0f, lineY).y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(w->OuterRectClipped.Min, w->OuterRectClipped.Max, false);
        dl->AddRectFilled(ImVec2(w->Pos.x + 1.0f, y), ImVec2(w->Pos.x + w->Size.x - 1.0f, y + 1.0f), DividerColor());
        dl->PopClipRect();
    } else HairlineAt(lineY);
    if (header && g_headerIcon) OpenIconColumn();
    ImGui::SetCursorPosY(std::round(lineY + 1.0f + kSpace4 * u) - Spacing());
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_cardBody.Mark();
}

bool CardHeader(IconId icon, const char* title, const char* subtitle, const char* tooltip, bool* toggle, bool toggleEnabled, HeaderExtra* extra,
                const char* chip) {
    if (extra) {
        extra->clicked = false;
        extra->held = false;
    }
    const bool raw = std::exchange(g_nextRaw, false); // SetNextRowUntranslated: the title is a name (a style's)
    { // (the title names the card in the crumbs of its rows)
        const std::string_view shown = raw ? std::string_view(title) : I18n::TrLabel(title);
        g_rowCard.assign(shown.data(), shown.size()), g_rowGroup.clear();
    }
    if (Hidden()) {
        // Search: a header with a switch is a searchable row (title + subtitle); anything else draws nothing
        if (!toggle) return false;
        g_nextRaw = raw;
        ImGui::BeginDisabled(!toggleEnabled);
        const bool clicked = SwitchRow(title, toggle, subtitle, {}, icon);
        ImGui::EndDisabled();
        return clicked;
    }
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX();
    const float startY = ImGui::GetCursorPosY();
    const ImVec2 rowScreen = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 toggleSize = ToggleSwitchSize();
    const float tile = icon != IconId::None ? Px(kRowIconBox) : 0.0f, textX = startX + (tile > 0.0f ? Px(kIconColumn) : 0.0f);
    const float bs = Px(VioletTheme::kControlCompact); // header icon buttons

    // The right cluster, laid out from the right edge: [chip] [hold] [before / after] [badge] [switch]
    float x = startX + width;
    float toggleX = 0.0f, badgeX = 0.0f, extraX = 0.0f, holdX = 0.0f, chipX = 0.0f;
    const bool hasBadge = extra && extra->badge && *extra->badge;
    const ImVec2 badgeSize = hasBadge ? ChipSize(extra->badge) : ImVec2(0.0f, 0.0f);
    if (toggle) {
        toggleX = x - toggleSize.x;
        x = toggleX - kSpace3 * u;
    }
    if (hasBadge) {
        badgeX = x - badgeSize.x;
        x = badgeX - kSpace2 * u;
    }
    const bool hasExtra = extra && extra->value;
    if (hasExtra) {
        extraX = x - bs;
        x = extraX - kSpace1 * u;
    }
    const bool hasHold = extra && extra->holdIcon != IconId::None;
    if (hasHold) {
        holdX = x - bs;
        x = holdX - kSpace1 * u;
    }
    const ImVec2 chipSize = chip && *chip ? ChipSize(chip) : ImVec2(0.0f, 0.0f);
    if (chipSize.x > 0.0f) {
        chipX = x - chipSize.x;
        x = chipX - kSpace2 * u;
    }
    const float rightW = startX + width - x;

    // (the block's height first: a header shorter than its tile centres its words on it)
    const float wrapW = std::fmax(startX + width - rightW, textX + 60.0f * u) - textX;
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    float textH = ImGui::CalcTextSize(raw ? title : T(title), nullptr, false, wrapW).y;
    ImGui::PopFont();
    float lineW = wrapW;
    if (subtitle && *subtitle) {
        PushSized(nullptr, kSmallScale);
        lineW = EvenWrap(T(subtitle), wrapW);
        textH += kLineGap * u + ImGui::CalcTextSize(T(subtitle), nullptr, false, lineW).y;
        ImGui::PopFont();
    }
    if (tile > 0.0f)
        IconTile(ImGui::GetWindowDrawList(), icon, ImVec2(rowScreen.x, rowScreen.y + std::round(std::fmax(0.0f, (textH - tile) * 0.5f))), tile, toggle && !(*toggle && toggleEnabled));
    ImGui::SetCursorPos(ImVec2(textX, std::round(startY + std::fmax(0.0f, (tile - textH) * 0.5f))));
    ImGui::BeginGroup();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
    // Title and subtitle wrap short of the right cluster (switch, badges, chips), so a long translated title takes a
    // second line instead of running under the switch
    const float textWrapX = textX + wrapW;
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    ImGui::PushTextWrapPos(textWrapX);
    ImGui::TextUnformatted(raw ? title : T(title));
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    if (subtitle && *subtitle) {
        PushSized(nullptr, kSmallScale);
        ImGui::PushTextWrapPos(textX + lineW + 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, Col(extra && extra->subtitleAccent ? VioletTheme::kAccentText : VioletTheme::kTextMuted));
        ImGui::TextWrapped("%s", T(subtitle));
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
    }
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    Tooltip(tooltip);
    const float rowH = std::fmax(tile, textH);

    if (chipSize.x > 0.0f) {
        ImGui::SetCursorPos(ImVec2(chipX, std::round(startY + std::fmax(0.0f, (rowH - chipSize.y) * 0.5f))));
        ChipImpl(chip, VioletTheme::kTextMuted);
        Tooltip(extra && extra->chipTooltip ? extra->chipTooltip : kCostChipTooltip);
    }
    if (hasBadge) {
        ImGui::SetCursorPos(ImVec2(badgeX, std::round(startY + std::fmax(0.0f, (rowH - badgeSize.y) * 0.5f))));
        ChipImpl(extra->badge, VioletTheme::kWarning);
        Tooltip(extra->badgeTooltip);
    }
    if (hasHold) {
        ImGui::SetCursorPos(ImVec2(holdX, std::round(startY + std::fmax(0.0f, (rowH - bs) * 0.5f))));
        ImGui::BeginDisabled(!extra->enabled);
        IconButtonImpl("##HeaderHold", extra->holdIcon, extra->holdTooltip, false, VioletTheme::kControlCompact);
        extra->held = extra->enabled && ImGui::IsItemActive();
        ImGui::EndDisabled();
    }
    if (hasExtra) {
        ImGui::SetCursorPos(ImVec2(extraX, std::round(startY + std::fmax(0.0f, (rowH - bs) * 0.5f))));
        ImGui::BeginDisabled(!extra->enabled);
        extra->clicked = IconButtonImpl("##HeaderExtra", *extra->value ? extra->iconOn : extra->iconOff, extra->tooltip, *extra->value, VioletTheme::kControlCompact);
        if (extra->clicked) *extra->value = !*extra->value, NoteMenuAnchor(); // (a menu it opens hangs from it)
        ImGui::EndDisabled();
    }

    bool clicked = false;
    if (toggle) {
        ImGui::SetCursorPos(ImVec2(toggleX, std::round(startY + std::fmax(0.0f, (rowH - toggleSize.y) * 0.5f))));
        ImGui::BeginDisabled(!toggleEnabled);
        clicked = ToggleSwitch("##Enabled", toggle);
        ImGui::EndDisabled();
        Tooltip(tooltip);
        if (clicked) ReportLabel(title, *toggle ? "{} turned on" : "{} turned off");
    }
    if (toggle && IsFocusRow(title)) g_lastRowTop = startY, FocusPulse(startX, startY + rowH); // (a search result: its switch)
    // The next item starts below the whole header
    ImGui::SetCursorPos(ImVec2(startX, startY + rowH));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_headerIcon = tile > 0.0f;
    g_headerEnd.Mark();
    return clicked;
}

int CardStatusHeader(IconId icon, const char* title, const char* status, unsigned statusRgb, bool dot, const char* link, const char* action,
                     IconId actionIcon, ButtonKind kind, bool actionEnabled, const char* chip, const char* chipTip) {
    if (Hidden()) return 0;
    const float u = Unit();
    const ControlSizeScope size(ControlSize::Compact);
    const float startX = ImGui::GetCursorPosX();
    const float startY = ImGui::GetCursorPosY();
    const ImVec2 rowScreen = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float tile = Px(kRowIconBox), textX = startX + Px(kIconColumn);
    const float bw = action ? ButtonWidth(action, actionIcon != IconId::None) : 0.0f;
    // the button drops under the text when the text column would get narrower than 120 units, as a control row's
    const bool below = action && startX + width - bw - kSpace3 * u - textX < 120.0f * u;
    const float wrapX = action && !below ? startX + width - bw - kSpace3 * u : startX + width;
    int result = 0;
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    float wordsH = ImGui::CalcTextSize(T(title), nullptr, false, wrapX - textX).y;
    ImGui::PopFont();
    PushSized(nullptr, kSmallScale);
    const float statusX = textX + (dot ? 8.0f * u + VioletTheme::kControlIconGap * u : 0.0f), statusW = status && *status ? EvenWrap(status, wrapX - statusX) : 0.0f;
    if (status && *status) wordsH += kLineGap * u + ImGui::CalcTextSize(status, nullptr, false, statusW).y;
    ImGui::PopFont();
    IconTile(ImGui::GetWindowDrawList(), icon, ImVec2(rowScreen.x, rowScreen.y + std::round(std::fmax(0.0f, (wordsH - tile) * 0.5f))), tile, false);
    ImGui::SetCursorPos(ImVec2(textX, std::round(startY + std::fmax(0.0f, (tile - wordsH) * 0.5f))));
    ImGui::BeginGroup();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
    PushSized(VioletTheme::BoldFont(), kCardTitleScale);
    ImGui::PushTextWrapPos(wrapX);
    ImGui::TextUnformatted(T(title));
    ImGui::PopTextWrapPos();
    const float titleH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    if (chip) {
        const ImVec2 cs = ChipSize(chip), at(ImGui::GetItemRectMax().x + kSpace2 * u, ImGui::GetItemRectMin().y + std::round((titleH - cs.y) * 0.5f));
        if (at.x + cs.x <= ToScreen(wrapX, 0.0f).x && ImGui::GetItemRectSize().y < titleH * 1.5f) {
            BadgeChip(ImGui::GetWindowDrawList(), at, chip);
            if (chipTip && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(at, ImVec2(at.x + cs.x, at.y + cs.y))) ShowTooltip(chipTip);
        }
    }
    if (status && *status) {
        PushSized(nullptr, kSmallScale);
        const float r = 4.0f * u, lineH = ImGui::GetTextLineHeight();
        if (dot) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + lineH * 0.5f), r, U32(statusRgb));
            ImGui::Dummy(ImVec2(2.0f * r, lineH));
            ImGui::SameLine(0.0f, VioletTheme::kControlIconGap * u);
        }
        ImGui::PushTextWrapPos(statusX + statusW + 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, InkOf(statusRgb));
        ImGui::TextWrapped("%s", status);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        if (link && *link) {
            // a text link after the status, or on its own line when it does not fit there
            const char* shown = T(link);
            const ImVec2 ls = ImGui::CalcTextSize(shown);
            const float lineEnd = ImGui::GetItemRectMax().x;
            const bool oneLine = ImGui::GetItemRectSize().y < lineH * 1.5f;
            if (oneLine && lineEnd + kSpace2 * u + ls.x <= ImGui::GetWindowPos().x - ImGui::GetScrollX() + wrapX)
                ImGui::SameLine(0.0f, kSpace2 * u);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##HeaderLink", ls, ImGuiButtonFlags_EnableNav)) result = 2;
            const bool hovered = ImGui::IsItemHovered();
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 col = hovered ? U32(VioletTheme::kAccentText) : U32(VioletTheme::kAccent);
            dl->AddText(p, col, shown);
            dl->AddLine(ImVec2(p.x, p.y + ls.y), ImVec2(p.x + ls.x, p.y + ls.y), col, 1.0f);
            ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
        }
        ImGui::PopFont();
    }
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    const float textH = std::fmax(tile, ImGui::GetItemRectMax().y - rowScreen.y);
    float rowH = textH;
    if (action) {
        const float fh = ImGui::GetFrameHeight();
        const float y = std::round(below ? startY + textH + kSpace2 * u : startY + std::fmax(0.0f, (textH - fh) * 0.5f));
        ImGui::SetCursorPos(ImVec2(below ? textX : startX + width - bw, y));
        ImGui::BeginDisabled(!actionEnabled);
        if (DrawButton(action, actionIcon, nullptr, kind, 0.0f)) result = 1;
        ImGui::EndDisabled();
        rowH = std::fmax(rowH, y + fh - startY);
    }
    ImGui::SetCursorPos(ImVec2(startX, startY + rowH));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    g_headerIcon = true;
    g_headerEnd.Mark();
    return result;
}

bool OverviewRow(const char* id, IconId icon, const char* name, const char* phrase, const char* tooltip, bool* on, bool enabled, const char* rightText,
                 bool* nameClicked, const char* chip, const char* summary, bool attention) {
    if (nameClicked) *nameClicked = false;
    if (Hidden()) return false;
    const float u = Unit();
    ImGui::PushID(id);
    const float top = RowTop(); // (before the icon: the line between two rows starts at the words)
    float startX = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x;
    if (InIconColumn()) startX -= Px(kIconColumn), width += Px(kIconColumn); // (its icon stands in the column)
    const ImVec2 sw = ToggleSwitchSize();
    const ImVec2 pill = rightText ? PillSize(rightText, false) : ImVec2(0.0f, 0.0f);
    const ImVec2 rightSize = on ? sw : pill;
    const ImVec2 chipSize = chip && *chip ? ChipSize(chip) : ImVec2(0.0f, 0.0f);
    const float chipW = chipSize.x > 0.0f ? chipSize.x + kSpace2 * u : 0.0f;
    const float iconBox = Px(kRowIconBox);
    const float textX = startX + Px(kIconColumn);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::SetCursorPos(ImVec2(startX, top));
    const ImVec2 rowScreen = ImGui::GetCursorScreenPos();
    ImGui::SetCursorPos(ImVec2(textX, top));
    ImGui::BeginGroup();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, 2.0f * u);
    // The name is a link to the feature's page
    const ImVec2 np = ImGui::GetCursorScreenPos();
    const float nameWidth = std::fmax(20.0f * u, startX + width - rightSize.x - chipW - kSpace3 * u - textX);
    const ImVec2 ns = ImGui::CalcTextSize(T(name), nullptr, false, nameWidth);
    const bool clicked = ImGui::InvisibleButton("##Name", ns, ImGuiButtonFlags_EnableNav);
    const bool hovered = ImGui::IsItemHovered();
    const ImU32 nameCol = hovered ? U32(VioletTheme::kAccentText) : U32(VioletTheme::kText);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), np, nameCol, T(name), nullptr, nameWidth);
    if (hovered) dl->AddLine(ImVec2(np.x, np.y + ns.y), ImVec2(np.x + ns.x, np.y + ns.y), nameCol, 1.0f);
    Tooltip(tooltip);
    if (nameClicked) *nameClicked = clicked;
    RowDescription(phrase, startX + width - rightSize.x - chipW - kSpace3 * u);
    if (summary && *summary) {
        ImGui::PushStyleColor(ImGuiCol_Text, Col(attention ? VioletTheme::kWarning : VioletTheme::kTextMuted));
        ImGui::PushTextWrapPos(startX + width - rightSize.x - chipW - kSpace3 * u);
        ImGui::TextUnformatted(T(summary));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    const float rowH = std::fmax(ImGui::GetItemRectMax().y - rowScreen.y, rightSize.y);
    const float is = kIconMedium * u;
    // (muted while its switch is off, as the Overview's Effects rows and the card headers)
    DrawIcon(dl, icon, ImVec2(rowScreen.x + (iconBox - is) * 0.5f, rowScreen.y + (rowH - is) * 0.5f), is,
             U32(on && !*on ? VioletTheme::kTextMuted : VioletTheme::kTextSoft));

    if (chipSize.x > 0.0f) {
        ImGui::SetCursorPos(ImVec2(startX + width - rightSize.x - chipW, top + (rowH - chipSize.y) * 0.5f));
        ChipImpl(chip, VioletTheme::kTextMuted);
        Tooltip(kCostChipTooltip);
    }
    bool toggled = false;
    if (on) {
        ImGui::SetCursorPos(ImVec2(startX + width - sw.x, top + (rowH - sw.y) * 0.5f));
        ImGui::BeginDisabled(!enabled);
        toggled = ToggleSwitch("##On", on);
        ImGui::EndDisabled();
        Tooltip(tooltip);
        if (toggled) ReportLabel(name, *on ? "{} turned on" : "{} turned off");
    } else if (rightText) {
        ImGui::SetCursorPos(ImVec2(startX + width - pill.x, top + (rowH - pill.y) * 0.5f));
        Pill(rightText, false);
        Tooltip(tooltip);
    }
    RowFinish(startX, top + rowH);
    ImGui::PopID();
    return toggled;
}

// The words' room in a tile `width` wide (in pixels), with a switch or a chevron at its end
static float FeatureTileRoom(float width, bool switched) {
    const float u = Unit();
    return width - 2.0f * Px(kSpace4) - Px(kRowIconBox) - Px(kSpace3) - (switched ? ToggleSwitchSize().x + kSpace3 * u : Px(VioletTheme::kControlCompact) + kSpace1 * u);
}
bool FeatureTileWraps(const char* detail, bool switched, float width) {
    PushSized(nullptr, kSmallScale);
    const bool wraps = ImGui::CalcTextSize(detail).x > FeatureTileRoom(TileWidth(width), switched);
    ImGui::PopFont();
    return wraps;
}

bool FeatureTile(const char* id, IconId icon, const char* name, const char* detail, bool* on, bool enabled, bool attention, float width, bool* opened, bool tall) {
    if (opened) *opened = false;
    if (Hidden()) return false;
    width = TileWidth(width);
    const float u = Unit(), h = Px(tall ? kTileTallH : kTileH), pad = Px(kSpace4), tile = Px(kRowIconBox);
    const ImVec2 sw = ToggleSwitchSize();
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + width, p.y + h);
    ImGui::SetNextItemAllowOverlap(); // (the switch lies on it)
    ImGui::BeginDisabled(!opened && !enabled);
    const bool pressed = ImGui::InvisibleButton("##Tile", ImVec2(width, h), opened ? ImGuiButtonFlags_EnableNav : ImGuiButtonFlags_None);
    ImGui::EndDisabled();
    if (opened) *opened = pressed;
    const ImGuiID key = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered(), lit = on && *on;
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const ImRect item = ImGui::GetCurrentContext()->LastItemData.Rect;
    const bool held = ImGui::IsItemActive();
    const float over = Fade(key, hovered, VioletTheme::kMotionFast), t = Fade(key + 1, lit, VioletTheme::kMotionBase);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = VioletTheme::kRadiusCard * u;
    dl->AddRectFilled(p, q, ImGui::GetColorU32(TileFill(VioletTheme::kCardBg, over, held)), r);
    ImGui::RenderNavCursor(item, key);
    dl->AddRect(p, q, ImGui::GetColorU32(Mix(Col(VioletTheme::kCardBorder), Col(VioletTheme::kInputBorderHover), over)), r, 0, 1.0f);
    // the icon's tile takes the accent while the page is on
    const ImVec2 a(p.x + pad, p.y + std::round((h - tile) * 0.5f));
    const float is = kIconMedium * u;
    dl->AddRectFilled(a, ImVec2(a.x + tile, a.y + tile), ImGui::GetColorU32(Mix(Col(VioletTheme::kFieldBg), Col(VioletTheme::kAccentSoft), t)), VioletTheme::kRadiusControl * u);
    DrawIcon(dl, icon, ImVec2(a.x + (tile - is) * 0.5f, a.y + (tile - is) * 0.5f), is,
             ImGui::GetColorU32(Mix(Col(on ? VioletTheme::kTextMuted : VioletTheme::kTextSoft), Col(VioletTheme::kAccentText), t)));
    const float end = Px(VioletTheme::kControlCompact), x = a.x + tile + Px(kSpace3), right = x + FeatureTileRoom(width, on != nullptr);
    // the state on one line, else on two; past that it ends with "…"
    PushSized(nullptr, kSmallScale);
    const float wrap = std::fmax(right - x, 8.0f * u), smallH = ImGui::GetTextLineHeight();
    std::string shown = detail;
    bool cut = false;
    while (ImGui::CalcTextSize(shown.c_str(), nullptr, false, wrap).y > smallH * 2.5f && shown.size() > 8) {
        if (cut) shown.resize(shown.size() - 3); // (the "…" of the last try)
        do shown.pop_back();
        while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80);
        if (!shown.empty() && static_cast<unsigned char>(shown.back()) >= 0xC0) shown.pop_back(); // (a character's first byte)
        while (!shown.empty() && shown.back() == ' ') shown.pop_back();
        shown += "\xE2\x80\xA6", cut = true;
    }
    const float detailH = ImGui::CalcTextSize(shown.c_str(), nullptr, false, wrap).y;
    float even = EvenWrap(shown.c_str(), wrap); // (the tile has room for two lines)
    if (ImGui::CalcTextSize(shown.c_str(), nullptr, false, even).y > detailH + 0.5f) even = wrap;
    ImGui::PopFont();
    const float lineH = ImGui::GetTextLineHeight(), y = p.y + std::round((h - lineH - kLineGap * u - detailH) * 0.5f);
    cut = DrawFitted(dl, ImVec2(x, y), U32(VioletTheme::kText), T(name), right - x) || cut;
    PushSized(nullptr, kSmallScale);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y + lineH + kLineGap * u), U32(attention ? VioletTheme::kWarning : VioletTheme::kTextMuted), shown.c_str(), nullptr, even);
    ImGui::PopFont();
    if (cut && HoverOrFocus()) FullTextTooltip(std::string(T(name)) + "\n" + detail);
    bool toggled = false;
    if (on) {
        ImGui::SetCursorScreenPos(ImVec2(q.x - pad - sw.x, p.y + std::round((h - sw.y) * 0.5f)));
        ImGui::BeginDisabled(!enabled);
        toggled = ToggleSwitch("##On", on);
        ImGui::EndDisabled();
        if (!toggled && !opened && pressed) *on = !*on, toggled = true;
        if (toggled) ReportLabel(name, *on ? "{} turned on" : "{} turned off");
    } else {
        const float c = kIconSmall * u;
        DrawIcon(dl, IconId::ChevronRight, ImVec2(q.x - pad - (end + c) * 0.5f, p.y + (h - c) * 0.5f), c, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over)));
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(width, h)); // (the tile is the line's item, for SameLine)
    return toggled;
}

// `text` in one line of `width`, or in two of one length; what two do not hold ends in "…" (then true)
static bool InTwoLines(const std::string& text, float width, std::string& first, std::string& second) {
    second.clear();
    if (ImGui::CalcTextSize(text.c_str()).x <= width + 0.5f) { first = text; return false; }
    const char* const begin = text.c_str(), *const end = begin + text.size();
    const bool longer = ImGui::CalcTextSize(begin, end, false, width).y > 2.0f * ImGui::GetTextLineHeight() + 1.0f;
    const char* next = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), begin, end, longer ? width : EvenWrap(begin, width));
    first.assign(begin, next);
    while (next < end && *next == ' ') ++next;
    if (FitText(std::string_view(next, static_cast<size_t>(end - next)), width, second)) return true;
    second.assign(next, end);
    return false;
}

bool NavRow(const char* id, IconId icon, const char* name, const char* line, const char* changed, bool link, const char* tooltip, const char* changedTip,
            bool changedLine, IconId end) {
    if (Hidden()) return false;
    const float u = Unit();
    ImGui::PushID(id);
    const bool hasIcon = icon != IconId::None, hasChange = changed && *changed;
    const float top = ListRowTop(hasIcon);
    float startX = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x;
    if (InIconColumn()) startX -= Px(kIconColumn), width += Px(kIconColumn); // (its icon stands in the column)
    const float iconBox = Px(kRowIconBox), chev = kIconSmall * u, endBox = Px(VioletTheme::kControlCompact);
    const float lineH = ImGui::GetTextLineHeight(), smallH = SmallLineHeight(), textW = std::fmax(width - (hasIcon ? Px(kIconColumn) : 0.0f) - (link ? endBox + kSpace1 * u : 0.0f), 8.0f * u);
    const bool hasLine = (line && *line) || (hasChange && changedLine), told = hasChange && changedLine; // (told: "Changed · <what>")
    const std::string words = told ? std::string(T("Changed")) + " \xC2\xB7 " + changed : hasLine ? T(line) : "";
    const char* shown = T(name);
    const float dotW = hasChange ? kSpace3 * u : 0.0f;
    std::string name1, name2, first = words, second; // (the name and the line, each over two where one is too short)
    bool cut = InTwoLines(shown, textW - dotW, name1, name2);
    if (hasLine) {
        PushSized(nullptr, kSmallScale);
        cut = InTwoLines(words, textW, first, second) || cut;
        ImGui::PopFont();
    }
    const float nameH = name2.empty() ? lineH : 2.0f * lineH;
    const float textH = nameH + (hasLine ? kLineGap * u + smallH : 0.0f) + (second.empty() ? 0.0f : smallH), h = std::round(std::fmax(textH, kIconMedium * u));
    ImGui::SetCursorPos(ImVec2(startX, top));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = false;
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its ring is the row's light, below)
    if (link) clicked = ImGui::InvisibleButton("##Nav", ImVec2(width, h), ImGuiButtonFlags_EnableNav);
    else ImGui::Dummy(ImVec2(width, h)); // (nothing to open: no light, no focus)
    ImGui::PopStyleColor();
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && link) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over = link ? Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast) : 0.0f;
    g_rowStill = !link, g_rowHeld = link && ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (link) { // (the ring around the row's light)
        ImRect ring = ImGui::GetCurrentContext()->LastItemData.Rect;
        ring.Expand(ImVec2(kSpace1 * u, kSpace1 * u));
        ImGui::RenderNavCursor(ring, ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
    }
    if (hasIcon) {
        const float is = kIconMedium * u;
        DrawIcon(dl, icon, ImVec2(p.x + (iconBox - is) * 0.5f, p.y + (h - is) * 0.5f), is, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextSoft), Col(VioletTheme::kText), over)));
    }
    if (link) DrawIcon(dl, end, ImVec2(p.x + width - (endBox + chev) * 0.5f, p.y + (h - chev) * 0.5f), chev, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextMuted), Col(VioletTheme::kText), over)));
    const float x = p.x + (hasIcon ? Px(kIconColumn) : 0.0f), y = p.y + std::round((h - textH) * 0.5f);
    dl->AddText(ImVec2(x, y), U32(VioletTheme::kText), name1.c_str());
    if (!name2.empty()) dl->AddText(ImVec2(x, y + lineH), U32(VioletTheme::kText), name2.c_str());
    if (hasChange) {
        const ImVec2 c(x + ImGui::CalcTextSize((name2.empty() ? name1 : name2).c_str()).x + 9.0f * u, y + nameH - lineH * 0.5f);
        dl->AddCircleFilled(c, 3.0f * u, U32(VioletTheme::kAccentText));
        if (ImGui::IsMouseHoveringRect(ImVec2(c.x - 6.0f * u, c.y - 6.0f * u), ImVec2(c.x + 6.0f * u, c.y + 6.0f * u)) && hovered) ShowTooltip(changedTip);
    }
    std::string full = shown;
    if (hasLine) {
        PushSized(nullptr, kSmallScale);
        const float ly = y + nameH + kLineGap * u;
        const size_t word = told ? std::min(std::strlen(T("Changed")), first.size()) : 0; // ("Changed" in the light accent)
        const char* const from = first.c_str();
        if (word) dl->AddText(ImVec2(x, ly), U32(VioletTheme::kAccentText), from, from + word);
        dl->AddText(ImVec2(x + ImGui::CalcTextSize(from, from + word).x, ly), U32(VioletTheme::kTextMuted), from + word);
        if (!second.empty()) dl->AddText(ImVec2(x, ly + smallH), U32(VioletTheme::kTextMuted), second.c_str());
        full += "\n" + words;
        ImGui::PopFont();
    }
    if (cut && (link ? HoverOrFocus() : ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))) FullTextTooltip(full);
    else if (link) Tooltip(tooltip); // (before RowFinish: its Dummy would be the item asked)
    g_rowFocused = IsFocusRow(name);
    RowFinish(startX, top + h);
    ImGui::PopID();
    return clicked;
}

// The drill-in header's buttons: one soft square each (a quiet fill and outline, the accent on hover, deeper while held
// or on), the icon centred. True on a click; *held while the mouse button is down on it
bool HeaderSquare(const char* id, IconId icon, const char* tooltip, bool on, bool* held, float sideUnits) {
    const bool large = sideUnits > kHeaderButton; // (in the place of a page's tile)
    const float u = Unit(), side = Px(sideUnits), r = (large ? VioletTheme::kRadiusCard : VioletTheme::kRadiusControl) * u, is = (large ? kIconPage : kIconMedium) * u;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + side, p.y + side);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(side, side), ImGuiButtonFlags_EnableNav);
    if (clicked) NoteMenuAnchor(); // (a menu it opens hangs from it)
    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    const bool hovered = (ImGui::IsItemHovered() || MenuOpenFromLastItem()) && !disabled, down = ImGui::IsItemActive() && !disabled;
    if (held) *held = down;
    if (!down) Tooltip(tooltip); // (pressed, it only shows what it does)
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float over = Fade(ImGui::GetItemID(), hovered || down, VioletTheme::kMotionFast);
    const bool lit = down || on;
    dl->AddRectFilled(p, q, lit ? U32(VioletTheme::kAccentSoft) : ImGui::GetColorU32(Mix(Col(VioletTheme::kFieldBg), Col(VioletTheme::kSelectedBg), over)), r);
    dl->AddRect(p, q, lit ? U32(VioletTheme::kAccentLine) : ImGui::GetColorU32(Mix(Col(VioletTheme::kInputBorder), Col(VioletTheme::kInputBorderHover), over)), r, 0, 1.0f);
    DrawIcon(dl, icon, ImVec2(p.x + (side - is) * 0.5f, p.y + (side - is) * 0.5f), is,
             ImGui::GetColorU32(ImGui::GetColorU32(lit ? Col(VioletTheme::kAccentText) : Mix(Col(VioletTheme::kTextSoft), Col(VioletTheme::kText), over)), disabled ? 0.4f : 1.0f));
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

int BreadcrumbHeader(const char* const* parents, int count, const char* page, const char* subtitle, HeaderExtra* extra, float reserve) {
    if (extra) extra->clicked = extra->held = false;
    if (Hidden()) return -1;
    const float u = Unit();
    const float startX = ImGui::GetCursorPosX(), startY = ImGui::GetCursorPosY();
    const float width = ImGui::GetContentRegionAvail().x;
    PushSized(VioletTheme::BoldFont(), kPageTitleScale);
    const float titleH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    // the buttons: back on the left, hold and the extra on the right, all the same square; the right-most ends on the
    // content's right edge (the cards' edge), kSpace2 between them, kSpace3 at least between the text and them
    const float side = Px(kHeaderButton), gapB = Px(kSpace2), back = Px(kPageTile);
    float x = startX + width, extraX = 0.0f, holdX = 0.0f;
    const bool hasExtra = extra && extra->value, hasHold = extra && extra->holdIcon != IconId::None;
    if (hasExtra) { extraX = x - side; x = extraX - gapB; }
    if (hasHold) { holdX = x - side; x = holdX - gapB; }
    const float clusterRight = ((hasExtra || hasHold) ? x + gapB - kSpace3 * u : startX + width) - reserve;
    int result = -1;
    const float mark = count <= 0 && g_pageIcon != IconId::None ? Px(kPageMark) : 0.0f;
    const float titleX = startX + (count > 0 ? Px(kPageMark) : mark); // (the back button takes the page's tile's place; no parents: the places column leads back)
    const float pageRoom = std::fmax(clusterRight - titleX, 8.0f * u);
    // a title wider than its room wraps at its spaces (its words all fit; Chinese, Japanese and Korean at any character),
    // else it is cut with "…"
    PushSized(VioletTheme::BoldFont(), kPageTitleScale);
    const ImVec2 wrapped = ImGui::CalcTextSize(page, nullptr, false, pageRoom);
    const bool wrap = ImGui::CalcTextSize(page).x > pageRoom && (std::strchr(page, ' ') || static_cast<unsigned char>(page[0]) >= 0xE3) && wrapped.x <= pageRoom;
    ImGui::PopFont();
    const float titleBlockH = wrap ? wrapped.y : titleH;
    const bool hasSub = subtitle && *subtitle && !g_lowWindow;
    const float subH = hasSub ? ImGui::CalcTextSize(T(subtitle), nullptr, false, std::fmax(clusterRight - titleX, 1.0f)).y : 0.0f;
    const float blockH = titleBlockH + (hasSub ? kLineGap * u + subH : 0.0f);
    // every button and the text block centred on the header's middle
    const float headH = std::round(std::fmax(count > 0 || mark > 0.0f ? back : side, blockH)), buttonY = std::round(startY + (headH - side) * 0.5f);
    const float titleY = std::round(startY + (headH - blockH) * 0.5f);
    if (mark > 0.0f) PageMark(ToScreen(startX, startY), headH);
    ImGui::SetCursorPos(ImVec2(startX, std::round(startY + (headH - back) * 0.5f)));
    if (count > 0) {
        g_pageIcon = IconId::None;
        if (HeaderSquare("##Back", IconId::ArrowLeft, nullptr, false, nullptr, kPageTile)) result = count - 1;
        Tooltip(I18n::Trf("Back to {} (Esc)", parents[count - 1]).c_str());
    }
    g_probe.back = ToProbe(ImGui::GetCurrentContext()->LastItemData.Rect);
    g_probe.hasHold = hasHold, g_probe.hasMore = hasExtra;
    g_probe.contentRight = ToScreen(startX + width, 0.0f).x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    PushSized(VioletTheme::BoldFont(), kPageTitleScale);
    const ImVec2 pp = ToScreen(titleX, titleY);
    if (wrap) dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pp, U32(VioletTheme::kText), page, nullptr, pageRoom);
    else if (DrawFitted(dl, pp, U32(VioletTheme::kText), page, pageRoom)) FullTextTooltipAt(pp, pageRoom, page);
    g_probe.title = {pp, ImVec2(pp.x + std::fmin(wrapped.x, pageRoom), pp.y + titleBlockH)};
    ImGui::PopFont();
    g_probe.block = {pp, ImVec2(pp.x + std::fmax(clusterRight - titleX, 1.0f), pp.y + blockH)};
    if (hasHold) {
        ImGui::SetCursorPos(ImVec2(holdX, buttonY));
        ImGui::BeginDisabled(!extra->enabled || !extra->holdEnabled);
        bool held = false;
        HeaderSquare("##PageHold", extra->holdIcon, extra->holdTooltip, false, &held);
        g_probe.hold = ToProbe(ImGui::GetCurrentContext()->LastItemData.Rect);
        extra->held = extra->enabled && extra->holdEnabled && held;
        ImGui::EndDisabled();
    }
    if (hasExtra) {
        ImGui::SetCursorPos(ImVec2(extraX, buttonY));
        ImGui::BeginDisabled(!extra->enabled);
        extra->clicked = HeaderSquare("##PageExtra", *extra->value ? extra->iconOn : extra->iconOff, extra->tooltip, *extra->value);
        g_probe.more = ToProbe(ImGui::GetCurrentContext()->LastItemData.Rect);
        if (extra->clicked) *extra->value = !*extra->value;
        ImGui::EndDisabled();
    }
    ImGui::SetCursorPos(ImVec2(titleX, titleY + titleBlockH + kLineGap * u));
    if (hasSub) {
        // (short of the buttons, its lines even as every page subtitle's: as many lines, so subH holds)
        ImGui::PushTextWrapPos(EvenWrapX(T(subtitle), ImGui::GetCursorPosX() + std::fmax(clusterRight - titleX, 1.0f)));
        ImGui::PushStyleColor(ImGuiCol_Text, Col(VioletTheme::kTextMuted));
        ImGui::TextWrapped("%s", T(subtitle));
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    ImGui::SetCursorPos(ImVec2(startX, startY + headH));
    ImGui::Dummy(ImVec2(0.0f, std::fmax(0.0f, Px(kSpace4) - Spacing())));
    g_pageBody.Mark();
    return result;
}

// ---- pickers ----

namespace {
bool g_openNextPicker = false, g_openNextRowMenu = false; // OpenNextPicker, OpenNextPickerRowMenu
}
void OpenNextPicker() { g_openNextPicker = true; }
void OpenNextPickerRowMenu() { g_openNextRowMenu = true; }

bool BeginPickerField(const char* id, const std::string& current, float fieldW, IconId lead, unsigned leadRgb) {
    const float u = Unit();
    // the list is wider than the field and opens from its right edge leftwards, over the row's label
    const float cardW = ImGui::GetWindowContentRegionMax().x - ImGui::GetWindowContentRegionMin().x;
    const float listW = std::floor(std::fmax(fieldW, std::fmin(420.0f * u, cardW)));
    const float listH = std::fmax(200.0f * u, std::fmin(520.0f * u, ImGui::GetIO().DisplaySize.y * 0.6f));
    const bool open = ListField(id, current.c_str(), fieldW, listW, listH, Px(kSpace2), lead, leadRgb, std::exchange(g_openNextPicker, false));
    if (open && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(); // (the list's search field)
    return open;
}

void BeginPickerRows() {
    const float room = g_listMax - ImGui::GetCursorPosY() - g_listFoot - ImGui::GetCurrentWindow()->WindowPadding.y;
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, std::fmax(room, 2.0f * Px(kMenuRow))));
    ImGui::BeginChild("##Rows", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened);
}
float EndPickerRows() {
    ImGui::EndChild();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Spacing());
    g_listFootTop = ImGui::GetCursorPosY();
    MenuSeparator();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Px(kSpace1)); // (kSpace2 under the line, as at the popup's edge)
    return ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
}
void EndPicker() {
    g_listFoot = ImGui::GetCursorPosY() - Spacing() - g_listFootTop; // (its buttons can take two lines)
    ImGui::EndCombo();
}

void PickerGroup(const char* label, int& groups) {
    if (groups++) MenuSeparator();
    ListCaption(T(label));
}

void PickerEmpty(const char* text) {
    if (ImGui::GetCurrentWindow()->RootWindow->Flags & ImGuiWindowFlags_Popup) { ListCaption(T(text)); return; }
    MutedText(text);
}

int PickerRow(const char* id, const std::string& name, const std::string& detail, bool selected, const char* const* menu, const IconId* menuIcons,
              int menuCount, const bool* menuEnabled, IconId lead, unsigned leadRgb, bool* leadClicked, const char* leadTip) {
    if (leadClicked) *leadClicked = false;
    const float u = Unit(), box = Px(VioletTheme::kControlCompact), line = ImGui::GetTextLineHeight(), smallH = SmallLineHeight();
    const float textH = line + (detail.empty() ? 0.0f : kLineGap * u + smallH), rowH = std::max(Px(kMenuRow), std::round(textH + 2.0f * kSpace2 * u)); // (as ActionMenuItem)
    const float icon = VioletTheme::kControlIcon * u, pad = Px(kSpace3);
    const bool more = menu && menuCount > 0, hasLead = lead != IconId::None;
    const float w = ImGui::GetContentRegionAvail().x, moreW = more ? box + Px(kSpace1) : 0.0f, leadW = hasLead ? pad + icon + Px(kSpace2) : 0.0f;
    const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + rowH);
    const float cy = p.y + rowH * 0.5f;
    int result = -1;
    ImGui::PushID(id);
    // one light for the whole row (lead, name and ⋯)
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool menuOpen = more && ImGui::IsPopupOpen("##PickerMenu");
    const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p, q) && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
    if (const float over = Fade(ImGui::GetID("##Light"), hovered || menuOpen, VioletTheme::kMotionFast); over > 0.0f || selected)
        dl->AddRectFilled(p, q, U32(VioletTheme::kSelectedBg, selected ? 1.0f : over), VioletTheme::kRadiusControl * u);
    bool leadHovered = false;
    const auto part = [&](const char* button, float width) { // (Up and Down go from name to name; its ring is drawn after it)
        const bool upDown = GImGui->NavMoveScoringItems && !(GImGui->NavMoveFlags & ImGuiNavMoveFlags_IsTabbing) && (GImGui->NavMoveDir == ImGuiDir_Up || GImGui->NavMoveDir == ImGuiDir_Down);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, upDown && GImGui->NavId != ImGui::GetID(button));
        ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
        const bool pressed = ImGui::InvisibleButton(button, ImVec2(width, rowH), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        ImGui::PopItemFlag();
        return pressed;
    };
    if (hasLead) { // its own button at the row's left end, so it does not pick the row
        if (part("##Lead", leadW) && leadClicked) *leadClicked = true;
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
        leadHovered = ImGui::IsItemHovered();
        if (leadHovered) Tooltip(leadTip);
    }
    for (const ImGuiCol c : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive, ImGuiCol_NavCursor}) ImGui::PushStyleColor(c, 0);
    ImGui::SetCursorScreenPos(ImVec2(p.x + leadW, p.y));
    if (ImGui::Selectable("##Pick", selected, ImGuiSelectableFlags_NoPadWithHalfSpacing, ImVec2(w - moreW - leadW, rowH))) result = 0;
    ImGui::PopStyleColor(4);
    Tooltip(nullptr);
    ImGui::RenderNavCursor(ImRect(p, q), ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact); // (the whole row, as its light)
    const bool pickFocused = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    if (hasLead) DrawIcon(dl, lead, ImVec2(p.x + pad, cy - icon * 0.5f), icon, U32(leadRgb ? leadRgb : leadHovered ? VioletTheme::kText : VioletTheme::kTextMuted));
    const float textX = p.x + (hasLead ? leadW : pad), end = more ? q.x - moreW : q.x - pad, checkW = selected ? icon + Px(kSpace2) : 0.0f;
    const float top = std::round(cy - textH * 0.5f);
    bool cut = DrawFitted(dl, ImVec2(textX, detail.empty() ? LabelTextY(name, cy) : top), U32(VioletTheme::kText), name, end - checkW - textX);
    if (!detail.empty()) {
        PushSized(nullptr, kSmallScale);
        cut = DrawFitted(dl, ImVec2(textX, top + line + kLineGap * u), U32(VioletTheme::kTextMuted), detail, end - checkW - textX) || cut;
        ImGui::PopFont();
    }
    if (cut && (hovered || pickFocused) && !leadHovered) FullTextTooltip(detail.empty() ? name : name + "\n" + detail);
    if (selected) DrawIcon(dl, IconId::Check, ImVec2(end - icon, cy - icon * 0.5f), icon, U32(VioletTheme::kAccentText));
    if (more) {
        // no box of its own inside the row's light: the icon brightens under the mouse
        ImGui::SetCursorScreenPos(ImVec2(q.x - box, p.y));
        if (part("##More", box) || std::exchange(g_openNextRowMenu, false)) OpenActionMenu("##PickerMenu");
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
        const bool moreHovered = ImGui::IsItemHovered() || menuOpen;
        if (ImGui::IsItemHovered()) Tooltip("More options");
        DrawIcon(dl, IconId::Ellipsis, ImVec2(q.x - (box + icon) * 0.5f, cy - icon * 0.5f), icon, U32(moreHovered ? VioletTheme::kText : VioletTheme::kTextMuted));
        if (BeginActionMenu("##PickerMenu", name.c_str())) {
            {
                const ControlSizeScope size(ControlSize::Compact);
                for (int k = 0; k < menuCount; k++)
                    if (ActionMenuItem(menu[k], menuIcons ? menuIcons[k] : IconId::None, !menuEnabled || menuEnabled[k])) {
                        result = 1 + k;
                        ImGui::CloseCurrentPopup();
                    }
            }
            EndActionMenu();
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, q.y));
    ImGui::PopID();
    return result;
}

int PickerRenameRow(char* buf, size_t size, bool& focus, bool* edited, const char* problem) {
    const float gap = Px(kSpace2), fh = ImGui::GetFrameHeight();
    const float cw = ButtonWidth("Cancel", false), rw = ButtonWidth("Rename", false);
    const float rowH = std::max(Px(kMenuRow), fh); // as tall as the list's other rows
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + std::round((rowH - fh) * 0.5f)));
    ImGui::PushID("##Rename");
    if (focus) ImGui::SetKeyboardFocusHere(), focus = false;
    bool enter = NameField("##Name", nullptr, buf, size, std::max(1.0f, ImGui::GetContentRegionAvail().x - cw - rw - 2.0f * gap),
                           ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (edited) *edited = ImGui::IsItemEdited();
    if (enter && problem) enter = false, focus = true; // (the field stays: another name is wanted)
    bool cancel = ImGui::IsItemDeactivated() && ImGui::IsKeyDown(ImGuiKey_Escape); // (Esc has already let go of the field)
    ImGui::SameLine(0.0f, gap);
    cancel |= TextButton("Cancel");
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(problem != nullptr);
    const bool go = TextButton("Rename", nullptr, ButtonKind::Primary) || enter;
    ImGui::EndDisabled();
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
    if (problem && *buf) IconNote(IconId::TriangleAlert, problem, VioletTheme::kError); // (an empty field says enough)
    return cancel ? 1 : go ? 2 : 0;
}

int SaveChangesFooter(const char* save) {
    const ControlSizeScope footer(ControlSize::Compact);
    const char* discard = "Discard them";
    const float discardW = ButtonWidth(discard, false), cancelW = ButtonWidth("Cancel", false), saveW = ButtonWidth(save, true);
    const float gap = Px(kSpace2), available = ImGui::GetContentRegionAvail().x;
    const bool oneRow = discardW + cancelW + saveW + 2.0f * gap + kSpace3 * Unit() <= available;
    const float x0 = ImGui::GetCursorPosX();
    int result = 0;
    if (TextButton(discard)) result = 1;
    if (oneRow) ImGui::SameLine(x0 + available - cancelW - gap - saveW); // Cancel then Save on the right
    if (TextButton("Cancel")) result = 2;
    ImGui::SameLine(0.0f, gap);
    if (IconTextButton(save, IconId::Save, nullptr, ButtonKind::Primary)) result = 3;
    return result;
}

int ConfirmRow(const char* question, const char* detail, const char* action, IconId icon, bool warn) {
    const ControlSizeScope size(ControlSize::Compact);
    const float gap = Px(kSpace2), fh = ImGui::GetFrameHeight(), avail = ImGui::GetContentRegionAvail().x;
    const float cancelW = ButtonWidth("Cancel", false), actionW = ButtonWidth(action, true);
    const bool under = cancelW + gap + actionW > avail; // (one under the other)
    SetNextRowUntranslated(); // (translated already, with the thing's name in it)
    if (warn) SetNextRowWarning();
    SetNextRowQuestion();
    int result = 0;
    if (!BeginControlRow(question, detail, under ? avail : cancelW + gap + actionW, icon, under ? 2.0f * fh + gap : 0.0f)) return 1; // (another search: it is over)
    static ImGuiID s_asked = 0;
    static int s_frame = -1, s_frames = 0;
    static double s_since = 0.0;
    const ImGuiID id = ImGui::GetID(question);
    const bool opened = s_asked != id || ImGui::GetFrameCount() - s_frame > 1;
    if (opened) s_asked = id, s_since = ImGui::GetTime(), s_frames = 0, g_question = {GImGui->NavCursorVisible ? GImGui->NavId : 0};
    s_frame = ImGui::GetFrameCount();
    if (TextButton("Cancel")) result = 1;
    g_question.cancel = ImGui::GetItemID(), g_question.frame = ImGui::GetFrameCount();
    if (opened && g_question.asker) FocusLastItem();
    if (!under) ImGui::SameLine(0.0f, gap);
    else ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::fmax(0.0f, gap - ImGui::GetStyle().ItemSpacing.y));
    // (it appears where the button that asked was: a double click there never reaches it)
    if (IconTextButton(action, IconId::Trash2, nullptr, ButtonKind::Danger) && ImGui::GetTime() - s_since > ImGui::GetIO().MouseDoubleClickTime) result = 2;
    g_question.act = ImGui::GetItemID();
    EndControlRow();
    if (s_frames++ < 6) { // (as FocusPulse: the page's scroll range settles after a few frames)
        ImGuiWindow* w = ImGui::GetCurrentWindow(), *page = w;
        while ((page->Flags & ImGuiWindowFlags_ChildWindow) && (page->Flags & ImGuiWindowFlags_NoScrollbar) && page->ParentWindow) page = page->ParentWindow;
        const ImRect row(w->WorkRect.Min.x, g_ctrlTopScreen - kSpace4 * Unit(), w->WorkRect.Max.x, ToScreen(0.0f, g_rowEndY).y + kSpace4 * Unit());
        ImGui::ScrollToRect(page, row, ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent);
    }
    return result;
}

void SameLineIfFits(float w, float gap, float right) {
    if (ImGui::GetItemRectMax().x + gap + w <= right + 1.0f) ImGui::SameLine(0.0f, gap); // 1 px: rounding of measured widths
    else ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::fmax(0.0f, Px(kSpace2) - ImGui::GetStyle().ItemSpacing.y)); // (as far apart as side by side)
}

// Profile choices share Overview typography, icon geometry and row spacing.
bool ProfileChoiceRow(const char* id, IconId icon, const char* name, const char* description, bool selected) {
    if (Hidden()) return false;
    ImGui::PushID(id);
    const float u = Unit(), top = ListRowTop(true);
    float startX = ImGui::GetCursorPosX(), width = ImGui::GetContentRegionAvail().x;
    if (InIconColumn()) startX -= Px(kIconColumn), width += Px(kIconColumn); // (its icon stands in the column)
    const float textX = startX + Px(kIconColumn), ring = 8.0f * u, wrapX = startX + width - 2.0f * ring - kSpace4 * u; // short of the circle
    ImGui::SetCursorPos(ImVec2(startX, top));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorPos(ImVec2(textX, top));
    ImGui::BeginGroup();
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, kLineGap * u);
    ImGui::PushTextWrapPos(wrapX);
    const std::string_view shownName = I18n::TrLabel(name); // ("Custom##LightingStyle": its own translation, shown without the ##)
    ImGui::TextUnformatted(shownName.data(), shownName.data() + shownName.size());
    ImGui::PopTextWrapPos();
    RowDescription(description, wrapX);
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    const float h = std::round(std::fmax(ImGui::GetItemRectMax().y - p.y, kIconMedium * u));
    ImGui::SetCursorPos(ImVec2(startX, top));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its ring is the row's light, below)
    const bool clicked = ImGui::InvisibleButton("##Choice", ImVec2(width, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const float over = Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast), on = Fade(ImGui::GetItemID() + 1, selected, VioletTheme::kMotionBase);
    g_rowHeld = ImGui::IsItemActive();
    auto* draw = ImGui::GetWindowDrawList();
    const float size = kIconMedium * u;
    DrawIcon(draw, icon, ImVec2(p.x + (Px(kRowIconBox) - size) * 0.5f, p.y + (h - size) * 0.5f), size, ImGui::GetColorU32(Mix(Col(VioletTheme::kTextSoft), Col(VioletTheme::kAccentText), on)));
    // (the circle ends at the card's content edge, as the switches do; the empty ring reads on the card)
    const ImVec2 center(p.x + width - ring - 0.75f * u, p.y + h * 0.5f);
    draw->AddCircle(center, ring, on > 0.0f ? U32(VioletTheme::kAccent) : over > 0.0f ? U32(VioletTheme::kTextSoft) : EmptyEdge(), 24, 1.5f * u);
    if (on > 0.0f) draw->AddCircleFilled(center, ring * 0.5f * on, U32(VioletTheme::kAccent));
    ImRect focus = ImGui::GetCurrentContext()->LastItemData.Rect;
    focus.Expand(ImVec2(Px(kSpace2), Px(kSpace2) - 1.0f)); // (as RowHover's)
    ImGui::RenderNavCursor(focus, ImGui::GetItemID(), ImGuiNavRenderCursorFlags_Compact);
    RowFinish(startX, top + h);
    ImGui::PopID();
    return clicked;
}

} // namespace ApexUi
