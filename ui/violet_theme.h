#pragma once
// The design system of the Apex menu: colours, corners, movement, the global ImGui style of Apex's own ImGui context, and the fonts.
// Apex owns its ImGui context (separate from official S3SS's), so the style is global: the overlay sets it when it creates
// the context and when the launcher's colours change (framework/overlay.cpp). Sizes are in 1080p pixels; the overlay scales the style and the fonts
// with the resolution (1080p = 1, 4K = 2) and the user's text size.
//
// Fonts: Segoe UI (segoeui.ttf) and Segoe UI Semibold (seguisb.ttf, else Bold) for titles; missing files fall back to ImGui's default
// font. Segoe UI covers Latin, Greek and Cyrillic; the Japanese, Korean, Chinese and Thai menu languages merge a Windows
// font into both (LoadFonts). The icons are a font of their own, in the module (ui/icons.h).
#include "imgui.h"
#include <map>
#include <string>

namespace VioletTheme {

// Control heights at the reference scale; colour and size are independent.
inline constexpr float kControlCompact = 30.0f;
inline constexpr float kControlPrimary = 36.0f;
inline constexpr float kControlIcon = 16.0f;

inline constexpr float kControlPadding = 10.0f;
inline constexpr float kPrimaryPadding = 14.0f;
inline constexpr float kControlIconGap = 6.0f;
inline constexpr float kCheckboxSize = 20.0f;

// Corners, Apex Launcher's scale (Design/Tokens.cs Radius): tag, control, tile, card, panel or dialog.
inline constexpr float kRadiusTag = 6.0f;
inline constexpr float kRadiusControl = 8.0f;
inline constexpr float kRadiusTile = 10.0f;
inline constexpr float kRadiusCard = 12.0f;
inline constexpr float kRadiusPanel = 16.0f;

// Movement in seconds, the launcher's scale (Design/Tokens.cs Motion): a hover or press, a change of state, a page.
inline constexpr float kMotionFast = 0.12f;
inline constexpr float kMotionBase = 0.20f;
inline constexpr float kMotionSlow = 0.32f;
inline constexpr float kMotionPage = 0.22f;   // a page opened or gone back from slides in
inline constexpr float kMotionWindow = 14.0f; // per second: how fast the window clears for a drag or a peek
inline constexpr float kMotionFollow = 20.0f; // per second: how fast a mark or a scroll follows its target

// Colours (0xRRGGBB). Apex Launcher is their only source: it writes the theme the player chose there, dark or light, to
// [ui] theme_ui_* (installer/ApexSetup/Design/Themes.cs MenuColours), and the menu reads it when it starts and again when
// the file changes. The values here are the launcher's Amethyst in dark, for a game started without the launcher.
// Use a token for its job, never for its shade: in light the order from dark to light is the other way round.
inline unsigned kWindowBg = 0x090909;    // the window behind the cards
inline unsigned kSidebarBg = 0x040404;   // the workspace rail
inline unsigned kCardBg = 0x111111;
inline unsigned kPopupBg = 0x1B1B1B;     // dialogs, dropdowns, menus and tooltips: opaque
inline unsigned kHoverBg = 0x161616;     // a row under the mouse
inline unsigned kFieldBg = 0x1D1D1D;     // inputs, dropdowns, secondary buttons, neutral pills, icon tiles
inline unsigned kSelectedBg = 0x232323;  // the selected place, a field or button under the mouse
inline unsigned kCardBorder = 0x1F1F1F;
inline unsigned kInputBorder = 0x2E2E2E; // the edge of a control; a switch's track when it is off
inline unsigned kInputBorderHover = 0x484848;
inline unsigned kText = 0xFFFFFF;
inline unsigned kTextSoft = 0xC1C1C1;    // places and secondary actions
inline unsigned kTextMuted = 0x959595;   // descriptions
inline unsigned kTextFaint = 0x4D4D4D;   // handles and marks that should not compete with the text
inline unsigned kAccent = 0xBA92FE;      // a switch that is on, a slider's fill, the selected mark, icons that stand out
inline unsigned kOnAccent = 0x140D20;    // what is drawn on the accent
inline unsigned kAccentText = 0xCFB7FD;  // words in the accent: links, changed values, what is chosen
inline unsigned kAccentSoft = 0x25202E;  // the accent as a quiet fill behind kAccentText or kText
inline unsigned kAccentLine = 0x584576;  // the edge of something chosen
inline unsigned kGradientFrom = 0x9152E3; // the main button: the theme's gradient, left to right, as the launcher's
inline unsigned kGradientTo = 0x6343EE;
inline unsigned kOnGradient = 0xFFFFFF;  // its words and icon
inline unsigned kError = 0xF97676;
inline unsigned kWarning = 0xEFB656;
inline unsigned kSuccess = 0x5BD295;
inline bool g_light = false;             // the launcher's light mode: only for shadows and pictures, a colour is a token

// The launcher's colours by their key in [ui]. Any thread: they are used from the next frame. A missing or malformed value
// keeps the built-in one, except that a file of an older launcher (only theme_accent...) still gives its accent.
void OfferColours(const std::map<std::string, std::string>& keys);
// Before a frame (overlay): takes the colours offered since the last one; true when the style must be applied again.
bool TakeColours();

// 0xRRGGBB (+ alpha) as an ImVec4 (for PushStyleColor / GetColorU32, which apply the disabled alpha)
ImVec4 Col(unsigned rgb, float alpha = 1.0f);

// After ImGui::CreateContext and after TakeColours (overlay): the style and colours at 1080p sizes.
void ApplyStyle(ImGuiStyle& style);
// Once, right after ImGui::CreateContext (overlay), before the first frame: adds the fonts to io.Fonts.
void LoadFonts(ImGuiIO& io);
// Before each NewFrame (overlay, outside a frame): rebuilds the fonts when the scripts in use changed (another menu
// language, or the language list was opened or closed a while ago). Cheap when nothing changed.
void UpdateFonts(ImGuiIO& io);
// During a frame: the language list is open, so every language's native name must render (merges the CJK fonts for a
// short while; violet_theme.cpp explains the memory trade-off)
void RequestAllScripts();

ImFont* RegularFont(); // nullptr = ImGui's default font
ImFont* BoldFont();    // nullptr = same as the regular font
ImFont* IconFont();    // the menu's icons (ApexUi::DrawIcon)
// Size the fonts were added at (1080p pixels, before FontScaleMain); use it for PushFont(font, BaseFontSize() * k).
float BaseFontSize();

} // namespace VioletTheme
