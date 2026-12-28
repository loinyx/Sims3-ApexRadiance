#include "living_world.h"
#include "developer_settings.h"
#include "apex_config.h"
#include "apex_lighting_defaults.h"
#include "apex_version.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "build_flavor.h"
#include "patch_base.h"
#include "picture.h"
#include "screen_control.h"
#include "overview_restore.h"
#include "apex_capture.h"
#include "looks.h"
#include "looks_preset.h"
#include "sky_style_files.h"
#include "sky_style_import.h"
#include "third_party/miniz/miniz.h"
#include "frame_profiler.h"
#include "performance.h"
#include "profile_package.h"
#include "ui/i18n.h"
#include "ui/violet_theme.h"
#include <toml++/toml.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <sstream>

namespace ApexConfig {

// Features the Compare shortcut has off right now: saved as on (SetCompareOverride)
std::vector<std::string> g_compareOff;
bool g_comparePictureOff = false;
namespace {

// [ui] screenshot_folder: "game" (default), "apex" or "custom" (the folder in screenshot_custom_folder)
int ScreenshotFolderMode(const std::string& v) { return v == "apex" ? 1 : (v == "custom" ? 2 : 0); }
const char* ScreenshotFolderName(int mode) { return mode == 1 ? "apex" : (mode == 2 ? "custom" : "game"); }

std::mutex g_fileLock; // one reader/writer of ApexRadiance.toml at a time
std::mutex g_uiLock;
UiSettings g_ui;
toml::table g_importedDeveloper; // pending preferences imported while restart is required
std::atomic<bool> g_saveRequested{false};
std::atomic<bool> g_unread{false}; // ApexRadiance.toml is there and could not be read: the next save keeps it as .bak
std::atomic<std::chrono::steady_clock::time_point> g_saveRequestedAt{};
std::once_flag g_migrateOnce;
std::string g_migrationNote = "not run";
std::mutex g_noteLock;

constexpr int kConfigVersion = 1;
constexpr auto kSaveDelay = std::chrono::milliseconds(1000);

// Features whose tables come over from S3SS.toml (the others were removed from the standalone: their tables are dropped)
const char* const kMigratedPatches[] = {"NightTerrainRelight", "EdgeSmoothing", "DepthBlur", "FrameCapture"};

void SetNote(std::string note) {
    std::lock_guard<std::mutex> lock(g_noteLock);
    g_migrationNote = std::move(note);
}

std::string Serialize(const toml::table& root) {
    std::ostringstream ss;
    ss << root;
    return ss.str();
}

bool ParseFile(const std::wstring& path, toml::table& out, std::string* error) {
    std::string text;
    if (!ApexUtil::ReadFileBytes(path, text)) return false;
    try {
        out = toml::parse(text);
        return true;
    } catch (const toml::parse_error& e) {
        if (error) *error = std::string(e.description());
        return false;
    }
}

// Copies the keys `keys` of src into dst (only those present).
template <typename Keys> void CopyKeys(const toml::table& src, toml::table& dst, const Keys& keys) {
    for (const auto& k : keys)
        if (const toml::node* n = src.get(k)) dst.insert_or_assign(k, *n);
}

// The previous standalone build (S3SSApex.asi) kept the same schema in Documents\...\S3SS\Apex\Apex.toml: copied as it
// is (every key); its menu layout (apex_imgui.ini) is not. The old folder is left in place. Returns false when there is
// no such file (the caller then migrates from S3SS.toml); true when it was handled, including a failed copy (nothing
// written: the next start tries again, and this session runs on defaults).
bool CopyFromPreviousBuild(const std::wstring& apexFile) {
    const std::wstring legacyFile = ApexPaths::LegacyConfigFile();
    if (legacyFile.empty() || !ApexUtil::FileExists(legacyFile)) return false;
    const std::string legacyUtf8 = ApexUtil::ToUtf8(legacyFile);
    std::string raw;
    if (!ApexUtil::ReadFileBytes(legacyFile, raw)) {
        SetNote("the previous build's " + legacyUtf8 + " could not be read: defaults for now (it is tried again at the next start)");
        LOG_ERROR("[Config] Migration: " + legacyUtf8 + " exists but could not be read; nothing written, retried at the next start");
        return true;
    }
    std::string err;
    bool written;
    {
        std::lock_guard<std::mutex> lock(g_fileLock);
        written = ApexUtil::WriteFileAtomic(apexFile, raw, &err);
    }
    if (!written) {
        SetNote("copying the previous build's Apex.toml failed (" + err + "): defaults for now (it is tried again at the next start)");
        LOG_ERROR("[Config] Migration: could not write " + ApexUtil::ToUtf8(apexFile) + ": " + err);
        return true;
    }
    // The menu layout (apex_imgui.ini) is not copied: the menu's scale changed, so the new default window size applies.
    const std::string note = "copied from the previous build's S3SS\\Apex\\Apex.toml (all settings kept; the old folder was left in place)";
    SetNote(note);
    LOG_INFO("[Config] Migration path: previous standalone build. " + legacyUtf8 + " -> " + ApexUtil::ToUtf8(apexFile));
    LOG_INFO("[Config] " + note);
    return true;
}

void DoMigrate() {
    if (!ApexPaths::EnsureApexDirectory()) {
        SetNote("the " APEX_PRODUCT_NAME " folder could not be created");
        LOG_ERROR("[Config] Cannot create " + ApexUtil::ToUtf8(ApexPaths::ApexDirectory()));
        return;
    }
    const std::wstring apexFile = ApexPaths::ConfigFile();
    if (ApexUtil::FileExists(apexFile)) {
        SetNote("ApexRadiance.toml already exists (no migration needed)");
        LOG_INFO("[Config] Migration path: none (ApexRadiance.toml already exists)");
        return;
    }
    if (CopyFromPreviousBuild(apexFile)) return;

    LOG_INFO("[Config] Migration path: no previous S3SS\\Apex\\Apex.toml; reading S3SS.toml (combined build) if present");
    toml::table out;
    toml::table meta;
    meta.insert("version", kConfigVersion);
    meta.insert("created_by", APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
    std::string note;

    std::string raw;
    if (!ApexUtil::ReadFileBytes(ApexPaths::S3SSConfigFile(), raw)) {
        meta.insert("migrated_from_s3ss", false);
        note = "fresh install (no previous Apex.toml or S3SS.toml): defaults";
    } else {
        // 1. keep the old file exactly as it was (once)
        const std::wstring backup = ApexPaths::MigrationBackup();
        if (!ApexUtil::FileExists(backup)) {
            std::string err;
            if (!ApexUtil::WriteFileAtomic(backup, raw, &err)) LOG_WARNING("[Config] Could not back up S3SS.toml: " + err);
        }
        // 2. carry over only what this build reads
        toml::table src;
        try {
            src = toml::parse(raw);
        } catch (const toml::parse_error& e) {
            meta.insert("migrated_from_s3ss", false);
            note = std::string("S3SS.toml could not be read (") + std::string(e.description()) + "): defaults; the original is in S3SS.toml.pre-split.bak";
        }
        if (note.empty()) {
            std::vector<std::string> carried, missing;
            toml::table qol;
            if (const toml::table* sq = src["qol"].as_table()) {
                size_t n = 0;
                const char* const* keys = Picture::Keys(n);
                if (const toml::table* p = (*sq)["picture"].as_table()) {
                    toml::table pic;
                    for (size_t i = 0; i < n; i++)
                        if (const toml::node* v = p->get(keys[i])) pic.insert_or_assign(keys[i], *v);
                    qol.insert_or_assign("picture", std::move(pic));
                    carried.push_back("qol.picture");
                } else if (const toml::table* h = (*sq)["hdr"].as_table()) {
                    // settings from before the Picture section existed: the grading lived in [qol.hdr]
                    toml::table pic;
                    pic.insert("enabled", (*h)["enabled"].value_or(false));
                    for (const char* k : {"exposure", "contrast", "midtones", "shadows", "highlights", "blacks", "temperature", "tint", "saturation", "vibrance", "sharpen"})
                        if (const toml::node* v = h->get(k)) pic.insert_or_assign(k, *v);
                    qol.insert_or_assign("picture", std::move(pic));
                    carried.push_back("qol.picture (from the old grading in qol.hdr)");
                } else {
                    missing.push_back("qol.picture");
                }
                if (const toml::table* fp = (*sq)["frame_profiler"].as_table()) {
                    qol.insert_or_assign("frame_profiler", *fp);
                    carried.push_back("qol.frame_profiler");
                }
            }
            if (!qol.empty()) out.insert("qol", std::move(qol));

            toml::table patches;
            const toml::table* sp = src["patches"].as_table();
            for (const char* name : kMigratedPatches) {
                const toml::table* t = sp ? (*sp)[name].as_table() : nullptr;
                ApexPatch* patch = PatchManager::Get().Find(name);
                if (!t || !patch) {
                    if (!t) missing.push_back(std::string("patches.") + name);
                    continue;
                }
                toml::table dst;
                if (const toml::node* en = t->get("enabled")) dst.insert_or_assign("enabled", *en);
                CopyKeys(*t, dst, patch->SettingKeys());
                if (std::string_view(name) == "NightTerrainRelight") {
                    // Strengths retuned after v0.1.0 for lighting changes this build does not have: back to v0.1.0's values.
                    dst.insert_or_assign("forcaNosObjetos", 0.57);
                    dst.insert_or_assign("forcaLuzPorPixelNosObjetos", 1.0);
                    dst.insert_or_assign("forcaNasCercas", 1.0);
                }
                patches.insert_or_assign(name, std::move(dst));
                carried.push_back(std::string("patches.") + name);
            }
            if (!patches.empty()) out.insert("patches", std::move(patches));
            meta.insert("migrated_from_s3ss", true);
            auto join = [](const std::vector<std::string>& v) {
                std::string s;
                for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
                return s.empty() ? std::string("none") : s;
            };
            note = "migrated from S3SS.toml (copy in S3SS.toml.pre-split.bak): " + join(carried) + "; not found (defaults): " + join(missing);
        }
    }
    meta.insert("migration", note);
    out.insert("meta", std::move(meta));

    std::string err;
    {
        std::lock_guard<std::mutex> lock(g_fileLock);
        if (!ApexUtil::WriteFileAtomic(apexFile, Serialize(out), &err)) note += " (ApexRadiance.toml could not be written: " + err + ")";
    }
    SetNote(note);
    LOG_INFO("[Config] " + note);
}

// A config of an older build takes the new lighting defaults once (apex_lighting_defaults.h); a new one is only stamped.
void MoveLightingDefaults() {
    std::lock_guard<std::mutex> lock(g_fileLock);
    toml::table root;
    std::string err;
    if (!ParseFile(ApexPaths::ConfigFile(), root, &err)) return; // unreadable: nothing is written, the next start tries again
    const int64_t from = root["meta"]["lighting_defaults"].value_or(int64_t{0});
    if (from >= ApexLightingDefaults::kRevision) return;
    std::string moved;
    for (const std::string& key : ApexLightingDefaults::Apply(root, from)) moved += (moved.empty() ? "" : ", ") + key;
    if (!root["meta"].as_table()) root.insert_or_assign("meta", toml::table{});
    root["meta"].as_table()->insert_or_assign("lighting_defaults", ApexLightingDefaults::kRevision);
    if (!ApexUtil::WriteFileAtomic(ApexPaths::ConfigFile(), Serialize(root), &err)) LOG_ERROR("[Config] Lighting defaults not saved: " + err);
    else if (!moved.empty()) LOG_INFO("[Config] New lighting defaults taken: " + moved);
}

// ---- key chords ----
struct NamedKey {
    UINT vk;
    const char* name;
};
constexpr NamedKey kNamedKeys[] = {
    {VK_MENU, "Alt"},
    {VK_INSERT, "Insert"},   {VK_DELETE, "Delete"},    {VK_HOME, "Home"},          {VK_END, "End"},           {VK_PRIOR, "PageUp"},       {VK_NEXT, "PageDown"},
    {VK_PAUSE, "Pause"},     {VK_SCROLL, "ScrollLock"}, {VK_OEM_3, "Backtick"},     {VK_OEM_MINUS, "Minus"},   {VK_OEM_PLUS, "Equals"},    {VK_OEM_4, "LeftBracket"},
    {VK_OEM_6, "RightBracket"}, {VK_OEM_5, "Backslash"}, {VK_OEM_1, "Semicolon"},   {VK_OEM_7, "Quote"},       {VK_OEM_COMMA, "Comma"},    {VK_OEM_PERIOD, "Period"},
    {VK_RETURN, "Enter"},    {VK_SPACE, "Space"},
    {VK_OEM_2, "Slash"},     {VK_MULTIPLY, "NumpadMultiply"}, {VK_ADD, "NumpadPlus"}, {VK_SUBTRACT, "NumpadMinus"}, {VK_DIVIDE, "NumpadDivide"},
};

std::string Upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string KeyName(UINT vk) {
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Numpad" + std::to_string(vk - VK_NUMPAD0);
    for (const NamedKey& k : kNamedKeys)
        if (k.vk == vk) return k.name;
    return std::format("Key{}", vk);
}

std::string KeyChordText(const KeyChord& c) {
    std::string s;
    if (c.ctrl) s += "Ctrl+";
    if (c.shift) s += "Shift+";
    if (c.alt) s += "Alt+";
    return s + KeyName(c.vk);
}

bool ParseKeyChord(const std::string& text, KeyChord& out) {
    KeyChord c{0, false, false, false};
    std::string rest = text;
    for (;;) {
        const size_t plus = rest.find('+');
        if (plus == std::string::npos) break;
        const std::string mod = Upper(rest.substr(0, plus));
        if (mod == "CTRL" || mod == "CONTROL") c.ctrl = true;
        else if (mod == "SHIFT") c.shift = true;
        else if (mod == "ALT") c.alt = true;
        else return false;
        rest = rest.substr(plus + 1);
    }
    const std::string key = Upper(rest);
    if (key.empty()) return false;
    for (UINT vk = 1; vk < 256 && !c.vk; vk++)
        if (Upper(KeyName(vk)) == key) c.vk = vk;
    if (!c.vk) return false;
    out = c;
    return true;
}

// A bare letter, digit or Space would fire while typing Sim, lot or save names: older saves stored a bare C.
static KeyChord AcceptScreenshotKey(const KeyChord& c) {
    const bool bare = !c.ctrl && !c.shift && !c.alt &&
                      ((c.vk >= 'A' && c.vk <= 'Z') || (c.vk >= '0' && c.vk <= '9') || c.vk == VK_SPACE);
    if (!bare) return c;
    const KeyChord fallback = UiSettings{}.screenshotKey;
    LOG_INFO("[Config] screenshot_key " + KeyChordText(c) + " is a bare typing key; using " + KeyChordText(fallback));
    return fallback;
}

UiSettings GetUi() {
    std::lock_guard<std::mutex> lock(g_uiLock);
    return g_ui;
}

void SetUi(const UiSettings& ui) {
    {
        std::lock_guard<std::mutex> lock(g_uiLock);
        g_ui = ui;
    }
    I18n::SetChoice(ui.language);
    ApexLog::SetVerbose(ui.detailedLog);
    RequestSave();
}

void EnsureMigrated() {
    std::call_once(g_migrateOnce, [] {
        try {
            DoMigrate();
            MoveLightingDefaults();
        } catch (const std::exception& e) {
            SetNote(std::string("migration failed: ") + e.what());
            LOG_ERROR("[Config] Migration failed: " + std::string(e.what()));
        }
    });
}

std::string MigrationNote() {
    std::lock_guard<std::mutex> lock(g_noteLock);
    return g_migrationNote;
}

// damaged: for a reader that only looks again later. Without it, a file that cannot be read is kept by the next save
bool ReadRoot(toml::table& out, bool* damaged) {
    std::lock_guard<std::mutex> lock(g_fileLock);
    std::string error;
    if (ParseFile(ApexPaths::ConfigFile(), out, &error)) {
        // [patches.GShadeLooks] became [patches.Looks]: read once, written only under the new name
        if (toml::table* patches = out["patches"].as_table(); patches && patches->contains("GShadeLooks")) {
            if (!patches->contains("Looks")) patches->insert("Looks", *patches->get("GShadeLooks"));
            patches->erase("GShadeLooks");
        }
        // Body hair fix and Natural Sim lighting moved from [patches.SunShadows] to Night Lights' table (5.0.0): read once
        if (toml::table* patches = out["patches"].as_table())
            if (toml::table* sun = (*patches)["SunShadows"].as_table())
                for (const char* key : {"bodyHair", "naturalSims"}) {
                    const std::optional<bool> v = (*sun)[key].value<bool>();
                    if (!sun->contains(key)) continue;
                    if (!(*patches)["NightTerrainRelight"].as_table()) patches->insert_or_assign("NightTerrainRelight", toml::table{});
                    toml::table* night = (*patches)["NightTerrainRelight"].as_table();
                    if (v && !night->contains(key)) night->insert(key, *v);
                    sun->erase(key);
                }
        return true;
    }
    if (!error.empty()) LOG_ERROR("[Config] ApexRadiance.toml: " + error);
    if (damaged) *damaged = !error.empty();
    else if (ApexUtil::FileExists(ApexPaths::ConfigFile())) g_unread = true;
    out = toml::table{};
    return false;
}

void LoadDeveloperMode() {
    toml::table root;
    ReadRoot(root);
    const auto* ui = root["ui"].as_table();
    kPublicBuild.store(!(kDevToolsBuild && ui && (*ui)["developer_mode"].value_or(false)), std::memory_order_relaxed);
}

// Apex Launcher's colour theme in [ui]: every "theme..." string it wrote, to the menu's tokens (VioletTheme::TakeColours)
static void ReadThemeColours(const toml::table& ui) {
    std::map<std::string, std::string> keys;
    for (const auto& [key, node] : ui)
        if (const auto text = node.value<std::string>(); text && key.str().rfind("theme", 0) == 0) keys.emplace(key.str(), *text);
    VioletTheme::OfferColours(keys);
}

// The launcher changes its theme while the game runs: the file's new time reads the colours again
static std::filesystem::file_time_type g_themeFileTime{};
static std::filesystem::file_time_type ConfigFileTime() {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(ApexPaths::ConfigFile(), ec);
    return ec ? std::filesystem::file_time_type{} : t;
}
static void PumpTheme() {
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    const auto time = ConfigFileTime();
    if (time == g_themeFileTime || time == std::filesystem::file_time_type{}) return;
    toml::table root;
    bool damaged = false;
    const bool read = ReadRoot(root, &damaged);
    if (read || damaged) g_themeFileTime = time; // (a damaged file is read once, not every second)
    if (!read) return;
    if (const toml::table* ui = root["ui"].as_table()) ReadThemeColours(*ui);
}

void LoadSettings() {
    I18n::SetChoice(-1); // Windows' language until [ui] language says otherwise
    toml::table root;
    if (!ReadRoot(root)) {
        if (g_unread) LOG_WARNING("[Config] ApexRadiance.toml could not be read: defaults (the next save keeps it as ApexRadiance.toml.bak)");
        else LOG_INFO("[Config] No ApexRadiance.toml yet: defaults");
        return;
    }
    if (const toml::table* ui = root["ui"].as_table()) {
        UiSettings u;
        KeyChord chord;
        if (ParseKeyChord((*ui)["toggle_key"].value_or(std::string()), chord)) u.toggle = chord;
        u.fontScale = std::clamp(static_cast<float>((*ui)["font_scale"].value_or(1.0)), 0.5f, 3.0f);
        u.recommendS3SS = (*ui)["recommend_s3ss"].value_or(true);
        u.startNote = (*ui)["start_note"].value_or(true);
        u.captureScreenshot = (*ui)["capture_screenshot"].value_or(true);
        u.captureVideo = (*ui)["capture_video"].value_or(false);
        u.captureMaxMb = static_cast<int>(std::clamp<int64_t>((*ui)["capture_max_mb"].value_or(int64_t{2048}), 0, 1000000));
        u.captureMaxFolders = static_cast<int>(std::clamp<int64_t>((*ui)["capture_max_folders"].value_or(int64_t{30}), 0, 100000));
        u.developerMode = (*ui)["developer_mode"].value_or(false);
        kPublicBuild.store(!(kDevToolsBuild && u.developerMode), std::memory_order_relaxed);
        u.welcomeDone = (*ui)["welcome_done"].value_or(false); // retained for compatibility; no longer controls startup UI
        u.keyChosen = (*ui)["key_chosen"].value_or(false);
        u.startProfileDone = (*ui)["start_profile_done"].value_or(true); // only new installations (no [ui] yet) see the welcome page
        const std::string preset = (*ui)["hotkey_preset"].value_or(std::string());
        u.hotkeyPreset = preset == "letters" ? 0 : preset == "numbers" ? 1 : preset == "fkeys" ? 2 : preset == "mine" ? 3 : -1;
        u.minePresetBase = static_cast<int>((*ui)["mine_base"].value_or(int64_t{0}));
        KeyChord own;
        if (ParseKeyChord((*ui)["compare_key"].value_or(std::string()), own)) u.compareKey = own;
        if (ParseKeyChord((*ui)["refresh_key"].value_or(std::string()), own)) u.refreshKey = own;
        if (ParseKeyChord((*ui)["probe_key"].value_or(std::string()), own)) u.probeKey = own;
        if (ParseKeyChord((*ui)["diagnostics_key"].value_or(std::string()), own)) u.diagnosticsKey = own;
        if (ParseKeyChord((*ui)["recorder_key"].value_or(std::string()), own)) u.recorderKey = own;
        if (ParseKeyChord((*ui)["frame_capture_key"].value_or(std::string()), own)) u.frameCaptureKey = own;
        if (ParseKeyChord((*ui)["search_key"].value_or(std::string()), own)) u.searchKey = own;
        if (ParseKeyChord((*ui)["peek_key"].value_or(std::string()), own)) u.peekKey = own;
        if (ParseKeyChord((*ui)["picture_compare_key"].value_or(std::string()), own)) u.pictureCompareKey = own;
        if (ParseKeyChord((*ui)["looks_key"].value_or(std::string()), own)) u.looksKey = own;
        // screenshot_shortcut_enabled is no longer shown in the menu; a saved false would hide the shortcut for good
        if (ParseKeyChord((*ui)["screenshot_key"].value_or(std::string()), own)) u.screenshotKey = AcceptScreenshotKey(own);
        u.screenshotHideGameUi = (*ui)["screenshot_hide_game_ui"].value_or(true);
        u.screenshotFolder = ScreenshotFolderMode((*ui)["screenshot_folder"].value_or(std::string("game")));
        u.screenshotCustomFolder = (*ui)["screenshot_custom_folder"].value_or(std::string());
        u.sidebarCollapsed = (*ui)["sidebar_collapsed"].value_or(false);
        u.changelogSeen = (*ui)["changelog_seen"].value_or(std::string());
        u.newRowsSeen = (*ui)["new_rows_seen"].value_or(std::string());
        u.testBuildSeen = (*ui)["test_build_seen"].value_or(std::string());
        u.roomToSaveAsked = (*ui)["room_to_save_asked"].value_or(false);
        u.s3ppSpinAsked = (*ui)["s3pp_spin_asked"].value_or(false);
        u.s3ssTexturesAsked = (*ui)["s3ss_textures_asked"].value_or(false);
        u.restartHost = (*ui)["restart_host"].value_or(false);
        u.detailedLog = (*ui)["detailed_log"].value_or(true);
        ApexLog::SetVerbose(u.detailedLog);
        ReadThemeColours(*ui);
        const std::string lang = (*ui)["language"].value_or(std::string("auto"));
        u.language = I18n::FromCode(lang); // "auto" or an unknown code = -1 (Windows' language)
        if (const toml::table* shortcuts = (*ui)["profile_shortcuts"].as_table()) {
            for (const auto& [preset, node] : *shortcuts) {
                const toml::array* keys = node.as_array();
                if (!keys || preset.str().empty()) continue;
                ProfileShortcut shortcut{std::string(preset.str()), {}};
                bool valid = true;
                for (const auto& key : *keys) {
                    const auto vk = key.value<int64_t>();
                    if (!vk || *vk < 7 || *vk > 255) { valid = false; break; }
                    shortcut.keys.Add(static_cast<unsigned>(*vk));
                }
                if (valid && shortcut.keys.TypingOnly()) {
                    LOG_INFO("[Config] profile shortcut for " + shortcut.preset + " needs Ctrl or Alt; ignored");
                    continue;
                }
                if (valid && shortcut.keys.HasMainKey()) u.profileShortcuts.push_back(std::move(shortcut));
            }
        }
        I18n::SetChoice(u.language);
        std::lock_guard<std::mutex> lock(g_uiLock);
        g_ui = u;
    }
    { std::lock_guard<std::mutex> lock(g_uiLock);
        g_ui.oopPlugins.clear(); // [oop] plugins: read only; a save keeps the table as it is (ReadRoot)
        if (const toml::array* plugins = root["oop"]["plugins"].as_array())
            for (const auto& name : *plugins) g_ui.oopPlugins.push_back(name.value_or(std::string()));
        if (const auto* d = root["developer"].as_table()) g_importedDeveloper = *d;
    }
    if (const toml::table* qol = root["qol"].as_table()) {
        Picture::Get().LoadFromToml(*qol);
        toml::table profilerPreferences = *qol;
        if (auto* p = profilerPreferences["frame_profiler"].as_table()) p->insert_or_assign("enabled", false);
        FrameProfiler::LoadFromToml(profilerPreferences); // always start measurements manually
    }
    ApexCapture::LoadFromToml(root); // [capture]: screenshots and videos
    LOG_INFO("[Config] Settings loaded from ApexRadiance.toml");
}

void ApplyDeveloperPreferences(const toml::table& d) {
    if (kPublicBuild) return;
    if (const auto* controls = d["controls"].as_table()) DeveloperSettings::Apply(*controls);
    if (const auto* patches = d["patches"].as_table()) {
        for (const auto& p : PatchManager::Get().GetPatches()) {
            if (p->GetName() == "FrameCapture") continue;
            if (const auto* t = (*patches)[p->GetName()].as_table()) {
                toml::table preferences = *t; preferences.erase("enabled");
                p->ApplyTableLive(preferences);
            }
        }
    }
}

void LoadFeatures() {
    toml::table root;
    ReadRoot(root);
    PatchManager::Get().LoadFromToml(root);
    if (OverviewRestore::Has(OverviewRestore::Scope::Apex)) {
        // Apex turned off: a feature new since then (on by default, not saved) waits for Turn Apex on with the rest
        std::vector<std::string> held;
        PatchManager::Get().EnableDefaults(&held);
        if (!held.empty()) {
            std::vector<std::string> names = OverviewRestore::Names(OverviewRestore::Scope::Apex);
            names.insert(names.end(), held.begin(), held.end());
            OverviewRestore::Remember(OverviewRestore::Scope::Apex, std::move(names));
        }
    } else {
        PatchManager::Get().EnableDefaults();
    }
    if (const auto* d = root["developer"].as_table()) ApplyDeveloperPreferences(*d);
    PatchManager::Get().SetUnsavedChanges(false);
}

std::recursive_mutex& SettingsLock() {
    static std::recursive_mutex lock;
    return lock;
}

bool Save(std::string* error) {
    try {
        toml::table root;
        ReadRoot(root); // keeps what this build does not write (tables of features it does not have)
        std::unique_lock<std::recursive_mutex> settings(SettingsLock()); // (held only while the features are read, not for the file)
        toml::table meta;
        if (const toml::table* old = root["meta"].as_table()) meta = *old;
        meta.insert_or_assign("version", kConfigVersion);
        meta.insert_or_assign("written_by", APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
        root.insert_or_assign("meta", std::move(meta));

        const UiSettings u = GetUi();
        toml::table ui;
        ui.insert("toggle_key", KeyChordText(u.toggle));
        ui.insert("font_scale", static_cast<double>(u.fontScale));
        ui.insert("recommend_s3ss", u.recommendS3SS);
        ui.insert("start_note", u.startNote);
        ui.insert("capture_screenshot", u.captureScreenshot);
        if (u.captureVideo) ui.insert("capture_video", true);
        ui.insert("capture_max_mb", static_cast<int64_t>(u.captureMaxMb));
        ui.insert("capture_max_folders", static_cast<int64_t>(u.captureMaxFolders));
        ui.insert("developer_mode", u.developerMode);
        ui.insert("welcome_done", u.welcomeDone);
        ui.insert("key_chosen", u.keyChosen);
        ui.insert("start_profile_done", u.startProfileDone);
        static constexpr const char* kPresetKeys[] = {"letters", "numbers", "fkeys", "mine"};
        if (u.hotkeyPreset >= 0 && u.hotkeyPreset < 4) ui.insert("hotkey_preset", kPresetKeys[u.hotkeyPreset]);
        if (u.hotkeyPreset == 3) ui.insert("mine_base", static_cast<int64_t>(u.minePresetBase));
        if (u.compareKey.vk) ui.insert("compare_key", KeyChordText(u.compareKey));
        if (u.refreshKey.vk) ui.insert("refresh_key", KeyChordText(u.refreshKey));
        if (u.probeKey.vk) ui.insert("probe_key", KeyChordText(u.probeKey));
        if (u.diagnosticsKey.vk) ui.insert("diagnostics_key", KeyChordText(u.diagnosticsKey));
        if (u.recorderKey.vk) ui.insert("recorder_key", KeyChordText(u.recorderKey));
        if (u.frameCaptureKey.vk) ui.insert("frame_capture_key", KeyChordText(u.frameCaptureKey));
        ui.insert("search_key", KeyChordText(u.searchKey));
        ui.insert("peek_key", KeyChordText(u.peekKey));
        ui.insert("picture_compare_key", KeyChordText(u.pictureCompareKey));
        ui.insert("looks_key", KeyChordText(u.looksKey));
        ui.insert("screenshot_shortcut_enabled", u.screenshotShortcutEnabled);
        ui.insert("screenshot_key", KeyChordText(u.screenshotKey));
        ui.insert("screenshot_hide_game_ui", u.screenshotHideGameUi);
        ui.insert("screenshot_folder", std::string(ScreenshotFolderName(u.screenshotFolder)));
        ui.insert("screenshot_custom_folder", u.screenshotCustomFolder);
        ui.insert("sidebar_collapsed", u.sidebarCollapsed);
        if (!u.changelogSeen.empty()) ui.insert("changelog_seen", u.changelogSeen);
        if (!u.newRowsSeen.empty()) ui.insert("new_rows_seen", u.newRowsSeen);
        if (!u.testBuildSeen.empty()) ui.insert("test_build_seen", u.testBuildSeen);
        if (u.roomToSaveAsked) ui.insert("room_to_save_asked", true);
        if (u.s3ppSpinAsked) ui.insert("s3pp_spin_asked", true);
        if (u.s3ssTexturesAsked) ui.insert("s3ss_textures_asked", true);
        ui.insert("restart_host", u.restartHost);
        if (!u.detailedLog) ui.insert("detailed_log", false); // (saved when it is not the default)
        ui.insert("language", u.language >= 0 && u.language < static_cast<int>(I18n::Lang::Count) ? I18n::Code(static_cast<I18n::Lang>(u.language)) : "auto");
        toml::table profileShortcuts;
        for (const ProfileShortcut& shortcut : u.profileShortcuts) {
            if (shortcut.keys.Empty()) continue;
            toml::array keys;
            for (unsigned k = 7; k < 256; ++k) if (shortcut.keys.Has(k)) keys.push_back(static_cast<int64_t>(k));
            profileShortcuts.insert_or_assign(shortcut.preset, std::move(keys));
        }
        if (!profileShortcuts.empty()) ui.insert("profile_shortcuts", std::move(profileShortcuts));
        if (const toml::table* old = root["ui"].as_table())
            for (const auto& [key, node] : *old)
                if (const auto text = node.value<std::string>(); text && key.str().rfind("theme", 0) == 0) ui.insert_or_assign(key.str(), *text); // (Apex Launcher's colour theme)
        root.insert_or_assign("ui", std::move(ui));


        toml::table qol;
        if (const toml::table* old = root["qol"].as_table()) qol = *old; // e.g. [qol.frame_profiler] in a public build
        Picture::Get().SaveToToml(qol);
        if (g_comparePictureOff)
            if (toml::table* pic = qol["picture"].as_table()) pic->insert_or_assign("enabled", true);
        if (!kPublicBuild) {
            qol.erase("frame_profiler"); // FrameProfiler::SaveToToml inserts (it does not replace)
            FrameProfiler::SaveToToml(qol);
        }
        root.insert_or_assign("qol", std::move(qol));

        {
            toml::table imported;
            { std::lock_guard<std::mutex> lock(g_uiLock); imported = g_importedDeveloper; }
            if (!imported.empty()) {
                root.insert_or_assign("developer", imported);
                if (auto* p = imported["frame_profiler"].as_table()) {
                    auto* q = root["qol"].as_table();
                    if (q) { q->insert_or_assign("frame_profiler", *p); (*q)["frame_profiler"].as_table()->insert_or_assign("enabled", false); }
                }
            }
            if (!kPublicBuild && u.developerMode) {
                toml::table d; d.insert("controls", DeveloperSettings::Capture());
                root.insert_or_assign("developer", std::move(d));
            }
        }
        PatchManager::Get().SaveToToml(root);
        Screen::SaveToToml(root); // [screen]: System > Display
        ApexCapture::ToToml(ApexCapture::Get(), root); // [capture]: screenshots and videos
        OverviewRestore::SaveToToml(root); // [overview_restore]: what the Overview's page switches turned off
        if (toml::table* saved = root["patches"].as_table()) // compared features: saved as on (review H2)
            for (const std::string& n : g_compareOff)
                if (toml::table* pt = (*saved)[n].as_table()) pt->insert_or_assign("enabled", true);
        settings.unlock();

        std::string err;
        bool ok;
        {
            std::lock_guard<std::mutex> lock(g_fileLock);
            const std::wstring file = ApexPaths::ConfigFile();
            // (written, not copied: a copy of a read-only file is read-only too, and would stand in the way of the next one)
            if (std::string raw; g_unread && (!ApexUtil::FileExists(file) || (ApexUtil::ReadFileBytes(file, raw) && ApexUtil::WriteFileAtomic(file + L".bak", raw)))) g_unread = false;
            if (g_unread) ok = false, err = "the file that could not be read is not kept as ApexRadiance.toml.bak yet";
            else ok = ApexPaths::EnsureApexDirectory() && ApexUtil::WriteFileAtomic(file, Serialize(root), &err);
        }
        if (!ok) {
            LOG_ERROR("[Config] Save failed: " + err);
            if (error) *error = err;
            return false;
        }
        PatchManager::Get().SetUnsavedChanges(false);
        g_saveRequested = false;
        LOG_DEBUG("[Config] ApexRadiance.toml saved");
        return true;
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("[Config] Save failed: ") + e.what());
        if (error) *error = e.what();
        return false;
    }
}

void RequestSave() {
    g_saveRequestedAt.store(std::chrono::steady_clock::now());
    g_saveRequested = true;
}

void PumpAutosave() {
    PumpTheme();
    const auto now = std::chrono::steady_clock::now();
    const bool requested = g_saveRequested.load() && now - g_saveRequestedAt.load() >= kSaveDelay;
    const bool featureChange = PatchManager::Get().HasUnsavedChanges() && now - PatchManager::Get().LastChange() >= kSaveDelay;
    static std::chrono::steady_clock::time_point retryAt{}; // a save that failed is not tried again at every tick
    if ((requested || featureChange) && now >= retryAt && !Save()) retryAt = now + std::chrono::seconds(10);
}

bool SavePending() { return g_saveRequested.load() || PatchManager::Get().HasUnsavedChanges(); }

// ---- feature state (looks, profiles, undo) ----

namespace {

// The features a profile carries (their looks and options); developer tools stay out of profiles
// The lamp lighting mode's key, in Night Lights' table, carried by the Performance part (KeepProfileParts)
constexpr const char* kLampModeFeature = "NightTerrainRelight";
constexpr const char* kLampModeKey = "lampLightingMode";
// The profile part a feature belongs to (0 = not part of profiles)
unsigned FeaturePart(const std::string& name) {
    if (name == "NightTerrainRelight" || name == "SplitLevelGroundLight" || name == "SunRays" ||
        name == LivingWorld::kPlantsName || name == LivingWorld::kStormsName) return kPartNightLights;
    if (name == "SkyLight") return kPartSkyLight; // Sky & Light's switch, style and edits (its table: older presets need no migration)
    if (name == "SunShadows") return kPartShadows; // World > Shadows (its table: older presets leave Shadows as they are)
    if (name == "AmbientOcclusion") return kPartAmbientOcclusion;
    if (name == "SceneDither") return kPartColor; // the Color page's Banding Fix
    if (name == "Looks") return kPartShaders; // Image > Shaders (KeepProfileParts: older presets' Color part too)
    if (name == "DepthBlur") return kPartDepthBlur;
    if (name == "EdgeSmoothing") return kPartEdgeSmoothing;
    for (const char* p : {Performance::kResourceCacheName, Performance::kLookupMissesName, Performance::kFileListName, Performance::kLotLightingName,
                          Performance::kWallShadingName, Performance::kFastTextureName, Performance::kFastCacheName, Performance::kSceneBudgetName,
                          Performance::kObjectIndexName, Performance::kRoomLightQueueName, Performance::kFastCasName, Performance::kFastMemoryName,
                          Performance::kMemoryGuardName, Performance::kWindowRepaintName, Performance::kUnseenDrawsName, Performance::kScriptMathName})
        if (name == p) return kPartPerformance;
    return 0;
}

bool IsProfileFeature(const std::string& name) { return FeaturePart(name) != 0; }

} // namespace

void SetCompareOverride(const std::vector<std::string>& patches, bool picture) {
    g_compareOff = patches;
    g_comparePictureOff = picture;
}

float LastShoreReflection() { return OverviewRestore::Shore(); }
void KeepShoreReflection(float strength) { if (strength > 0.0f) OverviewRestore::KeepShore(strength); }

void CaptureFeatureState(toml::table& out, bool profileFeaturesOnly) {
    out = toml::table{};
    toml::table patches;
    for (const auto& p : PatchManager::Get().GetPatches()) {
        if (profileFeaturesOnly && !IsProfileFeature(p->GetName())) continue;
        toml::table t;
        p->SaveToToml(t);
        if (std::find(g_compareOff.begin(), g_compareOff.end(), p->GetName()) != g_compareOff.end()) t.insert_or_assign("enabled", true);
        patches.insert_or_assign(p->GetName(), std::move(t));
    }
    out.insert_or_assign("patches", std::move(patches));
    toml::table qol;
    Picture::Get().SaveToToml(qol);
    if (g_comparePictureOff)
        if (toml::table* pic = qol["picture"].as_table()) pic->insert_or_assign("enabled", true);
    out.insert_or_assign("qol", std::move(qol));
    if (!profileFeaturesOnly) ApexCapture::ToToml(ApexCapture::Get(), out); // [capture]: undo and Reset all, never profiles
    if (!profileFeaturesOnly || !kPublicBuild || GetUi().developerMode) {
        toml::table d;
        if (kPublicBuild) {
            std::lock_guard<std::mutex> lock(g_uiLock);
            d = g_importedDeveloper;
        }
        d.insert_or_assign("enabled", GetUi().developerMode);
        if (!kPublicBuild) {
        d.insert_or_assign("controls", DeveloperSettings::Capture());
        toml::table diagnosticPatches;
        for (const auto& p : PatchManager::Get().GetPatches()) {
            if (p->GetName() == "FrameCapture") continue;
            toml::table preferences; p->SaveToToml(preferences); preferences.erase("enabled");
            diagnosticPatches.insert(p->GetName(), std::move(preferences));
        }
        d.insert("patches", std::move(diagnosticPatches));
        toml::table profiler; FrameProfiler::SaveToToml(profiler);
        if (auto* p = profiler["frame_profiler"].as_table()) {
            p->insert_or_assign("enabled", false); // importing never starts a measurement
            d.insert("frame_profiler", *p);
        }
        }
        out.insert_or_assign("developer", std::move(d));
    }
}

void DefaultFeatureState(toml::table& out) {
    out = toml::table{};
    toml::table patches;
    for (const auto& p : PatchManager::Get().GetPatches()) {
        toml::table t;
        p->DefaultsToToml(t);
        t.insert_or_assign("enabled", p->IsEnabledByDefault());
        patches.insert_or_assign(p->GetName(), std::move(t));
    }
    out.insert_or_assign("patches", std::move(patches));
    toml::table qol;
    Picture::ParamsToToml(PictureParams{}, qol);
    out.insert_or_assign("qol", std::move(qol));
    ApexCapture::ToToml(ApexCapture::Settings{}, out);
}

void ApplyFeatureState(const toml::table& state) {
    if (const auto* d = state["developer"].as_table()) {
        UiSettings u = GetUi();
        const bool wanted = (*d)["enabled"].value_or(true);
        // Activation must already have been confirmed by the UI. Undo/deactivation remains allowed.
        if (!wanted || u.developerMode) {
            u.developerMode = wanted;
            SetUi(u);
            if (!kPublicBuild && wanted) {
                ApplyDeveloperPreferences(*d);
                if (const auto* p = (*d)["frame_profiler"].as_table()) {
                    toml::table q; q.insert("frame_profiler", *p);
                    q["frame_profiler"].as_table()->insert_or_assign("enabled", false);
                    FrameProfiler::LoadFromToml(q);
                }
            }
            { std::lock_guard<std::mutex> lock(g_uiLock);
                g_importedDeveloper = *d;
                if (!kPublicBuild) g_importedDeveloper.erase("patches");
            }
            RequestSave();
        }
    }
    if (const toml::table* sc = state["shortcuts"].as_table()) { // a profile's shortcuts (only when that part was picked)
        UiSettings u = GetUi();
        KeyChord k;
        if (ParseKeyChord((*sc)["menu_key"].value_or(std::string()), k)) u.toggle = k;
        const std::string preset = (*sc)["preset"].value_or(std::string());
        u.hotkeyPreset = preset == "letters" ? 0 : preset == "numbers" ? 1 : preset == "fkeys" ? 2 : preset == "mine" ? 3 : -1;
        u.minePresetBase = static_cast<int>((*sc)["mine_base"].value_or(static_cast<int64_t>(u.minePresetBase)));
        u.compareKey = ParseKeyChord((*sc)["compare_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        u.refreshKey = ParseKeyChord((*sc)["refresh_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        u.probeKey = ParseKeyChord((*sc)["probe_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        u.diagnosticsKey = ParseKeyChord((*sc)["diagnostics_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        u.recorderKey = ParseKeyChord((*sc)["recorder_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        u.frameCaptureKey = ParseKeyChord((*sc)["frame_capture_key"].value_or(std::string()), k) ? k : KeyChord{0, true, true, false};
        if (ParseKeyChord((*sc)["search_key"].value_or(std::string()), k)) u.searchKey = k;
        if (ParseKeyChord((*sc)["peek_key"].value_or(std::string()), k)) u.peekKey = k;
        if (ParseKeyChord((*sc)["picture_compare_key"].value_or(std::string()), k)) u.pictureCompareKey = k;
        if (ParseKeyChord((*sc)["looks_key"].value_or(std::string()), k)) u.looksKey = k;
        if (ParseKeyChord((*sc)["screenshot_key"].value_or(std::string()), k)) u.screenshotKey = AcceptScreenshotKey(k);
        u.screenshotHideGameUi = (*sc)["screenshot_hide_game_ui"].value_or(u.screenshotHideGameUi);
        // (a profile carries the choice, never a folder path: another PC's path would create folders here)
        if (auto f = (*sc)["screenshot_folder"].value<std::string>()) u.screenshotFolder = ScreenshotFolderMode(*f);
        if (u.screenshotFolder == 2 && u.screenshotCustomFolder.empty()) u.screenshotFolder = 0;
        u.keyChosen = true;
        SetUi(u);
        LOG_INFO("[Config] Shortcuts taken from the profile: menu key " + KeyChordText(u.toggle));
    }
    bool any = false;
    if (const toml::table* patches = state["patches"].as_table()) {
        for (const auto& p : PatchManager::Get().GetPatches()) {
            const toml::table* t = (*patches)[p->GetName()].as_table();
            if (!t) continue;
            // Only the keys the table has are compared (and applied)
            toml::table current, currentKeys;
            p->SaveToToml(current);
            for (auto&& [key, value] : *t)
                if (const toml::node* c = current.get(key.str())) currentKeys.insert_or_assign(std::string(key.str()), *c);
            if (currentKeys == *t) continue;
            try {
                p->ApplyTableLive(*t);
            } catch (const std::exception& e) {
                LOG_ERROR(std::format("[Config] Applying {} failed: {}", p->GetName(), e.what()));
            }
            any = true;
        }
    }
    if (const toml::table* qol = state["qol"].as_table()) {
        PictureParams target;
        if (Picture::ParamsFromToml(*qol, target)) {
            const PictureParams current = Picture::Get().GetParams();
            toml::table a, b;
            Picture::ParamsToToml(current, a);
            Picture::ParamsToToml(target, b);
            if (a != b) {
                target.compare = current.compare;
                Picture::Get().SetParams(target, true);
                any = true;
            }
        }
    }
    if (const toml::table* capture = state["capture"].as_table()) { // screenshots and videos (undo, Reset all, presets)
        toml::table current, wanted;
        ApexCapture::ToToml(ApexCapture::Get(), current);
        // keys the table leaves out (a preset carries no folder path or counter) keep their current values
        toml::table merged = current;
        toml::table& into = *merged["capture"].as_table();
        for (auto&& [key, value] : *capture) {
            if (const toml::table* sub = value.as_table(); sub && into[key.str()].as_table())
                for (auto&& [k, v] : *sub) into[key.str()].as_table()->insert_or_assign(k, v);
            else into.insert_or_assign(key, value);
        }
        const ApexCapture::Settings target = ApexCapture::FromToml(merged);
        ApexCapture::ToToml(target, wanted);
        if (current != wanted) ApexCapture::Set(target);
    }
    if (any) {
        PatchManager::Get().SetUnsavedChanges(true);
        RequestSave();
    }
}

// ---- profiles ----

const char* ProfilePartName(int index) {
    static const char* const kNames[kProfilePartCount] = {"Lighting", "Color", "Depth Blur", "Edge Smoothing", "", "Performance", "Shortcuts", "Ambient Occlusion", "Developer", "Capture", "Shaders", "Atmosphere", "Shadows"};
    return index >= 0 && index < kProfilePartCount ? kNames[index] : "";
}

unsigned ProfilePartsOf(const toml::table& state) {
    unsigned parts = 0;
    if (const toml::table* patches = state["patches"].as_table())
        for (auto&& [key, value] : *patches) {
            const std::string name(key.str());
            const toml::table* t = value.as_table();
            // Night Lights' table holding only the lamp lighting mode belongs to the Performance part (KeepProfileParts)
            const bool lampMode = name == kLampModeFeature && t && t->contains(kLampModeKey);
            if (lampMode) parts |= kPartPerformance;
            if (!(lampMode && t->size() == 1)) parts |= FeaturePart(name);
        }
    if (const toml::table* qol = state["qol"].as_table(); qol && !qol->empty()) parts |= kPartColor;
    if (state["shortcuts"].as_table()) parts |= kPartShortcuts;
    if (state["developer"].as_table()) parts |= kPartDeveloper;
    if (state["capture"].as_table()) parts |= kPartCapture;
    return parts;
}

void KeepProfileParts(toml::table& state, unsigned parts) {
    if (toml::table* patches = state["patches"].as_table()) {
        // The lamp lighting mode (Instant / Classic) is set on Lighting > Overview and saved in Night Lights' table, but it
        // is a performance choice: it goes with the Performance part (the Performance preset sets Classic). A Performance-only preset keeps that one key of the table; a Lighting-only
        // preset leaves the mode as it is.
        if (toml::table* ntr = (*patches)[kLampModeFeature].as_table()) {
            if (!(parts & kPartPerformance)) ntr->erase(kLampModeKey);
            else if (!(parts & kPartNightLights)) {
                toml::table only;
                if (const toml::node* mode = ntr->get(kLampModeKey)) only.insert(kLampModeKey, *mode);
                ntr->clear();
                for (auto&& [k, v] : only) ntr->insert(k, v);
            }
        }
        std::vector<std::string> drop;
        for (auto&& [key, value] : *patches)
            if (!(FeaturePart(std::string(key.str())) & parts)) {
                const toml::table* vt = value.as_table();
                // the look of a 3.3.0 development preset (no "packs" key: its Color part carried it) goes with Color too
                if (key.str() == Looks::kPatchName && vt && !vt->contains("packs") && (parts & kPartColor)) continue;
                if (!(key.str() == kLampModeFeature && (parts & kPartPerformance) && vt && !vt->empty())) drop.emplace_back(key.str());
            }
        for (const std::string& k : drop) patches->erase(k);
        // the style files waiting for their undo toast are this install's, never a preset's (applying one keeps them waiting)
        if (toml::table* sky = (*patches)["SkyLight"].as_table()) sky->erase("deleting");
        // (and the looks waiting for theirs, with the stars of the Look list)
        if (toml::table* looks = (*patches)[Looks::kPatchName].as_table()) looks->erase("deleting"), looks->erase("favorites");
    }
    if (!(parts & kPartColor)) state.erase("qol");
    state.erase("display"); // obsolete controller table is never applied/exported
    if (!(parts & kPartShortcuts)) state.erase("shortcuts");
    if (!(parts & kPartDeveloper)) state.erase("developer");
    if (!(parts & kPartCapture)) state.erase("capture");
}

namespace {

std::wstring ProfilesDirectory() { return ApexPaths::ApexDirectory() + L"Profiles\\"; }

std::wstring ProfileFile(const std::string& name) { return ProfilesDirectory() + ApexUtil::ToWide(name) + L".toml"; }

bool IsReservedName(const std::string& name) {
    static const char* const kReserved[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const std::string upper = Upper(name);
    for (const char* r : kReserved)
        if (upper == r) return true;
    return false;
}

} // namespace

std::string CutProfileName(const std::string& name, size_t bytes) {
    if (name.size() <= bytes) return name;
    while (bytes && (static_cast<unsigned char>(name[bytes]) & 0xC0) == 0x80) --bytes; // (not inside a letter)
    return name.substr(0, bytes);
}

bool SameProfileName(const std::string& a, const std::string& b) {
    const std::wstring x = ApexUtil::ToWide(a), y = ApexUtil::ToWide(b);
    return CompareStringOrdinal(x.c_str(), -1, y.c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::string SanitizeProfileName(const std::string& raw) {
    std::string out;
    for (const char c : raw) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' ||
                        static_cast<unsigned char>(c) >= 0x80; // (UTF-8: a letter of another script)
        if (!ok) continue;
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue; // no leading or double spaces
        out.push_back(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out = CutProfileName(out, static_cast<size_t>(kProfileNameMax));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (IsReservedName(out)) return {};
    return out;
}

std::vector<std::string> ListProfiles() {
    std::vector<std::string> names;
    WIN32_FIND_DATAW fd{};
    const HANDLE h = FindFirstFileW((ProfilesDirectory() + L"*.toml").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return names;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring file = fd.cFileName;
        if (file.size() <= 5) continue;
        const std::string name = ApexUtil::ToUtf8(file.substr(0, file.size() - 5));
        if (SanitizeProfileName(name) == name) names.push_back(name); // only names the menu can load back
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return Upper(a) < Upper(b); });
    return names;
}

bool ProfileExists(const std::string& name) {
    const std::string clean = SanitizeProfileName(name);
    return !clean.empty() && ApexUtil::FileExists(ProfileFile(clean));
}

void CaptureProfileState(toml::table& root) {
        CaptureFeatureState(root, true);
        // While Apex is off, the player's setup is what Turn off Apex keeps
        for (const std::string& name : OverviewRestore::Names(OverviewRestore::Scope::Apex)) {
            if (name == "#shore") {
                if (toml::table* t = root["patches"]["NightTerrainRelight"].as_table(); t && (*t)["reflexoNoLago"].value_or(1.0) <= 0.0) t->insert_or_assign("reflexoNoLago", LastShoreReflection());
            } else if (toml::table* t = (name == "#picture" ? root["qol"]["picture"] : root["patches"][name]).as_table()) t->insert_or_assign("enabled", true);
        }
        { // the shortcuts (the menu's [ui] keys), removed below unless picked
            const UiSettings u = GetUi();
            toml::table sc;
            sc.insert("menu_key", KeyChordText(u.toggle));
            static constexpr const char* kPresetKeys[] = {"letters", "numbers", "fkeys", "mine"};
            if (u.hotkeyPreset >= 0 && u.hotkeyPreset < 4) sc.insert("preset", kPresetKeys[u.hotkeyPreset]);
            if (u.hotkeyPreset == 3) sc.insert("mine_base", static_cast<int64_t>(u.minePresetBase));
            // The optional keys are always written, "" when unset: a preset that clears one then compares and applies like one that sets it
            const auto optional = [&](const char* key, const KeyChord& c) { sc.insert(key, c.vk ? KeyChordText(c) : std::string()); };
            optional("compare_key", u.compareKey);
            optional("refresh_key", u.refreshKey);
            optional("probe_key", u.probeKey);
            optional("diagnostics_key", u.diagnosticsKey);
            optional("recorder_key", u.recorderKey);
            optional("frame_capture_key", u.frameCaptureKey);
            sc.insert("search_key", KeyChordText(u.searchKey));
            sc.insert("peek_key", KeyChordText(u.peekKey));
            sc.insert("picture_compare_key", KeyChordText(u.pictureCompareKey));
            sc.insert("looks_key", KeyChordText(u.looksKey));
            sc.insert("screenshot_shortcut_enabled", u.screenshotShortcutEnabled);
            sc.insert("screenshot_key", KeyChordText(u.screenshotKey));
            sc.insert("screenshot_hide_game_ui", u.screenshotHideGameUi);
            sc.insert("screenshot_folder", std::string(ScreenshotFolderName(u.screenshotFolder)));
            root.insert_or_assign("shortcuts", std::move(sc));
        }
        // the packs the look needs, by name, so an import can offer them (its presence marks the Shaders part's table)
        if (toml::table* looks = root["patches"][Looks::kPatchName].as_table()) {
            toml::array packs;
            for (const std::string& name : Looks::NeededPacks()) packs.push_back(name);
            looks->insert_or_assign("packs", std::move(packs));
        }
        { // the capture options (Image > Capture), removed below unless picked; never a folder path or the file counter
            ApexCapture::ToToml(ApexCapture::Get(), root);
            if (toml::table* capture = root["capture"].as_table()) {
                capture->erase("counter");
                if (auto snd = (*capture)["sound"].value<std::string>(); snd && *snd != "off" && *snd != "camera") capture->erase("sound"); // a file path: the player's own
                if (toml::table* video = (*capture)["video"].as_table()) video->erase("custom_folder");
            }
        }
}

bool SaveProfile(const std::string& name, unsigned parts, std::string* error, const std::string& icon) {
    const std::string clean = SanitizeProfileName(name);
    if (clean.empty() || clean != name) {
        if (error) *error = "invalid name";
        return false;
    }
    try {
        toml::table root;
        CaptureProfileState(root);
        KeepProfileParts(root, parts);
        toml::table meta;
        meta.insert("written_by", APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
        meta.insert("profile", clean);
        meta.insert("icon", icon);
        root.insert_or_assign("meta", std::move(meta));
        if (!ApexPaths::EnsureApexDirectory()) {
            if (error) *error = "the settings folder could not be created";
            return false;
        }
        const std::wstring dir = ProfilesDirectory();
        if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            if (error) *error = "the Profiles folder could not be created";
            return false;
        }
        std::string err;
        if (!ApexUtil::WriteFileAtomic(ProfileFile(clean), Serialize(root), &err)) {
            LOG_ERROR("[Config] Profile " + clean + " could not be saved: " + err);
            if (error) *error = err.empty() ? "the file could not be written" : err;
            return false;
        }
        LOG_INFO("[Config] Profile saved: " + clean);
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool ReadProfile(const std::string& name, toml::table& out, std::string* error) {
    const std::string clean = SanitizeProfileName(name);
    if (clean.empty()) {
        if (error) *error = "invalid name";
        return false;
    }
    std::string parseError;
    if (!ParseFile(ProfileFile(clean), out, &parseError)) {
        if (error) *error = parseError.empty() ? "the file could not be read" : parseError;
        LOG_ERROR("[Config] Profile " + clean + " could not be read" + (parseError.empty() ? std::string() : ": " + parseError));
        return false;
    }
    return true;
}

bool UpdateProfile(const std::string& name, unsigned parts, const std::string& icon, std::string* error) {
    if (name.empty() || SanitizeProfileName(name) != name) {
        if (error) *error = "invalid name";
        return false;
    }
    try {
        toml::table state, now;
        if (!ReadProfile(name, state, error)) return false;
        CaptureProfileState(now);
        parts &= ProfilePartsOf(now); // (a part this build does not capture, such as Developer, keeps its stored values)
        KeepProfileParts(now, parts);
        KeepProfileParts(state, ~parts);
        for (auto&& [key, value] : now) {
            toml::table* stored = state[key.str()].as_table();
            if (key.str() != "patches" || !stored || !value.is_table()) {
                state.insert_or_assign(key.str(), value);
                continue;
            }
            for (auto&& [feature, table] : *value.as_table()) {
                // Night Lights' table can hold two parts (the lamp lighting mode is Performance's): key by key
                toml::table* both = feature.str() == kLampModeFeature ? (*stored)[feature.str()].as_table() : nullptr;
                if (!both || !table.is_table()) stored->insert_or_assign(feature.str(), table);
                else for (auto&& [k, v] : *table.as_table()) both->insert_or_assign(k.str(), v);
            }
        }
        if (!state["meta"].as_table()) state.insert_or_assign("meta", toml::table{});
        toml::table& meta = *state["meta"].as_table();
        meta.insert_or_assign("written_by", APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
        meta.insert_or_assign("profile", name);
        meta.insert_or_assign("icon", icon);
        std::string err;
        if (!ApexUtil::WriteFileAtomic(ProfileFile(name), Serialize(state), &err)) {
            LOG_ERROR("[Config] Profile " + name + " could not be updated: " + err);
            if (error) *error = err.empty() ? "the file could not be written" : err;
            return false;
        }
        LOG_INFO("[Config] Profile updated: " + name);
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

namespace {
std::string LutName(const toml::table& state) {
    return state["qol"]["picture"]["filters"]["lut_file"].value_or(std::string());
}
bool ValidLutName(const std::string& name) {
    if(!ProfilePackage::SafeName(name) || name.find('/')!=name.npos || name.find_first_of("<>\"|?*")!=name.npos || name.back()=='.' || name.back()==' ') return false;
    const size_t dot=name.rfind('.'); if(dot==name.npos || !dot || IsReservedName(name.substr(0,name.find('.')))) return false;
    for(unsigned char c:name) if(c<32) return false;
    std::string ext=name.substr(dot);
    std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
    return ext==".cube" || ext==".png";
}
// The look of a profile's Looks table ("looks:<file>", "gshade:<file>" or "")
std::string LookRef(const toml::table& state) {
    return state["patches"][Looks::kPatchName]["preset"].value_or(std::string());
}
void SetLookRef(toml::table& state, const std::string& ref) {
    if(auto* t=state["patches"][Looks::kPatchName].as_table()) t->insert_or_assign("preset",ref);
}
// The Sky & Light part's style file ("file:<name>" -> "<name>"; "" for a built-in or no part)
std::string SkyStyleFile(const toml::table& state) {
    const std::string style=state["patches"]["SkyLight"]["style"].value_or(std::string());
    return (ProfilePartsOf(state)&kPartSkyLight) && style.starts_with("file:") ? style.substr(5) : std::string();
}
void SetSkyStyle(toml::table& state, const std::string& fileName) {
    if(auto* t=state["patches"]["SkyLight"].as_table()) t->insert_or_assign("style","file:"+fileName);
}
std::string ReadBounded(const std::wstring& path, size_t maximum) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || info.nFileSizeHigh || info.nFileSizeLow>maximum)
        throw std::runtime_error("The file is missing or too large");
    std::string bytes;
    if(!ApexUtil::ReadFileBytes(path,bytes) || bytes.size()>maximum) throw std::runtime_error("The file could not be read");
    return bytes;
}
}

bool ProfileUsesLut(const toml::table& state) {
    // Include a selected LUT even when its switch is temporarily off: the saved look remains portable.
    return (ProfilePartsOf(state)&kPartColor) && !LutName(state).empty();
}
// A look whose .ini travels with the profile
bool ProfileUsesLook(const toml::table& state) {
    const auto source=Looks::RefSource(LookRef(state));
    return (ProfilePartsOf(state)&kPartShaders) && (source==Looks::Source::Mine || source==Looks::Source::GShade);
}
std::vector<std::string> ProfileShaderFiles(const toml::table& state) {
    if(!(ProfilePartsOf(state)&kPartShaders)) return {};
    std::vector<std::string> files;
    std::string text;
    Looks::Preset preset;
    if(Looks::LookText(LookRef(state),text) && Looks::ParsePreset(text,preset))
        for(const auto& e:preset.order) files.push_back(e.file);
    if(const toml::array* extra=state["patches"][Looks::kPatchName]["extra"].as_array()) // "Technique@File.fx" added in the menu
        for(const auto& v:*extra)
            if(auto t=v.value<std::string>(); t && t->find('@')!=std::string::npos && files.size()<Looks::kMaxTechniques) files.push_back(t->substr(t->find('@')+1));
    return Looks::PlayerShaderFiles(files);
}
std::vector<std::string> ProfilePacks(const toml::table& state) {
    std::vector<std::string> packs;
    if(const toml::array* a=state["patches"][Looks::kPatchName]["packs"].as_array())
        for(const auto& v:*a)
            if(auto n=v.value<std::string>(); n && !n->empty() && n->size()<=100 && packs.size()<32) packs.push_back(*n);
    return packs;
}
// A style file of Sky styles\ travels with the profile as Sky styles/<file name> (a built-in is only its id)
bool ProfileUsesSkyStyle(const toml::table& state) {
    const std::string file=SkyStyleFile(state);
    return !file.empty() && SkyLight::Files::Exists(file);
}
bool ProfileUsesPackage(const toml::table& state, bool withMyShaders) {
    return ProfileUsesLut(state) || ProfileUsesLook(state) || ProfileUsesSkyStyle(state) || (withMyShaders && !ProfileShaderFiles(state).empty());
}
bool ExportProfileFile(const std::wstring& path, const toml::table& state, std::string* error, bool withMyShaders) {
    try {
        toml::table out=state;
        std::vector<ProfilePackage::Entry> files;
        if(ProfileUsesLut(state)) {
            const auto name=LutName(state);
            if(!ValidLutName(name)) throw std::runtime_error("The selected LUT filename is invalid");
            files.push_back({"LUTs/"+name,ReadBounded(ApexPaths::ApexDirectory()+L"LUTs\\"+ApexUtil::ToWide(name),32u*1024u*1024u)});
        }
        if(ProfileUsesLook(state)) { // the .ini goes in as Looks/<file name>, and the profile points at it in the Looks folder (looks:<file name>)
            const auto ref=LookRef(state);
            const auto file=Looks::RefPath(ref);
            const auto name=ApexUtil::ToUtf8(file.substr(file.find_last_of(L'\\')+1));
            if(file.empty() || !Looks::ValidLookFileName(name)) throw std::runtime_error("The look's filename is invalid");
            files.push_back({"Looks/"+name,ReadBounded(file,Looks::kMaxPresetBytes)});
            SetLookRef(out,"looks:"+name);
        }
        if(ProfileUsesSkyStyle(state)) {
            const auto name=SkyStyleFile(state);
            files.push_back({"Sky styles/"+name,ReadBounded(SkyLight::Files::Folder()+ApexUtil::ToWide(name),SkyLight::kMaxStyleBytes)});
        }
        if(withMyShaders) // the player's own .fx, .fxh and textures the look uses, as Shaders/<name>
            for(const std::string& rel:ProfileShaderFiles(state)) {
                std::string bytes;
                if(!Looks::ReadShaderFile(rel,bytes)) throw std::runtime_error("A shader file could not be read");
                files.push_back({"Shaders/"+rel,std::move(bytes)});
            }
        std::string bytes=Serialize(out);
        if(!files.empty()) {
            files.insert(files.begin(),{"profile.toml",std::move(bytes)});
            bytes=ProfilePackage::Write(files);
        }
        return ApexUtil::WriteFileAtomic(path,bytes,error);
    } catch(const std::exception& e) {if(error) *error=e.what(); return false;}
}
namespace {
bool EndsWith(const std::string& name, const char* ext) {
    const size_t n=std::strlen(ext);
    return name.size()>n && _stricmp(name.c_str()+name.size()-n,ext)==0;
}
std::string BaseName(const std::string& path) {return path.substr(path.find_last_of("\\/")+1);}
constexpr size_t kMaxForeignZip=64u*1024u*1024u;
constexpr size_t kMaxPresetText=2u*1024u*1024u;
// What looking through a ZIP may cost: the files opened to see what they are, and their unpacked bytes together
constexpr size_t kMaxScanFiles=200, kMaxScanBytes=64u*1024u*1024u;
bool ValidUtf8(const std::string& text) {
    return text.empty() || MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0)>0;
}
bool IsReShadePreset(const std::string& bytes, Looks::Preset& preset) {
    if(bytes.size()>Looks::kMaxPresetBytes) return false;
    Looks::ParsePreset(bytes,preset);
    const auto top=preset.sections.find("");
    return top!=preset.sections.end() && (top->second.count("Techniques") || top->second.count("TechniqueSorting"));
}
// A ReShade preset as the Shaders part: the look alone, with none of the changes made to another one
void ReadReShade(const std::string& file, std::string bytes, ProfileImport& out) {
    Looks::Preset preset;
    if(!IsReShadePreset(bytes,preset)) throw std::runtime_error("This file is not a ReShade preset");
    out.kind=ProfileImport::Kind::ReShade;
    out.name=file.substr(0,file.rfind('.'));
    out.lookName=Looks::ValidLookFileName(file) && ValidUtf8(file)?file:"Imported look.ini";
    out.lookBytes=std::move(bytes);
    out.effects=int(preset.order.size());
    toml::table look;
    look.insert("enabled",true); look.insert("preset","looks:"+out.lookName);
    for(const char* key:{"off","on","removed","extra","runOrder","packs"}) look.insert(key,toml::array{});
    for(const char* key:{"hair","tweaks","defines"}) look.insert(key,toml::table{});
    toml::table patches; patches.insert(Looks::kPatchName,std::move(look));
    out.state.insert("patches",std::move(patches));
}
// A sky style as the Atmosphere part
void ReadSkyStyle(const std::string& name, std::string bytes, ProfileImport& out) {
    SkyLight::StyleFile style;
    if(bytes.size()>SkyLight::kMaxStyleBytes || !SkyLight::ParseStyle(bytes,style)) throw std::runtime_error("This file is not a sky style");
    out.kind=ProfileImport::Kind::Lighting;
    out.name=name;
    out.skyName=SkyLight::Files::FileNameFor(name);
    if(out.skyName.empty()) out.skyName="Imported style.apexsky";
    out.leftOut=style.leftOut;
    const toml::table text=toml::parse(bytes);
    toml::table sky;
    sky.insert("enabled",true); sky.insert("style","file:"+out.skyName);
    sky.insert("edits",text["edits"].as_table()?*text["edits"].as_table():toml::table{});
    toml::table patches; patches.insert("SkyLight",std::move(sky));
    out.state.insert("patches",std::move(patches));
    out.skyBytes=std::move(bytes);
}
void ReadLightingMod(const std::wstring& path, const std::string& file, ProfileImport& out) {
    const auto mod=SkyLight::Import::FromPackage(path,file);
    for(const std::string& n:mod.notes) LOG_INFO("[Profiles] import "+file+": "+n);
    if(mod.error!=SkyLight::Import::Error::None)
        throw std::runtime_error(mod.error==SkyLight::Import::Error::NotPackage?"This file is not a Sims 3 package":mod.error==SkyLight::Import::Error::NoSky?"This package has no sky or light settings":"This package could not be read");
    ReadSkyStyle(mod.style.name.empty()?file.substr(0,file.rfind('.')):mod.style.name,SkyLight::SerializeStyle(mod.style),out);
}
// An entry's path as UTF-8 with '/': older ZIP tools store names in the system's OEM code page and may write '\\'
std::string ZipPath(const char* raw) {
    std::string path=raw;
    if(!ValidUtf8(path)) {
        std::wstring wide(path.size(),L'\0'); // (never more characters than bytes)
        wide.resize(size_t(std::max(0,MultiByteToWideChar(CP_OEMCP,0,path.data(),int(path.size()),wide.data(),int(wide.size())))));
        path=ApexUtil::ToUtf8(wide);
    }
    std::replace(path.begin(),path.end(),'\\','/');
    return path;
}
// A ZIP held in memory (bytes outlives it)
struct Zip {
    mz_zip_archive archive{};
    explicit Zip(const std::string& bytes) {if(!mz_zip_reader_init_mem(&archive,bytes.data(),bytes.size(),0)) throw std::runtime_error("This ZIP file is damaged");}
    ~Zip() {mz_zip_reader_end(&archive);}
    Zip(const Zip&)=delete;
    Zip& operator=(const Zip&)=delete;
    bool Extract(const mz_zip_archive_file_stat& st, std::string& out) { // the caller bounds the size first
        out.assign(size_t(st.m_uncomp_size),'\0');
        return out.empty() || mz_zip_reader_extract_to_mem(&archive,st.m_file_index,out.data(),out.size(),0);
    }
    // "My preset/" when every file is in that one folder (a package unpacked, then its folder compressed), else ""
    std::string Folder() {
        std::string folder;
        for(mz_uint i=0;i<mz_zip_reader_get_num_files(&archive);++i) {
            mz_zip_archive_file_stat st;
            if(!mz_zip_reader_file_stat(&archive,i,&st)) return {};
            const std::string path=ZipPath(st.m_filename);
            if(!i) folder=path.substr(0,path.find('/')+1);
            if(folder.empty() || !path.starts_with(folder)) return {};
        }
        return folder;
    }
    // Apex's own package: profile.toml with the files it uses (alone it is a preset like any other .toml)
    bool HasProfile() {return mz_zip_reader_get_num_files(&archive)>1 && mz_zip_reader_locate_file(&archive,"profile.toml",nullptr,MZ_ZIP_FLAG_CASE_SENSITIVE)>=0;}
};
void ReadPresetText(const std::string& bytes, ProfileImport& out) {
    if(bytes.size()>kMaxPresetText) throw std::runtime_error("The preset is too large");
    out.state=toml::parse(bytes);
}
// An Apex package that was unpacked and compressed again: the same entries under ProfilePackage::Read's limits
std::vector<ProfilePackage::Entry> ReadRepacked(const std::string& bytes, const std::string& folder={}) {
    Zip zip(bytes);
    std::vector<ProfilePackage::Entry> entries;
    size_t total=0;
    for(mz_uint i=0;i<mz_zip_reader_get_num_files(&zip.archive);++i) {
        mz_zip_archive_file_stat st;
        if(!mz_zip_reader_file_stat(&zip.archive,i,&st)) throw std::runtime_error("This ZIP file is damaged");
        if(st.m_is_directory) continue;
        if(st.m_is_encrypted || !st.m_is_supported) throw std::runtime_error("Use the original ZIP exported by Apex Radiance");
        ProfilePackage::Entry entry{ZipPath(st.m_filename).substr(folder.size()),{}};
        if(!ProfilePackage::SafeName(entry.name) || entries.size()>=ProfilePackage::kMaxEntries || st.m_uncomp_size>ProfilePackage::kLimit-total) throw std::runtime_error("Invalid profile package");
        for(const auto& e:entries) if(e.name==entry.name) throw std::runtime_error("Duplicate profile package entry");
        total+=size_t(st.m_uncomp_size);
        if(!zip.Extract(st,entry.bytes)) throw std::runtime_error("This ZIP file is damaged");
        entries.push_back(std::move(entry));
    }
    return entries;
}
// A preset exported by Apex with its files
void ReadPackage(const std::string& bytes, ProfileImport& result, const std::string& folder={}) {
    if(bytes.size()>ProfilePackage::kLimit) throw std::runtime_error("The file is missing or too large");
    std::vector<ProfilePackage::Entry> entries;
    if(!folder.empty()) entries=ReadRepacked(bytes,folder);
    else try {entries=ProfilePackage::Read(bytes);} catch(const std::exception&) {entries=ReadRepacked(bytes);}
    bool found=false;
    for(const auto& entry:entries) {
        if(entry.name=="profile.toml") {ReadPresetText(entry.bytes,result); found=true;}
        else if(entry.name.starts_with("LUTs/") && ValidLutName(entry.name.substr(5))) {
            if(!result.lutName.empty()) throw std::runtime_error("Invalid profile package");
            result.lutName=entry.name.substr(5); result.lutBytes=entry.bytes;
        } else if(entry.name.starts_with("Looks/") && Looks::ValidLookFileName(entry.name.substr(6)) && entry.bytes.size()<=Looks::kMaxPresetBytes) {
            if(!result.lookName.empty()) throw std::runtime_error("Invalid profile package");
            result.lookName=entry.name.substr(6); result.lookBytes=entry.bytes;
        } else if(entry.name.starts_with("Sky styles/") && Looks::ValidFileNameWith(entry.name.substr(11),".apexsky") && entry.bytes.size()<=SkyLight::kMaxStyleBytes) {
            if(!result.skyName.empty()) throw std::runtime_error("Invalid profile package");
            result.skyName=entry.name.substr(11); result.skyBytes=entry.bytes;
        } else if(entry.name.starts_with("Shaders/") && Looks::ValidShaderFileName(entry.name.substr(8)) && result.shaderFiles.size()<Looks::kMaxSharedShaderFiles &&
                  entry.bytes.size()<=(entry.name.starts_with("Shaders/Shaders/")?Looks::kMaxSharedFxBytes:Looks::kMaxSharedTextureBytes)) {
            result.shaderFiles.push_back({entry.name.substr(8),entry.bytes});
        } else throw std::runtime_error("Invalid profile package");
    }
    // every file in the package is the one its profile names (shader files: the profile has a look)
    if(!found || (result.lutName.empty() && result.lookName.empty() && result.shaderFiles.empty() && result.skyName.empty()) ||
       (!result.skyName.empty() && result.state["patches"]["SkyLight"]["style"].value_or(std::string())!="file:"+result.skyName) || (!result.lutName.empty() && LutName(result.state)!=result.lutName) ||
       (!result.lookName.empty() && LookRef(result.state)!="looks:"+result.lookName) ||
       (!result.shaderFiles.empty() && !result.state["patches"][Looks::kPatchName].as_table())) throw std::runtime_error("Invalid profile package");
}
// The names to choose from: a file's own name, with its folders when another file has the same one
std::vector<std::string> ChoiceLabels(const std::vector<std::string>& paths) {
    std::vector<std::string> labels;
    for(const auto& path:paths) {
        const std::string file=BaseName(path);
        std::string label;
        if(std::count_if(paths.begin(),paths.end(),[&](const std::string& p) {return _stricmp(BaseName(p).c_str(),file.c_str())==0;})<2) label=file;
        else for(const char c:path) label+=c=='/'?std::string(" / "):std::string(1,c);
        const std::string first=label;
        for(int n=2;std::find(labels.begin(),labels.end(),label)!=labels.end();++n) label=std::format("{} ({})",first,n);
        labels.push_back(std::move(label));
    }
    return labels;
}
// A downloaded ZIP: the presets (Apex's .toml and .zip, ReShade's), sky styles and lighting mods in it, and the chosen one
// read (from memory; a package goes through a temporary file, its reader wants one). An entry that cannot be read is left
// out. False when it holds none
bool ReadForeignZip(const std::string& zipName, const std::string& bytes, int choice, ProfileImport& out) {
    Zip zip(bytes);
    if(const std::string folder=zip.Folder(); !folder.empty())
        try {ProfileImport package; ReadPackage(bytes,package,folder); out=std::move(package); return true;} catch(const std::exception&) {} // (not Apex's package in its folder: what is in it, below)
    std::vector<mz_zip_archive_file_stat> found;
    std::vector<std::string> paths;
    size_t scanFiles=0, scanBytes=0;
    bool damaged=false;
    const mz_uint count=std::min<mz_uint>(mz_zip_reader_get_num_files(&zip.archive),4096);
    for(mz_uint i=0;i<count && found.size()<100;++i) {
        mz_zip_archive_file_stat st;
        if(!mz_zip_reader_file_stat(&zip.archive,i,&st) || st.m_is_directory || st.m_is_encrypted || !st.m_is_supported) continue;
        const std::string path=ZipPath(st.m_filename), file=BaseName(path);
        const bool ini=EndsWith(file,".ini"), style=EndsWith(file,".apexsky"), package=EndsWith(file,".package"), preset=EndsWith(file,".toml"), nested=EndsWith(file,".zip");
        if(!ini && !style && !package && !preset && !nested) continue;
        if(st.m_uncomp_size>(ini?Looks::kMaxPresetBytes:style?SkyLight::kMaxStyleBytes:preset?kMaxPresetText:nested?ProfilePackage::kLimit:kMaxForeignZip)) continue;
        if(ini || preset || nested) { // only one with something to import: not a mod's own settings file
            const size_t size=size_t(st.m_uncomp_size);
            if(scanFiles>=kMaxScanFiles || size>kMaxScanBytes-scanBytes) continue;
            ++scanFiles; scanBytes+=size;
            std::string data;
            if(!zip.Extract(st,data)) {damaged=true; continue;}
            try {
                Looks::Preset look;
                if(ini?!IsReShadePreset(data,look):preset?!ProfilePartsOf(toml::parse(data)):!Zip(data).HasProfile()) continue;
            } catch(const std::exception&) {continue;}
        }
        found.push_back(st); paths.push_back(path);
    }
    if(found.empty()) {
        if(damaged) throw std::runtime_error("This ZIP file is damaged");
        return false;
    }
    const int chosen=std::clamp(choice,0,int(found.size())-1);
    const std::string file=BaseName(paths[size_t(chosen)]), stem=file.substr(0,file.rfind('.'));
    std::string data;
    if(!zip.Extract(found[size_t(chosen)],data)) throw std::runtime_error("This ZIP file is damaged");
    if(EndsWith(file,".ini")) ReadReShade(file,std::move(data),out);
    else if(EndsWith(file,".apexsky")) ReadSkyStyle(stem,std::move(data),out);
    else if(EndsWith(file,".toml")) {ReadPresetText(data,out); out.name=stem;}
    else if(EndsWith(file,".zip")) {ReadPackage(data,out); out.name=stem;}
    else {
        wchar_t dir[MAX_PATH+1]={}, temp[MAX_PATH+1]={};
        if(!GetTempPathW(MAX_PATH,dir) || !GetTempFileNameW(dir,L"apx",0,temp)) throw std::runtime_error("This package could not be read");
        struct Remove {const wchar_t* path; ~Remove() {DeleteFileW(path);}} remove{temp};
        std::string why;
        if(!ApexUtil::WriteFileAtomic(temp,data,&why)) throw std::runtime_error("This package could not be read");
        std::string().swap(data);
        ReadLightingMod(temp,file,out);
    }
    out.choices=ChoiceLabels(paths);
    out.choice=chosen;
    LOG_INFO(std::format("[Profiles] {} in {} ({} to choose from)",file,zipName,found.size()));
    return true;
}
}

bool ReadProfileImport(const std::wstring& path, ProfileImport& out, std::string* error, int choice) {
    try {
        ProfileImport result;
        const std::string file=BaseName(ApexUtil::ToUtf8(path));
        if(EndsWith(file,".package")) {ReadLightingMod(path,file,result); out=std::move(result); return true;} // (its reader has its own bounds)
        const auto bytes=ReadBounded(path,kMaxForeignZip);
        if(EndsWith(file,".ini")) {ReadReShade(file,bytes,result); out=std::move(result); return true;}
        if(EndsWith(file,".apexsky")) {ReadSkyStyle(file.substr(0,file.rfind('.')),bytes,result); out=std::move(result); return true;}
        if(bytes.size()<4 || bytes.compare(0,4,"PK\003\004")!=0) ReadPresetText(bytes,result);
        else if(Zip(bytes).HasProfile()) ReadPackage(bytes,result);
        else if(!ReadForeignZip(file,bytes,choice,result)) throw std::runtime_error("This ZIP has no preset, ReShade preset or lighting mod");
        if(!ProfilePartsOf(result.state)) throw std::runtime_error("No supported settings in this profile");
        out=std::move(result); return true;
    } catch(const std::exception& e) {if(error) *error=e.what(); return false;}
}
bool ProfileImportFileDiffers(const ProfileImport& in, unsigned part) {
    std::wstring path;
    const std::string* bytes=nullptr;
    if(part==kPartColor && ValidLutName(in.lutName)) {path=ApexPaths::ApexDirectory()+L"LUTs\\"+ApexUtil::ToWide(in.lutName); bytes=&in.lutBytes;}
    else if(part==kPartShaders && Looks::ValidLookFileName(in.lookName)) {path=Looks::RefPath("looks:"+in.lookName); bytes=&in.lookBytes;}
    else if(part==kPartSkyLight && Looks::ValidFileNameWith(in.skyName,".apexsky")) {path=SkyLight::Files::Folder()+ApexUtil::ToWide(in.skyName); bytes=&in.skyBytes;}
    if(!bytes || bytes->empty() || !ApexUtil::FileExists(path)) return false;
    try {return ReadBounded(path,bytes->size())!=*bytes;} catch(const std::exception&) {return true;} // (larger, or unreadable: adding it stores a second file)
}
bool SaveImportedProfile(const std::string& name, const ProfileImport& input, unsigned parts, const std::string& icon, std::string* error) {
    std::wstring createdLut, createdLook, createdSky, temporaryProfile;
    std::vector<std::wstring> createdShaders;
    try {
        if(name.empty() || SanitizeProfileName(name)!=name || ProfileExists(name)) throw std::runtime_error("Choose a new profile name");
        auto state=input.state; KeepProfileParts(state,parts);
        if(!ProfilePartsOf(state)) throw std::runtime_error("Choose at least one setting");
        if((parts&kPartColor) && !input.lutName.empty()) {
            if(!ValidLutName(input.lutName) || input.lutBytes.size()>32u*1024u*1024u) throw std::runtime_error("Invalid profile package");
            const auto dir=ApexPaths::ApexDirectory()+L"LUTs\\";
            if(!ApexPaths::EnsureApexDirectory() || (!CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)) throw std::runtime_error("The LUTs folder could not be created");
            const auto dot=input.lutName.rfind('.'); std::string chosen; bool ready=false;
            for(unsigned n=0;n<10000;++n) {
                chosen=n ? input.lutName.substr(0,dot)+"-"+std::to_string(n)+input.lutName.substr(dot) : input.lutName;
                if(chosen.size()>255) throw std::runtime_error("The LUT filename is too long");
                const auto target=dir+ApexUtil::ToWide(chosen);
                if(ApexUtil::FileExists(target)) {
                    try {if(ReadBounded(target,32u*1024u*1024u)==input.lutBytes) {ready=true;break;}} catch(const std::exception&) {}
                    continue;
                }
                HANDLE file=CreateFileW(target.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(file==INVALID_HANDLE_VALUE) {if(GetLastError()==ERROR_FILE_EXISTS) continue; throw std::runtime_error("The LUT could not be saved");}
                createdLut=target; DWORD written=0;
                const bool ok=WriteFile(file,input.lutBytes.data(),DWORD(input.lutBytes.size()),&written,nullptr) && written==input.lutBytes.size();
                CloseHandle(file); if(!ok) throw std::runtime_error("The LUT could not be saved");
                ready=true; break;
            }
            if(!ready || chosen.empty() || (!ApexUtil::FileExists(dir+ApexUtil::ToWide(chosen)))) throw std::runtime_error("The LUT could not be saved");
            auto* qol=state.get_as<toml::table>("qol");
            auto* picture=qol ? qol->get_as<toml::table>("picture") : nullptr;
            auto* filters=picture ? picture->get_as<toml::table>("filters") : nullptr;
            if(!filters) throw std::runtime_error("Invalid LUT settings");
            filters->insert_or_assign("lut_file",chosen);
        }
        const bool withLook=state["patches"][Looks::kPatchName].as_table()!=nullptr; // the Shaders part (or an older preset's Color part)
        if(withLook && !input.lookName.empty()) { // same rules as the LUT: identical bytes reuse the file, a clash gets a number
            std::string stored, why;
            if(!Looks::StoreLook(input.lookName,input.lookBytes,stored,&createdLook,&why)) throw std::runtime_error("The look could not be saved");
            SetLookRef(state,"looks:"+stored);
        }
        if(withLook) // the player's shader files into Apex Radiance\Shaders\ (identical bytes reuse the file; a different file of that name fails the import)
            for(const auto& f:input.shaderFiles) {
                std::string stored, why; std::wstring created;
                if(!Looks::StoreShaderFile(f.name,f.bytes,stored,&created,&why)) throw std::runtime_error(why.starts_with(Looks::kShaderNameTaken)?why:"A shader file could not be saved");
                if(!created.empty()) createdShaders.push_back(created);
            }
        if(state["patches"]["SkyLight"].as_table() && !input.skyName.empty()) { // the Sky & Light part's style file into Sky styles\ (identical bytes reuse it, a clash gets a number)
            std::string stored, why;
            if(!SkyLight::Files::StoreBytes(input.skyName,input.skyBytes,stored,&createdSky,&why)) throw std::runtime_error("The sky style could not be saved");
            SetSkyStyle(state,stored);
        }
        toml::table meta;
        meta.insert("profile",name); meta.insert("icon",icon); meta.insert("written_by",APEX_PRODUCT_NAME " " APEX_VERSION_STRING);
        state.insert_or_assign("meta",std::move(meta));
        if(!EnsureProfilesDirectory()) throw std::runtime_error("The Profiles folder could not be created");
        std::string err;
        temporaryProfile=ProfileFile(name)+L".import-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
        if(!ApexUtil::WriteFileAtomic(temporaryProfile,Serialize(state),&err)) throw std::runtime_error(err.empty()?"The profile could not be saved":err);
        if(!MoveFileExW(temporaryProfile.c_str(),ProfileFile(name).c_str(),MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("The preset already exists or could not be saved");
        return true;
    } catch(const std::exception& e) {if(!temporaryProfile.empty()) DeleteFileW(temporaryProfile.c_str()); if(!createdLut.empty()) DeleteFileW(createdLut.c_str()); if(!createdLook.empty()) DeleteFileW(createdLook.c_str()); if(!createdSky.empty()) DeleteFileW(createdSky.c_str()); for(const auto& f:createdShaders) DeleteFileW(f.c_str()); if(error) *error=e.what(); return false;}
}

std::wstring ProfilesFolder() { return ProfilesDirectory(); }

bool EnsureProfilesDirectory() {
    if (!ApexPaths::EnsureApexDirectory()) return false;
    return CreateDirectoryW(ProfilesDirectory().c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool RenameProfile(const std::string& name, const std::string& newName, const std::string& icon, std::string* error) {
    const std::string from = SanitizeProfileName(name), to = SanitizeProfileName(newName);
    const bool sameFile = SameProfileName(from, to); // (only the case or the icon changes)
    toml::table state;
    if (from.empty() || to.empty() || (!sameFile && ProfileExists(to))) {
        if (error) *error = "the name is taken or cannot be used";
        return false;
    }
    if (!ReadProfile(from, state, error)) return false;
    toml::table meta;
    if (const toml::table* old = state["meta"].as_table()) meta = *old;
    meta.insert_or_assign("profile", to);
    meta.insert_or_assign("icon", icon);
    state.insert_or_assign("meta", std::move(meta));
    // All or nothing: a step that fails puts the earlier one back
    const std::wstring oldFile = ProfileFile(from), newFile = ProfileFile(to);
    const bool newCase = sameFile && from != to;
    if (newCase) { // (through another name: Wine leaves the name of a move that only changes the case)
        const std::wstring aside = oldFile + L".case";
        const bool away = MoveFileExW(oldFile.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH);
        if (!away || !MoveFileExW(aside.c_str(), newFile.c_str(), MOVEFILE_WRITE_THROUGH)) {
            if (away) MoveFileExW(aside.c_str(), oldFile.c_str(), MOVEFILE_WRITE_THROUGH);
            if (error) *error = "the file could not be renamed";
            return false;
        }
    }
    std::string err;
    if (!ApexUtil::WriteFileAtomic(newFile, Serialize(state), &err)) {
        if (newCase) MoveFileExW(newFile.c_str(), oldFile.c_str(), MOVEFILE_WRITE_THROUGH);
        if (error) *error = err.empty() ? "the file could not be written" : err;
        return false;
    }
    if (!sameFile && !DeleteFileW(oldFile.c_str())) {
        DeleteFileW(newFile.c_str());
        if (error) *error = "the file could not be renamed";
        return false;
    }
    LOG_INFO("[Config] Profile renamed: " + from + " to " + to);
    return true;
}

bool DeleteProfile(const std::string& name, std::string* error) {
    const std::string clean = SanitizeProfileName(name);
    if (clean.empty() || !DeleteFileW(ProfileFile(clean).c_str())) {
        LOG_ERROR(std::format("[Config] Preset {} could not be deleted (error {})", clean, GetLastError()));
        if (error) *error = "the file could not be deleted";
        return false;
    }
    LOG_INFO("[Config] Profile deleted: " + clean);
    return true;
}

} // namespace ApexConfig
