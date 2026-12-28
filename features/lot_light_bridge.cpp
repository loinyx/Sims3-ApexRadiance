#include "apex_util.h"
#include "fast_math.h"
#include "shader_lookup_cache.h"
#include "shader_constant_pair.h"
#include "world_lamp_policy.h"
#include "terrain_lighting_policy.h"
#include "lamp_reach.h"
#include "native_terrain_sampler.h"
// Lot light bridge (part of Night Lighting)
//
// Why lot grass has a hard edge next to street lamps (measured with light_probe.cpp):
//  - World grass: the terrain chunk shader adds tex2D(terrainLightMap, uv) * c7.x (s8), where the terrain light map is the
//    world's baked lamp "stamp" (wide diffuse circles). uv = (worldXZ - chunkCenter) / 256 + 0.5.
//  - Lot grass: drawn by the lot terrain passes. Its light pass (modulate2x) adds tex2D(lotLightMap, uv) * c3.x (s1). The
//    lot light map is solved on the CPU (FUN_006be020): street lamps fall off with the squared distance from the lamp head,
//    so they arrive very faint. The two formulas meet at the lot border.
//  - The lot light-pass vertex shader already outputs the terrain light map uv in TEXCOORD1 and gets the chunk center in
//    c15 (xz).
// Fix: when the game draws that exact lot light pass, draw it with a copy of the shader that also samples the terrain light
// map of the same chunk (recorded from the world chunk draws: s8 texture, key = world translation c8.w / c10.w) and uses
// max(lot light, terrain light). Both sides of the border then show the same street-lamp light.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "lot_light_bridge.h"
#include "half_float.h"
#include "terrain_bake_rule.h"
#include "rt_outdoor_lamps.h"
#include "game_addresses.h"
#include "game_version.h"
#include "transition_watch_native.h"
#include "shader_ids.h"
#include "roof_ps_hlsl.h"
#include "water_lamps_hlsl.h"
#include "roof_snow_lamps_hlsl.h"
#include "wall_lamp_table.h"
#include "floor_atlas_table.h"
#include "shader_patches.h"
#include "sun_shadows.h"
#include "mesh_occlusion.h"
#include "mesh_budget_policy.h"
#include "stair_set.h"
#include "dev_switches.h"
#include "foliage_canopy.h"
#include "foliage_vertex_lamps.h"
#include "lot_lighting_motion.h"
#include "memory_patch.h"
#include "hook_guard.h"
#include <tuple>
#include <array>
#include <wrl/client.h>
#include "lightmap_smooth.h"
#include "terrain_chunk_relight.h"
#include "terrain_stamps.h"
#include "room_map_padding.h"
#include "level_light_share.h"
#include "ground_lamp_shadow.h"
#include "ground_shade_gpu.h"
#include "ground_shade_hlsl.h"
#include "fence_cutout.h"
#include "ground_light_gate.h"
#include "unlit_rooms.h"
#include "light_probe.h"
#include "rig_tracker.h"
#include "room_light_queue.h"
#include "object_light_bridge.h"
#include "night_lighting.h"
#include "frame_classes.h"
#include "lamp_mark_filter.h"
#include "atrium_hold.h"
#include "recorder.h"
#include "depth_share.h"
#include "render_callbacks.h"
#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"
#include "shader_cache.h"
#include "frame_profiler.h"
#include "drag_lite.h"
#include "gpu_room_lamps.h"
#include "outdoor_delta.h"
#include "tester_toggles.h"
#include "perf_toggles.h"
#include "build_flavor.h"
#include "apex_paths.h"
#include "apex_log.h"
#include "apex_version.h"
#include "apex_memory.h"
#include <windows.h>
#include <d3dcommon.h>
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

constexpr const char* kHookName = "LotLightBridge";

// The bridge's own state changes around a draw it replaces go straight to the device below Apex's detours
// (D3D9Hooks::CallOriginal*, 2026-09-29): before, each one re-entered Apex's own chains (15-25 dispatches per replaced
// object draw) where the only callbacks were the bridge's own Set*Shader tracking, which skips them (g_inOwnCall), and the
// Frame Profiler's state-call counts. The device state they set is the same; hooks of other mods that sit below Apex in
// the Detours chain still see them. The replaced draw itself is still re-issued through the device (its observers:
// Post-scene and Picture trigger counts, Light Probe, Frame Capture, Frame Profiler). SetSamplerState / SetRenderState are
// not hooked by the registry: plain device calls.
inline void SetPs(IDirect3DDevice9* d, IDirect3DPixelShader9* s) { D3D9Hooks::CallOriginalSetPixelShader(d, s); }
inline void SetVs(IDirect3DDevice9* d, IDirect3DVertexShader9* s) { D3D9Hooks::CallOriginalSetVertexShader(d, s); }
inline void SetTex(IDirect3DDevice9* d, DWORD stage, IDirect3DBaseTexture9* t) { D3D9Hooks::CallOriginalSetTexture(d, stage, t); }
inline void SetPsConst(IDirect3DDevice9* d, UINT reg, const float* c, UINT n) { D3D9Hooks::CallOriginalSetPixelShaderConstantF(d, reg, c, n); }
inline void SetVsConst(IDirect3DDevice9* d, UINT reg, const float* c, UINT n) { D3D9Hooks::CallOriginalSetVertexShaderConstantF(d, reg, c, n); }

// Binds `tex` to sampler s with linear filtering and clamp for one draw; restores everything afterwards.
// Only what differs is set, and only that is restored (2026-09-29): the state before and after the draw, and during it,
// is the same as with the six unconditional sets and restores (a state already at its value is left alone).
struct SamplerBind {
    IDirect3DDevice9* dev;
    DWORD s;
    IDirect3DBaseTexture9* old = nullptr;
    bool texSet = false;
    DWORD st[6] = {};
    uint8_t changed = 0; // bit i: kStates[i] was set
    static constexpr D3DSAMPLERSTATETYPE kStates[6] = {D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_SRGBTEXTURE};
    SamplerBind(IDirect3DDevice9* d, DWORD sampler, IDirect3DBaseTexture9* tex, DWORD mip = D3DTEXF_LINEAR, DWORD filter = D3DTEXF_LINEAR) : dev(d), s(sampler) {
        D3D9Hooks::GetBoundTexture(dev, s, &old);
        for (int i = 0; i < 6; i++) dev->GetSamplerState(s, kStates[i], &st[i]);
        const DWORD v[6] = {D3DTADDRESS_CLAMP, D3DTADDRESS_CLAMP, filter, filter, mip, FALSE};
        if (old != tex) {
            SetTex(dev, s, tex);
            texSet = true;
        }
        for (int i = 0; i < 6; i++)
            if (st[i] != v[i]) {
                dev->SetSamplerState(s, kStates[i], v[i]);
                changed |= static_cast<uint8_t>(1u << i);
            }
    }
    ~SamplerBind() {
        for (int i = 5; i >= 0; i--)
            if (changed & (1u << i)) dev->SetSamplerState(s, kStates[i], st[i]);
        if (texSet) SetTex(dev, s, old);
        if (old) old->Release();
    }
    SamplerBind(const SamplerBind&) = delete;
    SamplerBind& operator=(const SamplerBind&) = delete;
};
// (RtOutdoorLamps::IndoorRoomsOf) the outside walls' and floors' copies' rooms (ShaderPatches IndoorPick rooms): the UV map and
// the rooms' own maps point sampled at sampler .. + 4, their ambients at reg .. + 3; restores them as they were
struct IndoorRoomsBind {
    IDirect3DDevice9* dev;
    UINT reg;
    float old[16] = {};
    std::optional<SamplerBind> s[5];
    IndoorRoomsBind(IDirect3DDevice9* d, int sampler, int r, const RtOutdoorLamps::IndoorRooms& in) : dev(d), reg(static_cast<UINT>(r)) {
        dev->GetPixelShaderConstantF(reg, old, 4);
        float amb[16];
        for (int k = 0; k < 4; k++) std::memcpy(amb + 4 * k, in.amb[k], sizeof in.amb[k]);
        SetPsConst(dev, reg, amb, 4);
        s[0].emplace(dev, static_cast<DWORD>(sampler), in.uv, D3DTEXF_NONE, D3DTEXF_POINT);
        for (int k = 0; k < 4; k++) s[k + 1].emplace(dev, static_cast<DWORD>(sampler + 1 + k), in.map[k], D3DTEXF_NONE, D3DTEXF_POINT);
    }
    ~IndoorRoomsBind() { SetPsConst(dev, reg, old, 4); }
    IndoorRoomsBind(const IndoorRoomsBind&) = delete;
    IndoorRoomsBind& operator=(const IndoorRoomsBind&) = delete;
};
// (draw cost) The pixel shader constants a fix sets for one draw and puts back after it (Add each, then Set before the draw,
// Restore after it), read, set and put back as one run of registers, as ShaderConstantPair::Block does for two: the registers
// of the run between them are written back as read, so during and after the draw the device holds the same values as with
// one call per constant. A run longer than kRows, or whose read fails, takes one call per constant, as before. The values
// are read at Set.
class PsConstRun {
public:
    static constexpr UINT kRows = 40; // the run, and the constants added in all
    explicit PsConstRun(IDirect3DDevice9* dev) : dev_(dev) {}
    PsConstRun(const PsConstRun&) = delete;
    PsConstRun& operator=(const PsConstRun&) = delete;
    void Add(UINT reg, const float* values, UINT n) {
        slot_[n_++] = {reg, n, values};
        first_ = std::min(first_, reg), end_ = std::max(end_, reg + n);
    }
    void Set() {
        const UINT count = end_ - first_;
        run_ = count <= kRows && SUCCEEDED(dev_->GetPixelShaderConstantF(first_, &old_[0][0], count));
        if (run_) {
            float now[kRows][4];
            std::memcpy(now, old_, count * sizeof now[0]);
            for (int i = 0; i < n_; i++) std::memcpy(now[slot_[i].reg - first_], slot_[i].values, slot_[i].n * sizeof now[0]);
            SetPsConst(dev_, first_, &now[0][0], count);
            return;
        }
        for (UINT i = 0, at = 0; i < static_cast<UINT>(n_); at += slot_[i].n, i++) { // (a failed read leaves zeros, as before)
            std::memset(old_[at], 0, slot_[i].n * sizeof old_[0]);
            dev_->GetPixelShaderConstantF(slot_[i].reg, old_[at], slot_[i].n);
            SetPsConst(dev_, slot_[i].reg, slot_[i].values, slot_[i].n);
        }
    }
    void Restore() const {
        if (run_) {
            SetPsConst(dev_, first_, &old_[0][0], end_ - first_);
            return;
        }
        for (UINT i = 0, at = 0; i < static_cast<UINT>(n_); at += slot_[i].n, i++) SetPsConst(dev_, slot_[i].reg, old_[at], slot_[i].n);
    }

private:
    struct Slot {
        UINT reg, n;
        const float* values;
    };
    IDirect3DDevice9* dev_;
    Slot slot_[5] = {};
    int n_ = 0;
    UINT first_ = ~0u, end_ = 0;
    bool run_ = false;
    float old_[kRows][4] = {};
};

//
// Soft lot edges (28/09, research\borda2 + borda3): the lot map saturates at 1.0 within ~2.5 m of a street lamp while
// the terrain stamp outside the lot peaks at ~0.7-0.9, so a lamp near a lot edge left a step at the edge. Within the
// band c30.x = 1/band metres of the lot rectangle, the lamp term blends from max(lot, terrain) to the terrain term, which
// is exactly what the world grass shows on the other side. Lot-local position = affine map of the terrain uv (c28, c29,
// built on the CPU from VS c14/c15 and the lot matrix VS c8/c10); lot size W x D (tiles = metres) from room 0 of the
// lot (+0xC0/+0xC4). c30 = (0, 1) turns it off (w = 1 everywhere): unmatched lot or option off.
//   c28 = (dLx/du, dLx/dv, Lx0, W)   c29 = (dLz/du, dLz/dv, Lz0, D)   c30 = (1/band, bias, 0, 0)
// c31.x = "Lot lamps" brightness on the lot's own light map (night-weighted; 1 = the game). c31.y = 0 (12/10: before full
// night c3.x itself is set to ground gain x LampDay(night), TerrainLightingPolicy::LotPass, so it is no longer needed).
// (2.15.3) c34.x = 1 while "Indoor light adds to the ground" is active (LevelLightShare::IndoorLightOnGroundActive), else 0.
// The lot map's alpha a then holds E, the luminance of the light lit rooms send onto the texel through their openings
// (level_light_share SolveGroundTexel; 1 = a roofless room's own floor). Its share of the map, s = sat(a / lum(map)), is
// taken out of max(lot, terrain) and the walls' shade and added after them: ex = lm s,
//   lamps = lerp(terrain, max(lm - ex, terrain tw), w) M + ex w,  tw = sat((1 - a) 255) (0 only at a = 1: the map alone).
// ex comes after the lamp scale c3.x, so the daylight curve fades it like every lamp. With c34.x = 0: a = 0, s = 0, tw = 1,
// exactly the pass of before.
// The outdoor scale (RtOutdoorLamps::ScaleOf, s4): with Instant lamp lighting the lot map is a relit copy whose texels past 1
// were divided by their largest channel (the hue kept); c35.x = kScaleLog2 multiplies them back by 2^(c35.x s4.r), so the
// ground under a strong lamp shows its light instead of the cut at 1 (F7 of a courtyard beside a green sconce: the map flat
// at 1 out to 4.6 m, the room behind its glass door lit as brightly). c35.x = 0 (no scale: Classic, another lot, a device
// with one render target): the pass of before. The soft lot edge blends it to the terrain over its band as before.
// The walls' shade (the mask's alpha, 4 texels a metre, bilinear) is soft over a texel at a wall's foot: right behind a
// screen wall its sconce lit the texel straddling the wall at 0.3 to 0.5 (F7 of a lattice wall: a green strip along the
// foot behind it, "the light passes under the floor"). Within 1 that is the pass of before; the part past 1 (up to 7
// times more) takes the shade to the 4th power, so it shows only where the shade lets the lamp through whole.
const char* kReplacementHlsl = R"(
float4 c0 : register(c0);
float4 c1 : register(c1);
float4 c2 : register(c2);
float4 c3 : register(c3);
float4 c4 : register(c4);
#ifdef WET
float4 c5 : register(c5);
float4 c6 : register(c6);
#endif
#ifdef TERM
float4 c7 : register(c7);
float4 c8 : register(c8);
float4 cTermUv : register(c36);
sampler2D sTerm : register(s15);
#endif
float4 cLotX : register(c28);
float4 cLotZ : register(c29);
float4 cEdge : register(c30);
float4 cLotGain : register(c31);
float4 cMaskX : register(c32);
float4 cMaskZ : register(c33);
float4 cExit : register(c34);
float4 cScale : register(c35);
samplerCUBE sSky : register(s0);
sampler2D sLot : register(s1);
sampler2D sTerrain : register(s2);
sampler2D sMask : register(s3);
sampler2D sScale : register(s4);
sampler2D sShadow : register(s5);
struct PSIn {
    float4 shadowPos : TEXCOORD2;
    float3 normal : TEXCOORD4;
    float2 lotUv : TEXCOORD5;
    float3 terrainUv : TEXCOORD1;
};
float4 main(PSIn i) : COLOR0 {
    float4 p = float4(i.shadowPos.xy - 0.5 * c2.y, i.shadowPos.zw);
    float4 s;
    s.y = tex2Dproj(sShadow, p + c2.yzww).x;
    s.z = tex2Dproj(sShadow, p + c2.zyww).x;
    s.x = tex2Dproj(sShadow, p).x;
    s.w = tex2Dproj(sShadow, p + c2.yyww).x;
    float avg = dot(s, 0.25);
    float2 d = i.shadowPos.xy - 0.5;
    float edge = saturate(max(abs(d.x), abs(d.y)) * 8 - 3);
    float sun = lerp(avg, 1, edge) * saturate(dot(i.normal, c1.xyz));
    float3 uv1 = float3(i.terrainUv.xy, 1);
    // the terrain light stays outside the lot's rooms (a walled yard with grass): 1 outside, 0 inside, soft at the walls;
    // alpha: the share of the nearby outdoor lamps that reaches the texel past the outside walls (1 with no wall between)
    float4 maskTex = tex2D(sMask, float2(dot(uv1, cMaskX.xyz), dot(uv1, cMaskZ.xyz)));
    float mask = maskTex.r;
    float3 terrain = tex2D(sTerrain, i.terrainUv.xy).rgb * (c3.x + cLotGain.y) * mask;
    float2 lp = float2(dot(uv1, cLotX.xyz), dot(uv1, cLotZ.xyz)); // lot-local metres
    float2 e = min(lp, float2(cLotX.w, cLotZ.w) - lp);             // distance to the nearer edge on each axis
    float w = saturate(min(e.x, e.y) * cEdge.x + cEdge.y);
    w = w * w * (3 - 2 * w);
    // The studied VS maps local xz as (xz * 63/64 + 1/4) * VS c12.
    // Undo that contraction for the CPU floor map, per axis (cEdge.zw: a lot map need not be square); zero z/w retains
    // unsupported VS mapping.
    float2 lotUv = i.lotUv * (1 + cLotGain.z) + cEdge.zw;
    float4 lot = tex2D(sLot, lotUv);
    float k = exp2(tex2D(sScale, lotUv).r * cScale.x);
    float3 lm = lot.rgb * cLotGain.x * c3.x;
    float a = lot.a * cExit.x;
    float share = saturate(a / max(k * dot(lot.rgb, float3(0.2126, 0.7152, 0.0722)), 1.0 / 255));
    float3 ex = k * lm * share; // (the indoor light E is absolute: its share of the whole sum)
    float3 own = lm * (1 - share);
    float shade2 = maskTex.a * maskTex.a;
    float3 lamps = lerp(terrain, max(own, terrain * saturate((1 - a) * 255)), w) * maskTex.a + ex * w + (k - 1) * own * w * shade2 * shade2;
    float3 col = sun * c0.rgb + lamps;
#ifdef TERM
    // kLotLightTermPs's own term on the game's terrain uv (c36 undoes the atlas mapping), faded to 0 over the soft edge
    // band like the lot map, so it leaves no step at the lot border
    col += tex2D(sTerm, (i.terrainUv.xy * cTermUv.xy + cTermUv.zw) * c7.xy + c7.zw).rgb * c8.x * w;
#endif
    col = texCUBE(sSky, i.normal).rgb * c4.x + col;
#ifdef WET
    col *= 1 + c5.x * (c6.x - 1); // the rain variant's wet darkening (kLotLightRainPs), with the game's c5.x / c6.x
#endif
    return float4(col * 0.5, 0);
}
)";

// Instanced outdoor objects (fences, shrubs): the vertex shader sums sun + the 3 rig lamps into TEXCOORD2 and this pixel
// shader multiplies that sum by the sun/moon shadow, so at night lamp light vanishes wherever the moon shadow falls
// (e.g. the side of a hedge or planter wall). Replacement: identical, but the shadow fades to 1 by c3.x (night level).
// SPLIT (the vertex shader is Apex's copy that writes the sun's weight to oT2.w, ShaderPatches::PatchFoliageVs): the shadow
// takes only the sun/moon share t2.w x c4.rgb (sun colour x light scale x darkness) and lamp light keeps all of its own.
const char* kObjectRigHlsl = R"(
float4 c0 : register(c0);
float4 c1 : register(c1);
float4 c3 : register(c3);
float4 c4 : register(c4);
samplerCUBE sSky : register(s0);
sampler2D sTex : register(s1);
sampler2D sShadow : register(s5);
struct PSIn {
    float4 fog : COLOR0;
    float3 t0 : TEXCOORD0;
    float4 t1 : TEXCOORD1;
#ifdef SPLIT
    float4 t2 : TEXCOORD2;
#else
    float3 t2 : TEXCOORD2;
#endif
    float4 t4 : TEXCOORD4;
    float t5 : TEXCOORD5;
};
float4 main(PSIn i) : COLOR0 {
    float4 p = float4(i.t4.xy - 0.5 * c0.y, i.t4.zw);
    float4 a = float4(p.x + c0.y, p.y + c0.z, p.z + c0.w, p.w + c0.w);
    float4 b = float4(p.x + c0.z, p.y + c0.y, p.z + c0.w, p.w + c0.w);
    float4 d = float4(p.x + c0.y, p.y + c0.y, p.z + c0.w, p.w + c0.w);
    float4 s = float4(tex2Dproj(sShadow, p).x, tex2Dproj(sShadow, a).x, tex2Dproj(sShadow, b).x, tex2Dproj(sShadow, d).x);
    float sh = lerp(dot(s, 0.25), 1, i.t5);
#ifdef SPLIT
    float3 light = (i.t2.rgb + i.t2.w * (sh - 1) * c4.rgb + texCUBE(sSky, i.t0).rgb * c1.w) * i.t1.z;
#else
    sh = lerp(sh, 1, c3.x);
    float3 light = (i.t2 * sh + texCUBE(sSky, i.t0).rgb * c1.w) * i.t1.z;
#endif
    float4 tex = tex2D(sTex, i.t1.xy);
    float3 col = lerp(tex.rgb * light, i.fog.rgb, i.fog.w);
    return float4(col, i.t1.w - tex.a);
}
)";

// The five replacement shaders are compiled at start-up on a background thread (framework/shader_cache.h), with the
// options they always had (entry "main", flags 0); the draw hooks only create the shader objects at their first use.
// Before 2026-09-28 each was compiled with D3DCompile inside the first draw that needed it: a one-time hitch on the render
// thread (research\perf2\plan.md, item 7).
ShaderCache::Id AddLotShader(const char* tag, const char* hlsl, const char* target, int priority) {
    ShaderCache::Desc d;
    d.tag = tag;
    d.source = hlsl;
    d.sourceName = "lot_light_bridge";
    d.entry = "main";
    d.target = target;
    d.flags = 0;
    d.priority = priority;
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kReplacementPsId = AddLotShader("NightLighting lot light pass", kReplacementHlsl, "ps_3_0", 0);
const ShaderCache::Id kReplacementWetPsId = [] { // the same pass for the game's rain variant (kLotLightRainPs)
    ShaderCache::Desc d;
    d.tag = "NightLighting lot light pass (rain)";
    d.source = kReplacementHlsl;
    d.sourceName = "lot_light_bridge";
    d.macros = {{"WET", "1"}};
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}();
const ShaderCache::Id kReplacementTermPsId = [] { // the same pass for kLotLightTermPs (a replaced lot light pass with one more term)
    ShaderCache::Desc d;
    d.tag = "NightLighting lot light pass (replaced by another mod)";
    d.source = kReplacementHlsl;
    d.sourceName = "lot_light_bridge";
    d.entry = "main";
    d.target = "ps_3_0";
    d.flags = 0;
    d.macros = {{"TERM", "1"}};
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}();
const ShaderCache::Id kObjectRigPsId = AddLotShader("NightLighting object rig (moon shadow)", kObjectRigHlsl, "ps_2_0", 0);
const ShaderCache::Id kObjectRigSplitPsId = [] { // the same, the shadow on the sun/moon share only (SPLIT)
    ShaderCache::Desc d;
    d.tag = "NightLighting object rig (moon shadow on the moon only)";
    d.source = kObjectRigHlsl;
    d.sourceName = "lot_light_bridge";
    d.entry = "main";
    d.target = "ps_2_0";
    d.flags = 0;
    d.macros = {{"SPLIT", "1"}};
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}();
const ShaderCache::Id kRoofPsId = AddLotShader("NightLighting roofs", kRoofHlsl, "ps_3_0", 0);
const ShaderCache::Id kWaterPsId = AddLotShader("NightLighting lake water", kWaterLampsHlsl, "ps_3_0", 0);
const ShaderCache::Id kWaterSeaPsId = [] { // the lake pass for the sea that has no reflection (kSeaNoReflPs)
    ShaderCache::Desc d;
    d.tag = "NightLighting sea water (no game reflection)";
    d.source = kWaterLampsHlsl;
    d.sourceName = "lot_light_bridge";
    d.macros = {{"SEA", "1"}};
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}();
const ShaderCache::Id kWaterWeatherPsId = [] { // the lake pass for the lake water of rain and snow (kLakeRainPs, kLakeSnowPs)
    ShaderCache::Desc d;
    d.tag = "NightLighting lake water (rain and snow)";
    d.source = kWaterLampsHlsl;
    d.sourceName = "lot_light_bridge";
    d.macros = {{"WEATHER", "1"}};
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}();
const ShaderCache::Id kRoofSnowPsId = AddLotShader("NightLighting snowy roofs", kRoofSnowLampsHlsl, "ps_3_0", 1);

enum class PsClass : uint8_t { Unknown, Other, WorldCandidate, WorldMultiLight, WorldCompact, LotLight, ObjectRig, Roof, Lake, Sea, LakeWeather, LotLightSnow, LotLightSnowCut, LotLightMelt, RoofSnow, WallGain, FloorAtlas };

std::atomic<bool> g_enabled{false};
bool g_hooksRegistered = false;
bool g_inOwnCall = false;
IDirect3DPixelShader9* g_curPs = nullptr;
PsClass g_curClass = PsClass::Other;
std::unordered_map<IDirect3DPixelShader9*, PsClass> g_classCache;
std::unordered_set<IDirect3DPixelShader9*> g_basisPs; // pixel shaders that read the room basis maps (RoomMapPadding)
bool g_curPsBasis = false;
// Classify's answers per pixel shader in one entry (14/10: TrackPs made two hash lookups per shader change), with the
// samplers the shader declares and the one where DrawIndoorObject last found its room light map. Render thread.
struct PsFacts {
    PsClass cls = PsClass::Other;
    bool basis = false;
    bool roomMap = false;  // reads a room light map (Smooth light maps, g_roomMapPs)
    uint16_t declared = 0; // bit s = sampler s declared (0: not read)
    int8_t lastLm = -1;    // DrawIndoorObject: the sampler of the room light map at the last draw that found one
    bool ps3 = false;      // ps_3_0 (PatchIndoorBasis patches nothing else: DrawIndoorObject skips its sampler scan)
    int8_t floorMap = -1;  // (2.17.1) OnDrawFurniture: the sampler where a floor map of a known story was last found
    uint32_t floorScanAt = 0; // (2.17.1) the frame of its last scan that found none
};
std::unordered_map<IDirect3DPixelShader9*, PsFacts> g_psFacts;
// (2.15.3) 32 recent shaders' entries (pointers into g_psFacts / g_vsInfo: stable until Shutdown clears the maps, and these)
ShaderLookupCache<PsFacts*> g_psFactsFront;
PsFacts* g_curFacts = nullptr; // g_curPs's entry (null for no shader)
bool g_curFactsKnown = false;  // g_curFacts follows g_curPs (TrackPs with PerfToggles::NightLightingPsFacts on)
// RigTracker::CurrentMode for the draw being handled (14/10: read 2-3 times a draw, each under SEH). Valid while
// g_drawRigValid (set around Night Lighting's draw callback); elsewhere RigMode reads it directly.
int g_drawRig = -1;
bool g_drawRigValid = false, g_drawRigRead = false;
inline int RigMode() {
    if (!g_drawRigValid || !PerfToggles::RigModeOncePerDraw.load(std::memory_order_relaxed)) return RigTracker::CurrentMode();
    if (!g_drawRigRead) g_drawRig = RigTracker::CurrentMode(), g_drawRigRead = true;
    return g_drawRig;
}
struct DrawRigScope { // around one draw callback of Night Lighting (not nested: its re-issued draws skip the callback)
    DrawRigScope() { g_drawRigValid = true, g_drawRigRead = false; }
    ~DrawRigScope() { g_drawRigValid = false, g_drawRigRead = false; }
};
std::unordered_set<IDirect3DPixelShader9*> g_roomMapPs; // room-lit pixel shaders (ShaderPatches::IsRoomMapPs): Smooth light maps
bool g_curPsRoomMap = false;
// Declared samplers of each WorldCandidate PS, narrowed to proven lamp-RGB
// samplers when that pattern is known. Alpha-only weather masks are not lamp maps.
// RecordWorldChunk looks for the chunk light map only there: a texture left bound in a sampler the shader never reads
// (e.g. the neighbour chunk's map in s8 while a 3-layer chunk reads s7) was taken as this chunk's map, depending on the
// draw order, i.e. on the camera; the road, fence and lot grass fixes then used a map without the lamps (a gameplay
// video: those fixes switching off and on together as the camera moved). g_chunkStraySkipped counts the declared-sampler
// textures skipped because they already are the map of another chunk.
std::unordered_map<IDirect3DPixelShader9*, uint16_t> g_worldSamplers;
std::unordered_map<IDirect3DPixelShader9*, DWORD> g_worldMapSampler; // where each terrain PS was last seen reading its chunk map
std::string g_terrainWhy; // (light capture) why the current terrain-like draw was left to the game
std::atomic<int> g_chunkStraySkipped{0};
IDirect3DPixelShader9* g_replacementPs = nullptr;
IDirect3DPixelShader9* g_replacementWetPs = nullptr;            // kReplacementWetPsId, for the rain lot light pass
std::unordered_set<IDirect3DPixelShader9*> g_wetLotPs;          // game shaders classified LotLight that are kLotLightRainPs
IDirect3DPixelShader9* g_replacementTermPs = nullptr;           // kReplacementTermPsId, for kLotLightTermPs
std::unordered_set<IDirect3DPixelShader9*> g_termLotPs;         // shaders classified LotLight that are kLotLightTermPs
IDirect3DPixelShader9* g_objectPs = nullptr;
bool g_objectCompileTried = false;
IDirect3DPixelShader9* g_objectSplitPs = nullptr; // kObjectRigHlsl with SPLIT
bool g_objectSplitTried = false;
// The foliage draw in progress binds Apex's vertex shader copy that writes the sun's weight to oT2.w: its sun colour and
// light scale constants (FoliageVs::sunConst / lightScale), else -1 (render thread, set around OnDrawInner)
int g_foliageSunConst = -1, g_foliageLightScale = -1;
std::atomic<bool> g_objectFix{false};
std::atomic<float> g_night{0.0f};
// (2.15.1) the light manager's level in its steps of 0.2: the rigs' reach law (ObjectReachLawScale) re-gathers every rig when
// its scale moves, so it keeps the game's five steps at dusk instead of following smooth dusk (about 70 re-gathers)
std::atomic<float> g_rigNight{0.0f};
// the sky's level, for what follows the daylight: g_night, the lamp terms', stays up after the sky turned at dawn, and the moon-shadow
// shaders or the terrain's daylight range on it would take that much of the day's sun away
std::atomic<float> g_skyNight{0.0f};

// ---- Lamp brightness on the ground ("Ground brightness", "Roads and sidewalks"): the game's lamp scale cK.x of a light
// map term (lamp light only: the terrain map rgb, the lot map, max(map, atlas) of floors and roads) times the gain for
// one draw, restored afterwards. Weighted by the night level: by day the lot maps also hold the window light. ----
std::atomic<float> g_groundGain{1.0f}, g_roadGain{1.0f}; // road = a factor on top of the ground gain
std::atomic<float> g_lotMapGain{1.0f};                   // "Lot lamps": the lot light map in the lot pass (kReplacementHlsl c31.x)
std::atomic<int> g_groundGainDraws{0};
float NightWeighted(float gain) { return 1.0f + (gain - 1.0f) * g_night.load(std::memory_order_relaxed); }
float GroundGain() { return NightWeighted(g_groundGain.load(std::memory_order_relaxed)); }
float RoadGain() { return NightWeighted(g_groundGain.load(std::memory_order_relaxed) * g_roadGain.load(std::memory_order_relaxed)); }
float LotMapGain() { return NightWeighted(g_lotMapGain.load(std::memory_order_relaxed)); }
// Roads and outdoor floors keep the game's own lamp factor (cK.x x the gain) and take the daytime curve on top of it (12/10):
// x LampDay(night), exactly 1 at night, so the previous night value stays bit for bit
float RoadDayGain() { return RoadGain() * TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); }
float FloorDayGain() { return GroundGain() * TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); }
struct ConstGain {
    IDirect3DDevice9* dev;
    int k = -1;
    float old[4] = {};
    ConstGain(IDirect3DDevice9* d, int reg, float gain) : dev(d) {
        if (reg < 0 || gain == 1.0f || FAILED(dev->GetPixelShaderConstantF(static_cast<UINT>(reg), old, 1))) return;
        const float c[4] = {old[0] * gain, old[1], old[2], old[3]};
        SetPsConst(dev, static_cast<UINT>(reg), c, 1);
        k = reg;
        ApexUtil::CountOne(g_groundGainDraws);
    }
    ~ConstGain() {
        if (k >= 0) SetPsConst(dev, static_cast<UINT>(k), old, 1);
    }
    ConstGain(const ConstGain&) = delete;
    ConstGain& operator=(const ConstGain&) = delete;
};
// cK.x = value for one draw (on = false: nothing), restored afterwards
struct ConstX {
    IDirect3DDevice9* dev;
    int k = -1;
    float old[4] = {};
    ConstX(IDirect3DDevice9* d, int reg, bool on, float value) : dev(d) {
        if (!on || reg < 0 || !ApexMath::IsFinite(value) || FAILED(dev->GetPixelShaderConstantF(static_cast<UINT>(reg), old, 1)) || old[0] == value) return;
        const float c[4] = {value, old[1], old[2], old[3]};
        SetPsConst(dev, static_cast<UINT>(reg), c, 1);
        k = reg;
        ApexUtil::CountOne(g_groundGainDraws);
    }
    ~ConstX() {
        if (k >= 0) SetPsConst(dev, static_cast<UINT>(k), old, 1);
    }
    ConstX(const ConstX&) = delete;
    ConstX& operator=(const ConstX&) = delete;
};

struct TerrainConst {
    IDirect3DDevice9* dev;
    int k = -1;
    float old[4]{};
    TerrainConst(IDirect3DDevice9* d, int reg, bool squared) : dev(d) {
        if (g_night.load(std::memory_order_relaxed) == 1.0f && g_groundGain.load(std::memory_order_relaxed) == 1.0f) return;
        if (reg < 0 || FAILED(dev->GetPixelShaderConstantF(reg, old, 1))) return;
        const float value = TerrainLightingPolicy::LampScale(old[0], g_night.load(std::memory_order_relaxed),
                                                            g_groundGain.load(std::memory_order_relaxed), squared);
        if (value == old[0] || !ApexMath::IsFinite(value)) return;
        const float c[4] = {value, old[1], old[2], old[3]};
        if (SUCCEEDED(D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, reg, c, 1))) {
            k = reg;
            ApexUtil::CountOne(g_groundGainDraws);
        }
    }
    ~TerrainConst() { if (k >= 0) SetPsConst(dev, k, old, 1); }
};

std::atomic<int> g_objectDrawn{0};
bool g_compileTried = false;
bool g_wetCompileTried = false;
bool g_termCompileTried = false;
std::string g_status = "Off";

struct ChunkTex {
    IDirect3DBaseTexture9* tex = nullptr; // AddRef'd
    bool rebuilt = false;                 // tex is the chunk's rebuilt map +0xD8 (ChunkRelight::RebuiltLightMapMatch)
    uint32_t checkedFrame = 0;            // the frame and texture of the last check of another map drawn for this chunk
    const void* checkedTex = nullptr;
    DWORD sampler = 0;                    // (developer log) where the draw that recorded it found it, and its pixel shader
    const void* ps = nullptr;
};
std::map<std::pair<int, int>, ChunkTex> g_chunks; // key: chunk center (x, z) rounded
std::unordered_map<IDirect3DBaseTexture9*, std::pair<int, int>> g_chunkOfTexture; // each registered map -> its chunk
std::atomic<int> g_worldSeen{0}, g_lotDrawn{0}, g_lotMissing{0};

std::pair<int, int> Key(float x, float z) { return {static_cast<int>(std::lround(x)), static_cast<int>(std::lround(z))}; }

// The smoothed version of a chunk light map when it is ready (lightmap_smooth.cpp), else the game's own.
IDirect3DBaseTexture9* ChunkTexture(const std::pair<int, int>& key, IDirect3DBaseTexture9* original) {
    if (IDirect3DTexture9* s = LightmapSmooth::Find(key)) return s;
    return original;
}

bool Near(float a, float b) { return ApexMath::Fabs(a - b) < 1e-5f; }

// ---- Soft lot edges: the rectangle of every loaded lot, for the lot pass feather (kReplacementHlsl c28..c30). ----
// Walk (render thread, Present): *(0x011D1860)+0x1C0 = lightMgr; +0xD4 light update tree (buckets +0x58, count +0x5C,
// node +8 tracker, next +0x10); tracker+0x6A0 + level*0x1A4 = tree level, whose +0 is the story's manager; manager
// +0x90/+0x94 lot id, room hash +0x234 / +0x238 (node: +0 room id, +0x10 room, +0x80 next). Room 0:
//  - +0xF8 -> 4x4 lot->world matrix, row vectors: translation m[12], m[14]; the lot pass VS has the same matrix in
//    c8 = (m0, m4, m8, m12), c10 = (m2, m6, m10, m14) (LightDiag "matriz[+0xF8]" of lot 09080020A1D28860 = VS c8/c10
//    of the lot pass in research\borda3, rotation and translation);
//  - +0xC0 / +0xC4 = tile extent (x, z) of the room. For room 0 the rebuild FUN_006a2740 copies them from the manager's
//    tile grid size +0x264 / +0x268 (the room-id grid +0x260 bounds-checked with them everywhere, and "LotSizeParameters"
//    = size / 64 in FUN_006a4c10), FUN_0069efc0 walks tiles [0, C0) x [0, C4), and FUN_006c6ab0 gathers world lights
//    at the lot centre (C0 / 2, 0, C4 / 2) through +0xF8. So the lot covers lot-local [0, C0] x [0, C4] metres.
struct LotRect {
    float tx, tz;         // lot origin (world x, z)
    float m0, m8;         // first row of the rotation (VS c8.x, c8.z) for the match
    float w, d;           // size in metres along lot-local x and z
    uint32_t lotLo, lotHi;
    float m2 = 0, m10 = 1;  // the rotation's other terms (world.z = m2 lx + m10 lz + tz; VS c10.x, c10.z)
    float ty = 0;           // the lot's origin height (m13): its ground for the lamp shade (GroundShadow)
    float base = 0;         // the lot base (its story's manager +0xD4, world y): the ground low lamps are measured from
};
std::vector<LotRect> g_lotRects;
std::atomic<bool> g_softEdges{true};
constexpr float kEdgeBand = 3.0f; // metres of feather inside the lot edge
std::atomic<int> g_edgeMatched{0}, g_edgeUnmatched{0};
bool g_lotRectMiss = false; // a lot pass found no rectangle: refresh the table at the next Present
int g_lotRectFrame = 0;
LotRect g_lastEdgeRect{};        // the last lot the feather was applied to (status line)
bool g_haveLastEdgeRect = false;
// Render-thread visibility, from the verified lot-pass matrix. Registration
// elsewhere in the world is not evidence that a lot is visible to the player.
std::atomic<DWORD> g_lotDrawTick{0}; // (14/10: atomic, NativeWallScale reads it from any thread)
std::unordered_map<uint64_t, DWORD> g_lotDrawSeen;
std::unordered_set<uint64_t> g_lotArrivals;
bool VisibleLot(uint64_t lot) {
    const auto it = g_lotDrawSeen.find(lot);
    return it != g_lotDrawSeen.end() && g_lotDrawTick - it->second < 500;
}
void NoteLotDraw(uint64_t lot) {
    const auto [it, first] = g_lotDrawSeen.try_emplace(lot, g_lotDrawTick);
    if (first || g_lotDrawTick - it->second >= 2000) {
        g_lotArrivals.insert(lot);
        LotLightBridge::RequestLampEditRefresh();
    }
    it->second = g_lotDrawTick;
}

// Story order: level 0 first (the terrain story, which draws the lot ground); every story has the same matrix and size.
constexpr int kLotLevels[] = {0, 1, 2, 3, 4, 5, 6, 7, -1, -2, -3, -4};

// SEH only (no C++ objects): fills out[0..max), returns the count or -1 on a fault / no world.
int ReadLotRects(LotRect* out, int max) {
    int n = 0;
    const uintptr_t rootPtr = GameAddr::Get(GameAddr::Id::RootPtr); // 0x011D1860 on Steam, found by signature elsewhere
    if (!rootPtr) return -1;
    __try {
        const uintptr_t root = *reinterpret_cast<const uintptr_t*>(rootPtr);
        const uintptr_t lightMgr = root ? *reinterpret_cast<const uintptr_t*>(root + 0x1C0) : 0;
        if (!lightMgr) return -1;
        const uintptr_t tree = *reinterpret_cast<const uintptr_t*>(lightMgr + 0xD4);
        if (!tree) return -1;
        const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(tree + 0x58);
        const uint32_t bucketCount = *reinterpret_cast<const uint32_t*>(tree + 0x5C);
        if (!buckets || !bucketCount || bucketCount >= (1u << 20)) return -1;
        const uintptr_t endNode = *reinterpret_cast<const uintptr_t*>(buckets + bucketCount * 4);
        uintptr_t slot = buckets;
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(slot);
        int guard = 0;
        while (node == 0 && guard++ < (1 << 20)) node = *reinterpret_cast<const uintptr_t*>(slot += 4);
        guard = 0;
        while (node && node != endNode && guard++ < 100000 && n < max) {
            const uintptr_t tracker = *reinterpret_cast<const uintptr_t*>(node + 8);
            for (int li = 0; tracker && li < 12; li++) {
                const uintptr_t mgr = *reinterpret_cast<const uintptr_t*>(tracker + 0x6A0 + static_cast<intptr_t>(kLotLevels[li]) * 0x1A4);
                if (!mgr || *reinterpret_cast<const uintptr_t*>(mgr) != lightMgr) continue;
                const uintptr_t rb = *reinterpret_cast<const uintptr_t*>(mgr + 0x234);
                const uint32_t rc = *reinterpret_cast<const uint32_t*>(mgr + 0x238);
                uintptr_t room0 = 0;
                for (uint32_t b = 0; rb && rc < 100000 && b < rc && !room0; b++) {
                    int g2 = 0;
                    for (uintptr_t rn = *reinterpret_cast<const uintptr_t*>(rb + b * 4); rn && g2++ < 10000; rn = *reinterpret_cast<const uintptr_t*>(rn + 0x80))
                        if (*reinterpret_cast<const int*>(rn) == 0) {
                            room0 = *reinterpret_cast<const uintptr_t*>(rn + 0x10);
                            break;
                        }
                }
                if (!room0) continue;
                const uint32_t w = *reinterpret_cast<const uint32_t*>(room0 + 0xC0), d = *reinterpret_cast<const uint32_t*>(room0 + 0xC4);
                const float* m = *reinterpret_cast<const float* const*>(room0 + 0xF8);
                if (!m || w == 0 || d == 0 || w > 256 || d > 256) continue; // room not rebuilt yet, or not a lot grid
                LotRect& r = out[n];
                r.tx = m[12];
                r.tz = m[14];
                r.m0 = m[0];
                r.m8 = m[8];
                r.w = static_cast<float>(w);
                r.d = static_cast<float>(d);
                r.lotLo = *reinterpret_cast<const uint32_t*>(mgr + 0x90);
                r.lotHi = *reinterpret_cast<const uint32_t*>(mgr + 0x94);
                r.m2 = m[2];
                r.m10 = m[10];
                r.ty = m[13];
                r.base = *reinterpret_cast<const float*>(mgr + 0xD4);
                if (!ApexMath::IsFinite(r.base)) r.base = r.ty;
                if (ApexMath::IsFinite(r.tx) && ApexMath::IsFinite(r.tz) && ApexMath::IsFinite(r.m0) && ApexMath::IsFinite(r.m8) && ApexMath::IsFinite(r.m2) && ApexMath::IsFinite(r.m10) && ApexMath::IsFinite(r.ty)) n++;
                break; // one story per lot is enough
            }
            node = *reinterpret_cast<const uintptr_t*>(node + 0x10);
            int g3 = 0;
            while (node == 0 && g3++ < (1 << 20)) node = *reinterpret_cast<const uintptr_t*>(slot += 4);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return n;
}

// (2.15.3) moved whenever g_lotRects is written: FindFloorLot's and FindLotAt's last answers (render thread)
uint32_t g_lotRectsGen = 1;
// every lot's base as last read since the world change: LotGroundY for a lot that left the light tree (a lot out of
// Detailed View, whose lamps the LOD hold keeps in the bake, is still lifted from its own ground)
std::unordered_map<uint64_t, float> g_lotBase;
void RefreshLotRects() {
    static LotRect buf[1024];
    const int n = ReadLotRects(buf, 1024);
    g_lotRectsGen++;
    if (n < 0) {
        g_lotRects.clear();
        return;
    }
    g_lotRects.assign(buf, buf + n);
    for (const LotRect& r : g_lotRects) g_lotBase[static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo] = r.base;
}

// The rectangle of the lot the current lot pass draws, matched by its matrix (VS c8, c10). nullptr = unknown lot.
const LotRect* FindLotRect(const float c8[4], const float c10[4]) {
    for (const LotRect& r : g_lotRects)
        if (ApexMath::Fabs(r.tx - c8[3]) < 0.05f && ApexMath::Fabs(r.tz - c10[3]) < 0.05f && ApexMath::Fabs(r.m0 - c8[0]) < 2e-3f && ApexMath::Fabs(r.m8 - c8[2]) < 2e-3f) return &r;
    return nullptr;
}

// PS c28..c30 of kReplacementHlsl. k = the VS c14 the draw runs with (terrain uv = (world.xz - c15.xz) * k.xy + k.zw),
// c15 = chunk centre, c8 / c10 = lot matrix rows (world.x = c8.x lx + c8.z lz + c8.w, world.z = c10.x lx + c10.z lz +
// c10.w). Inverts both into lot-local = A * uv + b (double precision on the CPU; the shader only does two dot products).
bool LotEdgeConstants(const float k[4], const float c15[4], const float c8[4], const float c10[4], const LotRect* r, float out[12]) {
    const float off[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0}; // w = 1 everywhere: the plain max()
    std::memcpy(out, off, sizeof(off));
    if (!r || !g_softEdges.load(std::memory_order_relaxed)) return false;
    const double a = c8[0], b = c8[2], c = c10[0], d = c10[2];
    const double det = a * d - b * c;
    if (ApexMath::Fabs(det) < 1e-4 || ApexMath::Fabs(k[0]) < 1e-9f || ApexMath::Fabs(k[1]) < 1e-9f) return false;
    const double sx = 1.0 / k[0], sz = 1.0 / k[1];
    const double ox = c15[0] - k[2] * sx - c8[3]; // world.x - tx = uv.x * sx + ox
    const double oz = c15[2] - k[3] * sz - c10[3];
    out[0] = static_cast<float>(d * sx / det);
    out[1] = static_cast<float>(-b * sz / det);
    out[2] = static_cast<float>((d * ox - b * oz) / det);
    out[3] = r->w;
    out[4] = static_cast<float>(-c * sx / det);
    out[5] = static_cast<float>(a * sz / det);
    out[6] = static_cast<float>((-c * ox + a * oz) / det);
    out[7] = r->d;
    out[8] = 1.0f / kEdgeBand;
    out[9] = 0.0f;
    return true;
}

// ---- Room mask (the ground light went inside a room): the terrain light (world atlas, lamp stamps with
// no wall occlusion) reached the grass inside a walled room with no floor and no roof. Per lot, a texture of its rooms
// (LevelLightShare::LotGroundMask, 4 texels a metre, bilinear: soft at the walls) multiplies the terrain term of the lot
// light pass (and the snowy passes); 1 outside, 0 inside. Checked again every 500 ms per lot (walls placed or removed).
// A draw with no known lot binds a white 1 x 1 texture: the pass as before.
// Lamp shade on the lot ground (13/10: a free-standing wall next to a garden post left the grass behind it fully lit; the
// atlas is the terrain stamp, baked with no occluder, docs engine/terrain-and-light-bake.md). The same texture carries, in
// alpha, the share of the nearby outdoor lamps' stamp that reaches each texel past the outside walls (GroundShadow, 4
// texels a metre on the room mask's grid; 255 inside the rooms, whose own lamps light them). The lot pass multiplies its
// whole lamp term by it (the atlas, the lot map and the soft edge's target); the snowy passes their max(lot map, atlas).
// Built a slice at a time on the render thread (ShadeTick, on a worker thread since 15/10) from copies: the outside walls (the copy
// "Buildings block light on objects" tests) and the bake lamp snapshot; built again only when the walls' or slabs' copy,
// the lot's nearby lamps (place, about 20% of light, in or out of the bake) or the lot's place changed, at most every 2 s.
// A lot's shade over the world grass (15/10): the share per texel and the lamps' stamp weight it is a share of, so the lots
// over one texel combine as sum M w / sum w (the lowest of them darkened a lamp's light past a gap with a neighbour's shade
// of other lamps)
using ExtData = GroundShadow::ExtData; // (2.15.3: ground_lamp_shadow.h, with the chunk build)
// (2.15.3, developer log) A lot's shade from the check that saw its inputs change to its mask shown: when it was seen, its build
// sent, its result taken, its chunks' texels uploaded with it (GetTickCount), its build's time and its chunks
struct LotShadeTiming {
    DWORD seen = 0, sent = 0, taken = 0, applied = 0;
    double buildMs = 0.0;
    int chunks = 0;
    uint64_t lot = 0;
    int live = 0; // moving lamps in its total only (ShadeLamps)
    bool gpu = false; // built on the GPU (buildMs: the render thread's time for it)
};
struct LotMask {
    IDirect3DTexture9* tex = nullptr;
    uint64_t sig = 0;
    DWORD checked = 0, shadeChecked = 0;
    uint32_t fenceGenSeen = 0;      // g_fenceSetGen at its last shade check
    int w = 0, h = 0;               // texels of the room mask
    std::vector<uint8_t> room;      // the room mask (255 outside rooms)
    std::vector<uint8_t> shade;     // the lamp shade (empty: none yet, 255 everywhere)
    uint64_t shadeKey = 0;          // the inputs the shade shown was made from (set when a build is applied)
    uint64_t queuedKey = 0;         // the inputs of the build queued or running for it (0 = none)
    DWORD shadeAt = 0;              // when the last build for this lot was queued
    double gpuMs = 0;               // the render thread's time for its last GPU build (a costly one does not follow a drag every frame)
    LotRect rect{};                 // its rectangle at its last shade check (a worker result taken during a drag hold, HoldLotResult)
    DWORD lastUse = 0;              // when a draw last asked for its texture (the cache drops the oldest, EvictLotMasks)
    bool dirty = false;             // room or shade changed: the texture is made again at the next draw
    // (15/10) the shade on the grid it was built on: the lot and the world grass around it its lamps reach (ShadeGrid), for
    // the world terrain pass (ChunkShadeTexture); empty when nothing there is shaded
    GroundShadow::Grid extGrid;
    std::shared_ptr<const ExtData> ext;
    float ex0 = 0, ez0 = 0, ex1 = 0, ez1 = 0; // its world box
    DWORD changeSeen = 0;  // (2.15.3, developer log) the check that saw its inputs change (WantShade)
    LotShadeTiming timing; // (developer log) the shade applied, logged when its mask is made (MakeMaskTexture)
    // The GPU path (GroundShadeGpu, ShadeGpuFrame): its shade over the ext grid as a texture the chunk passes read (DEFAULT when
    // built on the GPU, extGpu: no CPU copy then; MANAGED when a CPU build's ext was uploaded), the lot's texels on that grid
    // from (ox, oz), whether it shades any texel (an occlusion query's answer; -1 not known yet), the mask a render target
    IDirect3DTexture9* extTex = nullptr;
    bool extGpu = false, texGpu = false;
    int ox = 0, oz = 0;
    int extShades = -1;
    IDirect3DQuery9* shadesQuery = nullptr;
    bool gpuRefused = false;   // its inputs passed the shader's bounds: built on the CPU until its occluders change (refusedKey)
    bool refusalLogged = false; // (its first refusal logged)
    uint64_t refusedKey = 0;   // ShadeKey's occluder key it was refused with (walls, patches, crowns, grid; 0: recorded at its next check)
    bool moving = false;       // its last key had a lamp moving (checked every frame while a drag is engaged, GPU only)
    uint32_t shadeFrame = 0;   // the frame of its last shade check
};
template <class T> void ReleaseCom(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
// The lot's shade over the world grass dropped (its CPU copy, its texture and query)
void DropExt(LotMask& m) {
    m.ext.reset();
    ReleaseCom(m.extTex);
    ReleaseCom(m.shadesQuery);
    m.extGpu = false;
    m.extShades = -1;
}
void ReleaseLotMask(LotMask& m) {
    ReleaseCom(m.tex);
    DropExt(m);
    m.texGpu = false;
}
std::unordered_map<uint64_t, LotMask> g_lotMasks;
IDirect3DTexture9* g_whiteMask = nullptr;
std::atomic<long> g_maskBuilds{0}, g_maskWhite{0};
// The texture: A8R8G8B8, rgb = the room mask, a = the lamp shade (1 x 1 white when no lot)
IDirect3DTexture9* WhiteMask(IDirect3DDevice9* dev) {
    if (!g_whiteMask && SUCCEEDED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_whiteMask, nullptr))) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(g_whiteMask->LockRect(0, &lr, nullptr, 0))) {
            *static_cast<DWORD*>(lr.pBits) = 0xFFFFFFFFu;
            g_whiteMask->UnlockRect(0);
        }
    }
    return g_whiteMask;
}

// (2.15.3) Off: a floor cannot tell story 0's map from a higher story's, and above story 0 the floor map's alpha is the walls'
// mask (1 outside them). A porch deck 0.75 m over the ground passed the ground gate, read that 1 as indoor light and dropped
// the atlas texel by texel (an F8: square steps of light on a porch). Story 0's floors keep the plain patch; the lot and snow
// passes (story 0 only) add the indoor light
constexpr bool kFloorIndoorLight = false;
constexpr DWORD kShadeMinEveryMs = 250; // (2.15.3: 2000, then 750; a build takes 1-30 ms on the worker, log)
constexpr DWORD kShadeCheckMs = 100;    // a lot's shade inputs looked at this often while they change (LotMaskTexture)
// The last shade check that saw a Classic drag hold (DragLite::ClassicHolding; 0 none): until kStillMs after it the worker's
// lots take no lamp as moving (ShadeLamps), so the hold's end builds the walls' shade at once, not a total-only one first
DWORD g_classicHeldAt = 0;
// A lot the GPU path refused stays on the worker while its occluders are the same (lamp places left out: a drag that moves
// its lamps does not try the GPU again each step); refusedKey 0 takes this occluder key
bool RefusalHolds(uint64_t& refusedKey, uint64_t occ) {
    if (!refusedKey) refusedKey = occ;
    if (occ == refusedKey) return true;
    refusedKey = 0;
    return false;
}
// (GPU) What ShadeKey gathered for a lot's key, built by ShadeGpuLot as is (no second gather; the mask matches its key)
struct GpuShadeInputs {
    std::vector<GroundShadow::Lamp> lamps, others;
    size_t live = 0;
    GroundShadow::Grid grid;
    int ox = 0, oz = 0;
    std::vector<GroundShadow::Wall> walls;
    std::vector<WallOpenings::Patch> patches;
    std::vector<Canopy::Ellipsoid> crowns;
};
struct ShadeWant {
    uint64_t lot = 0, key = 0;
    LotRect rect{};
    int w = 0, h = 0;
    size_t live = 0; // moving lamps in its key (ShadeLamps)
    bool gpu = false; // its key is the GPU path's (a moving lamp tested at its place now): built by ShadeGpuFrame
    std::shared_ptr<GpuShadeInputs> in; // (GPU) the inputs its key was made from
};
// (GPU) The lots' shades and the chunks are made on the GPU this frame (ShadeGpuFrame); the worker builds only the lots
// whose inputs pass the shader's bounds
bool g_gpuMode = false;
int g_shadeTimingLogs = 0; // (developer log) "Lamp shade on lot ground: ... shown" lines in this recording (MakeMaskTexture)
std::vector<ShadeWant> g_shadeQueue; // render thread; one entry per lot
std::atomic<long> g_shadeBuilt{0}, g_shadeDropped{0};
long long g_shadeTests = 0, g_shadeThrough = 0; // texel tests; of them crossing a wall with patches (openings, lower cells) and keeping light
int g_shadeLastPatches = 0, g_shadeLastFences = 0;
double g_shadeLastMs = 0.0, g_shadeMaxMs = 0.0;
int g_shadeLastLamps = 0, g_shadeLastWalls = 0;
float g_shadeLastMin = 1.0f;
bool g_shadeOn = true;

// ---- The builds run on a worker thread (15/10: they ran 1 ms a frame on the render thread, so a lot's shade took up to a
// couple of seconds to show and every frame paid for it). A lot's shade (GroundShadow::ShadeJob) and a chunk's texture
// (its mips) are made there from copies; the render thread only makes the inputs, uploads and applies. One thread, tasks
// in order; results carry the epoch they were asked in (ReleaseLotMasks starts a new one, older results are dropped).
// (2.15.3) A chunk's task goes before the lots' tasks waiting: a lot's new shade is held until its chunks come back
// (LotPending).
using ExtSrc = GroundShadow::ExtSrc;
void CrownsIn(float x0, float z0, float x1, float z1, std::vector<Canopy::Ellipsoid>& out); // canopy_ground_shadow (below)
struct ShadeTask {
    bool chunk = false;
    uint32_t epoch = 0;
    // a lot
    uint64_t lot = 0, key = 0;
    int w = 0, h = 0, ox = 0, oz = 0;
    DWORD sent = 0; // (developer log) when it was sent
    int live = 0;   // (developer log) moving lamps among others
    GroundShadow::Grid grid;
    std::vector<GroundShadow::Lamp> lamps, others; // others: in the shade's total only (ShadeLamps)
    std::vector<GroundShadow::Wall> walls;
    std::vector<WallOpenings::Patch> patches;
    std::vector<Canopy::Ellipsoid> crowns; // tree and bush crowns (canopy_ground_shadow)
    // a chunk (2.15.3: gen, group, box, old)
    std::pair<int, int> chunkKey{};
    std::vector<ExtSrc> srcs;                 // by lot
    uint32_t gen = 0;                         // the chunk's build it is (ChunkShade::gen)
    uint64_t group = 0;                       // the lot whose held shade it is made with (LotPending), 0 = none
    GroundShadow::TexRect box;                // its level-0 texels made again (ChunkUpdate); empty: the whole chunk
    std::vector<std::vector<uint8_t>> old;    // the texture's texels around box (ReadChunkTexels)
    int oldShaded = 0;
};
struct ShadeResult {
    bool chunk = false;
    uint32_t epoch = 0;
    uint64_t lot = 0, key = 0;
    int w = 0, h = 0, ox = 0, oz = 0;
    DWORD sent = 0;
    int live = 0;
    GroundShadow::Grid grid;
    std::vector<uint8_t> res;
    std::vector<float> den;
    double ms = 0.0;
    long long tests = 0, through = 0;
    std::pair<int, int> chunkKey{};
    uint32_t gen = 0;
    uint64_t group = 0;
    bool failed = false;
    GroundShadow::ChunkTexture tex; // no levels: no lot shades the chunk
};
constexpr int kChunkShadeTexels = GroundShadow::kChunkTexels;
constexpr float kChunkSize = GroundShadow::kChunkSize;
// Worker: the chunk's texels over its changed box and the mips over them (ChunkUpdate), or the whole chunk (ChunkFull):
// the same bytes either way (tools/ground_shade_test)
void BuildChunkMips(const ShadeTask& t, ShadeResult& r) {
    const float wx0 = t.chunkKey.first - kChunkSize * 0.5f, wz0 = t.chunkKey.second - kChunkSize * 0.5f;
    if (!t.box.Empty() && GroundShadow::ChunkUpdate(t.srcs, wx0, wz0, t.box, t.old, t.oldShaded, r.tex)) return;
    GroundShadow::ChunkFull(t.srcs, wx0, wz0, r.tex);
}
class ShadeWorker {
public:
    // (no join at unload: Shutdown stops it; a thread left at process exit is ended by the system)
    ~ShadeWorker() {
        if (th_.joinable()) th_.detach();
    }
    // first: before the lots' tasks waiting (after the chunks' tasks already there)
    void Submit(ShadeTask&& t, bool first = false) {
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (first)
                in_.insert(std::find_if(in_.begin(), in_.end(), [](const ShadeTask& q) { return !q.chunk; }), std::move(t));
            else
                in_.push_back(std::move(t));
        }
        Start();
        cv_.notify_one();
    }
    // render thread: the finished results
    std::vector<ShadeResult> Take() {
        std::lock_guard<std::mutex> lk(mx_);
        std::vector<ShadeResult> r;
        r.swap(out_);
        return r;
    }
    size_t Pending() {
        std::lock_guard<std::mutex> lk(mx_);
        return in_.size() + busy_;
    }
    void Stop() {
        {
            std::lock_guard<std::mutex> lk(mx_);
            stop_ = true;
            in_.clear();
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
        std::lock_guard<std::mutex> lk(mx_);
        stop_ = false;
        out_.clear();
        busy_ = 0;
    }

private:
    void Start() {
        if (th_.joinable()) return;
        th_ = std::thread([this] { Run(); });
        SetThreadPriority(th_.native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
    }
    void Run() {
        for (;;) {
            ShadeTask t;
            {
                std::unique_lock<std::mutex> lk(mx_);
                cv_.wait(lk, [this] { return stop_ || !in_.empty(); });
                if (stop_) return;
                t = std::move(in_.front());
                in_.pop_front();
                busy_ = 1;
            }
            ShadeResult r;
            r.chunk = t.chunk;
            r.epoch = t.epoch;
            LARGE_INTEGER f, t0, t1;
            QueryPerformanceFrequency(&f);
            QueryPerformanceCounter(&t0);
            try {
                if (t.chunk) {
                    r.chunkKey = t.chunkKey;
                    r.gen = t.gen;
                    r.group = t.group;
                    BuildChunkMips(t, r);
                } else {
                    r.lot = t.lot, r.key = t.key, r.w = t.w, r.h = t.h, r.ox = t.ox, r.oz = t.oz, r.grid = t.grid, r.sent = t.sent, r.live = t.live;
                    GroundShadow::ShadeJob job;
                    job.Init(t.grid, std::move(t.lamps), std::move(t.walls), std::move(t.patches), std::move(t.crowns), std::move(t.others));
                    job.Step([this] { return !stop_; });
                    r.res = job.Result();
                    r.den = job.StampWeight();
                    r.tests = job.Tests();
                    r.through = job.Through();
                }
            } catch (...) {
                r.res.clear();
                r.tex = {};
                r.failed = true;
            }
            QueryPerformanceCounter(&t1);
            r.ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
            std::lock_guard<std::mutex> lk(mx_);
            busy_ = 0;
            if (!stop_) out_.push_back(std::move(r));
        }
    }
    std::thread th_;
    std::mutex mx_;
    std::condition_variable cv_;
    std::deque<ShadeTask> in_;
    std::vector<ShadeResult> out_;
    size_t busy_ = 0;
    std::atomic<bool> stop_{false};
};
ShadeWorker g_shadeWorker;
uint32_t g_shadeEpoch = 1;
int g_lotsInFlight = 0;

// ---- The shade on the world grass around lots (15/10). The world terrain pass lights the grass outside lots with the
// terrain map (its bake lamps, lot lamps among them, with no wall), so a wall's shadow stopped at the lot's edge. One
// texture per terrain chunk (L8, 4 texels a metre, 1024 x 1024 over the chunk's 256 m, full mips) holds the lowest of the
// lots' shades over it (LotMask::ext, 255 where none); it shares the chunk light map's uv (uv = (world xz - centre) / 256 +
// 0.5, RecordWorldChunk), and the patched terrain shader multiplies the lamp light by it (ShaderPatches::PatchTerrainShade).
// A chunk is made again on the worker when a lot's shade over it changed; it keeps its texture until the new one is ready.
// (2.15.3) Only the texels over what changed are made again and uploaded (each level's rect locked), from the texture's own
// texels around them (ReadChunkTexels): a lot's change sent 1.4 MB a chunk, now about 160 KB for a 40 m lot. Its builds carry
// a generation: a result older than the chunk's last build sent is dropped, the box it made being in the newer one.
struct WorldBox {
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    bool Empty() const { return !(x1 >= x0 && z1 >= z0); }
    void Add(float ax0, float az0, float ax1, float az1) { x0 = std::min(x0, ax0), z0 = std::min(z0, az0), x1 = std::max(x1, ax1), z1 = std::max(z1, az1); }
    void Add(const WorldBox& b) {
        if (!b.Empty()) Add(b.x0, b.z0, b.x1, b.z1);
    }
};
struct ChunkShade {
    IDirect3DTexture9* tex = nullptr;
    bool dirty = true;
    bool building = false;
    bool full = true;   // (2.15.3) its texels are not known (a new entry): the next build makes the whole chunk
    WorldBox changed;   // what changed over it since its last build was sent
    WorldBox flight;    // what its builds in flight make again (the last one sent covers the others)
    uint32_t gen = 0;   // its last build sent
    int shaded = 0;     // tex's level-0 texels under 255
};
std::map<std::pair<int, int>, ChunkShade> g_chunkShades; // key: chunk centre (x, z), as g_chunks
std::atomic<long> g_chunkShadeBuilds{0};
double g_chunkShadeLastMs = 0.0;
long long g_chunkShadeLastBytes = 0;
std::vector<ShadeResult> g_chunkReady; // finished chunk builds with no held lot shade, uploaded one a frame (ShadeApply)
// (2.15.3) A lot's new shade held until the chunks under its old and new shade are made with it, then shown with them in
// the same frame (ShadeApply): the lot showed it a chunk round trip before the world grass beside it, a seam where the
// shade crossed the lot's edge. Its old shade stays until then. One lot at a time; the next lots' results wait in turn.
struct LotPending {
    bool active = false;
    uint64_t lot = 0, key = 0;
    int w = 0, h = 0;
    std::vector<uint8_t> shade; // the lot's part (empty: 255 everywhere)
    float lo = 1.0f;
    GroundShadow::Grid grid;
    std::shared_ptr<const ExtData> ext; // the whole grid, when it shades the world grass
    WorldBox box;                       // ext's world box
    std::vector<std::pair<int, int>> chunks;
    std::vector<ShadeResult> ready; // their results, applied together
    DWORD at = 0;
    DWORD seen = 0, sent = 0, arrived = 0; // (developer log)
    double buildMs = 0.0;
    int live = 0;
};
LotPending g_pend;
std::vector<ShadeResult> g_lotResults; // lots' results waiting for the held one
constexpr DWORD kHoldMaxMs = 3000; // a held shade is shown after this even with a chunk missing (made again after)
void ReleaseChunkShades() {
    for (auto& [k, c] : g_chunkShades)
        if (c.tex) c.tex->Release();
    g_chunkShades.clear();
    g_chunkReady.clear();
    g_pend = {};
}
void ReleaseLotMasks() {
    for (auto& [lot, m] : g_lotMasks) ReleaseLotMask(m);
    g_lotMasks.clear();
    ReleaseChunkShades();
    g_lotResults.clear();
    if (g_whiteMask) g_whiteMask->Release();
    g_whiteMask = nullptr;
    g_shadeQueue.clear();
    g_shadeEpoch++; // the builds in flight are dropped when they come back
    g_lotsInFlight = 0;
}
// The chunks over a world box
template <class F> void ForChunksOver(float x0, float z0, float x1, float z1, F f) {
    if (!(x1 >= x0) || !(z1 >= z0) || x1 - x0 > 4096.0f || z1 - z0 > 4096.0f) return;
    const int i0 = static_cast<int>(ApexMath::Floor(x0 / kChunkSize)), i1 = static_cast<int>(ApexMath::Floor(x1 / kChunkSize));
    const int j0 = static_cast<int>(ApexMath::Floor(z0 / kChunkSize)), j1 = static_cast<int>(ApexMath::Floor(z1 / kChunkSize));
    for (int i = i0; i <= i1; i++)
        for (int j = j0; j <= j1; j++) f(std::pair<int, int>{i * 256 + 128, j * 256 + 128});
}
// The chunks over a world box are made again at their next draw (over that box)
void MarkChunkShades(float x0, float z0, float x1, float z1) {
    ForChunksOver(x0, z0, x1, z1, [&](const std::pair<int, int>& key) {
        ChunkShade& c = g_chunkShades[key];
        c.dirty = true;
        c.changed.Add(x0, z0, x1, z1);
    });
}
void MarkLotChunkShades(const LotMask& m) {
    if (m.ext || m.extTex) MarkChunkShades(m.ex0, m.ez0, m.ex1, m.ez1);
}
// (2.15.3) The chunk's builds in flight dropped: what they make is made again at its next draw
void ForgetChunkBuilds(ChunkShade& c) {
    if (!c.building) return;
    c.gen++;
    c.changed.Add(c.flight);
    c.flight = {};
    c.building = false;
    c.dirty = true;
}
// The texture's texels over BlockRect(box, l) of every level but the last (D3DLOCK_READONLY: the managed copy); false when
// a level could not be read
bool ReadChunkTexels(IDirect3DTexture9* tex, const GroundShadow::TexRect& box, std::vector<std::vector<uint8_t>>& old) {
    old.assign(GroundShadow::kChunkLevels - 1, {});
    if (tex->GetLevelCount() < static_cast<DWORD>(GroundShadow::kChunkLevels)) return false;
    for (int l = 0; l < GroundShadow::kChunkLevels - 1; l++) {
        const GroundShadow::TexRect b = GroundShadow::BlockRect(box, l);
        RECT rc{b.i0, b.j0, b.i1 + 1, b.j1 + 1};
        D3DLOCKED_RECT lr;
        if (FAILED(tex->LockRect(l, &lr, &rc, D3DLOCK_READONLY)) || !lr.pBits) return false;
        old[l].resize(b.Size());
        for (int j = 0; j < b.H(); j++) std::memcpy(&old[l][static_cast<size_t>(j) * b.W()], static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(j) * lr.Pitch, b.W());
        tex->UnlockRect(l);
    }
    return true;
}
// A chunk's build sent to the worker, before the lots' builds: its texels over what changed and what its builds in flight
// make (which are dropped then: older), or the whole chunk when its texels are not known. The lots over it in lot order;
// group: the lot whose held shade it takes instead of the one shown (LotPending)
void SendChunk(const std::pair<int, int>& key, ChunkShade& c, uint64_t group) {
    ShadeTask t;
    t.chunk = true;
    t.epoch = g_shadeEpoch;
    t.chunkKey = key;
    t.group = group;
    WorldBox box = c.changed;
    box.Add(c.flight);
    c.changed = {};
    c.flight = box;
    c.dirty = false;
    c.building = true;
    t.gen = ++c.gen;
    const float wx0 = key.first - kChunkSize * 0.5f, wz0 = key.second - kChunkSize * 0.5f;
    for (const auto& [lot, m] : g_lotMasks) {
        const bool held = group && g_pend.active && lot == group;
        const std::shared_ptr<const ExtData>& ext = held ? g_pend.ext : m.ext;
        const WorldBox b = held ? g_pend.box : WorldBox{m.ex0, m.ez0, m.ex1, m.ez1};
        if (ext && !(b.x1 < wx0 || b.z1 < wz0 || b.x0 > wx0 + kChunkSize || b.z0 > wz0 + kChunkSize))
            t.srcs.push_back(ExtSrc{held ? g_pend.grid : m.extGrid, ext, b.x0, b.z0, b.x1, b.z1, lot});
    }
    std::sort(t.srcs.begin(), t.srcs.end(), [](const ExtSrc& a, const ExtSrc& b) { return a.lot < b.lot; });
    if (!c.full && c.tex && !box.Empty()) {
        t.box = GroundShadow::ChunkRectOf(wx0, wz0, box.x0, box.z0, box.x1, box.z1);
        t.oldShaded = c.shaded;
        if (t.box.Empty() || !ReadChunkTexels(c.tex, t.box, t.old)) t.box = {}, t.old.clear(); // (the whole chunk)
    }
    g_shadeWorker.Submit(std::move(t), true);
}
// The chunk's shade texture, or null where no lot shades it (the terrain draw is then left as it was). A changed chunk is
// sent to the worker; its texture (or none) stays until the new one is uploaded (ShadeApply).
void ShadeApply(IDirect3DDevice9* dev);
extern uint32_t g_roomMapFrame;  // (below: OnPresent counts frames)
uint32_t g_terrainDrawFrame = 0; // the frame a world terrain chunk was last drawn (the world is on screen: FenceGroupsGone)
IDirect3DTexture9* ChunkShadeTexture(IDirect3DDevice9* dev, const std::pair<int, int>& key) {
    g_terrainDrawFrame = g_roomMapFrame;
    if (!g_shadeOn) return nullptr;
    ShadeApply(dev);
    const auto it = g_chunkShades.find(key);
    if (it == g_chunkShades.end()) return nullptr;
    ChunkShade& c = it->second;
    if (c.dirty && !c.building && !g_gpuMode) SendChunk(key, c, 0); // (GPU: made at the next frame's first reader, ShadeGpuFrame)
    return c.tex;
}
// Render thread: a chunk's new texels into its texture, each level's changed rect locked (the whole level when it is all
// new); no levels: its texture goes. A result older than the chunk's last build sent is dropped.
void ApplyChunkResult(IDirect3DDevice9* dev, ShadeResult& r) {
    const auto it = g_chunkShades.find(r.chunkKey);
    if (it == g_chunkShades.end() || r.gen != it->second.gen) return;
    ChunkShade& c = it->second;
    c.building = false;
    c.flight = {};
    g_chunkShadeLastMs = r.ms;
    g_chunkShadeBuilds.fetch_add(1, std::memory_order_relaxed);
    const GroundShadow::ChunkTexture& x = r.tex;
    bool ok = !r.failed && x.levels.size() == static_cast<size_t>(GroundShadow::kChunkLevels) && x.rects.size() == x.levels.size();
    if (ok && !c.tex) // a new texture: only from the whole chunk
        ok = x.rects[0].Size() == static_cast<size_t>(kChunkShadeTexels) * kChunkShadeTexels &&
             SUCCEEDED(dev->CreateTexture(kChunkShadeTexels, kChunkShadeTexels, 0, 0, D3DFMT_L8, D3DPOOL_MANAGED, &c.tex, nullptr));
    if (ok && c.tex->GetLevelCount() < static_cast<DWORD>(GroundShadow::kChunkLevels)) ok = false;
    long long bytes = 0;
    for (int l = 0; ok && l < GroundShadow::kChunkLevels; l++) {
        const GroundShadow::TexRect& b = x.rects[l];
        const int n = kChunkShadeTexels >> l;
        RECT rc{b.i0, b.j0, b.i1 + 1, b.j1 + 1};
        D3DLOCKED_RECT lr;
        if (b.Empty() || b.i0 < 0 || b.j0 < 0 || b.i1 >= n || b.j1 >= n || x.levels[l].size() != b.Size() ||
            FAILED(c.tex->LockRect(l, &lr, b.Size() == static_cast<size_t>(n) * n ? nullptr : &rc, 0))) {
            ok = false;
            break;
        }
        for (int j = 0; j < b.H(); j++) std::memcpy(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(j) * lr.Pitch, &x.levels[l][static_cast<size_t>(j) * b.W()], b.W());
        c.tex->UnlockRect(l);
        bytes += static_cast<long long>(b.Size());
    }
    g_chunkShadeLastBytes = bytes;
    if (ok) {
        c.shaded = x.shaded;
        c.full = false;
        return;
    }
    // no lot shades it any more, or the upload failed (its texels are not known then: the next build makes the whole chunk)
    if (c.tex) c.tex->Release();
    c.tex = nullptr;
    c.shaded = 0;
    c.full = r.failed || !x.levels.empty();
    if (!c.dirty) g_chunkShades.erase(it);
}

// The lot's world box (its rectangle through the lot matrix)
void LotBox(const LotRect& r, float& x0, float& z0, float& x1, float& z1) {
    x0 = z0 = 1e30f;
    x1 = z1 = -1e30f;
    const float lx[4] = {0, r.w, 0, r.w}, lz[4] = {0, 0, r.d, r.d};
    for (int c = 0; c < 4; c++) {
        const float x = r.m0 * lx[c] + r.m8 * lz[c] + r.tx, z = r.m2 * lx[c] + r.m10 * lz[c] + r.tz;
        x0 = std::min(x0, x), x1 = std::max(x1, x), z0 = std::min(z0, z), z1 = std::max(z1, z);
    }
}
// The lamps of the bake snapshot that can shade this lot's ground (in the bake now, their rect over the lot's box), the
// strongest kMaxLamps by their stamp weight at the box's nearest point
// others (2.15.3): the bake lamps whose stamp covers the shade grid's margin (kShadeMargin) but are not tested against the
// walls (past kMaxLamps, or over the margin only), at most kMaxOtherLamps, strongest first: their light stays in the shade's
// total (GroundShadow::ShadeJob::Init)
constexpr size_t kMaxOtherLamps = 96;
constexpr float kShadeMargin = 24.0f; // m
// A lot lamp's place and light rect now, while the light is still that lot's lamp of that type (SEH: it may be gone)
bool LampPlaceNow(uintptr_t L, uint64_t lot, int type, float pos[3], float rect[4]) {
    __try {
        const uint64_t at = *reinterpret_cast<const uint32_t*>(L + 0xC0) | static_cast<uint64_t>(*reinterpret_cast<const uint32_t*>(L + 0xC4)) << 32;
        if (at != lot || *reinterpret_cast<const int*>(L + 0xB0) != type) return false;
        std::memcpy(pos, reinterpret_cast<const void*>(L + 0x120), 12);
        std::memcpy(rect, reinterpret_cast<const void*>(L + 0x134), 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool MovedApart(const float* a, const float* b); // (below)
// (drag) A lamp TerrainStamps draws on the GPU (NightTerrainBake::Excluded) moving now (TerrainStamps::MovedWithin, and the
// button not let go of: DragLite::LampMoving) is taken at its place now, not the list's (read every 250 ms while dragged),
// and in the total only, first of `others` (live: how many): its ground light follows it with no wall test, and a shade
// built a step late cast its walls' shadows from where it was, over the light where it is (stale wedges and dark patches).
// It is still picked with the others for the kMaxLamps cut, so the lamps tested are those at rest less the moving ones: the
// shade is never darker than at rest (more light in the total, the same light lost). Its walls' shadows come back with the
// build after the drag, at its place now until the list has it (within kMoveTol: the list's, as at rest).
// gpu (the GPU path, built in the frame its inputs change): a moving lamp stays with the lamps tested against the walls, at its
// place now, so its shadows follow it; moving: how many lamps of either list move.
std::vector<GroundShadow::Lamp> ShadeLamps(const LotRect& r, std::vector<GroundShadow::Lamp>* others = nullptr, size_t* live = nullptr, bool gpu = false,
                                           size_t* moving = nullptr) {
    float x0, z0, x1, z1;
    LotBox(r, x0, z0, x1, z1);
    struct Pick {
        float w;
        GroundShadow::Lamp L;
        bool moving;
    };
    std::vector<Pick> c, o;
    // (the drag as the hold sees it: a drag the Classic rules hold ends 400 ms after its last step, and the shade frozen until
    // then is built at rest, not once more without the lamp's walls). The worker's lots: none moving during a Classic hold and
    // until kStillMs after it (g_classicHeldAt), so the shade built when the hold ends is the walled one
    const bool heldLately = !gpu && g_classicHeldAt && static_cast<long>(GetTickCount() - g_classicHeldAt) < static_cast<long>(DragLite::kStillMs); // (signed: the stamp is now | 1)
    const bool dragging = !heldLately && DragLite::LampMoving() && DragLite::Engaged();
    for (const LotLightBridge::BakeLamp& b : LotLightBridge::CurrentBakeLamps().lamps) {
        const float* pos = b.pos;
        const float* rect = b.rect;
        float nowPos[3], nowRect[4];
        const bool stamped = b.baked && b.id && NightTerrainBake::Excluded(b.id) && LampPlaceNow(b.id, b.lot, b.type, nowPos, nowRect);
        const bool moving = stamped && dragging && TerrainStamps::MovedWithin(b.id, DragLite::kStillMs);
        if (moving || (stamped && MovedApart(b.pos, nowPos))) pos = nowPos, rect = nowRect;
        const bool overLot = !(rect[0] > x1 || rect[2] < x0 || rect[1] > z1 || rect[3] < z0);
        const bool overMargin = !(rect[0] > x1 + kShadeMargin || rect[2] < x0 - kShadeMargin || rect[1] > z1 + kShadeMargin || rect[3] < z0 - kShadeMargin);
        if (!b.baked || !(overLot || (others && overMargin))) continue;
        const float lum = b.light[0] * 0.2126f + b.light[1] * 0.7152f + b.light[2] * 0.0722f;
        GroundShadow::Lamp L{pos[0], pos[1], pos[2], 0.4f * lum};
        L.liftable = TerrainBakeRule::Liftable(b.lot != 0, b.type);
        L.rx0 = rect[0], L.rz0 = rect[1], L.rx1 = rect[2], L.rz1 = rect[3];
        if (!(L.rx1 >= L.rx0 && L.rz1 >= L.rz0)) L.rx0 = L.rz0 = -1e30f, L.rx1 = L.rz1 = 1e30f; // (no rectangle read)
        if (!(L.k > 0.0f) || !ApexMath::IsFinite(L.k) || !ApexMath::IsFinite(L.x) || !ApexMath::IsFinite(L.y) || !ApexMath::IsFinite(L.z)) continue;
        if (!overLot) { // the margin only: by its weight at its own stamp's nearest point to the lot
            const float nx = std::clamp(std::clamp(L.x, x0, x1), L.rx0, L.rx1), nz = std::clamp(std::clamp(L.z, z0, z1), L.rz0, L.rz1);
            o.push_back(Pick{GroundShadow::Weight(L, nx, r.ty, nz), L, moving});
            continue;
        }
        const float nx = std::clamp(std::clamp(L.x, x0, x1), L.rx0, L.rx1), nz = std::clamp(std::clamp(L.z, z0, z1), L.rz0, L.rz1);
        const float wgt = GroundShadow::Weight(L, nx, r.ty, nz);
        if (!(wgt >= GroundShadow::kMinWeight)) { // (release review) faint over the lot, maybe strong on the margin: in the total
            o.push_back(Pick{wgt, L, moving});
            continue;
        }
        c.push_back(Pick{wgt, L, moving});
    }
    const auto strongest = [](const Pick& a, const Pick& b) { return a.w > b.w; };
    std::stable_sort(c.begin(), c.end(), strongest);
    if (c.size() > static_cast<size_t>(GroundShadow::kMaxLamps)) {
        o.insert(o.end(), c.begin() + GroundShadow::kMaxLamps, c.end());
        c.resize(GroundShadow::kMaxLamps);
    }
    if (moving) *moving = static_cast<size_t>(std::count_if(c.begin(), c.end(), [](const Pick& p) { return p.moving; }) +
                                              std::count_if(o.begin(), o.end(), [](const Pick& p) { return p.moving; }));
    if (gpu)
        for (Pick& p : c) p.moving = false; // (tested where it is now)
    std::vector<GroundShadow::Lamp> out, first;
    out.reserve(c.size());
    for (const Pick& p : c) (p.moving ? first : out).push_back(p.L);
    if (others) {
        for (const Pick& p : o)
            if (p.moving && !gpu) first.push_back(p.L);
        if (!gpu) std::erase_if(o, [](const Pick& p) { return p.moving; });
        std::stable_sort(o.begin(), o.end(), strongest);
        if (o.size() + first.size() > kMaxOtherLamps) o.resize(kMaxOtherLamps - std::min(first.size(), kMaxOtherLamps));
        if (live) *live = first.size();
        *others = std::move(first);
        for (const Pick& p : o) others->push_back(p.L);
    }
    return out;
}
// The grid the shade is built on (15/10, F8/F7 2026-10-14 23-27: a wall's shadow stopped at the lot's edge and the lamp light
// that reaches past the lot lay over it; the world grass takes the bake lamps from the terrain map, which knows no wall): the
// lot's grid (w x h texels, 4 a metre) grown on each side as far as its lamps reach past it (GroundShadow::Reach), at most
// kShadeMargin; the lot's texels start at (ox, oz) on it, at the same texel centres
GroundShadow::Grid ShadeGrid(const LotRect& r, int w, int h, const std::vector<GroundShadow::Lamp>& lamps, int& ox, int& oz) {
    GroundShadow::Grid g;
    g.m0 = r.m0, g.m2 = r.m2, g.m8 = r.m8, g.m10 = r.m10, g.tx = r.tx, g.tz = r.tz, g.ty = r.ty;
    float lx0 = 0, lz0 = 0, lx1 = r.w, lz1 = r.d; // lot-local metres
    const double det = static_cast<double>(r.m0) * r.m10 - static_cast<double>(r.m8) * r.m2;
    if (ApexMath::Fabs(det) > 1e-6)
        for (const GroundShadow::Lamp& L : lamps) {
            const double dx = L.x - r.tx, dz = L.z - r.tz;
            const float lx = static_cast<float>((r.m10 * dx - r.m8 * dz) / det), lz = static_cast<float>((-r.m2 * dx + r.m0 * dz) / det);
            const float R = GroundShadow::Reach(L, r.ty);
            if (!ApexMath::IsFinite(lx) || !ApexMath::IsFinite(lz) || !(R > 0.0f)) continue;
            lx0 = std::min(lx0, lx - R), lz0 = std::min(lz0, lz - R), lx1 = std::max(lx1, lx + R), lz1 = std::max(lz1, lz + R);
        }
    const auto texels = [](float m) { return static_cast<int>(ApexMath::Ceil(std::clamp(m, 0.0f, kShadeMargin) * GroundShadow::kTexelsPerMetre)); };
    ox = texels(-lx0);
    oz = texels(-lz0);
    g.w = w + ox + texels(lx1 - r.w);
    g.h = h + oz + texels(lz1 - r.d);
    const float sx = -ox / GroundShadow::kTexelsPerMetre, sz = -oz / GroundShadow::kTexelsPerMetre;
    g.tx = r.tx + r.m0 * sx + r.m8 * sz;
    g.tz = r.tz + r.m2 * sx + r.m10 * sz;
    return g;
}
// A grid's world box
void GridBox(const GroundShadow::Grid& g, float& x0, float& z0, float& x1, float& z1) {
    x0 = z0 = 1e30f;
    x1 = z1 = -1e30f;
    const float W = g.w / GroundShadow::kTexelsPerMetre, H = g.h / GroundShadow::kTexelsPerMetre;
    const float lx[4] = {0, W, 0, W}, lz[4] = {0, 0, H, H};
    for (int c = 0; c < 4; c++) {
        const float x = g.m0 * lx[c] + g.m8 * lz[c] + g.tx, z = g.m2 * lx[c] + g.m10 * lz[c] + g.tz;
        x0 = std::min(x0, x), x1 = std::max(x1, x), z0 = std::min(z0, z), z1 = std::max(z1, z);
    }
}
// The box the walls that can shade the lot lie in: the lot, the ground around it the shade covers and its lamps' heads
void ShadeBox(const LotRect& r, const std::vector<GroundShadow::Lamp>& lamps, float& x0, float& z0, float& x1, float& z1) {
    LotBox(r, x0, z0, x1, z1);
    for (const GroundShadow::Lamp& L : lamps) x0 = std::min(x0, L.x), x1 = std::max(x1, L.x), z0 = std::min(z0, L.z), z1 = std::max(z1, L.z);
    int ox, oz;
    const GroundShadow::Grid g = ShadeGrid(r, static_cast<int>(std::lround(r.w * GroundShadow::kTexelsPerMetre)),
                                           static_cast<int>(std::lround(r.d * GroundShadow::kTexelsPerMetre)), lamps, ox, oz);
    float gx0, gz0, gx1, gz1;
    GridBox(g, gx0, gz0, gx1, gz1);
    x0 = std::min(x0, gx0), z0 = std::min(z0, gz0), x1 = std::max(x1, gx1), z1 = std::max(z1, gz1);
}

// ---- Garden walls and fences shade the ground too (15/10: a brick garden wall let the post's light over the grass
// behind it). They are fences for the game (FenceRenderManager), not in the outside-wall copy, and only their instanced
// draws know where they stand: each piece is an instance (POSITION1 = its place, POSITION2 = (cos, slope, sin) of its
// turn; the vertex shader's world = (px c - pz s, py + px k, px s + pz c) + place, VS_21C41B90 of F7 2026-10-13 11-50-47)
// of one mesh (POSITION0 / w). The mesh's box gives each piece a wall: along its longer side, from its base to its top, so
// a low wall casts a short shadow and a tall one a long one (ShadeJob tests the lamp over each wall's top). Posts (under
// 0.3 m both ways) and thick pieces (stairs, decks: over 0.6 m deep) are left out. Render thread (DrawInstanced notes the
// groups it draws, read again every 60 s; a group not drawn for 20 s is dropped).
struct FenceGroup {
    std::vector<GroundShadow::Wall> walls;
    float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    DWORD read = 0, seen = 0;
    uint32_t seenFrame = 0;
};
extern uint32_t g_roomMapFrame; // (below: OnPresent counts frames)
std::unordered_map<uint64_t, FenceGroup> g_fenceGroups;
std::vector<std::pair<uint64_t, DWORD>> g_fenceBirths; // new groups (key, first draw) whose replaced groups are not looked at yet
constexpr DWORD kFenceSwapMs = 300;
std::unordered_map<uint64_t, uint8_t> g_fenceBusy; // draw_reads_nowait: busy answers per fence group since its last read
// mesh boxes by buffer, range and layout (a buffer address can be reused: emptied with the lots and on a world change)
std::unordered_map<uint64_t, std::array<float, 7>> g_meshBoxes;
std::atomic<long> g_fenceGroupReads{0}, g_fenceWalls{0};
UINT g_curDipBase = 0, g_curDipMin = 0, g_curDipNum = 0; // the current DrawIndexedPrimitive's vertex range (0 vertices: DrawPrimitive)
// The fence walls in a world box
// (15/10) an 8 m grid of the fence walls, made again only when a group changed (each lot's check walked every group)
uint32_t g_fenceGen = 1, g_fenceGridGen = 0;
// The set of fence walls (FenceGridUpdate): a new generation only when the walls themselves changed, not when the same walls
// came back under other groups (the game refills its instance buffers: a profiler run rebuilt the grid and its gaps many
// times a frame, a third of the render thread's samples in its hitches, and every lot's shade every 250 ms)
uint32_t g_fenceSetGen = 1, g_fenceGridFrame = ~0u;
uint64_t g_fenceSetHash = 0;
uint32_t g_fenceGridBuilds = 0, g_fenceGapBuilds = 0; // (developer log) grids made, gap lists made
constexpr float kFenceCell = 8.0f;
std::vector<GroundShadow::Wall> g_fenceAll;
std::vector<uint64_t> g_fenceAllGroup; // each wall's group (g_fenceGroups key)
std::unordered_map<uint64_t, std::vector<uint32_t>> g_fenceCells;
uint64_t FenceCellKey(int x, int z) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(z); }
// (2.15.3) Gates. A fence gate is an object, not an instanced fence piece, so the fence line had a gap in the mask where the
// gate stands and a garden post's light passed through the closed gate onto the ground behind it (F8). The gaps between
// two fence pieces in line (kGapMin .. kGapMax apart, facing each other) are listed with the fence grid; an outdoor object
// drawn with its origin in one (DrawObjectLamp, NoteGate) fills it with a wall from the higher base to the lower top of the
// two pieces. A gate stays while its gap does: it goes only when it has not been drawn for kGateKeepMs while the fence on
// both sides was drawn in the last kGateFenceSeenMs (it was taken away; off screen it stays closed). A gap narrower than
// kGapMin (a post, pieces a few cm short) is always closed: no fence has an opening that narrow, and light came round it
// in a wedge. Render thread.
uint32_t FloatBits(float f);
struct FenceGap {
    GroundShadow::Wall w;
    float length = 0.0f;
    uint64_t key;
    uint64_t ga = 0, gb = 0; // the two pieces' groups
    uint32_t ia = 0, ib = 0; // the two pieces (g_fenceAll; their groups again when the same walls come back under others)
    bool closed = false;     // under kGapMin: always a wall
};
constexpr float kGapMin = 0.4f, kGapMax = 2.5f, kGapNarrow = 0.02f;
constexpr DWORD kGateKeepMs = 30000, kGateFenceSeenMs = 2000;
constexpr float kGateOff = 0.6f; // m: a gate's origin off its fence's line (half a tile, and a margin)
std::vector<FenceGap> g_fenceGaps;
std::unordered_map<uint64_t, std::vector<uint32_t>> g_gapCells; // every 8 m cell a gap's box (+0.5 m) touches
std::unordered_map<uint64_t, DWORD> g_gates;                     // gap key -> last tick an object was drawn in it
std::atomic<long> g_gatesFilled{0};
int g_gapLogs = 0, g_gateLogs = 0, g_gateMissLogs = 0; // developer log lines (render thread)
int FenceCell(float v) { return static_cast<int>(ApexMath::Floor(v / kFenceCell)); }
uint64_t GapKey(float ax, float az, float bx, float bz) {
    int64_t q[4] = {std::lround(ax * 20.0f), std::lround(az * 20.0f), std::lround(bx * 20.0f), std::lround(bz * 20.0f)};
    if (q[0] > q[2] || (q[0] == q[2] && q[1] > q[3])) std::swap(q[0], q[2]), std::swap(q[1], q[3]);
    uint64_t e = 1469598103934665603ull;
    for (int64_t v : q) e = (e ^ static_cast<uint64_t>(v)) * 1099511628211ull;
    return e;
}
void FenceGapsBuild() {
    g_fenceGaps.clear();
    g_gapCells.clear();
    std::unordered_set<uint64_t> seen;
    std::vector<float> lengths;
    lengths.reserve(g_fenceAll.size());
    for (const auto& w : g_fenceAll) lengths.push_back(ApexMath::Hypot(w.x1 - w.x0, w.z1 - w.z0));
    const auto end = [](const GroundShadow::Wall& w, int e, float& x, float& z) { x = e ? w.x1 : w.x0, z = e ? w.z1 : w.z0; };
    for (size_t i = 0; i < g_fenceAll.size(); i++) {
        const GroundShadow::Wall& a = g_fenceAll[i];
        const float la = lengths[i];
        if (!(la > 0.05f)) continue;
        const float ux = (a.x1 - a.x0) / la, uz = (a.z1 - a.z0) / la;
        for (int ea = 0; ea < 2; ea++) {
            float ax, az;
            end(a, ea, ax, az);
            const float ox = ea ? ux : -ux, oz = ea ? uz : -uz; // outward along the piece from this end
            float best = kGapMax;
            int bj = -1, be = 0;
            bool joined = false;
            for (int ci = FenceCell(ax) - 1; ci <= FenceCell(ax) + 1; ci++)
                for (int cj = FenceCell(az) - 1; cj <= FenceCell(az) + 1; cj++) {
                    const auto it = g_fenceCells.find(FenceCellKey(ci, cj));
                    if (it == g_fenceCells.end()) continue;
                    for (uint32_t j : it->second) {
                        if (j == i) continue;
                        const GroundShadow::Wall& b = g_fenceAll[j];
                        const float lb = lengths[j];
                        if (!(lb > 0.05f) || ApexMath::Fabs((b.x1 - b.x0) / lb * ux + (b.z1 - b.z0) / lb * uz) < 0.98f) continue;
                        // a piece goes on from this end, also over it (meshes overlap by their posts, 0.12 m): no gap. Before,
                        // only ends within kGapNarrow joined, and each overlapped end listed a gap over the next piece
                        const float along = ((ax - b.x0) * (b.x1 - b.x0) + (az - b.z0) * (b.z1 - b.z0)) / lb;
                        const float off = ApexMath::Fabs((ax - b.x0) * (b.z1 - b.z0) - (az - b.z0) * (b.x1 - b.x0)) / lb;
                        if (off < kGapNarrow && along > -kGapNarrow && along < lb + kGapNarrow && ApexMath::Fabs(b.y0 - a.y0) < 1.0f) joined = true;
                        for (int eb = 0; eb < 2; eb++) {
                            float bx, bz;
                            end(b, eb, bx, bz);
                            const float dx = bx - ax, dz = bz - az, d = ApexMath::Hypot(dx, dz);
                            if (!(d >= kGapNarrow && d < best) || (dx * ox + dz * oz) < 0.98f * d) continue; // in line, ahead of this end
                            float fx, fz;
                            end(b, 1 - eb, fx, fz);
                            if ((fx - bx) * ox + (fz - bz) * oz <= 0.0f) continue; // b goes on away from the gap
                            best = d, bj = static_cast<int>(j), be = eb;
                        }
                    }
                }
            if (bj < 0 || joined) continue;
            const GroundShadow::Wall& b = g_fenceAll[bj];
            float bx, bz;
            end(b, be, bx, bz);
            FenceGap gp;
            gp.w = {ax, az, bx, bz, std::max(a.y0, b.y0), std::min(a.y1, b.y1)};
            gp.w.pass = std::min(a.pass, b.pass); // a gate between two mesh fences is one of them
            if (!(gp.w.y1 > gp.w.y0 + 0.3f)) continue;
            gp.key = GapKey(ax, az, bx, bz);
            // each gap once, whichever end found it (it is found from both: the walls' order follows a hash map)
            if (!seen.insert(gp.key).second) continue;
            gp.ga = g_fenceAllGroup[i], gp.gb = g_fenceAllGroup[bj];
            gp.ia = i, gp.ib = static_cast<uint32_t>(bj);
            gp.closed = best < kGapMin;
            gp.length = ApexMath::Hypot(gp.w.x1 - gp.w.x0, gp.w.z1 - gp.w.z0);
            const uint32_t k = static_cast<uint32_t>(g_fenceGaps.size());
            g_fenceGaps.push_back(gp);
            for (int ci = FenceCell(std::min(ax, bx) - 0.5f); ci <= FenceCell(std::max(ax, bx) + 0.5f); ci++)
                for (int cj = FenceCell(std::min(az, bz) - 0.5f); cj <= FenceCell(std::max(az, bz) + 0.5f); cj++) g_gapCells[FenceCellKey(ci, cj)].push_back(k);
        }
    }
}
void FenceGridUpdate() {
    if (g_fenceGridGen == g_fenceGen) return;
    if (g_fenceGridFrame == g_roomMapFrame && !g_fenceAll.empty()) return; // at most once a frame: a later change waits a frame
    g_fenceGridFrame = g_roomMapFrame;
    g_fenceGridGen = g_fenceGen;
    g_fenceGridBuilds++;
    // (2.15.3) a piece held by two groups (a group made again over the same fence stays until the sweep) once: two copies of
    // a piece's end beside a gap made it look joined, and the gap and its gate were lost until the old group went.
    // The pieces in a fixed order (by place; of two holders the lower group key), so the same walls give the same grid and gaps
    // whatever groups hold them (the hash-map order flipped a gap's ends and changed the shade's key with nothing changed)
    struct Piece { uint64_t place, group; const GroundShadow::Wall* w; };
    std::vector<Piece> all;
    for (const auto& [k, g] : g_fenceGroups)
        for (const GroundShadow::Wall& w : g.walls)
            all.push_back({GapKey(w.x0, w.z0, w.x1, w.z1) ^ static_cast<uint64_t>(std::lround(w.y0 * 20.0f)) * 0x9E3779B97F4A7C15ull, k, &w});
    std::sort(all.begin(), all.end(), [](const Piece& a, const Piece& b) { return a.place != b.place ? a.place < b.place : a.group < b.group; });
    g_fenceAll.clear();
    g_fenceAllGroup.clear();
    g_fenceCells.clear();
    uint64_t hash = 1469598103934665603ull;
    for (size_t n = 0; n < all.size(); n++) {
        if (n && all[n].place == all[n - 1].place) continue;
        const GroundShadow::Wall& w = *all[n].w;
        const uint32_t i = static_cast<uint32_t>(g_fenceAll.size());
        g_fenceAll.push_back(w);
        g_fenceAllGroup.push_back(all[n].group);
        for (float v : {w.x0, w.z0, w.x1, w.z1, w.y0, w.y1, w.pass}) hash = (hash ^ FloatBits(v)) * 1099511628211ull;
        const int cx = static_cast<int>(ApexMath::Floor(0.5f * (w.x0 + w.x1) / kFenceCell)), cz = static_cast<int>(ApexMath::Floor(0.5f * (w.z0 + w.z1) / kFenceCell));
        g_fenceCells[FenceCellKey(cx, cz)].push_back(i);
    }
    if (hash == g_fenceSetHash) { // the same walls: the same gaps, with the groups that hold their pieces now
        for (FenceGap& gp : g_fenceGaps) gp.ga = g_fenceAllGroup[gp.ia], gp.gb = g_fenceAllGroup[gp.ib];
        return;
    }
    g_fenceSetHash = hash;
    g_fenceSetGen++;
    g_fenceGapBuilds++;
    FenceGapsBuild();
    if (!kPublicBuild && g_gapLogs < 12) {
        g_gapLogs++;
        std::string s = std::format("[GroundShadow] fence grid: {} fence walls, {} gaps in line", g_fenceAll.size(), g_fenceGaps.size());
        for (size_t k = 0; k < g_fenceGaps.size() && k < 12; k++) {
            const GroundShadow::Wall& w = g_fenceGaps[k].w;
            s += std::format(" | ({:.2f} {:.2f})-({:.2f} {:.2f}) y {:.2f}..{:.2f}", w.x0, w.z0, w.x1, w.z1, w.y0, w.y1);
        }
        LOG_INFO(s);
        std::string f = "[GroundShadow] fence walls:";
        for (size_t k = 0; k < g_fenceAll.size() && k < 80; k++) {
            const GroundShadow::Wall& w = g_fenceAll[k];
            f += std::format(" ({:.2f} {:.2f})-({:.2f} {:.2f}) {:.2f}..{:.2f};", w.x0, w.z0, w.x1, w.z1, w.y0, w.y1);
        }
        LOG_INFO(f);
    }
}
// An outdoor object drawn at world (x, y, z): a gate when its origin stands in a fence gap (within kGateOff of the line,
// between the two pieces' ends, between the gap's base - 1 m and its top). A gate's origin is its tile's centre, half a tile
// off the fence's line (the log: both gates of a lot 0.50 m off it); at 0.35 m they were missed, and a gap was filled only
// while some other object stood on its line, so the light came through again minutes later
bool NoteGate(float x, float y, float z) {
    FenceGridUpdate();
    if (g_fenceGaps.empty()) return false;
    const auto it = g_gapCells.find(FenceCellKey(FenceCell(x), FenceCell(z)));
    // (closed gaps need no gate)
    if (it == g_gapCells.end()) return false;
    bool closedMatch = false;
    for (uint32_t k : it->second) {
        const FenceGap& gp = g_fenceGaps[k];
        const float dx = gp.w.x1 - gp.w.x0, dz = gp.w.z1 - gp.w.z0, l = gp.length;
        const float t = ((x - gp.w.x0) * dx + (z - gp.w.z0) * dz) / l, side = ApexMath::Fabs((x - gp.w.x0) * dz - (z - gp.w.z0) * dx) / l;
        // a gate stands on the ground: an object over the line (a lamp carried across the fence's top) is none; and inside
        // an open gap, not at its ends, where the fence's posts stand (a post at a gap's end was taken for its gate)
        // (a closed gap's object only keeps the fence's lamp scale: up to the fence's top, as before)
        const float inset = gp.closed ? -0.1f : 0.2f, top = gp.closed ? gp.w.y1 : gp.w.y0 + 0.5f;
        if (t < inset || t > l - inset || side > kGateOff || y < gp.w.y0 - 1.0f || y > top) {
            if (!kPublicBuild && g_gateMissLogs < 30 && t > -1.5f && t < l + 1.5f && side < 1.5f) {
                g_gateMissLogs++;
                LOG_INFO(std::format("[GroundShadow] object at ({:.2f} {:.2f} {:.2f}) near the fence gap ({:.2f} {:.2f})-({:.2f} {:.2f}) y {:.2f}..{:.2f}: "
                                     "{:.2f} m along it of {:.2f}, {:.2f} m off its line: not a gate",
                                     x, y, z, gp.w.x0, gp.w.z0, gp.w.x1, gp.w.z1, gp.w.y0, gp.w.y1, t, l, side));
            }
            continue;
        }
        if (gp.closed) {
            closedMatch = true;
            continue; // retain the scale without skipping another gap that still needs its gate noted
        }
        // a lamp dragged through a gap is no gate: noted, it closed the opening for kGateKeepMs after the drag
        if (DragLite::Engaged() && !g_gates.count(gp.key)) continue;
        const DWORD now = GetTickCount();
        const auto [g, fresh] = g_gates.try_emplace(gp.key, now);
        if (fresh) ApexUtil::CountOne(g_gatesFilled);
        if (fresh && !kPublicBuild && g_gateLogs < 20) {
            g_gateLogs++;
            LOG_INFO(std::format("[GroundShadow] gate at ({:.2f} {:.2f} {:.2f}) fills the fence gap ({:.2f} {:.2f})-({:.2f} {:.2f}) y {:.2f}..{:.2f}", x, y, z,
                                 gp.w.x0, gp.w.z0, gp.w.x1, gp.w.z1, gp.w.y0, gp.w.y1));
        }
        else if (now - g->second > 1000) g->second = now;
        return true;
    }
    return closedMatch;
}
void FenceWallsIn(float x0, float z0, float x1, float z1, std::vector<GroundShadow::Wall>& out) {
    FenceGridUpdate();
    if (g_fenceAll.empty()) return;
    // the closed gaps in the box: the narrow ones and the gates
    const DWORD now = GetTickCount();
    const auto fenceSeen = [now](uint64_t g) {
        const auto it = g_fenceGroups.find(g);
        return it != g_fenceGroups.end() && now - it->second.seen < kGateFenceSeenMs;
    };
    for (const FenceGap& gp : g_fenceGaps) {
        const GroundShadow::Wall& w = gp.w;
        if (std::max(w.x0, w.x1) < x0 || std::min(w.x0, w.x1) > x1 || std::max(w.z0, w.z1) < z0 || std::min(w.z0, w.z1) > z1) continue;
        if (!gp.closed) {
            const auto it = g_gates.find(gp.key);
            if (it == g_gates.end()) continue;
            if (now - it->second > kGateKeepMs && fenceSeen(gp.ga) && fenceSeen(gp.gb)) { // the fence is drawn, the gate is not
                g_gates.erase(it);
                continue;
            }
        }
        out.push_back(w);
    }
    // (pieces are at most 8 m long: their middle is within one cell of any point of them)
    const int i0 = static_cast<int>(ApexMath::Floor(x0 / kFenceCell)) - 1, i1 = static_cast<int>(ApexMath::Floor(x1 / kFenceCell)) + 1;
    const int j0 = static_cast<int>(ApexMath::Floor(z0 / kFenceCell)) - 1, j1 = static_cast<int>(ApexMath::Floor(z1 / kFenceCell)) + 1;
    if (static_cast<int64_t>(i1 - i0 + 1) * (j1 - j0 + 1) > 4096) return;
    for (int i = i0; i <= i1; i++)
        for (int j = j0; j <= j1; j++) {
            const auto it = g_fenceCells.find(FenceCellKey(i, j));
            if (it == g_fenceCells.end()) continue;
            for (uint32_t k : it->second) {
                const GroundShadow::Wall& w = g_fenceAll[k];
                if (!(std::max(w.x0, w.x1) < x0 || std::min(w.x0, w.x1) > x1 || std::max(w.z0, w.z1) < z0 || std::min(w.z0, w.z1) > z1)) out.push_back(w);
            }
        }
}
// The walls that shade a lot's ground in a box: the outside walls' copy (with their openings) and the garden walls and fences
void ShadeWalls(float x0, float z0, float x1, float z1, std::vector<GroundShadow::Wall>& walls, std::vector<WallOpenings::Patch>& patches, int* fences = nullptr) {
    LevelLightShare::OutsideWallsIn(x0, z0, x1, z1, walls, &patches);
    const size_t before = walls.size();
    FenceWallsIn(x0, z0, x1, z1, walls);
    if (fences) *fences = static_cast<int>(walls.size() - before);
}
// One element of a vertex as 4 floats (types the instanced fences use; false for others)
bool ReadElement(const BYTE* p, BYTE type, float out[4]) {
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    switch (type) {
    case D3DDECLTYPE_FLOAT3: std::memcpy(out, p, 12); return true;
    case D3DDECLTYPE_FLOAT4: std::memcpy(out, p, 16); return true;
    case D3DDECLTYPE_SHORT4: {
        const int16_t* s = reinterpret_cast<const int16_t*>(p);
        for (int i = 0; i < 4; i++) out[i] = s[i];
        return true;
    }
    case D3DDECLTYPE_SHORT4N: {
        const int16_t* s = reinterpret_cast<const int16_t*>(p);
        for (int i = 0; i < 4; i++) out[i] = std::max(s[i] / 32767.0f, -1.0f);
        return true;
    }
    case D3DDECLTYPE_FLOAT16_4: {
        const uint16_t* hf = reinterpret_cast<const uint16_t*>(p);
        for (int i = 0; i < 4; i++) {
            const uint32_t h = hf[i], sign = (h >> 15) & 1, ex = (h >> 10) & 0x1F, man = h & 0x3FF;
            float f = ex == 0 ? static_cast<float>(man) * Pow2(-24) : ex == 31 ? INFINITY : static_cast<float>(man | 0x400) * Pow2(static_cast<int>(ex) - 25);
            out[i] = sign ? -f : f;
        }
        return true;
    }
    default: return false;
    }
}
struct FenceLayout {
    WORD posOff = 0, placeOff = 0, turnOff = 0;
    BYTE posType = 0, placeType = 0, turnType = 0;
    bool ok = false;
};
FenceLayout ReadFenceLayout(IDirect3DDevice9* dev) {
    FenceLayout f;
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (FAILED(dev->GetVertexDeclaration(&decl)) || !decl) return f;
    D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1];
    UINT n = MAXD3DDECLLENGTH + 1;
    bool pos = false, place = false, turn = false;
    if (SUCCEEDED(decl->GetDeclaration(el, &n)))
        for (UINT i = 0; i < n && el[i].Stream != 0xFF; i++) {
            if (el[i].Usage != D3DDECLUSAGE_POSITION) continue;
            if (el[i].Stream == 0 && el[i].UsageIndex == 0) f.posOff = el[i].Offset, f.posType = el[i].Type, pos = true;
            if (el[i].Stream == 1 && el[i].UsageIndex == 1) f.placeOff = el[i].Offset, f.placeType = el[i].Type, place = true;
            if (el[i].Stream == 1 && el[i].UsageIndex == 2) f.turnOff = el[i].Offset, f.turnType = el[i].Type, turn = true;
        }
    decl->Release();
    f.ok = pos && place && turn;
    return f;
}
// POD only (SEH): the mesh's box over its vertex range
bool MeshBox(const BYTE* p, UINT count, UINT stride, const FenceLayout& L, float lo[3], float hi[3]) {
    __try {
        lo[0] = lo[1] = lo[2] = 1e30f;
        hi[0] = hi[1] = hi[2] = -1e30f;
        for (UINT i = 0; i < count; i++) {
            float v[4];
            if (!ReadElement(p + static_cast<size_t>(i) * stride + L.posOff, L.posType, v) || !(ApexMath::Fabs(v[3]) > 1e-6f)) return false;
            for (int k = 0; k < 3; k++) {
                const float c = v[k] / v[3];
                if (!ApexMath::IsFinite(c)) return false;
                lo[k] = std::min(lo[k], c), hi[k] = std::max(hi[k], c);
            }
        }
        return count > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Opaque instanced structures retain their triangles, rather than becoming a filled ramp or box.
// Collection is bounded and reuses the declaration/packing checked for instanced garden walls.
struct SolidGroup {std::vector<MeshOcclusion::Triangle> triangles;DWORD read=0,seen=0;double priority=0;};
std::unordered_map<uint64_t,SolidGroup> g_solidGroups;
std::unordered_map<uint64_t,uint64_t> g_solidGeometry;
std::unordered_map<uint64_t,DWORD> g_solidAttempts;
std::unordered_map<IDirect3DPixelShader9*,bool> g_solidPs;
constexpr size_t kSolidTriangleLimit=8192;
size_t g_solidTriangles=0;
DWORD g_solidDirty=0,g_solidPublished=0;
uint32_t g_solidReset=0;
unsigned g_solidReadBudget=1;
unsigned g_solidNotes=0;
unsigned g_solidReplaced=0,g_solidRejected=0;
DWORD g_solidNextScan=0;
bool g_solidScanning=false;
bool g_solidSteadyCleared=false; // (steady_indoor_light) the set was dropped since the switch went on (PumpSolidMeshes)
uint32_t g_solidStairGen=0;      // the stair set the groups were read for (StairSet::generation)
std::vector<MeshOcclusion::Triangle> g_solidLastPublished; // occlusion_relight: the last set published (PumpSolidMeshes)
// Dev switch draw_reads_nowait: a buffer the GPU still uses is not waited for inside the draw hook; the read is retried on
// a later scan frame, and after three busy answers it waits as before (every group is still read, so the result is the same).
std::unordered_map<uint64_t,uint8_t> g_solidBusy;
bool g_solidSawBusy=false;
template<class T> struct SolidRead {
    T* buffer;void* data=nullptr;bool noWait=false;
    explicit SolidRead(T* b,bool nowait=false):buffer(b),noWait(nowait){}
    bool Lock(UINT offset,UINT bytes){
        const HRESULT hr=buffer->Lock(offset,bytes,&data,D3DLOCK_READONLY|(noWait?D3DLOCK_DONOTWAIT:0));
        if(hr==D3DERR_WASSTILLDRAWING){data=nullptr;g_solidSawBusy=true;return false;}
        return SUCCEEDED(hr)&&data;
    }
    ~SolidRead(){if(data)buffer->Unlock();}
};
// FNV-1a over 64-bit words (the byte-wise loop hashed up to 147 KB per group on the render thread); only a lookup key:
// equality is still confirmed with memcmp.
uint64_t SolidGeometryHash(const void* data,size_t bytes){
    uint64_t h=1469598103934665603ull;const auto* p=static_cast<const BYTE*>(data);size_t i=0;
    for(;i+8<=bytes;i+=8){uint64_t w;std::memcpy(&w,p+i,8);h=(h^w)*1099511628211ull;}
    for(;i<bytes;++i)h=(h^p[i])*1099511628211ull;
    return h;
}
UINT SolidElementBytes(BYTE type){
    switch(type){case D3DDECLTYPE_FLOAT3:return 12;case D3DDECLTYPE_FLOAT4:return 16;
    case D3DDECLTYPE_SHORT4:case D3DDECLTYPE_SHORT4N:case D3DDECLTYPE_FLOAT16_4:return 8;default:return 0;}
}
bool SolidPixelShader(){
    if(!g_curPs)return false;
    if(auto i=g_solidPs.find(g_curPs);i!=g_solidPs.end())return i->second;
    bool opaque=true;UINT bytes=0;std::vector<DWORD> code;
    if(FAILED(g_curPs->GetFunction(nullptr,&bytes))||bytes<8||bytes>65536||bytes%4)opaque=false;
    else{code.resize(bytes/4);if(FAILED(g_curPs->GetFunction(code.data(),&bytes)))opaque=false;}
    for(size_t at=1;opaque&&at<code.size();){
        const auto op=code[at]&0xFFFFu;if(op==0xFFFFu)break;
        const size_t count=op==0xFFFEu?1+((code[at]>>16)&0x7FFFu):1+((code[at]>>24)&15u);
        if(op==0x41u||!count||at+count>code.size()){opaque=false;break;}at+=count;
    }
    if(g_solidPs.size()<512)g_solidPs.emplace(g_curPs,opaque);return opaque;
}
void NoteSolidMeshImpl(IDirect3DDevice9* dev,D3DPRIMITIVETYPE type,INT baseVertex,UINT minVertex,UINT vertices,UINT start,UINT primitives,bool instanced){
    if(!kMemoryOptimizationsEnabled||g_inOwnCall||!g_solidReadBudget||!instanced||type!=D3DPT_TRIANGLELIST||!vertices||vertices>4096||!primitives||primitives>4096)return;
    DWORD blend=0,alpha=0,depth=0;UINT frequency=0,step=0;
    if(FAILED(dev->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||FAILED(dev->GetRenderState(D3DRS_ALPHATESTENABLE,&alpha))||
       FAILED(dev->GetRenderState(D3DRS_ZWRITEENABLE,&depth))||blend||alpha||!depth)return;
    if(FAILED(dev->GetStreamSourceFreq(0,&frequency))||!(frequency&D3DSTREAMSOURCE_INDEXEDDATA)||
       FAILED(dev->GetStreamSourceFreq(1,&step))||step!=(D3DSTREAMSOURCE_INSTANCEDATA|1u))return;
    const UINT instances=frequency&0x3FFFFFFFu;if(!instances||static_cast<uint64_t>(instances)*primitives>4096)return;
    using Microsoft::WRL::ComPtr;
    ComPtr<IDirect3DVertexBuffer9> vb,instanceBuffer;ComPtr<IDirect3DIndexBuffer9> indices;
    UINT offset=0,stride=0,instanceOffset=0,instanceStride=0;
    if(FAILED(dev->GetStreamSource(0,vb.GetAddressOf(),&offset,&stride))||!vb||
       FAILED(dev->GetStreamSource(1,instanceBuffer.GetAddressOf(),&instanceOffset,&instanceStride))||!instanceBuffer||
       FAILED(dev->GetIndices(indices.GetAddressOf()))||!indices)return;
    uint64_t key=1469598103934665603ull;
    for(uint64_t v:{static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb.Get())),static_cast<uint64_t>(reinterpret_cast<uintptr_t>(instanceBuffer.Get())),
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(indices.Get())),static_cast<uint64_t>(offset),static_cast<uint64_t>(instanceOffset),
        static_cast<uint64_t>(static_cast<uint32_t>(baseVertex)),static_cast<uint64_t>(minVertex),static_cast<uint64_t>(vertices),static_cast<uint64_t>(start),static_cast<uint64_t>(primitives),
        static_cast<uint64_t>(stride),static_cast<uint64_t>(instanceStride),static_cast<uint64_t>(instances),static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_curPs))})key=(key^v)*1099511628211ull;
    const DWORD now=GetTickCount();
    auto found=g_solidGroups.find(key);
    if(found!=g_solidGroups.end()){found->second.seen=now;if(now-found->second.read<5000)return;}
    // Rejected meshes also yield the next frame's read slot to later draws. (steady_indoor_light: only the stair set reads, each group once)
    const bool stairsOnly=DevSwitches::SteadyIndoorLight();
    if(auto attempt=g_solidAttempts.find(key);attempt!=g_solidAttempts.end()&&(stairsOnly||now-attempt->second<5000))return;
    if(!g_solidReadBudget)return;--g_solidReadBudget;
    if(g_solidAttempts.size()>=512&&!g_solidAttempts.contains(key)){
        if(stairsOnly){StairSet::wanted.store(false,std::memory_order_relaxed);return;} // shortcut: past 512 groups a lot's other draws are not read for stairs, and the scan frames stop; raise the limit if the log shows it reached
        auto oldest=g_solidAttempts.begin();
        for(auto it=g_solidAttempts.begin();it!=g_solidAttempts.end();++it)if(now-it->second>now-oldest->second)oldest=it;
        g_solidAttempts.erase(oldest);
    }
    g_solidAttempts[key]=now;
    if(!SolidPixelShader())return;
    const auto layout=ReadFenceLayout(dev);
    const UINT positionBytes=SolidElementBytes(layout.posType),placeBytes=SolidElementBytes(layout.placeType),turnBytes=SolidElementBytes(layout.turnType);
    if(!layout.ok||!positionBytes||!placeBytes||!turnBytes||!stride||stride>256||!instanceStride||instanceStride>256||
       layout.posOff+positionBytes>stride||layout.placeOff+placeBytes>instanceStride||layout.turnOff+turnBytes>instanceStride)return;
    D3DVERTEXBUFFER_DESC vd{},id{};D3DINDEXBUFFER_DESC indexDesc{};
    if(FAILED(vb->GetDesc(&vd))||FAILED(instanceBuffer->GetDesc(&id))||FAILED(indices->GetDesc(&indexDesc)))return;
    const UINT indexBytes=indexDesc.Format==D3DFMT_INDEX16?2:indexDesc.Format==D3DFMT_INDEX32?4:0;
    const int64_t first=static_cast<int64_t>(baseVertex)+minVertex;
    if(!indexBytes||first<0)return;
    const uint64_t vertexAt=offset+static_cast<uint64_t>(first)*stride,vertexBytes=static_cast<uint64_t>(vertices)*stride;
    const uint64_t indexAt=static_cast<uint64_t>(start)*indexBytes,indexSize=static_cast<uint64_t>(primitives)*3*indexBytes;
    const uint64_t instanceBytes=static_cast<uint64_t>(instances)*instanceStride;
    if(vertexAt+vertexBytes>vd.Size||indexAt+indexSize>indexDesc.Size||instanceOffset+instanceBytes>id.Size)return;
    const bool nowait=DevSwitches::DrawReadsNoWait();
    // A full busy table (groups no longer drawn keep their entries until a reset) waits as before: a group whose count can
    // no longer grow would otherwise never be read
    const bool busyFull=g_solidBusy.size()>=1024&&!g_solidBusy.contains(key);
    const bool tryNoWait=nowait&&!busyFull&&!(g_solidBusy.contains(key)&&g_solidBusy[key]>=3);
    g_solidSawBusy=false;
    const auto busy=[&]{
        if(!g_solidSawBusy)return;
        g_solidAttempts.erase(key); // retried on the next scan frame, not in 5 s
        ++g_solidBusy[key]; // only reached with tryNoWait, so the table is below 1024 or already holds the key
    };
    SolidRead vr(vb.Get(),tryNoWait);if(!vr.Lock(static_cast<UINT>(vertexAt),static_cast<UINT>(vertexBytes))){busy();return;}
    float lo[3],hi[3];
    if(!MeshBox(static_cast<const BYTE*>(vr.data),vertices,stride,layout,lo,hi))return;
    SolidRead ir(indices.Get(),tryNoWait);SolidRead sr(instanceBuffer.Get(),tryNoWait);
    if(!ir.Lock(static_cast<UINT>(indexAt),static_cast<UINT>(indexSize))||!sr.Lock(instanceOffset,static_cast<UINT>(instanceBytes))){busy();return;}
    if(nowait)g_solidBusy.erase(key);
    std::vector<MeshOcclusion::Triangle> triangles;triangles.reserve(static_cast<size_t>(instances)*primitives);
    std::vector<MeshOcclusion::Vec> points(vertices);
    // draw_reads_nowait: each vertex is read once, not once per instance (ReadElement is instance-independent; Decode
    // gets the very same inputs, so the triangles are bit-identical)
    std::vector<std::array<float,4>> positions;
    if(nowait){
        positions.resize(vertices);
        for(UINT i=0;i<vertices;++i)if(!ReadElement(static_cast<const BYTE*>(vr.data)+i*stride+layout.posOff,layout.posType,positions[i].data()))return;
    }
    float placementLow=1e30f,placementHigh=-1e30f;
    for(UINT instance=0;instance<instances;++instance){
        const auto* instanceData=static_cast<const BYTE*>(sr.data)+instance*instanceStride;float place[4],turn[4];
        if(!ReadElement(instanceData+layout.placeOff,layout.placeType,place)||!ReadElement(instanceData+layout.turnOff,layout.turnType,turn))return;
        placementLow=std::min(placementLow,place[1]);placementHigh=std::max(placementHigh,place[1]);
        if(nowait){
            for(UINT i=0;i<vertices;++i)if(!MeshOcclusion::Decode(positions[i].data(),place,turn,points[i]))return;
        }else for(UINT i=0;i<vertices;++i){float p[4];
            if(!ReadElement(static_cast<const BYTE*>(vr.data)+i*stride+layout.posOff,layout.posType,p)||!MeshOcclusion::Decode(p,place,turn,points[i]))return;
        }
        for(UINT i=0;i<primitives;++i){UINT index[3];
            for(UINT k=0;k<3;++k){const UINT raw=indexBytes==2?static_cast<const uint16_t*>(ir.data)[3*i+k]:static_cast<const uint32_t*>(ir.data)[3*i+k];
                if(raw<minVertex||raw-minVertex>=vertices)return;index[k]=raw-minVertex;}
            triangles.push_back({points[index[0]],points[index[1]],points[index[2]]});
        }
    }
    if(stairsOnly){StairSet::g_set.Add(triangles,now);return;}
    uint64_t geometry=1469598103934665603ull;
    if(nowait)geometry=SolidGeometryHash(triangles.data(),triangles.size()*sizeof(triangles[0]));
    else{const auto* bytes=reinterpret_cast<const BYTE*>(triangles.data());
        for(size_t i=0;i<triangles.size()*sizeof(triangles[0]);++i)geometry=(geometry^bytes[i])*1099511628211ull;}
    if(auto same=g_solidGeometry.find(geometry);same!=g_solidGeometry.end()&&same->second!=key){
        auto prior=g_solidGroups.find(same->second);
        if(prior!=g_solidGroups.end()&&prior->second.triangles.size()==triangles.size()&&
           !std::memcmp(prior->second.triangles.data(),triangles.data(),triangles.size()*sizeof(triangles[0]))){
            prior->second.seen=now;
            if(found!=g_solidGroups.end()){g_solidTriangles-=found->second.triangles.size();g_solidGroups.erase(found);g_solidDirty=now|1;std::erase_if(g_solidGeometry,[key](const auto& p){return p.second==key;});}
            return;
        }
    }
    const bool firstGroup=found==g_solidGroups.end();
    const size_t oldSize=firstGroup?0:found->second.triangles.size();
    const double priority=MeshBudget::Priority(triangles,placementHigh-placementLow);
    std::array<MeshBudget::Entry,128> entries{};size_t entryCount=0;
    for(const auto& [existing,group]:g_solidGroups)if(existing!=key){
        if(entryCount==entries.size())return;
        entries[entryCount++]={existing,group.triangles.size(),group.priority};
    }
    std::vector<uint64_t> victims;
    if(!MeshBudget::Plan(std::span(entries.data(),entryCount),g_solidTriangles-oldSize,triangles.size(),priority,kSolidTriangleLimit,128,victims)){
        if(g_solidRejected++<20)LOG_INFO(std::format("[MeshOcclusion] Budget deferred {} triangles, {} instances; coverage priority {:.6f}, placement rise {:.2f}; {} of {} triangles retained",
            triangles.size(),instances,priority,placementHigh-placementLow,g_solidTriangles,kSolidTriangleLimit));
        if(!firstGroup){g_solidTriangles-=oldSize;g_solidGroups.erase(found);g_solidDirty=now|1;std::erase_if(g_solidGeometry,[key](const auto& p){return p.second==key;});}
        return;
    }
    for(uint64_t victim:victims){
        const auto old=g_solidGroups.find(victim);if(old==g_solidGroups.end())continue;
        g_solidTriangles-=old->second.triangles.size();g_solidGroups.erase(old);
        std::erase_if(g_solidGeometry,[victim](const auto& p){return p.second==victim;});g_solidDirty=now|1;
    }
    if(!victims.empty()&&g_solidReplaced++<20)LOG_INFO(std::format("[MeshOcclusion] Budget replaced {} lower-coverage groups for {} triangles, {} instances; priority {:.6f}, placement rise {:.2f}",
        victims.size(),triangles.size(),instances,priority,placementHigh-placementLow));
    auto& group=g_solidGroups[key];group.read=group.seen=now;
    group.priority=priority;
    if(triangles.size()==group.triangles.size()&&(triangles.empty()||!std::memcmp(triangles.data(),group.triangles.data(),triangles.size()*sizeof(triangles[0]))))return;
    g_solidTriangles=g_solidTriangles-group.triangles.size()+triangles.size();group.triangles=std::move(triangles);g_solidDirty=now|1;
    std::erase_if(g_solidGeometry,[key](const auto& p){return p.second==key;});g_solidGeometry[geometry]=key;
    if(firstGroup&&g_solidNotes<20&&!group.triangles.empty()){
        ++g_solidNotes;const auto p=group.triangles.front().a;
        LOG_INFO(std::format("[MeshOcclusion] Accepted {} triangles, {} instances near ({:.2f}, {:.2f}, {:.2f}); local horizontal spans {:.3f}/{:.3f}, vertex usage {:#x}, instance stride {}",
            group.triangles.size(),instances,p.x,p.y,p.z,hi[0]-lo[0],hi[2]-lo[2],vd.Usage,instanceStride));
    }
}
void NoteSolidMesh(IDirect3DDevice9* dev,D3DPRIMITIVETYPE type,INT base,UINT min,UINT vertices,UINT start,UINT primitives,bool instanced){
    try{NoteSolidMeshImpl(dev,type,base,min,vertices,start,primitives,instanced);}catch(...){/* A failed optional read keeps the existing floor/wall tests. */}
}
void PumpSolidMeshes(){
    if(!kMemoryOptimizationsEnabled)return;
    const DWORD now=GetTickCount();
    const auto reset=MeshOcclusion::reset.load(std::memory_order_acquire);
    if(reset!=g_solidReset){g_solidGroups.clear();g_solidGeometry.clear();g_solidAttempts.clear();g_solidBusy.clear();g_solidPs.clear();g_solidTriangles=0;g_solidDirty=0;g_solidReset=reset;g_solidNextScan=0;g_solidScanning=false;g_solidReplaced=g_solidRejected=0;}
    // (steady_indoor_light) No indoor pass reads the mesh set (MeshOcclusion::Blocked) and no publish relights: nothing is
    // published, and the draw hooks read only for the stair set (StairSet::wanted: a lot with floor holes under the physical
    // lamps; else budget 0: NoteSolidMeshImpl returns at once). On the switch the set is dropped once (the reset above clears
    // the groups on the next pump); switched off again, discovery starts over.
    const bool steady=DevSwitches::SteadyIndoorLight();
    if(steady){
        if(!g_solidSteadyCleared){
            MeshOcclusion::Reset();
            g_solidLastPublished.clear();g_solidLastPublished.shrink_to_fit();
            g_solidSteadyCleared=true;
        }
        if(const auto stairs=StairSet::generation.load(std::memory_order_relaxed);stairs!=g_solidStairGen){g_solidStairGen=stairs;g_solidAttempts.clear();g_solidBusy.clear();g_solidNextScan=0;g_solidScanning=false;}
        if(!StairSet::wanted.load(std::memory_order_relaxed)){g_solidReadBudget=0;g_solidScanning=false;return;}
    }else g_solidSteadyCleared=false;
    // Once every visible group is cached, discovery need not query device state on every frame.
    if(g_solidScanning)g_solidNextScan=now+(g_solidReadBudget==1?100:25);
    g_solidReadBudget=!g_solidNextScan||static_cast<int32_t>(now-g_solidNextScan)>=0?1:0;
    g_solidScanning=g_solidReadBudget!=0;
    if(steady)return;
    bool retired=false;
    for(auto it=g_solidGroups.begin();it!=g_solidGroups.end();)if(now-it->second.seen>300000){g_solidTriangles-=it->second.triangles.size();it=g_solidGroups.erase(it);g_solidDirty=now|1;retired=true;}else ++it;
    if(retired)std::erase_if(g_solidGeometry,[](const auto& p){return !g_solidGroups.contains(p.second);});
    if(!g_solidDirty||now-g_solidDirty<500||now-g_solidPublished<2000)return;
    try{
        std::vector<MeshOcclusion::Triangle> triangles;triangles.reserve(g_solidTriangles);
        if(DevSwitches::OcclusionRelight()){
            // occlusion_relight: groups in key order, so the same set always gives the same array; an unchanged set is not
            // published again (a publish bumps the occlusion generation, which relights every lot's indoor light)
            std::vector<uint64_t> keys;keys.reserve(g_solidGroups.size());
            for(const auto& [key,group]:g_solidGroups){(void)group;keys.push_back(key);}
            std::sort(keys.begin(),keys.end());
            for(uint64_t key:keys){const auto& group=g_solidGroups[key];triangles.insert(triangles.end(),group.triangles.begin(),group.triangles.end());}
            static uint32_t s_lastReset=0;
            if(s_lastReset==g_solidReset&&triangles.size()==g_solidLastPublished.size()&&
               (triangles.empty()||!std::memcmp(triangles.data(),g_solidLastPublished.data(),triangles.size()*sizeof(triangles[0])))){
                g_solidPublished=now;g_solidDirty=0;
                static unsigned s_skips=0;
                if(s_skips++<20)LOG_INFO(std::format("[MeshOcclusion] Unchanged set of {} triangles from {} groups not published again (no relight)",triangles.size(),g_solidGroups.size()));
                return;
            }
            g_solidLastPublished=triangles;s_lastReset=g_solidReset;
        }else for(const auto& [key,group]:g_solidGroups){(void)key;triangles.insert(triangles.end(),group.triangles.begin(),group.triangles.end());}
        MeshOcclusion::Publish(std::move(triangles));g_solidPublished=now;g_solidDirty=0;
        LOG_INFO(std::format("[MeshOcclusion] Published {} triangles from {} opaque instanced groups; open gaps retain no triangles",g_solidTriangles,g_solidGroups.size()));
    }catch(...){g_solidPublished=now;}
}
// POD only (SEH): one wall per piece of the group
bool FencePieceWalls(const BYTE* p, UINT count, UINT stride, const FenceLayout& L, const float lo[3], const float hi[3], FenceGroup& g) {
    __try {
        const float ex = hi[0] - lo[0], ez = hi[2] - lo[2], ey = hi[1] - lo[1];
        const bool alongX = ex >= ez;
        const float len = alongX ? ex : ez, depth = alongX ? ez : ex;
        if (len < 0.3f || len > 8.0f || depth > 0.6f || ey < 0.25f || ey > 6.0f) return true; // a post, a thick piece or no wall
        const float a0[2] = {alongX ? lo[0] : 0.5f * (lo[0] + hi[0]), alongX ? 0.5f * (lo[2] + hi[2]) : lo[2]};
        const float a1[2] = {alongX ? hi[0] : a0[0], alongX ? a0[1] : hi[2]};
        g.x0 = g.z0 = 1e30f;
        g.x1 = g.z1 = -1e30f;
        for (UINT i = 0; i < count; i++) {
            const BYTE* r = p + static_cast<size_t>(i) * stride;
            float t[4], q[4];
            if (!ReadElement(r + L.placeOff, L.placeType, t) || !ReadElement(r + L.turnOff, L.turnType, q)) return false;
            const float c = q[0], k = q[1], s = q[2];
            if (!ApexMath::IsFinite(t[0]) || !ApexMath::IsFinite(t[1]) || !ApexMath::IsFinite(t[2]) || !ApexMath::IsFinite(c) || !ApexMath::IsFinite(s) || !ApexMath::IsFinite(k)) return false;
            const auto world = [&](const float l[2], float& x, float& z) {
                x = l[0] * c - l[1] * s + t[0];
                z = l[0] * s + l[1] * c + t[2];
            };
            GroundShadow::Wall w{};
            world(a0, w.x0, w.z0);
            world(a1, w.x1, w.z1);
            const float lift = k * 0.5f * (a0[0] + a1[0]); // the slope at the piece's middle (a sloped run)
            w.y0 = t[1] + lo[1] + lift;
            w.y1 = t[1] + hi[1] + lift;
            g.walls.push_back(w);
            g.x0 = std::min({g.x0, w.x0, w.x1}), g.x1 = std::max({g.x1, w.x0, w.x1});
            g.z0 = std::min({g.z0, w.z0, w.z1}), g.z1 = std::max({g.z1, w.z0, w.z1});
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// DrawInstanced: the group being drawn (an instanced DrawIndexedPrimitive)
// The share of lamp light the current fence draw lets through (GroundShadow::Wall::pass): the open share of the texture its
// pixel shader cuts the mesh out with (ShaderPatches::FindCutout), at half alpha; 0 for a solid fence or one that
// cannot be read. The shader's cutout is kept per shader and the share per texture (both emptied on a world change, as an
// address can be reused); a texture's share is kept while its size, format and a few of its bytes are the same, as a
// texture freed with a lot can leave its address to another one, and a decode at every group read costs the render thread
// 0.7 ms a group for a 256 x 256 DXT5 texture, 2.7 ms at 512 x 512 (x86 /O2, offline) (render thread).
std::vector<DWORD> ShaderCode(IDirect3DPixelShader9* ps);
std::unordered_map<IDirect3DPixelShader9*, ShaderPatches::Cutout> g_fenceCuts;
struct FenceShare {
    UINT w = 0, h = 0;
    FenceCutout::Fmt f = FenceCutout::Fmt::Argb;
    uint32_t sig = 0;
    float open = 0.0f;
};
std::unordered_map<IDirect3DBaseTexture9*, FenceShare> g_fenceOpen;
// FNV-1a over seventeen 64-byte spans of a locked level (every sixteenth of it and its end: sparse fence textures that
// differ only between four spans matched)
uint32_t LevelSig(const uint8_t* p, size_t bytes) {
    uint32_t h = 2166136261u;
    const size_t span = std::min<size_t>(64, bytes);
    for (size_t k = 0; k <= 16; k++) {
        const size_t at = k < 16 ? bytes * k / 16 : bytes - span;
        for (size_t i = 0; i < span && at + i < bytes; i++) h = (h ^ p[at + i]) * 16777619u;
    }
    return h;
}
float FenceOpenShare(IDirect3DDevice9* dev) {
    auto& s_cut = g_fenceCuts;
    if (!g_curPs) return 0.0f;
    auto it = s_cut.find(g_curPs);
    if (it == s_cut.end()) {
        if (s_cut.size() > 1024) s_cut.clear();
        ShaderPatches::Cutout c;
        const std::vector<DWORD> code = ShaderCode(g_curPs);
        if (code.empty() || !ShaderPatches::FindCutout(code, c)) c.sampler = -1;
        it = s_cut.emplace(g_curPs, c).first;
    }
    const ShaderPatches::Cutout& c = it->second;
    if (c.sampler < 0) return 0.0f;
    // the texture's own coverage, at half alpha: the game draws one fence with alpha refs 150 and 50 (log), so the share at
    // the draw's ref changed with the draw that read it (0.26 / 0.10) and the shade was made again each 60 s re-read
    constexpr int keep = 128;
    IDirect3DBaseTexture9* base = nullptr;
    if (FAILED(D3D9Hooks::GetBoundTexture(dev, static_cast<DWORD>(c.sampler), &base)) || !base) return 0.0f;
    float open = 0.0f;
    if (base->GetType() == D3DRTYPE_TEXTURE) {
        auto* tex = static_cast<IDirect3DTexture9*>(base);
        D3DSURFACE_DESC d{};
        UINT level = 0; // the first level of at most 512 texels across (one read per texture)
        while (SUCCEEDED(tex->GetLevelDesc(level, &d)) && d.Width > 512 && level + 1 < tex->GetLevelCount()) level++;
        const FenceCutout::Fmt f = d.Format == D3DFMT_DXT1 ? FenceCutout::Fmt::Dxt1 : d.Format == D3DFMT_DXT3 ? FenceCutout::Fmt::Dxt3
                                 : d.Format == D3DFMT_DXT5 ? FenceCutout::Fmt::Dxt5 : FenceCutout::Fmt::Argb;
        const bool readable = d.Pool != D3DPOOL_DEFAULT && (f != FenceCutout::Fmt::Argb || d.Format == D3DFMT_A8R8G8B8);
        D3DLOCKED_RECT lr{};
        if (readable && SUCCEEDED(tex->LockRect(level, &lr, nullptr, D3DLOCK_READONLY))) {
            const auto* bits = static_cast<const uint8_t*>(lr.pBits);
            const size_t rows = f == FenceCutout::Fmt::Argb ? d.Height : (d.Height + 3) / 4;
            const uint32_t sig = LevelSig(bits, static_cast<size_t>(lr.Pitch) * rows);
            FenceShare& s = g_fenceOpen[base];
            const bool same = s.w == d.Width && s.h == d.Height && s.f == f && s.sig == sig;
            if (!same) s = {d.Width, d.Height, f, sig, FenceCutout::OpenShare(f, bits, lr.Pitch, static_cast<int>(d.Width), static_cast<int>(d.Height), keep)};
            open = s.open;
            if (g_fenceOpen.size() > 1024) g_fenceOpen.clear(); // (s is not read after this)
            tex->UnlockRect(level);
            static int s_logs = 0;
            if (!same && !kPublicBuild && s_logs < 100 && ++s_logs)
                LOG_INFO(std::format("[GroundShadow] Mesh fence: shader {:08X} cuts out with s{} ({}x{} {}, level {}, texture {:08X}): open share {:.3f}",
                                     reinterpret_cast<uintptr_t>(g_curPs), c.sampler, d.Width, d.Height,
                                     f == FenceCutout::Fmt::Dxt1 ? "DXT1" : f == FenceCutout::Fmt::Dxt3 ? "DXT3" : f == FenceCutout::Fmt::Dxt5 ? "DXT5" : "ARGB", level,
                                     reinterpret_cast<uintptr_t>(base), open));
        }
    }
    base->Release();
    return open;
}

// ---- Instance buffers read without waiting for the GPU ----
// The game writes a fence group's instance records (Lock / Unlock) just before it draws them, and a READONLY Lock of them at the
// draw waited for the GPU: about 0.5 ms a near fence draw, 18 a frame close up (9.5 ms). The buffers the fence draws read are
// noted; the game's writes to them are copied at its Unlock (IDirect3DVertexBuffer9 vtable slots 11 Lock and 12 Unlock, shared by
// the device's vertex buffers, called through to whatever they held), and the draw reads the copy: the same bytes, no wait. A
// range the copy does not hold (written before the buffer was noted, or more than kMaxBytes noted) is locked as before.
namespace InstanceCopy {
using LockFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DVertexBuffer9*, UINT, UINT, void**, DWORD);
using UnlockFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DVertexBuffer9*);
constexpr size_t kMaxBuffers = 512, kMaxBytes = 64u << 20;
struct Copy {
    std::vector<BYTE> bytes;
    std::vector<std::pair<UINT, UINT>> held; // the ranges [a, b) the game wrote since the buffer was noted (merged)
    const BYTE* mapped = nullptr;            // the game's write in progress: its pointer and range
    UINT off = 0, end = 0;
    DWORD used = 0; // the last read or note (GetTickCount): copies unread for kIdleMs go when the cache is full
};
constexpr DWORD kIdleMs = 10000;
LockFn g_lock = nullptr;
UnlockFn g_unlock = nullptr;
void** g_vtable = nullptr;
bool g_hookTried = false;
SRWLOCK g_srw = SRWLOCK_INIT;
// (never destroyed: a Lock after the static destructors at process exit still reaches HookLock)
std::unordered_map<IDirect3DVertexBuffer9*, Copy>& g_copies = *new std::unordered_map<IDirect3DVertexBuffer9*, Copy>;
size_t g_bytes = 0;
uint32_t g_hits = 0, g_locks = 0; // (development builds) reads from the copy / with a lock

void Hold(Copy& c, UINT a, UINT b) {
    std::vector<std::pair<UINT, UINT>> out;
    for (const auto& r : c.held)
        if (r.second < a || r.first > b) out.push_back(r);
        else a = std::min(a, r.first), b = std::max(b, r.second);
    out.push_back({a, b});
    c.held.swap(out);
}
bool Holds(const Copy& c, UINT a, UINT b) {
    for (const auto& r : c.held)
        if (r.first <= a && b <= r.second) return true;
    return false;
}
bool CopyBytes(BYTE* dst, const BYTE* src, size_t n) { // (no C++ objects here: SEH)
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
HRESULT STDMETHODCALLTYPE HookLock(IDirect3DVertexBuffer9* vb, UINT off, UINT size, void** pp, DWORD flags) {
    const HRESULT hr = g_lock(vb, off, size, pp, flags);
    if (SUCCEEDED(hr) && pp && *pp && !(flags & D3DLOCK_READONLY)) {
        AcquireSRWLockExclusive(&g_srw);
        if (const auto it = g_copies.find(vb); it != g_copies.end()) {
            Copy& c = it->second;
            const UINT end = size ? off + size : static_cast<UINT>(c.bytes.size());
            if (flags & D3DLOCK_DISCARD) c.held.clear(); // (the buffer's earlier contents are gone)
            if (c.mapped) c.mapped = nullptr, c.held.clear(); // a second write lock before the Unlock: neither write is copied
            else if (end <= c.bytes.size() && off < end) c.mapped = static_cast<const BYTE*>(*pp), c.off = off, c.end = end;
            else c.mapped = nullptr, c.held.clear();
        }
        ReleaseSRWLockExclusive(&g_srw);
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE HookUnlock(IDirect3DVertexBuffer9* vb) {
    AcquireSRWLockExclusive(&g_srw);
    if (const auto it = g_copies.find(vb); it != g_copies.end() && it->second.mapped) {
        Copy& c = it->second;
        if (CopyBytes(c.bytes.data() + c.off, c.mapped, c.end - c.off)) Hold(c, c.off, c.end);
        else c.held.clear();
        c.mapped = nullptr;
    }
    ReleaseSRWLockExclusive(&g_srw);
    return g_unlock(vb);
}
// Render thread. The first buffer noted puts the two slots through the hooks (once per process)
void Note(IDirect3DVertexBuffer9* vb) {
    if (!g_hookTried) {
        g_hookTried = true;
        // Only behind a d3d9 wrapper (DXVK, the RTX Remix bridge): with Windows' own d3d9 a dynamic buffer's mapping is
        // write-combined memory, and copying the game's writes back out of it is slow; the fence reads lock as before
        wchar_t path[MAX_PATH] = {}, sys[MAX_PATH] = {};
        const HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
        if (!d3d9 || !GetModuleFileNameW(d3d9, path, MAX_PATH) || !GetSystemDirectoryW(sys, MAX_PATH) ||
            _wcsnicmp(path, sys, wcslen(sys)) == 0) {
            LOG_INFO("[LotLightBridge] Fence instance buffers: Windows' own d3d9, read with a lock");
            return;
        }
        void** vt = *reinterpret_cast<void***>(vb);
        g_lock = reinterpret_cast<LockFn>(vt[11]), g_unlock = reinterpret_cast<UnlockFn>(vt[12]);
        const uintptr_t hooks[2] = {reinterpret_cast<uintptr_t>(&HookLock), reinterpret_cast<uintptr_t>(&HookUnlock)};
        std::vector<BYTE> bytes(sizeof hooks);
        std::memcpy(bytes.data(), hooks, sizeof hooks);
        if (MemPatch::WriteBytes(reinterpret_cast<uintptr_t>(vt + 11), bytes)) g_vtable = vt;
        LOG_INFO(std::format("[LotLightBridge] Fence instance buffers: the game's writes {} (vertex buffer vtable {:08X})",
                             g_vtable ? "copied at its Unlock, read without waiting for the GPU" : "not copied (the vtable could not be written): read with a lock",
                             reinterpret_cast<uintptr_t>(vt)));
    }
    // (a buffer of another vtable, as another wrapper's, is not copied)
    if (!g_vtable || *reinterpret_cast<void***>(vb) != g_vtable) return;
    D3DVERTEXBUFFER_DESC d{};
    if (FAILED(vb->GetDesc(&d)) || !d.Size) return;
    const DWORD now = GetTickCount();
    AcquireSRWLockExclusive(&g_srw);
    // (a released buffer's address given to a new one of another size: the old copy goes)
    if (const auto it = g_copies.find(vb); it != g_copies.end()) {
        if (it->second.bytes.size() == d.Size) {
            it->second.used = now;
            ReleaseSRWLockExclusive(&g_srw);
            return;
        }
        g_bytes -= it->second.bytes.size();
        g_copies.erase(it);
    }
    // full: the copies nobody read for kIdleMs go (buffers the game released, lots left behind)
    if (g_copies.size() >= kMaxBuffers || g_bytes + d.Size > kMaxBytes)
        for (auto it = g_copies.begin(); it != g_copies.end();)
            if (!it->second.mapped && now - it->second.used > kIdleMs) g_bytes -= it->second.bytes.size(), it = g_copies.erase(it);
            else ++it;
    if (g_copies.size() < kMaxBuffers && g_bytes + d.Size <= kMaxBytes) {
        Copy& c = g_copies[vb];
        c.bytes.resize(d.Size);
        c.used = now;
        g_bytes += d.Size;
    }
    ReleaseSRWLockExclusive(&g_srw);
}
// [off, off + n) of an instance buffer: from the copy of the game's writes when it holds them (*locked false), else the buffer
// locked READONLY with flags (*locked true: Unlock after use)
HRESULT Read(IDirect3DVertexBuffer9* vb, UINT off, UINT n, void** p, DWORD flags, bool* locked) {
    Note(vb);
    AcquireSRWLockShared(&g_srw);
    const auto it = g_copies.find(vb);
    const bool held = it != g_copies.end() && !it->second.mapped && off + n <= it->second.bytes.size() && Holds(it->second, off, off + n);
    if (held) *p = it->second.bytes.data() + off;
    ReleaseSRWLockShared(&g_srw);
    if (held) {
        *locked = false;
        if (!kPublicBuild) g_hits++;
        return D3D_OK;
    }
    *locked = true;
    if (!kPublicBuild) g_locks++;
    return vb->Lock(off, n, p, flags);
}
// The copy holds [off, off + n): a Read takes no lock (and waits for no GPU)
bool Has(IDirect3DVertexBuffer9* vb, UINT off, UINT n) {
    AcquireSRWLockShared(&g_srw);
    const auto it = g_copies.find(vb);
    const bool held = it != g_copies.end() && !it->second.mapped && off + n <= it->second.bytes.size() && Holds(it->second, off, off + n);
    ReleaseSRWLockShared(&g_srw);
    return held;
}
} // namespace InstanceCopy

// Every byte of an instance stream (FNV-1a, 32 bits at a time): a fence group's key with its mesh (NoteFenceGroup)
bool HashInstanceBytes(const BYTE* p, UINT bytes, uint64_t& h) {
    __try {
        for (UINT i = 0; i + 4 <= bytes; i += 4) h = (h ^ *reinterpret_cast<const uint32_t*>(p + i)) * 1099511628211ull;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::unordered_map<uint64_t, uint64_t> g_fencePlaceKey; // a buffer place's last group key (used while the buffer is busy)
// A place whose group stands far from the camera keeps its last group for kFenceFarRefreshMs without the lock and the hash of its
// instance bytes: zoomed out, 134 fence groups a frame cost about 250 us each there (37 ms a frame, 237 -> 17 fps), for a ground
// shade too far away to see change. Within kFenceFarM of the eye every draw is read as before.
constexpr float kFenceFarM = 60.0f;
constexpr DWORD kFenceFarRefreshMs = 2000;
std::unordered_map<uint64_t, DWORD> g_fencePlaceHashed; // a place's last hash (GetTickCount)
uint32_t g_fenceFarKept = 0, g_fenceNoted = 0;           // (development builds) draws that kept a far group's key / all noted
uint32_t g_fenceEyeFrame = ~0u;
float g_fenceEye[3] = {};
bool g_fenceEyeOk = false;
bool FenceEyeNow() {
    if (g_fenceEyeFrame != g_roomMapFrame) g_fenceEyeFrame = g_roomMapFrame, g_fenceEyeOk = LotLightingMotion::CameraEye(g_fenceEye);
    return g_fenceEyeOk;
}
// The positions last read at that instance buffer place (InstancedGroupCentre) lie farther than kFenceFarM from the eye
bool FencePlaceFar(IDirect3DVertexBuffer9* vb, UINT off, UINT count, UINT stride);
bool FenceGroupFar(const FenceGroup& g) {
    if (g.walls.empty()) return false; // (no box: read as before)
    if (!FenceEyeNow()) return false;
    const float dx = std::max({g.x0 - g_fenceEye[0], 0.0f, g_fenceEye[0] - g.x1}), dz = std::max({g.z0 - g_fenceEye[2], 0.0f, g_fenceEye[2] - g.z1});
    const float dy = g_fenceEye[1] - g.walls.front().y0;
    return dx * dx + dy * dy + dz * dz > kFenceFarM * kFenceFarM;
}
std::unordered_map<uint64_t, uint8_t> g_fencePlaceBusy; // draw_reads_nowait: busy answers per buffer place since its last read
void NoteFenceGroup(IDirect3DDevice9* dev) {
    if (!g_shadeOn || !g_curDipNum) return;
    UINT freq = 0;
    if (FAILED(dev->GetStreamSourceFreq(0, &freq)) || !(freq & D3DSTREAMSOURCE_INDEXEDDATA)) return;
    const UINT count = freq & 0x3FFFFFFFu;
    if (!count || count > 4096) return;
    IDirect3DVertexBuffer9 *vb0 = nullptr, *vb1 = nullptr;
    UINT off0 = 0, stride0 = 0, off1 = 0, stride1 = 0;
    if (FAILED(dev->GetStreamSource(0, &vb0, &off0, &stride0)) || !vb0) return;
    if (FAILED(dev->GetStreamSource(1, &vb1, &off1, &stride1)) || !vb1) {
        vb0->Release();
        return;
    }
    // A group is keyed by its pieces (every byte of its instance records) and its mesh, not by its place: the game refills its
    // instance buffers, so a place held other pieces from one draw to the next and every draw made a new group, read again,
    // with the fence grid and every lot's shade built again after it (a profiler run: a third of the render thread in hitches)
    const uint64_t place = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb1)) << 32) ^ (static_cast<uint64_t>(off1) << 12) ^ (static_cast<uint64_t>(count) << 1) ^ stride1 ^
                           (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb0)) << 7) ^ (static_cast<uint64_t>(g_curDipBase + g_curDipMin) << 40) ^ g_curDipNum;
    uint64_t key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb0)) << 7) ^ (static_cast<uint64_t>(g_curDipBase + g_curDipMin) << 40) ^ g_curDipNum ^
                   (static_cast<uint64_t>(stride0) << 56) ^ (static_cast<uint64_t>(count) << 20) ^ stride1;
    if (!kPublicBuild) g_fenceNoted++;
    const DWORD tick = GetTickCount();
    bool keptFar = false;
    if (const auto kp = g_fencePlaceKey.find(place); kp != g_fencePlaceKey.end()) {
        const auto h = g_fencePlaceHashed.find(place);
        const auto kg = g_fenceGroups.find(kp->second);
        // (far by its walls' box, or, for a group without walls, by the positions last read at its place; only when the read
        // would lock: the place holds other pieces as the camera moves, and the copy of the game's writes reads them free)
        if (h != g_fencePlaceHashed.end() && tick - h->second < kFenceFarRefreshMs && kg != g_fenceGroups.end() && kg->second.read &&
            !InstanceCopy::Has(vb1, off1, count * stride1) &&
            (FenceGroupFar(kg->second) || FencePlaceFar(vb1, off1, count, stride1))) {
            key = kp->second, keptFar = true;
            if (!kPublicBuild) g_fenceFarKept++;
        }
    }
    if (!keptFar) {
        void* pk = nullptr;
        const auto known = g_fencePlaceKey.find(place);
        // (draw_reads_nowait: a place read before does not wait for the GPU; three busy answers in a row and it waits, as the
        // positions' read does, so a place busy at every draw does not keep its first pieces)
        uint8_t* busy = DevSwitches::DrawReadsNoWait() && known != g_fencePlaceKey.end() ? &g_fencePlaceBusy[place] : nullptr;
        const bool nowait = busy && *busy < 3;
        bool pkLocked = false;
        const HRESULT hk = stride1 >= 12 && stride1 <= 256 ? InstanceCopy::Read(vb1, off1, count * stride1, &pk, D3DLOCK_READONLY | (nowait ? D3DLOCK_DONOTWAIT : 0), &pkLocked) : E_FAIL;
        const bool hashed = SUCCEEDED(hk) && pk && HashInstanceBytes(static_cast<const BYTE*>(pk), count * stride1, key);
        if (pk && pkLocked) vb1->Unlock();
        if (hashed) {
            if (busy) *busy = 0;
            if (g_fencePlaceKey.size() > 4096) g_fencePlaceKey.clear(), g_fencePlaceBusy.clear(), g_fencePlaceHashed.clear();
            g_fencePlaceKey[place] = key;
            g_fencePlaceHashed[place] = tick;
        } else if (known != g_fencePlaceKey.end()) { // busy: the pieces drawn there last
            if (busy && hk == D3DERR_WASSTILLDRAWING) ++*busy;
            key = known->second;
        }
        else {
            vb0->Release();
            vb1->Release();
            return;
        }
    }
    const DWORD now = GetTickCount();
    FenceGroup& g = g_fenceGroups[key];
    g.seen = now ? now : 1;
    g.seenFrame = g_roomMapFrame;
    if (!g.read || now - g.read > 60000) {
        // draw_reads_nowait: the 60 s refresh of a group already read does not wait for the GPU; while its instance buffer is
        // busy the walls read last time stay in use and the next draw tries again (three busy answers: it waits, as before)
        if (DevSwitches::DrawReadsNoWait() && g.read && !g.walls.empty() && stride1 >= 12 && stride1 <= 256 && g_fenceBusy.size() < 4096) {
            uint8_t& busy = g_fenceBusy[key];
            if (busy < 3) {
                void* probe = nullptr;
                bool probeLocked = false;
                const HRESULT hr = InstanceCopy::Read(vb1, off1, count * stride1, &probe, D3DLOCK_READONLY | D3DLOCK_DONOTWAIT, &probeLocked);
                if (probe && probeLocked) vb1->Unlock();
                if (hr == D3DERR_WASSTILLDRAWING) {
                    ++busy;
                    vb0->Release();
                    vb1->Release();
                    return;
                }
            }
            busy = 0;
        }
        g.read = now ? now : 1;
        g_fenceGroupReads.fetch_add(1, std::memory_order_relaxed);
        const FenceLayout L = ReadFenceLayout(dev);
        FenceGroup fresh;
        fresh.read = g.read, fresh.seen = g.seen, fresh.seenFrame = g.seenFrame;
        float lo[3] = {}, hi[3] = {};
        void *p0 = nullptr, *p1 = nullptr;
        const UINT first = g_curDipBase + g_curDipMin;
        // the mesh's box, read once per mesh (15/10: a locked buffer the GPU draws from makes the CPU wait)
        if (g_meshBoxes.size() > 4096) g_meshBoxes.clear();
        const uint64_t meshKey = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb0)) << 32) ^ (static_cast<uint64_t>(off0 + first * stride0) << 8) ^ g_curDipNum ^
                                 (static_cast<uint64_t>(stride0) << 56) ^ (static_cast<uint64_t>(L.posType) << 50) ^ L.posOff;
        bool ok = L.ok && stride0 >= 12 && stride0 <= 256 && stride1 >= 12 && stride1 <= 256 && g_curDipNum <= 65536;
        if (ok) {
            if (const auto mb = g_meshBoxes.find(meshKey); mb != g_meshBoxes.end()) {
                ok = mb->second[6] > 0.5f;
                for (int k = 0; k < 3; k++) lo[k] = mb->second[k], hi[k] = mb->second[3 + k];
            } else {
                ok = SUCCEEDED(vb0->Lock(off0 + first * stride0, g_curDipNum * stride0, &p0, D3DLOCK_READONLY)) && p0 &&
                     MeshBox(static_cast<const BYTE*>(p0), g_curDipNum, stride0, L, lo, hi);
                if (p0) vb0->Unlock();
                g_meshBoxes[meshKey] = {lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], ok ? 1.0f : 0.0f};
            }
        }
        bool p1Locked = false;
        ok = ok && SUCCEEDED(InstanceCopy::Read(vb1, off1, count * stride1, &p1, D3DLOCK_READONLY, &p1Locked)) && p1 &&
             FencePieceWalls(static_cast<const BYTE*>(p1), count, stride1, L, lo, hi, fresh);
        if (p1 && p1Locked) vb1->Unlock();
        if (!ok) fresh.walls.clear();
        if (!fresh.walls.empty()) { // a mesh fence (chain-link, lattice) lets the lamps' light through its open share
            const float pass = FenceOpenShare(dev);
            for (GroundShadow::Wall& w : fresh.walls) w.pass = pass;
        }
        g_fenceWalls.fetch_add(static_cast<long>(fresh.walls.size()) - static_cast<long>(g.walls.size()), std::memory_order_relaxed);
        const bool newGroup = g.walls.empty() && !fresh.walls.empty();
        if (fresh.walls.size() != g.walls.size() || (!fresh.walls.empty() && std::memcmp(fresh.walls.data(), g.walls.data(), fresh.walls.size() * sizeof(GroundShadow::Wall)) != 0))
            g_fenceGen++;
        g = std::move(fresh);
        if (newGroup && g_fenceBirths.size() < 16) g_fenceBirths.emplace_back(key, now);
    }
    vb0->Release();
    vb1->Release();
    // A new group replaces the groups over the same place that are not drawn any more (the game makes a group again when a
    // piece is added or removed). Looked at kFenceSwapMs after its first draw: at that draw the old group had been drawn the
    // frame before, so it stayed until the 20 s sweep below and a removed piece kept its shadow (and closed an opening made
    // in a fence) that long. Not drawn means missing from the last two frames too, so a slow frame erases no group in use
    for (size_t b = 0; b < g_fenceBirths.size();) {
        const auto [bornKey, at] = g_fenceBirths[b];
        if (now - at < kFenceSwapMs) {
            b++;
            continue;
        }
        g_fenceBirths.erase(g_fenceBirths.begin() + static_cast<ptrdiff_t>(b));
        const auto born = g_fenceGroups.find(bornKey);
        if (born == g_fenceGroups.end()) continue;
        const FenceGroup ng = born->second;
        for (auto it = g_fenceGroups.begin(); it != g_fenceGroups.end();) {
            const FenceGroup& o = it->second;
            const bool stale = it->first != bornKey && now - o.seen > kFenceSwapMs - 100 && g_roomMapFrame - o.seenFrame >= 2 &&
                               !(o.x1 < ng.x0 - 0.5f || o.x0 > ng.x1 + 0.5f || o.z1 < ng.z0 - 0.5f || o.z0 > ng.z1 + 0.5f);
            if (stale) {
                g_fenceWalls.fetch_sub(static_cast<long>(o.walls.size()), std::memory_order_relaxed);
                g_fenceGen++;
                it = g_fenceGroups.erase(it);
            } else ++it;
        }
    }
    // groups not drawn for 20 s go (a fence removed whole; at most once a second)
    static DWORD s_swept = 0;
    if (now - s_swept > 1000) {
        s_swept = now;
        for (auto it = g_fenceGroups.begin(); it != g_fenceGroups.end();)
            // (over 4096 groups: those not drawn for 2 s, not every group: erasing groups in use read them all again)
            if (now - it->second.seen > (g_fenceGroups.size() > 4096 ? 2000u : 20000u)) {
                g_fenceWalls.fetch_sub(static_cast<long>(it->second.walls.size()), std::memory_order_relaxed);
                if (!it->second.walls.empty()) g_fenceGen++;
                it = g_fenceGroups.erase(it);
            } else ++it;
    }
}
// Render thread, once a frame (OnPresent). A fence type removed whole leaves no new group to replace its own, so its
// shadow stayed until the 20 s sweep above. With the camera still since a group's last draw and the world drawn, every
// group on screen is drawn each frame: one missing for kFenceGoneMs and two frames was removed. (While the camera moves, a
// group may only have left the screen: it stays.)
constexpr DWORD kFenceGoneMs = 500;
void FenceGroupsGone() {
    if (!g_shadeOn || g_fenceGroups.empty() || g_roomMapFrame - g_terrainDrawFrame > 1) return; // (shade off: groups are not seen)
    const uint64_t now64 = GetTickCount64();
    const DWORD now = static_cast<DWORD>(now64); // (GetTickCount, from the same reading)
    for (auto it = g_fenceGroups.begin(); it != g_fenceGroups.end();) {
        const FenceGroup& g = it->second;
        const bool gone = now - g.seen > kFenceGoneMs && g_roomMapFrame - g.seenFrame >= 2 &&
                          LotLightingMotion::CameraStillSince(now64 - (now - g.seen)); // (the eye unmoved since its last draw)
        if (gone) {
            static int s_logs = 0;
            if (!kPublicBuild && s_logs < 30 && ++s_logs)
                LOG_INFO(std::format("[GroundShadow] fence group gone: not drawn for {} ms ({} frames) with the camera still; {} walls over ({:.1f} {:.1f})-({:.1f} {:.1f})",
                                     now - g.seen, g_roomMapFrame - g.seenFrame, g.walls.size(), g.x0, g.z0, g.x1, g.z1));
            g_fenceWalls.fetch_sub(static_cast<long>(g.walls.size()), std::memory_order_relaxed);
            if (!g.walls.empty()) g_fenceGen++;
            it = g_fenceGroups.erase(it);
        } else ++it;
    }
}
// What the shade is made from: the lot's place and grid, its lamps (place; light in about 20% steps) and the outside walls in
// its box (their copy, so walls changed on another lot do not build this one again). Render thread.
// occOut: the occluders alone (walls, their patches, crowns, the grid's size; no lamp place), what the GPU path's bounds hang on
uint64_t ShadeKey(const LotRect& r, int w, int h, size_t* liveOut = nullptr, bool gpu = false, size_t* movingOut = nullptr, GpuShadeInputs* keep = nullptr,
                  uint64_t* occOut = nullptr) {
    uint64_t s = 1469598103934665603ull, o = s;
    const auto mix = [&s](uint64_t v) { s = (s ^ v) * 1099511628211ull; };
    const auto mixOcc = [&](uint64_t v) { mix(v), o = (o ^ v) * 1099511628211ull; };
    const auto mixf = [&](float f, float q) { mix(static_cast<uint64_t>(static_cast<int64_t>(std::lround(f * q)))); };
    mix(static_cast<uint64_t>(w) << 32 | static_cast<uint32_t>(h));
    for (float f : {r.tx, r.tz, r.ty, r.m0, r.m2, r.m8, r.m10}) mixf(f, 100.0f);
    mixf(Penumbra::Radius(), 1000.0f); // the openings' penumbra (Shadow softness)
    mix(Penumbra::g_on.load(std::memory_order_relaxed) ? 0x9E11ull : 0ull); // (the Tester switch: the narrowest rim)
    mix(TesterToggles::groundSoftEdges.load(std::memory_order_relaxed) ? 0x50F7ull : 0ull); // soft wall ends and tops on the mask (GroundShadow::Grid::soft)
    mix(gpu ? 0x69F0ull : 0ull);
    std::vector<GroundShadow::Lamp> others;
    size_t live = 0;
    const std::vector<GroundShadow::Lamp> lamps = ShadeLamps(r, &others, &live, gpu, movingOut);
    if (liveOut) *liveOut = live;
    if (keep) keep->lamps = lamps, keep->others = others, keep->live = live;
    const auto mixOther = [&](const GroundShadow::Lamp& L) {
        mixf(L.x, 50.0f), mixf(L.z, 50.0f);
        mix(static_cast<uint64_t>(static_cast<int64_t>(std::lround(std::log2(std::max(L.k, 1e-6f)) * 4.0f))));
    };
    for (size_t i = live; i < others.size(); i++) mixOther(others[i]); // (their light stays in the total)
    {
        int ox, oz;
        const GroundShadow::Grid g = ShadeGrid(r, w, h, lamps, ox, oz);
        mix(static_cast<uint64_t>(g.w) << 48 | static_cast<uint64_t>(g.h) << 32 | static_cast<uint64_t>(ox) << 16 | static_cast<uint32_t>(oz));
        o = (o ^ (static_cast<uint64_t>(g.w) << 32 | static_cast<uint32_t>(g.h))) * 1099511628211ull;
        if (keep) keep->grid = g, keep->ox = ox, keep->oz = oz;
    }
    for (const GroundShadow::Lamp& L : lamps) {
        mixf(L.x, 50.0f), mixf(L.y, 50.0f), mixf(L.z, 50.0f);
        mix(static_cast<uint64_t>(static_cast<int64_t>(std::lround(std::log2(std::max(L.k, 1e-6f)) * 4.0f)))); // about 20% steps
    }
    if (!lamps.empty()) {
        float x0, z0, x1, z1;
        ShadeBox(r, lamps, x0, z0, x1, z1);
        static std::vector<GroundShadow::Wall> walls;
        static std::vector<WallOpenings::Patch> patches;
        ShadeWalls(x0, z0, x1, z1, walls, patches, keep ? &g_shadeLastFences : nullptr);
        if (keep) keep->walls = walls, keep->patches = patches;
        if (!kPublicBuild) { // (developer log) a tested lamp within 1 m of a wall: where its head is on the lot and against that wall
            static std::unordered_set<uint64_t> s_seen;
            for (const GroundShadow::Lamp& L : lamps)
                for (const GroundShadow::Wall& wl : walls) {
                    const float sx = wl.x1 - wl.x0, sz = wl.z1 - wl.z0, s2 = sx * sx + sz * sz;
                    const float u = s2 > 1e-9f ? std::clamp(((L.x - wl.x0) * sx + (L.z - wl.z0) * sz) / s2, 0.0f, 1.0f) : 0.0f;
                    const float dx = wl.x0 + u * sx - L.x, dz = wl.z0 + u * sz - L.z, d = std::sqrt(dx * dx + dz * dz);
                    if (!(d < 1.0f) || s_seen.size() >= 200) continue;
                    const uint64_t id = (static_cast<uint64_t>(std::lround(L.x * 100.0f)) * 1000003ull + static_cast<uint64_t>(std::lround(L.z * 100.0f))) * 1000003ull +
                                        static_cast<uint64_t>(std::lround((wl.x0 + wl.z1) * 100.0f));
                    if (!s_seen.insert(id ^ (static_cast<uint64_t>(r.lotLo) << 1)).second) continue;
                    const double det = static_cast<double>(r.m0) * r.m10 - static_cast<double>(r.m8) * r.m2;
                    const double ldx = L.x - r.tx, ldz = L.z - r.tz;
                    const float lx = det != 0.0 ? static_cast<float>((r.m10 * ldx - r.m8 * ldz) / det) : 0.0f, lz = det != 0.0 ? static_cast<float>((-r.m2 * ldx + r.m0 * ldz) / det) : 0.0f;
                    const float side = sx * (L.z - wl.z0) - sz * (L.x - wl.x0); // > 0: left of the wall's direction
                    LOG_INFO(std::format("[GroundShadow] lot {:08X}{:08X} ({:.1f} x {:.1f} m): lamp head ({:.2f} {:.2f} {:.2f}) at lot ({:.2f} {:.2f}), {:.3f} m from wall "
                                         "({:.2f} {:.2f})-({:.2f} {:.2f}) y {:.2f}..{:.2f} pass {:.2f} patches {}, head on its {} side, nearest at {:.2f} along it",
                                         r.lotHi, r.lotLo, r.w, r.d, L.x, L.y, L.z, lx, lz, d, wl.x0, wl.z0, wl.x1, wl.z1, wl.y0, wl.y1, wl.pass, wl.pn, side > 0 ? "left" : "right", u));
                }
        }
        uint64_t sum = 0; // in any order (the copy's order follows a hash map)
        for (const GroundShadow::Wall& wl : walls) {
            uint64_t e = 1469598103934665603ull;
            for (float f : {wl.x0, wl.z0, wl.x1, wl.z1, wl.y0, wl.y1, wl.pass}) e = (e ^ static_cast<uint64_t>(static_cast<int64_t>(std::lround(f * 100.0f)))) * 1099511628211ull;
            // its openings and lower cells (a door placed or a grid read later builds the shade again)
            for (uint32_t k = 0; k < wl.pn && static_cast<uint64_t>(wl.p0) + k < patches.size(); k++) {
                const WallOpenings::Patch& pt = patches[wl.p0 + k];
                for (float f : {pt.u0, pt.u1, pt.top0, pt.top1, pt.ou0, pt.ou1, pt.sill, pt.head[0], pt.head[WallOpenings::kProfile - 1]})
                    e = (e ^ static_cast<uint64_t>(static_cast<int64_t>(std::lround(f * 100.0f)))) * 1099511628211ull;
                e = (e ^ (pt.open | pt.jamb0 << 1 | pt.jamb1 << 2)) * 1099511628211ull;
            }
            sum += e;
        }
        mixOcc(sum);
        mixOcc(walls.size());
        bool shades = !walls.empty();
        if (DevSwitches::CanopyGroundShadow()) { // the crowns over the lot (sorted by CrownsIn: the same set gives the same key)
            static std::vector<Canopy::Ellipsoid> crowns;
            crowns.clear();
            CrownsIn(x0, z0, x1, z1, crowns);
            for (const Canopy::Ellipsoid& e : crowns)
                for (float f : {e.cx, e.cy, e.cz, e.rx, e.ry, e.lad}) mixOcc(static_cast<uint64_t>(static_cast<int64_t>(std::lround(f * 10.0f))));
            mixOcc(crowns.size());
            shades = shades || !crowns.empty();
            if (keep) keep->crowns = crowns;
        }
        // a moving lamp only thins the other lamps' shadows: where nothing shades, the shade is 255 wherever it is (ShadeTick),
        // so a lot with no other lamp to test keeps its key while one is dragged
        if (shades)
            for (size_t i = 0; i < live; i++) mixOther(others[i]);
    }
    if (occOut) *occOut = o | 1;
    return s | 1;
}
// Render thread, every frame: the worker's results taken (a lot's held, LotPending; a chunk's kept for ShadeApply), the next
// queued lots sent (at most 2 in flight, so the inputs stay fresh)
void HoldLotResult(ShadeResult& r);
void DropPending();
void ShadeTick() {
    static bool s_recording = false; // (developer log: each recording gets its own shade timing lines)
    if (Recorder::Active() && !s_recording) g_shadeTimingLogs = 0;
    s_recording = Recorder::Active();
    for (ShadeResult& r : g_shadeWorker.Take()) {
        if (r.epoch != g_shadeEpoch) continue;
        if (r.chunk) {
            const auto it = g_chunkShades.find(r.chunkKey);
            if (it == g_chunkShades.end() || r.gen != it->second.gen) continue; // (older than its last build sent)
            if (r.group && g_pend.active && r.group == g_pend.lot) g_pend.ready.push_back(std::move(r));
            else g_chunkReady.push_back(std::move(r)); // uploaded one a frame (ShadeApply)
        } else {
            g_lotsInFlight = std::max(g_lotsInFlight - 1, 0);
            g_shadeTests += r.tests;
            g_shadeThrough += r.through;
            g_shadeLastMs = r.ms;
            g_shadeMaxMs = std::max(g_shadeMaxMs, r.ms);
            const auto same = std::find_if(g_lotResults.begin(), g_lotResults.end(), [&](const ShadeResult& q) { return q.lot == r.lot; });
            if (same != g_lotResults.end()) *same = std::move(r), g_shadeDropped.fetch_add(1, std::memory_order_relaxed);
            else g_lotResults.push_back(std::move(r));
        }
    }
    if (!g_shadeOn) {
        g_chunkReady.clear(); // (review: results held for chunks while the shade is off)
        g_lotResults.clear();
        DropPending();
        for (auto& [key, c] : g_chunkShades) ForgetChunkBuilds(c); // (made again when the shade is back)
        return;
    }
    while (!g_pend.active && !g_lotResults.empty()) {
        ShadeResult r = std::move(g_lotResults.front());
        g_lotResults.erase(g_lotResults.begin());
        HoldLotResult(r);
    }
    // (the GPU path's lots are built by ShadeGpuFrame at the next frame's first reader)
    while (g_lotsInFlight < 2 && std::any_of(g_shadeQueue.begin(), g_shadeQueue.end(), [](const ShadeWant& q) { return !q.gpu; })) {
        // (2.15.3) the lot nearest the camera first: the one the player looks at waited behind every lot queued before it
        size_t pick = static_cast<size_t>(std::find_if(g_shadeQueue.begin(), g_shadeQueue.end(), [](const ShadeWant& q) { return !q.gpu; }) - g_shadeQueue.begin());
        float eye[3];
        if (g_shadeQueue.size() > 1 && LotLightingMotion::CameraEye(eye)) {
            float best = 1e30f;
            for (size_t i = 0; i < g_shadeQueue.size(); i++) {
                if (g_shadeQueue[i].gpu) continue;
                float x0, z0, x1, z1;
                LotBox(g_shadeQueue[i].rect, x0, z0, x1, z1);
                const float dx = std::max({x0 - eye[0], 0.0f, eye[0] - x1}), dz = std::max({z0 - eye[2], 0.0f, eye[2] - z1}), d = dx * dx + dz * dz;
                if (d < best) best = d, pick = i;
            }
        }
        const ShadeWant want = g_shadeQueue[pick];
        g_shadeQueue.erase(g_shadeQueue.begin() + static_cast<ptrdiff_t>(pick));
        ShadeTask t;
        t.epoch = g_shadeEpoch;
        size_t live = 0;
        t.lamps = ShadeLamps(want.rect, &t.others, &live);
        if (live != want.live) { // a lamp started or stopped moving since its key: asked again at a later check with its new key
            if (const auto it = g_lotMasks.find(want.lot); it != g_lotMasks.end() && it->second.queuedKey == want.key) it->second.queuedKey = 0;
            continue;
        }
        t.live = static_cast<int>(live);
        t.grid = ShadeGrid(want.rect, want.w, want.h, t.lamps, t.ox, t.oz);
        t.grid.soft = TesterToggles::groundSoftEdges.load(std::memory_order_relaxed);
        float x0, z0, x1, z1;
        ShadeBox(want.rect, t.lamps, x0, z0, x1, z1);
        if (!t.lamps.empty()) ShadeWalls(x0, z0, x1, z1, t.walls, t.patches, &g_shadeLastFences);
        if (!t.lamps.empty() && DevSwitches::CanopyGroundShadow()) CrownsIn(x0, z0, x1, z1, t.crowns);
        g_shadeLastLamps = static_cast<int>(t.lamps.size());
        g_shadeLastWalls = static_cast<int>(t.walls.size());
        g_shadeLastPatches = static_cast<int>(t.patches.size());
        if (t.walls.empty() && t.crowns.empty()) t.lamps.clear(), t.others.clear(), t.live = 0; // nothing shades: 255 everywhere at once
        t.lot = want.lot, t.key = want.key, t.w = want.w, t.h = want.h;
        t.sent = std::max<DWORD>(GetTickCount(), 1);
        g_shadeWorker.Submit(std::move(t));
        g_lotsInFlight++;
    }
}
// (2.15.3) A lot's finished build held (LotPending): its lot's part and the whole grid for the world grass worked out, and the
// chunks under its old and new shade over the world grass sent to be made with it. With no chunk to wait for, shown at once.
void CommitPending();
void HoldLotResult(ShadeResult& r) {
    const auto it = g_lotMasks.find(r.lot);
    if (it == g_lotMasks.end() || it->second.w != r.w || it->second.h != r.h) {
        g_shadeDropped.fetch_add(1, std::memory_order_relaxed); // the lot left, or its grid changed meanwhile
        return;
    }
    LotMask& m = it->second;
    // a build sent before a Classic drag hold, landing during it with inputs that changed since: dropped, so the held shade does
    // not change mid drag; the lot asks again when the hold ends (WantShade). (Outside a hold a late build still lands: dropping
    // each one while the inputs keep changing would starve the lot)
    if (m.shadeKey && DragLite::ClassicHolding() && r.key != ShadeKey(m.rect, m.w, m.h)) {
        if (m.queuedKey == r.key) m.queuedKey = 0;
        g_shadeDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_pend = {};
    g_pend.lot = r.lot, g_pend.key = r.key, g_pend.w = r.w, g_pend.h = r.h;
    g_pend.seen = m.changeSeen, g_pend.sent = r.sent, g_pend.arrived = GetTickCount(), g_pend.buildMs = r.ms, g_pend.live = r.live;
    const GroundShadow::Grid& eg = r.grid;
    const int W = r.w, H = r.h, ox = r.ox, oz = r.oz;
    // the lot's part for the lot passes; the whole grid for the world grass when it shades any texel
    if (r.res.size() == static_cast<size_t>(eg.w) * eg.h && r.den.size() == r.res.size() && ox + W <= eg.w && oz + H <= eg.h) {
        g_pend.shade.resize(static_cast<size_t>(W) * H);
        for (int j = 0; j < H; j++) std::memcpy(&g_pend.shade[static_cast<size_t>(j) * W], &r.res[static_cast<size_t>(j + oz) * eg.w + ox], W);
        uint8_t lo = 255, extLo = 255;
        for (uint8_t v : g_pend.shade) lo = std::min(lo, v);
        for (uint8_t v : r.res) extLo = std::min(extLo, v);
        g_pend.lo = lo / 255.0f;
        if (extLo < 255) {
            g_pend.grid = eg;
            g_pend.ext = std::make_shared<const ExtData>(ExtData{std::move(r.res), std::move(r.den)});
            GridBox(eg, g_pend.box.x0, g_pend.box.z0, g_pend.box.x1, g_pend.box.z1);
        }
    } // (else no texel: 255 everywhere)
    WorldBox all = g_pend.box;
    if (m.ext || m.extTex) all.Add(m.ex0, m.ez0, m.ex1, m.ez1); // the shade shown so far
    g_pend.active = true;
    g_pend.at = GetTickCount();
    if (g_gpuMode) { // (its chunks made on the GPU at the next frame's first reader, before its mask is drawn: shown at once)
        if (!all.Empty()) MarkChunkShades(all.x0, all.z0, all.x1, all.z1);
    } else if (!all.Empty())
        ForChunksOver(all.x0, all.z0, all.x1, all.z1, [&](const std::pair<int, int>& key) {
            ChunkShade& c = g_chunkShades[key];
            c.changed.Add(all);
            SendChunk(key, c, r.lot);
            g_pend.chunks.push_back(key);
        });
    if (g_pend.chunks.empty()) CommitPending();
}
// The held shade shown: the lot's mask is made again at its next draw (LotMaskTexture), in the frame its chunks' texels are
// uploaded (ShadeApply)
void CommitPending() {
    if (!g_pend.active) return;
    LotPending p = std::move(g_pend);
    g_pend = {};
    const auto it = g_lotMasks.find(p.lot);
    if (it == g_lotMasks.end() || it->second.w != p.w || it->second.h != p.h) {
        g_shadeDropped.fetch_add(1, std::memory_order_relaxed);
        if (p.ext) MarkChunkShades(p.box.x0, p.box.z0, p.box.x1, p.box.z1); // (its chunks were made with it: again without)
        return;
    }
    LotMask& m = it->second;
    m.shadeKey = p.key;
    if (m.queuedKey == p.key) m.queuedKey = 0;
    m.shade = std::move(p.shade);
    m.dirty = true;
    DropExt(m); // (GPU: uploaded again from the new one at its chunks' build)
    m.ext = std::move(p.ext);
    if (m.ext) m.extGrid = p.grid, m.ex0 = p.box.x0, m.ez0 = p.box.z0, m.ex1 = p.box.x1, m.ez1 = p.box.z1;
    if (!m.shade.empty()) g_shadeLastMin = p.lo;
    g_shadeBuilt.fetch_add(1, std::memory_order_relaxed);
    if (!kPublicBuild && p.seen) { // (developer log, LotMaskTexture: when the mask is shown)
        m.timing = LotShadeTiming{p.seen, p.sent, p.arrived, GetTickCount(), p.buildMs, static_cast<int>(p.chunks.size()), p.lot, p.live};
    }
    m.changeSeen = 0;
}
// (2.15.3) The held shade given up (its lot left, its grid changed, the shade switched off): its chunks' builds are dropped
// and made again at their next draw; the lot asks for its shade again
void DropPending() {
    if (!g_pend.active) return;
    for (const auto& key : g_pend.chunks)
        if (const auto c = g_chunkShades.find(key); c != g_chunkShades.end()) ForgetChunkBuilds(c->second);
    if (const auto it = g_lotMasks.find(g_pend.lot); it != g_lotMasks.end() && it->second.queuedKey == g_pend.key) it->second.queuedKey = 0;
    g_pend = {};
}
// ---- (GPU) Walls shade lamp light near the ground on the GPU (GroundShadeGpu; the worker's bytes within 1/255,
// tools/ground_shade_gpu_test). A lot whose inputs changed is built at the next frame's first draw that reads a lot mask or a
// chunk shade (ShadeApply, before any of them is drawn), with the chunks under its old and new shade made again over what
// changed, so the lot and the world grass beside it change in the same frame; its lot-to-chunk chain stays on the GPU (the
// chunk passes read the lots' ext textures). A dragged lamp keeps its walls' shadows (ShadeLamps gpu) and its lots are
// checked every frame while the drag is engaged (LotMaskTexture). The worker builds a lot whose inputs pass the shader's
// bounds (logged once per reason; its shade uploaded for the chunk passes), and every lot when the path is off: no ps_3_0 or
// float targets, the shaders not compiled, a GPU build that failed, the Tester switch "Ground shade on the GPU" off. A device
// reset releases every lot's mask and shade (made again at their next draw).
ShaderCache::Id AddGroundShadeShader(int i) {
    const auto id = static_cast<GroundShadeGpu::ShaderId>(i);
    ShaderCache::Desc d;
    d.tag = GroundShadeGpu::EntryOf(id);
    d.source = kGroundShadeHlsl;
    d.sourceName = "ground_shade";
    d.entry = GroundShadeGpu::EntryOf(id);
    d.target = GroundShadeGpu::IsVertex(id) ? "vs_3_0" : "ps_3_0";
    d.flags = GroundShadeGpu::FlagsOf(id);
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kGroundShadeIds[GroundShadeGpu::kShaderCount] = {AddGroundShadeShader(0), AddGroundShadeShader(1), AddGroundShadeShader(2), AddGroundShadeShader(3),
                                                                       AddGroundShadeShader(4), AddGroundShadeShader(5), AddGroundShadeShader(6), AddGroundShadeShader(7),
                                                                       AddGroundShadeShader(8), AddGroundShadeShader(9)};
static_assert(GroundShadeGpu::kShaderCount == 10, "kGroundShadeIds lists every GroundShadeGpu::ShaderId");
constexpr int kGpuLotsPerFrame = 8;
std::unique_ptr<GroundShadeGpu::Engine> g_gpuEng;
int g_gpuState = 0; // 0 not made yet, 1 ready, 2 off for the session (g_gpuWhy)
std::string g_gpuWhy, g_gpuRefusedWhy;
std::atomic<long> g_gpuLotBuilds{0}, g_gpuChunkBuilds{0}, g_gpuRefusedLots{0};
double g_gpuLastMs = 0.0; // the render thread's time for the last GPU lot build (inputs, setup, passes)
bool g_gpuBegun = false;
// The device's state saved around the GPU passes of one call (once, however many builds)
struct GpuScope {
    IDirect3DDevice9* dev;
    bool mine = false;
    explicit GpuScope(IDirect3DDevice9* d) : dev(d) {}
    bool Begin() { // false: the device's state could not be saved, nothing was changed
        if (!g_gpuBegun) {
            if (!g_gpuEng->Begin(dev)) return false;
            g_gpuBegun = mine = true;
        }
        return true;
    }
    ~GpuScope() {
        if (mine) g_gpuEng->End(dev), g_gpuBegun = false;
    }
    GpuScope(const GpuScope&) = delete;
    GpuScope& operator=(const GpuScope&) = delete;
};
// A device reset: only the GPU path's DEFAULT objects go; the rooms, the CPU-built shades and the MANAGED uploads stay
void ShadeGpuPreReset(IDirect3DDevice9*) {
    if (g_gpuMode) {
        for (auto& [lot, m] : g_lotMasks) {
            if (m.texGpu) ReleaseCom(m.tex), m.texGpu = false, m.dirty = true;
            if (m.extGpu) {
                MarkLotChunkShades(m); // (its chunks made again without it until it is built again)
                DropExt(m);
                m.shadeKey = 0, m.queuedKey = 0, m.shadeAt = 0, m.dirty = true; // (asked again at its next check)
            }
        }
        for (auto& [key, c] : g_chunkShades) // (GPU chunks are all DEFAULT: made again whole at the next frame)
            if (c.tex) ReleaseCom(c.tex), c.full = true, c.dirty = true, c.changed = {};
    }
    if (g_gpuEng) g_gpuEng->ReleaseDefault();
}
// A GPU pass failed: the path is off for the session (the lots go to the worker from the next frame), unless the device is
// lost (a reset follows; the lot is asked again)
void ShadeGpuFail(IDirect3DDevice9* dev, const std::string& why) {
    if (FAILED(dev->TestCooperativeLevel())) return;
    g_gpuState = 2;
    g_gpuWhy = why;
    LOG_WARNING("[LotLightBridge] Lamp shade on lot ground: the GPU path is off for this session (" + why + "); the shade is built on the worker thread");
}
bool ShadeGpuReady(IDirect3DDevice9* dev) {
    if (g_gpuState) return g_gpuState == 1;
    if (!ShaderCache::PrecompileComplete()) return false; // (the CPU until the shaders are there)
    static const bool s_registered = (RenderCallbacks::preReset.Add(ShadeGpuPreReset), true);
    (void)s_registered;
    void* made[GroundShadeGpu::kShaderCount] = {};
    std::string err;
    bool ok = true;
    for (int i = 0; i < GroundShadeGpu::kShaderCount && ok; i++) {
        std::vector<DWORD> code;
        const auto id = static_cast<GroundShadeGpu::ShaderId>(i);
        ok = ShaderCache::Bytecode(kGroundShadeIds[i], code, &err) &&
             (GroundShadeGpu::IsVertex(id) ? SUCCEEDED(dev->CreateVertexShader(code.data(), reinterpret_cast<IDirect3DVertexShader9**>(&made[i])))
                                           : SUCCEEDED(dev->CreatePixelShader(code.data(), reinterpret_cast<IDirect3DPixelShader9**>(&made[i]))));
        if (!ok && err.empty()) err = std::string(GroundShadeGpu::EntryOf(id)) + " was refused by the device";
    }
    if (ok) {
        g_gpuEng = std::make_unique<GroundShadeGpu::Engine>(RtOutdoorLamps::DeviceCallsOfGame());
        ok = g_gpuEng->Init(dev, made, err);
    }
    for (void* p : made)
        if (p) static_cast<IUnknown*>(p)->Release();
    g_gpuState = ok ? 1 : 2;
    if (ok) {
        LOG_INFO(std::format("[LotLightBridge] Lamp shade on lot ground: built on the GPU (chunk shade {})", g_gpuEng->ChunkFormat() == D3DFMT_L8 ? "L8" : "A8R8G8B8"));
    } else {
        g_gpuEng.reset();
        g_gpuWhy = err;
        LOG_INFO("[LotLightBridge] Lamp shade on lot ground: built on the worker thread (" + err + ")");
    }
    return ok;
}
// The lot's mask drawn on the GPU from its ext texture (MakeMaskTexture)
bool ShadeGpuMask(IDirect3DDevice9* dev, LotMask& m) {
    if (!g_gpuMode || g_gpuState != 1 || !m.extTex) return false;
    GpuScope scope(dev);
    if (!scope.Begin()) return false; // (no state block: the CPU mask)
    D3DSURFACE_DESC d{};
    m.extTex->GetLevelDesc(0, &d);
    if (!m.texGpu) ReleaseCom(m.tex);
    std::string err;
    if (!g_gpuEng->BuildMask(dev, m.extTex, static_cast<int>(d.Width), static_cast<int>(d.Height), m.ox, m.oz, m.w, m.h, m.room, m.tex, err)) {
        ShadeGpuFail(dev, "a lot mask: " + err);
        return false;
    }
    m.texGpu = true;
    return true;
}
void WantShade(uint64_t lot, LotMask& m, const LotRect& r, DWORD now); // (below)
// One lot's shade on the GPU from the inputs the worker's build takes (ShadeTick); false: not built (the lot is asked again)
void ShadeGpuLot(GpuScope& scope, const ShadeWant& want) {
    const auto it = g_lotMasks.find(want.lot);
    if (it == g_lotMasks.end() || it->second.w != want.w || it->second.h != want.h) {
        g_shadeDropped.fetch_add(1, std::memory_order_relaxed); // the lot left, or its grid changed meanwhile
        return;
    }
    LotMask& m = it->second;
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    GpuShadeInputs gathered;
    if (!want.in) { // (no inputs kept with the key: gathered now)
        gathered.lamps = ShadeLamps(want.rect, &gathered.others, &gathered.live, true);
        gathered.grid = ShadeGrid(want.rect, want.w, want.h, gathered.lamps, gathered.ox, gathered.oz);
        if (!gathered.lamps.empty()) {
            float x0, z0, x1, z1;
            ShadeBox(want.rect, gathered.lamps, x0, z0, x1, z1);
            ShadeWalls(x0, z0, x1, z1, gathered.walls, gathered.patches, &g_shadeLastFences);
            if (DevSwitches::CanopyGroundShadow()) CrownsIn(x0, z0, x1, z1, gathered.crowns);
        }
    }
    GpuShadeInputs& src = want.in ? *want.in : gathered;
    const std::vector<GroundShadow::Lamp>& lamps = src.lamps;
    const std::vector<GroundShadow::Lamp>& others = src.others;
    const int ox = src.ox, oz = src.oz;
    GroundShadow::Grid grid = src.grid;
    grid.soft = TesterToggles::groundSoftEdges.load(std::memory_order_relaxed);
    std::vector<GroundShadow::Wall> walls = std::move(src.walls); // (the want is built once: its inputs are taken)
    const std::vector<WallOpenings::Patch>& patches = src.patches;
    const std::vector<Canopy::Ellipsoid>& crowns = src.crowns;
    g_shadeLastLamps = static_cast<int>(lamps.size());
    g_shadeLastWalls = static_cast<int>(walls.size());
    g_shadeLastPatches = static_cast<int>(patches.size());
    GroundShadeGpu::Inputs in;
    std::string why;
    const bool shades = !walls.empty() || !crowns.empty(); // (nothing shades: 255 everywhere, as the worker's)
    if (shades && !GroundShadeGpu::Prepare(grid, lamps, others, std::move(walls), patches, crowns, in, why)) {
        // on the worker until its occluders change (refusedKey, taken now); the refused try gives its slot back, so the worker's
        // build is asked for in this frame
        m.gpuRefused = true, m.refusedKey = 0;
        if (m.queuedKey == want.key) m.queuedKey = 0;
        m.shadeAt = 0; // (once per occluder change, RefusalHolds)
        g_gpuRefusedLots.fetch_add(1, std::memory_order_relaxed);
        static int s_logs = 0;
        if (!m.refusalLogged && s_logs < 64) {
            m.refusalLogged = true, s_logs++;
            LOG_INFO(std::format("[LotLightBridge] Lamp shade on lot ground: lot {:016X} is built on the worker thread ({})", want.lot, why));
        }
        g_gpuRefusedWhy = why;
        WantShade(want.lot, m, want.rect, GetTickCount());
        return;
    }
    if (shades && !scope.Begin()) { // (no state block: its old shade stays, asked again at its next check)
        if (m.queuedKey == want.key) m.queuedKey = 0;
        m.shadeKey = 0, m.shadeAt = 0, m.dirty = true;
        return;
    }
    const bool had = m.ext || m.extTex || !m.shade.empty(); // (a lot with nothing to shade before and now: its mask stays)
    MarkLotChunkShades(m); // (the chunks under its old shade)
    if (shades) {
        if (!m.extGpu) ReleaseCom(m.extTex); // (an uploaded CPU shade: a target is made)
        m.ext.reset();
        std::string err;
        if (!g_gpuEng->BuildLot(scope.dev, in, m.extTex, err, &m.shadesQuery)) {
            if (m.queuedKey == want.key) m.queuedKey = 0;
            m.shadeKey = 0, m.shadeAt = 0, m.dirty = true; // (asked again: no shade until then)
            DropExt(m);
            ShadeGpuFail(scope.dev, "a lot's build: " + err);
            return;
        }
        m.extGpu = true;
        m.extShades = -1;
        m.extGrid = grid, m.ox = ox, m.oz = oz;
        GridBox(grid, m.ex0, m.ez0, m.ex1, m.ez1);
        MarkLotChunkShades(m); // (and under its new shade)
    } else {
        DropExt(m);
    }
    m.shade.clear();
    m.shadeKey = want.key;
    if (m.queuedKey == want.key) m.queuedKey = 0;
    m.dirty = m.dirty || had || shades;
    g_shadeBuilt.fetch_add(1, std::memory_order_relaxed);
    g_gpuLotBuilds.fetch_add(1, std::memory_order_relaxed);
    QueryPerformanceCounter(&t1);
    g_gpuLastMs = m.gpuMs = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
    if (!kPublicBuild && m.changeSeen) {
        const DWORD now = GetTickCount();
        m.timing = LotShadeTiming{m.changeSeen, now, now, now, g_gpuLastMs, 0, want.lot, 0, true};
    }
    m.changeSeen = 0;
}
// A chunk's shade on the GPU from the lots' ext textures over it, over what changed (the whole chunk when it has no texture);
// a chunk no lot shades loses its texture
void ShadeGpuChunk(GpuScope& scope, const std::pair<int, int>& key) {
    const auto it = g_chunkShades.find(key);
    if (it == g_chunkShades.end()) return;
    ChunkShade& c = it->second;
    const float wx0 = key.first - kChunkSize * 0.5f, wz0 = key.second - kChunkSize * 0.5f;
    std::vector<GroundShadeGpu::ChunkSrc> srcs;
    for (auto& [lot, m] : g_lotMasks) {
        if ((!m.ext && !m.extTex) || m.extShades == 0) continue; // (a lot whose shade is 255 everywhere: none, as on the worker)
        if (m.ex1 < wx0 || m.ez1 < wz0 || m.ex0 > wx0 + kChunkSize || m.ez0 > wz0 + kChunkSize) continue;
        if (!m.extTex && !GroundShadeGpu::Engine::UploadExt(scope.dev, m.extGrid, m.ext->v, m.ext->w, m.extTex)) continue; // (a CPU build's)
        if (!m.extGpu) m.extShades = 1; // (a CPU build keeps its shade only when a texel is under 255)
        srcs.push_back(GroundShadeGpu::ChunkSrc{m.extTex, m.extGrid, GroundShadow::ChunkRectOf(wx0, wz0, m.ex0, m.ez0, m.ex1, m.ez1)});
    }
    const GroundShadow::TexRect whole{0, 0, kChunkShadeTexels - 1, kChunkShadeTexels - 1};
    const GroundShadow::TexRect r0 = c.tex && !c.full && !c.changed.Empty() ? GroundShadow::ChunkRectOf(wx0, wz0, c.changed.x0, c.changed.z0, c.changed.x1, c.changed.z1) : whole;
    c.dirty = false, c.building = false, c.changed = {}, c.flight = {};
    if (srcs.empty()) { // no lot shades it: the draw as before
        ReleaseCom(c.tex);
        g_chunkShades.erase(it);
        return;
    }
    if (!scope.Begin()) { // (no state block: its texture stays, made again whole at the next frame)
        c.dirty = true, c.full = true;
        return;
    }
    std::string err;
    if (!g_gpuEng->BuildChunk(scope.dev, srcs, wx0, wz0, r0, c.tex, err)) {
        ReleaseCom(c.tex);
        c.full = true, c.dirty = true;
        ShadeGpuFail(scope.dev, "a chunk's build: " + err);
        return;
    }
    c.full = false;
    g_gpuChunkBuilds.fetch_add(1, std::memory_order_relaxed);
    g_chunkShadeBuilds.fetch_add(1, std::memory_order_relaxed);
}
// (developer status) " | GPU: ..." after LotShadeStatusText
std::string ShadeGpuStatusText() {
    if (!g_gpuMode)
        return std::format(" | GPU: off ({})", g_gpuState == 2 ? g_gpuWhy
                                               : !TesterToggles::groundShadeGpu.load(std::memory_order_relaxed) ? std::string("Tester switch")
                                               : g_gpuState == 0 ? std::string("waiting for the shaders")
                                                                 : std::string("shade off"));
    const double gpuMs = g_gpuEng ? g_gpuEng->LastGpuMs() : -1.0;
    return std::format(" | GPU: {} lot builds (last {:.2f} ms render thread, {} GPU), {} chunk builds; on the worker: {} lot builds, {} lots over the shader's bounds{}",
                       g_gpuLotBuilds.load(), g_gpuLastMs, gpuMs >= 0.0 ? std::format("{:.3f} ms", gpuMs) : std::string("-"), g_gpuChunkBuilds.load(),
                       g_shadeBuilt.load() - g_gpuLotBuilds.load(), g_gpuRefusedLots.load(), g_gpuRefusedWhy.empty() ? std::string() : " (last: " + g_gpuRefusedWhy + ")");
}
// Once a frame at the first reader (ShadeApply): the path chosen, the queries read, the lots asked for and the chunks they
// changed built
void ShadeGpuFrame(IDirect3DDevice9* dev) {
    const bool want = g_shadeOn && TesterToggles::groundShadeGpu.load(std::memory_order_relaxed) && ShadeGpuReady(dev);
    if (want != g_gpuMode) {
        if (!kPublicBuild) LOG_INFO(want ? "[LotLightBridge] Lamp shade on lot ground: on the GPU" : "[LotLightBridge] Lamp shade on lot ground: on the worker thread");
        if (!want) { // (the GPU's DEFAULT targets go: every lot made again on the worker)
            ReleaseLotMasks();
            g_gpuMode = false;
            return;
        }
        // CPU to GPU: the lots keep their CPU shade until their next check (the gpu bit in the key); only the MANAGED chunks
        // go, made again on the GPU below from the lots' shades
        ReleaseChunkShades(); // (also drops the held lot result: asked again, its key was not set)
        g_shadeQueue.clear(); // (the worker's queued keys: asked again with the GPU key)
        g_shadeEpoch++;       // (the worker's builds in flight are dropped when they come back)
        g_lotsInFlight = 0;
        g_gpuMode = true;
        for (const auto& [lot, m] : g_lotMasks) MarkLotChunkShades(m);
    }
    if (!g_gpuMode || g_gpuState != 1) return;
    GpuScope scope(dev);
    // a lot that shades nothing leaves the chunks (a CPU build keeps no shade then)
    for (auto& [lot, m] : g_lotMasks)
        if (m.shadesQuery && m.extGpu && m.extShades < 0) {
            DWORD n = 0;
            const HRESULT hr = m.shadesQuery->GetData(&n, sizeof n, 0);
            if (hr == S_FALSE) continue;
            m.extShades = hr != S_OK || n > 0 ? 1 : 0;
            if (!m.extShades) MarkLotChunkShades(m);
        }
    for (size_t i = 0, built = 0; i < g_shadeQueue.size() && built < kGpuLotsPerFrame && g_gpuState == 1;) {
        if (!g_shadeQueue[i].gpu) {
            i++;
            continue;
        }
        const ShadeWant w = g_shadeQueue[i];
        g_shadeQueue.erase(g_shadeQueue.begin() + static_cast<ptrdiff_t>(i));
        ShadeGpuLot(scope, w);
        built++;
    }
    std::vector<std::pair<int, int>> dirty;
    for (const auto& [key, c] : g_chunkShades)
        if (c.dirty) dirty.push_back(key);
    for (const auto& key : dirty)
        if (g_gpuState == 1) ShadeGpuChunk(scope, key);
}

// Render thread, once a frame at the first draw that reads a lot's mask or a chunk's shade: the held lot shade shown with
// its chunks' texels when they are all back (or after kHoldMaxMs), else one chunk's texels with no held shade. At most one
// chunk upload a frame, or one lot's chunks together.
extern uint32_t g_roomMapFrame; // (below: OnPresent counts frames)
void ShadeApply(IDirect3DDevice9* dev) {
    static uint32_t s_frame = 0;
    if (s_frame == g_roomMapFrame) return;
    s_frame = g_roomMapFrame;
    ShadeGpuFrame(dev); // (GPU)
    if (g_pend.active) {
        const bool all = g_pend.ready.size() >= g_pend.chunks.size();
        if (all || GetTickCount() - g_pend.at > kHoldMaxMs) {
            std::vector<ShadeResult> ready = std::move(g_pend.ready);
            g_pend.ready.clear();
            for (const auto& key : g_pend.chunks) // (a missing one: dropped, made again at its next draw)
                if (const auto c = g_chunkShades.find(key); c != g_chunkShades.end() &&
                    std::none_of(ready.begin(), ready.end(), [&](const ShadeResult& q) { return q.chunkKey == key && q.gen == c->second.gen; }))
                    ForgetChunkBuilds(c->second);
            for (ShadeResult& r : ready) ApplyChunkResult(dev, r);
            CommitPending();
            return;
        }
    }
    while (!g_chunkReady.empty()) {
        ShadeResult r = std::move(g_chunkReady.front());
        g_chunkReady.erase(g_chunkReady.begin());
        const auto it = g_chunkShades.find(r.chunkKey);
        if (it == g_chunkShades.end() || r.gen != it->second.gen) continue; // (dropped: no upload)
        ApplyChunkResult(dev, r);
        break;
    }
}
// The lot's shade is wanted with these inputs: queued (or its queued entry updated); a running build of an older key is dropped
// (14/10: the built key is set when the build is applied, the queued one apart, so a dropped or cancelled build is asked
// again; a running build is not cancelled by a key change: it finishes and the new one follows)
void WantShade(uint64_t lot, LotMask& m, const LotRect& r, DWORD now) {
    // a drag the Classic rules hold (DragLite::ClassicHolding: Classic lamp lighting, or with Instant a lamp the game solves):
    // the ground keeps the lamp where it was until the release (the terrain relight and the rooms wait for it), so its shade
    // does too. A lot on the GPU path is not held: TerrainStamps draws the dragged lamp's ground light where it is now, so its
    // walls' shadows follow it (a held shade left them where the lamp was, under its light now)
    const bool held = DragLite::ClassicHolding();
    if (held) g_classicHeldAt = now | 1;
    m.rect = r;
    if (m.shadeKey && held && !(g_gpuMode && !m.gpuRefused)) return;
    size_t live = 0, moving = 0;
    uint64_t occ = 0;
    bool gpu = g_gpuMode && !m.gpuRefused;
    auto in = gpu ? std::make_shared<GpuShadeInputs>() : nullptr;
    uint64_t key = ShadeKey(r, m.w, m.h, &live, gpu, &moving, in.get(), &occ);
    if (g_gpuMode && m.gpuRefused && !RefusalHolds(m.refusedKey, occ)) { // its occluders changed: the shader's bounds are checked again
        m.gpuRefused = false, gpu = true;
        moving = 0;
        in = std::make_shared<GpuShadeInputs>();
        key = ShadeKey(r, m.w, m.h, &live, true, &moving, in.get());
    }
    m.moving = moving > 0;
    if (!kPublicBuild && key != m.shadeKey && !m.changeSeen) m.changeSeen = now | 1; // (2.15.3, developer log)
    if (key == m.shadeKey || key == m.queuedKey) return;
    // (GPU: a drag's steps are built as they come, at most once a frame; at rest as before)
    if (m.shadeAt && now - m.shadeAt < kShadeMinEveryMs && !(gpu && DragLite::Engaged())) return; // again at a later check
    m.shadeAt = now;
    for (ShadeWant& q : g_shadeQueue)
        if (q.lot == lot) {
            q = ShadeWant{lot, key, r, m.w, m.h, live, gpu, in};
            m.queuedKey = key;
            return;
        }
    if (g_shadeQueue.size() < 64) {
        g_shadeQueue.push_back(ShadeWant{lot, key, r, m.w, m.h, live, gpu, std::move(in)});
        m.queuedKey = key;
        return;
    }
    m.queuedKey = 0; // (asked again at a later check)
    g_shadeDropped.fetch_add(1, std::memory_order_relaxed);
    static bool s_logged = false;
    if (!s_logged && !kPublicBuild) {
        s_logged = true;
        LOG_INFO("[LotLightBridge] Lamp shade on lot ground: the build queue is full (64 lots); more lots wait for a later check");
    }
}
// (14/10) more than kMaxLotMasks lots: the ones no draw asked for in the last 30 s go, oldest first (before, every lot's
// mask and shade went at once at 257 lots, and the shades of every visible lot flashed off together)
constexpr size_t kMaxLotMasks = 256;
void EvictLotMasks() {
    if (g_lotMasks.size() <= kMaxLotMasks) return;
    static DWORD s_evictedAt = 0; // (14/10 review: at most once a frame; each call sorts every lot)
    const DWORD frame = g_lotDrawTick.load(std::memory_order_relaxed);
    if (s_evictedAt == frame) return;
    s_evictedAt = frame;
    const DWORD now = GetTickCount();
    std::vector<std::pair<DWORD, uint64_t>> old;
    for (const auto& [lot, m] : g_lotMasks)
        if (now - m.lastUse > 30000) old.emplace_back(now - m.lastUse, lot);
    std::sort(old.begin(), old.end(), std::greater<>());
    const size_t target = kMaxLotMasks * 3 / 4;
    for (const auto& [age, lot] : old) {
        if (g_lotMasks.size() <= target) break;
        const auto it = g_lotMasks.find(lot);
        if (g_pend.active && g_pend.lot == lot) DropPending(); // (2.15.3)
        MarkLotChunkShades(it->second);
        ReleaseLotMask(it->second);
        g_lotMasks.erase(it);
        std::erase_if(g_shadeQueue, [lot](const ShadeWant& q) { return q.lot == lot; });
    }
    if (g_lotMasks.size() > kMaxLotMasks * 2) ReleaseLotMasks(); // (every lot drawn in the last 30 s: as before, all at once)
}
// The texture from the room mask and the shade (255 inside rooms, and everywhere while no shade was built)
bool ShadeGpuMask(IDirect3DDevice9* dev, LotMask& m); // (the GPU path, below)
bool MakeMaskTexture(IDirect3DDevice9* dev, LotMask& m) {
    if (m.w <= 0 || m.h <= 0 || m.room.size() != static_cast<size_t>(m.w) * m.h) return false;
    m.dirty = false; // a failure waits for the next change or check (the room mask is read again: sig 0)
    // (GPU) a shade built on the GPU: the same texels drawn there from its ext texture (a failure: no shade, as before one is built)
    if (!(g_shadeOn && m.extGpu && m.extTex && ShadeGpuMask(dev, m))) {
        const bool shaded = g_shadeOn && m.shade.size() == m.room.size();
        IDirect3DTexture9* tex = nullptr;
        D3DLOCKED_RECT lr;
        if (FAILED(dev->CreateTexture(m.w, m.h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || FAILED(tex->LockRect(0, &lr, nullptr, 0))) {
            if (tex) tex->Release();
            m.sig = 0;
            return false;
        }
        for (int y = 0; y < m.h; y++) {
            DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch);
            for (int x = 0; x < m.w; x++) {
                const size_t i = static_cast<size_t>(y) * m.w + x;
                const DWORD l = m.room[i];
                const DWORD a = shaded && l ? m.shade[i] : 255u;
                row[x] = a << 24 | l << 16 | l << 8 | l;
            }
        }
        tex->UnlockRect(0);
        if (m.tex) m.tex->Release();
        m.tex = tex;
        m.texGpu = false;
    }
    m.dirty = false;
    g_maskBuilds.fetch_add(1, std::memory_order_relaxed);
    if (!kPublicBuild && m.timing.seen) { // (2.15.3) the in-game time from a change of the lot's inputs to its new shade shown
        const LotShadeTiming t = m.timing;
        m.timing = {};
        const auto ms = [](DWORD from, DWORD to) { return static_cast<long>(to - from); };
        if (g_shadeTimingLogs < 400) {
            g_shadeTimingLogs++;
            if (t.gpu)
                LOG_INFO(std::format("[LotLightBridge] Lamp shade on lot ground: lot {:016X} shown {} ms after its inputs changed (seen at a check; built on the GPU "
                                     "{} ms after, {:.2f} ms of the render thread, with its chunks; {} ms to its draw){}",
                                     t.lot, ms(t.seen, GetTickCount()), ms(t.seen, t.sent), t.buildMs, ms(t.applied, GetTickCount()),
                                     g_shadeTimingLogs == 400 ? " (last such line)" : ""));
            else
                LOG_INFO(std::format("[LotLightBridge] Lamp shade on lot ground: lot {:016X} shown {} ms after its inputs changed (seen at a check every 100 ms; then {} ms to "
                                     "its build sent, {} ms building on the worker, {} ms to taken, {} ms held for its {} chunks, {} ms to its draw; {} moving lamps in its "
                                     "total only){}",
                                     t.lot, ms(t.seen, GetTickCount()), ms(t.seen, t.sent), static_cast<long>(t.buildMs + 0.5), ms(t.sent, t.taken), ms(t.taken, t.applied),
                                     t.chunks, ms(t.applied, GetTickCount()), t.live, g_shadeTimingLogs == 400 ? " (last such line)" : ""));
        }
    }
    return true;
}
IDirect3DTexture9* LotMaskTexture(IDirect3DDevice9* dev, const LotRect& rect);
// rows = mask uv from the draw's terrain uv (as LotEdgeConstants, divided by the lot's size); the lot's texture or white
IDirect3DTexture9* LotMaskForImpl(IDirect3DDevice9* dev, const float k[4], const float c15[4], const float c8[4], const float c10[4], const LotRect* r, float rows[8]) {
    for (int i = 0; i < 8; i++) rows[i] = 0.0f;
    rows[2] = rows[6] = 0.5f;
    if (!r) return WhiteMask(dev);
    const double a = c8[0], b = c8[2], c = c10[0], d = c10[2];
    const double det = a * d - b * c;
    if (ApexMath::Fabs(det) < 1e-4 || ApexMath::Fabs(k[0]) < 1e-9f || ApexMath::Fabs(k[1]) < 1e-9f || r->w <= 0 || r->d <= 0) return WhiteMask(dev);
    const double sx = 1.0 / k[0], sz = 1.0 / k[1];
    const double ox = c15[0] - k[2] * sx - c8[3], oz = c15[2] - k[3] * sz - c10[3];
    rows[0] = static_cast<float>(d * sx / det / r->w);
    rows[1] = static_cast<float>(-b * sz / det / r->w);
    rows[2] = static_cast<float>((d * ox - b * oz) / det / r->w);
    rows[4] = static_cast<float>(-c * sx / det / r->d);
    rows[5] = static_cast<float>(a * sz / det / r->d);
    rows[6] = static_cast<float>((-c * ox + a * oz) / det / r->d);
    return LotMaskTexture(dev, *r);
}
// The lot's mask texture (room mask, lamp shade in alpha), checked again every 500 ms; white while it has none
// (left_lot_release) The texture of a lot no draw asked for in kIdleMaskMs (managed: a copy in RAM besides video memory) is
// given back; its room mask and lamp shade stay, so its next draw makes the same texels again at once (LotMaskTexture:
// dirty -> MakeMaskTexture from m.room and m.shade, in that same draw) and the shade on the world grass (m.ext) is untouched.
// Render thread, every 10 s.
void ReleaseIdleMaskTextures() {
    constexpr DWORD kIdleMaskMs = 120000;
    static DWORD s_at = 0;
    const DWORD now = GetTickCount();
    if (!DevSwitches::LeftLotRelease() || (s_at && now - s_at < 10000)) return;
    s_at = now | 1;
    uint64_t bytes = 0;
    int n = 0;
    for (auto& [lot, m] : g_lotMasks)
        if (m.tex && now - m.lastUse > kIdleMaskMs) {
            m.tex->Release();
            m.tex = nullptr;
            m.dirty = true;
            bytes += static_cast<uint64_t>(m.w) * m.h * 4;
            n++;
        }
    if (n) ApexMemory::NoteReleased("Lot shade: mask textures of lots not drawn for 2 minutes (made again at their next draw)", bytes);
}
IDirect3DTexture9* LotMaskTexture(IDirect3DDevice9* dev, const LotRect& rect) {
    const LotRect* const r = &rect;
    const uint64_t lot = (static_cast<uint64_t>(r->lotHi) << 32) | r->lotLo;
    ShadeApply(dev); // (2.15.3: a held shade is shown with its chunks before any draw of the frame reads it)
    LotMask& m = g_lotMasks[lot];
    const DWORD now = GetTickCount();
    m.lastUse = now;
    // (14/10: every 500 ms; a lot with no texture yet every 100 ms, not at every draw: its ground mask is a walk of the
    // game's memory)
    if (!m.checked || now - m.checked >= (m.tex ? 500u : 100u)) {
        m.checked = now;
        LevelLightShare::GroundMask gm;
        if (LevelLightShare::LotGroundMask(lot, m.tex ? m.sig : 0, gm) && gm.w > 0 && gm.h > 0 && gm.px.size() == static_cast<size_t>(gm.w) * gm.h) {
            if (gm.w != m.w || gm.h != m.h) { // another grid: the old shade does not fit
                if (g_pend.active && g_pend.lot == lot) DropPending(); // (2.15.3: nor the held one)
                m.shade.clear();
                MarkLotChunkShades(m);
                DropExt(m);
            }
            m.w = gm.w;
            m.h = gm.h;
            m.room = std::move(gm.px);
            m.sig = gm.sig;
            m.dirty = true;
        }
    }
    // the shade's inputs every kShadeCheckMs while a fence group changed since the lot's last check or a lamp is dragged,
    // else every 500 ms: at the room mask's 500 ms a fence edit or a lamp step waited up to that long to be seen, then up to
    // kShadeMinEveryMs more (log: "500 ms to its build sent"), the light in steps; at rest the key (every bake lamp, the
    // walls' copy) is not worked out more often than before
    // (the fast checks go on 200 ms past the drag, so one of them sees the key at rest when the drag hold and the moving lamp end)
    FenceGridUpdate(); // (the walls' set generation; once a frame)
    const bool changing = m.fenceGenSeen != g_fenceSetGen || DragLite::Engaged() || DragLite::StepWithin(DragLite::kStillMs + 2 * kShadeCheckMs);
    // (GPU) a lot a dragged lamp moves over: every frame, so its walls' shadows follow the lamp (built at the next frame's first
    // reader with its chunks); a lot whose GPU build took over kEveryFrameMaxMs follows it at kShadeCheckMs
    constexpr double kEveryFrameMaxMs = 2.0;
    const bool everyFrame = g_gpuMode && !m.gpuRefused && m.moving && DragLite::Engaged() && m.gpuMs < kEveryFrameMaxMs && m.shadeFrame != g_roomMapFrame;
    if (!m.shadeChecked || everyFrame || now - m.shadeChecked >= (changing ? kShadeCheckMs : 500u)) {
        m.shadeChecked = now;
        m.shadeFrame = g_roomMapFrame;
        m.fenceGenSeen = g_fenceSetGen;
        // the shade's grid is the room mask's (4 texels a metre over room 0's tiles); the lot rectangle must agree with it
        if (g_shadeOn && m.w > 0 && m.w == static_cast<int>(std::lround(r->w * GroundShadow::kTexelsPerMetre)) &&
            m.h == static_cast<int>(std::lround(r->d * GroundShadow::kTexelsPerMetre)))
            WantShade(lot, m, *r, now);
    }
    if (m.dirty) MakeMaskTexture(dev, m);
    if (!m.tex) {
        g_maskWhite.fetch_add(1, std::memory_order_relaxed);
        return WhiteMask(dev);
    }
    return m.tex;
}
IDirect3DTexture9* LotMaskFor(IDirect3DDevice9* dev, const float k[4], const float c15[4], const float c8[4], const float c10[4], const LotRect* r, float rows[8]) {
    EvictLotMasks();
    return LotMaskForImpl(dev, k, c15, c8, c10, r, rows);
}
std::string LotShadeStatusText() {
    return std::format("{} | lots shaded {}, builds dropped {} (inputs changed or lot gone), queued {}{} | last build: {} lamps, {} walls ({} of garden walls and fences, {} noted, gates filling a fence gap {} of {}), {:.1f} ms on the worker "
                       "(longest {:.1f} ms), darkest texel {:.0f}%, {} wall cells with an opening or a lower top | wall tests {} (crossing a wall through an opening or "
                       "over a lower cell {}) | world grass around lots: {} chunks shaded, {} chunk builds (last {:.1f} ms, {} KB uploaded){}",
                       g_shadeOn ? "on" : "off", g_shadeBuilt.load(), g_shadeDropped.load(), g_shadeQueue.size(), g_lotsInFlight ? " (building)" : "",
                       g_shadeLastLamps, g_shadeLastWalls, g_shadeLastFences, g_fenceWalls.load(), g_gates.size(), g_gatesFilled.load(), g_shadeLastMs, g_shadeMaxMs, g_shadeLastMin * 100.0f, g_shadeLastPatches, g_shadeTests,
                       g_shadeThrough, g_chunkShades.size(), g_chunkShadeBuilds.load(), g_chunkShadeLastMs, (g_chunkShadeLastBytes + 1023) / 1024,
                       g_pend.active ? ", a lot's new shade held for its chunks" : "") +
           ShadeGpuStatusText();
}

// ---- The same shade on the outdoor floors of story 0 (13/10, F7 2026-10-13 08-16-00: a paved path behind a free-standing
// wall was fully lit by the garden post on the other side while the grass beside it was shaded). Their lamp term max(floor
// map, atlas) has no wall test: the floor map is room 0's solve, and level_light_share tests walls for outdoor floor texels
// from story 1 up only (MaskedFloorRoom0); the atlas has none. The floor shaders multiply that term by 1 + gate (M - 1)
// (ShaderPatches FloorPatch::shadeSampler / shadeConst), M = this mask's alpha, gate = 1 within about 1 m of the lot's ground
// (GroundShadow::FloorShadeRows): the grass's own factor, nothing more (the room-0 solve itself is unchanged: shading it as
// well would shade the grass twice through the lot map). The floor's lot: its world rows (the vertex shader's c[k], c[k + 2])
// matched as the lot pass's (FindLotRect), else a lot with the same rotation whose rectangle holds the rows' origin. No lot,
// or the shade off: gate 0 and the white mask (the floor as before). Render thread.
std::atomic<long> g_floorShadeLot{0}, g_floorShadeNoLot{0};
// (2.15.3) The last answer, by the exact bits of everything it reads, while the list is the same: a story's floor draws
// come with the same lot matrix one after the other
struct LotMemo {
    uint32_t in[6] = {};
    uint32_t gen = 0;
    const LotRect* r = nullptr;
};
const LotRect* FindFloorLotImpl(const float c8[4], const float c10[4]);
const LotRect* FindFloorLot(const float c8[4], const float c10[4]) {
    static LotMemo s_memo;
    uint32_t in[6];
    std::memcpy(&in[0], &c8[0], 4), std::memcpy(&in[1], &c8[2], 8), std::memcpy(&in[3], &c10[0], 4), std::memcpy(&in[4], &c10[2], 8);
    if (s_memo.gen == g_lotRectsGen && std::memcmp(s_memo.in, in, sizeof in) == 0) return s_memo.r;
    const LotRect* r = FindFloorLotImpl(c8, c10);
    std::memcpy(s_memo.in, in, sizeof in);
    s_memo.gen = g_lotRectsGen, s_memo.r = r;
    return r;
}
const LotRect* FindFloorLotImpl(const float c8[4], const float c10[4]) {
    if (const LotRect* r = FindLotRect(c8, c10)) return r;
    for (const LotRect& r : g_lotRects) {
        if (ApexMath::Fabs(r.m0 - c8[0]) >= 2e-3f || ApexMath::Fabs(r.m8 - c8[2]) >= 2e-3f || ApexMath::Fabs(r.m2 - c10[0]) >= 2e-3f || ApexMath::Fabs(r.m10 - c10[2]) >= 2e-3f) continue;
        const double det = static_cast<double>(r.m0) * r.m10 - static_cast<double>(r.m8) * r.m2;
        if (ApexMath::Fabs(det) < 1e-6) continue;
        const double dx = c8[3] - r.tx, dz = c10[3] - r.tz;
        const double lx = (r.m10 * dx - r.m8 * dz) / det, lz = (-r.m2 * dx + r.m0 * dz) / det;
        if (lx > -0.5 && lz > -0.5 && lx < r.w + 0.5 && lz < r.d + 0.5) return &r;
    }
    return nullptr;
}
// The lot whose rectangle holds the world point (x, z), any rotation (instanced groups: their centre); null when none
std::atomic<long> g_fenceShadeLot{0}, g_fenceShadeNoLot{0};
const LotRect* FindLotAt(float x, float z) {
    static float s_x = 0.0f, s_z = 0.0f;
    static uint32_t s_gen = 0;
    static const LotRect* s_r = nullptr;
    if (s_gen == g_lotRectsGen && std::memcmp(&s_x, &x, 4) == 0 && std::memcmp(&s_z, &z, 4) == 0) return s_r;
    const LotRect* found = nullptr;
    for (const LotRect& r : g_lotRects) {
        const double det = static_cast<double>(r.m0) * r.m10 - static_cast<double>(r.m8) * r.m2;
        if (ApexMath::Fabs(det) < 1e-6) continue;
        const double dx = x - r.tx, dz = z - r.tz;
        const double lx = (r.m10 * dx - r.m8 * dz) / det, lz = (-r.m2 * dx + r.m0 * dz) / det;
        if (lx >= 0.0 && lz >= 0.0 && lx <= r.w && lz <= r.d) {
            found = &r;
            break;
        }
    }
    s_x = x, s_z = z, s_gen = g_lotRectsGen, s_r = found;
    return found;
}
GroundShadow::Grid LotGrid(const LotRect& r) {
    GroundShadow::Grid g;
    g.w = static_cast<int>(std::lround(r.w * GroundShadow::kTexelsPerMetre));
    g.h = static_cast<int>(std::lround(r.d * GroundShadow::kTexelsPerMetre));
    g.m0 = r.m0, g.m2 = r.m2, g.m8 = r.m8, g.m10 = r.m10, g.tx = r.tx, g.tz = r.tz, g.ty = r.ty;
    return g;
}
// Binds a floor draw's shade (its patch's sampler and 3 constants) for the draw and puts both back after it. worldK = the
// first world row of the game vertex shader the draw runs with; xzScale = 2 where the shader reads world xz / 2. The second
// constructor takes the lot itself (instanced groups: the lot under their centre) and the counters to add the draw to.
class FloorShadeBind {
public:
    // (2.15.3) exitGate: the copy takes the indoor light on the ground (FloorPatch::exitLight) and that option is active: its
    // ground gate is set even with the shade off (over the white mask), since the gate also says where the map's alpha is
    // the indoor light (story 0) rather than the walls' blocked share (the stories above)
    FloorShadeBind(IDirect3DDevice9* dev, const ShaderPatches::FloorPatch& f, int worldK, float xzScale, bool exitGate = false)
        : FloorShadeBind(dev, f.shadeSampler, f.shadeConst, f.shadeSampler >= 0 && f.shadeConst >= 0 ? LotFromRows(dev, worldK) : nullptr, xzScale, g_floorShadeLot,
                         g_floorShadeNoLot, 0.0f, exitGate) {}
    FloorShadeBind(IDirect3DDevice9* dev, int sampler, int constant, const LotRect* lot, float xzScale, std::atomic<long>& withLot, std::atomic<long>& noLot,
                   float faceReach = 0.0f, bool exitGate = false)
        : dev_(dev) {
        if (sampler < 0 || constant < 0) return;
        lot_ = lot;
        float rows[12];
        const bool gate = g_shadeOn || exitGate;
        on_ = GroundShadow::FloorShadeRows(lot_ ? LotGrid(*lot_) : GroundShadow::Grid{}, xzScale, gate, rows) && g_shadeOn;
        rows[10] = faceReach; // the fences' copy only (PatchInstancedLamps); the floors' never read it
        ApexUtil::CountOne(lot_ ? withLot : noLot);
        EvictLotMasks();
        IDirect3DTexture9* const tex = on_ ? LotMaskTexture(dev, *lot_) : WhiteMask(dev);
        c_ = static_cast<UINT>(constant);
        dev->GetPixelShaderConstantF(c_, old_, 3);
        SetPsConst(dev, c_, rows, 3);
        bind_.emplace(dev, static_cast<DWORD>(sampler), tex, D3DTEXF_NONE);
        active_ = true;
    }
    ~FloorShadeBind() {
        bind_.reset();
        if (active_) SetPsConst(dev_, c_, old_, 3);
    }
    FloorShadeBind(const FloorShadeBind&) = delete;
    FloorShadeBind& operator=(const FloorShadeBind&) = delete;
    // developer capture text (LightProbe)
    std::string Text() const {
        if (!active_) return "ground lamp shade: none (no world y, or no sampler to spare in the shader)";
        if (!lot_) return "ground lamp shade: lot NOT found (white, gate 0)";
        return std::format("ground lamp shade: lot {:08X}{:08X}, ground y {:.2f} (gate 1 within {:.2f} m, 0 from {:.2f} m){}", lot_->lotHi, lot_->lotLo, lot_->ty,
                           GroundShadow::kFloorGateFull, GroundShadow::kFloorGateNone, on_ ? "" : ", OFF (Buildings block light on objects)");
    }

private:
    static const LotRect* LotFromRows(IDirect3DDevice9* dev, int worldK) {
        float w[12] = {};
        return worldK >= 0 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(worldK), w, 3)) ? FindFloorLot(&w[0], &w[8]) : nullptr;
    }
    IDirect3DDevice9* dev_;
    std::optional<SamplerBind> bind_;
    const LotRect* lot_ = nullptr;
    float old_[12] = {};
    UINT c_ = 0;
    bool active_ = false, on_ = false;
};

// ---- Outdoor walls. Their lamp light is only the game's baked wall atlas (room solve, lamps x k2 = 0.075), much
// dimmer than the rig lamps objects get, so walls look darker than the objects in front of them. The
// pixel shaders of the game's ExteriorWall technique (Shaders_Win32.precomp) add it with "texld rA, vT, s2" then
// "mad rB.xyz, rA, cK.x, rC"; K differs per variant (in others c3.x is the bloom threshold). wall_lamp_table.h lists
// every ExteriorWall pixel shader by size + FNV-1a (32-bit, over DWORDs) with its K, generated offline; a draw with
// one of them gets cK.x multiplied by "Forca nas paredes". No shader is changed; interior walls are never in the table.
std::unordered_map<IDirect3DPixelShader9*, DWORD> g_wallConst;
std::atomic<float> g_wallGain{1.0f};
std::atomic<bool> g_wallEnabled{false};

int WallLampConst(const DWORD* t, size_t bytes) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < bytes / 4; i++) h = (h ^ t[i]) * 16777619u;
    for (const WallLampEntry& e : kWallLampTable)
        if (e.size == bytes && e.hash == h) return static_cast<int>(e.constant);
    return -1;
}

// Outdoor floors lit only by their baked floor map (floor_atlas_table.h; nearly black in summer, LightProbe-m61).
bool IsFloorAtlasPs(const DWORD* t, size_t bytes) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < bytes / 4; i++) h = (h ^ t[i]) * 16777619u;
    for (const FloorAtlasEntry& e : kFloorAtlasTable)
        if (e.size == bytes && e.hash == h) return true;
    return false;
}

// Every shader we classify is pinned (AddRef) until Shutdown: all caches here are keyed by the shader pointer, and a
// released shader's address could otherwise be reused by a new one that would then get the old one's class or patched
// copy (review 25/09).
std::vector<IUnknown*> g_pinned;
// Exact full-day cinema/theatre facade shaders. Keep them as orthogonal tags rather than a PsClass so their normal
// object classification and existing dispatch behaviour stay intact. The map stores the one constant that only controls
// the luminance-derived bloom alpha; the second set marks the tiny centre-panel variant for an extra primitive-count guard.
std::unordered_map<IDirect3DPixelShader9*, DWORD> g_cinemaMarqueeDayPs;
std::unordered_set<IDirect3DPixelShader9*> g_cinemaMarqueePanelDayPs;

std::vector<DWORD> ShaderCode(IDirect3DPixelShader9* ps);
PsClass Classify(IDirect3DPixelShader9* ps) {
    if (!ps) return PsClass::Other;
    auto it = g_classCache.find(ps);
    if (it != g_classCache.end()) return it->second;
    PsClass c = PsClass::Other;
    uint16_t declaredSamplers = 0;
    bool ps3 = false;
    UINT size = 0;
    if (SUCCEEDED(ps->GetFunction(nullptr, &size)) && size >= 8 && size < 65536) {
        std::vector<BYTE> code(size);
        if (SUCCEEDED(ps->GetFunction(code.data(), &size))) {
            ps3 = size >= 4 && *reinterpret_cast<const DWORD*>(code.data()) == 0xFFFF0300u;
            if (RoomMapPadding::IsBasisPs(reinterpret_cast<const DWORD*>(code.data()), size / 4)) g_basisPs.insert(ps); // reads the room basis maps
            {
                const auto* t = reinterpret_cast<const DWORD*>(code.data());
                const size_t n = size / 4;
                for (size_t k = 0; k + 2 < n; k++) // dcl + sampler register token (as RoomMapPadding::NoteDraw)
                    if ((t[k] & 0xFFFF) == 0x001F && (((t[k + 2] >> 28) & 7) | (((t[k + 2] >> 11) & 3) << 3)) == 10 && (t[k + 2] & 0x7FF) < 16)
                        declaredSamplers |= static_cast<uint16_t>(1u << (t[k + 2] & 0x7FF));
                std::vector<DWORD> tokens(n);
                std::memcpy(tokens.data(), code.data(), n * 4);
                if (ShaderPatches::IsRoomMapPs(tokens)) g_roomMapPs.insert(ps); // reads a room light map (Smooth light maps)
            }
            const bool cinemaMainDay = IsShader(kCinemaMarqueeDayPs, code.data(), size);
            const bool cinemaMainNight = IsShader(kCinemaMarqueeNightPs, code.data(), size);
            const bool cinemaMain = cinemaMainDay || cinemaMainNight;
            const bool cinemaPanelDay = IsShader(kCinemaMarqueePanelDayPs, code.data(), size);
            const bool cinemaPanelNight = IsShader(kCinemaMarqueePanelNightPs, code.data(), size);
            const bool cinemaPanel = cinemaPanelDay || cinemaPanelNight;
            if (cinemaMain || cinemaPanel) {
                std::vector<DWORD> tokens(size / 4);
                std::memcpy(tokens.data(), code.data(), size);
                const int threshold = ShaderPatches::BloomThresholdConst(tokens);
                if (threshold >= 0) {
                    g_cinemaMarqueeDayPs[ps] = static_cast<DWORD>(threshold);
                    if (cinemaPanel) g_cinemaMarqueePanelDayPs.insert(ps);
                } else {
                    LOG_WARNING(std::format("[LotLightBridge] Cinema bloom guard: exact PS {:08X}/{} found but its isolated bloom threshold was not proven",
                                            ShaderHash(code.data(), size), size));
                }
            }
            if (IsShader(kLotLightPs, code.data(), size)) c = PsClass::LotLight;
            else if (IsShader(kLotLightRainPs, code.data(), size)) {
                c = PsClass::LotLight;
                g_wetLotPs.insert(ps); // drawn with the wet replacement
                static bool logged = false;
                if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Rain: wet lot light pass seen (replaced with its wet darkening kept)"); }
            }
            else if (IsShader(kLotLightTermPs, code.data(), size)) {
                c = PsClass::LotLight;
                g_termLotPs.insert(ps); // drawn with the TERM replacement
                static bool logged = false;
                if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Lot light pass replaced by another mod seen (its extra s15 term kept)"); }
            }
            else if (IsShader(kWorldMultiLightPs, code.data(), size) || IsShader(kWorldMultiLightRainPs, code.data(), size)) {
                c = PsClass::WorldMultiLight; // the rain variant reads the lamp map and c3.x the same way; its wet tail uses only c5/c6
                g_worldSamplers[ps] = 1u << 2; // only s2 is the lamp map; s1 is the normal map
                if (size == kWorldMultiLightRainPs.size) {
                    static bool logged = false;
                    if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Rain: wet world terrain light pass seen"); }
                }
            }
            else if (ShaderStructure::Match m; ShaderStructure::MatchId(reinterpret_cast<const uint32_t*>(code.data()), size / 4, kLotLightStruct, m)) {
                // another variant of the lot light pass (other weather, season or game build): same body, so the same replacement
                c = PsClass::LotLight;
                const bool wet = m.tail == ShaderStructure::Tail::Wet && m.wetScale == 5 && m.wetMix == 6;
                if (wet) g_wetLotPs.insert(ps);
                LOG_INFO(std::format("[LotLightBridge] Lot light pass: variant recognised by its structure (pixel shader {}, {} bytes, {})", static_cast<void*>(ps), size,
                                     wet ? "wet tail kept" : m.tail == ShaderStructure::Tail::Dry ? "same as the dry pass" : "its extra colour step is not reproduced"));
            }
            else if (ShaderStructure::Match m; ShaderStructure::MatchId(reinterpret_cast<const uint32_t*>(code.data()), size / 4, kWorldMultiLightStruct, m)) {
                c = PsClass::WorldMultiLight; // Apex patches the game's own shader here, so any tail is kept as it is
                g_worldSamplers[ps] = 1u << 2;
                LOG_INFO(std::format("[LotLightBridge] World terrain light pass: variant recognised by its structure (pixel shader {}, {} bytes)", static_cast<void*>(ps), size));
            }
            else if (IsShader(kWorldCompactPs, code.data(), size)) {
                c = PsClass::WorldCompact;
                g_worldSamplers[ps] = 1u << 3; // exact captured compact variant: only s3 is the lamp map
            }
            else if (IsShader(kObjectRigPs, code.data(), size)) c = PsClass::ObjectRig;
            else if (IsShader(kRoofPs, code.data(), size)) c = PsClass::Roof;
            else if (IsShader(kLakePs, code.data(), size)) c = PsClass::Lake;
            else if (IsShader(kLakePs2, code.data(), size)) {
                c = PsClass::Lake;
                static bool logged = false;
                if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Water: second lake shader seen (sun shadow without a depth compare)"); }
            }
            else if (IsShader(kLakeRainPs, code.data(), size) || IsShader(kLakeSnowPs, code.data(), size)) {
                c = PsClass::LakeWeather;
                static bool logged = false;
                if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Water: lake shader of rain or snow seen"); }
            }
            else if (IsShader(kSeaNoReflPs, code.data(), size) || IsShader(kSeaNoReflRainPs, code.data(), size)) {
                c = PsClass::Sea;
                static bool logged = false;
                if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Water: sea without the game's reflection seen (gets the shore reflection pass)"); }
            }
            else if (IsShader(kSnowLotPs, code.data(), size) || IsShader(kSnowLotWrfPs, code.data(), size)) c = PsClass::LotLightSnow;
            else if (IsShader(kSnowLotCutPs, code.data(), size)) c = PsClass::LotLightSnowCut;
            else if (IsShader(kMeltLotPs, code.data(), size)) c = PsClass::LotLightMelt;
            else if (IsShader(kRoofSnowPs, code.data(), size)) c = PsClass::RoofSnow;
            else if (const int k = WallLampConst(reinterpret_cast<const DWORD*>(code.data()), size); k >= 0) {
                g_wallConst[ps] = static_cast<DWORD>(k);
                c = PsClass::WallGain;
                // once per shader (Classify is cached): whether the soft edges reached the wall the game draws
                LOG_INFO(std::format("[SunShadows] Outside wall shader {} ({}, {} bytes, {:08X}): soft edges {}", static_cast<void*>(ps), ps3 ? "ps_3_0" : "ps_2",
                                     size, ShaderHash(code.data(), size), SunShadows::Rewritten(ps) ? "yes" : "no"));
            }
            else if (IsFloorAtlasPs(reinterpret_cast<const DWORD*>(code.data()), size)) c = PsClass::FloorAtlas;
            else {
                // Declares a sampler s6 or higher (terrain shaders; dcl token 0x0200001F followed by 0x90000000 | type, then register token s8)
                const auto* t = reinterpret_cast<const DWORD*>(code.data());
                const size_t n = size / 4;
                for (size_t k = 0; k + 2 < n; k++)
                    // register token: number in bits 0-10, type = bits 28-30 | bits 11-12 << 3 (sampler = 10)
                    if ((t[k] & 0xFFFF) == 0x001F && (t[k + 2] & 0x7FF) >= 6 && (((t[k + 2] >> 28) & 7) | (((t[k + 2] >> 11) & 3) << 3)) == 10) {
                        c = PsClass::WorldCandidate;
                        break;
                    }
                if (c == PsClass::WorldCandidate) { // the samplers it declares: where RecordWorldChunk looks for the light map
                    uint16_t mask = 0;
                    for (size_t k = 0; k + 2 < n; k++)
                        if ((t[k] & 0xFFFF) == 0x001F && (((t[k + 2] >> 28) & 7) | (((t[k + 2] >> 11) & 3) << 3)) == 10 && (t[k + 2] & 0x7FF) < 16)
                            mask |= static_cast<uint16_t>(1u << (t[k + 2] & 0x7FF));
                    // A frozen multipass material binds another 256-square texture
                    // beside its lamp map. Prefer samplers proven to scale lamp RGB.
                    const std::vector<DWORD> tokens(t, t + n);
                    g_worldSamplers[ps] = static_cast<uint16_t>(ShaderPatches::WorldTerrainLampSamplers(tokens, mask));
                }
            }
        }
    }
    // (A size-only "possible weather variant" log was tried on 05/10 and removed: dozens of unrelated game shaders share
    // those sizes. Variants are found by structure instead, see shader_structure.h and tools/shader_structure_test.)
    // Low-layer terrain can share an object pixel shader. Its vertex layout,
    // lamp-only RGB scale and bound chunk map must all agree before dispatch.
    if ((c == PsClass::ObjectRig || c == PsClass::Other) && declaredSamplers) {
        const auto tokens = ShaderCode(ps);
        uint16_t lamps = 0;
        for (DWORD sampler = 1; sampler < 16; ++sampler)
            if ((declaredSamplers & (1u << sampler)) && ShaderPatches::LightMapScaleConst(tokens, sampler) >= 0)
                lamps |= static_cast<uint16_t>(1u << sampler);
        if (lamps) g_worldSamplers[ps] = lamps;
    }
    g_classCache[ps] = c;
    PsFacts& facts = g_psFacts[ps];
    facts.cls = c;
    facts.basis = g_basisPs.count(ps) != 0;
    facts.roomMap = g_roomMapPs.count(ps) != 0;
    facts.declared = declaredSamplers;
    facts.ps3 = ps3;
    ps->AddRef();
    g_pinned.push_back(ps);
    return c;
}

// Creates the pixel shader from its precompiled bytecode (shader_cache.h; compiled at start-up off the render thread).
// Returns an error text, empty on success.
std::string CompilePs(IDirect3DDevice9* dev, ShaderCache::Id id, IDirect3DPixelShader9** out) {
    std::string msg;
    switch (ShaderCache::CreatePixelShader(dev, id, out, &msg)) {
    case ShaderCache::Result::Ok:
        return {};
    case ShaderCache::Result::CompileFailed:
        return std::format("compile failed: {}", msg.empty() ? std::string("?") : msg);
    case ShaderCache::Result::CreateFailed:
        break;
    }
    *out = nullptr;
    return "could not create the shader";
}

// ---- Roofs: the game's roof shader has no lamp light at all (sun/moon + sky only). ----
std::atomic<bool> g_roofFix{false};
std::atomic<float> g_roofStrength{1.0f};
IDirect3DPixelShader9* g_roofPs = nullptr;
bool g_roofCompileTried = false;
IDirect3DVertexShader9* g_curVs = nullptr;
bool g_stateUnknown = true;               // the bound shaders were not seen by our Set*Shader hooks (see OnDraw)
std::atomic<bool> g_hookFailed{false};    // an exception escaped a hook: everything off (HookFailed)
bool g_curVsIsRoof = false;
bool g_curVsIsLake = false;
bool g_curVsIsSea = false; // the vertex shader of the sea water without reflection (kSeaNoReflVs)
bool g_curVsIsLakeWeather = false; // the lake vertex shader of rain and snow (kLakeWeatherVs)
bool g_curVsIsSnowLot = false;
bool g_curVsIsRoad = false;
DWORD g_curRoadMap = 16;         // VS constant with the road's terrain uv mapping
bool g_curVsIsFloor = false;
bool g_curVsIsSnowFloor = false; // snow lying on lot floor tiles (LightProbe-m69, m71)
int g_curSnowFloorTc = 7;
bool g_curVsIsSnowCover = false;
bool g_curVsIsSnowRelief = false;
bool g_curVsIsFoliage = false;
bool g_curVsIsInstanced = false; // fence rails/posts, railings, stairs (SceneModelArray)
struct FoliageVs { // the patched copy (ShaderPatches::PatchFoliageVs / PatchObjectLampVs), made at its first draw
    IDirect3DVertexShader9* vs = nullptr;
    bool tried = false;
    int worldK = -1; // objects: first VS constant of the world triple (c[K..K+2].w = the object position)
    int vertexLight = -1; // objects: first colour constant of the rig's 4 vertex lights (COLOR0), -1 if not found
    IDirect3DVertexShader9* perVertex = nullptr; // foliage: the per-vertex lamp copy (FoliageVertexLamps::Patch), development builds
    bool perVertexTried = false;
    int perVertexBase = -1;
    int sunConst = -1, lightScale = -1; // foliage: the copies write the sun's weight to oT2.w (PatchFoliageVs), -1 if not
};
// Outdoor floors lit only by their baked floor map (summer; floor_atlas_table.h): the patched copy of the vertex shader
// (see DrawFloorAtlas)
struct FloorVs {
    IDirect3DVertexShader9* vs = nullptr;
    bool tried = false;
    int tc = 7;
    int worldConst = -1; // first row of the world matrix in the game VS (rows k .. k+2; the y row's w = the lot's base height)
};
bool g_curVsIsObject = false;
// Everything known about a game vertex shader, in one entry (2026-09-29; before: a class cache and five more maps keyed by
// the same pointer, each looked up per draw). Entries are only added (ClassifyVs) and all dropped together (Shutdown),
// so a pointer to the current one stays valid while that shader is tracked (unordered_map keeps element addresses).
struct VsInfo {
    bool packedRoomFloor = false;
    bool worldMultiLight = false; // exact captured summer multi-pass light VS
    bool worldCompact = false; // exact captured single-layer WORLD VS (not an object rig)
    int worldMap = -1; // mapping constant of a structurally verified world terrain VS
    uint32_t constsRead = ~0u; // c0..c31 its code reads (ShaderPatches::ConstantsRead); every bit when not looked at
    bool contractedLotUv = false; // exact regular lot VS; CPU floor samples use uncontracted local xz
    bool cinemaMarqueeDay = false; // exact EA 1.69 cinema/theatre marquee VS paired with kCinemaMarqueeDayPs
    uint8_t cls = 0;      // 0 other, 1 roof, 2 lake, 3 snow lot, 4 road, 5 floor, 6 foliage, 7 fence/stairs, 8 snow on objects,
                          // 9 snow with relief (stair tops), 10 object lit by a rig, 11 snow on floor tiles, 12 sea without reflection
    DWORD roadMap = 0;    // cls 4: VS constant with the terrain uv mapping (c16 in winter, c14 in summer)
    int snowFloorTc = 7;  // cls 11: where it puts world xz / 2
    ShaderPatches::WorldY worldY; // cls 5 and 11: the output it writes world y to (the floors' ground lamp shade), texcoord -1 = none
    FoliageVs patched;    // cls 6: foliage copy (wrap light); cls 10: object copy (+ world xzy in TEXCOORD8, PatchObjectLampVs)
    FloorVs floor;        // copy for the outdoor floors of summer (any class; made at the first such draw)
    int lmSem = -1;       // DrawIndoorObject: the semantic (usage << 4 | index) lmRow was found for, -1 = not looked yet
    int lmRow[2] = {-1, -1}; // the VS constants whose dp4 with the position make the room light map uv .x / .y (-1: not found)
    int winSem = -1;      // DrawWindowOutdoor: the semantic winRows was looked for (usage << 4 | index), -1 = not looked yet
    bool winRowsOk = false;
    ShaderPatches::UvRows winRows; // how the basis uv is made from the world position (ShaderPatches::WorldUvRows)
    int8_t terrainUv = -1;                       // the lot terrain's room-map read: -1 not looked yet, 0 not that shader, 1 copied
    IDirect3DVertexShader9* terrainUvVs = nullptr; // its copy reading the map at the floors' place (ShaderPatches::PatchTerrainRoomMapUv)
};
std::unordered_map<IDirect3DVertexShader9*, VsInfo> g_vsInfo;
uint32_t g_vsInfoGen = 0, g_vsInfoFrontGen = 0; // (2.15.3) g_vsInfo cleared: ClassifyVs's front cache goes too
VsInfo* g_curVsInfo = nullptr; // entry of g_curVs (null for no shader)
std::atomic<int> g_roofDrawn{0};
float g_cam[3] = {};
float g_lampData[33][4] = {}; // 16 x pos+radius, 16 x colour, params
int g_lampCount = 0;
int g_lampFrame = 0;
// Lamp cones (a brick fence face and objects were lit by a wall sconce they sit far off its axis; F8 capture).
// The game's cone laws: type 5 FUN_006BC940 (t = s (a.u - o) per cone, a1 +0x1A0 / o1 +0x174, a2 +0x190 / o2 +0x170,
// s = [0x011D11A0] = 5 (static init 0x00F81EF0 from [0x00FBD498]), u = point - lamp normalised (0x006BE342); full at
// t >= 1 on either cone, the spill S (+0x150, per channel) when both t <= 0, S (1 - t) + t between with t = the larger),
// type 4 FUN_006BDA10 (sat(sc (a.u - o)), a +0x170, sc +0x154, o +0x158). Kept as c = (-s a, -s o):
// t = dp3(l, c.xyz) + c.w, l = point -> lamp normalised. The default (t = 1, spill 1) is a lamp with no cone.
struct LampCone {
    float c1[4] = {0.0f, 0.0f, 0.0f, 1.0f}, c2[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float spill = 1.0f; // S as one value (its luminance) for the per-pixel lamps
    // (12/10) range +0x130 x intensity +0x10, the w of the outdoor walls' reach law (lamp_reach.h): the per-pixel lamps of
    // objects, fences and windows take its r0, R and weight while realistic reach is on. Kept here (not in g_allLamps, whose
    // rows roofs and water upload as they are) so the SelectLamps memo carries it.
    float w = 0.0f;
    // (12/10, review) the lamp's entries in the outdoor rooms' light lists (LampReach::Entries: 2 for a story-0 lot lamp,
    // else 1), so its reach weight is the one the walls give it
    float entries = 1.0f;
    // (2.12.4, indoor light through openings) an indoor lamp shining out of a house through an opening: its light, whose share
    // at a point LevelLightShare::ExitLampVisibility gives (the walls of its story through the openings); 0 = an outdoor lamp
    uintptr_t light = 0;
};
LampCone g_lampCone[16];     // the cones of the lamps SelectLamps picked (as g_lampData[0..15])
uintptr_t g_coneScaleAt = 0; // 0x011D11A0 on fixed Steam addresses, else s = 5 (the value the game sets)

VsInfo* ClassifyVs(IDirect3DVertexShader9* vs) {
    if (!vs) return nullptr;
    static ShaderLookupCache<VsInfo*> s_front; // (2.15.3) as g_psFactsFront; cleared with g_vsInfo
    if (VsInfo* front = nullptr; g_vsInfoFrontGen == g_vsInfoGen && s_front.Find(reinterpret_cast<uintptr_t>(vs), front)) return front;
    if (g_vsInfoFrontGen != g_vsInfoGen) s_front.Clear(), g_vsInfoFrontGen = g_vsInfoGen;
    auto it = g_vsInfo.find(vs);
    if (it != g_vsInfo.end()) {
        s_front.Store(reinterpret_cast<uintptr_t>(vs), &it->second);
        return &it->second;
    }
    VsInfo info;
    uint8_t cls = 0;
    UINT size = 0;
    if (SUCCEEDED(vs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
        std::vector<BYTE> code(size);
        if (SUCCEEDED(vs->GetFunction(code.data(), &size))) {
            auto is = [&](const ShaderId& id) { return IsShader(id, code.data(), size); };
            info.worldMultiLight = is(kWorldMultiLightVs);
            info.worldCompact = is(kWorldCompactVs);
            info.contractedLotUv = is(kLotLightVs);
            info.cinemaMarqueeDay = is(kCinemaMarqueeDayVs);
            if (is(kRoofVs)) cls = 1;
            else if (is(kLakeVs)) cls = 2;
            else if (is(kSeaNoReflVs)) cls = 12;
            else if (is(kLakeWeatherVs)) cls = 13;
            else if (is(kSnowLotVs) || is(kSnowLotCutVs) || is(kSnowLotWrfVs)) cls = 3;
            else if (is(kFloorVs)) cls = 5;
            else {
                std::vector<DWORD> t(size / 4);
                std::memcpy(t.data(), code.data(), t.size() * 4);
                info.packedRoomFloor = ShaderPatches::IsPackedRoomFloorVs(t);
                info.worldMap = ShaderPatches::WorldTerrainMapConstant(t);
                info.constsRead = ShaderPatches::ConstantsRead(t);
                DWORD mapConst = 0;
                if (ShaderPatches::IsRoadVs(t, mapConst)) {
                    info.roadMap = mapConst; // c16 in winter, c14 in summer
                    cls = 4;
                } else if (ShaderPatches::IsInstancedStructureVs(t))
                    cls = 7;
                else if (ShaderPatches::IsSnowCoverVs(t))
                    cls = 8;
                else if (ShaderPatches::IsSnowReliefVs(t))
                    cls = 9;
                else if (ShaderPatches::IsFloorVs(t)) // floor variants, e.g. the curved pool edge (LightProbe-m66)
                    cls = 5;
                else if (ShaderPatches::PatchFoliageVs(t)) {
                    cls = 6; // its patched code is made again at its first foliage draw (PatchedVsCode)
                } else {
                    std::vector<DWORD> o = t;
                    int tc = 7, wk = -1, vl = -1;
                    if (ShaderPatches::PatchObjectLampVs(o, true, nullptr, &wk, &vl)) {
                        info.patched.worldK = wk; // (the patched code: again at its first object draw, PatchedVsCode)
                        info.patched.vertexLight = vl;
                        cls = 10;
                    } else if (ShaderPatches::IsSnowFloorVs(t, tc)) {
                        // last: the TEXCOORD0.zw shape is shared by terrain and lot passes, which the draw dispatch
                        // handles first (DrawSnowFloor only runs when no pixel-shader class claimed the draw)
                        info.snowFloorTc = tc;
                        cls = 11;
                    }
                }
            }
        }
    }
    info.cls = cls;
    if (cls == 5 || cls == 11) { // the winter floors' ground lamp shade reads world y where the vertex shader writes it
        std::vector<DWORD> t(size / 4);
        if (size >= 8 && SUCCEEDED(vs->GetFunction(t.data(), &size))) ShaderPatches::WorldYOutput(t, info.worldY);
    }
    VsInfo& stored = g_vsInfo.emplace(vs, std::move(info)).first->second;
    vs->AddRef();
    g_pinned.push_back(vs);
    return &stored;
}

// The patched code of a foliage (cls 6) or object (cls 10) vertex shader, made again from the game shader when its copy is
// created (05/10: ClassifyVs kept it for every classified shader, drawn or not, until Shutdown). Empty when it cannot be.
std::vector<DWORD> PatchedVsCode(IDirect3DVertexShader9* vs, uint8_t cls, int* sunConst = nullptr, int* lightScale = nullptr) {
    UINT size = 0;
    if (!vs || FAILED(vs->GetFunction(nullptr, &size)) || size < 8 || size > 65536 || size % 4) return {};
    std::vector<DWORD> t(size / 4);
    if (FAILED(vs->GetFunction(t.data(), &size))) return {};
    int wk = -1, vl = -1;
    if (cls == 6 ? ShaderPatches::PatchFoliageVs(t, true, sunConst, lightScale) : cls == 10 && ShaderPatches::PatchObjectLampVs(t, true, nullptr, &wk, &vl)) return t;
    return {};
}

// Light enumeration (FUN_006acf70, stdcall(visitor), visitor vtable[0] = thiscall(visitor, Light*))
std::vector<uintptr_t> g_enumLights;
void __fastcall EnumVisit(void*, void*, uintptr_t light) {
    if (g_enumLights.size() < 100000) g_enumLights.push_back(light);
}
void* g_enumVtbl[1] = {reinterpret_cast<void*>(&EnumVisit)};
struct EnumVisitor {
    void** vtbl;
} g_enumVisitor{g_enumVtbl};
bool g_enumChecked = false, g_enumOk = false;

uintptr_t g_enumFn = 0; // 0x006ACF70 on Steam, found by signature on other builds (game_addresses.h)

bool EnumerateLights() {
    if (!g_enumChecked && GameAddr::Resolved()) {
        g_enumChecked = true;
        g_enumFn = GameAddr::Get(GameAddr::Id::EnumLights);
        static const BYTE expect[] = {0xE8, 0x2B, 0x36, 0x00, 0x00, 0x8B, 0x4C, 0x24, 0x04, 0x51, 0x68, 0x40, 0xCF, 0x6A, 0x00}; // Steam (checked on Steam)
        g_enumOk = g_enumFn && (!GameAddr::IsFixed() || std::memcmp(reinterpret_cast<const void*>(g_enumFn), expect, sizeof(expect)) == 0);
        g_coneScaleAt = GameAddr::Get(GameAddr::Id::ConeScale5); // the cone scale (LampCone; 0x011D11A0 on Steam 1.67.2)
    }
    if (!g_enumOk) return false;
    g_enumLights.clear();
    __try {
        reinterpret_cast<void(__stdcall*)(void*)>(g_enumFn)(&g_enumVisitor);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// heldFade >= 0: a lamp the LOD hold keeps in the terrain bake (HeldFade), taken without its enabled bit at that fade, so the
// objects beside its ground light keep it as the ground does
bool ReadLamp(uintptr_t L, float out[8], LampCone& cone, float heldFade = -1.0f) { // POD only (SEH)
    __try {
        const BYTE f = *reinterpret_cast<const BYTE*>(L + 0x100);
        if (!(f & 0x01) || !(f & 0x20)) return false; // alive and lit
        // A disabled lot lamp must leave the direct roof/water/object pool too,
        // rather than remaining there until the game's fade reaches zero.
        const bool lotOwned = (*reinterpret_cast<const uint32_t*>(L + 0xC0) | *reinterpret_cast<const uint32_t*>(L + 0xC4)) != 0;
        if (lotOwned && !(f & 0x40) && heldFade < 0.0f) return false;
        const int type = *reinterpret_cast<const int*>(L + 0xB0);
        const int room = *reinterpret_cast<const int*>(L + 0x08);
        if (type != 0xB && !((f & 0x04) && room == 0)) return false; // world lamp or outdoor lot lamp
        const float* head = reinterpret_cast<const float*>(L + 0x120);
        const float* bounds = reinterpret_cast<const float*>(L + 0x134);
        const float* col = reinterpret_cast<const float*>(L + 0xF0);
        const float inten = *reinterpret_cast<const float*>(L + 0x10);
        const float fade = heldFade >= 0.0f ? heldFade : *reinterpret_cast<const float*>(L + 0x20);
        // Visual reach of the lamp's light pool: from its range value +0x130 (97, 40, 100...), about 7-12 m. The light
        // bounds (+0x134) are much larger (~50 m) and made roofs and water blow out to white.
        (void)bounds;
        const float range = *reinterpret_cast<const float*>(L + 0x130);
        if (!(range > 0.01f)) return false;
        float radius = ApexMath::Sqrt(range) * 1.2f;
        radius = radius < 2.0f ? 2.0f : (radius > 25.0f ? 25.0f : radius);
        out[0] = head[0]; out[1] = head[1]; out[2] = head[2]; out[3] = radius;
        out[4] = col[0] * inten * fade; out[5] = col[1] * inten * fade; out[6] = col[2] * inten * fade; out[7] = 0;
        LampCone c;
        if (type == 5) {
            float k = 5.0f;
            if (g_coneScaleAt) {
                const float v = *reinterpret_cast<const float*>(g_coneScaleAt);
                if (v > 0.0f && v < 100.0f) k = v;
            }
            const float *a1 = reinterpret_cast<const float*>(L + 0x1A0), *a2 = reinterpret_cast<const float*>(L + 0x190), *s = reinterpret_cast<const float*>(L + 0x150);
            for (int i = 0; i < 3; i++) c.c1[i] = -k * a1[i], c.c2[i] = -k * a2[i];
            c.c1[3] = -k * *reinterpret_cast<const float*>(L + 0x174);
            c.c2[3] = -k * *reinterpret_cast<const float*>(L + 0x170);
            c.spill = std::clamp(s[0] * 0.2126f + s[1] * 0.7152f + s[2] * 0.0722f, 0.0f, 1.0f);
        } else if (type == 4) {
            const float* a = reinterpret_cast<const float*>(L + 0x170);
            const float sc = *reinterpret_cast<const float*>(L + 0x154), o = *reinterpret_cast<const float*>(L + 0x158);
            for (int i = 0; i < 3; i++) c.c1[i] = c.c2[i] = -sc * a[i];
            c.c1[3] = c.c2[3] = -sc * o;
            c.spill = 0.0f;
        } else if (TerrainBakeRule::AreaType(type)) {
            // (2.15.3) A rectangle or disc area light lights only the side its third axis points away from. The game's law
            // (0x006BFBA0 / 0x006BFDC0 -> 0x006BFAF0) is E0 x sat(dir.z) x min(k2 range intensity / (k1 d^2), cap), with dir
            // the direction from the point to the nearest point of the area in the light's axes and no N.L: the same falloff
            // as a lamp's, weighed by that side. Its cone is that half space with no spill (dir.z = l.axis with the area's
            // centre for its nearest point). Before, these lights lit all round: a lot's white area light (range 100, at
            // ground height) lit a whole tree crown at full strength. Roofs and water take their rows without cones, as for
            // spots.
            const float* a = reinterpret_cast<const float*>(L + TerrainBakeRule::kAreaAxisOffset);
            const float len = ApexMath::Sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            if (len > 1e-3f) {
                for (int i = 0; i < 3; i++) c.c1[i] = c.c2[i] = a[i] / len;
                c.c1[3] = c.c2[3] = 0.0f;
                c.spill = 0.0f;
            }
        }
        bool finite = ApexMath::IsFinite(c.spill);
        for (int i = 0; i < 4; i++) finite = finite && ApexMath::IsFinite(c.c1[i]) && ApexMath::IsFinite(c.c2[i]);
        cone = finite ? c : LampCone{};
        cone.w = range * inten; // the product ReachShareImpl reads (LampReach::Radii takes an unreadable one as 85)
        cone.entries = LampReach::Entries(lotOwned, *reinterpret_cast<const int*>(L + 0xD0)); // +0xD0: the lamp's story (light_diag "d0")
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// An indoor lamp shining out of a house through an opening (LevelLightShare::ExitLamps): the same rows as ReadLamp's, its
// light kept in the cone record (ExitLampVisibility tests it), one entry in the outdoor rooms' lists (it is added once)
bool ReadExitLamp(uintptr_t L, float out[8], LampCone& cone) { // POD only (SEH)
    __try {
        const BYTE f = *reinterpret_cast<const BYTE*>(L + 0x100);
        if (!(f & 0x01) || !(f & 0x20)) return false; // alive and lit
        const bool lotOwned = (*reinterpret_cast<const uint32_t*>(L + 0xC0) | *reinterpret_cast<const uint32_t*>(L + 0xC4)) != 0;
        if (lotOwned && !(f & 0x40)) return false;
        const int type = *reinterpret_cast<const int*>(L + 0xB0);
        if (type < 3 || type > 6) return false; // the lamp classes (no window lights, no street lamps)
        const float* head = reinterpret_cast<const float*>(L + 0x120);
        const float* col = reinterpret_cast<const float*>(L + 0xF0);
        const float inten = *reinterpret_cast<const float*>(L + 0x10);
        const float fade = *reinterpret_cast<const float*>(L + 0x20);
        const float range = *reinterpret_cast<const float*>(L + 0x130);
        if (!(range > 0.01f)) return false;
        float radius = ApexMath::Sqrt(range) * 1.2f;
        radius = radius < 2.0f ? 2.0f : (radius > 25.0f ? 25.0f : radius);
        out[0] = head[0]; out[1] = head[1]; out[2] = head[2]; out[3] = radius;
        out[4] = col[0] * inten * fade; out[5] = col[1] * inten * fade; out[6] = col[2] * inten * fade; out[7] = 0;
        for (int i = 0; i < 7; i++)
            if (!ApexMath::IsFinite(out[i])) return false;
        LampCone c;
        if (type == 5) {
            float k = 5.0f;
            if (g_coneScaleAt) {
                const float v = *reinterpret_cast<const float*>(g_coneScaleAt);
                if (v > 0.0f && v < 100.0f) k = v;
            }
            const float *a1 = reinterpret_cast<const float*>(L + 0x1A0), *a2 = reinterpret_cast<const float*>(L + 0x190), *s = reinterpret_cast<const float*>(L + 0x150);
            for (int i = 0; i < 3; i++) c.c1[i] = -k * a1[i], c.c2[i] = -k * a2[i];
            c.c1[3] = -k * *reinterpret_cast<const float*>(L + 0x174);
            c.c2[3] = -k * *reinterpret_cast<const float*>(L + 0x170);
            c.spill = std::clamp(s[0] * 0.2126f + s[1] * 0.7152f + s[2] * 0.0722f, 0.0f, 1.0f);
        } else if (type == 4) {
            const float* a = reinterpret_cast<const float*>(L + 0x170);
            const float sc = *reinterpret_cast<const float*>(L + 0x154), o = *reinterpret_cast<const float*>(L + 0x158);
            for (int i = 0; i < 3; i++) c.c1[i] = c.c2[i] = -sc * a[i];
            c.c1[3] = c.c2[3] = -sc * o;
            c.spill = 0.0f;
        }
        bool finite = ApexMath::IsFinite(c.spill);
        for (int i = 0; i < 4; i++) finite = finite && ApexMath::IsFinite(c.c1[i]) && ApexMath::IsFinite(c.c2[i]);
        cone = finite ? c : LampCone{};
        cone.w = range * inten;
        cone.entries = 1.0f;
        cone.light = L;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Every lit outdoor lamp (pos, radius, colour), in enumeration order: what SelectLamps picks from. Rebuilt with the lot
// lamp tracking in one pass over the enumeration (ReadEnumeratedLamps, every 20 frames); a rebuild that changes it starts
// a new generation of the SelectLamps memo.
std::vector<std::array<float, 8>> g_allLamps;
std::vector<LampCone> g_allCones; // the cone of each lamp of g_allLamps, at the same index
// (2.12.4) the indoor lamps shining out of a house through an opening, for the objects and fences outside only (roofs, water
// and glass keep g_allLamps): SelectLamps(..., true)
std::vector<std::array<float, 8>> g_exitLampRows;
std::vector<LampCone> g_exitCones;
std::vector<uintptr_t> g_exitList; // LevelLightShare::ExitLamps at the last rebuild
uint32_t g_lampMemoGen = 1; // generation of the SelectLamps memo (see LampMemo); 0 marks an empty entry

// ---- Changes of outdoor lot lamps (Build mode, lamps switching by themselves) and the snapshot of what the terrain
// bake can take. The terrain light has to be rebuilt for changes of lamps IN the bake; the game does it only when the
// lot is reloaded. What the bake draws per lamp (docs/engine/terrain-and-light-bake.md 4.2): every light accepted by the
// visitor (street-lamp class, type 0xB; with Apex also outdoor lot lamps of type 3..6 that are enabled and lit,
// TerrainLightTest) whose rect +0x134 overlaps the chunk, at its position (vfunc+0x24, +0x120), with colour +0xF0 and
// weight range +0x130 x intensity +0x10 x 0.2. The fade +0x20 and the effective colour +0xE0 are NOT read by the bake.
// So a change counts only when:
//  - it changes the bake: the lamp enters or leaves it (lit flag, enabled flag, intensity to or from 0), moves by more
//    than 5 cm, or its light (colour x intensity x range) changes by more than 5 % in a channel. Lamps the bake never
//    takes (window lights 7/8, type 9, disabled or unlit lamps) never count. 29/09 (ApexRadiance_LOG + LightDiag): the
//    repeated "7 edited" of lot 7D6F0019FAF78910 were its 7 DISABLED type-3 lamps (flags 0x35 / 0xB5), never baked;
//  - automatic changes (lit state, dimming, recolouring) of a lamp that already changed 3 times within 60 s are ignored:
//    the lamp is "animated" (motion or timer lights, colour-cycling lights) and its current state goes into the next
//    rebuild made for any other reason; after 2 min with no automatic change it is a plain lamp again (30/09);
//    Confirmed ordinary enable switches and type-11 edits bypass that filter (private 02/10 follow-up).
//  - unless this is a value-only edit of observed lamps, its lot is settled: seen in every enumeration for at least 10 s,
//    and no uncounted change on it for 5 s (a lot that
//    is still loading keeps adding lamps and so never becomes settled while it trickles in);
//  - at most 8 changes in the enumeration (more = lamps switching at dusk / dawn, or streaming in bulk), unless they are
//    all switches of one lot (30/09: a town square's 57 lamps); confirmed value-only edits also bypass bulk suppression;
//  - removals: the lot is still there in the NEXT enumeration and lost no more lamps (a lot unloading lamp by lamp, or
//    vanishing, is streaming out). The removal of a lot's last lamp is therefore never counted (the lot vanishes).
// Lots streaming in and out must never look like edits (NOTAS 1c: a rebuild every ~30 s from streaming lamps).
// Additions, removals and moves are "user-driven" (Build mode: in the 28-29/09 logs no lamp was ever added or removed
// by itself); the rest is "automatic". The dev build logs what changed on each lamp.
using Clock = std::chrono::steady_clock;
struct LotLampState {
    uint64_t lot = 0;
    int type = 0;
    BYTE flags = 0;
    float col[3] = {}, inten = 0.0f, range = 0.0f, pos[3] = {};
    float rect[4] = {}; // light rect +0x134 {minX, minZ, maxX, maxZ} (FUN_006BDDF0: position +- sqrt(range / k))
    bool plain = false; // type 3..6
    bool baked = false; // InBake, or held (LodHolds)
    float fade = 0.0f;  // +0x20 (not read by the bake; the per-pixel lamp lists take it)
    bool held = false;  // kept in the bake after a Detailed View demotion (LodHolds)
    float heldFade = 0.0f; // the fade it had while enabled: what its per-pixel rows keep while held
    // automatic changes of this lamp in the current 60 s window (carried from enumeration to enumeration)
    int autoChanges = 0;
    Clock::time_point autoWindow{};
    Clock::time_point lastAuto{}; // the last automatic change (an animated lamp quiet for kAnimatedExpire counts again)
    bool animated = false;
};
struct LotSeen {
    Clock::time_point firstSeen{}, lastUncounted{};
    bool removalPending = false;
    bool explicitEdit = false; // value edit of an already observed lamp, not a streaming addition
};
// Tracked lot lamps, sorted by the light's address (unique): the previous enumeration and the one being read. Two
// vectors reused (swapped) at every refresh instead of a std::map rebuilt node by node (2026-09-29); iterated in the same
// ascending order as the map was, so counts, logs and the bake snapshot are the same.
using LampSig = std::pair<uintptr_t, LotLampState>;
std::vector<LampSig> g_lotLampSig, g_lotLampCur;
std::vector<uint64_t> g_lotsNow; // lots of g_lotLampCur, sorted, unique
std::map<uint64_t, LotSeen> g_lotSeen;
std::atomic<int> g_lotLampEdits{0}, g_lotLampUserEdits{0};
int g_lotChangesCounted = 0, g_lotChangesIgnored = 0;
int g_lampChangesOutside = 0, g_lampChangesNoise = 0, g_lampChangesAnimated = 0, g_lampsAnimated = 0;
std::string g_lastLotChange = "none";
std::map<uint64_t, Clock::time_point> g_quietLogAt; // dev log throttle of the changes that do not count, per lot
LotLightBridge::BakeSnapshot g_bakeSnap;
int g_lampEnumerations = 0;
bool g_lampRefreshNow = false;
bool g_lampEditRefresh = false;
bool g_lampsHeldForSwitch = false; // the per-pixel lamp list was kept for a lamp switch shown all at once (AtriumHold)
DWORD g_lampReadTick = 0;
std::vector<uint64_t> g_lastUserLots; // lots of the last counted user-driven changes

constexpr float kMoveTol = 0.05f;   // metres
constexpr float kLightRel = 0.05f;  // relative change of colour x intensity x range, per channel
constexpr float kLightAbs = 0.05f;  // absolute floor (colour x intensity x range: typical lamps give 5..200)
constexpr int kAnimatedChanges = 3; // automatic changes within kAnimatedWindow: the lamp is animated
constexpr auto kAnimatedWindow = std::chrono::seconds(60);
constexpr auto kAnimatedExpire = std::chrono::seconds(120); // an animated lamp with no automatic change for this long is a plain lamp again
constexpr auto kQuietLogEvery = std::chrono::seconds(60);

bool IsPlainType(int type) { return TerrainBakeRule::LotLampType(type); } // (2.15.1: and the area lights 9, 10)

// A captured session toggles 0x40 on ordinary lot lamps (types 3..6).
// Do not confuse that discrete enable switch with an animated colour/intensity.
// Both observations must identify the same lamp on the same lot; first sights,
// pointer reuse on another lot and streaming additions are never fast edits.
bool ObservedEnableSwitch(const LotLampState& before, const LotLampState& after) {
    return before.lot == after.lot && before.type == after.type
        && IsPlainType(after.type) && (((before.flags ^ after.flags) & 0x40) != 0
            || ((before.inten <= 1e-3f) != (after.inten <= 1e-3f)));
}

// Outdoor bake lamps: lot types 3..6/11, plus world-owned type-11 street lamps.
bool ReadLotLamp(uintptr_t L, LotLampState& out) {
    __try {
        const uint32_t lo = *reinterpret_cast<const uint32_t*>(L + 0xC0), hi = *reinterpret_cast<const uint32_t*>(L + 0xC4);
        const BYTE f = *reinterpret_cast<const BYTE*>(L + 0x100);
        const int type = *reinterpret_cast<const int*>(L + 0xB0);
        const uint64_t lot = (static_cast<uint64_t>(hi) << 32) | lo;
        if (!WorldLampPolicy::Eligible(lot, type, f, *reinterpret_cast<const int*>(L + 0x08))) return false;
        std::memcpy(out.col, reinterpret_cast<const void*>(L + 0xF0), 12);  // base colour
        out.inten = *reinterpret_cast<const float*>(L + 0x10);               // intensity (x)
        out.fade = *reinterpret_cast<const float*>(L + 0x20);                // fade
        out.range = *reinterpret_cast<const float*>(L + 0x130);              // range
        std::memcpy(out.pos, reinterpret_cast<const void*>(L + 0x120), 12); // position
        std::memcpy(out.rect, reinterpret_cast<const void*>(L + 0x134), 16); // light rect (the bake's chunk test, 0xC29480)
        out.lot = (static_cast<uint64_t>(hi) << 32) | lo;
        out.type = type;
        out.flags = f;
        out.plain = IsPlainType(type);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

float LampLight(const LotLampState& s, int c) { return s.col[c] * s.inten * s.range; }

// The terrain bake takes this lamp now (see the block comment). Lot lamps 3..6: TerrainLightTest (enabled 0x40, lit
// 0x20). The private follow-up also filters lot-owned type-11 lamps by those flags before the
// original always-true vfunc+0x20 accepts them (captured disabled lamp, 2026-10-02). A lamp whose
// light is zero (intensity or range 0, black colour) draws nothing.
bool InBake(const LotLampState& s) {
    if (!(s.flags & 0x20)) return false;
    if (!(s.flags & 0x40)) return false;
    const float w = s.inten * s.range;
    if (!ApexMath::IsFinite(w) || !(w > 1e-3f)) return false;
    return std::max({s.col[0], s.col[1], s.col[2]}) > 1e-3f;
}

bool MovedApart(const float* a, const float* b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return !(dx * dx + dy * dy + dz * dz <= kMoveTol * kMoveTol); // NaN counts as moved
}

bool LightDiffers(const float* a, const float* b) {
    for (int c = 0; c < 3; c++) {
        const float tol = std::max(kLightAbs, kLightRel * std::max(ApexMath::Fabs(a[c]), ApexMath::Fabs(b[c])));
        if (!(ApexMath::Fabs(a[c] - b[c]) <= tol)) return true;
    }
    return false;
}

// The user can adjust a visible lamp by less than the automatic 5% threshold.
// Compare its effective values exactly; edit debounce and the bounded chunk
// queue coalesce the resulting notices. Animated fade is not part of this value.
bool LightChanged(const float* a, const float* b) {
    for (int c = 0; c < 3; ++c) if (a[c] != b[c]) return true;
    return false;
}

bool ValuesChanged(const LotLampState& a, const LotLampState& b) {
    return a.type != b.type || std::memcmp(a.col, b.col, sizeof a.col) != 0 || std::memcmp(&a.inten, &b.inten, 4) != 0 ||
           std::memcmp(&a.range, &b.range, 4) != 0 || std::memcmp(a.pos, b.pos, sizeof a.pos) != 0;
}

bool RawChanged(const LotLampState& a, const LotLampState& b) { return a.flags != b.flags || ValuesChanged(a, b); }

// The LOD hold. When the game drops a lot out of Detailed View it clears its lamps' enabled bit 0x40 and 0x02 (flags
// 0x77 -> 0x35, 0xF7 -> 0xB5) while they stay alive, lit and listed, so the bake would take their light off the ground until
// the lot is detailed again. A lamp that was in the bake stays in it while nothing else of it changes: a lit bit, light,
// place or lot change releases it, as does the lot staying detailed for kHoldPromoted with the lamp still disabled.
// p: the lamp at the last read. detail: its lot's +0xC1 now (DetailOf: -1 unknown, 0 no, 1 yes, 2 for kHoldPromoted).
// A lamp sold or deleted in Build mode goes out on a detailed lot, so it is never held.
bool LodHolds(const LotLampState& p, const LotLampState& s, int detail) {
    if (s.lot == 0 || p.lot != s.lot || (s.flags & 0x61) != 0x21 || ValuesChanged(p, s)) return false;
    if (p.held) return p.flags == s.flags && detail != 2;
    return detail == 0 && p.baked && (p.flags & 0x40) && ((p.flags ^ s.flags) & ~0x02) == 0x40;
}

// Developer log: what changed on one lamp ("L1234ABCD type 3: lit 1->0, intensity 1.00->0.00 [leaves the bake]")
std::string LampChangeText(uintptr_t L, const LotLampState& a, const LotLampState& b) {
    std::string t = std::format("L{:08X} type {}:", L, b.type);
    const BYTE df = a.flags ^ b.flags;
    if (df & 0x20) t += std::format(" lit {}->{},", (a.flags & 0x20) ? 1 : 0, (b.flags & 0x20) ? 1 : 0);
    if (df & 0x40) t += std::format(" enabled {}->{},", (a.flags & 0x40) ? 1 : 0, (b.flags & 0x40) ? 1 : 0);
    if (df & ~0x60) t += std::format(" flags {:02X}->{:02X},", a.flags, b.flags);
    if (std::memcmp(&a.inten, &b.inten, 4) != 0) t += std::format(" intensity {:.3f}->{:.3f},", a.inten, b.inten);
    if (std::memcmp(a.col, b.col, sizeof a.col) != 0)
        t += std::format(" colour ({:.2f} {:.2f} {:.2f})->({:.2f} {:.2f} {:.2f}),", a.col[0], a.col[1], a.col[2], b.col[0], b.col[1], b.col[2]);
    if (std::memcmp(&a.range, &b.range, 4) != 0) t += std::format(" range {:.2f}->{:.2f},", a.range, b.range);
    if (std::memcmp(a.pos, b.pos, sizeof a.pos) != 0) {
        const float dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1], dz = b.pos[2] - a.pos[2];
        t += std::format(" moved {:.3f} m,", ApexMath::Sqrt(dx * dx + dy * dy + dz * dz));
    }
    if (t.back() == ',') t.pop_back();
    if (a.baked != b.baked) t += b.baked ? " [enters the bake]" : " [leaves the bake]";
    return t;
}

void AddDetail(std::string& d, int& n, const std::string& t) {
    if (n < 6) d += (d.empty() ? "" : "; ") + t;
    else if (n == 6) d += "; ...";
    n++;
}

// Lots in Detailed View. The detail request 0x00AC20E0 stores Lot+0xC1, then posts AddLotObjectsToScene or the demotion
// through PostRemoteMethodCall; a demoted lot's lamps then clear their enabled bit 0x40 within a second. The set is read at
// each lamp read from the lot renderers' map (the global LotLodScoring loads first; Steam layout,
// transition_watch_native.h). It is the one detail signal of the lamp tracking, for the Detailed View demotion route and the
// LOD hold (LodHolds): exact and read in the same frame as the lamps, where a lot's light tracker only follows its loading.
// Unreadable, or more than 16 detailed lots (the ReadLots cap): unknown, so no switch is recorded and no hold starts.
constexpr auto kDetailSwitch = std::chrono::seconds(2);
// a promoted lot's lamps are taken to come back with its load (unverified; loads of up to 25 s captured)
constexpr auto kHoldPromoted = std::chrono::seconds(30);
bool g_detailKnown = false; // the last read was complete
std::unordered_map<uint64_t, Clock::time_point> g_detailedSince; // lots with +0xC1 at the last complete read, and since when
std::unordered_map<uint64_t, Clock::time_point> g_detailSwitchAt; // lots that left that set, and when
uintptr_t LotRenderers() { // SEH only
    const uintptr_t scoring = g_gameVersion == GameVersion::Steam ? GameAddr::Get(GameAddr::Id::LotLodScoring) : 0;
    if (!scoring) return 0;
    __try {
        if (*reinterpret_cast<const BYTE*>(scoring + 12) != 0xA1) return 0; // mov eax,[0x011ECE58]
        return *reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(scoring + 13));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
void ReadDetailSwitches(Clock::time_point now) {
    std::erase_if(g_detailSwitchAt, [now](const auto& kv) { return now - kv.second >= kDetailSwitch; });
    TransitionWatch::Native n;
    if (const uintptr_t map = LotRenderers()) TransitionWatch::ReadLots(map, &n);
    g_detailKnown = n.readable && !n.truncated;
    if (!g_detailKnown) return;
    std::unordered_map<uint64_t, Clock::time_point> lots;
    for (unsigned i = 0; i < n.stored; i++) {
        const auto it = g_detailedSince.find(n.lots[i].id);
        lots.emplace(n.lots[i].id, it == g_detailedSince.end() ? now : it->second);
    }
    for (const auto& [lot, since] : g_detailedSince)
        if (!lots.contains(lot)) g_detailSwitchAt[lot] = now;
    g_detailedSince.swap(lots);
}
int DetailOf(uint64_t lot, Clock::time_point now) {
    if (!g_detailKnown) return -1;
    const auto it = g_detailedSince.find(lot);
    return it == g_detailedSince.end() ? 0 : now - it->second >= kHoldPromoted ? 2 : 1;
}

// The lamps the LOD hold keeps, for the bake's light test on the game's thread (LotLightBridge::LodHeld): made again from
// g_lotLampSig whenever a hold starts or ends. Holds start and last only while KeepDemotedLamps is on (not by day), the
// world is live and the game is not in its edit mode (ChunkRelight::Editing: a deleted lamp stays registered and lit with
// 0x40 clear, as a held lamp already is, so a held lamp deleted there would not show; all holds end when it starts).
struct LodHold {
    uint64_t lot;
    int type;
};
std::mutex g_lodHeldMx;
std::unordered_map<uintptr_t, LodHold> g_lodHeld;
std::atomic<int> g_lodHeldCount{0}; // g_lodHeld.size(): the light test takes no lock while none is held
bool g_lodHoldOn = false;
// Lots whose held lamps left the lamp list (the lot unloaded or was bulldozed), and when: among the snapshot's settled lots
// for 60 s, so DiffBake takes their light off the ground even when the whole lot left the list
std::vector<std::pair<uint64_t, Clock::time_point>> g_lodGoneLots;
// The fade a held lamp's per-pixel rows take (-1: not held): the one it had while enabled, at most the light manager's level
// now, so trees, water and roofs beside its ground light keep the light they had, never more
float HeldFade(const LotLampState& s) { return s.held && s.heldFade >= 0.0f ? std::min(s.heldFade, g_rigNight.load(std::memory_order_relaxed)) : -1.0f; }
bool g_heldInRead = false; // a lamp of the last ReadEnumeratedLamps is held: only then does ReadFoliageLamps look the holds up

// One pass over the enumeration g_enumLights (every 20 frames; before 2026-09-29 two passes, UpdateLampList and
// TrackLotLampEdits): the lit outdoor lamps for SelectLamps (only when rebuildAll, as UpdateLampList did) and the tracked
// lot lamps (g_lotLampCur, sorted by light, the first reading of a light kept, as std::map::emplace did).
// Lamp switches on any lot, indoors too (lit flag or intensity of a lot lamp of type 3..6 changed between two
// enumerations): the night patch gives the rooms the game's own lighting budget for a moment (LotLightingMotion::Boost),
// so a room relights at once when a Sim switches its lamp, even while the camera moves.
// Only real on / off toggles (lit flag 0x20) of alive lamps count; a lamp that toggled 3 times within 60 s (party, timed
// or flickering lamps) is ignored from then on, so it cannot keep the boost on (review 29/09).
struct LampSwitchState {
    bool lit = false;
    int toggles = 0;           // within the current 60 s window
    Clock::time_point since{}; // start of that window
};
std::unordered_map<uintptr_t, LampSwitchState> g_lampSwitchPrev;
std::atomic<int> g_lampSwitches{0};
bool LampLit(uintptr_t L, bool& lit) {
    __try {
        if ((*reinterpret_cast<const uint32_t*>(L + 0xC0) | *reinterpret_cast<const uint32_t*>(L + 0xC4)) == 0) return false; // not a lot lamp
        const BYTE f = *reinterpret_cast<const BYTE*>(L + 0x100);
        if (!(f & 0x01) || !IsPlainType(*reinterpret_cast<const int*>(L + 0xB0))) return false; // alive, lamp classes
        lit = (f & 0x20) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void TrackLampSwitches() {
    const auto now = Clock::now();
    std::unordered_map<uintptr_t, LampSwitchState> cur;
    cur.reserve(g_lampSwitchPrev.size() + 16);
    bool switched = false;
    for (uintptr_t L : g_enumLights) {
        bool lit = false;
        if (!LampLit(L, lit)) continue;
        LampSwitchState s;
        s.lit = lit;
        s.since = now;
        if (const auto it = g_lampSwitchPrev.find(L); it != g_lampSwitchPrev.end()) {
            s = it->second;
            if (now - s.since > std::chrono::seconds(60)) {
                s.toggles = 0;
                s.since = now;
            }
            if (s.lit != lit) {
                s.lit = lit;
                if (++s.toggles < 3) switched = true; // 3+ toggles in 60 s: animated, ignored
            }
        }
        cur[L] = s;
    }
    g_lampSwitchPrev.swap(cur);
    if (switched) g_lampSwitches.fetch_add(1, std::memory_order_relaxed);
}

// The trees' own lamp list: read at every refresh, also while the per-pixel lamps keep theirs for a lamp switch or a
// drag (AtriumHold, DragLite: up to 6 to 9 s in game, for the rooms of a house to show the new light, which
// trees outside never wait on). The outdoor lamps as g_allLamps reads them, then the indoor lamps shining out as listed.
std::vector<std::array<float, 8>> g_foliageLamps;
std::vector<LampCone> g_foliageCones;
uint32_t g_foliageLampGen = 1; // a new generation whenever the list is not the same bit for bit
// Where the list changed (a lamp's place before and after, per generation; the last 512): an instance picks again at once
// only when a changed lamp is within reach of its box, else it just takes the new generation
struct FoliageLampChange {
    uint32_t gen;
    float pos[3];
};
std::vector<FoliageLampChange> g_foliageChanges;
uint32_t g_foliageChangesFrom = 1; // the oldest generation g_foliageChanges still describes completely
uint64_t FoliageRowKey(const std::array<float, 8>& v, const LampCone& c) {
    uint64_t h = 1469598103934665603ull;
    const auto mix = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(v.data(), sizeof(float) * 8);
    mix(&c, sizeof c);
    return h;
}
// The same without the colour (v[4..6]: F0 x intensity x fade): a lamp that only fades or changes colour keeps this key
uint64_t FoliageShapeKey(const std::array<float, 8>& v, const LampCone& c) {
    std::array<float, 8> s = v;
    s[4] = std::max({v[4], v[5], v[6]}) > 0.0f ? 1.0f : 0.0f; // (a lamp coming out of black or going to it picks again)
    s[5] = s[6] = 0.0f;
    return FoliageRowKey(s, c);
}
// The colour of each lamp of the list by its shape key, and a generation whenever a colour changed with no lamp moved,
// added or removed (as at dusk, every lamp fading): an instance then takes its lamps' new colours by their keys at its
// next draw, with no new pick (a pick tests every lamp against the walls)
std::unordered_map<uint64_t, std::array<float, 3>> g_foliageColour;
uint32_t g_foliageColourGen = 1;
// `rebuilt`: ReadEnumeratedLamps just rebuilt g_allLamps and the exit rows from this enumeration, which are then taken as
// they are; while those are held, the same rows are read here (the indoor lamps shining out too, from a list of their own)
void ReadFoliageLamps(bool rebuilt) {
    static std::vector<std::array<float, 8>> previous;
    static std::vector<LampCone> previousCones;
    static std::vector<uintptr_t> exitList;
    previous.swap(g_foliageLamps);
    previousCones.swap(g_foliageCones);
    g_foliageLamps.clear();
    g_foliageCones.clear();
    if (rebuilt) {
        g_foliageLamps = g_allLamps;
        g_foliageCones = g_allCones;
        g_foliageLamps.insert(g_foliageLamps.end(), g_exitLampRows.begin(), g_exitLampRows.end());
        g_foliageCones.insert(g_foliageCones.end(), g_exitCones.begin(), g_exitCones.end());
    } else {
        LevelLightShare::ExitLamps(exitList);
        std::vector<std::array<float, 8>> exitRows;
        std::vector<LampCone> exitCones;
        for (uintptr_t L : g_enumLights) {
            std::array<float, 8> v;
            LampCone cone;
            float held = -1.0f; // (as ReadEnumeratedLamps just read it)
            if (g_heldInRead) {
                const auto it = std::lower_bound(g_lotLampCur.begin(), g_lotLampCur.end(), L, [](const LampSig& a, uintptr_t l) { return a.first < l; });
                if (it != g_lotLampCur.end() && it->first == L) held = HeldFade(it->second);
            }
            if (ReadLamp(L, v.data(), cone, held)) g_foliageLamps.push_back(v), g_foliageCones.push_back(cone);
            else if (!exitList.empty() && std::binary_search(exitList.begin(), exitList.end(), L) && exitRows.size() < 256 && ReadExitLamp(L, v.data(), cone))
                exitRows.push_back(v), exitCones.push_back(cone);
        }
        g_foliageLamps.insert(g_foliageLamps.end(), exitRows.begin(), exitRows.end());
        g_foliageCones.insert(g_foliageCones.end(), exitCones.begin(), exitCones.end());
    }
    if (g_foliageLamps.size() == previous.size() && g_foliageCones.size() == previousCones.size() &&
        (g_foliageLamps.empty() || std::memcmp(g_foliageLamps.data(), previous.data(), g_foliageLamps.size() * sizeof(g_foliageLamps[0])) == 0) &&
        (g_foliageCones.empty() || std::memcmp(g_foliageCones.data(), previousCones.data(), g_foliageCones.size() * sizeof(LampCone)) == 0))
        return;
    g_foliageColour.clear();
    for (size_t i = 0; i < g_foliageLamps.size(); i++)
        g_foliageColour.try_emplace(FoliageShapeKey(g_foliageLamps[i], g_foliageCones[i]), std::array<float, 3>{g_foliageLamps[i][4], g_foliageLamps[i][5], g_foliageLamps[i][6]});
    g_foliageColourGen++;
    // the rows in one list and not the other by everything but the colour (a lamp moved, switched, added or removed, its
    // reach or cone changed), by their exact bits; a colour alone goes by g_foliageColourGen
    std::unordered_map<uint64_t, int> count;
    for (size_t i = 0; i < previous.size() && i < previousCones.size(); i++) count[FoliageShapeKey(previous[i], previousCones[i])]--;
    for (size_t i = 0; i < g_foliageLamps.size(); i++) count[FoliageShapeKey(g_foliageLamps[i], g_foliageCones[i])]++;
    if (std::all_of(count.begin(), count.end(), [](const auto& p) { return p.second == 0; })) return;
    g_foliageLampGen++;
    const auto note = [](const std::array<float, 8>& v) {
        if (g_foliageChanges.size() >= 512) { // the oldest generations go: their instances pick again whole
            g_foliageChangesFrom = g_foliageChanges[g_foliageChanges.size() / 2].gen;
            g_foliageChanges.erase(g_foliageChanges.begin(), g_foliageChanges.begin() + static_cast<long>(g_foliageChanges.size() / 2));
        }
        g_foliageChanges.push_back({g_foliageLampGen, {v[0], v[1], v[2]}});
    };
    for (size_t i = 0; i < previous.size() && i < previousCones.size(); i++)
        if (count[FoliageShapeKey(previous[i], previousCones[i])] < 0) note(previous[i]);
    for (size_t i = 0; i < g_foliageLamps.size(); i++)
        if (count[FoliageShapeKey(g_foliageLamps[i], g_foliageCones[i])] > 0) note(g_foliageLamps[i]);
}
// Whether a lamp of the list changed within reach (20 m, the reach law's longest) of the box since generation `since`
// (true also when that is older than what g_foliageChanges keeps)
bool FoliageLampsChangedNear(uint32_t since, const float* boxC, const float* ext) {
    if (since < g_foliageChangesFrom) return true;
    for (const FoliageLampChange& c : g_foliageChanges)
        if (c.gen > since && FoliageVertexLamps::BoxDistance2(c.pos, boxC, ext) < 20.0f * 20.0f) return true;
    return false;
}

void ReadEnumeratedLamps(bool rebuildAll) {
    TrackLampSwitches();
    static std::vector<std::array<float, 8>> previous, previousExit;
    static std::vector<LampCone> previousCones, previousExitCones;
    if (rebuildAll) {
        previous.swap(g_allLamps);
        g_allLamps.clear();
        previousCones.swap(g_allCones);
        g_allCones.clear();
        previousExit.swap(g_exitLampRows);
        g_exitLampRows.clear();
        previousExitCones.swap(g_exitCones);
        g_exitCones.clear();
        LevelLightShare::ExitLamps(g_exitList);
    }
    g_lotLampCur.clear();
    const auto now = Clock::now();
    ReadDetailSwitches(now);
    const bool hold = g_lodHoldOn && LevelLightShare::WorldIsLive() && !ChunkRelight::Editing();
    g_heldInRead = false;
    for (uintptr_t L : g_enumLights) {
        LotLampState s;
        if (ReadLotLamp(L, s)) {
            if (hold && s.lot != 0 && (s.flags & 0x61) == 0x21) { // a disabled lot lamp: the LOD hold (its last read, g_lotLampSig)
                const auto p = std::lower_bound(g_lotLampSig.begin(), g_lotLampSig.end(), L, [](const LampSig& a, uintptr_t l) { return a.first < l; });
                if (p != g_lotLampSig.end() && p->first == L && LodHolds(p->second, s, DetailOf(s.lot, now)))
                    s.held = true, s.heldFade = p->second.held ? p->second.heldFade : p->second.fade;
            }
            s.baked = s.held || InBake(s);
            g_heldInRead |= s.held;
            g_lotLampCur.emplace_back(L, s);
        }
        if (rebuildAll) {
            std::array<float, 8> v;
            LampCone cone;
            if (ReadLamp(L, v.data(), cone, HeldFade(s))) {
                g_allLamps.push_back(v);
                g_allCones.push_back(cone);
            } else if (!g_exitList.empty() && std::binary_search(g_exitList.begin(), g_exitList.end(), L) && g_exitLampRows.size() < 256 && ReadExitLamp(L, v.data(), cone)) {
                g_exitLampRows.push_back(v);
                g_exitCones.push_back(cone);
            }
        }
    }
    if (rebuildAll) {
        g_lampCount = static_cast<int>(g_allLamps.size());
        // the SelectLamps memo stays valid only while the list (and its cones) is the same, bit for bit and in the same order
        if (g_allLamps.size() != previous.size() || (!g_allLamps.empty() && std::memcmp(g_allLamps.data(), previous.data(), g_allLamps.size() * sizeof(g_allLamps[0])) != 0) ||
            g_allCones.size() != previousCones.size() || (!g_allCones.empty() && std::memcmp(g_allCones.data(), previousCones.data(), g_allCones.size() * sizeof(LampCone)) != 0) ||
            g_exitLampRows.size() != previousExit.size() ||
            (!g_exitLampRows.empty() && std::memcmp(g_exitLampRows.data(), previousExit.data(), g_exitLampRows.size() * sizeof(g_exitLampRows[0])) != 0) ||
            g_exitCones.size() != previousExitCones.size() ||
            (!g_exitCones.empty() && std::memcmp(g_exitCones.data(), previousExitCones.data(), g_exitCones.size() * sizeof(LampCone)) != 0))
            g_lampMemoGen++;
    }
    std::stable_sort(g_lotLampCur.begin(), g_lotLampCur.end(), [](const LampSig& a, const LampSig& b) { return a.first < b.first; });
    g_lotLampCur.erase(std::unique(g_lotLampCur.begin(), g_lotLampCur.end(), [](const LampSig& a, const LampSig& b) { return a.first == b.first; }), g_lotLampCur.end());
}

// (recordings) what the lamp list reads made of the lamps the GPU draws (Real-time outdoor lamps), logged once a second:
// a drag the GPU draws reached the ground past the lot edge only now and then, and the reason did not show
struct GpuLampTrace {
    int reads = 0, same = 0, moved = 0, otherCounted = 0, below = 0, notBaked = 0, animated = 0, added = 0, gone = 0;
    std::string last;
    Clock::time_point at{};
};
GpuLampTrace g_gpuTrace;
void TraceGpuLamp(int GpuLampTrace::*field, uintptr_t L, const LotLampState& s, bool pBaked) {
    if (!Recorder::Verbose() || !LampMarkFilter::HandledLately(L, 1500)) return;
    g_gpuTrace.*field += 1;
    g_gpuTrace.last = std::format("L{:08X} type {} at ({:.2f} {:.2f} {:.2f}) flags {:02X} baked {}->{}", L, s.type, s.pos[0], s.pos[1], s.pos[2], s.flags,
                                  pBaked ? 1 : 0, s.baked ? 1 : 0);
}

// Compares g_lotLampCur (just read) with g_lotLampSig (the previous enumeration), then keeps the new one.
std::vector<uint64_t> g_disabledLots; // lots with a lamp disabled in this enumeration (TrackLotLampEdits)
void TrackLotLampEdits() {
    const auto now = Clock::now();
    g_disabledLots.clear();
    g_gpuTrace.reads++;
    const bool editing = ChunkRelight::Editing();
    std::vector<LampSig>& cur = g_lotLampCur;
    g_lotsNow.clear();
    for (const auto& [L, s] : cur) g_lotsNow.push_back(s.lot);
    std::sort(g_lotsNow.begin(), g_lotsNow.end());
    g_lotsNow.erase(std::unique(g_lotsNow.begin(), g_lotsNow.end()), g_lotsNow.end());
    const auto lotNow = [](uint64_t lot) { return std::binary_search(g_lotsNow.begin(), g_lotsNow.end(), lot); };
    // Anything the bake snapshot is built from changed: a lamp added or removed, its lot, or a raw change (flags, type,
    // colour, intensity, range, position; baked and animated follow from those). Otherwise the snapshot is kept as it is.
    bool snapDirty = false;
    // per lot: counted additions / edits / removals in this enumeration, and (dev) what changed
    struct Change {
        int added = 0, edited = 0, moved = 0, removed = 0;
        bool userEdited = false;
        std::string detail;
        int details = 0;
    };
    std::map<uint64_t, Change> changes;
    struct Quiet { // dev log: changes that do not count
        std::string detail;
        int details = 0;
    };
    std::map<uint64_t, Quiet> quiet;
    int total = 0;
    bool holdsChanged = false;           // a LOD hold started or ended: g_lodHeld is made again
    std::map<uint64_t, int> heldGone;    // held lamps that left the list, by lot
    // (14/10, drag solves) type-11 lights added in this enumeration: one removed on the same lot within 0.5 m is the same lamp
    // moving (a lamp drag, drag_lite.h)
    std::vector<const LotLampState*> added11;
    auto prev = g_lotLampSig.begin(); // both lists are sorted by light: one walk finds each lamp's previous state
    for (auto& [L, s] : cur) {
        while (prev != g_lotLampSig.end() && prev->first < L) ++prev;
        if (prev == g_lotLampSig.end() || prev->first != L) {
            if (s.type == 11 && added11.size() < 64) added11.push_back(&s);
            snapDirty = true;
            if (VisibleLot(s.lot)) g_lotArrivals.insert(s.lot); // late lamp registration on a drawn lot
            // a lamp added to a settled lot while editing (Ctrl+Z / redo brings a deleted lamp back as a new light): its lot gathers again
            if (editing && s.lot != 0) {
                const auto seen = g_lotSeen.find(s.lot);
                if (seen != g_lotSeen.end() && now - seen->second.firstSeen > std::chrono::seconds(10) &&
                    std::find(g_disabledLots.begin(), g_disabledLots.end(), s.lot) == g_disabledLots.end())
                    g_disabledLots.push_back(s.lot);
            }
            if (s.baked) {
                Change& c = changes[s.lot];
                c.added++;
                total++;
                if (Recorder::Verbose()) AddDetail(c.detail, c.details, std::format("L{:08X} type {}: added", L, s.type));
            }
            TraceGpuLamp(&GpuLampTrace::added, L, s, false);
            continue;
        }
        const LotLampState& p = prev->second;
        s.autoChanges = p.autoChanges;
        s.autoWindow = p.autoWindow;
        s.lastAuto = p.lastAuto;
        s.animated = p.animated;
        if (p.lot != s.lot) snapDirty = true;
        if (!RawChanged(p, s) && p.baked == s.baked) { // (baked differs with no raw change only when a LOD hold ended)
            // the rect follows position and range (FUN_006BDDF0); should the game update it an enumeration later, the
            // snapshot still gets the current one (it never counts as a change by itself)
            if (std::memcmp(p.rect, s.rect, sizeof s.rect) != 0) snapDirty = true;
            TraceGpuLamp(&GpuLampTrace::same, L, s, p.baked);
            continue;
        }
        snapDirty = true;
        if (p.held != s.held) holdsChanged = true;
        // a lot lamp disabled (sold or deleted in Build mode: it stays registered and lit, 07/10): every room of its lot
        // gathers again at once (also when it comes back enabled: Ctrl+Z / redo of a sale or delete), so rooms the lamp edit does not send (the diagonal outside walls) drop it too
        if (s.lot != 0 && p.lot == s.lot && ((p.flags ^ s.flags) & 0x40) &&
            std::find(g_disabledLots.begin(), g_disabledLots.end(), s.lot) == g_disabledLots.end())
            g_disabledLots.push_back(s.lot);
        const char* why = nullptr; // why a raw change does not count
        bool counts = false, moved = false;
        // a lamp of a lot that left Detailed View (ReadDetailSwitches) going out of the bake: one the LOD hold could not keep
        // (by day, in the edit mode, or changed in the same read); lamps of a promoted lot keep the priority path below, so
        // the street around a lot that turns detailed lights at once
        const bool leftDetail = s.lot != 0 && p.lot == s.lot && p.baked && !s.baked && g_detailSwitchAt.contains(s.lot) && DetailOf(s.lot, now) == 0;
        float pl[3], sl[3];
        for (int c = 0; c < 3; c++) {
            pl[c] = LampLight(p, c);
            sl[c] = LampLight(s, c);
        }
        if (p.baked && s.baked && MovedApart(p.pos, s.pos)) {
            counts = moved = true; // user-driven (Build mode)
            // (a lamp the GPU draws, Instant, is not a lamp the game solves: its drag keeps the Instant rules)
            DragLite::NoteLampStep("lamp list: moved", DragLite::StepKind::Move, !LampMarkFilter::HandledLately(static_cast<uintptr_t>(L), 1500));
        } else if (p.held != s.held && p.baked && s.baked && !LightChanged(pl, sl)) {
            // its lot left Detailed View and the lamp stays in the bake, or it is enabled again: the ground keeps its light
            why = s.held ? "kept in the bake (Detailed View demotion)" : "enabled again after a Detailed View demotion";
            // a chunk re-rendered while it was disabled may have left it out (before the read that started the hold, or a
            // bake gate): the lot's bounded entry relight bakes it again once
            if (!s.held) g_lotArrivals.insert(s.lot);
        } else if (leftDetail) {
            // not counted on purpose (no settle or bulk gate, no rebuild): the lot's bounded entry relight takes its ground
            // while it is drawn (RefreshArrivingLots); otherwise the snapshot keeps the change for the next relight that
            // covers the lot. Its rooms still gather again (g_disabledLots).
            why = "Detailed View switch";
            g_lotArrivals.insert(s.lot);
        } else if ((editing || (s.type == 11 && p.type == 11 && p.lot == s.lot &&
                    (s.lot != 0 || (p.baked && s.baked && LightChanged(pl, sl)) || ((p.flags ^ s.flags) & 0x40)
                     || ((p.inten <= 1e-3f) != (s.inten <= 1e-3f)))) || ObservedEnableSwitch(p, s)
                    || (p.lot == s.lot && p.type == s.type && IsPlainType(s.type) && VisibleLot(s.lot))) &&
                   (p.baked != s.baked || (p.baked && s.baked && LightChanged(pl, sl)))) {
            // Known enable/zero-intensity switches, visible ordinary value edits and type-11 edits
            // take the bounded local path, including a switch just after lot entry.
            // Repeated manual switches must not become ignored "animated" lights.
            // Engine editInGameMode (2) is not assumed to identify every Build/Buy UI state.
            if (s.animated && g_lampsAnimated > 0) g_lampsAnimated--;
            s.animated = false;
            s.autoChanges = 0;
            s.autoWindow = now;
            counts = true;
            changes[s.lot].userEdited = true;
        } else if (p.baked != s.baked || (p.baked && s.baked && LightDiffers(pl, sl))) {
            // automatic: switched on / off, dimmed, recoloured
            if (s.animated && now - s.lastAuto > kAnimatedExpire) { // quiet long enough: a switch again (30/09: lamps toggled while testing stayed ignored)
                s.animated = false;
                s.autoChanges = 0;
                s.autoWindow = now;
                if (g_lampsAnimated > 0) g_lampsAnimated--;
            }
            s.lastAuto = now;
            if (now - s.autoWindow > kAnimatedWindow) {
                s.autoWindow = now;
                s.autoChanges = 0;
            }
            if (++s.autoChanges >= kAnimatedChanges && !s.animated) {
                s.animated = true;
                g_lampsAnimated++;
                if (Recorder::Verbose())
                    LOG_INFO(std::format("[LotLightBridge] Lamp L{:08X} (type {}) on lot {:016X} switches or dims by itself ({} changes within {} s): its changes no longer "
                                         "rebuild the terrain (the next rebuild takes its state)",
                                         L, s.type, s.lot, s.autoChanges, kAnimatedWindow.count()));
            }
            if (s.animated) {
                why = "animated";
                g_lampChangesAnimated++;
            } else
                counts = true;
        } else if (p.baked || s.baked) {
            why = "below the threshold";
            g_lampChangesNoise++;
            // a move under kMoveTol keeps the place last compared (and its rect), so the steps add up and count once the lamp
            // has moved kMoveTol in all: a drag the GPU draws rereads the list every 33 ms, 1-2 cm a read, and the ground past
            // the lot edge never followed the lamp (one log line: "moved 0.015 m (below the threshold)")
            if (p.baked && s.baked) std::memcpy(s.pos, p.pos, sizeof s.pos), std::memcpy(s.rect, p.rect, sizeof s.rect);
        } else {
            why = "not in the bake";
            g_lampChangesOutside++;
        }
        TraceGpuLamp(counts ? (moved ? &GpuLampTrace::moved : &GpuLampTrace::otherCounted)
                     : why && std::strcmp(why, "animated") == 0 ? &GpuLampTrace::animated
                     : why && std::strcmp(why, "not in the bake") == 0 ? &GpuLampTrace::notBaked
                                                                         : &GpuLampTrace::below,
                     L, s, p.baked);
        if (counts) {
            Change& c = changes[s.lot];
            c.edited++;
            if (moved) c.moved++;
            total++;
            if (Recorder::Verbose()) AddDetail(c.detail, c.details, LampChangeText(L, p, s));
        } else if (Recorder::Verbose()) {
            Quiet& q = quiet[s.lot];
            AddDetail(q.detail, q.details, LampChangeText(L, p, s) + " (" + why + ")");
        }
    }
    auto inCur = cur.cbegin(); // removals: lamps of the previous enumeration missing from this one (same walk)
    for (const auto& [L, p] : g_lotLampSig) {
        while (inCur != cur.cend() && inCur->first < L) ++inCur;
        if (inCur != cur.cend() && inCur->first == L) continue;
        snapDirty = true;
        if (p.type == 11)
            for (const LotLampState* a : added11) {
                const float dx = a->pos[0] - p.pos[0], dy = a->pos[1] - p.pos[1], dz = a->pos[2] - p.pos[2];
                if (a->lot == p.lot && dx * dx + dy * dy + dz * dz < 0.25f) {
                    DragLite::NoteLampStep("lamp list: type 11 removed and added", DragLite::StepKind::Move,
                                           !LampMarkFilter::HandledLately(static_cast<uintptr_t>(L), 1500));
                    break;
                }
            }
        if (p.baked) {
            Change& c = changes[p.lot];
            c.removed++;
            total++;
            if (Recorder::Verbose()) AddDetail(c.detail, c.details, std::format("L{:08X} type {}: removed", L, p.type));
        }
        if (p.held) {
            holdsChanged = true;
            heldGone[p.lot]++;
        }
        TraceGpuLamp(&GpuLampTrace::gone, L, p, p.baked);
    }
    g_lotLampSig.swap(cur); // g_lotLampCur keeps the old list's memory for the next read
    if (holdsChanged) {
        std::lock_guard<std::mutex> lk(g_lodHeldMx);
        g_lodHeld.clear();
        for (const auto& [L, s] : g_lotLampSig)
            if (s.held) g_lodHeld[L] = LodHold{s.lot, s.type};
        g_lodHeldCount.store(static_cast<int>(g_lodHeld.size()), std::memory_order_release);
    }
    for (uint64_t lot : g_disabledLots) LevelLightShare::RelightLotById(lot, "a lamp disabled or enabled again (sold, deleted, undo)");

    // lots seen: new lots start their settle time, vanished lots are forgotten (with any pending removal)
    for (uint64_t lot : g_lotsNow)
        if (!g_lotSeen.count(lot)) g_lotSeen[lot] = LotSeen{now, now, false};
    for (auto it = g_lotSeen.begin(); it != g_lotSeen.end();) {
        if (!lotNow(it->first)) it = g_lotSeen.erase(it);
        else ++it;
    }
    for (auto it = g_quietLogAt.begin(); it != g_quietLogAt.end();) {
        if (!lotNow(it->first)) it = g_quietLogAt.erase(it);
        else ++it;
    }

    int counted = 0, ignored = 0;
    bool userDriven = false;
    std::vector<uint64_t> userLots;
    std::string what;
    // removals seen last time: confirmed when the lot is still here and lost no more lamps
    for (auto& [lot, seen] : g_lotSeen) {
        if (!seen.removalPending) continue;
        auto c = changes.find(lot);
        if (c != changes.end() && c->second.removed > 0) continue; // still losing lamps: wait
        seen.removalPending = false;
        counted++;
        userDriven = true;
        userLots.push_back(lot);
        what = std::format("lamp removed on lot {:016X} (user-driven)", lot);
        // every room of the lot lights again (07/10, a deleted lamp post kept lighting its wall): a deleted lamp runs no lamp
        // entry update, so the outdoor rooms of the other stories (the walls) kept it in their light lists
        if (lot != 0) LevelLightShare::RelightLotById(lot, "a lamp removed");
    }
    // held lamps that left the list (their lot unloaded or was bulldozed): no streaming, settle, bulk or confirmation wait, as
    // nothing else takes their light off the ground; their lot stays among the snapshot's settled lots for DiffBake
    std::erase_if(g_lodGoneLots, [now](const auto& g) { return now - g.second > std::chrono::seconds(60); });
    for (const auto& [lot, n] : heldGone) {
        counted++;
        userDriven = true;
        what = std::format("lot {:016X}: {} held lamp(s) left the lamp list (user-driven)", lot, n);
        std::erase_if(g_lodGoneLots, [lot](const auto& g) { return g.first == lot; });
        g_lodGoneLots.emplace_back(lot, now);
    }
    // More than 8 changes = lamps switching at dusk / dawn or streaming in bulk; except when they are all switches (no lamp
    // added or removed) of ONE lot: a lot's own lamps switched together (30/09: a town square's 57 lamps were ignored here,
    // so only the slow stuck-countdown fallback took them, ~15-30 s late). Dusk / dawn is still left to the dusk rebuild
    // by the terrain relight (lamp changes by day are not rebuilt), and an unsettled lot is still ignored below.
    const bool oneLotSwitch = changes.size() == 1 && changes.begin()->second.added == 0 && changes.begin()->second.removed == 0;
    const bool bulk = total > 8 && !oneLotSwitch;
    for (const auto& [lot, c] : changes) {
        // World lamps share ID zero. Streaming and the town-wide dawn/dusk switch
        // are not individual edits; only changes of already observed lamps qualify.
        if (!WorldLampPolicy::AcceptEdit(lot, c.added, c.removed, c.edited, c.userEdited)) {
            ignored++;
            continue;
        }
        auto s = g_lotSeen.find(lot);
        if (s == g_lotSeen.end()) { // the lot vanished: streaming out
            ignored++;
            continue;
        }
        LotSeen& seen = s->second;
        const bool settled = now - seen.firstSeen >= std::chrono::seconds(10) && now - seen.lastUncounted >= std::chrono::seconds(5);
        // (2.15.3) not before the world is live: a lamp the game switches on the load screen made the lot's rooms solve at
        // the edit budget (4.4 s of 36 ms frames in a log), as the add / remove path already guards (LevelLightShare)
        // A known lamp moved is such an edit too: during a drag every read moves it, and an unsettled lot (a pick-up, or a
        // neighbour's 8 lamps switching in the same read: bulk) reset lastUncounted at each move, so the ground never took
        // the drag nor, once it stopped, the lamp's last place (a recording: 20 s, no move counted for the lot)
        const bool observedValueEdit = (c.userEdited || c.moved > 0) && c.added == 0 && c.removed == 0 && LevelLightShare::WorldIsLive();
        // Streaming on another lot must not hide a real edit of this lot's known
        // lamps. Additions/removals on this lot still require the streaming guards.
        if (observedValueEdit) seen.explicitEdit = true;
        if ((!settled || bulk) && !observedValueEdit) {
            seen.lastUncounted = now;
            seen.removalPending = false;
            ignored++;
            continue;
        }
        if (c.removed > 0) seen.removalPending = true; // confirmed at the next enumeration
        if (c.added > 0 || c.edited > 0) {
            counted++;
            const bool manual = c.added > 0 || c.moved > 0 || c.userEdited;
            userDriven |= manual;
            if (manual) userLots.push_back(lot);
            what = std::format("lot {:016X}: {} added, {} edited ({} moved), {} removed ({})", lot, c.added, c.edited, c.moved, c.removed, manual ? "manual-driven" : "automatic");
            if (!c.detail.empty()) what += ": " + c.detail;
        }
    }
    g_lotChangesIgnored += ignored;
    if (counted > 0) {
        g_lotChangesCounted += counted;
        g_lastLotChange = what;
        if (userDriven) {
            g_lastUserLots = std::move(userLots);
            g_lotLampUserEdits.fetch_add(1, std::memory_order_relaxed);
        }
        g_lotLampEdits.fetch_add(1, std::memory_order_relaxed);
        if (Recorder::Verbose()) LOG_INFO("[LotLightBridge] Lot lamp change: " + what);
    } else if (ignored > 0) {
        if (Recorder::Verbose())
            LOG_DEBUG(std::format("[LotLightBridge] Lot lamp changes ignored ({} lots; {}): streaming, lots still loading or lamps switching together", ignored,
                                  bulk ? "bulk" : "not settled"));
    }
    if (Recorder::Verbose()) {
        // what changed but does not rebuild (at most once a minute per lot): the diagnosis of lamps that keep changing
        for (const auto& [lot, q] : quiet) {
            auto& at = g_quietLogAt[lot];
            if (at != Clock::time_point{} && now - at < kQuietLogEvery) continue;
            at = now;
            LOG_INFO(std::format("[LotLightBridge] Lamp changes that do not rebuild the terrain, lot {:016X}: {}", lot, q.detail));
        }
    }
    if (now - g_gpuTrace.at >= std::chrono::seconds(1)) {
        GpuLampTrace& t = g_gpuTrace;
        if (Recorder::Verbose() && !t.last.empty())
            LOG_INFO(std::format("[LotLightBridge] GPU-drawn lamps in the lamp list reads (last {} reads): moved and counted {}, other counted {}, below the threshold {}, "
                                 "not in the bake {}, animated {}, unchanged {}, added {}, gone {}; last {}",
                                 t.reads, t.moved, t.otherCounted, t.below, t.notBaked, t.animated, t.same, t.added, t.gone, t.last));
        t = GpuLampTrace{};
        t.at = now;
    }

    // snapshot for the terrain relight: every tracked lamp (baked or not, so a lamp switched off still matches its
    // baked self by position), sorted by lot; the lots and the settled lots. The lamps and lots are rebuilt only when
    // something they are made of changed (snapDirty): unchanged, the rebuild would produce the same vectors.
    if (snapDirty) {
        g_bakeSnap.lamps.clear();
        g_bakeSnap.lots.clear();
        for (const auto& [L, s] : g_lotLampSig) {
            LotLightBridge::BakeLamp b;
            b.lot = s.lot;
            b.type = s.type;
            std::memcpy(b.pos, s.pos, sizeof b.pos);
            std::memcpy(b.rect, s.rect, sizeof b.rect);
            for (int c = 0; c < 3; c++) b.light[c] = LampLight(s, c);
            b.baked = s.baked;
            b.animated = s.animated;
            b.id = L;
            g_bakeSnap.lamps.push_back(b);
        }
        std::stable_sort(g_bakeSnap.lamps.begin(), g_bakeSnap.lamps.end(), [](const LotLightBridge::BakeLamp& a, const LotLightBridge::BakeLamp& b) { return a.lot < b.lot; });
        g_bakeSnap.lots = g_lotsNow; // sorted, unique
    }
    g_bakeSnap.settledLots.clear(); // time-dependent: every refresh
    for (const auto& [lot, seen] : g_lotSeen)
        if (seen.explicitEdit || (now - seen.firstSeen >= std::chrono::seconds(10) && now - seen.lastUncounted >= std::chrono::seconds(5))) g_bakeSnap.settledLots.push_back(lot);
    if (!g_lodGoneLots.empty()) {
        for (const auto& g : g_lodGoneLots) g_bakeSnap.settledLots.push_back(g.first);
        std::sort(g_bakeSnap.settledLots.begin(), g_bakeSnap.settledLots.end());
        g_bakeSnap.settledLots.erase(std::unique(g_bakeSnap.settledLots.begin(), g_bakeSnap.settledLots.end()), g_bakeSnap.settledLots.end());
    }
    g_lampEnumerations++;
}

// Picks up to 16 lamps whose light can reach the roof piece at world position (x, z): chosen per draw from the roof
// position, so the camera (zoom, rotation) never changes which lamps light a roof.
int g_lastLampCandidates = 0; // lamps within reach at the last SelectLamps (light probe detail)

// Memo of SelectLamps (2026-09-29, render thread). Its result is a function of (x, z, maxScore) and g_allLamps alone, and
// g_allLamps changes only in ReadEnumeratedLamps (every 20 frames), which starts a new generation whenever the list is not
// the same bit for bit: a hit returns exactly the rows, count and candidate number the scan would produce (keys are the
// exact float bits, so no two different inputs share an entry). Most roof pieces and objects are drawn at the same place
// frame after frame. The memo is cleared (new generation) and never needs a size limit (direct-mapped, 512 entries).
struct LampMemo {
    uint32_t gen = 0; // 0 = empty
    uint32_t x = 0, z = 0, maxScore = 0;
    int picked = 0, candidates = 0;
    float rows[32][4] = {}; // g_lampData[0..31] as SelectLamps leaves them
    unsigned char cones[16 * sizeof(LampCone)] = {}; // g_lampCone as SelectLamps leaves it (bytes: LampCone's defaults would move the memo out of .bss)
};
constexpr uint32_t kLampMemoSize = 512; // direct-mapped, indexed by the top 9 bits of a hash
static_assert(kLampMemoSize == (1u << (32 - 23)));
static_assert(sizeof(LampMemo::cones) == sizeof(g_lampCone));
LampMemo g_lampMemo[kLampMemoSize];
uint32_t g_lampMemoHits = 0, g_lampMemoMisses = 0;

uint32_t FloatBits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

int SelectLampsScan(float x, float z, float maxScore, bool withExit);

// withExit (objects and fences outside): also the indoor lamps shining out of a house (g_exitLampRows); a separate memo key
int g_lastLampPicked = 0; // (2.15.3) the lamps the last SelectLamps returned (g_lampData / g_lampCone rows; FencePickMemo)
int SelectLamps(float x, float z, float maxScore, bool withExit = false) {
    const uint32_t bx = FloatBits(x), bz = FloatBits(z), bm = FloatBits(maxScore) ^ (withExit ? 0x80000000u : 0u);
    LampMemo& e = g_lampMemo[((bx * 0x9E3779B1u) ^ (bz * 0x85EBCA77u) ^ (bm * 0xC2B2AE3Du)) >> 23]; // top 9 bits: 512 entries
    if (e.gen == g_lampMemoGen && e.x == bx && e.z == bz && e.maxScore == bm) {
        g_lampMemoHits++;
        g_lastLampCandidates = e.candidates;
        std::memcpy(g_lampData, e.rows, sizeof(e.rows));
        std::memcpy(g_lampCone, e.cones, sizeof(e.cones));
        return g_lastLampPicked = e.picked;
    }
    g_lampMemoMisses++;
    const int m = SelectLampsScan(x, z, maxScore, withExit);
    e.gen = g_lampMemoGen;
    e.x = bx;
    e.z = bz;
    e.maxScore = bm;
    e.picked = m;
    e.candidates = g_lastLampCandidates;
    std::memcpy(e.rows, g_lampData, sizeof(e.rows));
    std::memcpy(e.cones, g_lampCone, sizeof(e.cones));
    return g_lastLampPicked = m;
}

int SelectLampsScan(float x, float z, float maxScore, bool withExit) {
    struct Cand { float score; const std::array<float, 8>* v; const LampCone* cone; };
    Cand c[64];
    int n = 0;
    const auto consider = [&](const std::vector<std::array<float, 8>>& rows, const std::vector<LampCone>& cones) {
        for (size_t i = 0; i < rows.size(); i++) {
            const auto& v = rows[i];
            const float dx = v[0] - x, dz = v[2] - z;
            const float d = ApexMath::Sqrt(dx * dx + dz * dz);
            const float score = d - v[3];
            if (score > maxScore) continue; // too far from the lamp's reach
            const Cand cand{score, &v, i < cones.size() ? &cones[i] : nullptr};
            if (n < 64) c[n++] = cand;
            else {
                int worst = 0;
                for (int k = 1; k < 64; k++)
                    if (c[k].score > c[worst].score) worst = k;
                if (score < c[worst].score) c[worst] = cand;
            }
        }
    };
    consider(g_allLamps, g_allCones);
    if (withExit) consider(g_exitLampRows, g_exitCones);
    g_lastLampCandidates = n;
    const int m = std::min(16, n);
    std::partial_sort(c, c + m, c + n, [](const Cand& a, const Cand& b) { return a.score < b.score; });
    std::memset(g_lampData, 0, sizeof(float) * 4 * 32);
    for (LampCone& lc : g_lampCone) lc = LampCone{};
    for (int k = 0; k < m; k++) {
        std::memcpy(g_lampData[k], c[k].v->data(), 16);
        std::memcpy(g_lampData[16 + k], c[k].v->data() + 4, 16);
        if (c[k].cone) g_lampCone[k] = *c[k].cone;
    }
    return m;
}

// The cone factor (LampCone) of a lamp at its head `head` for a point p: S + (1 - S) sat(max(t1, t2)); 1 for a lamp with no cone
float LampConeAt(const LampCone& c, const float* head, const float* p) {
    float l[3] = {head[0] - p[0], head[1] - p[1], head[2] - p[2]};
    const float d = ApexMath::Sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
    if (!(d > 1e-3f)) return 1.0f;
    for (float& v : l) v /= d;
    const float t1 = l[0] * c.c1[0] + l[1] * c.c1[1] + l[2] * c.c1[2] + c.c1[3], t2 = l[0] * c.c2[0] + l[1] * c.c2[1] + l[2] * c.c2[2] + c.c2[3];
    return c.spill + (1.0f - c.spill) * std::clamp(std::max(t1, t2), 0.0f, 1.0f);
}
bool HasCone(const LampCone& c) { return c.spill < 1.0f || c.c1[3] != 1.0f || c.c2[3] != 1.0f; }
// The share of picked lamp k (g_lampData[k], g_lampCone[k]) reaching p: an indoor lamp shining out of a house through an
// opening is tested past the walls of its story through the openings (LevelLightShare::ExitLampVisibility), any other lamp
// by the outside walls and slabs (LampVisibility)
float LampConeVisibility(const LampCone& cone, const float* pr, const float* p, float nearSkip);
float PickedLampVisibility(int k, const float* pr, const float* p, float nearSkip = 0.2f) { return LampConeVisibility(g_lampCone[k], pr, p, nearSkip); }
float LampConeVisibility(const LampCone& cone, const float* pr, const float* p, float nearSkip) {
    if (const uintptr_t light = cone.light) {
        const float v = LevelLightShare::ExitLampVisibility(reinterpret_cast<const void*>(light), pr, p, nearSkip);
        return v < 0.0f ? 0.0f : v; // (not listed any more: dark)
    }
    // (development builds, lamp_visibility_memo) objects are drawn at the same place frame after frame and lamps change
    // every 20 frames at most: the wall and slab test of a lamp and a point is kept, keyed by the exact float bits and by
    // everything else it reads (LampVisibilityState), so a hit returns exactly the value it would compute
    if (!DevSwitches::LampVisibilityMemo() || LevelLightShare::VisibilityDiagArmed()) return LevelLightShare::LampVisibility(pr, p, nearSkip);
    struct VisMemo {
        uint32_t k[7];
        uint64_t state;
        float v;
        bool used;
    };
    static VisMemo s_vis[4096];
    const uint64_t state = LevelLightShare::LampVisibilityState();
    uint32_t key[7];
    std::memcpy(&key[0], pr, 12);
    std::memcpy(&key[3], p, 12);
    std::memcpy(&key[6], &nearSkip, 4);
    uint32_t h = 2166136261u;
    for (uint32_t x : key) h = (h ^ x) * 16777619u;
    h ^= static_cast<uint32_t>(state) ^ static_cast<uint32_t>(state >> 32);
    VisMemo& e = s_vis[(h * 2654435761u) >> 20];
    if (e.used && e.state == state && std::memcmp(e.k, key, sizeof key) == 0) return e.v;
    const float v = LevelLightShare::LampVisibility(pr, p, nearSkip);
    std::memcpy(e.k, key, sizeof key);
    e.state = LevelLightShare::LampVisibilityState(); // (the call may have rebuilt a grid: keyed by what it read)
    e.v = v;
    e.used = e.state == state;
    return v;
}
// A fence piece (point p, 0.5 m above it) set in an outside wall, as garden edging run into a house's wall (an F7 capture: its
// origin on the wall's line, 0.5 m from a sconce inside, so the ray never crossed the wall and the edging glowed). An indoor
// lamp shining out (cone.light) reaches its outdoor face only past that wall: tested 0.15 m beyond the wall from the lamp,
// through its openings as any exit lamp. shortcut: walls along x or z only, add diagonals if edging along one glows
// A piece on an outside wall's line is tested 0.15 m off it: beyond the wall for a lamp shining out of a house (it reaches
// the piece only through the openings), on the lamp's side for any other lamp. A stair set on a foundation's edge has its
// origins on the foundation's wall line, where the ray grazes that wall: neighbouring steps took 0, part or all of the
// lamp by rounding, and the stair showed a cut at every piece.
float FencePieceVisibility(const LampCone& cone, const float* pr, const float* p) {
    const float base[3] = {p[0], p[1] - 0.5f, p[2]};
    for (int axis = 0; axis < 2; axis++) // (axis 0: a wall along x, the piece moved along z; 1: the other way)
        if (LevelLightShare::OnWallLine(base, axis ? 0.0f : 1.0f, axis ? 1.0f : 0.0f, 0.1f)) {
            float q[3] = {p[0], p[1], p[2]};
            const int c = axis ? 0 : 2;
            const float away = p[c] >= pr[c] ? 0.15f : -0.15f;
            q[c] += cone.light ? away : -away;
            return LampConeVisibility(cone, pr, q, 0.05f);
        }
    return LampConeVisibility(cone, pr, p, 0.2f);
}
bool g_lampConeLogged = false, g_fenceConeLogged = false; // render thread

template <typename DrawFn> bool DrawRoof(IDirect3DDevice9* dev, DrawFn draw);

void EnsureReplacement(IDirect3DDevice9* dev) {
    if (g_replacementPs || g_compileTried) return;
    g_compileTried = true;
    const std::string err = CompilePs(dev, kReplacementPsId, &g_replacementPs);
    g_status = err.empty() ? "Active" : "Failed: " + err;
    LOG_INFO("[LotLightBridge] " + g_status);
}

void EnsureWetReplacement(IDirect3DDevice9* dev) {
    if (g_replacementWetPs || g_wetCompileTried) return;
    g_wetCompileTried = true;
    const std::string err = CompilePs(dev, kReplacementWetPsId, &g_replacementWetPs);
    if (!err.empty()) LOG_WARNING("[LotLightBridge] Rain lot light pass: " + err + " (left as the game draws it)");
}

void EnsureTermReplacement(IDirect3DDevice9* dev) {
    if (g_replacementTermPs || g_termCompileTried) return;
    g_termCompileTried = true;
    const std::string err = CompilePs(dev, kReplacementTermPsId, &g_replacementTermPs);
    if (!err.empty()) LOG_WARNING("[LotLightBridge] Lot light pass replaced by another mod: " + err + " (left as that mod draws it)");
}

void EnsureObjectReplacement(IDirect3DDevice9* dev) {
    if (g_objectPs || g_objectCompileTried) return;
    g_objectCompileTried = true;
    const std::string err = CompilePs(dev, kObjectRigPsId, &g_objectPs);
    LOG_INFO("[LotLightBridge] Object shadow fix: " + (err.empty() ? std::string("active") : err));
}

template <typename DrawFn> bool DrawRoof(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_roofFix.load(std::memory_order_relaxed) || !g_curVsIsRoof) return false;
    float world[12];
    if (FAILED(dev->GetVertexShaderConstantF(8, world, 3))) return false; // c8..c10 = world matrix rows, .w = translation
    if (!g_roofPs && !g_roofCompileTried) {
        g_roofCompileTried = true;
        const std::string err = CompilePs(dev, kRoofPsId, &g_roofPs);
        LOG_INFO("[LotLightBridge] Roofs: " + (err.empty() ? std::string("active") : err));
    }
    if (!g_roofPs) return false;
    const int picked = SelectLamps(world[3], world[11], 80.0f);
    g_lampData[32][0] = g_roofStrength.load(std::memory_order_relaxed) * TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); // x the daytime curve (12/10)
    g_lampData[32][1] = static_cast<float>(picked);
    float saved[33][4];
    dev->GetPixelShaderConstantF(20, &saved[0][0], 33);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPs(dev, g_roofPs);
    SetPsConst(dev, 20, &g_lampData[0][0], 33);
    draw();
    SetPsConst(dev, 20, &saved[0][0], 33);
    SetPs(dev, original);
    g_inOwnCall = false;
    ApexUtil::CountOne(g_roofDrawn);
    return true;
}

// ---- Lakes: the game's lake water only reflects a fixed sky cube and gets no lamp light. After the game draws it, an
// additive pass on the same geometry adds lamp reflections and glow (the game's shader and states stay untouched). ----
std::atomic<bool> g_waterFix{false};
std::atomic<float> g_waterStrength{1.0f};
std::atomic<float> g_waterRefl{1.0f};
std::atomic<bool> g_waterFilter{true}, g_waterColorCompression{true};
IDirect3DPixelShader9* g_waterPs = nullptr;
bool g_waterCompileTried = false;
IDirect3DPixelShader9* g_waterSeaPs = nullptr; // the same pass compiled for that sea (macro SEA)
bool g_waterSeaCompileTried = false;
IDirect3DPixelShader9* g_waterWeatherPs = nullptr; // compiled for the lake of rain and snow (macro WEATHER)
bool g_waterWeatherCompileTried = false;
std::atomic<int> g_waterDrawn{0};

// sea = the sea water without the game's reflection (kSeaNoReflPs + kSeaNoReflVs): world-view-projection in VS c0..c3, an
// identity world matrix in c4..c6, the camera in c7; the pass is the lake's, compiled with SEA (other input registers)
// weather = the lake water of rain and snow (kLakeRainPs / kLakeSnowPs + kLakeWeatherVs): the lake's matrices and inputs, the
// pass compiled with WEATHER (camera c3, wave scales c9, wave maps s2 / s3, scene copy s8)
template <typename DrawFn> bool DrawLake(IDirect3DDevice9* dev, DrawFn draw, bool sea = false, bool weather = false) {
    if (!g_waterFix.load(std::memory_order_relaxed)) return false;
    if (sea && !g_curVsIsSea) return false; // another vertex shader: its outputs are unknown
    if (weather && !g_curVsIsLakeWeather) return false;
    if (!sea && !weather && !g_curVsIsLake) {
        static bool logged = false; // the lake pixel shader with another vertex shader: the pass reads the lake one's outputs
        if (!logged) { logged = true; LOG_INFO("[LotLightBridge] Water: lake pixel shader drawn with another vertex shader, skipped"); }
        return false;
    }
    if (!g_waterPs && !g_waterCompileTried) {
        g_waterCompileTried = true;
        const std::string err = CompilePs(dev, kWaterPsId, &g_waterPs);
        LOG_INFO("[LotLightBridge] Water: " + (err.empty() ? std::string("active") : err));
    }
    if (sea && !g_waterSeaPs && !g_waterSeaCompileTried) {
        g_waterSeaCompileTried = true;
        const std::string err = CompilePs(dev, kWaterSeaPsId, &g_waterSeaPs);
        LOG_INFO("[LotLightBridge] Water (sea without reflection): " + (err.empty() ? std::string("active") : err));
    }
    if (weather && !g_waterWeatherPs && !g_waterWeatherCompileTried) {
        g_waterWeatherCompileTried = true;
        const std::string err = CompilePs(dev, kWaterWeatherPsId, &g_waterWeatherPs);
        LOG_INFO("[LotLightBridge] Water (lake in rain and snow): " + (err.empty() ? std::string("active") : err));
    }
    IDirect3DPixelShader9* const passPs = sea ? g_waterSeaPs : weather ? g_waterWeatherPs : g_waterPs;
    if (!passPs) return false;
    float world[12];
    if (FAILED(dev->GetVertexShaderConstantF(sea ? 4 : 8, world, 3))) return false;
    float cam[4]{}; // sea: lamps near the camera (the sea mesh is huge and has no translation)
    if (sea && FAILED(dev->GetVertexShaderConstantF(7, cam, 1))) return false;
    g_inOwnCall = true;
    draw(); // the game's water, unchanged
    const int picked = sea ? SelectLamps(cam[0], cam[2], 150.0f) : SelectLamps(world[3], world[11], 150.0f);
    {
        g_lampData[32][0] = g_waterStrength.load(std::memory_order_relaxed) * TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); // x the daytime curve (12/10)
        g_lampData[32][1] = static_cast<float>(picked);
        g_lampData[32][2] = g_waterFilter.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
        g_lampData[32][3] = g_waterColorCompression.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
        float consts[40][4] = {};
        std::memcpy(consts, g_lampData, sizeof(float) * 4 * 33);
        dev->GetVertexShaderConstantF(sea ? 0 : 4, &consts[33][0], 4); // world-view-projection of the water mesh
        // The shader projects world positions, so turn local->clip into world->clip: M * inverse(World). The water mesh
        // of a rotated lot has a rotated world matrix (rows c8..c10), so subtracting the translation is not enough.
        {
            const float a = world[0], b = world[1], c = world[2], d = world[4], e = world[5], f = world[6], g = world[8], h = world[9], k = world[10];
            const float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
            if (ApexMath::Fabs(det) > 1e-8f) {
                const float id = 1.0f / det;
                float inv[4][4] = {{(e * k - f * h) * id, (c * h - b * k) * id, (b * f - c * e) * id, 0},
                                   {(f * g - d * k) * id, (a * k - c * g) * id, (c * d - a * f) * id, 0},
                                   {(d * h - e * g) * id, (b * g - a * h) * id, (a * e - b * d) * id, 0},
                                   {0, 0, 0, 1}};
                const float t[3] = {world[3], world[7], world[11]};
                for (int r = 0; r < 3; r++) inv[r][3] = -(inv[r][0] * t[0] + inv[r][1] * t[1] + inv[r][2] * t[2]);
                float vp[4][4];
                for (int r = 0; r < 4; r++)
                    for (int col = 0; col < 4; col++)
                        vp[r][col] = consts[33 + r][0] * inv[0][col] + consts[33 + r][1] * inv[1][col] + consts[33 + r][2] * inv[2][col] + consts[33 + r][3] * inv[3][col];
                std::memcpy(consts[33], vp, sizeof(vp)); // translation c57 stays 0: positions are world positions
            } else {
                consts[37][0] = world[3]; consts[37][1] = world[7]; consts[37][2] = world[11];
            }
        }
        consts[38][0] = g_waterRefl.load(std::memory_order_relaxed);
        // Scene depth for the reflection ray march: Depth Blur's INTZ, readable once it is unbound as depth-stencil.
        IDirect3DTexture9* depthTex = DepthShare::Texture();
        IDirect3DSurface9* curDs = nullptr;
        ExtraHooks::RawGetDepthStencilSurface(dev, &curDs);
        const bool useDepth = depthTex && curDs && curDs == DepthShare::Surface();
        if (useDepth) {
            // device z = A + B / w, from the projection rows: row2 = A * row3 + (0, 0, 0, B)
            const float* r2 = consts[35];
            const float* r3 = consts[36];
            const float d33 = r3[0] * r3[0] + r3[1] * r3[1] + r3[2] * r3[2];
            const float A = d33 > 1e-12f ? (r2[0] * r3[0] + r2[1] * r3[1] + r2[2] * r3[2]) / d33 : 1.0f;
            consts[39][0] = A;
            consts[39][1] = r2[3] - A * r3[3];
            consts[39][2] = 1.0f;
        }
        float saved[40][4];
        dev->GetPixelShaderConstantF(20, &saved[0][0], 40);
        IDirect3DBaseTexture9* old7 = nullptr;
        DWORD s7u = 0, s7v = 0, s7min = 0, s7mag = 0, s7mip = 0, s7srgb = 0, zen = 0;
        if (useDepth) {
            D3D9Hooks::GetBoundTexture(dev, 7, &old7);
            dev->GetSamplerState(7, D3DSAMP_ADDRESSU, &s7u);
            dev->GetSamplerState(7, D3DSAMP_ADDRESSV, &s7v);
            dev->GetSamplerState(7, D3DSAMP_MINFILTER, &s7min);
            dev->GetSamplerState(7, D3DSAMP_MAGFILTER, &s7mag);
            dev->GetSamplerState(7, D3DSAMP_MIPFILTER, &s7mip);
            dev->GetSamplerState(7, D3DSAMP_SRGBTEXTURE, &s7srgb);
            dev->GetRenderState(D3DRS_ZENABLE, &zen);
            dev->SetRenderState(D3DRS_ZENABLE, FALSE);
            ExtraHooks::RawSetDepthStencilSurface(dev, nullptr);
            SetTex(dev, 7, depthTex);
            dev->SetSamplerState(7, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(7, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(7, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(7, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(7, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            dev->SetSamplerState(7, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        DWORD ab, sb, db, bo, sep, zw, cw, at;
        dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
        dev->GetRenderState(D3DRS_SRCBLEND, &sb);
        dev->GetRenderState(D3DRS_DESTBLEND, &db);
        dev->GetRenderState(D3DRS_BLENDOP, &bo);
        dev->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &sep);
        dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
        dev->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
        dev->GetRenderState(D3DRS_ALPHATESTENABLE, &at);
        IDirect3DPixelShader9* original = g_curPs;
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE); // premultiplied: reflection * a + lamps
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        SetPs(dev, passPs);
        SetPsConst(dev, 20, &consts[0][0], 40);
        DepthShare::SetInternalPass(true); // ZENABLE is off here: not the first UI draw for Depth Blur
        draw();
        DepthShare::SetInternalPass(false);
        SetPsConst(dev, 20, &saved[0][0], 40);
        if (useDepth) {
            SetTex(dev, 7, old7);
            if (old7) old7->Release();
            dev->SetSamplerState(7, D3DSAMP_ADDRESSU, s7u);
            dev->SetSamplerState(7, D3DSAMP_ADDRESSV, s7v);
            dev->SetSamplerState(7, D3DSAMP_MINFILTER, s7min);
            dev->SetSamplerState(7, D3DSAMP_MAGFILTER, s7mag);
            dev->SetSamplerState(7, D3DSAMP_MIPFILTER, s7mip);
            dev->SetSamplerState(7, D3DSAMP_SRGBTEXTURE, s7srgb);
            ExtraHooks::RawSetDepthStencilSurface(dev, curDs);
            dev->SetRenderState(D3DRS_ZENABLE, zen);
        }
        if (curDs) curDs->Release();
        SetPs(dev, original);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, at);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, cw);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, zw);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, sep);
        dev->SetRenderState(D3DRS_BLENDOP, bo);
        dev->SetRenderState(D3DRS_DESTBLEND, db);
        dev->SetRenderState(D3DRS_SRCBLEND, sb);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, ab);
        g_waterDrawn.fetch_add(1, std::memory_order_relaxed);
    }
    g_inOwnCall = false;
    return true;
}

// ---- Snow: the lot light pass has a much bigger snow variant (snow normals, snow mask). Instead of rewriting it, its
// bytecode is patched: after "texld r0, v3, s2" (lot light map) and the following "mul r0.xyz, r1.w, r0" (light basis
// factor) insert "texld r7, v7(TEXCOORD1), s12", r7 x4 and "max r0.xyz, r0, r7", so it takes the brighter of the lot
// light map and the terrain light map. The x4 undoes the "mul r0.xyz, r4, c9.x" (0.25) this variant applies to lamp
// light further down; the world snow terrain uses the light map x c7.x (1). Its VS outputs the terrain uv in TEXCOORD1
// (c15) and gets the chunk centre in c16. ----
std::vector<DWORD> ShaderCode(IDirect3DPixelShader9* ps);
IDirect3DPixelShader9* g_snowPs = nullptr;
bool g_snowTried = false;
std::atomic<int> g_snowDrawn{0};

// The patch itself: ShaderPatches::PatchLotTerrainMax (shader_patches.cpp, checked offline by tools/floor_shade_check)
using ShaderPatches::PatchLotTerrainMax;
constexpr DWORD kMaskConst = ShaderPatches::kLotMaskConst;

// The cut variant (kSnowLotCutPs, the ground under a rug): its last sampler is s12, the terrain light goes in s13
IDirect3DPixelShader9* g_snowCutPs = nullptr;
bool g_snowCutTried = false;
bool g_snowMasked = false, g_snowCutMasked = false, g_meltMasked = false; // the patched copies with the room mask
bool g_snowExit = false, g_snowCutExit = false, g_meltExit = false;       // (2.15.3) and with the indoor light on the ground
// The snowy pass's copy: with the room mask and the indoor light on the ground, else with the mask, else plain
// (PatchLotTerrainMax); masked / exit tell which one was made
IDirect3DPixelShader9* PatchSnowPass(IDirect3DDevice9* dev, const std::vector<DWORD>& code, DWORD lastSampler, DWORD newSampler, bool& masked, bool& exit) {
    masked = exit = false;
    if (code.empty()) return nullptr;
    for (int kind = 0; kind < 3; kind++) {
        std::vector<DWORD> t = code;
        IDirect3DPixelShader9* ps = nullptr;
        if (!PatchLotTerrainMax(t, lastSampler, newSampler, kind < 2, kind == 0) ||
            !ShaderPatches::PatchLotTerrainEdges(t, kind == 0) || FAILED(dev->CreatePixelShader(t.data(), &ps)) || !ps) continue;
        masked = kind < 2;
        exit = kind == 0;
        return ps;
    }
    return nullptr;
}
// The room mask for a snowy pass: the lot found by the world matrix (VS c8 / c10, else c9 / c11), PS c200 / c201 and the
// sampler set and put back (white, rows 0: mask 1, when the lot is unknown); with exit also the gate c202 of the indoor
// light on the ground (1 while that option is active)
struct MaskBind {
    IDirect3DDevice9* dev;
    bool on = false, saved = false;
    UINT count = 2;
    float old[12] = {};
    std::optional<SamplerBind> bind;
    MaskBind(IDirect3DDevice9* d, bool masked, DWORD sampler, const float k[4], const float c15[4], bool exit = false) : dev(d), on(masked) {
        if (!on) return;
        float m[16] = {};
        const LotRect* r = nullptr;
        float rows[8];
        if (SUCCEEDED(dev->GetVertexShaderConstantF(8, m, 4))) {
            if ((r = FindLotRect(&m[0], &m[8]))) bind.emplace(dev, sampler, LotMaskFor(dev, k, c15, &m[0], &m[8], r, rows), D3DTEXF_NONE);
            else if ((r = FindLotRect(&m[4], &m[12]))) bind.emplace(dev, sampler, LotMaskFor(dev, k, c15, &m[4], &m[12], r, rows), D3DTEXF_NONE);
        }
        if (!r) bind.emplace(dev, sampler, LotMaskFor(dev, k, c15, m, m, nullptr, rows), D3DTEXF_NONE);
        count = exit ? 3 : 2;
        saved = SUCCEEDED(dev->GetPixelShaderConstantF(kMaskConst, old, count));
        SetPsConst(dev, kMaskConst, rows, 2);
        if (exit) {
            const float gate[4] = {LevelLightShare::IndoorLightOnGroundActive() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
            SetPsConst(dev, kMaskConst + 2, gate, 1);
        }
    }
    ~MaskBind() {
        if (on && saved) SetPsConst(dev, kMaskConst, old, count);
    }
};

// Winter and melting snow use the same three-metre transition as the dry lot
// pass. The terrain side already contains the lamps crossing the lot border.
struct SnowEdgeBind {
    IDirect3DDevice9* dev;
    float old[12]{};
    bool saved = false, ready = false;
    SnowEdgeBind(IDirect3DDevice9* d, const float k[4], const float centre[4]) : dev(d) {
        saved = SUCCEEDED(dev->GetPixelShaderConstantF(ShaderPatches::kLotEdgeConst, old, 3));
        if (!saved) return;
        float m[16]{}, edge[12]{};
        const LotRect* r = nullptr;
        int first = 0, third = 8;
        if (SUCCEEDED(dev->GetVertexShaderConstantF(8, m, 4))) {
            r = FindLotRect(m, m + 8);
            if (!r) {
                r = FindLotRect(m + 4, m + 12);
                first = 4, third = 12;
            }
        }
        if (r) NoteLotDraw((static_cast<uint64_t>(r->lotHi) << 32) | r->lotLo);
        else g_lotRectMiss = true;
        LotEdgeConstants(k, centre, m + first, m + third, r, edge);
        edge[10] = 3.0f;
        edge[11] = 2.0f;
        ready = SUCCEEDED(D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, ShaderPatches::kLotEdgeConst, edge, 3));
    }
    ~SnowEdgeBind() {
        if (saved) SetPsConst(dev, ShaderPatches::kLotEdgeConst, old, 3);
    }
};

// Melting snow (kMeltLotPs): the patched copy, made once from the first such shader drawn
IDirect3DPixelShader9* g_meltPs = nullptr;
bool g_meltTried = false;

template <typename DrawFn> bool DrawLotSnow(IDirect3DDevice9* dev, DrawFn draw, bool cut = false) {
    if (!g_curVsIsSnowLot) return false;
    IDirect3DPixelShader9*& snowPs = cut ? g_snowCutPs : g_snowPs;
    bool& tried = cut ? g_snowCutTried : g_snowTried;
    const DWORD terrainSampler = cut ? 13 : 12;
    if (!snowPs && !tried) {
        tried = true;
        // patched from the shader the game has bound (this runs only for PsClass::LotLightSnow, an exact match)
        bool& masked = cut ? g_snowCutMasked : g_snowMasked;
        bool& exit = cut ? g_snowCutExit : g_snowExit;
        snowPs = PatchSnowPass(dev, ShaderCode(g_curPs), terrainSampler - 1, terrainSampler, masked, exit);
        const bool ok = snowPs != nullptr;
        LOG_INFO(std::string("[LotLightBridge] Snow") + (cut ? " (ground under rugs)" : "") + ": " +
                 (ok ? (masked ? (exit ? "active (room mask, indoor light on the ground)" : "active (room mask)") : "active (no room mask)") : "failed"));
    }
    if (!snowPs) return false;
    float v[8];
    if (FAILED(dev->GetVertexShaderConstantF(15, v, 2)) || !Near(v[0], 1.0f / 256.0f) || !Near(v[1], 1.0f / 256.0f)) return false;
    // The terrain light the lot is compared with: the world atlas when it is ready (a lot can reach past its "home"
    // chunk, c16: LightProbe-m76, lot at z 1290 on the chunk ending at z 1280, drew the chunk's clamped edge row and
    // came out dark next to a lit sidewalk), else the home chunk's own map as before. The VS computes the uv as
    // (world.xz - c16.xz) * c15.xy + c15.zw, so for the atlas (uv = world.xz * a.xy + a.zw) c15 becomes
    // (a.xy, a.zw + c16.xz * a.xy) for this draw.
    float atlasC[4]{};
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(atlasC);
    IDirect3DBaseTexture9* terrain = atlas;
    if (!atlas) {
        auto it = g_chunks.find(Key(v[4], v[6])); // c16.xz = chunk centre
        if (it == g_chunks.end() || !it->second.tex) {
            g_lotMissing.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        terrain = ChunkTexture(it->first, it->second.tex);
    }
    const float atlasMap[4] = {atlasC[0], atlasC[1], atlasC[2] + v[4] * atlasC[0], atlasC[3] + v[6] * atlasC[1]};
    SnowEdgeBind edgeBind(dev, atlas ? atlasMap : v, &v[4]);
    if (!edgeBind.ready) return false;
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        // s12 = the terrain light (clamp, linear, linear mips, no sRGB): only the states that differ are set and restored
        SamplerBind terrainMap(dev, terrainSampler, terrain);
        const bool masked = cut ? g_snowCutMasked : g_snowMasked;
        MaskBind maskBind(dev, masked, terrainSampler + 1, atlas ? atlasMap : v, &v[4], cut ? g_snowCutExit : g_snowExit);
        SetPs(dev, snowPs);
        if (atlas) SetVsConst(dev, 15, atlasMap, 1);
        // c4.x scales max(lot map, terrain) only. TerrainConst = the world terrain's LampScale (92582b6 gave terrain and dry lots
        // the daytime lamp term, not this pass: snowy lots lost the street-lamp pool at dusk, a cut at the lot edge, 06/10).
        // At full night LampScale equals the previous ConstGain(GroundGain()).
        TerrainConst lampGain(dev, 4, false);
        draw();
        if (atlas) SetVsConst(dev, 15, v, 1);
        SetPs(dev, original);
    }
    g_inOwnCall = false;
    g_snowDrawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// The lot light pass while snow melts (kMeltLotPs, F7: the lot kept the game's light next to Apex's world
// terrain, a cut at the lot edge). Same lamp term as the snowy pass, so the same patch (terrain light in s14); its VS
// gives the terrain uv in TEXCOORD1 from c14/c15 like the dry lot pass, so the atlas goes through VS c14 as there.
template <typename DrawFn> bool DrawLotMelt(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_meltPs && !g_meltTried) {
        g_meltTried = true;
        g_meltPs = PatchSnowPass(dev, ShaderCode(g_curPs), 13, 14, g_meltMasked, g_meltExit);
        const bool ok = g_meltPs != nullptr;
        LOG_INFO(std::string("[LotLightBridge] Melting snow (lot light pass): ") + (ok ? "active" : "failed, left as the game draws it"));
    }
    if (!g_meltPs) return false;
    float v[8];
    if (FAILED(dev->GetVertexShaderConstantF(14, v, 2)) || !Near(v[0], 1.0f / 256.0f) || !Near(v[1], 1.0f / 256.0f)) return false;
    float atlasC[4]{};
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(atlasC);
    IDirect3DBaseTexture9* terrain = atlas;
    if (!atlas) {
        auto it = g_chunks.find(Key(v[4], v[6])); // c15.xz = chunk centre
        if (it == g_chunks.end() || !it->second.tex) {
            g_lotMissing.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        terrain = ChunkTexture(it->first, it->second.tex);
    }
    const float atlasMap[4] = {atlasC[0], atlasC[1], atlasC[2] + v[4] * atlasC[0], atlasC[3] + v[6] * atlasC[1]};
    SnowEdgeBind edgeBind(dev, atlas ? atlasMap : v, &v[4]);
    if (!edgeBind.ready) return false;
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind terrainMap(dev, 14, terrain);
        MaskBind maskBind(dev, g_meltMasked, 15, atlas ? atlasMap : v, &v[4], g_meltExit);
        SetPs(dev, g_meltPs);
        if (atlas) SetVsConst(dev, 14, atlasMap, 1);
        TerrainConst lampGain(dev, 4, false); // c4.x scales max(lot map, terrain), as in the snowy pass
        draw();
        if (atlas) SetVsConst(dev, 14, v, 1);
        SetPs(dev, original);
    }
    g_inOwnCall = false;
    g_snowDrawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// ---- Roads. Every road piece (straight road + sidewalk, lane markings, corners, the edge blended into the terrain: 4
// shader variants seen so far) is drawn with the same vertex shader (shader_ids.h kRoadVs). It samples its own
// copy of the chunk light map with the terrain uv (local xz / 256 + 0.5, VS c16) and the chunk centre in the world
// matrix (VS c8.w, c10.w). That copy does not get the lamps the world terrain map has, so roads stayed dark next to lit
// ground. Any pixel shader drawn with that vertex shader is patched by pattern (ShaderPatches::PatchRoad): max with the
// terrain map on a free sampler; with the smoothed map ready it also replaces the road's own copy. Where the shader has
// the sidewalk snow blend, "Calcada com neve pisada" mixes the plain road texture back on the bright parts.
struct PatchedPs {
    IDirect3DPixelShader9* ps = nullptr;
    bool tried = false;
    ShaderPatches::RoadPatch road;
    ShaderPatches::FloorPatch floor;
    ShaderPatches::InstancedPatch inst;
    ShaderPatches::SnowCoverPatch snow;
    ShaderPatches::ObjectLampPatch obj;
    ShaderPatches::IndoorBasisPatch indoor;
    ShaderPatches::BasisSmoothPatch smooth;
    ShaderPatches::RoomMapPatch room;
    ShaderPatches::WindowOutdoorPatch window;
    ShaderPatches::WallScalePatch wall;
    ShaderPatches::RoomReadWallsPatch roomRead; // (2.17.1) a floor map's read off the walls (PatchRoomMapReadWalls)
    DWORD nightConst = 0;
    int cubeTint = -1; // PatchCubeTint
    DWORD nativeAlphaSampler = 0;
    DWORD nativeAlphaSource = 0;
    DWORD terrainDayConst = 0;
    DWORD shadeSampler = 0; // PatchTerrainShade
};
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_roadPs, g_floorPs, g_snowFloorPs, g_snowFloorPs0, g_leafPs, g_fencePs, g_snowCoverPs, g_snowReliefPs, g_objLampPs;
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_terrainAlphaPs;
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_wallScalePs; // outside walls with the outdoor scale (DrawWallGain)
// Winter floor and snow-on-floor copies with the ground lamp shade, per (kind, where the vertex shader writes world y):
// FloorShadeKey; the copies without it stay in g_floorPs / g_snowFloorPs / g_snowFloorPs0
std::map<int, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>> g_floorShadePs;
int FloorShadeKey(int kind, const ShaderPatches::WorldY& y) { return (kind * 16 + y.texcoord) * 4 + y.comp; }
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_terrainDayPs;
// the same two with the walls' shade on the world grass around lots (PatchTerrainShade, ChunkShadeTexture)
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_terrainShadePs, g_terrainDayShadePs, g_roadShadePs;
std::atomic<int> g_roadDrawn{0}, g_floorDrawn{0}, g_snowFloorDrawn{0}, g_leafDrawn{0}, g_roofSnowDrawn{0}, g_foliageDrawn{0}, g_foliageDayScaled{0}, g_foliageReachLaw{0}, g_fenceDrawn{0}, g_snowCoverDrawn{0}, g_snowReliefDrawn{0}, g_objLampDrawn{0};
// Buildings block light on objects (12/10; LevelLightShare::LampVisibility), render thread only (plain counters, read by
// Status on the same thread): the lamps objects and windows (obj) and fences (fence) left out (a wall or a slab between, or
// under 1% left at a slab's edge) or kept dimmed at a slab's edge, and the object and window draws whose ground light faded
// because they stand above every lamp head around (the ground gate, below)
uint32_t g_objLampsLeftOut = 0, g_objLampsDimmed = 0, g_fenceLampsLeftOut = 0, g_fenceLampsDimmed = 0, g_objGroundGated = 0;
// Outdoor object draws that placed no per-pixel lamp and kept the game's rig, its lamp colours scaled by the daytime curve
// (DrawObjectLamp, 12/10), render thread
uint32_t g_objRigDayScaled = 0;
// Realistic lamp reach on objects, fences and windows (12/10, F7 20-31-19 / 20-31-21 at a red garden post: a balcony band
// and a column 5.5-9.8 m away went black at the first law's R = 7.82 m while the outdoor wall behind them, on the reach law,
// stayed lit). While LevelLightShare::RealisticReachActive(), the per-pixel lamps take the outdoor walls' law (lamp_reach.h,
// ShaderPatches AppendLampLaw) from patched copies of their own (the caches below; the first law's copies stay for the
// option off), and the walls' own scale (ReachLampScale). Render thread: the draws by the reach law (objects, fences,
// windows) and those that kept the first law because the shader had no room for the 2 more rows.
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_objLampPsReach, g_fencePsReach;
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_fenceCapPs[2];
uint32_t g_reachObjDraws = 0, g_reachFenceDraws = 0, g_reachWindowDraws = 0, g_reachLawRefused = 0;
// The game's lamp scale of the outdoor walls (the native cK.x DrawWallGain reads; F7 20-31-19 at night drew c3.x 0.309124 =
// 1 x the walls' gain 0.309124 of that capture's settings), render thread. The reach law gives objects the walls' scale.
// Read only while the walls' gain is on and a recognised wall is drawn (DrawWallGain), by day too, where it can be 0 (F7
// 10:28:03, validation page). (12/10 review: a value kept from the day left every reach object, fence and window without
// lamp light at night while no wall was drawn, or with the walls' gain off.) NativeWallScale() trusts it for 2 s after it
// was read (g_lotDrawTick, the Present tick), else takes the daytime curve's value LampDay(night), 1 at night (F7 20-31-19).
// (12/10, one daytime curve: the fallback was 1 at any level, so at dusk with no wall drawn the columns took the night
// scale while the walls took the day one; before full night WallLampScale no longer reads the native value anyway.)
std::atomic<float> g_nativeWallScale{1.0f}; // (14/10: atomics, read by ObjectLampColourAt on the light tree thread too)
std::atomic<DWORD> g_nativeWallTick{0};     // g_lotDrawTick when it was read; 0 = never
// (2.15.3) DrawWallGain stores the scale (relaxed), then the tick (release); a reader that sees the tick sees that scale or
// a later one (acquire), as with the sequentially consistent stores before, without a locked exchange per wall draw
bool NativeWallFresh() { const DWORD at = g_nativeWallTick.load(std::memory_order_acquire), draw = g_lotDrawTick; return at && draw - at <= 2000; }
float NativeWallScale() { return NativeWallFresh() ? static_cast<float>(g_nativeWallScale) : TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); }
constexpr float kPixelLampTrimUnit = 0.75f; // the default of the per-pixel lamp and fence sliders: x1 of the walls' scale (reach)
std::atomic<bool> g_objPixel{true};
std::atomic<float> g_objPixelStrength{1.0f};
std::atomic<bool> g_objPixelLamps{true};          // outdoor rig objects: world lamps per pixel instead of the rig lamps
bool g_offScreenTarget = false; // render target 0 is not the size of the back buffer (a photo or a reflection, not the screen)
std::atomic<float> g_objPixelLampStrength{1.0f};
// Windows take outdoor light (experimental, off by default): see DrawWindowOutdoor
std::atomic<bool> g_windowOutdoor{true};
constexpr float kWindowWallSkip = 0.75f;  // a wall this close to an object's origin is its own wall (a turned window's origin is 0.5 m in)
constexpr float kWindowPlanReach = 0.75f; // metres along the normal at which the house plan is read
std::atomic<bool> g_fenceFix{true};
std::atomic<float> g_fenceStrength{1.0f};
std::atomic<float> g_sidewalkClear{0.5f};

std::vector<DWORD> ShaderCode(IDirect3DPixelShader9* ps) {
    UINT size = 0;
    if (!ps || FAILED(ps->GetFunction(nullptr, &size)) || size < 8 || size > 65536) return {};
    std::vector<DWORD> t(size / 4);
    if (FAILED(ps->GetFunction(t.data(), &size))) return {};
    return t;
}

// A shader's name across sessions, as in ShadersRecusados
uint32_t ShaderHash(const std::vector<DWORD>& t) {
    uint32_t h = 2166136261u;
    for (DWORD d : t) h = (h ^ d) * 16777619u;
    return h;
}

// Development build: keeps the bytecode of every shader pair a fix refused, in Apex Radiance\ShadersRecusados, so it can be
// studied offline (the log only has the shader's address, which changes between sessions).
void SaveRefused(const char* what, const std::vector<DWORD>& ps) {
    if (kPublicBuild) return;
    try {
        std::string tag;
        for (const char* c = what; *c; ++c) tag += std::isalnum(static_cast<unsigned char>(*c)) ? *c : '_';
        // Named by content (the address changes every session), written once, at most 300 files per session.
        static int written = 0;
        if (written >= 300) return;
        const std::filesystem::path dir = std::filesystem::path(ApexPaths::ApexDirectory()) / L"ShadersRecusados";
        const auto save = [&](const std::string& name, const std::vector<DWORD>& data) {
            if (std::filesystem::exists(dir / name)) return;
            std::filesystem::create_directories(dir);
            std::ofstream(dir / name, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size() * 4));
            written++;
        };
        const uint32_t psHash = ShaderHash(ps);
        save(std::format("{}_PS_{:08X}.bin", tag, psHash), ps);
        UINT size = 0;
        if (g_curVs && SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
            std::vector<DWORD> vs(size / 4);
            if (SUCCEEDED(g_curVs->GetFunction(vs.data(), &size))) save(std::format("{}_PS_{:08X}_VS_{:08X}.bin", tag, psHash, ShaderHash(vs)), vs);
        }
    } catch (...) {
    }
}

// (2.15.3) The last answers of PatchedFor, by cache and shader: a draw asks one to three of these maps, thousands of times a
// frame, for the shader the game has set again and again. Exact: an entry is never erased while the hooks run (the maps
// only grow, and an unordered_map keeps its elements' addresses), and Shutdown, which empties them, moves the generation.
struct PatchedFront {
    const void* cache = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    PatchedPs* p = nullptr;
    uint32_t gen = 0;
};
PatchedFront g_patchedFront[32]; // render thread
uint32_t g_patchedGen = 1;

// Patched copy of the current pixel shader, made once per shader with `patch`. variant (12/10, realistic reach): a second
// copy of a shader another patch already took; refused, that first copy keeps drawing it, and the shader, saved under the
// first patch's name when it was refused there, is not saved again.
template <typename PatchFn>
PatchedPs& PatchedFor(IDirect3DDevice9* dev, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>& cache, const char* what, PatchFn patch, bool variant = false) {
    const uint32_t slotKey = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&cache) ^ (reinterpret_cast<uintptr_t>(g_curPs) >> 4));
    PatchedFront& front = g_patchedFront[(slotKey * 2654435761u) >> 27];
    if (front.cache == &cache && front.ps == g_curPs && front.gen == g_patchedGen) return *front.p;
    PatchedPs& p = cache[g_curPs];
    front = {&cache, g_curPs, &p, g_patchedGen};
    if (!p.tried) {
        p.tried = true;
        std::vector<DWORD> t = ShaderCode(g_curPs);
        const std::vector<DWORD> original = t;
        const bool matched = !t.empty() && patch(t, p);
        const HRESULT hr = matched ? dev->CreatePixelShader(t.data(), &p.ps) : E_FAIL;
        if (matched && SUCCEEDED(hr)) LOG_INFO(std::format("[LotLightBridge] {}: shader {:08X} patched", what, reinterpret_cast<uintptr_t>(g_curPs)));
        else {
            p.ps = nullptr;
            if (matched)
                LOG_WARNING(std::format("[LotLightBridge] {}: shader {:08X} refused by D3D ({:08X}){}", what, reinterpret_cast<uintptr_t>(g_curPs), static_cast<uint32_t>(hr),
                                        variant ? ", the first copy draws it" : ""));
            else
                LOG_INFO(std::format("[LotLightBridge] {}: shader {:08X} (PS_{:08X}) does not have the expected pattern, {}", what, reinterpret_cast<uintptr_t>(g_curPs),
                                     ShaderHash(original), variant ? "the first copy draws it" : "left as the game draws it"));
            if (!original.empty() && !variant) SaveRefused(what, original);
        }
    }
    return p;
}

template <typename DrawFn> bool DrawRoad(IDirect3DDevice9* dev, DrawFn draw) {
    PatchedPs& p = PatchedFor(dev, g_roadPs, "Road", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchRoad(t, pp.road); });
    if (!p.ps) return false;
    float m[4], w[12];
    if (FAILED(dev->GetVertexShaderConstantF(g_curRoadMap, m, 1)) || !Near(m[0], 1.0f / 256.0f) || !Near(m[1], 1.0f / 256.0f) || !Near(m[2], 0.5f) || !Near(m[3], 0.5f)) return false;
    if (FAILED(dev->GetVertexShaderConstantF(8, w, 3))) return false;
    auto it = g_chunks.find(Key(w[3], w[11])); // world matrix translation = chunk centre
    if (it == g_chunks.end() || !it->second.tex) {
        g_lotMissing.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    // (15/10) the walls' shade on the lamp light around lots, as on the world grass next to the road (ChunkShadeTexture): the
    // copy with the shade read after the max, when the chunk has one and the copy is accepted
    IDirect3DTexture9* const shade = ChunkShadeTexture(dev, it->first);
    PatchedPs* const shaded = shade ? &PatchedFor(dev, g_roadShadePs, "Road with wall shade", [](std::vector<DWORD>& t, PatchedPs& pp) {
        return ShaderPatches::PatchRoad(t, pp.road, true);
    }, true) : nullptr;
    const bool useShade = shaded && shaded->ps && shaded->road.shadeSampler >= 0 && shaded->road.lightSampler == p.road.lightSampler &&
                          shaded->road.extraSampler == p.road.extraSampler && shaded->road.sidewalkConst == p.road.sidewalkConst &&
                          shaded->road.scaleConst == p.road.scaleConst && shaded->road.reflectConst == p.road.reflectConst;
    // With the smoothed map ready, the road's own copy (the blocky DXT5 one) is replaced by it too, so roads and
    // sidewalks get exactly the same clean light as the ground next to them.
    IDirect3DTexture9* smooth = LightmapSmooth::Find(it->first);
    IDirect3DBaseTexture9* oldLight = nullptr;
    if (smooth) D3D9Hooks::GetBoundTexture(dev, p.road.lightSampler, &oldLight);
    float oldC[4] = {};
    const bool sidewalk = p.road.sidewalkConst >= 0;
    if (sidewalk) dev->GetPixelShaderConstantF(p.road.sidewalkConst, oldC, 1);
    const float c[4] = {g_sidewalkClear.load(std::memory_order_relaxed), 0, 0, 0};
    // Wet roads reflect a fixed daylight sky cube that the game never darkens: at night the whole road and sidewalk turned grey
    // (F7: about 0.6 of it reflected, more than the road's own light). It follows the daylight, as the game's sky colours do.
    float oldW[4] = {};
    const bool wet = p.road.reflectConst >= 0;
    if (wet) dev->GetPixelShaderConstantF(p.road.reflectConst, oldW, 1);
    const float sky[4] = {1.0f - g_skyNight.load(std::memory_order_relaxed), 0, 0, 0};
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind terrain(dev, p.road.extraSampler, ChunkTexture(it->first, it->second.tex));
        std::optional<SamplerBind> shadeMap;
        if (useShade) shadeMap.emplace(dev, static_cast<DWORD>(shaded->road.shadeSampler), shade, D3DTEXF_LINEAR);
        if (smooth) SetTex(dev, p.road.lightSampler, smooth);
        if (sidewalk) SetPsConst(dev, p.road.sidewalkConst, c, 1);
        if (wet) SetPsConst(dev, p.road.reflectConst, sky, 1);
        SetPs(dev, useShade ? shaded->ps : p.ps);
        ConstGain lampGain(dev, p.road.scaleConst, RoadDayGain()); // the road's lamp scale, after the max with the terrain
        draw();
        SetPs(dev, original);
        if (wet) SetPsConst(dev, p.road.reflectConst, oldW, 1);
        if (sidewalk) SetPsConst(dev, p.road.sidewalkConst, oldC, 1);
        if (smooth) SetTex(dev, p.road.lightSampler, oldLight);
    }
    if (oldLight) oldLight->Release();
    g_inOwnCall = false;
    ApexUtil::CountOne(g_roadDrawn);
    return true;
}

// ---- Snowy floor tiles (shader_ids.h kFloorVs). The pixel shader lights them only with the lot's own light
// map (x the light basis x 0.25), so street lamps never reach them. Its vertex shader already outputs world xz in
// TEXCOORD0.zw, so the patched shader (ShaderPatches::PatchFloor) reads the world light atlas there
// (lightmap_smooth.cpp): brightest of the lot map and the ground light, like the snowy lot ground. ----
// ---- Fences, railings, posts, stairs (instanced lot structures, ShaderPatches::IsInstancedStructureVs). Their vertex
// shader takes lamp light only from the rig's "vertex light" arrays, which the game fills only with overflow lights
// (usually none: VS c4..c11 = 0 in every fence capture), and one rig serves a whole group from its centre. The patched
// pixel shader (ShaderPatches::PatchInstancedLamps) uses max(vertex lights, ground light atlas at the pixel) instead,
// so every rail gets the same lamp light as the ground next to it. ----
// The centre and half extent (xz) of an instanced group: the mean of its instance positions (stream 1, the first float3
// of each record: world position, as the F7 capture reads them). Kept per set of origins (InstancedGroupCentre); render thread.
constexpr unsigned kGroupPieces = 32;
struct GroupCentre {
    float x = 0, y = 0, z = 0, ext = 0;
    float minY = 0; // lowest instance origin; mixed-height runs retain their ground response
    float a[3] = {}, b[3] = {}; // the group's two ends (the instance farthest from the centre, then the one farthest from it)
    // (12/10, F7 18-17-00 #393: the centre of an L-shaped balcony band of 33 pieces stood in open air, 3.6 m from the nearest
    // piece) up to kGroupPieces of its pieces, evenly through the buffer: DrawInstanced tests each lamp from the one nearest it
    float piece[kGroupPieces][3] = {};
    unsigned pieces = 0;
    DWORD at = 0;
    bool ok = false;
    uint32_t read = 0; // (2.15.3) moved at every read of the positions (FencePickMemo): from g_groupReads, never reused
    std::vector<float> all; // every instance's origin (x, y, z), in buffer order (DrawFenceRuns)
};
std::unordered_map<uint64_t, GroupCentre> g_groupCentres;
uint32_t g_groupReads = 0;
bool ReadInstancePositions(const BYTE* p, UINT count, UINT stride, GroupCentre& g, float* all) {
    __try {
        double sx = 0, sy = 0, sz = 0;
        float minY = 1e30f;
        for (UINT i = 0; i < count; i++) {
            const float* v = reinterpret_cast<const float*>(p + static_cast<size_t>(i) * stride);
            if (!ApexMath::IsFinite(v[0]) || !ApexMath::IsFinite(v[1]) || !ApexMath::IsFinite(v[2])) return false;
            sx += v[0];
            sy += v[1];
            sz += v[2];
            minY = std::min(minY, v[1]);
            all[3 * i] = v[0], all[3 * i + 1] = v[1], all[3 * i + 2] = v[2];
        }
        g.x = static_cast<float>(sx / count);
        g.y = static_cast<float>(sy / count);
        g.minY = minY;
        g.z = static_cast<float>(sz / count);
        auto farthest = [&](float fx, float fz, float* out) {
            float best = -1.0f;
            for (UINT i = 0; i < count; i++) {
                const float* v = reinterpret_cast<const float*>(p + static_cast<size_t>(i) * stride);
                const float d = (v[0] - fx) * (v[0] - fx) + (v[2] - fz) * (v[2] - fz);
                if (d > best) {
                    best = d;
                    out[0] = v[0], out[1] = v[1], out[2] = v[2];
                }
            }
        };
        farthest(g.x, g.z, g.a);
        farthest(g.a[0], g.a[2], g.b);
        g.ext = 0.5f * ApexMath::Sqrt((g.a[0] - g.b[0]) * (g.a[0] - g.b[0]) + (g.a[2] - g.b[2]) * (g.a[2] - g.b[2]));
        const UINT step = (count + kGroupPieces - 1) / kGroupPieces;
        g.pieces = 0;
        for (UINT i = 0; i < count && g.pieces < kGroupPieces; i += step) {
            const float* v = reinterpret_cast<const float*>(p + static_cast<size_t>(i) * stride);
            g.piece[g.pieces][0] = v[0], g.piece[g.pieces][1] = v[1], g.piece[g.pieces][2] = v[2];
            g.pieces++;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::unordered_map<uint64_t, uint8_t> g_centreBusy; // draw_reads_nowait: busy answers per buffer place since its last read
std::unordered_map<uint64_t, GroupCentre*> g_groupAtPlace; // the group last read at a buffer place (used while it is busy)
std::unordered_map<uint64_t, DWORD> g_groupPlaceRead;      // its last read (GetTickCount): a far group keeps it kFenceFarRefreshMs
uint32_t g_groupFarKept = 0;                               // (development builds) draws that kept a far group without the lock
uint64_t GroupPlace(IDirect3DVertexBuffer9* vb, UINT off, UINT count, UINT stride) {
    return (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)) << 32) ^ (static_cast<uint64_t>(off) << 12) ^ (static_cast<uint64_t>(count) << 1) ^ stride;
}
bool GroupCentreFar(const GroupCentre& g) {
    if (!g.ok || !FenceEyeNow()) return false;
    const float dx = g.x - g_fenceEye[0], dy = g.y - g_fenceEye[1], dz = g.z - g_fenceEye[2], r = kFenceFarM + g.ext;
    return dx * dx + dy * dy + dz * dz > r * r;
}
bool FencePlaceFar(IDirect3DVertexBuffer9* vb, UINT off, UINT count, UINT stride) {
    const auto it = g_groupAtPlace.find(GroupPlace(vb, off, count, stride));
    return it != g_groupAtPlace.end() && GroupCentreFar(*it->second);
}
// The instance origins' hash (exact bits, with the count and stride): the key of the group they make
bool HashInstancePositions(const BYTE* p, UINT count, UINT stride, uint64_t& key) {
    __try {
        uint64_t h = 1469598103934665603ull ^ (static_cast<uint64_t>(count) << 20) ^ stride;
        for (UINT i = 0; i < count; i++) {
            const uint32_t* v = reinterpret_cast<const uint32_t*>(p + static_cast<size_t>(i) * stride);
            for (int k = 0; k < 3; k++) h = (h ^ v[k]) * 1099511628211ull;
        }
        key = h;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The game refills its instance buffers (dynamic, write-only): one place in a buffer holds other pieces from one draw to the
// next, so a group kept by its place lit the pieces drawn there with another group's lamps until the next read (stairs
// flickered as the camera moved). The origins are read at every draw and the group is found by them: the same pieces keep
// the same group, its pick and its runs wherever the game puts them.
const GroupCentre* InstancedGroupCentre(IDirect3DDevice9* dev) {
    UINT freq = 0;
    if (FAILED(dev->GetStreamSourceFreq(0, &freq)) || !(freq & D3DSTREAMSOURCE_INDEXEDDATA)) return nullptr;
    const UINT count = freq & 0x3FFFFFFFu;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(1, &vb, &off, &stride)) || !vb) return nullptr;
    const GroupCentre* result = nullptr;
    if (count > 0 && count <= 4096 && stride >= 12 && stride <= 256) {
        if (g_groupCentres.size() > 4096) g_groupCentres.clear(), g_centreBusy.clear(), g_groupAtPlace.clear(), g_groupPlaceRead.clear(); // groups come and go with lots
        const uint64_t place = GroupPlace(vb, off, count, stride);
        const auto last = g_groupAtPlace.find(place);
        // a group far from the camera keeps the positions read last at its place for kFenceFarRefreshMs: zoomed out, the lock
        // waited for the GPU at most of 134 fence draws a frame (NoteFenceGroup's lock had paid that wait before)
        const DWORD tick = GetTickCount();
        // (only when the read would lock: from the copy the place's pieces of this draw are read without a wait, and a kept
        // group lit other pieces put there as the camera moved with its lamps for up to 2 s)
        if (last != g_groupAtPlace.end() && last->second->ok && GroupCentreFar(*last->second) && !InstanceCopy::Has(vb, off, count * stride)) {
            const auto r = g_groupPlaceRead.find(place);
            if (r != g_groupPlaceRead.end() && tick - r->second < kFenceFarRefreshMs) {
                if (!kPublicBuild) g_groupFarKept++;
                vb->Release();
                return last->second;
            }
        }
        // draw_reads_nowait: a place read before does not wait for the GPU; while the buffer is busy the group last read there
        // stays in use and the next draw tries again (three busy answers: it waits, as before)
        uint8_t* busy = nullptr;
        if (DevSwitches::DrawReadsNoWait() && last != g_groupAtPlace.end()) busy = &g_centreBusy[place];
        const bool nowait = busy && *busy < 3;
        void* p = nullptr;
        bool pLocked = false;
        const HRESULT hr = InstanceCopy::Read(vb, off, count * stride, &p, D3DLOCK_READONLY | (nowait ? D3DLOCK_DONOTWAIT : 0), &pLocked);
        uint64_t key = 0;
        if (nowait && hr == D3DERR_WASSTILLDRAWING) {
            ++*busy;
            p = nullptr;
            if (last->second->ok) result = last->second;
        } else if (SUCCEEDED(hr) && p && HashInstancePositions(static_cast<const BYTE*>(p), count, stride, key)) {
            if (busy) *busy = 0;
            GroupCentre& g = g_groupCentres[key];
            if (!g.at) {
                g.at = 1;
                if (++g_groupReads == 0) g_groupReads = 1;
                g.read = g_groupReads;
                g.all.resize(static_cast<size_t>(count) * 3);
                g.ok = ReadInstancePositions(static_cast<const BYTE*>(p), count, stride, g, g.all.data());
                if (!g.ok) g.all.clear();
            }
            g_groupAtPlace[place] = &g;
            g_groupPlaceRead[place] = tick;
            if (g.ok) result = &g;
        }
        if (p && pLocked) vb->Unlock();
    }
    vb->Release();
    return result;
}

// Light probe detail (Ctrl+Shift+F7) of the draw the mod is making (objects, windows, fences; DescribeDraw), render thread,
// only while a capture is recording; and the per-pixel lamps' law line (ReachLawText, below)
std::string g_objDrawInfo;
std::string ReachLawText(bool reach, bool refused, bool placed, float scale, const float (*r0Rows)[4], int nLamps);

// A group's lamp list is one for all its pieces, and the game groups pieces as it draws them: the same stair took one group's
// lamps and ground light on some steps and another group's on the next (two F7 captures: two groups at one corner with
// atlas weights 0.67 and 0.78), and the groups changed as the camera moved. Each piece is lit from its own place
// instead: from 0.5 m over its origin, each listed lamp takes the share of it the piece sees (the wall and slab test of the
// pick), and the ground light on faces turned up takes the piece's own height gate and its own share of the atlas lamps.
// Consecutive pieces with the same values are drawn together (shares in 1/32, ground weights in 1/64). A curb behind a house
// wall loses the lamp on the other side piece by piece, as before (F7 #336). The values are kept per group, lamp list and
// wall state.
// shortcut: a piece is tested at its origin only (a long piece half behind a wall takes its origin's answer), until pieces
// carry their own extent
std::atomic<uint32_t> g_fenceRunGroups{0}, g_fenceRunDraws{0};
struct FenceRunMasks {
    uint32_t read = 0, gen = 0;
    uint64_t state = 0, lamps = 0, places = 0; // places: the pieces' positions (a re-read that found them the same keeps the values)
    std::vector<uint8_t> mask;                 // per piece: the placed lamps' shares (0..32), then the ground weight (0..64)
};
std::unordered_map<const GroupCentre*, FenceRunMasks> g_fenceRunMasks;
constexpr unsigned kFenceRunsMax = 128; // more runs than this: the one draw with the group's values, as before
constexpr float kRunShareSteps = 32.0f, kRunWeightSteps = 64.0f;
// A piece within kFloorGateFull of its lot's ground, drawn with the lot's ground lamp shade (groundY finite): the shade
// tests the walls per pixel, so a lamp the piece sees comes in whole (its one partial share per piece cut the steps of a
// stair against a foundation into 1 m blocks of different brightness, where the shade beside them is smooth). A lamp a wall
// hides from the piece stays off: the shade misses fence tops over 1.25 m, a face reading it inside a house close by, a lot
// whose shade is not built yet and the lamps shining out of a house, and a short fence beside a house took the lamp behind
// it. A lamp shining out of a house keeps its share.
bool ShadedOnGround(float y, float groundY) { return std::isfinite(groundY) && GroundShadow::GroundPoolHeightGate(y, groundY) >= 1.0f; }
// The values of piece `at` (0.5 m over its origin, y its origin's height): bytes [0, lit) the placed lamps' shares, byte lit
// the ground weight. n candidates in g_lampData / g_lampCone (SelectLamps, as the pick).
void FencePieceValues(const float* at, float y, int n, int lit, const float (*lamps)[4], const LampCone* cones, float lampTop, float poolGate, float groundY,
                      uint8_t* out) {
    if (ShadedOnGround(y, groundY)) {
        for (int k = 0; k < lit; k++) {
            const float seen = FencePieceVisibility(cones[k], lamps[1 + 2 * k], at);
            out[k] = static_cast<uint8_t>(seen < 0.01f ? 0.0f : cones[k].light ? std::round(std::min(seen, 1.0f) * kRunShareSteps) : kRunShareSteps);
        }
        out[lit] = static_cast<uint8_t>(std::round(std::clamp(GroundLightGate::HeightGate(y, lampTop) * poolGate, 0.0f, 1.0f) * kRunWeightSteps));
        return;
    }
    float seen[ShaderPatches::kObjectPixelLamps] = {};
    for (int k = 0; k < lit; k++) {
        seen[k] = FencePieceVisibility(cones[k], lamps[1 + 2 * k], at);
        out[k] = static_cast<uint8_t>(seen[k] < 0.01f ? 0.0f : std::round(std::min(seen[k], 1.0f) * kRunShareSteps));
    }
    GroundLightGate::Share share; // as PickFenceLampsImpl, at this piece
    for (int j = 0; j < n; j++) {
        const float* pr = g_lampData[j];
        const float* col = g_lampData[16 + j];
        const float r = pr[3] > 0.1f ? pr[3] : 0.1f, dx = pr[0] - at[0], dy = pr[1] - at[1], dz = pr[2] - at[2];
        const float w = (col[0] * 0.2126f + col[1] * 0.7152f + col[2] * 0.0722f) * LampConeAt(g_lampCone[j], pr, at) / (1.0f + (dx * dx + dy * dy + dz * dz) / (r * r));
        float v = -1.0f;
        for (int k = 0; k < lit && v < 0.0f; k++) // a placed lamp: its test above
            if (lamps[1 + 2 * k][0] == pr[0] && lamps[1 + 2 * k][1] == pr[1] && lamps[1 + 2 * k][2] == pr[2]) v = seen[k];
        if (v < 0.0f) v = FencePieceVisibility(g_lampCone[j], pr, at);
        share.Add(w, v < 0.01f ? 0.0f : v, !g_lampCone[j].light);
    }
    const float weight = GroundLightGate::HeightGate(y, lampTop) * share.Value() * poolGate;
    out[lit] = static_cast<uint8_t>(std::round(std::clamp(weight, 0.0f, 1.0f) * kRunWeightSteps));
}
// vis: the share the group's pick gave each placed lamp (its colour is scaled by it); weight: the group's ground weight row
template <typename DrawFn>
bool DrawFenceRuns(IDirect3DDevice9* dev, const GroupCentre& g, int used, const float (*lamps)[4], UINT lampConst, unsigned rows, const LampCone* cones, const float* vis,
                   float lampTop, float poolGate, float groundY, UINT weightConst, const float* weight, DrawFn draw) {
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    const size_t count = g.all.size() / 3;
    if (used <= 0 || count < 2) return false;
    const int lit = std::min(used, static_cast<int>(N));
    const size_t W = static_cast<size_t>(lit) + 1;
    uint64_t lampKey = 1469598103934665603ull; // the placed lamps' positions and colours, and the ground gate's inputs
    for (int k = 0; k < lit; k++)
        for (int r = 0; r < 2; r++)
            for (int c = 0; c < 4; c++) lampKey = (lampKey ^ FloatBits(lamps[1 + 2 * k + r][c])) * 1099511628211ull;
    lampKey = (lampKey ^ FloatBits(lampTop)) * 1099511628211ull;
    lampKey = (lampKey ^ FloatBits(poolGate)) * 1099511628211ull;
    lampKey = (lampKey ^ FloatBits(groundY)) * 1099511628211ull;
    if (g_fenceRunMasks.size() > 4096) g_fenceRunMasks.clear(); // (groups come and go with lots, as g_groupCentres)
    FenceRunMasks& m = g_fenceRunMasks[&g];
    const uint64_t state = LevelLightShare::LampVisibilityState();
    if (m.read != g.read) { // another group at this address: the values stay if its pieces are the same
        uint64_t places = 1469598103934665603ull;
        for (float f : g.all) places = (places ^ FloatBits(f)) * 1099511628211ull;
        if (places != m.places) m.places = places, m.mask.clear();
        m.read = g.read;
    }
    if (m.gen != g_lampMemoGen || m.state != state || m.lamps != lampKey || m.mask.size() != count * W) {
        m.gen = g_lampMemoGen, m.state = state, m.lamps = lampKey;
        m.mask.assign(count * W, 0);
        const int n = SelectLamps(g.x, g.z, 40.0f + std::min(g.ext, 60.0f), true); // the pick's candidates
        for (size_t i = 0; i < count; i++) {
            const float at[3] = {g.all[3 * i], g.all[3 * i + 1] + 0.5f, g.all[3 * i + 2]};
            FencePieceValues(at, g.all[3 * i + 1], n, lit, lamps, cones, lampTop, poolGate, groundY, &m.mask[i * W]);
        }
    }
    const auto same = [&](size_t a, size_t b) { return std::memcmp(&m.mask[a * W], &m.mask[b * W], W) == 0; };
    unsigned runs = 1;
    for (size_t i = 1; i < count; i++)
        if (!same(i, i - 1)) runs++;
    if (runs > kFenceRunsMax) return false;
    UINT freq = 0, off = 0, stride = 0;
    IDirect3DVertexBuffer9* vb = nullptr;
    if (FAILED(dev->GetStreamSourceFreq(0, &freq)) || (freq & 0x3FFFFFFFu) != count || FAILED(dev->GetStreamSource(1, &vb, &off, &stride)) || !vb) {
        if (vb) vb->Release();
        return false;
    }
    float run[1 + 4 * N + 2][4];
    const unsigned n = std::min<unsigned>(rows, static_cast<unsigned>(std::size(run)));
    float wrow[4] = {weight[0], weight[1], weight[2], weight[3]};
    for (size_t i0 = 0; i0 < count;) {
        size_t i1 = i0 + 1;
        while (i1 < count && same(i1, i0)) i1++;
        const uint8_t* key = &m.mask[i0 * W];
        std::memcpy(run, lamps, n * sizeof run[0]);
        for (int k = 0; k < lit; k++) { // the lamp's colour at this piece's share instead of the group's
            const float scale = vis[k] > 0.0f ? key[k] / kRunShareSteps / vis[k] : 0.0f;
            for (int c = 0; c < 3; c++) run[2 + 2 * k][c] *= scale;
        }
        wrow[0] = key[lit] / kRunWeightSteps;
        SetPsConst(dev, lampConst, &run[0][0], n);
        SetPsConst(dev, weightConst, wrow, 1);
        dev->SetStreamSource(1, vb, off + static_cast<UINT>(i0) * stride, stride);
        dev->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | static_cast<UINT>(i1 - i0));
        draw();
        g_fenceRunDraws.fetch_add(1, std::memory_order_relaxed);
        i0 = i1;
    }
    dev->SetStreamSource(1, vb, off, stride);
    dev->SetStreamSourceFreq(0, freq);
    SetPsConst(dev, lampConst, &lamps[0][0], n);
    SetPsConst(dev, weightConst, weight, 1);
    vb->Release();
    g_fenceRunGroups.fetch_add(1, std::memory_order_relaxed);
    if (LightProbe::Capturing())
        g_objDrawInfo += std::format("\n      lit per piece: {} runs of the group's {} pieces, each with its own lamp shares and ground weight", runs, count);
    return true;
}

// The lamps of an instanced group (fences, stairs, railings) around its centre, into rows 1 .. 4N of lamps (pos, 1/R^2;
// colour, spill; the two cones) and, with the reach law, rows 1 + 4N .. 2 + 4N (r0^2); lampTop: the highest atlas lamp head
// around; share: the share of the atlas lamps' light the group sees. Returns the lamps placed.
int PickFenceLampsImpl(const GroupCentre& g, bool reachLaw, float (*lamps)[4], float& lampTop, float& share, LampCone* cones, float* vis) {
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    constexpr unsigned kLampRows = 1 + 4 * N;
    int used = 0;
    lampTop = -1e9f;
    const int n = SelectLamps(g.x, g.z, 40.0f + std::min(g.ext, 60.0f), true); // (with the lamps shining out of a house)
    // the highest head of the atlas lamps around: faces turned up above it see none of the atlas (below). A lamp shining
    // out of a house is not in the atlas and does not count (14/10: an upper story's indoor lamp raised the gate of the
    // parapets beside it, whose tops then took a ground post's whole pool)
    for (int k = 0; k < n; k++)
        GroundLightGate::NoteHead(lampTop, g_lampData[k][1], g_lampData[k][0] - g.x, g_lampData[k][2] - g.z, 15.0f + std::min(g.ext, 60.0f), !g_lampCone[k].light);
    GroundLightGate::Share groundShare; // the share of the atlas lamps' light the group sees (below)
    // Buildings block light on objects applies to fences too (a brick fence behind a tower took the wall
    // lamp on the other side). One lamp list serves the whole group, so a lamp leaves it only when a wall stands
    // between it and the group's centre and both its ends (0.5 m above the pieces): a fence wholly behind a wall
    // loses it, one that only runs past a wall keeps it. The placed floors of upper stories count too (12/10, the
    // rule objects follow, PickObjectLamps): the lamp keeps the largest share (LampVisibility) of the three points, so
    // a railing on a balcony loses a lamp under the slab and keeps one in front of it. (12/10, F7 18-17-00 #393: the
    // group's centre is not always a piece: an L-shaped band's stood in open air 3.6 m from its nearest piece, where a
    // lamp could be seen that no piece sees. The first point is the piece nearest the lamp instead; the centre only
    // when no piece was read.)
    const float mid[3] = {g.x, g.y + 0.5f, g.z}, endA[3] = {g.a[0], g.a[1] + 0.5f, g.a[2]}, endB[3] = {g.b[0], g.b[1] + 0.5f, g.b[2]};
    for (int k = 0; k < n; k++) { // (every lamp: the ground share counts those past the N slots too)
        const float* pr = g_lampData[k];
        const float* col = g_lampData[16 + k];
        float piece[3] = {mid[0], mid[1], mid[2]}, best = 3.0e38f;
        for (unsigned i = 0; i < g.pieces && i < kGroupPieces; i++) {
            const float* q = g.piece[i];
            const float dx = q[0] - pr[0], dy = q[1] + 0.5f - pr[1], dz = q[2] - pr[2], d = dx * dx + dy * dy + dz * dz;
            if (d < best) {
                best = d;
                piece[0] = q[0], piece[1] = q[1] + 0.5f, piece[2] = q[2];
            }
        }
        float v = FencePieceVisibility(g_lampCone[k], pr, piece);
        if (v < 1.0f) v = std::max(v, FencePieceVisibility(g_lampCone[k], pr, endA));
        if (v < 1.0f) v = std::max(v, FencePieceVisibility(g_lampCone[k], pr, endB));
        { // its weight at the nearest piece, as PickObjectLamps weighs an object's ground share
            const float r = pr[3] > 0.1f ? pr[3] : 0.1f, dx = pr[0] - piece[0], dy = pr[1] - piece[1], dz = pr[2] - piece[2];
            const float w = (col[0] * 0.2126f + col[1] * 0.7152f + col[2] * 0.0722f) * LampConeAt(g_lampCone[k], pr, piece) / (1.0f + (dx * dx + dy * dy + dz * dz) / (r * r));
            groundShare.Add(w, v < 0.01f ? 0.0f : v, !g_lampCone[k].light);
        }
        if (used >= static_cast<int>(N)) continue;
        if (v < 0.01f) { // under 1% left: the slot goes to the next lamp
            g_fenceLampsLeftOut++;
            continue;
        }
        if (v < 1.0f) g_fenceLampsDimmed++;
        const float r = pr[3] > 0.1f ? pr[3] : 0.1f;
        lamps[1 + 2 * used][0] = pr[0];
        lamps[1 + 2 * used][1] = pr[1];
        lamps[1 + 2 * used][2] = pr[2];
        lamps[1 + 2 * used][3] = 1.0f / (r * r);
        // its cones (07/10): the fence face 47 deg or more off a sconce's axis takes only its spill, as in the game
        const LampCone& cone = g_lampCone[k];
        float colourScale = v;
        if (reachLaw) { // the outdoor walls' law (lamp_reach.h): R, r0^2 and the game's weight of this lamp
            float r0, R;
            LampReach::Radii(cone.w, r0, R);
            lamps[1 + 2 * used][3] = 1.0f / (R * R);
            lamps[kLampRows + (used >> 2)][used & 3] = r0 * r0;
            colourScale *= LampReach::Gain(cone.w, cone.entries);
        }
        lamps[2 + 2 * used][0] = col[0] * colourScale;
        lamps[2 + 2 * used][1] = col[1] * colourScale;
        lamps[2 + 2 * used][2] = col[2] * colourScale;
        lamps[2 + 2 * used][3] = cone.spill;
        std::memcpy(lamps[1 + 2 * N + 2 * used], cone.c1, 16);
        std::memcpy(lamps[2 + 2 * N + 2 * used], cone.c2, 16);
        if (cones) cones[used] = cone;
        if (vis) vis[used] = v;
        if (!g_fenceConeLogged && HasCone(cone)) {
            g_fenceConeLogged = true;
            LOG_INFO(std::format("[LotLightBridge] Fence/stairs: per-pixel lamps follow their cones (first: the lamp at ({:.1f} {:.1f} {:.1f}), spill {:.3f})", pr[0], pr[1], pr[2], cone.spill));
        }
        used++;
    }
    share = groundShare.Value();
    return used;
}

// (2.15.3) A group's pick kept, as PickMemo keeps an object's (its comment has the rules): keyed by the group (its entry and
// the generation of its positions, moved at every read of them) and the law, valid while the lamp list (g_lampMemoGen) and
// everything the wall and slab test reads (LampVisibilityState, before and after the pick) are the same. A hit writes exactly what the pick would: the same rows, lampTop and share, the
// counters and the candidate count. 1024 entries, direct-mapped; the same switches and checks as PickMemo.
constexpr unsigned kFenceRows = 4 * ShaderPatches::kObjectPixelLamps + 2; // rows 1 .. 2 + 4N of the caller's array
struct FencePickMemo {
    const GroupCentre* g = nullptr;
    uint32_t read = 0, gen = 0; // gen 0 = empty
    uint64_t state = 0;
    bool reachLaw = false;
    int used = 0, candidates = 0;
    uint32_t leftOut = 0, dimmed = 0;
    float lampTop = 0.0f, share = 0.0f;
    float rows[kFenceRows][4] = {};
    LampCone cones[ShaderPatches::kObjectPixelLamps] = {};
    float vis[ShaderPatches::kObjectPixelLamps] = {};
};
FencePickMemo g_fencePick[1024];
uint32_t g_fencePickHits = 0, g_fencePickMisses = 0, g_fencePickChecks = 0;
uint32_t g_fenceMissWhy[5] = {}; // (development builds) PickFenceLampsMemo's misses by reason, and picks not kept
bool g_fencePickOff = false;
int PickFenceLampsMemo(const GroupCentre& g, bool reachLaw, float (*lamps)[4], float& lampTop, float& share, LampCone* cones, float* vis);
// (development builds) the draw cost log's timed draws (DrawCostSampled): the fence picks' own time, and the arch rows' below
bool g_drawCostTimed = false; // the current draw is timed: UpdateHooks' draw calls add their driver time
int64_t g_fencePickTicks = 0;
uint32_t g_fencePickCalls = 0;
// (development builds) the fence draw's other parts on the timed draws: the group noted for the ground shade (NoteFenceGroup),
// its positions read (InstancedGroupCentre), the per-piece runs (DrawFenceRuns, with their draws)
int64_t g_fenceStepTicks[3] = {};
uint32_t g_fenceStepCalls[3] = {};
struct FenceStepTimer {
    int step;
    LARGE_INTEGER a{};
    explicit FenceStepTimer(int s) : step(kPublicBuild || !g_drawCostTimed ? -1 : s) {
        if (step >= 0) QueryPerformanceCounter(&a);
    }
    ~FenceStepTimer() {
        if (step < 0) return;
        LARGE_INTEGER b;
        QueryPerformanceCounter(&b);
        g_fenceStepTicks[step] += b.QuadPart - a.QuadPart, g_fenceStepCalls[step]++;
    }
};
// (development builds) the foliage draw's parts on the timed draws: its mesh box, its constants read, its instances, the
// per-vertex constants saved and set, the draw with the game's constants put back
int64_t g_folStepTicks[8] = {};
uint32_t g_folStepCalls[8] = {};
struct FolStepTimer {
    int step;
    LARGE_INTEGER a{};
    explicit FolStepTimer(int s) : step(kPublicBuild || !g_drawCostTimed ? -1 : s) {
        if (step >= 0) QueryPerformanceCounter(&a);
    }
    ~FolStepTimer() {
        if (step < 0) return;
        LARGE_INTEGER b;
        QueryPerformanceCounter(&b);
        g_folStepTicks[step] += b.QuadPart - a.QuadPart, g_folStepCalls[step]++;
    }
};
// (development builds) the parts of the outdoor object and room map fixes on the timed draws (DrawCostSampled), one lap per
// part in order; the draw's own driver time is left out of the part that makes it (per-draw-light-cache.md)
enum FixStep { kObjSetup, kObjPick, kObjSets, kObjDraw, kObjRestore, kRoomCopies, kRoomConsts, kRoomArch, kRoomDraw, kFixSteps };
constexpr const char* kFixStepNames[kFixSteps] = {
    "outdoor objects' atlas, patched copies and vertex copy", "outdoor objects' world matrix, lamp pick and gates",
    "outdoor objects' constants and atlas set", "outdoor objects' shaders set and put back", "outdoor objects' constants and atlas put back",
    "room maps' patched copies and caps", "room maps' map constants", "room maps' arch rows", "room maps' sets and restore",
};
int64_t g_fixStepTicks[kFixSteps] = {};
uint32_t g_fixStepCalls[kFixSteps] = {};
extern int64_t g_drawCostDriver; // (below: the driver time of the timed draw's own draws)
struct FixLaps {
    bool on = !kPublicBuild && g_drawCostTimed;
    LARGE_INTEGER a{};
    FixLaps() {
        if (on) QueryPerformanceCounter(&a);
    }
    void Lap(FixStep step, int64_t leaveOut = 0) {
        if (!on) return;
        LARGE_INTEGER b;
        QueryPerformanceCounter(&b);
        g_fixStepTicks[step] += b.QuadPart - a.QuadPart - leaveOut, g_fixStepCalls[step]++;
        a = b;
    }
};
int PickFenceLamps(const GroupCentre& g, bool reachLaw, float (*lamps)[4], float& lampTop, float& share, LampCone* cones, float* vis) {
    if (kPublicBuild || !g_drawCostTimed) return PickFenceLampsMemo(g, reachLaw, lamps, lampTop, share, cones, vis);
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    const int used = PickFenceLampsMemo(g, reachLaw, lamps, lampTop, share, cones, vis);
    QueryPerformanceCounter(&b);
    g_fencePickTicks += b.QuadPart - a.QuadPart, g_fencePickCalls++;
    return used;
}
uint32_t g_fencePickBypass[4] = {}; // memo not used: switch off, turned off, F8 records asked for, a capture
int PickFenceLampsMemo(const GroupCentre& g, bool reachLaw, float (*lamps)[4], float& lampTop, float& share, LampCone* cones, float* vis) {
    const int bypass = !DevSwitches::LampVisibilityMemo() ? 0 : g_fencePickOff ? 1 : LevelLightShare::VisibilityDiagArmed() ? 2 : LightProbe::Capturing() ? 3 : -1;
    if (bypass >= 0) {
        g_fencePickBypass[bypass]++;
        return PickFenceLampsImpl(g, reachLaw, lamps, lampTop, share, cones, vis);
    }
    // (the law in the slot too: a group drawn with both laws kept evicting itself)
    FencePickMemo& e = g_fencePick[(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g)) * 2654435761u ^ g.read * 0x85EBCA77u ^ (reachLaw ? 0x9E3779B9u : 0u)) >> 22];
    const uint64_t state = LevelLightShare::LampVisibilityState();
    if (e.gen == g_lampMemoGen && e.g == &g && e.read == g.read && e.reachLaw == reachLaw && e.state == state) {
        g_fencePickHits++;
        // (development builds) one hit in 64 is picked again from scratch on a copy and compared bit for bit
        if (!kPublicBuild && (++g_fencePickChecks & 63u) == 0) {
            float chk[kFenceRows + 1][4];
            std::memcpy(chk, lamps, sizeof chk);
            float chkTop = -1e9f, chkShare = 0.0f;
            const uint32_t leftOut0 = g_fenceLampsLeftOut, dimmed0 = g_fenceLampsDimmed;
            const int chkUsed = PickFenceLampsImpl(g, reachLaw, chk, chkTop, chkShare, nullptr, nullptr);
            g_fenceLampsLeftOut = leftOut0, g_fenceLampsDimmed = dimmed0;
            if (chkUsed != e.used || FloatBits(chkTop) != FloatBits(e.lampTop) || FloatBits(chkShare) != FloatBits(e.share) ||
                std::memcmp(chk[1], e.rows, sizeof e.rows) != 0) {
                g_fencePickOff = true;
                LOG_WARNING(std::format("[LotLightBridge] Fence lamp pick memo: a kept pick differed from a new one at ({:.2f} {:.2f} {:.2f}) ({} lamps kept, {} picked): "
                                        "not used again in this session", g.x, g.y, g.z, e.used, chkUsed));
            }
        }
        std::memcpy(lamps[1], e.rows, sizeof e.rows);
        if (cones) std::memcpy(cones, e.cones, sizeof e.cones);
        if (vis) std::memcpy(vis, e.vis, sizeof e.vis);
        lampTop = e.lampTop, share = e.share;
        g_fenceLampsLeftOut += e.leftOut, g_fenceLampsDimmed += e.dimmed;
        g_lastLampCandidates = e.candidates;
        return e.used;
    }
    g_fencePickMisses++;
    // (development builds) why: the slot held another group or nothing, the group's positions were read again, the lamp list
    // changed, the walls or slabs changed; and kept or not
    if (!kPublicBuild) {
        const int why = e.gen == 0 || e.g != &g || e.reachLaw != reachLaw ? 0 : e.read != g.read ? 1 : e.gen != g_lampMemoGen ? 2 : 3;
        g_fenceMissWhy[why]++;
    }
    const uint32_t gen = g_lampMemoGen, leftOut0 = g_fenceLampsLeftOut, dimmed0 = g_fenceLampsDimmed;
    LampCone picked[ShaderPatches::kObjectPixelLamps] = {};
    float pickedVis[ShaderPatches::kObjectPixelLamps] = {};
    const int used = PickFenceLampsImpl(g, reachLaw, lamps, lampTop, share, picked, pickedVis);
    if (cones) std::memcpy(cones, picked, sizeof picked);
    if (vis) std::memcpy(vis, pickedVis, sizeof pickedVis);
    if (!kPublicBuild && !(gen == g_lampMemoGen && LevelLightShare::LampVisibilityState() == state)) g_fenceMissWhy[4]++;
    if (gen == g_lampMemoGen && LevelLightShare::LampVisibilityState() == state) {
        e.g = &g, e.read = g.read, e.gen = gen, e.state = state, e.reachLaw = reachLaw;
        e.used = used, e.candidates = g_lastLampCandidates;
        e.leftOut = g_fenceLampsLeftOut - leftOut0, e.dimmed = g_fenceLampsDimmed - dimmed0;
        e.lampTop = lampTop, e.share = share;
        std::memcpy(e.rows, lamps[1], sizeof e.rows);
        std::memcpy(e.cones, picked, sizeof picked);
        std::memcpy(e.vis, pickedVis, sizeof pickedVis);
    }
    return used;
}

template <typename DrawFn> bool DrawInstanced(IDirect3DDevice9* dev, DrawFn draw) {
    { FenceStepTimer timer(0); NoteFenceGroup(dev); } // garden walls and fences shade the ground (ShadeWalls)
    if (!g_fenceFix.load(std::memory_order_relaxed)) return false;
    // (12/10, one daytime curve) No full-daylight gate any more: the pass runs at every level with its ground and lamp
    // strengths x LampDay(night) (3% by day), so a lamp left on by day fades on fences as on the walls behind them.
    const float night = g_night.load(std::memory_order_relaxed);
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas) return false;
    PatchedPs* chosen = &PatchedFor(dev, g_fencePs, "Fence/stairs", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchInstancedLamps(t, pp.inst); });
    if (!chosen->ps) return false;
    // the group's pieces (per-pixel lamps on, a shader with them): read before the law is chosen, so a draw that will place
    // no lamp (option off, or a group that cannot be read) keeps the first law's lighter copy (12/10 review)
    const GroupCentre* g = nullptr;
    if (chosen->inst.pixelLamps && g_objPixelLamps.load(std::memory_order_relaxed)) {
        FenceStepTimer timer(1);
        g = InstancedGroupCentre(dev);
    }
    // realistic reach (12/10): the copy with the outdoor walls' law, made only from a shader the first law takes; refused
    // (no room for its 2 rows), the first law stays (g_reachLawRefused)
    bool reachRefused = false;
    if (g && LevelLightShare::RealisticReachActive()) {
        PatchedPs& r = PatchedFor(
            dev, g_fencePsReach, "Fence/stairs (realistic reach)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchInstancedLamps(t, pp.inst, true); }, true);
        if (r.ps) chosen = &r;
        else reachRefused = true, g_reachLawRefused++;
    }
    PatchedPs& p = *chosen;
    const bool reachLaw = p.inst.reachConst != 0;
    const LotRect* groupLot = g ? FindLotAt(g->x, g->z) : nullptr;
    const float poolGate = groupLot ? GroundShadow::GroundPoolHeightGate(g->minY, groupLot->ty) : 1.0f;
    // the lot's ground under the group when its ground lamp shade is drawn with it (ShadedOnGround); NaN otherwise
    const float shadeGroundY = groupLot && g_shadeOn && p.inst.shadeSampler >= 0 && p.inst.shadeConst >= 0 ? groupLot->ty : std::numeric_limits<float>::quiet_NaN();
    const float structureGain = GroundShadow::StructureLampGain(poolGate, g_wallGain.load(std::memory_order_relaxed));
    const float gain = TerrainLightingPolicy::SurfaceLampGain(g_night.load(std::memory_order_relaxed), g_fenceStrength.load(std::memory_order_relaxed));
    const float s[4] = {gain, 0, 0, 0};
    // Per-pixel lamps (ShaderPatches::PatchInstancedLamps pixelLamps): the lamps chosen around the group's centre, as for
    // objects; the atlas then only on faces turned up. Without a readable centre: no lamps and the atlas on every face, as
    // before.
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    // rows: (0, strength, 0, 1e-4), N x (pos, 1/R^2) (colour, spill), then N x the two cones (PatchInstancedLamps coneConst =
    // lampConst + 2N: one upload covers both blocks), then with reach the 2 rows of r0^2 (reachConst = coneConst + 2N)
    constexpr unsigned kLampRows = 1 + 4 * N;
    const unsigned rows = kLampRows + (reachLaw ? 2u : 0u);
    float lamps[kLampRows + 2][4] = {}, weight[4] = {0.0f, 1.0f, 1.0f, 0.0f};
    static_assert(3 + kLampRows + 2 <= PsConstRun::kRows); // (the atlas, strength, ground weight and lamp rows: one run)
    int used = 0; // the lamps placed
    LampCone cones[N] = {}; // their cones (DrawFenceRuns tests each piece with them)
    float vis[N] = {}, lampTop = -1e9f; // the group's share of each placed lamp, the highest atlas lamp head (DrawFenceRuns)
    if (p.inst.pixelLamps) {
        lamps[0][3] = 1e-4f;
        for (unsigned k = 0; k < N; k++) lamps[1 + 2 * k][0] = lamps[1 + 2 * k][2] = 1e6f; // unused slot: far away, colour 0
        for (unsigned k = 0; k < N; k++) lamps[2 + 2 * k][3] = lamps[1 + 2 * N + 2 * k][3] = lamps[2 + 2 * N + 2 * k][3] = 1.0f; // no cone
        if (g) {
            float share = 0.0f;
            used = PickFenceLamps(*g, reachLaw, lamps, lampTop, share, cones, vis);
            lamps[0][1] = TerrainLightingPolicy::SurfaceLampGain(g_night.load(std::memory_order_relaxed), g_objPixelLampStrength.load(std::memory_order_relaxed)) *
                          std::max(g_fenceStrength.load(std::memory_order_relaxed), 0.0f);
            // Upper architectural runs use the same gain as adjacent loose pieces.
            // A run touching the ground keeps the fence response, including stairs.
            if (reachLaw)
                lamps[0][1] = TerrainLightingPolicy::ReachLampScale(NativeWallScale(), night, g_wallEnabled.load(std::memory_order_relaxed), structureGain,
                                                                    g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit *
                                                                        (std::max(g_fenceStrength.load(std::memory_order_relaxed), 0.0f) / kPixelLampTrimUnit));
            // A valid per-instance group supplies world position/normal. Replace
            // its native group-wide estimate, including when wall tests reject
            // all selected lamps. Without a group or when pixel lights are off,
            // cS.x stays zero and the native vertex contribution is retained.
            lamps[0][0] = 1.0f;
            // No atlas at all with the lamps (the top of a deck's stone half wall took the ground light pool of
            // the wall lamp under the deck; the atlas is the light lying on the ground, at no height). Street and lot
            // lamps are in the lamp list, so fences are lit like walls: by their lamps, with angle and distance.
            // the atlas weight is sat(N.y x w0 + w1) (PatchInstancedLamps): (1, 0) keeps the ground light on faces turned up and
            // none on the sides, which take the lamps (with (0, 0) a curb's top went nearly black at night wherever
            // no lamp reached it, about 6 times darker than the game's own fence lighting, in blotches)
            weight[0] = 1.0f;
            weight[1] = 0.0f;
            // (12/10, screenshot with a red garden post: the top of a story-4 balustrade, 8 m above the post, glowed with the
            // ground's lamp pool) The atlas is the light on the ground: a group standing above every lamp head around takes
            // none of it on its tops, fading over the first 1.5 m above the highest head (lamp heads, not lanterns: game
            // data). Ground fences and curbs, below the heads, keep it all. (14/10) The atlas has no walls or slabs either: the
            // tops take it x the share of the atlas lamps' light the group sees (the objects' ground share), so a parapet over
            // the slab of an arcade takes none of the pool of the lamp under that slab.
            weight[0] = GroundLightGate::HeightGate(g->y, lampTop) * share * poolGate;
            // every piece on the ground under the lot's shade: the lamps it sees whole and the ground light unshared
            // (ShadedOnGround; a lamp shining out of a house keeps its share)
            float maxY = g->minY;
            for (size_t i = 1; i < g->all.size(); i += 3) maxY = std::max(maxY, g->all[i]);
            if (ShadedOnGround(g->minY, shadeGroundY) && ShadedOnGround(maxY, shadeGroundY)) {
                for (int k = 0; k < used && k < static_cast<int>(N); k++) {
                    if (cones[k].light) continue;
                    if (vis[k] > 0.0f)
                        for (int c = 0; c < 3; c++) lamps[2 + 2 * k][c] /= vis[k];
                    vis[k] = 1.0f;
                }
                weight[0] = GroundLightGate::HeightGate(g->y, lampTop) * poolGate;
            }
        }
    }
    // Light probe (12/10 review: fence and balcony band draws showed only "mod draw (another fix)", so their law could not be
    // read from an F7): the lamps placed, the strengths and the lamp law
    if (LightProbe::Capturing())
        g_objDrawInfo = std::format("FENCE/STAIRS (instanced) lit by the mod | per-pixel lamps: {}{} | lamp strength {:.4f} | ground light strength {:.2f}, atlas weight sat(N.y x {:.2f} + {:.2f})",
                                    used, !p.inst.pixelLamps ? " (this shader has none: ground light only)" : g ? "" : " (group not read or option off: the game's vertex lights)",
                                    lamps[0][1], s[0], weight[0], weight[1]) +
                        (p.inst.pixelLamps ? ReachLawText(reachLaw, reachRefused, g != nullptr, lamps[0][1], lamps + kLampRows, used) : std::string());
    if (LightProbe::Capturing())
        g_objDrawInfo += std::format("\n      structure height: lowest origin {:.2f}, ground pool {:.2f}, architectural gain {:.4f}", g ? g->minY : 0.0f, poolGate, structureGain);
    constexpr unsigned kCapRows = 2 * N + 1;
    float caps[kCapRows][4]{}, oldCaps[kCapRows][4];
    unsigned capCount = 0;
    PatchedPs* active = &p;
    if (g && p.inst.pixelLamps) {
        for (int k = 0; k < used; ++k)
            if (LevelLightShare::LampFloorCap(lamps[1 + 2 * k], caps + 2 * k)) ++capCount;
        if (capCount) {
            PatchedPs& candidate = PatchedFor(dev, g_fenceCapPs[reachLaw ? 1 : 0], "Fence/stairs (emitter floor shadows)",
                [reachLaw](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchInstancedLamps(t, pp.inst, reachLaw, true, true); }, true);
            if (candidate.ps && candidate.inst.capConst && candidate.inst.lampParamConst == p.inst.lampParamConst && candidate.inst.shadeConst == p.inst.shadeConst &&
                SUCCEEDED(dev->GetPixelShaderConstantF(candidate.inst.capConst, &oldCaps[0][0], kCapRows))) {
                active = &candidate;
                caps[2 * N][0] = 0.5f, caps[2 * N][1] = Penumbra::Radius(), caps[2 * N][2] = 0.5f, caps[2 * N][3] = 1e-4f;
            }
        }
    }
    if (LightProbe::Capturing())
        g_objDrawInfo += std::format("\n      emitter floor shadows: {} verified caps, {}", capCount, active != &p ? "per pixel" : "existing shader retained");
    if (reachLaw) g_reachFenceDraws++;
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.inst.atlasSampler, atlas, D3DTEXF_NONE);
        PsConstRun consts(dev); // (PatchInstancedLamps: cA, cA + 1, then with the lamps the weight cA + 2 and the rows from cA + 3)
        consts.Add(p.inst.atlasConst, c, 1);
        consts.Add(p.inst.strengthConst, s, 1);
        if (p.inst.pixelLamps) {
            consts.Add(p.inst.lampParamConst, &lamps[0][0], rows);
            consts.Add(p.inst.groundWeightConst, weight, 1);
        }
        consts.Set();
        // The lot ground's lamp shade (13/10, F7 2026-10-13 09-31-30 #268: the curbs of a flowerbed behind a free-standing
        // wall stayed lit by the garden post on the other side). The group's one lamp list keeps a lamp that any of its points
        // sees, and the pixel has no wall test; the copy multiplies its lamp sum by the shade the lot pass gives the grass
        // (FloorShadeBind, as the story-0 floors), gated to about 1 m over the lot's ground per pixel, so balcony railings and
        // stair tops above it keep their own lamps; the ground light it takes on faces turned up (the atlas) takes that shade at
        // every height (ShaderPatches::PatchInstancedLamps). The lot: the one under the group's centre; none (or no group read):
        // white and gate 0, the draw as before.
        // (2.15.3) A face reads the shade of the ground it faces, kFenceShadeReach in front of it: the fence is a wall in the lot
        // mask, so its own footprint lies on its shadow's edge (F7: a dark band under 1 m on the face turned to the lamp)
        FloorShadeBind shade(dev, p.inst.shadeSampler, p.inst.shadeConst, groupLot, 1.0f, g_fenceShadeLot, g_fenceShadeNoLot,
                             GroundShadow::kFenceShadeReach);
        if (LightProbe::Capturing()) g_objDrawInfo += "\n      " + shade.Text();
        if (active != &p) SetPsConst(dev, active->inst.capConst, &caps[0][0], kCapRows);
        SetPs(dev, active->ps);
        // each piece lit from its own place, run by run (DrawFenceRuns); a single piece or too many runs: one draw
        bool ran = false;
        if (g && p.inst.pixelLamps) {
            FenceStepTimer timer(2);
            ran = DrawFenceRuns(dev, *g, used, lamps, p.inst.lampParamConst, rows, cones, vis, lampTop, poolGate, shadeGroundY, p.inst.groundWeightConst, weight, draw);
        }
        if (!ran) draw();
        SetPs(dev, original);
        if (active != &p) SetPsConst(dev, active->inst.capConst, &oldCaps[0][0], kCapRows);
        consts.Restore();
    }
    g_objDrawInfo.clear();
    g_inOwnCall = false;
    ApexUtil::CountOne(g_fenceDrawn);
    return true;
}

// ---- Snow lying on objects (fence tops, rails, props; ShaderPatches::IsSnowCoverVs). Its pixel shader lights the snow
// with the moon and the sky only, no lamp at all (LightProbe-neve-cerca, PS_2F27C510). The patched shader
// (ShaderPatches::PatchSnowCover) adds the ground light atlas at the pixel x the fence strength, like the ground does. ----
// ---- Snow with relief on stair tops (ShaderPatches::IsSnowReliefVs, LightProbe-neve-escada, PS_2E036820): same idea,
// patched by ShaderPatches::PatchSnowRelief; its world position arrives halved, so the atlas scale is doubled. ----
template <typename DrawFn, typename PatchFn>
bool DrawSnowOnObject(IDirect3DDevice9* dev, DrawFn draw, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>& cache, const char* what, PatchFn patch, float posScale,
                      std::atomic<int>& drawn) {
    if (!g_fenceFix.load(std::memory_order_relaxed)) return false;
    const float night = g_night.load(std::memory_order_relaxed);
    if (night <= 0.01f) return false; // by day, keep the game's normal snow/object lighting; only the night ground light is added
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas) return false;
    c[0] *= posScale;
    c[1] *= posScale;
    PatchedPs& p = PatchedFor(dev, cache, what, patch);
    if (!p.ps) return false;
    float oldA[4] = {}, oldB[4] = {};
    dev->GetPixelShaderConstantF(p.snow.atlasConst, oldA, 1);
    dev->GetPixelShaderConstantF(p.snow.strengthConst, oldB, 1);
    const float s[4] = {TerrainLightingPolicy::SurfaceLampGain(g_night.load(std::memory_order_relaxed),
                       g_fenceStrength.load(std::memory_order_relaxed)), 0, 0, 0};
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.snow.atlasSampler, atlas, D3DTEXF_NONE);
        SetPsConst(dev, p.snow.atlasConst, c, 1);
        SetPsConst(dev, p.snow.strengthConst, s, 1);
        SetPs(dev, p.ps);
        draw();
        SetPs(dev, original);
        SetPsConst(dev, p.snow.strengthConst, oldB, 1);
        SetPsConst(dev, p.snow.atlasConst, oldA, 1);
    }
    g_inOwnCall = false;
    drawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}
template <typename DrawFn> bool DrawSnowCover(IDirect3DDevice9* dev, DrawFn draw) {
    return DrawSnowOnObject(dev, draw, g_snowCoverPs, "Snow on objects", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchSnowCover(t, pp.snow); },
                            1.0f, g_snowCoverDrawn);
}
// ---- Outdoor objects lit by a rig (doors, windows, sofas, counters; LightProbe-porta/janela/sofa/balcao). The rig lights
// a whole object (or part) with the 3 strongest lamps at its centre, often from above at a grazing angle, while the walls
// around sum every lamp point by point: a front door looked dark next to its lit wall, and pieces of modular counters
// outside get different light. The patched shaders (ShaderPatches::PatchObjectLampVs / PatchObjectLampPs) use, per pixel,
// max(rig lamps + vertex lights, ground light atlas * (0.5 + 0.5 N.y) * strength). Only when the bound rig is outdoor
// (RigTracker: rig+0x1D4 == 2): indoor objects would pick up ground light from under the house. ----
// The patched copy of the current vertex shader (g_curVs / g_curVsInfo) when it is an object lit by a rig
IDirect3DVertexShader9* ObjectVsFor(IDirect3DDevice9* dev, IDirect3DVertexShader9* vs) {
    if (!g_curVsInfo || g_curVsInfo->cls != 10) return nullptr;
    FoliageVs& f = g_curVsInfo->patched;
    if (!f.tried) {
        f.tried = true;
        const std::vector<DWORD> code = PatchedVsCode(vs, g_curVsInfo->cls);
        if (code.empty() || FAILED(dev->CreateVertexShader(code.data(), &f.vs))) f.vs = nullptr;
        LOG_INFO(std::format("[LotLightBridge] Outdoor object: vertex shader {:08X} {}", reinterpret_cast<uintptr_t>(vs), f.vs ? "patched" : "failed"));
    }
    return f.vs;
}

// Light probe detail (Ctrl+Shift+F7) for an object the mod lights: its position, the lamps it got and the game's own
// rig values before they are zeroed, so two neighbouring pieces can be compared. Only while a capture is recording.
// (g_objDrawInfo itself is defined before DrawInstanced, which fills it for fences too.)
std::string DescribeObjectDraw(IDirect3DDevice9* dev, const ShaderPatches::ObjectLampPatch& obj, int rigMode, bool pixelLamps, int wk, int vl, const float (*lamps)[4],
                               int nLamps) {
    auto v4 = [](const float* v) { return std::format("({:.4g} {:.4g} {:.4g} {:.4g})", v[0], v[1], v[2], v[3]); };
    std::string s = std::format("OBJECT fixed by the mod | {} | rig mode {} ({}) | per-pixel light {} (strength {:.2f}) | ground light strength {:.2f}",
                                obj.rigLamps ? "rig lamps in the PS (form A/B)" : "no lamps in the PS (form C)", rigMode,
                                rigMode == 2 ? "outdoors" : rigMode == 1 ? "roofless area" : "?", pixelLamps ? "on" : "OFF", g_objPixelLampStrength.load(),
                                g_objPixelStrength.load());
    float w[3][4] = {};
    if (wk >= 0) dev->GetVertexShaderConstantF(static_cast<UINT>(wk), &w[0][0], 3);
    s += std::format("\n      object position (VS c{}..c{} .w) = ({:.2f} {:.2f} {:.2f})", wk, wk + 2, w[0][3], w[1][3], w[2][3]);
    s += std::format("\n      per-pixel lamps: {} used of {} in range", nLamps, g_lastLampCandidates);
    for (int k = 0; k < nLamps; k++) {
        const float *p = lamps[1 + 2 * k], *c = lamps[2 + 2 * k];
        const float r = p[3] > 0 ? 1.0f / ApexMath::Sqrt(p[3]) : 0.0f, dx = p[0] - w[0][3], dy = p[1] - w[1][3], dz = p[2] - w[2][3];
        s += std::format("\n        [{}] pos ({:.2f} {:.2f} {:.2f}) radius {:.2f} colour ({:.3f} {:.3f} {:.3f}) distance to the object centre {:.2f}", k, p[0], p[1], p[2], r, c[0], c[1],
                         c[2], ApexMath::Sqrt(dx * dx + dy * dy + dz * dz));
    }
    float pc[14][4] = {};
    dev->GetPixelShaderConstantF(0, &pc[0][0], 14);
    s += "\n      the game's rig in the PS, before zeroing (c1..c3 direction and c5..c7 colour of the 3 lamps; sun in c8/c9, c0/c4 or c12/c13 depending on the variant):";
    for (int i = 0; i < 14; i++) s += std::format(" [{}]{}", i, v4(pc[i]));
    if (vl >= 4) {
        float v[8][4] = {};
        dev->GetVertexShaderConstantF(static_cast<UINT>(vl - 4), &v[0][0], 8);
        s += std::format("\n      luzes de vertice do jogo, antes de zerar (direcoes c{}..c{}, cores c{}..c{}):", vl - 4, vl - 1, vl, vl + 3);
        for (int i = 0; i < 8; i++) s += std::format(" [{}]{}", vl - 4 + i, v4(v[i]));
    } else
        s += "\n      vertex lights: base not found in the shader (not zeroed)";
    return s;
}

// Light probe detail of the per-pixel lamps' law (12/10): the reach law's scale and each lamp's r0 (its R is the radius the
// lamp list shows, its colour includes the lamp's weight), or why the first law stayed (refused: the reach copy had no room
// for its rows; placed: the lamps were placed for this draw)
std::string ReachLawText(bool reach, bool refused, bool placed, float scale, const float (*r0Rows)[4], int nLamps) {
    if (!reach)
        return refused                                  ? "\n      lamp law: first law, sat(1 - d^2/R^2)^2 (realistic reach on, but the reach copy of this shader was refused: no room for its rows, or D3D; see the log)"
               : LevelLightShare::RealisticReachActive() ? "\n      lamp law: first law, sat(1 - d^2/R^2)^2 (realistic reach on, per-pixel lamps off or not placed for this draw)"
                                                         : "\n      lamp law: first law, sat(1 - d^2/R^2)^2 (realistic reach off)";
    if (!placed) return "\n      lamp law: realistic reach copy, but no lamp placed for this draw (world position not read): lamp strength 0";
    std::string s = std::format("\n      lamp law: realistic reach, as outdoor walls: colour (F0 x intensity x fade x visible share x weight 0.25 w x the lamp's list "
                                "entries, 2 for a story-0 lot lamp, else 1) x sat(N.l) / d^2 x min(1, r0^2/d^2 x (1 - (d/R)^4)^2), sum held under 1 | scale {:.4f} = "
                                "the walls' native lamp scale {:.4f}{} (before full night the daytime curve instead) x their gain {:.2f} ({}) x the slider trims | r0:",
                                scale, NativeWallScale(), NativeWallFresh() ? "" : " (none read in the last 2 s: the daytime curve's value)", g_wallGain.load(),
                                g_wallEnabled.load() ? "walls on" : "walls off: gain unused");
    for (int k = 0; k < nLamps && k < static_cast<int>(ShaderPatches::kObjectPixelLamps); k++) s += std::format(" [{}] {:.2f} m", k, ApexMath::Sqrt(r0Rows[k >> 2][k & 3]));
    return s;
}

// The per-pixel lamps of an object at translation (x, y, z): SelectLamps there, then Buildings block light on objects
// (LevelLightShare::LampVisibility): a lamp with an outside wall between it and the object's middle (its origin +
// 0.5 m), or with a placed floor of an upper story between it and a middle above it (12/10, F7 18-38-41: a window frame
// behind a balcony showed the red of a ground post under the slab), is left out, and the next one takes its slot; one seen
// past a slab's edge keeps the share v that reaches the middle (colour x v). groundShare (left as it is when no lamp is near)
// = the share of the nearby lamps' light that is not blocked: the ground light (the atlas, which has no walls) is scaled
// by it. lampTop, when given (left as it is when no lamp is near): the highest lamp head within 15 m along the ground
// (DrawInstanced's rule for fences). Fills lamps[1 + 2 k] = (pos, 1/R^2). With cone output, colour stays unscaled and
// the shader evaluates each cone per pixel; otherwise colour uses the origin cone. With reachRows (realistic reach, 12/10):
// the outdoor walls' law (lamp_reach.h), R its R, the colour x the lamp's weight Gain(w, entries), and r0^2 at reachRows[k / 4][k % 4].
// Returns the lamp count.
// exitLamps (outdoor objects, 2.12.4): also the indoor lamps shining out of a house through an opening (not for windows: their
// outdoor face would take the lamp of the room behind them)
int PickObjectLampsImpl(float x, float y, float z, float (*lamps)[4], float& groundShare, float nearSkip, float (*cones)[4], float* lampTop, float (*reachRows)[4],
                        bool exitLamps) {
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    int nLamps = 0;
    const int n = SelectLamps(x, z, 40.0f, exitLamps);
    const float obj[3] = {x, y + 0.5f, z};
    float seen = 0.0f, all = 0.0f;
    for (int k = 0; k < n; k++) {
        const float* pr = g_lampData[k];
        const float* col = g_lampData[16 + k];
        const float r = pr[3] > 0.1f ? pr[3] : 0.1f;
        const float dx = pr[0] - obj[0], dy = pr[1] - obj[1], dz = pr[2] - obj[2];
        if (lampTop) GroundLightGate::NoteHead(*lampTop, pr[1], dx, dz, 15.0f, !g_lampCone[k].light); // atlas lamps that can light its pool
        // the lamp's cones at the object's middle (07/10): one factor per object, as the game's own rule gives it
        const float cone = LampConeAt(g_lampCone[k], pr, obj);
        if (cone < 0.999f && !g_lampConeLogged) {
            g_lampConeLogged = true;
            LOG_INFO(std::format("[LotLightBridge] Per-pixel lamps follow their cones (first: the lamp at ({:.1f} {:.1f} {:.1f}) gives {:.2f} at the object at ({:.1f} {:.1f} {:.1f}))", pr[0], pr[1], pr[2], cone, obj[0], obj[1], obj[2]));
        }
        const float w = (col[0] * 0.2126f + col[1] * 0.7152f + col[2] * 0.0722f) * cone / (1.0f + (dx * dx + dy * dy + dz * dz) / (r * r));
        const bool inBake = !g_lampCone[k].light; // (a lamp shining out of a house is not in the ground atlas: not in its share)
        if (inBake) all += w;
        const float v = PickedLampVisibility(k, pr, obj, nearSkip); // 1 while the option is off (an outdoor lamp)
        if (v < 0.01f) { // under 1% left: the slot goes to the next lamp
            g_objLampsLeftOut++;
            continue;
        }
        if (v < 1.0f) g_objLampsDimmed++;
        if (inBake) seen += w * v;
        if (nLamps >= static_cast<int>(N)) continue;
        const int slot = nLamps++;
        lamps[1 + 2 * slot][0] = pr[0];
        lamps[1 + 2 * slot][1] = pr[1];
        lamps[1 + 2 * slot][2] = pr[2];
        lamps[1 + 2 * slot][3] = 1.0f / (r * r);
        float gain = 1.0f;
        if (reachRows) {
            float r0, R;
            LampReach::Radii(g_lampCone[k].w, r0, R);
            lamps[1 + 2 * slot][3] = 1.0f / (R * R);
            reachRows[slot >> 2][slot & 3] = r0 * r0;
            gain = LampReach::Gain(g_lampCone[k].w, g_lampCone[k].entries);
        }
        const float colorFactor = (cones ? 1.0f : cone) * v * gain;
        lamps[2 + 2 * slot][0] = col[0] * colorFactor;
        lamps[2 + 2 * slot][1] = col[1] * colorFactor;
        lamps[2 + 2 * slot][2] = col[2] * colorFactor;
        if (cones) {
            lamps[2 + 2 * slot][3] = g_lampCone[k].spill;
            std::memcpy(cones[2 * slot], g_lampCone[k].c1, 16);
            std::memcpy(cones[2 * slot + 1], g_lampCone[k].c2, 16);
        }
    }
    if (all > 1e-5f) groundShare = std::clamp(seen / all, 0.0f, 1.0f);
    return nLamps;
}

// (2.15.3) The whole pick of an object kept (objects are drawn at the same place frame after frame, and the pieces of one
// object at one place): keyed by the exact float bits of every input and valid while the lamp list (g_lampMemoGen, the
// SelectLamps memo's generation; cleared with that memo when a world change starts the generation again) and everything
// the wall and slab test reads (LampVisibilityState) are the same, read before
// and after the pick (a change during it keeps nothing). A lamp shining out of a house is tested on its own copy of the walls,
// a snapshot that is replaced, never changed, and whose generation LampVisibilityState includes. A hit writes exactly what the pick would: the same lamp rows, cones and reach
// rows, the ground share only when the pick set it, lampTop, the counters and the candidate count. With the lamp
// visibility memo (the development switch lamp_visibility_memo; on in released builds), and never while F8 records tests or a
// light probe captures. 1024 entries, direct-mapped.
struct PickMemo {
    uint32_t gen = 0; // 0 = empty
    uint64_t state = 0;
    uint32_t key[6] = {};
    int nLamps = 0, candidates = 0;
    bool shareSet = false;
    float groundShare = 0.0f, lampTop = 0.0f;
    uint32_t leftOut = 0, dimmed = 0;
    float lamps[2 * ShaderPatches::kObjectPixelLamps][4] = {}; // rows 1 .. 2N of the caller's array
    float cones[2 * ShaderPatches::kObjectPixelLamps][4] = {};
    float reach[(ShaderPatches::kObjectPixelLamps + 3) / 4][4] = {};
};
constexpr uint32_t kPickMemoSize = 1024;
PickMemo g_pickMemo[kPickMemoSize];
uint32_t g_pickMemoHits = 0, g_pickMemoMisses = 0;
// Development builds: one hit in 64 is picked again from scratch and compared bit for bit; after a difference (logged) the
// memo is not used again in the session
uint32_t g_pickMemoChecks = 0, g_pickMemoDiffs = 0;
bool g_pickMemoOff = false;

int PickObjectLamps(float x, float y, float z, float (*lamps)[4], float& groundShare, float nearSkip, float (*cones)[4] = nullptr, float* lampTop = nullptr,
                    float (*reachRows)[4] = nullptr, bool exitLamps = false) {
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    if (!DevSwitches::LampVisibilityMemo() || g_pickMemoOff || LevelLightShare::VisibilityDiagArmed() || LightProbe::Capturing())
        return PickObjectLampsImpl(x, y, z, lamps, groundShare, nearSkip, cones, lampTop, reachRows, exitLamps);
    const uint32_t flags = (cones ? 1u : 0u) | (lampTop ? 2u : 0u) | (reachRows ? 4u : 0u) | (exitLamps ? 8u : 0u);
    const uint32_t key[6] = {FloatBits(x), FloatBits(y), FloatBits(z), FloatBits(nearSkip), lampTop ? FloatBits(*lampTop) : 0u, flags};
    uint32_t h = 2166136261u;
    for (uint32_t v : key) h = (h ^ v) * 16777619u;
    PickMemo& e = g_pickMemo[(h * 2654435761u) >> 22]; // top 10 bits: 1024 entries
    static_assert(kPickMemoSize == (1u << (32 - 22)));
    const uint64_t state = LevelLightShare::LampVisibilityState();
    if (e.gen == g_lampMemoGen && e.state == state && std::memcmp(e.key, key, sizeof key) == 0) {
        g_pickMemoHits++;
        // (development builds) the check: the same pick from scratch on copies of the caller's rows, compared after the hit's copy
        float chkLamps[1 + 2 * N][4], chkCones[2 * N][4], chkReach[(N + 3) / 4][4], chkShare = groundShare, chkTop = lampTop ? *lampTop : 0.0f;
        int chkN = -1;
        if (!kPublicBuild && (++g_pickMemoChecks & 63u) == 0) {
            std::memcpy(chkLamps, lamps, sizeof chkLamps);
            if (cones) std::memcpy(chkCones, cones, sizeof chkCones);
            if (reachRows) std::memcpy(chkReach, reachRows, sizeof chkReach);
            const uint32_t leftOut0 = g_objLampsLeftOut, dimmed0 = g_objLampsDimmed;
            chkN = PickObjectLampsImpl(x, y, z, chkLamps, chkShare, nearSkip, cones ? chkCones : nullptr, lampTop ? &chkTop : nullptr, reachRows ? chkReach : nullptr,
                                       exitLamps);
            g_objLampsLeftOut = leftOut0, g_objLampsDimmed = dimmed0; // (counted once, below)
        }
        for (int slot = 0; slot < e.nLamps; slot++) {
            std::memcpy(lamps[1 + 2 * slot], e.lamps[2 * slot], 16);
            std::memcpy(lamps[2 + 2 * slot], e.lamps[2 * slot + 1], 16);
            if (cones) {
                std::memcpy(cones[2 * slot], e.cones[2 * slot], 16);
                std::memcpy(cones[2 * slot + 1], e.cones[2 * slot + 1], 16);
            }
            if (reachRows) reachRows[slot >> 2][slot & 3] = e.reach[slot >> 2][slot & 3];
        }
        if (e.shareSet) groundShare = e.groundShare;
        if (lampTop) *lampTop = e.lampTop;
        g_objLampsLeftOut += e.leftOut, g_objLampsDimmed += e.dimmed;
        g_lastLampCandidates = e.candidates;
        if (chkN >= 0) {
            bool same = chkN == e.nLamps && FloatBits(chkShare) == FloatBits(groundShare) && (!lampTop || FloatBits(chkTop) == FloatBits(*lampTop)) &&
                        std::memcmp(chkLamps[1], lamps[1], sizeof(float) * 4 * 2 * N) == 0;
            if (same && cones) same = std::memcmp(chkCones, cones, sizeof chkCones) == 0;
            if (same && reachRows) same = std::memcmp(chkReach, reachRows, sizeof chkReach) == 0;
            if (!same) {
                g_pickMemoOff = true;
                if (g_pickMemoDiffs++ == 0)
                    LOG_WARNING(std::format("[LotLightBridge] Object lamp pick memo: a kept pick differed from a new one at ({:.2f} {:.2f} {:.2f}) ({} lamps kept, {} picked): "
                                            "not used again in this session", x, y, z, e.nLamps, chkN));
            }
        }
        return e.nLamps;
    }
    g_pickMemoMisses++;
    const uint32_t gen = g_lampMemoGen, leftOut0 = g_objLampsLeftOut, dimmed0 = g_objLampsDimmed;
    // the ground share as the pick leaves it, told apart from the caller's value it may keep (NaN bits cannot come from the clamp)
    constexpr uint32_t kUnset = 0x7FC0DEADu;
    float share;
    std::memcpy(&share, &kUnset, 4);
    const int n = PickObjectLampsImpl(x, y, z, lamps, share, nearSkip, cones, lampTop, reachRows, exitLamps);
    const bool shareSet = FloatBits(share) != kUnset;
    if (shareSet) groundShare = share;
    if (gen != g_lampMemoGen || state != LevelLightShare::LampVisibilityState() || n > static_cast<int>(N)) return n;
    e.gen = gen;
    e.state = state;
    std::memcpy(e.key, key, sizeof key);
    e.nLamps = n;
    e.candidates = g_lastLampCandidates;
    e.shareSet = shareSet;
    e.groundShare = shareSet ? share : 0.0f;
    e.lampTop = lampTop ? *lampTop : 0.0f;
    e.leftOut = g_objLampsLeftOut - leftOut0, e.dimmed = g_objLampsDimmed - dimmed0;
    for (int slot = 0; slot < n; slot++) {
        std::memcpy(e.lamps[2 * slot], lamps[1 + 2 * slot], 16);
        std::memcpy(e.lamps[2 * slot + 1], lamps[2 + 2 * slot], 16);
        if (cones) {
            std::memcpy(e.cones[2 * slot], cones[2 * slot], 16);
            std::memcpy(e.cones[2 * slot + 1], cones[2 * slot + 1], 16);
        }
        if (reachRows) e.reach[slot >> 2][slot & 3] = reachRows[slot >> 2][slot & 3];
    }
    return n;
}

// The colour an outdoor object's per-pixel lamp gives at `point` (2.12.4): DrawObjectLamp's law and scale for the current
// night (the reach law with the outdoor walls' scale and the per-pixel lamp slider as a trim, else the first law with its
// strength), the lamp's cones, held under 1 per channel; before N.l and any wall test. False when the per-pixel lamps are
// off or the lamp is none of theirs (an outdoor lamp, a street lamp, or an indoor lamp of the lamp classes shining out). Any
// thread: the lamp is read under SEH, the settings atomically (the walls' native scale is the render thread's last read).
bool ObjectLampColourAtImpl(const void* light, const float* centre, float rgb[3], const float* ext = nullptr) {
    if (!g_objPixel.load(std::memory_order_relaxed) || !g_objPixelLamps.load(std::memory_order_relaxed) || !light || !centre) return false;
    float v[8];
    LampCone cone;
    const uintptr_t L = reinterpret_cast<uintptr_t>(light);
    if (!ReadLamp(L, v, cone) && !ReadExitLamp(L, v, cone)) return false;
    // with a box (ext = its half extents around centre): its point nearest the lamp's head
    float nearPt[3] = {centre[0], centre[1], centre[2]};
    if (ext)
        for (int k = 0; k < 3; k++) nearPt[k] = std::clamp(v[k], centre[k] - ext[k], centre[k] + ext[k]);
    const float* point = nearPt;
    const float dx = v[0] - point[0], dy = v[1] - point[1], dz = v[2] - point[2], d2 = dx * dx + dy * dy + dz * dz;
    if (!ApexMath::IsFinite(d2)) return false;
    const float night = g_night.load(std::memory_order_relaxed);
    float law, scale;
    if (LevelLightShare::RealisticReachActive()) {
        law = LampReach::PixelLaw(d2, cone.w, cone.entries);
        scale = TerrainLightingPolicy::ReachLampScale(NativeWallScale(), night, g_wallEnabled.load(std::memory_order_relaxed), g_wallGain.load(std::memory_order_relaxed),
                                                      g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit);
    } else {
        law = LampReach::FirstLaw(d2, v[3]);
        scale = TerrainLightingPolicy::SurfaceLampGain(night, g_objPixelLampStrength.load(std::memory_order_relaxed));
    }
    const float k = law * scale * LampConeAt(cone, v, point);
    for (int c = 0; c < 3; c++) rgb[c] = std::clamp(v[4 + c] * k, 0.0f, 1.0f);
    return ApexMath::IsFinite(rgb[0]) && ApexMath::IsFinite(rgb[1]) && ApexMath::IsFinite(rgb[2]);
}

// ---- Per-vertex lamp light on instanced foliage (numbered development builds, switch foliage_vertex_lamps;
// foliage_vertex_lamps.h) and the crowns as porous occluders of lamp light on lot ground (switch canopy_ground_shadow;
// foliage_canopy.h). The foliage vertex shader's instance constants (VS_9A10A3A8, the captured family): c0[3i] the
// instance's position relative to the camera, c2[3i].x its scale, c27..c29[3i] the rig's lamp directions, c54..c56[3i] its
// lamp colours (taken by ObjectLampColourAt at the rig box's point nearest each lamp). Each instance picks its own three
// lamps (PickFoliageLamps, the per-pixel lamps' rule) and the draw replaces c54..c80 with their colours; the rig's lamp
// directions only find the space of c0 (MatchLamps, both ways). ----
struct FoliageCrown {
    float lo[3] = {}, hi[3] = {}; // the mesh's local box (positions / w), read once per mesh
    int instances = 9;            // 1 + the largest instance index in the mesh (TEXCOORD3.w, a0.w = 3 x it)
    bool ok = false;
};
std::unordered_map<uint64_t, FoliageCrown> g_foliageMeshes;
struct FoliageInstance { // world space, so a moving camera reuses it; the colour terms are recomputed every draw
    float centre[3] = {}, rx = 0, ry = 0;
    size_t lamp[3] = {SIZE_MAX, SIZE_MAX, SIZE_MAX}; // the matched g_allLamps entry of each lit slot (finding the origin of c0)
    FoliageVertexLamps::OwnLamp own[3];              // the instance's own lamps (PickFoliageLamps), brightest first
    int owned = 0;
    uint32_t pickGen = 0; // the trees' lamp list (g_foliageLampGen) the lamps were picked from
    DWORD pickTick = 0;   // when
    uint64_t pickState = 0;                        // the walls and floors it read (LevelLightShare::LampVisibilityState)
    uint32_t pickColourGen = 0, colourGen = 0;     // the colours it was picked with, and the ones its lamps carry
    bool shaped = false, picked = false, counted = false;
    DWORD seen = 0;
};
std::unordered_map<uint64_t, FoliageInstance> g_foliageInstances;
std::atomic<long> g_foliageVertexDrawn{0}, g_foliageVertexRefused{0};
// lit slots of new instances: no lamp found by direction, no law (cone), drawn by the law alone (the rig's colour brighter
// than the law at the mesh box), drawn by the law with the rig's shade
// new instances by their own lamps (0, 1, 2, 3), lamps left out by the walls, instances without a crown shape
std::atomic<long> g_foliageOwned[4] = {}, g_foliageWallOut{0}, g_foliageNoShape{0};
std::atomic<long> g_foliageRepickChanged{0}, g_foliageRepickSame{0}; // picks made again: the light changed / stayed
// Crowns seen by foliage draws (world space) for the ground shade, kept while they are within kCrownKeep of the camera:
// not by view (a crown turned out of view still shades the ground), one entry per crown (merged by place, so the camera's
// small offsets never make two of the same tree). Render thread.
struct CrownSeen {
    Canopy::Ellipsoid e{};
    DWORD first = 0;
};
std::vector<CrownSeen> g_crowns;
std::atomic<long> g_crownCount{0};
constexpr float kCrownKeep = 250.0f; // m from the camera
constexpr size_t kMaxCrowns = 8192;

// Instance count and the local box of the current foliage mesh (stream 0, its draw range), read once per mesh
bool FoliageMeshBox(IDirect3DDevice9* dev, FoliageCrown& out) {
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (FAILED(dev->GetVertexDeclaration(&decl)) || !decl) return false;
    D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1];
    UINT n = MAXD3DDECLLENGTH + 1;
    FenceLayout L;
    bool pos = false, idx = false;
    WORD idxOff = 0;
    BYTE idxType = 0;
    if (SUCCEEDED(decl->GetDeclaration(el, &n)))
        for (UINT i = 0; i < n && el[i].Stream != 0xFF; i++) {
            if (el[i].Stream != 0) continue;
            if (el[i].Usage == D3DDECLUSAGE_POSITION && el[i].UsageIndex == 0) L.posOff = el[i].Offset, L.posType = el[i].Type, pos = true;
            if (el[i].Usage == D3DDECLUSAGE_TEXCOORD && el[i].UsageIndex == 3) idxOff = el[i].Offset, idxType = el[i].Type, idx = true;
        }
    decl->Release();
    if (!pos) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return false;
    const UINT first = g_curDipBase + g_curDipMin, count = g_curDipNum;
    const uint64_t key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)) << 32) ^ (static_cast<uint64_t>(off + first * stride) << 8) ^ count ^
                         (static_cast<uint64_t>(stride) << 56) ^ (static_cast<uint64_t>(L.posType) << 50) ^ L.posOff;
    auto it = g_foliageMeshes.find(key);
    if (it == g_foliageMeshes.end()) {
        if (g_foliageMeshes.size() > 4096) g_foliageMeshes.clear();
        FoliageCrown c;
        D3DVERTEXBUFFER_DESC vd{};
        void* p = nullptr;
        // a static buffer, read once per mesh
        if (count && count <= 65536 && stride >= 12 && stride <= 256 && SUCCEEDED(vb->GetDesc(&vd)) &&
            static_cast<uint64_t>(off) + (static_cast<uint64_t>(first) + count) * stride <= vd.Size &&
            SUCCEEDED(vb->Lock(off + first * stride, count * stride, &p, D3DLOCK_READONLY)) && p) {
            c.ok = MeshBox(static_cast<const BYTE*>(p), count, stride, L, c.lo, c.hi);
            if (c.ok && idx) {
                float top = -1.0f;
                for (UINT i = 0; i < count && c.ok; i++) {
                    float v[4];
                    if (!ReadElement(static_cast<const BYTE*>(p) + static_cast<size_t>(i) * stride + idxOff, idxType, v) || !ApexMath::IsFinite(v[3])) break;
                    top = std::max(top, v[3]);
                }
                if (top >= 0.0f && top < 9.0f) c.instances = static_cast<int>(top + 0.5f) + 1;
            }
        }
        if (p) vb->Unlock();
        it = g_foliageMeshes.emplace(key, c).first;
    }
    vb->Release();
    out = it->second;
    return out.ok;
}

// The lamps of one foliage instance, by the per-pixel lamps' own rule instead of the rig's three slots: the lamps
// within reach of the crown's middle (SelectLamps, with the indoor lamps shining out of a house), each with its cones and
// its share past the outside walls and slabs at that middle (PickedLampVisibility), ranked by the light the reach law gives
// at the mesh box's point nearest the lamp (trunk included); a lamp whose reach ends before the box is left out. The rig's
// slots matched under 2% of the lit slots in game (log 20:34:32, public 2.14: 7,870 by the law against 483,925 without a
// lamp), and an unmatched slot lit the whole crown with one colour. Render thread (SelectLamps' memo, g_lampData).
int PickFoliageLamps(const float* mid, const float* boxC, const float* ext, FoliageVertexLamps::OwnLamp* out) {
    // the trees' own list (ReadFoliageLamps: never held for a switch or a drag); a lamp whose reach ends before the mesh box
    // gives none (the law is 0 past R, 20 m at most), so only the near ones are tested past the walls
    int kept = 0;
    for (size_t k = 0; k < g_foliageLamps.size() && k < g_foliageCones.size(); k++) {
        const float* pr = g_foliageLamps[k].data();
        const float* col = pr + 4;
        const LampCone& cone = g_foliageCones[k];
        const float d2 = FoliageVertexLamps::BoxDistance2(pr, boxC, ext);
        if (!(d2 < 20.0f * 20.0f)) continue;
        const float law = FoliageVertexLamps::FoliageLaw(d2, cone.w, cone.entries); // (inverse square, faded near R)
        if (!(law > 0.0f)) continue;
        const float cn = LampConeAt(cone, pr, mid);
        const float luma = (col[0] * 0.2126f + col[1] * 0.7152f + col[2] * 0.0722f) * cn * law;
        if (!(luma > 1e-5f) || !ApexMath::IsFinite(luma)) continue;
        const float v = LampConeVisibility(cone, pr, mid, 0.2f);
        if (v < 0.01f) {
            g_foliageWallOut.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        FoliageVertexLamps::OwnLamp l;
        float r0, R;
        LampReach::Radii(cone.w, r0, R);
        for (int a = 0; a < 3; a++) l.pos[a] = pr[a], l.colour[a] = col[a] * cn * v;
        l.r0sq = R * R, l.invR2 = 1.0f / (R * R), l.gain = LampReach::Gain(cone.w, cone.entries), l.score = luma * v;
        l.key = FoliageShapeKey(g_foliageLamps[k], cone), l.share = cn * v;
        kept = FoliageVertexLamps::KeepBrightest(l, out, kept);
    }
    return kept;
}

// The crown of one instance from its mesh box: the leaves, not the trunk under them. A plant taller than 2.5 m keeps its
// upper 65% as the crown (a tree's clear trunk); smaller plants are leaves from the ground up. The box's centre over the
// instance (upright foliage, modelled around its trunk) and its widest horizontal half extent both ways (no yaw needed).
bool CrownShape(const float* inst, float scale, const float eye[3], const FoliageCrown& mesh, FoliageInstance& f) {
    if (!(scale > 0.01f && scale < 100.0f)) return false;
    float lo = mesh.lo[1], hi = mesh.hi[1];
    if ((hi - lo) * scale > 2.5f) lo += 0.35f * (hi - lo);
    f.centre[0] = inst[0] + eye[0];
    f.centre[1] = inst[1] + eye[1] + 0.5f * (lo + hi) * scale;
    f.centre[2] = inst[2] + eye[2];
    f.rx = std::max(0.5f * (mesh.hi[0] - mesh.lo[0]), 0.5f * (mesh.hi[2] - mesh.lo[2])) * scale;
    f.ry = 0.5f * (hi - lo) * scale;
    return f.rx > 0.1f && f.ry > 0.15f && f.rx < 30.0f && f.ry < 30.0f && ApexMath::IsFinite(f.centre[0] + f.centre[1] + f.centre[2]);
}

// Each lit slot's lamp, by direction from the crown's centre (the rig's centre differs a little: 16 degrees at most)
// (each slot on its own: a slot that matches no lamp keeps lamp SIZE_MAX; true when one matched)
bool MatchLamps(const float (*dirs)[4], const float (*cols)[4], FoliageInstance& f) {
    bool any = false;
    for (int k = 0; k < 3; k++) {
        f.lamp[k] = SIZE_MAX;
        if (!(std::max({cols[k][0], cols[k][1], cols[k][2]}) > 1.0f / 512.0f)) continue; // unused slot
        const float dl = ApexMath::Sqrt(dirs[k][0] * dirs[k][0] + dirs[k][1] * dirs[k][1] + dirs[k][2] * dirs[k][2]);
        if (!(dl > 0.5f)) continue;
        float best = 0.90f; // the rig's centre (its whole box) and ours (the crown) differ: about 25 degrees at most
        for (size_t j = 0; j < g_allLamps.size(); j++) {
            const auto& v = g_allLamps[j];
            const float lx = v[0] - f.centre[0], ly = v[1] - f.centre[1], lz = v[2] - f.centre[2], l2 = lx * lx + ly * ly + lz * lz;
            if (!(l2 > 1e-4f) || l2 > 40.0f * 40.0f) continue;
            const float c = (lx * dirs[k][0] + ly * dirs[k][1] + lz * dirs[k][2]) / (ApexMath::Sqrt(l2) * dl);
            if (c > best) best = c, f.lamp[k] = j;
        }
        any = any || f.lamp[k] != SIZE_MAX;
    }
    return any;
}

// One crown into g_crowns: merged with a crown already there within 0.5 m across, 2.5 m up or down and 15% of its size, at
// the higher of the two places. The camera's drift moves a plant's place up to 0.35 m across and by about half-metre steps
// in height (copies of one bush down to 1.5 m under its ground): at 0.25 m in 3D one plant was noted again and again, 7962
// crowns for 821 places, each copy taking the light once more
void NoteCrown(const FoliageInstance& f) {
    for (CrownSeen& c : g_crowns) {
        const float dx = c.e.cx - f.centre[0], dy = c.e.cy - f.centre[1], dz = c.e.cz - f.centre[2];
        if (dx * dx + dz * dz < 0.5f * 0.5f && ApexMath::Fabs(dy) < 2.5f && ApexMath::Fabs(c.e.rx - f.rx) < 0.15f * f.rx && ApexMath::Fabs(c.e.ry - f.ry) < 0.15f * f.ry) {
            c.e.cy = std::max(c.e.cy, f.centre[1]);
            return;
        }
    }
    if (g_crowns.size() >= kMaxCrowns) return;
    CrownSeen c;
    c.e = {f.centre[0], f.centre[1], f.centre[2], f.rx, f.ry, f.rx, 1.0f, 0.0f, Canopy::LadFor(2.0f * f.ry)};
    c.first = std::max<DWORD>(GetTickCount(), 1);
    g_crowns.push_back(c);
    g_crownCount.store(static_cast<long>(g_crowns.size()), std::memory_order_relaxed);
}

// Fills c[B .. B+81] for the draw (perVertex) and notes the crowns (ground shade). false: a lit slot could not be matched
// or confirmed (the draw keeps the old shader)
// The space of the instance positions c0[3i]: 1 = relative to the camera eye, 2 = world; 0 while unknown. Found by
// matching instances' lamp slots to the outdoor lamps both ways (at least 8 matches one way and at most 1 the other);
// nothing (no crown, no per-vertex draw) uses a position before.
std::atomic<int> g_foliageOrigin{0};
int g_originVotes[3] = {};
bool FoliageOriginFound(float origin[3]) {
    float eye[3];
    const bool haveEye = LotLightingMotion::CameraEye(eye);
    const int mode = g_foliageOrigin.load(std::memory_order_relaxed);
    if (mode == 2) return origin[0] = origin[1] = origin[2] = 0.0f, true;
    if (mode == 1 && haveEye) return std::memcpy(origin, eye, sizeof eye), true;
    return false;
}
void VoteFoliageOrigin(const float (*c)[4], int count, const FoliageCrown& mesh) {
    if (g_foliageOrigin.load(std::memory_order_relaxed)) return;
    float eye[3];
    const bool haveEye = LotLightingMotion::CameraEye(eye);
    const float zero[3] = {};
    for (int i = 0; i < count; i++) {
        bool lit = false;
        for (int k = 0; k < 3; k++) lit = lit || std::max({c[54 + 3 * i + k][0], c[54 + 3 * i + k][1], c[54 + 3 * i + k][2]}) > 0.05f;
        if (!lit) continue;
        for (int m = 1; m <= 2; m++) {
            if (m == 1 && !haveEye) continue;
            FoliageInstance f;
            if (CrownShape(c[3 * i], c[3 * i + 2][0], m == 1 ? eye : zero, mesh, f) && MatchLamps(&c[27 + 3 * i], &c[54 + 3 * i], f)) g_originVotes[m]++;
        }
    }
    for (int m = 1; m <= 2; m++)
        if (g_originVotes[m] >= 8 && g_originVotes[3 - m] <= 1) {
            g_foliageOrigin.store(m, std::memory_order_relaxed);
            LOG_INFO(std::format("[Foliage] Instance positions are {} ({} matches, {} the other way)", m == 1 ? "relative to the camera" : "world positions",
                                 g_originVotes[m], g_originVotes[3 - m]));
        }
    if (g_originVotes[1] + g_originVotes[2] > 200 && !g_foliageOrigin.load(std::memory_order_relaxed)) { // undecided: start over
        static int s_noted = 0;
        if (s_noted++ < 3) LOG_INFO(std::format("[Foliage] Instance position space undecided ({} / {} matches): per-vertex lamps and crowns wait", g_originVotes[1], g_originVotes[2]));
        g_originVotes[1] = g_originVotes[2] = 0;
    }
}

// The eye the game drew a foliage draw with (FoliageVertexLamps::EyeAnchors): while the eye read from the game's camera has
// not changed for half a second, both agree and the draw's instances are learned as fixed places; while it moves, the
// offset that puts the instances back on those places is added to it (one offset per eye read, reused by the draws that
// follow with the same read; the last one found when a draw knows no place yet). Render thread.
extern uint32_t g_roomMapFrame; // (below: OnPresent counts frames)
FoliageVertexLamps::EyeAnchors g_eyeAnchors;
float g_eyeLast[3] = {}, g_eyeOffset[3] = {}, g_eyeOffsetFor[3] = {1e30f, 0, 0};
DWORD g_eyeChanged = 0;
std::atomic<float> g_eyeDriftMax{0.0f}; // the largest correction since the last log line (m)
uint32_t FoliageMeshId(const FoliageCrown& mesh) {
    uint32_t h = 2166136261u;
    for (int k = 0; k < 3; k++) h = (h ^ static_cast<uint32_t>(std::lround(mesh.lo[k] * 100.0f))) * 16777619u, h = (h ^ static_cast<uint32_t>(std::lround(mesh.hi[k] * 100.0f))) * 16777619u;
    return (h ^ static_cast<uint32_t>(mesh.instances)) * 16777619u;
}
void CorrectFoliageEye(const float (*c)[4], int count, const FoliageCrown& mesh, float eye[3], DWORD now) {
    if (ApexMath::Fabs(eye[0] - g_eyeLast[0]) + ApexMath::Fabs(eye[1] - g_eyeLast[1]) + ApexMath::Fabs(eye[2] - g_eyeLast[2]) > 1e-3f) {
        std::memcpy(g_eyeLast, eye, sizeof g_eyeLast);
        g_eyeChanged = now;
    }
    const uint32_t meshId = FoliageMeshId(mesh);
    float rel[9][3], scales[9];
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < 3; k++) rel[i][k] = c[3 * i][k];
        scales[i] = c[3 * i + 2][0];
    }
    if (now - g_eyeChanged >= 300) { // still: the read eye is the game's; learn the places, no offset
        for (int i = 0; i < count; i++) {
            const float w[3] = {rel[i][0] + eye[0], rel[i][1] + eye[1], rel[i][2] + eye[2]};
            if (ApexMath::IsFinite(w[0] + w[1] + w[2])) g_eyeAnchors.Learn(meshId, scales[i], w);
        }
        g_eyeOffset[0] = g_eyeOffset[1] = g_eyeOffset[2] = 0.0f;
        std::memcpy(g_eyeOffsetFor, eye, sizeof g_eyeOffsetFor);
        return;
    }
    // once per frame (the game's eye can move while the read one stays, as the camera settles): the offset this frame's
    // first draw with learned places finds (else the last one)
    static uint32_t s_frame = 0;
    if (s_frame != g_roomMapFrame) {
        float o[3];
        if (g_eyeAnchors.Offset(meshId, scales, rel, count, eye, o)) {
            s_frame = g_roomMapFrame;
            std::memcpy(g_eyeOffset, o, sizeof o);
            std::memcpy(g_eyeOffsetFor, eye, sizeof g_eyeOffsetFor);
            const float len = ApexMath::Sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            if (len > g_eyeDriftMax.load(std::memory_order_relaxed)) g_eyeDriftMax.store(len, std::memory_order_relaxed);
        }
    }
    for (int k = 0; k < 3; k++) eye[k] += g_eyeOffset[k];
}

// (2.15.3) A light capture's detail of a foliage draw: each instance's place and the lamps it took (render thread; filled by
// FoliageVertexConstants only while LightProbe::Capturing, read in OnDrawTracked's foliage branch)
std::string g_foliageNote;
bool FoliageVertexConstants(IDirect3DDevice9* dev, bool perVertex, std::vector<float>& out) {
    const bool noting = LightProbe::Capturing();
    if (noting) g_foliageNote.clear();
    FoliageCrown mesh;
    {
        const FolStepTimer timer(0);
        if (!FoliageMeshBox(dev, mesh)) return false;
    }
    const int count = std::clamp(mesh.instances, 1, 9);
    float c[81][4];
    {
        const FolStepTimer timer(1);
        if (FAILED(dev->GetVertexShaderConstantF(0, &c[0][0], 81))) return false;
    }
    float eye[3]; // the origin of c0 (named eye below: the camera eye, or 0 for world positions)
    if (!FoliageOriginFound(eye)) {
        VoteFoliageOrigin(c, count, mesh);
        return false;
    }
    // c[B .. B+81], then the colours that replace c54..c80 for the draw
    if (perVertex) out.assign((82 + 27) * 4, 0.0f);
    const DWORD now = std::max<DWORD>(GetTickCount(), 1);
    // too many instances (grass and flowers are instances too): the ones not drawn for 3 s go, never the ones in view (a
    // cleared map made every crown in view pick again in the same frame)
    if (g_foliageInstances.size() > 16384) {
        std::erase_if(g_foliageInstances, [now](const auto& p) { return now - p.second.seen > 3000; });
        // still over: the ones not drawn for 250 ms go (a cleared map on every draw made each instance pick again urgently)
        if (g_foliageInstances.size() > 16384) std::erase_if(g_foliageInstances, [now](const auto& p) { return now - p.second.seen > 250; });
        if (g_foliageInstances.size() > 32768) g_foliageInstances.clear();
    }
    if (g_foliageOrigin.load(std::memory_order_relaxed) == 1) CorrectFoliageEye(c, count, mesh, eye, now);
    // At most 96 instances pick their lamps again per 8 ms (a new lamp list, as at dusk, re-picks every crown in view) and
    // keep their older pick meanwhile; an instance's first pick is never put off (no draw falls back to the old light)
    static DWORD s_budgetAt = 0;
    static int s_budget = 0;
    if (now - s_budgetAt >= 8) s_budgetAt = now, s_budget = 96;
    const float night = g_night.load(std::memory_order_relaxed);
    // Native lamp activation and the smooth sky must both reach the requested phase.
    const float lampNight = std::min(night, g_rigNight.load(std::memory_order_relaxed));
    const float phase = TerrainLightingPolicy::LampDay(lampNight);
    const float lawScale = TerrainLightingPolicy::ReachLampScale(NativeWallScale(), lampNight, g_wallEnabled.load(std::memory_order_relaxed),
                                                                 g_wallGain.load(std::memory_order_relaxed), g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit);
    const FolStepTimer instTimer(2);
    const bool split = instTimer.step >= 0;
    LARGE_INTEGER q0{}, q1{}, q2{};
    for (int i = 0; i < count; i++) {
        if (split) QueryPerformanceCounter(&q0);
        const float* inst = c[3 * i];
        const float scale = c[3 * i + 2][0];
        if (!ApexMath::IsFinite(inst[0] + inst[1] + inst[2])) return false;
        // the instance: its place (10 cm), scale and the mesh (its lamps are its own, picked again with each lamp list)
        uint64_t key = 1469598103934665603ull;
        const auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
        for (int k = 0; k < 3; k++) mix(static_cast<uint64_t>(std::llround((inst[k] + eye[k]) * 10.0f))); // 10 cm: a corrected eye is not exact to the cm
        mix(static_cast<uint64_t>(std::llround(scale * 1000.0f)));
        for (int k = 0; k < 6; k++) mix(static_cast<uint64_t>(std::llround((k < 3 ? mesh.lo[k] : mesh.hi[k - 3]) * 100.0f)));
        FoliageInstance& f = g_foliageInstances[key];
        if (!f.seen) {
            f.shaped = CrownShape(inst, scale, eye, mesh, f);
            if (f.shaped && DevSwitches::CanopyGroundShadow()) NoteCrown(f);
        }
        f.seen = now;
        if (split) QueryPerformanceCounter(&q1), g_folStepTicks[5] += q1.QuadPart - q0.QuadPart, g_folStepCalls[5]++;
        if (!perVertex) continue;
        // the whole mesh box (trunk included: a lamp at the foot of a tree lights its trunk) and the crown's middle (or the
        // box's, without a crown shape), where the cones and the walls' share are taken
        const float hx = 0.5f * std::max(mesh.hi[0] - mesh.lo[0], mesh.hi[2] - mesh.lo[2]) * scale;
        const float boxC[3] = {inst[0] + eye[0], inst[1] + eye[1] + 0.5f * (mesh.lo[1] + mesh.hi[1]) * scale, inst[2] + eye[2]};
        const float ext[3] = {hx, 0.5f * (mesh.hi[1] - mesh.lo[1]) * scale, hx};
        // Picked at once the first time and when a lamp within reach of its box changed (a drag shows on the tree in the
        // same refresh: it waited for the hold, 5 to 9 s); a new list that changed nothing near it only moves its
        // generation. Picked again every 1.5 s within the budget when what a pick reads changed since: the walls and floors
        // (they arrive after a lot's first frames: a pick made before them kept a wrong wall share), the lamps' colours (the
        // ranking), or the openings of indoor lamps shining out (in visState). A colour alone is taken at once below, with no pick.
        bool urgent = !f.picked;
        if (f.picked && f.pickGen != g_foliageLampGen) {
            if (FoliageLampsChangedNear(f.pickGen, boxC, ext)) urgent = true;
            else f.pickGen = g_foliageLampGen;
        }
        const uint64_t visState = LevelLightShare::LampVisibilityState();
        // (the indoor lamps shining out of a house: their openings' snapshot is part of visState since a75eaef5, so a pick
        // weighing one is kept like any other; picked again every 1.5 s, the same lamps 97% of the time, it was most of the
        // foliage draws' cost: 29 -> 14 us a draw, 0.9 -> 0.5 ms a frame at night in a fast-camera run)
        const bool stale = f.pickState != visState || f.pickColourGen != g_foliageColourGen;
        if (urgent || (stale && now - f.pickTick > 1500 && s_budget > 0)) {
            {
                if (!urgent) s_budget--;
                FoliageVertexLamps::OwnLamp before[3];
                const int ownedBefore = f.owned;
                std::copy(f.own, f.own + 3, before);
                f.owned = PickFoliageLamps(f.shaped ? f.centre : boxC, boxC, ext, f.own);
                if (f.picked) {
                    bool changed = f.owned != ownedBefore;
                    for (int k = 0; k < f.owned && !changed; k++)
                        for (int a = 0; a < 3 && !changed; a++)
                            changed = ApexMath::Fabs(f.own[k].pos[a] - before[k].pos[a]) > 1e-3f || ApexMath::Fabs(f.own[k].colour[a] - before[k].colour[a]) > 1.0f / 512.0f;
                    (changed ? g_foliageRepickChanged : g_foliageRepickSame).fetch_add(1, std::memory_order_relaxed);
                }
                f.pickGen = g_foliageLampGen, f.pickTick = now, f.pickState = visState;
                f.pickColourGen = f.colourGen = g_foliageColourGen;
                if (!f.counted) {
                    f.counted = true;
                    g_foliageOwned[std::clamp(f.owned, 0, 3)].fetch_add(1, std::memory_order_relaxed);
                    if (!f.shaped) g_foliageNoShape.fetch_add(1, std::memory_order_relaxed);
                }
                f.picked = true;
            }
        }
        if (f.colourGen != g_foliageColourGen) { // the lamps' new colours (a fade, a recolour), each times its share
            f.colourGen = g_foliageColourGen;
            for (int k = 0; k < f.owned; k++)
                if (const auto it = g_foliageColour.find(f.own[k].key); it != g_foliageColour.end())
                    for (int a = 0; a < 3; a++) f.own[k].colour[a] = it->second[a] * f.own[k].share;
        }
        if (split) QueryPerformanceCounter(&q2), g_folStepTicks[6] += q2.QuadPart - q1.QuadPart, g_folStepCalls[6]++;
        const float groundY = inst[1] + eye[1];
        for (int k = 0; k < 3; k++) {
            float* lp = &out[(3 * i + k) * 4];
            float* law = &out[(27 + 3 * i + k) * 4];
            float* rgb = &out[(82 + 3 * i + k) * 4];
            rgb[3] = c[54 + 3 * i + k][3]; // the game's w
            if (k >= f.owned) { // no lamp: colour 0, far away (adds nothing)
                lp[0] = inst[0], lp[1] = inst[1] + 1000.0f, lp[2] = inst[2], lp[3] = 1.0f;
                law[0] = 0.0f, law[1] = 0.0f, law[2] = 1e-4f, law[3] = 0.0f;
                out[(56 + 3 * i) * 4 + k] = 1e30f;
                rgb[0] = rgb[1] = rgb[2] = 0.0f;
                continue;
            }
            FoliageVertexLamps::SlotConstants(f.own[k], eye, groundY, lawScale, lp, law, out[(56 + 3 * i) * 4 + k], phase);
            for (int a = 0; a < 3; a++) rgb[a] = f.own[k].colour[a];
        }
        if (noting) {
            g_foliageNote += std::format("\n      instance {}: box centre ({:.2f} {:.2f} {:.2f}) half {:.2f} x {:.2f}, crown {}, picked {:.1f} s ago (lamp list {} / now {}, walls {}), "
                                         "{} own lamp(s):",
                                         i, boxC[0], boxC[1], boxC[2], ext[0], ext[1], f.shaped ? std::format("({:.2f} {:.2f} {:.2f})", f.centre[0], f.centre[1], f.centre[2]) : "none",
                                         (now - f.pickTick) / 1000.0, f.pickGen, g_foliageLampGen, f.pickState == visState ? "same" : "changed since", f.owned);
            for (int k = 0; k < f.owned; k++)
                g_foliageNote += std::format(" [{}] at ({:.2f} {:.2f} {:.2f}) colour ({:.3f} {:.3f} {:.3f}) share {:.2f} key {:016X}", k, f.own[k].pos[0], f.own[k].pos[1],
                                             f.own[k].pos[2], f.own[k].colour[0], f.own[k].colour[1], f.own[k].colour[2], f.own[k].share, f.own[k].key);
        }
        float* cr = &out[(54 + 3 * i) * 4];
        float* cr2 = &out[(55 + 3 * i) * 4];
        if (f.shaped) { // the crown's own leaves on the way, and the light through the leaves
            cr[0] = f.centre[0] - eye[0], cr[1] = f.centre[1] - eye[1], cr[2] = f.centre[2] - eye[2], cr[3] = 1.0f / f.rx;
            cr2[0] = 1.0f / f.ry, cr2[1] = Canopy::Extinction() * Canopy::LadFor(2.0f * f.ry) / std::log(2.0f);
            out[(56 + 3 * i) * 4 + 3] = FoliageVertexLamps::kTransmitOverReflect;
        } else {
            cr[0] = inst[0], cr[1] = inst[1], cr[2] = inst[2], cr[3] = 1.0f;
            cr2[0] = 1.0f, cr2[1] = 0.0f; // no extinction
            out[(56 + 3 * i) * 4 + 3] = 0.0f;
        }
        if (split) {
            LARGE_INTEGER q3;
            QueryPerformanceCounter(&q3);
            g_folStepTicks[7] += q3.QuadPart - q2.QuadPart, g_folStepCalls[7]++;
        }
    }
    if (perVertex) {
        float* g = &out[81 * 4];
        g[0] = FoliageVertexLamps::kTransmitOverReflect, g[1] = FoliageVertexLamps::kGroundHalfAlbedo, g[3] = 1.0f;
    }
    // instances not seen for a minute go (render thread, at most once a second)
    static DWORD s_swept = 0;
    if (now - s_swept > 1000) {
        s_swept = now;
        std::erase_if(g_foliageInstances, [now](const auto& p) { return now - p.second.seen > 60000; });
    }
    return true;
}

// The crowns over a lot's box for its ground shade, sorted (the same set gives the same key); crowns far from the camera
// go (render thread)
void CrownsIn(float x0, float z0, float x1, float z1, std::vector<Canopy::Ellipsoid>& out) {
    float eye[3];
    if (LotLightingMotion::CameraEye(eye)) {
        const size_t before = g_crowns.size();
        std::erase_if(g_crowns, [&](const CrownSeen& c) {
            const float dx = c.e.cx - eye[0], dz = c.e.cz - eye[2];
            return dx * dx + dz * dz > kCrownKeep * kCrownKeep;
        });
        if (g_crowns.size() != before) g_crownCount.store(static_cast<long>(g_crowns.size()), std::memory_order_relaxed);
    }
    for (const CrownSeen& c : g_crowns) {
        const Canopy::Ellipsoid& e = c.e;
        if (!(e.cx + e.rx < x0 || e.cx - e.rx > x1 || e.cz + e.rz < z0 || e.cz - e.rz > z1)) out.push_back(e);
    }
    std::sort(out.begin(), out.end(), [](const Canopy::Ellipsoid& a, const Canopy::Ellipsoid& b) {
        return std::tie(a.cx, a.cz, a.cy, a.rx, a.ry) < std::tie(b.cx, b.cz, b.cy, b.rx, b.ry);
    });
}

// Windows take outdoor light: the point a wall object picks its lamps at. A window's origin is a corner of its tile, on
// one side of the wall or the other as it is turned (F7 capture, 06/10: the same window turned took other lamps
// and another ground share, a slightly different tone); the tile's centre, origin + (local X - local Z) / 2, is on the
// wall line both ways. Used only when an outside wall runs along one of the object's axes through that centre; else the origin.
// true when an unscaled object turned about y has its centre on an outside wall's line (a door or a window set in its wall);
// c = that centre
bool WallLinePoint(const float (&m)[3][4], float (&c)[3]) {
    const float xx = m[0][0], xz = m[2][0], zx = m[0][2], zz = m[2][2];
    const float lx = ApexMath::Sqrt(xx * xx + xz * xz), lz = ApexMath::Sqrt(zx * zx + zz * zz);
    if (!(lx > 0.9f && lx < 1.1f && lz > 0.9f && lz < 1.1f) || ApexMath::Fabs(m[1][0]) + ApexMath::Fabs(m[1][2]) > 0.05f) return false; // turned about y only, unscaled
    c[0] = m[0][3] + 0.5f * (xx - zx);
    c[1] = m[1][3];
    c[2] = m[2][3] + 0.5f * (xz - zz);
    return LevelLightShare::OnWallLine(c, xx / lx, xz / lx, 0.15f) || LevelLightShare::OnWallLine(c, zx / lz, zz / lz, 0.15f);
}

// true when the point was moved onto an outside wall's line (the object is set in that wall: a window or a door)
bool ObjectLampPoint(const float (&m)[3][4], float (&p)[3]) {
    p[0] = m[0][3];
    p[1] = m[1][3];
    p[2] = m[2][3];
    if (!g_windowOutdoor.load(std::memory_order_relaxed)) return false;
    float c[3];
    if (!WallLinePoint(m, c)) return false;
    p[0] = c[0];
    p[2] = c[2];
    return true;
}

// An outdoor object's lamp pick from its world matrix: the point (moved onto its wall's line for a window), the lamps and
// their rows, the ground share, the highest lamp head and the ground pool's height gate. share, top and pool start at
// DrawObjectLamp's values (no lamp: 1, none, 1).
int ObjPickLamps(const float (&at)[3], float nearSkip, bool reach, float (*lamps)[4], float& share, float& top, float& pool) {
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    share = 1.0f, top = -1e9f, pool = 1.0f;
    const int n = PickObjectLamps(at[0], at[1], at[2], lamps, share, nearSkip, lamps + 1 + 2 * N, &top, reach ? lamps + 1 + 4 * N : nullptr, true);
    // The atlas represents light on the lot ground. Upper cornice pieces
    // must not acquire different pools from their nearest lamp-head lists.
    // Direct pixel lamps remain responsible for those elevated surfaces.
    if (const LotRect* lot = FindLotAt(at[0], at[2])) pool = GroundShadow::GroundPoolHeightGate(at[1], lot->ty);
    return n;
}
// (development builds, draw_light_cache; per-draw-light-cache.md) ObjPickLamps' answers by draw: an outdoor object's world
// matrix (the VS world triple) and the law. The shaders and textures are not in the key: nothing kept here reads them. Valid
// while the lamp list (g_lampMemoGen), the walls, slabs and switches the lamp test reads (LampVisibilityState) and the lots
// (g_lotRectsGen) are the same; a camera pan moves none of them. NoteGate still runs every draw (it keeps a gate's fence
// gap closed). Not used where the pick memo is not (turned off after a difference, F8 records, a capture). 512 entries,
// direct-mapped, made at the first use.
constexpr unsigned kObjMemoRows = 1 + 4 * ShaderPatches::kObjectPixelLamps + 2;
constexpr unsigned kObjMemoKey = 13;
struct ObjDrawMemo {
    uint32_t gen = 0; // 0 = empty
    uint64_t state = 0;
    uint32_t lotGen = 0;
    uint32_t key[kObjMemoKey] = {};
    bool inWall = false;
    int nLamps = 0;
    float at[3] = {}, share = 0.0f, top = 0.0f, pool = 0.0f;
    float lamps[kObjMemoRows][4] = {};
};
std::vector<ObjDrawMemo> g_objMemo;
uint32_t g_objMemoHits = 0, g_objMemoMisses = 0, g_objMemoBypass = 0, g_objMemoChecks = 0, g_objMemoDiffs = 0;
ObjDrawMemo* ObjDrawMemoFor(const float (&m)[3][4], bool reach, bool& hit) {
    hit = false;
    if (!DevSwitches::DrawLightCache()) return nullptr;
    if (g_pickMemoOff || LevelLightShare::VisibilityDiagArmed() || LightProbe::Capturing()) {
        g_objMemoBypass++;
        return nullptr;
    }
    uint32_t key[kObjMemoKey];
    static_assert(sizeof m == 12 * sizeof(uint32_t));
    std::memcpy(key, m, sizeof m);
    key[12] = (reach ? 1u : 0u) | (g_windowOutdoor.load(std::memory_order_relaxed) ? 2u : 0u);
    uint32_t h = 2166136261u;
    for (uint32_t v : key) h = (h ^ v) * 16777619u;
    if (g_objMemo.empty()) g_objMemo.resize(512);
    ObjDrawMemo& e = g_objMemo[(h * 2654435761u) >> 23]; // top 9 bits
    const uint64_t state = LevelLightShare::LampVisibilityState();
    hit = e.gen == g_lampMemoGen && e.state == state && e.lotGen == g_lotRectsGen && std::memcmp(e.key, key, sizeof key) == 0;
    if (!hit) e.gen = 0, e.state = state, e.lotGen = g_lotRectsGen, std::memcpy(e.key, key, sizeof key); // (filled by ObjDrawMemoKeep)
    return &e;
}
void ObjDrawMemoKeep(ObjDrawMemo& e, bool inWall, const float (&at)[3], int n, const float (*lamps)[4], float share, float top, float pool) {
    e.gen = g_lampMemoGen, e.inWall = inWall, e.nLamps = n, e.share = share, e.top = top, e.pool = pool;
    std::memcpy(e.at, at, sizeof e.at);
    std::memcpy(e.lamps, lamps, sizeof e.lamps);
}
// (draw_light_cache_check) the kept answer against one computed now from the same defaults; false (counted, the first logged)
// when any bit differs: the draw then computes its own
bool ObjDrawMemoSame(const ObjDrawMemo& e, const float (&m)[3][4], bool reach, const float (*defaults)[4]) {
    g_objMemoChecks++;
    float lamps[kObjMemoRows][4], at[3], share, top, pool;
    std::memcpy(lamps, defaults, sizeof lamps);
    const bool inWall = ObjectLampPoint(m, at);
    const uint32_t leftOut0 = g_objLampsLeftOut, dimmed0 = g_objLampsDimmed;
    const int n = ObjPickLamps(at, inWall ? kWindowWallSkip : 0.2f, reach, lamps, share, top, pool);
    g_objLampsLeftOut = leftOut0, g_objLampsDimmed = dimmed0; // (counted by the draw)
    const bool same = inWall == e.inWall && n == e.nLamps && std::memcmp(at, e.at, sizeof at) == 0 && FloatBits(share) == FloatBits(e.share) &&
                      FloatBits(top) == FloatBits(e.top) && FloatBits(pool) == FloatBits(e.pool) && std::memcmp(lamps, e.lamps, sizeof lamps) == 0;
    if (!same && g_objMemoDiffs++ == 0)
        LOG_WARNING(std::format("[LotLightBridge] Object draw cache: a kept answer differs at ({:.2f} {:.2f} {:.2f}): {} lamps kept, {} now; share {} / {}, top {} / {}, pool {} / {}",
                                at[0], at[1], at[2], e.nLamps, n, e.share, share, e.top, top, e.pool, pool));
    return same;
}
template <typename DrawFn> bool DrawObjectLamp(IDirect3DDevice9* dev, DrawFn draw) {
    // rig modes 2 (outdoors) and 1 (roofless fenced areas) both draw with the exterior technique (rig report 25/09)
    const int rigMode = RigMode();
    if (!g_objPixel.load(std::memory_order_relaxed) || (rigMode != 2 && rigMode != 1)) return false;
    FixLaps laps;
    // (12/10, one daytime curve; a red garden post by day: salmon columns and window frames) No full-daylight gate any more:
    // by day the game's rig lamps (and Apex's rig boost, ObjectLightBridge BoostRec) lit outdoor objects at full night
    // strength. The pass runs at every level: the per-pixel lamps replace the rig at strength x LampDay(night), and a draw
    // that places none keeps the rig scaled by LampDay(night) for that draw (below).
    const float night = g_night.load(std::memory_order_relaxed);
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas) return false;
    PatchedPs* chosen = &PatchedFor(dev, g_objLampPs, "Outdoor object (ground light)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchObjectLampPs(t, pp.obj); });
    if (!chosen->ps) return false;
    const bool pixelLamps = g_objPixelLamps.load(std::memory_order_relaxed);
    // realistic reach (12/10): the copy with the outdoor walls' law, made only from a shader the first law takes; refused
    // (no room for its 2 rows), the first law stays (g_reachLawRefused)
    bool reachRefused = false;
    if (pixelLamps && LevelLightShare::RealisticReachActive()) {
        PatchedPs& r = PatchedFor(
            dev, g_objLampPsReach, "Outdoor object (realistic reach)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchObjectLampPs(t, pp.obj, true); }, true);
        if (r.ps) chosen = &r;
        else reachRefused = true, g_reachLawRefused++;
    }
    PatchedPs& p = *chosen;
    const bool reach = p.obj.reachConst != 0;
    IDirect3DVertexShader9* vs = ObjectVsFor(dev, g_curVs);
    if (!vs) return false;
    laps.Lap(kObjSetup);
    float s[4] = {TerrainLightingPolicy::SurfaceLampGain(g_night.load(std::memory_order_relaxed),
                       g_objPixelStrength.load(std::memory_order_relaxed)), 0, 0, 0};
    float groundShare = 1.0f; // the share of the nearby lamps' light no wall blocks (below)
    float lampTop = -1e9f, originY = 0.0f; // the highest lamp head around and the object's origin (the ground gate, below)
    float poolGate = 1.0f;
    // Per-pixel lamps ("Counters" request): the same world lamps for every piece, chosen by the object's position (the
    // VS world triple's translation), so neighbouring pieces of a modular object get the same lamps.
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    // rows from cS: the parameters, N x (pos, 1/R^2) (colour, spill), N x the two cones, then with reach the 2 rows of r0^2
    // (ShaderPatches::ObjectLampPatch::reachConst = coneConst + 2N): one upload
    constexpr unsigned kLampRows = 1 + 4 * N;
    const unsigned rows = kLampRows + (reach ? 2u : 0u);
    float lamps[kLampRows + 2][4] = {};
    static_assert(3 + kLampRows + 2 <= PsConstRun::kRows); // (the atlas, strength and lamp rows: one run)
    bool zeroRig = false;
    float oldRig[3][4] = {}, oldVl[4][4] = {};
    const float noRig[4][4] = {};
    const int vl = g_curVsInfo->patched.vertexLight, wk = g_curVsInfo->patched.worldK; // ObjectVsFor succeeded: an object entry
    int nLamps = 0;
    lamps[0][3] = 1e-4f;
    for (unsigned k = 0; k < N; k++) lamps[1 + 2 * k][0] = lamps[1 + 2 * k][2] = 1e6f; // unused slot: far away, colour 0
    for (unsigned k = 0; k < N; ++k) {
        lamps[2 + 2 * k][3] = 1.0f;
        lamps[1 + 2 * N + 2 * k][3] = 1.0f;
        lamps[2 + 2 * N + 2 * k][3] = 1.0f;
    }
    if (pixelLamps) {
        float m[3][4];
        if (wk >= 0 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(wk), &m[0][0], 3))) {
            // Windows take outdoor light: a window or door sits in its wall with its origin up to half a tile from the wall
            // line (turned the other way, inside the house), so its own wall must not block every lamp in front of it
            // (F7 capture, 06/10: the turned window's frame got 0 of 19 lamps and no ground light). Off: the 0.2 m as before.
            // only an object set in its wall (ObjectLampPoint moved it onto the wall line) passes a wall within kWindowWallSkip;
            // loose objects keep 0.2 m, so a wall 0.4 m behind an armchair still blocks the next room's lamp (F7 capture, 07/10)
            // (development builds, draw_light_cache) the same matrix's answers, kept (ObjDrawMemoFor); lamps holds the defaults here
            static_assert(sizeof lamps == sizeof ObjDrawMemo::lamps);
            bool hit = false;
            ObjDrawMemo* const memo = ObjDrawMemoFor(m, reach, hit);
            if (hit && DevSwitches::DrawLightCacheCheck() && !ObjDrawMemoSame(*memo, m, reach, lamps)) hit = false;
            float at[3];
            const bool inWall = hit ? memo->inWall : ObjectLampPoint(m, at);
            if (hit) std::memcpy(at, memo->at, sizeof at);
            const bool gate = !inWall && NoteGate(m[0][3], m[1][3], m[2][3]);
            const float nearSkip = inWall ? kWindowWallSkip : 0.2f;
            if (hit) {
                g_objMemoHits++;
                nLamps = memo->nLamps;
                std::memcpy(lamps, memo->lamps, sizeof lamps);
                groundShare = memo->share, lampTop = memo->top, poolGate = memo->pool;
            } else {
                nLamps = ObjPickLamps(at, nearSkip, reach, lamps, groundShare, lampTop, poolGate);
                if (memo) g_objMemoMisses++, ObjDrawMemoKeep(*memo, inWall, at, nLamps, lamps, groundShare, lampTop, poolGate);
            }
            originY = at[1];
            // the rig goes: its 3 pixel lamps (PS c5..c7 = 0 below, diffuse and specular) and its 4 vertex lights (the VS
            // colour constants = 0; Phong's ambient term in COLOR0 stays)
            lamps[0][1] = TerrainLightingPolicy::SurfaceLampGain(g_night.load(std::memory_order_relaxed),
                              g_objPixelLampStrength.load(std::memory_order_relaxed));
            // Architectural objects share the walls' lamp scale. Only an object
            // occupying a fence gap keeps the fence scale, preserving gate continuity.
            if (reach)
                lamps[0][1] = TerrainLightingPolicy::ReachLampScale(NativeWallScale(), night, g_wallEnabled.load(std::memory_order_relaxed),
                                                                    gate ? 1.0f : g_wallGain.load(std::memory_order_relaxed),
                                                                    g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit);
            zeroRig = true;
            lamps[0][0] = 1.0f; // no directionless ground light on vertical faces
        }
    }
    laps.Lap(kObjPick);
    // A household photo lights its Sim with the rig alone, far from any lamp: zeroing it halved blond hair (the draws on the
    // object rig shaders). A reflection with lamps near keeps the per-pixel lamps.
    if (zeroRig && nLamps == 0 && g_offScreenTarget) return false;
    // (12/10, F7 18-38-41: a window frame on story 2 stands 2.5 m above the only lamp head around, a red post's; how much of
    // its red came through this term rather than the per-pixel lamps is UNVERIFIED) The ground light (the atlas) is the
    // light lying on the ground, at no height: an object standing above every lamp head around takes none of it, fading over
    // the first 1.5 m above the highest head (lamp heads, not lanterns: game data), the rule fences follow (DrawInstanced).
    // Objects on the ground, below the heads, keep it all; with no lamp near it stays. Only with the per-pixel lamps (they
    // find lampTop).
    const float gate = lampTop > -1e8f ? std::clamp(1.0f - (originY - lampTop) / 1.5f, 0.0f, 1.0f) : 1.0f;
    if (gate < 1.0f) g_objGroundGated++;
    s[0] *= groundShare * gate * poolGate;
    const float rigDayScale = TerrainLightingPolicy::LampDay(night);
    const bool rigDay = !zeroRig && rigDayScale < 1.0f && (p.obj.rigLamps || vl >= 0); // the kept rig, scaled for this draw
    if (rigDay) g_objRigDayScaled++;
    if (LightProbe::Capturing()) {
        g_objDrawInfo = DescribeObjectDraw(dev, p.obj, rigMode, zeroRig, wk, vl, lamps, nLamps);
        if (rigDay) g_objDrawInfo += std::format("\n      no per-pixel lamps placed: the game's rig lamp colours x {:.4f} (daytime curve) for this draw", rigDayScale);
        g_objDrawInfo += std::format("\n      ground light: share not behind buildings {:.2f}, height gate {:.2f} (object origin y {:.2f}, highest lamp head within 15 m {})",
                                     groundShare, gate, originY, lampTop > -1e8f ? std::format("{:.2f}", lampTop) : std::string("none"));
        g_objDrawInfo += std::format("\n      ground pool at the object's height: {:.2f} (direct pixel lamps unchanged)", poolGate);
        g_objDrawInfo += ReachLawText(reach, reachRefused, zeroRig, lamps[0][1], lamps + kLampRows, nLamps);
    }
    if (reach && zeroRig) g_reachObjDraws++; // zeroRig: the lamps were placed (else cS.x = 0 and the sum is not used)
    IDirect3DPixelShader9* originalPs = g_curPs;
    IDirect3DVertexShader9* originalVs = g_curVs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.obj.atlasSampler, atlas, D3DTEXF_NONE);
        PsConstRun consts(dev); // (PatchObjectLampPs: cA, cA + 1 and the rows from cA + 3; cA + 2 is its own def)
        consts.Add(p.obj.atlasConst, c, 1);
        consts.Add(p.obj.strengthConst, s, 1);
        consts.Add(p.obj.lampParamConst, &lamps[0][0], rows);
        consts.Set();
        if (zeroRig && p.obj.rigLamps) {
            dev->GetPixelShaderConstantF(5, &oldRig[0][0], 3);
            SetPsConst(dev, 5, &noRig[0][0], 3);
        }
        if (zeroRig && vl >= 0) {
            dev->GetVertexShaderConstantF(static_cast<UINT>(vl), &oldVl[0][0], 4);
            SetVsConst(dev, static_cast<UINT>(vl), &noRig[0][0], 4);
        }
        // No per-pixel lamps placed (option off, or no world triple): the game's rig stays, its lamp colours (the same PS
        // c5..c7 and VS vertex light colours zeroed above; rgb only) x LampDay(night) for this draw (12/10). The sun is not
        // in these registers (DescribeObjectDraw). Night: x 1, untouched.
        if (rigDay) {
            if (p.obj.rigLamps) {
                dev->GetPixelShaderConstantF(5, &oldRig[0][0], 3);
                float scaled[3][4];
                std::memcpy(scaled, oldRig, sizeof scaled);
                for (auto& r : scaled) r[0] *= rigDayScale, r[1] *= rigDayScale, r[2] *= rigDayScale;
                SetPsConst(dev, 5, &scaled[0][0], 3);
            }
            if (vl >= 0) {
                dev->GetVertexShaderConstantF(static_cast<UINT>(vl), &oldVl[0][0], 4);
                float scaled[4][4];
                std::memcpy(scaled, oldVl, sizeof scaled);
                for (auto& r : scaled) r[0] *= rigDayScale, r[1] *= rigDayScale, r[2] *= rigDayScale;
                SetVsConst(dev, static_cast<UINT>(vl), &scaled[0][0], 4);
            }
        }
        laps.Lap(kObjSets);
        const int64_t driver0 = g_drawCostDriver;
        // (development builds, lazy_shader_restore) the pair the last outdoor object draw left bound, for the same game pair: kept
        const bool lazy = DevSwitches::LazyShaderRestore();
        if (!lazy || !D3D9Hooks::ReuseDeferredShaders(dev, originalPs, originalVs, p.ps, vs, DevSwitches::DrawLightCacheCheck())) {
            SetVs(dev, vs);
            SetPs(dev, p.ps);
        }
        draw();
        if (lazy) D3D9Hooks::DeferShaderRestore(dev, originalPs, originalVs);
        else {
            SetPs(dev, originalPs);
            SetVs(dev, originalVs);
        }
        laps.Lap(kObjDraw, g_drawCostDriver - driver0);
        if ((zeroRig || rigDay) && vl >= 0) SetVsConst(dev, static_cast<UINT>(vl), &oldVl[0][0], 4);
        if ((zeroRig || rigDay) && p.obj.rigLamps) SetPsConst(dev, 5, &oldRig[0][0], 3);
        consts.Restore();
    }
    laps.Lap(kObjRestore);
    g_objDrawInfo.clear();
    g_inOwnCall = false;
    ApexUtil::CountOne(g_objLampDrawn);
    return true;
}

// ---- Walls in the directional maps (development builds, basis_wall_filter) ----
// The draw's directional maps name their story (LevelLightShare::WallMaskFor); its wall mask is kept here as a 64 x 64
// texture (managed pool), uploaded again when the story's walls change, and bound at the patch's mask sampler (point, clamp)
// for the wall-aware copy of the shader (ShaderPatches::PatchBasisSmooth wallMask). No mask known: the plain copy draws.
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_basisSmoothWallPs, g_basisRoomWallPs, g_basisSmoothFillPs;
struct WallMaskTex {
    IDirect3DTexture9* tex = nullptr;
    uint32_t gen = 0;
};
std::unordered_map<uintptr_t, WallMaskTex> g_wallMaskTex; // by the directional map's D3D texture
IDirect3DDevice9* g_wallMaskDev = nullptr;
std::atomic<long> g_wallMaskDraws{0};
// (development builds, stair_room_fill) the story's ambient per tile (LevelLightShare::AmbientMapFor), 64 x 64 A32B32G32R32F in the
// managed pool by the directional map's texture, written again when the rooms' ambients change; point-sampled
struct AmbMapTex {
    IDirect3DTexture9* tex = nullptr;
    uint64_t sig = 0;
};
std::unordered_map<uintptr_t, AmbMapTex> g_ambMapTex;
std::atomic<long> g_ambFillDraws{0};
// (render thread, DrawIndoorObject) the indoor objects' story mask for one directional map and frame
struct IndoorMaskMemo {
    IDirect3DTexture9* basis = nullptr;
    uint32_t frame = 0;
    uintptr_t key = 0;
    IDirect3DTexture9* mask = nullptr;
};
IndoorMaskMemo g_indoorMask;
void ReleaseWallMasks() {
    g_indoorMask = {}; // (its mask is one of these)
    for (auto& [k, m] : g_wallMaskTex)
        if (m.tex) m.tex->Release();
    g_wallMaskTex.clear();
    for (auto& [k, m] : g_ambMapTex)
        if (m.tex) m.tex->Release();
    g_ambMapTex.clear();
}
// The mask texture kept for `key` (a directional map or a floor map), filled by fetch(knownGen, gen, px) when its story's
// walls changed; nullptr when fetch knows no story for it
template <typename Fetch> IDirect3DTexture9* WallMaskTextureFor(IDirect3DDevice9* dev, uintptr_t key, Fetch fetch) {
    if (dev != g_wallMaskDev) {
        ReleaseWallMasks();
        g_wallMaskDev = dev;
    }
    if (g_wallMaskTex.size() > 256) ReleaseWallMasks();
    static uint8_t px[64 * 64 * 4];
    uint32_t gen = 0;
    const auto found = g_wallMaskTex.find(key);
    if (!fetch(found != g_wallMaskTex.end() && found->second.tex ? found->second.gen : 0, gen, px)) return nullptr; // (no entry for a texture with no story)
    WallMaskTex& m = found != g_wallMaskTex.end() ? found->second : g_wallMaskTex[key];
    if (!m.tex) {
        if (FAILED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &m.tex, nullptr)) || !m.tex) return nullptr;
        m.gen = 0;
    }
    if (gen != m.gen) {
        D3DLOCKED_RECT lock{};
        if (FAILED(m.tex->LockRect(0, &lock, nullptr, 0)) || !lock.pBits) return nullptr;
        for (int y = 0; y < 64; y++) std::memcpy(static_cast<BYTE*>(lock.pBits) + y * lock.Pitch, px + y * 64 * 4, 64 * 4);
        m.tex->UnlockRect(0);
        m.gen = gen;
    }
    return m.tex;
}
// the story's wall mask for its directional map `key` (a D3D texture), nullptr when not known
IDirect3DTexture9* WallMaskTextureOf(IDirect3DDevice9* dev, uintptr_t key) {
    if (!DevSwitches::BasisWallFilter() || !key) return nullptr;
    return WallMaskTextureFor(dev, key, [key](uint32_t known, uint32_t& gen, uint8_t* px) { return LevelLightShare::WallMaskFor(key, known, gen, px); });
}
IDirect3DTexture9* WallMaskTexture(IDirect3DDevice9* dev, DWORD basisSampler) {
    if (!DevSwitches::BasisWallFilter()) return nullptr;
    IDirect3DBaseTexture9* b = nullptr;
    if (FAILED(D3D9Hooks::GetBoundTexture(dev, basisSampler, &b)) || !b) return nullptr;
    const uintptr_t key = reinterpret_cast<uintptr_t>(b);
    b->Release();
    return WallMaskTextureOf(dev, key);
}
// (Smooth light maps' floor read) the story's wall mask for the floor map `map` of size (w, h), and the read's constant: (1 /
// texels per tile, the first texel column of the split tiles, 1 = on, 1 / 64); nullptr when its story or layout is not known
bool MapSize(IDirect3DBaseTexture9* t, float out[4]); // below
IDirect3DTexture9* FloorWallMaskTexture(IDirect3DDevice9* dev, IDirect3DBaseTexture9* map, const float size[4], float k[4]) {
    if (!DevSwitches::BasisWallFilter() || !map) return nullptr;
    const uintptr_t key = reinterpret_cast<uintptr_t>(RtOutdoorLamps::GameMapOf(map)); // (a relit copy: its game map's story)
    // (a sharper floor copy is read at its own size: the layout is the game map's, its texel units scaled by the ratio)
    float game[4];
    const float* g = MapSize(map, game) ? game : size;
    const float s = g[0] > 0.0f ? size[0] / g[0] : 1.0f;
    float perTile = 0.0f, split = 0.0f;
    IDirect3DTexture9* tex = WallMaskTextureFor(dev, key, [&](uint32_t known, uint32_t& gen, uint8_t* px) {
        return LevelLightShare::FloorWallMaskFor(key, static_cast<int>(g[0]), static_cast<int>(g[1]), known, gen, px, perTile, split);
    });
    if (!tex) return nullptr;
    k[0] = 1.0f / (perTile * s), k[1] = split * s, k[2] = 1.0f, k[3] = 1.0f / 64.0f;
    return tex;
}
// Binds the mask at `sampler` (point filter, clamp, linear read: no sRGB decode) for one draw and puts the stage back after it.
// (draw cost) As SamplerBind: only the states that differ are set and put back (a state not read is set and put back as before)
struct WallMaskBind {
    static constexpr int kCount = 6;
    IDirect3DDevice9* dev;
    DWORD s;
    IDirect3DBaseTexture9* old = nullptr;
    DWORD st[kCount] = {};
    uint8_t changed = 0; // bit i: kStates[i] was set
    static constexpr D3DSAMPLERSTATETYPE kStates[kCount] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_SRGBTEXTURE};
    WallMaskBind(IDirect3DDevice9* d, DWORD sampler, IDirect3DTexture9* mask) : dev(d), s(sampler) {
        D3D9Hooks::GetBoundTexture(dev, s, &old);
        for (int i = 0; i < kCount; i++)
            if (FAILED(dev->GetSamplerState(s, kStates[i], &st[i]))) changed |= static_cast<uint8_t>(1u << i);
        const DWORD want[kCount] = {D3DTEXF_POINT, D3DTEXF_POINT, D3DTEXF_NONE, D3DTADDRESS_CLAMP, D3DTADDRESS_CLAMP, FALSE};
        SetTex(dev, s, mask);
        for (int i = 0; i < kCount; i++)
            if ((changed & (1u << i)) || st[i] != want[i]) {
                dev->SetSamplerState(s, kStates[i], want[i]);
                changed |= static_cast<uint8_t>(1u << i);
            }
    }
    ~WallMaskBind() {
        SetTex(dev, s, old);
        if (old) old->Release();
        for (int i = 0; i < kCount; i++)
            if (changed & (1u << i)) dev->SetSamplerState(s, kStates[i], st[i]);
    }
};

// (arch_ambient) The neighbour's reflection cube for one draw of an arch copy (ShaderPatches::RoomMapPatch nbCubeSampler), filtered as
// the room's own cube is (a mip chain, read linear): with none, the room's own, whose difference is 0. Only states that differ change
struct NbCubeBind {
    static constexpr int kCount = 10;
    static constexpr D3DSAMPLERSTATETYPE kStates[kCount] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_ADDRESSW, D3DSAMP_SRGBTEXTURE, D3DSAMP_MIPMAPLODBIAS, D3DSAMP_MAXMIPLEVEL, D3DSAMP_MAXANISOTROPY};
    IDirect3DDevice9* dev;
    DWORD s;
    IDirect3DBaseTexture9* old = nullptr;
    DWORD st[kCount] = {}, want[kCount] = {};
    NbCubeBind(IDirect3DDevice9* d, const ShaderPatches::RoomMapPatch& p, IDirect3DBaseTexture9* cube) : dev(d), s(static_cast<DWORD>(p.nbCubeSampler)) {
        D3D9Hooks::GetBoundTexture(dev, s, &old);
        SetTex(dev, s, cube ? cube : D3D9Hooks::BoundTexture(dev, static_cast<DWORD>(p.cubeSampler)));
        for (int i = 0; i < kCount; i++) {
            dev->GetSamplerState(s, kStates[i], &st[i]);
            dev->GetSamplerState(static_cast<DWORD>(p.cubeSampler), kStates[i], &want[i]);
            if (want[i] != st[i]) dev->SetSamplerState(s, kStates[i], want[i]);
        }
    }
    ~NbCubeBind() {
        SetTex(dev, s, old);
        if (old) old->Release();
        for (int i = 0; i < kCount; i++)
            if (want[i] != st[i]) dev->SetSamplerState(s, kStates[i], st[i]);
    }
};

bool MapSize(IDirect3DBaseTexture9* t, float out[4]); // below
// (2.17.1) The constants and the story's wall mask of a copy with a floor map's read off the walls (PatchRoomMapReadWalls)
// for one draw, put back at its end. ok = false: the floor map's size is not known and the copy cannot draw. A map with no
// known story or another layout draws with the read off (maskConst.z = 0: the game's read).
std::atomic<long> g_roomReadOn{0}, g_roomReadOff{0};
struct RoomReadBind {
    IDirect3DDevice9* dev;
    const ShaderPatches::RoomReadWallsPatch& p;
    float old[3][4] = {};
    std::optional<WallMaskBind> mask;
    bool ok = false;
    RoomReadBind(IDirect3DDevice9* d, const ShaderPatches::RoomReadWallsPatch& pp) : dev(d), p(pp) {
        if (p.maskSampler < 0 || p.sampler < 0) return;
        IDirect3DBaseTexture9* const map = D3D9Hooks::BoundTexture(dev, static_cast<DWORD>(p.sampler));
        float c[3][4] = {};
        if (!MapSize(map, c[0])) return;
        IDirect3DTexture9* const tex = FloorWallMaskTexture(dev, map, c[0], c[1]);
        if (!tex) c[1][0] = 0.25f, c[1][1] = c[0][0], c[1][2] = 0.0f, c[1][3] = 1.0f / 64.0f;
        const float n = 1.0f / c[1][0];
        c[2][0] = n, c[2][1] = n - 0.5f, c[2][2] = 0.5f, c[2][3] = 0.0f;
        dev->GetPixelShaderConstantF(p.sizeConst, &old[0][0], 3); // (sizeConst, maskConst and tileConst follow each other)
        SetPsConst(dev, p.sizeConst, &c[0][0], 3);
        if (tex) mask.emplace(dev, static_cast<DWORD>(p.maskSampler), tex);
        ApexUtil::CountOne(tex ? g_roomReadOn : g_roomReadOff);
        ok = true;
    }
    ~RoomReadBind() {
        if (!ok) return;
        mask.reset();
        SetPsConst(dev, p.sizeConst, &old[0][0], 3);
    }
};

IDirect3DTexture9* AmbientMapTextureFor(IDirect3DDevice9* dev, uintptr_t key) {
    if (!DevSwitches::StairRoomFill() || dev != g_wallMaskDev || !key) return nullptr; // (WallMaskTexture set the device for this draw)
    if (g_ambMapTex.size() > 256) {
        for (auto& [k, m] : g_ambMapTex)
            if (m.tex) m.tex->Release();
        g_ambMapTex.clear();
    }
    AmbMapTex& m = g_ambMapTex[key];
    static float rgba[64 * 64 * 4];
    uint64_t sig = 0;
    if (!LevelLightShare::AmbientMapFor(key, m.tex ? m.sig : 0, sig, rgba)) return nullptr;
    if (!m.tex) {
        if (FAILED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_MANAGED, &m.tex, nullptr)) || !m.tex) return nullptr;
        m.sig = 0;
    }
    if (sig != m.sig) {
        D3DLOCKED_RECT lock{};
        if (FAILED(m.tex->LockRect(0, &lock, nullptr, 0)) || !lock.pBits) return nullptr;
        for (int y = 0; y < 64; y++) { // A32B32G32R32F: r, g, b, a floats in memory
            float* row = reinterpret_cast<float*>(static_cast<BYTE*>(lock.pBits) + y * lock.Pitch);
            std::memcpy(row, rgba + y * 64 * 4, 64 * 4 * sizeof(float));
        }
        m.tex->UnlockRect(0);
        m.sig = sig;
    }
    return m.tex;
}
IDirect3DTexture9* AmbientMapTexture(IDirect3DDevice9* dev, DWORD basisSampler) {
    IDirect3DBaseTexture9* b = nullptr;
    if (FAILED(D3D9Hooks::GetBoundTexture(dev, basisSampler, &b)) || !b) return nullptr;
    const uintptr_t key = reinterpret_cast<uintptr_t>(b);
    b->Release();
    return AmbientMapTextureFor(dev, key);
}
// ---- Windows take outdoor light (experimental, "janelasLuzDeFora", off by default). F7 capture (06/10):
// a window's origin is the centre of the tile in front of it, half a metre from its wall; turned the other way, the origin
// is inside the room, and the window's sash and glass part gets a room-mode rig (RigTracker mode 0) and is drawn by a
// basis-reading object shader (VS class 10 with a basis PS: VS 1E93EFA8 / PS 8B83B1A0 in that capture; Apex drew it as
// the game does, with the Rooms at Night furniture constants, "mod draw (another fix)"). Its faces turned out of the house
// read the room's directional maps towards the outside, which hold no light: pure black at night, while the inner side
// looked lit, so the window looked inverted. ShaderPatches::PatchWindowOutdoor keeps the game's light and lets the faces
// that look out of the house plan (the basis maps' alpha read half a tile out along the normal) take the outdoor terms of
// the outdoor-object patch: the ground atlas and the per-pixel lamps around the window, at the same strengths, never
// darker than the game. By day those outdoor terms take the daytime curve (TerrainLightingPolicy::LampDay). The frame of the same window (an outdoor rig, mode 2)
// lost every lamp to its own wall; DrawObjectLamp passes a wall within kWindowWallSkip while the option is on. ----
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_windowPs, g_windowPsReach, g_windowWallPs, g_windowWallPsReach;
std::atomic<int> g_windowDrawn{0}, g_windowRefused{0};
std::atomic<long> g_windowWallDraws{0};
bool MapSize(IDirect3DBaseTexture9* t, float out[4]); // below

template <typename DrawFn> bool DrawWindowOutdoor(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_windowOutdoor.load(std::memory_order_relaxed) || !g_objPixel.load(std::memory_order_relaxed) || !g_curVsInfo || RigMode() != 0) return false;
    // (12/10, one daytime curve) runs at every level; its outdoor terms take x LampDay(night)
    const float night = g_night.load(std::memory_order_relaxed);
    float atlasMap[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(atlasMap);
    if (!atlas) return false;
    // (basis_wall_filter, 2.17.1) the copy whose 4 directional reads keep off the walls (BasisSmoothOptions::smooth = false):
    // the game's bilinear read took the texel beyond a wall into a face against it (an F7 capture: a kitchen counter along the
    // wall of a room lit red, the red on its back half metre). No mask known for the draw's story, or no room for it: the plain copy.
    const auto window = [](bool reach, bool walls) {
        return [reach, walls](std::vector<DWORD>& t, PatchedPs& pp) {
            // Rooms at Night's blue tint on the cube, as the game's draw of this part gets it (OnDrawFurniture), when the shader has it
            if (!ShaderPatches::PatchCubeTint(t, pp.cubeTint)) pp.cubeTint = -1;
            if (!ShaderPatches::PatchWindowOutdoor(t, pp.window, reach)) return false;
            if (!walls) return true;
            if (!ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.wallMask = true, .smooth = false})) return false;
            // (2.17.1) its floor map read through the uv's zw too (a counter top's back strip took the next room's floor light)
            if (!ShaderPatches::PatchRoomMapReadWalls(t, pp.roomRead, -1)) pp.roomRead = {};
            return true;
        };
    };
    IDirect3DTexture9* wallMask = nullptr;
    PatchedPs* chosen = nullptr;
    if (DevSwitches::BasisWallFilter()) {
        PatchedPs& w = PatchedFor(dev, g_windowWallPs, "Window (outdoor light, walls)", window(false, true), true);
        if (w.ps && w.smooth.maskSampler >= 0 && (wallMask = WallMaskTexture(dev, w.smooth.sizeSampler)) != nullptr) chosen = &w;
    }
    if (!chosen) chosen = &PatchedFor(dev, g_windowPs, "Window (outdoor light)", window(false, false));
    if (!chosen->ps) return false;
    // realistic reach (12/10): the copy with the outdoor walls' law, made only from a shader the first law takes; refused
    // (no room for its 2 rows), the first law stays (g_reachLawRefused)
    bool reachRefused = false;
    if (g_objPixelLamps.load(std::memory_order_relaxed) && LevelLightShare::RealisticReachActive()) {
        PatchedPs* r = wallMask ? &PatchedFor(dev, g_windowWallPsReach, "Window (outdoor light, realistic reach, walls)", window(true, true), true) : nullptr;
        if (r && (!r->ps || r->smooth.maskSampler < 0)) r = nullptr;
        if (!r) r = &PatchedFor(dev, g_windowPsReach, "Window (outdoor light, realistic reach)", window(true, false), true);
        if (r->ps) chosen = r;
        else reachRefused = true, g_reachLawRefused++;
    }
    // a walls copy needs the sizes of the maps it reads (never unset constants): when one is not known, the copy without the
    // walls draws (the window keeps its outdoor light)
    float basisSize[4] = {};
    if (chosen->smooth.maskSampler >= 0) {
        bool sized = wallMask && MapSize(D3D9Hooks::BoundTexture(dev, chosen->smooth.sizeSampler), basisSize);
        if (sized && chosen->roomRead.maskSampler >= 0) {
            float floorSize[4];
            sized = MapSize(D3D9Hooks::BoundTexture(dev, static_cast<DWORD>(chosen->roomRead.sampler)), floorSize);
        }
        if (!sized) {
            const bool wantReach = chosen->window.reachConst != 0;
            PatchedPs* plain = wantReach ? &PatchedFor(dev, g_windowPsReach, "Window (outdoor light, realistic reach)", window(true, false), true) : nullptr;
            if (!plain || !plain->ps) plain = &PatchedFor(dev, g_windowPs, "Window (outdoor light)", window(false, false));
            if (!plain->ps) return false;
            chosen = plain;
        }
    }
    if (chosen->smooth.maskSampler < 0) wallMask = nullptr; // (a copy without the walls)
    PatchedPs& p = *chosen;
    const bool reach = p.window.reachConst != 0;
    IDirect3DVertexShader9* vs = ObjectVsFor(dev, g_curVs);
    if (!vs) return false;
    VsInfo& vi = *g_curVsInfo;
    const int wk = vi.patched.worldK;
    // how the vertex shader makes the basis uv from the world position (rows x scale), looked up once per semantic
    const int sem = (p.window.uvUsage << 4) | p.window.uvIndex;
    if (vi.winSem != sem) {
        vi.winSem = sem;
        UINT size = 0;
        std::vector<DWORD> code;
        if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536 && size % 4 == 0) {
            code.resize(size / 4);
            if (FAILED(g_curVs->GetFunction(code.data(), &size))) code.clear();
        }
        vi.winRowsOk = ShaderPatches::WorldUvRows(code, p.window.uvUsage, p.window.uvIndex, wk, vi.winRows);
        LOG_INFO(std::format("[LotLightBridge] Window (outdoor light): vertex shader {:08X} basis uv rows {}", reinterpret_cast<uintptr_t>(g_curVs),
                             vi.winRowsOk ? std::format("c{} / c{}", vi.winRows.row[0], vi.winRows.row[1]) : std::string("not found, the game draws it")));
    }
    if (!vi.winRowsOk) {
        g_windowRefused.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    // plan rows: d x (du/dx, du/dz) and d x (dv/dx, dv/dz) of the basis uv (the game's: 1/64 per metre along the lot axes)
    float plan[2][4] = {};
    for (int k = 0; k < 2; k++) {
        float row[4] = {}, sc[4] = {1, 1, 1, 1};
        if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(vi.winRows.row[k]), row, 1))) return false;
        if (vi.winRows.scale[k] >= 0 && FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(vi.winRows.scale[k]), sc, 1))) return false;
        const float s = vi.winRows.scale[k] >= 0 ? sc[vi.winRows.scaleComp[k] & 3] : 1.0f;
        const float ux = row[0] * s, uz = row[2] * s, len = ApexMath::Sqrt(ux * ux + uz * uz);
        if (!ApexMath::IsFinite(len) || len < 1.0f / 4096.0f || len > 1.0f) return false; // not a map over metres
        plan[k][0] = ux * kWindowPlanReach;
        plan[k][1] = uz * kWindowPlanReach;
    }
    // the same strengths and lamps as an outdoor object at this position (DrawObjectLamp)
    constexpr unsigned N = ShaderPatches::kObjectPixelLamps;
    float lamps[1 + 2 * N][4] = {};
    float reachRows[2][4] = {}, oldReach[2][4] = {}; // reach: r0^2 of the 8 lamps (WindowOutdoorPatch::reachConst = planConst + 2)
    lamps[0][3] = 1e-4f;
    for (unsigned k = 0; k < N; k++) lamps[1 + 2 * k][0] = lamps[1 + 2 * k][2] = 1e6f; // unused slot: far away, colour 0
    float groundShare = 1.0f, gate = 1.0f;
    int nLamps = 0;
    bool placed = false; // the lamps were placed (else the lamp strength stays 0)
    float m[3][4] = {};
    if (g_objPixelLamps.load(std::memory_order_relaxed) && wk >= 0 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(wk), &m[0][0], 3))) {
        placed = true;
        float at[3], lampTop = -1e9f;
        ObjectLampPoint(m, at);
        nLamps = PickObjectLamps(at[0], at[1], at[2], lamps, groundShare, kWindowWallSkip, nullptr, &lampTop, reach ? reachRows : nullptr);
        lamps[0][1] = TerrainLightingPolicy::SurfaceLampGain(night, g_objPixelLampStrength.load(std::memory_order_relaxed));
        // reach: the outdoor walls' scale, the slider a trim over its default (as DrawObjectLamp)
        if (reach)
            lamps[0][1] = TerrainLightingPolicy::ReachLampScale(NativeWallScale(), night, g_wallEnabled.load(std::memory_order_relaxed), g_wallGain.load(std::memory_order_relaxed),
                                                                g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit);
        // the ground gate of DrawObjectLamp (12/10): the sash's ground term (atlas x (0.5 + 0.5 N.y) on every face,
        // PatchWindowOutdoor) takes no height into account, so a window above every lamp head around takes none of the pool
        if (lampTop > -1e8f) gate = std::clamp(1.0f - (at[1] - lampTop) / 1.5f, 0.0f, 1.0f);
        if (gate < 1.0f) g_objGroundGated++;
    }
    const float strength[4] = {TerrainLightingPolicy::SurfaceLampGain(night, g_objPixelStrength.load(std::memory_order_relaxed)) * groundShare * gate, 0, 0, 0};
    float tint[4] = {1, 1, 1, 1};
    if (p.cubeTint >= 0 && UnlitRooms::FurnitureActive()) {
        float cube[3];
        UnlitRooms::FurnitureCubeColour(cube);
        tint[0] = UnlitRooms::FurnitureTint();
        tint[1] = cube[0];
        tint[2] = cube[1];
        tint[3] = cube[2];
    }
    if (LightProbe::Capturing()) {
        g_objDrawInfo = std::format("WINDOW lit outdoors by the mod (experimental) | rig mode 0 (room) | per-pixel lamps: {} used of {} | ground light strength {:.2f} "
                                    "(share not behind buildings {:.2f}, height gate {:.2f}) | lamp strength {:.2f} | object position ({:.2f} {:.2f} {:.2f}) | house plan read {:.2f} m out along the normal",
                                    nLamps, g_lastLampCandidates, strength[0], groundShare, gate, lamps[0][1], m[0][3], m[1][3], m[2][3], kWindowPlanReach);
        g_objDrawInfo += ReachLawText(reach, reachRefused, placed, lamps[0][1], reachRows, nLamps);
        g_objDrawInfo += wallMask ? " | directional maps read off the walls (story wall mask)" : " | directional maps read as the game does (no wall mask)";
    }
    if (reach && placed) g_reachWindowDraws++;
    float oldA[4] = {}, oldB[4] = {}, oldPlan[2][4] = {}, oldTint[4] = {};
    float oldLamps[1 + 2 * N][4] = {};
    const ShaderPatches::WindowOutdoorPatch& w = p.window;
    dev->GetPixelShaderConstantF(w.atlasConst, oldA, 1);
    dev->GetPixelShaderConstantF(w.strengthConst, oldB, 1);
    dev->GetPixelShaderConstantF(w.lampParamConst, &oldLamps[0][0], 1 + 2 * N);
    dev->GetPixelShaderConstantF(w.planConst, &oldPlan[0][0], 2);
    if (reach) dev->GetPixelShaderConstantF(w.reachConst, &oldReach[0][0], 2);
    if (p.cubeTint >= 0) dev->GetPixelShaderConstantF(static_cast<UINT>(p.cubeTint), oldTint, 1);
    IDirect3DPixelShader9* originalPs = g_curPs;
    IDirect3DVertexShader9* originalVs = g_curVs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, w.atlasSampler, atlas, D3DTEXF_NONE);
        SetPsConst(dev, w.atlasConst, atlasMap, 1);
        SetPsConst(dev, w.strengthConst, strength, 1);
        SetPsConst(dev, w.lampParamConst, &lamps[0][0], 1 + 2 * N);
        SetPsConst(dev, w.planConst, &plan[0][0], 2);
        if (reach) SetPsConst(dev, w.reachConst, &reachRows[0][0], 2);
        if (p.cubeTint >= 0) SetPsConst(dev, static_cast<UINT>(p.cubeTint), tint, 1);
        float oldSize[4] = {};
        std::optional<WallMaskBind> maskBind;
        std::optional<RoomReadBind> floorRead;
        if (wallMask) {
            dev->GetPixelShaderConstantF(p.smooth.sizeConst, oldSize, 1);
            SetPsConst(dev, p.smooth.sizeConst, basisSize, 1);
            maskBind.emplace(dev, static_cast<DWORD>(p.smooth.maskSampler), wallMask);
            if (p.roomRead.maskSampler >= 0) floorRead.emplace(dev, p.roomRead);
            g_windowWallDraws.fetch_add(1, std::memory_order_relaxed);
        }
        SetVs(dev, vs);
        SetPs(dev, p.ps);
        draw();
        SetPs(dev, originalPs);
        SetVs(dev, originalVs);
        if (wallMask) {
            floorRead.reset();
            maskBind.reset();
            SetPsConst(dev, p.smooth.sizeConst, oldSize, 1);
        }
        if (p.cubeTint >= 0) SetPsConst(dev, static_cast<UINT>(p.cubeTint), oldTint, 1);
        if (reach) SetPsConst(dev, w.reachConst, &oldReach[0][0], 2);
        SetPsConst(dev, w.planConst, &oldPlan[0][0], 2);
        SetPsConst(dev, w.lampParamConst, &oldLamps[0][0], 1 + 2 * N);
        SetPsConst(dev, w.strengthConst, oldB, 1);
        SetPsConst(dev, w.atlasConst, oldA, 1);
    }
    g_objDrawInfo.clear();
    g_inOwnCall = false;
    g_windowDrawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// ---- Smooth indoor light ("Even light along walls"). Stairs and other instanced objects read the room's 4 directional
// light maps (1 texel per metre) with the bilinear filter: their 1 m grid shows as bands, and against an outer wall one
// side went dark (the maps' edges are padded by RoomMapPadding). DrawBasisSmooth reads them with a bicubic filter
// instead (ShaderPatches::PatchBasisSmooth). Indoor objects lit by a rig (curtains, furniture: RigTracker mode 0) got
// one light for the whole object, measured at its centre, so two identical neighbours differed a lot; DrawIndoorObject
// gives them the same smooth directional maps per pixel (ShaderPatches::PatchIndoorBasis: the rig's lamps in the diffuse
// are replaced by the basis light, its unlit-room lights kept (diffuseConst, 30/09), its specular kept, its per-object
// vertex lights zeroed), found from the room light map the draw binds; the basis read has its own scale (IndoorBasisScale). ----
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_basisSmoothPs;
std::map<int, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>> g_indoorPs; // sampler 0..7, +8 for guarded maps without floor cap, +16 with the wall mask
std::atomic<bool> g_indoorSmooth{true};
std::atomic<int> g_basisSmoothDrawn{0}, g_indoorDrawn{0};

// (w, h, 1/w, 1/h) of a bound map as it is; false when it is not a 2D texture
bool MapSizeReal(IDirect3DBaseTexture9* t, float out[4]) {
    D3DSURFACE_DESC d{};
    if (!t || t->GetType() != D3DRTYPE_TEXTURE || FAILED(static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d)) || !d.Width || !d.Height) return false;
    out[0] = static_cast<float>(d.Width);
    out[1] = static_cast<float>(d.Height);
    out[2] = 1.0f / out[0];
    out[3] = 1.0f / out[1];
    return true;
}
// (w, h, 1/w, 1/h) of a bound map, for the smooth reads' size constant: a relit copy's the game map's (a sharper floor copy is
// twice its size; its tiles, wall masks and uv scales stay the game map's: only the room map read's B-spline steps take its own
// size, DrawWithRoomMap); false when it is not a 2D texture
bool MapSize(IDirect3DBaseTexture9* t, float out[4]) {
    auto* const g = static_cast<IDirect3DBaseTexture9*>(const_cast<void*>(RtOutdoorLamps::GameMapOf(t)));
    return MapSizeReal(g && g != t ? g : t, out);
}

// ---- Smooth light maps (2.12.4, docs/features/night-lighting/room-map-smoothing.md): the room light map read of the
// room-lit shaders (InteriorFloor, InteriorWall and their siblings; g_roomMapPs) as a cubic B-spline
// (ShaderPatches::PatchRoomMapSmooth). The vertex shader tells walls from floors by its uv scale (RoomMapUvScale: 1/4096 the
// wall atlas, 1/32767 the floor maps); a wall draw keeps its taps in its atlas block of 3n + 1 rows, n = atlas width / 256
// (the atlas is 256n x 128n at every class and Light detail, light_detail.cpp), and only while the room solves saw no block
// off that grid (LevelLightShare::WallBandsAligned). A ps_2_0 shader's copy is ps_2_x: drawn only when the device's PS20Caps
// take it (RoomMapCapsOk), else the game's shader draws. Off, unknown or refused: the game's draw, untouched.
std::atomic<bool> g_roomMapSmooth{true};
struct RoomMapSizeMemo {
    IDirect3DBaseTexture9* tex = nullptr;
    uint32_t frame = 0;
    float size[4] = {}, real[4] = {}; // (MapSize, MapSizeReal)
};
RoomMapSizeMemo g_roomMapSizes[64]; // render thread; valid for g_roomMapFrame only (OnPresent counts frames)
uint32_t g_roomMapFrame = 1;
// MapSize through g_roomMapSizes: one level description per bound map and frame (a story's maps are bound for many draws;
// kept for this frame only, so a map freed and made again at the same address is read again next frame). (2.15.3) Shared by
// the room map reads and the indoor objects' basis scale, which read two sizes per draw. real: MapSizeReal's too (may be out)
bool MapSizeThisFrame(IDirect3DBaseTexture9* t, float out[4], float real[4] = nullptr) {
    if (!t) return false;
    RoomMapSizeMemo& m = g_roomMapSizes[(reinterpret_cast<uintptr_t>(t) >> 4) & (std::size(g_roomMapSizes) - 1)];
    if (m.tex != t || m.frame != g_roomMapFrame) {
        if (!MapSize(t, out)) return false;
        m.tex = t, m.frame = g_roomMapFrame;
        std::memcpy(m.size, out, sizeof m.size);
        if (!MapSizeReal(t, m.real)) std::memcpy(m.real, m.size, sizeof m.real);
    }
    std::memcpy(out, m.size, sizeof m.size);
    if (real) std::memcpy(real, m.real, sizeof m.real);
    return true;
}
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_roomMapSmoothPs, g_basisRoomPs;
// (arch_ambient) the same copies with the arch block, bound only for a floor draw of a room with arches (DrawWithRoomMap)
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_roomMapSmoothArchPs, g_basisRoomArchPs, g_basisRoomWallArchPs;
std::unordered_map<IDirect3DVertexShader9*, ShaderPatches::RoomMapUv> g_roomUvVs; // (pinned by ClassifyVs)
std::atomic<long> g_roomWallDrawn{0}, g_roomFloorDrawn{0}, g_roomCapsRefused{0}, g_roomUnknownVs{0}, g_roomBandsOff{0}, g_roomPointFilter{0};
IDirect3DDevice9* g_capsDev = nullptr;
D3DCAPS9 g_caps{};
bool RoomMapCapsOk(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& p) {
    if (dev != g_capsDev) {
        g_capsDev = dev;
        if (FAILED(dev->GetDeviceCaps(&g_caps))) g_caps = D3DCAPS9{};
    }
    if (!p.ps2x) return g_caps.PixelShaderVersion >= D3DPS_VERSION(3, 0);
    return g_caps.PixelShaderVersion >= D3DPS_VERSION(2, 0) && (g_caps.PS20Caps.Caps & D3DPS20CAPS_ARBITRARYSWIZZLE) && g_caps.PS20Caps.NumTemps >= p.temps &&
           g_caps.PS20Caps.NumInstructionSlots >= p.slots;
}
bool RoomMapReadConsts(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& p, float size[4], float band[4], bool wall);
// The draw's room map constants: size (w, h, 1/w, 1/h) and band (1/S, S, 0.5, S - 1); false when this draw keeps the game's read
bool RoomMapConsts(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& p, float size[4], float band[4], bool& wall) {
    if (!g_curVs) return false;
    if (p.ground) { // (the lot's ground: a floor map through a vertex shader TerrainUvVs knows; the draw's hook has asked it already)
        wall = false;
        if (!g_curVsInfo || g_curVsInfo->terrainUv != 1) {
            g_roomUnknownVs.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        return RoomMapReadConsts(dev, p, size, band, wall);
    }
    // (2.15.3) the last shader's entry, kept while the map only grows (Shutdown empties it and moves g_patchedGen)
    static IDirect3DVertexShader9* s_lastVs = nullptr;
    static const ShaderPatches::RoomMapUv* s_lastUv = nullptr;
    static uint32_t s_lastGen = 0;
    if (s_lastVs != g_curVs || s_lastGen != g_patchedGen || !s_lastUv) {
        auto it = g_roomUvVs.find(g_curVs);
        if (it == g_roomUvVs.end()) {
            ShaderPatches::RoomMapUv fresh;
            UINT n = 0;
            std::vector<DWORD> code;
            if (SUCCEEDED(g_curVs->GetFunction(nullptr, &n)) && n >= 8 && n <= 65536) {
                code.resize(n / 4);
                if (FAILED(g_curVs->GetFunction(code.data(), &n))) code.clear();
            }
            if (code.empty() || !ShaderPatches::RoomMapUvScale(code, fresh)) fresh.constReg = -1;
            it = g_roomUvVs.emplace(g_curVs, fresh).first;
        }
        s_lastVs = g_curVs, s_lastUv = &it->second, s_lastGen = g_patchedGen;
    }
    const ShaderPatches::RoomMapUv& uv = *s_lastUv;
    if (uv.constReg < 0) {
        g_roomUnknownVs.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    float scale = uv.value;
    if (!uv.defined) {
        float c[4] = {};
        if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(uv.constReg), c, 1))) return false;
        scale = c[uv.comp & 3];
    }
    wall = ApexMath::Fabs(scale * 4096.0f - 1.0f) < 1e-3f;
    const bool floor = ApexMath::Fabs(scale * 32767.0f - 1.0f) < 1e-3f;
    if (!wall && !floor) {
        g_roomUnknownVs.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    return RoomMapReadConsts(dev, p, size, band, wall);
}
// The second half, once the map's kind is known
bool RoomMapReadConsts(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& p, float size[4], float band[4], bool wall) {
    DWORD mag = 0;
    if (FAILED(dev->GetSamplerState(p.sampler, D3DSAMP_MAGFILTER, &mag)) || mag != D3DTEXF_LINEAR) { // the taps rely on the bilinear filter
        g_roomPointFilter.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    // (the bound map for this draw: the device holds it, no reference of ours)
    IDirect3DBaseTexture9* const map = D3D9Hooks::BoundTexture(dev, p.sampler);
    bool haveSize = false;
    if (map) haveSize = MapSizeThisFrame(map, size, wall ? nullptr : size); // (a sharper floor copy: its B-spline steps at its own texels)
    if (!haveSize) return false;
    float S = 65536.0f; // floors: one block
    if (wall) {
        const int w = static_cast<int>(size[0]), h = static_cast<int>(size[1]), n = w / 256;
        if (n < 1 || n > 8 || (n & (n - 1)) || w != 256 * n || h != 128 * n) return false; // not the wall atlas the game makes
        if (!LevelLightShare::WallBandsAligned()) {
            g_roomBandsOff.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        S = static_cast<float>(3 * n + 1);
    }
    band[0] = 1.0f / S, band[1] = S, band[2] = 0.5f, band[3] = S - 1.0f;
    return true;
}
// (development builds, arch_ambient) The arch rows of a draw for the copy with the arch block (room.archConst): the room's
// arches and its neighbours' ambient, on floor maps only (one block: S = 65536). Returns how many cells hold something; 0 for
// the wall atlas and a room with no arch, whose zero rows change nothing (the copy without the block then draws, pixel for
// pixel the same, without the block's ~106 ALU per pixel). basisTex: one of the draw's directional maps, 0 = none bound.
// nbCube: the neighbour's reflection cube for DrawWithRoomMap, null = none.
// The last row turns the floor VS's TEXCOORD4 into lot metres: position x 64, less the VS's offset (ArchAmbientCode).
constexpr UINT kArchRows = ShaderPatches::kArchRows;
std::atomic<long> g_archCopyDraws{0}, g_archPlainDraws{0};
// (development builds) the draw cost log's timed draws (DrawCostSampled): their arch rows' own time
int64_t g_archRowsTicks = 0;
uint32_t g_archRowsCalls = 0;
int ArchRowsForImpl(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& room, const float band[4], uintptr_t basisTex, float* rows, IDirect3DBaseTexture9*& nbCube);
int ArchRowsFor(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& room, const float band[4], uintptr_t basisTex, float* rows, IDirect3DBaseTexture9*& nbCube) {
    if (kPublicBuild || !g_drawCostTimed) return ArchRowsForImpl(dev, room, band, basisTex, rows, nbCube);
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    const int n = ArchRowsForImpl(dev, room, band, basisTex, rows, nbCube);
    QueryPerformanceCounter(&b);
    g_archRowsTicks += b.QuadPart - a.QuadPart, g_archRowsCalls++;
    return n;
}
int ArchRowsForImpl(IDirect3DDevice9* dev, const ShaderPatches::RoomMapPatch& room, const float band[4], uintptr_t basisTex, float* rows, IDirect3DBaseTexture9*& nbCube) {
    if (room.archConst < 0 || room.ambConst < 0 || !(band[1] > 60000.0f)) return 0;
    float own[4] = {};
    if (FAILED(dev->GetPixelShaderConstantF(static_cast<UINT>(room.ambConst), own, 1))) return 0;
    // the room light map (its identity only): its story tells rooms with the same ambient apart
    IDirect3DBaseTexture9* const map = D3D9Hooks::BoundTexture(dev, room.sampler);
    if (!map) return 0;
    const uintptr_t mapTex = reinterpret_cast<uintptr_t>(RtOutdoorLamps::GameMapOf(map)); // (a relit copy: its game map)
    // (draw cost) the same floor's draws in one frame ask with the same inputs, and the answer holds for the frame (the rooms'
    // ambients are read once a frame): kept for the frame, about 0.1 ms a call otherwise
    struct Memo {
        uint32_t frame = 0;
        uintptr_t map = 0, basis = 0;
        float own[3] = {};
        int cells = 0;
        void* cube = nullptr;
        float rows[kArchRows * 4] = {};
    };
    static Memo s_memo[8];
    static unsigned s_next = 0;
    // (a reset frees the neighbours' cubes: the memo goes with them)
    static const bool s_registered = (RenderCallbacks::preReset.Add([](IDirect3DDevice9*) { for (Memo& m : s_memo) m.frame = 0; }), true);
    (void)s_registered;
    for (const Memo& m : s_memo)
        if (m.frame == g_roomMapFrame && m.map == mapTex && m.basis == basisTex && std::memcmp(m.own, own, sizeof m.own) == 0) {
            std::memcpy(rows, m.rows, sizeof m.rows);
            nbCube = static_cast<IDirect3DBaseTexture9*>(static_cast<IDirect3DCubeTexture9*>(m.cube));
            return m.cells;
        }
    void* cube = nullptr;
    const int cells = LevelLightShare::ArchAmbientConsts(own, mapTex, basisTex, rows, static_cast<int>(ShaderPatches::kArchCells), &cube);
    nbCube = static_cast<IDirect3DBaseTexture9*>(static_cast<IDirect3DCubeTexture9*>(cube));
    float* const scale = rows + 2 * ShaderPatches::kArchCells * 4;
    scale[0] = scale[1] = 64.0f, scale[2] = -1.0f / 16.0f, scale[3] = -1.0f / 8.0f;
    Memo& m = s_memo[s_next++ % std::size(s_memo)];
    m.frame = g_roomMapFrame, m.map = mapTex, m.basis = basisTex, m.cells = cells, m.cube = cube;
    std::memcpy(m.own, own, sizeof m.own);
    std::memcpy(m.rows, rows, sizeof m.rows);
    return cells;
}
// (arch_ambient) The arch copy of a room-map copy just made: none where it has no arch block (ps_2_x, no ambient constant),
// since it would draw exactly as the copy without it
PatchedPs* ArchCopyOrNull(PatchedPs& a) {
    if (a.ps && a.room.archConst < 0) {
        a.ps->Release();
        a.ps = nullptr;
    }
    return a.ps ? &a : nullptr;
}
// rows: the arch rows (kArchRows) for a copy with the arch block, nullptr for a copy without it; nbCube: ArchRowsFor's
template <typename DrawFn> void DrawWithRoomMap(IDirect3DDevice9* dev, IDirect3DPixelShader9* copy, const ShaderPatches::RoomMapPatch& p, const float size[4],
                                                const float band[4], const float* rows, IDirect3DBaseTexture9* nbCube, DrawFn draw) {
    float oldArch[kArchRows * 4] = {};
    const ShaderConstantPair::Block constants(p.sizeConst, p.bandConst,
                                             [dev](UINT reg, float* values, UINT count) { return SUCCEEDED(dev->GetPixelShaderConstantF(reg, values, count)); });
    const auto setConstants = [dev](UINT reg, const float* values, UINT count) {
        return SUCCEEDED(D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, reg, values, count));
    };
    const bool arch = rows && p.archConst >= 0;
    if (arch) dev->GetPixelShaderConstantF(static_cast<UINT>(p.archConst), oldArch, kArchRows);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    constants.Apply(size, band, setConstants);
    if (arch) SetPsConst(dev, static_cast<UINT>(p.archConst), rows, kArchRows);
    std::optional<NbCubeBind> cube;
    if (arch && p.nbCubeSampler >= 0) cube.emplace(dev, p, nbCube);
    SetPs(dev, copy);
    draw();
    SetPs(dev, original);
    cube.reset();
    if (arch) SetPsConst(dev, static_cast<UINT>(p.archConst), oldArch, kArchRows);
    constants.Restore(setConstants);
    g_inOwnCall = false;
    ApexUtil::CountOne(arch ? g_archCopyDraws : g_archPlainDraws);
}
// (basis_wall_filter, 2.17.1) A floor map's read that also leaves out the tiles beyond a wall (ShaderPatches::PatchRoomMapSmooth
// wallMask): the B-spline took a lit room's texels on the far side of a wall shared by two roofed rooms (an F7 capture: a dark
// hall's floor along the wall of a lit living room, a warm band about 0.4 m wide). Floors only, where the map's story and
// class-2 layout are known (FloorWallMaskTexture); else the copy without it.
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_roomMapWallPs;
std::atomic<long> g_roomFloorWallDraws{0};
template <typename DrawFn> bool DrawRoomMapWalls(IDirect3DDevice9* dev, DWORD mapSampler, const float size[4], const float band[4], DrawFn draw) {
    float k[4];
    IDirect3DTexture9* mask = FloorWallMaskTexture(dev, D3D9Hooks::BoundTexture(dev, mapSampler), size, k);
    if (!mask) return false;
    PatchedPs& p = PatchedFor(dev, g_roomMapWallPs, "Smooth light maps (walls)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchRoomMapSmooth(t, pp.room, false, true); }, true);
    if (!p.ps || p.room.maskSampler < 0 || !RoomMapCapsOk(dev, p.room)) return false;
    float old[4] = {};
    dev->GetPixelShaderConstantF(static_cast<UINT>(p.room.maskConst), old, 1);
    g_inOwnCall = true;
    SetPsConst(dev, static_cast<UINT>(p.room.maskConst), k, 1);
    {
        const WallMaskBind bind(dev, static_cast<DWORD>(p.room.maskSampler), mask);
        g_inOwnCall = false;
        DrawWithRoomMap(dev, p.ps, p.room, size, band, nullptr, nullptr, draw);
        g_inOwnCall = true; // (the bind's restore, at its end of scope)
    }
    SetPsConst(dev, static_cast<UINT>(p.room.maskConst), old, 1);
    g_inOwnCall = false;
    g_roomFloorWallDraws.fetch_add(1, std::memory_order_relaxed);
    return true;
}
template <typename DrawFn> bool DrawRoomMapSmooth(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_roomMapSmooth.load(std::memory_order_relaxed)) return false;
    FixLaps laps;
    PatchedPs& p = PatchedFor(dev, g_roomMapSmoothPs, "Smooth light maps", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchRoomMapSmooth(t, pp.room, false); });
    PatchedPs* a = DevSwitches::ArchAmbient() ? ArchCopyOrNull(PatchedFor(dev, g_roomMapSmoothArchPs, "Smooth light maps (arches)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchRoomMapSmooth(t, pp.room, true); }, true))
                                              : nullptr;
    const bool plainOk = p.ps && RoomMapCapsOk(dev, p.room);
    if (a && !RoomMapCapsOk(dev, a->room)) a = nullptr;
    if (!plainOk && !a) {
        if (p.ps) g_roomCapsRefused.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    laps.Lap(kRoomCopies);
    float size[4], band[4];
    bool wall = false;
    if (!RoomMapConsts(dev, plainOk ? p.room : a->room, size, band, wall)) return false;
    laps.Lap(kRoomConsts);
    float rows[kArchRows * 4] = {};
    IDirect3DBaseTexture9* nbCube = nullptr;
    const int cells = a ? ArchRowsFor(dev, a->room, band, 0, rows, nbCube) : 0;
    laps.Lap(kRoomArch);
    const int64_t driver0 = g_drawCostDriver;
    if (a && (cells > 0 || !plainOk)) DrawWithRoomMap(dev, a->ps, a->room, size, band, rows, nbCube, draw);
    else if (wall || !DrawRoomMapWalls(dev, p.room.sampler, size, band, draw)) DrawWithRoomMap(dev, p.ps, p.room, size, band, nullptr, nullptr, draw);
    laps.Lap(kRoomDraw, g_drawCostDriver - driver0);
    ApexUtil::CountOne(wall ? g_roomWallDrawn : g_roomFloorDrawn);
    return true;
}

// (development builds, stair_story_blend) whether the current VS passes the world height in TEXCOORD2.w (by shader, render thread)
std::unordered_map<IDirect3DVertexShader9*, bool> g_vsWorldY;
bool CurVsPassesWorldY() {
    if (!g_curVs) return false;
    if (const auto it = g_vsWorldY.find(g_curVs); it != g_vsWorldY.end()) return it->second;
    UINT size = 0;
    bool yes = false;
    if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536 && size % 4 == 0) {
        std::vector<DWORD> code(size / 4);
        if (SUCCEEDED(g_curVs->GetFunction(code.data(), &size))) yes = ShaderPatches::VsPassesWorldY(code);
    }
    if (g_vsWorldY.size() > 1024) g_vsWorldY.clear();
    g_vsWorldY[g_curVs] = yes;
    return yes;
}

// Every smooth basis copy caps its bicubic reads by the native bilinear read (BasisSmoothOptions::preserveShadows)
constexpr bool kBasisPreserveShadows = true;

template <typename DrawFn> bool DrawBasisSmooth(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_indoorSmooth.load(std::memory_order_relaxed)) return false;
    // (development builds, basis_wall_filter) the story's wall mask for the maps this draw binds, if known
    IDirect3DTexture9* wallMask = nullptr;
    if (DevSwitches::BasisWallFilter()) {
        // a basis sampler of this shader: the plain copy's sizeSampler (any of the four maps names the story)
        PatchedPs& probe = PatchedFor(dev, g_basisSmoothPs, "Indoor light (smooth)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows}); });
        if (probe.ps) wallMask = WallMaskTexture(dev, probe.smooth.sizeSampler);
    }
    // a room-lit shader that also reads the basis maps (the richest InteriorFloor variants): both reads smooth in one copy
    if (g_curPsRoomMap && g_roomMapSmooth.load(std::memory_order_relaxed)) {
        // (the copy with the wall mask needs more registers: where it cannot be made, the copy without it, never the basis-only
        // path below, which leaves the room map unsmoothed)
        PatchedPs* qw = wallMask ? &PatchedFor(dev, g_basisRoomWallPs, "Indoor light and room map (smooth, walls)", [](std::vector<DWORD>& t, PatchedPs& pp) {
                                       return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows, .wallMask = true}) && ShaderPatches::PatchRoomMapSmooth(t, pp.room, false);
                                   })
                                 : nullptr;
        if (qw && (!qw->ps || qw->smooth.maskSampler < 0)) qw = nullptr, wallMask = nullptr;
        // (arch_ambient) the same copy with the arch block, bound only for a floor of a room with arches (ArchRowsFor). Where the
        // copy with both the walls and the arches cannot be made, neither draw takes the walls (as when one copy held both)
        PatchedPs* qa = nullptr;
        if (DevSwitches::ArchAmbient()) {
            if (qw) {
                PatchedPs& aw = PatchedFor(dev, g_basisRoomWallArchPs, "Indoor light and room map (smooth, walls, arches)", [](std::vector<DWORD>& t, PatchedPs& pp) {
                    return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows, .wallMask = true}) && ShaderPatches::PatchRoomMapSmooth(t, pp.room, true);
                }, true);
                if (!aw.ps || aw.smooth.maskSampler < 0) qw = nullptr, wallMask = nullptr;
                else qa = ArchCopyOrNull(aw);
            }
            if (!qw)
                qa = ArchCopyOrNull(PatchedFor(dev, g_basisRoomArchPs, "Indoor light and room map (smooth, arches)", [](std::vector<DWORD>& t, PatchedPs& pp) {
                    return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows}) && ShaderPatches::PatchRoomMapSmooth(t, pp.room, true);
                }, true));
            if (qa && !RoomMapCapsOk(dev, qa->room)) qa = nullptr;
        }
        PatchedPs& qp = qw ? *qw : PatchedFor(dev, g_basisRoomPs, "Indoor light and room map (smooth)", [](std::vector<DWORD>& t, PatchedPs& pp) {
            return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows}) && ShaderPatches::PatchRoomMapSmooth(t, pp.room, false);
        });
        const bool plainOk = qp.ps && RoomMapCapsOk(dev, qp.room);
        float bsize[4], rsize[4], band[4], oldB[4] = {};
        bool wall = false;
        IDirect3DBaseTexture9* bmap = nullptr;
        const PatchedPs* any = plainOk ? &qp : qa;
        const bool ok = any && SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, any->smooth.sizeSampler, &bmap)) && MapSize(bmap, bsize) && RoomMapConsts(dev, any->room, rsize, band, wall);
        const uintptr_t basisTex = reinterpret_cast<uintptr_t>(bmap); // (one of the draw's directional maps: its story, for the arches)
        if (bmap) bmap->Release();
        if (ok) {
            float rows[kArchRows * 4] = {};
            IDirect3DBaseTexture9* nbCube = nullptr;
            const int cells = qa ? ArchRowsFor(dev, qa->room, band, basisTex, rows, nbCube) : 0;
            const bool useArch = qa && (cells > 0 || !plainOk);
            const PatchedPs& q = useArch ? *qa : qp;
            dev->GetPixelShaderConstantF(q.smooth.sizeConst, oldB, 1);
            g_inOwnCall = true;
            SetPsConst(dev, q.smooth.sizeConst, bsize, 1);
            g_inOwnCall = false;
            if (wallMask && q.smooth.maskSampler >= 0) {
                g_inOwnCall = true;
                const WallMaskBind bind(dev, static_cast<DWORD>(q.smooth.maskSampler), wallMask);
                g_inOwnCall = false;
                DrawWithRoomMap(dev, q.ps, q.room, rsize, band, useArch ? rows : nullptr, nbCube, draw);
                g_inOwnCall = true; // (the bind's restore, at its end of scope)
                g_wallMaskDraws.fetch_add(1, std::memory_order_relaxed);
            } else
                DrawWithRoomMap(dev, q.ps, q.room, rsize, band, useArch ? rows : nullptr, nbCube, draw);
            g_inOwnCall = false;
            g_inOwnCall = true;
            SetPsConst(dev, q.smooth.sizeConst, oldB, 1);
            g_inOwnCall = false;
            ApexUtil::CountOne(g_basisSmoothDrawn);
            ApexUtil::CountOne(wall ? g_roomWallDrawn : g_roomFloorDrawn);
            return true;
        }
    }
    PatchedPs* pw = wallMask ? &PatchedFor(dev, g_basisSmoothWallPs, "Indoor light (smooth, walls)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows, .wallMask = true, .floorWall = true}); }) : nullptr;
    if (pw && (!pw->ps || pw->smooth.maskSampler < 0)) pw = nullptr;
    // (stair_room_fill) the copy whose fill is the room's ambient, where the story's ambient map is known
    IDirect3DTexture9* ambMap = pw ? AmbientMapTexture(dev, pw->smooth.sizeSampler) : nullptr;
    if (ambMap) {
        PatchedPs& pf = PatchedFor(dev, g_basisSmoothFillPs, "Indoor light (smooth, walls, room fill)",
                                   [](std::vector<DWORD>& t, PatchedPs& pp) {
                                       return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows, .wallMask = true, .floorWall = true, .stairRoomFill = true,
                                                                                             .floorTone = DevSwitches::StairFloorTone(), .storyBlend = DevSwitches::StairStoryBlend()});
                                   });
        if (pf.ps && pf.smooth.maskSampler >= 0 && pf.smooth.ambSampler >= 0) pw = &pf;
        else ambMap = nullptr;
    }
    PatchedPs& p = pw ? *pw : PatchedFor(dev, g_basisSmoothPs, "Indoor light (smooth)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchBasisSmooth(t, pp.smooth, {.preserveShadows = kBasisPreserveShadows}); });
    if (!p.ps) return false;
    float size[4], oldSize[4] = {};
    IDirect3DBaseTexture9* map = nullptr;
    const bool haveSize = SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, p.smooth.sizeSampler, &map)) && MapSize(map, size);
    if (map) map->Release();
    if (!haveSize) return false;
    dev->GetPixelShaderConstantF(p.smooth.sizeConst, oldSize, 1);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPsConst(dev, p.smooth.sizeConst, size, 1);
    SetPs(dev, p.ps);
    if (pw) {
        // the floor light map read (a stair's top step): floor uv = basis uv x (64 m at 4 texels per metre / its size); its
        // check in the shader (the draw's own zw) turns it off where the VS made it otherwise
        float fsize[4], floorK[4] = {0, 0, 0, 0}, oldFloor[4] = {};
        IDirect3DBaseTexture9* fmap = nullptr;
        if (p.smooth.floorConst >= 0) {
            if (SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, static_cast<DWORD>(p.smooth.floorSampler), &fmap)) && MapSize(fmap, fsize))
                floorK[0] = 4.0f * size[0] / fsize[0], floorK[1] = 4.0f * size[1] / fsize[1], floorK[2] = 1.0f;
            if (fmap) fmap->Release();
            dev->GetPixelShaderConstantF(static_cast<UINT>(p.smooth.floorConst), oldFloor, 1);
            SetPsConst(dev, static_cast<DWORD>(p.smooth.floorConst), floorK, 1);
        }
        if (ambMap) {
            const WallMaskBind bind(dev, static_cast<DWORD>(p.smooth.maskSampler), wallMask);
            const WallMaskBind fill(dev, static_cast<DWORD>(p.smooth.ambSampler), ambMap); // (point, clamp)
            // (stair_story_blend) the story above's maps by direction, its ambient map and the two floors' heights; off (const .z = 0)
            // when not known or the VS does not pass the height (the samplers then hold this story's own, unused)
            float storyK[4] = {0, 0, 0, 0}, oldStory[4] = {};
            IDirect3DBaseTexture9* upTex[5] = {};
            if (p.smooth.storyConst >= 0) {
                uintptr_t cur[4] = {}, up[4] = {};
                for (int d = 0; d < 4; d++) {
                    IDirect3DBaseTexture9* c = nullptr;
                    if (SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, static_cast<DWORD>(p.smooth.basisSampler[d]), &c)) && c) {
                        cur[d] = reinterpret_cast<uintptr_t>(c);
                        c->Release();
                    }
                }
                float yLow = 0, yUp = 0;
                IDirect3DTexture9* upAmb = nullptr;
                if (CurVsPassesWorldY() && LevelLightShare::StoryAboveFor(cur, up, yLow, yUp) && (upAmb = AmbientMapTextureFor(dev, up[0])) != nullptr) {
                    storyK[0] = yLow + 0.5f, storyK[1] = 1.0f / (yUp - yLow), storyK[2] = 1.0f;
                    for (int d = 0; d < 4; d++) upTex[d] = reinterpret_cast<IDirect3DBaseTexture9*>(up[d]);
                    upTex[4] = upAmb;
                } else {
                    for (int d = 0; d < 4; d++) upTex[d] = reinterpret_cast<IDirect3DBaseTexture9*>(cur[d]);
                    upTex[4] = ambMap;
                }
                dev->GetPixelShaderConstantF(static_cast<UINT>(p.smooth.storyConst), oldStory, 1);
                SetPsConst(dev, static_cast<DWORD>(p.smooth.storyConst), storyK, 1);
            }
            const bool blend = p.smooth.storyConst >= 0 && upTex[0];
            std::optional<SamplerBind> u0, u1, u2, u3;
            std::optional<WallMaskBind> uA;
            if (blend) {
                const DWORD b = static_cast<DWORD>(p.smooth.upSampler);
                u0.emplace(dev, b, upTex[0], D3DTEXF_NONE), u1.emplace(dev, b + 1, upTex[1], D3DTEXF_NONE), u2.emplace(dev, b + 2, upTex[2], D3DTEXF_NONE), u3.emplace(dev, b + 3, upTex[3], D3DTEXF_NONE);
                uA.emplace(dev, static_cast<DWORD>(p.smooth.upAmbSampler), static_cast<IDirect3DTexture9*>(upTex[4]));
            }
            draw();
            if (blend) {
                u0.reset(), u1.reset(), u2.reset(), u3.reset(), uA.reset();
                SetPsConst(dev, static_cast<DWORD>(p.smooth.storyConst), oldStory, 1);
            }
            g_ambFillDraws.fetch_add(1, std::memory_order_relaxed);
        } else {
            const WallMaskBind bind(dev, static_cast<DWORD>(p.smooth.maskSampler), wallMask);
            draw(); // (as the plain copy: within the own-call span)
        }
        if (p.smooth.floorConst >= 0) SetPsConst(dev, static_cast<DWORD>(p.smooth.floorConst), oldFloor, 1);
        g_wallMaskDraws.fetch_add(1, std::memory_order_relaxed);
    } else
        draw();
    SetPs(dev, original);
    SetPsConst(dev, p.smooth.sizeConst, oldSize, 1);
    g_inOwnCall = false;
    ApexUtil::CountOne(g_basisSmoothDrawn);
    return true;
}

// The basis read's scale (DrawIndoorObject). The patched shader reads the basis maps with the room light map's uv
// (ShaderPatches::PatchIndoorBasis), but the two maps do not cover the same area: the room light map covers the lot's
// power-of-two size at 4 texels per metre (lot CF2DEA20, 30 x 40 m: 128 x 256 = 32 x 64 m, VS uv rows c15 / c16 with
// |xz| = 1/32 and 1/64), while the basis maps always cover 64 x 64 m (the game's basis VS: uv = lot half-metres x 1/128,
// "def c14, 0.0078125 ..." in every captured one). Reading them with texel = uv x 64 sampled x at twice the object's
// position, outside the house plan (alpha 0), so the basis light was exactly 0 and furniture went dark (F7 091, 30/09:
// sofa at lot (13, 32.5) read column 26; floor switches made it come and go, RoomMapPadding). The size constant's .xy
// (uv -> texel; .zw stays texel -> uv) is therefore coverage_m x basis texels / 64, the coverage taken from the VS
// constants that make the uv (1 / |row.xyz|), else from the room light map at 4 texels per metre.
// Development tools (F6 furniture tracer): what the last path-A draw bound
struct TraceA {
    uintptr_t lightMap = 0, basis0 = 0;
    float scaleX = 0, scaleY = 0;
};
TraceA g_traceA;
constexpr float kBasisCoverM = 64.0f;
std::atomic<long> g_indoorUvFromVs{0}, g_indoorUvFallback{0};
bool IndoorBasisScale(IDirect3DDevice9* dev, const ShaderPatches::IndoorBasisPatch& ip, IDirect3DBaseTexture9* lightMap, IDirect3DTexture9* basis0, float out[4]) {
    float b[4], lm[4];
    if (!MapSizeThisFrame(basis0, b) || !MapSizeThisFrame(lightMap, lm)) return false;
    if (b[0] != kBasisCoverM || b[1] != kBasisCoverM) return false; // only 64x64 basis maps were ever captured: others keep the game's shader
    float cover[2] = {lm[0] / 4.0f, lm[1] / 4.0f};
    const int sem = ip.uvUsage >= 0 ? (ip.uvUsage << 4) | ip.uvIndex : -1;
    if (g_curVsInfo && g_curVs && sem >= 0) {
        if (g_curVsInfo->lmSem != sem) {
            g_curVsInfo->lmSem = sem;
            UINT size = 0;
            std::vector<DWORD> code;
            if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
                code.resize(size / 4);
                if (FAILED(g_curVs->GetFunction(code.data(), &size))) code.clear();
            }
            if (!ShaderPatches::UvRowConsts(code, ip.uvUsage, ip.uvIndex, g_curVsInfo->lmRow[0], g_curVsInfo->lmRow[1])) g_curVsInfo->lmRow[0] = g_curVsInfo->lmRow[1] = -1;
        }
        float rows[2][4];
        bool fromVs = g_curVsInfo->lmRow[0] >= 0 && g_curVsInfo->lmRow[1] >= 0;
        for (int k = 0; k < 2 && fromVs; k++) {
            fromVs = SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_curVsInfo->lmRow[k]), rows[k], 1));
            const float len = fromVs ? ApexMath::Sqrt(rows[k][0] * rows[k][0] + rows[k][1] * rows[k][1] + rows[k][2] * rows[k][2]) : 0.0f;
            fromVs = fromVs && len > 1.0f / 1024.0f && len < 1.0f; // 1 m .. 1 km of uv per 1.0
            if (fromVs) rows[k][3] = 1.0f / len;
        }
        if (fromVs) {
            cover[0] = rows[0][3];
            cover[1] = rows[1][3];
        }
        ApexUtil::CountOne(fromVs ? g_indoorUvFromVs : g_indoorUvFallback);
    } else
        ApexUtil::CountOne(g_indoorUvFallback);
    out[0] = cover[0] * b[0] / kBasisCoverM;
    out[1] = cover[1] * b[1] / kBasisCoverM;
    out[2] = b[2];
    out[3] = b[3];
    return true;
}

std::atomic<long> g_doorsKept{0}, g_doorsNoWorld{0}; // indoor smooth light: objects set in a wall left to the game's rig / no world triple
std::atomic<long> g_indoorWallsSmooth{0}; // objects against a wall drawn smooth through the wall mask (the rig before)
std::atomic<long> g_doorsPerSide{0};      // objects set in a wall drawn smooth with each face reading its own side (shader side read)
std::atomic<bool> g_doorsLogged{false}, g_doorsNoWorldLogged{false};
// An object set in a wall (DrawIndoorObject): unscaled, turned about y only, and its tile's centre (origin + (X - Z) / 2) on an
// outside wall's line (1), or on a tile edge of the room map along one axis (2; uv rows 3..4 after the world triple, 0..1 over
// the map, x its size: 1 texel per metre; F7 capture: c195 / c196, the door's centre at texel (12.99, 20.99)); 0: neither.
// uv = that centre in texels (2 only). Most objects have their origin at a tile's centre, not its corner, so a curtain or a
// cupboard against a wall lands here too (a curtain: origin at texel (22.5, 26.5), the centre taken at (22.0, 26.0)).
int SetInWall(const float (&m)[5][4], float sizeU, float sizeV, float uv[2]) {
    const float xx = m[0][0], xz = m[2][0], zx = m[0][2], zz = m[2][2];
    const float lx = ApexMath::Sqrt(xx * xx + xz * xz), lz = ApexMath::Sqrt(zx * zx + zz * zz);
    if (!(lx > 0.9f && lx < 1.1f && lz > 0.9f && lz < 1.1f) || ApexMath::Fabs(m[1][0]) + ApexMath::Fabs(m[1][2]) > 0.05f) return 0;
    const float c[3] = {m[0][3] + 0.5f * (xx - zx), m[1][3], m[2][3] + 0.5f * (xz - zz)};
    if (LevelLightShare::OnWallLine(c, xx / lx, xz / lx, 0.15f) || LevelLightShare::OnWallLine(c, zx / lz, zz / lz, 0.15f)) return 1;
    const float u = (m[3][0] * c[0] + m[3][1] * c[1] + m[3][2] * c[2] + m[3][3]) * sizeU;
    const float v = (m[4][0] * c[0] + m[4][1] * c[1] + m[4][2] * c[2] + m[4][3]) * sizeV;
    if (!ApexMath::IsFinite(u) || !ApexMath::IsFinite(v) || u < -1.0f || v < -1.0f || u > sizeU + 1.0f || v > sizeV + 1.0f) return 0;
    uv[0] = u, uv[1] = v;
    return ApexMath::Fabs(u - std::round(u)) < 0.12f || ApexMath::Fabs(v - std::round(v)) < 0.12f ? 2 : 0;
}

// Why an object draw keeps the game's rig instead of the smooth room light (logged with the draw cost while recording):
// outdoor rig mode, smooth off or no shader info, ps_2_x, no room map with known directional maps, patch or scale failed,
// set in a wall; [6] = drawn smooth; [7] = no rig (RigTracker knows none for the draw). g_indoorWhyLast: the last 10 s
// window (the Lighting snapshot), over g_indoorWhyFrames frames
constexpr int kIndoorWhy = 8;
std::atomic<long> g_indoorWhy[kIndoorWhy]{};
long g_indoorWhyLast[kIndoorWhy] = {};
uint32_t g_indoorWhyFrames = 0;
std::atomic<int> g_indoorScaleLogged{0};
template <typename DrawFn> bool DrawIndoorObject(IDirect3DDevice9* dev, DrawFn draw) {
    const auto keep = [](int why) { ApexUtil::CountOne(g_indoorWhy[why]); return false; };
    if (const int mode = RigMode(); mode != 0) return keep(mode < 0 ? 7 : 0);
    if (!g_indoorSmooth.load(std::memory_order_relaxed) || !g_curVsInfo) return keep(1);
    IDirect3DTexture9* basis[4] = {};
    IDirect3DBaseTexture9* lightMap = nullptr; // held until the scale is read
    int lmS = -1;
    // 14/10 (draw cost): only the samplers the shader declares (a texture left bound elsewhere is not its room map), the
    // sampler that held it at this shader's last draw first (a room-lit shader reads one room light map)
    PsFacts* facts = nullptr;
    if (PerfToggles::IndoorSamplerScan.load(std::memory_order_relaxed)) {
        if (g_curFactsKnown) facts = g_curFacts;
        else if (g_curPs)
            if (const auto it = g_psFacts.find(g_curPs); it != g_psFacts.end()) facts = &it->second;
    }
    // (2.15.3) not ps_3_0: PatchIndoorBasis refuses it whatever the sampler, so the draw always stays the game's; the scan's
    // texture reads (up to 8 GetTexture + Release a draw) are skipped
    if (facts && !facts->ps3) return keep(2);
    const unsigned declared = facts && facts->declared ? facts->declared & 0xFFu : 0xFFu;
    const int first = facts ? facts->lastLm : -1;
    const auto tryS = [&](DWORD s) {
        IDirect3DBaseTexture9* t = nullptr;
        if (FAILED(D3D9Hooks::GetBoundTexture(dev, s, &t)) || !t) return;
        if (t->GetType() == D3DRTYPE_TEXTURE && RoomMapPadding::BasisFor(static_cast<IDirect3DTexture9*>(t), basis)) {
            lmS = static_cast<int>(s);
            lightMap = t;
        } else
            t->Release();
    };
    if (first >= 0 && first < 8 && (declared & (1u << first))) tryS(static_cast<DWORD>(first));
    for (DWORD s = 0; s < 8 && lmS < 0; s++)
        if ((declared & (1u << s)) && static_cast<int>(s) != first) tryS(s);
    if (facts && lmS >= 0) facts->lastLm = static_cast<int8_t>(lmS);
    if (lmS < 0) return keep(3); // no room light map with known directional maps (other lots, low lighting quality)
    const bool capToFloorMap = !LevelLightShare::BasisFloorGuardReady();
    // Separate cache entries: live disable/re-enable must never reuse the unguarded variant.
    const int shaderVariant = lmS + (capToFloorMap ? 0 : 8);
    // (basis_wall_filter) the story's wall mask known: the copy whose smooth read never crosses a wall of the pixel's tile
    // (PatchIndoorBasis wallMask), so an object against a wall takes its own room's light per pixel; else the plain copy
    // (draw cost) one lookup per story map and frame: every object on a story binds the same basis[0]
    if (g_indoorMask.basis != basis[0] || g_indoorMask.frame != g_roomMapFrame) {
        const uintptr_t key = reinterpret_cast<uintptr_t>(RtOutdoorLamps::GameMapOf(basis[0])); // (a relit copy: its game map's story)
        g_indoorMask = {basis[0], g_roomMapFrame, key, WallMaskTextureOf(dev, key)};
    }
    const uintptr_t maskKey = g_indoorMask.key;
    IDirect3DTexture9* wallMask = g_indoorMask.mask;
    PatchedPs* pick = nullptr;
    if (wallMask) {
        pick = &PatchedFor(dev, g_indoorPs[shaderVariant + 16], "Indoor object (smooth room light, walls)",
                           [lmS, capToFloorMap](std::vector<DWORD>& t, PatchedPs& pp) {
                               return ShaderPatches::PatchIndoorBasis(t, static_cast<DWORD>(lmS), pp.indoor, capToFloorMap, true, true);
                           }, true);
        if (!pick->ps || pick->indoor.maskSampler < 0) pick = nullptr, wallMask = nullptr;
    }
    if (!pick)
        pick = &PatchedFor(dev, g_indoorPs[shaderVariant], "Indoor object (smooth room light)",
                           [lmS, capToFloorMap](std::vector<DWORD>& t, PatchedPs& pp) {
                               return ShaderPatches::PatchIndoorBasis(t, static_cast<DWORD>(lmS), pp.indoor, capToFloorMap);
                           });
    PatchedPs& p = *pick;
    float size[4];
    const bool scaled = p.ps && IndoorBasisScale(dev, p.indoor, lightMap, basis[0], size);
    const uintptr_t lightMapPtr = reinterpret_cast<uintptr_t>(lightMap);
    if (!scaled && g_indoorScaleLogged.load(std::memory_order_relaxed) < 8 && g_indoorScaleLogged.fetch_add(1, std::memory_order_relaxed) < 8) { // (which shaders, and why: the first few)
        float b[4] = {}, lm[4] = {};
        const bool bs = MapSizeThisFrame(basis[0], b), ls = MapSizeThisFrame(lightMap, lm);
        LOG_INFO(std::format("[IndoorWhy] shader {:08X} keeps the game's rig: {}", reinterpret_cast<uintptr_t>(g_curPs),
                             !p.ps ? std::string("the smooth room light patch does not apply")
                             : !bs || !ls ? std::string("a map's size is not known this frame")
                                          : std::format("directional maps of {:.0f} x {:.0f} (only 64 x 64 is known), room map {:.0f} x {:.0f}", b[0], b[1], lm[0], lm[1])));
    }
    lightMap->Release();
    if (!scaled) return keep(4);
    // A door or window set in its wall spans two rooms: the smooth read (a B-spline over 4 texels, +-2 m) mixed the room
    // behind the wall into the faces on this side (F7 capture, 07/10: a sconce's room at ~41% on the dark room's door frame).
    // The game's rig (one room, the camera's side) lights it, as before Apex. With the wall mask the read keeps to the pixel's
    // side of every wall, so only an object at an opening light passes through stays on the rig (on an outside wall's line it
    // does not: the texels outside the house add nothing to the smooth read)
    // A door between two rooms: each face reads the light kSideM in front of it, in the room it looks into (the
    // shader's side read), so the two faces can differ. In F7 captures a glazed door on the rig
    // drew near black beside its sconce-lit wall (the rig evaluates its lamps at the door's centre, in the wall: edge-on, N.L ~ 0),
    // and the doors read smooth at the wall line took the far room's light on both faces. At 0.75 m the B-spline's taps
    // across the door's own wall line weigh about 7% where the edge is open (glass) and 0 where the wall mask closes it.
    float side[4] = {};
    if (const int wk = g_curVsInfo->patched.worldK; wk >= 0) {
        float wm[5][4], uv[2] = {};
        int inWall = SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(wk), &wm[0][0], 5)) ? SetInWall(wm, size[0], size[1], uv) : 0;
        // (only at an opening: a curtain or a cupboard against a wall also sits on a tile edge, and keeps its smooth read in place)
        if (inWall == 2 && wallMask && p.indoor.sideConst >= 0 && g_curVsInfo->lmRow[0] >= 0 && g_curVsInfo->lmRow[1] >= 0 &&
            LevelLightShare::OpeningNear(maskKey, uv[0], uv[1], 0.12f)) {
            float rx[4], ry[4];
            if (SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_curVsInfo->lmRow[0]), rx, 1)) &&
                SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_curVsInfo->lmRow[1]), ry, 1))) {
                constexpr float kSideM = 0.75f; // as the windows' outdoor read (DrawWindowOutdoor)
                side[0] = kSideM * rx[0], side[1] = kSideM * ry[0], side[2] = kSideM * rx[2], side[3] = kSideM * ry[2];
                inWall = 0;
                ApexUtil::CountOne(g_doorsPerSide);
            }
        }
        if (inWall && wallMask && (inWall == 1 || !LevelLightShare::OpeningNear(maskKey, uv[0], uv[1], 0.12f))) {
            inWall = 0;
            ApexUtil::CountOne(g_indoorWallsSmooth);
        }
        if (inWall) {
            if (g_doorsKept.fetch_add(1, std::memory_order_relaxed) == 0 && !g_doorsLogged.exchange(true))
                LOG_INFO("[LotLightBridge] Indoor smooth light: doors and windows set in a wall keep the game's room light");
            return keep(5);
        }
    } else if (g_doorsNoWorld.fetch_add(1, std::memory_order_relaxed) == 0 && !g_doorsNoWorldLogged.exchange(true))
        LOG_INFO("[LotLightBridge] Indoor smooth light: an object shader with no world triple (doors in it cannot be told apart)");
    // The rig's lights for the diffuse chain (ShaderPatches::PatchIndoorBasis diffuseConst): its unlit-room lights (fill,
    // [NoLight], as the furniture guard has just turned them with Brightness and Blue tint) and 0 for its lamps, which
    // the basis light holds per pixel (so a lamp never counts twice and its light stays smooth across the object). The
    // vertex lights are zeroed as before: the game moves overflow lamps there, and the basis maps hold those too.
    float rig[8][4] = {}, unlit[4][4] = {}, oldVl[4][4] = {};
    // shortcut: stairs and window copies keep strength 1, raise them if a stair looks dark beside furniture
    const float zero[4][4] = {}, strength[4] = {TerrainLightingPolicy::FurnitureLampGain(g_night.load(std::memory_order_relaxed)), 0, 0, 0};
    if (SUCCEEDED(dev->GetPixelShaderConstantF(0, &rig[0][0], 8)))
        for (int k = 0; k < 4; k++)
            if (UnlitRooms::IsUnlitLight(rig[4 + k], rig[k])) std::memcpy(unlit[k], rig[4 + k], sizeof unlit[k]);
    const int vl = g_curVsInfo->patched.vertexLight;
    float cubeColour[3];
    UnlitRooms::FurnitureCubeColour(cubeColour);
    // Rooms at Night: the ambient cube towards grey, then x the room's colour (always set: (1, 1, 1, 1) = as it is)
    const float tint[4] = {UnlitRooms::FurnitureTint(), cubeColour[0], cubeColour[1], cubeColour[2]};
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind b0(dev, p.indoor.firstSampler, basis[0]), b1(dev, p.indoor.firstSampler + 1, basis[1]);
        SamplerBind b2(dev, p.indoor.firstSampler + 2, basis[2]), b3(dev, p.indoor.firstSampler + 3, basis[3]);
        std::optional<WallMaskBind> maskBind;
        if (wallMask) maskBind.emplace(dev, static_cast<DWORD>(p.indoor.maskSampler), wallMask);
        PsConstRun consts(dev); // (PatchIndoorBasis: all within cS .. cS + 13)
        consts.Add(p.indoor.strengthConst, strength, 1);
        consts.Add(p.indoor.sizeConst, size, 1);
        if (p.indoor.diffuseConst >= 0) consts.Add(static_cast<UINT>(p.indoor.diffuseConst), &unlit[0][0], 4);
        if (p.indoor.tintConst >= 0) consts.Add(static_cast<UINT>(p.indoor.tintConst), tint, 1);
        if (p.indoor.sideConst >= 0) consts.Add(static_cast<UINT>(p.indoor.sideConst), side, 1); // 0: not set in a wall, read where it is
        consts.Set();
        if (vl >= 0) {
            dev->GetVertexShaderConstantF(static_cast<UINT>(vl), &oldVl[0][0], 4);
            SetVsConst(dev, static_cast<UINT>(vl), &zero[0][0], 4);
        }
        SetPs(dev, p.ps);
        draw();
        SetPs(dev, original);
        if (vl >= 0) SetVsConst(dev, static_cast<UINT>(vl), &oldVl[0][0], 4);
        consts.Restore();
    }
    g_traceA = TraceA{lightMapPtr, reinterpret_cast<uintptr_t>(basis[0]), size[0], size[1]};
    g_inOwnCall = false;
    ApexUtil::CountOne(g_indoorDrawn);
    ApexUtil::CountOne(g_indoorWhy[6]);
    return true;
}

template <typename DrawFn> bool DrawSnowRelief(IDirect3DDevice9* dev, DrawFn draw) {
    return DrawSnowOnObject(dev, draw, g_snowReliefPs, "Snow with relief (stairs)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchSnowRelief(t, pp.snow); },
                            2.0f, g_snowReliefDrawn);
}

// Recognized ExteriorWall variants only: lamp RGB gains a daytime contribution.
// ExteriorWall shaders derive output alpha from final luminance; that alpha is the game's bloom mask. Raising cK.x for
// RGB therefore also raised bloom on the whole wall/foundation. Keep the game's alpha, and apply Apex's gain only to RGB
// (found and validated by idavidveiga's fork, 04/10: a white bloom wash over lit walls and foundations).
std::atomic<int> g_wallDrawn{0};
std::atomic<int> g_wallBloomPreserved{0};
std::atomic<int> g_wallBloomFallback{0};
template <typename DrawFn> bool DrawWallGain(IDirect3DDevice9* dev, DrawFn draw) {
    const float gain = g_wallGain.load(std::memory_order_relaxed);
    if (!g_wallEnabled.load(std::memory_order_relaxed)) return false;
    // (2.15.3) the last wall shader's constant register (found entries only: the map only grows, Shutdown clears it and
    // moves g_patchedGen)
    static IDirect3DPixelShader9* s_ps = nullptr;
    static DWORD s_reg = 0;
    static uint32_t s_gen = 0;
    if (s_ps != g_curPs || s_gen != g_patchedGen) {
        const auto found = g_wallConst.find(g_curPs);
        if (found == g_wallConst.end()) return false;
        s_ps = g_curPs, s_reg = found->second, s_gen = g_patchedGen;
    }
    const DWORD reg = s_reg;

    float c[4], old[4];
    if (FAILED(dev->GetPixelShaderConstantF(reg, old, 1))) return false;
    if (!ApexMath::IsFinite(old[0]) || old[0] < 0) return false;
    g_nativeWallScale.store(old[0], std::memory_order_relaxed); // the walls' native lamp scale, which the reach law gives objects too (NativeWallScale)
    const DWORD drawTick = g_lotDrawTick;
    g_nativeWallTick.store(drawTick ? drawTick : 1, std::memory_order_release);
    std::memcpy(c, old, sizeof(c));
    c[0] = TerrainLightingPolicy::WallLampScale(old[0], g_night.load(std::memory_order_relaxed), gain);
    // the outdoor scale of the relit wall atlas (RtOutdoorLamps::ScaleOf): the wall's lamp light past 1, as the ground beside
    // it shows it (a copy of the shader multiplies the atlas read by it; the bloom pass keeps the game's shader)
    IDirect3DTexture9* scale = nullptr;
    bool marksOnly = false; // (the room's own map shown: the indoor marks of its last relight, no outdoor scale)
    const void* scaleMapTex = nullptr; // (the bound map, compared only: IndoorRoomsOf)
    PatchedPs* sp = nullptr;
    if (RtOutdoorLamps::Enabled()) {
        sp = &PatchedFor(dev, g_wallScalePs, "Outside wall (outdoor scale)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchWallScale(t, pp.wall); });
        if (sp->ps) {
            IDirect3DBaseTexture9* map = nullptr;
            D3D9Hooks::GetBoundTexture(dev, sp->wall.mapSampler, &map);
            // the outdoor scale at night (by day lamps are off: the wall as before); the indoor marks at every hour, by day with no
            // outdoor scale (marksOnly: x 1, so the outside texels draw as the game's)
            scale = g_night.load(std::memory_order_relaxed) > 0.0f ? RtOutdoorLamps::ScaleOf(map) : nullptr;
            if (!scale && sp->wall.indoor) {
                RtOutdoorLamps::IndoorRooms probe;
                IDirect3DTexture9* const own = RtOutdoorLamps::ScaleOf(map);
                scale = own && RtOutdoorLamps::IndoorRoomsOf(map, probe) ? own : RtOutdoorLamps::IndoorFlagsOf(map);
                marksOnly = scale != nullptr;
            }
            scaleMapTex = map;
            if (map) map->Release();
        }
    }
    if (c[0] == old[0] && !scale) return false; // unchanged lamp scale: retain the native draw
    float oldQ[4] = {}, oldAmb[4] = {};
    std::optional<SamplerBind> scaleMap;
    std::optional<IndoorRoomsBind> roomsBind;
    const auto scaledPs = [&]() {
        if (!scale) return;
        dev->GetPixelShaderConstantF(sp->wall.constReg, oldQ, 1);
        // (y: 1 the indoor texels take the room's light, at every hour as the room below does: the room's own map, read here in the
        // same frame as its own draw, IndoorPick rooms; 0 without the rooms' maps; z: 1 the bound scale holds no fall-off ratio in its .z).
        // Gated by the night level, the attic kept the outside light (no lamp, the sky) at hours the room below was lit
        // (at 5.65 h, lamps on, sky night 0)
        RtOutdoorLamps::IndoorRooms in;
        const bool indoor = sp->wall.indoor && sp->wall.roomSampler >= 0 && RtOutdoorLamps::IndoorRoomsOf(scaleMapTex, in);
        const float q[4] = {marksOnly ? 0.0f : RtOutdoorLamps::kScaleLog2, indoor ? 1.0f : 0.0f, in.ratio ? 0.0f : 1.0f, 0.0f};
        SetPsConst(dev, sp->wall.constReg, q, 1);
        if (sp->wall.indoor) dev->GetPixelShaderConstantF(sp->wall.ambConst, oldAmb, 1), SetPsConst(dev, sp->wall.ambConst, in.amb[0], 1);
        if (indoor) roomsBind.emplace(dev, sp->wall.roomSampler, sp->wall.roomConst, in);
        scaleMap.emplace(dev, sp->wall.sampler, scale, D3DTEXF_NONE);
        SetPs(dev, sp->ps);
    };
    const auto gamePs = [&]() {
        if (!scale) return;
        SetPs(dev, g_curPs);
        scaleMap.reset();
        roomsBind.reset();
        SetPsConst(dev, sp->wall.constReg, oldQ, 1);
        if (sp->wall.indoor) SetPsConst(dev, sp->wall.ambConst, oldAmb, 1);
    };

    DWORD colorMask = 0, blend = FALSE, zWrite = FALSE, stencilWriteMask = 0;
    const bool haveStates =
        SUCCEEDED(dev->GetRenderState(D3DRS_COLORWRITEENABLE, &colorMask)) &&
        SUCCEEDED(dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)) &&
        SUCCEEDED(dev->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite)) &&
        SUCCEEDED(dev->GetRenderState(D3DRS_STENCILWRITEMASK, &stencilWriteMask));

    const DWORD alphaMask = colorMask & D3DCOLORWRITEENABLE_ALPHA;
    const DWORD rgbMask = colorMask & (D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);

    g_inOwnCall = true;
    if (haveStates && alphaMask && !blend) {
        // Pass 1 writes only the vanilla bloom alpha. It must not consume depth/stencil writes because pass 2 is the
        // actual wall draw for geometry state. Opaque ExteriorWall draws have blending off; blended variants deliberately
        // stay on the old one-pass path below rather than risk changing their compositing semantics.
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, alphaMask);
        if (zWrite) dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        if (stencilWriteMask) dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0);
        draw(); // game's original cK.x -> original bloom mask
        if (stencilWriteMask) dev->SetRenderState(D3DRS_STENCILWRITEMASK, stencilWriteMask);
        if (zWrite) dev->SetRenderState(D3DRS_ZWRITEENABLE, zWrite);

        // Pass 2 is the normal geometry write, but RGB only, with Apex's stronger baked lamp term.
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, rgbMask);
        SetPsConst(dev, reg, c, 1);
        scaledPs();
        draw();
        gamePs();
        SetPsConst(dev, reg, old, 1);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, colorMask);
        ApexUtil::CountOne(g_wallBloomPreserved);
    } else {
        // If the wall is blended, alpha is not writable, or a state query failed, preserve the exact previous behaviour.
        SetPsConst(dev, reg, c, 1);
        scaledPs();
        draw();
        gamePs();
        SetPsConst(dev, reg, old, 1);
        ApexUtil::CountOne(g_wallBloomFallback);
    }
    g_inOwnCall = false;
    ApexUtil::CountOne(g_wallDrawn);
    return true;
}

// Full-day bloom guard for the base-game cinema/theatre facade. The exact VS is BFFCCC56/1060. The main marquee
// uses D5ED0EF3/864; the narrow centre panel uses 4E570819/500 by day and the F7-captured 36F5E915/1296 at night.
// Every PS must still independently prove the isolated TS3 luminance-bloom threshold through BloomThresholdConst();
// changing that cK.x only suppresses bloom alpha and leaves RGB intact. The centre panel stays limited to <=4 primitives.
std::atomic<int> g_cinemaDayBloomSuppressed{0};
std::atomic<int> g_cinemaPanelDayBloomSuppressed{0};
template <typename DrawFn> bool DrawCinemaMarqueeDayBloomGuard(IDirect3DDevice9* dev, UINT primitiveCount, DrawFn draw) {
    if (!g_curVsInfo || !g_curVsInfo->cinemaMarqueeDay) return false;
    const auto it = g_cinemaMarqueeDayPs.find(g_curPs);
    if (it == g_cinemaMarqueeDayPs.end() || RigMode() != 2) return false;

    const bool panel = g_cinemaMarqueePanelDayPs.count(g_curPs) != 0;
    if (panel && primitiveCount > 4) return false;

    const DWORD thresholdConst = it->second;
    float old[4] = {};
    if (FAILED(dev->GetPixelShaderConstantF(thresholdConst, old, 1))) return false;
    // The captures use 1.3. Keep a generous TS3 material range, but fail closed if the constant has an unexpected state.
    if (!(old[0] >= 0.5f && old[0] <= 5.0f)) return false;

    float noBloom[4] = {1000.0f, old[1], old[2], old[3]};
    g_inOwnCall = true;
    SetPsConst(dev, thresholdConst, noBloom, 1);
    draw();
    SetPsConst(dev, thresholdConst, old, 1);
    g_inOwnCall = false;
    g_cinemaDayBloomSuppressed.fetch_add(1, std::memory_order_relaxed);
    if (panel) g_cinemaPanelDayBloomSuppressed.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// Light through doors and windows (08/10): the winter floors weight the atlas by 1 - the floor map's alpha too, as the summer
// outdoor floors do (DrawFloorAtlas), while the option is active. The snowy floor tiles' shader (DrawFloor) is weighted only
// with kSnowTileMask: turn it off if an F7 capture shows that shader drawing an indoor floor (indoor texels carry the
// game's own alpha, 1 - their brightness, 0x006A33DD, which would dim the atlas there).
constexpr bool kSnowTileMask = true;
// The atlas weight constant of a winter floor shader, (1, -1) = 1 - map alpha, (1, 0) = whole (as before)
void WinterAtlasWeight(const PatchedPs& p, bool allowed, float out[4]) {
    out[0] = 1.0f;
    out[1] = allowed && p.floor.maskAlpha && LevelLightShare::FloorWallsActive() && LevelLightShare::RealisticOpeningsActive() ? -1.0f : 0.0f;
    out[2] = out[3] = 0.0f;
}
void LogWinterMask(PatchedPs& p, const char* what) {
    if (p.floor.loggedMask) return;
    p.floor.loggedMask = true;
    LOG_INFO(std::format("[LotLightBridge] {}: shader {:08X} {} the walls' mask (the floor map's alpha)", what, reinterpret_cast<uintptr_t>(g_curPs),
                         p.floor.heightConst < 0 ? "CANNOT READ" : "reads"));
}
template <typename DrawFn> bool DrawFloor(IDirect3DDevice9* dev, DrawFn draw) {
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas) return false;
    const ShaderPatches::WorldY y = g_curVsInfo ? g_curVsInfo->worldY : ShaderPatches::WorldY{};
    // (2.15.3) with the indoor light on the ground active, the copies that take it (kinds 3 to 5 of g_floorShadePs)
    const bool exitOn = kFloorIndoorLight && LevelLightShare::IndoorLightOnGroundActive();
    PatchedPs& p = y.texcoord < 0 ? PatchedFor(dev, g_floorPs, "Floor", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchFloor(t, pp.floor); })
                   : exitOn       ? PatchedFor(dev, g_floorShadePs[FloorShadeKey(3, y)], "Floor (ground lamp shade, indoor light on the ground)",
                                               [y](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchFloor(t, pp.floor, y, true); })
                                  : PatchedFor(dev, g_floorShadePs[FloorShadeKey(0, y)], "Floor (ground lamp shade)",
                                               [y](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchFloor(t, pp.floor, y); });
    if (!p.ps) return false;
    if (p.floor.gainOnly) { // (a weather variant with all 16 samplers in use) at least the ground's gain, not the game's lamp scale
        IDirect3DPixelShader9* original = g_curPs;
        g_inOwnCall = true;
        {
            SetPs(dev, p.ps);
            ConstGain lampGain(dev, p.floor.scaleConst, FloorDayGain());
            if (LightProbe::Capturing()) g_objDrawInfo = "mod draw: winter floor tile | lamp scale only (no sampler for the atlas)";
            draw();
            g_objDrawInfo.clear();
            SetPs(dev, original);
        }
        g_inOwnCall = false;
        ApexUtil::CountOne(g_floorDrawn);
        return true;
    }
    LogWinterMask(p, "Snowy floor");
    float oldC[4] = {}, oldH[4] = {}, weight[4];
    WinterAtlasWeight(p, kSnowTileMask, weight);
    dev->GetPixelShaderConstantF(p.floor.atlasConst, oldC, 1);
    if (p.floor.heightConst >= 0) dev->GetPixelShaderConstantF(static_cast<UINT>(p.floor.heightConst), oldH, 1);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.floor.atlasSampler, atlas, D3DTEXF_NONE);
        SetPsConst(dev, p.floor.atlasConst, c, 1);
        if (p.floor.heightConst >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), weight, 1);
        FloorShadeBind shade(dev, p.floor, 8, 1.0f, exitOn && p.floor.exitLight); // world xz in TEXCOORD0.zw (IsFloorVs: rows c8 .. c10)
        SetPs(dev, p.ps);
        ConstGain lampGain(dev, p.floor.scaleConst, FloorDayGain()); // the lamp scale of max(map, atlas)
        if (LightProbe::Capturing()) g_objDrawInfo = "mod draw: winter floor tile | " + shade.Text();
        draw();
        g_objDrawInfo.clear();
        SetPs(dev, original);
        SetPsConst(dev, p.floor.atlasConst, oldC, 1);
        if (p.floor.heightConst >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), oldH, 1);
    }
    g_inOwnCall = false;
    ApexUtil::CountOne(g_floorDrawn);
    return true;
}

// Snow lying on lot floor tiles (LightProbe-m69): same max(room map, atlas) as the floors. Its TEXCOORD7 is world xz / 2,
// so the atlas scale is doubled.
template <typename DrawFn> bool DrawSnowFloor(IDirect3DDevice9* dev, DrawFn draw) {
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas) return false;
    // world y: none in the snow-on-floor vertex shaders of the precomp (tools/floor_shade_check), so no shade there for now
    const ShaderPatches::WorldY y = g_curVsInfo ? g_curVsInfo->worldY : ShaderPatches::WorldY{};
    const bool exitOn = kFloorIndoorLight && LevelLightShare::IndoorLightOnGroundActive(); // (2.15.3, as DrawFloor)
    PatchedPs& p = y.texcoord < 0 ? PatchedFor(dev, g_curSnowFloorTc == 0 ? g_snowFloorPs0 : g_snowFloorPs, "Snow on floors", [tc = g_curSnowFloorTc](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchSnowFloor(t, tc, pp.floor); })
                   : exitOn       ? PatchedFor(dev, g_floorShadePs[FloorShadeKey(g_curSnowFloorTc == 0 ? 4 : 5, y)], "Snow on floors (ground lamp shade, indoor light on the ground)",
                                               [tc = g_curSnowFloorTc, y](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchSnowFloor(t, tc, pp.floor, y, true); })
                                  : PatchedFor(dev, g_floorShadePs[FloorShadeKey(g_curSnowFloorTc == 0 ? 1 : 2, y)], "Snow on floors (ground lamp shade)",
                                               [tc = g_curSnowFloorTc, y](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchSnowFloor(t, tc, pp.floor, y); });
    if (!p.ps) return false;
    // the map it lights with must be a room light map (A8R8G8B8 managed: 32x64 in m69 / m71, 512x128 in m72), not a terrain map (DXT5)
    bool roomMap = false;
    IDirect3DBaseTexture9* map = nullptr;
    if (SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, p.floor.mapSampler, &map)) && map) {
        D3DSURFACE_DESC d{};
        // (Lamp lighting: Instant: a relit copy of Real-time outdoor lamps is a DEFAULT target: the game's map behind it decides;
        // Classic: the map itself)
        IDirect3DBaseTexture9* game = static_cast<IDirect3DBaseTexture9*>(const_cast<void*>(RtOutdoorLamps::GameMapOf(map)));
        if (game->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(game)->GetLevelDesc(0, &d)))
            roomMap = d.Format == D3DFMT_A8R8G8B8 && d.Pool != D3DPOOL_DEFAULT && d.Width <= 1024 && d.Height <= 1024;
        map->Release();
    }
    if (!roomMap) return false;
    LogWinterMask(p, "Snow on floors");
    const float half[4] = {c[0] * 2.0f, c[1] * 2.0f, c[2], c[3]};
    float oldC[4] = {}, oldH[4] = {}, weight[4];
    WinterAtlasWeight(p, true, weight); // snow lies outdoors only
    dev->GetPixelShaderConstantF(p.floor.atlasConst, oldC, 1);
    if (p.floor.heightConst >= 0) dev->GetPixelShaderConstantF(static_cast<UINT>(p.floor.heightConst), oldH, 1);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.floor.atlasSampler, atlas, D3DTEXF_NONE);
        SetPsConst(dev, p.floor.atlasConst, half, 1);
        if (p.floor.heightConst >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), weight, 1);
        FloorShadeBind shade(dev, p.floor, 8, 2.0f, exitOn && p.floor.exitLight); // world xz / 2 (IsSnowFloorVs: rows c8 .. c10)
        SetPs(dev, p.ps);
        ConstGain lampGain(dev, p.floor.scaleConst, FloorDayGain()); // the lamp scale of max(map, atlas)
        if (LightProbe::Capturing()) g_objDrawInfo = "mod draw: snow on a floor | " + shade.Text();
        draw();
        g_objDrawInfo.clear();
        SetPs(dev, original);
        SetPsConst(dev, p.floor.atlasConst, oldC, 1);
        if (p.floor.heightConst >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), oldH, 1);
    }
    g_inOwnCall = false;
    g_snowFloorDrawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// The lot terrain's room-map read at the floors' place: the game's terrain vertex shader puts the story's room light map up to 25 cm
// off where the floors and the solve lay it out, so the ground of a roofed room without a floor took the next room's light through
// their wall (a band along it). Its copy (ShaderPatches::PatchTerrainRoomMapUv) is bound for the draw. Null: not that shader
IDirect3DVertexShader9* TerrainUvVs(IDirect3DDevice9* dev) {
    if (g_inOwnCall || !g_curVs || !g_curVsInfo) return nullptr;
    VsInfo& i = *g_curVsInfo;
    if (i.terrainUv < 0) {
        i.terrainUv = 0;
        UINT size = 0;
        if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
            std::vector<DWORD> t(size / 4);
            if (SUCCEEDED(g_curVs->GetFunction(t.data(), &size)) && ShaderPatches::PatchTerrainRoomMapUv(t) && SUCCEEDED(dev->CreateVertexShader(t.data(), &i.terrainUvVs)) &&
                i.terrainUvVs) {
                i.terrainUv = 1;
                LOG_INFO(std::format("[LotLightBridge] Terrain: vertex shader {:08X} reads the room light map at the floors' place", reinterpret_cast<uintptr_t>(g_curVs)));
            }
        }
    }
    return i.terrainUvVs;
}
// The game's draw with the terrain copy bound in place of its vertex shader, when the shader still bound is the game's (a handler of
// OnDraw may have bound its own)
template <typename DrawFn> void WithTerrainUv(IDirect3DDevice9* dev, IDirect3DVertexShader9* copy, DrawFn draw) {
    IDirect3DVertexShader9* now = nullptr;
    if (copy) D3D9Hooks::SettleDeferredShaders(dev);
    if (copy && SUCCEEDED(dev->GetVertexShader(&now)) && now) now->Release();
    const bool swap = copy && now == g_curVs;
    if (swap) SetVs(dev, copy);
    draw();
    if (swap) SetVs(dev, g_curVs);
}

// Outdoor floors lit only by their baked floor map (summer; floor_atlas_table.h): the vertex shader gets a copy that
// also writes world xz to the first free TEXCOORD (7 or up: many floor vertex shaders already use 7), the pixel shader
// a copy with max(floor map, atlas) before the map's scale (ShaderPatches::PatchBakedAtlasPs), as the winter floors.
// The vertex shader copy lives in the shader's VsInfo (FloorVs).
std::map<int, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>> g_floorAtlasPs; // per TEXCOORD index
constexpr int kFloorExitKey = 64; // (2.15.3) g_floorAtlasPs: the copies with the indoor light on the ground, TEXCOORD + 64
std::atomic<int> g_floorAtlasDrawn{0};

template <typename DrawFn> bool DrawFloorAtlas(IDirect3DDevice9* dev, DrawFn draw) {
    float c[4];
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(c);
    if (!atlas || !g_curVs || !g_curVsInfo) return false;
    FloorVs& fv = g_curVsInfo->floor;
    if (!fv.tried) {
        fv.tried = true;
        UINT size = 0;
        if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
            std::vector<DWORD> t(size / 4);
            int tc = -1, wk = -1;
            if (SUCCEEDED(g_curVs->GetFunction(t.data(), &size)) && ShaderPatches::PatchObjectLampVs(t, false, &tc, &wk) && SUCCEEDED(dev->CreateVertexShader(t.data(), &fv.vs))) {
                fv.tc = tc;
                fv.worldConst = wk;
            }
            else
                fv.vs = nullptr;
        }
        LOG_INFO(std::format("[LotLightBridge] Outdoor floor: vertex shader {:08X} {} (TEXCOORD{})", reinterpret_cast<uintptr_t>(g_curVs), fv.vs ? "patched" : "without the expected pattern", fv.tc));
    }
    if (!fv.vs) return false;
    // (2.15.3) with the indoor light on the ground active, the copies that take it, kept under TEXCOORD + kFloorExitKey
    const bool exitOn = kFloorIndoorLight && LevelLightShare::IndoorLightOnGroundActive();
    PatchedPs& p = exitOn ? PatchedFor(dev, g_floorAtlasPs[fv.tc + kFloorExitKey], "Outdoor floor (indoor light on the ground)",
                                       [tc = fv.tc](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchBakedAtlasPs(t, tc, pp.floor, true, true); })
                          : PatchedFor(dev, g_floorAtlasPs[fv.tc], "Outdoor floor", [tc = fv.tc](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchBakedAtlasPs(t, tc, pp.floor); });
    if (!p.ps) return false;
    if (!p.floor.loggedMask) {
        p.floor.loggedMask = true;
        LOG_INFO(std::format("[LotLightBridge] Outdoor floor: shader {:08X} {} the walls' mask (the floor map's alpha)", reinterpret_cast<uintptr_t>(g_curPs), p.floor.maskAlpha ? "reads" : "CANNOT READ"));
    }
    // The atlas has no walls: it is weighted by 1 - the floor map's alpha, where level_light_share stores the share of the
    // lamps' light that walls block for the outdoor floor texels of upper stories (0 everywhere else, as the game has it:
    // the atlas stays whole). Without a readable alpha the weight constant is (1, 0): always 1.
    const float height[4] = {1.0f, p.floor.maskAlpha && LevelLightShare::FloorWallsActive() ? -1.0f : 0.0f, 0.0f, 0.0f};
    float oldC[4] = {}, oldH[4] = {};
    dev->GetPixelShaderConstantF(p.floor.atlasConst, oldC, 1);
    dev->GetPixelShaderConstantF(static_cast<UINT>(p.floor.heightConst), oldH, 1);
    IDirect3DPixelShader9* originalPs = g_curPs;
    IDirect3DVertexShader9* originalVs = g_curVs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, p.floor.atlasSampler, atlas, D3DTEXF_NONE);
        SetPsConst(dev, p.floor.atlasConst, c, 1);
        SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), height, 1);
        // story 0: max(map, atlas) x the lot's ground lamp shade (world x, z, y = the copy's TEXCOORDn.xyz)
        FloorShadeBind shade(dev, p.floor, fv.worldConst, 1.0f, exitOn && p.floor.exitLight);
        // the outdoor scale of the relit floor map (RtOutdoorLamps::ScaleOf; FloorPatch::outScaleSampler): x 1 without it
        IDirect3DTexture9* scale = nullptr;
        float oldQ[4] = {}, oldFloorAmb[4] = {};
        if (p.floor.outScaleSampler >= 0) {
            IDirect3DBaseTexture9* map = nullptr;
            D3D9Hooks::GetBoundTexture(dev, p.floor.mapSampler, &map);
            scale = RtOutdoorLamps::ScaleOf(map);
            const bool marksOnly = !scale && p.floor.indoor && (scale = RtOutdoorLamps::IndoorFlagsOf(map)) != nullptr; // (as DrawWallGain)
            RtOutdoorLamps::IndoorRooms in;
            const bool indoor = scale && p.floor.indoor && RtOutdoorLamps::IndoorRoomsOf(map, in) && RtOutdoorLamps::Enabled(); // (its texels carry their room's top row: amb[0])
            if (map) map->Release();
            dev->GetPixelShaderConstantF(static_cast<UINT>(p.floor.outScaleConst), oldQ, 1);
            const float q[4] = {scale && !marksOnly ? RtOutdoorLamps::kScaleLog2 : 0.0f, indoor ? 1.0f : 0.0f, 0.0f, 0.0f}; // (as DrawWallGain)
            if (p.floor.indoorConst >= 0)
                dev->GetPixelShaderConstantF(static_cast<UINT>(p.floor.indoorConst), oldFloorAmb, 1), SetPsConst(dev, static_cast<UINT>(p.floor.indoorConst), in.amb[0], 1);
            SetPsConst(dev, static_cast<UINT>(p.floor.outScaleConst), q, 1);
        }
        std::optional<SamplerBind> scaleMap;
        if (p.floor.outScaleSampler >= 0) scaleMap.emplace(dev, static_cast<DWORD>(p.floor.outScaleSampler), scale, D3DTEXF_NONE);
        SetVs(dev, fv.vs);
        SetPs(dev, p.ps);
        ConstGain lampGain(dev, p.floor.scaleConst, FloorDayGain()); // the lamp scale of max(map, atlas)
        if (LightProbe::Capturing())
            g_objDrawInfo = std::format("mod draw: outdoor floor | atlas weight 1 - floor map alpha: {} | {} | indoor light on the ground: {} | outdoor scale: {}",
                                        height[1] < 0.0f ? "on" : "off", shade.Text(), !exitOn ? "off" : p.floor.exitLight ? "on" : "no room in the shader",
                                        p.floor.outScaleSampler < 0 ? "no room in the shader" : scale ? "on" : "off (no relit copy)");
        draw();
        g_objDrawInfo.clear();
        SetPs(dev, originalPs);
        SetVs(dev, originalVs);
        SetPsConst(dev, p.floor.atlasConst, oldC, 1);
        SetPsConst(dev, static_cast<UINT>(p.floor.heightConst), oldH, 1);
        if (p.floor.outScaleSampler >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.outScaleConst), oldQ, 1);
        if (p.floor.outScaleSampler >= 0 && p.floor.indoorConst >= 0) SetPsConst(dev, static_cast<UINT>(p.floor.indoorConst), oldFloorAmb, 1);
    }
    g_inOwnCall = false;
    ApexUtil::CountOne(g_floorAtlasDrawn);
    return true;
}

// ---- Foliage. Trees and bushes (summer and winter) are lit per vertex: sun + 3 lamps per instance, N.L clamped at 0
// ("max r0, r0, cK.w"), so the side of a bush away from a lamp is black. Patched vertex shader (ShaderPatches::
// PatchFoliageVs): lamps get wrap lighting. Winter bushes also multiply the lamp light by the moon shadow (like the
// summer object shader fixed in DrawObjectRig): patched pixel shader (ShaderPatches::PatchLeafShadow) lifts that shadow
// to 1 at night. ----
// The patched copy of the current vertex shader (g_curVs / g_curVsInfo) when it is foliage
IDirect3DVertexShader9* FoliageVsFor(IDirect3DDevice9* dev, IDirect3DVertexShader9* vs) {
    if (!g_curVsInfo || g_curVsInfo->cls != 6) return nullptr;
    FoliageVs& f = g_curVsInfo->patched;
    if (!f.tried) {
        f.tried = true;
        const std::vector<DWORD> code = PatchedVsCode(vs, g_curVsInfo->cls, &f.sunConst, &f.lightScale);
        if (code.empty() || FAILED(dev->CreateVertexShader(code.data(), &f.vs))) f.vs = nullptr;
        LOG_INFO(std::format("[LotLightBridge] Foliage: vertex shader {:08X} {}{}", reinterpret_cast<uintptr_t>(vs), f.vs ? "patched" : "failed",
                             f.vs && f.sunConst >= 0 ? std::format(" (sun weight in oT2.w: sun c{}, scale c{})", f.sunConst, f.lightScale) : std::string()));
    }
    return f.vs;
}
// The per-vertex lamp copy of the current foliage vertex shader (switch foliage_vertex_lamps), made from the wrap copy
IDirect3DVertexShader9* FoliageVertexVsFor(IDirect3DDevice9* dev, IDirect3DVertexShader9* vs, int& base) {
    base = -1;
    if (!g_curVsInfo || g_curVsInfo->cls != 6) return nullptr;
    FoliageVs& f = g_curVsInfo->patched;
    if (!f.perVertexTried) {
        f.perVertexTried = true;
        int sun = -1, scale = -1; // (the same sun output as the wrap copy: f.sunConst / f.lightScale)
        std::vector<DWORD> code = PatchedVsCode(vs, g_curVsInfo->cls, &sun, &scale);
        std::vector<uint32_t> t(code.begin(), code.end());
        int b = -1;
        if (!code.empty() && FoliageVertexLamps::Patch(t, b) && SUCCEEDED(dev->CreateVertexShader(reinterpret_cast<const DWORD*>(t.data()), &f.perVertex))) f.perVertexBase = b;
        else f.perVertex = nullptr;
        // a refused shader (the wrap copy the patch read: FNV-1a, size), kept once in Apex Radiance\Censo as a fixture for the
        // offline check (tools/foliage_vertex_test); development builds only
        std::string refused;
        if (!f.perVertex) {
            uint32_t h = 2166136261u;
            for (DWORD d : code) h = (h ^ d) * 16777619u;
            const size_t bytes = code.size() * sizeof(DWORD);
            refused = std::format("not of the captured family ({}): left as before; code VS_{:08X} ({} bytes)", code.empty() ? "no wrap copy" : FoliageVertexLamps::LastRefusal(), h, bytes);
            if (DevSwitches::kCompiled) try {
                const std::filesystem::path dir = std::filesystem::path(ApexPaths::ApexDirectory()) / L"Censo";
                const std::filesystem::path file = dir / std::format("foliage_VS_{:08X}.bin", h);
                if (!code.empty() && !std::filesystem::exists(file)) {
                    std::filesystem::create_directories(dir);
                    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(bytes));
                }
            } catch (...) {
            }
        }
        LOG_INFO(std::format("[LotLightBridge] Foliage per-vertex lamps: vertex shader {:08X} {}", reinterpret_cast<uintptr_t>(vs),
                             f.perVertex ? std::format("patched (constants c{}..c{})", b, b + 81) : refused));
    }
    base = f.perVertexBase;
    return f.perVertex;
}

// The sun-only shadow's PS constant for the foliage draw in progress: sun colour x light scale x Sun Shadows' darkness
// (both from the game's VS constants), when its vertex shader copy writes the sun's weight to oT2.w
bool FoliageSunShare(IDirect3DDevice9* dev, float cS[4]) {
    if (g_foliageSunConst < 0 || g_foliageLightScale < 0) return false;
    float sun[4], scale[4];
    if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_foliageSunConst), sun, 1)) ||
        FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_foliageLightScale), scale, 1)))
        return false;
    // Darkness ramps in over the first night levels: below 0.01 foliage keeps the game's full shadow, so no jump at dusk
    const float ramp = std::clamp((g_skyNight.load(std::memory_order_relaxed) - 0.01f) * 10.0f, 0.0f, 1.0f);
    const float k = scale[0] * std::lerp(1.0f, SunShadows::ShadowDarkness(), ramp);
    cS[0] = sun[0] * k, cS[1] = sun[1] * k, cS[2] = sun[2] * k, cS[3] = 0.0f;
    return true;
}
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_leafSplitPs; // PatchLeafSunSplit copies
std::atomic<int> g_leafSplitDrawn{0}; // foliage draws with the moon shadow on the moon only (status)

template <typename DrawFn> bool DrawLeafShadow(IDirect3DDevice9* dev, DrawFn draw) {
    const float night = g_skyNight.load(std::memory_order_relaxed);
    if (!g_objectFix.load(std::memory_order_relaxed) || night <= 0.01f) return false;
    // Moon shadow on the moon's share only: lamp light keeps all of its own (else the lift below, which drops the moon shadow)
    if (float cS[4]; FoliageSunShare(dev, cS)) {
        PatchedPs& q = PatchedFor(dev, g_leafSplitPs, "Foliage (moon shadow on the moon only)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchLeafSunSplit(t, pp.nightConst); });
        if (q.ps) {
            float oldC[4] = {};
            dev->GetPixelShaderConstantF(q.nightConst, oldC, 1);
            IDirect3DPixelShader9* original = g_curPs;
            g_inOwnCall = true;
            SetPsConst(dev, q.nightConst, cS, 1);
            SetPs(dev, q.ps);
            draw();
            SetPs(dev, original);
            SetPsConst(dev, q.nightConst, oldC, 1);
            g_inOwnCall = false;
            ApexUtil::CountOne(g_leafSplitDrawn);
            return true;
        }
    }
    PatchedPs& p = PatchedFor(dev, g_leafPs, "Foliage (moon shadow)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchLeafShadow(t, pp.nightConst); });
    if (!p.ps) return false;
    float oldC[4] = {};
    dev->GetPixelShaderConstantF(p.nightConst, oldC, 1);
    const float c[4] = {night, 0, 0, 0};
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPsConst(dev, p.nightConst, c, 1);
    SetPs(dev, p.ps);
    draw();
    SetPs(dev, original);
    SetPsConst(dev, p.nightConst, oldC, 1);
    g_inOwnCall = false;
    ApexUtil::CountOne(g_leafDrawn);
    return true;
}

// ---- Snowy roofs (shader_ids.h kRoofSnowPs): the winter roof shader has no lamp light and is too big to
// rewrite (snow relief noise). After the game draws it, an additive pass (roof_snow_lamps_ps.hlsl) on the same geometry
// adds the nearby lamps on the same snowy albedo. ----
IDirect3DPixelShader9* g_roofSnowPs = nullptr;
bool g_roofSnowTried = false;

template <typename DrawFn> bool DrawRoofSnow(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_roofFix.load(std::memory_order_relaxed)) return false;
    if (!g_roofSnowPs && !g_roofSnowTried) {
        g_roofSnowTried = true;
        const std::string err = CompilePs(dev, kRoofSnowPsId, &g_roofSnowPs);
        LOG_INFO("[LotLightBridge] Snowy roofs: " + (err.empty() ? std::string("active") : err));
    }
    if (!g_roofSnowPs) return false;
    float world[12], vs15[4];
    if (FAILED(dev->GetVertexShaderConstantF(8, world, 3)) || FAILED(dev->GetVertexShaderConstantF(15, vs15, 1))) return false;
    g_inOwnCall = true;
    draw(); // the game's roof, unchanged
    const int picked = SelectLamps(world[3], world[11], 80.0f);
    if (picked > 0 && ApexMath::Fabs(vs15[0]) > 1e-6f) {
        float consts[34][4] = {};
        std::memcpy(consts, g_lampData, sizeof(float) * 4 * 33);
        consts[32][0] = g_roofStrength.load(std::memory_order_relaxed) * TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)); // x the daytime curve (12/10)
        consts[32][1] = static_cast<float>(picked);
        consts[33][0] = vs15[0]; // COLOR0 = world xz / VS c15.x
        float saved[34][4];
        dev->GetPixelShaderConstantF(20, &saved[0][0], 34);
        constexpr D3DRENDERSTATETYPE kRs[8] = {D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_ZWRITEENABLE, D3DRS_ALPHATESTENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SEPARATEALPHABLENDENABLE};
        const DWORD set[8] = {TRUE, D3DBLEND_ONE, D3DBLEND_ONE, D3DBLENDOP_ADD, FALSE, FALSE, 0x7, FALSE};
        DWORD rs[8];
        for (int i = 0; i < 8; i++) dev->GetRenderState(kRs[i], &rs[i]);
        for (int i = 0; i < 8; i++) dev->SetRenderState(kRs[i], set[i]);
        IDirect3DPixelShader9* original = g_curPs;
        SetPs(dev, g_roofSnowPs);
        SetPsConst(dev, 20, &consts[0][0], 34);
        draw();
        SetPsConst(dev, 20, &saved[0][0], 34);
        SetPs(dev, original);
        for (int i = 7; i >= 0; i--) dev->SetRenderState(kRs[i], rs[i]);
        g_roofSnowDrawn.fetch_add(1, std::memory_order_relaxed);
    }
    g_inOwnCall = false;
    return true;
}

// Draws an outdoor object with the moon-shadow-free shader (c3.x = night level), then restores the game state.
template <typename DrawFn> bool DrawObjectRig(IDirect3DDevice9* dev, DrawFn draw) {
    const float night = g_skyNight.load(std::memory_order_relaxed);
    if (!g_objectFix.load(std::memory_order_relaxed) || night <= 0.01f) return false;
    if (float cS[4]; FoliageSunShare(dev, cS)) { // moon shadow on the moon's share only (kObjectRigHlsl SPLIT)
        if (!g_objectSplitPs && !g_objectSplitTried) {
            g_objectSplitTried = true;
            const std::string err = CompilePs(dev, kObjectRigSplitPsId, &g_objectSplitPs);
            LOG_INFO("[LotLightBridge] Object shadow on the moon only: " + (err.empty() ? std::string("active") : err));
        }
        if (g_objectSplitPs) {
            float oldC4[4] = {};
            dev->GetPixelShaderConstantF(4, oldC4, 1);
            IDirect3DPixelShader9* original = g_curPs;
            g_inOwnCall = true;
            SetPs(dev, g_objectSplitPs);
            SetPsConst(dev, 4, cS, 1);
            draw();
            SetPsConst(dev, 4, oldC4, 1);
            SetPs(dev, original);
            g_inOwnCall = false;
            ApexUtil::CountOne(g_objectDrawn);
            ApexUtil::CountOne(g_leafSplitDrawn);
            return true;
        }
    }
    EnsureObjectReplacement(dev);
    if (!g_objectPs) return false;
    float oldC3[4] = {};
    dev->GetPixelShaderConstantF(3, oldC3, 1);
    const float c3[4] = {night, 0, 0, 0};
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPs(dev, g_objectPs);
    SetPsConst(dev, 3, c3, 1);
    draw();
    SetPsConst(dev, 3, oldC3, 1);
    SetPs(dev, original);
    g_inOwnCall = false;
    ApexUtil::CountOne(g_objectDrawn);
    return true;
}

// ---- Shadows on trees (Sun Shadows "Shadows on trees"; FoliageVertexLamps::PatchTreeShadowVs / PatchTreeShadowPs).
// The frame's shadow map is the depth texture on s5 of the draws whose pixel shader reads it (bushes, roofs, the lot pass,
// water, the game's shadowed tree variants); it is used only in the frame it was seen in or the next one, and forgotten
// before a Reset (render thread; the game owns it, no reference is kept). Its filter is kept as the game had it there.
IDirect3DBaseTexture9* g_sunShadowMap = nullptr;
UINT g_sunShadowSize = 0;
uint32_t g_sunShadowFrame = 0;
DWORD g_sunShadowFilter = D3DTEXF_LINEAR;
int g_foliagePvTop = -1; // the per-vertex lamp copy's last constant for the foliage draw in progress (-1: none)
std::atomic<long> g_treeShadowDrawn{0};
// (log) the draws among them that took the origin the game bound for its shadowed foliage, and its largest distance from
// the eye read from the camera since the last line (m; render thread)
std::atomic<long> g_treeShadowGameOrigin{0};
float g_foliageGameOriginDrift = 0.0f;
std::atomic<long> g_treeShadowCorrected{0}; // (log) the others, with the drift correction on the tree draw's own instances
// tree draws that kept the game's shaders, by cause (log): no shadow map seen yet, none in this frame or the last, a vertex
// shader that takes no shadow position, a pixel shader the patch refused (most: not a tree, or one already shadowed), no
// light matrix or camera
std::atomic<long> g_treeShadowNoMap{0}, g_treeShadowStale{0}, g_treeShadowNoVsOut{0}, g_treeShadowNotPatched{0}, g_treeShadowNoMatrix{0};
// (log) draws into the shadow map, sampled one frame in 120: all of them, and the instanced foliage ones (class 6)
std::atomic<long> g_shadowPassDraws{0}, g_shadowPassFoliage{0};
// The light matrix's layout in the store against the registers of a game's shadowed foliage draw: 0 not seen yet (rows
// assumed), 1 rows, 2 transposed; mismatches counted (log)
int g_lightMatrixLayout = 0;
long g_lightMatrixMismatch = 0;
void LogTreeShadow() {
    static DWORD s_logged = 0;
    const DWORD now = GetTickCount();
    if (now - s_logged < 30000) return;
    s_logged = now;
    LOG_INFO(std::format("[Foliage] Shadows on trees: {} draws with it; kept the game's: {} no shadow map seen, {} not seen this frame, {} vertex shader "
                         "without a shadow position, {} pixel shader not patched, {} no light matrix or camera; shadow map {}x{}; light matrix {} ({} mismatches); "
                         "draws into it (one frame in 120): {} ({} instanced foliage); {} with the game's foliage origin (at most {:.2f} m from the read eye), {} with the drift correction (up to {:.2f} m)",
                         g_treeShadowDrawn.load(), g_treeShadowNoMap.load(), g_treeShadowStale.load(), g_treeShadowNoVsOut.load(), g_treeShadowNotPatched.load(),
                         g_treeShadowNoMatrix.load(), g_sunShadowSize, g_sunShadowSize,
                         g_lightMatrixLayout == 1 ? "rows" : g_lightMatrixLayout == 2 ? "transposed" : "not checked yet (rows assumed)", g_lightMatrixMismatch,
                         g_shadowPassDraws.load(), g_shadowPassFoliage.load(), g_treeShadowGameOrigin.load(), std::exchange(g_foliageGameOriginDrift, 0.0f),
                         g_treeShadowCorrected.load(), g_eyeDriftMax.load(std::memory_order_relaxed)));
}
// (log) a draw into the shadow map, one frame in 120; each vertex shader drawing into it is named once (with whether it
// reads per-instance constants c0[a0]: an instanced caster such as trees)
void NoteShadowPassDraw(IDirect3DDevice9* dev) {
    // (only a map seen bound this frame or the last: an older pointer may be a texture the game released)
    if (!g_sunShadowMap || (g_roomMapFrame % 120) != 0 || g_roomMapFrame - g_sunShadowFrame > 1) return;
    static IDirect3DBaseTexture9* s_for = nullptr;
    static IDirect3DSurface9* s_surf = nullptr; // compared by address only (the game owns it)
    if (s_for != g_sunShadowMap) {
        s_for = g_sunShadowMap, s_surf = nullptr;
        IDirect3DSurface9* s = nullptr;
        if (SUCCEEDED(static_cast<IDirect3DTexture9*>(g_sunShadowMap)->GetSurfaceLevel(0, &s)) && s) s_surf = s, s->Release();
    }
    IDirect3DSurface9* ds = nullptr;
    if (!s_surf || FAILED(dev->GetDepthStencilSurface(&ds)) || !ds) return;
    const bool shadowPass = ds == s_surf;
    ds->Release();
    if (!shadowPass) return;
    g_shadowPassDraws.fetch_add(1, std::memory_order_relaxed);
    if (g_curVsIsFoliage) g_shadowPassFoliage.fetch_add(1, std::memory_order_relaxed);
    static std::unordered_map<IDirect3DVertexShader9*, bool> s_seen;
    if (!g_curVs || s_seen.size() > 64 || s_seen.count(g_curVs)) return;
    UINT size = 0;
    std::vector<DWORD> t;
    if (SUCCEEDED(g_curVs->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536 && size % 4 == 0) {
        t.resize(size / 4);
        if (FAILED(g_curVs->GetFunction(t.data(), &size))) t.clear();
    }
    bool instanced = false; // a constant source with relative addressing (0x2000) on c0..c2
    for (size_t i = 1; i < t.size() && !instanced; i++) {
        const DWORD d = t[i];
        instanced = (d & 0x80000000u) && (d & 0x2000u) && (((d >> 28) & 7) | (((d >> 11) & 3) << 3)) == 2 && (d & 0x7FF) <= 2;
    }
    uint32_t h = 2166136261u;
    for (DWORD v : t) h = (h ^ v) * 16777619u;
    s_seen.emplace(g_curVs, instanced);
    LOG_INFO(std::format("[Foliage] Shadow pass vertex shader VS_{:08X} ({} bytes){}{}", h, size, instanced ? ": instanced (c0[a0])" : "", g_curVsIsFoliage ? ", foliage" : ""));
}
void ForgetSunShadow(IDirect3DDevice9*) { g_sunShadowMap = nullptr; }
void NoteSunShadow(IDirect3DDevice9* dev) {
    static const bool s_registered = (RenderCallbacks::preReset.Add(ForgetSunShadow), true);
    (void)s_registered;
    IDirect3DBaseTexture9* t = nullptr;
    if (FAILED(D3D9Hooks::GetBoundTexture(dev, 5, &t)) || !t) return;
    if (t != g_sunShadowMap && t->GetType() == D3DRTYPE_TEXTURE) {
        D3DSURFACE_DESC d{};
        const bool depth = SUCCEEDED(static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d)) &&
                           (d.Format == D3DFMT_D24S8 || d.Format == D3DFMT_D24X8 || d.Format == D3DFMT_D16 || d.Format == D3DFMT_D24FS8 || d.Format == D3DFMT_D32);
        if (depth && d.Width >= 256 && d.Width == d.Height) {
            DWORD filter = D3DTEXF_LINEAR; // the game's filter for its own shadow reads (hardware PCF when linear)
            dev->GetSamplerState(5, D3DSAMP_MAGFILTER, &filter);
            if (!g_sunShadowMap) LOG_INFO(std::format("[Foliage] Sun shadow map seen: {}x{} (format {}, filter {})", d.Width, d.Height, static_cast<int>(d.Format), filter));
            g_sunShadowMap = t, g_sunShadowSize = d.Width, g_sunShadowFilter = filter == D3DTEXF_POINT ? D3DTEXF_POINT : D3DTEXF_LINEAR;
        }
    }
    if (t == g_sunShadowMap) g_sunShadowFrame = g_roomMapFrame;
    t->Release();
}
std::vector<DWORD> ShaderTokens(IUnknown* s, bool vertex) {
    UINT size = 0;
    std::vector<DWORD> t;
    const auto get = [&](void* data) {
        return vertex ? static_cast<IDirect3DVertexShader9*>(s)->GetFunction(data, &size) : static_cast<IDirect3DPixelShader9*>(s)->GetFunction(data, &size);
    };
    if (s && SUCCEEDED(get(nullptr)) && size >= 8 && size <= 65536 && size % 4 == 0) {
        t.resize(size / 4);
        if (FAILED(get(t.data()))) t.clear();
    }
    return t;
}
// The patched copies, by the shader they were made from (shortcut: keyed by pointer like the other foliage copies; a game
// shader released and another created at its address would reuse the copy, which the game's tree shaders never are)
struct TreeShadowPs {
    IDirect3DPixelShader9* ps = nullptr;
    int base = -1;
    bool leaf = false, tried = false;
};
std::unordered_map<IDirect3DPixelShader9*, TreeShadowPs> g_treeShadowPs[2]; // [split]
std::unordered_map<IDirect3DVertexShader9*, IDirect3DVertexShader9*> g_treeShadowVs;
// Whether a vertex shader writes the shadow position oT5 (xyzw), as the game's shadowed foliage does: the constant that
// holds its light matrix's row z (dp4 oT5.z, rA, cK), and the one that makes the camera-relative position a world one
// before it (add rA.xyz, rP, cE with rP the oPos position: the instances' origin), else -1
struct VsShadowRegs {
    int row = -1, eye = -1;
};
std::unordered_map<IDirect3DVertexShader9*, VsShadowRegs> g_vsShadowRegs;
VsShadowRegs VsShadowInfo(IDirect3DVertexShader9* vs) {
    if (!vs) return {};
    const auto it = g_vsShadowRegs.find(vs);
    if (it != g_vsShadowRegs.end()) return it->second;
    const std::vector<DWORD> t = ShaderTokens(vs, true);
    const auto type = [](DWORD r) { return ((r >> 28) & 7) | (((r >> 11) & 3) << 3); };
    const auto plain = [](DWORD r) { return !(r & 0x2000u) && !(r & 0x0F000000u) && ((r >> 16) & 0xFF) == 0xE4; }; // no a0, modifier or swizzle
    VsShadowRegs out;
    int pos = -1, added[32];
    std::fill(std::begin(added), std::end(added), -1); // per temp: cE of the "add rX.xyz, rP, cE" that last wrote its xyz
    for (size_t i = 1; i < t.size();) {
        const DWORD op = t[i] & 0xFFFF;
        if (op == 0xFFFF) break;
        const DWORD len = op == 0xFFFE ? (t[i] >> 16) & 0x7FFF : (t[i] >> 24) & 0xF;
        if (i + len >= t.size()) break;
        const DWORD d = len ? t[i + 1] : 0;
        if (op == 0x09 && len == 3) {
            const DWORD a = t[i + 2], c = t[i + 3];
            if (type(d) == 4 && (d & 0x7FF) == 0 && type(a) == 0) pos = static_cast<int>(a & 0x7FF); // dp4 oPos.c, rP, cK
            if (type(d) == 6 && (d & 0x7FF) == 5 && ((d >> 16) & 0xF) == 0x4 && type(c) == 2 && !(c & 0x2000u)) { // dp4 oT5.z, rA, cK
                out.row = static_cast<int>(c & 0x7FF);
                out.eye = type(a) == 0 && (a & 0x7FF) < 32 ? added[a & 0x7FF] : -1;
            }
        }
        if (op != 0x1F && op != 0x51 && op != 0xFFFE && len && type(d) == 0 && (d & 0x7FF) < 32 && ((d >> 16) & 0x7)) { // a write of a temp's xyz
            const DWORD a = len == 3 ? t[i + 2] : 0, c = len == 3 ? t[i + 3] : 0;
            added[d & 0x7FF] = op == 0x02 && len == 3 && ((d >> 16) & 0x7) == 0x7 && type(a) == 0 && plain(a) && static_cast<int>(a & 0x7FF) == pos && type(c) == 2 && plain(c)
                                   ? static_cast<int>(c & 0x7FF)
                                   : -1;
        }
        i += 1 + len;
    }
    g_vsShadowRegs.emplace(vs, out);
    return out;
}
// The instances' origin the game itself bound for a shadowed foliage draw this frame (cE above; the c0 of every instanced
// foliage draw of the frame are relative to it), for the large trees' shadow; and (log) the largest distance from the eye
// read from the game's camera. Render thread.
float g_foliageGameOrigin[3] = {};
uint32_t g_foliageGameOriginFrame = 0;
void NoteFoliageGameOrigin(IDirect3DDevice9* dev) {
    const int e = VsShadowInfo(g_curVs).eye;
    float v[4];
    if (e < 0 || e > 255 || FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(e), v, 1)) || !ApexMath::IsFinite(v[0] + v[1] + v[2])) return;
    std::memcpy(g_foliageGameOrigin, v, sizeof g_foliageGameOrigin);
    g_foliageGameOriginFrame = g_roomMapFrame;
}
// A game's shadowed foliage draw: its light matrix registers (rows x, y, z, w at c[K-2 .. K+1]) against the store's value
// tell the store's layout, once (both are the same matrix while the frame draws)
void CheckLightMatrixLayout(IDirect3DDevice9* dev) {
    if (g_lightMatrixLayout || g_lightMatrixMismatch > 1000) return;
    const int k = VsShadowInfo(g_curVs).row;
    float m[16], r[16];
    if (k < 2 || k > 254 || !SunShadows::LightMatrix(m) || FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(k - 2), r, 4))) return;
    float dRows = 0, dCols = 0, peak = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            dRows = std::max(dRows, std::fabs(r[i * 4 + j] - m[i * 4 + j])), dCols = std::max(dCols, std::fabs(r[i * 4 + j] - m[j * 4 + i])), peak = std::max(peak, std::fabs(m[i * 4 + j]));
    const float tol = 1e-4f * std::max(peak, 1e-6f);
    g_lightMatrixLayout = dRows <= tol ? 1 : dCols <= tol ? 2 : 0;
    if (!g_lightMatrixLayout) g_lightMatrixMismatch++;
    if (g_lightMatrixLayout || g_lightMatrixMismatch == 1)
        LOG_INFO(std::format("[Foliage] Shadows on trees: the store's light matrix against VS c{}..c{} of a shadowed foliage draw: {} (rows {:.3g}, transposed {:.3g})", k - 2, k + 1,
                             g_lightMatrixLayout == 1 ? "rows" : g_lightMatrixLayout == 2 ? "transposed" : "neither", dRows, dCols));
}
// Draws a large tree with the patched copies, the frame's shadow map on s5; false: as before
template <typename DrawFn> bool DrawTreeSunShadow(IDirect3DDevice9* dev, DrawFn draw) {
    if (!SunShadows::TreeReceive() || !g_curPs) return false;
    LogTreeShadow();
    if (!g_sunShadowMap) return g_treeShadowNoMap.fetch_add(1, std::memory_order_relaxed), false;
    if (g_roomMapFrame - g_sunShadowFrame > 1) return g_treeShadowStale.fetch_add(1, std::memory_order_relaxed), false;
    // the pixel shader first (most foliage draws are not trees, and those stop here)
    const bool split = g_foliageSunConst >= 0 && g_foliageLightScale >= 0;
    TreeShadowPs& e = g_treeShadowPs[split][g_curPs];
    if (!e.tried) {
        e.tried = true;
        std::vector<uint32_t> t;
        for (DWORD d : ShaderTokens(g_curPs, false)) t.push_back(d);
        int b = -1;
        bool leaf = false;
        if (!t.empty() && FoliageVertexLamps::PatchTreeShadowPs(t, b, split, leaf) && SUCCEEDED(dev->CreatePixelShader(reinterpret_cast<const DWORD*>(t.data()), &e.ps))) e.base = b, e.leaf = leaf;
        else e.ps = nullptr;
        if (e.ps) LOG_INFO(std::format("[Foliage] Tree pixel shader {:08X}: takes the shadow ({}{}, constants c{}..c{})", reinterpret_cast<uintptr_t>(g_curPs),
                                       leaf ? "leaves" : "trunk / frond", leaf && split ? ", sun share only" : "", b, b + (leaf && split ? 5 : 4)));
    }
    if (!e.ps) return g_treeShadowNotPatched.fetch_add(1, std::memory_order_relaxed), false;
    IDirect3DVertexShader9* vs = nullptr; // the bound one: Apex's foliage copy or the game's
    D3D9Hooks::SettleDeferredShaders(dev); // (a pending lazy restore leaves another fix's shader on the device)
    if (FAILED(dev->GetVertexShader(&vs)) || !vs) return g_treeShadowNoVsOut.fetch_add(1, std::memory_order_relaxed), false;
    vs->Release(); // (the device keeps its own reference while bound)
    auto [vit, fresh] = g_treeShadowVs.try_emplace(vs, nullptr);
    if (fresh) {
        std::vector<uint32_t> t;
        for (DWORD d : ShaderTokens(vs, true)) t.push_back(d);
        int b = -1;
        IDirect3DVertexShader9* copy = nullptr;
        if (!t.empty() && FoliageVertexLamps::PatchTreeShadowVs(t, b) && SUCCEEDED(dev->CreateVertexShader(reinterpret_cast<const DWORD*>(t.data()), &copy))) vit->second = copy;
        LOG_INFO(std::format("[Foliage] Tree vertex shader {:08X}: {}", reinterpret_cast<uintptr_t>(vs),
                             copy ? std::string("writes the shadow position (c250..c254)") : std::format("left as before ({})", FoliageVertexLamps::LastRefusal())));
    }
    // (the per-vertex lamp copy's constants must stay below c250)
    if (!vit->second || g_foliagePvTop >= FoliageVertexLamps::kTreeShadowVsBase) return g_treeShadowNoVsOut.fetch_add(1, std::memory_order_relaxed), false;
    float m[16], eye[3];
    // (a store matrix that never matched a shadowed bush's registers is not trusted)
    if ((!g_lightMatrixLayout && g_lightMatrixMismatch >= 3) || !SunShadows::LightMatrix(m) || !LotLightingMotion::CameraEye(eye))
        return g_treeShadowNoMatrix.fetch_add(1, std::memory_order_relaxed), false;
    // The instances' c0 are relative to the eye the game built them with, which lags the read one while the camera moves
    // (the store's WorldSpaceCameraPosition points at the same camera+0x60, 0x006E1958): the origin the game bound for its
    // shadowed foliage (bushes) earlier in this frame, by day and night, when it lies within 3 m of the read eye (the drift
    // seen is under 2 m: a farther one is another view's or a wrong read); else the drift correction run on this tree
    // draw's own instances (their c0 are relative to the same eye), else the read eye
    float drift = 0.0f;
    for (int k = 0; k < 3; k++) drift += (g_foliageGameOrigin[k] - eye[k]) * (g_foliageGameOrigin[k] - eye[k]);
    if (g_foliageGameOriginFrame && g_foliageGameOriginFrame == g_roomMapFrame && drift <= 3.0f * 3.0f) {
        std::memcpy(eye, g_foliageGameOrigin, sizeof g_foliageGameOrigin);
        g_foliageGameOriginDrift = std::max(g_foliageGameOriginDrift, ApexMath::Sqrt(drift));
        g_treeShadowGameOrigin.fetch_add(1, std::memory_order_relaxed);
    } else {
        FoliageCrown mesh;
        float c[81][4];
        if (FoliageMeshBox(dev, mesh) && SUCCEEDED(dev->GetVertexShaderConstantF(0, &c[0][0], 81))) {
            CorrectFoliageEye(c, std::clamp(mesh.instances, 1, 9), mesh, eye, std::max<DWORD>(GetTickCount(), 1));
            g_treeShadowCorrected.fetch_add(1, std::memory_order_relaxed);
        }
    }
    // depth bias: 5 cm on bark; 0.8 m on leaves (billboard cards: the card that casts and the one that receives do not line up)
    float vk[5][4];
    FoliageVertexLamps::TreeShadowVsConstants(m, g_lightMatrixLayout == 2, eye, e.leaf ? 0.8f : 0.05f, vk);
    // darkness as the ground's; leaves 3/4 of it (light through the crown); without the sun split the whole vertex light is
    // shadowed, so the shadow fades out with the night (lamps are never darkened)
    float D = SunShadows::ShadowDarkness();
    if (e.leaf) D *= 0.75f * (split ? 1.0f : 1.0f - std::clamp(g_skyNight.load(std::memory_order_relaxed), 0.0f, 1.0f));
    const float o = 0.5f / static_cast<float>(std::max<UINT>(g_sunShadowSize, 1));
    float pk[6][4] = {{-o, -o, 0, 0}, {o, -o, 0, 0}, {-o, o, 0, 0}, {o, o, 0, 0}, {D * 0.25f, -D, 0, 0}, {0, 0, 0, 0}};
    const UINT pn = e.leaf && split ? 6 : 5;
    if (pn == 6) {
        float sun[4], scale[4];
        if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_foliageSunConst), sun, 1)) ||
            FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_foliageLightScale), scale, 1)))
            return g_treeShadowNoMatrix.fetch_add(1, std::memory_order_relaxed), false;
        for (int c = 0; c < 3; c++) pk[5][c] = sun[c] * scale[0];
    }
    const UINT pBase = static_cast<UINT>(e.base), vBase = static_cast<UINT>(FoliageVertexLamps::kTreeShadowVsBase);
    float pSaved[6][4] = {}, vSaved[5][4] = {};
    if (FAILED(dev->GetPixelShaderConstantF(pBase, &pSaved[0][0], pn)) || FAILED(dev->GetVertexShaderConstantF(vBase, &vSaved[0][0], 5))) return false;
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        SamplerBind bind(dev, 5, g_sunShadowMap, D3DTEXF_NONE, g_sunShadowFilter);
        SetVs(dev, vit->second);
        SetPs(dev, e.ps);
        SetVsConst(dev, vBase, &vk[0][0], 5);
        SetPsConst(dev, pBase, &pk[0][0], pn);
        draw();
        SetPsConst(dev, pBase, &pSaved[0][0], pn);
        SetVsConst(dev, vBase, &vSaved[0][0], 5);
        SetPs(dev, original);
        SetVs(dev, vs);
    }
    g_inOwnCall = false;
    g_treeShadowDrawn.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// Returns the sampler that holds the chunk light map (0 = not a terrain chunk draw), the chunk key and its g_chunks entry
// (std::map: the reference stays valid; the caller no longer looks the key up a second time). `why` (light capture): why a
// draw was not taken.
DWORD RecordWorldChunk(IDirect3DDevice9* dev, std::pair<int, int>& key, ChunkTex*& chunk, UINT mapConst = 15, UINT fallbackConst = 15,
                       std::string* why = nullptr) {
    float c[16];
    if (FAILED(dev->GetVertexShaderConstantF(8, c, 3))) return 0; // c8..c10 = world matrix rows
    // The light map mapping (1/256, 1/256, 0.5, 0.5) in a constant this vertex shader reads: the others keep whatever an
    // earlier draw set. A sidewalk shader reading it at c14, with no known mapping constant, was checked at c15, which held
    // a previous terrain draw's mapping or not depending on the draw order: the sidewalk was lit or left dark as the
    // camera moved. A shader whose mapping constant is not known is checked at every constant it reads.
    const uint32_t reads = g_curVsInfo ? g_curVsInfo->constsRead : ~0u;
    const auto read = [&](UINT at) { return at >= 32 || (reads >> at & 1u); };
    const auto isMapping = [](const float* v) { return Near(v[0], 1.0f / 256.0f) && Near(v[1], 1.0f / 256.0f) && Near(v[2], 0.5f) && Near(v[3], 0.5f); };
    float m[4];
    const auto mapping = [&](UINT at) { return read(at) && SUCCEEDED(dev->GetVertexShaderConstantF(at, m, 1)) && isMapping(m); };
    bool mapped = mapping(mapConst) || (mapConst != fallbackConst && mapping(fallbackConst)), scanned = false;
    if (!mapped && g_curVsInfo && g_curVsInfo->worldMap < 0 && reads != ~0u) {
        float k[24][4];
        if (SUCCEEDED(dev->GetVertexShaderConstantF(8, &k[0][0], 24)))
            for (UINT at = 8; at < 32 && !mapped; at++) mapped = scanned = read(at) && isMapping(k[at - 8]);
    }
    if (!mapped) {
        if (why) *why = std::format("no light map mapping in the constants its VS reads (c{} first)", mapConst);
        return 0;
    }
    const std::pair<int, int> here = Key(c[3], c[11]);
    // found that way, only a draw placed at a chunk's centre (256 m chunks from 0): an object lit from the terrain map has its
    // own position there, and would make a chunk entry and a smoothed map of its own
    if (scanned && ((here.first - 128) % 256 || (here.second - 128) % 256)) {
        if (why) *why = std::format("placed at ({}, {}), not at a chunk's centre", here.first, here.second);
        return 0;
    }
    // The terrain light map is the 256x256 texture with few mips: the world file's map and a rebuilt one are both DXT5 with
    // 4 mips (the rebuild reads the render target back and CPU-encodes 4 mips into the same texture, 0x00C29AB6 ->
    // 0x00618CD0; research\perf2\chunkrelight.md 1.3, 512 DXT calls = 128 textures x 4 mips). Which sampler holds it
    // depends on the shader variant (s8 with 4 paint layers, s7 with 3, ...). The normal map is also 256x256 but has 9
    // mips and format Q8W8V8U8, the paint layers are 1024x1024.
    // Only the samplers this pixel shader declares: the game binds all of them for this draw, while the others may still
    // hold textures of earlier draws (another chunk's map). Unknown shader (not classified yet): every sampler, as before.
    const auto declared = g_worldSamplers.find(g_curPs);
    const uint16_t mask = declared != g_worldSamplers.end() ? declared->second : 0xFFFE;
    IDirect3DBaseTexture9* t = nullptr;
    DWORD sampler = 0, straySampler = 0;
    std::pair<int, int> strayOwner;
    for (DWORD s = 15; s >= 1 && !t; s--) {
        if (!(mask & (1u << s))) continue;
        IDirect3DBaseTexture9* cand = nullptr;
        if (FAILED(D3D9Hooks::GetBoundTexture(dev, s, &cand)) || !cand) continue;
        bool ok = cand->GetType() == D3DRTYPE_TEXTURE && cand->GetLevelCount() <= 5;
        if (ok) {
            D3DSURFACE_DESC d{};
            ok = SUCCEEDED(static_cast<IDirect3DTexture9*>(cand)->GetLevelDesc(0, &d)) && d.Width == 256 && d.Height == 256 && d.Format != D3DFMT_Q8W8V8U8;
        }
        // Already the map of another chunk (g_chunks holds a reference, so its address cannot belong to a new texture):
        // a leftover, not this chunk's map
        if (ok) {
            const auto owner = g_chunkOfTexture.find(cand);
            if (owner != g_chunkOfTexture.end() && owner->second != here) {
                ok = false;
                strayOwner = owner->second, straySampler = s;
                g_chunkStraySkipped.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (ok) {
            t = cand;
            sampler = s;
        }
        else cand->Release();
    }
    const auto known = g_chunks.find(here);
    if (!t) {
        // No map of this chunk bound: a chunk whose rebuilt map is known is drawn with it at the sampler this shader reads
        // its map from (else the game draws it with what it bound)
        const auto at = g_worldMapSampler.find(g_curPs);
        const bool own = known != g_chunks.end() && known->second.rebuilt && at != g_worldMapSampler.end();
        if ((why && !own) || (straySampler && !kPublicBuild)) {
            const std::string text = straySampler ? std::format("s{} holds the map of chunk ({}, {})", straySampler, strayOwner.first, strayOwner.second)
                                                  : std::string("no chunk light map in its samplers");
            if (why && !own) *why = std::format("chunk ({}, {}): {}", here.first, here.second, text);
            static int s_logged = 0; // (developer log) what a draw bound in place of its chunk's map
            if (straySampler && !kPublicBuild && s_logged < 30) {
                s_logged++;
                LOG_INFO(std::format("[LotLightBridge] Terrain chunk ({}, {}): {} (PS {:08X}); {}", here.first, here.second, text,
                                     reinterpret_cast<uintptr_t>(g_curPs), own ? std::format("its own rebuilt map drawn at s{}", at->second) : std::string("left to the game")));
            }
        }
        if (!own) return 0;
        key = here;
        chunk = &known->second;
        ApexUtil::CountOne(g_worldSeen);
        return at->second;
    }
    g_worldMapSampler[g_curPs] = sampler;
    key = here;
    auto& slot = known != g_chunks.end() ? known->second : g_chunks[key];
    // Two maps for one chunk: the world file's and the rebuilt one +0xD8, which the game renders with the current lamps.
    // Some variants of the terrain shader still read the world file's after a rebuild (the s2 variant of sidewalks and of
    // grass by the lots, while the paint layers read the rebuilt one at s3..s8), so the chunk's map changed draw by draw:
    // its smoothed copy was built again about 30 times a second and the ground showed the lamps or not as the camera moved.
    // Once seen, the rebuilt map stays the chunk's map and every draw of the chunk is drawn with it or its smoothed copy in
    // place of the other one (the caller binds it at this sampler). A draw of another map checks at most once a frame per
    // texture whether that one is now the rebuilt map, and whether the kept one still is.
    if (slot.tex != t) {
        int match = -1;
        if (!slot.rebuilt || slot.checkedFrame != g_roomMapFrame || slot.checkedTex != t) {
            slot.checkedFrame = g_roomMapFrame, slot.checkedTex = t;
            match = ChunkRelight::RebuiltLightMapMatch(key.first, key.second, t);
            if (match < 0 && slot.tex) // (a moment the chunk cannot be read leaves it as it was)
                if (const int kept = ChunkRelight::RebuiltLightMapMatch(key.first, key.second, slot.tex); kept != -2) slot.rebuilt = kept >= 0;
        }
        if (match < 0 && slot.rebuilt) {
            static bool s_told = false;
            if (!s_told) {
                s_told = true;
                LOG_INFO(std::format("[LotLightBridge] Terrain chunk ({}, {}): two light maps in use; the rebuilt one (+0xD8) is drawn in place of the world "
                                     "file's on every terrain variant",
                                     key.first, key.second));
            }
            t->Release();
            chunk = &slot;
            ApexUtil::CountOne(g_worldSeen);
            return sampler;
        }
        if (slot.tex && !kPublicBuild) { // (developer log) a chunk's map that changes: which draw found which texture
            static int s_logged = 0;
            if (s_logged < 60) {
                s_logged++;
                const auto desc = [](IDirect3DBaseTexture9* x) {
                    D3DSURFACE_DESC d{};
                    if (!x || x->GetType() != D3DRTYPE_TEXTURE || FAILED(static_cast<IDirect3DTexture9*>(x)->GetLevelDesc(0, &d))) return std::string("?");
                    return std::format("{}x{} format {} levels {}", d.Width, d.Height, static_cast<int>(d.Format), x->GetLevelCount());
                };
                std::string bound;
                for (DWORD s2 = 0; s2 < 16; s2++) {
                    IDirect3DBaseTexture9* b = nullptr;
                    if (SUCCEEDED(D3D9Hooks::GetBoundTexture(dev, s2, &b)) && b) {
                        if (b == slot.tex) bound += std::format(" (the old one at s{})", s2);
                        b->Release();
                    }
                }
                LOG_INFO(std::format("[LotLightBridge] Terrain chunk ({}, {}) map changed: {:08X} ({}, found at s{} by PS {:08X}) -> {:08X} ({}) at s{} by PS {:08X} "
                                     "class {}, declared samplers {:04X}{}",
                                     key.first, key.second, reinterpret_cast<uintptr_t>(slot.tex), desc(slot.tex), slot.sampler,
                                     reinterpret_cast<uintptr_t>(slot.ps), reinterpret_cast<uintptr_t>(t), desc(t), sampler,
                                     reinterpret_cast<uintptr_t>(g_curPs), static_cast<int>(g_curClass), mask, bound));
            }
        }
        if (slot.tex) {
            g_chunkOfTexture.erase(slot.tex);
            slot.tex->Release();
        }
        slot.tex = t; // keep the reference from GetTexture
        slot.rebuilt = match >= 0;
        g_chunkOfTexture[t] = key;
    } else
        t->Release();
    slot.sampler = sampler, slot.ps = g_curPs;
    chunk = &slot;
    ApexUtil::CountOne(g_worldSeen);
    return sampler;
}

// "Ground brightness" on the world terrain chunks: the constant that scales the chunk light map in this pixel shader,
// found by pattern (ShaderPatches::LightMapScaleConst: c7 in the captured summer and winter chunks, but other variants
// read the map from other samplers), -1 when there is none that scales the map alone (that shader keeps the game's
// brightness). Cached per shader (shaders are pinned); render thread only.
struct TerrainLampScale { DWORD sampler; int constant; bool squared; };
std::unordered_map<IDirect3DPixelShader9*, TerrainLampScale> g_terrainLampConst;
int TerrainLampConst(IDirect3DPixelShader9* ps, DWORD sampler, bool& squared) {
    auto it = g_terrainLampConst.find(ps);
    if (it != g_terrainLampConst.end() && it->second.sampler == sampler) {
        squared = it->second.squared;
        return it->second.constant;
    }
    const int k = ShaderPatches::LightMapScaleConst(ShaderCode(ps), sampler, &squared);
    g_terrainLampConst[ps] = {sampler, k, squared};
    LOG_INFO(std::format("[LotLightBridge] Ground brightness: terrain shader {:08X}, light map s{} -> {}", reinterpret_cast<uintptr_t>(ps), sampler,
                         k >= 0 ? std::format("c{}.x", k) : std::string("no lamp-only scale found, left as the game")));
    return k;
}

// Development Lighting + Bloom census attribution. A single draw can pass through more than one Apex layer
// (for example Rooms at Night + a smoothed indoor-object draw, or the foliage VS + its pixel fix), so keep a
// bit mask for this draw rather than only the final family name. The mask is reset only by the top-level
// diagnostic draw hook and has no effect on rendering.
enum class ClaimSource : uint8_t {
    IndoorBasisSmooth,
    ObjectRigNightFix,
    RoofLampFix,
    RoofSnowLampFix,
    LakeLampFix,
    FoliageMoonShadowPS,
    ExteriorWallGain,
    CinemaMarqueeDayBloomGuard,
    RoadLight,
    FloorLight,
    OutdoorFloorLight,
    FenceStairGroundLight,
    SnowOnObjectGroundLight,
    SnowOnStairGroundLight,
    IndoorObjectSmooth,
    OutdoorObjectGroundLight,
    LotSnowLight,
    SnowFloorLight,
    WorldTerrainLight,
    LotLightAtlas,
    RoomsAtNightFurniture,
    FoliageVertex,
    WindowOutdoorLight,
    RoomMapSmooth,
    Count,
};
constexpr size_t kClaimSourceCount = static_cast<size_t>(ClaimSource::Count);
static_assert(kClaimSourceCount <= 32);
constexpr std::array<const char*, kClaimSourceCount> kClaimSourceNames = {
    "IndoorBasisSmooth",
    "ObjectRigNightFix",
    "RoofLampFix",
    "RoofSnowLampFix",
    "LakeLampFix",
    "FoliageMoonShadowPS",
    "ExteriorWallGain",
    "CinemaMarqueeDayBloomGuard",
    "RoadLight",
    "FloorLight",
    "OutdoorFloorLight",
    "FenceStairGroundLight",
    "SnowOnObjectGroundLight",
    "SnowOnStairGroundLight",
    "IndoorObjectSmooth",
    "OutdoorObjectGroundLight",
    "LotSnowLight",
    "SnowFloorLight",
    "WorldTerrainLight",
    "LotLightAtlas",
    "RoomsAtNightFurniture",
    "FoliageVertex",
    "WindowOutdoorLight",
    "RoomMapSmooth",
};
UINT g_curPrims = 0; // primitive count of the current hooked draw; set by both DrawPrimitive and DrawIndexedPrimitive
uint32_t g_claimSourceMask = 0; // render thread; meaningful only while a development census draw is being attributed
inline void MarkClaimSource(ClaimSource source) {
    g_claimSourceMask |= 1u << static_cast<unsigned>(source);
}
inline D3D9Hooks::HookAction NoteClaim(ClaimSource source) {
    MarkClaimSource(source);
    return D3D9Hooks::HookAction::Skip;
}

// A lot's ground drawn without its light maps: some frames the game binds no room light map (s2) nor its four lamp maps
// (s7 to s10) for a lot's ground mesh, and the ground drew black for that frame (a dark patch coming and going as the
// camera moved: in light captures, s2 and s7 to s10 empty where it was dark, bound where it was lit). Each ground mesh (its vertex and index buffers) keeps the maps it
// was last drawn with; a draw that has none takes those back for the draw. Released at a device reset and when lots change
constexpr DWORD kGroundMapStages[] = {2, 7, 8, 9, 10};
struct GroundMaps { IDirect3DBaseTexture9* t[5] = {}; };
std::unordered_map<uint64_t, GroundMaps> g_groundMaps;
int s_fills = 0, s_misses = 0;
void ForgetGroundMaps() {
    for (auto& [k, m] : g_groundMaps)
        for (auto*& t : m.t)
            if (t) t->Release(), t = nullptr;
    g_groundMaps.clear();
}
class GroundMapFill {
public:
    explicit GroundMapFill(IDirect3DDevice9* dev) : dev_(dev) {
        static const bool s_registered = (RenderCallbacks::preReset.Add([](IDirect3DDevice9*) { ForgetGroundMaps(); }), true);
        (void)s_registered;
        static DWORD s_logAt = 0;
        if (GetTickCount() - s_logAt > 5000 && Recorder::Verbose()) {
            s_logAt = GetTickCount();
            LOG_INFO(std::format("[LotLightBridge] Ground light maps: {} meshes kept, {} draws filled, {} with none kept (last 5 s)", g_groundMaps.size(), s_fills, s_misses));
            s_fills = s_misses = 0;
        }
        IDirect3DVertexBuffer9* vb = nullptr;
        UINT off = 0, stride = 0;
        IDirect3DIndexBuffer9* ib = nullptr;
        if (FAILED(dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return;
        dev->GetIndices(&ib);
        const uint64_t key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)) << 32) ^ reinterpret_cast<uintptr_t>(ib);
        vb->Release();
        if (ib) ib->Release();
        IDirect3DBaseTexture9* now[5] = {};
        for (int i = 0; i < 5; i++) dev->GetTexture(kGroundMapStages[i], &now[i]);
        if (now[0]) { // drawn with its maps: kept for the frames without
            // (the room map as the game's own: a relit copy is let go by its owner, and the swap binds the current one)
            if (auto* game = static_cast<IDirect3DBaseTexture9*>(const_cast<void*>(RtOutdoorLamps::GameMapOf(now[0]))); game && game != now[0])
                game->AddRef(), now[0]->Release(), now[0] = game;
            if (g_groundMaps.size() > 256) ForgetGroundMaps();
            GroundMaps& m = g_groundMaps[key];
            for (int i = 0; i < 5; i++) {
                if (m.t[i]) m.t[i]->Release();
                m.t[i] = now[i]; // (the reference GetTexture added)
            }
            return;
        }
        for (auto* t : now)
            if (t) t->Release();
        const auto it = g_groundMaps.find(key);
        // a map only this cache still holds: the game let it go (a lot or world unloaded, a buffer at the same address since)
        const auto onlyOurs = [](IDirect3DBaseTexture9* t) { return t && (t->AddRef(), t->Release()) == 1; };
        if (it != g_groundMaps.end() && onlyOurs(it->second.t[0])) {
            for (auto*& t : it->second.t)
                if (t) t->Release(), t = nullptr;
            g_groundMaps.erase(it);
            s_misses++;
            return;
        }
        if (it == g_groundMaps.end()) { s_misses++; return; }
        s_fills++;
        for (int i = 0; i < 5; i++) {
            IDirect3DBaseTexture9* const t = it->second.t[i];
            if (!t || now[i]) continue;
            if (!(i == 0 && RtOutdoorLamps::SwapTexture(dev, kGroundMapStages[i], t))) D3D9Hooks::CallOriginalSetTexture(dev, kGroundMapStages[i], t);
            set_[i] = true;
        }
    }
    ~GroundMapFill() {
        for (int i = 0; i < 5; i++)
            if (set_[i]) D3D9Hooks::CallOriginalSetTexture(dev_, kGroundMapStages[i], nullptr);
    }
private:
    IDirect3DDevice9* dev_;
    bool set_[5] = {};
};
template <typename DrawFn> D3D9Hooks::HookAction OnDrawInnerCore(IDirect3DDevice9* dev, DrawFn draw) {
    std::optional<GroundMapFill> groundMaps;
    if (g_curVsIsSnowLot || g_curVsIsFloor || g_curVsIsSnowFloor || g_curClass == PsClass::LotLight) groundMaps.emplace(dev);
    constexpr auto kSkip = D3D9Hooks::HookAction::Skip;
    constexpr auto kContinue = D3D9Hooks::HookAction::Continue;
    const bool terrainPair = g_curVsInfo && g_curVsInfo->worldMap >= 0 &&
        (g_curClass == PsClass::ObjectRig || g_curClass == PsClass::Other) && g_worldSamplers.count(g_curPs) != 0;
    if (!g_terrainWhy.empty()) g_terrainWhy.clear(); // (light capture: set below for this draw only)
    if (g_curPsBasis) RoomMapPadding::NoteDraw(dev, g_curPs); // note the room light maps it binds (edge padding)
    // the frame's sun shadow map, from the draws that read it (the trees' shadow, DrawTreeSunShadow)
    if (SunShadows::TreeReceive() && (g_curClass == PsClass::ObjectRig || g_curClass == PsClass::Roof || g_curClass == PsClass::LotLight || g_curClass == PsClass::Lake))
        NoteSunShadow(dev);
    // (not for fences / snow relief / rig objects: those draws keep their own fixes)
    if (g_curPsBasis && !g_curVsIsInstanced && !g_curVsIsSnowRelief && !g_curVsIsObject && DrawBasisSmooth(dev, draw)) return NoteClaim(ClaimSource::IndoorBasisSmooth);
    const bool roomFloor=kMemoryOptimizationsEnabled && g_curVsInfo && g_curVsInfo->packedRoomFloor;
    if (g_curPsRoomMap && !g_curVsIsInstanced && !g_curVsIsSnowRelief && (!g_curVsIsObject || roomFloor) && DrawRoomMapSmooth(dev, draw)) return NoteClaim(ClaimSource::RoomMapSmooth);
    if (g_curClass == PsClass::ObjectRig && !terrainPair) return DrawObjectRig(dev, draw) ? NoteClaim(ClaimSource::ObjectRigNightFix) : kContinue;
    if (g_curClass == PsClass::Roof) return DrawRoof(dev, draw) ? NoteClaim(ClaimSource::RoofLampFix) : kContinue;
    // The snowy roof pixel shader is also the one of snow on stair tops (same bytes, LightProbe-neve-escada); the vertex
    // shader tells them apart (the stair one takes the snow base in TEXCOORD2) and stairs go to DrawSnowRelief below.
    if (g_curClass == PsClass::RoofSnow && !g_curVsIsSnowRelief) return DrawRoofSnow(dev, draw) ? NoteClaim(ClaimSource::RoofSnowLampFix) : kContinue;
    if (g_curClass == PsClass::Lake) return DrawLake(dev, draw) ? NoteClaim(ClaimSource::LakeLampFix) : kContinue;
    if (g_curClass == PsClass::Sea) return DrawLake(dev, draw, true) ? NoteClaim(ClaimSource::LakeLampFix) : kContinue;
    if (g_curClass == PsClass::LakeWeather) return DrawLake(dev, draw, false, true) ? NoteClaim(ClaimSource::LakeLampFix) : kContinue;
    if (g_curVsIsFoliage) {
        if (SunShadows::TreeReceive()) { // (the game's shadowed foliage variants bind it too)
            NoteSunShadow(dev);
            CheckLightMatrixLayout(dev);
            NoteFoliageGameOrigin(dev);
        } else if (SunShadows::BushCasters()) {
            CheckLightMatrixLayout(dev); // the shrub bias waits for the layout
        }
        if (DrawLeafShadow(dev, draw)) return NoteClaim(ClaimSource::FoliageMoonShadowPS);
        return DrawTreeSunShadow(dev, draw) ? NoteClaim(ClaimSource::FoliageMoonShadowPS) : kContinue; // (the same claim: foliage shadow)
    }
    if (g_curClass == PsClass::WallGain) {
        return DrawWallGain(dev, draw) ? NoteClaim(ClaimSource::ExteriorWallGain) : kContinue;
    }
    if (!g_enabled.load(std::memory_order_relaxed)) return kContinue;
    if (DrawCinemaMarqueeDayBloomGuard(dev, g_curPrims, draw)) return NoteClaim(ClaimSource::CinemaMarqueeDayBloomGuard);
    if (g_curVsIsRoad && !terrainPair) return DrawRoad(dev, draw) ? NoteClaim(ClaimSource::RoadLight) : kContinue;
    if (g_curVsIsFloor) return DrawFloor(dev, draw) ? NoteClaim(ClaimSource::FloorLight) : kContinue;
    if (g_curClass == PsClass::FloorAtlas && !g_curVsIsSnowFloor) return DrawFloorAtlas(dev, draw) ? NoteClaim(ClaimSource::OutdoorFloorLight) : kContinue;
    if (g_curVsIsInstanced) return DrawInstanced(dev, draw) ? NoteClaim(ClaimSource::FenceStairGroundLight) : kContinue;
    if (g_curVsIsSnowCover) return DrawSnowCover(dev, draw) ? NoteClaim(ClaimSource::SnowOnObjectGroundLight) : kContinue;
    if (g_curVsIsSnowRelief) return DrawSnowRelief(dev, draw) ? NoteClaim(ClaimSource::SnowOnStairGroundLight) : kContinue;
    // Class 10 also holds roof and snow vertex shaders: when the object patch does not apply, fall through to the rest.
    if (g_curClass == PsClass::LotLightMelt) return DrawLotMelt(dev, draw) ? NoteClaim(ClaimSource::LotSnowLight) : kContinue; // its VS looks like an object rig
    if (g_curVsIsObject && g_curPsBasis && DrawWindowOutdoor(dev, draw)) return NoteClaim(ClaimSource::WindowOutdoorLight); // experimental, off by default
    if (g_curVsIsObject && DrawIndoorObject(dev, draw)) return NoteClaim(ClaimSource::IndoorObjectSmooth);
    if (g_curVsIsObject && DrawObjectLamp(dev, draw)) return NoteClaim(ClaimSource::OutdoorObjectGroundLight);
    if (g_curClass == PsClass::LotLightSnow || g_curClass == PsClass::LotLightSnowCut)
        return DrawLotSnow(dev, draw, g_curClass == PsClass::LotLightSnowCut) ? NoteClaim(ClaimSource::LotSnowLight) : kContinue;
    if (terrainPair || g_curClass == PsClass::WorldCandidate || g_curClass == PsClass::WorldMultiLight || g_curClass == PsClass::WorldCompact) {
        const bool multi = g_curClass == PsClass::WorldMultiLight;
        if (multi && (!g_curVsInfo || !g_curVsInfo->worldMultiLight)) return kContinue;
        // The compact pixel pass is shared by dry and weather-specific vertex
        // layouts. Accept a proven light-map mapping, not only one exact VS.
        if (g_curClass == PsClass::WorldCompact &&
            (!g_curVsInfo || (!g_curVsInfo->worldCompact && g_curVsInfo->worldMap < 0))) return kContinue;
        std::pair<int, int> key;
        ChunkTex* chunk = nullptr;
        const UINT map = g_curVsInfo && g_curVsInfo->worldMap >= 0 ? static_cast<UINT>(g_curVsInfo->worldMap) : multi ? 13u : 15u;
        const DWORD s = RecordWorldChunk(dev, key, chunk, map, multi ? 13u : 15u, LightProbe::Capturing() ? &g_terrainWhy : nullptr);
        if (!s) {
            // not a world terrain chunk: the snow-on-floor pixel shaders (m69, m71) also declare s6+ and land here
            if (g_curVsIsSnowFloor && DrawSnowFloor(dev, draw)) return NoteClaim(ClaimSource::SnowFloorLight);
            return D3D9Hooks::HookAction::Continue;
        }
        IDirect3DTexture9* smooth = LightmapSmooth::Get(key, static_cast<IDirect3DTexture9*>(chunk->tex));
        // (15/10) the walls' shade on the lamp light of the world grass around lots (ChunkShadeTexture); with no smoothed map
        // the game's own map is drawn through the same patched shader
        IDirect3DTexture9* shade = ChunkShadeTexture(dev, key);
        // Native terrain alpha carries solar visibility. Smooth lamp RGB only.
        PatchedPs* alpha = nullptr;
        bool nightSmooth = false; // the smoothed map through the game's own shader (below)
        if (smooth || shade) {
            alpha = &PatchedFor(dev, g_terrainAlphaPs, "Terrain native solar alpha", [s](std::vector<DWORD>& t, PatchedPs& p) {
                p.nativeAlphaSource = s;
                return ShaderPatches::PatchTerrainNativeAlpha(t, s, p.nativeAlphaSampler);
            });
            if (!alpha->ps || alpha->nativeAlphaSource != s) { // unsupported variant: preserve the game's shadow map
                // the rain variants use all 16 samplers (no room for the game's alpha); the alpha weighs only the sun, so from
                // the first rise of the night level the smoothed map draws through the game's own shader (its alpha is the
                // game's, B-spline smoothed). Then the lamps' light on the ground is at its faintest and rain clouds dim the sun;
                // at full night, as before, the lamp pools changed from blocky to smooth in one step at the end of dusk. (No
                // wall shade: no sampler for it)
                nightSmooth = smooth && g_skyNight.load(std::memory_order_relaxed) > 0.0f;
                if (!nightSmooth) smooth = nullptr;
                shade = nullptr;
            }
        }
        const float gain = GroundGain();
        const float dayWeight = 1.0f - g_skyNight.load(std::memory_order_relaxed);
        PatchedPs* daylight = nullptr;
        if ((smooth || shade) && !nightSmooth && !multi && dayWeight > 0.0f) {
            daylight = &PatchedFor(dev, g_terrainDayPs, "Terrain daylight range", [s](std::vector<DWORD>& t, PatchedPs& p) {
                p.nativeAlphaSource = s;
                return ShaderPatches::PatchTerrainNativeAlpha(t, s, p.nativeAlphaSampler) &&
                       ShaderPatches::PatchTerrainDaylightRange(t, p.terrainDayConst);
            });
            if (!daylight->ps || daylight->nativeAlphaSource != s) daylight = nullptr;
        }
        // the shaded copies of both (a variant: the copy without the shade draws when one is refused)
        PatchedPs* alphaShade = nullptr;
        PatchedPs* dayShade = nullptr;
        if (shade) {
            alphaShade = &PatchedFor(dev, g_terrainShadePs, "Terrain wall shade", [s](std::vector<DWORD>& t, PatchedPs& p) {
                p.nativeAlphaSource = s;
                return ShaderPatches::PatchTerrainNativeAlpha(t, s, p.nativeAlphaSampler) && ShaderPatches::PatchTerrainShade(t, s, p.shadeSampler);
            }, true);
            if (!alphaShade->ps || alphaShade->nativeAlphaSource != s || alphaShade->nativeAlphaSampler != alpha->nativeAlphaSampler) alphaShade = nullptr;
            if (daylight) {
                dayShade = &PatchedFor(dev, g_terrainDayShadePs, "Terrain daylight range with wall shade", [s](std::vector<DWORD>& t, PatchedPs& p) {
                    p.nativeAlphaSource = s;
                    return ShaderPatches::PatchTerrainNativeAlpha(t, s, p.nativeAlphaSampler) && ShaderPatches::PatchTerrainDaylightRange(t, p.terrainDayConst) &&
                           ShaderPatches::PatchTerrainShade(t, s, p.shadeSampler);
                }, true);
                if (!dayShade->ps || dayShade->nativeAlphaSource != s || dayShade->nativeAlphaSampler != alpha->nativeAlphaSampler ||
                    dayShade->terrainDayConst != daylight->terrainDayConst)
                    dayShade = nullptr;
            }
            if (!alphaShade) shade = nullptr;
        }
        bool squared = multi;
        const int k = multi ? 3 : TerrainLampConst(g_curPs, s, squared);
        IDirect3DBaseTexture9* old = nullptr; // the map this draw binds
        D3D9Hooks::GetBoundTexture(dev, s, &old);
        // the chunk's rebuilt map when this draw binds the world file's (RecordWorldChunk): drawn in its place on every path
        // below, for the lamps' colour and for the sun's alpha
        IDirect3DBaseTexture9* const game = chunk->rebuilt && chunk->tex ? chunk->tex : old;
        if (!smooth && !shade && k < 0 && game == old) {
            if (old) old->Release();
            return D3D9Hooks::HookAction::Continue;
        }
        // the light map the patched shader reads: the smoothed one, else the game's own
        IDirect3DBaseTexture9* const lampMap = smooth ? smooth : (shade ? game : nullptr);
        if (!lampMap) shade = nullptr;
        if (LightProbe::Capturing())
            g_objDrawInfo = std::format("mod draw: world terrain | compact {} | multi-pass {} | lamp sampler s{} | gain {:.3f} | smoothed {} | daylight range candidate {} | wall shade {}{}",
                                       g_curClass == PsClass::WorldCompact, multi, s, gain, smooth != nullptr, daylight != nullptr,
                                       shade ? std::format("chunk ({}, {}), sampler s{}", key.first, key.second, alphaShade->shadeSampler) : std::string("none"),
                                       game != old ? " | the chunk's rebuilt map in place of the bound one" : "");
        // the game's shader with the rebuilt map in place of the bound one
        const auto plain = [&] {
            if (game != old) SetTex(dev, s, game);
            draw();
            if (game != old) SetTex(dev, s, old);
        };
        g_inOwnCall = true;
        {
            TerrainConst lampGain(dev, k, squared);
            if (nightSmooth && lampMap) {
                SetTex(dev, s, lampMap);
                draw();
                SetTex(dev, s, old);
            } else if (lampMap) {
                NativeTerrainSampler native(dev, s, alpha->nativeAlphaSampler, game, D3D9Hooks::CallOriginalSetTexture);
                if (native) {
                    float savedDay[4]{};
                    bool daySet = false;
                    if (daylight && SUCCEEDED(dev->GetPixelShaderConstantF(daylight->terrainDayConst, savedDay, 1))) {
                        const float range[4] = {dayWeight, 2.0f, 0, 0};
                        daySet = SUCCEEDED(D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, daylight->terrainDayConst, range, 1));
                    }
                    PatchedPs* const shaded = shade ? (daySet ? dayShade : alphaShade) : nullptr;
                    std::optional<SamplerBind> shadeMap;
                    if (shaded) shadeMap.emplace(dev, shaded->shadeSampler, shade, D3DTEXF_LINEAR);
                    SetPs(dev, shaded ? shaded->ps : daySet ? daylight->ps : alpha->ps);
                    SetTex(dev, s, lampMap);
                    draw();
                    SetTex(dev, s, old);
                    SetPs(dev, g_curPs);
                    shadeMap.reset();
                    if (daySet) SetPsConst(dev, daylight->terrainDayConst, savedDay, 1);
                } else plain();
            } else plain();
        }
        g_inOwnCall = false;
        g_objDrawInfo.clear();
        if (old) old->Release();
        return NoteClaim(ClaimSource::WorldTerrainLight);
    }
    if (g_curClass != PsClass::LotLight) {
        // snow lying on floor tiles (m69, m71): only draws no pixel-shader class claimed, see ClassifyVs
        if (g_curVsIsSnowFloor && DrawSnowFloor(dev, draw)) return NoteClaim(ClaimSource::SnowFloorLight);
        return kContinue;
    }

    EnsureReplacement(dev);
    if (!g_replacementPs) return D3D9Hooks::HookAction::Continue;
    const bool wet = g_wetLotPs.count(g_curPs) != 0;
    const bool term = !wet && g_termLotPs.count(g_curPs) != 0;
    if (wet) EnsureWetReplacement(dev);
    if (term) EnsureTermReplacement(dev);
    IDirect3DPixelShader9* const replacement = wet ? g_replacementWetPs : term ? g_replacementTermPs : g_replacementPs;
    if (!replacement) return D3D9Hooks::HookAction::Continue;
    float v[8];
    if (FAILED(dev->GetVertexShaderConstantF(14, v, 2)) || !Near(v[0], 1.0f / 256.0f) || !Near(v[1], 1.0f / 256.0f)) return D3D9Hooks::HookAction::Continue;
    // World atlas when ready, as in DrawLotSnow (a lot can reach past its home chunk). The summer lot VS computes the
    // light map uv as (world.xz - c15.xz) * c14.xy + c14.zw; c15 also feeds another uv (c13), so only c14 changes.
    float atlasC[4]{};
    IDirect3DTexture9* atlas = LightmapSmooth::Atlas(atlasC);
    IDirect3DBaseTexture9* terrain = atlas;
    if (!atlas) {
        auto it = g_chunks.find(Key(v[4], v[6])); // c15.xz = chunk center
        if (it == g_chunks.end() || !it->second.tex) {
            g_lotMissing.fetch_add(1, std::memory_order_relaxed);
            return D3D9Hooks::HookAction::Continue;
        }
        terrain = ChunkTexture(it->first, it->second.tex);
    }
    const float atlasMap[4] = {atlasC[0], atlasC[1], atlasC[2] + v[4] * atlasC[0], atlasC[3] + v[6] * atlasC[1]};

    // Soft lot edges: PS c28..c30 (see kReplacementHlsl). Without a known lot rectangle the pass is the plain max().
    float edge[12];
    float lotM[12] = {};
    const LotRect* rect = nullptr;
    if (SUCCEEDED(dev->GetVertexShaderConstantF(8, lotM, 3))) {
        rect = FindLotRect(&lotM[0], &lotM[8]);
        if (!rect) g_lotRectMiss = true;
        else NoteLotDraw((static_cast<uint64_t>(rect->lotHi) << 32) | rect->lotLo);
    }
    const bool feather = LotEdgeConstants(atlas ? atlasMap : v, &v[4], &lotM[0], &lotM[8], rect, edge);
    if (feather) {
        ApexUtil::CountOne(g_edgeMatched);
        g_lastEdgeRect = *rect;
        g_haveLastEdgeRect = true;
    } else if (g_softEdges.load(std::memory_order_relaxed))
        ApexUtil::CountOne(g_edgeUnmatched);
    float savedEdge[16]; // c28..c31: do not modify the draw unless restoration is possible
    if (FAILED(dev->GetPixelShaderConstantF(28, savedEdge, 4))) return kContinue;
    if (LightProbe::Capturing())
        g_objDrawInfo = feather ? std::format("mod draw: lot light pass | soft edges: lot {:08X}{:08X}, {:.0f} x {:.0f} m, origin ({:.2f}, {:.2f}), band {:.1f} m (PS c28..c30)",
                                              rect->lotHi, rect->lotLo, rect->w, rect->d, rect->tx, rect->tz, kEdgeBand)
                                : std::string("mod draw: lot light pass | soft edges: ") + (g_softEdges.load() ? "NOT applied, lot rectangle not found" : "off (option)");
    // Before full night (12/10, one daytime curve): c3.x = ground gain x LampDay(n) for the terrain and the lot map alike,
    // c31.x = the lot map's night gain; at full night the previous constants (the game's c3.x x GroundGain(), LotMapGain())
    const TerrainLightingPolicy::LotPassConstants dayPass = TerrainLightingPolicy::LotPass(
        g_night.load(std::memory_order_relaxed), g_groundGain.load(std::memory_order_relaxed), g_lotMapGain.load(std::memory_order_relaxed));
    float lotGain[4] = {dayPass.day ? dayPass.lotGain : LotMapGain(), 0, 0, 0};
    float lotUvScale[4]{};
    // (2.15.3) each axis on its own (PS c30.zw): a 50 x 50 m lot's map was 512 x 256 (VS c12 = 1/128, 1/64), the two
    // scales differed and the contraction stayed, so its lot map's light lay up to 0.25-0.5 m off (F7: a ground lamp's pool
    // 0.25 m off along x, egg-shaped where it took the max with the centred atlas stamp)
    if (g_curVsInfo && g_curVsInfo->contractedLotUv && SUCCEEDED(dev->GetVertexShaderConstantF(12, lotUvScale, 1))
        && ApexMath::IsFinite(lotUvScale[0]) && lotUvScale[0] > 0 && lotUvScale[0] <= 1
        && ApexMath::IsFinite(lotUvScale[1]) && lotUvScale[1] > 0 && lotUvScale[1] <= 1) {
        lotGain[2] = 1.0f / 63.0f;
        edge[10] = -lotUvScale[0] * (16.0f / 63.0f);
        edge[11] = -lotUvScale[1] * (16.0f / 63.0f);
    }

    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    {
        // s2 = the terrain light (clamp, linear, linear mips, no sRGB): only the states that differ are set and restored
        SamplerBind terrainMap(dev, 2, terrain);
        float maskRows[8];
        IDirect3DTexture9* const mask = LotMaskFor(dev, atlas ? atlasMap : v, &v[4], &lotM[0], &lotM[8], rect, maskRows);
        SamplerBind maskMap(dev, 3, mask, D3DTEXF_NONE);
        float savedMask[12];
        const bool maskSaved = SUCCEEDED(dev->GetPixelShaderConstantF(32, savedMask, 3));
        SetPsConst(dev, 32, maskRows, 2);
        // (2.15.3) the indoor light in the lot map's alpha, added after the max and the shade (c34, kReplacementHlsl)
        const float exitGate[4] = {LevelLightShare::IndoorLightOnGroundActive() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
        SetPsConst(dev, 34, exitGate, 1);
        // the outdoor scale of the relit lot map on s1 (c35, kReplacementHlsl)
        IDirect3DBaseTexture9* lotMap = nullptr;
        D3D9Hooks::GetBoundTexture(dev, 1, &lotMap);
        IDirect3DTexture9* const scale = RtOutdoorLamps::ScaleOf(lotMap);
        if (lotMap) lotMap->Release();
        SamplerBind scaleMap(dev, 4, scale, D3DTEXF_NONE);
        const float scaleOn[4] = {scale ? RtOutdoorLamps::kScaleLog2 : 0.0f, 0.0f, 0.0f, 0.0f};
        float savedScale[4] = {};
        const bool scaleSaved = SUCCEEDED(dev->GetPixelShaderConstantF(35, savedScale, 1));
        SetPsConst(dev, 35, scaleOn, 1);
        if (LightProbe::Capturing()) g_objDrawInfo += scale ? " | outdoor scale: on" : " | outdoor scale: off (no relit copy)";
        // TERM: c36 maps the TEXCOORD1 the draw gets (atlas uv when c14 is rewritten) back to the game's chunk uv
        float savedTermUv[4] = {};
        const bool termUvSaved = term && SUCCEEDED(dev->GetPixelShaderConstantF(36, savedTermUv, 1));
        if (termUvSaved) {
            float termUv[4] = {1.0f, 1.0f, 0.0f, 0.0f};
            if (atlas && atlasMap[0] != 0.0f && atlasMap[1] != 0.0f) {
                termUv[0] = v[0] / atlasMap[0];
                termUv[1] = v[1] / atlasMap[1];
                termUv[2] = v[2] - atlasMap[2] * termUv[0];
                termUv[3] = v[3] - atlasMap[3] * termUv[1];
            }
            SetPsConst(dev, 36, termUv, 1);
        }
        SetPs(dev, replacement);
        if (atlas) SetVsConst(dev, 14, atlasMap, 1);
        SetPsConst(dev, 28, edge, 3);
        SetPsConst(dev, 31, lotGain, 1);
        // c3.x scales only the lamp terms of kReplacementHlsl
        ConstGain lampGain(dev, 3, dayPass.day ? 1.0f : GroundGain());
        ConstX dayScale(dev, 3, dayPass.day, dayPass.c3x);
        draw();
        if (atlas) SetVsConst(dev, 14, v, 1);
        SetPsConst(dev, 28, savedEdge, 4);
        if (maskSaved) SetPsConst(dev, 32, savedMask, 3);
        if (scaleSaved) SetPsConst(dev, 35, savedScale, 1);
        if (termUvSaved) SetPsConst(dev, 36, savedTermUv, 1);
    }
    g_objDrawInfo.clear();
    SetPs(dev, original);
    g_inOwnCall = false;
    ApexUtil::CountOne(g_lotDrawn);
    return NoteClaim(ClaimSource::LotLightAtlas);
}

// Foliage vertex shaders are swapped around everything else (the pixel side may be patched too): set the patched VS,
// let the pixel-shader handling draw (or draw here), restore the game's VS.
// The game sets the same shader again and again (every draw of a batch): an unchanged pointer keeps what was derived from
// it (2026-09-29). Exact: the class caches only grow while the hooks are registered, and Shutdown, which empties them,
// also resets g_curPs / g_curVs and sets g_stateUnknown, whose path (OnDrawTracked) calls these with force = true before
// the next draw uses anything.
void TrackPs(IDirect3DPixelShader9* ps, bool force = false) {
    if (ps == g_curPs && !force) return;
    g_curPs = ps;
    if (!ps || !PerfToggles::NightLightingPsFacts.load(std::memory_order_relaxed)) {
        g_curFacts = nullptr;
        g_curFactsKnown = false;
        g_curClass = Classify(ps);
        g_curPsBasis = ps && g_basisPs.count(ps);
        g_curPsRoomMap = ps && g_roomMapPs.count(ps);
        return;
    }
    if (PsFacts* front = nullptr; g_psFactsFront.Find(reinterpret_cast<uintptr_t>(ps), front)) {
        g_curFacts = front;
        g_curFactsKnown = true;
        g_curClass = front->cls;
        g_curPsBasis = front->basis;
        g_curPsRoomMap = front->roomMap;
        return;
    }
    auto it = g_psFacts.find(ps); // one lookup for a known shader
    if (it == g_psFacts.end()) {
        Classify(ps);
        it = g_psFacts.find(ps);
        if (it == g_psFacts.end()) { // (Classify always records one; kept safe)
            g_curFacts = nullptr;
            g_curFactsKnown = false;
            g_curClass = Classify(ps);
            g_curPsBasis = g_basisPs.count(ps) != 0;
            g_curPsRoomMap = g_roomMapPs.count(ps) != 0;
            return;
        }
    }
    g_curFacts = &it->second;
    g_psFactsFront.Store(reinterpret_cast<uintptr_t>(ps), &it->second);
    g_curFactsKnown = true;
    g_curClass = it->second.cls;
    g_curPsBasis = it->second.basis;
    g_curPsRoomMap = it->second.roomMap;
}

void TrackVs(IDirect3DVertexShader9* vs, bool force = false) {
    if (vs == g_curVs && !force) return;
    g_curVs = vs;
    VsInfo* info = ClassifyVs(vs);
    g_curVsInfo = info;
    const uint8_t cls = info ? info->cls : 0;
    g_curVsIsRoof = cls == 1;
    g_curVsIsLake = cls == 2;
    g_curVsIsSea = cls == 12;
    g_curVsIsLakeWeather = cls == 13;
    g_curVsIsSnowLot = cls == 3;
    g_curVsIsRoad = cls == 4;
    if (g_curVsIsRoad) g_curRoadMap = info->roadMap;
    g_curVsIsFloor = cls == 5;
    g_curVsIsFoliage = cls == 6;
    g_curVsIsInstanced = cls == 7;
    g_curVsIsSnowCover = cls == 8;
    g_curVsIsSnowRelief = cls == 9;
    g_curVsIsObject = cls == 10;
    g_curVsIsSnowFloor = cls == 11;
    if (g_curVsIsSnowFloor) g_curSnowFloorTc = info->snowFloorTc;
}

// Rooms at Night on furniture (unlit_rooms.h; objects that responded to nothing, mostly on the upper floor): an
// indoor object (room-mode rig, RigTracker mode 0) is lit by its rig's four lights plus the ambient cube. Room-mode rigs have no
// sun (FUN_006bbde0: start slot = (mode == 1)): in an unlit room the lights are the game's three [NoLight] lights and the fill
// light, the only blue on furniture (the cube, CASDiffuseProbe, is flat grey; a second study). While it
// draws, through the game's shader or Apex's, those lights (PS c4..c7 of shaders with that chain, recognised by direction /
// fill w, UnlitRooms::IsUnlitLight; dim bluish vertex lights) and the cube's weight get the room's Brightness and Blue tint;
// lamps keep their colour and strength. The draw is then made here and every
// constant put back. The game's own shader draws with a copy whose ambient cube colour is pulled towards its grey by the
// Blue tint too (PatchCubeTint; the blue tint was the only control missing on furniture), as
// Apex's indoor-object shader does.
ShaderLookupCache<const ShaderPatches::RigPsInfo*> g_rigLookup;
std::unordered_map<IDirect3DPixelShader9*, ShaderPatches::RigPsInfo> g_rigPsInfo;
std::unordered_map<IDirect3DPixelShader9*, PatchedPs> g_cubeTintPs;
std::atomic<long> g_nightFurniture{0}, g_nightFurnitureTinted{0};
const ShaderPatches::RigPsInfo& RigPsInfoFor(IDirect3DPixelShader9* ps) {
    const auto key = reinterpret_cast<std::uintptr_t>(ps);
    const ShaderPatches::RigPsInfo* cached = nullptr;
    if (g_rigLookup.Find(key, cached)) return *cached;
    auto [it, fresh] = g_rigPsInfo.try_emplace(ps);
    if (fresh) ShaderPatches::AnalyzeRigPs(ShaderCode(ps), it->second);
    g_rigLookup.Store(key, &it->second);
    return it->second;
}
// Development build: what happened to room-mode furniture draws (for the F6 recorder, FurnitureDiag)
std::atomic<long> g_fdMode0{0}, g_fdInactive{0}, g_fdNoChain{0}, g_fdUnlitSlots{0}, g_fdLampSlots{0};
// The hue of a room's ambient (+0x110, the colour its walls and floors take as c4), at luma 1: each channel at most
// kFurnitureChromaMax (a far pure-blue lamp gave x3.6 blue), by bringing the hue towards white at the same luma (never
// darker); false when the room is unknown, unreadable or its ambient has no light. It replaces the Blue tint in a lit
// room: the tint is the unlit-room colour's
constexpr float kFurnitureChromaMax = 1.5f;
bool RoomAmbientChroma(const void* room, float* chroma) {
    if (!room) return false;
    float c[3];
    __try {
        std::memcpy(c, static_cast<const BYTE*>(room) + 0x110, sizeof c);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    const float luma = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
    if (!(luma > 1e-5f) || !ApexMath::IsFinite(luma)) return false;
    // the hue at luma 1, then brought towards white until no channel passes the cap (1 + s (chroma - 1) keeps luma 1)
    float top = 0.0f;
    for (int k = 0; k < 3; k++) top = std::max(top, chroma[k] = std::max(c[k], 0.0f) / luma);
    if (top > kFurnitureChromaMax) {
        const float s = (kFurnitureChromaMax - 1.0f) / (top - 1.0f);
        for (int k = 0; k < 3; k++) chroma[k] = 1.0f + s * (chroma[k] - 1.0f);
    }
    return ApexMath::IsFinite(chroma[0] + chroma[1] + chroma[2]);
}
// The furniture draw with the rig's unlit-room lights, the vertex lights and the cube weight turned (rig = PS c0..c7 or
// null when the shader has no rig chain; chroma: the room's ambient hue for the fill, or null; cubeHue: a hue the cube
// colour is multiplied by, Natural Sim lighting's, or null)
// (2.17.1) The sampler where the current ps_3_0 object shader reads a floor map of a story whose walls are known, -1 for none:
// the one found last for it first, every declared sampler otherwise, scanned again at most every 60 frames when none was found.
std::map<int, std::unordered_map<IDirect3DPixelShader9*, PatchedPs>> g_furnitureFloorPs; // by that sampler
int FurnitureFloorMap(IDirect3DDevice9* dev) {
    if (!DevSwitches::BasisWallFilter() || !g_curPs) return -1;
    PsFacts* f = g_curFactsKnown ? g_curFacts : nullptr;
    if (!f)
        if (const auto it = g_psFacts.find(g_curPs); it != g_psFacts.end()) f = &it->second;
    if (!f || !f->ps3 || !f->declared) return -1;
    const auto isFloor = [dev](int s) {
        IDirect3DBaseTexture9* const t = D3D9Hooks::BoundTexture(dev, static_cast<DWORD>(s));
        if (!t || t->GetType() != D3DRTYPE_TEXTURE) return false;
        // a room light map is an A8R8G8B8 map with power-of-two sides (the game's floor maps): the object's other textures
        // (DXT colour and normal maps) are never looked up as one
        D3DSURFACE_DESC d{};
        auto* const g = static_cast<IDirect3DTexture9*>(const_cast<void*>(RtOutdoorLamps::GameMapOf(t))); // (a relit copy, a 16-bit sharper one too: its game map's format)
        if (FAILED(g->GetLevelDesc(0, &d)) || d.Format != D3DFMT_A8R8G8B8 || !d.Width || !d.Height || (d.Width & (d.Width - 1)) || (d.Height & (d.Height - 1)))
            return false;
        float size[4], k[4];
        return MapSizeThisFrame(t, size) && FloorWallMaskTexture(dev, t, size, k) != nullptr;
    };
    if (f->floorMap >= 0 && (f->declared & (1u << f->floorMap)) && isFloor(f->floorMap)) return f->floorMap;
    if (f->floorMap < 0 && g_roomMapFrame - f->floorScanAt < 60u && f->floorScanAt) return -1;
    f->floorScanAt = g_roomMapFrame;
    f->floorMap = -1;
    for (int s = 0; s < 16; s++)
        if ((f->declared & (1u << s)) && isFloor(s)) {
            f->floorMap = static_cast<int8_t>(s);
            return s;
        }
    return -1;
}
// vsNow: RigHeld::vsNow (the vertex lights the device holds, as HoldRig read or set them in this draw), or null
template <typename DrawFn>
D3D9Hooks::HookAction OnDrawFurniture(IDirect3DDevice9* dev, DrawFn draw, const ShaderPatches::RigPsInfo& info, const float (*rig)[4], const float* chroma,
                                      const float (*vsNow)[4], const float* cubeHue) {
    float psOld[4][4] = {}, vsOld[4][4] = {}, cubeOld[4] = {}, t[4][4], cube[4];
    bool psSet = false, vsSet = false, cubeSet = false;
    // PS c0..c3 = the slots' directions, c4..c7 their colours (each slot tested with its direction: fill and [NoLight]
    // lights are turned, lamps are not; room-mode rigs have no sun, slot 0 is the strongest room light)
    if (rig) {
        std::memcpy(psOld, rig[4], sizeof psOld);
        std::memcpy(t, psOld, sizeof t);
        for (int k = 0; k < 4; k++) {
            const bool turned = UnlitRooms::FurnitureColour(t[k], rig[k], chroma);
            psSet |= turned;
            if (!kPublicBuild)
                if (psOld[k][0] + psOld[k][1] + psOld[k][2] > 1e-6f) (turned ? g_fdUnlitSlots : g_fdLampSlots).fetch_add(1, std::memory_order_relaxed);
        }
        if (psSet) SetPsConst(dev, 4, &t[0][0], 4);
    }
    // the vertex lights with their directions (PatchObjectLampVs: direction c(vl-4+k) with colour c(vl+k)); the fill moves
    // a [NoLight] light there when it takes slot 1 (FUN_006b7e70)
    const int vl = g_curVsInfo ? g_curVsInfo->patched.vertexLight : -1;
    float vsDir[4][4] = {};
    if (vl >= 4 && vsNow) std::memcpy(vsDir, vsNow, sizeof vsDir), std::memcpy(vsOld, vsNow + 4, sizeof vsOld); // (no second read)
    if (vl >= 4 && (vsNow || (SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(vl - 4), &vsDir[0][0], 4)) &&
                              SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(vl), &vsOld[0][0], 4))))) {
        std::memcpy(t, vsOld, sizeof t);
        for (int k = 0; k < 4; k++) vsSet |= UnlitRooms::FurnitureColour(t[k], vsDir[k], chroma);
        if (vsSet) SetVsConst(dev, static_cast<UINT>(vl), &t[0][0], 4);
    }
    if (info.cubeWeightConst >= 0 && SUCCEEDED(dev->GetPixelShaderConstantF(static_cast<UINT>(info.cubeWeightConst), cubeOld, 1))) {
        std::memcpy(cube, cubeOld, sizeof cube);
        cube[info.cubeWeightLane] *= UnlitRooms::FurnitureAmbient(); // (.w; .y on interior Sim skin)
        cubeSet = true;
        SetPsConst(dev, static_cast<UINT>(info.cubeWeightConst), cube, 1);
    }
    D3D9Hooks::HookAction r = OnDrawInnerCore(dev, draw);
    if (psSet || vsSet || cubeSet) {
        MarkClaimSource(ClaimSource::RoomsAtNightFurniture);
        if (r == D3D9Hooks::HookAction::Continue) { // the game's own draw, made here while the constants are turned
            const float tint = UnlitRooms::FurnitureTint();
            float cubeColour[3];
            UnlitRooms::FurnitureCubeColour(cubeColour);
            if (cubeHue)
                for (int k = 0; k < 3; k++) cubeColour[k] *= cubeHue[k];
            const bool coloured = ApexMath::Fabs(cubeColour[0] - 1.0f) > 1e-3f || ApexMath::Fabs(cubeColour[1] - 1.0f) > 1e-3f || ApexMath::Fabs(cubeColour[2] - 1.0f) > 1e-3f;
            PatchedPs* tinted = nullptr;
            const bool wantTint = cubeSet && (ApexMath::Fabs(tint - 1.0f) > 1e-3f || coloured);
            // (2.17.1) the floor map read of the object's upward faces, off the walls (PatchRoomMapReadWalls): a door frame in the
            // wall between a lit room and a dark hall read the floor map on the wall's line, half of each side (an F7 capture)
            const int floorMap = FurnitureFloorMap(dev);
            if (floorMap >= 0) {
                PatchedPs& p = PatchedFor(dev, g_furnitureFloorPs[floorMap], "Indoor object (floor light off the walls)", [floorMap](std::vector<DWORD>& t, PatchedPs& pp) {
                    if (!ShaderPatches::PatchCubeTint(t, pp.cubeTint)) pp.cubeTint = -1;
                    return ShaderPatches::PatchRoomMapReadWalls(t, pp.roomRead, floorMap);
                }, true);
                if (p.ps && (!wantTint || p.cubeTint >= 0)) tinted = &p;
            }
            if (!tinted && wantTint) {
                PatchedPs& p = PatchedFor(dev, g_cubeTintPs, "Indoor object (blue tint)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchCubeTint(t, pp.cubeTint); });
                if (p.ps && p.cubeTint >= 0) tinted = &p;
            }
            IDirect3DPixelShader9* original = g_curPs;
            float tintOld[4] = {};
            g_inOwnCall = true;
            std::optional<RoomReadBind> floorRead;
            if (tinted && tinted->roomRead.maskSampler >= 0) {
                floorRead.emplace(dev, tinted->roomRead);
                if (!floorRead->ok) {
                    floorRead.reset();
                    tinted = nullptr;
                    if (wantTint) {
                        PatchedPs& p = PatchedFor(dev, g_cubeTintPs, "Indoor object (blue tint)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchCubeTint(t, pp.cubeTint); });
                        if (p.ps && p.cubeTint >= 0) tinted = &p;
                    }
                }
            }
            if (tinted) {
                const float identity[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                const float c[4] = {tint, cubeColour[0], cubeColour[1], cubeColour[2]};
                if (tinted->cubeTint >= 0) {
                    dev->GetPixelShaderConstantF(static_cast<UINT>(tinted->cubeTint), tintOld, 1);
                    SetPsConst(dev, static_cast<UINT>(tinted->cubeTint), wantTint ? c : identity, 1);
                }
                SetPs(dev, tinted->ps);
            }
            draw();
            if (tinted) {
                SetPs(dev, original);
                if (tinted->cubeTint >= 0) SetPsConst(dev, static_cast<UINT>(tinted->cubeTint), tintOld, 1);
                if (wantTint) g_nightFurnitureTinted.fetch_add(1, std::memory_order_relaxed);
            }
            floorRead.reset();
            g_inOwnCall = false;
            r = D3D9Hooks::HookAction::Skip;
        }
        if (psSet) SetPsConst(dev, 4, &psOld[0][0], 4);
        if (vsSet) SetVsConst(dev, static_cast<UINT>(vl), &vsOld[0][0], 4);
        if (cubeSet) SetPsConst(dev, static_cast<UINT>(info.cubeWeightConst), cubeOld, 1);
        ApexUtil::CountOne(g_nightFurniture);
    }
    return r;
}

// (5.0.0) Natural Sim lighting outside Rooms at Night: room-mode Sim skin's ambient cube (the flat grey CASDiffuseProbe unless
// the room's probe is ready) drawn with the room ambient's hue (luma 1, so no brighter) through the same cube-tint copy
template <typename DrawFn> D3D9Hooks::HookAction OnDrawCubeHue(IDirect3DDevice9* dev, DrawFn draw, const float* hue) {
    const D3D9Hooks::HookAction r = OnDrawInnerCore(dev, draw);
    if (r != D3D9Hooks::HookAction::Continue) return r;
    PatchedPs& p = PatchedFor(dev, g_cubeTintPs, "Indoor object (blue tint)", [](std::vector<DWORD>& t, PatchedPs& pp) { return ShaderPatches::PatchCubeTint(t, pp.cubeTint); });
    if (!p.ps || p.cubeTint < 0) return r;
    IDirect3DPixelShader9* const original = g_curPs;
    float old[4] = {};
    const float c[4] = {1.0f, hue[0], hue[1], hue[2]};
    dev->GetPixelShaderConstantF(static_cast<UINT>(p.cubeTint), old, 1);
    SetPsConst(dev, static_cast<UINT>(p.cubeTint), c, 1);
    SetPs(dev, p.ps);
    g_inOwnCall = true;
    draw();
    g_inOwnCall = false;
    SetPs(dev, original);
    SetPsConst(dev, static_cast<UINT>(p.cubeTint), old, 1);
    return D3D9Hooks::HookAction::Skip;
}

// ---- Development tools: the F6 furniture tracer. While a recording runs, every room-mode object part (world position +
// pixel shader) is written once at its first draw and again whenever its drawing changes: the path, the rig lights as the
// game set them, the vertex lights, the ambient cube weight, the blue kept, and for path A the maps it read. ----
struct TraceSeen {
    std::vector<std::pair<uint64_t, DWORD>> states; // the part's recent states and when each was last seen (GetTickCount)
    uint64_t last = 0;                              // the state seen at its last draw
    uint64_t lastText = 0;                          // hash of the last line written (the state hashes values it does not print)
};
std::unordered_map<uint64_t, TraceSeen> g_traceLast; // object part (rig + pixel shader) -> its states (render thread)
uint64_t TraceHash(uint64_t h, int64_t v) { return (h ^ static_cast<uint64_t>(v)) * 1099511628211ull; }
int64_t TraceQ(float v) { return ApexMath::IsFinite(v) ? static_cast<int64_t>(std::llround(static_cast<double>(v) * 10000.0)) : 0x7FFFFFFF; }
char SlotKind(const float* colour, const float* dir) {
    if (colour[0] + colour[1] + colour[2] <= 1e-6f && colour[3] <= 1e-6f) return '-';
    if (colour[3] > 1e-6f) return 'F';
    return UnlitRooms::IsUnlitLight(colour, dir) ? 'N' : 'L';
}
// (developer mode) A rig's LightDirections +0x10 and LightColors +0x50: the rows c0..c7 hold for a shader with a rig chain (POD only, SEH)
bool ReadRigLights(uintptr_t rig, float out[8][4]) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(rig + 0x10), sizeof(float) * 32);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool ReadLightHead(uintptr_t light, float out[3]) { // POD only (SEH)
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(light + 0x120), sizeof(float) * 3);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// (developer mode) The size of the part's rig box, and "lamp part" when a listed light stands in it: furniture and the lamp's
// own parts draw alike. Only a hint: a large rig can hold a lamp that is not part of it
std::string RigBoxText(uintptr_t rig) {
    constexpr float kMargin = 0.05f; // a lamp's head can sit on its model's box
    float centre[3], half[3], head[3];
    if (!rig || !ObjectLightBridge::RigBox(rig, centre, half)) return {};
    const bool lamp = std::any_of(g_enumLights.begin(), g_enumLights.end(), [&](uintptr_t light) {
        if (!ReadLightHead(light, head)) return false;
        for (int i = 0; i < 3; i++)
            if (ApexMath::Fabs(head[i] - centre[i]) > half[i] + kMargin) return false;
        return true;
    });
    return std::format(" | box {:.2f} x {:.2f} x {:.2f} m{}", half[0] * 2.0f, half[1] * 2.0f, half[2] * 2.0f, lamp ? " | lamp part" : "");
}
void TraceFurniture(IDirect3DDevice9* dev, const float (*rigIn)[4], bool rigChain, int path, bool dark, bool active, float tint, float cubeGame, float cubeDrawn) {
    const uintptr_t rigPtr = RigTracker::CurrentRig();
    float w[3][4] = {}, rig[8][4] = {}, vlc[4][4] = {};
    const int wk = g_curVsInfo ? g_curVsInfo->patched.worldK : -1;
    if (wk >= 0) dev->GetVertexShaderConstantF(static_cast<UINT>(wk), &w[0][0], 3);
    const float pos[3] = {w[0][3], w[1][3], w[2][3]};
    if (rigIn) std::memcpy(rig, rigIn, sizeof rig);
    else dev->GetPixelShaderConstantF(0, &rig[0][0], 8);
    const int vl = g_curVsInfo ? g_curVsInfo->patched.vertexLight : -1;
    float vlSum = 0.0f;
    if (vl >= 0 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(vl), &vlc[0][0], 4)))
        for (const auto& c : vlc) vlSum += c[0] + c[1] + c[2];
    // the object: its rig (one per object; two objects may stand at the same position) and the part's pixel shader
    uint64_t key = 1469598103934665603ull;
    if (rigPtr) key = TraceHash(key, static_cast<int64_t>(rigPtr));
    else
        for (float p : pos) key = TraceHash(key, static_cast<int64_t>(std::llround(p * 100.0f)));
    key = TraceHash(key, static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_curPs)));
    uint64_t state = 1469598103934665603ull;
    for (int64_t v : {static_cast<int64_t>(path), static_cast<int64_t>(dark), static_cast<int64_t>(active), TraceQ(tint), TraceQ(cubeGame), TraceQ(cubeDrawn), TraceQ(vlSum),
                      static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_curVs))})
        state = TraceHash(state, v);
    for (int k = 0; k < 4; k++)
        for (int c = 0; c < 4; c++) state = TraceHash(state, TraceQ(rig[4 + k][c]));
    // (path B and parts with no rig chain: their constants are not the rig's lights, the rig itself is)
    float own[8][4];
    const bool haveOwn = !kPublicBuild && rigPtr && (path == 2 || !rigChain) && ReadRigLights(rigPtr, own);
    for (int k = 0; k < 4 && haveOwn; k++)
        for (int c = 0; c < 3; c++) state = TraceHash(state, TraceQ(own[4 + k][c]));
    if (path == 1) {
        state = TraceHash(state, static_cast<int64_t>(g_traceA.lightMap));
        state = TraceHash(state, static_cast<int64_t>(g_traceA.basis0));
        state = TraceHash(state, TraceQ(g_traceA.scaleX));
        state = TraceHash(state, TraceQ(g_traceA.scaleY));
    }
    if (g_traceLast.size() > 50000) g_traceLast.clear();
    // Written when the part's state changes. A part drawn twice a frame (two passes with different maps) alternates every
    // frame: a state seen less than kTraceRecentMs ago is not written again. A state that comes back later is (06/10: lights
    // off, on, off again: the furniture's second "off" was never written, since every state was written once at most, and
    // the recording looked as if the objects kept the lamp light).
    constexpr DWORD kTraceRecentMs = 300;
    const DWORD now = GetTickCount();
    auto [it, fresh] = g_traceLast.try_emplace(key);
    TraceSeen& seen = it->second;
    const uint64_t last = seen.last;
    seen.last = state;
    auto s = std::find_if(seen.states.begin(), seen.states.end(), [state](const auto& x) { return x.first == state; });
    if (s != seen.states.end()) {
        const DWORD at = s->second;
        s->second = now;
        if (state == last || now - at < kTraceRecentMs) return;
    } else {
        if (seen.states.size() >= 8) seen.states.erase(seen.states.begin());
        seen.states.emplace_back(state, now);
    }
    std::string rigText = rigChain ? std::string() : std::string(" (this shader has no rig light chain: c4..c7 are other values)");
    for (int k = 0; k < 4 && rigChain; k++)
        rigText += std::format(" {}({:.3f} {:.3f} {:.3f})", SlotKind(rig[4 + k], rig[k]), rig[4 + k][0], rig[4 + k][1], rig[4 + k][2]);
    std::string text = std::format("[furniture] {} rig {:08X} ({:.2f} {:.2f} {:.2f}) PS {:08X} VS {:08X} | path {} | dark {} acting {} | rig{} | vertex lights {:.3f} | cube {:.3f} -> {:.3f} | blue kept {:.3f}",
                                   fresh ? "new" : "changed", rigPtr, pos[0], pos[1], pos[2], reinterpret_cast<uintptr_t>(g_curPs), reinterpret_cast<uintptr_t>(g_curVs),
                                   path == 1 ? "A" : path == 2 ? "B" : "game", dark ? 1 : 0, active ? 1 : 0, rigText, vlSum, cubeGame, cubeDrawn, tint);
    if (path == 1)
        text += std::format(" | A: light map {:08X}, directional map {:08X}, read scale ({:.2f}, {:.2f})", g_traceA.lightMap, g_traceA.basis0, g_traceA.scaleX, g_traceA.scaleY);
    if (haveOwn) {
        text += " | rig own";
        for (int k = 0; k < 4; k++) text += std::format(" {}({:.3f} {:.3f} {:.3f})", SlotKind(own[4 + k], own[k]), own[4 + k][0], own[4 + k][1], own[4 + k][2]);
    }
    if (!kPublicBuild) text += RigBoxText(rigPtr);
    uint64_t textHash = 14695981039346656037ull;
    for (const char c : text) textHash = TraceHash(textHash, static_cast<unsigned char>(c));
    if (textHash == seen.lastText) return;
    seen.lastText = textHash;
    Recorder::Note(text);
}

// ---- A lamp switch's furniture waits for its room (objects change together with the walls) ----
// At a switch the game updates the rigs of the lamp's room at once (a recording: rig lights changed 0.05 s after
// the switch), while the room's walls and its light map show the new light only when its solve ends (0.1 .. 0.5 s): the
// lamp's light left the furniture first, then the room followed. Every room-mode part draw remembers its rig's lights
// (PS c0..c7 and the vertex lights) while no switch is on; during a switch, while the rig's room still awaits its new
// light (RoomLightQueue::AwaitingSwitchLight; the rig's room from its last gather, ObjectLightBridge::RigRoom), the part is
// drawn with the lights it had before the switch (a snapshot taken at most 2 s before it), then with the game's.
// 2.13.1 (Tester switch furnitureWithRoom, on): every lamp edit, not only switches. A recording (14/10, an indoor lamp
// dragged): the furniture of the lamp's room followed the lamp at every step (+0.00 .. +0.66 s after the edit) while the
// room's maps showed the new light only at +0.69 .. +1.05 s, and nothing was held ("held for a lamp switch 0"): the
// snapshot had to be older than the latest switch, so a move or a colour never found one. Now the snapshot must be from a
// frame before the edit's episode began (the first frame a switch or an edit hold was seen; frames, not GetTickCount, whose
// 16 ms steps put a snapshot and the edit in the same tick), and the part waits while its room's maps do not show the edit
// (AtriumHold::RoomShowsOldLight: held by the edit hold, trailing after it, or the own story's room not solved yet).
struct RigSnap {
    float ps[8][4];
    float vs[8][4];
    bool haveVs;
    DWORD tick;
    uint32_t frame = 0;     // g_roomMapFrame when taken
    uint64_t heldGame = 0;  // the game's lights last seen while held (a hash: the changes held back are counted)
    // (furnitureWithRoom) the snapshot from before the current episode, kept when a part not waiting yet is drawn during it
    // (its room marked a few frames after the edit): used only while the part has shown no other lights since
    float prePs[8][4];
    float preVs[8][4];
    bool preHaveVs = false;
    DWORD preTick = 0;
    uint32_t preEpisode = 0; // the episode (its first frame) it was kept for
};
std::unordered_map<uint64_t, RigSnap> g_rigSnaps; // (rig, vertex-light register) -> its lights before a switch (render thread)
// (2.15.3) HoldRig's last entry (the parts of one object share their rig's key): valid while no entry left the map
uint32_t g_rigSnapsGen = 1;
uint64_t g_lastSnapKey = 0;
RigSnap* g_lastSnap = nullptr;
uint32_t g_lastSnapGen = 0;
std::atomic<long> g_rigHeldDraws{0};
constexpr DWORD kRigSnapFreshMs = 2000;
// (HoldRig) the time a part waits from an edit's start for its room to be marked
constexpr DWORD kRigMarkGraceMs = 400;
std::atomic<long> g_rigGraceHeld{0};
// LevelLightShare::LampEditPending, read once a frame (it takes the urgent list's lock; HoldRig runs per draw)
bool EditPendingThisFrame() {
    static uint32_t s_frame = ~0u;
    static bool s_pending = false;
    if (s_frame != g_roomMapFrame) s_frame = g_roomMapFrame, s_pending = LevelLightShare::LampEditPending();
    return s_pending;
}
// g_rigSnaps bounds: past kRigSnapsMax entries they are all dropped, past kRigSnapsEpisodeMax during an episode (whose
// pre-episode snapshots a drop would lose). Outside an episode, OnPresent drops every kRigSnapSweepMs the parts not drawn
// for kRigSnapKeepMs: HoldRig uses a snapshot only up to kRigSnapFreshMs + 4000 ms before the episode or the switch.
constexpr size_t kRigSnapsMax = 16384, kRigSnapsEpisodeMax = 32768;
constexpr DWORD kRigSnapKeepMs = 30000, kRigSnapSweepMs = 5000;
static_assert(kRigSnapKeepMs > kRigSnapFreshMs + 4000);
DWORD g_rigSweepAt = 0;
// The current episode (render thread): a switch or an edit hold seen since g_rigEpisodeFrame; ended by OnPresent
bool g_rigEpisodeOn = false;
uint32_t g_rigEpisodeFrame = 0;
DWORD g_rigEpisodeTick = 0;
std::unordered_set<uint64_t> g_rigEpisodeParts; // parts held in this episode (the log)
long g_rigEpisodeChanges = 0;                  // the game's light changes of held parts not shown (the log)
long g_rigEpisodeLate = 0;                     // parts whose room waited only after they showed new lights: left as they are
DWORD g_rigEpisodeLastHeld = 0;                // the last held draw (GetTickCount)
bool g_rigTrailing = false; // AtriumHold::Trailing, read once a frame (OnPresent): it walks the urgent rooms
bool RigEpisodeWanted() {
    return LampMarkFilter::SwitchActive() || AtriumHold::SwitchHolding() ||
           (TesterToggles::furnitureWithRoom.load(std::memory_order_relaxed) && (AtriumHold::EditHolding() || g_rigTrailing));
}
// AtriumHold::RoomShowsOldLight once per room and frame (it locks the urgent list; thousands of furniture draws a frame)
std::unordered_map<const void*, bool> g_rigRoomWaits;
uint32_t g_rigRoomWaitsFrame = 0;
bool RoomShowsOldLightCached(const void* room) {
    if (g_rigRoomWaitsFrame != g_roomMapFrame) {
        g_rigRoomWaits.clear();
        g_rigRoomWaitsFrame = g_roomMapFrame;
    }
    const auto [it, fresh] = g_rigRoomWaits.try_emplace(room, false);
    if (fresh) it->second = AtriumHold::RoomShowsOldLight(room);
    return it->second;
}
// (physical) a room the GPU draws shows every lamp at once, drag or not, so its furniture must too: a part waiting for that room's
// solve kept its old light for seconds, also after the drop while the solves ran ("63 object parts ... 4000 ms after the edit").
// Per room and frame
std::unordered_map<const void*, bool> g_rigRoomGpu;
uint32_t g_rigRoomGpuFrame = 0;
bool RoomGpuDragCached(const void* room) {
    if (g_rigRoomGpuFrame != g_roomMapFrame) {
        g_rigRoomGpu.clear();
        g_rigRoomGpuFrame = g_roomMapFrame;
    }
    const auto [it, fresh] = g_rigRoomGpu.try_emplace(room, false);
    if (fresh) it->second = OutdoorDelta::RoomLampCapture() && OutdoorDelta::RoomLampPhysical() && (GpuRoomLamps::DrawnAny(room, 0) || OutdoorDelta::PhysDrawnRoom(room));
    return it->second;
}
uint64_t RigHash(const float (*rig)[4]) {
    uint64_t h = 1469598103934665603ull;
    const auto* b = reinterpret_cast<const unsigned char*>(rig);
    for (size_t i = 0; i < sizeof(float) * 32; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}
struct RigHeld {
    bool ps = false, vs = false;
    int vl = -1;
    float psGame[8][4];
    float vsGame[8][4];
    const float (*vsNow)[4] = nullptr; // (draw cost) the 8 rows from c(vl - 4) HoldRig read or set in this draw: the device's now
};
// rig: the pixel shader's rig lights c0..c7, or null for a part whose shader has no rig chain (its vertex lights alone)
void HoldRig(IDirect3DDevice9* dev, float (*rig)[4], RigHeld& h) {
    const uintptr_t rp = RigTracker::CurrentRig();
    if (!rp) return;
    const int vl = g_curVsInfo ? g_curVsInfo->patched.vertexLight : -1;
    // (a part without a rig chain has a snapshot of its own: one with a chain of the same rig must never restore its zeros)
    const uint64_t key = ((static_cast<uint64_t>(rp) << 8) ^ static_cast<uint64_t>(vl & 0xFF)) | (rig ? 0 : 1ull << 63);
    const DWORD now = GetTickCount();
    const unsigned long lastSwitch = LampMarkFilter::SwitchLastTick();
    const bool withRoom = TesterToggles::furnitureWithRoom.load(std::memory_order_relaxed);
    const bool episode = RigEpisodeWanted();
    if (episode && !g_rigEpisodeOn) { // (the first draw of the episode: snapshots from earlier frames only)
        g_rigEpisodeOn = true;
        g_rigEpisodeFrame = g_roomMapFrame;
        g_rigEpisodeTick = now;
        g_rigEpisodeParts.clear();
        g_rigEpisodeChanges = 0;
        g_rigEpisodeLate = 0;
        g_rigEpisodeLastHeld = 0;
    }
    bool wait = false;
    if (withRoom) {
        const void* room = episode ? ObjectLightBridge::RigRoom(rp) : nullptr;
        if (room && RoomGpuDragCached(room)) room = nullptr; // (no wait and no grace: its light is the GPU's, shown now)
        wait = room && (AtriumHold::AllAtOnce() ? RoomShowsOldLightCached(room) : RoomLightQueue::AwaitingSwitchLight(room));
        // The game updates a rig at once, while its room is marked only when LevelLightShare sends it (about 140 ms after the
        // edit): for kRigMarkGraceMs from the episode's start, while a lamp edit is pending, a part waits as if its room
        // were marked. A part whose room the edit does not change shows the same lights either way; after the grace a room
        // still not marked shows the new lights, as before.
        if (!wait && room && g_rigEpisodeOn && now - g_rigEpisodeTick < kRigMarkGraceMs && EditPendingThisFrame()) {
            wait = true;
            g_rigGraceHeld.fetch_add(1, std::memory_order_relaxed);
        }
    } else { // (2.13.0: switches only)
        const void* room = LampMarkFilter::SwitchActive() || AtriumHold::SwitchHolding() ? ObjectLightBridge::RigRoom(rp) : nullptr;
        // switches all at once: until the whole switch is released with the rooms' maps (AtriumHold); else until its own room ends.
        // 12/10: the lamp's own story is never held (its maps show once solved): its furniture waits for its own room's solve
        // (14/10, Classic: show all floors together: the own story is held too, so its furniture waits for the release)
        wait = !room ? false
               : AtriumHold::AllAtOnce() && (AtriumHold::OwnStoryHeld() || !LevelLightShare::OnEditStory(room))
                   ? AtriumHold::SwitchHolding() && LevelLightShare::LampUrgency(room) > 1.0f
                   : RoomLightQueue::AwaitingSwitchLight(room);
    }
    if (!wait) { // the lights as the game set them, for the next switch (not just after one: the rig may hold its new lights)
        if (lastSwitch && now - lastSwitch < 100) return;
        if (g_rigSnaps.size() > (g_rigEpisodeOn ? kRigSnapsEpisodeMax : kRigSnapsMax)) g_rigSnaps.clear(), g_rigSnapsGen++;
        if (!g_lastSnap || g_lastSnapKey != key || g_lastSnapGen != g_rigSnapsGen) g_lastSnap = &g_rigSnaps[key], g_lastSnapKey = key, g_lastSnapGen = g_rigSnapsGen;
        RigSnap& s = *g_lastSnap;
        if (withRoom && g_rigEpisodeOn && s.tick && static_cast<int32_t>(s.frame - g_rigEpisodeFrame) < 0 && s.preEpisode != g_rigEpisodeFrame) {
            std::memcpy(s.prePs, s.ps, sizeof s.prePs); // (the lights from before the episode, once per episode)
            std::memcpy(s.preVs, s.vs, sizeof s.preVs);
            s.preHaveVs = s.haveVs;
            s.preTick = s.tick;
            s.preEpisode = g_rigEpisodeFrame;
        }
        if (rig) std::memcpy(s.ps, rig, sizeof s.ps);
        else std::memset(s.ps, 0, sizeof s.ps);
        s.haveVs = vl >= 4 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(vl - 4), &s.vs[0][0], 8));
        if (s.haveVs) h.vsNow = s.vs;
        if (s.preEpisode == g_rigEpisodeFrame && g_rigEpisodeOn &&
            (std::memcmp(s.ps, s.prePs, sizeof s.ps) != 0 || (s.haveVs && std::memcmp(s.vs, s.preVs, sizeof s.vs) != 0)))
            s.preEpisode = 0; // (it showed other lights in this episode: holding it now would turn it back)
        s.tick = now;
        s.frame = g_roomMapFrame;
        s.heldGame = 0;
        return;
    }
    const auto it = g_rigSnaps.find(key);
    if (it == g_rigSnaps.end()) return;
    RigSnap& s = it->second;
    const float (*snapPs)[4] = s.ps;
    const float (*snapVs)[4] = s.vs;
    bool snapHaveVs = s.haveVs;
    if (withRoom) { // taken in a frame before the episode began, and not long before it
        DWORD snapTick = s.tick;
        if (static_cast<int32_t>(s.frame - g_rigEpisodeFrame) >= 0) {
            // drawn during the episode before its room waited: its lights from before the episode, if it showed no others
            if (s.preEpisode != g_rigEpisodeFrame) {
                if (!s.heldGame) {
                    s.heldGame = 1; // (counted once)
                    g_rigEpisodeLate++;
                }
                return;
            }
            snapPs = s.prePs;
            snapVs = s.preVs;
            snapHaveVs = s.preHaveVs;
            snapTick = s.preTick;
        }
        if (static_cast<int32_t>(g_rigEpisodeTick - snapTick) > static_cast<int32_t>(kRigSnapFreshMs + 4000)) return; // (long before the edit)
        const uint64_t game = rig ? RigHash(rig) : 1;
        if (game != s.heldGame) { // the game's lights of this part changed while held: a change not shown
            if (s.heldGame) g_rigEpisodeChanges++;
            s.heldGame = game;
        }
        if (g_rigEpisodeParts.size() < 65536) g_rigEpisodeParts.insert(key);
        g_rigEpisodeLastHeld = now;
    } else if (static_cast<int32_t>(s.tick - lastSwitch) >= 0 || lastSwitch - s.tick > kRigSnapFreshMs + 4000)
        return; // taken before the latest switch (the hold covers every switch since its first), and not long before it
    if (rig) {
        std::memcpy(h.psGame, rig, sizeof h.psGame);
        SetPsConst(dev, 0, &snapPs[0][0], 8);
        std::memcpy(rig, snapPs, sizeof s.ps);
        h.ps = true;
    } else if (!snapHaveVs) return; // (nothing of it to hold)
    if (snapHaveVs && vl >= 4 && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(vl - 4), &h.vsGame[0][0], 8))) {
        SetVsConst(dev, static_cast<UINT>(vl - 4), &snapVs[0][0], 8);
        h.vs = true;
        h.vl = vl;
        h.vsNow = snapVs;
    }
    ApexUtil::CountOne(g_rigHeldDraws);
}
void ReleaseRig(IDirect3DDevice9* dev, const RigHeld& h) {
    if (h.ps) SetPsConst(dev, 0, &h.psGame[0][0], 8);
    if (h.vs) SetVsConst(dev, static_cast<UINT>(h.vl - 4), &h.vsGame[0][0], 8);
}

// Room-mode furniture draws (RigTracker mode 0). The room counts as dark (Rooms at Night acts fully, whatever the night
// level) when the rig holds a [NoLight] light: the game adds those only to a dark room.
template <typename DrawFn> D3D9Hooks::HookAction OnDrawInner(IDirect3DDevice9* dev, DrawFn draw) {
    if (!g_curVsIsObject || !g_curPs || g_inOwnCall) return OnDrawInnerCore(dev, draw);
    // Smooth lamp light on Sims (ObjectLightBridge SmoothSimRec): a Sim's rig, indoors or out, from its skin's draw
    if (NightLighting::SimSmoothLight())
        if (const uintptr_t simRig = RigTracker::CurrentRig(); simRig && RigPsInfoFor(g_curPs).simRig) ObjectLightBridge::NoteSimRig(simRig);
    if (RigMode() != 0) return OnDrawInnerCore(dev, draw);
    if (!kPublicBuild) ApexUtil::CountOne(g_fdMode0);
    // interior Sim skin follows Rooms at Night only with Natural Sim lighting on (not seen in game yet); off: drawn as in 4.3
    static const ShaderPatches::RigPsInfo kSimAsBefore;
    const ShaderPatches::RigPsInfo& analysed = RigPsInfoFor(g_curPs);
    const ShaderPatches::RigPsInfo& info = analysed.simSkin && !SunShadows::NaturalSims() ? kSimAsBefore : analysed;
    if (!kPublicBuild)
        if (!info.rigLights) ApexUtil::CountOne(g_fdNoChain);
    float rig[8][4] = {};
    const bool haveRig = info.rigLights && SUCCEEDED(dev->GetPixelShaderConstantF(0, &rig[0][0], 8));
    RigHeld held;
    if (haveRig) HoldRig(dev, rig, held); // a lamp switch's furniture: the lights from before it until its room shows the new light
    // a part whose shader has no rig chain is lit by its vertex lights alone (about a quarter of the room-mode draws): those
    // are held the same way, or the part led its room by up to a third of a second
    else if (!info.rigLights && g_curVsInfo && g_curVsInfo->patched.vertexLight >= 4) HoldRig(dev, nullptr, held);
    bool dark = false;
    for (int k = 0; k < 4 && haveRig && !dark; k++) dark = UnlitRooms::IsDarkRoomLight(rig[4 + k], rig[k]);
    UnlitRooms::SetDrawDark(dark);
    // the F6 furniture tracer (development build, only while a recording runs)
    const bool trace = Recorder::Active();
    const long aBefore = trace ? static_cast<long>(g_indoorDrawn.load()) : 0, bBefore = trace ? g_nightFurniture.load() : 0;
    float cubeGame = -1.0f;
    if (trace && info.cubeWeightConst >= 0) {
        float c[4] = {};
        if (SUCCEEDED(dev->GetPixelShaderConstantF(static_cast<UINT>(info.cubeWeightConst), c, 1))) cubeGame = c[info.cubeWeightLane];
    }
    const bool active = UnlitRooms::FurnitureActive();
    const float tint = active ? UnlitRooms::FurnitureTint() : 1.0f, ambient = active ? UnlitRooms::FurnitureAmbient() : 1.0f;
    D3D9Hooks::HookAction r;
    float chroma[3];
    const bool hued = active && !dark && RoomAmbientChroma(ObjectLightBridge::RigRoom(RigTracker::CurrentRig()), chroma);
    float simHue[3];
    const bool simHued = info.simSkin && !dark && SunShadows::NaturalSims() && RoomAmbientChroma(ObjectLightBridge::RigRoom(RigTracker::CurrentRig()), simHue);
    if (active) r = OnDrawFurniture(dev, draw, info, haveRig ? rig : nullptr, hued ? chroma : nullptr, held.vsNow, simHued ? simHue : nullptr);
    else {
        if (!kPublicBuild) g_fdInactive.fetch_add(1, std::memory_order_relaxed);
        r = simHued ? OnDrawCubeHue(dev, draw, simHue) : OnDrawInnerCore(dev, draw);
    }
    if (trace) {
        const int path = static_cast<long>(g_indoorDrawn.load()) != aBefore ? 1 : g_nightFurniture.load() != bBefore ? 2 : 0;
        TraceFurniture(dev, haveRig ? rig : nullptr, info.rigLights, path, dark, active, tint, cubeGame, cubeGame >= 0.0f ? cubeGame * ambient : cubeGame);
    }
    if (held.ps || held.vs) {
        if (r == D3D9Hooks::HookAction::Continue) { // the game's own draw, made here while its lights are held
            g_inOwnCall = true;
            draw();
            g_inOwnCall = false;
            r = D3D9Hooks::HookAction::Skip;
        }
        ReleaseRig(dev, held);
    }
    UnlitRooms::SetDrawDark(false);
    return r;
}

template <typename DrawFn> D3D9Hooks::HookAction OnDrawTracked(IDirect3DDevice9* dev, DrawFn draw) {
    if (g_inOwnCall) return D3D9Hooks::HookAction::Continue;
    if (g_stateUnknown) {
        // hooks registered mid-session (or after Shutdown): the shaders bound now never went through our Set*Shader
        // hooks, so read them from the device once (review 25/09)
        IDirect3DPixelShader9* ps = nullptr;
        IDirect3DVertexShader9* vs = nullptr;
        D3D9Hooks::SettleDeferredShaders(dev);
        dev->GetPixelShader(&ps);
        dev->GetVertexShader(&vs);
        TrackPs(ps, true);
        TrackVs(vs, true);
        if (ps) ps->Release(); // Classify / ClassifyVs pinned them
        if (vs) vs->Release();
        g_stateUnknown = false;
    }
    if (DevSwitches::kCompiled && SunShadows::TreeReceive()) NoteShadowPassDraw(dev); // (log only, one frame in 120)
    IDirect3DVertexShader9* foliage = g_curVsIsFoliage && g_objectFix.load(std::memory_order_relaxed) ? FoliageVsFor(dev, g_curVs) : nullptr;
    if (!foliage) return OnDrawInner(dev, draw);
    IDirect3DVertexShader9* original = g_curVs;
    // The wrap constants (VS c255, PatchFoliageVs runtimeWrap) carry the daytime curve (13/10): the per-instance lamp colours
    // c54..c56 (the rig, boosted at the night strength) were drawn at full strength by day; now x LampDay(night), 3% by day
    // and exactly the earlier defined constants at night. Restored after the draw (another shader may read c255).
    // (2.13.1) With the rigs' outdoor lamps on the reach law (ObjectReachLawScale, ObjectLightBridge ReachLawRec) the weight is
    // the plain Lambert N.L, as on every per-pixel lamp: leaves turned away from a lamp take none of it (the moon's sky term
    // stays), and the colours already carry the daytime curve (TerrainLightingPolicy::FoliageLampWeights).
    const bool reachLaw = LotLightBridge::ObjectReachLawScale() >= 0.0f;
    float weights[2];
    TerrainLightingPolicy::FoliageLampWeights(g_night.load(std::memory_order_relaxed), reachLaw, TesterToggles::foliageDayFix.load(std::memory_order_relaxed), weights);
    const bool dayScaled = !reachLaw && weights[0] < 1.0f / 1.5f; // the daytime curve scaled the wrap (status)
    const float wrap[4] = {weights[0], weights[1], 0.0f, 0.0f};
    if (reachLaw) ApexUtil::CountOne(g_foliageReachLaw);
    float oldWrap[4] = {};
    const bool wrapSaved = SUCCEEDED(dev->GetVertexShaderConstantF(ShaderPatches::kFoliageWrapConst, oldWrap, 1));
    // Development builds: per-vertex lamps (foliage_vertex_lamps) and the crowns for the ground shade (canopy_ground_shadow),
    // at night on reach-law rigs. A draw whose lamps cannot all be matched keeps the copy above.
    IDirect3DVertexShader9* drawVs = foliage;
    static std::vector<float> s_pvSaved(82 * 4);
    static float s_colSaved[27][4]; // the game's c54..c80 (lamp colours), put back after a per-vertex draw
    int pvBase = -1; // set: c[pvBase .. +81] were replaced for this draw and are put back after it
    if ((DevSwitches::FoliageVertexLamps() || DevSwitches::CanopyGroundShadow()) && reachLaw && g_night.load(std::memory_order_relaxed) > 0.01f) {
        int base = -1;
        IDirect3DVertexShader9* perVertex = DevSwitches::FoliageVertexLamps() ? FoliageVertexVsFor(dev, g_curVs, base) : nullptr;
        static std::vector<float> s_pv;
        const bool want = perVertex && base > 0;
        const bool matched = HookGuard::Run("Foliage per-vertex lamps", false, [&] { return FoliageVertexConstants(dev, want, s_pv); });
        const FolStepTimer setTimer(3);
        if (want && matched && SUCCEEDED(dev->GetVertexShaderConstantF(static_cast<UINT>(base), s_pvSaved.data(), 82)) &&
            SUCCEEDED(dev->GetVertexShaderConstantF(54, &s_colSaved[0][0], 27))) {
            g_inOwnCall = true;
            SetVsConst(dev, static_cast<UINT>(base), s_pv.data(), 82);
            SetVsConst(dev, 54, s_pv.data() + 82 * 4, 27); // the instances' own lamp colours
            g_inOwnCall = false;
            pvBase = base;
            drawVs = perVertex;
            g_foliageVertexDrawn.fetch_add(1, std::memory_order_relaxed);
        } else if (perVertex) {
            g_foliageVertexRefused.fetch_add(1, std::memory_order_relaxed);
        }
        static DWORD s_logged = 0;
        if (const DWORD now = GetTickCount(); now - s_logged > 30000) {
            s_logged = now;
            LOG_INFO(std::format("[Foliage] Per-vertex lamps: {} draws, {} kept the old path; instances by their own lamps: {} with none, {} with 1, {} with 2, {} with 3 "
                                 "({} without a crown shape); lamps left out by walls: {}; crowns for the ground shade: {}; camera drift corrected: up to {:.2f} m (places learned {}); tree draws with the sun shadow: {}; picks made again: {} changed the light, {} kept it",
                                 g_foliageVertexDrawn.load(), g_foliageVertexRefused.load(), g_foliageOwned[0].load(), g_foliageOwned[1].load(), g_foliageOwned[2].load(),
                                 g_foliageOwned[3].load(), g_foliageNoShape.load(), g_foliageWallOut.load(), g_crownCount.load(), g_eyeDriftMax.exchange(0.0f), g_eyeAnchors.Count(), g_treeShadowDrawn.load(), g_foliageRepickChanged.load(), g_foliageRepickSame.load()));
        }
    }
    if (LightProbe::Capturing()) {
        float eyeNow[3] = {};
        const bool eyeKnown = LotLightingMotion::CameraEye(eyeNow);
        g_objDrawInfo = std::format("mod draw: foliage | per-vertex lamps: {} | wrap weights {:.3f} {:.3f} ({}) | instance positions {} | camera eye {} offset ({:.2f} {:.2f} {:.2f})",
                                    pvBase > 0 ? "drawn" : "not used for this draw (the old path)", weights[0], weights[1], reachLaw ? "reach law" : "daytime curve",
                                    g_foliageOrigin.load() == 1 ? "relative to the camera" : g_foliageOrigin.load() == 2 ? "world" : "not known yet",
                                    eyeKnown ? std::format("({:.2f} {:.2f} {:.2f})", eyeNow[0], eyeNow[1], eyeNow[2]) : std::string("not read"), g_eyeOffset[0], g_eyeOffset[1],
                                    g_eyeOffset[2]) +
                        (pvBase > 0 ? g_foliageNote : std::string());
    }
    const FolStepTimer drawTimer(4);
    g_inOwnCall = true;
    SetVs(dev, drawVs);
    SetVsConst(dev, ShaderPatches::kFoliageWrapConst, wrap, 1);
    g_inOwnCall = false;
    if (dayScaled) ApexUtil::CountOne(g_foliageDayScaled);
    g_foliageSunConst = g_curVsInfo->patched.sunConst, g_foliageLightScale = g_curVsInfo->patched.lightScale; // (both copies write oT2.w alike)
    g_foliagePvTop = pvBase > 0 ? pvBase + 81 : -1;
    const D3D9Hooks::HookAction inner = OnDrawInner(dev, draw);
    g_foliageSunConst = g_foliageLightScale = g_foliagePvTop = -1;
    if (inner == D3D9Hooks::HookAction::Continue) {
        g_inOwnCall = true;
        draw();
        g_inOwnCall = false;
    }
    g_inOwnCall = true;
    SetVs(dev, original);
    if (wrapSaved) SetVsConst(dev, ShaderPatches::kFoliageWrapConst, oldWrap, 1);
    if (pvBase > 0) {
        SetVsConst(dev, static_cast<UINT>(pvBase), s_pvSaved.data(), 82); // the game's values of c[base .. base+81] again
        SetVsConst(dev, 54, &s_colSaved[0][0], 27);                       // and of its lamp colours
    }
    g_inOwnCall = false;
    g_objDrawInfo.clear();
    ApexUtil::CountOne(g_foliageDrawn);
    MarkClaimSource(ClaimSource::FoliageVertex);
    return D3D9Hooks::HookAction::Skip;
}

// ---- Census and false colour (development build). A draw is a "lamp-lit candidate" when it binds a baked light map
// (A8R8G8B8 managed, one level, up to 1024: room / wall / floor / lot maps; or a 256x256 DXT5 terrain map) or is drawn
// with an outdoor rig (RigTracker mode 2). Candidates no fix claimed (OnDrawTracked returned Continue) are painted
// magenta in false-colour mode, and the census records them per (VS, PS) pair for ApexRadiance_Censo.txt. ----
std::atomic<bool> g_falseColor{false};
std::atomic<int> g_censusFrames{0}; // frames left to record
bool g_censusPending = false;       // write the report when the frames are done
struct CensusRow {
    int draws = 0, claimed = 0;
    UINT prims = 0;
    int rig = -1;
    std::string tex;
};
std::map<std::pair<IDirect3DVertexShader9*, IDirect3DPixelShader9*>, CensusRow> g_census;

// Lighting + Bloom census: development-only, read-only diagnostic. Unlike the legacy census (shader-pair coverage),
// this also keeps a coarse world position and the day/twilight/night split so we can see which Apex paths still claim
// draws in daylight, and which known scene families can feed the game's bloom mask.
struct LightingBloomRow {
    int draws = 0, claimed = 0;
    int dayDraws = 0, dayClaimed = 0;
    int twilightDraws = 0, twilightClaimed = 0;
    int nightDraws = 0, nightClaimed = 0;
    UINT prims = 0;
    int rig = -1;
    int bloom = 0; // 0=no known bloom-mask family, 1=known (walls/objects/roofs), 2=possible (instanced structures)
    float minNight = 1.0f, maxNight = 0.0f;
    bool havePos = false;
    float x = 0, y = 0, z = 0;
    std::string path;
    std::string tex;
    std::array<int, kClaimSourceCount> sourceTotal{};
    std::array<int, kClaimSourceCount> sourceDay{};
    std::array<int, kClaimSourceCount> sourceTwilight{};
    std::array<int, kClaimSourceCount> sourceNight{};
    int unknownSourceTotal = 0;
    int unknownSourceDay = 0;
    int unknownSourceTwilight = 0;
    int unknownSourceNight = 0;
};
std::atomic<int> g_lightingBloomFrames{0};
bool g_lightingBloomPending = false;
using LightingBloomKey = std::tuple<IDirect3DVertexShader9*, IDirect3DPixelShader9*, int, int>;
std::map<LightingBloomKey, LightingBloomRow> g_lightingBloom;

std::unordered_map<IDirect3DPixelShader9*, bool> g_psIs3;
IDirect3DPixelShader9* g_magenta[2] = {}; // ps_2_0, ps_3_0
bool g_magentaTried = false;

bool LitCandidate(IDirect3DDevice9* dev, std::string& desc) {
    bool lit = false;
    for (DWORD s = 0; s < 16; s++) {
        IDirect3DBaseTexture9* b = nullptr;
        if (FAILED(dev->GetTexture(s, &b)) || !b) continue;
        D3DSURFACE_DESC d{};
        if (b->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(b)->GetLevelDesc(0, &d))) {
            const DWORD levels = b->GetLevelCount();
            if (d.Format == D3DFMT_A8R8G8B8 && d.Pool != D3DPOOL_DEFAULT && levels == 1 && d.Width <= 1024 && d.Height <= 1024) {
                lit = true;
                desc += std::format(" s{}:map{}x{}", s, d.Width, d.Height);
            } else if (d.Format == D3DFMT_DXT5 && d.Width == 256 && d.Height == 256 && levels <= 5) {
                lit = true;
                desc += std::format(" s{}:terrain", s);
            }
        }
        b->Release();
    }
    return lit;
}

const char* LightingBloomPath(int rig) {
    if (g_curClass == PsClass::ObjectRig) return "ObjectRig";
    if (g_curClass == PsClass::Roof) return "Roof";
    if (g_curClass == PsClass::RoofSnow) return "RoofSnow";
    if (g_curClass == PsClass::Lake) return "Lake";
    if (g_curClass == PsClass::WallGain) return "ExteriorWall";
    if (g_curVsIsFoliage) return "Foliage";
    if (g_curVsIsRoad) return "Road";
    if (g_curVsIsFloor) return "Floor";
    if (g_curClass == PsClass::FloorAtlas && !g_curVsIsSnowFloor) return "OutdoorFloor";
    if (g_curVsIsInstanced) return "Fence/Stair/Instanced";
    if (g_curVsIsSnowCover) return "SnowOnObject";
    if (g_curVsIsSnowRelief) return "SnowOnStair";
    if (g_curVsIsObject) return rig == 0 ? "IndoorObject" : "OutdoorObject";
    if (g_curClass == PsClass::LotLightSnow || g_curClass == PsClass::LotLightSnowCut) return "SnowLot";
    if (g_curClass == PsClass::WorldCandidate || g_curClass == PsClass::WorldMultiLight) return "WorldCandidate";
    if (g_curClass == PsClass::LotLight) return "LotLight";
    return "Other";
}

int LightingBloomFamily() {
    // docs/engine/shaders.md: walls, objects and roofs write the game's bloom mask in output alpha.
    if (g_curClass == PsClass::WallGain || g_curClass == PsClass::Roof || g_curClass == PsClass::RoofSnow || g_curClass == PsClass::ObjectRig || g_curVsIsObject) return 1;
    // Instanced structures use object-like shader families; keep them visible as "possible" until their alpha path is
    // captured directly instead of claiming that every variant definitely writes the same mask.
    if (g_curVsIsInstanced) return 2;
    return 0;
}

bool LightingBloomPosition(IDirect3DDevice9* dev, float& x, float& y, float& z) {
    float m[3][4] = {};
    int k = 8;
    if (g_curVsIsObject && g_curVsInfo && g_curVsInfo->patched.worldK >= 0) k = g_curVsInfo->patched.worldK;
    if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(k), &m[0][0], 3))) return false;
    x = m[0][3];
    y = m[1][3];
    z = m[2][3];
    return ApexMath::IsFinite(x) && ApexMath::IsFinite(y) && ApexMath::IsFinite(z) && ApexMath::Fabs(x) < 1e7f && ApexMath::Fabs(y) < 1e7f && ApexMath::Fabs(z) < 1e7f;
}

// ---- Exterior surface capture (developer, read-only): how every visible outdoor wall, fence, half wall, stair, floor,
// ground and roof draw receives its light. One row per shader pair and 0.5 m position cell; the first draw of a row also
// keeps its bound textures, render states and non-zero shader constants. ----
struct ExteriorRow {
    std::string path, psClass, tex, consts, states;
    int draws = 0, claimed = 0, rig = 0, prims = 0;
    uint32_t sources = 0;
    float x = 0, y = 0, z = 0, night = 0;
    bool havePos = false, lit = false;
};
std::atomic<int> g_exteriorFrames{0};
bool g_exteriorPending = false;
using ExteriorKey = std::tuple<IDirect3DVertexShader9*, IDirect3DPixelShader9*, int, int, int>;
std::map<ExteriorKey, ExteriorRow> g_exterior;

const char* PsClassName(PsClass c) {
    static constexpr const char* n[] = {"Unknown", "Other", "WorldCandidate", "WorldMultiLight", "WorldCompact", "LotLight", "ObjectRig", "Roof", "Lake", "Sea",
                                        "LakeWeather", "LotLightSnow", "LotLightSnowCut", "LotLightMelt", "RoofSnow", "WallGain", "FloorAtlas"};
    const size_t i = static_cast<size_t>(c);
    return i < std::size(n) ? n[i] : "?";
}

// The outdoor structure/ground families; "Other"/"IndoorObject" draws that bind a light map are kept as Unclassified
// because unpatched wall variants (ExteriorWallAOSI, UnlitExteriorWall, ...) land there (docs/engine/shaders.md).
const char* ExteriorPath(const char* path, bool litCandidate) {
    static constexpr const char* keep[] = {"ExteriorWall", "Road", "Floor", "OutdoorFloor", "Fence/Stair/Instanced", "SnowOnStair", "SnowLot", "LotLight", "WorldCandidate", "Roof", "RoofSnow"};
    for (const char* k : keep)
        if (std::strcmp(path, k) == 0) return path;
    if (litCandidate && (std::strcmp(path, "Other") == 0 || std::strcmp(path, "IndoorObject") == 0)) return "Unclassified(lit)";
    return nullptr;
}

std::string DescribeAllTextures(IDirect3DDevice9* dev) {
    std::string s;
    for (DWORD st = 0; st < 16; st++) {
        IDirect3DBaseTexture9* b = nullptr;
        if (FAILED(dev->GetTexture(st, &b)) || !b) continue;
        D3DSURFACE_DESC d{};
        if (b->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(b)->GetLevelDesc(0, &d))) {
            const DWORD levels = b->GetLevelCount();
            const char* role = "";
            if (d.Format == D3DFMT_A8R8G8B8 && d.Pool != D3DPOOL_DEFAULT && levels == 1 && d.Width <= 1024 && d.Height <= 1024) role = "=LIGHTMAP";
            else if (d.Format == D3DFMT_DXT5 && d.Width == 256 && d.Height == 256 && levels <= 5) role = "=TERRAINMAP";
            s += std::format(" s{}:fmt{:X} {}x{} L{} P{}{}", st, static_cast<unsigned>(d.Format), d.Width, d.Height, levels, static_cast<int>(d.Pool), role);
        } else {
            s += std::format(" s{}:type{}", st, static_cast<int>(b->GetType()));
        }
        b->Release();
    }
    return s;
}

std::string DescribeConstants(IDirect3DDevice9* dev) {
    std::string s;
    float c[64][4] = {};
    auto dump = [&](const char* tag, int count, bool ps) {
        if (FAILED(ps ? dev->GetPixelShaderConstantF(0, &c[0][0], count) : dev->GetVertexShaderConstantF(0, &c[0][0], count))) return;
        for (int i = 0; i < count; i++) {
            if (c[i][0] == 0 && c[i][1] == 0 && c[i][2] == 0 && c[i][3] == 0) continue;
            s += std::format("\n      {}c{}=({:.9g},{:.9g},{:.9g},{:.9g})", tag, i, c[i][0], c[i][1], c[i][2], c[i][3]);
        }
    };
    dump("PS ", 32, true);
    dump("VS ", 64, false);
    return s;
}

std::string DescribeStates(IDirect3DDevice9* dev) {
    DWORD v[6] = {};
    const D3DRENDERSTATETYPE rs[6] = {D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_ZWRITEENABLE, D3DRS_CULLMODE, D3DRS_ALPHATESTENABLE};
    for (int i = 0; i < 6; i++) dev->GetRenderState(rs[i], &v[i]);
    return std::format("blend={} src={} dst={} zwrite={} cull={} atest={}", v[0], v[1], v[2], v[3], v[4], v[5]);
}

bool PsIs3(IDirect3DPixelShader9* ps) {
    if (!ps) return false;
    auto it = g_psIs3.find(ps);
    if (it != g_psIs3.end()) return it->second;
    DWORD tok = 0;
    UINT size = 0;
    bool is3 = false;
    if (SUCCEEDED(ps->GetFunction(nullptr, &size)) && size >= 8) {
        std::vector<DWORD> t(size / 4);
        if (SUCCEEDED(ps->GetFunction(t.data(), &size))) tok = t[0];
        is3 = (tok & 0xFF00) == 0x0300;
    }
    g_psIs3[ps] = is3;
    return is3;
}

// (2.15.3, development builds) What the draws cost by the fix that took them: one draw in 16 is timed (performance
// counter), the game's draw that a fix made itself (the driver's time, g_drawCostDriver from UpdateHooks' draw calls) kept
// apart, and the row is the claim source the fix marked (several: their own row; none: the draws left to the game). Logged
// every 10 s with the frames between (render thread).
struct DrawCostRow {
    int64_t ticks = 0, driver = 0;
    uint32_t draws = 0;
};
DrawCostRow g_drawCost[kClaimSourceCount + 2]; // [kClaimSourceCount]: several sources, [+1]: not claimed
std::unordered_map<uint32_t, DrawCostRow> g_drawCostSeveral; // the "several fixes" row by its sources' mask
uint32_t g_drawCostTick = 0, g_drawCostFrame0 = 0;
DWORD g_drawCostLogAt = 0;
int64_t g_drawCostDriver = 0;
void LogDrawCost() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const uint32_t frames = g_roomMapFrame - g_drawCostFrame0;
    g_drawCostFrame0 = g_roomMapFrame;
    if (!frames || !f.QuadPart) return;
    std::array<size_t, kClaimSourceCount + 2> order{};
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [](size_t a, size_t b) { return g_drawCost[a].ticks - g_drawCost[a].driver > g_drawCost[b].ticks - g_drawCost[b].driver; });
    const double msPerTick = 1000.0 / static_cast<double>(f.QuadPart), scale = 16.0 / frames; // (one in 16 timed)
    std::string text;
    double own = 0, driver = 0;
    int shown = 0;
    for (size_t i : order) {
        const DrawCostRow& r = g_drawCost[i];
        if (!r.draws) continue;
        const double ms = static_cast<double>(r.ticks - r.driver) * msPerTick * scale;
        own += ms, driver += static_cast<double>(r.driver) * msPerTick * scale;
        if (shown++ < 10)
            text += std::format("{}{}: {:.0f} draws a frame, {:.2f} us each, {:.3f} ms a frame", shown > 1 ? "; " : "",
                                i < kClaimSourceCount ? kClaimSourceNames[i] : i == kClaimSourceCount ? "several fixes" : "left to the game", r.draws * scale,
                                static_cast<double>(r.ticks - r.driver) * msPerTick * 1000.0 / r.draws, ms);
    }
    for (DrawCostRow& r : g_drawCost) r = DrawCostRow{};
    std::string arch = g_archRowsCalls ? std::format(" | of it the floors' arch rows: {:.0f} a frame, {:.2f} us each", g_archRowsCalls * scale,
                                                     static_cast<double>(g_archRowsTicks) * msPerTick * 1000.0 / g_archRowsCalls)
                                       : std::string();
    if (g_fencePickCalls)
        arch += std::format(" | of it the fence lamp picks: {:.0f} a frame, {:.2f} us each", g_fencePickCalls * scale,
                            static_cast<double>(g_fencePickTicks) * msPerTick * 1000.0 / g_fencePickCalls);
    {
        // (development builds) the fence pick memo since the last line, and how often its keys moved
        static uint32_t s_hits = 0, s_misses = 0, s_gen = 0;
        static uint64_t s_state = 0;
        arch += std::format(" | fence pick memo: {} reused, {} computed (other group or empty {}, positions read again {}, lamp list changed {}, walls or slabs "
                            "changed {}; not kept {}); lamp list generation +{}, wall state {}; not used: switch off {}, turned off {}, F8 records {}, capture {}",
                            g_fencePickHits - s_hits, g_fencePickMisses - s_misses, g_fenceMissWhy[0], g_fenceMissWhy[1], g_fenceMissWhy[2], g_fenceMissWhy[3],
                            g_fenceMissWhy[4], g_lampMemoGen - s_gen, LevelLightShare::LampVisibilityState() == s_state ? "same" : "changed", g_fencePickBypass[0],
                            g_fencePickBypass[1], g_fencePickBypass[2], g_fencePickBypass[3]);
        for (uint32_t& b : g_fencePickBypass) b = 0;
        s_hits = g_fencePickHits, s_misses = g_fencePickMisses, s_gen = g_lampMemoGen, s_state = LevelLightShare::LampVisibilityState();
        for (uint32_t& w : g_fenceMissWhy) w = 0;
    }
    {
        static const char* const kStep[3] = {"groups noted for the ground shade", "positions read", "per-piece runs (with their draws)"};
        for (int s = 0; s < 3; s++)
            if (g_fenceStepCalls[s])
                arch += std::format(" | of it the fence {}: {:.0f} a frame, {:.2f} us each", kStep[s], g_fenceStepCalls[s] * scale,
                                    static_cast<double>(g_fenceStepTicks[s]) * msPerTick * 1000.0 / g_fenceStepCalls[s]);
        arch += std::format(" | fence grid built {} times, its gaps {} times, {} groups; {} of {} fence draws kept a far group's key, {} its positions; instance reads {} from the copy, {} with a lock ({} buffers copied, {:.1f} MB)",
                            g_fenceGridBuilds, g_fenceGapBuilds, g_fenceGroups.size(), g_fenceFarKept, g_fenceNoted, g_groupFarKept, InstanceCopy::g_hits, InstanceCopy::g_locks,
                            InstanceCopy::g_copies.size(), InstanceCopy::g_bytes / 1048576.0);
        g_fenceFarKept = 0, g_fenceNoted = 0, g_groupFarKept = 0, InstanceCopy::g_hits = 0, InstanceCopy::g_locks = 0;
        g_fenceGridBuilds = 0, g_fenceGapBuilds = 0;
        for (int s = 0; s < 3; s++) g_fenceStepTicks[s] = 0, g_fenceStepCalls[s] = 0;
        static const char* const kFol[8] = {"mesh box", "constants read", "instances", "per-vertex constants saved and set", "draw with the constants put back",
                                            "instance key and lookup", "instance pick check", "instance constants"};
        for (int s = 0; s < 8; s++)
            if (g_folStepCalls[s])
                arch += std::format(" | of it the foliage {}: {:.0f} a frame, {:.2f} us each", kFol[s], g_folStepCalls[s] * scale,
                                    static_cast<double>(g_folStepTicks[s]) * msPerTick * 1000.0 / g_folStepCalls[s]);
        for (int s = 0; s < 8; s++) g_folStepTicks[s] = 0, g_folStepCalls[s] = 0;
    }
    for (int s = 0; s < kFixSteps; s++) {
        if (g_fixStepCalls[s])
            arch += std::format(" | of it the {}: {:.0f} a frame, {:.2f} us each", kFixStepNames[s], g_fixStepCalls[s] * scale,
                                static_cast<double>(g_fixStepTicks[s]) * msPerTick * 1000.0 / g_fixStepCalls[s]);
        g_fixStepTicks[s] = 0, g_fixStepCalls[s] = 0;
    }
    {
        // the three costliest source sets of "several fixes"
        std::vector<std::pair<uint32_t, DrawCostRow>> sets(g_drawCostSeveral.begin(), g_drawCostSeveral.end());
        std::sort(sets.begin(), sets.end(), [](const auto& a, const auto& b) { return a.second.ticks - a.second.driver > b.second.ticks - b.second.driver; });
        for (size_t i = 0; i < sets.size() && i < 3; i++) {
            std::string names;
            for (uint32_t m = sets[i].first; m; m &= m - 1) names += std::format("{}{}", names.empty() ? "" : "+", kClaimSourceNames[std::countr_zero(m)]);
            const DrawCostRow& r = sets[i].second;
            arch += std::format(" | several fixes {}: {:.0f} draws a frame, {:.2f} us each", names, r.draws * scale, static_cast<double>(r.ticks - r.driver) * msPerTick * 1000.0 / r.draws);
        }
        g_drawCostSeveral.clear();
    }
    if (DevSwitches::DrawLightCache() || DevSwitches::LazyShaderRestore()) {
        // (per-draw-light-cache.md) since the last line
        static uint32_t s_obj[5] = {};
        static D3D9Hooks::DeferredRestoreCounts s_lazy;
        const D3D9Hooks::DeferredRestoreCounts lazy = D3D9Hooks::DeferredRestoreCountsNow();
        arch += std::format(" | object draw cache: {} reused, {} computed, {} not used, {} checked, {} differed; lazy shader restore: {} left bound, {} reused, "
                            "{} put back, {} checked, {} differed",
                            g_objMemoHits - s_obj[0], g_objMemoMisses - s_obj[1], g_objMemoBypass - s_obj[2], g_objMemoChecks - s_obj[3], g_objMemoDiffs - s_obj[4],
                            lazy.deferred - s_lazy.deferred, lazy.reused - s_lazy.reused, lazy.flushed - s_lazy.flushed, lazy.checked - s_lazy.checked,
                            lazy.mismatches - s_lazy.mismatches);
        s_obj[0] = g_objMemoHits, s_obj[1] = g_objMemoMisses, s_obj[2] = g_objMemoBypass, s_obj[3] = g_objMemoChecks, s_obj[4] = g_objMemoDiffs, s_lazy = lazy;
    }
    g_archRowsTicks = 0, g_archRowsCalls = 0, g_fencePickTicks = 0, g_fencePickCalls = 0;
    {
        long w[kIndoorWhy];
        for (int i = 0; i < kIndoorWhy; i++) w[i] = g_indoorWhy[i].exchange(0, std::memory_order_relaxed);
        std::copy(std::begin(w), std::end(w), std::begin(g_indoorWhyLast));
        g_indoorWhyFrames = frames;
        if (Recorder::Active())
            LOG_INFO(std::format("[IndoorWhy] object draws: {} smooth room light; on the game's rig: no rig {}, outdoor rig {}, smooth off or no shader info {}, ps_2_x {}, "
                                 "no room map with known directional maps {}, patch or scale failed {}, set in a wall {}",
                                 w[6], w[7], w[0], w[1], w[2], w[3], w[4], w[5]));
    }
    LOG_INFO(std::format("[LotLightBridge] Draw cost by fix over {} frames (1 draw in 16 timed, the fixes' own time): {:.3f} ms a frame in all, {:.3f} ms a frame "
                         "in the driver for the game draws the fixes made; {}{}",
                         frames, own, driver, text, arch));
}
template <typename DrawFn> D3D9Hooks::HookAction DrawCostSampled(IDirect3DDevice9* dev, DrawFn draw) {
    if ((++g_drawCostTick & 15) != 0) return OnDrawTracked(dev, draw);
    g_claimSourceMask = 0;
    g_drawCostDriver = 0;
    struct TimedScope {
        TimedScope() { g_drawCostTimed = true; }
        ~TimedScope() { g_drawCostTimed = false; } // (also when a fix throws: the hook's catch makes the draw)
    };
    LARGE_INTEGER t0, t1;
    D3D9Hooks::HookAction r;
    {
        const TimedScope timed;
        QueryPerformanceCounter(&t0);
        r = OnDrawTracked(dev, draw);
        QueryPerformanceCounter(&t1);
    }
    const uint32_t m = g_claimSourceMask;
    DrawCostRow& row = g_drawCost[!m ? kClaimSourceCount + 1 : (m & (m - 1)) ? kClaimSourceCount : static_cast<size_t>(std::countr_zero(m))];
    row.ticks += t1.QuadPart - t0.QuadPart;
    row.driver += g_drawCostDriver;
    row.draws++;
    if (m & (m - 1)) {
        DrawCostRow& set = g_drawCostSeveral[m];
        set.ticks += t1.QuadPart - t0.QuadPart, set.driver += g_drawCostDriver, set.draws++;
    }
    if (const DWORD now = GetTickCount(); now - g_drawCostLogAt >= 10000) {
        if (g_drawCostLogAt) LogDrawCost();
        else g_drawCostFrame0 = g_roomMapFrame, std::fill(std::begin(g_drawCost), std::end(g_drawCost), DrawCostRow{});
        g_drawCostLogAt = now;
    }
    return r;
}

// ---- The frame views of a capture burst (development build, LotLightBridge::SetFrameView): one frame each ----
LotLightBridge::FrameView g_frameView = LotLightBridge::FrameView::None;
UINT g_viewW = 0, g_viewH = 0;
LotLightBridge::FrameViewResult g_viewResult;
IDirect3DPixelShader9* g_classPs[FrameClasses::kCount][2] = {}; // ps_2_0, ps_3_0
IDirect3DTexture9* g_whiteTex = nullptr;
std::unordered_map<IDirect3DPixelShader9*, uint16_t> g_psCubes; // the samplers a shader declares as cubes

bool ScreenTarget(IDirect3DDevice9* dev) {
    IDirect3DSurface9* rt = nullptr;
    D3DSURFACE_DESC d{};
    D3DVIEWPORT9 vp{};
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return false;
    rt->GetDesc(&d);
    rt->Release();
    return d.Width == g_viewW && d.Height == g_viewH && SUCCEEDED(dev->GetViewport(&vp)) && vp.X == 0 && vp.Y == 0 && vp.Width == g_viewW && vp.Height == g_viewH;
}

// A 64 px cube is bound where the shader declares a cube: the reflection probe's specular cube (two draws of a capture; the
// 32 px cube next to it is something else). It says the surface reads that cube, not that it is metal
bool ReadsCube(IDirect3DDevice9* dev) {
    auto [it, fresh] = g_psCubes.try_emplace(g_curPs, uint16_t{0});
    if (fresh) {
        const std::vector<DWORD> t = ShaderCode(g_curPs);
        for (size_t k = 0; k + 2 < t.size(); k++)
            // dcl: the texture type in bits 27-30 of its next token (cube = 3), the sampler register after it
            if ((t[k] & 0xFFFF) == 0x001F && ((t[k + 1] >> 27) & 0xF) == 3 && (((t[k + 2] >> 28) & 7) | (((t[k + 2] >> 11) & 3) << 3)) == 10 && (t[k + 2] & 0x7FF) < 16)
                it->second |= static_cast<uint16_t>(1u << (t[k + 2] & 0x7FF));
    }
    for (DWORD s = 0; s < 16; s++) {
        if (!(it->second & (1u << s))) continue;
        IDirect3DBaseTexture9* b = nullptr;
        if (FAILED(dev->GetTexture(s, &b)) || !b) continue;
        D3DSURFACE_DESC d{};
        const bool cube = b->GetType() == D3DRTYPE_CUBETEXTURE && SUCCEEDED(static_cast<IDirect3DCubeTexture9*>(b)->GetLevelDesc(0, &d)) && d.Width == 64;
        b->Release();
        if (cube) return true;
    }
    return false;
}

int DrawClass(IDirect3DDevice9* dev) {
    if (ReadsCube(dev)) return FrameClasses::kReadsCube;
    switch (g_curClass) {
    case PsClass::ObjectRig: return FrameClasses::kObject;
    case PsClass::LotLight: case PsClass::LotLightSnow: case PsClass::LotLightSnowCut: case PsClass::LotLightMelt: return FrameClasses::kLotSurface;
    case PsClass::Roof: case PsClass::RoofSnow: return FrameClasses::kRoof;
    case PsClass::WallGain: return FrameClasses::kWall;
    case PsClass::FloorAtlas: return FrameClasses::kFloor;
    case PsClass::Lake: case PsClass::Sea: case PsClass::LakeWeather: return FrameClasses::kWater;
    case PsClass::WorldCandidate: case PsClass::WorldMultiLight: case PsClass::WorldCompact: return FrameClasses::kTerrain;
    default: return FrameClasses::kOther;
    }
}

// (the colour lives in the shader: no constant of the game is touched)
IDirect3DPixelShader9* ClassPs(IDirect3DDevice9* dev, int cls) {
    const int v = PsIs3(g_curPs) ? 1 : 0;
    IDirect3DPixelShader9*& ps = g_classPs[cls][v];
    if (ps) return ps;
    const FrameClasses::Class& c = FrameClasses::kClasses[cls];
    const DWORD code[] = {v ? 0xFFFF0300u : 0xFFFF0200u, 0x05000051u, 0xA00F0000u, std::bit_cast<DWORD>(c.r / 255.0f), std::bit_cast<DWORD>(c.g / 255.0f),
                          std::bit_cast<DWORD>(c.b / 255.0f), 0x3F800000u, // def c0, r, g, b, 1
                          0x02000001u, 0x800F0800u, 0xA0E40000u,             // mov oC0, c0
                          0x0000FFFFu};
    if (FAILED(dev->CreatePixelShader(code, &ps))) ps = nullptr;
    return ps;
}

// Light maps by the rule read from the captures, on a depth-tested draw: a render target of another size than the screen, a
// single-level 32-bit map of at least 128 px (under that: the 64 px tables), a 256 px DXT5 terrain map. Unverified beyond them
void NoteMaps(IDirect3DDevice9* dev) {
    constexpr size_t kMaxListed = 512;
    auto& maps = g_viewResult.maps;
    for (DWORD s = 0; s < 16 && maps.size() < kMaxListed; s++) {
        IDirect3DBaseTexture9* b = nullptr;
        if (FAILED(dev->GetTexture(s, &b)) || !b) continue;
        D3DSURFACE_DESC d{};
        const bool flat = b->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(b)->GetLevelDesc(0, &d));
        const bool target = d.Pool == D3DPOOL_DEFAULT && (d.Usage & D3DUSAGE_RENDERTARGET) && (d.Width != g_viewW || d.Height != g_viewH);
        const bool baked = d.Pool != D3DPOOL_DEFAULT && d.Format == D3DFMT_A8R8G8B8 && b->GetLevelCount() == 1 && d.Width >= 128 && d.Height >= 128;
        const bool terrain = d.Format == D3DFMT_DXT5 && d.Width == 256 && d.Height == 256 && b->GetLevelCount() <= 5;
        if (flat && (target || baked || terrain) && std::find(maps.begin(), maps.end(), b) == maps.end()) maps.push_back(b); // (its reference goes with it)
        else b->Release();
    }
}

// Colour textures to white for one draw, back when this ends. The textures: DXT with mips of at least 128 px, what albedo is in
// the captures. Left alone: cubes, render targets, 32-bit maps and tables, terrain maps. There is no way to tell a colour texture
// by its sampler (these shaders carry no names and their order differs): a specular or normal map of that shape goes white too.
// A cut-out or blended draw keeps its textures: white has an alpha of 1 and would fill its holes.
// (Two levels: the census' light map rule takes single-level 32-bit textures, and the fixes must not take this one for a map.)
struct WhitenTextures {
    IDirect3DDevice9* dev;
    IDirect3DBaseTexture9* saved[16] = {};
    bool any = false;
    explicit WhitenTextures(IDirect3DDevice9* d) : dev(d) {
        DWORD blend = 0, atest = 0;
        dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
        dev->GetRenderState(D3DRS_ALPHATESTENABLE, &atest);
        if (blend || atest) return;
        if (!g_whiteTex) {
            if (FAILED(dev->CreateTexture(2, 2, 2, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_whiteTex, nullptr))) return;
            for (UINT level = 0; level < 2; level++) {
                D3DLOCKED_RECT lr{};
                if (FAILED(g_whiteTex->LockRect(level, &lr, nullptr, 0))) continue;
                for (UINT y = 0; y < 2u >> level; y++) std::memset(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch, 0xFF, 8 >> level);
                g_whiteTex->UnlockRect(level);
            }
        }
        for (DWORD s = 0; s < 16; s++) {
            IDirect3DBaseTexture9* b = nullptr;
            if (FAILED(dev->GetTexture(s, &b)) || !b) continue;
            D3DSURFACE_DESC d{};
            const bool colour = b->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(b)->GetLevelDesc(0, &d)) && d.Pool != D3DPOOL_DEFAULT &&
                                (d.Format == D3DFMT_DXT1 || d.Format == D3DFMT_DXT3 || d.Format == D3DFMT_DXT5) && d.Width >= 128 && d.Height >= 128 && b->GetLevelCount() > 1 &&
                                !(d.Format == D3DFMT_DXT5 && d.Width == 256 && d.Height == 256 && b->GetLevelCount() <= 5);
            if (!colour) {
                b->Release();
                continue;
            }
            saved[s] = b;
            SetTex(dev, s, g_whiteTex);
            any = true;
        }
    }
    ~WhitenTextures() {
        for (DWORD s = 0; s < 16; s++)
            if (saved[s]) {
                SetTex(dev, s, saved[s]);
                saved[s]->Release();
            }
    }
};

template <typename DrawFn> D3D9Hooks::HookAction OnDrawView(IDirect3DDevice9* dev, DrawFn draw) {
    using LotLightBridge::FrameView;
    DWORD z = 0, write = 0;
    dev->GetRenderState(D3DRS_ZENABLE, &z);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE, &write);
    if (!z || !(write & 7) || !g_curPs || !ScreenTarget(dev)) {
        g_viewResult.left++;
        return OnDrawTracked(dev, draw);
    }
    const auto drawn = [&] { // the draw as it is, also when no fix claimed it
        if (OnDrawTracked(dev, draw) != D3D9Hooks::HookAction::Continue) return;
        g_inOwnCall = true;
        draw();
        g_inOwnCall = false;
    };
    if (g_frameView == FrameView::WhiteAlbedo) {
        const WhitenTextures white(dev);
        drawn();
        g_viewResult.drawn += white.any ? 1 : 0;
        g_viewResult.left += white.any ? 0 : 1;
        return D3D9Hooks::HookAction::Skip;
    }
    const int cls = DrawClass(dev);
    NoteMaps(dev);
    drawn();
    IDirect3DPixelShader9* flat = ClassPs(dev, cls);
    if (!flat) return D3D9Hooks::HookAction::Skip;
    DWORD zFunc = 0, zWrite = 0, blend = 0, atest = 0;
    dev->GetRenderState(D3DRS_ZFUNC, &zFunc);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &atest);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPs(dev, flat);
    draw();
    SetPs(dev, original);
    g_inOwnCall = false;
    dev->SetRenderState(D3DRS_ZFUNC, zFunc);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, zWrite);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, blend);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, atest);
    g_viewResult.drawn++;
    return D3D9Hooks::HookAction::Skip;
}

template <typename DrawFn> D3D9Hooks::HookAction OnDraw(IDirect3DDevice9* dev, DrawFn draw) {
    if (kPublicBuild || g_inOwnCall) return OnDrawTracked(dev, draw);
    if (g_frameView != LotLightBridge::FrameView::None) return OnDrawView(dev, draw);
    const bool fc = g_falseColor.load(std::memory_order_relaxed);
    const bool census = g_censusFrames.load(std::memory_order_relaxed) > 0;
    const bool lightingBloom = g_lightingBloomFrames.load(std::memory_order_relaxed) > 0;
    const bool exterior = g_exteriorFrames.load(std::memory_order_relaxed) > 0;
    if (!fc && !census && !lightingBloom && !exterior) return DrawCostSampled(dev, draw);

    std::string desc;
    const int rig = RigMode();
    const bool litCandidate = LitCandidate(dev, desc) || rig == 2;
    const int bloomFamily = lightingBloom ? LightingBloomFamily() : 0;
    // Exterior capture: classify and read the state before the draw, since a handler may change it while re-issuing
    const char* exteriorPath = exterior ? ExteriorPath(LightingBloomPath(rig), litCandidate) : nullptr;
    ExteriorRow* exRow = nullptr;
    if (exteriorPath) {
        float x = 0, y = 0, z = 0;
        const bool havePos = LightingBloomPosition(dev, x, y, z);
        const ExteriorKey key{g_curVs, g_curPs, havePos ? static_cast<int>(std::lround(x * 2.0f)) : 0, havePos ? static_cast<int>(std::lround(y * 2.0f)) : 0,
                              havePos ? static_cast<int>(std::lround(z * 2.0f)) : 0};
        auto [it, added] = g_exterior.try_emplace(key);
        exRow = &it->second;
        if (added) {
            exRow->path = exteriorPath;
            exRow->psClass = PsClassName(g_curClass);
            exRow->rig = rig;
            exRow->lit = litCandidate;
            exRow->havePos = havePos;
            exRow->x = x, exRow->y = y, exRow->z = z;
            exRow->night = g_night.load(std::memory_order_relaxed);
            exRow->tex = DescribeAllTextures(dev);
            exRow->consts = DescribeConstants(dev);
            exRow->states = DescribeStates(dev);
        }
    }
    const bool candidate = litCandidate || bloomFamily != 0 || exRow;
    g_claimSourceMask = 0;
    const D3D9Hooks::HookAction r = OnDrawTracked(dev, draw);
    if (exRow) {
        exRow->draws++;
        exRow->claimed += r == D3D9Hooks::HookAction::Skip ? 1 : 0;
        exRow->prims += g_curPrims;
        exRow->sources |= g_claimSourceMask;
    }
    if (!candidate) return r;
    const bool claimed = r == D3D9Hooks::HookAction::Skip;

    if (census && litCandidate) {
        CensusRow& row = g_census[{g_curVs, g_curPs}];
        row.draws++;
        row.claimed += claimed ? 1 : 0;
        row.prims += g_curPrims;
        row.rig = rig;
        if (row.tex.empty()) row.tex = desc.empty() ? " (so rig)" : desc;
    }

    if (lightingBloom) {
        float x = 0, y = 0, z = 0;
        const bool havePos = LightingBloomPosition(dev, x, y, z);
        const int qx = havePos ? static_cast<int>(std::lround(x * 2.0f)) : 0;
        const int qz = havePos ? static_cast<int>(std::lround(z * 2.0f)) : 0;
        LightingBloomRow& row = g_lightingBloom[{g_curVs, g_curPs, qx, qz}];
        row.draws++;
        row.claimed += claimed ? 1 : 0;
        row.prims += g_curPrims;
        row.rig = rig;
        row.bloom = std::max(row.bloom, bloomFamily);
        const float night = g_night.load(std::memory_order_relaxed);
        row.minNight = std::min(row.minNight, night);
        row.maxNight = std::max(row.maxNight, night);
        if (night <= 0.01f) {
            row.dayDraws++;
            row.dayClaimed += claimed ? 1 : 0;
        } else if (night >= 0.99f) {
            row.nightDraws++;
            row.nightClaimed += claimed ? 1 : 0;
        } else {
            row.twilightDraws++;
            row.twilightClaimed += claimed ? 1 : 0;
        }
        if (claimed) {
            bool attributed = false;
            for (size_t i = 0; i < kClaimSourceCount; i++) {
                if (!(g_claimSourceMask & (1u << static_cast<unsigned>(i)))) continue;
                attributed = true;
                row.sourceTotal[i]++;
                if (night <= 0.01f) row.sourceDay[i]++;
                else if (night >= 0.99f) row.sourceNight[i]++;
                else row.sourceTwilight[i]++;
            }
            if (!attributed) {
                row.unknownSourceTotal++;
                if (night <= 0.01f) row.unknownSourceDay++;
                else if (night >= 0.99f) row.unknownSourceNight++;
                else row.unknownSourceTwilight++;
            }
        }
        if (!row.havePos && havePos) {
            row.havePos = true;
            row.x = x;
            row.y = y;
            row.z = z;
        }
        if (row.path.empty()) row.path = LightingBloomPath(rig);
        if (row.tex.empty()) row.tex = desc.empty() ? (rig == 2 ? " outdoor rig" : "") : desc;
    }

    if (claimed || !fc || !litCandidate || !g_curPs) return r;
    if (!g_magentaTried) {
        g_magentaTried = true;
        for (int v = 0; v < 2; v++) {
            const DWORD code[] = {v ? 0xFFFF0300u : 0xFFFF0200u, 0x05000051u, 0xA00F0000u, 0x3F800000u, 0u, 0x3F800000u, 0x3F800000u, // def c0, 1, 0, 1, 1
                                  0x02000001u, 0x800F0800u, 0xA0E40000u,                                                           // mov oC0, c0
                                  0x0000FFFFu};
            if (FAILED(dev->CreatePixelShader(code, &g_magenta[v]))) g_magenta[v] = nullptr;
        }
    }
    IDirect3DPixelShader9* m = g_magenta[PsIs3(g_curPs) ? 1 : 0];
    if (!m) return r;
    IDirect3DPixelShader9* original = g_curPs;
    g_inOwnCall = true;
    SetPs(dev, m);
    draw();
    SetPs(dev, original);
    g_inOwnCall = false;
    return D3D9Hooks::HookAction::Skip;
}

void WriteCensus() {
    try {
        const std::filesystem::path base = std::filesystem::path(ApexPaths::ApexDirectory());
        const std::filesystem::path dir = base / L"Censo";
        std::filesystem::create_directories(dir);
        std::ofstream out(base / L"ApexRadiance_Censo.txt", std::ios::trunc);
        out << APEX_PRODUCT_NAME " census: draws that get baked light (light map) or an outdoor rig, per shader pair\n"
               "columns: draws | fixed | triangles | rig | VS hash/size | PS hash/size | textures\n\n";
        auto code = [](auto* sh, uint32_t& hash, UINT& size) {
            std::vector<DWORD> t;
            size = 0;
            hash = 0;
            if (sh && SUCCEEDED(sh->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
                t.resize(size / 4);
                if (FAILED(sh->GetFunction(t.data(), &size))) t.clear();
            }
            uint32_t h = 2166136261u;
            for (DWORD d : t) h = (h ^ d) * 16777619u;
            hash = t.empty() ? 0 : h;
            return t;
        };
        int unclaimed = 0;
        for (auto& [key, row] : g_census) {
            uint32_t vh, ph;
            UINT vsz, psz;
            const auto vs = code(key.first, vh, vsz);
            const auto ps = code(key.second, ph, psz);
            const bool none = row.claimed == 0;
            unclaimed += none ? 1 : 0;
            out << std::format("{} {:5} | {:5} | {:7} | {:2} | VS {:08X}/{} | PS {:08X}/{} |{}\n", none ? "SEM" : "ok ", row.draws, row.claimed, row.prims, row.rig, vh, vsz, ph,
                               psz, row.tex);
            if (none) {
                if (!vs.empty()) std::ofstream(dir / std::format("VS_{:08X}.bin", vh), std::ios::binary).write(reinterpret_cast<const char*>(vs.data()), vsz);
                if (!ps.empty()) std::ofstream(dir / std::format("PS_{:08X}.bin", ph), std::ios::binary).write(reinterpret_cast<const char*>(ps.data()), psz);
            }
        }
        out << std::format("\n{} pairs, {} without a fix (code in Apex Radiance\\Censo)\n", g_census.size(), unclaimed);
        LOG_INFO(std::format("[LotLightBridge] Census written: {} pairs, {} without a fix", g_census.size(), unclaimed));
    } catch (...) {
    }
    g_census.clear();
}

void WriteLightingBloomCensus() {
    try {
        const std::filesystem::path base = std::filesystem::path(ApexPaths::ApexDirectory());
        std::ofstream out(base / L"ApexRadiance_LightingBloomCensus.txt", std::ios::trunc);
        out << APEX_PRODUCT_NAME " Lighting + Bloom Census (read-only diagnostic)\n"
               "Purpose: show visible draw families that Apex claims during day/twilight/night and known/possible game bloom-mask producers.\n"
               "Bloom labels are family-level diagnostics, not measured output alpha: YES = documented walls/objects/roofs; POSSIBLE = instanced structures pending direct alpha capture.\n"
               "Day <= 0.01, Twilight 0.01..0.99, Night >= 0.99 (g_night).\n"
               "claim sources are the exact Apex draw path(s) that acted; counts are total/day/twilight/night and one draw may have more than one source.\n\n"
               "columns: path | rig | bloom | draws/fixed | day/fixed | twilight/fixed | night/fixed | night range | triangles | position | VS hash/size | PS hash/size | claim sources total/day/twilight/night | textures\n\n";

        auto code = [](auto* sh, uint32_t& hash, UINT& size) {
            std::vector<DWORD> t;
            size = 0;
            hash = 0;
            if (sh && SUCCEEDED(sh->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
                t.resize(size / 4);
                if (FAILED(sh->GetFunction(t.data(), &size))) t.clear();
            }
            uint32_t h = 2166136261u;
            for (DWORD d : t) h = (h ^ d) * 16777619u;
            hash = t.empty() ? 0 : h;
        };

        int dayModifiedRows = 0, bloomRows = 0, totalDraws = 0, totalClaimed = 0, unknownSourceRows = 0;
        for (const auto& [key, row] : g_lightingBloom) {
            IDirect3DVertexShader9* vs = std::get<0>(key);
            IDirect3DPixelShader9* ps = std::get<1>(key);
            uint32_t vh = 0, ph = 0;
            UINT vsz = 0, psz = 0;
            code(vs, vh, vsz);
            code(ps, ph, psz);
            totalDraws += row.draws;
            totalClaimed += row.claimed;
            dayModifiedRows += row.dayClaimed > 0 ? 1 : 0;
            bloomRows += row.bloom != 0 ? 1 : 0;
            const char* bloom = row.bloom == 1 ? "YES" : row.bloom == 2 ? "POSSIBLE" : "no";
            const std::string pos = row.havePos ? std::format("({:.1f},{:.1f},{:.1f})", row.x, row.y, row.z) : "(unknown)";
            std::string sources;
            for (size_t i = 0; i < kClaimSourceCount; i++) {
                if (!row.sourceTotal[i]) continue;
                if (!sources.empty()) sources += ",";
                sources += std::format("{}={}/{}/{}/{}", kClaimSourceNames[i], row.sourceTotal[i], row.sourceDay[i], row.sourceTwilight[i], row.sourceNight[i]);
            }
            if (row.unknownSourceTotal) {
                if (!sources.empty()) sources += ",";
                sources += std::format("UNKNOWN={}/{}/{}/{}", row.unknownSourceTotal, row.unknownSourceDay, row.unknownSourceTwilight, row.unknownSourceNight);
                unknownSourceRows++;
            }
            if (sources.empty()) sources = "-";
            out << std::format("{:<22} | {:2} | {:8} | {:4}/{:<4} | {:4}/{:<4} | {:4}/{:<4} | {:4}/{:<4} | {:.3f}..{:.3f} | {:7} | {:>22} | VS {:08X}/{} | PS {:08X}/{} | {} |{}\n",
                               row.path, row.rig, bloom, row.draws, row.claimed, row.dayDraws, row.dayClaimed, row.twilightDraws, row.twilightClaimed,
                               row.nightDraws, row.nightClaimed, row.minNight, row.maxNight, row.prims, pos, vh, vsz, ph, psz, sources, row.tex);
        }
        out << std::format("\nSUMMARY: {} rows, {} draws, {} Apex-claimed draws, {} rows modified in full daylight, {} bloom-family rows, {} rows with an unattributed Apex claim.\n",
                           g_lightingBloom.size(), totalDraws, totalClaimed, dayModifiedRows, bloomRows, unknownSourceRows);
        out << "Interpretation: rows with day/fixed > 0 are the first candidates for daylight-lighting review. claim sources identify the Apex path that actually acted; Bloom=YES/POSSIBLE identifies families worth a direct alpha/composite probe next.\n";
        LOG_INFO(std::format("[LotLightBridge] Lighting + Bloom census written: {} rows, {} daylight-modified, {} unattributed", g_lightingBloom.size(), dayModifiedRows, unknownSourceRows));
    } catch (...) {
    }
    g_lightingBloom.clear();
}

void WriteExteriorCapture() {
    try {
        const std::filesystem::path base = std::filesystem::path(ApexPaths::ApexDirectory());
        const std::filesystem::path dir = base / L"ExteriorSurfaces";
        std::filesystem::create_directories(dir);
        std::ofstream out(base / L"ApexRadiance_ExteriorSurfaces.txt", std::ios::trunc);
        out << APEX_PRODUCT_NAME " Exterior Surface Capture (read-only diagnostic, 3 frames)\n"
               "One row per VS/PS pair and 0.5 m cell of the position read from VS c8..c10 (or the object's world constant); for wall,\n"
               "floor and terrain batches that position may be a batch origin, not a single surface.\n"
               "fixed = draws Apex re-issued (Skip); sources = the Apex paths that acted; textures: fmt hex D3DFORMAT, L levels, P pool,\n"
               "LIGHTMAP = A8R8G8B8 1-mip lot/room/wall map, TERRAINMAP = DXT5 256x256 terrain light map. Constants = first draw of the row.\n"
               "Unclassified(lit) = a light-mapped draw no Apex class recognises (unpatched wall variants; may include interior surfaces).\n"
               "For the CPU-side lights per lot/story, also save a Lighting snapshot (Light Diag) at the same moment.\n\n";
        auto code = [](auto* sh, uint32_t& hash, UINT& size) {
            std::vector<DWORD> t;
            size = 0;
            hash = 0;
            if (sh && SUCCEEDED(sh->GetFunction(nullptr, &size)) && size >= 8 && size <= 65536) {
                t.resize(size / 4);
                if (FAILED(sh->GetFunction(t.data(), &size))) t.clear();
            }
            uint32_t h = 2166136261u;
            for (DWORD d : t) h = (h ^ d) * 16777619u;
            hash = t.empty() ? 0 : h;
            return t;
        };
        std::map<std::string, std::vector<const std::pair<const ExteriorKey, ExteriorRow>*>> byPath;
        for (const auto& item : g_exterior) byPath[item.second.path].push_back(&item);
        out << "SUMMARY (rows / draws / fixed per family):\n";
        for (const auto& [path, rows] : byPath) {
            int d = 0, f = 0;
            for (const auto* r : rows) d += r->second.draws, f += r->second.claimed;
            out << std::format("  {:<22} {:5} rows {:6} draws {:6} fixed\n", path, rows.size(), d, f);
        }
        std::map<uint32_t, bool> saved;
        int files = 0;
        for (const auto& [path, rows] : byPath) {
            out << std::format("\n==== {} ====\n", path);
            for (const auto* item : rows) {
                const ExteriorRow& row = item->second;
                uint32_t vh, ph;
                UINT vsz, psz;
                const auto vs = code(std::get<0>(item->first), vh, vsz);
                const auto ps = code(std::get<1>(item->first), ph, psz);
                std::string sources;
                for (size_t i = 0; i < kClaimSourceCount; i++)
                    if (row.sources & (1u << static_cast<unsigned>(i))) sources += std::string(sources.empty() ? "" : ",") + kClaimSourceNames[i];
                if (sources.empty()) sources = row.claimed ? "UNKNOWN" : "game only";
                const std::string pos = row.havePos ? std::format("({:.2f},{:.2f},{:.2f})", row.x, row.y, row.z) : "(unknown)";
                out << std::format("  VS {:08X}/{} PS {:08X}/{} class={} rig={} lit={} night={:.3f} pos={} draws={} fixed={} tris={} sources={}\n    {}\n    textures:{}",
                                   vh, vsz, ph, psz, row.psClass, row.rig, row.lit ? 1 : 0, row.night, pos, row.draws, row.claimed, row.prims, sources, row.states, row.tex);
                out << "\n    constants:" << row.consts << "\n";
                for (auto [h, sz, t, tag] : {std::tuple{vh, vsz, &vs, "VS"}, std::tuple{ph, psz, &ps, "PS"}}) {
                    if (t->empty() || files >= 300 || !saved.try_emplace(h, true).second) continue;
                    std::ofstream(dir / std::format("{}_{:08X}.bin", tag, h), std::ios::binary).write(reinterpret_cast<const char*>(t->data()), sz);
                    files++;
                }
            }
        }
        out << std::format("\n{} rows, {} shader files in Apex Radiance\\ExteriorSurfaces\n", g_exterior.size(), files);
        LOG_INFO(std::format("[LotLightBridge] Exterior surface capture written: {} rows, {} shader files", g_exterior.size(), files));
    } catch (...) {
    }
    g_exterior.clear();
}

bool g_keepChunks = false; // Shutdown(true): a reinstall keeps the chunk maps, smoothed maps and atlas (same world)

void ClearChunks() {
    for (auto& [k, v] : g_chunks)
        if (v.tex) v.tex->Release();
    g_chunks.clear();
    g_chunkOfTexture.clear();
    LightmapSmooth::Clear();
}

} // namespace

namespace LotLightBridge {
void ForgetSunShadowMap() { ForgetSunShadow(nullptr); }
bool ReadInstances(IDirect3DVertexBuffer9* vb, unsigned off, unsigned n, bool wait, std::vector<unsigned char>& out) {
    void* p = nullptr;
    bool locked = false;
    if (FAILED(InstanceCopy::Read(vb, off, n, &p, D3DLOCK_READONLY | (wait ? 0 : D3DLOCK_DONOTWAIT), &locked)) || !p) return false;
    out.assign(static_cast<const unsigned char*>(p), static_cast<const unsigned char*>(p) + n);
    if (locked) vb->Unlock();
    return true;
}
int LightMatrixLayout() { return g_lightMatrixLayout; }

// A C++ exception inside a hook would unwind into the game: turn the whole bridge off instead (review 25/09). Called from catch
// blocks, so it only sets flags (07/10, players' Runtime Error: an allocation there, perhaps with no memory left, could throw
// again and end the game); the status and the log line follow at the next Present (ReportHookFailure).
void HookFailed() noexcept {
    g_hookFailed = true;
}

// Present: the status and the log line of a HookFailed, once
void ReportHookFailure() {
    static std::atomic<bool> reported{false};
    if (!g_hookFailed || reported.exchange(true)) return;
    g_status = "Off after an internal error (see ApexRadiance_LOG.txt)";
    LOG_ERROR("[LotLightBridge] Exception inside the draw hook: fixes off until the game restarts");
}

void UpdateHooks() {
    static std::mutex m; // Install runs off the render thread at startup while Present may call the setters
    // Present holds the registration lock while its callbacks call the setters: take it first (one lock order, #90)
    std::unique_lock<std::recursive_mutex> reg(D3D9Hooks::RegistrationLock(), std::defer_lock);
    std::unique_lock<std::mutex> lock(m, std::defer_lock);
    std::lock(reg, lock);
    const bool on = !g_hookFailed && (g_enabled.load() || g_objectFix.load() || g_roofFix.load() || g_waterFix.load() || g_wallEnabled.load());
    if (on && !g_hooksRegistered) {
        g_stateUnknown = true;
        D3D9Hooks::RegisterSetRenderTarget(kHookName, [](D3D9Hooks::DeviceContext& ctx, DWORD index, IDirect3DSurface9* rt) {
            if (index != 0 || !rt) return D3D9Hooks::HookAction::Continue;
            IDirect3DSurface9* bb = nullptr;
            D3DSURFACE_DESC target{}, screen{};
            if (SUCCEEDED(ctx.device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
                g_offScreenTarget = SUCCEEDED(rt->GetDesc(&target)) && SUCCEEDED(bb->GetDesc(&screen)) &&
                                    (target.Width != screen.Width || target.Height != screen.Height);
                bb->Release();
            }
            return D3D9Hooks::HookAction::Continue;
        });
        D3D9Hooks::RegisterSetPixelShader(kHookName, [](D3D9Hooks::DeviceContext&, IDirect3DPixelShader9* ps) {
            if (!g_inOwnCall && !g_hookFailed) try {
                    TrackPs(ps);
                } catch (...) {
                    HookFailed();
                }
            return D3D9Hooks::HookAction::Continue;
        });
        D3D9Hooks::RegisterSetVertexShader(kHookName, [](D3D9Hooks::DeviceContext&, IDirect3DVertexShader9* vs) {
            if (!g_inOwnCall && !g_hookFailed) try {
                    TrackVs(vs);
                } catch (...) {
                    HookFailed();
                }
            return D3D9Hooks::HookAction::Continue;
        });
        D3D9Hooks::RegisterDrawIndexedPrimitive(kHookName,
            [](D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
                if (g_hookFailed) return D3D9Hooks::HookAction::Continue;
                bool drawn = false; // the game's draw made by OnDraw: after an exception it is not made a second time (07/10)
                DrawRigScope rigScope;
                try {
                    g_curPrims = prims;
                    g_curDipBase = static_cast<UINT>(bvi), g_curDipMin = minV, g_curDipNum = numV;
                    NoteSolidMesh(ctx.device,type,bvi,minV,numV,start,prims,g_curVsIsInstanced);
                    IDirect3DVertexShader9* const terrainUv = TerrainUvVs(ctx.device);
                    const D3D9Hooks::HookAction r = OnDraw(ctx.device, [&]() {
                        drawn = true;
                        D3D9Hooks::ReissueScope reissue; // only the observers of re-issued draws run for it (d3d9_hooks.h)
                        WithTerrainUv(ctx.device, terrainUv, [&] {
                            if (kPublicBuild || !g_drawCostTimed) ctx.device->DrawIndexedPrimitive(type, bvi, minV, numV, start, prims);
                            else {
                                LARGE_INTEGER a, b;
                                QueryPerformanceCounter(&a);
                                ctx.device->DrawIndexedPrimitive(type, bvi, minV, numV, start, prims);
                                QueryPerformanceCounter(&b);
                                g_drawCostDriver += b.QuadPart - a.QuadPart;
                            }
                        });
                    });
                    if (r != D3D9Hooks::HookAction::Continue || drawn || !terrainUv) return r;
                    drawn = true; // (the game's draw, with the terrain copy: made here, so the chain skips the device call)
                    {
                        D3D9Hooks::ReissueScope reissue;
                        WithTerrainUv(ctx.device, terrainUv, [&] { ctx.device->DrawIndexedPrimitive(type, bvi, minV, numV, start, prims); });
                    }
                    return D3D9Hooks::HookAction::Skip;
                } catch (...) {
                    g_inOwnCall = false;
                    HookFailed();
                    return drawn ? D3D9Hooks::HookAction::Skip : D3D9Hooks::HookAction::Continue;
                }
            });
        D3D9Hooks::RegisterDrawPrimitive(kHookName, [](D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, UINT start, UINT prims) {
            if (g_hookFailed) return D3D9Hooks::HookAction::Continue;
            bool drawn = false; // as above
            DrawRigScope rigScope;
            try {
                g_curPrims = prims;
                g_curDipNum = 0;
                IDirect3DVertexShader9* const terrainUv = TerrainUvVs(ctx.device);
                const D3D9Hooks::HookAction r = OnDraw(ctx.device, [&]() {
                    drawn = true;
                    D3D9Hooks::ReissueScope reissue;
                    WithTerrainUv(ctx.device, terrainUv, [&] {
                        if (kPublicBuild || !g_drawCostTimed) ctx.device->DrawPrimitive(type, start, prims);
                        else {
                            LARGE_INTEGER a, b;
                            QueryPerformanceCounter(&a);
                            ctx.device->DrawPrimitive(type, start, prims);
                            QueryPerformanceCounter(&b);
                            g_drawCostDriver += b.QuadPart - a.QuadPart;
                        }
                    });
                });
                if (r != D3D9Hooks::HookAction::Continue || drawn || !terrainUv) return r;
                drawn = true; // (as above: the game's draw with the terrain copy)
                {
                    D3D9Hooks::ReissueScope reissue;
                    WithTerrainUv(ctx.device, terrainUv, [&] { ctx.device->DrawPrimitive(type, start, prims); });
                }
                return D3D9Hooks::HookAction::Skip;
            } catch (...) {
                g_inOwnCall = false;
                HookFailed();
                return drawn ? D3D9Hooks::HookAction::Skip : D3D9Hooks::HookAction::Continue;
            }
        });
        g_hooksRegistered = true;
        if (g_status == "Off") g_status = "Waiting for the first draw";
    } else if (!on && g_hooksRegistered) {
        // Both locks stay held, as PostScene's SyncHooks: releasing the registration lock here took m before it again (m,
        // then UnregisterAll's lock), the inverse of a Present-time setter. Its wait for the render thread is bounded (1 s).
        D3D9Hooks::UnregisterAll(kHookName);
        g_hooksRegistered = false;
        if (!g_keepChunks) ClearChunks();
        g_status = "Off";
    }
}

void SetEnabled(bool on) {
    g_enabled = on;
    if (!on) {
        if (!g_keepChunks) ClearChunks();
        g_status = "Off";
    }
    UpdateHooks();
}

void SetObjectShadowFix(bool on) {
    g_objectFix = on;
    UpdateHooks();
}

// The Counters' side of the furniture gain (no patched shader there): CounterLightingConfig.y, written into the game's vector, which
// its bind 0x006A7700 copies for each lot draw. Only after the game set it (flag bit 2, 0x006A7904 writes it once). gain 0: as the game set it.
// UNVERIFIED in game: that the Counters shader reads this copy (the lot's +0x288 picks it; the log's line gives the value written)
float g_counterY = 0.0f; // the game's value, read once
void SetCounterGain(float gain) {
    const uintptr_t clc = GameAddr::Get(GameAddr::Id::CounterConfig), flags = GameAddr::Get(GameAddr::Id::CounterConfigFlags);
    if (!clc || !flags || !(*reinterpret_cast<const DWORD*>(flags) & 2)) return;
    float* y = reinterpret_cast<float*>(clc + 4);
    if (g_counterY == 0.0f) {
        g_counterY = *y;
        LOG_INFO(std::format("[LotLightBridge] Counters' directional light: CounterLightingConfig.y {:.3f}, x{:.2f} at full night", g_counterY, TerrainLightingPolicy::FurnitureLampGain(1.0f)));
    }
    *y = gain > 0.0f ? g_counterY * gain : g_counterY;
}

void SetNightLevel(float level) {
    g_night = level < 0 ? 0.0f : (level > 1 ? 1.0f : level);
    SetCounterGain(g_indoorSmooth.load(std::memory_order_relaxed) ? TerrainLightingPolicy::FurnitureLampGain(g_night.load(std::memory_order_relaxed)) : 0.0f);
}
void SetRigNightLevel(float level) { g_rigNight = level < 0 ? 0.0f : (level > 1 ? 1.0f : level); }
void SetSkyLevel(float level) { g_skyNight = level < 0 ? 0.0f : (level > 1 ? 1.0f : level); }

void SetRoofFix(bool on, float strength) {
    g_roofStrength = strength;
    if (g_roofFix.load() != on) {
        g_roofFix = on;
        UpdateHooks();
    }
}

void SetWaterFix(bool on, float strength, float reflection, bool filter, bool preserveColors) {
    g_waterFilter = filter;
    g_waterColorCompression = preserveColors;
    g_waterStrength = strength;
    g_waterRefl = reflection;
    if (g_waterFix.load() != on) {
        g_waterFix = on;
        UpdateHooks();
    }
}

void SetSidewalkClear(float amount) { g_sidewalkClear = amount < 0 ? 0.0f : (amount > 1 ? 1.0f : amount); }

void OnWorldChanged() {
    ForgetGroundMaps(); // (keyed by the old world's buffers)
    ClearChunks();
    RoomMapPadding::Clear();
    g_rigRoomWaits.clear(); // (keyed by the old world's room addresses)
    // A direct lamp pool/memo belongs to this world too. Never illuminate new
    // geometry with old-world rows while waiting for a successful enumeration.
    g_allLamps.clear();
    g_allCones.clear();
    for (LampCone& c : g_lampCone) c = LampCone{};
    g_lampCount = g_lastLampCandidates = 0;
    std::memset(g_lampData, 0, sizeof g_lampData);
    g_lampMemoGen = 1;
    for (auto& memo : g_lampMemo) memo.gen = 0;
    for (auto& memo : g_pickMemo) memo.gen = 0; // (2.15.3) the generation starts again at 1: picks kept under the old ones would match it again
    for (auto& memo : g_fencePick) memo.gen = 0;
    g_enumLights.clear();
    g_lotLampCur.clear();
    g_lotsNow.clear();
    g_lampFrame = 0;
    g_lampRefreshNow = true;
    g_lampSwitchPrev.clear();
    g_lotLampSig.clear(); // the next enumeration starts the new world's lots from scratch (all new: nothing counted)
    g_lampsAnimated = 0; // current-world classification count, not a cumulative event total
    g_lotSeen.clear();
    g_quietLogAt.clear();
    g_bakeSnap = LotLightBridge::BakeSnapshot{};
    g_lastUserLots.clear();
    g_lotRects.clear(); // soft lot edges: the next Present reads the new world's lots
    g_lotRectsGen++;
    g_lotBase.clear();
    g_lotDrawSeen.clear();
    g_lotArrivals.clear();
    {
        std::lock_guard<std::mutex> lk(g_lodHeldMx);
        g_lodHeld.clear();
        g_lodHeldCount.store(0, std::memory_order_release);
    }
    g_lodGoneLots.clear();
    g_detailKnown = false;
    g_detailedSince.clear();
    g_detailSwitchAt.clear();
    g_lampEditRefresh = false;
    g_lotRectMiss = true;
    g_haveLastEdgeRect = false;
    g_shadeQueue.clear(); // the lamp shades waiting or building belong to the previous world's lots
    g_fenceGroups.clear(); // (garden walls of the old world)
    g_fenceBirths.clear();
    g_fenceCuts.clear();
    g_fenceOpen.clear();
    g_gates.clear();
    g_fenceBusy.clear();
    g_fencePlaceKey.clear();
    g_fencePlaceBusy.clear();
    g_fenceGen++;
    g_meshBoxes.clear();
    g_fenceWalls = 0;
    // (14/10) the rest of the old world: the lamps leaving roofed rooms (rows, cones, lights), the lots' masks and shades
    // (their keys would stop the same lot ids being built again), the instanced groups' centres (keyed by buffer address)
    g_exitLampRows.clear();
    g_exitCones.clear();
    g_exitList.clear();
    ReleaseLotMasks(); // (2.15.3: with the chunks' shades, whose texels are made again only where a lot changes)
    g_groupCentres.clear();
    g_centreBusy.clear();
    g_groupAtPlace.clear();
    // (2.15.3) the foliage meshes' boxes (keyed by vertex buffer address: a buffer of the new world made at an old one's
    // address took that mesh's box and instance count) and the instances' picks of the old world's lamps
    g_foliageMeshes.clear();
    g_foliageInstances.clear();
}

void SetSoftLotEdges(bool on) { g_softEdges = on; }

void SetIndoorSmooth(bool on) { g_indoorSmooth = on; }
void SetSmoothRoomMaps(bool on) { g_roomMapSmooth = on; }
std::string RoomMapSmoothStatus() {
    return std::format("B-spline reads {}: {} room-lit shaders, walls {} draws, floors {} draws | left to the game: caps {}, unknown vertex shader {}, wall blocks off the grid {}, "
                       "point filter {} | draws with the arch copy {}, with the copy without arches {} | floor draws read off the walls {} | object floor reads off the walls {} (story or layout not known {})",
                       g_roomMapSmooth.load() ? "on" : "off", g_roomMapPs.size(), g_roomWallDrawn.load(), g_roomFloorDrawn.load(), g_roomCapsRefused.load(),
                       g_roomUnknownVs.load(), g_roomBandsOff.load(), g_roomPointFilter.load(), g_archCopyDraws.load(), g_archPlainDraws.load(), g_roomFloorWallDraws.load(), g_roomReadOn.load(), g_roomReadOff.load());
}

std::string IndoorWhyText() {
    const long* w = g_indoorWhyLast;
    if (!g_indoorWhyFrames) return "\n==== INDOOR OBJECT LIGHT ====\n(not measured yet: the draw cost window is 10 s)\n";
    const double f = static_cast<double>(g_indoorWhyFrames);
    return std::format("\n==== INDOOR OBJECT LIGHT (object draws a frame over the last {} frames) ====\n"
                       "smooth room light {:.1f} (against a wall, through the wall mask: {} draws in all; set in a wall, each face its own side: {})\n"
                       "on the game's rig: no rig {:.1f}, outdoor rig {:.1f}, smooth off or no shader info {:.1f}, ps_2_x {:.1f}, no room map with known "
                       "directional maps {:.1f}, patch or scale failed {:.1f}, set in a wall {:.1f}\n",
                       g_indoorWhyFrames, w[6] / f, g_indoorWallsSmooth.load(), g_doorsPerSide.load(), w[7] / f, w[0] / f, w[1] / f, w[2] / f, w[3] / f, w[4] / f, w[5] / f);
}

std::string IndoorSmoothStatus() {
    return std::format("{} | smooth stairs / instanced draws: {} | indoor objects: {} (map scale from the vertex shader {}, from the map size {}; against a wall, through the wall mask {}; doors, each face its own side {})",
                       g_indoorSmooth.load() ? "on" : "off", g_basisSmoothDrawn.load(), g_indoorDrawn.load(), g_indoorUvFromVs.load(), g_indoorUvFallback.load(),
                       g_indoorWallsSmooth.load(), g_doorsPerSide.load());
}

void SetGroundBrightness(float ground, float roads, float lotLamps) {
    g_lotMapGain = lotLamps < 0.25f ? 0.25f : (lotLamps > 3.0f ? 3.0f : lotLamps);
    g_groundGain = ground < 0.25f ? 0.25f : (ground > 3.0f ? 3.0f : ground);
    g_roadGain = roads < 0.25f ? 0.25f : (roads > 3.0f ? 3.0f : roads);
}

std::string GroundBrightnessStatus() {
    return std::format("ground x{:.2f}, roads x{:.2f}, lot lamps on lot grass x{:.2f} (now x{:.2f} / x{:.2f} at night level {:.2f}) | draws with the gain: {} | terrain shaders: {}", g_groundGain.load(),
                       g_roadGain.load(), g_lotMapGain.load(), GroundGain(), RoadGain(), g_night.load(), g_groundGainDraws.load(), g_terrainLampConst.size());
}

std::string LotEdgeStatus() {
    if (!g_softEdges.load()) return "off";
    std::string s = std::format("on, band {:.1f} m | lots known: {} | lot passes feathered: {} | without a lot rectangle: {}", kEdgeBand, g_lotRects.size(),
                                g_edgeMatched.load(), g_edgeUnmatched.load());
    if (g_haveLastEdgeRect)
        s += std::format(" | last: lot {:08X}{:08X} {:.0f} x {:.0f} m at ({:.1f}, {:.1f})", g_lastEdgeRect.lotHi, g_lastEdgeRect.lotLo, g_lastEdgeRect.w, g_lastEdgeRect.d,
                         g_lastEdgeRect.tx, g_lastEdgeRect.tz);
    return s;
}

std::string LotShadeStatus() { return LotShadeStatusText(); }

int ChunkCount() { return static_cast<int>(g_chunks.size()); }

bool ObjectLampColourAt(const void* light, const float* point, float rgb[3], const float* ext) { return ObjectLampColourAtImpl(light, point, rgb, ext); }
float ObjectReachLawScale() {
    if (!g_objPixel.load(std::memory_order_relaxed) || !g_objPixelLamps.load(std::memory_order_relaxed) || !LevelLightShare::RealisticReachActive()) return -1.0f;
    const float night = g_rigNight.load(std::memory_order_relaxed);
    const float native = NativeWallFresh() ? static_cast<float>(g_nativeWallScale) : TerrainLightingPolicy::LampDay(night);
    return TerrainLightingPolicy::ReachLampScale(native, night, g_wallEnabled.load(std::memory_order_relaxed), g_wallGain.load(std::memory_order_relaxed),
                                                 g_objPixelLampStrength.load(std::memory_order_relaxed) / kPixelLampTrimUnit);
}
void SetObjectPixelLamps(bool on, float strength) {
    g_objPixel = on;
    g_objPixelStrength = strength;
}

void SetObjectPixelLights(bool on, float strength) {
    g_objPixelLamps = on;
    g_objPixelLampStrength = strength;
}

void SetWindowOutdoor(bool on) { g_windowOutdoor = on; }

std::string WindowOutdoorStatus() {
    return std::format("{} | window parts lit outdoors: {} ({} with the directional maps read off the walls) | left to the game (no basis uv rows): {}", g_windowOutdoor.load() ? "on" : "off",
                       g_windowDrawn.load(), g_windowWallDraws.load(), g_windowRefused.load());
}

void SetFenceGroundLight(bool on, float strength) {
    g_fenceFix = on;
    g_fenceStrength = strength;
}

void SetWallGain(float gain, bool enabled) {
    gain = gain < 0.25f ? 0.25f : (gain > 8.0f ? 8.0f : gain);
    const bool was = g_wallEnabled.load();
    g_wallGain = gain;
    g_wallEnabled = enabled;
    if (was != enabled) UpdateHooks();
}

std::string WallStatus() {
    return std::format("outside walls: strength {:.2f} | draws: {} | vanilla bloom alpha preserved: {} | fallback: {} | variants seen: {}",
                       g_wallGain.load(), g_wallDrawn.load(), g_wallBloomPreserved.load(), g_wallBloomFallback.load(), g_wallConst.size());
}

std::string WaterStatus() {
    return std::format("water: {} | draws with reflection: {}", g_waterFix.load() ? (g_waterPs ? "active" : "waiting") : "off", g_waterDrawn.load());
}

void SetFrameView(FrameView view, unsigned w, unsigned h) {
    g_frameView = view;
    g_viewW = w;
    g_viewH = h;
    g_viewResult = {};
    g_psCubes.clear();
}
FrameViewResult TakeFrameView() {
    g_frameView = FrameView::None;
    return std::exchange(g_viewResult, {});
}
void SetFalseColor(bool on) { g_falseColor = on; }
bool FalseColor() { return g_falseColor.load(); }

void RequestCensus() {
    if (g_censusPending) return;
    g_census.clear();
    g_censusPending = true;
    g_censusFrames = 3;
}

std::string CensusStatus() { return g_censusPending ? "writing..." : "ready"; }

void RequestLightingBloomCensus() {
    if (g_lightingBloomPending) return;
    g_lightingBloom.clear();
    g_lightingBloomPending = true;
    g_lightingBloomFrames = 3;
}

std::string LightingBloomCensusStatus() { return g_lightingBloomPending ? "capturing..." : "ready"; }

void RequestExteriorCapture() {
    if (g_exteriorPending) return;
    g_exterior.clear();
    g_exteriorPending = true;
    g_exteriorFrames = 3;
}

std::string ExteriorCaptureStatus() { return g_exteriorPending ? "capturing..." : "ready"; }

// Lamp posts of other lots (LevelLightShare::GatherLotId): a post placed, moved or switched reaches the outdoor rooms of
// the lots around it only when they gather again (the game sends the post's own lot only). The lots whose box lies within
// kCrossLotReach of a post that changed gather once no drag is engaged and no post has changed for kCrossLotQuietMs: a drag
// sends them once, as it is let go, with the post where it stopped (a lot it left included), inside the edit hold that
// shows them with the post's own lot.
constexpr DWORD kCrossLotQuietMs = 200;
constexpr float kCrossLotReach = 24.0f; // m (the lot shade's widest lamp reach, ShadeGrid)
std::vector<LevelLightShare::CrossLotEvent> g_crossLotEvents;
std::vector<uint64_t> g_crossLotDue;
DWORD g_crossLotLast = 0;
void CrossLotTick(DWORD now) {
    LevelLightShare::TakeCrossLotEvents(g_crossLotEvents);
    for (const auto& ev : g_crossLotEvents) {
        g_crossLotLast = now;
        const float px = 0.5f * (ev.rect[0] + ev.rect[2]), pz = 0.5f * (ev.rect[1] + ev.rect[3]);
        for (const LotRect& r : g_lotRects) {
            const uint64_t lot = static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo;
            if (lot == ev.lot || LevelLightShare::GpuDrawsPosts(ev.lot, lot)) continue; // (Real-time outdoor lamps draws them there)
            float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
            for (int c = 0; c < 4; c++) {
                const float lx = (c & 1) ? r.w : 0.0f, lz = (c & 2) ? r.d : 0.0f, wx = r.m0 * lx + r.m8 * lz + r.tx, wz = r.m2 * lx + r.m10 * lz + r.tz;
                x0 = std::min(x0, wx), x1 = std::max(x1, wx), z0 = std::min(z0, wz), z1 = std::max(z1, wz);
            }
            if (px < x0 - kCrossLotReach || px > x1 + kCrossLotReach || pz < z0 - kCrossLotReach || pz > z1 + kCrossLotReach) continue;
            if (std::find(g_crossLotDue.begin(), g_crossLotDue.end(), lot) == g_crossLotDue.end()) g_crossLotDue.push_back(lot);
        }
    }
    if (g_crossLotDue.empty() || now - g_crossLotLast < kCrossLotQuietMs || DragLite::Engaged()) return;
    for (uint64_t lot : g_crossLotDue) LevelLightShare::RegatherOutdoorById(lot);
    if (!kPublicBuild) LOG_INFO(std::format("[LotLightBridge] Lamp posts of other lots changed: {} lot(s) around them gather their outdoor rooms again", g_crossLotDue.size()));
    g_crossLotDue.clear();
}

void OnPresent() {
    if (DevSwitches::kCompiled) MeasureMemory(); // development builds (memory_owners)
    PumpSolidMeshes();
    ReleaseIdleMaskTextures(); // (left_lot_release, every 10 s)
    FenceGroupsGone();
    CrossLotTick(GetTickCount());
    ++g_roomMapFrame; // (the room map size memo is per frame)
    g_lotDrawTick = GetTickCount();
    // the furniture's lamp edit episode is over once no switch, edit hold or trailing room remains (2.13.1: one log line)
    g_rigTrailing = TesterToggles::furnitureWithRoom.load(std::memory_order_relaxed) && AtriumHold::Trailing();
    if (g_rigEpisodeOn && !RigEpisodeWanted()) {
        g_rigEpisodeOn = false;
        if (!g_rigEpisodeParts.empty() || g_rigEpisodeLate > 0) {
            const std::string text = std::format("Lamp edit furniture: {} object parts kept their lights until their room showed the new light, shown with it {} ms after the edit "
                                                 "({} light changes of theirs not shown; {} parts had shown new lights before their room waited, left as they were; "
                                                 "{} draws held before their room was marked)",
                                                 g_rigEpisodeParts.size(), g_rigEpisodeLastHeld ? g_rigEpisodeLastHeld - g_rigEpisodeTick : 0, g_rigEpisodeChanges,
                                                 g_rigEpisodeLate, g_rigGraceHeld.exchange(0));
            LOG_INFO("[LotLightBridge] " + text);
            if (Recorder::Active()) Recorder::Note("[switch] " + text);
        }
        g_rigEpisodeParts.clear();
    }
    if (const DWORD now = GetTickCount(); now - g_rigSweepAt >= kRigSnapSweepMs) {
        g_rigSweepAt = now;
        if (!g_rigEpisodeOn && !RigEpisodeWanted())
            if (std::erase_if(g_rigSnaps, [now](const auto& kv) { return now - kv.second.tick > kRigSnapKeepMs; })) g_rigSnapsGen++;
    }
    ReportHookFailure();
    // the lamp shade on lot ground follows "Walls shade lamp light near the ground" (14/10; the same wall copy as "Buildings
    // block lamp light on trees and objects"); a switch remakes every lot's texture (without or with its shade)
    if (const bool shadeOn = LevelLightShare::GroundShadeOn() && TesterToggles::groundShade.load(std::memory_order_relaxed); shadeOn != g_shadeOn) {
        g_shadeOn = shadeOn;
        for (auto& [lot, m] : g_lotMasks) {
            m.dirty = true;
            m.shadeKey = 0;
            m.queuedKey = 0;
            m.shadeAt = 0;
        }
        if (!shadeOn) {
            g_shadeQueue.clear();
        }
    }
    if (g_enabled.load(std::memory_order_relaxed)) ShadeTick();
    if (g_lotDrawSeen.size() > 1024) std::erase_if(g_lotDrawSeen, [](const auto& item) { return g_lotDrawTick - item.second > 10000; });
    if (g_censusPending && g_censusFrames.load() > 0 && --g_censusFrames == 0) {
        WriteCensus();
        g_censusPending = false;
    }
    if (g_lightingBloomPending && g_lightingBloomFrames.load() > 0 && --g_lightingBloomFrames == 0) {
        WriteLightingBloomCensus();
        g_lightingBloomPending = false;
    }
    if (g_exteriorPending && g_exteriorFrames.load() > 0 && --g_exteriorFrames == 0) {
        WriteExteriorCapture();
        g_exteriorPending = false;
    }
    // Lot rectangles for the soft lot edges: every 20 frames, or 5 frames after a lot pass found none (a lot that
    // streamed in) so a new lot gets its feather within a few frames.
    if (g_enabled.load(std::memory_order_relaxed)) {
        ++g_lotRectFrame;
        if (g_lotRectFrame >= 20 || (g_lotRectMiss && g_lotRectFrame >= 5)) {
            g_lotRectFrame = 0;
            g_lotRectMiss = false;
            RefreshLotRects();
        }
    }
    // a lamp edited: about every other frame; (14/10, drag solves) while a lamp is dragged 4 times a second (each read re-lights
    // every rig, window and fence lamp list), and the read after the last step still comes (the request stays until served)
    // (14/10, Classic: relight only after release) while dragged the list is still read at that pace, for the drag's own
    // steps (a type-11 light registered again), but the per-pixel lamps keep their list until the release (below)
    const bool dragHeld = DragLite::ClassicHolding();
    const bool editReady = g_lampEditRefresh && g_lotDrawTick - g_lampReadTick >= ((TesterToggles::dragSlowRefresh.load(std::memory_order_relaxed) || dragHeld) && DragLite::Dragging() ? 250u : 33u);
    // the switch the per-pixel lamps waited for is shown: their new list now (the rooms' maps were written this frame too)
    if (g_lampsHeldForSwitch && !AtriumHold::SwitchHolding() && !dragHeld) {
        g_lampsHeldForSwitch = false;
        g_lampRefreshNow = true;
    }
    if (++g_lampFrame < 20 && !g_lampRefreshNow && !editReady) return;
    g_lampFrame = 0;
    g_lampRefreshNow = false;
    g_lampEditRefresh = false;
    g_lampReadTick = g_lotDrawTick;
    FrameProfiler::ModTimeScope timed(FrameProfiler::ModTime::LampRefresh); // development build: "Lamp refresh (mod)"
    // As before 2026-09-29: with roofs / water / per-pixel object lamps on, the lit lamp list is rebuilt from a successful
    // enumeration, and the lot lamps are tracked even when the enumeration failed (over what it left in g_enumLights);
    // with those off, a failed enumeration skips the tracking.
    const bool wantLamps = g_roofFix.load() || g_waterFix.load() || g_objPixelLamps.load();
    const bool enumerated = EnumerateLights();
    if (!wantLamps && !enumerated) return;
    // a lamp switch shown all at once (AtriumHold): the per-pixel lamps (roofs, water, outdoor objects, trees) keep their
    // list until the switch is shown; the lamp changes are still tracked (the ground's relight starts from them)
    const bool held = AtriumHold::SwitchHolding() || dragHeld; // (a classic drag: until the release)
    if (held && wantLamps && enumerated) g_lampsHeldForSwitch = true;
    ReadEnumeratedLamps(wantLamps && enumerated && !held);
    if (wantLamps && enumerated) ReadFoliageLamps(!held); // (the trees never wait on a hold)
    TrackLotLampEdits();
}

int LotLampEdits() { return g_lotLampEdits.load(std::memory_order_relaxed); }
int LotLampUserEdits() { return g_lotLampUserEdits.load(std::memory_order_relaxed); }
int LampSwitches() { return g_lampSwitches.load(std::memory_order_relaxed); }

std::string LotLampStatus() {
    return std::format("changes counted: {} (user-driven: {}) | ignored (streaming, still loading, bulk): {} | not counted: outside the bake {}, below the threshold {}, "
                       "animated {} ({} lamps) | lots tracked: {} | kept in the bake after a Detailed View demotion: {} | last: {}",
                       g_lotChangesCounted, g_lotLampUserEdits.load(), g_lotChangesIgnored, g_lampChangesOutside, g_lampChangesNoise, g_lampChangesAnimated,
                       g_lampsAnimated, g_lotSeen.size(), g_lodHeldCount.load(std::memory_order_relaxed), g_lastLotChange);
}

const BakeSnapshot& CurrentBakeLamps() { return g_bakeSnap; }
int LotsNear(float x0, float z0, float x1, float z1, uint64_t* out, int max) {
    const float cx = 0.5f * (x0 + x1), cz = 0.5f * (z0 + z1);
    std::vector<std::pair<float, uint64_t>> hits;
    for (const LotRect& r : g_lotRects) {
        float bx0, bz0, bx1, bz1;
        LotBox(r, bx0, bz0, bx1, bz1);
        if (bx0 > x1 || bx1 < x0 || bz0 > z1 || bz1 < z0) continue;
        const float dx = std::clamp(cx, bx0, bx1) - cx, dz = std::clamp(cz, bz0, bz1) - cz;
        hits.emplace_back(dx * dx + dz * dz, static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo);
    }
    std::sort(hits.begin(), hits.end());
    int n = 0;
    for (const auto& [d, lot] : hits)
        if (n < max) out[n++] = lot;
    return n;
}
bool LotWorldBox(uint64_t lot, float box[4]) {
    for (const LotRect& r : g_lotRects)
        if ((static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo) == lot) {
            LotBox(r, box[0], box[1], box[2], box[3]);
            return true;
        }
    return false;
}
uint64_t LotAt(float x, float z) {
    const LotRect* r = FindLotAt(x, z);
    return r ? static_cast<uint64_t>(r->lotHi) << 32 | r->lotLo : 0;
}
std::string ShadeProbeText(const float pos[3]) {
    // (developer capture) every lot whose shade grid holds the lamp at pos: is it tested, in the total only or absent, the shade
    // a CPU build of the lot's inputs now gives around it, and the walls and crowns that cut its light to those points
    std::string out = "walls' shade on the ground around the target (a CPU build of each lot's inputs now; 255 = no shade):\n";
    const bool soft = TesterToggles::groundSoftEdges.load(std::memory_order_relaxed);
    for (const LotRect& r : g_lotRects) {
        const uint64_t lot = static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo;
        const auto mi = g_lotMasks.find(lot);
        if (mi == g_lotMasks.end() || mi->second.w <= 0) continue;
        std::vector<GroundShadow::Lamp> others;
        size_t live = 0;
        const std::vector<GroundShadow::Lamp> lamps = ShadeLamps(r, &others, &live, g_gpuMode);
        int ox, oz;
        GroundShadow::Grid g = ShadeGrid(r, mi->second.w, mi->second.h, lamps, ox, oz);
        g.soft = soft;
        float fi, fj;
        if (!GroundShadow::WorldTexel(g, pos[0], pos[2], fi, fj) || fi < 0 || fj < 0 || fi >= g.w || fj >= g.h) continue;
        const auto isTarget = [&](const GroundShadow::Lamp& L) { return ApexMath::Fabs(L.x - pos[0]) < 0.3f && ApexMath::Fabs(L.z - pos[2]) < 0.3f; };
        int tested = -1, other = -1;
        for (size_t i = 0; i < lamps.size(); i++)
            if (isTarget(lamps[i])) tested = static_cast<int>(i);
        for (size_t i = 0; i < others.size(); i++)
            if (isTarget(others[i])) other = static_cast<int>(i);
        float x0, z0, x1, z1;
        ShadeBox(r, lamps, x0, z0, x1, z1);
        std::vector<GroundShadow::Wall> walls;
        std::vector<WallOpenings::Patch> patches;
        std::vector<Canopy::Ellipsoid> crowns;
        if (!lamps.empty()) ShadeWalls(x0, z0, x1, z1, walls, patches);
        if (!lamps.empty() && DevSwitches::CanopyGroundShadow()) CrownsIn(x0, z0, x1, z1, crowns);
        out += std::format("  lot {:016X} ({:.0f} x {:.0f} m, grid {} x {}): the target {} | {} tested lamps, {} in the total, {} walls, {} crowns{}\n", lot, r.w, r.d, g.w, g.h,
                           tested >= 0 ? std::format("tested (#{}, head y {:.2f}, k {:.2f})", tested, lamps[tested].y, lamps[tested].k)
                                       : other >= 0 ? std::string("in the total only") : std::string("ABSENT from its lists"),
                           lamps.size(), others.size(), walls.size(), crowns.size(), g_gpuMode ? " (GPU mode)" : "");
        { // the crowns over the lamp's ground within 4 m, and how many of them stand within 1 m of another (the same plant noted twice?)
            int n = 0, twins = 0;
            std::string list;
            for (size_t a = 0; a < crowns.size(); a++) {
                const Canopy::Ellipsoid& e = crowns[a];
                if (std::hypot(e.cx - pos[0], e.cz - pos[2]) > 4.0f + e.rx) continue;
                n++;
                for (size_t b = 0; b < crowns.size(); b++)
                    if (b != a && std::hypot(crowns[b].cx - e.cx, crowns[b].cz - e.cz) < 1.0f && ApexMath::Fabs(crowns[b].cy - e.cy) < 1.0f) {
                        twins++;
                        break;
                    }
                if (n <= 24) list += std::format(" ({:.2f} {:.2f} {:.2f} r {:.2f}/{:.2f})", e.cx, e.cy, e.cz, e.rx, e.ry);
            }
            out += std::format("    crowns within 4 m: {} ({} with another within 1 m){}\n", n, twins, list);
        }
        if (walls.empty() && crowns.empty()) continue;
        GroundShadow::ShadeJob job;
        job.Init(g, lamps, walls, patches, crowns, others);
        job.Step([] { return true; });
        const std::vector<uint8_t>& res = job.Result();
        const std::vector<float>& den = job.StampWeight();
        std::vector<GroundShadow::Wall> marked = walls;
        if (soft) GroundShadow::MarkFreeEnds(marked);
        for (const float d : {1.0f, 2.5f})
            for (int a = 0; a < 8; a++) {
                const float ang = a * 0.7853982f, px = pos[0] + d * std::cos(ang), pz = pos[2] + d * std::sin(ang);
                float pi, pj;
                if (!GroundShadow::WorldTexel(g, px, pz, pi, pj)) continue;
                const int ii = static_cast<int>(pi), jj = static_cast<int>(pj);
                if (ii < 0 || jj < 0 || ii >= g.w || jj >= g.h) continue;
                const size_t at = static_cast<size_t>(jj) * g.w + ii;
                std::string cuts;
                if (tested >= 0) {
                    const GroundShadow::Lamp& L = lamps[tested];
                    for (size_t k = 0; k < marked.size(); k++) {
                        const float p = GroundShadow::Pass(L, px, g.ty, pz, marked[k], patches.data(), soft);
                        if (p < 0.99f)
                            cuts += std::format(" wall ({:.2f} {:.2f})-({:.2f} {:.2f}) y {:.2f}..{:.2f} lets {:.2f};", marked[k].x0, marked[k].z0, marked[k].x1, marked[k].z1,
                                                marked[k].y0, marked[k].y1, p);
                    }
                    for (const Canopy::Ellipsoid& e : crowns) {
                        float b0, b1, b2, b3;
                        if (!Canopy::ShadowBox(e, L.x, L.y, L.z, g.ty, 1e6f, b0, b1, b2, b3)) continue; // (as the build: none past it, none holding the head)
                        const float t = Canopy::Transmission(e, L.x, L.y, L.z, px, g.ty, pz);
                        if (t < 0.99f) cuts += std::format(" crown at ({:.2f} {:.2f} {:.2f}) radii ({:.2f} {:.2f}) lets {:.2f};", e.cx, e.cy, e.cz, e.rx, e.ry, t);
                    }
                }
                out += std::format("    {:.1f} m at {:3d} deg ({:.2f} {:.2f}): shade {:3d}, lamps' weight there {:.3f}{}\n", d, a * 45, px, pz, res[at], den[at],
                                   cuts.empty() ? std::string() : " | the target's light cut by:" + cuts);
            }
    }
    return out;
}
std::string GainText() {
    return std::format("night {:.2f}; ground {:.3f} (terrain c3.x / lot pass), roads {:.3f}, lot map {:.3f} (lot pass c31.x), floors {:.3f}, roads by day curve {:.3f}",
                       g_night.load(), GroundGain(), RoadGain(), LotMapGain(), FloorDayGain(), RoadDayGain());
}

bool LotGroundY(uint64_t lot, float& y) {
    auto find = [&]() {
        for (const LotRect& r : g_lotRects)
            if ((static_cast<uint64_t>(r.lotHi) << 32 | r.lotLo) == lot) {
                y = r.base;
                return true;
            }
        return false;
    };
    if (!lot || find()) return lot != 0;
    if (const auto it = g_lotBase.find(lot); it != g_lotBase.end()) { // it left the light tree (g_lotBase)
        y = it->second;
        return true;
    }
    // a lot the table does not hold yet (it streamed in since the last refresh): read the lots again, once a frame
    static DWORD missTick = ~0u;
    if (missTick == g_lotDrawTick.load()) return false;
    missTick = g_lotDrawTick;
    RefreshLotRects();
    return find();
}
int LampEnumerations() { return g_lampEnumerations; }
const std::vector<uint64_t>& LastUserChangeLots() { return g_lastUserLots; }
void RequestLampRefresh() { g_lampRefreshNow = true; }
void RequestLampEditRefresh() { g_lampEditRefresh = true; }

std::vector<uint64_t> TakeLotArrivals() {
    std::vector<uint64_t> out(g_lotArrivals.begin(), g_lotArrivals.end());
    g_lotArrivals.clear();
    std::sort(out.begin(), out.end());
    return out;
}
bool LotVisible(uint64_t lot) { return VisibleLot(lot); }

bool LodHeld(uintptr_t light, uint64_t lot, int type) {
    if (g_lodHeldCount.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard<std::mutex> lk(g_lodHeldMx);
    const auto it = g_lodHeld.find(light);
    return it != g_lodHeld.end() && it->second.lot == lot && it->second.type == type;
}

void KeepDemotedLamps(bool on) {
    if (g_lodHoldOn == on) return;
    g_lodHoldOn = on;
    if (on) return;
    // the bake leaves them out from now (the daylight rebuild may start this frame); the next read counts them switched off
    for (auto& [L, s] : g_lotLampSig) s.held = false;
    {
        std::lock_guard<std::mutex> lk(g_lodHeldMx);
        g_lodHeld.clear();
        g_lodHeldCount.store(0, std::memory_order_release);
    }
    g_lampRefreshNow = true;
}

bool EnumerateAllLights(std::vector<uintptr_t>& out) {
    if (!EnumerateLights()) return false;
    out = g_enumLights;
    return true;
}

// Lamps of `lot` in a snapshot sorted by lot: [first, last)
static std::pair<std::vector<BakeLamp>::const_iterator, std::vector<BakeLamp>::const_iterator> LotLamps(const BakeSnapshot& s, uint64_t lot) {
    const auto first = std::lower_bound(s.lamps.begin(), s.lamps.end(), lot, [](const BakeLamp& b, uint64_t v) { return b.lot < v; });
    const auto last = std::upper_bound(first, s.lamps.end(), lot, [](uint64_t v, const BakeLamp& b) { return v < b.lot; });
    return {first, last};
}

bool BakeTakes(const BakeLamp& b, bool plainLamps) { return b.baked && (plainLamps || !IsPlainType(b.type)); }

BakeDiff DiffBake(const BakeSnapshot& baked, const BakeSnapshot& now, bool plainLamps, const std::vector<uint64_t>& priorityLots) {
    BakeDiff d;
    auto inBake = [plainLamps](const BakeLamp& b) { return BakeTakes(b, plainLamps); };
    // one listed change: old = the lamp as baked (a, if it was in the bake), new = as it is now (b, if it is in the bake)
    auto note = [&d](const BakeLamp* a, const BakeLamp* b, bool user) {
        BakeChange c;
        const BakeLamp& at = b ? *b : *a;
        c.lot = at.lot;
        c.type = at.type;
        c.id = at.id;
        std::memcpy(c.pos, at.pos, sizeof c.pos);
        c.user = user;
        if (a) {
            c.hasOld = true;
            std::memcpy(c.oldRect, a->rect, sizeof c.oldRect);
        }
        if (b) {
            c.hasNew = true;
            std::memcpy(c.newRect, b->rect, sizeof c.newRect);
        }
        d.changes.push_back(c);
    };
    for (uint64_t lot : now.settledLots) {
        // a lot that streamed in after that bake was never in it: the game does not rebuild for streaming, nor does Apex
        if (!std::binary_search(baked.lots.begin(), baked.lots.end(), lot)) continue;
        const auto [a0, a1] = LotLamps(baked, lot);
        const auto [b0, b1] = LotLamps(now, lot);
        const int before = d.added + d.removed + d.switchedOn + d.switchedOff + d.light;
        std::vector<char> used(static_cast<size_t>(b1 - b0), 0);
        for (auto a = a0; a != a1; ++a) {
            // the same lamp: same type, within 5 cm (matched by place, not by pointer: a lot that streamed out and back in
            // has new light objects for the same lamps)
            auto m = b1;
            for (auto b = b0; b != b1; ++b)
                if (!used[static_cast<size_t>(b - b0)] && b->type == a->type && !MovedApart(a->pos, b->pos)) {
                    m = b;
                    break;
                }
            if (m == b1) {
                if (inBake(*a)) { // removed, or moved away
                    d.removed++;
                    note(&*a, nullptr, true);
                }
                continue;
            }
            used[static_cast<size_t>(m - b0)] = 1;
            const bool ia = inBake(*a), ib = inBake(*m);
            if (ia != ib) {
                if (m->animated) d.animated++;
                else {
                    (ib ? d.switchedOn : d.switchedOff)++;
                    note(ia ? &*a : nullptr, ib ? &*m : nullptr, false);
                }
            } else if (ia && (std::find(priorityLots.begin(), priorityLots.end(), lot) != priorityLots.end()
                                ? LightChanged(a->light, m->light) : LightDiffers(a->light, m->light))) {
                if (m->animated) d.animated++;
                else {
                    d.light++;
                    note(&*a, &*m, false);
                }
            }
        }
        for (auto b = b0; b != b1; ++b)
            if (!used[static_cast<size_t>(b - b0)] && inBake(*b)) { // placed, or moved here
                d.added++;
                note(nullptr, &*b, true);
            }
        if (d.added + d.removed + d.switchedOn + d.switchedOff + d.light != before) d.lots++;
    }
    return d;
}

std::vector<uint64_t> BakeDiff::Lots() const {
    std::vector<uint64_t> lots;
    for (const BakeChange& c : changes) lots.push_back(c.lot);
    std::sort(lots.begin(), lots.end());
    lots.erase(std::unique(lots.begin(), lots.end()), lots.end());
    return lots;
}

int AdoptNewLots(BakeSnapshot& baked, const BakeSnapshot& now, const std::vector<uint64_t>& editedLots) {
    std::vector<uint64_t> add;
    // Keep the first observed lamp state before an early user switch can be lost to
    // the 10 s streaming settle delay. This does not request any streaming rebuild.
    for (uint64_t lot : now.lots)
        if (!std::binary_search(baked.lots.begin(), baked.lots.end(), lot)
            && std::find(editedLots.begin(), editedLots.end(), lot) == editedLots.end()) add.push_back(lot);
    if (add.empty()) return 0;
    for (uint64_t lot : add) {
        const auto [first, last] = LotLamps(now, lot);
        baked.lamps.insert(baked.lamps.end(), first, last);
        baked.lots.insert(std::upper_bound(baked.lots.begin(), baked.lots.end(), lot), lot);
    }
    std::stable_sort(baked.lamps.begin(), baked.lamps.end(), [](const BakeLamp& a, const BakeLamp& b) { return a.lot < b.lot; });
    return static_cast<int>(add.size());
}

std::vector<BakeLamp> LampsOfLots(const BakeSnapshot& s, const std::vector<uint64_t>& lots) {
    std::vector<BakeLamp> out;
    for (uint64_t lot : lots) {
        const auto [first, last] = LotLamps(s, lot);
        out.insert(out.end(), first, last);
    }
    return out; // lots ascending, each lot's lamps in snapshot order: sorted by lot
}

void CoverLots(BakeSnapshot& baked, const std::vector<BakeChange>& changes, const std::vector<BakeLamp>& lamps) {
    if (changes.empty()) return;
    // only the changed lamps: the others keep their baked state, so small changes that were not relit still add up
    std::vector<BakeLamp> merged = baked.lamps;
    std::vector<char> taken(lamps.size(), 0);
    for (const BakeChange& c : changes) {
        const bool addition = c.user && !c.hasOld, removal = c.user && !c.hasNew;
        if (!addition) { // the lamp as baked (a removal, a switch or a relight)
            const auto it = std::find_if(merged.begin(), merged.end(), [&c](const BakeLamp& b) { return b.lot == c.lot && b.type == c.type && !MovedApart(b.pos, c.pos); });
            if (it != merged.end()) merged.erase(it);
        }
        if (!removal) // the lamp as it was when the relight was decided
            for (size_t i = 0; i < lamps.size(); i++)
                if (!taken[i] && lamps[i].lot == c.lot && lamps[i].type == c.type && !MovedApart(lamps[i].pos, c.pos)) {
                    taken[i] = 1;
                    merged.push_back(lamps[i]);
                    break;
                }
    }
    std::stable_sort(merged.begin(), merged.end(), [](const BakeLamp& a, const BakeLamp& b) { return a.lot < b.lot; });
    baked.lamps.swap(merged);
}

std::string BakeDiff::Text() const {
    if (!Any()) return animated ? std::format("no change (animated lamps ignored: {})", animated) : std::string("no change");
    std::string t = std::format("{} lots: {} added, {} removed, {} switched on, {} switched off, {} relit", lots, added, removed, switchedOn, switchedOff, light);
    if (animated) t += std::format(" (animated lamps ignored: {})", animated);
    return t;
}

std::string RoofStatus() {
    std::string s = std::format("roofs: {} | lamps on: {} | draws fixed: {} | with snow: {}", g_roofFix.load() ? (g_roofPs ? "fixed" : "waiting") : "off",
                                g_lampCount, g_roofDrawn.load(), g_roofSnowDrawn.load());
    if (!kPublicBuild)
        s += std::format(" | lamp choice memo: {} reused, {} computed | object lamp picks: {} reused, {} computed | fence lamp picks: {} reused, {} computed{}", g_lampMemoHits,
                         g_lampMemoMisses, g_pickMemoHits, g_pickMemoMisses, g_fencePickHits, g_fencePickMisses, g_fencePickOff ? " (off: a kept pick differed)" : "");
    return s;
}

std::string Status() {
    std::string s = std::format("{} | terrain chunks seen: {} | lot light fixed: {} draws (snow: {}, roads: {}, floors: {}, outdoor floors (summer): {}, snow on floors: {}, fences/stairs: {}, snow on objects: {}, snow with relief: {}, outdoor objects: {}) | without terrain texture: {}", g_status,
        g_chunks.size(), g_lotDrawn.load(), g_snowDrawn.load(), g_roadDrawn.load(), g_floorDrawn.load(), g_floorAtlasDrawn.load(), g_snowFloorDrawn.load(), g_fenceDrawn.load(), g_snowCoverDrawn.load(), g_snowReliefDrawn.load(), g_objLampDrawn.load(), g_lotMissing.load());
    s += std::format(" | buildings block light: objects and windows {} lamps left out, {} dimmed at a slab's edge; fences {} left out, {} dimmed; "
                     "ground light faded above the lamp heads: {} draws",
                     g_objLampsLeftOut, g_objLampsDimmed, g_fenceLampsLeftOut, g_fenceLampsDimmed, g_objGroundGated);
    s += std::format(" | lamps by the outdoor walls' law (realistic reach): objects {}, fences {}, windows {} draws; first law kept (no room in the shader) {}",
                     g_reachObjDraws, g_reachFenceDraws, g_reachWindowDraws, g_reachLawRefused);
    s += std::format(" | ground lamp shade on floors: {} draws with their lot, {} without it (as before); on fences/stairs: {} draws with their lot, {} without it",
                     g_floorShadeLot.load(), g_floorShadeNoLot.load(), g_fenceShadeLot.load(), g_fenceShadeNoLot.load());
    s += std::format(" | daytime curve: outdoor lamps x {:.3f} now; object draws with the game's rig scaled {}",
                     TerrainLightingPolicy::LampDay(g_night.load(std::memory_order_relaxed)), g_objRigDayScaled);
    if (!kPublicBuild) s += std::format(" | leftover textures skipped when looking for chunk light maps: {}", g_chunkStraySkipped.load());
    return s;
}

std::string DescribeDraw() {
    // (outdoor lamps a room-mode rig took through its room's openings, ObjectLightBridge)
    const std::string openings = ObjectLightBridge::RigOpeningNote(RigTracker::CurrentRig());
    if (g_inOwnCall) return (g_objDrawInfo.empty() ? std::string("mod draw (another fix)") : g_objDrawInfo) + openings;
    // without the hooks the remembered shaders are stale (possibly released)
    if (!g_hooksRegistered || g_hookFailed || g_stateUnknown) return "Night Lighting has no active hooks";
    static const char* kVs[] = {"other", "roof", "lake", "snowy lot", "road", "floor", "foliage", "fence/stairs (instanced)", "snow on object", "snow with relief",
                                "object with rig", "snowy floor"};
    const auto itv = g_vsInfo.find(g_curVs);
    const int vc = itv == g_vsInfo.end() ? -1 : itv->second.cls;
    const PsClass pc = Classify(g_curPs);
    const int rig = RigTracker::CurrentMode();
    std::string s = std::format("game (the mod did not replace this draw) | VS {} | PS {} | rig mode {}", vc < 0 || static_cast<size_t>(vc) >= std::size(kVs) ? "not classified" : kVs[vc], PsClassName(pc),
                                rig);
    if (!g_terrainWhy.empty()) s += " | world terrain not taken: " + g_terrainWhy;
    if (vc == 10) {
        const FoliageVs& o = itv->second.patched;
        s += std::format(" | object: world c{}, vertex lights c{}", o.worldK, o.vertexLight);
        const auto it = g_objLampPs.find(g_curPs);
        s += it == g_objLampPs.end() ? " | PS not tested yet" : it->second.ps ? " | PS accepted" : " | PS REFUSED (outside the pattern)";
        if (!g_objPixel.load(std::memory_order_relaxed)) s += " | object option off";
        if (rig != 1 && rig != 2) s += " | indoor rig (the game uses the lot light map; the mod leaves it)";
        float c[4];
        if (!LightmapSmooth::Atlas(c, false)) s += " | no ground light atlas";
    }
    return s + openings;
}

void FurnitureTraceReset() { g_traceLast.clear(); }
uint64_t FurnitureTraceRelease() {
    const uint64_t bytes = ApexMemory::Est::Hash(g_traceLast, [](const auto& kv) { return ApexMemory::Est::Vec(kv.second.states); });
    std::unordered_map<uint64_t, TraceSeen>().swap(g_traceLast);
    return bytes;
}

// Development build (F6 recorder): room-mode furniture draws since the last call (the render thread)
std::string FurnitureDiag() {
    static long last[8] = {};
    const long now[8] = {g_fdMode0.load(), g_fdInactive.load(), g_fdNoChain.load(), g_nightFurniture.load(), static_cast<long>(g_indoorDrawn.load()),
                         g_fdUnlitSlots.load(), g_fdLampSlots.load(), g_rigHeldDraws.load()};
    long d[8];
    for (int k = 0; k < 8; k++) {
        d[k] = now[k] - last[k];
        last[k] = now[k];
    }
    return std::format("room-mode draws {} (Rooms at Night not acting {}, no rig chain {}, turned {}; Apex indoor-object shader {}; held for a lamp switch {}) | "
                       "rig slots turned {}, lamps kept {} | acting {}, brightness x{:.3f}, blue kept {:.3f}", d[0], d[1], d[2], d[3], d[4], d[7], d[5], d[6],
                       UnlitRooms::FurnitureActive() ? "yes" : "no", UnlitRooms::FurnitureAmbient(), UnlitRooms::FurnitureTint());
}

std::string ObjectStatus() {
    return std::format("moon shadow on objects: {} | draws fixed: {} | cinema day bloom suppressed: {} (centre panel: {}) | foliage (wrap light): {} (by the daytime curve: {}, Lambert on reach-law rigs: {}) | winter foliage without shadow: {} | foliage moon shadow on the moon only: {} | Rooms at Night on furniture: {} draws ({} with the blue tint in the game's shader)",
                       g_objectFix.load() ? (g_objectPs || g_objectSplitPs ? "fixed" : "waiting") : "off", g_objectDrawn.load(), g_cinemaDayBloomSuppressed.load(),
                       g_cinemaPanelDayBloomSuppressed.load(), g_foliageDrawn.load(), g_foliageDayScaled.load(), g_foliageReachLaw.load(), g_leafDrawn.load(), g_leafSplitDrawn.load(), g_nightFurniture.load(), g_nightFurnitureTinted.load());
}

void Shutdown(bool keepChunkMaps) {
    SetCounterGain(0.0f);
    MeshOcclusion::Reset();
    g_solidGroups.clear();g_solidGeometry.clear();g_solidAttempts.clear();g_solidBusy.clear();g_solidPs.clear();g_solidTriangles=0;g_solidDirty=0;g_solidNotes=0;g_solidNextScan=0;g_solidScanning=false;
    g_keepChunks = keepChunkMaps;
    g_objectFix = false;
    g_wallGain = 1.0f;
    g_wallEnabled = false;
    g_roofFix = false;
    g_waterFix = false;
    g_objPixel = false;
    g_fenceFix = false;
    SetEnabled(false); // nothing left on: UpdateHooks unregisters the D3D hooks before the shaders are released
    if (g_replacementPs) {
        g_replacementPs->Release();
        g_replacementPs = nullptr;
    }
    g_shadeWorker.Stop();
    ReleaseLotMasks();
    g_gpuEng.reset(); // (GPU: its shaders and targets; made again at the next first reader)
    g_gpuState = 0, g_gpuMode = false;
    g_fenceGroups.clear();
    g_fenceBirths.clear();
    g_fenceCuts.clear();
    g_fenceOpen.clear();
    g_gates.clear();
    g_fenceBusy.clear();
    g_fencePlaceKey.clear();
    g_fencePlaceBusy.clear();
    g_fenceGen++;
    g_meshBoxes.clear();
    g_fenceWalls = 0;
    if (g_snowPs) {
        g_snowPs->Release();
        g_snowPs = nullptr;
    }
    g_snowTried = false;
    if (g_snowCutPs) {
        g_snowCutPs->Release();
        g_snowCutPs = nullptr;
    }
    g_snowCutTried = false;
    if (g_meltPs) {
        g_meltPs->Release();
        g_meltPs = nullptr;
    }
    g_meltTried = false;
    g_patchedGen++; // (PatchedFor's front answers and RoomMapConsts' last shader)
    for (auto* cache : {&g_terrainAlphaPs, &g_wallScalePs, &g_terrainDayPs, &g_terrainShadePs, &g_terrainDayShadePs, &g_roadShadePs, &g_roadPs, &g_floorPs, &g_snowFloorPs, &g_snowFloorPs0, &g_leafPs, &g_leafSplitPs, &g_fencePs, &g_snowCoverPs, &g_snowReliefPs, &g_objLampPs, &g_basisSmoothPs, &g_roomMapSmoothPs, &g_basisRoomPs, &g_basisSmoothWallPs, &g_basisRoomWallPs, &g_basisSmoothFillPs, &g_cubeTintPs, &g_roomMapSmoothArchPs, &g_basisRoomArchPs, &g_basisRoomWallArchPs, &g_windowPs,
                        &g_objLampPsReach, &g_fencePsReach, &g_fenceCapPs[0], &g_fenceCapPs[1], &g_windowPsReach, &g_windowWallPs, &g_windowWallPsReach, &g_roomMapWallPs}) {
        for (auto& [k, p] : *cache)
            if (p.ps) p.ps->Release();
        cache->clear();
    }
    for (auto& [s, cache] : g_indoorPs)
        for (auto& [k, p] : cache)
            if (p.ps) p.ps->Release();
    g_indoorPs.clear();
    for (auto& [s, cache] : g_furnitureFloorPs)
        for (auto& [k, p] : cache)
            if (p.ps) p.ps->Release();
    g_furnitureFloorPs.clear();
    ReleaseWallMasks(); // (development builds, basis_wall_filter)
    g_wallMaskDev = nullptr;
    for (auto& [k, info] : g_vsInfo) { // patched copies: foliage / objects, and the outdoor floors of summer
        if (info.patched.vs) info.patched.vs->Release();
        if (info.floor.vs) info.floor.vs->Release();
        if (info.terrainUvVs) info.terrainUvVs->Release();
    }
    g_curVsInfo = nullptr;
    g_vsInfo.clear();
    g_vsInfoGen++; // (ClassifyVs's front cache)
    // tree shadow copies: keyed by foliage copies released just above, so a later copy at a freed address must not match
    for (auto& [k, copy] : g_treeShadowVs)
        if (copy) copy->Release();
    g_treeShadowVs.clear();
    for (auto& cache : g_treeShadowPs) {
        for (auto& [k, e] : cache)
            if (e.ps) e.ps->Release();
        cache.clear();
    }
    g_vsShadowRegs.clear();
    if (g_roofSnowPs) {
        g_roofSnowPs->Release();
        g_roofSnowPs = nullptr;
    }
    g_roofSnowTried = false;
    if (g_objectPs) {
        g_objectPs->Release();
        g_objectPs = nullptr;
    }
    g_objectCompileTried = false;
    if (g_objectSplitPs) {
        g_objectSplitPs->Release();
        g_objectSplitPs = nullptr;
    }
    g_objectSplitTried = false;
    g_objectFix = false;
    if (g_roofPs) {
        g_roofPs->Release();
        g_roofPs = nullptr;
    }
    if (g_waterPs) {
        g_waterPs->Release();
        g_waterPs = nullptr;
    }
    g_waterCompileTried = false;
    if (g_waterSeaPs) {
        g_waterSeaPs->Release();
        g_waterSeaPs = nullptr;
    }
    g_waterSeaCompileTried = false;
    if (g_waterWeatherPs) {
        g_waterWeatherPs->Release();
        g_waterWeatherPs = nullptr;
    }
    g_waterWeatherCompileTried = false;
    g_waterFix = false;
    g_roofCompileTried = false;
    g_roofFix = false;
    g_compileTried = false;
    if (g_replacementWetPs) {
        g_replacementWetPs->Release();
        g_replacementWetPs = nullptr;
    }
    g_wetCompileTried = false;
    g_wetLotPs.clear();
    if (g_replacementTermPs) {
        g_replacementTermPs->Release();
        g_replacementTermPs = nullptr;
    }
    g_termCompileTried = false;
    g_termLotPs.clear();
    g_classCache.clear();
    g_psFacts.clear();
    g_psFactsFront.Clear();
    g_curFacts = nullptr;
    g_curFactsKnown = false;
    g_cinemaMarqueeDayPs.clear();
    g_cinemaMarqueePanelDayPs.clear();
    g_basisPs.clear();
    g_roomMapPs.clear();
    g_roomUvVs.clear();
    g_capsDev = nullptr;
    g_rigLookup.Clear();
    g_rigPsInfo.clear(); // shader addresses are reused after a restart of the feature (review M3)
    g_curPsBasis = false;
    g_curPsRoomMap = false;
    RoomMapPadding::Clear();
    g_worldSamplers.clear();
    g_worldMapSampler.clear();
    g_terrainLampConst.clear();
    for (auto*& m : g_magenta)
        if (m) {
            m->Release();
            m = nullptr;
        }
    g_magentaTried = false;
    for (auto& pair : g_classPs)
        for (auto*& ps : pair)
            if (ps) {
                ps->Release();
                ps = nullptr;
            }
    if (g_whiteTex) {
        g_whiteTex->Release();
        g_whiteTex = nullptr;
    }
    g_frameView = LotLightBridge::FrameView::None;
    g_psIs3.clear();
    g_census.clear();
    g_falseColor = false;
    for (auto& [tc, cache] : g_floorAtlasPs)
        for (auto& [k, p] : cache)
            if (p.ps) p.ps->Release();
    g_floorAtlasPs.clear();
    for (auto& [key, cache] : g_floorShadePs)
        for (auto& [k, p] : cache)
            if (p.ps) p.ps->Release();
    g_floorShadePs.clear();
    g_wallConst.clear();
    for (IUnknown* p : g_pinned) p->Release();
    g_pinned.clear();
    TrackPs(nullptr, true); // g_curPs = null, class Other
    TrackVs(nullptr, true); // g_curVs = null, no class
    g_stateUnknown = true;
    g_keepChunks = false;
}

} // namespace LotLightBridge

// ---- Development builds (memory_owners): this file's containers by owner (apex_memory.h), measured on the render thread
// (OnPresent) that owns them, at most every 10 s and after an F8. Only sizes and capacities are read. The Direct3D textures
// and shader copies themselves are counted where they are created (D3D9Hooks); here the CPU side. ----
namespace {
using namespace ApexMemory::Est;
void MeasureMemoryImpl() {
    using ApexMemory::Register;
    using ApexMemory::Set;
    constexpr const char* G = "LotLightBridge";
    static auto* sPatched = Register(G, "patched shader copies (records by game shader)");
    static auto* sShaderFacts = Register(G, "shader facts (pixel and vertex shader classes)");
    static auto* sLotMasks = Register(G, "g_lotMasks: lot room masks and lamp shades");
    static auto* sChunkShade = Register(G, "chunk shades (results waiting, queue)");
    static auto* sSolid = Register(G, "solid mesh groups (instanced triangles)");
    static auto* sFence = Register(G, "fence groups, walls and cells; mesh boxes");
    static auto* sFoliage = Register(G, "foliage meshes, instances and crowns");
    static auto* sWallMask = Register(G, "wall-mask textures (records)");
    static auto* sOther = Register(G, "lamps, lots, chunks and developer notes");
    uint64_t patched = 0;
    size_t patchedItems = 0;
    const auto ps = [&](const std::unordered_map<IDirect3DPixelShader9*, PatchedPs>& m) { patched += Hash(m), patchedItems += m.size(); };
    for (const auto* m : {&g_roadPs, &g_floorPs, &g_snowFloorPs, &g_snowFloorPs0, &g_leafPs, &g_leafSplitPs, &g_fencePs, &g_snowCoverPs, &g_snowReliefPs, &g_objLampPs, &g_terrainAlphaPs, &g_wallScalePs,
                          &g_terrainDayPs, &g_terrainShadePs, &g_terrainDayShadePs, &g_roadShadePs, &g_objLampPsReach, &g_fencePsReach, &g_fenceCapPs[0], &g_fenceCapPs[1], &g_windowPs, &g_windowPsReach,
                          &g_basisSmoothPs, &g_roomMapSmoothPs, &g_basisRoomPs, &g_basisSmoothWallPs, &g_basisRoomWallPs, &g_basisSmoothFillPs, &g_cubeTintPs, &g_roomMapSmoothArchPs, &g_basisRoomArchPs, &g_basisRoomWallArchPs,
                          &g_windowWallPs, &g_windowWallPsReach, &g_roomMapWallPs})
        ps(*m);
    for (const auto* t : {&g_floorShadePs, &g_indoorPs, &g_floorAtlasPs, &g_furnitureFloorPs}) {
        patched += Tree(*t);
        for (const auto& [k, m] : *t) ps(m);
    }
    Set(sPatched, patched, patchedItems);
    Set(sShaderFacts,
        Hash(g_classCache) + Hash(g_basisPs) + Hash(g_psFacts) + Hash(g_roomMapPs) + Hash(g_worldSamplers) + Hash(g_worldMapSampler) + Hash(g_wetLotPs) + Hash(g_termLotPs) + Hash(g_vsInfo) + Hash(g_roomUvVs) +
            Hash(g_terrainLampConst) + Hash(g_rigPsInfo) + Hash(g_solidPs) + Hash(g_psIs3) + Hash(g_wallConst) + Hash(g_cinemaMarqueeDayPs) + Hash(g_cinemaMarqueePanelDayPs) + Vec(g_pinned),
        g_classCache.size() + g_psFacts.size() + g_vsInfo.size());
    Set(sLotMasks, Hash(g_lotMasks, [](const auto& kv) {
            const LotMask& m = kv.second;
            return Vec(m.room) + Vec(m.shade) + (m.ext ? Shared<ExtData>() + Vec(m.ext->v) + Vec(m.ext->w) : 0);
        }), g_lotMasks.size());
    const auto result = [](const ShadeResult& r) { return Vec(r.res) + Vec(r.den) + Vec(r.tex.rects) + Vec(r.tex.levels, [](const auto& l) { return Vec(l); }); };
    Set(sChunkShade, Tree(g_chunkShades) + Vec(g_chunkReady, result) + Vec(g_lotResults, result) + Vec(g_pend.ready, result) + Vec(g_pend.shade) + Vec(g_shadeQueue),
        g_chunkShades.size() + g_chunkReady.size() + g_lotResults.size());
    Set(sSolid, Hash(g_solidGroups, [](const auto& kv) { return Vec(kv.second.triangles); }) + Hash(g_solidGeometry) + Hash(g_solidAttempts) + Hash(g_solidBusy),
        g_solidTriangles);
    Set(sFence,
        Hash(g_fenceGroups, [](const auto& kv) { return Vec(kv.second.walls); }) + Hash(g_fenceBusy) + Hash(g_meshBoxes) + Vec(g_fenceAll) +
            Hash(g_fenceCells, [](const auto& kv) { return Vec(kv.second); }) + Hash(g_groupCentres) + Hash(g_centreBusy) + Hash(g_groupAtPlace),
        g_fenceGroups.size() + g_meshBoxes.size() + g_groupCentres.size());
    Set(sFoliage, Hash(g_foliageMeshes) + Hash(g_foliageInstances) + Vec(g_crowns), g_foliageMeshes.size() + g_foliageInstances.size() + g_crowns.size());
    Set(sWallMask, Hash(g_wallMaskTex), g_wallMaskTex.size());
    Set(sOther,
        Tree(g_chunks) + Hash(g_chunkOfTexture) + Vec(g_lotRects) + Hash(g_lotBase) + Hash(g_lotDrawSeen) + Hash(g_lotArrivals) + Hash(g_lodHeld) + Vec(g_enumLights) + Vec(g_allLamps) + Vec(g_allCones) +
            Vec(g_exitLampRows) + Vec(g_exitCones) + Vec(g_exitList) + Vec(g_lotLampSig) + Vec(g_lotLampCur) + Vec(g_lotsNow) + Tree(g_lotSeen) + Tree(g_quietLogAt) +
            Vec(g_lastUserLots) + Hash(g_lampSwitchPrev) + Vec(g_disabledLots) + Hash(g_traceLast, [](const auto& kv) { return Vec(kv.second.states); }) + Hash(g_rigSnaps) +
            Hash(g_rigEpisodeParts) + Hash(g_rigRoomWaits) + Tree(g_census) + Tree(g_lightingBloom) + Tree(g_exterior) + Str(g_objDrawInfo),
        g_chunks.size() + g_allLamps.size() + g_census.size() + g_traceLast.size() + g_rigSnaps.size());
}
} // namespace
namespace LotLightBridge {
void MeasureMemory() {
    static ApexMemory::Cadence cadence;
    if (!cadence.Due()) return;
    try {
        MeasureMemoryImpl();
    } catch (...) {
    }
}
} // namespace LotLightBridge
