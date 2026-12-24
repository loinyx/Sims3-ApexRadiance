#pragma once
// The sea's mesh is some 70 patches of 256 m, and the game makes every one again that a rectangle of whole metres touches (0x00C0B550), all in one frame: 0.25 s for
// the whole sea. Sky & Light asks for one patch a frame instead, the ones by the camera first (features/sky_light.cpp, RebuildSea)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace SeaPatches {

struct Patch {
    uintptr_t at = 0;
    float minX = 0, minZ = 0, maxX = 0, maxZ = 0; // +0x220 .. +0x22C
    bool ok() const { return std::isfinite(minX + minZ + maxX + maxZ) && maxX > minX && maxZ > minZ && std::max({std::fabs(minX), std::fabs(minZ), std::fabs(maxX), std::fabs(maxZ)}) < 1.0e8f; }
};
// The game's own test: the patches a rectangle {min x, min z, max x, max z} makes again
inline bool Touched(const Patch& p, const int r[4]) {
    return p.maxX >= static_cast<float>(r[0]) && static_cast<float>(r[2]) + 1.0f >= p.minX && p.maxZ >= static_cast<float>(r[1]) && static_cast<float>(r[3]) + 1.0f >= p.minZ;
}
// The next one to make again, and what else goes with it: out of `left` (the nearest is the last). False: none left
inline bool Next(std::vector<Patch>& left, int r[4]) {
    if (left.empty()) return false;
    const Patch& p = left.back();
    r[0] = r[2] = static_cast<int>(std::floor(0.5f * (p.minX + p.maxX))), r[1] = r[3] = static_cast<int>(std::floor(0.5f * (p.minZ + p.maxZ)));
    const uintptr_t at = p.at;
    std::erase_if(left, [&](const Patch& q) { return q.at == at || Touched(q, r); });
    return true;
}
// Nearest to a place last
inline void Order(std::vector<Patch>& patches, float x, float z) {
    const auto away = [&](const Patch& p) {
        const float dx = std::max({p.minX - x, x - p.maxX, 0.0f}), dz = std::max({p.minZ - z, z - p.maxZ, 0.0f});
        return dx * dx + dz * dz;
    };
    std::stable_sort(patches.begin(), patches.end(), [&](const Patch& a, const Patch& b) { return away(a) > away(b); });
}

} // namespace SeaPatches
