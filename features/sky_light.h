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

namespace SkyLight {

inline constexpr const char* kName = "SkyLight";

// The menu's pages of Sky & Light (render thread): a hub (the Style card and one row per part of the world) and
// one drill-in page per part; Weather (under Sky & clouds) is a sub-page. Shadows (Sun Shadows' own setting, the same in
// every style) and Hours (By hour and weather, opened from Sun, Sky & clouds or Water) are drill-ins of the menu too. The index is never saved.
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

// The hub's Style card: Style (the list of styles, its ⋯ beside it: DrawStyleActions), the "still in Mods" row, one
// message, Import a lighting mod… on the first run and the footer (Put back, Save or Save as my style) while there is
// something to commit
void DrawStyleCard();
// The Style card's ⋯ menu (open: it was clicked this frame): Export…, Open the Sky styles folder
void DrawStyleActions(bool open);
// The Style card's dialogs; after the card, outside anything that greys it
void DrawStyleDialogs();
// A drill-in page has rows off the style as saved (its header's Put back <page> shows)
bool PageChanged(Page page);
// Every row of the page and its sub-pages back to the style as saved (name: the page's title, translated, for the toast)
void PutBackPage(Page page, const char* name);
// A drill-in page's state line under its sentence while Atmosphere is on: no world loaded, else on Sun, Night and Lamps the
// time of day when their rows do not show now. Nothing in the search results. True when it drew a line
bool DrawPageState(Page page);
// Every page row has a description and an info tooltip (the exact effect and the game's INI key); the main rows edit every
// weather and hour; Sun, Sky & clouds, Water and Night open By hour and weather for one weather or hour ("Change by hour and
// weather"), Fog's Advanced edits haze for one weather or one part of the day ("<row>, as picked")
void DrawSunPage();      // Daylight, Dawn and dusk, Day hours, The sun in the sky (the disc, the style's pictures)
void DrawSkyCloudsPage(); // Sky (with the Sunset sky and its hour-by-hour link), Clouds with the Weather row, each with its By hour and weather row
void DrawWeatherPage();  // One card: how often each weather comes, how long it stays (with Seasons)
void DrawFogPage();      // Fog, haze, under water, Advanced (weather and hours)
// Waves, reflections, ripples, the Water & Snow note (openWaterSnow: its Open), the row to its colors through the day
void DrawWaterPage(void (*openWaterSnow)());
// Night Lights' card (moonCard: drawn as it is, never greyed with this page), then Darkness, moon and stars (night
// brightness, night sky brightness, warmth, shade, haze, stars, moon size, full moon nights; a row to By hour and weather).
// skyOff: the style's card greyed, offNote (Atmosphere is off) drawn above it
void DrawNightPage(bool skyOff, void (*moonCard)(), void (*offNote)());
void DrawLampsPage();    // the style's lamps, warmth, brightness, street glow, and a put back for single lamps' old edits
void DrawOverallPage();  // two cards: All light (brightness, contrast, color, grey tone, tint) and Glow (strength, what glows, by day)
// By hour and weather: the light, sky, clouds or water of one weather at six moments and any added hour, with their colors and
// three views over every part (warmth, brightness, color strength); Only this shows one curve's every point
void DrawHoursPage();
// Opens By hour and weather from a page's row on a subject (0 Daylight, 1 Sky, 2 Clouds, 3 Water) and, moment >= 0, on that
// moment (0 Night .. 5 Evening; else the last one shown), in Clear; Back returns to that page
void OpenHours(Page from, int subject, int moment = -1);
Page HoursFrom();
// The title line's ⋯ was clicked: the page opens its menu
void OpenHoursMenu();
// Esc or Back on By hour and weather: closes Fine-tune by the hour; false when it was closed
bool HoursBack();
// By hour and weather on a subject and a moment (0 Night .. 5 Evening), Fine-tune open on a part (-1: closed) with a
// point picked or none: the snapshot's views
void ShowHours(int subject, int moment, int part, bool pickPoint = true);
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
// The style is Game with no edits: Apex writes nothing to the sky (the page's hold eye has nothing to show)
bool GameUnchanged();
// The page's hold eye, every frame the page draws: the game's own sky while held, back on release (a 0.25 s fade)
void HoldGameSky(bool held);

} // namespace SkyLight
