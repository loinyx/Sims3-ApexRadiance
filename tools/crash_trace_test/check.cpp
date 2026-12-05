// Offline checks of the crash report's tracing (framework/crash_report.cpp):
//  - ReturnAddress: a value after a direct call names its target; after a call through a pointer it is a return address
//    without one; a function's own first byte is not;
//  - PlausibleObject: null and a live C++ object pass; a block of other data, an unaligned or a low pointer do not;
//  - NoteBadObject: logs the kind, the pointer and the calls, and keeps the line for the report;
//  - the report text: the stack section marks return addresses with their arguments, and the data an argument points to
//    is written, with the last bad object.
//  - ThreadStack: a thread blocked in a wait is read (its stack names the waiting module) and runs on afterwards.
// Read-only apart from one text file in %TEMP%; prints to stdout, returns non-zero on any failure.
#include "../../framework/crash_report.cpp"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

std::string g_logged;
void ApexLog::Write(Level, const std::string& text, const std::source_location&) noexcept { g_logged += text + "\n"; }
void ApexLog::Crashed() {}
size_t ApexLog::CopyRecent(char* out, size_t cap, int) noexcept { return out && cap ? (out[0] = 0, 0) : 0; }
const std::wstring& ApexPaths::ApexDirectory() { static std::wstring d; return d; }
const std::string& ApexSession::Id() { static std::string id = "S-test"; return id; }
uint64_t ApexSession::UptimeMs() { return 1000; }
uintptr_t GameAddr::Get(GameAddr::Id) { return 0; } // (no game here: the report leaves the script stack out)

namespace {
int g_checks = 0, g_failures = 0;
void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok) g_failures++, std::printf("FAIL: %s\n", what);
}

__declspec(noinline) uintptr_t Callee() { return reinterpret_cast<uintptr_t>(_ReturnAddress()); }
__declspec(noinline) void BlockedHere(HANDLE go) { WaitForSingleObject(go, 10000); }
uintptr_t (*volatile g_viaPointer)() = Callee;

struct Live {
    virtual ~Live() = default;
    virtual int Value() { return 1; }
};

} // namespace

// The report is written from inside a real call that got a pointer to a block of data as its argument (as the filter
// runs below the crash: the frames above the captured ESP stay as they were). Outside the unnamed namespace and used, so
// the optimizer keeps the stack argument.
std::string WriteFrom(CONTEXT& c);
const void* volatile g_seen = nullptr;
extern "C" __declspec(noinline) void __cdecl ReportInside(std::string* out, const void* object) {
    CONTEXT c = {};
    RtlCaptureContext(&c);
    g_seen = object;
    *out = WriteFrom(c);
}

namespace {
__declspec(noinline) std::string ReportWith(const void* object) {
    std::string text;
    ReportInside(&text, object);
    return text;
}
} // namespace

std::string WriteFrom(CONTEXT& c) {
    EXCEPTION_RECORD er = {};
    er.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
    er.ExceptionAddress = reinterpret_cast<PVOID>(static_cast<uintptr_t>(c.Eip));
    er.NumberParameters = 2;
    EXCEPTION_POINTERS ep = {&er, &c};
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    wcscpy_s(CrashReport::g_textPath, (std::wstring(tmp) + L"apex_crash_trace_check.txt").c_str());
    if (!CrashReport::WriteText(&ep)) return "";
    std::ifstream f(CrashReport::g_textPath);
    std::stringstream s;
    s << f.rdbuf();
    DeleteFileW(CrashReport::g_textPath);
    return s.str();
}

int main() {
    using namespace CrashReport;
    uintptr_t target = 1;
    const uintptr_t direct = Callee();
    Check(ReturnAddress(direct, &target) && target == reinterpret_cast<uintptr_t>(&Callee), "a direct call's return address names its target");
    const uintptr_t indirect = g_viaPointer();
    Check(ReturnAddress(indirect, &target) && target == 0, "a call through a pointer is a return address without a target");
    Check(!ReturnAddress(reinterpret_cast<uintptr_t>(&Callee), &target), "a function's first byte is not a return address");

    Live live;
    unsigned char* dxt = static_cast<unsigned char*>(HeapAlloc(GetProcessHeap(), 0, 64)); // (a heap block: images are left out)
    for (int i = 0; i < 64; i++) dxt[i] = static_cast<unsigned char>(0x30 + i * 7); // (texture blocks, as in the 2026-12-02 dump)
    Check(PlausibleObject(nullptr), "null passes");
    Check(PlausibleObject(&live) && PlausibleObject(&live), "a live object passes, also from the remembered vtable");
    Check(!PlausibleObject(dxt), "a block of other data does not");
    Check(!PlausibleObject(reinterpret_cast<const void*>(0x555495EF)), "an unaligned pointer does not");
    Check(!PlausibleObject(reinterpret_cast<const void*>(0x200)), "a pointer below 64 KB does not");
    Check(!PlausibleObject(reinterpret_cast<const void*>(0xEEEFF0CF)), "the 2026-12-05 floor piece's declaration does not (refused, its draws skipped)");

    g_logged.clear();
    NoteBadObject("vertex declaration", dxt, 0, _ReturnAddress());
    Check(g_logged.find("vertex declaration") != std::string::npos && g_logged.find("not a live object") != std::string::npos &&
              g_logged.find("seen 1 time") != std::string::npos,
          "a bad object is logged with its kind and count");
    Check(std::strstr(g_lastBadObject, "vertex declaration") != nullptr, "and kept for the report");

    char hex[16];
    std::snprintf(hex, sizeof hex, "%08X:", static_cast<unsigned>(reinterpret_cast<uintptr_t>(dxt)));
    const std::string text = ReportWith(dxt);
    Check(text.find(" ret") != std::string::npos && text.find("; args ") != std::string::npos, "the report marks return addresses with their arguments");
    Check(text.find("Data at the registers") != std::string::npos && text.find(hex) != std::string::npos, "the report shows the data an argument points to");
    Check(text.find("Last object the game passed to the device that was not one") != std::string::npos, "the report carries the last bad object");
    if (g_failures) std::printf("%s\n", text.c_str());

    // ThreadStack: a thread blocked in a wait (as a frozen render thread in a driver call) is read and goes on afterwards
    static HANDLE go = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    static volatile LONG done = 0;
    const HANDLE blocked = CreateThread(nullptr, 0, [](LPVOID) -> DWORD { BlockedHere(go); InterlockedExchange(&done, 1); return 0; }, nullptr, 0, nullptr);
    Sleep(200);
    const std::string stack = ThreadStack(GetThreadId(blocked));
    Check(ThreadStack(GetCurrentThreadId()).empty() && ThreadStack(0).empty(), "the calling thread's own stack is not read");
    Check(stack.find("crash_trace_checks.exe+0x") != std::string::npos && stack.find(" < ") != std::string::npos,
          "a blocked thread's stack names the module that waits, nearest first");
    SetEvent(go);
    Check(WaitForSingleObject(blocked, 5000) == WAIT_OBJECT_0 && done == 1, "the thread runs on after it was read");
    std::printf("blocked thread: %s\n", stack.c_str());

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
