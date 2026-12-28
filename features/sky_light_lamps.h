#pragma once
// Sky & Light lamp tables (docs/features/sky-and-light.md "Lamps"): a style's LITE overrides, applied to lights the game
// builds while the style is on (features/sky_light_lamps.cpp). No windows.h here: the offline check includes it as it is.
#include "sky_light_lamp_names.h"
#include <algorithm>
#include <bit>
#include <iterator>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace SkyLight {

// One override row (tools/sky_light/lamps_gen.py): the mod's records apply to a LITE (inst, group) whose game copy
// hashes to `base`. Rows are sorted by (inst, group, base); one LITE has a row per game copy it applies over.
struct LookLite {
    uint64_t inst;
    uint64_t base;     // FNV-1a 64 of the game's records (count x 128 bytes) then its occluder dwords
    uint32_t group;
    uint32_t recOff;   // in the blob: recCount x 128 bytes of records, then occDw x 4 bytes of occluders
    uint8_t recCount;  // 1..255 (the reader's u8)
    uint8_t occCount;  // the reader's u8 (res +0x34)
    uint16_t occDw;    // the reader's u16 (res +0x38)
    uint8_t live;      // same count, types and occluders as that game copy (a live rewrite could do it in place)
};
static_assert(sizeof(LookLite) == 32, "LookLite is the generator's 32-byte row");

struct LampSet {
    const LookLite* lites;
    int count;
    const unsigned char* blob;
    uint32_t blobSize;
};

inline uint64_t Fnv1a64(const void* data, size_t n, uint64_t h = 0xCBF29CE484222325ull) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

// The rows of a LITE (an empty range when the set does not change it)
inline std::pair<const LookLite*, const LookLite*> FindLites(const LampSet& s, uint64_t inst, uint32_t group) {
    const auto less = [](const LookLite& a, const std::pair<uint64_t, uint32_t>& k) { return a.inst < k.first || (a.inst == k.first && a.group < k.second); };
    const auto more = [](const std::pair<uint64_t, uint32_t>& k, const LookLite& a) { return k.first < a.inst || (k.first == a.inst && k.second < a.group); };
    const std::pair<uint64_t, uint32_t> k{inst, group};
    return {std::lower_bound(s.lites, s.lites + s.count, k, less), std::upper_bound(s.lites, s.lites + s.count, k, more)};
}

// A lamp a set changes: its ResourceKey (instance lo, hi, type, group) has rows there. A live switch places again the
// recorded lamps either set changes (null: the game's lamps, which change none).
inline bool Changes(const LampSet* s, const uint32_t key[4]) {
    if (!s) return false;
    const auto r = FindLites(*s, static_cast<uint64_t>(key[1]) << 32 | key[0], key[3]);
    return r.first != r.second;
}

// A [[lamp]] edit as the engine applies it (CompiledStyle::lampTweaks, sorted by inst then group)
struct LampTweakRow {
    uint64_t inst = 0;
    uint32_t group = 0;
    bool hasColor = false;
    float color[3] = {1.0f, 1.0f, 1.0f}; // 0..1
    float brightness = 1.0f;             // 0..2
    float reach = 1.0f;                  // 0.1..2
    bool operator==(const LampTweakRow&) const = default;
};
inline constexpr float kMinLampReach = 0.1f; // (a light with no reach would divide by zero in the game's falloff)

// Each lamp's name: the game's catalog name of an object using that LITE (sky_light_lamp_names.h) in the menu language
// lang (0 English, 1 Portuguese, 2 Spanish, 3 French; any other: English); nullptr when the table does not know it
inline const char* LampName(uint64_t inst, uint32_t group, int lang) {
    const auto* b = std::begin(LampNames::kNames);
    const auto* e = std::end(LampNames::kNames);
    const auto* it = std::lower_bound(b, e, std::pair<uint64_t, uint32_t>{inst, group},
                                      [](const LampNames::Name& n, const std::pair<uint64_t, uint32_t>& k) { return n.inst < k.first || (n.inst == k.first && n.group < k.second); });
    if (it == e || it->inst != inst || it->group != group) return nullptr;
    return LampNames::kText[it->text[lang >= 0 && lang < 4 ? lang : 0]];
}

// Each lamp's Reach on one light (+0x130, the light's reach): the game's bits are kept from the first change, so every
// factor is taken from them and factor 1 writes them back bit for bit
struct ReachMark {
    uint32_t orig = 0, written = 0;
};
inline uint32_t ReachFor(uint32_t orig, float k) { return k == 1.0f ? orig : std::bit_cast<uint32_t>(std::bit_cast<float>(orig) * k); }
// The game's bits behind `now`: a light still holding what was written keeps its mark's; any other value is the game's
inline uint32_t ReachOrig(uint32_t now, const ReachMark* m) { return m && m->written == now ? m->orig : now; }

// ---- the hooks (sky_light_lamps.cpp; Steam 1.67.2 code only) ----
namespace Lamps {
// The read-only recorder (it changes nothing the game does), on with the page (SkyLight Install / Uninstall, so the page
// off and Turn off Apex put the game's bytes back). Menu / pump thread.
void Recorder(bool on);
// Every "SkyLamps" address known (Steam 1.67.2: always): else nothing here runs and the Lamps page is greyed
bool Available();
// The active style's lamps (null: the game's). Menu / pump thread. Non-null installs the attach layer and the builder
// redirect; null puts the game's bytes back. In a world, the recorded objects whose LITE either set changes are queued to
// be placed again with the new lamps (Replay); an object the recorder never saw keeps its lights until the world loads again.
void Use(std::shared_ptr<const LampSet> set);
// Render thread (Present), every frame: up to a few queued objects placed again as the game places one (detach 0x006B1610,
// attach 0x006B1430, move 0x006B09C0 with the recorded arguments, then the recorded colour, intensity, light flag and on /
// off). Only on the light messages' own thread; nothing outside a world (leaving one drops its records too). A recorder
// turned off meanwhile goes off once the queue is done.
void Replay();
// Nothing waits to be placed again and the recorder is on, or went off once its queue was done: the world's recorded
// lamps are the active set's
bool Settled();
// Lamps are being placed again (the queue is not empty and Present is on the light messages' thread): no reload is needed
bool Replaying();
const LampSet* Active(); // the set lights are built with now (null: the game's)
// An object whose LITE is in a built-in style's table, as the game last placed and set it
struct Placed {
    uint64_t id;
    uint32_t key[4];       // its ResourceKey (instance lo, hi, type, group)
    float m[16] = {};      // the last move's matrix (LightObjectMove 0x006B09C0) and its other arguments
    int a = 0, b = 0, c = 0;
    float rgb[3] = {};     // the last script colour (0x006B0B50)
    float intensity = 0.0f; // the last intensity (0x006B0AB0)
    uint8_t on = 0;        // the last on / off (0x006B0C20)
    uint8_t has = 0;       // kMoved | kColour | kIntensity | kOn | kFlag: what was seen
    int flag = 0;          // the last per-light flag (0x006B0940: bit 6 of light +0x100)
    uint32_t mgr = 0;      // the light manager the messages came to
};
enum : uint8_t { kMoved = 1, kColour = 2, kIntensity = 4, kOn = 8, kFlag = 16 };
std::vector<Placed> Recorded();
// The recorded ResourceKey of an object (false: not recorded). The recorder keeps every LITE object that made a light
// (every LITE object while the colour thunks are off: it cannot tell). Any thread.
bool KeyOf(uint64_t id, uint32_t key[4]);

// ---- Each lamp (docs/features/sky-and-light.md "Each lamp") ----
// The edits in use, sorted by (inst, group) (null or empty: none). Pump thread. An equal table keeps the one in use.
// Colour and brightness go through ObjectLightBridge's colour thunks (SetLampTweaks); Reach of lights placed from now
// on is scaled at their attach (the game's move then computes their bounds).
void Tweaks(std::shared_ptr<const std::vector<LampTweakRow>> t);
// The LITE keys (instance, group) packages in Mods hold, from the Mods scan: a row with base 0 (an imported style's lamp,
// its vanilla copy unknown) applies only to a lamp no Mods package changes, and none until the first scan ended. A new
// key set places the active set's lamps again (Replay), so lamps built before the scan ended get the style's lights
void SetModsLites(std::vector<std::pair<uint64_t, uint32_t>> keys);
bool AnyTweaks();
uint32_t TweaksGeneration(); // changes whenever the edits in use change
// The edit of a light's object (false: none). Any thread.
bool TweakOf(const void* light, LampTweakRow& out);
// Reach of `lights` (the game's enumeration) set to the edits in use: light +0x130 from the game's bits x Reach, then the
// light's own SetTransform (vtable +0x14) with its own matrix (+0x30) recomputes its bounds (+0x134..+0x140, vtable
// +0x50) and its place in the light grid; factor 1 puts the game's bits back. Only on the light messages' thread
// (false otherwise: nothing done). `changed` gets the lights written.
bool FollowReach(const std::vector<uintptr_t>& lights, std::vector<uintptr_t>* changed);
// Reach can change on this light: its class's SetTransform is one of the four read in TS3W.exe 1.67.2 (Point and street
// 0x006BC6F0, Spot 0x006BD940, type 5 0x006BC850, type 6 0x006BCFC0: each stores the matrix, then derives every world
// field from local ones) and its bounds are 0x006BDDF0's. Types 9 / 10 (not read) and window lights keep their reach.
bool ReachSupported(const void* light);
} // namespace Lamps

} // namespace SkyLight

#include "sky_light_lamps_directors_cut.h"
