#pragma once
// ApexRadiance.toml: Apex Radiance's own configuration, in Documents\...\Apex Radiance\ (never S3SS.toml).
//   [meta]               version, the build that wrote it, the one-time migration from S3SS.toml, lighting_defaults (apex_lighting_defaults.h)
//   [ui]                 toggle_key, font_scale, shortcuts and screenshot capture settings, legacy welcome_done/key_chosen, start_profile_done, sidebar_collapsed, changelog_seen, new_rows_seen, profile_shortcuts,
//                        and Apex Launcher's colours for the menu: theme, theme_ui_mode ("dark" or "light") and one theme_ui_* key per
//                        design token (content, pane, card, raised, hover, pill, selected, card_border, input_border,
//                        input_border_hover, text, soft_text, muted, icon_muted, accent, on_accent, accent_text, accent_soft,
//                        accent_line, gradient_from, gradient_to, ink, error, warning, success)
//                        (written by the launcher, read before the menu is made and again when the file changes, kept as they
//                        are on save); for Apex before 5.0.0 also theme_accent, theme_accent_dark, theme_accent_light,
//                        theme_segment_on, theme_gradient_from, theme_gradient_to, theme_ink
//   [qol.picture]        Picture filters (same keys as the combined build)
//   [qol.frame_profiler] Frame Profiler (development build)
//   [patches.<Name>]     one table per feature: enabled + its settings (same keys as before the split)
//   [capture]            screenshots and videos: sound, notes, [capture.screenshot], [capture.video] (apex_capture.h)
// Writes are atomic (temporary file + replace) and debounced: RequestSave marks the file dirty, the pump thread writes it
// a second later.
#include <windows.h>
#include <mutex>
#include <string>
#include <vector>
#include <toml++/toml.hpp>
#include "key_combo.h"

namespace toml {
inline namespace v3 {
class table;
}
} // namespace toml

namespace ApexConfig {

struct KeyChord {
    UINT vk = VK_F11;
    bool ctrl = true;
    bool shift = true;
    bool alt = false;
    bool operator==(const KeyChord&) const = default;
};

// A key combination that applies a preset ([ui.profile_shortcuts]: the preset's key = its virtual-key codes). Kept in the
// player's settings, never in the preset files: sharing a preset does not carry anyone's keys.
struct ProfileShortcut {
    std::string preset; // a file in Profiles (its name) or a built-in preset ("#builtin<index>")
    KeyCombo keys;
};

struct UiSettings {
    KeyChord toggle;       // opens / closes the Apex menu (default Ctrl+Shift+F11; S3SS uses a bare Insert)
    bool developerMode = false; // applies next game start; enabling requires UI confirmation
    float fontScale = 1.0f;
    bool recommendS3SS = true; // the "Recommended: Sims3SettingsSetter" card while S3SS is not loaded ([ui] recommend_s3ss)
    bool startNote = true;     // the "Apex Radiance is ready, press <key>" note at every start ([ui] start_note)
    bool captureScreenshot = true; // the Report a problem captures also save Screenshot.png ([ui] capture_screenshot)
    bool captureVideo = false;     // a Report a problem recording also saves Video.mp4 ([ui] capture_video)
    int captureMaxMb = 2048;    // Captures\ is pruned (oldest capture folders first) above this size ([ui] capture_max_mb; 0 = no size limit)
    int captureMaxFolders = 30; // ...and above this many capture folders ([ui] capture_max_folders; 0 = no count limit)
    bool welcomeDone = false;  // legacy welcome-tour flag, kept when reading and writing older configs
    bool keyChosen = false;    // legacy first-start key prompt flag; no longer gates the menu or startup hint
    bool startProfileDone = false; // the welcome page was shown ([ui] start_profile_done; false only for a new installation: a config without it counts as true)
    int hotkeyPreset = -1;     // Hotkeys::Preset of the other shortcuts ([ui] hotkey_preset = "letters" / "numbers" / "fkeys"; missing = -1: the F keys)
    KeyChord compareKey{0, true, true, false}; // the player's own key for Compare ([ui] compare_key; vk 0 = the preset's)
    KeyChord refreshKey{0, true, true, false}; // the player's own key for Refresh ([ui] refresh_key; vk 0 = the preset's)
    KeyChord probeKey{0, true, true, false}; // optional override for Light Probe ([ui] probe_key; vk 0 = the preset's)
    KeyChord diagnosticsKey{0, true, true, false}; // optional override for Light Diag ([ui] diagnostics_key; vk 0 = the preset's)
    KeyChord recorderKey{0, true, true, false}; // optional override for Recording ([ui] recorder_key; vk 0 = the preset's)
    KeyChord frameCaptureKey{0, true, true, false}; // optional override for Frame Capture ([ui] frame_capture_key; vk 0 = the preset's)
    KeyChord searchKey{'F', true, false, false}; // focuses settings search while the menu is open ([ui] search_key)
    KeyChord peekKey{VK_MENU, false, false, false}; // hold to peek through the menu ([ui] peek_key)
    KeyChord pictureCompareKey{'B', false, false, false}; // hold to bypass Picture while over the menu ([ui] picture_compare_key)
    bool screenshotShortcutEnabled = true; // intercept a configurable key for filtered screenshots ([ui] screenshot_shortcut_enabled)
    KeyChord looksKey{'L', true, true, false}; // switches the ReShade/GShade looks on and off ([ui] looks_key)
    KeyChord screenshotKey{VK_F8, false, false, false}; // F8 alone: an extra filtered screenshot (Ctrl+Shift+F8 is the lighting snapshot); the game's own C stays untouched
    // [ui] screenshot_folder: "game" (Documents\...\The Sims 3\Screenshots), "apex" (Apex Radiance\Screenshots) or "custom"
    // ([ui] screenshot_custom_folder, UTF-8; the game's folder while none is chosen or it cannot be created)
    int screenshotFolder = 0; // 0 game, 1 apex, 2 custom
    std::string screenshotCustomFolder;
    bool screenshotHideGameUi = true; // temporarily toggle the game's F10 UI visibility only while taking the screenshot
    int minePresetBase = 0; // the preset the "mine" keys started from (its keys for the tools) ([ui] mine_base)
    bool sidebarCollapsed = false; // the sidebar is the icon-only rail ([ui] sidebar_collapsed)
    std::string testBuildSeen; // acknowledged public test version ([ui] test_build_seen)
    bool roomToSaveAsked = false; // the one-time question "Keep Room to save on?" was answered ([ui] room_to_save_asked)
    bool detailedLog = true; // (on by default since 4.3.1) the log also keeps debug lines and every line names its thread ([ui] detailed_log; Tools > Report a problem)
    bool restartHost = false; // start ts3wrap.exe, which offers a restart into the last save after a low-memory save and a normal quit ([ui] restart_host; no menu option)
    std::vector<std::string> oopPlugins; // 64-bit service DLLs ts3wrap.exe loads from its own folder ([oop] plugins: bare file names, none by default; no menu option)
    bool s3ssTexturesAsked = false; // the uncompressed textures question was answered; cleared when both options are off, so turning one on again asks again ([ui] s3ss_textures_asked)
    bool s3ppSpinAsked = false; // the one-time question about Sims3Performance's spin next to sims3-modernization was answered ([ui] s3pp_spin_asked)
    std::string changelogSeen; // the newest What's new version opened; the version button shows a dot until then ([ui] changelog_seen)
    std::string newRowsSeen; // the newest version, then the What's new targets whose page was opened: their "New" chips are gone ([ui] new_rows_seen)
    int language = -1;             // menu language: -1 = Windows' display language, else I18n::Lang ([ui] language = "auto" or I18n::Code: "en", "pt", ..., "zh_hant", "th")
    std::vector<ProfileShortcut> profileShortcuts; // optional, none by default ([ui.profile_shortcuts]); Presets page
};

std::string KeyChordText(const KeyChord& chord); // "Ctrl+Shift+F11"
bool ParseKeyChord(const std::string& text, KeyChord& out);
std::string KeyName(UINT vk);

UiSettings GetUi();
void SetUi(const UiSettings& ui); // and saves (debounced)

// One-time migration (call_once), only while ApexRadiance.toml does not exist:
//  1. the previous standalone build's S3SS\Apex\Apex.toml (same schema) is copied as it is; its apex_imgui.ini is
//     not (the menu's scale changed: the new default window size applies); the old folder stays;
//  2. else the combined build's S3SS.toml: backed up to S3SS.toml.pre-split.bak (in the Apex Radiance folder), then
//     only the settings the features of this build read are carried over (needs PatchManager::CreateAll() first);
//  3. else defaults.
// Then, on every start until [meta] lighting_defaults says done: the new lighting defaults, for keys still at the old ones.
void EnsureMigrated();
std::string MigrationNote(); // what the migration did, for the log and the Settings page (Status > Settings)

// [ui], [qol.*] (no feature is installed here)
void LoadDeveloperMode(); // before feature construction; chooses startup-only runtime gates
void LoadSettings();
// [patches.*]: installs the enabled features, then the ones on by default that the file does not mention
void LoadFeatures();

// Parses ApexRadiance.toml; false when it is missing or unreadable (out is left empty).
bool ReadRoot(toml::table& out, bool* damaged = nullptr);
// The menu's frame and a save's reading of the features take turns: both walk the same lists, on two threads
std::recursive_mutex& SettingsLock();
bool Save(std::string* error = nullptr);
void RequestSave();
void PumpAutosave(); // pump thread
// A save is waiting (a requested save or unsaved feature changes): the menu's status bar says "Saving…"
bool SavePending();

// ---- feature state: looks, profiles and undo (menu, render thread) ----
// The tables ApexRadiance.toml keeps for the features: [patches.<Name>] (every feature, or only the ones a profile
// carries: Night Lights, Every-Story Ground Light, Edge Smoothing, Depth Blur), [qol.picture]. Legacy [display] values are ignored.
// While the Compare shortcut has these features off (apex_gui ToggleCompare), saves and profiles store them as on: the
// comparison is never saved (review 30/09, H2). Empty = none.
void SetCompareOverride(const std::vector<std::string>& patches, bool picture);
void CaptureFeatureState(toml::table& out, bool profileFeaturesOnly = false);
// The strength of Water Reflections (above 0) from before its switch or Turn off Apex set it to 0, put back with it
float LastShoreReflection();
void KeepShoreReflection(float strength);
// Applies such a table live, like changes in the menu: only the sections that differ from the current state (feature
// settings and on / off through ApexPatch::ApplyTableLive, Picture through SetParams); sections the table does not have stay as they are. Marks unsaved changes and requests a save.
void ApplyFeatureState(const toml::table& state);
// Every feature at its defaults, as a CaptureFeatureState table: each setting's default and its default on / off, and
// Color at its defaults. The menu's own preferences (language, key, text size) are not included.
void DefaultFeatureState(toml::table& out);

// ---- profiles: Documents\...\Apex Radiance\Profiles\<name>.toml ----
// Each file is CaptureFeatureState(profile features), limited to the parts chosen when it was saved, plus [meta] (the
// build that wrote it). Loading applies the parts the user picks among those the file has (KeepProfileParts). Names: letters, digits,
// space, - and _ only (letters of any script), at most 64 bytes of UTF-8 (SanitizeProfileName; empty = not usable).
inline constexpr int kProfileNameMax = 64;
std::string SanitizeProfileName(const std::string& raw);
std::string CutProfileName(const std::string& name, size_t bytes); // at most that long, never inside a letter
bool SameProfileName(const std::string& a, const std::string& b);  // the same file (upper and lower case alike)
std::vector<std::string> ListProfiles(); // sorted by name (case-insensitive)
bool ProfileExists(const std::string& name);
// The parts of a profile, as bit flags (index i = bit 1 << i)
enum ProfilePart : unsigned {
    kPartNightLights = 1u << 0,   // Night Lights and Every-Story Ground Light (with Water & Snow)
    kPartColor = 1u << 1,         // Color ([qol] picture)
    kPartDepthBlur = 1u << 2,     // Depth Blur
    kPartEdgeSmoothing = 1u << 3, // Edge Smoothing
    // Bit 4 is reserved for retired window profiles; other category bits do not shift.
    kPartPerformance = 1u << 5,   // the Performance page's features
    kPartShortcuts = 1u << 6,     // keyboard and screenshot shortcut settings; not saved by default
    kPartDeveloper = 1u << 8, // advanced settings, opt-in and hidden in normal mode
    kPartAmbientOcclusion = 1u << 7, // Ambient Occlusion (after Shortcuts: older saved part masks keep their bits)
    kPartCapture = 1u << 9,       // [capture]: screenshot and video options; not saved by default
    kPartShaders = 1u << 10,      // Image > Shaders: the ReShade look ([patches.Looks]; Color carried it in 3.3.0 development builds)
    kPartSkyLight = 1u << 11,     // World > Sky & Light: its switch, style and edits ([patches.SkyLight]; Lighting carried it before 5.0.0)
    kPartShadows = 1u << 12,      // World > Shadows: its switch and rows ([patches.SunShadows]; no preset before 5.0.0 has it)
};
inline constexpr int kProfilePartCount = 13;
// Parts a preset carries only when picked: unchecked when saving, left out of a one-click Apply
inline constexpr unsigned kPartsOptIn = kPartShortcuts | kPartCapture;
inline constexpr unsigned kProfilePartsAll = ((1u << kProfilePartCount) - 1) & ~(1u << 4);
const char* ProfilePartName(int index); // English, for the menu ("Night Lights")
unsigned ProfilePartsOf(const toml::table& state);         // the parts a profile table has
void KeepProfileParts(toml::table& state, unsigned parts); // removes the other parts from a profile table
void CaptureProfileState(toml::table& out); // current feature state plus optional shortcut categories
bool SaveProfile(const std::string& name, unsigned parts = kProfilePartsAll, std::string* error = nullptr, const std::string& icon = "bookmark");
// Parses the profile (does not apply it: see ApplyFeatureState)
bool ReadProfile(const std::string& name, toml::table& out, std::string* error = nullptr);
// Saves the current setup's `parts` in an existing preset; its other parts keep their stored values
bool UpdateProfile(const std::string& name, unsigned parts, const std::string& icon, std::string* error);
struct ProfileImport {
    struct File { std::string name, bytes; };
    toml::table state;
    std::string lutName, lutBytes;
    std::string lookName, lookBytes; // Looks/<file name>: the Shaders part's ReShade look
    std::vector<File> shaderFiles;   // Shaders/<name>: the player's own shader files the look uses (name as Looks::ValidShaderFileName)
    std::string skyName, skyBytes;   // Sky styles/<file name>: the Sky & Light part's style file
    // A file that is not Apex's own, read as a preset with one part: a ReShade preset (Shaders) or a lighting mod or sky
    // style (Atmosphere)
    enum class Kind { Apex, ReShade, Lighting } kind = Kind::Apex;
    std::string name;                 // what to call it (a foreign file's own name)
    int effects = 0;                  // ReShade: the effects it turns on
    std::vector<std::string> leftOut; // Lighting: the ids of the mod's parts a style cannot carry
    std::vector<std::string> choices; // a ZIP that is not Apex's: the files in it that can be opened (each label once), and the one read
    int choice = 0;
};
// Sharing retains the legacy TOML schema; ZIP adds its referenced LUT as a separate payload.
bool ProfileUsesLut(const toml::table& state);
bool ProfileUsesLook(const toml::table& state);    // the Shaders part's look is a file (looks: or gshade:)
bool ProfileUsesSkyStyle(const toml::table& state); // the Sky & Light part's style is a file in the Sky styles folder
// The player's own shader files the Shaders part's look uses (names relative to the Shaders folder; empty without it)
std::vector<std::string> ProfileShaderFiles(const toml::table& state);
// The packs the Shaders part's look needs ([patches.Looks] packs: pack names)
std::vector<std::string> ProfilePacks(const toml::table& state);
// A LUT, a look file or a sky style file goes with it (or the player's shader files, when withMyShaders and the look has some): a ZIP
bool ProfileUsesPackage(const toml::table& state, bool withMyShaders = false);
bool ExportProfileFile(const std::wstring& path, const toml::table& state, std::string* error = nullptr, bool withMyShaders = false);
// Any file the menu can open: a preset exported by Apex (.toml, .zip), a ReShade preset (.ini), a lighting mod (.package),
// a sky style (.apexsky), or a ZIP holding some of these (choice: which one). Reads and converts only; slow for a large mod
bool ReadProfileImport(const std::wstring& path, ProfileImport& out, std::string* error = nullptr, int choice = 0);
// One part's file (kPartColor: the LUT, kPartShaders: the look, kPartSkyLight: the sky style): true when the import brings it
// and a file of that name is installed with other bytes
bool ProfileImportFileDiffers(const ProfileImport& in, unsigned part);
bool SaveImportedProfile(const std::string& name, const ProfileImport& input, unsigned parts, const std::string& icon,
                         std::string* error = nullptr);
// A saved preset's new name and icon; the values stay. Fails, with nothing changed, when the name is another preset's
bool RenameProfile(const std::string& name, const std::string& newName, const std::string& icon, std::string* error = nullptr);
bool DeleteProfile(const std::string& name, std::string* error = nullptr);
std::wstring ProfilesFolder();  // the Profiles folder inside the Apex Radiance folder (trailing backslash)
bool EnsureProfilesDirectory(); // creates it if needed

} // namespace ApexConfig
