#pragma once
// Night Lighting (NightTerrainRelight): what the menu may read and draw of it. The settings, their TOML keys, defaults
// and live install/uninstall rules stay in patches/night_terrain_relight_patch.cpp; these functions only draw them.
// All of them: render thread, inside the menu's ImGui frame. The Draw*Card functions open and close their own card
// (ApexUi::BeginCard / EndCard, one PushID each) and do nothing when the feature does not exist.
#include <string>

namespace NightLighting {

// The game's night level as Night Lighting read it at the last Present (lightMgr+0xF0: 0 = day, 1 = night; the feature
// treats > 0.99 as night). False while no world is loaded or the feature is off. Render thread (the menu).
bool MenuNightLevel(float& level);
// True while Night Lighting runs with no moonlight (luar = 0, its default): the moon colour is 0 at full night, so the
// sun and moon shadow, which only takes that light away, shows nothing then. Render thread (the menu).
bool NoMoonlight();
// (Moonlight, luar, and Night color are rows of the Nights card on Sky & Light > Style: DrawMoonRows.)
// The Sims switches (Body hair fix, Natural Sim lighting): Night Lighting's settings, read by the Sim shader rewrites in
// features/sun_shadows.cpp whether Night Lighting or Sun Shadows is on or not; false before the settings load and while
// Apex is turned off (or All effects is off with Night Lights). Any thread.
bool BodyHairFix();
bool NaturalSims();
bool SimsLoaded(); // the two above hold the saved settings (PublishSims ran once)
// Smooth lamp light on Sims (on by default): ObjectLightBridge keeps a lamp under the rig's luminance cut on a Sim's rig, its
// light faded towards 0, instead of dropping it. False before the settings load and while Apex is turned off. Any thread.
bool SimSmoothLight();

// Every-Story Ground Light (SplitLevelGroundLight) is on only because official Sims3SettingsSetter's own fix already
// does the same (Apex wrote nothing). Implemented in patches/split_level_ground_light_patch.cpp.
bool SplitLevelProvidedByS3SS();

// The "Refresh lights" shortcut (Hotkeys): the terrain, every lot and every room light again, the object rigs gather
// again (what turning Night Lighting off and on did). Nothing while Night Lighting is off. Render thread.
void RefreshAll(const char* why = "shortcut", bool terrain = true, bool rooms = true); // terrain false: lots, rooms and rigs only (after a load); rooms false: leaves the rooms to a relight already made
// The same once the changes rest (1 s after the last call): any lighting setting changed (menu, profile, undo, reset, the
// upper floors switch). Nothing while Night Lighting is off or no world is loaded when it runs. Render thread.
void RefreshSoon();
// Queue a deep lighting restart at the next frame boundary. Does not change settings.
void Restart();
// The world is on screen after a load (false during load screens; only kept while Night Lighting runs). Render thread.
bool WorldLive();
// The load is over (the after-load refresh ran, or 10 s after WorldLive): false during the game's interactive loading
// screen, which already draws terrain. Gates the start note, the menu and Depth Blur. Render thread.
bool LoadSettled();

// ---- menu: Lighting page (tabs Overview / Outside / Inside & floors / Game fixes) and Water & Snow page (tabs Water / Snow) ----
// Overview tab: three balanced intensity choices, custom status and explicit choice undo.
void DrawLightingBalance();
// The lighting balance a set of saved values makes, by its name in the menu ("Custom balance" for none of them)
inline constexpr int kBalanceValues = 6;
inline constexpr const char* kBalanceKeys[kBalanceValues] = {"luzNoChao", "forcaNosObjetos", "forcaLuzPorPixelNosObjetos", "forcaNasCercas", "forcaNasParedes", "forcaNosTelhados"};
const char* BalanceName(const float (&values)[kBalanceValues]);
// Sky & Light > Night: Moonlight and Night color (still Night Lights' settings and keys) and, while the rooms follow Night
// color, the note that says so with Open (openRooms: Lighting > Inside & floors)
void DrawMoonRows(void (*openRooms)());
void DrawRefreshCard();
// Outside tab: ground and lots, with its brightness group
void DrawGroundCard();
// Inside & floors tab: lamp light between the floors of a house. drawUpperFloorRow draws the "Upper floors light the ground" row
// (the SplitLevelGroundLight feature's own switch, owned by the menu), first in the card.
void DrawStoriesCard(void (*drawUpperFloorRow)());
void DrawObjectsCard();   // Outside tab (objects and trees)
void DrawBuildingsCard(); // Outside tab (walls and roofs)
// Inside & floors tab (rooms at night, below the Stories card). openNightColor shows Sky & Light's Night color row,
// the rooms' tone while they follow it (DrawRoomToneRows inside: Follow Night color, then Blue tint or that note).
void DrawRoomsCard(void (*openNightColor)());
void DrawLightDetailCard(); // Inside & floors tab (lamp light detail on walls and floors, read at startup)
void DrawGameFixes();     // Game fixes tab: the corrections of game bugs, one card per area
// The Sims cards (Game fixes tab: Body hair fix; Overview tab: Natural Sim lighting). They work while Night Lights is off,
// so the page draws them outside its greyed tabs.
void DrawSimFixesCard();
void DrawSimLightingCard();
void DrawWaterCard();     // Water tab: lamp glow on ponds (not the shore reflection)
void DrawSnowCard();      // Snow tab

// ---- menu: Water & Snow page, Water tab (Water Reflections card) ----
// Shore reflection strength (reflexoNoLago, 0..3, default 1; 0 = off). It is drawn in the lake pass of Night Lighting,
// which reads the scene depth of Depth Blur. Set saves the config like any Night Lighting option.
float ShoreReflection();
void SetShoreReflection(float strength);

// ---- menu: Performance page, Lamp lighting card ----
// The mode (lampLightingMode): 0 Classic (the game's room solves with every correction), 1 Instant (the default since 14/10; the
// active lot's outdoor lamps drawn on the GPU with shadows into every story's outside maps). Set saves the config.
int LampMode();
void SetLampMode(int mode);
// Developer Tester tab: the player options it shows, by TOML key ("luzDeForaPelasAberturas", "luzInternaPelasAberturas",
// "portasBloqueiamLuz"); set as their own switch would (saved, pushed at the next Present). Unknown keys: false, nothing.
bool TesterOption(const char* key);
void SetTesterOption(const char* key, bool value);
// Why this device cannot run Instant (English, for the log and a translated note), empty when it can or it is not known yet
std::string InstantUnavailable();
// The last measured GPU time of an Instant relight (ms), -1 while Instant is off or nothing was measured
float InstantGpuMs();
// Why Instant is chosen but does nothing now (English, translated by the menu), empty when it runs or is not chosen
std::string InstantInactive();

// ---- menu: Developer page (development build) ----
// Status, census, false colour, rebuild / relight buttons, light diagnostics, the light probe, counters and the generic
// list of every individual option.
void DrawDeveloper();

} // namespace NightLighting
