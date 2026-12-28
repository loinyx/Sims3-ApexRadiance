#pragma once
// Sky & Light (docs/features/sky-and-light.md): a Look replaces the weather curves, the per-weather sky values, SkyCommon
// and LightingCommon with a lighting mod's, as the game would load them, and puts the game's back when it is turned off.
//
// Game code (Steam 1.67.2: every site byte-checked; other builds: found by signature, CALL targets checked, a group
// missing an id keeps its part the game's):
// - Curves. The 5-weather blend FUN_00C170A0 (0x00C170F0) and the cloud colours FUN_00C17140 (0x00C1719F) call the
//   key evaluator FUN_00C16DD0 with ECX = a curve of the weather timeline T (EBX = T). The call is pointed at a naked
//   thunk that passes a Look's own {begin, end} keys for that slot (1 + w*26 + s) to the same evaluator.
// - Loads. After the per-weather loader FUN_00C18880 (0x00D6D876, reload 0x00C6D7EB), the SkyCommon parser FUN_00C128C0
//   (0x00C1609D, reload 0x00C6D828 when its bytes are the game's) and the LightingCommon parser 0x006C3080 (0x006C34D1)
//   the Look's values are written, the game's kept to put back. The sunrise / sunset copy for scripts (0x00C6248B) and
//   the full-moon lighting switch (0x00786BE3) keep the game's values and sections.
// - Live switches are made on the thread that evaluates the curves (the sky update), at its next curve read.
#include <string>
#include <utility>
#include <vector>

namespace SkyLight {

inline constexpr const char* kName = "SkyLight";

// Night Lights' Night color changed (at Present, in a world): the sky takes it while paused too, and once the slider is let go the
// light outside, captured from the sky for hours ahead, is captured again
void NightColorMoved(bool letGo);

// A style's fade is changing the rooms' light, or did a moment ago (LotLightingMotion solves them in the background)
bool RoomsFading();

// The menu's pages of Sky & Light (render thread): a hub (the Style card and one row per part of the world) and
// one drill-in page per part (Weather its own with Seasons). Shadows (Sun Shadows' own setting, the same in every style)
// and Hours (the Hour & weather studio, from the hub or a page's link) are drill-ins of the menu too. The index is never saved.
// Every page draws its own cards; the menu draws the title line (hub header or breadcrumb) and greys a page while off.
enum class Page : int { Hub, Sun, SkyClouds, Fog, Water, Night, Lamps, Overall, Weather, Shadows, Hours, Count };
// The page a page's own link or row asked for (the Weather row): once true, then cleared
bool TakePageRequest(Page& page);
// What changed on a part's page since the style was saved, translated ("Sunrise, Waves"; "" when nothing). Sub-pages
// count on their parent's row
std::string PageChanges(Page page);
// A row name after the first in such a list ("Reach, softness"): sentence case, its first letter in lower case; German
// nouns and names that start with an acronym keep theirs
std::string LowerInList(std::string name);
// Seasons (EP8) is installed: it brings the weathers other than clear (the Weather page, Edit weather)
bool SeasonsInstalled();
// The snapshot's views without Seasons (0), with it (1), or as installed (-1)
void OverrideSeasons(int on);

// The hub's Style card: Style (the list of styles, its ⋯ beside it: DrawStyleActions), the "still in Mods" row, one
// message, Import a lighting mod… on the first run and the footer (Put back, Save or Save as my style) while there is
// something to commit
void DrawStyleCard();
// Under it: every style as a tile, and the ways to add one
void DrawStyleGallery();
// The bar with the changes not saved in the style yet (Undo changes, Save), at the bottom of an Atmosphere page (shown);
// screen coordinates, its height returned (0: nothing to say)
int ChangeCount(); // how many settings of the style in use the player changed
float ChangesBar(float left, float right, float bottom, float pad, bool shown);
// The Style card's ⋯ menu (open: it was clicked this frame): save, duplicate, rename, delete, import, export, folder, put back
void DrawStyleActions(bool open);
// The snapshot's views: the Style ⋯ open (1), the style list open (2), then its first own style's ⋯ open (3); 0 none
void ShowStyleMenu(int view);
// The Style card's dialogs; after the card, outside anything that greys it
void DrawStyleDialogs();
// A drill-in page has rows off the style as saved (its header's ⋯ Put back <page> is enabled)
bool PageChanged(Page page);
// Every row of the page and its sub-pages back to the style as saved (name: the page's title, translated, for the toast)
void PutBackPage(Page page, const char* name);
// A drill-in page's state line under its sentence while Atmosphere is on: no world loaded, else on Sun, Night and Lamps the
// time of day when their rows do not show now. Nothing in the search results. True when it drew a line
bool DrawPageState(Page page);
// Every page row has a description and an info tooltip (the exact effect and the game's INI key); the main rows edit every
// weather and hour; Sun, Sky & clouds, Water and Night link to the studio for one weather or hour ("Adjust … by hour in the
// studio"), Fog's Advanced edits haze for one weather or one part of the day ("<row>, as picked")
void DrawSunPage();      // Daylight, Dawn and dusk, Day hours, The sun in the sky (the disc, the style's pictures)
void DrawSkyCloudsPage(); // Sky (with the Sunset sky), Clouds, each ending with its link to the studio
void DrawWeatherPage();  // One card: how often each weather comes, how long it stays (with Seasons)
void DrawFogPage();      // Fog, haze, under water, Advanced (weather and hours)
// Waves, reflections, ripples, the row to its colors through the day
void DrawWaterPage();
// Night Lights' card (moonCard: drawn as it is, never greyed with this page), then Darkness, moon and stars (night
// brightness, night sky brightness, warmth, shade, haze, stars, moon size, full moon nights; a link to the studio).
// skyOff: the style's card greyed, offNote (Atmosphere is off) drawn above it
void DrawNightPage(const std::string& skyOff, void (*moonCard)(), void (*offNote)()); // skyOff: why its own rows are greyed (empty: Atmosphere is on)
void DrawLampsPage();    // the style's lamps, warmth, brightness, street glow, and a put back for single lamps' old edits
void DrawOverallPage();  // two cards: All light (brightness, contrast, color, grey tone, tint) and Glow (strength, what glows, by day)
// The Hour & weather studio (docs/features/sky-and-light.md): one part's colour through the day in one weather or all
// four, as a graph of points the player adds, moves, recolours and removes
void DrawHoursPage();
// Opens the studio from a page on a part (StudioParts' index) and, moment >= 0, zoomed to that moment (0 Night ..
// 5 Evening), in Any weather; Back returns to that page
void OpenStudio(Page from, int part, int moment = -1);
// Pages with hourly parts (Sun, Sky & clouds, Water, Night) and the studio on their first part
bool PageHasStudio(Page page);
void OpenStudioFor(Page page);
// The parts with any hour changed (the hub's Studio row)
int StudioChangedParts();
// The Weather row's line: the weather that comes most often and how often the weather changes
std::string WeatherSummary();
Page HoursFrom();
// The title line's ⋯ was clicked: the studio opens its menu
void OpenHoursMenu();
// Esc on the studio: closes Put back's question, else lets the selected point go; false when there was neither
bool HoursBack();
// Esc on Atmosphere: closes the rename field of a style's tile; false when none is open
bool CancelRename();
// The studio on a part, a weather (0..3, 4 Any), zoomed to a moment (-1: the whole day), the point nearest pickHour
// (clock hour at 6/18 sun times; -1: none), menu 1 its ⋯, 2 Copy this part, 3 Copy one moment; confirm: Put back's
// question. The snapshot's views
void ShowStudio(int part, int weather, int moment, float pickHour, int menu = 0, bool confirm = false);
// Undo and redo of every Atmosphere change (the style and its edits): a step per gesture, Ctrl+Z / Ctrl+Y on its pages
size_t HistoryDepth();
// The depth before this frame's change; false when the frame changed nothing (the toast's Undo goes back to it)
bool TakeHistoryMark(size_t& depthBefore);
void UndoTo(size_t depth);
bool Undo();
bool Redo();
// Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z while no text field is typed in; true when one was applied
bool HistoryKeys();
// Fog's Advanced on a weather (0 every weather, 1 + w) and a part of the day (0 dawn to dusk, 1 + kDawn..): the snapshot's views
void ShowPick(int weather, int part);
// The Night brightness row (Darkest .. Brightest, one value for every weather): a row inside a card, any layout can call it
void DrawNightBrightnessRow();
// Every menu frame, on any page: deleted style files go to the Recycle Bin once their undo toast is gone, and the
// result of an export, a recycle or an import reaches the Sky style card's line (an import also chooses its style)
void MenuFrame();
// Under the hub's title: starts the scan of Mods the Style card's "still in Mods" row reads
void DrawPageNotes();
// The Overview row's detail, translated: the style's name, "<name> · changed" while it has edits
std::string StyleSummary();
std::string StyleName();
bool StyleEdited();
void DrawStyleDial(float x, float y, float radius); // its day as rings of its colours (Home)
void DrawDialOf(const std::string& style, float x, float y, float radius); // another style's, as it was saved
std::string NameOf(const std::string& style); // a style id as the menu shows it
// A sky style's file text shown under this id until the next one ("" none): the review of a file before it is imported
inline constexpr const char* kPreviewStyle = "file:preview.new.apexsky";
void PreviewStyle(const std::string& text);
// The parts an import left out, translated ("the lamp list and the water"; "" when none)
std::string LeftOutText(const std::vector<std::string>& ids);
// The packages in Mods that change the sky (path, file name), from the last scan; asks for a scan when it is old
std::vector<std::pair<std::wstring, std::string>> LightingModsInstalled();
// The style is Game with no edits: Apex writes nothing to the sky (the page's hold eye has nothing to show)
bool GameUnchanged();
// The page's hold eye, every frame the page draws: the game's own sky while held, back on release (a 0.25 s fade)
void HoldGameSky(bool held);

} // namespace SkyLight
