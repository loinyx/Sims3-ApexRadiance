// Crash report (see crash_report.h).
#include "crash_report.h"
#include "gpu_trace.h"
#include "apex_paths.h"
#include "apex_log.h"
#include "apex_session.h"
#include "apex_version.h"
#include "build_flavor.h"
#include "game_addresses.h"
#include <windows.h>
#include <dbghelp.h>
#include <intrin.h>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <vector>
#include <mutex>

namespace CrashReport {
namespace {

using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
                                          PMINIDUMP_CALLBACK_INFORMATION);

LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;
PVOID g_veh = nullptr; // the RecordThrow registration, removed on FreeLibrary
MiniDumpWriteDumpFn g_writeDump = nullptr;
wchar_t g_textPath[MAX_PATH] = {};
wchar_t g_dumpPath[MAX_PATH] = {};
// This session's copies in Crashes\ (a crash in a later session does not write over them), its name and start
wchar_t g_keepText[MAX_PATH] = {};
wchar_t g_keepDump[MAX_PATH] = {};
char g_sessionId[48] = {};
ULONGLONG g_sessionStartTick = 0;
char g_recentLines[64 * 242] = {}; // the log's last lines, copied at the crash (static: no allocation then)
char g_lastBadObject[1200] = {};   // the last object the game passed to the device that was not one (NoteBadObject)
constexpr size_t kKeepCrashes = 10;
std::atomic<bool> g_installed{false};
std::atomic<LONG> g_written{0};
thread_local int t_depth = 0;
constexpr DWORD kAbortCode = 0xE0415058; // 'APX' + E0: an abort reported by Apex's runtime (ReportAbort), not a hardware exception

// Apex's own image (07/10, players' Runtime Error): tells whether a C++ exception was thrown by Apex's code
uintptr_t g_selfBase = 0;
uintptr_t g_selfEnd = 0;
constexpr DWORD kCppExceptionCode = 0xE06D7363; // 'msc' + E0: an MSVC throw

// The last C++ exception thrown on this thread, recorded first-chance by a vectored handler (no heap, plain stores). A
// terminate()/abort() from an exception that left a noexcept function (a std::thread body, ...) never reaches the filter,
// and by then the exception record is gone: this is what the report prints for those.
thread_local ULONG_PTR t_lastThrowInfo = 0;
thread_local char t_lastWhat[160] = {};

// The feature line: two fixed buffers, the reader takes the last complete one
char g_features[2][1024] = {};
std::atomic<int> g_featuresCurrent{0};
std::mutex g_featuresLock;

struct Out {
    HANDLE file;
    void Write(const char* s) {
        DWORD n = 0;
        WriteFile(file, s, static_cast<DWORD>(std::strlen(s)), &n, nullptr);
    }
};

// "ADDRESS Module+0xOFFSET" for an address inside a loaded image, "ADDRESS (private memory)" otherwise; false when it
// is not committed memory. The base comes from VirtualQuery (no loader lock), the name from GetModuleFileNameW.
bool Describe(uintptr_t addr, char* out, size_t size, bool* executable = nullptr) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    if (executable)
        *executable = (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
    if (mbi.Type != MEM_IMAGE || !mbi.AllocationBase) {
        std::snprintf(out, size, "%08X (%s memory)", static_cast<unsigned>(addr), mbi.Type == MEM_PRIVATE ? "private" : "mapped");
        return true;
    }
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(static_cast<HMODULE>(mbi.AllocationBase), path, MAX_PATH);
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    char name[MAX_PATH] = {};
    WideCharToMultiByte(CP_UTF8, 0, base, -1, name, sizeof name, nullptr, nullptr);
    std::snprintf(out, size, "%08X %s+0x%X", static_cast<unsigned>(addr), name[0] ? name : "?",
                  static_cast<unsigned>(addr - reinterpret_cast<uintptr_t>(mbi.AllocationBase)));
    return true;
}

bool Readable(uintptr_t addr, size_t n) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return addr + n <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

bool InSelf(uintptr_t addr) { return g_selfBase && addr >= g_selfBase && addr < g_selfEnd; }

// A stack value that is a return address: the bytes before it are a call (E8 rel32, or FF /2 through a register or
// memory). target: the rel32 call's destination, else 0. Read only when readable: the caller checked v is code.
bool ReturnAddress(uintptr_t v, uintptr_t* target) {
    *target = 0;
    if (v < 0x10007 || !Readable(v - 7, 7)) return false;
    const auto* b = reinterpret_cast<const BYTE*>(v);
    if (b[-5] == 0xE8) {
        *target = v + static_cast<uintptr_t>(*reinterpret_cast<const int32_t*>(b - 4));
        return true;
    }
    const auto ff2 = [](BYTE op, BYTE modrm) { return op == 0xFF && (modrm & 0x38) == 0x10; };
    if (ff2(b[-2], b[-1]) && (b[-1] & 0xC0) == 0xC0) return true;                                   // call reg
    if (ff2(b[-2], b[-1]) && (b[-1] & 0xC0) == 0x00 && (b[-1] & 7) != 4 && (b[-1] & 7) != 5) return true; // call [reg]
    if (ff2(b[-3], b[-2]) && (b[-2] & 0xC7) == 0x04) return true;                                   // call [reg+reg*s]
    if (ff2(b[-3], b[-2]) && (b[-2] & 0xC0) == 0x40 && (b[-2] & 7) != 4) return true;               // call [reg+d8]
    if (ff2(b[-4], b[-3]) && (b[-3] & 0xC0) == 0x40 && (b[-3] & 7) == 4) return true;               // call [reg+reg*s+d8]
    if (ff2(b[-6], b[-5]) && ((b[-5] & 0xC0) == 0x80 || (b[-5] & 0xC7) == 0x05) && (b[-5] & 7) != 4) return true; // [reg+d32], [abs]
    if (ff2(b[-7], b[-6]) && (b[-6] & 0xC0) == 0x80 && (b[-6] & 7) == 4) return true;               // call [reg+reg*s+d32]
    return false;
}

// "  1A2B3C40: 00000000 ... (32 bytes)" for a pointer to readable data outside the loaded images (an object, a buffer)
bool WriteBytesAt(Out& o, uintptr_t p) {
    if (p < 0x10000 || !Readable(p, 32)) return false;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(p), &mbi, sizeof mbi) || mbi.Type == MEM_IMAGE) return false;
    const DWORD* w = reinterpret_cast<const DWORD*>(p);
    static char line[160];
    std::snprintf(line, sizeof line, "  %08X: %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX\r\n", static_cast<unsigned>(p), w[0], w[1], w[2], w[3], w[4], w[5],
                  w[6], w[7]);
    o.Write(line);
    return true;
}

// MSVC x86 throw metadata (the pointers are absolute on x86): ThrowInfo -> CatchableTypeArray -> CatchableType ->
// TypeDescriptor, whose name is the decorated type (".?AVbad_alloc@std@@").
struct TypeDescriptorX86 {
    const void* vftable;
    void* spare;
    char name[1];
};
struct CatchableTypeX86 {
    unsigned properties;
    const TypeDescriptorX86* type;
    int mdisp, pdisp, vdisp; // where this base lies in the thrown object (pdisp -1: not through a virtual base)
};
struct CatchableTypeArrayX86 {
    int count;
    const CatchableTypeX86* types[1];
};
struct ThrowInfoX86 {
    unsigned attributes;
    const void* unwind;
    const void* forwardCompat;
    const CatchableTypeArrayX86* catchables;
};

// The thrown type's decorated name (false when the metadata cannot be read) and the offset of its std::exception base in
// the thrown object (-1: none, or behind a virtual base). Under SEH: the ThrowInfo pointer comes from a broken process.
bool ReadThrowType(ULONG_PTR throwInfo, char* out, size_t size, int* stdOffset) {
    out[0] = 0;
    if (stdOffset) *stdOffset = -1;
    __try {
        const auto* ti = reinterpret_cast<const ThrowInfoX86*>(throwInfo);
        if (!ti || !ti->catchables || ti->catchables->count <= 0) return false;
        const int n = ti->catchables->count < 32 ? ti->catchables->count : 32;
        for (int i = 0; i < n; i++) {
            const CatchableTypeX86* ct = ti->catchables->types[i];
            if (!ct || !ct->type) continue;
            if (i == 0) strncpy_s(out, size, ct->type->name, _TRUNCATE);
            if (stdOffset && ct->pdisp == -1 && std::strcmp(ct->type->name, ".?AVexception@std@@") == 0) *stdOffset = ct->mdisp;
        }
        return out[0] != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
        return false;
    }
}

// what() of a std::exception thrown by Apex's own runtime (same class layout as this module), copied under SEH
void ReadWhat(ULONG_PTR object, char* out, size_t size) {
    out[0] = 0;
    __try {
        const char* w = reinterpret_cast<const std::exception*>(object)->what();
        if (w) strncpy_s(out, size, w, _TRUNCATE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
    }
}

// what() only when the exception is a std::exception thrown by Apex's code (another module's class layout is unknown)
void ReadApexWhat(ULONG_PTR throwInfo, ULONG_PTR object, char* out, size_t size) {
    out[0] = 0;
    char raw[256];
    int offset = -1;
    if (InSelf(throwInfo) && ReadThrowType(throwInfo, raw, sizeof raw, &offset) && offset >= 0) ReadWhat(object + static_cast<ULONG_PTR>(offset), out, size);
}

// "std::bad_alloc" from ".?AVbad_alloc@std@@" for plain names; anything fancier (templates) stays decorated
void PrettyType(const char* decorated, char* out, size_t size) {
    strncpy_s(out, size, decorated, _TRUNCATE);
    if (std::strncmp(decorated, ".?AV", 4) != 0 && std::strncmp(decorated, ".?AU", 4) != 0) return;
    const char* body = decorated + 4;
    const char* end = std::strstr(body, "@@");
    if (!end || end - body >= 200) return;
    for (const char* p = body; p < end; ++p)
        if (*p == '?' || *p == '$') return;
    const char* parts[16];
    size_t lens[16];
    int count = 0;
    for (const char* p = body; p < end;) {
        if (count == 16) return;
        const char* at = p;
        while (at < end && *at != '@') at++;
        parts[count] = p;
        lens[count++] = static_cast<size_t>(at - p);
        p = at + 1;
    }
    char buf[256] = {};
    size_t len = 0;
    for (int i = count - 1; i >= 0; i--) {
        if (len + lens[i] + 3 >= sizeof buf) return;
        std::memcpy(buf + len, parts[i], lens[i]);
        len += lens[i];
        if (i) {
            std::memcpy(buf + len, "::", 2);
            len += 2;
        }
    }
    buf[len] = 0;
    strncpy_s(out, size, buf, _TRUNCATE);
}

// "<label>: std::bad_alloc ("bad allocation"), type info at ApexRadiance.asi+0x..., thrown by Apex Radiance's code"
void WriteCppException(Out& o, ULONG_PTR throwInfo, const char* what, const char* label) {
    char line[900], raw[256], pretty[256], where[400];
    if (!ReadThrowType(throwInfo, raw, sizeof raw, nullptr)) std::snprintf(raw, sizeof raw, "(type not readable)");
    PrettyType(raw, pretty, sizeof pretty);
    if (!Describe(throwInfo, where, sizeof where)) std::snprintf(where, sizeof where, "%08X (not mapped)", static_cast<unsigned>(throwInfo));
    const bool hasWhat = what && what[0];
    std::snprintf(line, sizeof line, "%s: %s%s%s%s, type info at %s (%s)\r\n", label, pretty, hasWhat ? " (\"" : "", hasWhat ? what : "", hasWhat ? "\")" : "", where,
                  InSelf(throwInfo) ? "thrown by Apex Radiance's code" : "not Apex Radiance's code");
    o.Write(line);
}

// "Namespace.Class.Method" of a MonoMethod* (klass +8, name +0x18; MonoClass name +0x34, namespace +0x38), printable
// ASCII only; false when it cannot be read
bool ScriptMethodName(uintptr_t method, char* out, size_t size) {
    size_t n = 0;
    __try {
        const auto* m = reinterpret_cast<const BYTE*>(method);
        const BYTE* klass = m ? *reinterpret_cast<const BYTE* const*>(m + 8) : nullptr;
        const char* parts[3] = {klass ? *reinterpret_cast<const char* const*>(klass + 0x38) : nullptr,
                                klass ? *reinterpret_cast<const char* const*>(klass + 0x34) : nullptr,
                                m ? *reinterpret_cast<const char* const*>(m + 0x18) : nullptr};
        for (const char* part : parts) {
            if (!part || !part[0]) continue;
            if (n && n + 1 < size) out[n++] = '.';
            for (int i = 0; i < 120 && part[i] >= 0x20 && part[i] < 0x7F && n + 1 < size; i++) out[n++] = part[i];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        n = 0;
    }
    out[n] = 0;
    return n > 0;
}

// The script (Mono interpreter) frames of the crashing thread, innermost first: which game or mod script was running,
// e.g. the method whose native call was empty (a mod's DllImport or internal call with nothing registered behind it:
// players' reports named no script). TEB TLS slot of the interpreter's ThreadContext, +8 the current frame; a frame: [0] parent,
// [1] its RuntimeMethod, whose +8 is the MonoMethod (the walk Sims 3 Modernization logs managed callers with). Under SEH.
void WriteScriptStack(Out& o) {
    const uintptr_t tlsIndexAt = GameAddr::Get(GameAddr::Id::MonoInterpTls);
    if (!tlsIndexAt) return;
    static uintptr_t methods[24];
    int got = 0;
    bool more = false;
    __try {
        const DWORD idx = *reinterpret_cast<const DWORD*>(tlsIndexAt);
        const BYTE* ctx = nullptr;
        // 0 until the interpreter starts (TlsAlloc not run yet): slot 0 belongs to someone else
        if (idx && idx < 64) ctx = reinterpret_cast<const BYTE*>(__readfsdword(0xE10 + idx * 4));
        else if (idx >= 64 && idx < 1088) {
            const auto* ext = reinterpret_cast<const DWORD*>(__readfsdword(0xF94));
            ctx = ext ? reinterpret_cast<const BYTE*>(ext[idx - 64]) : nullptr;
        }
        const auto* f = ctx ? *reinterpret_cast<const uintptr_t* const*>(ctx + 8) : nullptr;
        for (; f && got < 24; f = reinterpret_cast<const uintptr_t*>(f[0])) {
            const auto* info = reinterpret_cast<const BYTE*>(f[1]);
            methods[got++] = info ? *reinterpret_cast<const uintptr_t*>(info + 8) : 0;
        }
        more = f != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        o.Write("Script frames on this thread: not readable\r\n");
        return;
    }
    if (!got) {
        o.Write("Script frames on this thread: none (no game or mod script was running on it)\r\n");
        return;
    }
    o.Write("Script frames on this thread (innermost first: the game's or a mod's script that was running):\r\n");
    static char name[400], line[460];
    for (int i = 0; i < got; i++) {
        if (!ScriptMethodName(methods[i], name, sizeof name)) std::snprintf(name, sizeof name, "(not readable, method %08X)", static_cast<unsigned>(methods[i]));
        std::snprintf(line, sizeof line, "  %s\r\n", name);
        o.Write(line);
    }
    if (more) o.Write("  ...\r\n");
}

bool WriteText(EXCEPTION_POINTERS* ep) {
    HANDLE f = CreateFileW(g_textPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    Out o{f};
    char line[1400], a[400], b[400];
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::snprintf(line, sizeof line, "%s %s (%s) crash report, %04u-%02u-%02u %02u:%02u:%02u.%03u, thread %lu\r\n", APEX_PRODUCT_NAME, APEX_VERSION_STRING,
                  kPublicBuild ? "normal mode" : "developer mode", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                  GetCurrentThreadId());
    o.Write(line);
    {
        const ULONGLONG s = (GetTickCount64() - g_sessionStartTick) / 1000;
        std::snprintf(line, sizeof line, "Session %s, %llu h %02llu min %02llu s after the game started\r\n", g_sessionId[0] ? g_sessionId : "-", s / 3600,
                      s / 60 % 60, s % 60);
        o.Write(line);
    }
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    const CONTEXT* c = ep->ContextRecord;
    const uintptr_t at = reinterpret_cast<uintptr_t>(er->ExceptionAddress);
    if (!Describe(at, a, sizeof a)) std::snprintf(a, sizeof a, "%08X (not mapped)", static_cast<unsigned>(at));
    std::snprintf(line, sizeof line, "Exception %08lX at %s", er->ExceptionCode, a);
    o.Write(line);
    if (er->ExceptionCode == kAbortCode) {
        static const char* const kReasons[] = {"?", "C++ exception not caught (std::terminate)", "abort()", "pure virtual call", "invalid C runtime parameter"};
        const ULONG_PTR r = er->NumberParameters ? er->ExceptionInformation[0] : 0;
        std::snprintf(line, sizeof line, " (Apex's runtime ended the game: %s; %s)", kReasons[r < 5 ? r : 0],
                      r == 4 ? "Windows Error Reporting follows" : "the \"Runtime Error!\" dialog follows");
        o.Write(line);
    }
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
        std::snprintf(line, sizeof line, ", %s %08X\r\n", er->ExceptionInformation[0] == 8 ? "executing" : (er->ExceptionInformation[0] ? "writing" : "reading"),
                      static_cast<unsigned>(er->ExceptionInformation[1]));
    else std::snprintf(line, sizeof line, "\r\n");
    o.Write(line);
    // 07/10, players' Runtime Error: name the C++ exception (the thrown type, and whether Apex's code threw it)
    if (er->ExceptionCode == kCppExceptionCode && er->NumberParameters >= 3) {
        char what[160];
        ReadApexWhat(er->ExceptionInformation[2], er->ExceptionInformation[1], what, sizeof what);
        WriteCppException(o, er->ExceptionInformation[2], what, "C++ exception");
    } else if (er->ExceptionCode == kAbortCode && t_lastThrowInfo) {
        WriteCppException(o, t_lastThrowInfo, t_lastWhat, "Last C++ exception thrown on this thread");
    }
    std::snprintf(line, sizeof line, "EAX %08lX EBX %08lX ECX %08lX EDX %08lX ESI %08lX EDI %08lX EBP %08lX ESP %08lX EIP %08lX\r\n", c->Eax, c->Ebx, c->Ecx, c->Edx,
                  c->Esi, c->Edi, c->Ebp, c->Esp, c->Eip);
    o.Write(line);
    // registers that point into code (a call through a register, a this pointer's vtable ...)
    const DWORD regs[] = {c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp};
    const char* names[] = {"EAX", "EBX", "ECX", "EDX", "ESI", "EDI", "EBP"};
    for (int i = 0; i < 7; i++) {
        bool exec = false;
        if (Describe(regs[i], b, sizeof b, &exec) && exec) {
            std::snprintf(line, sizeof line, "  %s -> %s\r\n", names[i], b);
            o.Write(line);
        }
    }
    const int cur = g_featuresCurrent.load(std::memory_order_acquire);
    std::snprintf(line, sizeof line, "Apex features on: %s\r\n", g_features[cur][0] ? g_features[cur] : "(not recorded yet)");
    o.Write(line);
    WriteScriptStack(o);
    // The stack: every value that points into a module's code, with its position. A return address (a call before it) is
    // marked "ret", with the call's target when it is direct and the four words after it: the arguments of that call
    // (2026-12-02: the game's late floor draw passed a freed declaration, read only by decoding these by hand). Values
    // left by earlier calls are on the stack too: the frames nearest ESP are the crash's.
    o.Write("Stack values pointing into code (ESP+offset: address module+offset; ret = after a call, with its arguments):\r\n");
    const uintptr_t sp = c->Esp;
    int shown = 0, rets = 0;
    static uintptr_t argPtrs[32]; // (static: a stack overflow leaves the filter about a page; one writer, g_written)
    int argN = 0;
    for (uintptr_t off = 0; off < 0x4000 && shown < 96; off += 4) {
        const uintptr_t p = sp + off;
        if ((off == 0 || (p & 0xFFF) == 0) && !Readable(p, 4)) break;
        const uintptr_t v = *reinterpret_cast<const uintptr_t*>(p);
        bool exec = false;
        if (v < 0x10000 || !Describe(v, b, sizeof b, &exec) || !exec) continue;
        uintptr_t target = 0;
        if (ReturnAddress(v, &target) && Readable(p + 4, 16)) {
            const DWORD* args = reinterpret_cast<const DWORD*>(p + 4);
            static char to[400];
            to[0] = 0;
            if (target && Describe(target, a, sizeof a)) std::snprintf(to, sizeof to, ", called %s", a);
            std::snprintf(line, sizeof line, "  +%04X: %s ret%s; args %08lX %08lX %08lX %08lX\r\n", static_cast<unsigned>(off), b, to, args[0], args[1], args[2],
                          args[3]);
            if (rets++ < 8)
                for (int i = 0; i < 4 && argN < 32; i++) argPtrs[argN++] = args[i];
        } else {
            std::snprintf(line, sizeof line, "  +%04X: %s\r\n", static_cast<unsigned>(off), b);
        }
        o.Write(line);
        shown++;
    }
    // Raw words at ESP (the first 32), for the case where the return address itself is the garbage
    o.Write("Raw stack at ESP:\r\n");
    for (uintptr_t off = 0; off < 0x80; off += 0x20) {
        if (!Readable(sp + off, 0x20)) break;
        const DWORD* w = reinterpret_cast<const DWORD*>(sp + off);
        std::snprintf(line, sizeof line, "  +%02X: %08lX %08lX %08lX %08lX %08lX %08lX %08lX %08lX\r\n", static_cast<unsigned>(off), w[0], w[1], w[2], w[3], w[4], w[5], w[6],
                      w[7]);
        o.Write(line);
    }
    // What the registers and the nearest calls' arguments point to (an object's first fields: a vtable, a freed block
    // filled with other data); images left out
    o.Write("Data at the registers and the nearest calls' arguments (first 32 bytes):\r\n");
    {
        static uintptr_t seen[48];
        int n = 0, written = 0;
        const auto Show = [&](uintptr_t p) {
            for (int i = 0; i < n; i++)
                if (seen[i] == p) return;
            if (n < 48) seen[n++] = p;
            if (written < 24 && WriteBytesAt(o, p)) written++;
        };
        for (DWORD r : regs) Show(r);
        for (int i = 0; i < argN; i++) Show(argPtrs[i]);
    }
    if (g_lastBadObject[0]) {
        o.Write("Last object the game passed to the device that was not one:\r\n  ");
        o.Write(g_lastBadObject);
        o.Write("\r\n");
    }
    // What Apex logged just before (the log file may not have them yet: Info lines are written every half second)
    if (ApexLog::CopyRecent(g_recentLines, sizeof g_recentLines, 50)) {
        o.Write("Last log lines:\r\n");
        o.Write(g_recentLines);
    }
    o.Write(g_writeDump ? "Minidump: ApexRadiance_Crash.dmp\r\n" : "Minidump: not written (dbghelp.dll not available)\r\n");
    FlushFileBuffers(f);
    CloseHandle(f);
    return true;
}

bool WriteDump(EXCEPTION_POINTERS* ep) {
    if (!g_writeDump) return false;
    HANDLE f = CreateFileW(g_dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    MINIDUMP_EXCEPTION_INFORMATION mei = {};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;
    const MINIDUMP_TYPE type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory | MiniDumpWithThreadInfo |
                                                          MiniDumpWithFullMemoryInfo); // the region list (a few KB): who held the address space
    const BOOL ok = g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), f, type, &mei, nullptr, nullptr);
    CloseHandle(f);
    return ok != FALSE;
}

void WriteReport(EXCEPTION_POINTERS* ep) {
    GpuTrace::Crashed(); // the report says it: not reported again as a hang at the next start
    ApexLog::Crashed();
    // (only what this crash wrote is kept under the session's name: a file left from an earlier crash is not)
    bool text = false, dump = false;
    __try {
        text = WriteText(ep);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        dump = WriteDump(ep);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (text && g_keepText[0]) CopyFileW(g_textPath, g_keepText, FALSE);
    if (dump && g_keepDump[0]) CopyFileW(g_dumpPath, g_keepDump, FALSE);
}

// ---- Apex's own runtime aborts (07/10, players: "Microsoft Visual C++ Runtime Library: Runtime Error! ... terminate it in an
// unusual way" with an empty "Program:"). Apex links its C runtime statically, so an exception that escapes Apex's code
// (std::terminate), an abort(), a pure virtual call or a bad CRT parameter inside Apex ends in that dialog, never in the
// exception filter above. These handlers belong to Apex's runtime only (the game's own msvcr aborts never reach them), so a
// report written here means the abort came from Apex; then the runtime goes on as before (its dialog, then the end).
void ReportAbort(DWORD reason) {
    if (g_written.exchange(1) != 0) return;
    CONTEXT ctx = {};
    RtlCaptureContext(&ctx);
    EXCEPTION_RECORD er = {};
    er.ExceptionCode = kAbortCode;
    er.ExceptionAddress = reinterpret_cast<PVOID>(static_cast<uintptr_t>(ctx.Eip));
    er.NumberParameters = 1;
    er.ExceptionInformation[0] = reason; // 1 terminate, 2 abort (SIGABRT), 3 pure virtual call, 4 invalid CRT parameter
    EXCEPTION_POINTERS ep = {&er, &ctx};
    WriteReport(&ep);
}
void __cdecl OnTerminate() {
    ReportAbort(1);
    std::abort();
}
void __cdecl OnAbortSignal(int) { ReportAbort(2); }
void __cdecl OnPureCall() {
    ReportAbort(3);
    std::abort();
}
void __cdecl OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    ReportAbort(4);
    // End the way the runtime's default handler does (_invoke_watson: a fast fail into Windows Error Reporting), not
    // abort(), which would add a "Runtime Error!" dialog this case never showed before (07/10)
    __fastfail(FAST_FAIL_INVALID_ARG);
}

// Apex reads the game's rooms and lots through remembered pointers, under SEH since the game can free them in between. A
// stale one can lead into the page that marks the end of another thread's stack: the read fails and Windows takes the mark
// away, so that thread's stack can no longer grow and its next deeper call ends the game (a player's crash: STATUS_BAD_STACK
// on a thread that only logged a message). A read by Apex's own code gives the mark back.
void RestoreGuardPage(const EXCEPTION_RECORD& er) {
    if (er.NumberParameters < 2 || !InSelf(reinterpret_cast<uintptr_t>(er.ExceptionAddress))) return;
    void* page = reinterpret_cast<void*>(er.ExceptionInformation[1] & ~static_cast<ULONG_PTR>(0xFFF));
    MEMORY_BASIC_INFORMATION mbi = {};
    DWORD old = 0;
    if (!VirtualQuery(page, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return;
    VirtualProtect(page, 1, mbi.Protect | PAGE_GUARD, &old);
}

// First chance, every exception in the process: only C++ throws are recorded, with plain stores, and a guard page Apex
// touched is marked again; then the search goes on untouched. what() is copied only for std::exception types thrown by
// Apex's own runtime (same class layout).
LONG CALLBACK RecordThrow(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* er = ep ? ep->ExceptionRecord : nullptr;
    if (er && er->ExceptionCode == STATUS_GUARD_PAGE_VIOLATION) RestoreGuardPage(*er);
    if (!er || er->ExceptionCode != kCppExceptionCode || er->NumberParameters < 3) return EXCEPTION_CONTINUE_SEARCH;
    t_lastThrowInfo = er->ExceptionInformation[2];
    ReadApexWhat(er->ExceptionInformation[2], er->ExceptionInformation[1], t_lastWhat, sizeof t_lastWhat);
    return EXCEPTION_CONTINUE_SEARCH;
}

void FindSelf() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&FindSelf), &self) ||
        !self)
        return;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(self);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const BYTE*>(self) + dos->e_lfanew);
    g_selfBase = reinterpret_cast<uintptr_t>(self);
    g_selfEnd = g_selfBase + nt->OptionalHeader.SizeOfImage;
}

LONG WINAPI Filter(EXCEPTION_POINTERS* ep) {
    // A filter that took over and chains back to this one would loop: a second entry on the same thread passes
    if (t_depth > 0) return EXCEPTION_CONTINUE_SEARCH;
    struct Depth {
        Depth() { ++t_depth; }
        ~Depth() { --t_depth; }
    } depth;
    if (g_written.exchange(1) == 0 && ep && ep->ExceptionRecord && ep->ContextRecord) WriteReport(ep);
    return g_previous ? g_previous(ep) : EXCEPTION_CONTINUE_SEARCH;
}

// ---- Objects the game hands the device (NoteBadObject) ----
// vtables already seen on an object that passed: a few dozen at most (the runtime's texture, declaration ... classes)
std::atomic<uintptr_t> g_goodVt[64] = {};
std::atomic<uintptr_t> g_badVt[16] = {}; // (and ones that failed: a wrongly flagged object costs no system call per use)
std::atomic<unsigned> g_badNoted{0};

bool ReadWord(uintptr_t p, uintptr_t* out) {
    __try {
        *out = *reinterpret_cast<const uintptr_t*>(p);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InImage(uintptr_t p, bool code) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(p), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE) return false;
    return !code || (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

} // namespace

bool PlausibleObject(const void* object) {
    const uintptr_t p = reinterpret_cast<uintptr_t>(object);
    if (!p) return true;
    uintptr_t vt = 0;
    if (p < 0x10000 || (p & 3) || !ReadWord(p, &vt)) return false;
    for (auto& g : g_goodVt) {
        const uintptr_t v = g.load(std::memory_order_relaxed);
        if (v == vt) return true;
        if (!v) break;
    }
    if (vt < 0x10000 || (vt & 3)) return false;
    for (auto& g : g_badVt)
        if (g.load(std::memory_order_relaxed) == vt) return false;
    // first sight of this vtable: it lies in a module's image and its first entry is code
    uintptr_t first = 0;
    if (!InImage(vt, false) || !ReadWord(vt, &first) || !InImage(first, true)) {
        for (auto& g : g_badVt) {
            uintptr_t empty = 0;
            if (g.compare_exchange_strong(empty, vt, std::memory_order_relaxed) || empty == vt) break;
        }
        return false;
    }
    for (auto& g : g_goodVt) {
        uintptr_t empty = 0;
        if (g.compare_exchange_strong(empty, vt, std::memory_order_relaxed) || empty == vt) break;
    }
    return true;
}

void NoteBadObject(const char* kind, const void* object, unsigned slot, const void* caller) {
    const unsigned n = g_badNoted.fetch_add(1, std::memory_order_relaxed);
    if (n >= 12 && n % 1000 != 0) return; // (the first ones, then one in a thousand: a loop of them stays readable)
    char where[400] = "?", text[1200], frames[700] = "", bytes[120] = "(not readable)";
    if (!Describe(reinterpret_cast<uintptr_t>(caller), where, sizeof where)) std::snprintf(where, sizeof where, "%p", caller);
    void* stack[14] = {};
    const USHORT got = RtlCaptureStackBackTrace(1, 14, stack, nullptr);
    size_t len = 0;
    for (USHORT i = 0; i < got && len + 80 < sizeof frames; i++) {
        char d[400];
        if (!Describe(reinterpret_cast<uintptr_t>(stack[i]), d, sizeof d)) continue;
        const char* m = std::strchr(d, ' '); // (the module+offset part only)
        len += std::snprintf(frames + len, sizeof frames - len, "%s%s", len ? " < " : "", m ? m + 1 : d);
    }
    const uintptr_t p = reinterpret_cast<uintptr_t>(object);
    if (p >= 0x10000 && Readable(p, 16)) {
        const DWORD* w = reinterpret_cast<const DWORD*>(p);
        std::snprintf(bytes, sizeof bytes, "%08lX %08lX %08lX %08lX", w[0], w[1], w[2], w[3]);
    }
    std::snprintf(text, sizeof text, "%s %08X (slot %u) from %s; its first words %s; stack %s; seen %u time(s)", kind, static_cast<unsigned>(p), slot, where, bytes,
                  frames[0] ? frames : "-", n + 1);
    strncpy_s(g_lastBadObject, text, _TRUNCATE);
    LOG_WARNING(std::string("[CrashTrace] The game passed a ") + text + " that is not a live object");
}

namespace {
uintptr_t g_frozenStack[0x1000]; // 16 KB of a frozen thread's stack (ThreadStack: the pump thread only)

// The suspended thread's stack from sp, as far as its committed region goes: a plain copy, no heap or lock (the thread may
// hold the heap's); the number of words copied
size_t CopyStack(uintptr_t sp) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(sp), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    size_t n = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize - sp;
    if (n > sizeof g_frozenStack) n = sizeof g_frozenStack;
    __try {
        std::memcpy(g_frozenStack, reinterpret_cast<const void*>(sp), n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return n / sizeof(uintptr_t);
}

// "module+0xOFFSET" of a Describe text; the whole text for code outside the images (a hook's trampoline)
const char* ModulePart(const char* d) {
    const char* m = std::strchr(d, ' ');
    return m && std::strchr(m, '+') ? m + 1 : d;
}
} // namespace

std::string ThreadStack(unsigned long threadId) {
    if (!threadId || threadId == GetCurrentThreadId()) return {};
    const HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, threadId);
    if (!t) return {};
    CONTEXT c = {};
    c.ContextFlags = CONTEXT_CONTROL;
    bool got = false;
    size_t words = 0;
    if (SuspendThread(t) != static_cast<DWORD>(-1)) {
        got = GetThreadContext(t, &c) != 0; // (also waits until the suspension took effect)
        if (got) words = CopyStack(c.Esp);
        ResumeThread(t);
    }
    CloseHandle(t);
    if (!got) return {};
    char d[400];
    std::string out = Describe(c.Eip, d, sizeof d) ? ModulePart(d) : std::to_string(c.Eip);
    // return addresses only (a call before them): values left by earlier calls are on the stack too, nearest ESP first
    for (size_t i = 0, rets = 0; i < words && rets < 24; ++i) {
        const uintptr_t v = g_frozenStack[i];
        bool exec = false;
        uintptr_t target = 0;
        if (v < 0x10000 || !Describe(v, d, sizeof d, &exec) || !exec || !ReturnAddress(v, &target)) continue;
        out += " < ";
        out += ModulePart(d);
        ++rets;
    }
    return out;
}

void Install() {
    if (g_installed.load()) return;
    const std::wstring dir = ApexPaths::ApexDirectory();
    if (dir.empty() || dir.size() + 32 >= MAX_PATH) return;
    wcscpy_s(g_textPath, (dir + L"ApexRadiance_Crash.txt").c_str());
    wcscpy_s(g_dumpPath, (dir + L"ApexRadiance_Crash.dmp").c_str());
    const std::string& id = ApexSession::Id();
    strncpy_s(g_sessionId, id.c_str(), _TRUNCATE);
    g_sessionStartTick = GetTickCount64() - ApexSession::UptimeMs();
    // Crashes\Crash_<session>.txt/.dmp: the newest kKeepCrashes sessions' reports (by the date in the name: S-/G-yyyymmdd-hhmmss)
    std::error_code ec;
    const std::filesystem::path crashes = std::filesystem::path(dir) / L"Crashes";
    if (std::filesystem::create_directories(crashes, ec), !ec) {
        // (a game restarted by the restart host keeps its session: its report gets its own name, _2, _3, ...)
        std::wstring stem = (crashes / (L"Crash_" + std::wstring(id.begin(), id.end()))).wstring();
        for (int n = 2; std::filesystem::exists(stem + L".txt", ec) && n < 100; ++n)
            stem = (crashes / (L"Crash_" + std::wstring(id.begin(), id.end()) + L"_" + std::to_wstring(n))).wstring();
        if (stem.size() + 5 < MAX_PATH) {
            wcscpy_s(g_keepText, (stem + L".txt").c_str());
            wcscpy_s(g_keepDump, (stem + L".dmp").c_str());
        }
        std::vector<std::filesystem::path> reports;
        for (const auto& e : std::filesystem::directory_iterator(crashes, ec))
            if (e.path().extension() == L".txt") reports.push_back(e.path());
        const auto date = [](const std::filesystem::path& f) { const std::wstring n = f.filename().wstring(); return n.size() > 8 ? n.substr(8) : n; };
        std::sort(reports.begin(), reports.end(), [&](const auto& a, const auto& b) { return date(a) < date(b); });
        for (size_t i = 0; i + kKeepCrashes - 1 < reports.size(); ++i) { // (room for this session's own: kKeepCrashes with it)
            std::filesystem::path dmp = reports[i];
            std::filesystem::remove(reports[i], ec);
            std::filesystem::remove(dmp.replace_extension(L".dmp"), ec);
        }
    }
    if (HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll")) g_writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump"));
    FindSelf();
    g_veh = AddVectoredExceptionHandler(0, RecordThrow); // last in the chain: it records, and marks a touched guard page again
    g_previous = SetUnhandledExceptionFilter(Filter);
    std::set_terminate(OnTerminate);
    std::signal(SIGABRT, OnAbortSignal);
    _set_purecall_handler(OnPureCall);
    _set_invalid_parameter_handler(OnInvalidParameter);
    g_installed.store(true);
}

void ThreadStart() {
    // std::set_terminate is per thread in MSVC's runtime: each Apex thread sets it, so a terminate there is reported as one
    // (07/10, players' Runtime Error) instead of as a plain abort(). Before Install it is set by Install's own thread only.
    std::set_terminate(OnTerminate);
}

void Refresh() {
    if (!g_installed.load()) return;
    const LPTOP_LEVEL_EXCEPTION_FILTER cur = SetUnhandledExceptionFilter(Filter);
    if (cur != Filter) g_previous = cur; // someone set theirs since: it runs after the report
}

void Shutdown() {
    if (g_veh) {
        RemoveVectoredExceptionHandler(g_veh);
        g_veh = nullptr;
    }
    if (g_installed.exchange(false)) { // hand the unhandled filter back if it is still ours
        const LPTOP_LEVEL_EXCEPTION_FILTER cur = SetUnhandledExceptionFilter(g_previous);
        if (cur != Filter) SetUnhandledExceptionFilter(cur); // someone replaced ours since: leave theirs in place
    }
}

void SetFeatureLine(const std::string& line) {
    std::lock_guard<std::mutex> lock(g_featuresLock);
    const int next = 1 - g_featuresCurrent.load(std::memory_order_relaxed);
    strncpy_s(g_features[next], line.c_str(), _TRUNCATE);
    g_featuresCurrent.store(next, std::memory_order_release);
}

} // namespace CrashReport
