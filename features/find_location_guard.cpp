// Game fix: the find-good-location search skips an object it cannot find (see find_location_guard.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "find_location_guard.h"
#include "apex_log.h"
#include "memory_patch.h"
#include <windows.h>
#include <format>

namespace FindLocationGuard {
namespace {

// 0x00B11A80: cmp esi,[ebp+8]; je; cmp [ebp+50h],0; je +30h; cmp [ebp+54h],0; je +2Ah; xor eax,eax;
// cmp [ebp+54h],eax; jle +23h; mov ecx,[esi+8]
constexpr const char* kPattern = "3B 75 08 0F 84 94 00 00 00 83 7D 50 00 74 30 83 7D 54 00 74 2A 33 C0 39 45 54 7E 23 8B 4E 08";
constexpr size_t kPatch = 15; // 0x00B11A8F
// test esi,esi; je +2Ch (0x00B11A93 + 0x2C = 0x00B11ABF, the same target as the je it replaces); nop; nop
constexpr BYTE kBytes[6] = {0x85, 0xF6, 0x74, 0x2C, 0x90, 0x90};

} // namespace

void Install() {
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    const uintptr_t a = MemPatch::ScanPattern(base, size, kPattern);
    const uintptr_t next = a + 1, end = reinterpret_cast<uintptr_t>(base) + size;
    if (!a || MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(next), end - next, kPattern)) {
        LOG_WARNING(std::format("[FindLocationGuard] Find-good-location code not found once in this game build ({:#x}): off", a));
        return;
    }
    const uintptr_t at = a + kPatch;
    const MemPatch::CodeWrite write{at, kBytes, sizeof kBytes, sizeof kBytes};
    if (MemPatch::WriteCodeBatchSuspended(&write, 1))
        LOG_INFO(std::format("[FindLocationGuard] On: the find-good-location search at {:#010x} skips a missing object", at));
    else
        LOG_WARNING("[FindLocationGuard] Could not patch the find-good-location code: off");
}

} // namespace FindLocationGuard
