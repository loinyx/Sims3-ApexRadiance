// Game fix: every floor stands at its own height in the sun's shadow map (see floor_shadow_height.h).
//
// Part of Apex Radiance. Credits: @loinyx
#include "floor_shadow_height.h"
#include "apex_log.h"
#include "call_chain.h"
#include "memory_patch.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <format>

namespace FloorShadowHeight {
namespace {

// 0x00A9D165 in the floor's colour set-up: mov esi,[store]; mov eax,[handle]; movss [value],xmm0; movss xmm0,[ebx+11Ch]
constexpr const char* kStorePattern = "8B 35 ?? ?? ?? ?? A1 ?? ?? ?? ?? F3 0F 11 05 ?? ?? ?? ?? F3 0F 10 83 1C 01 00 00";
constexpr size_t kStoreOperand = 2;
// 0x00A9D23C, further on in it: cmp byte [ebp+18h],0; je; movss xmm0,[0.1875]; jmp; xorps xmm0,xmm0; mov eax,[handle]; movss [value],xmm0; cmp eax,[esi+8]
constexpr const char* kOffsetPattern = "80 7D 18 00 74 0A F3 0F 10 05 ?? ?? ?? ?? EB 03 0F 57 C0 A1 ?? ?? ?? ?? F3 0F 11 05 ?? ?? ?? ?? 3B 46 08";
constexpr size_t kPlatformOperand = 10, kHandleOperand = 20, kValueOperand = 28;
constexpr size_t kSetUpLen = 0x200; // both are in one function
constexpr unsigned kLogged = 4;

// The renderer's parameter store: 16-byte entries at +4, their count at +8, the scope they are set in at +0x12
struct Entry {
    uint32_t changes;
    uint16_t scope, kind;
    uint32_t count;
    const float* value;
};
struct Store {
    uint32_t pad0;
    Entry* entries;
    uint32_t count;
    uint8_t pad1[6];
    uint16_t scope;
};
static_assert(sizeof(Entry) == 16 && offsetof(Store, scope) == 0x12);

Store* const* g_store = nullptr;
const uint32_t* g_handle = nullptr;
float* g_value = nullptr; // the game's own place for it

// As the colour set-up sets it for a floor that is no platform. False when the store is not there yet; `was`: what the pass would have drawn with
bool PutToZero(Store* store, uint32_t handle, float* value, float* was) {
    __try {
        if (!store || handle >= store->count) return false; // (-1 before the first floor)
        Entry& e = store->entries[handle];
        *was = e.value ? *e.value : 0.0f;
        *value = 0.0f;
        e.changes++, e.scope = store->scope, e.value = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using PassFn = void(__fastcall*)(void* manager, void* edx);
void __fastcall Hook_SunPass(void* manager, void* edx) {
    float was = 0.0f;
    if (PutToZero(*g_store, *g_handle, g_value, &was) && was != 0.0f) {
        static unsigned s_seen = 0;
        if (++s_seen <= kLogged) LOG_INFO(std::format("[FloorShadowHeight] The floors' shadows were {:.4f} m too high in this frame: put right{}", was, s_seen == kLogged ? "; further ones are not logged" : ""));
    }
    reinterpret_cast<PassFn>(CallChain::Next(CallChain::Site::SunPass, CallChain::Layer::FloorShadowHeight))(manager, edx);
}

// The only match of `pattern` in [base, base + size), or 0
uintptr_t ScanOnce(const BYTE* base, size_t size, const char* pattern) {
    const uintptr_t a = MemPatch::ScanPattern(base, size, pattern);
    if (!a) return 0;
    const uintptr_t next = a + 1, end = reinterpret_cast<uintptr_t>(base) + size;
    return MemPatch::ScanPattern(reinterpret_cast<const BYTE*>(next), end - next, pattern) ? 0 : a;
}
uint32_t Operand(uintptr_t at) {
    uint32_t v = 0;
    std::memcpy(&v, reinterpret_cast<const void*>(at), 4);
    return v;
}
struct Found { uint32_t store = 0, handle = 0, value = 0, platform = 0; }; // addresses in the game
bool Find(const BYTE* base, size_t size, Found& f) {
    const uintptr_t store = ScanOnce(base, size, kStorePattern), offset = ScanOnce(base, size, kOffsetPattern);
    if (!store || offset <= store || offset - store > kSetUpLen) return false;
    f = {Operand(store + kStoreOperand), Operand(offset + kHandleOperand), Operand(offset + kValueOperand), Operand(offset + kPlatformOperand)};
    return true;
}

} // namespace

void Install() {
    BYTE* base = nullptr;
    size_t size = 0;
    if (!MemPatch::GetModuleInfo(GetModuleHandleW(nullptr), &base, &size)) return;
    Found f;
    if (!Find(base, size, f)) {
        LOG_WARNING("[FloorShadowHeight] The floor's height offset was not found once in this game build: off");
        return;
    }
    g_store = reinterpret_cast<Store* const*>(f.store), g_handle = reinterpret_cast<const uint32_t*>(f.handle), g_value = reinterpret_cast<float*>(f.value);
    std::string why;
    if (CallChain::Install(CallChain::Site::SunPass, CallChain::Layer::FloorShadowHeight, reinterpret_cast<void*>(&Hook_SunPass), &why))
        LOG_INFO(std::format("[FloorShadowHeight] On: the floors' height offset ({:#010x}) is put to 0 before the sun's shadows ({:#010x})", f.value, CallChain::CallAddress(CallChain::Site::SunPass)));
    else LOG_WARNING("[FloorShadowHeight] Off: " + why);
}

} // namespace FloorShadowHeight
