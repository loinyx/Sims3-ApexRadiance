// Apex Radiance for The Sims 3: ApexRadiance.asi, a standalone ASI for The Sims 3 (TS3W.exe) that runs next to an
// unmodified official Sims3SettingsSetter.
//
// Start-up:
//  DllMain      process check, instance mutexes (a second copy, or an older S3SSApex.asi that loaded first, keeps this
//               copy idle), Direct3DCreate9 export detour (d3d9_bootstrap.h), init thread.
//  init thread  ApexRadiance_LOG.txt, game version, background precompile of Apex's HLSL shaders (shader_cache.h),
//               S3SS detection, features created, one-time migration (previous
//               S3SS\Apex\Apex.toml, else S3SS.toml), settings (menu, display, Picture, profiler); then waits until
//               the game settled (first Present + 1 s, so official S3SS has loaded its own patches), checks for the
//               old combined build and an older S3SSApex.asi, resolves the game-code addresses (game_addresses.h:
//               fixed on Steam 1.67.2, signature scan elsewhere), installs the enabled features, and becomes the pump:
//               every 10 ms each feature's Update() and the config autosave.
//  Lifetime     pinned before any hook or worker starts; released by Windows at process exit.
#include <windows.h>
#include "apex_config.h"
#include "apex_gui.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "apex_version.h"
#include "address_space.h"
#include "restart_host.h"
#include "oop_client.h"
#include "va_ledger.h"
#include "dev_switches.h"
#include "game_alloc_categories.h"
#include "allocator_tuning.h"
#include "stream_arena.h"
#include "build_flavor.h"
#include "conflict_guard.h"
#include "crash_report.h"
#include "delegate_sig_fix.h"
#include "edit_mode_guard.h"
#include "save_name_fix.h"
#include "bone_index_guard.h"
#include "find_location_guard.h"
#include "floor_draw_guard.h"
#include "floor_shadow_height.h"
#include "sky_clock_guard.h"
#include "pick_readback.h"
#include "lot_wait.h"
#include "readback_bench.h"
#include "d3d9_bootstrap.h"
#include "frame_profiler.h"
#include "game_addresses.h"
#include "game_version.h"
#include "hook_guard.h"
#include "module_lifetime.h"
#include "load_timing.h"
#include "transition_watch.h"
#include "transition_calls.h"
#include "lot_load_analysis.h"
#include "overlay.h"
#include "patch_base.h"
#include "s3ss_detect.h"
#include "shader_cache.h"
#include "platform.h"
#include "gpu_trace.h"
#include "apex_session.h"
#include "world_session.h"
#include <psapi.h>
#include "edit_in_game_arg.h"
#include <tlhelp32.h>
#include <format>
#include <string>
#ifdef APEX_RUNNER_LIVE
void StartRunnerLive(); // (features/runner_live.cpp)
#endif

#pragma comment(lib, "version.lib") // GetFileVersionInfoW (LogEnvironment)

namespace {

HMODULE g_module = nullptr;
HANDLE g_stop = nullptr; // process-lifetime pump; retained for stop-aware startup waits
HANDLE g_thread = nullptr;

constexpr DWORD kPumpIntervalMs = 10;
constexpr ULONGLONG kSettleAfterPresentMs = 1000; // official S3SS loads its patches from its hook thread at startup
constexpr ULONGLONG kSettleTimeoutMs = 20000;     // no Present by then (no device, headless): install anyway

bool Stopping(DWORD waitMs = 0) { return g_stop && WaitForSingleObject(g_stop, waitMs) == WAIT_OBJECT_0; }

EditInGameArg::Scan g_editArgW, g_editArgA; // DllMain's command-line scan, logged once the log is open

std::string ParentProcessName() {
    const DWORD self = GetCurrentProcessId();
    DWORD parent = 0;
    std::wstring name = L"?";
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return "?";
    PROCESSENTRY32W e{sizeof e};
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (e.th32ProcessID == self) { parent = e.th32ParentProcessID; break; }
    e.dwSize = sizeof e;
    for (BOOL ok = parent && Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (e.th32ProcessID == parent) { name = e.szExeFile; break; }
    CloseHandle(snap);
    return ApexUtil::ToUtf8(name);
}

// One line on how the game was started (a save opened directly or the main menu, Apex Launcher's marker, the game's
// -editInGameMode and what was renamed) and, when the switch was renamed, the pack selection the game reads instead
// (LoadOption.ini selectedflags). Names only: the save's name and paths are left out.
void LogLaunch() {
    const std::wstring line = GetCommandLineW();
    std::wstring lower = line;
    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
    const bool save = lower.find(L"-worldfile") != std::wstring::npos;
    const auto& w = g_editArgW;
    LOG_INFO(std::format("[LaunchDiag] Start: {}; parent {}; -apexDirect {}; editInGameMode {} (value \"{}\"), renamed {} (ANSI copy {}, {} for the old launcher's value)",
                         save ? "save on the command line (direct to the save)" : "no save on the command line (main menu)",
                         ParentProcessName(), w.marked ? "yes" : "no", w.found, w.value, w.renamed, g_editArgA.renamed, w.legacy));
    if (w.found > w.renamed)
        LOG_WARNING("[LaunchDiag] -editInGameMode stays on the command line: the game opens the save in its edit-in-game mode with time stopped (Create a World's start, or a launcher that did not mark its start)");
    if (w.renamed) {
        wchar_t flags[32] = {};
        const std::wstring ini = ApexPaths::GameDocumentsDirectory() + L"LoadOption.ini";
        GetPrivateProfileStringW(L"productoption", L"selectedflags", L"(none)", flags, 32, ini.c_str());
        LOG_INFO("[LaunchDiag] Without -editInGameMode the game mounts the packs of LoadOption.ini selectedflags " + ApexUtil::ToUtf8(flags));
    }
}

// The world's mode (WorldManager +0x1B4: 0 tool mode / loading, 2 edit-in-game with time stopped) and active byte (+0x41),
// one line per change, from the pump. Read-only, as WorldSession. At most kModeLines lines, then a count.
bool ReadWorldMode(uintptr_t global, int& mode, int& active) {
    __try {
        if (const uintptr_t world = *reinterpret_cast<const uintptr_t*>(global)) {
            mode = *reinterpret_cast<const int*>(world + 0x1B4);
            active = *reinterpret_cast<const unsigned char*>(world + 0x41);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void WatchWorldMode() {
    constexpr int kModeLines = 24;
    static int lastMode = -2, lastActive = -2, lines = 0, changes = 0;
    const uintptr_t global = GameAddr::Get(GameAddr::Id::WorldManagerPtr);
    int mode = -1, active = -1;
    if (!global || !ReadWorldMode(global, mode, active)) return;
    if (mode == lastMode && active == lastActive) return;
    ++changes;
    if (lines < kModeLines) {
        ++lines;
        LOG_INFO(std::format("[LaunchDiag] World mode {} -> {}, active {}{}", lastMode, mode, active,
                             mode == 2 ? ": edit-in-game mode, time cannot run" : ""));
    } else if (lines == kModeLines) {
        ++lines;
        LOG_INFO(std::format("[LaunchDiag] World mode: {} changes, further ones are not logged", changes));
    }
    lastMode = mode;
    lastActive = active;
}

std::wstring ModuleName(HMODULE m) {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(m, path, MAX_PATH);
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    return base;
}

void OpenLog() {
    const std::string header = ApexSession::LogHeader(), id = ApexSession::Id();
    if (ApexPaths::EnsureApexDirectory() && ApexLog::Open(ApexPaths::LogFile(), header, id)) return;
    // Documents not reachable: next to the game (never S3SS_LOG.txt)
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir.resize(dir.find_last_of(L"\\/") + 1);
    ApexLog::Open(dir + L"ApexRadiance_LOG.txt", header, id);
}

// Every kHeartbeatMs: memory, frames and the world, so a log that just stops still shows how the session was going.
// The address space is what ends a TS3 session (a 32-bit game): a warning once less than kAddressHeadroomMb is left (of 4 GB
// for a large-address-aware game, of 2 GB for one that is not).
constexpr ULONGLONG kHeartbeatMs = 60000;
constexpr uint64_t kAddressHeadroomMb = 600;
void Heartbeat(ULONGLONG elapsedMs) {
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm);
    MEMORYSTATUSEX mem{sizeof mem};
    GlobalMemoryStatusEx(&mem);
    const uint64_t usedMb = (mem.ullTotalVirtual - mem.ullAvailVirtual) >> 20, totalMb = mem.ullTotalVirtual >> 20;
    const GpuTrace::Pacing f = GpuTrace::Pace();
    const std::string line = std::format("[Heartbeat] {} up | address space {} of {} MB | private {} MB, working set {} MB | RAM {} MB free | "
                                         "{:.0f} fps, longest frame {} ms{}",
                                         ApexSession::Duration(ApexSession::UptimeMs()), usedMb, totalMb, pm.PrivateUsage >> 20,
                                         pm.WorkingSetSize >> 20, mem.ullAvailPhys >> 20, f.frames * 1000.0 / (elapsedMs ? elapsedMs : kHeartbeatMs), f.worstMs,
                                         f.hitches ? std::format(", {} freeze(s) over {} ms (or the game was in the background)", f.hitches, GpuTrace::kHitchMs) : "");
    static bool warned = false;
    if (usedMb + kAddressHeadroomMb >= totalMb && !warned) {
        warned = true;
        LOG_WARNING(line + " | the game is close to its memory limit: a crash or a low-memory save may follow");
    } else {
        if (usedMb + kAddressHeadroomMb + 200 < totalMb) warned = false;
        LOG_INFO(line);
    }
}

// The world's state as it changes: loading, playing, back on the main menu (read-only, safe off the render thread)
void WatchWorld() {
    static int was = -1;
    const int now = WorldSession::WorldActive() ? 1 : 0;
    if (now == was) return;
    if (was != -1) LOG_INFO(now ? "[World] A world is open" : "[World] The world closed (main menu, travel or quit)");
    was = now;
}

// An older S3SSApex.asi loaded first and runs: this copy stays idle (no hooks, no menu) and only says why in its log.
DWORD WINAPI IdleNoticeThread(LPVOID) {
    OpenLog();
    LOG_ERROR("[Main] An older S3SSApex.asi is also installed; delete it from Game\\Bin. It loaded first, so this copy of " APEX_PRODUCT_NAME
              " " APEX_VERSION_STRING " stays idle (no features, no menu) until it is removed.");
    ApexLog::Close();
    return 0;
}

// "1.2.3.4" from a file's version resource (empty when it has none)
std::string FileVersion(const std::wstring& path) {
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (!size) return {};
    std::string buf(size, '\0');
    VS_FIXEDFILEINFO* info = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW(path.c_str(), 0, size, buf.data()) || !VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) return {};
    return std::format("{}.{}.{}.{}", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS), HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
}

// What a bug report needs about the player's setup: the ASI mods and the DLLs other mods put in Game\Bin (name, size,
// date, version) and the game's own graphics options (Options.ini)
void LogEnvironment() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir.resize(dir.find_last_of(L"\\/") + 1);
    std::string mods;
    for (const wchar_t* pattern : {L"*.asi", L"d3d9.dll", L"dxgi.dll", L"dinput8.dll", L"wininet.dll", L"version.dll", L"dsound.dll", L"winmm.dll", L"d3d11.dll", L"dxvk.conf", L"*.ini"}) {
        WIN32_FIND_DATAW fd{};
        const HANDLE h = FindFirstFileW((dir + pattern).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            SYSTEMTIME st{};
            FileTimeToSystemTime(&fd.ftLastWriteTime, &st);
            const unsigned long long bytes = (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            const std::string version = FileVersion(dir + fd.cFileName);
            mods += std::format("\n    {} ({} bytes, {:04}-{:02}-{:02}{})", ApexUtil::ToUtf8(fd.cFileName), bytes, st.wYear, st.wMonth, st.wDay,
                                version.empty() ? std::string() : ", version " + version);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    LOG_INFO("[Main] Game\\Bin mods and wrappers:" + (mods.empty() ? std::string(" none found") : mods));
    // The game's graphics options (resolution, edge smoothing, quality levels ...)
    const std::wstring options = ApexPaths::GameDocumentsDirectory() + L"Options.ini";
    FILE* f = nullptr;
    if (!ApexPaths::GameDocumentsDirectory().empty() && _wfopen_s(&f, options.c_str(), L"rb") == 0 && f) {
        std::string text, line;
        char buf[512];
        while (fgets(buf, sizeof buf, f)) {
            line = buf;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (!line.empty() && text.size() < 6000) text += "\n    " + line;
        }
        fclose(f);
        LOG_INFO("[Main] Options.ini:" + text);
    } else {
        LOG_INFO("[Main] Options.ini not found in " + ApexUtil::ToUtf8(ApexPaths::GameDocumentsDirectory()));
    }
}

// Waits until the game has presented a frame and a moment has passed (or the timeout). False when stopping.
bool WaitForSettle() {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        if (Stopping(50)) return false;
        const ULONGLONG now = GetTickCount64();
        if (ApexD3D::PresentSeen() && now - ApexD3D::FirstPresentTick() >= kSettleAfterPresentMs) return true;
        if (now - start >= kSettleTimeoutMs) {
            LOG_WARNING("[Main] No Present after 20 s: installing the features anyway");
            return true;
        }
    }
}

// Start-up, then the pump (InitThread)
DWORD InitBody() {
    OpenLog();
    LOG_INFO(std::format("[Main] {} {} ({}) in {}", APEX_PRODUCT_NAME, APEX_VERSION_STRING, "unified build",
                         ApexUtil::ToUtf8(ModuleName(nullptr))));
    LOG_INFO("[Main] Files: " + ApexUtil::ToUtf8(ApexPaths::ApexDirectory()));
    if (DetectGameVersion()) LOG_INFO(std::format("[Main] Game: {} [0x{:08X}]", GetGameVersionName(), g_exeTimestamp));
    else LOG_WARNING(std::format("[Main] Unknown game build [0x{:08X}]: game-code features start only where their code is found by signature", g_exeTimestamp));
    LOG_INFO("[Main] Platform: " + Platform::Summary());
    LogEnvironment();
    LogLaunch();
    // Apex's HLSL shaders (every quality and mode) compile now on a background thread, so the render thread never runs
    // D3DCompile: the features only create the shader objects from the bytecode (shader_cache.h).
    ShaderCache::Start();
    SaveNameFix::Start(); // game fix, only with -worldFile on the command line: the save keeps its name (save_name_fix.h)


    S3SSDetect::Scan();
    ApexD3D::EnsureInstalled(); // only does something when the DllMain install could not happen

    try {
        ApexConfig::LoadDeveloperMode();
        DevSwitches::Load();             // numbered development builds: [dev_build] measurement and fix switches
        VaLedger::InstallEarly();        // measurements on: who reserves the address space
        GameAllocCategories::Install();  // measurements on: the game heap by EA memory category
        PatchManager::Get().CreateAll();
        ApexConfig::EnsureMigrated();
        ApexConfig::LoadSettings();
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("[Main] Settings could not be loaded: ") + e.what());
    }

    AddressSpace::Start(); // detailed memory observer only while developer mode is enabled
    LOG_INFO(kPublicBuild ? "[Main] Unified build: normal mode" : "[Main] Unified build: developer mode");
    if (!WaitForSettle()) return 0;
    const S3SSDetect::Info& s3ss = S3SSDetect::Rescan();
    if (s3ss.oldStandalone) {
        // It loaded after this build, found Local\S3SSApex.<pid> taken and idles; it still has to go.
        LOG_WARNING("[Main] An older " + ApexUtil::ToUtf8(s3ss.oldStandaloneModule) + " is also installed; delete it from Game\\Bin (it stays idle meanwhile)");
        ApexGui::SetOldStandaloneNotice(ApexUtil::ToUtf8(s3ss.oldStandaloneModule));
    }
    if (s3ss.oldCombinedBuild) {
        LOG_ERROR("[Main] The old combined build (" + ApexUtil::ToUtf8(s3ss.combinedModule) + ") is loaded too: " APEX_PRODUCT_NAME "'s features stay off. Delete it from Game\\Bin.");
        ApexGui::SetStartup(ApexGui::Startup::RefusedOldBuild, ApexUtil::ToUtf8(s3ss.combinedModule));
    } else {
        // Game-code addresses: fixed on Steam 1.67.2, found by signature on other builds (game code decrypted by now)
        GameAddr::Resolve();
        try {
            ApexConfig::LoadFeatures();
        } catch (const std::exception& e) {
            LOG_ERROR(std::string("[Main] Features could not be started: ") + e.what());
        }
        ApexGui::SetStartup(ApexGui::Startup::Running);
        AllocatorTuning::Install(); // allocator_trim / allocator_top_down (the allocator exists by now)
        StreamArena::Install();     // stream_arena (dev switch, off unless set)
        EditModeGuard::Install(g_editArgW.marked); // game fix: Apex Launcher's EA app start never opens worlds in edit-in-game mode
        DelegateSigFix::Install();  // game fix, always on: zero-parameter script delegates (delegate_sig_fix.h)
        OopClient::EnablePlugins(); // [oop] plugins: none by default; listed for the host before it starts
        RestartHost::Start();       // [ui] restart_host: ts3wrap.exe, off by default
        BoneIndexGuard::Install(); // game fix, always on: bone indices past a Sim part's bone list (bone_index_guard.h)
        FloorDrawGuard::Install(); // game fix, always on: lot floors never draw freed pieces (floor_draw_guard.h)
        FloorShadowHeight::Install(); // game fix, always on: floors never shade themselves for a frame (floor_shadow_height.h)
        SkyClockGuard::Install();  // game fix, always on: the sky never reads a midday clock as midnight (sky_clock_guard.h)
        FindLocationGuard::Install(); // game fix, always on: find-good-location skips a missing object (find_location_guard.h)
        PickReadback::Install();   // always on: the mouse pick read back without the GPU wait (pick_readback.h)
        LotWait::Install();        // PerfToggles::LotWaitFullBudget: open lot waits keep the game's lot budget (lot_wait.h)
        ReadbackBench::Install();  // developer mode, [readback_bench] run = true only (readback_bench.h)
#ifdef APEX_RUNNER_LIVE
        StartRunnerLive();
#endif
        LOG_INFO("[Main] Features started");
        {
            std::string on;
            for (const auto& p : PatchManager::Get().GetPatches())
                if (p->IsEnabled()) on += (on.empty() ? "" : ", ") + p->GetName();
            LOG_INFO("[Main] Features on: " + (on.empty() ? std::string("none") : on));
            LOG_INFO(std::string("[Main] Detailed log: ") + (ApexLog::Verbose() ? "on" : "off"));
        }
        LoadTiming::NoteFeaturesStarted();
        TransitionWatch::Start();
        TransitionCalls::Start();
    }
    CrashReport::Install(); // after the game's own start-up (it may set a filter too): ApexRadiance_Crash.txt on a crash

    // Pump: features' periodic work (deferred reinstalls, lamp scans scheduled off the render thread) and autosave.
    ULONGLONG lastGuardTick = 0, lastHeartbeat = GetTickCount64();
    (void)GpuTrace::Pace(); // (the first heartbeat counts its own minute, not every frame since the device came)
    while (!Stopping(kPumpIntervalMs)) {
        // each step caught on its own (07/10, players' Runtime Error): one that throws is noted and the pump goes on
        if (ApexGui::GetStartup() == ApexGui::Startup::Running) HookGuard::Try("Pump: features' periodic work", [] { PatchManager::Get().UpdateAll(); });
        HookGuard::Try("Pump: settings autosave", [] { ApexConfig::PumpAutosave(); });
        HookGuard::Try("Pump: load timing", [] { LoadTiming::Pump(); }); // log lines only ([LoadTiming])
        HookGuard::Try("Pump: transition watch", [] { TransitionWatch::Pump(); });
        HookGuard::Try("Pump: world mode", [] { WatchWorldMode(); }); // [LaunchDiag] lines only
        HookGuard::Try("Pump: transition calls", [] { TransitionCalls::Pump(); });
        HookGuard::Try("Pump: allocator trim", [] { AllocatorTuning::Pump(); }); // allocator_trim
        if constexpr (kDevToolsBuild) if(!kPublicBuild) HookGuard::Try("Pump: lot loading analysis", [] { LotLoadAnalysis::Pump(); });
        const ULONGLONG now = GetTickCount64();
        if (now - lastGuardTick >= 1000) {
            lastGuardTick = now;
            HookGuard::Try("Pump: conflict guard", [] { ConflictGuard::Tick(); }); // TODO(step 8): watchdog
            CrashReport::Refresh();
            GpuTrace::Watch(); // [Freeze]: where the render thread is when no frame came for 15 s
            HookGuard::Try("Pump: world watch", [] { WatchWorld(); });
            if (now - lastHeartbeat >= kHeartbeatMs) {
                const ULONGLONG elapsed = now - lastHeartbeat;
                lastHeartbeat = now;
                HookGuard::Try("Pump: heartbeat", [elapsed] { Heartbeat(elapsed); });
            }
            HookGuard::Try("Pump: crash report feature line", [] {
                std::string on;
                for (const auto& p : PatchManager::Get().GetPatches())
                    if (p->IsEnabled()) on += (on.empty() ? "" : ", ") + p->GetName();
                CrashReport::SetFeatureLine(on);
            });
        }
    }
    return 0;
}

// 07/10, players' Runtime Error: a C++ exception left in start-up or in the pump ends this thread (noted), never the game
DWORD WINAPI InitThread(LPVOID) {
    CrashReport::ThreadStart();
    GpuTrace::Start(); // reports a last session that did not close (a GPU hang), then keeps this one's last steps
    try {
        return InitBody();
    } catch (...) {
        HookGuard::Note("Start-up and pump thread");
    }
    return 1;
}

bool IsGameProcess() {
    const std::wstring exe = ModuleName(nullptr);
    return _wcsicmp(exe.c_str(), L"TS3W.exe") == 0 || _wcsicmp(exe.c_str(), L"TS3.exe") == 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        DisableThreadLibraryCalls(module);
        g_module = module;
        // the launcher and other tools (the ASI loader loads us into Sims3Launcher.exe too): stay loaded and idle. FALSE would
        // unload the DLL at once, and its CRT teardown then crashes freeing thread_local maps (WER dumps on every EA launch)
        if (!IsGameProcess()) return TRUE;
        // (first: before the game reads its arguments; only for Apex Launcher's start, edit_in_game_arg.h)
        g_editArgW = EditInGameArg::Rename(GetCommandLineW());
        g_editArgA = EditInGameArg::Rename(GetCommandLineA());
        if (!ModuleLifetime::Pin(module)) {
            OutputDebugStringA("[" APEX_PRODUCT_NAME "] Could not retain the module for process lifetime; no hooks or workers started\n");
            return FALSE;
        }
        switch (S3SSDetect::AcquireInstanceMutex()) {
        case S3SSDetect::Instance::DuplicateSelf:
            OutputDebugStringA("[" APEX_PRODUCT_NAME "] Another copy of ApexRadiance.asi is already running in this process: this one stays idle\n");
            return TRUE;
        case S3SSDetect::Instance::OldStandaloneFirst:
            OutputDebugStringA("[" APEX_PRODUCT_NAME "] An older S3SSApex.asi is also installed and loaded first: this one stays idle. Delete it from Game\\Bin\n");
            if (HANDLE t = CreateThread(nullptr, 0, IdleNoticeThread, nullptr, 0, nullptr)) CloseHandle(t);
            return TRUE;
        default:
            break;
        }
        LOG_INFO(std::format("[Main] Loaded as {}", ApexUtil::ToUtf8(ModuleName(module))));
        Overlay::SetClient(&ApexGui::Client());
        ApexD3D::InstallFromDllMain(); // d3d9.dll is a static import of TS3W.exe: normally already loaded here
        g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_thread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (!g_thread) OutputDebugStringA("[" APEX_PRODUCT_NAME "] Could not start the init thread\n");
        break;
    }
    case DLL_PROCESS_DETACH:
        GpuTrace::Closed(); // (a write to the mapped trace only)
        // Successful attachment is pinned: no live unload. At process exit do not
        // acquire other threads' locks or recreate/release graphics resources.
        break;
    default:
        break;
    }
    return TRUE;
}
