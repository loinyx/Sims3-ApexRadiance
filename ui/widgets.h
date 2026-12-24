#pragma once
// Widgets of the Violet menu (apex_gui.cpp and the features' own controls): cards, the iOS-style toggle switch, rows
// (switch, slider, segmented, custom controls), the collapsed "Advanced" section, notes, buttons, status pills, sidebar
// items and icon buttons. Icons are Fluent glyphs (ui/icons.h). Sizes are designed at 1080p with text size 1 and
// multiplied by Unit(), so they follow the text (resolution x the user's text size). Colours go through
// ImGui::GetColorU32(ImVec4), which applies the disabled alpha inside BeginDisabled (a disabled row dims as a whole).
//
// Design tokens (docs/ui.md "Design tokens"):
//  - spacing scale kSpace1..5 = 4 / 8 / 12 / 16 / 24 (x Unit()), kLineGap = 2 between a name and the line under it;
//  - type scale: page title 1.5x bold, card title 1.13x bold, row label 1x, every second line (description, value, state,
//    chip) 0.87x muted, group label inside a card 1.0x bold in the text colour, without artificial tracking;
//  - rows, notes and links are kRowGap apart; a group label or "Advanced" is kGroupGap below what precedes it (Advanced with
//    a hairline in the middle); the objects of a list are 2 kSpace3 apart with a hairline in the middle.
//  - rows with a default (the optional default argument) show a small violet dot after the label while their value differs
//    from it, and on hover a small Reset button (rotate-ccw) that puts that one setting back;
//  - SetNextRowBadge adds an amber chip after the next row's label ("Reload save").
//
// The menu's search (docs/ui.md "Search"): BeginFilter / EndFilter put the widgets in filter mode, where rows draw only
// when they match the query (each after a small breadcrumb link) and every other element (card frames, headers without
// a matching switch, notes, buttons, group labels, "Advanced" rows) draws nothing.
//
// Undo (docs/ui.md "Undo"): rows, card-header switches and overview switches report what the user changed
// (ReportChange); the menu turns the last report of a frame into the undo toast.
#include "imgui.h"
#include "icons.h"
#include "violet_theme.h"
#include <climits>
#include <limits>
#include <string>
#include <vector>

namespace ApexUi {

// 1 at 1080p with text size 1 (the overlay's style.FontScaleMain)
float Unit();
// `units` in whole pixels: a box, an edge or a gap at a text size that is not a whole number stays sharp
float Px(float units);

// ---- optional defaults of rows (changed dot + per-row Reset) ----
// "No default": the row shows no dot and no Reset button
inline constexpr float kNoDefault = std::numeric_limits<float>::quiet_NaN();
inline constexpr int kNoDefaultIndex = INT_MIN;
// A switch's default: implicitly made from a bool; {} = none
struct BoolDefault {
    signed char value = -1; // -1 none, 0 off, 1 on
    BoolDefault() = default;
    BoolDefault(bool on) : value(on ? 1 : 0) {}
};

// The next row (SwitchRow, Slider, SliderPercent, SegmentedRow, BeginControlRow) gets a small chip after its label, with
// a tooltip. Consumed by that row. Amber for "Reload save"; the Presets page uses success green for "Applied".
void SetNextRowBadge(const char* text, const char* tooltip, unsigned rgb = VioletTheme::kWarning);
// The next row shows the changed dot with this tooltip, without a Reset button (a preset changed since it was applied)
void SetNextRowChangedDot(const char* tooltip);
// The next row's label is user data (a profile name): shown and searched as it is, never translated (a CardHeader's title too)
void SetNextRowUntranslated();
// The next row is a question in the place of its own row (ConfirmRow does it): the search that found the row keeps it, and once
// the words change BeginControlRow returns false: the question is over
void SetNextRowQuestion();
// The next row's description in amber: something about that row needs the player (a doubled effect, a missing file);
// rgb VioletTheme::kError for a failure
void SetNextRowWarning(unsigned rgb = VioletTheme::kWarning);
// The next row gets an info icon after its label, drawn only while the row is hovered or the icon has keyboard focus (it
// stays a keyboard stop). Its tooltip opens below the label line: `effect` (translated) on the first line, `key` (the INI
// key, shown as it is) small and muted under it. The search finds the row by its key too. Consumed by that row.
// styleScale: a percent row of a style; the tooltip adds the muted line "100% is the style as it came"
void SetNextRowInfo(const char* effect, const char* key = nullptr, bool styleScale = false);
// The next BeginControlRow's leading icon in another colour than the accent (a muted drag grip)
void SetNextRowIconColor(unsigned rgb);
// The next SwitchRow at least this tall (pixels): a switch among slider rows keeps their rhythm (a shader's values)
void SetNextRowMinHeight(float px);
inline constexpr float kRowIconBox = 36.0f; // every icon tile left of a name, and the icon column of a card's rows under its header's tile (units)

// ---- What's new marks ----
// Rows whose English label (the part before "##") is in the list get a small "New" chip after the label (when they have
// no other badge), outside the search results. The menu sets the list for the page it draws and clears it after.
void SetNewRows(std::vector<std::string> labels);
// The row with this English label scrolls into view on its first frame and pulses twice (1.6 s). Dropped when no such
// row is drawn within 1.5 s (a hidden row). One at a time; the label is copied. When the row is not drawn on the first
// frames, collapsed Advanced sections and groups open so a row inside one can be found. brief: one highlight fading out
// over 1 s, and the page scrolls only when the row is out of sight (a page gone back to, its scroll kept)
// card (optional): the row's card. Where the row itself is not drawn (a filter that is off), the FocusCustomRow with the
// card's name answers instead
void FocusRow(const char* label, bool brief = false, const char* card = nullptr, const char* group = nullptr);
std::string SetRowCard(std::string card); // the next rows are in this one (a shader's values), until another; returns the one before
float FocusedRowLeft();
// A row drawn without the row widgets (a list row): the FocusRow with this label scrolls to and pulses it as it does a
// control row. Call right after drawing it, with its window-local top-left and bottom (GetCursorPos space)
void FocusCustomRow(const char* label, ImVec2 localTopLeft, float localBottom, float width = 0.0f); // width: its own (a tile), else the whole row's
// A list row that opens (a shader's values): `open`, or true while a FocusRow looks for a row that may be inside. Draw the
// contents, then call EndAdvanced(); the one that holds the row stays open (key: its bool in the window's state storage)
bool OpensForFocus(ImGuiID key, bool open);
// A FocusRow waits or pulses (a list can skip building its rows' labels otherwise)
bool FocusPending();
void DropOldFocus(); // another page: a row asked for on the one before is no longer waited for
// The top of the row it shows, on the screen (-1: none, or not drawn yet)
float FocusedRowTop();

// ---- search filter (the menu's search results) ----
// While a filter is on, the rows draw only when every word of the query (case-insensitive) appears in their label or
// description; each matching row gets a small muted breadcrumb link above it (the current crumb). Card frames, notes,
// buttons, group labels, page titles, tab bars and "Advanced" rows draw nothing; a card header with a switch draws as a
// switch row when its title or subtitle matches. Render thread only; not nestable.
void BeginFilter(const char* query);
// The breadcrumb ("Lighting › Lamps") shown above the following matching rows; id is returned by EndFilter when clicked.
// Over a greyed row it ends in "· Off", and its tooltip says where to turn it on
void SetFilterCrumb(const char* crumb, int id);
// Ends filter mode; returns the number of rows drawn. *clickedCrumb = the id of a clicked breadcrumb, else -1;
// *clickedRow = the English label of the row under that breadcrumb, *clickedCard its card's title (for FocusRow on the page
// it opens)
int EndFilter(int* clickedCrumb, std::string* clickedRow = nullptr, std::string* clickedCard = nullptr, std::string* clickedGroup = nullptr);
bool FilterActive();
// Every word of query appears in text (case-insensitive); an empty query matches everything
bool MatchesQuery(const char* query, const char* text);

// ---- change reports (undo toast) ----
// What the user just changed, in words ("Night Lights turned on", "Contrast changed"); the last one of a frame wins.
// Row widgets report by themselves; call it for other changes (Reset buttons, "Turn on" buttons).
// text is English (a literal from the table): the toast shows it translated, the log gets it as given
// group (optional): changes of one kind made one after another (removals). While the toast of that group still shows,
// a report of the same group keeps the toast's Undo (the state before the group's first change) and replaces its text.
void ReportChange(const char* text, const char* group = nullptr);
// What was done that Undo does not take back (a file renamed, exported), translated: the menu shows it for a moment
void ReportNotice(std::string text);
bool TakeNotice(std::string& text);
// The open toast goes: a gesture called off (Esc while dragging, its reports' group), or, whatever it shows, a save that
// takes the change its Undo is about
void WithdrawChange(const char* group = nullptr);
bool TakeWithdrawn();
// True while the undo toast shows a change of this group: the caller keeps adding to it (see ReportChange)
bool ChangeGroupOpen(const char* group);
// The menu sets the group of the toast it shows each frame ("" when none)
void SetOpenChangeGroup(const std::string& group);
// Off: reports are ignored (the Developer page: its switches are not part of the undoable state)
void SetChangeReporting(bool on);
// The report of this frame (and clears it); false when nothing was reported
// english (optional): the same report in English, for the log
bool TakeChange(std::string& text, std::string* english = nullptr, std::string* group = nullptr);

// ---- slider drag state (the menu fades while a slider is dragged) ----
// A slider was active in the previous frame
bool SliderDragging();
// While on, the active slider's row draws at full opacity (the rest of the menu is faded by the caller)
void SetKeepActiveSliderOpaque(bool on);

// Spacing scale (x Unit())
inline constexpr float kSpace1 = 4.0f;
inline constexpr float kSpace2 = 8.0f;
inline constexpr float kSpace3 = 12.0f;
inline constexpr float kSpace4 = 16.0f;
inline constexpr float kSpace5 = 24.0f;
inline constexpr float kLineGap = 2.0f;   // between a name and the line under it
inline constexpr float kRowGap = kSpace4; // between two rows, a row and a note, two cards
inline constexpr float kGroupGap = 2.0f * kSpace4; // from anything to the next group's label or "Advanced"

// Type scale (x the base font size)
inline constexpr float kPageTitleScale = 1.5f;
inline constexpr float kHeaderButton = 36.0f; // a drill-in header's square buttons (back, hold, more)
inline constexpr float kPageTile = 44.0f; // the page's icon beside its title
inline constexpr float kPageMark = 64.0f; // where the words beside that icon (or beside the way back) start
inline constexpr float kBottomBar = 56.0f; // a bar pinned under the page (a style's changes, a preset's actions)
inline constexpr float kMenuRow = 36.0f;      // an action menu's or a picker list's row (a wrapped label grows it)
inline constexpr float kCardTitleScale = 1.13f;
inline constexpr float kDisplayScale = 1.73f; // the one name a page is about: the style, the preset in use, About
inline constexpr float kMicroScale = 0.82f;   // the rail's names and the version
inline constexpr float kSmallScale = 0.87f; // descriptions, values, end labels, pills, chips
float SmallLineHeight(); // a line of kSmallScale text (pixels)
// Where a one-line text starts so that it is centred on cy: on its capitals' height in Latin, Greek and Cyrillic letters (two
// labels side by side share a baseline, whatever their descenders and accents), on its ink in the other scripts
float LabelTextY(std::string_view shown, float cy);

// Icon sizes (x Unit())
inline constexpr float kIconSmall = 14.0f;  // inline with text: notes, chevrons, checks, pills (a button's own is VioletTheme::kControlIcon, 16)
inline constexpr float kIconMedium = 18.0f; // rows, places, icon tiles, icon buttons
inline constexpr float kInField = 24.0f;    // an icon button inside a field (clear the search): its icon is the field's own size
inline constexpr float kIconRail = 20.0f;   // the workspaces
inline constexpr float kIconPage = 22.0f;   // the page's tile

// The light of a row under the pointer, over whatever it lies on; a part with its own surface turns to kHoverBg, or
// kSelectedBg where it is chosen from (a place, a list, a button)
inline constexpr float kHoverAlpha = 0.035f;
// A neutral fill at rest (a button, a field, an icon tile): one step above the surface it lies on, a dialog's or a card's
unsigned RestFill();
// The light of navigation over the window's own ground (a packed colour): half of the chosen place's fill under the pointer
// (over 0..1), all of it while pressed
unsigned NavFill(float over, bool held);
// A field's edge: quiet, lighter under the pointer, the accent while it is typed in or its list is open (key: its item's id)
void FieldEdge(ImDrawList* dl, ImVec2 a, ImVec2 b, ImGuiID key, bool hovered, bool active);

// The system's "Show animations in Windows" is off: pulses stand still, switches jump, spinners stop, the menu shows at once.
// Read when the menu opens.
bool ReduceMotion();
// Eases 0..1 towards on, in seconds, kept under key in the window's storage; at its end at once with ReduceMotion
float Fade(ImGuiID key, bool on, float seconds);
float Smooth(float t); // ease in and out
// A card's icon on its neutral tile (side in pixels)
void IconTile(ImDrawList* dl, IconId icon, ImVec2 p, float side, bool muted);

// Drill-in motion (Atmosphere's pages): what the current window and its child windows draw while a PageMotionScope
// lives slides in 24 units (kSpace4 + kSpace2) from the side StartPageMotion named and fades in, 220 ms, expo-out. The finished draw lists
// move, never the layout. Nothing with ReduceMotion
void StartPageMotion(int dir); // +1 from the right (a page opened), -1 from the left (back)
class PageMotionScope {
public:
    PageMotionScope();
    ~PageMotionScope();
    PageMotionScope(const PageMotionScope&) = delete;
    PageMotionScope& operator=(const PageMotionScope&) = delete;
};

// ---- text ----
// Wrapped tooltip on the last item (also when it is disabled: then why, see BeginGreyed)
void Tooltip(const char* text);
// What another feature, switch or running task has turned off is greyed with the reason: the tooltip of its rows and
// controls says it, in place of their own. In scopes one inside the other the outer reason shows: it is the first to undo.
// A row for more of its kind, a limit or an empty field needs none: ImGui::BeginDisabled
void BeginGreyed(bool greyed, std::string_view why); // why: English, or already in the player's language
void BeginNeeds(bool on, const char* name);          // greyed while `name` (a feature's or a row's English label) is off
void EndGreyed();
std::string OffReason(const char* name);             // what BeginNeeds says, for PushWhyGreyed
// The reason alone, around a widget that greys a control by itself (PageHeader's switch, a header's or a note's button)
void PushWhyGreyed(std::string_view why);
void PopWhyGreyed();
// Before ImGui::BeginTooltip: keeps it inside the menu window (see Tooltip), also when placed with SetNextWindowPos;
// returns the width to wrap its text at
float PlaceTooltip();
// The same wrapped tooltip now, whatever is hovered (a drawn dot, a focused row)
void ShowTooltip(const char* text);
// The last item is hovered, or has the keyboard focus with the focus ring shown (a cut text shows its full text then too)
bool HoverOrFocus();
// Large bold page title and its muted subtitle, then the gap before the first card
// The icon the next page title is drawn with (None: words alone)
void SetPageIcon(IconId icon);
// A window too low for much: page titles leave their second line out, so the first settings still show
void SetLowWindow(bool low);
void PageTitle(const char* title, const char* subtitle, float reserve = 0.0f); // reserve: pixels kept free at the right end, for what the page puts there
// Every dialog in one shape: kModalNarrow (one field or a question) or kModalWide (a list or a grid) units wide (never
// wider than the screen less 32 px), centred on the screen, a card's padding (kSpace4) and corners, its height following
// its content. Then CardHeader + CardDivider, the body, and CardDivider + the buttons on the right (Cancel, then the
// committing action). True while open: call ImGui::EndPopup() then, as with BeginPopupModal.
inline constexpr float kModalNarrow = 440.0f, kModalWide = 560.0f;
bool BeginModal(const char* id, float widthUnits, bool* open = nullptr);
// A dialog's first line: its icon, title and what it is about, the X at the right, its divider. True: the X was clicked
bool ModalHeader(IconId icon, const char* title, const char* line, const char* closeTip = "Cancel");
// A dialog's footer: CardDivider, then its buttons on the right in one row (each under the other, right-aligned, when they
// do not fit). Call ModalFooter with the first and the last button's widths (ButtonWidth), draw the first, then
// ModalLastAction(lastWidth, oneRow) and the last. Inside a ControlSizeScope(Compact): footers use the compact size.
// The committing action is last, a primary button with its icon.
bool ModalFooter(float firstWidth, float lastWidth);
void ModalLastAction(float lastWidth, bool oneRow);
// A feature page's header: PageTitle with the feature's own controls on the title line, right-aligned with the cards'
// switches below — [cost chip] [hold to compare] [extra toggle button] [switch]. While the switch is off (and can be
// switched) the subtitle reads offSubtitle (when given). In the search results it is the feature's switch row (title,
// subtitle). True on the frame the switch was clicked. Every page whose feature can be turned off uses it: the switch
// never lives in a card.
bool PageHeader(const char* title, const char* subtitle, bool* toggle, bool toggleEnabled = true, const char* tooltip = nullptr,
                struct HeaderExtra* extra = nullptr, const char* chip = nullptr, const char* offSubtitle = "Off · your settings are kept");
// Muted wrapped text; it keeps a note's spacing (kSpace2 under a row, a row after it kSpace3 below, no divider)
void MutedText(const char* text);
// One line of a list: a small muted dot in the middle of the first line, the words (muted, wrapped) beside it.
// translate: look `text` up (false for text that is already the player's language or not to be translated)
void BulletLine(const char* text, bool translate = true);
// Steps in order: a numbered bubble each (joined by a thin line), the words wrapped beside it. A translated step that
// starts with its own "1. " is shown without it (the bubble says the number).
void NumberedSteps(const char* const* steps, int count);
// A small turning arc on the text line, for work that is still running; the next item goes on the same line
constexpr float kSpinnerSize = 12.0f; // the small spinner beside a line of text
void BusySpinner(bool frameLine = false); // frameLine: centred on a line of buttons, else on a line of text
// Group label inside a card: regular menu font, muted, without letter spacing
// A label that opens a group of rows inside a card ("What stays sharp"): small bold text (wrapped), kGroupGap under a row
// or note above it with the divider 12 under that row, kSpace2 over the group's first row and no divider between them
void CardGroup(const char* text);
// The same label with a small chevron after it that collapses its group (open unless openByDefault is false; the state
// is kept per id while the game runs; the chevron turns light accent on hover or focus). True when open: submit the
// group's rows. The search results draw no label and return true.
bool CardGroupToggle(const char* id, const char* text, bool openByDefault = true);
// A note: a small icon and wrapped text in a subtly tinted rounded box, in the given colour (0xRRGGBB). Info notes use
// IconId::Info and the default muted colour, warnings IconId::TriangleAlert and VioletTheme::kWarning, errors
// IconId::TriangleAlert and VioletTheme::kError. The box is one item: hover it for a Tooltip.
void IconNote(IconId icon, const char* text, unsigned rgb = VioletTheme::kTextMuted);
// A line that is only a way somewhere (text: translated, "Adjust the sky by hour in the studio"): the accent, an arrow after it
bool LinkRow(IconId icon, const char* text);
// A note with its action inside it, on the right ("Color is off" with Turn on Color): the words wrap beside the icon,
// a compact secondary button centred on the note's height, under them where they have no room beside it. True when the button was clicked. enabled: the button's state.
// busy: a turning spinner in the icon's place (work that is still running)
bool NoteAction(IconId icon, const char* text, const char* action, IconId actionIcon, bool enabled = true,
                unsigned rgb = VioletTheme::kTextMuted, bool busy = false);
// Short read-only facts side by side (one under the other when narrow): each a small muted label over its value, both
// translated. Not a setting row: hidden in the search results like notes
void FactRow(const char* const* labels, const char* const* values, int count);
// Exactly `units` between what is above and what follows
void Gap(float units);

// ---- controls ----
// Scope a whole form/action group so its inputs and buttons share one height.
// Compact is the default; Primary is for main actions, independent of button colour.
enum class ControlSize { Compact, Primary };
class ControlSizeScope {
public:
    explicit ControlSizeScope(ControlSize size);
    ~ControlSizeScope();
    ControlSizeScope(const ControlSizeScope&) = delete;
    ControlSizeScope& operator=(const ControlSizeScope&) = delete;
};

// The launcher's checkbox: a 20-unit rounded square, accent-filled with a white tick when on.
// Labels are supplied by the caller (developer English or already translated).
void OpenIconColumn(); // a card without a header: its rows and group labels still leave the icon column free
float IconColumn(); // how far a headed card's rows are indented for their icons (pixels; 0: no icon column here)
void DrawSwitch(ImDrawList* dl, ImVec2 topLeft, ImGuiID key, bool on, float over); // the switch alone, for a custom row
void DrawCheckBox(ImDrawList* dl, ImVec2 topLeft, float box, bool on, bool hovered); // the box alone, for a custom row
bool Checkbox(const char* label, bool* value);
// Diagnostic integers retain native integer behavior inside a measured, responsive control row.
bool DiagnosticIntRow(const char* label, int* value, int min, int max, const char* description = nullptr, ImGuiSliderFlags flags = 0);

// iOS-style switch (violet when on). True on the frame it was clicked (*v is already flipped).
bool ToggleSwitch(const char* id, bool* v);
ImVec2 ToggleSwitchSize(); // Shared geometry for custom right-aligned action clusters.
// A row: label on the left with its description (a short sentence, always visible, muted and smaller) under it, the
// switch on the right. The parameter keeps its old name: the text is the description, not a hover tooltip. True when *v
// changed (also by its Reset button). def = the default (changed dot + Reset). icon: only in the place of the row's own,
// which ui/row_icons.h gives by its label.
bool SwitchRow(const char* label, bool* v, const char* tooltip = nullptr, BoolDefault def = {}, IconId icon = IconId::None);
// A row with custom controls on the right: label and description on the left (wrapped before the controls), then the
// cursor is placed at the right, vertically centred, for controlsWidth of controls one frame high (ImGui::SameLine
// between them; AlignTextToFramePadding before text). Returns false (and draws nothing) when the search filter hides
// it: then submit nothing and do NOT call EndControlRow(). When it returns true, always call EndControlRow(). Not
// nestable.
bool BeginControlRow(const char* label, const char* description, float controlsWidth, IconId icon = IconId::None, float controlsHeight = 0.0f);
void EndControlRow();
// The row's control is a value to read (translated, maybe with an icon before it), not something to use: beside the name on its
// line, or right under it as a description would be
void RowValue(const char* text, IconId icon = IconId::None, unsigned iconRgb = VioletTheme::kTextMuted);
// The next BeginControlRow has a default: the changed dot while `changed`, and on hover the row's Reset button.
// ControlRowReset(): that Reset was clicked (read between BeginControlRow and EndControlRow; the caller puts the value
// back and reports it). The caller gives the row a unique ID scope (PushID).
void SetNextRowDefault(bool changed);
bool ControlRowReset();
// A colour row (a control row): a swatch with the colour's 0..255 values beside it; the swatch opens ColorField's popover
// with Hue, Strength and Brightness (and Opacity when comps is 4), and under Exact its hex and its 0..255 values to type.
// rgba holds comps floats in 0..1; def (optional) = the default (changed dot + Reset). True when the colour changed.
bool ColorRow(const char* label, const char* description, float* rgba, int comps, const float* def = nullptr);
// Sky & Light's colour row (docs/ui.md "Color field"): a swatch only; it opens a popover with ideas (the style's colour
// first, an amber tick under it), then Hue, Strength and, where the row owns it, Brightness strips, and an Exact
// disclosure (hex, and Brightness where the row owns it; R, G, B for ColorKind::Exact). value: 3 floats in the kind's
// units. True on every change (live, every drag), and on Reset (value = def).
enum class ColorKind : unsigned char {
    Surface, // any colour, 0..maxValue per channel; Brightness = its luma over the style's, 0..400 %
    Held,    // Surface whose brightness a slider beside it owns: Hue and Strength only, the luma is kept
    Light,   // a pick whose brightness the game drops: Hue and Strength, brightest channel 1
    Tint,    // Light, divided by its luma and capped at capAfterLuma per channel: Strength greys past the cap
    Exact,   // R, G, B, each 0..maxValue (a curve point)
    Plain,   // a colour as it is on screen, 0..1 (ColorRow); Brightness = its brightest channel
};
struct ColorIdea {
    const char* name; // English (translated here)
    float rgb[3];     // the colour's look; the field takes its hue and strength (and keeps the brightness)
};
struct ColorFieldSpec {
    ColorKind kind = ColorKind::Surface;
    const float* def = nullptr;   // changed dot and Reset (null: none, or the caller's own SetNextRowDefault / reset)
    const float* style = nullptr; // the style's colour: the first idea, the amber ticks and Brightness % (null: none; Exact: def)
    const char* styleName = "Style's color"; // the first idea's name
    const ColorIdea* ideas = nullptr;
    int ideaCount = 0;            // up to 6 after the style's
    const char* heldBy = nullptr; // Held / Light: the muted line saying where the brightness lives
    float maxValue = 4.0f;        // Surface / Held: the largest channel; Exact: each channel's range
    float capAfterLuma = 2.0f;    // Tint
    float* alpha = nullptr;       // Plain: the colour's alpha, 0..1, as an Opacity strip
};
bool ColorField(const char* label, const char* description, float value[3], const ColorFieldSpec& spec);
// ColorField's swatch on its own, size in pixels (a colour bar in a list); the same popover, label its title and toast
bool ColorBar(const char* label, ImVec2 size, float value[3], const ColorFieldSpec& spec);
// The next ColorField or ColorBar opens its popover this frame, as if its swatch was clicked (a keyboard shortcut)
void OpenNextColorBar();
// A long list draws only the rows it shows: a row outside the view advances the layout exactly as BeginControlRow +
// EndControlRow did with the same label and description, by its height measured then (ControlRowHeight, read before
// EndControlRow), without drawing it.
void SkipControlRow(const char* label, const char* description, float height);
float ControlRowHeight();
// The last control row: its top (screen y) and whether its controls went under the text (narrow)
void LastControlRow(float* topScreenY, bool* stacked);
// A small muted chip ("~0.4 ms"); submitted as an item (hover it for a tooltip)
ImVec2 ChipSize(const char* text);
void Chip(const char* text, unsigned rgb = VioletTheme::kTextMuted);
// Figures side by side in equal columns: a small muted label (translated) over its value (shown as it is), each value in
// its colour (nullptr = the text colour). For the Overview tiles.
void StatColumns(const char* const* labels, const char* const* values, const unsigned* colours, int count);
// The Overview's status halves (Frame rate, Game memory), drawn with the same metrics so their rows line up side by side:
//   StatusHeader  small muted label on the left; optional small text on the right, in its colour, after a dot
//   StatusValue   the value large and bold, its unit small and muted on the same baseline; returns the line's top-left
//                 (screen) and its height, for a drawing beside it
//   StatusBand    the 4-unit band under the value (Game memory draws its bar there; Frame rate leaves it empty)
//   StatusFooter  one small muted line, cut with an ellipsis when narrow
void StatusHeader(const char* label, const char* right = nullptr, unsigned rightRgb = VioletTheme::kTextMuted, bool dot = false);
float StatusValue(const char* value, const char* unit, ImVec2* lineMin = nullptr);
ImVec2 StatusBand(); // returns the band's top-left (screen); its height is StatusBandHeight()
float StatusBandHeight();
void StatusFooter(const std::string& text);
// A rounded pill with an optional icon; highlighted = violet. Submitted as an item (hover it for a tooltip).
ImVec2 PillSize(const char* text, bool withIcon);
void Pill(const char* text, bool highlighted, IconId icon = IconId::None);
// Borderless square button with an icon (header close, before/after); true when clicked. `active` keeps it violet.
bool IconButton(const char* id, IconId icon, const char* tooltip = nullptr, bool active = false, float sizeUnits = 24.0f);
// Buttons use the active compact/primary group frame height. Secondary = neutral fill with a border that turns violet on hover (Reset, Save, Change);
// Primary = violet fill with white text, for the key action of a card (Turn on ..., Download).
// Danger = red fill with white text, only for the confirming button of a removal.
enum class ButtonKind { Secondary, Primary, Danger, Accent }; // Accent: Secondary with a light accent label
// A button with a 20-unit icon before its label; true when clicked. "Label##id" hides the ##id part.
bool IconTextButton(const char* label, IconId icon, const char* tooltip = nullptr, ButtonKind kind = ButtonKind::Secondary);
// The same without an icon; minWidth (pixels, already x Unit()) for equal-width buttons like - / +.
bool TextButton(const char* label, const char* tooltip = nullptr, ButtonKind kind = ButtonKind::Secondary, float minWidth = 0.0f);
// Width of those buttons (for BeginControlRow)
float ButtonWidth(const char* label, bool withIcon, float minWidth = 0.0f);
// A custom control's closed text cut with "…" to maxW like the select rows (true when cut), and the full-text tooltip
bool FitClosedText(std::string_view text, float maxW, std::string& out);
void ShowFullText(std::string_view text);
// A name in `width` pixels with the current font: as it is, or cut with "…" before a number at its end ("Ethereal G… 7"),
// which tells it apart from the names beside it
std::string FitNameEnd(std::string_view text, float width);
// A place of the window's rail: icon over name (withLabel false: icon only, the name its tooltip). size in pixels
bool RailItem(const char* id, IconId icon, const char* label, bool selected, bool withLabel, bool dot, ImVec2 size);
// The places of one workspace as a row of 32 units. A narrower bar keeps the chosen place's icon alone, then takes a second row.
// Returns the clicked index, or -1. dot: something new there
struct SectionItem {
    IconId icon;
    const char* label;
    const char* badge = nullptr;
    const char* state = nullptr; // "Off": muted, after the name while there is room, else in its tooltip
};
inline constexpr float kSectionH = 32.0f;
int SectionBar(const char* id, int current, const SectionItem* items, int count, float width);
int SectionBarRows(int current, const SectionItem* items, int count, float width); // how many rows it takes
// A page as a tile (width in pixels, kTileH units high): icon, name and its state in one or two lines. A click opens it (*opened); on:
// its switch (nullptr: none, a chevron). attention: the state in the warning colour. True when the switch was clicked
inline constexpr float kTileH = 64.0f, kTileTallH = 76.0f; // (one line under the name; art, or a line that wraps)
bool FeatureTile(const char* id, IconId icon, const char* name, const char* detail, bool* on, bool enabled, bool attention, float width, bool* opened, bool tall = false);
// Its line would wrap at that width: the tiles of one group are then all `tall` (kTileTallH)
bool FeatureTileWraps(const char* detail, bool switched, float width);
// A thing to choose from a gallery (a style, a preset): a mark at the left (the icon, or artUnits kept free for the caller's
// own drawing, centred on Result::art), its name and one line (both already translated), a check while selected, and "more"
// (a menu button that shows on hover or focus; a right-click asks for it too): call OpenActionMenu then, and the menu hangs from
// that button or opens at the pointer. dashed: a way to add one.
struct ChoiceTileOptions {
    IconId icon = IconId::None;
    const char* name = "";
    const char* line = "";
    const char* chip = nullptr;
    IconId trailing = IconId::None; // at the right end: what a click does (Plus: adds it)
    float artUnits = 0.0f;
    float heightUnits = kTileH;
    bool selected = false, dashed = false, more = false, warning = false, lineAccent = false;
    bool wrap = false; // the line may take two lines (heightUnits leaves room for them)
    bool bare = false; // the surface alone: the caller draws what is on it
};
struct ChoiceTileResult {
    bool clicked = false, more = false, hovered = false;
    ImVec2 art; // the mark's centre
    ImU32 surface = 0;
};
ChoiceTileResult ChoiceTile(const char* id, const ChoiceTileOptions& o, float width);
bool ChoiceTileFits(const ChoiceTileOptions& o, float width); // its words are whole at that width
// Tiles side by side: how many of at least minUnits fit in the content width (at most max), and the width of each
int TileColumns(float minUnits, int max, float* width);
// A heading over a group of tiles, level with their edge; count: a muted number after it (-1: none)
void GalleryHeading(IconId icon, const char* text, const char* state = nullptr);
// A ring whose colour runs through the day, noon at the top and midnight at the bottom: colours[i] at 24 h * i / count.
void DayRing(ImDrawList* dl, ImVec2 centre, float radius, float thickness, const ImU32* colours, int count);
// While one lives, a hairline parts the rows: for lists of objects (shader packs, filters, saved reports); settings have none
struct ListLinesScope {
    ListLinesScope();
    ~ListLinesScope();
    ListLinesScope(const ListLinesScope&) = delete;
    ListLinesScope& operator=(const ListLinesScope&) = delete;

private:
    bool was_;
};
// A thing said, with nothing to set: icon, name and one line (already translated, may be null)
void FactRow(IconId icon, const char* name, const char* line);
// One line of the places column: a section (icon and name), or one of its parts (child: smaller, on a guide line).
// quiet: open, but a part of it holds the mark. state: a word at the right end ("Off"). Where the line is too narrow for
// all of it the name stays whole: "New" gives way to a dot, then the badge and the state (told in the tooltip). True when clicked
struct PlaceItem {
    IconId icon = IconId::None;
    const char* label = "";
    const char* badge = nullptr;
    const char* state = nullptr;
    bool child = false, selected = false, quiet = false, dot = false; // dot: something new there
    std::string changed; // what differs from the default there: a dot after the name, the text its tooltip
};
bool PlaceRow(const PlaceItem& item, float width);
// Underline tab bar at the top of a page: text with an optional small icon; the selected tab is white with a 2 px violet
// underline, the others muted (kText on hover); a hairline under the whole bar. Wraps onto another line when the tabs do
// not fit. kSpace4 of space follows it. True when the user picked another tab (*current is already set).
bool TabBar(const char* id, int* current, const char* const* labels, int count, const IconId* icons = nullptr);
// Segmented control: one row of choices (a vertical list when they do not fit the width). *current = index of the
// selected one (-1 = none of them, e.g. a custom value). True when the user picked another one. `compact` = the compact
// tab look used for sub-pages (Picture > Advanced). icons (optional, IconId::None for none) go before the labels.
// tooltips show on hover of each choice.
bool Segmented(const char* id, int* current, const char* const* labels, int count, const char* const* tooltips = nullptr, bool compact = false,
               const IconId* icons = nullptr);
// A row: label, description under it, then the segmented control on the full width. True when the choice changed (also
// by its Reset button). defaultIndex = the default choice (changed dot + Reset), kNoDefaultIndex = none.
// Choices that do not fit the control column, and four or more text choices, become a dropdown (SelectRow), unless
// SetNextRowSegments() was called: then they stay segments under the label, each as wide as its words.
bool SegmentedRow(const char* label, const char* description, const char* id, int* current, const char* const* labels, int count,
                  const char* const* tooltips = nullptr, const IconId* icons = nullptr, int defaultIndex = kNoDefaultIndex);
// The next SegmentedRow gets a small icon button right of its choices, one frame high (Capture's "Open the folder");
// consumed by that row, drawn or not. RowActionClicked: it was clicked in the last SegmentedRow.
void SetNextRowAction(IconId icon, const char* tooltip);
bool RowActionClicked();
// The next SegmentedRow keeps its segments where it would become a dropdown ("Dawn to dusk · Dawn · Day · Dusk")
void SetNextRowSegments();
// Standard single-choice row: label and description on the left, a dropdown in the shared control column on the right,
// with the same changed marker, hover Reset and search behavior as other setting rows. defaultIndex = the default choice;
// SetNextRowDefault(true) before it shows the changed marker (and Reset) at the default choice too, for a state the index
// alone does not show. stacked puts the same selector below its label at full width (file and preset dialogs); a row too
// narrow for the control column stacks too. controlWidth: kept for the callers, the column decides the width.
bool SelectRow(const char* label, const char* description, const char* id, int* current, const char* const* labels, int count,
               float controlWidth = 220.0f, int defaultIndex = kNoDefaultIndex, bool stacked = false);
// Whether the last SelectRow's dropdown list was open this frame (the language row merges every script's font then)
bool SelectRowOpen();
// The menu's dropdown on its own (SelectRow's closed control, for a list built by hand): `preview` (already the player's
// language) cut with "…" before the chevron and shown whole on hover; width in pixels, -1 = the rest of the line. While it
// returns true, submit DropdownItem rows, then ImGui::EndCombo().
bool BeginDropdown(const char* id, const char* preview, float width);
bool DropdownItem(const char* shown, bool selected); // one choice, its words under the field's: the chosen one on the selected ground with a check

// "Advanced" section: a hairline, then a muted chevron row, collapsed by default (the state is kept per id while the
// game runs). The open contents keep the card's columns and start kSpace4 under it; they use the same rows. When it
// returns true, submit the contents and call EndAdvanced().
// summary (optional, already translated): what is chosen inside, muted after the label ("Advanced  ·  PNG, 100%"), cut
// with "…" when it does not fit (whole on hover or focus); summaryChanged: in the light accent ("Changed · …")
bool BeginAdvanced(const char* id, const char* label = "Advanced", const char* summary = nullptr, bool summaryChanged = false);
void EndAdvanced();
// The old tree-node look (still used by the Frame Profiler); same contract as ImGui::TreeNode (TreePop when true).
bool AdvancedNode(const char* label);

// Styled slider row: label on the left and the value (muted) on the right on one line, the description under them, then a
// thin violet track with a white grab. The stored value is *v in [min, max]; what is shown is valueText, else format
// applied to *v x displayScale + displayOffset, in unit ("{} ms", translated; a sign, as % or x, stands in the format).
// leftLabel / rightLabel are muted end labels under the track ("Pink" ...
// "Warm white"); swatch (0 = none) draws a small colour square before the value; icon: only in the place of the
// row's own (ui/row_icons.h). `tooltip` is the description (always visible). defaultValue = the default (changed dot + Reset; kNoDefault =
// none). The track is the accent up to the grab (from zero on a range that crosses it), or a colour gradient (trackFrom -> trackTo) or the hue circle (hueTrack,
// the range is 0..360 degrees) over its whole length. Same return value as ImGui::SliderFloat, plus true when its Reset
// button was clicked; SliderCommitted() is IsItemDeactivatedAfterEdit of the last slider (or its Reset). Esc during a drag puts
// the value of the press back: true once with it, never SliderCommitted(), nothing reported.
struct SliderOptions {
    const char* format = "%.2f";
    const char* unit = nullptr;
    float displayScale = 1.0f;
    float displayOffset = 0.0f;
    const char* tooltip = nullptr;
    const char* leftLabel = nullptr;
    const char* rightLabel = nullptr;
    const char* valueText = nullptr;
    ImU32 swatch = 0;
    IconId icon = IconId::None;
    float defaultValue = kNoDefault;
    ImU32 trackFrom = 0, trackTo = 0; // both set = gradient track
    bool hueTrack = false;
    // MarkDefaultsScope's Left / Right step (Shift x10); 0: one shown unit for a "%.0f" format, else 1 % of the range
    float step = 0.0f;
};
bool Slider(const char* label, float* v, float min, float max, const SliderOptions& options = {});
// While one lives, every Slider with a default draws a quiet tick on its track at that value (Atmosphere: where the
// style's own value sits, whatever the range); a drag within 3 % of the range sits on it (its value amber for a moment),
// a double-click on the row or Home puts it back, Left / Right step (SliderOptions::step, Shift x10), and every changed
// row's hover Reset comes last, as "↺ <resetText>" (translated) where its label's line has room
class MarkDefaultsScope {
public:
    explicit MarkDefaultsScope(const char* resetText = "Style");
    ~MarkDefaultsScope();
    MarkDefaultsScope(const MarkDefaultsScope&) = delete;
    MarkDefaultsScope& operator=(const MarkDefaultsScope&) = delete;

private:
    bool was_;
    const char* wasText_;
};
// The snapshot's measurements (tools/atmosphere_snapshot): the last Slider drawn with this English label, screen rects,
// the grab's x range, its range, value, default, value colour and Reset (zero while hidden). "" stops
struct SliderProbe {
    ImVec2 rowMin, rowMax, trackMin, trackMax, resetMin, resetMax;
    float x0 = 0.0f, x1 = 0.0f, min = 0.0f, max = 0.0f, value = 0.0f, def = 0.0f;
    ImU32 valueColor = 0;
    int frame = -1;
};
void ProbeSlider(const char* label);
const SliderProbe& ProbedSlider();
bool SliderCommitted();
// The last Slider changed through its hover Reset (to defaultValue)
bool SliderWasReset();
// Esc just called off the drag of the last Slider, ColorField or DragNumber: its value is the press's (a row that shows one value for
// several puts back its own)
bool DragCalledOff();
// A number dragged in place, or typed after a double-click (ImGui::DragFloat); Esc calls the drag off
bool DragNumber(const char* id, float* v, float speed, float min, float max, const char* format, ImGuiSliderFlags flags = 0);
// Shorthand: percentage display (*v x 100, "%.0f%%"); tooltip = the description; def = the default; valueText (optional,
// translated here) replaces the number ("Mixed")
bool SliderPercent(const char* label, float* v, float min, float max, const char* tooltip = nullptr, float def = kNoDefault, IconId icon = IconId::None,
                   const char* valueText = nullptr);
// Numbers in the menu language's form: a decimal point between digits becomes a comma where the language writes one
// ("1.66 GB" reads "1,66 GB" in Portuguese, German, French...). Edits s in place.
void LocaleDecimal(char* s);
// A text that starts with an ISO date ("yyyy-mm-dd", optionally with a time) with that date in the menu language's own order
// and separators (dd/mm/yyyy in Portuguese, dd.mm.yyyy in German); English, Swedish and the CJK languages keep it.
std::string LocaleDate(std::string_view text);
// Where to wrap a text (translated, in the current font) in `avail` pixels so that it ends evenly: no one-word last line
// (a two- or three-line text whose last line is short wraps at the narrowest width that keeps its line count), no word cut
// in the middle and no number apart from its unit
float EvenWrap(const char* text, float avail);
// The shared control column's width for a row as wide as the space left here (pixels; 0 when too narrow): where
// sliders, dropdowns and segmented choices start, for custom controls that should line up with them
float ControlColumnWidth();
// A search field across the space left (the menu header's look in a card): the search icon inside its left end, the hint
// (translated), and a clear button inside its right end while it has text. True when the text changed.
bool SearchField(const char* id, const char* hint, char* buf, size_t size, bool* entered = nullptr);
// A one-line text field in the same dress (hint translated, may be null; width in pixels, -1: the next item's own). Returns what
// ImGui::InputText does; the item asked after it is the field
bool NameField(const char* id, const char* hint, char* buf, size_t size, float width = -1.0f, int flags = 0, int (*filter)(ImGuiInputTextCallbackData*) = nullptr);
// A rounded block set into the card (an open shader's values, an open lamp's rows): the window background, a hairline
// border, padding kSpace3 x kSpace2, as tall as its contents. ALWAYS call ImGui::EndChild(), whatever it returned.
bool BeginInsetPanel(const char* id);
// The previous signature (label, value, range, format)
bool SliderFloat(const char* label, float* v, float min, float max, const char* format = "%.2f");

// ---- cards ----
// A feature card: rounded panel, card colour, 1 px border, padding kSpace4 x kSpace3, auto height, kSpace4 below it.
// ALWAYS call EndCard(), whatever BeginCard returned; submit the contents only when it returned true (false = scrolled
// out of view).
bool BeginCard(const char* id, bool warning = false);
void EndCard();
void CardGap(); // the space a card leaves under itself, for a surface drawn by hand (tiles, a button at a page's end)
// Between a card's header and its body: a hairline with kSpace3 above and below. Call it only when a body follows.
void CardDivider();
// An optional small toggle button left of the header's switch (Picture's before / after), and optionally a "hold"
// icon button left of it (Picture's hold to compare: *held is true while the mouse button is held on it).
struct HeaderExtra {
    IconId iconOff = IconId::None;
    IconId iconOn = IconId::None;
    bool* value = nullptr;
    bool enabled = true;
    const char* tooltip = nullptr;
    bool clicked = false; // set by CardHeader
    IconId holdIcon = IconId::None; // None = no hold button
    const char* holdTooltip = nullptr;
    bool holdEnabled = true; // the hold button's own state (with `enabled`)
    bool held = false; // set by CardHeader
    const char* badge = nullptr; // optional warning-colour chip immediately left of the header switch
    const char* badgeTooltip = nullptr;
    const char* chipTooltip = nullptr; // the cost chip's tooltip (null: kCostChipTooltip)
    const char* titleBadge = nullptr;  // PageHeader: the sidebar's badge chip ("Beta") after a one-line title
    bool subtitleAccent = false;       // CardHeader: the subtitle in the light accent (a "Changed · …" status)
};
// Tooltip of the performance chips
inline constexpr const char* kCostChipTooltip = "Measured cost on your GPU per frame";
// The card's header row: violet icon, bold title, muted subtitle, the tooltip on hover (the feature description) and,
// when toggle is not null, the switch on the right (greyed out and inert when toggleEnabled is false; the title stays
// readable). chip (optional) = a small muted chip left of the switch (the GPU cost, "~0.4 ms"). HeaderExtra::badge
// (optional) draws a warning-colour label immediately left of the switch. True on the frame the switch was clicked.
bool CardHeader(IconId icon, const char* title, const char* subtitle, const char* tooltip, bool* toggle, bool toggleEnabled = true,
                HeaderExtra* extra = nullptr, const char* chip = nullptr);
// A card header with a live status and one action (Image > Capture): violet icon, bold title (translated), the status
// line under it as given (already translated) in statusRgb, with a small dot of that colour before it when dot, an
// optional text link after it (translated; on its own line when it does not fit), and a compact button on the right
// (under the text when the card is narrow; greyed out when !actionEnabled). chip: a small badge after the title, while it
// fits ("Beta"), with its tooltip. Draws nothing in the search results.
// Returns 1 when the button was clicked, 2 when the link was, else 0.
int CardStatusHeader(IconId icon, const char* title, const char* status, unsigned statusRgb, bool dot, const char* link, const char* action,
                     IconId actionIcon, ButtonKind kind, bool actionEnabled, const char* chip = nullptr, const char* chipTip = nullptr);
// An overview row (Overview page, a list inside one card): icon, name (clickable: *nameClicked), muted phrase under it,
// and on the right the switch (when on is not null) or a pill with rightText; chip (optional) left of them. Consecutive
// rows get dividers. True on the frame the switch was clicked (it reports "<name> turned on/off").
bool OverviewRow(const char* id, IconId icon, const char* name, const char* phrase, const char* tooltip, bool* on, bool enabled, const char* rightText,
                 bool* nameClicked, const char* chip = nullptr, const char* summary = nullptr, bool attention = false);
// A row that opens a page (Sky & Light's hub, a link row inside a card): the icon (None: no icon box), the name with the
// changed dot (tooltip "Changed from the style") while `changed` is set, a muted line under it (over two lines where one is too
// short, then cut with "…" and whole on hover), a chevron at the right; the whole row is one target with a hover fill and the nav focus ring. changed (already
// translated, may be empty): the line reads "Changed · <changed>", the word in the light accent. Draws nothing in the
// search results. FocusRow(name) pulses it. True when clicked. link false: the same row with nothing to open (no
// chevron, no hover fill, not focusable). tooltip: shown over a link row (a cut text shows its full text instead).
// changedTip: the changed dot's tooltip. changedLine false: the dot only, the line stays `line`
bool NavRow(const char* id, IconId icon, const char* name, const char* line, const char* changed = nullptr, bool link = true,
            const char* tooltip = nullptr, const char* changedTip = "Changed from the style", bool changedLine = true, IconId end = IconId::ChevronRight); // (end: a fold shows ChevronDown / ChevronUp)
// A title line's square button (36 units): a quiet fill and outline, the accent while held or on. *held: pressed now
// A drill-in page's title line: the back button in the place of a page's tile (44 units, tooltip "Back to <direct parent> (Esc)"),
// then the page's name in the page title's bold, cut with "…" when it does not fit; on the right HeaderExtra's hold and extra buttons
// (no switch). All names are already translated. The subtitle (one sentence) goes under the name. Returns count-1 when
// the back button is clicked, else -1. Draws nothing in the search results.
bool HeaderSquare(const char* id, IconId icon, const char* tooltip, bool on = false, bool* held = nullptr, float sideUnits = kHeaderButton);
int BreadcrumbHeader(const char* const* parents, int count, const char* page, const char* subtitle, HeaderExtra* extra = nullptr, float reserve = 0.0f);
// The sidebar's badge chip ("Beta", translated) with its top-left at pos; returns its size. Not an item.
ImVec2 BadgeChip(ImDrawList* dl, ImVec2 pos, const char* text);
// Text of a GPU cost chip ("~0.4 ms"), for the chip of a header; empty (no chip) when not measured (ms < 0)
std::string CostChipText(float ms);

} // namespace ApexUi

namespace ApexUi {
// ---- pickers (a dropdown of named files: Shaders' Look, Atmosphere's Style) ----
// The closed field: `current` (already the player's language) cut with "…" before the chevron and whole on hover, an
// optional lead icon before it (a missing file's warning). The list opens from the field's right edge leftwards, at
// least the field and at most 420 units (the card's width) wide, 200..520 units high (60% of the screen at most); the
// next item gets the keyboard focus when it opens (the search field). While it returns true, fill the list and call
// ImGui::EndCombo().
bool BeginPickerField(const char* id, const std::string& current, float fieldW, IconId lead = IconId::None, unsigned leadRgb = VioletTheme::kWarning);
// A list with a search over its rows and buttons under them: only the rows, drawn between these two, scroll (a row picked
// there does not close the list by itself). EndPickerRows draws the line over the buttons and returns their right edge
// (SameLineIfFits); then the buttons, and EndPicker in place of ImGui::EndCombo
void BeginPickerRows();
float EndPickerRows();
void EndPicker();
// The next BeginPickerField opens its list this frame, as if clicked (a menu's Rename shows the field in the list)
void OpenNextPicker();
// The next PickerRow that has a menu opens it this frame (the offline snapshot's view of a list item's ⋯)
void OpenNextPickerRowMenu();
// A quiet group label of the list (translated here), a line between groups; groups counts the labels drawn
void PickerGroup(const char* label, int& groups);
// The list's empty line (translated here)
void PickerEmpty(const char* text);
// One file of the list: 36 units high (with `detail`, already translated, muted under the name), the chosen one on the
// selected ground with a check, the name cut with "…" and whole on hover or focus. lead (optional): its own button at the
// row's left end in leadRgb, or faint and the text colour on hover when leadRgb is 0 (a favorite star; *leadClicked when
// clicked, leadTip on hover). menu (optional): the ellipsis
// button at the right end with these items (English, translated here; menuEnabled optional). Returns -1 for nothing,
// 0 when the row was picked, 1 + k when menu item k was chosen.
int PickerRow(const char* id, const std::string& name, const std::string& detail, bool selected, const char* const* menu = nullptr,
              const IconId* menuIcons = nullptr, int menuCount = 0, const bool* menuEnabled = nullptr, IconId lead = IconId::None,
              unsigned leadRgb = 0, bool* leadClicked = nullptr, const char* leadTip = nullptr);
// A row of the list turned into its rename field (as tall as the rows) with Cancel and Rename. focus: set to focus the
// field (cleared here). *edited: the text changed this frame. problem: why this name can't be used (English), under the
// field, with Rename disabled. Returns 0 for nothing, 1 for Cancel or Esc, 2 for Rename or Enter.
int PickerRenameRow(char* buf, size_t size, bool& focus, bool* edited = nullptr, const char* problem = nullptr);
// The footer of the "Save your changes to …?" dialog: CardDivider is the caller's; Discard them on the left, Cancel and
// the primary save (its label) on the right, one under the other when narrow. Returns 0 for nothing, 1 Discard them,
// 2 Cancel, 3 save.
int SaveChangesFooter(const char* saveLabel);
// The question before something no Undo brings back, in the place of the thing's own row: `question` and `detail` (both already
// translated), Cancel and the red action. It scrolls into view when it appears; asked with the keyboard, its Cancel has the
// focus and the button that asked gets it back. Other words in the search answer Cancel. Returns 0 for nothing, 1 Cancel, 2 the action
int ConfirmRow(const char* question, const char* detail, const char* action, IconId icon = IconId::None, bool warn = false);
// Before the next control of a wrapping group: on the same line when it still ends before `right` (screen x), else on
// the next
void SameLineIfFits(float w, float gap, float right);

bool ProfileChoiceRow(const char* id, IconId icon, const char* name, const char* description, bool selected);
// Identified action popup. Title is already translated (or a player-entered name). Opened by OpenActionMenu (or a header
// square's click) it hangs under that button, its edge on the button's nearer side, above it when there is no room below;
// else where it was opened. Always inside the menu window, at most its width less kSpace4 a side (longer labels wrap).
bool BeginActionMenu(const char* id, const char* title, float minimumWidth = 210.0f);
// ImGui::OpenPopup(id) with the last item (the button clicked) as the menu's anchor
void OpenActionMenu(const char* id);
// One action: the accent icon in the menu's icon column, the label beside it (translated here), kMenuRow high; disabled
// greys both and ignores the click. why: what else greys it now ("" : nothing), said under the pointer while it is enabled
// (disabled alone: there is nothing for it to do, and nothing to say)
bool ActionMenuItem(const char* label, IconId icon, bool enabled = true, std::string_view why = {});
// A line between groups of an action menu's items
void MenuSeparator();
void EndActionMenu();

// Where the last frame drew the drill-in header's parts and the open action menu's items, in screen pixels: the offline
// snapshot's rect checks (tools/atmosphere_snapshot)
struct ProbeRect {
    ImVec2 min, max;
};
struct LayoutProbe {
    ProbeRect back, hold, more, title, block; // block: the title with its sentence
    bool hasHold = false, hasMore = false;
    float contentRight = 0.0f;             // the header's right edge (the cards')
    ProbeRect menu;                         // the open action menu's window (empty: none)
    ProbeRect anchor;                       // the button it hangs from (empty: placed where it was opened)
    int items = 0;                         // its items (up to 16): rows, icons, the label's first-line box
    ProbeRect item[16], icon[16], text[16];
};
LayoutProbe& Probe();
}
