// Performance features (docs/features/performance.md): all 12 have individual controls on the Performance page and are
// enabled by default when no saved value exists. Overview exposes one group switch. A user's explicit saved-off choice
// remains respected. Keep descriptions and validation notes in the feature headers and docs; none is labeled Experimental.
//
// Part of Apex Radiance. Credits: @loinyx

#include "patch_base.h"
#include "apex_version.h"
#include "build_flavor.h"
#include "performance.h"
#include "resource_cache.h"
#include "lot_lighting_motion.h"
#include "lot_lod_streaming.h"
#include "lot_detail_range.h"
#include "lot_visibility_override.h"
#include "lot_clouded_skip.h"
#include "fast_dxt.h"
#include "fast_refpack.h"
#include "fast_cas.h"
#include "compositor_readback.h"
#include "pick_readback.h"
#include "deadline_slicing.h"
#include "fast_crc.h"
#include "fast_memory.h"
#include "memory_guard.h"
#include "unseen_draws.h"
#include "window_repaint.h"
#include "script_math.h"
#include "scene_budget.h"
#include "object_index.h"
#include "object_id_map.h"
#include "render_object_map.h"
#include "room_light_queue.h"
#include "string_table_index.h"
#include "room_solve_share.h"
#include "atrium_hold.h"
#include <algorithm>
#include <atomic>
#include <format>

namespace {

class ResourceLookupCachePatch : public ApexPatch {
  public:
    ResourceLookupCachePatch() : ApexPatch(Performance::kResourceCacheName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!ResourceCache::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        ResourceCache::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the rows
    void RenderDeveloperUI() override { ResourceCache::RenderDeveloperUI(); }
};

// "Remember missing files": an extension of the lookup cache (idle while the cache is off)
class ResourceLookupMissesPatch : public ApexPatch {
  public:
    ResourceLookupMissesPatch() : ApexPatch(Performance::kLookupMissesName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!ResourceCache::StartMisses(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        ResourceCache::StopMisses();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {}   // the Performance card draws the row
    void RenderDeveloperUI() override {} // the lookup cache's developer lines include it
};

class FileListCachePatch : public ApexPatch {
  public:
    FileListCachePatch() : ApexPatch(Performance::kFileListName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!ResourceCache::StartKeyLists(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        ResourceCache::StopKeyLists();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {}   // the Performance card draws the row
    void RenderDeveloperUI() override {} // the lookup cache's developer lines include it
};

class WallShadingWhileMovingPatch : public ApexPatch {
  public:
    WallShadingWhileMovingPatch() : ApexPatch(Performance::kWallShadingName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!LotLightingMotion::StartWallAo(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        LotLightingMotion::StopWallAo(); // the gate layer passes every call through from now on
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { LotLightingMotion::RenderWallAoDeveloperUI(); }
};

// The pick update's hook itself is always installed (apex_main.cpp, after the features): this only turns its skip on
class PickSkipWhenStillPatch : public ApexPatch {
  public:
    PickSkipWhenStillPatch() : ApexPatch(Performance::kPickSkipName, nullptr) {}

    bool Install() override {
        PickReadback::SetSkipWhenStill(true);
        isEnabled = true;
        lastError.clear();
        return true;
    }

    bool Uninstall() override {
        PickReadback::SetSkipWhenStill(false);
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override {}
};

class DeadlineSlicingPatch : public ApexPatch {
  public:
    DeadlineSlicingPatch() : ApexPatch(Performance::kDeadlineSlicingName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!DeadlineSlicing::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        DeadlineSlicing::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { DeadlineSlicing::RenderDeveloperUI(); }
};

class LotLightingMotionPatch;
std::atomic<LotLightingMotionPatch*> g_lotPatch{nullptr};

class LotLightingMotionPatch : public ApexPatch {
  public:
    LotLightingMotionPatch() : ApexPatch(Performance::kLotLightingName, nullptr) {
        // TOML key: never rename
        RegisterIntSetting(&budgetMs_, "budgetWhileMovingMs", Performance::kLotLightingBudgetDefault, 1, 15, "Lot lighting time while moving (ms)");
        RegisterBoolSetting(&sharedSolveTime_, "sharedSolveTime", true, "Shared room solve time while moving");
        g_lotPatch.store(this);
    }
    ~LotLightingMotionPatch() override { g_lotPatch.store(nullptr); }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        LotLightingMotion::SetBudgetMs(budgetMs_);
        std::string error;
        if (!LotLightingMotion::Start(&error)) return Fail(error);
        isEnabled = true;
        ApplySharedSolveTime();
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        RoomSolveShare::Stop();
        LotLightingMotion::Stop();
        if (LotLightingMotion::Running()) return Fail("Could not put the lot lighting call back (see ApexRadiance_LOG.txt)");
        isEnabled = false;
        lastError.clear();
        return true;
    }

    // The budget is read by the hook on every call: applied at once, nothing to reinstall
    void Update() override {
        pendingReinstall = false;
        LotLightingMotion::SetBudgetMs(budgetMs_);
        if (isEnabled) ApplySharedSolveTime();
    }

    void RenderCustomUI() override {} // the Performance card draws the rows
    void RenderDeveloperUI() override { LotLightingMotion::RenderDeveloperUI(); }

    int BudgetMs() const { return budgetMs_; }
    void SetBudgetMs(int ms) {
        ms = std::clamp(ms, 1, 15);
        if (ms == budgetMs_) return;
        budgetMs_ = ms;
        LotLightingMotion::SetBudgetMs(ms);
        NotifySettingChanged(); // saved (Update clears the reinstall request)
    }

  private:
    // Shared room solve time (features/room_solve_share.h): needs this feature's camera motion, so it runs only inside it
    void ApplySharedSolveTime() {
        if (!sharedSolveTime_) {
            RoomSolveShare::Stop();
            return;
        }
        std::string error;
        if (!RoomSolveShare::Start(&error)) LOG_WARNING("[LotLightingMotion] Shared room solve time left off: " + error);
    }

    int budgetMs_ = Performance::kLotLightingBudgetDefault;
    bool sharedSolveTime_ = true;
};

class LotDetailRangePatch;
std::atomic<LotDetailRangePatch*> g_lotDetailRangePatch{nullptr};

class LotDetailRangePatch : public ApexPatch {
  public:
    LotDetailRangePatch() : ApexPatch(Performance::kLotDetailRangeName, nullptr) {
        RegisterIntSetting(&distance_, "distance", LotDetailRange::kDefaultDistance,
                           LotDetailRange::kMinDistance, LotDetailRange::kMaxDistance,
                           "Lot detail distance");
        g_lotDetailRangePatch.store(this);
    }
    ~LotDetailRangePatch() override { g_lotDetailRangePatch.store(nullptr); }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!LotDetailRange::Start(distance_, &error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        LotDetailRange::Stop();
        isEnabled = false;
        LotCloudedSkip::Sync(LotVisibilityOverride::Running());
        return true;
    }

    void Update() override {
        ApexPatch::Update();
        if (isEnabled) LotDetailRange::Tick();
        LotCloudedSkip::Sync(LotDetailRange::Running() || LotVisibilityOverride::Running());
    }

    int Distance() const { return distance_; }

    void SetDistance(int value) {
        value = std::clamp(value, LotDetailRange::kMinDistance, LotDetailRange::kMaxDistance);
        if (distance_ == value) return;
        distance_ = value;
        NotifySettingChanged();
    }

  private:
    int distance_ = LotDetailRange::kDefaultDistance;
};

class MapViewStreamingBlockerPatch : public ApexPatch {
  public:
    MapViewStreamingBlockerPatch() : ApexPatch(Performance::kMapViewStreamingBlockerName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!LotLodStreaming::StartMapViewBlocker(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        LotLodStreaming::StopMapViewBlocker();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void Update() override {
        pendingReinstall = false;
        LotLodStreaming::TickMapViewBlocker();
    }

    void RenderCustomUI() override {}
    void RenderDeveloperUI() override {}
};

class LotVisibilityOverridePatch : public ApexPatch {
  public:
    LotVisibilityOverridePatch() : ApexPatch(Performance::kLotVisibilityOverrideName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!LotVisibilityOverride::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        LotVisibilityOverride::Stop();
        isEnabled = false;
        lastError.clear();
        LotCloudedSkip::Sync(LotDetailRange::Running());
        return true;
    }

    void Update() override {
        pendingReinstall = false;
        LotVisibilityOverride::Tick();
        LotCloudedSkip::Sync(LotDetailRange::Running() || LotVisibilityOverride::Running());
    }

    void RenderCustomUI() override {}
    void RenderDeveloperUI() override {}
};

class FastTextureCompressionPatch;
std::atomic<FastTextureCompressionPatch*> g_texPatch{nullptr};

class FastTextureCompressionPatch : public ApexPatch {
  public:
    FastTextureCompressionPatch() : ApexPatch(Performance::kFastTextureName, nullptr) {
        // TOML key: never rename
        RegisterBoolSetting(&severalCores_, "useSeveralCores", true, "Use several cores");
        g_texPatch.store(this);
    }
    ~FastTextureCompressionPatch() override { g_texPatch.store(nullptr); }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        FastDxt::SetSeveralCores(severalCores_);
        std::string error;
        if (!FastDxt::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    // "Use several cores" is read by the hook on every image: applied at once, nothing to reinstall
    void Update() override {
        pendingReinstall = false;
        FastDxt::SetSeveralCores(severalCores_);
    }

    bool SeveralCores() const { return severalCores_; }
    void SetSeveralCores(bool on) {
        if (on == severalCores_) return;
        severalCores_ = on;
        FastDxt::SetSeveralCores(on);
        NotifySettingChanged(); // saved (Update clears the reinstall request)
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        const bool restored = FastDxt::Stop(); // off either way: a hook that could not be removed passes every call through
        isEnabled = false;
        lastError = restored ? std::string() : std::string("An encoder entry could not be put back; the game's encoder runs through it (see ApexRadiance_LOG.txt)");
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the rows
    void RenderDeveloperUI() override { FastDxt::RenderDeveloperUI(); }

  private:
    bool severalCores_ = true;
};

class FastCacheCompressionPatch : public ApexPatch {
  public:
    FastCacheCompressionPatch() : ApexPatch(Performance::kFastCacheName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!FastRefPack::Start(&error)) return Fail(error);
        std::string crcError; // the record checksums are a separate part: the compressor works without them
        if (!FastCrc::Start(&crcError)) LOG_WARNING("[FastCrc] Not used: " + crcError);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        FastRefPack::Stop();
        FastCrc::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    // Removes the vtable layer a moment after the feature was turned off (see FastRefPack::Tick); nothing to reinstall
    void Update() override {
        pendingReinstall = false;
        FastRefPack::Tick();
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { FastRefPack::RenderDeveloperUI(); }
};

class FastCasSortPatch : public ApexPatch {
  public:
    FastCasSortPatch() : ApexPatch(Performance::kFastCasName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!FastCas::Start(&error)) return Fail(error);
        // CompositorReadback (features/compositor_readback.h) is not started: in game (05/10) it made textures slower, since each
        // deferred tile ends the compositor queue for the frame (one tile per frame instead of several within the time slice).
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        CompositorReadback::Stop();
        FastCas::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override {
        FastCas::RenderDeveloperUI();
        CompositorReadback::RenderDeveloperUI();
    }
};

class FastMemoryPatch : public ApexPatch {
  public:
    FastMemoryPatch() : ApexPatch(Performance::kFastMemoryName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!FastMemory::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        FastMemory::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { FastMemory::RenderDeveloperUI(); }
};

// A switch whose module has only Start / Stop (the Performance card draws its row)
class SimpleSwitchPatch : public ApexPatch {
  public:
    using StartFn = bool (*)(std::string*);
    using StopFn = void (*)();
    SimpleSwitchPatch(const char* name, StartFn start, StopFn stop) : ApexPatch(name, nullptr), start_(start), stop_(stop) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!start_(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        stop_();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {}

  private:
    StartFn start_;
    StopFn stop_;
};

class WindowRepaintPatch : public SimpleSwitchPatch {
  public:
    WindowRepaintPatch() : SimpleSwitchPatch(Performance::kWindowRepaintName, &WindowRepaint::Start, &WindowRepaint::Stop) {}
};

class UnseenDrawsPatch : public SimpleSwitchPatch {
  public:
    UnseenDrawsPatch() : SimpleSwitchPatch(Performance::kUnseenDrawsName, &UnseenDraws::Start, &UnseenDraws::Stop) {}
};

class ScriptMathPatch : public SimpleSwitchPatch {
  public:
    ScriptMathPatch() : SimpleSwitchPatch(Performance::kScriptMathName, &ScriptMath::Start, &ScriptMath::Stop) {}
};

class StringTableIndexPatch : public SimpleSwitchPatch {
  public:
    StringTableIndexPatch() : SimpleSwitchPatch(Performance::kStringTableIndexName, &StringTableIndex::Start, &StringTableIndex::Stop) {}
};

class MemoryGuardPatch : public ApexPatch {
  public:
    MemoryGuardPatch() : ApexPatch(Performance::kMemoryGuardName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!MemoryGuard::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        MemoryGuard::Stop();
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { MemoryGuard::RenderDeveloperUI(); }
};

class SceneNodeBudgetPatch : public ApexPatch {
  public:
    SceneNodeBudgetPatch() : ApexPatch(Performance::kSceneBudgetName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!SceneBudget::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        SceneBudget::Stop(); // the hook runs the game's drain from then on, even if the CALL could not be put back
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { SceneBudget::RenderDeveloperUI(); }
};

class ObjectLookupIndexPatch : public ApexPatch {
  public:
    ObjectLookupIndexPatch() : ApexPatch(Performance::kObjectIndexName, nullptr) {}

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string error;
        if (!ObjectIndex::Start(&error)) return Fail(error);
        std::string mapError;
        if (!ObjectIdMap::Start(&mapError)) LOG_WARNING("[ObjectIdMap] Not used: " + mapError);
        std::string sceneError;
        if (!RenderObjectMap::Start(&sceneError)) LOG_WARNING("[RenderObjectMap] Not used: " + sceneError);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        RenderObjectMap::Stop();
        ObjectIdMap::Stop();
        ObjectIndex::Stop(); // the layer passes every call to the game from then on, even if the entry could not be put back
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { ObjectIndex::RenderDeveloperUI(); }
};

class RoomLightQueuePatch;
std::atomic<RoomLightQueuePatch*> g_roomQueuePatch{nullptr};

class RoomLightQueuePatch : public ApexPatch {
  public:
    RoomLightQueuePatch() : ApexPatch(Performance::kRoomLightQueueName, nullptr) {
        // TOML key: never rename
        RegisterBoolSetting(&quickPass_, "quickPass", true, "Quick update for lamp switches");
        RegisterBoolSetting(&allAtOnce_, "switchAllAtOnce", true, "Lamp edits all at once");
        // "lightFade" (Smooth light changes indoors, 06/10) was removed: the light changes at once (an old key is ignored)
        g_roomQueuePatch.store(this);
    }
    ~RoomLightQueuePatch() override { g_roomQueuePatch.store(nullptr); }

    // read by the scheduler hook on every call: applied at once, nothing to reinstall
    void Update() override {
        pendingReinstall = false;
        RoomLightQueue::SetQuickPass(quickPass_);
        AtriumHold::SetAllAtOnce(allAtOnce_);
    }
    bool AllAtOnce() const { return allAtOnce_; }
    void SetAllAtOnce(bool on) {
        if (on == allAtOnce_) return;
        allAtOnce_ = on;
        AtriumHold::SetAllAtOnce(on);
        NotifySettingChanged();
    }
    bool QuickPass() const { return quickPass_; }
    void SetQuickPass(bool on) {
        if (on == quickPass_) return;
        quickPass_ = on;
        RoomLightQueue::SetQuickPass(on);
        NotifySettingChanged();
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        RoomLightQueue::SetQuickPass(quickPass_);
        AtriumHold::SetAllAtOnce(allAtOnce_);
        std::string error;
        if (!RoomLightQueue::Start(&error)) return Fail(error);
        isEnabled = true;
        return true;
    }

    bool Uninstall() override {
        if (!isEnabled) return true;
        RoomLightQueue::Stop();
        if (RoomLightQueue::Running()) return Fail("Could not put the room lighting code back (see ApexRadiance_LOG.txt)");
        isEnabled = false;
        lastError.clear();
        return true;
    }

    void RenderCustomUI() override {} // the Performance card draws the row
    void RenderDeveloperUI() override { RoomLightQueue::RenderDeveloperUI(); }

  private:
    bool quickPass_ = true;
    bool allAtOnce_ = true;
};

} // namespace

int Performance::LotLightingBudgetMs() {
    LotLightingMotionPatch* p = g_lotPatch.load();
    return p ? p->BudgetMs() : kLotLightingBudgetDefault;
}

void Performance::SetLotLightingBudgetMs(int ms) {
    if (LotLightingMotionPatch* p = g_lotPatch.load()) p->SetBudgetMs(ms);
}

bool Performance::RoomQuickPass() {
    RoomLightQueuePatch* p = g_roomQueuePatch.load();
    return p ? p->QuickPass() : true;
}

void Performance::SetRoomQuickPass(bool on) {
    if (RoomLightQueuePatch* p = g_roomQueuePatch.load()) p->SetQuickPass(on);
}

bool Performance::RoomAllAtOnce() {
    RoomLightQueuePatch* p = g_roomQueuePatch.load();
    return p ? p->AllAtOnce() : true;
}

void Performance::SetRoomAllAtOnce(bool on) {
    if (RoomLightQueuePatch* p = g_roomQueuePatch.load()) p->SetAllAtOnce(on);
}

bool Performance::FastTextureSeveralCores() {
    FastTextureCompressionPatch* p = g_texPatch.load();
    return p ? p->SeveralCores() : true;
}

void Performance::SetFastTextureSeveralCores(bool on) {
    if (FastTextureCompressionPatch* p = g_texPatch.load()) p->SetSeveralCores(on);
}

std::string Performance::ResourceCacheStatus() { return ResourceCache::StatusText(); }
std::string Performance::LookupMissesStatus() { return ResourceCache::MissesStatusText(); }
std::string Performance::FileListStatus() { return ResourceCache::KeyListStatusText(); }
std::string Performance::LotLightingStatus() { return LotLightingMotion::StatusText(); }
std::string Performance::WallShadingStatus() { return LotLightingMotion::WallAoStatusText(); }
std::string Performance::LotDetailRangeStatus() { return LotDetailRange::StatusText(); }
int Performance::LotDetailDistance() {
    if (LotDetailRangePatch* p = g_lotDetailRangePatch.load()) return p->Distance();
    return LotDetailRange::kDefaultDistance;
}
void Performance::SetLotDetailDistance(int value) {
    if (LotDetailRangePatch* p = g_lotDetailRangePatch.load()) p->SetDistance(value);
}
std::string Performance::MapViewStreamingBlockerStatus() { return LotLodStreaming::MapViewBlockerStatusText(); }
bool Performance::MapViewStreamingBlockerHandledByS3SS() { return LotLodStreaming::MapViewBlockerHandledByS3SS(); }
std::string Performance::LotVisibilityOverrideStatus() { return LotVisibilityOverride::StatusText(); }
bool Performance::LotVisibilityOverrideHandledByS3SS() { return LotVisibilityOverride::HandledByS3SS(); }
bool Performance::LotVisibilityOverrideAlreadyExternal() { return LotVisibilityOverride::AlreadyPatchedExternally(); }
std::string Performance::FastTextureStatus() { return FastDxt::StatusText(); }
std::string Performance::FastCacheStatus() { return FastRefPack::StatusText() + "; " + FastCrc::StatusText(); }
std::string Performance::FastMemoryStatus() { return FastMemory::StatusText(); }
std::string Performance::MemoryGuardStatus() { return MemoryGuard::StatusText(); }
std::string Performance::WindowRepaintStatus() { return WindowRepaint::StatusText(); }
std::string Performance::UnseenDrawsStatus() { return UnseenDraws::StatusText(); }
std::string Performance::ScriptMathStatus() { return ScriptMath::StatusText(); }
std::string Performance::SceneBudgetStatus() { return SceneBudget::StatusText(); }
std::string Performance::ObjectIndexStatus() { return ObjectIndex::StatusText() + "; " + ObjectIdMap::StatusText() + "; " + RenderObjectMap::StatusText(); }
std::string Performance::RoomLightQueueStatus() { return RoomLightQueue::StatusText(); }
std::string Performance::StringTableIndexStatus() { return StringTableIndex::StatusText(); }

APEX_REGISTER_FEATURE(ResourceLookupCachePatch,
                      {.displayName = "Faster Game File Lookups",
                       .description = "Remembers which of the game's packages holds each file the game asks for, so it does not search every package again. Fewer small "
                                      "stutters when objects, textures and lots load. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"ResourceMgr::FindProvider (0x4AFFC0) answers from a table keyed by (manager, resource key); each answer is re-checked with one probe of "
                                            "the package that holds it plus one per package above it that can gain files.",
                                            "Emptied on every package-list change (RegisterDatabase 0x4B2D00 / 0x736A70, SetDatabasePriority 0x4B2EC0) and on the "
                                            "engine's own change notice (0x4B0960). Vtable slots only; the Frame Profiler keeps counting."},
                       .gameCodeGroup = "ResourceCache"});

APEX_REGISTER_FEATURE(ResourceLookupMissesPatch,
                      {.displayName = "Remember Missing Files",
                       .description = "Lets Faster Game File Lookups also remember files that no package has, so the game does not search every package for them again "
                                      "and again. Needs Faster Game File Lookups. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"FindProvider answers of 0 (about a third of all lookups: the resolve 0x7D8110 retries every miss with the group bit flipped) "
                                            "are kept too, re-checked against every package that can gain files; stored only when every read-only package answered "
                                            "from its key set or open index.",
                                            "Write epochs: the write paths of the DPF, DDF and packed stream classes are hooked (vtable slots, plus the DPF direct write "
                                            "0x4A7FC0), so answers whose packages did not change are not re-checked at all; other classes are still probed."},
                       .gameCodeGroup = "ResourceCache"});

APEX_REGISTER_FEATURE(FileListCachePatch,
                      {.displayName = "Faster File Lists",
                       .description = "Remembers which files of a kind each of the game's packages holds, so Create a Sim and Sim loading do not read the list of every "
                                      "package again. Fewer small stutters when Sims change outfits or load. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"ResourceMgr::GetKeyList (0x4B1AE0 / 0x736660, vtable slots) for the key-type filter: each read-only package's matching keys "
                                            "are kept per type and appended in the same package order; every other package is asked each time.",
                                            "Emptied on every package-list change and change notice, like the lookup cache."},
                       .gameCodeGroup = "FileListCache"});

APEX_REGISTER_FEATURE(WallShadingWhileMovingPatch,
                      {.displayName = "Wall Shading While Moving",
                       .description = "While the camera moves, the soft ambient shading of the outdoor walls of newly loaded lots waits until the camera stops (or "
                                      "two seconds), and never more than one wall pass runs per frame, so panning over a neighborhood that is loading stutters "
                                      "less. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The wall ambient-occlusion step (0x68B810, vtable slot 0xFF05B0) shades every outdoor wall of a lot level with no time check. "
                                            "Called from its solver driver (0x688920) with a frame budget, Apex may return the current state instead, which the driver "
                                            "stores unchanged: the engine's own \"try again next frame\".",
                                            "The synchronous level solve (60 s budget) and the tool mode are never touched."},
                       .gameCodeGroup = "WallShadingWhileMoving"});

APEX_REGISTER_FEATURE(PickSkipWhenStillPatch,
                      {.displayName = "Fewer Mouse Picks When Still",
                       .description = "The game checks which object is under the mouse every other frame, even when nothing moves, about 2 ms each under the "
                                      "RTX Remix bridge. While the camera and the mouse stay still, that check waits (at most 0.25 s), and while the camera "
                                      "moves it runs every 4th frame. A click made while the check waits is held for a new check (about 3 frames). Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The pick manager's update (0x6DFEC0, called by Scene::BeginFrame) re-picks at the last cursor position every other "
                                            "frame (camera byte +0x6FD, always 1). That re-pick is skipped while the camera (+0x0C..+0x1B, +0x30..+0x6F), the "
                                            "viewport and the pick modes are as at the last pick and it is under 250 ms old; the last result stays in place.",
                                            "While the camera moves, a new pick (a mouse-move request too) is rendered at most every 4th update. A button, wheel or key "
                                            "event always picks at the next update; a pending read-back is never skipped.",
                                            "A button press made while a pick was skipped and the stored one is over 50 ms old is held in the window procedure; "
                                            "the next update picks, the pick is read back at once, and the held mouse messages go to the game once ResolvePick "
                                            "(0x6E01B0) has stored the new result (at most 200 ms)."}});

APEX_REGISTER_FEATURE(DeadlineSlicingPatch,
                      {.displayName = "Frame Deadline While Moving",
                       .description = "While the camera moves, work that can wait (new objects, lots being built, loaded files being set up) only gets the time "
                                      "left before a 12 ms point in the frame, so it no longer piles up on a frame that is already slow. Nothing is skipped: it "
                                      "runs in the next frames. Needs Spread lot lighting while moving. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The JobManager update (vtable 0x00FD9810 + 0x1C -> 0x00599A10) marks the frame start and, while moving, runs its main-thread "
                                            "jobs (the resource finalize job 0x007297C0) with a 2 ms slice instead of [svc+0xCC] = 5; one job always runs.",
                                            "Spread new objects over frames and the shared lot build time get min(their budget, 12 ms - time since that mark); "
                                            "past it the scene drain does its 8 minimum nodes and a lot waits (at most 6 frames). Their longest-wait rules stay."}});

APEX_REGISTER_FEATURE(LotLightingMotionPatch,
                      {.displayName = "Lot Lighting While Moving",
                       .description = "While the camera moves, lots relight, and lots that just loaded are built, in smaller steps each frame instead of taking up to "
                                      "15 ms (lighting) or 35 ms (building) at once, so panning over busy neighborhoods stutters less. Everything finishes "
                                      "as soon as the camera stops. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The lot lighting update's budget call (0xADB95D -> 0xADB120) goes through Apex: while the camera eye moved in the last 300 ms, "
                                            "the budget is scaled so the current lot gets the chosen ms and every other lot the same fraction of its own.",
                                            "Tool mode (1000 ms) is never changed; nothing is skipped, the room solves resume next frame.",
                                            "A streaming lot's build slice (0xAEA680, 20 ms, 35 for a priority lot) is 6 ms while the camera moves (the load at "
                                            "0xAEA6D8 becomes a call that lowers the budget; the loading screen's 2000 ms is still set after it)."},
                       .gameCodeGroup = "LotLightingMotion"});

APEX_REGISTER_FEATURE(LotDetailRangePatch,
                      {.displayName = "Extended Lot Detail",
                       .description = "Keeps nearby lots in full detail farther away; uses more memory. Validated baseline: distance 300. "
                                      "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = true,
                       .enabledByDefault = false, // Lot Streaming off by default since 2.7.0 (little play-testing on Steam yet)
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"EA 1.69 WorldManager+0xDC is the native Lot LOD distance. Controlled probes validated the squared-distance cutoffs: 200 -> ~40,000 and 300 -> ~90,000.",
                                            "The game's own Max Active Lots option (WorldManager+0xE4) is left alone.",
                                            "Apex captures the original value for each live WorldManager, uses guarded writes, reasserts only a captured game baseline, yields to an unexpected third-party value, and restores it only while it still owns it.",
                                            "The diagnostic metric probe is not used by this production feature."},
                       .gameCodeGroup = "LotLodStreaming"});

APEX_REGISTER_FEATURE(MapViewStreamingBlockerPatch,
                      {.displayName = "Pause Lot Streaming in Map View",
                       .description = "Pauses lot-detail streaming while the neighborhood map is open, then resumes it after the map closes. This avoids doing lot "
                                      "streaming work during the map transition. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = true,
                       .enabledByDefault = false,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"Uses Apex's existing validated Camera_IsMapViewModeEnabled getter and the live WorldManager+0x258 'skip lot streaming' gate.",
                                            "Apex does not detour WorldManager::Update. The skip gate stays set only while map view is open and for a 1000 ms grace period after exit, then its previous value is restored safely.",
                                            "If official Sims3SettingsSetter has LotStreamingOptimizations.mapViewBlocker enabled, Apex makes no writes and reports the setting as handled by Sims3SettingsSetter."},
                       .gameCodeGroup = "LotLodStreaming"});

APEX_REGISTER_FEATURE(LotVisibilityOverridePatch,
                      {.displayName = "Keep Lot Visibility Stable",
                       .description = "When more lots are in range than the game keeps in full detail, a lot already in full detail keeps it until a lot "
                                      "about 1.4 times nearer needs it, so lots switch back and forth less while the camera moves. "
                                      "Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = true,
                       .enabledByDefault = false,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The lot metric 0x00C62D80 is a squared distance from the camera's target point; for a detailed lot it subtracts Active Lot Bias (8.0), under 3 m of distance.",
                                            "Apex replaces that subtraction (8 bytes after the JZ at the resolved site) with a multiplication by 0.5 for detailed lots only, after checking the JZ and the instruction bytes. Only the ranking reads that value; the distance test reads the raw distance.",
                                            "If the JZ is already a JMP (Sims3SettingsSetter's visibility override), Apex writes nothing. Apex restores the subtraction only when it still reads Apex's instruction.",
                                            "If official Sims3SettingsSetter owns LotStreamingOptimizations.visibilityOverride, Apex makes no write."},
                       .gameCodeGroup = "LotVisibilityOverride"});

APEX_REGISTER_FEATURE(FastTextureCompressionPatch,
                      {.displayName = "Faster Texture Compression",
                       .description = "Compresses the textures the game builds while you play (terrain, Sims, lot views, thumbnails) several times faster, with "
                                      "exactly the same result, so those moments stutter less. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The CPU DXT1 / DXT5 encoders (0x6152F0 / 0x6154B0) are replaced at their entries by the same algorithm run on four blocks at "
                                            "once with SSE2: every block gets the same bytes as the game's.",
                                            "Use several cores: textures of 256 x 256 and more are split by rows of blocks over up to 6 worker threads (the calling "
                                            "thread's floating-point state in each); the call still returns the finished texture.",
                                            "The first 16 textures of each session are also encoded by the game and compared; a difference turns the feature off."},
                       .gameCodeGroup = "FastTextureCompression"});

APEX_REGISTER_FEATURE(FastCacheCompressionPatch,
                      {.displayName = "Faster Cache Compression",
                       .description = "Compresses what the game stores in its caches and saves (Sims, objects, terrain) with a much faster compressor in the game's own "
                                      "format, so those moments stutter less. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The RefPack stream write (0x4EC200) is answered through its vtable slot by a bounded hash-chain compressor with reusable "
                                            "memory; same header, window and opcodes, so the game's decoder reads it unchanged.",
                                            "The first 16 streams of each session are decompressed with the game's decoder and compared with the source; a difference "
                                            "turns the feature off.",
                                            "The texture compositor cache's record checksum (CRC-32, 0x4FA4C0) is computed eight bytes per step with tables derived from "
                                            "the game's own table; its first 16 values of each session are compared with the game's."},
                       .gameCodeGroup = "FastCacheCompression"});

APEX_REGISTER_FEATURE(FastCasSortPatch,
                      {.displayName = "Faster Sim Building",
                       .description = "When the game builds a Sim (Create a Sim, and when a Sim changes outfits), it sorts the triangles of hair and other see-through "
                                      "layers with a slow test of every triangle against every point of the mesh. This does the same sort many times faster, with "
                                      "exactly the same result, so those moments stutter less. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The CAS model builder's triangle sort (0x5D1960, \"CAS/ModelBuilder/TriangleSortDataList\") is answered by a rewrite with the "
                                            "same arithmetic: vertex positions computed once, four vertices per SSE instruction, the triangles split over worker threads, "
                                            "and the same stable sort.",
                                            "The first 16 calls of each session also run the game's function and compare the indices; a difference turns the feature off."},
                       .gameCodeGroup = "FastCasSort"});

APEX_REGISTER_FEATURE(FastMemoryPatch,
                      {.displayName = "Faster Memory Handling",
                       .description = "Every part of the game shares one memory manager. When two parts need it at once, the second one used to go to sleep at once "
                                      "and wake up late, and freeing a big block of memory made everyone wait. Now it waits a few microseconds before sleeping, and "
                                      "big blocks are handed back to Windows in the background. Nothing else changes. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The general allocator's critical section (created with a spin count of 10, about 24 ns) gets Windows' default of 2000 "
                                            "(SetCriticalSectionSpinCount; the flag bits are kept).",
                                            "Its release of blocks of 128 KB and more (VirtualFree MEM_RELEASE at 0x4E5306, made while the allocator is locked and "
                                            "whose result it ignores) goes to a queue a helper thread empties at once. Its five VirtualAlloc calls go through Apex too: "
                                            "if one fails while releases are queued, they are released first and the call is made again.",
                                            "The decommit of a core's tail is never deferred. Every call site is checked before it is rewritten and written back when "
                                            "the feature is turned off."},
                       .gameCodeGroup = "FastMemory"});

APEX_REGISTER_FEATURE(MemoryGuardPatch,
                      {.displayName = "Room to Save",
                       .description = "The game is 32-bit: in a long session the save can fail (Error 12) for lack of one large free block of memory, even with "
                                      "plenty free in total. This keeps a reserve of free address space that is handed back right before every save, and when "
                                      "memory gets tight it empties the game's cache of files it is not using. Nothing you see changes. Part of " APEX_PRODUCT_NAME
                                      ". Credits: @loinyx",
                       .category = "Performance",
                        .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"A 128 MB reserve of address space (MEM_RESERVE only, top-down) is released right before the world save (its call at "
                                            "0x00AAC320, whose failure is Error 12) and when the largest free block falls under 160 MB; taken again once a "
                                            "free block of 640 MB is back.",
                                            "Right before the world save, and when the largest free block falls under 320 MB (at most once a minute), the game's "
                                            "own shrink of its two resource caches (0x00733E70) runs on the thread of their per-frame update: idle entries only.",
                                            "Every call site is checked before it is rewritten and written back when the feature is turned off."},
                       .gameCodeGroup = "MemoryGuard"});

APEX_REGISTER_FEATURE(WindowRepaintPatch,
                      {.displayName = "Lighter Window Updates",
                       .description = "Every frame the game asked Windows to repaint its own window, although the picture comes from the graphics card: "
                                      "a repaint message went through every window handler each frame for nothing. Now Windows repaints it only when it "
                                      "needs to (when the window is uncovered or resized). Nothing you see changes. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                        .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The window message pump (0x00410890) calls InvalidateRect(hwnd, 0, 0) before every pump; the short jump over that "
                                            "call (0x004108AE) is made unconditional. The game's paint handler and its unused paint event 0x1EE100A run only "
                                            "for the paints Windows sends by itself."},
                       .gameCodeGroup = "WindowRepaint"});

APEX_REGISTER_FEATURE(UnseenDrawsPatch,
                      {.displayName = "Skip What's Out of View",
                       .description = "The game drew the shadows of everything around the camera, even of what stands behind it, and drew the world a second time for the "
                                      "water's reflection with no water in view. Now it draws only what can show in the picture. Nothing you see changes. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The frame function (0x006F3F90) calls the sun's shadow pass (0x006EC0C0) and the water's reflection pass (0x006F1390); both calls are "
                                            "retargeted (framework/call_chain.h).",
                                            "For the length of the shadow pass the sun's two lists (objects, trees) are copies without the things whose ball, carried along the "
                                            "light, stays outside the camera's view; kept too is what the reflection's own camera needs and what stands between a window and the "
                                            "sun (Window Sunlight).",
                                            "The reflection pass is left out while the frame's list holds no pool and no wet cell of the sea in view. Frames with a mirror and "
                                            "thumbnails are drawn whole."},
                       .gameCodeGroup = "UnseenDraws"});

APEX_REGISTER_FEATURE(ScriptMathPatch,
                      {.displayName = "Faster Scripts",
                       .description = "The game's scripts do two common things with extra work: every comparison of two decimal numbers first called a "
                                      "separate library to check each number, and every look-up of a type's information went through a lock and a search. "
                                      "The check is now done right where the comparison is, and type information already found is remembered, with the same "
                                      "results, so scripts (Sim decisions, routing, timers) do less work. Nothing you see changes. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                        .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM | VERSION_EA,
                       .technicalDetails = {"The Mono interpreter's 25 floating-point compare and branch handlers (0x00E54D1B..0x00E58304 on Steam) called "
                                            "msvcr80!_isnan through ebx for both operands; each test becomes fucomip st0, st0 + jnp in place (eax 0 / 1 and "
                                            "ebx as before). Found by pattern in .text (any build); written with every other thread suspended outside the "
                                            "changed bytes, and the instructions after the old call's return address are kept.",
                                            "mono_type_get_object (0x00EA8A00) is answered from a lock-free (domain, type) cache filled only with answers "
                                            "of its type_hash (insert-only, freed with the domain), cleared by mono_domain_free (0x00E75340); answers equal "
                                            "to the class's reflection_info (TypeBuilder) are not stored; the first 256 answers are checked against the game."}});

APEX_REGISTER_FEATURE(StringTableIndexPatch,
                      {.displayName = "Faster Text Lookups",
                       .description = "Every name and text the game shows (pie menus, tooltips, catalog names) is looked up in each of its string tables in "
                                      "turn, one table per package with text, so thousands of custom content packages make every lookup slower. This keeps one "
                                      "index of the tables already loaded and goes straight to the table that answers, with the same text. Part of " APEX_PRODUCT_NAME
                                      ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = true,
                       .enabledByDefault = false,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"GetString (0x0059C5B0) walks the string table list (service + 0x48) and probes each table until one has the key with a "
                                            "non-empty text. Its walk (0x0059C5C2) starts at the node an index names: the winning table, the list end (no table has "
                                            "the key) or, without an answer, the first node; the game's probe, formatting and string are unchanged.",
                                            "The index (key -> node, 12 bytes a slot, at most 32 MB) is built from the loaded tables in steps of 2 ms; the list's clear "
                                            "(0x0059AF00), table load (0x0059B190) and rebuild (0x0059BDE0) are wrapped and make it stale. The first 256 answers of each "
                                            "build and 1 in 64 later ones are compared with the walk; a difference turns it off for the session.",
                                            "Stands down when another mod changed GetString or when CCStringMerge_Strings.package is in Mods\\Packages."},
                       .gameCodeGroup = "StringTableIndex"});

APEX_REGISTER_FEATURE(SceneNodeBudgetPatch,
                      {.displayName = "Spread New Objects Over Frames",
                       .description = "While the camera moves, objects that just loaded or moved are placed in the scene a few hundred per frame instead of all "
                                      "at once, so panning over a lot that streams in stutters less. An object may appear a frame or two later; everything is "
                                      "placed at once as soon as the camera stops. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"Scene::BeginFrame's call of the pending-node drain (0x6EBC49 -> 0x6E4130) goes through Apex: while the camera eye moved in "
                                            "the last 300 ms, an exact copy of the game's loop stops after 512 nodes or 2 ms; the rest stays queued in the game's own "
                                            "list and goes first next frame.",
                                            "Camera still, or a node waited 1.5 s: the game's own drain runs (from 500 ms on the budget grows every frame). The other five callers of the drain are untouched.",
                                            "Every node left queued is recorded: the node destructor (0x6FD930) unlinks a recorded node that is still queued, AddNode "
                                            "(0x6E6480) unlinks one before queueing it again, and the scene teardown (0x6E4DE0) forgets its records, so a node "
                                            "held for later can never be freed or queued twice while linked."},
                       .gameCodeGroup = "SceneNodeBudget"});

APEX_REGISTER_FEATURE(ObjectLookupIndexPatch,
                      {.displayName = "Faster Object Lookups",
                       .description = "Remembers where the game found each lot when it looks one up by its ID, instead of searching the whole world every time, "
                                      "and keeps a quick index of every object by its ID next to the game's own list. Fewer stutters when lot lights update "
                                      "and less work for the game's scripts. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The lookup by ID (0xC62D40, a depth-first walk of the world's object tree) answers from a table of the paths the game's walk "
                                            "found; every answer re-reads its path in the live tree (indices, classes, the ID) and walks again on any difference.",
                                            "The first 64 answers of each session and then 1 in 64 are checked against the game's walk; a difference turns the feature "
                                            "off.",
                                            "The object service's map by ID (find 0x939100, 1033 chained buckets) answers from an open-addressing index kept by its only "
                                            "insert (0x939170) and erase (0x938D00) under an SRW lock; answers are used only while the index's count equals the map's, "
                                            "and the first 256 are checked against the game's walk."},
                       .gameCodeGroup = "ObjectIndex"});

APEX_REGISTER_FEATURE(RoomLightQueuePatch,
                      {.displayName = "Faster Room Lighting",
                       .description = "Rooms light up much sooner when you enter a lot, change floors or switch lamps: the lot you are on and the floor you look at "
                                      "go first, rooms reach their final look in fewer steps, and several small rooms are lit per frame. Part of " APEX_PRODUCT_NAME ". "
                                      "Credits: @loinyx",
                       .category = "Performance",
                       .experimental = false,
                       .enabledByDefault = true,
                       .supportedVersions = VERSION_STEAM,
                       .technicalDetails = {"The game relights rooms one at a time for the whole world, one per frame at most: the priority of each room (CALL 0x6A81DF "
                                            "-> 0x69E770) is raised for the priority lot on and below the camera's story; a finished class-0 solve steps straight to "
                                            "the target class (0x69EAA2); an invalidated room keeps its class (0x69EF58, 0x69F1C5).",
                                            "After the scheduler (jmp 0x6C5E39 -> 0x6C5C20), rooms of the priority lot are solved at once and the next one picked, within "
                                            "4 ms per frame (1 ms while the camera moves), on the render thread only.",
                                            "An object removal from a level's five light maps (0x6C7610, run for twelve levels per removal) returns at once when "
                                            "the five maps are empty (nothing to find)."},
                       .gameCodeGroup = "RoomLightQueue"});
