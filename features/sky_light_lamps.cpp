// Sky & Light lamps (features/sky_light_lamps.h, docs/features/sky-and-light.md "Lamps"): a style's LITE records on the
// game's light build, and the read-only recorder of the objects those tables cover.
//
// TS3W.exe 1.67.2 (light manager message handler 0x006B1850, the render thread):
// - attach 0x006B1430 thiscall(mgr; idLo, idHi, ResourceKey*), ret 0xC: fetches the LITE resource (0x40 bytes: +0x2C light
//   count, +0x30 records, +0x34 occluder count, +0x38 occluder dwords, +0x3C occluders), builds the blockers through
//   0x006B1190 only when +0x34 != 0 (0x006B14E6), then the lights through the CALL at 0x006B1539 -> 0x006B0EF0
//   thiscall(mgr; res, rec+0x10, idLo, idHi), ret 0x10, which reads only res +0x2C / +0x30 and copies every value into
//   the lights (no pointer to the records is kept).
// - Applying: the attach layer finds the LITE's rows and keeps them thread_local for the call; the redirect of the CALL
//   hashes the game's records + occluders (FNV-1a 64) and, on a row's hash, passes a copy of the resource holding the
//   style's records. The game's cached resource is never written; another package's copy of the lamp hashes differently
//   and keeps its own. The style's occluders: after the attach succeeded, when the game's resource had none, 0x006B1190
//   (mgr; copy with the style's occluders, rec+0x10 from 0x006B0860) builds them; the game's move places them.
// - The recorder (on with the page): the key, the last move and the last colour / intensity / light flag / on-off of every
//   object whose LITE is in a built-in table (the handler's CALLs at 0x006B1A10, 0x006B1A88, 0x006B1A49, 0x006B1A69),
//   dropped at its removal 0x006C7610.
// - Live (Replay, docs/features/sky-and-light.md "Lamps live"): a lamp set change places the recorded objects of either
//   set's LITEs again the way deleting and placing them would: detach 0x006B1610 (the Buy-mode delete: update-tree
//   removal 0x006C4F50 -> 0x006C7610, unregister and release of every light and blocker), attach (the style's rows apply
//   through the redirect), the recorded move (world positions, the object's re-solve 0x006C4CF0), then the recorded
//   script values. The game's own code builds every light, so the cones (x87 fcos), the rec+0x10 colour sum and the
//   occluders come out as a load would make them, and Game puts the game's records back the same way.
#include "sky_light_lamps.h"
#include "sky_light_data.h"
#include "apex_log.h"
#include "entry_chain.h"
#include "game_addresses.h"
#include "memory_patch.h"
#include "object_light_bridge.h"
#include "world_session.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace SkyLight::Lamps {
namespace {

constexpr uint32_t kLiteType = 0x03B4C61D;
// Steam 1.67.2's fixed addresses, other builds' from the signature scan (group "SkyLamps", docs/engine/game-versions.md)
using AddrId = GameAddr::Id;
uintptr_t At(AddrId id) { return GameAddr::Get(id); }
// Every "SkyLamps" address known (Steam 1.67.2: always), settled once the scan ran: else the lamps stay the game's
bool LampCode() {
    static std::atomic<int> known{-1};
    int k = known.load(std::memory_order_relaxed);
    if (k < 0 && GameAddr::Resolved()) known.store(k = GameAddr::GroupAvailable("SkyLamps") ? 1 : 0, std::memory_order_relaxed);
    return k > 0;
}

uint64_t IdOf(uint32_t lo, uint32_t hi) { return static_cast<uint64_t>(hi) << 32 | lo; }

// ---- code: CALL sites (the bytes around the E8 checked) and the functions they rely on ----
// Steam 1.67.2: every byte around the CALL checked; other builds: the CALL lands on its function (both from the scan)
struct CallSite {
    const char* name;
    AddrId callId;
    AddrId fnId;
    const BYTE* bytes; // Steam 1.67.2's
    size_t count;
    size_t call; // the E8 inside them
    void* hook;
    bool written;
    BYTE orig[5]; // the game's CALL, put back by Restore
};
void CallBytes(uintptr_t call, const void* to, BYTE out[5]) {
    out[0] = 0xE8;
    const int32_t rel = MemPatch::CalculateRelativeOffset(call, reinterpret_cast<uintptr_t>(to));
    std::memcpy(out + 1, &rel, 4);
}
bool GameCall(const CallSite& s, uintptr_t call) {
    if (GameAddr::IsFixed()) return MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(call - s.call), s.bytes, s.count);
    BYTE c[5];
    int32_t rel;
    if (!MemPatch::ReadBytes(call, c, 5) || c[0] != 0xE8) return false;
    std::memcpy(&rel, c + 1, 4);
    return call + 5 + static_cast<intptr_t>(rel) == At(s.fnId) && At(s.fnId);
}
bool Write(CallSite& s) {
    if (s.written) return true;
    const uintptr_t call = At(s.callId);
    if (!call || !GameCall(s, call) || !MemPatch::ReadBytes(call, s.orig, 5)) return false;
    BYTE ours[5];
    CallBytes(call, s.hook, ours);
    return s.written = MemPatch::WriteCodeSuspended(call, ours, 5);
}
// Only a site that still holds our call goes back (another mod's patch there since is left alone)
void Restore(CallSite& s) {
    if (!s.written) return;
    const uintptr_t call = At(s.callId);
    BYTE ours[5];
    CallBytes(call, s.hook, ours);
    if (!MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(call), ours, 5) || MemPatch::WriteCodeSuspended(call, s.orig, 5)) s.written = false;
}
bool Same(uintptr_t at, std::initializer_list<BYTE> b) { return MemPatch::ValidateBytes(reinterpret_cast<LPCVOID>(at), b.begin(), b.size()); }

// ---- applying the active style's table ----
std::atomic<const LampSet*> g_set{nullptr};
std::atomic<long> g_applied{0}, g_occluded{0};
struct Match {
    std::pair<const LookLite*, const LookLite*> rows;
    const unsigned char* blob;
    const LookLite* hit = nullptr;
    alignas(16) unsigned char res[0x40]; // the copy the builder got (valid once hit)
};
thread_local Match* t_match = nullptr;

// The LITE keys packages in Mods hold (the Mods scan, sky_light.cpp): an imported style's rows (base 0, the vanilla copy
// unknown) apply only to a lamp no Mods package changes, and none before the scan ends
std::atomic<std::shared_ptr<const std::vector<std::pair<uint64_t, uint32_t>>>> g_modsLites; // sorted; null until a scan ended
std::atomic<bool> g_modsNew{false}; // the key set changed: Replay places the active set's lamps again
bool ModsFree(uint64_t inst, uint32_t group) {
    const auto m = g_modsLites.load(std::memory_order_acquire);
    return m && !std::binary_search(m->begin(), m->end(), std::pair<uint64_t, uint32_t>{inst, group});
}

using BuildLightsFn = char(__thiscall*)(void*, const void*, void*, uint32_t, uint32_t);
char __fastcall BuildLightsThunk(void* mgr, void*, const unsigned char* res, void* rec, uint32_t idLo, uint32_t idHi) {
    Match* m = t_match;
    if (m && !m->hit && res) {
        uint32_t n, occDw;
        const unsigned char *recs, *occ;
        std::memcpy(&n, res + 0x2C, 4), std::memcpy(&recs, res + 0x30, 4), std::memcpy(&occDw, res + 0x38, 4), std::memcpy(&occ, res + 0x3C, 4);
        uint64_t h = recs && n ? Fnv1a64(recs, static_cast<size_t>(n) * 128) : Fnv1a64(nullptr, 0);
        if (occ && occDw) h = Fnv1a64(occ, static_cast<size_t>(occDw) * 4, h);
        for (const LookLite* r = m->rows.first; r != m->rows.second; ++r) {
            if (r->base != h && (r->base != 0 || !ModsFree(r->inst, r->group))) continue;
            m->hit = r;
            std::memcpy(m->res, res, sizeof m->res);
            const uint32_t count = r->recCount;
            const unsigned char* ours = m->blob + r->recOff;
            unsigned char copy[0x40];
            std::memcpy(copy, res, sizeof copy);
            std::memcpy(copy + 0x2C, &count, 4), std::memcpy(copy + 0x30, &ours, 4);
            if (g_applied.fetch_add(1, std::memory_order_relaxed) == 0)
                LOG_INFO(std::format("[SkyLight] Lamps: the first lamp built with the style's lights (LITE {:016X})", r->inst));
            return reinterpret_cast<BuildLightsFn>(At(AddrId::LiteBuild))(mgr, copy, rec, idLo, idHi);
        }
    }
    return reinterpret_cast<BuildLightsFn>(At(AddrId::LiteBuild))(mgr, res, rec, idLo, idHi);
}
const BYTE kBuildSite[] = {0x8B, 0x4D, 0x0C, 0x8B, 0x55, 0x08, 0x51, 0x52, 0x56, 0x57, 0x8B, 0xCB, 0xE8, 0xB2, 0xF9, 0xFF, 0xFF};
CallSite g_build{"light build", AddrId::LiteBuildCall, AddrId::LiteBuild, kBuildSite, sizeof kBuildSite, 12, reinterpret_cast<void*>(&BuildLightsThunk), false, {}};

using AttachFn = char(__fastcall*)(void*, void*, uint32_t, uint32_t, const uint32_t*);
char __fastcall ApplyHook(void* mgr, void* edx, uint32_t idLo, uint32_t idHi, const uint32_t* key) {
    const auto next = reinterpret_cast<AttachFn>(EntryChain::Next(EntryChain::Site::LightObjectAttach, EntryChain::Layer::SkyLightLamps));
    const LampSet* s = g_set.load(std::memory_order_acquire);
    if (!s || !key || key[2] != kLiteType) return next(mgr, edx, idLo, idHi, key);
    Match m{FindLites(*s, IdOf(key[0], key[1]), key[3]), s->blob};
    if (m.rows.first == m.rows.second) return next(mgr, edx, idLo, idHi, key);
    Match* outer = t_match;
    t_match = &m;
    const char made = next(mgr, edx, idLo, idHi, key);
    t_match = outer;
    uint32_t gameOcc = 1;
    if (made && m.hit) std::memcpy(&gameOcc, m.res + 0x34, 4);
    if (made && m.hit && m.hit->occCount && gameOcc == 0) { // (the game's own occluders, if any, were built and stay)
        using RecordFn = unsigned char*(__thiscall*)(void*, uint32_t, uint32_t);
        using BlockersFn = char(__thiscall*)(void*, const void*, void*);
        if (unsigned char* rec = reinterpret_cast<RecordFn>(At(AddrId::LightRecord))(mgr, idLo, idHi)) {
            const uint32_t count = m.hit->occCount, dw = m.hit->occDw;
            const unsigned char* occ = m.blob + m.hit->recOff + static_cast<size_t>(m.hit->recCount) * 128;
            std::memcpy(m.res + 0x34, &count, 4), std::memcpy(m.res + 0x38, &dw, 4), std::memcpy(m.res + 0x3C, &occ, 4);
            if (reinterpret_cast<BlockersFn>(At(AddrId::OccluderAdd))(mgr, m.res, rec)) g_occluded.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return made;
}

// The functions the applying relies on: the builders' and the record getter's first bytes, the attach's occluder test (other
// builds: OccluderAddCall's signature holds the test)
bool ApplyCodeOk() {
    if (!GameAddr::IsFixed()) return LampCode();
    return Same(At(AddrId::LiteBuild), {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x34}) && Same(At(AddrId::OccluderAdd), {0x83, 0xEC, 0x08, 0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x18}) &&
           Same(At(AddrId::LightRecord), {0x83, 0xEC, 0x08, 0x56, 0x8D, 0x71, 0x04}) && Same(0x006B14E6, {0x8B, 0x47, 0x34, 0x85, 0xC0, 0x74, 0x30});
}

std::mutex g_useMx;                                // Use (menu / pump thread)
std::vector<std::shared_ptr<const LampSet>> g_keep; // (under g_useMx) every set ever used: a thread may still be in a hook with it

// ---- the recorder ----
std::mutex g_recMx;
std::unordered_map<uint64_t, Placed> g_placed; // (under g_recMx) by object id
std::atomic<bool> g_anyPlaced{false};
std::atomic<bool> g_recorderOn{false};
std::atomic<DWORD> g_handlerThread{0}; // the light messages' thread (the attach's): Replay runs only there
uint32_t g_placedMgr = 0;              // (under g_recMx) the light manager of g_placed's entries

// Style files' lamp sets used so far (Use keeps each alive in g_keep): the recorder keeps their lamps too
std::mutex g_fileSetsMx;
std::vector<const LampSet*> g_fileSets; // (under g_fileSetsMx)
bool InAnyTable(const uint32_t* key) {
    for (const Look& l : kLooks)
        if (l.lamps) {
            const auto r = FindLites(*l.lamps, IdOf(key[0], key[1]), key[3]);
            if (r.first != r.second) return true;
        }
    std::lock_guard l(g_fileSetsMx);
    for (const LampSet* s : g_fileSets) {
        const auto r = FindLites(*s, IdOf(key[0], key[1]), key[3]);
        if (r.first != r.second) return true;
    }
    return false;
}
template <class F> void Update(uint32_t idLo, uint32_t idHi, F f) {
    if (!g_anyPlaced.load(std::memory_order_relaxed)) return;
    std::lock_guard l(g_recMx);
    if (const auto it = g_placed.find(IdOf(idLo, idHi)); it != g_placed.end()) f(it->second);
}

// ---- Each lamp: the edits in use, and Reach on the lights ----
std::mutex g_twMx;
std::shared_ptr<const std::vector<LampTweakRow>> g_tweaks; // (under g_twMx) null: none
std::atomic<bool> g_anyTweaks{false};
std::atomic<uint32_t> g_tweaksGen{0}; // bumped at every new table (a freed table's address can come back)
thread_local const uint32_t* t_attachKey = nullptr; // the object being attached (RecordAttach): its lights have no owner id yet
std::mutex g_reachMx;
std::unordered_map<uintptr_t, ReachMark> g_reach; // (under g_reachMx) lights whose reach Apex wrote: the game's bits

bool ReadOwner(const void* light, uint64_t& id) {
    __try {
        const BYTE* L = static_cast<const BYTE*>(light);
        id = IdOf(*reinterpret_cast<const uint32_t*>(L + 0xC8), *reinterpret_cast<const uint32_t*>(L + 0xCC));
        return id != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool ReadReach(uintptr_t L, uint32_t& bits) {
    __try {
        bits = *reinterpret_cast<const uint32_t*>(L + 0x130);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// +0x130 written, then the light's SetTransform with its own matrix (16-byte aligned: the game keeps it with movaps)
bool WriteReach(uintptr_t L, uint32_t bits, bool transform) {
    __try {
        *reinterpret_cast<uint32_t*>(L + 0x130) = bits;
        if (transform) {
            using SetTransformFn = void(__thiscall*)(void*, const float*);
            const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(L);
            reinterpret_cast<SetTransformFn>(*reinterpret_cast<const uintptr_t*>(vt + 0x14))(reinterpret_cast<void*>(L), reinterpret_cast<const float*>(L + 0x30));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const LampTweakRow* FindTweak(const std::vector<LampTweakRow>& v, uint64_t inst, uint32_t group) {
    const auto it = std::lower_bound(v.begin(), v.end(), std::pair<uint64_t, uint32_t>{inst, group},
                                     [](const LampTweakRow& r, const std::pair<uint64_t, uint32_t>& k) { return r.inst < k.first || (r.inst == k.first && r.group < k.second); });
    return it != v.end() && it->inst == inst && it->group == group ? &*it : nullptr;
}
bool TweakOfKey(const uint32_t* key, LampTweakRow& out) {
    std::shared_ptr<const std::vector<LampTweakRow>> t;
    {
        std::lock_guard l(g_twMx);
        t = g_tweaks;
    }
    const LampTweakRow* r = t ? FindTweak(*t, IdOf(key[0], key[1]), key[3]) : nullptr;
    if (r) out = *r;
    return r != nullptr;
}
// ObjectLightBridge's colour thunks and RetintLamps ask through this (inside the game's light code: nothing thrown out)
bool ColourTweak(const void* light, ObjectLightBridge::LampTweak& out) {
    LampTweakRow r;
    if (!TweakOf(light, r)) return false;
    out.hasColour = r.hasColor;
    std::memcpy(out.colour, r.color, sizeof out.colour);
    out.brightness = r.brightness;
    return true;
}
// The lights an attach just made, with their object's Reach (before the game's move computes their bounds)
void ReachNew(const std::vector<uintptr_t>& made, const uint32_t* key) {
    LampTweakRow r;
    const bool edited = g_anyTweaks.load(std::memory_order_relaxed) && TweakOfKey(key, r) && r.reach != 1.0f;
    std::lock_guard l(g_reachMx);
    for (uintptr_t L : made) {
        g_reach.erase(L); // (a new light: a mark at its address was a freed light's, its bits not this one's)
        if (!edited) continue;
        uint32_t now;
        if (!ReachSupported(reinterpret_cast<const void*>(L)) || !ReadReach(L, now)) continue;
        const uint32_t want = ReachFor(now, r.reach);
        if (WriteReach(L, want, false)) g_reach[L] = {now, want};
    }
}

char __fastcall RecordAttach(void* mgr, void* edx, uint32_t idLo, uint32_t idHi, const uint32_t* key) {
    const bool lite = key && key[2] == kLiteType;
    std::vector<uintptr_t> made;
    const uint32_t* const outerKey = t_attachKey;
    std::vector<uintptr_t>* outerMade = nullptr;
    if (lite) t_attachKey = key, outerMade = ObjectLightBridge::CollectCreated(&made);
    const char ok = reinterpret_cast<AttachFn>(EntryChain::Next(EntryChain::Site::LightObjectAttach, EntryChain::Layer::SkyLightRecorder))(mgr, edx, idLo, idHi, key);
    if (lite) t_attachKey = outerKey, ObjectLightBridge::CollectCreated(outerMade);
    // (an object whose LITE made no light, a table's shadow blockers, is left out; without the thunks it cannot be told)
    if (ok && lite && (!made.empty() || !ObjectLightBridge::LampColourActive() || InAnyTable(key))) {
        std::lock_guard l(g_recMx);
        Placed p{IdOf(idLo, idHi), {key[0], key[1], key[2], key[3]}};
        p.mgr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mgr));
        if (p.mgr != g_placedMgr) g_placed.clear(), g_placedMgr = p.mgr; // (another manager: another world, its ids reused)
        g_handlerThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
        if (g_placed.size() < 65536 || g_placed.count(p.id)) g_placed[p.id] = p; // (a bound: full, new lamps go unrecorded; removals keep it far below)
        g_anyPlaced.store(true, std::memory_order_relaxed);
    }
    if (ok && lite && !made.empty()) ReachNew(made, key);
    return ok;
}
char __fastcall RecordMove(void* mgr, void* edx, uint32_t idLo, uint32_t idHi, const float* m, int a, int b, int c) {
    using Fn = char(__fastcall*)(void*, void*, uint32_t, uint32_t, const float*, int, int, int);
    const char moved = reinterpret_cast<Fn>(EntryChain::Next(EntryChain::Site::LightObjectMove, EntryChain::Layer::SkyLightRecorder))(mgr, edx, idLo, idHi, m, a, b, c);
    if (moved && m)
        Update(idLo, idHi, [&](Placed& p) {
            std::memcpy(p.m, m, sizeof p.m);
            p.a = a, p.b = b, p.c = c, p.has |= kMoved;
        });
    return moved;
}
void __fastcall RecordRemove(void* level, void* edx, uint32_t idLo, uint32_t idHi) {
    using Fn = void(__fastcall*)(void*, void*, uint32_t, uint32_t);
    reinterpret_cast<Fn>(EntryChain::Next(EntryChain::Site::LightObjectRemove, EntryChain::Layer::SkyLightRecorder))(level, edx, idLo, idHi);
    if (!g_anyPlaced.load(std::memory_order_relaxed)) return;
    std::lock_guard l(g_recMx);
    g_placed.erase(IdOf(idLo, idHi));
}
char __fastcall RecordColour(void* mgr, void*, uint32_t idLo, uint32_t idHi, float r, float g, float b) {
    const char done = reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, float, float, float)>(At(AddrId::LampSetColour))(mgr, idLo, idHi, r, g, b);
    Update(idLo, idHi, [&](Placed& p) { p.rgb[0] = r, p.rgb[1] = g, p.rgb[2] = b, p.has |= kColour; });
    return done;
}
char __fastcall RecordOn(void* mgr, void*, uint32_t idLo, uint32_t idHi, uint32_t on) { // (only the low byte is set: setne dl)
    const char done = reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, uint32_t)>(At(AddrId::LampSetOn))(mgr, idLo, idHi, on);
    Update(idLo, idHi, [&](Placed& p) { p.on = static_cast<uint8_t>(on & 0xFF) != 0, p.has |= kOn; });
    return done;
}
char __fastcall RecordIntensity(void* mgr, void*, uint32_t idLo, uint32_t idHi, float v) {
    const char done = reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, float)>(At(AddrId::LampSetIntensity))(mgr, idLo, idHi, v);
    Update(idLo, idHi, [&](Placed& p) { p.intensity = v, p.has |= kIntensity; });
    return done;
}
char __fastcall RecordFlag(void* mgr, void*, uint32_t idLo, uint32_t idHi, int v) {
    const char done = reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, int)>(At(AddrId::LampSetFlag))(mgr, idLo, idHi, v);
    Update(idLo, idHi, [&](Placed& p) { p.flag = v, p.has |= kFlag; });
    return done;
}
const BYTE kColourSite[] = {0xD9, 0x40, 0x10, 0x8B, 0x40, 0x08, 0xD9, 0x1C, 0x24, 0x52, 0x50, 0xE8, 0x3B, 0xF1, 0xFF, 0xFF};
const BYTE kOnSite[] = {0x8B, 0x50, 0x0C, 0x8B, 0x40, 0x08, 0x52, 0x50, 0xE8, 0xB2, 0xF1, 0xFF, 0xFF};
const BYTE kIntensitySite[] = {0x8B, 0x40, 0x08, 0x51, 0xD9, 0x1C, 0x24, 0x52, 0x50, 0xE8, 0x23, 0xF0, 0xFF, 0xFF};
const BYTE kFlagSite[] = {0x8B, 0x50, 0x10, 0x52, 0x8B, 0x50, 0x0C, 0x8B, 0x40, 0x08, 0x52, 0x50, 0xE8, 0xF2, 0xEE, 0xFF, 0xFF};
CallSite g_recSites[] = {
    {"lamp colour", AddrId::LampColourCall, AddrId::LampSetColour, kColourSite, sizeof kColourSite, 11, reinterpret_cast<void*>(&RecordColour), false, {}},
    {"lamp on / off", AddrId::LampOnCall, AddrId::LampSetOn, kOnSite, sizeof kOnSite, 8, reinterpret_cast<void*>(&RecordOn), false, {}},
    {"lamp intensity", AddrId::LampIntensityCall, AddrId::LampSetIntensity, kIntensitySite, sizeof kIntensitySite, 9, reinterpret_cast<void*>(&RecordIntensity), false, {}},
    {"lamp light flag", AddrId::LampFlagCall, AddrId::LampSetFlag, kFlagSite, sizeof kFlagSite, 12, reinterpret_cast<void*>(&RecordFlag), false, {}},
};

// ---- live: placing the recorded objects again ----
std::mutex g_qMx;                // the queue and a waiting recorder off (Use and Recorder: pump thread; Replay: render thread)
std::vector<uint64_t> g_queue;   // (under g_qMx) object ids to place again with the active set
bool g_recWantOff = false;       // (under g_qMx) Recorder(false) came while the queue was not empty
bool g_offSettled = false;       // (under g_qMx) the recorder went off with nothing left to place again
bool g_stuck = false;            // (under g_qMx) Present is not on the light messages' thread: the queue waits for a load
long g_replayed = 0, g_replayFailed = 0; // (render thread) since the last empty queue
constexpr size_t kReplayPerFrame = 16;   // a frame's share: about as many objects as a player moving lamps

// The functions Replay calls: their first bytes (the attach and move entries may hold EntryChain's JMP: through it the
// layers run as for the game's own messages, so they are left out here)
bool ReplayCodeOk() {
    if (!GameAddr::IsFixed()) return LampCode();
    return Same(At(AddrId::LightDetach), {0x83, 0xEC, 0x08, 0x53, 0x55, 0x56, 0x57, 0x8B, 0xF1}) && Same(At(AddrId::LampSetFlag), {0x83, 0xEC, 0x08, 0x53, 0x56, 0x8D, 0x71, 0x04}) &&
           Same(At(AddrId::LightRecord), {0x83, 0xEC, 0x08, 0x56, 0x8D, 0x71, 0x04});
}

// One object placed again (SEH only, no C++ objects). 0: done; 1: not in the light manager any more (dropped); 2: a fault
int PlaceAgain(const Placed& p) {
    __try {
        void* const mgr = reinterpret_cast<void*>(static_cast<uintptr_t>(p.mgr));
        const uint32_t lo = static_cast<uint32_t>(p.id), hi = static_cast<uint32_t>(p.id >> 32);
        if (!reinterpret_cast<unsigned char*(__thiscall*)(void*, uint32_t, uint32_t)>(At(AddrId::LightRecord))(mgr, lo, hi)) return 1;
        alignas(16) float m[16];
        alignas(16) uint32_t key[4] = {p.key[0], p.key[1], p.key[2], p.key[3]};
        std::memcpy(m, p.m, sizeof m);
        reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t)>(At(AddrId::LightDetach))(mgr, lo, hi);
        if (!reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, const uint32_t*)>(At(AddrId::LightObjectAttach))(mgr, lo, hi, key)) return 1;
        reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, const float*, int, int, int)>(At(AddrId::LightObjectMove))(mgr, lo, hi, m, p.a, p.b, p.c);
        if (p.has & kColour) reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, float, float, float)>(At(AddrId::LampSetColour))(mgr, lo, hi, p.rgb[0], p.rgb[1], p.rgb[2]);
        if (p.has & kIntensity) reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, float)>(At(AddrId::LampSetIntensity))(mgr, lo, hi, p.intensity);
        if (p.has & kFlag) reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, int)>(At(AddrId::LampSetFlag))(mgr, lo, hi, p.flag);
        if (p.has & kOn) reinterpret_cast<char(__thiscall*)(void*, uint32_t, uint32_t, uint32_t)>(At(AddrId::LampSetOn))(mgr, lo, hi, p.on);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 2;
    }
}

// The recorded objects one of the two sets changes (under neither lock). Pump thread.
void QueueChanged(const LampSet* from, const LampSet* to) {
    if (!g_anyPlaced.load(std::memory_order_relaxed) || !WorldSession::InWorld()) return;
    std::vector<uint64_t> ids;
    {
        std::lock_guard l(g_recMx);
        for (const auto& [id, p] : g_placed) {
            if (!(p.has & kMoved)) continue; // (never placed: nothing to place it with)
            if (Changes(from, p.key) || Changes(to, p.key)) ids.push_back(id);
        }
    }
    if (ids.empty()) return;
    std::lock_guard q(g_qMx);
    std::unordered_set<uint64_t> have(g_queue.begin(), g_queue.end());
    for (uint64_t id : ids)
        if (have.insert(id).second) g_queue.push_back(id);
    LOG_INFO(std::format("[SkyLight] Lamps: {} lamps queued to be placed again with the new lamps", g_queue.size()));
}

void RecorderOff() {
    using EntryChain::Layer, EntryChain::Site;
    for (CallSite& s : g_recSites) Restore(s);
    for (Site site : {Site::LightObjectRemove, Site::LightObjectMove, Site::LightObjectAttach}) EntryChain::Remove(site, Layer::SkyLightRecorder);
    g_anyPlaced.store(false, std::memory_order_relaxed);
    std::lock_guard l(g_recMx);
    g_placed.clear(); // (removals are not seen while it is off: what it kept would go stale)
}

} // namespace

bool Available() { return LampCode(); }

void Recorder(bool on) {
    using EntryChain::Layer, EntryChain::Site;
    std::lock_guard q(g_qMx);
    if (!on) {
        if (!g_recorderOn) return;
        if (!g_queue.empty() && WorldSession::InWorld()) { // the lamps go back first (Replay turns it off after the last)
            g_recWantOff = true;
            return;
        }
        g_queue.clear();
        g_offSettled = true;
        RecorderOff(), g_recorderOn = false, LOG_INFO("[SkyLight] Lamps: the lamp recorder is off (the page is off)");
        return;
    }
    g_recWantOff = false, g_offSettled = false;
    if (g_recorderOn || !LampCode()) return;
    std::string err;
    bool ok = EntryChain::Install(Site::LightObjectAttach, Layer::SkyLightRecorder, reinterpret_cast<void*>(&RecordAttach), &err) &&
              EntryChain::Install(Site::LightObjectMove, Layer::SkyLightRecorder, reinterpret_cast<void*>(&RecordMove), &err) &&
              EntryChain::Install(Site::LightObjectRemove, Layer::SkyLightRecorder, reinterpret_cast<void*>(&RecordRemove), &err);
    for (CallSite& s : g_recSites)
        if (ok && !Write(s)) ok = false, err = std::string(s.name) + " call is not the expected code";
    if (ok && !ReplayCodeOk()) ok = false, err = "the light object code is not the expected code";
    if (!ok) {
        RecorderOff();
        LOG_WARNING("[SkyLight] Lamps: the lamp recorder is off (" + err + ")");
        return;
    }
    g_recorderOn = true;
    LOG_INFO("[SkyLight] Lamps: the lamp recorder is on");
}

void Use(std::shared_ptr<const LampSet> set) {
    std::lock_guard l(g_useMx);
    const LampSet* s = set.get();
    const LampSet* const was = g_set.load();
    if (s == was) return;
    if (!s) {
        g_set.store(nullptr, std::memory_order_release);
        Restore(g_build);
        EntryChain::Remove(EntryChain::Site::LightObjectAttach, EntryChain::Layer::SkyLightLamps);
        LOG_INFO(std::format("[SkyLight] Lamps: the game's lamps from now on ({} built with the style's lights, {} with its occluders)", g_applied.load(), g_occluded.load()));
        QueueChanged(was, nullptr);
        return;
    }
    if (std::find(g_keep.begin(), g_keep.end(), set) == g_keep.end()) {
        g_keep.push_back(set);
        if (std::none_of(std::begin(kLooks), std::end(kLooks), [s](const Look& l) { return l.lamps == s; })) {
            std::lock_guard f(g_fileSetsMx);
            g_fileSets.push_back(s);
        }
    }
    std::string err;
    bool ok = ApplyCodeOk();
    if (!ok) err = "the light build code is not the expected code";
    ok = ok && EntryChain::Install(EntryChain::Site::LightObjectAttach, EntryChain::Layer::SkyLightLamps, reinterpret_cast<void*>(&ApplyHook), &err);
    if (ok) g_set.store(s, std::memory_order_release); // (before the redirect: until it is written the layer's match goes unused)
    if (ok && !Write(g_build)) ok = false, err = "the light build call is not the expected code";
    if (!ok) {
        g_set.store(nullptr, std::memory_order_release);
        EntryChain::Remove(EntryChain::Site::LightObjectAttach, EntryChain::Layer::SkyLightLamps);
        LOG_WARNING("[SkyLight] Lamps: the game's lamps kept (" + err + ")");
        return;
    }
    LOG_INFO(std::format("[SkyLight] Lamps: lamps placed or loaded from now on use the style's lights ({} table rows)", s->count));
    QueueChanged(was, s);
}

void Replay() {
    if (g_modsNew.exchange(false, std::memory_order_acq_rel)) // the lamps built before the scan ended got the game's LITE
        if (const LampSet* s = g_set.load(std::memory_order_acquire); s && std::any_of(s->lites, s->lites + s->count, [](const LookLite& r) { return r.base == 0; }))
            QueueChanged(s, nullptr);
    std::vector<uint64_t> batch;
    {
        static bool wasInWorld = false;
        const bool inWorld = WorldSession::InWorld();
        std::lock_guard q(g_qMx);
        if (!inWorld) g_queue.clear(), g_stuck = false; // (the world went: its objects with it)
        if (wasInWorld && !inWorld && g_anyPlaced.load(std::memory_order_relaxed)) { // its records too: ids come back in the next save
            std::lock_guard l(g_recMx);
            g_placed.clear();
        }
        if (wasInWorld && !inWorld) { // (its lights are freed: their addresses come back as other lights)
            std::lock_guard l(g_reachMx);
            g_reach.clear();
        }
        wasInWorld = inWorld;
        if (g_queue.empty()) {
            if (g_recWantOff) {
                g_recWantOff = false, g_offSettled = true;
                RecorderOff(), g_recorderOn = false;
                LOG_INFO("[SkyLight] Lamps: the lamp recorder is off (the page is off)");
            }
            return;
        }
        if (GetCurrentThreadId() != g_handlerThread.load(std::memory_order_relaxed)) {
            static bool told = false;
            g_stuck = true;
            if (!told) told = true, LOG_WARNING("[SkyLight] Lamps: Present is not on the light messages' thread; lamps wait for the next load");
            return;
        }
        const size_t n = std::min(kReplayPerFrame, g_queue.size());
        batch.assign(g_queue.begin(), g_queue.begin() + n);
        g_queue.erase(g_queue.begin(), g_queue.begin() + n);
    }
    for (uint64_t id : batch) {
        Placed p{};
        {
            std::lock_guard l(g_recMx);
            const auto it = g_placed.find(id);
            if (it == g_placed.end()) continue; // (removed since it was queued)
            p = it->second;
        }
        const int r = PlaceAgain(p);
        if (r == 2) g_replayFailed++;
        if (r != 0) continue;
        g_replayed++;
        std::lock_guard l(g_recMx); // the detach dropped it and the attach recorded it bare: what it had stays
        g_placed[id] = p;
    }
    std::lock_guard q(g_qMx);
    if (g_queue.empty()) {
        ObjectLightBridge::RequestRigRefresh(); // the object rigs gather the new lights once
        LOG_INFO(std::format("[SkyLight] Lamps: {} lamps placed again live ({} faults)", g_replayed, g_replayFailed));
        g_replayed = g_replayFailed = 0;
    }
}

bool Settled() {
    std::lock_guard q(g_qMx);
    return (g_recorderOn || g_offSettled) && g_queue.empty();
}

bool Replaying() {
    std::lock_guard q(g_qMx);
    return !g_queue.empty() && !g_stuck;
}

const LampSet* Active() { return g_set.load(std::memory_order_acquire); }

void SetModsLites(std::vector<std::pair<uint64_t, uint32_t>> keys) {
    std::sort(keys.begin(), keys.end());
    auto m = std::make_shared<const std::vector<std::pair<uint64_t, uint32_t>>>(std::move(keys));
    const auto was = g_modsLites.exchange(m, std::memory_order_acq_rel);
    if (!was || *was != *m) g_modsNew.store(true, std::memory_order_release);
}

std::vector<Placed> Recorded() {
    std::lock_guard l(g_recMx);
    std::vector<Placed> out;
    out.reserve(g_placed.size());
    for (const auto& [id, p] : g_placed) out.push_back(p);
    return out;
}

bool KeyOf(uint64_t id, uint32_t key[4]) {
    if (!g_anyPlaced.load(std::memory_order_relaxed)) return false;
    std::lock_guard l(g_recMx);
    const auto it = g_placed.find(id);
    if (it == g_placed.end()) return false;
    std::memcpy(key, it->second.key, sizeof it->second.key);
    return true;
}

void Tweaks(std::shared_ptr<const std::vector<LampTweakRow>> t) {
    if (t && t->empty()) t = nullptr;
    {
        std::lock_guard l(g_twMx);
        if (t == g_tweaks || (t && g_tweaks && *t == *g_tweaks)) return;
        g_tweaks = t;
    }
    g_anyTweaks.store(t != nullptr, std::memory_order_relaxed);
    g_tweaksGen.fetch_add(1, std::memory_order_release);
    ObjectLightBridge::SetLampTweaks(t ? &ColourTweak : nullptr);
    LOG_INFO(std::format("[SkyLight] Each lamp: {} lamps edited", t ? t->size() : 0));
}

bool AnyTweaks() { return g_anyTweaks.load(std::memory_order_relaxed); }
uint32_t TweaksGeneration() { return g_tweaksGen.load(std::memory_order_acquire); }

bool TweakOf(const void* light, LampTweakRow& out) {
    if (!g_anyTweaks.load(std::memory_order_relaxed)) return false;
    if (const uint32_t* key = t_attachKey) return TweakOfKey(key, out);
    uint64_t id;
    uint32_t key[4];
    return ReadOwner(light, id) && KeyOf(id, key) && TweakOfKey(key, out);
}

bool ReachSupported(const void* light) {
    if (!LampCode()) return false;
    __try {
        const uintptr_t vt = *static_cast<const uintptr_t*>(light);
        const uintptr_t set = *reinterpret_cast<const uintptr_t*>(vt + 0x14), bounds = *reinterpret_cast<const uintptr_t*>(vt + 0x50);
        return bounds == At(AddrId::ReachBounds) && (set == At(AddrId::ReachSetTransform3) || set == At(AddrId::ReachSetTransform4) ||
                                                     set == At(AddrId::ReachSetTransform5) || set == At(AddrId::ReachSetTransform6));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool FollowReach(const std::vector<uintptr_t>& lights, std::vector<uintptr_t>* changed) {
    const DWORD handler = g_handlerThread.load(std::memory_order_relaxed);
    if (handler && GetCurrentThreadId() != handler) return false; // (none yet: nothing recorded, so nothing to write)
    std::lock_guard l(g_reachMx);
    if (g_reach.empty() && !g_anyTweaks.load(std::memory_order_relaxed)) return true;
    std::unordered_map<uintptr_t, ReachMark> kept;
    for (uintptr_t L : lights) {
        LampTweakRow r;
        const float k = TweakOf(reinterpret_cast<const void*>(L), r) ? r.reach : 1.0f;
        const auto it = g_reach.find(L);
        const ReachMark* m = it != g_reach.end() ? &it->second : nullptr;
        uint32_t now;
        if ((!m && k == 1.0f) || !ReachSupported(reinterpret_cast<const void*>(L)) || !ReadReach(L, now)) continue;
        const uint32_t orig = ReachOrig(now, m), want = ReachFor(orig, k);
        if (want != now) {
            if (!WriteReach(L, want, true)) continue;
            if (changed) changed->push_back(L);
        }
        if (k != 1.0f) kept[L] = {orig, want};
    }
    g_reach.swap(kept); // (lights not enumerated any more are gone)
    return true;
}

} // namespace SkyLight::Lamps
