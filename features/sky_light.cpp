// Sky & Light (see sky_light.h and docs/features/sky-and-light.md). Credits: @loinyx
//
// Engine layout used (TS3W.exe 1.67.2):
// - WM = [0x011ECBC4]; T (weather timeline) = [WM+0x74] + 0x10; sky = [WM+0x64]; LightingCommon blocks at G = 0x011D08D0:
//   current +0x00, fade start +0x50, target +0xA0, saved (Create a Sim) +0xF0, each 0x50 bytes; fade length +0x140, time +0x144.
// - Weather w: block B_w = T + 0x10 + w*0x1A0; curves at B_w+0xA0+k*0x10, clouds at B_w+0x20j+0x10L, cloud visibility
//   +0x160, sharpness +0x168, scroll +0x170, Star / Manmade / Probability / DaytimeBloom +0x190..0x19C.
// - FUN_00C16DD0 (thiscall: [ecx] begin, [ecx+4] end; out*, float time; ret 8): count <= 1 gives red, clamps at both
//   ends, binary search, else a single-precision lerp (FUN_00C165E0). Touches eax, edx, xmm0..3 only.
#include "sky_light.h"
#include "sky_hours.h"
#include "sky_light_data.h"
#include "sky_style.h"
#include "sky_style_files.h"
#include "sky_style_import.h"
#include "dbpf_read.h"
#include "sky_light_lamps.h"
#include "sea_patches.h"
#include "lot_lighting_motion.h"
#include "room_light_queue.h"
#include "world_session.h"
#include "lot_light_bridge.h"
#include "night_colour.h"
#include "night_lighting.h"
#include "object_light_bridge.h"
#include "patch_base.h"
#include "apex_version.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "hook_guard.h"
#include "build_flavor.h"
#include "d3d9_hooks.h"
#include "game_addresses.h"
#include "game_version.h"
#include "overlay.h"
#include "screen_control.h"
#include "memory_patch.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ui/i18n.h"
#include "ui/icons.h"
#include "ui/violet_theme.h"
#include "ui/widgets.h"
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace SkyLight {
namespace {

// Game code and globals: Steam 1.67.2's fixed addresses, other builds' from the signature scan (groups "SkyLight",
// "SkyTextures", "SkyWater"; docs/engine/game-versions.md). EntryFlag: an object's lights solved again by its id (after a
// move); SunScaleK / AmbientScaleK: the parser's factors 0.35 / 0.75.
using AddrId = GameAddr::Id;
uintptr_t At(AddrId id) { return GameAddr::Get(id); }
uintptr_t Blocks() { return At(AddrId::LightBlocks); } // G: the LightingCommon blocks
uintptr_t PondBase() { return At(AddrId::PondBlock) ? At(AddrId::PondBlock) - 0x10 : 0; } // the lot pond globals Pond.ini's offsets count from
static_assert(kEtherealPicturesResource == APEX_RC_SKY_ETHEREAL_PICTURES);

// ---- guarded memory ----
bool ReadU(uintptr_t a, uintptr_t& v) {
    if (a < 0x10000) return false;
    __try { v = *reinterpret_cast<const uintptr_t*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadF(uintptr_t a, float& v) {
    if (a < 0x10000) return false;
    __try { v = *reinterpret_cast<const float*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteF(uintptr_t a, float v) {
    if (a < 0x10000) return false;
    __try { *reinterpret_cast<float*>(a) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteU(uintptr_t a, uintptr_t v) {
    if (a < 0x10000) return false;
    __try { *reinterpret_cast<uintptr_t*>(a) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadB(uintptr_t a, BYTE& v) {
    __try { v = *reinterpret_cast<const BYTE*>(a); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteB(uintptr_t a, BYTE v) {
    __try { *reinterpret_cast<BYTE*>(a) = v; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Same(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
bool CopyRaw(void* dst, uintptr_t src, size_t n) {
    __try { std::memcpy(dst, reinterpret_cast<const void*>(src), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The world's own keys of a slot: T + 16*slot holds the game's {begin, end} (what CurveThunk gets in ECX). Read on the
// thread that reads the curves, or after a weather load: the vectors are not reallocated under it.
GameCurve WorldCurves(uintptr_t t) {
    return [t](int slot, std::vector<Key>& out) {
        uintptr_t b = 0, e = 0;
        if (!t || !ReadU(t + 16 * slot, b) || !ReadU(t + 16 * slot + 4, e) || !b || e <= b || (e - b) % sizeof(Key) || (e - b) / sizeof(Key) > 4096) return false;
        out.resize((e - b) / sizeof(Key));
        return CopyRaw(out.data(), b, e - b);
    };
}

// ---- state (one lock; g_slots is also read lock-free by the curve thunk) ----
SRWLOCK g_lock = SRWLOCK_INIT;
struct Lock {
    Lock() { AcquireSRWLockExclusive(&g_lock); }
    ~Lock() { ReleaseSRWLockExclusive(&g_lock); }
};
std::shared_ptr<const CompiledStyle> g_look; // the style the hooks apply (null = the game's)
// Replaced styles: the curve thunk may still be reading one's slots on the game thread, so they are freed only 2 s
// later, by that thread (Tick, the weather load) or with no world loaded or no code site written (Service)
struct Retired {
    std::shared_ptr<const CompiledStyle> style;
    DWORD tick;
};
std::vector<Retired> g_retired;
void FreeRetired() {
    const DWORD now = GetTickCount();
    std::erase_if(g_retired, [now](const Retired& r) { return now - r.tick >= 2000; });
}
struct Saved {
    uintptr_t addr;
    float game, ours;
};
struct Snap {
    uintptr_t base = 0;
    std::vector<Saved> v;
};
Snap g_weather, g_sky;
Snap g_ext; // ExteriorLightData scales G+0x220 / G+0x228
float g_gameLight[2][kLightingFields] = {}; // the game's LightingCommon values per section
bool g_haveLight[2] = {};
int g_lastSection = -1;  // last parsed: 0 [Lighting], 1 [Lighting1], 2 another section (left alone), -1 unknown (taken as 0)
int g_savedSection = -1; // the section that was current when Create a Sim saved it (n = -1)
bool g_saveArmed = false; // saved block G+0xF0 is waiting for its restore (n = -2)
DWORD g_gameThread = 0;

// What a switch leaves to the render thread (Present, outside the lock): they evaluate the sky, which would re-enter
// the curve thunk under the lock. Set wherever the switch ran, the pump fallback included; only flags there.
enum : LONG { kAfterExt = 1, kAfterWorld = 2 };
std::atomic<LONG> g_after{0};
// The request generation whose lighting switch takes the edit fade (0.25 s), not the game's 5 s: the page's hold eye,
// which must show at once. Tied to g_reqSeq so a hold that switched nothing cannot speed up a later pick. Under g_lock.
LONG g_quickSeq = 0;
// The hold eye shows the game's sky (pump thread, under g_pump): the code sites stay written meanwhile
bool g_held = false;

// Requests from the menu (pump thread), carried out on the thread that reads the curves. g_reqSeq is the generation of
// style plus edits: every Request bumps it and only the newest g_want is published, so a slider drag is applied at most
// once per sky update. g_want under g_lock; the raw pointers only tell AfterSwitch whether a switch is pending.
std::shared_ptr<const CompiledStyle> g_want;
std::atomic<const CompiledStyle*> g_wantRaw{nullptr}, g_lookRaw{nullptr};
volatile LONG g_reqSeq = 0, g_doneSeq = 0;
DWORD g_reqTick = 0;
void RequestLocked(std::shared_ptr<const CompiledStyle> style) {
    g_wantRaw = style.get();
    g_want = std::move(style);
    g_reqTick = GetTickCount();
    InterlockedIncrement(&g_reqSeq);
}

const CurveRef* volatile g_slots = nullptr; // null = Game

// Sky pictures: what the applied style draws, resource << 16 | kinds carried << 8 | kinds on; 0 = none (set with g_look,
// read at Present)
std::atomic<uint32_t> g_picWant{0};
std::shared_ptr<const std::vector<unsigned char>> g_picData; // (under g_lock) a style file's pictures for g_picWant; null: its RCDATA
// The live sky whose textures are swapped (under g_lock): read from the world manager every Present while the sky release
// site is written, cleared by that release (SkyReleaseThunk) and when that site goes back
uintptr_t g_picSky = 0;
// The sky the release hook last let go (under g_lock): never taken, though the world manager may still point at it
uintptr_t g_picFreed = 0;
std::atomic<uint32_t> g_picShown{0}; // the g_picWant the copies were made for (Present); 0 once DropPictures ran
// Why the style's pictures cannot be drawn (the menu greys their rows): the sky release site taken by another mod
// (Install), the copies not made (Present)
std::atomic<bool> g_picSiteBusy{false}, g_picFailed{false};
std::atomic<bool> g_waterSiteBusy{false}; // a water parser site taken by another mod: the Water card greyed
// Every "SkyWater" address known (Steam 1.67.2: always), settled once the scan ran: else no water is written
bool WaterCode() {
    static std::atomic<int> known{-1};
    if (GameAddr::IsFixed()) return true;
    int k = known.load(std::memory_order_relaxed);
    if (k < 0 && GameAddr::Resolved()) known.store(k = GameAddr::GroupAvailable("SkyWater") ? 1 : 0, std::memory_order_relaxed);
    return k > 0;
}
uintptr_t g_evalFn = 0; // CurveEval (CheckCode)
void Tick();
void (*g_tickFn)() = &Tick;

// [esp+4] = out, [esp+8] = time; ECX = the game's curve, EBX = T. ECX and XMM4 stay live in both callers.
__declspec(naked) void CurveThunk() {
    __asm {
        mov eax, g_reqSeq
        cmp eax, g_doneSeq
        jne pending
    go:
        mov eax, g_slots
        test eax, eax
        jz game
        mov edx, ecx
        sub edx, ebx
        shr edx, 4
        cmp edx, 131
        jae game
        lea edx, [eax + edx * 8]
        cmp dword ptr [edx], 0
        je game
        push ecx
        mov ecx, edx
        push dword ptr [esp + 0Ch]
        push dword ptr [esp + 0Ch]
        call dword ptr [g_evalFn]
        pop ecx
        ret 8
    game:
        jmp dword ptr [g_evalFn]
    pending:
        push ecx
        sub esp, 64
        movups xmmword ptr [esp], xmm4
        movups xmmword ptr [esp + 16], xmm5
        movups xmmword ptr [esp + 32], xmm6
        movups xmmword ptr [esp + 48], xmm7
        call dword ptr [g_tickFn]
        movups xmm4, xmmword ptr [esp]
        movups xmm5, xmmword ptr [esp + 16]
        movups xmm6, xmmword ptr [esp + 32]
        movups xmm7, xmmword ptr [esp + 48]
        add esp, 64
        pop ecx
        jmp go
    }
}
static_assert(kSlotCount == 131, "CurveThunk's bound");

// ---- snapshot / restore of plain float fields ----
// A field that still holds this Look's value keeps the game value recorded before (a loader that could not open its
// file leaves the fields as they were).
int Write(Snap& s, uintptr_t base, const FieldWrite* w, int n) {
    std::vector<Saved> old;
    if (s.base == base) old.swap(s.v);
    s.v.clear();
    s.base = base;
    int set = 0;
    for (int i = 0; i < n; i++) {
        const uintptr_t a = base + w[i].off;
        float cur;
        if (!ReadF(a, cur)) continue;
        float game = cur;
        for (const Saved& o : old)
            if (o.addr == a && Same(cur, o.ours)) game = o.game;
        if (!WriteF(a, w[i].v)) continue;
        s.v.push_back({a, game, w[i].v});
        set++;
    }
    return set;
}
void Restore(Snap& s, int& back, int& left) {
    for (const Saved& e : s.v) {
        float cur;
        if (ReadF(e.addr, cur) && Same(cur, e.ours)) back += WriteF(e.addr, e.game) ? 1 : 0;
        else left++;
    }
    s.v.clear();
    s.base = 0;
}
// The game's value of a field: the one recorded while the field still holds ours, else what is there now
bool GameField(const Snap& s, uintptr_t base, uint16_t off, float& v) {
    if (!ReadF(base + off, v)) return false;
    if (s.base == base)
        for (const Saved& e : s.v)
            if (e.addr == base + off && Same(v, e.ours)) v = e.game;
    return true;
}
// A style's writes with the page rows' edits on top (MergeWrites), written; the game's values kept to put back
int WriteMerged(Snap& s, uintptr_t base, const std::vector<FieldWrite>& style, const std::vector<FieldEdit>& edits, bool sky) {
    const std::vector<FieldWrite> w = MergeWrites(style, edits, [&s, base](uint16_t off, float& v) { return GameField(s, base, off, v); }, sky);
    return Write(s, base, w.data(), static_cast<int>(w.size()));
}
float GameValue(uintptr_t addr, float fallback) {
    for (const Saved& e : g_sky.v)
        if (e.addr == addr) return e.game;
    return fallback;
}

// ---- LightingCommon blocks ----
bool ReadBlock(uintptr_t b, float v[kLightingFields]) {
    for (int i = 0; i < kLightingFields; i++)
        if (!ReadF(b + kLightOff[i], v[i])) return false;
    return true;
}
void WriteBlock(uintptr_t b, const float v[kLightingFields]) {
    for (int i = 0; i < kLightingFields; i++) WriteF(b + kLightOff[i], v[i]);
}
void LookBlock(const CompiledStyle* l, int s, float v[kLightingFields]) {
    for (int i = 0; i < kLightingFields; i++) v[i] = l->lighting[s][i].v;
}
// What a style writes to section s (0 or 1): its own block, and with Full moon nights off [Lighting]'s for [Lighting1]
// (on Game the game's [Lighting], known once a parse or a switch at section 0 was seen). False: nothing written.
// The page rows' lighting edits go on top of either (on Game, on the game's own block of that section).
bool EffBlock(const CompiledStyle* l, int s, float v[kLightingFields]) {
    if (!l || s > 1) return false;
    const int src = s == 1 && l->fullMoonOff ? 0 : s;
    if (l->hasLighting) LookBlock(l, src, v);
    else if ((src != s || !l->lightEdits.empty()) && g_haveLight[src]) std::memcpy(v, g_gameLight[src], sizeof(float) * kLightingFields);
    else return false;
    ApplyLightEdits(l->lightEdits, v);
    return true;
}
bool WritesLight(const CompiledStyle* l) { return l && (l->hasLighting || l->fullMoonOff || !l->lightEdits.empty()); }
bool SameBlock(const float a[kLightingFields], const float b[kLightingFields]) { return std::memcmp(a, b, sizeof(float) * kLightingFields) == 0; }
// The game's own 5 s fade from the current block to the target (as its parser does at 0x006C34D6): the data fields of
// current go to start (the callback pointers are the same), then the time and length. FUN_006C2480 fires the callbacks.
// shortcut: 0.25 s for an edit of the same style is a guess, tune it in game
constexpr float kStyleFade = 5.0f, kEditFade = 0.25f;
using LightCallbackFn = void(__cdecl*)(uintptr_t);
// The rooms' part of a fade. The game's step calls current +0x4C (0x006C2270) every frame, and that marks every room of every lot to be solved again: some
// 20 ms a frame for the whole fade, a room marked again before its turn came. While a fade runs this stands in that place: it passes the first step on, the
// last one, and those between where the sun's scale has moved enough to see and the rooms marked before have had their turn, and gives the place back with the
// last. The rooms are solved in the background meanwhile (RoomsFading: kFadeMs a frame, LotLightingMotion).
std::atomic<uintptr_t> g_roomsFn{0}; // the game's own
std::atomic<float> g_roomsScale{0.0f};
std::atomic<DWORD> g_roomsTick{0};
std::atomic<bool> g_roomsLong{false}; // a style's fade, not an edit's
constexpr DWORD kRoomsEvery = 250, kRoomsAtLeast = 1250; // ms between two: never sooner, and later than that whatever the scale did (the sky's colours move too)
constexpr float kRoomsStep = 0.05f;                      // of the scale
void __cdecl RoomsFadeStep(uintptr_t g) {
    const uintptr_t fn = g_roomsFn.load();
    float len = 0.0f, time = 0.0f, scale = 0.0f;
    if (ReadF(Blocks() + 0x140, len) && len > 1e-5f && ReadF(Blocks() + 0x144, time) && ReadF(Blocks() + 0x48, scale)) { // (the game zeroes the length before the last step)
        const DWORD since = GetTickCount() - g_roomsTick.load();
        const float was = g_roomsScale.load();
        constexpr DWORD kIdle = 80; // ms since a room was last seen waiting
        const bool busy = GetTickCount() - RoomLightQueue::PlayedRoomWaitingAt() < kIdle || GetTickCount() - RoomLightQueue::PlayedRoomSolvingAt() < kIdle;
        if (since < kRoomsEvery || (time > 0.0f && since < kRoomsAtLeast && (busy || std::fabs(scale - was) < kRoomsStep * std::max(std::fabs(was), 0.01f)))) return;
        g_roomsTick = GetTickCount(), g_roomsScale = scale;
    } else {
        WriteU(Blocks() + 0x4C, fn);
        g_roomsTick = GetTickCount();
    }
    if (fn) reinterpret_cast<LightCallbackFn>(fn)(g);
}
void StartFade(float len) {
    uintptr_t rooms = 0, wm = 0, weather = 0;
    const bool world = ReadU(At(AddrId::WorldManagerPtr), wm) && wm && ReadU(wm + 0x74, weather) && weather; // (none: a load marks the rooms itself, and is not to wait)
    if (world && ReadU(Blocks() + 0x4C, rooms) && rooms && rooms != reinterpret_cast<uintptr_t>(&RoomsFadeStep)) {
        g_roomsFn = rooms;
        WriteU(Blocks() + 0x4C, reinterpret_cast<uintptr_t>(&RoomsFadeStep));
    }
    g_roomsLong = world && len > 1.0f;
    __try {
        std::memcpy(reinterpret_cast<void*>(Blocks() + 0x50), reinterpret_cast<const void*>(Blocks()), 0x30);
        std::memcpy(reinterpret_cast<void*>(Blocks() + 0x90), reinterpret_cast<const void*>(Blocks() + 0x40), 4);
        std::memcpy(reinterpret_cast<void*>(Blocks() + 0x98), reinterpret_cast<const void*>(Blocks() + 0x48), 4);
        *reinterpret_cast<float*>(Blocks() + 0x144) = 0.0f;
        *reinterpret_cast<float*>(Blocks() + 0x140) = len;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

std::string_view IdOf(const CompiledStyle* l) { return l ? std::string_view(l->style) : std::string_view(kGameStyle); } // null: Game, no edits
// Lighting from style `prev` to `next` (either may be null = the game's), live. Under the lock.
int SwitchLighting(const CompiledStyle* prev, const CompiledStyle* next, bool quick) {
    int n = 0;
    float gammaRed = 0.0f;
    ReadF((Blocks() + 0xA0) + 0x20, gammaRed);
    const int s = LightingSection(g_lastSection, gammaRed);
    if (g_lastSection < 0 && s == 1) g_lastSection = 1;
    float cur[kLightingFields], v[kLightingFields], pv[kLightingFields];
    const bool prevWrote = EffBlock(prev, s, pv);
    if (s <= 1 && ReadBlock((Blocks() + 0xA0), cur)) {
        const bool same = prevWrote && EffBlock(next, s, v) && SameBlock(pv, v) && SameBlock(cur, v); // an edit that leaves the lighting: no fade
        bool wrote = false;
        if (!same && prevWrote && g_haveLight[s] && SameBlock(cur, pv)) {
            WriteBlock((Blocks() + 0xA0), g_gameLight[s]);
            std::memcpy(cur, g_gameLight[s], sizeof(cur));
            wrote = true;
            n += kLightingFields;
        }
        if (!same && WritesLight(next)) {
            std::memcpy(g_gameLight[s], cur, sizeof(cur));
            g_haveLight[s] = true;
            if (EffBlock(next, s, v)) {
                WriteBlock((Blocks() + 0xA0), v);
                wrote = true;
                n += kLightingFields;
            }
        }
        if (wrote) StartFade(quick || IdOf(prev) == IdOf(next) ? kEditFade : kStyleFade);
    }
    // ExteriorLightData (G+0x220 = SunlightScale x 0.35, G+0x228 = AmbientProbeScale x 0.75), which only the parser
    // makes (0x006C33F9..0x006C343F): the game's go back, the Look's are written; their callbacks run at Present
    int back = 0, left = 0;
    Restore(g_ext, back, left);
    float k[2];
    if (s <= 1 && EffBlock(next, s, v) && ReadF(At(AddrId::SunScaleK), k[0]) && ReadF(At(AddrId::AmbientScaleK), k[1])) {
        const FieldWrite w[2] = {{0x220, v[5] * k[0]}, {0x228, v[4] * k[1]}};
        n += Write(g_ext, Blocks(), w, 2);
    }
    if (back || !g_ext.v.empty()) g_after |= kAfterExt;
    // Create a Sim saved the block that was current (n = -1) and fades back to it (n = -2): it gets the values
    // of the Look now in use, or the game's
    if (g_saveArmed) {
        const int ss = g_savedSection < 0 ? 0 : g_savedSection;
        if (ss <= 1 && EffBlock(next, ss, v)) {
            float saved[kLightingFields];
            if (!EffBlock(prev, ss, pv) && ReadBlock((Blocks() + 0xF0), saved)) {
                std::memcpy(g_gameLight[ss], saved, sizeof(saved));
                g_haveLight[ss] = true;
                EffBlock(next, ss, v); // (on Game it may read [Lighting]'s just recorded)
            }
            WriteBlock((Blocks() + 0xF0), v);
        } else if (ss <= 1 && g_haveLight[ss]) {
            WriteBlock((Blocks() + 0xF0), g_gameLight[ss]);
        }
    }
    if (!next) g_haveLight[0] = g_haveLight[1] = false;
    return n;
}

std::string NameOf(const CompiledStyle* l) { return !l ? "Game" : l->meta ? l->meta->name : l->style; }

void ResolveWorld(uintptr_t& t, uintptr_t& sky) {
    uintptr_t wm = 0, x = 0;
    t = sky = 0;
    if (!ReadU(At(AddrId::WorldManagerPtr), wm) || !wm) return;
    if (ReadU(wm + 0x74, x) && x) t = x + 0x10;
    ReadU(wm + 0x64, sky);
}

// ---- water (Sea.ini / Pond.ini; docs/features/sky-and-light.md "Water") ----
// The sea [WM+0x60] (made once sea+8 is set), the water bodies (pointers in [WM+0x100, WM+0x104), ready once +0x210 is
// set) and the lot ponds (globals at PondBase(), ready once byte 0x011EB7E4 is set). Their shaders read these fields at
// each draw (the binders store the field addresses and bump the handles themselves), so a raw write shows at the next
// draw. WaterDepthFactor (sea+0x29C) is baked into the sea mesh: a change asks WorldManager::Update for a rebuild.
Snap g_sea, g_pond;
std::vector<Snap> g_bodies;
// A switch's water waits for the sea's tick (WorldManager::Update's thread, the one that rebuilds the sea mesh); the
// pump does it when that does not run within a second. g_bodiesDirty: the sea and ponds done, the water bodies still wait
// for that tick (the pump does not redo the sea and ponds meanwhile)
std::atomic<bool> g_waterDirty{false}, g_bodiesDirty{false}, g_seaRebuild{false};
DWORD g_waterTick = 0;
bool g_waterQuick = false; // the hold eye's switch: no sea mesh rebuild (it would hitch twice per hold)
bool WritesSea(const CompiledStyle* l) { return l && (!l->sea.empty() || !l->seaEdits.empty()); }
bool WritesPond(const CompiledStyle* l) { return l && (!l->pond.empty() || !l->pondEdits.empty()); }
int WriteBody(Snap& s, uintptr_t body, const CompiledStyle* l) {
    std::vector<FieldWrite> w(l->sea);
    std::vector<FieldEdit> e(l->seaEdits);
    for (FieldWrite& x : w) x.off = BodyOff(x.off);
    for (FieldEdit& x : e) x.off = BodyOff(x.off);
    return WriteMerged(s, body, w, e, false);
}
// WorldManager::Update (0x00C6D6FB) rebuilds every sea patch overlapping the rect at WM+0x114 while WM+0x110 is set, and
// each rebuild copies sea+0x29C again (0x00B62900). The game's setter 0x00C61FE0 is not called (it also posts a message).
// WorldManager::Update's thread only. Steam 1.67.2 only (the rebuild test's bytes are checked there alone): elsewhere the
// depth factor takes effect at the next load.
enum class Asked : uint8_t { Yes, Busy, Never }; // Busy: a rebuild is pending; Never: the game allows none now (next load)
Asked AskRebuild(uintptr_t wm, const int at[4]) {
    __try {
        if (!*reinterpret_cast<const int*>(wm + 0x1B4)) return Asked::Never;
        if (*reinterpret_cast<volatile LONG*>(wm + 0x110)) return Asked::Busy;
        std::memcpy(reinterpret_cast<int*>(wm + 0x114), at, 4 * sizeof(int));
        return InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(wm + 0x110), 1, 0) == 0 ? Asked::Yes : Asked::Busy;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return Asked::Never;
    }
}
std::atomic<bool> g_seaHeld{false};       // the hold eye shows the game's sky, or the switch back is not asked for yet
std::vector<SeaPatches::Patch> g_seaLeft; // the patches that still wait for their turn, of
uintptr_t g_seaOf = 0;                    // that sea (0: to be listed)
float g_seaDepth = 0.0f;                  // the depth factor they are made for
bool ListSea(uintptr_t sea) {
    g_seaLeft.clear();
    uintptr_t b = 0, e = 0;
    if (!ReadU(sea + 0x2C8, b) || !ReadU(sea + 0x2CC, e) || !b || e <= b || (e - b) % 4 || e - b > 4096 * 4) return false;
    for (uintptr_t p = b; p < e; p += 4) {
        SeaPatches::Patch& q = g_seaLeft.emplace_back();
        if (!ReadU(p, q.at) || !q.at || !ReadF(q.at + 0x220, q.minX) || !ReadF(q.at + 0x224, q.minZ) || !ReadF(q.at + 0x228, q.maxX) || !ReadF(q.at + 0x22C, q.maxZ) || !q.ok()) return false;
    }
    float eye[3];
    if (LotLightingMotion::CameraEye(eye)) SeaPatches::Order(g_seaLeft, eye[0], eye[2]);
    return true;
}
// A patch a frame, the nearest first (all of them at once held a frame for a quarter of a second). True: nothing left to ask for
bool RebuildSea(uintptr_t wm, uintptr_t sea) {
    float depth = 0.0f;
    if (ReadF(sea + kWaterDepthOff, depth) && !Same(depth, g_seaDepth)) {
        if (g_seaHeld || g_reqSeq != g_doneSeq) return false; // (the hold eye has the game's in place: a patch made now would keep it)
        g_seaDepth = depth, g_seaOf = 0;                      // (another one since they were listed: every patch again)
    }
    if (g_seaOf != sea) {
        if (g_seaOf) return g_seaOf = 0, true; // another world: its sea is made with the value in place
        g_seaOf = sea;
        if (!ListSea(sea)) g_seaLeft.assign(1, {0, -1.0e9f, -1.0e9f, 1.0e9f, 1.0e9f}); // (not as expected: all at once)
    }
    std::vector<SeaPatches::Patch> after = g_seaLeft;
    int at[4];
    if (SeaPatches::Next(after, at)) {
        if (g_seaLeft.back().at == 0) at[0] = at[1] = -0x40000000, at[2] = at[3] = 0x40000000;
        const Asked asked = AskRebuild(wm, at);
        if (asked == Asked::Busy) return false;
        if (asked == Asked::Yes) g_seaLeft = std::move(after);
        if (asked == Asked::Yes && !g_seaLeft.empty()) return false;
    }
    return g_seaOf = 0, true;
}
// The game's values back, then the style's (under the lock). onUpdate: on WorldManager::Update's thread, the sea's tick.
// The pump (tickRuns: that tick can still run) leaves the water bodies and the sea mesh rebuild to it.
void ApplyWater(bool onUpdate, bool tickRuns) {
    if (!WaterCode()) {
        g_waterDirty = g_bodiesDirty = g_seaRebuild = false;
        return;
    }
    const bool bodies = onUpdate || !tickRuns;
    const CompiledStyle* l = g_look.get();
    int back = 0, left = 0, set = 0;
    uintptr_t wm = 0, sea = 0;
    BYTE ready = 0;
    if (!ReadU(At(AddrId::WorldManagerPtr), wm) || !wm || !ReadU(wm + 0x60, sea) || !sea || !ReadB(sea + 8, ready) || !ready) sea = 0;
    const bool all = g_waterDirty.exchange(false);
    if (all) {
        if (sea) {
            float before = 0.0f, after = 0.0f;
            ReadF(sea + kWaterDepthOff, before);
            if (g_sea.base == sea) Restore(g_sea, back, left);
            g_sea = {};
            if (WritesSea(l)) set += WriteMerged(g_sea, sea, l->sea, l->seaEdits, false);
            if (ReadF(sea + kWaterDepthOff, after) && !Same(before, after) && !g_waterQuick && GameAddr::IsFixed()) g_seaRebuild = true, g_seaOf = 0, g_seaDepth = after;
        } else {
            g_sea = {}; // no world: its sea is gone
        }
        g_bodiesDirty = true;
        if (ReadB(At(AddrId::PondInitFlag), ready) && ready) {
            if (g_pond.base) Restore(g_pond, back, left);
            g_pond = {};
            if (WritesPond(l)) set += WriteMerged(g_pond, PondBase(), l->pond, l->pondEdits, false);
        }
        g_waterTick = GetTickCount();
    }
    if (g_bodiesDirty) {
        uintptr_t b = 0, e = 0;
        if (!wm || !ReadU(wm + 0x100, b) || !ReadU(wm + 0x104, e) || !b || e < b || e - b > 4096 * 4) b = e = 0;
        // else at the sea's next tick; with no ready sea (a load) the list is the game's to change, and BodyParseThunk
        // writes each body as it is parsed
        if (onUpdate || (bodies && sea) || (b == e && (!sea || g_bodies.empty()))) {
            g_bodiesDirty = false;
            std::vector<Snap> keep;
            for (uintptr_t p = b; p < e; p += 4) {
                uintptr_t body = 0;
                if (!ReadU(p, body) || !body || !ReadB(body + 0x210, ready) || !ready) continue;
                Snap s;
                for (Snap& o : g_bodies)
                    if (o.base == body) s = std::move(o);
                if (s.base) Restore(s, back, left);
                s = {};
                if (WritesSea(l)) set += WriteBody(s, body, l);
                if (!s.v.empty()) keep.push_back(std::move(s));
            }
            g_bodies = std::move(keep);
        }
    }
    if (set || back || left)
        LOG_INFO(std::format("[SkyLight] water: {} values set, {} put back, {} changed by the game since (left){}", set, back, left,
                             g_seaRebuild ? "; the sea mesh is rebuilt for its depth factor" : ""));
    if (g_seaRebuild && (!sea || !tickRuns)) g_seaRebuild = false; // no world (the next builds its mesh with the value in place), or at the next load
    else if (g_seaRebuild && onUpdate && RebuildSea(wm, sea)) g_seaRebuild = false;
}

// Carries out the menu's request: the thread that reads the curves (CurveThunk), or the pump when no world is loaded
// (or the curves were not read for a second). Under the lock.
void SwitchLocked() {
    if (g_reqSeq == g_doneSeq) return;
    const LONG req = g_reqSeq;
    std::shared_ptr<const CompiledStyle> next = g_want;
    const CompiledStyle* prev = g_look.get();
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    // the world manager may still show the sky just released; a new one at its address is ours once SkyCommonThunk wrote it
    if (sky && sky == g_picFreed && g_sky.base != sky) sky = 0;
    if (next && next->needGame && t) next = Recompile(*next, WorldCurves(t)); // graded on the world's own keys (no file read here)
    if (next.get() != prev) {
        int back = 0, left = 0;
        g_slots = next ? next->slots : nullptr; // (an aligned pointer store: the thunk sees the old or the new table)
        NightColour::SetTint(next ? next->nightTint : nullptr);
        if (prev) {
            if (g_weather.base && g_weather.base == t) Restore(g_weather, back, left);
            if (g_sky.base && g_sky.base == sky) Restore(g_sky, back, left);
        }
        g_weather = {};
        g_sky = {};
        int a = 0, b = 0;
        if (next && t) a = WriteMerged(g_weather, t, next->weather, next->weatherEdits, false);
        if (next && sky) b = WriteMerged(g_sky, sky, next->sky, next->skyEdits, true);
        const int c = SwitchLighting(prev, next.get(), g_quickSeq == req);
        if (g_look) g_retired.push_back({std::move(g_look), GetTickCount()});
        g_look = std::move(next);
        g_lookRaw = g_look.get();
        g_waterQuick = g_quickSeq == req;
        g_waterTick = GetTickCount();
        g_waterDirty = true;
        const Pictures* pic = g_look ? g_look->pictures.get() : nullptr;
        g_picData = pic ? pic->data : nullptr;
        g_picWant = pic ? static_cast<uint32_t>(pic->resource) << 16 | pic->has << 8 | pic->on : 0;
        if (t && sky) g_after |= kAfterWorld;
        const CompiledStyle* now = g_look.get();
        LOG_INFO(now ? std::format("[SkyLight] style: {}", NameOf(now)) : std::string("[SkyLight] style: Game (nothing patched)"));
        if (prev) LOG_INFO(std::format("[SkyLight] restored: {} values back, {} changed by the game since (left)", back, left));
        if (now && t && sky) LOG_INFO(std::format("[SkyLight] applied live: weather {}, sky {}, lighting {} values", a, b, c));
        else if (now) LOG_INFO("[SkyLight] no world loaded: the style applies at the next load");
    }
    g_doneSeq = req;
}
// Tick and the thunks below run inside game frames, which have no C++ unwinding: no exception may leave them
void Tick() {
    try {
        Lock lock;
        g_gameThread = GetCurrentThreadId();
        SwitchLocked();
        // on the curve thread the thunk re-reads g_slots after this returns: a drag's chain of styles need not wait 2 s
        if (g_retired.size() > 2) g_retired.erase(g_retired.begin(), g_retired.end() - 2);
        FreeRetired();
    } catch (...) {
    }
}

// The game draws its bloom, which all of Light glow is, only while its renderer's byte +0x265 is set: RenderPostProcessEnabled
// of GraphicsRules.sgr (0x006E9293 reads it, 0x006F20CC tests it), which the Launcher's "Turn off bloom" sets to false
bool GameBloomOff() {
    uintptr_t root = 0;
    BYTE on = 1;
    return At(AddrId::RootPtr) && ReadU(At(AddrId::RootPtr), root) && root && ReadB(root + 0x265, on) && !on;
}

// ---- follow-ups of a switch, on the render thread at Present ----

// The exterior light probe (light manager [[0x011D1860]+0x1C0]) captures the live sky on the next frame (0x006AE990,
// hour -1), and its scheduler queues the blend target itself (+0xC4 = 0, state 2 unless a full reset, 1, is under way):
// one capture per frame, the game's cadence. Not Force Probe Update 0x006AEF60: its hour for room probes arms resets.
// The outdoor light is two captures, the sky of now and that of a coming hour, and the clock blends from one to the other. The game
// drops a request for now while the probe still stands in its queue, but not the coming hour's: asked again too soon, both captures
// were of the coming hour, and at dawn and dusk the light outside jumped to that hour's. So the queue is let through first.
// Both are asked for as the game does after a jump of the clock (+0xB0 = 1): taken in one frame. Queued one after the other (a face a
// frame, 8 frames each), the first one done swaps the two, and the old coming hour's sky lights the outside until the second is done.
bool ExteriorProbeQueued(uintptr_t m, uintptr_t probe) { // the deque at +0x38 as 0x006AE990 walks it: chunks of 0x100 bytes, {probe, hour} each
    uintptr_t at = *reinterpret_cast<const uintptr_t*>(m + 0x40), chunkEnd = *reinterpret_cast<const uintptr_t*>(m + 0x48), map = *reinterpret_cast<const uintptr_t*>(m + 0x4C);
    const uintptr_t end = *reinterpret_cast<const uintptr_t*>(m + 0x50);
    for (int n = 0; at != end && n < 1024; n++) {
        if (*reinterpret_cast<const uintptr_t*>(at) == probe) return true;
        if ((at += 8) != chunkEnd) continue;
        map += 4;
        at = *reinterpret_cast<const uintptr_t*>(map);
        chunkEnd = at + 0x100;
    }
    return false;
}
enum class ProbeAsk { None, Queued, Busy };
ProbeAsk QueueExteriorProbe() {
    __try {
        const uintptr_t root = *reinterpret_cast<const uintptr_t*>(At(AddrId::RootPtr));
        const uintptr_t m = root ? *reinterpret_cast<const uintptr_t*>(root + 0x1C0) : 0;
        if (!m) return ProbeAsk::None;
        void* const probe = *reinterpret_cast<void* const*>(m + 0x64);
        if (!probe || !*reinterpret_cast<const uintptr_t*>(m + 0xD0)) return ProbeAsk::None;
        if (ExteriorProbeQueued(m, reinterpret_cast<uintptr_t>(probe))) return ProbeAsk::Busy;
        *reinterpret_cast<int*>(m + 0xB0) = 1;
        return ProbeAsk::Queued;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return ProbeAsk::None;
    }
}
const char* g_probeWhy = nullptr; // a refresh of it is wanted, and why (Present only)
DWORD g_probeTick = 0;
void ServeProbe() {
    if (!g_probeWhy || GetTickCount() - g_probeTick < 250) return; // (two captures in one frame: a drag at most four times a second)
    const ProbeAsk r = QueueExteriorProbe();
    if (r == ProbeAsk::Busy) return; // (the next frame again)
    g_probeTick = GetTickCount();
    if (r == ProbeAsk::Queued && !kPublicBuild) LOG_INFO(std::format("[SkyLight] exterior light probe refresh queued ({})", g_probeWhy));
    g_probeWhy = nullptr;
}
// [G+0x224] / [G+0x22C] (both 0x006C2270: the sun light update), called with G as the parser does after its writes
void CallExteriorScales() {
    __try {
        for (uintptr_t at = Blocks() + 0x224; at <= Blocks() + 0x22C; at += 8) {
            const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(at);
            if (fn) reinterpret_cast<LightCallbackFn>(fn)(Blocks());
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Render-thread state (Present only)
int g_passByte = -1;    // what 0x01183F70 held before we set it for one sky update; -1 = not set
bool g_watchFade = false; // a switch's lighting fade: the probe again when it ends, ended at once while paused
float g_fadeSeen = -1.0f;
int g_fadeStill = 0;

// The sky's keyframe, sun, moon and fog pass runs only with a sim step > 0 or byte 0x01183F70 set (0x00C15D9F): one
// update with it set shows a switch made while paused (and takes a pending one on the curve thread). Unpaused, the pass
// runs anyway, so the byte changes nothing there.
void LetOneSkyPass() {
    BYTE b = 1;
    if (g_passByte < 0 && ReadB(At(AddrId::SkyPassAnyway), b) && b == 0 && WriteB(At(AddrId::SkyPassAnyway), 1)) g_passByte = 0;
}

void AfterSwitch() {
    if (g_passByte >= 0) {
        WriteB(At(AddrId::SkyPassAnyway), static_cast<BYTE>(g_passByte));
        g_passByte = -1;
    }
    ServeProbe();
    const LONG after = g_after.exchange(0);
    const bool pending = g_reqSeq != g_doneSeq && g_wantRaw.load() != g_lookRaw.load(); // read only to nudge the curve thread
    if (!after && !g_watchFade && !pending) return;
    if (after & kAfterExt) CallExteriorScales();
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !sky) {
        g_watchFade = false;
        return;
    }
    if (pending || (after & kAfterWorld)) LetOneSkyPass();
    if (after & kAfterWorld) {
        g_probeWhy = "switch";
        g_watchFade = true;
        g_fadeSeen = -1.0f;
        g_fadeStill = 0;
        return;
    }
    if (!g_watchFade) return;
    float len = 0.0f, time = 0.0f;
    if (!ReadF(Blocks() + 0x140, len) || !ReadF(Blocks() + 0x144, time)) {
        g_watchFade = false;
    } else if (len <= 1e-5f) { // the fade ended (0x006C2480 zeroes the length): capture the final lighting
        if (g_fadeSeen >= 0.0f) g_probeWhy = "fade end"; // (no fade seen: the switch's own refresh, taken after it, is final)
        g_watchFade = false;
    } else if (!Same(time, g_fadeSeen)) {
        g_fadeSeen = time;
        g_fadeStill = 0;
    } else if (++g_fadeStill >= 3) { // no time step (paused): 0x006C2480 ends a fade only when time / len > 1, so step past it
        WriteF(Blocks() + 0x144, len * 1.001f);
        g_fadeStill = 0;
    }
}

void UpdatePictures(IDirect3DDevice9* dev);

// ---- Lamps page, Lamp light rows: the rows on the lamps already there (render thread, at Present) ----
// The applied style's rows (UseLamps): warmth factors r, g, b, Lamp brightness, Street light glow; all 1 = none
std::atomic<float> g_lampRows[5] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};

// The objects of the re-coloured lights solved again, as after a move (0x006B0A8D: 0x006C4CF0 thiscall on
// [[[0x011D1860]+0x1C0]+0xD4] with the object id, light +0xC8 / +0xCC): their room and lot light takes the new colour
int ResolveOwners(const std::vector<uintptr_t>& lights) {
    using ResolveFn = void(__thiscall*)(void*, uint32_t, uint32_t);
    int n = 0;
    __try {
        const uintptr_t root = *reinterpret_cast<const uintptr_t*>(At(AddrId::RootPtr));
        const uintptr_t m = root ? *reinterpret_cast<const uintptr_t*>(root + 0x1C0) : 0;
        void* const level = m ? *reinterpret_cast<void* const*>(m + 0xD4) : nullptr;
        if (!level) return 0;
        uint64_t last = 0;
        for (size_t i = 0; i < lights.size(); i++) {
            const uint32_t lo = *reinterpret_cast<const uint32_t*>(lights[i] + 0xC8), hi = *reinterpret_cast<const uint32_t*>(lights[i] + 0xCC);
            const uint64_t id = static_cast<uint64_t>(hi) << 32 | lo;
            if (!id || id == last) continue; // (an object's lights come one after another in the enumeration)
            last = id;
            reinterpret_cast<ResolveFn>(At(AddrId::EntryFlag))(level, lo, hi);
            n++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// Sky & Light holds the colour thunks while a row is not neutral or a lamp has its own edit (Each lamp); a change
// re-colours every lamp and sets each edited lamp's Reach once the control is let go
void FollowLampRows() {
    static float seen[5] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    static uint32_t seenTweaks = 0;
    static bool held = false;
    float now[5];
    for (int i = 0; i < 5; i++) now[i] = g_lampRows[i].load(std::memory_order_relaxed);
    const uint32_t tweaks = Lamps::TweaksGeneration();
    if ((std::equal(now, now + 5, seen) && tweaks == seenTweaks) ||
        (ImGui::GetCurrentContext() && (ApexUi::SliderDragging() || ImGui::IsAnyItemActive())))
        return;
    const bool neutral = std::all_of(now, now + 5, [](float v) { return v == 1.0f; }) && !Lamps::AnyTweaks();
    if (!neutral && !held) held = ObjectLightBridge::InstallLampColour(ObjectLightBridge::kColourSkyLight);
    std::vector<uintptr_t> lights, changed;
    const bool listed = LotLightBridge::EnumerateAllLights(lights);
    if (listed) ObjectLightBridge::RetintLamps(lights, &changed);
    const size_t recoloured = changed.size();
    // (Reach only on the light messages' thread; elsewhere lights take it when they are placed again)
    static bool told = false;
    const bool onThread = !listed || Lamps::FollowReach(lights, &changed);
    if (!onThread && !told) told = true, LOG_WARNING("[SkyLight] Each lamp: Present is not on the light messages' thread; Reach shows on lamps placed or loaded again");
    if (neutral && held) ObjectLightBridge::UninstallLampColour(ObjectLightBridge::kColourSkyLight), held = false;
    std::copy(now, now + 5, seen);
    seenTweaks = tweaks;
    if (changed.empty()) return;
    const int owners = onThread ? ResolveOwners(changed) : 0; // (the level's solve only beside the game's handler)
    if (changed.size() > recoloured) ObjectLightBridge::RequestRigRefresh(); // (a new reach: RetintLamps asks only for colours)
    LotLightBridge::RequestLampRefresh();
    NightLighting::RefreshSoon();
    LOG_INFO(std::format("[SkyLight] Lamp light: {} lights re-coloured live, {} reaches set, {} objects solved again", recoloured, changed.size() - recoloured, owners));
}

std::atomic<bool> g_presentThere{false}; // AfterSwitch runs at Present
void EnsureAfterSwitch() {
    if (g_presentThere.exchange(true)) return;
    D3D9Hooks::RegisterPresent(kName, [](D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
        AfterSwitch();
        UpdatePictures(ctx.device);
        return D3D9Hooks::HookAction::Continue;
    });
    // Lamps placed again after every other Present callback: none of them holds a light of this frame past it
    D3D9Hooks::RegisterPresent(std::string(kName) + "Lamps", [](D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
        FollowLampRows();
        Lamps::Replay();
        return D3D9Hooks::HookAction::Continue;
    }, static_cast<D3D9Hooks::Priority>(110));
}

// ---- loader thunks (each calls the game's function, then writes the Look) ----
void __fastcall WeatherLoadThunk(void* timeline, void*) {
    reinterpret_cast<void(__thiscall*)(void*)>(At(AddrId::WeatherLoad))(timeline);
    try {
        Lock lock;
        g_gameThread = GetCurrentThreadId();
        if (!g_look) return;
        const uintptr_t t = reinterpret_cast<uintptr_t>(timeline);
        if (!kPublicBuild) { // which route the game took per weather: 120 keys from t = 0 is the WorldEnvt texture
            std::string route;
            for (int w = 0; w < 5; w++) {
                uintptr_t b = 0, e = 0;
                float t0 = -1.0f;
                const uintptr_t c = t + 0xB0 + w * 0x1A0;
                if (ReadU(c, b) && ReadU(c + 4, e) && b) ReadF(b + 0x10, t0);
                route += std::format(" w={} route={}", w, (e - b) / 32 == 120 && t0 == 0.0f ? "texture" : "ini");
            }
            LOG_INFO("[SkyLight] weather routes:" + route);
        }
        // a style holding copies of the world's keys is made again from the new world's (unless a newer request waits)
        if (g_look->gameKeys && g_reqSeq == g_doneSeq) {
            RequestLocked(Recompile(*g_look, WorldCurves(t)));
            SwitchLocked();
            if (!g_look) return;
        }
        LOG_INFO(std::format("[SkyLight] weather loaded: {} values set", WriteMerged(g_weather, t, g_look->weather, g_look->weatherEdits, false)));
        FreeRetired();
    } catch (...) {
    }
}
void __fastcall SkyCommonThunk(void* sky, void*) {
    reinterpret_cast<void(__thiscall*)(void*)>(At(AddrId::SkyCommon))(sky);
    try {
        Lock lock;
        g_gameThread = GetCurrentThreadId();
        const uintptr_t s = reinterpret_cast<uintptr_t>(sky);
        if (s == g_picFreed) g_picFreed = 0; // a sky being parsed is live, also one new at the freed address (after travel)
        if (!g_look) return;
        if (!kPublicBuild) {
            uintptr_t wm = 0, live = 0;
            if (ReadU(At(AddrId::WorldManagerPtr), wm) && wm) ReadU(wm + 0x64, live);
            LOG_INFO(std::format("[SkyLight] sky {:#x}, world manager's sky {:#x}", s, live));
        }
        LOG_INFO(std::format("[SkyLight] sky settings loaded: {} values set", WriteMerged(g_sky, s, g_look->sky, g_look->skyEdits, true)));
    } catch (...) {
    }
}
// WM+0x12C / +0x130 (World_GetSunriseTime / World_GetSunsetTime for scripts) keep the game's times
void __fastcall SunTimesThunk(void* sky, void*, float* rise, float* set) {
    reinterpret_cast<void(__thiscall*)(void*, float*, float*)>(At(AddrId::SunTimes))(sky, rise, set);
    Lock lock;
    if (!g_look || g_sky.base != reinterpret_cast<uintptr_t>(sky)) return;
    *rise = GameValue(g_sky.base + 0x9C4, *rise);
    *set = GameValue(g_sky.base + 0x9C0, *set);
}
void __fastcall LightingThunk(void* g, void*, const void* file, int n, float* target) {
    reinterpret_cast<void(__thiscall*)(void*, const void*, int, float*)>(At(AddrId::LightingParse))(g, file, n, target);
    try {
        Lock lock;
        const int s = n <= 0 ? 0 : n == 1 ? 1 : 2; // n >= 2 reads [Lighting<n>]: left as the game has it
        g_lastSection = s;
        if (s > 1 || !WritesLight(g_look.get())) return;
        const uintptr_t b = reinterpret_cast<uintptr_t>(target);
        float cur[kLightingFields], ours[kLightingFields];
        if (!ReadBlock(b, cur)) return;
        // cur == ours (from the block known before this parse): the loader left ours, so cur is not the game's
        const bool left = EffBlock(g_look.get(), s, ours) && g_haveLight[s] && SameBlock(cur, ours);
        if (!left) {
            std::memcpy(g_gameLight[s], cur, sizeof(cur));
            g_haveLight[s] = true;
        }
        if (!EffBlock(g_look.get(), s, ours)) return; // again: row edits on Game go on top of the block just parsed
        WriteBlock(b, ours);
        LOG_INFO(std::format("[SkyLight] lighting section {} loaded: {} values set", s, kLightingFields));
    } catch (...) {
    }
}
void __fastcall LightSwitchThunk(void* g, void*, int n) {
    // Create a Sim keeps the current block (n = -1) and goes back to it (n = -2). In the middle of a fade that is a mix of two, and the town kept it: it gets
    // what the fade leads to
    float to[kLightingFields], len = 0.0f;
    const bool mix = n == -1 && ReadF(Blocks() + 0x140, len) && len > 1e-5f && ReadBlock(Blocks() + 0xA0, to);
    if (n == -1) {
        Lock lock;
        g_savedSection = g_lastSection;
        g_saveArmed = true;
    }
    reinterpret_cast<void(__thiscall*)(void*, int)>(At(AddrId::LightSwitch))(g, n);
    if (mix) WriteBlock(Blocks() + 0xF0, to);
    if (n == -2) {
        Lock lock;
        g_lastSection = g_savedSection;
        g_saveArmed = false;
    }
}

// Water parsers: each wrote every field it reads (the exe's default for a missing key), unless its ini did not open
// (0x00C0C20B, 0x00B5F55B, 0x00AFACF8 skip every write): the snapshot is kept, so Write keeps the game value recorded
// for a field that still holds ours
void __fastcall SeaParseThunk(void* sea, void*) {
    reinterpret_cast<void(__thiscall*)(void*)>(At(AddrId::SeaParse))(sea);
    try {
        Lock lock;
        if (g_sea.base != reinterpret_cast<uintptr_t>(sea)) g_sea = {};
        if (WritesSea(g_look.get()))
            LOG_INFO(std::format("[SkyLight] sea settings loaded: {} values set",
                                 WriteMerged(g_sea, reinterpret_cast<uintptr_t>(sea), g_look->sea, g_look->seaEdits, false)));
    } catch (...) {
    }
}
void __fastcall BodyParseThunk(void* body, void*) {
    reinterpret_cast<void(__thiscall*)(void*)>(At(AddrId::BodyParse))(body);
    try {
        Lock lock;
        const uintptr_t b = reinterpret_cast<uintptr_t>(body);
        if (!WritesSea(g_look.get())) return;
        Snap s;
        for (Snap& o : g_bodies)
            if (o.base == b) s = std::move(o);
        std::erase_if(g_bodies, [b](const Snap& o) { return o.base == b; });
        WriteBody(s, b, g_look.get());
        if (!s.v.empty()) g_bodies.push_back(std::move(s));
    } catch (...) {
    }
}
void PondParseThunk() {
    reinterpret_cast<void(__cdecl*)()>(At(AddrId::PondParse))();
    try {
        Lock lock;
        if (WritesPond(g_look.get()))
            LOG_INFO(std::format("[SkyLight] pond settings loaded: {} values set", WriteMerged(g_pond, PondBase(), g_look->pond, g_look->pondEdits, false)));
    } catch (...) {
    }
}
// The sea's tick (0x00C6D73A in WorldManager::Update, every frame while a sea exists): a switch's water, done here
void __fastcall SeaTickThunk(void* sea, void*, float step, void* out) {
    reinterpret_cast<void(__thiscall*)(void*, float, void*)>(At(AddrId::SeaTick))(sea, step, out);
    if (!g_waterDirty.load(std::memory_order_relaxed) && !g_bodiesDirty.load(std::memory_order_relaxed) &&
        !g_seaRebuild.load(std::memory_order_relaxed))
        return;
    try {
        Lock lock;
        ApplyWater(true, true);
    } catch (...) {
    }
}

// The sky's release (vtable[2] 0x00C14840 calls the destructor 0x00C12790): its textures go with it, so the swap forgets
// them first (a later texture at a freed address must never be drawn as the sun)
std::atomic<IDirect3DBaseTexture9*> g_picGame[kPictureKinds] = {}; // the game's textures now (Present; cleared here)
void __fastcall SkyReleaseThunk(void* sky, void*) {
    {
        Lock lock;
        g_picFreed = reinterpret_cast<uintptr_t>(sky);
        if (g_sky.base == g_picFreed) g_sky = {}; // (its memory goes: nothing of it to restore)
        if (g_picSky == g_picFreed) {
            g_picSky = 0;
            for (auto& g : g_picGame) g = nullptr;
        }
    }
    reinterpret_cast<void(__thiscall*)(void*)>(At(AddrId::SkyDtor))(sky);
}

// Other builds: once, in the first world, whether the struct offsets assumed from Steam 1.67.2 look right (log only;
// like GameAddr::CheckWorldStructs): the sky's sun, glow and moon sizes, the current lighting block, a weather curve
void CheckSkyStructs() {
    static bool done = false;
    if (GameAddr::IsFixed() || done || !WorldSession::InWorld()) return;
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !sky) return; // a world still loading: next frame
    done = true;
    float radii[3] = {}, block[kLightingFields] = {};
    bool skyOk = sky != 0, lightOk = ReadBlock(Blocks(), block);
    for (int k = 0; k < 3; k++) skyOk = skyOk && ReadF(sky + 0x994 + 4 * k, radii[k]) && std::isfinite(radii[k]) && radii[k] > 0.0f;
    for (float v : block) lightOk = lightOk && std::isfinite(v);
    std::vector<Key> keys;
    const bool curvesOk = t && WorldCurves(t)(1, keys) && !keys.empty();
    LOG_INFO(std::format("[SkyLight] Struct check ({}): sky {:#x} (WM+0x64) sizes {:.3g} / {:.3g} / {:.3g} (+0x994..+0x99C), lighting block {}, "
                         "weather timeline {:#x} (WM+0x74) curve keys {}: {}",
                         GetGameVersionName(), sky, radii[0], radii[1], radii[2], lightOk ? "finite" : "NOT finite", t, keys.size(),
                         skyOk && lightOk && curvesOk ? "plausible" : "NOT plausible (offsets may differ on this build)"));
}

// ---- code sites ----
// Steam 1.67.2: every byte of a site and of each kTargets entry checked. Other builds: the CALL at the site must land on
// its function (both from the signature scan); of the targets only what the curve thunk relies on, and the full-moon
// switch's thunk with that build's LightingCommon blocks (docs/engine/game-versions.md "Sky & Light").
struct Site {
    const char* name;
    AddrId call;        // the CALL (the checked bytes start callOffset before it)
    AddrId fn;          // the function it calls
    const BYTE* bytes;  // Steam 1.67.2's
    size_t count;
    size_t callOffset;  // the E8 inside them
    void* hook;
    bool optional;
};
const BYTE kC1[] = {0xD9, 0x45, 0x10, 0x51, 0x8D, 0x44, 0x24, 0x14, 0xD9, 0x1C, 0x24, 0x50, 0xE8, 0xDB, 0xFC, 0xFF, 0xFF, 0xF3, 0x0F, 0x10, 0x06};
const BYTE kC2[] = {0xD9, 0x44, 0x24, 0x0C, 0x51, 0x8D, 0x54, 0x24, 0x14, 0xD9, 0x1C, 0x24, 0x52, 0xE8, 0x2C, 0xFC, 0xFF, 0xFF, 0xF3, 0x0F, 0x10, 0x06};
const BYTE kW1[] = {0x56, 0x8B, 0xF1, 0x8D, 0x4E, 0x10, 0xE8, 0x05, 0xB0, 0xEA, 0xFF};
const BYTE kW2[] = {0x8B, 0xC8, 0xE8, 0x90, 0xB0, 0xFA, 0xFF};
const BYTE kS1[] = {0x8B, 0xCE, 0xE8, 0x1E, 0xC8, 0xFF, 0xFF};
const BYTE kS2[] = {0x8B, 0x4E, 0x64, 0xE8, 0x93, 0x50, 0xFA, 0xFF};
const BYTE kL1[] = {0x50, 0x51, 0x52, 0x8B, 0xCE, 0xE8, 0xAA, 0xFB, 0xFF, 0xFF};
const BYTE kC3[] = {0x8D, 0x8E, 0x30, 0x01, 0x00, 0x00, 0x51, 0x8B, 0x4E, 0x64, 0x8D, 0x96, 0x2C, 0x01, 0x00, 0x00, 0x52, 0x8A, 0xD8, 0xE8, 0x40, 0xE8, 0xFA, 0xFF};
const BYTE kR1[] = {0x56, 0x8B, 0xF1, 0xE8, 0x48, 0xDF, 0xFF, 0xFF};
const BYTE kWS1[] = {0x8B, 0xCF, 0xE8, 0x66, 0xE5, 0xFF, 0xFF};
const BYTE kWS2[] = {0x8B, 0x4E, 0x60, 0x85, 0xC9, 0x74, 0x05, 0xE8, 0xCE, 0xE9, 0xF9, 0xFF};
const BYTE kWB1[] = {0x8B, 0xCE, 0xE8, 0x89, 0xC2, 0xFF, 0xFF};
const BYTE kWP1[] = {0xA3, 0xE0, 0xB7, 0x1E, 0x01, 0xE8, 0x4A, 0xF7, 0xFF, 0xFF};
const BYTE kWP2[] = {0xC7, 0x05, 0xE0, 0xB7, 0x1E, 0x01, 0x00, 0x00, 0x00, 0x00, 0xE8, 0x33, 0xF7, 0xFF, 0xFF};
const BYTE kWP3[] = {0x8B, 0x0F, 0x83, 0xF9, 0x03, 0x75, 0x05, 0xE8, 0xB2, 0xD4, 0xE8, 0xFF};
const BYTE kWT1[] = {0xD9, 0x45, 0x0C, 0x8D, 0x44, 0x24, 0x10, 0x50, 0x51, 0x8B, 0x4E, 0x60, 0xD9, 0x1C, 0x24, 0xE8, 0x21, 0x06, 0xFA, 0xFF};
const BYTE kL2[] = {0x8B, 0x44, 0x24, 0x04, 0x85, 0xC0, 0xB9, 0xD0, 0x08, 0x1D, 0x01, 0x75, 0x05, 0xE9, 0x7E, 0xDB, 0xF3, 0xFF, 0x50, 0xE8, 0x88, 0xDB, 0xF3, 0xFF, 0xC3};
#define SITE(n, call, fn, b, off, hook, opt) {n, AddrId::call, AddrId::fn, b, sizeof(b), off, reinterpret_cast<void*>(&hook), opt}
const Site kSites[] = {
    SITE("curves", SkyCurveCall, CurveEval, kC1, 12, CurveThunk, false),
    SITE("cloud colours", SkyCloudCall, CurveEval, kC2, 13, CurveThunk, false),
    SITE("weather load", WeatherLoadCall, WeatherLoad, kW1, 6, WeatherLoadThunk, false),
    SITE("weather reload", WeatherReloadCall, WeatherLoad, kW2, 2, WeatherLoadThunk, false),
    SITE("sky settings load", SkyCommonCall, SkyCommon, kS1, 2, SkyCommonThunk, false),
    SITE("sky settings reload", SkyCommonReloadCall, SkyCommon, kS2, 3, SkyCommonThunk, true),
    SITE("lighting load", LightingParseCall, LightingParse, kL1, 5, LightingThunk, false),
    SITE("sunrise and sunset for scripts", SunTimesCall, SunTimes, kC3, 19, SunTimesThunk, false),
    SITE("full-moon lighting switch", LightSwitchCall, LightSwitch, kL2, 19, LightSwitchThunk, false),
    // water: optional, each on its own (another mod's patch there leaves that one to the game)
    SITE("sea settings load", SeaParseCall, SeaParse, kWS1, 2, SeaParseThunk, true),
    SITE("sea settings reload", SeaReloadCall, SeaParse, kWS2, 7, SeaParseThunk, true),
    SITE("water body settings", BodyParseCall, BodyParse, kWB1, 2, BodyParseThunk, true),
    SITE("pond settings load", PondParseCall0, PondParse, kWP1, 5, PondParseThunk, true),
    SITE("pond settings load (no world)", PondParseCall1, PondParse, kWP2, 10, PondParseThunk, true),
    SITE("pond settings reload", PondReloadCall, PondParse, kWP3, 7, PondParseThunk, true),
    SITE("sea tick", SeaTickCall, SeaTick, kWT1, 15, SeaTickThunk, true),
    SITE("sky release", SkyDtorCall, SkyDtor, kR1, 3, SkyReleaseThunk, true), // (its bytes hold the call to 0x00C12790: no target check)
};
#undef SITE
constexpr size_t kSiteCount = std::size(kSites);
constexpr size_t kSkyReleaseSite = kSiteCount - 1, kSeaTickSite = kSiteCount - 2, kFirstWaterSite = kSiteCount - 8;
constexpr size_t kLightSwitchSite = kFirstWaterSite - 1;
// The functions the sites reach, and "push ebx; mov ebx, ecx" where the curve getters take T into EBX. `id`: also checked
// on other builds, at that id's address (AddrId::Count: Steam 1.67.2 only)
struct Code {
    uintptr_t at; // Steam 1.67.2
    std::vector<BYTE> bytes;
    AddrId id = AddrId::Count;
};
const Code kTargets[] = {
    {0x00C16DD0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x14, 0x53, 0x8B, 0x19, 0x56, 0x8B, 0x71, 0x04}, AddrId::CurveEval}, // [ecx], [ecx+4]
    {0x00C18880, {0x83, 0xEC, 0x28, 0x53, 0x55, 0x8B, 0xE9, 0x56}},
    {0x00C128C0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0x04, 0x0B, 0x00, 0x00, 0x53, 0x56, 0x8B, 0xF1}},
    {0x006C3080, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0xD4, 0x04, 0x00, 0x00, 0x53, 0x56, 0x89, 0x4C, 0x24, 0x40}},
    {0x00C10CD0, {0xD9, 0x81, 0xC4, 0x09, 0x00, 0x00, 0x8B, 0x44, 0x24, 0x04, 0xD9, 0x18, 0xD9, 0x81, 0xC0, 0x09, 0x00, 0x00}},
    {0x006C4770, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x8B, 0x45, 0x08, 0x83, 0xEC, 0x0C, 0x83, 0xF8, 0xFF}},
    {0x00C170AC, {0x53, 0x8B, 0xD9}, AddrId::CurveBlendEbx},
    {0x00C1714F, {0x53, 0x8B, 0xD9}, AddrId::CurveCloudsEbx},
    // follow-ups: the probe queue, the sun light update, the parser's ExteriorLightData stores, the sky pass byte (on other
    // builds the signatures of QueueCapture, SunScaleK / AmbientScaleK and SkyPassAnyway hold these)
    {0x006AE990, {0x83, 0xEC, 0x08, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x14}},
    {0x006C2270, {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x80, 0x90, 0x03, 0x00, 0x00}},
    {0x006C33F9, {0xF3, 0x0F, 0x10, 0x46, 0x48, 0xF3, 0x0F, 0x59, 0x05, 0x34, 0x46, 0xFF, 0x00}},
    {0x006C3417, {0xF3, 0x0F, 0x11, 0x86, 0x20, 0x02, 0x00, 0x00}},
    {0x006C3421, {0xF3, 0x0F, 0x10, 0x46, 0x40, 0xF3, 0x0F, 0x59, 0x05, 0x38, 0x46, 0xFF, 0x00}},
    {0x006C343F, {0xF3, 0x0F, 0x11, 0x86, 0x28, 0x02, 0x00, 0x00}},
    {0x00C15D9F, {0x80, 0x3D, 0x70, 0x3F, 0x18, 0x01, 0x00}},
    // water: the parsers and the sea's tick, SunStretchFactor's reciprocal store, the one reader of WaterDepthFactor,
    // WorldManager::Update's rebuild test, the ponds' ready byte and the water body's ready byte
    {0x00C0C1E0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0xB8, 0x04, 0x00, 0x00, 0x56, 0x8B, 0xF1, 0x57}},
    {0x00B5F530, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0xB8, 0x04, 0x00, 0x00, 0x56, 0x8B, 0xF1, 0x57}},
    {0x00AFACD0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0xCC, 0x04, 0x00, 0x00, 0x56, 0x8D, 0x4C, 0x24}},
    {0x00C0DD60, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x14, 0x53, 0x56, 0x57, 0x8B, 0xF9}},
    {0x00C0C37D, {0x0F, 0x29, 0x86, 0xE0, 0x01, 0x00, 0x00}},
    {0x00B62964, {0x8B, 0x40, 0x60, 0xF3, 0x0F, 0x10, 0x80, 0x9C, 0x02, 0x00, 0x00}},
    {0x00C6D6FB, {0x8B, 0x8E, 0x10, 0x01, 0x00, 0x00, 0x85, 0xC9, 0x8D, 0xBE, 0x10, 0x01, 0x00, 0x00}},
    {0x00AFB586, {0xC6, 0x05, 0xE4, 0xB7, 0x1E, 0x01, 0x01}},
    {0x00B63243, {0x80, 0xBE, 0x10, 0x02, 0x00, 0x00, 0x00}},
};

bool g_use[kSiteCount] = {};     // the site's bytes are the game's (checked at Install)
bool g_written[kSiteCount] = {}; // the site holds our call (pump / menu thread only)
BYTE g_orig[kSiteCount][5] = {}; // the game's CALL at each site (read at Install while not ours; put back by RestoreSites)

void CallBytes(uintptr_t call, uintptr_t to, BYTE out[5]) {
    out[0] = 0xE8;
    const int32_t rel = MemPatch::CalculateRelativeOffset(call, to);
    std::memcpy(out + 1, &rel, 4);
}
uintptr_t CallOf(size_t i) { return At(kSites[i].call); }
uintptr_t SiteAt(size_t i) { return CallOf(i) - kSites[i].callOffset; }

// Other builds: the game's CALL at a site lands on its function; the full-moon switch's thunk (the whole site) is
// "mov eax,[esp+4]; test eax,eax; mov ecx,<blocks>; jnz +5; jmp ...; push eax; call <switch>; ret"
bool GameCallOk(size_t i) {
    const uintptr_t call = CallOf(i), fn = At(kSites[i].fn);
    BYTE c[5];
    int32_t rel;
    if (!call || !fn || !MemPatch::ReadBytes(call, c, 5) || c[0] != 0xE8) return false;
    std::memcpy(&rel, c + 1, 4);
    if (call + 5 + static_cast<intptr_t>(rel) != fn) return false;
    if (i != kLightSwitchSite) return true;
    BYTE head[13], push = 0;
    std::memcpy(head, kL2, sizeof head);
    const uint32_t g = static_cast<uint32_t>(Blocks());
    std::memcpy(head + 7, &g, 4);
    return MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(SiteAt(i)), head, sizeof head) && MemPatch::ReadBytes(call - 1, &push, 1) && push == 0x50;
}

// Read-only. 0 when every required check holds; else its number (1-based: the sites, then the targets)
// A site that still holds our call (Uninstall puts the game's back later, in Service) counts as the game's bytes.
int CheckCode() {
    const bool fixed = GameAddr::IsFixed();
    if (!fixed && !GameAddr::GroupAvailable("SkyLight")) return -1;
    // a group with an address missing stays the game's as a whole (never part of the water or the picture swap)
    const bool waterCode = WaterCode();
    const bool picCode = fixed || GameAddr::GroupAvailable("SkyTextures");
    for (size_t i = 0; i < kSiteCount; i++) {
        BYTE want[32];
        if (kSites[i].count > sizeof(want)) return static_cast<int>(i) + 1;
        const bool code = i >= kFirstWaterSite && i < kSkyReleaseSite ? waterCode : i == kSkyReleaseSite ? picCode : true;
        if (!code) g_use[i] = false;
        else if (fixed) {
            std::memcpy(want, kSites[i].bytes, kSites[i].count);
            if (g_written[i]) CallBytes(CallOf(i), reinterpret_cast<uintptr_t>(kSites[i].hook), want + kSites[i].callOffset);
            g_use[i] = MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(SiteAt(i)), want, kSites[i].count);
        } else if (g_written[i]) {
            CallBytes(CallOf(i), reinterpret_cast<uintptr_t>(kSites[i].hook), want);
            g_use[i] = MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(CallOf(i)), want, 5);
        } else {
            g_use[i] = GameCallOk(i);
        }
        if (g_use[i] && !g_written[i]) g_use[i] = MemPatch::ReadBytes(CallOf(i), g_orig[i], 5);
        if (!g_use[i] && !kSites[i].optional) return static_cast<int>(i) + 1;
        if (!g_use[i]) LOG_WARNING(std::format("[SkyLight] {} hook skipped ({})", kSites[i].name, code ? "site in use" : "not found on this game version"));
        if (i == kSkyReleaseSite) g_picSiteBusy = !g_use[i];
    }
    // the parsers (a taken sea tick only delays the water to the pump)
    g_waterSiteBusy = !std::all_of(g_use + kFirstWaterSite, g_use + kSeaTickSite, [](bool u) { return u; });
    for (size_t i = 0; i < std::size(kTargets); i++) {
        const Code& c = kTargets[i];
        if (!fixed && c.id == AddrId::Count) continue;
        if (!MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(fixed ? c.at : At(c.id)), c.bytes.data(), c.bytes.size()))
            return static_cast<int>(kSiteCount + i) + 1;
    }
    g_evalFn = At(AddrId::CurveEval);
    return 0;
}

// Only the sites that still hold our call go back (another mod may have patched one since: it is left alone). The sky
// release stays while copies may be bound: DropPictures needs the game's textures, kept valid by that hook (the pump
// calls this again after the drop).
void RestoreSites() {
    for (size_t i = 0; i < kSiteCount; i++) {
        if (!g_written[i] || (i == kSkyReleaseSite && g_picShown.load())) continue;
        BYTE ours[5];
        CallBytes(CallOf(i), reinterpret_cast<uintptr_t>(kSites[i].hook), ours);
        if (!MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(CallOf(i)), ours, 5)) g_written[i] = false;
        else if (MemPatch::WriteCodeSuspended(CallOf(i), g_orig[i], 5)) g_written[i] = false;
    }
    Lock lock;
    g_lastSection = g_savedSection = -1;
    g_saveArmed = false;
    if (!g_written[kSkyReleaseSite]) { // no release hook now: the next sky is taken again once the sites are written
        g_picSky = g_picFreed = 0;
        for (auto& g : g_picGame) g = nullptr;
    }
}
bool SitesWritten() {
    for (bool w : g_written)
        if (w) return true;
    return false;
}
bool WriteSites() {
    BYTE ours[kSiteCount][5];
    MemPatch::CodeWrite w[kSiteCount];
    size_t n = 0;
    for (size_t i = 0; i < kSiteCount; i++) {
        if (!g_use[i] || g_written[i]) continue;
        CallBytes(CallOf(i), reinterpret_cast<uintptr_t>(kSites[i].hook), ours[i]);
        const bool same = GameAddr::IsFixed() ? MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(SiteAt(i)), kSites[i].bytes, kSites[i].count)
                                              : MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(CallOf(i)), g_orig[i], 5);
        if (!same) return false; // changed since Install
        w[n++] = {CallOf(i), ours[i], 5, 5};
    }
    if (n == 0) return true;
    const bool ok = MemPatch::WriteCodeBatchSuspended(w, n);
    for (size_t i = 0; i < kSiteCount; i++) g_written[i] = g_written[i] || g_use[i];
    if (!ok) RestoreSites();
    return ok;
}

// ---- Sky pictures (render thread, at Present; docs/features/sky-and-light.md "Sky pictures") ----
// A sky texture slot holds the TextureResource at +0x10 (0, or low bits set while it loads); its IDirect3DBaseTexture9*
// is at +0x58 (engine texture object +0x28, D3D pointer +0x30). The game binds it through 0x0060ED60, which skips the
// device call while its own cache (renderer +0x120 + stage*4) says it is bound: a swapped stage keeps the copy until the
// game binds something else there, so the copies go only after DropPictures put the game's textures back.
// shortcut: only the sun and its glow (the built-in styles' pictures); clouds (the cloud object, owner+0x68) and stars
// (+0x3B8, cube +0x238) get their slots with the first style that carries them (style files)
constexpr uint16_t kPictureSlot[kPictureKinds] = {0x4A8, 0x4C0, 0, 0};
constexpr const char* kPicHook = "SkyLightTex";
constexpr UINT kPicSize = 128, kPicLevels = 8, kPicChain = static_cast<UINT>(kPictureChain); // look_pictures.py: 128 px, 8 levels, one byte a texel
std::atomic<IDirect3DTexture9*> g_picCopy[kPictureKinds] = {};
std::atomic<bool> g_picSwapped{false}; // a swap since the copies were made (the developer log's first frame)
bool g_picLogged = false;

// The style's picture as the mod's own file samples it: A8R8G8B8, r = g = b = the grey byte, a = 255 (managed: kept
// through a device reset)
IDirect3DTexture9* MakePicture(IDirect3DDevice9* dev, const BYTE* grey) {
    IDirect3DTexture9* tex = nullptr;
    if (FAILED(dev->CreateTexture(kPicSize, kPicSize, kPicLevels, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex) return nullptr;
    for (UINT l = 0, s = kPicSize; l < kPicLevels; l++, s >>= 1) {
        D3DLOCKED_RECT r;
        if (FAILED(tex->LockRect(l, &r, nullptr, 0))) {
            tex->Release();
            return nullptr;
        }
        for (UINT y = 0; y < s; y++) {
            auto* row = reinterpret_cast<uint32_t*>(static_cast<BYTE*>(r.pBits) + static_cast<size_t>(y) * r.Pitch);
            for (UINT x = 0; x < s; x++) row[x] = 0xFF000000u | *grey++ * 0x010101u;
        }
        tex->UnlockRect(l);
    }
    return tex;
}

// Every stage holding a copy takes the game's texture back (or none, its sky gone), then the swap and the copies go
void DropPictures(IDirect3DDevice9* dev) {
    if (dev) {
        Lock lock; // the game's textures stay alive meanwhile (SkyReleaseThunk waits)
        for (DWORD st = 0; st < 16; st++) {
            IDirect3DBaseTexture9* t = D3D9Hooks::BoundTexture(dev, st);
            for (int k = 0; t && k < kPictureKinds; k++)
                if (t == g_picCopy[k].load()) D3D9Hooks::CallOriginalSetTexture(dev, st, g_picGame[k].load());
        }
    }
    D3D9Hooks::UnregisterAll(kPicHook);
    for (auto& c : g_picCopy)
        if (IDirect3DTexture9* t = c.exchange(nullptr)) t->Release();
}

bool MakePictures(IDirect3DDevice9* dev, uint32_t want) {
    HMODULE self = nullptr;
    if (!dev || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&MakePictures), &self))
        return false;
    const unsigned has = want >> 8 & 0xFF, on = want & 0xFF;
    std::shared_ptr<const std::vector<unsigned char>> file; // a style file's chains, else the built-in's RCDATA
    {
        Lock lock;
        file = g_picData;
    }
    const BYTE* p = nullptr;
    size_t size = 0;
    if (file) p = file->data(), size = file->size();
    else if (const HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(want >> 16), MAKEINTRESOURCEW(10))) // RT_RCDATA
        if (const HGLOBAL data = LoadResource(self, res)) p = static_cast<const BYTE*>(LockResource(data)), size = SizeofResource(self, res);
    if (!p || size != std::popcount(has) * kPicChain) return false;
    bool any = false;
    for (int k = 0, at = 0; k < kPictureKinds; k++) {
        if (!(has >> k & 1)) continue;
        if ((on >> k & 1) && kPictureSlot[k]) {
            IDirect3DTexture9* t = MakePicture(dev, p + static_cast<size_t>(at) * kPicChain);
            if (!t) return false;
            g_picCopy[k] = t;
            any = true;
        }
        at++;
    }
    if (!any) return true;
    // Late: after the features that read the game's texture; the copy is bound in its place and the device call skipped
    D3D9Hooks::RegisterSetTexture(kPicHook, [](D3D9Hooks::DeviceContext& ctx, DWORD stage, IDirect3DBaseTexture9* t) {
        if (t)
            for (int k = 0; k < kPictureKinds; k++)
                if (t == g_picGame[k].load(std::memory_order_relaxed)) {
                    IDirect3DTexture9* c = g_picCopy[k].load(std::memory_order_relaxed);
                    if (!c) break;
                    D3D9Hooks::CallOriginalSetTexture(ctx.device, stage, c);
                    g_picSwapped.store(true, std::memory_order_relaxed);
                    return D3D9Hooks::HookAction::Skip;
                }
        return D3D9Hooks::HookAction::Continue;
    }, D3D9Hooks::Priority::Late);
    return true;
}

void UpdatePictures(IDirect3DDevice9* dev) {
    const uint32_t want = g_picWant.load();
    if (want != g_picShown) {
        if (g_picShown) {
            DropPictures(dev);
            LOG_INFO("[SkyLight] sky pictures: the game's own again");
        }
        g_picShown = want;
        g_picSwapped = g_picLogged = false;
        g_picFailed = want && !MakePictures(dev, want);
        if (g_picFailed) {
            DropPictures(dev);
            LOG_WARNING("[SkyLight] the style's sky pictures could not be made; the game's are drawn");
        } else if (want) {
            LOG_INFO(std::format("[SkyLight] sky pictures: the style's ({:#x} of {:#x})", want & 0xFF, want >> 8 & 0xFF));
        }
    }
    if (!g_picShown) return;
    {
        Lock lock;
        // a sky is taken only while its release is hooked (else a freed sky could be read), again every frame (a new
        // world's sky), never the one just released
        if (g_written[kSkyReleaseSite]) {
            uintptr_t t = 0, sky = 0;
            ResolveWorld(t, sky);
            if (sky != g_picFreed) g_picFreed = 0; // (the world manager has let the freed sky go)
            g_picSky = sky == g_picFreed ? 0 : sky;
        }
        for (int k = 0; k < kPictureKinds; k++) {
            uintptr_t res = 0, d = 0;
            if (!(g_picSky && kPictureSlot[k] && ReadU(g_picSky + kPictureSlot[k] + 0x10, res) && res && !(res & 3) && ReadU(res + 0x58, d))) d = 0;
            const auto g = reinterpret_cast<IDirect3DBaseTexture9*>(d);
            if (g_picGame[k].exchange(g) != g && !kPublicBuild)
                LOG_INFO(std::format("[SkyLight] sky pictures: the game's {} texture is {:#x} (sky {:#x})", kPictureKey[k], d, g_picSky));
        }
    }
    if (!kPublicBuild && !g_picLogged && g_picSwapped.load()) {
        g_picLogged = true;
        LOG_INFO(std::format("[SkyLight] sky pictures: first frame drawn with the style's (sun {:#x}, glow {:#x})",
                             reinterpret_cast<uintptr_t>(g_picCopy[kSunPicture].load()), reinterpret_cast<uintptr_t>(g_picCopy[kGlowPicture].load())));
    }
}

// Pump / menu thread: what the sky-update thread has not done within a second (or with no world) is done here
void Service(bool force) {
    if (g_reqSeq != g_doneSeq) {
        uintptr_t t = 0, sky = 0;
        ResolveWorld(t, sky);
        if (force || !t || !sky || GetCurrentThreadId() == g_gameThread || GetTickCount() - g_reqTick > 1000) {
            Lock lock;
            SwitchLocked();
        }
    }
    // the water when the sea's tick did not run within a second (or cannot: no sea, its site not ours); the water bodies
    // only when the tick cannot run at all (the pump must not race their list)
    if (g_waterDirty || g_bodiesDirty || g_seaRebuild) {
        Lock lock;
        uintptr_t wm = 0, sea = 0;
        const bool tick = g_written[kSeaTickSite] && ReadU(At(AddrId::WorldManagerPtr), wm) && wm && ReadU(wm + 0x60, sea) && sea;
        if (!tick || ((g_waterDirty || g_seaRebuild) && GetTickCount() - g_waterTick > 1000)) ApplyWater(false, tick);
    }
    if (g_reqSeq == g_doneSeq && SitesWritten()) {
        bool off;
        {
            Lock lock;
            off = g_look == nullptr && !g_waterDirty && !g_bodiesDirty && !g_seaRebuild && g_sea.v.empty() && g_pond.v.empty() && g_bodies.empty();
        }
        uintptr_t t = 0, sky = 0;
        float len = 0.0f;
        ResolveWorld(t, sky);
        const bool fading = t && sky && ReadF(Blocks() + 0x140, len) && len > 1e-5f; // (LightSwitchThunk mends what Create a Sim saves in the middle of it)
        if (off && !g_held && !fading) RestoreSites(); // a hold keeps them: no thread suspends, and the saved block stays tracked
    }
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !SitesWritten()) { // nothing reads the curves through the thunk now
        Lock lock;
        FreeRetired();
    }
}

std::mutex g_pump; // Install / Uninstall (menu thread) and Update (pump thread): the code sites and the requests

// A request with the same style and edits as the last one changes nothing (no rewrite, no fade)
void Request(std::shared_ptr<const CompiledStyle> style, bool quick = false) {
    Lock lock;
    const CompiledStyle* w = g_want.get();
    if (w == style.get() || (w && style && w->style == style->style && w->edits == style->edits)) return;
    RequestLocked(std::move(style));
    g_quickSeq = quick ? g_reqSeq : 0;
}

// [patches.SkyLight] style, edits, deleting. The menu (render thread) and the pump read and write them: one mutex.
class StyleSetting : public PatchSetting {
  public:
    StyleSetting() : PatchSetting("style", "Sky style") {}
    struct State {
        std::string style = kGameStyle;
        Edits edits;
        std::vector<std::string> deleting; // style files waiting for their undo toast to close
    };
    State Get() const {
        std::lock_guard l(m_);
        return s_;
    }
    std::string Style() const {
        std::lock_guard l(m_);
        return s_.style;
    }
    void Set(State s) {
        std::lock_guard l(m_);
        s_ = std::move(s);
        rev_++;
    }
    // Bumped by every Set: the menu's per-frame reads (FrameChanges) read again within the frame after a change
    unsigned Rev() const { return rev_.load(); }
    void Reset() override { // (a delete waiting for its toast still happens)
        State s;
        s.deleting = Get().deleting;
        Set(std::move(s));
    }
    void Save(toml::table& t) const override { Write(Get(), t); }
    void SaveDefault(toml::table& t) const override { // no `deleting`: Reset all must not bring a deleted style back
        Write({}, t);
        t.erase("deleting");
    }
    // An old table has `look` (a built-in id or an old saved value) and no edits; a table without either keeps the style
    void Load(const toml::table& t) override {
        const auto saved = t["style"].value<std::string>();
        const auto old = t["look"].value<std::string>();
        State s = Get();
        if (saved || old) {
            const std::string id = StyleId(saved ? *saved : *old);
            if (id.empty()) {
                LOG_WARNING("[SkyLight] unknown sky style in the settings; kept " + s.style); // and its edits
            } else {
                s.style = id;
                const toml::table* e = t["edits"].as_table();
                s.edits = e ? EditsFromToml(*e) : Edits{};
            }
        }
        if (const toml::array* d = t["deleting"].as_array()) {
            // the settings file's list is the first one read: the game quit inside a delete's toast, so FlushDeletes finishes it
            if (!listRead_) AdoptListedDeletes(s.deleting, *d, s.style);
            else KeepListedDeletes(s.deleting, *d);
            listRead_ = true;
        }
        Set(std::move(s));
    }
    bool Draw() override { return false; }

  private:
    static void Write(const State& s, toml::table& t) {
        t.insert_or_assign("style", s.style);
        t.insert_or_assign("edits", EditsToToml(s.edits));
        t.insert_or_assign("deleting", DeletesToToml(s.deleting)); // always, an empty one too: Undo compares only the keys a table has
    }
    mutable std::mutex m_;
    State s_;
    std::atomic<unsigned> rev_{0};
    bool listRead_ = false; // (Load only)
};

// The page's hold eye (render thread): the game's own sky until then (GetTickCount64); the pump carries it out
std::atomic<unsigned long long> g_holdUntil{0};

// The style's name as the menu shows it (English for a built-in, the file's name for a file style)
std::string StyleName(const std::string& style) {
    if (const Look* b = FindBuiltin(style)) return b->meta ? b->meta->name : "Game";
    std::string n = style.substr(style.find(':') + 1);
    if (const size_t dot = n.rfind('.'); dot != std::string::npos && dot > 0) n.resize(dot);
    return n;
}

// Day and night's part shown now: canonical curve time [T+0] (FUN_00C16FE0 stores it; 6 = sunrise, 18 = sunset); -1 with
// no world. Read only for the menu.
int PartNow() {
    uintptr_t t = 0, sky = 0;
    float c = 0.0f;
    ResolveWorld(t, sky);
    return t && ReadF(t, c) && c >= -1.0f && c <= 25.0f ? PartAt(c) : -1;
}
} // namespace
// Seasons (EP8) is what brings the other weathers: Edit for one weather shows only with it.
// shortcut: the Steam layout (<root>\Game\Bin\TS3W.exe beside <root>\EP8), the only game the feature supports
namespace {
int g_seasonsOverride = -1;
}
void OverrideSeasons(int on) { g_seasonsOverride = on; }
bool SeasonsInstalled() {
    if (g_seasonsOverride >= 0) return g_seasonsOverride != 0;
    static const bool has = [] {
        wchar_t p[MAX_PATH];
        const DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH);
        if (!n || n >= MAX_PATH) return false;
        std::wstring root(p, n);
        for (int i = 0; i < 3; i++) {
            const size_t k = root.rfind(L'\\');
            if (k == std::wstring::npos) return false;
            root.resize(k);
        }
        const DWORD a = GetFileAttributesW((root + L"\\EP8\\GameData").c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }();
    return has;
}
namespace {
// Fog's Advanced (render thread; a view, not saved): the weather "Haze, as picked" edits (0 every weather, 1 + w) and the
// part of the day (0 dawn to dusk, 1 + kDawn..)
int g_dayPick = 0, g_herePart = 0;

// What a page row starts from (menu only): the style's own write of the field, else the game's value in the loaded
// world (false: no world, and the style does not set it). The rows of one menu frame share one read: the style's lists
// and the game's saved values are copied once, under one lock, instead of once a row.
bool BaseField(bool skyField, const std::string& style, uint16_t off, float& v) {
    static struct {
        int frame = -1;
        std::string style;
        bool builtin = false;
        std::vector<FieldWrite> sky, weather;
        uintptr_t t = 0, skyBase = 0;
        Snap gameSky, gameWeather;
    } f;
    if (f.frame != ImGui::GetFrameCount() || f.style != style) {
        f.frame = ImGui::GetFrameCount();
        f.style = style;
        const Look* l = FindBuiltin(style);
        const auto file = l ? nullptr : FileStyle(style);
        f.builtin = (l && l->slots) || file;
        f.sky = l && l->slots ? SkyWrites(l->skyIni, l->skyIniCount) : file ? SkyWrites(file->sky.data(), static_cast<int>(file->sky.size())) : std::vector<FieldWrite>{};
        f.weather = l && l->slots ? std::vector<FieldWrite>(l->weather, l->weather + l->weatherCount) : std::vector<FieldWrite>{};
        if (file) // (its weather weights stay in the file: Compile never applies them)
            for (const FieldWrite& w : file->weather)
                if (w.off < 0x10 || (w.off - 0x10) % 0x1A0 != kChanceField) f.weather.push_back(w);
        ResolveWorld(f.t, f.skyBase);
        Lock lock;
        f.gameSky = g_sky;
        f.gameWeather = g_weather;
    }
    if (f.builtin) {
        for (const FieldWrite& w : skyField ? f.sky : f.weather)
            if (w.off == off) return v = w.v, true;
    }
    const uintptr_t base = skyField ? f.skyBase : f.t;
    if (!base) return false;
    return GameField(skyField ? f.gameSky : f.gameWeather, base, off, v) && std::isfinite(v);
}

} // namespace

bool RoomsFading() { return g_roomsLong.load(std::memory_order_relaxed) && GetTickCount() - g_roomsTick.load(std::memory_order_relaxed) < 3000; } // (the last pass over the rooms takes its time too)

void NightColorMoved(bool letGo) {
    if (!g_presentThere.load()) return; // (nothing would put the byte back)
    LetOneSkyPass();
    if (letGo) g_probeWhy = "night color";
}
} // namespace SkyLight

using ApexUi::IconId;

namespace {

using namespace SkyLight;

class SkyLightPatch;
namespace ModsScan {
void Start(unsigned long long maxAgeMs);
}
SkyLightPatch* g_self = nullptr; // the one instance (the menu's card)
std::atomic<const LampSet*> g_worldLamps{nullptr}; // the lamps the loaded world was built with (Update)

class SkyLightPatch : public ApexPatch {
  public:
    SkyLightPatch() : ApexPatch(SkyLight::kName, nullptr) {
        SetStyleSource(&Files::Load); // file styles ("file:<name>") read from Sky styles\, cached
        SetHourWorld([](int slot, std::vector<Key>& out) { // the studio's keys of a slot the style leaves to the game: the world's, live
            uintptr_t t = 0, sky = 0;
            ResolveWorld(t, sky);
            return t && WorldCurves(t)(slot, out);
        });
        auto s = std::make_unique<StyleSetting>();
        style_ = s.get();
        settings.push_back(std::move(s));
        g_self = this;
    }

    bool Install() override {
        std::lock_guard pump(g_pump);
        if (isEnabled) return true;
        lastError.clear();
        g_held = false;
        if (const int bad = CheckCode(); bad != 0) {
            LOG_WARNING(std::format("[SkyLight] the sky code is not the expected code (check {}); the game's sky kept", bad));
            return Fail("The sky code is not the expected code on this game version");
        }
        if (!Apply()) return Fail("The sky code could not be changed; the game's sky is kept");
        EnsureAfterSwitch();
        Lamps::Recorder(true);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        std::lock_guard pump(g_pump);
        if (!isEnabled) return true;
        isEnabled = false;
        g_held = false;
        Request(nullptr); // the scalars go back on the sky update's thread; the code afterwards (Update)
        g_seaHeld = false;
        Service(false);
        UseLamps(nullptr);
        Lamps::Recorder(false);
        return true;
    }

    void Update() override {
        std::lock_guard pump(g_pump);
        const bool held = isEnabled && GetTickCount64() < g_holdUntil.load();
        if ((pendingReinstall.exchange(false) || held != g_held) && isEnabled) {
            const bool quick = held != g_held;
            g_held = held;
            if (held) g_seaHeld = true;
            const bool done = Apply(quick);
            if (!held) g_seaHeld = false; // (now that the switch back is asked for)
            if (!done) Fail("The sky code could not be changed; the game's sky is kept");
        }
        Service(false);
        if (isEnabled) CheckSkyStructs();
        // a world loading builds its lamps with these; in a world, once every recorded lamp was placed again with them
        if (!WorldSession::InWorld() || Lamps::Settled()) g_worldLamps.store(Lamps::Active());
    }

    StyleSetting* Style() const { return style_; }

  private:
    bool Apply(bool quick = false) {
        const StyleSetting::State s = style_->Get();
        std::shared_ptr<const CompiledStyle> l = g_held ? nullptr : Compile(s.style, s.edits);
        if (!g_held && !l && !FindBuiltin(s.style) && !FileStyle(s.style)) LOG_INFO("[SkyLight] the style " + s.style + " is not available; the game's sky is shown");
        if (l && !WriteSites()) {
            LOG_WARNING("[SkyLight] the sky code could not be written; the game's sky kept");
            Request(nullptr);
            Service(false);
            UseLamps(nullptr);
            return false;
        }
        if (!g_held) UseLamps(l.get()); // (the hold eye shows the game's sky only: lamps stay as they are)
        Request(std::move(l), quick);
        Service(false);
        return true;
    }

    // The style's lamps (placed again live by Lamps::Replay) and its Lamp light rows (FollowLampRows); null: the game's
    static void UseLamps(const CompiledStyle* l) {
        // an imported style's lamps (base 0) wait for the Mods scan: a lamp a Mods package changes keeps the package's
        if (l && l->lamps && std::any_of(l->lamps->lites, l->lamps->lites + l->lamps->count, [](const LookLite& r) { return r.base == 0; })) ModsScan::Start(~0ull);
        Lamps::Use(l ? l->lamps : nullptr);
        float m[3];
        WarmthFactors(l ? l->lampWarmth : 0.0f, m);
        const float rows[5] = {m[0], m[1], m[2], l ? l->lampBrightness : 1.0f, l ? l->lampGlow : 1.0f};
        for (int i = 0; i < 5; i++) g_lampRows[i].store(rows[i], std::memory_order_relaxed);
        ObjectLightBridge::SetStyleLamps(m, rows[3], rows[4]);
        Lamps::Tweaks(l && !l->lampTweaks.empty() ? std::make_shared<const std::vector<LampTweakRow>>(l->lampTweaks) : nullptr);
    }

    StyleSetting* style_ = nullptr;
};

// ---- menu: Atmosphere > Style, the Sky style card (docs/ui.md) ----

// Edits dropped or the style changed: saved, and carried out live by the pump
// Undo and redo (SkyLight::Undo): the state before each gesture's first change. A gesture is the ImGui item held while
// it changes things (a slider drag, a point dragged), else one change; a change equal to the state writes nothing
History<StyleSetting::State> g_history;
bool g_historyMuted = false;     // Undo, Redo and a put-back drag set the state without a step
ImGuiID g_gestureId = 0;         // the item of the last step's gesture, and when it was pressed
double g_gestureStart = -1.0;
bool g_stepped = false;          // a step since TakeHistoryMark, and the depth before the first of them
size_t g_markDepth = 0;
StyleSetting::State g_gestureState;               // the state before that step, and where the history stood
History<StyleSetting::State>::Mark g_gestureMark;
bool SameState(const StyleSetting::State& a, const StyleSetting::State& b) { return a.style == b.style && a.edits == b.edits; }
void PutBackDrag(const StyleSetting::State& before, History<StyleSetting::State>::Mark mark);

void SetState(StyleSetting::State s) {
    // Esc called a slider's or a color's drag off: the whole state before it (a "Mixed" row sets several values), without its step
    // (a press that changed nothing yet has no step of its own: the last one is an earlier drag's)
    if (!g_historyMuted && ApexUi::DragCalledOff() && g_gestureId && ImGui::GetActiveID() == g_gestureId &&
        std::fabs(ImGui::GetTime() - static_cast<double>(ImGui::GetCurrentContext()->ActiveIdTimer) - g_gestureStart) < 0.05)
        return PutBackDrag(g_gestureState, std::move(g_gestureMark));
    const StyleSetting::State before = g_self->Style()->Get();
    if (SameState(before, s) && before.deleting == s.deleting) return;
    if (!g_historyMuted && !SameState(before, s)) {
        ImGuiContext* g = ImGui::GetCurrentContext();
        const ImGuiID id = g ? g->ActiveId : 0;
        const double start = id ? ImGui::GetTime() - static_cast<double>(g->ActiveIdTimer) : -1.0;
        if (!SameGesture(id, start, g_gestureId, g_gestureStart, g ? g->IO.MouseDoubleClickTime : 0.0)) {
            if (!g_stepped) g_markDepth = g_history.Depth();
            g_gestureState = before, g_gestureMark = g_history.Here();
            g_history.Push(before);
            g_stepped = true;
        } else if (!g_stepped && g_history.Depth() > 0) {
            g_markDepth = g_history.Depth() - 1, g_stepped = true; // (a double-click's reset: the toast undoes the whole gesture)
        }
        g_gestureId = id, g_gestureStart = start;
    }
    g_self->Style()->Set(std::move(s));
    g_self->NotifySettingChanged();
}
// The state set again without a step (the files waiting for their delete stay as they are now)
void SetQuietly(StyleSetting::State s) {
    s.deleting = g_self->Style()->Get().deleting;
    g_historyMuted = true;
    SetState(std::move(s));
    g_historyMuted = false;
    g_gestureId = 0;
}
// Esc during a drag: the state before it, its step gone and the redo steps of its press back
void PutBackDrag(const StyleSetting::State& before, History<StyleSetting::State>::Mark mark) {
    const size_t depth = mark.depth;
    SetQuietly(before);
    g_history.PutBack(std::move(mark));
    if (g_stepped && g_markDepth >= depth) g_stepped = false;
}
// New style's file while its toast is open (its Undo takes the file away too), and that toast's group
std::string g_createdId, g_createdGroup;
// A style file renamed (to: its new id) or recycled (to empty: the game's sky, as deleting it in use leaves): the undo
// steps follow it, never back to a file that is gone
void FollowStyleFile(const std::string& from, const std::string& to) {
    g_history.Each([&](StyleSetting::State& s) {
        if (s.style != from) return;
        s.style = to.empty() ? std::string(kGameStyle) : to;
        if (to.empty()) s.edits = {};
    });
    if (g_createdId == from) g_createdId = to;
}

// Lamps in use differ from the world's and are not being placed again (the recorder off, or Present on another thread)
bool LampsWaitReload() { return WorldSession::InWorld() && Lamps::Active() != g_worldLamps.load() && !Lamps::Replaying(); }

// Warmth's value as -100 .. +100 (Day and night's Warmth and Lamp warmth)
const char* WarmthText(float v, char (&text)[16]) {
    const long r = std::lround(v * 100.0f);
    std::snprintf(text, sizeof(text), r == 0 ? "%ld" : "%+ld", r);
    return text;
}
// Every warmth row's look: a cool-to-warm track with Cool and Warm under its ends
void WarmthLook(ApexUi::SliderOptions& o) {
    o.leftLabel = "Cool";
    o.rightLabel = "Warm";
    o.trackFrom = IM_COL32(0xBF, 0xD8, 0xFF, 0xFF);
    o.trackTo = IM_COL32(0xFF, 0xB2, 0x5C, 0xFF);
    o.step = 0.01f; // (one shown point of -100 .. +100)
}

// ---- My styles: the picker's style files, their actions and the dialogs (copies of the Shaders look list) ----
bool IsFileStyle(const std::string& style) { return style.rfind("file:", 0) == 0; }
std::string FileOfStyle(const std::string& style) { return IsFileStyle(style) ? style.substr(5) : std::string(); }
std::string ShownStyle(const std::string& style) { return style == kGameStyle ? std::string(I18n::Tr("Game")) : StyleName(style); }
// Changed here and not saved in the style: the edits differ from the ones the style was saved with
bool Edited(const StyleSetting::State& s) { return s.edits != SavedEdits(s.style); }
// The style's sky pictures the swap can show (a picture without a slot, kPictureSlot, gets no switch) and lamps
unsigned StylePictures(const std::string& style) {
    unsigned has = 0;
    if (const Look* l = FindBuiltin(style)) has = l->pictures;
    else if (const auto f = FileStyle(style)) has = f->pictures;
    for (int k = 0; k < kPictureKinds; k++)
        if (!kPictureSlot[k]) has &= ~(1u << k);
    return has;
}
// The kinds of lamp (LITEs, rows sorted by inst then group) the style brings its own light for; 0: the game's lamps
int StyleLampKinds(const std::string& style) {
    const auto f = FileStyle(style);
    const LampSet* s = f ? f->lamps.get() : nullptr;
    if (const Look* l = FindBuiltin(style)) s = l->lamps;
    int n = 0;
    for (int i = 0; s && i < s->count; i++) n += i == 0 || s->lites[i].inst != s->lites[i - 1].inst || s->lites[i].group != s->lites[i - 1].group;
    return n;
}

std::vector<Files::Item> g_files;
std::vector<std::string> g_packages; // .package files put in the Sky styles folder, not imported yet
bool g_filesDirty = true;
std::string g_askNext;               // a style picked while the current one has unsaved edits: AskSaveModal asks first
std::string g_askLine;               // the card's line once that dialog closes, whatever was chosen ("<name> imported")
int g_styleCardFrame = -1;           // the frame the Style card was last drawn (an import asks only while it is shown)
std::string g_renaming;              // the list's rename: one style at a time, in its own row
char g_renameBuf[256] = {}; // (a long UTF-8 name whole: the cut would rename on Enter)
bool g_renameFocus = false;
std::string g_renameRefused; // the name Windows did not take, said under the field
bool g_wantNew = false;              // New style was clicked in the list (the modal opens outside the list)
std::string g_newFrom;               // New style opened by Save a copy…: its name is "<this style> copy"
int g_styleMenuView = 0;             // ShowStyleMenu: the snapshot's views of the Style ⋯ (1) and a list item's ⋯ (2)
// The card's one message (translated): a result ("Saved to <Style>"), a problem the player can fix (amber) or a failure
// (red), with at most one action
enum class LineKind { Info, Fixable, Failure };
enum class LineFix { None, TryAnotherFile, OpenFolder };
std::string g_line;
LineKind g_lineKind = LineKind::Info;
LineFix g_lineFix = LineFix::None;
bool g_lineKeep = false; // the line stays while the style is edited
std::vector<std::string> g_deletedNames;
std::vector<std::string> g_deletedIds; // the files of the delete toast on screen (its Undo brings back every one)
const char* const kDeleteGroup = "sky.styles.delete";
int g_deleteFrame = -1; // the frame of the last delete: its toast's group opens only at the end of that frame

void SetLine(std::string text, LineKind kind = LineKind::Info, LineFix fix = LineFix::None, bool keep = false) {
    g_line = std::move(text);
    g_lineKind = kind;
    g_lineFix = fix;
    g_lineKeep = keep;
}

// The toast text with one more name of the group: "<a> deleted", "<a> and <b> deleted", then "<n> styles deleted"
std::string DeletedText(const std::string& name) {
    if (!ApexUi::ChangeGroupOpen(kDeleteGroup)) g_deletedNames.clear();
    g_deletedNames.push_back(name);
    const auto& n = g_deletedNames;
    return n.size() == 1 ? I18n::Trf("{} deleted", n[0]) : n.size() == 2 ? I18n::Trf("{} and {} deleted", n[0], n[1]) : I18n::Trf("{} styles deleted", n.size());
}

// A style of the player's leaves the list at once and reaches the Recycle Bin when its toast is gone (Undo brings it back
// before that); the style in use goes to the game's sky
void DeleteStyle(const StyleSetting::State& cur, const std::string& id, const std::string& name) {
    g_renaming.clear();
    if (!ApexUi::ChangeGroupOpen(kDeleteGroup)) g_deletedIds.clear();
    g_deletedIds.push_back(id);
    StyleSetting::State s = cur;
    s.deleting.push_back(id);
    if (s.style == id) s.style = kGameStyle, s.edits = {};
    SetState(std::move(s));
    g_deleteFrame = ImGui::GetFrameCount();
    ApexUi::ReportChange(DeletedText(name).c_str(), kDeleteGroup);
}

// A free "<name> copy" (then numbered) in the Sky styles folder
std::string CopyNameOf(const std::string& name) {
    return FreeCopyName(I18n::Trf("{} copy", name), [](const std::string& n) {
        const std::string f = Files::FileNameFor(n);
        return f.empty() || Files::Exists(f);
    });
}

// Whether a style file of this name would read as a built-in style, which would show twice in the list (its name in English
// or as shown, in any case, as file names are)
bool BuiltinName(const std::string& fileName) {
    const std::wstring name = ApexUtil::ToWide(fileName.substr(0, fileName.rfind('.')));
    const auto same = [&](const std::string& o) { return CompareStringOrdinal(name.c_str(), -1, ApexUtil::ToWide(o).c_str(), -1, TRUE) == CSTR_EQUAL; };
    return std::any_of(std::begin(kLooks), std::end(kLooks), [&](const Look& l) {
        const std::string id = std::string("builtin:") + l.id;
        return same(StyleName(id)) || same(ShownStyle(id));
    });
}
// A free name for a new style in the folder: base, then "base 2", "base 3"... (numbered: "base 1" first); never a built-in's
std::string FreeStyleName(const std::string& base, bool numbered = false) {
    for (int n = 1; n < 1000; ++n) {
        const std::string name = n == 1 && !numbered ? base : base + " " + std::to_string(n);
        const std::string file = Files::FileNameFor(name);
        if (!file.empty() && !Files::Exists(file) && !BuiltinName(file)) return name;
    }
    return base;
}

// What the last Save did, said by the bar at the pages' end (ChangesBar), where most saves start: the style it went to, for a
// few seconds, or why it failed, until the style changes again
struct SaveResult {
    std::string text; // translated
    bool failed = false;
    double at = 0.0;  // when
    unsigned rev = 0; // failed: the state that is still not saved
} g_save;
constexpr double kSavedSeconds = 4.0;
bool SaveSaid(std::string text, bool failed) {
    g_save = {std::move(text), failed, ImGui::GetTime(), g_self->Style()->Rev()};
    return !failed;
}

void PickStyle(const StyleSetting::State& cur, const std::string& id) {
    StyleSetting::State s = cur;
    s.style = id;
    s.edits = SavedEdits(id); // a file's own sliders come with it
    s.deleting.erase(std::remove(s.deleting.begin(), s.deleting.end(), id), s.deleting.end()); // (an import can reuse a file waiting in its delete toast)
    SetState(std::move(s));
    SetLine({});
}

// The player's own style file: Save writes into it. A built-in, Game, an imported mod and a file this build reads only in
// part are kept as they are: Save keeps a copy in My styles
bool SavesInPlace(const std::string& style) {
    const auto f = IsFileStyle(style) ? FileStyle(style) : nullptr;
    return f && f->origin != "package" && !f->partial;
}

// [Save] / [Save as my style] (SavesInPlace) and chooses the copy; the bar says the result (Undo would not undo a file)
bool SaveStyle(const StyleSetting::State& cur) {
    StyleFile data;
    if (!Files::Snapshot(cur.style, data)) return SaveSaid(I18n::Tr("This style's file is missing"), true);
    data.edits = cur.edits;
    std::string why;
    const bool partial = IsFileStyle(cur.style) && data.partial; // (written over, the file would lose what this build left out)
    if (IsFileStyle(cur.style) && !partial && data.origin != "package") {
        if (!Files::Write(FileOfStyle(cur.style), data, &why)) {
            LOG_ERROR("[SkyLight] saving " + cur.style + " failed: " + why);
            return SaveSaid(I18n::Trf("Could not save {}", ShownStyle(cur.style)), true);
        }
        LOG_INFO("[SkyLight] saved the changes into " + cur.style);
        return SaveSaid(I18n::Trf("Saved to {}", ShownStyle(cur.style)), false);
    }
    data.name = FreeStyleName(cur.style == kGameStyle ? I18n::Tr("My style") : ShownStyle(cur.style));
    if (!partial) data.origin = "mine";
    std::string stored;
    const std::string file = Files::FileNameFor(data.name);
    if (file.empty() || !Files::Store(file, data, stored, &why)) {
        LOG_ERROR("[SkyLight] saving a copy of " + cur.style + " failed: " + why);
        return SaveSaid(I18n::Trf("Could not save {}", data.name), true);
    }
    LOG_INFO("[SkyLight] saved " + cur.style + " with its changes as Sky styles\\" + stored);
    StyleSetting::State s = cur;
    s.style = "file:" + stored;
    SetState(std::move(s));
    g_stepped = false; // (no toast's Undo leaves the copy: one that follows, "Style changed", comes back to it)
    g_filesDirty = true;
    if (partial) SetLine(I18n::Trf("Saved as {}: the original keeps parts this version can't read", StyleName("file:" + stored)));
    return SaveSaid(I18n::Trf("Saved as {} in My styles", StyleName("file:" + stored)), false);
}

// Save on a page, which stays: a toast still open would put back the style the copy was made from
void SaveHere(const StyleSetting::State& cur) {
    if (SaveStyle(cur) && !SavesInPlace(cur.style)) ApexUi::WithdrawChange();
}

// Duplicate: a file style's file copied as it is (what this build cannot read in it stays), a built-in's data written as a
// new file of the player's; to "<name> copy" (then numbered). The copy is not chosen; the card's line names it
void DuplicateStyle(const std::string& style) {
    const std::string name = CopyNameOf(StyleName(style));
    std::string newId, why;
    bool ok = false;
    if (IsFileStyle(style)) ok = Files::Copy(style, name, newId);
    else if (StyleFile data; Files::Snapshot(style, data)) {
        data.name = name;
        data.origin = "mine";
        std::string stored;
        ok = Files::Store(Files::FileNameFor(name), data, stored, &why);
        newId = "file:" + stored;
    }
    if (!ok) {
        LOG_ERROR("[SkyLight] duplicating " + style + " failed: " + why);
        return SetLine(I18n::Trf("Could not save {}", name), LineKind::Failure, LineFix::OpenFolder);
    }
    LOG_INFO("[SkyLight] duplicated " + style + " as " + newId);
    g_filesDirty = true;
    ApexUi::ReportNotice(I18n::Trf("{} created", StyleName(newId)));
}

// Export... of a style: a file as it is on disk; a built-in (or a file with unsaved changes, from the card) as its text
void ExportStyle(const std::string& style, const Edits* edits) {
    if (!Screen::DeviceWindowed()) // (exclusive full screen shows no other window)
        return SetLine(I18n::Tr("No file window over exclusive full screen: put the file in the Sky styles folder"), LineKind::Fixable, LineFix::OpenFolder);
    if (IsFileStyle(style) && (!edits || *edits == SavedEdits(style))) {
        Files::Export(StyleName(style), FileOfStyle(style), {});
        return;
    }
    StyleFile data;
    if (!Files::Snapshot(style, data)) return SetLine(I18n::Tr("This style's file is missing"), LineKind::Failure);
    if (edits) data.edits = *edits;
    Files::Export(ShownStyle(style), {}, SerializeStyle(data));
}

// ---- packages in Mods ("Mod still in Mods"; an imported style's lamps): an index-only background scan ----
namespace ModsScan {
struct Pack {
    uint64_t size = 0, time = 0;
    bool sky = false;
    std::string sha; // sky packages only
    bool hash = false; // sha still to be read (this scan)
    std::vector<std::pair<uint64_t, uint32_t>> lites;
};
struct Found {
    std::wstring path;
    std::string file, sha;
};
std::mutex g_mx;
std::map<std::wstring, Pack> g_cache; // (under g_mx) by path: a package is read again only when its size or time changed
std::vector<Found> g_sky;             // (under g_mx) the packages holding resources the sky loaders read
std::atomic<bool> g_busy{false};
std::atomic<unsigned long long> g_done{0}; // the tick the last scan ended (0: none yet)

// A scan unless one ended less than maxAgeMs ago (~0ull: only when none ran yet) or one is running
void Start(unsigned long long maxAgeMs) {
    const unsigned long long done = g_done.load();
    if (done && (maxAgeMs == ~0ull || GetTickCount64() - done < maxAgeMs)) return;
    const std::wstring docs = ApexPaths::GameDocumentsDirectory();
    if (docs.empty() || g_busy.exchange(true)) return;
    if (!HookGuard::StartDetached("SkyLight: packages in Mods", [docs] {
            SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // (low CPU and disk priority)
            const unsigned long long t0 = GetTickCount64();
            std::vector<std::wstring> files;
            Dbpf::Collect(docs + L"Mods\\", L".package", 6, files);
            std::map<std::wstring, Pack> old, next;
            {
                std::lock_guard l(g_mx);
                old = g_cache;
            }
            std::vector<Found> sky;
            std::vector<std::pair<uint64_t, uint32_t>> lites;
            for (const std::wstring& path : files) {
                WIN32_FILE_ATTRIBUTE_DATA a{};
                if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) continue;
                const uint64_t size = static_cast<uint64_t>(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
                const uint64_t time = static_cast<uint64_t>(a.ftLastWriteTime.dwHighDateTime) << 32 | a.ftLastWriteTime.dwLowDateTime;
                Pack p;
                if (const auto it = old.find(path); it != old.end() && it->second.size == size && it->second.time == time) p = it->second;
                else {
                    p.size = size, p.time = time;
                    if (!Import::ScanIndex(path, p.sky, p.lites)) p.sky = false, p.lites.clear();
                    p.hash = p.sky && size <= Import::kMaxPackageBytes;
                }
                lites.insert(lites.end(), p.lites.begin(), p.lites.end());
                next.emplace(path, std::move(p));
            }
            Lamps::SetModsLites(std::move(lites)); // (before the hashes: the lamps wait on the keys only)
            for (const std::wstring& path : files) {
                const auto it = next.find(path);
                if (it == next.end()) continue;
                Pack& p = it->second;
                if (p.hash) p.sha = Import::Sha256File(path), p.hash = false;
                if (p.sky) sky.push_back({path, ApexUtil::ToUtf8(path.substr(path.find_last_of(L'\\') + 1)), p.sha});
            }
            const size_t skyCount = sky.size();
            {
                std::lock_guard l(g_mx);
                g_cache = std::move(next);
                g_sky = std::move(sky);
            }
            LOG_INFO(std::format("[SkyLight] Mods: {} packages, {} change the sky ({} ms)", files.size(), skyCount, GetTickCount64() - t0));
            SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
            g_done.store(std::max(GetTickCount64(), 1ull));
            g_busy = false;
        }))
        g_busy = false;
}

// The package to name for a style: the same mod (its sha256), else any package that changes the sky; false: none
bool Pick(const std::string& sha, Found& out) {
    std::lock_guard l(g_mx);
    for (const Found& f : g_sky)
        if (!sha.empty() && f.sha == sha) return out = f, true;
    if (g_sky.empty()) return false;
    out = g_sky.front();
    return true;
}

// Explorer with the file selected, on a short-lived thread
void ShowFile(const std::wstring& path) {
    HookGuard::StartDetached("SkyLight: show a package in Mods", [args = L"/select,\"" + path + L"\""] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) CoUninitialize();
    });
}
} // namespace ModsScan

// The sha256 of the package a style came from (an import's [source], a built-in's), "" when none
std::string StyleSourceSha(const std::string& style) {
    if (const Look* l = FindBuiltin(style)) return l->meta ? l->meta->sourceSha256 : "";
    const auto f = FileStyle(style);
    return f ? f->sourceSha256 : std::string();
}

// ---- [Import] (the style list's footer): a lighting mod (.package) converted into a style, or a style file copied in ----
struct Imported {
    std::string id, name;
    const char* error = nullptr; // English (translated on the card line)
};
std::mutex g_importMx;
std::optional<Imported> g_imported; // (under g_importMx) the last import's result for MenuFrame
std::string g_importName;            // (under g_importMx) the file being converted, for the card's "Importing <name>…"
std::atomic<bool> g_importBusy{false};

// The conversion (the dialog's thread): stored in Sky styles (the same package again reuses its file)
Imported ImportFile(const std::wstring& path) {
    const std::string file = ApexUtil::ToUtf8(path.substr(path.find_last_of(L"\\/") + 1));
    Imported r;
    std::string stored, why;
    if (file.size() > 8 && _stricmp(file.c_str() + file.size() - 8, ".apexsky") == 0) {
        std::string bytes;
        WIN32_FILE_ATTRIBUTE_DATA a{};
        StyleFile probe;
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || a.nFileSizeHigh || a.nFileSizeLow > kMaxStyleBytes || !ApexUtil::ReadFileBytes(path, bytes) ||
            !ParseStyle(bytes, probe)) {
            LOG_WARNING("[SkyLight] import of " + file + " failed: not a sky style file");
            r.error = "This file is not a sky style";
            return r;
        }
        if (!Files::StoreBytes(file, bytes, stored, nullptr, &why)) {
            LOG_ERROR("[SkyLight] import of " + file + " could not be saved: " + why);
            r.error = "The style could not be saved in the Sky styles folder";
            return r;
        }
    } else {
        const Import::Result res = Import::FromPackage(path, file);
        for (const std::string& n : res.notes) LOG_INFO("[SkyLight] import " + file + ": " + n);
        if (res.error != Import::Error::None) {
            r.error = res.error == Import::Error::NotPackage ? "This file is not a Sims 3 package"
                      : res.error == Import::Error::NoSky    ? "This package has no sky or light settings"
                                                              : "This package could not be read";
            LOG_WARNING("[SkyLight] import of " + file + ": " + r.error);
            return r;
        }
        std::string name = Files::FileNameFor(res.style.name);
        if (name.empty()) name = Files::FileNameFor(I18n::Tr("Imported style"));
        if (!Files::Store(name, res.style, stored, &why)) {
            LOG_ERROR("[SkyLight] import of " + file + " could not be saved: " + why);
            r.error = "The style could not be saved in the Sky styles folder";
            return r;
        }
        std::string parts;
        for (const std::string& id : res.style.leftOut) parts += (parts.empty() ? "" : ", ") + id;
        LOG_INFO(std::format("[SkyLight] imported {} as Sky styles\\{} ({} curves, {} lamps{}{})", file, stored, res.style.curves.size(), res.style.lites.size(),
                             parts.empty() ? "" : "; left out: ", parts));
    }
    r.id = "file:" + stored;
    r.name = StyleName(r.id);
    return r;
}

// The open dialog's window (set on the dialog's thread once it exists) and a Cancel asked for before that, for the card's Cancel
std::atomic<HWND> g_importWnd{nullptr};
std::atomic<bool> g_importCancel{false};
std::atomic<bool> g_importDialog{false}; // the busy import is the dialog's (not a package from the Sky styles folder)
const char* ExportWhy() { return Files::ExportBusy() ? "Choose where to save it in the window that opened" : ""; }
std::string ImportWhy() { // why nothing else can be imported now (one at a time)
    if (!g_importBusy.load()) return {};
    std::lock_guard l(g_importMx);
    return g_importDialog.load() || g_importName.empty() ? std::string(I18n::Tr("Choose the file in the window that opened")) : I18n::Trf("Importing {}\xE2\x80\xA6", g_importName);
}

// The dialog over the game: owned by the game's window, on top and in front (unowned, it opened behind a borderless game,
// out of sight, and the Import button stayed busy). The game's window is enabled again: the game and the card's Cancel
// stay usable while the dialog is open.
struct ImportEvents final : IFileDialogEvents {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IFileDialogEvents)) return *out = this, S_OK;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; } // (on the thread's stack for the whole Show)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog* dialog) override { // (the first one: the dialog's window exists)
        if (g_importWnd.load()) return S_OK;
        HWND wnd = nullptr;
        IOleWindow* ole = nullptr;
        if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&ole)))) ole->GetWindow(&wnd), ole->Release();
        if (!wnd) return S_OK;
        g_importWnd = wnd;
        if (g_importCancel.load()) return dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED)), S_OK;
        if (const HWND game = Overlay::Window()) EnableWindow(game, TRUE);
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(wnd);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE*) override { return E_NOTIMPL; }
};

// [Import]: the Windows open dialog, then the conversion; with a path (a package put in the Sky styles folder) the
// conversion only. Exclusive fullscreen shows no other window: the card says where to put the file instead.
void StartImport(std::wstring path = {}) {
    if (path.empty() && !Screen::DeviceWindowed())
        return SetLine(I18n::Tr("No file window over exclusive full screen: put the file in the Sky styles folder"), LineKind::Fixable, LineFix::OpenFolder);
    if (g_importBusy.exchange(true)) return;
    g_importWnd = nullptr;
    g_importCancel = false;
    g_importDialog = path.empty();
    {
        std::lock_guard l(g_importMx);
        g_importName.clear(); // (set once the file is known)
    }
    std::wstring label = ApexUtil::ToWide(I18n::Tr("Lighting mods and sky styles"));
    if (!HookGuard::StartDetached("SkyLight: import a lighting mod", [label = std::move(label), picked = std::move(path)]() mutable {
            std::optional<Imported> result;
            struct Finish {
                std::optional<Imported>& result;
                ~Finish() {
                    std::lock_guard l(g_importMx);
                    if (result) g_imported = std::move(result);
                    g_importWnd = nullptr;
                    g_importBusy = false;
                }
            } finish{result};
            if (picked.empty()) {
                const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (FAILED(com)) return;
                IFileDialog* dialog = nullptr;
                if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                    const COMDLG_FILTERSPEC types[] = {{label.c_str(), L"*.package;*.apexsky"}};
                    dialog->SetFileTypes(1, types);
                    DWORD options = 0;
                    dialog->GetOptions(&options);
                    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_FILEMUSTEXIST);
                    ImportEvents events;
                    DWORD cookie = 0;
                    const bool advised = SUCCEEDED(dialog->Advise(&events, &cookie));
                    IShellItem* item = nullptr;
                    const HRESULT shown = dialog->Show(Overlay::Window());
                    g_importWnd = nullptr, g_importDialog = false; // (closed: the card's Cancel and "choose the file" line go)
                    if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
                        PWSTR p = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) picked = p, CoTaskMemFree(p);
                        item->Release();
                    } else if (shown != HRESULT_FROM_WIN32(ERROR_CANCELLED))
                        LOG_WARNING(std::format("[SkyLight] the import dialog could not open (0x{:08X})", static_cast<unsigned>(shown)));
                    if (advised) dialog->Unadvise(cookie);
                    dialog->Release();
                }
                CoUninitialize();
            }
            if (picked.empty()) return; // (cancelled: nothing to say)
            {
                const std::wstring file = picked.substr(picked.find_last_of(L"\\/") + 1);
                std::lock_guard l(g_importMx);
                g_importName = ApexUtil::ToUtf8(file.substr(0, file.rfind(L'.')));
            }
            result = ImportFile(picked);
        }))
        g_importBusy = false;
}

// The card's Cancel while the dialog is open: closed on its own thread (a message), or as soon as it exists
void CancelImport() {
    g_importCancel = true; // first: a dialog appearing now reads it after it publishes its window
    if (const HWND wnd = g_importWnd.load()) PostMessageW(wnd, WM_COMMAND, IDCANCEL, 0);
}

// An import's left-out parts, translated ("the lamp list and the water"; count: how many)
std::string LeftOutList(const std::vector<std::string>& ids, size_t& count) {
    std::vector<std::string> parts;
    for (const std::string& id : ids)
        for (const auto& [key, phrase] : Import::kLeftOut)
            if (id == key) parts.push_back(I18n::Tr(phrase));
    count = parts.size();
    if (parts.empty()) return {};
    std::string list = parts.back();
    if (parts.size() > 1) {
        std::string head;
        for (size_t i = 0; i + 1 < parts.size(); i++) head += (i ? ", " : "") + parts[i];
        list = I18n::Trf("{} and {}", head, parts.back());
    }
    return list;
}

std::string g_tileFocus; // the style whose tile the keyboard goes to (StyleGallery), after its rename field

// A style of the list turned into its rename field: Enter or Rename renames the file, Esc or Cancel keeps it
void RenameRow(const Files::Item& item) {
    const std::string file = Files::FileNameFor(g_renameBuf), id = "file:" + file;
    const bool taken = _stricmp(id.c_str(), item.id.c_str()) != 0 && (BuiltinName(file) || std::any_of(g_files.begin(), g_files.end(), [&](const Files::Item& o) { return _stricmp(o.id.c_str(), id.c_str()) == 0; }));
    const int done = ApexUi::PickerRenameRow(g_renameBuf, sizeof(g_renameBuf), g_renameFocus, nullptr,
                                             file.empty() || taken || g_renameRefused == g_renameBuf ? "That name is taken or can't be used" : nullptr);
    if (done && !ImGui::GetIO().MouseReleased[ImGuiMouseButton_Left]) g_tileFocus = item.id; // (the keyboard goes back to its tile)
    if (done == 1) return g_renaming.clear();
    if (done != 2) return;
    if (file == FileOfStyle(item.id)) return g_renaming.clear(); // unchanged
    std::string newId;
    if (!Files::Rename(item.id, g_renameBuf, newId)) {
        g_renameRefused = g_renameBuf; // the field stays
        return;
    }
    LOG_INFO("[SkyLight] renamed " + item.id + " to " + newId);
    FollowStyleFile(item.id, newId); // (no step: Undo would point at the old name, gone)
    StyleSetting::State s = g_self->Style()->Get();
    if (s.style == item.id) { // the changes made here stay with it
        s.style = newId;
        SetQuietly(std::move(s));
    }
    g_renaming.clear();
    if (!g_tileFocus.empty()) g_tileFocus = newId;
    g_filesDirty = true;
    ApexUi::ReportNotice(I18n::Trf("Renamed to {}", StyleName(newId)));
}

// Deleted styles leave the list at once and reach the Recycle Bin when their toast is gone (Undo needs no Recycle Bin: the
// `deleting` list is part of the settings table). Every menu frame (SkyLight::MenuFrame).
void FlushDeletes() {
    if (!g_self || ApexUi::ChangeGroupOpen(kDeleteGroup) || g_deleteFrame == ImGui::GetFrameCount()) return;
    StyleSetting::State s = g_self->Style()->Get();
    if (s.deleting.empty()) return;
    for (const std::string& id : s.deleting)
        if (id != s.style) Files::Recycle(id), FollowStyleFile(id, {}); // (the style in use came back while its toast was open)
    s.deleting.clear();
    SetState(std::move(s));
    g_filesDirty = true;
}

// "New style": a name, then Start from Current sky (the chosen style with the changes made here) or Game's sky (an empty
// style: the world's own sky everywhere); Create writes Sky styles\<name>.apexsky and chooses it
void NewStyleModal(const StyleSetting::State& cur) {
    static char name[256] = {};
    static int from = 0;
    if (g_wantNew) {
        const std::string base = g_newFrom.empty() ? FreeStyleName(I18n::Tr("My style"), true) : CopyNameOf(std::exchange(g_newFrom, {}));
        std::snprintf(name, sizeof(name), "%s", base.c_str());
        from = cur.style != kGameStyle || Edited(cur) ? 0 : 1;
        g_wantNew = false;
        ImGui::OpenPopup("##NewStyle");
    }
    if (!ApexUi::BeginModal("##NewStyle", ApexUi::kModalNarrow)) return;
    {
        ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const bool close = ApexUi::ModalHeader(IconId::Plus, "New style", "Saved in the Sky styles folder, then chosen");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ApexUi::NameField("##StyleName", "Name of the style", name, sizeof(name), ImGui::GetContentRegionAvail().x, ImGuiInputTextFlags_EnterReturnsTrue);
        const std::string file = Files::FileNameFor(name);
        const bool taken = !file.empty() && (Files::Exists(file) || BuiltinName(file));
        if (enter && (file.empty() || taken)) ImGui::SetKeyboardFocusHere(-1); // (a refused name: the field keeps the keyboard)
        if (taken) ApexUi::IconNote(IconId::TriangleAlert, "A style with this name exists already", VioletTheme::kWarning);
        else if (file.empty() && name[0]) ApexUi::IconNote(IconId::TriangleAlert, "Use letters, digits and spaces for the name", VioletTheme::kWarning);
        static const char* const kFrom[] = {"Current sky", "Game's sky"};
        const std::string current = Edited(cur) ? I18n::Trf("{} with your changes", ShownStyle(cur.style)) : ShownStyle(cur.style);
        ApexUi::SegmentedRow("Start from", from == 0 ? current.c_str() : I18n::Tr("The game's own sky"), "##NewFrom", &from, kFrom, 2);
        const bool lost = from == 0 && IsFileStyle(cur.style) && !FileStyle(cur.style); // (Current sky has nothing to copy)
        if (lost) ApexUi::IconNote(IconId::TriangleAlert, "This style's file is missing", VioletTheme::kWarning);
        const ApexUi::ControlSizeScope footer(ApexUi::ControlSize::Compact);
        const float createW = ApexUi::ButtonWidth("Create", true);
        const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Cancel", false), createW);
        if (ApexUi::TextButton("Cancel") || close) ImGui::CloseCurrentPopup();
        ApexUi::ModalLastAction(createW, oneRow);
        const bool can = !file.empty() && !taken && !lost;
        ImGui::BeginDisabled(!can);
        if (ApexUi::IconTextButton("Create", IconId::Plus, nullptr, ApexUi::ButtonKind::Primary) || (enter && can)) {
            StyleFile data;
            if (from == 0 && Files::Snapshot(cur.style, data)) data.edits = cur.edits;
            else data = {}; // Game's sky
            data.name = file.substr(0, file.size() - 8);
            data.origin = "mine";
            std::string stored, why;
            if (Files::Store(file, data, stored, &why)) {
                LOG_INFO("[SkyLight] created the style Sky styles\\" + stored);
                StyleSetting::State s = cur;
                s.style = "file:" + stored;
                s.edits = data.edits;
                SetState(std::move(s));
                g_filesDirty = true;
                SetLine({});
                g_createdId = "file:" + stored, g_createdGroup = "sky.styles.new." + g_createdId; // (its own group: another one's toast is not joined)
                ApexUi::ReportChange(I18n::Trf("{} created", StyleName(g_createdId)).c_str(), g_createdGroup.c_str());
            } else {
                LOG_ERROR("[SkyLight] creating " + file + " failed: " + why);
                SetLine(I18n::Trf("Could not save {}", data.name), LineKind::Failure, LineFix::OpenFolder);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
    }
    ImGui::EndPopup();
}

// The Weather page's rows, one per weather (0..3), and their edit keys
constexpr const char* kWeatherName[4] = {"Clear sky", "Partly cloudy", "Overcast", "Stormy"};
std::string WeatherChanceKey(int w) { return std::string("weatherChance.") + kWeatherKey[w + 1]; }

// A style edit's row, translated ("Sunlight · Dawn", "Shaded side at night"), and the page that row is on (Weather's rows:
// Page::Weather); false: the key has no row
bool RowOfKey(const std::string& k, std::string& label, Page& page) {
    using P = Page;
    struct Row {
        const char* label;
        Page page;
    };
    static const std::map<std::string, Row> kRow = {
        {"sky.sunrise", {"Sunrise", P::Sun}},           {"sky.sunset", {"Sunset", P::Sun}},          {"sky.duskSpeed", {"Dusk speed", P::Sun}},
        {"sky.sunHeight", {"Sun height", P::Sun}},      {"sky.stars", {"Stars", P::Night}},          {"sky.sunSize", {"Sun size", P::Sun}},
        {"sky.sunGlow", {"Sun glow", P::Sun}},          {"sky.moonSize", {"Moon size", P::Night}},   {"sky.cloudCover", {"Cloud cover", P::SkyClouds}},
        {"sky.fogDistance", {"Fog distance", P::Fog}},  {"sky.fogThickness", {"Fog thickness", P::Fog}}, {"sky.wind", {"Wind", P::SkyClouds}},
        {"sky.cloudSoftness", {"Cloud softness", P::SkyClouds}}, {"sky.underwaterFog", {"Underwater fog", P::Fog}},
        {"sky.colorful", {"Colorful light", P::Overall}}, {"sky.contrast", {"Light contrast", P::Overall}}, {"sky.tint", {"Light tint", P::Overall}},
        {"sky.glow", {"Light glow", P::Overall}},       {"sky.greyTone", {"Washed out", P::Overall}}, {"sky.whatGlows", {"What glows", P::Overall}},
        {"sky.dayGlow", {"Glow in daytime", P::Overall}}, {"sky.waves", {"Waves", P::Water}},        {"sky.reflectionBlur", {"Reflection blur", P::Water}},
        {"sky.ripples", {"Ripples", P::Water}},         {"weatherEvery", {"Weather changes every", P::Weather}},
        {"fullMoon", {"Full moon nights", P::Night}},   {"sky.nightBrightness", {"Night brightness", P::Night}},
        {"lamps.useStyle", {"Use the style's lamps", P::Lamps}}, {"lamps.warmth", {"Lamp warmth", P::Lamps}},
        {"lamps.brightness", {"Lot lamp brightness", P::Lamps}}, {"lamps.glow", {"Street lamp glow", P::Lamps}},
        {"sky.brightness", {"Brightness", P::Overall}},  {"sky.sunColor", {"Sun color", P::Sun}},    {"sky.shadeColor", {"Shaded side color", P::Sun}},
        {"sky.sunsetSky", {"Sunset sky", P::SkyClouds}},      {"sky.skyColor", {"Sky color", P::SkyClouds}}, {"sky.horizonColor", {"Horizon color", P::SkyClouds}},
        {"sky.cloudColor", {"Cloud color", P::SkyClouds}}, {"sky.waterColor", {"Water color", P::Water}}, {"sky.waterGlint", {"Water glint", P::Water}},
        {"sky.sunColorTarget", {"Sun color", P::Sun}}, {"sky.shadeColorTarget", {"Shaded side color", P::Sun}}, {"sky.sunsetSkyTarget", {"Sunset sky", P::SkyClouds}},
        {"sky.skyColorTarget", {"Sky color", P::SkyClouds}}, {"sky.horizonColorTarget", {"Horizon color", P::SkyClouds}},
        {"sky.cloudColorTarget", {"Cloud color", P::SkyClouds}}, {"sky.waterColorTarget", {"Water color", P::Water}},
        {"sky.waterGlintTarget", {"Water glint", P::Water}}};
    // the per-part grade by the row that shows it: Night's on the Night page, the rest by its main row (Sunlight, Shade on
    // Sun); Warmth at Dawn or Dusk is "Dawn and dusk warmth", by Day "Warmth" (no row sets it now: an older menu's value,
    // counted on the Dawn and dusk card so Put back Sun shows and clears it); night haze for one weather is Fog
    // Advanced's (only that row sets it)
    static const char* const kSlider[kDaySliderCount] = {"Sunlight", "Dawn and dusk warmth", "Shaded side", "Sky brightness", "Haze"};
    static const char* const kNightSlider[kDaySliderCount] = {"Sunlight", "Night warmth", "Shaded side at night", "Night sky brightness", "Night haze"};
    static constexpr Page kSliderPage[kDaySliderCount] = {P::Sun, P::Sun, P::Sun, P::SkyClouds, P::Fog};
    if (k.rfind("day.", 0) == 0) {
        // "day.<slider>.<part>.<weather>": read slider and part off the key (no strings built per key)
        const std::string_view v(k);
        const size_t a = v.find('.', 4), b = a == v.npos ? v.npos : v.find('.', a + 1);
        if (b == v.npos) return false;
        const std::string_view slider = v.substr(4, a - 4), partKey = v.substr(a + 1, b - a - 1);
        for (int sl = 0; sl < kDaySliderCount; sl++)
            for (int part = 0; part < kPartCount; part++)
                if (slider == kDaySliderKey[sl] && partKey == kPartKey[part]) {
                    const bool oneWeather = k.size() < 4 || k.compare(k.size() - 4, 4, ".all") != 0;
                    if (part == kNight) label = I18n::Tr(kNightSlider[sl]), page = sl == kHaze && oneWeather ? P::Fog : P::Night;
                    else label = I18n::Tr(sl == kWarmth && part == kDay ? "Warmth" : kSlider[sl]), page = kSliderPage[sl];
                    return true;
                }
        return false;
    }
    if (k.rfind("weatherChance.", 0) == 0) {
        for (int w = 0; w < 4; w++)
            if (k == WeatherChanceKey(w)) label = I18n::Tr(kWeatherName[w]), page = P::Weather;
        return !label.empty();
    } else if (k.rfind("pictures.", 0) == 0) label = I18n::Tr("The style's sun pictures"), page = P::Sun;
    else if (const auto r = kRow.find(k); r != kRow.end()) label = I18n::Tr(r->second.label), page = r->second.page;
    else return false;
    return true;
}
// Every colour through the day is the studio's (Page::Hours); the pages change the whole day only
Page PageOfCurve(int) { return Page::Hours; }
// A row on `on` belongs to `page` (Page::Count: every page)
bool OnPage(Page on, Page page) { return page == Page::Count || on == page; }

// What the unsaved changes touch, as row names ("Sunlight", "Shaded side at night") and the page each is on: the keys in
// order, then the Hour & weather studio, then Each lamp; one entry per name and page
struct Change {
    std::string label;
    Page page;
};
std::vector<Change> AllChanges(const Edits& e, const Edits& saved) {
    std::vector<Change> out;
    const auto has = [&](const std::string& l, Page on) { return std::any_of(out.begin(), out.end(), [&](const Change& c) { return c.page == on && c.label == l; }); };
    const auto add = [&](std::string l, Page on) {
        if (!has(l, on)) out.push_back({std::move(l), on});
    };
    std::set<std::string> keys;
    for (const auto& [k, v] : e.values) keys.insert(k);
    for (const auto& [k, v] : saved.values) keys.insert(k);
    for (const std::string& k : keys) {
        const auto a = e.values.find(k), b = saved.values.find(k);
        if (a != e.values.end() && b != saved.values.end() && a->second == b->second) continue;
        std::string label;
        Page on;
        if (RowOfKey(k, label, on)) add(std::move(label), on);
    }
    if (e.curves != saved.curves) {
        const std::string hours = I18n::Tr("Changes by hour");
        const auto curves = [&](const std::vector<CurveEdit>& from, const std::vector<CurveEdit>& other) {
            for (const CurveEdit& c : from) // (a page already named needs no search)
                if (!has(hours, PageOfCurve(c.curve)) && std::find(other.begin(), other.end(), c) == other.end()) add(hours, PageOfCurve(c.curve));
        };
        curves(e.curves, saved.curves);
        curves(saved.curves, e.curves);
    }
    if (e.lamps != saved.lamps) add(I18n::Tr("Each lamp"), Page::Lamps);
    return out;
}
// The names of the changes on `page` (Page::Count: every page), at most `max`
std::vector<std::string> LinesOn(const std::vector<Change>& all, size_t max, Page page) {
    std::vector<std::string> out;
    for (const Change& c : all)
        if (out.size() < max && OnPage(c.page, page) && std::find(out.begin(), out.end(), c.label) == out.end()) out.push_back(c.label);
    return out;
}
std::vector<std::string> ChangeLines(const Edits& e, const Edits& saved, size_t max, Page page = Page::Count) {
    return LinesOn(AllChanges(e, saved), max, page);
}
// The style's changes, read once a frame (and again after a change within it): the hub, the cards' statuses and the page
// headers filter this one list
const std::vector<Change>& FrameChanges() {
    static int frame = -1;
    static unsigned rev = 0;
    static std::vector<Change> list;
    const unsigned now = g_self->Style()->Rev();
    if (frame != ImGui::GetFrameCount() || rev != now) {
        frame = ImGui::GetFrameCount(), rev = now;
        const StyleSetting::State cur = g_self->Style()->Get();
        list = AllChanges(cur.edits, SavedEdits(cur.style));
    }
    return list;
}

// The page a link or row of a page asked for (TakePageRequest)
int g_pageRequest = -1;

// Before another style replaces changes that are only in Apex: what would be lost, Discard them / Cancel / Save (Save a
// copy unless SavesInPlace). Every switch reports "Style changed" with Undo.
void AskSaveModal(const StyleSetting::State& cur) {
    static std::string next;
    static std::vector<std::string> lines;
    static std::string after;
    if (!g_askNext.empty()) {
        next = std::move(g_askNext);
        g_askNext.clear();
        after = std::move(g_askLine);
        g_askLine.clear();
        lines = ChangeLines(cur.edits, SavedEdits(cur.style), 8);
        g_save = {}; // (the dialog shows its own Save's error only)
        ImGui::OpenPopup("##AskSaveStyle");
    }
    const auto cancelled = [] { // (the style asked for was imported all the same: say so)
        if (!after.empty()) SetLine(std::exchange(after, {}), LineKind::Info, LineFix::None, true);
    };
    if (!ApexUi::BeginModal("##AskSaveStyle", ApexUi::kModalNarrow)) return cancelled(); // (Esc closes it too)
    bool go = false, closed = false;
    {
        ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const bool inPlace = SavesInPlace(cur.style); // (else a copy of the player's own keeps them)
        const std::string title = inPlace ? I18n::Trf("Save your changes to {}?", ShownStyle(cur.style)) : std::string(I18n::Tr("Keep your changes as a style?"));
        const std::string sub = inPlace ? std::string(I18n::Tr("These changes are only in Apex until you save them to the style"))
                                        : I18n::Trf("{} stays as it is; a copy goes to My styles", ShownStyle(cur.style));
        const bool close = ApexUi::ModalHeader(IconId::Save, title.c_str(), sub.c_str());
        for (const std::string& l : lines) ApexUi::BulletLine(l.c_str(), false);
        if (g_save.failed) {
            ApexUi::Gap(ApexUi::kSpace3);
            ApexUi::IconNote(IconId::TriangleAlert, g_save.text.c_str(), VioletTheme::kError);
        }
        ApexUi::CardDivider();
        const int answer = ApexUi::SaveChangesFooter(inPlace ? "Save" : "Save as my style");
        go = answer == 1 || (answer == 3 && SaveStyle(cur));
        closed = go || answer == 2 || close;
        if (closed) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (go) {
        PickStyle(g_self->Style()->Get(), next); // (after a Save, from the saved state)
        ApexUi::ReportChange(after.empty() ? "Style changed" : after.c_str()); // ("<name> imported")
        after.clear();
    }
    if (closed) cancelled();
}

// The built-in styles' lines in the list (kLooks order)
constexpr const char* kBuiltinLine[] = {"The game's own sky", "Soft, warm and dreamy", "Deep nights, film colors"};
static_assert(std::size(kBuiltinLine) == kLookCount, "one line per built-in style");

// The Sky styles folder read again: its styles, and the lighting mods put in it not imported yet
void ListFiles() {
    g_files = Files::List(), g_filesDirty = false;
    g_packages = Files::Packages();
    std::erase_if(g_packages, [](const std::string& pkg) { // (imported already: its style is in From mods)
        return std::any_of(g_files.begin(), g_files.end(), [&](const Files::Item& f) { return f.fromMods && _stricmp(f.sourceFile.c_str(), pkg.c_str()) == 0; });
    });
}

// What the Style card knows about the chosen style
struct StyleFacts {
    bool file = false, missing = false, known = false, edited = false;
    bool firstRun = false;              // the game's sky, unchanged, and no style of the player's yet
    std::shared_ptr<const StyleFile> f; // a file style's contents (null: a built-in, missing or broken)
    std::string leftOut;                // an imported mod's left-out parts, translated
    size_t leftOutCount = 0;
};
StyleFacts Facts(const StyleSetting::State& cur) {
    StyleFacts x;
    x.file = IsFileStyle(cur.style);
    if (x.file) x.f = FileStyle(cur.style);
    x.missing = x.file && !x.f;
    x.known = FindBuiltin(cur.style) != nullptr || x.f;
    x.edited = Edited(cur);
    x.firstRun = cur.style == kGameStyle && !x.edited &&
                 std::none_of(g_files.begin(), g_files.end(), [&](const Files::Item& f) { return std::find(cur.deleting.begin(), cur.deleting.end(), f.id) == cur.deleting.end(); });
    if (x.f && x.f->origin == "package") x.leftOut = LeftOutList(x.f->leftOut, x.leftOutCount);
    return x;
}

// The Style card header's line, translated: where the style comes from, then its first live fact
std::string StyleStatus(const StyleSetting::State& cur, const StyleFacts& x) {
    if (x.missing) return std::string(I18n::Tr("My style")) + " \xC2\xB7 " + I18n::Tr("file missing");
    if (!x.known) return I18n::Tr("Not available");
    const Look* b = FindBuiltin(cur.style);
    const char* source = b ? "Built-in" : x.f->origin == "package" ? "From a mod" : "My style";
    std::string fact;
    if (x.edited) {
        const size_t n = LinesOn(FrameChanges(), 999, Page::Count).size(); // (the rows changed)
        fact = n == 0 ? std::string(I18n::Tr("Changed")) : n == 1 ? std::string(I18n::Tr("1 change by you")) : I18n::Trf("{} changes by you", n);
    } else if (x.leftOutCount) fact = x.leftOutCount == 1 ? std::string(I18n::Tr("1 part left out")) : I18n::Trf("{} parts left out", x.leftOutCount);
    else if (cur.style == kGameStyle) fact = I18n::Tr("the game's own sky and light");
    else if (b) fact = I18n::Tr(kBuiltinLine[b - kLooks]);
    else fact = I18n::Tr("in the Sky styles folder");
    return I18n::Tr(source) + (" \xC2\xB7 " + fact);
}

// Put back (the style as saved), or back to the game's light for a style that is not there
void PutBackStyle(const StyleSetting::State& cur, const StyleFacts& x) {
    StyleSetting::State s = cur;
    const bool gone = x.missing || !x.known;
    if (gone || !x.edited) s.style = kGameStyle;
    s.edits = SavedEdits(s.style);
    SetState(std::move(s));
    if (x.edited && !gone) ApexUi::ReportChange("Style put back as saved", "SkyPutBack");
    else ApexUi::ReportChange("Style changed");
}

// "Style": the shared picker (the Shaders Look row) with the search field, Built in, My styles (Rename, Export... and Delete
// in a style's ellipsis menu), From mods and the lighting mods found in Sky styles; New style, Import and the Sky styles
// folder end the list; the card's ⋯ beside it. Its description says the style's state (off: how to act on the changes),
// the muted line under it where the style comes from; changed here: the changed dot, and Reset on hover puts the style
// back as saved.
void StyleRow(const StyleSetting::State& cur, const StyleFacts& x, bool off) {
    const float u = ApexUi::Unit();
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    // (the shared control column: beside the label, or the whole row under it when the window is narrow)
    const float column = ApexUi::ControlColumnWidth();
    const float comboW = column > 0.0f ? column : ImGui::GetContentRegionAvail().x;
    const float moreW = ImGui::GetFrameHeight(), pickW = comboW - moreW - ApexUi::kSpace2 * u;
    const bool gone = x.missing || !x.known;
    ApexUi::SetNextRowDefault(x.edited || gone);
    const std::string leftOut = x.leftOut.empty() ? std::string() : I18n::Trf("Left out of this mod: {}", x.leftOut);
    const char* desc = x.missing   ? "Its file is no longer in the Sky styles folder, so the game's sky is shown"
                       : !x.known  ? "This style is not available, so the game's sky is shown"
                       : x.edited && off ? "Turn Atmosphere on to save or put back your changes"
                       : x.edited  ? "Your changes, on top of the style"
                       : !leftOut.empty() ? leftOut.c_str()
                       : x.firstRun ? "Pick a ready-made look, or import a lighting mod"
                                   : "Pick one, or import a lighting mod";
    if (gone) ApexUi::SetNextRowWarning();
    // lamps changed since the world loaded and not being placed again live: those there keep theirs until it loads again
    if (LampsWaitReload()) ApexUi::SetNextRowBadge("Reload save", "This change shows after you load a save again");
    if (!ApexUi::BeginControlRow("Style", desc, comboW)) return;
    if (ApexUi::ControlRowReset()) PutBackStyle(cur, x);
    static bool wasOpen = false;
    static char query[96] = {};
    const bool open = ApexUi::BeginPickerField("##StylePick", ShownStyle(cur.style), pickW, gone ? IconId::TriangleAlert : IconId::None);
    if (open) {
        if (!wasOpen) ListFiles(), ModsScan::Start(60000); // (on open: the folder may have changed)
        if (!wasOpen) query[0] = 0, g_renaming.clear(), g_renameRefused.clear();
        bool entered = false; // Enter in the search: its first result
        ApexUi::SearchField("##StyleSearch", "Search styles", query, sizeof(query), &entered);
        int shown = 0, groups = 0;
        const auto group = [&](const char* label, bool& header) {
            if (header || query[0]) return;
            header = true;
            ApexUi::PickerGroup(label, groups);
        };
        const auto pick = [&](const std::string& id) {
            ImGui::CloseCurrentPopup();
            if (id == cur.style) return;
            if (x.edited) g_askNext = id; // the changes would be dropped: asked first (AskSaveModal)
            else PickStyle(cur, id), ApexUi::ReportChange("Style changed");
        };
        bool builtinHeader = false;
        ApexUi::BeginPickerRows();
        for (int i = 0; i < kLookCount; i++) {
            const std::string id = std::string("builtin:") + kLooks[i].id, name = ShownStyle(id);
            if (query[0] && !ApexUi::MatchesQuery(query, name.c_str())) continue;
            group("Built in", builtinHeader);
            ++shown;
            const bool selected = id == cur.style;
            if (ApexUi::PickerRow(kLooks[i].id, name, I18n::Tr(kBuiltinLine[i]), selected) == 0 || std::exchange(entered, false)) pick(id);
            if (selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
        }
        static const char* const kMenu[] = {"Duplicate", "Rename", "Export\xE2\x80\xA6", "Delete"};
        static const IconId kMenuIcons[] = {IconId::Copy, IconId::Pencil, IconId::Share2, IconId::Trash2};
        const bool menuOn[] = {true, true, !Files::ExportBusy(), true};
        for (const bool mods : {false, true}) { // My styles, then From mods
            bool header = false;
            for (const Files::Item& item : g_files) {
                if (item.fromMods != mods || std::find(cur.deleting.begin(), cur.deleting.end(), item.id) != cur.deleting.end()) continue;
                if (query[0] && !ApexUi::MatchesQuery(query, item.name.c_str())) continue;
                group(mods ? "From mods" : "My styles", header);
                ++shown;
                if (g_renaming == item.id) {
                    RenameRow(item);
                    continue;
                }
                const bool selected = item.id == cur.style;
                ApexUi::PushWhyGreyed(ExportWhy());
                const int did = ApexUi::PickerRow(item.id.c_str(), item.name, mods ? item.sourceFile : std::string(), selected, kMenu, kMenuIcons, 4, menuOn);
                ApexUi::PopWhyGreyed();
                if (selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
                switch (std::exchange(entered, false) ? 0 : did) {
                case 0: pick(item.id); break;
                case 1: DuplicateStyle(item.id); break;
                case 2:
                    std::snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", item.name.c_str());
                    g_renaming = item.id;
                    g_renameFocus = true;
                    g_renameRefused.clear();
                    break;
                case 3: ExportStyle(item.id, nullptr); break;
                case 4: DeleteStyle(cur, item.id, item.name); break;
                default: break;
                }
            }
        }
        bool packHeader = false; // a lighting mod put in the Sky styles folder: one click imports and chooses it
        for (const std::string& pkg : g_packages) {
            const std::string name = pkg.substr(0, pkg.size() - 8);
            if (query[0] && !ApexUi::MatchesQuery(query, name.c_str())) continue;
            group("Found in Sky styles", packHeader);
            ++shown;
            ApexUi::BeginGreyed(g_importBusy.load(), ImportWhy()); // (one import at a time, as the Import button)
            bool lead = false; // (the import icon is the row's action too)
            if (ApexUi::PickerRow(("pkg:" + pkg).c_str(), name, I18n::Tr("A lighting mod: click to turn it into a style"), false, nullptr, nullptr, 0, nullptr,
                                  IconId::Import, 0, &lead) == 0 ||
                lead) {
                StartImport(Files::Folder() + ApexUtil::ToWide(pkg));
                ImGui::CloseCurrentPopup();
            }
            ApexUi::EndGreyed();
        }
        if (!shown) ApexUi::PickerEmpty("No style matches");
        const float right = ApexUi::EndPickerRows(), between = ApexUi::Px(ApexUi::kSpace2);
        if (ApexUi::IconTextButton("New style", IconId::Plus, "A style of your own: from the sky you see or from the game's")) {
            g_wantNew = true;
            ImGui::CloseCurrentPopup();
        }
        ApexUi::SameLineIfFits(ApexUi::ButtonWidth("Import", true), between, right);
        ApexUi::BeginGreyed(g_importBusy.load(), ImportWhy());
        if (ApexUi::IconTextButton("Import", IconId::Import, "Copy a lighting mod or a style file into Sky styles and choose it")) {
            StartImport();
            ImGui::CloseCurrentPopup();
        }
        ApexUi::EndGreyed();
        ApexUi::SameLineIfFits(ImGui::GetFrameHeight(), between, right);
        if (ApexUi::IconButton("##StylesFolder", IconId::FolderOpen, "Open the Sky styles folder: a lighting mod or style file put there shows in this list", false, ImGui::GetFrameHeight() / u)) {
            Files::ShowFolder();
            ImGui::CloseCurrentPopup();
        }
        ApexUi::EndPicker();
    }
    wasOpen = open;
    ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
    const bool more = ApexUi::IconButton("##StyleMore", IconId::Ellipsis, "More options", false, moreW / u);
    SkyLight::DrawStyleActions(more);
    ApexUi::EndControlRow();
    if (!x.missing && x.known) ApexUi::MutedText(StyleStatus(cur, x).c_str());
}

ImU32 BandColour(const float* v); // below, with the studio's colours

// A style's day as two rings of its own colours, the sky's outside and the horizon's inside (Clear weather)
constexpr int kDialSteps = 48;
struct StyleDial {
    ImU32 sky[kDialSteps] = {}, horizon[kDialSteps] = {};
    int frame = -1000;
    uint64_t file = 0;  // a style file: its stamp when drawn
    uintptr_t world = 0; // the world it was drawn in (the curves the style leaves to the game)
};
const StyleDial& DialOf(const std::string& style, const Edits* edits) {
    static std::map<std::string, StyleDial> s_dials;
    static const int kSky = CurveSlot("SkyLight"), kHorizon = CurveSlot("HorizonLight");
    StyleDial& d = s_dials[style + (edits ? "*" : "")];
    const int frame = ImGui::GetFrameCount();
    // the chosen style follows its sliders; the others only change with their file or the world
    const bool other = style == SkyLight::kPreviewStyle && d.file != Files::Stamp(FileOfStyle(style)); // (another file under review)
    if (!other && frame - d.frame < (edits ? 1 : 90)) return d;
    if (!edits) { // one a frame: reading a style's file takes a while, and there may be many
        static int s_last = -1;
        uintptr_t world = 0, sky = 0;
        ResolveWorld(world, sky);
        const uint64_t file = IsFileStyle(style) ? Files::Stamp(FileOfStyle(style)) : 0;
        const bool drawn = d.frame >= 0;
        if (drawn && d.world == world && d.file == file && IsFileStyle(style)) return d.frame = frame, d;
        if (s_last == frame) return d;
        s_last = frame, d.world = world, d.file = file;
    }
    d.frame = frame;
    const Edits saved = edits ? Edits{} : SavedEdits(style);
    const auto ring = [&](int slot, ImU32* out) {
        const std::vector<Key> keys = HourBase(edits ? *edits : saved, style, 0, slot);
        float top = 0.05f;
        for (const Key& k : keys) top = std::max({top, k.rgba[0], k.rgba[1], k.rgba[2]});
        for (int i = 0; i < kDialSteps; i++) {
            float v[4] = {};
            if (keys.size() >= 2) {
                EvalKeys(keys.data(), keys.data() + keys.size(), 24.0f * i / kDialSteps, v);
                for (int c = 0; c < 3; c++) v[c] /= top; // (the day's brightest hour at full light, so a dark curve still shows its hues)
                out[i] = BandColour(v) | IM_COL32_A_MASK; // (kept for many frames: opaque, DayRing applies the menu's alpha)
            } else out[i] = ImGui::ColorConvertFloat4ToU32(VioletTheme::Col(VioletTheme::kSelectedBg)); // (the game's sky, no world loaded)
        }
    };
    ring(kSky, d.sky), ring(kHorizon, d.horizon);
    return d;
}
void DrawDial(ImVec2 centre, float radius, const StyleDial& d) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float outer = radius * 0.3f, inner = radius * 0.16f, gap = std::max(1.5f, radius * 0.05f);
    ApexUi::DayRing(dl, centre, radius, outer, d.sky, kDialSteps);
    ApexUi::DayRing(dl, centre, radius - outer - gap, inner, d.horizon, kDialSteps);
}

std::string g_tileStyle, g_tileName; // the style whose tile menu is open
void StyleTileMenu(const StyleSetting::State& cur) {
    if (!ApexUi::BeginActionMenu("StyleTile", g_tileName.c_str())) return;
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const bool file = IsFileStyle(g_tileStyle);
        const auto done = [] { ImGui::CloseCurrentPopup(); };
        if (ApexUi::ActionMenuItem("Duplicate", IconId::Copy)) DuplicateStyle(g_tileStyle), done();
        if (ApexUi::ActionMenuItem("Rename", IconId::Pencil, file)) {
            std::snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", g_tileName.c_str());
            g_renaming = g_tileStyle, g_renameFocus = true, g_renameRefused.clear();
            done();
        }
        ApexUi::PushWhyGreyed(ExportWhy());
        if (ApexUi::ActionMenuItem("Export\xE2\x80\xA6", IconId::Share2, !Files::ExportBusy())) ExportStyle(g_tileStyle, nullptr), done();
        ApexUi::PopWhyGreyed();
        ApexUi::MenuSeparator();
        if (ApexUi::ActionMenuItem("Delete", IconId::Trash2, file)) DeleteStyle(cur, g_tileStyle, g_tileName), done();
    }
    ApexUi::EndActionMenu();
}

// The style in use: its dial with the hour it is in the game, its name, where it comes from, and its menu
void StyleHero(const StyleSetting::State& cur, const StyleFacts& x, bool live) {
    const float u = ApexUi::Unit(), w = ImGui::GetContentRegionAvail().x, pad = ApexUi::Px(ApexUi::kSpace4), more = ApexUi::Px(VioletTheme::kControlCompact);
    const bool narrow = w < 360.0f * u; // (a smaller dial and name, so both stay whole)
    const float r = ApexUi::Px(narrow ? 40.0f : 50.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float left = p.x + pad + 2.0f * r + ApexUi::Px(narrow ? ApexUi::kSpace4 : ApexUi::kSpace5), right = p.x + w - pad;
    const float room = std::max(1.0f, right - more - ApexUi::Px(ApexUi::kSpace2) - left);
    // the words: the name, where the style comes from, what to know about it
    const bool gone = x.missing || !x.known;
    const std::string leftOut = x.leftOut.empty() ? std::string() : I18n::Trf("Left out of this mod: {}", x.leftOut);
    const char* help = x.missing          ? I18n::Tr("Its file is no longer in the Sky styles folder, so the game's sky is shown")
                       : !x.known         ? I18n::Tr("This style is not available, so the game's sky is shown")
                       : x.edited && !live ? I18n::Tr("Turn Atmosphere on to save or put back your changes")
                       : !leftOut.empty() ? leftOut.c_str()
                                          : nullptr;
    const std::string name = ShownStyle(cur.style);
    std::string status = StyleStatus(cur, x);
    // a long name: smaller, down to a card title's size, then cut before its number, which tells the copies of a style apart
    float nameSize = VioletTheme::BaseFontSize() * (narrow ? ApexUi::kPageTitleScale : ApexUi::kDisplayScale);
    ImGui::PushFont(VioletTheme::BoldFont(), nameSize);
    if (const float whole = ImGui::CalcTextSize(name.c_str()).x; whole > room) nameSize = std::max(VioletTheme::BaseFontSize() * ApexUi::kCardTitleScale, nameSize * room / whole * 0.98f);
    ImGui::PopFont();
    ImGui::PushFont(VioletTheme::BoldFont(), nameSize);
    const float nameH = ImGui::GetTextLineHeight();
    const std::string fitted = ApexUi::FitNameEnd(name, room);
    const bool cut = fitted != name;
    ImGui::PopFont();
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    const auto linesH = [&](const std::string& text) { return ImGui::CalcTextSize(text.c_str(), nullptr, false, room).y; };
    if (const size_t dot = status.find(" \xC2\xB7 "); dot != std::string::npos && ImGui::CalcTextSize(status.c_str()).x > room) { // (two lines: where it comes from, then its fact)
        const std::string two = status.substr(0, dot) + "\n" + status.substr(dot + 4);
        if (linesH(two) <= linesH(status)) status = two;
    }
    const float statusH = linesH(status), statusWrap = ApexUi::EvenWrap(status.c_str(), room);
    const float helpH = help ? ApexUi::Px(ApexUi::kSpace1) + ImGui::CalcTextSize(help, nullptr, false, room).y : 0.0f, helpWrap = help ? ApexUi::EvenWrap(help, room) : room;
    ImGui::PopFont();
    const float line = ApexUi::Px(ApexUi::kSpace1), buttonGap = ApexUi::Px(ApexUi::kSpace3);
    const float textH = nameH + line + statusH + helpH + (gone ? buttonGap + ApexUi::Px(VioletTheme::kControlCompact) : 0.0f);
    const float h = std::max(2.0f * r, std::ceil(textH)) + 2.0f * pad; // (long words on a narrow window make it taller)
    const ImVec2 q(p.x + w, p.y + h), c(p.x + pad + r, p.y + h * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, q, ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBg)), VioletTheme::kRadiusCard * u);
    dl->AddRect(p, q, ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBorder)), VioletTheme::kRadiusCard * u);
    // the dial opens the studio
    ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
    if (ImGui::InvisibleButton("##Dial", ImVec2(2.0f * r, 2.0f * r), ImGuiButtonFlags_EnableNav)) SkyLight::OpenStudio(Page::Hub, 7);
    const bool over = ImGui::IsItemHovered();
    if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    ApexUi::Tooltip("The sky's colors around the clock, noon at the top; click to change them by the hour");
    DrawDial(c, r + 1.5f * u * ApexUi::Fade(ImGui::GetItemID(), over, VioletTheme::kMotionFast), DialOf(cur.style, &cur.edits));
    uintptr_t t = 0, sky = 0;
    float now = -1.0f;
    ResolveWorld(t, sky);
    if (t && ReadF(t, now) && now >= 0.0f && now <= 24.0f) { // the hour in the game: a hand on the rings and its time inside
        const float a = now / 24.0f * 2.0f * IM_PI + 0.5f * IM_PI, cs = std::cos(a), sn = std::sin(a);
        const ImVec2 from(c.x + cs * r * 0.46f, c.y + sn * r * 0.46f), to(c.x + cs * (r + 3.0f * u), c.y + sn * (r + 3.0f * u));
        dl->AddLine(from, to, ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBg)), 6.0f * u);
        dl->AddLine(from, to, ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kText)), 2.0f * u);
        const std::string clock = ClockText(now);
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * (narrow ? ApexUi::kSmallScale : 1.0f));
        dl->AddText(ImVec2(std::round(c.x - ImGui::CalcTextSize(clock.c_str()).x * 0.5f), ApexUi::LabelTextY(clock, c.y)), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kText)), clock.c_str());
        ImGui::PopFont();
    } else {
        const float is = ApexUi::kIconMedium * u;
        ApexUi::DrawIcon(dl, IconId::CloudSun, ImVec2(c.x - is * 0.5f, c.y - is * 0.5f), is, ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kTextMuted)));
    }
    float y = p.y + std::round((h - textH) * 0.5f);
    ImGui::PushFont(VioletTheme::BoldFont(), nameSize);
    dl->AddText(ImVec2(left, y), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kText)), fitted.c_str());
    ImGui::PopFont();
    if (cut && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(left, y), ImVec2(left + room, y + nameH))) ApexUi::ShowFullText(name);
    y += nameH + line;
    const ImU32 ink = ImGui::GetColorU32(VioletTheme::Col(gone ? VioletTheme::kWarning : VioletTheme::kTextMuted));
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left, y), ink, status.c_str(), nullptr, statusWrap);
    if (help) dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left, y + statusH + ApexUi::Px(ApexUi::kSpace1)), ink, help, nullptr, helpWrap);
    ImGui::PopFont();
    if (gone) {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        ImGui::SetCursorScreenPos(ImVec2(left, y + statusH + helpH + buttonGap));
        if (ApexUi::IconTextButton("Use the game's sky", IconId::Undo2)) PutBackStyle(cur, x);
    }
    ImGui::SetCursorScreenPos(ImVec2(right - more, std::round(c.y - more * 0.5f)));
    const bool menu = ApexUi::IconButton("##StyleMore", IconId::Ellipsis, "More options", false, VioletTheme::kControlCompact);
    SkyLight::DrawStyleActions(menu);
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
}

// The player's style, in a line: the built-in it started as, else that it is theirs
std::string BasedOn(const Files::Item& item) {
    return item.copiedFrom.empty() ? std::string(I18n::Tr("My style")) : I18n::Trf("Based on {}", ShownStyle("builtin:" + item.copiedFrom));
}

// Every style as a tile with its own dial: built in, the player's, from mods, and the ways to add one. A click uses it.
void StyleGallery(const StyleSetting::State& cur, const StyleFacts& x) {
    const float u = ApexUi::Unit(), gap = ApexUi::Px(ApexUi::kSpace3);
    static float s_looked = -1000.0f; // the folder is read again when it changed, looked at every few seconds
    static uint64_t s_folder = 1;
    if (const float at = static_cast<float>(ImGui::GetTime()); at - s_looked > 5.0f || at < s_looked) {
        s_looked = at;
        if (const uint64_t now = Files::Stamp({}); now != s_folder) ListFiles(), s_folder = now;
    }
    static char query[96] = {};
    if (kLookCount + static_cast<int>(g_files.size()) > 9) {
        ApexUi::SearchField("##StyleSearch", "Search styles", query, sizeof(query));
        ApexUi::CardGap();
    } else query[0] = 0;
    // a row's tiles have room for the names Save and New style give ("Ethereal Glow 2"), whose end tells them apart, between
    // the tile's dial and its check: asked in units, with a little more for a text size rounded up, so that a row or a list
    // does not depend on the menu's scale
    float names = ImGui::CalcTextSize((I18n::Tr("My style") + std::string(" 2")).c_str()).x;
    for (const Look& l : kLooks) names = std::max(names, ImGui::CalcTextSize((ShownStyle(std::string("builtin:") + l.id) + " 2").c_str()).x);
    constexpr float kAround = 2.0f * ApexUi::kSpace4 + ApexUi::kRowIconBox + ApexUi::kSpace3 + ApexUi::kSpace1 + VioletTheme::kControlCompact;
    const float startX = ImGui::GetCursorPosX(), full = ImGui::GetContentRegionAvail().x;
    float width = 0.0f;
    int columns = ApexUi::TileColumns(kAround + std::max(names / ImGui::GetFontSize() * VioletTheme::BaseFontSize() * 1.04f, (names + 2.0f) / u), 3, &width); // (2: the tile's own rounding)
    if (columns == 2) columns = 1, width = full; // (three built in: a row or a list, never one left over)
    int column = 0, shown = 0;
    bool tiles = false; // some drawn already
    const bool asked = !g_tileFocus.empty(); // (one asked for by a field closing below waits for the next frame, when its tile is back)
    const auto place = [&] {
        if (column) ImGui::SameLine(0.0f, 0.0f), ImGui::SetCursorPosX(startX + std::round(column * (full - width) / (columns - 1))); // (the pixels left over go to the gaps)
        else if (shown) ImGui::Dummy(ImVec2(0.0f, std::max(0.0f, gap - 2.0f * ImGui::GetStyle().ItemSpacing.y)));
        column = (column + 1) % columns, ++shown, tiles = true;
    };
    const auto tile = [&](const std::string& id, const std::string& name, const std::string& line) {
        place();
        ApexUi::ChoiceTileOptions o;
        o.name = name.c_str(), o.line = line.c_str(), o.artUnits = 44.0f, o.heightUnits = ApexUi::kTileTallH, o.wrap = true;
        o.selected = id == cur.style, o.more = id != kGameStyle;
        if (g_tileFocus == id) ImGui::SetKeyboardFocusHere(), g_tileFocus.clear();
        const ApexUi::ChoiceTileResult r = ApexUi::ChoiceTile(id.c_str(), o, width);
        if (ImGui::IsRectVisible(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())) DrawDial(r.art, 22.0f * u, DialOf(id, nullptr));
        if (r.more) g_tileStyle = id, g_tileName = name, ApexUi::OpenActionMenu("StyleTile"); // (here: it hangs from this tile's own button)
        if (!r.clicked || id == cur.style) return;
        if (x.edited) g_askNext = id; // the changes would be dropped: asked first (AskSaveModal)
        else PickStyle(cur, id), ApexUi::ReportChange("Style changed");
    };
    const auto matches = [&](const std::string& name) { return !query[0] || ApexUi::MatchesQuery(query, name.c_str()); };
    int all = 0;
    const auto heading = [&](IconId icon, const char* text) {
        if (std::exchange(column, 0), shown != 0) return;
        if (tiles) ApexUi::CardGap();
        ApexUi::GalleryHeading(icon, text);
    };
    for (int i = 0; i < kLookCount; i++) {
        const std::string id = std::string("builtin:") + kLooks[i].id, name = ShownStyle(id);
        if (!matches(name)) continue;
        if (!shown) heading(IconId::Star, "Built in");
        tile(id, name, I18n::Tr(kBuiltinLine[i]));
    }
    all += std::exchange(shown, 0);
    for (const bool mods : {false, true}) {
        for (const Files::Item& item : g_files) {
            if (item.fromMods != mods || std::find(cur.deleting.begin(), cur.deleting.end(), item.id) != cur.deleting.end() || !matches(item.name)) continue;
            if (!shown) heading(mods ? IconId::Puzzle : IconId::Bookmark, mods ? "From mods" : "My styles");
            if (g_renaming == item.id) {
                if (column) column = 0;
                const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
                RenameRow(item);
                ++shown;
                continue;
            }
            tile(item.id, item.name, mods ? item.sourceFile : BasedOn(item));
        }
        all += std::exchange(shown, 0);
    }
    if (asked && !g_filesDirty) g_tileFocus.clear(); // (not in the gallery)
    if (query[0] && !all) ApexUi::PickerEmpty("No style matches");
    // the ways to add one: lighting mods waiting in the folder first
    heading(IconId::Library, "Add a style");
    columns = ApexUi::TileColumns(230.0f, 2, &width);
    const auto option = [](IconId icon, const char* name, const char* line) {
        ApexUi::ChoiceTileOptions o;
        o.icon = icon, o.name = name, o.line = line, o.dashed = true;
        return o;
    };
    const auto add = [&](const char* id, const ApexUi::ChoiceTileOptions& o) { return place(), ApexUi::ChoiceTile(id, o, width).clicked; };
    const ApexUi::ChoiceTileOptions import = option(IconId::Import, I18n::Tr("Import"), I18n::Tr("A lighting mod or style file"));
    const ApexUi::ChoiceTileOptions create = option(IconId::Plus, I18n::Tr("New style"), I18n::Tr("From this sky or the game's"));
    if (columns == 2 && !(ApexUi::ChoiceTileFits(import, width) && ApexUi::ChoiceTileFits(create, width))) columns = 1, width = full;
    ApexUi::BeginGreyed(g_importBusy.load(), ImportWhy());
    for (const std::string& pkg : g_packages)
        if (const std::string name = pkg.substr(0, pkg.size() - 8); matches(name) && add(("pkg:" + pkg).c_str(), option(IconId::Import, name.c_str(), I18n::Tr("A lighting mod: click to turn it into a style"))))
            StartImport(Files::Folder() + ApexUtil::ToWide(pkg));
    if (add("##ImportStyle", import)) StartImport();
    ApexUi::EndGreyed();
    if (add("##NewStyleTile", create)) g_wantNew = true;
    StyleTileMenu(cur);
    ApexUi::CardGap();
}

// Why the style's pictures cannot show: 1 another mod holds the site, 2 not on this game version, 3 they failed; 0 none
int PictureProblem() { return g_picSiteBusy ? (At(AddrId::SkyDtorCall) ? 1 : 2) : g_picFailed ? 3 : 0; }

// The style's sun pictures (Sun > The sun in the sky): one switch per picture; only for a style that carries pictures;
// live. A switch shows its picture as drawn: on while both its own key and pictures.all (an older menu's main switch,
// still read) are on. A problem replaces the group label (the card's status names it too)
constexpr const char* kPictureName[kPictureKinds] = {"Style's sun picture", "Style's glow picture", "Cloud picture", "Star picture"};
constexpr const char* kPictureHelp[kPictureKinds] = {"Off: the game's own sun", "Off: the game's own glow", "The style's clouds", "The style's stars"};
void PictureRows(const StyleSetting::State& cur, unsigned has) {
    const auto shown = [](const Edits& e, int k) { return PictureOn(e, "pictures.all") && PictureOn(e, std::string("pictures.") + kPictureKey[k]); };
    const Edits sv = SavedEdits(cur.style); // the dots and Reset compare with the style as saved
    static constexpr const char* kWhy[] = {"The style's sun pictures", "The game's sky pictures are in use by another mod",
                                           "Not available on this game version", "The style's sun pictures could not be made"};
    const int why = PictureProblem();
    ApexUi::CardGroup(kWhy[why]);
    ApexUi::BeginGreyed(why != 0, kWhy[why]);
    // shortcut: clouds and stars have no slot yet (kPictureSlot), so every style's pictures are a sun and a glow
    for (int k = 0; k < kPictureKinds; k++) {
        if (!(has >> k & 1)) continue;
        const std::string key = std::string("pictures.") + kPictureKey[k];
        bool on = shown(cur.edits, k);
        ApexUi::SetNextRowInfo("Uses this picture of the style; off: the game's own", key.c_str());
        if (ApexUi::SwitchRow(kPictureName[k], &on, kPictureHelp[k], ApexUi::BoolDefault(shown(sv, k)))) {
            StyleSetting::State s = g_self->Style()->Get();
            if (on && !PictureOn(s.edits, "pictures.all")) { // the older main switch was off: the other pictures stay off on their own keys
                for (int o = 0; o < kPictureKinds; o++)
                    if (o != k) SetPicture(s.edits, std::string("pictures.") + kPictureKey[o], false);
                SetPicture(s.edits, "pictures.all", true);
            }
            SetPicture(s.edits, key, on);
            SetState(std::move(s));
        }
    }
    ApexUi::EndGreyed();
}

} // namespace

std::string SkyLight::StyleSummary() {
    if (!g_self) return {};
    const StyleSetting::State s = g_self->Style()->Get();
    const std::string name = ShownStyle(s.style);
    return Edited(s) ? I18n::Trf("{} \xC2\xB7 changed", name) : name;
}

std::string SkyLight::StyleName() { return g_self ? ShownStyle(g_self->Style()->Get().style) : std::string(); }
bool SkyLight::StyleEdited() { return g_self && Edited(g_self->Style()->Get()); }

void SkyLight::DrawStyleDial(float x, float y, float radius) {
    if (!g_self) return;
    const StyleSetting::State s = g_self->Style()->Get();
    DrawDial(ImVec2(x, y), radius, DialOf(s.style, &s.edits));
}

void SkyLight::DrawDialOf(const std::string& style, float x, float y, float radius) {
    if (g_self) DrawDial(ImVec2(x, y), radius, DialOf(style, nullptr));
}
std::string SkyLight::NameOf(const std::string& style) { return ShownStyle(style); }
void SkyLight::PreviewStyle(const std::string& text) {
    auto style = std::make_shared<StyleFile>();
    Files::SetPreview(!text.empty() && ParseStyle(text, *style) ? std::move(style) : nullptr);
}
std::string SkyLight::LeftOutText(const std::vector<std::string>& ids) {
    size_t count = 0;
    return LeftOutList(ids, count);
}
std::vector<std::pair<std::wstring, std::string>> SkyLight::LightingModsInstalled() {
    ModsScan::Start(60000);
    std::vector<std::pair<std::wstring, std::string>> out;
    std::lock_guard l(ModsScan::g_mx);
    for (const ModsScan::Found& f : ModsScan::g_sky) out.emplace_back(f.path, f.file);
    return out;
}

bool SkyLight::GameUnchanged() {
    if (!g_self) return true;
    const StyleSetting::State s = g_self->Style()->Get();
    return s.style == kGameStyle && s.edits.Empty();
}

void SkyLight::MenuFrame() {
    FlushDeletes();
    std::optional<Imported> imported;
    {
        std::lock_guard l(g_importMx);
        imported.swap(g_imported);
    }
    if (imported && g_self) {
        if (imported->error) SetLine(I18n::Tr(imported->error), LineKind::Fixable, LineFix::TryAnotherFile);
        else {
            g_filesDirty = true;
            const StyleSetting::State cur = g_self->Style()->Get();
            const bool edited = Edited(cur);
            std::string line = I18n::Trf("{} imported", imported->name);
            // (its changes would be dropped: AskSaveModal asks first; not while off, where the card can't be used)
            if (edited && g_styleCardFrame == ImGui::GetFrameCount() && g_self->IsEnabled())
                g_askNext = imported->id, g_askLine = std::move(line);
            else if (!edited && imported->id != cur.style) { // picked: the toast says so, with Undo
                PickStyle(cur, imported->id);
                ApexUi::ReportChange(line.c_str());
            } else SetLine(std::move(line), LineKind::Info, LineFix::None, true); // (the import waits in From mods)
            ModsScan::Start(0); // (the mod may still be in Mods)
        }
    }
    Files::Result r;
    std::string name;
    if (Files::TakeResult(r, name)) {
        g_filesDirty = true;
        if (r == Files::Result::Exported) ApexUi::ReportNotice(I18n::Trf("Exported to {}", name));
        else SetLine(r == Files::Result::ExportFailed ? I18n::Trf("Could not save {}", name) : I18n::Trf("{} could not be moved to the Recycle Bin", name),
                     LineKind::Failure); // (an export goes anywhere: no folder to open)
    }
}

void SkyLight::DrawPageNotes() {
    if (g_self && !ApexUi::FilterActive()) ModsScan::Start(~0ull); // (the page's first open: the Style card's "still in Mods" row)
}

bool SkyLight::DrawPageState(Page page) {
    if (!g_self || ApexUi::FilterActive()) return false;
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t) {
        ApexUi::IconNote(IconId::Info, "Load a save to see your changes; they are kept");
        return true;
    }
    const int now = PartNow();
    const bool day = now == kDawn || now == kDay;
    if (page == Page::Sun && now == kNight) ApexUi::IconNote(IconId::Info, "It is night in your game: these show at dawn");
    else if (page == Page::Night && day) ApexUi::IconNote(IconId::Info, "It is day in your game: these show after dusk");
    else if (page == Page::Lamps && day) ApexUi::IconNote(IconId::Info, "It is day in your game: street lamps come on at dusk");
    else return false;
    return true;
}

// Released on the eye's mouse-up; the 2 s only ends a hold whose page stopped drawing (menu closed while held)
void SkyLight::HoldGameSky(bool held) { g_holdUntil = held ? GetTickCount64() + 2000 : 0; }

// The Style card's ⋯: keep (Save as my style, or Save a copy… for a style that saves in place), Duplicate, Rename and
// Export…; Import… and the folder; Undo changes while there are some; Delete last (a style of the player's; its toast has
// Undo). Every item stays in its place, greyed where it does not apply
void SkyLight::DrawStyleActions(bool openNow) {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    const StyleFacts x = Facts(cur);
    const bool file = IsFileStyle(cur.style) && !x.missing, there = x.known && !x.missing;
    ImGui::PushID("SkyStyle");
    if (g_styleMenuView == 1) openNow = true, g_styleMenuView = 0;
    if (openNow) ApexUi::OpenActionMenu("StyleActions"); // (hanging from the ⋯ just drawn)
    if (!ApexUi::BeginActionMenu("StyleActions", I18n::Tr("Style"))) {
        ImGui::PopID();
        return;
    }
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const std::string off = g_self->IsEnabled() ? std::string() : ApexUi::OffReason("Atmosphere");
        const auto done = [] { ImGui::CloseCurrentPopup(); };
        if (SavesInPlace(cur.style)) {
            if (ApexUi::ActionMenuItem("Save a copy\xE2\x80\xA6", IconId::Save, true, off)) g_newFrom = StyleName(cur.style), g_wantNew = true, done();
        } else if (ApexUi::ActionMenuItem("Save as my style", IconId::Save, there && (cur.style != kGameStyle || x.edited), off))
            SaveHere(cur), done();
        if (ApexUi::ActionMenuItem("Duplicate", IconId::Copy, there && cur.style != kGameStyle)) DuplicateStyle(cur.style), done();
        if (ApexUi::ActionMenuItem("Rename", IconId::Pencil, file)) { // (its tile turns into the field)
            g_renaming = cur.style, g_renameRefused.clear();
            std::snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", StyleName(cur.style).c_str());
            g_renameFocus = true;
            done();
        }
        if (ApexUi::ActionMenuItem("Export\xE2\x80\xA6", IconId::Share2, (cur.style != kGameStyle || x.edited) && there, ExportWhy()))
            ExportStyle(cur.style, &cur.edits), done();
        ApexUi::MenuSeparator();
        if (ApexUi::ActionMenuItem("Import a lighting mod or style file\xE2\x80\xA6", IconId::Import, true, off.empty() ? ImportWhy() : off)) StartImport(), done();
        if (ApexUi::ActionMenuItem("Open the Sky styles folder", IconId::FolderOpen)) Files::ShowFolder(), done();
        if (x.edited) {
            ApexUi::MenuSeparator();
            if (ApexUi::ActionMenuItem("Undo changes", IconId::Undo2, true, off)) PutBackStyle(cur, x), done();
        }
        ApexUi::MenuSeparator();
        if (ApexUi::ActionMenuItem("Delete", IconId::Trash2, file, off)) DeleteStyle(cur, cur.style, StyleName(cur.style)), done();
    }
    ApexUi::EndActionMenu();
    ImGui::PopID();
}

void SkyLight::ShowStyleMenu(int view) {
    g_styleMenuView = view == 1 ? 1 : 0;
    g_filesDirty = true; // (the snapshot puts a style in the folder for the list's view, then takes it away)
    if (view == 2) ApexUi::OpenNextPicker();
    if (view == 3) ApexUi::OpenNextPickerRowMenu();
}

// The hub's Style card: the Style row (its ⋯ beside the list, where the style comes from under it), the amber row while the
// mod's package is still in Mods, one message (busy, then the last result or problem), Import a lighting mod… on the first
// run and the footer while there is something to commit: Put back on the left, Save or Save as my style on the right
void SkyLight::DrawStyleCard() {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    if (g_filesDirty) ListFiles(); // (the first-run line needs to know whether any style of the player's exists)
    const StyleFacts x = Facts(cur);
    const bool search = ApexUi::FilterActive(), live = !search && g_self->IsEnabled();
    g_styleCardFrame = ImGui::GetFrameCount();
    if (x.edited && g_lineKind == LineKind::Info && !g_lineKeep) g_line.clear(); // ("Saved to" belongs to the state it saved)
    ImGui::PushID("SkyStyle");
    if (search) { // (the results have the list in one row)
        StyleRow(cur, x, false);
        ImGui::PopID();
        return;
    }
    {
        StyleHero(cur, x, live);
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        // the mod's package is still in Mods: the game loads it too
        if (ModsScan::Found f; live && cur.style != kGameStyle && ModsScan::Pick(StyleSourceSha(cur.style), f)) {
            const std::string label = I18n::Trf("{} is still in Mods", f.file);
            ApexUi::SetNextRowWarning();
            ApexUi::SetNextRowUntranslated();
            if (ApexUi::BeginControlRow(label.c_str(), "The game loads it too, so the sky changes twice", ApexUi::ButtonWidth("Show the file", true))) {
                if (ApexUi::IconTextButton("Show the file", IconId::FolderOpen)) ModsScan::ShowFile(f.path);
                ApexUi::EndControlRow();
            }
        }
        if (live) {
            std::string importing;
            {
                std::lock_guard l(g_importMx);
                importing = g_importName;
            }
            const bool dialog = g_importBusy.load() && g_importDialog.load(), busy = !dialog && g_importBusy.load() && !importing.empty();
            if (dialog || busy || !g_line.empty()) ApexUi::Gap(ApexUi::kSpace3);
            if (dialog) { // the open dialog: where to look, and a way out
                if (ApexUi::NoteAction(IconId::Info, "Choose the file in the window that opened", "Cancel##Import", IconId::X, true, VioletTheme::kTextMuted, true))
                    CancelImport();
            } else if (busy) {
                ApexUi::BusySpinner();
                ApexUi::MutedText(I18n::Trf("Importing {}\xE2\x80\xA6", importing).c_str());
            } else if (!g_line.empty()) {
                if (g_lineKind == LineKind::Info) ApexUi::IconNote(IconId::Info, g_line.c_str());
                else {
                    const unsigned rgb = g_lineKind == LineKind::Fixable ? VioletTheme::kWarning : VioletTheme::kError;
                    if (g_lineFix == LineFix::None) ApexUi::IconNote(IconId::TriangleAlert, g_line.c_str(), rgb);
                    else if (g_lineFix == LineFix::OpenFolder) {
                        if (ApexUi::NoteAction(IconId::TriangleAlert, g_line.c_str(), "Open folder", IconId::FolderOpen, true, rgb)) Files::ShowFolder();
                    } else {
                        ApexUi::PushWhyGreyed(ImportWhy());
                        if (ApexUi::NoteAction(IconId::TriangleAlert, g_line.c_str(), "Try another file", IconId::Import, !g_importBusy.load(), rgb)) StartImport();
                        ApexUi::PopWhyGreyed();
                    }
                }
            }
        }
    }
    ApexUi::CardGap();
    ImGui::PopID();
}
void SkyLight::DrawStyleGallery() {
    if (!g_self || ApexUi::FilterActive()) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    ImGui::PushID("SkyStyle");
    StyleGallery(cur, Facts(cur));
    ImGui::PopID();
}

// The changes not saved in the style yet, at the bottom of every Atmosphere page while there are some: how many (their list on
// hover), Undo changes and Save, between the page's column edges (pad: from the band's); then for a moment where they were
// saved, or why they were not. Returns its height; draws above `bottom`
int SkyLight::ChangeCount() { return static_cast<int>(LinesOn(FrameChanges(), 999, Page::Count).size()); }

float SkyLight::ChangesBar(float left, float right, float bottom, float pad, bool shown) {
    if (!g_self) return 0.0f;
    const StyleSetting::State cur = g_self->Style()->Get();
    const StyleFacts x = Facts(cur);
    const float u = ApexUi::Unit();
    const bool edits = x.edited && x.known && !x.missing && g_self->IsEnabled(), failed = edits && g_save.failed && g_save.rev == g_self->Style()->Rev();
    const bool saved = !edits && !g_save.failed && !g_save.text.empty() && ImGui::GetTime() - g_save.at < kSavedSeconds;
    const float t = ApexUi::Fade(ImGui::GetID("##SkyChanges"), shown && (edits || saved), VioletTheme::kMotionBase);
    if (t <= 0.0f) return 0.0f;
    // what it says, kept while it leaves
    static std::string text, brief; // brief: the count alone, where a low window has no room for more
    static bool s_saved = false;
    if (saved || failed) text = brief = g_save.text;
    else if (edits) {
        const int n = ChangeCount();
        brief = n == 1 ? std::string(I18n::Tr("1 change")) : n ? I18n::Trf("{} changes", n) : std::string(I18n::Tr("Changed"));
        text = n == 1 ? I18n::Trf("1 change to {}", ShownStyle(cur.style)) : n ? I18n::Trf("{} changes to {}", n, ShownStyle(cur.style)) : I18n::Trf("{} \xC2\xB7 changed", ShownStyle(cur.style));
    }
    if (edits || saved) s_saved = saved;
    const float column = right + 1.0f - pad - ImGui::GetStyle().ScrollbarSize; // (the page's right edge: right leaves out the window's border)
    // the words and the buttons, side by side; else the words are told whole on lines of their own above the buttons (as the
    // presets' bar does); a low window keeps one line: Undo is its icon and a count its short form, above the buttons too
    // where not even that fits
    const bool inPlace = SavesInPlace(cur.style), game = cur.style == kGameStyle, mark = s_saved || failed;
    const char *undo = game ? "Back to the game's light" : "Undo changes", *folder = "Open folder", *save = inPlace ? "Save" : "Save as my style";
    const float gap = ApexUi::Px(ApexUi::kSpace2), space = column - left - pad, is = ApexUi::kIconSmall * u, lead = mark ? is + gap : 0.0f;
    const float need = lead + ImGui::CalcTextSize(text.c_str()).x + ApexUi::kSpace3 * u;
    float saveW = 0.0f, undoW = 0.0f, folderW = 0.0f, fh = 0.0f;
    bool above = false, tight = false;
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        fh = ImGui::GetFrameHeight(), saveW = ApexUi::ButtonWidth(save, true), undoW = ApexUi::ButtonWidth(undo, true), folderW = failed ? ApexUi::ButtonWidth(folder, true) + gap : 0.0f;
        const float least = lead + ImGui::CalcTextSize(brief.c_str()).x + ApexUi::kSpace3 * u + ApexUi::ButtonWidth("##Undo", true) + gap + saveW;
        above = !s_saved && need + undoW + gap + folderW + saveW > space && (failed || least > space || ImGui::GetWindowHeight() >= 460.0f * u);
        const float words = above ? 0.0f : need;
        if (words + undoW + gap + folderW + saveW > space) undo = "##Undo", undoW = ApexUi::ButtonWidth(undo, true);
        tight = !above && !s_saved && need + undoW + gap + folderW + saveW > space;
        if (failed && undoW + gap + folderW + saveW > space) folder = "##Folder", folderW = ApexUi::ButtonWidth(folder, true) + gap;
        if (failed && undoW + gap + folderW + saveW > space) save = "Save", saveW = ApexUi::ButtonWidth(save, true);
    }
    const float pad3 = ApexUi::Px(ApexUi::kSpace3), wrap = above ? ApexUi::EvenWrap(text.c_str(), space - lead) : 0.0f;
    const float textH = above ? ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap).y : 0.0f;
    const float h = above ? std::round(3.0f * pad3 + textH + fh) : ApexUi::Px(ApexUi::kBottomBar), top = bottom - std::round(h * t);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushClipRect(ImVec2(left, top), ImVec2(right, bottom), true);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * t);
    dl->AddRectFilled(ImVec2(left, top), ImVec2(right, bottom), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBg)), ImGui::GetStyle().WindowRounding, ImDrawFlags_RoundCornersBottomRight);
    dl->AddRectFilled(ImVec2(left, top), ImVec2(right, top + 1.0f), ImGui::GetColorU32(VioletTheme::Col(VioletTheme::kCardBorder)));
    const float cy = above ? top + pad3 + std::round(ImGui::GetTextLineHeight() * 0.5f) : top + std::round(h * 0.5f); // (of the words' first line)
    float end = column; // where the words stop
    if (!s_saved) {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Primary);
        end -= undoW + gap + folderW + saveW;
        ImGui::SetCursorScreenPos(ImVec2(end, above ? top + h - pad3 - fh : cy - std::round(fh * 0.5f)));
        // (edits: a second click while the bar leaves would put the game's sky back)
        if (ApexUi::IconTextButton(undo, IconId::Undo2, game ? "Drop the changes made here and show the game's own sky" : "Undo the changes made here since the style was saved") && edits)
            PutBackStyle(cur, x);
        if (ImGui::SameLine(0.0f, gap); failed) {
            if (ApexUi::IconTextButton(folder, IconId::FolderOpen, "Open the Sky styles folder")) Files::ShowFolder();
            ImGui::SameLine(0.0f, gap);
        }
        if (ApexUi::IconTextButton(save, IconId::Save, inPlace ? "Write the changes made here into the style" : "A copy with your changes goes to My styles; this style stays as it is", ApexUi::ButtonKind::Primary) && edits)
            SaveHere(cur);
        end -= pad3;
    }
    const float textX = left + pad + lead, room = above ? space - lead : end - textX;
    if (mark && (above || end >= left + pad + is))
        ApexUi::DrawIcon(dl, failed ? IconId::TriangleAlert : IconId::Check, ImVec2(left + pad, cy - is * 0.5f), is, ImGui::GetColorU32(VioletTheme::Col(failed ? VioletTheme::kError : VioletTheme::kSuccess)));
    const bool words = room > 40.0f * u;
    const std::string& line = tight ? brief : text;
    std::string fitted;
    const bool cut = !above && (!words || ApexUi::FitClosedText(line, room, fitted));
    const float w = above ? ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap).x : words ? ImGui::CalcTextSize((cut ? fitted : line).c_str()).x : mark ? is : 0.0f;
    if (w > 0.0f) {
        const ImVec2 at(words ? textX : left + pad, above ? top + pad3 : ApexUi::LabelTextY(text, cy));
        ImGui::SetCursorScreenPos(at);
        ImGui::InvisibleButton("##SkyChangesText", ImVec2(w, above ? textH : ImGui::GetTextLineHeight()));
        if (words) dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at, ImGui::GetColorU32(VioletTheme::Col(failed ? VioletTheme::kError : VioletTheme::kTextSoft)), (cut ? fitted : line).c_str(), nullptr, wrap);
        std::string list = cut || tight ? text : std::string();
        if (!mark)
            for (const std::string& l : ChangeLines(cur.edits, SavedEdits(cur.style), 12)) list += (list.empty() ? "" : "\n") + l;
        ApexUi::Tooltip(list.c_str());
    }
    ImGui::PopStyleVar();
    ImGui::PopClipRect();
    return std::round(h * t);
}

// The Style card's dialogs (Save your changes?, New style), drawn after the card so they are never greyed with it
void SkyLight::DrawStyleDialogs() {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    ImGui::PushID("SkyStyle");
    AskSaveModal(cur);
    NewStyleModal(cur);
    ImGui::PopID();
}

bool SkyLight::TakePageRequest(Page& page) {
    if (g_pageRequest < 0) return false;
    page = static_cast<Page>(std::exchange(g_pageRequest, -1));
    return true;
}

std::string SkyLight::LowerInList(std::string name) {
    // shortcut: ASCII capitals only (Cyrillic, Greek and accented first letters keep theirs); a table per script if asked
    const bool acronym = name.size() > 1 && name[1] >= 'A' && name[1] <= 'Z';
    if (I18n::Current() != I18n::Lang::German && !acronym && !name.empty() && name[0] >= 'A' && name[0] <= 'Z') name[0] += 'a' - 'A';
    return name;
}

std::string SkyLight::PageChanges(Page page) {
    if (!g_self) return {};
    if (page == Page::Weather) page = Page::SkyClouds;
    std::string text;
    for (const std::string& l : LinesOn(FrameChanges(), 3, page)) text += text.empty() ? l : ", " + LowerInList(l);
    return text;
}

// Every row of a page and its sub-pages back to the style as saved, with its colors through the day and its lamps
void SkyLight::PutBackPage(Page page, const char* name) {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    const Edits saved = SavedEdits(cur.style);
    StyleSetting::State s = cur;
    std::set<std::string> keys;
    for (const auto& [k, v] : cur.edits.values) keys.insert(k);
    for (const auto& [k, v] : saved.values) keys.insert(k);
    for (const std::string& k : keys) {
        std::string label;
        Page on;
        if (!RowOfKey(k, label, on) || !OnPage(on, page)) continue;
        if (const auto it = saved.values.find(k); it != saved.values.end()) s.edits.values.insert_or_assign(k, it->second);
        else s.edits.values.erase(k);
    }
    std::erase_if(s.edits.curves, [&](const CurveEdit& c) { return OnPage(PageOfCurve(c.curve), page); });
    for (const CurveEdit& c : saved.curves)
        if (OnPage(PageOfCurve(c.curve), page)) s.edits.curves.push_back(c);
    if (page == Page::Lamps) s.edits.lamps = saved.lamps;
    SetState(std::move(s));
    ApexUi::ReportChange(I18n::Trf("{} put back as saved", name).c_str(), "SkyPutBack");
}
bool SkyLight::PageChanged(Page page) { return g_self && !LinesOn(FrameChanges(), 1, page).empty(); }

namespace {

// "Changed · a, b, c" (and "and {} more" past three), translated
std::string ChangedText(const std::vector<std::string>& lines) {
    std::string names;
    for (size_t i = 0; i < lines.size() && i < 3; i++) names += i ? ", " + SkyLight::LowerInList(lines[i]) : lines[i];
    if (lines.size() > 3) names = I18n::Trf("{} and {} more", names, lines.size() - 3);
    return I18n::Trf("Changed \xC2\xB7 {}", names);
}

// A drill-in card's status line: "Changed · <its rows>" (changed: true), else empty (as the style has it, or Atmosphere off:
// the page says so once). rows: the English labels of the card's rows (empty: every row of the page)
std::string CardStatus(Page page, std::initializer_list<const char*> rows, bool& changed) {
    changed = false;
    if (!g_self->IsEnabled()) return {};
    std::vector<std::string> lines = LinesOn(FrameChanges(), 99, page);
    if (rows.size())
        std::erase_if(lines, [&](const std::string& l) { return std::none_of(rows.begin(), rows.end(), [&](const char* r) { return l == I18n::Tr(r); }); });
    if (lines.empty()) return {};
    changed = true;
    return ChangedText(lines);
}
// The top of a drill-in card: its icon, title and status (CardStatus), then the divider. Nothing in the search results.
// While Atmosphere is on, fact (when set) replaces the status, and clean fills an unchanged card's empty status; factAccent:
// the fact keeps the changed accent (Day hours' times); warning: the clean line is amber (Water's surface held by another
// mod). True when the status shows clean.
bool CardTop(IconId icon, const char* title, Page page, std::initializer_list<const char*> rows = {}, const char* fact = nullptr,
             const char* clean = nullptr, bool factAccent = false, bool warning = false) {
    if (ApexUi::FilterActive()) return false;
    bool changed;
    std::string status = CardStatus(page, rows, changed);
    if (g_self->IsEnabled() && fact) status = I18n::Tr(fact), changed = changed && factAccent;
    else if (g_self->IsEnabled() && clean && !changed) status = I18n::Tr(clean);
    const bool cleanShown = g_self->IsEnabled() && !fact && clean && !changed;
    const bool warn = warning && cleanShown;
    ApexUi::CardStatusHeader(icon, title, status.c_str(), warn ? VioletTheme::kWarning : changed ? VioletTheme::kAccentText : VioletTheme::kTextMuted, false, nullptr, nullptr,
                             IconId::None, ApexUi::ButtonKind::Secondary, false);
    ApexUi::CardDivider();
    return cleanShown;
}
} // namespace

// Night brightness: the night's sky light from the darkest to the brightest nights (NightBrightness)
void SkyLight::DrawNightBrightnessRow() {
    if (!g_self) return;
    static const char* const kStep[kNightSteps] = {"Darkest", "Darker", "Normal", "Brighter", "Brightest"};
    static const char* const kStepTip[kNightSteps] = {
        "The darkest nights: almost no sky light, only the moon and lamps",
        "Half way to the darkest nights",
        "The nights as the style has them",
        "Half way to the brightest nights",
        "The brightest nights: about twice the style's light from the sky"};
    const StyleSetting::State cur = g_self->Style()->Get();
    int i = NightStep(cur.edits) + 2;
    ApexUi::SetNextRowInfo("Strength of the sky light at night, 5 steps, in every weather; Normal is the style's own", "sky.nightBrightness");
    if (ApexUi::SegmentedRow("Night brightness", "How dark streets and lots get", "##NightBrightness", &i, kStep, kNightSteps, kStepTip,
                             nullptr, NightStep(SavedEdits(cur.style)) + 2)) {
        StyleSetting::State s = g_self->Style()->Get();
        SetNightStep(s.edits, i - 2);
        SetState(std::move(s));
    }
}

namespace {
// The per-part grade (Day and night's sliders) as rows: one row sets the parts of the day in `mask` (bits of kDawn..kNight)
// for one weather (pick 0: every weather, which drops the weathers' own values). It shows the first part's value; when the
// parts or the weathers differ it reads "Mixed" and its info says why. Compile bakes it into the curves, live.
constexpr unsigned kDaylight = 1u << kDawn | 1u << kDay | 1u << kDusk, kDawnDusk = 1u << kDawn | 1u << kDusk, kNightOnly = 1u << kNight;
struct PartRow {
    int k;          // kSunlight..kHaze
    unsigned mask;  // the parts the main row sets
    const char* label, *help, *info, *key;
};
// info: the row's info line (null: r.info); icon: of a row whose name is not in ui/row_icons.h (a translated one)
void PartsRow(const PartRow& r, unsigned mask, int pick, const char* label, const char* help, const char* info = nullptr, IconId icon = IconId::None) {
    if (!g_self || !mask) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    const Edits sv = SavedEdits(cur.style); // the dot and Reset compare with the style as saved
    int first = 0;
    while (!(mask >> first & 1)) first++;
    bool byWeather = false, byPart = false;
    float v = DayShown(cur.edits, r.k, first, pick, pick == 0 ? &byWeather : nullptr);
    for (int p = first + 1; p < kPartCount; p++)
        if (mask >> p & 1) {
            bool w = false;
            byPart = byPart || DayShown(cur.edits, r.k, p, pick, pick == 0 ? &w : nullptr) != v;
            byWeather = byWeather || w;
        }
    const float saved = DayShown(sv, r.k, first, pick);
    // changed: any of its parts (each weather for pick 0) differs from the style as saved, not only the one shown
    bool differs = false;
    for (int p = 0; p < kPartCount && !differs; p++)
        if (mask >> p & 1)
            for (int w = pick; w <= (pick ? pick : 4) && !differs; w++) differs = DayShown(cur.edits, r.k, p, w) != DayShown(sv, r.k, p, w);
    if (differs) ApexUi::SetNextRowDefault(true);
    // the main row also drops the weathers' own values that are equal to it
    bool perWeather = false;
    for (int p = 0; p < kPartCount && pick == 0 && !perWeather; p++)
        if (mask >> p & 1)
            for (int w = 1; w <= 4 && !perWeather; w++) perWeather = cur.edits.values.count(DayKey(r.k, p, w)) > 0;
    std::string tip = I18n::Tr(info ? info : r.info ? r.info : "");
    if (byWeather) tip += std::string("\n") + I18n::Tr("Differs by weather: the slider sets them all");
    else if (perWeather) tip += std::string("\n") + I18n::Tr("Moving it sets every weather again");
    if (byPart) tip += std::string("\n") + I18n::Tr("Differs by part of the day: the slider sets them all");
    ApexUi::SetNextRowInfo(tip.c_str(), r.key, r.k != kWarmth);
    const char* mixed = byWeather || byPart ? "Mixed" : nullptr;
    bool changed;
    if (r.k == kWarmth) {
        char text[16];
        ApexUi::SliderOptions o;
        o.tooltip = help;
        WarmthLook(o);
        o.valueText = mixed ? mixed : WarmthText(v, text);
        o.defaultValue = saved;
        changed = ApexUi::Slider(label, &v, -1.0f, 1.0f, o);
    } else {
        changed = ApexUi::SliderPercent(label, &v, 0.0f, 2.0f, help, saved, icon, mixed);
    }
    if (!changed) return;
    StyleSetting::State s = g_self->Style()->Get();
    const bool reset = ApexUi::SliderWasReset(); // each part (and weather) back to its own saved value, not the shown one's
    for (int p = 0; p < kPartCount; p++) {
        if (!(mask >> p & 1)) continue;
        if (!reset) SetDay(s.edits, r.k, p, pick, v);
        else if (pick) SetDay(s.edits, r.k, p, pick, DayShown(sv, r.k, p, pick));
        else
            for (int w = 0; w < 5; w++) {
                const std::string key = DayKey(r.k, p, w);
                if (const auto it = sv.values.find(key); it != sv.values.end()) s.edits.values.insert_or_assign(key, it->second);
                else s.edits.values.erase(key);
            }
    }
    SetState(std::move(s));
}
// The page's main row: every weather, its own parts
void PartsRow(const PartRow& r) { PartsRow(r, r.mask, 0, r.label, r.help); }

constexpr PartRow kSunlightRow{kSunlight, kDaylight, "Sunlight", "How strong direct sunlight is",
                               "Strength of direct sunlight at dawn, by day and at dusk, in every weather", "SunMoonLight"};
constexpr PartRow kShadeRow{kShade, kDaylight, "Shaded side", "How bright the shaded side of things is",
                            "Strength of the sky light that fills shadows, dawn to dusk, in every weather", "AmbientSkyTop, AmbientSkyBottom"};
constexpr PartRow kDawnDuskRow{kWarmth, kDawnDusk, "Dawn and dusk warmth", "Warmer or cooler light at sunrise and sunset",
                               "Warmth of sunlight and shade in the Dawn and Dusk hours, in every weather", "SunMoonLight, AmbientSkyTop"};
constexpr PartRow kSkyRow{kSkyBrightness, kDaylight, "Sky brightness", "How bright the sky is, by day",
                          "Strength of the sky colors at dawn, by day and at dusk, in every weather", "SkyLight, HorizonLight"};
constexpr PartRow kHazeRow{kHaze, kDaylight, "Haze", "Haze in the distance, by day",
                           "Strength of the daytime haze, 0 to 200%, at dawn, by day and at dusk, in every weather. More haze brings the fog closer",
                           "FogDistance"};
constexpr PartRow kNightSkyRow{kSkyBrightness, kNightOnly, "Night sky brightness", "How bright the sky itself is at night, not the ground",
                               "Strength of the sky colors in the Night hours, 0 to 200%, in every weather", "SkyDark"};
constexpr PartRow kNightWarmthRow{kWarmth, kNightOnly, "Night warmth", "Warmer or cooler light at night", "Warmth of the light in the Night hours, in every weather",
                                  "SunMoonLight"};
constexpr PartRow kNightShadeRow{kShade, kNightOnly, "Shaded side at night", "How bright the shaded side of things is at night",
                                 "Strength of the sky light that fills shadows in the Night hours, 0 to 200%; how dark moonlit shadows are is on Shadows \xE2\x80\xBA Moon shadow darkness",
                                 "AmbientSkyTop"};
constexpr PartRow kNightHazeRow{kHaze, kNightOnly, "Night haze", "How hazy the distance looks at night", "Strength of the haze in the Night hours, 0 to 200%, in every weather",
                                "FogDistance"};

// Night > Night sky: Full moon nights (the style's value on)
void FullMoonRow() {
    const StyleSetting::State cur = g_self->Style()->Get();
    bool on = FullMoonNights(cur.edits);
    ApexUi::SetNextRowInfo("Uses the game's full-moon light block on full-moon nights; off keeps the usual night light", "[Lighting1]");
    if (ApexUi::SwitchRow("Full moon nights", &on, "Brighter nights when the moon is full", ApexUi::BoolDefault(FullMoonNights(SavedEdits(cur.style))))) {
        StyleSetting::State s = g_self->Style()->Get();
        if (on) s.edits.values.erase("fullMoon");
        else s.edits.values.insert_or_assign("fullMoon", Edits::Value{{0.0f}, true});
        SetState(std::move(s));
    }
}
} // namespace

// Atmosphere > Lamps: the style's lamps on or off (the recorded lamps are placed again live, Lamps::Replay) and three
// rows on every lamp's colour (FollowLampRows, once the slider is let go). Single lamps can no longer be edited here, but
// their edits from before still apply, so a line offers to put them back.
void SkyLight::DrawLampsPage() {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    const Edits& e = cur.edits;
    const Edits sv = SavedEdits(cur.style); // the dots and Reset compare with the style as saved
    const auto put = [](const std::string& key, float v, float neutral) {
        StyleSetting::State s = g_self->Style()->Get();
        SetSky(s.edits, key, v, neutral);
        SetState(std::move(s));
    };
    const bool code = Lamps::Available(), filter = ApexUi::FilterActive(); // !code: the lamps stay the game's, the rows greyed
    ImGui::PushID("SkyLamps");
    if (ApexUi::BeginCard("##Card")) {
        CardTop(IconId::Lamp, "Lamp light", Page::Lamps, {"Lamp warmth", "Lot lamp brightness", "Street lamp glow", "Use the style's lamps"});
        if (!code && !filter) ApexUi::IconNote(IconId::Info, "Lamps can't be changed on this game version");
        ApexUi::BeginGreyed(!code, "Lamps can't be changed on this game version");
        {
            float w = SkyValue(e, "lamps.warmth", 0.0f);
            char text[16];
            ApexUi::SliderOptions o;
            o.tooltip = "The color of every lamp's light";
            o.valueText = WarmthText(w, text);
            WarmthLook(o);
            o.defaultValue = SkyValue(sv, "lamps.warmth", 0.0f);
            ApexUi::SetNextRowInfo("Every lamp's color, cool to warm, Build-mode colors too; window light keeps the game's", "lamps.warmth");
            if (ApexUi::Slider("Lamp warmth", &w, -1.0f, 1.0f, o)) put("lamps.warmth", std::clamp(std::round(w * 100.0f) / 100.0f, -1.0f, 1.0f), 0.0f);
            // a lamp with its own color skips warmth (ObjectLightBridge's WantedColour)
            if (!filter && std::any_of(e.lamps.begin(), e.lamps.end(), [&](const LampEdit& l) { return l.hasColor && std::count(sv.lamps.begin(), sv.lamps.end(), l); }))
                ApexUi::IconNote(IconId::Info, "Some kinds of lamp keep this style's own color, so warmth skips them");
        }
        float v = SkyValue(e, "lamps.brightness", 1.0f);
        ApexUi::SetNextRowInfo("Strength of every lamp on lots, 0 to 200%; street lamps are Street lamp glow", "lamps.brightness");
        if (ApexUi::SliderPercent("Lot lamp brightness", &v, 0.0f, 2.0f, "How bright the lamps on lots are, indoors and out", SkyValue(sv, "lamps.brightness", 1.0f)))
            put("lamps.brightness", std::clamp(v, 0.0f, 2.0f), 1.0f);
        v = SkyValue(e, "lamps.glow", 1.0f);
        ApexUi::SetNextRowInfo("Strength of the street lamps' light, 0 to 200%, at night", "lamps.glow");
        if (ApexUi::SliderPercent("Street lamp glow", &v, 0.0f, 2.0f, "How bright street lamps glow at night", SkyValue(sv, "lamps.glow", 1.0f))) put("lamps.glow", std::clamp(v, 0.0f, 2.0f), 1.0f);
        if (const int kinds = StyleLampKinds(cur.style)) { // (only on a style that carries lamps, in search too)
            bool on = PictureOn(e, "lamps.useStyle");
            const std::string desc = kinds == 1 ? std::string(I18n::Tr("This style has its own light for 1 kind of lamp; off uses the game's"))
                                                : I18n::Trf("This style has its own light for {} kinds of lamp; off uses the game's", kinds);
            ApexUi::SetNextRowInfo("Style's or game's light for lamps; placed lamps change live, the rows above still apply", "lamps.useStyle");
            if (ApexUi::SwitchRow("Use the style's lamps", &on, desc.c_str(), ApexUi::BoolDefault(PictureOn(sv, "lamps.useStyle")))) {
                StyleSetting::State s = g_self->Style()->Get();
                SetPicture(s.edits, "lamps.useStyle", on);
                SetState(std::move(s));
            }
            // (placed again live: the note shows only when the lamps cannot be placed again)
            if (LampsWaitReload() && !filter) ApexUi::IconNote(IconId::Clock, "Some lamps change after you load a save again");
        }
        std::set<std::pair<std::string, std::string>> kinds; // the kinds a put back would change
        for (const auto* from : {&e.lamps, &sv.lamps})
            for (const LampEdit& l : *from)
                if (std::count(e.lamps.begin(), e.lamps.end(), l) != std::count(sv.lamps.begin(), sv.lamps.end(), l)) kinds.emplace(l.inst, l.group);
        // (their own Put back: the page header's also puts back Lamp warmth and the other rows)
        if (const size_t n = kinds.size(); n && !filter) {
            const std::string text = n == 1 ? std::string(I18n::Tr("1 kind of lamp keeps its own changes from before"))
                                            : I18n::Trf("{} kinds of lamp keep their own changes from before", n);
            if (ApexUi::NoteAction(IconId::Info, text.c_str(), "Put back##SingleLamps", IconId::Undo2)) {
                StyleSetting::State s = g_self->Style()->Get();
                s.edits.lamps = sv.lamps;
                SetState(std::move(s));
                ApexUi::ReportChange("Single lamps put back", "SkyLampsPutBack");
            }
        }
        ApexUi::EndGreyed();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// The style's (or the game's) sunrise / sunset as the Sunrise / Sunset rows show it
static float SunTimeBase(const std::string& style, uint16_t off, float lo, float hi, float exe) {
    float base = exe;
    BaseField(true, style, off, base);
    return std::clamp(base, lo, hi);
}

// The part pages' rows: live overrides on the style. Relative rows are a factor of the style's value (100 % = the style's);
// Sunrise, Sunset, Sun height, the weather chances and Weather changes every show the style's or the game's value and keep
// what is picked. Everything is live next frame, the chances and the interval at the next pick. Every row has an info
// tooltip: what it changes exactly and the game's INI key (SetNextRowInfo before the row).
namespace {
struct SkyRows {
    StyleSetting::State cur = g_self->Style()->Get();
    Edits sv = SavedEdits(cur.style); // the dots and Reset compare with the style as saved
    bool filter = ApexUi::FilterActive();

    static void Put(const std::string& key, float v, float neutral) {
        StyleSetting::State s = g_self->Style()->Get();
        SetSky(s.edits, key, v, neutral);
        SetState(std::move(s));
    }
    // a factor row (0..max of the style's), its key under sky.
    void Factor(const char* key, const char* label, const char* help, float lo = 0.0f, float hi = 2.0f, const char* left = nullptr,
                const char* right = nullptr) const {
        const std::string k = std::string("sky.") + key;
        float v = SkyValue(cur.edits, k, 1.0f);
        const float saved = SkyValue(sv, k, 1.0f);
        bool changed;
        if (left) {
            ApexUi::SliderOptions o;
            o.tooltip = help;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.leftLabel = left;
            o.rightLabel = right;
            o.defaultValue = saved;
            changed = ApexUi::Slider(label, &v, lo, hi, o);
        } else {
            changed = ApexUi::SliderPercent(label, &v, lo, hi, help, saved);
        }
        if (changed) Put(k, std::clamp(v, lo, hi), 1.0f);
    }
    // an hour row: the style's or the game's time, in 10-minute steps, shown as 6:00
    void Hour(const char* key, const char* label, const char* help, uint16_t off, float lo, float hi, float exe) const {
        const float base = SunTimeBase(cur.style, off, lo, hi, exe);
        float v = SkyValue(cur.edits, key, base);
        const int m = static_cast<int>(std::lround(v * 60.0f));
        char text[16];
        std::snprintf(text, sizeof(text), "%d:%02d", m / 60, m % 60);
        ApexUi::SliderOptions o;
        o.tooltip = help;
        o.valueText = text;
        o.defaultValue = SkyValue(sv, key, base);
        o.step = 1.0f / 6.0f; // (its 10 minutes)
        if (ApexUi::Slider(label, &v, lo, hi, o)) {
            const float q = std::clamp(std::round(v * 6.0f) / 6.0f, lo, hi);
            Put(key, std::fabs(q - base) < 1.0f / 12.0f ? base : q, base); // an off-grid base (6:15) is still reachable
        }
    }
    void SunHeight() const {
        // SunDegreeOffset (radians) is 90 degrees minus the noon height
        float tilt = 30.0f * std::bit_cast<float>(0x3C8EFA35u);
        BaseField(true, cur.style, kSunTiltOff, tilt);
        const float base = std::clamp(std::round(90.0f - tilt / std::bit_cast<float>(0x3C8EFA35u)), 40.0f, 85.0f);
        float v = SkyValue(cur.edits, "sky.sunHeight", base);
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f\xC2\xB0", v);
        ApexUi::SliderOptions o;
        o.tooltip = "How high the sun climbs at noon";
        o.valueText = text;
        o.leftLabel = "Low";
        o.rightLabel = "High";
        o.defaultValue = SkyValue(sv, "sky.sunHeight", base);
        o.step = 1.0f;
        ApexUi::SetNextRowInfo("Angle of the sun at noon, 40 to 85°", "SunDegreeOffset");
        if (ApexUi::Slider("Sun height", &v, 40.0f, 85.0f, o)) Put("sky.sunHeight", std::clamp(std::round(v), 40.0f, 85.0f), base);
    }
    // the game's own sky has no sun glow (0): a factor of it would do nothing (an edit keeps the row live to set it back)
    bool HasSunGlow() const {
        float glow = 0.0f;
        return (BaseField(true, cur.style, kSunGlowOff, glow) && glow > 0.0f) || cur.edits.values.count("sky.sunGlow");
    }
    // (a style without one has no row: the card's status says "no glow")
    void SunGlow() const {
        const bool has = HasSunGlow();
        if (!filter && !has) return;
        constexpr const char* kNone = "This style has no sun glow to change";
        ApexUi::BeginGreyed(!has, kNone); // (found by search)
        ApexUi::SetNextRowInfo("Size of the halo around the sun, 0 to 200%", "SunHaloRadius", true);
        Factor("sunGlow", "Sun glow", has ? "How wide the glow around the sun is" : kNone);
        ApexUi::EndGreyed();
    }
};

void TintRow(int tint, const char* label, const char* help, const char* info, const char* key);
// Fog's Advanced: Edit weather (with Seasons) and Edit hours (dawn to dusk, one part, or the night), two dropdowns; once
// either is picked "Haze, as picked" (the night: "Night haze, as picked") edits that weather and those hours only; the
// night for every weather is the Night page's row, so that pick only says so. Haze is a value per part and weather
// (day.haze.*), not a curve's colour, so By hour and weather has no subject for it: this stays its only way by weather and hour
void HazeByWeather() {
    const bool seasons = SeasonsInstalled();
    if (!seasons) g_dayPick = 0;
    if (ApexUi::FilterActive()) return;
    static const char* const kWeather[] = {"All weathers", "Clear sky", "Partly cloudy", "Overcast", "Stormy"};
    static const char* const kParts[] = {"Dawn to dusk", "Dawn", "Day", "Dusk", "Night"};
    g_dayPick = std::clamp(g_dayPick, 0, 4);
    g_herePart = std::clamp(g_herePart, 0, 4);
    ApexUi::SetChangeReporting(false); // a view, not a setting
    if (seasons) {
        const std::string help = g_dayPick ? I18n::Trf("The haze below changes only in {}", I18n::Tr(kWeather[g_dayPick]))
                                           : std::string(I18n::Tr("Every weather; pick one to change it alone"));
        ApexUi::SelectRow("Edit weather", help.c_str(), "##DayWeather", &g_dayPick, kWeather, IM_COUNTOF(kWeather), 220.0f, ApexUi::kNoDefaultIndex, true);
    }
    // the night for every weather is Night's own row (the card's note above opens it): nothing to add below
    const bool nightAll = g_dayPick == 0 && g_herePart == 1 + kNight;
    const std::string help = nightAll    ? std::string(I18n::Tr("Pick Dawn, Day or Dusk to change the haze there"))
                             : g_herePart ? I18n::Trf("The haze below changes only in the {} hours", I18n::Tr(kParts[g_herePart]))
                                          : std::string(I18n::Tr("Dawn to dusk; pick a part to change it alone"));
    ApexUi::SelectRow("Edit hours", help.c_str(), "##Part", &g_herePart, kParts, IM_COUNTOF(kParts), 220.0f, ApexUi::kNoDefaultIndex, true);
    ApexUi::SetChangeReporting(true);
    g_dayPick = std::clamp(g_dayPick, 0, 4);
    g_herePart = std::clamp(g_herePart, 0, 4);
    if (g_dayPick == 0 && (g_herePart == 0 || g_herePart == 1 + kNight)) return;
    const std::string where = I18n::Trf("{}, {}", I18n::Tr(kWeather[g_dayPick]), I18n::Tr(kParts[g_herePart]));
    const PartRow& row = g_herePart == 1 + kNight ? kNightHazeRow : kHazeRow;
    const char* name = I18n::Tr(row.label);
    const std::string label = I18n::Trf("{}, as picked", name);
    const std::string info = I18n::Trf("Only in: {}", where) + "\n" +
                             I18n::Trf("{} for this weather and these hours only. Moving the main {} row sets every weather again", name, name);
    PartsRow(kHazeRow, g_herePart ? 1u << (g_herePart - 1) : kHazeRow.mask, g_dayPick, label.c_str(), row.help, info.c_str(), IconId::CloudFog);
}
// The link that ends a card with hourly parts, "Adjust … by hour in the studio →": opens the studio on the card's
// part (night: zoomed to the night); Back returns here
void StudioLink(Page page, const char* text, int part, bool night = false) {
    if (ApexUi::LinkRow(IconId::Clock, text)) OpenStudio(page, part, night ? 0 : -1);
}
// Fog's Advanced summary: "Haze by weather and hour" (without Seasons "Haze by the hour"), or "Changed · <rows>" (changed: true)
// from the haze's own per-weather and per-hour values (an edit for some hours of every weather shows as "Mixed" on its
// main row instead)
std::string HazeSummary(bool& changed) {
    const StyleSetting::State cur = g_self->Style()->Get();
    Edits e = cur.edits, sv = SavedEdits(cur.style);
    const auto mine = [](const std::string& k) { return k.rfind("day.haze.", 0) == 0 && !(k.size() >= 4 && k.compare(k.size() - 4, 4, ".all") == 0); };
    std::erase_if(e.values, [&](const auto& kv) { return !mine(kv.first); });
    std::erase_if(sv.values, [&](const auto& kv) { return !mine(kv.first); });
    e.lamps = sv.lamps;
    const std::vector<std::string> lines = ChangeLines(e, sv, 99);
    changed = !lines.empty();
    return changed ? ChangedText(lines) : std::string(I18n::Tr(SeasonsInstalled() ? "Haze by weather and hour" : "Haze by the hour"));
}
// The Weather page's chances: each weather's weight over the style's largest (0..4, so any can become the most frequent);
// base: the style's, v: with the player's edits, sum: of v. The engine normalises the weights, so no row moves another
void WeatherWeights(const SkyRows& r, float v[4], float base[4], float& sum) {
    float weight[4], most = 0.0f;
    for (int w = 0; w < 4; w++) {
        weight[w] = 255.0f;
        BaseField(false, r.cur.style, WeatherOff(w, kChanceField), weight[w]);
        most = std::max(most, weight[w]);
    }
    sum = 0.0f;
    for (int w = 0; w < 4; w++) {
        base[w] = most > 0.0f ? std::clamp(weight[w] / most, 0.0f, 1.0f) : 1.0f;
        v[w] = SkyValue(r.cur.edits, WeatherChanceKey(w), base[w]);
        sum += v[w];
    }
    // all four at 0: the engine drops the chance edits and the style's weights apply, so show those
    if (sum <= 0.0f) {
        std::copy(base, base + 4, v);
        sum = base[0] + base[1] + base[2] + base[3];
    }
}
// Hours one weather stays at least: the style's (base) and with the player's edit
float WeatherEvery(const SkyRows& r, float& base) {
    base = 12.0f;
    BaseField(true, r.cur.style, kWeatherEveryOff, base);
    base = std::clamp(std::round(base), 1.0f, 24.0f);
    return SkyValue(r.cur.edits, "weatherEvery", base);
}
// The weather mix: 0 one weather every time, 1 all four equally often, 2 one most often (top)
int WeatherMix(const SkyRows& r, int& top) {
    float v[4], base[4], sum;
    WeatherWeights(r, v, base, sum);
    int left = 0;
    float least = v[0];
    top = 0;
    for (int w = 0; w < 4; w++) {
        if (v[w] > v[top]) top = w;
        least = std::min(least, v[w]);
        left += v[w] > 0.0f;
    }
    return left == 1 ? 0 : v[top] - least <= 0.01f * v[top] ? 1 : 2;
}
// The Weather row's line: the weather that comes most often and how often the weather changes
std::string WeatherLine(const SkyRows& r) {
    float hoursBase;
    const int hours = static_cast<int>(std::lround(WeatherEvery(r, hoursBase)));
    int top;
    const int mix = WeatherMix(r, top);
    if (mix == 0) return I18n::Trf("{} every time \xC2\xB7 a new weather every {} h", I18n::Tr(kWeatherName[top]), hours);
    if (mix == 1) return I18n::Trf("All four equally often \xC2\xB7 a new weather every {} h", hours);
    return I18n::Trf("{} most often \xC2\xB7 a new weather every {} h", I18n::Tr(kWeatherName[top]), hours);
}

} // namespace

// Sun: Daylight (and its By hour and weather row), Dawn and dusk (every weather), Day hours, The sun in the sky (the disc, the
// style's pictures)
void SkyLight::DrawSunPage() {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkySun");
    if (ApexUi::BeginCard("##Daylight")) {
        CardTop(IconId::CloudSun, "Daylight", Page::Sun, {"Sunlight", "Sun color", "Shaded side", "Shaded side color"});
        PartsRow(kSunlightRow);
        TintRow(0, "Sun color", "The color sunlit sides of things take", "Color of direct sunlight from dawn to dusk, in every weather; its strength is Sunlight",
                "SunMoonLight");
        PartsRow(kShadeRow);
        TintRow(1, "Shaded side color", "The color of the shaded side outdoors", "Color of the sky light on the shaded side, dawn to dusk; its strength is Shaded side",
                "AmbientSkyTop");
        if (!r.filter) StudioLink(Page::Sun, "Adjust daylight by hour in the studio", 0);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Disc")) {
        const unsigned pictures = StylePictures(r.cur.style);
        const std::string name = r.cur.style == kGameStyle ? std::string(I18n::Tr("The game's sun")) : ShownStyle(r.cur.style);
        static constexpr const char* kProblem[] = {nullptr, "{} \xC2\xB7 pictures blocked by another mod", "{} \xC2\xB7 pictures not available",
                                                   "{} \xC2\xB7 pictures could not be made"};
        const int problem = pictures ? PictureProblem() : 0;
        const std::string fact = problem ? I18n::Trf(kProblem[problem], name) : std::string();
        const std::string clean = pictures          ? I18n::Trf("{} \xC2\xB7 sun and glow pictures", name)
                                  : !r.HasSunGlow() ? I18n::Trf("{} \xC2\xB7 no glow", name)
                                                    : name;
        CardTop(IconId::Sun, "The sun in the sky", Page::Sun, {"Sun height", "Sun size", "Sun glow", "The style's sun pictures"},
                problem ? fact.c_str() : nullptr, clean.c_str());
        r.SunHeight();
        ApexUi::SetNextRowInfo("Size of the sun disc, 0 to 200%", "SunRadius", true);
        r.Factor("sunSize", "Sun size", "How big the sun looks");
        r.SunGlow();
        if (pictures) PictureRows(r.cur, pictures);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##DawnDusk")) {
        CardTop(IconId::Sunset, "Dawn and dusk", Page::Sun, {"Dawn and dusk warmth", "Warmth", "Dusk speed"});
        PartsRow(kDawnDuskRow);
        ApexUi::SetNextRowInfo("Speed of the fade from sunset to night, 50 to 200 %", "SunsetDimmingSpeed");
        r.Factor("duskSpeed", "Dusk speed", "How fast dusk turns to night", 0.5f, 2.0f, "Slow", "Fast");
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Hours")) {
        // the hours in effect, as the Sunrise and Sunset rows show them
        const float riseBase = SunTimeBase(r.cur.style, kSunriseOff, 4.0f, 8.0f, 6.0f), setBase = SunTimeBase(r.cur.style, kSunsetOff, 17.0f, 21.0f, 18.0f);
        const int rise = static_cast<int>(std::lround(SkyValue(r.cur.edits, "sky.sunrise", riseBase) * 60.0f));
        const int set = static_cast<int>(std::lround(SkyValue(r.cur.edits, "sky.sunset", setBase) * 60.0f));
        char from[16], to[16], hours[16];
        std::snprintf(from, sizeof(from), "%d:%02d", rise / 60, rise % 60);
        std::snprintf(to, sizeof(to), "%d:%02d", set / 60, set % 60);
        std::snprintf(hours, sizeof(hours), (set - rise) % 60 ? "%.1f" : "%.0f", (set - rise) / 60.0f);
        const std::string status = I18n::Trf("Sun up {} to {} \xC2\xB7 {} hours", from, to, hours);
        CardTop(IconId::Clock, "Day hours", Page::Sun, {"Sunrise", "Sunset"}, status.c_str(), nullptr, true);
        ApexUi::SetNextRowInfo("Hour the sun rises, 4:00 to 8:00 in 10-minute steps", "SunriseTime");
        r.Hour("sky.sunrise", "Sunrise", "When the sun comes up", kSunriseOff, 4.0f, 8.0f, 6.0f);
        ApexUi::SetNextRowInfo("Hour the sun sets, 17:00 to 21:00 in 10-minute steps", "SunsetTime");
        r.Hour("sky.sunset", "Sunset", "When the sun goes down", kSunsetOff, 17.0f, 21.0f, 18.0f);
        // street lamps keep the game's 6:00 and 18:00, so other hours leave them on in sunlight or off in the dark
        const bool onInSun = rise < 6 * 60 || set > 18 * 60, offInDark = rise > 6 * 60 || set < 18 * 60;
        if (!r.filter && (onInSun || offInDark))
            ApexUi::IconNote(IconId::Lamp, onInSun && offInDark ? "Street lamps keep the game's on and off times"
                                           : onInSun            ? "Street lamps keep the game's times, so they may be on while the sun is up"
                                                                : "Street lamps keep the game's times, so they may be off after dark");
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Sky & clouds: Sky (with the sunset sky), Clouds with the Weather row (with Seasons); each card ends with its
// By hour and weather row
void SkyLight::DrawSkyCloudsPage() {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyClouds");
    if (ApexUi::BeginCard("##Sky")) {
        CardTop(IconId::Horizon, "Sky", Page::SkyClouds, {"Sky color", "Horizon color", "Sunset sky", "Sky brightness"});
        TintRow(3, "Sky color", "The top of the sky, at every hour", "Color of the top of the sky, at every hour, in every weather", "SkyLight, SkyDark");
        TintRow(4, "Horizon color", "The sky near the ground, at every hour", "Color of the horizon, at every hour, in every weather",
                "HorizonLight, HorizonDark");
        TintRow(2, "Sunset sky", "The sky around the setting sun, at dusk", "Color of the horizon in the Dusk hours, in every weather",
                "HorizonLight, HorizonDark");
        PartsRow(kSkyRow);
        if (!r.filter) StudioLink(Page::SkyClouds, "Adjust the sky by hour in the studio", 7);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Card")) {
        CardTop(IconId::Cloud, "Clouds", Page::SkyClouds, {"Cloud color", "Cloud cover", "Cloud softness", "Wind"});
        // the color first, as the Sky card
        TintRow(5, "Cloud color", "The color of the clouds, at every hour", "Color of both cloud layers, lit and shaded sides, at every hour, in every weather",
                "clouds1, clouds2 ColorWRTSun, ColorWRTHorizon");
        ApexUi::SetNextRowInfo("Amount of both cloud layers, 0 to 200%, in every weather", "clouds1, clouds2 visibility", true);
        r.Factor("cloudCover", "Cloud cover", "How much of the sky is cloudy");
        ApexUi::SetNextRowInfo("Softness of the edges of both cloud layers, 0 to 200%, in every weather", "clouds1, clouds2 sharpness", true);
        r.Factor("cloudSoftness", "Cloud softness", "How soft the cloud edges look");
        ApexUi::SetNextRowInfo("Speed of both cloud layers, 0 to 200%, in every weather; only the clouds move faster", "clouds1, clouds2 scrollU, scrollV", true);
        r.Factor("wind", "Wind", "How fast the clouds drift across the sky");
        if (!r.filter) StudioLink(Page::SkyClouds, "Adjust the clouds by hour in the studio", 9);
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Sky & clouds > Weather (with Seasons): Weather mix (how often each comes) and How long it stays, both
// at the next weather pick
void SkyLight::DrawWeatherPage() {
    if (!g_self) return;
    if (!SeasonsInstalled()) {
        ApexUi::IconNote(IconId::Info, "Needs the Seasons expansion; without it the style's own weather is used");
        return;
    }
    const SkyRows r;
    ImGui::PushID("SkyWeather");
    if (ApexUi::BeginCard("##Mix")) {
        // the mix as it plays now, as Day hours shows its times
        int top;
        const int mix = WeatherMix(r, top);
        const std::string fact = mix == 0 ? I18n::Trf("{} every time", I18n::Tr(kWeatherName[top]))
                                 : mix == 1 ? std::string(I18n::Tr("All four equally often"))
                                            : I18n::Trf("{} most often", I18n::Tr(kWeatherName[top]));
        CardTop(IconId::Scale, "Weather mix", Page::Weather, {"Clear sky", "Partly cloudy", "Overcast", "Stormy"}, fact.c_str(), nullptr, true);
        static const char* const kHelp[4] = {"Sunny, with a blue sky", "Some clouds, some sun", "Grey skies without rain", "Dark skies, rain and thunder"};
        static const char* const kKey[4] = {"[Sky_Clear] ProbabilityWeight", "[Sky_PartlyCloudy] ProbabilityWeight", "[Sky_Overcast] ProbabilityWeight",
                                            "[Sky_Stormy] ProbabilityWeight"};
        float v[4], base[4], sum;
        WeatherWeights(r, v, base, sum);
        int left = 0;
        for (int w = 0; w < 4; w++) left += v[w] > 0.0f;
        for (int w = 0; w < 4; w++) {
            const std::string key = WeatherChanceKey(w);
            std::string text;
            const float share = sum > 0.0f ? v[w] / sum : 0.0f;
            if (share <= 0.0f) text = I18n::Tr("Never");
            else if (share >= 0.995f) text = I18n::Tr("Always");
            else {
                const float n = 1.0f / share;
                char num[16];
                std::snprintf(num, sizeof num, n < 9.95f && std::fabs(n - std::round(n)) >= 0.05f ? "%.1f" : "%.0f", n);
                ApexUi::LocaleDecimal(num);
                text = I18n::Trf("1 in {}", std::string(num));
            }
            ApexUi::SliderOptions o;
            o.tooltip = kHelp[w];
            o.valueText = text.c_str();
            o.defaultValue = SkyValue(r.sv, key, base[w]);
            ApexUi::SetNextRowInfo("Share of the game's weather picks that land here; the four always add up to all picks", kKey[w]);
            // the last weather left keeps a small weight: with all four at 0 the game would have nothing to pick
            const float lo = sum - v[w] > 0.0f ? 0.0f : 0.05f;
            if (ApexUi::Slider(kWeatherName[w], &v[w], 0.0f, 4.0f, o)) SkyRows::Put(key, std::clamp(v[w], lo, 4.0f), base[w]);
        }
        if (!r.filter) ApexUi::IconNote(IconId::Info, left == 1 ? "The last weather left can't go to Never" : "Raising one makes the others rarer");
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Every")) {
        float hoursBase;
        float hours = WeatherEvery(r, hoursBase);
        const int shown = static_cast<int>(std::lround(hours));
        const std::string fact = I18n::Trf("A new weather every {} h", shown);
        CardTop(IconId::Hourglass, "How long it stays", Page::Weather, {"Weather changes every"}, fact.c_str(), nullptr, true);
        const std::string text = I18n::Trf("{} h", shown);
        ApexUi::SliderOptions o;
        o.tooltip = "The shortest time one weather stays";
        o.valueText = text.c_str();
        o.defaultValue = SkyValue(r.sv, "weatherEvery", hoursBase);
        o.step = 1.0f;
        ApexUi::SetNextRowInfo("Hours before the game picks the next weather, 1 to 24 hours", "WeatherRandomizeInterval");
        if (ApexUi::Slider("Weather changes every", &hours, 1.0f, 24.0f, o)) SkyRows::Put("weatherEvery", std::clamp(std::round(hours), 1.0f, 24.0f), hoursBase);
        if (!r.filter) ApexUi::IconNote(IconId::Info, "Changes show at the next weather change");
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Fog: two cards, fog and haze in the air (and where Night haze is), whose Advanced holds haze by weather and hours,
// then under water
void SkyLight::DrawFogPage() {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyFog");
    if (ApexUi::BeginCard("##Air")) {
        CardTop(IconId::Mountain, "Fog and haze", Page::Fog, {"Fog thickness", "Fog distance", "Haze", "Night haze"});
        ApexUi::SetNextRowInfo("Strength of the fog, 0 to 200%, at every hour and in every weather", "FogDistance curve", true);
        r.Factor("fogThickness", "Fog thickness", "How dense the fog is");
        {
            // a ratio scale: 100% in the middle, 25% and 400% as far from it on either side
            const float saved = SkyValue(r.sv, "sky.fogDistance", 1.0f);
            float t = std::log2(std::clamp(SkyValue(r.cur.edits, "sky.fogDistance", 1.0f), 0.25f, 4.0f));
            char text[16];
            std::snprintf(text, sizeof text, "%.0f%%", std::exp2(t) * 100.0f);
            ApexUi::SliderOptions o;
            o.tooltip = "How far away the fog begins";
            o.valueText = text;
            o.leftLabel = "Near";
            o.rightLabel = "Far";
            o.defaultValue = std::log2(std::clamp(saved, 0.25f, 4.0f));
            ApexUi::SetNextRowInfo("Distance where the fog begins and ends, 25 to 400%, at every hour and in every weather", "FogDistance", true);
            if (ApexUi::Slider("Fog distance", &t, -2.0f, 2.0f, o)) SkyRows::Put("sky.fogDistance", std::clamp(std::exp2(std::clamp(t, -2.0f, 2.0f)), 0.25f, 4.0f), 1.0f);
        }
        PartsRow(kHazeRow);
        bool advChanged;
        const std::string adv = HazeSummary(advChanged);
        if (ApexUi::BeginAdvanced("FogAdvanced", "Advanced", adv.c_str(), advChanged)) {
            HazeByWeather();
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Water")) {
        CardTop(IconId::WavesHorizontal, "Under water", Page::Fog, {"Underwater fog"});
        ApexUi::SetNextRowInfo("Strength of the fog under water, 0 to 200%; higher brings it closer, in every weather",
                               "UnderSeaFogStartDist, UnderSeaFogEndDist", true);
        r.Factor("underwaterFog", "Underwater fog", "How far you can see when the camera is under water");
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Water: two cards, the water's colors (and the row that opens them through the day), then its surface (greyed while
// another mod or the game version holds it) and where its reflections are; sea, lakes and lot ponds (ponds have no big
// waves); live (lakes at WorldManager::Update's next sea tick)
void SkyLight::DrawWaterPage() {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyWater");
    if (ApexUi::BeginCard("##Color")) {
        CardTop(IconId::Palette, "Color", Page::Water, {"Water color", "Water glint"});
        TintRow(6, "Water color", "Tint for the water, all day", "Tints the water's color at every hour, in every weather", "WaterColor");
        TintRow(7, "Water glint", "Tint for the sun sparkling on the water, all day", "Tints the sun's light on the water at every hour, in every weather", "SunMoonColor");
        if (!r.filter) StudioLink(Page::Water, "Adjust the water by hour in the studio", 17);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Surface")) {
        const bool code = WaterCode(), busy = g_waterSiteBusy || !code;
        const char* const busyStatus = !busy ? nullptr : code ? "Waves and ripples are held by another mod" : "Waves and ripples can't be changed on this game version";
        // changes win over the busy cause in the status: then the note under it says why the rows are greyed
        const bool told = CardTop(IconId::WavesHorizontal, "Water surface", Page::Water, {"Waves", "Reflection blur", "Ripples"}, nullptr, busyStatus, false, code);
        const char* const why = code ? "Another mod already changes the water surface, so these three stay as they are" : "Waves and ripples can't be changed on this game version";
        if (busy && !told && !r.filter) ApexUi::IconNote(code ? IconId::TriangleAlert : IconId::Info, why, code ? VioletTheme::kWarning : VioletTheme::kTextMuted);
        ApexUi::BeginGreyed(busy, why);
        ApexUi::SetNextRowInfo("Scales the big-wave heights of the sea and lakes; ponds have none", "Sea.ini");
        r.Factor("waves", "Waves", "How tall the sea and lake waves are");
        ApexUi::SetNextRowInfo("Scales how much the ripples bend reflections", "Sea.ini, Pond.ini Level12NormalScale");
        r.Factor("reflectionBlur", "Reflection blur", "How sharp or soft reflections on the water look", 0.0f, 2.0f, "Sharp", "Soft");
        {
            // 100% in the middle as on the rows above: 25 to 100% on the left half, 100 to 200% on the right
            // (at 0 the ripple texture would be one texel: one flat tilt, not calm water)
            const auto toT = [](float v) { v = std::clamp(v, 0.25f, 2.0f); return v < 1.0f ? (v - 1.0f) / 0.75f : v - 1.0f; };
            float t = toT(SkyValue(r.cur.edits, "sky.ripples", 1.0f));
            char text[16];
            std::snprintf(text, sizeof text, "%.0f%%", (t < 0.0f ? 1.0f + 0.75f * t : 1.0f + t) * 100.0f);
            ApexUi::SliderOptions o;
            o.tooltip = "How fine the small ripples are";
            o.valueText = text;
            o.leftLabel = "Coarse";
            o.rightLabel = "Fine";
            o.defaultValue = toT(SkyValue(r.sv, "sky.ripples", 1.0f));
            ApexUi::SetNextRowInfo("Scales the ripple texture size, 25 to 200 %", "Sea.ini, Pond.ini");
            if (ApexUi::Slider("Ripples", &t, -1.0f, 1.0f, o)) {
                t = std::clamp(t, -1.0f, 1.0f);
                SkyRows::Put("sky.ripples", std::clamp(t < 0.0f ? 1.0f + 0.75f * t : 1.0f + t, 0.25f, 2.0f), 1.0f);
            }
        }
        ApexUi::EndGreyed();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Night: the style's Darkness, whose last row opens By hour and weather on Night light, and Moon and stars, then Night
// Lights' card (moonCard, the same in every style, live whatever Atmosphere says)
void SkyLight::DrawNightPage(const std::string& skyOff, void (*moonCard)(), void (*offNote)()) {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyNight");
    if (!skyOff.empty() && offNote) offNote();
    ApexUi::BeginGreyed(!skyOff.empty(), skyOff);
    if (ApexUi::BeginCard("##Sky")) {
        CardTop(IconId::SunMoon, "Darkness", Page::Night, {"Night brightness", "Night sky brightness", "Night warmth", "Shaded side at night", "Night haze"});
        DrawNightBrightnessRow();
        PartsRow(kNightSkyRow);
        PartsRow(kNightWarmthRow);
        PartsRow(kNightShadeRow);
        PartsRow(kNightHazeRow);
        if (!r.filter) StudioLink(Page::Night, "Adjust night light by hour in the studio", 0, true);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##MoonStars")) {
        CardTop(IconId::Star, "Moon and stars", Page::Night, {"Stars", "Moon size", "Full moon nights"});
        ApexUi::SetNextRowInfo("Strength of the stars, 0 to 200%, in every weather", "StarIntensity");
        r.Factor("stars", "Stars", "How many stars you see at night");
        ApexUi::SetNextRowInfo("Size of the moon disc, 0 to 200%", "MoonRadius");
        r.Factor("moonSize", "Moon size", "How big the moon looks in the sky");
        FullMoonRow();
    }
    ApexUi::EndCard();
    ApexUi::EndGreyed();
    if (moonCard) moonCard();
    ImGui::PopID();
}

// Overall look: two cards, All light (brightness, contrast, color, grey, tint) and Glow (strength, threshold, by day)
void SkyLight::DrawOverallPage() {
    if (!g_self) return;
    const SkyRows r;
    const Edits& e = r.cur.edits;
    ImGui::PushID("SkyColor");
    if (ApexUi::BeginCard("##Light")) {
        CardTop(IconId::Sun, "All light", Page::Overall, {"Brightness", "Light contrast", "Colorful light", "Washed out", "Light tint"});
        ApexUi::SetNextRowInfo("Strength of sunlight, shade and sky light together, 0 to 200%, in every weather and hour",
                               "SunMoonLight, AmbientSkyTop, SkyLight", true);
        r.Factor("brightness", "Brightness", "Sun, shade and sky light together");
        ApexUi::SetNextRowInfo("Strength of sunlight against shade, 0 to 200%, in every weather and hour", "SunMoonLight, AmbientSkyTop", true);
        r.Factor("contrast", "Light contrast", "How much brighter the sunlit side is than the shade");
        ApexUi::SetNextRowInfo("Strength of each light's own color, 0 to 200%, in every weather and hour", "LightProbeSaturation", true);
        r.Factor("colorful", "Colorful light", "How much color the light carries");
        ApexUi::SetNextRowInfo("Strength of the grey mixed into all light, 0 to 200%, in every weather and hour", "GrayscaleProbeIntensity", true);
        r.Factor("greyTone", "Washed out", "Grey mixed into all the light", 0.0f, 2.0f, "Less", "More");
        {
            float tint[3] = {1.0f, 1.0f, 1.0f};
            if (const auto it = e.values.find("sky.tint"); it != e.values.end() && it->second.v.size() >= 3)
                for (int i = 0; i < 3; i++) tint[i] = std::clamp(it->second.v[i], 0.0f, 1.0f);
            float savedTint[3] = {1.0f, 1.0f, 1.0f};
            if (const auto it = r.sv.values.find("sky.tint"); it != r.sv.values.end() && it->second.v.size() >= 3)
                for (int i = 0; i < 3; i++) savedTint[i] = std::clamp(it->second.v[i], 0.0f, 1.0f);
            ApexUi::SetNextRowInfo("Color of all light, in every weather and hour", "sky.tint");
            static constexpr float kWhite[3] = {1.0f, 1.0f, 1.0f};
            static constexpr ApexUi::ColorIdea kTintIdeas[] = {{"Sunny", {1.0f, 0.95f, 0.85f}}, {"Golden hour", {1.0f, 0.85f, 0.65f}},
                                                               {"Moonlit", {0.8f, 0.87f, 1.0f}}, {"Mint", {0.85f, 1.0f, 0.9f}},
                                                               {"Rose", {1.0f, 0.85f, 0.88f}},   {"Lavender", {0.9f, 0.87f, 1.0f}}};
            ApexUi::ColorFieldSpec spec;
            spec.kind = ApexUi::ColorKind::Tint;
            spec.def = savedTint;
            spec.style = kWhite;
            spec.ideas = kTintIdeas;
            spec.ideaCount = static_cast<int>(std::size(kTintIdeas));
            if (ApexUi::ColorField("Light tint", "A color over all light; white is none", tint, spec)) {
                StyleSetting::State s = g_self->Style()->Get();
                if (tint[0] >= 1.0f && tint[1] >= 1.0f && tint[2] >= 1.0f) s.edits.values.erase("sky.tint");
                else s.edits.values.insert_or_assign("sky.tint", Edits::Value{{tint[0], tint[1], tint[2]}, false});
                SetState(std::move(s));
            }
        }
    }
    ApexUi::EndCard();
    // only a style with its own daytime glow has one to turn off
    bool styleGlow = false;
    for (int w = 0; w < 5 && !styleGlow; w++) {
        float g = 0.0f;
        styleGlow = BaseField(false, r.cur.style, WeatherOff(w, kDayGlowField), g) && g > 0.0f;
    }
    // (an edit, current or saved, keeps the row live so it can still be set back)
    const bool noDayGlow = !styleGlow && !e.values.count("sky.dayGlow") && !r.sv.values.count("sky.dayGlow");
    const bool glowOff = std::lround(SkyValue(e, "sky.glow", 1.0f) * 100.0f) == 0; // (as the row's value text rounds it)
    constexpr const char *kNoGlow = "Light glow is at 0%, so nothing glows", *kNoDayGlow = "This style has no glow by day to turn off";
    const bool noBloom = GameBloomOff();
    if (ApexUi::BeginCard("##Glow")) {
        CardTop(IconId::Sparkles, "Glow", Page::Overall, {"Light glow", "What glows", "Glow in daytime"},
                noBloom ? "The game's bloom is off" : glowOff ? kNoGlow : nullptr, noDayGlow ? "Only at dawn, dusk and night in this style" : nullptr);
        ApexUi::BeginGreyed(noBloom, "The game's bloom is off, so nothing glows. Turn it on in Apex Launcher's Game settings");
        ApexUi::SetNextRowInfo("Strength of the glow, 0 to 200%, in every weather and hour", "BloomRampIntensity", true);
        r.Factor("glow", "Light glow", "Soft glow around bright things");
        ApexUi::BeginGreyed(glowOff && !r.filter, kNoGlow);
        {
            float v = SkyValue(e, "sky.whatGlows", 0.0f);
            char text[16];
            const long n = std::lround(v * 100.0f);
            std::snprintf(text, sizeof(text), n == 0 ? "%ld" : "%+ld", n);
            ApexUi::SliderOptions o;
            o.tooltip = "Only the brightest things, or dimmer ones too";
            o.valueText = text;
            o.leftLabel = "Brightest only";
            o.rightLabel = "More";
            o.defaultValue = SkyValue(r.sv, "sky.whatGlows", 0.0f);
            ApexUi::SetNextRowInfo("Glow threshold, -100 to +100: More lets dimmer things glow, in every weather and hour", "BloomRampThreshold");
            if (ApexUi::Slider("What glows", &v, -1.0f, 1.0f, o)) SkyRows::Put("sky.whatGlows", std::clamp(v, -1.0f, 1.0f), 0.0f);
        }
        // a style without daytime glow has no row: the card's status says glow shows only at dawn, dusk and night
        if (!noDayGlow || r.filter) {
            bool on = !noDayGlow && SkyValue(e, "sky.dayGlow", 1.0f) != 0.0f;
            ApexUi::BeginGreyed(noDayGlow, kNoDayGlow); // (found by search)
            ApexUi::SetNextRowInfo("Off: glow only at dawn, dusk and night, in every weather", "DaytimeBloom");
            if (ApexUi::SwitchRow("Glow in daytime", &on, noDayGlow ? kNoDayGlow : "Keep the style's soft glow by day too",
                                  ApexUi::BoolDefault(!noDayGlow && SkyValue(r.sv, "sky.dayGlow", 1.0f) != 0.0f))) {
                StyleSetting::State s = g_self->Style()->Get();
                if (on) s.edits.values.erase("sky.dayGlow");
                else s.edits.values.insert_or_assign("sky.dayGlow", Edits::Value{{0.0f}, true});
                SetState(std::move(s));
            }
            ApexUi::EndGreyed();
        }
        ApexUi::EndGreyed();
        ApexUi::EndGreyed();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- A curve value's colour (the studio, the colour rows) ----
namespace {

// A curve value as a colour: its hue at the curve's own scale (values above 1 brought down by their largest channel)
ImU32 HourColour(const float* v) {
    const float m = HourScale(v);
    return ImGui::GetColorU32(ImVec4(std::clamp(v[0] / m, 0.0f, 1.0f), std::clamp(v[1] / m, 0.0f, 1.0f), std::clamp(v[2] / m, 0.0f, 1.0f), 1.0f));
}
// A band's colour: the hour's colour as everywhere, over a dim night blue so hours with no light still read as part of
// the band and not as the card
ImU32 BandColour(const float* v) {
    static constexpr float night[3] = {0.07f, 0.08f, 0.13f};
    const float m = HourScale(v);
    float c[3];
    for (int i = 0; i < 3; i++) c[i] = std::max(night[i], std::clamp(v[i] / m, 0.0f, 1.0f));
    return ImGui::GetColorU32(ImVec4(c[0], c[1], c[2], 1.0f));
}
// Live sunrise and sunset (FUN_00C11970: sky +0x9C4 / +0x9C0 plus the season's +0x974 / +0x978); 6 and 18 with no world
void SunTimes(float& rise, float& set) {
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    float a = 0, b = 0, c = 0, d = 0;
    rise = 6.0f, set = 18.0f;
    if (sky && ReadF(sky + kSunriseOff, a) && ReadF(sky + 0x974, b) && ReadF(sky + kSunsetOff, c) && ReadF(sky + 0x978, d) && std::isfinite(a + b + c + d) &&
        c + d - (a + b) > 0.5f && c + d - (a + b) < 23.5f)
        rise = a + b, set = c + d;
}

} // namespace

// What a count read from the state and the style as saved stays true for: the state's Rev and the style's file (an
// in-place Save rewrites it with no state change; FileStyle's copy is a new one then)
struct SavedStamp {
    unsigned rev = ~0u;
    std::shared_ptr<const StyleFile> file;
    bool Changed(const std::string& style) {
        const unsigned r = g_self->Style()->Rev();
        std::shared_ptr<const StyleFile> f = FileStyle(style);
        if (r == rev && f == file) return false;
        rev = r, file = std::move(f);
        return true;
    }
};
// The studio's changed hours of a slot (ChangedHours over the four weathers), counted once per change: the colour rows
// of a page share slots
int StudioHours(const StyleSetting::State& cur, const Edits& sv, int slot) {
    static SavedStamp stamp;
    static int hours[32];
    if (slot < 0 || slot >= 32) return 0;
    if (stamp.Changed(cur.style)) std::fill(std::begin(hours), std::end(hours), -1);
    if (hours[slot] < 0) hours[slot] = ChangedHours(cur.edits, sv, cur.style, slot);
    return hours[slot];
}

// A colour row (kCurveTints[tint]): the swatch is the row's target, else the style's colour of the row's curve (Clear, at
// CurveTintHour, the colors through the day included) times the row's older factors; a pick stores the target
namespace {
void TintRow(int tint, const char* label, const char* help, const char* info, const char* key) {
    if (!g_self) return;
    const CurveTint& t = kCurveTints[tint];
    const StyleSetting::State cur = g_self->Style()->Get();
    const Edits sv = SavedEdits(cur.style); // the dot and Reset compare with the style as saved
    float shown[3] = {1.0f, 1.0f, 1.0f}; // (no world and no style curve: white, the factors themselves)
    const bool known = CurveTintShown(t, HourBase(cur.edits, cur.style, 0, t.shown), shown); // (also in search: a pick needs it)
    float f[3], fs[3], rgb[3], def[3];
    CurveTintOf(cur.edits, t.key, f);
    CurveTintOf(sv, t.key, fs);
    for (int c = 0; c < 3; c++) rgb[c] = shown[c] * f[c], def[c] = shown[c] * fs[c];
    CurveTargetOf(cur.edits, t.key, rgb);
    CurveTargetOf(sv, t.key, def);
    for (int c = 0; c < 3; c++) rgb[c] = std::clamp(rgb[c], 0.0f, kMaxTint), def[c] = std::clamp(def[c], 0.0f, kMaxTint);
    // ideas: their hue and strength, at the row's brightness
    static constexpr ApexUi::ColorIdea kSun[] = {{"Golden", {1.0f, 0.8f, 0.45f}}, {"Noon white", {1.0f, 0.98f, 0.94f}}, {"Peach", {1.0f, 0.75f, 0.6f}},
                                                 {"Cool day", {0.85f, 0.92f, 1.0f}}, {"Hazy", {0.95f, 0.92f, 0.82f}}, {"Rose gold", {1.0f, 0.78f, 0.72f}}};
    static constexpr ApexUi::ColorIdea kSunset[] = {{"Orange", {1.0f, 0.55f, 0.25f}}, {"Pink", {1.0f, 0.55f, 0.7f}},   {"Golden", {1.0f, 0.8f, 0.45f}},
                                                    {"Red", {0.95f, 0.3f, 0.25f}},   {"Purple", {0.6f, 0.35f, 0.8f}}, {"Peach", {1.0f, 0.75f, 0.6f}}};
    static constexpr ApexUi::ColorIdea kSky[] = {{"Clear blue", {0.35f, 0.6f, 1.0f}}, {"Deep blue", {0.15f, 0.3f, 0.8f}}, {"Pale", {0.8f, 0.88f, 1.0f}},
                                                 {"Teal", {0.3f, 0.75f, 0.8f}},       {"Lilac", {0.7f, 0.6f, 0.95f}},     {"Grey", {0.7f, 0.72f, 0.75f}}};
    static constexpr ApexUi::ColorIdea kWater[] = {{"Deep sea", {0.1f, 0.25f, 0.45f}},   {"Clear blue", {0.2f, 0.55f, 0.85f}}, {"Tropical", {0.15f, 0.75f, 0.7f}},
                                                   {"Lake green", {0.25f, 0.5f, 0.35f}}, {"Murky", {0.4f, 0.42f, 0.3f}},       {"Glacier", {0.55f, 0.78f, 0.85f}}};
    static constexpr const ApexUi::ColorIdea* kIdeas[std::size(kCurveTints)] = {kSun, kSun, kSunset, kSky, kSky, kSky, kWater, kSun};
    ApexUi::ColorFieldSpec spec;
    spec.kind = tint <= 1 ? ApexUi::ColorKind::Held : ApexUi::ColorKind::Surface; // (Sunlight and Shade, above, own their brightness)
    spec.def = def;
    spec.style = known ? shown : nullptr; // (unknown: no style chip, ticks or Brightness %)
    spec.ideas = kIdeas[tint];
    spec.ideaCount = 6;
    spec.heldBy = tint == 0 ? "How strong it shines: Sunlight, above" : tint == 1 ? "How bright it is: Shaded side, above" : nullptr;
    spec.maxValue = kMaxTint;
    // the muted line says when the studio changes this colour at some hours
    int hours = 0;
    for (int slot = t.first; slot <= t.last; slot++) hours = std::max(hours, StudioHours(cur, sv, slot));
    const std::string line = hours == 1 ? std::string(I18n::Tr("Changes at 1 hour in the studio")) : I18n::Trf("Changes at {} hours in the studio", hours);
    ApexUi::SetNextRowInfo(info, key);
    if (!ApexUi::ColorField(label, hours > 0 ? line.c_str() : help, rgb, spec)) return;
    StyleSetting::State s = g_self->Style()->Get();
    if (std::memcmp(rgb, def, sizeof rgb) == 0) // Reset: the row's keys as saved
        for (const std::string k : {std::string("sky.") + t.key, std::string("sky.") + t.key + "Target"}) {
            if (const auto it = sv.values.find(k); it != sv.values.end()) s.edits.values.insert_or_assign(k, it->second);
            else s.edits.values.erase(k);
        }
    else SetCurveTarget(s.edits, t.key, known && std::memcmp(rgb, shown, sizeof rgb) == 0 ? nullptr : rgb);
    SetState(std::move(s));
}
} // namespace

// The Hour & weather studio (Page::Hours): one part's colour through the day, in one weather or in all four, as a graph
// whose points the player adds, moves, recolours and removes; the six moments of the day are bands on it. The edit logic
// is sky_hours.cpp's (tools/sky_light_test checks it); this draws it and keeps the view (render thread, never saved).
// Times are canonical curve hours (6 = sunrise, 18 = sunset), drawn in clock hours with the live sun times.
namespace {

struct Moment {
    const char* name;
    float c; // where its range starts (curve time; the next one's ends it)
};
constexpr Moment kMoments[] = {{"Night", 0.0f}, {"Dawn", 6.0f}, {"Morning", 8.0f}, {"Afternoon", 12.0f}, {"Sunset", 18.0f}, {"Evening", 19.5f}};
constexpr int kMomentCount = static_cast<int>(std::size(kMoments));
constexpr const char* kHourWeather[] = {"Clear", "Cloudy", "Overcast", "Stormy", "Any weather"};
constexpr const char* kWeatherTab[] = {"Any", "Clear", "Cloudy", "Overcast", "Stormy"}; // tab i: i ? weather i - 1 : Any
constexpr float kSnap = 5.0f / 60.0f; // the graph's time step (Shift: a minute)
constexpr int kTableN = 720;          // two-minute samples of the day: the line, the hover and the colour band read them

// What the page shows (a view, never saved)
struct StudioView {
    Page from = Page::Sun;
    int part = 7, weather = kAnyWeather;
    float v0 = 0.0f, v1 = 24.0f;                          // the clock hours shown (1 to 24 of them)
    float f0 = 0.0f, f1 = 24.0f, to0 = 0.0f, to1 = 24.0f; // a zoom's animation
    double animAt = -1.0;
    int zoomMoment = -1;   // the moment the view was zoomed to (its band stays picked)
    float picked = -1.0f;  // the selected point (curve time; -1: none)
    float wantHour = -1.0f; // after a part or weather switch: the point nearest this clock hour is picked
    int drag = 0;          // 1 a point, 2 the view
    bool moveX = false, moveY = false;
    bool moved = false, scaled = false; // the drag changed the point's hour, its brightness
    ImVec2 press;
    float pressLum = 0.0f, pressMax = 1.0f, pressV0 = 0.0f;
    History<StyleSetting::State>::Mark pressMark; // the undo history at the press: Esc puts the drag back without a step
    StyleSetting::State pressState;
    std::vector<float> line, fade; // the line's y per column (screen, from the plot's top), and the one fading out
    double fadeAt = -1.0;
    double confirmAt = -1.0; // Put back the style asked; Yes or No within 4 s
    bool openColour = false;
    float listHover = -1.0f, graphHover = -1.0f; // the point whose row, or whose dot, the mouse is over (curve time)
    bool scrollList = false;                     // the keys picked a point: its row scrolls into view
    char time[16] = {};
    float timeAt = -1.0f;
    int timeStep = 0;
    bool menu = false;
    int copy = 0; // the copy dialog: 1 this part, 2 a moment
    int copyMoment = 3;
    bool copyTo[4] = {};
} g_sv;

// One frame's view of the edits
struct HourCtx : HourScope {
    StyleSetting::State cur;
    bool seasons = false;
    float now = -1.0f;
    const HourPart* part = nullptr;
    int slot[2] = {0, 0};
    int slotCount = 1;
    std::span<const int> Slots() const { return {slot, static_cast<size_t>(slotCount)}; }
};
HourCtx MakeCtx() {
    HourCtx x;
    x.cur = g_self->Style()->Get();
    x.seasons = SeasonsInstalled();
    if (!x.seasons) g_sv.weather = 0;
    g_sv.weather = std::clamp(g_sv.weather, 0, kAnyWeather);
    float rise = 6.0f, set = 18.0f;
    SunTimes(rise, set);
    static_cast<HourScope&>(x) = MakeScope(x.cur.style, SavedEdits(x.cur.style), g_sv.weather, rise, set);
    const std::span<const HourPart> parts = StudioParts();
    g_sv.part = std::clamp(g_sv.part, 0, static_cast<int>(parts.size()) - 1);
    x.part = &parts[static_cast<size_t>(g_sv.part)];
    x.slot[0] = x.part->s[0];
    if (x.part->s[1] >= 0) x.slot[x.slotCount++] = x.part->s[1];
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !ReadF(t, x.now) || !(x.now >= 0.0f && x.now <= 24.0f)) x.now = -1.0f;
    return x;
}

// The day of the part's first slot in the weather drawn, sampled again once what it is read from changes (that curve's keys
// with the edits and as saved, the world's included, the weather, the sun times): the drawing reads only this
struct DayTable {
    int slot = -1, weather = -1;
    float rise = -1.0f, set = -1.0f;
    bool edited = false, savedEdited = false;
    std::vector<Key> keys; // the curve's keys with the edits (HourBase)
    bool ok = false, wrap = false, styled = false;
    std::vector<Key> pts, spts, skeys; // the points, the style's, and the style's keys (each row's default colour)
    float maxValue = 2.0f;             // the colour popover's top for this curve
    std::vector<char> changed; // per point: not one of the style's (its dot, its row's dot)
    float cur[kTableN + 1] = {}, sty[kTableN + 1] = {};
    ImU32 col[kTableN + 1] = {};
};
const DayTable& Table(const HourCtx& x, const Edits& edits) {
    static DayTable t;
    const int s0 = x.slot[0];
    std::vector<Key> keys = HourBase(edits, x.style, x.shown, s0), skeys = HourBase(x.saved, x.style, x.shown, s0);
    const bool edited = FindCurve(edits, x.shown, s0), savedEdited = FindCurve(x.saved, x.shown, s0);
    if (t.slot == s0 && t.weather == x.shown && t.rise == x.rise && t.set == x.set && t.edited == edited && t.savedEdited == savedEdited && t.keys == keys &&
        t.skeys == skeys)
        return t;
    t.slot = s0, t.weather = x.shown, t.rise = x.rise, t.set = x.set, t.edited = edited, t.savedEdited = savedEdited;
    t.keys = std::move(keys), t.skeys = std::move(skeys);
    t.ok = PointsOf(edits, x.style, x.shown, s0, t.pts, t.wrap);
    bool sw = false;
    t.styled = PointsOf(x.saved, x.style, x.shown, s0, t.spts, sw);
    float m = 1.0f;
    for (const Key& q : t.skeys) m = std::max({m, q.rgba[0], q.rgba[1], q.rgba[2]});
    for (const Key& q : t.pts) m = std::max(m, HourScale(q.rgba));
    t.maxValue = std::min(16.0f, std::max(2.0f, 2.0f * m));
    t.changed.assign(t.pts.size(), 1);
    const std::vector<int> match = t.styled ? MatchPoints(t.pts, t.spts, 1e-3f) : std::vector<int>(t.pts.size(), -1);
    for (size_t i = 0; i < t.pts.size(); i++) {
        const int j = match[i];
        t.changed[i] = j < 0 || std::memcmp(t.spts[static_cast<size_t>(j)].rgba, t.pts[i].rgba, 3 * sizeof(float)) != 0;
    }
    for (int i = 0; i <= kTableN; i++) {
        const float c = CurveTimeOf(24.0f * static_cast<float>(i) / kTableN, x.rise, x.set);
        float v[4] = {}, s[4] = {};
        if (t.keys.size() >= 2) EvalKeys(t.keys.data(), t.keys.data() + t.keys.size(), c, v);
        if (t.skeys.size() >= 2) EvalKeys(t.skeys.data(), t.skeys.data() + t.skeys.size(), c, s);
        t.cur[i] = Luma(v), t.sty[i] = Luma(s), t.col[i] = BandColour(v);
    }
    return t;
}
// A table value at a clock hour (any day)
float TableAt(const float* v, float h) {
    const float f = WrapHour(h) / 24.0f * kTableN;
    const int i = std::min(static_cast<int>(f), kTableN - 1);
    return v[i] + (v[i + 1] - v[i]) * (f - static_cast<float>(i));
}

ImU32 U32(unsigned rgb, float alpha = 1.0f) { return ImGui::GetColorU32(VioletTheme::Col(rgb, alpha)); }
float SmallSize() { return std::round(ImGui::GetFontSize() * ApexUi::kSmallScale); } // (as ImGui rounds a pushed size)
ImVec2 SmallText(const char* text) { return ImGui::GetFont()->CalcTextSizeA(SmallSize(), FLT_MAX, 0.0f, text); }
void DrawSmall(ImDrawList* dl, ImVec2 p, ImU32 col, const char* text) { dl->AddText(ImGui::GetFont(), SmallSize(), p, col, text); }
// text cut with "…" to fit w, small
std::string Fit(const char* text, float w) {
    std::string out;
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    const bool cut = ApexUi::FitClosedText(text, w, out);
    ImGui::PopFont();
    return cut ? out : std::string(text);
}
// Places the cursor at screen p and ends the custom drawing above it with an item h tall
void Advance(ImVec2 p, float w, float h) {
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
}
// A quiet text link, small and muted until hovered. True on a click
bool Link(const char* id, const char* text) {
    const ImVec2 ts = SmallText(text), p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ts, ImGuiButtonFlags_EnableNav);
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float over = ApexUi::Fade(ImGui::GetItemID(), ImGui::IsItemHovered(), VioletTheme::kMotionFast);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawSmall(dl, p, U32(VioletTheme::kTextMuted, 1.0f - over), text);
    DrawSmall(dl, p, U32(VioletTheme::kText, over), text);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

void MomentRange(int i, float& lo, float& hi) {
    lo = kMoments[i].c;
    hi = i + 1 < kMomentCount ? kMoments[i + 1].c : 24.0f;
}
int MomentAt(float c) {
    c = WrapHour(c);
    int m = 0;
    for (int i = 0; i < kMomentCount; i++)
        if (kMoments[i].c <= c) m = i;
    return m;
}
// A moment's clock hours (b > a; b past 24 when it runs over midnight)
void MomentClock(const HourCtx& x, int i, float& a, float& b) {
    float lo, hi;
    MomentRange(i, lo, hi);
    a = WrapHour(ClockOf(lo, x.rise, x.set)), b = WrapHour(ClockOf(hi, x.rise, x.set));
    if (b <= a) b += 24.0f;
}
bool InView(float h0, float h1, float clock, float& out) { return ClockInView(h0, h1, clock, out); }
std::string WeatherWords(int w) { return SkyLight::LowerInList(I18n::Tr(kHourWeather[w])); }
// A change whose words end with their weather ("Hour moved \xC2\xB7 Cloudy"): without Seasons there is only one, so it is left out
void Say(const HourCtx& x, std::string text, const char* group = nullptr) {
    if (const size_t dot = x.seasons ? std::string::npos : text.rfind("\xC2\xB7"); dot != std::string::npos) text.resize(text.find_last_not_of(' ', dot - 1) + 1);
    ApexUi::ReportChange(text.c_str(), group);
}
void SayPart(const HourCtx& x, float t, const char* group = nullptr) {
    Say(x, I18n::Trf("{} at {} \xC2\xB7 {}", I18n::Tr(x.part->name), ClockText(ClockOf(t, x.rise, x.set)), WeatherWords(g_sv.weather)), group);
}
// A point sent to an hour (from, to: curve times): its neighbors can stop it before, or keep it where it was
void SayMoved(const HourCtx& x, float hour, float from, float to) {
    const float got = ClockOf(to, x.rise, x.set);
    if (HourGap(got, WrapHour(hour)) < 1.0f / 120.0f) return Say(x, I18n::Trf("Hour moved \xC2\xB7 {}", I18n::Tr(kHourWeather[g_sv.weather])), "SkyHourMove");
    std::string text = I18n::Trf("Hour set to {}, between its neighbors", ClockText(got));
    if (std::fabs(to - from) < 1e-3f) ApexUi::ReportNotice(std::move(text)); // (nothing for Undo)
    else ApexUi::ReportChange(text.c_str(), "SkyHourMove");
}

// The view: animated to [a, b] (clock hours, 1 to 24 of them, kept within a day of the whole day), or set at once
void ViewTo(float a, float b, bool animate) {
    float span = std::clamp(b - a, 1.0f, 24.0f);
    a = std::clamp(0.5f * (a + b) - 0.5f * span, -12.0f, 36.0f - span);
    if (span >= 24.0f) a = 0.0f, span = 24.0f;
    if (!animate || ApexUi::ReduceMotion()) {
        g_sv.v0 = g_sv.f0 = g_sv.to0 = a, g_sv.v1 = g_sv.f1 = g_sv.to1 = a + span, g_sv.animAt = -1.0;
        return;
    }
    g_sv.f0 = g_sv.v0, g_sv.f1 = g_sv.v1, g_sv.to0 = a, g_sv.to1 = a + span, g_sv.animAt = ImGui::GetTime();
}
void StepView() {
    if (g_sv.animAt < 0.0) return;
    const float k = std::clamp(static_cast<float>((ImGui::GetTime() - g_sv.animAt) / VioletTheme::kMotionBase), 0.0f, 1.0f);
    const float e = k >= 1.0f ? 1.0f : 1.0f - std::exp2(-10.0f * k); // expo-out
    g_sv.v0 = g_sv.f0 + (g_sv.to0 - g_sv.f0) * e, g_sv.v1 = g_sv.f1 + (g_sv.to1 - g_sv.f1) * e;
    if (k >= 1.0f) g_sv.animAt = -1.0;
}
void ZoomToMoment(const HourCtx& x, int i) {
    float a, b;
    MomentClock(x, i, a, b);
    const float pad = std::max(0.25f, (2.0f - (b - a)) * 0.5f);
    float s = a - pad, e = b + pad;
    if (s >= 24.0f - 1e-4f) s -= 24.0f, e -= 24.0f;
    ViewTo(s, e, true);
    g_sv.zoomMoment = i;
}
bool Zoomed() { return g_sv.to1 - g_sv.to0 < 24.0f - 1e-3f || g_sv.v1 - g_sv.v0 < 24.0f - 1e-3f; }

// A part or weather switch keeps the zoom and the hour: the next frame picks the point nearest it, and the old line fades
void SwitchPart(int part) {
    if (part == g_sv.part) return;
    if (g_sv.picked >= 0.0f) g_sv.wantHour = g_sv.picked;
    g_sv.picked = -1.0f, g_sv.confirmAt = -1.0, g_sv.timeAt = -1.0f;
    g_sv.fade = g_sv.line, g_sv.fadeAt = ApexUi::ReduceMotion() ? -1.0 : ImGui::GetTime();
    g_sv.part = part;
}
void SwitchWeather(int w) {
    if (w == g_sv.weather) return;
    if (g_sv.picked >= 0.0f) g_sv.wantHour = g_sv.picked;
    g_sv.picked = -1.0f, g_sv.confirmAt = -1.0, g_sv.timeAt = -1.0f;
    g_sv.fade = g_sv.line, g_sv.fadeAt = ApexUi::ReduceMotion() ? -1.0 : ImGui::GetTime();
    g_sv.weather = w;
}

// ---- The part: the graph card's first row, "<Group> · <Part>" in its field (the part alone where both do not fit), the
// list grouped with a dot on changed parts; Up and Down on the closed field step through the parts ----
void PartPicker(const HourCtx& x) {
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    // (too narrow for the control column: the whole width under its words)
    const float u = ApexUi::Unit(), column = ApexUi::ControlColumnWidth();
    const float w = column > 0.0f ? column : ImGui::GetContentRegionAvail().x;
    const std::span<const HourPart> parts = StudioParts();
    const HourPart& part = *x.part;
    if (!ApexUi::BeginControlRow("Part", part.help, w, IconId::None)) return;
    std::string shown = std::string(I18n::Tr(kHourGroups[part.group])) + " \xC2\xB7 " + I18n::Tr(part.name);
    if (ImGui::CalcTextSize(shown.c_str()).x > w - 2.0f * ImGui::GetStyle().FramePadding.x - (ApexUi::kIconSmall + ApexUi::kSpace1) * u) shown = I18n::Tr(part.name);
    const bool open = ApexUi::BeginDropdown("##StudioPart", shown.c_str(), w);
    if (!open && ImGui::IsItemFocused()) {
        const ImGuiID id = ImGui::GetItemID();
        for (ImGuiKey k : {ImGuiKey_UpArrow, ImGuiKey_DownArrow}) ImGui::SetKeyOwner(k, id);
        const int n = static_cast<int>(parts.size());
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, id)) SwitchPart((g_sv.part + n - 1) % n);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, id)) SwitchPart((g_sv.part + 1) % n);
    }
    if (open) {
        int groups = 0, last = -1;
        for (size_t i = 0; i < parts.size(); i++) {
            const HourPart& q = parts[i];
            if (q.group != last) ApexUi::PickerGroup(kHourGroups[q.group], groups), last = q.group;
            ImGui::PushID(static_cast<int>(i));
            const bool picked = static_cast<int>(i) == g_sv.part;
            if (ApexUi::DropdownItem(I18n::Tr(q.name), picked)) SwitchPart(static_cast<int>(i));
            if (picked && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            ApexUi::Tooltip(q.help);
            if (PartChanged(x.cur.edits, x.saved, q, kAnyWeather)) { // (its dot in the place of the check, or beside it)
                const ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
                const float right = ApexUi::kSpace3 + VioletTheme::kControlIcon * 0.5f + (picked ? VioletTheme::kControlIcon + ApexUi::kSpace1 : 0.0f);
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(mx.x - right * u, (mn.y + mx.y) * 0.5f), 3.0f * u, U32(VioletTheme::kAccentText));
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ApexUi::EndControlRow();
}

// ---- The weather: Any | Clear | Cloudy | Overcast | Stormy, a dot on the weathers with edits of this part ----
// (drawn here in the look of ApexUi::Segmented, which has no place for the dots and would stack five choices on a narrow window)
void WeatherTabs(const HourCtx& x) {
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    const float u = ApexUi::Unit(), W = ImGui::GetContentRegionAvail().x, h = ImGui::GetFrameHeight(), in = ApexUi::Px(ApexUi::kLineGap), dot = 9.0f * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + W, p.y + h), U32(VioletTheme::kFieldBg), VioletTheme::kRadiusControl * u);
    dl->AddRect(p, ImVec2(p.x + W, p.y + h), U32(VioletTheme::kInputBorder), VioletTheme::kRadiusControl * u, 0, 1.0f);
    // each segment its label's room and an equal share of what is left; in a narrow window less room beside the labels, and
    // where they still do not fit the longest share what the others leave, cut with "…"
    float need[5], sum = 0.0f;
    const auto weather = [](int i) { return i ? i - 1 : kAnyWeather; };
    const auto changed = [&](int i) { return i && PartChanged(x.cur.edits, x.saved, *x.part, i - 1); };
    for (int i = 0; i < 5; i++) sum += need[i] = std::ceil(SmallText(I18n::Tr(kWeatherTab[i])).x) + (changed(i) ? dot : 0.0f);
    const float pad = std::clamp((W - sum) / 10.0f, 2.0f * u, 5.0f * u);
    for (float& n : need) n += 2.0f * pad;
    sum += 10.0f * pad;
    const float slack = std::max(0.0f, (W - sum) / 5.0f);
    float most = W / 5.0f;
    for (int k = 0; sum > W && k < 4; k++) {
        float rest = W;
        int longer = 0;
        for (const float n : need) n > most ? void(longer++) : void(rest -= n);
        if (longer) most = rest / static_cast<float>(longer);
    }
    float sx = p.x;
    for (int i = 0; i < 5; i++) {
        const float sw = sum > W ? std::min(need[i], most) : need[i] + slack;
        const ImVec2 a(sx, p.y), b(sx + sw, p.y + h), ma(std::round(a.x) + in, a.y + in), mb(std::round(b.x) - in, b.y - in);
        sx += sw;
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##Weather", ImVec2(sw, h), ImGuiButtonFlags_EnableNav)) SwitchWeather(weather(i));
        ImGui::PopID();
        const bool on = weather(i) == g_sv.weather, hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        const float over = ApexUi::Fade(ImGui::GetItemID(), hovered, VioletTheme::kMotionFast);
        if (on) {
            dl->AddRectFilled(ma, mb, U32(VioletTheme::g_light ? VioletTheme::kCardBg : VioletTheme::kSelectedBg), VioletTheme::kRadiusTag * u);
            dl->AddRect(ma, mb, U32(VioletTheme::kInputBorderHover), VioletTheme::kRadiusTag * u, 0, 1.0f);
        } else if (over > 0.0f || held) dl->AddRectFilled(ma, mb, U32(VioletTheme::kText, ApexUi::kHoverAlpha * (held ? 2.0f : over)), VioletTheme::kRadiusTag * u);
        const float dotW = changed(i) ? dot : 0.0f;
        const std::string text = Fit(I18n::Tr(kWeatherTab[i]), sw - 2.0f * pad - dotW);
        const ImVec2 ts = SmallText(text.c_str());
        const float tx = std::round(a.x + (sw - ts.x - dotW) * 0.5f), cy = p.y + h * 0.5f;
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        dl->AddText(ImVec2(tx, ApexUi::LabelTextY(text, cy)), U32(on || hovered ? VioletTheme::kText : VioletTheme::kTextMuted), text.c_str());
        ImGui::PopFont();
        if (dotW > 0.0f) dl->AddCircleFilled(ImVec2(tx + ts.x + 6.0f * u, cy), 2.5f * u, U32(VioletTheme::kAccentText));
        if (text != I18n::Tr(kWeatherTab[i])) ApexUi::Tooltip(kWeatherTab[i]);
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    }
    Advance(p, W, h);
}

// The brightness of a point against the style's at its hour, in percent
float PercentOf(const DayTable& t, const HourCtx& x, const Key& k) {
    const float s = TableAt(t.sty, ClockOf(k.t, x.rise, x.set));
    return s > 1e-4f ? Luma(k.rgba) / s * 100.0f : 100.0f;
}
// A chip with a colour dot: "18:25 · 74%", its top-left at p (a chip's height and padding; opaque, it lies on the graph)
constexpr float kChipDot = 3.5f; // its radius (units)
ImVec2 ChipSize(const std::string& text) {
    const float u = ApexUi::Unit();
    return ImVec2(std::ceil(SmallText(text.c_str()).x + (2.0f * (VioletTheme::kControlIconGap + kChipDot) + VioletTheme::kControlIconGap) * u), SmallSize() + 2.0f * ApexUi::Px(4.0f));
}
void DrawChip(ImDrawList* dl, ImVec2 p, const std::string& text, ImU32 colour) {
    const float u = ApexUi::Unit(), pad = VioletTheme::kControlIconGap * u, r = kChipDot * u;
    const ImVec2 s = ChipSize(text), q(p.x + s.x, p.y + s.y), c(p.x + pad + r, p.y + s.y * 0.5f);
    dl->AddRectFilled(p, q, U32(VioletTheme::kPopupBg), s.y * 0.5f);
    dl->AddRect(p, q, U32(VioletTheme::kInputBorder), s.y * 0.5f, 0, 1.0f);
    dl->AddCircleFilled(c, r, colour);
    dl->AddCircle(c, r, U32(VioletTheme::kInputBorderHover), 0, 1.0f);
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    dl->AddText(ImVec2(std::round(c.x + r + pad), ApexUi::LabelTextY(text, c.y)), U32(VioletTheme::kText), text.c_str());
    ImGui::PopFont();
}

// ---- The graph card: the moments as bands with their names on top (a click zooms to one; "Whole day" back), the part's
// brightness through the hours (the style's dashed), its points, a colour band of the hours shown and the hours ----
struct Graph {
    float W = 0, GH = 0, px0 = 0, pw = 0, plotT = 0, plotB = 0;
    ImVec2 p;
    float yMax = 1.0f;
    float XOf(float h) const { return px0 + (h - g_sv.v0) / (g_sv.v1 - g_sv.v0) * pw; }
    float HourAt(float mx) const { return g_sv.v0 + std::clamp((mx - px0) / pw, 0.0f, 1.0f) * (g_sv.v1 - g_sv.v0); }
    float YOf(float l) const { return plotB - std::clamp(l / yMax, 0.0f, 1.0f) * (plotB - plotT); }
};
using Row = PointRow;
std::vector<Row> RowsOf(const DayTable& t, const HourCtx& x, float h0, float h1) { return PointRows(t.pts, x.rise, x.set, h0, h1); }

void GraphCard(HourCtx& x, StyleSetting::State& st, bool& put) {
    const float u = ApexUi::Unit();
    ImGuiIO& io = ImGui::GetIO();
    StepView();
    const DayTable* t = &Table(x, st.edits);
    // a part or weather switch: the point nearest the hour picked before
    if (g_sv.wantHour >= 0.0f && g_sv.picked < 0.0f && !t->pts.empty()) {
        const int n = NearPoint(t->pts, g_sv.wantHour, 24.0f);
        if (n >= 0) g_sv.picked = t->pts[static_cast<size_t>(n)].t, g_sv.scrollList = true;
    }
    g_sv.wantHour = -1.0f;
    int sel = g_sv.picked >= 0.0f ? NearPoint(t->pts, g_sv.picked, 1e-3f) : -1;
    if (sel < 0) g_sv.picked = -1.0f;
    const auto refresh = [&] { // (an edit above changed the points)
        t = &Table(x, st.edits);
        sel = g_sv.picked >= 0.0f ? NearPoint(t->pts, g_sv.picked, 1e-3f) : -1;
        if (sel < 0) g_sv.picked = -1.0f;
    };

    Graph g;
    g.W = ImGui::GetContentRegionAvail().x;
    const bool narrow = g.W < 300.0f * u;
    const float strip = SmallSize() + ApexUi::Px(ApexUi::kSpace2);
    g.GH = ApexUi::Px(narrow ? 120.0f : 150.0f);
    const ImVec2 top = ImGui::GetCursorScreenPos();
    g.p = ImVec2(top.x, top.y + strip);
    g.plotT = g.p.y + 10.0f * u, g.plotB = g.p.y + g.GH - 8.0f * u;
    g.px0 = g.p.x, g.pw = g.W; // (on the card's column; a point at the view's end reaches into its padding)
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // which band is picked: the zoomed moment, else the selected point's
    const int bandPicked = g_sv.zoomMoment >= 0 ? g_sv.zoomMoment : sel >= 0 ? MomentAt(t->pts[static_cast<size_t>(sel)].t) : -1;
    // the strip: each moment's name over its band (hover lights it, a click zooms to it); "Whole day" at its end when zoomed
    {
        const bool zoomed = Zoomed();
        const char* whole = I18n::Tr("Whole day");
        const float ww = SmallText(whole).x;
        const float stripR = zoomed ? top.x + g.W - ww - ApexUi::kSpace2 * u : top.x + g.W;
        // each band in view: tinted in the plot (the picked one, the others alternating), its name centred over it
        struct Band {
            int i, id;
            float xa, xb, cx;
            ImVec2 ts;
            bool placed = false;
        };
        Band bands[kMomentCount * 3];
        int count = 0;
        const float hiR = std::min(g.px0 + g.pw, stripR);
        for (int i = 0; i < kMomentCount; i++) {
            float a, b;
            MomentClock(x, i, a, b);
            for (const float shift : {-24.0f, 0.0f, 24.0f}) {
                const float xa = std::round(std::max(g.px0, g.XOf(a + shift))), xb = std::round(std::min(g.px0 + g.pw, g.XOf(b + shift)));
                if (xb - xa < 2.0f) continue;
                const float alpha = i == bandPicked ? 0.16f : i % 2 ? 0.05f : 0.0f;
                if (alpha > 0.0f) dl->AddRectFilled(ImVec2(xa, g.p.y), ImVec2(xb, g.p.y + g.GH), U32(VioletTheme::kAccent, alpha));
                const ImVec2 ts = SmallText(I18n::Tr(kMoments[i].name));
                const float cx = std::clamp(0.5f * (xa + xb), g.px0 + ts.x * 0.5f, hiR - ts.x * 0.5f);
                bands[count++] = {i, i * 4 + static_cast<int>(shift / 24.0f) + 1, xa, xb, cx, ts};
            }
        }
        // the names placed by priority (the picked one, then the widest bands), each kSpace2 clear of those placed; a band
        // whose name has no room keeps its click (and its name as a tooltip)
        int order[kMomentCount * 3];
        for (int k = 0; k < count; k++) order[k] = k;
        std::stable_sort(order, order + count, [&](int p, int q) {
            const bool pp = bands[p].i == bandPicked, qp = bands[q].i == bandPicked;
            return pp != qp ? pp : bands[p].xb - bands[p].xa > bands[q].xb - bands[q].xa;
        });
        // (a name slides within its band, when the band is wider, to clear those placed)
        const float space = ApexUi::kSpace2 * u;
        for (int k = 0; k < count; k++) {
            Band& bd = bands[order[k]];
            const float half = bd.ts.x * 0.5f + 2.0f * u;
            const float lo = std::max(bd.xa, g.px0) + bd.ts.x * 0.5f, hi = std::min(bd.xb, hiR) - bd.ts.x * 0.5f;
            const auto hit = [&](float cx) {
                return std::find_if(bands, bands + count, [&](const Band& o) {
                    return o.placed && cx - half < o.cx + o.ts.x * 0.5f + 2.0f * u + space && cx + half > o.cx - o.ts.x * 0.5f - 2.0f * u - space;
                });
            };
            float cx = bd.cx;
            for (int pass = 0; pass < 2; pass++)
                if (const Band* o = hit(cx); o != bands + count)
                    cx = o->cx > cx ? o->cx - o->ts.x * 0.5f - 2.0f * u - space - half : o->cx + o->ts.x * 0.5f + 2.0f * u + space + half;
            if (cx - bd.ts.x * 0.5f < g.px0 - 0.5f || cx + bd.ts.x * 0.5f > hiR + 0.5f || hit(cx) != bands + count) continue; // (out of the strip, or no room)
            if (cx != bd.cx && (lo > hi || cx < lo - 0.5f || cx > hi + 0.5f)) continue; // (slid off its own band)
            bd.cx = cx, bd.placed = true;
        }
        // (the names first: where a name reaches over a neighbour's band, the name takes the click)
        for (const bool named : {true, false})
            for (int k = 0; k < count; k++) {
                const Band& bd = bands[k];
                if (bd.placed != named) continue;
                const char* name = I18n::Tr(kMoments[bd.i].name);
                const float l = named ? bd.cx - bd.ts.x * 0.5f - 2.0f * u : bd.xa, r = named ? bd.cx + bd.ts.x * 0.5f + 2.0f * u : std::min(bd.xb, hiR);
                if (r - l < 2.0f) continue;
                ImGui::SetCursorScreenPos(ImVec2(l, top.y));
                ImGui::PushID(bd.id);
                if (ImGui::InvisibleButton("##Band", ImVec2(r - l, strip), ImGuiButtonFlags_EnableNav)) ZoomToMoment(x, bd.i);
                ImGui::PopID();
                const bool hovered = ImGui::IsItemHovered();
                if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ApexUi::Tooltip(named ? "Zoom to this part of the day" : kMoments[bd.i].name);
                if (named)
                    DrawSmall(dl, ImVec2(bd.cx - bd.ts.x * 0.5f, top.y + (strip - bd.ts.y) * 0.5f - 1.0f * u),
                              U32(bd.i == bandPicked || hovered ? VioletTheme::kText : VioletTheme::kTextMuted), name);
                else if (hovered) dl->AddRectFilled(ImVec2(bd.xa, g.p.y), ImVec2(bd.xb, g.p.y + g.GH), U32(VioletTheme::kAccent, 0.08f));
                ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
            }
        if (zoomed) {
            ImGui::SetCursorScreenPos(ImVec2(top.x + g.W - ww, top.y + (strip - SmallSize()) * 0.5f - 1.0f * u));
            if (Link("##Whole", whole)) ViewTo(0.0f, 24.0f, true), g_sv.zoomMoment = -1;
        }
    }

    // the columns of the line (two pixels apart) read off the table, and the scale: the brightest in view, frozen while
    // a point's brightness is dragged
    const float span = g_sv.v1 - g_sv.v0;
    const int cols = std::max(16, static_cast<int>(g.pw / 2.0f));
    static std::vector<float> cur, sty;
    cur.resize(static_cast<size_t>(cols + 1)), sty.resize(static_cast<size_t>(cols + 1));
    std::vector<Row> rows = RowsOf(*t, x, g_sv.v0, g_sv.v1);
    const auto sample = [&] {
        float top = 1e-3f;
        for (int i = 0; i <= cols; i++) {
            const float h = g_sv.v0 + span * static_cast<float>(i) / static_cast<float>(cols);
            cur[static_cast<size_t>(i)] = TableAt(t->cur, h), sty[static_cast<size_t>(i)] = TableAt(t->sty, h);
            top = std::max({top, cur[static_cast<size_t>(i)], sty[static_cast<size_t>(i)]});
        }
        for (const Row& r : rows) top = std::max(top, Luma(t->pts[r.i].rgba));
        g.yMax = g_sv.drag == 1 && g_sv.moveY ? g_sv.pressMax : top * 1.15f;
    };
    sample();

    const float reach = ApexUi::Px(ApexUi::kSpace2); // (a point at the view's end is taken by either half)
    ImGui::SetCursorScreenPos(ImVec2(g.p.x - reach, g.p.y));
    const bool pressed = ImGui::InvisibleButton("##Graph", ImVec2(g.W + 2.0f * reach, g.GH), ImGuiButtonFlags_EnableNav);
    const ImGuiID gid = ImGui::GetItemID();
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // (the wheel zooms the graph, not the page)
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive(), focused = ImGui::IsItemFocused();
    const bool navKeys = focused && ImGui::GetCurrentContext()->NavCursorVisible;
    const ImVec2 mouse = io.MousePos;
    const auto pointPos = [&](const Row& r) { return ImVec2(g.XOf(r.clock), g.YOf(Luma(t->pts[r.i].rgba))); };
    const auto pointUnder = [&] {
        int hit = -1;
        float best = 10.0f * u;
        for (const Row& r : rows) {
            const ImVec2 q = pointPos(r);
            if (const float d = std::hypot(q.x - mouse.x, q.y - mouse.y); d < best) best = d, hit = static_cast<int>(r.i);
        }
        return hit;
    };
    const auto reread = [&] {
        refresh();
        rows = RowsOf(*t, x, g_sv.v0, g_sv.v1);
        sample();
    };
    const auto select = [&](float c) { // (the list shows its row)
        g_sv.picked = c, g_sv.timeAt = -1.0f, g_sv.scrollList = true;
        sel = NearPoint(t->pts, c, 1e-3f);
    };
    const char* weatherName = I18n::Tr(kHourWeather[g_sv.weather]);
    // a point at a clock hour, keeping the curve's look (no jump); one is there already: that one is picked
    const auto addAt = [&](float clock) {
        const float c = CurveTimeOf(WrapHour(clock), x.rise, x.set);
        if (const int n = NearPoint(t->pts, c); n >= 0) return select(t->pts[static_cast<size_t>(n)].t);
        if (c < 0.0f || !KeepHour(st.edits, x, x.Slots(), c)) return;
        put = true;
        reread();
        select(c);
        Say(x, I18n::Trf("Hour added at {} \xC2\xB7 {}", ClockText(ClockOf(c, x.rise, x.set)), weatherName));
    };
    const auto moveBy = [&](float hours) {
        if (sel < 0) return;
        const float was = g_sv.picked, hour = WrapHour(ClockOf(was, x.rise, x.set) + hours), c = MoveHour(st.edits, x, x.Slots(), was, hour);
        put = true;
        reread();
        select(c);
        SayMoved(x, hour, was, c);
    };
    // brightness against the style's at the point's hour, in percent steps
    const auto brightBy = [&](float step) {
        if (sel < 0) return;
        const Key& k = t->pts[static_cast<size_t>(sel)];
        const float now = PercentOf(*t, x, k), want = std::clamp(now + step, 0.0f, 1600.0f), styleLum = TableAt(t->sty, ClockOf(k.t, x.rise, x.set));
        ScaleHour(st.edits, x, x.Slots(), g_sv.picked, now > 1e-3f ? want / now : 1.0f, want / 100.0f * styleLum);
        put = true;
        reread();
        SayPart(x, g_sv.picked);
    };
    const auto removeSel = [&] {
        if (sel < 0 || t->pts.size() <= 2) return;
        const float next = NeighbourOf(t->pts, x.rise, x.set, g_sv.picked); // (picked next)
        if (!RemoveHour(st.edits, x, x.Slots(), g_sv.picked)) return;
        put = true;
        reread();
        if (next >= 0.0f) select(next);
        else g_sv.picked = -1.0f, sel = -1;
        Say(x, I18n::Trf("Hour removed \xC2\xB7 {}", weatherName));
    };

    // the mouse: a point drags (time across, brightness up and down), a double-click on it opens its colour; elsewhere a
    // double-click adds a point, a drag pans a zoomed view, a click lets the point go; the wheel zooms around the cursor
    const int over = (hovered || active) && g_sv.drag == 0 ? pointUnder() : -1;
    g_sv.graphHover = over >= 0 ? t->pts[static_cast<size_t>(over)].t : -1.0f; // (its row lights)
    if (ImGui::IsItemActivated() && io.MouseClicked[ImGuiMouseButton_Left]) {
        const bool twice = io.MouseClickedCount[ImGuiMouseButton_Left] >= 2;
        if (over >= 0) {
            select(t->pts[static_cast<size_t>(over)].t);
            if (twice) g_sv.openColour = true;
            else {
                g_sv.drag = 1, g_sv.moveX = g_sv.moveY = g_sv.moved = g_sv.scaled = false, g_sv.press = mouse;
                g_sv.pressLum = Luma(t->pts[static_cast<size_t>(over)].rgba), g_sv.pressMax = g.yMax;
                g_sv.pressMark = g_history.Here(), g_sv.pressState = st;
            }
        } else if (twice) addAt(std::round(g.HourAt(mouse.x) / kSnap) * kSnap);
        else {
            g_sv.picked = -1.0f, sel = -1;
            if (Zoomed()) g_sv.drag = 2, g_sv.press = mouse, g_sv.pressV0 = g_sv.v0;
        }
    }
    // (the keyboard nav's Esc would let go of the graph before this runs: a drag owns Esc until it is let go)
    if (g_sv.drag == 1) ImGui::SetKeyOwner(ImGuiKey_Escape, gid, ImGuiInputFlags_LockUntilRelease);
    if (active && g_sv.drag == 1 && sel >= 0) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, ImGuiInputFlags_None, gid)) { // the drag put back, as if it never happened (no undo step)
            st = g_sv.pressState;
            PutBackDrag(g_sv.pressState, std::move(g_sv.pressMark));
            put = false;
            g_sv.drag = 0;
            ImGui::ClearActiveID();
            reread();
        } else {
            const float dx = mouse.x - g_sv.press.x, dy = mouse.y - g_sv.press.y;
            g_sv.moveX = g_sv.moveX || std::fabs(dx) > 4.0f * u, g_sv.moveY = g_sv.moveY || std::fabs(dy) > 4.0f * u;
            // (the table read again once, after both: a move keeps the point's index and colour)
            bool edited = false;
            if (g_sv.moveX) {
                const float step = io.KeyShift ? 1.0f / 60.0f : kSnap;
                const float h = std::round(g.HourAt(mouse.x) / step) * step;
                if (HourGap(ClockOf(g_sv.picked, x.rise, x.set), h) > 1e-4f) {
                    g_sv.picked = MoveHour(st.edits, x, x.Slots(), g_sv.picked, WrapHour(h));
                    put = edited = g_sv.moved = true;
                }
            }
            if (g_sv.moveY && sel >= 0) {
                const float want = std::max(0.0f, g_sv.pressLum - dy / (g.plotB - g.plotT) * g_sv.pressMax), now = Luma(t->pts[static_cast<size_t>(sel)].rgba);
                if (std::fabs(want - now) > 1e-5f) {
                    ScaleHour(st.edits, x, x.Slots(), g_sv.picked, now > 1e-5f ? want / now : 1.0f, want);
                    put = edited = g_sv.scaled = true;
                }
            }
            if (edited) reread(), select(g_sv.picked);
        }
    }
    if (active && g_sv.drag == 2) {
        const float a = g_sv.pressV0 - (mouse.x - g_sv.press.x) / g.pw * span;
        ViewTo(a, a + span, false);
        g_sv.zoomMoment = -1;
        rows = RowsOf(*t, x, g_sv.v0, g_sv.v1);
        sample();
    }
    if (!active) {
        // (a drag is told once let go, as a slider's: Esc in it leaves an earlier change its toast)
        if (g_sv.drag == 1 && g_sv.scaled) SayPart(x, g_sv.picked, "SkyHourBright");
        else if (g_sv.drag == 1 && g_sv.moved) Say(x, I18n::Trf("Hour moved \xC2\xB7 {}", weatherName), "SkyHourMove");
        g_sv.drag = 0, g_sv.moveX = g_sv.moveY = false;
    }
    if (hovered && io.MouseWheel != 0.0f && g_sv.drag == 0) {
        const float want = std::clamp((g_sv.animAt >= 0.0 ? g_sv.to1 - g_sv.to0 : span) * std::pow(0.8f, io.MouseWheel), 1.0f, 24.0f);
        const float at = g.HourAt(mouse.x), frac = std::clamp((mouse.x - g.px0) / g.pw, 0.0f, 1.0f);
        ViewTo(at - frac * want, at - frac * want + want, true);
        g_sv.zoomMoment = -1;
    }
    // the keys: Left and Right pick the next point (the view follows), Shift moves it 5 minutes (Ctrl one), Up and Down its
    // brightness (Shift 10), Delete, Insert, Enter its colour; Esc lets it go (SkyLight::HoursBack)
    if (focused && g_sv.drag == 0) {
        for (ImGuiKey k : {ImGuiKey_Insert, ImGuiKey_KeypadAdd}) ImGui::SetKeyOwner(k, gid);
        if (!t->pts.empty())
            for (ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow}) ImGui::SetKeyOwner(k, gid);
        if (sel >= 0)
            for (ImGuiKey k : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Delete}) ImGui::SetKeyOwner(k, gid);
        const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, gid), right = ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, gid);
        if ((left || right) && sel >= 0 && (io.KeyShift || io.KeyCtrl)) moveBy((right ? 1.0f : -1.0f) * (io.KeyCtrl ? 1.0f / 60.0f : kSnap));
        else if ((left || right) && !t->pts.empty()) {
            const std::vector<Row> all = RowsOf(*t, x, g_sv.v0, g_sv.v0 + 24.0f - 1e-3f);
            if (!all.empty()) {
                int k = -1;
                for (int i = 0; i < static_cast<int>(all.size()); i++)
                    if (static_cast<int>(all[static_cast<size_t>(i)].i) == sel) k = i;
                const int n = static_cast<int>(all.size());
                k = k < 0 ? (right ? 0 : n - 1) : (k + (right ? 1 : -1) + n) % n;
                const Row& r = all[static_cast<size_t>(k)];
                select(t->pts[r.i].t);
                g_sv.scrollList = true;
                if (r.clock < g_sv.v0 || r.clock > g_sv.v1) ViewTo(r.clock - 0.5f * span, r.clock + 0.5f * span, true), g_sv.zoomMoment = -1;
            }
        }
        const float big = io.KeyShift ? 10.0f : 1.0f;
        if (sel >= 0 && ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, gid)) brightBy(big);
        if (sel >= 0 && ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, gid)) brightBy(-big);
        if (sel >= 0 && ImGui::IsKeyPressed(ImGuiKey_Delete, ImGuiInputFlags_None, gid)) removeSel();
        if (ImGui::IsKeyPressed(ImGuiKey_Insert, ImGuiInputFlags_None, gid) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, ImGuiInputFlags_None, gid)) {
            std::vector<float> clocks;
            for (const Row& r : rows) clocks.push_back(r.clock);
            addAt(LargestGap(clocks, g_sv.v0, g_sv.v1));
        }
        if (pressed && !io.MouseReleased[ImGuiMouseButton_Left] && sel >= 0) g_sv.openColour = true; // (Enter or Space)
    }
    static constexpr const char* kKeys = "Double-click: add a point, or open a point's color \xC2\xB7 Wheel: zoom \xC2\xB7 Drag: move\n"
                                         "Left, Right: pick \xC2\xB7 with Shift or Ctrl: move \xC2\xB7 Up, Down: brightness\n"
                                         "Delete: remove \xC2\xB7 Insert: add \xC2\xB7 Enter: color \xC2\xB7 Esc: let go";
    // (under the card, never over the graph)
    if ((hovered && !active && over < 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_Stationary)) || (navKeys && !active)) {
        ImGui::SetNextWindowPos(ImVec2(g.p.x, g.p.y + g.GH + SmallSize() + 24.0f * u));
        ApexUi::PlaceTooltip();
        if (ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(g.W - 2.0f * ImGui::GetStyle().WindowPadding.x);
            ImGui::TextUnformatted(I18n::Tr(kKeys));
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    if ((hovered && over >= 0) || (active && g_sv.drag == 1)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // ---- the drawing ----
    const auto xi = [&](int i) { return g.px0 + g.pw * static_cast<float>(i) / static_cast<float>(cols); };
    // (one-pixel rects, not lines: a 1 px line is drawn from a texture and its brightness can vary along it)
    const auto hair = [&](float hx, ImU32 c) { dl->AddRectFilled(ImVec2(std::round(hx), g.p.y), ImVec2(std::round(hx) + 1.0f, g.p.y + g.GH), c); };
    if (x.now >= 0.0f)
        if (float n; InView(g_sv.v0, g_sv.v1, x.now, n)) hair(g.XOf(n), U32(VioletTheme::kTextFaint));
    const bool cursor = hovered && !active && over < 0 && mouse.x >= g.px0 && mouse.x <= g.px0 + g.pw;
    if (cursor) hair(mouse.x, U32(VioletTheme::kInputBorderHover));
    DrawSmall(dl, ImVec2(g.p.x + ApexUi::Px(ApexUi::kSpace2), g.p.y + ApexUi::Px(ApexUi::kSpace1)), U32(VioletTheme::kTextMuted), I18n::Tr("Brightness")); // what the height is
    // the style's, dashed amber, only where the line left it (else its dashes fray the line's edge)
    const auto leaves = [&](int i) { return std::fabs(g.YOf(cur[static_cast<size_t>(i)]) - g.YOf(sty[static_cast<size_t>(i)])) > 2.0f * u; };
    for (int i = 0; i < cols; i++)
        if (i % 3 != 2 && leaves(i) && leaves(i + 1))
            dl->AddLine(ImVec2(xi(i), g.YOf(sty[static_cast<size_t>(i)])), ImVec2(xi(i + 1), g.YOf(sty[static_cast<size_t>(i + 1)])), U32(VioletTheme::kWarning, 0.75f), 1.5f * u);
    // the line (joined), the one before a part or weather switch fading out under it
    float fadeIn = 1.0f;
    if (g_sv.fadeAt >= 0.0) {
        const float k = static_cast<float>((ImGui::GetTime() - g_sv.fadeAt) / VioletTheme::kMotionFast);
        if (k >= 1.0f || g_sv.fade.size() != static_cast<size_t>(cols + 1)) g_sv.fadeAt = -1.0;
        else {
            static std::vector<ImVec2> old;
            old.resize(g_sv.fade.size());
            for (int i = 0; i <= cols; i++) old[static_cast<size_t>(i)] = ImVec2(xi(i), g.p.y + g_sv.fade[static_cast<size_t>(i)]);
            dl->AddPolyline(old.data(), cols + 1, U32(VioletTheme::kAccentText, 1.0f - k), ImDrawFlags_None, 2.0f * u);
            fadeIn = k;
        }
    }
    {
        static std::vector<ImVec2> line;
        line.resize(static_cast<size_t>(cols + 1));
        g_sv.line.resize(static_cast<size_t>(cols + 1));
        for (int i = 0; i <= cols; i++) {
            const float y = g.YOf(cur[static_cast<size_t>(i)]);
            line[static_cast<size_t>(i)] = ImVec2(xi(i), y), g_sv.line[static_cast<size_t>(i)] = y - g.p.y;
        }
        dl->AddPolyline(line.data(), cols + 1, U32(VioletTheme::kAccentText, fadeIn), ImDrawFlags_None, 2.0f * u);
    }
    // the points: all of them when few are in view, else small muted ones, whole near the cursor; the one under the mouse
    // grows; the selected one larger, in the accent
    const ImU32 card = U32(VioletTheme::kCardBg);
    // (near the cursor on a dense curve, a dot too close to the last one drawn is left out; the one pointed at and the
    // ringed one come last, on top)
    const bool allDots = rows.size() <= 12;
    for (const bool front : {false, true}) {
        float lastX = -FLT_MAX;
        for (const Row& r : rows) {
            if (static_cast<int>(r.i) == sel) continue;
            const ImVec2 q = pointPos(r);
            const bool ringed = std::fabs(t->pts[r.i].t - g_sv.listHover) < 1e-3f; // (its row is hovered)
            if ((static_cast<int>(r.i) == over || ringed) != front) continue;
            if (!allDots && !ringed && !(hovered && std::fabs(q.x - mouse.x) < 24.0f * u)) continue;
            const float rr = (front ? 6.0f : 4.5f) * u;
            if (!allDots && !front && q.x - lastX < 2.0f * rr + 2.0f * u) continue;
            lastX = q.x;
            dl->AddCircleFilled(q, rr, card);
            dl->AddCircle(q, rr, t->changed[r.i] ? U32(VioletTheme::kAccentText) : U32(VioletTheme::kText), 0, 1.5f * u);
        }
    }
    for (const Row& r : rows)
        if (static_cast<int>(r.i) == sel) {
            const ImVec2 q = pointPos(r);
            dl->AddCircleFilled(q, 7.0f * u, U32(VioletTheme::kAccent));
            dl->AddCircle(q, 7.0f * u, U32(VioletTheme::kText), 0, 1.5f * u);
        }
    // a chip: the hour and brightness under the cursor (and its colour), or of the point dragged, pointed at or picked with
    // the keys; beside it, flipped near the edges, never over the point
    {
        int chipPoint = -1;
        if (active && g_sv.drag == 1) chipPoint = sel;
        else if (over >= 0) chipPoint = over;
        else if (navKeys) chipPoint = sel;
        std::string text;
        ImVec2 at(-FLT_MAX, 0.0f);
        ImU32 colour = 0;
        if (chipPoint >= 0) {
            const Key& k = t->pts[static_cast<size_t>(chipPoint)];
            for (const Row& r : rows)
                if (static_cast<int>(r.i) == chipPoint) at = pointPos(r);
            text = std::format("{} \xC2\xB7 {:.0f}%", ClockText(ClockOf(k.t, x.rise, x.set)), PercentOf(*t, x, k));
            colour = HourColour(k.rgba);
        } else if (cursor) {
            const float h = std::round(g.HourAt(mouse.x) / kSnap) * kSnap, s = TableAt(t->sty, h), c = TableAt(t->cur, h);
            at = ImVec2(mouse.x, g.YOf(c));
            text = std::format("{} \xC2\xB7 {:.0f}%", ClockText(h), s > 1e-4f ? c / s * 100.0f : 100.0f);
            colour = t->col[std::min(static_cast<int>(WrapHour(h) / 24.0f * kTableN + 0.5f), kTableN)];
        }
        if (!text.empty() && at.x > -FLT_MAX) {
            const ImVec2 cs = ChipSize(text);
            const float off = 12.0f * u;
            float cx = at.x + off, cy = at.y - off - cs.y;
            if (cx + cs.x > g.p.x + g.W) cx = at.x - off - cs.x;
            if (cy < g.p.y) cy = at.y + off;
            cx = std::clamp(cx, g.p.x, g.p.x + g.W - cs.x), cy = std::clamp(cy, g.p.y, g.p.y + g.GH - cs.y);
            DrawChip(dl, ImVec2(std::round(cx), std::round(cy)), text, colour);
        }
    }
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, gid);
    // under it: the part's colour over the hours shown (gradient pieces, round ends), then the hours
    {
        const float by = g.p.y + g.GH + ApexUi::Px(ApexUi::kSpace1), bh = ApexUi::Px(8.0f), r = bh * 0.5f;
        const int n = std::clamp(static_cast<int>(g.W / (3.0f * u)), 8, 96);
        const auto colourAt = [&](float h) { return t->col[std::min(static_cast<int>(WrapHour(h) / 24.0f * kTableN + 0.5f), kTableN)]; };
        const float bx0 = g.p.x + r, bx1 = g.p.x + g.W - r;
        dl->AddRectFilled(ImVec2(g.p.x, by), ImVec2(bx0 + 1.0f, by + bh), colourAt(g.HourAt(bx0)), r, ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(bx1 - 1.0f, by), ImVec2(g.p.x + g.W, by + bh), colourAt(g.HourAt(bx1)), r, ImDrawFlags_RoundCornersRight);
        for (int i = 0; i < n; i++) {
            const float xa = bx0 + (bx1 - bx0) * static_cast<float>(i) / static_cast<float>(n), xb = bx0 + (bx1 - bx0) * static_cast<float>(i + 1) / static_cast<float>(n);
            const ImU32 ca = colourAt(g.HourAt(xa)), cb = colourAt(g.HourAt(xb));
            dl->AddRectFilledMultiColor(ImVec2(xa, by), ImVec2(xb, by + bh), ca, cb, cb, ca);
        }
        const float ly = by + bh + ApexUi::Px(ApexUi::kSpace1);
        // whole hours far enough apart to read; the ends start and finish at the band's edges
        const float labelW = SmallText("00:00").x + ApexUi::kSpace4 * u;
        int step = 1;
        while (step < 12 && g.pw / span * static_cast<float>(step) < labelW) step = step < 3 ? step + 1 : step * 2;
        float last = -FLT_MAX;
        for (int h = static_cast<int>(std::ceil(g_sv.v0)); h <= static_cast<int>(std::floor(g_sv.v1)); h++) {
            if (((h % step) + step) % step) continue;
            char text[8];
            std::snprintf(text, sizeof text, "%d:00", ((h % 24) + 24) % 24);
            const float tw = SmallText(text).x;
            const float tx = std::clamp(g.XOf(static_cast<float>(h)) - tw * 0.5f, g.p.x, g.p.x + g.W - tw);
            if (tx < last + ApexUi::kSpace2 * u) continue;
            DrawSmall(dl, ImVec2(tx, ly), U32(VioletTheme::kTextMuted), text);
            last = tx + tw;
        }
        Advance(ImVec2(g.p.x, g.p.y + g.GH), g.W, ly + SmallSize() - (g.p.y + g.GH));
    }
}

// The time field's Up and Down: 5 minutes later or earlier, applied at once
int TimeKeys(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory) return 0;
    float h = ParseClock(d->Buf);
    if (h < 0.0f) h = *static_cast<const float*>(d->UserData);
    h = WrapHour(std::round(h / kSnap) * kSnap + (d->EventKey == ImGuiKey_UpArrow ? kSnap : -kSnap));
    const std::string s = ClockText(h);
    d->DeleteChars(0, d->BufTextLen);
    d->InsertChars(0, s.c_str());
    d->SelectAll();
    g_sv.timeStep = 1;
    return 0;
}

// ---- The points in view, in time order, one row each: the changed dot, its hour, its colour (the shared colour field), its
// moment of the day, its brightness against the style's and remove, in fixed columns. The selected row (the graph's point)
// has the accent fill; a row hovered rings its point on the graph and a point hovered lights its row. Eight rows, then the
// list scrolls; points outside a zoomed view are counted on a muted link that zooms out ----
// An ImGui field in the look of ApexUi::NameField (which takes no callback): draw draws it
template <typename F> bool FieldLook(const char* id, F&& draw) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool typing = ImGui::GetActiveID() == ImGui::GetID(id);
    if (typing) ImGui::PushStyleColor(ImGuiCol_NavCursor, 0); // (its own edge says it has the keyboard)
    ImGui::PushStyleColor(ImGuiCol_FrameBg, VioletTheme::Col(ApexUi::RestFill()));
    const bool result = draw();
    ImGui::PopStyleColor(typing ? 2 : 1);
    ApexUi::FieldEdge(ImGui::GetWindowDrawList(), p, ImGui::GetItemRectMax(), ImGui::GetItemID(), ImGui::IsItemHovered(), ImGui::IsItemActive());
    return result;
}
// The rows' columns (pixels): what stands left of the hour (the changed dot in it), the row from the hour to its end, the
// fields' width, and the room of the moment's name (0: not shown, a narrow window has none for the longest)
constexpr float kSwatchW = 44.0f, kSwatchH = 28.0f;     // units
constexpr float kRowReach = 3.0f;                       // how far a row's fill reaches over and under its fields (units)
struct PointColumns {
    float lead = 0.0f, rowW = 0.0f, rowH = 0.0f, field = 0.0f, name = 0.0f;
};
PointColumns ColumnsOf(float lead, float rowW, float rowH) {
    const float u = ApexUi::Unit(), gap = ApexUi::Px(ApexUi::kSpace2);
    PointColumns c{lead, rowW, rowH, ApexUi::Px(rowW < 300.0f * u ? 56.0f : 64.0f)};
    float longest = 0.0f;
    for (const Moment& m : kMoments) longest = std::max(longest, SmallText(I18n::Tr(m.name)).x);
    const float room = rowW - 2.0f * c.field - ApexUi::Px(kSwatchW) - rowH - 3.0f * gap - ApexUi::Px(ApexUi::kSpace3);
    if (room >= longest + (lead > 0.0f ? 0.0f : gap + 6.0f * u)) c.name = room; // (and the changed dot after it)
    return c;
}
void PointRow(HourCtx& x, StyleSetting::State& st, bool& put, const DayTable& t, const Row& r, const PointColumns& col) {
    const float u = ApexUi::Unit(), rowW = col.rowW, rowH = col.rowH, fieldW = col.field, gap = ApexUi::Px(ApexUi::kSpace2);
    const Key k = t.pts[r.i];
    const float clock = ClockOf(k.t, x.rise, x.set);
    const char* weatherName = I18n::Tr(kHourWeather[g_sv.weather]);
    const bool selected = std::fabs(k.t - g_sv.picked) < 1e-3f;
    ImGui::PushID(static_cast<int>(r.i)); // (the point's, not the row's place: a time stepped past midnight keeps its field)
    ImGui::SetCursorPosX(ImGui::GetCursorStartPos().x + col.lead);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float reach = ApexUi::Px(kRowReach);
    const ImVec2 a(p.x - col.lead, p.y - reach), b(p.x + rowW, p.y + rowH + reach);
    // the row's own target under its fields: a click on its gaps picks the point
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("##Row", ImVec2(rowW, rowH))) g_sv.picked = k.t, g_sv.timeAt = -1.0f;
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    const bool lit = selected || std::fabs(k.t - g_sv.graphHover) < 1e-3f;
    if (selected) dl->AddRectFilled(a, b, U32(VioletTheme::kAccentSoft), VioletTheme::kRadiusControl * u);
    else if (lit || hovered) dl->AddRectFilled(a, b, U32(VioletTheme::kText, ApexUi::kHoverAlpha), VioletTheme::kRadiusControl * u);
    // changed from the style's: the small dot before the hour, on the line of the cards' icons (without that column: after the moment)
    const auto changedDot = [&](float atX) { if (t.changed[r.i]) dl->AddCircleFilled(ImVec2(atX, p.y + rowH * 0.5f), 3.0f * u, U32(VioletTheme::kAccentText)); };
    if (col.lead > 0.0f) changedDot(p.x - col.lead + ApexUi::Px(ApexUi::kRowIconBox) * 0.5f);
    float x0 = p.x;
    // the hour: typed ("18:24", "1824", "18.24"), Up and Down 5 minutes; a time that can't be read puts the old one back
    ImGui::SetCursorScreenPos(ImVec2(x0, p.y));
    {
        const bool editing = g_sv.timeAt >= 0.0f && std::fabs(g_sv.timeAt - k.t) < 1e-3f;
        char shown[16];
        std::snprintf(shown, sizeof shown, "%s", ClockText(clock).c_str());
        char* buf = editing ? g_sv.time : shown;
        ImGui::SetNextItemWidth(fieldW);
        g_sv.timeStep = 0;
        float base = clock;
        const bool enter = FieldLook("##Time", [&] {
            return ImGui::InputText("##Time", buf, sizeof shown, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackHistory, TimeKeys, &base);
        });
        hovered = hovered || ImGui::IsItemHovered();
        ApexUi::Tooltip("The point's hour: 18:24, 1824 or 18.24; Up and Down move it 5 minutes");
        if (ImGui::IsItemActivated()) {
            g_sv.timeAt = k.t, g_sv.picked = k.t;
            if (!editing) std::snprintf(g_sv.time, sizeof g_sv.time, "%s", buf);
        }
        if ((enter || g_sv.timeStep || ImGui::IsItemDeactivatedAfterEdit()) && g_sv.timeAt >= 0.0f && std::fabs(g_sv.timeAt - k.t) < 1e-3f) {
            if (const float h = ParseClock(g_sv.time); h >= 0.0f && HourGap(h, clock) > 1e-4f) {
                const float c = MoveHour(st.edits, x, x.Slots(), k.t, h);
                g_sv.picked = c;
                if (g_sv.timeStep) g_sv.timeAt = c;
                put = true;
                SayMoved(x, h, k.t, c);
            }
            if (!g_sv.timeStep) g_sv.timeAt = -1.0f;
        }
        if (ImGui::IsItemDeactivated()) g_sv.timeAt = -1.0f;
    }
    x0 += fieldW + gap;
    // the colour: the shared colour field's popover (hue, strength and brightness; R, G and B under Exact)
    {
        float rgb[3], def[4] = {};
        std::copy(k.rgba, k.rgba + 3, rgb);
        if (t.skeys.size() >= 2) EvalKeys(t.skeys.data(), t.skeys.data() + t.skeys.size(), k.t, def);
        ApexUi::ColorFieldSpec spec;
        spec.kind = ApexUi::ColorKind::Surface;
        spec.def = def;
        spec.style = def;
        spec.maxValue = t.maxValue;
        for (float& v : rgb) v = std::clamp(v, 0.0f, spec.maxValue);
        const ImVec2 swatch(ApexUi::Px(kSwatchW), ApexUi::Px(kSwatchH));
        ImGui::SetCursorScreenPos(ImVec2(x0, p.y + std::round((rowH - swatch.y) * 0.5f)));
        if (selected && std::exchange(g_sv.openColour, false)) ApexUi::OpenNextColorBar();
        const std::string title = std::string(I18n::Tr(x.part->name)) + " \xC2\xB7 " + ClockText(clock);
        const bool picked = ApexUi::ColorBar(title.c_str(), swatch, rgb, spec);
        if (picked && ApexUi::DragCalledOff()) { // Esc: the state before the drag, here (the next row's color forgets the Esc)
            SetState(st);
            st = g_self->Style()->Get();
        } else if (picked) {
            SetPartAt(st.edits, x, *x.part, k.t, rgb, std::memcmp(rgb, def, sizeof rgb) == 0);
            g_sv.picked = k.t;
            put = true;
        }
        hovered = hovered || ImGui::IsItemHovered();
        if (ImGui::IsItemActivated()) g_sv.picked = k.t;
    }
    // the moment of the day it is in
    float nameEnd = x0 + ApexUi::Px(kSwatchW);
    if (col.name > 0.0f) {
        const char* name = I18n::Tr(kMoments[MomentAt(k.t)].name);
        ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
        dl->AddText(ImVec2(x0 + ApexUi::Px(kSwatchW) + ApexUi::Px(ApexUi::kSpace3), ApexUi::LabelTextY(name, p.y + rowH * 0.5f)), U32(VioletTheme::kTextMuted), name);
        nameEnd += ApexUi::Px(ApexUi::kSpace3) + ImGui::CalcTextSize(name).x;
        ImGui::PopFont();
    }
    if (col.lead <= 0.0f) changedDot(nameEnd + ApexUi::Px(ApexUi::kSpace2) + 3.0f * u);
    x0 = p.x + rowW - rowH - gap - fieldW;
    // the brightness against the style's at that hour: dragged, or typed with a double-click
    {
        float pct = PercentOf(t, x, k);
        const float before = pct;
        ImGui::SetCursorScreenPos(ImVec2(x0, p.y));
        ImGui::SetNextItemWidth(fieldW);
        const bool moved = FieldLook("##Bright", [&] { return ApexUi::DragNumber("##Bright", &pct, 0.5f, 0.0f, 1600.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp); });
        if (moved && ApexUi::DragCalledOff()) { // Esc, as on the color above; its toast has nothing left to undo
            SetState(st);
            st = g_self->Style()->Get();
            ApexUi::WithdrawChange("SkyHourBright");
        } else if (moved && std::fabs(pct - before) > 1e-3f) {
            ScaleHour(st.edits, x, x.Slots(), k.t, before > 1e-3f ? pct / before : 1.0f, pct / 100.0f * TableAt(t.sty, clock));
            put = true;
            SayPart(x, k.t, "SkyHourBright");
        }
        if (ImGui::IsItemActivated()) g_sv.picked = k.t;
        hovered = hovered || ImGui::IsItemHovered();
        ApexUi::Tooltip("Brightness against the style's at this hour: drag, or double-click to type");
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x + rowW - rowH, p.y));
    ImGui::BeginDisabled(t.pts.size() <= 2);
    if (ApexUi::IconButton("##Remove", IconId::X, t.pts.size() <= 2 ? "A curve needs two hours" : "Remove this point", false, rowH / u)) {
        const float next = NeighbourOf(t.pts, x.rise, x.set, k.t);
        if (RemoveHour(st.edits, x, x.Slots(), k.t)) {
            if (selected || g_sv.picked < 0.0f) g_sv.picked = next;
            put = true;
            Say(x, I18n::Trf("Hour removed \xC2\xB7 {}", weatherName));
        }
    }
    ImGui::EndDisabled();
    hovered = hovered || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (hovered) g_sv.listHover = k.t;
    ImGui::PopID();
    Advance(ImVec2(p.x, p.y), rowW, rowH);
}

float PointsLead() {
    const float words = ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x;
    return ImGui::GetContentRegionAvail().x < 264.0f * ApexUi::Unit() ? 0.0f : words;
}
void PointList(HourCtx& x, StyleSetting::State& st, bool& put) {
    const DayTable& t = Table(x, st.edits);
    const std::vector<Row> rows = RowsOf(t, x, g_sv.v0, g_sv.v1);
    g_sv.listHover = -1.0f;
    if (g_sv.picked >= 0.0f && NearPoint(t.pts, g_sv.picked, 1e-3f) < 0) g_sv.picked = -1.0f;
    if (g_sv.picked < 0.0f) g_sv.openColour = false;
    // (in a card under a header: the rows' fields on its words' column, nearer the edge where the card is narrow)
    const float startX = ImGui::GetCursorStartPos().x, W = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - startX;
    const float lead = PointsLead(), rowH = ImGui::GetFrameHeight(), step = rowH + ApexUi::Px(ApexUi::kSpace2);
    const PointColumns col = ColumnsOf(lead, W - lead, rowH);
    const int shown = std::min<int>(static_cast<int>(rows.size()), 8);
    const float reach = ApexUi::Px(kRowReach);
    const float listH = shown > 0 ? static_cast<float>(shown) * step - ApexUi::Px(ApexUi::kSpace2) + 2.0f * reach : 0.0f;
    const bool scrolls = rows.size() > 8;
    // (the scrollbar stands in the card's padding, right of the rows)
    const float bar = scrolls ? ImGui::GetStyle().ScrollbarSize + ApexUi::Px(ApexUi::kSpace1 + ApexUi::kLineGap) : 0.0f;
    ImGui::SetCursorPos(ImVec2(startX, ImGui::GetCursorPosY() - reach));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, reach));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, ApexUi::Px(ApexUi::kSpace2)));
    if (shown > 0 && ImGui::BeginChild("##Points", ImVec2(W + bar, listH), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                       scrolls ? 0 : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        // only the rows in sight are drawn (the picked one always: its colour popover may be open)
        int sel = -1;
        for (size_t k = 0; k < rows.size(); k++)
            if (std::fabs(t.pts[rows[k].i].t - g_sv.picked) < 1e-3f) sel = static_cast<int>(k);
        // (ImGui clamps the target at the next frame's Begin with this frame's rows: the list's first frame scrolls too)
        if (sel >= 0 && std::exchange(g_sv.scrollList, false) && scrolls) ImGui::SetScrollY(std::max(0.0f, static_cast<float>(sel) * step - 0.5f * (listH - rowH)));
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(rows.size()), step);
        if (sel >= 0) clip.IncludeItemByIndex(sel);
        while (clip.Step())
            for (int k = clip.DisplayStart; k < clip.DisplayEnd; k++) PointRow(x, st, put, t, rows[static_cast<size_t>(k)], col);
    }
    if (shown > 0) ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - reach); // (what follows is spaced from the fields, not from the fill's reach)
    // the points the zoom leaves out: a link back to the whole day
    if (const size_t out = t.pts.size() - std::min(t.pts.size(), rows.size()); out > 0 && Zoomed()) {
        ApexUi::Gap(ApexUi::kSpace3);
        ImGui::SetCursorPosX(startX + lead);
        const std::string where = g_sv.zoomMoment >= 0 ? SkyLight::LowerInList(I18n::Tr(kMoments[g_sv.zoomMoment].name)) : std::string(I18n::Tr("this view"));
        const std::string text = out == 1 ? I18n::Trf("1 more outside {}", where) : I18n::Trf("{} more outside {}", out, where);
        if (Link("##Outside", text.c_str())) ViewTo(0.0f, 24.0f, true), g_sv.zoomMoment = -1;
    }
}

// ---- The card's last line: Add a point (in the largest gap of the hours shown) and Put back the style (this part, this
// weather; asked first: "Put back? No, Yes" for 4 s, then the toast's Undo), under it where both do not fit ----
void Footer(HourCtx& x, StyleSetting::State& st, bool& put) {
    ApexUi::Gap(ApexUi::kSpace4);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorStartPos().x + PointsLead(), gap = ApexUi::Px(ApexUi::kSpace2);
    ImGui::SetCursorPosX(left);
    const DayTable& t = Table(x, st.edits);
    std::vector<float> clocks;
    for (const Row& r : RowsOf(t, x, g_sv.v0, g_sv.v1)) clocks.push_back(r.clock);
    float c = CurveTimeOf(WrapHour(LargestGap(clocks, g_sv.v0, g_sv.v1)), x.rise, x.set);
    if (const int n = NearPoint(t.pts, c); n >= 0) c = NewPointTime(t.pts, static_cast<size_t>(n), t.wrap);
    ImGui::BeginDisabled(c < 0.0f);
    if (ApexUi::IconTextButton("Add a point", IconId::Plus, c < 0.0f ? "The points shown are too close for one more" : "Adds a point keeping the curve's look (or double-click the graph)") &&
        KeepHour(st.edits, x, x.Slots(), c)) {
        put = true;
        g_sv.picked = c, g_sv.scrollList = true;
        Say(x, I18n::Trf("Hour added at {} \xC2\xB7 {}", ClockText(ClockOf(c, x.rise, x.set)), I18n::Tr(kHourWeather[g_sv.weather])));
    }
    ImGui::EndDisabled();
    bool changed = false;
    for (int w : x.edit) changed = changed || PartChanged(st.edits, x.saved, *x.part, w);
    const double now = ImGui::GetTime();
    if (g_sv.confirmAt >= 0.0 && (now - g_sv.confirmAt > 4.0 || !changed)) g_sv.confirmAt = -1.0;
    const bool asking = g_sv.confirmAt >= 0.0;
    const char *back = "Put back the style", *ask = I18n::Tr("Put back?");
    const float askW = ImGui::CalcTextSize(ask).x + ApexUi::Px(ApexUi::kSpace3);
    const float w = asking ? askW + ApexUi::ButtonWidth("No", false) + gap + ApexUi::ButtonWidth("Yes", false) : ApexUi::ButtonWidth(back, true);
    if (left + ApexUi::ButtonWidth("Add a point", true) + gap + w <= right) ImGui::SameLine(right - w);
    else ApexUi::Gap(ApexUi::kSpace2), ImGui::SetCursorPosX(left);
    if (!asking) {
        ImGui::BeginDisabled(!changed);
        if (ApexUi::IconTextButton(back, IconId::Undo2, !changed ? "This part is as the style has it" : x.seasons ? "This part, in this weather, back to the style as saved" : "This part back to the style as saved")) g_sv.confirmAt = now;
        ImGui::EndDisabled();
        return;
    }
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, ApexUi::LabelTextY(ask, p.y + ImGui::GetFrameHeight() * 0.5f)), U32(VioletTheme::kTextMuted), ask);
    ImGui::SetCursorScreenPos(ImVec2(p.x + askW, p.y));
    if (ApexUi::TextButton("No")) g_sv.confirmAt = -1.0;
    ImGui::SameLine(0.0f, gap);
    if (ApexUi::TextButton("Yes")) { // (the page's main action is Save, under it)
        PutBackSlots(st.edits, x.saved, x.Slots(), x.edit);
        put = true;
        g_sv.confirmAt = -1.0;
        Say(x, I18n::Trf("{} put back \xC2\xB7 {}", I18n::Tr(x.part->name), WeatherWords(g_sv.weather)), "SkyPutBack");
    }
}

// ---- The ⋯ (in the title line): copy this part or one moment to other weathers (a small dialog), make a weather like
// Clear, put back this part in every weather, or everything by hour ----
std::string WeatherList(const bool* to, int except) {
    std::string out;
    for (int w = 0; w < 4; w++)
        if (to[w] && w != except) out += (out.empty() ? "" : ", ") + std::string(I18n::Tr(kHourWeather[w]));
    return out;
}
void StudioMenu(HourCtx& x, StyleSetting::State& st, bool& put) {
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    if (std::exchange(g_sv.menu, false)) ImGui::OpenPopup("StudioMenu");
    const int from = x.shown; // (Any: Clear's)
    if (ApexUi::BeginActionMenu("StudioMenu", I18n::Tr(x.part->name))) {
        if (x.seasons) {
            if (ApexUi::ActionMenuItem("Copy this part to other weathers\xE2\x80\xA6", IconId::Copy)) {
                g_sv.copy = 1;
                for (bool& b : g_sv.copyTo) b = false;
                ImGui::CloseCurrentPopup();
            }
            if (ApexUi::ActionMenuItem("Copy one moment to other weathers\xE2\x80\xA6", IconId::Copy)) {
                g_sv.copy = 2;
                for (bool& b : g_sv.copyTo) b = false;
                g_sv.copyMoment = g_sv.zoomMoment >= 0 ? g_sv.zoomMoment : g_sv.picked >= 0.0f ? MomentAt(g_sv.picked) : x.now >= 0.0f ? MomentAt(CurveTimeOf(x.now, x.rise, x.set)) : 3;
                ImGui::CloseCurrentPopup();
            }
            const int w = g_sv.weather;
            const std::string like = w > 0 && w < 4 ? I18n::Trf("Make {} like Clear", I18n::Tr(kHourWeather[w])) : std::string(I18n::Tr("Make a weather like Clear"));
            if (ApexUi::ActionMenuItem(like.c_str(), IconId::Copy, w > 0 && w < 4)) {
                bool to[4] = {};
                to[w] = true;
                CopyWeather(st.edits, x, 0, to, x.Slots());
                put = true;
                ApexUi::ReportChange(I18n::Trf("{} copied to {}", I18n::Tr(kHourWeather[0]), I18n::Tr(kHourWeather[w])).c_str());
                ImGui::CloseCurrentPopup();
            }
            ApexUi::MenuSeparator();
        }
        const std::string back = x.seasons ? std::string(I18n::Tr("Put back this part (every weather)")) : I18n::Trf("Put back {}", I18n::Tr(x.part->name));
        if (ApexUi::ActionMenuItem(back.c_str(), IconId::Undo2, PartChanged(st.edits, x.saved, *x.part, kAnyWeather))) {
            static constexpr int kAll[] = {0, 1, 2, 3};
            PutBackSlots(st.edits, x.saved, x.Slots(), kAll);
            put = true;
            Say(x, I18n::Trf("{} put back \xC2\xB7 {}", I18n::Tr(x.part->name), WeatherWords(kAnyWeather)), "SkyPutBack");
            ImGui::CloseCurrentPopup();
        }
        if (ApexUi::ActionMenuItem("Put back everything by hour", IconId::Undo2, st.edits.curves != x.saved.curves)) {
            PutBackAllHours(st.edits, x.saved);
            put = true;
            ApexUi::ReportChange("Every hour put back as saved", "SkyPutBack");
            ImGui::CloseCurrentPopup();
        }
        ApexUi::EndActionMenu();
    }
    // the copy dialog: the weathers to copy to, then Copy
    if (g_sv.copy && !ImGui::IsPopupOpen("##StudioCopy")) ImGui::OpenPopup("##StudioCopy");
    if (!ApexUi::BeginModal("##StudioCopy", ApexUi::kModalNarrow)) {
        g_sv.copy = 0;
        return;
    }
    if (!g_sv.copy) { // (the studio opened again on another part)
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const std::string title = g_sv.copy == 1 ? I18n::Trf("Copy {} to other weathers", I18n::Tr(x.part->name)) : std::string(I18n::Tr("Copy one moment to other weathers"));
    const std::string sub = I18n::Trf("From {}", I18n::Tr(kHourWeather[from]));
    const bool close = ApexUi::ModalHeader(IconId::Copy, title.c_str(), sub.c_str());
    ApexUi::SetChangeReporting(false); // (the dialog's choices are not settings)
    if (g_sv.copy == 2) {
        static const char* const kNames[] = {kMoments[0].name, kMoments[1].name, kMoments[2].name, kMoments[3].name, kMoments[4].name, kMoments[5].name};
        ApexUi::SelectRow("Moment", nullptr, "##CopyMoment", &g_sv.copyMoment, kNames, kMomentCount, 220.0f, ApexUi::kNoDefaultIndex, true);
        ApexUi::Gap(ApexUi::kSpace4);
    }
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, ApexUi::Px(ApexUi::kSpace2));
    const float words = ImGui::GetCursorStartPos().x + ApexUi::Px(ApexUi::kRowIconBox + ApexUi::kSpace3); // (on the header's and the row's words)
    for (int w = 0; w < 4; w++) {
        if (w == from) continue;
        ImGui::SetCursorPosX(words);
        ImGui::PushID(w); // (two weathers may share a name in some language)
        ApexUi::Checkbox(I18n::Tr(kHourWeather[w]), &g_sv.copyTo[w]);
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ApexUi::SetChangeReporting(true);
    bool any = false;
    for (int w = 0; w < 4; w++) any = any || (g_sv.copyTo[w] && w != from);
    const float copyW = ApexUi::ButtonWidth("Copy", true);
    const bool oneRow = ApexUi::ModalFooter(ApexUi::ButtonWidth("Cancel", false), copyW);
    if (ApexUi::TextButton("Cancel") || close) ImGui::CloseCurrentPopup(), g_sv.copy = 0;
    ApexUi::ModalLastAction(copyW, oneRow);
    ImGui::BeginDisabled(!any);
    if (ApexUi::IconTextButton("Copy", IconId::Copy, nullptr, ApexUi::ButtonKind::Primary) && any) {
        if (g_sv.copy == 1) CopyWeather(st.edits, x, from, g_sv.copyTo, x.Slots());
        else {
            float lo, hi;
            MomentRange(std::clamp(g_sv.copyMoment, 0, kMomentCount - 1), lo, hi);
            CopyMoment(st.edits, x, from, g_sv.copyTo, x.Slots(), lo, hi);
        }
        put = true;
        ApexUi::ReportChange(I18n::Trf("{} copied to {}", I18n::Tr(kHourWeather[from]), WeatherList(g_sv.copyTo, from)).c_str());
        ImGui::CloseCurrentPopup();
        g_sv.copy = 0;
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

int g_pendingZoom = -1;        // OpenStudio's moment: zoomed on the page's first frame (it needs the sun times)
bool g_pendingConfirm = false; // (the snapshot's view of Put back's question)
} // namespace

void SkyLight::OpenStudio(Page from, int part, int moment) {
    g_sv.from = from;
    g_sv.part = std::clamp(part, 0, static_cast<int>(StudioParts().size()) - 1);
    g_sv.weather = kAnyWeather;
    g_sv.picked = g_sv.wantHour = -1.0f;
    g_sv.confirmAt = -1.0, g_sv.fadeAt = -1.0, g_sv.drag = 0, g_sv.copy = 0, g_sv.timeAt = -1.0f, g_sv.menu = false;
    ViewTo(0.0f, 24.0f, false);
    g_sv.zoomMoment = -1;
    g_pendingZoom = moment;
    g_pageRequest = static_cast<int>(Page::Hours);
}
void SkyLight::ShowStudio(int part, int weather, int moment, float pickHour, int menu, bool confirm) {
    OpenStudio(g_sv.from, part, moment);
    g_pageRequest = -1;
    g_sv.weather = weather;
    g_sv.wantHour = pickHour >= 0.0f ? CurveTimeOf(pickHour, 6.0f, 18.0f) : -1.0f;
    g_sv.menu = menu == 1, g_sv.copy = menu >= 2 ? menu - 1 : 0;
    g_pendingConfirm = confirm;
}
void SkyLight::ShowPick(int weather, int part) { g_dayPick = weather, g_herePart = part; }
SkyLight::Page SkyLight::HoursFrom() { return g_sv.from; }
void SkyLight::OpenHoursMenu() { g_sv.menu = true; }
bool SkyLight::CancelRename() { return g_renaming.empty() ? false : (g_tileFocus = std::exchange(g_renaming, {}), true); }
bool SkyLight::HoursBack() {
    if (g_sv.drag) return true; // (the graph puts a drag back itself)
    if (g_sv.confirmAt >= 0.0) return g_sv.confirmAt = -1.0, true;
    if (g_sv.picked >= 0.0f) return g_sv.picked = -1.0f, true;
    return false;
}
bool SkyLight::PageHasStudio(Page page) { return page == Page::Sun || page == Page::SkyClouds || page == Page::Water || page == Page::Night; }
void SkyLight::OpenStudioFor(Page page) {
    // the page's first card with hourly parts: Sunlight, Horizon, Water; the night's light zoomed to the night
    OpenStudio(page, page == Page::SkyClouds ? 7 : page == Page::Water ? 17 : 0, page == Page::Night ? 0 : -1);
}
int SkyLight::StudioChangedParts() {
    if (!g_self) return 0;
    static SavedStamp stamp;
    static int n = 0;
    const StyleSetting::State cur = g_self->Style()->Get();
    if (stamp.Changed(cur.style)) n = ChangedParts(cur.edits, SavedEdits(cur.style));
    return n;
}

// The studio: a card with the part, the weather and the graph, then the card of its points
void SkyLight::DrawHoursPage() {
    if (!g_self) return;
    if (ApexUi::FilterActive()) return; // (the page is a picture; the search lists it among the pages)
    ImGui::PushID("SkyHours");
    HourCtx x = MakeCtx();
    if (g_pendingZoom >= 0) {
        ZoomToMoment(x, std::clamp(g_pendingZoom, 0, kMomentCount - 1));
        ViewTo(g_sv.to0, g_sv.to1, false);
        g_pendingZoom = -1;
    }
    if (std::exchange(g_pendingConfirm, false)) g_sv.confirmAt = ImGui::GetTime();
    StyleSetting::State st = x.cur;
    bool put = false;
    StudioMenu(x, st, put);
    if (ApexUi::BeginCard("##Graph")) {
        PartPicker(x);
        if (x.seasons) {
            ApexUi::Gap(ApexUi::kSpace4);
            WeatherTabs(x);
        }
        const Edits edits = st.edits;
        x = MakeCtx(); // (the part or the weather may have changed above)
        x.cur.edits = edits;
        if (Table(x, st.edits).ok) {
            ApexUi::Gap(ApexUi::kSpace3);
            GraphCard(x, st, put);
        } else ApexUi::IconNote(IconId::Info, "Load a save to see the game's colors");
    }
    ApexUi::EndCard();
    if (const DayTable& t = Table(x, st.edits); t.ok) {
        x.cur.edits = st.edits;
        if (ApexUi::BeginCard("##PointsCard")) {
            const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
            ApexUi::CardHeader(IconId::CircleDot, "Points", I18n::Trf("{} through the day", t.pts.size()).c_str(), nullptr, nullptr);
            ApexUi::CardDivider();
            PointList(x, st, put);
            Footer(x, st, put);
        }
        ApexUi::EndCard();
    }
    if (put) SetState(std::move(st));
    ImGui::PopID();
}

size_t SkyLight::HistoryDepth() { return g_history.Depth(); }
bool SkyLight::TakeHistoryMark(size_t& depthBefore) {
    if (!std::exchange(g_stepped, false)) return false;
    depthBefore = g_markDepth;
    return true;
}
bool SkyLight::Undo() {
    if (!g_self) return false;
    StyleSetting::State cur = g_self->Style()->Get();
    if (!g_history.Undo(cur)) return false;
    SetQuietly(std::move(cur));
    return true;
}
bool SkyLight::Redo() {
    if (!g_self) return false;
    StyleSetting::State cur = g_self->Style()->Get();
    if (!g_history.Redo(cur)) return false;
    SetQuietly(std::move(cur));
    return true;
}
void SkyLight::UndoTo(size_t depth) {
    while (g_history.Depth() > depth && Undo()) {
    }
    // a delete toast: the deletes that joined it made no step (the style in use stayed), its Undo brings them back too
    if (g_self && ApexUi::ChangeGroupOpen(kDeleteGroup)) {
        StyleSetting::State s = g_self->Style()->Get();
        std::erase_if(s.deleting, [](const std::string& id) { return std::find(g_deletedIds.begin(), g_deletedIds.end(), id) != g_deletedIds.end(); });
        SetState(std::move(s)); // (only the files waiting change: no step)
        g_deletedIds.clear();
    }
    // New style's toast: the file goes too, as a deleted one does
    if (g_self && !g_createdId.empty() && ApexUi::ChangeGroupOpen(g_createdGroup.c_str())) {
        StyleSetting::State s = g_self->Style()->Get();
        s.deleting.push_back(std::exchange(g_createdId, {}));
        SetState(std::move(s));
    }
}
bool SkyLight::HistoryKeys() {
    const ImGuiIO& io = ImGui::GetIO();
    // (not while Atmosphere is off, its pages greyed, nor under a menu, a popover or a dialog working on the state)
    if (io.WantTextInput || ImGui::GetActiveID() || !g_self || !g_self->IsEnabled() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) return false;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_Repeat)) return Undo();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_Repeat) || ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, ImGuiInputFlags_Repeat))
        return Redo();
    return false;
}
std::string SkyLight::WeatherSummary() {
    if (!g_self) return {};
    const SkyRows r;
    return WeatherLine(r);
}

APEX_REGISTER_FEATURE(SkyLightPatch,
                      {.displayName = "Atmosphere",
                       .description = "Gives the sky, the sun and the daylight the look of a lighting mod, or keeps the game's own. "
                                      "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Graphics",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"Curves: the calls of the key evaluator FUN_00C16DD0 in the 5-weather blend (0x00C170F0) and the "
                                            "cloud colours (0x00C1719F) go through a thunk that passes the Look's own keys for the slot "
                                            "(ECX - T) >> 4 = 1 + w*26 + s; empty slots and Game keep the game's curve.",
                                            "Loads: after the weather loader FUN_00C18880 (0x00D6D876, 0x00C6D7EB), SkyCommon FUN_00C128C0 "
                                            "(0x00C1609D, 0x00C6D828 when free) and LightingCommon 0x006C3080 (0x006C34D1) the Look's values are "
                                            "written and the game's kept; [Lighting<n>] for n >= 2 is left alone.",
                                            "Scripts' sunrise and sunset (0x00C6248B into world +0x12C / +0x130) keep the game's times; the "
                                            "full-moon switch (0x00786BE3) keeps which section its saved block belongs to.",
                                            "Never written: HorizonLightMinimum (sky+0x9B8, the moon lift's), EnableMoonHalo, MoonDegreeOffset, "
                                            "HeatShimmerDistance and GammaCurve; ProbabilityWeight and WeatherRandomizeInterval only from the page rows.",
                                            "Page rows: field edits merged onto the style's (or the game's) values at each apply, the four "
                                            "fields above never written; contrast, tint, fog and dusk speed are baked into the curve keys.",
                                            "Live switches run on the thread that reads the curves; the lighting fades over the game's 5 s.",
                                            "Sky pictures: at Present the sun and glow textures of the live sky ([slot+0x10]+0x58 of sky+0x4A8 / "
                                            "+0x4C0) are read and a SetTexture callback binds the style's copy in their place; the sky's release "
                                            "(0x00C14843 into 0x00C12790) forgets them first, and turning off binds the game's back before the copies go.",
                                            "Water: after the Sea.ini parser 0x00C0C1E0 (0x00C0DC75, 0x00C6D80D), the water bodies' 0x00B5F530 "
                                            "(0x00B632A2) and Pond.ini's 0x00AFACD0 (0x00AFB581, 0x00AFB598, 0x00C6D819) the style's values are written "
                                            "and the game's kept; a live switch writes them from the sea's tick (0x00C6D73A) and, when WaterDepthFactor "
                                            "changes, sets WorldManager's sea rebuild (rect +0x114, flag +0x110).",
                                            "A live switch also writes the ExteriorLightData scales (G+0x220 / G+0x228, normally the parser's); at the "
                                            "next Present the sun light update 0x006C2270 runs, the exterior light probe is queued (0x006AE990, light "
                                            "manager +0xB0 / +0xC4) and byte 0x01183F70 forces one sky pass."},
                       .gameCodeGroup = "SkyLight"})
