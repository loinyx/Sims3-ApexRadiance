#pragma once
// Looks: ReShade preset files (.ini) and where they come from.
//
// A look is referenced by its source and a path relative to that source, never by an absolute path:
//   looks:<relative path>   Documents\...\Apex Radiance\Looks\ (the player's own; Apex writes only here)
//   gshade:<relative path>  Game\Bin\1. Shader Presets\ (GShade's folder, read-only, listed when it exists)
// Everything read from a file is bounded (kMaxPresetBytes, kMaxTechniques, kMaxLooks).

#include <cstddef>
#include <map>
#include <string>
#include <vector>
#include "looks_shaders.h"

namespace Looks {

inline constexpr size_t kMaxPresetBytes = 1u << 20; // a ReShade preset is a few KB; larger files are refused
inline constexpr size_t kMaxTechniques = 4096;      // Techniques= / TechniqueSorting= entries kept (a full shader
                                                     // collection's TechniqueSorting lists 500+; cut short, its order was lost)
inline constexpr size_t kMaxLooks = 2000;            // files listed per source

struct PresetEntry
{
    std::string technique; // "Vibrance"
    std::string file;      // "Vibrance.fx"
    int shader = -1;       // index into the shader table (set by the caller), -1 = not built in
    std::string alt;       // the file used instead when no file of that name exists anywhere (a GShade preset's renamed
                           // file, e.g. "MXAO 4.0.2 EX.fx"): another file with the same technique ("qUINT_mxao.fx")
};

using IniSections = std::map<std::string, std::map<std::string, std::string>>; // [File.fx] key=value ("" = top)

struct Preset
{
    std::vector<PresetEntry> order; // Techniques= in TechniqueSorting order
    IniSections sections;
    std::string error;
};

// Parses preset text (BOM removed). The enabled techniques run in TechniqueSorting order, the rest of Techniques= last.
bool ParsePreset(const std::string& text, Preset& out);
// Values of one shader as the .ini sets them (missing keys keep the .fx default; non-finite numbers are ignored).
// 4 floats per parameter.
// section: the preset's [File.fx] to read (default the shader's own file; a look's renamed file names its own section)
std::vector<float> PresetValues(const Preset& preset, const LooksShader& shader, const char* section = nullptr);
// One parameter's value as ReShade writes it in a preset: floats "%f" (0.500000), ints and bools as integers, the
// components comma-separated
std::string FormatValue(const LooksParam& param, const float* values);
// TechniqueSorting= of the preset (bounded)
std::vector<std::string> PresetSorting(const Preset& preset);
std::vector<std::string> SplitList(const std::string& s);
// PreprocessorDefinitions= as ReShade writes it: "NAME=VALUE,NAME2" (a name alone is 1). Bounded: at most 128 entries,
// names are C identifiers of at most 64 characters, values at most 256 characters; anything else is dropped. A name
// given twice keeps its last value.
LooksDefines ParseDefines(const std::string& value);
std::string FormatDefines(const LooksDefines& defines);
// The definitions one .fx compiles with: the preset's PreprocessorDefinitions=, then its [File.fx] section's (ReShade 6
// keeps the ones edited for one effect there), the later winning
LooksDefines PresetDefines(const Preset& preset, const std::string& file);

// ---------------------------------------------------------------------------------------------- sources
enum class Source { None, Mine, GShade };
std::wstring LooksFolder();  // Apex Radiance\Looks\ (trailing backslash)
bool EnsureLooksFolder();
std::wstring GShadeFolder(); // Game\Bin\1. Shader Presets\ (trailing backslash)
Source RefSource(const std::string& ref);
// The file of a looks: or gshade: reference ("" for an empty or an unsafe reference)
std::wstring RefPath(const std::string& ref);
// The name the menu shows: the relative path without ".ini"
std::string RefName(const std::string& ref);
// The .ini text of a reference, at most kMaxPresetBytes
bool LookText(const std::string& ref, std::string& text, std::string* error = nullptr);
// An absolute presetPath of older settings as a reference: under GShade's folder gshade:, under Looks\ looks:, else
// looks:<file name>. An empty path was GShade's "[Amelie] Serene 2.0.ini".
std::string MigrateRef(const std::string& absolutePath);

struct LookItem
{
    std::string ref, name;
    Source source = Source::None;
};
// My looks, then GShade (only when its folder exists), sorted by name
std::vector<LookItem> ListLooks();
// The ReShade presets in the game's Bin folder and its preset folders (path, file name), at most 40. Reads every .ini there:
// not for the render thread
std::vector<std::pair<std::wstring, std::string>> FindReShadePresets();

// A file name a look can be stored under in Looks\ (no folder, ends in .ini, no reserved or unsafe characters)
bool ValidLookFileName(const std::string& name);
// Stores bytes as Looks\<fileName>: identical bytes already there reuse that file; a different file with the name gets
// a numbered name ("Name-1.ini"). stored = the file name used; created = the file written ("" when one was reused).
bool StoreLook(const std::string& fileName, const std::string& bytes, std::string& stored, std::wstring* created, std::string* error);
// The same rules for another kind of file (Sky & Light's styles): one file name ending in ext (".apexsky"), and storing one
// in dir (numbered on a clash, identical bytes reuse the file, nothing overwritten)
bool ValidFileNameWith(const std::string& name, const char* ext);
bool StoreFileIn(const std::wstring& dir, const std::string& fileName, const std::string& bytes, size_t cap, std::string& stored, std::wstring* created,
                 std::string* error);
// Renames a look of Looks\ (a looks: reference) to newStem + ".ini" in the same folder; never replaces a file. newRef = the
// new reference. False when the name is not valid, is taken or the move failed.
bool RenameLook(const std::string& ref, const std::string& newStem, std::string& newRef);

// ---------------------------------------------------------------------------------------------- the player's shaders in presets
// A preset ZIP may carry the player's own shader files a look uses, as Shaders/<relative name> (see apex_config.cpp)
inline constexpr size_t kMaxSharedShaderFiles = 64;          // files of one look
inline constexpr size_t kMaxSharedFxBytes = 2u << 20;        // one .fx or .fxh (the effect compiler's own cap)
inline constexpr size_t kMaxSharedTextureBytes = 16u << 20;  // one texture
std::wstring PlayerShadersFolder(); // Apex Radiance\Shaders\ (trailing backslash): Shaders\ holds .fx and .fxh, Textures\ images
// "Shaders/<name>.fx" or ".fxh", "Textures/<name>.png|.jpg|.jpeg|.bmp|.dds": one file name, no further folder
bool ValidShaderFileName(const std::string& rel);
// The player's files the named .fx files use (relative names as above): each .fx found in Shaders\, the .fxh files they
// #include (followed through) and the textures they name (source = "..."), only those in the player's folder (a pack's
// files are not), at most kMaxSharedShaderFiles
std::vector<std::string> PlayerShaderFiles(const std::vector<std::string>& fxFiles);
// The bytes of one of them (false when missing, unsafe or over its cap)
bool ReadShaderFile(const std::string& rel, std::string& bytes);
// Stores bytes in the player's folder (identical bytes reuse the file, never overwritten); a different file of that name
// fails with error = kShaderNameTaken + its file name; stored = the relative name used
inline constexpr const char* kShaderNameTaken = "shader name taken: ";
bool StoreShaderFile(const std::string& rel, const std::string& bytes, std::string& stored, std::wstring* created, std::string* error);

} // namespace Looks
