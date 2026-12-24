// The in-game runner's live settings (tools/ingame_runner, step `settings`): compiled into its own build only (build.ps1 -RunnerLive). A settings.toml put into
// the load's capture folder is applied as a preset is, and renamed settings-<n>.toml. The log says how long the frames before it took.
#ifdef APEX_RUNNER_LIVE
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <format>
#include <vector>
#include <toml++/toml.hpp>
#include "apex_config.h"
#include "apex_log.h"
#include "d3d9_hooks.h"
#include "memory_patch.h"
#include "patch_base.h"

namespace {
void Pump() {
    static const std::filesystem::path folder = [] {
        wchar_t text[1024];
        const DWORD n = GetEnvironmentVariableW(L"APEX_RUNNER_CAPTURES", text, 1024);
        return std::filesystem::path(n && n < 1024 ? text : L"");
    }();
    if (folder.empty()) return;
    static LARGE_INTEGER rate{}, last{};
    static std::vector<float> frames; // ms, since the last settings
    static ULONGLONG looked = 0;
    static int count = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!rate.QuadPart) QueryPerformanceFrequency(&rate);
    if (last.QuadPart && frames.size() < 100000) frames.push_back(static_cast<float>(1000.0 * (now.QuadPart - last.QuadPart) / rate.QuadPart));
    last = now;
    if (GetTickCount64() - looked < 50) return;
    looked = GetTickCount64();
    std::error_code ec;
    const auto file = folder / L"settings.toml";
    if (!std::filesystem::exists(file, ec)) return;
    static ULONGLONG pressed = 0; // as a click in the menu: the button goes down, and a tenth of a second later up
    if (!pressed) return pressed = GetTickCount64(), MemPatch::ListThreadsAhead();
    if (GetTickCount64() - pressed < 100) return;
    pressed = 0;
    try {
        const toml::table t = toml::parse_file(file.wstring());
        std::string took = "no frames";
        const size_t skip = std::min<size_t>(frames.size() / 3, 120); // (the first ones still settle)
        std::vector<float> f(frames.begin() + skip, frames.end());
        if (!f.empty()) {
            std::sort(f.begin(), f.end());
            took = std::format("{} frames: p10 {:.2f} p50 {:.2f} p90 {:.2f} p99 {:.2f} ms", f.size(), f[f.size() / 10], f[f.size() / 2], f[f.size() * 9 / 10], f[f.size() * 99 / 100]);
        }
        for (const auto& p : PatchManager::Get().GetPatches())
            if (const float ms = p->GpuCostMs(); ms >= 0.0f) took += std::format(", {} {:.3f}", p->GetName(), ms);
        ApexConfig::ApplyFeatureState(t);
        LOG_INFO(std::format("[RunnerLive] settings {} applied ({}); before it {}", ++count, t["note"].value_or(std::string("no note")), took));
    } catch (const std::exception& e) {
        LOG_ERROR(std::format("[RunnerLive] settings {} not applied: {}", ++count, e.what()));
    }
    std::filesystem::rename(file, folder / std::format(L"settings-{}.toml", count), ec);
    frames.clear();
}
} // namespace

void StartRunnerLive() {
    D3D9Hooks::RegisterPresent("RunnerLive", [](D3D9Hooks::DeviceContext&, const RECT*, const RECT*, HWND, const RGNDATA*) {
        Pump();
        return D3D9Hooks::HookAction::Continue;
    });
}
#endif
