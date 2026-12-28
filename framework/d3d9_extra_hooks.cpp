#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"
#include "memory_patch.h"
#include "hook_guard.h"
#include "hook_chain.h"
#include "apex_log.h"
#include "crash_report.h"
#include "game_version.h"
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <format>
#include <mutex>
#include <tuple>
#include <vector>

namespace ExtraHooks {
namespace {
bool FromGame(const void* caller);

using Clear_t = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
using SetDepthStencilSurface_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9*);
using GetDepthStencilSurface_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9**);
using StretchRect_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
using DrawPrimitiveUP_t = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
using DrawIndexedPrimitiveUP_t = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT, const void*, UINT);

Clear_t oClear = nullptr;
SetDepthStencilSurface_t oSetDepthStencilSurface = nullptr;
GetDepthStencilSurface_t oGetDepthStencilSurface = nullptr;
StretchRect_t oStretchRect = nullptr;
DrawPrimitiveUP_t oDrawPrimitiveUP = nullptr;
DrawIndexedPrimitiveUP_t oDrawIndexedPrimitiveUP = nullptr;

std::atomic<ClearObserver> g_clearObs{nullptr};
std::atomic<BeforeClear> g_beforeClear{nullptr};
std::atomic<BeforeClear> g_clearListeners[4]{};
std::atomic<SetDepthStencilObserver> g_setDsObs{nullptr};
std::atomic<StretchRectObserver> g_stretchObs{nullptr};
std::atomic<BeforeStretchRect> g_beforeStretch{nullptr};
std::atomic<BeforeStretchRect> g_stretchListeners[4]{};
std::atomic<DrawUPObserver> g_drawUpObs{nullptr};
std::atomic<BeforeDrawUP> g_beforeDrawUp{nullptr};
std::atomic<DepthSubstitute> g_substitute{nullptr};
std::atomic<DepthReport> g_report{nullptr};

using CreateVertexBuffer_t = HRESULT(__stdcall*)(IDirect3DDevice9*, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**, HANDLE*);
CreateVertexBuffer_t oCreateVertexBuffer = nullptr;
std::atomic<BufferMade> g_bufferMade{nullptr};
HRESULT __stdcall HookedCreateVertexBuffer(IDirect3DDevice9* dev, UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9** buffer, HANDLE* shared) {
    const HRESULT hr = oCreateVertexBuffer(dev, length, usage, fvf, pool, buffer, shared);
    if (const BufferMade made = g_bufferMade.load(); made && SUCCEEDED(hr) && buffer && *buffer) made(*buffer);
    return hr;
}

std::atomic<bool> g_installed{false};
std::atomic<bool> g_attempted{false};

using GetRenderTargetData_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9*, IDirect3DSurface9*);
using ColorFill_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, D3DCOLOR);
using GetRenderTarget_t = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9**);
GetRenderTargetData_t oGetRenderTargetData = nullptr;
ColorFill_t oColorFill = nullptr;
GetRenderTarget_t oGetRenderTarget = nullptr;
std::atomic<SurfaceAccess> g_access{nullptr};
std::atomic<TargetReport> g_targetReport{nullptr};
std::atomic<bool> g_targetInstalled{false};
std::atomic<bool> g_targetAttempted{false};
#ifndef APEX_NO_DEV_TOOLS
std::atomic<bool> g_countRtd{false};
std::atomic<DWORD> g_rtdCalls{0};
std::atomic<LONGLONG> g_rtdTicks{0};
// Who makes the counted calls: calls and time per return address, the 4 costliest logged about every 10 s (while the Frame
// Profiler counts, and always in numbered development builds)
#ifdef APEX_DEVELOPMENT_BUILD_FLAVOR
constexpr bool kRtdCallersAlways = true;
#else
constexpr bool kRtdCallersAlways = false;
#endif
struct RtdCaller {
    uintptr_t ret;
    DWORD calls;
    LONGLONG ticks;
};
std::mutex g_rtdCallerLock;
RtdCaller g_rtdCallers[16] = {}; // filled in order, cleared together (under g_rtdCallerLock, as the two below)
DWORD g_rtdOtherCalls = 0;       // calls from a 17th caller on
ULONGLONG g_rtdCallersSince = 0;

void NoteRtdCaller(uintptr_t ret, LONGLONG ticks) {
    std::lock_guard<std::mutex> lock(g_rtdCallerLock);
    RtdCaller* slot = std::find_if(std::begin(g_rtdCallers), std::end(g_rtdCallers), [ret](const RtdCaller& c) { return c.ret == ret || !c.ret; });
    if (slot == std::end(g_rtdCallers)) {
        g_rtdOtherCalls++;
    } else {
        slot->ret = ret;
        slot->calls++;
        slot->ticks += ticks;
    }
    const ULONGLONG now = GetTickCount64();
    if (!g_rtdCallersSince) g_rtdCallersSince = now;
    if (now - g_rtdCallersSince < 10000) return;
    std::sort(std::begin(g_rtdCallers), std::end(g_rtdCallers), [](const RtdCaller& a, const RtdCaller& b) { // used slots first (DXVK calls can time 0)
        return std::tuple(a.ret != 0, a.ticks, a.calls) > std::tuple(b.ret != 0, b.ticks, b.calls);
    });
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    std::string line = std::format("[ExtraHooks] GetRenderTargetData callers in the last {:.0f} s:", static_cast<double>(now - g_rtdCallersSince) / 1000.0);
    for (int i = 0; i < 4 && g_rtdCallers[i].ret; i++)
        line += std::format("{} {} {} calls {:.1f} ms", i ? ";" : "", HookChain::AddressText(reinterpret_cast<const void*>(g_rtdCallers[i].ret)), g_rtdCallers[i].calls,
                            f.QuadPart ? 1000.0 * static_cast<double>(g_rtdCallers[i].ticks) / static_cast<double>(f.QuadPart) : 0.0);
    if (g_rtdOtherCalls) line += std::format("; {} calls from other callers", g_rtdOtherCalls);
    std::fill(std::begin(g_rtdCallers), std::end(g_rtdCallers), RtdCaller{});
    g_rtdOtherCalls = 0;
    g_rtdCallersSince = now;
    LOG_INFO(line);
}
#endif

inline void BeforeAccess(IDirect3DDevice9* dev, IDirect3DSurface9* a, IDirect3DSurface9* b) {
    if (auto access = g_access.load()) HookGuard::Try("High-precision scene before a back-buffer copy", [&] { access(dev, a, b); });
}

HRESULT __stdcall HookedGetRenderTargetData(IDirect3DDevice9* dev, IDirect3DSurface9* src, IDirect3DSurface9* dst) {
    BeforeAccess(dev, src, dst);
#ifndef APEX_NO_DEV_TOOLS
    // The call alone: DXVK only marks the read-back (the GPU wait lands at the game's later LockRect); the RTX Remix
    // bridge blocks here; native drivers unverified.
    if (kRtdCallersAlways || g_countRtd.load(std::memory_order_relaxed)) {
        LARGE_INTEGER a, b;
        QueryPerformanceCounter(&a);
        const HRESULT hr = oGetRenderTargetData(dev, src, dst);
        QueryPerformanceCounter(&b);
        g_rtdCalls.fetch_add(1, std::memory_order_relaxed);
        g_rtdTicks.fetch_add(b.QuadPart - a.QuadPart, std::memory_order_relaxed);
        uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
        // Steam 1.67.2: the game's render-target copy 0x00610660 has nine callers; tally its own return address instead, 0x98
        // bytes above ours at this call (3 arguments, 3 saved registers, 0x7C of locals)
        if (g_gameVersion == GameVersion::Steam && ret == reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + 0x210762)
            ret = *reinterpret_cast<const uintptr_t*>(static_cast<const char*>(_AddressOfReturnAddress()) + 0x98);
        HookGuard::Try("GetRenderTargetData callers", [&] { NoteRtdCaller(ret, b.QuadPart - a.QuadPart); });
        return hr;
    }
#endif
    return oGetRenderTargetData(dev, src, dst);
}

HRESULT __stdcall HookedColorFill(IDirect3DDevice9* dev, IDirect3DSurface9* surface, const RECT* rect, D3DCOLOR color) {
    BeforeAccess(dev, surface, nullptr);
    for (auto& l : g_stretchListeners) // (a fill writes the surface as a copy into it does)
        if (auto fn = l.load()) fn(dev, nullptr, nullptr, surface, rect, D3DTEXF_NONE);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->copy) tr->copy(dev, "ColorFill", surface, rect);
    return oColorFill(dev, surface, rect, color);
}

HRESULT __stdcall HookedGetRenderTarget(IDirect3DDevice9* dev, DWORD index, IDirect3DSurface9** out) {
    const HRESULT hr = oGetRenderTarget(dev, index, out);
    if (SUCCEEDED(hr) && out && *out) {
        if (auto report = g_targetReport.load()) {
            IDirect3DSurface9* shown = report(*out);
            if (shown && shown != *out) {
                shown->AddRef();
                (*out)->Release();
                *out = shown;
            }
        }
    }
    return hr;
}

HRESULT __stdcall HookedClear(IDirect3DDevice9* dev, DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) {
    if (auto before = g_beforeClear.load()) before(dev, count, rects, flags);
    for (auto& l : g_clearListeners)
        if (auto fn = l.load(std::memory_order_relaxed)) fn(dev, count, rects, flags);
    if (auto obs = g_clearObs.load()) obs(dev, count, flags, color, z);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->clear) tr->clear(dev, count, rects, flags, color);
    return oClear(dev, count, rects, flags, color, z, stencil);
}

HRESULT __stdcall HookedSetDepthStencilSurface(IDirect3DDevice9* dev, IDirect3DSurface9* surface) {
    if (auto obs = g_setDsObs.load()) obs(dev, surface);
    IDirect3DSurface9* bind = surface;
    if (auto sub = g_substitute.load()) bind = sub(surface);
    return oSetDepthStencilSurface(dev, bind);
}

HRESULT __stdcall HookedGetDepthStencilSurface(IDirect3DDevice9* dev, IDirect3DSurface9** out) {
    HRESULT hr = oGetDepthStencilSurface(dev, out);
    if (SUCCEEDED(hr) && out && *out) {
        if (auto report = g_report.load()) {
            IDirect3DSurface9* shown = report(*out);
            if (shown && shown != *out) {
                shown->AddRef();
                (*out)->Release();
                *out = shown;
            }
        }
    }
    return hr;
}

HRESULT __stdcall HookedStretchRect(IDirect3DDevice9* dev, IDirect3DSurface9* src, const RECT* srcRect, IDirect3DSurface9* dst, const RECT* dstRect, D3DTEXTUREFILTERTYPE filter) {
    BeforeAccess(dev, src, dst); // first: the effects PostScene may run here copy the back buffer too
    if (auto before = g_beforeStretch.load())
        HookGuard::Try("PostScene before scene copy", [&] { before(dev, src, srcRect, dst, dstRect, filter); });
    for (auto& l : g_stretchListeners)
        if (auto fn = l.load()) fn(dev, src, srcRect, dst, dstRect, filter);
    if (auto obs = g_stretchObs.load()) obs(dev, src, dst, filter);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->copy) tr->copy(dev, "StretchRect", dst, dstRect);
    return oStretchRect(dev, src, srcRect, dst, dstRect, filter);
}

HRESULT __stdcall HookedDrawPrimitiveUP(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, UINT prims, const void* data, UINT stride) {
    if (GameDrawSkipped(_ReturnAddress(), true)) return D3D_OK;
    D3D9Hooks::SettleDeferredShaders(dev); // (the game's pair before the draw, as the other draws)
    if (auto before = g_beforeDrawUp.load()) before(dev);
    if (auto obs = g_drawUpObs.load()) obs(dev, "DPUP", type, prims);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->draw) D3D9Hooks::g_traceCaller = _ReturnAddress(), tr->draw(dev, "DPUP", type, prims, data, stride, 0);
    return oDrawPrimitiveUP(dev, type, prims, data, stride);
}

HRESULT __stdcall HookedDrawIndexedPrimitiveUP(IDirect3DDevice9* dev, D3DPRIMITIVETYPE type, UINT minIndex, UINT numVerts, UINT prims, const void* idx, D3DFORMAT idxFmt, const void* data, UINT stride) {
    if (GameDrawSkipped(_ReturnAddress(), true)) return D3D_OK;
    D3D9Hooks::SettleDeferredShaders(dev); // (the game's pair before the draw, as the other draws)
    if (auto before = g_beforeDrawUp.load()) before(dev);
    if (auto obs = g_drawUpObs.load()) obs(dev, "DIPUP", type, prims);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->draw) D3D9Hooks::g_traceCaller = _ReturnAddress(), tr->draw(dev, "DIPUP", type, prims, data ? static_cast<const char*>(data) + size_t(minIndex) * stride : nullptr, stride, numVerts);
    return oDrawIndexedPrimitiveUP(dev, type, minIndex, numVerts, prims, idx, idxFmt, data, stride);
}

using SetScissorRect_t = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*);
using SetVertexDeclaration_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DVertexDeclaration9*);
using SetFVF_t = HRESULT(__stdcall*)(IDirect3DDevice9*, DWORD);
SetScissorRect_t oSetScissorRect = nullptr;
SetVertexDeclaration_t oSetVertexDeclaration = nullptr;
SetFVF_t oSetFVF = nullptr;
std::atomic<bool> g_traceInstalled{false};
std::atomic<bool> g_traceAttempted{false};
// The vertex input set last (UseVertexInputSetLast): SetFVF last and its value; false until a SetFVF is seen
std::atomic<bool> g_fvfLast{false};
std::atomic<DWORD> g_lastFvf{0};

HRESULT __stdcall HookedSetScissorRect(IDirect3DDevice9* dev, const RECT* r) {
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->setScissor) tr->setScissor(dev, r);
    return oSetScissorRect(dev, r);
}
// The game's own code (TS3W.exe or TS3.exe): its calls, not Apex's passes, are the ones a dead declaration stops
bool FromGame(const void* caller) {
    static const auto [base, end] = [] {
        const auto m = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(m + reinterpret_cast<const IMAGE_DOS_HEADER*>(m)->e_lfanew);
        return std::pair{m, m + nt->OptionalHeader.SizeOfImage};
    }();
    const auto a = reinterpret_cast<uintptr_t>(caller);
    return a >= base && a < end;
}
// The inputs the game set last that are no live object, one bit each: the declaration, the 16 streams, the indices. Such a
// call is refused and stays set in the game's own state cache, so it is not made again before the draws that use it: the
// game's draws are skipped until it sets a live object (or none) on that input again.
constexpr uint32_t kDeadDecl = 1u, kDeadIndices = 1u << 17;
constexpr uint32_t DeadStream(UINT n) { return n < 16 ? 2u << n : 0u; }
std::atomic<uint32_t> g_dead{0};
std::atomic<unsigned> g_deadDraws{0};
void MarkDead(uint32_t bit, bool dead) {
    if (dead) g_dead.fetch_or(bit, std::memory_order_relaxed);
    else if (g_dead.load(std::memory_order_relaxed) & bit) g_dead.fetch_and(~bit, std::memory_order_relaxed);
}

HRESULT __stdcall HookedSetVertexDeclaration(IDirect3DDevice9* dev, IDirect3DVertexDeclaration9* decl) {
    // The game sets the declaration of its vertex format object (TS3W.exe 1.67.2 +0x20EFB0, field +0x14). A lot floor's late
    // draw (LotRenderer/FloorGeometry, the callback at +0x684D00, Build mode or a lot loading) can bind a draw owner whose
    // vertex format was already freed: its "declaration" is whatever lies there now (0x200 on 2026-12-02, EEEFF0CF on 12-05,
    // with ts3native's VbOwnerDelay keeping the owner itself alive and its buffer cleared). The RTX Remix bridge reads
    // through it and crashes. Refused like a bad call, and the game's draws that would use it are skipped (GameDrawSkipped);
    // the owner's buffer and indices get the same check (HookedSetStreamSource, HookedSetIndices). docs/history/rtx-remix-bridge.md
    const bool game = FromGame(_ReturnAddress());
    if (decl && !CrashReport::PlausibleObject(decl)) {
        CrashReport::NoteBadObject("vertex declaration", decl, 0, _ReturnAddress());
        if (game) MarkDead(kDeadDecl, true);
        return D3DERR_INVALIDCALL;
    }
    if (game) MarkDead(kDeadDecl, false);
    g_fvfLast.store(false, std::memory_order_relaxed);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->setDecl) D3D9Hooks::g_traceCaller = _ReturnAddress(), tr->setDecl(dev, decl);
    return oSetVertexDeclaration(dev, decl);
}
HRESULT __stdcall HookedSetFVF(IDirect3DDevice9* dev, DWORD fvf) {
    if (FromGame(_ReturnAddress())) MarkDead(kDeadDecl, false);
    g_lastFvf.store(fvf, std::memory_order_relaxed);
    g_fvfLast.store(true, std::memory_order_relaxed);
    if (const auto* tr = D3D9Hooks::CurrentTrace(); tr && tr->setFvf) D3D9Hooks::g_traceCaller = _ReturnAddress(), tr->setFvf(dev, fvf);
    return oSetFVF(dev, fvf);
}
using SetStreamSource_t = HRESULT(__stdcall*)(IDirect3DDevice9*, UINT, IDirect3DVertexBuffer9*, UINT, UINT);
using SetIndices_t = HRESULT(__stdcall*)(IDirect3DDevice9*, IDirect3DIndexBuffer9*);
SetStreamSource_t oSetStreamSource = nullptr;
SetIndices_t oSetIndices = nullptr;
// (the same floor owner's vertex buffer +0x70 and index buffer +0x78, when the owner itself was freed and used again)
HRESULT __stdcall HookedSetStreamSource(IDirect3DDevice9* dev, UINT n, IDirect3DVertexBuffer9* vb, UINT offset, UINT stride) {
    const bool game = FromGame(_ReturnAddress());
    if (vb && !CrashReport::PlausibleObject(vb)) {
        CrashReport::NoteBadObject("vertex buffer", vb, n, _ReturnAddress());
        if (game) MarkDead(DeadStream(n), true);
        return D3DERR_INVALIDCALL;
    }
    if (game) MarkDead(DeadStream(n), false);
    return oSetStreamSource(dev, n, vb, offset, stride);
}
HRESULT __stdcall HookedSetIndices(IDirect3DDevice9* dev, IDirect3DIndexBuffer9* ib) {
    const bool game = FromGame(_ReturnAddress());
    if (ib && !CrashReport::PlausibleObject(ib)) {
        CrashReport::NoteBadObject("index buffer", ib, 0, _ReturnAddress());
        if (game) MarkDead(kDeadIndices, true);
        return D3DERR_INVALIDCALL;
    }
    if (game) MarkDead(kDeadIndices, false);
    return oSetIndices(dev, ib);
}

} // namespace

bool EnsureInstalled(IDirect3DDevice9* dev) {
    if (g_installed.load()) return true;
    if (!dev || g_attempted.exchange(true)) return false;

    void** vt = *reinterpret_cast<void***>(dev);
    // Indices already detoured by d3d9_hook.cpp / d3d9_hook_registry.cpp
    const int owned[] = {16, 17, 23, 28, 37, 41, 42, 47, 65, 81, 82, 91, 92, 94, 106, 107, 109};
    const int mine[] = {34, 39, 40, 43, 83, 84};
    for (int m : mine) {
        for (int o : owned) {
            if (vt[m] == vt[o]) {
                LOG_ERROR(std::format("[ExtraHooks] vtable[{}] shares code with vtable[{}], not installing", m, o));
                return false;
            }
        }
    }

    oStretchRect = reinterpret_cast<StretchRect_t>(vt[34]);
    oSetDepthStencilSurface = reinterpret_cast<SetDepthStencilSurface_t>(vt[39]);
    oGetDepthStencilSurface = reinterpret_cast<GetDepthStencilSurface_t>(vt[40]);
    oClear = reinterpret_cast<Clear_t>(vt[43]);
    oDrawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(vt[83]);
    oDrawIndexedPrimitiveUP = reinterpret_cast<DrawIndexedPrimitiveUP_t>(vt[84]);

    std::vector<DetourBatch::Hook> hooks = {
        {reinterpret_cast<void**>(&oStretchRect), reinterpret_cast<void*>(HookedStretchRect)},
        {reinterpret_cast<void**>(&oSetDepthStencilSurface), reinterpret_cast<void*>(HookedSetDepthStencilSurface)},
        {reinterpret_cast<void**>(&oGetDepthStencilSurface), reinterpret_cast<void*>(HookedGetDepthStencilSurface)},
        {reinterpret_cast<void**>(&oClear), reinterpret_cast<void*>(HookedClear)},
        {reinterpret_cast<void**>(&oDrawPrimitiveUP), reinterpret_cast<void*>(HookedDrawPrimitiveUP)},
        {reinterpret_cast<void**>(&oDrawIndexedPrimitiveUP), reinterpret_cast<void*>(HookedDrawIndexedPrimitiveUP)},
    };
    if (!DetourBatch::InstallHooks(hooks)) {
        // a failed batch leaves nothing attached: the next caller may try again (a few times)
        static int failures = 0;
        const bool retry = ++failures < 5;
        LOG_ERROR(std::format("[ExtraHooks] Failed to install detours (attempt {}{})", failures, retry ? ", tried again later" : ", giving up"));
        if (retry) g_attempted.store(false);
        return false;
    }
    g_installed.store(true);
    LOG_INFO("[ExtraHooks] Installed (StretchRect, Set/GetDepthStencilSurface, Clear, DrawPrimitiveUP, DrawIndexedPrimitiveUP)");
    return true;
}

bool IsInstalled() { return g_installed.load(); }

bool EnsureBufferHook(IDirect3DDevice9* dev) {
    static std::atomic<bool> installed{false}, attempted{false};
    if (installed.load()) return true;
    if (!dev || attempted.exchange(true)) return false;
    void** vt = *reinterpret_cast<void***>(dev);
    for (int o : {16, 17, 23, 28, 34, 37, 39, 40, 41, 42, 43, 47, 65, 81, 82, 83, 84, 91, 92, 94, 106, 107, 109})
        if (vt[26] == vt[o]) {
            LOG_ERROR(std::format("[ExtraHooks] vtable[26] shares code with vtable[{}], not installing", o));
            return false;
        }
    oCreateVertexBuffer = reinterpret_cast<CreateVertexBuffer_t>(vt[26]);
    if (!DetourBatch::InstallHooks({{reinterpret_cast<void**>(&oCreateVertexBuffer), reinterpret_cast<void*>(HookedCreateVertexBuffer)}})) {
        LOG_ERROR("[ExtraHooks] Failed to install the CreateVertexBuffer detour");
        return false;
    }
    installed.store(true);
    LOG_INFO("[ExtraHooks] Installed (CreateVertexBuffer)");
    return true;
}
void SetBufferMade(BufferMade fn) { g_bufferMade.store(fn); }

bool GameDrawSkipped(const void* caller, bool up) {
    const uint32_t dead = g_dead.load(std::memory_order_relaxed) & (up ? kDeadDecl : ~0u); // (an UP draw brings its own vertices and indices)
    if (!dead || !FromGame(caller)) return false;
    const unsigned n = g_deadDraws.fetch_add(1, std::memory_order_relaxed);
    if (n < 4 || n % 1000 == 0)
        LOG_WARNING(std::format("[CrashTrace] A game draw skipped: its {} no live object ({} skipped)",
                                dead & kDeadDecl ? "vertex declaration is" : dead & kDeadIndices ? "index buffer is" : "vertex buffer is", n + 1));
    return true;
}

void SetClearObserver(ClearObserver fn) { g_clearObs.store(fn); }
void SetBeforeClear(BeforeClear fn) { g_beforeClear.store(fn); }
void AddClearListener(BeforeClear fn) {
    for (auto& l : g_clearListeners) {
        BeforeClear none = nullptr;
        if (l.load() == fn || l.compare_exchange_strong(none, fn)) return;
    }
}
void SetSetDepthStencilObserver(SetDepthStencilObserver fn) { g_setDsObs.store(fn); }
void SetStretchRectObserver(StretchRectObserver fn) { g_stretchObs.store(fn); }
void SetBeforeStretchRect(BeforeStretchRect fn) { g_beforeStretch.store(fn); }
void AddStretchRectListener(BeforeStretchRect fn) {
    for (auto& l : g_stretchListeners) {
        BeforeStretchRect none = nullptr;
        if (l.load() == fn || l.compare_exchange_strong(none, fn)) return;
    }
}
HRESULT RawStretchRect(IDirect3DDevice9* dev, IDirect3DSurface9* src, const RECT* srcRect, IDirect3DSurface9* dst,
                       const RECT* dstRect, D3DTEXTUREFILTERTYPE filter) {
    BeforeAccess(dev, src, nullptr); // a copy of the back buffer finds the High-precision scene in it
    return oStretchRect ? oStretchRect(dev, src, srcRect, dst, dstRect, filter) : dev->StretchRect(src, srcRect, dst, dstRect, filter);
}
void SetDrawUPObserver(DrawUPObserver fn) { g_drawUpObs.store(fn); }
void SetBeforeDrawUP(BeforeDrawUP fn) { g_beforeDrawUp.store(fn); }

void SetDepthSubstitution(DepthSubstitute substitute, DepthReport report) {
    g_substitute.store(substitute);
    g_report.store(report);
}

HRESULT RawSetDepthStencilSurface(IDirect3DDevice9* dev, IDirect3DSurface9* surface) {
    if (!g_installed.load()) return dev->SetDepthStencilSurface(surface);
    return oSetDepthStencilSurface(dev, surface);
}

HRESULT RawGetDepthStencilSurface(IDirect3DDevice9* dev, IDirect3DSurface9** surface) {
    if (!g_installed.load()) return dev->GetDepthStencilSurface(surface);
    return oGetDepthStencilSurface(dev, surface);
}

bool EnsureTargetHooks(IDirect3DDevice9* dev) {
    if (g_targetInstalled.load()) return true;
    if (!dev || g_targetAttempted.exchange(true)) return false;
    void** vt = *reinterpret_cast<void***>(dev);
    const int owned[] = {16, 17, 23, 28, 34, 37, 39, 40, 41, 42, 43, 47, 65, 81, 82, 83, 84, 91, 92, 94, 106, 107, 109};
    const int mine[] = {32, 35, 38};
    for (int m : mine)
        for (int o : owned)
            if (vt[m] == vt[o]) {
                LOG_ERROR(std::format("[ExtraHooks] vtable[{}] shares code with vtable[{}], render-target hooks not installed", m, o));
                return false;
            }
    oGetRenderTargetData = reinterpret_cast<GetRenderTargetData_t>(vt[32]);
    oColorFill = reinterpret_cast<ColorFill_t>(vt[35]);
    oGetRenderTarget = reinterpret_cast<GetRenderTarget_t>(vt[38]);
    std::vector<DetourBatch::Hook> hooks = {
        {reinterpret_cast<void**>(&oGetRenderTargetData), reinterpret_cast<void*>(HookedGetRenderTargetData)},
        {reinterpret_cast<void**>(&oColorFill), reinterpret_cast<void*>(HookedColorFill)},
        {reinterpret_cast<void**>(&oGetRenderTarget), reinterpret_cast<void*>(HookedGetRenderTarget)},
    };
    if (!DetourBatch::InstallHooks(hooks)) {
        LOG_ERROR("[ExtraHooks] Failed to install the render-target detours");
        return false;
    }
    g_targetInstalled.store(true);
    LOG_INFO("[ExtraHooks] Installed (GetRenderTargetData, ColorFill, GetRenderTarget)");
    return true;
}

void SetTargetSubstitution(SurfaceAccess access, TargetReport report) {
    g_access.store(access);
    g_targetReport.store(report);
}

#ifndef APEX_NO_DEV_TOOLS
void CountGetRenderTargetData(bool on) { g_countRtd.store(on, std::memory_order_relaxed); }
bool TakeGetRenderTargetData(DWORD& calls, LONGLONG& qpcTicks) {
    calls = g_rtdCalls.exchange(0, std::memory_order_relaxed);
    qpcTicks = g_rtdTicks.exchange(0, std::memory_order_relaxed);
    return g_targetInstalled.load(std::memory_order_relaxed);
}
#endif

bool EnsureTraceHooks(IDirect3DDevice9* dev) {
    if (!EnsureInstalled(dev)) return false; // (Clear, StretchRect and the UP draws)
    EnsureTargetHooks(dev);                  // (ColorFill; pass-through while no target is substituted)
    if (g_traceInstalled.load()) return true;
    if (g_traceAttempted.exchange(true)) return false;
    void** vt = *reinterpret_cast<void***>(dev);
    const int owned[] = {16, 17, 23, 28, 32, 34, 35, 37, 38, 39, 40, 41, 42, 43, 47, 65, 81, 82, 83, 84, 91, 92, 94, 106, 107, 109};
    const int mine[] = {75, 87, 89, 100, 104};
    for (int m : mine)
        for (int o : owned)
            if (vt[m] == vt[o]) {
                LOG_ERROR(std::format("[ExtraHooks] vtable[{}] shares code with vtable[{}], trace hooks not installed", m, o));
                return false;
            }
    oSetScissorRect = reinterpret_cast<SetScissorRect_t>(vt[75]);
    oSetVertexDeclaration = reinterpret_cast<SetVertexDeclaration_t>(vt[87]);
    oSetFVF = reinterpret_cast<SetFVF_t>(vt[89]);
    oSetStreamSource = reinterpret_cast<SetStreamSource_t>(vt[100]);
    oSetIndices = reinterpret_cast<SetIndices_t>(vt[104]);
    std::vector<DetourBatch::Hook> hooks = {
        {reinterpret_cast<void**>(&oSetScissorRect), reinterpret_cast<void*>(HookedSetScissorRect)},
        {reinterpret_cast<void**>(&oSetVertexDeclaration), reinterpret_cast<void*>(HookedSetVertexDeclaration)},
        {reinterpret_cast<void**>(&oSetFVF), reinterpret_cast<void*>(HookedSetFVF)},
        {reinterpret_cast<void**>(&oSetStreamSource), reinterpret_cast<void*>(HookedSetStreamSource)},
        {reinterpret_cast<void**>(&oSetIndices), reinterpret_cast<void*>(HookedSetIndices)},
    };
    if (!DetourBatch::InstallHooks(hooks)) {
        LOG_ERROR("[ExtraHooks] Failed to install the trace detours");
        return false;
    }
    g_traceInstalled.store(true);
    LOG_INFO("[ExtraHooks] Installed (SetScissorRect, SetVertexDeclaration, SetFVF, SetStreamSource, SetIndices): frame trace and dead draw inputs");
    return true;
}

void UseVertexInputSetLast(IDirect3DVertexDeclaration9*& decl, DWORD& fvf) {
    if (!g_fvfLast.load(std::memory_order_relaxed)) return;
    // A device FVF other than the one seen: a state block put a declaration back unseen since (Sims3SettingsSetter's
    // overlay), so the declaration read is the live one. Dropping it left the game's video quad on that FVF: a TV flicker.
    if (fvf != g_lastFvf.load(std::memory_order_relaxed)) return;
    if (decl) decl->Release(), decl = nullptr;
}

VertexInputMark MarkVertexInput() {
    return {g_fvfLast.load(std::memory_order_relaxed), g_lastFvf.load(std::memory_order_relaxed)};
}
void RestoreVertexInput(VertexInputMark mark) {
    g_lastFvf.store(mark.fvf, std::memory_order_relaxed);
    g_fvfLast.store(mark.fvfLast, std::memory_order_relaxed);
}

HRESULT RawGetRenderTarget(IDirect3DDevice9* dev, DWORD index, IDirect3DSurface9** surface) {
    if (!g_targetInstalled.load()) return dev->GetRenderTarget(index, surface);
    return oGetRenderTarget(dev, index, surface);
}

} // namespace ExtraHooks
