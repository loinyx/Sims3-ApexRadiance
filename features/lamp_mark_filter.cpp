// Rooms keep their light when their lamps did not change (part of Night Lighting, 2026-09-30).
//
// The indoor light broke for a moment at every floor switch; the light information should stay cached and change only
// when something changes. F6 capture: at every floor switch the game restarted room 0 of every story and every room holding
// a lamp (return address 0x006C7451 in FUN_006c7250), twice within 16 ms, and solved them again in 110-140 ms, with the same
// ambient, light counts and normalisation as before. Two studies (30/09):
// - The mark comes from the lamp entry update FUN_006c7ba0 (the entry's vtable slot +8, run by FUN_006c7250 for the
//   entries flagged dirty): for a lamp (light vfunc+0x18 = 0x00620D60, false, in 7 of the 9 light classes) it finds the
//   lamp's room (FUN_006c7b20), rewrites its lit bit and lit colour (FUN_006bdca0) and then marks the room changed
//   (FUN_006c7160: 0x006C7CCA for the room it left when it moved, 0x006C7CD6 always) without comparing anything. The
//   entries are flagged by FUN_006c4cf0 from the light manager's messages (transform 0x3361F6C9 and colour 0x966EC80A
//   always, intensity, enable and alpha only on a change); which one a floor switch sends is not known yet (the counters
//   below tell).
// - Nothing of the room solve reads the shown story or a light's visibility: the gather (FUN_006c7820) takes the lamp by
//   its room, flags, lit bit, lit colour sum and type; the point solve by its values. So a lamp whose values are all as they
//   were gives its rooms exactly the light they already have.
// So the call at 0x006C7CD6 goes through MarkThunk: the lamp's values (Signature) are compared with the last time it marked
// its rooms (per story tree level and light); the same values keep the rooms' solve (the mark is dropped), anything else
// marks as before. First sight, window lights (types 7 and 8: the long path, they follow the sky) and anything unreadable
// always mark. Left as they are: the occluder entries (0x006C7939: objects that fade or hide block light differently, their
// rooms must be solved again), room creation (0x006C5806, FUN_006c57b0: a room built again) and object removal marks
// (0x006C75A1 in FUN_006c7550, run by FUN_006c7610 for an object's light and occluder entries).
// Physical indoor lamps (stage 4): the mark of the room a lamp left (0x006C7CCA, right before 0x006C7CD6 in the same
// function: "cmp eax,[esi+1Ch]; je; mov ecx,[esi+14h]; push eax; call", eax = the room it was registered in) goes through
// LeftThunk: held until the new room's mark, made then unless OutdoorDelta takes the move into another room.
#include "lamp_mark_filter.h"
#include "lot_light_bridge.h"
#include "game_addresses.h"
#include "memory_patch.h"
#include "apex_log.h"
#include "hook_guard.h"
#include "build_flavor.h"
#include "level_light_share.h"
#include "rt_outdoor_lamps.h"
#include "outdoor_delta.h"
#include "recorder.h"
#include "object_light_bridge.h"
#include "unlit_rooms.h"
#include "room_ambient_policy.h"
#include "drag_lite.h"
#include "dev_switches.h"
#include "entry_chain.h"
#include "object_legs.h"
#include "phys_lamp_pick.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {

// Steam 1.67.2 values; Install takes them from GameAddr on every build (every site still checked byte by byte)
uintptr_t kMarkCall = 0x006C7CD6;             // in FUN_006c7ba0: CALL FUN_006c7160, ecx = entry+0x14 (tree level), push entry+0x1C
uintptr_t kMark = 0x006C7160;                 // FUN_006c7160: thiscall(treeLevel, int room) ret 4: the room goes into tl+8
uintptr_t kLitCall = 0x006C7CB6;              // "mov ecx, edi; call FUN_006bdca0": edi = the light, esi = the entry
uintptr_t kEntryFlag = 0x006C4CF0;            // FUN_006c4cf0(objId): flags every light and occluder entry of an object
// The light manager's message handlers that flag entries (development build: counted, then the game's call)
// (GameAddr EntryFlagCall0..4, by address; Steam 1.67.2: 0x006B0A8D, 0x006B0B33, 0x006B0BFA, 0x006B0C9A, 0x006B0D26)
uintptr_t kFlagSites[5] = {};
constexpr const char* kFlagNames[5] = {"transform", "intensity", "colour", "enable", "alpha"};

std::vector<MemPatch::PatchLocation> g_patches;
bool g_installed = false, g_flagsCounted = false;
std::atomic<bool> g_on{false}; // (15/10: off by default, the maintainer's tested setting for 2.13.1; Developer page "Rooms keep their light...")
uintptr_t g_markTarget = kMark;
uintptr_t g_flagTarget = kEntryFlag;
std::atomic<long> g_first{0}, g_changed{0}, g_kept{0}, g_windows{0}, g_unread{0}, g_off{0}, g_held{0};
volatile long g_flagCount[5] = {};

struct Key {
    uintptr_t tl, light;
    bool operator==(const Key&) const = default;
};
struct KeyHash {
    size_t operator()(const Key& k) const { return std::hash<uintptr_t>()(k.tl) ^ (std::hash<uintptr_t>()(k.light) * 31u); }
};
std::mutex g_mx;
// A lamp at its last mark: its values, and what a player sees change (on or off, where it is, its room)
struct LampState {
    uint64_t sig;
    bool on;
    float pos[3];
    int room;
    DWORD eventsFrom = 0; // switches on or off seen since this tick (a light that keeps switching itself is left out)
    int events = 0;
    float editable[5] = {}; // base RGB, intensity, enabled; excludes animated fade
    DWORD editUntil = 0;    // an edit (move, switch, colour) is going on until then: its next changes are part of it
    DWORD lastAuto = 0;     // (auto_light_priority) its latest quiet mark: at most one every 5 s
    uintptr_t entry = 0;    // its light entry at its last update (GPU room lamps: OwnObjectEditTaken)
    uint32_t raw[34] = {};  // (diagnostics) the signature's dwords at its last mark (ReadSigDwords)
    bool rawSet = false;
    DWORD quietFrom = 0;    // marks with changed values and no edit since then (10 s window)
    uint16_t quietMarks = 0;
    bool quietLogged = false;
};
std::atomic<long> g_autoSelfOn{0}, g_autoDuskOn{0}; // automatic switch-ons left out of the lamp edits (counters)
constexpr DWORD kEditHoldMs = 2000;
std::unordered_map<Key, LampState, KeyHash> g_sig; // (tree level, light) -> the lamp at its last mark
// The story (tree level) each lamp marked last: a first mark on another story of the same lot is the lamp moved between
// stories (05/10, F8: nothing sent its lot again, and the rooms that gathered while the game registered it missed it)
// A lot rebuilt on entry gives every story a new tree level: the same story number is no move (it counted as a lamp edit,
// with the edit hold and a whole-lot resend, at every lot entry)
std::unordered_map<uintptr_t, std::pair<uintptr_t, int>> g_lampStory; // light -> {tree level, its story} (under g_mx)
std::atomic<long> g_rebuiltNotMoved{0}; // first marks on a rebuilt tree level of the same story, not taken as moves

// A lamp switched on or off, or moved (the lighting is refreshed then too, kept cheap): a switch waits 120 ms; a move still waits 200 ms after its last change (a drag:
// once when it stops). At most once per RoomAmbientPolicy::LampLotGap per lot (2 s; 500 ms for a lamp into another room or
// story, or many lamps, 12/10); never while dusk/dawn switches every lamp at once.
// Not the whole world as the shortcut: only the rooms of that lot (every story), on the light tree thread, and the rigs.
// Since 05/10 the rooms that take an edited lamp are sent at once by the edit itself (LevelLightShare, "Lamp edits first"),
// so this is the safety net: rooms gathered after the change keep their solve, and for lamps that only moved (same room, on
// or off as before) only the rooms whose list holds them are sent.
constexpr DWORD kWindowGapMs = 1500; // window light marks this far apart are two bursts (WindowBurstStart)
constexpr float kMoveMin = 0.10f; // m: animated lamps wobble less
constexpr DWORD kSelfWindow = 10000; // ms
constexpr int kSelfMax = 3;          // more switches on or off than this within kSelfWindow: a light switching itself, left out
constexpr int kLotLamps = 8;         // lamps that moved, per lot refresh (more: every room of the lot)
struct LotDue {
    DWORD due = 0, last = 0, changed = 0;
    bool switchOnly = false;
    bool allRooms = false; // a lamp into another room, a lamp moved and switched, or more than kLotLamps lamps: every room
    bool relocated = false; // (07/10) a lamp into another room, or moved and switched: its rooms are sent (RelightLampSwitch), none kept
    int lampCount = 0;
    uintptr_t lamps[kLotLamps] = {};
    // lamps switched where they are (06/10): only the rooms they can reach (LevelLightShare::RelightLampSwitch)
    int switchCount = 0;
    LevelLightShare::LampSwitch switched[kLotLamps] = {};
};
std::unordered_map<uintptr_t, LotDue> g_lotDue; // tracker -> when its refresh is due (under g_mx); due 0 = none pending
std::atomic<long> g_lampEvents{0}, g_lotRefreshes{0}, g_lotSkippedDusk{0};
std::atomic<bool> g_editRefresh{false};
// Mass switches (switching all the lights of a big lot took 3-7 s to settle): the player's switches are counted
// in a window; MassSwitchActive lets the room queue give the rooms a quick pass first (room_light_queue.cpp)
constexpr int kMassSwitches = 3;
constexpr DWORD kMassWindowMs = 1500, kMassHoldMs = 1500;
std::atomic<DWORD> g_massLast{0};
std::atomic<long> g_massEvents{0};
std::atomic<float>& NightLevelRef();
// Every switch is counted here, the light's own self-switching test aside (06/10 capture: after testing "all the lights"
// four times within 10 s every lamp of the lot counted as switching itself, so the burst was neither a lamp edit nor a mass
// switch). kMassSwitches DIFFERENT lights within kMassWindowMs make a burst; a light flickering alone never does. True while
// a burst is on (the switch is the player's even when the light switched often).
std::mutex g_massMx;
struct RecentSwitch {
    uintptr_t light;
    DWORD tick;
};
RecentSwitch g_recent[16] = {};
int g_recentNext = 0;
bool NoteSwitch(uintptr_t light, DWORD tick) {
    // dusk / dawn switches every lamp itself: not the player
    const float night = NightLevelRef().load(std::memory_order_relaxed);
    if (night < 0.0f || (night > 0.02f && night < 0.98f)) return false;
    int distinct = 0;
    {
        std::lock_guard<std::mutex> lk(g_massMx);
        g_recent[g_recentNext] = RecentSwitch{light, tick};
        g_recentNext = (g_recentNext + 1) % static_cast<int>(std::size(g_recent));
        uintptr_t seen[std::size(g_recent)];
        for (const RecentSwitch& r : g_recent) {
            if (!r.light || tick - r.tick > kMassWindowMs) continue;
            if (std::find(seen, seen + distinct, r.light) == seen + distinct) seen[distinct++] = r.light;
        }
    }
    if (distinct < kMassSwitches) return GetTickCount() - g_massLast.load(std::memory_order_relaxed) <= kMassHoldMs && g_massLast.load() != 0;
    if (tick - g_massLast.load(std::memory_order_relaxed) > kMassHoldMs) g_massEvents.fetch_add(1, std::memory_order_relaxed);
    g_massLast.store(std::max<DWORD>(tick, 1), std::memory_order_relaxed);
    return true;
}
// Any switch of the player's (the quick pass for one lamp too): a lamp switched on or off where it is, not a
// light switching itself (past kSelfMax switches in kSelfWindow), not at dusk or dawn. Switches less than kMassHoldMs apart
// are one event, so "all the lights" is one too.
std::atomic<DWORD> g_switchLast{0};
std::atomic<long> g_switchEvents{0};
std::atomic<DWORD> g_switchStart{0}; // the first switch of the current event
std::atomic<unsigned long> g_switchSerial{0}; // counts the switches: a solve begun after one has a serial at least its own (no tick step to share)
void NoteUserSwitch(DWORD tick) {
    const float night = NightLevelRef().load(std::memory_order_relaxed);
    if (night < 0.0f || (night > 0.02f && night < 0.98f)) return;
    if (tick - g_switchLast.load(std::memory_order_relaxed) > kMassHoldMs) {
        g_switchStart.store(tick, std::memory_order_relaxed);
        g_switchEvents.fetch_add(1, std::memory_order_relaxed);
    }
    g_switchLast.store(std::max<DWORD>(tick, 1), std::memory_order_relaxed);
    g_switchSerial.fetch_add(1, std::memory_order_relaxed);
}
// The night level at the last Present (-1 = no world): while dusk or dawn switches every lamp, switches are not lamp edits
std::atomic<float> g_nightLevel{-1.0f};
std::atomic<float>& NightLevelRef() { return g_nightLevel; }
// 12/10, lamp edits all at once (AtriumHold): every player edit (switch, value, move, drag step, a lamp added or removed)
// starts or extends the edit hold. The serial grows by one at each: the room solves are stamped with it (RoomLightQueue
// NoteSolveStart), so a room counts as solved for an edit only by a solve begun after it, even in the same tick step.
std::atomic<DWORD> g_editLast{0};
std::atomic<DWORD> g_windowLast{0}, g_windowBurst{0}; // (WindowBurstStart) the last window light mark, the first of its burst
std::atomic<unsigned long> g_editSerial{0};
std::atomic<long> g_editEvents{0};
void NoteEditNow(DWORD tick) {
    const float night = g_nightLevel.load(std::memory_order_relaxed);
    if (night < 0.0f || (night > 0.02f && night < 0.98f)) return; // no world, or dusk / dawn switching every lamp
    g_editSerial.fetch_add(1, std::memory_order_relaxed);
    g_editLast.store(std::max<DWORD>(tick, 1), std::memory_order_release); // after the serial: a reader of the tick sees its serial
    g_editEvents.fetch_add(1, std::memory_order_relaxed);
}

inline void Mix(uint64_t& h, uint32_t v) { h = (h ^ v) * 1099511628211ull; }
inline void MixDwords(uint64_t& h, uintptr_t at, int n) {
    for (int k = 0; k < n; k++) Mix(h, *reinterpret_cast<const uint32_t*>(at + k * 4));
}
// The lamp as the room solve takes it: its room, the lit bit (+0x100 & 0x20) and the object's flags (entry+0x20 record,
// +0x90), the values +0x10 (4), the type +0xB0, +0xC0..+0xDC, the lit colour +0xE0..+0xEC (FUN_006bdca0 has just written
// it), the first base-colour component +0xF0, the position +0x120 (3) and range +0x130, the cone of spot lights
// (types 4 and 5: +0x170, 13 dwords). The separate editable sample wakes terrain reconciliation without changing
// this room-mark signature; animated fade +0x20 does not wake it. False when it cannot be read.
bool Signature(uintptr_t entry, uintptr_t light, int room, uint64_t& h, int& type, bool& on, float* pos, float* editable) {
    __try {
        h = 1469598103934665603ull;
        const float* lit = reinterpret_cast<const float*>(light + 0xE0); // the lit colour: 0 when the game switched it off
        on = (*reinterpret_cast<const BYTE*>(light + 0x100) & 0x20) && lit[0] + lit[1] + lit[2] > 1e-3f;
        std::memcpy(pos, reinterpret_cast<const void*>(light + 0x120), 3 * sizeof(float));
        Mix(h, static_cast<uint32_t>(room));
        Mix(h, *reinterpret_cast<const BYTE*>(light + 0x100) & 0x20);
        if (const uintptr_t info = *reinterpret_cast<const uintptr_t*>(entry + 0x20)) Mix(h, *reinterpret_cast<const BYTE*>(info + 0x90) & 0x6);
        type = *reinterpret_cast<const int*>(light + 0xB0);
        if ((type >= 3 && type <= 6) || type == 11) {
            std::memcpy(editable, reinterpret_cast<const void*>(light + 0xF0), 3 * sizeof(float));
            editable[3] = *reinterpret_cast<const float*>(light + 0x10);
            editable[4] = (*reinterpret_cast<const BYTE*>(light + 0x100) & 0x40) ? 1.0f : 0.0f;
        }
        Mix(h, static_cast<uint32_t>(type));
        MixDwords(h, light + 0x10, 4);
        MixDwords(h, light + 0xC0, 8);
        MixDwords(h, light + 0xE0, 5);
        MixDwords(h, light + 0x120, 3);
        MixDwords(h, light + 0x130, 1);
        if (type == 4 || type == 5) MixDwords(h, light + 0x170, 13);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// (diagnostics) The dword ranges Signature mixes, in its order; the last 13 only for spot lights (types 4 and 5)
constexpr struct { uint16_t at, n; } kSigRanges[] = {{0x10, 4}, {0xC0, 8}, {0xE0, 5}, {0x120, 3}, {0x130, 1}, {0x170, 13}};
int SigDwordCount(int type) { return type == 4 || type == 5 ? 34 : 21; }
uint16_t SigDwordOffset(int k) {
    for (const auto& r : kSigRanges) {
        if (k < r.n) return static_cast<uint16_t>(r.at + k * 4);
        k -= r.n;
    }
    return 0;
}
bool ReadSigDwords(uintptr_t light, int type, uint32_t* out) {
    __try {
        int k = 0;
        for (const auto& r : kSigRanges) {
            if (k + r.n > SigDwordCount(type)) break;
            std::memcpy(out + k, reinterpret_cast<const void*>(light + r.at), r.n * sizeof(uint32_t));
            k += r.n;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- Lamp lighting: Instant (2.12.3 + RT). The occluder mark of a GPU-handled lamp's own object (14/10 review, in-game) ----
// Dragging a lamp the GPU draws marked no room through its lamp entry, yet room 0 of every story and the rooms through its
// openings were solved 0.7-3 s after the release. The lamp's object also has an occluder entry: its update FUN_006c78e0
// (esi = the entry) finds the room under the object ([entry+0x24] +0x2C / +0x30, x and z, as FUN_006a4ee0 takes them;
// dumpbin 14/10) and marks it at 0x006C7939 ("mov ecx,[esi+14h]; push eax; mov [esi+1Ch],eax; call 0x006C7160") on every
// drag step, whatever moved. An occluder whose point is within kOwnObjectM (horizontally) of a lamp head the GPU handled on
// the same story within kOwnObjectMs is taken as that lamp's object: its mark is dropped (the GPU draws the lamp). While
// Lamp lighting is Classic no edit is GPU-handled: every occluder mark goes through as the game makes it.
// UNVERIFIED that every lamp object has an occluder entry: the counters tell.
uintptr_t kOccMarkCall = 0x006C7939; // GameAddr OccMarkCall
uintptr_t kLeftMarkCall = 0x006C7CCA; // GameAddr LampLeftMarkCall
bool g_leftInstalled = false;
std::atomic<long> g_leftDropped{0}, g_leftMade{0}, g_physFirst{0}, g_intoRoom0{0};
constexpr float kOwnObjectM = 1.5f;
constexpr DWORD kOwnObjectMs = 600;
struct HandledEdit {
    uintptr_t tl = 0;
    float pos[3] = {};
    DWORD at = 0;
};
HandledEdit g_handled[16]; // (under g_mx)
int g_handledNext = 0;
std::atomic<DWORD> g_handledAt{0};
std::atomic<long> g_occMarks{0}, g_occDropped{0};
bool g_occInstalled = false;
// The lights whose edits the GPU took lately (any kind): the changed-room walk tells a GPU edit's rooms from a real edit's
struct HandledLight {
    std::atomic<uintptr_t> light{0};
    std::atomic<DWORD> at{0};
};
HandledLight g_handledLights[64];
std::atomic<uint32_t> g_handledLightNext{0};
void NoteHandledLight(uintptr_t light) {
    HandledLight& h = g_handledLights[g_handledLightNext.fetch_add(1, std::memory_order_relaxed) % std::size(g_handledLights)];
    h.at.store(0, std::memory_order_relaxed);
    h.light.store(light, std::memory_order_relaxed);
    h.at.store(std::max<DWORD>(GetTickCount(), 1), std::memory_order_release);
}
void NoteHandledEdit(uintptr_t tl, const float pos[3]) {
    const DWORD now = std::max<DWORD>(GetTickCount(), 1);
    std::lock_guard<std::mutex> lk(g_mx);
    HandledEdit& h = g_handled[g_handledNext];
    g_handledNext = (g_handledNext + 1) % static_cast<int>(std::size(g_handled));
    h.tl = tl, h.at = now;
    std::memcpy(h.pos, pos, sizeof h.pos);
    g_handledAt.store(now, std::memory_order_relaxed);
}
bool OccluderPoint(uintptr_t entry, float& x, float& z) { // POD (SEH)
    __try {
        const uintptr_t occ = *reinterpret_cast<const uintptr_t*>(entry + 0x24);
        if (!occ) return false;
        x = *reinterpret_cast<const float*>(occ + 0x2C);
        z = *reinterpret_cast<const float*>(occ + 0x30);
        return std::isfinite(x) && std::isfinite(z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// An occluder entry's object (FUN_006c6090 makes the entry: +0x08 its 64-bit id, the tl+0xD4 map's key; +0x20 its lighting
// record, whose shapes +0x40..+0x44 the room's 3D gather 0x0069E3F0 pushes into the object's record: shape = the first). POD (SEH)
void OccluderObject(uintptr_t entry, uint64_t& id, uintptr_t& shape) {
    __try {
        id = *reinterpret_cast<const uint64_t*>(entry + 0x08);
        const uintptr_t info = *reinterpret_cast<const uintptr_t*>(entry + 0x20);
        const uintptr_t* b = info ? *reinterpret_cast<uintptr_t* const*>(info + 0x40) : nullptr;
        shape = b && b != *reinterpret_cast<uintptr_t* const*>(info + 0x44) ? *b : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        id = 0, shape = 0;
    }
}
// GPU room lamps (developer): FUN_006c7250 updates the occluder entries (tl+0xD4, the NewOccluder entries flagged with the
// light entries by FUN_006c4cf0) before the light entries (tl+0x90; dumpbin 2026-11-02), so a lamp's switch or value edit
// marks the room under its object here before LampMarkFilter takes the edit itself; the game then gathers that room and the
// changed-room walk sends the rooms of other stories taking its lamps (a switch off: story 2 room 5 and
// story 1 room 2 solved before the settle, their kept solves replaced). True: the occluder point is within kOwnObjectM of
// such a lamp on story tl whose values differ from its last update, did not move, and whose edit OutdoorDelta would take now
// (TakesLampEdit dry). A value edit it then refuses still marks the lamp's room through the lamp entry update.
// UNVERIFIED in game: that the message handler changes what Signature reads before this update (the object record's
// +0x90 bits, the enable bit), and that the occluder point is the lamp's own object.
// Physical indoor lamps (stage 5): a lamp object carries no 3D blocker of the rooms' records (the room lamp probe's dumps:
// of 235 lamps listed by 77 rooms with 3D records, 231 lie outside every record's sphere; the other 4 sit on or beside
// furniture whose record holds them, none a record of the lamp's own), so its occluder mark only sends its room to a solve. A
// physical move (into another room too) and a new lamp whose edit OutdoorDelta takes drop it as well: a new lamp is a light
// of the story's registry with no update seen yet (UNVERIFIED that it is registered when its object's occluder updates; the
// counters tell).
uintptr_t TrackerOf(uintptr_t tl); // below
bool NewLampAt(uintptr_t light, float x, float z) { // POD (SEH): a lamp class whose light is within kOwnObjectM of (x, z)
    __try {
        const int type = *reinterpret_cast<const int*>(light + 0xB0);
        const float* p = reinterpret_cast<const float*>(light + 0x120);
        const float dx = p[0] - x, dz = p[2] - z;
        return ((type >= 3 && type <= 6) || type == 11) && dx * dx + dz * dz <= kOwnObjectM * kOwnObjectM;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int StoryOfTl(uintptr_t tl) { // POD (SEH)
    __try {
        return *reinterpret_cast<const int*>(tl + 0x1A0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -99;
    }
}
std::atomic<long> g_occPhysMove{0}, g_occPhysNew{0};
// An occluder is the lamp's own object only with evidence: its point lies by the lamp's head and moved as the head did since both
// were last seen (PhysLampPick::OwnObjectStep; an object moved near a lamp with an edit going on, or near an animated lamp,
// keeps its mark), and a new lamp is one absent from the lot's registry snapshot (PhysLampPick::NewLampEvidence; an old lamp
// whose entry never updated is not new). Each occluder entry's last point (OccDecideImpl).
// UNVERIFIED: that a lamp object's point lies within kOwnNearM of its light's head (a lamp further off keeps its mark: a solve)
constexpr float kOwnStepM = 0.05f, kOwnNearM = 0.5f;
struct OccPoint {
    float x, z;
    uint64_t id;
};
std::unordered_map<uintptr_t, OccPoint> g_occPoint; // (under g_mx) occluder entry -> its point (x, z) and object at its last mark
PhysLampPick::OccMove g_occMoves[32]; // (under g_mx) the latest occluder moves, a ring (FurnitureMovedWith)
int g_occMoveAt = 0;
constexpr DWORD kFurnitureMoveMs = 600; constexpr float kFurnitureNearM = 1.0f;
thread_local bool t_onFurniture = false; // (OccDecideImpl) the occluder moved with a lamp standing on furniture: its mark solves the room
bool OwnObjectEditTaken(uintptr_t tl, float x, float z, bool hadPoint, const float occWas[2]) {
    const bool physical = OutdoorDelta::RoomLampPhysical();
    // (physical) TakesLampEditPhys refuses every lamp of a lot that is not the active one: no scan of its lamps for each occluder
    // mark (a neighbour's 60 objects updated at dawn each scanned every lamp of its story)
    if (physical && TrackerOf(tl) != RtOutdoorLamps::ActiveTracker()) return false;
    const float occNow[2] = {x, z};
    struct Pending { uintptr_t light; bool wasOn, moved; int room; float x, z; bool value; };
    Pending pend[8];
    int np = 0;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        const DWORD tick = GetTickCount();
        for (const auto& [key, was] : g_sig) {
            if (key.tl != tl || !was.entry || np >= static_cast<int>(std::size(pend))) continue;
            const float dx = was.pos[0] - x, dz = was.pos[2] - z;
            const bool wasClose = dx * dx + dz * dz <= kOwnObjectM * kOwnObjectM;
            if (!wasClose && !physical) continue;
            uint64_t h = 0;
            int type = 0;
            bool on = false;
            float pos[3] = {}, editable[5] = {};
            if (!Signature(was.entry, key.light, was.room, h, type, on, pos, editable) || h == was.sig || !((type >= 3 && type <= 6) || type == 11)) continue;
            if (!PhysLampPick::OwnObjectStep(hadPoint, occWas, occNow, was.pos, pos, kOwnStepM, kOwnNearM)) continue;
            const float mx = pos[0] - was.pos[0], my = pos[1] - was.pos[1], mz = pos[2] - was.pos[2];
            const float m2 = mx * mx + my * my + mz * mz;
            if (physical) { // (its object moved with it: its point near where the lamp was or is now; an edit MarkDecideImpl takes)
                const float nx = pos[0] - x, nz = pos[2] - z;
                if (!wasClose && nx * nx + nz * nz > kOwnObjectM * kOwnObjectM) continue;
                const bool editing = was.editUntil && static_cast<int32_t>(tick - was.editUntil) < 0;
                const bool valueChanged = std::memcmp(was.editable, editable, sizeof editable) != 0 || was.on != on;
                if (PhysLampPick::EditKind(false, m2, kMoveMin, valueChanged, true, editing, true) < 0) continue; // (h differs: above)
            } else if (m2 > kMoveMin * kMoveMin)
                continue;
            pend[np++] = Pending{key.light, was.on, m2 > 1e-6f, was.room, pos[0], pos[2], std::memcmp(was.editable, editable, sizeof editable) != 0 || was.on != on};
        }
    }
    for (int i = 0; i < np; i++) { // (its lit bit is rewritten only by its own update: an edit of a lamp off is taken as a switch on)
        // (a lamp on a table: its mark solves the room, which reads the table's records again where it was dragged with it)
        if (physical && pend[i].moved && LampMarkFilter::FurnitureMovedWith(pend[i].x, pend[i].z) &&
            OutdoorDelta::StandsOnFurniture(TrackerOf(tl), StoryOfTl(tl), pend[i].room, pend[i].light)) {
            t_onFurniture = true;
            continue;
        }
        if (physical ? OutdoorDelta::TakesLampEditPhys(tl, pend[i].light, pend[i].moved ? "move" : pend[i].value ? "value" : "turn", false, true)
                     : OutdoorDelta::TakesLampEdit(tl, pend[i].light, pend[i].wasOn, !pend[i].wasOn, false, true)) {
            if (pend[i].moved) g_occPhysMove.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    }
    if (!physical || np) return false;
    std::vector<LevelLightShare::RegisteredLight> reg;
    const int story = StoryOfTl(tl);
    const uintptr_t tracker = TrackerOf(tl);
    if (!LevelLightShare::RegisteredLights(tracker, reg)) return false;
    for (const LevelLightShare::RegisteredLight& r : reg) {
        if (r.story != story || !NewLampAt(r.light, x, z)) continue;
        bool seen = false, known = false;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            seen = g_sig.count(Key{tl, r.light}) != 0;
        }
        const bool inSnapshot = !seen && OutdoorDelta::InLotLamps(tracker, r.light, known);
        if (!PhysLampPick::NewLampEvidence(seen, known, inSnapshot)) continue;
        if (OutdoorDelta::TakesLampEditPhys(tl, r.light, "new", false, true)) {
            g_occPhysNew.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}
// (physical indoor lamps) an object out of a story's light maps (0x006C7610, the object removal whose marks 0x006C75A1 makes):
// the lot's lamp snapshot is read again after the next room update, not up to 250 ms later, so the GPU stops drawing a deleted
// lamp, whose light may be freed. UNVERIFIED that the registry no longer holds it by then (else the 250 ms read takes it)
bool g_removeOn = false;
void __fastcall RemovalHook(uint8_t* level, void* edx, uint32_t idLo, uint32_t idHi) {
    using Fn = void(__fastcall*)(uint8_t*, void*, uint32_t, uint32_t);
    reinterpret_cast<Fn>(EntryChain::Next(EntryChain::Site::LightObjectRemove, EntryChain::Layer::LampMarkFilter))(level, edx, idLo, idHi);
    OutdoorDelta::NoteLightObjectRemoved();
}
// An occluder's point is in its lot's space (the moving occluder at (20.00 24.10) under a lamp at (849.07 1233.74) in the world,
// a drag), the lamps' positions in the world's: taken to the world (the lot's rows, mgr+0xE0, a lot turning about
// y only) before the own-object tests compare them. Until then they never matched: each occluder mark of a dragged lamp's object
// solved its room (121 in that recording) and the solves' maps showed between the GPU's
uintptr_t ManagerOf(uintptr_t tl) { // POD (SEH)
    __try {
        return tl ? *reinterpret_cast<const uintptr_t*>(tl) : 0; // (tl+0: its story's manager)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool OccToWorld(uintptr_t tl, float& x, float& z) {
    float xf[16];
    if (!RtOutdoorLamps::LotXform(ManagerOf(tl), xf)) return false;
    const float lx = x - xf[12], lz = z - xf[14]; // (the rows' inverse: their transpose; y's terms are 0 for a lot turning about y)
    x = lx * xf[0] + lz * xf[2], z = lx * xf[8] + lz * xf[10];
    return std::isfinite(x) && std::isfinite(z);
}
// true = mark the room (the game's call)
thread_local float t_occPt[3] = {}; // (OccDecide's journal) the occluder's point and its move since its last mark
thread_local uintptr_t t_occObj[3] = {}; // (OccDecide's journal) its object's id (low, high) and first shape
bool OccDecideImpl(uintptr_t tl, int room, uintptr_t entry) {
    t_onFurniture = false;
    const bool capture = OutdoorDelta::RoomLampCapture();
    float x = 0.0f, z = 0.0f;
    const bool read = capture && OccluderPoint(entry, x, z) && OccToWorld(tl, x, z);
    uint64_t id = 0;
    uintptr_t shape = 0;
    OccluderObject(entry, id, shape);
    ObjectLegs::NoteShape(id, shape); // (each entry's update comes here, its first one too: 0x006C78E0 has no other path)
    if (capture) {
        float was[2] = {};
        bool had = false;
        t_occPt[0] = x, t_occPt[1] = z, t_occPt[2] = 0.0f;
        t_occObj[0] = static_cast<uintptr_t>(id), t_occObj[1] = static_cast<uintptr_t>(id >> 32), t_occObj[2] = shape;
        if (read) {
            std::lock_guard<std::mutex> lk(g_mx);
            if (g_occPoint.size() > 65536) g_occPoint.clear();
            const auto [it, fresh] = g_occPoint.try_emplace(entry, OccPoint{x, z, id});
            // (an entry made again at a freed one's address holds another object id: no move for the carry: 148 entries
            // made again at once read as moves of 1 to 229 m. `had` stays the address's, as before: its far jump keeps its mark)
            had = !fresh;
            was[0] = it->second.x, was[1] = it->second.z;
            const bool sameObject = had && it->second.id == id;
            it->second = {x, z, id};
            if (sameObject) t_occPt[2] = std::sqrt((x - was[0]) * (x - was[0]) + (z - was[1]) * (z - was[1]));
            if (t_occPt[2] > 0.01f) g_occMoves[g_occMoveAt++ % std::size(g_occMoves)] = {entry, GetTickCount(), x, z, shape};
        }
        if (read && OwnObjectEditTaken(tl, x, z, had, was)) {
            const long n = g_occDropped.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 3 || (n & (n - 1)) == 0)
                LOG_INFO(std::format("[LampMarkFilter] Occluder mark of room {} dropped: the object of a lamp whose edit the GPU room lamps take ({} so far)", room, n));
            return false;
        }
    }
    const DWORD last = g_handledAt.load(std::memory_order_relaxed);
    if (!last) return true; // (no GPU-handled edit yet: always while Classic)
    g_occMarks.fetch_add(1, std::memory_order_relaxed);
    const DWORD now = GetTickCount();
    if (now - last > kOwnObjectMs || !g_on.load(std::memory_order_relaxed)) return true;
    if (t_onFurniture || !(capture ? read : OccluderPoint(entry, x, z) && OccToWorld(tl, x, z))) return true;
    bool own = false;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (const HandledEdit& h : g_handled)
            if (h.tl == tl && h.at && now - h.at <= kOwnObjectMs) {
                const float dx = h.pos[0] - x, dz = h.pos[2] - z;
                if (dx * dx + dz * dz <= kOwnObjectM * kOwnObjectM) own = true;
            }
    }
    if (!own) return true;
    const long n = g_occDropped.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3 || (n & (n - 1)) == 0)
        LOG_INFO(std::format("[LampMarkFilter] Occluder mark of room {} dropped: the object of a lamp the GPU draws, moved with it ({} so far)", room, n));
    return false;
}
bool __cdecl OccDecide(uintptr_t tl, int room, uintptr_t entry) {
    if (!g_handledAt.load(std::memory_order_relaxed) && !OutdoorDelta::RoomLampCapture()) return true; // (Classic: the game's mark, nothing else)
    t_occPt[0] = t_occPt[1] = t_occPt[2] = 0.0f;
    t_occObj[0] = t_occObj[1] = t_occObj[2] = 0;
    const bool mark = HookGuard::Run("LampMarkFilter occluder mark", true, [=] { return OccDecideImpl(tl, room, entry); });
    if (Recorder::Verbose() && OutdoorDelta::RoomLampPhysical()) LevelLightShare::JournalMark(tl, room, mark ? 'O' : 'o', entry, t_occPt, t_occObj);
    return mark;
}

// The lot of a story tree level (tl+4: its tracker, as level_light_share reads it); 0 when unreadable
uintptr_t TrackerOf(uintptr_t tl) {
    __try {
        return *reinterpret_cast<const uintptr_t*>(tl + 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// An edit taken without its room's solve: the game gathers a room-mode rig again only when that room's light update reaches
// it, so the furniture of the lamp's room (and of the room it left) would keep its old rig light until a solve
void NoteRigRoom(uintptr_t tl, int room) {
    if (const uintptr_t tracker = TrackerOf(tl)) ObjectLightBridge::RegatherRigsOfRoom(tracker, StoryOfTl(tl), room);
}

// Marks deferred by BeginDeferMarks on this thread (LevelLightShare's window activation recheck): kept back, then made as
// the game makes them (EndDeferMarks) only when the entry's update changed what the room's gather reads
thread_local int t_deferMarks = 0;
struct DeferredMark {
    uintptr_t tl;
    int room;
    uintptr_t entry; // the light entry whose update made it
};
thread_local std::vector<DeferredMark> t_deferred;
std::atomic<long> g_deferredDropped{0}, g_deferredReplayed{0};
// (physical) the mark of the room a lamp left, held by LeftDecide until the same update's mark of its new room (MarkDecide)
struct LeftMark {
    uintptr_t tl = 0, light = 0;
    int room = 0;
};
thread_local LeftMark t_left;
thread_local bool t_leftTaken = false; // MarkDecideImpl took that lamp's move into another room

// true = mark the room (the game's call), false = keep its solve
bool MarkDecideImpl(uintptr_t tl, int room, uintptr_t entry, uintptr_t light) {
    if (t_deferMarks) {
        if (t_deferred.size() < 64) {
            t_deferred.push_back(DeferredMark{tl, room, entry});
            return false;
        }
        return true; // (too many to keep: the rest as the game makes them)
    }
    uint64_t h = 0;
    int type = 0;
    bool on = false;
    float pos[3] = {};
    float editable[5] = {};
    if (!entry || !light || !Signature(entry, light, room, h, type, on, pos, editable)) {
        g_unread.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    if (type == 7 || type == 8) { // window lights: the long path, they follow the sky
        g_windows.fetch_add(1, std::memory_order_relaxed);
        const DWORD now = GetTickCount() | 1, last = g_windowLast.exchange(now, std::memory_order_relaxed);
        if (!last || now - last > kWindowGapMs) g_windowBurst.store(now, std::memory_order_relaxed);
        return true;
    }
    // Real-time outdoor lamps (Lamp lighting: Instant only, rt_outdoor_lamps.h): an outdoor lamp the GPU draws on every story of
    // its lot from its current values. Its edit (moved in room 0, recoloured, dimmed, switched) marks no room: no room 0 of any
    // story is solved again, and no edit hold, quick pass or lot safety net starts. The rooms that take room 0's lamps are sent
    // after the room update (RtOutdoorLamps::AfterRoomUpdate). A move into another room is the game's own mark (the lamp leaves
    // room 0's list). A lamp switched on is the exception: while it was off its rooms gathered again without it (the other
    // stories' room 0s no longer list it), so its switch takes the usual path below, which sends those stories to gather it.
    bool rtSwitchOn = false;
    if (RtOutdoorLamps::Watching()) {
        std::lock_guard<std::mutex> lk(g_mx);
        const auto it = g_sig.find(Key{tl, light});
        rtSwitchOn = it != g_sig.end() && !it->second.on && on;
    }
    if (!rtSwitchOn && RtOutdoorLamps::Watching() && RtOutdoorLamps::HandlesLamp(tl, light, room)) {
        int kind = -1;
        bool known = false, playerEdit = false, rtSettle = false;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            const auto it = g_sig.find(Key{tl, light});
            if (it != g_sig.end()) {
                known = true;
                LampState& was = it->second;
                was.entry = entry;
                rtSettle = was.on != on || was.editable[3] != editable[3]; // (a switch or an intensity change)
                const float dx = pos[0] - was.pos[0], dy = pos[1] - was.pos[1], dz = pos[2] - was.pos[2];
                const bool moved = dx * dx + dy * dy + dz * dz > kMoveMin * kMoveMin;
                const bool valueChanged = std::memcmp(was.editable, editable, sizeof editable) != 0 || was.on != on;
                kind = was.room != room ? 2 : moved ? 1 : valueChanged ? 0 : -1;
                // (14/10 review) a player's edit: a move, or a colour, intensity or enable change (a switch by a Sim or a
                // timer, or an animated fade, is not one)
                playerEdit = moved || std::memcmp(was.editable, editable, sizeof editable) != 0;
                if (moved || kind == 2) std::memcpy(was.pos, pos, sizeof was.pos);
                std::memcpy(was.editable, editable, sizeof editable);
                was.on = on;
                was.room = room;
                was.sig = h;
                was.editUntil = 0;
            }
        }
        if (known) {
            if (kind == 2) return true; // into another room: the game's mark of that room
            if (kind >= 0) {
                if (kind == 1) g_editRefresh.store(true, std::memory_order_relaxed); // the per-pixel object lamps read the list again
                RtOutdoorLamps::NoteLampEdit(tl, light, kind, rtSettle);
                NoteHandledLight(light);
                if (playerEdit) LevelLightShare::NoteGpuEdit();
                if (kind == 1) NoteHandledEdit(tl, pos); // (only a move carries the lamp's object along)
                NoteRigRoom(tl, room);
            }
            g_kept.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
    }
    // GPU room lamps (developer, gpu_room_lamps.h): a value or a switch of a lamp that every room listing it draws on the GPU
    // (its kept solve drawn, room 0s by Real-time outdoor lamps; OutdoorDelta::TakesLampEdit) marks no room either. A move within
    // its room is taken when every room listing it is a kept room whose parts a copy of its tests can redo (the move worker,
    // OutdoorDelta); a move into another room and any other lamp take the game's path below
    if (OutdoorDelta::RoomLampCapture()) {
        bool known = false, wasOn = false, playerEdit = false, settle = false;
        int kind = -1;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            if (const auto it = g_sig.find(Key{tl, light}); it != g_sig.end()) {
                const LampState& was = it->second;
                const float dx = pos[0] - was.pos[0], dy = pos[1] - was.pos[1], dz = pos[2] - was.pos[2];
                const bool valueChanged = std::memcmp(was.editable, editable, sizeof editable) != 0 || was.on != on;
                // (physical: a drag step under kMoveMin is a move too while the drag goes on, the GPU draws the lamp where it is; an
                // animated lamp's wobble takes the game's path below)
                const bool editing = was.editUntil && static_cast<int32_t>(GetTickCount() - was.editUntil) < 0;
                kind = PhysLampPick::EditKind(was.room != room, dx * dx + dy * dy + dz * dz, kMoveMin, valueChanged, OutdoorDelta::RoomLampPhysical(), editing,
                                              was.sig != h);
                known = true, wasOn = was.on;
                playerEdit = std::memcmp(was.editable, editable, sizeof editable) != 0;
                settle = was.on != on || was.editable[3] != editable[3]; // (physical: a switch or an intensity change)
            }
        }
        // (physical indoor lamps, stage 4: every story draws the lot's lamps from their laws by reach, so any room's maps show it;
        // only a switch or an intensity change settles its rooms, OutdoorDelta::TakesLampEditPhys. A move into another room settles
        // the rooms listing it and its new room: their normalisation and ambient took it where it was. Into room 0 it stays the
        // game's: Real-time outdoor lamps draws room 0's lamps from room 0's light list, which only its gather fills)
        const bool physical = OutdoorDelta::RoomLampPhysical();
        // ("turn": turned in place, or its flags as a drag starts or it is put down)
        const char* physKind = kind == 2 ? "move to another room" : kind == 1 ? "move" : wasOn != on ? (on ? "switch on" : "switch off") : playerEdit ? "value" : "turn";
        if (known && kind == 2 && physical && room == 0) {
            const long n = g_intoRoom0.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 3 || (n & (n - 1)) == 0)
                LOG_INFO(std::format("[LampMarkFilter] physical move to another room: lamp {:08X} left to the room solves (into room 0: Real-time outdoor lamps draws it "
                                     "once room 0 gathers it; {} so far)",
                                     light, n));
        } else if (known && (kind == 0 || kind == 1 || (kind == 2 && physical)) &&
                   (physical ? OutdoorDelta::TakesLampEditPhys(tl, light, physKind, settle || kind == 2) : OutdoorDelta::TakesLampEdit(tl, light, wasOn, on, kind == 1))) {
            int leftRoom = -1;
            {
                std::lock_guard<std::mutex> lk(g_mx);
                if (const auto it = g_sig.find(Key{tl, light}); it != g_sig.end()) {
                    LampState& was = it->second;
                    if (was.room != room) leftRoom = was.room;
                    was.entry = entry;
                    if (kind >= 1) std::memcpy(was.pos, pos, sizeof was.pos);
                    std::memcpy(was.editable, editable, sizeof editable);
                    was.on = on;
                    was.room = room;
                    was.sig = h;
                    was.editUntil = physical && kind >= 1 ? (GetTickCount() + kEditHoldMs) | 1 : 0; // (physical: a drag's next steps)
                }
            }
            if (kind == 2) t_leftTaken = true; // (MarkDecide drops the mark of the room it left)
            NoteHandledLight(light);
            if (playerEdit || kind >= 1) LevelLightShare::NoteGpuEdit();
            // (a value or a switch taken too: no solve follows it now, so the per-pixel object lamps read the list in its frame, not
            // at their 20-frame refresh)
            g_editRefresh.store(true, std::memory_order_relaxed);
            if (kind >= 1) NoteHandledEdit(tl, pos); // (as Real-time outdoor lamps' move above)
            NoteRigRoom(tl, room);
            if (leftRoom >= 0) NoteRigRoom(tl, leftRoom);
            g_kept.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
    }
    // (physical, stage 4) a lamp first seen: new, or moved in from another story of the lot. Every story draws it from its law once
    // the registry snapshot holds it, so its first mark is taken as an edit when every story is covered (only a new lamp no room
    // lists settles its room); its object's occluder mark was dropped too (OwnObjectEditTaken: a lamp object carries no 3D blocker).
    // Into room 0 (as a move above), or not covered: the game's path below
    if (OutdoorDelta::RoomLampCapture() && OutdoorDelta::RoomLampPhysical() && room > 0 && ((type >= 3 && type <= 6) || type == 11)) {
        bool fresh = false, relocated = false, rebuilt = false;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            if (g_sig.find(Key{tl, light}) == g_sig.end()) {
                fresh = true;
                const auto s = g_lampStory.find(light);
                const uintptr_t tracker = TrackerOf(tl);
                if (s != g_lampStory.end() && s->second.first != tl && tracker && TrackerOf(s->second.first) == tracker) {
                    relocated = s->second.second != StoryOfTl(tl);
                    rebuilt = !relocated;
                    if (rebuilt) g_rebuiltNotMoved.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
        // (a rebuilt tree level keeps the move kind: no rig regather per lamp on lot entry; only a real move is a GPU edit below)
        const char* firstKind = (relocated || rebuilt) ? "move to another story" : "new";
        if (fresh && OutdoorDelta::TakesLampEditPhys(tl, light, firstKind, on, true) && OutdoorDelta::TakesLampEditPhys(tl, light, firstKind, on)) {
            {
                std::lock_guard<std::mutex> lk(g_mx);
                if (g_sig.size() > 65536) g_sig.clear();
                LampState st{h, on, {pos[0], pos[1], pos[2]}, room, 0, 0};
                std::memcpy(st.editable, editable, sizeof editable);
                st.entry = entry;
                g_sig.insert_or_assign(Key{tl, light}, st);
                if (g_lampStory.size() > 65536) g_lampStory.clear();
                g_lampStory[light] = {tl, StoryOfTl(tl)};
            }
            g_first.fetch_add(1, std::memory_order_relaxed);
            g_physFirst.fetch_add(1, std::memory_order_relaxed);
            NoteRigRoom(tl, room);
            g_editRefresh.store(true, std::memory_order_relaxed);
            // (a new light entry starts in room 0, entry+0x1C = 0 in its constructor at 0x006C8061: its first update also marks room
            // 0 as the room it left, which MarkDecide drops with this mark)
            t_leftTaken = true;
            NoteHandledLight(light);
            if (relocated) LevelLightShare::NoteGpuEdit();
            return false;
        }
    }
    if (rtSwitchOn) RtOutdoorLamps::NoteSwitchOn(tl, light);
    // Lamp edits first (05/10, LevelLightShare): an edit (moved, recoloured, dimmed, switched) marks its room as urgent;
    // `user` = a value a player or a Sim sets (colour, intensity, on / off), sent to the other stories at once; `pure` = the
    // same room, on or off as before (a move or a value change): a solve in progress keeps going, the mark is held;
    // `stayed` = the same room (switched too): the lamp is registered there, its rooms gather at once
    // A lamp of a lot that is not being played (a neighbour's street lamps switching at dawn, 100 in 3 frames) is no player's
    // edit: its marks go through at the game's pace, as at dusk. Taken as edits they started a lamp drag, the edit hold and
    // the quick pass for the whole world (frames of 150 ms at dawn). The lot's safety net (LotDue) stays
    const bool played = LevelLightShare::PlayedLotOfTl(tl) || TrackerOf(tl) == RtOutdoorLamps::ActiveTracker();
    bool same = false, edit = false, user = false, pure = false, stayed = false;
    bool autoSelf = false, switchedOn = false; // a light switching itself on (no edit); switched on in place (dusk below)
    const char* editWhy = nullptr; // (the log line below: what made this mark an edit)
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_sig.size() > 65536) g_sig.clear();
        const LampState now{h, on, {pos[0], pos[1], pos[2]}, room, 0, 0};
        const auto [it, fresh] = g_sig.try_emplace(Key{tl, light}, now);
        const bool lamp = (type >= 3 && type <= 6) || type == 11;
        if (fresh) {
            std::memcpy(it->second.editable, editable, sizeof editable);
            it->second.entry = entry;
            if (lamp) g_editRefresh.store(true, std::memory_order_relaxed);
            g_first.fetch_add(1, std::memory_order_relaxed);
            if (lamp) { // moved in from another story of the same lot: every room of the lot again, none kept
                if (g_lampStory.size() > 65536) g_lampStory.clear();
                auto& story = g_lampStory[light];
                const uintptr_t tracker = TrackerOf(tl);
                const int storyNo = StoryOfTl(tl);
                const bool rebuilt = story.first && story.first != tl && tracker && TrackerOf(story.first) == tracker;
                if (rebuilt && story.second == storyNo) g_rebuiltNotMoved.fetch_add(1, std::memory_order_relaxed);
                if (rebuilt && story.second != storyNo) {
                    if (g_lotDue.size() > 1024) g_lotDue.clear();
                    LotDue& pending = g_lotDue[tracker];
                    const DWORD tick = GetTickCount();
                    pending.allRooms = true;
                    // 12/10: marked as a relocation, so its safety net keeps the full resend (changedAt 0, the F8 bug
                    // below) while other whole-lot refreshes now keep their fresh solves
                    pending.relocated = true;
                    pending.switchOnly = false;
                    pending.changed = tick;
                    pending.due = (tick + RoomAmbientPolicy::LampRefreshDelay(false)) | 1;
                    g_lampEvents.fetch_add(1, std::memory_order_relaxed);
                    NoteEditNow(tick); // a player's edit too: the edit hold covers the stories it leaves and enters
                }
                story = {tl, storyNo};
            }
            return true;
        }
        LampState& was = it->second;
        was.entry = entry;
        const DWORD tick = GetTickCount();
        // (a step of a drag the GPU takes, refused or not, is no game move: it would re-arm the Classic hold until the release. No step is refused
        // for a room that only waits for its solve: TakesLampEditPhys)
        const auto gameMove = [light] { return !(OutdoorDelta::RoomLampCapture() && OutdoorDelta::RoomLampPhysical() && LampMarkFilter::HandledLately(light, 1500)); };
        if (std::memcmp(was.editable, editable, sizeof editable) != 0) {
            std::memcpy(was.editable, editable, sizeof editable);
            g_editRefresh.store(true, std::memory_order_relaxed);
            user = edit = true;
            editWhy = "a value changed";
            if (was.on == on) Recorder::NoteLampEdit(tl, on, true); // a value changed (a switch is noted below)
        }
        same = was.sig == h;
        const float dx = pos[0] - was.pos[0], dy = pos[1] - was.pos[1], dz = pos[2] - was.pos[2];
        const bool moved = dx * dx + dy * dy + dz * dz > kMoveMin * kMoveMin; // NaN: not a move
        if (moved && played) DragLite::NoteLampStep("lamp entry: moved", DragLite::StepKind::Move, gameMove()); // (a lamp drag, drag_lite.h)
        stayed = was.room == room;
        pure = was.on == on && stayed;
        if (was.on != on || moved || was.room != room) { // the player sees this: its lot lights again (OnPresent)
            if (tick - was.eventsFrom > kSelfWindow) {
                was.eventsFrom = tick;
                was.events = 0;
            }
            // a light that switches itself on and off (a flickering TV or effect light): not the player (a drag only moves: never left out)
            // ... unless several different lights switch together: the player's "all the lights", however often (NoteSwitch)
            const bool burst = played && was.on != on && NoteSwitch(light, tick);
            const bool selfSwitching = was.on != on && ++was.events > kSelfMax && !burst;
            switchedOn = on && !was.on && !moved && was.room == room;
            if (selfSwitching && switchedOn && tick - was.lastAuto > 5000) {
                autoSelf = true;
                was.lastAuto = std::max<DWORD>(tick, 1);
            }
            if (played && was.on != on && !selfSwitching && !moved && was.room == room) NoteUserSwitch(tick); // the room queue's quick pass
            if (!selfSwitching) g_lampEvents.fetch_add(1, std::memory_order_relaxed);
            if (!selfSwitching) Recorder::NoteLampEdit(tl, on, was.on == on); // the recording's light update summary
            edit = edit || !selfSwitching;
            if (!selfSwitching && !editWhy) editWhy = was.on != on ? (on ? "switched on" : "switched off") : moved ? "moved" : "into another room";
            user = user || (was.on != on && !selfSwitching);
            // the per-pixel lamps (objects, fences, roofs, water) and the ground bake read the lamp list again soon, not at
            // the next 20-frame enumeration: a dragged lamp's light follows it
            if (moved && ((type >= 3 && type <= 6) || type == 11)) g_editRefresh.store(true, std::memory_order_relaxed);
            if (const uintptr_t tracker = selfSwitching ? 0 : TrackerOf(tl)) {
                if (g_lotDue.size() > 1024) g_lotDue.clear();
                LotDue& pending = g_lotDue[tracker];
                const bool switchOnly = was.on != on && !moved && was.room == room;
                if (!pending.due) { // a new refresh: nothing collected yet
                    pending.allRooms = false;
                    pending.relocated = false;
                    pending.lampCount = 0;
                    pending.switchCount = 0;
                }
                if (switchOnly || !pure) { // switched, moved and switched, or into another room (07/10: those rooms, not the whole lot)
                    LevelLightShare::LampSwitch* end = pending.switched + pending.switchCount;
                    LevelLightShare::LampSwitch* sw = std::find_if(pending.switched, end, [light](const LevelLightShare::LampSwitch& w) { return w.light == light; });
                    if (sw != end) *sw = LevelLightShare::LampSwitch{light, tl, room}; // a drag: where it is now
                    else if (pending.switchCount < kLotLamps) pending.switched[pending.switchCount++] = LevelLightShare::LampSwitch{light, tl, room};
                    else pending.allRooms = true;
                    // (into another room only: a switch in place is no relocation; marked as one, a pool light's switch sent
                    // every room it reaches again, the fresh solves that had its new state too)
                    if (!stayed) pending.relocated = true;
                } else if (!pending.allRooms && std::find(pending.lamps, pending.lamps + pending.lampCount, light) == pending.lamps + pending.lampCount) {
                    if (pending.lampCount < kLotLamps) pending.lamps[pending.lampCount++] = light;
                    else pending.allRooms = true;
                }
                pending.switchOnly = pending.due ? pending.switchOnly && switchOnly : switchOnly;
                pending.changed = tick;
                pending.due = (tick + RoomAmbientPolicy::LampRefreshDelay(pending.switchOnly)) | 1;
            }
            was.on = on;
            std::memcpy(was.pos, pos, sizeof was.pos); // a slow drag: each 10 cm step counts, the refresh waits for the last
            was.room = room;
        }
        // the steps of a drag between its 10 cm events are the same edit (an animated lamp never moves 10 cm: never one)
        if (!played) edit = false;
        if (edit) was.editUntil = (tick + kEditHoldMs) | 1;
        else if (played && !same && was.editUntil && static_cast<int32_t>(tick - was.editUntil) < 0) {
            edit = true;
            editWhy = "a step of the same edit";
            DragLite::NoteLampStep("lamp entry: a step of the same edit", DragLite::StepKind::Move, gameMove());
        }
        // (diagnostics) a lamp whose game marks keep passing with no edit: which signature dword changes between them
        if (!same && (!kPublicBuild || Recorder::Active())) {
            uint32_t raw[34] = {};
            if (ReadSigDwords(light, type, raw)) {
                if (!edit) {
                    if (tick - was.quietFrom > 10000) {
                        was.quietFrom = tick;
                        was.quietMarks = 0;
                    }
                    static std::atomic<int> s_quietLines{0};
                    if (++was.quietMarks > 5 && !was.quietLogged && was.rawSet && s_quietLines.fetch_add(1) < 16) {
                        was.quietLogged = true;
                        std::string diff;
                        for (int k = 0; k < SigDwordCount(type); k++) {
                            if (raw[k] == was.raw[k]) continue;
                            float a, b;
                            std::memcpy(&a, &was.raw[k], sizeof a);
                            std::memcpy(&b, &raw[k], sizeof b);
                            diff += std::format(" +0x{:X} {:g}->{:g} ({:08X}->{:08X})", SigDwordOffset(k), a, b, was.raw[k], raw[k]);
                        }
                        LOG_INFO(std::format("[LampMarkFilter] Light {:08X} (type {}) marks story {} room {} of tracker {:08X} {} times in 10 s with no edit: changed{}",
                                             light, type, StoryOfTl(tl), room, TrackerOf(tl), was.quietMarks, diff.empty() ? " room, lit bit or object flags only" : diff));
                    }
                }
                std::memcpy(was.raw, raw, sizeof raw);
                was.rawSet = true;
            }
        }
        was.sig = h;
    }
    // dusk and dawn switch every lamp of every lot: those switches go through the game's own pace (an edit's rooms are solved
    // all at once, which here would be every lit room of the lot in one pause)
    bool autoDusk = false;
    if (const float night = g_nightLevel.load(std::memory_order_relaxed); edit && !pure && stayed && night > 0.02f && night < 0.98f) {
        edit = false;
        autoDusk = switchedOn;
    }
    // (development builds, auto_light_priority) those automatic switch-ons put the lamp's own room first in the room queue
    // (no edit, no hold, no extra budget: LevelLightShare::NoteQuietMark); counted either way
    if (autoSelf) g_autoSelfOn.fetch_add(1, std::memory_order_relaxed);
    if (autoDusk) g_autoDuskOn.fetch_add(1, std::memory_order_relaxed);
    if ((autoSelf || autoDusk) && DevSwitches::AutoLightPriority())
        HookGuard::Run("LampMarkFilter quiet mark", [&] { LevelLightShare::NoteQuietMark(tl, room, autoDusk); });
    if (autoSelf || autoDusk) {
        static std::atomic<DWORD> s_logged{0};
        const DWORD tick = GetTickCount();
        DWORD last = s_logged.load(std::memory_order_relaxed);
        if (tick - last > 60000 && s_logged.compare_exchange_strong(last, tick))
            LOG_INFO(std::format("[LampMarkFilter] Automatic switch-ons (not lamp edits): {} by lights toggling often, {} at dusk or dawn; {} rooms put first (auto_light_priority)",
                                 g_autoSelfOn.load(), g_autoDuskOn.load(), LevelLightShare::QuietMarks()));
    }
    if (same) {
        // off: every mark goes through (the values are still followed), but not a lamp the physical mode's GPU took lately (its drag),
        // whose solve finishes mid-drag over the GPU's maps (36 such marks in one drag of the dragged lamp's rooms)
        if (PhysLampPick::MarkUnchanged(g_on.load(std::memory_order_relaxed),
                                        OutdoorDelta::RoomLampCapture() && OutdoorDelta::RoomLampPhysical() && LampMarkFilter::HandledLately(light, 1500))) {
            g_off.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        g_kept.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    // what started each lamp edit (a lot entering the view started 12-16 s edit windows with no player input, 2026-11-10):
    // the first 8 a second
    if (edit && (!kPublicBuild || Recorder::Active())) {
        static std::atomic<DWORD> s_sec{0};
        static std::atomic<int> s_n{0};
        const DWORD sec = GetTickCount() / 1000;
        if (s_sec.exchange(sec) != sec) s_n.store(0);
        if (s_n.fetch_add(1) < 8)
            LOG_INFO(std::format("[LampMarkFilter] Lamp edit from the lamp entry: light {:08X} story {} room {} of tracker {:08X}: {}", light, StoryOfTl(tl), room,
                                 TrackerOf(tl), editWhy ? editWhy : "?"));
    }
    // 12/10: every edit that reaches its rooms (switch, value, move, drag step) starts or extends the edit hold, before the
    // rooms are marked (MarkUrgent stamps them with this serial)
    if (edit) NoteEditNow(GetTickCount());
    if (!g_on.load(std::memory_order_relaxed)) {
        g_off.fetch_add(1, std::memory_order_relaxed);
        if (edit) {
            LevelLightShare::NoteLampEditing(pure, TrackerOf(tl));
            LevelLightShare::NoteLampMark(tl, room, user, stayed);
        }
        return true;
    }
    g_changed.fetch_add(1, std::memory_order_relaxed);
    if (edit) LevelLightShare::NoteLampEditing(pure, TrackerOf(tl)); // a drag (moved, value) or a switch: how the edit's rooms are solved
    if (edit && pure && LevelLightShare::HoldLampMark(tl, room, user)) {
        g_held.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (edit) LevelLightShare::NoteLampMark(tl, room, user, stayed);
    return true;
}

// 07/10, players' Runtime Error: MarkDecideImpl allocates (its maps) inside the game's lamp code. A C++ exception is caught, the
// room is marked as the game would mark it (true), and the filter stays off from then on (HookGuard).
bool __cdecl MarkDecide(uintptr_t tl, int room, uintptr_t entry, uintptr_t light) {
    t_leftTaken = false;
    const bool mark = HookGuard::Run("LampMarkFilter room mark", true, [=] { return MarkDecideImpl(tl, room, entry, light); });
    if (mark && Recorder::Verbose() && OutdoorDelta::RoomLampPhysical()) LevelLightShare::JournalMark(tl, room, 'M', light);
    if (t_left.light) { // (physical) the room the lamp left: dropped when its move was taken, else the game's mark now
        const LeftMark left = t_left;
        t_left = LeftMark{};
        if (t_leftTaken && left.light == light && left.tl == tl) g_leftDropped.fetch_add(1, std::memory_order_relaxed);
        else {
            reinterpret_cast<void(__thiscall*)(void*, int)>(g_markTarget)(reinterpret_cast<void*>(left.tl), left.room);
            g_leftMade.fetch_add(1, std::memory_order_relaxed);
            if (Recorder::Verbose()) LevelLightShare::JournalMark(left.tl, left.room, 'L', light);
        }
    }
    t_leftTaken = false;
    return mark;
}
// At 0x006C7CCA (physical indoor lamps): the room the lamp left is held for MarkDecide, which runs next in the same update
// (0x006C7CD6). true = the game's mark now (not the physical model, or marks deferred on this thread)
bool __cdecl LeftDecide(uintptr_t tl, int room, uintptr_t, uintptr_t light) {
    if (t_deferMarks || !light || !OutdoorDelta::RoomLampCapture() || !OutdoorDelta::RoomLampPhysical()) return true;
    t_left = LeftMark{tl, light, room};
    return false;
}

// At the call: ecx = the tree level, [esp+4] = the room, esi = the entry, edi = the light (the game's registers, kept
// across the calls since "mov ecx, edi; call FUN_006bdca0")
__declspec(naked) void MarkThunk() {
    __asm {
        push ecx
        push edi
        push esi
        push dword ptr [esp + 16]
        push ecx
        call MarkDecide
        add esp, 16
        pop ecx
        test al, al
        jz keep
        jmp dword ptr [g_markTarget]
    keep:
        ret 4
    }
}

// At 0x006C7CCA: the same registers as MarkThunk's ([esp+4] = the room the lamp left)
__declspec(naked) void LeftThunk() {
    __asm {
        push ecx
        push edi
        push esi
        push dword ptr [esp + 16]
        push ecx
        call LeftDecide
        add esp, 16
        pop ecx
        test al, al
        jz keep
        jmp dword ptr [g_markTarget]
    keep:
        ret 4
    }
}

// At 0x006C7939 (Lamp lighting: Instant; Classic lets every mark through): ecx = the tree level, [esp+4] = the room, esi =
// the occluder entry
__declspec(naked) void OccThunk() {
    __asm {
        push ecx
        push esi
        push dword ptr [esp + 12]
        push ecx
        call OccDecide
        add esp, 12
        pop ecx
        test al, al
        jz keep
        jmp dword ptr [g_markTarget]
    keep:
        ret 4
    }
}

// The light manager's messages that flag light entries: counted, then the game's call
__declspec(naked) void FlagThunk0() { __asm { lock inc dword ptr [g_flagCount + 0] } __asm { jmp dword ptr [g_flagTarget] } }
__declspec(naked) void FlagThunk1() { __asm { lock inc dword ptr [g_flagCount + 4] } __asm { jmp dword ptr [g_flagTarget] } }
__declspec(naked) void FlagThunk2() { __asm { lock inc dword ptr [g_flagCount + 8] } __asm { jmp dword ptr [g_flagTarget] } }
__declspec(naked) void FlagThunk3() { __asm { lock inc dword ptr [g_flagCount + 12] } __asm { jmp dword ptr [g_flagTarget] } }
__declspec(naked) void FlagThunk4() { __asm { lock inc dword ptr [g_flagCount + 16] } __asm { jmp dword ptr [g_flagTarget] } }
void (*const kFlagThunks[5])() = {&FlagThunk0, &FlagThunk1, &FlagThunk2, &FlagThunk3, &FlagThunk4};

bool CallsTarget(uintptr_t site, uintptr_t target) {
    return *reinterpret_cast<const BYTE*>(site) == 0xE8 && site + 5 + *reinterpret_cast<const int32_t*>(site + 1) == target;
}
bool Redirect(uintptr_t site, uintptr_t target, const void* to) {
    const DWORD orig = static_cast<DWORD>(target - (site + 5));
    return MemPatch::WriteDWORD(site + 1, static_cast<DWORD>(reinterpret_cast<uintptr_t>(to) - (site + 5)), &g_patches, &orig);
}

} // namespace

namespace LampMarkFilter {

bool Install(std::string& why) {
    if (g_installed) return true;
    {
        using GameAddr::Id;
        std::string missing;
        if (!GameAddr::Have({Id::LampLitCall, Id::LampMarkCall, Id::LampMark}, &missing)) {
            why = "Rooms keep their light: " + GameAddr::NotAvailable(missing);
            return false;
        }
        kLitCall = GameAddr::Get(Id::LampLitCall);
        kMarkCall = GameAddr::Get(Id::LampMarkCall);
        kMark = GameAddr::Get(Id::LampMark);
        g_markTarget = kMark;
    }
    // 0x6C7CB6: 8B CF E8 (mov ecx, edi; call FUN_006bdca0); 0x6C7CCF: 8B 4E 1C 51 8B 4E 14 (mov ecx,[esi+1C]; push ecx; mov ecx,[esi+14])
    const BYTE lit[] = {0x8B, 0xCF, 0xE8}, arg[] = {0x8B, 0x4E, 0x1C, 0x51, 0x8B, 0x4E, 0x14};
    const bool ok = std::memcmp(reinterpret_cast<const void*>(kLitCall), lit, sizeof lit) == 0 &&
                    std::memcmp(reinterpret_cast<const void*>(kMarkCall - sizeof arg), arg, sizeof arg) == 0 && CallsTarget(kMarkCall, kMark);
    if (!ok) {
        why = "Rooms keep their light: the game code differs";
        return false;
    }
    if (!Redirect(kMarkCall, kMark, reinterpret_cast<const void*>(&MarkThunk))) {
        MemPatch::RestoreAll(g_patches);
        g_patches.clear();
        why = "Rooms keep their light: could not patch the game";
        return false;
    }
    // the occluder mark (GameAddr OccMarkCall; checked byte by byte): with Lamp lighting: Instant, a GPU-drawn lamp's own object
    // marks no room while it is dragged; with Classic every occluder mark goes through as the game makes it (OccDecide)
    g_occInstalled = false;
    kOccMarkCall = GameAddr::Get(GameAddr::Id::OccMarkCall);
    if (kOccMarkCall) {
        const BYTE occArg[] = {0x8B, 0x4E, 0x14, 0x50, 0x89, 0x46, 0x1C};
        if (std::memcmp(reinterpret_cast<const void*>(kOccMarkCall - sizeof occArg), occArg, sizeof occArg) == 0 && CallsTarget(kOccMarkCall, kMark))
            g_occInstalled = Redirect(kOccMarkCall, kMark, reinterpret_cast<const void*>(&OccThunk));
        if (!g_occInstalled) LOG_WARNING(std::format("[LampMarkFilter] The occluder mark ({:#010x}) differs: a GPU-drawn lamp's own object still marks its room when it moves", kOccMarkCall));
    } else {
        LOG_WARNING("[LampMarkFilter] The occluder mark: " + GameAddr::NotAvailable("OccMarkCall") + "; a GPU-drawn lamp's own object still marks its room when it moves");
    }
    // (physical indoor lamps) the mark of the room a lamp left (GameAddr LampLeftMarkCall; checked byte by byte, and 12 bytes
    // before the lamp's mark, which MarkThunk takes): without it a move into another room marks the room it left
    g_leftInstalled = false;
    kLeftMarkCall = GameAddr::Get(GameAddr::Id::LampLeftMarkCall);
    if (kLeftMarkCall) {
        const BYTE leftArg[] = {0x3B, 0x46, 0x1C, 0x74, 0x09, 0x8B, 0x4E, 0x14, 0x50};
        if (kMarkCall - kLeftMarkCall == 12 && std::memcmp(reinterpret_cast<const void*>(kLeftMarkCall - sizeof leftArg), leftArg, sizeof leftArg) == 0 &&
            CallsTarget(kLeftMarkCall, kMark))
            g_leftInstalled = Redirect(kLeftMarkCall, kMark, reinterpret_cast<const void*>(&LeftThunk));
        if (!g_leftInstalled) LOG_WARNING(std::format("[LampMarkFilter] The mark of the room a lamp left ({:#010x}) differs: a lamp moved into another room marks it", kLeftMarkCall));
    } else {
        LOG_WARNING("[LampMarkFilter] The mark of the room a lamp left: " + GameAddr::NotAvailable("LampLeftMarkCall") + "; a lamp moved into another room marks it");
    }
    g_flagsCounted = false;
    if (!kPublicBuild) { // which messages flag the entries (the floor switch's trigger): all five or none
        using GameAddr::Id;
        bool all = GameAddr::Have({Id::EntryFlag, Id::EntryFlagCall0, Id::EntryFlagCall1, Id::EntryFlagCall2, Id::EntryFlagCall3, Id::EntryFlagCall4});
        kEntryFlag = GameAddr::Get(Id::EntryFlag);
        g_flagTarget = kEntryFlag;
        for (int i = 0; i < 5; i++) kFlagSites[i] = GameAddr::Get(static_cast<Id>(static_cast<int>(Id::EntryFlagCall0) + i));
        for (uintptr_t s : kFlagSites) all = all && CallsTarget(s, kEntryFlag);
        std::vector<MemPatch::PatchLocation> before = g_patches;
        for (int i = 0; i < 5 && all; i++) all = Redirect(kFlagSites[i], kEntryFlag, reinterpret_cast<const void*>(kFlagThunks[i]));
        if (!all) {
            std::vector<MemPatch::PatchLocation> added(g_patches.begin() + static_cast<std::ptrdiff_t>(before.size()), g_patches.end());
            MemPatch::RestoreAll(added);
            g_patches = before;
            LOG_WARNING("[LampMarkFilter] The light-entry message counters could not be installed (the game code differs)");
        }
        g_flagsCounted = all;
    }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    if (GameAddr::Have({GameAddr::Id::LightObjectRemove})) {
        std::string err;
        g_removeOn = EntryChain::Install(EntryChain::Site::LightObjectRemove, EntryChain::Layer::LampMarkFilter, reinterpret_cast<void*>(&RemovalHook), &err);
        if (!g_removeOn) LOG_WARNING("[LampMarkFilter] The object removal is not followed (a deleted lamp leaves the GPU's lamps within 250 ms): " + err);
    }
    ObjectLegs::Install();
    g_installed = true;
    LOG_INFO(std::format("[LampMarkFilter] Installed: a lamp marks its rooms changed only when it changed{}", g_flagsCounted ? " (message counters on)" : ""));
    return true;
}

void Uninstall() {
    if (!g_installed) return;
    if (g_removeOn) EntryChain::Remove(EntryChain::Site::LightObjectRemove, EntryChain::Layer::LampMarkFilter), g_removeOn = false;
    ObjectLegs::Uninstall();
    MemPatch::RestoreAll(g_patches);
    g_patches.clear();
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    g_installed = false;
    std::lock_guard<std::mutex> lk(g_mx);
    g_sig.clear(); // lamps freed while it was out would leave stale keys
    g_occPoint.clear();
    g_lampStory.clear();
    g_lotDue.clear();
    g_editRefresh.store(false, std::memory_order_relaxed);
}

bool IsInstalled() { return g_installed; }

void OnPresent(float nightLevel) {
    g_nightLevel.store(nightLevel, std::memory_order_relaxed);
    if (!g_installed) return;
    if (g_editRefresh.exchange(false, std::memory_order_relaxed)) LotLightBridge::RequestLampEditRefresh();
    const DWORD now = GetTickCount();
    struct Run {
        uintptr_t tracker;
        DWORD changed;
        bool switchOnly, allRooms, relocated;
        int lampCount;
        uintptr_t lamps[kLotLamps];
        int switchCount;
        LevelLightShare::LampSwitch switched[kLotLamps];
    };
    std::vector<Run> run;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        for (auto& [tracker, d] : g_lotDue) {
            if (!d.due || static_cast<int32_t>(now - d.due) < 0) continue;
            // refreshed a moment ago: once more when the gap is over (12/10: 500 ms for a relocation or many lamps, 2 s for switches)
            if (const DWORD gap = RoomAmbientPolicy::LampLotGap(d.relocated || d.allRooms); d.last && now - d.last < gap) {
                d.due = (d.last + gap) | 1;
                continue;
            }
            d.due = 0;
            if (nightLevel < 0.0f || (nightLevel > 0.02f && nightLevel < 0.98f)) { // no world, or dusk / dawn switching every lamp
                g_lotSkippedDusk.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            d.last = std::max<DWORD>(now, 1);
            Run r{tracker, d.changed, d.switchOnly, d.allRooms || (d.lampCount == 0 && d.switchCount == 0), d.relocated, d.lampCount, {}, d.switchCount, {}};
            std::copy(d.lamps, d.lamps + d.lampCount, r.lamps);
            std::copy(d.switched, d.switched + d.switchCount, r.switched);
            run.push_back(r);
        }
    }
    // the rooms gathered after the change keep their solve (the lamp edit sent them already) for a switch or a lamp that
    // only moved, and lamps that only moved send only the rooms holding them; a lamp moved into another room or story sends
    // every room again: a gather made while the game was still registering it missed it (F8)
    // (lamps switched where they are: only the rooms they can reach, LevelLightShare::RelightLampSwitch)
    bool playedRun = false;
    for (const Run& r : run) {
        playedRun = playedRun || LevelLightShare::PlayedTracker(r.tracker);
        const int sent = !r.allRooms && r.switchCount > 0
                             ? LevelLightShare::RelightLampSwitch(r.tracker, r.relocated ? "a lamp moved into another room" : r.lampCount ? "a lamp switched or moved" : "a lamp switched", r.relocated ? 0 : r.changed,
                                                                  r.switched, r.switchCount, r.lamps, r.lampCount)
                             // 12/10: only a relocation (a lamp into another room or story) resends every room (the F8
                             // bug above); the other whole-lot refreshes (more than kLotLamps lamps) keep the fresh solves
                             : LevelLightShare::RelightLot(r.tracker, r.switchOnly ? "a lamp switched" : r.relocated ? "a lamp moved into another room or story" : r.allRooms ? "a lamp switched or moved" : "a lamp moved",
                                                           r.relocated ? 0 : r.changed, r.allRooms ? nullptr : r.lamps, r.allRooms ? 0 : r.lampCount, true);
        if (sent >= 0) g_lotRefreshes.fetch_add(1, std::memory_order_relaxed);
    }
    // (another lot's rigs: once its rooms are solved, LevelLightShare's g_rigWait; this world-wide regather at once was for the
    // player's edits, and a neighbour's lamps at dawn regathered every rig of the world)
    if (playedRun) {
        ObjectLightBridge::RequestRigRefresh();
        // RelightLot watches completion and retains its own bounded fallback.
    }
}
long SwitchEventId() { return g_switchEvents.load(std::memory_order_relaxed); }
unsigned long SwitchEventStart() { return g_switchStart.load(std::memory_order_relaxed); }
unsigned long SwitchLastTick() { return g_switchLast.load(std::memory_order_relaxed); }
bool LotRefreshDueSoon(unsigned long withinMs) {
    if (!g_installed) return false;
    const DWORD now = GetTickCount();
    std::lock_guard<std::mutex> lk(g_mx);
    return std::any_of(g_lotDue.begin(), g_lotDue.end(), [&](const auto& kv) {
        return kv.second.due && static_cast<int32_t>(kv.second.due - now) < static_cast<int32_t>(withinMs);
    });
}
unsigned long EditLastTick() { return g_editLast.load(std::memory_order_acquire); }
unsigned long WindowBurstStart() { return g_windowBurst.load(std::memory_order_relaxed); }
unsigned long EditSerial() { return g_editSerial.load(std::memory_order_relaxed); }
void NoteEdit() { NoteEditNow(GetTickCount()); }
bool SwitchActive() {
    const DWORD last = g_switchLast.load(std::memory_order_relaxed);
    return g_installed && last && GetTickCount() - last <= kMassHoldMs;
}
bool MassSwitchActive() {
    const DWORD last = g_massLast.load(std::memory_order_relaxed);
    return g_installed && last && GetTickCount() - last <= kMassHoldMs;
}
void SetEnabled(bool on) { g_on.store(on, std::memory_order_relaxed); }
bool Enabled() { return g_on.load(std::memory_order_relaxed); }
void BeginDeferMarks() {
    if (!t_deferMarks++) t_deferred.clear();
}
void EndDeferMarks(bool replay, uintptr_t entry) {
    if (!t_deferMarks || --t_deferMarks) return;
    for (const DeferredMark& m : t_deferred) {
        const bool make = replay || m.entry != entry; // (a mark of another entry the update touched goes through)
        if (make) reinterpret_cast<void(__thiscall*)(void*, int)>(g_markTarget)(reinterpret_cast<void*>(m.tl), m.room); // the game's mark
        (make ? g_deferredReplayed : g_deferredDropped).fetch_add(1, std::memory_order_relaxed);
    }
    t_deferred.clear();
}
long DeferredMarksDropped() { return g_deferredDropped.load(std::memory_order_relaxed); }
bool FurnitureMovedWith(float x, float z) {
    std::lock_guard<std::mutex> lk(g_mx);
    return PhysLampPick::FurnitureMovedWith(g_occMoves, static_cast<int>(std::size(g_occMoves)), x, z, GetTickCount(), kFurnitureMoveMs, kFurnitureNearM);
}
bool ShapeMovedWithin(uintptr_t shape, unsigned long ms) {
    std::lock_guard<std::mutex> lk(g_mx);
    return PhysLampPick::ShapeMoved(g_occMoves, static_cast<int>(std::size(g_occMoves)), shape, GetTickCount(), ms);
}
bool ShapeMoved(uintptr_t shape) {
    std::lock_guard<std::mutex> lk(g_mx);
    return PhysLampPick::ShapeMoved(g_occMoves, static_cast<int>(std::size(g_occMoves)), shape, GetTickCount(), kFurnitureMoveMs);
}
bool HandledLately(uintptr_t light, unsigned long withinMs) {
    if (!light) return false;
    const DWORD now = GetTickCount();
    for (const HandledLight& h : g_handledLights) {
        const DWORD at = h.at.load(std::memory_order_acquire);
        if (at && now - at < withinMs && h.light.load(std::memory_order_relaxed) == light) return true;
    }
    return false;
}

std::string Status() {
    if (!g_installed) return "not installed";
    std::string s = std::format("{} | lamp marks kept (the lamp as it was) {}, let through: first sight {}, changed {}, window lights {}, unreadable {}, "
                                "while off {}, held while their room was solved {}",
                                g_on.load() ? "on" : "off", g_kept.load(), g_first.load(), g_changed.load(), g_windows.load(), g_unread.load(), g_off.load(), g_held.load());
    s += std::format(" | lamps switched or moved {}, lots lit again {} (skipped at dusk or dawn {}), rebuilt lamps not taken as moves {}", g_lampEvents.load(), g_lotRefreshes.load(),
                     g_lotSkippedDusk.load(), g_rebuiltNotMoved.load());
    if (g_leftInstalled)
        s += std::format(" | physical: rooms a lamp left not marked {}, marked {}; moves into room 0 left to the solves {}; first sights taken {}", g_leftDropped.load(),
                         g_leftMade.load(), g_intoRoom0.load(), g_physFirst.load());
    if (g_occInstalled) s += std::format(" | occluder marks seen after a GPU edit {}, dropped as a GPU-drawn lamp's own object {} (physical: moves {}, new lamps {})", g_occMarks.load(), g_occDropped.load(), g_occPhysMove.load(), g_occPhysNew.load());
    if (g_flagsCounted) {
        s += " | light entries flagged by message:";
        for (int i = 0; i < 5; i++) s += std::format(" {} {}", kFlagNames[i], static_cast<long>(g_flagCount[i]));
    }
    return s;
}

} // namespace LampMarkFilter
