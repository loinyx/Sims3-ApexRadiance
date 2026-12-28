// The menu's What's new list (see apex_changelog.h). One short line per change, in the player's words.
#include "apex_changelog.h"
#include <iterator>

namespace ApexChangelog {

namespace {

constexpr const char* k500Added[] = {
    "Atmosphere (Beta): replaces lighting mods, no restart",
    "Atmosphere: Ethereal Glow, Director's Cut",
    "Atmosphere: edit sun, clouds, fog and more",
    "Atmosphere: colors for each hour",
    "Atmosphere: water for sea, lakes and ponds",
    "Atmosphere: keep, export or import a style",
    "Atmosphere: Night brightness, Day hours",
    "Window Sunlight: the sun comes in (off at first)",
    "Window Sunlight: light shafts, moon and lamps",
    "Plants & Grass: 3D plants (off at first)",
    "Plants & Grass: lawns with blades of grass",
    "Storms & Tornadoes: wind, puddles, debris",
    "Storms & Tornadoes: a rare tornado",
    "Shadows: Shadow length for a low sun",
    "Shadows: bushes cast shadows (off at first)",
    "Shadows: night shadows follow the moon",
    "Shadows: Sims' hair casts a shadow",
    "Shadows: trees shade bushes and plants",
    "Nights: Night color, how blue nights look",
    "Nights: Moonlight, how bright the moon is",
    "Nights: rooms can follow Night color",
    "Sims: Natural Sim lighting",
    "Sims: lamp light fades in as Sims come near",
    nullptr};

constexpr const char* k500Improved[] = {
    "Menu: a new design in your Apex Launcher theme",
    "Menu: pages in World, Image and Game",
    "Presets: pick the parts to save, share or apply",
    "Shadows: reach farther, with softer edges",
    "Shadows: outside walls get soft edges too",
    "Shadows: Softness works without a restart",
    "Shadows: steady tree shadows on plants",
    "Shadows: sun glints stay dark in shade",
    "Nights: moon shadows never darken lamps",
    "What's new: simpler, with a version picker",
    "Apex Launcher goes back from a beta when you choose Stable and apply",
    nullptr};

constexpr const char* k500Fixed[] = {
    "Shadows: no flicker as day turns to night",
    "Build mode: no night sky at midday",
    "Game: no crash while finding a free spot",
    "Sims: faint body hair and skin show again",
    "Sims: eyes keep their catch light",
    nullptr};

constexpr const char* k500Highlights[] = {
    "Longer, softer shadows", "Sunlight through your windows", "Plants and lawns in 3D", "Storms with a rare tornado", "Nights you can tune", "Sims lit more naturally", "Steady light at dawn and dusk", nullptr};

constexpr const char* k500HighlightLines[] = {
    "Shadow length, softer walls, bushes", "Sunlight on the floor, light shafts", "3D plants, blades of grass, a breeze", "Wind, puddles, falling trees", "Night color, Moonlight, moon shadows",
    "Natural Sim lighting, hair shadows", "No more flicker as day turns to night", nullptr};

constexpr const char* k500HighlightIcons[] = {"sun-dim", "window-sun", "sprout", "wind", "moon", "person-standing", "sunset", nullptr};

constexpr const char* k500Targets[] = {
    "shadows|Shadow length", "window-sunlight|Sunlight brightness", "plants|3D plants", "storms|Storm wind", "sky-night|Night color", "lighting-lamps|Natural Sim lighting", "", nullptr};

constexpr const char* k407Added[] = {
    "Performance: Fewer mouse picks when still and Frame deadline while moving, on by default",
    "Ambient Occlusion: six options under Advanced for smoother, lighter shade, on by default",
    "Setup: an Experimental channel for Sims 3 Modernization test builds",
    nullptr};

constexpr const char* k407Improved[] = {
    "Performance: lots share one lighting budget while the camera moves",
    "Night Lights: the walls of every story light up at once when a lamp is switched on",
    "Night Lights: half walls on the top story follow a dragged lamp at once",
    "RTX Remix bridge: the game keeps its graphics settings on every start",
    nullptr};

constexpr const char* k4318Fixed[] = {
    "Apex Launcher goes back from a beta when you choose Stable and apply",
    nullptr};

constexpr const char* k4317Added[] = {
    "Lot detail leaves lots unloaded by a newer Sims 3 Modernization as distant models",
    nullptr};

constexpr const char* k4316Added[] = {
    "Apex Launcher 2.6.1: Open mod files with Apex Launcher can be turned off in Settings",
    nullptr};

constexpr const char* k4315Added[] = {
    "Apex Launcher 2.6.0: Beta versions of Apex Radiance in Settings bring new versions early",
    nullptr};

constexpr const char* k4314Fixed[] = {
    "Apex Launcher 2.5.20: a Sims 3 Modernization update adds its new settings and keeps the ones you changed",
    nullptr};

constexpr const char* k4312Fixed[] = {
    "Apex Launcher 2.5.19: a conflict with a merged package names the mods in it that the conflict is about",
    nullptr};

constexpr const char* k4311Fixed[] = {
    "Apex Launcher 2.5.18: a small mod whole inside a bigger one is the only copy offered to turn off",
    nullptr};

constexpr const char* k4310Fixed[] = {
    "Lot ground light carries on past the lot border when another mod replaces the game's lot shader",
    "Apex Launcher 2.5.17: Send logs counts captures by their zipped size, so light captures fit",
    nullptr};

constexpr const char* k439Fixed[] = {
    "Lot floors are never drawn from pieces the game has already freed",
    nullptr};

constexpr const char* k438Fixed[] = {
    "Ambient Occlusion and Depth Blur see the map view again",
    "Apex Launcher 2.5.16: Open this save again offers the ready updates",
    nullptr};

constexpr const char* k437Improved[] = {
    "Apex Launcher 2.5.15: Mods, Saves and the Gallery show changes made outside by themselves",
    "Apex Launcher 2.5.15: a merge in parts also splits script mods, so big folders merge",
    "Apex Launcher 2.5.15: a calm sketch of Home while the launcher starts",
    "Freeze logs say where the game stopped drawing",
    nullptr};

constexpr const char* k437Fixed[] = {
    "RTX Remix bridge: Build mode no longer crashes the game on a lot's floor",
    "Apex Launcher 2.5.15: Home says Playing only while the game is open",
    "Apex Launcher 2.5.15: the Modernization channel switch always shows Apply or says why not",
    "Apex Launcher 2.5.15: picking another place in Mods clears the search",
    nullptr};

constexpr const char* k436Improved[] = {
    "Apex Launcher 2.5.5: the duplicate script warning names each copy's folder and which to keep",
    "Apex Launcher 2.5.5: Health says when Tiny UI Fix must run again for an updated mod",
    "Apex Launcher 2.5.5: Health warns when MonoPatcher's package is missing from Mods",
    "Apex Launcher 2.5.5: a mod row with several findings shows how many there are",
    nullptr};

constexpr const char* k436Fixed[] = {
    "Apex Launcher 2.5.5: identical scripts in CC objects or Tiny UI Fix copies no longer warn",
    "Apex Launcher 2.5.5: ignoring a duplicate script in Health also clears its mark in Mods",
    "Apex Launcher 2.5.5: MonoPatcher and Sims 3 Modernization packages are never installed twice",
    "Apex Launcher 2.5.5: your own copy of a component package is kept and never deleted",
    nullptr};

constexpr const char* k435Improved[] = {
    "Crash reports name the script mod that was running when the game crashed",
    "Apex Launcher 2.5.4: a report includes your mods, their duplicates and the merge logs",
    "Apex Launcher 2.5.4: Health shows mods installed twice, and the conflict check is much faster",
    nullptr};

constexpr const char* k435Fixed[] = {
    "Apex Launcher 2.5.4: turning on, profiles, merges and adding never load a mod twice",
    "Apex Launcher 2.5.4: choosing another backups folder never deletes the backups in it",
    "Apex Launcher 2.5.4: trimming old backups always keeps each save's newest copy",
    "Apex Launcher 2.5.4: a damaged save is never backed up over a good copy",
    "Apex Launcher 2.5.4: cleaning a save starts with safe choices, and caches stay per game",
    nullptr};

constexpr const char* k434Improved[] = {
    "Shaders: effects from the packs on ReShade's list give the same picture as in ReShade",
    "Shaders: presets read their settings, values and shader order as ReShade does",
    "Shaders: float textures and .cube LUTs load as in ReShade, so CubeLUT1D runs",
    "Shaders: an effect that cannot run in The Sims 3 is set aside much sooner",
    "Apex Launcher 2.5.3: a report asks what happened before it is sent",
    nullptr};

constexpr const char* k434Fixed[] = {
    "Shaders: CRT-Royale, mdapt and effects with DDS images run as in ReShade",
    "Shaders: RSRetroArch's Technicolor is no longer swapped for the built-in one",
    nullptr};

constexpr const char* k433Improved[] = {
    "Shaders: a shaded interface gets the whole preset, as in ReShade",
    nullptr};

constexpr const char* k433Fixed[] = {
    "Shaders: the look stays on in Edit Town, its Processing screen and lot editing",
    "Shaders: Deband or SMAA in a preset no longer leaves the interface unshaded",
    nullptr};

constexpr const char* k432Improved[] = {
    "Apex Launcher: Health checks your mods again in a moment after a change, with a progress bar",
    "Crash reports say more about each crash, and the last ten are kept",
    nullptr};

constexpr const char* k432Fixed[] = {
    "Apex Launcher: Give priority moves the mod you chose, not the other one",
    "Apex Launcher: switching priority quickly no longer leaves two mods in one folder",
    nullptr};

constexpr const char* k431Added[] = {
    "Report a problem: each game starts a report that your captures fill on their own",
    "Report a problem: Record a video too adds a video to a recording",
    nullptr};

constexpr const char* k431Improved[] = {
    "Report a problem: a clearer page that says when to use each capture",
    "Report a problem: captures work with Night Lights off too",
    "The menu comes back when a recording ends",
    "Saved reports: when each was made, with Send, Open and Delete on each",
    "Looks: SMAA, Deband and other ReShade effects run as they do in ReShade",
    nullptr};

constexpr const char* k431Fixed[] = {
    "Looks no longer flickers while Edit Town loads",
    "Fewer crashes with Night Lights under the RTX Remix bridge",
    "The S3PP question no longer asks again about Short Wait Spin once it is off",
    "Apex Launcher installs its update after staying open for days",
    nullptr};

constexpr const char* k430Added[] = {
    "Apex Launcher: report a problem with your logs and captures in one place",
    "Apex Launcher: Your reports shows when a developer sees, answers or fixes one",
    "Report a problem: Send on a capture opens it in Apex Launcher, ready to go",
    nullptr};

constexpr const char* k430Improved[] = {
    "Report a problem: Detailed log adds more lines for a hard problem",
    "Apex Launcher sends the RTX Remix and game logs too, with your names hidden",
    nullptr};

constexpr const char* k430Fixed[] = {
    "The uncompressed textures question shows once, and again after a change",
    "Apex Launcher: the tray icon comes back after Windows Explorer restarts",
    "Game speed and pause work after starting a world from Apex Launcher",
    "Some lots no longer crash the game while their lights load",
    nullptr};

constexpr const char* k423Improved[] = {
    "Apex Launcher: Add mods leads a merge's details, beside Split, on/off and delete",
    "Apex Launcher: Esc goes back from a mod inside a merge, and the keyboard stays in place",
    nullptr};

constexpr const char* k423Fixed[] = {
    "Apex Launcher: a long merge's list of mods scrolls to its last mod",
    "Apex Launcher: a desktop shortcut you deleted is no longer made again at every start",
    nullptr};

constexpr const char* k422Fixed[] = {
    "EA app version: worlds no longer open without a household or with time stopped",
    nullptr};

constexpr const char* k421Fixed[] = {
    "Apex Launcher: a merge's original mods sit right in its backup folder",
    nullptr};

constexpr const char* k420Added[] = {
    "Apex Launcher: each save can keep its own mod profile, game options and graphics",
    "Apex Launcher: every backup sits in one folder, outside Mods",
    nullptr};

constexpr const char* k420Improved[] = {
    "Apex Launcher: merging asks about conflicts and script mods first, so every mod goes in",
    "Apex Launcher: the Mods search finds a merge by the mods inside it",
    nullptr};

constexpr const char* k420Fixed[] = {
    "Apex Launcher: Open this save again reopens the save you were playing",
    nullptr};

constexpr const char* k419Added[] = {
    "Apex Launcher: worlds install without administrator, and world sets go in whole",
    nullptr};

constexpr const char* k419Improved[] = {
    "Apex Launcher: backups and save changes keep the data mods store for each save",
    nullptr};

constexpr const char* k419Fixed[] = {
    "Turning the camera with the right mouse button starts at once",
    "TS3Wrap opens again the save the game just wrote",
    "The EA app version no longer starts paused, even from an older Apex Launcher",
    nullptr};

constexpr const char* k418Fixed[] = {
    "Color, Ambient Occlusion and Edge Smoothing come on at once when a save opens straight from Apex Launcher",
    nullptr};

constexpr const char* k418Improved[] = {
    "Apex Launcher: when the game has to be closed, it names what is still open",
    nullptr};

constexpr const char* k417Improved[] = {
    "Apex Launcher: its own update joins the update button beside Play, with no window of its own",
    nullptr};

constexpr const char* k416Fixed[] = {
    "Apex Launcher: a save opened on the EA app version no longer starts paused",
    nullptr};

constexpr const char* k415Improved[] = {
    "Apex Launcher: the note that the game closed on its own can be closed",
    nullptr};

constexpr const char* k414Added[] = {
    "Apex Launcher: an update button beside Play installs updates without starting the game",
    nullptr};

constexpr const char* k414Improved[] = {
    "Apex Launcher: the EA app version starts the game without the Sims 3 launcher",
    "Apex Launcher: Play asks before it fixes the game's files",
    nullptr};

constexpr const char* k414Fixed[] = {
    "Shaders: the look list shows again in a narrow menu",
    "Apex Launcher: closing the administrator window brings you back Home",
    nullptr};

constexpr const char* k413Added[] = {
    "Apex Launcher: a Game caches page in Saves, with every cache and its files",
    "Apex Launcher: custom content in a Sims3Pack is added as mods",
    "This menu takes the color theme you choose in Apex Launcher",
    nullptr};

constexpr const char* k413Improved[] = {
    "Apex Launcher: drag mods into order on the Load order page",
    "Apex Launcher: a save's Clean panel shows each part, and copies kept inside it",
    "Tidier pages, lists and controls across this menu, in every language",
    "Each effect's switch sits beside its page title, and the page stays readable while it is off",
    "What needs a look outside Apex shows on Overview, instead of a page that comes and goes",
    "Shaders is out of beta",
    "The Performance preset updates lamps the Classic way, easier on the graphics card",
    "Apex Launcher: add mods to a merge from its own folder, with Select all",
    "Apex Launcher: the Home picture keeps its own shape",
    nullptr};

constexpr const char* k413Fixed[] = {
    "The game no longer crashes on a rare vertex format with the RTX Remix bridge",
    "Apex Launcher: Game settings read a GraphicsRules.sgr edited by hand",
    "Apex Launcher: colors follow a switch between light and dark everywhere",
    nullptr};

constexpr const char* k412Added[] = {
    "Apex Launcher: a Load order page shows which mod the game reads first",
    nullptr};

constexpr const char* k412Improved[] = {
    "Apex Launcher: a health card on Home, with the crystal and the first thing to look at",
    "Apex Launcher: scrapbook frames drawn anew, and a white board on the light theme",
    "Apex Launcher: captions on the scrapbook wrap and fit on the picture",
    "Apex Launcher: a clearer choice of automatic backups for each save",
    nullptr};

constexpr const char* k412Fixed[] = {
    "Apex Launcher: opening a picture no longer closes the launcher",
    nullptr};

constexpr const char* k411Added[] = {
    "Apex Launcher: a Game settings page for shadows, Sim textures, bloom and loading",
    "Apex Launcher: Add puts mods, Sims, lots, worlds and archives in their places",
    "Apex Launcher: profiles keep which mods are on",
    "Apex Launcher: Saves cleans a save, with a backup first and Undo",
    "Apex Launcher: backups of your saves, on their own when the game closes if you turn it on",
    "Apex Launcher: choose the folder it installs to, and install MonoPatcher again",
    nullptr};

constexpr const char* k411Improved[] = {
    "Apex Launcher: every screen drawn anew, in dark and light, with eleven colour themes",
    "Apex Launcher: merging thousands of mods keeps the window responsive",
    "Apex Launcher: each Health check has its own page, and any notice can be ignored",
    nullptr};

constexpr const char* k411Fixed[] = {
    "Night Lights: deleting lamps in Buy mode no longer crashes the game",
    "Saving: Save As shows in a save opened from Apex Launcher, and Save goes to that save",
    "Settings: Apex uses the Documents folder of the game's language",
    nullptr};

constexpr const char* k410Added[] = {
    "Apex Launcher: replaces Apex Radiance Setup, to play, check the game and sort mods, saves and pictures",
    nullptr};

constexpr const char* k4014Improved[] = {
    "Performance: Faster text lookups names the mod that keeps it off, and Setup warns about it",
    nullptr};

constexpr const char* k4014Fixed[] = {
    "Night Lights: the game no longer freezes at the loading screen in rare starts",
    nullptr};

constexpr const char* k4013Added[] = {
    "Shaders: ReShade Effect Shader Toggler .ini files choose where each shader runs",
    "Shaders: On Sims' hair sets how much of each shader reaches Sims' hair",
    "Capture: videos in 4K",
    "Performance: Faster text lookups, an experimental switch for lots of custom content",
    nullptr};

constexpr const char* k4013Improved[] = {
    "Capture: videos keep an even frame rate and cost less to record",
    "Bug reports: a game that froze is explained in the log at the next start",
    nullptr};

constexpr const char* k4013Fixed[] = {
    "Capture: HEVC videos record with the crash-safe format chosen",
    "RTX Remix bridge: state blocks keep the vertex format, as in DXVK Remix",
    nullptr};

constexpr const char* k4012Improved[] = {
    "Shaders: big looks run in full under the RTX Remix bridge, with no memory limit",
    "Shaders: more ReShade shaders with loops run, such as SlowSharp",
    nullptr};

constexpr const char* k4012Fixed[] = {
    "Shaders: an effect left out for memory starts once there is room again",
    nullptr};

constexpr const char* k4011Fixed[] = {
    "Display: opening the page no longer crashes the game with Turbo Simulation Engine",
    nullptr};

constexpr const char* k4010Fixed[] = {
    "Display: opening the page no longer crashes the game with some mods installed",
    nullptr};

constexpr const char* k409Fixed[] = {
    "Capture: screenshots and videos work when another mod sets a 10-bit screen",
    nullptr};

constexpr const char* k408Fixed[] = {
    "RTX Remix bridge: no longer crashes at start with Turbo Simulation Engine installed",
    nullptr};

constexpr const char* k407Fixed[] = {
    "Night Lights: no lamp light through a wall at its end or just behind it",
    "Night Lights: no band of lamp light on the floor or ground beside a wall",
    "Night Lights: no indoor lamp light on the ground under the house",
    "Start-up: the game no longer locks up in a rare case while starting",
    "Sims 3 Modernization: no routing error at start when both are installed",
    nullptr};

constexpr const char* k407Highlights[] = {
    "Lamp light stays behind walls",
    "Instant lamp light on every story",
    "New performance options",
    "Smoother Ambient Occlusion",
    nullptr};

constexpr const char* k406Improved[] = {
    "Night Lights: potted plants shade lamp light with their leaves, custom content too",
    "Night Lights: pots and planters keep a solid shadow under the leaves",
    nullptr};

constexpr const char* k406Highlights[] = {
    "Leaf-shaped plant shadows",
    nullptr};

constexpr const char* k405Added[] = {
    "Shaders: New look starts a look from scratch or copies the one you use",
    "Shaders: Get more packs lists ReShade's packs to download, with a search",
    nullptr};

constexpr const char* k405Improved[] = {
    "Shaders: two tabs, Look and Installed shaders, instead of three",
    "Shaders: Add shaders opens one window to search, filter and add several",
    "Shaders: adding a shader from a pack you don't have downloads the pack",
    "Shaders: one Save button, with Save as a new look in the card's menu",
    "Menu: the frame rate no longer pushes the search field around",
    nullptr};

constexpr const char* k405Fixed[] = {
    "Menu: the Apex menu no longer blinks off for a moment",
    "Shaders: a missing shader's row lines up with the others",
    nullptr};

constexpr const char* k405Highlights[] = {
    "Two tabs on the Shaders page",
    "Add shaders in one window",
    "New looks from scratch",
    nullptr};

constexpr const char* k404Added[] = {
    "Shaders: favourite, rename and delete looks in the look list",
    "Shaders: a trash button on every shader, with Restore until you save",
    "Night Lights: true-size furniture shadows indoors, on by default",
    nullptr};

constexpr const char* k404Improved[] = {
    "Shaders: ReShade effects give the same picture as ReShade 6.7.3",
    "Shaders: depth effects, the mouse wheel and shared textures work as in ReShade",
    "Shaders: asks to save or discard your changes before switching looks",
    "Shaders: dropdown choices, aligned values and translated descriptions",
    "Shaders: quality settings your PC cannot run are hidden",
    nullptr};

constexpr const char* k404Fixed[] = {
    "Shaders: switching off a shader added in the menu no longer closes the game",
    "Shaders: a shader's values and quality settings are saved with the look",
    "Shaders: a setting that breaks a shader is undone, and the shader runs again",
    "Night Lights: indoor lamps no longer light outside walls beside windows and doors",
    "Night Lights: a room's lamps no longer shine through a wall into the next room",
    "Night Lights: a low outdoor lamp no longer leaves a coloured strip along indoor floors",
    nullptr};

constexpr const char* k404Highlights[] = {
    "ReShade effects as in ReShade",
    "Favourite, rename and delete looks",
    "True-size furniture shadows",
    nullptr};

constexpr const char* k403Fixed[] = {
    "On Linux the menu uses the system's font instead of a blurry one",
    nullptr};

constexpr const char* k403Improved[] = {
    "Apex Radiance Setup: one-click NVIDIA Smooth Motion and AMD Fluid Motion Frames",
    "Apex Radiance Setup: set Apex's frame limit, with 60 to 90 fps suggested",
    "Apex Radiance Setup: a cleaner game list",
    nullptr};

constexpr const char* k402Improved[] = {
    "Smoother frame rate, mostly when zoomed out with the RTX Remix bridge",
    "Night Lights: rooms with arches cost less to draw",
    "Quality profile: Ambient Occlusion on High instead of Ultra",
    "Overview: the low-memory note stays there, with no card over the game",
    nullptr};

constexpr const char* k402Fixed[] = {
    "Lot grounds no longer turn dark or flicker as the camera moves",
    "Neighbouring lots keep their lamp light while the camera pans",
    "Snowy lots and roads get the street lamps' light with WinterRoadsFix installed",
    "Shaders: switching ADOF's values no longer crashes the game",
    nullptr};

constexpr const char* k401Improved[] = {
    "Apex Radiance Setup: the RTX Remix bridge is now the recommended renderer",
    nullptr};

constexpr const char* k400Added[] = {
    "Shaders: run ReShade and GShade looks in Apex, without either installed",
    "Shaders: five built-in looks to start from, and your own .fx files",
    "Shaders: download ReShade's shader packs from the menu, choosing which ones",
    "Capture: screenshots and videos with your effects, on a page of their own",
    nullptr};
constexpr const char* k400Improved[] = {
    "Presets: Capture and Shaders parts, and shared presets fetch the packs they need",
    "Shaders: every setting of a ReShade shader gets its own control",
    "Apex Radiance Setup: under half the download size, and an experimental restart host",
    nullptr};
constexpr const char* k400Fixed[] = {
    "Presets: the import and export window scrolls on short screens",
    "Shaders: Interface without shaders keeps a look's full colors in the world",
    "Shaders: MXAO and other depth shaders see depth the right way up",
    nullptr};
constexpr const char* k400Highlights[] = {
    "ReShade and GShade looks in Apex",
    "Shader packs from the menu",
    "Screenshots and videos with your effects",
    nullptr};

constexpr const char* k323Improved[] = {
    "Display: Turn off G-SYNC removed, and the NVIDIA setting it changed put back",
    nullptr};

constexpr const char* k323Fixed[] = {
    "RTX Remix bridge: no more solid blue frames on loading and save screens",
    nullptr};

constexpr const char* k322Fixed[] = {
    "RTX Remix bridge: no longer freezes at start with Turbo Simulation Engine installed",
    nullptr};

constexpr const char* k321Fixed[] = {
    "Apex Radiance Setup: no longer offers DXVK when the graphics driver cannot run it",
    nullptr};

constexpr const char* k320Improved[] = {
    "Night Lights: Instant (GPU) light reaches a lot you arrive at within a second",
    "Night Lights: lamp edits and the pool light show their light several times sooner",
    "Night Lights: switching floors no longer recalculates the light of every window",
    "Night Lights: lots you leave keep the instant light instead of older game light",
    "Performance: higher frame rate at night and fewer hitches with a fast camera",
    "Performance: trees and plants near lamps cost half as much to draw at night",
    nullptr};
constexpr const char* k320Fixed[] = {
    "No crash after deleting lamps",
    "RTX Remix bridge: some lots no longer draw their ground black",
    nullptr};

constexpr const char* k316Improved[] = {
    "Downloads: just the installer and one manual-install zip, with the RTX Remix bridge inside",
    "RTX Remix bridge: no longer marked experimental",
    nullptr};

constexpr const char* k315Fixed[] = {
    "Apex Radiance Setup: Sims 3 Modernization installs on the EA app again",
    "Apex Radiance Setup: an EA app game moved to another folder is no longer taken for Steam",
    nullptr};

constexpr const char* k314Improved[] = {
    "Apex Radiance Setup: shows a newer Setup on its start page and updates itself",
    nullptr};

constexpr const char* k313Improved[] = {
    "Performance: zooming out and the map view no longer drop the frame rate",
    "Performance: fences and stairs near the camera cost almost nothing to draw",
    "Night Lights: the lot you look at keeps its lights while the camera pans",
    nullptr};
constexpr const char* k313Fixed[] = {
    "Night Lights: doors and objects beside coloured lamps no longer glow too brightly",
    "Night Lights: the upper walls of double-height rooms are no longer black",
    "No crash when a Sim wears a broken custom part",
    nullptr};

constexpr const char* k312Added[] = {
    "Display: a switch to turn off G-SYNC for the game",
    nullptr};
constexpr const char* k312Improved[] = {
    "Night Lights: lots that leave full detail keep their lamp light on the ground",
    "Night Lights: the glow under lamp posts shows up sooner when you enter a lot",
    "Night Lights: the lot you look at no longer swaps back and forth, redoing its lights",
    "Performance: smoother camera on busy lots, with far fewer hitches",
    "Performance: moving between lots no longer slows room lighting for seconds",
    "Fences and stairs: each piece takes the light of the lamps around it",
    "Lot Streaming: lots in full detail keep it longer while the camera moves",
    "Lot Streaming: Smooth lot streaming, Spread lot objects while loading and Maximum detailed lots are removed",
    nullptr};
constexpr const char* k312Fixed[] = {
    "Fences and stairs: no more flicker when the camera moves",
    "Fences and stairs: steps on a raised floor no longer show blocks of light",
    "Lot Streaming: turning its options off no longer leaves only 4 detailed lots",
    "RTX Remix bridge: no forced 16x filtering spoiling the shine on hair",
    nullptr};

constexpr const char* k311Improved[] = {
    "Lighting: general improvements for better RTX Remix compatibility",
    nullptr};
constexpr const char* k311Fixed[] = {
    "RTX Remix bridge: small parts of the picture no longer blink on a still lot",
    "RTX Remix bridge: the sea no longer loses its reflection for a frame",
    "RTX Remix bridge: no black corner on loading screens",
    "Display: Resolution fills the whole screen and works on the EA app version",
    "New Game no longer stays on its loading screen on big lots",
    "Fewer crashes: shortly after the active lot changes, and in the game's script checks",
    "No crash when the game starts through its launcher",
    nullptr};

constexpr const char* k310Added[] = {
    "Display: window, borderless or fullscreen, any resolution, and a smooth frame-rate limit",
    "Display: a separate limit in the background and an FPS counter",
    "Overview: one status card, game memory and a switch per page",
    "Overview: Turn off Apex, and turning it on puts everything back",
    "Performance: a note to save before the game runs out of memory",
    nullptr};
constexpr const char* k310Improved[] = {
    "What's new: a short card after updating, and shorter notes",
    "Compatibility: how to install the RTX Remix bridge",
    "Compatibility: with the RTX Remix bridge, offers to turn off uncompressed textures that make the camera stutter",
    nullptr};
constexpr const char* k310Fixed[] = {
    "Night Lights: fences and garden edging behind a wall no longer take lamp light through it",
    "RTX Remix bridge: fullscreen runs as borderless instead of hanging the game",
    nullptr};
constexpr const char* k310Highlights[] = {
    "Display: frame-rate limit and window modes",
    "A new Overview with game memory",
    "A note before the game runs out of memory",
    "Fences stay dark behind walls",
    nullptr};

// 3.0.0 (rewritten after release: one line per subject, the details are in the GitHub notes)
constexpr const char* k300Added[] = {
    "Night Lights: indoor lamps drawn on the GPU, on Steam and the EA app; table legs and stairs cast shadows",
    "Night Lights: new option Light bounces between rooms, on by default",
    nullptr};
constexpr const char* k300Improved[] = {
    "Night Lights: furniture, metal, stairs and a table's shadow follow a dragged indoor lamp without blinking",
    "Night Lights: doors, arches, diagonal walls, real window shapes and glass let lamp light through as they should",
    "Night Lights: tall rooms and attics light their upper walls",
    "Night Lights: furniture takes more lamp light at night and smooth light along walls",
    "Night Lights: rooms switch between day and night much faster; outdoor lamps fade slowly at dawn and dusk",
    "Recording: up to 60 seconds",
    "Settings: a new default look for lighting and effects, and your own values stay",
    nullptr};
constexpr const char* k300Fixed[] = {
    "Night Lights: lamp light leaking through floors, and pauses when rooms take new light",
    "Night Lights: dark diamonds beside diagonal walls, and a table shadow that flickered in a drag",
    "RTX Remix bridge: the game window staying black",
    "Household photos of blond Sims, grain in shadows with sharpening, and two rare crashes",
    nullptr};
constexpr const char* k300Highlights[] = {
    "Indoor lamps on the GPU, with shadows",
    "Lamp edits show at once on every story",
    "Light through doors, arches and glass without steps",
    "New option: Light bounces between rooms",
    nullptr};

constexpr const char* k2184Improved[] = {
    "Night Lights: wall and fence shadows on the ground follow a dragged lamp at once",
    nullptr};
constexpr const char* k2184Fixed[] = {
    "Night Lights: the ground no longer flashes when you let go of a lamp",
    "Night Lights: a lamp post beside a bush or tree lights the ground around it",
    "Night Lights: a lamp held from the catalog leaves no light where it passed",
    "Night Lights: picking a lamp up again right after placing it keeps its light",
    nullptr};

constexpr const char* k2183Fixed[] = {
    "Night Lights: sidewalks keep the lamps' light from every camera angle",
    "Night Lights: lamp light on the grass by lots no longer changes with the camera",
    "Night Lights: objects light up without delay as the camera moves between lots",
    "Night Lights: a wall's shadow on the grass continues past a lot's edge without a cut",
    nullptr};

constexpr const char* k2182Added[] = {
    "Night Lights: lamp posts light the walls of neighbouring lots, on every story",
    nullptr};
constexpr const char* k2182Improved[] = {
    "Night Lights: Instant (GPU) relights the 4 nearest lots in the same frame as a dragged post",
    nullptr};
constexpr const char* k2182Fixed[] = {
    "Night Lights: upper steps of outdoor stairs no longer take light from lamps behind a wall",
    nullptr};

constexpr const char* k2181Fixed[] = {
    "Night Lights: a fence removed whole takes its shadow with it at once",
    "Night Lights: a lamp deleted right after a drag no longer leaves light on the ground",
    "Night Lights: rainy ground no longer jumps to smooth lamp light at the end of dusk",
    nullptr};

constexpr const char* k2180Added[] = {
    "Lighting: options split into Overview, Outside, Inside & floors and Game fixes tabs",
    "Lighting: Overview sums up every area and its options on one page",
    "Lighting: one Ground light slider replaces the four ground and lamp sliders",
    "Presets: an Applied chip while your setup still matches the preset",
    "Night Lights: chain-link fences, lattices and railings let lamp light through their gaps",
    nullptr};
constexpr const char* k2180Improved[] = {
    "Menu: cards on every page use named groups instead of Advanced folds",
    "Lighting: game fixes have their own tab and stay on by default",
    "Performance: a dragged lamp's ground light is drawn on the GPU, 97% less CPU",
    "Performance: room light work in a lamp drag falls from 5.0 to 0.6 ms a frame",
    "Night Lights: furniture, doors and windows follow a picked-up lamp at once",
    "Night Lights: new or moved lamps light every story at once, with no seam flicker",
    "Night Lights: the lot and the grass beside it follow every step of a lamp drag",
    "Night Lights: spotlights and shaded lamps light the lawn through their cones",
    "Night Lights: fence shadows follow added or removed pieces in about a quarter second",
    nullptr};
constexpr const char* k2180Fixed[] = {
    "Night Lights: wet roads stay dark at night in the rain",
    "Night Lights: patios and floors keep the right lamp light in rain and snow",
    "Night Lights: snowy objects and outdoor objects in bad weather take lamp light",
    "Night Lights: patios count each lamp once and match the grass beside them",
    "Night Lights: openings in fences let lamp light through",
    "Night Lights: lamp light no longer stays on the ground after a lamp is dropped",
    nullptr};

constexpr const char* k2172Added[] = {
    "Compatibility: offers to turn off Sims 3 Performance Patch options that freeze Sims with Sims 3 Modernization",
    nullptr};

constexpr const char* k2171Improved[] = {
    "Performance: lamp light on fences and outdoor objects is reused instead of worked out again",
    nullptr};
constexpr const char* k2171Fixed[] = {
    "Night Lights: a lamp no longer lights the next room's floor and furniture through the wall",
    "Night Lights: street light no longer reaches counters and furniture inside the house",
    nullptr};

constexpr const char* k2170Added[] = {
    "Performance: Room to save asks once, after updating, whether to keep it on",
    nullptr};
constexpr const char* k2170Improved[] = {
    "Performance: changing a lamp no longer relights rooms on other lots",
    nullptr};

constexpr const char* k2163Fixed[] = {
    "Night Lights: no more dark squares on lit floors under furniture",
    nullptr};

constexpr const char* k2162Improved[] = {
    "Lot Streaming: lots that load together share the work, so panning stutters less",
    "Night Lights: fence shadows on the lawn update in a fraction of the time",
    nullptr};
constexpr const char* k2162Fixed[] = {
    "Lot Streaming: Keep lot visibility stable keeps lots at the edge in full detail",
    "Lot Streaming: Smooth lot streaming keeps working with up to 16 detailed lots",
    nullptr};

constexpr const char* k2161Empty[] = {nullptr};
constexpr const char* k2161Fixed[] = {
    "Night Lights: extra safety so old lamp light cannot stay stuck on the ground",
    nullptr};

constexpr const char* k2160Added[] = {
    "Banding Fix: High-precision scene for smoother gradients, on by default",
    nullptr};
constexpr const char* k2160Improved[] = {
    "Banding Fix: redesigned card with a finer grain that leaves the menu alone",
    "Night Lights: strong lamps light the ground and walls beside them at full strength",
    "Night Lights: lamp light through doors and windows fades naturally into rooms",
    "Night Lights: wall lamps light the wall they hang on",
    nullptr};
constexpr const char* k2160Fixed[] = {
    "Night Lights: room light has no lines or steps beside walls and door frames",
    "Night Lights: coloured lamps keep their colour where their light is strongest",
    "Night Lights: window light stays the same as the camera turns",
    "Night Lights: lamp edits update the rooms behind doors and windows",
    nullptr};

constexpr const char* k2156Empty[] = {nullptr};
constexpr const char* k2156Improved[] = {
    "Night Lights: lighting calculations reuse unchanged data without reducing quality",
    "Performance: cache compression avoids unnecessary match searches",
    nullptr};
constexpr const char* k2156Fixed[] = {
    "Night Lights: frozen and melting terrain keeps continuous light at lot edges",
    "Night Lights: trees follow lamp brightness through dusk and dawn",
    "Edit Town restores missing outdoor lighting work while other rooms update",
    nullptr};

constexpr const char* k2155Empty[] = {nullptr};
constexpr const char* k2155Fixed[] = {
    "Edit Town finishes loading after leaving Build or Buy mode",
    nullptr};

constexpr const char* k2154Added[] = {
    "Restart lighting rebuilds temporary light maps and keeps your settings",
    nullptr};
constexpr const char* k2154Improved[] = {nullptr};
constexpr const char* k2154Fixed[] = {
    "Night Lights: snowy lot edges stay continuous as snow melts",
    "Performance: effects and animal fur update safely while lots load",
    "Night Lights: gables and upper trim keep continuous lamp light",
    "Night Lights: short pillars and stairs respect solid floors beneath lamps",
    nullptr};

constexpr const char* k2153Added[] = {
    "Rooms at Night: window and door light adds to garden lamps on the ground",
    nullptr};
constexpr const char* k2153Improved[] = {
    "Wall and fence shadows on the ground take away only the light they block",
    "Ground shadows show sooner, nearest lot first, with no seam at the lot's edge",
    "Windows let lamp light through at their real size, with glass",
    "No moonlight by default: at night only lamps and the sky light the town",
    "Less work at night: smoother frames with the camera still and while moving",
    "The screen effects share one copy of the picture, using less video memory",
    nullptr};
constexpr const char* k2153Fixed[] = {
    "Trees on lots with a basement are no longer flat and white at night",
    "Ceiling lamps no longer light the closed rooms on the story above",
    "Closed gates and narrow fence gaps no longer let lamp light through",
    "Fences and gates take as much lamp light as the ground beside them",
    "Colored lamps keep their color near the lamp on objects and fences",
    "Gables and eaves no longer show a hard step of light where they start",
    "Snowy lots take wall and fence shadows like the grass beside them",
    "Lamp light on rectangular lots sits under its lamp, no longer shifted",
    "Area lights light only the side they face, not whole tree crowns",
    nullptr};
constexpr const char* k2152Fixed[] = {
    "Moving the camera at night is smooth again with Instant lamp lighting",
    nullptr};
constexpr const char* k2151Added[] = {
    "Filtered screenshots can be saved to any folder you choose",
    nullptr};
constexpr const char* k2151Improved[] = {
    "Moonlight is softer by default and in every preset",
    "Lamps brighten smoothly at dusk and dim smoothly at dawn",
    "Loading lots is smoother: the extra lighting work follows your frame rate",
    "Instant lamp lighting does less work while a lot keeps relighting",
    nullptr};
constexpr const char* k2151Fixed[] = {
    "A lot placed in Edit Town no longer stays on Processing",
    "Area lights of a lot light the ground past the lot's border",
    "Lamps hidden behind objects no longer reflect on water",
    "Lamps placed on the ground light the lawn around them",
    "Lamps keep their night strength in Build mode at night",
    "The moon lights the town from higher up: no more dark stripes on roads at night",
    nullptr};
constexpr const char* k2150Added[] = {
    "Steam Deck and Linux: Proton is detected, effects need no shader compiler, and the Deck suggests the Performance preset",
    nullptr};
constexpr const char* k2150Improved[] = {
    "Indoor lights update sooner when you enter a lot or change floors",
    "Lamps on other lots no longer delay the lights of the lot you play",
    "Furniture takes the color of its room's lamps, like the walls",
    "Objects and their floor show a lamp's new light together",
    "Apex frees the memory of lots you have left",
    "Presets set every Performance option, including the lamp lighting mode; Default is now Balanced",
    "Rooms lit through arches and stairwells are balanced, never darker than an empty room",
    "Turning all effects off keeps Room to save on",
    "Rooms at Night: the background light is 20% by default and in every preset",
    "Options on by default for several versions no longer show an Experimental badge",
    "Ambient Occlusion and Depth Blur show why they are not running",
    nullptr};
constexpr const char* k2150Fixed[] = {
    "Lamp light from another floor no longer passes through the walls under an opening",
    "Light keeps passing through arches and doors after Night Lights is turned off and on",
    "Rooms that take almost no light stay dark, without a doubled glow",
    nullptr};

constexpr const char* k2140Added[] = {
    "Indoor light between floors: light bounces up stairwells onto the walls and floors above",
    "Realistic lamp reach lights trees and bushes from each lamp's side, through the leaves",
    "Trees and bushes shade lamp light on the ground, like walls",
    nullptr};
constexpr const char* k2140Improved[] = {
    "Room to save releases idle buffers earlier during saving",
    "Screen effects avoid unused image copies and repeated timing work",
    "Object and compression caches reduce repeated work with bounded memory",
    "Rooms lit only through a stairwell look brighter, as eyes adjust to the dark",
    "Light through stairwell openings has soft edges and stops at the walls in its way",
    "Stairs take their room's light and color and blend into the floor above",
    "Floors beside an arch blend into the next room's light, with soft edges",
    "Lamps that turn on by themselves update their own room first",
    "A small lamp lights only the nearby branches of a big tree, not its whole crown",
    "Lighting updates repeat less work and avoid waiting on the graphics card",
    "The game trims its unused memory every minute and before saving (Steam)",
    nullptr};
constexpr const char* k2140Fixed[] = {
    "Night Lights improves lamp blocking near stairs and closed floors",
    "Indoor light no longer changes as the camera moves",
    "A lamp switched off over a stairwell no longer leaves its light below",
    "The floor beside a stairwell opening no longer shows a lit strip",
    "Room to save prepares saves with sims3-modernization installed too",
    nullptr};

constexpr const char* k2132Improved[] = {
    "The latest lighting features also work on the EA app version 1.69",
    nullptr};
constexpr const char* k2132Added[] = {nullptr};
constexpr const char* k2132Fixed[] = {nullptr};

constexpr const char* k2131Improved[] = {
    "Walls shade lamp light on grass, streets and sidewalks outside the lot too",
    "Garden walls and fences shade lamp light on the ground by their height",
    "Lamp light on lot grass has smooth shadow edges with Instant (GPU)",
    "Realistic lamp reach also dims lamp light on trees and bushes by distance",
    "Indoor lamp edits show the lamp's room and furniture sooner",
    "Lighting tabs show the main choices and fold the game fixes",
    nullptr};
constexpr const char* k2131Fixed[] = {
    "Large trees next to a lamp take its light",
    nullptr};
constexpr const char* k2131Added[] = {nullptr};

constexpr const char* k2130Added[] = {
    "Lamp lighting: Instant (GPU) updates every floor at once with real shadows",
    "Outdoor light through openings: garden lamps light rooms through doors, windows and arches",
    "Indoor light through openings: lit rooms shine onto the garden and the next room",
    "Doors block light: closed doors stop lamp light, glass doors let it through",
    "Walls shade lamp light near the ground: grass, paths and curbs behind walls stay dark",
    "Shadow softness: light edges soften with the lamp's size",
    "Smooth light maps: lamp light in rooms without blocks, bands or rings",
    nullptr};
constexpr const char* k2130Improved[] = {
    "Classic lamp lighting is lighter: light updates after release, all floors together",
    "Bushes and trees behind walls and houses get no garden lamp light",
    "Dragging a lamp is smoother",
    "Less work per frame for drawing and lighting",
    nullptr};
constexpr const char* k2130Fixed[] = {
    "Disabled lamps no longer light nearby objects",
    "Outdoor lamps no longer light foliage by day",
    "Garden lamps reach colonnades and porches on a foundation",
    "Columns inside arches get lamp light",
    "Light under houses on foundations is no longer stopped by a false ceiling",
    "Upper-story railings no longer pick up light from ground lamps",
    nullptr};

constexpr const char* k2123Added[] = {
    "Realistic lamp reach: lamp light on outside walls fades with distance",
    nullptr};
constexpr const char* k2123Improved[] = {
    "Lamp edits all at once: the lamp's floor updates first, other floors together",
    "Objects, fences and windows take the same lamp light as nearby walls",
    "Walls block light on objects is now called Buildings block light on objects",
    "Removed Light behind balconies; balcony floors now block lamps below them",
    nullptr};
constexpr const char* k2123Fixed[] = {
    "A lamp under a balcony no longer lights walls and objects above it",
    "Fence and railing tops above the lamps no longer take ground light",
    "Outdoor lamps no longer light walls, objects and ground in daylight",
    nullptr};

constexpr const char* k2122Added[] = {"Presets can have their own keyboard shortcuts", nullptr};
constexpr const char* k2122Improved[] = {"Keyboard shortcuts now apply presets instead of single filters", nullptr};
constexpr const char* k2122Fixed[] = {nullptr};

constexpr const char* k2121Added[] = {nullptr};
constexpr const char* k2121Improved[] = {"Exterior walls respond a little faster to lighting changes", nullptr};
constexpr const char* k2121Fixed[] = {
    "Fence lighting better follows the position of lamps",
    "Gates receive lighting more consistent with fences",
    nullptr};

constexpr const char* k2120Added[] = {
    "3D CUBE LUTs with adjustable strength",
    "Presets have their own page and can be shared as TOML or ZIP",
    "Restart Apex graphics without losing your settings",
    nullptr};
constexpr const char* k2120Improved[] = {nullptr};
constexpr const char* k2120Fixed[] = {
    "Screen effects preserve transparency and restore graphics state",
    nullptr};

constexpr const char* k2111Added[] = {nullptr};
constexpr const char* k2111Improved[] = {
    "Removed Temporal smoothing and Thin object detail from Ambient Occlusion",
    "Ambient Occlusion and Sim Occlusion remain available",
    nullptr};
constexpr const char* k2111Fixed[] = {nullptr};

constexpr const char* k2110Added[] = {
    "Color groups have their own switches and keep your adjustments",
    "Right-click a filter to assign an optional keyboard shortcut",
    nullptr};
constexpr const char* k2110Improved[] = {nullptr};
constexpr const char* k2110Fixed[] = {
    "Corrected screen-effect timing when hiding the game interface",
    nullptr};

constexpr const char* k2101Added[] = {nullptr};
constexpr const char* k2101Improved[] = {
    "Placing and moving outdoor lamps updates wall lighting faster, especially on multi-story lots",
    "Lighting colors, brightness, shadows and reach are unchanged",
    nullptr};
constexpr const char* k2101Fixed[] = {nullptr};

constexpr const char* k2100Added[] = {
    "Light behind balconies: softer light and shadows on walls above",
    nullptr};
constexpr const char* k2100Improved[] = {
    "Captures use less storage, and editing lamps takes less repeated work",
    nullptr};
constexpr const char* k2100Fixed[] = {
    "Ground lamps light upper-story walls with smoother falloff",
    "Doors and windows on foundations receive lamp light; walls keep it out of enclosed yards",
    nullptr};

constexpr const char* k290Added[] = {
    "The menu now supports all 21 game languages",
    nullptr};
constexpr const char* k290Improved[] = {
    "Lamp cones and foundation lighting are more accurate",
    "All Lighting options are enabled in the starting profiles",
    nullptr};
constexpr const char* k290Fixed[] = {
    "Apex catches its own errors instead of closing the game",
    nullptr};

constexpr const char* k282Added[] = {nullptr};
constexpr const char* k282Improved[] = {
    "What's new shows the last 8 versions, with a scroll bar",
    nullptr};
constexpr const char* k282Fixed[] = {nullptr};

constexpr const char* k281Added[] = {nullptr};
constexpr const char* k281Improved[] = {
    "Banding Fix on by default in every profile, with Smooth gradients at 8%",
    nullptr};
constexpr const char* k281Fixed[] = {
    "Doors no longer take the light of the room behind them",
    "Snowy ground under rugs is no longer darker than the rest of the lot",
    nullptr};

constexpr const char* k280Added[] = {
    "Light through doors and windows: walled yards without a roof lit only through their openings",
    "Lamp colors stay near lamps: a colored lamp no longer tints far floors and shiny objects",
    "Windows take outdoor light: their outer side lit by the lamps outside",
    nullptr};
constexpr const char* k280Improved[] = {
    "Lamp glow and shore reflections on lakes in rain and snow",
    "Shore reflections on Twinbrook's sea in rain",
    nullptr};
constexpr const char* k280Fixed[] = {
    "Indoor lamp light with Light detail High: no more 1 m squares or light through walls",
    "Lamp posts light the deck of a house on a foundation next to them",
    "Lamps no longer light floors above them or plants outside their beam",
    "Furniture behind a wall no longer takes the lamp of the next room",
    "Moving a lamp updates the light faster",
    "Wall lamp light at the right height on tall walls and houses on a foundation (a game bug)",
    "Color works in Edit in Game without turning it off and on",
    "Fence and curb tops no longer turn dark at night",
    "Color and screen effects no longer come and go with the camera in small worlds",
    nullptr};

// 2.7.1: 2.7.0 with the build an antivirus engine flagged changed (many players never got 2.7.0: Nexus held it), so it lists
// 2.7.0's lines too
constexpr const char* k271Fixed[] = {
    "No false alarm from antivirus programs that use BitDefender's engine",
    "Color settings and filters work again with Ambient Occlusion, Edge Smoothing or Depth Blur on",
    "No crash after the first loading screen with dxwrapper",
    "Screen effects wait until the world is drawn, never on menus or loading screens",
    "The pie menu no longer leaves an unfiltered box or a grey square",
    "Depth Blur no longer blurs the save screen",
    "The unused AMD Vulkan driver stays out of the game on PCs with AMD integrated graphics",
    nullptr};

constexpr const char* k270Added[] = {
    "Filters in Color: 26 looks to stack, each with its own strength",
    "LUT filter: your own look-up tables from the LUTs folder",
    "Lamp switches all at once: rooms, furniture and ground change together",
    "Lot Streaming page, off by default: more lots in full detail (by idavidveiga)",
    "Ambient Occlusion: Temporal smoothing, Half resolution and Thin object detail",
    "Light detail: sharper lamp light on walls and floors",
    "Room to save, Lighter window updates and Faster scripts in Performance",
    nullptr};
constexpr const char* k270Improved[] = {
    "The ground around switched lamps changes in one frame",
    "Furniture takes the light of lamps on other stories through openings",
    "A ground floor wall lamp also lights the half wall of the balcony above it",
    "Walls block lamp light on outdoor floors, objects and fences",
    "A lot you enter corrects its lighting sooner",
    "Moving or switching lamps in Build mode updates rooms sooner",
    "Lot edges stay seamless in rain, snow and melting snow",
    "Shore reflections on the water of Twinbrook, Bridgeport and Moonlight Falls",
    "Banding Fix has its own page; Smooth gradients is off by default",
    "The menu and start note open from the world selector on",
    "Built-in profiles leave Water & Snow, Banding Fix and Lot Streaming as you set them",
    "Sim Occlusion is on by default, and Ambient Occlusion has less grain",
    "Fewer hitches when lots stream in: lot lighting and new objects spread over frames",
    "Faster object and game file lookups",
    "No long frame when the ground light is rebuilt at load or with Refresh lighting",
    "Apex uses less memory and does less work while drawing",
    nullptr};
constexpr const char* k270Fixed[] = {
    "Screen effects wait until the world is drawn, never on menus or loading screens",
    "The pie menu no longer leaves an unfiltered box or a grey square",
    "Depth Blur no longer blurs the save screen",
    "The unused AMD Vulkan driver stays out of the game on PCs with AMD integrated graphics",
    nullptr};

constexpr const char* k260Added[] = {
    "Sim Occlusion: soft contact shadows on Sims, with separate body and hair strength",
    "A Distance slider for Ambient Occlusion",
    "A welcome page with ready-made profiles: Performance, Default and Quality",
    "An Attention page that appears only when something blocks an effect",
    "Filtered screenshots with F8, saved in the game's Screenshots folder or in Apex Radiance's",
    "Refresh lighting in Lighting > Overview, without Developer mode",
    "What's new: click the version at the bottom of the menu",
    nullptr};
constexpr const char* k260Improved[] = {
    "A cleaner menu: one-line header, footer with the version in the middle",
    "Hold Alt over the menu to hide it completely",
    "Buttons, fields and rows share the same sizes and alignment on every page",
    "Shortcuts: pick a set (letters, numbers or F keys) and change any shortcut",
    "Profiles: the built-in ones are always listed, with 30 new icons",
    "Profiles: choose which settings to apply from a clear selection card",
    "Clearer Lighting page, with fine tuning moved under Advanced",
    "Indoor lamps light several stories through stairwells and open floors",
    "Indoor light updates sooner after adding a story, a roof or closing a room",
    "The Optimize rendering switch is gone: Apex renders as it did before 2.5.6",
    "The page and card reset buttons are gone; every control keeps its own default",
    nullptr};
constexpr const char* k260Fixed[] = {
    "Lighting updates after editing lamps and after day and night changes in Build mode",
    "Ground brightness works on every kind of terrain, with no edge at lot borders",
    "Lamp light no longer leaks through walls or into raised rooms on other stories",
    "Depth Blur and the start note wait until the world has finished loading",
    "Effects keep working when the game interface is hidden",
    "Typing in the cheat console no longer triggers Apex shortcuts",
    nullptr};

constexpr const char* k256Added[] = {"Lamp light on alpha-blended sidewalks", nullptr};
constexpr const char* k256Improved[] = {"Rendering optimizations are on by default", nullptr};
constexpr const char* k256Fixed[] = {"Street lamps outside lots update the lighting after their color changes", nullptr};

constexpr Release kReleases[] = {
    {"5.0.0", "", k500Added, k500Improved, k500Fixed, nullptr, k500Highlights, k500Targets, k500HighlightLines,
     "Atmosphere, longer shadows", true, k500HighlightIcons},
    {"4.3.18", "2026-12-14", nullptr, nullptr, k4318Fixed, "Leaving the beta channel puts the stable version back"},
    {"4.3.17", "2026-12-14", k4317Added, nullptr, nullptr, "Lots that Sims 3 Modernization unloads can keep their distant look"},
    {"4.3.16", "2026-12-14", k4316Added, nullptr, nullptr, "Apex Launcher: keep your .package files as they are"},
    {"4.3.15", "2026-12-14", k4315Added, nullptr, nullptr, "Apex Launcher: try new versions early with the beta channel"},
    {"4.3.14", "2026-12-10", nullptr, nullptr, k4314Fixed, "Apex Launcher: Sims 3 Modernization updates bring new settings and keep yours"},
    {"4.3.12", "2026-12-06", nullptr, nullptr, k4312Fixed, "Apex Launcher: conflicts with a merge name the mods inside it"},
    {"4.3.11", "2026-12-06", nullptr, nullptr, k4311Fixed, "Apex Launcher: a mod already inside another is named as the one to turn off"},
    {"4.3.10", "2026-12-06", nullptr, nullptr, k4310Fixed, "Lot ground: night light carries on past the lot border with shader mods"},
    {"4.3.9", "2026-12-06", nullptr, nullptr, k439Fixed, "Lot floors: no more crash right after the game rebuilds them"},
    {"4.3.8", "2026-12-05", nullptr, nullptr, k438Fixed, "Ambient Occlusion: the map view gets its soft shade back"},
    {"4.3.7", "2026-12-05", nullptr, k437Improved, k437Fixed, "RTX Remix bridge: no more crash on a lot's floor in Build mode"},
    {"4.3.6", "2026-12-05", nullptr, k436Improved, k436Fixed, "Apex Launcher 2.5.5: duplicate script warnings only for real conflicts"},
    {"4.3.5", "2026-12-04", nullptr, k435Improved, k435Fixed, "Apex Launcher 2.5.4: never loads a mod twice, and keeps your saves safer"},
    {"4.3.4", "2026-12-04", nullptr, k434Improved, k434Fixed, "Shaders: every pack on ReShade's list looks as it does in ReShade"},
    {"4.3.3", "2026-12-03", nullptr, k433Improved, k433Fixed, "Shaders: presets look as they do in ReShade, and stay on in Edit Town"},
    {"4.3.2", "2026-12-03", nullptr, k432Improved, k432Fixed, "Apex Launcher 2.5.2: mod priority you can switch back and forth"},
    {"4.3.1", "2026-12-02", k431Added, k431Improved, k431Fixed, "Apex Launcher 2.5.1: a report that fills itself while you play"},
    {"4.3.0", "2026-12-02", k430Added, k430Improved, k430Fixed, "Apex Launcher 2.5.0: report a problem without leaving the launcher", nullptr, nullptr, nullptr, "Shaders as in ReShade, steadier lots"},
    {"4.2.3", "2026-12-01", nullptr, k423Improved, k423Fixed, "Apex Launcher 2.4.2: Add mods in a merge's details, and a list that scrolls to the end"},
    {"4.2.2", "2026-12-01", nullptr, nullptr, k422Fixed, "The EA app version always opens your worlds ready to play"},
    {"4.2.1", "2026-11-30", nullptr, nullptr, k421Fixed, "Apex Launcher 2.4.1: merge backups without folders inside folders"},
    {"4.2.0", "2026-11-30", k420Added, k420Improved, k420Fixed, "Apex Launcher 2.4.0: each save with its own experience, and every backup in one place", nullptr, nullptr, nullptr, "EA app worlds open ready to play"},
    {"4.1.9", "2026-11-30", k419Added, k419Improved, k419Fixed, "Apex Launcher 2.3.8: worlds without administrator, and a camera that turns at once"},
    {"4.1.8", "2026-11-30", nullptr, k418Improved, k418Fixed, "Apex Launcher 2.3.7: names what is still open when the game has to be closed"},
    {"4.1.7", "2026-11-26", nullptr, k417Improved, nullptr, "Apex Launcher 2.3.6: its own update sits with the others beside Play"},
    {"4.1.6", "2026-11-26", nullptr, nullptr, k416Fixed, "Apex Launcher 2.3.5: saves opened on the EA app version run normally"},
    {"4.1.5", "2026-11-26", nullptr, k415Improved, nullptr, "Apex Launcher 2.3.4: the note that the game closed on its own can be closed"},
    {"4.1.4", "2026-11-26", k414Added, k414Improved, k414Fixed, "Apex Launcher 2.3.3: update without playing, and the EA app version skips the Sims 3 launcher"},
    {"4.1.3", "2026-11-26", k413Added, k413Improved, k413Fixed, "Apex Launcher 2.3.2: game caches in Saves, Sims3Packs as mods and your theme in this menu"},
    {"4.1.2", "2026-11-26", k412Added, k412Improved, k412Fixed, "Apex Launcher 2.3.1: load order, a health card on Home and new scrapbook frames"},
    {"4.1.1", "2026-11-25", k411Added, k411Improved, k411Fixed, "Apex Launcher 2.3: a new look, Game settings, backups of your saves and faster merges"},
    {"4.1.0", "2026-11-24", k410Added, nullptr, nullptr, "Apex Radiance Setup becomes Apex Launcher, your home for playing The Sims 3", nullptr, nullptr, nullptr, "Apex Launcher replaces Setup"},
    {"4.0.14", "2026-11-23", nullptr, k4014Improved, k4014Fixed},
    {"4.0.13", "2026-11-20", k4013Added, k4013Improved, k4013Fixed, "4K videos, and ReShade looks that leave Sims' hair alone"},
    {"4.0.12", "2026-11-20", nullptr, k4012Improved, k4012Fixed},
    {"4.0.11", "2026-11-19", nullptr, nullptr, k4011Fixed},
    {"4.0.10", "2026-11-19", nullptr, nullptr, k4010Fixed},
    {"4.0.9", "2026-11-19", nullptr, nullptr, k409Fixed},
    {"4.0.8", "2026-11-19", nullptr, nullptr, k408Fixed},
    {"4.0.7", "2026-11-19", k407Added, k407Improved, k407Fixed, "Lamp light stays behind walls and follows every switch and drag at once", k407Highlights},
    {"4.0.6", "2026-11-18", nullptr, k406Improved, nullptr, "Potted plants cast soft, leaf-shaped shadows under your lamps", k406Highlights},
    {"4.0.5", "2026-11-18", k405Added, k405Improved, k405Fixed,
     "A simpler Shaders page: build a look and add its shaders without leaving it", k405Highlights},
    {"4.0.4", "2026-11-18", k404Added, k404Improved, k404Fixed,
     "ReShade effects that match ReShade, and a Shaders page that keeps your changes", k404Highlights},
    {"4.0.3", "2026-11-17", nullptr, k403Improved, k403Fixed, "One-click frame generation in Setup, for a smoother game on newer cards"},
    {"4.0.2", "2026-11-16", nullptr, k402Improved, k402Fixed, "Steadier lot lighting when the camera moves, and a smoother game"},
    {"4.0.1", "2026-11-15", nullptr, k401Improved, nullptr},
    {"4.0.0", "2026-11-14", k400Added, k400Improved, k400Fixed,
     "ReShade looks inside Apex, and screenshots and videos with your effects", k400Highlights, nullptr, nullptr,
     "ReShade looks inside Apex, 4K videos"},
    {"3.2.3", "2026-11-14", nullptr, k323Improved, k323Fixed},
    {"3.2.2", "2026-11-13", nullptr, nullptr, k322Fixed},
    {"3.2.1", "2026-11-13", nullptr, nullptr, k321Fixed},
    {"3.2.0", "2026-11-13", nullptr, k320Improved, k320Fixed, "Instant lamp light arrives much sooner, the game runs faster, and no black lot ground on the bridge"},
    {"3.1.6", "2026-11-12", nullptr, k316Improved, nullptr},
    {"3.1.5", "2026-11-12", nullptr, nullptr, k315Fixed},
    {"3.1.4", "2026-11-12", nullptr, k314Improved, nullptr},
    {"3.1.3", "2026-11-12", nullptr, k313Improved, k313Fixed, "A smooth camera when zoomed out, and steadier lamp light at night"},
    {"3.1.2", "2026-11-12", k312Added, k312Improved, k312Fixed, "Smoother camera, and lamp light that stays put around town"},
    {"3.1.1", "2026-11-11", nullptr, k311Improved, k311Fixed, "Better compatibility with the RTX Remix bridge, and fewer crashes"},
    {"3.1.0", "2026-11-10", k310Added, k310Improved, k310Fixed,
     "A frame-rate limit and window modes, a new Overview with game memory, and fences dark behind walls", k310Highlights},
    {"3.0.0", "2026-11-09", k300Added, k300Improved, k300Fixed,
     "Indoor lamps light up on the graphics card, with shadows, and light passes cleanly through doors, arches and glass", k300Highlights},
    {"2.18.4", "2026-10-31", nullptr, k2184Improved, k2184Fixed, "Lamp shadows on the ground follow a dragged lamp at once"},
    {"2.18.3", "2026-10-30", nullptr, nullptr, k2183Fixed, "Steady lamp light on sidewalks and at lot edges"},
    {"2.18.2", "2026-10-29", k2182Added, k2182Improved, k2182Fixed, "Lamp posts light the walls of neighbouring lots"},
    {"2.18.1", "2026-10-29", nullptr, nullptr, k2181Fixed, "Fixes for fences, deleted lamps and rainy ground"},
    {"2.18.0", "2026-10-29", k2180Added, k2180Improved, k2180Fixed, "Lighting options in tabs, one Ground light slider, and lamp light through fences"},
    {"2.17.2", "2026-10-28", k2172Added, nullptr, nullptr, "Offers to fix Performance Patch options that freeze Sims"},
    {"2.17.1", "2026-10-27", nullptr, k2171Improved, k2171Fixed, "A lamp's light stays in its own room"},
    {"2.17.0", "2026-10-27", k2170Added, k2170Improved, nullptr},
    {"2.16.3", "2026-10-27", nullptr, nullptr, k2163Fixed},
    {"2.16.2", "2026-10-27", nullptr, k2162Improved, k2162Fixed},
    {"2.16.1", "2026-10-27", k2161Empty, k2161Empty, k2161Fixed},
    {"2.16.0", "2026-10-27", k2160Added, k2160Improved, k2160Fixed},
    {"2.15.6", "", k2156Empty, k2156Improved, k2156Fixed},
    {"2.15.5", "", k2155Empty, k2155Empty, k2155Fixed},
    {"2.15.4", "2026-10-24", k2154Added, k2154Improved, k2154Fixed},
    {"2.15.3", "2026-10-23", k2153Added, k2153Improved, k2153Fixed},
    {"2.15.2", "2026-10-22", nullptr, nullptr, k2152Fixed},
    {"2.15.1", "2026-10-22", k2151Added, k2151Improved, k2151Fixed},
    {"2.15.0", "2026-10-21", k2150Added, k2150Improved, k2150Fixed},
    {"2.14.0", "2026-10-20", k2140Added, k2140Improved, k2140Fixed},
    {"2.13.2", "2026-10-15", k2132Added, k2132Improved, k2132Fixed},
    {"2.13.1", "2026-10-15", k2131Added, k2131Improved, k2131Fixed},
    {"2.13.0", "2026-10-14", k2130Added, k2130Improved, k2130Fixed},
    {"2.12.3", "2026-10-13", k2123Added, k2123Improved, k2123Fixed},
    {"2.12.2", "2026-10-12", k2122Added, k2122Improved, k2122Fixed},
    {"2.12.1", "2026-10-12", k2121Added, k2121Improved, k2121Fixed},
    {"2.12.0", "2026-10-09", k2120Added, k2120Improved, k2120Fixed},
    {"2.11.1", "2026-10-08", k2111Added, k2111Improved, k2111Fixed},
    {"2.11.0", "2026-10-07", k2110Added, k2110Improved, k2110Fixed},
    {"2.10.1", "2026-10-07", k2101Added, k2101Improved, k2101Fixed},
    {"2.10.0", "2026-10-07", k2100Added, k2100Improved, k2100Fixed},
    {"2.9.0", "2026-10-07", k290Added, k290Improved, k290Fixed},
    {"2.8.2", "2026-10-07", k282Added, k282Improved, k282Fixed},
    {"2.8.1", "2026-10-07", k281Added, k281Improved, k281Fixed},
    {"2.8.0", "2026-10-07", k280Added, k280Improved, k280Fixed},
    {"2.7.1", "2026-10-06", k270Added, k270Improved, k271Fixed},
    {"2.7.0", "2026-10-06", k270Added, k270Improved, k270Fixed},
    {"2.6.0", "2026-10-05", k260Added, k260Improved, k260Fixed},
    {"2.5.6", "2026-10-03", k256Added, k256Improved, k256Fixed},
};

} // namespace

int Count() { return static_cast<int>(std::size(kReleases)); }
const Release& Get(int index) { return kReleases[index < 0 || index >= Count() ? 0 : index]; }

} // namespace ApexChangelog
