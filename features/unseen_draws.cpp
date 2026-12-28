// Skip what is out of view (see unseen_draws.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "unseen_draws.h"
#include "apex_log.h"
#include "call_chain.h"
#include "game_addresses.h"
#include "sun_rays.h"
#include "unseen_math.h"
#include "world_session.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <vector>

namespace UnseenDraws {
namespace {

using CallChain::Layer;
using CallChain::Site;
using namespace UnseenMath;

struct GameVec { uint32_t *begin, *end, *cap; }; // the game's vector; the draw lists hold 8-byte entries, the first dword a record {drawable, sub item, .., +0x10 ball x y z r}

// The render manager's fields. Lists: the frame's own (what the camera sees) and the sun's
constexpr uint32_t kCameraList = 0x10, kSunList = 0x14, kCamera = 0x24, kSunCamera = 0x2C, kWaterCamera = 0x30, kViewProj = 0x130;
constexpr uint32_t kShadowsNow = 0x28E, kReflections = 0x294, kWorldPass = 0x262, kPicture = 0x194, kNoWorld = 0x270, kDrawMask = 0x2C4, kShaderTier = 0x280;
constexpr uint32_t kThumbnailHides = 0x00200000; // the bit of the draw mask a thumbnail takes out
constexpr uint32_t kThingFlags = 0x40, kAlwaysDrawn = 0x5; // of a drawable: 1 the game never tests its ball, 4 nor those of its parts
constexpr uint32_t kObjects = 0x150, kTrees = 0x120, kMirrors = 0x170, kWater = 0x90; // in a draw list (kWater: 0x30-byte items)
// A tile of the sea, and the grid its mesh was made from: cells x0 z0 x1 z1, +0x10 an end cell, +0x12 one the mesh leaves out (dry)
constexpr uint32_t kTileY = 0x21C, kTileWhole = 0x240, kTileMesh = 0x2EC0, kMeshCells = 0x5C, kCell = 0x28;

std::atomic<bool> g_on{false};
bool g_failed = false; // render thread from here on: a frame did not look as expected, everything is drawn for the rest of the session
bool g_skipWater = false;
std::vector<uint32_t> g_objects, g_trees;
SunRays::ShadowNeeds g_windows;
Spot g_windowSpots[SunRays::ShadowNeeds::kMost]; // g_windows.windows on the plane across this frame's light

struct Tally {
    ULONGLONG since = 0;
    bool told = false;
    unsigned frames = 0, dry = 0;
    unsigned long long casters = 0, drawn = 0;
};
Tally g_tally;
std::atomic<unsigned> g_lastCasters{0}, g_lastDrawn{0};
std::atomic<bool> g_lastDry{false};

struct Frame {
    float camera[16], sun[16], water[16];
    bool shadows = false, reflections = false, waterCamera = false, poolsElsewhere = false;
    GameVec *objects = nullptr, *trees = nullptr;
    const uint8_t* cameraList = nullptr;
};

template <typename T> T At(const uint8_t* p, uint32_t off) { return *reinterpret_cast<const T*>(p + off); }

bool Sound(const GameVec& v, uint32_t stride) {
    const uintptr_t b = reinterpret_cast<uintptr_t>(v.begin), e = reinterpret_cast<uintptr_t>(v.end);
    return b <= e && e <= reinterpret_cast<uintptr_t>(v.cap) && (e - b) % stride == 0 && (e - b) / stride < 100000;
}

// False: this is not an ordinary frame of the world (or not one this module knows), so nothing is left out of it
bool ReadFrame(const uint8_t* m, Frame& f) {
    __try {
        if (At<uint8_t>(m, kPicture) || At<uint8_t>(m, kNoWorld) || !At<uint8_t>(m, kWorldPass) || !(At<uint32_t>(m, kDrawMask) & kThumbnailHides)) return false;
        const uint8_t *cam = At<const uint8_t*>(m, kCamera), *sun = At<const uint8_t*>(m, kSunCamera), *water = At<const uint8_t*>(m, kWaterCamera);
        uint8_t* sunList = At<uint8_t*>(m, kSunList);
        f.cameraList = At<const uint8_t*>(m, kCameraList);
        if (!cam || !f.cameraList) return false;
        const GameVec& mirrors = *reinterpret_cast<const GameVec*>(f.cameraList + kMirrors);
        if (mirrors.begin != mirrors.end) return false; // a mirror shows what stands behind the camera, shadows and water too
        std::memcpy(f.camera, cam + kViewProj, sizeof f.camera);
        f.reflections = At<uint32_t>(m, kReflections) != 0;
        f.waterCamera = water != nullptr;
        f.poolsElsewhere = At<uint32_t>(m, kShaderTier) == 2; // (the "shaders" switch of the command line at 2_a or 2_0: the pools are in another list and still reflect)
        if (water) std::memcpy(f.water, water + kViewProj, sizeof f.water);
        f.shadows = At<uint8_t>(m, kShadowsNow) && sun && sunList;
        if (f.shadows) {
            std::memcpy(f.sun, sun + kViewProj, sizeof f.sun);
            f.objects = reinterpret_cast<GameVec*>(sunList + kObjects), f.trees = reinterpret_cast<GameVec*>(sunList + kTrees);
            f.shadows = Sound(*f.objects, 8) && Sound(*f.trees, 8);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Is there no water in the view that shows the reflection? Read from the frame's own list, which holds the tiles of the sea and the pools
bool NoWaterInView(const Frame& f, const View& v, uint32_t seaClass) {
    __try {
        const GameVec& items = *reinterpret_cast<const GameVec*>(f.cameraList + kWater);
        if (!Sound(items, 0x30)) return false;
        for (const uint32_t* i = items.begin; i < items.end; i += 0x30 / 4) {
            const uint8_t* d = reinterpret_cast<const uint8_t*>(i[0]);
            if (At<uint32_t>(d, 0) != seaClass) return false; // a pool
            const float y = At<float>(d, kTileY), *rect = reinterpret_cast<const float*>(d + kTileY + 4);
            const uint8_t *mesh = d + kTileMesh, whole = At<uint8_t>(d, kTileWhole);
            if (!whole && At<uint32_t>(mesh, 0) < 3) continue; // no triangle: the whole tile is dry
            if (!SeesRect(v, rect, y)) continue;
            const uint8_t *cell = At<const uint8_t*>(mesh, kMeshCells), *end = At<const uint8_t*>(mesh, kMeshCells + 4);
            if (whole || !cell || end <= cell || (end - cell) % kCell || (end - cell) / kCell > 100000) return false;
            bool wet = false;
            for (; cell < end; cell += kCell) {
                if (!At<uint8_t>(cell, 0x10) || At<uint8_t>(cell, 0x12)) continue;
                wet = true;
                if (SeesRect(v, reinterpret_cast<const float*>(cell), y)) return false;
            }
            if (!wet) return false; // triangles, and no cell they could be of
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Sun {
    Reach view, water;
    bool alsoWater = false;
    double light[3] = {0, 0, 0}, toSun[3] = {0, 0, 0}, margin = 0;
    Across across; // set when g_windows.count is not 0
    Spot allWindows;
};

bool Needed(const Sun& s, const float* ball) {
    if (Reaches(s.view, ball, s.margin) || (s.alsoWater && Reaches(s.water, ball, s.margin))) return true;
    if (!g_windows.count) return false;
    const Spot b = SpotOf(s.across, ball, Grown(ball, s.margin));
    if (!Touches(s.across, b, s.allWindows)) return false;
    for (int i = 0; i < g_windows.count; i++)
        if (Touches(s.across, b, g_windowSpots[i])) return true;
    return false;
}

bool Filter(const GameVec& list, const Sun& s, std::vector<uint32_t>& out) {
    __try {
        out.clear();
        for (const uint32_t* e = list.begin; e < list.end; e += 2) {
            const uint8_t* record = reinterpret_cast<const uint8_t*>(e[0]);
            const uint8_t* thing = record ? At<const uint8_t*>(record, 0) : nullptr;
            if (!thing || (At<uint32_t>(thing, kThingFlags) & kAlwaysDrawn) || Needed(s, reinterpret_cast<const float*>(record + 0x10))) out.push_back(e[0]), out.push_back(e[1]);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using PassFn = void(__fastcall*)(uint8_t* manager, void* edx);

// The game's pass with the two lists swapped. They are the game's own again whatever happens in there
void DrawWith(PassFn pass, uint8_t* manager, GameVec* objects, GameVec* trees) {
    const GameVec o = *objects, t = *trees;
    const auto view = [](std::vector<uint32_t>& v) { return GameVec{v.data(), v.data() + v.size(), v.data() + v.size()}; };
    __try {
        *objects = view(g_objects), *trees = view(g_trees);
        pass(manager, nullptr);
    } __finally {
        *objects = o, *trees = t;
    }
}

bool SunStill(const uint8_t* m, const Frame& f) {
    __try {
        return std::memcmp(At<const uint8_t*>(m, kSunCamera) + kViewProj, f.sun, sizeof f.sun) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Once for each world, a minute in: what was saved
void Tell(size_t casters, size_t drawn, bool dry) {
    g_lastCasters = static_cast<unsigned>(casters), g_lastDrawn = static_cast<unsigned>(drawn), g_lastDry = dry;
    Tally& t = g_tally;
    if (!WorldSession::InWorld()) {
        t = Tally{};
        return;
    }
    if (t.told) return;
    const ULONGLONG now = GetTickCount64();
    if (!t.since) t.since = now;
    t.frames++, t.dry += dry, t.casters += casters, t.drawn += drawn;
    if (now - t.since < 60000) return;
    t.told = true;
    LOG_INFO(std::format("[UnseenDraws] The first minute of this world: {} of {} shadow casters drawn a frame, the water's reflection left out in {} of {} frames",
                         t.drawn / t.frames, t.casters / t.frames, t.dry, t.frames));
}

void __fastcall Hook_SunPass(uint8_t* manager, void* edx) {
    const PassFn pass = reinterpret_cast<PassFn>(CallChain::Next(Site::SunPass, Layer::UnseenDraws));
    g_skipWater = false;
    Frame f;
    View view, water;
    if (!g_on.load(std::memory_order_acquire) || g_failed || !ReadFrame(manager, f) || !ViewOf(f.camera, view)) return pass(manager, edx);
    g_skipWater = f.reflections && !f.poolsElsewhere && NoWaterInView(f, view, static_cast<uint32_t>(GameAddr::Get(GameAddr::Id::SeaTileClass)));
    Sun s;
    double side = 0;
    const bool plan = f.shadows && LightOf(f.sun, s.light, side);
    size_t casters = f.shadows ? static_cast<size_t>(f.objects->end - f.objects->begin + f.trees->end - f.trees->begin) / 2 : 0, drawn = casters;
    s.alsoWater = f.reflections && !g_skipWater;
    if (plan && (!s.alsoWater || (f.waterCamera && ViewOf(f.water, water)))) {
        s.view = ReachOf(view, s.light);
        if (s.alsoWater) s.water = ReachOf(water, s.light);
        s.margin = 0.5 + 0.02 * side; // (the soft edges look up to about two texels and 0.0075 of the side away)
        SunRays::WindowsNeed(g_windows);
        const double* to = g_windows.toSun;
        const bool known = to[0] * to[0] + to[1] * to[1] + to[2] * to[2] > 0.5;
        for (int k = 0; k < 3; k++) s.toSun[k] = known ? to[k] : -s.light[k];
        if (g_windows.count) {
            s.across = AcrossOf(s.light, s.toSun, g_windows.length);
            s.allWindows = SpotOf(s.across, g_windows.all.c, g_windows.all.r);
            for (int i = 0; i < g_windows.count; i++) g_windowSpots[i] = SpotOf(s.across, g_windows.windows[i].c, g_windows.windows[i].r);
        }
        if (Filter(*f.objects, s, g_objects) && Filter(*f.trees, s, g_trees)) {
            // A few are always drawn: the light's own settings go to the graphics card with them (Window Sunlight reads them there)
            for (const uint32_t* e = f.objects->begin; g_objects.size() < 8 && e < f.objects->end; e += 2) g_objects.push_back(e[0]), g_objects.push_back(e[1]);
            drawn = (g_objects.size() + g_trees.size()) / 2;
            DrawWith(pass, manager, f.objects, f.trees);
            if (!SunStill(manager, f)) {
                g_failed = true;
                LOG_WARNING("[UnseenDraws] The sun's view changed inside its own pass: everything is drawn from now on");
            }
            return Tell(casters, drawn, g_skipWater);
        }
    }
    pass(manager, edx);
    Tell(casters, drawn, g_skipWater);
}

// The same frame, two calls later. The game's pass does nothing at all when the reflections are off in its options: leaving it out is that same path
void __fastcall Hook_WaterPass(uint8_t* manager, void* edx) {
    if (g_skipWater) {
        g_skipWater = false;
        return;
    }
    reinterpret_cast<PassFn>(CallChain::Next(Site::WaterPass, Layer::UnseenDraws))(manager, edx);
}

} // namespace

bool Start(std::string* error) {
    if (g_on.load()) return true;
    std::string why;
    if (!GameAddr::GroupAvailable("UnseenDraws", &why)) {
        if (error) *error = "Skip what is out of view: " + GameAddr::NotAvailable(why);
        return false;
    }
    if (!CallChain::Install(Site::WaterPass, Layer::UnseenDraws, reinterpret_cast<void*>(&Hook_WaterPass), &why) ||
        !CallChain::Install(Site::SunPass, Layer::UnseenDraws, reinterpret_cast<void*>(&Hook_SunPass), &why)) {
        CallChain::Remove(Site::WaterPass, Layer::UnseenDraws);
        if (error) *error = "Skip what is out of view: " + why;
        return false;
    }
    g_on.store(true, std::memory_order_release);
    LOG_INFO(std::format("[UnseenDraws] On: shadows ({:#010x}) and the water's reflection ({:#010x}) are drawn for what the picture shows", CallChain::CallAddress(Site::SunPass),
                         CallChain::CallAddress(Site::WaterPass)));
    return true;
}

void Stop() {
    if (!g_on.exchange(false)) return;
    const bool sun = CallChain::Remove(Site::SunPass, Layer::UnseenDraws), water = CallChain::Remove(Site::WaterPass, Layer::UnseenDraws);
    if (!sun || !water) LOG_ERROR("[UnseenDraws] A call could not be put back; its layer stays and leaves nothing out");
}

bool Running() { return g_on.load(); }

std::string StatusText() {
    if (!Running()) return "off";
    return std::format("on: {} of {} shadow casters drawn, water reflection {}", g_lastDrawn.load(), g_lastCasters.load(), g_lastDry.load() ? "not needed" : "drawn");
}

} // namespace UnseenDraws
