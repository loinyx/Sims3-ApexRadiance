#include "apex_log.h"
#include "apex_version.h"
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <vector>

namespace ApexLog {
namespace {

constexpr DWORD kWriteIntervalMs = 500;          // queued Info lines reach the file at most this late
constexpr size_t kMaxQueuedBytes = 256 * 1024;   // beyond this the logging thread writes the queue itself
constexpr size_t kMaxEarlyBytes = 1024 * 1024;   // lines kept before Open (a failed Open must not grow forever)

std::mutex g_fileLock;             // held across every write (keeps them in order); always taken before g_lock
std::mutex g_lock;
std::string g_queue;               // lines not written yet (guarded by g_lock)
HANDLE g_file = INVALID_HANDLE_VALUE; // changed only under both locks
HANDLE g_wake = nullptr;           // writer thread: set to stop it
bool g_opened = false;             // Open ran (successfully or not)
bool g_openResult = false;
std::atomic<bool> g_verbose{true}; // ([ui] detailed_log, on by default: a game with no [ui] yet never calls SetVerbose)
std::atomic<uint32_t> g_day{0};    // yyyymmdd of the last line written (a date line marks a new day)
char g_session[48] = {};           // the session's name, for the closing line (static storage: read at process exit)
uint64_t g_openTick = 0;

// The last lines, for the crash report: fixed slots written under g_lock and read by the crash handler without it (a
// crashing thread may hold that lock). A slot being rewritten at that moment reads as a torn line; nothing worse.
constexpr int kRecent = 64, kRecentChars = 240;
char g_recent[kRecent][kRecentChars] = {};
std::atomic<uint32_t> g_recentNext{0};

// Caller holds g_lock
void Remember(const std::string& line) {
    const uint32_t i = g_recentNext.load(std::memory_order_relaxed);
    char* slot = g_recent[i % kRecent];
    size_t n = std::min(line.size(), static_cast<size_t>(kRecentChars - 1));
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) --n;
    std::memcpy(slot, line.data(), n);
    slot[n] = 0;
    g_recentNext.store(i + 1, std::memory_order_release);
}

// Earlier sessions' logs: Logs\<started>_<session>.txt beside the log, the newest kKeepLogs and at most kKeepBytes
constexpr size_t kKeepLogs = 10;
constexpr uintmax_t kKeepBytes = 50ull * 1024 * 1024;

// "2026-11-30_19-16-02_S-20261130-191602-AB12.txt" from the old log's first lines (no session line: an older Apex)
std::wstring ArchiveName(const std::wstring& path) {
    char head[1024] = {};
    const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    DWORD got = 0;
    ReadFile(f, head, sizeof head - 1, &got, nullptr);
    CloseHandle(f);
    head[got] = 0;
    const char* at = std::strstr(head, " - started ");
    if (!at || std::strlen(at) < 30) return {};
    std::string name(at + 11, 19); // "2026-11-30 19:16:02"
    for (char& c : name)
        if (c == ' ') c = '_';
        else if (c == ':') c = '-';
    if (const char* id = std::strstr(head, "\nSession ")) {
        id += 9;
        while (*id == ' ') ++id;
        std::string sid;
        while ((*id >= '0' && *id <= '9') || (*id >= 'A' && *id <= 'Z') || (*id >= 'a' && *id <= 'z') || *id == '-') sid += *id++;
        if (!sid.empty() && sid.size() <= 40) name += "_" + sid;
    }
    return std::wstring(name.begin(), name.end()) + L".txt";
}

void Archive(const std::wstring& old) {
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path(old).parent_path() / L"Logs";
    const std::wstring name = ArchiveName(old);
    if (name.empty() || (std::filesystem::create_directories(dir, ec), ec)) return;
    CopyFileW(old.c_str(), (dir / name).c_str(), FALSE);
    // names start with the date: the newest sort last
    std::vector<std::filesystem::path> logs;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec))
        if (e.is_regular_file(ec) && e.path().extension() == L".txt") logs.push_back(e.path());
    std::sort(logs.begin(), logs.end());
    uintmax_t bytes = 0;
    for (size_t i = logs.size(); i-- > 0;) {
        bytes += std::filesystem::file_size(logs[i], ec);
        // (the newest is always kept, however big: it is the one a report needs)
        if (i + 1 < logs.size() && (logs.size() - i > kKeepLogs || bytes > kKeepBytes)) std::filesystem::remove(logs[i], ec);
    }
}

// Caller holds g_fileLock and g_lock (Open, Close, exit: run once).
void WriteQueueLocked() {
    if (g_queue.empty() || g_file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(g_file, g_queue.data(), static_cast<DWORD>(g_queue.size()), &written, nullptr);
    g_queue.clear();
}

// Caller holds g_fileLock only. g_lock covers just the swap, so a line logged during WriteFile (render thread) does not
// wait for the disk.
void WriteQueue() {
    std::string pending;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (g_file == INVALID_HANDLE_VALUE) return;
        pending.swap(g_queue);
    }
    if (pending.empty()) return;
    DWORD written = 0;
    WriteFile(g_file, pending.data(), static_cast<DWORD>(pending.size()), &written, nullptr);
}

DWORD WINAPI WriterThread(LPVOID param) {
    const HANDLE wake = static_cast<HANDLE>(param);
    for (;;) {
        const bool stop = WaitForSingleObject(wake, kWriteIntervalMs) == WAIT_OBJECT_0;
        {
            std::lock_guard<std::mutex> fileLock(g_fileLock);
            WriteQueue();
        }
        if (stop) break;
    }
    CloseHandle(wake);
    return 0;
}

const char* LevelName(Level level) {
    switch (level) {
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO";
    case Level::Warning: return "WARN";
    case Level::Error: return "ERROR";
    case Level::Critical: return "CRITICAL";
    }
    return "?";
}

const char* BaseName(const char* path) {
    const char* base = path;
    for (const char* p = path; *p; ++p)
        if (*p == '\\' || *p == '/') base = p + 1;
    return base;
}

// At process exit DllMain does not close the log (the loader may hold other threads' locks), so what is still queued is
// written by this static object's destructor. Another thread may have died holding a lock: never wait for it.
// It ends with a closing line: a log without one ended in a crash, a hang or the process being ended.
std::atomic<bool> g_crashed{false}; // (CrashReport wrote a report: the closing line says so)
struct ExitWriter {
    ~ExitWriter() {
        if (!g_fileLock.try_lock()) return;
        if (g_lock.try_lock()) {
            if (g_file != INVALID_HANDLE_VALUE) {
                const uint64_t s = (GetTickCount64() - g_openTick) / 1000;
                char end[160];
                std::snprintf(end, sizeof end, "------------------------------------------------------------\r\n"
                                               "Session %s %s after %llu h %02llu min %02llu s\r\n",
                              g_session[0] ? g_session : "-", g_crashed.load() ? "ended in a crash (see the crash report)" : "closed normally",
                              s / 3600, s / 60 % 60, s % 60);
                g_queue += end;
            }
            WriteQueueLocked();
            g_lock.unlock();
        }
        g_fileLock.unlock();
    }
} g_exitWriter;

} // namespace

bool Open(const std::wstring& path, const std::string& header, const std::string& session) {
    std::lock_guard<std::mutex> fileLock(g_fileLock);
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_opened) return g_openResult;
    g_opened = true;
    // The previous session's log is kept as <name>.old.txt (replacing the one before); none yet or locked: truncated as before.
    // Still open for writing (a second game process, or one still exiting): the probe fails and nothing is moved, so that
    // process keeps writing its own log and this one's create fails as before
    const HANDLE probe = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (probe != INVALID_HANDLE_VALUE) {
        CloseHandle(probe);
        std::wstring old = path;
        const size_t dot = old.find_last_of(L'.'), name = old.find_last_of(L"\\/") + 1; // (npos + 1 = 0: no folder)
        old.insert(dot != std::wstring::npos && dot > name ? dot : old.size(), L".old");
        if (MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) Archive(old);
    }
    g_file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file == INVALID_HANDLE_VALUE) {
        g_queue.clear();
        return g_openResult = false;
    }
    SYSTEMTIME t{};
    GetLocalTime(&t);
    // (the first line stays as it was: Apex Launcher and older tools read the start time from it)
    char first[160];
    std::snprintf(first, sizeof first, APEX_PRODUCT_NAME " Log - started %04u-%02u-%02u %02u:%02u:%02u\r\n",
                  t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_queue.insert(0, std::string(first) + header + "------------------------------------------------------------\r\n");
    g_day.store(t.wYear * 10000u + t.wMonth * 100u + t.wDay, std::memory_order_relaxed);
    strncpy_s(g_session, session.c_str(), _TRUNCATE);
    g_openTick = GetTickCount64();
    WriteQueueLocked();
    if (HANDLE wake = CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        if (HANDLE thread = CreateThread(nullptr, 0, WriterThread, wake, 0, nullptr)) {
            CloseHandle(thread);
            g_wake = wake;
        } else {
            CloseHandle(wake); // no writer thread: every line is written at once
        }
    }
    return g_openResult = true;
}

void Close() {
    std::lock_guard<std::mutex> fileLock(g_fileLock);
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_wake) {
        SetEvent(g_wake); // the thread wakes, writes nothing new and closes its event; never waited for (DllMain)
        g_wake = nullptr;
    }
    WriteQueueLocked();
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
}

void SetVerbose(bool on) { g_verbose.store(on, std::memory_order_relaxed); }
void Crashed() { g_crashed.store(true); }
bool Verbose() noexcept { return g_verbose.load(std::memory_order_relaxed); }

size_t CopyRecent(char* out, size_t cap, int lines) noexcept {
    if (!out || cap == 0) return 0;
    size_t used = 0;
    const uint32_t end = g_recentNext.load(std::memory_order_acquire);
    const uint32_t n = std::min<uint32_t>(end, static_cast<uint32_t>(std::clamp(lines, 0, kRecent)));
    for (uint32_t i = end - n; i != end; ++i) {
        const char* line = g_recent[i % kRecent];
        const size_t len = strnlen(line, kRecentChars - 1);
        if (used + len + 3 > cap) break;
        std::memcpy(out + used, line, len);
        used += len;
        out[used++] = '\r';
        out[used++] = '\n';
    }
    out[used] = 0;
    return used;
}

bool DebugOn() noexcept { return g_verbose.load(std::memory_order_relaxed) || IsDebuggerPresent(); }

namespace {
void WriteLine(Level level, const std::string& text, const std::source_location& where) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char prefix[64];
    std::snprintf(prefix, sizeof prefix, "%02u:%02u:%02u.%03u [%s] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, LevelName(level));
    std::string line = prefix;
    line += text;
    // Where an error came from, and on which thread; in detailed logging every line names its thread
    const bool verbose = g_verbose.load(std::memory_order_relaxed);
    if (level >= Level::Error || level == Level::Debug) {
        char loc[160];
        std::snprintf(loc, sizeof loc, " (%s:%u, thread %lu)", BaseName(where.file_name()), static_cast<unsigned>(where.line()), GetCurrentThreadId());
        line += loc;
    } else if (verbose) {
        char loc[32];
        std::snprintf(loc, sizeof loc, " (thread %lu)", GetCurrentThreadId());
        line += loc;
    }
    line += "\r\n";
    if (level == Level::Debug && !verbose) { OutputDebugStringA(line.c_str()); return; }
    // A new day starts with its date (the times alone would read as going back after midnight); checked only for a line that
    // is written, so a debug line left out cannot take the date with it
    const uint32_t day = t.wYear * 10000u + t.wMonth * 100u + t.wDay;
    if (uint32_t was = g_day.load(std::memory_order_relaxed); was && was != day && g_day.compare_exchange_strong(was, day)) {
        char date[48];
        std::snprintf(date, sizeof date, "------ %04u-%02u-%02u ------\r\n", t.wYear, t.wMonth, t.wDay);
        line.insert(0, date);
    }
    OutputDebugStringA(line.c_str());

    bool writeNow;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        Remember(line);
        if (!g_opened) { // before Open: keep it (bounded)
            if (g_queue.size() + line.size() <= kMaxEarlyBytes) g_queue += line;
            return;
        }
        if (g_file == INVALID_HANDLE_VALUE) return;
        g_queue += line;
        writeNow = level >= Level::Warning || !g_wake || g_queue.size() >= kMaxQueuedBytes;
    }
    if (!writeNow) return;
    // Once g_fileLock is ours, any write that took this line first has finished
    std::lock_guard<std::mutex> fileLock(g_fileLock);
    WriteQueue();
}
} // namespace

void Write(Level level, const std::string& text, const std::source_location& where) noexcept {
    // 07/10, players' Runtime Error: logging runs inside game hooks and when memory is low; a line that cannot be built or
    // queued (bad_alloc, a mutex error) is dropped instead of escaping into the game
    try {
        WriteLine(level, text, where);
    } catch (...) {
    }
}

} // namespace ApexLog
