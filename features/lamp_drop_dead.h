#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace PhysLampPick {
// The lamps whose light `live` rejects (destroyed: its address may be freed) leave the snapshot at once, without CarryMissing's
// grace; returns them
template <class Lamp, class Live>
inline std::vector<uintptr_t> DropDead(std::vector<Lamp>& lamps, Live live) {
    std::vector<uintptr_t> dead;
    std::erase_if(lamps, [&](const Lamp& l) {
        if (live(l.light)) return false;
        dead.push_back(l.light);
        return true;
    });
    return dead;
}
} // namespace PhysLampPick
