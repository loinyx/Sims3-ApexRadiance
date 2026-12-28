#pragma once
// Import a lighting mod (.package) into a sky style (docs/features/sky-and-light.md "Import a lighting mod"): a port of
// tools/sky_light/look_convert.py line for line (curves, weather values, SkyCommon, LightingCommon, Sea and Pond), with
// lamps_gen.py's LITE checks and look_pictures.py's sun pictures. The package is untrusted data: it is only read, bounded,
// and never executed. No game code here: tools/sky_light_test builds this file.
#include "sky_style.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace SkyLight::Import {

inline constexpr uint32_t kIniType = 0x1F886EAD, kTexType = 0x00B2D882, kLiteType = 0x03B4C61D;
inline constexpr uint64_t kMaxPackageBytes = 512ull << 20;

// The name hash the sky loaders ask for: FNV-1 64 of the lower-case name (multiply, then xor), as look_convert.fnv64
uint64_t NameHash(std::string_view name);

enum class Error { None, NotPackage, Unreadable, NoSky };
struct Result {
    Error error = Error::None;
    StyleFile style;                 // name = the file name without .package; origin package; [source]; leftOut ids
    std::string weatherSource[5];    // per weather: texture+WorldEnvtIni, texture-leftover+sky-ini, sky-ini or pass-through
    std::vector<std::string> notes;  // for the log
};
// Reads and converts the package at path (shown as fileName)
Result FromPackage(const std::wstring& path, const std::string& fileName);

// SHA-256 of a file in lower-case hex ("" when it cannot be read)
std::string Sha256File(const std::wstring& path);

// A package's index as the Mods scan reads it (no resource body): whether it holds a resource the sky loaders read, and
// its LITE keys (instance, group). False when it is not a readable package.
bool ScanIndex(const std::wstring& path, bool& sky, std::vector<std::pair<uint64_t, uint32_t>>& lites);

// The left-out ids an import writes ([import] leftOut) and their phrases for the menu's note (English, translated there)
inline constexpr const char* kLeftOut[][2] = {
    {"lamps", "the lamp list"},
    {"water", "the water"},
    {"variantsDot", "the Lucky Palms and Sunlit Tides skies"},
    {"variantsItf", "the Into the Future skies"},
    {"cubePictures", "the star picture"},
    {"cloudPicture", "the cloud picture"},
    {"sunPictures", "the sun pictures"},
    {"someColors", "some sky colors"},
    {"lotRender", "the lot render settings"},
    {"gamma", "the full-screen gamma"},
};

} // namespace SkyLight::Import
