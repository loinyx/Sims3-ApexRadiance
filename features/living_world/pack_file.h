// ApexRadiance_Plants.bin, the compressed pack beside ApexRadiance.asi (tools/living_world_pack/pack.py): plant models and their pictures, the
// storm's sounds and the storm script. Every model and picture is a block of its own: only what is on screen is read, and a plant the player's game
// does not have is never read at all. PackFile reads one file of it as fread and fseek do.
#pragma once
enum PackId { PACK_MODELS = 0, PACK_MODELS_END = 7, PACK_FRONDS = 7, PACK_PATCHES = 8, PACK_PAMPAS = 9, PACK_TREE_FALL = 10, PACK_SIREN = 14, PACK_ROAR = 15, PACK_WORK = 16, PACK_SCRIPT = 17, PACK_FILES = 18 };
struct PackBlock { uint32_t at, size, packed, kind; uint64_t pos; };
struct PackEntry { uint32_t id, size, first, count; };
struct Pack { FILE* f = nullptr; std::vector<PackEntry> file; std::vector<PackBlock> block; std::vector<BYTE> last; size_t lastNo = SIZE_MAX; };
static Pack g_pack;
static std::mutex g_packLock; // the init thread opens it, the render thread reads it

static bool PackOpen(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_packLock);
    Pack& k = g_pack;
    if (k.f) return true;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char mark[4];
    uint32_t n[3];
    static_assert(sizeof(PackBlock) == 24 && sizeof(PackEntry) == 16);
    bool ok = fread(mark, 1, 4, f) == 4 && !memcmp(mark, "APXP", 4) && fread(n, 4, 3, f) == 3 && n[0] == 1 && n[1] == PACK_FILES && n[2] < 100000;
    if (ok) {
        k.file.resize(n[1]);
        k.block.resize(n[2]);
        ok = fread(k.file.data(), sizeof(PackEntry), n[1], f) == n[1] && fread(k.block.data(), sizeof(PackBlock), n[2], f) == n[2];
    }
    for (uint32_t i = 0; ok && i < n[1]; i++) ok = k.file[i].id == i && k.file[i].first <= n[2] && k.file[i].count <= n[2] - k.file[i].first;
    for (const PackBlock& b : k.block) ok = ok && b.size <= 16u << 20 && b.packed <= 16u << 20 && b.kind <= 3 && b.pos < 1ull << 31;
    if (!ok) {
        fclose(f);
        k = Pack{};
        return false;
    }
    k.f = f;
    return true;
}

// The block's own bytes from the filtered ones (pack.py says what each filter does)
static bool PackUnfilter(uint32_t kind, std::vector<BYTE>& d, size_t size) {
    if (kind == 3) {
        if (d.size() != size || size % 16) return false;
        std::vector<BYTE> o(size);
        const size_t n = size / 16;
        const BYTE* s = d.data();
        for (const auto& [from, to] : {std::pair<size_t, size_t>{0, 2}, {2, 8}, {8, 12}, {12, 16}})
            for (size_t i = 0; i < n; i++, s += to - from) memcpy(&o[i * 16 + from], s, to - from);
        d.swap(o);
    } else if (kind == 2) {
        uint32_t n[2];
        if (d.size() != size + 8) return false;
        memcpy(n, d.data(), 8);
        const size_t v = (size_t)n[0] * 36, x = (size_t)n[1] * 6;
        if (n[0] > 65535 || n[1] > 1000000 || v + x > size) return false;
        std::vector<BYTE> o(size);
        const BYTE* s = d.data() + 8;
        for (size_t c = 0; c < 36; c++) {
            BYTE sum = 0;
            for (size_t i = 0; i < n[0]; i++) o[i * 36 + c] = sum = (BYTE)(sum + *s++);
        }
        uint16_t sum = 0;
        for (size_t i = 0; i < x / 2; i++) {
            sum = (uint16_t)(sum + (s[i] | s[x / 2 + i] << 8));
            memcpy(&o[v + i * 2], &sum, 2);
        }
        if (size > v + x) memcpy(&o[v + x], s + x, size - v - x);
        d.swap(o);
    }
    return d.size() == size;
}

// n bytes from a place in one file of the pack; the last block read is kept, as neighbours are usually asked for next
static bool PackPart(int id, long at, void* out, size_t n) try {
    std::lock_guard<std::mutex> lock(g_packLock);
    Pack& k = g_pack;
    if (!k.f || id < 0 || id >= PACK_FILES || at < 0 || (size_t)at + n > k.file[id].size) return false;
    const auto from = k.block.begin() + k.file[id].first, to = from + k.file[id].count;
    auto b = std::upper_bound(from, to, (uint32_t)at, [](uint32_t a, const PackBlock& q) { return a < q.at; });
    for (BYTE* o = (BYTE*)out; n; ++b) {
        const PackBlock& q = *(b == from ? b : b - 1);
        const size_t no = (size_t)(&q - k.block.data()), in = (size_t)at - q.at;
        if (k.lastNo != no) {
            k.lastNo = SIZE_MAX;
            std::vector<BYTE> z(q.packed);
            if (fseek(k.f, (long)q.pos, SEEK_SET) || fread(z.data(), 1, z.size(), k.f) != z.size()) return false;
            if (q.kind) {
                mz_ulong size = q.size + (q.kind == 2 ? 8 : 0);
                k.last.resize(size);
                if (mz_uncompress(k.last.data(), &size, z.data(), (mz_ulong)z.size()) != MZ_OK || size != k.last.size() || !PackUnfilter(q.kind, k.last, q.size)) return false;
            } else k.last.swap(z);
            k.lastNo = no;
        }
        if (in >= k.last.size()) return false;
        const size_t take = std::min(n, k.last.size() - in);
        memcpy(o, k.last.data() + in, take);
        o += take;
        at += (long)take;
        n -= take;
    }
    if (k.last.size() > 1u << 20) { // (a large one is not kept: the game has little memory to spare)
        std::vector<BYTE>().swap(k.last);
        k.lastNo = SIZE_MAX;
    }
    return true;
} catch (...) {
    return false;
}

static void PackAll(int id, std::vector<BYTE>& out) {
    out.assign(id >= 0 && id < PACK_FILES && g_pack.f ? g_pack.file[id].size : 0, 0);
    if (!out.empty() && !PackPart(id, 0, out.data(), out.size())) out.clear();
}

struct PackFile {
    int id;
    long pos = 0, size;
    explicit PackFile(int id) : id(id), size(g_pack.f && id >= 0 && id < PACK_FILES ? (long)g_pack.file[id].size : 0) {}
    bool operator!() const { return size <= 0; }
};
static size_t fread(void* out, size_t each, size_t count, PackFile* f) {
    const size_t n = each * count;
    if (!n) return count;
    if (n > (size_t)(f->size - f->pos) || !PackPart(f->id, f->pos, out, n)) return 0;
    f->pos += (long)n;
    return count;
}
static long ftell(const PackFile* f) { return f->pos; }
static int fseek(PackFile* f, long by, int from) {
    const long to = from == SEEK_SET ? by : f->pos + by;
    if (to < 0 || to > f->size) return -1;
    f->pos = to;
    return 0;
}
