// Compiled before every source of the check (run.py): what MSVC has and clang with the MinGW headers does not
#ifdef __cplusplus
#include <bits/stdc++.h>
#include <windows.h>
#include <excpt.h>
#include <share.h>
// Structured exceptions: the guarded block runs alone (nothing here reads the game's memory)
#undef __try
#undef __except
#undef __finally
#undef GetExceptionCode
#undef GetExceptionInformation
#define __try if (true)
#define __except(...) else if (([&] { return false; })())
#define __finally if (true)
#define __leave ((void)0)
#define GetExceptionCode() 0ul
#define GetExceptionInformation() ((EXCEPTION_POINTERS*)nullptr)
#define SH_DENYWR _SH_DENYWR
// MSVC's file streams open wide paths
namespace std {
struct WideIfstream : ifstream {
    using ifstream::ifstream;
    WideIfstream() {}
    explicit WideIfstream(const wstring& path, ios_base::openmode mode = ios_base::in) : ifstream(filesystem::path(path), mode) {}
};
struct WideOfstream : ofstream {
    using ofstream::ofstream;
    WideOfstream() {}
    explicit WideOfstream(const wstring& path, ios_base::openmode mode = ios_base::out) : ofstream(filesystem::path(path), mode) {}
};
} // namespace std
#define ifstream WideIfstream
#define ofstream WideOfstream
template <class T> requires std::is_integral_v<T> BOOL SetThreadPriority(T, int) { return TRUE; } // (std::thread's handle is a number)
#endif
