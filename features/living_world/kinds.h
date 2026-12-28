// What the game's shaders draw: known from the shaders themselves
#pragma once
static std::unordered_map<void*, int> g_kind; // vertex shader: 1 leaf, 2 branch or frond, 3 other
static std::set<void*> g_terrain;             // vertex shaders of the ground: heights are stored as z/256+w-128
static bool g_impShader;                      // the one bound draws the simple block of a lot far off
static uint32_t HashB(const void* p, size_t n) {
    uint32_t h = 2166136261u;
    const BYTE* b = (const BYTE*)p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
static bool PlantLights(const std::vector<uint32_t>& t) { // reads the per-plant light directions c27..c29[a0]
    std::vector<LeafPatch::Ins> v;
    if (!LeafPatch::Parse(t, v)) return false;
    for (auto& x : v)
        if (x.op != 81 && x.op != 31)
            for (uint32_t k = 2; k <= x.len; k++) {
                uint32_t s = t[x.at + k];
                if (LeafPatch::Type(s) == 2 && (s & 0x2000) && LeafPatch::Num(s) >= 27 && LeafPatch::Num(s) <= 28) return true;
                if (s & 0x2000) k++;
            }
    return false;
}
static bool TerrainCode(const DWORD* f) {
    bool a = false, b = false;
    for (size_t n = 1; n < 65536 && (f[n] & 0xFFFF) != 0xFFFF;) {
        const DWORD o = f[n] & 0xFFFF, l = o == 0xFFFE ? (f[n] >> 16) & 0x7FFF : (f[n] >> 24) & 15;
        if (o == 81)
            for (DWORD k = 2; k <= l; k++) {
                a |= f[n + k] == 0x3B800000;
                b |= f[n + k] == 0xC3000000;
            }
        n += 1 + l;
    }
    return a && b;
}
