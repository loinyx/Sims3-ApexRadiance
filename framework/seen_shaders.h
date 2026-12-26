#pragma once
// The shader copies Apex has made on this PC, kept as hashes in Apex Radiance\ApexRadiance_SeenShaders.bin. The driver has
// a copy of an earlier session compiled (its cache on disk, or the bridge's warm-up list). One it never saw takes it 50 to
// 150 ms, and the first draw with it stops the frame for as long. Render thread only.
#include "apex_paths.h"
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unordered_set>
#include <vector>

namespace SeenShaders {

inline constexpr size_t kMost = 65536; // past this many the list starts again

inline uint64_t HashOf(const std::vector<DWORD>& code) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (const DWORD t : code) h = (h ^ t) * 0x100000001B3ull, h ^= h >> 32;
    return h;
}

struct List {
    std::filesystem::path path;
    std::unordered_set<uint64_t> seen;

    explicit List(std::filesystem::path file) : path(std::move(file)) {
        std::ifstream in(path, std::ios::binary);
        for (uint64_t h = 0; seen.size() < kMost && in.read(reinterpret_cast<char*>(&h), sizeof(h));) seen.insert(h);
        if (seen.size() < kMost) return;
        seen.clear();
        std::ofstream(path, std::ios::binary | std::ios::trunc);
    }
    // Was this code made before? From now on it was. A list that cannot be written is one for this session.
    bool Before(const std::vector<DWORD>& code) {
        const uint64_t h = HashOf(code);
        if (!seen.insert(h).second) return true;
        std::ofstream(path, std::ios::binary | std::ios::app).write(reinterpret_cast<const char*>(&h), sizeof(h));
        return false;
    }
};

inline bool Before(const std::vector<DWORD>& code) {
    static List list([] {
        std::filesystem::path file;
        if (ApexPaths::EnsureApexDirectory()) file = std::filesystem::path(ApexPaths::ApexDirectory()) / L"ApexRadiance_SeenShaders.bin";
        return file;
    }());
    return list.Before(code);
}

} // namespace SeenShaders
