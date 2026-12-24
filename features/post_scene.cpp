// Shared trigger for the post-scene effects (see post_scene.h).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "post_scene.h"
#include "shader_cache.h"
#include "d3d9_hooks.h"
#include "depth_share.h"
#include "d3d9_extra_hooks.h"
#include "render_callbacks.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "world_session.h"
#include "lot_lighting_motion.h"
#include "hook_guard.h"
#include "game_addresses.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <format>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "f10_study.h"

namespace {

constexpr const char* kHookName = "PostScene";
constexpr int kMinSceneDraws = 4; // backbuffer draws with depth test before the UI can start (8 until 06/10 night: an empty Edit in Game world drew 7, the bare terrain; 20 until 06/10: a CAW world in edit-in-game mode draws 13 scene draws at some angles, so the effects never ran there and Color came and went with the camera; the UI glass passes no longer count, see OnGameDraw)
constexpr float kDefaultDepthA = 1.00008f; // LightProbe-m80

std::mutex g_mutex;
std::vector<std::pair<int, PostScene::Effect>> g_effects; // sorted by order
std::vector<PostScene::Effect> g_noDepth; // of those, the ones that also run without the shared depth (Add needsDepth = false)
bool g_depthValid = true;               // SceneDepthValid: false while those run on a scene drawn with another depth-stencil
bool g_sceneOnSharedDepth = false;      // this frame: a scene draw had the shared INTZ depth bound (checked until one has)
bool g_hooks = false;
bool g_uiDrawSeen = false; // this frame: a depth-off back-buffer draw after scene draws (render thread)
IDirect3DSurface9* g_curRT0 = nullptr;     // identity only
IDirect3DSurface9* g_backBuffer = nullptr; // identity only
int g_sceneDraws = 0;
int g_depthWrites = 0; // of those, the ones that write depth (the drawn world; a frozen screen such as the save screen has almost none)
int g_lastDepthWrites = 0; // the count of the last complete frame (read at any time of the next frame: InWorld)
bool g_done = false;
bool g_tileBoundary = false;
IDirect3DSurface9* g_knownTileTarget = nullptr; // identity only, learned with UI visible; cleared at Reset
bool g_rejectedBoundary = false; // no late composite over UI already drawn after an invalid boundary
// The game's colour pass: after the scene it copies the back buffer in 256x256 tiles and draws each back with
// x (1 + c0) / (x + c0) (c0 0.4 in every capture). Looks' World only runs before it and compensates (ColourCurveLastFrame)
bool g_tilesStarted = false;  // this frame: the first tile was copied (set after that copy's boundary effects ran)
float g_tileCurve = 0.0f;     // this frame's c0, read at the second tile copy (still bound from tile 0's redraw)
float g_tileCurveLast = 0.0f; // the last complete frame's; 0 when it had no colour pass
PostScene::Effect g_beforeColourPass = nullptr; // SetBeforeColourPass
bool g_fromDraw = false;      // the effects run from a draw's hook (BoundaryOnDraw)

bool SceneDepthReady(IDirect3DDevice9* dev) {
    IDirect3DSurface9* expected = DepthShare::Surface();
    if (!expected) return true; // colour-only effects need no depth swap
    IDirect3DSurface9* bound = nullptr;
    ExtraHooks::RawGetDepthStencilSurface(dev, &bound);
    const bool ready = bound && bound == expected;
    if (bound) bound->Release();
    return ready;
}

// The effects of this boundary: all of them, or with the scene drawn on another depth-stencil than the shared one (one
// Edit in Game setup: every boundary was rejected for it, so Color never ran until it was turned off and on, which dropped
// its depth request and with it the swap) only the ones that need no depth. The others stay pending as before.
// 07/10, players' Runtime Error: an effect that throws is caught (the game's draw or EndScene goes on), noted, and skipped
// from then on; the others keep running
HookGuard::OffList<16> g_failedEffects;
std::map<int, long> g_ran; // TakeRan
void RunEffects(IDirect3DDevice9* dev, bool depthOk) {
#ifdef APEX_F10_STUDY
    if (F10Study::active) {
        F10Study::Note("chain begin | " + PostScene::DiagText() + " depthValid=" + std::to_string(depthOk));
        IDirect3DSurface9* actual = nullptr;
        ExtraHooks::RawGetDepthStencilSurface(dev, &actual);
        F10Study::Note("rawDS=" + std::to_string(reinterpret_cast<uintptr_t>(actual)) +
                       " sharedDS=" + std::to_string(reinterpret_cast<uintptr_t>(DepthShare::Surface())));
        if (actual) actual->Release();
        F10Study::Sample(dev, "before-effects");
    }
#endif
    std::array<std::pair<int, PostScene::Effect>,16> run{};
    size_t count=0;
    std::vector<std::pair<int, PostScene::Effect>> overflow;
    try {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& e : g_effects)
            if (depthOk || std::find(g_noDepth.begin(), g_noDepth.end(), e.second) != g_noDepth.end()) {
                if (count<run.size()) run[count++]=e;
                else overflow.push_back(e);
            }
    } catch (...) {
        HookGuard::Note("PostScene effect list");
        return;
    }
    g_depthValid = depthOk;
    const auto invoke = [&](const auto& e) {
        const void* fn = reinterpret_cast<const void*>(e.second);
        if (g_failedEffects.Has(fn)) return;
        switch (e.first) { // (the last steps of a session that does not close, gpu_trace.h)
        case PostScene::kAmbientOcclusion: GpuTrace::MarkIfOn("Post-scene: Ambient Occlusion"); break;
        case PostScene::kSunRays: GpuTrace::MarkIfOn("Post-scene: Sun Rays"); break;
        case PostScene::kEdgeSmoothing: GpuTrace::MarkIfOn("Post-scene: Edge Smoothing"); break;
        case PostScene::kDepthBlur: GpuTrace::MarkIfOn("Post-scene: Depth Blur"); break;
        case PostScene::kPicture: GpuTrace::MarkIfOn("Post-scene: Picture"); break;
        case PostScene::kRecording: GpuTrace::MarkIfOn("Post-scene: recording"); break;
        default: GpuTrace::MarkIfOn("Post-scene: Shaders or another effect"); break;
        }
        try {
            e.second(dev);
            g_ran[e.first]++;
#ifdef APEX_F10_STUDY
            F10Study::Sample(dev, "after-order-" + std::to_string(e.first));
#endif
        } catch (...) {
            g_failedEffects.Add(fn);
            HookGuard::NoteAt("PostScene effect", fn);
        }
    };
    for (size_t i=0;i<count;++i) invoke(run[i]);
    for (const auto& e:overflow) invoke(e);
    g_depthValid = true;
}


// 07/10 actual copy diagnostics: the game's colour transform copies a 256x256 tile,
// starting at (0,0), into its 2048x1024 scratch target. With UI the ordered effects
// have already run; with F10 they otherwise wait until after this transform.
// Learn the scratch identity only from an already-applied, UI-visible frame; hidden
// frames may use that same identity and layout, never any arbitrary partial copy.
bool FirstColourTile(const RECT* src, const RECT* dst) {
    return src && dst && src->left == 0 && src->top == 0 && src->right == 256 && src->bottom == 256 &&
           dst->left == 0 && dst->top == 0 && dst->right == 256 && dst->bottom == 256;
}

void BeforeColourTileImpl(IDirect3DDevice9* dev, IDirect3DSurface9* src, const RECT* srcRect,
                          IDirect3DSurface9* dst, const RECT* dstRect, D3DTEXTUREFILTERTYPE filter) {
#ifdef APEX_F10_STUDY
    if (dev && src == g_backBuffer) F10Study::Copy(dev, srcRect, dstRect, filter, dst, g_done, g_uiDrawSeen, dst == g_knownTileTarget);
#endif
    if (!dev || !src || !dst || filter != D3DTEXF_POINT || !FirstColourTile(srcRect, dstRect) ||
        g_rejectedBoundary || g_sceneDraws < kMinSceneDraws || !g_backBuffer || src != g_backBuffer ||
        g_curRT0 != g_backBuffer || (g_done && (!g_uiDrawSeen || g_knownTileTarget)) ||
        DepthShare::InternalPass() || !ShaderCache::PrecompileComplete()) return;
    // A hidden frame must use the scratch target observed in the correct UI path.
    if (!g_done && (g_uiDrawSeen || !g_knownTileTarget || dst != g_knownTileTarget)) return;
    if (!WorldSession::InWorld()) return;
    D3DSURFACE_DESC a{}, b{};
    if (FAILED(src->GetDesc(&a)) || FAILED(dst->GetDesc(&b)) ||
        a.Format != D3DFMT_A8R8G8B8 || b.Format != a.Format ||
        a.MultiSampleType != D3DMULTISAMPLE_NONE || b.MultiSampleType != D3DMULTISAMPLE_NONE ||
        !(b.Usage & D3DUSAGE_RENDERTARGET) || b.Width != 2048 || b.Height != 1024 ||
        a.Width < 256 || a.Height < 256) return;
    if (g_done) {
        g_knownTileTarget = dst;
        LOG_INFO("[PostScene] Learned the game's colour-tile copy from the UI-visible frame");
        return;
    }
    DWORD z = D3DZB_FALSE, write = TRUE, func = D3DCMP_ALWAYS, colour = 0;
    if (FAILED(dev->GetRenderState(D3DRS_ZENABLE, &z)) || z == D3DZB_FALSE ||
        FAILED(dev->GetRenderState(D3DRS_ZWRITEENABLE, &write)) || write ||
        FAILED(dev->GetRenderState(D3DRS_ZFUNC, &func)) || func != D3DCMP_LESSEQUAL ||
        FAILED(dev->GetRenderState(D3DRS_COLORWRITEENABLE, &colour)) || (colour != 7 && colour != 15) ||
        !g_sceneOnSharedDepth || !SceneDepthReady(dev)) return;
    g_done = true; // before nested effect copies; the complete ordered chain runs once
    g_tileBoundary = true;
    RunEffects(dev, true);
    static int notes = 0;
    if (notes < 3) {
        ++notes;
        LOG_INFO("[PostScene] Effects applied before the game's colour-tile copy (hidden UI)");
    }
}

void BeforeColourTile(IDirect3DDevice9* dev, IDirect3DSurface9* src, const RECT* srcRect,
                      IDirect3DSurface9* dst, const RECT* dstRect, D3DTEXTUREFILTERTYPE filter) {
    BeforeColourTileImpl(dev, src, srcRect, dst, dstRect, filter);
    // noted after the effects of this copy ran: they are still before the colour pass
    if (!dev || !src || src != g_backBuffer || filter != D3DTEXF_POINT || !srcRect || srcRect->top != 0 ||
        srcRect->bottom != 256 || DepthShare::InternalPass()) return;
    if (srcRect->left == 0 && srcRect->right == 256 && !g_tilesStarted) {
        if (g_beforeColourPass) g_beforeColourPass(dev);
        g_tilesStarted = true;
    }
    else if (g_tilesStarted && srcRect->left == 256 && srcRect->right == 512 && g_tileCurve == 0.0f) {
        float c[4] = {};
        const bool ok = SUCCEEDED(dev->GetPixelShaderConstantF(0, c, 1)) && c[0] > 0.01f && c[0] < 10.0f;
        g_tileCurve = ok ? c[0] : 0.4f; // a getter that fails (a remote device) keeps the captured value
    }
}

// ---- camera (combined build's post_scene.cpp, tag combined-final) ----
// Every scene draw carries the camera projection in several vertex-constant blocks (LightProbe-m80: c0, c40, c180, c192
// and c216 all give near 0.250 in every draw; c132 / c171 are other projections). A 4-row block is a projection when
// row2 = A * row3 + (0, 0, 0, B) with A ~ 1 and rows 0 and 1 orthogonal to row 3; then near = -B. The value most blocks
// agree on over the frame's first scene draws wins. The view-projection is c40..c43 (translation = the camera's world
// position; a mirrored copy in the water reflection pass): the block most draws agree on, trusted when its near matches.
constexpr int kNearDraws = 24;
constexpr UINT kNearBlocks[] = {0, 4, 40, 180, 192, 216};
std::atomic<int> g_cameraWanted{0};
float g_near = 0.0f;
int g_nearDraws = 0;
std::vector<std::pair<float, int>> g_nearVotes;
struct VpVote {
    float m[4][4];
    int count;
};
std::vector<VpVote> g_vpVotes;
float g_vp[4][4] = {};
bool g_vpValid = false;
float g_lastVp[4][4] = {}; // the last frame's (read at its Present, after the boundary cleared g_vp)
bool g_lastVpValid = false;
// The camera's own (not mirrored) view-projection for recording tools: with water in view the first scene draws are the
// reflection pass, so g_vp is its mirrored copy (vp[1][1] < 0). Effects read the game's camera where it is known, else g_vp.
std::atomic<int> g_plainWanted{0};
std::atomic<bool> g_rebuildWanted{false}; // (Sun Rays) look further for the plain camera and rebuild it from the mirrored one (WantRebuiltCamera)
float g_plainVp[4][4] = {};
bool g_plainVpValid = false;
float g_lastPlainVp[4][4] = {};
bool g_lastPlainVpValid = false;
int g_plainSeek = 0;

bool NearFromBlock(const float m[4][4], float& nearZ) {
    const float *r0 = m[0], *r1 = m[1], *r2 = m[2], *r3 = m[3];
    const float n3 = r3[0] * r3[0] + r3[1] * r3[1] + r3[2] * r3[2];
    if (n3 < 1e-8f) return false;
    const float A = (r2[0] * r3[0] + r2[1] * r3[1] + r2[2] * r3[2]) / n3;
    if (A < 0.999f || A > 1.001f) return false;
    float res = 0;
    for (int k = 0; k < 3; k++) res += (r2[k] - A * r3[k]) * (r2[k] - A * r3[k]);
    if (res > 1e-8f * n3) return false;
    const float n0 = std::sqrt(r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2]), n1 = std::sqrt(r1[0] * r1[0] + r1[1] * r1[1] + r1[2] * r1[2]);
    const float s3 = std::sqrt(n3);
    if (n0 < 1e-6f || n1 < 1e-6f) return false;
    if (std::fabs(r0[0] * r3[0] + r0[1] * r3[1] + r0[2] * r3[2]) > 1e-3f * n0 * s3 || std::fabs(r1[0] * r3[0] + r1[1] * r3[1] + r1[2] * r3[2]) > 1e-3f * n1 * s3) return false;
    const float B = r2[3] - A * r3[3];
    if (B > -0.01f || B < -5.0f) return false;
    nearZ = -B;
    return true;
}

// ---- the camera as the game has it ----
// The render manager holds the camera its frame is drawn with at +0x24, and that camera its eye at +0x60 and its world -> clip matrix at +0x130 (the
// game multiplies a row, so its columns are the rows c40..c43 of a plain draw). It is there in every view. The draws are no measure of it: few of the
// scene's shaders use c40..c43, so most draws carry what was left there, by the water's reflection of this frame (the mirrored copy) or, where that is
// not drawn (UnseenDraws, reflections off), by some earlier frame
float g_gameVp[4][4] = {};
bool g_gameVpValid = false;
float g_gameNear = 0.0f;

bool CopyGameCamera(uintptr_t rootPtr, float m[16], float eye[3]) {
    __try {
        const uintptr_t manager = *reinterpret_cast<const uintptr_t*>(rootPtr);
        const uintptr_t camera = manager ? *reinterpret_cast<const uintptr_t*>(manager + 0x24) : 0;
        if (!camera) return false;
        std::memcpy(m, reinterpret_cast<const void*>(camera + 0x130), 16 * sizeof(float));
        std::memcpy(eye, reinterpret_cast<const void*>(camera + 0x60), 3 * sizeof(float));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void ReadGameCamera() { // at the frame's first scene draw
    g_gameVpValid = false;
    const uintptr_t rootPtr = GameAddr::Get(GameAddr::Id::RootPtr);
    float m[16], eye[3];
    if (!rootPtr || !CopyGameCamera(rootPtr, m, eye)) return;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) g_gameVp[i][j] = m[j * 4 + i];
    if (!NearFromBlock(g_gameVp, g_gameNear) || g_gameVp[1][1] < 0.0f) return;
    for (const int i : {0, 1, 3}) // the eye itself is at the middle of the picture, at no distance: the matrix is this camera's
        if (const float* v = g_gameVp[i]; !(std::fabs(v[0] * eye[0] + v[1] * eye[1] + v[2] * eye[2] + v[3]) < 0.05f)) return;
    g_gameVpValid = true;
    static bool told = false;
    if (!std::exchange(told, true)) LOG_INFO(std::format("[PostScene] The camera is read from the game (near {:.3f} m, at {:.1f} {:.1f} {:.1f})", g_gameNear, eye[0], eye[1], eye[2]));
}

void VoteCamera(IDirect3DDevice9* dev) {
    if (g_nearDraws == 0) ReadGameCamera();
    float cameraBlock[4][4];
    const bool haveCameraBlock = SUCCEEDED(dev->GetVertexShaderConstantF(40, &cameraBlock[0][0], 4));
    {
        float m[4][4], n;
        if (haveCameraBlock) std::memcpy(m, cameraBlock, sizeof m);
        if (haveCameraBlock && NearFromBlock(m, n)) {
            bool found = false;
            for (auto& v : g_vpVotes)
                if (std::memcmp(v.m, m, sizeof m) == 0) {
                    v.count++;
                    found = true;
                }
            if (!found && g_vpVotes.size() < 8) {
                g_vpVotes.push_back({{}, 1});
                std::memcpy(g_vpVotes.back().m, m, sizeof m);
            }
        }
    }
    for (UINT base : kNearBlocks) {
        float m[4][4], n;
        // No device state is changed between the two votes. Reuse the successful
        // camera read; retain the original retry when the first read failed.
        if (base == 40 && haveCameraBlock) std::memcpy(m, cameraBlock, sizeof m);
        else if (FAILED(dev->GetVertexShaderConstantF(base, &m[0][0], 4))) continue;
        if (!NearFromBlock(m, n)) continue;
        bool found = false;
        for (auto& v : g_nearVotes)
            if (std::fabs(v.first - n) < 1e-3f * n) {
                v.second++;
                found = true;
            }
        if (!found && g_nearVotes.size() < 16) g_nearVotes.push_back({n, 1});
    }
    g_nearDraws++;
    int best = 0; // the current winner (frames with few scene draws still get a value)
    for (const auto& v : g_nearVotes)
        if (v.second > best) {
            best = v.second;
            g_near = v.first;
        }
    int bestVp = 0;
    for (const auto& v : g_vpVotes) {
        float n;
        if (v.count > bestVp && NearFromBlock(v.m, n) && std::fabs(n - g_near) < 1e-3f * g_near) {
            bestVp = v.count;
            std::memcpy(g_vp, v.m, sizeof g_vp);
        }
    }
    g_vpValid = bestVp > 0;
    const float(*plain)[4] = nullptr;
    int bestPlain = 0;
    for (const auto& v : g_vpVotes) {
        float n;
        if (v.count > bestPlain && v.m[1][1] >= 0 && NearFromBlock(v.m, n) && std::fabs(n - g_near) < 1e-3f * g_near) {
            bestPlain = v.count;
            plain = v.m;
        }
    }
    if (g_gameVpValid) {
        plain = g_gameVp;
        if (!(std::fabs(g_near - g_gameNear) < 1e-2f * g_gameNear)) g_near = g_gameNear; // (the blocks' own near is the cleaner number, the matrix here has the world's coordinates in it)
    }
    if (g_plainWanted.load(std::memory_order_relaxed) > 0) {
        g_plainVpValid = plain != nullptr;
        if (plain) std::memcpy(g_plainVp, plain, sizeof g_plainVp);
    }
}

// After the vote: the first later scene draw whose c40 is a plain camera with this frame's near (recording tools only)
void SeekPlainCamera(IDirect3DDevice9* dev) {
    float m[4][4], n;
    if (FAILED(dev->GetVertexShaderConstantF(40, &m[0][0], 4)) || !NearFromBlock(m, n) || m[1][1] < 0 ||
        std::fabs(n - g_near) >= 1e-3f * g_near)
        return;
    std::memcpy(g_plainVp, m, sizeof g_plainVp);
    g_plainVpValid = true;
}

// ---- the mirrored camera: the water reflection's view-projection is the real one with the world flipped about the water's height ----
// Some views never reach a draw that has the real camera (a lot's 900 frames: 7 found), while the mirrored one is always there. When both are
// seen in the same frame, the flip is learned: B = Q * A (rows) or B = A * Q (columns), Q the reflection (diag 1 -1 1 1 and one entry for the
// height). It is a property of the water level, so the real camera is rebuilt from the mirrored one in the frames where it is missing.
bool Inv4(const float a[4][4], double o[4][4]) {
    double m[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) m[i][j] = a[i][j], m[i][4 + j] = (i == j) ? 1.0 : 0.0;
    for (int c = 0; c < 4; c++) {
        int piv = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(m[r][c]) > std::fabs(m[piv][c])) piv = r;
        if (std::fabs(m[piv][c]) < 1e-12) return false;
        for (int j = 0; j < 8; j++) std::swap(m[c][j], m[piv][j]);
        const double d = m[c][c];
        for (int j = 0; j < 8; j++) m[c][j] /= d;
        for (int r = 0; r < 4; r++)
            if (r != c) {
                const double f = m[r][c];
                for (int j = 0; j < 8; j++) m[r][j] -= f * m[c][j];
            }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) o[i][j] = m[i][4 + j];
    return true;
}
void Mul4(const double a[4][4], const double b[4][4], double o[4][4]) {
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double v = 0;
            for (int k = 0; k < 4; k++) v += a[i][k] * b[k][j];
            o[i][j] = v;
        }
}
// How far a matrix is from a reflection about a horizontal plane (diag 1 -1 1 1, the plane's height in one of two places); 0 is exact
double MirrorDeviation(const double q[4][4]) {
    static const double want[4] = {1, -1, 1, 1};
    double dev = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            const bool allowed = i == j || (i == 3 && j == 1) || (i == 1 && j == 3);
            if (i == j) dev = std::max(dev, std::fabs(q[i][j] - want[i]));
            else if (!allowed) dev = std::max(dev, std::fabs(q[i][j]));
        }
    return dev;
}
constexpr double kMirrorTolerance = 0.05;
double g_mirrorSum = 0; // the heights summed
int g_mirrorCount = 0;
bool g_mirrorKnown = false, g_mirrorRows = true;
double g_mirrorQ[4][4] = {};
// The water's height does not change between runs of a world, so the learned entry is kept in the Apex folder and used from the first
// frame of the next run: the real camera can then be rebuilt at once instead of after the plain one is seen in a frame or two (which took
// minutes). It is replaced by what the pairs seen this run say. The file does not know its world: UnmirrorCamera uses it only while the
// rebuilt camera stands where the game's own eye is.
std::wstring MirrorSeedFile() { return ApexPaths::ApexDirectory() + L"ApexRadiance_water.txt"; }
bool g_mirrorSeedTried = false;
void SaveMirrorSeed() {
    const std::wstring& dir = ApexPaths::ApexDirectory();
    if (dir.empty() || !g_mirrorKnown) return;
    std::ofstream f(MirrorSeedFile(), std::ios::trunc);
    if (f) f << (g_mirrorRows ? "rows " : "columns ") << (g_mirrorRows ? g_mirrorQ[3][1] : g_mirrorQ[1][3]) << "\n";
}
void TryMirrorSeed() {
    if (g_mirrorSeedTried || g_mirrorKnown) return;
    g_mirrorSeedTried = true;
    if (ApexPaths::ApexDirectory().empty()) return;
    std::ifstream f(MirrorSeedFile());
    std::string mode;
    double entry = 0;
    if (!f || !(f >> mode >> entry) || !(std::fabs(entry) > 1e-3 && std::fabs(entry) < 1e5)) return;
    if (mode != "rows" && mode != "columns") return;
    g_mirrorRows = mode == "rows";
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) g_mirrorQ[i][j] = (i == j) ? (i == 1 ? -1.0 : 1.0) : 0.0;
    (g_mirrorRows ? g_mirrorQ[3][1] : g_mirrorQ[1][3]) = entry;
    g_mirrorKnown = true;
    LOG_INFO(std::format("[PostScene] the water's height was kept from the last run ({}; entry {:.3f}): the real camera is rebuilt from the first frame", mode, entry));
}
void LearnMirror(const float A[4][4], const float B[4][4]) { // A the real camera, B the mirrored one, both of this frame
    double ai[4][4], bd[4][4], q1[4][4], q2[4][4];
    if (!Inv4(A, ai)) return;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) bd[i][j] = B[i][j];
    Mul4(bd, ai, q2); // B = Q * A
    Mul4(ai, bd, q1); // B = A * Q
    const double d2 = MirrorDeviation(q2), d1 = MirrorDeviation(q1);
    const bool rows = d2 <= kMirrorTolerance && d2 <= d1, cols = !rows && d1 <= kMirrorTolerance;
    if (!rows && !cols) return;
    const bool first = !g_mirrorKnown;
    const bool seeded = g_mirrorKnown && g_mirrorCount == 0; // the entry came from the last run: the first pair of this run replaces it
    // An exact reflection: diag (1 -1 1 1) and the plane's height in its one entry, the height the running mean of every pair seen (the
    // matrices are floats with large translations, so one pair's Q carries rounding noise that would show as the patches hopping when
    // the camera source changes)
    const double* src = rows ? &q2[0][0] : &q1[0][0];
    const double entry = rows ? src[3 * 4 + 1] : src[1 * 4 + 3];
    if (first || seeded || g_mirrorRows != rows) g_mirrorSum = 0, g_mirrorCount = 0;
    g_mirrorSum += entry, g_mirrorCount++;
    g_mirrorRows = rows;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) g_mirrorQ[i][j] = (i == j) ? (i == 1 ? -1.0 : 1.0) : 0.0;
    (rows ? g_mirrorQ[3][1] : g_mirrorQ[1][3]) = g_mirrorSum / g_mirrorCount;
    g_mirrorKnown = true;
    if (g_mirrorCount == 3 || g_mirrorCount == 40) SaveMirrorSeed();
    if (first) LOG_INFO(std::format("[PostScene] the mirrored camera is the real one flipped about the water ({}; entry {:.3f}): the real camera is rebuilt from it where it is missing", rows ? "rows" : "columns", rows ? g_mirrorQ[3][1] : g_mirrorQ[1][3]));
}
bool UnmirrorCamera(const float B[4][4], float A[4][4]) {
    TryMirrorSeed();
    if (!g_mirrorKnown) return false;
    double bd[4][4], o[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) bd[i][j] = B[i][j];
    if (g_mirrorRows) Mul4(g_mirrorQ, bd, o); // A = Q * B
    else Mul4(bd, g_mirrorQ, o);              // A = B * Q
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) A[i][j] = static_cast<float>(o[i][j]);
    float n;
    if (!(A[1][1] >= 0 && NearFromBlock(A, n) && std::fabs(n - g_near) < 1e-2f * g_near)) return false;
    if (g_mirrorCount > 0) return true; // learned from this session's own pairs
    // From the file: a height of another world only lifts the camera (its near plane stays the same), so its eye is compared
    float eye[3];
    double inv[4][4];
    return LotLightingMotion::CameraEye(eye) && Inv4(A, inv) && std::fabs(inv[3][2]) > 1e-12 && std::fabs(inv[1][2] / inv[3][2] - eye[1]) < 0.25;
}

void OnFrameBoundary(IDirect3DDevice9* dev) {
#ifdef APEX_F10_STUDY
    F10Study::Advance();
#endif
    ExtraHooks::EnsureInstalled(dev);
    g_tileBoundary = false;
    g_tileCurveLast = g_tilesStarted ? (g_tileCurve > 0.0f ? g_tileCurve : 0.4f) : 0.0f;
    g_tilesStarted = false;
    g_tileCurve = 0.0f;
    IDirect3DSurface9* s = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &s)) && s) {
        g_backBuffer = s;
        s->Release();
    }
    // read again every frame (a render target change the hook did not see stays wrong only until the next frame)
    if (SUCCEEDED(dev->GetRenderTarget(0, &s)) && s) {
        g_curRT0 = s;
        s->Release();
    }
    g_lastDepthWrites = g_depthWrites;
    g_sceneDraws = 0;
    g_depthWrites = 0;
    g_done = false;
    g_uiDrawSeen = false;
    g_sceneOnSharedDepth = false;
    g_rejectedBoundary = false;
    g_nearDraws = 0;
    g_nearVotes.clear();
    g_vpVotes.clear();
    g_gameVpValid = false;
    if (g_vpValid) std::memcpy(g_lastVp, g_vp, sizeof g_vp);
    g_lastVpValid = g_vpValid;
    g_vpValid = false;
    {   // the world was left (main menu, travel): the next one has its own water
        static bool was = false;
        const bool open = g_rebuildWanted.load(std::memory_order_relaxed) && WorldSession::WorldActive();
        if (was && !open) {
            g_mirrorKnown = g_mirrorSeedTried = false;
            g_mirrorSum = 0, g_mirrorCount = 0;
        }
        was = open;
    }
    if (g_rebuildWanted.load(std::memory_order_relaxed) && g_plainVpValid && g_lastVpValid && g_vp[1][1] < 0 && g_plainVp[1][1] >= 0) LearnMirror(g_plainVp, g_vp);
    if (g_plainVpValid) std::memcpy(g_lastPlainVp, g_plainVp, sizeof g_plainVp);
    g_lastPlainVpValid = g_plainVpValid;
    g_plainVpValid = false;
    g_plainSeek = 0;
}

void OnGameDraw(D3D9Hooks::DeviceContext& ctx) {
    IDirect3DDevice9* dev = ctx.device;
    if (g_done || DepthShare::InternalPass() || !ShaderCache::PrecompileComplete()) return;
    if (!g_curRT0 || g_curRT0 != g_backBuffer) return;
    const DWORD z = ctx.ZEnable();
    // A depth test that passes everything with no depth write uses no depth: neither scene nor the end of it (06/10: the
    // game's ~137 glass passes of the UI panels, a back-buffer copy drawn back with ZFUNC ALWAYS, counted as scene draws
    // after the UI had started; at angles with few scene draws they made up the count, and the effects ran over the UI)
    if (z != D3DZB_FALSE && !ctx.ZWriteEnable() && ctx.ZFunc() == D3DCMP_ALWAYS) return;
    if (z != D3DZB_FALSE) {
        if (g_rejectedBoundary && ctx.ZWriteEnable() && SceneDepthReady(dev)) g_rejectedBoundary = false; // real scene resumed
        g_sceneDraws++;
        if (!g_sceneOnSharedDepth && SceneDepthReady(dev)) g_sceneOnSharedDepth = true;
        if (ctx.ZWriteEnable()) g_depthWrites++;
        if (g_cameraWanted.load(std::memory_order_relaxed) > 0) {
            if (g_nearDraws < kNearDraws) VoteCamera(dev);
            else if (!g_plainVpValid && g_plainWanted.load(std::memory_order_relaxed) > 0 &&
                     g_plainSeek++ < (g_rebuildWanted.load(std::memory_order_relaxed) && g_mirrorCount < 40 ? 8192 : 512)) // (Sun Rays looks further until the water's height is settled, LearnMirror)
                SeekPlainCamera(dev);
        }
        return;
    }
    if (g_sceneDraws > 0) g_uiDrawSeen = true; // a depth-off draw after scene draws: the UI may have started (EndScene fallback off)
    if (g_sceneDraws < kMinSceneDraws) return;
    if (g_rejectedBoundary) return;
    if (!SceneDepthReady(dev)) {
        g_rejectedBoundary = true;
        // the others stay pending for a later boundary, not for the UI after this one. A scene drawn on the shared depth and a
        // boundary without it is a pass inside the scene (the lake pass, the game's own): nothing runs there, as before
        if (!g_sceneOnSharedDepth) { g_fromDraw = true; RunEffects(dev, false); g_fromDraw = false; }
        return;
    }
    g_done = true; // set first so a failure never retries within the frame
    g_fromDraw = true;
    RunEffects(dev, true);
    g_fromDraw = false;
}

// With the game's UI hidden there may be no depth-off UI draw to mark the end of the scene. In that case run the same
// ordered effects at the game's EndScene, before Apex's overlay and Picture's scene copy. Keep the draw-triggered path
// above for frames that do have a depth-off boundary (including its existing interior behavior).
void AtEndSceneBeforeOverlay(IDirect3DDevice9* dev) {
#ifdef APEX_F10_STUDY
    F10Study::Note("game EndScene | " + PostScene::DiagText());
    F10Study::Sample(dev, "game-end-scene");
#endif
    if (g_uiDrawSeen) return; // the UI is already drawn: never run the effects over it (06/10)
    if (!ShaderCache::PrecompileComplete()) return;
    if (!dev || g_done || g_rejectedBoundary || g_sceneDraws < kMinSceneDraws || !g_backBuffer || g_curRT0 != g_backBuffer) return;
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt)) || !rt) return;
    const bool onBackBuffer = rt == g_backBuffer;
    rt->Release();
    if (!onBackBuffer) return;

    g_done = true; // no depth-off scene/UI draw occurred this frame; one fallback pass is enough
    const bool depthOk = SceneDepthReady(dev);
    if (depthOk || !g_sceneOnSharedDepth) RunEffects(dev, depthOk);
}

// A Reset replaces the back buffer and sets render target 0 to it without a SetRenderTarget call: both are read again at
// the next frame boundary
void OnPreReset(IDirect3DDevice9*) {
    g_knownTileTarget = nullptr;
    g_tileBoundary = false;
    g_tilesStarted = false;
    g_tileCurve = g_tileCurveLast = 0.0f;
    g_curRT0 = nullptr;
    g_backBuffer = nullptr;
    g_done = true;
    g_rejectedBoundary = false;
}

void RegisterHooks() {
    using namespace D3D9Hooks;
    ExtraHooks::SetBeforeStretchRect(BeforeColourTile);
    RenderCallbacks::Add(RenderCallbacks::endSceneBeforeOverlay, AtEndSceneBeforeOverlay);
    RenderCallbacks::Add(RenderCallbacks::preReset, OnPreReset);
    RegisterPresent(kHookName, [](DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
        OnFrameBoundary(ctx.device);
        return HookAction::Continue;
    }, Priority::First);
    RegisterSetRenderTarget(kHookName, [](DeviceContext&, DWORD index, IDirect3DSurface9* rt) {
        if (index == 0) g_curRT0 = rt;
        return HookAction::Continue;
    }, Priority::First);
    // (its scene draw counts include Night Lighting's re-issued draws, as they always did: Depth Blur's frozen-screen gate and
    // the minimum scene draws read them)
    ObserveReissuedDraws(kHookName);
    RegisterDrawIndexedPrimitive(kHookName, [](DeviceContext& ctx, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT) {
        OnGameDraw(ctx);
        return HookAction::Continue;
    }, Priority::First);
    RegisterDrawPrimitive(kHookName, [](DeviceContext& ctx, D3DPRIMITIVETYPE, UINT, UINT) {
        OnGameDraw(ctx);
        return HookAction::Continue;
    }, Priority::First);
}

} // namespace

namespace PostScene {

// The draw hooks run while an effect is registered or someone wants the camera (caller holds g_mutex)
void SyncHooks() {
    const bool want = !g_effects.empty() || g_cameraWanted.load() > 0;
    if (want && !g_hooks) {
        g_hooks = true;
        g_curRT0 = nullptr;
        g_backBuffer = nullptr;
        g_sceneDraws = 0;
        g_done = true; // start at the next frame boundary
        // (nothing of the time before the hooks went off counts: another world may be open, with its own water)
        g_vpValid = g_plainVpValid = g_gameVpValid = false;
        g_mirrorKnown = g_mirrorSeedTried = false;
        g_mirrorSum = 0, g_mirrorCount = 0;
        RegisterHooks();
    } else if (!want && g_hooks) {
        g_hooks = false;
        D3D9Hooks::UnregisterAll(kHookName);
        RenderCallbacks::Remove(RenderCallbacks::endSceneBeforeOverlay, AtEndSceneBeforeOverlay);
        RenderCallbacks::Remove(RenderCallbacks::preReset, OnPreReset);
        ExtraHooks::SetBeforeStretchRect(nullptr);
        g_knownTileTarget = nullptr;
    }
}

void Add(int order, Effect fn, bool needsDepth) {
    std::scoped_lock lock(D3D9Hooks::RegistrationLock(), g_mutex); // SyncHooks registers; the Present chain holds the first (#90)
    if (!needsDepth && std::find(g_noDepth.begin(), g_noDepth.end(), fn) == g_noDepth.end()) g_noDepth.push_back(fn);
    for (const auto& e : g_effects)
        if (e.second == fn) return;
    g_effects.push_back({order, fn});
    std::stable_sort(g_effects.begin(), g_effects.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    SyncHooks();
}

void Remove(Effect fn) {
    std::scoped_lock lock(D3D9Hooks::RegistrationLock(), g_mutex); // SyncHooks registers; the Present chain holds the first (#90)
    g_effects.erase(std::remove_if(g_effects.begin(), g_effects.end(), [&](const auto& e) { return e.second == fn; }), g_effects.end());
    g_noDepth.erase(std::remove(g_noDepth.begin(), g_noDepth.end(), fn), g_noDepth.end());
    SyncHooks();
}

void WantRebuiltCamera(bool on) { g_rebuildWanted.store(on, std::memory_order_relaxed); }
void WantCamera(bool on, bool plain) {
    std::scoped_lock lock(D3D9Hooks::RegistrationLock(), g_mutex); // SyncHooks registers; the Present chain holds the first (#90)
    if (on) g_cameraWanted.fetch_add(1);
    else if (g_cameraWanted.fetch_sub(1) <= 0) g_cameraWanted.store(0);
    if (plain) {
        if (on) g_plainWanted.fetch_add(1);
        else if (g_plainWanted.fetch_sub(1) <= 0) g_plainWanted.store(0);
    }
    SyncHooks();
}

std::map<int, long> TakeRan() { return std::exchange(g_ran, {}); }

float CameraNear() { return g_near; }

int DepthWritesThisFrame() { return g_depthWrites; }
int DepthWritesLastFrame() { return g_lastDepthWrites; }
bool Counting() { return g_hooks; }
bool SceneDepthValid() { return g_depthValid; }
std::string DiagText() {
    return "scene draws " + std::to_string(g_sceneDraws) + " (depth writes " + std::to_string(g_depthWrites) + ", last frame " + std::to_string(g_lastDepthWrites) +
           "), boundary " + (g_done ? "done" : "not yet") + (g_rejectedBoundary ? ", rejected" : "") + (g_sceneOnSharedDepth ? ", scene on the shared depth" : ", scene not on the shared depth") + (DepthShare::Surface() ? "" : " (no depth swap)") + (g_uiDrawSeen ? ", UI seen" : "") +
           (g_tileBoundary ? ", before colour tile" : "") +
           ", RT0 " + (!g_curRT0 ? "unknown" : g_curRT0 == g_backBuffer ? "back buffer" : "other") + ", effects " + std::to_string(g_effects.size()) +
           (g_hooks ? "" : ", hooks off");
}
// This frame's effects (ambient occlusion, edge smoothing, Depth Blur) will still run at a later scene boundary: Picture
// does not copy the scene before them (06/10: since Picture took a depth test with ALWAYS and no depth write for the end of
// the scene, it copied before these effects, which still count such draws as scene; every pixel they changed then differed
// from the copy, its UI mask kept them as the game drew them, and the Color page did nothing visible). Render thread.
bool ColourTilesStarted() { return g_tilesStarted; }
void SetBeforeColourPass(Effect fn) { g_beforeColourPass = fn; }
bool BoundaryOnDraw() { return g_fromDraw; }
float ColourCurveLastFrame() { return g_tileCurveLast; }

bool EffectsPending() {
    if (!g_hooks || g_done || g_rejectedBoundary || g_sceneDraws < kMinSceneDraws || !g_curRT0 || g_curRT0 != g_backBuffer ||
        !ShaderCache::PrecompileComplete())
        return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_effects.empty();
}

// (row2 . row3) / |row3|^2 of the camera block: 1.00008 in LightProbe-m80, a far plane near 3 km
float CameraDepthA() {
    float m[4][4];
    if (!CameraViewProj(m)) return kDefaultDepthA;
    const double r3 = double(m[3][0]) * m[3][0] + double(m[3][1]) * m[3][1] + double(m[3][2]) * m[3][2];
    if (r3 < 1e-12) return kDefaultDepthA;
    return float((double(m[2][0]) * m[3][0] + double(m[2][1]) * m[3][1] + double(m[2][2]) * m[3][2]) / r3);
}

bool CameraViewProj(float vp[4][4]) {
    if (!g_vpValid && !g_gameVpValid) return false;
    std::memcpy(vp, g_gameVpValid ? g_gameVp : g_vp, sizeof g_vp);
    return true;
}
bool RecentCameraViewProj(float vp[4][4]) {
    // (Sun Rays) this frame's camera rebuilt before the last frame's: a moving camera would draw the sunlight a frame late. Only with a
    // water height measured in this session, and not while the camera stands still (the last frame's is then exact, the rebuilt one rounded)
    const bool still = g_lastPlainVpValid && g_lastVpValid && !std::memcmp(g_vp, g_lastVp, sizeof g_vp);
    if (float a[4][4]; !g_plainVpValid && g_vpValid && !still && g_vp[1][1] < 0 && g_mirrorCount > 0 && g_rebuildWanted.load(std::memory_order_relaxed) && UnmirrorCamera(g_vp, a)) {
        std::memcpy(vp, a, sizeof a);
        return true;
    }
    if (g_plainVpValid || g_lastPlainVpValid) {
        std::memcpy(vp, g_plainVpValid ? g_plainVp : g_lastPlainVp, sizeof g_plainVp);
        return true;
    }
    if (g_rebuildWanted.load(std::memory_order_relaxed)) { // no real camera was reached: the mirrored one, flipped back, is the real one
        float b[4][4], a[4][4];
        const bool haveB = g_vpValid ? (std::memcpy(b, g_vp, sizeof b), true) : (g_lastVpValid ? (std::memcpy(b, g_lastVp, sizeof b), true) : false);
        if (haveB && b[1][1] < 0 && UnmirrorCamera(b, a)) {
            std::memcpy(vp, a, sizeof a);
            return true;
        }
    }
    if (CameraViewProj(vp)) return true;
    if (!g_lastVpValid) return false;
    std::memcpy(vp, g_lastVp, sizeof g_lastVp);
    return true;
}

} // namespace PostScene
