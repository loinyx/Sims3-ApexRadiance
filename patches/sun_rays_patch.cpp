// Sun Rays (phase 3: windows, blocked by the lot's walls, roofs and floors)
//
// Sunlight through the glazed openings of the active lot, drawn as bright patches on the surfaces the camera sees
// (docs/features/sun-rays.md). Phase 3 stops a patch at the lot's walls, roofs and floors (a depth map from the sun, features/sun_map.h);
// furniture and Sims do not block it yet and the game's own window glow stays in place.
//
// How it works:
//  - The openings come from the occluder lot that Real-time outdoor lamps keeps for its shadows (RtOutdoorLamps::ProxyLot,
//    built from the story grids), turned into world-space quads by features/sun_windows.h (tested offline,
//    tools/sun_windows_test). They are read again only when the lot's generation changes.
//  - The sun's direction and light colour are read from the game's sky object every frame (Steam 1.67.2; the field
//    offsets are the daylight probe's and are unverified, see the feature page).
//  - One post-scene pass (PostScene::kSunRays, after Ambient Occlusion and before Edge Smoothing): each pixel's world
//    position is rebuilt from the shared scene depth and the camera, its ray toward the sun is tested against each
//    opening's rectangle, and the result multiplies the picture by (1 + patch), so textures and colours keep their detail.
//  - Only the handful of states the pass touches are saved and restored.
//
// Part of Apex Radiance. Credits: @loinyx

#include "patch_base.h"
#include "apex_version.h"
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "d3d9_extra_hooks.h"
#include "depth_share.h"
#include "post_scene.h"
#include "world_session.h"
#include "shader_cache.h"
#include "game_addresses.h"
#include "night_level.h"
#include "rt_outdoor_lamps.h"
#include "outdoor_delta.h"
#include "gpu_lamp_law.h"
#include "sun_windows.h"
#include "sun_map.h"
#include "window_bars.h"
#include "object_shadows.h"
#include "level_light_share.h"
#include "night_lighting.h"
#include "imgui.h"
#include "ui/violet_theme.h"
#include "ui/widgets.h"
#include "render_callbacks.h"
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr const char* kLogName = "[SunRays]";
constexpr const char* kObjectsHook = "[SunRays objects]"; // the hook name of the furniture and Sim shadow map

struct Params {
    float intensity = 1.2f;
    float reach = 6.0f;     // m: how far behind a window the patch can land (no wall test yet: the sun does not cross a house)
    float softEdge = 0.05f; // m: the soft rim of a patch
    int debug = 0;          // 0 off, 1 paint the patch hard (both sun sides, no facing test), 2 paint the window shapes where the surface touches them, 3 paint a world-position grid on every surface, 4 paint a column around each opening's centre
    int source = 0;         // 0 = the glass panes, 1 = the wall openings
    float patchLength = 0.0f; // 0 the sun's real angle .. 1 tilted toward the horizon, so the patches reach further across the floor
    float windowGlow = 1.0f;  // the share of the game's own window light the room solves keep (1 = as the game has it)
    bool blockByWalls = true; // the sun's view of the lot's walls, roofs and floors stops the patch (a depth map from the sun)
    bool godrays = false;     // light shafts in the air along each patch's path, from the window to the patch
    float godraysStrength = 0.25f; // 0 very faint .. 1 near solid
    bool windowLight = false;         // the glow round the sun's patches, and the moon's patches at night
    float windowLightStrength = 0.5f; // 0 none .. 1 strong: the glow round the sun's patches
    float windowLightSoftness = 0.5f; // 0 tight round each patch .. 1 wide and soft
    float windowLightStretch = 1.5f;  // 1 round .. 4 stretched along the sun's path across the floor
    float windowLightWarmth = 0.6f;   // 0 the sun's own colour .. 1 golden
    // how the light shafts move
    float shaftDustSpeed = 1.0f, shaftDustAmount = 0.8f, shaftDustSize = 1.6f, shaftSwayAmount = 1.0f, shaftSwaySpeed = 1.0f;
    float moonlightIn = 0.5f;         // 0 none .. 1 strong: the moon's patches at night
    bool lampLight = false;           // a lit room's lamp light thrown out of its windows onto the ground and walls outside at night, static
    float lampLightStrength = 0.5f;   // 0 none .. 1 strong
};

struct State {
    Params p;
    IDirect3DPixelShader9* ps = nullptr;
    std::string status = "Off";
    uint32_t lotGen = 0;
    int rowCount = 0;                 // the rows in use (the source chosen; panes fall back to wall openings when the lot has no sized pane)
    int paneCount = 0, edgeCount = 0;
    int paneRetries = 0;              // looks for the glass panes again while a lot has none yet (they may arrive after its first read)
    ULONGLONG paneRetryAt = 0;
    SunWindows::Row panesRows[SunWindows::kMaxRows], edgeRows[SunWindows::kMaxRows];
    const SunWindows::Row* rows = nullptr;
    SunWindows::Row mergedRows[SunWindows::kMaxRows]; // the windows the draws gave, then the lot rows no window covers
    int mergedWin[SunWindows::kMaxRows] = {};          // the WindowBars window a row comes from, -1 for a lot row
    float camPos[3] = {0.0f, 0.0f, 0.0f}; // the camera's world position of the last frame
    bool camKnown = false;
    size_t mergedDoor[SunWindows::kMaxRows] = {};      // the mesh of a glass door's row (its glass area and pane picture), -1 for any other row
    IDirect3DTexture9* barsTex = nullptr;              // every row's bars, one picture each (kSlotsX x kSlotsY pictures): R open glass, G the row has one
    uint64_t barsSig = ~0ull;
    uint64_t lastLog = 0;
    bool shaderFailed = false;
    IDirect3DPixelShader9* godPs = nullptr; // the light shafts' own shader (a failure here leaves the patches alone)
    bool godFailed = false;
    // speed: the patch drawn once into its own picture and added twice, the light shafts drawn at half size and added (a failure falls back to drawing them straight)
    IDirect3DTexture9 *patchTex = nullptr, *shaftTex = nullptr;
    IDirect3DSurface9 *patchSurf = nullptr, *shaftSurf = nullptr;
    IDirect3DPixelShader9 *copyPs = nullptr, *upPs = nullptr;
    bool copyFailed = false;
    IDirect3DTexture9* furnTex = nullptr; // furniture and plants seen through the game's sun map (a pass of its own)
    IDirect3DSurface9* furnSurf = nullptr;
    IDirect3DPixelShader9* furnPs = nullptr;
    bool furnFailed = false;
    float inSide[SunWindows::kMaxRows] = {}; // per merged row: +1 the room is on the +normal side (u x v), -1 on the other, 0 not known
    std::vector<std::array<float, 6>> litLamps; // the lit indoor lamps of the lot (world position, then the colour's hue: its largest channel 1), read twice a second
    uint64_t litTick = 0;
    int litCount = -1;
    float winLit[SunWindows::kMaxRows] = {};  // per row: how strongly a lit lamp stands in front of it (0 none .. 1), the room side
    float winSide[SunWindows::kMaxRows] = {}; // +1 that room is on the +normal side (u x v), -1 on the other, 0 none
    float winCol[SunWindows::kMaxRows][3] = {}; // the lit lamps' hue in front of it, each weighted by how near it stands
    // the sun's view of the lot (SunMap): walls, roofs and floors rendered as depth from the sun
    IDirect3DTexture9* sunTex = nullptr;
    IDirect3DSurface9 *sunDepth = nullptr, *sunDummy = nullptr;
    std::vector<float> worldVerts; // the lot's occluder triangles in world space, 3 floats a vertex
    uint32_t meshGen = 0;
    bool meshOk = false;
    SunMap::Frame frame;
    float mapDir[3] = {0, 0, 0};
    bool mapFailed = false;
    float goodVp[4][4] = {};  // the last unmirrored camera
    int goodAge = 1000;       // frames since it was read
    float mirrorRef[4][4] = {}; // the mirrored camera of the first frame without the plain one
    bool mirrorRefValid = false;
    uint64_t lastMirrorLog = 0;
};
State g;

// The pass: ps_3_0, one full-screen quad. c0..c3 the inverse view-projection rows, c4 the sun (xyz toward it, w the soft rim),
// c5 the light (rgb x intensity, w the opening count), c6 the camera (xyz, w the reach), c7.. the openings, 40 of each of N, U, V
// and X (SunWindows::Pack: everything that does not depend on the pixel is worked out on the CPU).
const char kShaderSource[] = R"HLSL(
sampler2D sDepth : register(s0);
sampler2D sSun : register(s1);
sampler2D sBars : register(s2); // the bars of each window: R open glass, G the opening has a picture, 8 x 5 pictures
float4 cInv[4] : register(c0);
float4 cSun : register(c4);
float4 cCol : register(c5);
float4 cEye : register(c6);
float4 cDbg : register(c171);
float4 cBars : register(c172); // xy one pixel of the target (uv), z how far the window light stretches along the sun's path, w how golden it is
float4 cMapU : register(c167);
float4 cMapV : register(c168);
float4 cMapZ : register(c169);
float4 cMapK : register(c170); // x base bias, y texel (uv), z map on, w depth per texel at a slope of 1
sampler2D sGame : register(s3); // the game's own sun shadow map (hardware compare), as TS3Rays used it for roofs and overhangs
float4 cSm0 : register(c173);   // world -> the game's shadow map: u, v, depth rows (the game's vertex c0..c2)
float4 cSm1 : register(c174);
float4 cSm2 : register(c175);
float4 cGate : register(c176);  // x depth bias, y on, z the furniture picture on
sampler2D sFurn : register(s6); // furniture and plants: the game's sun map along each pixel's path to the sun (its own small pass), R lit
float4 cHalo : register(c189);  // x the glow round the patches (0 off), y how far it spreads round a patch, in metres along the window's plane, z a picture slot to use in place of the row's (-1 none), w the distance a lamp light fades out over (0 none)
sampler2D sOwn : register(s4);  // furniture and Sims seen from the sun (ObjectShadows), depth
sampler2D sSim : register(s5);  // the Sims on screen (white)
float4 cOm0 : register(c177);   // world -> that map: u, v, depth rows
float4 cOm1 : register(c178);
float4 cOm2 : register(c179);
float4 cOwn : register(c180);   // x map on, y depth bias, z normal offset (m), w spacing of the soft-edge taps (uv)
float4 cSimK : register(c181);  // x Sims mask on, y a floor's normal height, z how close the map's depth must be to count a pixel as the object itself
float4 cN[40] : register(c7);
float4 cU[40] : register(c47);
float4 cV[40] : register(c87);
float4 cX[40] : register(c127);

)HLSL" // the shader is split in parts: one string literal cannot pass the compiler's size limit
R"HLSL(
float Ramp(float d, float e) { return saturate(d / e + 0.5); }

// the world position of the surface under a screen point (the same depth and inverse view-projection as the pixel itself)
float3 Recon(float2 q) {
    float dq = min(tex2Dlod(sDepth, float4(q, 0, 0)).r, 0.99998);
    float4 n4 = float4(q.x * 2.0 - 1.0, 1.0 - q.y * 2.0, dq, 1.0);
    float4 w4 = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    return w4.xyz / w4.w;
}

float4 main(float2 uv : TEXCOORD0) : COLOR {
    float d0 = tex2D(sDepth, uv).r;
    float notSky = step(d0, 0.99999); // the sky has no surface (no early exit)
    float d = min(d0, 0.99998);
    float4 n4 = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    float4 w = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    float3 P = w.xyz / w.w;
    // the surface's normal from neighbours three pixels away, on the side that is nearer in depth so an edge does not bend it: the
    // screen-space derivatives of the depth step with its quantisation and put dashes and dots on a flat floor
    float2 px = cBars.xy * 3.0;
    float3 Pr = Recon(uv + float2(px.x, 0.0)), Pl = Recon(uv - float2(px.x, 0.0));
    float3 Pd = Recon(uv + float2(0.0, px.y)), Pu = Recon(uv - float2(0.0, px.y));
    float3 Ex = dot(Pr - P, Pr - P) < dot(P - Pl, P - Pl) ? Pr - P : P - Pl;
    float3 Ey = dot(Pd - P, Pd - P) < dot(P - Pu, P - Pu) ? Pd - P : P - Pu;
    float3 N = normalize(cross(Ex, Ey));
    if (dot(N, cEye.xyz - P) < 0.0) N = -N; // facing the camera
    float ndl = saturate(dot(N, cSun.xyz));
    float lit = 0.0;
    float tBest = 0.0; // distance along the sun ray to the plane of the opening that lights this pixel most
    float svBest = 0.0, hBest = 0.0; // the same opening's height share at the crossing and its height
    float dBest = 0.0, dHalo = 0.0; // whether that opening is a glass door
    float hsBest = 0.0, tHalo = 0.0, svHalo = 0.0, hHalo = 0.0; // the glow round a patch: the opening that gives most of it, and the same three values
    float hsAcc = 0.0; // the glows of all the openings blended into one (a soft maximum: close windows flow together and are not added up)
    float3 offHalo = float3(0.0, 0.0, 0.0); // from the glow pixel's crossing of that opening's plane to the middle of the opening (the roof is checked there)
    float3 dbg = float3(0, 0, 0);
    int count = (int)cCol.w;
    float dm = (cDbg.x > 4.5) ? 0.0 : cDbg.x; // (debug 5 draws the real patches)
    [loop] for (int i = 0; i < 40; i++) {
        if (i >= count) break;
        const float doorWord = (i < 20) ? cDbg.y : cDbg.z; // (which rows are glass doors, as bits: y rows 0 to 19, z rows 20 to 39)
        const float isDoorRow = fmod(floor(doorWord / exp2((float)((i < 20) ? i : i - 20))), 2.0);
        float3 dd = P - cN[i].xyz; // (debug 4: cN holds the opening's centre) a column of 1.5 m around it, by height
        if (dm > 3.5 && dot(dd.xz, dd.xz) < 2.25) dbg = abs(dd.y) < 1.0 ? float3(0, 1, 0) : (dd.y > 0.0 ? float3(1, 0, 0) : float3(0, 0, 1));
        float t = cN[i].w - dot(cN[i].xyz, P); // distance along the sun ray to the opening's plane
        float tt = dm > 1.5 ? abs(t) - 0.15 : (dm > 0.5 ? abs(t) - cEye.w : -1.0);
        if ((dm > 0.5 && tt < 0.0) || (t > 0.0 && t < cEye.w)) {
            float su = dot(P, cU[i].xyz) + cU[i].w + t * cX[i].x;
            float sv = dot(P, cV[i].xyz) + cV[i].w + t * cX[i].y;
            if (cHalo.w > 0.0) { // lamp light: the shape narrows toward a fine point as it goes out (the pane picture with it)
                float sc = max(1.0 - 0.92 * saturate(t / cHalo.w), 0.04);
                su = 0.5 * cX[i].z + (su - 0.5 * cX[i].z) / sc;
                sv = 0.5 * cX[i].w + (sv - 0.5 * cX[i].w) / sc;
            }
            // an opening far from this pixel gives it neither patch nor glow: skip its heavy work (the most of the pass's time, with up to 40 openings)
            float bx = su - 0.5 * cX[i].z, by = sv - 0.5 * cX[i].w;
            float sg = 0.25 * max(cX[i].z, cX[i].w) + 0.4 * cHalo.y;
            float reachSq = (cHalo.x > 0.0) ? 6.76 * sg * sg : 0.3 * (cX[i].z * cX[i].z + cX[i].w * cX[i].w) + 0.5;
            const float stv = (cHalo.x > 0.0) ? max(cBars.z, 1.0) : 1.0; // how much the glow is stretched along the sun's path
            // the glow is round on the floor: the way from the patch's centre to this pixel, level with the pixel, is bx and by along the opening's width and
            // up, less the sun's ray over the height (that puts the way back to the pixel's own level); a is that way along the sun's path, p across it
            const float dtc = (bx * cU[i].y + by * cV[i].y) / max(cSun.y, 0.05);
            const float2 dh = bx * cU[i].xz + by * cV[i].xz - cSun.xz * dtc;
            const float ga = dot(dh, cSun.xz) / max(length(cSun.xz), 0.001);
            const float gd = (cHalo.x > 0.0) ? max(dot(dh, dh) - ga * ga, 0.0) + ga * ga / (stv * stv) : bx * bx + by * by;
            if (dm > 0.5 || gd < reachSq) {
            float h = Ramp(su, cSun.w) * Ramp(cX[i].z - su, cSun.w) * Ramp(sv, cSun.w) * Ramp(cX[i].w - sv, cSun.w);
            float2 sz = float2(cX[i].z, cX[i].w);
            float2 bu = saturate(float2(su, sv) / sz);                // where the ray crosses the window, as shares of its glass
            float si = (cHalo.z >= 0.0) ? cHalo.z : (float)i; // (the lamp light draws one opening at a time: cHalo.z is the slot of that window's picture)
            float2 slot = float2(fmod(si, 8.0), floor(si / 8.0));
            float4 bt = tex2Dlod(sBars, float4((slot + clamp(bu, 0.004, 0.996)) / float2(8.0, 5.0), 0.0, 0.0));
            h *= lerp(1.0, bt.r, bt.g);                               // the window's own bars; a row with no picture is a plain patch
            h *= (dm > 0.5) ? 1.0 : saturate((t - 0.05) / 0.15);
            h *= (cHalo.w > 0.0) ? pow(saturate(1.0 - t / cHalo.w), 1.5) : 1.0; // (lamp light: fades with the distance from the window)      // nothing lit on the frame or panel of the opening itself: the patch starts out in the room
            if (h > lit) { tBest = t; svBest = sv; hBest = cX[i].w; dBest = isDoorRow; }
            lit = max(lit, h);
            // the bounce: one soft round blob of light centred on the patch (not an outline that follows the patch's shape, which read as a frame), widest where
            // the softness is highest, nothing behind the plane (t must be past it)
            float fo = max(exp(-gd / (2.0 * sg * sg)) - 0.04, 0.0) / 0.96;
            float hs = fo * saturate(t / 0.15) * (1.0 - smoothstep(0.55, 1.0, t / max(cEye.w, 0.1)));
            hs *= sqrt(lerp(1.0, bt.b, bt.g)); // (a mostly solid opening, a door with a narrow glass, gives little: the glow follows how much of it is open)
            hsAcc += exp(6.0 * hs) - 1.0;
            if (hs > hsBest) {
                hsBest = hs; tHalo = t; hHalo = cX[i].w; dHalo = isDoorRow;
                float suc = 0.5 * cX[i].z, svc = 0.5 * cX[i].w; // (the middle of the opening: one roof check for the whole glow, so the roof does not cut it along a line)
                svHalo = svc;
                offHalo = cU[i].xyz * (suc - su) + cV[i].xyz * (svc - sv);
            }
            }
        }
    }
)HLSL" // (and a third: the second one reached the limit too)
R"HLSL(
    // roofs and overhangs, the TS3Rays way: the game's own sun shadow map sampled along the sun's path behind the opening (one point just past
    // the window, then six further out; the first two a little lower, the rest less so, as TS3Rays's GateYNear / GateYFar); any blocked point cuts the patch
    float roof = 1.0, roofNear = 1.0, roofMid = 1.0, roofLow = 1.0, roofFar = 1.0; // (and which group of the nine points cut it, for the check)
    {
        // (a pixel the patch itself does not reach checks the roof along the opening that gives it its glow)
        const float useLit = step(0.0001, lit);
        const float tR = lerp(tHalo, tBest, useLit), svR = lerp(svHalo, svBest, useLit), hR = lerp(hHalo, hBest, useLit), dR = lerp(dHalo, dBest, useLit);
        float3 b0 = P + cSun.xyz * tR + offHalo * (1.0 - useLit); // (a glow pixel: the middle of the opening, so the roof dims the whole glow evenly and does not cut it)
        [unroll] for (int k = 0; k < 9; k++) {
            // k 0 and 1: right at the window, where the roof's shadow on the wall (the line on the outside) decides which part of the glass lets the sun in
            float3 sp = (k == 0) ? b0 + cSun.xyz * 0.08 : ((k == 1) ? b0 + cSun.xyz * 0.3
                      : ((k == 2) ? b0 + cSun.xyz * 0.9 : b0 + cSun.xyz * (0.15 + 1.9 * (k - 3)) + float3(0.0, (k < 5) ? -0.95 : -0.3, 0.0)));
            // a door (a tall opening, 1.25 m or more of glass: a door can be read as only part of its height): as TS3Rays does, no sample lower than 0.45 m over its bottom, or it lands under the deck outside and the deck's shadow cuts the door
            if (hR > 1.25 && k >= 3) sp.y += (k < 5) ? 0.95 : 0.3; // (a door's path is straight: the points the other openings take a little below it are left on it)
            if (hR > 1.25) sp.y = max(sp.y, b0.y - svR + 0.45);
            float4 q = float4(dot(cSm0.xyz, sp) + cSm0.w, dot(cSm1.xyz, sp) + cSm1.w, dot(cSm2.xyz, sp) + cSm2.w - cGate.x, 1.0);
            float rk = tex2Dproj(sGame, q).r;
            if (dR > 0.5 && k < 4) rk = 1.0; // (a door's own hood, frame and wall lie within 0.3 m of its glass: the game's shadow map there is the door's own shadow, so its nearest points do not count)
            roof = min(roof, rk);
            if (k < 2) roofNear = min(roofNear, rk); else if (k < 3) roofMid = min(roofMid, rk); else if (k < 5) roofLow = min(roofLow, rk); else roofFar = min(roofFar, rk);
        }
    }
    const float litPre = lit;
    float roofV = lerp(1.0, roof, cGate.y);
    lit *= roofV;
    // furniture and Sims: the pixel's depth in the map seen from the sun (TS3Rays's own shadow map); an object's own surface does not shade itself
    const float litNoObj = lit; // (the patch before the furniture check: where it lies, an object's shadow also darkens the glow)
    const float4 fv = tex2Dlod(sFurn, float4(uv, 0.0, 0.0));
    // a point counts only while it lies in the room: a quarter metre short of the window plane (tBest is this pixel's distance to its window)
    const float4 fg = float4(lerp(1.0, fv.r, step(0.55, tBest)), lerp(1.0, fv.g, step(1.15, tBest)), lerp(1.0, fv.b, step(1.85, tBest)), lerp(1.0, fv.a, step(2.75, tBest)));
    const float furnV = lerp(1.0, min(min(fg.x, fg.y), min(fg.z, fg.w)), cGate.z);
    lit *= furnV;
    float objF = 1.0;
    float simS = (cSimK.x > 0.5) ? tex2Dlod(sSim, float4(uv, 0.0, 0.0)).r : 0.0;
    // a pixel with no patch and no glow takes none of the checks below (most of the screen): their picture reads are skipped
    const bool act = (lit > 0.0) || (hsBest * cHalo.x > 0.0) || (cDbg.x > 0.5);
    [branch] if (act && cOwn.x > 0.5) {
        float4 qo = float4(P, 1.0);
        float2 ou = float2(dot(cOm0, qo), dot(cOm1, qo));
        float inO = step(0.01, ou.x) * step(ou.x, 0.99) * step(0.01, ou.y) * step(ou.y, 0.99);
        float dc = tex2Dlod(sOwn, float4(ou, 0.0, 0.0)).r;
        float objE = inO * step(abs(dc - dot(cOm2, qo)), cSimK.z);
        float objS = (cSimK.x > 0.5) ? simS : objE * step(N.y, cSimK.y); // (a sloped or upright surface the map holds itself does not shade itself; a flat top is lifted off its own depth by the normal offset)
        float4 q = float4(P + N * cOwn.z, 1.0);
        float2 ouv = float2(dot(cOm0, q), dot(cOm1, q));
        float oz0 = dot(cOm2, q) - cOwn.y;
        float inQ = step(0.01, ouv.x) * step(ouv.x, 0.99) * step(0.01, ouv.y) * step(ouv.y, 0.99);
        float acc = 0.0;
        [unroll] for (int tx = -1; tx <= 1; tx++) {
            [unroll] for (int ty = -1; ty <= 1; ty++) acc += step(abs(tex2Dlod(sOwn, float4(ouv + float2(tx, ty) * cOwn.w, 0.0, 0.0)).r - oz0 + 0.015), 0.015); // (an occluder counts only up to 2.4 m nearer the sun along the ray: a ceiling or a roof above the room does not shade the floor)
        }
        objF = (cDbg.x > 4.5) ? (1.0 - acc / 9.0) : (1.0 - (acc / 9.0) * (1.0 - objS) * inQ); // (debug 5: blue where the map's depth test alone says shadow, before the exemption of the map's own surface and the map's edge)
        lit *= objF;
    }
    const float objOwn = objF; // (before the furniture: the check view paints the two apart)
    objF *= furnV; // (the glow and the check view take the furniture too)
    // the sun's view: the nearest wall, roof or floor on this pixel's ray to the sun must not be closer to the sun than it is
    float vis = 1.0;
    float gOpen = 1.0; // the glow's way to the window: 0 where a floor or wall lies on the sun's path between this pixel and the window
    [branch] if (act) {
        float4 P1 = float4(P, 1.0);
        float2 mq = float2(dot(cMapU, P1), dot(cMapV, P1));
        float zp = dot(cMapZ, P1);
        float tn = sqrt(saturate(1.0 - ndl * ndl)) / max(ndl, 0.05);
        float bias = cMapK.x + 2.0 * cMapK.w * min(tn, 8.0);
        float s = cMapK.y * 0.5;
        float4 occ = float4(tex2Dlod(sSun, float4(mq + float2(-s, -s), 0, 0)).r, tex2Dlod(sSun, float4(mq + float2(s, -s), 0, 0)).r,
                            tex2Dlod(sSun, float4(mq + float2(-s, s), 0, 0)).r, tex2Dlod(sSun, float4(mq + float2(s, s), 0, 0)).r);
        vis = dot(step(zp - bias, occ), float4(0.25, 0.25, 0.25, 0.25));
        float inMap = step(0.0, mq.x) * step(mq.x, 1.0) * step(0.0, mq.y) * step(mq.y, 1.0);
        vis = lerp(1.0, vis, inMap * cMapK.z);
        const float dn = (zp - min(min(occ.x, occ.y), min(occ.z, occ.w))) * (0.1 / max(cMapK.x, 1.0e-6)); // metres from this pixel to the nearest wall, floor or roof toward the sun
        gOpen = 1.0 - step(0.4, dn) * step(dn, tHalo - 0.5) * inMap * cMapK.z; // (a roof beyond the window's plane is not in the way; a wall well before it is)
        // the same test where the window's own patch would lie at this height: a glow round a patch that a floor above stops is stopped too, also beside the floor's shadow
        const float3 wc = P + cSun.xyz * tHalo + offHalo;
        const float tS = (wc.y - P.y) / max(cSun.y, 0.05);
        const float4 S1 = float4(wc - cSun.xyz * tS, 1.0);
        const float2 mqS = float2(dot(cMapU, S1), dot(cMapV, S1));
        const float zS = dot(cMapZ, S1);
        const float sB = cMapK.y * 12.0;
        const float4 oS = float4(tex2Dlod(sSun, float4(mqS + float2(-sB, -sB), 0, 0)).r, tex2Dlod(sSun, float4(mqS + float2(sB, -sB), 0, 0)).r,
                                 tex2Dlod(sSun, float4(mqS + float2(-sB, sB), 0, 0)).r, tex2Dlod(sSun, float4(mqS + float2(sB, sB), 0, 0)).r);
        const float4 oT = float4(tex2Dlod(sSun, float4(mqS + float2(-0.5 * sB, -0.5 * sB), 0, 0)).r, tex2Dlod(sSun, float4(mqS + float2(0.5 * sB, -0.5 * sB), 0, 0)).r,
                                 tex2Dlod(sSun, float4(mqS + float2(-0.5 * sB, 0.5 * sB), 0, 0)).r, tex2Dlod(sSun, float4(mqS + float2(0.5 * sB, 0.5 * sB), 0, 0)).r);
        const float4 dS = (zS - oS) * (0.1 / max(cMapK.x, 1.0e-6));
        const float4 dT = (zS - oT) * (0.1 / max(cMapK.x, 1.0e-6));
        const float inS = step(0.0, mqS.x) * step(mqS.x, 1.0) * step(0.0, mqS.y) * step(mqS.y, 1.0);
        gOpen *= 1.0 - dot(step(0.4, dS) * step(dS, tS - 0.5) + step(0.4, dT) * step(dT, tS - 0.5), float4(0.125, 0.125, 0.125, 0.125)) * inS * cMapK.z;
    }
    lit *= vis;
    // the glow round the patches: every opening's glow blended by a soft maximum (one window's glow comes out as it is; two close ones flow together and
    // the middle gains a little, not double); the roof and the sun's view dim it only a little (a hard cut line across the room read wrong), furniture and Sims
    // shade it only where a patch lies (elsewhere the frames of walls and doors would draw a line across the room with their shadows), and the sun's view of the walls does not shade it (a room under a roof is in the sun's shadow everywhere but in the patch: the glow is the light the room scatters); only a floor or wall between the pixel and the window's plane stops it
    const float litPatch = lit;
    lit = max(lit, (log(1.0 + hsAcc) / 6.0) * cHalo.x * gOpen * lerp(0.85, 1.0, roofV) * (1.0 - 0.8 * (1.0 - objF) * saturate(3.0 * litNoObj * vis))); // (an object's shadow darkens the glow only where a patch lies: elsewhere the frames of walls would draw a line across the room) // (the glow is never weakened over a patch: any weaker spot, a footprint, a box or an outline, reads as a line across the room; the bars stay readable as the patch is much brighter)
    const float warmW = saturate((lit - litPatch) / max(lit, 0.0001)); // how much of this pixel's light is glow and not patch: only the glow takes the golden tint, and the tint fades as the sun's own colour turns strong (a pink dawn stays pink)
    // debug 5: each patch painted by what is left of it after the checks: red the roof check took it, blue the furniture check, yellow the wall map, green it stays
    if (cDbg.x > 4.5) { // red: the roof's shadow right at the window (the two nearest points) cut it; pink: the third point, 0.9 m out; magenta: the two points a little under the glass, just outside; orange: the points further out; blue the furniture, yellow the wall map, green it stays
        float cN = 1.0 - lerp(1.0, roofNear, cGate.y), cM = (1.0 - lerp(1.0, roofMid, cGate.y)) * (1.0 - cN);
        float cL = (1.0 - lerp(1.0, roofLow, cGate.y)) * (1.0 - cN) * (1.0 - cM), cF = (1.0 - lerp(1.0, roofFar, cGate.y)) * (1.0 - cN) * (1.0 - cM) * (1.0 - cL);
        // furniture, by how many of the four points were blocked: one blue, two cyan, three yellow, four white
        float nb = (1.0 - fg.x) + (1.0 - fg.y) + (1.0 - fg.z) + (1.0 - fg.w);
        float3 fcol = step(0.5, nb) * (1.0 - step(1.5, nb)) * float3(0.0, 0.0, 1.0) + step(1.5, nb) * (1.0 - step(2.5, nb)) * float3(0.0, 1.0, 1.0) + step(2.5, nb) * (1.0 - step(3.5, nb)) * float3(1.0, 1.0, 0.0) + step(3.5, nb) * float3(1.0, 1.0, 1.0);
        float3 rc = cN * float3(1.0, 0.0, 0.0) + cM * float3(1.0, 0.45, 0.45) + cL * float3(1.0, 0.0, 1.0) + cF * float3(1.0, 0.5, 0.0);
        return float4(litPre * notSky * (rc + float3(roofV * (1.0 - vis) * 0.5, roofV * objF * vis, roofV * (1.0 - objOwn) + roofV * (1.0 - vis) * 0.5) + fcol * cGate.z * roofV), 0.0);
    }
    if (cDbg.x > 3.5) return float4(dbg * notSky, 0.0);
    if (cDbg.x > 2.5) return float4(frac(P.x * 0.5), frac(P.y * 0.5), frac(P.z * 0.5), 0.0) * notSky;
    if (cDbg.x > 0.5) return float4(lit * notSky, 0.0, lit * notSky, 0.0);
    return float4(cCol.rgb * lerp(float3(1.0, 1.0, 1.0), float3(1.25, 0.85, 0.4), saturate(cBars.w) * warmW * (1.0 - saturate((((max(cCol.r, max(cCol.g, cCol.b)) - min(cCol.r, min(cCol.g, cCol.b))) / max(max(cCol.r, max(cCol.g, cCol.b)), 0.0001)) - 0.15) * 2.5))) * (lit * lerp(ndl, 0.55, simS) * notSky), 1.0); // (a Sim takes a flat share: per-pixel normals on a Sim speckle)
}
)HLSL";

ShaderCache::Id AddShader() {
    ShaderCache::Desc d;
    d.tag = "SunRays PatchPS";
    d.source = kShaderSource;
    d.sourceName = "sun_rays.hlsl";
    d.entry = "main";
    d.target = "ps_3_0";
    d.flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kPatchPsId = AddShader();

// The light shafts: one draw per opening over the screen box of its beam. The beam is the opening swept along the sun's direction for the
// reach; the view ray of each pixel crosses it over an interval worked out exactly (every test is linear along the ray), the bars' picture and
// the blocking (the sun's view of the walls, the roof's shadow just outside the glass) are sampled a few times inside it, and the lit length
// is turned into a glow with a forward-scattering phase. Nothing is drawn where the patch itself would not be.
const char kGodSource[] = R"HLSL(
sampler2D sDepth : register(s0);
sampler2D sSun : register(s1);
sampler2D sBars : register(s2);
sampler2D sGame : register(s3);
float4 cInv[4] : register(c0);
float4 cSun : register(c4);
float4 cEye : register(c6);
float4 cBars : register(c172); // xy one pixel of the target (uv)
float4 cMapU : register(c167);
float4 cMapV : register(c168);
float4 cMapZ : register(c169);
float4 cMapK : register(c170);
float4 cSm0 : register(c173);
float4 cSm1 : register(c174);
float4 cSm2 : register(c175);
float4 cGate : register(c176);
float4 cGod : register(c182);  // rgb the sun's colour x its fade x the strength's brightness, w the density
float4 cGoN : register(c183);  // this opening: the plane (xyz, w)
float4 cGoU : register(c184);
float4 cGoV : register(c185);
float4 cGoX : register(c186);  // the shear along u and v, the width and the height
float4 cGoS : register(c187);  // the bars' slot (column, row), the beam's reach, the height of the floor under the opening (not used: the beam ends where the depth picture's surface is, so it falls through an open floor)
float4 cDust : register(c188); // x the dust's clock, y how much the dust thickens and thins the haze, z the dust cloud's cell size scale, w the sway's clock
float4 cSway : register(c189); // x how far the beam sways

float Hash3(float3 p) { return frac(sin(dot(p, float3(127.1, 311.7, 74.7))) * 43758.5453); }
// value noise: smooth blobs about a cell across
float Blobs(float3 x) {
    float3 i = floor(x), f = frac(x);
    f = f * f * (3.0 - 2.0 * f);
    float a = lerp(lerp(Hash3(i), Hash3(i + float3(1, 0, 0)), f.x), lerp(Hash3(i + float3(0, 1, 0)), Hash3(i + float3(1, 1, 0)), f.x), f.y);
    float b = lerp(lerp(Hash3(i + float3(0, 0, 1)), Hash3(i + float3(1, 0, 1)), f.x), lerp(Hash3(i + float3(0, 1, 1)), Hash3(i + float3(1, 1, 1)), f.x), f.y);
    return lerp(a, b, f.z);
}

void Clip(float a, float b, float lo, float hi, inout float s0, inout float s1) {
    if (abs(b) < 1.0e-5) {
        if (a < lo || a > hi) s1 = -1.0;
    } else {
        float p = (lo - a) / b;
        float q = (hi - a) / b;
        s0 = max(s0, min(p, q));
        s1 = min(s1, max(p, q));
    }
}

float4 main(float2 uv : TEXCOORD0) : COLOR {
    float d = min(tex2D(sDepth, uv).r, 0.99998);
    float4 n4 = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    float4 w = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    float3 P = w.xyz / w.w;
    float3 E = cEye.xyz;
    float3 Dv = P - E;
    float smax = length(Dv);
    Dv = Dv / max(smax, 1.0e-4);
    float t0 = cGoN.w - dot(cGoN.xyz, E);
    float t1 = -dot(cGoN.xyz, Dv);
    float u0 = dot(E, cGoU.xyz) + cGoU.w + t0 * cGoX.x;
    float u1 = dot(Dv, cGoU.xyz) + t1 * cGoX.x;
    float v0 = dot(E, cGoV.xyz) + cGoV.w + t0 * cGoX.y;
    float v1 = dot(Dv, cGoV.xyz) + t1 * cGoX.y;
    float s0 = 0.0;
    float s1 = smax;
    Clip(t0, t1, 0.05, cGoS.z, s0, s1);
    Clip(u0, u1, 0.0, cGoX.z, s0, s1);
    Clip(v0, v1, 0.0, cGoX.w, s0, s1);
    float len = max(s1 - s0, 0.0);
    float2 pix = uv / cBars.xy; // interleaved gradient noise: an even spread of the samples' offsets, not clumps
    float jit = frac(52.9829189 * frac(dot(pix, float2(0.06711056, 0.00583715))));
    float acc = 0.0;
    [unroll] for (int k = 0; k < 10; k++) {
        float s = s0 + len * ((k + jit) / 10.0);
        float3 X = E + Dv * s;
        float t = t0 + t1 * s;
        float su = u0 + u1 * s;
        float sv = v0 + v1 * s;
        // the beam wanders at random as it goes: its sides drift by smooth noise along its length and in time (no regular back and forth), more the
        // farther it has come from the window; each opening has its own seed, so the beams do not move together
        [branch] if (cSway.x > 0.0001) { // (with the sway at 0 the three noise lookups are skipped)
            float wv = cDust.w * 0.45;
            float seed = cGoS.x + 8.0 * cGoS.y;
            float wa = (0.03 + 0.09 * saturate(t / 2.5)) * cSway.x * 2.0;
            su += (Blobs(float3(t * 1.1, wv, seed)) + 0.5 * Blobs(float3(t * 2.7 + 5.0, wv * 1.9, seed + 3.0)) - 0.75) * wa;
            sv += (Blobs(float3(t * 0.9 + 9.0, wv * 0.8, seed + 7.0)) - 0.5) * 0.08 * saturate(t / 2.0) * cSway.x;
        }
        float2 bu = saturate(float2(su, sv) / float2(cGoX.z, cGoX.w));
        float4 bt = tex2Dlod(sBars, float4((cGoS.xy + clamp(bu, 0.004, 0.996)) / float2(8.0, 5.0), 0.0, 0.0));
        float barOpen = lerp(1.0, bt.r, bt.g);
        float ew = 0.03 + 0.12 * saturate(t / 3.0); // the edges are crisp at the window and soften deeper into the room
        float side = saturate(su / ew) * saturate((cGoX.z - su) / ew) * saturate(sv / ew) * saturate((cGoX.w - sv) / ew);
        float3 Xw = X + cSun.xyz * (t + 0.08);
        float4 qr = float4(dot(cSm0.xyz, Xw) + cSm0.w, dot(cSm1.xyz, Xw) + cSm1.w, dot(cSm2.xyz, Xw) + cSm2.w - cGate.x, 1.0);
        float roof = lerp(1.0, tex2Dproj(sGame, qr).r, cGate.y);
        float4 X1 = float4(X, 1.0);
        float2 mq = float2(dot(cMapU, X1), dot(cMapV, X1));
        float zp = dot(cMapZ, X1);
        float occ = tex2Dlod(sSun, float4(mq, 0.0, 0.0)).r;
        float vis = saturate((occ - (zp - (cMapK.x + 4.0 * cMapK.w))) / max(6.0 * cMapK.w, 1.0e-5) + 0.5); // (a soft test: a hard one flips from sample to sample and speckles a thin beam)
        float inMap = step(0.0, mq.x) * step(mq.x, 1.0) * step(0.0, mq.y) * step(mq.y, 1.0);
        vis = lerp(1.0, vis, inMap * cMapK.z);
        float along = saturate(t / 0.4) * saturate((cGoS.z - t) / 1.5);
        float dust = 1.0;
        [branch] if (cDust.y > 0.0001) { // (with no dust the four noise lookups are skipped)
            float3 Xd = X * cDust.z + float3(0.22, 0.07, 0.15) * cDust.x;
            Xd += (Blobs(Xd * 0.7 + 11.0 + cDust.x * 0.3) - 0.5) * 1.6; // the dust is stirred: its drift meanders at random, not in a straight line
            dust = 1.0 + cDust.y * ((0.65 * Blobs(Xd) + 0.35 * Blobs(Xd * 2.3 + float3(7.0, 3.0, 5.0) - cDust.x * 0.4)) * 2.0 - 1.0); // dust drifting through the beam
        }
        acc += barOpen * side * roof * vis * along * dust;
    }
    float amount = acc * len / 10.0;
    float cs = dot(Dv, cSun.xyz);
    float g = 0.4;
    float hg = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * cs, 1.5);
    float phase = 0.45 + 0.28 * hg;
    float glow = 1.0 - exp(-amount * cGod.w * phase);
    return float4(cGod.rgb * glow, 0.0);
}
)HLSL";

ShaderCache::Id AddGodShader() {
    ShaderCache::Desc d;
    d.tag = "SunRays GodraysPS";
    d.source = kGodSource;
    d.sourceName = "sun_rays_godrays.hlsl";
    d.entry = "main";
    d.target = "ps_3_0";
    d.flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kGodPsId = AddGodShader();

// Two small shaders for the speed path: a plain copy of a picture, and the same with a bilinear read of a half-size picture (its size in c190)
const char kCopySource[] = R"HLSL(
sampler2D s0 : register(s0);
float4 main(float2 uv : TEXCOORD0) : COLOR {
    return tex2Dlod(s0, float4(uv, 0.0, 0.0));
}
)HLSL";
const char kUpSource[] = R"HLSL(
sampler2D s0 : register(s0);
float4 cSz : register(c190);
float4 main(float2 uv : TEXCOORD0) : COLOR {
    float2 p = uv * cSz.xy - 0.5;
    float2 f = frac(p);
    float2 b = (floor(p) + 0.5) * cSz.zw;
    float4 a0 = tex2Dlod(s0, float4(b, 0.0, 0.0));
    float4 a1 = tex2Dlod(s0, float4(b + float2(cSz.z, 0.0), 0.0, 0.0));
    float4 a2 = tex2Dlod(s0, float4(b + float2(0.0, cSz.w), 0.0, 0.0));
    float4 a3 = tex2Dlod(s0, float4(b + cSz.zw, 0.0, 0.0));
    return lerp(lerp(a0, a1, f.x), lerp(a2, a3, f.x), f.y);
}
)HLSL";
ShaderCache::Id AddSmallShader(const char* tag, const char* src, const char* name) {
    ShaderCache::Desc d;
    d.tag = tag;
    d.source = src;
    d.sourceName = name;
    d.entry = "main";
    d.target = "ps_3_0";
    d.flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kCopyPsId = AddSmallShader("SunRays CopyPS", kCopySource, "sun_rays_copy.hlsl");
const ShaderCache::Id kUpPsId = AddSmallShader("SunRays UpPS", kUpSource, "sun_rays_up.hlsl");

// Furniture and plants: the camera's own depth picture, walked along each pixel's path to the sun. A point of that path is shaded when the surface the
// camera sees at its place on the screen lies nearer the camera than the point, by more than the depth's noise and less than an object's height. The roof
// is not drawn in the cutaway view, so it cannot shade the room, as it does in the game's own sun map, which holds the whole interior as shaded.
// One channel a distance (two points each: 0.15 and 0.3 m, 0.6 and 0.9, 1.25 and 1.6, 2.0 and 2.5 m); R is how much of the sun gets through there
const char kFurnSource[] = R"HLSL(
sampler2D sDepth : register(s0);
float4 cInv[4] : register(c0);
float4 cSun : register(c4);
float4 cVP[4] : register(c200);
float Look(float3 P, float t) {
    float3 S = P + cSun.xyz * t;
    float4 cs = float4(dot(cVP[0].xyz, S) + cVP[0].w, dot(cVP[1].xyz, S) + cVP[1].w, dot(cVP[2].xyz, S) + cVP[2].w, dot(cVP[3].xyz, S) + cVP[3].w);
    float2 sc = cs.xy / cs.w;
    float2 su = float2(sc.x * 0.5 + 0.5, 0.5 - sc.y * 0.5);
    float ds = tex2Dlod(sDepth, float4(su, 0.0, 0.0)).r;
    float4 n4 = float4(sc.x, sc.y, ds, 1.0);
    float4 q = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    float3 Q = q.xyz / q.w;
    float dw = cs.w - (dot(cVP[3].xyz, Q) + cVP[3].w); // how much nearer the camera the screen's surface is than the point
    float onScreen = step(0.0, su.x) * step(su.x, 1.0) * step(0.0, su.y) * step(su.y, 1.0) * step(0.0, cs.w);
    return 1.0 - step(0.06, dw) * step(dw, 0.8) * onScreen;
}
float4 main(float2 uv : TEXCOORD0) : COLOR {
    float d = min(tex2D(sDepth, uv).r, 0.99998);
    float4 n4 = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    float4 w = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    float3 P = w.xyz / w.w;
    return float4(min(Look(P, 0.15), Look(P, 0.3)), min(Look(P, 0.6), Look(P, 0.9)), min(Look(P, 1.25), Look(P, 1.6)), min(Look(P, 2.0), Look(P, 2.5)));
}
)HLSL";
const ShaderCache::Id kFurnPsId = AddSmallShader("SunRays FurnPS", kFurnSource, "sun_rays_furn.hlsl");


// ps_3_0 allows constant registers up to 223 and the compiler puts its own literals after the highest one declared:
// stay well below (two builds failed to compile with X4507 at 200 and 204 registers). c0..c181
constexpr UINT kConsts = 182; // (the patch shader's registers; the light shafts add c182..c187 with their own call)
constexpr int kShaderRows = 40; // openings the shader loops over
constexpr UINT kSunMapSize = 2048;

// ---- the sun (Steam 1.67.2; offsets from the daylight probe, features/daylight_probe.cpp, unverified) ----
struct Sun {
    float dir[3] = {0, 1, 0};
    float col[3] = {1, 1, 1};
    float night = 0;
    float clockFade = 1; // 0..1 from the game clock and the day's sun times: a long ramp after sunrise and before sunset
    float rise = 0, set = 0, hour = 0;
    float skyCol[3] = {0, 0, 0}, shaderCol[3] = {0, 0, 0}; // the sky object's colour and the shaders' pixel c0 now (logged to find the game's dusk tint)
    bool fromGame = false; // dir is the sun the game's own shaders use (not the sky object's field)
    float skyDir[3] = {0, 1, 0}; // the sky object's own field (up), kept when the shaders' direction replaces dir: at night it follows the moon across the sky
};

// The sun the game's scene shaders light with: their pixel c0 = sun colour, c1 = unit vector to the sun (the lot light pass,
// the roofs and the walls take it the same way; docs/features/night-lighting/lot-light-pass.md). The sky object's field
// (sky+0x6B0) has the same bearing but a lower height (a test lot at one moment: sky 16 degrees, shaders 46 degrees), so the
// patches landed too far from their windows. A constant set is taken only with a sun colour in range and a bearing within
// about 6 degrees of the sky's, which rules out a lamp's direction. Written on the render thread, read on it too.
struct GameSun {
    std::atomic<float> dir[3]{};
    std::atomic<float> col[3]{};      // the sun colour of the same set (pixel c0)
    std::atomic<float> skyHoriz[2]{}; // the sky sun's unit bearing (x, z): the reference of the check
    std::atomic<uint64_t> tick{0};                 // when a set was last taken
    std::atomic<bool> have{false};                 // a sun direction was taken at least once (dir holds the last one)
    std::atomic<float> why[6]{};                   // the last unit-vector set that was turned down: reason, cos to the sky bearing, y, c0 rgb (a diagnostic)
} gSun;
float gShadowC[8] = {}; // the last c0 and c1 the game set (the render thread only)

// The game's own sun shadow map (a depth texture at least 2048 square, bound at sampler 5 by the shadow-receiving draws) and the matrix that maps the world
// into it (those draws' vertex constants c0..c2, with c3 = 0 0 0 1). Both are read from the draws of the frame in progress, as TS3Rays did, so the texture
// pointer is only used in the frame that saw it bound. Render thread only.
IDirect3DBaseTexture9* gGameShadow = nullptr;   // the texture seen at sampler 5
IDirect3DBaseTexture9* gShadowChecked = nullptr; // the last texture looked at (so each is measured once)
bool gShadowBound = false;                       // sampler 5 holds the game's shadow map right now
float gVsC[16] = {};                             // the vertex constants c0..c3 as last set
float gSmat[12] = {};                            // the matrix in use for the roof test
bool gGotSmat = false;                           // this frame saw at least one candidate matrix
constexpr int kSmatCands = 8;
float gSmatC[kSmatCands][12] = {};               // every sane matrix the game set this frame (the game sets several, for other views)
int gSmatCN = 0;
float gSmatGood[12] = {};                        // the last one that covered the openings, kept for frames that bring none
bool gHaveGood = false;

struct SunCand { float d[3]; float c[3]; int n; uint64_t last; }; // a sun vector the shaders were given, how often, and when last
constexpr int kCands = 6;
SunCand gCand[kCands];
int gCandN = 0, gBest = -1;

D3D9Hooks::HookAction OnPsConstants(D3D9Hooks::DeviceContext&, UINT start, const float* data, UINT count) {
    if (start > 1 || !data || count == 0) return D3D9Hooks::HookAction::Continue; // (c0 and c1 only: this runs for every constant set)
    for (UINT r = start; r < start + count && r < 2; r++)
        for (int k = 0; k < 4; k++) gShadowC[r * 4 + k] = data[(r - start) * 4 + k];
    const float sx = gSun.skyHoriz[0].load(std::memory_order_relaxed), sz = gSun.skyHoriz[1].load(std::memory_order_relaxed);
    if (sx == 0.0f && sz == 0.0f) return D3D9Hooks::HookAction::Continue; // (the sky's sun is not known yet)
    const float x = gShadowC[4], y = gShadowC[5], z = gShadowC[6];
    const float l2 = x * x + y * y + z * z;
    const float h = std::sqrt(x * x + z * z);
    if (!(l2 > 0.95f && l2 < 1.05f && y > 0.0f && h > 0.02f)) return D3D9Hooks::HookAction::Continue;
    const float cosb = (x * sx + z * sz) / h;
    // The bearing check against the sky object rules out a lamp's direction at the start. Once a sun direction is held, a set is also taken when it lies
    // within about 25 degrees of the held one: at sunset the sky object's field turns to the moon (a test lot at dusk: sky (0.917 0.086 0.389) while the
    // shaders' sun was still the sun's), so the sky's bearing stops being the reference while the sun keeps moving by small steps.
    bool closeToHeld = false;
    if (gSun.have.load(std::memory_order_relaxed)) {
        const float inv0 = 1.0f / std::sqrt(l2);
        closeToHeld = (x * inv0 * gSun.dir[0].load(std::memory_order_relaxed) + y * inv0 * gSun.dir[1].load(std::memory_order_relaxed) + z * inv0 * gSun.dir[2].load(std::memory_order_relaxed)) >= 0.906f;
    }
    const bool colourOk = gShadowC[0] >= 0.0f && gShadowC[0] < 60.0f && gShadowC[1] >= 0.0f && gShadowC[2] >= 0.0f && gShadowC[0] + gShadowC[1] + gShadowC[2] > 0.05f;
    if (!(colourOk && (cosb >= 0.995f || closeToHeld) && y > 0.02f)) {
        gSun.why[0].store(!colourOk ? 1.0f : (cosb < 0.995f ? 2.0f : 3.0f), std::memory_order_relaxed);
        gSun.why[1].store(cosb, std::memory_order_relaxed);
        gSun.why[2].store(y, std::memory_order_relaxed);
        for (int i = 0; i < 3; i++) gSun.why[3 + i].store(gShadowC[i], std::memory_order_relaxed);
        return D3D9Hooks::HookAction::Continue;
    }
    // The game sets this vector many times a frame, in passes whose heights differ a little (a paused lot: the same compass bearing at 52 and 65
    // degrees half a minute apart), so the last one set made the patches change length and place from one view to the next. Each variant is kept
    // with a count and the most frequent in the last few seconds is the sun; a tie keeps the one in use.
    const float inv = 1.0f / std::sqrt(l2);
    const float nx = x * inv, ny = y * inv, nz = z * inv;
    const uint64_t now = GetTickCount64();
    int hit = -1;
    for (int i = 0; i < gCandN;) {
        if (now - gCand[i].last > 4000) { gCand[i] = gCand[--gCandN]; if (gBest == gCandN) gBest = i; else if (gBest == i) gBest = -1; continue; }
        if (nx * gCand[i].d[0] + ny * gCand[i].d[1] + nz * gCand[i].d[2] > 0.9997f) hit = i;
        i++;
    }
    if (hit < 0 && gCandN < kCands) {
        hit = gCandN++;
        gCand[hit] = {{nx, ny, nz}, {gShadowC[0], gShadowC[1], gShadowC[2]}, 0, now};
    }
    if (hit >= 0) {
        gCand[hit].n++, gCand[hit].last = now;
        { // the variant follows the sun as it moves (within its 1.4 degrees), or the patches would move in steps of that size
            float* d = gCand[hit].d;
            for (int i = 0; i < 3; i++) d[i] += 0.1f * ((i == 0 ? nx : (i == 1 ? ny : nz)) - d[i]);
            const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dl > 0.5f) for (int i = 0; i < 3; i++) d[i] /= dl;
        }
        if (gBest < 0 || gBest >= gCandN || gCand[hit].n > gCand[gBest].n * 3 / 2 + 2) gBest = hit;
    }
    if (gBest >= 0 && gBest < gCandN) {
        gSun.dir[0].store(gCand[gBest].d[0], std::memory_order_relaxed);
        gSun.dir[1].store(gCand[gBest].d[1], std::memory_order_relaxed);
        gSun.dir[2].store(gCand[gBest].d[2], std::memory_order_relaxed);
        for (int i = 0; i < 3; i++) gSun.col[i].store(gCand[gBest].c[i], std::memory_order_relaxed);
        gSun.have.store(true, std::memory_order_relaxed);
        gSun.tick.store(now, std::memory_order_relaxed);
    }
    return D3D9Hooks::HookAction::Continue;
}

D3D9Hooks::HookAction OnVsConstants(D3D9Hooks::DeviceContext&, UINT start, const float* data, UINT count) {
    if (start >= 4 || !data) return D3D9Hooks::HookAction::Continue;
    for (UINT r = start; r < start + count && r < 4; r++)
        for (int k = 0; k < 4; k++) gVsC[r * 4 + k] = data[(r - start) * 4 + k];
    // the game's sun shadow matrix (TS3Rays: the first sane c0..c2 of the frame with c3.x == 0 and c3.w == 1): taken as the constants are set,
    // not at the receivers' draws, where c0..c3 hold another matrix
    if (gVsC[12] == 0.0f && gVsC[15] == 1.0f) {
        for (int i = 0; i < 12; i++)
            if (!(gVsC[i] > -1.0e6f && gVsC[i] < 1.0e6f)) return D3D9Hooks::HookAction::Continue; // (also rejects NaN)
        // a world-to-shadow-map matrix scales metres to 0..1 over the map (a row's length is 1 / the span: well under 1); the camera's
        // translation the game also sets with c3 = (0 0 0 1) has rows of length 1
        for (int r = 0; r < 3; r++) {
            const float len = std::sqrt(gVsC[r * 4] * gVsC[r * 4] + gVsC[r * 4 + 1] * gVsC[r * 4 + 1] + gVsC[r * 4 + 2] * gVsC[r * 4 + 2]);
            if (!(len > 1.0e-4f && len < 0.5f)) return D3D9Hooks::HookAction::Continue;
        }
        bool known = false;
        for (int c = 0; c < gSmatCN && !known; c++) {
            known = true;
            for (int i = 0; i < 12; i++)
                if (std::fabs(gSmatC[c][i] - gVsC[i]) > 1.0e-5f * std::fabs(gVsC[i]) + 1.0e-7f) known = false;
        }
        if (!known && gSmatCN < kSmatCands) {
            for (int i = 0; i < 12; i++) gSmatC[gSmatCN][i] = gVsC[i];
            gSmatCN++;
        }
        ObjectShadows::NoteGameMatrix(gVsC); // (the game's shadow pass draws with it: those draws are what the furniture map is made of)
        gGotSmat = true;
    }
    return D3D9Hooks::HookAction::Continue;
}

D3D9Hooks::HookAction OnSetTexture(D3D9Hooks::DeviceContext&, DWORD stage, IDirect3DBaseTexture9* tex) {
    if (stage != 5) return D3D9Hooks::HookAction::Continue;
    gShadowBound = false;
    if (!tex) return D3D9Hooks::HookAction::Continue;
    if (tex == gGameShadow) {
        gShadowBound = true;
    } else if (tex != gShadowChecked) {
        gShadowChecked = tex;
        if (tex->GetType() == D3DRTYPE_TEXTURE && tex != g.sunTex) {
            D3DSURFACE_DESC d{};
            if (SUCCEEDED(static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &d)) && (d.Usage & D3DUSAGE_DEPTHSTENCIL) && d.Width == d.Height && d.Width >= 2048) {
                gGameShadow = tex;
                gShadowBound = true;
                LOG_INFO(std::format("{} found the game's sun shadow map: {}x{}, format {}", kLogName, d.Width, d.Height, static_cast<int>(d.Format)));
            }
        }
    }
    return D3D9Hooks::HookAction::Continue;
}

std::string CandSummary() { // the variants in play for the log (the render thread)
    std::string t;
    for (int i = 0; i < gCandN; i++) t += std::format("{}({:.2f} {:.2f} {:.2f}) x{}", i == gBest ? "*" : "", gCand[i].d[0], gCand[i].d[1], gCand[i].d[2], gCand[i].n) + (i + 1 < gCandN ? ", " : "");
    return t.empty() ? std::string("none") : t;
}

template <typename T> bool Rd(uintptr_t a, T& v) {
    if (a < 0x10000) return false;
    __try {
        v = *reinterpret_cast<const T*>(a);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadSun(Sun& s) {
    const uintptr_t rootPtr = GameAddr::Get(GameAddr::Id::RootPtr);
    uintptr_t root = 0, mgr = 0, back = 0, check = 0;
    if (!rootPtr || !Rd(rootPtr, root) || !root || !Rd(root + 0x1C0, mgr) || !mgr) return false;
    if (!Rd(mgr + 0xD0, back) || back < 0x10000 + 0x210) return false;
    const uintptr_t sky = back - 0x210;
    if (!Rd(sky + 0x1F4, check) || check != mgr) return false;
    float d[4] = {}, c[4] = {};
    for (int i = 0; i < 4; i++)
        if (!Rd(sky + 0x6B0 + 4 * i, d[i]) || !Rd(sky + 0x800 + 4 * i, c[i])) return false;
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(len > 0.5f) || !std::isfinite(len)) return false;
    for (int i = 0; i < 3; i++) s.dir[i] = d[i] / len;
    for (int i = 0; i < 3; i++) s.skyCol[i] = c[i], s.shaderCol[i] = gSun.col[i].load(std::memory_order_relaxed);
    if (s.dir[1] < 0.0f) // the direction to the sun, whichever way the game stores it: up
        for (float& x : s.dir) x = -x;
    for (int i = 0; i < 3; i++) s.skyDir[i] = s.dir[i];
    { // the reference bearing for the shaders' sun, then the shaders' sun itself when it was set lately
        const float hl = std::sqrt(s.dir[0] * s.dir[0] + s.dir[2] * s.dir[2]);
        if (hl > 0.05f) {
            gSun.skyHoriz[0].store(s.dir[0] / hl, std::memory_order_relaxed);
            gSun.skyHoriz[1].store(s.dir[2] / hl, std::memory_order_relaxed);
        }
        if (GetTickCount64() - gSun.tick.load(std::memory_order_relaxed) < 3000) {
            s.fromGame = true;
            for (int i = 0; i < 3; i++) s.dir[i] = gSun.dir[i].load(std::memory_order_relaxed);
        }
    }
    // The patch colour follows the sun's height: deep orange near the horizon, a soft gold at mid height, near white high up. Neither
    // the sky object's colour nor the shaders' pixel c0 is a sun colour alone (a test lot: the sky's turned blue (0.76 0.73 1.00) by
    // 8:46, c0 had no blue at midday), so the colour is taken from the sun's elevation, which both sources agree on.
    {
        const float elev = std::asin(std::clamp(s.dir[1], 0.0f, 1.0f)) * 57.29578f;
        const float t = std::clamp((elev - 2.0f) / 58.0f, 0.0f, 1.0f);
        const float k = t * t * (3.0f - 2.0f * t);
        static const float low[3] = {1.0f, 0.45f, 0.18f}, high[3] = {1.0f, 0.88f, 0.72f};
        for (int i = 0; i < 3; i++) s.col[i] = low[i] + (high[i] - low[i]) * k;
        // The game tints its dusk (a test lot: sky colour (1.40 1.17 0.80) gold, then (0.55 0.16 0.27) pink) while its sun stays high. The sky's colour,
        // scaled to its largest channel, is followed as far as it is clearly warmer than neutral (red well above blue): a neutral midday sky and the blue
        // morning sky leave the height colour alone.
        const float mx = std::max({c[0], c[1], c[2]});
        if (std::isfinite(mx) && mx > 0.05f) {
            float n[3];
            for (int i = 0; i < 3; i++) n[i] = std::clamp(c[i] / mx, 0.0f, 1.0f);
            const float warm = std::clamp((n[0] - n[2]) / 0.35f, 0.0f, 1.0f);
            const float w = warm * warm * (3.0f - 2.0f * warm);
            for (int i = 0; i < 3; i++) s.col[i] += (n[i] - s.col[i]) * w;
        }
    }
    {   // the light manager's night level moves in steps of 0.2 and snaps to full night, which cut the patch off at dusk;
        // the sky's own smooth night, mapped the same way, fades it out gradually
        float x = 0.0f;
        if (NightLevel::ReadSmoothNight(mgr, x)) s.night = NightLevel::SmoothLevel(x);
        else if (!NightLevel::Read(mgr, s.night)) s.night = 0.0f;
    }
    {   // the game switches to night within seconds and its sun never sinks, so the dusk is made from the clock: the patch
        // ramps down over the hours before the day's sunset and up after its sunrise (the ramp length is a guess to tune)
        constexpr float kRampHours = 1.25f;
        float r = 0, st = 0, h = 0;
        bool have = NightLevel::ReadSun(mgr, r, st, h) && std::isfinite(h);
        if (have && !(st > r)) NightLevel::KeptSunTimes(r, st); // (Build mode zeroes the sky's times; the kept season's, when there are any, are the day's)
        // Where the sky's times are zero offsets (no real clock times), the day's edges are learned from the game hour at which the night level
        // flips; before the first flip, a guess near what a test lot showed (night at about 17.75 h; the morning edge is unverified).
        static float learnedRise = -1.0f, learnedSet = -1.0f, prevNight = -1.0f;
        if (have && std::isfinite(h)) {
            if (prevNight >= 0.0f) {
                if (prevNight < 0.5f && s.night >= 0.5f && h > 12.0f) learnedSet = h, LOG_INFO(std::format("{} the night level turned on at hour {:.2f}", kLogName, h));
                if (prevNight >= 0.5f && s.night < 0.5f && h < 12.0f) learnedRise = h, LOG_INFO(std::format("{} the night level turned off at hour {:.2f}", kLogName, h));
            }
            prevNight = s.night;
            if (!(st > r)) {
                r = learnedRise >= 0.0f ? learnedRise : 6.0f;
                st = learnedSet >= 0.0f ? learnedSet : 17.75f;
            }
        }
        if (have && std::isfinite(r) && std::isfinite(st) && st > r) {
            s.rise = r; s.set = st; s.hour = h;
            const float edge = std::min(h - r, st - h);
            const float t = std::clamp(edge / kRampHours, 0.0f, 1.0f);
            s.clockFade = t * t * (3.0f - 2.0f * t);
        }
    }
    return true;
}

// ---- the camera ----
bool Invert(const float in[4][4], double out[4][4]) {
    double m[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) m[i][j] = in[i][j], m[i][j + 4] = i == j;
    for (int c = 0; c < 4; c++) {
        int best = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(m[r][c]) > std::fabs(m[best][c])) best = r;
        if (std::fabs(m[best][c]) < 1e-12) return false;
        for (int j = 0; j < 8; j++) std::swap(m[c][j], m[best][j]);
        const double dv = m[c][c];
        for (int j = 0; j < 8; j++) m[c][j] /= dv;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double k = m[r][c];
            for (int j = 0; j < 8; j++) m[r][j] -= k * m[c][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) out[i][j] = m[i][j + 4];
    return true;
}

// ---- state save and restore (only what the pass touches) ----
constexpr D3DRENDERSTATETYPE kRenderStates[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLEND,
                                                D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_BLENDFACTOR, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_CULLMODE,
                                                D3DRS_SCISSORTESTENABLE, D3DRS_FOGENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ZFUNC, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS};
constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_SRGBTEXTURE};
constexpr int kRS = static_cast<int>(sizeof(kRenderStates) / sizeof(kRenderStates[0]));
constexpr int kSS = static_cast<int>(sizeof(kSamplerStates) / sizeof(kSamplerStates[0]));

template <typename T> void SafeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

struct SavedState {
    IDirect3DSurface9 *rt0 = nullptr, *ds = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    DWORD fvf = 0;
    IDirect3DVertexBuffer9* stream0 = nullptr;
    UINT stream0Offset = 0, stream0Stride = 0;
    IDirect3DBaseTexture9 *tex0 = nullptr, *tex1 = nullptr, *tex2 = nullptr, *tex3 = nullptr, *tex4 = nullptr, *tex5 = nullptr;
    DWORD rs[kRS] = {};
    DWORD ss[kSS] = {};
    DWORD ss1[kSS] = {};
    DWORD ss2[kSS] = {};
    DWORD ss3[kSS] = {};
    DWORD ss4[kSS] = {};
    DWORD ss5[kSS] = {};
    float psConst[kConsts * 4] = {};
    D3DVIEWPORT9 viewport{};
    IDirect3DDevice9* capturedDevice = nullptr;
    SavedState() = default;
    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;
    ~SavedState() {
        if (capturedDevice) Restore(capturedDevice);
        else Release();
    }

    bool Capture(IDirect3DDevice9* dev) {
        D3D9Hooks::SettleDeferredShaders(dev);
        bool ok = SUCCEEDED(dev->GetRenderTarget(0, &rt0)) && rt0;
        const HRESULT depthResult = ExtraHooks::RawGetDepthStencilSurface(dev, &ds);
        ok &= SUCCEEDED(depthResult) || (depthResult == D3DERR_NOTFOUND && !ds);
        ok &= SUCCEEDED(dev->GetPixelShader(&ps));
        ok &= SUCCEEDED(dev->GetVertexShader(&vs));
        ok &= SUCCEEDED(dev->GetVertexDeclaration(&decl));
        ok &= SUCCEEDED(dev->GetFVF(&fvf));
        ExtraHooks::UseVertexInputSetLast(decl, fvf);
        ok &= SUCCEEDED(dev->GetStreamSource(0, &stream0, &stream0Offset, &stream0Stride));
        ok &= SUCCEEDED(dev->GetTexture(0, &tex0));
        ok &= SUCCEEDED(dev->GetTexture(1, &tex1));
        ok &= SUCCEEDED(dev->GetTexture(2, &tex2));
        ok &= SUCCEEDED(dev->GetTexture(3, &tex3));
        ok &= SUCCEEDED(dev->GetTexture(4, &tex4));
        ok &= SUCCEEDED(dev->GetTexture(5, &tex5));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(4, kSamplerStates[i], &ss4[i]));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(5, kSamplerStates[i], &ss5[i]));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(3, kSamplerStates[i], &ss3[i]));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(2, kSamplerStates[i], &ss2[i]));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(1, kSamplerStates[i], &ss1[i]));
        for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(0, kSamplerStates[i], &ss[i]));
        for (int i = 0; i < kRS; i++) ok &= SUCCEEDED(dev->GetRenderState(kRenderStates[i], &rs[i]));
        ok &= SUCCEEDED(dev->GetPixelShaderConstantF(0, psConst, kConsts));
        ok &= SUCCEEDED(dev->GetViewport(&viewport));
        if (!ok) {
            Release();
            return false;
        }
        capturedDevice = dev;
        return true;
    }

    void Restore(IDirect3DDevice9* dev) {
        capturedDevice = nullptr;
        dev->SetRenderTarget(0, rt0); // resets the viewport, so it goes first
        ExtraHooks::RawSetDepthStencilSurface(dev, ds);
        dev->SetTexture(0, tex0);
        dev->SetTexture(1, tex1);
        dev->SetTexture(2, tex2);
        dev->SetTexture(3, tex3);
        dev->SetTexture(4, tex4);
        dev->SetTexture(5, tex5);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(4, kSamplerStates[i], ss4[i]);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(5, kSamplerStates[i], ss5[i]);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(3, kSamplerStates[i], ss3[i]);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(2, kSamplerStates[i], ss2[i]);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(1, kSamplerStates[i], ss1[i]);
        for (int i = 0; i < kSS; i++) dev->SetSamplerState(0, kSamplerStates[i], ss[i]);
        for (int i = 0; i < kRS; i++) dev->SetRenderState(kRenderStates[i], rs[i]);
        dev->SetPixelShaderConstantF(0, psConst, kConsts);
        dev->SetPixelShader(ps);
        dev->SetVertexShader(vs);
        if (decl) dev->SetVertexDeclaration(decl);
        else dev->SetFVF(fvf);
        dev->SetStreamSource(0, stream0, stream0Offset, stream0Stride); // DrawPrimitiveUP clears stream 0
        dev->SetViewport(&viewport);
        Release();
    }

    void Release() {
        SafeRelease(rt0);
        SafeRelease(ds);
        SafeRelease(ps);
        SafeRelease(vs);
        SafeRelease(decl);
        SafeRelease(stream0);
        SafeRelease(tex0);
        SafeRelease(tex1);
        SafeRelease(tex2);
        SafeRelease(tex3);
        SafeRelease(tex4);
        SafeRelease(tex5);
    }
};

struct QuadVertex {
    float x, y, z, rhw, u, v;
};

bool EnsureShader(IDirect3DDevice9* dev) {
    if (g.ps) return true;
    if (g.shaderFailed) return false;
    std::string msg;
    const auto r = ShaderCache::CreatePixelShader(dev, kPatchPsId, &g.ps, &msg);
    if (r != ShaderCache::Result::Ok || !g.ps) {
        g.shaderFailed = true;
        g.status = "The sun patch shader could not be made";
        LOG_WARNING(std::string(kLogName) + " " + g.status + (msg.empty() ? "" : ": " + msg));
        return false;
    }
    return true;
}


bool EnsureGodShader(IDirect3DDevice9* dev) {
    if (g.godPs) return true;
    if (g.godFailed) return false;
    std::string msg;
    const auto r = ShaderCache::CreatePixelShader(dev, kGodPsId, &g.godPs, &msg);
    if (r != ShaderCache::Result::Ok || !g.godPs) {
        g.godFailed = true;
        LOG_WARNING(std::string(kLogName) + " the light shafts' shader could not be made" + (msg.empty() ? "" : ": " + msg));
        return false;
    }
    return true;
}

bool EnsureSpeedShaders(IDirect3DDevice9* dev) {
    if (g.copyPs && g.upPs) return true;
    if (g.copyFailed) return false;
    std::string msg;
    const auto r1 = g.copyPs ? ShaderCache::Result::Ok : ShaderCache::CreatePixelShader(dev, kCopyPsId, &g.copyPs, &msg);
    const auto r2 = g.upPs ? ShaderCache::Result::Ok : ShaderCache::CreatePixelShader(dev, kUpPsId, &g.upPs, &msg);
    if (r1 != ShaderCache::Result::Ok || r2 != ShaderCache::Result::Ok || !g.copyPs || !g.upPs) {
        g.copyFailed = true;
        LOG_WARNING(std::string(kLogName) + " the speed path's shaders could not be made, the patches are drawn the plain way" + (msg.empty() ? "" : ": " + msg));
        return false;
    }
    return true;
}

// A picture to draw into, kept while its size and format stay the same
bool EnsureTarget(IDirect3DDevice9* dev, IDirect3DTexture9*& tex, IDirect3DSurface9*& surf, UINT w, UINT h, D3DFORMAT fmt) {
    if (tex && surf) {
        D3DSURFACE_DESC d{};
        if (SUCCEEDED(surf->GetDesc(&d)) && d.Width == w && d.Height == h && d.Format == fmt) return true;
    }
    SafeRelease(surf);
    SafeRelease(tex);
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &tex, nullptr)) || !tex) {
        tex = nullptr;
        return false;
    }
    if (FAILED(tex->GetSurfaceLevel(0, &surf)) || !surf) {
        SafeRelease(tex);
        return false;
    }
    return true;
}

bool EnsureFurnShader(IDirect3DDevice9* dev) {
    if (g.furnPs) return true;
    if (g.furnFailed) return false;
    std::string msg;
    if (ShaderCache::CreatePixelShader(dev, kFurnPsId, &g.furnPs, &msg) != ShaderCache::Result::Ok || !g.furnPs) {
        g.furnFailed = true;
        LOG_WARNING(std::string(kLogName) + " the furniture pass's shader could not be made, furniture does not shade the patches" + (msg.empty() ? "" : ": " + msg));
        return false;
    }
    return true;
}

void ReleaseSpeedTargets() {
    SafeRelease(g.furnSurf);
    SafeRelease(g.furnTex);
    SafeRelease(g.patchSurf);
    SafeRelease(g.patchTex);
    SafeRelease(g.shaftSurf);
    SafeRelease(g.shaftTex);
}

// Which side of each row the room is on, from the lot's roofed tiles: a point 0.6 m to one side under a roof and the other not. 0 when the lot does not say
void ComputeInside(const RtLampProxy::Lot& lot) {
    for (int i = 0; i < g.rowCount && i < SunWindows::kMaxRows; i++) {
        g.inSide[i] = 0.0f;
        const SunWindows::Row& r = g.mergedRows[i];
        float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(nl > 1e-6f)) continue;
        for (float& x : n) x /= nl;
        float pa[3], pb[3], la[3], lb[3];
        for (int k = 0; k < 3; k++) {
            const float c = r.a[k] + 0.5f * (r.u[k] + r.v[k]);
            pa[k] = c + 0.6f * n[k], pb[k] = c - 0.6f * n[k];
        }
        RtLampProxy::ToLot(lot, pa, la);
        RtLampProxy::ToLot(lot, pb, lb);
        for (const RtLampProxy::Story& st : lot.stories) {
            const bool ra = RtLampProxy::RoofedRoomAt(lot, st.story, la) > 0, rb = RtLampProxy::RoofedRoomAt(lot, st.story, lb) > 0;
            if (ra != rb) {
                g.inSide[i] = ra ? 1.0f : -1.0f;
                break;
            }
        }
    }
}

// Lamps that are on, indoors, near each opening: which windows have a lit room behind them and on which side (the side the lamp is on). The lot's
// registered lights are the mod's own snapshot (OutdoorDelta::LotLamps) and OwnLotLaw gives a lamp's position and its colour, 0 while it is off.
constexpr float kLampReach = 4.5f; // m: a lamp this close in front of a window lights the room it looks into (a lamp behind a wall can be taken for one)
void UpdateLitWindows() {
    const uint64_t now = GetTickCount64();
    if (now - g.litTick > 500) {
        g.litTick = now;
        g.litLamps.clear();
        std::vector<OutdoorDelta::LotLamp> lamps;
        OutdoorDelta::LotLamps(lamps);
        for (const OutdoorDelta::LotLamp& L : lamps) {
            if (L.homeOutdoor) continue;
            GpuLampLaw::Lamp law;
            if (!RtOutdoorLamps::OwnLotLaw(L.light, law)) continue;
            const float m = std::max({law.colour[0], law.colour[1], law.colour[2]});
            if (!(m > 0.02f) || !(law.W > 0.0f)) continue;
            g.litLamps.push_back({law.pos[0], law.pos[1], law.pos[2], law.colour[0] / m, law.colour[1] / m, law.colour[2] / m});
        }
        if (static_cast<int>(g.litLamps.size()) != g.litCount) {
            g.litCount = static_cast<int>(g.litLamps.size());
            LOG_INFO(std::format("{} {} lit indoor lamps of {} registered", kLogName, g.litCount, lamps.size()));
        }
    }
    for (int i = 0; i < g.rowCount && i < SunWindows::kMaxRows; i++) {
        g.winLit[i] = 0.0f, g.winSide[i] = 0.0f;
        const SunWindows::Row& r = g.rows[i];
        const float c[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
        float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], 0.0f, r.u[0] * r.v[1] - r.u[1] * r.v[0]}; // (horizontal: a window stands upright)
        const float nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
        if (!(nl > 1e-6f)) continue;
        n[0] /= nl, n[2] /= nl;
        float best = 0.0f, side = 0.0f, hue[3] = {0.0f, 0.0f, 0.0f}, wsum = 0.0f;
        for (const auto& l : g.litLamps) {
            const float d[3] = {l[0] - c[0], l[1] - c[1], l[2] - c[2]};
            const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist > kLampReach || std::fabs(d[1]) > 3.0f) continue;
            const float sd = d[0] * n[0] + d[2] * n[2];
            if (std::fabs(sd) < 0.25f) continue;
            const float w = 1.0f - dist / kLampReach;
            if (w > best) best = w, side = sd > 0.0f ? 1.0f : -1.0f;
        }
        for (const auto& l : g.litLamps) { // the colour: only the lamps on the room's side count
            const float d[3] = {l[0] - c[0], l[1] - c[1], l[2] - c[2]};
            const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist > kLampReach || std::fabs(d[1]) > 3.0f || (d[0] * n[0] + d[2] * n[2]) * side <= 0.25f) continue;
            const float w = 1.0f - dist / kLampReach;
            for (int k = 0; k < 3; k++) hue[k] += l[3 + k] * w;
            wsum += w;
        }
        g.winLit[i] = std::clamp(best * 1.8f, 0.0f, 1.0f);
        g.winSide[i] = side;
        for (int k = 0; k < 3; k++) g.winCol[i][k] = wsum > 0.0f ? hue[k] / wsum : 1.0f;
    }
}

// The screen box (pixels) of an opening's beam: its four corners, and the same swept along the sun for the reach. False when a corner is
// behind the camera (the box is then the whole screen).
bool BeamBox(const float vp[4][4], const SunWindows::Row& r, const float sun[3], float reach, float W, float H, float box[4]) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int c = 0; c < 8; c++) {
        const float fu = static_cast<float>(c & 1), fv = static_cast<float>((c >> 1) & 1), fs = (c & 4) ? reach : 0.0f;
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = r.a[k] + fu * r.u[k] + fv * r.v[k] - fs * sun[k]; // (into the room: away from the sun)
        float q[4];
        for (int i = 0; i < 4; i++) q[i] = vp[i][0] * p[0] + vp[i][1] * p[1] + vp[i][2] * p[2] + vp[i][3];
        if (!(q[3] > 0.05f)) return false;
        const float px = (q[0] / q[3] * 0.5f + 0.5f) * W, py = (0.5f - q[1] / q[3] * 0.5f) * H;
        x0 = std::min(x0, px), x1 = std::max(x1, px), y0 = std::min(y0, py), y1 = std::max(y1, py);
    }
    box[0] = std::clamp(x0 - 6.0f, 0.0f, W), box[1] = std::clamp(y0 - 6.0f, 0.0f, H), box[2] = std::clamp(x1 + 6.0f, 0.0f, W), box[3] = std::clamp(y1 + 6.0f, 0.0f, H);
    return box[2] > box[0] + 1.0f && box[3] > box[1] + 1.0f;
}

// ---- the sun's view of the lot ----
void ReleaseSunMap() {
    SafeRelease(g.sunDepth);
    SafeRelease(g.sunDummy);
    SafeRelease(g.sunTex);
    SafeRelease(g.barsTex);
    g.barsSig = ~0ull;
    g.meshGen = 0;
    g.meshOk = false;
    g.mapDir[0] = g.mapDir[1] = g.mapDir[2] = 0.0f;
    g.frame = SunMap::Frame{};
}

bool EnsureSunTargets(IDirect3DDevice9* dev) {
    if (g.sunDepth && g.sunDummy) return true;
    if (g.mapFailed) return false;
    ReleaseSunMap();
    constexpr D3DFORMAT kIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    const bool ok = SUCCEEDED(dev->CreateTexture(kSunMapSize, kSunMapSize, 1, D3DUSAGE_DEPTHSTENCIL, kIntz, D3DPOOL_DEFAULT, &g.sunTex, nullptr)) && g.sunTex &&
                    SUCCEEDED(g.sunTex->GetSurfaceLevel(0, &g.sunDepth)) && g.sunDepth &&
                    SUCCEEDED(dev->CreateRenderTarget(kSunMapSize, kSunMapSize, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g.sunDummy, nullptr)) && g.sunDummy;
    if (!ok) {
        ReleaseSunMap();
        g.mapFailed = true;
        LOG_WARNING(std::string(kLogName) + " The sun-view depth map could not be made: patches will not be blocked by walls");
        return false;
    }
    return true;
}

// The lot's triangles in world space; false when the lot has none or its matrix is not rigid
void RefreshMesh(const RtLampProxy::Lot& lot, uint32_t gen) {
    if (g.meshGen == gen) return;
    g.meshGen = gen;
    g.meshOk = false;
    g.worldVerts.clear();
    g.mapDir[0] = g.mapDir[1] = g.mapDir[2] = 0.0f; // refit and redraw
    if (!SunWindows::RigidLot(lot)) return;
    RtLampProxy::Mesh mesh;
    RtLampProxy::Build(lot, mesh, false);
    g.worldVerts.reserve(mesh.tris.size() * 9);
    for (const auto& t : mesh.tris)
        for (int v = 0; v < 3; v++) {
            float w[3];
            SunWindows::LotToWorld(lot, t.v[v], w, false);
            g.worldVerts.insert(g.worldVerts.end(), w, w + 3);
        }
    g.meshOk = !g.worldVerts.empty();
    LOG_INFO(std::format("{} {} occluder triangles read for the sun's view (lot generation {})", kLogName, mesh.tris.size(), gen));
}

struct MapVertex {
    float x, y, z, rhw;
};

// Draws the depth from the sun when the sun has moved or the lot changed. Leaves render target, depth and states for the caller to set again.
void RenderSunMap(IDirect3DDevice9* dev, const Sun& sun) {
    if (!g.meshOk || !g.p.blockByWalls || !EnsureSunTargets(dev)) return;
    const float dx = sun.dir[0] - g.mapDir[0], dy = sun.dir[1] - g.mapDir[1], dz = sun.dir[2] - g.mapDir[2];
    if (g.frame.valid && dx * dx + dy * dy + dz * dz < 2.5e-7f) return;
    if (!SunMap::Fit(g.worldVerts.data(), g.worldVerts.size() / 3, sun.dir, 0.5f, g.frame)) {
        g.frame = SunMap::Frame{};
        return;
    }
    for (int k = 0; k < 3; k++) g.mapDir[k] = sun.dir[k];
    const size_t n = g.worldVerts.size() / 3;
    std::vector<MapVertex> mv(n);
    for (size_t i = 0; i < n; i++) {
        float u, v, z;
        SunMap::Apply(g.frame, &g.worldVerts[3 * i], u, v, z);
        mv[i] = {u * kSunMapSize - 0.5f, v * kSunMapSize - 0.5f, std::clamp(z, 0.0f, 1.0f), 1.0f};
    }
    DepthShare::SetInternalPass(true);
    dev->SetRenderTarget(0, g.sunDummy); // resets the viewport, so it goes first
    ExtraHooks::RawSetDepthStencilSurface(dev, g.sunDepth);
    const D3DVIEWPORT9 vpMap = {0, 0, kSunMapSize, kSunMapSize, 0.0f, 1.0f};
    dev->SetViewport(&vpMap);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
    dev->SetPixelShader(nullptr);
    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_DEPTHBIAS, 0);
    dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    const size_t tris = n / 3, chunk = 20000;
    for (size_t t0 = 0; t0 < tris; t0 += chunk) {
        const size_t cnt = std::min(chunk, tris - t0);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(cnt), &mv[t0 * 3], sizeof(MapVertex));
    }
    DepthShare::SetInternalPass(false);
}

void OnPreReset(IDirect3DDevice9*) { ReleaseSunMap(); ReleaseSpeedTargets(); g.mapFailed = false; gGameShadow = nullptr; gShadowChecked = nullptr; gShadowBound = false; gGotSmat = false; gSmatCN = 0; gHaveGood = false; ObjectShadows::Release(); }

// Whether p lies inside the row's rectangle (a margin wider) and near its plane
bool InRow(const SunWindows::Row& r, const float p[3], float margin) {
    const float uu = r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2], vv = r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2];
    if (!(uu > 1e-6f) || !(vv > 1e-6f)) return false;
    const float q[3] = {p[0] - r.a[0], p[1] - r.a[1], p[2] - r.a[2]};
    const float wu = std::sqrt(uu), hv = std::sqrt(vv);
    const float su = (q[0] * r.u[0] + q[1] * r.u[1] + q[2] * r.u[2]) / wu, sv = (q[0] * r.v[0] + q[1] * r.v[1] + q[2] * r.v[2]) / hv;
    const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f)) return false;
    const float dist = std::fabs(q[0] * n[0] + q[1] * n[1] + q[2] * n[2]) / nl;
    return su >= -margin && su <= wu + margin && sv >= -margin && sv <= hv + margin && dist < 0.5f;
}

// The rows the shader draws: the windows the game's draws gave (their glass and real bars) first, then every lot row no such window
// covers, which is a plain patch
void MergeRows(bool panes) {
    const SunWindows::Row* lot = panes ? g.panesRows : g.edgeRows;
    const int lotN = std::min(panes ? g.paneCount : g.edgeCount, SunWindows::kMaxRows);
    const auto& wins = WindowBars::Windows();
    int n = 0;
    const ULONGLONG nowMs = GetTickCount64();
    // only kShaderRows openings fit: the windows drawn lately (the floors and walls in view) take the places first, the rest of the known windows follow
    // and among those the nearest to the camera first (a house shows more than 40 windows from far out: the oldest in the list must not win)
    std::vector<size_t> order(wins.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    {
        auto key = [&](size_t w) {
            const float cx = wins[w].a[0] + 0.5f * (wins[w].u[0] + wins[w].v[0]) - g.camPos[0], cy = wins[w].a[1] + 0.5f * (wins[w].u[1] + wins[w].v[1]) - g.camPos[1],
                        cz = wins[w].a[2] + 0.5f * (wins[w].u[2] + wins[w].v[2]) - g.camPos[2];
            return (nowMs - wins[w].seen <= 4000 ? 0.0f : 1.0e7f) + (g.camKnown ? cx * cx + cy * cy + cz * cz : static_cast<float>(w));
        };
        std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return key(x) < key(y); });
    }
    for (size_t oi = 0; oi < order.size() && n < kShaderRows; oi++) {
        const size_t w = order[oi];
        // a bare frame (no bars in its mesh) over a window whose own mesh has bars is left out: both would add their light and fill the bars in
        {
            SunWindows::Row rw;
            for (int k = 0; k < 3; k++) rw.a[k] = wins[w].a[k], rw.u[k] = wins[w].u[k], rw.v[k] = wins[w].v[k];
            const float ow = WindowBars::MeshOf(wins[w]).openShare;
            bool bare = false;
            for (size_t v = 0; v < wins.size() && !bare; v++) {
                if (v == w) continue;
                const float ov = WindowBars::MeshOf(wins[v]).openShare;
                const float cv[3] = {wins[v].a[0] + 0.5f * (wins[v].u[0] + wins[v].v[0]), wins[v].a[1] + 0.5f * (wins[v].u[1] + wins[v].v[1]), wins[v].a[2] + 0.5f * (wins[v].u[2] + wins[v].v[2])};
                bare = ov < ow - 0.02f && InRow(rw, cv, 0.1f);
            }
            // the same window read again a little apart (it is drawn many times, each read lands a few centimetres off, and the game draws it as a coarse or a
            // fine model by the camera's distance) would draw its patch twice: the read from the finest model stands (the earlier one when equal), the copies are left out
            const float cw[3] = {rw.a[0] + 0.5f * (rw.u[0] + rw.v[0]), rw.a[1] + 0.5f * (rw.u[1] + rw.v[1]), rw.a[2] + 0.5f * (rw.u[2] + rw.v[2])};
            const UINT pw = WindowBars::MeshPrims(wins[w]);
            const bool recentW = nowMs - wins[w].seen <= 4000;
            for (size_t v = 0; v < wins.size() && !bare; v++) {
                if (v == w) continue;
                const UINT pv = WindowBars::MeshPrims(wins[v]);
                SunWindows::Row rv;
                for (int k = 0; k < 3; k++) rv.a[k] = wins[v].a[k], rv.u[k] = wins[v].u[k], rv.v[k] = wins[v].v[k];
                const float cv[3] = {rv.a[0] + 0.5f * (rv.u[0] + rv.v[0]), rv.a[1] + 0.5f * (rv.u[1] + rv.v[1]), rv.a[2] + 0.5f * (rv.u[2] + rv.v[2])};
                const float dx = cv[0] - cw[0], dy = cv[1] - cw[1], dz = cv[2] - cw[2];
                if (!(dx * dx + dy * dy + dz * dz < 0.35f * 0.35f && InRow(rv, cw, 0.15f) && InRow(rw, cv, 0.15f))) continue;
                const bool recentV = nowMs - wins[v].seen <= 4000;
                // a copy drawn lately stands over one that is not (the finer model may be out of view and cut off by the 40 places, which would leave the window out)
                if (recentW != recentV) bare = !recentW;
                else bare = pv > pw || (pv == pw && v < w);
            }
            if (bare) continue;
        }
        for (int k = 0; k < 3; k++) g.mergedRows[n].a[k] = wins[w].a[k], g.mergedRows[n].u[k] = wins[w].u[k], g.mergedRows[n].v[k] = wins[w].v[k];
        g.mergedWin[n] = static_cast<int>(w);
        g.mergedDoor[n] = static_cast<size_t>(-1);
        n++;
    }
    // glass doors (read from their draws, a plain patch each) unless a window's row is already there
    for (const WindowBars::Plate& d : WindowBars::Doors()) {
        if (n >= kShaderRows) break;
        SunWindows::Row row;
        for (int k = 0; k < 3; k++) row.a[k] = d.a[k], row.u[k] = d.u[k], row.v[k] = d.v[k];
        const float dc[3] = {row.a[0] + 0.5f * (row.u[0] + row.v[0]), row.a[1] + 0.5f * (row.u[1] + row.v[1]), row.a[2] + 0.5f * (row.u[2] + row.v[2])};
        bool covered = false;
        for (int w = 0; w < n && !covered; w++) {
            const SunWindows::Row& wr = g.mergedRows[w];
            const float wc[3] = {wr.a[0] + 0.5f * (wr.u[0] + wr.v[0]), wr.a[1] + 0.5f * (wr.u[1] + wr.v[1]), wr.a[2] + 0.5f * (wr.u[2] + wr.v[2])};
            covered = InRow(wr, dc, 0.3f) || InRow(row, wc, 0.3f);
        }
        if (covered) continue;
        g.mergedRows[n] = row;
        g.mergedWin[n] = -1;
        g.mergedDoor[n] = d.mesh;
        n++;
    }
    const int windowRows = n;
    for (int i = 0; i < lotN && n < kShaderRows; i++) {
        const SunWindows::Row& r = lot[i];
        const float c[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
        bool covered = false;
        for (int w = 0; w < windowRows && !covered; w++) {
            const SunWindows::Row& wr = g.mergedRows[w];
            const float wc[3] = {wr.a[0] + 0.5f * (wr.u[0] + wr.v[0]), wr.a[1] + 0.5f * (wr.u[1] + wr.v[1]), wr.a[2] + 0.5f * (wr.u[2] + wr.v[2])};
            covered = InRow(wr, c, 0.5f) || InRow(r, wc, 0.5f);
        }
        if (covered) continue;
        g.mergedRows[n] = r;
        g.mergedWin[n] = -1;
        g.mergedDoor[n] = static_cast<size_t>(-1);
        n++;
    }
    g.rows = g.mergedRows;
    g.rowCount = n;
}

// The bars' pictures of the rows in use, one slot each in one texture; rewritten when the set of windows changes
constexpr int kSlotsX = 8, kSlotsY = 5; // kShaderRows slots
void UpdateBars(IDirect3DDevice9* dev) {
    uint64_t sig = 1469598103934665603ull;
    for (int i = 0; i < g.rowCount; i++) {
        const uint64_t id = g.mergedWin[i] < 0 ? 0 : static_cast<uint64_t>(WindowBars::Windows()[g.mergedWin[i]].mesh) + 1;
        sig = (sig ^ id) * 1099511628211ull;
        sig = (sig ^ static_cast<uint64_t>(g.mergedDoor[i] + 1)) * 1099511628211ull;
    }
    sig = (sig ^ WindowBars::BlindsVersion()) * 1099511628211ull;
    sig = (sig ^ static_cast<uint64_t>(g.rowCount)) * 1099511628211ull;
    if (g.barsTex && sig == g.barsSig) return;
    constexpr UINT kAtlasW = WindowMask::kW * kSlotsX, kAtlasH = WindowMask::kH * kSlotsY;
    if (!g.barsTex && (FAILED(dev->CreateTexture(kAtlasW, kAtlasH, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.barsTex, nullptr)) || !g.barsTex)) {
        g.barsTex = nullptr;
        g.barsSig = sig; // (not tried again until the windows change: the patches stay plain)
        return;
    }
    D3DLOCKED_RECT lr{};
    if (FAILED(g.barsTex->LockRect(0, &lr, nullptr, D3DLOCK_DISCARD)) || !lr.pBits) return;
    for (UINT y = 0; y < kAtlasH; y++) std::memset(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch, 0, kAtlasW * 4); // G 0: no picture
    for (int i = 0; i < g.rowCount && i < kSlotsX * kSlotsY; i++) {
        // the picture of the row: the window's bars (or all open), less the part a blind covers (TS3Rays: a blind stops the sun)
        std::vector<uint8_t> pic(static_cast<size_t>(WindowMask::kW) * WindowMask::kH, 255);
        bool has = false;
        if (g.mergedWin[i] >= 0) {
            const WindowMask::Result& m = WindowBars::MeshOf(WindowBars::Windows()[g.mergedWin[i]]);
            std::copy(m.bars.begin(), m.bars.end(), pic.begin());
            has = true;
        } else if (const WindowMask::Result* dr = WindowBars::MeshAt(g.mergedDoor[i])) { // a glass door: its glass area, the panes in it
            std::copy(dr->bars.begin(), dr->bars.end(), pic.begin());
            has = true;
        }
        const SunWindows::Row& rw = g.mergedRows[i];
        const float lu2 = std::max(rw.u[0] * rw.u[0] + rw.u[1] * rw.u[1] + rw.u[2] * rw.u[2], 1e-6f), lv2 = std::max(rw.v[0] * rw.v[0] + rw.v[1] * rw.v[1] + rw.v[2] * rw.v[2], 1e-6f);
        float nrm[3] = {rw.u[1] * rw.v[2] - rw.u[2] * rw.v[1], rw.u[2] * rw.v[0] - rw.u[0] * rw.v[2], rw.u[0] * rw.v[1] - rw.u[1] * rw.v[0]};
        const float nl = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
        if (nl > 1e-6f) {
            for (const WindowBars::Plate& bl : WindowBars::Blinds()) {
                const float bc[3] = {bl.a[0] + 0.5f * (bl.u[0] + bl.v[0]), bl.a[1] + 0.5f * (bl.u[1] + bl.v[1]), bl.a[2] + 0.5f * (bl.u[2] + bl.v[2])};
                const float rel[3] = {bc[0] - rw.a[0], bc[1] - rw.a[1], bc[2] - rw.a[2]};
                if (std::fabs(rel[0] * nrm[0] + rel[1] * nrm[1] + rel[2] * nrm[2]) / nl > 0.6f) continue; // (not at this window)
                float s0 = 1e9f, s1 = -1e9f, t0 = 1e9f, t1 = -1e9f;
                for (int cnr = 0; cnr < 4; cnr++) {
                    float pt[3];
                    for (int k = 0; k < 3; k++) pt[k] = bl.a[k] - rw.a[k] + ((cnr & 1) ? bl.u[k] : 0.0f) + ((cnr & 2) ? bl.v[k] : 0.0f);
                    const float ss = (pt[0] * rw.u[0] + pt[1] * rw.u[1] + pt[2] * rw.u[2]) / lu2, tt = (pt[0] * rw.v[0] + pt[1] * rw.v[1] + pt[2] * rw.v[2]) / lv2;
                    s0 = std::min(s0, ss), s1 = std::max(s1, ss), t0 = std::min(t0, tt), t1 = std::max(t1, tt);
                }
                const float sc = 0.5f * (s0 + s1), tc = 0.5f * (t0 + t1);
                if (sc < -0.15f || sc > 1.15f || tc < -0.15f || tc > 1.15f) continue;
                const int x0 = std::clamp(static_cast<int>(std::floor(s0 * WindowMask::kW)), 0, WindowMask::kW), x1 = std::clamp(static_cast<int>(std::ceil(s1 * WindowMask::kW)), 0, WindowMask::kW);
                const int y0 = std::clamp(static_cast<int>(std::floor(t0 * WindowMask::kH)), 0, WindowMask::kH), y1 = std::clamp(static_cast<int>(std::ceil(t1 * WindowMask::kH)), 0, WindowMask::kH);
                for (int y = y0; y < y1; y++)
                    for (int x = x0; x < x1; x++) pic[static_cast<size_t>(y) * WindowMask::kW + x] = 0;
                has = true;
            }
        }
        if (!has) continue;
        size_t openCnt = 0;
        for (const uint8_t v : pic) openCnt += v > 127 ? 1u : 0u;
        const uint32_t openB = static_cast<uint32_t>(255.0f * static_cast<float>(openCnt) / static_cast<float>(pic.size()) + 0.5f); // (B: the share of the opening that is open glass, for the glow)
        const int sx = (i % kSlotsX) * WindowMask::kW, sy = (i / kSlotsX) * WindowMask::kH;
        for (int j = 0; j < WindowMask::kH; j++) {
            uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(sy + j) * lr.Pitch) + sx;
            for (int x = 0; x < WindowMask::kW; x++) row[x] = 0xFF000000u | (static_cast<uint32_t>(pic[static_cast<size_t>(j) * WindowMask::kW + x]) << 16) | 0x0000FF00u | openB;
        }
    }
    g.barsTex->UnlockRect(0);
    g.barsSig = sig;
}

void RefreshOpenings() {
    uint32_t gen = 0;
    const auto lot = RtOutdoorLamps::ProxyLot(gen);
    if (!lot) {
        g.rowCount = 0;
        g.rows = nullptr;
        g.lotGen = 0;
        g.meshGen = 0;
        g.meshOk = false;
        return;
    }
    RefreshMesh(*lot, gen);
    const bool newLot = gen != g.lotGen;
    const ULONGLONG now = GetTickCount64();
    const bool retry = !newLot && g.paneCount == 0 && g.paneRetries < 40 && now >= g.paneRetryAt;
    if (newLot || retry) {
        if (newLot) {
            g.paneRetries = 0;
        }
        if (retry) g.paneRetries++;
        g.paneRetryAt = now + 3000;
        g.lotGen = gen;
        g.paneCount = SunWindows::BuildPanes(*lot, g.panesRows, SunWindows::kMaxRows);
        if (newLot) g.edgeCount = SunWindows::Build(*lot, g.edgeRows, SunWindows::kMaxRows);
        if (newLot) {
            // the windows the draws gave: the ones this lot still has keep their bars (a window on a hidden storey is not drawn to be read again), the others are dropped
            const SunWindows::Row* rows = g.paneCount > 0 ? g.panesRows : g.edgeRows;
            const int rowN = g.paneCount > 0 ? g.paneCount : g.edgeCount;
            WindowBars::KeepWindows([&](const WindowBars::Window& w) {
                const float c[3] = {w.a[0] + 0.5f * (w.u[0] + w.v[0]), w.a[1] + 0.5f * (w.u[1] + w.v[1]), w.a[2] + 0.5f * (w.u[2] + w.v[2])};
                for (int i = 0; i < rowN; i++)
                    if (InRow(rows[i], c, 0.5f)) return true;
                return false;
            });
        }
        if (newLot)
            LOG_INFO(std::format("{} {} glass panes and {} wall openings read (lot generation {}; the lot lists {} glass panes, {})", kLogName, g.paneCount, g.edgeCount, gen,
                                 lot->panes.size(), SunWindows::RigidLot(*lot) ? "rigid" : "not rigid, so no panes are used"));
        else if (g.paneCount > 0)
            LOG_INFO(std::format("{} {} glass panes found on try {} (lot generation {})", kLogName, g.paneCount, g.paneRetries, gen));
        for (int i = 0; i < g.paneCount && i < 40; i++) {
            const auto& r = g.panesRows[i];
            LOG_INFO(std::format("{} pane {} centre ({:.2f} {:.2f} {:.2f}) u ({:.2f} {:.2f} {:.2f}) v ({:.2f} {:.2f} {:.2f})", kLogName, i, r.a[0] + 0.5f * (r.u[0] + r.v[0]),
                                 r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2]), r.u[0], r.u[1], r.u[2], r.v[0], r.v[1], r.v[2]));
        }
    }
    // the glass panes when asked and the lot has some; the wall openings otherwise
    MergeRows(g.p.source == 0 && g.paneCount > 0);
    ComputeInside(*lot);
}

void SunRaysEffect(IDirect3DDevice9* dev) {
    LevelLightShare::SetWindowGlow(g.p.windowGlow); // (a changed value reaches a room at its next solve)
    if (g.p.intensity <= 0.0f || !WorldSession::InWorld()) return;
    IDirect3DTexture9* depth = DepthShare::Texture();
    if (!depth) return;
    IDirect3DSurface9* ds = nullptr;
    ExtraHooks::RawGetDepthStencilSurface(dev, &ds);
    const bool sceneDepth = ds && ds == DepthShare::Surface();
    if (ds) ds->Release();
    if (!sceneDepth) return; // the scene depth must be the one bound now (not a reflection or UI pass)

    RefreshOpenings();
    if (g.rowCount <= 0) {
        g.status = "Waiting for the lot's windows";
        return;
    }
    Sun sun;
    if (!ReadSun(sun)) {
        g.status = "The sky could not be read";
        return;
    }
    // The sun's height and the night level fade the patch in and out (the daylight probe's fields, unverified)
    const float up = std::clamp((sun.dir[1] - 0.02f) / 0.12f, 0.0f, 1.0f);
    float day = std::min(1.0f - std::clamp(sun.night, 0.0f, 1.0f), sun.clockFade);
    {   // the morning comes in over the same game hours as the evening goes out: the night level flips off within seconds, and the clock's
        // edge is a guess that can already be past, so the rise is limited per game hour (a load or a jump of the clock takes the value as it is)
        constexpr float kRiseHours = 1.25f;
        static float held = 1.0f, prevHour = -1.0f;
        const bool clockOk = sun.set > sun.rise && std::isfinite(sun.hour);
        if (clockOk) {
            const float dh = sun.hour - prevHour;
            if (prevHour < 0.0f || dh < 0.0f || dh > 0.5f || day <= held) held = day;
            else held = std::min(day, held + dh / kRiseHours);
            prevHour = sun.hour;
            day = held;
        } else {
            held = day;
            prevHour = -1.0f;
        }
    }
    const float fade =up * up * (3.0f - 2.0f * up) * day;
    g.status = fade > 0.0f ? "Active" : "Night: no sun";
    {   // a line each time the effect switches on or off, with what decided it (the sun's height, the night level, the fade)
        static bool wasOn = true;
        static uint64_t lastLog = 0;
        const uint64_t now = GetTickCount64();
        if ((fade > 0.0f) != wasOn && now - lastLog > 1000) {
            wasOn = fade > 0.0f;
            lastLog = now;
            LOG_INFO(std::format("{} {}: sun height {:.3f} ({}), night level {:.3f}, clock {:.2f} (rise {:.2f} set {:.2f}), fade {:.3f}", kLogName, wasOn ? "back on" : "off", sun.dir[1], sun.fromGame ? "the game's shaders" : "the sky object only", sun.night, sun.hour, sun.rise, sun.set, fade));
        }
    }
    // the moon: at night the game lights the world with it the way it does with the sun (its direction, a colour, its shadow map), so the same
    // patches are drawn with it, dim and cool, once the sun's are nearly gone
    float moonAmt = 0.0f;
    bool moonMode = false; // the moon's patches only (no sun): the direction is the sky object's, not the game's shaders'
    if (g.p.windowLight && !g.p.debug && day < 0.1f) {
        const float nd = std::clamp(1.0f - day / 0.1f, 0.0f, 1.0f);
        // the moon's place in the sky object's field: the game's own night light stands almost straight overhead all night (a fixed direction), which
        // would land every moon patch flat against its wall
        const float mup = std::clamp((sun.skyDir[1] - 0.02f) / 0.12f, 0.0f, 1.0f);
        moonAmt = nd * nd * (3.0f - 2.0f * nd) * mup * mup * (3.0f - 2.0f * mup) * std::clamp(g.p.moonlightIn, 0.0f, 1.0f);
        if (moonAmt > 0.0f && fade <= 0.0f) {
            for (int i = 0; i < 3; i++) sun.dir[i] = sun.skyDir[i];
            moonMode = true;
            static int moonLogged = 0;
            if (moonLogged < 6) {
                moonLogged++;
                LOG_INFO(std::format("{} moon patches: the sky object's direction ({:.3f} {:.3f} {:.3f}), the shaders' night light ({:.3f} {:.3f} {:.3f}), clock {:.2f}", kLogName, sun.skyDir[0], sun.skyDir[1], sun.skyDir[2], gSun.dir[0].load(std::memory_order_relaxed), gSun.dir[1].load(std::memory_order_relaxed), gSun.dir[2].load(std::memory_order_relaxed), sun.hour));
            }
        }
    }
    if (!moonMode && sun.dir[1] > 0.0f && g.p.patchLength > 0.0f) { // the sun's angle lowered by the Patch length setting: the beams run further before they land
        sun.dir[1] *= 1.0f - 0.7f * std::clamp(g.p.patchLength, 0.0f, 1.0f);
        const float sl = std::sqrt(sun.dir[0] * sun.dir[0] + sun.dir[1] * sun.dir[1] + sun.dir[2] * sun.dir[2]);
        for (int i = 0; i < 3; i++) sun.dir[i] /= sl;
    }
    float lampAmt = 0.0f; // a lit room's lamp light out of its windows: once the sun's patches are nearly gone
    if (g.p.lampLight && !g.p.debug && day < 0.25f) {
        const float nl = std::clamp(1.0f - day / 0.25f, 0.0f, 1.0f);
        lampAmt = nl * nl * (3.0f - 2.0f * nl) * std::clamp(g.p.lampLightStrength, 0.0f, 1.0f);
    }
    const bool lampOn = lampAmt > 0.0f;
    const bool patchesOn = fade > 0.0f || moonAmt > 0.0f;
    if (moonAmt > 0.0f) g.status = "Active";
    if (!patchesOn && !lampOn) return;
    if (moonAmt > 0.0f || lampOn) UpdateLitWindows();
    float vp[4][4];
    if (!PostScene::RecentCameraViewProj(vp)) return;
    // The camera must be the plain one: PostScene falls back to the water reflection's mirrored copy (vp[1][1] < 0) in a frame where it
    // found no plain one (seen once the game runs), and the patches then land in the wrong place or vanish. Keep the last plain one for a
    // couple of frames; with none, draw nothing.
    if (vp[1][1] >= 0.0f) {
        std::memcpy(g.goodVp, vp, sizeof vp);
        g.goodAge = 0;
        g.mirrorRefValid = false;
    } else {
        // Only the mirrored camera this frame. While it has not changed since the first such frame the real camera has not moved either,
        // so the last plain one still holds; once it changes, hold it for two frames at most, then draw nothing.
        if (!g.mirrorRefValid) {
            std::memcpy(g.mirrorRef, vp, sizeof vp);
            g.mirrorRefValid = true;
        }
        float diff = 0.0f;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) diff = std::max(diff, std::fabs(vp[i][j] - g.mirrorRef[i][j]));
        const bool still = diff < 1e-4f;
        if (g.goodAge < (still ? 1200 : 3)) {
            g.goodAge++;
            std::memcpy(vp, g.goodVp, sizeof vp);
        } else {
            const uint64_t t = GetTickCount64();
            if (t - g.lastMirrorLog > 10000) {
                g.lastMirrorLog = t;
                LOG_INFO(std::format("{} the plain camera was not found (only the water reflection's): no patch this frame", kLogName));
            }
            return;
        }
    }
    double inv[4][4];
    if (!Invert(vp, inv)) return;
    if (!EnsureShader(dev)) return;

    UpdateBars(dev);
    SavedState saved;
    if (!saved.Capture(dev)) return;
    D3DSURFACE_DESC bd{};
    saved.rt0->GetDesc(&bd);

    // the sun's view of the walls and roofs (drawn only when the sun or the lot changed), then back to the scene's target
    if (patchesOn) RenderSunMap(dev, sun);
    const bool haveMap = g.p.blockByWalls && g.meshOk && g.frame.valid && g.sunTex;
    dev->SetRenderTarget(0, saved.rt0);

    float c[kConsts * 4] = {};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) c[i * 4 + j] = static_cast<float>(inv[i][j]);
    for (int j = 0; j < 3; j++) c[16 + j] = sun.dir[j];
    c[19] = g.p.softEdge;
    const float k = g.p.intensity * fade;
    const float moonCol[3] = {0.42f, 0.58f, 1.0f}; // (the moon's light, cool; its brightness is the Moonlight patches slider)
    for (int j = 0; j < 3; j++) c[20 + j] = sun.col[j] * k + moonCol[j] * 0.45f * moonAmt;
    c[23] = static_cast<float>(g.rowCount);
    // the camera: the point that projects to clip (0, 0, 1, 0)
    double e[4];
    for (int i = 0; i < 4; i++) e[i] = inv[i][2];
    if (std::fabs(e[3]) > 1e-12)
        for (int j = 0; j < 3; j++) c[24 + j] = static_cast<float>(e[j] / e[3]);
    for (int j = 0; j < 3; j++) g.camPos[j] = c[24 + j];
    g.camKnown = std::fabs(e[3]) > 1e-12;
    c[27] = g.p.reach;
    {   // where the camera looks at the floor, for the next frame's map (TS3Rays: the ray through the screen centre meets the plane half a metre below the nearest window)
        const double ndc[2][4] = {{0, 0, 0, 1}, {0, 0, 1, 1}};
        double p3[2][3];
        for (int q = 0; q < 2; q++) {
            double w4[4];
            for (int i = 0; i < 4; i++) w4[i] = inv[i][0] * ndc[q][0] + inv[i][1] * ndc[q][1] + inv[i][2] * ndc[q][2] + inv[i][3] * ndc[q][3];
            for (int k = 0; k < 3; k++) p3[q][k] = std::fabs(w4[3]) > 1e-12 ? w4[k] / w4[3] : 0.0;
        }
        double dirv[3] = {p3[1][0] - p3[0][0], p3[1][1] - p3[0][1], p3[1][2] - p3[0][2]}, centre[3];
        const double floorY = g.rowCount > 0 ? g.rows[0].a[1] - 0.5 : p3[0][1] - 10.0;
        const double t = std::fabs(dirv[1]) > 1e-9 ? (floorY - p3[0][1]) / dirv[1] : 20.0;
        for (int k = 0; k < 3; k++) centre[k] = p3[0][k] + std::clamp(t, 0.0, 400.0) * dirv[k];
        ObjectShadows::SetInputs(sun.dir, centre);
    }
    c[171 * 4] = static_cast<float>(g.p.debug);
    // the rows that are glass doors, 20 bits to a number: a door's nearest roof points are its own hood and frame, a tall window's are the roof
    for (int i = 0; i < g.rowCount && i < 40; i++)
        if (g.mergedDoor[i] != static_cast<size_t>(-1)) c[171 * 4 + (i < 20 ? 1 : 2)] += static_cast<float>(1u << (i < 20 ? i : i - 20));
    c[172 * 4] = 1.0f / static_cast<float>(std::max<UINT>(bd.Width, 1));
    c[172 * 4 + 1] = 1.0f / static_cast<float>(std::max<UINT>(bd.Height, 1));
    c[172 * 4 + 2] = std::clamp(g.p.windowLightStretch, 1.0f, 4.0f);
    c[172 * 4 + 3] = moonMode ? 0.0f : std::clamp(g.p.windowLightWarmth, 0.0f, 1.0f); // (the moon's light stays cool)
    if (haveMap) {
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) c[(167 + r) * 4 + k] = g.frame.r[r][k];
        c[170 * 4] = SunMap::BiasOf(g.frame, 0.1f);
        c[170 * 4 + 1] = 1.0f / static_cast<float>(kSunMapSize);
        c[170 * 4 + 2] = 1.0f;
        // metres of depth one texel spans at a slope of 1: the map's widest span over its size (u and v share one scale up to the fit)
        const float du = 1.0f / std::max(std::sqrt(g.frame.r[0][0] * g.frame.r[0][0] + g.frame.r[0][1] * g.frame.r[0][1] + g.frame.r[0][2] * g.frame.r[0][2]), 1e-6f);
        const float dv = 1.0f / std::max(std::sqrt(g.frame.r[1][0] * g.frame.r[1][0] + g.frame.r[1][1] * g.frame.r[1][1] + g.frame.r[1][2] * g.frame.r[1][2]), 1e-6f);
        c[170 * 4 + 3] = SunMap::BiasOf(g.frame, std::max(du, dv) / static_cast<float>(kSunMapSize));
    }
    // the game's own sun shadow map for roofs and overhangs: only when its texture and matrix were both seen in this frame's draws
    // the matrix that puts the openings inside the game's shadow map (0..1 across and in depth); the game sets others for other views
    bool smatOk = false;
    if (g.p.blockByWalls && gGotSmat && g.rowCount > 0) {
        int bestN = 0, bestC = -1, bestScore = 0, alignedCands = 0;
        for (int c = 0; c < gSmatCN; c++) {
            int inside = 0;
            // the sun's own shadow map looks along the sun: its depth row points along the sun's direction; the game's other shadow views do not
            const float* dm = gSmatC[c];
            const float dl = std::sqrt(dm[8] * dm[8] + dm[9] * dm[9] + dm[10] * dm[10]);
            const bool aligned = dl > 1.0e-9f && std::fabs((dm[8] * sun.dir[0] + dm[9] * sun.dir[1] + dm[10] * sun.dir[2]) / dl) > 0.98f;
            alignedCands += aligned ? 1 : 0;
            for (int i = 0; i < g.rowCount; i++) {
                const SunWindows::Row& r = g.rows[i];
                const float p3[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
                const float* m = gSmatC[c];
                const float mu = m[0] * p3[0] + m[1] * p3[1] + m[2] * p3[2] + m[3], mv = m[4] * p3[0] + m[5] * p3[1] + m[6] * p3[2] + m[7], mz = m[8] * p3[0] + m[9] * p3[1] + m[10] * p3[2] + m[11];
                if (mu > 0.01f && mu < 0.99f && mv > 0.01f && mv < 0.99f && mz > 0.0f && mz < 1.0f) inside++;
            }
            const int score = inside + (aligned ? 100 : 0); // (one that looks along the sun beats any that does not; none does: the count alone)
            if (inside > 0 && score > bestScore) bestScore = score, bestN = inside, bestC = c;
        }
        static int lastBestN = -2, lastCands = -1, lastAligned = -1;
        if (bestN != lastBestN || gSmatCN != lastCands || alignedCands != lastAligned) {
            lastBestN = bestN, lastCands = gSmatCN, lastAligned = alignedCands;
            LOG_INFO(std::format("{} the game set {} shadow matrices this frame, {} looking along the sun; the best puts {} of {} openings inside its map{}", kLogName, gSmatCN, alignedCands, bestN, g.rowCount, bestN > 0 ? "" : " (the last good one is kept)"));
            for (int c = 0; c < gSmatCN; c++) { // each matrix: the metres its map spans across and in depth, whether it looks along the sun, how many openings fall inside, and which one is used
                const float* m = gSmatC[c];
                const float lu = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), lv = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]), ld = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
                int inside = 0;
                for (int i = 0; i < g.rowCount; i++) {
                    const SunWindows::Row& r = g.rows[i];
                    const float p3[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
                    const float mu = m[0] * p3[0] + m[1] * p3[1] + m[2] * p3[2] + m[3], mv = m[4] * p3[0] + m[5] * p3[1] + m[6] * p3[2] + m[7], mz = m[8] * p3[0] + m[9] * p3[1] + m[10] * p3[2] + m[11];
                    if (mu > 0.01f && mu < 0.99f && mv > 0.01f && mv < 0.99f && mz > 0.0f && mz < 1.0f) inside++;
                }
                const float al = ld > 1.0e-9f ? std::fabs((m[8] * sun.dir[0] + m[9] * sun.dir[1] + m[10] * sun.dir[2]) / ld) : 0.0f;
                LOG_INFO(std::format("{} shadow matrix {}{}: spans {:.1f} x {:.1f} m across and {:.1f} m deep, {:.3f} along the sun, {} openings inside", kLogName, c, c == bestC ? " (used)" : "", lu > 0.0f ? 1.0f / lu : 0.0f, lv > 0.0f ? 1.0f / lv : 0.0f, ld > 0.0f ? 1.0f / ld : 0.0f, al, inside));
            }
        }
        if (bestC >= 0) {
            for (int i = 0; i < 12; i++) gSmat[i] = gSmatGood[i] = gSmatC[bestC][i];
            gHaveGood = true;
            smatOk = true;
        } else if (gHaveGood) {
            for (int i = 0; i < 12; i++) gSmat[i] = gSmatGood[i];
            smatOk = true;
        }
    }
    const bool haveGame = g.p.blockByWalls && smatOk && gGameShadow; // (the texture was seen bound at this frame's draws; sampler 5 holds something else by now)
    if (haveGame) {
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) c[(173 + r) * 4 + k] = gSmat[r * 4 + k];
        static int matLogged = 0;
        if (matLogged < 3) {
            matLogged++;
            LOG_INFO(std::format("{} the game's sun shadow matrix: ({:.4f} {:.4f} {:.4f} {:.4f}) ({:.4f} {:.4f} {:.4f} {:.4f}) ({:.4f} {:.4f} {:.4f} {:.4f})", kLogName, gSmat[0], gSmat[1], gSmat[2], gSmat[3], gSmat[4], gSmat[5], gSmat[6], gSmat[7], gSmat[8], gSmat[9], gSmat[10], gSmat[11]));
        }
        if (matLogged < 4 && g.rowCount > 0) {
            // where the first openings and the camera land in the game's shadow map (0..1 inside it)
            for (int i = 0; i < std::min(g.rowCount, 3); i++) {
                const SunWindows::Row& r = g.rows[i];
                const float p3[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
                const float mu = gSmat[0] * p3[0] + gSmat[1] * p3[1] + gSmat[2] * p3[2] + gSmat[3], mv = gSmat[4] * p3[0] + gSmat[5] * p3[1] + gSmat[6] * p3[2] + gSmat[7];
                LOG_INFO(std::format("{} an opening at ({:.1f} {:.1f} {:.1f}) is at ({:.3f} {:.3f}) in the game's shadow map", kLogName, p3[0], p3[1], p3[2], mu, mv));
            }
            matLogged++;
        }
        c[176 * 4] = 0.0015f; // TS3Rays's ShadowBias
        c[176 * 4 + 1] = moonMode ? 0.0f : 1.0f; // (the game's shadow map is made for the sun, or the game's fixed night light: no roof check for the moon)
    }
    {
        static int lastHad = -1;
        if (lastHad != (haveGame ? 1 : 0)) {
            lastHad = haveGame ? 1 : 0;
            LOG_INFO(std::format("{} the game's sun shadow map for roofs and overhangs: {} (texture {}, matrix {}, bound {})", kLogName, haveGame ? "in use" : "not available this frame", gGameShadow ? "found" : "not found", gGotSmat ? "read" : "not read", gShadowBound ? "yes" : "no"));
        }
    }
    // furniture and Sims: their depth map from the sun and the mask of the Sims (ObjectShadows), made from this frame's draws
    const bool haveOwn = g.p.blockByWalls && ObjectShadows::MapReady();
    const bool haveSim = ObjectShadows::SimMaskReady();
    {   // for the log: why the furniture shadows may be missing (once a few seconds, and when it changes)
        static int logTick = 0;
        static int lastState = -1;
        const int st = (haveOwn ? 1 : 0) | (g.p.blockByWalls ? 2 : 0) | (ObjectShadows::s.haveInputs ? 4 : 0) | (ObjectShadows::s.resourcesOk ? 8 : 0) | (ObjectShadows::s.wanted ? 16 : 0);
        if (st != lastState || ++logTick >= 900) {
            logTick = 0;
            lastState = st;
            LOG_INFO(std::format("{} furniture shadows: used {}, walls block the sun {}, sun input {}, map made {}, asked for {}; objects drawn into the map {} (last frame {}), frames since the map {}", kLogName, haveOwn ? "yes" : "no", g.p.blockByWalls ? "on" : "off",
                ObjectShadows::s.haveInputs ? "yes" : "no", ObjectShadows::s.resourcesOk ? "yes" : "no", ObjectShadows::s.wanted ? "yes" : "no", ObjectShadows::s.mapDraws, ObjectShadows::s.lastDraws, ObjectShadows::s.frame - ObjectShadows::s.mapFrame));
        }
    }
    if (haveOwn) {
        const float* om = ObjectShadows::Matrix();
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++) c[(177 + r) * 4 + k] = om[r * 4 + k];
        c[180 * 4] = 1.0f;
        c[180 * 4 + 1] = 0.004f; // OwnBias, OwnNormOff, OwnPcf, as the TS3Rays.ini that worked sets them
        c[180 * 4 + 2] = 0.12f;
        c[180 * 4 + 3] = 0.0015f;
    }
    c[181 * 4] = 0.0f; // test: the Sims mask is not used, so every pixel takes the furniture check by its own surface
    c[181 * 4 + 1] = 0.965f; // ObjFlat
    c[181 * 4 + 2] = 0.012f; // OwnObjThr
    for (int i = 0; i < g.rowCount; i++) {
        const SunWindows::Packed pk = SunWindows::Pack(g.rows[i], sun.dir);
        std::memcpy(&c[(7 + i) * 4], pk.N, sizeof pk.N);
        if (g.p.debug == 4) // the opening's centre in place of its plane, for the column check
            for (int j = 0; j < 3; j++) c[(7 + i) * 4 + j] = g.rows[i].a[j] + 0.5f * (g.rows[i].u[j] + g.rows[i].v[j]);
        std::memcpy(&c[(47 + i) * 4], pk.U, sizeof pk.U);
        std::memcpy(&c[(87 + i) * 4], pk.V, sizeof pk.V);
        std::memcpy(&c[(127 + i) * 4], pk.X, sizeof pk.X);
        if (moonAmt > 0.0f && fade <= 0.0f && g.winLit[i] > 0.5f) c[(7 + i) * 4 + 3] = -1.0e6f; // (a lit room has no moonlight patch: this row's plane is far behind every pixel)
    }

    ExtraHooks::RawSetDepthStencilSurface(dev, nullptr); // the depth is sampled, so it must not be bound
    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRCBLEND, g.p.debug ? D3DBLEND_ONE : D3DBLEND_DESTCOLOR); // result = dst * patch + dst (debug: plain add)
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetTexture(0, depth);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, 0);
    dev->SetTexture(1, haveMap ? g.sunTex : nullptr);
    dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    dev->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(1, D3DSAMP_SRGBTEXTURE, 0);
    dev->SetTexture(2, g.barsTex);
    dev->SetSamplerState(2, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(2, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(2, D3DSAMP_SRGBTEXTURE, 0);
    dev->SetTexture(3, haveGame ? gGameShadow : nullptr);
    dev->SetSamplerState(3, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(3, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(3, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(3, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(3, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(3, D3DSAMP_SRGBTEXTURE, 0);
    for (int st = 4; st <= 5; st++) {
        dev->SetTexture(st, st == 4 ? (haveOwn ? ObjectShadows::MapTexture() : nullptr) : (haveSim ? ObjectShadows::SimTexture() : nullptr));
        dev->SetSamplerState(st, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(st, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(st, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(st, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(st, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(st, D3DSAMP_SRGBTEXTURE, 0);
    }
    dev->SetPixelShader(g.ps);
    dev->SetPixelShaderConstantF(0, c, kConsts);
    {   // the glow round the patches (Window light by day): its brightness and how far it spreads round a patch
        const float halo[4] = {(g.p.windowLight && !g.p.debug) ? 0.45f * std::clamp(g.p.windowLightStrength, 0.0f, 1.0f) : 0.0f, 0.4f + 3.6f * std::clamp(g.p.windowLightSoftness, 0.0f, 1.0f), -1.0f, 0.0f};
        dev->SetPixelShaderConstantF(189, halo, 1);
    }
    const D3DVIEWPORT9 vpFull = {0, 0, bd.Width, bd.Height, 0.0f, 1.0f};
    dev->SetViewport(&vpFull);
    const float x1 = static_cast<float>(bd.Width) - 0.5f, y1 = static_cast<float>(bd.Height) - 0.5f;
    const QuadVertex quad[4] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {x1, -0.5f, 0, 1, 1, 0}, {-0.5f, y1, 0, 1, 0, 1}, {x1, y1, 0, 1, 1, 1}};
    // furniture and plants: the camera's depth picture walked along each pixel's path to the sun, worked out into a picture of its own that the patch shader reads once (sampler 6)
    bool furnOn = false;
    dev->SetTexture(6, nullptr); // (the picture is not read while it is drawn)
    if (patchesOn && ObjectShadows::s.wanted && !moonMode && EnsureFurnShader(dev) && EnsureTarget(dev, g.furnTex, g.furnSurf, (bd.Width + 1) / 2, (bd.Height + 1) / 2, D3DFMT_A8R8G8B8)) { // (half the size: it is read smoothly)
        const float fw = static_cast<float>((bd.Width + 1) / 2), fh = static_cast<float>((bd.Height + 1) / 2);
        const QuadVertex fq[4] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {fw - 0.5f, -0.5f, 0, 1, 1, 0}, {-0.5f, fh - 0.5f, 0, 1, 0, 1}, {fw - 0.5f, fh - 0.5f, 0, 1, 1, 1}};
        const D3DVIEWPORT9 vpF = {0, 0, (bd.Width + 1) / 2, (bd.Height + 1) / 2, 0.0f, 1.0f};
        float vpc[16];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) vpc[i * 4 + j] = vp[i][j];
        dev->SetPixelShaderConstantF(200, vpc, 4);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        ExtraHooks::RawSetDepthStencilSurface(dev, nullptr);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, g.furnSurf);
        dev->SetViewport(&vpF);
        dev->SetPixelShader(g.furnPs);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, fq, sizeof(QuadVertex));
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, saved.rt0);
        ExtraHooks::RawSetDepthStencilSurface(dev, saved.ds);
        dev->SetViewport(&vpFull);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetPixelShader(g.ps);
        furnOn = true;
    }
    dev->SetTexture(6, furnOn ? g.furnTex : nullptr);
    dev->SetSamplerState(6, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(6, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(6, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(6, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(6, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(6, D3DSAMP_SRGBTEXTURE, 0);
    if (furnOn) {
        c[176 * 4 + 2] = 1.0f;
        dev->SetPixelShaderConstantF(176, &c[176 * 4], 1);
    }
    // the patch is the pass's heavy work, and it is added twice (dst * patch + dst, then the patch again at a share): it is drawn once into its own picture
    // and that picture is added both times. When that picture cannot be made, the patch is drawn straight, twice.
    bool patchShared = false;
    if (patchesOn && !g.p.debug && EnsureSpeedShaders(dev) && EnsureTarget(dev, g.patchTex, g.patchSurf, bd.Width, bd.Height, bd.Format)) {
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        ExtraHooks::RawSetDepthStencilSurface(dev, nullptr);
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, g.patchSurf);
        dev->SetViewport(&vpFull); // (a new target resets the viewport)
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
        D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, saved.rt0);
        ExtraHooks::RawSetDepthStencilSurface(dev, saved.ds);
        dev->SetViewport(&vpFull);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetPixelShader(g.copyPs);
        dev->SetTexture(0, g.patchTex);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
        dev->SetRenderState(D3DRS_BLENDFACTOR, 0x001F1F1F);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
        dev->SetTexture(0, depth);
        dev->SetPixelShader(g.ps);
        patchShared = true;
    }
    if (patchesOn && !patchShared) dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
    if (patchesOn && !g.p.debug && !patchShared) { // the same patch once more, added at a share: a floor too dark for dst * patch to show still takes some of the light itself
        dev->SetRenderState(D3DRS_BLENDFACTOR, 0x001F1F1F);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
    }

    // light shafts: the glow along each patch's path, added over the picture (its own shader, so a failure there leaves the patches alone)
    if (patchesOn && g.p.godrays && !g.p.debug && g.p.godraysStrength > 0.0f && EnsureGodShader(dev)) {
        const float st = std::clamp(g.p.godraysStrength, 0.0f, 1.0f), bright = 0.35f + 0.65f * st;
        // by night the shafts take the moon's cool colour, as bright as the Moonlight patches slider lets the moon's patches be
        const float god[4] = {(sun.col[0] * fade + moonCol[0] * 0.6f * moonAmt) * bright, (sun.col[1] * fade + moonCol[1] * 0.6f * moonAmt) * bright,
                              (sun.col[2] * fade + moonCol[2] * 0.6f * moonAmt) * bright, 0.02f + 6.0f * st * st};
        const float W = static_cast<float>(bd.Width), H = static_cast<float>(bd.Height);
        dev->SetPixelShader(g.godPs);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        dev->SetPixelShaderConstantF(182, god, 1);
        static double dustClock = 0.0, swayClock = 0.0; // (clocks that run at the set speeds, so a changed speed does not jump the picture)
        static ULONGLONG lastMove = 0;
        const ULONGLONG nowMove = GetTickCount64();
        const double dtMove = lastMove ? std::min(0.25, static_cast<double>(nowMove - lastMove) * 0.001) : 0.0;
        lastMove = nowMove;
        dustClock += dtMove * std::clamp(g.p.shaftDustSpeed, 0.0f, 4.0f);
        swayClock += dtMove * std::clamp(g.p.shaftSwaySpeed, 0.0f, 4.0f);
        const float moveC[8] = {static_cast<float>(dustClock), std::clamp(g.p.shaftDustAmount, 0.0f, 1.0f), std::clamp(g.p.shaftDustSize, 0.2f, 6.0f), static_cast<float>(swayClock),
                                std::clamp(g.p.shaftSwayAmount, 0.0f, 4.0f), 0.0f, 0.0f, 0.0f}; // (a cell about 0.6 m at 1.6, drifting about 0.2 m a second at speed 1)
        dev->SetPixelShaderConstantF(188, moveC, 2);
        // the shafts are soft: they are drawn at half size into their own picture and added over the scene with a smooth read (the plain way if that picture cannot be made)
        constexpr UINT kShaftDiv = 3; // (the shafts are very soft: a third of the width and height, a ninth of the pixels)
        const UINT shW = (bd.Width + kShaftDiv - 1) / kShaftDiv, shH = (bd.Height + kShaftDiv - 1) / kShaftDiv;
        const bool shaftHalf = EnsureSpeedShaders(dev) && EnsureTarget(dev, g.shaftTex, g.shaftSurf, shW, shH, bd.Format);
        const float sx = shaftHalf ? 1.0f / kShaftDiv : 1.0f, uo = shaftHalf ? 0.5f * (kShaftDiv - 1) : 0.0f; // (the corner positions halve; the picture's reads stay on the full-size pixels' centres)
        if (shaftHalf) {
            ExtraHooks::RawSetDepthStencilSurface(dev, nullptr);
            D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, g.shaftSurf);
            const D3DVIEWPORT9 vpHalf = {0, 0, shW, shH, 0.0f, 1.0f};
            dev->SetViewport(&vpHalf);
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        }
        // the highest window drawn lately: a window higher than that is on a floor the camera is not showing, even when it is off the screen
        float topDrawn = -1.0e9f;
        for (int i = 0; i < g.rowCount && i < kShaderRows; i++)
            if (g.mergedWin[i] >= 0 && g.mergedWin[i] < static_cast<int>(WindowBars::Windows().size()) && GetTickCount64() - WindowBars::Windows()[g.mergedWin[i]].seen <= 2500)
                topDrawn = std::max(topDrawn, g.rows[i].a[1] + 0.5f * (g.rows[i].u[1] + g.rows[i].v[1]));
        { // (the game also leaves out the windows of a wall it cuts away at some camera angles: with none drawn for a moment, the last highest one stands for 15 s)
            static float lastTop = -1.0e9f;
            static ULONGLONG lastTopAt = 0;
            const ULONGLONG nowT = GetTickCount64();
            if (topDrawn > -1.0e8f) lastTop = topDrawn, lastTopAt = nowT;
            else if (nowT - lastTopAt < 15000) topDrawn = lastTop;
        }
        for (int i = 0; i < g.rowCount && i < kShaderRows; i++) {
            const SunWindows::Packed pk = SunWindows::Pack(g.rows[i], sun.dir);
            if (!(pk.X[2] > 0.0f) || !(pk.X[3] > 0.0f)) continue;
            if (moonAmt > 0.0f && fade <= 0.0f && g.winLit[i] > 0.5f) continue; // (a lit room has no moonlight patch, so no moonlight shaft either)
            // a window on a floor the game is hiding (the camera shows the storey below) is not drawn any more: on screen, but not drawn for a while, so no shaft
            {
                const bool drawn = g.mergedWin[i] >= 0 && g.mergedWin[i] < static_cast<int>(WindowBars::Windows().size());
                const bool stale = !drawn || GetTickCount64() - WindowBars::Windows()[g.mergedWin[i]].seen > 2500; // (a row from the lot's panes was never drawn)
                const SunWindows::Row& hr = g.rows[i];
                if (stale) {
                    if (topDrawn > -1.0e8f && 0.5f * (hr.a[1] * 2.0f + hr.u[1] + hr.v[1]) > topDrawn + 1.5f) continue; // (above every window in view: a hidden floor)
                }
            }
            float box[4] = {0.0f, 0.0f, W, H};
            if (!BeamBox(vp, g.rows[i], sun.dir, g.p.reach, W, H, box)) {
                box[0] = 0.0f, box[1] = 0.0f, box[2] = W, box[3] = H;
                if (!(box[2] > 1.0f)) continue;
            }
            float oc[5 * 4] = {};
            std::memcpy(&oc[0], pk.N, sizeof pk.N);
            std::memcpy(&oc[4], pk.U, sizeof pk.U);
            std::memcpy(&oc[8], pk.V, sizeof pk.V);
            std::memcpy(&oc[12], pk.X, sizeof pk.X);
            oc[16] = static_cast<float>(i % 8), oc[17] = static_cast<float>(i / 8), oc[18] = g.p.reach;
            oc[19] = std::min(g.rows[i].a[1], g.rows[i].a[1] + g.rows[i].u[1]) - 1.1f; // a window's sill is up to about 1.1 m: the floor of its storey is no higher than that under its bottom edge
            dev->SetPixelShaderConstantF(183, oc, 5);
            const QuadVertex gq[4] = {{box[0] * sx - 0.5f, box[1] * sx - 0.5f, 0, 1, (box[0] - uo) / W, (box[1] - uo) / H}, {box[2] * sx - 0.5f, box[1] * sx - 0.5f, 0, 1, (box[2] - uo) / W, (box[1] - uo) / H},
                                      {box[0] * sx - 0.5f, box[3] * sx - 0.5f, 0, 1, (box[0] - uo) / W, (box[3] - uo) / H}, {box[2] * sx - 0.5f, box[3] * sx - 0.5f, 0, 1, (box[2] - uo) / W, (box[3] - uo) / H}};
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, gq, sizeof(QuadVertex));
        }
        if (shaftHalf) {
            D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, saved.rt0);
            ExtraHooks::RawSetDepthStencilSurface(dev, saved.ds);
            dev->SetViewport(&vpFull);
            const float sz[4] = {static_cast<float>(shW), static_cast<float>(shH), 1.0f / static_cast<float>(shW), 1.0f / static_cast<float>(shH)};
            dev->SetPixelShaderConstantF(190, sz, 1);
            dev->SetPixelShader(g.upPs);
            dev->SetTexture(0, g.shaftTex);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(QuadVertex));
            dev->SetTexture(0, depth);
        }
    }

    // lamp light out of the lit rooms' windows: the window's own shape on the ground and walls outside, thrown straight out and a little down, the same
    // every frame (the lamps' light does not move). Nothing blocks it: the patch lands on whatever the beam meets within its reach, added to the picture.
    if (lampOn) {
        constexpr float kLampSpill = 8.0f, kTilt = 0.4363f; // (m; 25 degrees down)
        const float W = static_cast<float>(bd.Width), H = static_cast<float>(bd.Height);
        static float lc[kConsts * 4];
        std::memcpy(lc, c, sizeof lc);
        lc[176 * 4 + 2] = 0.0f; // (the furniture picture is the sun's too)
        lc[176 * 4 + 1] = 0.0f; // the game's shadow map (roofs), the sun's map and the furniture maps are all the sun's: off
        lc[170 * 4 + 2] = 0.0f;
        lc[180 * 4] = 0.0f;
        lc[181 * 4] = 0.0f;
        lc[5 * 4 + 3] = 1.0f; // one opening
        lc[6 * 4 + 3] = kLampSpill;
        dev->SetPixelShader(g.ps);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        for (int i = 0; i < g.rowCount && i < kShaderRows; i++) {
            if (!(g.winLit[i] > 0.15f) || g.winSide[i] == 0.0f) continue;
            // only an outside window throws it, and out of its lit room: an opening between two rooms (or a lamp on its outer side) would put the light into a room
            if (g.inSide[i] == 0.0f || g.inSide[i] != g.winSide[i]) continue;
            const SunWindows::Row& r = g.rows[i];
            float ld[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], 0.0f, r.u[0] * r.v[1] - r.u[1] * r.v[0]};
            const float sl = std::sqrt(ld[0] * ld[0] + ld[2] * ld[2]);
            if (!(sl > 1e-6f)) continue;
            const float cs = std::cos(kTilt), sn = std::sin(kTilt);
            ld[0] = g.winSide[i] * ld[0] / sl * cs, ld[2] = g.winSide[i] * ld[2] / sl * cs, ld[1] = sn; // toward the lamp: into the room and up
            const SunWindows::Packed pk = SunWindows::Pack(r, ld);
            if (!(pk.X[2] > 0.0f) || !(pk.X[3] > 0.0f)) continue;
            std::memcpy(&lc[4 * 4], ld, sizeof ld);
            lc[4 * 4 + 3] = 0.1f; // (soft edges: lamp light is not a sharp patch)
            const float lh[4] = {0.0f, 0.4f, static_cast<float>(i), kLampSpill}; // (no glow round it, the window's own picture, fading out over the reach)
            dev->SetPixelShaderConstantF(189, lh, 1);
            std::memcpy(&lc[7 * 4], pk.N, sizeof pk.N);
            std::memcpy(&lc[47 * 4], pk.U, sizeof pk.U);
            std::memcpy(&lc[87 * 4], pk.V, sizeof pk.V);
            std::memcpy(&lc[127 * 4], pk.X, sizeof pk.X);
            for (int j = 0; j < 3; j++) lc[20 + j] = g.winCol[i][j] * 0.6f * lampAmt * g.winLit[i]; // (the colour of the lamps that light it)
            float box[4] = {0.0f, 0.0f, W, H};
            if (!BeamBox(vp, r, ld, kLampSpill, W, H, box)) continue;
            dev->SetPixelShaderConstantF(0, lc, kConsts);
            const QuadVertex gq[4] = {{box[0] - 0.5f, box[1] - 0.5f, 0, 1, box[0] / W, box[1] / H}, {box[2] - 0.5f, box[1] - 0.5f, 0, 1, box[2] / W, box[1] / H},
                                      {box[0] - 0.5f, box[3] - 0.5f, 0, 1, box[0] / W, box[3] / H}, {box[2] - 0.5f, box[3] - 0.5f, 0, 1, box[2] / W, box[3] / H}};
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, gq, sizeof(QuadVertex));
        }
    }

    const uint64_t now = GetTickCount64();
    if (now - g.lastLog > 30000) {
        g.lastLog = now;
        if (!sun.fromGame) LOG_INFO(std::format("{} the shaders' sun was turned down: reason {:.0f} (1 colour, 2 bearing, 3 height), cos to the sky's bearing {:.3f}, y {:.3f}, c0 ({:.2f} {:.2f} {:.2f})", kLogName, gSun.why[0].load(), gSun.why[1].load(), gSun.why[2].load(), gSun.why[3].load(), gSun.why[4].load(), gSun.why[5].load()));
        LOG_INFO(std::format("{} sun ({:.3f} {:.3f} {:.3f}, {}) colour ({:.2f} {:.2f} {:.2f}) night {:.2f}, clock {:.2f} fade {:.2f}, sky colour ({:.2f} {:.2f} {:.2f}) shader c0 ({:.2f} {:.2f} {:.2f}), sun variants [{}], {} openings, camera ({:.1f} {:.1f} {:.1f}), vp11 {:.3f}, target {}x{}", kLogName, sun.dir[0],
                             sun.dir[1], sun.dir[2], sun.fromGame ? "the game's shaders" : "the sky object only", sun.col[0], sun.col[1], sun.col[2], sun.night, sun.hour, sun.clockFade, sun.skyCol[0], sun.skyCol[1], sun.skyCol[2], sun.shaderCol[0], sun.shaderCol[1], sun.shaderCol[2], CandSummary(), g.rowCount, c[24], c[25], c[26], vp[1][1], bd.Width, bd.Height));
    }
}

void ReleaseShaders() {
    ReleaseSunMap();
    ReleaseSpeedTargets();
    SafeRelease(g.copyPs);
    SafeRelease(g.upPs);
    SafeRelease(g.furnPs);
    g.copyFailed = false;
    g.furnFailed = false;
    ObjectShadows::Release();
    SafeRelease(g.ps);
    SafeRelease(g.godPs);
    g.shaderFailed = false;
    g.godFailed = false;
}

} // namespace

class SunRaysPatch : public ApexPatch {
  public:
    SunRaysPatch() : ApexPatch("SunRays", nullptr) {
        RegisterFloatSetting(&g.p.intensity, "intensity", SettingWidget::Slider, Params{}.intensity, 0.0f, 6.0f,
                             "Sun patch brightness. 1 = the sun's own light; the patch takes the sun's colour at that moment.");
        RegisterFloatSetting(&g.p.reach, "reach", SettingWidget::Slider, Params{}.reach, 1.0f, 20.0f,
                             "How far behind a window the patch can land, in metres. Until walls block the sun, a longer reach can light the far side of the house.");
        RegisterEnumSetting(&g.p.source, "source", Params{}.source, "Where the windows' shapes come from: the glass panes the game lights through, or the wall openings", {"Glass panes", "Wall openings"});
        RegisterEnumSetting(&g.p.debug, "debug", 0, "Developer check: paint the patch or the window shapes in magenta", {"Off", "Patch", "Window shapes", "World grid", "Window columns", "What blocks"});
        RegisterFloatSetting(&g.p.windowGlow, "windowGlow", SettingWidget::Slider, Params{}.windowGlow, 0.0f, 1.0f, "How much of the game's own soft window light stays; the lighting is recalculated when you change it");
        RegisterBoolSetting(&g.p.blockByWalls, "blockByWalls", Params{}.blockByWalls, "Walls, roofs and floors stop the sun, so patches do not show through them");
        RegisterBoolSetting(&g.p.godrays, "godrays", Params{}.godrays, "Light shafts: a glow in the air along the sun's path from each window to its patch");
        RegisterFloatSetting(&g.p.godraysStrength, "godraysStrength", SettingWidget::Slider, Params{}.godraysStrength, 0.0f, 1.0f, "How strong the light shafts are, from very faint to nearly solid");
        RegisterBoolSetting(&g.p.windowLight, "windowLight", Params{}.windowLight, "Window light: a soft glow round the sun's patches, and the moon's patches at night");
        RegisterFloatSetting(&g.p.windowLightStrength, "windowLightStrength", SettingWidget::Slider, Params{}.windowLightStrength, 0.0f, 1.0f, "How strong the glow round the sun's patches is");
        RegisterFloatSetting(&g.p.shaftDustSpeed, "shaftDustSpeed", SettingWidget::Slider, Params{}.shaftDustSpeed, 0.0f, 4.0f, "How fast the dust drifts through the light shafts");
        RegisterFloatSetting(&g.p.shaftDustAmount, "shaftDustAmount", SettingWidget::Slider, Params{}.shaftDustAmount, 0.0f, 1.0f, "How much the dust thickens and thins the light shafts");
        RegisterFloatSetting(&g.p.shaftDustSize, "shaftDustSize", SettingWidget::Slider, Params{}.shaftDustSize, 0.4f, 4.0f, "How fine the dust is (higher is finer)");
        RegisterFloatSetting(&g.p.shaftSwayAmount, "shaftSwayAmount", SettingWidget::Slider, Params{}.shaftSwayAmount, 0.0f, 4.0f, "How far the light shafts sway to and fro");
        RegisterFloatSetting(&g.p.shaftSwaySpeed, "shaftSwaySpeed", SettingWidget::Slider, Params{}.shaftSwaySpeed, 0.0f, 4.0f, "How fast the light shafts sway");
        RegisterFloatSetting(&g.p.windowLightSoftness, "windowLightSoftness", SettingWidget::Slider, Params{}.windowLightSoftness, 0.0f, 1.0f, "From tight round each patch to wide and soft");
        RegisterFloatSetting(&g.p.windowLightStretch, "windowLightStretch", SettingWidget::Slider, Params{}.windowLightStretch, 1.0f, 4.0f, "How far the glow stretches along the sun's path across the floor; 1 is round");
        RegisterFloatSetting(&g.p.windowLightWarmth, "windowLightWarmth", SettingWidget::Slider, Params{}.windowLightWarmth, 0.0f, 1.0f, "How golden the glow is, from the sun's own colour to warm gold");
        RegisterBoolSetting(&g.p.lampLight, "lampLight", Params{}.lampLight, "Lamp light outside: a lit room throws its windows' shapes onto the ground and walls outside at night");
        RegisterFloatSetting(&g.p.lampLightStrength, "lampLightStrength", SettingWidget::Slider, Params{}.lampLightStrength, 0.0f, 1.0f, "How bright the lamp light outside the windows is");
        RegisterFloatSetting(&g.p.moonlightIn, "moonlightIn", SettingWidget::Slider, Params{}.moonlightIn, 0.0f, 1.0f, "The moon's light through the windows at night, in the shape of the panes");
        RegisterFloatSetting(&g.p.patchLength, "patchLength", SettingWidget::Slider, Params{}.patchLength, 0.0f, 1.0f, "How far the sun's patches reach across the floor: 0 is the real angle of the sun, higher lowers it toward the horizon");
        RegisterFloatSetting(&g.p.softEdge, "softEdge", SettingWidget::Slider, Params{}.softEdge, 0.01f, 0.3f, "Softness of the patch's border, in metres");
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        if (!GameAddr::Have({GameAddr::Id::RootPtr})) return Fail("The game's light manager was not found on this game version");
        DepthShare::Request(true); // keeps the INTZ depth swap running even with Depth Blur off
        PostScene::WantCamera(true, true); // the plain camera: with water in view the first scene draws carry a mirrored copy
        LevelLightShare::SetWindowGlow(g.p.windowGlow);
        gSun.tick.store(0, std::memory_order_relaxed);
        gSun.have.store(false, std::memory_order_relaxed);
        WindowBars::Register(kLogName);
        ObjectShadows::Register(kObjectsHook); // (its own name: it must not see the draws Night Lighting re-issues, walls and floors among them)
        ObjectShadows::Want(true);
        D3D9Hooks::RegisterSetVertexShaderConstantF(kLogName, [](D3D9Hooks::DeviceContext& ctx, UINT start, const float* data, UINT count) { return OnVsConstants(ctx, start, data, count); });
        D3D9Hooks::RegisterSetTexture(kLogName, [](D3D9Hooks::DeviceContext& ctx, DWORD stage, IDirect3DBaseTexture9* tex) { return OnSetTexture(ctx, stage, tex); });
        D3D9Hooks::RegisterPresent(kLogName, [](D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
            gGotSmat = false; // the matrices are read again in the next frame
            gSmatCN = 0;
            return D3D9Hooks::HookAction::Continue;
        });
        D3D9Hooks::RegisterSetPixelShaderConstantF(kLogName, [](D3D9Hooks::DeviceContext& ctx, UINT start, const float* data, UINT count) { return OnPsConstants(ctx, start, data, count); });
        // Night Lighting re-issues the window glass and door glass draws with its own shader and skips the game's call: the window and
        // shadow readers see them only as re-issued draws (TS3Rays saw every draw of the game)
        D3D9Hooks::ObserveReissuedDraws(kLogName);
        PostScene::Add(PostScene::kSunRays, SunRaysEffect);
        RenderCallbacks::Add(RenderCallbacks::preReset, OnPreReset);
        g.lotGen = 0;
        g.rowCount = 0;
        g.status = "Waiting for the game...";
        isEnabled = true;
        LOG_INFO(std::string(kLogName) + " Installed");
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        lastError.clear();
        PostScene::Remove(SunRaysEffect);
        D3D9Hooks::UnregisterAll(kLogName);
        D3D9Hooks::UnregisterAll(kObjectsHook);
        ObjectShadows::Want(false);
        LevelLightShare::SetWindowGlow(1.0f);
        RenderCallbacks::Remove(RenderCallbacks::preReset, OnPreReset);
        PostScene::WantCamera(false, true);
        DepthShare::Request(false);
        ReleaseShaders();
        g.status = "Off";
        isEnabled = false;
        LOG_INFO(std::string(kLogName) + " Uninstalled");
        return true;
    }

    // The page's controls (Sun Rays, WORLD). The developer check (the debug modes) stays in the settings file.
    void RenderCustomUI() override {
        SAFE_IMGUI_BEGIN();
        using ApexUi::IconId;
        static const Params kDefaults{};
        bool changed = false;
        if (g.rowCount <= 0 && g.status != "Off")
            ApexUi::IconNote(IconId::Info, "Needs Lamp lighting set to Instant (GPU) and a lot with windows");

        ApexUi::CardGroup("How the patches look");
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How bright the sun patches are; 100% is the sun's own light";
            o.defaultValue = kDefaults.intensity;
            changed |= ApexUi::Slider("Brightness", &g.p.intensity, 0.0f, 6.0f, o);
        }
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f cm";
            o.displayScale = 100.0f;
            o.tooltip = "How soft the border of each patch is";
            o.defaultValue = kDefaults.softEdge;
            changed |= ApexUi::Slider("Edge softness", &g.p.softEdge, 0.01f, 0.3f, o);
        }
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How far the sun's patches reach across the floor; 0% is the real angle of the sun, higher lowers it toward the horizon";
            o.defaultValue = kDefaults.patchLength;
            changed |= ApexUi::Slider("Patch length", &g.p.patchLength, 0.0f, 1.0f, o);
        }
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How much of the game's own soft window light stays; the lighting is recalculated when you let go";
            o.defaultValue = kDefaults.windowGlow;
            if (ApexUi::Slider("Window glow", &g.p.windowGlow, 0.0f, 1.0f, o)) {
                changed = true;
                LevelLightShare::SetWindowGlow(g.p.windowGlow);
            }
            if (ApexUi::SliderCommitted()) NightLighting::RefreshAll("Sun Rays window glow");
        }
        ApexUi::CardGroup("Light shafts");
        changed |= ApexUi::SwitchRow("Light shafts", &g.p.godrays, "A glow in the air along the sun's path from each window to its patch", kDefaults.godrays);
        ImGui::BeginDisabled(!g.p.godrays);
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "From very faint at the left to nearly solid at the right";
            o.defaultValue = kDefaults.godraysStrength;
            changed |= ApexUi::Slider("Light shaft strength", &g.p.godraysStrength, 0.0f, 1.0f, o);
        }
        {   // how the light shafts move: dust drifting through them and a gentle sway
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How much drifting dust thickens and thins the light shafts";
            o.defaultValue = kDefaults.shaftDustAmount;
            changed |= ApexUi::Slider("Dust amount", &g.p.shaftDustAmount, 0.0f, 1.0f, o);
            o.format = "%.2f";
            o.displayScale = 1.0f;
            o.tooltip = "How fast the dust drifts through the light shafts";
            o.defaultValue = kDefaults.shaftDustSpeed;
            changed |= ApexUi::Slider("Dust speed", &g.p.shaftDustSpeed, 0.0f, 4.0f, o);
            o.tooltip = "How fine the dust is; higher is finer";
            o.defaultValue = kDefaults.shaftDustSize;
            changed |= ApexUi::Slider("Dust size", &g.p.shaftDustSize, 0.4f, 4.0f, o);
            o.tooltip = "How far the light shafts sway to and fro; 0 keeps them still";
            o.defaultValue = kDefaults.shaftSwayAmount;
            changed |= ApexUi::Slider("Sway amount", &g.p.shaftSwayAmount, 0.0f, 4.0f, o);
            o.tooltip = "How fast the light shafts sway";
            o.defaultValue = kDefaults.shaftSwaySpeed;
            changed |= ApexUi::Slider("Sway speed", &g.p.shaftSwaySpeed, 0.0f, 4.0f, o);
        }
        ImGui::EndDisabled();
        ApexUi::CardGroup("Window light");
        changed |= ApexUi::SwitchRow("Window light", &g.p.windowLight, "A soft glow round the sun's patches, and the moon's patches at night", kDefaults.windowLight);
        ImGui::BeginDisabled(!g.p.windowLight);
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How strong the glow round the sun's patches is";
            o.defaultValue = kDefaults.windowLightStrength;
            changed |= ApexUi::Slider("Window light strength", &g.p.windowLightStrength, 0.0f, 1.0f, o);
            o.tooltip = "From tight round each patch to wide and soft";
            o.defaultValue = kDefaults.windowLightSoftness;
            changed |= ApexUi::Slider("Window light softness", &g.p.windowLightSoftness, 0.0f, 1.0f, o);
            ApexUi::SliderOptions os;
            os.format = "%.1f";
            os.tooltip = "How far the glow stretches along the sun's path across the floor; 1 is round";
            os.defaultValue = kDefaults.windowLightStretch;
            changed |= ApexUi::Slider("Window light stretch", &g.p.windowLightStretch, 1.0f, 4.0f, os);
            o.tooltip = "How golden the glow is, from the sun's own colour to warm gold";
            o.defaultValue = kDefaults.windowLightWarmth;
            changed |= ApexUi::Slider("Window light warmth", &g.p.windowLightWarmth, 0.0f, 1.0f, o);
            o.tooltip = "The moon's light through the windows at night, in the shape of the panes";
            o.defaultValue = kDefaults.moonlightIn;
            changed |= ApexUi::Slider("Moonlight patches", &g.p.moonlightIn, 0.0f, 1.0f, o);
        }
        ImGui::EndDisabled();
        changed |= ApexUi::SwitchRow("Lamp light outside", &g.p.lampLight, "A lit room throws its windows' shapes onto the ground and walls outside at night", kDefaults.lampLight);
        ImGui::BeginDisabled(!g.p.lampLight);
        {
            ApexUi::SliderOptions o;
            o.format = "%.0f%%";
            o.displayScale = 100.0f;
            o.tooltip = "How bright the lamp light outside the windows is";
            o.defaultValue = kDefaults.lampLightStrength;
            changed |= ApexUi::Slider("Lamp light strength", &g.p.lampLightStrength, 0.0f, 1.0f, o);
        }
        ImGui::EndDisabled();
        ApexUi::CardGroup("Where the sun reaches");
        changed |= ApexUi::SwitchRow("Walls block the sun", &g.p.blockByWalls, "Walls, roofs and floors stop the sun, so patches don't show through them", kDefaults.blockByWalls);

        if (ApexUi::BeginAdvanced("Advanced##SunRays")) {
            {
                ApexUi::SliderOptions o;
                o.format = "%.0f m";
                o.tooltip = "How far behind a window a patch can land";
                o.defaultValue = kDefaults.reach;
                changed |= ApexUi::Slider("Reach", &g.p.reach, 1.0f, 20.0f, o);
            }
            static const char* const kSources[] = {"Glass panes", "Wall openings"};
            static const char* const kSourceTips[] = {"The glass the game lights through, curtain walls included", "The openings cut in the walls"};
            changed |= ApexUi::SegmentedRow("Window shapes", "Where the window shapes come from", "##WindowShapes", &g.p.source, kSources, 2, kSourceTips, nullptr, kDefaults.source);
            static const char* const kChecks[] = {"Off", "Patch", "Window shapes", "World grid", "Window columns", "What blocks"};
            changed |= ApexUi::SelectRow("Check view", "Paints what the sun patch is made of, to find out why something looks wrong", "##SunRaysCheck", &g.p.debug, kChecks, 6, 220.0f, 0);
            ApexUi::EndAdvanced();
        }
        if (changed) NotifySettingChanged();
    }

    // Developer page: the check that paints the patch or the window shapes
    void RenderDeveloperUI() override {
        SAFE_IMGUI_BEGIN();
        static const char* const kModes[] = {"Off", "Patch", "Window shapes", "World grid", "Window columns", "What blocks"};
        bool changed = false;
        ImGui::SetNextItemWidth(220.0f * ApexUi::Unit());
        if (ImGui::Combo("Sun Rays check", &g.p.debug, kModes, 6)) changed = true;
        ApexUi::Tooltip("Paints the patch, the window shapes, a world grid or a column at each window instead of the sun patch");
        ImGui::TextDisabled("Status: %s", g.status.c_str());
        if (changed) NotifySettingChanged();
    }

    // Settings are read live every frame; reinstalling would tear down the depth swap from the wrong thread
    void Update() override { pendingReinstall = false; }
};

APEX_REGISTER_FEATURE(SunRaysPatch, {.displayName = "Sun Rays",
                                     .description = "Sunlight through windows and glass doors lands on floors, objects and Sims as clear patches. "
                                                    "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                                     .category = "Graphics",
                                     .experimental = true,
                                     .enabledByDefault = false,
                                     .supportedVersions = VERSION_STEAM,
                                     .technicalDetails = {"Openings from the occluder lot of Real-time outdoor lamps; sun direction and colour from the game's sky object.",
                                                          "One post-scene pass reads the shared scene depth and multiplies the picture by (1 + patch).",
                                                          "The lot's walls, roofs and floors are drawn as depth from the sun and stop the patch; furniture and Sims do not, and the game's window glow stays."}});
