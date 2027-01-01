#include "d3d9_bootstrap.h"
#include "apex_log.h"
#include "d3d9_extra_hooks.h"
#include "d3d9_hooks.h"
#include "hook_chain.h"
#include "hook_guard.h"
#include "memory_patch.h"
#include "overlay.h"
#include "platform.h"
#include "render_callbacks.h"
#include "s3ss_detect.h"
#include "scene_target.h"
#include "scene_target_logic.h"
#include "picture.h"
#include "captures.h"
#include "apex_capture.h"
#include "screen_control.h"
#include "vulkan_driver_guard.h"
#include <detours/detours.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <format>
#include "load_timing.h"
#include <mutex>
#include <string>

EXTERN_C IMAGE_DOS_HEADER __ImageBase; // this module, for telling Apex's own calls apart

namespace ApexD3D {

namespace {

using Direct3DCreate9_t = IDirect3D9*(WINAPI*)(UINT);
using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using EndScene_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using Reset_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using GetBackBuffer_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface9**);

constexpr int kCreateDeviceSlot = 16; // IDirect3D9
constexpr int kResetSlot = 16;        // IDirect3DDevice9
constexpr int kGetBackBufferSlot = 18; // IDirect3DDevice9
constexpr int kEndSceneSlot = 42;     // IDirect3DDevice9

Direct3DCreate9_t o_create9 = nullptr;
CreateDevice_t o_createDevice = nullptr;
EndScene_t o_endScene = nullptr;
Reset_t o_reset = nullptr;
GetBackBuffer_t o_getBackBuffer = nullptr; // detoured only when the back buffer has an alias (issue 59)
std::atomic<IDirect3DDevice9*> g_aliasDevice{nullptr};
std::atomic<IDirect3DSurface9*> g_bbAlias{nullptr}; // identity; the device's implicit render target keeps it alive until Reset

std::mutex g_installLock; // Detours transactions of this module, one at a time
std::atomic<bool> g_create9Hooked{false};
std::atomic<bool> g_createDeviceHooked{false};
std::atomic<bool> g_deviceHooked{false};
std::once_flag g_createDeviceOnce;

std::atomic<IDirect3DDevice9*> g_device{nullptr};
// Under the RTX Remix bridge, the last HAL device made with a back buffer size of its own (the game asks for its
// resolution; throwaway devices ask for 0x0): the game's device before its first frame, for the bridge's second-device
// answer (Hooked_CreateDevice). Apex holds a reference until that frame, so it is never a released device.
std::atomic<IDirect3DDevice9*> g_sizedDevice{nullptr};
std::atomic<HWND> g_window{nullptr};
std::atomic<bool> g_frameInit{false};
std::atomic<bool> g_restartEffects{false};
std::atomic<bool> g_presentSeen{false};
std::atomic<unsigned long long> g_firstPresentTick{0};
std::atomic<bool> g_overlayDrawnThisFrame{false};
std::atomic<bool> g_backBufferEndSceneThisFrame{false}; // an EndScene with the back buffer as render target 0 this frame
std::atomic<int> g_framesWithoutBackBuffer{0};          // frames in a row without one (then the menu takes any EndScene)
thread_local bool t_inEndScene = false;

bool Attach(void** target, void* detour, const char* what) {
    std::lock_guard<std::mutex> lock(g_installLock);
    LOG_INFO(std::format("[D3D] {} at {}: {}", what, HookChain::AddressText(*target), HookChain::DescribePrologue(*target)));
    std::lock_guard<std::recursive_mutex> detoursLock(DetourBatch::Lock());
    if (DetourTransactionBegin() != NO_ERROR) return false;
    DetourUpdateThread(GetCurrentThread());
    LONG r = DetourAttach(target, detour);
    if (r != NO_ERROR) {
        DetourTransactionAbort();
        LOG_ERROR(std::format("[D3D] DetourAttach({}) failed: {}", what, r));
        return false;
    }
    r = DetourTransactionCommit();
    if (r != NO_ERROR) {
        LOG_ERROR(std::format("[D3D] Detours commit ({}) failed: {}", what, r));
        return false;
    }
    return true;
}

// ---- per frame ----

void OnPresent(IDirect3DDevice9* dev) {
    // Consume after scene/overlay draws on the render thread, never during a UI callback.
    if (g_restartEffects.load() && dev && SUCCEEDED(dev->TestCooperativeLevel())) {
        g_restartEffects.store(false);
        RenderCallbacks::Fire(RenderCallbacks::restartEffects, dev);
        HookGuard::Try("Manual Picture recovery", [] { Picture::Get().RestartGraphics(); });
        LOG_INFO("[Recovery] Apex screen resources invalidated; settings retained; recreation follows on demand");
    }
    g_overlayDrawnThisFrame.store(false);
    g_framesWithoutBackBuffer.store(g_backBufferEndSceneThisFrame.exchange(false) ? 0 : std::min(g_framesWithoutBackBuffer.load() + 1, 1000));
    HookGuard::ReportPending(); // exceptions caught since the last frame reach the log here, outside any catch block
    if (g_presentSeen.exchange(true)) return;
    g_firstPresentTick.store(GetTickCount64());
    LOG_INFO("[D3D] First Present");
    Overlay::InstallWndProc(); // after S3SS subclassed the window in its first EndScene: Apex sees messages first
    S3SSDetect::Rescan(); // every ASI is loaded by now
}

HWND DeviceWindow(IDirect3DDevice9* dev) {
    D3DDEVICE_CREATION_PARAMETERS cp{};
    HWND w = nullptr;
    if (SUCCEEDED(dev->GetCreationParameters(&cp))) w = cp.hFocusWindow;
    IDirect3DSwapChain9* sc = nullptr;
    if (SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc) {
        D3DPRESENT_PARAMETERS pp{};
        if (SUCCEEDED(sc->GetPresentParameters(&pp)) && pp.hDeviceWindow) w = pp.hDeviceWindow;
        sc->Release();
    }
    return w;
}

// Render target 0 is the back buffer: the frame's own EndScene, not an off-screen pass (a reflection, a Sim's portrait)
bool RenderingToBackBuffer(IDirect3DDevice9* dev) {
    IDirect3DSurface9* bb = nullptr;
    IDirect3DSurface9* rt = nullptr;
    const bool on = SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb && SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt && bb == rt;
    if (bb) bb->Release();
    if (rt) rt->Release();
    return on;
}

// First EndScene of the game's device (render thread)
void FrameInit(IDirect3DDevice9* dev) {
    g_device.store(dev);
    if (IDirect3DDevice9* sized = g_sizedDevice.exchange(nullptr)) sized->Release(); // (the game's is known now)
    const HWND w = DeviceWindow(dev);
    if (w) g_window.store(w);
    HookGuard::Try("Display on the first frame", [&] { Screen::AdoptGameDevice(dev, w); });
    if (!D3D9Hooks::Install(dev)) LOG_ERROR("[D3D] Device hooks not installed: effects and Night Lighting cannot draw");
    // the bridge's GetVertexDeclaration can answer a declaration older than the last SetFVF (ExtraHooks::UseVertexInputSetLast)
    if (Platform::RemixBridge()) ExtraHooks::EnsureTraceHooks(dev);
    D3D9Hooks::RegisterPresent("ApexCore", [](D3D9Hooks::DeviceContext& ctx, const RECT*, const RECT*, HWND, const RGNDATA*) {
        OnPresent(ctx.device);
        GpuTrace::Frame();
        return D3D9Hooks::HookAction::Continue;
    }, static_cast<D3D9Hooks::Priority>(-2000)); // before everything else (the profiler's frame start is -1000)
    D3D9Hooks::SetAfterPresent([](IDirect3DDevice9* d, HRESULT& hr) {
        HookGuard::Try("Display after Present", [&] { Screen::AfterPresent(d, hr); });
    });
    SceneTarget::Init(); // (its frame callbacks return at once while the High-precision scene is off)
    Overlay::Init(dev, g_window.load());
    LOG_INFO("[D3D] Frame hooks ready");
}

HRESULT STDMETHODCALLTYPE Hooked_EndScene(IDirect3DDevice9* dev) {
    if (t_inEndScene || !dev) return o_endScene(dev);
    t_inEndScene = true;
    D3D9Hooks::SettleDeferredShaders(dev); // (the overlay's state block and the end-of-scene passes read the shaders back)
    // 07/10, players' Runtime Error: nothing Apex does here may throw into the game's EndScene. Each step is caught on its
    // own (HookGuard: noted, then that step stays off), and the game's EndScene always runs, once.
    if (!g_frameInit.exchange(true)) HookGuard::Try("D3D frame init", [dev] { FrameInit(dev); });
    if (SUCCEEDED(dev->TestCooperativeLevel())) {
        const auto pictureEndScene = [dev] { Picture::Get().OnEndScene(dev); }; // one switch for both calls below
        RenderCallbacks::Fire(RenderCallbacks::endSceneBeforeOverlay, dev);
        HookGuard::Run("Picture before the overlay", [dev] { Picture::Get().BeforeOverlay(dev); });
        if ((Overlay::IsVisible() && Captures::ScreenshotPending()) || ApexCapture::NeedsGradeBeforeOverlay()) {
            // (and a video: grabbed at filteredSceneBeforeOverlay, so the grade must be in it)
            // A report photo needs the grade too, without photographing the Apex menu.
            // Picture consumes frameReady, so the normal call below will not grade twice.
            HookGuard::Run("Picture at EndScene", pictureEndScene);
        }
        HookGuard::Run("Picture over the interface", [dev] { Picture::Get().OverInterface(dev); });
        RenderCallbacks::Fire(RenderCallbacks::filteredSceneBeforeOverlay, dev);
        // once per frame (the Present hook clears the flag), at an EndScene on the back buffer: an off-screen pass that
        // ended its scene first (a reflection, a Sim's portrait) took the menu into its texture, and the menu blinked off on
        // screen for that frame. Any EndScene when the frames have had none on the back buffer, and every EndScene if the
        // device hooks are missing.
        const bool onBackBuffer = RenderingToBackBuffer(dev);
        if (onBackBuffer) g_backBufferEndSceneThisFrame.store(true);
        else if (static bool noted = false; !noted && !g_overlayDrawnThisFrame.load()) {
            noted = true;
            LOG_INFO("[Overlay] An off-screen EndScene came before the frame's own: the menu waits for the back buffer");
        }
        if (!D3D9Hooks::IsInstalled() ||
            ((onBackBuffer || g_framesWithoutBackBuffer.load() >= 2) && !g_overlayDrawnThisFrame.exchange(true)))
            Overlay::Frame(dev);
        HookGuard::Run("Picture at EndScene", pictureEndScene);
    }
    const HRESULT hr = o_endScene(dev);
    t_inEndScene = false;
    return hr;
}

// Issue 59 (RTX Remix bridge client): Apex's own GetBackBuffer calls get the surface the game binds as render target 0,
// so the back-buffer identity checks of the scene target, PostScene and Picture hold. Calls from the game and other
// mods keep the client's own answer (giving them render target 0 is what made the bridge's UI misbehave).
bool CalledFromApex(void* ret) {
    HMODULE mod = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(ret), &mod) &&
           mod == reinterpret_cast<HMODULE>(&__ImageBase);
}

HRESULT STDMETHODCALLTYPE Hooked_GetBackBuffer(IDirect3DDevice9* dev, UINT chain, UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface9** out) {
    const HRESULT hr = o_getBackBuffer(dev, chain, index, type, out);
    IDirect3DSurface9* alias = g_bbAlias.load();
    if (SUCCEEDED(hr) && alias && chain == 0 && index == 0 && dev == g_aliasDevice.load() && out && *out && *out != alias &&
        CalledFromApex(_ReturnAddress())) {
        alias->AddRef();
        (*out)->Release();
        *out = alias;
    }
    return hr;
}

// After CreateDevice and every Reset, when render target 0 is still the device's own: plain D3D9 and DXVK give the same
// object from GetBackBuffer and nothing happens; a wrapper that gives two gets the GetBackBuffer detour, once
void NoteBackBufferAlias(IDirect3DDevice9* dev) {
    IDirect3DSurface9 *rt = nullptr, *bb = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &rt))) rt = nullptr;
    if (FAILED(o_getBackBuffer ? o_getBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb) : dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) bb = nullptr;
    IDirect3DSurface9* alias = SceneTargetLogic::BackBufferAlias(rt, bb);
    if (rt) rt->Release();
    if (bb) bb->Release();
    if (!alias) return;
    if (!o_getBackBuffer) {
        o_getBackBuffer = reinterpret_cast<GetBackBuffer_t>((*reinterpret_cast<void***>(dev))[kGetBackBufferSlot]);
        if (!Attach(reinterpret_cast<void**>(&o_getBackBuffer), reinterpret_cast<void*>(&Hooked_GetBackBuffer), "IDirect3DDevice9::GetBackBuffer")) {
            o_getBackBuffer = nullptr;
            LOG_ERROR("[D3D] Back buffer alias not unified: the scene effects and the 16-bit scene stay off (never drawn over the picture)");
            return;
        }
        const HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
        LOG_INFO(std::format("[D3D] Back buffer alias: GetBackBuffer and render target 0 are two objects for one back buffer ({}); Apex's calls now get "
                             "render target 0",
                             d3d9 && GetProcAddress(d3d9, "remixapi_InitializeLibrary") ? "RTX Remix bridge client" : "d3d9 wrapper"));
    }
    g_aliasDevice.store(dev);
    g_bbAlias.store(alias);
}

HRESULT STDMETHODCALLTYPE Hooked_Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    // 07/10, players' Runtime Error: each step around the game's Reset is caught on its own and runs again at the next
    // Reset (a release skipped for good would make every later Reset fail); the game's Reset always runs, once
    D3D9Hooks::SettleDeferredShaders(dev); // (no lazy restore kept across a Reset: its pointers may not outlive it)
    HookGuard::Try("Overlay before Reset", [] { Overlay::BeforeReset(); });
    RenderCallbacks::Fire(RenderCallbacks::preReset, dev);
    HookGuard::Try("Picture before Reset", [] { Picture::Get().BeforeReset(); });
    if (dev == g_aliasDevice.load()) g_bbAlias.store(nullptr); // the Reset destroys it
    // Window mode and resolution (System > Display), the game's device only (the hook is shared by every device of this
    // d3d9.dll); the game's own request again when the device refuses Apex's
    const IDirect3DDevice9* game = g_device.load();
    const bool screen = pp && (!game || game == dev);
    const D3DPRESENT_PARAMETERS asked = pp ? *pp : D3DPRESENT_PARAMETERS{};
    IDirect3D9* d3d = nullptr;
    if (screen && SUCCEEDED(dev->GetDirect3D(&d3d)) && d3d) d3d->Release(); // (the device keeps it alive; Display takes its own reference)
    D3DDEVICE_CREATION_PARAMETERS cp{};
    const bool changed = screen && HookGuard::Run("Display before Reset", false, [&] {
        return Screen::AdjustPresentParams(dev, d3d, SUCCEEDED(dev->GetCreationParameters(&cp)) ? cp.AdapterOrdinal : 0, pp->hDeviceWindow ? pp->hDeviceWindow : cp.hFocusWindow, pp, "Reset");
    });
    HRESULT hr = o_reset(dev, pp);
    const bool refused = FAILED(hr) && changed;
    if (refused) {
        LOG_WARNING(std::format("[D3D] Reset with Apex's display settings failed (0x{:08X}): the game's own parameters", static_cast<unsigned>(hr)));
        *pp = asked;
        hr = o_reset(dev, pp);
    }
    if (SUCCEEDED(hr) && screen) HookGuard::Try("Display after Reset", [&] { Screen::AfterDevice(dev, pp->hDeviceWindow ? pp->hDeviceWindow : cp.hFocusWindow, pp, !refused); });
    if (SUCCEEDED(hr)) {
        if (o_getBackBuffer) NoteBackBufferAlias(dev);
        LOG_INFO(std::format("[D3D] Device reset: {}x{}, {}", pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0,
                             pp && pp->Windowed ? "windowed" : "exclusive fullscreen"));
        RenderCallbacks::Fire(RenderCallbacks::postReset, dev);
        HookGuard::Try("Overlay after Reset", [] { Overlay::AfterReset(); });
    } else {
        LOG_WARNING(std::format("[D3D] Reset failed (0x{:08X})", static_cast<unsigned>(hr)));
    }
    return hr;
}

void HookDevice(IDirect3DDevice9* dev) {
    if (g_deviceHooked.exchange(true)) {
        void** vt = *reinterpret_cast<void***>(dev);
        LOG_INFO(std::format("[D3D] Another HAL device created (EndScene {}): Apex stays on the first one", HookChain::AddressText(vt[kEndSceneSlot])));
        return;
    }
    void** vt = *reinterpret_cast<void***>(dev);
    o_endScene = reinterpret_cast<EndScene_t>(vt[kEndSceneSlot]);
    o_reset = reinterpret_cast<Reset_t>(vt[kResetSlot]);
    const bool ok = Attach(reinterpret_cast<void**>(&o_endScene), reinterpret_cast<void*>(&Hooked_EndScene), "IDirect3DDevice9::EndScene") &&
                    Attach(reinterpret_cast<void**>(&o_reset), reinterpret_cast<void*>(&Hooked_Reset), "IDirect3DDevice9::Reset");
    if (!ok) LOG_ERROR("[D3D] EndScene/Reset not hooked: Apex cannot draw");
    NoteBackBufferAlias(dev); // (render target 0 is the device's own until the game's first SetRenderTarget)
}

HRESULT STDMETHODCALLTYPE Hooked_CreateDevice(IDirect3D9* self, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    // Turbo Simulation Engine (Turbo.asi) makes a throwaway device after the game's, to read the device functions'
    // addresses, then releases it. A second device stops the RTX Remix bridge's server and the game hangs at its next
    // Present, so under the bridge Turbo's request gets the game's device (the same functions; the AddRef balances the
    // Release). Its request: HAL, a 0x0 back buffer, its own hidden window. Neither the caller nor Turbo's file name is
    // checked: Sims3SettingsSetter's CreateDevice hook can sit between Turbo and this one, and players rename the file
    // (a second device stops the bridge whoever asks). The device given is the one whose EndScene Apex draws on: the
    // first HAL device can be a 0x0 probe that is released before Turbo asks. Turbo can also ask between the game's
    // device and its first frame (a player's log: 5 ms after it): the game's device is then the last one made with a
    // size of its own. Before the game's device there is none to give, and the request goes to the bridge.
    const HWND asking = pp && pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    IDirect3DDevice9* game = g_device.load();
    if (!game) game = g_sizedDevice.load();
    if (game && out && pp && type == D3DDEVTYPE_HAL && pp->BackBufferWidth == 0 && pp->BackBufferHeight == 0 && asking != g_window.load() &&
        Platform::RemixBridge()) {
        game->AddRef();
        *out = game;
        LOG_INFO("[D3D] Second device asked (0x0 back buffer, another window): the game's is given (a second one would stop the RTX Remix bridge)");
        return D3D_OK;
    }
    const bool hal = type == D3DDEVTYPE_HAL;
    // Window mode and resolution (System > Display) follow the game's device only. Until its first frame the game's
    // device is not known and every HAL device passes; Display takes the game's back then (AdoptGameDevice)
    const bool screen = hal && !g_device.load();
    // The game's own request again when the device refuses Apex's
    const D3DPRESENT_PARAMETERS asked = pp ? *pp : D3DPRESENT_PARAMETERS{};
    const HWND window = pp && pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    const bool changed = screen && pp && HookGuard::Run("Display before CreateDevice", false, [&] { return Screen::AdjustPresentParams(nullptr, self, adapter, window, pp, "CreateDevice"); });
    HRESULT hr = o_createDevice(self, adapter, type, focus, flags, pp, out);
    const bool refused = FAILED(hr) && changed;
    if (refused) {
        LOG_WARNING(std::format("[D3D] CreateDevice with Apex's display settings failed (0x{:08X}): the game's own parameters", static_cast<unsigned>(hr)));
        *pp = asked;
        hr = o_createDevice(self, adapter, type, focus, flags, pp, out);
    }
    if (SUCCEEDED(hr) && screen && pp && out && *out) HookGuard::Try("Display after CreateDevice", [&] { Screen::AfterDevice(*out, window, pp, !refused); });
    if (SUCCEEDED(hr) && hal && out && *out) {
        if (screen && (asked.BackBufferWidth || asked.BackBufferHeight) && Platform::RemixBridge()) {
            (*out)->AddRef();
            if (IDirect3DDevice9* was = g_sizedDevice.exchange(*out)) was->Release();
        }
        LoadTiming::NoteDeviceCreated();
        LOG_INFO(std::format("[D3D] Game device created: {}x{}, {} (device {:#x}, back buffer format {}, multisample {}, flags {:#x})", pp ? pp->BackBufferWidth : 0,
                             pp ? pp->BackBufferHeight : 0, pp && pp->Windowed ? "windowed" : "exclusive fullscreen", reinterpret_cast<uintptr_t>(*out),
                             pp ? static_cast<int>(pp->BackBufferFormat) : 0, pp ? static_cast<int>(pp->MultiSampleType) : 0, flags));
        // The graphics card and driver (bug reports: vendor-specific behaviour)
        D3DADAPTER_IDENTIFIER9 id{};
        if (SUCCEEDED(self->GetAdapterIdentifier(adapter, 0, &id))) {
            const LARGE_INTEGER v = id.DriverVersion;
            LOG_INFO(std::format("[D3D] Graphics card: {} (vendor {:#06x}, device {:#06x}), driver {} {}.{}.{}.{}", id.Description, id.VendorId, id.DeviceId, id.Driver,
                                 HIWORD(v.HighPart), LOWORD(v.HighPart), HIWORD(v.LowPart), LOWORD(v.LowPart)));
        }
        LOG_INFO(std::format("[D3D] Adapter {} of {}; AMD Vulkan driver in the game: {}", adapter, self->GetAdapterCount(),
                             GetModuleHandleW(L"amdvlk32.dll") ? "loaded" : "not loaded"));
        // (under DXVK the card name is not the real one: DXVK reports Sims 3 as a GeForce GTX 580, its own fix for the
        // game's shadows on unknown AMD cards)
        LOG_INFO("[D3D] Platform: " + Platform::Summary());
        HookDevice(*out);
        if (screen && window) g_window.store(window); // (another mod's device after the game's first frame keeps the game's window here)
    }
    return hr;
}

void HookCreateDevice(IDirect3D9* d3d) {
    void** vt = *reinterpret_cast<void***>(d3d);
    o_createDevice = reinterpret_cast<CreateDevice_t>(vt[kCreateDeviceSlot]);
    if (Attach(reinterpret_cast<void**>(&o_createDevice), reinterpret_cast<void*>(&Hooked_CreateDevice), "IDirect3D9::CreateDevice")) {
        g_createDeviceHooked.store(true);
    } else {
        o_createDevice = nullptr;
        LOG_ERROR("[D3D] CreateDevice not hooked: Apex will not see the game's device");
    }
}

IDirect3D9* WINAPI Hooked_Direct3DCreate9(UINT sdk) {
    VulkanDriverGuard::BeforeDirect3DCreate(); // before DXVK loads the Vulkan loader (vulkan_driver_guard.h)
    IDirect3D9* d3d = o_create9(sdk);
    // The first caller installs the CreateDevice detour, on its own thread, before it returns (see the header).
    if (d3d) std::call_once(g_createDeviceOnce, [d3d] { HookCreateDevice(d3d); });
    return d3d;
}

bool HookCreate9(HMODULE d3d9) {
    if (g_create9Hooked.load()) return true;
    o_create9 = reinterpret_cast<Direct3DCreate9_t>(GetProcAddress(d3d9, "Direct3DCreate9"));
    if (!o_create9) {
        LOG_ERROR("[D3D] d3d9.dll has no Direct3DCreate9 export");
        return false;
    }
    if (!Attach(reinterpret_cast<void**>(&o_create9), reinterpret_cast<void*>(&Hooked_Direct3DCreate9), "d3d9!Direct3DCreate9")) {
        o_create9 = nullptr;
        return false;
    }
    g_create9Hooked.store(true);
    return true;
}

} // namespace

bool InstallFromDllMain() {
    HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
    if (!d3d9) {
        LOG_WARNING("[D3D] d3d9.dll is not loaded at Apex's DllMain: the init thread will retry");
        return false;
    }
    return HookCreate9(d3d9);
}

void EnsureInstalled() {
    if (g_create9Hooked.load()) return;
    // Late path (d3d9.dll was not loaded at DllMain). Wait for it, up to 30 s.
    HMODULE d3d9 = nullptr;
    for (int i = 0; i < 600 && !(d3d9 = GetModuleHandleW(L"d3d9.dll")); i++) Sleep(50);
    if (!d3d9) {
        LOG_ERROR("[D3D] d3d9.dll never loaded: no D3D features this session");
        return;
    }
    // If official S3SS is here, it may be attaching its own CreateDevice detour right now from its thread: wait (up to
    // ~3 s) until that prologue is a jump into S3SS, so the two Detours transactions never overlap.
    if (S3SSDetect::Rescan().s3ssLoaded) {
        auto create9 = reinterpret_cast<Direct3DCreate9_t>(GetProcAddress(d3d9, "Direct3DCreate9"));
        if (IDirect3D9* probe = create9 ? create9(D3D_SDK_VERSION) : nullptr) {
            const uintptr_t cd = reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(probe))[kCreateDeviceSlot]);
            bool s3ssFirst = false;
            for (int i = 0; i < 60 && !s3ssFirst; i++) {
                BYTE b[5] = {};
                if (MemPatch::ReadBytes(cd, b, sizeof b) && b[0] == 0xE9) {
                    int32_t rel = 0;
                    std::memcpy(&rel, b + 1, 4);
                    s3ssFirst = S3SSDetect::IsInS3SS(cd + 5 + rel);
                }
                if (!s3ssFirst) Sleep(50);
            }
            LOG_INFO(std::string("[D3D] Late install: S3SS's CreateDevice hook ") + (s3ssFirst ? "is in place" : "not seen after 3 s"));
            probe->Release();
        }
    }
    if (!HookCreate9(d3d9)) return;
    LOG_WARNING("[D3D] Direct3DCreate9 hooked late: if the game already created its device, Apex will not see it");
}

void Shutdown() {
    Overlay::Shutdown();
    D3D9Hooks::Uninstall();
    std::lock_guard<std::mutex> lock(g_installLock);
    std::lock_guard<std::recursive_mutex> detoursLock(DetourBatch::Lock());
    if (DetourTransactionBegin() != NO_ERROR) return;
    DetourUpdateThread(GetCurrentThread());
    if (o_endScene && g_deviceHooked.load()) DetourDetach(reinterpret_cast<void**>(&o_endScene), reinterpret_cast<void*>(&Hooked_EndScene));
    if (o_reset && g_deviceHooked.load()) DetourDetach(reinterpret_cast<void**>(&o_reset), reinterpret_cast<void*>(&Hooked_Reset));
    if (o_getBackBuffer) DetourDetach(reinterpret_cast<void**>(&o_getBackBuffer), reinterpret_cast<void*>(&Hooked_GetBackBuffer));
    if (o_createDevice && g_createDeviceHooked.load()) DetourDetach(reinterpret_cast<void**>(&o_createDevice), reinterpret_cast<void*>(&Hooked_CreateDevice));
    if (o_create9 && g_create9Hooked.load()) DetourDetach(reinterpret_cast<void**>(&o_create9), reinterpret_cast<void*>(&Hooked_Direct3DCreate9));
    DetourTransactionCommit();
}

IDirect3DDevice9* Device() { return g_device.load(); }
HWND Window() { return g_window.load(); }
bool PresentSeen() { return g_presentSeen.load(); }
unsigned long long FirstPresentTick() { return g_firstPresentTick.load(); }

void RequestEffectsRestart() { g_restartEffects.store(true); }
bool EffectsRestartPending() { return g_restartEffects.load(); }

bool InEndScene() { return t_inEndScene; }

} // namespace ApexD3D
