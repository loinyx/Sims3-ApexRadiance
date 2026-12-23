#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: reads each window's real glass and bars as the game draws it.
// A draw is a window when its vertex shader has the id seen for windows on Steam 1.67.2 (FNV-1a over the shader's tokens up to the end
// token; unverified). Its vertex constants c12..c14 are the model-to-world matrix. The mesh is read once (vertex buffer, index buffer) by
// features/window_mask.h, which turns it into the glass area and a picture of the bars; the window's place in the world comes from the matrix
// at every draw. Only draws into the scene count: the shadow map and the game's small preview targets draw the same meshes with other constants.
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
constexpr uint32_t kDoorVs = 0x19C6F0B4u, kGlassPs = 0x638E868Au; // the glass door's vertex shader and the glass pixel shader (unverified ids)
constexpr size_t kMaxMeshes = 1000, kMaxWindows = 256; // (kMaxMeshes counts the meshes read as windows; those turned down are kept as keys only)
constexpr UINT kMinSceneWidth = 640; // narrower targets are previews
constexpr int kReadsPerFrame = 6;    // meshes read in one frame at most: the rest wait for the next frames, so a house seen for the first time makes no hitch

struct Mesh {
    const void* vb = nullptr;
    UINT off = 0, numV = 0, start = 0, prims = 0;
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
    Mesh notWindow;                          // what MeshFor returns for one of them, and for one still to be read
    std::vector<Window> windows;
    std::vector<Plate> doors, blinds; // glass doors (plain patches) and blinds (they cover part of a window's picture)
    std::vector<Box> boxes;
    Box noBox;
    int readsLeft = kReadsPerFrame;
    uint32_t blindsVersion = 0;
    uint32_t version = 0; // counts the windows added since the last Reset
    int draws = 0;
    bool glassSeen = false; // a draw of the window vertex shader with the glass pixel shader has been seen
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
// The list is full: the windows `keep` turns down leave it (the doors and blinds stay)
template <class Keep> inline void MakeRoom(Keep keep) {
    if (g.windows.size() >= kMaxWindows && std::erase_if(g.windows, [&](const Window& w) { return !keep(w); })) g.version++;
}
// Everything read so far is dropped: another world, or a device reset. The meshes and the shaders are known by their address, which the game may
// give to something else after that; the windows and doors point at the meshes by position, so all go together
inline void Forget() {
    g.vsHash.clear();
    g.psHash.clear();
    g.curVs = g.curPs = 0;
    g.meshes.clear();
    g.turnedDown.clear();
    g.boxes.clear();
    g.windows.clear();
    g.doors.clear();
    g.blinds.clear();
    g.version++;
    g.blindsVersion++;
}
// Once a frame (Present)
inline void NextFrame() { g.readsLeft = kReadsPerFrame; }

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

// `bytes` bytes of a buffer from `first` on, copied out so nothing is worked out while the game's buffer is locked; false when they are not all inside it
template <class Buffer, class Desc> inline bool Copy(Buffer* b, int64_t first, uint64_t bytes, std::vector<unsigned char>& out) {
    Desc d{};
    void* p = nullptr;
    if (first < 0 || bytes == 0 || FAILED(b->GetDesc(&d)) || static_cast<uint64_t>(first) + bytes > d.Size) return false;
    out.resize(static_cast<size_t>(bytes));
    if (FAILED(b->Lock(static_cast<UINT>(first), static_cast<UINT>(bytes), &p, D3DLOCK_READONLY)) || !p) return false;
    std::memcpy(out.data(), p, out.size());
    b->Unlock();
    return true;
}
inline int64_t FirstByte(UINT off, UINT stride, INT bvi, UINT minV) { return static_cast<int64_t>(off) + (static_cast<int64_t>(bvi) + minV) * stride; }

// The mesh of this draw: read once, then remembered (also when it is no window, so it is not read again)
inline Mesh* MeshFor(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, double lowestY = 0.3, bool lenient = false) {
    const int64_t from = FirstByte(off, stride, bvi, minV);
    const UINT first = static_cast<UINT>(from);
    uint64_t key = 14695981039346656037ull;
    for (const uint64_t v : {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)), static_cast<uint64_t>(first), static_cast<uint64_t>(numV), static_cast<uint64_t>(start), static_cast<uint64_t>(prims), static_cast<uint64_t>(lenient)})
        key = (key ^ v) * 1099511628211ull, key ^= key >> 32;
    if (g.turnedDown.count(key)) return &g.notWindow; // (before the list below: most draws of the door shader are no window)
    for (Mesh& m : g.meshes)
        if (m.vb == vb && m.off == first && m.numV == numV && m.start == start && m.prims == prims) return &m;
    if (g.readsLeft <= 0) return &g.notWindow; // (read at a later draw)
    g.readsLeft--;
    if (g.meshes.size() >= kMaxMeshes) { // (the windows and doors point at meshes by position, so all start over)
        g.meshes.clear();
        g.windows.clear();
        g.doors.clear();
        g.version++;
    }
    Mesh m;
    m.vb = vb, m.off = first, m.numV = numV, m.start = start, m.prims = prims;
    if (stride >= 8 && stride <= 64 && numV >= 3 && numV <= 4096 && prims > 0 && prims <= 4000) {
        IDirect3DIndexBuffer9* ib = nullptr;
        D3DINDEXBUFFER_DESC ibd{};
        std::vector<unsigned char> verts, inds;
        if (SUCCEEDED(dev->GetIndices(&ib)) && ib && SUCCEEDED(ib->GetDesc(&ibd)) && ibd.Format == D3DFMT_INDEX16 &&
            Copy<IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>(vb, from, static_cast<uint64_t>(numV) * stride, verts) &&
            Copy<IDirect3DIndexBuffer9, D3DINDEXBUFFER_DESC>(ib, static_cast<int64_t>(start) * 2, static_cast<uint64_t>(prims) * 6, inds)) {
            std::vector<uint16_t> idx(static_cast<size_t>(prims) * 3);
            std::memcpy(idx.data(), inds.data(), inds.size());
            for (uint16_t& i : idx) i = i >= minV ? static_cast<uint16_t>(i - minV) : static_cast<uint16_t>(0xFFFF);
            m.r = WindowMask::Analyse(verts.data(), stride, numV, idx.data(), prims, lowestY, lenient);
        }
        if (ib) ib->Release();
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
    const int64_t from = FirstByte(off, stride, bvi, minV);
    const UINT first = static_cast<UINT>(from);
    for (Box& b : g.boxes)
        if (b.vb == vb && b.off == first && b.numV == numV) return &b;
    if (g.readsLeft <= 0) return &g.noBox; // (read at a later draw)
    g.readsLeft--;
    if (g.boxes.size() >= 600) g.boxes.clear();
    Box b;
    b.vb = vb, b.off = first, b.numV = numV;
    std::vector<unsigned char> verts;
    if (stride >= 8 && stride <= 64 && numV >= 3 && numV < 20000 && Copy<IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>(vb, from, static_cast<uint64_t>(numV) * stride, verts)) {
        for (UINT i = 0; i < numV; i++) {
            short sp[4];
            std::memcpy(sp, verts.data() + static_cast<size_t>(i) * stride, sizeof sp);
            const double w = sp[3];
            if (w == 0) continue;
            for (int k = 0; k < 3; k++) {
                const double c = sp[k] / w;
                if (!b.ok || c < b.mn[k]) b.mn[k] = c;
                if (!b.ok || c > b.mx[k]) b.mx[k] = c;
            }
            b.ok = true;
        }
    }
    g.boxes.push_back(b);
    return &g.boxes.back();
}

// A glass door (skinned: only world * view * projection at c188..c191, so the world comes back through the camera's inverse) or a blind (the
// model-to-world matrix at c12..c14 like a window): its box becomes a flat piece. A door is thin (at most 0.35 m), 1.5 to
// 3.2 m tall, at least 0.5 m wide and starts near the floor.
inline void HandlePlate(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, bool blind, const Mesh* dm = nullptr) {
    const Box* bx = BoxFor(vb, off, stride, bvi, minV, numV);
    if (!bx->ok) return;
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
        if (bx->mn[1] < -0.2 || bx->mn[1] > 1.0 || tmin > 0.35 || dx[1] < 1.5 || dx[1] > 3.2 || mid < 0.5) return;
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
        if (!CameraInverse(ivd)) return;
        moving = GetTickCount64() - CameraChangedAt() < 300; // (while it moves the camera may be a frame behind the draw: the read is a first guess)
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
            if (std::fabs(w4[3]) < 1e-9) return;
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
    if (lu > 64.0f || lv > 64.0f || (!blind && (lu < 0.04f || lv < 0.04f)) || (blind && (lu < 0.0004f || lv < 0.0004f))) return;
    auto& list = blind ? g.blinds : g.doors;
    const float cx = o[0] + 0.5f * (u[0] + v[0]), cy = o[1] + 0.5f * (u[1] + v[1]), cz = o[2] + 0.5f * (u[2] + v[2]);
    for (const Plate& e : list) {
        const float ex = e.a[0] + 0.5f * (e.u[0] + e.v[0]) - cx, ey = e.a[1] + 0.5f * (e.u[1] + e.v[1]) - cy, ez = e.a[2] + 0.5f * (e.u[2] + e.v[2]) - cz;
        const float d2 = ex * ex + ey * ey + ez * ez;
        if (d2 < 0.1f * 0.1f || (!blind && moving && d2 < 0.5f * 0.5f)) return; // (known; a door's first guess made while the camera moved is not repeated)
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
}

inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (type != D3DPT_TRIANGLELIST) return D3D9Hooks::HookAction::Continue;
    const bool blind = g.curVs == kWindowVs && prims == 230; // (230 triangles: the blinds' mesh)
    const bool door = g.curVs == kDoorVs; // (every draw of the door vertex shader: HandlePlate's tests pick the glass doors by their shape)
    if (!blind && !door && g.curVs != kWindowVs) return D3D9Hooks::HookAction::Continue;
    if (!blind && !door && g.glassSeen && g.curPs != kGlassPs) return D3D9Hooks::HookAction::Continue; // (an ordinary object: turned down below in any case)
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
        // a door counts only when enough of its mesh is open glass (the share open between 18% and 97%): a solid door is none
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
    // Only the glass draws (the window vertex shader with the glass pixel shader) are read, once that draw has been seen; until then nothing is
    // read, and if it never shows (another game build) every draw of the window vertex shader counts after the first few seconds
    if (g.curPs == kGlassPs) g.glassSeen = true;
    else if (g.draws < 200) {
        g.draws++;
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
                if (g.windows.size() >= kMaxWindows) { // (MakeRoom drops the ones out of view; until then this one waits)
                    vb->Release();
                    return D3D9Hooks::HookAction::Continue;
                }
                g.windows.emplace_back();
                w = &g.windows.back();
                for (int k = 0; k < 3; k++) w->a[k] = o[k], w->u[k] = u[k], w->v[k] = v[k];
                w->mesh = mi;
                g.version++;
            }
            w->seen = GetTickCount64();
        }
    }
    vb->Release();
    return D3D9Hooks::HookAction::Continue;
}

inline void Register(const char* name) {
    g = State{};
    D3D9Hooks::RegisterSetPixelShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DPixelShader9* s) { return OnSetPs(c, s); });
    D3D9Hooks::RegisterSetVertexShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DVertexShader9* s) { return OnSetVs(c, s); });
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT b, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, b, mn, nv, st, pr); });
}

} // namespace WindowBars
