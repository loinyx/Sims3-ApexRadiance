#pragma once
// Sky styles (docs/features/sky-and-light.md "Styles and edits"): every source of a sky - a built-in, a style file, an
// import, the menu's edits, a preset, Undo - is a style id plus Edits, made by Compile() into one immutable
// CompiledStyle; the engine (sky_light.cpp) applies nothing else. No windows.h: tools/sky_light_test builds this file.
#include "sky_light_data.h"
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <toml++/toml.hpp>

namespace SkyLight {

// Style ids ([patches.SkyLight] style): "builtin:<kLooks id>" or "file:<name>.apexsky"
inline constexpr const char* kGameStyle = "builtin:game";
// The style id a saved value names: an id as it is, an old `look` value (a kLooks id)
// mapped; "" for anything else (the caller keeps its current style)
std::string StyleId(std::string_view saved);
const Look* FindBuiltin(std::string_view style); // nullptr for a file id or an unknown one

// The curve slot within a weather (1 + w*26 + s): 2j + L for the cloud colours, 10 + k for the 12 curves; its name in
// TOML is the INI's ("SunMoonLight", "clouds1.ColorWRTSunDark"); -1 / nullptr when there is none
int CurveSlot(std::string_view name);
const char* CurveName(int slot);

struct CurveEdit { // By hour: replaces that curve of that weather
    int weather = 0;
    int curve = 0;
    std::vector<Key> keys; // 2..256, finite, strictly increasing times
    bool wrap = false;     // keys are points in [0, 24) of a curve wrapped across midnight (CurveKeys adds the wrap keys)
    bool operator==(const CurveEdit&) const = default;
};
struct LampEdit { // Lamps page, Each lamp: one lamp (LITE) of the world
    std::string inst, group; // "0x..." as in a style file
    float color[3] = {1.0f, 1.0f, 1.0f}; // used only with hasColor (the stock pink becomes it, luminance matched)
    float brightness = 1.0f, reach = 1.0f;
    bool hasColor = false; // a style file's [[lamp]] with a color
    bool operator==(const LampEdit&) const = default;
};
// The player's changes to a style ([patches.SkyLight] edits; a style file's [edits] uses the same schema):
//   day = {"sunlight.dusk.all" = 1.25, ...}  sky = {stars = 1.2, tint = [1, 1, 1], dayGlow = true, ...}
//   weatherChance = {clear = 1, ...}  pictures = {sun = true, ...}  lamps = {useStyle = true, warmth = 0, ...}
//   fullMoon = true  weatherEvery = 12  [[curve]] weather, curve, keys = [[t, r, g, b, a], ...], wrap = true
//   [[lamp]] inst, group, color = [r, g, b], brightness, reach
// What each value does is the slider's own part of Compile; values are kept flat ("sky.stars", "fullMoon").
struct Edits {
    struct Value {
        std::vector<float> v; // 1 value, or up to 4 (tint)
        bool isBool = false;
        bool operator==(const Value&) const = default;
    };
    std::map<std::string, Value> values;
    std::vector<CurveEdit> curves;
    std::vector<LampEdit> lamps;
    bool Empty() const { return values.empty() && curves.empty() && lamps.empty(); }
    // curves and lamps as sets: an edit is erased and pushed back, so the same edits can sit in another order
    bool operator==(const Edits& o) const {
        return values == o.values && std::is_permutation(curves.begin(), curves.end(), o.curves.begin(), o.curves.end()) &&
               std::is_permutation(lamps.begin(), lamps.end(), o.lamps.begin(), o.lamps.end());
    }
};
// The edit's LITE key ("0x..." hex or decimal); false when either is not a number
bool LampKey(const LampEdit& e, uint64_t& inst, uint32_t& group);
// The edit of that lamp (nullptr: none), and setting one (an edit equal to none is dropped)
const LampEdit* FindLampEdit(const Edits& e, uint64_t inst, uint32_t group);
void SetLampEdit(Edits& e, uint64_t inst, uint32_t group, const LampEdit* edit);
bool ValidCurve(const CurveEdit& c);
// Bounded (a hand-edited or shared table): what is not valid is left out, never the whole table
Edits EditsFromToml(const toml::table& t);
toml::table EditsToToml(const Edits& e);
// The settings' `deleting` list (style files waiting for their delete toast to close). A table only takes ids out of it,
// never adds one: Undo brings a style back, while a preset or a shared file can never send a player's style away.
void KeepListedDeletes(std::vector<std::string>& pending, const toml::array& listed);
// The settings file's list at startup: a delete the game quit before finishing (its toast was still open) is finished
// now; never the chosen style, never a built-in. With a delete already pending it only keeps, like KeepListedDeletes.
void AdoptListedDeletes(std::vector<std::string>& pending, const toml::array& listed, std::string_view chosen);
toml::array DeletesToToml(const std::vector<std::string>& pending);

// A page row's write, made on the live value at apply time (MergeWrites): the style's value where it writes the
// field, else the game's
enum class FieldOp : uint8_t {
    Set,    // v
    Mul,    // x * v
    Add,    // max(x + v, 0) (the bloom threshold)
    Soften, // 1 - clamp((1 - x) * v, 0, 1) (cloud sharpness)
    Cover,  // cloud visibility threshold: 1 (none) at 0, the style's at 1, 0 (everywhere) at 2
    Divide, // x / max(v, 0.05) (under-sea fog distances)
    Chance, // v * the largest ProbabilityWeight of the four weathers (Weather chances)
};
struct FieldEdit {
    uint16_t off;
    FieldOp op;
    float v;
    bool operator==(const FieldEdit&) const = default;
};

// The style's own sky pictures, drawn live in place of the game's textures (sky_light.cpp swaps them
// at SetTexture). Edits keys pictures.<kPictureKey> (the Sun page's switches) and pictures.all (an older menu's main switch,
// still read): bools, on unless kept off; a picture shows while both its own key and pictures.all are on.
enum { kSunPicture, kGlowPicture, kCloudPicture, kStarPicture, kPictureKinds };
inline constexpr const char* kPictureKey[kPictureKinds] = {"sun", "glow", "clouds", "stars"};
inline constexpr size_t kPictureChain = 21845; // one grey 128 px picture with its 8 levels, a byte a texel (look_pictures.py)
struct Pictures {
    int resource = 0; // the RCDATA blob: one grey chain per bit of `has`, in bit order (Look::picturesResource); a style file's own id
    unsigned has = 0; // what the style carries
    unsigned on = 0;  // what is drawn (never 0: a style that shows none has no Pictures)
    std::shared_ptr<const std::vector<unsigned char>> data; // a style file's chains (the resource's layout); null: the RCDATA
};
inline bool PictureOn(const Edits& e, const std::string& key) { // key "pictures.all" or "pictures.<kPictureKey>"
    const auto it = e.values.find(key);
    return it == e.values.end() || it->second.v.empty() || it->second.v[0] != 0.0f;
}
inline void SetPicture(Edits& e, const std::string& key, bool on) {
    if (on) e.values.erase(key);
    else e.values.insert_or_assign(key, Edits::Value{{0.0f}, true});
}
// ---- Style files (.apexsky, docs/features/sky-and-light.md "Style files") ----
// A style as a file holds it: TOML text written by SerializeStyle (shortest float text, so every value reads back bit for
// bit) and read by ParseStyle. Values are in the units the engine holds, except [sky] (SkyCommon.ini units, as kSkyIni).
// A missing curve or value is the game's own. Untrusted (a player can share one): bounded, and a bad curve, value, picture
// or lamp is left out (named in `dropped`), never the whole file.
inline constexpr const char* kStyleFormat = "apex-sky-style/1";
inline constexpr size_t kMaxStyleBytes = 4u << 20;
struct StyleFile {
    std::string name, origin = "mine"; // origin "mine" (My styles) or "package" (From mods: an imported lighting mod)
    std::string copiedFrom;            // the built-in's id when Save made a copy of one
    std::string sourceFile, sourceSha256, sourceAuthor; // [source]: an import's package
    std::vector<std::string> leftOut;  // [import] leftOut: ids of the parts an import left out
    std::map<int, std::vector<Key>> curves; // slot (1 + w*26 + s) -> keys
    std::vector<FieldWrite> weather;   // weather timeline offsets (WeatherOff); ProbabilityWeight is kept, never applied
    std::vector<SkyIni> sky;           // SkyCommon.ini keys (key points into a static table); set = false: the exe default
    bool hasLighting = false;
    float lighting[2][kLightingFields] = {}; // [Lighting] / [Lighting1] in kLightOff order
    std::vector<FieldWrite> sea, pond;
    unsigned pictures = 0;             // kSunPicture ... bits; pictureData = one kPictureChain per bit, in bit order
    std::vector<unsigned char> pictureData;
    int picturesId = 0;                // set by the loader: a distinct id per file read (the render thread's picture key)
    std::vector<LookLite> lites;       // sorted by (inst, group, base); recOff into lampBlob
    std::vector<unsigned char> lampBlob;
    std::shared_ptr<const LampSet> lamps; // over lites / lampBlob (MakeLamps): one set per file read, so a recompile keeps it
    Edits edits;                       // the sliders saved with the style ([edits], the settings' schema)
    bool partial = false;              // set by ParseStyle: something was left out, so writing this copy over the file would lose it
};
// A value's name in a style file and its engine offset
struct NamedOff {
    const char* name;
    uint16_t off;
};
// Sea.ini [MiscSeaParams] and Pond.ini [LiquidPondParams] keys at their engine offsets (look_header.py SEA, POND)
std::span<const NamedOff> SeaKeys();
std::span<const NamedOff> PondKeys();
// A LITE as the reader 0x0069D0B0 takes it and the builder 0x006B0EF0 builds it (lamps_gen.py check_mod): 1..255 records
// of types 3..11 with finite floats, occluders of 14 dwords; n = the records then the occluder dwords
bool ValidLite(const unsigned char* p, size_t n, size_t recCount, size_t occCount, size_t occDw);
// False when the text is not a style file (too large, not TOML, another format); `dropped` gets what was left out
bool ParseStyle(std::string_view text, StyleFile& out, std::vector<std::string>* dropped = nullptr);
std::string SerializeStyle(const StyleFile& s);
// The LampSet over a file's lites (ParseStyle and BuiltinStyle call it; again after changing them)
void MakeLamps(StyleFile& s);
// A built-in as a style file (Export, Save's copy, New style from it); pictures = its RCDATA blob (may be null)
StyleFile BuiltinStyle(const Look& l, const unsigned char* pictures, size_t pictureBytes);
// Where Compile reads file styles ("file:<name>"): the engine's cached loader (none set: no file style is available)
using StyleSource = std::function<std::shared_ptr<const StyleFile>(const std::string& fileName)>;
void SetStyleSource(StyleSource source);
std::shared_ptr<const StyleFile> FileStyle(std::string_view style); // null for a built-in, a missing or a broken file
// The [edits] a style was saved with: a file's, else none (a built-in's, Game's)
Edits SavedEdits(std::string_view style);

// What the engine applies: the shape of a Look, owned. Never changed once published (the curve thunk reads slots).
struct CompiledStyle {
    std::string style; // its id: a switch between ids fades the lighting over 5 s, an edit of the same id over 0.25 s
    const LookMeta* meta = nullptr;
    CurveRef slots[kSlotCount] = {}; // {nullptr, nullptr} = the game's curve
    std::vector<Key> keys;           // edited curves' own keys (a built-in's point into its header)
    std::vector<FieldWrite> weather, sky;
    bool hasLighting = false;
    FieldWrite lighting[2][kLightingFields] = {}; // [Lighting] and [Lighting1]
    std::shared_ptr<const Pictures> pictures;
    std::vector<FieldWrite> sea, pond;              // Sea.ini (sea offsets; bodies at BodyOff) and Pond.ini (kPondBase + off)
    std::vector<FieldEdit> seaEdits, pondEdits;     // the Water card's rows, on sea offsets and pond offsets
    std::shared_ptr<const LampSet> lamps; // null: the game's lamps (Lamps page "Use the style's lamps" off: lamps.useStyle = false)
    // Lamps page, Lamp light rows: lamps.warmth (-1..1, 0), lamps.brightness and lamps.glow (0..2, 1) on every lamp's colour
    float lampWarmth = 0.0f, lampBrightness = 1.0f, lampGlow = 1.0f;
    std::vector<LampTweakRow> lampTweaks; // Each lamp: the [[lamp]] edits, valid and not neutral, sorted by (inst, group)
    std::string source;               // where a file style came from
    std::vector<std::string> leftOut; // ids of the parts an import left out
    bool gameKeys = false;            // holds copies of the world's own keys: rebuilt after a weather load
    bool needGame = false;            // a graded slot still waits for the world's keys (compiled with no world reader)
    bool fullMoonOff = false;         // Full moon nights off: [Lighting1] gets [Lighting]'s values
    float nightTint[3] = {1.0f, 1.0f, 1.0f}; // Light tint x Night warmth, in the light curves already (NightColour::g_tint)
    // The page rows on the weather timeline, the sky and both LightingCommon sections (merged at apply time)
    std::vector<FieldEdit> weatherEdits, skyEdits, lightEdits;
    Edits edits;                      // what it was compiled with (the rebuild)
    std::shared_ptr<const StyleFile> file; // a file style's data (its slots, lamps and pictures point into it)
};

// SkyCommon.ini values (INI units) as FUN_00C128C0 stores them: a port of look_header.py sky_writes. A value the
// package leaves to the exe default is not written (the world's own stays), and SkyWriteAllowed is always applied.
std::vector<FieldWrite> SkyWrites(const SkyIni* ini, int n);
// Never 0x9B8 HorizonLightMinimum (Moonlight's moon lift owns it), 0x9A0, 0x9A8, 0x9E4 (no reader; see the docs)
bool SkyWriteAllowed(uint16_t off);

// ---- Day and night (the Sun and Night pages): per part of the day, per weather ----
// Edits keys "day.<slider>.<part>.<weather>": slider sunlight / warmth / shade / sky / haze, part dawn / day / dusk /
// night, weather all / clear / partlyCloudy / overcast / stormy. Gains are factors (1 = the style's), warmth -1..1 (0).
// A value equal to the style's is not kept. Custom (weather 4) follows all.
enum { kDawn, kDay, kDusk, kNight, kPartCount };
enum { kSunlight, kWarmth, kShade, kSkyBrightness, kHaze, kDaySliderCount };
inline constexpr const char* kPartKey[kPartCount] = {"dawn", "day", "dusk", "night"};
inline constexpr const char* kDaySliderKey[kDaySliderCount] = {"sunlight", "warmth", "shade", "sky", "haze"};
inline constexpr const char* kWeatherKey[5] = {"all", "clear", "partlyCloudy", "overcast", "stormy"}; // pick 0 = all, 1..4 = weather 0..3
inline float DayNeutral(int slider) { return slider == kWarmth ? 0.0f : 1.0f; }
std::string DayKey(int slider, int part, int pick);
// The value in effect for weather w (0..4); Sunlight at Night is always 1 (Moonlight owns the night's sun light)
float DayValue(const Edits& e, int slider, int part, int w);
// The value a pick shows (0 = all weathers, 1..4 = one weather) and whether the four weathers differ there
float DayShown(const Edits& e, int slider, int part, int pick, bool* differs = nullptr);
// Sets it (pick 0 also drops the four weathers' own values); the style's value is erased
void SetDay(Edits& e, int slider, int part, int pick, float v);
bool DayChanged(const Edits& e, int part, int pick); // any slider of that part differs from the style's
void ResetDay(Edits& e, int part, int pick);         // pick 0: every weather of that part
// Part-of-day weights at canonical curve time c (FUN_00C11970: sunrise 6, sunset 18 in every season), a piecewise-linear
// partition of unity with knots 4.5 / 6 / 8 / 16 / 18 / 19.5; the part with the largest weight
void PartWeights(float c, float w[kPartCount]);
int PartAt(float c);
inline constexpr float kPartKnots[6] = {4.5f, 6.0f, 8.0f, 16.0f, 18.0f, 19.5f};
// Warmer (a > 0) or cooler (a < 0) light with its Rec. 709 luma kept; a = 0 or a negative channel: untouched
void WarmthShift(float* rgb, float a);
// Its per-channel factors before the luma is put back (a = 0: 1, 1, 1)
void WarmthFactors(float a, float m[3]);
// One curve graded per part: gain on rgb (fog: on the start and end distances, divided), warmth on rgb. Keys are added at
// the knots where the grade varies (the base's value there, the evaluator's lerp). False: the base is not a valid curve.
// The page rows' part of a bake, the same at every hour: rgb factors (Light contrast and Light tint on the lights), the
// fog's distances and thickness (.w), and Dusk speed (a re-timing of the keys of canonical 18..21 h). All 1 = none.
// part: a colour per part of the day (the colour rows, CurveTint), blended by the part weights after the warmth; all 1 = none.
// shift: the hue of the colour rows' targets per part (CurveTargetShift; their gain is in part), blended the same way after part: c + shift x luma(c),
// no channel below 0; all 0 = none.
struct BakeMods {
    float rgb[3] = {1.0f, 1.0f, 1.0f};
    float fogDistance = 1.0f, fogThickness = 1.0f, dusk = 1.0f;
    float part[kPartCount][3] = {{1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
    float shift[kPartCount][3] = {};
};
bool BakeCurve(const Key* begin, const Key* end, const float gain[kPartCount], const float warm[kPartCount], bool fog, std::vector<Key>& out,
               const BakeMods& mods = {});
// Dusk speed (0.5..2): canonical c in [18, 21] re-timed so the first 1.5 h of dusk take 1.5 / speed h (at most 2.5),
// the rest fills up to 21; strictly increasing, 18 and 21 fixed, identity at 1 and outside the window
float DuskWarp(float c, float speed);

// ---- Night brightness (Night page): edits key sky.nightBrightness, a step -2..2 ----
// Darkest, Darker, Normal (0: the style's own, not stored), Brighter, Brightest. It moves the night's ambient keys
// (k7 AmbientSkyTop, k8 AmbientSkyBottom; keys whose Night weight is 1: canonical before 4.5 h or from 19.5 h) toward
// Director's Cut source's darker nights at -2 or its brighter nights at +2, half way at -1 / +1. A channel at
// that source's default value of the weather gets the source's own value, so Director's Cut (whose sky data is its
// default variant) gives its darker / brighter data bit for bit; any other channel is scaled by the same ratio.
inline constexpr int kNightSteps = 5; // the menu's choices, index = step + 2
int NightStep(const Edits& e);
void SetNightStep(Edits& e, int step);
// One key of weather w (0..4), curve k (7 or 8; any other is left as it is)
// ramp: a key of the dawn or dusk ramp takes its share (its Night weight) too, else only the whole night's keys change
void NightBrightness(Key& key, int w, int k, int step, bool ramp = false);

// ---- The Hour & weather studio: a curve's points ----
// A CurveEdit with wrap holds points in canonical hours [0, 24); its keys are made as FUN_00C178B0 wraps an INI curve: a copy
// of the last point at t - 24 first, a copy of the first at t + 24 last. Without wrap the keys are used as they are (a
// texture curve's 120 keys clamp past 23.8 h).
std::vector<Key> CurveKeys(const CurveEdit& c);
// FUN_00C16DD0 with its lerp FUN_00C165E0: clamped past the ends, fewer than 2 keys red (1, 0, 0, 1)
void EvalKeys(const Key* begin, const Key* end, float t, float out[4]);
// The editable points of a curve's keys: its wrap keys taken off (wrap = they were there), then Ramer-Douglas-Peucker on
// every channel, each key within maxError of the points' line at its time (so everywhere between). False: not a curve.
bool HourPoints(const std::vector<Key>& keys, std::vector<Key>& points, bool& wrap, float maxError = 0.5f / 255.0f);
// The times point i may move to (the neighbours +- 10 min, inside [0, 24)); false when it has no room
inline constexpr float kPointGap = 1.0f / 6.0f;
bool PointRange(const std::vector<Key>& points, size_t i, bool wrap, float& lo, float& hi);
// Add point: a time in the larger gap beside point i (its middle), or -1 when both gaps are too small
float NewPointTime(const std::vector<Key>& points, size_t i, bool wrap);
// A point at t with the colour the curve has there, so the picture does not change; its index (-1: t is taken or off the axis)
int InsertPoint(std::vector<Key>& points, bool wrap, float t);
// Canonical curve time of a clock hour (FUN_00C11970: rise and set in clock hours, sunrise 6 and sunset 18) and its inverse
float CurveTimeOf(float hour, float rise, float set);
float ClockOf(float c, float rise, float set);
// The curve time point t moves to when put at a clock hour: CurveTimeOf unwrapped toward [lo, hi] (PointRange), clamped there
float PointTimeOf(float hour, float rise, float set, float t, float lo, float hi);

// ---- A moment's Warmth, Brightness and Color strength (offline checks only since the studio) ----
// Views over the parts' colours at one hour (y: the player's, s: the style's, n parts), nothing stored. Warmth is -100..+100
// (+-100 = the red / blue ratio x e^+-0.8), Brightness and Strength are factors of the style's (1). Parts darker than a
// luma of 0.02 in the style are left out of the reading, and a Brightness change adds to them instead of multiplying, so
// near-black night parts never blow up.
struct MomentLook {
    float warmth = 0.0f, brightness = 1.0f, strength = 1.0f;
};
MomentLook ReadMoment(const float (*y)[3], const float (*s)[3], int n);
void ApplyMoment(float (*y)[3], const float (*s)[3], int n, const MomentLook& from, const MomentLook& to);

// ---- Page rows: live overrides on the style ----
// Edits keys: sky.<row> (a factor of the style's value, 1 = as the style has it; sunrise / sunset in hours, sunHeight in
// degrees at noon, whatGlows an offset, tint [r, g, b], dayGlow a bool; waves, reflectionBlur and ripples on the water),
// weatherChance.<weather> (0..4, of the largest weight), weatherEvery (h).
// A value equal to the style's (neutral) is not kept.
float SkyValue(const Edits& e, const std::string& key, float neutral);
void SetSky(Edits& e, const std::string& key, float v, float neutral);
// Colour rows (Sun color, Sky color...): edits key sky.<key> = [r, g, b], factors on a group of curves' red, green and blue
// (1, 1, 1 = the style's colour, not kept; each 0..kMaxTint) in the parts of the day `parts`, in every weather, after the
// grade. sky.brightness (0..2) scales the sky, cloud, sunlight, shade and glint curves together at every hour.
struct CurveTint {
    const char* key; // under sky.
    unsigned parts;  // bits of kDawn..kNight
    int first, last; // the curve slots within a weather (CurveSlot) it covers
    int shown;       // the slot whose colour the row shows
};
inline constexpr CurveTint kCurveTints[] = {
    {"sunColor", 1u << kDawn | 1u << kDay | 1u << kDusk, 16, 16, 16},  // SunMoonLight by day (the moon's light is Night Lights')
    {"shadeColor", 1u << kDawn | 1u << kDay | 1u << kDusk, 17, 17, 17}, // AmbientSkyTop by day
    {"sunsetSky", 1u << kDusk, 14, 15, 15},                             // HorizonDark, HorizonLight at dusk
    {"skyColor", 15u, 12, 13, 13},                                      // SkyDark, SkyLight
    {"horizonColor", 15u, 14, 15, 15},                                  // HorizonDark, HorizonLight
    {"cloudColor", 15u, 0, 7, 2},                                       // both layers' colours, not ColorWRTShadow
    {"waterColor", 15u, 19, 19, 19},                                    // WaterColor
    {"waterGlint", 15u, 20, 20, 20},                                    // SunMoonColor (the sun on the water)
};
inline constexpr float kMaxTint = 4.0f;
// The row's factors (false: none, rgb left 1, 1, 1). Older saves and style files hold these; a target replaces them.
bool CurveTintOf(const Edits& e, const char* key, float rgb[3]);
void SetCurveTint(Edits& e, const char* key, const float rgb[3]);
// A colour row's target, key sky.<key>Target = [r, g, b] (each 0..kMaxTint): the colour P the row's curve takes at
// CurveTintHour in Clear, at the curve's own scale m there (the swatch's colour; the curve gets P x m). Any hue,
// also one the style's colour lacks. It wins over the row's factors. False: none (rgb untouched).
bool CurveTargetOf(const Edits& e, const char* key, float rgb[3]);
// Stores the target and drops the row's factors; nullptr drops both (the style's colour, nothing written)
void SetCurveTarget(Edits& e, const char* key, const float* rgb);
// The hour a row's swatch shows: noon when the row covers the day (at dawn the curves pass through the night's dark colours,
// SunMoonColor through black), else the middle of its first part (dusk 18 for Sunset sky)
float CurveTintHour(const CurveTint& t);
// The style's colour S of a row from its curve's Clear keys at CurveTintHour, brought down by its largest channel when above
// 1 (m = max(1, r, g, b)); false: fewer than 2 keys (s left as it is)
bool CurveTintShown(const CurveTint& t, const std::vector<Key>& keys, float s[3], float* m = nullptr);
// A target P on the style's colour S as a gain, returned, r = luma(P') / luma(S), and a shift of hue d = P' / luma(P') -
// S / luma(S): r c + d x luma(r c) is P' x m where the curve is S x m, S itself where P' = S, and at every other hour the
// curve's own variation, as much darker or lighter (a darker sky blue keeps the sunset's hue). P' is P with its luma at
// most kMaxTint x luma(S) (the factors' ceiling). luma(S) near 0 (a black style colour): 1 and d = 0, the row does nothing.
float CurveTargetShift(const float s[3], const float p[3], float d[3]);
// Weather timeline offsets (T + 0x10 + w*0x1A0 + field) and the sky's
inline constexpr uint16_t WeatherOff(int w, int field) { return static_cast<uint16_t>(0x10 + w * 0x1A0 + field); }
inline constexpr int kStarField = 0x190, kChanceField = 0x198, kDayGlowField = 0x19C;
inline constexpr uint16_t kSunriseOff = 0x9C4, kSunsetOff = 0x9C0, kSunTiltOff = 0x9A4, kSunSizeOff = 0x994, kSunGlowOff = 0x998, kWeatherEveryOff = 0x9DC;
// The style's list plus the page rows' edits on top: each edit works on the style's value where the style writes the
// field, else on game(off) (false: that edit is left out). The sky's guarded offsets (SkyWriteAllowed) never appear.
using GameField = std::function<bool(uint16_t off, float& v)>;
std::vector<FieldWrite> MergeWrites(const std::vector<FieldWrite>& style, const std::vector<FieldEdit>& edits, const GameField& game, bool sky);
// The LightingCommon edits on a block (kLightOff order)
void ApplyLightEdits(const std::vector<FieldEdit>& edits, float v[kLightingFields]);
inline bool FullMoonNights(const Edits& e) {
    const auto it = e.values.find("fullMoon");
    return it == e.values.end() || it->second.v.empty() || it->second.v[0] != 0.0f;
}

// The world's own keys of a slot (1 + w*26 + s), read on the thread that reads the curves; false = none (no world)
using GameCurve = std::function<bool(int slot, std::vector<Key>& out)>;
// nullptr = the game's own sky with nothing written (Game with no edits, a file style that is not there). Without
// `game`, slots graded on the world's own keys are left out and needGame is set (the engine compiles again with it).
std::shared_ptr<const CompiledStyle> Compile(std::string_view style, const Edits& edits, const GameCurve& game = {});
// The same style and edits again with `game` (a file style from the data it was compiled with: no file is read)
std::shared_ptr<const CompiledStyle> Recompile(const CompiledStyle& c, const GameCurve& game);

// A duplicate's name: `first` ("<name> copy", translated) while free, else the first free "<first> (2)", "(3)"…; `first`
// when every one up to 999 is taken
std::string FreeCopyName(const std::string& first, const std::function<bool(const std::string&)>& taken);

} // namespace SkyLight
