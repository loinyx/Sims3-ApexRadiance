#include "lot_clouded_skip.h"
#include "apex_log.h"
#include "call_chain.h"
#include "game_addresses.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>

namespace {

using CloudedFn = int(__cdecl*)(unsigned __int64);
using VersionFn = int(__cdecl*)();
// 0x00C62D80 thiscall(WorldManager; point*, lot, float* raw), ret 0xC, the ranked metric in st0
using MetricFn = float(__fastcall*)(void* wm, void* edx, void* point, const uint8_t* lot, float* raw);

constexpr float kFar = 3.0e38f;           // past any squared distance
constexpr ptrdiff_t kLotDetailed = 0xC1;  // Lot: Detailed View requested
constexpr ptrdiff_t kLotIdLo = 0x48;      // Lot: id lo / hi (+0x4C)
constexpr ptrdiff_t kWmLodDistance = 0xDC; // WorldManager: Lot LOD distance

std::mutex g_ctrl;
std::atomic<CloudedFn> g_clouded{nullptr};
std::atomic<CloudedFn> g_request{nullptr};
std::atomic<bool> g_on{false};
ULONGLONG g_nextResolve = 0;  // guarded by g_ctrl
bool g_failed = false;        // the chain refused once: not retried

std::atomic<uint32_t> c_skipped{0};
std::atomic<uint32_t> c_requested{0};

float __fastcall Hook(void* wm, void* edx, void* point, const uint8_t* lot, float* raw) {
    const auto next = reinterpret_cast<MetricFn>(CallChain::Next(CallChain::Site::LotMetric, CallChain::Layer::CloudedLotSkip));
    const float value = next(wm, edx, point, lot, raw);
    const CloudedFn clouded = g_clouded.load(std::memory_order_acquire);
    if (!lot || !clouded || !g_on.load(std::memory_order_relaxed)) return value;
    uint32_t lo, hi;
    std::memcpy(&lo, lot + kLotIdLo, 4);
    std::memcpy(&hi, lot + kLotIdLo + 4, 4);
    if (!LotCloudedSkip::ShouldSkip(lot[kLotDetailed] != 0, clouded(static_cast<unsigned __int64>(hi) << 32 | lo))) return value;
    c_skipped.fetch_add(1, std::memory_order_relaxed);
    const CloudedFn request = g_request.load(std::memory_order_acquire);
    if (request && raw && wm) {
        float lod;
        std::memcpy(&lod, static_cast<const uint8_t*>(wm) + kWmLodDistance, 4);
        if (LotCloudedSkip::ShouldRequest(*raw, lod) && request(static_cast<unsigned __int64>(hi) << 32 | lo) == 1)
            c_requested.fetch_add(1, std::memory_order_relaxed);
    }
    if (raw) *raw = kFar;
    return kFar;
}

// The module's exports, or false (absent, or an older module without them)
bool Resolve() {
    const HMODULE m = GetModuleHandleW(L"ts3native.asi");
    if (!m) return false;
    const auto version = reinterpret_cast<VersionFn>(GetProcAddress(m, "ts3native_lot_query_version"));
    const auto clouded = reinterpret_cast<CloudedFn>(GetProcAddress(m, "ts3native_lot_clouded"));
    if (!version || !clouded || version() < 1) return false;
    g_request.store(reinterpret_cast<CloudedFn>(GetProcAddress(m, "ts3native_lot_pagein_request")), std::memory_order_release);
    g_clouded.store(clouded, std::memory_order_release);
    return true;
}

} // namespace

namespace LotCloudedSkip {

void Sync(bool lotDetailActive) {
    if (lotDetailActive == g_on.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_ctrl);
    if (!lotDetailActive) {
        g_on.store(false, std::memory_order_release); // the hook passes through from now on
        if (!CallChain::Remove(CallChain::Site::LotMetric, CallChain::Layer::CloudedLotSkip))
            LOG_ERROR("[LotCloudedSkip] The lot metric call could not be put back; the layer stays and passes every call through");
        LOG_INFO(std::format("[LotCloudedSkip] Off ({} clouded lots kept as impostors, {} page-ins requested)", c_skipped.load(), c_requested.load()));
        return;
    }
    if (g_failed) return;
    const ULONGLONG now = GetTickCount64();
    if (now < g_nextResolve) return;
    g_nextResolve = now + 1000; // the module may load after Apex: retry once a second while a lot detail part runs
    if (!g_clouded.load(std::memory_order_acquire) && !Resolve()) return;
    std::string missing;
    if (!GameAddr::GroupAvailable("LotCloudedSkip", &missing)) {
        g_failed = true;
        LOG_INFO("[LotCloudedSkip] Not available: " + GameAddr::NotAvailable(missing));
        return;
    }
    g_on.store(true, std::memory_order_release); // before the CALL can reach the hook
    std::string chainError;
    if (!CallChain::Install(CallChain::Site::LotMetric, CallChain::Layer::CloudedLotSkip, reinterpret_cast<void*>(&Hook), &chainError)) {
        g_on.store(false, std::memory_order_release);
        g_failed = true;
        LOG_WARNING("[LotCloudedSkip] The lot metric call: " + chainError);
        return;
    }
    LOG_INFO(std::format("[LotCloudedSkip] On: lots ts3native reports clouded keep their impostor until paged in{}",
                         g_request.load() ? "; skipped lots inside the detail distance request a page-in" : ""));
}

bool Running() { return g_on.load(std::memory_order_acquire); }

std::string StatusText() {
    if (!Running()) return "Off";
    return std::format("On: {} clouded lots kept as impostors, {} page-ins requested", c_skipped.load(), c_requested.load());
}

} // namespace LotCloudedSkip
