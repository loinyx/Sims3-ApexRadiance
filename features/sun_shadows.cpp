// Sun shadows: reach, map size, softness and map-view casters (see sun_shadows.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "sun_shadows.h"
#include "patch_base.h"
#include "apex_version.h"
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "shader_ids.h"
#include "game_addresses.h"
#include "night_level.h"
#include "night_lighting.h"
#include "low_sun.h"
#include "shadow_square.h"
#include "soft_disc.h"
#include "lot_light_bridge.h"
#include "sun_rays.h"
#include "memory_patch.h"
#include "shader_patches.h"
#include "dev_switches.h"
#include "world_session.h"
#include "tree_casters.h"
#include "map_view.h"
#include "d3d9_bootstrap.h"
#include "build_flavor.h"
#include "imgui.h"
#include "ui/widgets.h"
#include "ui/i18n.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace SunShadows {
namespace {

// 0x007237C0: the reach's distance law; +13 fld [far scale] (0.8), +25 fld [near scale] (2)
constexpr const char* kReachPattern = "83 EC 08 F3 0F 10 05 ?? ?? ?? ?? D9 05 ?? ?? ?? ?? F3 0F 58 44 24 10 D9 05 ?? ?? ?? ?? F3 0F 10 0D";
constexpr size_t kFarOperand = 13, kNearOperand = 25;
// 0x006E1440: the render service's init: lea esi,[ecx+10h]; ...; mov [manager],esi (the global at +19)
constexpr const char* kManagerPattern = "56 8D 71 10 8B CE E8 ?? ?? ?? ?? 84 C0 75 02 5E C3 89 35";
constexpr size_t kManagerOperand = 19;
// 0x006E31E0 (thiscall on the manager): reads FSAALevel, releases and rebuilds every render target
constexpr const char* kRebuildPattern = "A1 ?? ?? ?? ?? 53 56 57 6A 00 68 ?? ?? ?? ?? 50 8B D9 E8";
// 0x006E29F3: mov ecx,shadowMap; call reset; mov ecx,shadowMap; mov byte [shadowMap+0Ah],1; call create; ... "ShadowMap"
constexpr const char* kMapObjPattern =
    "B9 ?? ?? ?? ?? E8 ?? ?? ?? ?? B9 ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01 E8 ?? ?? ?? ?? 8B 5C 24 18 68 E2 72 3E 63";
constexpr uint32_t kMapCurrentSize = 4, kMapForcedSize = 0x14;
// 0x009638B0: the map view's shadow caster mask; mode 1 loads 0x7BFFF000 (B8 imm32) further on
constexpr const char* kMapViewPattern = "80 7C 24 04 00 B8 00 F0 FF 7F 74 ?? A1 ?? ?? ?? ?? 6A 01 68";
constexpr size_t kMapViewWindow = 0x70;
constexpr uint32_t kMaskGame = 0x7BFFF000u, kMaskAll = 0x7FFFF000u;
// 0x006EBEAB: the sun's call of the shadow fit 0x00723BE0 (cdecl, 7 arguments; the precipitation map's is another call)
constexpr const char* kSunFitPattern = "8D 86 C0 00 00 00 50 51 52 0F 29 44 24 2C E8 ?? ?? ?? ?? 83 C4 1C";
constexpr size_t kSunFitCall = 14;
// 0x00723B70 inside the fit: camera->SetWidth(side) (thiscall 0x00961570, the side in metres on the stack)
// 0x00C150C1: the sky's night branch (FUN_00C14860, esi = sky) writes the shadow and dominant light direction sky+0x7F0
// as the stepped sun with only x negated; resumes at +0x3B (0x00C150FC, which loads the drawn moon sky+0x6C0 for +0x820)
constexpr const char* kNightDirPattern = "0F 28 44 24 20 0F 28 4C 24 60 0F 29 86 F0 07 00 00 0F 28 86 F0 07 00 00 0F C6 C0 00 0F 5C C8 0F 28 D1 "
                                         "0F 28 8E F0 07 00 00 0F 28 C1 0F C6 C2 05 0F C6 C1 E2 0F 29 86 F0 07 00 00 0F 28 86 C0 06 00 00";
constexpr size_t kNightDirBack = 0x3B;
constexpr BYTE kNightDirGame[5] = {0x0F, 0x28, 0x44, 0x24, 0x20}; // movaps xmm0, [esp+20h]
constexpr const char* kSidePattern = "D9 44 24 08 51 8B CE D9 1C 24 E8 ?? ?? ?? ?? D9 E8 51 D9 1C 24 8B CE";
constexpr size_t kSideCall = 10;
// 0x00723BCF, the end of the fit: camera->LookAt(eye, up, centre) (thiscall 0x009634F0, three 16-aligned vectors), a little after SetWidth
constexpr const char* kLookPattern = "52 8D 44 24 38 50 8B CE 0F 29 44 24 2C E8 ?? ?? ?? ?? 5B 8B E5 5D C3";
constexpr size_t kLookCall = 13, kLookWindow = 0x90; // the window counts from SetWidth's pattern
// Soft edges: every hardware-filtered shadow fetch (texldp from s5) of a ps_3_0 shader becomes the mean of m fetches on a
// Vogel disc turned per pixel (interleaved gradient noise of vPos), then shared with the pixel's 2x2 quad neighbours
// (dsx / dsy): no fixed copies of the shadow, no blotches. A shader's fetches split the 12 points between them (point
// j + kF for its fetch j of F), so every subset spans the disc. Constants set by Apex every frame: no game pixel shader
// reads one above c32 (Shaders_Win32.precomp), Apex's fixed rows end at c207 and c223 is ShaderPatches'. ps_2_x has only
// c0..c31, which the game's ps_3_0 shaders read, so ps_2 shaders keep the game's edge.
//   c208..c219  point i: (x, y, -y, x) times the radius in uv       c220  (dark/12, dark/3, dark/2, dark)
//   c221  (IGN 0.06711056, 0.00583715, 52.9829189, 1 - dark)         c222  (wall cap, wall kernel g, 0.3 night (lamp lift), quad share 1)
// Valid D3D9 bytecode (D3DAssemble accepts all 1,203): no sge, one constant register per instruction, sincos dst != src.
constexpr UINT kDiscConst = 208, kPoints = 12, kWeightConst = 220, kNoiseConst = 221, kAngleConst = 222, kLastConst = 222;
using SoftDisc::kMaxRadiusMetres; // the radius and wall constants: soft_disc.h
// Reach Far / Very far scale the law's far end fully and its near end by a quarter of the gain (x1.25 / x1.5): close and
// mid zoom keep a square near the visible ground (1.5 to 2.25 times the texel density of scaling both). The cap in texels
// grows by the near end's saving (k / near), so the soft edge keeps its width in metres where the square shrank
constexpr float kNearReachShare = 0.25f;

std::mutex g_mutex;
float* g_far = nullptr;
float* g_near = nullptr;
float g_farGame = 0.0f, g_nearGame = 0.0f;
// Reach scales the sun's fit only: the rain and snow cover map (0x006EC010) goes through the same law, so its two reads
// (fld at +0xB and +0x17 of the law) pick the scaled pair only on the thread inside the sun's fit
float g_farScaled = 0.0f, g_nearScaled = 0.0f;
uintptr_t g_reachSite = 0; // the law, its two reads redirected (0 = not patched: the globals are written instead)
uintptr_t g_reachFarResume = 0, g_reachNearResume = 0;
int g_reachEveryThread = 0; // 1: the fit's call could not be marked again after a Stop, so every thread takes the scaled pair (the rain map widens too)
constexpr size_t kFarRead = 11, kNearRead = 23; // the 6-byte "fld dword ptr [imm32]" of far and near
uint8_t* g_mapObj = nullptr;
uint8_t** g_manager = nullptr;
uintptr_t g_rebuild = 0;
uintptr_t g_maskImm = 0;
bool g_started = false;
std::atomic<int> g_maxTexture{0}; // MaxMapSize
// Tree shadows in map view changed: 1 until the map view is seen closed, 2 until it opens again (the mask is read then)
std::atomic<int> g_mapPending{0};
void (*g_moonLink)() = nullptr;
uintptr_t g_sunFitSite = 0, g_sideSite = 0, g_lookSite = 0; // call sites retargeted to the thunks below (0 = not patched)

// Follow the moon: at night the shadow (and the moonlit side of everything, the same vector) points away from the moon
// drawn in the sky instead of the game's mirrored sun. Off: the thunk takes the game's code back
std::atomic<bool> g_followMoon{false};
uintptr_t g_nightSite = 0, g_nightResume = 0, g_nightBack = 0;
// g: the game's normalised stepped sun at night, (X, min, Z) / |.| with X, Z its horizontal part. The moon is its point
// reflection; its height is the moon's own (held at the game's minimum), so the shadow grows and shrinks with it
bool __cdecl MoonDir(uint8_t* sky, const float* g) {
    if (!g_followMoon.load(std::memory_order_relaxed)) return false;
    __try {
        const float mn = *reinterpret_cast<const float*>(sky + 0x9B8);
        const float* moon = reinterpret_cast<const float*>(sky + 0x6C0); // the drawn moon, -sun (0x00C149AA)
        if (!(mn > 0.0f) || !std::isfinite(mn) || !(g[1] > 1e-6f) || !(moon[1] > 0.0f)) return false; // moon under the horizon
        const float L = mn / g[1], x = g[0] * L, z = g[2] * L, h2 = x * x + z * z;
        if (!(h2 <= 1.0001f)) return false;
        const float y = std::max(std::sqrt(std::max(0.0f, 1.0f - h2)), mn), n = std::sqrt(h2 + y * y);
        float* out = reinterpret_cast<float*>(sky + 0x7F0);
        out[0] = -x / n, out[1] = y / n, out[2] = -z / n, out[3] = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Reached by a jmp over the branch's first movaps: esi = sky, [esp+20h] the game's vector (the frame is 16-aligned)
__declspec(naked) void NightDirThunk() {
    __asm {
        lea eax, [esp + 0x20]
        push eax
        push esi
        call MoonDir
        add esp, 8
        test al, al
        jz game
        jmp g_nightBack
    game:
        movaps xmm0, xmmword ptr [esp + 0x20]
        jmp g_nightResume
    }
}

// Low sun (low_sun.h). 0x00C15103: where the sky's day branch (0x00C150BF) and night branch (Follow the moon's resume
// too) meet after writing sky+0x7F0; SetSun (0x006ACDF0) copies it to lightMgr+0x140 / +0x160 later in the frame
// (0x00C11B29, after Night Lighting's sunlight getter). The colour sky+0x800 is already this frame's (0x00C14B28).
// movss xmm1,[k] (8 bytes); movaps [esi+820h],xmm0; movss xmm0,[esp+44h]. The movss jumps to LowSunThunk.
constexpr const char* kLowSunPattern = "F3 0F 10 0D ?? ?? ?? ?? 0F 29 86 20 08 00 00 F3 0F 10 44 24 44";
constexpr size_t kLowSunLen = 8;
uintptr_t g_lowSunSite = 0, g_lowSunResume = 0, g_lowSunConst = 0;
BYTE g_lowSunGame[kLowSunLen] = {};
std::atomic<bool> g_lowSunOn{false};
float g_lowSunDir[4] = {}, g_lowSunPut[4] = {}; // the game's vector and what was written over it
uintptr_t g_lowSunSky = 0;                      // the sky whose 0x7F0 holds g_lowSunPut (0 = none)
std::atomic<float> g_shadowLength{1.0f};        // Shadow length (low_sun.h Lengthen), day branch only; 1 = the game's light
uintptr_t g_lowSunLogSky = 0;
int g_lowSunLogHour = -1;
// Handover (low_sun.h Hand): sky thread writes, render thread (UploadDisc) and Night Lighting read
std::atomic<float> g_nightShare{-1.0f}, g_darkMix{0.0f};
std::atomic<bool> g_handover{false};
// The flip log (sky thread): the last frame's branch (-1 unknown), its light and the game's colour where the fade began
uintptr_t g_flipSky = 0;
int g_flipBranch = -1;
float g_flipLight[4] = {}, g_flipShare = 1.0f, g_fadeLum = -1.0f;

std::string Clock(float hour) {
    const int minutes = std::isfinite(hour) ? static_cast<int>(std::fmod(std::max(hour, 0.0f), 24.0f) * 60.0f) : -1;
    return minutes >= 0 ? std::format("{:02}:{:02}", minutes / 60, minutes % 60) : std::string("?");
}

// The dawn / dusk data the floor was set without: once per world, then at most once per game hour while the game's
// light is under the floor
void LogLowSun(uintptr_t sky, float hour, float before, float after, float lum) {
    const int band = std::isfinite(hour) ? static_cast<int>(std::floor(hour)) : -2;
    if (sky == g_lowSunLogSky && band == g_lowSunLogHour) return;
    g_lowSunLogSky = sky, g_lowSunLogHour = band;
    LOG_INFO(std::format("[SunShadows] Low sun ({}): light {:.1f} -> {:.1f} deg, game colour lum {:.3f} (floor x{:.2f})", Clock(hour), before, after, lum,
                         LowSun::FloorWeight(lum)));
}

// One line per crossing of the game's dawn / dusk edge: the light on each side, the game's colour at the edge and where the
// fade began (the two facts the handover's fade was set without), and the edges (Seasons moves them)
void LogFlip(float hour, float dawn, float dusk, bool hand, const float from[4], const float to[4], float lum, float nightLevel) {
    const auto az = [](const float v[4]) { return std::atan2(v[2], v[0]) * 57.2957795f; };
    LOG_INFO(std::format("[SunShadows] Day/night flip ({}): light {:.1f} deg az {:.0f} -> {:.1f} deg az {:.0f}, game colour lum {:.3f} at the edge, {} at fade start, "
                         "night level {:.2f}, edges {} / {}{}",
                         Clock(hour), LowSun::ElevationDeg(from), az(from), LowSun::ElevationDeg(to), az(to), lum,
                         g_fadeLum >= 0.0f ? std::format("{:.3f}", g_fadeLum) : std::string("?"), nightLevel, Clock(dawn), Clock(dusk),
                         hand ? "" : " (no handover: the game's flip)"));
}

// sky: esi; next820: the value the game writes to sky+0x820 next (sky+0x6B0 on the day branch, 0x6C0 on the night one);
// hour: the clock the branch test read ([esp+1Ch] at 0x00C15053)
void __cdecl HoldLowSun(uint8_t* sky, const float* next820, const float* hour) {
    if (!g_lowSunOn.load(std::memory_order_relaxed)) return;
    __try {
        float* d = reinterpret_cast<float*>(sky + 0x7F0);
        float* col = reinterpret_cast<float*>(sky + 0x800);
        const float lum = LowSun::Lum(col), before = LowSun::ElevationDeg(d);
        const bool day = std::memcmp(next820, sky + 0x6B0, 16) == 0, night = std::memcmp(next820, sky + 0x6C0, 16) == 0;
        const auto at = [sky](int o) { return *reinterpret_cast<const float*>(sky + o); };
        // the edges as the game's test (0x00C15062) adds them: sunrise 0x974, sunset 0x978 (Seasons; 0 without)
        const float dawn = at(0x974) + at(0x9C4) - at(0x9D0), dusk = at(0x990) + at(0x9D0) + at(0x9C0) + at(0x978);
        // a capture (0x00C15E00: photo, thumbnail) built 0x800 from its own hour in 0x884 while the branch read the live clock;
        // > 0 is the game's own test (0x00C11992), 0x00C15E40 puts back -1
        const bool capture = at(0x884) > 0.0f;
        LowSun::Handover h;
        const bool hand = DevSwitches::TwilightHandover() && !capture && day != night && LowSun::Hand(*hour, dawn, dusk, night, h);
        if (hand) {
            for (int i = 0; i < 3; i++) col[i] *= h.share; // w kept; the game rewrites 0x800 every frame (0x00C14B28)
            g_nightShare = h.night ? h.share : 0.0f, g_darkMix = h.darkMix;
            if (sky != reinterpret_cast<uint8_t*>(g_flipSky) || (h.share < 1.0f && g_flipShare >= 1.0f)) g_fadeLum = lum;
        } else {
            g_nightShare = -1.0f;
        }
        g_handover = hand;
        // Shadow length lowers the day light before the floor; the moon (night branch) keeps the game's
        float len[4];
        const bool lengthen = day && !night && LowSun::Lengthen(d, g_shadowLength.load(std::memory_order_relaxed), len);
        float out[4];
        bool put = LowSun::Floor(lengthen ? len : d, hand ? LowSun::HandWeight(lum, h.share) : LowSun::FloorWeight(lum), out);
        if (!put && lengthen) std::memcpy(out, len, sizeof(out)), put = true;
        if (before < LowSun::kFloorDeg) {
            const uintptr_t lightMgr = *reinterpret_cast<const uintptr_t*>(sky + 0x1F4);
            LogLowSun(reinterpret_cast<uintptr_t>(sky), lightMgr ? *reinterpret_cast<const float*>(lightMgr + 0xB4) : NAN, before,
                      put ? LowSun::ElevationDeg(out) : before, lum);
        }
        if (!capture) { // the flip log follows the live sky only
            const float* now = put ? out : d;
            const int branch = day != night ? (night ? 1 : 0) : -1;
            if (sky == reinterpret_cast<uint8_t*>(g_flipSky) && branch >= 0 && g_flipBranch >= 0 && branch != g_flipBranch)
                LogFlip(*hour, dawn, dusk, hand, g_flipLight, now, lum, NightLevel::SmoothLevel(at(0x780)));
            g_flipSky = reinterpret_cast<uintptr_t>(sky), g_flipBranch = branch, g_flipShare = hand ? h.share : 1.0f;
            std::memcpy(g_flipLight, now, sizeof(g_flipLight));
        }
        if (!put) {
            g_lowSunSky = 0;
            return;
        }
        std::memcpy(g_lowSunDir, d, sizeof(g_lowSunDir));
        std::memcpy(d, out, sizeof(out));
        std::memcpy(g_lowSunPut, out, sizeof(out));
        g_lowSunSky = reinterpret_cast<uintptr_t>(sky);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_lowSunSky = 0;
        g_handover = false, g_nightShare = -1.0f;
    }
}
// Every register and xmm0..7 kept (xmm0 is the 0x820 value written next); the replayed movss loads xmm1 from the game's k
__declspec(naked) void LowSunThunk() {
    __asm {
        pushfd
        pushad
        sub esp, 0x80
        movups xmmword ptr [esp], xmm0
        movups xmmword ptr [esp + 0x10], xmm1
        movups xmmword ptr [esp + 0x20], xmm2
        movups xmmword ptr [esp + 0x30], xmm3
        movups xmmword ptr [esp + 0x40], xmm4
        movups xmmword ptr [esp + 0x50], xmm5
        movups xmmword ptr [esp + 0x60], xmm6
        movups xmmword ptr [esp + 0x70], xmm7
        lea eax, [esp + 0xC0] // the game's [esp+1Ch]: the hour its branch test read
        push eax
        lea eax, [esp + 4] // the saved xmm0: the next sky+0x820
        push eax
        push esi
        call HoldLowSun
        add esp, 12
        movups xmm0, xmmword ptr [esp]
        movups xmm1, xmmword ptr [esp + 0x10]
        movups xmm2, xmmword ptr [esp + 0x20]
        movups xmm3, xmmword ptr [esp + 0x30]
        movups xmm4, xmmword ptr [esp + 0x40]
        movups xmm5, xmmword ptr [esp + 0x50]
        movups xmm6, xmmword ptr [esp + 0x60]
        movups xmm7, xmmword ptr [esp + 0x70]
        add esp, 0x80
        popad
        popfd
        push eax
        mov eax, g_lowSunConst
        movss xmm1, dword ptr [eax]
        pop eax
        jmp g_lowSunResume
    }
}

// Hair shadows. The game leaves Sim hair out of the shadow map twice: the CAS builder clears the hair drawables' "casts
// shadow" bit (drawable+0xC0 bit 0x40, 0x005C9747 for the SimHair / SimAlphaBlended shaders) and no SimHair material
// variant has the shadow-technique flag (variant+0x18 & 0x400) the shadow pass asks for (0x006F4B50). Apex lets the
// drawables of the variants it patched through the pass's bit test (0x006F673C) and gives the opaque SimHair variants a
// shadow technique: the alpha-tested caster the game has for fading Sims (simskin SimShadow, VS 80/82 + PS 81, texkill
// on the hair's own OverlayTexture alpha) or, without it, hair's own depth-only SimShadow (the mesh's solid shape)
// 0x006F673A: the shadow pass's per-drawable test (mov ecx, esi; call 0x0068EE50 = byte [drawable+0xC0] bit 6)
constexpr const char* kHairGatePattern = "8B CE E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 8D 4C 24 28 51 8D 7C 24 30 E8";
constexpr size_t kHairGateCall = 2;
// 0x0079A387: mov ecx, [effect manager]; push 0; push 0; push hash; call lookup (0x0079B790, thiscall: hash, key, fallback)
constexpr const char* kVariantLookupPattern = "8B 0D ?? ?? ?? ?? 6A 00 6A 00 50 E8 ?? ?? ?? ?? 89 46 2C";
// 0x0079A3A6: push hash; call the technique index lookup (0x0079A330, thiscall on a variant: hash; 0xFFFFFFFF if none)
constexpr const char* kTechLookupPattern = "8B 46 20 85 C0 74 ?? 50 E8 ?? ?? ?? ?? 89 46 30";
constexpr DWORD kSimHair = 0x84FD7152, kSimSkin = 0x548394B9, kSimShadow = 0xCC4D4EDA; // FNV-1 of the lowercased names
constexpr DWORD kShadowFlag = 0x400;
using GateFn = bool(__fastcall*)(void* drawable, void* unused);
using LookupFn = uint8_t*(__fastcall*)(void* manager, void* unused, DWORD hash, DWORD key, DWORD fallback);
using TechFn = DWORD(__fastcall*)(void* variant, void* unused, DWORD hash);
uintptr_t g_hairGateSite = 0, g_hairGateGame = 0, g_effectManagerPtr = 0;
LookupFn g_variantLookup = nullptr;
TechFn g_techLookup = nullptr;
std::atomic<bool> g_hairWanted{false};
bool g_hairStrands = true; // developer A/B: the alpha-tested caster (else hair's own solid one)
struct HairVariant { uint8_t* v; DWORD flags, hash, holder, index; };
std::vector<HairVariant> g_hairPatched; // render thread only (the shadow pass and Present)
bool g_hairApplied = false;
uint32_t g_hairStrandCount = 0;

bool __fastcall HairShadowGate(void* drawable, void* unused) {
    if (reinterpret_cast<GateFn>(g_hairGateGame)(drawable, unused)) return true;
    if (g_hairPatched.empty()) return false;
    const uint8_t* mat = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(drawable) + 0x2C); // 0x0068ECF0
    const uint8_t* v = mat ? *reinterpret_cast<uint8_t* const*>(mat + 0x40) : nullptr;                // 0x008AB2B0
    for (const HairVariant& h : g_hairPatched)
        if (h.v == v) return true;
    return false;
}

// Render thread (Present): the opaque SimHair variants (OPT_HAIR_ALPHABLEND = (key / 48) % 2 = 0; key radix of the
// precomp: normal map 1, morph 2, vertex data 4, interior 8, shadow map type 16 (3), hair alpha blend 48, fade 96 (4))
bool PatchHairVariants() { // false: the materials could not be read (what was patched until then stays listed)
    __try {
        uint8_t* mgr = g_effectManagerPtr ? *reinterpret_cast<uint8_t**>(g_effectManagerPtr) : nullptr;
        if (!mgr || !g_variantLookup || !g_techLookup) return false;
        uint8_t* casters[2] = {}; // simskin's alpha-tested SimShadow holders (fade 3, then 4; shadow map type 1), by morph
        DWORD casterTech[2] = {0xFFFFFFFF, 0xFFFFFFFF};
        for (DWORD morph = 0; morph < 2 && g_hairStrands; morph++)
            for (DWORD key : {24624u + morph, 24640u + morph})
                if (uint8_t* h = g_variantLookup(mgr, nullptr, kSimSkin, key, 0)) {
                    const DWORD t = g_techLookup(h, nullptr, kSimShadow);
                    if (t < 0xFF) { casters[morph] = h, casterTech[morph] = t; break; }
                }
        g_hairStrandCount = 0;
        for (DWORD key = 0; key < 384; key++) {
            if ((key / 48) % 2) continue; // the blended fringe clone stays out (no hair drawn twice)
            uint8_t* v = g_variantLookup(mgr, nullptr, kSimHair, key, 0);
            if (!v) continue;
            const DWORD own = g_techLookup(v, nullptr, kSimShadow);
            if (own >= 0xFF) continue;
            DWORD& flags = *reinterpret_cast<DWORD*>(v + 0x18);
            HairVariant saved{v, flags, *reinterpret_cast<DWORD*>(v + 0x20), *reinterpret_cast<DWORD*>(v + 0x2C), *reinterpret_cast<DWORD*>(v + 0x30)};
            const DWORD morph = (key / 2) % 2;
            if (casters[morph]) {
                *reinterpret_cast<uint8_t**>(v + 0x2C) = casters[morph];
                *reinterpret_cast<DWORD*>(v + 0x30) = casterTech[morph];
                g_hairStrandCount++;
            } else {
                *reinterpret_cast<uint8_t**>(v + 0x2C) = v;
                *reinterpret_cast<DWORD*>(v + 0x30) = own;
            }
            *reinterpret_cast<DWORD*>(v + 0x20) = kSimShadow; // a later resolve would land on SimShadow, never the colour pass
            flags |= kShadowFlag;                              // last: the getter never sees a half-built entry
            g_hairPatched.push_back(saved);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

void RestoreHairVariants() {
    __try {
        for (auto it = g_hairPatched.rbegin(); it != g_hairPatched.rend(); ++it) {
            const HairVariant& h = *it;
            *reinterpret_cast<DWORD*>(h.v + 0x18) = h.flags; // first: the shadow pass stops asking
            *reinterpret_cast<DWORD*>(h.v + 0x20) = h.hash;
            *reinterpret_cast<DWORD*>(h.v + 0x2C) = h.holder;
            *reinterpret_cast<DWORD*>(h.v + 0x30) = h.index;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_hairPatched.clear();
}

void ApplyHair() {
    const bool want = g_hairWanted.load() && g_hairGateSite;
    if (want == g_hairApplied) return;
    if (want) {
        static ULONGLONG s_nextTry = 0; // the effect manager may not hold the hair materials yet (startup): try every 2 s
        const ULONGLONG now = GetTickCount64();
        if (now < s_nextTry) return;
        s_nextTry = now + 2000;
        if (!PatchHairVariants() || g_hairPatched.empty()) {
            RestoreHairVariants(); // a partial list goes back; g_hairApplied stays false, so it is tried again
            static bool s_warned = false;
            if (!std::exchange(s_warned, true)) LOG_WARNING("[SunShadows] Hair shadows: no hair material found yet; trying again");
            return;
        }
        LOG_INFO(std::format("[SunShadows] Hair shadows on: {} hair materials ({} with strand cut-outs, the rest solid)", g_hairPatched.size(), g_hairStrandCount));
    } else {
        RestoreHairVariants();
        LOG_INFO("[SunShadows] Hair shadows off: the game's hair");
    }
    g_hairApplied = want;
}

// Tree shadows on plants. The sun shadow pass (0x006EC0C0, esi = the render manager) ends with renderer = 0x00712BD0()
// (mov eax, [0x0115B488]; ret) and renderer->vtable[2](shadow drawlist + 0x120, ctx) (0x007135B0, thiscall, ret 8): the
// SpeedTree list, the bit-0x10 bucket's 8-byte entries whose first dword points at a gather record {drawable, sub-item}.
// A tree draws its shadow geometry for sub-item 0 only (0x00710C95) and the game leaves shrub and cover models out
// (+0x537, 0x00710C01). Apex retargets the getter's call: the thunk keeps the manager and hands back a stand-in whose
// vtable[2] draws the game's list, then the trees TreeCasters::Select picks (tree_casters.h) from the shadow list and the
// camera drawlist ([manager+0x10] + 0x120, gathered and sorted earlier in the frame by 0x006F1B00 and drawn by the game
// after this pass), each from Apex's own record {drawable, 0}: the list draw reads only the record (drawable, then its
// vtable+0x18 with the sub-item, 0x00714079); the entry's second dword is never read.
// 0x006EC4DF: push ecx; push eax; push edx; mov ecx, esi; call 0x006EAB10; call 0x00712BD0; test eax, eax; je; ...; call edx
constexpr const char* kTreePassPattern = "51 50 52 8B CE E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 85 C0 74 13 8B 10 8B 52 08 8D 4C 24 34 51 8B 4C 24 2C 51 8B C8 FF D2";
constexpr size_t kTreePassCall = 10;
constexpr uint32_t kTreeList = 0x120, kCameraDrawlist = 0x10;
using TreeDrawFn = void(__fastcall*)(void* renderer, void* unused, const void* list, void* ctx);
struct GameVec { const uint32_t* begin; const uint32_t* end; const uint32_t* cap; };
struct TreeProxy { void* const* vtable; };
uintptr_t g_treeSite = 0, g_treeGetter = 0;
uint8_t* g_treeManager = nullptr; // render thread: the pass's esi at the getter's call
void* g_treeRenderer = nullptr;
uintptr_t g_paramStore = 0; // the renderer's parameter store (Shadows on trees, below)
std::atomic<bool> g_treeWanted{false}, g_treeLogPending{false};
std::atomic<long> g_treesAdded{0}; // (status) trees added in the last pass
// render thread: this pass's lists as read, the picked trees, their records {drawable, 0} and the entries pointing at them
std::vector<TreeCasters::Entry> g_treeSun, g_treeCam;
std::vector<uintptr_t> g_treePick;
std::vector<uint32_t> g_treeRecs, g_treeExtra;
TreeCasters::History g_treeHistory;
uint32_t g_treePass = 0;
struct TreeWindow { ULONGLONG since = 0; long passes = 0; size_t minAdded = ~size_t(0), maxAdded = 0; }; // (development log)
TreeWindow g_treeWindow;

// Bush shadows. Slot 6 skips drawables with +0x537 set (model +0x17C type 2 shrub or 3 cover, 0x007121FC) in the shadow
// pass only: 0x00710BFD test al, 8; je; 0x00710C01 cmp [esi+0x537], dl; jne 0x00711F8B; 0x00710C0D lea ebx, [esi+0x320]
// (the shadow LOD block, drawn with the tree set's alpha-tested caster techniques, the same for every tree type). Start
// retargets only the jne's rel32 (one 4-byte write, threads suspended) to BushCasterStub, once; the switch is a flag.
constexpr const char* kBushSkipPattern = "A8 08 74 24 38 96 37 05 00 00 0F 85 ?? ?? ?? ?? 8D 9E 20 03 00 00";
constexpr size_t kBushRel = 12, kBushDraw = 16; // the jne's rel32 and the fall-through, from the pattern
constexpr uint32_t kTreeModel = 0x4B0, kTreeType = 0x17C; // also written as literals in BushCasterStub
uintptr_t g_bushSite = 0, g_bushSkip = 0, g_bushDraw = 0; // the rel32's address, the game's jne target, the fall-through
volatile uint8_t g_bushGate = 0;                          // Bush shadows on (read by the stub)
volatile long g_bushDrawn = 0, g_coverSkipped = 0;        // the stub's counts while on, read and reset by the world's log
std::atomic<bool> g_bushLogPending{false};
std::atomic<ULONGLONG> g_bushSince{0}; // tick the world (or the switch) came on; ~0 once logged

// Reached only for +0x537 drawables in the shadow pass. Off: the game's compare and skip, flags as the game left them.
// A shrub (type 2): the game's fall-through with the flags of an equal compare. Everything else stays skipped.
__declspec(naked) void BushCasterStub() {
    __asm {
        cmp g_bushGate, 0
        je skip
        push eax
        mov eax, [esi + 0x4B0]
        test eax, eax
        jz other
        mov eax, [eax + 0x17C]
        cmp eax, 2
        je shrub
        cmp eax, 3
        jne other
        lock inc g_coverSkipped
    other:
        pop eax
    skip:
        cmp byte ptr [esi + 0x537], dl
        jmp g_bushSkip
    shrub:
        lock inc g_bushDrawn
        pop eax
        cmp dl, dl
        jmp g_bushDraw
    }
}

// The sun list's and camera list's sub-item-0 drawables of model type 2 and 3, and the first models of each (log only)
struct BushCount { size_t sun[2], camera[2]; uintptr_t models[2][3]; uint32_t sampled[2]; };
bool CountBushes(const GameVec* list, const GameVec* camera, BushCount* c) {
    *c = {};
    __try {
        for (int l = 0; l < 2; l++) {
            const GameVec* v = l ? camera : list;
            if (!v) continue;
            for (const uint32_t* e = v->begin; e && e < v->end; e += 2) {
                const uint32_t* rec = reinterpret_cast<const uint32_t*>(e[0]);
                if (!rec || rec[1] != 0 || !*reinterpret_cast<const uint8_t*>(rec[0] + 0x537)) continue;
                const uintptr_t model = *reinterpret_cast<const uintptr_t*>(rec[0] + kTreeModel);
                const uint32_t type = model ? *reinterpret_cast<const uint32_t*>(model + kTreeType) : 0;
                if (type != 2 && type != 3) continue;
                const uint32_t t = type - 2;
                (l ? c->camera : c->sun)[t]++;
                if (c->sampled[t] < 3 && std::find(c->models[t], c->models[t] + c->sampled[t], model) == c->models[t] + c->sampled[t])
                    c->models[t][c->sampled[t]++] = model;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Render thread, in the sun pass: the stub's counts since the world came, and this pass's lists (model names are not
// reachable from the drawable: the model's address stands in)
void LogBushes(const GameVec* list, const GameVec* camera) {
    BushCount c;
    const bool read = CountBushes(list, camera, &c);
    auto models = [&](uint32_t t) {
        std::string s;
        for (uint32_t i = 0; i < c.sampled[t]; i++) s += std::format("{}{:#010x}", i ? ", " : "", c.models[t][i]);
        return s.empty() ? std::string("none") : s;
    };
    LOG_INFO(std::format("[SunShadows] Bush shadows: {} shrub casts let through and {} cover casts skipped in the last half minute; this pass the sun list holds {} shrubs "
                         "and {} cover, the camera's {} and {}; shrub models (type 2) {}; cover models (type 3) {}{}",
                         InterlockedExchange(&g_bushDrawn, 0), InterlockedExchange(&g_coverSkipped, 0), c.sun[0], c.sun[1], c.camera[0], c.camera[1], models(0),
                         models(1), read ? "" : " (a list could not be read)"));
}

// Present (render thread): once per world, half a minute after it came (or after the switch came on)
void LogBushesOnce() {
    if (!g_bushGate || !WorldSession::WorldActive()) {
        g_bushSince = 0;
        g_bushLogPending = false;
        return;
    }
    const ULONGLONG now = GetTickCount64(), since = g_bushSince.load();
    if (since == ~0ull) return;
    if (!since) {
        InterlockedExchange(&g_bushDrawn, 0), InterlockedExchange(&g_coverSkipped, 0);
        g_bushSince = now;
    } else if (now - since >= 30000) {
        g_bushSince = ~0ull;
        g_bushLogPending = true;
    }
}

// shortcut: entries are read under SEH (the game owns them); a list that faults adds nothing that pass
bool ReadTrees(const GameVec* v, std::vector<TreeCasters::Entry>& out) {
    __try {
        for (const uint32_t* e = v ? v->begin : nullptr; e && e < v->end; e += 2) {
            const uint32_t* rec = reinterpret_cast<const uint32_t*>(e[0]);
            // tree slot 6 (0x00710C01) draws nothing in the shadow pass when +0x537 is set (shrubs, cover models)
            if (rec) out.push_back({rec[0], rec[1], *reinterpret_cast<const uint8_t*>(rec[0] + 0x537) == 0});
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Bush shadows: a shrub's leaf cards face the light when they cast and the camera when they receive, so they do not line
// up (the large trees' own shadow needed 0.8 m on leaves for the same). Shrubs cast this much deeper: enough for a leaf
// card's half width, small enough that the ground under a shrub keeps nearly all of its shadow
constexpr float kShrubBiasMetres = 0.3f;
std::vector<uint32_t> g_listRest, g_listShrubs; // render thread: the game's list split while Bush shadows is on

bool SplitShrubs(const GameVec* list) {
    __try {
        g_listRest.clear(), g_listShrubs.clear();
        for (const uint32_t* e = list->begin; e && e < list->end; e += 2) {
            const uint32_t* rec = reinterpret_cast<const uint32_t*>(e[0]);
            bool shrub = false;
            if (rec && rec[1] == 0 && *reinterpret_cast<const uint8_t*>(rec[0] + 0x537)) {
                const uintptr_t model = *reinterpret_cast<const uintptr_t*>(rec[0] + kTreeModel);
                shrub = model && *reinterpret_cast<const uint32_t*>(model + kTreeType) == 2;
            }
            std::vector<uint32_t>& to = shrub ? g_listShrubs : g_listRest;
            to.push_back(e[0]), to.push_back(e[1]);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadLightMatrix(float* out); // below, with Shadows on trees

// The game's list. Bush shadows on and the light matrix's layout known (lot_light_bridge, from a shadowed bush draw): the
// shrubs last, with kShrubBiasMetres of depth bias in the map's depth units (the light matrix's depth row) on top of the
// device's bias after the rest; that bias goes back only if the shrubs' draw left ours (else the game set its own, which
// its state cache may hold). Anything unread draws the game's list unchanged
void DrawGameList(TreeDrawFn draw, void* r, const GameVec* list, void* ctx) {
    IDirect3DDevice9* dev = g_bushGate ? ApexD3D::Device() : nullptr;
    const int layout = dev ? LotLightBridge::LightMatrixLayout() : 0;
    float m[16];
    if (!layout || !g_paramStore || !g_treeManager || !ReadLightMatrix(m) || !SplitShrubs(list) || g_listShrubs.empty()) return draw(r, nullptr, list, ctx);
    const auto part = [&](const std::vector<uint32_t>& v) {
        const GameVec g{v.data(), v.data() + v.size(), v.data() + v.size()};
        if (!v.empty()) draw(r, nullptr, &g, ctx);
    };
    part(g_listRest);
    const bool t = layout == 2;
    const float x = t ? m[2] : m[8], y = t ? m[6] : m[9], z = m[10];
    DWORD old = 0, bits = 0, now = 0;
    float bias;
    if (FAILED(dev->GetRenderState(D3DRS_DEPTHBIAS, &old))) return part(g_listShrubs);
    std::memcpy(&bias, &old, sizeof(bias));
    bias += kShrubBiasMetres * std::sqrt(x * x + y * y + z * z);
    if (!std::isfinite(bias)) return part(g_listShrubs);
    std::memcpy(&bits, &bias, sizeof(bits));
    dev->SetRenderState(D3DRS_DEPTHBIAS, bits);
    part(g_listShrubs);
    if (SUCCEEDED(dev->GetRenderState(D3DRS_DEPTHBIAS, &now)) && now == bits) dev->SetRenderState(D3DRS_DEPTHBIAS, old);
}

// (development builds) every 30 s while Tree shadows on plants is on: the last pass's picks and the window's range of
// added trees, which jumps when the set pops
void LogTreeWindow(const TreeCasters::Counts& c, bool read) {
    TreeWindow& w = g_treeWindow;
    const ULONGLONG now = GetTickCount64();
    if (!w.since) w.since = now;
    ++w.passes, w.minAdded = (std::min)(w.minAdded, c.Added()), w.maxAdded = (std::max)(w.maxAdded, c.Added());
    if (now - w.since < 30000) return;
    LOG_INFO(std::format("[SunShadows] Tree shadows on plants, {} passes: {} to {} trees added; last pass {} held at full detail, {} added from the sun list's "
                         "shadow LOD, {} of the camera's {}, {} kept from the last {} passes{}",
                         w.passes, w.minAdded, w.maxAdded, c.held, c.sunLod, c.camera, c.inCamera, c.kept, TreeCasters::kHoldPasses,
                         read ? "" : " (a list could not be read)"));
    w = TreeWindow{};
}

void __fastcall TreeShadowDraw(TreeProxy*, void*, const GameVec* list, void* ctx) {
    void* r = g_treeRenderer;
    const TreeDrawFn draw = (*reinterpret_cast<TreeDrawFn* const*>(r))[2];
    DrawGameList(draw, r, list, ctx);
    ++g_treePass; // also while off, so a hold never outlives a pause
    const bool bushLog = g_bushLogPending.exchange(false);
    if (!bushLog && !g_treeWanted.load(std::memory_order_relaxed)) return;
    const GameVec* camera = g_treeManager ? reinterpret_cast<const GameVec*>(*reinterpret_cast<uint8_t* const*>(g_treeManager + kCameraDrawlist) + kTreeList) : nullptr;
    if (camera && reinterpret_cast<uintptr_t>(camera) <= kTreeList) camera = nullptr;
    if (bushLog) LogBushes(list, camera);
    if (!g_treeWanted.load(std::memory_order_relaxed)) return;
    g_treeSun.clear(), g_treeCam.clear();
    const bool read = ReadTrees(list, g_treeSun) && (camera == list || ReadTrees(camera, g_treeCam));
    if (!read) g_treeSun.clear(), g_treeCam.clear(); // a faulted list adds nothing; the hold ends with it (not alive)
    const TreeCasters::Counts c = TreeCasters::Select(g_treeSun, g_treeCam, g_treeHistory, g_treePass, g_treePick);
    g_treeRecs.clear(), g_treeExtra.clear();
    for (uintptr_t d : g_treePick) g_treeRecs.push_back(static_cast<uint32_t>(d)), g_treeRecs.push_back(0);
    for (size_t i = 0; i < g_treeRecs.size(); i += 2) g_treeExtra.push_back(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_treeRecs[i]))), g_treeExtra.push_back(0);
    if (!g_treeExtra.empty()) {
        const GameVec extra{g_treeExtra.data(), g_treeExtra.data() + g_treeExtra.size(), g_treeExtra.data() + g_treeExtra.size()};
        draw(r, nullptr, &extra, ctx);
    }
    g_treesAdded.store(static_cast<long>(c.Added()), std::memory_order_relaxed);
    if (g_treeLogPending.exchange(false)) {
        g_treeWindow = TreeWindow{}; // the dev window starts again after a pause
        LOG_INFO(std::format("[SunShadows] Tree shadows on plants: the sun shadow pass held {} full-detail trees; {} added as casters this pass ({} from the sun list's "
                             "shadow LOD, {} of the camera's {}){}",
                             c.held, c.Added(), c.sunLod, c.camera, c.inCamera, read ? "" : " (a list could not be read)"));
    }
    if constexpr (kDevToolsBuild) LogTreeWindow(c, read);
}

// Shadows on trees: the light matrix the game binds as WorldToLightSpaceMatrix (FNV-1 0xAA088051) for its shadowed shaders.
// The renderer's parameter store ([0x011D7530] on Steam 1.67.2) holds 16-byte entries at [store+4] (count [store+8]) whose
// +0xC is the value's address; the pass reads the matrix's handle at [manager+0x204] (0x006EC24E). Both found by pattern.
// 0x006EC0E8 (the sun shadow pass): mov ecx, [eax+12Ch]; mov edi, [store]; mov edx, [esi+224h]
constexpr const char* kParamStorePattern = "8B 88 2C 01 00 00 8B 3D ?? ?? ?? ?? 8B 96 24 02 00 00";
constexpr size_t kParamStoreOperand = 8;
// 0x006EC24E: mov eax, [esi+204h]; cmp eax, [edi+8]; jae; shl eax, 4; add eax, [edi+4]; lea edx, [esi+40h]
constexpr const char* kLightHandlePattern = "8B 86 04 02 00 00 3B 47 08 73 17 C1 E0 04 03 47 04 8D 56 40";
constexpr uint32_t kLightMatrixHandle = 0x204;
std::atomic<bool> g_treeReceive{false};

bool ReadLightMatrix(float* out) {
    __try {
        const uint8_t* store = *reinterpret_cast<uint8_t* const*>(g_paramStore);
        const uint32_t h = *reinterpret_cast<const uint32_t*>(g_treeManager + kLightMatrixHandle);
        if (!store || h >= *reinterpret_cast<const uint32_t*>(store + 8)) return false;
        const float* v = *reinterpret_cast<const float* const*>(*reinterpret_cast<uint8_t* const*>(store + 4) + h * 16 + 0xC);
        if (!v) return false;
        std::memcpy(out, v, 64);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    for (int i = 0; i < 16; i++)
        if (!std::isfinite(out[i])) return false;
    return true;
}

void* const g_treeProxyVtable[3] = {nullptr, nullptr, reinterpret_cast<void*>(&TreeShadowDraw)};
TreeProxy g_treeProxy{g_treeProxyVtable};

// Called in place of the getter: eax = the stand-in (or 0, as the game's, when there is no tree renderer)
__declspec(naked) void TreeRendererThunk() {
    __asm {
        mov g_treeManager, esi
        call g_treeGetter
        test eax, eax
        jz done
        mov g_treeRenderer, eax
        lea eax, g_treeProxy
    done:
        ret
    }
}

// Lamp mesh shadows, M0 (development builds, lamp_shadow_probe; measures only). The frame 0x006F3F90 calls the sun caster
// pass as `mov ecx, esi; call 0x006EC0C0`; the call goes through SunPassProbe, which times it and counts the shadow
// drawlist's object records (+0x150) and tree entries (+0x120). The pass draws only while byte [manager+0x28E] is set.
// 0x006F402F: push 0; call edx; mov ecx, esi; call 0x006EC0C0; mov ecx, esi; call 0x006EC840; mov ecx, esi; call
constexpr const char* kSunPassPattern = "6A 00 FF D2 8B CE E8 ?? ?? ?? ?? 8B CE E8 ?? ?? ?? ?? 8B CE E8";
constexpr size_t kSunPassCall = 6;
constexpr uint32_t kShadowDrawlist = 0x14, kShadowOn = 0x28E, kObjectList = 0x150;
using SunPassFn = void(__fastcall*)(uint8_t* manager, void* edx);
uintptr_t g_probeSite = 0, g_sunPass = 0;
struct ProbeStats { long frames = 0, passes = 0, unread = 0; double ms = 0, maxMs = 0; long long objects = 0, trees = 0; LONGLONG since = 0; };
ProbeStats g_probe; // render thread

bool ReadPassState(const uint8_t* manager, bool* on, size_t* objects, size_t* trees) {
    __try {
        *on = manager[kShadowOn] != 0;
        const uint8_t* list = *reinterpret_cast<uint8_t* const*>(manager + kShadowDrawlist);
        const auto count = [](const void* v) { const GameVec* g = static_cast<const GameVec*>(v); return g->begin && g->end > g->begin ? static_cast<size_t>(g->end - g->begin) / 2 : 0; };
        *objects = list ? count(list + kObjectList) : 0, *trees = list ? count(list + kTreeList) : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall SunPassProbe(uint8_t* manager, void*) {
    bool on = false;
    size_t objects = 0, trees = 0;
    const bool read = ReadPassState(manager, &on, &objects, &trees); // the gather filled the list and set the flag before the pass
    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceCounter(&t0);
    reinterpret_cast<SunPassFn>(g_sunPass)(manager, nullptr);
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&freq);
    ProbeStats& p = g_probe;
    if (!p.since) p.since = t0.QuadPart;
    ++p.frames;
    if (!read) ++p.unread;
    else if (on) {
        const double ms = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
        ++p.passes, p.ms += ms, p.maxMs = (std::max)(p.maxMs, ms), p.objects += static_cast<long long>(objects), p.trees += static_cast<long long>(trees);
    }
    if (t1.QuadPart - p.since < 10 * freq.QuadPart) return;
    const double n = p.passes ? static_cast<double>(p.passes) : 1.0;
    LOG_INFO(std::format("[LampShadowProbe] {} frames: the sun caster pass drew in {} (mean {:.3f} ms, max {:.3f} ms), mean {:.0f} object records and {:.0f} tree entries a pass{}",
                         p.frames, p.passes, p.ms / n, p.maxMs, static_cast<double>(p.objects) / n, static_cast<double>(p.trees) / n,
                         p.unread ? std::format(", {} frames unread", p.unread) : std::string()));
    p = ProbeStats{};
}

// The side of the sun's shadow square, for a softness in metres. Read on the render thread inside the sun's fit only
uintptr_t g_fitTarget = 0, g_setWidthTarget = 0, g_fitReturn = 0;
DWORD g_inSunFit = 0; // the thread id inside the sun's fit (0 = none): the rain map's fit may run beside it on a job
float g_sideSeen = 0.0f;

__declspec(naked) void SunFitThunk() { // the caller's arguments stay in place: the fit gets them under a new return address
    __asm {
        push eax
        mov eax, dword ptr fs:[24h]
        mov g_inSunFit, eax
        pop eax
        pop g_fitReturn
        call g_fitTarget
        push g_fitReturn
        mov g_inSunFit, 0
        ret
    }
}

__declspec(naked) void SetWidthThunk() {
    __asm {
        push eax
        mov eax, dword ptr fs:[24h]
        cmp eax, g_inSunFit
        jne done
        mov eax, [esp + 8]
        mov g_sideSeen, eax
    done:
        pop eax
        jmp g_setWidthTarget
    }
}

float MapSize();
// The sun's square follows the camera in whole texels (shadow_square.h), so the shadows' edges do not change with every
// step it takes. The rain map's fit goes through the same call on another thread and passes untouched
using LookAtFn = void(__fastcall*)(void* camera, void* unused, const float* eye, const float* up, const float* centre);
uintptr_t g_lookTarget = 0;
ShadowSquare::State g_square; // written inside the sun's fit only
void __fastcall LookAtInTexels(void* camera, void*, const float* eye, const float* up, const float* centre) {
    const LookAtFn game = reinterpret_cast<LookAtFn>(g_lookTarget);
    if (g_inSunFit != GetCurrentThreadId()) return game(camera, nullptr, eye, up, centre);
    alignas(16) float e[4], c[4];
    std::memcpy(e, eye, sizeof e), std::memcpy(c, centre, sizeof c);
    ShadowSquare::Place(e, up, c, g_sideSeen / MapSize(), g_square);
    game(camera, nullptr, e, up, c);
}

// eax is free here (the law writes it before it reads it) and the flags are not live
__declspec(naked) void ReachFarThunk() {
    __asm {
        cmp g_reachEveryThread, 0
        jne scaled
        mov eax, dword ptr fs:[24h]
        cmp eax, g_inSunFit
        jne game
    scaled:
        fld g_farScaled
        jmp g_reachFarResume
    game:
        fld g_farGame
        jmp g_reachFarResume
    }
}

__declspec(naked) void ReachNearThunk() {
    __asm {
        cmp g_reachEveryThread, 0
        jne scaled
        mov eax, dword ptr fs:[24h]
        cmp eax, g_inSunFit
        jne game
    scaled:
        fld g_nearScaled
        jmp g_reachNearResume
    game:
        fld g_nearGame
        jmp g_reachNearResume
    }
}

std::atomic<int> g_wantSize{0}; // render thread: applied before a Present when it differs from g_appliedSize
int g_appliedSize = 0;
std::atomic<uint32_t> g_gameSize{0}; // the size the game's own option gives, while ours is in force
std::atomic<bool> g_presentHooked{false};
std::string g_status = "Off";

// Soft edges. Decided at the first pixel shader the game creates (Apex's features install before the device). Turning the
// feature on later (session 0) flips it to 1 and starts a new shader generation: the shaders made without the rewrite get
// it at their next bind (AtFirstBind), a few per frame. Off again keeps the rewrite (Softness 0% is the game's edge).
std::atomic<bool> g_softWanted{false};  // the feature is on (Install / Apply): Softness and Darkness then work live
std::atomic<int> g_softSession{-1};     // -1 not decided, 0 no, 1 the shaders are rewritten
std::atomic<float> g_softness{0.0f};    // 0..1; 0 = the game's edge
std::atomic<float> g_darkness{1.0f};    // 1 = the game's shadow
std::atomic<float> g_nightDarkness{1.0f}; // the same at night
std::atomic<float> g_capScale{1.0f};      // the radius cap's factor (Reach)
std::atomic<uint32_t> g_rewritten{0}, g_skipped{0}, g_bakedDarkened{0}, g_lampLifted{0}, g_glintsShadowed{0}, g_wallsWidened{0};
// shadow receivers left as the game's: another form of the shadow test (ps_3_0), and ps_2_0 ones; depth tests: shaders
// whose own depth test (a plain texld, add, cmp) was softened
std::atomic<uint32_t> g_otherForm{0}, g_ps2Left{0}, g_depthTests{0};
// game shaders that read s5 and were made before Apex's hooks (seen at their first bind), and those rewritten there
std::atomic<uint32_t> g_madeBefore{0}, g_madeBeforeRewritten{0};
// Body hair fix, decided at the first pixel shader after the settings load (Decide; Sim shaders are made once, at load). Its switch is
// Night Lighting's (Lighting > Game fixes > Sims) and works whether Sun Shadows is on or not.
std::atomic<int> g_bodyHairSession{-1}; // -1 not decided, 0 the game's, 1 fixed
std::atomic<uint32_t> g_bodyHairMasks{0}, g_eyeFloors{0};
// Natural Sim lighting (Lighting > Overview > Sims, Night Lighting's switch): the Sim skin rewrite
// (ShaderPatches::NaturalSimSkin) decided the same way; the indoor cube hue (lot_light_bridge) follows the
// switch live
std::atomic<int> g_naturalSession{-1};
std::atomic<uint32_t> g_naturalDesat{0}, g_naturalSpec{0};

struct Rewrite {
    std::vector<DWORD> game; // the game's own bytecode, for GetFunction
    std::vector<DWORD> held; // what the device holds for the shader: another shader at a reused address holds other code
};
std::mutex g_codeMutex;
std::unordered_map<IDirect3DPixelShader9*, Rewrite> g_original;
using GetFunctionFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DPixelShader9*, void*, UINT*);
void** g_vtable = nullptr;
GetFunctionFn g_getFunction = nullptr;

// The code the device holds for a shader, past the hook below
std::vector<DWORD> HeldCode(IDirect3DPixelShader9* ps) {
    const GetFunctionFn get = *reinterpret_cast<void***>(ps) == g_vtable ? g_getFunction : reinterpret_cast<GetFunctionFn>((*reinterpret_cast<void***>(ps))[4]);
    UINT size = 0;
    if (FAILED(get(ps, nullptr, &size)) || !size || size % sizeof(DWORD)) return {};
    std::vector<DWORD> code(size / sizeof(DWORD));
    if (FAILED(get(ps, code.data(), &size))) return {};
    return code;
}

// The entry of a rewritten shader, with g_codeMutex held; null when it has none. An entry outlives its shader (nothing tells
// when one is freed), and the device gives the address to a new one
const Rewrite* RewriteOf(IDirect3DPixelShader9* ps) {
    const auto it = g_original.find(ps);
    if (it == g_original.end()) return nullptr;
    if (HeldCode(ps) == it->second.held) return &it->second;
    g_original.erase(it);
    return nullptr;
}

// Other features read a shader's code to recognise and copy it: they get the game's code; their copies are rewritten in turn.
// Not while the device makes the shader: the RTX Remix bridge asks it for its size there and sends the server that many
// bytes. At a freed shader's address it was told that one's size, even for the same code made again (Lighting turned off
// and on): fewer bytes cut the shader (refused, or the renderer crashed on it), more read past its end
HRESULT STDMETHODCALLTYPE GetFunctionHook(IDirect3DPixelShader9* self, void* data, UINT* size) {
    if (!D3D9Hooks::CreatingPixelShader()) {
        std::lock_guard<std::mutex> lock(g_codeMutex);
        if (const Rewrite* r = RewriteOf(self)) {
            const UINT bytes = static_cast<UINT>(r->game.size() * sizeof(DWORD));
            if (!size) return D3DERR_INVALIDCALL;
            if (data) {
                if (*size < bytes) return D3DERR_INVALIDCALL;
                std::memcpy(data, r->game.data(), bytes);
            }
            *size = bytes;
            return D3D_OK;
        }
    }
    return g_getFunction(self, data, size);
}

size_t CodeLength(const DWORD* fn) { // in tokens, the end token included; 0 when it runs past 64 KB
    for (size_t i = 1; i < 16384;) {
        const DWORD tok = fn[i];
        if (tok == 0x0000FFFF) return i + 1;
        i += 1 + ((tok & 0xFFFF) == 0xFFFE ? (tok >> 16) & 0x7FFF : (tok >> 24) & 0xF);
    }
    return 0;
}

void HookGetFunction(IDirect3DPixelShader9* ps) { // the shader objects' vtable (one for all of them), once
    void** vt = *reinterpret_cast<void***>(ps);
    if (g_vtable == vt) return;
    if (g_vtable) { LOG_WARNING("[SunShadows] A pixel shader with another vtable: its GetFunction gives the rewritten code"); return; }
    DWORD old = 0;
    if (!VirtualProtect(&vt[4], sizeof(void*), PAGE_READWRITE, &old)) return;
    g_getFunction = reinterpret_cast<GetFunctionFn>(vt[4]);
    vt[4] = reinterpret_cast<void*>(&GetFunctionHook);
    VirtualProtect(&vt[4], sizeof(void*), old, &old);
    g_vtable = vt;
}

// D3D9 SM3 tokens
constexpr DWORD kTemp = 0, kInput = 1, kConst = 2, kSampler = 10, kOpMov = 0x01, kOpAdd = 0x02, kOpMad = 0x04, kOpTexld = 0x42;
constexpr DWORD kOpDp3 = 0x08, kOpDef = 0x51, kOpDcl = 0x1F, kOpMul = 0x05, kOpFrc = 0x13, kOpSincos = 0x25, kOpDsx = 0x5B, kOpDsy = 0x5C, kOpCrs = 0x21, kOpDp2Add = 0x5A,
               kOpCmp = 0x58, kOpRcp = 0x06, kOpMin = 0x0A, kOpMax = 0x0B, kMisc = 17, kSaturate = 0x00100000u, kNegate = 0x01000000u;
constexpr DWORD kSwzX = 0x00, kSwzY = 0x55, kSwzZ = 0xAA, kSwzW = 0xFF, kSwzXYZW = 0xE4, kSwzZWZW = 0xEE;
DWORD RegType(DWORD r) { return ((r >> 28) & 7) | (((r >> 11) & 3) << 3); }
DWORD RegNum(DWORD r) { return r & 0x7FF; }
DWORD Reg(DWORD type, DWORD num) { return 0x80000000u | ((type & 7) << 28) | (((type >> 3) & 3) << 11) | (num & 0x7FF); }
DWORD Dst(DWORD type, DWORD num, DWORD mask) { return Reg(type, num) | (mask << 16); }
DWORD Src(DWORD type, DWORD num, DWORD swz) { return Reg(type, num) | (swz << 16); }
DWORD Op(DWORD op, DWORD len) { return op | (len << 24); }

// The lanes a source reads for a destination mask
uint8_t LanesRead(DWORD src, DWORD mask, DWORD op = 0) {
    int wide = 0; // dot products, fetches and the like read their lanes whatever the mask
    switch (op) {
    case 0x08: case 0x24: case 0x16: case 0x17: case 0x18: case 0x21: wide = 3; break; // dp3, nrm, m3xN, crs
    case 0x09: case 0x42: case 0x5F: case 0x5D: case 0x14: case 0x15: wide = 4; break;
    case 0x5A: wide = 2; break;                                         // dp2add
    default: break;
    }
    uint8_t r = 0;
    for (int l = 0; l < 4; l++) if (wide ? l < wide : (mask & (1u << l))) r |= 1u << ((src >> (16 + 2 * l)) & 3);
    return r;
}

// The mins that meet the game's baked sun visibility with the faded shadow: min(X, lrp(edge, cOne, shadow)), X not derived
// from s5. Lanes are traced forward from the fetches (a source that reads a traced lane taints every lane its destination
// writes). Returned: the min's position, bit 31 set when the baked operand is the second source
std::vector<size_t> BakedMins(const DWORD* fn, size_t n, const std::vector<size_t>& fetches) {
    constexpr DWORD kOpLrp = 0x12;
    std::vector<size_t> found;
    uint8_t taint[32] = {};                 // per temp: lanes that carry the shadow
    uint8_t faded[32] = {};                 // per temp: lanes written by lrp(edge, const, shadow)
    auto lanesRead = [](DWORD src, DWORD mask, DWORD op = 0) { return LanesRead(src, mask, op); };
    auto isTemp = [](DWORD r) { return RegType(r) == kTemp && RegNum(r) < 32; };
    for (size_t i = 1; i < n - 1;) {
        const DWORD tok = fn[i];
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF;
        const size_t len = (tok >> 24) & 0xF;
        if (op == kOpDcl || op == kOpDef || op == 0x30 || op == 0x2F || len < 2) { i += 1 + len; continue; }
        const DWORD d = fn[i + 1], mask = (d >> 16) & 0xF;
        const bool fetch = std::find(fetches.begin(), fetches.end(), i) != fetches.end();
        bool tainted = fetch;
        for (size_t k = 2; k <= len && !fetch; k++)
            if (isTemp(fn[i + k]) && (taint[RegNum(fn[i + k])] & lanesRead(fn[i + k], mask, op))) tainted = true;
        if (op == kOpMin && len == 3 && isTemp(d) && !fetch) {
            for (int which = 0; which < 2; which++) {
                const DWORD f = fn[i + 2 + which], x = fn[i + 3 - which];
                const DWORD fs = (f >> 16) & 0xFF, xs = (x >> 16) & 0xFF;
                const bool fRep = fs == 0x00 || fs == 0x55 || fs == 0xAA || fs == 0xFF, xRep = xs == 0x00 || xs == 0x55 || xs == 0xAA || xs == 0xFF;
                if (isTemp(f) && fRep && !(f & 0x0F000000u) && (faded[RegNum(f)] & (1u << (fs & 3))) && isTemp(x) && xRep &&
                    !(x & 0x0F002000u) && !(taint[RegNum(x)] & (1u << (xs & 3)))) {
                    if (i > fetches.back()) found.push_back(i | (which == 0 ? size_t(1) << 31 : 0));
                    break;
                }
            }
        }
        if (isTemp(d)) {
            const DWORD r = RegNum(d);
            const bool isFaded = op == kOpLrp && len == 4 && RegType(fn[i + 3]) == kConst && isTemp(fn[i + 4]) &&
                                 (taint[RegNum(fn[i + 4])] & lanesRead(fn[i + 4], mask));
            taint[r] = static_cast<uint8_t>(tainted ? (taint[r] | mask) : (taint[r] & ~mask));
            faded[r] = static_cast<uint8_t>(isFaded ? (faded[r] | mask) : (faded[r] & ~mask));
        }
        i += 1 + len;
    }
    return found;
}

// Lamps lift the shadow at night, as the game's roads do (add_sat(shadow, 0.3 lum(lamp map))): on the rewritten code,
// mad rD.xyz, rA.c, c0, rL with rA.c = mul(shadow, N) and rL free of the shadow (terrain, lot grass, outdoor floors: the
// sun/moon colour c0 times shadow and N.L, plus the lamps) reads T.w = sat(shadow + dp3(rL, c222.z)) * N instead. c222.z
// is 0.3 x night, so by day the code gives the game's values. An operand the mul overwrites is kept in T.z just before it.
// Returned: the lifts made
size_t LiftUnderLamps(std::vector<DWORD>& o, DWORD T) {
    struct Cand { size_t mul; DWORD sh, n, save; }; // save: the overwritten operand (0: none)
    struct Hit { size_t mad; Cand c; };
    std::vector<std::pair<DWORD, Cand>> cand; // key: temp * 4 + lane of the mul's result
    std::vector<Hit> hits;
    uint8_t taint[32] = {};
    auto isTemp = [](DWORD r) { return RegType(r) == kTemp && RegNum(r) < 32; };
    auto rep = [](DWORD r) { const DWORD s = (r >> 16) & 0xFF; return (s == 0x00 || s == 0x55 || s == 0xAA || s == 0xFF) && !(r & 0x0F002000u); };
    auto lane = [](DWORD r) { return (r >> 16) & 3; };
    auto shadowed = [&](DWORD r) { return (taint[RegNum(r)] & (1u << lane(r))) != 0; };
    for (size_t i = 1; i < o.size();) {
        const DWORD tok = o[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF;
        const size_t len = (tok >> 24) & 0xF;
        if (op == kOpDcl || op == kOpDef || op == 0x30 || op == 0x2F || len < 2) { i += 1 + len; continue; }
        const DWORD d = o[i + 1], mask = (d >> 16) & 0xF;
        bool tainted = op == kOpTexld && len == 3 && RegType(o[i + 3]) == kSampler && RegNum(o[i + 3]) == 5;
        for (size_t k = 2; k <= len; k++)
            if (isTemp(o[i + k]) && (taint[RegNum(o[i + k])] & LanesRead(o[i + k], mask, op))) tainted = true;
        if (op == kOpMad && len == 4 && isTemp(d) && mask == 0x7 && isTemp(o[i + 2]) && rep(o[i + 2]) && RegType(o[i + 3]) == kConst &&
            RegNum(o[i + 3]) == 0 && ((o[i + 3] >> 16) & 0xFF) == kSwzXYZW && !(o[i + 3] & 0x0F002000u) && isTemp(o[i + 4]) &&
            !(o[i + 4] & 0x0F002000u) && !(taint[RegNum(o[i + 4])] & LanesRead(o[i + 4], 0x7))) {
            const DWORD key = RegNum(o[i + 2]) * 4 + lane(o[i + 2]);
            for (const auto& [k, c] : cand)
                if (k == key) hits.push_back({i, c});
        }
        if (isTemp(d)) {
            const DWORD r = RegNum(d);
            std::erase_if(cand, [&](const auto& kc) {
                const auto& [k, c] = kc;
                auto hit = [&](DWORD s) { return RegNum(s) == r && (mask & (1u << lane(s))); };
                return (k / 4 == r && (mask & (1u << (k % 4)))) || hit(c.sh) || hit(c.n);
            });
            if (op == kOpMul && len == 3 && (mask == 1 || mask == 2 || mask == 4 || mask == 8) && isTemp(o[i + 2]) && isTemp(o[i + 3]) &&
                rep(o[i + 2]) && rep(o[i + 3]) && shadowed(o[i + 2]) != shadowed(o[i + 3])) {
                const DWORD l = mask == 1 ? 0 : mask == 2 ? 1 : mask == 4 ? 2 : 3;
                Cand c{i, shadowed(o[i + 2]) ? o[i + 2] : o[i + 3], shadowed(o[i + 2]) ? o[i + 3] : o[i + 2], 0};
                if (RegNum(c.sh) == r && lane(c.sh) == l) c.save = c.sh, c.sh = Src(kTemp, T, kSwzZ);
                else if (RegNum(c.n) == r && lane(c.n) == l) c.save = c.n, c.n = Src(kTemp, T, kSwzZ);
                if (c.save) std::erase_if(cand, [](const auto& kc) { return kc.second.save != 0; }); // one T.z
                cand.push_back({r * 4 + l, c});
            }
            taint[r] = static_cast<uint8_t>(tainted ? (taint[r] | mask) : (taint[r] & ~mask));
        }
        i += 1 + len;
    }
    std::vector<std::pair<size_t, std::vector<DWORD>>> ins;
    for (const Hit& h : hits) {
        const DWORD rL = o[h.mad + 4], mods = o[h.c.mul + 1] & 0x00F00000u;
        ins.push_back({h.mad, {Op(kOpDp3, 3), Dst(kTemp, T, 0x8), rL, Src(kConst, kAngleConst, kSwzZ),
                               Op(kOpAdd, 3), Dst(kTemp, T, 0x8) | kSaturate, h.c.sh, Src(kTemp, T, kSwzW),
                               Op(kOpMul, 3), Dst(kTemp, T, 0x8) | mods, Src(kTemp, T, kSwzW), h.c.n}});
        o[h.mad + 2] = Src(kTemp, T, kSwzW);
        if (h.c.save) ins.push_back({h.c.mul, {Op(kOpMov, 2), Dst(kTemp, T, 0x4), h.c.save}});
    }
    std::sort(ins.begin(), ins.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [at, v] : ins) o.insert(o.begin() + at, v.begin(), v.end());
    return hits.size();
}

// The road and terrain shaders whose glint was checked by emulation (lit output unchanged, glint gone in shade); the same
// pattern also matches walls, roofs, floors and others, whose glints were not studied, so they keep the game's.
constexpr ShaderId kGlintPs[] = {
    {1320, 0xE8989043u}, {1272, 0x73CC886Eu}, {1104, 0xDF1CB30Fu}, {1288, 0xDB88AE11u}, {1316, 0x099BB274u}, // roads
    {1392, 0xB5893F98u}, {1420, 0x25CF9960u}, {1440, 0xF601901Eu}, {1468, 0x2F972A3Eu}, {1144, 0xACD18EA2u},
    {1172, 0x156BF846u}, {1220, 0x2FE64C2Bu}, {1048, 0x9FB05196u}, {1096, 0xBF289953u},
    {2192, 0x8E56847Bu}, {2400, 0x7787887Eu}, {1908, 0x3F0116B1u}, {2016, 0x4B8322FCu}, {2092, 0xEF9FA8BEu}, // wet roads
    {2120, 0x7BC9E466u}, {2168, 0xD8A35889u}, {1972, 0x0E1BE15Eu}, {2020, 0xD7FAA7E3u},
    {2668, 0xFDBB6044u},                                                                                     // staticterrain
    {1548, 0x3FE075A4u}, {1852, 0x08DF01E8u}, {1904, 0x998A6795u}, {1840, 0x1F8F30B7u}, {2196, 0xBD2B5EABu}, // terrainLightFog
    {1944, 0x557F5398u}, {2236, 0xC178735Eu}};

// Roads and terrain add a sun/moon glint, pow(...) x c0, that no shadow
// touches (glints on the road under a tree): the shadow factor F of the diffuse (the replicate operand that meets c0's
// term, followed back through any mul by N.L) is kept in B.w right after its last write, and the glint takes it,
// mul rS.xyz, rS, B.w (in the wet-road form mad rD.xyz, rP.c, c0, rX the mad reads B.w = B.w x rP.c). Lit pixels keep
// the game's values. B.w is never written by the rewrite. Horse coats keep the game's: their specular's green and blue
// lanes are the rig's lamps, which no shadow may darken. Returned: 1 when the shader was changed
size_t ShadeGlints(std::vector<DWORD>& o, DWORD B) {
    constexpr DWORD kOpPow = 0x20;
    struct Ins { size_t at; DWORD op, len; uint8_t sh[32]; }; // sh: the shadow's lanes per temp before the instruction
    std::vector<Ins> L;
    uint8_t S[32] = {}, P[32] = {}, C[32] = {}; // per temp: lanes carrying the shadow, a pow, the sun/moon colour c0
    auto isTemp = [](DWORD r) { return RegType(r) == kTemp && RegNum(r) < 32; };
    auto isSun = [](DWORD r) { return RegType(r) == kConst && RegNum(r) == 0; };
    auto swz = [](DWORD r, int l) { return (r >> (16 + 2 * l)) & 3; };
    auto rep = [&](DWORD r) { return swz(r, 0) == swz(r, 1) && swz(r, 0) == swz(r, 2) && swz(r, 0) == swz(r, 3); };
    auto under = [&](DWORD r, DWORD mask) { uint8_t m = 0; for (int l = 0; l < 4; l++) if (mask & (1u << l)) m |= 1u << swz(r, l); return m; };
    auto has = [&](const uint8_t* t, DWORD r, uint8_t lanes) { return isTemp(r) && (t[RegNum(r)] & lanes) != 0; };
    auto control = [](DWORD op) { return op == 0x41 || (op >= 0x26 && op <= 0x2D); }; // texkill and flow control write nothing
    size_t specK = SIZE_MAX, madK = SIZE_MAX, diffK = SIZE_MAX;
    int madJ = 0, diffJ = 0;
    for (size_t i = 1; i < o.size();) {
        const DWORD tok = o[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF, len = (tok >> 24) & 0xF;
        if (op == kOpDcl || op == kOpDef || op == 0x30 || op == 0x2F || len < 2) { i += 1 + len; continue; }
        const size_t k = L.size();
        L.push_back({i, op, len, {}});
        std::memcpy(L.back().sh, S, sizeof S);
        const DWORD d = o[i + 1], mask = (d >> 16) & 0xF;
        if (control(op) || !isTemp(d)) { i += 1 + len; continue; }
        if (len == 3 && (mask & 7) == 7 && op == kOpMul && specK == SIZE_MAX && (isSun(o[i + 2]) || isSun(o[i + 3])) &&
            (has(P, o[i + 2], under(o[i + 2], 0xF)) || has(P, o[i + 3], under(o[i + 3], 0xF))) &&
            !has(S, o[i + 2], under(o[i + 2], 0xF)) && !has(S, o[i + 3], under(o[i + 3], 0xF)))
            specK = k;
        for (int j = 0; j < 2 && len == 4 && (mask & 7) == 7 && op == kOpMad && madK == SIZE_MAX; j++) {
            const DWORD x = o[i + 2 + j], y = o[i + 3 - j];
            if (isTemp(x) && rep(x) && has(P, x, 1u << swz(x, 0)) && !has(S, x, 1u << swz(x, 0)) && isSun(y)) madK = k, madJ = j;
        }
        for (int j = 0; j < 2 && len >= 3 && (op == kOpMad || op == kOpMul) && diffK == SIZE_MAX; j++) {
            const DWORD x = o[i + 2 + j], y = o[i + 3 - j];
            if (isTemp(x) && rep(x) && has(S, x, under(x, mask)) && (isSun(y) || has(C, y, under(y, mask))) &&
                !has(S, y, under(y, mask)) && !has(P, y, under(y, mask)))
                diffK = k, diffJ = j;
        }
        // the tags: per written lane, from the lanes each source reads for it
        const bool fetch = op == kOpTexld && RegType(o[i + 3]) == kSampler && RegNum(o[i + 3]) == 5;
        const DWORD r = RegNum(d);
        for (int l = 0; l < 4; l++) {
            if (!(mask & (1u << l))) continue;
            bool ts = fetch, tp = op == kOpPow && !fetch, tc = false;
            for (size_t a = 2; a <= len && !fetch; a++) {
                const DWORD x = o[i + a];
                tc |= isSun(x);
                if (!isTemp(x)) continue;
                const uint8_t rd = LanesRead(x, 1u << l, op);
                ts |= (S[RegNum(x)] & rd) != 0, tp |= (P[RegNum(x)] & rd) != 0, tc |= (C[RegNum(x)] & rd) != 0;
            }
            const uint8_t b = static_cast<uint8_t>(1u << l);
            S[r] = ts ? S[r] | b : S[r] & ~b, P[r] = tp ? P[r] | b : P[r] & ~b, C[r] = tc ? C[r] | b : C[r] & ~b;
        }
        i += 1 + len;
    }
    auto writer = [&](size_t k, DWORD reg, DWORD comp) -> size_t {
        for (size_t j = k; j-- > 0;) {
            const DWORD d = o[L[j].at + 1];
            if (!control(L[j].op) && isTemp(d) && RegNum(d) == reg && ((d >> 16) & (1u << comp))) return j;
        }
        return SIZE_MAX;
    };
    auto end = [&](size_t k) { return L[k].at + 1 + L[k].len; };
    const DWORD bW = Src(kTemp, B, kSwzW);
    std::vector<std::pair<size_t, std::vector<DWORD>>> ins;
    if ((specK != SIZE_MAX || madK != SIZE_MAX) && diffK != SIZE_MAX) {
        // F: the diffuse's shadow operand, followed back through a mul whose only shadowed source it is
        DWORD x = o[L[diffK].at + 2 + diffJ], reg = RegNum(x), comp = swz(x, 0);
        size_t save = writer(diffK, reg, comp);
        while (save != SIZE_MAX && L[save].op == kOpMul) {
            const size_t at = L[save].at;
            const DWORD m = (o[at + 1] >> 16) & 0xF, l0 = m & 1 ? 0 : m & 2 ? 1 : m & 4 ? 2 : 3;
            int n = 0;
            DWORD s = 0;
            for (size_t a = 2; a <= 3; a++)
                if (isTemp(o[at + a]) && (L[save].sh[RegNum(o[at + a])] & (1u << swz(o[at + a], l0)))) n++, s = o[at + a];
            if (n != 1) break;
            reg = RegNum(s), comp = swz(s, l0);
            const size_t w = writer(save, reg, comp);
            if (w == SIZE_MAX) break;
            save = w;
        }
        const std::vector<DWORD> keep = {Op(kOpMov, 2), Dst(kTemp, B, 0x8), Src(kTemp, reg, comp * 0x55u)};
        bool done = false;
        if (save != SIZE_MAX && specK != SIZE_MAX) {
            const DWORD sreg = RegNum(o[L[specK].at + 1]);
            const size_t at = std::max(save, specK);
            bool clean = true; // the glint's .xyz is neither read nor written again before it takes F
            for (size_t k = specK + 1; k <= at && clean; k++) {
                const size_t i = L[k].at;
                const DWORD d = o[i + 1], m = (d >> 16) & 0xF;
                for (size_t a = 2; a <= L[k].len; a++)
                    if (isTemp(o[i + a]) && RegNum(o[i + a]) == sreg && (LanesRead(o[i + a], m, L[k].op) & 7)) clean = false;
                if (!control(L[k].op) && isTemp(d) && RegNum(d) == sreg && (m & 7)) clean = false;
            }
            if (clean) {
                std::vector<DWORD> take = {Op(kOpMul, 3), Dst(kTemp, sreg, 0x7), Src(kTemp, sreg, kSwzXYZW), bW};
                if (end(save) == end(at)) take.insert(take.begin(), keep.begin(), keep.end());
                else ins.push_back({end(save), keep});
                ins.push_back({end(at), take});
                done = true;
            }
        }
        if (!done && save != SIZE_MAX && madK != SIZE_MAX && end(save) <= L[madK].at) {
            const size_t im = L[madK].at;
            const DWORD p = o[im + 2 + madJ];
            if (!(p & 0x0F000000u)) {
                ins.push_back({end(save), keep});
                ins.push_back({im, {Op(kOpMul, 3), Dst(kTemp, B, 0x8), bW, p}});
                o[im + 2 + madJ] = bW;
            }
        }
    }
    // from the back; of two at one place the later goes in first, so it ends up after the earlier
    std::stable_sort(ins.begin(), ins.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto it = ins.rbegin(); it != ins.rend(); ++it) o.insert(o.begin() + it->first, it->second.begin(), it->second.end());
    return ins.empty() ? 0 : 1;
}

// A plain texld rD, rC, s5 whose shader makes its own depth test (exterior walls 1132..1140, outdoor floors, roads, Landmark):
// add rA.c, rD.l, Z (either order), then cmp rB.c, rA.c, one, zero (def'd 1 and 0). Taken when rC and Z are not written
// before the cmp, and nothing else reads the fetch or the difference before they are written again (no flow control on
// the way): the fetch and its test then move to the cmp. Returned: {add, cmp}, {0, 0} when not found
int MaskLane(DWORD dst);
bool ReadsShadowMap(const DWORD* fn) { // any fetch from s5
    const size_t n = CodeLength(fn);
    for (size_t i = 1; i + 3 < n;) {
        const DWORD tok = fn[i];
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const size_t len = (tok >> 24) & 0xF;
        if ((tok & 0xFFFF) == kOpTexld && len == 3 && RegType(fn[i + 3]) == kSampler && RegNum(fn[i + 3]) == 5) return true;
        i += 1 + len;
    }
    return false;
}
struct DepthTest { size_t add = 0, cmp = 0; };
DepthTest FindDepthTest(const DWORD* fn, size_t n, size_t tex, const std::unordered_map<DWORD, const DWORD*>& defs) {
    auto isTemp = [](DWORD r) { return RegType(r) == kTemp && RegNum(r) < 32; };
    auto plain = [](DWORD r) { return (r & 0x0F002000u) == 0; };
    auto rep = [](DWORD r) { const DWORD s = (r >> 16) & 0xFF; return s == (s & 3) * 0x55u; };
    auto defIs = [&](DWORD r, float v) {
        const auto it = RegType(r) == kConst && plain(r) && rep(r) ? defs.find(RegNum(r)) : defs.end();
        if (it == defs.end()) return false;
        float f; std::memcpy(&f, &it->second[(r >> 16) & 3], 4);
        return f == v; // -0 == 0
    };
    const DWORD rD = fn[tex + 1], rC = fn[tex + 2];
    if (!isTemp(rD) || !plain(rC) || (RegType(rC) != kTemp && RegType(rC) != kInput)) return {};
    const uint8_t cRead = LanesRead(rC, 0xF, kOpTexld);
    if (RegType(rC) == kTemp && RegNum(rC) == RegNum(rD) && (((rD >> 16) & 0xF) & cRead)) return {}; // the fetch overwrites its coordinate
    uint8_t banned[32] = {};                // lanes nothing may read (the deleted fetch and difference)
    banned[RegNum(rD)] = (rD >> 16) & 0xF;
    DWORD rA = 0, Z = 0;
    size_t add = 0;
    for (size_t i = tex + 4; i < n - 1;) {
        const DWORD tok = fn[i];
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF;
        const size_t len = (tok >> 24) & 0xF;
        if ((op >= 0x19 && op <= 0x1E) || (op >= 0x26 && op <= 0x2D) || op == 0x60) return {};
        if (op == kOpDcl || op == kOpDef || op == 0x30 || op == 0x2F || len < 1) { i += 1 + len; continue; }
        const DWORD d = fn[i + 1], mask = (d >> 16) & 0xF;
        auto readsBanned = [&](size_t from) {
            if (op == 0x41) return isTemp(d) && (banned[RegNum(d)] & mask) != 0; // texkill reads its operand
            for (size_t k = from; k <= len; k++)
                if (isTemp(fn[i + k]) && (banned[RegNum(fn[i + k])] & LanesRead(fn[i + k], mask, op))) return true;
            return false;
        };
        bool isCmp = false;
        if (!add) {
            const bool hit = op == kOpAdd && len == 3 && isTemp(d) && MaskLane(d) >= 0;
            const int a = hit && RegNum(fn[i + 2]) == RegNum(rD) && RegType(fn[i + 2]) == kTemp ? 2 : hit && RegNum(fn[i + 3]) == RegNum(rD) && RegType(fn[i + 3]) == kTemp ? 3 : 0;
            if (a && plain(fn[i + a]) && rep(fn[i + a]) && (banned[RegNum(rD)] & (1u << ((fn[i + a] >> 16) & 3)))) {
                Z = fn[i + 5 - a];
                if ((Z & 0x2000u) || (isTemp(Z) && RegNum(Z) == RegNum(rD))) return {};
                add = i, rA = d;
            } else if (readsBanned(2)) return {};
        } else {
            const DWORD aLane = static_cast<DWORD>(MaskLane(rA));
            const bool hit = op == kOpCmp && len == 4 && isTemp(d) && MaskLane(d) >= 0 && fn[i + 2] == Src(kTemp, RegNum(rA), aLane * 0x55u) &&
                             defIs(fn[i + 3], 1.0f) && defIs(fn[i + 4], 0.0f);
            if (hit && (banned[RegNum(rA)] & (1u << aLane))) {
                // rC and Z kept their values from the fetch and the add
                for (size_t j = tex + 4; j < i;) {
                    const DWORD t = fn[j];
                    if ((t & 0xFFFF) == 0xFFFE) { j += 1 + ((t >> 16) & 0x7FFF); continue; }
                    const DWORD o = t & 0xFFFF, l = (t >> 24) & 0xF, w = fn[j + 1];
                    if (o != kOpDcl && o != kOpDef && o != 0x30 && o != 0x2F && o != 0x41 && l >= 1 && isTemp(w)) {
                        const uint8_t m = (w >> 16) & 0xF;
                        if (RegType(rC) == kTemp && RegNum(w) == RegNum(rC) && (m & cRead)) return {};
                        if (j >= add && isTemp(Z) && RegNum(w) == RegNum(Z) && (m & (1u << ((Z >> 16) & 3)))) return {};
                    }
                    j += 1 + l;
                }
                isCmp = true;
            } else if (readsBanned(2)) return {};
        }
        if (isCmp) {
            DepthTest r{add, i};
            // what follows must not read the deleted fetch or difference before writing them
            banned[RegNum(d)] &= static_cast<uint8_t>(~mask);
            for (size_t q = i + 5; q < n - 1;) {
                const DWORD t = fn[q];
                if ((t & 0xFFFF) == 0xFFFE) { q += 1 + ((t >> 16) & 0x7FFF); continue; }
                const DWORD o = t & 0xFFFF;
                const size_t l = (t >> 24) & 0xF;
                if (std::none_of(std::begin(banned), std::end(banned), [](uint8_t b) { return b != 0; })) break;
                if ((o >= 0x19 && o <= 0x1E) || (o >= 0x26 && o <= 0x2D) || o == 0x60) return {};
                if (o == kOpDcl || o == kOpDef || o == 0x30 || o == 0x2F || l < 1) { q += 1 + l; continue; }
                const DWORD w = fn[q + 1], m = (w >> 16) & 0xF;
                if (o == 0x41) { if (isTemp(w) && (banned[RegNum(w)] & m)) return {}; q += 1 + l; continue; }
                for (size_t k = 2; k <= l; k++)
                    if (isTemp(fn[q + k]) && (banned[RegNum(fn[q + k])] & LanesRead(fn[q + k], m, o))) return {};
                if (isTemp(w)) banned[RegNum(w)] &= static_cast<uint8_t>(~m);
                q += 1 + l;
            }
            return r;
        }
        if (isTemp(d) && op != 0x41) banned[RegNum(d)] &= static_cast<uint8_t>(~mask);
        if (add == i) banned[RegNum(rA)] |= static_cast<uint8_t>(1u << MaskLane(rA));
        i += 1 + len;
    }
    return {};
}

// A game shader seen for the first time: not Apex's own copies (Banding Fix, the lot light bridge), not a re-creation
bool FirstFromGame(const DWORD* fn) {
    if (!D3D9Hooks::RewritingGameShader()) return false;
    const size_t n = CodeLength(fn);
    static std::mutex m;
    static std::set<std::pair<size_t, uint32_t>> seen;
    std::lock_guard<std::mutex> lock(m);
    return n && seen.insert({n, ShaderHash(fn, n * 4)}).second;
}

// texldp rD, rC, s5 -> lerp(1, quad mean of the mean of m texldp on the turned disc, darkness); offsets times rC.w (texldp
// divides by w). Temps T, S, B, G after the shader's own: B.xy = (cos, sin) of the pixel's angle, B.z the sum. A plain texld
// with the shader's own depth test (FindDepthTest) takes m taps of that test, offsets not times w
// A tap compares the depth the receiver's own plane has there (G.xy = its slope in the map, from the coordinate's
// derivatives), never deeper than the pixel's: at the pixel's depth, a roof, deck or wall that is in the map itself shaded
// its own sunlit side once the disc was wider than the game's bias, more at a low sun. Shadows only lose that
bool RewriteSoft(const DWORD* fn, std::vector<DWORD>& out) {
    int session = g_softSession.load();
    if (session < 0) {
        int undecided = -1;
        g_softSession.compare_exchange_strong(undecided, g_softWanted.load() ? 1 : 0);
        session = g_softSession.load();
        if (session == 1) LOG_INFO("[SunShadows] Soft edges: the shadow shaders are rewritten as the game creates them");
    }
    if (session != 1) return false;
    const bool tally = FirstFromGame(fn); // the receiver counts take each game shader once
    if (fn[0] != 0xFFFF0300) {
        if (tally && (fn[0] & 0xFFFFFF00u) == 0xFFFF0200u && ReadsShadowMap(fn)) g_ps2Left++;
        return false;
    }
    const size_t n = CodeLength(fn);
    if (!n) return false;
    std::vector<size_t> fetches, plainFetches;  // fetches: where each one's result is written (the texldp, or its test's cmp)
    std::unordered_map<DWORD, const DWORD*> defs; // constant register -> its def values
    std::vector<bool> constUsed(224, false);
    int maxTemp = -1;
    size_t firstInstr = 0;
    bool hasVPos = false, unsupported = false;
    std::vector<bool> constDef(224, false);
    std::vector<std::pair<DWORD, DWORD>> dots; // dp3 of an input and a constant (no swizzle, no modifier): (vN, cL)
    for (size_t i = 1; i < n - 1;) {
        const DWORD tok = fn[i];
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF;
        const size_t len = (tok >> 24) & 0xF;
        if (op == kOpDcl) {
            if (len == 2 && RegType(fn[i + 2]) == kMisc && RegNum(fn[i + 2]) == 0) hasVPos = true;
            i += 1 + len;
            continue;
        }
        const bool def = op == kOpDef || op == 0x30 || op == 0x2F;
        if (!def && !firstInstr) firstInstr = i;
        if (def && RegType(fn[i + 1]) == kConst && RegNum(fn[i + 1]) < 224) constDef[RegNum(fn[i + 1])] = true;
        if (op == kOpDef && len == 5) defs[RegNum(fn[i + 1])] = fn + i + 2;
        if (op == kOpDp3 && len == 3)
            for (int s = 0; s < 2; s++) {
                const DWORD a = fn[i + 2 + s], b = fn[i + 3 - s];
                auto plain = [](DWORD r) { return ((r >> 16) & 0xFF) == kSwzXYZW && !(r & 0x0F002000u); };
                if (RegType(a) == kInput && RegType(b) == kConst && plain(a) && plain(b)) dots.push_back({a, b});
            }
        for (size_t k = 1; k <= len && i + k < n; k++) {
            const DWORD r = fn[i + k];
            if (def && k > 1) break; // def / defi / defb values
            if (!(r & 0x80000000u)) continue;
            if (RegType(r) == kTemp) maxTemp = std::max(maxTemp, static_cast<int>(RegNum(r)));
            else if (RegType(r) == kConst && RegNum(r) < 224) constUsed[RegNum(r)] = true;
        }
        if (op == kOpTexld && ((tok >> 16) & 0xFF) == 1 && len == 3 && RegType(fn[i + 3]) == kSampler && RegNum(fn[i + 3]) == 5) {
            if ((fn[i + 2] & 0x0F002000u) || (fn[i + 1] & 0x2000u)) unsupported = true; // a source modifier or relative addressing
            fetches.push_back(i);
        }
        if (op == kOpTexld && ((tok >> 16) & 0xFF) == 0 && len == 3 && RegType(fn[i + 3]) == kSampler && RegNum(fn[i + 3]) == 5) plainFetches.push_back(i);
        i += 1 + len;
    }
    struct Fetch { size_t tex, add, at; }; // add 0: a texldp (tex == at); else the texld, its add and the cmp it moves to
    std::vector<Fetch> all;
    for (size_t at : fetches) all.push_back({at, 0, at});
    for (size_t at : plainFetches)
        if (const DepthTest t = FindDepthTest(fn, n, at, defs); t.cmp) all.push_back({at, t.add, t.cmp});
    std::sort(all.begin(), all.end(), [](const Fetch& a, const Fetch& b) { return a.at < b.at; });
    for (size_t j = 1; j < all.size(); j++) unsupported |= all[j].tex < all[j - 1].at; // interleaved tests: not these shaders
    fetches.clear();
    for (const Fetch& f : all) fetches.push_back(f.at);
    if (fetches.empty()) {
        if (tally && !plainFetches.empty()) g_otherForm++;
        return false;
    }
    const std::vector<size_t> baked = BakedMins(fn, n, fetches);
    bool clash = false;
    for (UINT c = kDiscConst; c <= kLastConst; c++) clash |= constUsed[c];
    int defReg = -1, wallReg = -1; // the shader's own constants (0.5, 1/3, 2 pi, -pi) and (1, 0.1, 0, 0): registers it does not read
    for (int c = 199; c > 32 && wallReg < 0; c--)
        if (!constUsed[c]) (defReg < 0 ? defReg : wallReg) = c;
    std::erase_if(dots, [&](const auto& d) { return RegNum(d.second) >= 224 || constDef[RegNum(d.second)]; });
    // a wall (ExteriorWalls 1114..1131: v2.c1): one fetch and one dp3 of its input normal with the sun's direction
    const bool wall = fetches.size() == 1 && dots.size() == 1 && wallReg >= 0;
    if (clash || unsupported || !firstInstr || defReg < 0 || maxTemp + 4 >= 32 || wallReg < 0) {
        if (tally) g_skipped++;
        return false;
    }
    const DWORD T = maxTemp + 1, S = maxTemp + 2, B = maxTemp + 3, G = maxTemp + 4, K = static_cast<DWORD>(defReg);
    const size_t F = fetches.size(), m = F == 1 ? 12 : F <= 5 ? 3 : F <= 7 ? 2 : 1;
    const DWORD weightSwz = m == 12 ? 0x00 : m == 3 ? 0x55 : m == 2 ? 0xAA : 0xFF;
    const DWORD vPos = Src(kMisc, 0, kSwzXYZW), vPosXYXY = Src(kMisc, 0, 0x44);
    out.assign(fn, fn + n);
    out.reserve(n + 64 + F * (40 + m * 20));
    // the game's baked sun visibility met with the faded shadow (terrain: min(baked, lerp(edge, 1, shadow))): Darkness
    // reaches it too, lerp(1, baked, dark), so the ground beyond the map's square follows the slider (map view). Only mins
    // after the last fetch are taken, so these edits (from the back) keep the fetch positions
    for (size_t b = baked.size(); b-- > 0;) {
        const size_t at = baked[b] & 0x7FFFFFFF, op = (baked[b] >> 31) ? 3 : 2; // the min's baked operand
        const DWORD minTok = fn[at], minDst = fn[at + 1], a = fn[at + op], bk = fn[at + (op == 2 ? 3 : 2)];
        const DWORD comp = (a >> 16) & 3; // a replicate swizzle: any lane
        const DWORD sW = Src(kTemp, S, kSwzW), aRep = (a & ~0x00FF0000u) | ((comp * 0x55u) << 16);
        const std::vector<DWORD> v = {Op(kOpMul, 3), Dst(kTemp, S, 0x8), aRep, Src(kConst, kWeightConst, kSwzW),
                                      Op(kOpAdd, 3), Dst(kTemp, S, 0x8), sW, Src(kConst, kNoiseConst, kSwzW),
                                      minTok, minDst, op == 2 ? sW : bk, op == 2 ? bk : sW};
        out.erase(out.begin() + at, out.begin() + at + 4);
        out.insert(out.begin() + at, v.begin(), v.end());
        g_bakedDarkened++;
    }
    const DWORD J = static_cast<DWORD>(wallReg);
    const size_t slope = static_cast<size_t>(std::find_if(all.begin(), all.end(), [](const Fetch& f) { return !f.add; }) - all.begin());
    for (size_t j = F; j-- > 0;) {
        const size_t at = all[j].at, tex = all[j].tex, add = all[j].add;
        const DWORD opTok = fn[tex], d = fn[at + 1], c = fn[tex + 2], smp = fn[tex + 3];
        const DWORD w = (((c >> 16) & 0xFF) >> 6) & 3;
        const DWORD cW = (c & ~0x00FF0000u) | ((w * 0x55u) << 16); // rC.wwww through its own swizzle
        std::vector<DWORD> v;
        if (j == slope) // the plane's normal n in (u, v, depth): the slope is -n.xy / n.z, the same for every fetch
            v = {Op(kOpDsx, 2), Dst(kTemp, T, 0x7), c, Op(kOpDsy, 2), Dst(kTemp, S, 0x7), c,
                 Op(kOpCrs, 3), Dst(kTemp, G, 0x7), Src(kTemp, T, kSwzXYZW), Src(kTemp, S, kSwzXYZW),
                 Op(kOpRcp, 2), Dst(kTemp, G, 0x4), Src(kTemp, G, kSwzZ) | kNegate,
                 Op(kOpMul, 3), Dst(kTemp, G, 0x3), Src(kTemp, G, kSwzXYZW), Src(kTemp, G, kSwzZ)};
        v.insert(v.end(), {Op(kOpMov, 2), Dst(kTemp, T, add ? 0x7 : 0xF), c}); // a texld's coordinate may have no .w
        if (add) v.insert(v.end(), {Op(kOpMov, 2), Dst(kTemp, T, 0x8), fn[at + 3]}); // T.w = the cmp's def'd 1: no uninitialised read
        for (size_t k = 0; k < m; k++) {
            const DWORD row = kDiscConst + static_cast<DWORD>((j + k * F) % kPoints);
            const DWORD turn = add ? 0 : kNegate; // a texldp's point is taken backwards: the last mad subtracts it and its depth
            v.insert(v.end(), {Op(kOpMul, 3), Dst(kTemp, T, 0x3), Src(kConst, row, kSwzXYZW), Src(kTemp, B, kSwzX) | turn});
            v.insert(v.end(), {Op(kOpMad, 4), Dst(kTemp, T, 0x3), Src(kConst, row, kSwzZWZW), Src(kTemp, B, kSwzY) | turn, Src(kTemp, T, kSwzXYZW)});
            if (!add) {
                v.insert(v.end(), {Op(kOpDp2Add, 4), Dst(kTemp, T, 0x4) | kSaturate, Src(kTemp, T, kSwzXYZW), Src(kTemp, G, kSwzXYZW), Src(kConst, J, kSwzZ)});
                v.insert(v.end(), {Op(kOpMad, 4), Dst(kTemp, T, 0x7), Src(kTemp, T, kSwzXYZW) | kNegate, cW, c});
                v.insert(v.end(), {opTok, Dst(kTemp, S, 0xF), Src(kTemp, T, kSwzXYZW), smp});
            } else { // the game's test on each tap: add S.x, S.l, Z; cmp S.x, S.x, one, zero
                const bool first = RegType(fn[add + 2]) == kTemp && RegNum(fn[add + 2]) == RegNum(fn[tex + 1]);
                const DWORD l = Src(kTemp, S, (fn[add + (first ? 2 : 3)] >> 16) & 0xFF), z = fn[add + (first ? 3 : 2)];
                v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, T, 0x3), Src(kTemp, T, kSwzXYZW), c});
                v.insert(v.end(), {opTok, Dst(kTemp, S, 0xF), Src(kTemp, T, kSwzXYZW), smp});
                v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, S, 0x1), first ? l : z, first ? z : l});
                v.insert(v.end(), {Op(kOpCmp, 4), Dst(kTemp, S, 0x1), Src(kTemp, S, kSwzX), fn[at + 3], fn[at + 4]});
            }
            if (k == 0) v.insert(v.end(), {Op(kOpMov, 2), Dst(kTemp, B, 0x4), Src(kTemp, S, kSwzX)});
            else v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, B, 0x4), Src(kTemp, B, kSwzZ), Src(kTemp, S, kSwzX)});
        }
        // the quad's mean of three, when the fetch has more than one point: self + (sx * dsx + sy * dsy) / 3 * c222.w,
        // sx = +1/3 on even columns and -1/3 on odd ones (cmp: ps has no sge; one constant register per instruction)
        if (m > 1) {
            v.insert(v.end(), {Op(kOpMul, 3), Dst(kTemp, T, 0xC), vPosXYXY, Src(kConst, K, kSwzX)});
            v.insert(v.end(), {Op(kOpFrc, 2), Dst(kTemp, T, 0xC), Src(kTemp, T, kSwzXYZW)});
            v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, T, 0xC), Src(kTemp, T, kSwzXYZW), Src(kConst, K, kSwzX) | kNegate});
            v.insert(v.end(), {Op(kOpCmp, 4), Dst(kTemp, T, 0xC), Src(kTemp, T, kSwzXYZW), Src(kConst, K, kSwzY) | kNegate, Src(kConst, K, kSwzY)});
            v.insert(v.end(), {Op(kOpMul, 3), Dst(kTemp, T, 0xC), Src(kTemp, T, kSwzXYZW), Src(kConst, kAngleConst, kSwzW)});
            v.insert(v.end(), {Op(kOpDsx, 2), Dst(kTemp, S, 0x1), Src(kTemp, B, kSwzZ)});
            v.insert(v.end(), {Op(kOpDsy, 2), Dst(kTemp, S, 0x2), Src(kTemp, B, kSwzZ)});
            v.insert(v.end(), {Op(kOpMul, 3), Dst(kTemp, S, 0x3), Src(kTemp, S, kSwzXYZW), Src(kTemp, T, kSwzZWZW)});
            v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, B, 0x4), Src(kTemp, B, kSwzZ), Src(kTemp, S, kSwzX)});
            v.insert(v.end(), {Op(kOpAdd, 3), Dst(kTemp, B, 0x4), Src(kTemp, B, kSwzZ), Src(kTemp, S, kSwzY)});
        }
        // lerp(1, mean, darkness) = sum * dark / m + (1 - dark)
        v.insert(v.end(), {Op(kOpMul, 3), Dst(kTemp, B, 0x4), Src(kTemp, B, kSwzZ), Src(kConst, kWeightConst, weightSwz)});
        v.insert(v.end(), {Op(kOpAdd, 3), d | kSaturate, Src(kTemp, B, kSwzZ), Src(kConst, kNoiseConst, kSwzW)});
        out.erase(out.begin() + at, out.begin() + at + (add ? 5 : 4));
        out.insert(out.begin() + at, v.begin(), v.end());
        if (add) { // the fetch and its difference move into the taps
            out.erase(out.begin() + add, out.begin() + add + 4);
            out.erase(out.begin() + tex, out.begin() + tex + 4);
        }
    }
    // the pixel's angle, before the shader's first instruction: B.xy = sincos(frc(52.98 frc(dot(vPos, ign))) 2 pi - pi)
    const std::vector<DWORD> pre = {
        Op(kOpMul, 3), Dst(kTemp, B, 0x3), vPos, Src(kConst, kNoiseConst, kSwzXYZW),
        Op(kOpAdd, 3), Dst(kTemp, B, 0x1), Src(kTemp, B, kSwzX), Src(kTemp, B, kSwzY),
        Op(kOpFrc, 2), Dst(kTemp, B, 0x1), Src(kTemp, B, kSwzX),
        Op(kOpMul, 3), Dst(kTemp, B, 0x1), Src(kTemp, B, kSwzX), Src(kConst, kNoiseConst, kSwzZ),
        Op(kOpFrc, 2), Dst(kTemp, B, 0x1), Src(kTemp, B, kSwzX),
        Op(kOpMad, 4), Dst(kTemp, T, 0x1), Src(kTemp, B, kSwzX), Src(kConst, K, kSwzZ), Src(kConst, K, kSwzW),
        Op(kOpSincos, 2), Dst(kTemp, B, 0x3), Src(kTemp, T, kSwzX)};
    out.insert(out.begin() + firstInstr, pre.begin(), pre.end());
    // a wall's disc is widened by f = min(max(sat(N.L) / max(L.y, 0.1), 1) * c222.y, c222.x): the ground's stretch at a low
    // sun (N.L / L.y) and the game's kernel the ground has (c222.y); c222.x caps it (soft_disc.h WallWiden; 1: off)
    if (wall) {
        const DWORD cL = dots[0].second, tx = Src(kTemp, T, kSwzX), ty = Src(kTemp, T, kSwzY);
        const std::vector<DWORD> widen = {
            Op(kOpDp3, 3), Dst(kTemp, T, 0x1) | kSaturate, dots[0].first, cL,
            Op(kOpMov, 2), Dst(kTemp, T, 0x2), (cL & ~0x00FF0000u) | (kSwzY << 16),
            Op(kOpMax, 3), Dst(kTemp, T, 0x2), ty, Src(kConst, J, kSwzY),
            Op(kOpRcp, 2), Dst(kTemp, T, 0x2), ty,
            Op(kOpMul, 3), Dst(kTemp, T, 0x1), tx, ty,
            Op(kOpMax, 3), Dst(kTemp, T, 0x1), tx, Src(kConst, J, kSwzX),
            Op(kOpMul, 3), Dst(kTemp, T, 0x1), tx, Src(kConst, kAngleConst, kSwzY),
            Op(kOpMin, 3), Dst(kTemp, T, 0x1), tx, Src(kConst, kAngleConst, kSwzX),
            Op(kOpMul, 3), Dst(kTemp, B, 0x3), Src(kTemp, B, kSwzXYZW), tx};
        out.insert(out.begin() + firstInstr + pre.size(), widen.begin(), widen.end());
        g_wallsWidened++;
    }
    std::vector<DWORD> head;
    auto def = [&](DWORD reg, std::initializer_list<float> v) {
        head.insert(head.end(), {Op(kOpDef, 5), Dst(kConst, reg, 0xF)});
        for (float f : v) { DWORD bits; std::memcpy(&bits, &f, 4); head.push_back(bits); }
    };
    def(K, {0.5f, 1.0f / 3.0f, 6.28318531f, -3.14159265f});
    if (wall || slope < F) def(J, {1.0f, 0.1f, 0.0f, 0.0f});
    if (!hasVPos) head.insert(head.end(), {Op(kOpDcl, 2), 0x80000000u, Dst(kMisc, 0, 0x3)});
    out.insert(out.begin() + 1, head.begin(), head.end());
    g_lampLifted += static_cast<uint32_t>(LiftUnderLamps(out, T));
    const size_t bytes = n * sizeof(DWORD);
    if (std::any_of(std::begin(kGlintPs), std::end(kGlintPs), [&](const ShaderId& id) { return IsShader(id, fn, bytes); }))
        g_glintsShadowed += static_cast<uint32_t>(ShadeGlints(out, B));
    if (tally) g_rewritten++;
    if (tally && std::any_of(all.begin(), all.end(), [](const Fetch& f) { return f.add != 0; })) g_depthTests++;
    return true;
}

// Sim skin and eyes, found by their code (simskin: 120 ps_3_0, simeyes: 8 ps_2_0 in the game's precomp).
// Body hair: the albedo is lerp(clean procedural skin, the composited diffuse, m), m = sat(sat(D - 0.1) * 10 + 4 * alpha) with
// D = dp3(1, |skin - diffuse|): faint overlays (body hair, light tattoos) under D = 0.1 are replaced by clean skin. The dead zone
// becomes 0.01 and the slope 40 (full at D = 0.035), by the two def values the chain reads; a value another instruction reads
// too leaves the shader as the game's.
// Eyes: the catch light is scaled by (diffuse alpha + material - 0.75), unclamped, so an alpha-0 eye gets a dark spot;
// max(x, 0.25) after it (0.25 is the value at alpha 1, so the usual eye is unchanged), one ALU and a def in a free register
constexpr DWORD kDeadZoneGame = 0xBDCCCCCDu /* -0.1f */, kSlopeGame = 0x41200000u /* 10.0f */,
                kEyeBiasGame = 0xBF400000u /* -0.75f */;
constexpr float kDeadZone = -0.01f, kSlope = 40.0f, kEyeFloor = 0.25f;
int Lane1(DWORD src) { const DWORD s = (src >> 16) & 0xFF, c = s & 3; return s == c * 0x55u ? static_cast<int>(c) : -1; } // replicate swizzle
int MaskLane(DWORD dst) {
    switch ((dst >> 16) & 0xF) {
    case 1: return 0;
    case 2: return 1;
    case 4: return 2;
    case 8: return 3;
    default: return -1;
    }
}
DWORD FloatBits(float f) { DWORD b; std::memcpy(&b, &f, 4); return b; }

bool SimSkinFix(std::vector<DWORD>& w) {
    if (w.empty() || (w[0] != 0xFFFF0300 && w[0] != 0xFFFF0200 && w[0] != 0xFFFF0201)) return false;
    struct Ins { size_t at, len; DWORD op; };
    std::vector<Ins> L;
    std::unordered_map<DWORD, size_t> defAt; // constant register -> its def token
    std::vector<bool> constRead(224, false);
    for (size_t i = 1; i < w.size();) {
        const DWORD tok = w[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        const DWORD op = tok & 0xFFFF;
        const size_t len = (tok >> 24) & 0xF;
        if (i + len >= w.size()) return false;
        if ((op >= 0x19 && op <= 0x1E) || (op >= 0x26 && op <= 0x2D) || op == 0x60) return false; // flow control: not these shaders
        if (op == kOpDef && len == 5 && RegType(w[i + 1]) == kConst) defAt[RegNum(w[i + 1])] = i;
        else if (op != kOpDcl && op != kOpDef && op != 0x30 && op != 0x2F && len >= 1) {
            L.push_back({i, len, op});
            for (size_t k = 2; k <= len; k++)
                if ((w[i + k] & 0x80000000u) && RegType(w[i + k]) == kConst && RegNum(w[i + k]) < 224) constRead[RegNum(w[i + k])] = true;
        }
        i += 1 + len;
    }
    auto writes = [&](const Ins& x, DWORD t, int lane) { const DWORD d = w[x.at + 1]; return RegType(d) == kTemp && RegNum(d) == t && ((d >> 16) & (1u << lane)); };
    auto reads = [&](const Ins& x, DWORD t, int lane) {
        for (size_t k = 2; k <= x.len; k++)
            if (const DWORD s = w[x.at + k]; RegType(s) == kTemp && RegNum(s) == t && (LanesRead(s, (w[x.at + 1] >> 16) & 0xF, x.op) & (1u << lane))) return true;
        return false;
    };
    auto plain = [](DWORD s) { return (s & 0x0F002000u) == 0; }; // no source modifier, no relative address
    auto defValue = [&](DWORD c, DWORD bits) { // c: a constant source with a replicate swizzle whose def holds bits
        const auto it = RegType(c) == kConst && plain(c) && Lane1(c) >= 0 ? defAt.find(RegNum(c)) : defAt.end();
        return it != defAt.end() && w[it->second + 2 + Lane1(c)] == bits;
    };
    auto otherReads = [&](DWORD reg, int lane, size_t skipA, size_t skipB) { // reads of c<reg>.<lane> by any other instruction
        for (size_t q = 0; q < L.size(); q++) {
            if (q == skipA || q == skipB) continue;
            for (size_t k = 2; k <= L[q].len; k++)
                if (const DWORD s = w[L[q].at + k]; RegType(s) == kConst && RegNum(s) == reg && (LanesRead(s, (w[L[q].at + 1] >> 16) & 0xF, L[q].op) & (1u << lane)))
                    return true;
        }
        return false;
    };
    auto prevWriter = [&](size_t k, DWORD t, int lane) { while (k-- > 0) if (writes(L[k], t, lane)) return k; return SIZE_MAX; };
    auto nextUse = [&](size_t k, DWORD t, int lane) {
        for (size_t q = k + 1; q < L.size(); q++) if (reads(L[q], t, lane) || writes(L[q], t, lane)) return q;
        return SIZE_MAX;
    };
    bool changed = false;
    std::vector<size_t> eyeAdds;
    for (size_t k = 0; k < L.size(); k++) {
        const Ins& x = L[k];
        if (x.op != kOpAdd || x.len != 3) continue;
        const DWORD d = w[x.at + 1];
        const int lane = MaskLane(d);
        if (RegType(d) != kTemp || lane < 0) continue;
        const DWORD t = RegNum(d);
        if (d & kSaturate) { // body hair: add_sat m, D, -0.1 after D = dp3(.., |..|), then m * 10 (mul or mad)
            const bool constFirst = RegType(w[x.at + 2]) == kConst;
            const DWORD s0 = w[x.at + (constFirst ? 3 : 2)], s1 = w[x.at + (constFirst ? 2 : 3)];
            if (RegType(s0) != kTemp || !plain(s0) || Lane1(s0) < 0 || !defValue(s1, kDeadZoneGame)) continue;
            const size_t p = prevWriter(k, RegNum(s0), Lane1(s0));
            if (p == SIZE_MAX || L[p].op != kOpDp3) continue;
            bool absSrc = false;
            for (size_t j = 2; j <= L[p].len; j++) absSrc |= ((w[L[p].at + j] >> 24) & 0xF) == 0xB;
            const size_t q = nextUse(k, t, lane);
            if (!absSrc || q == SIZE_MAX || (L[q].op != kOpMul && L[q].op != kOpMad)) continue;
            const DWORD nd = w[L[q].at + 1], a1 = w[L[q].at + 2], a2 = w[L[q].at + 3];
            if (RegType(nd) != kTemp || RegNum(nd) != t || MaskLane(nd) != lane) continue;
            const DWORD c = RegType(a1) == kConst ? a1 : a2, m = RegType(a1) == kConst ? a2 : a1;
            if (RegType(m) != kTemp || RegNum(m) != t || Lane1(m) != lane || !plain(m) || !defValue(c, kSlopeGame)) continue;
            if (otherReads(RegNum(s1), Lane1(s1), k, k) || otherReads(RegNum(c), Lane1(c), q, q)) continue;
            w[defAt[RegNum(s1)] + 2 + Lane1(s1)] = FloatBits(kDeadZone);
            w[defAt[RegNum(c)] + 2 + Lane1(c)] = FloatBits(kSlope);
            g_bodyHairMasks++;
            changed = true;
        } else { // eyes: texld a; add a.w, a.w, material; add a.w, a.w, -0.75; then a mul reads it
            const DWORD s0 = w[x.at + 2], s1 = w[x.at + 3];
            if (RegType(s0) != kTemp || RegNum(s0) != t || Lane1(s0) != lane || !plain(s0) || !defValue(s1, kEyeBiasGame)) continue;
            const size_t p = prevWriter(k, t, lane);
            if (p == SIZE_MAX || L[p].op != kOpAdd || L[p].len != 3) continue;
            const DWORD p0 = w[L[p].at + 2], p1 = w[L[p].at + 3];
            if (RegType(p0) != kTemp || RegNum(p0) != t || Lane1(p0) != lane || RegType(p1) != kConst || defAt.count(RegNum(p1))) continue;
            const size_t pp = prevWriter(p, t, lane), q = nextUse(k, t, lane);
            if (pp == SIZE_MAX || L[pp].op != kOpTexld || q == SIZE_MAX || L[q].op != kOpMul || !reads(L[q], t, lane)) continue;
            eyeAdds.push_back(x.at);
        }
    }
    if (eyeAdds.empty()) return changed;
    int floorReg = 0; // one past the highest constant read or defined, like ShaderPatches' maxConst + 1, so later rewrites keep their room
    for (int c = 0; c < 224; c++)
        if (constRead[c] || defAt.count(static_cast<DWORD>(c))) floorReg = c + 1;
    if (floorReg > (w[0] == 0xFFFF0300 ? 223 : 31)) return changed;
    for (size_t e = eyeAdds.size(); e-- > 0;) {
        const size_t at = eyeAdds[e];
        const DWORD d = w[at + 1];
        const std::vector<DWORD> v = {Op(kOpMax, 3), d, Src(kTemp, RegNum(d), static_cast<DWORD>(MaskLane(d)) * 0x55u), Src(kConst, static_cast<DWORD>(floorReg), kSwzX)};
        w.insert(w.begin() + at + 4, v.begin(), v.end());
        g_eyeFloors++;
    }
    const DWORD q = FloatBits(kEyeFloor);
    const std::vector<DWORD> def = {Op(kOpDef, 5), Dst(kConst, static_cast<DWORD>(floorReg), 0xF), q, q, q, q};
    w.insert(w.begin() + 1, def.begin(), def.end());
    return true;
}

// Not before Night Lighting's settings are loaded (the game makes shaders before the first frame): those shaders keep the
// game's Sim code, and the ones that read the shadow map take the rewrite at their next bind (a new generation)
std::atomic<bool> g_simsEarly{false};
int Decide(std::atomic<int>& session, bool wanted) {
    if (!NightLighting::SimsLoaded()) {
        g_simsEarly = true;
        return session.load();
    }
    int undecided = -1;
    if (session.compare_exchange_strong(undecided, wanted ? 1 : 0) && wanted && g_simsEarly.load()) D3D9Hooks::NewPixelShaderGeneration();
    return session.load();
}

// Natural Sim lighting on the game's code, then soft edges, then the Sim skin fix on the result (or on the game's code);
// soft: the soft-edge rewrite itself took the shader
bool RewriteAll(const DWORD* fn, std::vector<DWORD>& out, bool& softOut) {
    std::vector<DWORD> natural;
    if (Decide(g_naturalSession, NightLighting::NaturalSims()) == 1)
        if (const size_t n = CodeLength(fn)) {
            natural.assign(fn, fn + n);
            int d = 0, sp = 0;
            if (ShaderPatches::NaturalSimSkin(natural, &d, &sp)) g_naturalDesat += static_cast<uint32_t>(d), g_naturalSpec += static_cast<uint32_t>(sp);
            else natural.clear();
        }
    const bool soft = softOut = RewriteSoft(natural.empty() ? fn : natural.data(), out);
    if (!soft && !natural.empty()) out = natural;
    if (Decide(g_bodyHairSession, NightLighting::BodyHairFix()) != 1) return soft || !natural.empty();
    if (!soft && natural.empty()) {
        const size_t n = CodeLength(fn);
        if (!n) return false;
        out.assign(fn, fn + n);
    }
    return SimSkinFix(out) || soft || !natural.empty();
}

bool RewritePs(const DWORD* fn, std::vector<DWORD>& out) {
    bool soft = false;
    return RewriteAll(fn, out, soft);
}

void ShaderMade(IDirect3DPixelShader9* ps, const DWORD* original, bool rewritten) {
    std::lock_guard<std::mutex> lock(g_codeMutex);
    if (!rewritten) {
        if (!g_original.empty()) g_original.erase(ps); // an address the game reused
        return;
    }
    HookGetFunction(ps);
    g_original[ps] = {{original, original + CodeLength(original)}, HeldCode(ps)};
}

// A shader made before Apex's hooks (the game makes the lot's walls before the first frame), or made before Softness
// was turned on (a new shader generation), at its first bind (render thread): when it reads s5, the rewrite it would
// have had at creation, in a copy bound in its place from then on. The copy's GetFunction gives the game's code, so the
// features that classify and copy shaders treat it as the game's. One driver compile the first time each such shader
// is drawn
IDirect3DPixelShader9* AtFirstBind(IDirect3DDevice9* dev, IDirect3DPixelShader9* ps) {
    UINT size = 0;
    if (FAILED(ps->GetFunction(nullptr, &size)) || size < 8 || size > 65536 || size % 4) return ps;
    std::vector<DWORD> code(size / 4);
    if (FAILED(ps->GetFunction(code.data(), &size)) || !ReadsShadowMap(code.data())) return ps;
    g_madeBefore++;
    std::vector<DWORD> out;
    IDirect3DPixelShader9* copy = nullptr;
    bool soft = false;
    if (!RewriteAll(code.data(), out, soft)) return ps;
    if (FAILED(D3D9Hooks::CallOriginalCreatePixelShader(dev, out.data(), &copy)) || !copy) {
        static std::atomic<bool> logged{false};
        if (!logged.exchange(true)) LOG_WARNING("[SunShadows] A rewritten shader made before Apex's hooks was refused; the game's is drawn");
        return ps;
    }
    ShaderMade(copy, code.data(), true);
    if (soft) g_madeBeforeRewritten++; // a copy only for Natural Sims or Body hair is not a soft-edge rewrite
    return copy;
}

const bool kRewriteSet = (D3D9Hooks::SetPixelShaderRewrite(&RewritePs, &ShaderMade, &AtFirstBind), true);

// The sky's smooth night (sky+0x780 mapped as the game's light setter snaps it), so night shadows follow dusk without a step;
// 0 (day) when the sky cannot be read
float NightNow() {
    __try {
        const uintptr_t rootPtr = GameAddr::Get(GameAddr::Id::RootPtr);
        const uintptr_t root = rootPtr ? *reinterpret_cast<const uintptr_t*>(rootPtr) : 0;
        const uintptr_t lightMgr = root ? *reinterpret_cast<const uintptr_t*>(root + 0x1C0) : 0;
        float x = 0.0f;
        return lightMgr && NightLevel::ReadSmoothNight(lightMgr, x) ? NightLevel::SmoothLevel(x) : 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.0f;
    }
}

// Render thread, at every BeginScene (a Reset zeroes the constants, and the first scene after it must not be all shadow):
// the disc and weights (c208..c222); a radius of 0 or the feature off gives the game's edge
std::atomic<float> g_darkNow{1.0f}; // ShadowDarkness: this frame's darkness (UploadDisc)

// The disc's radius in uv for a softness, the square's side in metres (0: not read) and the map's size in texels
float RadiusUv(float soft, float side, float size) { return SoftDisc::RadiusUv(soft, side, size, g_capScale.load()); }

float MapSize() { return g_mapObj ? static_cast<float>(*reinterpret_cast<const uint32_t*>(g_mapObj + kMapCurrentSize)) : 2048.0f; }

void UploadDisc(IDirect3DDevice9* dev) {
    // Darkness to Night shadows: at the handover's flip (the light is 0 there), else by the sky's smooth night
    const float mix = g_handover.load() ? g_darkMix.load() : NightNow();
    if (g_softWanted.load()) g_darkNow = std::clamp(std::lerp(g_darkness.load(), g_nightDarkness.load(), mix), 0.0f, 1.0f);
    int was = 0; // turned on after the shaders were made: the session here, the generation after the constants (no frame of all shadow)
    const bool turnedOn = g_softWanted.load() && g_softSession.compare_exchange_strong(was, 1);
    if (g_softSession.load() != 1) return;
    const float side = g_sunFitSite ? g_sideSeen : 0.0f, size = MapSize();
    const float night = NightNow(), soft = g_softness.load(), dark = std::clamp(std::lerp(g_darkness.load(), g_nightDarkness.load(), mix), 0.0f, 1.0f);
    const float r = RadiusUv(soft, side, size);
    const SoftDisc::Wall wall = SoftDisc::WallWiden(r, size); // walls (RewriteSoft): from the radius used, map-view floor and texel cap included
    constexpr float kGolden = 2.39996323f;
    float c[kLastConst - kDiscConst + 1][4];
    for (UINT i = 0; i < kPoints; i++) {
        const float rad = r * std::sqrt((i + 0.5f) / kPoints), a = i * kGolden, x = rad * std::cos(a), y = rad * std::sin(a);
        c[i][0] = x, c[i][1] = y, c[i][2] = -y, c[i][3] = x;
    }
    float* wt = c[kWeightConst - kDiscConst];
    wt[0] = dark / 12.0f, wt[1] = dark / 3.0f, wt[2] = dark / 2.0f, wt[3] = dark;
    float* ign = c[kNoiseConst - kDiscConst];
    ign[0] = 0.06711056f, ign[1] = 0.00583715f, ign[2] = 52.9829189f, ign[3] = 1.0f - dark;
    float* ang = c[kAngleConst - kDiscConst];
    ang[0] = wall.cap, ang[1] = wall.g, ang[2] = g_softWanted.load() ? 0.3f * night : 0.0f, ang[3] = r > 0.0f ? 1.0f : 0.0f; // .w: the quad share, off at radius 0 so the edge is the game's
    D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, kDiscConst, &c[0][0], kLastConst - kDiscConst + 1);
    if (turnedOn) {
        D3D9Hooks::NewPixelShaderGeneration();
        LOG_INFO("[SunShadows] Soft edges: turned on after the shaders were made; they are rewritten at their next draw");
    }
}


uintptr_t ScanOnce(const BYTE* base, size_t size, const char* pattern) {
    const uintptr_t a = MemPatch::ScanPattern(base, size, pattern);
    if (!a) return 0;
    const uintptr_t next = a + 1, end = reinterpret_cast<uintptr_t>(base) + size;
    return MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(next), end - next, pattern) ? 0 : a;
}

uint32_t Operand(uintptr_t at) {
    uint32_t v = 0;
    MemPatch::ReadBytes(at, &v, 4);
    return v;
}

// shortcut: a structured exception in the game's rebuild is caught and logged, the game's state after it is not checked
bool CallRebuild(uint8_t* manager) {
    using Fn = void(__fastcall*)(uint8_t* self, void* edx);
    __try {
        reinterpret_cast<Fn>(g_rebuild)(manager, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Render thread, before a Present (the frame is finished; no scene is open)
void ApplySize(IDirect3DDevice9* dev) {
    if (!g_maxTexture.load() && dev) {
        D3DCAPS9 caps{};
        if (SUCCEEDED(dev->GetDeviceCaps(&caps))) g_maxTexture = static_cast<int>(std::min(caps.MaxTextureWidth, caps.MaxTextureHeight));
    }
    int want = g_wantSize.load();
    if (want > 8192 && dev) { // 16384 only where the card takes a texture that large (the game does not check)
        D3DCAPS9 caps{};
        if (FAILED(dev->GetDeviceCaps(&caps)) || caps.MaxTextureWidth < static_cast<DWORD>(want) || caps.MaxTextureHeight < static_cast<DWORD>(want)) {
            LOG_WARNING(std::format("[SunShadows] The graphics card takes textures up to {} only: shadow map 8192", caps.MaxTextureWidth));
            int asked = want;
            g_wantSize.compare_exchange_strong(asked, 8192); // a newer request from the menu wins; the next Present takes it
            want = 8192;
        }
    }
    if (want == g_appliedSize || !g_mapObj || !g_manager || !*g_manager) return;
    const uint32_t before = *reinterpret_cast<const uint32_t*>(g_mapObj + kMapCurrentSize);
    if (!g_appliedSize) g_gameSize = before;
    *reinterpret_cast<uint32_t*>(g_mapObj + kMapForcedSize) = static_cast<uint32_t>(want);
    g_appliedSize = want;
    SunRays::ForgetGameShadow(); // (its reference would keep the old map beside the new one)
    const bool ok = CallRebuild(*g_manager);
    LotLightBridge::ForgetSunShadowMap(); // the game released the map it had
    const uint32_t after = *reinterpret_cast<const uint32_t*>(g_mapObj + kMapCurrentSize);
    if (ok)
        LOG_INFO(std::format("[SunShadows] Shadow map {} -> {} (asked {}){}", before, after, want ? std::to_string(want) : std::string("the game's"),
                             want && after != static_cast<uint32_t>(want) ? ": the graphics card refused the size, the game took a smaller one" : ""));
    else
        LOG_ERROR("[SunShadows] The game's render target rebuild failed");
}

// Once, a minute after the world is first drawn (the lot's shaders are made by then): what the soft edges reached, each game
// shader once. The world's draw gate, so it fires without the sun fit's hook too
void LogReceiversOnce() {
    static ULONGLONG since = 0;
    static bool done = false;
    if (done || g_softSession.load() != 1 || (!since && g_sideSeen <= 1.0f && !WorldSession::InWorld())) return;
    const ULONGLONG now = GetTickCount64();
    if (!since) since = now;
    if (now - since < 60000) return;
    done = true;
    LOG_INFO(std::format("[SunShadows] Shadow receivers after a minute (distinct game shaders): {} rewritten ({} with their own depth test); left as the game's: {} past the "
                         "rewrite's limits, {} with another shadow test, {} ps_2_0 (not softened); {} made before Apex's hooks ({} of them rewritten at their first use)",
                         g_rewritten.load(), g_depthTests.load(), g_skipped.load(), g_otherForm.load(), g_ps2Left.load(), g_madeBefore.load(),
                         g_madeBeforeRewritten.load()));
}

void HookPresent() {
    if (g_presentHooked.exchange(true)) return;
    D3D9Hooks::RegisterPresent("SunShadows", [](D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
        ApplySize(ctx.device);
        ApplyHair();
        if (int pending = g_mapPending.load(); pending && (pending == 1) != MapView::IsOpen())
            g_mapPending.compare_exchange_strong(pending, pending == 1 ? 2 : 0); // a change made meanwhile starts over
        LogReceiversOnce();
        LogBushesOnce();
        return D3D9Hooks::HookAction::Continue;
    });
    D3D9Hooks::RegisterBeginScene("SunShadows", [](D3D9Hooks::DeviceContext& ctx) {
        UploadDisc(ctx.device);
        return D3D9Hooks::HookAction::Continue;
    });
}

void WriteFloat(float* at, float v) { MemPatch::WriteBytes(reinterpret_cast<uintptr_t>(at), {reinterpret_cast<const BYTE*>(&v), reinterpret_cast<const BYTE*>(&v) + 4}); }

uintptr_t CallTarget(uintptr_t site) {
    int32_t rel = 0;
    MemPatch::ReadBytes(site + 1, &rel, 4);
    return site + 5 + rel;
}

bool Retarget(uintptr_t site, uintptr_t to) {
    BYTE call[5] = {0xE8};
    const int32_t rel = static_cast<int32_t>(to - (site + 5));
    std::memcpy(call + 1, &rel, 4);
    return MemPatch::WriteCodeSuspended(site, call, 5);
}

void WriteMask(uint32_t mask) {
    if (!g_maskImm) return;
    BYTE b[4];
    std::memcpy(b, &mask, 4);
    MemPatch::WriteCodeSuspended(g_maskImm, b, 4);
}

} // namespace

const float* GameSunDir(const void* sky) {
    if (!sky || g_lowSunSky != reinterpret_cast<uintptr_t>(sky)) return nullptr;
    __try {
        return std::memcmp(static_cast<const uint8_t*>(sky) + 0x7F0, g_lowSunPut, sizeof(g_lowSunPut)) == 0 ? g_lowSunDir : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

float NightShare() { return g_handover.load() ? g_nightShare.load() : -1.0f; }

bool TreeReceive() { return g_treeReceive.load(std::memory_order_relaxed); }
bool BushCasters() { return g_bushGate != 0; }
bool LightMatrix(float m[16]) { return g_paramStore && g_treeManager && ReadLightMatrix(m); }

float ShadowDarkness() { return g_softWanted.load() && g_softSession.load() == 1 ? g_darkNow.load() : 1.0f; } // the rest of the scene follows it only with the rewritten shaders

bool Start(std::string* error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_started) return true;
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) {
        if (error) *error = "The game module could not be read";
        return false;
    }
    const uintptr_t reach = g_reachSite ? g_reachSite : ScanOnce(base, size, kReachPattern), mgr = ScanOnce(base, size, kManagerPattern);
    const uintptr_t rebuild = ScanOnce(base, size, kRebuildPattern), mapObj = ScanOnce(base, size, kMapObjPattern);
    const uintptr_t mapView = ScanOnce(base, size, kMapViewPattern);
    if (!reach) {
        if (error) *error = "The shadow reach code was not found in this game build";
        LOG_WARNING("[SunShadows] Shadow reach code not found once: off");
        return false;
    }
    // once the law's reads are redirected their operands are our jumps: the addresses and the game's pair are kept from then
    if (!g_reachSite) {
        g_far = reinterpret_cast<float*>(Operand(reach + kFarOperand));
        g_near = reinterpret_cast<float*>(Operand(reach + kNearOperand));
        if (!MemPatch::ReadBytes(reinterpret_cast<uintptr_t>(g_far), &g_farGame, 4) || !MemPatch::ReadBytes(reinterpret_cast<uintptr_t>(g_near), &g_nearGame, 4) ||
            !(g_farGame > 0.1f && g_farGame < 10.0f && g_nearGame > 0.1f && g_nearGame < 10.0f)) {
            if (error) *error = "The shadow reach values are not the game's";
            LOG_WARNING(std::format("[SunShadows] Reach values {} / {} are not the game's: off", g_farGame, g_nearGame));
            g_far = g_near = nullptr;
            return false;
        }
    }
    std::string parts = "reach";
    if (mapObj && mgr && rebuild) {
        g_mapObj = reinterpret_cast<uint8_t*>(Operand(mapObj + 1));
        g_manager = reinterpret_cast<uint8_t**>(Operand(mgr + kManagerOperand));
        g_rebuild = rebuild;
        parts += ", map size";
    } else {
        LOG_WARNING(std::format("[SunShadows] Map size code not found once (map {:#x}, manager {:#x}, rebuild {:#x}): the size stays the game's",
                                mapObj, mgr, rebuild));
    }
    if (mapView)
        for (uintptr_t p = mapView; p + 5 <= mapView + kMapViewWindow; p++)
            if (*reinterpret_cast<const BYTE*>(p) == 0xB8 && Operand(p + 1) == kMaskGame) {
                g_maskImm = p + 1;
                parts += ", map view";
                break;
            }
    if (!g_maskImm) LOG_WARNING("[SunShadows] Map view caster mask not found: map view shadows stay the game's");
    const uintptr_t fit = ScanOnce(base, size, kSunFitPattern), side = ScanOnce(base, size, kSidePattern);
    if (fit && side && *reinterpret_cast<const BYTE*>(fit + kSunFitCall) == 0xE8 && *reinterpret_cast<const BYTE*>(side + kSideCall) == 0xE8) {
        // a Stop that could not write a call back leaves it on our thunk: its saved target is kept, never the thunk itself
        const uintptr_t fitNow = CallTarget(fit + kSunFitCall), sideNow = CallTarget(side + kSideCall);
        if (sideNow != reinterpret_cast<uintptr_t>(&SetWidthThunk)) g_setWidthTarget = sideNow;
        if (fitNow != reinterpret_cast<uintptr_t>(&SunFitThunk)) g_fitTarget = fitNow;
        if (g_setWidthTarget && (sideNow == reinterpret_cast<uintptr_t>(&SetWidthThunk) || Retarget(side + kSideCall, reinterpret_cast<uintptr_t>(&SetWidthThunk))))
            g_sideSite = side + kSideCall;
        if (g_sideSite && g_fitTarget &&
            (fitNow == reinterpret_cast<uintptr_t>(&SunFitThunk) || Retarget(fit + kSunFitCall, reinterpret_cast<uintptr_t>(&SunFitThunk))))
            g_sunFitSite = fit + kSunFitCall, parts += ", soft edge in metres";
        if (const uintptr_t look = g_sunFitSite ? ScanOnce(reinterpret_cast<const BYTE*>(side), kLookWindow, kLookPattern) : 0) {
            const uintptr_t lookNow = CallTarget(look + kLookCall), thunk = reinterpret_cast<uintptr_t>(&LookAtInTexels);
            if (lookNow != thunk) g_lookTarget = lookNow;
            if (g_lookTarget && (lookNow == thunk || Retarget(look + kLookCall, thunk))) g_lookSite = look + kLookCall, parts += ", steady square";
        }
    }
    if (!g_sunFitSite) LOG_WARNING("[SunShadows] The shadow fit's calls were not found once: softness in map texels");
    if (g_sunFitSite && !g_reachSite) {
        const BYTE* r = reinterpret_cast<const BYTE*>(reach);
        if (r[kFarRead] == 0xD9 && r[kFarRead + 1] == 0x05 && r[kNearRead] == 0xD9 && r[kNearRead + 1] == 0x05) {
            BYTE farJmp[6] = {0xE9, 0, 0, 0, 0, 0x90}, nearJmp[6] = {0xE9, 0, 0, 0, 0, 0x90};
            const int32_t rf = MemPatch::CalculateRelativeOffset(reach + kFarRead, reinterpret_cast<uintptr_t>(&ReachFarThunk));
            const int32_t rn = MemPatch::CalculateRelativeOffset(reach + kNearRead, reinterpret_cast<uintptr_t>(&ReachNearThunk));
            std::memcpy(farJmp + 1, &rf, 4);
            std::memcpy(nearJmp + 1, &rn, 4);
            g_farScaled = g_farGame, g_nearScaled = g_nearGame;
            g_reachFarResume = reach + kFarRead + 6, g_reachNearResume = reach + kNearRead + 6;
            const MemPatch::CodeWrite w[] = {{reach + kFarRead, farJmp, 6, 6}, {reach + kNearRead, nearJmp, 6, 6}};
            if (MemPatch::WriteCodeBatchSuspended(w, 2)) g_reachSite = reach, parts += ", rain map kept";
        }
    }
    if (!g_reachSite) LOG_WARNING("[SunShadows] The reach law's reads were not redirected: Reach also widens the rain and snow cover map");
    g_reachEveryThread = g_reachSite && !g_sunFitSite ? 1 : 0;
    if (g_reachEveryThread) LOG_WARNING("[SunShadows] The shadow fit's call could not be marked: Reach also widens the rain and snow cover map this session");
    if (const uintptr_t night = ScanOnce(base, size, kNightDirPattern)) {
        g_nightResume = night + 5, g_nightBack = night + kNightDirBack;
        BYTE jmp[5] = {0xE9};
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&NightDirThunk) - (night + 5));
        std::memcpy(jmp + 1, &rel, 4);
        if (MemPatch::WriteCodeSuspended(night, jmp, 5)) g_nightSite = night, parts += ", moon direction";
    }
    if (!g_nightSite) LOG_WARNING("[SunShadows] The sky's night direction was not found once: Follow the moon stays off");
    // a Stop that could not write the game's bytes back leaves the jump in place: it is reused
    if (const uintptr_t low = g_lowSunSite ? 0 : ScanOnce(base, size, kLowSunPattern)) {
        BYTE jmp[kLowSunLen] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&LowSunThunk) - (low + 5));
        std::memcpy(jmp + 1, &rel, 4);
        std::memcpy(g_lowSunGame, reinterpret_cast<const void*>(low), kLowSunLen);
        g_lowSunConst = Operand(low + 4), g_lowSunResume = low + kLowSunLen;
        if (MemPatch::WriteCodeSuspended(low, jmp, kLowSunLen)) g_lowSunSite = low;
    }
    if (g_lowSunSite) g_lowSunOn = true, parts += ", low sun";
    else LOG_WARNING("[SunShadows] The sky's light direction was not found once: the low sun stays the game's");
    const uintptr_t gate = ScanOnce(base, size, kHairGatePattern), lookup = ScanOnce(base, size, kVariantLookupPattern);
    const uintptr_t tech = ScanOnce(base, size, kTechLookupPattern);
    if (gate && lookup && tech && *reinterpret_cast<const BYTE*>(gate + kHairGateCall) == 0xE8 && *reinterpret_cast<const BYTE*>(lookup + 0xB) == 0xE8 &&
        *reinterpret_cast<const BYTE*>(tech + 8) == 0xE8) {
        g_effectManagerPtr = Operand(lookup + 2);
        g_variantLookup = reinterpret_cast<LookupFn>(CallTarget(lookup + 0xB));
        g_techLookup = reinterpret_cast<TechFn>(CallTarget(tech + 8));
        const uintptr_t target = CallTarget(gate + kHairGateCall);
        if (target == reinterpret_cast<uintptr_t>(&HairShadowGate)) { // still ours (a Stop that could not write the call back)
            if (g_hairGateGame) g_hairGateSite = gate + kHairGateCall, parts += ", hair";
        } else {
            g_hairGateGame = target;
            if (Retarget(gate + kHairGateCall, reinterpret_cast<uintptr_t>(&HairShadowGate))) g_hairGateSite = gate + kHairGateCall, parts += ", hair";
        }
    }
    if (!g_hairGateSite) LOG_WARNING("[SunShadows] The shadow pass's hair test was not found once: hair stays without shadows");
    if (const uintptr_t trees = ScanOnce(base, size, kTreePassPattern); trees && *reinterpret_cast<const BYTE*>(trees + kTreePassCall) == 0xE8) {
        const uintptr_t target = CallTarget(trees + kTreePassCall);
        const BYTE* t = reinterpret_cast<const BYTE*>(target);
        if (target == reinterpret_cast<uintptr_t>(&TreeRendererThunk)) { // still ours (a Stop that could not write the call back)
            if (g_treeGetter) g_treeSite = trees + kTreePassCall, parts += ", tree casters";
        } else if (t[0] == 0xA1 && t[5] == 0xC3) { // mov eax, [renderer]; ret
            g_treeGetter = target;
            if (Retarget(trees + kTreePassCall, reinterpret_cast<uintptr_t>(&TreeRendererThunk))) g_treeSite = trees + kTreePassCall, parts += ", tree casters";
        }
    }
    if (!g_treeSite) LOG_WARNING("[SunShadows] The shadow pass's tree draw was not found once: trees cast as in the game");
    // the jne's 4 bytes only, inside one 16-byte block, so a fetch sees the old or the new target; never written back live
    if (const uintptr_t skip = ScanOnce(base, size, kBushSkipPattern); skip && ((skip + kBushRel) & 15) <= 12) {
        const uintptr_t rel = skip + kBushRel, target = skip + kBushDraw + static_cast<int32_t>(Operand(rel));
        if (target == reinterpret_cast<uintptr_t>(&BushCasterStub)) { // still ours (a Stop that could not write it back)
            if (g_bushSkip) g_bushSite = rel, parts += ", bush casters";
        } else {
            const int32_t to = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&BushCasterStub) - (skip + kBushDraw));
            g_bushSkip = target, g_bushDraw = skip + kBushDraw;
            if (MemPatch::WriteCodeSuspended(rel, reinterpret_cast<const BYTE*>(&to), 4)) g_bushSite = rel, parts += ", bush casters";
        }
    }
    if (!g_bushSite) LOG_WARNING("[SunShadows] The shadow pass's shrub skip was not found once: bushes cast as in the game");
    if (const uintptr_t store = ScanOnce(base, size, kParamStorePattern); store && g_treeSite && ScanOnce(base, size, kLightHandlePattern))
        g_paramStore = Operand(store + kParamStoreOperand), parts += ", shadows on trees";
    else LOG_WARNING("[SunShadows] The shadow pass's light matrix was not found once: trees take no shadows");
    if (const uintptr_t pass = DevSwitches::LampShadowProbe() ? ScanOnce(base, size, kSunPassPattern) : 0; pass && *reinterpret_cast<const BYTE*>(pass + kSunPassCall) == 0xE8) {
        const uintptr_t target = CallTarget(pass + kSunPassCall);
        if (target == reinterpret_cast<uintptr_t>(&SunPassProbe)) { // still ours (a Stop that could not write the call back)
            if (g_sunPass) g_probeSite = pass + kSunPassCall;
        } else if (g_sunPass = target; Retarget(pass + kSunPassCall, reinterpret_cast<uintptr_t>(&SunPassProbe))) {
            g_probeSite = pass + kSunPassCall;
        }
        LOG_INFO(g_probeSite ? "[LampShadowProbe] On: the sun caster pass is timed" : "[LampShadowProbe] The sun caster pass's call could not be redirected");
    }
    g_started = true;
    g_status = "On: " + parts;
    LOG_INFO(std::format("[SunShadows] On ({}): reach {:#010x} (near {}, far {}), map {:#010x}, manager {:#010x}, rebuild {:#010x}, map view {:#010x}",
                         parts, reach, g_nearGame, g_farGame, reinterpret_cast<uintptr_t>(g_mapObj), reinterpret_cast<uintptr_t>(g_manager), g_rebuild,
                         g_maskImm));
    HookPresent();
    return true;
}

void Stop() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_started) return;
    WriteFloat(g_far, g_farGame);
    WriteFloat(g_near, g_nearGame);
    g_farScaled = g_farGame, g_nearScaled = g_nearGame; // the redirected reads stay in place: the game's pair on every thread
    if (g_sunFitSite && Retarget(g_sunFitSite, g_fitTarget)) g_sunFitSite = 0;
    if (g_sideSite && Retarget(g_sideSite, g_setWidthTarget)) g_sideSite = 0;
    if (g_lookSite && Retarget(g_lookSite, g_lookTarget)) g_lookSite = 0;
    g_followMoon = false;
    g_hairWanted = false; // the variants go back at the next Present (render thread)
    // the game's call back: until the variants are restored the gate is not asked, so their drawables keep the game's test
    if (g_hairGateSite && Retarget(g_hairGateSite, g_hairGateGame)) g_hairGateSite = 0;
    g_treeWanted = false;
    g_treeReceive = false;
    if (g_treeSite && Retarget(g_treeSite, g_treeGetter)) g_treeSite = 0;
    g_bushGate = 0;
    if (g_bushSite) {
        const int32_t game = static_cast<int32_t>(g_bushSkip - g_bushDraw);
        if (MemPatch::WriteCodeSuspended(g_bushSite, reinterpret_cast<const BYTE*>(&game), 4)) g_bushSite = 0;
    }
    if (g_probeSite && Retarget(g_probeSite, g_sunPass)) g_probeSite = 0;
    if (g_nightSite && MemPatch::WriteCodeSuspended(g_nightSite, kNightDirGame, sizeof(kNightDirGame))) g_nightSite = 0;
    // shortcut: a paused game keeps the floored 0x7F0 until its next sky update, which rewrites it (the sky may be freed: not written here)
    g_lowSunOn = false;
    g_shadowLength = 1.0f;
    if (g_lowSunSite && MemPatch::WriteCodeSuspended(g_lowSunSite, g_lowSunGame, kLowSunLen)) g_lowSunSite = 0;
    g_lowSunSky = 0;
    g_handover = false, g_nightShare = -1.0f;
    g_capScale = 1.0f;
    g_softWanted = false;
    g_softness = 0.0f; // the rewritten shaders keep running (each with its m fetches) with the game's edge
    g_darkness = 1.0f;
    g_nightDarkness = 1.0f;
    WriteMask(kMaskGame);
    g_wantSize = 0;
    g_status = "Off";
    g_started = false;
    LOG_INFO("[SunShadows] Off: the game's shadows (the map size at the next frame)");
}

void Apply(const Settings& s) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_started) return;
    const float k = std::clamp(s.reach, 1.0f, 4.0f);
    const float kNear = 1.0f + (k - 1.0f) * kNearReachShare;
    if (g_reachSite) { // only the sun's fit reads them; the game's globals stay the game's
        g_farScaled = g_farGame * k, g_nearScaled = g_nearGame * kNear;
    } else {
        WriteFloat(g_far, g_farGame * k);
        WriteFloat(g_near, g_nearGame * kNear);
    }
    g_capScale = k / kNear;
    const float side = g_sunFitSite ? g_sideSeen : 0.0f;
    const float rUv = RadiusUv(std::clamp(s.softness, 0.0f, 1.0f), side, MapSize());
    const float radius = side > 1.0f ? rUv * side : kMaxRadiusMetres * std::clamp(s.softness, 0.0f, 1.0f);
    g_softWanted = true; // a session decided off turns on at the next BeginScene (UploadDisc)
    g_softness = std::clamp(s.softness, 0.0f, 1.0f);
    g_darkness = std::clamp(s.darkness, 0.0f, 1.0f);
    g_nightDarkness = std::clamp(s.nightDarkness, 0.0f, 1.0f);
    g_followMoon = s.followMoon && g_nightSite;
    g_shadowLength = std::clamp(s.shadowLength, 1.0f, 3.0f); // acts only where the low-sun site is patched (g_lowSunOn)
    g_hairWanted = s.hairShadows;
    WriteMask(s.mapViewTrees ? kMaskAll : kMaskGame);
    const bool trees = s.treeCasters && g_treeSite;
    if (trees && !g_treeWanted.exchange(true)) g_treeLogPending = true; // the first pass after turning it on says what it added
    if (!trees) g_treeWanted = false, g_treesAdded = 0;
    g_treeReceive = s.treeReceive && g_paramStore && g_treeSite;
    g_bushGate = s.bushCasters && g_bushSite ? 1 : 0;
    const int size = s.mapSize == 2048 || s.mapSize == 4096 || s.mapSize == 8192 || s.mapSize == 16384 ? s.mapSize : 0;
    g_wantSize = size;
    const float wallX = SoftDisc::WallWiden(rUv, MapSize()).g; // a wall's edge over the ground's at a high sun
    LOG_INFO(std::format("[SunShadows] Reach x{:.2f}, map size {}, soft edge {:.3f} m, side {:.0f} m, walls x{:.2f}, darkness {:.0f}% (night {:.0f}%{}), map view casters {}", k,
                         size ? std::to_string(size) : std::string("the game's"), radius, side, wallX,
                         g_darkness.load() * 100.0f, g_nightDarkness.load() * 100.0f, g_followMoon.load() ? ", following the moon" : "", s.mapViewTrees ? "all" : "the game's") +
             (g_shadowLength.load() > 1.0f ? std::format(", shadows x{:.2f}", g_shadowLength.load()) : std::string()) +
             (trees ? ", tree shadows on plants" : "") + (g_bushGate ? ", bush shadows" : "") + (g_treeReceive.load() ? ", shadows on trees" : ""));
}

int MaxMapSize() { return g_maxTexture.load(); }
int GameMapSize() { return static_cast<int>(g_appliedSize || !g_mapObj ? g_gameSize.load() : *reinterpret_cast<const uint32_t*>(g_mapObj + kMapCurrentSize)); }

bool Has(Part part) {
    if (!g_started) return true;
    switch (part) {
    case Part::TreeCasters: return g_treeSite != 0;
    case Part::BushCasters: return g_bushSite != 0;
    case Part::TreeReceive: return g_paramStore && g_treeSite;
    case Part::MapView: return g_maskImm != 0;
    case Part::Hair: return g_hairGateSite != 0;
    case Part::FollowMoon: return g_nightSite != 0;
    }
    return true;
}

void SetMoonlightLink(void (*open)()) { g_moonLink = open; }

bool BodyHairNeedsRestart() { const int s = g_bodyHairSession.load(); return s >= 0 && (s == 1) != NightLighting::BodyHairFix(); }
bool NaturalSimsNeedsRestart() { const int s = g_naturalSession.load(); return s >= 0 && (s == 1) != NightLighting::NaturalSims(); }
bool NaturalSims() { return NightLighting::NaturalSims(); }
bool Rewritten(IDirect3DPixelShader9* ps) {
    std::lock_guard<std::mutex> lock(g_codeMutex);
    return RewriteOf(ps) != nullptr;
}

std::string StatusText() {
    std::lock_guard<std::mutex> lock(g_mutex);
    const std::string soft = std::format("soft edges: {} shaders rewritten, {} left as the game's, {} baked shadows darkened, {} lifted by lamps, {} specular shadowed, {} walls widened, {} own depth tests softened", g_rewritten.load(), g_skipped.load(), g_bakedDarkened.load(), g_lampLifted.load(), g_glintsShadowed.load(), g_wallsWidened.load(), g_depthTests.load());
    const std::string sims = std::format("; body hair fix: {} masks, {} eye catch lights; natural Sims: {} skin ambients, {} reflections", g_bodyHairMasks.load(),
                                         g_eyeFloors.load(), g_naturalDesat.load(), g_naturalSpec.load());
    const std::string trees = g_treeWanted.load() ? std::format("; trees added as casters: {}", g_treesAdded.load()) : std::string();
    if (!g_started || !g_mapObj) return g_status + "; " + soft + sims + trees;
    return std::format("{}; shadow map {}; {}{}{}", g_status, *reinterpret_cast<const uint32_t*>(g_mapObj + kMapCurrentSize), soft, sims, trees);
}

} // namespace SunShadows

namespace {

constexpr int kSizes[] = {0, 2048, 4096, 8192, 16384};
constexpr float kReaches[] = {1.0f, 2.0f, 3.0f};

class SunShadowsPatch;
SunShadowsPatch* g_sunShadowsPatch = nullptr; // the registered instance (DrawGroup, PutBack)

class SunShadowsPatch : public ApexPatch {
  public:
    SunShadowsPatch() : ApexPatch(SunShadows::kName, nullptr) {
        g_sunShadowsPatch = this;
        RegisterNamedEnumSetting(&size_, "mapSize", 0, "Shadow map size", {"game", "2048", "4096", "8192", "16384"});
        RegisterNamedEnumSetting(&reach_, "reach", 1, "How far shadows reach", {"game", "far", "veryFar"});
        RegisterFloatSetting(&softness_, "softness", SettingWidget::Slider, 0.5f, 0.0f, 1.0f, "Shadow edge softness; 0 = the game's");
        RegisterFloatSetting(&darkness_, "darkness", SettingWidget::Slider, 1.0f, 0.0f, 1.0f, "How dark shadows are; 1 = the game's");
        RegisterFloatSetting(&nightDarkness_, "nightDarkness", SettingWidget::Slider, 1.0f, 0.0f, 1.0f, "How dark moonlit shadows are; 1 = the game's");
        RegisterFloatSetting(&shadowLength_, "shadowLength", SettingWidget::Slider, 1.0f, 1.0f, 3.0f, "How long sun shadows are; 1 = the game's");
        RegisterBoolSetting(&followMoon_, "followMoon", true, "Night shadows point away from the moon in the sky");
        RegisterBoolSetting(&hairShadows_, "hairShadows", true, "Sims' hair casts sun and moon shadows");
        RegisterBoolSetting(&mapViewTrees_, "mapViewTrees", true, "Trees cast shadows in map view");
        RegisterBoolSetting(&treeCasters_, "treeCasters", true, "Trees cast their shadows onto bushes and plants");
        RegisterBoolSetting(&bushCasters_, "bushCasters", true, "Bushes cast shadows in sunlight and moonlight, like trees");
        RegisterBoolSetting(&treeReceive_, "treeReceive", true, "Trees and trunks receive sun and moon shadows");
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!SunShadows::Start(&error)) return Fail(error);
        SunShadows::Apply(Current());
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        SunShadows::Stop();
        isEnabled = false;
        return true;
    }

    // Applied live (no reinstall): a value write; a new map size is rebuilt before the next Present
    void Update() override {
        if (!pendingReinstall.exchange(false) || !isEnabled) return;
        SunShadows::Apply(Current());
    }

    // The three groups in one card, each under its label (Atmosphere > Shadows draws each in its own card: RenderGroup)
    void RenderCustomUI() override {
        static const char* const kGroups[] = {"Reach and detail", "Sun and moon", "Trees, plants and hair"};
        for (int g = 0; g < 3; g++) {
            ApexUi::CardGroup(kGroups[g]);
            RenderGroup(g);
        }
    }

    // One group's rows: 0 Reach, Detail, Softness; 1 the sun and moon rows; 2 trees, plants and hair
    void RenderGroup(int group) {
        SAFE_IMGUI_BEGIN();
        using SunShadows::Has;
        using SunShadows::Part;
        constexpr const char* kMissing = "Not available on this game version";
        // A switch whose game code was not found: greyed, saying so (its setting is kept)
        const auto partSwitch = [&](Part part, const char* label, bool* v, const char* desc, const char* info, const char* key, bool def) {
            const bool has = Has(part);
            ApexUi::SetNextRowInfo(info, key);
            ApexUi::BeginGreyed(!has, kMissing);
            const bool c = ApexUi::SwitchRow(label, v, has ? desc : kMissing, def);
            ApexUi::EndGreyed();
            return c;
        };

        bool changed = false;
        if (group == 0) {
            static const char* const kReachLabels[] = {"Game", "Far", "Very far"};
            ApexUi::SetNextRowInfo("Shadow area around the camera: the game's, or 2 or 3 times as wide; raise Detail with it", "reach");
            changed = ApexUi::SegmentedRow("Reach", "How far from the camera shadows are drawn", "##Reach", &reach_, kReachLabels, IM_COUNTOF(kReachLabels),
                                           nullptr, nullptr, 1);
            // 16384 is listed only where the card takes it; one that still asks for it (a profile from another PC) gets the fix
            // the game's own size beside its name, so a choice under it is seen to be one
            const int gameSize = SunShadows::GameMapSize();
            const std::string game = gameSize ? std::format("{} ({})", I18n::Tr("Game setting"), gameSize) : std::string(I18n::Tr("Game setting"));
            const char* const kSizeLabels[] = {game.c_str(), "2048", "4096", "8192", "16384"};
            const int cardMax = SunShadows::MaxMapSize();
            const bool tooBig = cardMax > 0 && cardMax < 16384;
            const bool overLimit = tooBig && size_ == 4;
            const int fit = std::min(cardMax, 8192);
            ApexUi::SetNextRowInfo("Size of the shadow map, from the game's option up to 16384", "mapSize");
            changed |= ApexUi::SelectRow("Detail", "Sharper shadows, using more graphics memory", "##Detail", &size_, kSizeLabels,
                                         tooBig && !overLimit ? 4 : 5, 220.0f, 0);
            if (overLimit && ApexUi::NoteAction(ApexUi::IconId::TriangleAlert, I18n::Trf("Your graphics card stops at {}, so {} is used", cardMax, fit).c_str(),
                                                (I18n::Trf("Use {}", fit) + "##UseFit").c_str(), ApexUi::IconId::Check, true, VioletTheme::kWarning)) {
                size_ = fit >= 8192 ? 3 : fit >= 4096 ? 2 : 1;
                changed = true;
            }
            ApexUi::SetNextRowInfo("Size of the blur on shadow edges, 0 to 100%, sun and moon", "softness");
            changed |= ApexUi::SliderPercent("Softness", &softness_, 0.0f, 1.0f, "How soft shadow edges are; 0% is the game's sharp edge", 0.5f);
        } else if (group == 1) {
            ApexUi::SetNextRowInfo("Sun height for shadows, 100 to 300%, by day; shading shifts too; 100% is the game's", "shadowLength");
            changed |= ApexUi::SliderPercent("Shadow length", &shadowLength_, 1.0f, 3.0f, "Longer shadows, as from a lower sun, by day", 1.0f);
            ApexUi::SetNextRowInfo("Strength of sun shadows, 0 to 100%, by day", "darkness");
            changed |= ApexUi::SliderPercent("Shadow darkness", &darkness_, 0.0f, 1.0f, "How dark shadows are by day; 100% is the game's", 1.0f);
            ApexUi::SetNextRowInfo("Moon shadow strength, 0 to 100%, at night; the shaded side: Night › Shaded side at night", "nightDarkness");
            changed |= ApexUi::SliderPercent("Moon shadow darkness", &nightDarkness_, 0.0f, 1.0f, "How dark moon shadows are at night", 1.0f);
            changed |= partSwitch(Part::FollowMoon, "Follow the moon", &followMoon_, "Night shadows point away from the moon in the sky",
                                  "Direction of moon shadows: from the moon you see instead of the game's mirrored sun", "followMoon", true);
            // Moonlight is Night Lights' setting (Atmosphere > Night)
            if (NightLighting::NoMoonlight() && SunShadows::g_moonLink &&
                ApexUi::NoteAction(ApexUi::IconId::Info, "Moonlight is off: night shadows show only at dusk and dawn", "Night##Moonlight", ApexUi::IconId::ArrowRight))
                SunShadows::g_moonLink();
        } else {
            changed |= partSwitch(Part::TreeReceive, "Shadows on trees", &treeReceive_, "Large trees and trunks receive sun and moon shadows",
                                  "Large trees and trunks get the sun and moon shadow; the game always draws them lit", "treeReceive", true);
            changed |= partSwitch(Part::TreeCasters, "Tree shadows on plants", &treeCasters_, "Trees cast their shadows onto bushes and plants",
                                  "Adds the trees the game leaves out of the shadow, so plants under them get shade", "treeCasters", true);
            changed |= partSwitch(Part::BushCasters, "Bush shadows", &bushCasters_, "Bushes cast shadows in sunlight and moonlight, like trees",
                                  "Adds bushes to the sun and moon shadow, drawn with the trees' own shapes", "bushCasters", true);
            changed |= partSwitch(Part::Hair, "Hair shadows", &hairShadows_, "Sims' hair casts a shadow that follows its strands",
                                  "Hair casts sun and moon shadows cut out by its strands; Sims already loaded change at once", "hairShadows", true);
            if (partSwitch(Part::MapView, "Tree shadows in map view", &mapViewTrees_, "Trees keep their shadows when you zoom out to the map",
                           "Every tree casts its shadow in the map view", "mapViewTrees", true)) {
                SunShadows::g_mapPending = 1;
                changed = true;
            }
            if (SunShadows::g_mapPending.load() && !ApexUi::FilterActive()) ApexUi::IconNote(ApexUi::IconId::Clock, "Shows the next time you open the map view");
        }
        if (changed) NotifySettingChanged();
    }

    void RenderDeveloperUI() override {
        SAFE_IMGUI_BEGIN();
        ImGui::TextDisabled("%s", SunShadows::StatusText().c_str());
    }

    // Every row back to its default (the switch stays): the page's Put back Shadows
    void PutBack() {
        const bool map = mapViewTrees_;
        toml::table d;
        DefaultsToToml(d);
        ApplyTableLive(d);
        if (mapViewTrees_ != map) SunShadows::g_mapPending = 1;
    }

  private:
    SunShadows::Settings Current() const {
        SunShadows::Settings s;
        s.mapSize = kSizes[std::clamp(size_, 0, 4)];
        s.reach = kReaches[std::clamp(reach_, 0, 2)];
        s.shadowLength = shadowLength_;
        s.softness = softness_;
        s.darkness = darkness_;
        s.nightDarkness = nightDarkness_;
        s.followMoon = followMoon_;
        s.hairShadows = hairShadows_;
        s.mapViewTrees = mapViewTrees_;
        s.treeCasters = treeCasters_;
        s.bushCasters = bushCasters_;
        s.treeReceive = treeReceive_;
        return s;
    }

    int size_ = 0;
    int reach_ = 1;
    float shadowLength_ = 1.0f;
    float softness_ = 0.5f;
    float darkness_ = 1.0f;
    float nightDarkness_ = 1.0f;
    bool followMoon_ = true;
    bool hairShadows_ = true;
    bool mapViewTrees_ = true;
    bool treeCasters_ = true;
    bool bushCasters_ = true;
    bool treeReceive_ = true;
};

} // namespace

void SunShadows::DrawGroup(int group) {
    if (g_sunShadowsPatch) g_sunShadowsPatch->RenderGroup(group);
}

void SunShadows::PutBack() {
    if (g_sunShadowsPatch) g_sunShadowsPatch->PutBack();
}

APEX_REGISTER_FEATURE(SunShadowsPatch,
                      {.displayName = "Sun Shadows",
                       .description = "The sun's and moon's shadows reach farther from the camera, with sharper detail and softer edges; trees keep their "
                                      "shadows in map view. "
                                      "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Graphics",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_ALL,
                       .technicalDetails = {"Reach: the far end of the shadow camera's distance law (0x0115B8C4 = 0.8) is scaled by the reach and the near end "
                                            "(0x0115B8C0 = 2) by a quarter of that gain, for the sun's fit only: the law's two reads return the scaled pair on the "
                                            "thread inside the sun's fit (0x006EBEAB), so the rain and snow cover map (0x006EC010) keeps the game's.",
                                            "Map size: the sun map's own size field (0x0115B3C4 + 0x14) is set, then the game's render target rebuild "
                                            "(0x006E31E0) runs before a Present; 16384 only where the card takes it.",
                                            "Softness and darkness: each hardware-filtered shadow fetch (texldp from s5) of a ps_3_0 shader is rewritten "
                                            "at creation into points of a turned 12-point disc shared with the 2x2 quad (c208..c222); terrain's baked "
                                            "sun term is darkened too; GetFunction gives the game's code.",
                                            "Night: darkness blends to Night shadows by the sky's smooth night (sky+0x780); Follow the moon jumps over "
                                            "the sky's night branch (0x00C150C1) to point sky+0x7F0 away from the drawn moon.",
                                            "Hair: the shadow pass's drawable test (0x006F673C) passes patched SimHair variants, which get the "
                                            "flag 0x400 and simskin's alpha-tested SimShadow technique.",
                                            "Shadow length: on the sky's day branch, where its light (sky+0x7F0, after the SkyCommon skew 0x9B4 and minimum "
                                            "0x9B8 at 0x00C14F2E) meets the low-sun floor (0x00C15103), the light's height tangent is divided by the "
                                            "length, azimuth kept; the floor then runs on it. Nothing is written at 100% or when the low-sun site was not found.",
                                            "Map view: the caster mask 0x7BFFF000 becomes 0x7FFFF000 (0x00963900).",
                                            "Tree shadows on plants: the sun shadow pass's call of the SpeedTree renderer getter (0x006EC4EC) "
                                            "returns a stand-in that draws the game's tree list (drawlist+0x120), then the camera drawlist's "
                                            "full-detail trees it lacks, through the renderer's vtable+8 (0x007135B0).",
                                            "Bush shadows: the SpeedTree draw's shadow-pass skip of shrub and cover models (0x00710C01, "
                                            "+0x537) jumps to a stub that lets shrubs (model +0x17C = 2) through to the game's shadow "
                                            "geometry (0x00710C0D); only the jump's 4-byte target is written, once, and the switch is a flag.",
                                            "Shadows on trees: the large-tree shaders (no shadow in any variant) get a copy whose vertex "
                                            "shader writes the shadow position from the WorldToLightSpaceMatrix the pass binds ([manager+0x204] "
                                            "in the parameter store) and whose pixel shader takes four hardware-compared s5 taps on the sun share "
                                            "only; drawn with the frame's shadow map.",
                                            "Body hair fix: in simskin pixel shaders the mask chain dp3(|skin - diffuse|) -> add_sat -0.1 -> x10 gets a "
                                            "dead zone of 0.01 and a slope of 40 (its two def values); simeyes' catch light (alpha + material - 0.75) "
                                            "gets max(x, 0.25). Found by code, at creation, for the session.",
                                            "Natural Sim lighting: in Sim skin pixel shaders the outdoor ambient's 50% lerp towards luma (0.21, 0.69, "
                                            "0.12) becomes 25%, and the reflection term that kept only the specular cube's alpha takes its hue, "
                                            "min(rgb / luma, 2); at creation, for the session. Indoors, room-mode Sim skin's ambient cube takes the "
                                            "hue of the room's ambient (room+0x110) through the Rooms at Night cube-tint copy, by day too."}})
