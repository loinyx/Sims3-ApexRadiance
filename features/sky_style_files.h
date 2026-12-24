#pragma once
// Sky & Light style files on disk (docs/features/sky-and-light.md "Style files"): the Sky styles folder, its list, the
// cached reader Compile uses, and the file actions of the style picker. Copies of the Shaders look file paths
// (features/looks_preset.cpp, patches/looks_patch.cpp): storing never overwrites, a delete goes to the Recycle Bin, the
// dialogs and Explorer run on short-lived threads.
#include "sky_style.h"
#include <memory>
#include <string>
#include <vector>

namespace SkyLight::Files {

std::wstring Folder(); // Apex Radiance\Sky styles\ (trailing backslash)
bool EnsureFolder();
// "<name>.apexsky" for a name typed in the menu (spaces trimmed); "" when it cannot be a file name
std::string FileNameFor(const std::string& name);
bool Exists(const std::string& fileName);

struct Item {
    std::string id;         // "file:<file name>"
    std::string name;       // the file name without .apexsky
    std::string sourceFile; // From mods: the package it came from
    std::string copiedFrom; // the built-in's id it started as ("": none)
    bool fromMods = false;  // origin = "package"
};
// The folder's styles (at most 2000), sorted by name; only each file's first 4 KB is read
std::vector<Item> List();
// The .package files put in the folder by hand (at most 200), sorted: the style list offers each for a one-click import
std::vector<std::string> Packages();

// The parsed file, cached while its size and time stay (the engine's StyleSource); null when missing or not a style file
std::shared_ptr<const StyleFile> Load(const std::string& fileName);
// The style shown under SkyLight::kPreviewStyle, not stored (null: none)
void SetPreview(std::shared_ptr<const StyleFile> style);
// Changes when the style file does ("": the folder, a file added, removed or renamed); 0 when missing
uint64_t Stamp(const std::string& fileName);
// A style's data to save or export: a built-in's (with its pictures), a file's; false for a missing file
bool Snapshot(const std::string& style, StyleFile& out);

// Replaces a file in the folder (a temporary file, then an atomic replace); the text is read back and compared first
bool Write(const std::string& fileName, const StyleFile& s, std::string* error);
// Stores a new file: a taken name gets a number ("Name-1.apexsky"), identical bytes reuse the file; stored = the name used
bool Store(const std::string& fileName, const StyleFile& s, std::string& stored, std::string* error);
// The same for bytes as they are (a preset's style file); false when they are not a style file
bool StoreBytes(const std::string& fileName, const std::string& bytes, std::string& stored, std::wstring* created, std::string* error);
// Renames the file only (a taken name fails; the text inside is kept as it is); newId = "file:<new name>"
bool Rename(const std::string& id, const std::string& newName, std::string& newId);
// Copies the file as it is to a new name (a taken name fails); newId = "file:<new name>"
bool Copy(const std::string& id, const std::string& newName, std::string& newId);
// The file to the Recycle Bin (a short-lived thread); the result comes back through TakeResult
void Recycle(const std::string& id);
// The Windows save dialog (a short-lived thread), then a copy of the file (a file style) or the text given (a built-in)
void Export(const std::string& suggestedName, const std::string& fileName, std::string text);
bool ExportBusy(); // its dialog is open (a second Export does nothing)
void ShowFolder();

// The last Recycle or Export result for the menu's card line (render thread); false when none waits
enum class Result { Exported, ExportFailed, RecycleFailed };
bool TakeResult(Result& kind, std::string& name);

} // namespace SkyLight::Files
