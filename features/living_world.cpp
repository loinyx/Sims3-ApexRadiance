// Plants & Grass and Storms (docs/features/living-world.md)
//
// How it works:
//  - Plants are known by the picture on them (a hash of its first level), so a plant of an expansion the player does not have, or one no model
//    was made for, is left to the game. models.h, held.h, frond.h and patch.h swap the game's flat cards for a model, drawn with the game's own
//    shaders, light and shadows in every pass; grow.h grows a tree's leaves out of the cards of the very tree, once, when it is first seen.
//  - Leaf cards that are left get a copy of the game's leaf shader that no longer turns them to the camera (leafpatch.h).
//  - The grass is drawn once a frame, right after the ground: a map of the lawns' height and colour is taken from the ground as the game draws it,
//    and blades stand on it (grass.h).
//  - The weather is read from the game's own rain (storm.h). Wind bends the plants (wind.h), branches and trees come down (branch.h, topple.h),
//    roofs and siding are torn (roof.h, wall.h) and a tornado crosses the lot (twist.h). mailbox.h talks to the storm script in the game.
//
// Its draw callbacks run before every other effect's and draw through the device again: Night Lighting, shadows and the rest see a modelled plant
// as they see the game's. All of it runs on the render thread, but for the callbacks that forget a buffer or a picture made anew.
//
// Part of Apex Radiance. Credits: @loinyx
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "living_world.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "d3d9_bootstrap.h"
#include "d3d9_hooks.h"
#include "d3d9_extra_hooks.h"
#include "render_callbacks.h"
#include "third_party/miniz/miniz.h"
#include <windows.h>
#include <mmsystem.h>
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace LivingWorld {
namespace {

constexpr const char* kHookName = "LivingWorld";
constexpr auto kFirst = static_cast<D3D9Hooks::Priority>(-900); // before every effect: they are to see what is drawn in the end

void Log(const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    LOG_INFO(std::string("[LivingWorld] ") + text);
}

std::recursive_mutex g_lock; // the maps that the creation callbacks change from other threads
struct Lock {
    Lock() { g_lock.lock(); }
    ~Lock() { g_lock.unlock(); }
};

PlantSettings g_plants;
StormSettings g_stormSet;
bool g_through = false; // a call of this module's own goes past its callbacks
struct Through {
    const bool was = std::exchange(g_through, true);
    ~Through() { g_through = was; }
};

// A game shader that something is remembered about: held, so that its address never comes back as another one's
void Keep(IUnknown* shader) {
    static std::unordered_set<IUnknown*> kept;
    if (shader && kept.insert(shader).second) shader->AddRef();
}

HRESULT o_svs2(IDirect3DDevice9* d, IDirect3DVertexShader9* shader) {
    const Through through;
    return d->SetVertexShader(shader);
}
HRESULT o_dip2(IDirect3DDevice9* d, D3DPRIMITIVETYPE type, INT base, UINT first, UINT verts, UINT start, UINT prims) {
    const Through through;
    return d->DrawIndexedPrimitive(type, base, first, verts, start, prims);
}
HRESULT o_dp2(IDirect3DDevice9* d, D3DPRIMITIVETYPE type, UINT start, UINT prims) {
    const Through through;
    return d->DrawPrimitive(type, start, prims);
}

unsigned long long g_plantTris = 0;
int g_layers = 3, g_curKind = 0, g_ground = 0;
float g_tilt = 1.1f;
constexpr float kTopTilt = 2.5f, kVary = 0.8f; // how much flatter the top card lies; small differences between leaves

#pragma warning(push)
#pragma warning(disable : 4244 4267 4305 4100 4189 4456 4457 4458 4459) // the drawing code below counts in floats and WORDs
#include "living_world/leafpatch.h"
#include "living_world/pack_file.h"
#include "living_world/kinds.h"
double g_windT = 0;                                                      // the wind's clock: runs faster in a storm
float g_storm = 0, g_gust = 1, WINDX = .8f, WINDZ = .6f, g_wild = 0; // how much of a storm shows, its gusts, where the wind blows, a tornado's pull
UINT WindNo(); // storm.h
#include "living_world/wind.h"
#include "living_world/models.h"
#include "living_world/frond.h"
#include "living_world/held.h"
#include "living_world/patch.h"
#include "living_world/grass.h"
#include "living_world/puddle.h"
#include "living_world/water.h"
#include "living_world/crew.h"
#include "living_world/wall.h"
#pragma warning(pop)

// A frame with the storms off: what they would have looked at is let go
void StormIdle() {
    g_near.clear();
    g_tall.clear();
    g_lotsNow.swap(g_lotsHere);
    g_lotsHere.clear();
    g_plantsSeen = 0;
}

// ---- the game's shaders ----
std::unordered_map<IDirect3DVertexShader9*, int> g_cardTurn;                           // leaf shaders that stand still: the register that turns a card
std::unordered_map<IDirect3DVertexShader9*, IDirect3DVertexShader9*> g_still;       // the game's leaf shader: its copy that stands still
std::unordered_set<IDirect3DVertexShader9*> g_grids;                                 // the lines of Build mode
std::unordered_set<IDirect3DVertexShader9*> g_read;
int g_leaf = -1; // the register of the leaf shader bound now
bool g_isGrid = false, g_isTerrain = false, g_in = false;

// Reads a shader once: what it draws, and a copy that stands still when it turns leaves to the camera
void ReadShader(IDirect3DDevice9* d, IDirect3DVertexShader9* s) {
    if (!g_read.insert(s).second) return;
    Keep(s);
    UINT bytes = 0;
    if (FAILED(s->GetFunction(nullptr, &bytes)) || bytes < 16 || bytes > 1u << 18) return;
    std::vector<uint32_t> code(bytes / 4);
    if (FAILED(s->GetFunction(code.data(), &bytes))) return;
    code.push_back(0xFFFF); // (a shader without its end mark is read no further than this)
    const DWORD* f = reinterpret_cast<const DWORD*>(code.data());
    if (TerrainCode(f)) g_terrain.insert(s);
    if (code[0] != 0xFFFE0200u) return;
    size_t n = 1;
    while (n < code.size() && (code[n] & 0xFFFF) != 0xFFFF) n += 1 + ((code[n] & 0xFFFF) == 0xFFFE ? code[n] >> 16 & 0x7FFF : code[n] >> 24 & 15);
    if (n >= code.size()) return;
    code.resize(n + 1);
    if (n == 56 && HashB(code.data(), 228) == 0x7c876997u) g_grids.insert(s);
    int at = LeafPatch::Marked(code);
    if (at < 0) {
        std::vector<uint32_t> copy = code;
        at = LeafPatch::Patch(copy, g_tilt, kVary);
        IDirect3DVertexShader9* still = nullptr;
        if (at >= 0 && SUCCEEDED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(copy.data()), &still))) {
            g_still[s] = still;
            g_cardTurn[still] = at;
            g_kind[still] = 1;
            if (const int wind = WindRegister(copy); wind >= 0) g_windAt[still] = wind;
            g_read.insert(still);
            if (g_terrain.count(s)) g_terrain.insert(still);
            return;
        }
        if (at >= 0) Log("a leaf shader was refused, the game's is kept");
        at = -1;
    }
    g_kind[s] = at >= 0 ? 1 : PlantLights(code) ? 2 : 3;
    if (const int wind = WindRegister(code); wind >= 0) g_windAt[s] = wind;
    if (at >= 0) g_cardTurn[s] = at;
}

template <class M, class K> int Of(const M& map, K key, int none) {
    const auto i = map.find(key);
    return i == map.end() ? none : i->second;
}
void NoteShader(IDirect3DVertexShader9* s) {
    g_leaf = s ? Of(g_cardTurn, s, -1) : -1;
    g_curKind = s ? Of(g_kind, s, 0) : 0;
    g_gv = GroundOf(s);
    g_ground = g_gv.kind;
    g_impShader = ImpShader(s);
    g_simShader = SimShader(s);
    g_partShader = PartShader(s);
    g_isGrid = g_grids.count(s) > 0;
    const int roof = RoofShader(s);
    g_roofShader = roof == 1;
    g_roofTrim = roof == 2;
    g_puddleShader = roof == 3;
    g_wallShader = WallShader(s);
    g_isTerrain = g_ground || g_terrain.count(s) > 0;
    g_curWind = g_curKind == 1 || g_curKind == 2 ? Of(g_windAt, s, -1) : -1;
}

D3D9Hooks::HookAction OnSetVertexShader(D3D9Hooks::DeviceContext& ctx, IDirect3DVertexShader9* s) {
    if (g_through) return D3D9Hooks::HookAction::Continue;
    const Lock lock;
    if (s) ReadShader(ctx.device, s);
    const auto still = g_still.find(s);
    NoteShader(still == g_still.end() ? s : still->second);
    if (still == g_still.end()) return D3D9Hooks::HookAction::Continue;
    o_svs2(ctx.device, still->second);
    return D3D9Hooks::HookAction::Skip;
}

// ---- drawing ----
// A draw as the game meant it, past this module: the ground without the puddles painted into it
template <class F> HRESULT AsIs(IDirect3DDevice9* d, F draw) {
    IDirect3DPixelShader9* const p = g_puddleOn > 0 ? D3D9Hooks::BoundPixelShader(d) : nullptr;
    IDirect3DPixelShader9* const dry = p ? PuddleFor(d, p) : nullptr;
    if (dry) d->SetPixelShader(dry);
    const HRESULT hr = draw();
    if (dry) d->SetPixelShader(p);
    return hr;
}
struct OwnWork { // what is drawn meanwhile is this module's own
    OwnWork() { g_in = true; }
    ~OwnWork() { g_in = false; }
};

// A clump of leaves without a model: a few cards crossed, the last one lying flatter for the view from above
template <class F> void Leaves(IDirect3DDevice9* d, F draw) {
    const OwnWork own_;
    const UINT at = static_cast<UINT>(g_leaf);
    float old[4];
    DWORD cull = D3DCULL_NONE;
    const bool kept = SUCCEEDED(d->GetVertexShaderConstantF(at, old, 1));
    d->GetRenderState(D3DRS_CULLMODE, &cull);
    if (cull != D3DCULL_NONE) d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    const int upright = g_layers > 2 ? g_layers - 1 : g_layers;
    for (int i = 0; i < g_layers; i++) {
        const float a = i < upright ? 3.14159265f * i / upright : 0.0f;
        const float c[4] = {std::cos(a) - 1, std::sin(a), g_tilt, i < upright ? 0.0f : kTopTilt};
        d->SetVertexShaderConstantF(at, c, 1);
        draw();
    }
    if (kept) d->SetVertexShaderConstantF(at, old, 1);
    if (cull != D3DCULL_NONE) d->SetRenderState(D3DRS_CULLMODE, cull);
}

// The game draws the ground in one or more parts, with other things between them. The grass waits for the last part: as many as there were in the last frame
void BeforeDraw(IDirect3DDevice9* d) {
    auto& g = g_g;
    DWORD blend = 0, zWrite = 1, source = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (blend) {
        d->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
        d->GetRenderState(D3DRS_SRCBLEND, &source);
    }
    D3DSURFACE_DESC s;
    if (g_ground) {
        if (NoColour(d) || (!g.run && !MainPicture(d, s))) return;
        if (!g.run) {
            g.run = true;
            g.groups++;
        }
        if (blend && !zWrite && source == D3DBLEND_DESTCOLOR) g.lit++;
        if (g.done && (g_ground == 1 || g_ground == 3)) g.late++;
        return;
    }
    if (g_isTerrain || (!g.run && !g.on)) return;
    if (blend && !zWrite && g.run && g.waited < 24) { // something laid over the ground, perhaps by another mod: it belongs to the ground
        g.waited++;
        return;
    }
    if (!MainPicture(d, s)) return;
    g.run = false;
    if (!g.on) return;
    if (g.groups < g.want) { // fewer parts than last time: at the end of the scene at the latest
        DWORD z = 1;
        if (!g.noLate) d->GetRenderState(D3DRS_ZENABLE, &z);
        if (z) return;
        g.byLate = true;
    }
    const OwnWork own_;
    GrassDraw(d);
}

// All of the frame's far lots are drawn (as many as last time), or the game has gone on to glass and water: now their grass
void FarLots(IDirect3DDevice9* d, bool drew) {
    if (g_impDone || g_imps.empty() || !g_g.done) return;
    if (!(g_impWant && g_imps.size() >= g_impWant)) {
        if (drew || g_ground) return;
        DWORD blend = 0, zWrite = 1;
        d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
        if (!blend) return;
        d->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
        D3DSURFACE_DESC s;
        if (zWrite || !MainPicture(d, s)) return;
    }
    g_impDone = true;
    const OwnWork own_;
    GrassDraw(d, true);
}

// The roofs and walls gathered for their damage, once the game goes on to something else
void Gathered(IDirect3DDevice9* d) {
    const OwnWork own_;
    if (!g_rf.now.empty() && !g_roofShader && !g_roofTrim) RoofFlush(d);
    if (!g_wl.now.empty() && !g_wallShader) WallFlush(d);
}

// True: the draw is done
bool Indexed(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT m, UINT n, UINT s, UINT p) {
    const bool plant = g_curKind == 1 || g_curKind == 2;
    const auto game = [&] { return AsIs(d, [&] { return o_dip2(d, t, b, m, n, s, p); }); };
    const auto own = [&](UINT verts, UINT tris) {
        g_plantTris += tris;
        return o_dip2(d, D3DPT_TRIANGLELIST, 0, 0, verts, 0, tris);
    };
    HRESULT hr = D3D_OK;
    if ((plant || !g_downs.empty()) && !g_toppling) {
        if (plant) g_plantsSeen++;
        bool any = !g_downs.empty();
        if (any && !plant) { // whatever program draws a part of a fallen tree
            float w[4];
            any = SUCCEEDED(d->GetVertexShaderConstantF(0, w, 1)) && std::fabs(w[3] - 1) <= .001f;
        }
#ifdef SKIPLAND
        any |= getenv("TOPPLE") != nullptr;
#endif
        if (any) {
            g_toppling = true;
            const bool done = Topple(d, [&] { return Indexed(d, t, b, m, n, s, p) ? D3D_OK : game(); }, hr);
            g_toppling = false;
            if (done) return true;
        }
    }
    if (!g_rf.now.empty() || !g_wl.now.empty()) Gathered(d);
    if (g_simShader && g_grass) SimSeen(d);
    if (g_g.on || (g_g.done && (g_ground || g_g.run))) BeforeDraw(d);
    if (g_ground == 5 && g_g.on && t == D3DPT_TRIANGLELIST) {
        const OwnWork own_;
        GrassRoad(d, b, m, n, s, p);
    }
    if (g_grass && g_ground == 3) {
#ifndef SKIPLAND
        game();
#endif
        const OwnWork own_;
        g_g.seen++;
        GrassLand(d, t, b, m, n, s, p);
        return true;
    }
    if (g_models) {
        const OwnWork own_;
        if (g_curKind < 1 && t == D3DPT_TRIANGLELIST && p < 200 && !g_pk.empty() && DrawPatch(d, t, b, m, n, s, p, own, hr)) return true;
        if (g_curKind >= 2 && (DrawPampas(d, t, b, m, n, s, p, own, hr) || DrawTrim(d, t, b, m, n, s, p, own, hr) || DrawHeld(d, t, b, m, n, s, p, own, hr))) return true;
        if (plant && !g_key.empty() && DrawModel(d, t, b, m, n, s, p, g_curKind, own, hr)) return true;
    }
    if (plant && g_curWind >= 0 && g_sway > 0) { // plants without a model: the same breeze, by the game's own shares
        float w[36];
        const int at = g_curWind;
        if (SUCCEEDED(d->GetVertexShaderConstantF(at, w, 9))) {
            {
                const OwnWork own_;
                Breeze(d, at, .37f, 1.3f);
            }
            if (g_leaf >= 0) Leaves(d, game);
            else game();
            d->SetVertexShaderConstantF(at, w, 9);
            return true;
        }
    }
    if (g_partShader && n >= 3000) {
        float c[112];
        if (RainSeen(d, b, m, n, c)) {
            game();
            d->SetVertexShaderConstantF(25, c + 100, 2);
            D3DSURFACE_DESC picture;
            const OwnWork own_;
            if (MainPicture(d, picture)) RainDraw(d, c, picture);
            return true;
        }
    }
    const bool list = t == D3DPT_TRIANGLELIST;
    if (g_wallShader && list && !g_hurts.empty()) {
        game();
        const OwnWork own_;
        WallSeen(d, b, m, n, s, p);
        return true;
    }
    if (g_roofShader && list && g_storms) {
        RoofLot(d);
        if (!g_hurts.empty() || g_stormRaw > .3f) {
            game();
            const OwnWork own_;
            RoofSeen(d, b, m, n, s, p);
            return true;
        }
    }
    if (!g_imps.empty()) FarLots(d, false);
    if (g_impShader && g_grass && list && p > 7 && p < 20000) {
        game();
        {
            const OwnWork own_;
            ImpSeen(d, b, m, n, s, p);
        }
        FarLots(d, true);
        return true;
    }
    if (g_puddleShader && PuddleBegin(d)) {
        o_dip2(d, t, b, m, n, s, p);
        PuddleEnd(d);
        return true;
    }
    if (g_leaf >= 0) {
        Leaves(d, game);
        return true;
    }
    return false;
}

bool Plain(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT p) {
    const auto game = [&] { return AsIs(d, [&] { return o_dp2(d, t, s, p); }); };
    if (!g_rf.now.empty() || !g_wl.now.empty()) Gathered(d);
    if (g_g.on || (g_g.done && (g_ground || g_g.run))) BeforeDraw(d);
    if (g_isGrid) GridSeen(d);
    if (g_grass && g_ground == 9 && t == D3DPT_TRIANGLELIST) LearnSide(d, s, p);
    if (g_grass && g_ground && g_ground < 9 && t == D3DPT_TRIANGLELIST) {
        game();
        const OwnWork own_;
        g_g.seen++;
        if (g_ground < 3) GrassLot(d, g_ground, s, p);
        return true;
    }
    if (!g_imps.empty()) FarLots(d, false);
    if (g_puddleShader && PuddleBegin(d)) {
        o_dp2(d, t, s, p);
        PuddleEnd(d);
        return true;
    }
    if (g_leaf >= 0) {
        Leaves(d, game);
        return true;
    }
    return false;
}

// Any draw this module lets pass: the game's call goes on, unless its ground has puddles painted into it
template <class F> D3D9Hooks::HookAction Done(IDirect3DDevice9* d, bool done, F draw) {
    if (!done) {
        IDirect3DPixelShader9* const p = g_puddleOn > 0 ? D3D9Hooks::BoundPixelShader(d) : nullptr;
        if (!p || !PuddleFor(d, p)) return D3D9Hooks::HookAction::Continue;
        AsIs(d, draw);
    }
    return D3D9Hooks::HookAction::Skip;
}
D3D9Hooks::HookAction OnIndexed(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE t, INT b, UINT m, UINT n, UINT s, UINT p) {
    if (g_through || g_in) return D3D9Hooks::HookAction::Continue;
    return Done(ctx.device, Indexed(ctx.device, t, b, m, n, s, p), [&] { return o_dip2(ctx.device, t, b, m, n, s, p); });
}
D3D9Hooks::HookAction OnPlain(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE t, UINT s, UINT p) {
    if (g_through || g_in) return D3D9Hooks::HookAction::Continue;
    return Done(ctx.device, Plain(ctx.device, t, s, p), [&] { return o_dp2(ctx.device, t, s, p); });
}

// ---- buffers and pictures ----
// What a buffer or a picture is, is remembered by its address: a new one at an old address is looked at again. The pictures are made here for that
D3D9Hooks::HookAction OnCreateTexture(D3D9Hooks::DeviceContext& ctx, UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9** out, HANDLE* shared) {
    static thread_local bool nested = false;
    if (nested || !out) return D3D9Hooks::HookAction::Continue;
    nested = true;
    const HRESULT hr = ctx.device->CreateTexture(w, h, levels, usage, format, pool, out, shared);
    nested = false;
    if (FAILED(hr)) return D3D9Hooks::HookAction::Block;
    const Lock lock;
    Forget(*out);
    g_siding.erase(*out);
    return D3D9Hooks::HookAction::Skip;
}
void OnBufferMade(IDirect3DVertexBuffer9* buffer) {
    Forget(buffer); // (it takes the lock)
}

// ---- once a frame ----
std::atomic<bool> g_plantsOn{false}, g_stormsWanted{false};
void ScriptOptions();
void ReadSettings() {
    const PlantSettings& p = g_plants;
    g_models = p.models;
    g_detail = p.detail + 1;
    g_sway = p.breeze;
    g_farDetail = p.fullDetail;
    g_layers = std::clamp(p.layers, 1, 4);
    g_tilt = p.lean;
    g_grass = p.grass;
    g_gh = p.grassHeight;
    g_gd = p.grassDensity;
    g_gshade = p.grassShade;
    g_paths = p.paths;
    g_pathTime = p.pathTime;
    const StormSettings& s = g_stormSet;
    g_puddleOn = g_storms && s.puddles ? 1.0f : 0.0f;
    g_stormOn = s.wind;
    g_leaves = s.leaves;
    g_branches = s.branches;
    g_branchTime = s.branchMinutes * 60;
    g_tornado = s.tornado;
    g_twChance = s.tornado ? s.chance : 0.0f;
    g_twWind = s.tornadoWind;
    g_twSize = s.tornadoSize;
    TWV = s.tornadoSpeed;
    g_twDebris = s.debris;
    g_twDays = s.days;
    TWLEAD = s.siren;
    g_houseHits = s.houseDamage;
    g_fallenTrees = s.fallenTrees;
    g_litter = s.litter;
    g_sound = s.volume * 100;
}

// Storms on or off: what they have done is kept in a file and shows only while they are on
void TurnStorms(bool on) {
    if (g_storms == on) return;
    if (!on) {
        DownSave();
        TwistStop();
    }
    g_homes.clear();
    g_downs.clear();
    g_hurts.clear();
    g_br.all.clear();
    TilesClear();
    RoofDrop();
    WallDrop();
    g_storms = on;
    if (on) DownLoad();
}

D3D9Hooks::HookAction OnPresent(D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
    if (g_in) return D3D9Hooks::HookAction::Continue;
    {
        const OwnWork own_;
        RoofFlush(ctx.device);
        GrassFrame();
        SceneDraw(ctx.device);
    }
    TurnStorms(g_stormsWanted.load());
    ReadSettings();
    ScriptOptions();
    return D3D9Hooks::HookAction::Continue;
}

void BeforeReset(IDirect3DDevice9*) {
    GrassLost();
    RoofLost();
    WallLost();
}

// ---- the storm script ----
constexpr int kOptions = 160, kOptionsVersion = 3; // numbers 160.. of the block, once the script says at 71 that it reads them
void ScriptOptions() {
    static int frames = 0;
    if (++frames % 60 || !g_box || !g_boxLive) return;
    int version = 0;
    if (!BoxRead(g_box + 71 * 4, &version, 4) || version < kOptionsVersion) return;
    const StormSettings& s = g_stormSet;
    const auto yes = [](bool on) { return on ? 1 : 2; };
    const int options[] = {yes(g_storms), yes(s.lightning), yes(s.powerCut), s.crewCost, yes(s.reactions), yes(s.clearRain), yes(s.cameraShake)};
    BoxWrite(g_box + kOptions * 4, options, sizeof options);
}

std::filesystem::path PackagesFolder() {
    const std::wstring& documents = ApexPaths::GameDocumentsDirectory();
    return documents.empty() ? std::filesystem::path() : std::filesystem::path(documents) / L"Mods" / L"Packages";
}
std::filesystem::path ScriptFile() { // the one that is there, whatever its version calls itself
    std::error_code ec;
    const std::filesystem::path folder = PackagesFolder();
    if (!folder.empty())
        for (const auto& f : std::filesystem::directory_iterator(folder, ec))
            if (f.path().filename().wstring().starts_with(L"LoneCorp_StormDamage") && f.path().extension() == L".package") return f.path();
    return {};
}

bool SameScript(const std::filesystem::path& file) { // as the one in the pack (a pack that is not open yet: taken as the same)
    static std::vector<BYTE> own;
    if (own.empty()) PackAll(PACK_SCRIPT, own);
    if (own.empty()) return true;
    std::vector<BYTE> there(own.size() + 1);
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return true;
    there.resize(fread(there.data(), 1, there.size(), f));
    fclose(f);
    return there == own;
}

bool LoadPlants() {
    static bool loaded = false;
    if (loaded) return true;
    wchar_t path[MAX_PATH] = {};
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&LoadPlants), &self);
    GetModuleFileNameW(self, path, MAX_PATH);
    if (!PackOpen(std::filesystem::path(path).replace_filename(L"ApexRadiance_Plants.bin").wstring())) return false;
    for (int i = PACK_MODELS; i < PACK_MODELS_END; i++)
        if (!LoadModels(i)) Log("plant models %d cannot be read", i);
    PampasLoad();
    const bool fronds = LoadFronds(), patches = LoadPatches();
    Log("plants known: %u shapes, %u leaf pictures, %u kinds with modelled parts, %u flower patches%s", static_cast<unsigned>(g_key.size()), static_cast<unsigned>(g_skin.size()),
        static_cast<unsigned>(g_fk.size() + g_pampas.size()), static_cast<unsigned>(g_pk.size()), fronds && patches ? "" : " (a part of the pack cannot be read)");
    ApexPaths::EnsureApexDirectory();
    g_downFile = ApexPaths::ApexDirectory() + L"Storm damage.txt";
    // a storm script of another version is brought up to date here, before the game opens its packages
    if (const std::filesystem::path script = ScriptFile(); !script.empty() && !SameScript(script)) InstallScript();
    return loaded = !g_model.empty();
}

} // namespace

PlantSettings& Plants() { return g_plants; }
StormSettings& Storms() { return g_stormSet; }
float GpuMs() { return g_plantsOn.load() ? g_gpuMs : -1.0f; }

bool SwitchPlants(bool on, std::string& why) {
    if (g_plantsOn.load() == on) return true;
    if (!on) {
        D3D9Hooks::UnregisterAll(kHookName);
        ExtraHooks::SetBufferMade(nullptr);
        RenderCallbacks::Remove(RenderCallbacks::preReset, BeforeReset);
        g_plantsOn = false;
        return true;
    }
#ifndef SKIPLAND
    if (GetModuleHandleW(L"TS3Plants3D.asi")) {
        why = "Remove TS3Plants3D.asi from the game's Bin folder: this page replaces it";
        return false;
    }
#endif
    if (!LoadPlants()) {
        why = "ApexRadiance_Plants.bin is missing beside ApexRadiance.asi";
        return false;
    }
    g_storms = !g_stormsWanted.load(); // (the first frame turns them the right way)
    {
        const Lock lock; // what was remembered while nobody watched the buffers may be another's now
        g_known.clear();
        g_grown.clear();
        g_lawn.clear();
        g_siding.clear();
    }
    if (!ExtraHooks::EnsureBufferHook(ApexD3D::Device())) {
        why = "The graphics device could not be prepared";
        return false;
    }
    ReadSettings();
    D3D9Hooks::RegisterPresent(kHookName, OnPresent, kFirst);
    D3D9Hooks::RegisterCreateTexture(kHookName, OnCreateTexture, kFirst);
    ExtraHooks::SetBufferMade(OnBufferMade);
    RenderCallbacks::Add(RenderCallbacks::preReset, BeforeReset);
    D3D9Hooks::RegisterSetVertexShader(kHookName, OnSetVertexShader, kFirst);
    D3D9Hooks::RegisterDrawIndexedPrimitive(kHookName, OnIndexed, kFirst);
    D3D9Hooks::RegisterDrawPrimitive(kHookName, OnPlain, kFirst);
    g_plantsOn = true;
    return true;
}
void SwitchStorms(bool on) { g_stormsWanted = on; }

Call TornadoCall() { return g_tw.phase == 1 || g_tw.phase == 2 ? Call::Here : g_twCall ? Call::Waiting : Call::None; }
void CallTornado(bool on) { g_twCall = on; }
bool Damaged() { return !g_downs.empty() || !g_hurts.empty(); }
void MendAll() {
    g_downs.clear();
    g_hurts.clear();
    TilesClear();
    RoofDrop();
    WallDrop();
    DownSave();
}

Script ScriptState() {
    if (g_boxLive) return Script::Running;
    static Script state = Script::Missing;
    static ULONGLONG at = 0;
    if (const ULONGLONG now = GetTickCount64(); !at || now - at > 3000) { // (a look at the folder, not in every frame of the menu)
        at = now;
        std::error_code ec;
        const std::filesystem::path file = ScriptFile();
        if (!std::filesystem::is_directory(PackagesFolder(), ec)) state = Script::NoFolder;
        else if (file.empty()) state = Script::Missing;
        else state = SameScript(file) ? Script::Ready : Script::Old;
    }
    return state;
}
bool InstallScript() {
    std::vector<BYTE> package;
    PackAll(PACK_SCRIPT, package);
    std::filesystem::path file = ScriptFile();
    if (file.empty()) file = PackagesFolder() / L"LoneCorp_StormDamage.package";
    FILE* f = package.empty() ? nullptr : _wfopen(file.c_str(), L"wb");
    if (!f) return false;
    const bool ok = fwrite(package.data(), 1, package.size(), f) == package.size();
    fclose(f);
    Log(ok ? "the storm script was written; the game reads it at its next start" : "the storm script could not be written");
    return ok;
}

std::string DiagText() {
    char text[400];
    snprintf(text, sizeof text, "%u plant shapes in use, %u trees grown, %u MB of models | grass %s, %u blades, %.2f ms | rain %.2f, storm %.2f, tornado phase %d | script %s",
             static_cast<unsigned>(g_known.size()), static_cast<unsigned>(g_tree.size()), static_cast<unsigned>((g_meshBytes + g_heldBytes) >> 20), g_g.vb ? "ready" : "waits", g_g.blades,
             g_gpuMs, g_rain, g_storm, g_tw.phase, g_boxLive ? "answers" : "not found");
    return text;
}

} // namespace LivingWorld
