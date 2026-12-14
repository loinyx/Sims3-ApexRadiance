// Sky & Light (see sky_light.h and docs/features/sky-and-light.md). Credits: @loinyx
//
// Engine layout used (TS3W.exe 1.67.2):
// - WM = [0x011ECBC4]; T (weather timeline) = [WM+0x74] + 0x10; sky = [WM+0x64]; LightingCommon blocks at G = 0x011D08D0:
//   current +0x00, fade start +0x50, target +0xA0, saved (full moon) +0xF0, each 0x50 bytes; fade length +0x140, time +0x144.
// - Weather w: block B_w = T + 0x10 + w*0x1A0; curves at B_w+0xA0+k*0x10, clouds at B_w+0x20j+0x10L, cloud visibility
//   +0x160, sharpness +0x168, scroll +0x170, Star / Manmade / Probability / DaytimeBloom +0x190..0x19C.
// - FUN_00C16DD0 (thiscall: [ecx] begin, [ecx+4] end; out*, float time; ret 8): count <= 1 gives red, clamps at both
//   ends, binary search, else a single-precision lerp (FUN_00C165E0). Touches eax, edx, xmm0..3 only.
#include "sky_light.h"
#include "sky_light_data.h"
#include "sky_style.h"
#include "sky_style_files.h"
#include "sky_style_import.h"
#include "dbpf_read.h"
#include "sky_light_lamps.h"
#include "world_session.h"
#include "lot_light_bridge.h"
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
int g_savedSection = -1; // the section that was current when the full-moon switch saved it (n = -1)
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
void StartFade(float len) {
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
    // The full-moon switch saved the block that was current (n = -1) and fades back to it (n = -2): it gets the values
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
// WorldManager::Update's thread only. False: try again next frame (a rebuild of the game's own is pending). Steam 1.67.2
// only (the rebuild test's bytes are checked there alone): elsewhere the depth factor takes effect at the next load.
bool RebuildSea(uintptr_t wm) {
    __try {
        if (!*reinterpret_cast<const int*>(wm + 0x1B4)) return true; // the game allows no rebuild now: next load
        if (*reinterpret_cast<volatile LONG*>(wm + 0x110)) return false;
        int* r = reinterpret_cast<int*>(wm + 0x114); // {min x, min y, max x, max y}: every patch
        r[0] = r[1] = -0x40000000;
        r[2] = r[3] = 0x40000000;
        return InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(wm + 0x110), 1, 0) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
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
            if (ReadF(sea + kWaterDepthOff, after) && !Same(before, after) && !g_waterQuick && GameAddr::IsFixed()) g_seaRebuild = true;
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
    else if (g_seaRebuild && onUpdate && RebuildSea(wm)) g_seaRebuild = false;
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

// ---- follow-ups of a switch, on the render thread at Present ----
using QueueCaptureFn = void(__thiscall*)(void*, void*, float);
using LightCallbackFn = void(__cdecl*)(uintptr_t);

// The exterior light probe (light manager [[0x011D1860]+0x1C0]) captures the live sky on the next frame (0x006AE990,
// hour -1), and its scheduler queues the blend target itself (+0xC4 = 0, state 2 unless a full reset, 1, is under way):
// one capture per frame, the game's cadence. Not Force Probe Update 0x006AEF60: its hour for room probes arms resets.
bool QueueExteriorProbe() {
    __try {
        const uintptr_t root = *reinterpret_cast<const uintptr_t*>(At(AddrId::RootPtr));
        const uintptr_t m = root ? *reinterpret_cast<const uintptr_t*>(root + 0x1C0) : 0;
        if (!m) return false;
        void* const probe = *reinterpret_cast<void* const*>(m + 0x64);
        if (!probe || !*reinterpret_cast<const uintptr_t*>(m + 0xD0)) return false;
        reinterpret_cast<QueueCaptureFn>(At(AddrId::QueueCapture))(reinterpret_cast<void*>(m), probe, -1.0f);
        *reinterpret_cast<int*>(m + 0xC4) = 0;
        if (*reinterpret_cast<const int*>(m + 0xB0) != 1) *reinterpret_cast<int*>(m + 0xB0) = 2;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void QueueProbeLogged(const char* why) {
    if (QueueExteriorProbe() && !kPublicBuild) LOG_INFO(std::format("[SkyLight] exterior light probe refresh queued ({})", why));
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
        QueueProbeLogged("switch");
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
        QueueProbeLogged("fade end");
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

void EnsureAfterSwitch() {
    static std::atomic<bool> once{false};
    if (once.exchange(true)) return;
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
    if (n == -1) {
        Lock lock;
        g_savedSection = g_lastSection;
        g_saveArmed = true;
    }
    reinterpret_cast<void(__thiscall*)(void*, int)>(At(AddrId::LightSwitch))(g, n);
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
        if (off && !g_held) RestoreSites(); // a hold keeps them: no thread suspends, and the full-moon save stays tracked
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
bool SeasonsInstalled() {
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
            if (!Apply(quick)) Fail("The sky code could not be changed; the game's sky is kept");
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
void SetState(StyleSetting::State s) {
    g_self->Style()->Set(std::move(s));
    g_self->NotifySettingChanged();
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
const char* g_renameError = nullptr; // shown under the rename field (the open list covers the card's line)
bool g_wantNew = false;              // New style was clicked in the list (the modal opens outside the list)
// The card's one message (translated): a result ("Saved to <Style>"), a problem the player can fix (amber) or a failure
// (red), with at most one action
enum class LineKind { Info, Fixable, Failure };
enum class LineFix { None, TryAnotherFile, OpenFolder };
std::string g_line;
LineKind g_lineKind = LineKind::Info;
LineFix g_lineFix = LineFix::None;
bool g_lineKeep = false; // the line stays while the style is edited
std::vector<std::string> g_deletedNames;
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

// A free name for a new style in the folder: base, then "base 2", "base 3"... (numbered: "base 1" first)
std::string FreeStyleName(const std::string& base, bool numbered = false) {
    for (int n = 1; n < 1000; ++n) {
        const std::string name = n == 1 && !numbered ? base : base + " " + std::to_string(n);
        const std::string file = Files::FileNameFor(name);
        if (!file.empty() && !Files::Exists(file)) return name;
    }
    return base;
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

// [Save] / [Save as my style] (SavesInPlace) and chooses the copy. The result is the card's line (Undo would not undo a file).
bool SaveStyle(const StyleSetting::State& cur) {
    StyleFile data;
    if (!Files::Snapshot(cur.style, data)) {
        SetLine(I18n::Tr("This style's file is missing"), LineKind::Failure);
        return false;
    }
    data.edits = cur.edits;
    std::string why;
    const bool partial = IsFileStyle(cur.style) && data.partial; // (written over, the file would lose what this build left out)
    if (IsFileStyle(cur.style) && !partial && data.origin != "package") {
        if (!Files::Write(FileOfStyle(cur.style), data, &why)) {
            LOG_ERROR("[SkyLight] saving " + cur.style + " failed: " + why);
            SetLine(I18n::Trf("Could not save {}", ShownStyle(cur.style)), LineKind::Failure, LineFix::OpenFolder);
            return false;
        }
        LOG_INFO("[SkyLight] saved the changes into " + cur.style);
        SetLine(I18n::Trf("Saved to {}", ShownStyle(cur.style)));
        return true;
    }
    data.name = FreeStyleName(cur.style == kGameStyle ? I18n::Tr("My style") : ShownStyle(cur.style));
    if (!partial) data.origin = "mine";
    std::string stored;
    const std::string file = Files::FileNameFor(data.name);
    if (file.empty() || !Files::Store(file, data, stored, &why)) {
        LOG_ERROR("[SkyLight] saving a copy of " + cur.style + " failed: " + why);
        SetLine(I18n::Trf("Could not save {}", data.name), LineKind::Failure, LineFix::OpenFolder);
        return false;
    }
    LOG_INFO("[SkyLight] saved " + cur.style + " with its changes as Sky styles\\" + stored);
    StyleSetting::State s = cur;
    s.style = "file:" + stored;
    SetState(std::move(s));
    g_filesDirty = true;
    SetLine(partial ? I18n::Trf("Saved as {}: the original keeps parts this version can't read", StyleName("file:" + stored))
                    : I18n::Trf("Saved to {}", StyleName("file:" + stored)));
    return true;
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

// A style of the list turned into its rename field: Enter or Rename renames the file, Esc or Cancel keeps it
void RenameRow(const Files::Item& item) {
    bool edited = false;
    const int done = ApexUi::PickerRenameRow(g_renameBuf, sizeof(g_renameBuf), g_renameFocus, &edited);
    if (edited) g_renameError = nullptr;
    if (g_renameError) ApexUi::IconNote(IconId::TriangleAlert, g_renameError, VioletTheme::kError);
    const bool cancel = done == 1, go = done == 2;
    if (cancel) {
        g_renaming.clear();
        g_renameError = nullptr;
        return;
    }
    if (!go) return;
    const std::string file = Files::FileNameFor(g_renameBuf);
    if (file == FileOfStyle(item.id)) return g_renaming.clear(); // unchanged
    std::string newId;
    if (file.empty() || !Files::Rename(item.id, g_renameBuf, newId)) {
        g_renameError = "That name is taken or can't be used"; // the field stays
        return;
    }
    LOG_INFO("[SkyLight] renamed " + item.id + " to " + newId);
    StyleSetting::State s = g_self->Style()->Get();
    if (s.style == item.id) { // the changes made here stay with it
        s.style = newId;
        SetState(std::move(s));
    }
    g_renaming.clear();
    g_filesDirty = true;
    SetLine(I18n::Trf("Renamed to {}", StyleName(newId)));
}

// Deleted styles leave the list at once and reach the Recycle Bin when their toast is gone (Undo needs no Recycle Bin: the
// `deleting` list is part of the settings table). Every menu frame (SkyLight::MenuFrame).
void FlushDeletes() {
    if (!g_self || ApexUi::ChangeGroupOpen(kDeleteGroup) || g_deleteFrame == ImGui::GetFrameCount()) return;
    StyleSetting::State s = g_self->Style()->Get();
    if (s.deleting.empty()) return;
    for (const std::string& id : s.deleting)
        if (id != s.style) Files::Recycle(id); // (the style in use came back while its toast was open)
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
        const std::string base = FreeStyleName(I18n::Tr("My style"), true);
        std::snprintf(name, sizeof(name), "%s", base.c_str());
        from = cur.style != kGameStyle || Edited(cur) ? 0 : 1;
        g_wantNew = false;
        ImGui::OpenPopup("##NewStyle");
    }
    if (!ApexUi::BeginModal("##NewStyle", ApexUi::kModalNarrow)) return;
    {
        ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        bool close = false;
        ApexUi::HeaderExtra extra;
        extra.iconOff = extra.iconOn = IconId::X;
        extra.value = &close;
        extra.tooltip = "Cancel";
        ApexUi::CardHeader(IconId::Plus, "New style", "Saved in the Sky styles folder, then chosen", nullptr, nullptr, true, &extra);
        ApexUi::CardDivider();
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1.0f);
        const bool enter = ImGui::InputTextWithHint("##StyleName", I18n::Tr("Name of the style"), name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue);
        const std::string file = Files::FileNameFor(name);
        const bool taken = !file.empty() && Files::Exists(file);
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
                ApexUi::ReportChange(I18n::Trf("{} created", StyleName("file:" + stored)).c_str());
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
// The page whose colors through the day a curve slot is: light on Sun, water on Water
Page PageOfCurve(int slot) { return slot == 19 || slot == 20 ? Page::Water : slot >= 16 ? Page::Sun : Page::SkyClouds; }
// A row on `on` belongs to `page` (Page::Count: every page); Sky & clouds counts its Weather sub-page
bool OnPage(Page on, Page page) { return page == Page::Count || on == page || (page == Page::SkyClouds && on == Page::Weather); }

// What the unsaved changes touch, as row names ("Sunlight", "Shaded side at night") and the page each is on: the keys in
// order, then By hour and weather, then Each lamp; one entry per name and page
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
        const std::string hours = I18n::Tr("By hour and weather");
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
        SetLine({}); // (the dialog's line is its own Save's error only)
        ImGui::OpenPopup("##AskSaveStyle");
    }
    if (!ApexUi::BeginModal("##AskSaveStyle", ApexUi::kModalNarrow)) return;
    bool go = false, closed = false;
    {
        const float u = ApexUi::Unit();
        ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        bool close = false;
        ApexUi::HeaderExtra extra;
        extra.iconOff = extra.iconOn = IconId::X;
        extra.value = &close;
        extra.tooltip = "Cancel";
        const std::string title = I18n::Trf("Save your changes to {}?", ShownStyle(cur.style));
        ApexUi::CardHeader(IconId::Save, title.c_str(), "These changes are only in Apex until you save them to the style", nullptr, nullptr, true, &extra);
        ApexUi::CardDivider();
        for (const std::string& l : lines) ApexUi::BulletLine(l.c_str(), false);
        if (g_lineKind != LineKind::Info && !g_line.empty()) ApexUi::IconNote(IconId::TriangleAlert, g_line.c_str(), VioletTheme::kError);
        ApexUi::CardDivider();
        const ApexUi::ControlSizeScope footer(ApexUi::ControlSize::Compact);
        const char* discard = "Discard them";
        const char* save = SavesInPlace(cur.style) ? "Save" : "Save as my style";
        const float discardW = ApexUi::ButtonWidth(discard, false), cancelW = ApexUi::ButtonWidth("Cancel", false), saveW = ApexUi::ButtonWidth(save, true);
        const float sp = ImGui::GetStyle().ItemSpacing.x, available = ImGui::GetContentRegionAvail().x;
        const bool oneRow = discardW + cancelW + saveW + 2.0f * sp + ApexUi::kSpace3 * u <= available;
        const float x0 = ImGui::GetCursorPosX();
        if (ApexUi::TextButton(discard)) go = closed = true, ImGui::CloseCurrentPopup();
        if (oneRow) ImGui::SameLine(x0 + available - cancelW - sp - saveW); // Cancel then Save on the right
        if (ApexUi::TextButton("Cancel") || close) closed = true, ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ApexUi::IconTextButton(save, IconId::Save, nullptr, ApexUi::ButtonKind::Primary) && SaveStyle(cur)) go = closed = true, ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (go) {
        PickStyle(g_self->Style()->Get(), next); // (after a Save, from the saved state; Undo uses the click's snapshot: the style before the Save)
        ApexUi::ReportChange(after.empty() ? "Style changed" : after.c_str()); // ("<name> imported")
        after.clear();
    }
    if (closed && !after.empty()) SetLine(std::move(after), LineKind::Info, LineFix::None, true), after.clear();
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
        fact = n == 0 ? std::string(I18n::Tr("Changed")) : n == 1 ? std::string(I18n::Tr("1 style change")) : I18n::Trf("{} style changes", n);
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
        if (!wasOpen) query[0] = 0, g_renaming.clear(), g_renameError = nullptr;
        ApexUi::SearchField("##StyleSearch", "Search styles", query, sizeof(query));
        int shown = 0, groups = 0;
        const auto group = [&](const char* label, bool& header) {
            if (header || query[0]) return;
            header = true;
            ApexUi::PickerGroup(label, groups);
        };
        const auto pick = [&](const std::string& id) {
            if (id == cur.style) return;
            if (x.edited) g_askNext = id; // the changes would be dropped: asked first (AskSaveModal)
            else PickStyle(cur, id), ApexUi::ReportChange("Style changed");
            ImGui::CloseCurrentPopup();
        };
        bool builtinHeader = false;
        for (int i = 0; i < kLookCount; i++) {
            const std::string id = std::string("builtin:") + kLooks[i].id, name = ShownStyle(id);
            if (query[0] && !ApexUi::MatchesQuery(query, name.c_str())) continue;
            group("Built in", builtinHeader);
            ++shown;
            const bool selected = id == cur.style;
            if (selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            if (ApexUi::PickerRow(kLooks[i].id, name, I18n::Tr(kBuiltinLine[i]), selected) == 0) pick(id);
        }
        static const char* const kMenu[] = {"Rename", "Export\xE2\x80\xA6", "Delete"};
        static const IconId kMenuIcons[] = {IconId::Pencil, IconId::ExternalLink, IconId::Trash2};
        const bool menuOn[] = {true, !Files::ExportBusy(), true};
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
                if (selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
                switch (ApexUi::PickerRow(item.id.c_str(), item.name, mods ? item.sourceFile : std::string(), selected, kMenu, kMenuIcons, 3, menuOn)) {
                case 0: pick(item.id); break;
                case 1:
                    std::snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", item.name.c_str());
                    g_renaming = item.id;
                    g_renameFocus = true;
                    g_renameError = nullptr;
                    break;
                case 2: ExportStyle(item.id, nullptr); break;
                case 3: {
                    // gone from the list now, in the Recycle Bin when the toast is (Undo brings it back before that)
                    g_renaming.clear();
                    StyleSetting::State s = cur;
                    s.deleting.push_back(item.id);
                    if (s.style == item.id) s.style = kGameStyle, s.edits = {}; // the style in use goes: the game's sky
                    SetState(std::move(s));
                    g_deleteFrame = ImGui::GetFrameCount();
                    ApexUi::ReportChange(DeletedText(item.name).c_str(), kDeleteGroup);
                    break;
                }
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
            ImGui::BeginDisabled(g_importBusy.load()); // (one import at a time, as the Import button)
            bool lead = false; // (the download icon is the row's action too)
            if (ApexUi::PickerRow(("pkg:" + pkg).c_str(), name, I18n::Tr("A lighting mod: click to turn it into a style"), false, nullptr, nullptr, 0, nullptr,
                                  IconId::Download, 0, &lead) == 0 ||
                lead) {
                StartImport(Files::Folder() + ApexUtil::ToWide(pkg));
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
        }
        if (!shown) ApexUi::PickerEmpty("No style matches");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ApexUi::IconTextButton("New style", IconId::Plus, "A style of your own: from the sky you see or from the game's")) {
            g_wantNew = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
        ImGui::BeginDisabled(g_importBusy.load());
        if (ApexUi::IconTextButton("Import", IconId::Download, "Copy a lighting mod or a style file into Sky styles and choose it")) {
            StartImport();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
        if (ApexUi::IconButton("##StylesFolder", IconId::FolderOpen, "Open the Sky styles folder: a lighting mod or style file put there shows in this list", false, ImGui::GetFrameHeight() / u)) {
            Files::ShowFolder();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndCombo();
    }
    wasOpen = open;
    ImGui::SameLine(0.0f, ApexUi::kSpace2 * u);
    const bool more = ApexUi::IconButton("##StyleMore", IconId::Ellipsis, "More options", false, moreW / u);
    SkyLight::DrawStyleActions(more);
    ApexUi::EndControlRow();
    if (!x.missing && x.known) ApexUi::MutedText(StyleStatus(cur, x).c_str());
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
    ImGui::BeginDisabled(why != 0);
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
    ImGui::EndDisabled();
}

} // namespace

std::string SkyLight::StyleSummary() {
    if (!g_self) return {};
    const StyleSetting::State s = g_self->Style()->Get();
    const std::string name = ShownStyle(s.style);
    return Edited(s) ? I18n::Trf("{} \xC2\xB7 changed", name) : name;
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
        SetLine(r == Files::Result::Exported      ? I18n::Trf("Exported to {}", name)
                : r == Files::Result::ExportFailed ? I18n::Trf("Could not save {}", name)
                                                   : I18n::Trf("{} could not be moved to the Recycle Bin", name),
                r == Files::Result::Exported ? LineKind::Info : LineKind::Failure); // (an export goes anywhere: no folder to open)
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
    if (page == Page::Sun && now == kNight) ApexUi::IconNote(IconId::Sun, "It is night in your game: these show at dawn");
    else if (page == Page::Night && day) ApexUi::IconNote(IconId::Moon, "It is day in your game: these show after dusk");
    else if (page == Page::Lamps && day) ApexUi::IconNote(IconId::Moon, "It is day in your game: street lamps come on at dusk");
    else return false;
    return true;
}

// Released on the eye's mouse-up; the 2 s only ends a hold whose page stopped drawing (menu closed while held)
void SkyLight::HoldGameSky(bool held) { g_holdUntil = held ? GetTickCount64() + 2000 : 0; }

// The Style card header's ⋯
void SkyLight::DrawStyleActions(bool openNow) {
    if (!g_self) return;
    const StyleSetting::State cur = g_self->Style()->Get();
    const bool edited = Edited(cur);
    ImGui::PushID("SkyStyle");
    {
        if (openNow) ImGui::OpenPopup("StyleActions");
        if (ApexUi::BeginActionMenu("StyleActions", I18n::Tr("Style"))) {
            {
                const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
                if (ApexUi::ActionMenuItem("Export\xE2\x80\xA6", IconId::ExternalLink, (cur.style != kGameStyle || edited) && !Files::ExportBusy())) {
                    ExportStyle(cur.style, &cur.edits);
                    ImGui::CloseCurrentPopup();
                }
                if (ApexUi::ActionMenuItem("Open the Sky styles folder", IconId::FolderOpen)) Files::ShowFolder(), ImGui::CloseCurrentPopup();
            }
            ApexUi::EndActionMenu();
        }
    }
    ImGui::PopID();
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
    if (ApexUi::BeginCard("##Card")) {
        StyleRow(cur, x, !search && !g_self->IsEnabled());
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
            if (g_importBusy.load() && g_importDialog.load()) { // the open dialog: where to look, and a way out
                ApexUi::Gap(ApexUi::kSpace2);
                if (ApexUi::NoteAction(IconId::Info, "Choose the file in the window that opened", "Cancel##Import", IconId::X, true, VioletTheme::kTextMuted, true))
                    CancelImport();
            } else if (g_importBusy.load() && !importing.empty()) {
                ApexUi::Gap(ApexUi::kSpace2);
                ApexUi::BusySpinner();
                ApexUi::MutedText(I18n::Trf("Importing {}\xE2\x80\xA6", importing).c_str());
            } else if (!g_line.empty()) {
                ApexUi::Gap(ApexUi::kSpace2);
                if (g_lineKind == LineKind::Info) ApexUi::IconNote(IconId::Info, g_line.c_str());
                else {
                    const unsigned rgb = g_lineKind == LineKind::Fixable ? VioletTheme::kWarning : VioletTheme::kError;
                    if (g_lineFix == LineFix::None) ApexUi::IconNote(IconId::TriangleAlert, g_line.c_str(), rgb);
                    else if (g_lineFix == LineFix::OpenFolder) {
                        if (ApexUi::NoteAction(IconId::TriangleAlert, g_line.c_str(), "Open folder", IconId::FolderOpen, true, rgb)) Files::ShowFolder();
                    } else if (ApexUi::NoteAction(IconId::TriangleAlert, g_line.c_str(), "Try another file", IconId::Download, !g_importBusy.load(), rgb))
                        StartImport();
                }
            }
            // the first run: the list holds ready-made looks; a lighting mod comes in here
            if (x.firstRun && !g_importBusy.load()) {
                ApexUi::Gap(ApexUi::kSpace2);
                if (ApexUi::IconTextButton("Import a lighting mod\xE2\x80\xA6", IconId::Download, "Copy a lighting mod or a style file into Sky styles and choose it"))
                    StartImport();
            }
            // the footer: Put back (or Back to the game's light) and the commit, only while there is something to commit
            if (x.edited || x.missing || !x.known) {
                const float u = ApexUi::Unit();
                const bool toGame = cur.style == kGameStyle || x.missing || !x.known;
                ApexUi::Gap(ApexUi::kSpace2);
                const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                if (ApexUi::IconTextButton(toGame ? "Back to the game's light" : "Put back", IconId::Undo2,
                                           toGame ? "Drop the changes made here and show the game's own sky" : "Undo the changes made here since the style was saved"))
                    PutBackStyle(cur, x);
                if (x.edited && x.known && !x.missing) {
                    const bool inPlace = SavesInPlace(cur.style);
                    const char* save = inPlace ? "Save" : "Save as my style";
                    const float saveW = ApexUi::ButtonWidth(save, true);
                    ApexUi::SameLineIfFits(saveW, ApexUi::kSpace3 * u, right);
                    ImGui::SetCursorScreenPos(ImVec2(right - saveW, ImGui::GetCursorScreenPos().y));
                    if (ApexUi::IconTextButton(save, IconId::Save,
                                               inPlace ? "Write the changes made here into the style" : "A copy with your changes goes to My styles; this style stays as it is",
                                               ApexUi::ButtonKind::Primary))
                        SaveStyle(cur);
                }
            }
        }
    }
    ApexUi::EndCard();
    ImGui::PopID();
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
    ApexUi::CardStatusHeader(icon, title, status.c_str(), warn ? VioletTheme::kWarning : changed ? VioletTheme::kAccentLight : VioletTheme::kTextMuted, false, nullptr, nullptr,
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
// info: the row's info line (null: r.info)
void PartsRow(const PartRow& r, unsigned mask, int pick, const char* label, const char* help, const char* info = nullptr) {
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
        changed = ApexUi::SliderPercent(label, &v, 0.0f, 2.0f, help, saved, IconId::None, mixed);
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
        ImGui::BeginDisabled(!code);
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
        ImGui::EndDisabled();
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
        ImGui::BeginDisabled(!has); // (found by search)
        ApexUi::SetNextRowInfo("Size of the halo around the sun, 0 to 200%", "SunHaloRadius", true);
        Factor("sunGlow", "Sun glow", has ? "How wide the glow around the sun is" : "This style has no sun glow to change");
        ImGui::EndDisabled();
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
    PartsRow(kHazeRow, g_herePart ? 1u << (g_herePart - 1) : kHazeRow.mask, g_dayPick, label.c_str(), row.help, info.c_str());
}
// The row that opens By hour and weather on a subject (0 Daylight, 1 Sky, 2 Clouds, 3 Water) and, night: on Night light's Night
// moment; its line names the weathers whose curves of that subject changed (night: only in the hours after dark)
std::vector<int> SlotsOf(int subject);
void ValueAt(const Edits& e, const std::string& style, int w, int s, float t, float out[3]);
float WrapHour(float t);
void HoursRow(Page page, int subject, bool night = false) {
    static constexpr const char* kSubject[] = {"Daylight", "Sky", "Clouds", "Water"};
    const StyleSetting::State cur = g_self->Style()->Get();
    const Edits sv = SavedEdits(cur.style);
    static constexpr const char* kName[] = {"Clear sky", "Partly cloudy", "Overcast", "Stormy", "Custom"};
    const std::vector<int> slots = SlotsOf(subject);
    const auto mine = [&](const CurveEdit& c, int w) { return c.weather == w && std::find(slots.begin(), slots.end(), c.curve) != slots.end(); };
    const auto darkChanged = [&](int w) { // the Evening and Night moments' curve hours, 19:30 to 6:00, every quarter hour
        for (int s : slots)
            for (float t = 19.5f; t < 30.0f; t += 0.25f) {
                float a[3], b[3];
                ValueAt(cur.edits, cur.style, w, s, WrapHour(t), a);
                ValueAt(sv, cur.style, w, s, WrapHour(t), b);
                for (int c = 0; c < 3; c++)
                    if (std::fabs(a[c] - b[c]) > 1e-4f) return true;
            }
        return false;
    };
    std::string changed;
    for (int w = 0; w < 5; w++) {
        bool on = false;
        for (const CurveEdit& c : cur.edits.curves) on = on || (mine(c, w) && std::find(sv.curves.begin(), sv.curves.end(), c) == sv.curves.end());
        for (const CurveEdit& c : sv.curves) on = on || (mine(c, w) && std::find(cur.edits.curves.begin(), cur.edits.curves.end(), c) == cur.edits.curves.end());
        if (on && night && w < 4) on = darkChanged(w);
        if (on) changed += (changed.empty() ? "" : ", ") + std::string(I18n::Tr(kName[w]));
    }
    const char* label = SeasonsInstalled() ? "Change by hour and weather" : "Change by the hour";
    const char* line = night ? "Night light" : kSubject[subject]; // (what the page opens on: the row names the page)
    if (ApexUi::NavRow(label, IconId::None, label, line, changed.c_str())) OpenHours(page, subject, night ? 0 : -1);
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
        CardTop(IconId::Contrast, "Daylight", Page::Sun, {"Sunlight", "Sun color", "Shaded side", "Shaded side color", "By hour and weather"});
        PartsRow(kSunlightRow);
        TintRow(0, "Sun color", "The color sunlit sides of things take", "Color of direct sunlight from dawn to dusk, in every weather; its strength is Sunlight",
                "SunMoonLight");
        PartsRow(kShadeRow);
        TintRow(1, "Shaded side color", "The color of the shaded side outdoors", "Color of the sky light on the shaded side, dawn to dusk; its strength is Shaded side",
                "AmbientSkyTop");
        if (!r.filter) HoursRow(Page::Sun, 0);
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
        CardTop(IconId::Rainbow, "Sky", Page::SkyClouds, {"Sky color", "Horizon color", "Sunset sky", "Sky brightness", "By hour and weather"});
        TintRow(3, "Sky color", "The top of the sky, at every hour", "Color of the top of the sky, at every hour, in every weather", "SkyLight, SkyDark");
        TintRow(4, "Horizon color", "The sky near the ground, at every hour", "Color of the horizon, at every hour, in every weather",
                "HorizonLight, HorizonDark");
        TintRow(2, "Sunset sky", "The sky around the setting sun, at dusk", "Color of the horizon in the Dusk hours, in every weather",
                "HorizonLight, HorizonDark");
        PartsRow(kSkyRow);
        if (!r.filter) HoursRow(Page::SkyClouds, 1);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Card")) {
        CardTop(IconId::Cloud, "Clouds", Page::SkyClouds, {"Cloud color", "Cloud cover", "Cloud softness", "Wind", "By hour and weather"});
        // the color first, as the Sky card
        TintRow(5, "Cloud color", "The color of the clouds, at every hour", "Color of both cloud layers, lit and shaded sides, at every hour, in every weather",
                "clouds1, clouds2 ColorWRTSun, ColorWRTHorizon");
        ApexUi::SetNextRowInfo("Amount of both cloud layers, 0 to 200%, in every weather", "clouds1, clouds2 visibility", true);
        r.Factor("cloudCover", "Cloud cover", "How much of the sky is cloudy");
        ApexUi::SetNextRowInfo("Softness of the edges of both cloud layers, 0 to 200%, in every weather", "clouds1, clouds2 sharpness", true);
        r.Factor("cloudSoftness", "Cloud softness", "How soft the cloud edges look");
        ApexUi::SetNextRowInfo("Speed of both cloud layers, 0 to 200%, in every weather; only the clouds move faster", "clouds1, clouds2 scrollU, scrollV", true);
        r.Factor("wind", "Wind", "How fast the clouds drift across the sky");
        // The weathers other than clear come with Seasons (EP8)
        if (SeasonsInstalled()) {
            std::string changed;
            for (const std::string& l : LinesOn(FrameChanges(), 3, Page::Weather)) changed += (changed.empty() ? "" : ", ") + l;
            const std::string line = WeatherLine(r);
            if (ApexUi::NavRow("Weather", IconId::None, "Weather", line.c_str(), changed.c_str(), true, "How often each weather comes, and how long it stays"))
                g_pageRequest = static_cast<int>(Page::Weather);
        }
        if (!r.filter) HoursRow(Page::SkyClouds, 2);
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
        CardTop(IconId::CloudRain, "Weather mix", Page::Weather, {"Clear sky", "Partly cloudy", "Overcast", "Stormy"}, fact.c_str(), nullptr, true);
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
        CardTop(IconId::CloudFog, "Fog and haze", Page::Fog, {"Fog thickness", "Fog distance", "Haze", "Night haze"});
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
        if (!r.filter && ApexUi::NoteAction(IconId::Moon, "Night haze is on the Night page", "Night##NightHaze", IconId::ArrowRight)) {
            g_pageRequest = static_cast<int>(Page::Night);
            ApexUi::FocusRow("Night haze");
        }
        bool advChanged;
        const std::string adv = HazeSummary(advChanged);
        if (ApexUi::BeginAdvanced("FogAdvanced", "Advanced", adv.c_str(), advChanged)) {
            HazeByWeather();
            ApexUi::EndAdvanced();
        }
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Water")) {
        CardTop(IconId::Fish, "Under water", Page::Fog, {"Underwater fog"});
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
void SkyLight::DrawWaterPage(void (*openWaterSnow)()) {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyWater");
    if (ApexUi::BeginCard("##Color")) {
        CardTop(IconId::Droplet, "Color", Page::Water, {"Water color", "Water glint", "By hour and weather"});
        TintRow(6, "Water color", "Tint for the water, all day", "Tints the water's color at every hour, in every weather", "WaterColor");
        TintRow(7, "Water glint", "Tint for the sun sparkling on the water, all day", "Tints the sun's light on the water at every hour, in every weather", "SunMoonColor");
        if (!r.filter) HoursRow(Page::Water, 3);
    }
    ApexUi::EndCard();
    if (ApexUi::BeginCard("##Surface")) {
        const bool code = WaterCode(), busy = g_waterSiteBusy || !code;
        const char* const busyStatus = !busy ? nullptr : code ? "Waves and ripples are held by another mod" : "Waves and ripples can't be changed on this game version";
        // changes win over the busy cause in the status: then the note under it says why the rows are greyed
        const bool told = CardTop(IconId::Waves, "Water surface", Page::Water, {"Waves", "Reflection blur", "Ripples"}, nullptr, busyStatus, false, code);
        if (busy && !told && !r.filter)
            ApexUi::IconNote(code ? IconId::TriangleAlert : IconId::Info,
                             code ? "Another mod already changes the water surface, so these three stay as they are" : "Waves and ripples can't be changed on this game version",
                             code ? VioletTheme::kWarning : VioletTheme::kTextMuted);
        ImGui::BeginDisabled(busy);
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
        ImGui::EndDisabled();
        if (!r.filter && openWaterSnow &&
            ApexUi::NoteAction(IconId::WavesHorizontal, "Water reflections are on Water & Snow", "Open##WaterSnow", IconId::ArrowRight))
            openWaterSnow();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// Night: the style's Darkness, whose last row opens By hour and weather on Night light, and Moon and stars, then Night
// Lights' card (moonCard, the same in every style, live whatever Atmosphere says)
void SkyLight::DrawNightPage(bool skyOff, void (*moonCard)(), void (*offNote)()) {
    if (!g_self) return;
    const SkyRows r;
    ImGui::PushID("SkyNight");
    if (skyOff && offNote) offNote();
    ImGui::BeginDisabled(skyOff);
    if (ApexUi::BeginCard("##Sky")) {
        CardTop(IconId::Moon, "Darkness", Page::Night, {"Night brightness", "Night sky brightness", "Night warmth", "Shaded side at night", "Night haze"});
        DrawNightBrightnessRow();
        PartsRow(kNightSkyRow);
        PartsRow(kNightWarmthRow);
        PartsRow(kNightShadeRow);
        PartsRow(kNightHazeRow);
        if (!r.filter) HoursRow(Page::Night, 0, true);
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
    ImGui::EndDisabled();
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
        CardTop(IconId::Contrast, "All light", Page::Overall, {"Brightness", "Light contrast", "Colorful light", "Washed out", "Light tint"});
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
    if (ApexUi::BeginCard("##Glow")) {
        CardTop(IconId::Sparkles, "Glow", Page::Overall, {"Light glow", "What glows", "Glow in daytime"},
                glowOff ? "Light glow is at 0%, so nothing glows" : nullptr, noDayGlow ? "Only at dawn, dusk and night in this style" : nullptr);
        ApexUi::SetNextRowInfo("Strength of the glow, 0 to 200%, in every weather and hour", "BloomRampIntensity", true);
        r.Factor("glow", "Light glow", "Soft glow around bright things");
        ImGui::BeginDisabled(glowOff && !r.filter);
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
            ImGui::BeginDisabled(noDayGlow); // (found by search)
            ApexUi::SetNextRowInfo("Off: glow only at dawn, dusk and night, in every weather", "DaytimeBloom");
            if (ApexUi::SwitchRow("Glow in daytime", &on, noDayGlow ? "This style has no glow by day to turn off" : "Keep the style's soft glow by day too",
                                  ApexUi::BoolDefault(!noDayGlow && SkyValue(r.sv, "sky.dayGlow", 1.0f) != 0.0f))) {
                StyleSetting::State s = g_self->Style()->Get();
                if (on) s.edits.values.erase("sky.dayGlow");
                else s.edits.values.insert_or_assign("sky.dayGlow", Edits::Value{{0.0f}, true});
                SetState(std::move(s));
            }
            ImGui::EndDisabled();
        }
        ImGui::EndDisabled();
    }
    ApexUi::EndCard();
    ImGui::PopID();
}

// ---- A curve's keys (By hour and weather, the colour rows) ----
namespace {

const CurveEdit* FindCurve(const Edits& e, int w, int s) {
    const CurveEdit* found = nullptr; // (the last one wins, as in Compile)
    for (const CurveEdit& c : e.curves)
        if (c.weather == w && c.curve == s && ValidCurve(c)) found = &c;
    return found;
}
// A slot's keys under By hour: the style's own (a built-in's or a file's), else the world's (empty: no world)
std::vector<Key> StyleKeys(const std::string& style, int slot) {
    if (const Look* l = FindBuiltin(style)) {
        if (l->slots && l->slots[slot].begin) return {l->slots[slot].begin, l->slots[slot].end};
    } else if (const auto f = FileStyle(style)) {
        if (const auto it = f->curves.find(slot); it != f->curves.end() && it->second.size() >= 2) return it->second;
    }
    std::vector<Key> out;
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !WorldCurves(t)(slot, out)) out.clear();
    return out;
}
// The keys a slot has under the sliders with these edits: their By hour points, else the style's
std::vector<Key> HourBase(const Edits& e, const std::string& style, int w, int s) {
    const CurveEdit* c = FindCurve(e, w, s);
    return c ? CurveKeys(*c) : StyleKeys(style, 1 + w * 26 + s);
}
void PutCurve(CurveEdit c) {
    if (!ValidCurve(c)) return;
    StyleSetting::State st = g_self->Style()->Get();
    std::erase_if(st.edits.curves, [&](const CurveEdit& x) { return x.weather == c.weather && x.curve == c.curve; });
    st.edits.curves.push_back(std::move(c));
    SetState(std::move(st));
}
// A curve value as a colour: its hue at the curve's own scale (values above 1 brought down by their largest channel)
float HourScale(const float* v) { return std::max({1.0f, v[0], v[1], v[2]}); }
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
    spec.heldBy = tint == 0 ? "How strong it shines: Sunlight, above" : tint == 1 ? "How bright it is: Shade, above" : nullptr;
    spec.maxValue = kMaxTint;
    ApexUi::SetNextRowInfo(info, key);
    if (!ApexUi::ColorField(label, help, rgb, spec)) return;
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

// By hour and weather (Page::Hours): the colours of the light, the sky, the clouds and the water at every hour of one weather,
// as six moments, a picture of the whole day and the hours the player adds. Every edit is a curve's points (CurveEdit, the
// base keys Compile grades with the page rows); an untouched curve is only drawn, its first edit stores its points.
// Times are canonical curve hours (6 = sunrise, 18 = sunset), drawn in clock hours with the live sun times.
namespace {

struct HourPart {
    const char* name;
    const char* help;
    int s[2]; // the curve slots it edits; s[1] < 0: one (a cloud row edits both layers)
};
constexpr HourPart kLightParts[] = {{"Sunlight", "The light where the sun reaches", {16, -1}},
                                    {"Shade from the sky", "Shadows, lit by the sky", {17, -1}},
                                    {"Shade from the ground", "Shadows, lit from below", {18, -1}}};
constexpr HourPart kSkyHourParts[] = {{"Sun", "The disc", {10, -1}},
                                      {"Glow around the sun", "Around the disc", {11, -1}},
                                      {"Sky overhead", "High up, toward the sun", {13, -1}},
                                      {"Overhead, away from the sun", "High up, the other side", {12, -1}},
                                      {"Horizon", "The sky low down, toward the sun", {15, -1}},
                                      {"Horizon, away from the sun", "Low down, the other side", {14, -1}}};
constexpr HourPart kCloudParts[] = {{"Lit side", "Clouds where the sun hits", {2, 3}},
                                    {"Dark side", "Clouds facing away", {0, 1}},
                                    {"Horizon lit", "Clouds near the horizon", {6, 7}},
                                    {"Horizon dark", "Clouds near the horizon", {4, 5}}};
constexpr HourPart kCloudLayers[] = {{"Lit side", "Clouds where the sun hits", {2, -1}},
                                     {"Dark side", "Clouds facing away", {0, -1}},
                                     {"Horizon lit", "Clouds near the horizon", {6, -1}},
                                     {"Horizon dark", "Clouds near the horizon", {4, -1}},
                                     {"Lit side, second layer", "Clouds where the sun hits", {3, -1}},
                                     {"Dark side, second layer", "Clouds facing away", {1, -1}},
                                     {"Horizon lit, second layer", "Clouds near the horizon", {7, -1}},
                                     {"Horizon dark, second layer", "Clouds near the horizon", {5, -1}}};
constexpr HourPart kWaterParts[] = {{"Water", "Sea, lakes and ponds", {19, -1}}, {"Sun on water", "The glitter path", {20, -1}}};
constexpr const char* kSubjects[] = {"Daylight", "Sky", "Clouds", "Water"};
constexpr const char* kHourWeather[] = {"Clear", "Cloudy", "Overcast", "Stormy", "Any weather"};
constexpr int kAll = 4;

// The six moments: where their edits go and their range starts (curve time; the next moment's ends it), the sentence's
// opening words, and where the picture puts the sun (fractions of it; sunY 0: down, the moon at moonX / moonY instead)
struct Moment {
    const char* name;
    const char* phrase;
    float c;
    IconId icon;
    float sunX, sunY, moonX, moonY;
};
constexpr Moment kMoments[] = {{"Night", "At night", 0.0f, IconId::MoonStar, 0.5f, 0.0f, 0.74f, 0.24f},
                               {"Dawn", "At dawn", 6.0f, IconId::Sunrise, 0.14f, 0.58f, 0.0f, 0.0f},
                               {"Morning", "In the morning", 8.0f, IconId::SunMedium, 0.3f, 0.34f, 0.0f, 0.0f},
                               {"Afternoon", "In the afternoon", 12.0f, IconId::SunDim, 0.5f, 0.22f, 0.0f, 0.0f},
                               {"Sunset", "At sunset", 18.0f, IconId::Sunset, 0.84f, 0.62f, 0.0f, 0.0f},
                               {"Evening", "In the evening", 19.5f, IconId::Moon, 0.96f, 0.0f, 0.22f, 0.3f}};
constexpr int kMomentCount = static_cast<int>(std::size(kMoments));

// What the page shows (render thread; a view, never saved)
struct HoursView {
    Page from = Page::Sun;
    int subject = 0, weather = 0, moment = 3;
    bool fine = false;    // Fine-tune by the hour open
    int part = -1;        // fine-tune's part (PartsOf(subject, apart)); -1: the whole subject
    bool one = false;     // a chip picked `part`: the moment's sliders change only it (Fine-tune opened alone leaves them on every part)
    float picked = -1.0f; // fine-tune's point (curve time; -1: none)
    int pickedFor = -1;   // the subject, part and moment picked was chosen for (another: choose again)
    bool apart = false;   // clouds: low and high layers apart
    bool menu = false, focusTime = false, copyMoment = false;
    bool drag = false;
    int axis = 0; // a point's drag: 0 not yet, 1 its hour, 2 its brightness
    ImVec2 press;
    float pressLum = 0.0f, pressMax = 1.0f;
    bool copyTo[4] = {};
    char time[8] = {}, pct[8] = {};
    float timeAt = -1.0f, pctAt = -1.0f; // the point a field is being typed for (-1: none)
} g_hv;

std::string ClockText(float h) {
    const int m = static_cast<int>(std::lround(h * 60.0f)) % 1440;
    return std::format("{}:{:02}", m / 60, m % 60);
}
// "18:00", "18", "18.30", "18h30" as clock hours (-1: not a time)
float ParseClock(const char* s) {
    int h = 0, m = 0;
    char sep = 0;
    const int n = std::sscanf(s, "%d%c%d", &h, &sep, &m);
    if (n == 1 && h >= 0 && h < 24) return static_cast<float>(h);
    if (n == 3 && (sep == ':' || sep == '.' || sep == 'h') && h >= 0 && h < 24 && m >= 0 && m < 60) return static_cast<float>(h) + static_cast<float>(m) / 60.0f;
    return -1.0f;
}
float WrapHour(float t) {
    t = std::fmod(t, 24.0f);
    return t < 0.0f ? t + 24.0f : t;
}
float HourGap(float a, float b) { // (around midnight too)
    const float d = std::fabs(WrapHour(a) - WrapHour(b));
    return std::min(d, 24.0f - d);
}
std::span<const HourPart> PartsOf(int subject, bool apart) {
    switch (subject) {
    case 0: return kLightParts;
    case 1: return kSkyHourParts;
    case 2: return apart ? std::span<const HourPart>(kCloudLayers) : std::span<const HourPart>(kCloudParts);
    default: return kWaterParts;
    }
}
std::vector<int> SlotsOf(int subject) {
    std::vector<int> out;
    for (const HourPart& p : PartsOf(subject, false))
        for (int s : p.s)
            if (s >= 0) out.push_back(s);
    return out;
}

// One frame's view of the edits
struct HourCtx {
    StyleSetting::State cur;
    Edits saved;
    bool seasons = false;
    float rise = 6.0f, set = 18.0f, now = -1.0f;
    int shown = 0;          // the weather drawn (All: Clear's)
    std::vector<int> edit;  // the weathers an edit goes to
};
HourCtx MakeCtx() {
    HourCtx x;
    x.cur = g_self->Style()->Get();
    x.saved = SavedEdits(x.cur.style);
    x.seasons = SeasonsInstalled();
    if (!x.seasons) g_hv.weather = 0;
    g_hv.weather = std::clamp(g_hv.weather, 0, kAll);
    x.shown = g_hv.weather == kAll ? 0 : g_hv.weather;
    if (g_hv.weather == kAll) x.edit = {0, 1, 2, 3};
    else x.edit = {g_hv.weather};
    SunTimes(x.rise, x.set);
    uintptr_t t = 0, sky = 0;
    ResolveWorld(t, sky);
    if (!t || !ReadF(t, x.now) || !(x.now >= 0.0f && x.now <= 24.0f)) x.now = -1.0f;
    return x;
}
// A curve's editable points: the player's, else the style's simplified (false: no curve, as with no world)
bool PointsOf(const Edits& e, const std::string& style, int w, int s, std::vector<Key>& pts, bool& wrap) {
    if (const CurveEdit* c = FindCurve(e, w, s)) {
        pts = c->keys, wrap = c->wrap;
        return true;
    }
    return HourPoints(HourBase(e, style, w, s), pts, wrap) && pts.size() >= 2;
}
void ValueAt(const Edits& e, const std::string& style, int w, int s, float t, float out[3]) {
    const std::vector<Key> keys = HourBase(e, style, w, s);
    float v[4] = {};
    if (keys.size() >= 2) EvalKeys(keys.data(), keys.data() + keys.size(), t, v);
    std::copy(v, v + 3, out);
}
// The point within kPointGap of t (-1: none)
int NearPoint(const std::vector<Key>& pts, float t, float gap = kPointGap) {
    int best = -1;
    float bestD = gap;
    for (size_t i = 0; i < pts.size(); i++)
        if (const float d = HourGap(pts[i].t, t); d < bestD || (d == bestD && best < 0 && d < gap)) best = static_cast<int>(i), bestD = d;
    return best;
}
bool StylePoint(const HourCtx& x, int w, int s, float t) {
    std::vector<Key> sp;
    bool sw = false;
    return PointsOf(x.saved, x.cur.style, w, s, sp, sw) && NearPoint(sp, t, 1e-3f) >= 0;
}
// Puts points into e; points equal to the style's leave no edit behind (the changed dots and Put back stay honest)
void StorePoints(Edits& e, const HourCtx& x, int w, int s, std::vector<Key> pts, bool wrap) {
    CurveEdit c{w, s, std::move(pts), wrap};
    if (!ValidCurve(c)) return;
    std::erase_if(e.curves, [&](const CurveEdit& o) { return o.weather == w && o.curve == s; });
    if (const CurveEdit* sv = FindCurve(x.saved, w, s)) {
        e.curves.push_back(c.keys == sv->keys && c.wrap == sv->wrap ? *sv : c);
        return;
    }
    std::vector<Key> sp;
    bool sw = false;
    if (!(HourPoints(HourBase(x.saved, x.cur.style, w, s), sp, sw) && sp == c.keys && sw == c.wrap)) e.curves.push_back(std::move(c));
}
// A part's colour at t (curve time): the point there, else a new one (the curve keeps its picture around it)
bool SetAt(Edits& e, const HourCtx& x, int w, int s, float t, const float rgb[3]) {
    std::vector<Key> pts;
    bool wrap = false;
    if (!PointsOf(e, x.cur.style, w, s, pts, wrap)) return false;
    int i = NearPoint(pts, t);
    if (i < 0) i = InsertPoint(pts, wrap, WrapHour(t));
    if (i < 0) return false;
    for (int c = 0; c < 3; c++) pts[static_cast<size_t>(i)].rgba[c] = std::clamp(rgb[c], 0.0f, 16.0f);
    StorePoints(e, x, w, s, std::move(pts), wrap);
    return true;
}
// A part back to the style at t: a style point gets the style's colour, an added one goes
void PutBackAt(Edits& e, const HourCtx& x, int w, int s, float t) {
    std::vector<Key> pts, sp;
    bool wrap = false, sw = false;
    if (!PointsOf(e, x.cur.style, w, s, pts, wrap)) return;
    const int i = NearPoint(pts, t);
    if (i < 0) return;
    const bool styled = PointsOf(x.saved, x.cur.style, w, s, sp, sw);
    if (const int j = styled ? NearPoint(sp, pts[static_cast<size_t>(i)].t, 1e-3f) : -1; j >= 0) pts[static_cast<size_t>(i)] = sp[static_cast<size_t>(j)];
    else if (pts.size() > 2) pts.erase(pts.begin() + i);
    StorePoints(e, x, w, s, std::move(pts), wrap);
}
bool CurveChanged(const Edits& a, const Edits& b, int w, int s) {
    const CurveEdit *x = FindCurve(a, w, s), *y = FindCurve(b, w, s);
    return x && y ? !(x->keys == y->keys && x->wrap == y->wrap) : x != y;
}
bool WeatherChanged(const HourCtx& x, int w, int subject) {
    for (int s : SlotsOf(subject))
        if (CurveChanged(x.cur.edits, x.saved, w, s)) return true;
    return false;
}
bool ChangedAt(const HourCtx& x, int subject, float t) {
    for (int w : x.edit)
        for (int s : SlotsOf(subject)) {
            float a[3], b[3];
            ValueAt(x.cur.edits, x.cur.style, w, s, t, a);
            ValueAt(x.saved, x.cur.style, w, s, t, b);
            for (int c = 0; c < 3; c++)
                if (std::fabs(a[c] - b[c]) > 1e-4f) return true;
        }
    return false;
}
// Moves the subject's points at `from` (curve time) to the clock hour `hour`, each kept between its neighbours; the new time
float MoveHour(Edits& e, const HourCtx& x, const std::vector<int>& slots, float from, float hour) {
    float moved = from;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            float lo, hi;
            if (!PointsOf(e, x.cur.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, from, 1e-3f);
            if (i < 0 || !PointRange(pts, static_cast<size_t>(i), wrap, lo, hi)) continue;
            const float t = PointTimeOf(hour, x.rise, x.set, pts[static_cast<size_t>(i)].t, lo, hi);
            if (w == x.shown) moved = t;
            pts[static_cast<size_t>(i)].t = t;
            StorePoints(e, x, w, s, std::move(pts), wrap);
        }
    return moved;
}
// Removes the point at t (curve time) from these curves; styleToo: also a style's own point. False when a curve would
// keep fewer than two
bool RemoveHour(Edits& e, const HourCtx& x, const std::vector<int>& slots, float t, bool styleToo) {
    bool any = false;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.cur.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, t, 1e-3f);
            if (i < 0 || pts.size() <= 2 || (!styleToo && StylePoint(x, w, s, t))) continue;
            pts.erase(pts.begin() + i);
            StorePoints(e, x, w, s, std::move(pts), wrap);
            any = true;
        }
    return any;
}
bool KeepHour(Edits& e, const HourCtx& x, const std::vector<int>& slots, float t) {
    bool any = false;
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.cur.style, w, s, pts, wrap) || NearPoint(pts, t) >= 0 || InsertPoint(pts, wrap, WrapHour(t)) < 0) continue;
            StorePoints(e, x, w, s, std::move(pts), wrap);
            any = true;
        }
    return any;
}
// One weather's subject copied over others (each to its own points)
void CopyWeather(Edits& e, const HourCtx& x, int from, const bool* to, int subject) {
    for (int s : SlotsOf(subject)) {
        std::vector<Key> pts;
        bool wrap = false;
        if (!PointsOf(x.cur.edits, x.cur.style, from, s, pts, wrap)) continue;
        for (int w = 0; w < 4; w++)
            if (to[w] && w != from) StorePoints(e, x, w, s, pts, wrap);
    }
}
std::string WeatherList(const bool* to, int except) {
    std::string out;
    for (int w = 0; w < 4; w++)
        if (to[w] && w != except) out += (out.empty() ? "" : ", ") + std::string(I18n::Tr(kHourWeather[w]));
    return out;
}
void Report(const char* what, float t, const HourCtx& x) {
    const std::string at = ClockText(ClockOf(t, x.rise, x.set));
    ApexUi::ReportChange(I18n::Trf("{} at {} \xC2\xB7 {}", I18n::Tr(what), at, I18n::Tr(kHourWeather[g_hv.weather])).c_str());
}

ImU32 ColourAt(const HourCtx& x, int s, float t) {
    float v[3];
    ValueAt(x.cur.edits, x.cur.style, x.shown, s, t, v);
    return HourColour(v);
}
ImU32 U32(unsigned rgb, float alpha = 1.0f) { return ImGui::GetColorU32(VioletTheme::Col(rgb, alpha)); }
float Luma(const float* v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; }
float SmallSize() { return ImGui::GetFontSize() * ApexUi::kSmallScale; }
ImVec2 SmallText(const char* text) { return ImGui::GetFont()->CalcTextSizeA(SmallSize(), FLT_MAX, 0.0f, text); }
void DrawSmall(ImDrawList* dl, ImVec2 p, ImU32 col, const char* text) { dl->AddText(ImGui::GetFont(), SmallSize(), p, col, text); }
void SmallMuted(const std::string& text) {
    ImGui::PushFont(nullptr, VioletTheme::BaseFontSize() * ApexUi::kSmallScale);
    ImGui::PushStyleColor(ImGuiCol_Text, VioletTheme::Col(VioletTheme::kTextMuted));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();
}
// Places the cursor at screen p and ends the custom drawing above it with an item h tall
void Advance(ImVec2 p, float w, float h) {
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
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

constexpr IconId kSubjectIcon[] = {IconId::Contrast, IconId::CloudSun, IconId::Cloud, IconId::Waves};
constexpr int kMainPart[] = {0, 4, 0, 0}; // the part the day strip and the sentence show: Sunlight, Horizon, Lit side, Water
constexpr const char* kSentence[] = {"{} the sunlight is {}", "{} the horizon by the sun glows {}", "{} the lit side of the clouds is {}", "{} the water is {}"};
constexpr const char* kSkyAfterDark = "{} the horizon glows {}"; // (Night and Evening: the sun is down)
constexpr const char* kLightAfterDark = "{} the light is {}";
// The light is named for the moment: Daylight, or Night light once the sun is down (as the Sun and Night cards that open it)
const char* SubjectName(int subject) { return subject == 0 && kMoments[g_hv.moment].sunY <= 0.0f ? "Night light" : kSubjects[subject]; }
constexpr int kWeatherOrder[] = {kAll, 0, 1, 2, 3};
constexpr IconId kWeatherIcon[] = {IconId::Sun, IconId::CloudSun, IconId::Cloud, IconId::CloudRain, IconId::Layers};
int MainSlot(int subject) { return PartsOf(subject, false)[static_cast<size_t>(kMainPart[subject])].s[0]; }

// ---- The sentence's pills ----
constexpr float kPillH = 28.0f, kPillPad = 10.0f, kPillGap = 6.0f;
float PillWidth(const char* text) {
    const float u = ApexUi::Unit();
    return (kPillPad + ApexUi::kIconSmall + kPillGap + kPillGap + 12.0f + kPillPad - 2.0f) * u + ImGui::CalcTextSize(text).x;
}
// A pill that opens a list: its icon, words and chevron; true on a click (the caller opens its list)
bool Pill(const char* id, IconId icon, const char* text) {
    const float u = ApexUi::Unit(), h = kPillH * u, w = PillWidth(text), is = ApexUi::kIconSmall * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(held ? 0x2E2E2E : hovered ? 0x262626 : VioletTheme::kSelectedBg), h * 0.5f);
    ApexUi::DrawIcon(dl, icon, ImVec2(p.x + kPillPad * u, p.y + (h - is) * 0.5f), is, U32(VioletTheme::kAccentLight));
    const float tx = p.x + (kPillPad + kPillGap) * u + is;
    dl->AddText(ImVec2(tx, p.y + (h - ImGui::GetFontSize()) * 0.5f), U32(VioletTheme::kText), text);
    const float cs = 12.0f * u;
    ApexUi::DrawIcon(dl, IconId::ChevronDown, ImVec2(p.x + w - (kPillPad - 2.0f) * u - cs, p.y + (h - cs) * 0.5f), cs, U32(hovered ? VioletTheme::kText : VioletTheme::kTextMuted));
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}
// A list's item: a check after the picked one, a light dot after a changed one
bool Choice(const char* label, IconId icon, bool picked, bool changed = false) {
    const bool clicked = ApexUi::ActionMenuItem(label, icon);
    const float u = ApexUi::Unit(), is = ApexUi::kIconSmall * u;
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const float cy = (mn.y + mx.y) * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (picked) ApexUi::DrawIcon(dl, IconId::Check, ImVec2(mx.x - 10.0f * u - is, cy - is * 0.5f), is, U32(VioletTheme::kAccentLight));
    else if (changed) dl->AddCircleFilled(ImVec2(mx.x - 10.0f * u - is * 0.5f, cy), 3.0f * u, U32(VioletTheme::kAccentLight));
    return clicked;
}

bool Link(const char* id, const char* text, IconId icon = IconId::None) {
    const float u = ApexUi::Unit(), is = icon != IconId::None ? ApexUi::kIconSmall * u : 0.0f, gap = is > 0.0f ? 6.0f * u : 0.0f;
    const ImVec2 ts = ImGui::CalcTextSize(text), p = ImGui::GetCursorScreenPos();
    const float h = std::max(ts.y, is);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(is + gap + ts.x, h), ImGuiButtonFlags_EnableNav);
    const ImU32 col = U32(ImGui::IsItemHovered() ? VioletTheme::kText : VioletTheme::kAccentLight);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (is > 0.0f) ApexUi::DrawIcon(dl, icon, ImVec2(p.x, p.y + (h - is) * 0.5f), is, col);
    dl->AddText(ImVec2(p.x + is + gap, p.y + (h - ts.y) * 0.5f), col, text);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    return clicked;
}

// "Change [Sky] at [Sunset]" / "in [Clear]" ("for [Any weather]"), each word kept with its pill, wrapped as the width needs,
// then "Put back sunset" at the end of the last line while the moment is changed
void SentencePills(const HourCtx& x, StyleSetting::State& st, bool& put) {
    const float u = ApexUi::Unit(), h = kPillH * u, gap = kPillGap * u;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float right = o.x + ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cx = o.x, cy = o.y;
    const auto place = [&](float w, bool newLine) {
        if (cx > o.x && (newLine || cx + w > right)) cx = o.x, cy += h + ApexUi::kSpace2 * u;
        const ImVec2 at(cx, cy);
        cx += w + ApexUi::kSpace2 * u;
        return at;
    };
    const auto word = [&](ImVec2 at, const char* text) {
        dl->AddText(ImVec2(at.x, at.y + (h - ImGui::GetFontSize()) * 0.5f), U32(VioletTheme::kTextMuted), text);
        return at.x + ImGui::CalcTextSize(text).x + gap;
    };
    const auto group = [&](const char* lead, const char* id, IconId icon, const char* text, bool newLine) {
        ImVec2 at = place(ImGui::CalcTextSize(lead).x + gap + PillWidth(text), newLine);
        at.x = word(at, lead);
        ImGui::SetCursorScreenPos(at);
        return Pill(id, icon, text);
    };
    const char* subject = I18n::Tr(SubjectName(g_hv.subject));
    if (group(I18n::Tr("Change"), "##Subject", kSubjectIcon[g_hv.subject], subject, false)) ImGui::OpenPopup("SubjectList");
    const Moment& m = kMoments[g_hv.moment];
    if (group(I18n::Tr("at"), "##Moment", m.icon, I18n::Tr(m.name), false)) ImGui::OpenPopup("MomentList");
    if (x.seasons) {
        const int w = g_hv.weather;
        if (group(I18n::Tr(w == kAll ? "for" : "in"), "##Weather", kWeatherIcon[w], I18n::Tr(kHourWeather[w]), true)) ImGui::OpenPopup("WeatherList");
    }
    // the moment back to the style's, every part of the subject: right-aligned on the last line, or under it
    if (ChangedAt(x, g_hv.subject, m.c)) {
        const std::string text = I18n::Trf("Put back {}", SkyLight::LowerInList(I18n::Tr(m.name)));
        const float lw = ApexUi::kIconSmall * u + 6.0f * u + ImGui::CalcTextSize(text.c_str()).x, lh = std::max(ImGui::GetTextLineHeight(), ApexUi::kIconSmall * u);
        if (cx + lw > right) cx = o.x, cy += h + ApexUi::kSpace2 * u;
        ImGui::SetCursorScreenPos(ImVec2(right - lw, cy + (h - lh) * 0.5f));
        if (Link("##MomentBack", text.c_str(), IconId::Undo2)) {
            for (int w : x.edit)
                for (int s : SlotsOf(g_hv.subject)) PutBackAt(st.edits, x, w, s, m.c);
            put = true;
            ApexUi::ReportChange(I18n::Trf("Moment put back \xC2\xB7 {}", I18n::Tr(kHourWeather[g_hv.weather])).c_str());
        }
    }
    Advance(ImVec2(o.x, cy + h), 0.0f, 0.0f);
    // the lists
    const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
    if (ApexUi::BeginActionMenu("SubjectList", I18n::Tr("Change"))) {
        for (int i = 0; i < 4; i++)
            if (Choice(SubjectName(i), kSubjectIcon[i], i == g_hv.subject)) g_hv.subject = i, g_hv.part = -1, g_hv.one = g_hv.fine = false, ImGui::CloseCurrentPopup();
        ApexUi::EndActionMenu();
    }
    if (ApexUi::BeginActionMenu("MomentList", I18n::Tr("Time of day"))) {
        for (int i = 0; i < kMomentCount; i++)
            if (Choice(kMoments[i].name, kMoments[i].icon, i == g_hv.moment, ChangedAt(x, g_hv.subject, kMoments[i].c))) g_hv.moment = i, ImGui::CloseCurrentPopup();
        ApexUi::EndActionMenu();
    }
    if (ApexUi::BeginActionMenu("WeatherList", I18n::Tr("Weather"))) {
        for (int w : kWeatherOrder)
            if (Choice(kHourWeather[w], kWeatherIcon[w], w == g_hv.weather, w < 4 && WeatherChanged(x, w, g_hv.subject))) g_hv.weather = w, ImGui::CloseCurrentPopup();
        ApexUi::EndActionMenu();
    }
}

// ---- The day strip: the main part's colour through 24 h, the moment's range, now, sunrise and sunset ----
void DayStrip(const HourCtx& x) {
    const float u = ApexUi::Unit(), W = ImGui::GetContentRegionAvail().x, H = 26.0f * u, r = H * 0.5f;
    const float is = 12.0f * u, fs = SmallSize(), under = ApexUi::kSpace1 * u + std::fmax(is, fs);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto xOfClock = [&](float h) { return p.x + WrapHour(h) / 24.0f * W; };
    ImGui::InvisibleButton("##Day", ImVec2(W, H), ImGuiButtonFlags_EnableNav);
    const ImGuiID id = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    const auto momentAtX = [&](float mx) { return MomentAt(CurveTimeOf(std::clamp((mx - p.x) / W, 0.0f, 0.9999f) * 24.0f, x.rise, x.set)); };
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) g_hv.moment = momentAtX(io.MousePos.x);
    if (hovered) ApexUi::Tooltip(kMoments[momentAtX(io.MousePos.x)].name);
    if (ImGui::IsItemFocused()) {
        for (ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_Home, ImGuiKey_End}) ImGui::SetKeyOwner(k, id);
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, id)) g_hv.moment = (g_hv.moment + kMomentCount - 1) % kMomentCount;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, id)) g_hv.moment = (g_hv.moment + 1) % kMomentCount;
        if (ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, id)) g_hv.moment = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_End, ImGuiInputFlags_None, id)) g_hv.moment = kMomentCount - 1;
    }
    // the band: per pixel column, the curve at the column's clock hour; the round ends cut column by column
    const std::vector<Key> keys = HourBase(x.cur.edits, x.cur.style, x.shown, MainSlot(g_hv.subject));
    const int cols = std::max(1, static_cast<int>(W));
    for (int i = 0; i < cols; i++) {
        const float x0 = p.x + W * static_cast<float>(i) / static_cast<float>(cols), x1 = p.x + W * static_cast<float>(i + 1) / static_cast<float>(cols);
        const float dx = std::min(0.5f * (x0 + x1) - p.x, p.x + W - 0.5f * (x0 + x1));
        const float inset = dx < r ? r - std::sqrt(std::max(0.0f, r * r - (r - dx) * (r - dx))) : 0.0f;
        float v[4] = {};
        if (keys.size() >= 2) EvalKeys(keys.data(), keys.data() + keys.size(), CurveTimeOf((static_cast<float>(i) + 0.5f) / static_cast<float>(cols) * 24.0f, x.rise, x.set), v);
        dl->AddRectFilled(ImVec2(x0, p.y + inset), ImVec2(x1, p.y + H - inset), BandColour(v));
    }
    dl->AddRect(p, ImVec2(p.x + W, p.y + H), IM_COL32(255, 255, 255, 36), r, 0, 1.0f); // (its shape reads where the colour is the card's)
    // the moment's range: a light handle over the band, round as the band (around midnight in two pieces)
    float lo, hi;
    MomentRange(g_hv.moment, lo, hi);
    float a = WrapHour(ClockOf(lo, x.rise, x.set)), b = WrapHour(ClockOf(hi, x.rise, x.set));
    if (b <= a) b += 24.0f;
    dl->PushClipRect(ImVec2(p.x - 4.0f * u, p.y - 4.0f * u), ImVec2(p.x + W + 4.0f * u, p.y + H + 4.0f * u), true);
    for (const float shift : {0.0f, -24.0f}) {
        const float xa = p.x + (a + shift) / 24.0f * W, xb = p.x + (b + shift) / 24.0f * W;
        if (xb < p.x || xa > p.x + W) continue;
        float x0 = std::max(xa, p.x), x1 = std::min(xb, p.x + W);
        if (x1 - x0 < 16.0f * u) x0 = (x0 + x1) * 0.5f - 8.0f * u, x1 = x0 + 16.0f * u;
        dl->AddRect(ImVec2(x0, p.y - 2.0f * u), ImVec2(x1, p.y + H + 2.0f * u), U32(VioletTheme::kAccentLight), r + 2.0f * u, 0, 2.0f * u);
    }
    dl->PopClipRect();
    if (x.now >= 0.0f) {
        const float nx = std::round(xOfClock(x.now));
        dl->AddRectFilled(ImVec2(nx - 2.0f * u, p.y + 4.0f * u), ImVec2(nx + 2.0f * u, p.y + H - 4.0f * u), IM_COL32(0, 0, 0, 90), 2.0f * u); // (readable on light colours)
        dl->AddRectFilled(ImVec2(nx - 1.0f * u, p.y + 5.0f * u), ImVec2(nx + 1.0f * u, p.y + H - 5.0f * u), IM_COL32(255, 255, 255, 230), 1.0f * u);
    }
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, id);
    // sunrise and sunset under it, each icon and time centred on its hour
    const ImU32 muted = U32(VioletTheme::kTextMuted);
    const float y = p.y + H + ApexUi::kSpace1 * u;
    for (const auto& [h, icon] : {std::pair{x.rise, IconId::Sunrise}, std::pair{x.set, IconId::Sunset}}) {
        const std::string t = ClockText(WrapHour(h));
        const float gw = is + 4.0f * u + SmallText(t.c_str()).x;
        const float gx = std::clamp(xOfClock(h) - gw * 0.5f, p.x, p.x + W - gw);
        ApexUi::DrawIcon(dl, icon, ImVec2(gx, y + (under - ApexUi::kSpace1 * u - is) * 0.5f), is, muted);
        DrawSmall(dl, ImVec2(gx + is + 4.0f * u, y + (under - ApexUi::kSpace1 * u - fs) * 0.5f), muted, t.c_str());
    }
    Advance(ImVec2(p.x, p.y + H), W, under);
}

// ---- The sentence: what the main part looks like at the moment, and how far from the style ----
const char* HueName(float h) {
    return h < 12.0f ? "red" : h < 38.0f ? "orange" : h < 50.0f ? "gold" : h < 68.0f ? "yellow" : h < 160.0f ? "green" : h < 195.0f ? "teal"
         : h < 255.0f ? "blue" : h < 290.0f ? "violet" : h < 340.0f ? "pink" : "red";
}
// (a light is "white" or "neutral", never "grey": grey stays for the sky, clouds and water)
std::string ColourWord(const float* v, bool light) {
    const float m = HourScale(v), r = std::clamp(v[0] / m, 0.0f, 1.0f), g = std::clamp(v[1] / m, 0.0f, 1.0f), b = std::clamp(v[2] / m, 0.0f, 1.0f);
    float h = 0.0f, s = 0.0f, val = 0.0f;
    ImGui::ColorConvertRGBtoHSV(r, g, b, h, s, val);
    if (s < 0.14f && light) return val > 0.82f ? I18n::Tr("white") : val > 0.06f ? I18n::Tr("neutral") : I18n::Tr("black");
    if (s < 0.14f) return val > 0.82f ? I18n::Tr("white") : val > 0.3f ? I18n::Tr("grey") : val > 0.06f ? I18n::Trf("dark {}", I18n::Tr("grey")) : I18n::Tr("black");
    const char* name = I18n::Tr(HueName(h * 360.0f));
    if (val < 0.3f) return I18n::Trf("dark {}", name);
    if (s < 0.4f) return I18n::Trf("pale {}", name);
    if (s > 0.75f && val < 0.75f) return I18n::Trf("deep {}", name);
    return name;
}
// The colour the word is painted in: its hue, bright enough to read on the card
ImU32 WordColour(const float* v) {
    const float m = HourScale(v);
    float h = 0.0f, s = 0.0f, val = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f;
    ImGui::ColorConvertRGBtoHSV(std::clamp(v[0] / m, 0.0f, 1.0f), std::clamp(v[1] / m, 0.0f, 1.0f), std::clamp(v[2] / m, 0.0f, 1.0f), h, s, val);
    ImGui::ColorConvertHSVtoRGB(h, std::min(s, 0.8f), std::max(val, 0.78f), r, g, b);
    return ImGui::GetColorU32(ImVec4(r, g, b, 1.0f));
}
std::string Difference(const MomentLook& look) {
    std::vector<std::string> d;
    const auto add = [&](const char* word, bool little) { d.push_back(little ? I18n::Trf("a little {}", I18n::Tr(word)) : std::string(I18n::Tr(word))); };
    if (look.warmth >= 5.0f) add("warmer", look.warmth < 25.0f);
    else if (look.warmth <= -5.0f) add("cooler", look.warmth > -25.0f);
    if (look.brightness >= 1.05f) add("brighter", look.brightness < 1.25f);
    else if (look.brightness <= 0.95f) add("darker", look.brightness > 0.8f);
    if (look.strength >= 1.1f) add("more vivid", look.strength < 1.3f);
    else if (look.strength <= 0.9f) add("greyer", look.strength > 0.75f);
    if (d.empty()) return I18n::Tr(", as in the style.");
    std::string list = d.back();
    if (d.size() >= 2) list = I18n::Trf("{} and {}", d[d.size() - 2], d.back());
    if (d.size() == 3) list = d[0] + ", " + list;
    return I18n::Trf(", {} than the style.", list);
}
// Wrapped text whose one part (between \x01 and \x02) is in its own colour; words wrap at spaces, a word wider than the
// line (scripts without spaces) at any character
void RichText(const std::string& text, ImU32 colour) {
    const float W = ImGui::GetContentRegionAvail().x, lh = ImGui::GetTextLineHeight(), sp = ImGui::CalcTextSize(" ").x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    float cx = 0.0f, cy = 0.0f;
    bool tinted = false;
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\x01' || text[i] == '\x02') {
            tinted = text[i] == '\x01';
            i++;
            continue;
        }
        if (text[i] == ' ') {
            cx += sp;
            i++;
            continue;
        }
        size_t e = i;
        while (e < text.size() && text[e] != ' ' && text[e] != '\x01' && text[e] != '\x02') e++;
        const char *s = text.data() + i, *end = text.data() + e;
        float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s, end).x;
        if (cx > 0.0f && cx + w > W) cx = 0.0f, cy += lh;
        while (w > W - cx && end - s > 1) { // too wide for a line: as many characters as fit
            const char* cut = font->CalcWordWrapPosition(fs, s, end, W - cx);
            if (cut <= s) cut = s + 1;
            dl->AddText(font, fs, ImVec2(p.x + cx, p.y + cy), tinted ? colour : U32(VioletTheme::kText), s, cut);
            s = cut, cx = 0.0f, cy += lh;
            w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s, end).x;
        }
        dl->AddText(font, fs, ImVec2(p.x + cx, p.y + cy), tinted ? colour : U32(VioletTheme::kText), s, end);
        cx += w;
        i = e;
    }
    Advance(p, W, cy + lh);
}
void ResultSentence(const HourCtx& x, const MomentLook& look) {
    const Moment& m = kMoments[g_hv.moment];
    float v[3];
    ValueAt(x.cur.edits, x.cur.style, x.shown, MainSlot(g_hv.subject), m.c, v);
    const bool dark = kMoments[g_hv.moment].sunY <= 0.0f;
    const char* sentence = dark && g_hv.subject == 1 ? kSkyAfterDark : dark && g_hv.subject == 0 ? kLightAfterDark : kSentence[g_hv.subject];
    const std::string text = I18n::Trf(sentence, I18n::Tr(m.phrase), "\x01" + ColourWord(v, g_hv.subject == 0) + "\x02") + Difference(look);
    RichText(text, WordColour(v));
    float lo, hi;
    MomentRange(g_hv.moment, lo, hi);
    ApexUi::Gap(2.0f);
    SmallMuted(ClockText(ClockOf(lo, x.rise, x.set)) + " \xE2\x80\x93 " + ClockText(ClockOf(hi, x.rise, x.set)));
}

// ---- The parts of the subject: one chip each with its colour at the moment; a click picks it (the sliders and Fine-tune
// change only it), a click on the picked one goes back to every part; above them, what the sliders change ----
void PickPart(int part) { g_hv.part = part, g_hv.one = g_hv.fine = true; }
bool OnePart() { return g_hv.one && g_hv.part >= 0; }
// The curve slots the moment's sliders change: the picked part's, or every part of the subject
std::vector<int> PickedSlots() {
    if (!OnePart()) return SlotsOf(g_hv.subject);
    const std::span<const HourPart> parts = PartsOf(g_hv.subject, g_hv.subject == 2 && g_hv.apart);
    const HourPart& q = parts[std::min(static_cast<size_t>(g_hv.part), parts.size() - 1)];
    std::vector<int> s{q.s[0]};
    if (q.s[1] >= 0) s.push_back(q.s[1]);
    return s;
}
void PartChips(const HourCtx& x) {
    const float u = ApexUi::Unit(), h = kPillH * u, dot = 12.0f * u, pad = 10.0f * u, gap = ApexUi::kSpace2 * u;
    const float t = kMoments[g_hv.moment].c, right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const std::span<const HourPart> list = PartsOf(g_hv.subject, g_hv.subject == 2 && g_hv.apart);
    const bool one = OnePart() && static_cast<size_t>(g_hv.part) < list.size();
    SmallMuted(one ? I18n::Trf("Changing: {}", I18n::Tr(list[static_cast<size_t>(g_hv.part)].name)) : std::string(I18n::Tr("Changing: all parts")));
    ApexUi::Gap(ApexUi::kSpace2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    float cx = o.x, cy = o.y;
    for (size_t i = 0; i < list.size(); i++) {
        const HourPart& q = list[i];
        const char* name = I18n::Tr(q.name);
        const float w = pad + dot + kPillGap * u + ImGui::CalcTextSize(name).x + pad;
        if (cx > o.x && cx + w > right) cx = o.x, cy += h + gap;
        ImGui::SetCursorScreenPos(ImVec2(cx, cy));
        ImGui::PushID(static_cast<int>(i));
        const bool on = OnePart() && g_hv.part == static_cast<int>(i);
        if (ImGui::InvisibleButton("##Part", ImVec2(w, h), ImGuiButtonFlags_EnableNav)) {
            if (on) g_hv.one = g_hv.fine = false, g_hv.part = -1;
            else PickPart(static_cast<int>(i));
        }
        ImGui::PopID();
        const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        ApexUi::Tooltip(q.help);
        const ImVec2 a(cx, cy), b(cx + w, cy + h);
        dl->AddRectFilled(a, b, on ? U32(VioletTheme::kAccent, 0.22f) : U32(held ? 0x2E2E2E : hovered ? 0x262626 : VioletTheme::kSelectedBg), h * 0.5f);
        if (on) dl->AddRect(a, b, U32(VioletTheme::kAccentLight, 0.85f), h * 0.5f, 0, 1.0f * u);
        const ImVec2 c(cx + pad + dot * 0.5f, cy + h * 0.5f);
        dl->AddCircleFilled(c, dot * 0.5f, ColourAt(x, q.s[0], t));
        dl->AddCircle(c, dot * 0.5f, IM_COL32(255, 255, 255, 60), 0, 1.0f);
        dl->AddText(ImVec2(cx + pad + dot + kPillGap * u, cy + (h - ImGui::GetFontSize()) * 0.5f), U32(on || hovered ? VioletTheme::kText : VioletTheme::kTextMuted), name);
        ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
        cx += w + gap;
    }
    Advance(o, 0.0f, cy + h - o.y);
}

// ---- Warmth, Brightness and Color strength at the moment: of the picked part, or every part of the subject together ----
void MomentSliders(const HourCtx& x, StyleSetting::State& st, bool& put, const std::vector<int>& slots, const MomentLook& look) {
    const bool all = !OnePart();
    const float t = kMoments[g_hv.moment].c;
    const auto colours = [&](int w, std::vector<std::array<float, 3>>& y, std::vector<std::array<float, 3>>& s) {
        y.resize(slots.size()), s.resize(slots.size());
        for (size_t i = 0; i < slots.size(); i++) {
            ValueAt(st.edits, x.cur.style, w, slots[i], t, y[i].data());
            ValueAt(x.saved, x.cur.style, w, slots[i], t, s[i].data());
        }
    };
    const auto apply = [&](int which, float v, const char* name) {
        const bool styleView = ApexUi::SliderWasReset() && (which == 0 || look.warmth == 0.0f) && (which == 1 || look.brightness == 1.0f) &&
                               (which == 2 || look.strength == 1.0f);
        if (styleView) {
            for (int w : x.edit)
                for (int s : slots) PutBackAt(st.edits, x, w, s, t);
        } else {
            for (int w : x.edit) {
                std::vector<std::array<float, 3>> y, s;
                colours(w, y, s);
                auto* yp = reinterpret_cast<float(*)[3]>(y.data());
                const auto* sp = reinterpret_cast<const float(*)[3]>(s.data());
                const MomentLook from = ReadMoment(yp, sp, static_cast<int>(y.size()));
                MomentLook to = from;
                if (which == 0) to.warmth = std::clamp(from.warmth + v - look.warmth, -100.0f, 100.0f);
                else if (which == 1) to.brightness = look.brightness > 1e-4f ? from.brightness * v / look.brightness : v;
                else to.strength = look.strength > 1e-4f ? from.strength * v / look.strength : v;
                ApplyMoment(yp, sp, static_cast<int>(y.size()), from, to);
                for (size_t i = 0; i < slots.size(); i++) SetAt(st.edits, x, w, slots[i], t, y[i].data());
            }
        }
        put = true;
        Report(name, t, x);
    };
    {
        float v = look.warmth;
        char text[16];
        std::snprintf(text, sizeof text, v > 0.5f ? "+%.0f" : "%.0f", v);
        ApexUi::SliderOptions o;
        o.valueText = text;
        o.defaultValue = 0.0f;
        WarmthLook(o);
        ApexUi::SetNextRowInfo(all ? "Cool \xE2\x86\x90 \xE2\x86\x92 Warm, every part together" : "Cool \xE2\x86\x90 \xE2\x86\x92 Warm, this part only");
        if (ApexUi::Slider("Warmth", &v, -100.0f, 100.0f, o)) apply(0, v, "Warmth");
    }
    const auto percent = [&](int which, const char* name, const char* info, const char* oneInfo, float value, float max, const char* left, const char* right) {
        float v = value;
        char text[16];
        std::snprintf(text, sizeof text, "%.0f%%", v * 100.0f);
        ApexUi::SliderOptions o;
        o.valueText = text;
        o.defaultValue = 1.0f;
        o.leftLabel = left;
        o.rightLabel = right;
        ApexUi::SetNextRowInfo(all ? info : oneInfo);
        if (ApexUi::Slider(name, &v, 0.0f, max, o)) apply(which, v, name);
    };
    percent(1, "Brightness", "Every part brighter or darker together", "This part brighter or darker", look.brightness, 3.0f, nullptr, nullptr);
    percent(2, "Color strength", "Grey \xE2\x86\x90 \xE2\x86\x92 Vivid, every part together", "Grey \xE2\x86\x90 \xE2\x86\x92 Vivid, this part only", look.strength, 2.0f, "Grey", "Vivid");
}

// ---- Fine-tune by the hour: one part's points around the moment ----
// The clock hours shown: the moment's range with at least half an hour each side, whole hours at the ends (h1 > h0)
void FineView(const HourCtx& x, float& h0, float& h1) {
    float lo, hi;
    MomentRange(g_hv.moment, lo, hi);
    const float a = WrapHour(ClockOf(lo, x.rise, x.set));
    float b = WrapHour(ClockOf(hi, x.rise, x.set));
    if (b <= a) b += 24.0f;
    const float pad = std::max(0.5f, (3.0f - (b - a)) * 0.5f);
    h0 = std::floor(a - pad), h1 = std::ceil(b + pad);
}
// A clock hour inside [h0, h1] (it or a day away); false: outside
bool InView(float h0, float h1, float clock, float& out) {
    for (const float k : {clock, clock - 24.0f, clock + 24.0f})
        if (k >= h0 - 1e-4f && k <= h1 + 1e-4f) return out = k, true;
    return false;
}
// A point scaled in every weather the edit goes to (its brightness), or set to a grey when it is black
void ScaleHour(Edits& e, const HourCtx& x, const std::vector<int>& slots, float t, float f, float grey) {
    for (int w : x.edit)
        for (int s : slots) {
            std::vector<Key> pts;
            bool wrap = false;
            if (!PointsOf(e, x.cur.style, w, s, pts, wrap)) continue;
            const int i = NearPoint(pts, t, 1e-3f);
            if (i < 0) continue;
            float* v = pts[static_cast<size_t>(i)].rgba;
            const bool black = Luma(v) < 1e-5f;
            for (int c = 0; c < 3; c++) v[c] = std::clamp(black ? grey : v[c] * f, 0.0f, 16.0f);
            StorePoints(e, x, w, s, std::move(pts), wrap);
        }
}
// A part's colour at t in every weather; a cloud part's second layer follows by the same factor
void SetPartAt(Edits& e, const HourCtx& x, const HourPart& part, float t, const float rgb[3], bool reset) {
    for (int w : x.edit) {
        float old[3];
        ValueAt(e, x.cur.style, w, part.s[0], t, old);
        if (reset) PutBackAt(e, x, w, part.s[0], t);
        else SetAt(e, x, w, part.s[0], t, rgb);
        if (part.s[1] < 0) continue;
        if (reset) {
            PutBackAt(e, x, w, part.s[1], t);
            continue;
        }
        float v[3];
        ValueAt(e, x.cur.style, w, part.s[1], t, v);
        for (int c = 0; c < 3; c++) v[c] = old[c] > 1e-4f ? v[c] * rgb[c] / old[c] : rgb[c];
        SetAt(e, x, w, part.s[1], t, v);
    }
}
// A field of the picked point (its hour or its brightness): what is typed applies on Enter or on leaving the field, to
// the point it was typed for (a click on another point leaves this one first); shown: its text while not typed in
template <class Apply> void PointField(const char* id, char (&buf)[8], float& at, const std::string& shown, float width, Apply apply) {
    if (ImGui::GetActiveID() != ImGui::GetID(id) && at < 0.0f) std::snprintf(buf, sizeof buf, "%s", shown.c_str());
    ImGui::SetNextItemWidth(width);
    const bool enter = ImGui::InputText(id, buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::IsItemActivated()) at = g_hv.picked;
    if ((enter || ImGui::IsItemDeactivatedAfterEdit()) && at >= 0.0f) apply(std::exchange(at, -1.0f), static_cast<const char*>(buf));
    if (ImGui::IsItemDeactivated()) at = -1.0f;
}
// The Exact field of a point's colour: R, G, B the game's values, up to twice the curve's brightest (at least 2)
float ExactScale(const std::vector<Key>& pts, const float* style) {
    float m = std::max({1.0f, style[0], style[1], style[2]});
    for (const Key& k : pts) m = std::max(m, HourScale(k.rgba));
    return std::min(16.0f, std::max(2.0f, 2.0f * m));
}
// A text link in the light accent (an icon before it); true on a click
// The subject, part and moment a picked point belongs to
int PickKey() { return (g_hv.subject * 16 + g_hv.part) * 8 + g_hv.moment; }

void FineTune(const HourCtx& x, StyleSetting::State& st, bool& put, bool narrow) {
    const float u = ApexUi::Unit();
    const std::span<const HourPart> parts = PartsOf(g_hv.subject, g_hv.subject == 2 && g_hv.apart);
    g_hv.part = std::clamp(g_hv.part < 0 ? kMainPart[g_hv.subject] : g_hv.part, 0, static_cast<int>(parts.size()) - 1);
    const HourPart& part = parts[static_cast<size_t>(g_hv.part)];
    const int s0 = part.s[0];
    std::vector<int> slots{s0};
    if (part.s[1] >= 0) slots.push_back(part.s[1]);
    std::vector<Key> pts, sp;
    bool wrap = false, sw = false;
    if (!PointsOf(x.cur.edits, x.cur.style, x.shown, s0, pts, wrap)) return;
    const bool styled = PointsOf(x.saved, x.cur.style, x.shown, s0, sp, sw);
    const std::vector<Key> keys = HourBase(x.cur.edits, x.cur.style, x.shown, s0), skeys = HourBase(x.saved, x.cur.style, x.shown, s0);
    const auto eval = [](const std::vector<Key>& k, float c, float* out) {
        float v[4] = {};
        if (k.size() >= 2) EvalKeys(k.data(), k.data() + k.size(), c, v);
        std::copy(v, v + 3, out);
    };
    float h0, h1;
    FineView(x, h0, h1);
    float lo, hi;
    MomentRange(g_hv.moment, lo, hi);
    // the points in view (clock order); a new subject, part or moment picks the one nearest the moment's start
    struct Row { size_t i; float clock; };
    std::vector<Row> rows;
    for (size_t i = 0; i < pts.size(); i++)
        if (float c; InView(h0, h1, ClockOf(pts[i].t, x.rise, x.set), c)) rows.push_back({i, c});
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.clock < b.clock; });
    const int key = PickKey();
    if (g_hv.pickedFor != key) {
        g_hv.pickedFor = key, g_hv.picked = -1.0f;
        float best = FLT_MAX;
        for (const Row& r : rows)
            if (const float d = HourGap(pts[r.i].t, kMoments[g_hv.moment].c); d < best) best = d, g_hv.picked = pts[r.i].t;
    }
    int sel = g_hv.picked >= 0.0f ? NearPoint(pts, g_hv.picked, 1e-3f) : -1;
    if (sel < 0) g_hv.picked = -1.0f;
    const auto changedPoint = [&](const Key& k) {
        const int j = styled ? NearPoint(sp, k.t, 1e-3f) : -1;
        return j < 0 || std::memcmp(sp[static_cast<size_t>(j)].rgba, k.rgba, 3 * sizeof(float)) != 0;
    };
    const auto percentOf = [&](const Key& k) {
        float s[3];
        eval(skeys, k.t, s);
        const float ls = Luma(s);
        return ls > 1e-4f ? Luma(k.rgba) / ls * 100.0f : 100.0f;
    };

    // clouds: which parts the list holds (a view, not a setting), then the part's name and the way back to the whole subject
    if (g_hv.subject == 2) {
        ApexUi::SetChangeReporting(false);
        if (ApexUi::SwitchRow("Low and high clouds apart", &g_hv.apart, "Each cloud layer on its own")) g_hv.part = std::min(g_hv.part, 3);
        ApexUi::SetChangeReporting(true);
        ApexUi::Gap(ApexUi::kSpace3);
    }
    {
        const char* back = "Done"; // (back to every part)
        const float bw = ImGui::CalcTextSize(I18n::Tr(back)).x, right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushFont(VioletTheme::BoldFont(), VioletTheme::BaseFontSize());
        ImGui::PushTextWrapPos(right - bw - ApexUi::kSpace3 * u);
        ImGui::TextWrapped("%s", I18n::Tr(part.name));
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(right - bw, p.y));
        if (Link("##Done", I18n::Tr(back))) g_hv.one = g_hv.fine = false, g_hv.part = -1;
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    ApexUi::Gap(ApexUi::kSpace3);

    // the graph: the moment's range shaded, the style's curve dashed, the part's brightness and its points
    const float W = ImGui::GetContentRegionAvail().x, GH = (narrow ? 100.0f : 116.0f) * u, padT = 22.0f * u, padB = 6.0f * u;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float plotT = p.y + padT, plotB = p.y + GH - padB, plotH = plotB - plotT;
    const float px0 = p.x + 8.0f * u, pw = W - 16.0f * u; // (inset: the points at the view's ends stay whole)
    const auto xOf = [&](float h) { return px0 + (h - h0) / (h1 - h0) * pw; };
    const auto hourAt = [&](float mx) { return h0 + std::clamp((mx - px0) / pw, 0.0f, 1.0f) * (h1 - h0); };
    const int cols = std::max(2, static_cast<int>(W / 2.0f));
    std::vector<float> cur(static_cast<size_t>(cols + 1)), sty(static_cast<size_t>(cols + 1));
    float top = 1e-3f;
    for (int i = 0; i <= cols; i++) {
        const float c = CurveTimeOf(WrapHour(h0 + (h1 - h0) * static_cast<float>(i) / static_cast<float>(cols)), x.rise, x.set);
        float v[3];
        eval(keys, c, v);
        cur[static_cast<size_t>(i)] = Luma(v);
        eval(skeys, c, v);
        sty[static_cast<size_t>(i)] = Luma(v);
        top = std::max({top, cur[static_cast<size_t>(i)], sty[static_cast<size_t>(i)]});
    }
    for (const Row& r : rows) top = std::max(top, Luma(pts[r.i].rgba));
    top *= 1.15f;
    const float yMax = g_hv.drag && g_hv.axis == 2 ? g_hv.pressMax : top; // (frozen while a point's brightness is dragged)
    const auto yOf = [&](float l) { return plotB - std::clamp(l / yMax, 0.0f, 1.0f) * plotH; };
    ImGui::InvisibleButton("##Graph", ImVec2(W, GH), ImGuiButtonFlags_EnableNav);
    const ImGuiID gid = ImGui::GetItemID();
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const bool navKeys = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    if (navKeys && !active) ImGui::SetTooltip("%s", I18n::Tr("Left, Right: pick \xC2\xB7 Shift: move \xC2\xB7 Up, Down: brightness\nDelete: remove \xC2\xB7 Insert: add \xC2\xB7 F2: type the hour"));
    ImGuiIO& io = ImGui::GetIO();
    const auto pointPos = [&](const Row& r) { return ImVec2(xOf(r.clock), yOf(Luma(pts[r.i].rgba))); };
    const auto remove = [&](float t) {
        if (pts.size() > 2 && RemoveHour(st.edits, x, slots, t, true)) {
            put = true;
            g_hv.picked = -1.0f;
            ApexUi::ReportChange(I18n::Trf("Hour removed \xC2\xB7 {}", I18n::Tr(kHourWeather[g_hv.weather])).c_str());
        }
    };
    const auto addAt = [&](float t) {
        if (const int n = NearPoint(pts, t); n >= 0) t = NewPointTime(pts, static_cast<size_t>(n), wrap);
        if (t >= 0.0f && KeepHour(st.edits, x, slots, t)) {
            put = true;
            g_hv.picked = t;
            ApexUi::ReportChange(I18n::Trf("Hour added at {} \xC2\xB7 {}", ClockText(ClockOf(t, x.rise, x.set)), I18n::Tr(kHourWeather[g_hv.weather])).c_str());
        }
    };
    const auto scale = [&](float f) {
        if (sel < 0) return;
        ScaleHour(st.edits, x, slots, g_hv.picked, f, 0.0f);
        put = true;
        Report(part.name, g_hv.picked, x);
    };
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        float best = 10.0f * u;
        int hit = -1;
        for (const Row& r : rows) {
            const ImVec2 q = pointPos(r);
            if (const float d = std::hypot(q.x - io.MousePos.x, q.y - io.MousePos.y); d < best) best = d, hit = static_cast<int>(r.i);
        }
        g_hv.drag = hit >= 0, g_hv.axis = 0, g_hv.press = io.MousePos;
        if (hit >= 0) {
            g_hv.picked = pts[static_cast<size_t>(hit)].t, sel = hit;
            g_hv.pressLum = Luma(pts[static_cast<size_t>(hit)].rgba), g_hv.pressMax = top;
        } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            addAt(CurveTimeOf(WrapHour(std::round(hourAt(io.MousePos.x) * 6.0f) / 6.0f), x.rise, x.set));
        } else {
            // on the line: its nearest point; elsewhere none
            const int col = std::clamp(static_cast<int>(std::lround((io.MousePos.x - px0) / pw * static_cast<float>(cols))), 0, cols);
            float nearest = FLT_MAX;
            g_hv.picked = -1.0f, sel = -1;
            if (std::fabs(yOf(cur[static_cast<size_t>(col)]) - io.MousePos.y) <= 6.0f * u)
                for (const Row& r : rows)
                    if (const float d = std::fabs(xOf(r.clock) - io.MousePos.x); d < nearest) nearest = d, g_hv.picked = pts[r.i].t, sel = static_cast<int>(r.i);
        }
    }
    if (active && g_hv.drag && sel >= 0) {
        const float dx = io.MousePos.x - g_hv.press.x, dy = io.MousePos.y - g_hv.press.y;
        if (!g_hv.axis && std::hypot(dx, dy) > 4.0f * u) g_hv.axis = std::fabs(dx) > std::fabs(dy) ? 1 : 2;
        if (g_hv.axis == 1) { // its hour: 10-minute steps (Ctrl: every minute; Alt is the menu's peek key)
            float h = hourAt(io.MousePos.x);
            h = io.KeyCtrl ? std::round(h * 60.0f) / 60.0f : std::round(h * 6.0f) / 6.0f;
            if (HourGap(ClockOf(g_hv.picked, x.rise, x.set), h) > 1e-4f) {
                g_hv.picked = MoveHour(st.edits, x, slots, g_hv.picked, WrapHour(h));
                put = true;
                ApexUi::ReportChange(I18n::Trf("Hour moved \xC2\xB7 {}", I18n::Tr(kHourWeather[g_hv.weather])).c_str(), "SkyHourMove");
            }
        } else if (g_hv.axis == 2) { // its brightness, against the scale it had when pressed
            const float want = std::max(0.0f, g_hv.pressLum - dy / plotH * g_hv.pressMax), now = Luma(pts[static_cast<size_t>(sel)].rgba);
            if (std::fabs(want - now) > 1e-5f) {
                ScaleHour(st.edits, x, slots, g_hv.picked, now > 1e-5f ? want / now : 1.0f, want);
                put = true;
                ApexUi::ReportChange(I18n::Trf("{} at {} \xC2\xB7 {}", I18n::Tr(part.name), ClockText(ClockOf(g_hv.picked, x.rise, x.set)), I18n::Tr(kHourWeather[g_hv.weather])).c_str(), "SkyHourBright");
            }
        }
    }
    if (ImGui::IsItemDeactivated()) g_hv.drag = false, g_hv.axis = 0;
    // keys: Left and Right pick the next point, Shift moves it 10 minutes (F2 types its hour), Up and Down its brightness,
    // Delete, Insert; with no point picked Up, Down and Delete stay the menu's
    if (ImGui::IsItemFocused()) {
        for (ImGuiKey k : {ImGuiKey_Insert, ImGuiKey_KeypadAdd}) ImGui::SetKeyOwner(k, gid);
        if (!rows.empty())
            for (ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow}) ImGui::SetKeyOwner(k, gid);
        if (sel >= 0)
            for (ImGuiKey k : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Delete, ImGuiKey_F2}) ImGui::SetKeyOwner(k, gid);
        const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, gid), right = ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, gid);
        if ((left || right) && io.KeyShift && sel >= 0) {
            const float step = (left ? -1.0f : 1.0f) / 6.0f;
            g_hv.picked = MoveHour(st.edits, x, slots, g_hv.picked, WrapHour(ClockOf(g_hv.picked, x.rise, x.set) + step));
            put = true;
            ApexUi::ReportChange(I18n::Trf("Hour moved \xC2\xB7 {}", I18n::Tr(kHourWeather[g_hv.weather])).c_str(), "SkyHourMove");
        } else if ((left || right) && !rows.empty()) {
            int k = -1;
            for (int i = 0; i < static_cast<int>(rows.size()); i++)
                if (static_cast<int>(rows[static_cast<size_t>(i)].i) == sel) k = i;
            k = k < 0 ? (right ? 0 : static_cast<int>(rows.size()) - 1) : std::clamp(k + (right ? 1 : -1), 0, static_cast<int>(rows.size()) - 1);
            g_hv.picked = pts[rows[static_cast<size_t>(k)].i].t;
        }
        if (sel >= 0 && ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, gid)) scale(1.05f);
        if (sel >= 0 && ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, gid)) scale(1.0f / 1.05f);
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, ImGuiInputFlags_None, gid) && sel >= 0) remove(g_hv.picked);
        if (ImGui::IsKeyPressed(ImGuiKey_Insert, ImGuiInputFlags_None, gid) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, ImGuiInputFlags_None, gid))
            addAt(sel >= 0 ? NewPointTime(pts, static_cast<size_t>(sel), wrap) : 0.5f * (lo + hi));
        if (ImGui::IsKeyPressed(ImGuiKey_F2, ImGuiInputFlags_None, gid) && sel >= 0) g_hv.focusTime = true;
    }
    // (an edit above changed the points: read them again for the drawing and the list)
    if (put) {
        PointsOf(st.edits, x.cur.style, x.shown, s0, pts, wrap);
        rows.clear();
        for (size_t i = 0; i < pts.size(); i++)
            if (float c; InView(h0, h1, ClockOf(pts[i].t, x.rise, x.set), c)) rows.push_back({i, c});
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.clock < b.clock; });
        sel = g_hv.picked >= 0.0f ? NearPoint(pts, g_hv.picked, 1e-3f) : -1;
        const std::vector<Key> k2 = CurveKeys({0, 0, pts, wrap});
        for (int i = 0; i <= cols; i++) {
            float v[3];
            eval(k2, CurveTimeOf(WrapHour(h0 + (h1 - h0) * static_cast<float>(i) / static_cast<float>(cols)), x.rise, x.set), v);
            cur[static_cast<size_t>(i)] = Luma(v);
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float nameR = 0.0f, nameB = 0.0f; // the moment's name (the chip keeps off it)
    {
        float a = WrapHour(ClockOf(lo, x.rise, x.set)), b = WrapHour(ClockOf(hi, x.rise, x.set));
        if (b <= a) b += 24.0f;
        if (a < h0) a += 24.0f, b += 24.0f;
        const float xa = std::max(p.x, xOf(a)), xb = std::min(p.x + W, xOf(b));
        dl->AddRectFilled(ImVec2(xa, p.y), ImVec2(xb, p.y + GH), U32(VioletTheme::kAccent, 0.1f), 8.0f * u);
        const char* name = I18n::Tr(kMoments[g_hv.moment].name);
        DrawSmall(dl, ImVec2(xa + 6.0f * u, p.y + 3.0f * u), U32(VioletTheme::kAccentLight, 0.8f), name);
        nameR = xa + 6.0f * u + SmallText(name).x, nameB = p.y + 3.0f * u + SmallSize();
    }
    // what the height is: the vertical axis's name, top right (the moment's name keeps the left)
    const char* axis = I18n::Tr("Brightness");
    const float axisL = p.x + W - 6.0f * u - SmallText(axis).x;
    DrawSmall(dl, ImVec2(axisL, p.y + 3.0f * u), U32(VioletTheme::kTextMuted), axis);
    const auto xi = [&](int i) { return px0 + pw * static_cast<float>(i) / static_cast<float>(cols); };
    const auto leaves = [&](int i) { return std::fabs(yOf(cur[static_cast<size_t>(i)]) - yOf(sty[static_cast<size_t>(i)])) > 2.0f * u; };
    for (int i = 0; i < cols; i++) // the style's, dashed, only where the line left it (else its dashes fray the line's edge)
        if (i % 3 != 2 && leaves(i) && leaves(i + 1)) dl->AddLine(ImVec2(xi(i), yOf(sty[static_cast<size_t>(i)])), ImVec2(xi(i + 1), yOf(sty[static_cast<size_t>(i + 1)])), U32(VioletTheme::kTextMuted, 0.7f), 1.5f * u);
    { // one continuous line (joined, not segments)
        std::vector<ImVec2> line(static_cast<size_t>(cols + 1));
        for (int i = 0; i <= cols; i++) line[static_cast<size_t>(i)] = ImVec2(xi(i), yOf(cur[static_cast<size_t>(i)]));
        dl->AddPolyline(line.data(), cols + 1, U32(VioletTheme::kAccentLight), ImDrawFlags_None, 2.0f * u);
    }
    // (one-pixel rects, not lines: a 1 px line is drawn from a texture and its brightness can vary along it)
    const auto hair = [&](float hx, ImU32 c) { dl->AddRectFilled(ImVec2(std::round(hx), p.y), ImVec2(std::round(hx) + 1.0f, p.y + GH), c); };
    if (hovered && !active) hair(io.MousePos.x, IM_COL32(255, 255, 255, 50));
    if (x.now >= 0.0f)
        if (float n; InView(h0, h1, x.now, n)) hair(xOf(n), IM_COL32(255, 255, 255, 90));
    // the points: all of them when few are in view, else small muted ones, full near the cursor (and the picked one)
    const ImU32 card = U32(VioletTheme::kCardBg);
    const bool allDots = rows.size() <= 12;
    const float reach = 24.0f * u, dot = 3.5f * u;
    for (const Row& r : rows) {
        if (static_cast<int>(r.i) == sel) continue;
        const ImVec2 q = pointPos(r);
        if (!allDots && !(hovered && std::fabs(q.x - io.MousePos.x) < reach)) {
            dl->AddCircleFilled(q, 2.0f * u, U32(VioletTheme::kTextMuted, 0.6f));
            continue;
        }
        dl->AddCircleFilled(q, dot + 1.5f * u, card);
        dl->AddCircleFilled(q, dot, changedPoint(pts[r.i]) ? U32(VioletTheme::kAccentLight) : U32(VioletTheme::kText));
    }
    if (sel >= 0)
        for (const Row& r : rows)
            if (static_cast<int>(r.i) == sel) { // larger; its hour and brightness in a chip beside it while it is moved or pointed at
                const ImVec2 q = pointPos(r);
                dl->AddCircleFilled(q, 7.5f * u, card);
                dl->AddCircleFilled(q, 6.0f * u, U32(VioletTheme::kAccentLight));
                dl->AddCircle(q, 7.5f * u, U32(VioletTheme::kText), 0, 1.5f * u);
                if (!(active && g_hv.drag) && !navKeys && !(hovered && std::hypot(q.x - io.MousePos.x, q.y - io.MousePos.y) < 12.0f * u)) break;
                const std::string chip = std::format("{} \xC2\xB7 {:.0f}%", ClockText(ClockOf(pts[r.i].t, x.rise, x.set)), percentOf(pts[r.i]));
                const ImVec2 ts = SmallText(chip.c_str());
                const float cw = ts.x + 12.0f * u, ch = ts.y + 6.0f * u, off = 11.0f * u;
                // the first place that keeps off the line, the point and the moment's name: above, below, then beside it
                const auto hits = [&](float cx, float cy) {
                    if (cx < p.x || cx + cw > p.x + W || cy < p.y || cy + ch > p.y + GH) return 1000;
                    if (cy < nameB && (cx < nameR || cx + cw > axisL)) return 1000;
                    int n = 0;
                    for (int i = 0; i <= cols; i++)
                        if (const float lx = xi(i), ly = yOf(cur[static_cast<size_t>(i)]); lx >= cx - 3.0f * u && lx <= cx + cw + 3.0f * u && ly >= cy - 3.0f * u && ly <= cy + ch + 3.0f * u) n++;
                    return n;
                };
                const ImVec2 at[] = {{q.x - cw * 0.5f, q.y - off - ch}, {q.x - cw * 0.5f, q.y + off},      {q.x + off, q.y - off - ch}, {q.x - off - cw, q.y - off - ch},
                                     {q.x + off, q.y + off},           {q.x - off - cw, q.y + off},      {q.x + off, q.y - ch * 0.5f}, {q.x - off - cw, q.y - ch * 0.5f}};
                ImVec2 best(std::clamp(at[0].x, p.x, p.x + W - cw), std::clamp(at[0].y, p.y, p.y + GH - ch));
                int fewest = INT_MAX;
                for (const ImVec2& c : at)
                    if (const int n = hits(c.x, c.y); n < fewest) fewest = n, best = c;
                const float cx = std::round(best.x), cy = std::round(best.y);
                dl->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + cw, cy + ch), U32(VioletTheme::kPopupBg), ch * 0.5f);
                dl->AddRect(ImVec2(cx, cy), ImVec2(cx + cw, cy + ch), U32(VioletTheme::kCardBorder), ch * 0.5f, 0, 1.0f);
                DrawSmall(dl, ImVec2(cx + 6.0f * u, cy + 3.0f * u), U32(VioletTheme::kText), chip.c_str());
            }
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, gid);
    // under it: the part's colour over the hours in view, then the hours
    {
        const float by = p.y + GH + ApexUi::kSpace1 * u, bh = 8.0f * u, r = bh * 0.5f;
        const std::vector<Key> k2 = CurveKeys({0, 0, pts, wrap});
        const int n = std::max(1, static_cast<int>(W));
        for (int i = 0; i < n; i++) {
            const float x0 = p.x + W * static_cast<float>(i) / static_cast<float>(n), x1 = p.x + W * static_cast<float>(i + 1) / static_cast<float>(n);
            const float dx = std::min(0.5f * (x0 + x1) - p.x, p.x + W - 0.5f * (x0 + x1));
            const float inset = dx < r ? r - std::sqrt(std::max(0.0f, r * r - (r - dx) * (r - dx))) : 0.0f;
            float v[3];
            eval(k2, CurveTimeOf(WrapHour(hourAt(0.5f * (x0 + x1))), x.rise, x.set), v);
            dl->AddRectFilled(ImVec2(x0, by + inset), ImVec2(x1, by + bh - inset), BandColour(v));
        }
        const float ly = by + bh + ApexUi::kSpace1 * u;
        // whole hours far enough apart to read; the ends start and finish at the band's edges
        const float span = h1 - h0, labelW = SmallText("00:00").x + ApexUi::kSpace4 * u;
        int step = 1;
        while (step < 12 && W / span * static_cast<float>(step) < labelW) step = step < 3 ? step + 1 : step * 2;
        float last = -FLT_MAX;
        for (int h = static_cast<int>(h0); h <= static_cast<int>(h1); h += step) {
            const std::string t = std::format("{}:00", ((h % 24) + 24) % 24);
            const float tw = SmallText(t.c_str()).x;
            const float tx = std::clamp(xOf(static_cast<float>(h)) - tw * 0.5f, p.x, p.x + W - tw);
            if (tx < last + ApexUi::kSpace2 * u) continue;
            DrawSmall(dl, ImVec2(tx, ly), U32(VioletTheme::kTextMuted), t.c_str());
            last = tx + tw;
        }
        Advance(ImVec2(p.x, p.y + GH), W, ly + SmallSize() - (p.y + GH));
    }
    ApexUi::Gap(ApexUi::kSpace3);

    // under it, one editor for the picked point: its hour, colour, brightness and remove; none picked: a hint and Add
    {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const float rowH = ImGui::GetFrameHeight(), gap = ApexUi::kSpace2 * u, left = ImGui::GetCursorScreenPos().x, rowW = ImGui::GetContentRegionAvail().x;
        float y = ImGui::GetCursorScreenPos().y;
        if (sel >= 0) {
            // one line of equal-height controls: [hour] [colour] [brightness] (+) (x)
            const Key& k = pts[static_cast<size_t>(sel)];
            const float fieldW = (narrow ? 52.0f : 60.0f) * u, bw = 22.0f * u;
            const float barW = std::max(24.0f * u, rowW - 2.0f * fieldW - 2.0f * bw - gap * 4.0f);
            const float t = k.t;
            // each field's name above it
            const ImU32 muted = U32(VioletTheme::kTextMuted);
            DrawSmall(dl, ImVec2(left, y), muted, I18n::Tr("Hour"));
            DrawSmall(dl, ImVec2(left + fieldW + gap, y), muted, I18n::Tr("Color"));
            DrawSmall(dl, ImVec2(left + fieldW + gap + barW + gap, y), muted, I18n::Tr("Brightness"));
            y += SmallSize() + ApexUi::kSpace1 * u;
            ImGui::SetCursorScreenPos(ImVec2(left, y));
            if (std::exchange(g_hv.focusTime, false)) ImGui::SetKeyboardFocusHere();
            PointField("##Time", g_hv.time, g_hv.timeAt, ClockText(ClockOf(t, x.rise, x.set)), fieldW, [&](float at, const char* typed) {
                if (const float h = ParseClock(typed); h >= 0.0f) {
                    const float moved = MoveHour(st.edits, x, slots, at, h);
                    if (at == g_hv.picked) g_hv.picked = moved;
                    put = true;
                    ApexUi::ReportChange(I18n::Trf("Hour moved \xC2\xB7 {}", I18n::Tr(kHourWeather[g_hv.weather])).c_str());
                }
            });
            // the colour (the shared colour field's popover: hue, strength and brightness, R, G and B under Exact)
            float rgb[3], def[3];
            std::copy(k.rgba, k.rgba + 3, rgb);
            eval(skeys, t, def);
            ApexUi::ColorFieldSpec spec;
            spec.kind = ApexUi::ColorKind::Surface;
            spec.def = def;
            spec.style = def;
            spec.maxValue = ExactScale(pts, def);
            for (float& v : rgb) v = std::clamp(v, 0.0f, spec.maxValue);
            ImGui::SetCursorScreenPos(ImVec2(left + fieldW + gap, y));
            if (ApexUi::ColorBar(part.name, ImVec2(barW, rowH), rgb, spec)) {
                SetPartAt(st.edits, x, part, t, rgb, std::memcmp(rgb, def, sizeof rgb) == 0);
                put = true;
            }
            // the brightness against the style's at that hour, typed in percent
            ImGui::SetCursorScreenPos(ImVec2(left + fieldW + gap + barW + gap, y));
            PointField("##Bright", g_hv.pct, g_hv.pctAt, std::format("{:.0f}%", percentOf(k)), fieldW, [&](float at, const char* typed) {
                float want = 0.0f, ls[3];
                const int i = NearPoint(pts, at, 1e-3f);
                if (i < 0 || std::sscanf(typed, "%f", &want) != 1 || !(want >= 0.0f)) return;
                const float now = percentOf(pts[static_cast<size_t>(i)]);
                eval(skeys, at, ls);
                ScaleHour(st.edits, x, slots, at, now > 1e-3f ? std::min(want, 1600.0f) / now : 1.0f, std::min(want, 1600.0f) / 100.0f * Luma(ls));
                put = true;
                Report(part.name, at, x);
            });
            ImGui::SetCursorScreenPos(ImVec2(left + rowW - 2.0f * bw - gap, y + (rowH - bw) * 0.5f));
            if (ApexUi::IconButton("##AddNext", IconId::Plus, "Add a point", false, 22.0f)) addAt(t);
            ImGui::SetCursorScreenPos(ImVec2(left + rowW - bw, y + (rowH - bw) * 0.5f));
            ImGui::BeginDisabled(pts.size() <= 2);
            if (ApexUi::IconButton("##Remove", IconId::X, pts.size() <= 2 ? "A curve needs two hours" : "Remove this point", false, 22.0f)) remove(t);
            ImGui::EndDisabled();
        } else {
            const char* add = I18n::Tr("Add a point");
            const float aw = ApexUi::kIconSmall * u + 6.0f * u + ImGui::CalcTextSize(add).x, ah = std::max(ImGui::GetTextLineHeight(), ApexUi::kIconSmall * u);
            const char* hint = I18n::Tr("Pick a point to change it");
            // the hint left and Add right on one line; too narrow: the hint wraps above Add
            const bool fits = SmallText(hint).x + ApexUi::kSpace3 * u + aw <= rowW;
            if (fits) DrawSmall(dl, ImVec2(left, y + (rowH - SmallSize()) * 0.5f), U32(VioletTheme::kTextMuted), hint);
            else SmallMuted(hint), y = ImGui::GetCursorScreenPos().y;
            ImGui::SetCursorScreenPos(ImVec2(fits ? left + rowW - aw : left, y + (rowH - ah) * 0.5f));
            if (Link("##Add", add, IconId::Plus)) addAt(0.5f * (lo + hi));
            ApexUi::Tooltip("Adds a point keeping the curve's look (or double-click the graph)");
        }
        Advance(ImVec2(left, y), rowW, rowH);
    }
}

// The hairline and the disclosure row: "› Fine-tune by the hour"
void FineDisclosure() {
    const float u = ApexUi::Unit(), W = ImGui::GetContentRegionAvail().x, is = ApexUi::kIconSmall * u;
    ApexUi::Gap(ApexUi::kSpace2);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p.x, std::floor(p.y)), ImVec2(p.x + W, std::floor(p.y) + 1.0f), U32(VioletTheme::kCardBorder));
    const float y = p.y + 1.0f + ApexUi::kSpace3 * u, h = std::max(ImGui::GetTextLineHeight(), is);
    ImGui::SetCursorScreenPos(ImVec2(p.x, y));
    if (ImGui::InvisibleButton("##Fine", ImVec2(W, h), ImGuiButtonFlags_EnableNav)) {
        g_hv.fine = !g_hv.fine; // (open: Fine-tune shows the subject's main part, the sliders stay on every part)
        if (!g_hv.fine) g_hv.one = false, g_hv.part = -1;
    }
    // hover or focus lights the chevron and the label in the light accent, as Advanced's disclosure does
    const bool hovered = ApexUi::HoverOrFocus();
    const ImU32 text = U32(hovered ? VioletTheme::kAccentLight : VioletTheme::kText);
    ApexUi::DrawIcon(dl, g_hv.fine ? IconId::ChevronDown : IconId::ChevronRight, ImVec2(p.x, y + (h - is) * 0.5f), is, hovered ? text : U32(VioletTheme::kTextMuted));
    const char* label = I18n::Tr("Fine-tune by the hour");
    dl->AddText(ImVec2(p.x + is + 6.0f * u, y + (h - ImGui::GetFontSize()) * 0.5f), text, label);
    ImGui::RenderNavCursor(ImGui::GetCurrentContext()->LastItemData.Rect, ImGui::GetItemID());
    Advance(ImVec2(p.x, y + h), W, 0.0f);
}

// The checkboxes of the other weathers and [Copy]; true when Copy was clicked
bool CopyChoices(int from) {
    for (int w = 0; w < 4; w++)
        if (w != from) ApexUi::Checkbox(I18n::Tr(kHourWeather[w]), &g_hv.copyTo[w]);
    bool any = false;
    for (int w = 0; w < 4; w++) any = any || (g_hv.copyTo[w] && w != from);
    ApexUi::Gap(ApexUi::kSpace2);
    ImGui::BeginDisabled(!any);
    const bool copy = ApexUi::IconTextButton("Copy", IconId::Copy, nullptr, ApexUi::ButtonKind::Primary);
    ImGui::EndDisabled();
    return copy && any;
}

} // namespace

void SkyLight::OpenHours(Page from, int subject, int moment) {
    g_hv.from = from;
    g_hv.subject = std::clamp(subject, 0, 3);
    if (moment >= 0) g_hv.moment = std::clamp(moment, 0, kMomentCount - 1);
    g_hv.weather = 0;
    g_hv.one = g_hv.fine = false, g_hv.part = -1, g_hv.picked = -1.0f, g_hv.pickedFor = -1;
    g_pageRequest = static_cast<int>(Page::Hours);
}
void SkyLight::ShowHours(int subject, int moment, int part, bool pickPoint) {
    g_hv.subject = std::clamp(subject, 0, 3);
    g_hv.moment = std::clamp(moment, 0, kMomentCount - 1);
    g_hv.one = g_hv.fine = part >= 0, g_hv.part = part, g_hv.picked = -1.0f;
    g_hv.pickedFor = pickPoint || part < 0 ? -1 : PickKey();
}
void SkyLight::ShowPick(int weather, int part) { g_dayPick = weather, g_herePart = part; }
SkyLight::Page SkyLight::HoursFrom() { return g_hv.from; }
void SkyLight::OpenHoursMenu() { g_hv.menu = true; }
bool SkyLight::HoursBack() {
    if (!g_hv.fine) return false;
    g_hv.one = g_hv.fine = false, g_hv.part = -1;
    return true;
}

// By hour and weather: one card. "Change [subject] at [moment] in [weather]", the day, the sentence, the picture, the moment's
// sliders, then Fine-tune by the hour
void SkyLight::DrawHoursPage() {
    if (!g_self) return;
    ImGui::PushID("SkyHours");
    if (ApexUi::FilterActive()) { // the page is a picture: the search finds its title, and the rows that open it on the pages
        if (ApexUi::BeginControlRow("By hour and weather", "Colors of the sky, light and water at every hour", 0.0f)) ApexUi::EndControlRow();
        const char* row = SeasonsInstalled() ? "Change by hour and weather" : "Change by the hour";
        if (ApexUi::BeginControlRow(row, "Colors of the sky, light and water at every hour", 0.0f)) ApexUi::EndControlRow();
        ImGui::PopID();
        return;
    }
    HourCtx x = MakeCtx();
    StyleSetting::State st = x.cur;
    bool put = false;
    const float u = ApexUi::Unit();
    // the page's ⋯ (in the title line): copy this weather or this moment, make it like Clear, put it back
    if (std::exchange(g_hv.menu, false)) ImGui::OpenPopup("HoursMenu"), g_hv.copyMoment = false;
    if (ApexUi::BeginActionMenu("HoursMenu", I18n::Tr("By hour and weather"))) {
        const ApexUi::ControlSizeScope size(ApexUi::ControlSize::Compact);
        const int w = g_hv.weather;
        const float t = kMoments[g_hv.moment].c;
        if (x.seasons && w != kAll) {
            if (g_hv.copyMoment) {
                ApexUi::GroupLabel(I18n::Tr("Copy this moment to\xE2\x80\xA6"));
                if (CopyChoices(w)) {
                    for (int s : SlotsOf(g_hv.subject)) {
                        float v[3];
                        ValueAt(x.cur.edits, x.cur.style, w, s, t, v);
                        for (int o = 0; o < 4; o++)
                            if (g_hv.copyTo[o] && o != w) SetAt(st.edits, x, o, s, t, v);
                    }
                    put = true;
                    ApexUi::ReportChange(I18n::Trf("{} copied to {}", I18n::Tr(kHourWeather[w]), WeatherList(g_hv.copyTo, w)).c_str());
                    ImGui::CloseCurrentPopup();
                }
            } else {
                ApexUi::GroupLabel(I18n::Trf("Copy {} to", I18n::Tr(kHourWeather[w])).c_str());
                if (CopyChoices(w)) {
                    CopyWeather(st.edits, x, w, g_hv.copyTo, g_hv.subject);
                    put = true;
                    ApexUi::ReportChange(I18n::Trf("{} copied to {}", I18n::Tr(kHourWeather[w]), WeatherList(g_hv.copyTo, w)).c_str());
                    ImGui::CloseCurrentPopup();
                }
                ImGui::Separator();
                if (ApexUi::ActionMenuItem("Copy this moment to\xE2\x80\xA6", IconId::Copy)) g_hv.copyMoment = true;
            }
        }
        if (x.seasons && w > 0 && w != kAll &&
            ApexUi::ActionMenuItem(I18n::Trf("Make {} like Clear", I18n::Tr(kHourWeather[w])).c_str(), IconId::Copy)) {
            bool to[4] = {};
            to[w] = true;
            CopyWeather(st.edits, x, 0, to, g_hv.subject);
            put = true;
            ApexUi::ReportChange(I18n::Trf("{} copied to {}", I18n::Tr(kHourWeather[0]), I18n::Tr(kHourWeather[w])).c_str());
            ImGui::CloseCurrentPopup();
        }
        bool changed = false;
        for (int o : x.edit) changed = changed || WeatherChanged(x, o, g_hv.subject);
        const std::string back = x.seasons && w != kAll ? I18n::Trf("Put back the style's {}", I18n::Tr(kHourWeather[w])) : std::string(I18n::Tr("Put back the style's colors"));
        if (ApexUi::ActionMenuItem(back.c_str(), IconId::Undo2, changed)) {
            for (int o : x.edit)
                for (int s : SlotsOf(g_hv.subject)) {
                    std::erase_if(st.edits.curves, [&](const CurveEdit& c) { return c.weather == o && c.curve == s; });
                    if (const CurveEdit* sv = FindCurve(x.saved, o, s)) st.edits.curves.push_back(*sv);
                }
            put = true;
            ApexUi::ReportChange("Style's colors put back", "SkyPutBack");
            ImGui::CloseCurrentPopup();
        }
        ApexUi::EndActionMenu();
    }
    if (ApexUi::BeginCard("##Day")) {
        const bool narrow = ImGui::GetContentRegionAvail().x < 240.0f * u;
        SentencePills(x, st, put);
        x = MakeCtx(); // (the subject or the weather may have changed in a list)
        x.cur.edits = st.edits;
        std::vector<Key> probe;
        bool wrap = false;
        if (!PointsOf(x.cur.edits, x.cur.style, x.shown, MainSlot(g_hv.subject), probe, wrap)) {
            // no curve at all (no world and a style without its own): nothing to edit yet
            ApexUi::Gap(ApexUi::kSpace3);
            ApexUi::IconNote(IconId::Info, "Load a save to see the game's colors");
        } else {
            ApexUi::Gap(ApexUi::kSpace4);
            DayStrip(x);
            ApexUi::Gap(ApexUi::kSpace3);
            const std::vector<int> slots = SlotsOf(g_hv.subject);
            const float t = kMoments[g_hv.moment].c;
            const auto lookOf = [&](const std::vector<int>& of) {
                std::vector<std::array<float, 3>> ys(of.size()), ss(of.size());
                for (size_t i = 0; i < of.size(); i++) {
                    ValueAt(x.cur.edits, x.cur.style, x.shown, of[i], t, ys[i].data());
                    ValueAt(x.saved, x.cur.style, x.shown, of[i], t, ss[i].data());
                }
                return ReadMoment(reinterpret_cast<const float(*)[3]>(ys.data()), reinterpret_cast<const float(*)[3]>(ss.data()), static_cast<int>(ys.size()));
            };
            const MomentLook look = lookOf(slots);
            ResultSentence(x, look);
            if (g_hv.weather == kAll) {
                bool differ = false;
                for (int s : slots) {
                    float a[3], b[3];
                    ValueAt(x.cur.edits, x.cur.style, 0, s, t, a);
                    for (int w = 1; w < 4 && !differ; w++) {
                        ValueAt(x.cur.edits, x.cur.style, w, s, t, b);
                        for (int c = 0; c < 3; c++) differ = differ || std::fabs(a[c] - b[c]) > 1e-3f;
                    }
                }
                if (differ) {
                    ApexUi::Gap(ApexUi::kSpace2);
                    ApexUi::IconNote(IconId::Info, "Weathers differ here; a change sets all four");
                }
            }
            ApexUi::Gap(ApexUi::kSpace3);
            PartChips(x);
            ApexUi::Gap(ApexUi::kSpace3);
            const std::vector<int> picked = PickedSlots();
            MomentSliders(x, st, put, picked, OnePart() ? lookOf(picked) : look);
            FineDisclosure();
            if (g_hv.fine) {
                ApexUi::Gap(ApexUi::kSpace3);
                x.cur.edits = st.edits;
                FineTune(x, st, put, narrow);
            }
        }
    }
    ApexUi::EndCard();
    if (put) SetState(std::move(st));
    ImGui::PopID();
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
