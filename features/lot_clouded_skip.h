#pragma once
// Skip lots that another module keeps unloaded ("clouded"), while Extended lot detail or Keep lot visibility stable is on.
//
// A clouding module (Sims 3 Modernization's ts3native.asi) can leave a lot's objects unloaded until it pages them in. At
// a longer Lot LOD distance the game may give such a lot Detailed View before the page-in: the impostor goes and an empty
// lot shows until the objects arrive. This layer sits on the only CALL of the lot metric (0x00C6C5D7 in the lot scoring
// 0x00C6C290 -> 0x00C62D80, framework/call_chain.h) and, for a lot not yet detailed that the module reports clouded,
// returns a metric past any distance (raw and ranked), so the game leaves its impostor. A lot already detailed keeps the
// game's answer. Optionally it asks the module to page in a skipped lot that is inside the detail distance.
//
// The module's C exports are resolved with GetProcAddress (module ts3native.asi):
//   int  ts3native_lot_query_version(void)               must be >= 1
//   int  ts3native_lot_clouded(unsigned __int64 lotId)   1 clouded, 0 not, -1 unknown (any thread)
//   int  ts3native_lot_pagein_request(unsigned __int64)  queues a page-in through the module's own gates (any thread)
// Without the module or with an older one nothing is installed: the game's own metric, no cost.
#include <cstdint>
#include <string>

namespace LotCloudedSkip {

// Called from the lot detail parts (every frame and after they stop): installs the layer while one of them runs and the
// module answers, removes it otherwise. Cheap when nothing changes.
void Sync(bool lotDetailActive);
bool Running();
std::string StatusText();

// The decision, pure (tools/lot_streaming_test): skip when the lot is not detailed and the module says clouded (1)
inline bool ShouldSkip(bool detailed, int clouded) { return !detailed && clouded == 1; }
// Ask for a page-in only for a skipped lot inside the detail distance (raw metric and distance are squared metres)
inline bool ShouldRequest(float raw, float lodDistance) { return lodDistance > 0.0f && raw < lodDistance * lodDistance; }

} // namespace LotCloudedSkip
