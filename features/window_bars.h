#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: finds the windows, the glass doors and the arches as the game draws them, and reads the shape of the light each lets in from its own meshes.
//
// Every draw of an object shader (features/object_vs.h) carries the object's place in the world, so the draws with the same place in one frame are one object:
// its glass, its frame, both faces of it. Glass is told by its vertex shader, which no other material of the game uses (features/glass_shaders.inc), so any
// window or door counts, custom content too. An object with no such glass counts only where it stands in an opening of the active lot's walls: an arch, a
// frame with nothing in it, a pane of some other see-through or painted material. features/window_mask.h turns the meshes into the open area and a picture of
// the bars. Only draws into the scene count: the shadow map and the game's small preview targets draw the same meshes with other constants.
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "hook_guard.h"
#include "object_vs.h"
#include "sun_windows.h"
#include "window_mask.h"
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace WindowBars {

#include "glass_shaders.inc"

constexpr size_t kMaxShapes = 1000, kMaxWindows = 256, kMaxMeshes = 6000, kMaxThings = 4000;
constexpr UINT kMinSceneWidth = 640; // narrower targets are previews
constexpr int kReadsPerFrame = 8;    // meshes read in one frame at most: the rest wait for the next frames, so a house seen for the first time makes no hitch
constexpr size_t kJobs = 3;          // shapes worked out at a time, each on a thread of its own (a few milliseconds, up to 15 for the largest bay)
constexpr uint32_t kThingFrames = 600; // an object not drawn for this many frames is forgotten, unless a window is known at its place

inline uint64_t Mix(uint64_t h, uint64_t v) { // (h ^ v) * 1099511628211, then ^ its upper half. The factor is 2^40 + 0x1B3: small multiplies and a shift, not the runtime's 64-bit multiply
    h ^= v;
    const uint32_t lo = static_cast<uint32_t>(h), hi = static_cast<uint32_t>(h >> 32);
    const uint64_t low = static_cast<uint64_t>(lo) * 0x1B3u;
    const uint32_t top = static_cast<uint32_t>(low >> 32) + hi * 0x1B3u + (lo << 8);
    return (static_cast<uint64_t>(top) << 32) | (static_cast<uint32_t>(low) ^ top);
}
// The keys are hashes already, their upper half folded into the lower one (or two small whole numbers: CellOf). The product's upper bits: its lowest four are
// the upper half's own and would undo that fold
struct KeyHash {
    size_t operator()(uint64_t k) const noexcept { return static_cast<uint32_t>(k) ^ ((static_cast<uint32_t>(k >> 32) * 0x9E3779B1u) >> 16); }
};
inline uint64_t HashOf(const void* p, size_t bytes, uint64_t h = 14695981039346656037ull) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (; bytes >= 8; bytes -= 8, b += 8) {
        uint64_t v;
        std::memcpy(&v, b, 8);
        h = Mix(h, v);
    }
    for (; bytes; bytes--, b++) h = Mix(h, *b);
    return h;
}

struct Shader {
    uint32_t id = 0; // FNV-1a over its tokens (0: unreadable)
    ObjectVs::Info info;
    bool portal = false, glass = false; // GlassForPortals; that or GlassForObjects
};

// An opening of the active lot's walls. kind: as the wall cut that made it (RtLampProxy::Edge::kind)
struct Site {
    SunWindows::Row row;
    uint8_t kind = 0;
};

// One mesh as the game holds it, read once
struct Mesh {
    std::vector<float> xyz;
    std::vector<uint16_t> idx;
    float mn[3] = {}, mx[3] = {};
    bool ok = false;
    uint32_t frame = 0; // last drawn
};
// The light's way through one set of meshes
struct Shape {
    uint64_t key = 0;
    std::vector<uint64_t> meshes; // sorted
    UINT prims = 0;
    WindowMask::Result r;
};

// A shape being worked out, on copies of the meshes
struct Job {
    Shape shape;
    struct In {
        Mesh m;
        bool glass, inner;
    };
    std::vector<In> parts;
    bool window = false, read = false;
    std::atomic<bool> ready{false};
};

// One window, glass door or arch in the world: its open area's bottom corner `a`, its span `u` along the wall and `v` up (metres), and its shape
struct Window {
    float a[3] = {}, u[3] = {}, v[3] = {};
    size_t mesh = 0; // its shape
    ULONGLONG read = 0;   // when it was made of what was drawn
    ULONGLONG seen = 0;
    float eye[3] = {};    // where the camera was then
    float farSeen = 0.0f; // m: the farthest the camera was while the game still drew it with these meshes
    uint64_t place = 0;   // of the object: ObjectShadows leaves its own meshes out of its shadow
    std::vector<uint64_t> others; // the meshes drawn at that very place that are not its own (a chair before it): they do cast one
    bool door = false;    // it has moving parts
    bool lot = false;     // it stands in an opening of the active lot,
    float wall = 0.0f;    // and that one's wall is this far from its glass, to the side cross(u, v) points to: a bay stands out from the wall by 0.4 m
    bool portal = false;  // its glass is the game's own for windows and doors
    ULONGLONG first = 0;  // when a window was first read at its place,
    bool carried = false; // and whether that was while the player held one off the walls: it may have been on its way
};

enum class Role : uint8_t { Solid, Glass, Clear }; // Clear: see-through, of another material
struct Piece {
    uint64_t mesh = 0;
    UINT prims = 0;
    Role role = Role::Solid;
    bool moves = false; // skinned
    bool portal = false; // GlassForPortals
    bool inner = false; // WindowMask::Part
};
// An object drawn at one place
struct Thing {
    float w[12] = {};
    uint32_t born = 0, frame = 0; // counts of frames: first and last drawn,
    uint32_t came = 0;            // and since when it was drawn in each
    bool waiting = false;         // a mesh of it is still to be read, or cannot be
    bool portal = false;
    uint64_t pane = 0;            // the glass that made it one, and since when it is not drawn though its place is on the screen
    ULONGLONG paneless = 0, paneSeen = 0; // (and when, and from where, it last was)
    float paneEye[3] = {};
    std::vector<Piece> pieces;    // drawn in that frame
    uint64_t sum = 0;             // of them, in any order
    uint64_t was = 0;             // that sum in the frame before,
    ULONGLONG since = 0;          // and since when it is that
    uint64_t done = 0;            // what was last made of it: that sum and the openings
    int window = -1;              // the window that gave (its place in the list may have changed since),
    size_t shape = 0;             // and its shape: the finer and the coarser model of a window have one place
    std::vector<int> sites;       // the openings it stands in (a wide one has several, a tile each)
    std::vector<uint64_t> shut;   // the meshes that were seen to let no light in, sorted
    uint64_t wants = 0, wantsSum = 0; // the shape it waits for, and `done` as it would be then
    uint32_t again = 0;           // drawn in part: the frame it is looked at again
    ULONGLONG lacking = 0;        // since when one of its window's meshes is not drawn though its place is on the screen
};

constexpr uint8_t kGlass = 1, kShut = 2; // a window or a door with the game's window glass; an object with no way through it

// The last shaders bound, by address, in front of State's maps
struct NearVs {
    const void* at = nullptr;
    const Shader* is = nullptr; // (in State::shaders; null: unreadable)
};
struct NearPs {
    const void* at = nullptr;
    uint32_t hash = 0;
};
inline size_t NearOf(const void* p) { return (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)) * 0x9E3779B1u) >> 24; }

struct State {
    // Each shader known is held by a reference: an address it left would be given to another one, which would then be taken for it
    std::unordered_map<IDirect3DVertexShader9*, Shader> shaders;
    std::unordered_map<IDirect3DPixelShader9*, uint32_t> psHash;
    NearVs nearVs[256];
    NearPs nearPs[256];
    const Shader* cur = nullptr;
    uint32_t curPs = 0;
    IDirect3DVertexShader9* curVsPtr = nullptr; // the shader `cur` tells of
    bool sceneRt = false;                       // the target now set is the scene's
    uint32_t frame = 1;
    std::unordered_map<uint64_t, Mesh, KeyHash> meshes;
    std::unordered_map<uint64_t, Thing, KeyHash> things; // by place
    std::vector<Shape> shapes;
    std::vector<std::shared_ptr<Job>> jobs;
    std::unordered_set<uint64_t, KeyHash> shapeless; // sets of meshes that let no light in, by key
    std::vector<Window> windows;
    std::vector<Site> sites;
    std::vector<uint8_t> siteIs; // what was found in each: kGlass, kShut
    ULONGLONG sitesAt = 0;
    std::unordered_set<uint64_t, KeyHash> siteCells; // the squares of 1 m round them
    uint32_t sitesVersion = 0;
    float vp[4][4] = {}; // the camera: clip = vp x world, rows
    bool vpKnown = false;
    uint32_t eyeFrame = ~0u; // the frame `eye` is of
    float eye[3] = {};
    int readsLeft = kReadsPerFrame;
    uint32_t version = 0; // another number each time the windows change
    bool inHand = false;  // the player holds a window off the walls (NextFrame)
};
inline State g;

inline const std::vector<Window>& Windows() { return g.windows; }
// Once a frame: the camera the frame is drawn by
inline void NoteCamera(const float vp[4][4], const float cam[3]) { std::memcpy(g.vp, vp, sizeof g.vp), g.vpKnown = true, std::memcpy(g.eye, cam, sizeof g.eye), g.eyeFrame = g.frame; }
constexpr ULONGLONG kCarriedMs = 60000; // a window held off the walls for longer was put there
// Whether the game has drawn it in the frame that goes on
inline bool DrawnNow(const Window& w) {
    const auto t = g.things.find(w.place);
    return t != g.things.end() && t->second.frame == g.frame;
}
// Whether a mesh drawn at a window's place is a part of it
inline bool Owns(const Window& w, uint64_t mesh) { return std::find(w.others.begin(), w.others.end(), mesh) == w.others.end(); }
inline const WindowMask::Result& MeshOf(const Window& w) { return g.shapes[w.mesh].r; }
inline SunWindows::Row RowOf(const Window& w) {
    SunWindows::Row row;
    for (int k = 0; k < 3; k++) row.a[k] = w.a[k], row.u[k] = w.u[k], row.v[k] = w.v[k];
    return row;
}
// Its glass moved into the plane of its wall
inline SunWindows::Row InWall(const Window& w) { return SunWindows::Moved(RowOf(w), w.wall); }
inline UINT MeshPrims(const Window& w) { return g.shapes[w.mesh].prims; } // the triangles of the meshes a window was read from (more = the nearer, finer model)
inline uint64_t ShapeKey(int window) { return window < 0 ? 0 : g.shapes[g.windows[static_cast<size_t>(window)].mesh].key; }
inline uint32_t Version() { return g.version; }
inline const Shader* Cur() { return g.cur; } // the vertex shader bound now (null: none or unreadable)
inline uint32_t CurVs() { return g.cur ? g.cur->id : 0; }
inline uint32_t CurPs() { return g.curPs; }
inline IDirect3DVertexShader9* CurVsPtr() { return g.curVsPtr; }
inline bool SceneTarget() { return g.sceneRt; }
// A new generation of the same lot: the windows the lot still has keep what was read of them (a window the game is not drawing, one on a hidden storey, would
// be lost), the others leave the list until they are drawn again
template <class Keep> inline void KeepWindows(Keep keep) {
    if (std::erase_if(g.windows, [&](const Window& w) { return !keep(w); })) g.version++;
}
// Once a frame: what was read of a window on its way goes as soon as it is drawn there no more, but for the place it was set in (ofLot: in an opening of the
// lot, or another lot's). So does the place one was taken from that a new one overlaps: with two squares and moved by one, its middle is still in an opening.
// moving: the player is moving one now; its new place is known by its glass in the first frame, before it is read
template <class OfLot> inline void LetGoMoved(ULONGLONG now, bool moving, OfLot ofLot) {
    bool any = false;
    for (Window& w : g.windows) {
        if (w.carried && now - w.first > kCarriedMs) w.carried = false;
        any |= w.carried;
    }
    static std::vector<const Thing*> newly;
    newly.clear();
    if (moving)
        for (const auto& [place, t] : g.things)
            if (t.frame == g.frame && t.came == g.frame && t.pane) newly.push_back(&t);
    if (!any && !moving) return;
    const auto over = [&](const Window& w) {
        const auto stood = g.things.find(w.place);
        for (const Thing* t : newly) {
            const std::vector<uint64_t>& own = g.shapes[w.mesh].meshes;
            if (stood == g.things.end() || std::find(own.begin(), own.end(), t->pane) == own.end()) continue;
            const float* a = stood->second.w;
            const float* b = t->w;
            SunWindows::Row on = RowOf(w);
            bool turned = false;
            for (int i = 0; i < 3; i++) {
                on.a[i] += b[4 * i + 3] - a[4 * i + 3];
                for (int k = 0; k < 3; k++) turned |= std::fabs(b[4 * i + k] - a[4 * i + k]) > 0.01f;
            }
            if (!turned && SunWindows::Overlap(on, RowOf(w))) return true;
        }
        return std::any_of(g.windows.begin(), g.windows.end(), [&](const Window& v) {
            return moving && now - v.first < 2000 && v.portal == w.portal && v.place != w.place && DrawnNow(v) && SunWindows::Overlap(RowOf(v), RowOf(w));
        });
    };
    std::vector<uint64_t> gone;
    for (const Window& w : g.windows)
        if (!DrawnNow(w) && ((w.carried && !ofLot(w)) || over(w))) gone.push_back(w.place);
    if (!gone.empty()) KeepWindows([&](const Window& w) { return std::find(gone.begin(), gone.end(), w.place) == gone.end(); });
}
// The list is full: the windows `keep` turns down leave it
template <class Keep> inline void MakeRoom(Keep keep) {
    if (g.windows.size() >= kMaxWindows && std::erase_if(g.windows, [&](const Window& w) { return !keep(w); })) g.version++;
}
inline uint64_t CellOf(float x, float z) { return static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(x)))) << 32 | static_cast<uint32_t>(static_cast<int32_t>(std::floor(z))); }
// The openings of the active lot's walls
inline void SetSites(std::vector<Site> sites) {
    std::vector<uint8_t> is(sites.size(), 0); // (what stands in an opening whose wall is cut away now is not drawn to be read again)
    for (size_t i = 0; i < sites.size(); i++)
        for (size_t j = 0; j < g.sites.size(); j++)
            if (g.siteIs[j] == kShut && g.sites[j].kind == sites[i].kind && std::memcmp(&g.sites[j].row, &sites[i].row, sizeof sites[i].row) == 0) is[i] = kShut;
    g.sites = std::move(sites);
    g.siteIs = std::move(is);
    g.sitesAt = GetTickCount64();
    g.siteCells.clear();
    for (const Site& s : g.sites) { // (a model's origin stands up to half a square off the wall and at one end of it)
        const float r = 0.5f * std::sqrt(s.row.u[0] * s.row.u[0] + s.row.u[2] * s.row.u[2]) + 1.2f, x = s.row.a[0] + 0.5f * s.row.u[0], z = s.row.a[2] + 0.5f * s.row.u[2];
        for (float i = std::floor(x - r); i <= x + r; i += 1.0f)
            for (float j = std::floor(z - r); j <= z + r; j += 1.0f) g.siteCells.insert(CellOf(i, j));
    }
    g.sitesVersion++;
}
// Whether what stands in the i-th of them was read and lets no light through (a bookcase that is a door, in an arch)
inline bool Shut(size_t i) { return i < g.siteIs.size() && g.siteIs[i] == kShut; }
inline void LetGoVs() {
    for (auto& [s, is] : g.shaders) s->Release();
    g.shaders.clear();
    for (NearVs& e : g.nearVs) e = NearVs{};
}
inline void LetGoPs() {
    for (auto& [s, hash] : g.psHash) s->Release();
    g.psHash.clear();
    for (NearPs& e : g.nearPs) e = NearPs{};
}
// Everything read so far is dropped: another world, or a device reset. The meshes are known by their address, which the game may give to something else
// after that; the windows point at the shapes by position, so all go together
inline void Forget() {
    LetGoVs(), LetGoPs();
    const uint32_t version = g.version, sitesVersion = g.sitesVersion;
    g = State{};
    g.version = version + 1, g.sitesVersion = sitesVersion + 1;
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
template <class S> inline std::vector<DWORD> TokensOf(S* sh) {
    UINT size = 0;
    if (!sh || FAILED(sh->GetFunction(nullptr, &size)) || size < 8 || size > (1u << 20)) return {};
    std::vector<DWORD> t((size + 3) / 4, 0);
    if (FAILED(sh->GetFunction(t.data(), &size))) t.clear();
    return t;
}

// (functions of their own: what they need for their vectors would be set up at every shader the game binds)
__declspec(noinline) inline const Shader* LearnVs(IDirect3DVertexShader9* s) {
    auto it = g.shaders.find(s);
    if (it == g.shaders.end()) {
        if (g.shaders.size() > 8192) LetGoVs();
        Shader n;
        if (const std::vector<DWORD> t = TokensOf(s); !t.empty()) {
            static_assert(sizeof(DWORD) == sizeof(uint32_t));
            n.id = HashTokens(t);
            n.info = ObjectVs::Analyse(reinterpret_cast<const uint32_t*>(t.data()), t.size());
            n.portal = std::binary_search(std::begin(kPortalGlass), std::end(kPortalGlass), n.id);
            n.glass = n.portal || std::binary_search(std::begin(kObjectGlass), std::end(kObjectGlass), n.id);
        }
        it = g.shaders.emplace(s, n).first;
        s->AddRef();
    }
    return it->second.id ? &it->second : nullptr;
}
inline D3D9Hooks::HookAction OnSetVs(D3D9Hooks::DeviceContext&, IDirect3DVertexShader9* s) {
    g.curVsPtr = s;
    if (!s) {
        g.cur = nullptr;
        return D3D9Hooks::HookAction::Continue;
    }
    NearVs& e = g.nearVs[NearOf(s)];
    if (e.at != s) {
        const Shader* const is = LearnVs(s); // (first: it may empty the table)
        e.at = s, e.is = is;
    }
    g.cur = e.is;
    return D3D9Hooks::HookAction::Continue;
}

__declspec(noinline) inline uint32_t LearnPs(IDirect3DPixelShader9* s) {
    auto it = g.psHash.find(s);
    if (it == g.psHash.end()) {
        if (g.psHash.size() > 8192) LetGoPs();
        const std::vector<DWORD> t = TokensOf(s);
        it = g.psHash.emplace(s, t.empty() ? 0u : HashTokens(t)).first;
        s->AddRef();
    }
    return it->second;
}
inline D3D9Hooks::HookAction OnSetPs(D3D9Hooks::DeviceContext&, IDirect3DPixelShader9* s) {
    if (!s) {
        g.curPs = 0;
        return D3D9Hooks::HookAction::Continue;
    }
    NearPs& e = g.nearPs[NearOf(s)];
    if (e.at != s) {
        const uint32_t hash = LearnPs(s);
        e.at = s, e.hash = hash;
    }
    g.curPs = e.hash;
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnSetRt(D3D9Hooks::DeviceContext&, DWORD index, IDirect3DSurface9* surf) {
    if (index != 0) return D3D9Hooks::HookAction::Continue;
    D3DSURFACE_DESC d{};
    g.sceneRt = surf && SUCCEEDED(surf->GetDesc(&d)) && d.Width >= kMinSceneWidth && d.Width != d.Height && (d.Usage & D3DUSAGE_RENDERTARGET) != 0; // (the shadow maps are square)
    return D3D9Hooks::HookAction::Continue;
}

// The number a vertex buffer is known by, for the game may give the address of one it let go to a new one. It hangs on the buffer as an object of its own:
// of plain private data the RTX Remix bridge keeps a pointer it has freed already and frees again at each read, and the game's memory breaks
struct BufferTag final : IUnknown {
    explicit BufferTag(uint32_t number) : id(number) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override { return out ? (*out = nullptr, E_NOINTERFACE) : E_POINTER; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs;
        if (!left) delete this;
        return left;
    }
    const uint32_t id;
    std::atomic<ULONG> refs{1};
};
inline uint32_t BufferId(IDirect3DVertexBuffer9* vb) {
    static const GUID kTag = {0x7d0c1f52, 0x91b4, 0x4a6e, {0x8e, 0x2b, 0x40, 0x5d, 0xc3, 0x17, 0xa9, 0x66}};
    static uint32_t s_last = 0;
    IUnknown* held = nullptr;
    DWORD size = sizeof held;
    if (SUCCEEDED(vb->GetPrivateData(kTag, &held, &size)) && held) {
        const uint32_t id = static_cast<BufferTag*>(held)->id;
        held->Release();
        return id;
    }
    auto* tag = new BufferTag(++s_last);
    const uint32_t id = SUCCEEDED(vb->SetPrivateData(kTag, static_cast<IUnknown*>(tag), sizeof(IUnknown*), D3DSPD_IUNKNOWN)) ? tag->id : 0;
    tag->Release(); // (the buffer holds it now)
    return id;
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
inline uint64_t PieceKey(IDirect3DVertexBuffer9* vb, int64_t first, UINT numV, UINT start, UINT prims) {
    const uint32_t tag = BufferId(vb);
    uint64_t h = 14695981039346656037ull;
    for (const uint64_t v : {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)), static_cast<uint64_t>(first), static_cast<uint64_t>(numV), static_cast<uint64_t>(start), static_cast<uint64_t>(prims), static_cast<uint64_t>(tag)}) h = Mix(h, v);
    return h;
}

// The triangles of this draw in the model's own space (a vertex starts with four int16, x y z w, the position is xyz / w)
inline void ReadMesh(IDirect3DDevice9* dev, IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, UINT start, UINT prims, Mesh& m) {
    if (stride < 8 || stride > 128 || numV < 3 || numV > 65535 || prims == 0 || prims > 30000) return;
    IDirect3DIndexBuffer9* ib = nullptr;
    D3DINDEXBUFFER_DESC ibd{};
    std::vector<unsigned char> verts, inds;
    if (SUCCEEDED(dev->GetIndices(&ib)) && ib && SUCCEEDED(ib->GetDesc(&ibd)) && ibd.Format == D3DFMT_INDEX16 &&
        Copy<IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>(vb, FirstByte(off, stride, bvi, minV), static_cast<uint64_t>(numV) * stride, verts) &&
        Copy<IDirect3DIndexBuffer9, D3DINDEXBUFFER_DESC>(ib, static_cast<int64_t>(start) * 2, static_cast<uint64_t>(prims) * 6, inds)) {
        m.xyz.resize(static_cast<size_t>(numV) * 3);
        for (UINT i = 0; i < numV; i++) {
            short p[4];
            std::memcpy(p, verts.data() + static_cast<size_t>(i) * stride, sizeof p);
            for (int k = 0; k < 3; k++) {
                const float c = static_cast<float>(p[k]) / (p[3] ? static_cast<float>(p[3]) : 1.0f);
                m.xyz[static_cast<size_t>(i) * 3 + k] = c;
                if (i == 0 || c < m.mn[k]) m.mn[k] = c;
                if (i == 0 || c > m.mx[k]) m.mx[k] = c;
            }
        }
        m.idx.resize(static_cast<size_t>(prims) * 3);
        std::memcpy(m.idx.data(), inds.data(), inds.size());
        m.ok = true;
        for (uint16_t& i : m.idx) {
            m.ok = m.ok && i >= minV && i - minV < numV;
            i = static_cast<uint16_t>(i - minV);
        }
    }
    if (ib) ib->Release();
    if (!m.ok) m.xyz.clear(), m.idx.clear();
}

inline void ToWorld(const float w[12], const float p[3], float at, float out[3]) { // at: 1 a point, 0 a direction
    for (int k = 0; k < 3; k++) out[k] = w[k * 4] * p[0] + w[k * 4 + 1] * p[1] + w[k * 4 + 2] * p[2] + w[k * 4 + 3] * at;
}

// The openings an object stands in: its box spans most of them, and it sticks out of the wall's plane on both sides. (Every window, door and arch of the game
// and the Store does, by 8 cm and more; what hangs before a wall, a curtain, goes 5 cm past the plane at most)
constexpr float kPast = 0.065f;
inline void FindSites(Thing& t) {
    t.sites.clear();
    static std::vector<std::array<float, 3>> corner; // its meshes' boxes in the world
    corner.clear();
    float y0 = 1e9f, y1 = -1e9f;
    for (const Piece& p : t.pieces) {
        const Mesh& m = g.meshes[p.mesh];
        if (!m.ok) continue;
        for (int c = 0; c < 8; c++) {
            const float q[3] = {c & 1 ? m.mx[0] : m.mn[0], c & 2 ? m.mx[1] : m.mn[1], c & 4 ? m.mx[2] : m.mn[2]};
            float* o = corner.emplace_back().data();
            ToWorld(t.w, q, 1.0f, o);
            y0 = std::min(y0, o[1]), y1 = std::max(y1, o[1]);
        }
    }
    for (size_t i = 0; i < g.sites.size(); i++) {
        const Site& s = g.sites[i];
        const float x = s.row.a[0] + 0.5f * s.row.u[0] - t.w[3], z = s.row.a[2] + 0.5f * s.row.u[2] - t.w[11];
        if (x * x + z * z > 64.0f) continue;
        const float lu = std::sqrt(s.row.u[0] * s.row.u[0] + s.row.u[2] * s.row.u[2]), lv = std::fabs(s.row.v[1]);
        if (!(lu > 1e-3f) || !(lv > 1e-3f) || y1 <= s.row.a[1] || y0 >= s.row.a[1] + lv) continue; // (another storey)
        const float ux = s.row.u[0] / lu, uz = s.row.u[2] / lu;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const auto& o : corner) {
            const float dx = o[0] - s.row.a[0], dz = o[2] - s.row.a[2], at[3] = {dx * ux + dz * uz, o[1] - s.row.a[1], dz * ux - dx * uz};
            for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], at[k]), hi[k] = std::max(hi[k], at[k]);
        }
        const float w = std::min(hi[0], lu) - std::max(lo[0], 0.0f), h = std::min(hi[1], lv) - std::max(lo[1], 0.0f);
        // (a diagonal wall's model lies askew in its own box, which is then too thick to say anything)
        if (w > 0.6f * lu && h > 0.5f * lv && lo[2] < -kPast && hi[2] > kPast) t.sites.push_back(static_cast<int>(i));
    }
}

// Which openings the windows read at a place stand in
inline void InLot(const Thing& t, uint64_t place) {
    for (Window& w : g.windows) {
        if (w.place != place) continue;
        w.lot = !t.sites.empty(), w.wall = 0.0f;
        float best = 1.5f;
        const SunWindows::Row row = RowOf(w);
        for (const int i : t.sites)
            if (const float d = SunWindows::Between(row, g.sites[i].row); std::fabs(d) < best) best = std::fabs(d), w.wall = d;
    }
}

// Which of the meshes drawn at one place are the window, door or arch there. Something else can have the very same matrix: a curtain hung on that square of
// wall, a chair or a counter that stands on the floor before it (a model's origin is the middle of its square). A window's meshes go through the plane of its
// glass (of the wall, for one without glass), or end at it: the inner and the outer face of a frame are often two. A thing that stands in the square is on the
// origin's side only, and reaches far into it. (A bay's glass stands before the wall: what goes through the wall itself is the window's too.) What hangs right on the window counts as a part of it: seen from the sun it covers the glass the same way
constexpr float kTouch = 0.05f, kDeep = 0.26f; // m: nearer to the plane than this it touches it; furniture reaches farther than this
inline bool OwnPieces(const Thing& t, uint64_t place, std::vector<Piece>& own, std::vector<uint64_t>& others) {
    double d[2] = {1, 0}, at = 0.0; // the plane: q.z d0 - q.x d1 = at, in the model's own space
    const auto across = [&](const Mesh& m, double& lo, double& hi) {
        for (size_t v = 0; v + 2 < m.xyz.size(); v += 3) {
            const double q = m.xyz[v + 2] * d[0] - m.xyz[v] * d[1];
            lo = std::min(lo, q), hi = std::max(hi, q);
        }
    };
    const auto plane = [&](const float a[3], const float u[3]) {
        const double l = std::sqrt(u[0] * u[0] + u[2] * u[2]), n[2] = {-u[2] / l, u[0] / l}; // the wall's normal in the world, and then in the model's space
        d[0] = t.w[2] * n[0] + t.w[10] * n[1], d[1] = -(t.w[0] * n[0] + t.w[8] * n[1]);
        at = n[0] * (a[0] - t.w[3]) + n[1] * (a[2] - t.w[11]);
    };
    const bool drawn = t.portal ? std::any_of(t.pieces.begin(), t.pieces.end(), [](const Piece& p) { return p.portal; }) : !t.sites.empty();
    if (!drawn) { // the window itself is not drawn now (its wall is cut away): the one known here tells which of the others are not its own
        const auto w = std::find_if(g.windows.begin(), g.windows.end(), [&](const Window& o) { return o.place == place; });
        if (w == g.windows.end()) return false;
        plane(w->a, w->u);
    } else if (t.portal) {
        constexpr double kD = 0.70710678118654752, kDirs[4][2] = {{1, 0}, {0, 1}, {kD, -kD}, {kD, kD}};
        double thin = 1e30, best[2] = {1, 0};
        for (const auto& c : kDirs) {
            d[0] = c[0], d[1] = c[1];
            double lo = 1e30, hi = -1e30;
            for (const Piece& p : t.pieces)
                if (p.portal) across(g.meshes[p.mesh], lo, hi);
            if (hi >= lo && hi - lo < thin - 1e-4) thin = hi - lo, at = 0.5 * (lo + hi), best[0] = c[0], best[1] = c[1];
        }
        if (!(thin < 1e29)) return false;
        d[0] = best[0], d[1] = best[1];
    } else {
        plane(g.sites[t.sites[0]].row.a, g.sites[t.sites[0]].row.u);
    }
    const double side = at > 0.1 ? -1.0 : at < -0.1 ? 1.0 : 0.0; // the origin's
    double wall = at;
    if (!t.sites.empty()) {
        const float* a = g.sites[t.sites[0]].row.a;
        const double p[3] = {a[0] - t.w[3], a[1] - t.w[7], a[2] - t.w[11]};
        wall = (t.w[2] * p[0] + t.w[6] * p[1] + t.w[10] * p[2]) * d[0] - (t.w[0] * p[0] + t.w[4] * p[1] + t.w[8] * p[2]) * d[1];
    }
    double out = 0.0, in = 0.0;
    own.clear(), others.clear();
    for (const Piece& p : t.pieces) {
        double lo = 1e30, hi = -1e30;
        across(g.meshes[p.mesh], lo, hi);
        const double a = side < 0.0 ? at - hi : lo - at, b = side < 0.0 ? at - lo : hi - at, touch = p.role == Role::Solid ? kTouch : 0.12;
        const bool through = lo < wall - kPast && hi > wall + kPast, mine = through || p.portal || (p.role == Role::Glass && !t.portal) || (a < -kPast && b > kPast) || (a < touch && b > -touch && (side == 0.0 || b < kDeep));
        if (mine) own.push_back(p), own.back().inner = side != 0.0 && a > -kPast && !through, out = std::min(out, a), in = std::max(in, b);
        else others.push_back(p.mesh);
    }
    return drawn && !own.empty() && (t.portal || (out < -kPast && in > kPast));
}
// Whether a mesh's middle is well on the screen, where the game would draw it if it were there
inline bool OnScreen(const Thing& t, uint64_t mesh) {
    const auto m = g.meshes.find(mesh);
    if (!g.vpKnown || m == g.meshes.end() || !m->second.ok) return false;
    const float q[3] = {0.5f * (m->second.mn[0] + m->second.mx[0]), 0.5f * (m->second.mn[1] + m->second.mx[1]), 0.5f * (m->second.mn[2] + m->second.mx[2])};
    float p[3], h[4];
    ToWorld(t.w, q, 1.0f, p);
    for (int i = 0; i < 4; i++) h[i] = g.vp[i][0] * p[0] + g.vp[i][1] * p[1] + g.vp[i][2] * p[2] + g.vp[i][3];
    return h[3] > 0.1f && std::fabs(h[0]) < 0.9f * h[3] && std::fabs(h[1]) < 0.9f * h[3] && h[2] > 0.0f;
}

inline bool Within(const std::vector<uint64_t>& few, const std::vector<uint64_t>& all) { return std::includes(all.begin(), all.end(), few.begin(), few.end()); }

inline size_t FindShape(uint64_t key) { return static_cast<size_t>(std::find_if(g.shapes.begin(), g.shapes.end(), [&](const Shape& s) { return s.key == key; }) - g.shapes.begin()); }
inline void StartJob(uint64_t key, const std::vector<uint64_t>& meshes, UINT prims, const std::vector<Piece>& own, bool glass, bool window) {
    auto job = std::make_shared<Job>();
    job->shape.key = key, job->shape.meshes = meshes, job->shape.prims = prims, job->window = window;
    for (const Piece& p : own)
        if (p.role != Role::Clear || !glass) job->parts.push_back({g.meshes[p.mesh], p.role != Role::Solid, p.inner}); // (else frost or dust on the glass)
    g.jobs.push_back(job);
    const bool started = HookGuard::StartPooled("Window shapes", [job] {
        struct Ready { // (also when it runs out of memory: the slot is free again, and the window's turn comes back)
            Job& j;
            ~Ready() { j.ready.store(true, std::memory_order_release); }
        } const ready{*job};
        std::vector<WindowMask::Part> parts;
        for (const auto& [m, isGlass, inner] : job->parts) parts.push_back({m.xyz.data(), m.xyz.size() / 3, m.idx.data(), m.idx.size() / 3, isGlass, inner});
        job->shape.r = WindowMask::Read(parts, job->window);
        job->read = true;
    });
    if (!started) g.jobs.pop_back();
}
inline void TakeShapes() {
    for (const auto& job : g.jobs) {
        if (!job->ready.load(std::memory_order_acquire) || !job->read) continue;
        if (!job->shape.r.ok()) {
            if (g.shapeless.size() > 20000) g.shapeless.clear();
            g.shapeless.insert(job->shape.key);
            continue;
        }
        if (g.shapes.size() >= kMaxShapes) g.shapes.clear(), g.windows.clear(), g.version++; // (the windows point at shapes by position)
        g.shapes.push_back(std::move(job->shape));
    }
    std::erase_if(g.jobs, [](const auto& job) { return job->ready.load(std::memory_order_acquire); });
}

// Whether what was last drawn at `seen` went with a change of the lot, or while the camera stood still: it was sold. (Else the camera came nearer or went away,
// and the game draws another of its models: some far ones have no glass)
inline bool WithTheLot(ULONGLONG seen, const float eye[3], ULONGLONG now) {
    const float d[3] = {eye[0] - g.eye[0], eye[1] - g.eye[1], eye[2] - g.eye[2]};
    return now - g.sitesAt < 5000 && (seen < g.sitesAt + 1000 || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 1e-6f);
}
// It was drawn as it is now well before the lot changed: it replaced nothing then (the far model of a window, as the player builds with the camera far out).
// The lot may be read some time after what was bought is first drawn
inline bool Stood(const Thing& t) { return t.since + 3000 < g.sitesAt; }

// An arch, a gate or a bookcase put where a window or a glass door stood has its very place, and is none itself: the glass is not drawn there any more though it
// would be on the screen, and the walls changed just now or hold an arch there (a coarser model of a window may well come without its glass)
inline void NoteGlassGone(uint64_t place, Thing& t, ULONGLONG now) {
    if (!t.portal) return;
    if (std::any_of(t.pieces.begin(), t.pieces.end(), [](const Piece& p) { return p.portal; })) return void((t.paneless = 0, t.paneSeen = now, std::memcpy(t.paneEye, g.eye, sizeof g.eye)));
    if (!OnScreen(t, t.pane)) return void(t.paneless = 0);
    FindSites(t); // (what replaced it goes through the wall itself: a chair in the square of a window whose wall is cut away does not)
    const bool changed = (!Stood(t) && WithTheLot(t.paneSeen, t.paneEye, now)) || std::any_of(t.sites.begin(), t.sites.end(), [](int i) { return g.sites[i].kind == RtLampProxy::kArchCut; });
    if (!changed || t.sites.empty()) return void(t.paneless = 0);
    if (!t.paneless) t.paneless = now;
    if (now - t.paneless < 250) return;
    t.portal = false, t.pane = 0, t.paneless = 0;
    t.shut.clear(), t.done = t.wants = t.wantsSum = 0;
    if (std::erase_if(g.windows, [&](const Window& w) { return w.portal && w.place == place; })) g.version++;
}

// What was drawn of an object in the frame that ends: its window is found again, or made
inline void Seen(Window& w, ULONGLONG now) {
    w.seen = now, std::memcpy(w.eye, g.eye, sizeof w.eye);
    if (g.eyeFrame != g.frame) return; // (as a world comes in, windows are drawn before the first camera is known)
    float d2 = 0.0f; // (the game draws one window with a finer or a coarser mesh by its distance)
    for (int k = 0; k < 3; k++) d2 += (w.a[k] + 0.5f * (w.u[k] + w.v[k]) - g.eye[k]) * (w.a[k] + 0.5f * (w.u[k] + w.v[k]) - g.eye[k]);
    w.farSeen = std::max(w.farSeen, std::sqrt(d2));
}
// Whether a mesh of it that is missing in full view was taken away (a curtain, sold): the camera is well nearer than the game still drew it from, or has not
// moved since. Else the camera went away, and the game draws a coarser model of the window made of some of the same meshes
inline bool TakenAway(const Window& w) {
    float d2 = 0.0f, moved = 0.0f;
    for (int k = 0; k < 3; k++) {
        const float d = w.a[k] + 0.5f * (w.u[k] + w.v[k]) - g.eye[k], m = w.eye[k] - g.eye[k];
        d2 += d * d, moved += m * m;
    }
    return moved < 1e-6f || d2 < 0.64f * w.farSeen * w.farSeen;
}
inline void Settle(uint64_t place, Thing& t, ULONGLONG now) {
    if (t.sum != t.was) t.was = t.sum, t.since = now;
    NoteGlassGone(place, t, now);
    const uint64_t done = Mix(t.sum, g.sitesVersion) | 1u;
    const bool there = t.window >= 0 && t.window < static_cast<int>(g.windows.size()) && g.windows[t.window].place == place && g.windows[t.window].mesh == t.shape;
    const auto seen = [&](Window& w) {
        if (t.lacking) w.seen = now; // (all of it was last seen from where it says)
        else Seen(w, now);
    };
    if (t.done == done && (t.window < 0 || there)) { // (it is drawn whole)
        t.lacking = 0;
        if (there) Seen(g.windows[t.window], now);
        return;
    }
    if (t.wantsSum == done) { // (nothing new to say before its shape is there, or its turn has come)
        if (t.wants && g.jobs.size() >= kJobs && !g.shapeless.count(t.wants) && FindShape(t.wants) == g.shapes.size()) return;
        if (!t.wants && g.frame < t.again && (there || t.window < 0)) {
            if (there) seen(g.windows[t.window]);
            return;
        }
    }
    FindSites(t);
    std::vector<Piece> own;
    std::vector<uint64_t> others;
    const bool isWindow = OwnPieces(t, place, own, others);
    for (Window& w : g.windows)
        if (w.place == place)
            for (const uint64_t m : others)
                if (Owns(w, m) && w.others.size() < 256) w.others.push_back(m), g.version++;
    if (!isWindow) return void((t.window = -1, t.done = done));
    std::sort(own.begin(), own.end(), [](const Piece& a, const Piece& b) { return a.mesh < b.mesh; });
    std::vector<uint64_t> meshes;
    uint64_t key = 14695981039346656037ull;
    bool glass = false, door = false;
    UINT prims = 0;
    for (const Piece& p : own) meshes.push_back(p.mesh), key = Mix(Mix(key, p.mesh), static_cast<uint64_t>(p.role)), prims += p.prims, glass |= p.role == Role::Glass, door |= p.moves;
    // drawn as before; or in part, the rest being out of the camera's sight. A mesh that is missing in full view is gone: the curtain was sold
    int part = -1;
    bool gone = false;
    for (size_t i = 0; i < g.windows.size(); i++) {
        if (g.windows[i].place != place) continue;
        const std::vector<uint64_t>& all = g.shapes[g.windows[i].mesh].meshes;
        if (all == meshes) return void((InLot(t, place), Seen(g.windows[i], now), t.window = static_cast<int>(i), t.shape = g.windows[i].mesh, t.done = done, t.lacking = 0));
        if (!Within(meshes, all)) continue;
        part = static_cast<int>(i);
        gone |= std::any_of(all.begin(), all.end(), [&](uint64_t m) { return !std::binary_search(meshes.begin(), meshes.end(), m) && OnScreen(t, m); });
    }
    if (part >= 0 && gone && !t.lacking) t.lacking = now;
    if (part >= 0 && !gone) t.lacking = 0;
    if (part >= 0 && (!t.lacking || now - t.lacking < 250 || !TakenAway(g.windows[part]))) {
        seen(g.windows[part]);
        return void((t.window = part, t.shape = g.windows[part].mesh, t.wants = 0, t.wantsSum = done, t.again = g.frame + 15));
    }
    if (part >= 0 && std::erase_if(g.windows, [&](const Window& w) { return w.place == place; })) g.version++; // (its finer and coarser models were read with what is gone too)
    t.lacking = 0;
    const auto none = [&] { // and what a part of it seemed to be before goes
        if (std::erase_if(g.windows, [&](const Window& w) { return w.place == place && Within(g.shapes[w.mesh].meshes, meshes); })) g.version++;
        t.window = -1, t.done = done;
    };
    const auto mark = [&](uint8_t what) { // the glass has the last word on an opening: a frame, a sill or a bay's curtain round it is no window
        for (const int i : t.sites) {
            if (g.siteIs[i] == what || (what != kGlass && g.siteIs[i] == kGlass)) continue;
            g.siteIs[i] = what, g.version++;
            if (what == kGlass) std::erase_if(g.windows, [&](const Window& w) { return !w.portal && w.place != place && SunWindows::SameGlass(RowOf(w), g.sites[i].row); });
        }
    };
    if (t.portal) mark(kGlass);
    else if (std::any_of(t.sites.begin(), t.sites.end(), [](int i) { return g.siteIs[i] == kGlass; })) return none();
    const auto shut = [&] {
        if (t.shut.size() < meshes.size()) t.shut = meshes;
        if (!t.portal) mark(kShut);
        none();
    };
    if (Within(meshes, t.shut) && std::any_of(t.shut.begin(), t.shut.end(), [&](uint64_t m) { return !std::binary_search(meshes.begin(), meshes.end(), m) && OnScreen(t, m); })) t.shut.clear(); // (the curtain that shut it was sold)
    if (Within(meshes, t.shut)) return shut();
    const uint8_t kind = t.sites.empty() ? (door ? RtLampProxy::kDoorCut : RtLampProxy::kWindowCut) : g.sites[t.sites[0]].kind;
    const bool window = kind != RtLampProxy::kDoorCut && kind != RtLampProxy::kArchCut;
    key = Mix(key, window);
    if (g.shapeless.count(key)) return shut();
    const size_t at = FindShape(key);
    if (at == g.shapes.size()) {
        t.wants = key, t.wantsSum = done;
        if (g.jobs.size() < kJobs && std::none_of(g.jobs.begin(), g.jobs.end(), [&](const auto& job) { return job->shape.key == key; })) StartJob(key, meshes, prims, own, glass, window);
        return;
    }
    const WindowMask::Result& r = g.shapes[at].r;
    Window n;
    ToWorld(t.w, r.a, 1.0f, n.a), ToWorld(t.w, r.u, 0.0f, n.u), ToWorld(t.w, r.v, 0.0f, n.v);
    const float lu = n.u[0] * n.u[0] + n.u[1] * n.u[1] + n.u[2] * n.u[2], lv = n.v[0] * n.v[0] + n.v[1] * n.v[1] + n.v[2] * n.v[2];
    if (!std::isfinite(n.a[0] + n.a[1] + n.a[2] + lu + lv) || !(lu >= 0.0025f && lv >= 0.0025f) || !(std::fabs(n.v[1]) > 0.9f * std::sqrt(lv))) return none();
    if (!t.portal) { // the wall's opening has the last word on what is not the game's own window glass
        if (std::none_of(t.sites.begin(), t.sites.end(), [&](int i) { return SunWindows::SameGlass(RowOf(n), g.sites[i].row); })) return none();
        for (const int i : t.sites) g.siteIs[i] = 0;
    }
    n.mesh = at, n.place = place, n.door = door, n.portal = t.portal, n.lot = !t.sites.empty(), n.others = others, n.read = n.first = now, n.carried = g.inHand;
    for (const Window& w : g.windows)
        if (w.place == place && w.first <= n.first) n.first = w.first, n.carried = w.carried;
    Seen(n, now);
    // what was read from fewer of its meshes goes, and then what was read of its finer and coarser models too: something was hung on it. So does all of it when
    // the camera has not moved since the other meshes were drawn: no change of the level of detail
    const bool other = std::any_of(g.windows.begin(), g.windows.end(), [&](const Window& w) {
        const float d[3] = {w.eye[0] - g.eye[0], w.eye[1] - g.eye[1], w.eye[2] - g.eye[2]};
        return w.place == place && (Within(g.shapes[w.mesh].meshes, meshes) || (g.eyeFrame == g.frame && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 1e-6f));
    });
    std::erase_if(g.windows, [&](const Window& w) {
        if (!other || w.place != place) return false;
        if (MeshPrims(w) >= prims || Within(g.shapes[w.mesh].meshes, meshes)) n.farSeen = std::max(n.farSeen, w.farSeen); // (how far off a coarser model was drawn says nothing of this one)
        return true;
    });
    // the same model read before: the game let go of its buffers and made them again
    std::erase_if(g.windows, [&](const Window& w) { return w.place == place && MeshPrims(w) == prims && std::memcmp(w.a, n.a, 9 * sizeof(float)) == 0 && (n.farSeen = std::max(n.farSeen, w.farSeen), true); });
    if (g.windows.size() >= kMaxWindows && n.lot) { // the lot's own come first: a window of another lot leaves for one, or else the coarser of a window's two models
        const auto finer = [&](const Window& w) { return std::any_of(g.windows.begin(), g.windows.end(), [&](const Window& o) { return o.place == w.place && MeshPrims(o) > MeshPrims(w); }); };
        if (!finer(n)) {
            auto out = std::find_if(g.windows.begin(), g.windows.end(), [](const Window& w) { return !w.lot; });
            if (out == g.windows.end()) out = std::find_if(g.windows.begin(), g.windows.end(), [&](const Window& w) { return (w.place == place && MeshPrims(w) < MeshPrims(n)) || finer(w); });
            if (out != g.windows.end()) g.windows.erase(out);
        }
    }
    if (g.windows.size() >= kMaxWindows) // (MakeRoom drops the ones out of view; until then this one waits, and is not looked at again in every frame)
        return void((t.window = -1, t.wants = 0, t.wantsSum = done, t.again = g.frame + 32 + static_cast<uint32_t>(place % 32)));
    g.windows.push_back(n);
    InLot(t, place);
    g.version++;
    t.window = static_cast<int>(g.windows.size()) - 1, t.shape = at, t.done = done;
}

// A window that is not drawn while something else is, in its opening or at its very place, was replaced with a change of the lot: it goes at once, not when the
// camera is near enough to tell. (What stood in the opening before the change replaced nothing: flowers before a house reach through its wall, and the window
// itself is not drawn while its wall is cut away, or with a model that has no glass from afar)
inline void DropReplaced(ULONGLONG now) {
    if (std::none_of(g.windows.begin(), g.windows.end(), [&](const Window& w) { return now - w.seen > 250; })) return;
    struct Here {
        uint64_t place;
        const Thing* t;
        bool stood; // (also when it is drawn in part since, at the edge of the screen: its window was read well before)
    };
    std::vector<Here> here;
    for (const auto& [place, t] : g.things)
        if (t.frame == g.frame && !t.sites.empty() && t.done == (Mix(t.sum, g.sitesVersion) | 1u))
            here.push_back({place, &t, Stood(t) || (t.window >= 0 && t.window < static_cast<int>(g.windows.size()) && g.windows[t.window].place == place && g.windows[t.window].read + 3000 < g.sitesAt)});
    if (std::erase_if(g.windows, [&](const Window& w) {
            if (now - w.seen <= 250) return false;
            const SunWindows::Row row = InWall(w);
            return std::any_of(here.begin(), here.end(), [&](const auto& e) {
                if (e.place == w.place) return !e.stood && (WithTheLot(w.seen, w.eye, now) || (w.seen <= g.sitesAt && (e.t->window >= 0 || !e.t->shut.empty())));
                if (e.stood || w.seen > g.sitesAt + 1000 || DrawnNow(w)) return false;
                return std::any_of(e.t->sites.begin(), e.t->sites.end(), [&](int i) {
                    const float dx = g.sites[i].row.a[0] - w.a[0], dz = g.sites[i].row.a[2] - w.a[2];
                    return dx * dx + dz * dz < 64.0f && SunWindows::SameGlass(row, g.sites[i].row);
                });
            });
        }))
        g.version++;
}

// Once a frame (Present)
// placing: the player is moving a window, whose light is to have its bars where it is set in the wall and not a frame later (else what is new waits a frame: what
// moves is new in every one)
inline void NextFrame(bool placing = false, bool inHand = false) {
    const ULONGLONG now = GetTickCount64();
    g.inHand = inHand;
    TakeShapes();
    for (auto& [place, t] : g.things)
        if (t.frame == g.frame && (t.born != g.frame || placing) && !t.waiting && !t.pieces.empty()) Settle(place, t, now);
    if (g.frame % 8 == 0) DropReplaced(now);
    if (g.frame % 120 == 0) { // (what a window was made of stays with it: made anew as the camera comes back, it would seem bought since)
        std::unordered_set<uint64_t> kept;
        for (const Window& w : g.windows) kept.insert(w.place);
        std::erase_if(g.things, [&](const auto& e) { return g.frame - e.second.frame > (e.second.frame - e.second.born < 8 ? 8 : kThingFrames) && !kept.count(e.first); });
    }
    if (g.frame % 120 == 0 && g.meshes.size() > 1000) { // the copies of what is not drawn any more go, but for the windows' own (OnScreen asks for them)
        std::unordered_set<uint64_t> kept;
        for (const Window& w : g.windows) kept.insert(g.shapes[w.mesh].meshes.begin(), g.shapes[w.mesh].meshes.end());
        std::erase_if(g.meshes, [&](const auto& e) { return g.frame - e.second.frame > kThingFrames && !kept.count(e.first); });
    }
    if (g.things.size() > kMaxThings) g.things.clear();
    if (g.meshes.size() > kMaxMeshes) g.meshes.clear(), g.things.clear();
    g.frame++;
    g.readsLeft = kReadsPerFrame;
}

// What OnDraw read of the draw that goes on, for ObjectShadows::Note, which sees it next: the seven registers from K on and the object's place
struct { bool known = false; float k[7 * 4]; uint64_t place = 0; } inline drawn;
inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    drawn.known = false;
    if (type != D3DPT_TRIANGLELIST || !g.sceneRt || !g.cur || !g.cur->info.ok || g.cur->info.viaWorld || g.cur->info.morphs) return D3D9Hooks::HookAction::Continue;
    if (!g.cur->portal && g.siteCells.empty() && g.things.empty()) return D3D9Hooks::HookAction::Continue;
    IDirect3DDevice9* dev = ctx.device;
    if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g.cur->info.clip), drawn.k, 7))) return D3D9Hooks::HookAction::Continue;
    const float* w = drawn.k + 16;
    const uint64_t place = drawn.place = HashOf(w, 12 * sizeof(float));
    drawn.known = true;
    auto it = g.things.find(place);
    if (it == g.things.end()) {
        if (!g.cur->portal && !g.siteCells.count(CellOf(w[3], w[11]))) return D3D9Hooks::HookAction::Continue;
        if (!(std::fabs(w[5] - 1.0f) < 0.05f && std::fabs(w[4]) < 0.05f && std::fabs(w[6]) < 0.05f)) return D3D9Hooks::HookAction::Continue; // (not upright)
        it = g.things.emplace(place, Thing{}).first;
        std::memcpy(it->second.w, w, sizeof it->second.w);
        it->second.born = g.frame;
    }
    Thing& t = it->second;
    if (t.frame + 1 != g.frame && t.frame != g.frame) t.came = g.frame;
    if (t.frame != g.frame) t.frame = g.frame, t.pieces.clear(), t.sum = 0, t.waiting = false;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return D3D9Hooks::HookAction::Continue;
    Piece p;
    p.prims = prims, p.moves = g.cur->info.skinned;
    p.mesh = PieceKey(vb, FirstByte(off, stride, bvi, minV), numV, start, prims);
    if (std::none_of(t.pieces.begin(), t.pieces.end(), [&](const Piece& o) { return o.mesh == p.mesh; }) && t.pieces.size() < 64) {
        DWORD blend = 0, dst = D3DBLEND_ZERO, mask = 0xF, zw = 1;
        if (g.cur->glass) {
            p.role = Role::Glass;
            if (g.cur->portal) t.portal = p.portal = true, t.pane = p.mesh;
        }
        else {
            dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
            if (blend) dev->GetRenderState(D3DRS_DESTBLEND, &dst);
            dev->GetRenderState(D3DRS_COLORWRITEENABLE, &mask);
            dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
            if (blend && dst == D3DBLEND_INVSRCALPHA) p.role = Role::Clear;
        }
        if (mask && (p.role != Role::Solid || (zw && (!blend || dst == D3DBLEND_ZERO)))) { // (an added glow or a shade on the wall is neither glass nor frame)
            auto m = g.meshes.find(p.mesh);
            if (m == g.meshes.end() && g.readsLeft > 0) {
                g.readsLeft--;
                m = g.meshes.emplace(p.mesh, Mesh{}).first;
                ReadMesh(dev, vb, off, stride, bvi, minV, numV, start, prims, m->second);
            }
            if (m != g.meshes.end()) m->second.frame = g.frame;
            if (m == g.meshes.end() || !m->second.ok) t.waiting = true; // (read at a later draw. One that cannot be read may be the leaf of a door: nothing is made of the rest)
            else t.pieces.push_back(p), t.sum += Mix(p.mesh, static_cast<uint64_t>(p.role) + 1);
        }
    }
    vb->Release();
    return D3D9Hooks::HookAction::Continue;
}

inline void Register(const char* name) {
    g = State{};
    D3D9Hooks::RegisterSetPixelShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DPixelShader9* s) { return OnSetPs(c, s); });
    D3D9Hooks::RegisterSetVertexShader(name, [](D3D9Hooks::DeviceContext& c, IDirect3DVertexShader9* s) { return OnSetVs(c, s); });
    D3D9Hooks::RegisterSetRenderTarget(name, [](D3D9Hooks::DeviceContext& c, DWORD i, IDirect3DSurface9* sf) { return OnSetRt(c, i, sf); });
    // Early: before Night Lighting, which makes the draws of glass, curtains and furniture itself and ends the chain there
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT b, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, b, mn, nv, st, pr); }, D3D9Hooks::Priority::Early);
}

} // namespace WindowBars
