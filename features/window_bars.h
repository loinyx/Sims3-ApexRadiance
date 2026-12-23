#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: reads each window's real glass and bars as the game draws it (the method of the TS3Rays mod's AutoWindows step).
// A draw is a window when its vertex shader has the id that mod found for windows on Steam 1.67.2 (FNV-1a over the shader's tokens
// up to the end token; unverified here, so the log says what was seen). Its vertex constants c12..c14 are the model-to-world matrix.
// The mesh is read once (vertex buffer, index buffer) by features/window_mask.h, which turns it into the glass area and a picture of the
// bars; the window's place in the world comes from the matrix at every draw. Only draws into the scene count: the shadow map and the
// game's small preview targets draw the same meshes with other constants.
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "window_mask.h"
#include "post_scene.h"
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace WindowBars {

constexpr uint32_t kWindowVs = 0xC3F2EB1Cu;
constexpr uint32_t kDoorVs = 0x19C6F0B4u, kGlassPs = 0x638E868Au; // the glass door's vertex shader and the glass pixel shader (TS3Rays's ids, unverified here)
constexpr size_t kMaxMeshes = 1000, kMaxWindows = 256; // (kMaxMeshes counts the meshes read as windows; those turned down are kept as keys only)
constexpr UINT kMinSceneWidth = 640; // narrower targets are previews

struct Mesh {
    const void* vb = nullptr;
    UINT off = 0, numV = 0, prims = 0;
    int why = 0, stride = 0; // why it is no window: 1 size out of range, 2 the vertices could not be read, 3 the indices could not, 4 read but not a window
    WindowMask::Result r;
};

// One window in the world: the glass area's bottom corner `a`, its span `u` along the width and `v` up (metres), and the mesh's bars
struct Window {
    float a[3] = {}, u[3] = {}, v[3] = {};
    size_t mesh = 0;
    ULONGLONG seen = 0;
};

// A flat piece in the world seen in a draw: its corner `a` and the spans `u` and `v` (a glass door's glass, or a blind)
struct Plate {
    float a[3] = {}, u[3] = {}, v[3] = {};
    size_t mesh = static_cast<size_t>(-1); // a glass door: the mesh it was read from (its glass area and pane picture), none for a blind
};
struct Box {
    const void* vb = nullptr;
    UINT off = 0, numV = 0;
    bool ok = false;
    double mn[3] = {}, mx[3] = {};
};

struct State {
    std::unordered_map<const void*, uint32_t> vsHash, psHash;
    uint32_t curVs = 0, curPs = 0;
    std::vector<Mesh> meshes;
    std::unordered_set<uint64_t> turnedDown; // the meshes that are no window, by key: they cost no room in `meshes`, so a lot with many objects does not wipe the windows
    Mesh notWindow;                          // what MeshFor returns for one of them
    std::vector<Window> windows;
    std::vector<Plate> doors, blinds; // glass doors (plain patches) and blinds (they cover part of a window's picture)
    std::vector<Box> boxes;
    uint32_t blindsVersion = 0;
    uint32_t version = 0; // counts the windows added since the last Reset
    int meshesRead = 0, meshesTurnedDown = 0, draws = 0, logged = 0, diagLogged = 0;
    bool glassSeen = false; // a draw of the window vertex shader with the glass pixel shader has been seen
    ULONGLONG lastLog = 0;
    int plateWhy[8] = {}; // glass door draws: 0 reached, 1 box unreadable, 2 shape is no door, 3 camera unknown, 4 camera moving, 5 point behind the camera, 6 size out of range, 7 known already
};
inline State g;

inline const std::vector<Window>& Windows() { return g.windows; }
inline const WindowMask::Result& MeshOf(const Window& w) { return g.meshes[w.mesh].r; }
// the analysed mesh with this index (a glass door's), null when there is none
inline const WindowMask::Result* MeshAt(size_t i) { return i < g.meshes.size() && g.meshes[i].r.ok ? &g.meshes[i].r : nullptr; }
inline UINT MeshPrims(const Window& w) { return g.meshes[w.mesh].prims; } // the triangles of the mesh a window was read from (more = the nearer, finer model)
inline uint32_t Version() { return g.version; }
inline uint32_t CurVs() { return g.curVs; } // the vertex and pixel shader ids bound now (0: none or unreadable)
inline uint32_t CurPs() { return g.curPs; }
// The windows of the last lot are dropped (their meshes stay: a mesh is the same on any lot)
inline const std::vector<Plate>& Doors() { return g.doors; }
inline const std::vector<Plate>& Blinds() { return g.blinds; }
inline uint32_t BlindsVersion() { return g.blindsVersion; }
// A new generation of the same lot: the windows the lot still has keep what was read of them (the bars of a window the game is not drawing, one on a hidden
// storey, are read only while it is drawn and would be lost); the doors and blinds are read again as they are drawn
template <class Keep> inline void KeepWindows(Keep keep) {
    std::vector<Window> kept;
    for (const Window& w : g.windows)
        if (keep(w)) kept.push_back(w);
    g.windows = std::move(kept);
    g.doors.clear();
    g.blinds.clear();
    g.version++;
    g.blindsVersion++;
}
inline void Reset() {
    g.windows.clear();
    g.doors.clear();
    g.blinds.clear();
    g.version++;
    g.blindsVersion++;
}

// The inverse of the camera's view-projection (this frame's, else the last one), kept while the camera does not move
// When the camera matrix last changed (as seen by CameraInverse): a door read while the camera moves lands where the previous frame's camera
// puts it, up to a metre off, and every read at a new place became another door
inline uint64_t& CameraChangedAt() {
    static uint64_t t = 0;
    return t;
}

inline bool CameraInverse(double out[16]) {
    static float last[16] = {};
    static double lastInv[16] = {};
    static bool lastOk = false;
    float vp[4][4];
    if (!PostScene::RecentCameraViewProj(vp)) return false;
    if (vp[1][1] < 0.0f) return false; // (the water reflection's mirrored camera)
    if (std::memcmp(last, vp, sizeof last) != 0) {
        CameraChangedAt() = GetTickCount64();
        std::memcpy(last, vp, sizeof last);
        double a[4][8];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) a[i][j] = vp[i][j], a[i][j + 4] = i == j;
        lastOk = true;
        for (int c = 0; c < 4 && lastOk; c++) {
            int pv = c;
            for (int r = c + 1; r < 4; r++)
                if (std::fabs(a[r][c]) > std::fabs(a[pv][c])) pv = r;
            if (std::fabs(a[pv][c]) < 1e-14) {
                lastOk = false;
                break;
            }
            if (pv != c)
                for (int j = 0; j < 8; j++) std::swap(a[pv][j], a[c][j]);
            const double d = 1.0 / a[c][c];
            for (int j = 0; j < 8; j++) a[c][j] *= d;
            for (int r = 0; r < 4; r++) {
                if (r == c) continue;
                const double f = a[r][c];
                for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
            }
        }
        if (lastOk)
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++) lastInv[i * 4 + j] = a[i][j + 4];
    }
    if (!lastOk) return false;
    std::memcpy(out, lastInv, sizeof lastInv);
    return true;
}

inline uint32_t HashTokens(const std::vector<DWORD>& t) {
    uint32_t h = 2166136261u;
    for (const DWORD v : t) {
        for (int k = 0; k < 4; k++) {
            h ^= (v >> (k * 8)) & 255u;
            h *= 16777619u;
        }
        if (v == 0x0000FFFFu) break;
    }
    return h;
}

inline uint32_t IdOf(IDirect3DPixelShader9* s) {
    UINT size = 0;
    if (FAILED(s->GetFunction(nullptr, &size)) || size < 8 || size > (1u << 20)) return 0;
    std::vector<DWORD> tokens((size + 3) / 4, 0);
    UINT got = size;
    if (FAILED(s->GetFunction(tokens.data(), &got))) return 0;
    return HashTokens(tokens);
}

inline uint32_t IdOf(IDirect3DVertexShader9* s) {
    UINT size = 0;
    if (FAILED(s->GetFunction(nullptr, &size)) || size < 8 || size > (1u << 20)) return 0;
    std::vector<DWORD> tokens((size + 3) / 4, 0);
    UINT got = size;
    if (FAILED(s->GetFunction(tokens.data(), &got))) return 0;
    return HashTokens(tokens);
}

inline D3D9Hooks::HookAction OnSetVs(D3D9Hooks::DeviceContext&, IDirect3DVertexShader9* s) {
    if (!s) {
        g.curVs = 0;
        return D3D9Hooks::HookAction::Continue;
    }
    auto it = g.vsHash.find(s);
    if (it == g.vsHash.end()) {
        if (g.vsHash.size() > 8192) g.vsHash.clear(); // (an address a shader left may be reused)
        it = g.vsHash.emplace(s, IdOf(s)).first;
        if (it->second == kWindowVs) LOG_INFO("[WindowBars] the window vertex shader id was seen (c3f2eb1c, unverified id)");
    }
    g.curVs = it->second;
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnSetPs(D3D9Hooks::DeviceContext&, IDirect3DPixelShader9* s) {
    if (!s) {
        g.curPs = 0;
        return D3D9Hooks::HookAction::Continue;
    }
    auto it = g.psHash.find(s);
    if (it == g.psHash.end()) {
        if (g.psHash.size() > 8192) g.psHash.clear();
        it = g.psHash.emplace(s, IdOf(s)).first;
    }
    g.curPs = it->second;
    return D3D9Hooks::HookAction::Continue;
}

// The mesh of this draw: read once, then remembered (also when it is no window, so it is not read again)
inline Mesh* MeshFor(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, double lowestY = 0.3, bool lenient = false) {
    const UINT first = off + static_cast<UINT>(bvi + static_cast<INT>(minV)) * stride;
    for (Mesh& m : g.meshes)
        if (m.vb == vb && m.off == first && m.numV == numV && m.prims == prims) return &m;
    uint64_t key = reinterpret_cast<uintptr_t>(vb) * 0x9E3779B97F4A7C15ull;
    key ^= (static_cast<uint64_t>(first) << 20) ^ (static_cast<uint64_t>(numV) << 40) ^ (static_cast<uint64_t>(prims) << 50) ^ (lenient ? 1ull : 0ull);
    key *= 0xBF58476D1CE4E5B9ull;
    if (g.turnedDown.count(key)) return &g.notWindow;
    if (g.meshes.size() >= kMaxMeshes) { // (the windows point at meshes by position, so both start over)
        g.meshes.clear();
        g.windows.clear();
        g.version++;
    }
    Mesh m;
    m.vb = vb, m.off = first, m.numV = numV, m.prims = prims, m.stride = static_cast<int>(stride);
    m.why = 1;
    if (stride >= 8 && stride <= 64 && numV >= 3 && numV <= 4096 && prims > 0 && prims <= 4000) {
        void* vp = nullptr;
        IDirect3DIndexBuffer9* ib = nullptr;
        D3DINDEXBUFFER_DESC ibd{};
        m.why = 3;
        if (SUCCEEDED(dev->GetIndices(&ib)) && ib && SUCCEEDED(ib->GetDesc(&ibd)) && ibd.Format == D3DFMT_INDEX16) m.why = 2;
        if (m.why == 2 && SUCCEEDED(vb->Lock(first, numV * stride, &vp, D3DLOCK_READONLY)) && vp) {
            m.why = 3;
            void* ip = nullptr;
            if (SUCCEEDED(ib->Lock(start * 2, prims * 3 * 2, &ip, D3DLOCK_READONLY)) && ip) {
                m.why = 4;
                std::vector<uint16_t> idx(static_cast<size_t>(prims) * 3);
                const uint16_t* src = static_cast<const uint16_t*>(ip);
                for (size_t i = 0; i < idx.size(); i++) idx[i] = src[i] >= minV ? static_cast<uint16_t>(src[i] - minV) : static_cast<uint16_t>(0xFFFF);
                m.r = WindowMask::Analyse(static_cast<const unsigned char*>(vp), stride, numV, idx.data(), prims, lowestY, lenient);
                ib->Unlock();
            }
            vb->Unlock();
        }
        if (ib) ib->Release();
    }
    if (m.r.ok) g.meshesRead++;
    else g.meshesTurnedDown++;
    // what the first meshes looked like that were turned down (a window must be among the ones this vertex shader draws)
    if (!m.r.ok && g.diagLogged < 70 && prims >= 12) {
        g.diagLogged++;
        LOG_INFO(std::format("[WindowBars] turned down ({}): stride {}, {} vertices, {} triangles, pixel shader {:08x}, box x {:.2f}..{:.2f} y {:.2f}..{:.2f} z {:.2f}..{:.2f}", m.why, stride, numV, prims, g.curPs, m.r.mn[0], m.r.mx[0], m.r.mn[1],
                             m.r.mx[1], m.r.mn[2], m.r.mx[2]));
    }
    if (!m.r.ok) { // (kept as a key only)
        if (g.turnedDown.size() >= 100000) g.turnedDown.clear();
        g.turnedDown.insert(key);
        g.notWindow = std::move(m);
        return &g.notWindow;
    }
    g.meshes.push_back(std::move(m));
    return &g.meshes.back();
}

// The box a mesh fills in its own space (positions are four int16: x y z w, position = xyz / w, as the window meshes store them)
inline Box* BoxFor(IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV) {
    const UINT first = off + static_cast<UINT>(bvi + static_cast<INT>(minV)) * stride;
    for (Box& b : g.boxes)
        if (b.vb == vb && b.off == first && b.numV == numV) return &b;
    if (g.boxes.size() >= 600) g.boxes.clear();
    Box b;
    b.vb = vb, b.off = first, b.numV = numV;
    void* vp = nullptr;
    if (stride >= 8 && stride <= 64 && numV >= 3 && numV < 20000 && SUCCEEDED(vb->Lock(first, numV * stride, &vp, D3DLOCK_READONLY)) && vp) {
        bool any = false;
        for (UINT i = 0; i < numV; i++) {
            const short* sp = reinterpret_cast<const short*>(static_cast<const unsigned char*>(vp) + static_cast<size_t>(i) * stride);
            const double w = sp[3];
            if (w == 0) continue;
            for (int k = 0; k < 3; k++) {
                const double c = sp[k] / w;
                if (!any || c < b.mn[k]) b.mn[k] = c;
                if (!any || c > b.mx[k]) b.mx[k] = c;
            }
            any = true;
        }
        vb->Unlock();
        b.ok = any;
    }
    g.boxes.push_back(b);
    return &g.boxes.back();
}

// A glass door (skinned: only world * view * projection at c188..c191, so the world comes back through the camera's inverse) or a blind (the
// model-to-world matrix at c12..c14 like a window): its box becomes a flat piece. The tests are TS3Rays's: a door is thin (at most 0.35 m), 1.5 to
// 3.2 m tall, at least 0.5 m wide and starts near the floor.
inline void HandlePlate(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, bool blind, const Mesh* dm = nullptr) {
    const Box* bx = BoxFor(vb, off, stride, bvi, minV, numV);
    if (!blind) g.plateWhy[0]++;
    if (!bx->ok) {
        if (!blind) g.plateWhy[1]++;
        return;
    }
    double dx[3];
    for (int k = 0; k < 3; k++) dx[k] = bx->mx[k] - bx->mn[k];
    int t = 0;
    for (int k = 1; k < 3; k++)
        if (dx[k] < dx[t]) t = k;
    int a = (t + 1) % 3, b = (t + 2) % 3;
    if (a == 1) std::swap(a, b); // (y, the height, is the second span when it can be)
    double p[3] = {bx->mn[0], bx->mn[1], bx->mn[2]};
    p[t] = 0.5 * (bx->mn[t] + bx->mx[t]);
    if (!blind) {
        const double tmin = dx[t], mid = std::max(dx[0], dx[2]);
        if (bx->mn[1] < -0.2 || bx->mn[1] > 1.0 || tmin > 0.35 || dx[1] < 1.5 || dx[1] > 3.2 || mid < 0.5) {
            g.plateWhy[2]++;
            return;
        }
    }
    // a glass door: only its glass area (not the frame and the solid panel under it), as the pane picture covers it
    double sa = dx[a], sb = dx[b];
    bool glassOnly = false;
    if (!blind && dm && dm->r.ok && dm->r.a == a && dm->r.b == b && dm->r.t == t) {
        const WindowMask::Result& gr = dm->r;
        if (gr.gx1 > gr.gx0 && gr.gy1 > gr.gy0) {
            p[a] += gr.gx0 * dx[a];
            p[b] += gr.gy0 * dx[b];
            sa = (gr.gx1 - gr.gx0) * dx[a];
            sb = (gr.gy1 - gr.gy0) * dx[b];
            glassOnly = true;
        }
    }
    bool moving = false;
    float o[3], u[3], v[3];
    if (blind) {
        float c[12] = {};
        dev->GetVertexShaderConstantF(12, c, 3);
        for (int k = 0; k < 3; k++) {
            const float* row = c + k * 4;
            o[k] = static_cast<float>(row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3]);
            u[k] = static_cast<float>(row[a] * dx[a]);
            v[k] = static_cast<float>(row[b] * dx[b]);
        }
    } else {
        double ivd[16];
        float c[16] = {};
        if (!CameraInverse(ivd)) {
            g.plateWhy[3]++;
            return;
        }
        moving = GetTickCount64() - CameraChangedAt() < 300; // (while it moves the camera may be a frame behind the draw: the read is a first guess)
        if (moving) g.plateWhy[4]++;
        dev->GetVertexShaderConstantF(188, c, 4); // world * view * projection, a row per register
        double pt[3][3];
        for (int q = 0; q < 3; q++)
            for (int k = 0; k < 3; k++) pt[q][k] = p[k];
        pt[1][a] += sa;
        pt[2][b] += sb;
        double w0[3] = {};
        for (int q = 0; q < 3; q++) {
            double cl[4], w4[4], pw[3];
            for (int r = 0; r < 4; r++) cl[r] = c[r * 4] * pt[q][0] + c[r * 4 + 1] * pt[q][1] + c[r * 4 + 2] * pt[q][2] + c[r * 4 + 3];
            for (int r = 0; r < 4; r++) {
                w4[r] = 0;
                for (int cc = 0; cc < 4; cc++) w4[r] += ivd[r * 4 + cc] * cl[cc];
            }
            if (std::fabs(w4[3]) < 1e-9) {
                g.plateWhy[5]++;
                return;
            }
            for (int k = 0; k < 3; k++) pw[k] = w4[k] / w4[3];
            if (q == 0) {
                for (int k = 0; k < 3; k++) w0[k] = pw[k], o[k] = static_cast<float>(pw[k]);
            } else {
                for (int k = 0; k < 3; k++) (q == 1 ? u : v)[k] = static_cast<float>(pw[k] - w0[k]);
            }
        }
    }
    const float lu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2], lv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    for (int k = 0; k < 3; k++)
        if (!std::isfinite(o[k]) || !std::isfinite(u[k]) || !std::isfinite(v[k]) || std::fabs(o[k]) > 1e5f) return;
    if (lu > 64.0f || lv > 64.0f || (!blind && (lu < 0.04f || lv < 0.04f)) || (blind && (lu < 0.0004f || lv < 0.0004f))) {
        if (!blind) g.plateWhy[6]++;
        return;
    }
    auto& list = blind ? g.blinds : g.doors;
    const float cx = o[0] + 0.5f * (u[0] + v[0]), cy = o[1] + 0.5f * (u[1] + v[1]), cz = o[2] + 0.5f * (u[2] + v[2]);
    for (const Plate& e : list) {
        const float ex = e.a[0] + 0.5f * (e.u[0] + e.v[0]) - cx, ey = e.a[1] + 0.5f * (e.u[1] + e.v[1]) - cy, ez = e.a[2] + 0.5f * (e.u[2] + e.v[2]) - cz;
        const float d2 = ex * ex + ey * ey + ez * ez;
        if (d2 < 0.1f * 0.1f || (!blind && moving && d2 < 0.5f * 0.5f)) {
            if (!blind) g.plateWhy[7]++;
            return; // (known; a door's first guess made while the camera moved is not repeated)
        }
    }
    if (!blind && !moving) { // (a read made at rest is exact: it replaces a first guess made nearby)
        for (size_t i = 0; i < list.size(); i++) {
            const Plate& e = list[i];
            const float ex = e.a[0] + 0.5f * (e.u[0] + e.v[0]) - cx, ey = e.a[1] + 0.5f * (e.u[1] + e.v[1]) - cy, ez = e.a[2] + 0.5f * (e.u[2] + e.v[2]) - cz;
            if (ex * ex + ey * ey + ez * ez < 0.5f * 0.5f) {
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    }
    if (list.size() >= 128) list.erase(list.begin());
    Plate pl;
    for (int k = 0; k < 3; k++) pl.a[k] = o[k], pl.u[k] = u[k], pl.v[k] = v[k];
    if (glassOnly) pl.mesh = static_cast<size_t>(dm - g.meshes.data());
    list.push_back(pl);
    g.version++;
    if (blind) g.blindsVersion++;
    static int logged = 0;
    if (logged < 60) {
        logged++;
        LOG_INFO(std::format("[WindowBars] {} read: {:.2f} m wide, {:.2f} m high at ({:.2f} {:.2f} {:.2f}); its box {:.2f} x {:.2f} x {:.2f} m, glass {}", blind ? "a blind" : "a glass door", std::sqrt(lu), std::sqrt(lv), cx, cy, cz,
                                dx[a], dx[b], dx[t], glassOnly ? "cut out of it by its pane picture" : "not found (the whole box is used)"));
    }
}

inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    const bool blind = g.curVs == kWindowVs && prims == 230; // (230 triangles: the blinds' mesh)
    bool door = false;
    if (g.curVs == kDoorVs) {
        // the glass of a door is the draw TS3Rays found by its pixel shader id; that id is not seen on Apex, so a blended draw counts as well
        DWORD blend = 0;
        ctx.device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
        door = true; // (every draw of the door vertex shader: the pixel shader id is not seen on Apex, so HandlePlate's tests pick the glass doors by their shape)
        // every distinct door draw once (pixel shader, triangles, blending, box): the glass of a door is among them
        static uint64_t seenDoor[40];
        static int nDoor = 0;
        const uint64_t key = (static_cast<uint64_t>(g.curPs) << 32) | (static_cast<uint64_t>(prims) << 1) | (blend != 0 ? 1u : 0u);
        bool known = false;
        for (int i = 0; i < nDoor; i++) known = known || seenDoor[i] == key;
        if (!known && nDoor < 40) {
            seenDoor[nDoor++] = key;
            IDirect3DVertexBuffer9* dvb = nullptr;
            UINT doff = 0, dstride = 0;
            double dw = 0, dh = 0, dt = 0, dminy = 0;
            if (SUCCEEDED(ctx.device->GetStreamSource(0, &dvb, &doff, &dstride)) && dvb) {
                if (const Box* bx = BoxFor(dvb, doff, dstride, bvi, minV, numV); bx->ok) {
                    dw = std::max(bx->mx[0] - bx->mn[0], bx->mx[2] - bx->mn[2]), dh = bx->mx[1] - bx->mn[1], dminy = bx->mn[1];
                    dt = std::min(bx->mx[0] - bx->mn[0], bx->mx[2] - bx->mn[2]);
                }
                dvb->Release();
            }
            LOG_INFO(std::format("[WindowBars] a draw of the door vertex shader: pixel shader {:08x}, {} triangles, {} vertices, blending {}, box {:.2f} wide {:.2f} high {:.2f} thick, lowest {:.2f}", g.curPs, prims, numV, blend != 0 ? "on" : "off", dw, dh, dt, dminy));
        }
    }
    if (!blind && !door && g.curVs != kWindowVs) return D3D9Hooks::HookAction::Continue;
    IDirect3DDevice9* dev = ctx.device;
    if (IDirect3DSurface9* rt = nullptr; SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt) {
        D3DSURFACE_DESC d{};
        const bool ok = SUCCEEDED(rt->GetDesc(&d)) && d.Width >= kMinSceneWidth && d.Width != d.Height; // the shadow map is square
        rt->Release();
        if (!ok) return D3D9Hooks::HookAction::Continue;
    } else {
        return D3D9Hooks::HookAction::Continue;
    }
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return D3D9Hooks::HookAction::Continue;
    if (blind || door) {
        // TS3Rays took a door only when enough of its mesh is open glass (the share open between 18% and 97%): a solid door is none
        Mesh* dm = nullptr;
        if (door) {
            dm = MeshFor(dev, vb, off, stride, bvi, minV, numV, start, prims, -0.2, true);
            if (!dm->r.ok) {
                vb->Release();
                return D3D9Hooks::HookAction::Continue;
            }
        }
        HandlePlate(dev, vb, off, stride, bvi, minV, numV, blind, dm);
        vb->Release();
        return D3D9Hooks::HookAction::Continue;
    }
    g.draws++;
    {
        static uint32_t seenPs[8];
        static int nSeen = 0;
        bool known = false;
        for (int i = 0; i < nSeen; i++) known = known || seenPs[i] == g.curPs;
        if (!known && nSeen < 8) {
            seenPs[nSeen++] = g.curPs;
            LOG_INFO(std::format("[WindowBars] a draw of the window vertex shader with pixel shader id {:08x} ({} triangles)", g.curPs, prims));
        }
    }
    // TS3Rays read only the glass draws (the window vertex shader with the glass pixel shader). The same here once that draw has been seen;
    // until then nothing is read, and if it never shows (another game build) every draw of the window vertex shader counts after the first few seconds
    if (g.curPs == kGlassPs && !g.glassSeen) {
        g.glassSeen = true;
        LOG_INFO("[WindowBars] the glass draw was seen (pixel shader 638e868a): only glass draws are read as windows");
    }
    if (g.curPs != kGlassPs && (g.glassSeen || g.draws < 200)) {
        vb->Release();
        return D3D9Hooks::HookAction::Continue;
    }
    Mesh* m = MeshFor(dev, vb, off, stride, bvi, minV, numV, start, prims);
    if (m->r.ok) {
        float c[12] = {};
        dev->GetVertexShaderConstantF(12, c, 3); // the model-to-world matrix, one row per register: x' = c12 . (x y z 1)
        const WindowMask::Result& r = m->r;
        double p[3] = {r.mn[0], r.mn[1], r.mn[2]};
        p[r.t] = 0.5 * (r.mn[r.t] + r.mx[r.t]);
        const double da = r.mx[r.a] - r.mn[r.a], db = r.mx[r.b] - r.mn[r.b];
        float o[3], u[3], v[3];
        bool good = true;
        for (int k = 0; k < 3; k++) {
            const float* row = c + k * 4;
            const float ok_ = static_cast<float>(row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3]);
            const float uk = static_cast<float>(row[r.a] * da), vk = static_cast<float>(row[r.b] * db);
            o[k] = ok_ + uk * r.gx0 + vk * r.gy0; // the glass area's corner
            u[k] = uk * (r.gx1 - r.gx0);
            v[k] = vk * (r.gy1 - r.gy0);
            good = good && std::isfinite(o[k]) && std::isfinite(u[k]) && std::isfinite(v[k]) && std::fabs(o[k]) < 1e5f;
        }
        const float lu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2], lv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (good && lu >= 0.04f && lu <= 64.0f && lv >= 0.04f && lv <= 64.0f) {
            const size_t mi = static_cast<size_t>(m - g.meshes.data());
            const float cx = o[0] + 0.5f * (u[0] + v[0]), cy = o[1] + 0.5f * (u[1] + v[1]), cz = o[2] + 0.5f * (u[2] + v[2]);
            Window* w = nullptr;
            for (Window& e : g.windows) {
                const float dx = e.a[0] + 0.5f * (e.u[0] + e.v[0]) - cx, dy = e.a[1] + 0.5f * (e.u[1] + e.v[1]) - cy, dz = e.a[2] + 0.5f * (e.u[2] + e.v[2]) - cz;
                if (dx * dx + dy * dy + dz * dz < 0.1f * 0.1f && e.mesh == mi) {
                    w = &e;
                    break;
                }
            }
            if (!w) {
                if (g.windows.size() >= kMaxWindows) g.windows.erase(g.windows.begin());
                g.windows.emplace_back();
                w = &g.windows.back();
                for (int k = 0; k < 3; k++) w->a[k] = o[k], w->u[k] = u[k], w->v[k] = v[k];
                w->mesh = mi;
                g.version++;
                if (g.logged < 160) {
                    g.logged++;
                    LOG_INFO(std::format("[WindowBars] window {} read: glass {:.2f} m wide, {:.2f} m high at ({:.2f} {:.2f} {:.2f}), mesh {} vertices {} triangles, {:.0f}% of its box open, pixel shader {:08x}", g.windows.size(),
                                         std::sqrt(lu), std::sqrt(lv), cx, cy, cz, numV, prims, r.openShare * 100.0f, g.curPs));
                }
            }
            w->seen = GetTickCount64();
        }
    }
    vb->Release();
    const ULONGLONG now = GetTickCount64();
    if (now - g.lastLog > 60000) {
        g.lastLog = now;
        LOG_INFO(std::format("[WindowBars] glass door draws: {} reached the shape test, {} box unreadable, {} not a door by shape, {} camera unknown, {} camera moving, {} behind the camera, {} size out of range, {} known already; {} doors in use",
                             g.plateWhy[0], g.plateWhy[1], g.plateWhy[2], g.plateWhy[3], g.plateWhy[4], g.plateWhy[5], g.plateWhy[6], g.plateWhy[7], g.doors.size()));
        LOG_INFO(std::format("[WindowBars] {} windows known; {} meshes read, {} turned down (not a window or unreadable), {} window draws seen", g.windows.size(), g.meshesRead, g.meshesTurnedDown, g.draws));
    }
    return D3D9Hooks::HookAction::Continue;
}

inline void Register(const char* name) {
    g = State{};
    D3D9Hooks::RegisterSetPixelShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DPixelShader9* s) { return OnSetPs(c, s); });
    D3D9Hooks::RegisterSetVertexShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DVertexShader9* s) { return OnSetVs(c, s); });
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT b, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, b, mn, nv, st, pr); });
}

} // namespace WindowBars
