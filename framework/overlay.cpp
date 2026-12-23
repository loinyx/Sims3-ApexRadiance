#include "overlay.h"
#include "overlay_clock.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "hook_chain.h"
#include "hook_guard.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include "ui/logo.h"
#include "ui/violet_theme.h"
#include "build_flavor.h"
#include "frame_pacing.h"
#include "world_session.h"
#include "apex_memory.h"
#include "d3d9_extra_hooks.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <vector>
#include <utility>
#include <format>
#include <mutex>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace Overlay {
namespace {

Client* g_client = nullptr;
std::mutex g_imguiLock; // ImGui is fed from the window thread and drawn on the render thread
std::atomic<bool> g_ready{false};
std::atomic<bool> g_visible{false};
std::atomic<bool> g_interactive{false}; // the menu closed, a startup question drawn: ImGui takes the mouse over it (SetInteractive)
std::atomic<bool> g_captureSuppressed{false};
std::atomic<bool> g_clearInput{false};
std::atomic<bool> g_wndProcInstalled{false};
std::atomic<int> g_wheel{0}; // WM_MOUSEWHEEL deltas since the last TakeWheel
std::atomic<bool> g_frameFailed{false}; // the menu frame threw (Frame): no drawing, no input capture
std::atomic<UINT> g_inputEvents{0}; // InputEvents
constexpr LPARAM kSyntheticGameKey = 1ll << 25; // reserved LPARAM bit: stripped before the game's original procedure
HWND g_window = nullptr;
WNDPROC g_original = nullptr;
WPARAM g_eatKeyUp = 0; // the toggle key's key-up is eaten too (window thread only)
bool g_eatUp[256] = {}; // keys the menu took on their press: their key-up is eaten too (window thread only)
bool g_gameDown[256] = {}; // keys and buttons whose press went to the game: their release goes there too, also with the menu open (window thread only)
bool g_eatChar = false; // ... and the character their key-down produces
std::atomic<UINT> g_bbWidth{0}, g_bbHeight{0};
float g_appliedScale = 0.0f;
ImGuiStyle g_baseStyle;

bool IsClientMouseMessage(UINT msg) {
    switch (msg) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_XBUTTONDBLCLK:
        return true;
    default:
        return false;
    }
}

bool IsMouseMessage(UINT msg) { return IsClientMouseMessage(msg) || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL; }

bool IsKeyboardMessage(UINT msg) {
    switch (msg) {
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_UNICHAR:
        return true;
    default:
        return false;
    }
}

// ---- Mouse messages held back for a fresh pick (SetMouseHoldGate) ----
struct HeldMsg {
    HWND hwnd;
    UINT msg;
    WPARAM wp;
    LPARAM lp;
    ULONGLONG tick;
};
constexpr ULONGLONG kMaxHoldMs = 250;
constexpr size_t kMaxHeld = 256;
std::mutex g_holdLock;
std::deque<HeldMsg> g_held;   // not yet seen by the game
std::deque<std::pair<WPARAM, HeldMsg>> g_replay; // posted back as kReplayMsg with their number, on their way to the game
WPARAM g_replayNext = 0;
// A held message goes back as a private message carrying its number, never as itself: a mouse message posted meanwhile
// (another tool, the runner's steps) is then new input, and a held one is never taken for new input (counted, scaled and
// held again)
UINT ReplayMsg() {
    static const UINT m = RegisterWindowMessageW(L"ApexRadiance.HeldMouse"); // (first use: on the window thread, not at load)
    return m;
}
std::atomic<bool (*)()> g_holdGate{nullptr};

// Only the left button: select, click on an object or Sim, Build/Buy place read the stored pick. Right and middle
// presses turn the camera (live mode), so holding them made a drag after stillness start late.
bool IsButtonPress(UINT msg) {
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        return true;
    default:
        return false;
    }
}

void ReleaseHeldLocked() {
    for (const HeldMsg& h : g_held)
        if (ReplayMsg() && PostMessageW(h.hwnd, ReplayMsg(), g_replayNext, 0)) g_replay.push_back({g_replayNext++, h}); // (a full queue drops it)
    g_held.clear();
}

// A held message posted back: true, and it went to the game (as Apex forwarded it the first time)
bool Replay(HWND hwnd, UINT msg, WPARAM wp, LPARAM, LRESULT& result) {
    if (msg < 0xC000 || msg != ReplayMsg()) return false; // (registered messages are 0xC000..0xFFFF)
    result = 0;
    HeldMsg h{};
    {
        std::lock_guard<std::mutex> lock(g_holdLock);
        while (!g_replay.empty() && g_replay.front().first != wp) g_replay.pop_front(); // (earlier ones were lost)
        if (g_replay.empty()) return true; // not ours any more: dropped
        h = g_replay.front().second;
        g_replay.pop_front();
    }
    result = CallWindowProcW(g_original, h.hwnd ? h.hwnd : hwnd, h.msg, h.wp, h.lp);
    return true;
}

// A mouse message the game would get: true, it waits (a gated button press, or anything after one, keeping the order)
bool Hold(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!IsMouseMessage(msg)) return false;
    const ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lock(g_holdLock);
    if (g_held.empty()) {
        bool (*const gate)() = g_holdGate.load();
        if (!IsButtonPress(msg) || !gate || !gate()) return false;
    }
    g_held.push_back({hwnd, msg, wp, lp, now});
    if (g_held.size() >= kMaxHeld || now - g_held.front().tick > kMaxHoldMs) ReleaseHeldLocked(); // (a safety net only)
    return true;
}

// Client-area mouse position -> back buffer pixels (they differ when the back buffer is stretched to the window).
LPARAM ScaleMouse(HWND hwnd, LPARAM lp) {
    const UINT bw = g_bbWidth.load(), bh = g_bbHeight.load();
    RECT rc{};
    if (!bw || !bh || !GetClientRect(hwnd, &rc)) return lp;
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0 || (static_cast<UINT>(cw) == bw && static_cast<UINT>(ch) == bh)) return lp;
    const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
    const int sx = static_cast<int>(std::lround(static_cast<double>(x) * bw / cw));
    const int sy = static_cast<int>(std::lround(static_cast<double>(y) * bh / ch));
    return MAKELPARAM(static_cast<WORD>(static_cast<short>(sx)), static_cast<WORD>(static_cast<short>(sy)));
}

// What Apex decided for one window message. The game's procedure is called by ApexWndProc outside Apex's try block
// (07/10, players' Runtime Error), so an exception in Apex's part never skips or doubles the game's handling.
struct WndDecision {
    bool forward = true;       // pass the message on to the game's procedure
    LPARAM lp = 0;             // with this LPARAM
    bool keyDownAfter = false; // then tell the client about the game key
    LRESULT result = 0;        // what the caller gets when it is not passed on
};

WndDecision Decide(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WndDecision d;
    d.lp = lp;
    LRESULT result = 0;
    if (g_client && g_client->OnWindowMessage(hwnd, msg, wp, lp, &result)) {
        d.forward = false;
        d.result = result;
        return d;
    }

    // The screenshot temporarily sends F10 to the game itself. Mark those posted messages so they bypass Apex's F10
    // screenshot shortcut and are forwarded with a normal key-message LPARAM to the game's window procedure.
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP) && (lp & kSyntheticGameKey)) {
        d.lp = lp & ~kSyntheticGameKey;
        d.keyDownAfter = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        return d;
    }

    // Bare F10 belongs to the game, even while ImGui wants keyboard input or a legacy binding uses it.
    const bool nativeF10 = wp == VK_F10 && GetKeyState(VK_CONTROL) >= 0 &&
                           GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_MENU) >= 0;
    if (nativeF10 && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP)) {
        d.keyDownAfter = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        return d;
    }

    WndDecision eat;
    eat.forward = false;
    // Apex's toggle chord (auto-repeat ignored); its key-up is eaten as well so the game never sees half of it
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && g_client && g_client->IsToggleKey(wp)) {
        if (!(lp & (1 << 30))) SetVisible(!g_visible.load());
        g_eatKeyUp = wp;
        return eat;
    }
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && g_client && g_client->HotkeyDown(wp, (lp & (1 << 30)) != 0)) {
        g_eatKeyUp = wp;
        g_eatChar = true; // Ctrl+letter makes a control character
        return eat;
    }
    if ((msg == WM_KEYUP || msg == WM_SYSKEYUP) && g_eatKeyUp && wp == g_eatKeyUp) {
        g_eatKeyUp = 0;
        return eat;
    }
    if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && !wp)) { // Alt+Tab and the like: the key-ups go elsewhere
        for (bool& b : g_eatUp) b = false;
        for (bool& b : g_gameDown) b = false;
        g_eatChar = false;
    }
    // Key-ups (and the character) of keys claimed on key-down, also when the menu closed in between
    const bool keyUp = msg == WM_KEYUP || msg == WM_SYSKEYUP;
    const bool keyDown = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    static constexpr WPARAM kButtons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
    const UINT button = msg - WM_LBUTTONDOWN; // left, right, middle: press, release, double click
    const WPARAM held = button < 9 ? kButtons[button / 3] : keyUp || keyDown ? wp : 256;
    const bool release = keyUp || (button < 9 && button % 3 == 1);
    const bool gameUp = release && held < 256 && std::exchange(g_gameDown[held], false);
    const bool claimedUp = keyUp && wp < 256 && std::exchange(g_eatUp[wp], false) && !gameUp;
    const bool claimedChar = (msg == WM_CHAR || msg == WM_SYSCHAR) && g_eatChar;
    if (claimedChar || keyDown) g_eatChar = false;

    const bool menuInput = g_visible.load();
    const bool cardInput = !menuInput && g_interactive.load() && (IsMouseMessage(msg) || msg == WM_SETFOCUS || msg == WM_KILLFOCUS); // mouse only
    if ((menuInput || cardInput) && g_ready.load() && !g_frameFailed.load() && (IsMouseMessage(msg) || IsKeyboardMessage(msg) || msg == WM_SETFOCUS || msg == WM_KILLFOCUS)) {
        bool wantMouse = false, wantKeyboard = false;
        {
            std::lock_guard<std::mutex> lock(g_imguiLock);
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, IsClientMouseMessage(msg) ? ScaleMouse(hwnd, lp) : lp);
            const ImGuiIO& io = ImGui::GetIO();
            wantMouse = io.WantCaptureMouse;
            wantKeyboard = io.WantCaptureKeyboard || io.WantTextInput;
        }
        if (menuInput && keyDown && wp < 256 && g_client && g_client->CaptureKey(wp)) {
            g_eatUp[wp] = true;
            g_eatChar = true;
            return eat;
        }
        if (!gameUp && ((IsMouseMessage(msg) && wantMouse) || (IsKeyboardMessage(msg) && wantKeyboard))) {
            if (keyDown && wp < 256 && !g_gameDown[wp]) g_eatUp[wp] = true; // (Esc closes the menu on its press: what is left of it is not the game's)
            return eat;
        }
    }
    if (claimedUp || claimedChar || (keyDown && (lp & (1 << 30)) && wp < 256 && g_eatUp[wp])) return eat;
    if (!release && held < 256) g_gameDown[held] = true;
    if (keyDown && g_client) g_client->GameKeyDown(wp, (lp & (1 << 30)) != 0);
    return d;
}

LRESULT CALLBACK ApexWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT replayed;
    if (Replay(hwnd, msg, wp, lp, replayed)) return replayed; // counted, and seen by the menu, when it first came
    // A button, wheel or key press or release, or a focus change (key auto-repeat and mouse moves are not counted)
    if ((IsMouseMessage(msg) && msg != WM_MOUSEMOVE) || msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_ACTIVATEAPP ||
        ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lp & (1 << 30))))
        g_inputEvents.fetch_add(1, std::memory_order_relaxed);
    if (msg == WM_MOUSEWHEEL) g_wheel += GET_WHEEL_DELTA_WPARAM(wp);
    // Apex's part never throws into the window procedure: on an exception the message goes to the game as it would
    // without Apex (the screenshot's marker bit stripped), and Apex's input handling stays off from then on
    WndDecision fallback;
    fallback.lp = lp & ~kSyntheticGameKey;
    bool decided = false;
    const WndDecision d = HookGuard::Run("Apex window procedure (menu input, hotkeys)", fallback, [&] {
        const WndDecision r = Decide(hwnd, msg, wp, lp);
        decided = true;
        return r;
    });
    if (!decided) { // Decide threw now, or its site is off: nothing can close the menu any more, so hide it
        g_frameFailed.store(true);
        g_visible.store(false);
    }
    if (!d.forward) return d.result;
    if (Hold(hwnd, msg, wp, d.lp)) return 0;
    const LRESULT forwarded = CallWindowProcW(g_original, hwnd, msg, wp, d.lp);
    if (d.keyDownAfter && g_client)
        HookGuard::Try("Apex hotkeys (game key)", [&] { g_client->GameKeyDown(wp, (d.lp & (1 << 30)) != 0); });
    return forwarded;
}

} // namespace

void SetClient(Client* client) { g_client = client; }

void Init(IDirect3DDevice9* device, HWND window) {
    if (g_ready.load() || !device || !window) return;
    std::lock_guard<std::mutex> lock(g_imguiLock);
    IMGUI_CHECKVERSION();
    // development builds (memory_owners): the menu's and fonts' memory counted apart (every ImGui block goes through these)
    if constexpr (DevSwitches::kCompiled) ImGui::SetAllocatorFunctions(&ApexMemory::ImGuiAlloc, &ApexMemory::ImGuiFree, nullptr);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = ApexPaths::ImGuiIniFileUtf8(); // never the default imgui.ini in Game\Bin (S3SS's)
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigErrorRecoveryEnableTooltip = kDevToolsBuild; // (Dear ImGui's red note about a mistake in the menu's code: for its developers)
    VioletTheme::TakeColours();
    VioletTheme::ApplyStyle(ImGui::GetStyle()); // Apex's own context: the Violet style is global here
    VioletTheme::LoadFonts(io);                   // before the first frame (the DX9 backend builds the atlas lazily)
    g_baseStyle = ImGui::GetStyle();
    if (!ImGui_ImplWin32_Init(window) || !ImGui_ImplDX9_Init(device)) {
        LOG_ERROR("[Overlay] ImGui backends failed to initialise");
        ImGui::DestroyContext();
        return;
    }
    g_window = window;
    ApexUi::SetLogoDevice(device);
    g_ready.store(true);
    LOG_INFO("[Overlay] ImGui ready (" + std::string(IMGUI_VERSION) + ")");
}

void InstallWndProc() {
    if (g_wndProcInstalled.load() || !g_window) return;
    const WNDPROC before = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_window, GWLP_WNDPROC));
    LOG_INFO("[Overlay] Window procedure before Apex: " + HookChain::AddressText(reinterpret_cast<const void*>(before)));
    SetLastError(0);
    g_original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ApexWndProc)));
    if (!g_original && GetLastError() != 0) {
        LOG_ERROR(std::format("[Overlay] SetWindowLongPtr failed ({})", GetLastError()));
        return;
    }
    g_wndProcInstalled.store(true);
    LOG_INFO("[Overlay] Window procedure subclassed (Apex first, capture-only)");
}

bool WndProcInstalled() { return g_wndProcInstalled.load(); }
UINT InputEvents() { return g_inputEvents.load(std::memory_order_relaxed); }
void SetMouseHoldGate(bool (*gate)()) { g_holdGate.store(gate); }
void ReleaseHeldMouse() {
    std::lock_guard<std::mutex> lock(g_holdLock);
    ReleaseHeldLocked();
}

namespace {
void DrawFrame(IDirect3DDevice9* device);
}

// 07/10, players' Runtime Error: the menu's frame runs inside the game's EndScene. An exception there is caught and the
// menu stays off for the session (ImGui is left mid-frame, it cannot simply go on); the Reset handling still runs, as the
// ImGui device objects still have to be released before a Reset.
void Frame(IDirect3DDevice9* device) {
    if (!g_ready.load() || !device) return;
    if (!HookGuard::Run("Apex menu frame", [device] { DrawFrame(device); })) {
        g_frameFailed.store(true);
        g_visible.store(false); // and its input is no longer captured (ApexWndProc)
    }
}

namespace {
// (developer builds) the menu tour's picture of this frame: the back buffer read into system memory, X8R8G8B8 only
FramePicture g_framePicture = nullptr;
void TakeFramePicture(IDirect3DDevice9* device) {
    const FramePicture done = g_framePicture;
    g_framePicture = nullptr;
    IDirect3DSurface9 *back = nullptr, *flat = nullptr, *sys = nullptr;
    D3DSURFACE_DESC d{};
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || FAILED(back->GetDesc(&d)) ||
        (d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8)) {
        if (back) back->Release();
        return;
    }
    IDirect3DSurface9* from = back;
    // (a multisampled buffer is resolved first: GetRenderTargetData reads only plain ones)
    if (d.MultiSampleType != D3DMULTISAMPLE_NONE &&
        SUCCEEDED(device->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &flat, nullptr)) &&
        SUCCEEDED(device->StretchRect(back, nullptr, flat, nullptr, D3DTEXF_NONE)))
        from = flat;
    std::vector<unsigned char> bgr;
    D3DLOCKED_RECT lr{};
    if (from != back || d.MultiSampleType == D3DMULTISAMPLE_NONE)
        if (SUCCEEDED(device->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
            SUCCEEDED(device->GetRenderTargetData(from, sys)) && SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            bgr.resize(static_cast<size_t>(d.Width) * d.Height * 3);
            for (UINT y = 0; y < d.Height; ++y) {
                const unsigned char* row = static_cast<const unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch;
                for (UINT x = 0; x < d.Width; ++x) std::memcpy(&bgr[(static_cast<size_t>(y) * d.Width + x) * 3], row + x * 4, 3);
            }
            sys->UnlockRect();
        }
    if (sys) sys->Release();
    if (flat) flat->Release();
    back->Release();
    if (!bgr.empty()) done(bgr.data(), d.Width, d.Height);
}

void DrawFrame(IDirect3DDevice9* device) {
    static FrameClock frameClock;
    const auto frameStart = FrameClock::Clock::now();
    const float frameDelta = frameClock.Step(frameStart);
    if constexpr(kMemoryOptimizationTest){
        static FramePacing::Session pacing;
        static auto gateAt=FrameClock::Clock::time_point{};
        static bool world=false;
        if(frameStart>=gateAt){world=WorldSession::InWorld();gateAt=frameStart+std::chrono::milliseconds(250);}
        const bool ready=world&&!g_visible.load(std::memory_order_relaxed)&&g_window&&GetForegroundWindow()==g_window;
        if(pacing.Step(frameDelta*1000.,ready)){
            const auto& p=pacing.frames;
            LOG_INFO(std::format("[FramePacing] Foreground gameplay: {} frames, mean {:.2f} ms ({:.1f} fps), p50/p95/p99 {:.1f}/{:.1f}/{:.1f} ms, max {:.1f} ms, over 33.3 ms {}, over 50 ms {}; intervals include presentation/limiting, percentiles rounded upward",
                p.count,p.total/p.count,1000.*p.count/p.total,p.Percentile(50),p.Percentile(95),p.Percentile(99),p.maximum,p.over33,p.over50));
            pacing.NextWindow();
        }
    }
    IDirect3DSurface9* bb = nullptr;
    D3DSURFACE_DESC desc{};
    if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        bb->GetDesc(&desc);
        bb->Release();
        g_bbWidth.store(desc.Width);
        g_bbHeight.store(desc.Height);
    }
    const bool always = g_client && g_client->AlwaysDraw(); // every frame (the client runs its shortcuts there)
    // (one frame more once the menu closes: ImGui's frame count stands still while nothing shows, and an open question ends when
    // the count says its page was not drawn)
    static bool s_menuDrawn = false;
    const bool visible = g_visible.load(), closed = std::exchange(s_menuDrawn, visible) && !visible;
    const bool draw = !g_captureSuppressed.load() && (visible || always || closed);
    if (!draw || !g_client) {
        SetInteractive(false); // a card that took the mouse (Room to save) is gone: its last frame's capture must not stay
        return;
    }

    const auto beforeLock = FrameClock::Clock::now();
    std::lock_guard<std::mutex> lock(g_imguiLock);
    const auto afterLock = FrameClock::Clock::now();
    ImGuiIO& io = ImGui::GetIO();
    if (g_clearInput.exchange(false)) {
        io.ClearInputKeys();
        io.ClearInputMouse();
    }
    if (VioletTheme::TakeColours()) { // the launcher's theme changed
        VioletTheme::ApplyStyle(g_baseStyle);
        g_appliedScale = 0.0f;
    }
    VioletTheme::UpdateFonts(io); // another language may need another script's font (only between frames)
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    io.DeltaTime = frameDelta;
    const auto prepared = FrameClock::Clock::now();
    if (desc.Width && desc.Height) io.DisplaySize = ImVec2(static_cast<float>(desc.Width), static_cast<float>(desc.Height));

    // Size of the UI: the user's text size times the resolution (1080p = 1). Paddings, spacing and rounding scale with the
    // text, so the layout keeps its proportions at every text size.
    // Grows slower than the resolution (4K = 1.57, not 2): high-resolution monitors are also bigger, so a straight 2x
    // looked oversized. 0.9 at 1080p keeps the menu compact there too.
    const float h = desc.Height ? std::fmin(std::fmax(static_cast<float>(desc.Height) / 1080.0f, 0.75f), 3.0f) : 1.0f;
    const float res = 0.9f * std::pow(h, 0.8f);
    const float scale = res * std::fmin(std::fmax(g_client->FontScale(), 0.5f), 3.0f);
    if (std::fabs(scale - g_appliedScale) > 0.001f) {
        ImGuiStyle& style = ImGui::GetStyle();
        style = g_baseStyle;
        style.ScaleAllSizes(scale);
        g_appliedScale = scale;
    }
    ImGui::GetStyle().FontScaleMain = scale;
    // Keep the compact frame height exact even when Segoe UI falls back to a different base font.
    ImGui::GetStyle().FramePadding.y = std::fmax(0.0f, (VioletTheme::kControlCompact - VioletTheme::BaseFontSize()) * 0.5f * scale);

    ImGui::NewFrame();
    g_client->Draw();
    ImGui::EndFrame();
    ImGui::Render();
    const auto built = FrameClock::Clock::now();
    const auto input = ExtraHooks::MarkVertexInput(); // (the backend's SetFVF is undone by its state block, unseen)
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    ExtraHooks::RestoreVertexInput(input);
    if (g_framePicture) TakeFramePicture(device);
    const auto submitted = FrameClock::Clock::now();
    const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
    static auto lastSlowLog = FrameClock::Clock::time_point{};
    if (g_visible.load() && (ms(frameStart, submitted) > 50.0 || frameDelta > 0.05f) && submitted - lastSlowLog > std::chrono::seconds(10)) {
        lastSlowLog = submitted;
        LOG_WARNING(std::format("[Overlay] Slow panel: total {:.2f} ms; pre-lock {:.2f}, lock {:.2f}, backend {:.2f}, UI {:.2f}, DX9 submit {:.2f}; game frame {:.2f} ms; vertices {}, indices {}",
            ms(frameStart, submitted), ms(frameStart, beforeLock), ms(beforeLock, afterLock), ms(afterLock, prepared), ms(prepared, built), ms(built, submitted), frameDelta * 1000.0f,
            ImGui::GetDrawData()->TotalVtxCount, ImGui::GetDrawData()->TotalIdxCount));
    }
}

} // namespace

void BeforeReset() {
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lock(g_imguiLock);
    ImGui_ImplDX9_InvalidateDeviceObjects();
}

void AfterReset() {
    if (!g_ready.load()) return;
    std::lock_guard<std::mutex> lock(g_imguiLock);
    ImGui_ImplDX9_CreateDeviceObjects();
}

void Shutdown() {
    if (g_wndProcInstalled.exchange(false) && g_window && g_original) SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_original));
    if (g_ready.exchange(false)) {
        std::lock_guard<std::mutex> lock(g_imguiLock);
        ApexUi::ReleaseLogo();
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
}

bool IsVisible() { return g_visible.load(); }

float TakeWheel() { return (float)g_wheel.exchange(0) / WHEEL_DELTA; }

bool MouseOverMenu() {
    if (!g_visible.load() || !g_ready.load()) return false;
    std::lock_guard<std::mutex> lock(g_imguiLock);
    return ImGui::GetIO().WantCaptureMouse;
}

void RequestFramePicture(FramePicture done) {
    if constexpr (kDevToolsBuild) g_framePicture = done;
}

void SetVisible(bool visible) {
    if (visible && g_client && !g_client->CanOpen()) return;
    if (g_visible.exchange(visible) != visible && !visible) g_clearInput.store(true); // no stuck keys when it opens again
}

void SetInteractive(bool interactive) {
    if (g_interactive.exchange(interactive) != interactive && !interactive) g_clearInput.store(true);
}

void SetCaptureSuppressed(bool suppressed) { g_captureSuppressed.store(suppressed); }

bool PostGameKeyPress(WPARAM vk) {
    if (!g_window || !g_original || !IsWindow(g_window)) return false;
    // Windows delivers a bare F10 as WM_SYSKEYDOWN/WM_SYSKEYUP: post it the same way a real press arrives.
    const bool sys = vk == VK_F10;
    const UINT downMsg = sys ? WM_SYSKEYDOWN : WM_KEYDOWN, upMsg = sys ? WM_SYSKEYUP : WM_KEYUP;
    const LPARAM scan = static_cast<LPARAM>((MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC) << 16) | 1 | kSyntheticGameKey);
    if (!PostMessageW(g_window, downMsg, vk, scan)) return false;
    const LPARAM up = scan | (1ll << 30) | (1ll << 31);
    if (!PostMessageW(g_window, upMsg, vk, up) && !PostMessageW(g_window, upMsg, vk, up))
        LOG_WARNING("[Overlay] Could not post the synthetic game key release");
    return true;
}

HWND Window() { return g_window; }

} // namespace Overlay
