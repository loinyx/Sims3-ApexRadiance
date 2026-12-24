#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Sun Rays: furniture and Sims in the sunlight of the windows. The game's own sun shadow map holds no furniture that stands indoors, so the
// scene's draws give it: every draw of an object shader (features/object_vs.h reads that from the shader itself) near the windows is noted
// with its mesh, its shader and its place in the world, and the pass draws the noted ones again from the sun's side, into the picture of each
// window they stand in front of. Nothing here depends on the camera: an object that leaves the screen stays noted until its place is seen
// without it, or its mesh changes. Sims come from the draws of their own soft shadow, which hold them whole, posed and in the world.
//
// Render thread only. Draws made here go straight to the device (CallOriginal*), so no other Apex callback sees them.
#include "apex_log.h"
#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"
#include "lot_light_bridge.h"
#include "object_vs.h"
#include "sun_windows.h"
#include "window_bars.h"
#include <d3d9.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ObjectShadows {

constexpr uint32_t kIdleFrames = 60;    // the notes stop, and are dropped, this many frames after the pass last ran
constexpr int kReadsPerFrame = 8;       // meshes measured in one frame at most
constexpr size_t kMaxCasters = 1500, kMaxParts = 500; // (the parts of stairs and railings have a room of their own: they do not crowd out the furniture, nor it them)
constexpr float kBonesMargin = 0.35f;   // m: how far a posed mesh may reach out of its resting box
constexpr UINT kVsRegs = 256, kPsRegs = 224;
constexpr uint32_t kPartsEvery = 16;    // the parts of stairs and railings are looked at in one frame of so many, each mesh in its own (NoteParts)

struct MeshBox {
    bool ok = false;
    float mn[3] = {}, mx[3] = {};
    uint64_t hash = 0; // of its vertices as read
    uint64_t bones = ~0ull; // the bones its vertices name, a bit each (every one: not known)
};

inline size_t partCount = 0; // the casters that are parts
struct Caster {
    uint64_t key = 0, mesh = 0;
    uint64_t pose = 0; // of its bones' registers, for a posed mesh
    uint64_t bones = ~0ull; // (MeshBox)
    uint64_t place = 0, piece = 0; // of its world matrix, and this mesh of it (WindowBars::Window::place, Owns)
    uint32_t frame = 0, born = 0; // last and first drawn by the game
    mutable uint32_t checked = 0; // the frame its vertices were last read in
    bool sim = false;
    bool part = false; // of a stair or a railing (NoteParts)
    bool young = false; // noted a moment ago: something carried about is another one at each place
    ObjectVs::Info vsInfo;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DVertexBuffer9* vb[3] = {};
    UINT off[3] = {}, stride[3] = {};
    INT bvi = 0;
    UINT minV = 0, numV = 0, start = 0, prims = 0;
    double world[12] = {}; // three rows
    float corner[8][3] = {}; // its box in the world, and the ball round that
    float mid[3] = {}, radius = 0.0f;
    std::vector<float> regs; // the vertex shader's registers from c0 on (bones, and all of them for a cut-out)
    BOOL bools[16] = {};
    // a cut-out (leaves, lace, a lattice): its own pixel shader and pictures decide where it has holes
    IDirect3DPixelShader9* ps = nullptr;
    IDirect3DBaseTexture9* tex[16] = {};
    std::vector<float> psRegs;
    DWORD alphaFunc = D3DCMP_ALWAYS, alphaRef = 0;

    bool moves() const { return sim || young || vsInfo.skinned; }
    Caster() = default;
    Caster(const Caster&) = delete;
    Caster& operator=(const Caster&) = delete;
    ~Caster() {
        partCount -= part;
        const auto rel = [](auto* p) { if (p) p->Release(); };
        rel(vs), rel(decl), rel(ib), rel(ps);
        for (auto* p : vb) rel(p);
        for (auto* p : tex) rel(p);
    }
};

struct State {
    bool wanted = false;     // Sun Rays is on
    uint32_t frame = 0;      // counts Present calls
    bool haveInputs = false;
    uint32_t inputsFrame = 0;
    float lo[3] = {}, hi[3] = {}; // the part of the world the windows' light can reach
    float lotAt[3] = {};          // the lot's own corner: its walls and floors are drawn from there
    bool resting = false;         // no light now: one frame in sixteen is enough
    bool sceneRt = false;         // the target now set is the scene's
    int readsLeft = kReadsPerFrame;
    uint32_t simFrame = 0; // the last frame that drew a Sim's soft shadow
    bool simSeen = false;
    IDirect3DVertexShader9* partVs = nullptr; // what a part is drawn again with
    uint32_t missed = 0; // the last frame that left a mesh to be read later
    uint32_t partsMissed = 0; // the last frame that could not read all of them
    struct PsInfo {
        uint16_t samplers = 0;
        bool kills = false;
    };
    std::unordered_map<uint32_t, PsInfo> psInfo;
    std::unordered_map<uint64_t, MeshBox, WindowBars::KeyHash> boxes;
    std::unordered_set<uint64_t, WindowBars::KeyHash> refused; // meshes that are no object (too large, or far from their own origin)
    std::unordered_map<uint64_t, std::unique_ptr<Caster>, WindowBars::KeyHash> casters;
    uint32_t checkFrame = 0; // the last frame that read a noted mesh again (CheckOne)
    uint32_t fullFrame = 0; // the last frame MakeRoom found nothing to let go in
    uint32_t stills = 1;  // the same, but for the Sims and what else has bones: they move in nearly every frame
    uint32_t version = 1; // another number each time a noted object comes, goes or changes its pose
};
inline State s;

inline void Want(bool on) { s.wanted = on; }
inline size_t Count() { return s.casters.size(); }
inline bool InputsFresh() { return s.haveInputs && s.frame - s.inputsFrame <= kIdleFrames; }
// The pass tells where the windows' light can reach, for the draws of the next frames
inline void SetInputs(const float lo[3], const float hi[3], const float lotAt[3], bool resting = false) {
    for (int i = 0; i < 3; i++) s.lo[i] = lo[i], s.hi[i] = hi[i], s.lotAt[i] = lotAt[i];
    s.haveInputs = true, s.resting = resting;
    s.inputsFrame = s.frame;
}
// Whether the draws of the frame that goes on are looked at
inline bool NotesNow() { return InputsFresh() && (!s.resting || s.frame % 16 == 0); }

// Everything noted is let go: a device reset, another world, the feature off
inline void Release() {
    s.casters.clear();
    s.version++, s.stills++;
    s.boxes.clear();
    s.refused.clear();
    s.psInfo.clear();
    if (s.partVs) s.partVs->Release(), s.partVs = nullptr;
    s.haveInputs = s.sceneRt = s.simSeen = false;
}

using WindowBars::HashOf;
using WindowBars::Mix;
using WindowBars::TokensOf;

inline const State::PsInfo& PsInfoOf(IDirect3DPixelShader9* ps) {
    const auto [it, fresh] = s.psInfo.try_emplace(WindowBars::CurPs());
    if (fresh) {
        const std::vector<DWORD> t = TokensOf(ps);
        const auto* u = reinterpret_cast<const uint32_t*>(t.data());
        it->second.kills = ObjectVs::Kills(u, t.size());
        it->second.samplers = ObjectVs::Samplers(u, t.size());
    }
    return it->second;
}

// The bones the vertices of the draw that goes on name. The game sets the registers of an object's own bones only: the ones after them hold what the draws before
// left there (a Sim's bones, another object's matrix), and that changes in every frame the camera or a Sim moves in
inline uint64_t BonesOf(IDirect3DDevice9* dev, const std::vector<unsigned char>& verts, UINT stride) {
    IDirect3DVertexDeclaration9* decl = nullptr;
    D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1];
    UINT n = MAXD3DDECLLENGTH + 1;
    if (FAILED(dev->GetVertexDeclaration(&decl)) || !decl) return ~0ull;
    const bool ok = SUCCEEDED(decl->GetDeclaration(el, &n));
    decl->Release();
    const D3DVERTEXELEMENT9 *at = nullptr, *by = nullptr;
    for (UINT i = 0; ok && i < n && el[i].Stream != 0xFF; i++) {
        if (el[i].UsageIndex) continue;
        if (el[i].Usage == D3DDECLUSAGE_BLENDINDICES) at = &el[i];
        if (el[i].Usage == D3DDECLUSAGE_BLENDWEIGHT) by = &el[i];
    }
    if (!at || at->Stream || at->Type != D3DDECLTYPE_UBYTE4 || at->Offset + 4u > stride) return ~0ull;
    if (by && (by->Stream || by->Offset + 4u > stride || (by->Type != D3DDECLTYPE_UBYTE4N && by->Type != D3DDECLTYPE_D3DCOLOR))) by = nullptr;
    uint64_t bones = 0;
    for (size_t v = 0; v + stride <= verts.size(); v += stride)
        for (int k = 0; k < 4; k++) {
            if (k && by && !verts[v + by->Offset + (by->Type == D3DDECLTYPE_D3DCOLOR && k < 3 ? 2 - k : k)]) continue; // (no weight: that bone does not count)
            const unsigned bone = verts[v + at->Offset + k];
            if (bone > 59) return ~0ull;
            bones |= 1ull << bone;
        }
    return bones ? bones : ~0ull;
}

// The box of a mesh in its own space (four int16 a vertex: x y z w, the position is xyz / w). False while it waits for its turn to be read
inline bool ReadBox(IDirect3DVertexBuffer9* vb, UINT off, UINT stride, INT bvi, UINT minV, UINT numV, MeshBox& out, IDirect3DDevice9* posed = nullptr) {
    std::vector<unsigned char> verts;
    out = MeshBox{};
    if (stride < 8 || stride > 128 || numV < 3 || numV > 60000 ||
        !WindowBars::Copy<IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>(vb, WindowBars::FirstByte(off, stride, bvi, minV), static_cast<uint64_t>(numV) * stride, verts)) return false;
    for (UINT i = 0; i < numV; i++) {
        short p[4];
        std::memcpy(p, verts.data() + static_cast<size_t>(i) * stride, sizeof p);
        if (p[3] == 0) continue;
        for (int k = 0; k < 3; k++) {
            const float c = static_cast<float>(p[k]) / p[3];
            if (!out.ok || c < out.mn[k]) out.mn[k] = c;
            if (!out.ok || c > out.mx[k]) out.mx[k] = c;
        }
        out.ok = true;
    }
    out.hash = HashOf(verts.data(), verts.size());
    if (posed) out.bones = BonesOf(posed, verts, stride);
    return out.ok;
}

inline void SnapRegisters(IDirect3DDevice9* dev, Caster& c) {
    const UINT n = c.ps ? kVsRegs : static_cast<UINT>(c.vsInfo.clip + 7);
    c.regs.resize(static_cast<size_t>(n) * 4);
    dev->GetVertexShaderConstantF(0, c.regs.data(), n);
    dev->GetVertexShaderConstantB(0, c.bools, 16);
    c.pose = 0;
    if (!c.vsInfo.skinned) return;
    if (c.sim || c.bones == ~0ull || c.vsInfo.clip < 180) c.pose = HashOf(c.regs.data(), static_cast<size_t>(c.vsInfo.clip) * 16);
    else
        for (uint64_t left = c.bones; left; left &= left - 1) c.pose = Mix(c.pose, HashOf(c.regs.data() + std::countr_zero(left) * 12, 48));
}

// The list is full (a very large house): a tenth of it goes, what was drawn longest ago first, but nothing that hangs at a window: a shut curtain in a wall
// that is cut away was drawn longest ago of all. False when nothing can go
inline bool MakeRoom() {
    if (s.fullFrame == s.frame) return false; // (asked by every draw that does not fit)
    std::vector<uint32_t> ages;
    const auto age = [](const Caster& c) { return s.frame - c.frame - (c.part ? std::min(s.frame - c.frame, kPartsEvery) : 0u); }; // (a part is seen in one frame of so many)
    for (const auto& [key, c] : s.casters) ages.push_back(age(*c));
    const auto cut = ages.begin() + ages.size() / 10;
    std::nth_element(ages.begin(), cut, ages.end(), std::greater<>());
    const uint32_t old = std::max(*cut, 2u);
    const auto atWindow = [](const float p[3]) {
        return std::any_of(WindowBars::Windows().begin(), WindowBars::Windows().end(), [&](const WindowBars::Window& w) {
            return SunWindows::InRow(WindowBars::RowOf(w), p, 0.5f) || SunWindows::InRow(WindowBars::InWall(w), p, 0.5f); // (a bay's curtain hangs in the wall)
        });
    };
    const size_t gone = std::erase_if(s.casters, [&](const auto& e) { return age(*e.second) >= old && !atWindow(e.second->mid); });
    s.version += gone > 0, s.stills += gone > 0;
    if (!gone) s.fullFrame = s.frame;
    return gone > 0;
}

// Whether the draw that goes on hides what is behind it, and whether it leaves out some of its pixels by their alpha
inline bool Opaque(IDirect3DDevice9* dev) {
    DWORD zw = 0, blend = 0, src = D3DBLEND_ONE, dst = D3DBLEND_ZERO, mask = 0;
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE, &mask);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    if (blend) dev->GetRenderState(D3DRS_SRCBLEND, &src), dev->GetRenderState(D3DRS_DESTBLEND, &dst);
    return zw && mask && dst == D3DBLEND_ZERO && src == D3DBLEND_ONE;
}
inline bool Tested(IDirect3DDevice9* dev, DWORD& func, DWORD& ref) {
    DWORD on = 0;
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &on);
    dev->GetRenderState(D3DRS_ALPHAFUNC, &func);
    dev->GetRenderState(D3DRS_ALPHAREF, &ref);
    return on && func != D3DCMP_ALWAYS && !(func == D3DCMP_GREATEREQUAL && ref == 0);
}

inline void PlaceBox(Caster& c, const MeshBox& b, float m) {
    for (int q = 0; q < 8; q++) {
        float p[3];
        for (int i = 0; i < 3; i++) p[i] = ((q >> i) & 1) ? b.mx[i] + m : b.mn[i] - m;
        for (int i = 0; i < 3; i++) {
            c.corner[q][i] = static_cast<float>(c.world[i * 4] * p[0] + c.world[i * 4 + 1] * p[1] + c.world[i * 4 + 2] * p[2] + c.world[i * 4 + 3]);
            c.mid[i] += 0.125f * c.corner[q][i];
        }
    }
    for (const auto& q : c.corner) c.radius = std::max(c.radius, std::sqrt((q[0] - c.mid[0]) * (q[0] - c.mid[0]) + (q[1] - c.mid[1]) * (q[1] - c.mid[1]) + (q[2] - c.mid[2]) * (q[2] - c.mid[2])));
}

// Three numbers of a copy's record, in the ways the game may keep them. False for another one
inline bool ReadThree(const unsigned char* row, UINT stride, const D3DVERTEXELEMENT9& e, float out[3]) {
    const bool whole = e.Type == D3DDECLTYPE_FLOAT3 || e.Type == D3DDECLTYPE_FLOAT4, half = e.Type == D3DDECLTYPE_FLOAT16_4;
    if ((!whole && !half && e.Type != D3DDECLTYPE_SHORT4N) || e.Offset + (whole ? 12u : 6u) > stride) return false;
    if (whole) return std::memcpy(out, row + e.Offset, 12), true;
    for (int k = 0; k < 3; k++) {
        int16_t v;
        std::memcpy(&v, row + e.Offset + 2 * k, sizeof v);
        const int ex = (v >> 10) & 31, m = v & 1023;
        out[k] = half ? std::ldexp(static_cast<float>(ex ? m | 1024 : m), std::max(ex, 1) - 25) * (v < 0 ? -1.0f : 1.0f) : v / 32767.0f;
    }
    return true;
}

// Whether the draws of a mesh's copies are looked at in the frame that goes on (all of them at once: what is not among them is gone)
inline bool PartsTurn(uint64_t mesh) { return (mesh ^ (s.resting ? s.frame / 16u : s.frame)) % kPartsEvery == 0; }

// A draw of many copies of a mesh, their places and turns in the second stream: the steps of a stair, the posts of a railing. Each is noted by itself, for the
// game deals them out to its draws anew as the camera moves, and refills the buffer they are in. That one is waited for in one look of four at most
inline void NoteParts(IDirect3DDevice9* dev, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    // vs_2_0: dcl_position v0; m4x4 oPos, v0, c0 (the vertex's own w divides with the rest)
    static constexpr DWORD kPartVs[] = {0xFFFE0200, 0x0200001F, 0x80000000, 0x900F0000, 0x03000014, 0xC00F0000, 0x90E40000, 0xA0E40000, 0x0000FFFF};
    if (!s.sceneRt) return;
    struct Hold {
        IDirect3DVertexDeclaration9* decl = nullptr;
        IDirect3DVertexBuffer9 *vb = nullptr, *at = nullptr;
        IDirect3DIndexBuffer9* ib = nullptr;
        ~Hold() {
            for (IUnknown* p : std::initializer_list<IUnknown*>{decl, vb, at, ib}) if (p) p->Release();
        }
    } h;
    UINT off = 0, stride = 0, atOff = 0, atStride = 0, n = MAXD3DDECLLENGTH + 1;
    if (FAILED(dev->GetStreamSource(0, &h.vb, &off, &stride)) || !h.vb) return;
    uint64_t mesh = 14695981039346656037ull;
    for (const uint64_t v : {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(h.vb)), static_cast<uint64_t>(WindowBars::FirstByte(off, stride, bvi, minV)), static_cast<uint64_t>(numV), static_cast<uint64_t>(stride)}) mesh = Mix(mesh, v);
    if (!PartsTurn(mesh) || s.refused.count(mesh)) return;
    UINT copies = 0, step = 0;
    DWORD func = 0, ref = 0;
    dev->GetStreamSourceFreq(0, &copies), dev->GetStreamSourceFreq(1, &step);
    if (!(copies & D3DSTREAMSOURCE_INDEXEDDATA) || step != (D3DSTREAMSOURCE_INSTANCEDATA | 1u)) return;
    copies &= 0x3FFFFFFFu;
    IDirect3DPixelShader9* ps = D3D9Hooks::BoundPixelShader(dev);
    if (!copies || copies > 1024 || !ps || !Opaque(dev) || Tested(dev, func, ref) || PsInfoOf(ps).kills) return; // (glass and lattice stop no light, or not all of it)
    dev->GetVertexDeclaration(&h.decl), dev->GetStreamSource(1, &h.at, &atOff, &atStride), dev->GetIndices(&h.ib);
    D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1];
    if (!h.decl || !h.at || !atStride || !h.ib || FAILED(h.decl->GetDeclaration(el, &n))) return;
    const D3DVERTEXELEMENT9* pos[3] = {}; // the vertex, its copy's place and turn
    for (UINT i = 0; i < n && el[i].Stream != 0xFF; i++)
        if (el[i].Usage == D3DDECLUSAGE_POSITION && el[i].UsageIndex < 3 && el[i].Stream == (el[i].UsageIndex ? 1 : 0)) pos[el[i].UsageIndex] = &el[i];
    if (!pos[0] || pos[0]->Offset || pos[0]->Type != D3DDECLTYPE_SHORT4 || !pos[1] || !pos[2]) return;

    static std::vector<unsigned char> rows;
    D3DVERTEXBUFFER_DESC vd{};
    const UINT bytes = copies * atStride;
    if (FAILED(h.at->GetDesc(&vd)) || static_cast<uint64_t>(atOff) + bytes > vd.Size) return;
    if (!LotLightBridge::ReadInstances(h.at, atOff, bytes, s.frame / kPartsEvery % 4 == 0, rows)) return void(s.partsMissed = s.frame);
    for (UINT i = 0; i < copies; i++) {
        float a[3], t[3]; // t: the turn's cosine, how much it climbs along its length, the turn's sine
        const unsigned char* row = &rows[static_cast<size_t>(i) * atStride];
        if (!ReadThree(row, atStride, *pos[1], a) || !ReadThree(row, atStride, *pos[2], t)) return;
        const float w[12] = {t[0], 0.0f, -t[2], a[0], t[1], 1.0f, 0.0f, a[1], t[2], 0.0f, t[0], a[2]};
        bool here = std::fabs(t[0] * t[0] + t[2] * t[2] - 1.0f) < 0.05f;
        for (int k = 0; k < 3; k++) here &= a[k] > s.lo[k] - 4.0f && a[k] < s.hi[k] + 4.0f;
        if (!here) continue;
        const uint64_t at = HashOf(w, sizeof w), key = Mix(Mix(Mix(mesh, start), prims), at);
        if (const auto it = s.casters.find(key); it != s.casters.end()) {
            it->second->frame = s.frame;
            continue;
        }
        auto bx = s.boxes.find(mesh);
        if (bx == s.boxes.end()) {
            if (s.readsLeft <= 0) return void(s.partsMissed = s.frame); // (noted in a later frame)
            s.readsLeft--;
            MeshBox b;
            if (!ReadBox(h.vb, off, stride, bvi, minV, numV, b)) return void(s.refused.insert(mesh));
            bx = s.boxes.emplace(mesh, b).first;
        }
        if (partCount >= kMaxParts) continue;
        if (!s.partVs && (FAILED(D3D9Hooks::CallOriginalCreateVertexShader(dev, kPartVs, &s.partVs)) || !s.partVs)) return;
        auto c = std::make_unique<Caster>();
        c->key = key, c->place = at, c->mesh = mesh, c->frame = c->checked = s.frame, c->part = true, partCount++;
        c->vsInfo.clip = 0;
        (c->vs = s.partVs)->AddRef(), (c->decl = h.decl)->AddRef(), (c->ib = h.ib)->AddRef(), (c->vb[0] = h.vb)->AddRef();
        c->off[0] = off, c->stride[0] = stride;
        c->bvi = bvi, c->minV = minV, c->numV = numV, c->start = start, c->prims = prims;
        for (int k = 0; k < 12; k++) c->world[k] = w[k];
        PlaceBox(*c, bx->second, 0.0f);
        s.casters.emplace(key, std::move(c));
        s.version++, s.stills++;
    }
}

// A draw of the scene, or of a Sim's soft shadow: noted when it is an object near the windows
inline void Note(IDirect3DDevice9* dev, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (!WindowBars::Cur() || !WindowBars::CurVsPtr()) return;
    const ObjectVs::Info& info = WindowBars::Cur()->info;
    if (info.parts) return NoteParts(dev, bvi, minV, numV, start, prims);
    if (!info.ok) return;
    if (s.sceneRt) {
        if (info.morphs && s.simSeen && s.frame - s.simFrame < 120) return; // (a Sim: its soft shadow's draw has it)
    } else if (!info.viaWorld || !info.skinned) {
        return;
    }
    const bool known = WindowBars::drawn.known; // (its hook saw this very draw just now)
    if (!known && FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(info.clip), WindowBars::drawn.k, 7))) return;
    const float* k = WindowBars::drawn.k;
    const bool simShadow = !s.sceneRt;
    if (simShadow && !(k[12] == 0.0f && k[13] == 0.0f && k[14] == 0.0f && k[15] == 1.0f)) return; // (seen straight from above, not through a camera)
    const float* w = k + 16; // the model-to-world matrix: three rows, turned and moved, its scale near 1
    for (int c = 0; c < 3; c++) {
        const float l2 = w[c] * w[c] + w[4 + c] * w[4 + c] + w[8 + c] * w[8 + c];
        if (!(l2 > 0.25f && l2 < 4.0f)) return;
        const int d = (c + 1) % 3;
        if (!(std::fabs(w[c] * w[d] + w[4 + c] * w[4 + d] + w[8 + c] * w[8 + d]) < 0.05f)) return;
    }
    const float at[3] = {w[3], w[7], w[11]};
    for (int i = 0; i < 3; i++)
        if (!(at[i] > s.lo[i] - 4.0f && at[i] < s.hi[i] + 4.0f)) return;
    if (std::fabs(at[0] - s.lotAt[0]) < 0.02f && std::fabs(at[1] - s.lotAt[1]) < 0.02f && std::fabs(at[2] - s.lotAt[2]) < 0.02f) return; // (the lot's own walls and floors)

    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return;
    struct Hold {
        IUnknown* p;
        ~Hold() { p->Release(); }
    } const hold{vb};
    uint64_t mesh = 14695981039346656037ull;
    for (const uint64_t v : {static_cast<uint64_t>(reinterpret_cast<uintptr_t>(vb)), static_cast<uint64_t>(WindowBars::FirstByte(off, stride, bvi, minV)), static_cast<uint64_t>(numV), static_cast<uint64_t>(stride)}) mesh = Mix(mesh, v);
    if (s.refused.count(mesh)) return;
    uint64_t key = Mix(Mix(Mix(mesh, start), prims), WindowBars::CurVs());
    const uint64_t place = known ? WindowBars::drawn.place : HashOf(w, 12 * sizeof(float));
    key = Mix(key, place);
    if (const auto it = s.casters.find(key); it != s.casters.end()) {
        Caster& c = *it->second;
        if (c.frame != s.frame && c.vsInfo.skinned) { // (a door opens, a Sim moves)
            const uint64_t was = c.pose;
            SnapRegisters(dev, c);
            if (c.pose != was) s.version++;
        }
        c.frame = s.frame;
        if (c.sim) s.simFrame = s.frame, s.simSeen = simShadow || s.simSeen;
        return;
    }

    // a new one: an opaque draw of one object, whose mesh does not change
    if (!simShadow && !Opaque(dev)) return;
    UINT freq = 1;
    dev->GetStreamSourceFreq(0, &freq);
    D3DVERTEXBUFFER_DESC vd{};
    if (freq != 1 || FAILED(vb->GetDesc(&vd)) || (vd.Usage & D3DUSAGE_DYNAMIC)) return;
    auto bx = s.boxes.find(mesh);
    if (bx == s.boxes.end()) {
        if (s.readsLeft <= 0) return void(s.missed = s.frame); // (noted in a later frame)
        s.readsLeft--;
        MeshBox b;
        ReadBox(vb, off, stride, bvi, minV, numV, b, dev);
        bool object = b.ok;
        for (int i = 0; i < 3 && object; i++) object = b.mx[i] - b.mn[i] < 10.0f && std::fabs(0.5f * (b.mn[i] + b.mx[i])) < 6.0f;
        if (!object) {
            if (s.refused.size() > 20000) s.refused.clear();
            s.refused.insert(mesh);
            return;
        }
        if (s.boxes.size() > 8000) s.boxes.clear();
        bx = s.boxes.emplace(mesh, b).first;
    }

    if (s.casters.size() - partCount >= kMaxCasters + (simShadow || info.morphs ? 200 : 0) && !MakeRoom()) return;
    auto c = std::make_unique<Caster>();
    c->key = key, c->place = place, c->piece = WindowBars::PieceKey(vb, WindowBars::FirstByte(off, stride, bvi, minV), numV, start, prims), c->mesh = mesh, c->frame = c->born = s.frame, c->sim = simShadow || info.morphs, c->vsInfo = info;
    c->vs = WindowBars::CurVsPtr();
    c->vs->AddRef();
    c->bvi = bvi, c->minV = minV, c->numV = numV, c->start = start, c->prims = prims;
    dev->GetVertexDeclaration(&c->decl);
    dev->GetIndices(&c->ib);
    for (UINT st = 0; st < 3; st++) dev->GetStreamSource(st, &c->vb[st], &c->off[st], &c->stride[st]);
    if (!c->decl || !c->ib) return;
    for (int i = 0; i < 12; i++) c->world[i] = w[i];
    c->bones = bx->second.bones;
    PlaceBox(*c, bx->second, info.skinned ? kBonesMargin : 0.0f);
    if (!simShadow) {
        IDirect3DPixelShader9* ps = D3D9Hooks::BoundPixelShader(dev);
        DWORD func = D3DCMP_ALWAYS, ref = 0;
        const bool tested = Tested(dev, func, ref);
        if (ps && WindowBars::CurPs() && (tested || PsInfoOf(ps).kills)) {
            c->ps = ps;
            ps->AddRef();
            if (tested) c->alphaFunc = func, c->alphaRef = ref;
            for (DWORD st = 0; st < 16; st++)
                if (PsInfoOf(ps).samplers & (1u << st)) dev->GetTexture(st, &c->tex[st]);
            c->psRegs.resize(kPsRegs * 4);
            dev->GetPixelShaderConstantF(0, c->psRegs.data(), kPsRegs);
        }
    }
    if (info.skinned || info.more || c->ps) SnapRegisters(dev, *c);
    if (c->sim) s.simFrame = s.frame, s.simSeen = simShadow || s.simSeen;
    c->checked = s.frame;
    c->young = true;
    s.stills += !c->moves();
    s.casters.emplace(key, std::move(c));
    s.version++;
}

// Once a pass, after the scene's draws: what is gone leaves the notes. vp: clip = vp x world, rows. hidden(place): what is there is not drawn though it stands there
template <class Hidden> inline void Prune(const float vp[4][4], Hidden hidden) {
    const bool simsNow = s.simFrame == s.frame;
    bool still = false, grown = false;
    const size_t gone = std::erase_if(s.casters, [&](const auto& e) {
        Caster& c = *e.second;
        if (c.young && s.frame - c.born > 60) c.young = false, grown |= !c.moves();
        if (c.frame == s.frame) return false;
        if (c.sim) return simsNow || s.frame - c.frame > 1;
        if (c.vsInfo.skinned && c.frame - c.born < 8) return true; // (there for a moment only: it walks, as a Sim's hair and eyes do)
        if (c.part && (!PartsTurn(c.mesh) || s.partsMissed == s.frame || s.frame - c.frame <= kPartsEvery)) return false; // (not looked at in this frame, or for the first time: the game may have taken another model of it, noted at that one's turn)
        if (s.missed == s.frame) return false; // (its other model may be among those)
        // not drawn this frame: out of the camera's sight it is still there; with its middle well on the screen it was moved, sold or hidden
        const float* p = c.mid;
        float h[4];
        for (int i = 0; i < 4; i++) h[i] = vp[i][0] * p[0] + vp[i][1] * p[1] + vp[i][2] * p[2] + vp[i][3];
        return h[3] > 0.1f && std::fabs(h[0]) < 0.96f * h[3] && std::fabs(h[1]) < 0.96f * h[3] && h[2] > 0.0f && !hidden(p) && (still |= !c.moves(), true);
    });
    if (gone || grown) s.version++, s.stills += still || grown;
}

// Once a frame at most, for the objects just drawn into a picture: the one the game did not draw this frame and that was looked at longest ago is read again,
// and let go when its vertices are not the ones that were noted (the game gave their place to something else). Reading makes the game's buffer wait, and
// a program between the game and the card may have to fetch all of it, so nothing is read while no picture changes. `list` is of no use after it
inline void CheckOne(const std::vector<const Caster*>& list) {
    if (s.checkFrame == s.frame) return;
    const Caster* c = nullptr;
    for (const Caster* o : list)
        if (s.frame - o->frame > (o->part ? kPartsEvery : 0u) && s.frame - o->checked > 240 && (!c || o->checked < c->checked)) c = o;
    if (!c) return;
    s.checkFrame = c->checked = s.frame;
    const auto bx = s.boxes.find(c->mesh);
    MeshBox now;
    if (bx == s.boxes.end() || (ReadBox(c->vb[0], c->off[0], c->stride[0], c->bvi, c->minV, c->numV, now) && now.hash == bx->second.hash)) return;
    const uint64_t mesh = c->mesh;
    s.boxes.erase(bx);
    if (std::erase_if(s.casters, [&](const auto& e) { return e.second->mesh == mesh; })) s.version++, s.stills++;
}

// The ones that move by themselves, and which version of the notes that is of (they are looked at in every frame, the others only when one comes or goes)
inline std::vector<const Caster*> movers;
inline uint32_t moversOf = 0;
// The noted objects `in` says yes to, without the meshes of the window itself (they go to `own` when that is asked for). Returns a number that changes when they do (an object comes or goes, a door
// opens, a Sim moves)
template <class In> uint64_t GatherWhere(In in, const WindowBars::Window* self, std::vector<const Caster*>& out, uint64_t& still, bool moversOnly, std::vector<const Caster*>* own = nullptr) {
    out.clear();
    if (own) own->clear();
    uint64_t h = 0; // (a sum: the notes are in no order)
    const auto one = [&](const Caster& c) {
        const bool its = self && c.place == self->place && WindowBars::Owns(*self, c.piece);
        if ((its && !own) || !in(c)) return;
        (its ? *own : out).push_back(&c);
        (c.moves() ? h : still) += Mix(c.key, c.pose | 1u);
    };
    if (moversOnly) { // (`still` is what the others gave last time)
        if (moversOf != s.version) {
            moversOf = s.version, movers.clear();
            for (const auto& [key, cp] : s.casters)
                if (cp->moves()) movers.push_back(cp.get());
        }
        for (const Caster* c : movers) one(*c);
    } else {
        still = 0;
        for (const auto& [key, cp] : s.casters) one(*cp);
    }
    return h + still;
}
// The ones in the light of an opening, between nearT and farT along the sun's ray from its plane
inline uint64_t Gather(const SunWindows::Packed& k, float nearT, float farT, const WindowBars::Window* self, std::vector<const Caster*>& out, uint64_t& still, bool moversOnly, std::vector<const Caster*>* own = nullptr) {
    const float perM = SunWindows::RayPerMetre(k), sideU = 1.0f + perM * std::fabs(k.X[0]), sideV = 1.0f + perM * std::fabs(k.X[1]);
    const auto across = [&](const float p[3], float q[3]) {
        q[2] = k.N[3] - (k.N[0] * p[0] + k.N[1] * p[1] + k.N[2] * p[2]);
        q[0] = p[0] * k.U[0] + p[1] * k.U[1] + p[2] * k.U[2] + k.U[3] + q[2] * k.X[0];
        q[1] = p[0] * k.V[0] + p[1] * k.V[1] + p[2] * k.V[2] + k.V[3] + q[2] * k.X[1];
    };
    return GatherWhere([&](const Caster& c) {
        float q[3], lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        across(c.mid, q);
        const float r = c.radius;
        if (q[2] + r * perM < nearT || q[2] - r * perM > farT || q[0] + r * sideU < 0.0f || q[0] - r * sideU > k.X[2] || q[1] + r * sideV < 0.0f || q[1] - r * sideV > k.X[3]) return false;
        for (const auto& p : c.corner) {
            across(p, q);
            for (int i = 0; i < 3; i++) lo[i] = std::min(lo[i], q[i]), hi[i] = std::max(hi[i], q[i]);
        }
        return hi[0] > 0.0f && lo[0] < k.X[2] && hi[1] > 0.0f && lo[1] < k.X[3] && hi[2] > nearT && lo[2] < farT;
    }, self, out, still, moversOnly, own);
}
// The ones in a lamp's light through an opening, between nearT and farT metres past its plane (below 0: on the lamp's side)
inline uint64_t Gather(const SunWindows::LampView& k, float nearT, float farT, const WindowBars::Window* self, std::vector<const Caster*>& out, uint64_t& still, bool moversOnly) {
    return GatherWhere([&](const Caster& c) { return !SunWindows::LampMisses(k, c.mid, c.radius, nearT, farT); }, self, out, still, moversOnly);
}

// What a replayed draw changes and the pass's own saved state does not hold
class ReplayGuard {
  public:
    explicit ReplayGuard(IDirect3DDevice9* dev) : dev_(dev) {
        dev->GetVertexShaderConstantF(0, regs_, kVsRegs);
        dev->GetVertexShaderConstantB(0, bools_, 16);
        dev->GetIndices(&ib_);
        for (UINT i = 0; i < 2; i++) dev->GetStreamSource(i + 1, &vb_[i], &off_[i], &stride_[i]);
        if (FAILED(dev->GetStreamSourceFreq(2, &freq2_))) freq2_ = 1;
        if (freq2_ != 1) dev->SetStreamSourceFreq(2, 1);
        for (DWORD i = 0; i < 9; i++) dev->GetTexture(i + 7, &tex_[i]);
        dev->GetRenderState(D3DRS_ALPHAFUNC, &func_);
        dev->GetRenderState(D3DRS_ALPHAREF, &ref_);
        dev->GetPixelShaderConstantF(204, ps_, kPsRegs - 204); // (the pass's saved state holds the ones below)
    }
    ReplayGuard(const ReplayGuard&) = delete;
    ReplayGuard& operator=(const ReplayGuard&) = delete;
    ~ReplayGuard() {
        const auto rel = [](auto* p) { if (p) p->Release(); };
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev_, 0, regs_, kVsRegs);
        dev_->SetVertexShaderConstantB(0, bools_, 16);
        dev_->SetIndices(ib_);
        for (UINT i = 0; i < 2; i++) dev_->SetStreamSource(i + 1, vb_[i], off_[i], stride_[i]), rel(vb_[i]);
        if (freq2_ != 1) dev_->SetStreamSourceFreq(2, freq2_);
        for (DWORD i = 0; i < 9; i++) D3D9Hooks::CallOriginalSetTexture(dev_, i + 7, tex_[i]), rel(tex_[i]);
        dev_->SetRenderState(D3DRS_ALPHAFUNC, func_);
        dev_->SetRenderState(D3DRS_ALPHAREF, ref_);
        D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev_, 204, ps_, kPsRegs - 204);
        rel(ib_);
    }

  private:
    IDirect3DDevice9* dev_;
    float regs_[kVsRegs * 4] = {}, ps_[(kPsRegs - 204) * 4] = {};
    BOOL bools_[16] = {};
    IDirect3DIndexBuffer9* ib_ = nullptr;
    IDirect3DVertexBuffer9* vb_[2] = {};
    UINT off_[2] = {}, stride_[2] = {}, freq2_ = 1;
    IDirect3DBaseTexture9* tex_[9] = {};
    DWORD func_ = 0, ref_ = 0;
};

// Some of the noted objects, drawn as depth into the target and viewport now set. m: clip = m x world (SunWindows::PictureMatrix).
// solid2, solid3: pixel shaders for the plain ones (ps_2_0 and ps_3_0: a vertex shader's version decides)
inline void Draw(IDirect3DDevice9* dev, const std::vector<const Caster*>& list, const double m[16], IDirect3DPixelShader9* solid2, IDirect3DPixelShader9* solid3) {
    for (const Caster* cp : list) {
        const Caster& c = *cp;
        float clip[16];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) {
                double a = 0.0;
                if (c.vsInfo.viaWorld) a = m[i * 4 + j]; // (the shader takes the vertex to the world itself)
                else
                    for (int q = 0; q < 4; q++) a += m[i * 4 + q] * (q < 3 ? c.world[q * 4 + j] : (j == 3 ? 1.0 : 0.0));
                clip[i * 4 + j] = static_cast<float>(a);
            }
        const UINT K = static_cast<UINT>(c.vsInfo.clip);
        if (!c.regs.empty()) {
            D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, 0, c.regs.data(), static_cast<UINT>(c.regs.size() / 4));
            dev->SetVertexShaderConstantB(0, c.bools, 16);
        } else if (c.vsInfo.viaWorld) {
            float w[12];
            for (int i = 0; i < 12; i++) w[i] = static_cast<float>(c.world[i]);
            D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, K + 4, w, 3);
        }
        D3D9Hooks::CallOriginalSetVertexShaderConstantF(dev, K, clip, 4);
        D3D9Hooks::CallOriginalSetVertexShader(dev, c.vs);
        dev->SetVertexDeclaration(c.decl);
        for (UINT st = 0; st < 3; st++)
            if (c.vb[st]) dev->SetStreamSource(st, c.vb[st], c.off[st], c.stride[st]);
        dev->SetIndices(c.ib);
        if (c.ps) {
            D3D9Hooks::CallOriginalSetPixelShader(dev, c.ps);
            D3D9Hooks::CallOriginalSetPixelShaderConstantF(dev, 0, c.psRegs.data(), kPsRegs);
            for (DWORD st = 0; st < 16; st++) {
                if (!c.tex[st]) continue;
                D3D9Hooks::CallOriginalSetTexture(dev, st, c.tex[st]);
                if (st > 6) continue; // (the pass saves the sampler states of the first seven; the others keep the game's)
                dev->SetSamplerState(st, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
                dev->SetSamplerState(st, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                dev->SetSamplerState(st, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
                dev->SetSamplerState(st, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
                dev->SetSamplerState(st, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
            }
        } else {
            D3D9Hooks::CallOriginalSetPixelShader(dev, c.vsInfo.sm3 ? solid3 : solid2);
        }
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, c.ps && c.alphaFunc != D3DCMP_ALWAYS);
        dev->SetRenderState(D3DRS_ALPHAFUNC, c.alphaFunc);
        dev->SetRenderState(D3DRS_ALPHAREF, c.alphaRef);
        D3D9Hooks::CallOriginalDrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, c.bvi, c.minV, c.numV, c.start, c.prims);
    }
}

inline D3D9Hooks::HookAction OnSetRt(D3D9Hooks::DeviceContext&, DWORD index, IDirect3DSurface9* surf) {
    if (index != 0) return D3D9Hooks::HookAction::Continue;
    D3DSURFACE_DESC d{};
    s.sceneRt = surf && SUCCEEDED(surf->GetDesc(&d)) && d.Width >= WindowBars::kMinSceneWidth && d.Width != d.Height && (d.Usage & D3DUSAGE_RENDERTARGET) != 0; // (the shadow maps are square)
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnPresent(D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
    s.frame++;
    s.readsLeft = kReadsPerFrame;
    if (!s.casters.empty() && !InputsFresh()) s.casters.clear(), s.version++, s.stills++; // (nothing is noted while the pass does not run: what was may be gone when it does again)
    return D3D9Hooks::HookAction::Continue;
}

inline D3D9Hooks::HookAction OnDraw(D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
    if (s.wanted && type == D3DPT_TRIANGLELIST && NotesNow()) Note(ctx.device, bvi, minV, numV, start, prims);
    return D3D9Hooks::HookAction::Continue;
}

inline void Register(const char* name) {
    D3D9Hooks::RegisterSetRenderTarget(name, [](D3D9Hooks::DeviceContext& c, DWORD i, IDirect3DSurface9* sf) { return OnSetRt(c, i, sf); });
    D3D9Hooks::RegisterPresent(name, [](D3D9Hooks::DeviceContext& c, const RECT* a, const RECT* b, HWND h, const RGNDATA* r) { return OnPresent(c, a, b, h, r); });
    D3D9Hooks::RegisterDrawIndexedPrimitive(name, [](D3D9Hooks::DeviceContext& c, D3DPRIMITIVETYPE t, INT bv, UINT mn, UINT nv, UINT st, UINT pr) { return OnDraw(c, t, bv, mn, nv, st, pr); }, D3D9Hooks::Priority::Early); // (right after WindowBars', whose notes of the draw it takes, and before Night Lighting)
}

} // namespace ObjectShadows
