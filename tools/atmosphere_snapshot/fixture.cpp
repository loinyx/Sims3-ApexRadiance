// The game around the Atmosphere pages: the features compiled in, their settings, and the fake world Atmosphere reads
// (GameAddr::Get(WorldManagerPtr) points at it; sky_light.cpp reads it with its own guarded reads)
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <toml++/toml.hpp>
#include "fixture.h"
#include "patch_base.h"
#include "game_addresses.h"
#include "sky_light.h"
#include "sky_style.h"
#include "sun_shadows.h"
#include "world_session.h"

namespace {
// The WorldManager global -> the manager; [wm+0x74] the weather timeline (T = it + 0x10, [T] the hour of the curves),
// [wm+0x64] the sky, [wm+0x41] active and [wm+0x1B4] the mode (1: live mode; WorldSession). The world's curves, the
// {begin, end} of each slot at T + 16 * slot (1 .. 130), are a built-in style's keys standing in for the game's own.
alignas(16) BYTE g_timeline[0x10 + 16 * 1024] = {};
alignas(16) BYTE g_sky[0x2000] = {};
alignas(16) BYTE g_manager[0x400] = {};
uintptr_t g_managerPtr = 0;
bool g_world = true;

// (the switch without Install: the hooks it would write are the game's)
struct Switch : ApexPatch {
    static void Set(ApexPatch* p, bool on) { static_cast<Switch*>(p)->isEnabled = on; }
};

void Load(const char* name, const toml::table& settings) {
    ApexPatch* p = PatchManager::Get().Find(name);
    if (!p) return;
    toml::table t;
    p->DefaultsToToml(t); // every setting at its default first, then the state's
    for (auto&& [k, v] : settings) t.insert_or_assign(k, v);
    p->LoadFromToml(t);
}
} // namespace

uintptr_t FixtureWorldManagerPtr() { return g_world ? reinterpret_cast<uintptr_t>(&g_managerPtr) : 0; }

bool Fixture::Start() {
    *reinterpret_cast<uintptr_t*>(g_manager + 0x74) = reinterpret_cast<uintptr_t>(g_timeline);
    *reinterpret_cast<uintptr_t*>(g_manager + 0x64) = reinterpret_cast<uintptr_t>(g_sky);
    *reinterpret_cast<float*>(g_timeline + 0x10) = 14.0f; // the curves' hour: day
    const SkyLight::Look* stand = SkyLight::FindBuiltin("builtin:directorsCut");
    if (!stand || !stand->slots) {
        std::printf("FAIL no built-in style to stand in for the world's curves\n");
        return false;
    }
    for (int slot = 1; slot < SkyLight::kSlotCount; ++slot) {
        auto* pair = reinterpret_cast<const SkyLight::Key**>(g_timeline + 0x10 + 16 * slot);
        pair[0] = stand->slots[slot].begin;
        pair[1] = stand->slots[slot].end;
    }
    g_manager[0x41] = 1;
    *reinterpret_cast<int*>(g_manager + 0x1B4) = 1;
    g_managerPtr = reinterpret_cast<uintptr_t>(g_manager);
    PatchManager::Get().CreateAll();
    for (const char* name : {SkyLight::kName, SunShadows::kName, "NightTerrainRelight"})
        if (!PatchManager::Get().Find(name)) {
            std::printf("FAIL the feature %s was not created\n", name);
            return false;
        }
    return true;
}

void Fixture::SetState(int state, bool sparse) {
    const bool changed = state != 0;
    g_world = state != 3;
    toml::table sky, shadows;
    if (changed) {
        // a built-in style with three edits: the sun higher, no glow by day, warmer lamps
        sky.insert_or_assign("style", "builtin:etherealGlow");
        sky.insert_or_assign("edits", toml::table{{"sky", toml::table{{"sunHeight", 75.0}, {"dayGlow", false}}}, {"lamps", toml::table{{"warmth", 0.4}}}});
        if (state == 4) { // a style that brings its own lamps, and one lamp kind edited before single lamps left the menu
            sky.insert_or_assign("style", "builtin:directorsCut");
            sky["edits"].as_table()->insert_or_assign("lamp", toml::array{toml::table{{"inst", "0x003928EFF18532DA"}, {"group", "0x0C690A6C6477898E"}, {"brightness", 1.5}}});
        }
        if (sparse) {
            constexpr float kWater[][4] = {{0.0f, 0.02f, 0.04f, 0.08f},   {5.0f, 0.05f, 0.08f, 0.14f},  {7.0f, 0.12f, 0.2f, 0.3f},   {12.0f, 0.14f, 0.3f, 0.42f},
                                           {17.0f, 0.12f, 0.24f, 0.34f}, {18.5f, 0.2f, 0.14f, 0.16f}, {20.0f, 0.04f, 0.06f, 0.12f}};
            toml::array keys;
            for (const auto& k : kWater) keys.push_back(toml::array{k[0], k[1], k[2], k[3], 1.0f});
            sky["edits"].as_table()->insert_or_assign("curve", toml::array{toml::table{{"weather", 0}, {"curve", "WaterColor"}, {"keys", std::move(keys)}}});
        }
        if (state == 5) { // the game's own light, unedited: no sun glow and no daytime glow, so their rows are left out
            sky.insert_or_assign("style", "builtin:game");
            sky.erase("edits");
        }
        shadows.insert_or_assign("reach", "veryFar");
        shadows.insert_or_assign("softness", 0.75);
        shadows.insert_or_assign("darkness", 0.8);
    }
    Load(SkyLight::kName, sky);
    Load(SunShadows::kName, shadows);
    // (Night Lights keeps the settings it was made with: its load starts its parts)
    Switch::Set(PatchManager::Get().Find(SkyLight::kName), state != 2);
    Switch::Set(PatchManager::Get().Find(SunShadows::kName), state != 2);
    Switch::Set(PatchManager::Get().Find("NightTerrainRelight"), true);
    // the world counts as loaded once it has been drawn for half a second (WorldSession::InWorld, in real time)
    for (const ULONGLONG start = GetTickCount64(); g_world && !WorldSession::InWorld() && GetTickCount64() - start < 3000;) Sleep(20);
    if (!g_world) WorldSession::InWorld(); // (its latch closes)
}
