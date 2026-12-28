#pragma once
// The Sims 3 package (DBPF 2.0) reader shared by the plant scan (features/plant_scan.cpp) and the lighting mod import
// (features/sky_style_import.cpp): the index is read once, resources on demand. Packages are untrusted data: every offset
// and size from the file is bounded before use, and nothing in them is ever executed.
#include "refpack_codec.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Dbpf {

struct Key {
    uint32_t t, g;
    uint64_t i;
    bool operator<(const Key& o) const { return t != o.t ? t < o.t : g != o.g ? g < o.g : i < o.i; }
};
struct Entry {
    size_t file;
    uint32_t off, size, mem;
    uint16_t comp; // the index's compression field: 0xFFFF RefPack, 0x5A42 zlib, 0 stored (or the legacy RefPack test)
    uint32_t seq;  // the row's place in the files read (file order, then index order): the first copy has the lowest
};
using Bytes = std::vector<uint8_t>;

template <class T> bool Get(const Bytes& b, size_t at, T& v) {
    if (at > b.size() || b.size() - at < sizeof(T)) return false; // (an offset from the file can be near SIZE_MAX)
    std::memcpy(&v, b.data() + at, sizeof(T));
    return true;
}
template <class T> T At(const Bytes& b, size_t at) { // (0 past the end: every caller's structure check then fails)
    T v{};
    Get(b, at, v);
    return v;
}

enum class Opened { Ok, NotPackage, Damaged };

struct Packs {
    std::vector<std::wstring> files;
    std::map<Key, Entry> index;
    std::unordered_map<uint64_t, std::string>* names = nullptr; // NMAP names, when wanted
    std::function<bool(uint32_t type)> want;                    // the types kept in the index (null: every type)
    bool firstWins = false;          // a key seen again keeps its first copy (the import); else the last one wins (Mods order)
    uint32_t maxResource = 64u << 20; // nothing bigger is allocated (a 32-bit game)
    uint32_t rows = 0;

    void Read(const std::vector<std::wstring>& paths) {
        for (const std::wstring& path : paths) ReadOne(path);
    }
    Opened ReadOne(const std::wstring& path) try {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) return Opened::Damaged;
        uint8_t head[96] = {};
        long long length = -1;
        if (fread(head, 1, sizeof head, f) != sizeof head || std::memcmp(head, "DBPF", 4) != 0) {
            fclose(f);
            return Opened::NotPackage;
        }
        if (_fseeki64(f, 0, SEEK_END) != 0 || (length = _ftelli64(f)) < 0) {
            fclose(f);
            return Opened::Damaged;
        }
        uint32_t count, size, pos, pos2;
        std::memcpy(&count, head + 36, 4), std::memcpy(&size, head + 44, 4), std::memcpy(&pos, head + 64, 4), std::memcpy(&pos2, head + 40, 4);
        if (!pos) pos = pos2;
        // an index row is at most 32 bytes after a 36-byte head: a bigger size, or one past the file, is not an index
        if (size < 4 || count > 4000000 || size > 36ull + 32ull * count || static_cast<unsigned long long>(pos) + size > static_cast<unsigned long long>(length)) {
            fclose(f);
            return Opened::Damaged;
        }
        Bytes data(size);
        if (_fseeki64(f, pos, SEEK_SET) != 0 || fread(data.data(), 1, size, f) != size) {
            fclose(f);
            return Opened::Damaged;
        }
        fclose(f);
        const size_t file = files.size();
        files.push_back(path);
        const uint32_t flags = At<uint32_t>(data, 0);
        size_t at = 4;
        uint32_t fixed[8] = {};
        for (int i = 0; i < 8; i++)
            if (flags >> i & 1) fixed[i] = At<uint32_t>(data, at), at += 4;
        for (uint32_t r = 0; r < count && at <= data.size(); r++) {
            uint32_t v[8];
            for (int i = 0; i < 8; i++) v[i] = (flags >> i & 1) ? fixed[i] : (at += 4, At<uint32_t>(data, at - 4));
            const Key k{v[0], v[1], static_cast<uint64_t>(v[2]) << 32 | v[3]};
            const Entry e{file, v[4], v[5] & 0x7FFFFFFFu, v[6], static_cast<uint16_t>(v[7] & 0xFFFF), rows++};
            if (k.t == kNmap && names) ReadNames(e);
            if (want && !want(k.t)) continue;
            if (firstWins) index.try_emplace(k, e);
            else index[k] = e;
        }
        return Opened::Ok;
    } catch (...) { // (a file the checks above let through)
        return Opened::Damaged;
    }
    bool Has(const Key& k) const { return index.count(k) != 0; }
    // The resource's bytes; empty when it is too big, cut short, or compressed in a way this reader leaves alone (zlib,
    // the Sims 4's): unreadable is then set
    Bytes Load(const Entry& e, bool* unreadable = nullptr) const {
        const auto fail = [&] {
            if (unreadable) *unreadable = true;
            return Bytes{};
        };
        if (e.size > maxResource || e.file >= files.size()) return fail();
        Bytes raw(e.size);
        FILE* f = _wfopen(files[e.file].c_str(), L"rb");
        if (!f) return fail();
        const bool ok = _fseeki64(f, e.off, SEEK_SET) == 0 && fread(raw.data(), 1, raw.size(), f) == raw.size();
        fclose(f);
        if (!ok) return fail();
        // RefPack: the index says so, or (older writers) a stored size that differs with the 0xFB magic at byte 1
        const bool refpack = e.comp == 0xFFFF || (e.comp == 0 && e.size != e.mem && raw.size() > 1 && raw[1] == 0xFB);
        if (!refpack) {
            if (e.comp == 0x5A42 || (e.size != e.mem && !raw.empty() && raw[0] == 0x78)) return fail();
            return raw;
        }
        if (e.mem > maxResource) return fail();
        Bytes out(e.mem);
        return RefPackCodec::Decompress(out.data(), e.mem, raw.data(), e.size) == e.mem ? out : fail();
    }
    Bytes Load(const Key& k, bool* unreadable = nullptr) const {
        const auto it = index.find(k);
        return it == index.end() ? Bytes{} : Load(it->second, unreadable);
    }
    void ReadNames(const Entry& e) {
        const Bytes d = Load(e);
        uint32_t n = 0;
        if (!Get(d, 4, n)) return;
        size_t o = 8;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t inst;
            uint32_t len;
            if (!Get(d, o, inst) || !Get(d, o + 8, len) || len > d.size() - o - 12) return; // (Get: o + 12 <= size)
            (*names)[inst] = std::string(reinterpret_cast<const char*>(d.data() + o + 12), len);
            o += 12 + len;
        }
    }
    static constexpr uint32_t kNmap = 0x0166038C;
};

// The files under dir whose names end with pattern (".package"), as the game's Resource.cfg reads Mods\Packages: a few
// folders deep; a junction or link is not followed, so a loop cannot run away
inline void Collect(const std::wstring& dir, const wchar_t* pattern, int depth, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) Collect(dir + name + L"\\", pattern, depth - 1, out);
        } else if (name.size() > wcslen(pattern) && _wcsicmp(name.c_str() + name.size() - wcslen(pattern), pattern) == 0)
            out.push_back(dir + name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

} // namespace Dbpf
