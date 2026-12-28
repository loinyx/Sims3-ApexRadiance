// Sun Rays, "Window Sunlight" in the menu (docs/features/sun-rays.md)
//
// Sunlight through the glazed openings of the active lot, drawn as bright patches on the surfaces the camera sees. The lot's walls, roofs
// and floors stop it, and so do furniture and Sims (features/object_shadows.h).
//
// How it works:
//  - The openings come from the occluder lot that Real-time outdoor lamps keeps for its shadows (RtOutdoorLamps::ProxyLot,
//    built from the story grids), turned into world-space quads by features/sun_windows.h (tested offline,
//    tools/sun_windows_test). They are read again only when the lot's generation changes. The windows the game draws give
//    their real glass and bars (features/window_bars.h).
//  - The sun's direction and light colour are read from the game's sky object every frame (Steam 1.67.2; the field
//    offsets are the daylight probe's and are unverified, see the feature page).
//  - Every window has a slot of its own, kept from frame to frame, in four pictures: its bars, its shadow picture (the lot and the objects
//    as the sun sees them through that window), its roof picture (the game's sun shadow map along the way to the sun) and its reach (how freely
//    its light gets round the walls). None of them depends on the camera: turning it never changes what is lit.
//  - One post-scene pass (PostScene::kSunRays, after Ambient Occlusion and before Edge Smoothing): each pixel's world position is rebuilt
//    from the shared scene depth and the camera, every window adds its light to a picture of its own kind, and that picture multiplies the
//    scene by (1 + light), so textures and colours keep their detail.
//  - The air: a soft haze along each window's light (Light shafts), and over it the dust, one small triangle a mote with its place in the room
//    (DrawDust). Both read the window's own pictures, so they show where the light passes and nowhere else.
//  - Only the states the pass touches are saved and restored. Off, no hook is registered and nothing is read.
//
// Part of Apex Radiance. Credits: @loinyx

#include "sun_rays.h"
#include "patch_base.h"
#include "apex_version.h"
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "d3d9_extra_hooks.h"
#include "plain_streams.h"
#include "depth_share.h"
#include "post_scene.h"
#include "scene_copy.h"
#include "world_session.h"
#include "shader_cache.h"
#include "game_addresses.h"
#include "night_level.h"
#include "night_colour.h"
#include "rt_outdoor_lamps.h"
#include "outdoor_delta.h"
#include "gpu_lamp_law.h"
#include "sun_windows.h"
#include "window_bars.h"
#include "window_reach.h"
#include "object_shadows.h"
#include "level_light_share.h"
#include "night_lighting.h"
#include "imgui.h"
#include "ui/violet_theme.h"
#include "ui/widgets.h"
#include "render_callbacks.h"
#include "build_flavor.h"
#include "gpu_timing_policy.h"
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr const char* kLogName = "[SunRays]";
constexpr const char* kObjectsHook = "[SunRays objects]"; // the hook name of the furniture and Sim notes

// The defaults are the balanced look: every effect shows and none takes over the room
struct Params {
    float intensity = 1.8f; // times the light the style gives the sun
    float reach = 6.0f;     // m: how far behind a window the patch can land
    float softEdge = 0.036f; // m: the soft rim of a patch
    float patchLength = 0.436f; // 0 the sun's real angle .. 1 tilted toward the horizon, so the patches reach further across the floor
    float windowGlow = 1.0f;  // the share of the game's own window light the room solves keep (1 = as the game has it)
    bool blockByWalls = true; // the sun's view of the lot's walls, roofs and floors, and of furniture and Sims, stops the patch
    float lightShafts = 0.07f; // 0 none .. 1 near solid: light in the air along each patch's path, from the window to the patch
    float dustAmount = 0.345f, dustSpeed = 0.35f, dustFineness = 0.4f; // the dust in the sunlight's air: none .. much, still .. brisk, a few large motes .. many tiny ones
    float swayAmount = 0.0f, swaySpeed = 0.5f; // how the light shafts move (the speed shows once there is an amount)
    float softGlow = 0.15f;    // 0 none .. 1 strong: the glow round the sun's patches
    float glowSoftness = 0.25f; // 0 tight round each patch .. 1 wide and soft
    float glowStretch = 1.3f;  // 1 round .. 4 stretched along the sun's path across the floor
    float glowWarmth = 0.2f;   // 0 the sun's own colour .. 1 golden
    float moonlight = 0.2f;    // 0 none .. 1 strong: the moon's patches at night
    float lampsOutside = 0.49f; // 0 none .. 1 strong: a lit room's lamp light thrown out of its windows onto the ground and walls outside at night, static
};
// The most each slider gives, near the defaults: half as much again to twice as much, and far less than the shaders could draw. A saved value past it is
// brought back to it
constexpr Params kMost{.intensity = 2.8f, .reach = 10.0f, .softEdge = 0.1f, .patchLength = 0.65f, .windowGlow = 1.0f, .lightShafts = 0.14f, .dustAmount = 0.52f, .dustSpeed = 0.7f,
                       .dustFineness = 1.2f, .swayAmount = 1.0f, .swaySpeed = 1.0f, .softGlow = 0.3f, .glowSoftness = 0.5f, .glowStretch = 2.0f, .glowWarmth = 0.4f, .moonlight = 0.4f, .lampsOutside = 0.74f};

constexpr float kLampReach = 11.0f;   // m past a window: as far as a lit room's light is followed (it has nearly faded out by then)
constexpr float kLampInside = 0.8f;   // m: what stands this near to the window on the room's side (a curtain, a Sim looking out) shapes that light
constexpr float kMoonGone = 0.02f;   // a window's share of the moon's light under which none is drawn
constexpr float kMoonGain = 11.5f; // times Moonlight through windows: at its most a dark room's floor gets about as bright as the ground the moon lights outside
constexpr int kNoCamera = 1200; // frames a plain camera may be held; also "none held"

constexpr int kShaderRows = 64;          // windows at once
constexpr int kSlotsX = 8, kSlotsY = 8;  // the pictures' slots, one for each of them
constexpr UINT kShadowW = 256, kShadowH = 384, kRoofW = 64, kRoofH = 96; // a slot of the shadow pictures and of the roof pictures
constexpr float kOwnSheet = 0.2f;        // m straight in from an opening: the walls that run the way its own does, which have no thickness, are not looked at any nearer
                                         // (floors and the other walls are: light came down through the first 0.2 m of the floor, and through an inner wall right beside a window)
constexpr float kHalfWall = 0.075f;      // m: half a wall's thickness in the game (0.15, 0x00C4884B)
constexpr int kNoStory = -99;            // the storey of a window that is not the active lot's, or not known
constexpr float kBay = kOwnSheet - 0.08f; // m: a window whose wall is farther in than this is a bay (a wall's own faces are 0.075 m off its middle)
constexpr float kBayOwn = 0.1f;          // m in from a bay's glass: its own seat, sides and roof stop light from there on
constexpr float kOwnNear = 0.02f;        // m: the same for objects (curtains and blinds hang right at the glass; the window's own meshes are left out by their place)

// A window's place in the pictures
struct Slot {
    bool used = false;
    SunWindows::Row row;
    float wall = 0.0f; // Pick::wall
    // its shadow picture: what it was drawn from
    bool shadowOk = false;
    uint64_t shadowSig = 0;
    uint64_t shadowStill = 0; // what the objects that do not move by themselves gave to that
    uint32_t shadowStills = 0;
    uint32_t shadowNotes = 0, shadowWins = 0, shadowWalls = 0; // the noted objects, the windows and the walls it was last looked at with
    int shadowThings = -1; // how many of those objects stand in its light (-1: not looked yet)
    float shadowEnd = 0.0f, shadowDir[3] = {};
    // its roof picture: how much of the way to the sun the game's map covered, and the sun it was made for
    float roofCover = -1.0f;
    bool roofAgain = false; // the last look was a first one: the map it was taken from may have been drawn before this window was known (UnseenDraws)
    float roofDir[3] = {};
    // the room it looks into (0 not known) and its floor's height (world), asked once for each lot; and the share of the moon's light it lets in (none in a lit room)
    uint32_t roomGen = 0;
    int story = kNoStory, room = 0;
    float floorY = 0.0f;
    std::pair<int, int> space = {kNoStory, 0}; // that room, or the one below it is open to (SpaceOf)
    int way = 0; // the way its wall runs (WallWay)
    float moon = -1.0f; // (-1: not known yet)
    // its room's lamps, taken as one (SunWindows::LampSum): what they give now, and what the light drawn has eased to
    struct Lamp {
        float at[3] = {}, size = 0.0f, power[3] = {}; // at: from the window's middle
        float Most() const { return std::max({power[0], power[1], power[2]}); }
    } lampNow, lamp;
    float roomLight = 0.0f; // how brightly its room is lit by its own lamps
    bool lampKnown = false;
    bool moonHas = true;     // it shows the moon's light by night, and not its room's
    bool shadowLamp = false; // its shadow picture is the lamps' view and not the sun's
    // its reach
    bool reachOk = false;
    uint64_t reachKey = 0;
    SunWindows::GlowRoom glowRoom{}; // where that is more than nothing
};

// ---- the sun (Steam 1.67.2: the sky object, as features/sun_shadows.cpp and features/night_level.h read it) ----
struct Sun {
    float dir[3] = {0, 1, 0};     // toward the light the game's shaders have now (by day the sun)
    float moonDir[3] = {0, 1, 0}; // toward the moon in the sky (the game's own night light can stand almost straight overhead)
    float col[3] = {1, 1, 1}; // the light's colour and strength as the game has them now: the hour, the weather and the season, the lighting style and what the player changed in it
    float direct = 1; // 0..1: how much of it comes straight from the sun or the moon (little under a covered sky)
    float day = 1, dark = 0; // the sun's patches and the moon's, 0..1: a long ramp before dusk and after dawn, a shorter one on their other side
};

// A window that may take a slot
struct Pick {
    SunWindows::Row row;
    int win = -1;                          // the WindowBars window it comes from
    float wall = 0.0f;                     // WindowBars::Window::wall
    WindowMask::Frame frame;               // what stands beside its opening
    bool recent = false;                   // drawn lately
    bool ofLot = false;                    // in an opening of the active lot
    float inside = 0.0f;                   // +1 the room is on the +normal side (u x v), -1 on the other, 0 not known
    int story = kNoStory, room = 0;
    float in[3] = {};                      // a place in that room by the window, lot space
    float order = 0.0f;
};

struct State {
    Params p;
    float reach = 6.0f; // m along the ray a beam runs now (Sunlight reach, longer while Sunlight length lowers the sun)
    Sun lastSun; // the last frame's (DiagText)
    float roofSun[3] = {0.0f, 0.0f, 0.0f}; // the way the roof pictures look (SunRays::WindowsNeed)
    SunRays::State state = SunRays::State::Waiting;
    uint32_t lotGen = 0, wallGen = 0; // the lot read last, and the one its walls are of
    int rowCount = 0;                 // the slots looked at (some may be empty: a row with no size)
    int paneCount = 0, edgeCount = 0;
    std::vector<SunWindows::Row> openings; // the lot's own: its glass panes, then the wall openings none of those stands in
    std::vector<int> openingSite;          // the place of each in WindowBars' sites, -1 for a pane
    std::vector<Pick> picks;               // every window known now; the ones with a slot are in rows
    uint32_t picksGen = 0, picksVersion = 0;
    ULONGLONG picksAt = 0;
    bool picksNew = false;              // not given to the slots yet
    SunWindows::Row rows[kShaderRows];  // the windows in use, each at its slot
    int mergedWin[kShaderRows] = {};    // the WindowBars window a row comes from, -1 for another
    float toWall[kShaderRows] = {};     // Pick::wall and frame
    WindowMask::Frame frames[kShaderRows];
    Slot slots[kShaderRows];
    float camPos[3] = {0.0f, 0.0f, 0.0f}; // the camera's world position of the last frame
    bool camKnown = false;
    IDirect3DPixelShader9 *beamPs = nullptr, *lightPs = nullptr, *lampPs = nullptr, *godPs = nullptr, *upPs = nullptr, *openPs = nullptr, *roofPs = nullptr, *moonRoofPs = nullptr, *solid2 = nullptr, *solid3 = nullptr, *dustPs = nullptr;
    IDirect3DVertexShader9 *lotVs = nullptr, *dustVs = nullptr;
    bool shaderFailed = false, lampFailed = false, godFailed = false, roofFailed = false, moonRoofFailed = false, solidFailed = false, dustFailed = false; // (a failure of one leaves the others alone)
    IDirect3DTexture9* barsSys = nullptr;              // the same as barsTex, in system memory: one slot at a time is written there and sent over
    uint64_t barsSlot[kSlotsX * kSlotsY] = {};         // what each slot's picture was made from
    IDirect3DTexture9* barsTex = nullptr;              // every window's bars: R open glass, G the row has a picture, B the share of it that is open
    uint64_t barsSig = ~0ull;
    // the light of all the windows on the screen (A the patches, R the glows), and the shafts' small picture
    IDirect3DTexture9 *lightTex = nullptr, *shaftTex = nullptr, *roofTex = nullptr;
    IDirect3DTexture9* openTex = nullptr; // one pixel a window: how much of the sun gets to it (OpenPS)
    IDirect3DSurface9* openSurf = nullptr;
    IDirect3DTexture9* sceneTex = nullptr; // (the copy of the picture every pass shares, SceneCopy)
    IDirect3DSurface9* sceneSurf = nullptr;
    UINT sceneW = 0, sceneH = 0;
    IDirect3DVertexBuffer9* dustVb = nullptr;  // the motes' chances (EnsureDust)
    double dustClock = 0.0, swayClock = 0.0;   // seconds at the set speeds, so that a changed speed does not jump the picture
    uint64_t moveTick = 0;
    IDirect3DSurface9 *lightSurf = nullptr, *shaftSurf = nullptr, *roofSurf = nullptr;
    uint64_t targetRetryAt = 0; // a picture that could not be made is tried again after a while, not every frame
    uint64_t roofTick = 0;
    int roofFrame = 0;
    IDirect3DTexture9* reachTex = nullptr;
    std::vector<uint32_t> reachPixels; // (kept: the texture is written whole)
    float inSide[kShaderRows] = {}; // per row: Pick::inside
    struct LitLamp {
        GpuLampLaw::Lamp law;
        float at[3], size; // its middle (world) and how far its light reaches round that (a tube is long)
        std::pair<int, int> space;
        int story, room;
    };
    std::vector<LitLamp> litLamps; // the lit indoor lamps of the lot, read a few times a second
    uint64_t litTick = 0, moonTick = 0;
    bool litAgain = false; // a window came, or some lines from lamps to windows wait to be looked at
    RtLampProxy::Mesh mesh; // the lot's walls, floors and roofs, for those lines
    std::vector<std::pair<int, int>> openRooms; // (storey, room) the rooms open to the storey above, sorted
    std::vector<std::pair<int, int>> airRooms;  // (storey, room) the covered porches, which stand open to the air (SunWindows::AirRooms), sorted
    std::unordered_map<uint64_t, float> sight; // how much of a lamp a window sees past them,
    std::unordered_map<uint64_t, float> sightWas; // and past the walls before those: it stands until the line is looked at again
    std::vector<uint32_t> sightSeen;
    uint32_t sightMark = 0;
    // the windows' shadow pictures
    IDirect3DTexture9* shadowTex = nullptr;
    IDirect3DSurface9 *shadowDepth = nullptr, *shadowDummy = nullptr;
    bool shadowFailed = false;
    std::vector<float> lotVerts; // the lot's occluder triangles, 3 floats a vertex, from the lot's own corner lotAt (world): the floors and roofs, then the walls
    UINT lotFlat = 0;            // how many of them are floors and roofs
    UINT lotWay[9] = {};         // where the walls of each way begin (WallWay), then the openings between a room and the open, shut, the same way; and the end
    bool openFloors = false;     // light from a storey can fall to the one below (a hole in a floor, a room two storeys high)
    int shownStory = INT_MAX;    // the storey the lot shows: the game hides the ones over it
    std::shared_ptr<const RtLampProxy::Lot> lot; // the lot as it was read last, with its storeys under the ground
    float lotAt[3] = {};
    IDirect3DVertexBuffer9* lotVb = nullptr;
    uint32_t meshGen = 0;
    int picturesDrawn = 0;    // in the last frame (developer page)
    float goodVp[4][4] = {};  // the last unmirrored camera
    int goodAge = kNoCamera;  // frames since it was read
    uint64_t camTick = 0;     // when the pass last looked at the camera
    float mirrorRef[4][4] = {}; // the mirrored camera of the first frame without the plain one
    bool mirrorRefValid = false;
    // GPU cost (timestamp queries, read a few frames later)
    static constexpr int kQ = 4;
    IDirect3DQuery9 *qDisjoint[kQ] = {}, *qBegin[kQ] = {}, *qEnd[kQ] = {}, *qFreq[kQ] = {};
    bool qIssued[kQ] = {};
    uint64_t nextTiming = 0;
    int qNext = 0;
    float gpuMs = -1.0f, cpuMs = -1.0f, lampScreens = 0.0f; // (screens' worth of pixels the lamps' light outside is worked out for)
};
State g;

// How much of the full window sunlight Sunlight brightness brings in: its first steps bring in what does not grow with it
float PatchShare() { return g.shaderFailed ? 0.0f : std::min(1.0f, g.p.intensity / 0.25f); }

// Shared by the passes below. Every window owns one slot, 8 across and 8 down, in each of the pictures: its bars, its shadow picture (what
// stands in its light), its roof picture (what stands outside, from the game's own sun shadow map) and its reach (WindowReach).
const char kCommon[] = R"HLSL(
float4 cInv[4] : register(c0); // the inverse view-projection, rows: (x, y, 1 - depth, 1) to a place counted from the camera (a world place is
                               // 1000 m and more, and 32 bits hold it to a few mm only once worked out: grain in every normal taken from it)
float4 cSun : register(c4);    // xyz toward the sun, w the soft edge (m)
float4 cCol : register(c5);    // the light's colour x its brightness; the shafts: w their density
float4 cEye : register(c6);    // the camera in the world, w how far a beam reaches (m along the ray)
float4 cPix : register(c7);    // xy one pixel of the scene (uv), z the least light that changes the picture (LampPS), w how golden the glow is
float4 cShadow : register(c8); // x the shadow picture on, y its far end (m along the ray), z this window's share of the light, w metres a shadow's edge widens for each metre behind the object
float4 cOut : register(c9);    // x the roof picture on, y the reach picture on, z 1 for the moon's light (kLightSource), w metres straight in from the window for each along the ray
float4 cHalo : register(c10);  // x the glow round the patches (0 off)
float4 cN : register(c11);     // the window (SunWindows::Pack: everything that does not depend on the pixel is worked out on the CPU)
float4 cU : register(c12);
float4 cV : register(c13);
float4 cX : register(c14);
float4 cSlot : register(c15);  // xy its slot (column, row), zw how far in what stands beside it on the side the light leans to stands (m along the ray, across and up)
float4 cEdge : register(c19);  // the part of it the light gets through, its frame being as deep as it is: xy from, zw to (m across and up: Through)
static const float2 kSlots = float2(8.0, 8.0);
static const float2 kPic = float2(256.0, 384.0);   // the shadow picture's size, in texels
float Ease(float x) { x = saturate(x); return x * x * (3.0 - 2.0 * x); }
float Rim(float d, float e) { return Ease(d / e + 0.5); } // the light at d metres inside an edge e metres wide: an S-curve, no line at either end
// cEdge for a place t metres along the ray. What stands beside the opening, no farther from its edge than WindowMask::kBeside, is lit itself: the sill, and a bay's seat
float4 Edge(float t) {
    const float2 lost = max(max(cEdge.xy, cX.zw - cEdge.zw), 0.0), cut = min(lost, lerp(max(abs(cX.xy) * t - 0.15, 0.0), lost, saturate((t - cSlot.zw) / 0.04)));
    return float4((cX.xy > 0.0) ? min(cEdge.xy, cut) : cEdge.xy, (cX.xy < 0.0) ? max(cEdge.zw, cX.zw - cut) : cEdge.zw);
}
float2 Vogel(float k, float n) { float s, c; sincos(k * 2.39996323, s, c); return sqrt((k + 0.5) / n) * float2(c, s); } // points spread evenly over a disc
float Grain(float2 pixel) { return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))); } // interleaved gradient noise
)HLSL";

// The surface under a pixel: its place and its normal
const char kSurface[] = R"HLSL(
sampler2D sDepth : register(s0);
float Near(float2 q) { return max(1.0 - tex2Dlod(sDepth, float4(q, 0, 0)).r, 0.00002); }
float3 At(float2 q, float n) {
    const float4 n4 = float4(q.x * 2.0 - 1.0, 1.0 - q.y * 2.0, n, 1.0);
    return float3(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4)) / dot(cInv[3], n4);
}
float3 Recon(float2 q) { return At(q, Near(q)); }

// the normal from neighbours two pixels away, on the side that carries on the pixel's own surface: a plane's depth runs evenly across the screen, so the two
// places of that side lead exactly to the pixel's depth. (The nearer neighbour alone took the wrong side of a stair's edge: rows of dark dots.)
float3 NormalAt(float2 uv, float3 P) {
    const float2 px = cPix.xy * 2.0;
    const float2 X = float2(px.x, 0.0), Y = float2(0.0, px.y);
    const float4 n1 = float4(Near(uv + X), Near(uv - X), Near(uv + Y), Near(uv - Y)), n2 = float4(Near(uv + 2.0 * X), Near(uv - 2.0 * X), Near(uv + 2.0 * Y), Near(uv - 2.0 * Y));
    const float4 off = abs(2.0 * n1 - n2 - Near(uv)) + float4(step(1.0, uv.x + px.x), step(uv.x, px.x), step(1.0, uv.y + px.y), step(uv.y, px.y)); // (a side off the screen reads the pixel itself: a flat one, a bright line along the border)
    const float3 Ex = (off.x <= off.y) ? At(uv + X, n1.x) - P : P - At(uv - X, n1.y), Ey = (off.z <= off.w) ? At(uv + Y, n1.z) - P : P - At(uv - Y, n1.w);
    const float3 N = normalize(cross(Ex, Ey));
    return (dot(N, P) > 0.0) ? -N : N; // facing the camera
}
)HLSL";

// One window's light on the surfaces, a quad over the screen box of its beam (and of its glow): A the patch, R the glow, collected in a picture of
// their own
const char kBeamSource[] = R"HLSL(
sampler2D sShadow : register(s1); // depth along the sun's ray from the window's plane
sampler2D sBars : register(s2);   // R open glass, G the opening has a picture, B the share of it that is open
sampler2D sRoof : register(s3);   // R open to the sun outside
sampler2D sReach : register(s4);  // R how freely the window's light gets to a place of its storey, G its sill's height / 5 m
sampler2D sOpen : register(s5);   // OpenPS
float4 cAcross : register(c16);   // SunWindows::GlowSums
float4 cAlong : register(c17);
float4 cFall : register(c18);
// how much of the sun gets past what stands in a window's light. q: where the pixel's ray crosses the opening (shares of it), sz: the opening (m), t: metres
// along the ray, g: how t changes for a metre along the opening on the pixel's own surface, so that a floor does not shade itself
float Past(float2 q, float2 sz, float t, float2 g) {
    const float span = cShadow.y;
    const float bias = 0.02 + dot(abs(g), max(0.008, sz / kPic)); // (a wide opening has wide texels: with less than one of them a wall beside a 9 m one had stripes)
    const float wide = 0.012 + cShadow.w * t;
    float n = 0.0, sum = 0.0;
    [unroll] for (int k = 0; k < 12; k++) { // is there anything, and how far from the surface
        float2 o = Vogel(k, 12.0) * wide;
        float z = tex2Dlod(sShadow, float4((cSlot.xy + clamp(q + o / sz, 0.5 / kPic, 1.0 - 0.5 / kPic)) / kSlots, 0.0, 0.0)).r;
        float tb = z * span;
        float b = max(step(tb + bias, t + dot(g, o)) * step(z, 0.99999), step(z, 0.0012)); // (0 to 0.001: something outside, which shuts the window for the things right at its glass too)
        n += b;
        sum += b * tb;
    }
    [branch] if (n < 0.5) return 1.0;
    const float w = clamp(cShadow.w * (t - sum / n), 0.01, wide); // sharp where the object touches the floor, softer away from it
    float acc = 0.0;
    [unroll] for (int j = 0; j < 16; j++) {
        float2 o = Vogel(j, 16.0) * w;
        float2 p = clamp(q + o / sz, 0.0, 1.0) * kPic - 0.5, f = frac(p), b0 = max(floor(p) + 0.5, 0.5), b1 = min(floor(p) + 1.5, kPic - 0.5);
        float ref = max((t + dot(g, o) - bias) / span, 0.0012);
        float4 z = float4(tex2Dlod(sShadow, float4((cSlot.xy + float2(b0.x, b0.y) / kPic) / kSlots, 0, 0)).r, tex2Dlod(sShadow, float4((cSlot.xy + float2(b1.x, b0.y) / kPic) / kSlots, 0, 0)).r,
                          tex2Dlod(sShadow, float4((cSlot.xy + float2(b0.x, b1.y) / kPic) / kSlots, 0, 0)).r, tex2Dlod(sShadow, float4((cSlot.xy + float2(b1.x, b1.y) / kPic) / kSlots, 0, 0)).r);
        float4 s = step(ref, z);
        acc += lerp(lerp(s.x, s.y, f.x), lerp(s.z, s.w, f.x), f.y);
    }
    return acc / 16.0;
}

float4 main(float2 uv : TEXCOORD0) : COLOR {
    const float dz = tex2Dlod(sDepth, float4(uv, 0, 0)).r;
    const bool ground = dz <= 0.99999; // (the sky has no surface)
    const float3 P = At(uv, max(1.0 - dz, 0.00002));
    const float4 P1 = float4(P, 1.0);
    const float t = cN.w - dot(cN.xyz, P), deep = t * cOut.w; // distance along the sun's ray to the opening's plane, and straight in from it
    const float2 sz = cX.zw, at = float2(dot(P1, cU), dot(P1, cV));
    const float su = at.x + t * cX.x, sv = at.y + t * cX.y;
    // the patch: the opening's rectangle with a soft edge, wider away from the window as the sun is no point. It starts out in the room, not on
    // the window's own frame, and fades out before its reach ends
    const float e = 1.4 * cSun.w + cShadow.w * max(t, 0.0);
    const float4 ed = Edge(t), in4 = float4(su - ed.x, sv - ed.y, ed.z - su, ed.w - sv); // (m inside each of its sides)
    float h = 0.0;
    [branch] if (ground && min(min(in4.x, in4.y), min(in4.z, in4.w)) > -0.5 * e && deep > 0.04 && t < cEye.w) { // (most of the outline is out of its light)
        h = Rim(in4.x, e) * Rim(in4.y, e) * Rim(in4.z, e) * Rim(in4.w, e) * Ease((deep - 0.04) / 0.14) * (1.0 - Ease((t / cEye.w - 0.75) / 0.25));
        [branch] if (h > 0.001) {
            // the bars (already as soft as the set edge) and the roof's line, softer the farther the light has come
            const float2 q = float2(su, sv) / sz, a = (0.004 + 0.5 * cShadow.w * max(t, 0.0)) / sz;
            float2 bars = 0.0;
            float roof = 0.0;
            [unroll] for (int k = 0; k < 12; k++) bars += tex2Dlod(sBars, float4((cSlot.xy + clamp(q + a * Vogel(k, 12.0), 0.008, 0.992)) / kSlots, 0.0, 0.0)).rg / 12.0;
            [unroll] for (int m = 0; m < 5; m++) roof += 0.2 * tex2Dlod(sRoof, float4((cSlot.xy + clamp(q + (a + 0.35 * cSun.w / sz) * Vogel(m, 5.0), 0.008, 0.992)) / kSlots, 0.0, 0.0)).r;
            h *= lerp(1.0, bars.r, bars.g) * lerp(1.0, roof, cOut.x); // (a window with no picture is a plain patch)
            [branch] if (cShadow.x > 0.5 && h > 0.001) { // (the bars and the roof may have stopped it all)
                const float3 N = NormalAt(uv, P);
                const float dn = dot(N, cSun.xyz);
                const float2 g = clamp(float2(dot(N, cU.xyz), dot(N, cV.xyz)) / ((dn < 0.0) ? min(dn, -0.05) : max(dn, 0.05)), -4.0, 4.0);
                h *= Past(q, sz, t, g);
            }
        }
        h *= cShadow.z;
    }
    // the glow: the light the patch scatters, one soft blob round the middle of the beam, round on the floor or stretched along the sun's path (SunWindows::GlowOf)
    float glow = 0.0;
    const float2 off = float2(dot(P1, cAcross), dot(P1, cAlong));
    const float gd = dot(off, off);
    [branch] if (ground && cHalo.x > 0.0 && t > 0.0 && gd < 1.0) {
        float fo = 1.0 - gd;
        fo = fo * fo * fo; // (falls like a bell and meets zero without an edge)
        fo *= 1.0 - Ease(dot(P1, cFall)); // where the beam itself lands no more
        fo *= Ease((deep - 0.02) / 0.16); // (up to the wall the window is in)
        fo *= saturate((cEdge.z - cEdge.x) / sz.x) * saturate((cEdge.w - cEdge.y) / sz.y); // (less of it is lit when the frame takes its share)
        // the window's room: how freely the light gets here, and between its floor and its ceiling
        const float2 rq = float2((at.x - 0.5 * sz.x) / 16.0 + 0.5, deep / 8.0);
        const float2 reach = tex2Dlod(sReach, float4((cSlot.xy + clamp(rq, float2(0.008, 0.016), float2(0.992, 0.984))) / kSlots, 0.0, 0.0)).rg;
        const float height = at.y + 5.0 * reach.g;
        fo *= lerp(1.0, reach.r * Ease((height + 0.45) / 0.3) * (1.0 - Ease(height / 2.9)), cOut.y); // (it comes up from the floor: less and less with the height)
        const float2 open = tex2Dlod(sOpen, float4((cSlot.x + kSlots.x * cSlot.y + 0.5) / (kSlots.x * kSlots.y), 0.5, 0.0, 0.0)).rg;
        glow = exp(6.0 * fo * lerp(open.r, open.g, cShadow.x) * cShadow.z) - 1.0;
    }
    clip(glow + h - 1.0e-6); // (no light here: nothing to blend)
    return float4(glow, 0.0, 0.0, h);
}
)HLSL";

// How much of the sun gets to each window at all, one pixel for each: R past the roof and through its glass, G past what stands in its light too
const char kOpenSource[] = R"HLSL(
sampler2D sShadow : register(s1);
sampler2D sBars : register(s2);
sampler2D sRoof : register(s3);
float4 main(float2 uv : TEXCOORD0) : COLOR {
    const float n = floor(uv.x * kSlots.x * kSlots.y), row = floor((n + 0.5) / kSlots.x);
    const float2 slot = float2(n - row * kSlots.x, row);
    float2 open = 0.0;
    [unroll] for (int k = 0; k < 8; k++) {
        const float4 at = float4((slot + 0.5 + 0.46 * Vogel(k, 8.0)) / kSlots, 0.0, 0.0);
        open += 0.125 * lerp(1.0, tex2Dlod(sRoof, at).r, cOut.x) * float2(1.0, step(0.002, tex2Dlod(sShadow, at).r));
    }
    const float2 share = tex2Dlod(sBars, float4((slot + 0.5) / kSlots, 0.0, 0.0)).gb;
    return float4(open * sqrt(lerp(1.0, share.y, share.x)), 0.0, 1.0); // (a mostly solid opening, a door with a narrow glass, gives little)
}
)HLSL";

// A lit room's light out of one window, added to the picture: a quad over the screen box of its cone. The light comes from where the room's lamps are
// (cSun.xyz, from the camera), spreads out from there through the opening and thins with the distance; cSun.w is how wide the source is, so its edges are
// crisp near the window and ever softer farther out
const char kLampSource[] = R"HLSL(
sampler2D sShadow : register(s1); // cShadow.y - cShadow.z / (m from the lamp's plane), 1 nothing in the way, under kShut something on the room's side
sampler2D sBars : register(s2);
sampler2D sScene : register(s6);
// here cN, cU, cV: a place's distance past the opening and its metres along the width and up; cX: xy the lamp's own, zw the opening's size; cSlot.z m from the
// lamp to the opening; cShadow.w how far the light is followed
static const float kShut = 0.0016;
float Seen(float2 q, float2 sz, float w, float2 g) { // the share of the source a place sees past what stands in the way
    const float back = cSlot.z, bias = 0.03 + dot(abs(g), max(0.008, sz / kPic));
    const float wide = cSun.w * (w - back) / w + 0.008;
    float n = 0.0, sum = 0.0;
    [unroll] for (int k = 0; k < 8; k++) {
        const float2 o = Vogel(k, 8.0) * (wide * 1.15); // (a little past the soft edge: a place with all of them shut is in the full shade)
        const float z = tex2Dlod(sShadow, float4((cSlot.xy + clamp(q + o / sz, 0.5 / kPic, 1.0 - 0.5 / kPic)) / kSlots, 0.0, 0.0)).r;
        const float at = (z < kShut) ? back : cShadow.z / max(cShadow.y - z, 0.00001);
        const float b = step(at + bias, w + dot(g, o)) * step(z, 0.99999);
        n += b;
        sum += b * at;
    }
    float acc = (n < 0.5) ? 16.0 : 0.0;
    [branch] if (abs(n - 4.0) < 3.75) {
    const float at = sum / n, r = clamp(cSun.w * (w - at) / w * back / at, 0.006, wide); // (sharp close behind what stands there, softer away from it)
    [unroll] for (int j = 0; j < 16; j++) {
        const float2 o = Vogel(j, 16.0) * r;
        const float2 p = clamp(q + o / sz, 0.0, 1.0) * kPic - 0.5, f = frac(p), b0 = max(floor(p) + 0.5, 0.5), b1 = min(floor(p) + 1.5, kPic - 0.5);
        const float ref = max(cShadow.y - cShadow.z / max(w + dot(g, o) - bias, back), kShut);
        const float4 z = float4(tex2Dlod(sShadow, float4((cSlot.xy + float2(b0.x, b0.y) / kPic) / kSlots, 0, 0)).r, tex2Dlod(sShadow, float4((cSlot.xy + float2(b1.x, b0.y) / kPic) / kSlots, 0, 0)).r,
                                tex2Dlod(sShadow, float4((cSlot.xy + float2(b0.x, b1.y) / kPic) / kSlots, 0, 0)).r, tex2Dlod(sShadow, float4((cSlot.xy + float2(b1.x, b1.y) / kPic) / kSlots, 0, 0)).r);
        const float4 s = step(ref, z);
        acc += lerp(lerp(s.x, s.y, f.x), lerp(s.z, s.w, f.x), f.y);
    }
    }
    return acc / 16.0;
}
// (each step only where the one before it left light: most of a window's box on the screen is outside its light)
float4 main(float2 uv : TEXCOORD0) : COLOR {
    const float dz = tex2Dlod(sDepth, float4(uv, 0, 0)).r;
    const float3 P = At(uv, max(1.0 - dz, 0.00002));
    const float back = cSlot.z, t = dot(cN.xyz, P) + cN.w, w = max(back + t, 0.01), f = saturate(t / w);
    const float2 sz = cX.zw, at = lerp(float2(dot(P, cU.xyz) + cU.w, dot(P, cV.xyz) + cV.w), cX.xy, f); // where the line to the lamp crosses the opening
    const float e = 0.03 + 2.0 * cSun.w * f;
    float h = Rim(at.x, e) * Rim(sz.x - at.x, e) * Rim(at.y, e) * Rim(sz.y - at.y, e) * Ease((t - 0.04) / 0.14) * (1.0 - Ease((t / cShadow.w - 0.4) / 0.6)) * step(dz, 0.99999);
    const float3 to = cSun.xyz - P;
    const float d2 = max(dot(to, to), 0.04), d = sqrt(d2), top = max(cCol.r, max(cCol.g, cCol.b)) / d2;
    clip(h * top - 0.006); // (kLampLeast)
    float4 give = 0.0;
    [branch] if (h * top > 0.006) {
    // the most the surface can take of it: what is given below is never over h * takes. Under cPix.z the picture's 8 bits do not change, grain and all
    const float3 under = tex2Dlod(sScene, float4(uv, 0.0, 0.0)).rgb;
    const float most = max(under.r, max(under.g, under.b)), takes = top * (most * 0.55 / (0.14 + most) + 0.008);
    [branch] if (h * takes > cPix.z) {
    const float2 q = at / sz;
    const float r = 0.004 + cSun.w * f, melt = smoothstep(0.06, 0.2, r);
    const float2 pic = tex2Dlod(sBars, float4((cSlot.xy + 0.5) / kSlots, 0.0, 0.0)).gb; // (G and B are the same all over a slot: PaintBars)
    float bars = 0.0;
    [branch] if (pic.x > 0.5 && melt < 1.0) {
        [unroll] for (int k = 0; k < 8; k++) bars += tex2Dlod(sBars, float4((cSlot.xy + clamp(q + r / sz * Vogel(k, 8.0), 0.008, 0.992)) / kSlots, 0.0, 0.0)).r / 8.0;
    }
    h *= lerp(1.0, lerp(bars, pic.y, melt), pic.x); // (far out the bars have melted into the light: their mean, not a dozen copies of each)
    [branch] if (h * takes > cPix.z) {
    const float3 N = NormalAt(uv, P);
    const float dn = dot(N, to) / d;
    h *= saturate(dn);
    [branch] if (h * top > 0.006 && h * takes > cPix.z) {
    [branch] if (cShadow.x > 0.5) {
        const float2 g = clamp(w * w / (back * d) * float2(dot(N, cU.xyz), dot(N, cV.xyz)) / max(dn, 0.02), -6.0 * w / back, 6.0 * w / back);
        h *= Seen(q, sz, w, g);
    }
    // on a surface the light takes the surface's own colour, read from the picture: the darker it is there now, the less of the light it gives back
    const float3 light = cCol.rgb * (h / d2);
    const float m = max(light.r, max(light.g, light.b));
    const float3 gives = light * ((1.0 - exp(-m)) / max(m, 0.0001)) * (under * 0.55 / (0.14 + most) + 0.008);
    give.rgb = max(gives + (Grain(uv / cPix.xy) - 0.5) / 255.0 * saturate(400.0 * max(gives.r, max(gives.g, gives.b))), 0.0);
    }
    }
    }
    }
    return give;
}
)HLSL";

// What the windows gave, put on the picture. The patches come joined (two soft edges side by side add up, two windows on one spot never double), the glows as
// a soft maximum (one window's glow comes out as it is, two close ones flow together and are not added up)
const char kLightSource[] = R"HLSL(
sampler2D sLight : register(s5);
sampler2D sScene : register(s6); // the picture so far
// The colour of a dark surface round a pixel: the mean of the places `reach` of the screen's height away that are as dark, lie as deep and have much the same
// colour (w how many). near: how bright whatever lies as deep there is, whatever its colour
float4 Round(float2 uv, float3 own, float n, float reach, float count, out float near) {
    float4 sum = 0.0;
    float2 all = float2(max(own.r, max(own.g, own.b)), 1.0);
    [loop] for (float k = 0.0; k < count; k++) {
        const float2 q = uv + reach * float2(cPix.x / cPix.y, 1.0) * Vogel(k, count);
        const float3 s = tex2Dlod(sScene, float4(q, 0.0, 0.0)).rgb, d = abs(s - own);
        const float its = max(s.r, max(s.g, s.b)), most = max(its, max(own.r, max(own.g, own.b))), level = step(abs(Near(q) - n), 0.03 * n);
        all += float2(its, 1.0) * level;
        sum += float4(s, 1.0) * (1.0 - smoothstep(0.10, 0.18, its)) * level * saturate(2.0 - max(d.r, max(d.g, d.b)) / (2.0 / 255.0 + 0.3 * most));
    }
    near = all.x / all.y;
    return sum;
}
// The share of the light a surface of brightness y takes besides
float Share(float y) { return 40.0 / 255.0 * min(pow(y * 5.0, 0.8), 1.25); }
float4 main(float2 uv : TEXCOORD0) : COLOR {
    const float4 c = tex2Dlod(sLight, float4(uv, 0.0, 0.0));
    const float lit = saturate(c.a), glows = log(1.0 + max(c.r, 0.0)) / 6.0 * cHalo.x;
    clip(lit + glows - 0.0005);
    const float ndl = saturate(dot(NormalAt(uv, Recon(uv)), cSun.xyz)), sun = max(cSun.y, 0.0);
    // the glow joins the patch without a crease: it fills what the patch leaves, and lights every side of a thing (its light comes from all over the floor)
    const float glow = glows * (1.0 - lit) * sun * (0.5 + 0.5 * ndl) / (0.5 + 0.5 * sun);
    const float top = max(cCol.r, max(cCol.g, cCol.b)), strong = (top - min(cCol.r, min(cCol.g, cCol.b))) / max(top, 0.0001);
    const float3 warm = lerp(float3(1.0, 1.0, 1.0), float3(1.25, 0.85, 0.4), saturate(cPix.w) * (1.0 - saturate((strong - 0.15) * 2.5))); // (only the glow takes the golden tint, which fades as the sun's own colour turns strong: a pink dawn stays pink)
    const float grain = (Grain(uv / cPix.xy) - 0.5) * (2.0 / 255.0); // (half a shade either way: a slow fall of the light shows no steps)
    float3 beam = cCol.rgb * ndl;
    const float m = max(beam.r, max(beam.g, beam.b));
    beam *= ((m > 1.0) ? 3.0 - 2.0 * exp(0.5 - 0.5 * m) : m) / max(m, 0.0001); // (over 1 it grows ever slower, to 3 at most, and all its colours alike: cut one by one at 1, a bright sun turned white and more brightness did nothing)
    const float3 under = tex2Dlod(sScene, float4(uv, 0.0, 0.0)).rgb;
    const float most = max(under.r, max(under.g, under.b));
    [branch] if (cOut.z > 0.5) { // the moon's light, added. A dark room is nearly black and one step of 8 bits is a fifth of it: the light brings out what colour there is, and gives ever
                                 // less to what is bright already, so a room that is not dark is not lit up by the moon
        const float3 give = cCol.rgb * (ndl * lit + glow);
        return float4(max(give * (under * 0.06 / (0.06 + most) + 0.005) + grain * saturate(4.0 * give), 0.0), 1.0);
    }
    // the picture times the light, and a share of the light itself: a floor too dark for that to show still takes some. The share takes the surface's own colour
    // and grows nearly as fast as its brightness, so what is on the surface stays as clear in the sun as beside it (the game brightens the dark tones of the
    // finished picture, x * 1.4 / (x + 0.4): grass that looks middling is nearly black here, and with a share as large on its dark blades as on its light ones it
    // turned one flat green).
    // Under a dark surface, how much is right is a matter of the place and not of the pixel: how much the places round it take, times how much lighter or darker
    // than those the pixel is. Where the place is black for want of light (nothing near is bright either), it takes far more, or the patch would end where the
    // room's own light does: in its colour, if it has one, such as grass, and not a grey veil. One pixel of so dark a thing says little of its colour (one step
    // of 8 bits is half of it: green dots and grey ones side by side), so both are read off the places round it
    const float3 light = max(beam * lit + cCol.rgb * glow * warm, 0.0);
    const float dark = (1.0 - smoothstep(0.10, 0.18, most)) * smoothstep(0.008, 0.025, max(light.r, max(light.g, light.b))); // (in the faint skirts of the glow the share is under a step of 8 bits: nothing round the pixel is read)
    const float3 kLuma = float3(0.299, 0.587, 0.114);
    const float y = max(dot(under, kLuma), 1.0 / 255.0);
    float3 gives = Share(y) * lerp(1.0, min(under / y, 2.5), 0.85);
    [branch] if (dark > 0.0) {
        const float n = Near(uv);
        float near;
        const float4 own = float4(under, 1.0), wide = Round(uv, under, n, 0.0055, 20.0, near) + own;
        const float3 mean = wide.rgb / wide.w;
        const float top = max(mean.r, max(mean.g, mean.b)), enough = smoothstep(5.0 / 255.0, 15.0 / 255.0, top);
        const float3 hue = mean / max(top, 0.25 / 255.0);
        float3 one = under; // the pixel itself, once 8 bits say enough of it
        [branch] if (enough < 1.0 && top > 0.75 / 255.0) { // (under that `pattern` is 1 whatever it is)
            float unused;
            const float4 spot = Round(uv, under, n, 0.0009, 6.0, unused) + own;
            one = lerp(spot.rgb / spot.w, under, enough);
        }
        const float hued = (1.0 - min(hue.r, min(hue.g, hue.b))) * smoothstep(0.15 / 255.0, 0.7 / 255.0, top);
        const float pattern = lerp(1.0, clamp(max(one.r, max(one.g, one.b)) / max(top, 0.25 / 255.0), 0.3, 2.0), smoothstep(0.75 / 255.0, 6.0 / 255.0, top));
        const float3 tint = lerp(1.0, min(hue / max(dot(hue, kLuma), 0.1), 2.5), 0.85);
        const float3 black = lerp(28.0 / 255.0 * lerp(1.0, tint, smoothstep(1.0 / 255.0, 6.0 / 255.0, top)), lerp(hue, 1.0, 0.2) * (84.0 / 255.0), hued);
        const float has = max(smoothstep(0.015, 0.1, top), smoothstep(0.05, 0.11, near)); // 0 black for want of light .. 1 a dark thing in a lit place
        gives = lerp(gives, lerp(black, Share(max(dot(mean, kLuma), 1.0 / 255.0)) * tint, has) * pattern, dark);
    }
    const float3 share = light / max(1.0, max(light.r, max(light.g, light.b))) * gives;
    const float4 full = float4(under * (1.0 + light) + share, 0.0), all = float4(full.rgb, max(full.r, max(full.g, full.b))), knee = max(float4(under, most), 0.62), room = max(0.94 - knee, 0.0001);
    const float4 soft = (all > knee) ? knee + room * (1.0 - exp(-(all - knee) / room)) : all;
    // (toward white it grows ever slower: cut at 1, a pale floor and a white rug in the sun lost their pattern. Half of it each colour by itself, which alone turned a
    // brown floor yellow, and half all three alike, which alone turned it salmon. What the scene has over 1 already stays, and nothing comes out darker)
    return float4(max(lerp(soft.rgb, full.rgb * soft.a / max(all.a, 0.0001), 0.5), under) + grain * 0.5, 1.0);
}
)HLSL";

ShaderCache::Id AddShader(const char* tag, std::string src, const char* name, const char* target = "ps_3_0") {
    ShaderCache::Desc d;
    d.tag = tag;
    d.source = src;
    d.sourceName = name;
    d.entry = "main";
    d.target = target;
    d.flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    d.priority = 1;
    return ShaderCache::Add(std::move(d));
}
const ShaderCache::Id kBeamPsId = AddShader("SunRays BeamPS", std::string(kCommon) + kSurface + kBeamSource, "sun_rays_beam.hlsl");
const ShaderCache::Id kOpenPsId = AddShader("SunRays OpenPS", std::string(kCommon) + kOpenSource, "sun_rays_open.hlsl");
const ShaderCache::Id kLampPsId = AddShader("SunRays LampPS", std::string(kCommon) + kSurface + kLampSource, "sun_rays_lamp.hlsl");
const ShaderCache::Id kLightPsId = AddShader("SunRays LightPS", std::string(kCommon) + kSurface + kLightSource, "sun_rays_light.hlsl");

// The air in a window's beam, for the light shafts and the dust alike: how much of the window's light gets to a place of it. The window's pictures (its bars, what
// stands in its light, the roof) say so; nothing is lit where the patch itself would not be. A place: metres across and up the opening where its ray crosses
// that, and t metres along the ray past it. slot: xy the window's slot, zw the opening's size
const char kAirSource[] = R"HLSL(
sampler2D sDepth : register(s0);
sampler2D sShadow : register(s1);
sampler2D sBars : register(s2);
sampler2D sRoof : register(s3);
float4 cDust : register(c16); // x the dust's clock, y how uneven the haze is, w the sway's clock
float4 cSway : register(c17); // x how far the beam sways, y pixels of the scene to one of the shafts' picture

float Hash3(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}
// value noise: smooth blobs about a cell across
float Blobs(float3 x) {
    float3 i = floor(x), f = frac(x);
    f = f * f * (3.0 - 2.0 * f);
    float a = lerp(lerp(Hash3(i), Hash3(i + float3(1, 0, 0)), f.x), lerp(Hash3(i + float3(0, 1, 0)), Hash3(i + float3(1, 1, 0)), f.x), f.y);
    float b = lerp(lerp(Hash3(i + float3(0, 0, 1)), Hash3(i + float3(1, 0, 1)), f.x), lerp(Hash3(i + float3(0, 1, 1)), Hash3(i + float3(1, 1, 1)), f.x), f.y);
    return lerp(a, b, f.z);
}

// the beam wanders at random as it goes: its sides drift by smooth noise along its length and in time (no regular back and forth), more the
// farther it has come from the window; each opening has its own seed, so the beams do not move together
float2 Sway(float2 at, float t, float2 slot) {
    [branch] if (cSway.x > 0.0001) { // (with the sway at 0 the three noise lookups are skipped)
        float wv = cDust.w * 0.45;
        float seed = slot.x + 8.0 * slot.y;
        float wa = (0.03 + 0.09 * saturate(t / 2.5)) * cSway.x * 2.0;
        at.x += (Blobs(float3(t * 1.1, wv, seed)) + 0.5 * Blobs(float3(t * 2.7 + 5.0, wv * 1.9, seed + 3.0)) - 0.75) * wa;
        at.y += (Blobs(float3(t * 0.9 + 9.0, wv * 0.8, seed + 7.0)) - 0.5) * 0.08 * saturate(t / 2.0) * cSway.x;
    }
    return at;
}
float Within(float2 at, float t) {
    float ew = 0.04 + 0.14 * saturate(t / 3.0); // the edges are crisp at the window and soften deeper into the room
    const float4 ed = Edge(t);
    return Ease((at.x - ed.x) / ew) * Ease((ed.z - at.x) / ew) * Ease((at.y - ed.y) / ew) * Ease((ed.w - at.y) / ew);
}
float Open(float2 at, float t, float4 slot, float2 has) { // has: x a shadow picture, y the roof picture
    float4 uv = float4((slot.xy + clamp(at / slot.zw, 0.008, 0.992)) / kSlots, 0.0, 0.0);
    float4 bt = tex2Dlod(sBars, uv);
    float open = lerp(1.0, bt.r, bt.g) * lerp(1.0, tex2Dlod(sRoof, uv).r, has.y) * Within(at, t);
    float z = tex2Dlod(sShadow, uv).r; // furniture and walls stand in the shaft too (a soft test: a hard one flips from sample to sample and speckles a thin beam)
    open *= lerp(1.0, max(Ease((z * cShadow.y - t) / 0.12 + 0.5), step(0.99999, z)) * step(0.0012, z), has.x);
    return open * Ease(t / 0.5) * Ease((cEye.w - t) / 2.0);
}
)HLSL";

// The light shafts: one draw per opening over the screen box of its beam. The beam is the opening swept along the sun's direction for the
// reach; the view ray of each pixel crosses it over an interval worked out exactly (every test is linear along the ray), the light is looked up a few times
// inside it, and the lit length is turned into a glow with a forward-scattering phase
const char kGodSource[] = R"HLSL(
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
    float d = max(1.0 - tex2D(sDepth, uv).r, 0.00002);
    float4 n4 = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    float4 w = float4(dot(cInv[0], n4), dot(cInv[1], n4), dot(cInv[2], n4), dot(cInv[3], n4));
    float3 Dv = w.xyz / w.w; // (from the camera)
    float smax = length(Dv);
    Dv = Dv / max(smax, 1.0e-4);
    float t0 = cN.w;
    float t1 = -dot(cN.xyz, Dv);
    float u0 = cU.w + t0 * cX.x;
    float u1 = dot(Dv, cU.xyz) + t1 * cX.x;
    float v0 = cV.w + t0 * cX.y;
    float v1 = dot(Dv, cV.xyz) + t1 * cX.y;
    float s0 = 0.0;
    float s1 = smax;
    Clip(t0, t1, 0.05, cEye.w, s0, s1);
    Clip(u0, u1, (cX.x > 0.0) ? 0.0 : cEdge.x, (cX.x < 0.0) ? cX.z : cEdge.z, s0, s1); // (Within takes the rest)
    Clip(v0, v1, (cX.y > 0.0) ? 0.0 : cEdge.y, (cX.y < 0.0) ? cX.w : cEdge.w, s0, s1);
    float len = max(s1 - s0, 0.0);
    float jit = Grain(floor(uv / cPix.xy / cSway.y)); // (each of nine neighbours takes its samples elsewhere; the picture is spread over nine when it is added)
    float acc = 0.0;
    [branch] if (len > 0.0) {
        [loop] for (int k = 0; k < 16; k++) {
            float s = s0 + len * ((k + jit) / 16.0);
            float t = t0 + t1 * s;
            acc += Ease(0.25 + s / 3.0) * Open(Sway(float2(u0 + u1 * s, v0 + v1 * s), t, cSlot.xy), t, float4(cSlot.xy, cX.zw), float2(cShadow.x, cOut.x)); // (thin right before the camera: from inside a beam the whole view went milky)
        }
    }
    clip(acc - 1.0e-9); // (no beam here: nothing to blend)
    [branch] if (cDust.y > 0.0001 && acc > 0.0) { // the haze is a little thicker here and thinner there, in wisps that drift with the dust (the motes themselves: DustVS)
        float thick = -0.5;
        [loop] for (int j = 0; j < 4; j++) {
            float3 X = cEye.xyz + Dv * (s0 + len * ((j + jit) / 4.0));
            thick += 0.15 * Blobs(X * float3(1.7, 2.6, 1.7) + float3(0.05, -0.03, 0.04) * cDust.x) + 0.1 * Blobs(X * 4.1 - float3(0.04, 0.07, 0.03) * cDust.x);
        }
        acc *= 1.0 + cDust.y * thick;
    }
    float amount = acc * len / 16.0 * cShadow.z;
    float cs = dot(Dv, cSun.xyz);
    float g = 0.5; // (seen well against the light, and hardly with the light behind the camera, where it was a grey film over the floor)
    float hg = (1.0 - g * g) / pow(abs(1.0 + g * g - 2.0 * g * cs), 1.5);
    float phase = 0.3 + 0.32 * hg;
    float glow = 1.0 - exp(-amount * cCol.w * phase);
    return float4(cCol.rgb * glow, 0.0);
}
)HLSL";
const ShaderCache::Id kGodPsId = AddShader("SunRays GodraysPS", std::string(kCommon) + kAirSource + kGodSource, "sun_rays_godrays.hlsl");

// The shafts' small picture spread over the scene: nine of its pixels weigh in by their distance (a smooth curve,
// without the squares a bilinear read leaves) and by how near their surface is to this pixel's, so a shaft does not bleed over the edge of what stands before it
const char kUpSource[] = R"HLSL(
sampler2D sDepth : register(s0);
sampler2D sSmall : register(s5);
sampler2D sSoft : register(s4); // the same picture, read smoothly
float4 cSz : register(c18); // xy the scene in pixels of the small picture, zw one over the small picture's size
float Far(float2 q) { // the distance in front of the camera
    float4 n4 = float4(q.x * 2.0 - 1.0, 1.0 - q.y * 2.0, max(1.0 - tex2Dlod(sDepth, float4(q, 0.0, 0.0)).r, 0.00002), 1.0);
    return 1.0 / max(abs(dot(cInv[3], n4)), 1.0e-6);
}
float4 main(float2 uv : TEXCOORD0) : COLOR {
    float2 p = uv * cSz.xy, m = floor(p) + 0.5, f = p - m;
    float2 w[3];
    w[0] = 0.5 * (0.5 - f) * (0.5 - f);
    w[1] = 0.75 - f * f;
    w[2] = 0.5 * (0.5 + f) * (0.5 + f);
    float3 any = 0.0; // (four reads, each at the corner where four of its pixels meet, take in all nine)
    [unroll] for (int j = 0; j < 4; j++) any += tex2Dlod(sSoft, float4((m + float2(j % 2, j / 2) - 0.5) * cSz.zw, 0.0, 0.0)).rgb;
    const float most = max(any.r, max(any.g, any.b));
    clip(most - 1.0e-9); // (no beam near this pixel: nothing to add)
    float3 acc = 0.0;
    [branch] if (most > 0.0) {
        float d0 = Far(uv), sum = 0.0;
        [unroll] for (int y = 0; y < 3; y++)
            [unroll] for (int x = 0; x < 3; x++) {
                float2 at = m + float2(x - 1, y - 1);
                float k = w[x].x * w[y].y * (0.002 + saturate(1.0 - 12.0 * abs(Far(at / cSz.xy) / d0 - 1.0)));
                acc += k * tex2Dlod(sSmall, float4(at * cSz.zw, 0.0, 0.0)).rgb;
                sum += k;
            }
        acc /= sum;
    }
    return float4(max(acc + (Grain(uv / cPix.xy) - 0.5) / 255.0 * step(0.0005, max(acc.r, max(acc.g, acc.b))), 0.0), 0.0);
}
)HLSL";
const ShaderCache::Id kUpPsId = AddShader("SunRays UpPS", std::string(kCommon) + kUpSource, "sun_rays_up.hlsl");

// The dust: motes that hang in the air of each beam, every one a small soft speck over the picture. A mote has its place in the room and keeps it whatever the
// camera does. They are dealt out straight in from the opening, one every cA.w metres, and across it by chance; the beam leans with the sun, so one that leaves
// it at a side comes in at the other, where there is no light yet. Slow currents of air carry them, a wide one shared by the motes round a place and a small
// one of each mote's own, and they turn: now and then one catches the light. The air is thicker with them in some places than in others, nearly all are barely
// there and one in ten is bright: as many specks spread evenly, or as bright as one another, are snow
const char kDustVsSource[] = R"HLSL(
float3 cView[3] : register(c0);  // from a place counted from the camera to the picture: across, up, and the way in front of the camera
float4 cScreen : register(c3);   // xy two pixels of the picture's width and height, z pixels to a radian, w the share of the motes that shows
float4 cSun : register(c4);      // xyz toward the light, w a common mote's size (m)
float4 cWide : register(c5);     // xyz the wide currents' clocks, w the clock of the motes' own ways and turns (0..1)
float4 cSmall : register(c6);    // xyz the smaller currents' clocks, w how far the air has drifted (m)
float4 cA : register(c7);        // the opening's lower corner, from the camera; w metres straight in from one mote to the next
float4 cU : register(c8);        // the way across it, w its width
float4 cV : register(c9);        // the way up it, w its height
float4 cIn : register(c10);      // straight in from it, w metres along the light's ray for each of those
float4 cSlide : register(c11);   // xy how far the beam slides across and up for a metre straight in, zw the window's slot
float4 cOwn : register(c12);     // x its first mote, y what sets its motes apart from another window's, z the shadow picture on, w the roof picture on
float4 cCol : register(c13);     // the light's colour x its brightness, w the smallest speck's radius in pixels, squared
struct Mote {
    float4 p : POSITION;
    float4 at : TEXCOORD0;    // xy the place on the speck (1 at its edge), zw cOwn.zw
    float4 beam : TEXCOORD1;  // xy where its ray crosses the opening (m), z metres along the ray, w the way in front of the camera
    float4 slot : TEXCOORD2;  // the window's slot and size
    float4 light : TEXCOORD3; // w how far it is out of focus
};
Mote main(float3 v : POSITION) {
    Mote o = (Mote)0;
    o.p = float4(0.0, 0.0, -1.0, 1.0); // (not drawn)
    const float i = floor((v.x + 0.5) / 3.0), corner = v.x - 3.0 * i;
    const float4 a = frac(float4(v.yz, v.yz * 251.0) + cOwn.y * float4(1.0, 7.0, 3.0, 5.0)), b = frac(float4(v.yz * 4093.0, (v.y + v.z) * 61.0, (v.y - v.z) * 977.0) + cOwn.y);
    // the air's currents: each way's push depends on the other two places alone, so they never crowd the motes together
    float3 q = float3(a.x * cU.w + cSmall.w, a.y * cV.w - 0.4 * cSmall.w, (i - cOwn.x + a.w) * cA.w);
    q += 0.1 * sin(q.yzx * float3(3.1, 2.7, 3.7) + cWide.xyz) + 0.035 * sin(q.zxy * float3(7.3, 6.1, 5.7) + cSmall.xyz) + 0.02 * sin(6.2832 * (b.xyz + cWide.w * float3(3.0, 4.0, 5.0)));
    const float2 s = frac((q.xy + cSlide.xy * q.z) / float2(cU.w, cV.w)) * float2(cU.w, cV.w), on = s - cSlide.xy * q.z;
    const float3 P = cA.xyz + cU.xyz * on.x + cV.xyz * on.y + cIn.xyz * q.z;
    const float w = dot(cView[2], P), away = length(P), thick = 0.5 + 0.25 * (sin(on.x * 2.3 + q.z * 1.4 + cWide.x) + sin(on.y * 2.9 - q.z * 1.9 + cWide.y));
    const float shown = saturate((cScreen.w * (0.4 + 1.2 * thick) - a.z) * 10.0); // (more dust brings in more of them, one after the other)
    if (shown <= 0.0 || w < 0.3 || q.z < 0.0) return o;
    // its size in the picture: never under what the pixels can hold still, and wider the more it is out of focus close to the camera; its light is spread over
    // that
    const float blur = 0.004 * cScreen.z * max(1.0 / w - 0.4, 0.0), least = blur * blur + cCol.w;
    const float size = cSun.w * (0.7 + 0.6 * b.w * b.w + 0.9 * pow(b.x, 12.0)) * cScreen.z / w;
    const float r = sqrt(size * size + least), share = pow(size / r, 1.8);
    // brighter toward the light, as dust is, and brightest while a flat side faces the right way
    const float phase = 0.3 + 0.7 * min(0.6975 / pow(1.3025 - 1.1 * dot(P, cSun.xyz) / away, 1.5), 4.0), turn = 0.5 + 0.5 * cos(6.2832 * (b.y + cWide.w * (4.0 + floor(5.0 * b.z))));
    const float3 light = cCol.rgb * (shown * phase * (0.02 + 0.98 * pow(b.w, 6.0)) * (0.6 + 0.4 * turn + 1.5 * pow(turn, 30.0)) * share * saturate((w - 0.3) / 0.5) * saturate((DUST_FAR - away) / 10.0));
    const float most = max(light.r, max(light.g, light.b));
    if (most < 0.0015) return o;
    o.at = float4((corner < 0.5) ? float2(0.0, 2.0) : float2((corner < 1.5) ? -1.7320508 : 1.7320508, -1.0), cOwn.zw); // (one triangle round the speck)
    const float2 at = o.at.xy * r;
    o.p = float4(dot(cView[0], P) + at.x * cScreen.x * w, dot(cView[1], P) + at.y * cScreen.y * w, 0.5 * w, w);
    o.beam = float4(s, q.z * cIn.w, w);
    o.slot = float4(cSlide.zw, cU.w, cV.w);
    o.light = float4(light * (0.55 * (1.0 - exp(-most / 0.55)) / most), blur * blur / (r * r)); // (none gets as bright as a lamp)
    return o;
}
)HLSL";
constexpr float kDustFar = 24.0f; // m from the camera: the dust has faded out by then
const ShaderCache::Id kDustVsId = AddShader("SunRays DustVS", std::format("#define DUST_FAR {:.1f}\n", kDustFar) + kDustVsSource, "sun_rays_dust_vs.hlsl", "vs_3_0");

const char kDustPsSource[] = R"HLSL(
sampler2D sScene : register(s6);
float4 main(float4 disc : TEXCOORD0, float4 beam : TEXCOORD1, float4 slot : TEXCOORD2, float4 light : TEXCOORD3, float2 pixel : VPOS) : COLOR {
    const float s = 1.0 - dot(disc.xy, disc.xy);
    clip(s);
    const float4 uv = float4((pixel + 0.5) * cPix.xy, 0.0, 0.0);
    const float far = 1.0 / max(abs(dot(cInv[3], float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, max(1.0 - tex2Dlod(sDepth, uv).r, 0.00002), 1.0))), 1.0e-6), t = beam.z;
    const float clear = Ease((far - beam.w) / 0.08);
    clip(clear - 0.0005);
    const float2 at = Sway(beam.xy, t, slot.xy);
    float lit = 0.0;
    [unroll] for (int k = 0; k < 6; k++) lit += Open(at + (0.015 + 0.5 * cShadow.w * t) * Vogel(k, 6.0), t, slot, disc.zw) / 6.0; // (over a few cm, so that a mote dims as it drifts into the shade)
    lit = min(lit, Within(beam.xy, t)); // (where the motes change sides none shows, however far the beam sways)
    // a speck shows against the dark, and hardly before a bright sky. Not as much against the dark as the numbers say: the game brightens the dark tones of the
    // finished picture (x * 1.4 / (x + 0.4)), 3.5 times at black, and there every faint mote shone like the few bright ones
    const float3 behind = tex2Dlod(sScene, uv).rgb;
    const float back = saturate(max(behind.r, max(behind.g, behind.b)));
    return float4(light.rgb * (clear * lit * lerp(s * s, 0.5 * Ease(1.2 * s), light.w) * lerp(0.3, 1.0, saturate(back * 4.0)) * (1.0 - 0.75 * back)), 0.0); // (out of focus it is an even disc)
}
)HLSL";
const ShaderCache::Id kDustPsId = AddShader("SunRays DustPS", std::string(kCommon) + kAirSource + kDustPsSource, "sun_rays_dust.hlsl");

// Roofs, overhangs, trees and all else outside, for one window: the game's own sun shadow map sampled along the sun's path from each point of the
// glass (one point just past the window, then further out); any blocked point closes it. The game's map
// covers a square round the camera only: a point outside it counts as open
const char kRoofSource[] = R"HLSL(
sampler2D sGame : register(s3); // (hardware compare)
float4 cA : register(c0);   // the opening's lower corner, w 1 for a glass door
float4 cAu : register(c1);  // its width
float4 cAv : register(c2);  // its height, w in metres
float4 cTo : register(c3);  // xyz toward the sun, w the depth bias
float4 cSm[3] : register(c4); // world -> the game's shadow map: u, v, depth rows
float4 main(float2 uv : TEXCOORD0) : COLOR {
    const float3 b0 = cA.xyz + uv.x * cAu.xyz + uv.y * cAv.xyz;
    const float tall = step(1.25, cAv.w);
    float open = 1.0;
    [unroll] for (int k = 0; k < 9; k++) {
        // k 0 and 1: right at the window, where the roof's shadow on the wall (the line on the outside) decides which part of the glass lets the sun in
        float3 sp = b0 + cTo.xyz * ((k == 0) ? 0.08 : ((k == 1) ? 0.3 : ((k == 2) ? 0.9 : 0.15 + 1.9 * (k - 3))));
        // a door (a tall opening, 1.25 m or more of glass: a door can be read as only part of its height): no sample is lower than 0.45 m over its bottom, or it
        // lands under the deck outside and the deck's shadow cuts the door
        sp.y = lerp(sp.y, max(sp.y, cA.y + 0.45), tall);
        float4 q = float4(dot(cSm[0], float4(sp, 1.0)), dot(cSm[1], float4(sp, 1.0)), dot(cSm[2], float4(sp, 1.0)) - cTo.w, 1.0);
        float3 edge = saturate((0.5 - abs(q.xyz - 0.5)) * float3(25.0, 25.0, 1000.0));
        float seen = tex2Dproj(sGame, q).r;
        // a door's own hood, frame and wall lie within 0.3 m of its glass: the game's shadow map there is the door's own shadow, so its nearest points do not
        // count (the one 0.9 m out does: without it an awning over the door let the sun through)
        if (k < 4 && k != 2) seen = max(seen, cA.w);
        open = min(open, lerp(1.0, seen, edge.x * edge.y * edge.z));
    }
    return float4(open, open, open, 1.0);
}
)HLSL";
const ShaderCache::Id kRoofPsId = AddShader("SunRays RoofPS", kRoofSource, "sun_rays_roof.hlsl");

// The same by night. The game's map is then made for its own night light, which does not stand where the moon does, so a place in the shade there says nothing of
// the moon. The map still knows how high everything is along that light: where the moon's way passes from under a surface to over it, it went through a roof
const char kMoonRoofSource[] = R"HLSL(
sampler2D sGame : register(s3); // (hardware compare)
float4 cA : register(c0);   // as in RoofPS
float4 cAu : register(c1);
float4 cAv : register(c2);
float4 cTo : register(c3);  // xyz toward the moon, w the depth bias
float4 cSm[3] : register(c4);
float4 cNight : register(c7); // xyz toward the light the map is made for
float Over(float3 p, out float known) { // 1 nothing over it, along the map's own light
    const float4 q = float4(dot(cSm[0], float4(p, 1.0)), dot(cSm[1], float4(p, 1.0)), dot(cSm[2], float4(p, 1.0)) - cTo.w, 1.0);
    const float3 edge = saturate((0.5 - abs(q.xyz - 0.5)) * float3(25.0, 25.0, 1000.0));
    known = edge.x * edge.y * edge.z;
    return tex2Dproj(sGame, q).r;
}
float4 main(float2 uv : TEXCOORD0) : COLOR {
    float3 b0 = cA.xyz + uv.x * cAu.xyz + uv.y * cAv.xyz;
    b0.y = lerp(b0.y, max(b0.y, cA.y + 0.45), step(1.25, cAv.w)); // (a door's lowest part: the deck outside is no roof)
    const float climb = cTo.y / max(cNight.y, 0.2);
    float open = 1.0, s = 0.15 + 0.2 * cA.w; // (past the hood and the frame of a door)
    [unroll] for (int k = 0; k < 32; k++) { // to 12 m, in steps that grow with the way: 0.16 m at the window, 0.7 m at the end
        const float ds = 0.15 + 0.045 * s;
        const float3 p = b0 + cTo.xyz * (s + 0.5 * ds), rise = cNight.xyz * (0.5 * ds * climb);
        float a, b, ka, kb;
        a = Over(p - rise, ka); // (over the middle of the step: as high as the moon's way comes into it, and as high as it leaves it)
        b = Over(p + rise, kb);
        open *= 1.0 - saturate(b - a) * ka * kb;
        s += ds;
    }
    return float4(open, open, open, 1.0);
}
)HLSL";
const ShaderCache::Id kMoonRoofPsId = AddShader("SunRays MoonRoofPS", kMoonRoofSource, "sun_rays_moon_roof.hlsl");

// What a solid object draws into a shadow picture with (only its depth counts): a vertex shader of version 3 needs one of version 3 beside it
const char kSolidSource[] = "float4 main() : COLOR { return 1.0; }";
const ShaderCache::Id kSolid2PsId = AddShader("SunRays SolidPS 2", kSolidSource, "sun_rays_solid.hlsl", "ps_2_0");
const ShaderCache::Id kSolid3PsId = AddShader("SunRays SolidPS 3", kSolidSource, "sun_rays_solid.hlsl");

constexpr UINT kConsts = 20; // the registers of the passes above

// The game's own sun shadow map (a depth texture at least 2048 square, bound at sampler 5 by the shadow-receiving draws) and the matrix that maps the world
// into it (those draws' vertex constants c0..c2, with c3 = 0 0 0 1). Both are read from the draws of the frame in progress, and the texture is
// held by a reference, given back before a device reset. Render thread only.
IDirect3DBaseTexture9* gGameShadow = nullptr;   // the texture seen at sampler 5 (AddRef'd)
IDirect3DBaseTexture9* gShadowChecked = nullptr; // the last texture looked at (so each is measured once; only its address)
float gVsC[16] = {};                             // the vertex constants c0..c3 as last set
float gSmat[12] = {};                            // the matrix in use for the roof test
bool gGotSmat = false;                           // this frame saw at least one candidate matrix
constexpr int kSmatCands = 8;
float gSmatC[kSmatCands][12] = {};               // every sane matrix the game set this frame (the game sets several, for other views)
int gSmatCN = 0;

D3D9Hooks::HookAction OnVsConstants(D3D9Hooks::DeviceContext&, UINT start, const float* data, UINT count) {
    if (start >= 4 || !data) return D3D9Hooks::HookAction::Continue;
    for (UINT r = start; r < start + count && r < 4; r++)
        for (int k = 0; k < 4; k++) gVsC[r * 4 + k] = data[(r - start) * 4 + k];
    // the game's sun shadow matrix (the first sane c0..c2 of the frame with c3.x == 0 and c3.w == 1): taken as the constants are set,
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
        int at = -1;
        for (int c = 0; c < gSmatCN && at < 0; c++) {
            at = c;
            for (int i = 0; i < 12; i++)
                if (std::fabs(gSmatC[c][i] - gVsC[i]) > 1.0e-5f * std::fabs(gVsC[i]) + 1.0e-7f) at = -1;
        }
        // (the list keeps the order of the last use: PickGameMatrix takes the last one the frame drew with)
        if (at < 0 && gSmatCN < kSmatCands) at = gSmatCN++;
        if (at < 0) return D3D9Hooks::HookAction::Continue;
        for (int c = at; c + 1 < gSmatCN; c++) std::memcpy(gSmatC[c], gSmatC[c + 1], sizeof gSmatC[c]);
        std::memcpy(gSmatC[gSmatCN - 1], gVsC, sizeof gSmatC[0]);
        gGotSmat = true;
    }
    return D3D9Hooks::HookAction::Continue;
}

D3D9Hooks::HookAction OnSetTexture(D3D9Hooks::DeviceContext&, DWORD stage, IDirect3DBaseTexture9* tex) {
    if (stage != 5 || !tex || tex == gGameShadow || tex == gShadowChecked) return D3D9Hooks::HookAction::Continue;
    gShadowChecked = tex;
    D3DSURFACE_DESC d{};
    if (tex->GetType() == D3DRTYPE_TEXTURE && SUCCEEDED(static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &d)) && (d.Usage & D3DUSAGE_DEPTHSTENCIL) && d.Width == d.Height && d.Width >= 2048) {
        tex->AddRef();
        if (gGameShadow) gGameShadow->Release();
        gGameShadow = tex;
        LOG_INFO(std::format("{} found the game's sun shadow map: {}x{}, format {}", kLogName, d.Width, d.Height, static_cast<int>(d.Format)));
    }
    return D3D9Hooks::HookAction::Continue;
}

// What was read of the game's shadow map: its texture and its matrices
void DropGameShadow() {
    if (gGameShadow) gGameShadow->Release();
    gGameShadow = gShadowChecked = nullptr;
    gGotSmat = false;
    gSmatCN = 0;
}

// The matrix that puts the world into the game's shadow map as its receivers read it (0..1 across, down and in depth). The game sets the same view twice, once
// to draw the map (-1..1) and once to read it: the one that is half of another, with the same depth, is the reader's, and the last such pair
// is this frame's. Without a pair, the one that looks along the sun and holds the most openings
bool PickGameMatrix(const float sun[3]) {
    if (!gGotSmat) return false;
    for (int c = gSmatCN - 1; c >= 0; c--)
        for (int d = 0; d < gSmatCN; d++) {
            const float *m = gSmatC[c], *w = gSmatC[d];
            bool half = d != c;
            for (int i = 0; i < 3 && half; i++) {
                const float tol = 1.0e-3f * (std::fabs(w[0]) + std::fabs(w[1]) + std::fabs(w[2]));
                half = std::fabs(m[i] - 0.5f * w[i]) < tol && std::fabs(m[4 + i] + 0.5f * w[4 + i]) < tol && std::fabs(m[8 + i] - w[8 + i]) < tol;
            }
            if (!half) continue;
            std::memcpy(gSmat, m, sizeof gSmat);
            return true;
        }
    int best = -1, bestScore = 0;
    for (int c = 0; c < gSmatCN; c++) {
        const float* m = gSmatC[c];
        const float dl = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
        int inside = 0;
        for (int i = 0; i < g.rowCount; i++) {
            const SunWindows::Row& r = g.rows[i];
            float q[3], p[3];
            for (int k = 0; k < 3; k++) p[k] = r.a[k] + 0.5f * (r.u[k] + r.v[k]);
            for (int k = 0; k < 3; k++) q[k] = m[k * 4] * p[0] + m[k * 4 + 1] * p[1] + m[k * 4 + 2] * p[2] + m[k * 4 + 3];
            if (q[0] > 0.01f && q[0] < 0.99f && q[1] > 0.01f && q[1] < 0.99f && q[2] > 0.0f && q[2] < 1.0f) inside++;
        }
        const bool along = dl > 1.0e-9f && std::fabs((m[8] * sun[0] + m[9] * sun[1] + m[10] * sun[2]) / dl) > 0.98f;
        if (inside > 0 && inside + (along ? 100 : 0) > bestScore) bestScore = inside + (along ? 100 : 0), best = c;
    }
    if (best < 0) return false;
    std::memcpy(gSmat, gSmatC[best], sizeof gSmat);
    return true;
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

// The light as the game has it this frame. Its sky picks the sun or the moon by the clock and the day's two edges (0x00C15062) and hands the vector at
// +0x7F0 to every shader, so all of it is there at once after a switch of day and night in Build mode (which stands the clock at noon and has no season)
bool ReadSun(Sun& s) {
    const uintptr_t rootPtr = GameAddr::Get(GameAddr::Id::RootPtr);
    uintptr_t root = 0, mgr = 0, back = 0, check = 0;
    if (!rootPtr || !Rd(rootPtr, root) || !root || !Rd(root + 0x1C0, mgr) || !mgr) return false;
    if (!Rd(mgr + 0xD0, back) || back < 0x10000 + 0x210) return false;
    const uintptr_t sky = back - 0x210;
    if (!Rd(sky + 0x1F4, check) || check != mgr) return false;
    struct Vec { float v[4]; };
    Vec sunAt{}, moonAt{}, light{}, taken{}, colour{};
    if (!Rd(sky + 0x6B0, sunAt) || !Rd(sky + 0x6C0, moonAt) || !Rd(sky + 0x7F0, light) || !Rd(sky + 0x820, taken) || !Rd(sky + 0x810, colour)) return false;
    const auto unit = [](const Vec& a, float out[3]) { // up, whichever way the game stores it
        const float len = std::sqrt(a.v[0] * a.v[0] + a.v[1] * a.v[1] + a.v[2] * a.v[2]);
        if (!std::isfinite(len) || !(len > 0.5f)) return false;
        for (int i = 0; i < 3; i++) out[i] = (a.v[1] < 0.0f ? -a.v[i] : a.v[i]) / len;
        return true;
    };
    if (!unit(light, s.dir) && !unit(sunAt, s.dir)) return false;
    if (!unit(moonAt, s.moonDir)) std::memcpy(s.moonDir, s.dir, sizeof s.moonDir);
    // +0x810: the weathers' sunlight curves mixed by how much of each there is now (0x00C170A0), times the lighting's sunlight scale
    for (int i = 0; i < 3; i++) s.col[i] = std::isfinite(colour.v[i]) ? std::clamp(colour.v[i], 0.0f, 4.0f) : 1.0f;
    // The same mix says how covered the sky is: the curves alone do not (one style's sunlight is brighter under a covered sky than under a clear one)
    uintptr_t world = 0, weather = 0;
    struct { float w[5]; } parts{};
    float whole = 0.0f;
    if (Rd(sky + 0x21C, world) && world && Rd(world + 0x74, weather) && weather && Rd(weather + 0x10 + 0x830, parts) && Rd(weather + 0x10 + 4, whole)) s.direct = SunWindows::DirectShare(parts.w, whole);
    // The game goes to night within seconds and its sun never sinks, so the patches fade over the hours before the day's own edge and come back over the
    // hours after it. The two edges are the numbers its test adds up (Seasons moves them)
    const auto off = [&taken](const Vec& a) { return std::fabs(a.v[0] - taken.v[0]) + std::fabs(a.v[1] - taken.v[1]) + std::fabs(a.v[2] - taken.v[2]); };
    const bool night = off(moonAt) < off(sunAt); // (+0x820 keeps the one it took; by distance, as the sky may be a step ahead of it)
    float level = 0.0f, hour = NAN, rise = 0, riseBy = 0, twilight = 0, set = 0, setBy = 0, setTwilight = 0;
    if (NightLevel::ReadSmoothNight(mgr, level)) level = NightLevel::SmoothLevel(level);
    const bool read = Rd(mgr + 0xB4, hour) && Rd(sky + 0x974, riseBy) && Rd(sky + 0x9C4, rise) && Rd(sky + 0x9D0, twilight) && Rd(sky + 0x990, set) && Rd(sky + 0x9C0, setTwilight) && Rd(sky + 0x978, setBy);
    SunWindows::DayParts(read ? hour : NAN, rise + riseBy - twilight, set + twilight + setTwilight + setBy, night, level, s.day, s.dark);
    return true;
}

// The moon: at night the game lights the world with it the way it does with the sun, so the same patches are drawn with it, dim and cool, once the sun's
// are gone. From its place in the sky: the game's own night light can stand almost straight overhead, which would land every patch flat against its wall
float MoonShare(const Sun& s) {
    const float up = std::clamp((s.moonDir[1] - 0.02f) / 0.12f, 0.0f, 1.0f);
    return s.day > 0.0f ? 0.0f : s.dark * s.direct * up * up * (3.0f - 2.0f * up) * std::clamp(g.p.moonlight, 0.0f, 1.0f);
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
constexpr D3DRENDERSTATETYPE kRenderStates[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_SRCBLENDALPHA, D3DRS_DESTBLENDALPHA, D3DRS_BLENDOPALPHA,
                                                D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_BLENDFACTOR, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_CULLMODE,
                                                D3DRS_SCISSORTESTENABLE, D3DRS_FOGENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ZFUNC, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS};
constexpr D3DSAMPLERSTATETYPE kSamplerStates[] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_SRGBTEXTURE};
constexpr DWORD kColour = D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE;
constexpr int kRS = static_cast<int>(sizeof(kRenderStates) / sizeof(kRenderStates[0]));
constexpr int kSS = static_cast<int>(sizeof(kSamplerStates) / sizeof(kSamplerStates[0]));

template <typename T> void SafeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

struct SavedState {
    static constexpr int kStages = 7;       // s0..s6
    static constexpr UINT kSavedConsts = 204; // (ObjectShadows::ReplayGuard holds the ones above)
    IDirect3DSurface9 *rt0 = nullptr, *ds = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    DWORD fvf = 0;
    IDirect3DVertexBuffer9* stream0 = nullptr;
    UINT stream0Offset = 0, stream0Stride = 0;
    IDirect3DBaseTexture9* tex[kStages] = {};
    DWORD rs[kRS] = {};
    DWORD ss[kStages][kSS] = {};
    float psConst[kSavedConsts * 4] = {};
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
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
        for (int s = 0; s < kStages; s++) {
            ok &= SUCCEEDED(dev->GetTexture(s, &tex[s]));
            for (int i = 0; i < kSS; i++) ok &= SUCCEEDED(dev->GetSamplerState(s, kSamplerStates[i], &ss[s][i]));
        }
        for (int i = 0; i < kRS; i++) ok &= SUCCEEDED(dev->GetRenderState(kRenderStates[i], &rs[i]));
        ok &= SUCCEEDED(dev->GetPixelShaderConstantF(0, psConst, kSavedConsts));
        ok &= SUCCEEDED(dev->GetViewport(&viewport));
        ok &= SUCCEEDED(dev->GetScissorRect(&scissor));
        if (!ok) {
            Release();
            return false;
        }
        capturedDevice = dev;
        return true;
    }

    void Restore(IDirect3DDevice9* dev) {
        capturedDevice = nullptr;
        dev->SetRenderTarget(0, rt0); // resets the viewport and the scissor rectangle, so it goes first
        ExtraHooks::RawSetDepthStencilSurface(dev, ds);
        for (int s = 0; s < kStages; s++) {
            dev->SetTexture(s, tex[s]);
            for (int i = 0; i < kSS; i++) dev->SetSamplerState(s, kSamplerStates[i], ss[s][i]);
        }
        for (int i = 0; i < kRS; i++) dev->SetRenderState(kRenderStates[i], rs[i]);
        dev->SetPixelShaderConstantF(0, psConst, kSavedConsts);
        dev->SetPixelShader(ps);
        dev->SetVertexShader(vs);
        if (decl) dev->SetVertexDeclaration(decl);
        else dev->SetFVF(fvf);
        dev->SetStreamSource(0, stream0, stream0Offset, stream0Stride); // DrawPrimitiveUP clears stream 0
        dev->SetViewport(&viewport);
        dev->SetScissorRect(&scissor);
        Release();
    }

    void Release() {
        SafeRelease(rt0);
        SafeRelease(ds);
        SafeRelease(ps);
        SafeRelease(vs);
        SafeRelease(decl);
        SafeRelease(stream0);
        for (IDirect3DBaseTexture9*& t : tex) SafeRelease(t);
    }
};

bool Make(IDirect3DDevice9* dev, ShaderCache::Id id, IDirect3DPixelShader9*& ps, bool& failed, const char* what) {
    if (ps) return true;
    if (failed) return false;
    std::string msg;
    if (ShaderCache::CreatePixelShader(dev, id, &ps, &msg) == ShaderCache::Result::Ok && ps) return true;
    ps = nullptr;
    failed = true;
    LOG_WARNING(std::format("{} The shader for {} could not be made{}{}", kLogName, what, msg.empty() ? "" : ": ", msg));
    return false;
}

// A picture to draw into, kept while its size and format stay the same
bool EnsureTarget(IDirect3DDevice9* dev, IDirect3DTexture9*& tex, IDirect3DSurface9*& surf, UINT w, UINT h, D3DFORMAT fmt) {
    if (tex && surf) {
        D3DSURFACE_DESC d{};
        if (SUCCEEDED(surf->GetDesc(&d)) && d.Width == w && d.Height == h && d.Format == fmt) return true;
    }
    const uint64_t now = GetTickCount64();
    if (now < g.targetRetryAt) return false;
    SafeRelease(surf);
    SafeRelease(tex);
    if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &tex, nullptr)) || !tex) {
        tex = nullptr;
        g.targetRetryAt = now + 5000;
        return false;
    }
    if (FAILED(tex->GetSurfaceLevel(0, &surf)) || !surf) {
        SafeRelease(tex);
        return false;
    }
    return true;
}

void ReleaseSpeedTargets() {
    SafeRelease(g.dustVb);
    SceneCopy::Drop(&g.sceneTex, &g.sceneSurf);
    SafeRelease(g.lightSurf);
    SafeRelease(g.lightTex);
    SafeRelease(g.shaftSurf);
    SafeRelease(g.shaftTex);
    SafeRelease(g.openSurf);
    SafeRelease(g.openTex);
    g.targetRetryAt = 0;
}

void MiddleOf(const SunWindows::Row& r, float c[3]) {
    for (int k = 0; k < 3; k++) c[k] = r.a[k] + 0.5f * (r.u[k] + r.v[k]);
}

// Whether a place (lot space) is in a room, and not on a covered porch
bool Indoors(const RtLampProxy::Lot& lot, int story, const float at[3]) {
    const int room = RtLampProxy::RoofedRoomAt(lot, story, at);
    return room > 0 && !std::binary_search(g.airRooms.begin(), g.airRooms.end(), std::make_pair(story, room));
}

// Which side of a window its room is on, from the roofed tiles of its storey: a point 0.6 m to one side under a roof and the other not. kInner between two
// rooms, 0 when the lot does not say
constexpr float kInner = 2.0f;
float RoomSide(const RtLampProxy::Lot& lot, const SunWindows::Row& r) {
    float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f)) return 0.0f;
    float m[3], pa[3], pb[3], lm[3], la[3], lb[3], floorY = 0.0f;
    for (int k = 0; k < 3; k++) m[k] = r.a[k] + 0.5f * (r.u[k] + r.v[k]), pa[k] = m[k] + 0.6f * n[k] / nl, pb[k] = m[k] - 0.6f * n[k] / nl;
    RtLampProxy::ToLot(lot, m, lm);
    RtLampProxy::ToLot(lot, pa, la);
    RtLampProxy::ToLot(lot, pb, lb);
    const RtLampProxy::Story* own = WindowReach::StoryOf(lot, lm, lm[1], floorY); // (another storey's room over or under it says nothing)
    for (const RtLampProxy::Story& st : lot.stories) {
        if (own && &st != own) continue;
        const bool ra = RtLampProxy::RoofedRoomAt(lot, st.story, la) > 0, rb = RtLampProxy::RoofedRoomAt(lot, st.story, lb) > 0;
        if (ra && rb && Indoors(lot, st.story, la) != Indoors(lot, st.story, lb)) return Indoors(lot, st.story, la) ? 1.0f : -1.0f; // (onto a porch)
        if (ra || rb) return ra && rb ? kInner : (ra ? 1.0f : -1.0f);
    }
    return 0.0f;
}

// The space a place of a room belongs to: over a room that is open to the storey above it is that room below, so a double-height room's upper windows and the
// lamps that hang between them are the lower room's
std::pair<int, int> SpaceOf(const RtLampProxy::Lot& lot, int story, int room, const float at[3]) {
    for (int below = 0; (below = RtLampProxy::RoofedRoomAt(lot, story - 1, at)) > 0 && std::binary_search(g.openRooms.begin(), g.openRooms.end(), std::make_pair(story - 1, below));) story--, room = below;
    return {story, room};
}

// The way a wall runs (lot space): 0 along x, 1 along z, 2 and 3 across the squares
int WallWay(float x, float z) {
    const float ax = std::fabs(x), az = std::fabs(z);
    return az < 0.4142f * ax ? 0 : ax < 0.4142f * az ? 1 : x * z > 0.0f ? 2 : 3;
}

// The storey and the room each window stands in and its floor, asked once for each lot
void FindRooms(const RtLampProxy::Lot& lot) {
    for (int i = 0; i < g.rowCount; i++) {
        Slot& sl = g.slots[i];
        const SunWindows::Row& r = g.rows[i];
        if (sl.roomGen == g.lotGen) continue;
        sl.roomGen = g.lotGen, sl.story = kNoStory, sl.room = 0, sl.space = {kNoStory, 0};
        g.litAgain = true;
        sl.floorY = r.a[1] + std::min({0.0f, r.u[1], r.v[1]}) - 0.9f;
        float c[3];
        MiddleOf(SunWindows::Moved(r, g.toWall[i]), c); // (where its wall is)
        float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], 0.0f, r.u[0] * r.v[1] - r.u[1] * r.v[0]}, m[3], in[3], floorY = 0.0f; // (horizontal: a window stands upright)
        const float nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
        RtLampProxy::DirToLot(lot, r.u, in);
        sl.way = WallWay(in[0], in[2]);
        RtLampProxy::ToLot(lot, c, m);
        const RtLampProxy::Story* s = WindowReach::StoryOf(lot, m, m[1], floorY);
        if (!s || !(nl > 1e-6f)) continue;
        sl.story = s->story, sl.floorY = c[1] - (m[1] - floorY);
        if (g.inSide[i] == 0.0f) continue;
        const float inside[3] = {c[0] + 0.5f * g.inSide[i] * n[0] / nl, c[1], c[2] + 0.5f * g.inSide[i] * n[2] / nl};
        RtLampProxy::ToLot(lot, inside, in);
        sl.room = RtLampProxy::RoofedRoomAt(lot, s->story, in);
        sl.space = SpaceOf(lot, s->story, sl.room, in);
    }
}

// How much of a lamp a window sees past the lot's walls, floors and roofs. A few lines a frame are looked at, and each is kept while the lamp and the lot stay:
// until then `guess` (a lamp of the window's own room is seen)
float LampInSight(const RtLampProxy::Lot& lot, const SunWindows::Row& r, const float from[3], const float lamp[3], float guess, int& left) {
    int cell[3];
    for (int k = 0; k < 3; k++) cell[k] = static_cast<int>(std::lround(lamp[k] * 50.0f)); // (2 cm)
    const uint64_t key = ObjectShadows::HashOf(cell, sizeof cell, ObjectShadows::HashOf(&r, sizeof r));
    if (const auto it = g.sight.find(key); it != g.sight.end()) return it->second;
    if (left <= 0) {
        const auto was = g.sightWas.find(key);
        return g.litAgain = true, was == g.sightWas.end() ? guess : was->second;
    }
    left--;
    if (g.sight.size() > 4096) g.sight.clear();
    float L[3], p[3];
    RtLampProxy::ToLot(lot, lamp, L);
    RtLampProxy::ToLot(lot, from, p);
    return g.sight[key] = RtLampProxy::Visibility(g.mesh, L, 0.1f, p, 6, &g.sightSeen, &g.sightMark);
}

// The light each window gets from its room: from the lamps that are on and that it sees, whichever room they hang in (an arch lets the next room's through), and
// a part of what every lamp of its own room gives, which comes back off the walls. So all the windows of a lit room are lit, each as its own place in it asks.
// The lamps are the mod's own snapshot (OutdoorDelta::LotLamps), and OwnLotLaw gives a lamp's place and its light, 0 while it is off
// sun: toward the light, for the place the moon's light lands on. moon: the moon's light is drawn now
void UpdateRoomLight(const RtLampProxy::Lot& lot, const float sun[3], bool moon) {
    const uint64_t now = GetTickCount64();
    const bool fresh = now - g.litTick > 150 || g.litAgain;
    if (now - g.litTick > 150) {
        g.litTick = now;
        g.litLamps.clear();
        static std::vector<OutdoorDelta::LotLamp> lamps, below;
        lamps.clear(), below.clear();
        OutdoorDelta::LotLamps(lamps);
        OutdoorDelta::BasementLamps(below);
        for (const OutdoorDelta::LotLamp& L : below) // (without its storey no floor is known between a lamp and the windows upstairs)
            if (std::any_of(lot.stories.begin(), lot.stories.end(), [&](const RtLampProxy::Story& s) { return s.story == L.story; })) lamps.push_back(L);
        for (const OutdoorDelta::LotLamp& L : lamps) {
            if (L.homeOutdoor) continue;
            State::LitLamp l{};
            if (!RtOutdoorLamps::OwnLotLaw(L.light, l.law)) continue;
            if (!(std::max({l.law.colour[0], l.law.colour[1], l.law.colour[2]}) > 0.02f) || !(l.law.W > 0.0f)) continue;
            const bool tube = GpuLampLaw::IsTube(l.law);
            for (int k = 0; k < 3; k++) l.at[k] = l.law.pos[k] + (tube ? 0.5f * l.law.axis[k] : 0.0f);
            l.size = std::max(0.12f, tube ? 0.3f * std::sqrt(std::max(l.law.sc1, 0.0f)) : 0.0f);
            float at[3];
            RtLampProxy::ToLot(lot, l.at, at);
            l.story = L.story, l.room = L.home, l.space = SpaceOf(lot, L.story, L.home, at);
            g.litLamps.push_back(l);
        }
    }
    const float step = static_cast<float>(now - std::min<uint64_t>(g.moonTick, now)), ease = 1.0f - std::exp(-step / 60.0f);
    g.moonTick = now;
    if (fresh) g.litAgain = false;
    int left = 12;
    for (int i = 0; i < g.rowCount; i++) {
        const SunWindows::Row& r = g.rows[i];
        Slot& sl = g.slots[i];
        if (!sl.used) continue;
        const float c[3] = {r.a[0] + 0.5f * (r.u[0] + r.v[0]), r.a[1] + 0.5f * (r.u[1] + r.v[1]), r.a[2] + 0.5f * (r.u[2] + r.v[2])};
        float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], 0.0f, r.u[0] * r.v[1] - r.u[1] * r.v[0]}; // (horizontal: a window stands upright)
        const float nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
        if (!(nl > 1e-6f)) continue;
        const bool sided = g.inSide[i] == 1.0f || g.inSide[i] == -1.0f; // (its light goes from a room into the open; one between two rooms gives none)
        if (fresh || !sl.lampKnown) {
            for (float& x : n) x *= (sided ? g.inSide[i] : 1.0f) / nl; // into the room
            SunWindows::LampSum sum;
            float room[3] = {}, seen = 0.0f;
            for (const State::LitLamp& l : g.litLamps) {
                const float d[3] = {l.at[0] - c[0], l.at[1] - c[1], l.at[2] - c[2]};
                const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], in = d[0] * n[0] + d[2] * n[2];
                const bool own = sl.space.second > 0 && l.space == sl.space;
                if (own)
                    for (int k = 0; k < 3; k++) room[k] += l.law.W * l.law.colour[k] / (d2 + 4.0f);
                if (!sided || in < 0.05f || d2 > 225.0f) continue;
                float e[3];
                GpuLampLaw::Eval(l.law, c, n, 0.0f, e);
                if (!(std::max({e[0], e[1], e[2]}) > 0.004f)) continue;
                const float from[3] = {c[0] + 0.12f * n[0], c[1], c[2] + 0.12f * n[2]}, share = LampInSight(lot, r, from, l.at, own ? 1.0f : 0.0f, left);
                for (float& x : e) x *= share;
                sum.Add(d, l.size, e);
                seen += std::max({e[0], e[1], e[2]});
            }
            constexpr float kOffWalls = 0.25f; // (a room gives about a quarter of its lamps' light back)
            sl.roomLight = std::max({room[0], room[1], room[2], 0.1f * seen}); // (a dark room keeps the moon's light while little of the next room's reaches its window)
            const float back[3] = {1.6f * n[0], 0.35f, 1.6f * n[2]};
            for (float& x : room) x *= kOffWalls;
            if (sided) sum.Add(back, 0.9f, room);
            Slot::Lamp to;
            if (sum.Result(n, to.at, to.size, to.power)) to.size = std::clamp(0.8f * to.size, 0.1f, 1.0f);
            sl.lampNow = to;
        }
        // the moon's share: none in a room whose lamps are on; and where the next room's light the floor it lands on it would grow with them, as it is drawn in
        // proportion to the picture under it
        const float t = std::clamp((c[1] - sl.floorY) / std::max(sun[1], 0.05f), 0.0f, 0.75f * g.reach);
        const float at[3] = {c[0] - t * sun[0], c[1] - t * sun[1], c[2] - t * sun[2]}, upward[3] = {0.0f, 1.0f, 0.0f};
        float lit = 10.0f * sl.roomLight;
        for (const State::LitLamp& l : g.litLamps) {
            const float dx = l.law.pos[0] - at[0], dy = l.law.pos[1] - at[1], dz = l.law.pos[2] - at[2];
            if ((sl.room > 0 && l.room > 0 && l.space != sl.space) || dx * dx + dz * dz > 100.0f || dy < 0.0f || dy > 3.5f) continue;
            float e[3];
            GpuLampLaw::Eval(l.law, at, upward, 0.0f, e);
            lit += std::max({e[0], e[1], e[2]});
        }
        const float x = std::clamp((lit - 0.02f) / 0.1f, 0.0f, 1.0f);
        float share = 1.0f - x * x * (3.0f - 2.0f * x);
        // one light at a time in a window, the moon's where most of it is left: when the lamps go on, its light fades before theirs shows, and the other way round
        Slot::Lamp want = sl.lampNow;
        if (moon) {
            sl.moonHas = share > (sl.moonHas ? 0.4f : 0.6f);
            if (!sl.moonHas) share = 0.0f;
            if (sl.moonHas || (sl.lampKnown && sl.moon > kMoonGone)) want.power[0] = want.power[1] = want.power[2] = 0.0f;
            if (sl.lampKnown && sl.lamp.Most() > 0.03f) share = std::min(share, std::max(sl.moon, 0.0f));
        }
        sl.moon = sl.moon < 0.0f ? share : sl.moon + (share - sl.moon) * ease;
        if (!sl.lampKnown || !(sl.lamp.Most() > 0.0f)) std::memcpy(sl.lamp.at, want.at, sizeof want.at), sl.lamp.size = want.size;
        if (!sl.lampKnown) sl.lamp = want;
        const bool gives = want.Most() > 0.0f; // (off: the light fades where it is)
        for (int k = 0; k < 3; k++) {
            sl.lamp.power[k] += (want.power[k] - sl.lamp.power[k]) * ease;
            if (gives) sl.lamp.at[k] += (want.at[k] - sl.lamp.at[k]) * ease;
        }
        if (gives) sl.lamp.size += (want.size - sl.lamp.size) * ease;
        if (!gives && sl.lamp.Most() < 0.002f) sl.lamp = {};
        sl.lampKnown = true;
    }
}

// ---- the windows' pictures ----
void ReleaseShadowPictures() {
    SafeRelease(g.shadowDepth);
    SafeRelease(g.shadowDummy);
    SafeRelease(g.shadowTex);
    for (Slot& s : g.slots) s.shadowOk = false;
}
void ReleasePictures() {
    ReleaseShadowPictures();
    SafeRelease(g.lotVb);
    SafeRelease(g.barsTex);
    SafeRelease(g.barsSys);
    g.barsSig = ~0ull;
    SafeRelease(g.roofSurf);
    SafeRelease(g.roofTex);
    SafeRelease(g.reachTex); // (its pixels stay in reachPixels)
    for (Slot& s : g.slots) s.roofCover = -1.0f;
}

bool EnsureShadowPictures(IDirect3DDevice9* dev) {
    if (g.shadowDepth && g.shadowDummy) return true;
    if (g.shadowFailed) return false;
    ReleaseShadowPictures();
    constexpr D3DFORMAT kIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    constexpr UINT w = kShadowW * kSlotsX, h = kShadowH * kSlotsY;
    if (SUCCEEDED(dev->CreateTexture(w, h, 1, D3DUSAGE_DEPTHSTENCIL, kIntz, D3DPOOL_DEFAULT, &g.shadowTex, nullptr)) && g.shadowTex &&
        SUCCEEDED(g.shadowTex->GetSurfaceLevel(0, &g.shadowDepth)) && g.shadowDepth &&
        SUCCEEDED(dev->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g.shadowDummy, nullptr)) && g.shadowDummy)
        return true;
    ReleaseShadowPictures();
    g.shadowFailed = true;
    LOG_WARNING(std::string(kLogName) + " The windows' shadow pictures could not be made: walls, furniture and Sims will not stop the light");
    return false;
}

// The lot's triangles, from its own corner; none when the lot has none or its matrix is not rigid
void RefreshMesh(const RtLampProxy::Lot& lot, uint32_t gen) {
    if (g.meshGen == gen) return;
    g.meshGen = gen;
    SafeRelease(g.lotVb);
    g.lotVerts.clear();
    if (g.sightWas.size() > 4096) g.sightWas.clear();
    for (const auto& [key, seen] : g.sight) g.sightWas[key] = seen;
    g.mesh = {}, g.sight.clear(), g.openRooms.clear(), g.airRooms.clear();
    if (!SunWindows::RigidLot(lot)) return;
    constexpr float kCorner[3] = {0.0f, 0.0f, 0.0f};
    SunWindows::LotToWorld(lot, kCorner, g.lotAt, false);
    RtLampProxy::Mesh& mesh = g.mesh;
    RtLampProxy::Build(lot, mesh, false, true); // (the ceilings over open rooms left out: the sun falls through a double-height room)
    g.sight.clear(), g.sightSeen.clear(), g.sightMark = 0, g.openRooms.clear(), g.litAgain = true;
    for (const RtLampProxy::Story& s : lot.stories)
        for (const RtLampProxy::Story& a : lot.stories) {
            if (a.story != s.story + 1) continue;
            std::vector<int> rooms;
            RtLampProxy::Story open = s;
            RtLampProxy::OpenTops(open, a, &rooms);
            for (const int r : rooms) g.openRooms.emplace_back(s.story, r);
        }
    std::sort(g.openRooms.begin(), g.openRooms.end());
    for (const RtLampProxy::Story& s : lot.stories) {
        const auto below = std::find_if(lot.stories.begin(), lot.stories.end(), [&](const RtLampProxy::Story& b) { return b.story == s.story - 1; });
        for (const auto& r : SunWindows::AirRooms(s, below == lot.stories.end() ? nullptr : &*below, g.openRooms)) g.airRooms.push_back(r);
    }
    std::sort(g.airRooms.begin(), g.airRooms.end());
    g.openFloors = mesh.openTops > 0;
    g.lotVerts.reserve(mesh.tris.size() * 18);
    std::vector<float> walls[8]; // both faces of each wall: where the camera cuts one low the light stops at its face, and does not land on the cut
    for (const auto& t : mesh.tris) {
        const float a[2] = {t.v[1][0] - t.v[0][0], t.v[1][2] - t.v[0][2]}, b[2] = {t.v[2][0] - t.v[0][0], t.v[2][2] - t.v[0][2]};
        const bool wall = std::fabs(a[0] * b[1] - a[1] * b[0]) < 1.0e-4f; // (upright: nothing to see of it from above)
        const float* along = std::fabs(a[0]) + std::fabs(a[1]) > std::fabs(b[0]) + std::fabs(b[1]) ? a : b;
        const float len = std::max(std::sqrt(along[0] * along[0] + along[1] * along[1]), 1.0e-4f), off[2] = {-along[1] / len * kHalfWall, along[0] / len * kHalfWall};
        auto& to = wall ? walls[WallWay(along[0], along[1])] : g.lotVerts;
        for (int side = wall ? -1 : 0; side <= (wall ? 1 : 0); side += 2)
            for (const auto& p : t.v) {
                const float q[3] = {p[0] + static_cast<float>(side) * off[0], p[1], p[2] + static_cast<float>(side) * off[1]};
                float w[3];
                SunWindows::LotToWorld(lot, q, w, true); // (turned, not moved)
                to.insert(to.end(), w, w + 3);
            }
    }
    // the floor of the ground storey's rooms, and of those under it: the lamps' occluders leave it out, and the sun would go on through it into a basement. A little under it, so that
    // ground that is not quite level takes no light from the room
    constexpr float kUnder = 0.25f;
    for (const RtLampProxy::Story& s : lot.stories) {
        if (s.story > 0) continue;
        for (int iz = 0; iz < s.h; iz++)
            for (int ix = 0; ix < s.w; ix++) {
                const size_t t = static_cast<size_t>(iz) * s.w + ix;
                const float y = RtLampProxy::FloorOf(s, ix, iz) - kUnder;
                for (int q = 0; q < 4 && t < s.roofed.size() && y < 0.4f * RtLampProxy::kNoFloor; q++) {
                    if (!((s.roofed[t] >> q) & 1u) || (t < s.removed.size() && ((s.removed[t] >> q) & 1u))) continue; // (the hole over a staircase is open)
                    float v[3][3], w[3];
                    RtLampProxy::QuadrantCorners(ix, iz, q, y, v[0], v[1], v[2]);
                    for (const auto& p : v) SunWindows::LotToWorld(lot, p, w, true), g.lotVerts.insert(g.lotVerts.end(), w, w + 3);
                }
            }
    }
    // light that has gone out of a room stays out: the lamps' does not come into another room, or the same one, by the next window, and the sun's lands on no ground
    // outside, which the game lights itself
    for (const RtLampProxy::Story& s : lot.stories)
        for (const RtLampProxy::Edge& e : s.edges) {
            const float dx = e.x1 - e.x0, dz = e.z1 - e.z0, len = std::sqrt(dx * dx + dz * dz), y = e.base + 1.0f;
            if (!e.open || !(len > 1.0e-3f)) continue;
            const float mx = 0.5f * (e.x0 + e.x1), mz = 0.5f * (e.z0 + e.z1), nx = -0.6f * dz / len, nz = 0.6f * dx / len;
            const float one[3] = {mx + nx, y, mz + nz}, other[3] = {mx - nx, y, mz - nz};
            if ((RtLampProxy::RoofedRoomAt(lot, s.story, one) > 0) == (RtLampProxy::RoofedRoomAt(lot, s.story, other) > 0) && Indoors(lot, s.story, one) == Indoors(lot, s.story, other)) continue;
            const float c[4][3] = {{e.x0, e.foot, e.z0}, {e.x1, e.foot, e.z1}, {e.x1, e.topR, e.z1}, {e.x0, e.topL, e.z0}};
            auto& to = walls[4 + WallWay(dx, dz)];
            for (const int k : {0, 1, 2, 0, 2, 3}) {
                float w[3];
                SunWindows::LotToWorld(lot, c[k], w, true);
                to.insert(to.end(), w, w + 3);
            }
        }
    g.lotFlat = static_cast<UINT>(g.lotVerts.size() / 3);
    for (int k = 0; k <= 8; k++) {
        g.lotWay[k] = static_cast<UINT>(g.lotVerts.size() / 3);
        if (k < 8) g.lotVerts.insert(g.lotVerts.end(), walls[k].begin(), walls[k].end());
    }
    LOG_INFO(std::format("{} {} occluder triangles read for the sun's view (lot generation {})", kLogName, mesh.tris.size(), gen));
}

// vs_2_0: dcl_position v0; m4x4 oPos, v0, c0
constexpr DWORD kLotVs[] = {0xFFFE0200, 0x0200001F, 0x80000000, 0x900F0000, 0x03000014, 0xC00F0000, 0x90E40000, 0xA0E40000, 0x0000FFFF};
bool EnsureLotDraw(IDirect3DDevice9* dev) {
    if (g.lotVerts.empty()) return false;
    if (!g.lotVs && (FAILED(D3D9Hooks::CallOriginalCreateVertexShader(dev, kLotVs, &g.lotVs)) || !g.lotVs)) return g.lotVs = nullptr, false;
    if (g.lotVb) return true;
    const UINT bytes = static_cast<UINT>(g.lotVerts.size() * sizeof(float));
    void* p = nullptr;
    if (FAILED(dev->CreateVertexBuffer(bytes, D3DUSAGE_WRITEONLY, D3DFVF_XYZ, D3DPOOL_DEFAULT, &g.lotVb, nullptr)) || !g.lotVb) return g.lotVb = nullptr, false;
    if (FAILED(g.lotVb->Lock(0, bytes, &p, 0)) || !p) {
        SafeRelease(g.lotVb);
        return false;
    }
    std::memcpy(p, g.lotVerts.data(), bytes);
    g.lotVb->Unlock();
    return true;
}

// How far in from window i's glass its wall is, m the way the light goes (below 0: the glass is on the room's side of it)
float WallBehind(int i, const float sun[3]) {
    const SunWindows::Row& r = g.rows[i];
    return (r.u[1] * r.v[2] - r.u[2] * r.v[1]) * sun[0] + (r.u[2] * r.v[0] - r.u[0] * r.v[2]) * sun[1] + (r.u[0] * r.v[1] - r.u[1] * r.v[0]) * sun[2] > 0.0f ? -g.toWall[i] : g.toWall[i];
}

// Whether the sun comes in through the opening at all: not when it grazes the window's plane so flatly that the beam ends inside the wall
bool ComesIn(const SunWindows::Packed& k) {
    const float perM = SunWindows::RayPerMetre(k);
    return k.X[2] > 0.0f && k.X[3] > 0.0f && perM > 0.0f && kOwnSheet * perM < g.reach;
}

void PictureStates(IDirect3DDevice9* dev) {
    DepthShare::SetInternalPass(true);
    D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, g.shadowDummy);
    ExtraHooks::RawSetDepthStencilSurface(dev, g.shadowDepth);
    static constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kStates[] = {
        {D3DRS_ZENABLE, D3DZB_TRUE}, {D3DRS_ZWRITEENABLE, TRUE}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ALPHABLENDENABLE, FALSE}, {D3DRS_ALPHATESTENABLE, FALSE},
        {D3DRS_STENCILENABLE, FALSE}, {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_FOGENABLE, FALSE}, {D3DRS_CLIPPLANEENABLE, 0}, {D3DRS_COLORWRITEENABLE, 0},
        {D3DRS_SCISSORTESTENABLE, FALSE}, {D3DRS_DEPTHBIAS, 0}};
    for (const auto& [state, value] : kStates) dev->SetRenderState(state, value);
}
// The part of the pictures that is window i's, drawn to between two depths
void PicturePart(IDirect3DDevice9* dev, int i, float from, float to) {
    const D3DVIEWPORT9 vp = {static_cast<DWORD>(i % kSlotsX) * kShadowW, static_cast<DWORD>(i / kSlotsX) * kShadowH, kShadowW, kShadowH, from, to};
    D3D9Hooks::CallOriginalSetViewport(dev, &vp);
}
// Some of the lot's triangles (EnsureLotDraw made them ready). m: clip = m x world
void SetLotDraw(IDirect3DDevice9* dev) {
    dev->SetFVF(D3DFVF_XYZ);
    D3D9Hooks::CallOriginalSetVertexShader(dev, g.lotVs);
    D3D9Hooks::CallOriginalSetPixelShader(dev, g.solid2);
    dev->SetStreamSource(0, g.lotVb, 0, 3 * sizeof(float));
}
void DrawLotPart(IDirect3DDevice9* dev, const double m[16], UINT first, UINT end) {
    if (first >= end) return;
    float c[16];
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++) c[r * 4 + k] = static_cast<float>(k < 3 ? m[r * 4 + k] : m[r * 4] * g.lotAt[0] + m[r * 4 + 1] * g.lotAt[1] + m[r * 4 + 2] * g.lotAt[2] + m[r * 4 + 3]);
    D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, 0, c, 4);
    D3D9Hooks::CallOriginalDrawPrimitive(dev, D3DPT_TRIANGLELIST, first, (end - first) / 3);
}
// The walls as a window sees them, the ones that run the way its own does (`own`) or all the others. shut: the openings to the outside with them
void DrawLotWalls(IDirect3DDevice9* dev, const double m[16], int way, bool own, bool shut) {
    for (int part = 0; part <= (shut ? 4 : 0); part += 4) {
        const UINT* at = &g.lotWay[part];
        if (own) DrawLotPart(dev, m, at[way], at[way + 1]);
        else DrawLotPart(dev, m, at[0], at[way]), DrawLotPart(dev, m, at[way + 1], at[4]);
    }
}

// Each window's shadow picture: what stands in its light, as depth along the sun's ray from its plane (0.001 or less: something outside). A picture is drawn
// again when what it shows changes, or the sun moved: a little at a time while it only creeps. Leaves target, depth and states to be set again.
void DrawShadowPictures(IDirect3DDevice9* dev, const float sun[3], const float outside[3], const SunWindows::Packed* pk, const bool* want) {
    if (!Make(dev, kSolid2PsId, g.solid2, g.solidFailed, "the shadow pictures") || !Make(dev, kSolid3PsId, g.solid3, g.solidFailed, "the shadow pictures") || !EnsureShadowPictures(dev)) return;
    static std::vector<const ObjectShadows::Caster*> objects, itself;
    std::optional<ObjectShadows::ReplayGuard> guard;
    int later = 6;
    const bool moving = RtOutdoorLamps::WindowsMoving();
    for (int i = 0; i < g.rowCount; i++) {
        Slot& sl = g.slots[i];
        if (!want[i]) continue;
        if (sl.shadowLamp) sl.shadowLamp = sl.shadowOk = false; // (it held the lamps' view)
        const float perM = SunWindows::RayPerMetre(pk[i]), sheet = kOwnSheet * perM, own = kOwnNear * perM, end = g.reach + 0.5f;
        // a bay's glass stands out from the wall: the light still has to come by the wall's own opening, and by the bay's seat, its sides and its roof
        const float behind = WallBehind(i, sun);
        const bool bay = behind > kBay;
        const float past = bay ? std::min(sheet + behind * perM, end) : sheet;
        float d2 = 0.0f;
        for (int k = 0; k < 3; k++) d2 += (sun[k] - sl.shadowDir[k]) * (sun[k] - sl.shadowDir[k]);
        if (sl.shadowOk && sl.shadowNotes == ObjectShadows::s.version && sl.shadowWins == WindowBars::Version() && sl.shadowWalls == g.meshGen && sl.shadowEnd == end && d2 < 1.0e-6f) continue; // (nothing noted came, went or moved: no search)
        if (moving && sl.shadowOk && sl.shadowWalls != g.meshGen && sl.shadowEnd == end && d2 < 1.0e-5f && later-- <= 0) continue; // (a hole that wanders along a wall far off: the pictures of the windows that stay take turns)
        const bool same = sl.shadowOk && sl.shadowStills == ObjectShadows::s.stills && sl.shadowWins == WindowBars::Version() && sl.shadowWalls == g.meshGen && sl.shadowEnd == end, still = same && d2 < 1.0e-6f;
        sl.shadowStills = ObjectShadows::s.stills;
        sl.shadowNotes = ObjectShadows::s.version, sl.shadowWins = WindowBars::Version(), sl.shadowWalls = g.meshGen, sl.shadowEnd = end;
        const WindowBars::Window* self = g.mergedWin[i] >= 0 ? &WindowBars::Windows()[g.mergedWin[i]] : nullptr;
        const auto look = [&](bool moversOnly) { return ObjectShadows::Mix(ObjectShadows::Mix(ObjectShadows::Gather(pk[i], own, end, self, objects, sl.shadowStill, moversOnly, bay ? &itself : nullptr), g.meshGen), std::bit_cast<uint32_t>(end)); };
        if (still && look(true) == sl.shadowSig) continue; // (only Sims and the like moved, none of them in this light)
        if (same && later <= 0 && d2 < 1.0e-5f && look(true) == sl.shadowSig) continue; // (only the sun crept on, and this frame's share is used up: no search of all the objects)
        const uint64_t sig = look(false);
        sl.shadowThings = static_cast<int>(objects.size());
        if (sl.shadowOk && sl.shadowSig == sig) {
            if (d2 < 1.0e-6f || (d2 < 1.0e-5f && later-- <= 0)) continue; // (a thousandth of a radian: half a centimetre at 5 m, a texel)
        }
        if (!guard) {
            guard.emplace(dev);
            PictureStates(dev);
        }
        const auto view = [&](float from, float to) { PicturePart(dev, i, from, to); };
        view(0.0f, 1.0f);
        dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        double m[16];
        dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
        if (EnsureLotDraw(dev)) {
            SetLotDraw(dev);
            const auto lot = [&](const SunWindows::Packed& way, float from, float to, UINT first, UINT end) {
                if (SunWindows::PictureMatrix(way, from, to, kShadowW, kShadowH, m)) DrawLotPart(dev, m, first, end);
            };
            const auto walls = [&](const SunWindows::Packed& way, float from, float to, bool ownWay, bool shut) {
                if (SunWindows::PictureMatrix(way, from, to, kShadowW, kShadowH, m)) DrawLotWalls(dev, m, sl.way, ownWay, shut);
            };
            view(0.0f, 0.001f); // outside, from the window back toward the sun: a roof, a porch, another wing stops all of it
            const SunWindows::Packed out = SunWindows::Pack(g.rows[i], outside); // (along the sun's real way: Sunlight length lowers only what comes in, or a wall far under the sun shut the window)
            walls(out, -kOwnSheet * SunWindows::RayPerMetre(out), -200.0f, true, false);
            walls(out, 0.0f, -200.0f, false, false);
            lot(out, -0.01f, -200.0f, 0, g.lotFlat);
            if (bay) view(sheet / end, past / end), walls(pk[i], sheet, past, true, false); // (that opening is not shut)
            view(past / end, 1.0f);
            walls(pk[i], past, end, true, true);
            view(0.0f, 1.0f);
            walls(pk[i], 0.0f, end, false, true);
            constexpr float kPush = 0.1f; // m: the floors lie a little farther than they are, so that they do not shade themselves
            view(kPush / end, 1.0f);
            lot(pk[i], 0.0f, end - kPush, 0, g.lotFlat);
        }
        const auto things = [&](const std::vector<const ObjectShadows::Caster*>& list, float from) {
            if (!(from < end) || list.empty() || !SunWindows::PictureMatrix(pk[i], from, end, kShadowW, kShadowH, m)) return;
            view(from / end, 1.0f); // (one depth scale for all, from the opening's plane on; each kind is cut at its own distance from it)
            dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, std::bit_cast<DWORD>(1.0f));
            ObjectShadows::Draw(dev, list, m, g.solid2, g.solid3);
        };
        if (bay) things(itself, kBayOwn * perM);
        things(objects, own);
        if (bay) objects.insert(objects.end(), itself.begin(), itself.end());
        if (own < end && !objects.empty()) ObjectShadows::CheckOne(objects); // (last: it may let some of them go)
        sl.shadowOk = true;
        sl.shadowSig = sig;
        for (int k = 0; k < 3; k++) sl.shadowDir[k] = sun[k];
        g.picturesDrawn++;
    }
    if (guard) DepthShare::SetInternalPass(false);
}

// The same for the light that goes out of a lit room, seen from where its lamps are: a window has one of the two at a time. Depth: kLampFirst at the opening, 1
// where the light is followed no farther (SunWindows::LampDepth); 0 to 0.001 what hangs or stands at the window in the room. things: furniture and Sims too
constexpr float kLampFirst = 0.002f, kLampEnd = kLampReach + 0.5f;
float LampPictureDepth(const SunWindows::LampView& k, float t) { return kLampFirst + (1.0f - kLampFirst) * SunWindows::LampDepth(k, kOwnNear, kLampEnd, t); }
// Whether a lit lamp shines from inside it: a lamp's own shade does not stop its light
bool HoldsLamp(const ObjectShadows::Caster* c) {
    constexpr float kMargin = 0.05f; // m: a lamp's light can sit on its model's box
    return std::any_of(g.litLamps.begin(), g.litLamps.end(), [&](const State::LitLamp& l) {
        for (int i = 0; i < 3; i++) { // (along the box's own three sides)
            const float *o = c->corner[0], *e = c->corner[1 << i];
            float at = 0.0f, l2 = 0.0f;
            for (int k = 0; k < 3; k++) at += (l.at[k] - o[k]) * (e[k] - o[k]), l2 += (e[k] - o[k]) * (e[k] - o[k]);
            const float len = std::sqrt(l2);
            if (at < -kMargin * len || at > (len + kMargin) * len) return false;
        }
        return true;
    });
}
// kLampInside, from the wall a window stands in: a bay's curtain hangs there, not at the glass
float LampInside(int i) {
    const float deep = std::fabs(g.toWall[i]);
    return kLampInside + (deep > kBay ? deep : 0.0f);
}
void DrawLampPictures(IDirect3DDevice9* dev, const SunWindows::LampView* views, const bool* want, bool things) {
    if (!Make(dev, kSolid2PsId, g.solid2, g.solidFailed, "the shadow pictures") || !Make(dev, kSolid3PsId, g.solid3, g.solidFailed, "the shadow pictures") || !EnsureShadowPictures(dev)) return;
    static std::vector<const ObjectShadows::Caster*> objects;
    std::optional<ObjectShadows::ReplayGuard> guard;
    for (int i = 0; i < g.rowCount; i++) {
        Slot& sl = g.slots[i];
        if (!want[i]) continue;
        const SunWindows::LampView& k = views[i];
        const float inside = std::min(LampInside(i), k.back - 0.1f);
        float d2 = 0.0f;
        for (int j = 0; j < 3; j++) d2 += (sl.lamp.at[j] - sl.shadowDir[j]) * (sl.lamp.at[j] - sl.shadowDir[j]);
        const bool same = sl.shadowOk && sl.shadowLamp && sl.shadowWins == WindowBars::Version() && sl.shadowWalls == g.meshGen && d2 < 2.5e-5f; // (half a centimetre)
        if (same && (!things || sl.shadowNotes == ObjectShadows::s.version)) continue;
        const bool still = same && sl.shadowStills == ObjectShadows::s.stills;
        sl.shadowNotes = ObjectShadows::s.version, sl.shadowStills = ObjectShadows::s.stills, sl.shadowWins = WindowBars::Version(), sl.shadowWalls = g.meshGen;
        const WindowBars::Window* self = g.mergedWin[i] >= 0 ? &WindowBars::Windows()[g.mergedWin[i]] : nullptr;
        objects.clear();
        const auto look = [&](bool moversOnly) { return things ? ObjectShadows::Gather(k, -inside, kLampEnd, self, objects, sl.shadowStill, moversOnly) : 0ull; };
        if (still && look(true) == sl.shadowSig) continue; // (only Sims and the like moved, none of them in this light)
        const uint64_t sig = look(false);
        if (same && sig == sl.shadowSig) continue;
        std::erase_if(objects, HoldsLamp);
        if (!guard) {
            guard.emplace(dev);
            PictureStates(dev);
        }
        PicturePart(dev, i, 0.0f, 1.0f);
        dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
        double m[16];
        if (EnsureLotDraw(dev)) {
            SetLotDraw(dev);
            constexpr float kPush = 0.02f; // m: the floors lie a little farther than they are, so that they do not shade themselves
            PicturePart(dev, i, LampPictureDepth(k, kOwnSheet), 1.0f);
            if (SunWindows::LampPictureMatrix(k, kOwnSheet, kLampEnd, kShadowW, kShadowH, m)) DrawLotWalls(dev, m, sl.way, true, true);
            PicturePart(dev, i, LampPictureDepth(k, kOwnNear), 1.0f);
            if (SunWindows::LampPictureMatrix(k, kOwnNear, kLampEnd, kShadowW, kShadowH, m)) DrawLotWalls(dev, m, sl.way, false, true);
            PicturePart(dev, i, LampPictureDepth(k, kOwnNear + kPush), 1.0f);
            if (SunWindows::LampPictureMatrix(k, kOwnNear, kLampEnd - kPush, kShadowW, kShadowH, m)) DrawLotPart(dev, m, 0, g.lotFlat);
        }
        if (!objects.empty()) {
            if (inside > 0.0f && SunWindows::LampPictureMatrix(k, -inside, kOwnNear, kShadowW, kShadowH, m)) {
                PicturePart(dev, i, 0.0f, 0.001f);
                ObjectShadows::Draw(dev, objects, m, g.solid2, g.solid3);
            }
            if (SunWindows::LampPictureMatrix(k, kOwnNear, kLampEnd, kShadowW, kShadowH, m)) {
                PicturePart(dev, i, kLampFirst, 1.0f);
                dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, std::bit_cast<DWORD>(1.0f));
                ObjectShadows::Draw(dev, objects, m, g.solid2, g.solid3);
            }
            ObjectShadows::CheckOne(objects); // (last: it may let some of them go)
        }
        sl.shadowOk = sl.shadowLamp = true;
        sl.shadowSig = sig;
        std::memcpy(sl.shadowDir, sl.lamp.at, sizeof sl.shadowDir);
        g.picturesDrawn++;
    }
    if (guard) DepthShare::SetInternalPass(false);
}

struct QuadVertex {
    float x, y, z, rhw, u, v;
};
// A quad over a box of the target, its texture coordinates running over the box's share of a W x H picture
void DrawBox(IDirect3DDevice9* dev, const float b[4], float scale, float W, float H) {
    const float x0 = b[0] * scale - 0.5f, y0 = b[1] * scale - 0.5f, x1 = b[2] * scale - 0.5f, y1 = b[3] * scale - 0.5f;
    const QuadVertex q[4] = {{x0, y0, 0, 1, b[0] / W, b[1] / H}, {x1, y0, 0, 1, b[2] / W, b[1] / H}, {x0, y1, 0, 1, b[0] / W, b[3] / H}, {x1, y1, 0, 1, b[2] / W, b[3] / H}};
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(QuadVertex));
}
// The same over an outline
void DrawShape(IDirect3DDevice9* dev, const SunWindows::Outline& o, float scale, float W, float H) {
    QuadVertex q[SunWindows::Outline::kMost];
    if (o.n < 3) return;
    for (int i = 0; i < o.n; i++) { // (on a sixteenth of a pixel, which the card holds exactly: a corner it had to move would move the picture read there)
        const double x = std::floor(o.at[i][0] * scale * 16.0 + 0.5) / 16.0, y = std::floor(o.at[i][1] * scale * 16.0 + 0.5) / 16.0;
        q[i] = {static_cast<float>(x - 0.5), static_cast<float>(y - 0.5), 0, 1, static_cast<float>(x / scale / W), static_cast<float>(y / scale / H)};
    }
    dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(o.n) - 2, q, sizeof(QuadVertex));
}
void Sampler(IDirect3DDevice9* dev, DWORD stage, IDirect3DBaseTexture9* tex, D3DTEXTUREFILTERTYPE filter) {
    dev->SetTexture(stage, tex);
    dev->SetSamplerState(stage, D3DSAMP_MINFILTER, filter);
    dev->SetSamplerState(stage, D3DSAMP_MAGFILTER, filter);
    dev->SetSamplerState(stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(stage, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(stage, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(stage, D3DSAMP_SRGBTEXTURE, 0);
}
// What every screen pass starts from
void PlainDraw(IDirect3DDevice9* dev) {
    ExtraHooks::RawSetDepthStencilSurface(dev, nullptr); // the depth is sampled, so it must not be bound
    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    static constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kStates[] = {
        {D3DRS_ZENABLE, D3DZB_FALSE}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_ALPHABLENDENABLE, TRUE}, {D3DRS_SEPARATEALPHABLENDENABLE, FALSE}, {D3DRS_BLENDOP, D3DBLENDOP_ADD},
        {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_STENCILENABLE, FALSE}, {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_SCISSORTESTENABLE, FALSE}, {D3DRS_FOGENABLE, FALSE},
        {D3DRS_SRGBWRITEENABLE, FALSE}, {D3DRS_CLIPPLANEENABLE, 0}, {D3DRS_COLORWRITEENABLE, 0xF}};
    for (const auto& [state, value] : kStates) dev->SetRenderState(state, value);
}
void Target(IDirect3DDevice9* dev, IDirect3DSurface9* surf, UINT w, UINT h) {
    D3D9Hooks::CallOriginalSetRenderTarget(dev, 0, surf);
    const D3DVIEWPORT9 vp = {0, 0, w, h, 0.0f, 1.0f};
    dev->SetViewport(&vp);
}

// ---- the dust in the beams ----
constexpr UINT kMotes = 65536;         // in the buffer; a window takes up to half of them from a place of its own in the first half
constexpr float kDustDensest = 640.0f; // motes in a cubic metre with the finest dust and the most of it
constexpr float kDustGain = 3.4f;      // a mote's brightness in the sun's own light
constexpr float kDustMoon = 0.8f;      // the share of that by the moon: its patches are faint, and brighter motes would be stars in a dark room

// What a mote's place and looks are made from: its number and two chances, once for each corner of its triangle. It never changes
bool EnsureDust(IDirect3DDevice9* dev) {
    if (g.dustFailed || !Make(dev, kDustPsId, g.dustPs, g.dustFailed, "the dust")) return false;
    if (!g.dustVs) {
        std::vector<DWORD> code;
        std::string msg;
        if (!ShaderCache::Bytecode(kDustVsId, code, &msg) || FAILED(D3D9Hooks::CallOriginalCreateVertexShader(dev, code.data(), &g.dustVs)) || !g.dustVs) {
            g.dustVs = nullptr, g.dustFailed = true;
            LOG_WARNING(std::format("{} The vertex shader for the dust could not be made{}{}", kLogName, msg.empty() ? "" : ": ", msg));
        }
    }
    if (g.dustFailed || g.dustVb) return !g.dustFailed;
    float* p = nullptr;
    constexpr UINT kBytes = kMotes * 3 * 3 * sizeof(float);
    if (FAILED(dev->CreateVertexBuffer(kBytes, D3DUSAGE_WRITEONLY, D3DFVF_XYZ, D3DPOOL_DEFAULT, &g.dustVb, nullptr)) || !g.dustVb) return g.dustVb = nullptr, false;
    if (FAILED(g.dustVb->Lock(0, kBytes, reinterpret_cast<void**>(&p), 0)) || !p) return SafeRelease(g.dustVb), false;
    uint32_t seed = 0x2545F491u;
    const auto chance = [&seed] { // (xorshift)
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    for (UINT i = 0; i < kMotes; i++) {
        const float y = chance(), z = chance();
        for (UINT k = 0; k < 3; k++) *p++ = static_cast<float>(i * 3 + k), *p++ = y, *p++ = z;
    }
    g.dustVb->Unlock();
    return true;
}

// The motes in the light of every window whose air is on the screen (air), added to the picture, one draw a window. They show without Light shafts too: dust in the
// sun is seen where the air is clear. light: the light's colour x its brightness
void DrawDust(IDirect3DDevice9* dev, const float vp[4][4], const double eye[3], const float sun[3], const float light[3], const bool* air, bool shades, bool roofs, bool moon, float W, float H) {
    if (std::none_of(air, air + g.rowCount, [](bool b) { return b; }) || !EnsureDust(dev)) return;
    constexpr UINT kFrame = 7, kWindow = 7;
    float held[(kFrame + kWindow) * 4], c[(kFrame + kWindow) * 4] = {}; // (the game's own, put back below)
    if (FAILED(dev->GetVertexShaderConstantF(0, held, kFrame + kWindow))) return;
    const float amount = std::clamp(g.p.dustAmount / kMost.dustAmount, 0.0f, 1.0f), fine = std::clamp((g.p.dustFineness - 0.2f) / (kMost.dustFineness - 0.2f), 0.0f, 1.0f);
    for (int r = 0; r < 3; r++) std::memcpy(&c[r * 4], vp[r < 2 ? r : 3], 3 * sizeof(float));
    const auto turn = [](double every, double at) { return static_cast<float>(std::fmod(g.dustClock / every + at, 1.0) * 6.283185307); }; // (a clock that stays small: hours of play would wear a float down)
    c[12] = 2.0f / W, c[13] = 2.0f / H, c[14] = 0.5f * H * std::hypot(vp[1][0], vp[1][1], vp[1][2]), c[15] = 1.1f * amount * std::exp2(-1.5f * (1.0f - fine));
    for (int j = 0; j < 3; j++) c[16 + j] = sun[j];
    c[19] = 0.0025f * std::exp2(-1.2f * fine);
    c[20] = turn(17.0, 0.1), c[21] = turn(23.0, 0.4), c[22] = turn(19.0, 0.7), c[23] = turn(48.0, 0.0) / 6.2831853f;
    c[24] = turn(9.0, 0.3), c[25] = turn(11.0, 0.8), c[26] = turn(13.0, 0.5), c[27] = static_cast<float>(g.dustClock * 0.012);
    D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, 0, c, kFrame);
    D3D9Hooks::CallOriginalSetVertexShader(dev, g.dustVs);
    D3D9Hooks::CallOriginalSetPixelShader(dev, g.dustPs);
    dev->SetFVF(D3DFVF_XYZ);
    dev->SetStreamSource(0, g.dustVb, 0, 3 * sizeof(float));
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCCOLOR); // (added, and never past white)
    const float least = 1.35f + 0.2f * H / 1080.0f, gain = kDustGain * (0.6f + 0.4f * amount); // px
    for (int i = 0; i < g.rowCount; i++) {
        if (!air[i]) continue;
        const SunWindows::Row& r = g.rows[i];
        const Slot& sl = g.slots[i];
        const SunWindows::Packed k = SunWindows::Pack(r, sun);
        const float perM = SunWindows::RayPerMetre(k), wide = k.X[2], high = k.X[3];
        // as far as the light goes: down to the floor of its room, or its whole reach where a storey below may take it
        const float top = r.a[1] + std::max(r.u[1], 0.0f) + std::max(r.v[1], 0.0f) - sl.floorY;
        const float ends = sl.story != kNoStory && sl.space.first == sl.story ? std::min(g.reach, top / std::max(sun[1], 0.01f)) : g.reach;
        float* w = &c[kFrame * 4];
        float along = 0.0f, near2 = 0.0f, mid[3]; // how near the beam comes to the camera
        for (int j = 0; j < 3; j++) w[j] = static_cast<float>(r.a[j] - eye[j]), mid[j] = w[j] + 0.5f * (r.u[j] + r.v[j]), along += mid[j] * sun[j];
        along = std::clamp(along, 0.0f, ends);
        for (int j = 0; j < 3; j++) near2 += (mid[j] - along * sun[j]) * (mid[j] - along * sun[j]);
        if (std::sqrt(near2) - 0.5f * std::hypot(wide, high) > kDustFar) continue;
        const float every = std::max(1.0f / (kDustDensest * wide * high), 18.0f / kMotes); // (a wall of glass has its fill of them 9 m in)
        const UINT count = std::min(static_cast<UINT>(ends / perM / every) + 1, kMotes / 2), first = static_cast<UINT>(i) * (kMotes / 2 / kShaderRows);
        for (int j = 0; j < 3; j++) w[4 + j] = k.U[j], w[8 + j] = k.V[j], w[12 + j] = -k.N[j] / perM, w[24 + j] = light[j] * gain * (moon ? kDustMoon * sl.moon : 1.0f);
        w[3] = every, w[7] = wide, w[11] = high, w[15] = perM;
        w[16] = k.X[0] * perM, w[17] = k.X[1] * perM, w[18] = static_cast<float>(i % kSlotsX), w[19] = static_cast<float>(i / kSlotsX);
        w[20] = static_cast<float>(first), w[21] = std::fmod(0.618034f * static_cast<float>(i), 1.0f), w[22] = shades && sl.shadowOk ? 1.0f : 0.0f, w[23] = roofs ? 1.0f : 0.0f; // (a window keeps its slot, so its motes stay its own)
        w[27] = least * least;
        float edge[4], its[8] = {k.X[0], k.X[1], k.X[2], k.X[3]}; // (cX and cSlot)
        SunWindows::Through(r, k, sun, g.frames[i], edge, &its[6]);
        dev->SetPixelShaderConstantF(14, its, 2);
        dev->SetPixelShaderConstantF(19, edge, 1);
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, kFrame, w, kWindow);
        D3D9Hooks::CallOriginalDrawPrimitive(dev, D3DPT_TRIANGLELIST, first * 3, count);
    }
    D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, 0, held, kFrame + kWindow);
    dev->SetVertexShader(nullptr); // (as PlainDraw has it)
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
}

// The shared copy of the picture, at the picture's size (the light reads what it falls on)
bool SceneCopyFor(IDirect3DDevice9* dev, const D3DSURFACE_DESC& bd) {
    if (g.sceneTex && g.sceneW == bd.Width && g.sceneH == bd.Height) return true;
    SceneCopy::Drop(&g.sceneTex, &g.sceneSurf);
    g.sceneW = bd.Width, g.sceneH = bd.Height;
    return SceneCopy::Acquire(dev, bd.Width, bd.Height, bd.Format, &g.sceneTex, &g.sceneSurf);
}

// Each window's roof picture, from the game's own sun shadow map. That map is a square round the camera, so a window's way to the sun is only partly in it
// from some places: what was seen from a better one is kept while the sun has not moved on, and every change comes in softly
// light: what the game's map is made for (the real sun, before Sunlight length lowers it). sun: where the light comes from, by night the moon's place
// False when there are none to use
bool DrawRoofPictures(IDirect3DDevice9* dev, const float light[3], const float sun[3], bool night, const bool* want) {
    for (int k = 0; k < 3; k++) g.roofSun[k] = sun[k];
    const bool map = gGameShadow && PickGameMatrix(light);
    if (!map && !g.roofTex) return false;
    if (!(night ? Make(dev, kMoonRoofPsId, g.moonRoofPs, g.moonRoofFailed, "the roofs' shade at night") : Make(dev, kRoofPsId, g.roofPs, g.roofFailed, "the roofs' shade"))) return false;
    const bool fresh = !g.roofTex;
    if (!EnsureTarget(dev, g.roofTex, g.roofSurf, kRoofW * kSlotsX, kRoofH * kSlotsY, D3DFMT_A16B16G16R16F)) return false;
    if (fresh)
        for (Slot& s : g.slots) s.roofCover = -1.0f;
    const uint64_t now = GetTickCount64();
    const float ease = 1.0f - std::exp(-static_cast<float>(now - g.roofTick) * (night ? 4.0f : 1.0f) / 300.0f);
    g.roofFrame++;
    g.roofTick = now;
    PlainDraw(dev);
    Target(dev, g.roofSurf, kRoofW * kSlotsX, kRoofH * kSlotsY);
    dev->SetPixelShader(night ? g.moonRoofPs : g.roofPs);
    Sampler(dev, 3, map ? gGameShadow : nullptr, D3DTEXF_LINEAR);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVBLENDFACTOR);
    float c[8 * 4] = {};
    for (int k = 0; k < 3; k++) c[12 + k] = sun[k], c[28 + k] = light[k];
    c[15] = 0.0015f;
    std::memcpy(&c[16], gSmat, sizeof gSmat);
    for (int i = 0; i < g.rowCount; i++) {
        Slot& sl = g.slots[i];
        if (!want[i]) continue;
        const SunWindows::Row& r = g.rows[i];
        int in = 0;
        for (int q = 0; q < 5 && map; q++) // the corners and the middle, along the shader's way
            for (int k = 0; k < 9; k++) {
                const float fu = q == 4 ? 0.5f : ((q & 1) ? 0.95f : 0.05f), fv = q == 4 ? 0.5f : ((q & 2) ? 0.95f : 0.05f), s = k == 0 ? 0.08f : (k == 1 ? 0.3f : (k == 2 ? 0.9f : 0.15f + 1.9f * static_cast<float>(k - 3)));
                float p[3], uv[2];
                for (int j = 0; j < 3; j++) p[j] = r.a[j] + fu * r.u[j] + fv * r.v[j] + s * sun[j];
                for (int j = 0; j < 2; j++) uv[j] = gSmat[j * 4] * p[0] + gSmat[j * 4 + 1] * p[1] + gSmat[j * 4 + 2] * p[2] + gSmat[j * 4 + 3];
                in += uv[0] > 0.04f && uv[0] < 0.96f && uv[1] > 0.04f && uv[1] < 0.96f;
            }
        const float cover = static_cast<float>(in) / 45.0f, x = static_cast<float>(i % kSlotsX) * kRoofW, y = static_cast<float>(i / kSlotsX) * kRoofH;
        const bool first = sl.roofCover < 0.0f || (sl.roofCover == 0.0f && in > 0); // (0: the map did not reach the window yet, so it was left open. The first true look is not eased in: a roof let the sun through for a second)
        const bool turn = night && (g.roofFrame + i) % 4 != 0; // (32 steps a point: by night one window in four a frame)
        const float turned = std::acos(std::clamp(sun[0] * sl.roofDir[0] + sun[1] * sl.roofDir[1] + sun[2] * sl.roofDir[2], -1.0f, 1.0f)) * 57.29578f;
        const bool jump = first || turned > 3.0f, full = jump || sl.roofAgain;
        if (first && in == 0) { // nothing known: open
            const D3DRECT rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x) + static_cast<LONG>(kRoofW), static_cast<LONG>(y) + static_cast<LONG>(kRoofH)};
            dev->Clear(1, &rc, D3DCLEAR_TARGET, 0xFFFFFFFF, 1.0f, 0);
        } else {
            if (!map || (turn && !full) || (!first && !sl.roofAgain && cover + 0.01f < sl.roofCover * std::max(0.0f, 1.0f - turned / 6.0f))) continue;
            const DWORD a = full ? 255u : static_cast<DWORD>(std::clamp(ease * 255.0f + 0.5f, 1.0f, 255.0f));
            dev->SetRenderState(D3DRS_BLENDFACTOR, a * 0x01010101u);
            for (int k = 0; k < 3; k++) c[k] = r.a[k], c[4 + k] = r.u[k], c[8 + k] = r.v[k];
            c[3] = g.mergedWin[i] >= 0 && WindowBars::Windows()[g.mergedWin[i]].door ? 1.0f : 0.0f; // (a door's nearest roof points are its own hood and frame, a tall window's are the roof)
            c[11] = std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]);
            dev->SetPixelShaderConstantF(0, c, 8);
            const QuadVertex q[4] = {{x - 0.5f, y - 0.5f, 0, 1, 0, 0}, {x + kRoofW - 0.5f, y - 0.5f, 0, 1, 1, 0}, {x - 0.5f, y + kRoofH - 0.5f, 0, 1, 0, 1}, {x + kRoofW - 0.5f, y + kRoofH - 0.5f, 0, 1, 1, 1}};
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(QuadVertex));
        }
        sl.roofCover = cover;
        sl.roofAgain = jump;
        for (int k = 0; k < 3; k++) sl.roofDir[k] = sun[k];
    }
    return true;
}

// Each window's reach: how freely its light gets to the places of its storey (Soft glow). It hangs on the walls and on the side the sun comes in by, so
// it is worked out once for each, a few windows a frame
void UpdateReach(IDirect3DDevice9* dev, const RtLampProxy::Lot& lot, const float sun[3], const bool* want) {
    constexpr UINT w = WindowReach::kW * kSlotsX, h = WindowReach::kH * kSlotsY;
    bool changed = !g.reachTex;
    g.reachPixels.resize(static_cast<size_t>(w) * h);
    int left = 4;
    for (int i = 0; i < g.rowCount; i++) {
        Slot& sl = g.slots[i];
        if (!want[i]) continue;
        const SunWindows::Row& r = g.rows[i];
        float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
        const float side = n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2] > 0.0f ? -1.0f : 1.0f; // (away from the sun)
        const uint64_t key = (static_cast<uint64_t>(g.wallGen) << 2) | (side > 0.0f ? 3u : 1u);
        if (sl.reachKey == key) continue;
        if (left-- <= 0) break;
        sl.reachKey = key;
        sl.reachOk = false;
        const float bottomW[3] = {r.a[0] + 0.5f * r.u[0], r.a[1] + std::min({0.0f, r.u[1], r.v[1]}), r.a[2] + 0.5f * r.u[2]};
        float mid[3], u[3], in[3], wall[3], floorY = 0.0f;
        RtLampProxy::ToLot(lot, bottomW, mid);
        MiddleOf(SunWindows::Moved(r, g.toWall[i]), in), RtLampProxy::ToLot(lot, in, wall), wall[1] = mid[1];
        RtLampProxy::DirToLot(lot, r.u, u);
        for (float& x : n) x *= side;
        RtLampProxy::DirToLot(lot, n, in);
        const float lu = std::sqrt(u[0] * u[0] + u[2] * u[2]), ln = std::sqrt(in[0] * in[0] + in[2] * in[2]);
        const RtLampProxy::Story* story = WindowReach::StoryOf(lot, wall, mid[1], floorY);
        if (!story || !(lu > 1e-4f) || !(ln > 1e-6f)) continue; // (a glow without walls)
        static std::vector<WindowReach::Wall> walls;
        static uint8_t cells[WindowReach::kW * WindowReach::kH];
        WindowReach::WallsOf(*story, walls);
        const float c[2] = {mid[0], mid[2]}, along[2] = {u[0] / lu, u[2] / lu}, into[2] = {in[0] / ln, in[2] / ln};
        if (const float deep = std::fabs(g.toWall[i]); deep > kBay) // a bay's own two sides, or the glow would leave it before the wall and come in by the next window
            for (const float s : {-0.5f * lu - 0.02f, 0.5f * lu + 0.02f}) {
                const float x = c[0] + s * along[0], z = c[1] + s * along[1];
                walls.push_back({x - 0.2f * into[0], z - 0.2f * into[1], x + deep * into[0], z + deep * into[1]});
                const float on = s > 0.0f ? 0.5f : -0.5f; // (and on along the wall, whose opening is a little wider than the glass)
                walls.push_back({x + deep * into[0], z + deep * into[1], x + deep * into[0] + on * along[0], z + deep * into[1] + on * along[1]});
            }
        WindowReach::Map(walls, c, along, into, lu, cells);
        const uint32_t sill = static_cast<uint32_t>(std::clamp((mid[1] - floorY) / 5.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
        for (int y = 0; y < WindowReach::kH; y++)
            for (int x = 0; x < WindowReach::kW; x++)
                g.reachPixels[(static_cast<size_t>(i / kSlotsX) * WindowReach::kH + y) * w + static_cast<size_t>(i % kSlotsX) * WindowReach::kW + x] =
                    0xFF000000u | (static_cast<uint32_t>(cells[y * WindowReach::kW + x]) << 16) | (sill << 8);
        int from = WindowReach::kW, to = 0, deep = 0; // the cells it gets to at all
        for (int y = 0; y < WindowReach::kH; y++)
            for (int x = 0; x < WindowReach::kW; x++)
                if (cells[y * WindowReach::kW + x]) from = std::min(from, x), to = std::max(to, x), deep = y;
        const auto along2 = [](int x) { return static_cast<float>(x - WindowReach::kW / 2) * WindowReach::kCell; }; // (a cell more all round: they are read smoothly. The last ones go on for ever)
        sl.glowRoom = {from < 2 ? -60.0f : along2(from - 1), to > WindowReach::kW - 3 ? 60.0f : along2(to + 2), deep > WindowReach::kH - 3 ? 60.0f : static_cast<float>(deep + 2) * WindowReach::kCell, static_cast<float>(sill) * 5.0f / 255.0f};
        sl.reachOk = changed = true;
    }
    if (!changed) return;
    if (!g.reachTex && (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.reachTex, nullptr)) || !g.reachTex)) {
        g.reachTex = nullptr;
        return;
    }
    D3DLOCKED_RECT lr{};
    if (FAILED(g.reachTex->LockRect(0, &lr, nullptr, D3DLOCK_DISCARD)) || !lr.pBits) return SafeRelease(g.reachTex); // (made again next frame)
    for (UINT y = 0; y < h; y++) std::memcpy(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch, &g.reachPixels[static_cast<size_t>(y) * w], w * 4);
    g.reachTex->UnlockRect(0);
}

void ReleaseQueries() {
    for (int i = 0; i < State::kQ; i++) {
        SafeRelease(g.qDisjoint[i]);
        SafeRelease(g.qBegin[i]);
        SafeRelease(g.qEnd[i]);
        SafeRelease(g.qFreq[i]);
        g.qIssued[i] = false;
    }
    g.gpuMs = -1.0f;
}

// Everything the device made: before a reset, and when the feature goes off
void PlaceRows(const std::vector<Pick>& picks);
// Nothing of the lot is known any more: it is read again at the next pass
void ForgetLot() {
    PlaceRows({});
    g.picks.clear(), g.openings.clear(), g.openingSite.clear();
    g.lotGen = g.picksGen = g.meshGen = 0;
    g.lot.reset();
    g.lotVerts.clear();
    g.mesh = {}, g.sight.clear(), g.sightWas.clear(), g.openRooms.clear(), g.airRooms.clear(), g.litLamps.clear();
    SafeRelease(g.lotVb);
}
void ReleaseDeviceObjects() {
    ReleasePictures();
    ReleaseSpeedTargets();
    ReleaseQueries();
    DropGameShadow();
    ObjectShadows::Release();
    WindowBars::Forget();
    ForgetLot(); // (its openings and windows are told by their places in the lists just emptied)
    g.shadowFailed = false;
}
void OnPreReset(IDirect3DDevice9*) { ReleaseDeviceObjects(); }


float Distance2(const float a[3], const float b[3]) { return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); }

// The windows keep their slots from frame to frame, so their pictures stay theirs: each takes the slot of the same window in the last frame, a new one a free slot
void PlaceRows(const std::vector<Pick>& picks) {
    bool taken[kShaderRows] = {};
    int at[kShaderRows];
    const int n = std::min(static_cast<int>(picks.size()), kShaderRows);
    const auto same = [](const SunWindows::Row& a, const SunWindows::Row& b) {
        float ca[3], cb[3], d = 0.0f, lu = 0.0f, lv = 0.0f;
        MiddleOf(a, ca), MiddleOf(b, cb);
        for (int k = 0; k < 3; k++) d += (ca[k] - cb[k]) * (ca[k] - cb[k]);
        if (!(d < 0.25f * 0.25f)) return false; // (nearly always)
        for (int k = 0; k < 3; k++) lu += (a.u[k] - b.u[k]) * (a.u[k] - b.u[k]), lv += (a.v[k] - b.v[k]) * (a.v[k] - b.v[k]);
        return lu < 0.3f * 0.3f && lv < 0.3f * 0.3f;
    };
    for (int i = 0; i < n; i++) {
        at[i] = -1;
        for (int s = 0; s < kShaderRows && at[i] < 0; s++)
            if (g.slots[s].used && !taken[s] && same(g.slots[s].row, picks[i].row)) at[i] = s, taken[s] = true;
    }
    for (int i = 0; i < n; i++)
        for (int s = 0; s < kShaderRows && at[i] < 0; s++)
            if (!taken[s]) at[i] = s, taken[s] = true, g.slots[s] = Slot{};
    g.rowCount = 0;
    for (int s = 0; s < kShaderRows; s++) {
        g.rows[s] = SunWindows::Row{}; // (no size: an empty slot)
        g.mergedWin[s] = -1, g.toWall[s] = 0.0f, g.frames[s] = {};
        if (!taken[s]) g.slots[s] = Slot{};
    }
    for (int i = 0; i < n; i++) {
        const int s = at[i];
        Slot& sl = g.slots[s];
        if (sl.wall != picks[i].wall) sl.wall = picks[i].wall, sl.shadowOk = false, sl.reachKey = 0, sl.roomGen = 0;
        if (std::memcmp(&sl.row, &picks[i].row, sizeof sl.row) != 0) sl.shadowOk = false, sl.reachKey = 0, sl.roofCover = std::min(sl.roofCover, 0.0f), sl.row = picks[i].row; // (the reach stays the old one until its turn)
        sl.used = true;
        g.rows[s] = picks[i].row;
        g.mergedWin[s] = picks[i].win, g.toWall[s] = picks[i].wall, g.frames[s] = picks[i].frame;
        g.inSide[s] = picks[i].inside;
        g.rowCount = std::max(g.rowCount, s + 1);
    }
}

// Whether a window or a door stands in one of the active lot's openings, and not in the wall beside it: a window moved on by a single square has its new
// opening half a metre from where its middle was, along the wall or round the corner
bool OfLot(const SunWindows::Row& w) {
    float c[3];
    MiddleOf(w, c);
    const auto in = [&](const SunWindows::Row& r) {
        const float along = r.u[0] * w.u[0] + r.u[2] * w.u[2];
        return Distance2(r.a, c) < 144.0f && along * along > 0.64f * (r.u[0] * r.u[0] + r.u[2] * r.u[2]) * (w.u[0] * w.u[0] + w.u[2] * w.u[2]) && SunWindows::InRow(r, c, 0.3f);
    };
    return std::any_of(g.openings.begin(), g.openings.end(), in) || std::any_of(WindowBars::g.sites.begin(), WindowBars::g.sites.end(), [&](const WindowBars::Site& s) { return in(s.row); });
}

// Whether a drawn window stands in a hole of the lot's walls, whatever kind of hole that is
bool InHole(const RtLampProxy::Lot& lot, const WindowBars::Window& w) {
    const SunWindows::Row r = WindowBars::InWall(w);
    float c[3], e[3], p[3], q[3];
    MiddleOf(r, c);
    for (int k = 0; k < 3; k++) e[k] = c[k] + r.u[k];
    RtLampProxy::ToLot(lot, c, p);
    RtLampProxy::ToLot(lot, e, q);
    const float ux = q[0] - p[0], uz = q[2] - p[2], ul = std::sqrt(ux * ux + uz * uz);
    for (const RtLampProxy::Story& s : lot.stories)
        for (const RtLampProxy::Edge& h : s.edges) {
            if (!h.open && !h.kind) continue;
            const float dx = h.x1 - h.x0, dz = h.z1 - h.z0, len = std::sqrt(dx * dx + dz * dz), rx = p[0] - h.x0, rz = p[2] - h.z0;
            if (!(len > 0.0f) || p[1] < h.base || p[1] > h.base + 3.5f || std::fabs(rx * dz - rz * dx) > 0.5f * len || std::fabs(ux * dx + uz * dz) < 0.8f * ul * len) continue;
            if (const float along = (rx * dx + rz * dz) / len; along > -0.3f && along < len + 0.3f) return true;
        }
    return false;
}
// Whether its middle lies in the active lot's square, in or off its walls
bool OnLot(const RtLampProxy::Lot& lot, const WindowBars::Window& w) {
    if (lot.stories.empty() || !SunWindows::RigidLot(lot)) return false;
    float c[3], p[3];
    MiddleOf(WindowBars::RowOf(w), c);
    RtLampProxy::ToLot(lot, c, p);
    return p[0] >= 0.0f && p[2] >= 0.0f && p[0] <= static_cast<float>(lot.stories.front().w) && p[2] <= static_cast<float>(lot.stories.front().h);
}

// Whether the camera of the last frame had this place well on the screen
bool InView(const float p[3]) {
    if (g.goodAge >= kNoCamera) return false;
    float h[4];
    for (int i = 0; i < 4; i++) h[i] = g.goodVp[i][0] * p[0] + g.goodVp[i][1] * p[1] + g.goodVp[i][2] * p[2] + g.goodVp[i][3];
    return h[3] > 0.1f && std::fabs(h[0]) < 0.9f * h[3] && std::fabs(h[1]) < 0.9f * h[3];
}

// Every window there is: the windows, glass doors and arches the game's draws gave (their glass and real bars), then every opening of the lot none of those
// covers, a plain patch. Worked out again when one of them is new, and a few times a second (which were drawn lately)
void MergeRows(const RtLampProxy::Lot& lot) {
    using WindowBars::RowOf;
    const auto& wins = WindowBars::Windows();
    const ULONGLONG now = GetTickCount64();
    if (g.picksGen == g.lotGen && g.picksVersion == WindowBars::Version() && now < g.picksAt) return;
    g.picksGen = g.lotGen, g.picksVersion = WindowBars::Version(), g.picksAt = now + 200, g.picksNew = true;
    std::vector<Pick>& picks = g.picks;
    static std::vector<std::array<float, 3>> mid;
    static std::vector<float> radius;
    picks.clear();
    mid.resize(wins.size());
    radius.resize(wins.size());
    for (size_t w = 0; w < wins.size(); w++) {
        MiddleOf(RowOf(wins[w]), mid[w].data());
        float u2 = 0.0f, v2 = 0.0f;
        for (int k = 0; k < 3; k++) u2 += wins[w].u[k] * wins[w].u[k], v2 += wins[w].v[k] * wins[w].v[k];
        radius[w] = 0.5f * std::sqrt(u2 + v2) + 0.6f;
    }
    // a window's copy that will not be drawn again (another window was put in its place): the game draws the other one from nearer than this one was still drawn
    const auto gone = [&](size_t f, size_t c) {
        return now - wins[f].seen > 4000 && now - wins[c].seen <= 250 && g.camKnown && Distance2(mid[c].data(), g.camPos) < 0.64f * wins[f].farSeen * wins[f].farSeen;
    };
    // what was drawn at a place, and is not any more though the camera looks at it from nearer than that: a window dragged along a wall leaves one at each stop
    const auto left = [&](size_t w) { return now - wins[w].seen > 500 && g.camKnown && Distance2(mid[w].data(), g.camPos) < 0.64f * wins[w].farSeen * wins[w].farSeen && InView(mid[w].data()); };
    // a window the player holds off the walls lights nothing, though it is drawn there. (A new one: whether it is in the hand is known a moment later)
    const bool hand = RtOutdoorLamps::WindowInHand();
    const auto held = [&](size_t w) {
        WindowBars::Window& win = WindowBars::g.windows[w];
        if (!win.carried && !(hand && now - win.first <= WindowBars::kCarriedMs) && !(win.portal && now - win.first <= 500)) return false;
        if (!OnLot(lot, win) || InHole(lot, win)) return false;
        return win.carried |= hand, true;
    };
    // what the lot says of a row, asked once for each lot
    struct Said {
        float side = 0.0f;
        bool ofLot = false;
        int story = kNoStory, room = 0;
        float in[3] = {};
    };
    static std::unordered_map<uint64_t, Said> said;
    static uint32_t saidOf = 0;
    if (saidOf != g.lotGen || said.size() > 2048) said.clear(), saidOf = g.lotGen;
    const auto ask = [&](const SunWindows::Row& r) {
        const auto [it, fresh] = said.try_emplace(ObjectShadows::HashOf(&r, sizeof r));
        if (fresh) {
            float c[3], m[3], floorY = 0.0f;
            MiddleOf(r, c);
            RtLampProxy::ToLot(lot, c, m);
            const RtLampProxy::Story* s = WindowReach::StoryOf(lot, m, m[1], floorY);
            it->second = {RoomSide(lot, r), OfLot(r), s ? s->story : kNoStory};
            const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], 0.0f, r.u[0] * r.v[1] - r.u[1] * r.v[0]}, nl = std::sqrt(n[0] * n[0] + n[2] * n[2]);
            if (s && nl > 1e-6f && it->second.side != 0.0f) {
                const float in[3] = {c[0] + 0.5f * it->second.side * n[0] / nl, c[1], c[2] + 0.5f * it->second.side * n[2] / nl};
                RtLampProxy::ToLot(lot, in, it->second.in);
                it->second.room = RtLampProxy::RoofedRoomAt(lot, s->story, it->second.in);
            }
        }
        return it->second;
    };
    // the sun gets to an opening between two rooms by another window alone, whose own light shines on through it. And without glass, only one between a room
    // and the open air counts: under the sky the game lights the ground itself
    const auto useless = [](float side, bool bare) { return side == kInner || (bare && side == 0.0f); };
    // the same window twice: one object drawn with other meshes, or two reads in one place
    const auto twice = [&](size_t a, size_t b) {
        const float d = Distance2(mid[a].data(), mid[b].data());
        if (d > radius[a] * radius[a]) return false;
        return wins[a].place == wins[b].place || (d <= 0.35f * 0.35f && SunWindows::InRow(RowOf(wins[b]), mid[a].data(), 0.15f) && SunWindows::InRow(RowOf(wins[a]), mid[b].data(), 0.15f));
    };
    // two reads that let the same light in: the inner and the outer face of one window, or its near and its far model. Neither replaced the other, and going from one
    // to the other moves the light by the frame's thickness (0.3 m along a wall the sun grazes)
    const auto alike = [&](size_t a, size_t b) {
        return wins[a].place == wins[b].place && std::fabs(WindowBars::MeshOf(wins[a]).openShare - WindowBars::MeshOf(wins[b]).openShare) < 0.02f && std::fabs(radius[a] - radius[b]) < 0.02f && Distance2(mid[a].data(), mid[b].data()) < 0.15f * 0.15f;
    };
    // What does not stand takes no other's place either. With a window read three times (its near model twice, for the game lets go of the buffers and makes them
    // again, and its far one) each was left out for the next one, and the lot's own narrow opening gave the light from afar
    static std::vector<char> off;
    off.assign(wins.size(), 0);
    for (size_t w = 0; w < wins.size(); w++) {
        const SunWindows::Row rw = WindowBars::InWall(wins[w]);
        off[w] = (left(w) && !ask(rw).ofLot) || held(w) || useless(ask(rw).side, WindowBars::MeshOf(wins[w]).kind == WindowMask::Kind::Gap);
        for (size_t v = 0; v < wins.size() && !off[w] && now - wins[w].seen > 4000; v++) off[w] = v != w && gone(w, v) && twice(w, v) && !alike(w, v);
    }
    // a bare frame over a window with bars (one object set into another) is left out: both would add their light and fill the bars in. (Before the next step: the
    // frame may have the more triangles, and each would put the other out)
    for (size_t w = 0; w < wins.size(); w++)
        for (size_t v = 0; v < wins.size() && !off[w]; v++)
            if (off[v] != 1 && wins[v].place != wins[w].place && WindowBars::MeshOf(wins[v]).openShare < WindowBars::MeshOf(wins[w]).openShare - 0.02f && Distance2(mid[w].data(), mid[v].data()) <= radius[w] * radius[w] &&
                SunWindows::InRow(RowOf(wins[w]), mid[v].data(), 0.1f) && !gone(v, w))
                off[w] = 2;
    // the game draws a window as a coarse or a fine model by the camera's distance: the one from the finest model stands, whichever the game draws now, so the
    // light keeps its shape as the camera moves
    for (size_t w = 0; w < wins.size(); w++) {
        if (off[w]) continue;
        const UINT pw = WindowBars::MeshPrims(wins[w]);
        bool out = false, recent = now - wins[w].seen <= 4000;
        for (size_t v = 0; v < wins.size() && !out; v++) {
            if (v == w || off[v] || !twice(w, v)) continue;
            const UINT pv = WindowBars::MeshPrims(wins[v]);
            out = pv > pw || (pv == pw && v < w);
            recent |= now - wins[v].seen <= 4000;
        }
        if (out) continue;
        Pick& p = picks.emplace_back(Pick{RowOf(wins[w]), static_cast<int>(w), wins[w].wall, WindowBars::MeshOf(wins[w]).frame, recent});
        for (size_t v = 0; v < wins.size(); v++)
            if (v != w && alike(w, v)) SunWindows::JoinFrames(p.row, p.frame, RowOf(wins[v]), WindowBars::MeshOf(wins[v]).frame, WindowMask::kLean);
    }
    const size_t seen = picks.size();
    const auto covered = [&](const SunWindows::Row& r) {
        float c[3];
        MiddleOf(r, c);
        const float half = 0.2f + 0.5f * std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2] + r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]); // (two farther apart than this and the other's radius do not overlap)
        for (size_t i = 0; i < seen; i++) // (against the windows only: two openings side by side are two)
            if (const size_t w = static_cast<size_t>(picks[i].win); Distance2(c, mid[w].data()) < (half + radius[w]) * (half + radius[w]) &&
                                                                    (SunWindows::SameGlass(WindowBars::InWall(wins[w]), r) || SunWindows::SameGlass(WindowBars::RowOf(wins[w]), r))) return true; // (the lot gives a bay's place in its wall, or out at its glass)
        return false;
    };
    for (size_t i = 0; i < g.openings.size(); i++) {
        const SunWindows::Row& r = g.openings[i];
        const int site = g.openingSite[i];
        const bool bare = site >= 0 && WindowBars::g.sites[site].kind == RtLampProxy::kArchCut;
        if ((bare && WindowBars::Shut(static_cast<size_t>(site))) || useless(ask(r).side, bare) || covered(r)) continue;
        picks.push_back({r, -1, 0.0f, {}, false, true});
    }
    for (Pick& p : picks) {
        const Said s = ask(SunWindows::Moved(p.row, p.wall));
        p.inside = s.side, p.ofLot |= s.ofLot, p.story = s.story, p.room = s.room;
        std::memcpy(p.in, s.in, sizeof p.in);
    }
}

// The light of a storey the camera hides falls through a hole in its floor alone, and only from a window the draws gave: the plain opening of one that was
// never seen is no shape for its light, and nothing says what stands before it
bool FallsHidden(int win) { return g.openFloors && win >= 0; }

// What the last choice among more windows than there are slots was made for
struct ChosenFor {
    float vp[4][4] = {}, cam[3] = {}, sun[3] = {}, reach = 0.0f;
    uint64_t lit = 0;
    uint32_t mesh = 0;
    int story = 0;
    bool lamps = false, floors = false, camKnown = false;
};
ChosenFor gChosenFor;
bool gChosen = false; // it changed no slot: with the same things to go by it stands

// The slots go to those windows. With more than there are slots for (a large house), first the ones the sun can come in by, then the ones whose light is on the
// screen, the active lot's, the ones of a storey the camera shows, the ones drawn lately, by night those of the lit rooms, and the nearest; one that has a slot keeps it over another about as far away
void ChooseRows(const RtLampProxy::Lot* lot, const float vp[4][4], const float sun[3], bool lamps) {
    if (g.picks.size() <= kShaderRows) {
        if (g.picksNew) PlaceRows(g.picks);
        g.picksNew = gChosen = false;
        return;
    }
    float turned = 0.0f;
    for (int k = 0; k < 3; k++) turned += (sun[k] - gChosenFor.sun[k]) * (sun[k] - gChosenFor.sun[k]);
    if (gChosen && !g.picksNew && turned < 1.0e-6f && std::memcmp(vp, gChosenFor.vp, sizeof gChosenFor.vp) == 0 && std::memcmp(g.camPos, gChosenFor.cam, sizeof gChosenFor.cam) == 0 && g.camKnown == gChosenFor.camKnown &&
        g.reach == gChosenFor.reach && g.litTick == gChosenFor.lit && g.meshGen == gChosenFor.mesh && g.shownStory == gChosenFor.story && lamps == gChosenFor.lamps && g.openFloors == gChosenFor.floors) return; // (MergeRows makes the picks anew five times a second, and the choice with them)
    g.picksNew = false;
    static std::vector<Pick> best;
    best = g.picks;
    for (Pick& p : best) {
        const SunWindows::Row& r = p.row;
        float c[3], box[4];
        MiddleOf(r, c);
        p.order = g.camKnown ? Distance2(c, g.camPos) : 0.0f;
        for (const Slot& s : g.slots)
            if (s.used && s.row.a[0] == r.a[0] && std::memcmp(&s.row, &r, sizeof s.row) == 0) p.order *= 0.6f;
        if (!p.ofLot) p.order += 1.0e7f;
        if (!p.recent) p.order += 1.0e6f;
        const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
        const bool out = p.inside * (n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2]) > 0.0f; // (the sun stands on the room's side: its light goes out there)
        const bool hidden = p.story > g.shownStory && !FallsHidden(p.win); // (the sun's and the moon's light is not drawn in a hidden room; its lamps' is, outside)
        bool shown = !out && !hidden && SunWindows::BeamBox(vp, r, sun, g.reach, 0.2f, 1000.0f, 1000.0f, box);
        const bool above = p.story > g.shownStory; // (what of its light is seen came down through a hole in its floor)
        bool lit = false;
        if (lamps && (!shown || above) && p.inside != 0.0f) { // (a lit room's light goes the other way, straight out)
            const float away[3] = {p.inside * n[0], 0.3f, p.inside * n[2]}, al = std::sqrt(away[0] * away[0] + away[1] * away[1] + away[2] * away[2]), dir[3] = {away[0] / al, away[1] / al, away[2] / al};
            const bool falls = SunWindows::BeamBox(vp, r, dir, 8.0f, 0.2f, 1000.0f, 1000.0f, box);
            const auto space = lot && p.room > 0 ? SpaceOf(*lot, p.story, p.room, p.in) : std::pair{p.story, p.room};
            lit = falls && std::any_of(g.litLamps.begin(), g.litLamps.end(), [&](const State::LitLamp& l) { return l.space == space; });
            if (!shown && !lit) p.order += 1.0e5f;
            shown |= falls;
        }
        if (above && !lit) p.order += 2.0e6f;
        if (!shown) p.order += out ? 1.0e9f : 1.0e8f;
    }
    std::partial_sort(best.begin(), best.begin() + kShaderRows, best.end(), [](const Pick& a, const Pick& b) { return a.order < b.order; });
    best.resize(kShaderRows);
    SunWindows::Row was[kShaderRows];
    std::memcpy(was, g.rows, sizeof was);
    PlaceRows(best);
    gChosen = std::memcmp(was, g.rows, sizeof was) == 0; // (a window that has a slot is preferred: only a choice that changed none stands)
    std::memcpy(gChosenFor.vp, vp, sizeof gChosenFor.vp), std::memcpy(gChosenFor.cam, g.camPos, sizeof gChosenFor.cam), std::memcpy(gChosenFor.sun, sun, sizeof gChosenFor.sun);
    gChosenFor.camKnown = g.camKnown, gChosenFor.reach = g.reach, gChosenFor.lit = g.litTick, gChosenFor.mesh = g.meshGen, gChosenFor.story = g.shownStory, gChosenFor.lamps = lamps, gChosenFor.floors = g.openFloors;
}

// The part of a picture's softness the setting gives, worked into the bars: a blur as wide as the soft edge (rx, ry: its half width in pixels)
void Soften(std::vector<uint8_t>& pic, float rx, float ry) {
    static std::vector<float> from, to;
    const auto pass = [&](int n, int lines, int step, int next, float r) { // (weights fall in a line to 0 at r)
        const int reach = static_cast<int>(std::ceil(r)) - 1;
        if (reach < 1) return;
        std::vector<float> w(static_cast<size_t>(reach) + 1);
        float sum = 0.0f;
        for (int k = 0; k <= reach; k++) w[k] = 1.0f - static_cast<float>(k) / r, sum += k ? 2.0f * w[k] : w[k];
        std::fill(to.begin(), to.end(), 0.0f); // (whole rows at a time, whichever way it goes: a column at a time took seven times as long)
        for (int k = -reach; k <= reach; k++) {
            const float part = w[std::abs(k)] / sum;
            if (step == 1)
                for (int l = 0; l < lines; l++) {
                    const float* f = &from[static_cast<size_t>(l) * next];
                    float* t = &to[static_cast<size_t>(l) * next];
                    const int a = std::clamp(-k, 0, n), b = std::clamp(n - k, 0, n);
                    for (int i = 0; i < a; i++) t[i] += part * f[0];
                    for (int i = a; i < b; i++) t[i] += part * f[i + k];
                    for (int i = b; i < n; i++) t[i] += part * f[n - 1];
                }
            else
                for (int i = 0; i < n; i++) {
                    const float* f = &from[static_cast<size_t>(std::clamp(i + k, 0, n - 1)) * step];
                    float* t = &to[static_cast<size_t>(i) * step];
                    for (int l = 0; l < lines; l++) t[l] += part * f[l];
                }
        }
        from.swap(to);
    };
    from.assign(pic.begin(), pic.end());
    to.resize(from.size());
    pass(WindowMask::kW, WindowMask::kH, 1, WindowMask::kW, rx);
    pass(WindowMask::kH, WindowMask::kW, WindowMask::kW, 1, ry);
    for (size_t i = 0; i < pic.size(); i++) pic[i] = static_cast<uint8_t>(from[i] + 0.5f);
}

// One slot's picture: the window's bars
void PaintBars(int i, const D3DLOCKED_RECT& lr) {
    if (g.mergedWin[i] < 0) return; // (all open)
    const auto& bars = WindowBars::MeshOf(WindowBars::Windows()[g.mergedWin[i]]).bars;
    std::vector<uint8_t> pic(bars.begin(), bars.end());
    size_t sum = 0;
    for (const uint8_t v : pic) sum += v;
    const uint32_t openB = static_cast<uint32_t>(sum / pic.size()); // (B: the share of the opening that is open glass, for the glow)
    const SunWindows::Row& rw = g.rows[i];
    const float lu = std::sqrt(std::max(rw.u[0] * rw.u[0] + rw.u[1] * rw.u[1] + rw.u[2] * rw.u[2], 1e-6f)), lv = std::sqrt(std::max(rw.v[0] * rw.v[0] + rw.v[1] * rw.v[1] + rw.v[2] * rw.v[2], 1e-6f));
    const float soft = 0.7f * g.p.softEdge; // (half the soft edge of the patch itself)
    Soften(pic, soft / lu * WindowMask::kW, soft / lv * WindowMask::kH);
    for (int j = 0; j < WindowMask::kH; j++) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(j) * lr.Pitch);
        for (int x = 0; x < WindowMask::kW; x++) row[x] = 0xFF000000u | (static_cast<uint32_t>(pic[static_cast<size_t>(j) * WindowMask::kW + x]) << 16) | 0x0000FF00u | openB;
    }
}

// The bars' pictures of the rows in use, one slot each in one texture. Only the slots whose window or softness changed are made again: with more
// windows than slots one or two change hands as the camera moves, and all 40 took 2 to 8 ms
void UpdateBars(IDirect3DDevice9* dev) {
    uint64_t sig = 1469598103934665603ull;
    for (int i = 0; i < g.rowCount; i++) {
        sig = ObjectShadows::HashOf(&g.rows[i], sizeof g.rows[i], ObjectShadows::Mix(sig, WindowBars::ShapeKey(g.mergedWin[i])));
    }
    sig = (sig ^ std::bit_cast<uint32_t>(g.p.softEdge)) * 1099511628211ull;
    sig = (sig ^ static_cast<uint64_t>(g.rowCount)) * 1099511628211ull;
    if (sig == g.barsSig) return;
    g.barsSig = sig;
    constexpr UINT kAtlasW = WindowMask::kW * kSlotsX, kAtlasH = WindowMask::kH * kSlotsY;
    if (!g.barsTex) {
        std::fill(std::begin(g.barsSlot), std::end(g.barsSlot), 0ull);
        if (FAILED(dev->CreateTexture(kAtlasW, kAtlasH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g.barsTex, nullptr))) g.barsTex = nullptr;
        if (!g.barsSys && FAILED(dev->CreateTexture(kAtlasW, kAtlasH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g.barsSys, nullptr))) g.barsSys = nullptr;
        if (!g.barsTex || !g.barsSys) { // (not tried again until the windows change: the patches stay plain)
            SafeRelease(g.barsTex);
            SafeRelease(g.barsSys);
            return;
        }
    }
    IDirect3DSurface9 *from = nullptr, *to = nullptr;
    if (FAILED(g.barsSys->GetSurfaceLevel(0, &from)) || FAILED(g.barsTex->GetSurfaceLevel(0, &to))) {
        SafeRelease(from);
        return;
    }
    for (int i = 0; i < kSlotsX * kSlotsY; i++) {
        uint64_t one = 1469598103934665603ull;
        if (i < g.rowCount) {
            one = ObjectShadows::Mix(ObjectShadows::Mix(one, WindowBars::ShapeKey(g.mergedWin[i])), std::bit_cast<uint32_t>(g.p.softEdge));
            one = ObjectShadows::HashOf(&g.rows[i], sizeof g.rows[i], one);
        }
        if (g.barsSlot[i] == one) continue;
        const RECT at = {(i % kSlotsX) * WindowMask::kW, (i / kSlotsX) * WindowMask::kH, (i % kSlotsX + 1) * WindowMask::kW, (i / kSlotsX + 1) * WindowMask::kH};
        D3DLOCKED_RECT lr{};
        if (FAILED(g.barsSys->LockRect(0, &lr, &at, 0)) || !lr.pBits) continue;
        for (int y = 0; y < WindowMask::kH; y++) std::memset(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch, 0, WindowMask::kW * 4); // G 0: no picture
        if (i < g.rowCount) PaintBars(i, lr);
        g.barsSys->UnlockRect(0);
        const POINT corner = {at.left, at.top};
        if (SUCCEEDED(dev->UpdateSurface(from, &at, to, &corner))) g.barsSlot[i] = one;
    }
    from->Release();
    to->Release();
}

// The lot with its storeys under the ground among the others: no lamp asks for those, so the lot keeps them apart
std::shared_ptr<const RtLampProxy::Lot> WithBasements(std::shared_ptr<const RtLampProxy::Lot> lot) {
    static std::shared_ptr<const RtLampProxy::Lot> from, all;
    if (!lot || lot->basements.empty()) return from = all = nullptr, lot;
    if (from != lot) {
        auto l = std::make_shared<RtLampProxy::Lot>(*lot);
        l->stories.front().removed = l->groundRemoved;
        l->stories.insert(l->stories.begin(), l->basements.begin(), l->basements.end()), l->basements.clear();
        from = std::move(lot), all = std::move(l);
    }
    return all;
}

std::shared_ptr<const RtLampProxy::Lot> RefreshOpenings() {
    uint32_t gen = 0;
    uint32_t walls = 0; // (another number for the walls: new panes alone redraw no wall, shadow or reach)
    g.shownStory = INT_MAX;
    const auto lot = WithBasements(RtOutdoorLamps::ProxyLot(gen, &walls, &g.shownStory));
    if (!lot) return ForgetLot(), nullptr;
    if (g.wallGen != walls) // (a roof may have changed: any view of the game's sun shadow is better than the old one)
        for (Slot& sl : g.slots) sl.roofCover = std::min(sl.roofCover, 0.0f);
    g.wallGen = walls;
    RefreshMesh(*lot, walls);
    g.lot = lot;
    const bool newLot = gen != g.lotGen;
    const ULONGLONG now = GetTickCount64();
    if (newLot) {
        g.lotGen = gen;
        g.openings = SunWindows::BuildPanes(*lot);
        g.paneCount = static_cast<int>(g.openings.size());
        g.openingSite.assign(g.openings.size(), -1);
        std::vector<WindowBars::Site> sites;
        g.edgeCount = 0;
        for (const SunWindows::Cut& e : SunWindows::Cuts(*lot)) {
            sites.push_back({e.row, e.kind});
            if (!e.through) continue;
            g.edgeCount++;
            bool has = false; // (a window with no light of its own in the game has no pane)
            for (int i = 0; i < g.paneCount && !has; i++) has = SunWindows::SameGlass(g.openings[i], e.row);
            if (!has) g.openings.push_back(e.row), g.openingSite.push_back(static_cast<int>(sites.size()) - 1);
        }
        g.picksGen = 0;
        WindowBars::SetSites(std::move(sites));
        // the windows and doors the draws gave: the ones this lot still has keep their bars (one on a hidden storey is not drawn to be read again), and so do
        // the ones of this very frame (another lot's). The others go: one that was sold takes its light with it at once
        WindowBars::KeepWindows([](const WindowBars::Window& w) { return WindowBars::DrawnNow(w) || OfLot(WindowBars::InWall(w)); });
        LOG_INFO(std::format("{} {} glass panes and {} wall openings read (lot generation {}; the lot lists {} glass panes, {})", kLogName, g.paneCount, g.edgeCount, gen,
                             lot->panes.size(), SunWindows::RigidLot(*lot) ? "rigid" : "not rigid, so no panes are used"));
    }
    WindowBars::LetGoMoved(now, RtOutdoorLamps::WindowsMoving(), [&](const WindowBars::Window& w) { return !OnLot(*lot, w) || InHole(*lot, w); });
    WindowBars::MakeRoom([&](const WindowBars::Window& w) { return now - w.seen <= 4000 || OfLot(WindowBars::InWall(w)); }); // (4 s: MergeRows' drawn lately)
    MergeRows(*lot);
    return lot;
}

// What was seen before but is not drawn now stands there still: on a storey the camera hides, or at a window (a curtain in a wall that is cut away). False for
// what is gone
bool StandsHidden(const float at[3]) {
    if (float p[3]; g.lot) {
        RtLampProxy::ToLot(*g.lot, at, p);
        if (WindowReach::OverShown(*g.lot, g.shownStory, p)) return true;
    }
    const auto& wins = WindowBars::Windows();
    for (const Pick& p : g.picks) // (every window, with a slot or not; MergeRows has just renewed them)
        if (p.win >= 0 && (SunWindows::InRow(p.row, at, 0.4f) || SunWindows::InRow(SunWindows::Moved(p.row, p.wall), at, 0.4f)) && !WindowBars::DrawnNow(wins[p.win])) return true; // (a bay's curtain hangs in the wall)
    return false;
}
// While the light rests (at night) what stands round the windows goes on being noted, one frame in sixteen: a curtain drawn shut in a wall that is cut away
// in the morning, or when Build mode goes from night to day, was last drawn hours before
void KeepNotes() {
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, vp[4][4];
    for (const Pick& p : g.picks) // (wherever the light may fall by day)
        for (int k = 0; k < 3; k++) {
            const float a = p.row.a[k], b = a + p.row.u[k] + p.row.v[k];
            lo[k] = std::min(lo[k], std::min(a, b) - g.p.reach), hi[k] = std::max(hi[k], std::max(a, b) + (k == 1 ? 0.0f : g.p.reach));
        }
    ObjectShadows::SetInputs(lo, hi, g.lotAt, true);
    if (ObjectShadows::NotesNow() && PostScene::RecentCameraViewProj(vp) && vp[1][1] >= 0.0f) ObjectShadows::Prune(vp, StandsHidden);
}

void DrawSunlight(IDirect3DDevice9* dev) {
    g.state = SunRays::State::Waiting;
    if ((g.p.intensity <= 0.0f && g.p.moonlight <= 0.0f && g.p.lampsOutside <= 0.0f) || !WorldSession::InWorld()) return;
    IDirect3DTexture9* depth = DepthShare::Texture();
    if (!depth) return;
    IDirect3DSurface9* ds = nullptr;
    ExtraHooks::RawGetDepthStencilSurface(dev, &ds);
    const bool sceneDepth = ds && ds == DepthShare::Surface();
    if (ds) ds->Release();
    if (!sceneDepth) return; // the scene depth must be the one bound now (not a reflection or UI pass)

    if (float now[4][4]; PostScene::RecentCameraViewProj(now) && now[1][1] >= 0.0f) { // (this frame's own: what WindowBars settles at the end of the frame was drawn by it)
        double back[4][4];
        if (Invert(now, back) && std::fabs(back[3][2]) > 1e-12) {
            const float eye[3] = {static_cast<float>(back[0][2] / back[3][2]), static_cast<float>(back[1][2] / back[3][2]), static_cast<float>(back[2][2] / back[3][2])};
            WindowBars::NoteCamera(now, eye);
        }
    }
    const std::shared_ptr<const RtLampProxy::Lot> lot = RefreshOpenings();
    if (g.picks.empty()) {
        if (g.lotGen) g.state = SunRays::State::NoWindows;
        return;
    }
    Sun sun;
    if (!ReadSun(sun)) {
        g.state = SunRays::State::NoSky;
        return;
    }
    g.lastSun = sun;
    const float up = std::clamp((sun.dir[1] - 0.02f) / 0.12f, 0.0f, 1.0f), day = sun.day; // (a sun at the horizon gives none)
    float fade = up * up * (3.0f - 2.0f * up) * day * sun.direct;
    g.state = day > 0.0f ? SunRays::State::Shown : SunRays::State::Night;
    if (g.p.intensity <= 0.0f) fade = 0.0f; // (no sunlight; the moon and the lamps have their own sliders)
    const float moonAmt = MoonShare(sun);
    const bool moonMode = moonAmt > 0.0f;
    const float light[3] = {sun.dir[0], sun.dir[1], sun.dir[2]}; // (what the game's own shadow map is made for)
    if (moonMode) std::memcpy(sun.dir, sun.moonDir, sizeof sun.dir);
    g.reach = g.p.reach;
    if (!moonMode && sun.dir[1] > 0.0f && g.p.patchLength > 0.0f) { // the sun's angle lowered by the Sunlight length setting: the beams run further before they land
        sun.dir[1] *= 1.0f - 0.7f * std::clamp(g.p.patchLength, 0.0f, 1.0f);
        const float sl = std::sqrt(sun.dir[0] * sun.dir[0] + sun.dir[1] * sun.dir[1] + sun.dir[2] * sun.dir[2]);
        for (int i = 0; i < 3; i++) sun.dir[i] /= sl;
        // (the flatter way to the floor is longer: with the same reach the light faded out before it landed. In steps of 25 cm: every shadow picture is made for one reach)
        g.reach = std::max(g.p.reach, std::min(std::ceil(4.0f * g.p.reach * light[1] / std::max(sun.dir[1], 0.01f)) / 4.0f, 30.0f));
    }
    const bool patchesOn = fade > 0.0f || moonAmt > 0.0f;
    static const float kLampUsual = Params{}.lampsOutside;
    const float lampAmt = fade > 0.0f ? 0.0f : sun.dark * g.p.lampsOutside / kLampUsual; // a lit room's light out of its windows: once the sun is gone (1: as the lamps give it)
    const bool lampOn = lampAmt > 0.0f;
    if (!patchesOn && !lampOn) {
        if (g.p.blockByWalls) KeepNotes();
        return;
    }
    g.state = SunRays::State::Shown;
    float vp[4][4];
    if (!PostScene::RecentCameraViewProj(vp)) return;
    const uint64_t camNow = GetTickCount64();
    if (camNow - g.camTick > 250) g.goodAge = kNoCamera, g.mirrorRefValid = false; // (the pass did not run for a moment: the held camera is another view's)
    g.camTick = camNow;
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
        if (g.goodAge >= (still ? kNoCamera : 3)) return;
        g.goodAge++;
        std::memcpy(vp, g.goodVp, sizeof vp);
    }
    double inv[4][4];
    if (!Invert(vp, inv)) return;
    if (!Make(dev, kBeamPsId, g.beamPs, g.shaderFailed, "the sunlight") || !Make(dev, kLightPsId, g.lightPs, g.shaderFailed, "the sunlight") || !Make(dev, kOpenPsId, g.openPs, g.shaderFailed, "the sunlight")) {
        g.state = SunRays::State::Failed;
        return;
    }
    ChooseRows(lot.get(), vp, sun.dir, lampOn);
    if (lot) FindRooms(*lot);
    if ((moonMode || lampOn) && lot) UpdateRoomLight(*lot, sun.dir, moonMode);
    UpdateBars(dev);
    SavedState saved;
    if (!saved.Capture(dev)) return;
    const PlainStreams streams(dev);
    D3DSURFACE_DESC bd{};
    saved.rt0->GetDesc(&bd);
    const float W = static_cast<float>(std::max<UINT>(bd.Width, 1)), H = static_cast<float>(std::max<UINT>(bd.Height, 1));

    // the windows whose light falls on the screen, and the box of it
    const bool glowOn = g.p.softGlow > 0.0f;
    const float spread = 0.4f + 3.6f * std::clamp(g.p.glowSoftness, 0.0f, 1.0f), stretch = std::clamp(g.p.glowStretch, 1.0f, 4.0f);
    const float blur = 0.008f + 0.15f * std::clamp(g.p.softEdge, 0.01f, 0.3f); // m a shadow's edge widens for each metre behind what casts it (the sun's own width is 0.009)
    const float wide = 0.5f * (1.4f * g.p.softEdge + blur * g.reach);
    SunWindows::Packed pk[kShaderRows];
    static SunWindows::Outline beams[kShaderRows], shapes[kShaderRows], outShapes[kShaderRows]; // what each window's light covers of the screen
    for (int i = 0; i < kShaderRows; i++) beams[i].n = outShapes[i].n = 0;
    bool on[kShaderRows] = {};
    float box[4], all[4] = {W, H, 0.0f, 0.0f}, lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (int i = 0; i < g.rowCount && patchesOn; i++) {
        if (!g.slots[i].used) continue;
        const SunWindows::Row& r = g.rows[i];
        for (int q = 0; q < 8; q++) // (where its light can reach: what stands there is noted as the game draws it, on the screen or not)
            for (int k = 0; k < 3; k++) {
                const float p = r.a[k] + ((q & 1) ? r.u[k] : 0.0f) + ((q & 2) ? r.v[k] : 0.0f) - ((q & 4) ? g.reach * sun.dir[k] : 0.0f);
                lo[k] = std::min(lo[k], p), hi[k] = std::max(hi[k], p);
            }
        pk[i] = SunWindows::Pack(r, sun.dir);
        if (!ComesIn(pk[i])) continue;
        if (g.inSide[i] * ((r.u[1] * r.v[2] - r.u[2] * r.v[1]) * sun.dir[0] + (r.u[2] * r.v[0] - r.u[0] * r.v[2]) * sun.dir[1] + (r.u[0] * r.v[1] - r.u[1] * r.v[0]) * sun.dir[2]) > 0.0f) continue; // (out of a room: the game lights the ground there)
        if (moonMode && g.slots[i].moon < kMoonGone) continue; // (a lit room has no moonlight)
        if (g.slots[i].story > g.shownStory && !FallsHidden(g.mergedWin[i])) continue; // (its room is hidden, and its light falls no farther)
        on[i] = SunWindows::BeamBox(vp, r, sun.dir, g.reach, wide, W, H, box, &beams[i]) || (glowOn && SunWindows::GlowBox(vp, r, sun.dir, g.reach, spread, stretch, W, H, box));
    }

    // and the lit rooms whose light goes out of one: a cone from where their lamps are, through the opening
    SunWindows::LampView views[kShaderRows];
    bool out[kShaderRows] = {}, anyOut = false;
    g.lampScreens = 0.0f;
    float outBox[kShaderRows][4] = {}, outAll[4] = {W, H, 0.0f, 0.0f};
    for (int i = 0; i < g.rowCount && lampOn; i++) {
        const Slot& sl = g.slots[i];
        if (!sl.used || !(sl.lamp.Most() > 0.0f) || on[i]) continue;
        const SunWindows::Row& r = g.rows[i];
        float lamp[3];
        MiddleOf(r, lamp);
        for (int j = 0; j < 3; j++) lamp[j] += sl.lamp.at[j];
        views[i] = SunWindows::ViewFrom(r, lamp);
        if (!(views[i].back > 0.1f)) continue;
        constexpr float kNoted = 6.0f, kBeside = 2.5f; // m: what stands in the nearer part of the cone is noted as the game draws it
        for (int q = 0; q < 8; q++)
            for (int j = 0; j < 3; j++) {
                const float p = r.a[j] + ((q & 1) ? r.u[j] : 0.0f) + ((q & 2) ? r.v[j] : 0.0f) + ((q & 4) ? kNoted : -LampInside(i)) * views[i].N[j], beside = j == 1 ? 0.0f : ((q & 4) ? kBeside : 0.0f);
                lo[j] = std::min(lo[j], p - beside - (j == 1 && (q & 4) ? 3.0f : 0.0f)), hi[j] = std::max(hi[j], p + beside);
            }
        out[i] = SunWindows::LampBox(vp, r, views[i], lamp, SunWindows::LampReach(sl.lamp.Most() * lampAmt, views[i], sl.lamp.size, kLampReach), sl.lamp.size, W, H, outBox[i], &outShapes[i]);
        if (!out[i]) continue;
        anyOut = true;
        g.lampScreens += (outBox[i][2] - outBox[i][0]) * (outBox[i][3] - outBox[i][1]) / (W * H);
        for (int k = 0; k < 2; k++) outAll[k] = std::min(outAll[k], outBox[i][k]), outAll[k + 2] = std::max(outAll[k + 2], outBox[i][k + 2]);
    }

    // what stands in their way
    const bool block = g.p.blockByWalls && patchesOn;
    bool roofs = false;
    g.picturesDrawn = 0;
    if (g.p.blockByWalls) {
        const bool noted = ObjectShadows::NotesNow(); // (in the first frame of the day the draws were not looked at)
        if (lo[0] <= hi[0]) ObjectShadows::SetInputs(lo, hi, g.lotAt);
        else KeepNotes();
        if (g.goodAge == 0 && noted) // (the curtain of a window that is not drawn now, on a hidden storey or in a wall that is cut away, hangs there still)
            ObjectShadows::Prune(vp, StandsHidden);
    }
    if (block) {
        DrawShadowPictures(dev, sun.dir, moonMode ? sun.dir : light, pk, on);
        roofs = DrawRoofPictures(dev, light, moonMode ? sun.dir : light, moonMode, on);
    }
    if (anyOut) DrawLampPictures(dev, views, out, g.p.blockByWalls);
    if (glowOn && patchesOn && lot) UpdateReach(dev, *lot, sun.dir, on);
    for (int i = 0; i < g.rowCount; i++) { // the patch and its glow, which ends where the window's room does
        if (!on[i]) continue;
        SunWindows::Outline& o = shapes[i] = beams[i];
        if (glowOn) SunWindows::GlowBox(vp, g.rows[i], sun.dir, g.reach, spread, stretch, W, H, box, &o, g.reachTex && g.slots[i].reachOk ? &g.slots[i].glowRoom : nullptr);
        o.Close(SunWindows::kBoxGrow, W, H);
        on[i] = o.n > 2;
        for (int q = 0; q < o.n; q++)
            for (int k = 0; k < 2; k++) all[k] = std::min(all[k], static_cast<float>(o.at[q][k])), all[k + 2] = std::max(all[k + 2], static_cast<float>(o.at[q][k]));
    }
    const bool seen = all[2] > all[0] && all[3] > all[1];
    const bool shades = block && g.shadowDepth && g.shadowDummy;

    float c[kConsts * 4] = {};
    // the camera: the point that projects to clip (0, 0, 1, 0). The shaders count every place from it
    double e[4];
    for (int i = 0; i < 4; i++) e[i] = inv[i][2];
    if (!(std::fabs(e[3]) > 1e-12)) return;
    for (int j = 0; j < 3; j++) e[j] /= e[3];
    for (int i = 0; i < 4; i++) {
        double row[4];
        for (int j = 0; j < 4; j++) row[j] = inv[i][j] - (i < 3 ? e[i] * inv[3][j] : 0.0);
        c[i * 4] = static_cast<float>(row[0]), c[i * 4 + 1] = static_cast<float>(row[1]);
        c[i * 4 + 2] = static_cast<float>(-row[2]), c[i * 4 + 3] = static_cast<float>(row[2] + row[3]); // (for 1 - depth)
    }
    const auto fromCamera = [&](SunWindows::Row r) {
        for (int j = 0; j < 3; j++) r.a[j] = static_cast<float>(r.a[j] - e[j]);
        return r;
    };
    for (int j = 0; j < 3; j++) c[16 + j] = sun.dir[j];
    c[19] = g.p.softEdge;
    const float k = g.p.intensity * fade;
    constexpr float kCool[3] = {0.42f, 0.58f, 1.0f}; // the moon's light: the night's own colour, a cool one where a style's night has none (its brightness is the Moonlight slider)
    float moonCol[3];
    NightColour::MoonHue(sun.col, kCool, moonCol);
    for (int j = 0; j < 3; j++) c[20 + j] = sun.col[j] * k + moonCol[j] * kMoonGain * moonAmt;
    for (int j = 0; j < 3; j++) g.camPos[j] = c[24 + j] = static_cast<float>(e[j]);
    g.camKnown = true;
    c[27] = g.reach;
    c[28] = 1.0f / W;
    c[29] = 1.0f / H;
    c[31] = moonMode ? 0.0f : std::clamp(g.p.glowWarmth, 0.0f, 1.0f); // (the moon's light stays cool)
    c[33] = g.reach + 0.5f;
    c[35] = blur;
    c[36] = roofs ? 1.0f : 0.0f;
    const auto window = [&](const SunWindows::Packed& p, int i) {
        std::memcpy(&c[44], p.N, sizeof p.N);
        std::memcpy(&c[48], p.U, sizeof p.U);
        std::memcpy(&c[52], p.V, sizeof p.V);
        std::memcpy(&c[56], p.X, sizeof p.X);
        c[60] = static_cast<float>(i % kSlotsX), c[61] = static_cast<float>(i / kSlotsX);
        c[39] = 1.0f / std::max(SunWindows::RayPerMetre(p), 0.001f);
        SunWindows::Through(g.rows[i], p, sun.dir, g.frames[i], &c[76], &c[62]);
    };

    PlainDraw(dev);
    Sampler(dev, 0, depth, D3DTEXF_POINT);
    Sampler(dev, 1, shades ? g.shadowTex : nullptr, D3DTEXF_POINT);
    Sampler(dev, 2, g.barsTex, D3DTEXF_LINEAR);
    Sampler(dev, 3, roofs ? g.roofTex : nullptr, D3DTEXF_LINEAR);
    Sampler(dev, 4, g.reachTex, D3DTEXF_LINEAR);
    Sampler(dev, 5, nullptr, D3DTEXF_POINT);
    dev->SetPixelShaderConstantF(0, c, kConsts);

    // every window's light into one picture (half floats: the slow fall of the glow has no steps), then that picture over the scene
    bool copied = false; // (the picture without the sunlight, for the dust)
    if (seen && EnsureTarget(dev, g.lightTex, g.lightSurf, bd.Width, bd.Height, D3DFMT_A16B16G16R16F) && EnsureTarget(dev, g.openTex, g.openSurf, kShaderRows, 1, D3DFMT_G32R32F)) {
        const float line[4] = {0.0f, 0.0f, static_cast<float>(kShaderRows), 1.0f};
        Target(dev, g.openSurf, kShaderRows, 1);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetPixelShader(g.openPs);
        DrawBox(dev, line, 1.0f, line[2], line[3]);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        Sampler(dev, 5, g.openTex, D3DTEXF_POINT);
        Target(dev, g.lightSurf, bd.Width, bd.Height);
        const D3DRECT rc = {static_cast<LONG>(all[0]), static_cast<LONG>(all[1]), static_cast<LONG>(std::ceil(all[2])), static_cast<LONG>(std::ceil(all[3]))};
        dev->Clear(1, &rc, D3DCLEAR_TARGET, 0, 1.0f, 0);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE); // 1 - (1 - a)(1 - b): two patches on one spot join
        dev->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_INVDESTALPHA);
        dev->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
        dev->SetPixelShader(g.beamPs);
        for (int i = 0; i < g.rowCount; i++) {
            if (!on[i]) continue;
            const SunWindows::Row r = fromCamera(g.rows[i]);
            window(SunWindows::Pack(r, sun.dir), i);
            const Slot& sl = g.slots[i];
            c[32] = shades && sl.shadowOk ? 1.0f : 0.0f;
            c[34] = moonMode ? sl.moon : 1.0f;
            c[37] = g.reachTex && sl.reachOk ? 1.0f : 0.0f;
            c[40] = glowOn && (sl.reachKey || sl.reachOk) ? 0.45f * std::clamp(g.p.softGlow, 0.0f, 1.0f) : 0.0f; // (no glow until its room is known: a frame or two)
            const SunWindows::GlowSums sums = SunWindows::GlowOf(r, sun.dir, g.reach, spread, stretch);
            std::memcpy(&c[64], &sums, sizeof sums);
            dev->SetPixelShaderConstantF(8, &c[32], 12);
            DrawShape(dev, shapes[i], 1.0f, W, H);
        }
        c[40] = glowOn ? 0.45f * std::clamp(g.p.softGlow, 0.0f, 1.0f) : 0.0f;
        dev->SetPixelShaderConstantF(10, &c[40], 1);
        Target(dev, saved.rt0, bd.Width, bd.Height);
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColour); // (the scene's alpha is the game's bloom mask)
        dev->SetPixelShader(g.lightPs);
        Sampler(dev, 5, g.lightTex, D3DTEXF_POINT);
        const float whole[4] = {static_cast<float>(rc.x1), static_cast<float>(rc.y1), static_cast<float>(rc.x2), static_cast<float>(rc.y2)};
        const LONG by = static_cast<LONG>(0.0055f * H) + 2; // (a dark surface's colour is that of the places round it: Round)
        const RECT at = {std::max<LONG>(rc.x1 - by, 0), std::max<LONG>(rc.y1 - by, 0), std::min<LONG>(rc.x2 + by, bd.Width), std::min<LONG>(rc.y2 + by, bd.Height)};
        if (SceneCopyFor(dev, bd) && SUCCEEDED(dev->StretchRect(saved.rt0, &at, g.sceneSurf, &at, D3DTEXF_NONE))) {
            Sampler(dev, 6, g.sceneTex, D3DTEXF_POINT);
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, moonMode); // (the moon's light is added; by day the pass gives the whole new colour)
            c[38] = moonMode ? 1.0f : 0.0f;
            dev->SetPixelShaderConstantF(9, &c[36], 1);
            DrawBox(dev, whole, 1.0f, W, H);
            copied = true;
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            dev->SetTexture(6, nullptr);
        }
    }

    // the light in the air along each patch's path: the windows whose air is on the screen, and the dust's and the sway's clocks
    const uint64_t moveNow = GetTickCount64();
    const double moved = g.moveTick ? std::min(0.25, static_cast<double>(moveNow - g.moveTick) * 0.001) : 0.0;
    g.moveTick = moveNow;
    g.dustClock += moved * std::clamp(g.p.dustSpeed, 0.0f, 4.0f), g.swayClock += moved * std::clamp(g.p.swaySpeed, 0.0f, 4.0f);
    bool air[kShaderRows] = {};
    for (int i = 0; i < g.rowCount; i++) air[i] = on[i] && beams[i].n && g.slots[i].story <= g.shownStory; // (not that of a storey the camera hides)
    float sunLight[4], airLight[3]; // by night the moon's cool colour, as bright as the Moonlight slider lets the moon's patches be
    std::memcpy(sunLight, &c[20], sizeof sunLight);
    const float sunShare = fade * PatchShare(); // (the first steps of Sunlight brightness bring it in: at 1% it stood there whole)
    for (int j = 0; j < 3; j++) airLight[j] = sun.col[j] * sunShare + moonCol[j] * 0.6f * moonAmt;

    // light shafts: a haze that glows, added over the picture. They are soft, so they are drawn at a third of the size and spread over the scene
    constexpr UINT kShaftDiv = 3;
    const UINT shW = (bd.Width + kShaftDiv - 1) / kShaftDiv, shH = (bd.Height + kShaftDiv - 1) / kShaftDiv;
    if (seen && g.p.lightShafts > 0.0f && Make(dev, kGodPsId, g.godPs, g.godFailed, "the light shafts") && Make(dev, kUpPsId, g.upPs, g.godFailed, "the light shafts") &&
        EnsureTarget(dev, g.shaftTex, g.shaftSurf, shW, shH, D3DFMT_A16B16G16R16F)) {
        const float st = std::clamp(g.p.lightShafts, 0.0f, 1.0f), bright = 0.35f + 0.65f * st;
        constexpr float kWarm[3] = {1.05f, 1.0f, 0.86f}; // (by day: the sun's own colour is nearly white at noon, and so was the haze: a film, not a glow)
        for (int j = 0; j < 3; j++) c[20 + j] = airLight[j] * bright * (moonMode ? 1.0f : kWarm[j]);
        c[23] = 0.014f * std::min(1.0f, st / 0.03f) + 4.2f * st * st;
        const float move[12] = {static_cast<float>(g.dustClock), 1.8f * std::clamp(g.p.dustAmount, 0.0f, 0.55f), 0.0f, static_cast<float>(g.swayClock),
                                std::clamp(g.p.swayAmount, 0.0f, 4.0f), static_cast<float>(kShaftDiv), 0.0f, 0.0f,
                                W / kShaftDiv, H / kShaftDiv, 1.0f / static_cast<float>(shW), 1.0f / static_cast<float>(shH)};
        std::memcpy(&c[64], move, sizeof move);
        dev->SetPixelShaderConstantF(0, c, kConsts);
        dev->SetPixelShader(g.godPs);
        Sampler(dev, 5, nullptr, D3DTEXF_POINT);
        Target(dev, g.shaftSurf, shW, shH);
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        float airAll[4] = {W, H, 0.0f, 0.0f};
        for (int i = 0; i < g.rowCount; i++) {
            if (!air[i]) continue;
            SunWindows::Outline& o = beams[i];
            window(SunWindows::Pack(fromCamera(g.rows[i]), sun.dir), i);
            c[32] = shades && g.slots[i].shadowOk ? 1.0f : 0.0f;
            c[34] = moonMode ? g.slots[i].moon : 1.0f;
            dev->SetPixelShaderConstantF(8, &c[32], 12);
            o.Close(SunWindows::kBoxGrow, W, H);
            DrawShape(dev, o, 1.0f / kShaftDiv, W, H);
            for (int q = 0; q < o.n; q++)
                for (int k = 0; k < 2; k++) airAll[k] = std::min(airAll[k], static_cast<float>(o.at[q][k])), airAll[k + 2] = std::max(airAll[k + 2], static_cast<float>(o.at[q][k]));
        }
        Target(dev, saved.rt0, bd.Width, bd.Height);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColour);
        dev->SetPixelShader(g.upPs);
        Sampler(dev, 5, g.shaftTex, D3DTEXF_POINT);
        Sampler(dev, 4, g.shaftTex, D3DTEXF_LINEAR); // (the look for a beam: UpPS)
        if (airAll[2] > airAll[0]) DrawBox(dev, airAll, 1.0f, W, H);
        std::memcpy(&c[20], sunLight, sizeof sunLight);
    }
    if (seen && g.p.dustAmount > 0.0f) {
        const float sway[8] = {0.0f, 0.0f, 0.0f, static_cast<float>(g.swayClock), g.p.lightShafts > 0.0f ? std::clamp(g.p.swayAmount, 0.0f, 4.0f) : 0.0f}; // (without shafts the last window's glow is still in these registers)
        dev->SetPixelShaderConstantF(16, sway, 2);
        Target(dev, saved.rt0, bd.Width, bd.Height);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColour);
        if (copied) dev->SetTexture(6, g.sceneTex);
        DrawDust(dev, vp, e, sun.dir, airLight, air, shades, roofs, moonMode, W, H);
        dev->SetTexture(6, nullptr);
    }

    // the lit rooms' light out of their windows, each one added to the picture
    if (anyOut && g.shadowDepth && Make(dev, kLampPsId, g.lampPs, g.lampFailed, "the lamps' light outside") && SceneCopyFor(dev, bd)) {
        const RECT at = {static_cast<LONG>(outAll[0]), static_cast<LONG>(outAll[1]), std::min<LONG>(static_cast<LONG>(std::ceil(outAll[2])), bd.Width), std::min<LONG>(static_cast<LONG>(std::ceil(outAll[3])), bd.Height)};
        if (FAILED(dev->StretchRect(saved.rt0, &at, g.sceneSurf, &at, D3DTEXF_NONE))) return;
        Target(dev, saved.rt0, bd.Width, bd.Height); // (the shadow and roof pictures were the last target when no sunlight is on the screen)
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColour);
        dev->SetPixelShader(g.lampPs);
        Sampler(dev, 1, g.shadowTex, D3DTEXF_POINT);
        Sampler(dev, 5, nullptr, D3DTEXF_POINT);
        Sampler(dev, 6, g.sceneTex, D3DTEXF_POINT);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        c[30] = bd.Format == D3DFMT_A8R8G8B8 || bd.Format == D3DFMT_X8R8G8B8 ? 0.0008f : 0.0f; // (cPix.z: light and grain under it come to 0.36 of an 8-bit step at most, and round away)
        for (int i = 0; i < g.rowCount; i++) {
            if (!out[i]) continue;
            const Slot& sl = g.slots[i];
            const SunWindows::Row r = fromCamera(g.rows[i]);
            float lamp[3];
            MiddleOf(r, lamp);
            for (int j = 0; j < 3; j++) c[16 + j] = lamp[j] += sl.lamp.at[j];
            c[19] = sl.lamp.size;
            for (int j = 0; j < 3; j++) c[20 + j] = sl.lamp.power[j] * lampAmt;
            const SunWindows::LampView k = SunWindows::ViewFrom(r, lamp);
            const float first = k.back + kOwnNear, last = k.back + kLampEnd, scale = (1.0f - kLampFirst) * last / (last - first);
            c[32] = sl.shadowOk && sl.shadowLamp ? 1.0f : 0.0f, c[33] = kLampFirst + scale, c[34] = scale * first, c[35] = kLampReach; // (LampPictureDepth)
            std::memcpy(&c[44], k.N, sizeof k.N);
            std::memcpy(&c[48], k.U, sizeof k.U);
            std::memcpy(&c[52], k.V, sizeof k.V);
            std::memcpy(&c[56], k.X, sizeof k.X);
            c[60] = static_cast<float>(i % kSlotsX), c[61] = static_cast<float>(i / kSlotsX), c[62] = k.back;
            dev->SetPixelShaderConstantF(0, c, kConsts);
            outShapes[i].Close(SunWindows::kBoxGrow, W, H);
            DrawShape(dev, outShapes[i], 1.0f, W, H);
        }
        dev->SetTexture(6, nullptr);
    }
}

// GPU time of the effect, from timestamp queries of an earlier frame (never waits)
void ReadTimings() {
    for (int i = 0; i < State::kQ; i++) {
        if (!g.qIssued[i]) continue;
        BOOL disjoint = TRUE;
        UINT64 t0 = 0, t1 = 0, freq = 0;
        if (g.qDisjoint[i]->GetData(&disjoint, sizeof disjoint, 0) != S_OK || g.qBegin[i]->GetData(&t0, sizeof t0, 0) != S_OK ||
            g.qEnd[i]->GetData(&t1, sizeof t1, 0) != S_OK || g.qFreq[i]->GetData(&freq, sizeof freq, 0) != S_OK)
            continue;
        g.qIssued[i] = false;
        if (disjoint || !freq || t1 <= t0) continue;
        const float ms = static_cast<float>(static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(freq));
        g.gpuMs = g.gpuMs < 0 ? ms : g.gpuMs * 0.9f + ms * 0.1f;
    }
}

void SunRaysEffect(IDirect3DDevice9* dev) {
    ReadTimings();
    const int q = g.qNext;
    if (!g.qDisjoint[q]) {
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &g.qDisjoint[q]);
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &g.qBegin[q]);
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &g.qEnd[q]);
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &g.qFreq[q]);
    }
    const bool timed = !g.qIssued[q] && g.qDisjoint[q] && g.qBegin[q] && g.qEnd[q] && g.qFreq[q] && GpuTiming::Due(GetTickCount64(), g.nextTiming, kPublicBuild);
    if (timed) {
        g.qDisjoint[q]->Issue(D3DISSUE_BEGIN);
        g.qBegin[q]->Issue(D3DISSUE_END);
    }
    LARGE_INTEGER from{}, to{}, second{};
    if (timed) QueryPerformanceCounter(&from);
    DrawSunlight(dev);
    if (timed) {
        QueryPerformanceCounter(&to), QueryPerformanceFrequency(&second);
        const float ms = static_cast<float>(1000.0 * static_cast<double>(to.QuadPart - from.QuadPart) / static_cast<double>(second.QuadPart));
        g.cpuMs = g.cpuMs < 0 ? ms : g.cpuMs * 0.9f + ms * 0.1f;
        g.qEnd[q]->Issue(D3DISSUE_END);
        g.qFreq[q]->Issue(D3DISSUE_END);
        g.qDisjoint[q]->Issue(D3DISSUE_END);
        g.qIssued[q] = true;
        g.qNext = (q + 1) % State::kQ;
    }
}

void ReleaseShaders() {
    ReleaseDeviceObjects();
    for (IDirect3DPixelShader9** ps : {&g.beamPs, &g.lightPs, &g.lampPs, &g.godPs, &g.upPs, &g.openPs, &g.roofPs, &g.moonRoofPs, &g.solid2, &g.solid3, &g.dustPs}) SafeRelease(*ps);
    SafeRelease(g.lotVs);
    SafeRelease(g.dustVs);
    g.shaderFailed = g.lampFailed = g.godFailed = g.roofFailed = g.moonRoofFailed = g.solidFailed = g.dustFailed = false;
}
void RestartEffects(IDirect3DDevice9*) { ReleaseShaders(); }

// The game's own window light: the rooms keep the share they were worked out with, so they are worked out again when it changes,
// once the value rests (a slider being dragged, a preset, Undo, Reset)
struct RoomLight {
    float glow = 1.0f, beam = 1.0f; // the share of the game's window light, and of the sunbeam it holds of its own
    bool operator==(const RoomLight&) const = default;
} gGlowSolved;
void SolveRoomsWith(const RoomLight& l) {
    if (l == gGlowSolved) return;
    gGlowSolved = l;
    LevelLightShare::SetWindowGlow(l.glow);
    LevelLightShare::SetWindowBeam(l.beam);
    NightLighting::RefreshAll("Sun Rays window glow", false);
}
void RelightForGlow() {
    static RoomLight seen;
    static uint64_t since = 0, blind = 0;
    const uint64_t now = GetTickCount64();
    // Nothing is drawn without the scene's depth (the game's own Edge Smoothing takes it) or the lot's walls (Lamp updates is not Instant): after ten seconds
    // of that the rooms get the game's sunbeam back, or they would have none. (A load or a new resolution is over sooner and lights nothing again)
    uint32_t gen = 0;
    if (!WorldSession::InWorld() || (DepthShare::Texture() && RtOutdoorLamps::ProxyLot(gen))) blind = 0;
    else if (!blind) blind = now;
    const bool drawn = !blind || now - blind < 10000;
    // The game's own sunbeam goes as this one comes in: both at once are two sun patches of one window
    if (const RoomLight l{g.p.windowGlow, drawn ? 1.0f - PatchShare() : 1.0f}; l != seen) seen = l, since = now;
    if (now - since >= 300) SolveRoomsWith(seen);
}

} // namespace

class SunRaysPatch;
static SunRaysPatch* g_sunRaysPatch = nullptr; // the registered instance (DrawGroup)

class SunRaysPatch : public ApexPatch {
  public:
    SunRaysPatch() : ApexPatch(SunRays::kName, nullptr) {
        g_sunRaysPatch = this;
        static const Params d{};
        RegisterFloatSetting(&g.p.intensity, "intensity", SettingWidget::Slider, d.intensity, 0.0f, kMost.intensity, "How bright the sunlight is; 1 = the sun's own light");
        RegisterFloatSetting(&g.p.patchLength, "patchLength", SettingWidget::Slider, d.patchLength, 0.0f, kMost.patchLength, "How far the sunlight reaches across the floor: 0 is the real angle of the sun, higher lowers it toward the horizon");
        RegisterFloatSetting(&g.p.lightShafts, "lightShafts", SettingWidget::Slider, d.lightShafts, 0.0f, kMost.lightShafts, "Light in the air from each window to the floor, 0 = off");
        RegisterFloatSetting(&g.p.softGlow, "softGlow", SettingWidget::Slider, d.softGlow, 0.0f, kMost.softGlow, "A glow around the sunlight, 0 = off");
        RegisterFloatSetting(&g.p.moonlight, "moonlight", SettingWidget::Slider, d.moonlight, 0.0f, kMost.moonlight, "The moon's light through the windows at night, 0 = off");
        RegisterFloatSetting(&g.p.lampsOutside, "lampsOutside", SettingWidget::Slider, d.lampsOutside, 0.0f, kMost.lampsOutside, "A lit room's light through its windows onto the ground and walls outside at night, 0 = off");
        RegisterFloatSetting(&g.p.softEdge, "softEdge", SettingWidget::Slider, d.softEdge, 0.01f, kMost.softEdge, "Softness of the sunlight's edges, in metres");
        RegisterFloatSetting(&g.p.reach, "reach", SettingWidget::Slider, d.reach, 1.0f, kMost.reach, "How far from its window the sunlight can land, in metres");
        RegisterFloatSetting(&g.p.windowGlow, "windowGlow", SettingWidget::Slider, d.windowGlow, 0.0f, 1.0f, "How much of the game's own soft window light stays; the lighting is worked out again when you change it");
        RegisterBoolSetting(&g.p.blockByWalls, "blockByWalls", d.blockByWalls, "Walls, roofs, floors, furniture and Sims stop the sunlight");
        RegisterFloatSetting(&g.p.dustAmount, "dustAmount", SettingWidget::Slider, d.dustAmount, 0.0f, kMost.dustAmount, "How much dust floats in the light from each window, 0 = none");
        RegisterFloatSetting(&g.p.dustSpeed, "dustSpeed", SettingWidget::Slider, d.dustSpeed, 0.0f, kMost.dustSpeed, "How fast the dust drifts, 0 = it hangs still");
        RegisterFloatSetting(&g.p.dustFineness, "dustFineness", SettingWidget::Slider, d.dustFineness, 0.2f, kMost.dustFineness, "How fine the dust is, from a few larger specks to many tiny ones");
        RegisterFloatSetting(&g.p.swayAmount, "swayAmount", SettingWidget::Slider, d.swayAmount, 0.0f, kMost.swayAmount, "How far the light shafts sway to and fro");
        RegisterFloatSetting(&g.p.swaySpeed, "swaySpeed", SettingWidget::Slider, d.swaySpeed, 0.0f, kMost.swaySpeed, "How fast the light shafts sway");
        RegisterFloatSetting(&g.p.glowSoftness, "glowSoftness", SettingWidget::Slider, d.glowSoftness, 0.0f, kMost.glowSoftness, "The soft glow, from tight around the sunlight to wide");
        RegisterFloatSetting(&g.p.glowStretch, "glowStretch", SettingWidget::Slider, d.glowStretch, 1.0f, kMost.glowStretch, "How far the soft glow stretches along the sun's path across the floor; 1 is round");
        RegisterFloatSetting(&g.p.glowWarmth, "glowWarmth", SettingWidget::Slider, d.glowWarmth, 0.0f, kMost.glowWarmth, "How golden the soft glow is, from the sun's own colour to warm gold");
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        if (!GameAddr::Have({GameAddr::Id::RootPtr})) return Fail("The game's light manager was not found on this game version");
        g.lotGen = 0;
        g.picks.clear();
        g.picksGen = 0;
        PlaceRows({});
        g.goodAge = kNoCamera;
        g.mirrorRefValid = false;
        g.state = SunRays::State::Waiting;
        DepthShare::Request(true); // keeps the INTZ depth swap running even with Depth Blur off
        PostScene::WantCamera(true, true); // the plain camera: with water in view the first scene draws carry a mirrored copy
        PostScene::WantRebuiltCamera(true);
        LevelLightShare::WantPanes(true);
        WindowBars::Register(kLogName);
        ObjectShadows::Register(kObjectsHook); // (after WindowBars: it takes what that one read of the same draw)
        ObjectShadows::Want(true);
        D3D9Hooks::RegisterSetVertexShaderConstantF(kLogName, [](D3D9Hooks::DeviceContext& ctx, UINT start, const float* data, UINT count) { return OnVsConstants(ctx, start, data, count); }, D3D9Hooks::Priority::Normal, 4);
        D3D9Hooks::RegisterSetTexture(kLogName, [](D3D9Hooks::DeviceContext& ctx, DWORD stage, IDirect3DBaseTexture9* tex) { return OnSetTexture(ctx, stage, tex); });
        D3D9Hooks::RegisterPresent(kLogName, [](D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
            gGotSmat = false; // the matrices are read again in the next frame
            gSmatCN = 0;
            WindowBars::NextFrame(RtOutdoorLamps::WindowsMoving(), RtOutdoorLamps::WindowInHand());
            RelightForGlow();
            static bool inWorld = false;
            if (const bool now = WorldSession::InWorld(); now != inWorld) {
                inWorld = now;
                if (!now) { // (the next world has its own meshes)
                    WindowBars::Forget();
                    ObjectShadows::Release();
                    PlaceRows({});
                    g.picks.clear();
                    g.lotGen = g.picksGen = 0;
                    g.state = SunRays::State::Waiting;
                }
            }
            return D3D9Hooks::HookAction::Continue;
        });
        PostScene::Add(PostScene::kSunRays, SunRaysEffect);
        RenderCallbacks::Add(RenderCallbacks::preReset, OnPreReset);
        RenderCallbacks::Add(RenderCallbacks::restartEffects, RestartEffects);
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
        RenderCallbacks::Remove(RenderCallbacks::preReset, OnPreReset);
        RenderCallbacks::Remove(RenderCallbacks::restartEffects, RestartEffects);
        LevelLightShare::WantPanes(false);
        PostScene::WantRebuiltCamera(false);
        PostScene::WantCamera(false, true);
        DepthShare::Request(false);
        ReleaseShaders();
        g.state = SunRays::State::Waiting;
        isEnabled = false;
        SolveRoomsWith({});
        LOG_INFO(std::string(kLogName) + " Uninstalled");
        return true;
    }

    float GpuCostMs() const override { return isEnabled.load() ? g.gpuMs : -1.0f; }

    // One card's rows (World > Window Sunlight, its cards and notes in apex_gui.cpp): 0 the sun, 1 the moon and the lamps, 2 the shafts and the glow (the
    // sun's and the moon's). The fine tuning of 0 and 2 is in their Advanced
    void RenderGroup(int group) {
        SAFE_IMGUI_BEGIN();
        static const Params d{};
        bool changed = false;
        // 100% is the default; of what is off by default, the most there is
        const auto share = [](float most, ApexUi::SliderOptions o) {
            o.format = "%.0f%%";
            o.displayScale = 100.0f / (o.defaultValue > 0.0f ? o.defaultValue : most);
            return o;
        };
        switch (group) {
        case 0:
            changed |= ApexUi::Slider("Sunlight brightness", &g.p.intensity, 0.0f, kMost.intensity, share(kMost.intensity, {.tooltip = "How bright the sunlight is; 0% is off", .defaultValue = d.intensity}));
            ApexUi::BeginNeeds(g.p.intensity > 0.0f || ApexUi::FilterActive(), "Sunlight brightness");
            changed |= ApexUi::Slider("Sunlight length", &g.p.patchLength, 0.0f, kMost.patchLength, share(kMost.patchLength, {.tooltip = "How far it stretches on the floor; 0% is the sun's real angle", .defaultValue = d.patchLength}));
            ApexUi::EndGreyed();
            if (ApexUi::BeginAdvanced("Advanced##Sunlight")) {
                ApexUi::SliderOptions o;
                o.format = "%.0f";
                o.unit = "{} cm";
                o.displayScale = 100.0f;
                o.tooltip = "How soft the edges of the sunlight are";
                o.defaultValue = d.softEdge;
                changed |= ApexUi::Slider("Sunlight softness", &g.p.softEdge, 0.01f, kMost.softEdge, o);
                o.unit = "{} m";
                o.displayScale = 1.0f;
                o.tooltip = "How far from its window the sunlight can land";
                o.defaultValue = d.reach;
                changed |= ApexUi::Slider("Sunlight reach", &g.p.reach, 1.0f, kMost.reach, o);
                changed |= ApexUi::SliderPercent("Game's window light", &g.p.windowGlow, 0.0f, 1.0f, "Soft light the game gives rooms by day; 100% is the game's", d.windowGlow);
                changed |= ApexUi::SwitchRow("Walls block the sun", &g.p.blockByWalls, "Roofs, furniture and Sims stop the sunlight too", d.blockByWalls);
                ApexUi::EndAdvanced();
            }
            break;
        case 1:
            changed |= ApexUi::Slider("Moonlight through windows", &g.p.moonlight, 0.0f, kMost.moonlight, share(kMost.moonlight, {.tooltip = "Pale light on the floors of dark rooms; 0% is off", .defaultValue = d.moonlight}));
            changed |= ApexUi::Slider("Lamp light outside", &g.p.lampsOutside, 0.0f, kMost.lampsOutside, share(kMost.lampsOutside, {.tooltip = "Lit windows cast their shape on the ground; 0% is off", .defaultValue = d.lampsOutside}));
            break;
        default:
            changed |= ApexUi::Slider("Light shafts", &g.p.lightShafts, 0.0f, kMost.lightShafts, share(kMost.lightShafts, {.tooltip = "Light seen in the air, from window to floor; 0% is off", .defaultValue = d.lightShafts}));
            changed |= ApexUi::Slider("Soft glow", &g.p.softGlow, 0.0f, kMost.softGlow, share(kMost.softGlow, {.tooltip = "A gentle glow around the sunlight on the floor; 0% is off", .defaultValue = d.softGlow}));
            if (ApexUi::BeginAdvanced("Advanced##Shafts")) {
                ApexUi::CardGroup("Light shafts");
                changed |= ApexUi::Slider("Dust amount", &g.p.dustAmount, 0.0f, kMost.dustAmount, share(kMost.dustAmount, {.tooltip = "How much floating dust shows in the light shafts", .defaultValue = d.dustAmount}));
                ApexUi::BeginNeeds(g.p.dustAmount > 0.0f || ApexUi::FilterActive(), "Dust amount");
                changed |= ApexUi::Slider("Dust speed", &g.p.dustSpeed, 0.0f, kMost.dustSpeed, share(kMost.dustSpeed, {.tooltip = "How fast the dust drifts through the light shafts", .defaultValue = d.dustSpeed}));
                changed |= ApexUi::Slider("Dust fineness", &g.p.dustFineness, 0.2f, kMost.dustFineness, share(kMost.dustFineness, {.tooltip = "How fine the dust in the light shafts is; lower gives fewer, larger specks", .defaultValue = d.dustFineness}));
                ApexUi::EndGreyed();
                ApexUi::BeginNeeds(g.p.lightShafts > 0.0f || ApexUi::FilterActive(), "Light shafts");
                changed |= ApexUi::Slider("Sway amount", &g.p.swayAmount, 0.0f, kMost.swayAmount, share(kMost.swayAmount, {.tooltip = "How far the light shafts sway to and fro; 0% keeps them still", .defaultValue = d.swayAmount}));
                ApexUi::BeginNeeds(g.p.swayAmount > 0.0f || ApexUi::FilterActive(), "Sway amount");
                changed |= ApexUi::Slider("Sway speed", &g.p.swaySpeed, 0.0f, kMost.swaySpeed, share(kMost.swaySpeed, {.tooltip = "How fast the light shafts sway", .defaultValue = d.swaySpeed}));
                ApexUi::EndGreyed();
                ApexUi::EndGreyed();
                ApexUi::CardGroup("Soft glow");
                ApexUi::BeginNeeds(g.p.softGlow > 0.0f || ApexUi::FilterActive(), "Soft glow");
                changed |= ApexUi::Slider("Glow width", &g.p.glowSoftness, 0.0f, kMost.glowSoftness, share(kMost.glowSoftness, {.tooltip = "How far the soft glow spreads around the sunlight", .defaultValue = d.glowSoftness}));
                changed |= ApexUi::SliderPercent("Glow stretch", &g.p.glowStretch, 1.0f, kMost.glowStretch, "How long the soft glow gets along the sun's path; 100% is round", d.glowStretch);
                changed |= ApexUi::Slider("Glow warmth", &g.p.glowWarmth, 0.0f, kMost.glowWarmth, share(kMost.glowWarmth, {.tooltip = "How golden the soft glow is; 0% is the sun's own color", .defaultValue = d.glowWarmth}));
                ApexUi::EndGreyed();
                ApexUi::EndAdvanced();
            }
        }
        if (changed) NotifySettingChanged();
    }

    // Developer page
    void RenderDeveloperUI() override {
        SAFE_IMGUI_BEGIN();
        static const char* const kStates[] = {"Waiting for the lot", "The sky could not be read", "No windows on this lot", "The shader could not be made", "Night", "Shown"};
        ApexUi::MutedText(std::format("{} | {} openings ({} glass panes, {} wall openings) | {} windows, glass doors and arches read | {} objects near them, {} shadow pictures drawn in the last frame",
                                      kStates[static_cast<int>(g.state)], g.picks.size(), g.paneCount, g.edgeCount, WindowBars::Windows().size(), ObjectShadows::Count(), g.picturesDrawn).c_str());
    }

    // Settings are read live every frame; reinstalling would tear down the depth swap from the wrong thread
    void Update() override { pendingReinstall = false; }
};

SunRays::State SunRays::Now() { return g.state; }
void SunRays::DrawGroup(int group) {
    if (g_sunRaysPatch) g_sunRaysPatch->RenderGroup(group);
}
void SunRays::ForgetGameShadow() { DropGameShadow(); }
void SunRays::WindowsNeed(ShadowNeeds& out) {
    out.count = 0;
    out.length = 12.5; // (the roof pictures look 9.7 m along the sun and 12 m along the moon)
    Sun sky; // (this frame's own: the switch of day and night in Build mode turns the light at once)
    const bool read = ReadSun(sky);
    // (the roof pictures alone read the map: DrawSunlight's `block`)
    if (!g.p.blockByWalls || (read && !(MoonShare(sky) > 0.0f) && !(g.p.intensity > 0.0f && sky.day > 0.0f && sky.direct > 0.0f && sky.dir[1] > 0.02f))) return;
    for (int k = 0; k < 3; k++) out.toSun[k] = !read ? g.roofSun[k] : (MoonShare(sky) > 0.0f ? sky.moonDir[k] : sky.dir[k]);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    const auto add = [&](const SunWindows::Row& r) {
        UnseenMath::Shaft s;
        float across = 0.0f, other = 0.0f;
        for (int k = 0; k < 3; k++) {
            s.c[k] = r.a[k] + 0.5f * (r.u[k] + r.v[k]);
            across += (r.u[k] + r.v[k]) * (r.u[k] + r.v[k]), other += (r.u[k] - r.v[k]) * (r.u[k] - r.v[k]);
        }
        s.r = 0.5f * std::sqrt(std::max(across, other));
        if (!(s.r > 0.0f)) return; // an empty slot
        for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], s.c[k] - s.r), hi[k] = std::max(hi[k], s.c[k] + s.r);
        if (out.count < ShadowNeeds::kMost) out.windows[out.count] = s;
        out.count++;
    };
    for (const Pick& p : g.picks) add(p.row); // (the slots hold some of these)
    if (!out.count) return;
    float across = 0.0f;
    for (int k = 0; k < 3; k++) out.all.c[k] = 0.5f * (lo[k] + hi[k]), across += (hi[k] - lo[k]) * (hi[k] - lo[k]);
    out.all.r = 0.5f * std::sqrt(across);
    if (out.count > ShadowNeeds::kMost) out.windows[0] = out.all, out.count = 1;
}
std::string SunRays::DiagText() {
    if (!g.lotGen) return "\nWINDOW SUNLIGHT: off, or the lot is not read yet\n";
    std::string out = std::format("\nWINDOW SUNLIGHT: state {}, light ({:.3f} {:.3f} {:.3f}) moon ({:.3f} {:.3f} {:.3f}) colour ({:.3f} {:.3f} {:.3f}) direct {:.2f} day {:.2f} night {:.2f}; {} glass panes, {} wall openings, {} windows, glass doors and arches read, {} shapes, {} objects looked at, {} noted for their shadows; {:.2f} ms GPU, {:.2f} ms CPU a frame, the lamps' light over {:.1f} screens\n",
                                  static_cast<int>(g.state), g.lastSun.dir[0], g.lastSun.dir[1], g.lastSun.dir[2], g.lastSun.moonDir[0], g.lastSun.moonDir[1], g.lastSun.moonDir[2], g.lastSun.col[0], g.lastSun.col[1], g.lastSun.col[2], g.lastSun.direct, g.lastSun.day, g.lastSun.dark,
                                  g.paneCount, g.edgeCount, WindowBars::Windows().size(), WindowBars::g.shapes.size(), WindowBars::g.things.size(), ObjectShadows::Count(), g.gpuMs, g.cpuMs, g.lampScreens);
    const auto len = [](const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
    const auto line = [&](const char* what, const SunWindows::Row& r) {
        float m[3];
        MiddleOf(r, m);
        return std::format("  {} middle ({:.2f} {:.2f} {:.2f}) {:.2f} x {:.2f} m, normal ({:.2f} {:.2f} {:.2f})", what, m[0], m[1], m[2], len(r.u), len(r.v), (r.u[1] * r.v[2] - r.u[2] * r.v[1]) / (len(r.u) * len(r.v) + 1e-9f),
                           (r.u[2] * r.v[0] - r.u[0] * r.v[2]) / (len(r.u) * len(r.v) + 1e-9f), (r.u[0] * r.v[1] - r.u[1] * r.v[0]) / (len(r.u) * len(r.v) + 1e-9f));
    };
    for (const Pick& p : g.picks) {
        const WindowBars::Window* w = p.win >= 0 && static_cast<size_t>(p.win) < WindowBars::Windows().size() ? &WindowBars::Windows()[static_cast<size_t>(p.win)] : nullptr; // (the list may have changed since)
        int slot = -1;
        for (int s = 0; s < kShaderRows; s++)
            if (g.slots[s].used && std::memcmp(&g.slots[s].row, &p.row, sizeof p.row) == 0) slot = s;
        out += line(!w ? "lot   " : w->door ? "door  " : "window", p.row) + std::format(", slot {}, room side {:.0f}{}{}", slot, p.inside, p.ofLot ? "" : ", another lot", p.recent ? "" : ", not drawn lately");
        if (w) {
            const WindowMask::Result& m = WindowBars::MeshOf(*w);
            static const char* const kKind[] = {"none", "its glass", "a gap", "painted panes"};
            out += std::format(", {} triangles, from {}, {:.0f}% open", WindowBars::MeshPrims(*w), kKind[static_cast<int>(m.kind)], 100.0f * m.openShare);
        }
        if (slot >= 0) out += std::format(", room {} on {}{}, floor {:.2f}, lamps {:.2f} ({:.2f} {:.2f} {:.2f} from {:.2f} {:.2f} {:.2f}, {:.2f} m wide), moon {:.2f}, map over {:.0f}% of its way, {} things in its light", g.slots[slot].room, g.slots[slot].story, g.slots[slot].story > g.shownStory ? " (hidden)" : "", g.slots[slot].floorY, g.slots[slot].roomLight,
                                      g.slots[slot].lamp.power[0], g.slots[slot].lamp.power[1], g.slots[slot].lamp.power[2], g.slots[slot].lamp.at[0], g.slots[slot].lamp.at[1], g.slots[slot].lamp.at[2], g.slots[slot].lamp.size, g.slots[slot].moon, 100.0f * g.slots[slot].roofCover, g.slots[slot].shadowThings);
        out += "\n";
    }
    // the reads left out for another one of the same window
    const auto& wins = WindowBars::Windows();
    for (size_t i = 0; i < wins.size(); i++)
        if (std::none_of(g.picks.begin(), g.picks.end(), [&](const Pick& p) { return p.win == static_cast<int>(i); }))
            out += line("unused ", WindowBars::RowOf(wins[i])) + std::format(", {} triangles, {:.0f}% open, drawn {} ms ago, from {:.0f} m at the farthest\n", WindowBars::MeshPrims(wins[i]), 100.0f * WindowBars::MeshOf(wins[i]).openShare, GetTickCount64() - wins[i].seen, wins[i].farSeen);
    // the noted objects nearest to the camera
    std::vector<std::pair<float, const ObjectShadows::Caster*>> things;
    for (const auto& [key, c] : ObjectShadows::s.casters) things.emplace_back(std::hypot(c->mid[0] - WindowBars::g.eye[0], c->mid[1] - WindowBars::g.eye[1], c->mid[2] - WindowBars::g.eye[2]), c.get());
    std::sort(things.begin(), things.end());
    if (things.size() > 40) things.resize(40);
    for (const auto& [d, c] : things) out += std::format("  shadow of ({:.2f} {:.2f} {:.2f}), middle ({:.2f} {:.2f} {:.2f}), {:.2f} m round, {} triangles{}{}, drawn {} frames ago\n", c->world[3], c->world[7], c->world[11], c->mid[0], c->mid[1], c->mid[2], c->radius, c->prims,
                                                         c->ps ? ", with holes" : "", c->moves() ? ", moves" : "", ObjectShadows::s.frame - c->frame);
    for (const auto& l : g.litLamps) out += std::format("  lamp   ({:.2f} {:.2f} {:.2f}) room {} on {} (space {} on {}), {:.2f} {:.2f} {:.2f} at a metre\n", l.at[0], l.at[1], l.at[2], l.room, l.story, l.space.second, l.space.first,
                                                   l.law.W * l.law.colour[0], l.law.W * l.law.colour[1], l.law.W * l.law.colour[2]);
    for (int i = 0; i < static_cast<int>(g.openings.size()); i++) out += line(i < g.paneCount ? "pane   " : "opening", g.openings[static_cast<size_t>(i)]) + "\n";
    return out;
}

APEX_REGISTER_FEATURE(SunRaysPatch, {.displayName = "Window Sunlight",
                                     .description = "Sunlight comes in through windows and glass doors and lands on floors, walls, furniture and Sims. "
                                                    "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                                     .category = "Graphics",
                                     .experimental = true,
                                     .enabledByDefault = false,
                                     .supportedVersions = VERSION_STEAM,
                                     .technicalDetails = {"Openings from the occluder lot of Real-time outdoor lamps; sun direction and colour from the game's sky object.",
                                                          "Every window's light is drawn over the shared scene depth into one picture, which multiplies the scene by (1 + light).",
                                                          "What stops the light is drawn as depth from the sun, one picture for each window: the lot's walls, roofs and floors, furniture and Sims."}});
