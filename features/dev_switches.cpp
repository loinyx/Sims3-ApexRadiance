// Switches of the numbered development builds (see dev_switches.h). Credits: @loinyx
#include "dev_switches.h"
#include "apex_config.h"
#include "apex_log.h"
#include <toml++/toml.hpp>
#include <algorithm>
#include <format>

namespace DevSwitches {

void Load() {
    if constexpr (!kCompiled) return;
    toml::table root;
    const toml::table* t = nullptr;
    if (ApexConfig::ReadRoot(root)) t = root["dev_build"].as_table();
    const auto get = [&](const char* key) { return t ? (*t)[key].value_or(true) : true; };
    memoryOwners.store(get("memory_owners"));
    releaseDebugBuffers.store(get("release_debug_buffers"));
    leftLotRelease.store(get("left_lot_release"));
    roomSolveCauses.store(get("room_solve_causes"));
    restartSettle.store(t ? (*t)["restart_settle"].value_or(false) : false); // off unless set: measured in game without effect
    lampEditLotOnly.store(get("lamp_edit_lot_only"));
    activeLotHold.store(get("active_lot_hold"));
    LOG_INFO(std::format("[DevBuild] Room solve switches: room_solve_causes {}, restart_settle {}, lamp_edit_lot_only {}, active_lot_hold {}", roomSolveCauses.load() ? "on" : "off",
                         restartSettle.load() ? "on" : "off", lampEditLotOnly.load() ? "on" : "off", activeLotHold.load() ? "on" : "off"));
    LOG_INFO(std::format("[DevBuild] Memory switches: memory_owners {}, release_debug_buffers {}, left_lot_release {}", memoryOwners.load() ? "on" : "off", releaseDebugBuffers.load() ? "on" : "off", leftLotRelease.load() ? "on" : "off"));
    const auto offUnlessSet = [&](const char* key) { return t ? (*t)[key].value_or(false) : false; }; // not shipped: unmeasured in Apex
    monoCoresBottom.store(offUnlessSet("mono_cores_bottom"));
    bigBlockReuse.store(offUnlessSet("big_block_reuse"));
    streamArena.store(offUnlessSet("stream_arena"));
    streamArenaGrow.store(offUnlessSet("stream_arena_grow"));
    streamArenaScratch.store(offUnlessSet("stream_arena_scratch"));
    streamArenaPackage.store(offUnlessSet("stream_arena_package"));
    streamArenaAssemble.store(offUnlessSet("stream_arena_assemble"));
    streamArenaVerify.store(std::clamp(t ? (*t)["stream_arena_verify"].value_or(0) : 0, 0, 2));
    LOG_INFO(std::format("[DevBuild] Address-space switches: mono_cores_bottom {}, big_block_reuse {}, stream_arena {} (grow {}, scratch {}, package {}, assemble {}, verify {})",
                         monoCoresBottom.load() ? "on" : "off", bigBlockReuse.load() ? "on" : "off", streamArena.load() ? "on" : "off",
                         streamArenaGrow.load() ? "on" : "off", streamArenaScratch.load() ? "on" : "off", streamArenaPackage.load() ? "on" : "off",
                         streamArenaAssemble.load() ? "on" : "off", streamArenaVerify.load()));
    drawLightCache.store(offUnlessSet("draw_light_cache"));
    lazyShaderRestore.store(offUnlessSet("lazy_shader_restore"));
    drawLightCacheCheck.store(offUnlessSet("draw_light_cache_check"));
    lampShadowProbe.store(offUnlessSet("lamp_shadow_probe"));
    LOG_INFO(std::format("[DevBuild] lamp_shadow_probe {}", lampShadowProbe.load() ? "on" : "off"));
    LOG_INFO(std::format("[DevBuild] Per-draw light switches: draw_light_cache {}, lazy_shader_restore {}, draw_light_cache_check {}", drawLightCache.load() ? "on" : "off",
                         lazyShaderRestore.load() ? "on" : "off", drawLightCacheCheck.load() ? "on" : "off"));
    measurements.store(get("measurements"));
    drawReadsNoWait.store(get("draw_reads_nowait"));
    occlusionRelight.store(get("occlusion_relight"));
    roomDrainBudget.store(get("room_drain_budget"));
    allocatorTrim.store(get("allocator_trim"));
    allocatorTopDown.store(get("allocator_top_down"));
    foliageVertexLamps.store(get("foliage_vertex_lamps"));
    canopyGroundShadow.store(get("canopy_ground_shadow"));
    autoLightPriority.store(get("auto_light_priority"));
    lampVisibilityMemo.store(get("lamp_visibility_memo"));
    daylightLog.store(get("daylight_log"));
    indoorLampWalls.store(get("indoor_lamp_walls"));
    archAmbient.store(get("arch_ambient"));
    basisWallFilter.store(get("basis_wall_filter"));
    hardWallTops.store(get("hard_wall_tops"));
    stairHeightLight.store(get("stair_height_light"));
    steadyIndoorLight.store(get("steady_indoor_light"));
    innerNormSettle.store(get("inner_norm_settle"));
    softOpeningEdges.store(get("soft_opening_edges"));
    stairRoomFill.store(get("stair_room_fill"));
    openingBounce.store(get("opening_bounce"));
    stairFloorTone.store(get("stair_floor_tone"));
    stairStoryBlend.store(get("stair_story_blend"));
    noOpeningBand.store(get("no_opening_band"));
    stairwellBounce.store(get("stairwell_bounce"));
    borrowedLightAdapt.store(get("borrowed_light_adapt"));
    softSlabEdges.store(get("soft_slab_edges"));
    roomFill.store(get("room_fill"));
    lotBuildShare.store(get("lot_build_share"));
    openRoomsAbove.store(get("open_rooms_above"));
    crossRoomShadows.store(get("cross_room_shadows"));
    toneSoft.store(get("tone_soft"));
    glassShare.store(get("glass_share"));
    roomBounce.store(get("room_bounce"));
    sunLampLevel.store(get("sun_lamp_level"));
    chairArmCaps.store(get("chair_arm_caps"));
    sphereCutFade.store(get("sphere_cut_fade"));
    liveObjectTables.store(get("live_object_tables"));
    basisLampLaw.store(get("basis_lamp_law"));
    LOG_INFO(std::format("[DevBuild] basis_lamp_law {}", basisLampLaw.load() ? "on" : "off"));
    twilightHandover.store(get("twilight_handover"));
    LOG_INFO(std::format("[DevBuild] twilight_handover {}", twilightHandover.load() ? "on" : "off"));
    const auto on = [](const std::atomic<bool>& b) { return b.load() ? "on" : "off"; };
    LOG_INFO(std::format("[DevBuild] Switches ([dev_build] in ApexRadiance.toml): measurements {}, draw_reads_nowait {}, occlusion_relight {}, "
                         "room_drain_budget {}, allocator_trim {}, allocator_top_down {}, foliage_vertex_lamps {}, canopy_ground_shadow {}, auto_light_priority {}, lamp_visibility_memo {}, daylight_log {}, indoor_lamp_walls {}, arch_ambient {}, basis_wall_filter {}, hard_wall_tops {}, stair_height_light {}, steady_indoor_light {}, inner_norm_settle {}, soft_opening_edges {}, stair_room_fill {}, opening_bounce {}, stair_floor_tone {}, stair_story_blend {}, no_opening_band {}, stairwell_bounce {}, borrowed_light_adapt {}, soft_slab_edges {}, room_fill {}, lot_build_share {}, open_rooms_above {}, cross_room_shadows {}, tone_soft {}, glass_share {}, room_bounce {}, sun_lamp_level {}, chair_arm_caps {}, sphere_cut_fade {}, live_object_tables {}",
                         on(measurements), on(drawReadsNoWait), on(occlusionRelight), on(roomDrainBudget), on(allocatorTrim), on(allocatorTopDown), on(foliageVertexLamps), on(canopyGroundShadow), on(autoLightPriority), on(lampVisibilityMemo), on(daylightLog), on(indoorLampWalls), on(archAmbient), on(basisWallFilter), on(hardWallTops), on(stairHeightLight), on(steadyIndoorLight), on(innerNormSettle), on(softOpeningEdges), on(stairRoomFill), on(openingBounce), on(stairFloorTone), on(stairStoryBlend), on(noOpeningBand), on(stairwellBounce), on(borrowedLightAdapt), on(softSlabEdges), on(roomFill), on(lotBuildShare), on(openRoomsAbove), on(crossRoomShadows), on(toneSoft), on(glassShare), on(roomBounce), on(sunLampLevel), on(chairArmCaps), on(sphereCutFade), on(liveObjectTables)));
}

} // namespace DevSwitches
