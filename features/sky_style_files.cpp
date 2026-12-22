// Sky & Light style files on disk (see sky_style_files.h). Credits: @loinyx
#include "sky_style_files.h"
#include "looks_preset.h"
#include "apex_log.h"
#include "apex_paths.h"
#include "apex_util.h"
#include "hook_guard.h"
#include "overlay.h"
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <format>
#include <map>
#include <mutex>
#include <optional>

namespace SkyLight::Files {
namespace {

constexpr const char* kExt = ".apexsky";
constexpr size_t kMaxList = 2000;

std::wstring PathOf(const std::string& fileName) {
    const std::wstring dir = Folder();
    return dir.empty() || !Looks::ValidFileNameWith(fileName, kExt) ? std::wstring() : dir + ApexUtil::ToWide(fileName);
}
std::string Stem(const std::string& fileName) { return fileName.substr(0, fileName.size() > 8 ? fileName.size() - 8 : 0); }
std::string FileOf(const std::string& id) { return id.rfind("file:", 0) == 0 ? id.substr(5) : std::string(); }

bool ReadBounded(const std::wstring& path, std::string& out, size_t cap) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        info.nFileSizeHigh || info.nFileSizeLow > cap)
        return false;
    return ApexUtil::ReadFileBytes(path, out) && out.size() <= cap;
}

// Load's cache: a file is read again only when its size or time changed (looked at once a second at most)
struct Cached {
    uint64_t size = 0, time = 0;
    unsigned long long checked = 0;
    std::shared_ptr<const StyleFile> data;
};
std::mutex g_cacheMx;
std::map<std::string, Cached> g_cache;
std::atomic<int> g_picturesId{0};

std::mutex g_resultMx;
std::optional<std::pair<Result, std::string>> g_result;
void Post(Result r, std::string name) {
    std::lock_guard l(g_resultMx);
    g_result.emplace(r, std::move(name));
}

std::atomic<bool> g_exportBusy{false};

// The save dialog over the game, as the import's (sky_light.cpp ImportEvents): owned by the game's window, on top and in
// front, the game's window enabled again (unowned, it opened behind a borderless game and Export stayed busy)
struct ExportEvents final : IFileDialogEvents {
    bool shown = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IFileDialogEvents)) return *out = this, S_OK;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; } // (on the thread's stack for the whole Show)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog* dialog) override { // (the first one: the dialog's window exists)
        if (shown) return S_OK;
        HWND wnd = nullptr;
        IOleWindow* ole = nullptr;
        if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&ole)))) ole->GetWindow(&wnd), ole->Release();
        if (!wnd) return S_OK;
        shown = true;
        if (const HWND game = Overlay::Window()) EnableWindow(game, TRUE);
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(wnd);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE*) override { return E_NOTIMPL; }
};

std::string Serialized(const StyleFile& s, std::string* error) {
    std::string text = SerializeStyle(s);
    StyleFile back;
    // read back before anything is written: a value that would not come back the same fails the save
    if (text.size() > kMaxStyleBytes || !ParseStyle(text, back) || SerializeStyle(back) != text) {
        if (error) *error = "the style would not read back the same";
        return {};
    }
    return text;
}

} // namespace

std::wstring Folder() {
    const std::wstring& apex = ApexPaths::ApexDirectory();
    return apex.empty() ? std::wstring() : apex + L"Sky styles\\";
}

bool EnsureFolder() {
    const std::wstring dir = Folder();
    return !dir.empty() && ApexPaths::EnsureApexDirectory() && (CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
}

std::string FileNameFor(const std::string& name) {
    std::string n = name;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    while (!n.empty() && n.front() == ' ') n.erase(0, 1);
    const std::string file = n + kExt;
    // invalid UTF-8 (a name cut inside a character) would become U+FFFD on disk: the id and the file would differ
    const bool utf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, file.data(), static_cast<int>(file.size()), nullptr, 0) > 0;
    return n.empty() || n.back() == '.' || !utf8 || !Looks::ValidFileNameWith(file, kExt) ? std::string() : file;
}

bool Exists(const std::string& fileName) {
    const std::wstring p = PathOf(fileName);
    return !p.empty() && ApexUtil::FileExists(p);
}

std::vector<Item> List() {
    std::vector<Item> out;
    const std::wstring dir = Folder();
    if (dir.empty()) return out;
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((dir + L"*.apexsky").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const std::string file = ApexUtil::ToUtf8(fd.cFileName);
        if (!Looks::ValidFileNameWith(file, kExt) || _stricmp(file.c_str() + file.size() - 8, kExt) != 0) continue;
        Item it{"file:" + file, Stem(file), {}, false};
        // the header only: origin and [source] file sit before the first curve (SerializeStyle's order)
        const HANDLE f = CreateFileW((dir + fd.cFileName).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            char buf[4096];
            DWORD n = 0;
            if (ReadFile(f, buf, sizeof buf, &n, nullptr)) {
                std::string_view head(buf, n);
                bool inSource = false;
                for (size_t at = 0; at < head.size();) {
                    const size_t nl = head.find('\n', at);
                    if (nl == std::string_view::npos) break; // (a line cut at 4 KB is not read)
                    std::string_view line = head.substr(at, nl - at);
                    at = nl + 1;
                    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
                    if (line.starts_with("[")) {
                        if (line.starts_with("[[") || (line != "[source]" && line != "[import]")) break;
                        inSource = line == "[source]";
                        continue;
                    }
                    const bool origin = !inSource && line.starts_with("origin"), source = inSource && line.starts_with("file");
                    if (!origin && !source) continue;
                    try {
                        const toml::table t = toml::parse(line);
                        if (origin) it.fromMods = t["origin"].value_or(std::string()) == "package";
                        else it.sourceFile = t["file"].value_or(std::string()).substr(0, 200);
                    } catch (const toml::parse_error&) {
                    }
                }
            }
            CloseHandle(f);
        }
        out.push_back(std::move(it));
    } while (out.size() < kMaxList && FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const Item& a, const Item& b) { return _stricmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}

std::vector<std::string> Packages() {
    std::vector<std::string> out;
    const std::wstring dir = Folder();
    WIN32_FIND_DATAW fd;
    const HANDLE h = dir.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((dir + L"*.package").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do
        if (!(fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) out.push_back(ApexUtil::ToUtf8(fd.cFileName));
    while (out.size() < 200 && FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return out;
}

uint64_t Stamp(const std::string& fileName) {
    const std::wstring path = fileName.empty() ? Folder() : PathOf(fileName);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return 0;
    return (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime) + info.nFileSizeLow;
}

std::shared_ptr<const StyleFile> Load(const std::string& fileName) {
    const std::wstring path = PathOf(fileName);
    if (path.empty()) return nullptr;
    const unsigned long long now = GetTickCount64();
    {
        std::lock_guard l(g_cacheMx);
        const auto it = g_cache.find(fileName);
        if (it != g_cache.end() && now - it->second.checked < 1000) return it->second.data;
    }
    WIN32_FILE_ATTRIBUTE_DATA info{};
    const bool there = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    const uint64_t size = static_cast<uint64_t>(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
    const uint64_t time = static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime;
    {
        std::lock_guard l(g_cacheMx);
        auto it = g_cache.find(fileName);
        if (it != g_cache.end() && there && it->second.size == size && it->second.time == time) {
            it->second.checked = now;
            return it->second.data;
        }
    }
    std::shared_ptr<const StyleFile> data;
    std::string text;
    if (there && ReadBounded(path, text, kMaxStyleBytes)) {
        auto s = std::make_shared<StyleFile>();
        std::vector<std::string> dropped;
        if (ParseStyle(text, *s, &dropped)) {
            s->picturesId = 0x100 + (g_picturesId.fetch_add(1) & 0x3FFF); // (above the RCDATA ids: a new id, new textures)
            for (const std::string& d : dropped) LOG_WARNING("[SkyLight] " + fileName + ": left out " + d + " (the game's own there)");
            data = std::move(s);
        } else LOG_WARNING("[SkyLight] " + fileName + " is not a sky style file; the game's sky is shown");
    }
    std::lock_guard l(g_cacheMx);
    if (g_cache.size() >= 16 && !g_cache.count(fileName)) // (a bound: a few styles in use; the one asked for longest ago goes)
        g_cache.erase(std::min_element(g_cache.begin(), g_cache.end(), [](const auto& a, const auto& b) { return a.second.checked < b.second.checked; }));
    g_cache[fileName] = {size, time, now, data};
    return data;
}

bool Snapshot(const std::string& style, StyleFile& out) {
    if (const Look* l = FindBuiltin(style)) {
        const unsigned char* pics = nullptr;
        size_t n = 0;
        HMODULE self = nullptr;
        if (l->picturesResource &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Snapshot), &self))
            if (const HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(l->picturesResource), MAKEINTRESOURCEW(10))) // RT_RCDATA
                if (const HGLOBAL g = LoadResource(self, res)) pics = static_cast<const unsigned char*>(LockResource(g)), n = SizeofResource(self, res);
        out = BuiltinStyle(*l, pics, n);
        return true;
    }
    const auto f = Load(FileOf(style));
    if (!f) return false;
    out = *f;
    return true;
}

bool Write(const std::string& fileName, const StyleFile& s, std::string* error) {
    const std::wstring path = PathOf(fileName);
    if (path.empty() || !EnsureFolder()) {
        if (error) *error = "the Sky styles folder could not be created";
        return false;
    }
    const std::string text = Serialized(s, error);
    if (text.empty()) return false;
    if (!ApexUtil::WriteFileAtomic(path, text, error)) return false;
    std::lock_guard l(g_cacheMx);
    g_cache.erase(fileName);
    return true;
}

bool StoreBytes(const std::string& fileName, const std::string& bytes, std::string& stored, std::wstring* created, std::string* error) {
    StyleFile probe;
    if (bytes.size() > kMaxStyleBytes || !ParseStyle(bytes, probe)) {
        if (error) *error = "not a sky style file";
        return false;
    }
    if (!Looks::ValidFileNameWith(fileName, kExt) || !EnsureFolder()) {
        if (error) *error = "the style's file name is not valid or the Sky styles folder could not be created";
        return false;
    }
    return Looks::StoreFileIn(Folder(), fileName, bytes, kMaxStyleBytes, stored, created, error);
}

bool Store(const std::string& fileName, const StyleFile& s, std::string& stored, std::string* error) {
    const std::string text = Serialized(s, error);
    return !text.empty() && StoreBytes(fileName, text, stored, nullptr, error);
}

bool Rename(const std::string& id, const std::string& newName, std::string& newId) {
    const std::string from = FileOf(id), to = FileNameFor(newName);
    const std::wstring a = PathOf(from), b = PathOf(to);
    if (a.empty() || b.empty() || !MoveFileExW(a.c_str(), b.c_str(), 0)) return false; // no MOVEFILE_REPLACE_EXISTING: a taken name fails
    newId = "file:" + to;
    // the file is only moved, never written again: what this build cannot read in it stays (the menu shows the file name)
    std::lock_guard l(g_cacheMx);
    g_cache.erase(from);
    g_cache.erase(to);
    return true;
}

bool Copy(const std::string& id, const std::string& newName, std::string& newId) {
    const std::string to = FileNameFor(newName);
    const std::wstring a = PathOf(FileOf(id)), b = PathOf(to);
    if (a.empty() || b.empty() || !CopyFileW(a.c_str(), b.c_str(), TRUE)) return false; // (TRUE: a taken name fails)
    newId = "file:" + to;
    return true;
}

void Recycle(const std::string& id) {
    const std::wstring path = PathOf(FileOf(id));
    if (path.empty()) return;
    HookGuard::StartDetached("SkyLight: move a style to the Recycle Bin", [path, name = Stem(FileOf(id))] {
        const DWORD attr = GetFileAttributesW(path.c_str());
        bool ok = false;
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            const std::wstring from = path + L'\0'; // pFrom ends with two nulls
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHFILEOPSTRUCTW op{};
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            // no Recycle Bin on that drive: Windows asks before deleting for good (No keeps the file)
            op.fFlags = FOF_ALLOWUNDO | FOF_WANTNUKEWARNING | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
            ok = SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
            if (SUCCEEDED(com)) CoUninitialize();
        }
        LOG_INFO("[SkyLight] style " + name + (ok ? " moved to the Recycle Bin" : " could not be moved to the Recycle Bin"));
        if (!ok) Post(Result::RecycleFailed, name);
    });
}

void Export(const std::string& suggestedName, const std::string& fileName, std::string text) {
    if (g_exportBusy.exchange(true)) return;
    const std::wstring source = fileName.empty() ? std::wstring() : PathOf(fileName);
    if (!HookGuard::StartDetached("SkyLight: export a style", [suggested = ApexUtil::ToWide(suggestedName + kExt), source, text = std::move(text)] {
            struct Done {
                ~Done() { g_exportBusy = false; }
            } done;
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            if (FAILED(com)) return;
            std::wstring target;
            IFileSaveDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                const COMDLG_FILTERSPEC types[] = {{L"Sky style (*.apexsky)", L"*.apexsky"}};
                dialog->SetFileTypes(1, types);
                dialog->SetDefaultExtension(L"apexsky");
                dialog->SetFileName(suggested.c_str());
                DWORD options = 0;
                dialog->GetOptions(&options);
                dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_OVERWRITEPROMPT);
                ExportEvents events;
                DWORD cookie = 0;
                const bool advised = SUCCEEDED(dialog->Advise(&events, &cookie));
                IShellItem* item = nullptr;
                if (SUCCEEDED(dialog->Show(Overlay::Window())) && SUCCEEDED(dialog->GetResult(&item))) {
                    PWSTR p = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) target = p, CoTaskMemFree(p);
                    item->Release();
                }
                if (advised) dialog->Unadvise(cookie);
                dialog->Release();
            }
            CoUninitialize();
            if (target.empty()) return; // cancelled
            const std::string shown = ApexUtil::ToUtf8(target.substr(target.find_last_of(L"\\/") + 1));
            std::string why;
            const bool ok = source.empty() ? ApexUtil::WriteFileAtomic(target, text, &why) : CopyFileW(source.c_str(), target.c_str(), FALSE) != 0;
            LOG_INFO("[SkyLight] style export to " + ApexUtil::ToUtf8(target) + (ok ? "" : " failed " + why));
            Post(ok ? Result::Exported : Result::ExportFailed, shown);
        }))
        g_exportBusy = false;
}
bool ExportBusy() { return g_exportBusy.load(); }

void ShowFolder() {
    EnsureFolder();
    const std::wstring folder = Folder();
    HookGuard::StartDetached("SkyLight: open the Sky styles folder", [folder] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

bool TakeResult(Result& kind, std::string& name) {
    std::lock_guard l(g_resultMx);
    if (!g_result) return false;
    kind = g_result->first;
    name = std::move(g_result->second);
    g_result.reset();
    return true;
}

} // namespace SkyLight::Files
