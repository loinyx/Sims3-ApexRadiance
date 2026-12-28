#include "ui/widgets.h"
// GPU light probe (see light_probe.h)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "light_probe.h"
#include "ground_profile.h"
#include "post_scene.h"
#include "half_float.h"
#include "captures.h"
#include "build_flavor.h"
#include "ui/i18n.h"
#include "hotkeys.h"
#include "lot_light_bridge.h"
#include "level_light_share.h"
#include "shader_patches.h"
#include "recorder.h"
#include "d3d9_hooks.h"
#include "shader_cache.h"
#include "dev_switches.h"
#include "apex_log.h"
#include "apex_util.h"
#include "apex_paths.h"
#include "apex_memory.h"
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include <d3dcommon.h>

namespace {

constexpr const char* kHookName = "LightProbe";
std::atomic<bool> g_aiming{false};
// Valid bit plus signed Win32 client coordinates. Only the render thread starts a GPU capture.
std::atomic<uint64_t> g_aimClick{0};
std::atomic<LightProbe::AimFor> g_aimOwner{LightProbe::AimFor::Probe};
constexpr size_t kMaxDraws = 4000;
constexpr int kPsConsts = 224; // ps_3_0
constexpr int kVsConsts = 256; // vs_3_0 (skinned objects keep the world matrix and vertex lights at c184..c199)
using ConstList = std::vector<std::pair<int, std::array<float, 4>>>; // non-zero registers only

enum class State { Idle, Armed, Capturing };

// Raw geometry is kept only for a requested capture. Historical lighting-wall
// notes do not identify the vertex UVs used by the draw that covers the pixel.
constexpr size_t kMeshBudget = 6 * 1024 * 1024;
size_t g_meshBytes = 0;
struct WallMesh {
    std::vector<BYTE> vertices, indices;
    std::string declaration, status;
    UINT stride = 0, first = 0, startIndex = 0, minVertex = 0;
    INT baseVertex = 0;
    D3DFORMAT indexFormat = D3DFMT_UNKNOWN;
};

struct DrawRec {
    int index = 0;
    const char* kind = "";
    D3DPRIMITIVETYPE type{};
    UINT prims = 0;
    IDirect3DQuery9* query = nullptr;
    IDirect3DBaseTexture9* tex[16] = {};
    DWORD filt[16][3] = {}; // MIN, MAG, MIP filter per sampler
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    DWORD rs[14] = {};
    ConstList psc, vsc;
    ShaderPatches::WallMatrices wallMatrices;
    std::string bridge; // LotLightBridge::DescribeDraw
    std::string instances; // instanced draws: the per-instance data (read while the draw is recorded)
    std::vector<std::array<float, 4>> verts; // the draw's vertex positions as stored (stream POSITION, raw), for the wall block (WallUnderPixel)
    WallMesh mesh;
    std::string probes; // (a lit surface) the pixel shader's texld results and inputs at the pixel (ProbeValues)
    DWORD samples = 0;
    bool resolved = false;
};

// Instanced draw (stream 0 frequency = INDEXEDDATA | count): the vertex declaration's per-instance elements and the
// instance stream contents (first 64 instances, up to 16 floats each), read with a read-only lock. Pieces of one
// modular object drawn in one call differ only here (e.g. the stairs' per-piece value that brightens a piece).
std::string ReadInstances(IDirect3DDevice9* dev) {
    UINT f0 = 0;
    if (FAILED(dev->GetStreamSourceFreq(0, &f0)) || !(f0 & D3DSTREAMSOURCE_INDEXEDDATA)) return {};
    const UINT count = f0 & 0x3FFFFFFF;
    std::string s = std::format("{} instancias", count);
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (SUCCEEDED(dev->GetVertexDeclaration(&decl)) && decl) {
        D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1] = {};
        UINT n = MAXD3DDECLLENGTH + 1;
        if (SUCCEEDED(decl->GetDeclaration(el, &n)))
            for (UINT i = 0; i < n && el[i].Stream != 0xFF; i++)
                if (el[i].Stream != 0)
                    s += std::format(" | stream {} +{} tipo {} uso {}{}", el[i].Stream, el[i].Offset, el[i].Type, el[i].Usage, el[i].UsageIndex);
        decl->Release();
    }
    for (UINT stream = 1; stream < 8; stream++) {
        UINT f = 0;
        if (FAILED(dev->GetStreamSourceFreq(stream, &f)) || !(f & D3DSTREAMSOURCE_INSTANCEDATA)) continue;
        IDirect3DVertexBuffer9* vb = nullptr;
        UINT off = 0, stride = 0;
        if (FAILED(dev->GetStreamSource(stream, &vb, &off, &stride)) || !vb) continue;
        D3DVERTEXBUFFER_DESC d{};
        vb->GetDesc(&d);
        const UINT want = std::min<UINT>(count, 64) * stride;
        const UINT bytes = std::min<UINT>(want, d.Size > off ? d.Size - off : 0);
        void* p = nullptr;
        if (stride >= 4 && bytes >= stride && SUCCEEDED(vb->Lock(off, bytes, &p, D3DLOCK_READONLY)) && p) {
            s += std::format("\n      stream {} (stride {}, pool {}, usage {:#x}):", stream, stride, static_cast<int>(d.Pool), d.Usage);
            const float* fl = static_cast<const float*>(p);
            const UINT per = std::min<UINT>(stride / 4, 16);
            for (UINT i = 0; (i + 1) * stride <= bytes; i++) {
                s += std::format("\n        #{}:", i);
                for (UINT k = 0; k < per; k++) s += std::format(" {:.5g}", fl[i * (stride / 4) + k]);
            }
            vb->Unlock();
        } else
            s += std::format("\n      stream {} (stride {}): not readable", stream, stride);
        vb->Release();
    }
    return s;
}

const D3DRENDERSTATETYPE kRecordedStates[14] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND,
    D3DRS_BLENDOP, D3DRS_ALPHATESTENABLE, D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE, D3DRS_CULLMODE, D3DRS_SRGBWRITEENABLE, D3DRS_DEPTHBIAS, D3DRS_SLOPESCALEDEPTHBIAS};
const char* kRecordedStateNames[14] = {"z", "zwrite", "zfunc", "blend", "src", "dst", "blendop", "atest", "cw", "stencil", "cull", "srgb", "depthbias(bits)", "slopebias(bits)"};

State g_state = State::Idle;
bool g_keyWasDown = false;
bool g_hooksRegistered = false;
bool g_inProbeCall = false;
POINT g_pixel{};
std::string g_captureWhy = "requested";  // why this capture was taken (the shortcut, or automatic after a floor change)
// After a capture by the shortcut: the same pixel is measured again 1 s and 3 s after each change of the camera's story
// (up to 6 automatic captures within 2 minutes), for a before / after of the same object across floor switches. A watch
// armed inside a capture session ends with that session, so no automatic capture follows a finished report.
struct Watch {
    bool on = false;
    POINT pixel{};
    std::map<uint32_t, int> stories; // the story each loaded lot showed (lot id low half -> story)
    DWORD until = 0;
    int left = 0;
    std::vector<std::pair<DWORD, std::string>> due; // tick, why
    std::string session;                             // Captures::SessionFolder() when armed ("" outside a session)
} g_watch;
std::map<uint32_t, int> ShownStories() {
    uint32_t lots[256];
    int stories[256];
    const int n = LevelLightShare::DisplayLevels(lots, stories, 256);
    std::map<uint32_t, int> m;
    for (int i = 0; i < n; i++) m[lots[i]] = stories[i];
    return m;
}
UINT g_bbWidth = 0, g_bbHeight = 0;
std::vector<DrawRec> g_draws;
std::vector<IDirect3DQuery9*> g_queryPool;
std::string g_status = "Ready. Mouse over the ground and Ctrl+Shift+F7.";

// the object draw of the last capture (WriteComparison)
struct Pick {
    bool valid = false;
    POINT pixel{};
    int index = -1;
    uintptr_t vs = 0, ps = 0;
    std::string bridge;
    ConstList psc, vsc;
    bool hasColor = false;
    float color[3] = {};
};
Pick g_prevPick;

struct TexInfo {
    IDirect3DBaseTexture9* tex = nullptr; // AddRef'd while listed
    std::string desc;
    std::string file;
    bool blank = false;
};
std::vector<TexInfo> g_textures; // textures used by the draws covering the pixel
bool g_blankWhite = false;
IDirect3DTexture9* g_blackTex = nullptr;
IDirect3DTexture9* g_whiteTex = nullptr;


// Every capture gets its own folder in Captures\ ("<date time> Light capture", features/captures.h: the report, the
// textures and shaders, the log and settings), so a capture never overwrites another one; nothing is deleted by itself.
std::filesystem::path g_capDir; // the capture being written (empty: none yet)
bool g_wantCamera = false;      // PostScene's camera asked for while a capture runs (GroundProfile)
std::string g_capName;

// CaptureInto, SaveMap: the capture this goes into (its folder counts as saving meanwhile, and it gets no Finish of its own)
std::filesystem::path g_into;
std::wstring g_intoSub;

std::filesystem::path CapDir() { return g_capDir.empty() ? Captures::Root() : g_capDir; }
std::filesystem::path PngOwner() { return g_into.empty() ? CapDir() : g_into; }

void StartCaptureFolder() {
    if (!g_into.empty()) {
        g_capDir = g_into / g_intoSub;
        g_capName = ApexUtil::ToUtf8(g_intoSub);
        std::error_code ec;
        std::filesystem::create_directories(g_capDir, ec);
        return;
    }
    const bool automatic = g_captureWhy.rfind("automatic", 0) == 0;
    g_capDir = Captures::NewFolder(automatic ? "Light capture (automatic)" : "Light capture");
    g_capName = ApexUtil::ToUtf8(g_capDir.filename().wstring());
}

const char* FmtName(D3DFORMAT f) {
    switch (static_cast<DWORD>(f)) {
    case D3DFMT_A8R8G8B8: return "A8R8G8B8";
    case D3DFMT_X8R8G8B8: return "X8R8G8B8";
    case D3DFMT_A16B16G16R16F: return "A16B16G16R16F";
    case D3DFMT_A32B32G32R32F: return "A32B32G32R32F";
    case D3DFMT_R32F: return "R32F";
    case D3DFMT_R16F: return "R16F";
    case D3DFMT_G16R16F: return "G16R16F";
    case D3DFMT_G32R32F: return "G32R32F";
    case D3DFMT_L8: return "L8";
    case D3DFMT_A8L8: return "A8L8";
    case D3DFMT_A8: return "A8";
    case D3DFMT_R5G6B5: return "R5G6B5";
    case D3DFMT_A2R10G10B10: return "A2R10G10B10";
    case D3DFMT_A16B16G16R16: return "A16B16G16R16";
    case D3DFMT_Q8W8V8U8: return "Q8W8V8U8";
    case D3DFMT_DXT1: return "DXT1";
    case D3DFMT_DXT3: return "DXT3";
    case D3DFMT_DXT5: return "DXT5";
    case MAKEFOURCC('I', 'N', 'T', 'Z'): return "INTZ";
    case MAKEFOURCC('A', 'T', 'I', '2'): return "ATI2";
    default: return nullptr;
    }
}
std::string FmtStr(D3DFORMAT f) {
    const char* n = FmtName(f);
    return n ? n : std::format("fmt{}", static_cast<unsigned>(f));
}

float HalfToFloat(uint16_t h) {
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 0x1F, m = h & 0x3FF;
    float v;
    if (e == 0) v = static_cast<float>(m) * Pow2(-24);
    else if (e == 31) v = m ? NAN : INFINITY;
    else v = static_cast<float>(m | 0x400) * Pow2(static_cast<int>(e) - 25);
    return s ? -v : v;
}

// Converts one texel to RGBA floats. Returns false for unsupported formats.
bool Texel(D3DFORMAT f, const BYTE* p, float out[4]) {
    switch (static_cast<DWORD>(f)) {
    case D3DFMT_A8R8G8B8:
    case D3DFMT_X8R8G8B8:
        out[0] = p[2] / 255.f; out[1] = p[1] / 255.f; out[2] = p[0] / 255.f; out[3] = f == D3DFMT_X8R8G8B8 ? 1.f : p[3] / 255.f;
        return true;
    case D3DFMT_A16B16G16R16F: {
        auto h = reinterpret_cast<const uint16_t*>(p);
        for (int i = 0; i < 4; i++) out[i] = HalfToFloat(h[i]);
        return true;
    }
    case D3DFMT_A32B32G32R32F: std::memcpy(out, p, 16); return true;
    case D3DFMT_R32F: out[0] = out[1] = out[2] = *reinterpret_cast<const float*>(p); out[3] = 1; return true;
    case D3DFMT_R16F: out[0] = out[1] = out[2] = HalfToFloat(*reinterpret_cast<const uint16_t*>(p)); out[3] = 1; return true;
    case D3DFMT_G16R16F: {
        auto h = reinterpret_cast<const uint16_t*>(p);
        out[0] = HalfToFloat(h[0]); out[1] = HalfToFloat(h[1]); out[2] = 0; out[3] = 1;
        return true;
    }
    case D3DFMT_G32R32F: {
        auto v = reinterpret_cast<const float*>(p);
        out[0] = v[0]; out[1] = v[1]; out[2] = 0; out[3] = 1;
        return true;
    }
    case D3DFMT_L8: out[0] = out[1] = out[2] = p[0] / 255.f; out[3] = 1; return true;
    case D3DFMT_A8L8: out[0] = out[1] = out[2] = p[0] / 255.f; out[3] = p[1] / 255.f; return true;
    case D3DFMT_A8: out[0] = out[1] = out[2] = 0; out[3] = p[0] / 255.f; return true;
    case D3DFMT_A16B16G16R16: {
        auto v = reinterpret_cast<const uint16_t*>(p);
        for (int i = 0; i < 4; i++) out[i] = v[i] / 65535.f;
        return true;
    }
    case D3DFMT_Q8W8V8U8: // signed bytes U V W Q, read as r g b a (the lot terrain's paint weights)
        for (int i = 0; i < 4; i++) out[i] = std::max(static_cast<float>(static_cast<int8_t>(p[i])) / 127.f, -1.f);
        return true;
    case D3DFMT_A2R10G10B10: {
        const uint32_t v = *reinterpret_cast<const uint32_t*>(p);
        out[0] = ((v >> 20) & 0x3FF) / 1023.f; out[1] = ((v >> 10) & 0x3FF) / 1023.f; out[2] = (v & 0x3FF) / 1023.f; out[3] = (v >> 30) / 3.f;
        return true;
    }
    case D3DFMT_R5G6B5: {
        const uint16_t v = *reinterpret_cast<const uint16_t*>(p);
        out[0] = ((v >> 11) & 31) / 31.f; out[1] = ((v >> 5) & 63) / 63.f; out[2] = (v & 31) / 31.f; out[3] = 1;
        return true;
    }
    default: return false;
    }
}
UINT Bpp(D3DFORMAT f) {
    switch (static_cast<DWORD>(f)) {
    case D3DFMT_A16B16G16R16F: case D3DFMT_G32R32F: case D3DFMT_A16B16G16R16: return 8;
    case D3DFMT_A32B32G32R32F: return 16;
    case D3DFMT_R16F: case D3DFMT_A8L8: case D3DFMT_R5G6B5: return 2;
    case D3DFMT_L8: case D3DFMT_A8: return 1;
    default: return 4;
    }
}

bool IsDxt(D3DFORMAT f) { return f == D3DFMT_DXT1 || f == D3DFMT_DXT3 || f == D3DFMT_DXT5; }

// Decodes a locked DXT1/3/5 level into A8R8G8B8 (B, G, R, A bytes), w*4 bytes per row.
std::vector<BYTE> DecodeDxt(D3DFORMAT f, const BYTE* bits, INT pitch, UINT w, UINT h) {
    std::vector<BYTE> out(static_cast<size_t>(w) * h * 4);
    const UINT bw = (w + 3) / 4, bh = (h + 3) / 4, blockBytes = f == D3DFMT_DXT1 ? 8 : 16;
    for (UINT by = 0; by < bh; by++) {
        const BYTE* row = bits + static_cast<size_t>(by) * pitch;
        for (UINT bx = 0; bx < bw; bx++) {
            const BYTE* b = row + static_cast<size_t>(bx) * blockBytes;
            const BYTE* colour = f == D3DFMT_DXT1 ? b : b + 8;
            const uint16_t c0 = colour[0] | (colour[1] << 8), c1 = colour[2] | (colour[3] << 8);
            BYTE pal[4][4]; // B G R A
            auto expand = [](uint16_t c, BYTE* o) {
                o[2] = static_cast<BYTE>(((c >> 11) & 31) * 255 / 31);
                o[1] = static_cast<BYTE>(((c >> 5) & 63) * 255 / 63);
                o[0] = static_cast<BYTE>((c & 31) * 255 / 31);
                o[3] = 255;
            };
            expand(c0, pal[0]);
            expand(c1, pal[1]);
            const bool fourColour = f != D3DFMT_DXT1 || c0 > c1;
            for (int k = 0; k < 3; k++) {
                pal[2][k] = static_cast<BYTE>(fourColour ? (2 * pal[0][k] + pal[1][k]) / 3 : (pal[0][k] + pal[1][k]) / 2);
                pal[3][k] = static_cast<BYTE>(fourColour ? (pal[0][k] + 2 * pal[1][k]) / 3 : 0);
            }
            pal[2][3] = 255;
            pal[3][3] = fourColour ? 255 : 0;
            const uint32_t idx = colour[4] | (colour[5] << 8) | (colour[6] << 16) | (static_cast<uint32_t>(colour[7]) << 24);
            BYTE alpha[16];
            if (f == D3DFMT_DXT3) {
                for (int i = 0; i < 16; i++) alpha[i] = static_cast<BYTE>(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
            } else if (f == D3DFMT_DXT5) {
                BYTE a[8] = {b[0], b[1]};
                for (int i = 2; i < 8; i++)
                    a[i] = static_cast<BYTE>(b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0 : 255);
                uint64_t bitsA = 0;
                for (int i = 0; i < 6; i++) bitsA |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
                for (int i = 0; i < 16; i++) alpha[i] = a[(bitsA >> (3 * i)) & 7];
            }
            for (int i = 0; i < 16; i++) {
                const UINT x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x >= w || y >= h) continue;
                BYTE* o = &out[(static_cast<size_t>(y) * w + x) * 4];
                std::memcpy(o, pal[(idx >> (2 * i)) & 3], 4);
                if (f != D3DFMT_DXT1) o[3] = alpha[i];
            }
        }
    }
    return out;
}

// Saves level 0 of a 2D texture as a lossless PNG (RGB, scaled so the brightest channel is visible; the alpha as its own grey
// PNG when it varies), encoded on the capture writer thread, and returns a stats line. Developer mode only (07/10: these
// maps reach 5632x5632; for players F7 writes the text, the logs and the screenshot).
// A cube's level 0, each face's mean colour (no image): the sky cubes that ambient light and wet-road reflections read
std::string CubeMeans(IDirect3DDevice9* dev, IDirect3DCubeTexture9* cube) {
    D3DSURFACE_DESC d{};
    if (FAILED(cube->GetLevelDesc(0, &d))) return "GetLevelDesc failed";
    std::string s = std::format("{}px {} {}{} mips={}; mean RGB per face +x -x +y(up) -y +z -z:", d.Width, FmtStr(d.Format),
                                d.Pool == D3DPOOL_DEFAULT ? "DEFAULT" : "MANAGED/SYS", (d.Usage & D3DUSAGE_RENDERTARGET) ? " RT" : "", cube->GetLevelCount());
    float probe[4];
    BYTE zero[16] = {};
    if (IsDxt(d.Format) || !Texel(d.Format, zero, probe)) return s + " format not read";
    const UINT bpp = Bpp(d.Format);
    for (int f = 0; f < 6; f++) {
        IDirect3DSurface9 *src = nullptr, *sys = nullptr;
        if (FAILED(cube->GetCubeMapSurface(static_cast<D3DCUBEMAP_FACES>(f), 0, &src))) return s + " GetCubeMapSurface failed";
        IDirect3DSurface9* readable = src;
        if (d.Pool == D3DPOOL_DEFAULT &&
            (!(d.Usage & D3DUSAGE_RENDERTARGET) || FAILED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) ||
             FAILED(dev->GetRenderTargetData(src, sys)))) {
            if (sys) sys->Release();
            src->Release();
            return s + " not readable";
        }
        if (sys) readable = sys;
        D3DLOCKED_RECT lr{};
        if (FAILED(readable->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            if (sys) sys->Release();
            src->Release();
            return s + " LockRect failed";
        }
        double sum[3] = {};
        for (UINT y = 0; y < d.Height; y++)
            for (UINT x = 0; x < d.Width; x++) {
                float t[4];
                Texel(d.Format, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch + x * bpp, t);
                for (int c = 0; c < 3; c++) sum[c] += std::isfinite(t[c]) ? t[c] : 0;
            }
        readable->UnlockRect();
        if (sys) sys->Release();
        src->Release();
        const double n = static_cast<double>(d.Width) * d.Height;
        s += std::format(" ({:.3f} {:.3f} {:.3f})", sum[0] / n, sum[1] / n, sum[2] / n);
    }
    return s;
}

// What the GPU samples from a texture, next to the game's copy that DumpTexture reads: the texture is point-sampled into a
// float target and read back, so a copy that never reached the GPU (an upload lost in a D3D9 wrapper) shows as a difference.
const ShaderCache::Id kReadTexelsPs = [] {
    ShaderCache::Desc d;
    d.tag = "LightProbe ReadTexelsPS";
    d.source = "sampler s0 : register(s0); float4 main(float2 uv : TEXCOORD0) : COLOR { return tex2D(s0, uv); }";
    d.sourceName = "light_probe_read.hlsl";
    d.target = "ps_2_0";
    d.priority = 2;
    return ShaderCache::Add(std::move(d));
}();
IDirect3DPixelShader9* g_readTexelsPs = nullptr;
constexpr UINT kMaxGpuReadTexels = 512 * 512; // 4 MB of float texels read back through the device
// Formats whose GPU texel has the channels Texel() gives (formats without green, blue or alpha read 1 there on the GPU).
bool GpuComparable(D3DFORMAT f) {
    switch (static_cast<DWORD>(f)) {
    case D3DFMT_R32F: case D3DFMT_R16F: case D3DFMT_G16R16F: case D3DFMT_G32R32F: return false;
    default: return true;
    }
}

std::string g_readControl; // the last ReadGpuTexels' control clear, for the report line

bool ReadGpuTexels(IDirect3DDevice9* dev, IDirect3DTexture9* tex, UINT w, UINT h, std::vector<float>& out, std::string& err) {
    if (!g_readTexelsPs) {
        std::string msg;
        if (ShaderCache::CreatePixelShader(dev, kReadTexelsPs, &g_readTexelsPs, &msg) != ShaderCache::Result::Ok || !g_readTexelsPs) {
            err = "no read shader " + msg;
            return false;
        }
    }
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* sys = nullptr;
    IDirect3DStateBlock9* sb = nullptr;
    auto release = [&] {
        if (sb) sb->Release();
        if (sys) sys->Release();
        if (rt) rt->Release();
    };
    D3D9Hooks::SettleDeferredShaders(dev); // (the state block below keeps the game's shaders)
    if (FAILED(dev->CreateRenderTarget(w, h, D3DFMT_A32B32G32R32F, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) ||
        FAILED(dev->CreateOffscreenPlainSurface(w, h, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || FAILED(dev->CreateStateBlock(D3DSBT_ALL, &sb))) {
        release();
        err = "no float target";
        return false;
    }
    IDirect3DSurface9* oldRt[4] = {};
    IDirect3DSurface9* oldDepth = nullptr;
    for (DWORD i = 0; i < 4; i++) dev->GetRenderTarget(i, &oldRt[i]);
    dev->GetDepthStencilSurface(&oldDepth);
    dev->SetRenderTarget(0, rt);
    for (DWORD i = 1; i < 4; i++) dev->SetRenderTarget(i, nullptr);
    dev->SetDepthStencilSurface(nullptr);
    for (auto [s, v] : {std::pair{D3DRS_ZENABLE, 0u}, {D3DRS_ZWRITEENABLE, 0u}, {D3DRS_ALPHABLENDENABLE, 0u}, {D3DRS_ALPHATESTENABLE, 0u},
                        {D3DRS_CULLMODE, static_cast<DWORD>(D3DCULL_NONE)}, {D3DRS_COLORWRITEENABLE, 0xFu}, {D3DRS_SCISSORTESTENABLE, 0u},
                        {D3DRS_STENCILENABLE, 0u}, {D3DRS_FOGENABLE, 0u}, {D3DRS_SRGBWRITEENABLE, 0u}, {D3DRS_CLIPPLANEENABLE, 0u}})
        dev->SetRenderState(s, v);
    D3D9Hooks::CallOriginalSetTexture(dev, 0, tex); // (past Apex's swaps: Instant (GPU) binds its relit copy for a room map)
    for (auto [s, v] : {std::pair{D3DSAMP_MINFILTER, static_cast<DWORD>(D3DTEXF_POINT)}, {D3DSAMP_MAGFILTER, static_cast<DWORD>(D3DTEXF_POINT)},
                        {D3DSAMP_MIPFILTER, static_cast<DWORD>(D3DTEXF_NONE)}, {D3DSAMP_ADDRESSU, static_cast<DWORD>(D3DTADDRESS_CLAMP)},
                        {D3DSAMP_ADDRESSV, static_cast<DWORD>(D3DTADDRESS_CLAMP)}, {D3DSAMP_SRGBTEXTURE, 0ul}, {D3DSAMP_MAXMIPLEVEL, 0ul}})
        dev->SetSamplerState(0, s, v);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(g_readTexelsPs);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    struct V { float x, y, z, rhw, u, v; };
    const float fw = static_cast<float>(w), fh = static_cast<float>(h);
    const V quad[4] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {fw - 0.5f, -0.5f, 0, 1, 1, 0}, {-0.5f, fh - 0.5f, 0, 1, 0, 1}, {fw - 0.5f, fh - 0.5f, 0, 1, 1, 1}};
    // A vertex buffer of its own, drawn past Apex's draw hooks (DrawPrimitiveUP left a patch of about 250 texels near (16..32,
    // 22..29) of the target that the game's copy did not have, under the RTX Remix bridge)
    HRESULT drawn = E_FAIL;
    IDirect3DVertexBuffer9* vb = nullptr;
    void* vbData = nullptr;
    if (SUCCEEDED(dev->CreateVertexBuffer(sizeof quad, D3DUSAGE_WRITEONLY, D3DFVF_XYZRHW | D3DFVF_TEX1, D3DPOOL_MANAGED, &vb, nullptr)) &&
        SUCCEEDED(vb->Lock(0, sizeof quad, &vbData, 0))) {
        std::memcpy(vbData, quad, sizeof quad);
        vb->Unlock();
        dev->SetStreamSource(0, vb, 0, sizeof(V));
        const bool began = SUCCEEDED(dev->BeginScene());
        drawn = D3D9Hooks::CallOriginalDrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2);
        if (began) dev->EndScene();
    }
    if (vb) vb->Release(); // (the stream source holds its own reference until the state block puts the game's back)
    for (DWORD i = 0; i < 4; i++) {
        if (i == 0 || oldRt[i]) dev->SetRenderTarget(i, oldRt[i]);
        if (oldRt[i]) oldRt[i]->Release();
    }
    dev->SetDepthStencilSurface(oldDepth);
    if (oldDepth) oldDepth->Release();
    sb->Apply();
    D3DLOCKED_RECT lr{};
    if (FAILED(drawn) || FAILED(dev->GetRenderTargetData(rt, sys)) || FAILED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
        release();
        err = FAILED(drawn) ? "draw failed" : "read back failed";
        return false;
    }
    out.resize(static_cast<size_t>(w) * h * 4);
    for (UINT y = 0; y < h; y++) std::memcpy(out.data() + static_cast<size_t>(y) * w * 4, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch, w * 16);
    sys->UnlockRect();

    // Control: the same target cleared to a known colour, no draw, read back. Texels that changed were written by something
    // other than this read (an overlay or a cursor drawn into the bound target), not by the texture.
    g_readControl.clear();
    IDirect3DSurface9* cur = nullptr;
    dev->GetRenderTarget(0, &cur);
    dev->SetRenderTarget(0, rt);
    const HRESULT cleared = dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0x33, 0x66, 0x99), 1.f, 0);
    dev->SetRenderTarget(0, cur);
    if (cur) cur->Release();
    sb->Apply();
    if (SUCCEEDED(cleared) && SUCCEEDED(dev->GetRenderTargetData(rt, sys)) && SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
        size_t changed = 0;
        UINT x0 = w, y0 = h, x1 = 0, y1 = 0;
        const float want[4] = {0x33 / 255.f, 0x66 / 255.f, 0x99 / 255.f, 1.f};
        for (UINT y = 0; y < h; y++)
            for (UINT x = 0; x < w; x++) {
                const float* v = reinterpret_cast<const float*>(static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch) + x * 4;
                if (std::fabs(v[0] - want[0]) > 0.01f || std::fabs(v[1] - want[1]) > 0.01f || std::fabs(v[2] - want[2]) > 0.01f || std::fabs(v[3] - want[3]) > 0.01f)
                    changed++, x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
        sys->UnlockRect();
        g_readControl = changed ? std::format("; control clear: {} texels changed in ({}..{}, {}..{})", changed, x0, x1, y0, y1) : "; control clear: clean";
    }
    release();
    return true;
}

// " | GPU: ..." for the report line: the GPU texels' mean and how many differ from the game's copy (texels: w*h*4 floats)
std::string CompareWithGpu(IDirect3DDevice9* dev, IDirect3DTexture9* tex, UINT w, UINT h, const std::vector<float>& game) {
    std::vector<float> gpu;
    std::string err;
    if (!ReadGpuTexels(dev, tex, w, h, gpu, err)) return " | GPU: not read (" + err + ")";
    double sum[4] = {};
    size_t differ = 0, worst = 0;
    float worstDiff = 0;
    for (size_t i = 0; i < static_cast<size_t>(w) * h; i++) {
        float d = 0;
        for (int c = 0; c < 4; c++) {
            sum[c] += gpu[i * 4 + c];
            d = std::max(d, std::fabs(gpu[i * 4 + c] - game[i * 4 + c]));
        }
        if (d > 0.02f) differ++;
        if (d > worstDiff) worstDiff = d, worst = i;
    }
    const double n = static_cast<double>(w) * h;
    std::string s = std::format(" | GPU: media RGBA=({:.3f} {:.3f} {:.3f} {:.3f}); ", sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n);
    if (!differ) return s + "the GPU has the game's copy" + g_readControl;
    const float* g = &game[worst * 4];
    const float* v = &gpu[worst * 4];
    return s + std::format("DIFFERS from the game's copy at {} of {} texels; largest at ({}, {}): game ({:.3f} {:.3f} {:.3f} {:.3f}), GPU ({:.3f} {:.3f} {:.3f} {:.3f})",
                           differ, w * h, worst % w, worst / w, g[0], g[1], g[2], g[3], v[0], v[1], v[2], v[3]) + g_readControl;
}

// (developer) Lot terrain paint weights (256x256 Q8W8V8U8) and overlay weights (64x64 A8R8G8B8), one level, MANAGED: each one
// bound is checked against the GPU at the next Present and every 5 s for 30 s, and the log gives the game's copy and the GPU's
// (a lot drawn black: the overlay weights held heap leftovers under the RTX Remix bridge, all four channels near 1).
bool IsPaintWeights(const D3DSURFACE_DESC& d, IDirect3DTexture9* t) {
    const bool paint = d.Format == D3DFMT_Q8W8V8U8 && d.Width == 256 && d.Height == 256;
    const bool overlay = d.Format == D3DFMT_A8R8G8B8 && d.Width == 64 && d.Height == 64;
    return (paint || overlay) && d.Pool == D3DPOOL_MANAGED && t->GetLevelCount() == 1;
}
struct PaintCheck {
    DWORD first = 0, next = 0;
    std::string last;
};
std::mutex g_paintMx;
std::vector<IDirect3DTexture9*> g_paintNew; // bound since the last Present (AddRef'd)
std::map<IDirect3DTexture9*, PaintCheck> g_paintChecks; // render thread (AddRef'd)
std::set<const void*> g_paintSeen;          // every texture queued once

std::string CheckPaintWeights(IDirect3DDevice9* dev, IDirect3DTexture9* t) {
    D3DSURFACE_DESC d{};
    D3DLOCKED_RECT lr{};
    if (FAILED(t->GetLevelDesc(0, &d)) || FAILED(t->LockRect(0, &lr, nullptr, D3DLOCK_READONLY))) return "the game's copy could not be read";
    std::vector<float> game(static_cast<size_t>(d.Width) * d.Height * 4);
    for (UINT y = 0; y < d.Height; y++)
        for (UINT x = 0; x < d.Width; x++) Texel(d.Format, static_cast<const BYTE*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch + x * 4, &game[(static_cast<size_t>(y) * d.Width + x) * 4]);
    t->UnlockRect(0);
    double sum[4] = {};
    for (size_t i = 0; i < game.size(); i++) sum[i % 4] += game[i];
    const double n = static_cast<double>(d.Width) * d.Height;
    return std::format("{}x{} {} game media RGBA=({:.3f} {:.3f} {:.3f} {:.3f})", d.Width, d.Height, FmtStr(d.Format), sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n) +
           CompareWithGpu(dev, t, d.Width, d.Height, game);
}

void ServicePaintChecks(IDirect3DDevice9* dev) {
    {
        std::lock_guard<std::mutex> lk(g_paintMx);
        for (IDirect3DTexture9* t : g_paintNew) {
            if (g_paintChecks.count(t)) t->Release();
            else g_paintChecks[t] = PaintCheck{};
        }
        g_paintNew.clear();
    }
    const DWORD now = std::max<DWORD>(GetTickCount(), 1);
    for (auto it = g_paintChecks.begin(); it != g_paintChecks.end();) {
        PaintCheck& c = it->second;
        if (!c.first) c.first = now;
        if (now - c.first > 30000) {
            it->first->Release();
            it = g_paintChecks.erase(it);
            continue;
        }
        if (now >= c.next) {
            c.next = now + 5000;
            std::string r = CheckPaintWeights(dev, it->first);
            const bool same = r.find("DIFFERS") == std::string::npos;
            if (r != c.last) LOG_INFO(std::format("[LightProbe] Paint weights {:p} {} s after first bound: {}", static_cast<const void*>(it->first), (now - c.first) / 1000, same ? r : "MISMATCH " + r));
            c.last = std::move(r);
        }
        ++it;
    }
}

void RegisterPaintCheck() {
    static bool s_done = false;
    if (s_done || !DevSwitches::kCompiled || kPublicBuild.load(std::memory_order_relaxed)) return; // (development builds: a hook on every SetTexture)
    s_done = true;
    D3D9Hooks::RegisterSetTexture("LightProbePaintCheck", [](D3D9Hooks::DeviceContext&, DWORD, IDirect3DBaseTexture9* b) {
        if (!b || b->GetType() != D3DRTYPE_TEXTURE) return D3D9Hooks::HookAction::Continue;
        auto* t = static_cast<IDirect3DTexture9*>(b);
        std::lock_guard<std::mutex> lk(g_paintMx);
        if (g_paintSeen.count(t)) return D3D9Hooks::HookAction::Continue;
        D3DSURFACE_DESC d{};
        g_paintSeen.insert(t); // (a texture freed and its address reused is not checked again: enough for a diagnostic)
        if (SUCCEEDED(t->GetLevelDesc(0, &d)) && IsPaintWeights(d, t)) t->AddRef(), g_paintNew.push_back(t);
        return D3D9Hooks::HookAction::Continue;
    }, D3D9Hooks::Priority::Last);
}

std::string DumpTexture(IDirect3DDevice9* dev, IDirect3DBaseTexture9* base, const std::string& name, std::string& fileOut) {
    if (base->GetType() == D3DRTYPE_CUBETEXTURE) return CubeMeans(dev, static_cast<IDirect3DCubeTexture9*>(base));
    if (base->GetType() != D3DRTYPE_TEXTURE) return "not a 2D texture (volume), not saved";
    auto* tex = static_cast<IDirect3DTexture9*>(base);
    D3DSURFACE_DESC d{};
    if (FAILED(tex->GetLevelDesc(0, &d))) return "GetLevelDesc failed";
    if (kPublicBuild.load(std::memory_order_relaxed)) return "image saved only in developer mode";
    const bool dxt = IsDxt(d.Format) && d.Pool != D3DPOOL_DEFAULT && d.Width <= 2048 && d.Height <= 2048;
    if (!dxt && (!FmtName(d.Format) || IsDxt(d.Format) || Bpp(d.Format) == 0 || d.Format == static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z')) ||
                 d.Format == static_cast<D3DFORMAT>(MAKEFOURCC('A', 'T', 'I', '2'))))
        return "compressed/depth format, not saved";
    float probe[4];
    BYTE zero[16] = {};
    if (!dxt && !Texel(d.Format, zero, probe)) return "format not supported, not saved";

    IDirect3DSurface9* src = nullptr;
    IDirect3DSurface9* sys = nullptr;
    if (FAILED(tex->GetSurfaceLevel(0, &src))) return "GetSurfaceLevel failed";
    IDirect3DSurface9* readable = src;
    if (d.Pool == D3DPOOL_DEFAULT) {
        if (!(d.Usage & D3DUSAGE_RENDERTARGET)) {
            src->Release();
            return "DEFAULT texture without render target, not readable";
        }
        if (FAILED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) || FAILED(dev->GetRenderTargetData(src, sys))) {
            if (sys) sys->Release();
            src->Release();
            return "GPU copy failed";
        }
        readable = sys;
    }
    D3DLOCKED_RECT lr{};
    if (FAILED(readable->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
        if (sys) sys->Release();
        src->Release();
        return "LockRect failed";
    }
    // DXT: decode to A8R8G8B8 first, then read it like any other texture
    const std::vector<BYTE> decoded = dxt ? DecodeDxt(d.Format, static_cast<const BYTE*>(lr.pBits), lr.Pitch, d.Width, d.Height) : std::vector<BYTE>{};
    const D3DFORMAT fmt = dxt ? D3DFMT_A8R8G8B8 : d.Format;
    const BYTE* bits = dxt ? decoded.data() : static_cast<const BYTE*>(lr.pBits);
    const size_t pitch = dxt ? static_cast<size_t>(d.Width) * 4 : static_cast<size_t>(lr.Pitch);
    const UINT bpp = Bpp(fmt);
    // pass 1: the stats (and the scale); pass 2 writes the 8-bit pixels directly (07/10: no float copies of a 5632x5632 map)
    double sum[4] = {};
    float mx[4] = {-1e30f, -1e30f, -1e30f, -1e30f}, mn[4] = {1e30f, 1e30f, 1e30f, 1e30f};
    const bool gpuCheck = d.Pool == D3DPOOL_MANAGED && d.Width * d.Height <= kMaxGpuReadTexels && GpuComparable(fmt);
    std::vector<float> game(gpuCheck ? static_cast<size_t>(d.Width) * d.Height * 4 : 0);
    for (UINT y = 0; y < d.Height; y++) {
        const BYTE* row = bits + static_cast<size_t>(y) * pitch;
        for (UINT x = 0; x < d.Width; x++) {
            float t[4];
            Texel(fmt, row + x * bpp, t);
            if (gpuCheck) std::memcpy(&game[(static_cast<size_t>(y) * d.Width + x) * 4], t, 16);
            for (int c = 0; c < 4; c++) {
                if (!std::isfinite(t[c])) t[c] = 0;
                sum[c] += t[c];
                mx[c] = std::max(mx[c], t[c]);
                mn[c] = std::min(mn[c], t[c]);
            }
        }
    }
    const float peak = std::max({mx[0], mx[1], mx[2], 1e-6f});
    const float scale = peak > 1.0f ? 1.0f / peak : 1.0f;
    const bool hasAlpha = mx[3] > mn[3]; // the alpha channel carries data (e.g. room light maps): T<n>_..._alpha.png, grey = alpha
    const size_t px = static_cast<size_t>(d.Width) * d.Height;
    std::vector<BYTE> bgr(px * 3), grey(hasAlpha ? px : 0);
    auto q = [](float v) { return static_cast<BYTE>(std::clamp(std::isfinite(v) ? v : 0.f, 0.f, 1.f) * 255.f + 0.5f); };
    for (UINT y = 0; y < d.Height; y++) {
        const BYTE* row = bits + static_cast<size_t>(y) * pitch;
        for (UINT x = 0; x < d.Width; x++) {
            float t[4];
            Texel(fmt, row + x * bpp, t);
            const size_t i = static_cast<size_t>(y) * d.Width + x;
            bgr[i * 3] = q(t[2] * scale);
            bgr[i * 3 + 1] = q(t[1] * scale);
            bgr[i * 3 + 2] = q(t[0] * scale);
            if (hasAlpha) grey[i] = q(t[3]);
        }
    }
    readable->UnlockRect();
    if (sys) sys->Release();
    src->Release();
    const std::string gpuNote = gpuCheck ? CompareWithGpu(dev, tex, d.Width, d.Height, game) : std::string{};

    std::error_code dirError; // (07/10: the throwing overload could end the game; a failed folder just fails the writes below)
    std::filesystem::create_directories(CapDir(), dirError);
    const std::string file = std::format("{}_{}x{}_{}.png", name, d.Width, d.Height, FmtStr(d.Format));
    // lossless PNG on the capture writer thread (07/10: the BMPs were ~121 MB each); the same 8-bit pixels the BMP had
    Captures::WritePngAsync(PngOwner(), CapDir() / file, std::move(bgr), d.Width, d.Height, 3);
    fileOut = file;
    if (hasAlpha) Captures::WritePngAsync(PngOwner(), CapDir() / (file.substr(0, file.size() - 4) + "_alpha.png"), std::move(grey), d.Width, d.Height, 1);
    const double n = static_cast<double>(d.Width) * d.Height;
    return std::format("salva {}; media RGBA=({:.3f} {:.3f} {:.3f} {:.3f}) min=({:.3f} {:.3f} {:.3f}) max=({:.3f} {:.3f} {:.3f} {:.3f}){}", file, sum[0] / n, sum[1] / n,
        sum[2] / n, sum[3] / n, mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], mx[3], scale < 1.0f ? std::format(" (imagem escalada por 1/{:.2f})", peak) : "") + gpuNote;
}

std::string TexDesc(IDirect3DBaseTexture9* t) {
    if (!t) return "nenhuma";
    if (t->GetType() == D3DRTYPE_TEXTURE) {
        D3DSURFACE_DESC d{};
        static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &d);
        return std::format("2D {}x{} {} {}{} mips={}", d.Width, d.Height, FmtStr(d.Format), d.Pool == D3DPOOL_DEFAULT ? "DEFAULT" : "MANAGED/SYS",
            (d.Usage & D3DUSAGE_RENDERTARGET) ? " RT" : "", t->GetLevelCount());
    }
    if (t->GetType() == D3DRTYPE_CUBETEXTURE) return "cubo";
    return "volume";
}

IDirect3DTexture9* SolidTexture(IDirect3DDevice9* dev, IDirect3DTexture9*& slot, DWORD color) {
    if (slot) return slot;
    if (FAILED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &slot, nullptr))) return nullptr;
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(slot->LockRect(0, &lr, nullptr, 0))) {
        *static_cast<DWORD*>(lr.pBits) = color;
        slot->UnlockRect(0);
    }
    return slot;
}

bool AnyBlank() {
    for (auto& t : g_textures)
        if (t.blank) return true;
    return false;
}

// The positions of the vertices a draw reads (POSITION 0 of its declaration, as stored), read-only; up to 20000. The wall
// shader scales them by 1/256 into lot space (x, z; y full height), so the wall block can tell where a wall is drawn.
std::vector<std::array<float, 4>> ReadPositions(IDirect3DDevice9* dev, UINT first, UINT count, WallMesh& mesh) {
    std::vector<std::array<float, 4>> out;
    if (count == 0 || count > 20000) return out;
    IDirect3DVertexDeclaration9* decl = nullptr;
    if (FAILED(dev->GetVertexDeclaration(&decl)) || !decl) return out;
    D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1] = {};
    UINT ne = MAXD3DDECLLENGTH + 1;
    const bool okDecl = SUCCEEDED(decl->GetDeclaration(el, &ne));
    decl->Release();
    if (!okDecl) return out;
    const D3DVERTEXELEMENT9* pos = nullptr;
    for (UINT i = 0; i < ne && el[i].Stream != 0xFF; i++)
        if (el[i].Usage == D3DDECLUSAGE_POSITION && el[i].UsageIndex == 0) pos = &el[i];
    if (!pos) return out;
    for (UINT i = 0; i < ne && el[i].Stream != 0xFF; ++i)
        mesh.declaration += std::format(" stream={} offset={} type={} usage={} index={};", el[i].Stream, el[i].Offset, el[i].Type, el[i].Usage, el[i].UsageIndex);
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(dev->GetStreamSource(pos->Stream, &vb, &off, &stride)) || !vb) return out;
    D3DVERTEXBUFFER_DESC d{};
    vb->GetDesc(&d);
    const uint64_t begin = static_cast<uint64_t>(off) + static_cast<uint64_t>(first) * stride, bytes = static_cast<uint64_t>(count) * stride;
    // Position decoding below may read sixteen bytes from its element.
    const UINT posBytes = pos->Type == D3DDECLTYPE_FLOAT3 ? 12 : pos->Type == D3DDECLTYPE_FLOAT4 ? 16 :
                          pos->Type == D3DDECLTYPE_UBYTE4 ? 4 : 8;
    void* p = nullptr;
    const bool keepMesh = pos->Stream == 0 && bytes <= 1024 * 1024 && bytes <= kMeshBudget - g_meshBytes;
    if (keepMesh) mesh.vertices.resize(static_cast<size_t>(bytes));
    out.reserve(count);
    if (stride >= 8 && pos->Offset <= stride && posBytes <= stride - pos->Offset && d.Pool != D3DPOOL_DEFAULT && begin <= d.Size && bytes <= d.Size - begin &&
        SUCCEEDED(vb->Lock(static_cast<UINT>(begin), static_cast<UINT>(bytes), &p, D3DLOCK_READONLY)) && p) {
        const BYTE* b = static_cast<const BYTE*>(p);
        if (keepMesh) {
            std::memcpy(mesh.vertices.data(), b, static_cast<size_t>(bytes));
            mesh.stride = stride;
            mesh.first = first;
            g_meshBytes += static_cast<size_t>(bytes);
        }
        for (UINT i = 0; i < count; i++) {
            const BYTE* v = b + static_cast<size_t>(i) * stride + pos->Offset;
            std::array<float, 4> f{0, 0, 0, 1};
            switch (pos->Type) {
                case D3DDECLTYPE_FLOAT3: std::memcpy(f.data(), v, 12); break;
                case D3DDECLTYPE_FLOAT4: std::memcpy(f.data(), v, 16); break;
                case D3DDECLTYPE_SHORT4: for (int k = 0; k < 4; k++) f[k] = reinterpret_cast<const int16_t*>(v)[k]; break;
                case D3DDECLTYPE_UBYTE4: for (int k = 0; k < 4; k++) f[k] = v[k]; break;
                case D3DDECLTYPE_FLOAT16_4: {
                    for (int k = 0; k < 4; k++) {
                        const uint16_t h = reinterpret_cast<const uint16_t*>(v)[k];
                        const int e = (h >> 10) & 31, m = h & 1023;
                        const float val = e == 0 ? m / 1024.0f / 16384.0f : (1.0f + m / 1024.0f) * Pow2(e - 15);
                        f[k] = (h & 0x8000) ? -val : val;
                    }
                    break;
                }
                default: i = count; continue;
            }
            out.push_back(f);
        }
        vb->Unlock();
    } else std::vector<BYTE>().swap(mesh.vertices);
    vb->Release();
    return out;
}

void ReadWallIndices(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, UINT prims, UINT start, INT base, UINT minVertex, WallMesh& mesh) {
    mesh.startIndex = start;
    mesh.baseVertex = base;
    mesh.minVertex = minVertex;
    if (mesh.vertices.empty()) { mesh.status = "vertex data unavailable or capture budget reached"; return; }
    const uint64_t count = type == D3DPT_TRIANGLELIST ? static_cast<uint64_t>(prims) * 3 :
                           type == D3DPT_TRIANGLESTRIP ? static_cast<uint64_t>(prims) + 2 : 0;
    if (!count || count > 60000) { mesh.status = "unsupported topology or index count"; return; }
    IDirect3DIndexBuffer9* ib = nullptr;
    if (FAILED(dev->GetIndices(&ib)) || !ib) { mesh.status = "index buffer unavailable"; return; }
    D3DINDEXBUFFER_DESC desc{};
    const bool described = SUCCEEDED(ib->GetDesc(&desc));
    const UINT width = desc.Format == D3DFMT_INDEX16 ? 2 : desc.Format == D3DFMT_INDEX32 ? 4 : 0;
    const uint64_t begin = static_cast<uint64_t>(start) * width, bytes = count * width;
    void* data = nullptr;
    const bool readable = described && width && desc.Pool != D3DPOOL_DEFAULT && begin <= desc.Size && bytes <= desc.Size - begin && bytes <= kMeshBudget - g_meshBytes;
    if (readable) mesh.indices.resize(static_cast<size_t>(bytes));
    if (readable && SUCCEEDED(ib->Lock(static_cast<UINT>(begin), static_cast<UINT>(bytes), &data, D3DLOCK_READONLY)) && data) {
        std::memcpy(mesh.indices.data(), data, static_cast<size_t>(bytes));
        mesh.indexFormat = desc.Format;
        g_meshBytes += static_cast<size_t>(bytes);
        ib->Unlock();
        mesh.status = "raw draw geometry; apply the captured shader and declaration before interpreting UVs";
    } else {
        std::vector<BYTE>().swap(mesh.indices);
        mesh.status = "index data unavailable or capture budget reached";
    }
    ib->Release();
}

// ---- per-draw work ----
// The current render target's pixel g_pixel as RGBA floats (1 x 1 copies of its format); the copy is kept in `keep` when asked
bool ReadTargetPixel(IDirect3DDevice9* dev, IDirect3DSurface9* target, float out[4], IDirect3DSurface9** keep = nullptr) {
    D3DSURFACE_DESC d{};
    target->GetDesc(&d);
    IDirect3DSurface9 *one = nullptr, *sys = nullptr;
    bool ok = false;
    RECT src{g_pixel.x, g_pixel.y, g_pixel.x + 1, g_pixel.y + 1};
    if (SUCCEEDED(dev->CreateRenderTarget(1, 1, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &one, nullptr)) &&
        SUCCEEDED(dev->CreateOffscreenPlainSurface(1, 1, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) && SUCCEEDED(dev->StretchRect(target, &src, one, nullptr, D3DTEXF_NONE)) &&
        SUCCEEDED(dev->GetRenderTargetData(one, sys))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            ok = Texel(d.Format, static_cast<const BYTE*>(lr.pBits), out);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    if (keep && ok) *keep = one;
    else if (one) one->Release();
    return ok;
}
// (a draw with a room light map or its relit copy bound: a 2D A8R8G8B8 render target) every texld result and input of its
// pixel shader (ps_3_0 or ps_2_x: the interior walls' smooth copies) at the pixel, each drawn by a copy that outputs it (ShaderPatches::ProbeCopy) with no depth test, into
// the pixel only, read back and the pixel put back: what the shader read there, so its colour can be recomputed. In the
// render target's format (8 bits: clamped to 0..1, 1/255 steps)
constexpr int kMaxProbedDraws = 48;
int g_probedDraws = 0;
template <typename DrawFn> std::string ProbeValues(IDirect3DDevice9* dev, IDirect3DPixelShader9* ps, IDirect3DBaseTexture9* const tex[16], DrawFn draw) {
    if (!ps || g_probedDraws >= kMaxProbedDraws) return {};
    bool lit = false;
    for (int s = 0; s < 16 && !lit; s++) {
        IDirect3DTexture9* t2 = nullptr;
        if (!tex[s] || FAILED(tex[s]->QueryInterface(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&t2))) || !t2) continue;
        D3DSURFACE_DESC d{};
        lit = SUCCEEDED(t2->GetLevelDesc(0, &d)) && d.Format == D3DFMT_A8R8G8B8 && (d.Usage & D3DUSAGE_RENDERTARGET);
        t2->Release();
    }
    UINT size = 0;
    if (!lit || FAILED(ps->GetFunction(nullptr, &size)) || size < 8 || size > 65536) return {};
    std::vector<DWORD> code(size / 4);
    if (FAILED(ps->GetFunction(code.data(), &size)) || (code[0] != 0xFFFF0300 && code[0] != 0xFFFF0201 && code[0] != 0xFFFF0200)) return {};
    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target)) || !target) return {};
    g_probedDraws++;
    float was[4];
    IDirect3DSurface9* saved = nullptr;
    std::string line;
    if (ReadTargetPixel(dev, target, was, &saved)) {
        const D3DRENDERSTATETYPE st[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE,
                                         D3DRS_SCISSORTESTENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_CULLMODE};
        const DWORD want[] = {FALSE, FALSE, FALSE, FALSE, FALSE, 0xF, TRUE, FALSE, D3DCULL_NONE};
        DWORD old[std::size(st)];
        for (size_t i = 0; i < std::size(st); i++) dev->GetRenderState(st[i], &old[i]), dev->SetRenderState(st[i], want[i]);
        RECT oldRect{}, px{g_pixel.x, g_pixel.y, g_pixel.x + 1, g_pixel.y + 1};
        dev->GetScissorRect(&oldRect);
        dev->SetScissorRect(&px);
        for (int k = 0; k < 24; k++) {
            std::vector<DWORD> copy;
            std::string what;
            if (!ShaderPatches::ProbeCopy(code, k, copy, what)) break;
            IDirect3DPixelShader9* probe = nullptr;
            if (FAILED(dev->CreatePixelShader(copy.data(), &probe)) || !probe) continue;
            dev->StretchRect(saved, nullptr, target, &px, D3DTEXF_NONE); // (the pixel as it was: a killed pixel shows it)
            dev->SetPixelShader(probe);
            g_inProbeCall = true;
            draw();
            g_inProbeCall = false;
            float v[4] = {-1, -1, -1, -1};
            ReadTargetPixel(dev, target, v);
            line += std::format("{}{} ({:.4f} {:.4f} {:.4f} {:.4f})", line.empty() ? "" : "; ", what, v[0], v[1], v[2], v[3]);
            probe->Release();
        }
        dev->SetPixelShader(ps);
        dev->StretchRect(saved, nullptr, target, &px, D3DTEXF_NONE); // (the pixel put back)
        dev->SetScissorRect(&oldRect);
        for (size_t i = 0; i < std::size(st); i++) dev->SetRenderState(st[i], old[i]);
        line += std::format(" | the pixel before the draw ({:.4f} {:.4f} {:.4f} {:.4f})", was[0], was[1], was[2], was[3]);
    }
    if (saved) saved->Release();
    target->Release();
    return line;
}

template <typename DrawFn> D3D9Hooks::HookAction OnDraw(IDirect3DDevice9* dev, const char* kind, D3DPRIMITIVETYPE type, UINT prims, DrawFn draw, UINT firstVertex = 0, UINT vertexCount = 0,
                                                     UINT startIndex = 0, INT baseVertex = 0, UINT minVertex = 0) {
    if (g_inProbeCall) return D3D9Hooks::HookAction::Continue;

    if (g_state == State::Capturing && g_draws.size() < kMaxDraws) {
        IDirect3DSurface9* rt = nullptr;
        D3DSURFACE_DESC rd{};
        bool screenSized = false;
        if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt) {
            rt->GetDesc(&rd);
            screenSized = rd.Width == g_bbWidth && rd.Height == g_bbHeight;
            rt->Release();
        }
        if (screenSized) {
            DrawRec r;
            r.index = static_cast<int>(g_draws.size());
            r.kind = kind;
            r.type = type;
            r.prims = prims;
            for (DWORD s = 0; s < 16; s++) dev->GetTexture(s, &r.tex[s]); // AddRef'd, released later
            for (DWORD s = 0; s < 16; s++) {
                dev->GetSamplerState(s, D3DSAMP_MINFILTER, &r.filt[s][0]);
                dev->GetSamplerState(s, D3DSAMP_MAGFILTER, &r.filt[s][1]);
                dev->GetSamplerState(s, D3DSAMP_MIPFILTER, &r.filt[s][2]);
            }
            D3D9Hooks::SettleDeferredShaders(dev);
            dev->GetVertexShader(&r.vs);
            dev->GetPixelShader(&r.ps);
            for (int i = 0; i < 14; i++) dev->GetRenderState(kRecordedStates[i], &r.rs[i]);
            static float tmp[kVsConsts][4];
            std::memset(tmp, 0, sizeof tmp);
            dev->GetPixelShaderConstantF(0, &tmp[0][0], kPsConsts);
            for (int i = 0; i < kPsConsts; i++)
                if (tmp[i][0] != 0 || tmp[i][1] != 0 || tmp[i][2] != 0 || tmp[i][3] != 0) r.psc.push_back({i, {tmp[i][0], tmp[i][1], tmp[i][2], tmp[i][3]}});
            std::memset(tmp, 0, sizeof tmp);
            dev->GetVertexShaderConstantF(0, &tmp[0][0], kVsConsts);
            for (int i = 0; i < kVsConsts; i++)
                if (tmp[i][0] != 0 || tmp[i][1] != 0 || tmp[i][2] != 0 || tmp[i][3] != 0) r.vsc.push_back({i, {tmp[i][0], tmp[i][1], tmp[i][2], tmp[i][3]}});
            r.bridge = LotLightBridge::DescribeDraw();
            if (std::strcmp(kind, "DIP") == 0) r.instances = ReadInstances(dev);
            // Read wall geometry only when the shader identifies its clip/world matrices.
            if (vertexCount) {
                UINT codeBytes=0;std::vector<DWORD> wallCode;
                if(r.vs && SUCCEEDED(r.vs->GetFunction(nullptr,&codeBytes)) && codeBytes>=8 && codeBytes<=65536 && !(codeBytes%4)) {
                    wallCode.resize(codeBytes/4);
                    if(FAILED(r.vs->GetFunction(wallCode.data(),&codeBytes))) wallCode.clear();
                }
                bool rigid=ShaderPatches::FindWallMatrices(wallCode,r.wallMatrices);
                for (int k = r.wallMatrices.world; k < r.wallMatrices.world+3 && rigid; k++) {
                    const float l = std::sqrt(tmp[k][0] * tmp[k][0] + tmp[k][1] * tmp[k][1] + tmp[k][2] * tmp[k][2]);
                    rigid = l > 0.99f && l < 1.01f;
                }
                if (rigid) {
                    r.verts = ReadPositions(dev, firstVertex, vertexCount, r.mesh);
                    if (std::strcmp(kind, "DIP") == 0) ReadWallIndices(dev, type, prims, startIndex, baseVertex, minVertex, r.mesh);
                    else r.mesh.status = "non-indexed raw draw geometry";
                }
            }

            IDirect3DQuery9* q = nullptr;
            if (r.index < static_cast<int>(g_queryPool.size())) q = g_queryPool[r.index];
            else if (SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_OCCLUSION, &q))) g_queryPool.push_back(q);
            if (q) {
                DWORD cw0, cw1, cw2, cw3, zw, swm, sc;
                RECT oldRect{};
                dev->GetRenderState(D3DRS_COLORWRITEENABLE, &cw0);
                dev->GetRenderState(D3DRS_COLORWRITEENABLE1, &cw1);
                dev->GetRenderState(D3DRS_COLORWRITEENABLE2, &cw2);
                dev->GetRenderState(D3DRS_COLORWRITEENABLE3, &cw3);
                dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
                dev->GetRenderState(D3DRS_STENCILWRITEMASK, &swm);
                dev->GetRenderState(D3DRS_SCISSORTESTENABLE, &sc);
                dev->GetScissorRect(&oldRect);
                RECT px{g_pixel.x, g_pixel.y, g_pixel.x + 1, g_pixel.y + 1};
                dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE1, 0);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE2, 0);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE3, 0);
                dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0);
                dev->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
                dev->SetScissorRect(&px);
                q->Issue(D3DISSUE_BEGIN);
                g_inProbeCall = true;
                draw();
                g_inProbeCall = false;
                q->Issue(D3DISSUE_END);
                dev->SetScissorRect(&oldRect);
                dev->SetRenderState(D3DRS_SCISSORTESTENABLE, sc);
                dev->SetRenderState(D3DRS_STENCILWRITEMASK, swm);
                dev->SetRenderState(D3DRS_ZWRITEENABLE, zw);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE3, cw3);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE2, cw2);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE1, cw1);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE, cw0);
                r.query = q;
            }
            // probed only when the draw covers the pixel (its query answered now): the 48 probed draws are the pixel's, not
            // the first lit draws of the frame
            DWORD covered = 0;
            if (q) {
                const ULONGLONG until = GetTickCount64() + 50;
                HRESULT hr;
                while ((hr = q->GetData(&covered, sizeof(covered), D3DGETDATA_FLUSH)) == S_FALSE && GetTickCount64() < until) {}
                if (hr != S_OK) covered = 1; // unknown: probed as before
            }
            if (!q || covered) r.probes = ProbeValues(dev, r.ps, r.tex, draw);
            g_draws.push_back(std::move(r)); // reserved at capture start: never reallocates, cannot throw
        }
    }

    if (AnyBlank()) {
        IDirect3DBaseTexture9* saved[16] = {};
        bool swapped = false;
        IDirect3DTexture9* repl = g_blankWhite ? SolidTexture(dev, g_whiteTex, 0xFFFFFFFF) : SolidTexture(dev, g_blackTex, 0xFF000000);
        if (repl) {
            for (DWORD s = 0; s < 16; s++) {
                IDirect3DBaseTexture9* t = nullptr;
                dev->GetTexture(s, &t);
                if (!t) continue;
                bool hit = false;
                for (auto& info : g_textures)
                    if (info.blank && info.tex == t) hit = true;
                if (hit) {
                    saved[s] = t; // keep the reference until restored
                    dev->SetTexture(s, repl);
                    swapped = true;
                } else
                    t->Release();
            }
        }
        if (swapped) {
            g_inProbeCall = true;
            draw();
            g_inProbeCall = false;
            for (DWORD s = 0; s < 16; s++)
                if (saved[s]) {
                    dev->SetTexture(s, saved[s]);
                    saved[s]->Release();
                }
            return D3D9Hooks::HookAction::Skip;
        }
    }
    return D3D9Hooks::HookAction::Continue;
}

void RegisterHooks() {
    if (g_hooksRegistered) return;
    D3D9Hooks::ObserveReissuedDraws(kHookName); // probes the replaced draws as drawn (as before)
    D3D9Hooks::RegisterDrawIndexedPrimitive(kHookName,
        [](D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, INT bvi, UINT minV, UINT numV, UINT start, UINT prims) {
            return OnDraw(ctx.device, "DIP", type, prims, [&]() { ctx.device->DrawIndexedPrimitive(type, bvi, minV, numV, start, prims); }, static_cast<UINT>(static_cast<int64_t>(bvi) + minV), numV, start, bvi, minV);
        },
        D3D9Hooks::Priority::Last);
    D3D9Hooks::RegisterDrawPrimitive(kHookName,
        [](D3D9Hooks::DeviceContext& ctx, D3DPRIMITIVETYPE type, UINT start, UINT prims) {
            return OnDraw(ctx.device, "DP", type, prims, [&]() { ctx.device->DrawPrimitive(type, start, prims); }, start, type == D3DPT_TRIANGLELIST ? prims * 3 : prims + 2);
        },
        D3D9Hooks::Priority::Last);
    g_hooksRegistered = true;
}

void UnregisterHooks() {
    if (!g_hooksRegistered) return;
    D3D9Hooks::UnregisterAll(kHookName);
    g_hooksRegistered = false;
}

void ReleaseDraws() {
    for (auto& d : g_draws) {
        for (auto*& t : d.tex)
            if (t) {
                t->Release();
                t = nullptr;
            }
        if (d.vs) d.vs->Release();
        if (d.ps) d.ps->Release();
        d.vs = nullptr;
        d.ps = nullptr;
    }
    g_draws.clear();
    g_meshBytes = 0;
}
// (development builds, release_debug_buffers) Between captures the room reserved for kMaxDraws records (about 1.7 MB, kept by
// clear()) and the occlusion queries of the last capture are given back; the next capture reserves and creates them again.
// A watch's automatic captures keep them until it ends. A capture only reads the frame: nothing that is lit depends on this.
void ReleaseCaptureBuffers() {
    if (!g_draws.capacity() && g_queryPool.empty()) return;
    ReleaseDraws();
    const uint64_t bytes = ApexMemory::Est::Vec(g_draws) + ApexMemory::Est::Vec(g_queryPool);
    const size_t queries = g_queryPool.size();
    std::vector<DrawRec>().swap(g_draws);
    for (auto* q : g_queryPool)
        if (q) q->Release();
    std::vector<IDirect3DQuery9*>().swap(g_queryPool);
    ApexMemory::NoteReleased("Light Probe (F7): the draw records' reserve and the occlusion queries after a capture", bytes);
    LOG_INFO(std::format("[LightProbe] Capture buffers given back: {:.2f} MiB of draw records, {} occlusion queries", bytes / 1048576.0, queries));
}
void MeasureMemory() {
    static ApexMemory::Cadence cadence;
    if (!cadence.Due()) return;
    using namespace ApexMemory::Est;
    static auto* sDraws = ApexMemory::Register("LightProbe", "draw records of a capture (F7) and its queries");
    static auto* sTex = ApexMemory::Register("LightProbe", "textures listed for the menu (references to game textures)");
    ApexMemory::Set(sDraws,
                    Vec(g_draws, [](const DrawRec& d) { return Vec(d.psc) + Vec(d.vsc) + Str(d.bridge) + Str(d.instances) + Vec(d.verts) + Vec(d.mesh.vertices) + Vec(d.mesh.indices) + Str(d.mesh.declaration) + Str(d.mesh.status); }) + Vec(g_queryPool) +
                        Vec(g_prevPick.psc) + Vec(g_prevPick.vsc) + Str(g_prevPick.bridge),
                    g_draws.size() + g_queryPool.size());
    ApexMemory::Set(sTex, Vec(g_textures, [](const TexInfo& t) { return Str(t.desc) + Str(t.file); }), g_textures.size());
}

using D3DDisassemble_t = HRESULT(WINAPI*)(LPCVOID, SIZE_T, UINT, LPCSTR, ID3DBlob**);

// Saves the shader bytecode and its disassembly (d3dcompiler_47) as LightProbe\<name>.txt
template <typename S> std::string DumpShader(S* shader, const std::string& name) {
    if (!shader) return "nenhum";
    UINT size = 0;
    if (FAILED(shader->GetFunction(nullptr, &size)) || size == 0) return "GetFunction failed";
    std::vector<BYTE> code(size);
    if (FAILED(shader->GetFunction(code.data(), &size))) return "GetFunction failed";
    std::error_code dirError; // (07/10: the throwing overload could end the game; a failed folder just fails the writes below)
    std::filesystem::create_directories(CapDir(), dirError);
    {
        std::ofstream bin(CapDir() / (name + ".bin"), std::ios::binary);
        bin.write(reinterpret_cast<const char*>(code.data()), size);
    }
    static HMODULE mod = LoadLibraryA("d3dcompiler_47.dll");
    static auto dis = mod ? reinterpret_cast<D3DDisassemble_t>(GetProcAddress(mod, "D3DDisassemble")) : nullptr;
    if (!dis) return name + ".bin (no disassembler)";
    ID3DBlob* blob = nullptr;
    if (FAILED(dis(code.data(), size, 0, nullptr, &blob)) || !blob) return name + ".bin (disassembly failed)";
    std::ofstream txt(CapDir() / (name + ".txt"));
    txt.write(static_cast<const char*>(blob->GetBufferPointer()), static_cast<std::streamsize>(strnlen(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize())));
    blob->Release();
    return name + ".txt";
}

void ClearTextures() {
    for (auto& t : g_textures)
        if (t.tex) t.tex->Release();
    g_textures.clear();
}

// The final colour on screen at the probed pixel (back buffer, 8 bits per channel).
bool ReadScreenPixel(IDirect3DDevice9* dev, float out[3]) {
    IDirect3DSurface9 *bb = nullptr, *rt = nullptr, *sys = nullptr;
    bool ok = false;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC d{};
        bb->GetDesc(&d);
        if ((d.Format == D3DFMT_X8R8G8B8 || d.Format == D3DFMT_A8R8G8B8) && SUCCEEDED(dev->CreateRenderTarget(1, 1, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) &&
            SUCCEEDED(dev->CreateOffscreenPlainSurface(1, 1, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr))) {
            RECT src{g_pixel.x, g_pixel.y, g_pixel.x + 1, g_pixel.y + 1};
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(dev->StretchRect(bb, &src, rt, nullptr, D3DTEXF_NONE)) && SUCCEEDED(dev->GetRenderTargetData(rt, sys)) &&
                SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
                const DWORD c = *static_cast<const DWORD*>(lr.pBits);
                out[0] = ((c >> 16) & 0xFF) / 255.0f;
                out[1] = ((c >> 8) & 0xFF) / 255.0f;
                out[2] = (c & 0xFF) / 255.0f;
                sys->UnlockRect();
                ok = true;
            }
        }
    }
    if (sys) sys->Release();
    if (rt) rt->Release();
    if (bb) bb->Release();
    return ok;
}

// Two captures in a row (piece A, then piece B of a modular object): which constants of the object draw differ.
void WriteComparison(std::ostream& out, const Pick& a, const Pick& b) {
    out << "== COMPARED WITH THE PREVIOUS CAPTURE (the object's draw at each pixel) ==\n";
    auto line = [&](const char* name, const Pick& p) {
        out << std::format("{}: pixel ({}, {}) draw #{} VS={:08X} PS={:08X} colour on screen {}\n   mod: {}\n", name, p.pixel.x, p.pixel.y, p.index, p.vs, p.ps,
            p.hasColor ? std::format("({:.3f} {:.3f} {:.3f})", p.color[0], p.color[1], p.color[2]) : std::string("(not read)"), p.bridge);
    };
    line("anterior", a);
    line("agora", b);
    out << (a.vs == b.vs && a.ps == b.ps ? "mesmo par de shaders\n" : "SHADERS DIFERENTES\n");
    auto diff = [&](const char* name, const ConstList& x, const ConstList& y) {
        std::map<int, std::pair<std::array<float, 4>, std::array<float, 4>>> m;
        for (const auto& [i, v] : x) m[i].first = v;
        for (const auto& [i, v] : y) m[i].second = v;
        int n = 0;
        out << name << " diferentes:";
        for (const auto& [i, p] : m) {
            bool differs = false;
            for (int k = 0; k < 4; k++) differs |= std::fabs(p.first[k] - p.second[k]) > 1e-4f * std::max(1.0f, std::fabs(p.first[k]));
            if (!differs) continue;
            n++;
            out << std::format("\n   [{}] antes ({:.4g} {:.4g} {:.4g} {:.4g}) agora ({:.4g} {:.4g} {:.4g} {:.4g})", i, p.first[0], p.first[1], p.first[2], p.first[3], p.second[0],
                p.second[1], p.second[2], p.second[3]);
        }
        out << std::format("\n   ({} registros)\n", n);
    };
    diff("PS", a.psc, b.psc);
    diff("VS", a.vsc, b.vsc);
    out << "\n";
}

// The wall under the pixel (06/10: the light of an outside sconce sat well below it on its wall): the pixel's ray from a
// draw whose vertex shader has local -> clip in c4..c7 and local -> world in c8..c10 (the game's wall shader), handed to
// LevelLightShare::WallNotesOnRay. Empty when the draw has no such matrices.
std::string WallUnderPixel(const DrawRec& d) {
    const int clipBase=d.wallMatrices.clip,worldBase=d.wallMatrices.world;
    if(clipBase<0 || worldBase<0 || clipBase+3>=kVsConsts || worldBase+2>=kVsConsts) return {};
    float m[kVsConsts][4] = {};
    bool have[kVsConsts] = {};
    for (const auto& [i, v] : d.vsc)
        if (i >= 0 && i < kVsConsts) {
            std::memcpy(m[i], v.data(), sizeof m[i]);
            have[i] = true;
        }
    for (int i=clipBase;i<clipBase+4;++i) if(!have[i]) return {};
    for (int i=worldBase;i<worldBase+3;++i) if(!have[i]) return {};
    // local -> world must be a rotation (the lot's) plus a translation
    for (int r = worldBase; r < worldBase+3; r++) {
        const float l = std::sqrt(m[r][0] * m[r][0] + m[r][1] * m[r][1] + m[r][2] * m[r][2]);
        if (!(l > 0.99f && l < 1.01f)) return {};
    }
    // Inverse of the shader's local-to-clip rows, Gauss-Jordan.
    double a[4][8] = {};
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) a[r][c] = m[clipBase + r][c];
        a[r][4 + r] = 1;
    }
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-12) return {};
        for (int k = 0; k < 8; k++) std::swap(a[c][k], a[p][k]);
        const double inv = 1.0 / a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] *= inv;
        for (int r = 0; r < 4; r++)
            if (r != c) {
                const double f = a[r][c];
                for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
            }
    }
    const double x = (g_pixel.x + 0.5) / g_bbWidth * 2.0 - 1.0, y = 1.0 - (g_pixel.y + 0.5) / g_bbHeight * 2.0;
    float pw[2][3];
    for (int z = 0; z < 2; z++) {
        const double clip[4] = {x, y, static_cast<double>(z), 1.0};
        double l[4] = {};
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) l[r] += a[r][4 + c] * clip[c];
        if (std::fabs(l[3]) < 1e-12) return {};
        const double lp[4] = {l[0] / l[3], l[1] / l[3], l[2] / l[3], 1.0};
        for (int r = 0; r < 3; r++) pw[z][r] = static_cast<float>(m[worldBase + r][0] * lp[0] + m[worldBase + r][1] * lp[1] + m[worldBase + r][2] * lp[2] + m[worldBase + r][3]);
    }
    const float dir[3] = {pw[1][0] - pw[0][0], pw[1][1] - pw[0][1], pw[1][2] - pw[0][2]};
    float hit[3] = {1e30f, 0, 0};
    std::string s = LevelLightShare::WallNotesOnRay(pw[0], dir, hit);
    if (!s.empty()) s = "Historical lighting-wall candidate; not a match to the draw's UVs.\n" + s;
    // where the wall is drawn: the draw's vertices near the hit (the wall shader: lot space = stored / 256, y full height)
    if (hit[0] < 1e29f && !d.verts.empty()) {
        float lo = 1e30f, hi = -1e30f;
        int nNear = 0;
        for (const auto& v : d.verts) {
            const float l[3] = {v[0] / 256.0f, v[1] / 256.0f, v[2] / 256.0f};
            float wp[3];
            for (int r = 0; r < 3; r++) wp[r] = m[worldBase + r][0] * l[0] + m[worldBase + r][1] * l[1] + m[worldBase + r][2] * l[2] + m[worldBase + r][3];
            const float dx = wp[0] - hit[0], dz = wp[2] - hit[2];
            if (dx * dx + dz * dz > 0.6f * 0.6f) continue;
            nNear++;
            lo = std::min(lo, wp[1]);
            hi = std::max(hi, wp[1]);
        }
        s += nNear ? std::format("      drawn here (the draw's {} vertices within 0.6 m of the pixel, of {}): from y {:.3f} to {:.3f} ({:.3f} m tall); the pixel is {:.3f} m above that foot\n",
                                nNear, d.verts.size(), lo, hi, hi - lo, hit[1] - lo)
                  : std::format("      drawn here: none of the draw's {} vertices lie within 0.6 m of the pixel\n", d.verts.size());
    } else if (d.verts.empty())
        s += "      drawn here: the draw's vertices were not readable\n";
    return s;
}

void FinishCapture(IDirect3DDevice9* dev) {
    // Collect occlusion results
    const auto t0 = std::chrono::steady_clock::now();
    size_t pending = 0;
    do {
        pending = 0;
        for (auto& d : g_draws) {
            if (d.resolved || !d.query) continue;
            DWORD n = 0;
            const HRESULT hr = d.query->GetData(&n, sizeof(n), D3DGETDATA_FLUSH);
            if (hr == S_OK) {
                d.samples = n;
                d.resolved = true;
            } else if (hr == S_FALSE)
                pending++;
            else
                d.resolved = true;
        }
        if (pending) Sleep(1);
    } while (pending && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(1500));

    ClearTextures();
    StartCaptureFolder();
    std::map<IDirect3DBaseTexture9*, int> texIndex;
    std::ostringstream out; // written to the capture folder and to ApexRadiance_LightProbe.txt (the latest) at the end
    out << std::format("Apex Radiance light capture | {} | pixel ({}, {}) | screen {}x{} | draws on screen: {} | no answer: {}\n", g_capName, g_pixel.x, g_pixel.y, g_bbWidth, g_bbHeight,
        g_draws.size(), pending);
    out << "Capture: " << g_captureWhy << "\n";
    out << "States: z/zwrite/zfunc/blend/src/dst/blendop/atest/cw/stencil/cull/srgb/depthbias/slopebias (float bits)\n\n";
    int covering = 0, pickRank = -1;
    const DrawRec* pick = nullptr;
    float screen[3] = {};
    const bool hasColor = ReadScreenPixel(dev, screen);
    for (auto& d : g_draws) {
        if (d.samples == 0) continue;
        covering++;
        out << std::format("== DESENHO #{} {} tipo={} prims={} amostras={} VS={:08X} PS={:08X}\n", d.index, d.kind, static_cast<int>(d.type), d.prims, d.samples,
            reinterpret_cast<uintptr_t>(d.vs), reinterpret_cast<uintptr_t>(d.ps));
        out << "   shaders: VS " << DumpShader(d.vs, std::format("VS_{:08X}", reinterpret_cast<uintptr_t>(d.vs))) << " | PS " << DumpShader(d.ps, std::format("PS_{:08X}", reinterpret_cast<uintptr_t>(d.ps))) << "\n";
        out << "   estados:";
        for (int i = 0; i < 14; i++) out << std::format(" {}={}", kRecordedStateNames[i], d.rs[i]);
        out << "\n";
        for (int s = 0; s < 16; s++) {
            if (!d.tex[s]) continue;
            auto it = texIndex.find(d.tex[s]);
            if (it == texIndex.end()) {
                TexInfo info;
                info.tex = d.tex[s];
                info.tex->AddRef();
                info.desc = TexDesc(d.tex[s]);
                g_textures.push_back(info);
                it = texIndex.emplace(d.tex[s], static_cast<int>(g_textures.size())).first;
            }
            out << std::format("   s{}: T{} {} filtro min/mag/mip={}/{}/{}\n", s, it->second, TexDesc(d.tex[s]), d.filt[s][0], d.filt[s][1], d.filt[s][2]);
        }
        out << "   mod: " << d.bridge << "\n";
        if (!d.probes.empty()) out << "   values at the pixel (in the target's format, before the draw's own blend): " << d.probes << "\n";
        if (!d.instances.empty()) out << "   " << d.instances << "\n";
        if (!d.mesh.status.empty()) {
            out << "   wall mesh: " << d.mesh.status << "\n";
            out << "   wall declaration:" << d.mesh.declaration << "\n";
            out << std::format("   wall mesh range: first={} stride={} base={} min={} start={} indexFormat={}\n", d.mesh.first, d.mesh.stride,
                               d.mesh.baseVertex, d.mesh.minVertex, d.mesh.startIndex, static_cast<int>(d.mesh.indexFormat));
            const auto saveBytes = [&](const char* kind, const std::vector<BYTE>& bytes) {
                if (bytes.empty()) return;
                const std::string name = std::format("Draw_{}_{}.bin", d.index, kind);
                std::ofstream file(CapDir() / name, std::ios::binary);
                file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                file.close();
                out << std::format("   wall mesh {}: {} ({} bytes{})\n", kind, name, bytes.size(), file ? "" : ", write failed");
            };
            saveBytes("vertices", d.mesh.vertices);
            saveBytes("indices", d.mesh.indices);
        }
        out << "   PS c0..c223 (zeros omitidos):";
        for (const auto& [i, v] : d.psc) out << std::format(" [{}]({:.9g} {:.9g} {:.9g} {:.9g})", i, v[0], v[1], v[2], v[3]);
        out << "\n   VS c0..c255 (zeros omitidos):";
        for (const auto& [i, v] : d.vsc) out << std::format(" [{}]({:.9g} {:.9g} {:.9g} {:.9g})", i, v[0], v[1], v[2], v[3]);
        out << "\n\n";
        // the object draw of this pixel, for the comparison with the next capture: the last one the mod lit, else the
        // last one of a rig-lit object, else the last scene draw (a full-screen pass, 2 triangles, only if nothing else)
        const int rank = d.bridge.starts_with("OBJECT") ? 3 : d.bridge.find("object with rig") != std::string::npos ? 2 : d.prims > 2 ? 1 : 0;
        if (!pick || rank >= pickRank) {
            pick = &d;
            pickRank = rank;
        }
    }
    Pick now;
    if (pick) {
        now.valid = true;
        now.pixel = g_pixel;
        now.index = pick->index;
        now.vs = reinterpret_cast<uintptr_t>(pick->vs);
        now.ps = reinterpret_cast<uintptr_t>(pick->ps);
        now.bridge = pick->bridge;
        now.psc = pick->psc;
        now.vsc = pick->vsc;
        now.hasColor = hasColor;
        std::memcpy(now.color, screen, sizeof screen);
    }
    out << std::format("== COR NA TELA NO PIXEL: {}\n\n", hasColor ? std::format("({:.3f} {:.3f} {:.3f})", screen[0], screen[1], screen[2]) : std::string("(not read)"));
    GroundProfile::Write(dev, g_pixel, g_bbWidth, g_bbHeight, CapDir(), out);
    if (g_wantCamera) PostScene::WantCamera(false), g_wantCamera = false;
    // the wall under the pixel: the topmost covering draw with the wall shader's matrices
    for (auto it = g_draws.rbegin(); it != g_draws.rend(); ++it) {
        if (it->samples == 0 || it->prims <= 2) continue;
        const std::string wall = WallUnderPixel(*it);
        if (wall.empty()) continue;
        out << std::format("== PAREDE (desenho #{}): ", it->index) << wall << "\n";
        break;
    }
    // The whole scene: wall vertices transformed by the matrix rows identified in each shader.
    {
        std::vector<LevelLightShare::SurveyPoint> pts;
        for (const auto& d : g_draws) {
            if (d.verts.empty()) continue;
            const int worldBase=d.wallMatrices.world;
            if(worldBase<0) continue;
            float m[3][4] = {};
            int have = 0;
            for (const auto& [i, v] : d.vsc)
                if (i >= worldBase && i < worldBase+3) {
                    std::memcpy(m[i - worldBase], v.data(), sizeof m[0]);
                    have++;
                }
            if (have < 2) continue; // c9 may be (0 1 0 y) only: a row is never all zero, but two are enough to know it was set
            for (const auto& v : d.verts) {
                const float l[3] = {v[0] / 256.0f, v[1] / 256.0f, v[2] / 256.0f};
                LevelLightShare::SurveyPoint p{d.index, 0, 0, 0};
                p.x = m[0][0] * l[0] + m[0][1] * l[1] + m[0][2] * l[2] + m[0][3];
                p.y = m[1][0] * l[0] + m[1][1] * l[1] + m[1][2] * l[2] + m[1][3];
                p.z = m[2][0] * l[0] + m[2][1] * l[1] + m[2][2] * l[2] + m[2][3];
                pts.push_back(p);
            }
        }
        out << "== WALLS IN THE SCENE (every wall on screen: the base the light uses x where the wall is drawn): " << LevelLightShare::WallSurvey(pts) << "\n";
    }
    if (g_prevPick.valid && now.valid) WriteComparison(out, g_prevPick, now);
    if (now.valid) g_prevPick = std::move(now);
    out << "== TEXTURAS DOS DESENHOS QUE PINTAM O PIXEL ==\n";
    for (size_t i = 0; i < g_textures.size(); i++) {
        std::string file;
        const std::string stats = DumpTexture(dev, g_textures[i].tex, std::format("T{}", i + 1), file);
        g_textures[i].file = file;
        out << std::format("T{} {}: {}\n", i + 1, g_textures[i].desc, stats);
    }
    const std::string report = out.str();
    Captures::WriteText(CapDir() / "Light capture.txt", report);
    ReleaseDraws();
    g_status = std::format("Measured: {} draws cover pixel ({}, {}), {} textures saved in Captures\\{}.", covering, g_pixel.x, g_pixel.y, g_textures.size(), g_capName);
    LOG_INFO("[LightProbe] " + g_status);
    Recorder::Note(std::format("[probe] {} ({})", g_capName, g_captureWhy));
    if (!g_into.empty()) {
        g_into.clear();
        return;
    }
    Captures::Finish(g_capDir, std::format("a light capture of the pixel ({}, {}) under the mouse: the {} draws that paint it and their textures ({})", g_pixel.x,
                                           g_pixel.y, covering, g_captureWhy), Captures::CaptureKind::LightCapture);
}

// The next frame's draws over the pixel are recorded (back buffer pixels)
void StartCapture(IDirect3DDevice9* dev, POINT pixel, const std::string& why) {
    g_probedDraws = 0;
    IDirect3DSurface9* bb = nullptr;
    D3DSURFACE_DESC bd{};
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        bb->GetDesc(&bd);
        bb->Release();
    }
    g_bbWidth = bd.Width;
    g_bbHeight = bd.Height;
    g_pixel = pixel;
    g_captureWhy = why;
    ReleaseDraws();
    RegisterHooks();
    if (!g_wantCamera) PostScene::WantCamera(true), g_wantCamera = true; // (the ground profile's view-projection)
    g_state = State::Armed;
    g_status = std::format("Measuring pixel ({}, {})...", g_pixel.x, g_pixel.y);
    LOG_INFO("[LightProbe] Capture requested: " + g_status + " (" + why + ")");
}

} // namespace

namespace LightProbe {

bool Capturing() { return g_state == State::Capturing; }
static bool ProbeAim() { return g_aimOwner.load() == AimFor::Probe; }
bool Busy() { return g_state != State::Idle || (ProbeAim() && (g_aiming.load() || g_aimClick.load() != 0)); }
void Aim(AimFor who) {
    if (who == AimFor::Probe) g_watch = Watch{};
    g_aimClick.store(0);
    g_aimOwner.store(who);
    g_aiming.store(true);
}
bool Aiming() { return g_aiming.load(); }
AimFor AimOwner() { return g_aimOwner.load(); }
void CancelAim() { g_aiming.store(false); g_aimClick.store(0); }
bool TakeLampClick(POINT& clientPixel) {
    if (ProbeAim()) return false;
    const uint64_t click = g_aimClick.exchange(0);
    if (!click) return false;
    clientPixel = {static_cast<short>(click & 0xFFFF), static_cast<short>((click >> 16) & 0xFFFF)};
    return true;
}
bool ConfirmAim(POINT clientPixel) {
    if (ProbeAim() ? !g_aiming.exchange(false) : !g_aiming.load()) return false;
    const uint32_t xy = static_cast<uint16_t>(clientPixel.x) | (static_cast<uint32_t>(static_cast<uint16_t>(clientPixel.y)) << 16);
    g_aimClick.store((uint64_t{1} << 32) | xy);
    return true;
}

void OnPresent(IDirect3DDevice9* dev) {
    if (!dev) return;
    RegisterPaintCheck();
    if (DevSwitches::kCompiled && !kPublicBuild.load(std::memory_order_relaxed)) ServicePaintChecks(dev);
    if (g_state == State::Capturing) {
        g_state = State::Idle;
        FinishCapture(dev);
        if (!AnyBlank()) UnregisterHooks();
    } else if (g_state == State::Armed) {
        // reserve up front so recording a draw (after its probe draw was issued) can never throw
        try {
            g_draws.reserve(kMaxDraws);
            g_state = State::Capturing; // draws of the next frame are recorded
        } catch (...) {
            g_state = State::Idle; // no memory for the capture: skip it
        }
    }
    if (g_state == State::Idle) g_into.clear(); // (a capture that ended early must not send the next one to that folder)
    if (DevSwitches::ReleaseDebugBuffers() && g_state == State::Idle && !g_watch.on) ReleaseCaptureBuffers();
    if (DevSwitches::kCompiled) MeasureMemory(); // development builds (memory_owners)

    // Its shortcut (Hotkeys: Ctrl+Shift+V, 4 or F7 by preset), eaten before the game sees it
    const bool pressed = Hotkeys::Take(Hotkeys::Action::Probe);
    const uint64_t click = ProbeAim() ? g_aimClick.exchange(0) : 0; // (a lamp aiming's click is Sky & Light's)
    if (pressed && g_state != State::Idle) LOG_INFO("[LightProbe] Its shortcut while a capture is still running: ignored");
    const DWORD now = GetTickCount();
    if ((pressed || click) && g_state == State::Idle) {
        IDirect3DSurface9* bb = nullptr;
        D3DSURFACE_DESC bd{};
        if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
            bb->GetDesc(&bd);
            bb->Release();
        }
        D3DDEVICE_CREATION_PARAMETERS cp{};
        dev->GetCreationParameters(&cp);
        POINT p{};
        HWND wnd = cp.hFocusWindow ? cp.hFocusWindow : GetForegroundWindow();
        if (click) {
            p.x = static_cast<short>(click & 0xFFFF);
            p.y = static_cast<short>((click >> 16) & 0xFFFF);
        } else if (!GetCursorPos(&p) || !ScreenToClient(wnd, &p)) return;
        RECT cr{};
        if (!GetClientRect(wnd, &cr) || !bd.Width || !bd.Height) return;
        if ((click || g_aiming.load()) && (!PtInRect(&cr, p) || GetForegroundWindow() != wnd)) return;
        const LONG cw = std::max<LONG>(1, cr.right - cr.left), ch = std::max<LONG>(1, cr.bottom - cr.top);
        POINT pixel{};
        pixel.x = std::clamp<LONG>(static_cast<LONG>(static_cast<double>(p.x) * bd.Width / cw), 0, static_cast<LONG>(bd.Width) - 1);
        pixel.y = std::clamp<LONG>(static_cast<LONG>(static_cast<double>(p.y) * bd.Height / ch), 0, static_cast<LONG>(bd.Height) - 1);
        const bool guided = (ProbeAim() && g_aiming.exchange(false)) || click != 0;
        StartCapture(dev, pixel, guided ? "guided one-shot capture under the mouse" : "requested by the shortcut");
        Captures::Notify(I18n::Tr("Capturing the light under the mouse\xE2\x80\xA6"), 3, Captures::NoteKind::Probe);
        // (one capture: the automatic re-measures 1 s and 3 s after each floor change are off; they filled sessions with
        // captures nobody asked for, and each one relit the lot)
        g_watch = Watch{};
        return;
    }
    // The automatic captures after a floor change
    if (!g_watch.on) return;
    if (static_cast<int32_t>(now - g_watch.until) >= 0 || g_watch.left <= 0) {
        g_watch.on = false;
        return;
    }
    if (g_watch.session != Captures::SessionFolder()) { // its session ended (or another began): no more automatic captures
        Recorder::Note("[probe] capture session ended: automatic captures after floor changes stopped");
        g_watch = Watch{};
        return;
    }
    const std::map<uint32_t, int> shown = ShownStories();
    std::string change;
    for (const auto& [lot, story] : shown)
        if (const auto it = g_watch.stories.find(lot); it != g_watch.stories.end() && it->second != story)
            change += std::format("{}lot {:08X} story {} -> {}", change.empty() ? "" : ", ", lot, it->second, story);
    g_watch.stories = shown;
    if (!change.empty()) {
        g_watch.due.push_back({now + 1000, "automatic, 1 s after the floor change (" + change + ")"});
        g_watch.due.push_back({now + 3000, "automatic, 3 s after the floor change (" + change + ")"});
        Recorder::Note("[probe] floor change (" + change + "): automatic captures in 1 s and 3 s");
    }
    if (g_state == State::Idle && !g_watch.due.empty() && static_cast<int32_t>(now - g_watch.due.front().first) >= 0) {
        const std::string why = g_watch.due.front().second;
        g_watch.due.erase(g_watch.due.begin());
        g_watch.left--;
        StartCapture(dev, g_watch.pixel, why);
    }
}

bool CaptureInto(IDirect3DDevice9* dev, const std::filesystem::path& folder, const char* sub, POINT pixel, const std::string& why) {
    if (g_state != State::Idle || g_aiming.load() || !g_into.empty()) return false;
    g_into = folder;
    g_intoSub = std::filesystem::path(sub).wstring();
    g_watch = Watch{};
    StartCapture(dev, pixel, why);
    return true;
}

std::string SaveMap(IDirect3DDevice9* dev, IDirect3DBaseTexture9* tex, const std::filesystem::path& folder, const std::string& name) {
    if (g_state != State::Idle || !g_into.empty()) return name + ": a light capture was running, not saved";
    g_into = folder;
    g_capDir = folder / L"Maps";
    std::string file;
    const std::string stats = DumpTexture(dev, tex, name, file);
    g_into.clear();
    return std::format("{} {}: {}", name, TexDesc(tex), stats);
}

void RenderUI() {
    ImGui::TextWrapped("Measure: put the mouse over the spot and press Ctrl+Shift+F7. Two measurements in a row (piece A, then piece B) are compared at the end of the file.");
    ImGui::TextWrapped("%s", g_status.c_str());
    if (g_textures.empty()) return;
    ImGui::TextWrapped("Textures used at this pixel. Tick one to replace it with a solid colour and see the effect on screen:");
    bool changed = false;
    changed |= ApexUi::Checkbox("Replace with white (unticked = black)", &g_blankWhite);
    for (size_t i = 0; i < g_textures.size(); i++) {
        const std::string label = std::format("T{}: {}##probe{}", i + 1, g_textures[i].desc, i);
        changed |= ApexUi::Checkbox(label.c_str(), &g_textures[i].blank);
    }
    if (AnyBlank()) RegisterHooks();
    else if (g_state == State::Idle) UnregisterHooks();
    if (ApexUi::TextButton("Untick all")) {
        for (auto& t : g_textures) t.blank = false;
        if (g_state == State::Idle) UnregisterHooks();
    }
    (void)changed;
}

void Shutdown() {
    CancelAim();
    UnregisterHooks();
    ReleaseDraws();
    ClearTextures();
    for (auto* q : g_queryPool)
        if (q) q->Release();
    g_queryPool.clear();
    if (g_blackTex) {
        g_blackTex->Release();
        g_blackTex = nullptr;
    }
    if (g_whiteTex) {
        g_whiteTex->Release();
        g_whiteTex = nullptr;
    }
    if (g_readTexelsPs) g_readTexelsPs->Release(), g_readTexelsPs = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_paintMx);
        for (IDirect3DTexture9* t : g_paintNew) t->Release();
        g_paintNew.clear();
    }
    for (auto& [t, c] : g_paintChecks) t->Release();
    g_paintChecks.clear();
    g_state = State::Idle;
}

} // namespace LightProbe
