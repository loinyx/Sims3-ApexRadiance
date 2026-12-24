#pragma once
// Sun shadows: how far the sun's (and moon's) shadows reach, the shadow map's size, how soft their edges are and whether
// trees cast them in map view (docs/features/sun-shadows.md).
//
// Game code (Steam 1.67.2 addresses; every site is found by its byte pattern on other builds):
// - Reach. The shadow camera (0x00723970) covers a square around the view whose side grows with the camera's distance d:
//   (d + 2) x lerp(2, 0.8, sat((d + 2 - 30) / 170)) (0x007237C0, its constants in the data block 0x0115B8B8..0x0115B8DC),
//   with a floor of 10 to 20 for a steep or flat view, rounded up in 5-unit steps. Outside it there is no shadow. Apex
//   scales the two lerp ends (0x0115B8C0 = 2, 0x0115B8C4 = 0.8).
// - Size. The shadow map object 0x0115B3C4 (created by 0x0070BEB0 inside the render targets' build 0x006E2760) takes its
//   size from [obj+14h] when it is not 0, else the ShadowMapSize option (2048 when unset); the game never writes that
//   field. Apex writes it, then rebuilds the render targets with the game's own path for an edge-smoothing change
//   (0x006E31E0, thiscall on the render manager [0x011D1530]), on the render thread before a Present.
// - Softness. The game's shadow shaders read the map with hardware-filtered fetches (texldp from s5): 1 fetch in most
//   shaders, 4, 7 or 16 in the rest, a few texels apart, so the edge is sharp. When the game creates a ps_3_0 shader,
//   Apex turns each fetch into the mean of 12, 4 or 3 fetches on a disc whose radius it sets every frame (c208..c214),
//   and gives the game's code to whoever reads the shader back (GetFunction). Decided at the game's first shader.
// - Map view. The map view's caster mask (0x009638B0) leaves out one group (0x7BFFF000 instead of 0x7FFFF000) for the
//   default MapViewShadowMode 1; Apex writes the full mask in that instruction. Takes effect the next time the map opens.
// - Tree casters. The sun shadow pass (0x006EC0C0) draws the SpeedTree list of its own drawlist (+0x120, the bit-0x10
//   bucket) through the tree renderer's vtable+8 (0x007135B0, ctx flags 8). Apex takes that call (0x006EC4EC) and adds the
//   camera drawlist's full-detail trees the shadow list does not hold, so plants under them receive their shadow.
// - Tree receivers. The large-tree shaders never read the shadow map; Apex draws them with copies that do (Shadows on
//   trees), the light matrix read from the renderer's parameter store with the pass's handle [manager+0x204].
// - Low sun. Between its dawn and dusk edges the sky (FUN_00C14860) holds its light ~0.7 degrees up while the sun is down,
//   so the twilight sun lights nothing. Where its day and night branches meet (0x00C15103) Apex raises sky+0x7F0 to at
//   least 12 degrees, azimuth kept, and fades the light colour sky+0x800 to 0 at each edge, where the direction, Darkness
//   and the moon's share flip (low_sun.h Hand; else the floor is weighted by the game's colour). Shadow length can lower
//   the day light there first (low_sun.h Lengthen), so the floor runs on the lowered light.
#include <string>

struct IDirect3DPixelShader9;

namespace SunShadows {

inline constexpr const char* kName = "SunShadows";

struct Settings {
    int mapSize = 0;       // 0 = the game's, else 2048 / 4096 / 8192 / 16384 (where the card takes it)
    float reach = 1.0f;    // 1 = the game's
    float shadowLength = 1.0f; // 1 = the game's light; 2 = shadows twice as long (day only)
    float softness = 0.0f; // 0 = the game's edge, 1 = a disc of 8 texels (of a 2048 map) around each fetch
    float darkness = 1.0f; // 1 = the game's shadow, 0 = none
    float nightDarkness = 1.0f; // the same at night (the sky's smooth night blends the two)
    bool hairShadows = true;   // Sim hair casts shadows (alpha-tested caster, else solid)
    bool followMoon = true;    // night shadows point away from the drawn moon (else the game's mirrored sun)
    bool mapViewTrees = false;
    bool treeCasters = true;   // trees the sun shadow pass holds only at low detail, and the camera's, are added to it (plants under them get their shadow)
    bool bushCasters = true;   // shrub models (SpeedTree type 2) cast into the sun and moon map, as trees do (0x00710C01)
    bool treeReceive = true;   // large trees and trunks receive the sun and moon shadow (FoliageVertexLamps::PatchTreeShadowVs/Ps)
};

// After GameAddr::Resolve (game code readable). False with the reason when the shadow code was not found.
bool Start(std::string* error);
void Stop(); // everything back to the game's (the map size at the next Present)
void Apply(const Settings& s);
// The Sim shader rewrites below run in this file's shader hook whether Sun Shadows is on or not; their switches are Night
// Lighting's (NightLighting::BodyHairFix / NaturalSims, Lighting > Game fixes and Overview, the Sims cards).
// simskin's body-hair mask keeps faint overlays and simeyes' catch light never goes below 0.25 (Body hair fix); Sim skin
// gets less grey outdoor ambient, coloured reflections and the room's hue on the indoor cube (Natural Sim lighting).
bool BodyHairNeedsRestart(); // the Body hair fix switch differs from what the Sim shaders were created with
bool NaturalSimsNeedsRestart(); // the same for Natural Sim lighting
bool NaturalSims();             // Natural Sim lighting's switch is on
bool Rewritten(IDirect3DPixelShader9* ps); // its code was rewritten (GetFunction gives the game's)
std::string StatusText();
// Darkness for this frame (Darkness and Night shadows blended by the sky's night) while the feature is on, else 1 (the
// game's): for shadows Apex draws outside the rewrite (foliage's moon shadow, ps_2_0). Render thread.
float ShadowDarkness();
// The game's own light direction (sky+0x7F0 before the low-sun floor and Shadow length) while Apex has rewritten that
// sky's light (raised by the floor or lowered by Shadow length), else nullptr. Sky update thread (Night Lighting's moon height works from the game's vector).
const float* GameSunDir(const void* sky);
// The moon's share of the light (0 by day, 0..1 at night: 0 at the dusk / dawn edge, 1 from 15 game minutes off it) while
// Sun Shadows' handover drives it (low_sun.h Hand), else -1. Sky update thread and render thread.
float NightShare();
// Shadows on trees is on (and its game code was found). Any thread.
bool TreeReceive();
// Bush shadows is on (and its game code was found). Any thread.
bool BushCasters();
// The light matrix the game binds as WorldToLightSpaceMatrix now (16 floats as stored), read from the parameter store with
// the shadow pass's handle; false when it cannot be read. Render thread.
bool LightMatrix(float m[16]);

// ---- Menu (Atmosphere > Shadows) ----
// The largest texture the graphics card takes, read at the first frame Sun Shadows sees; 0 before that
int MaxMapSize();
int GameMapSize();     // the shadow map size the game's own option gives (0: not known yet)
// Rows that need game code of their own: false once Start ran without finding it (true before Start)
enum class Part { TreeCasters, BushCasters, TreeReceive, MapView, Hair, FollowMoon };
bool Has(Part part);
// Every row back to its default; the switch stays as it is (Atmosphere > Shadows, Put back Shadows)
void PutBack();
// The card's rows of one group: 0 Reach, Detail, Softness; 1 the sun and moon rows; 2 trees, plants and hair
void DrawGroup(int group);
// What the Moonlight note's Open opens (Atmosphere > Night with Moonlight focused)
void SetMoonlightLink(void (*open)());

} // namespace SunShadows
