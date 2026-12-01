// The play session's name and the log header (see apex_session.h).
#include "apex_session.h"
#include "apex_version.h"
#include <windows.h>
#include <cstdio>
#include <cwctype>
#include <format>
#include <mutex>

namespace ApexSession {
namespace {

std::once_flag g_once;
std::string g_id;
bool g_fromLauncher = false;
uint64_t g_startTick = 0;
uint64_t g_startFileTime = 0;

// A name from outside is used only when it looks like one: letters, digits and dashes, 4 to 40 of them
bool Valid(const std::wstring& s) {
    if (s.size() < 4 || s.size() > 40) return false;
    for (wchar_t c : s)
        if (!(iswalnum(c) || c == L'-')) return false;
    return true;
}

std::string Narrow(const std::wstring& s) {
    std::string out;
    for (wchar_t c : s) out += static_cast<char>(c); // (letters, digits and dashes only: Valid)
    return out;
}

// -apexSession:<id> on the command line (the EA app passes its cmdParams on, not the environment)
std::wstring FromCommandLine() {
    const std::wstring line = GetCommandLineW();
    std::wstring lower = line;
    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
    const size_t at = lower.find(L"-apexsession:");
    if (at == std::wstring::npos) return {};
    size_t i = at + 13, end = i;
    while (end < line.size() && (iswalnum(line[end]) || line[end] == L'-')) ++end;
    return line.substr(i, end - i);
}

void Init() {
    g_startTick = GetTickCount64();
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    g_startFileTime = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    wchar_t env[64] = {};
    std::wstring given;
    if (GetEnvironmentVariableW(L"APEX_SESSION", env, 64) > 0 && Valid(env)) given = env;
    else if (const std::wstring cmd = FromCommandLine(); Valid(cmd)) given = cmd;
    if (!given.empty()) {
        g_id = Narrow(given);
        g_fromLauncher = true;
        return;
    }
    SYSTEMTIME t{};
    GetLocalTime(&t);
    // (the pid and the tick make it unique enough on one PC: two games never start in the same second with the same pid)
    const unsigned tail = (GetCurrentProcessId() * 2654435761u ^ static_cast<unsigned>(g_startTick)) & 0xFFFF;
    g_id = std::format("G-{:04}{:02}{:02}-{:02}{:02}{:02}-{:04X}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, tail);
}

void Ensure() { std::call_once(g_once, Init); }

} // namespace

const std::string& Id() {
    Ensure();
    return g_id;
}
bool FromLauncher() {
    Ensure();
    return g_fromLauncher;
}
uint64_t StartedFileTime() {
    Ensure();
    return g_startFileTime;
}
uint64_t UptimeMs() {
    Ensure();
    return GetTickCount64() - g_startTick;
}

std::string Duration(uint64_t ms) {
    const uint64_t s = ms / 1000, m = s / 60, h = m / 60;
    if (h > 0) return std::format("{} h {:02} min", h, m % 60);
    if (m > 0) return std::format("{} min {:02} s", m, s % 60);
    return std::format("{} s", s);
}

std::string LogHeader() {
    Ensure();
    SYSTEMTIME local{}, utc{};
    GetLocalTime(&local);
    GetSystemTime(&utc);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* base = exe;
    for (const wchar_t* p = exe; *p; ++p)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    std::string exeName;
    for (const wchar_t* p = base; *p; ++p) exeName += *p < 128 ? static_cast<char>(*p) : '?';
    // Windows' own build, read from the kernel (GetVersionEx answers for the game's compatibility mode)
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{sizeof v};
    if (auto rtl = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) rtl(&v);
    MEMORYSTATUSEX mem{sizeof mem};
    GlobalMemoryStatusEx(&mem);
    // a 32-bit process on 64-bit Windows: 4 GB of address space when the exe is large-address-aware, 2 GB otherwise
    const uint64_t va = mem.ullTotalVirtual >> 20;
    return std::format(
        "Session      {}{}\r\n"
        "Started      {:04}-{:02}-{:02} {:02}:{:02}:{:02} local, {:04}-{:02}-{:02} {:02}:{:02}:{:02} UTC\r\n"
        "Process      {}, pid {}\r\n"
        "Version      " APEX_PRODUCT_NAME " " APEX_VERSION_STRING "\r\n"
        "Windows      {}.{}.{}\r\n"
        "Memory       {} MB RAM, {} MB free; game address space {} MB{}\r\n",
        g_id, g_fromLauncher ? " (started by Apex Launcher)" : " (the game was started without Apex Launcher)", local.wYear, local.wMonth, local.wDay, local.wHour,
        local.wMinute, local.wSecond, utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, exeName, GetCurrentProcessId(),
        v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, mem.ullTotalPhys >> 20, mem.ullAvailPhys >> 20, va,
        va < 3000 ? " (not large-address-aware: the game will run out of memory early)" : "");
}

} // namespace ApexSession
