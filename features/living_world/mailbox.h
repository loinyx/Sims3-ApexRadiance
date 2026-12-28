// The game's scripts (the package LoneCorp_StormDamage) and this file talk through a block of numbers that the script keeps.  It is found by its mark.
#pragma once
static volatile uintptr_t g_box = 0;
static bool g_boxLive = false;
static bool BoxRead(uintptr_t a, void* p, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (void*)a, p, n, &got) && got == n;
}
static bool BoxWrite(uintptr_t a, const void* p, size_t n) {
    SIZE_T got = 0;
    return WriteProcessMemory(GetCurrentProcess(), (void*)a, p, n, &got) && got == n;
}
static void BoxMark(int* m) {
    volatile int k = 0x2B7E1516;
    m[0] = k ^ 0x5A5A1234;
    m[1] = k ^ 0x13572468;
    m[2] = k ^ 0x0F1E2D3C;
    m[3] = k ^ 0x76543210;
}
static DWORD WINAPI BoxSearch(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const size_t CH = 1 << 20;
    int* buf = (int*)VirtualAlloc(0, CH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return 0;
    int want[4];
    BoxMark(want);
    DWORD wait = 6000;
    for (;;) {
        Sleep(wait);
        if (g_box) {
            int m[5];
            static int beat = 0, still = 0;
            if (BoxRead(g_box, m, 20) && !memcmp(m, want, 16)) {
                if (m[4] != beat) {
                    beat = m[4];
                    still = 0;
                    g_boxLive = true;
                } else if (++still > 40) {
                    still = 0;
                    g_boxLive = false;
                } else {
                    wait = 3000;
                    continue;
                }
                if (g_boxLive) {
                    wait = 3000;
                    continue;
                }
            }
            g_boxLive = false;
        }
        wait = 9000;
        std::vector<uintptr_t> found;
        MEMORY_BASIC_INFORMATION b;
        for (uintptr_t a = 0x10000; VirtualQuery((void*)a, &b, sizeof b) == sizeof b;) {
            const uintptr_t next = (uintptr_t)b.BaseAddress + b.RegionSize;
            if (b.State == MEM_COMMIT && b.Type == MEM_PRIVATE && (b.Protect == PAGE_READWRITE || b.Protect == PAGE_EXECUTE_READWRITE) &&
                (int*)b.BaseAddress != buf && (int*)b.AllocationBase != buf)
                for (uintptr_t p = (uintptr_t)b.BaseAddress; p < next; p += CH - 64) {
                    const size_t n = std::min<size_t>(CH, next - p);
                    if (!BoxRead(p, buf, n)) break;
                    const size_t w = n / 4;
                    for (size_t i = 0; i + 4 <= w; i++)
                        if (buf[i] == want[0] && buf[i + 1] == want[1] && buf[i + 2] == want[2] && buf[i + 3] == want[3] && found.size() < 8)
                            found.push_back(p + i * 4);
                    if (n < CH) break;
                    Sleep(0);
                }
            memset(buf, 0, 64);
            if (next <= a) break;
            a = next;
        }
        {
            static int said = 0;
            if (said++ < 2) Log("looked for the storm script: %u places", (unsigned)found.size());
        }
        if (found.empty()) continue;
        std::vector<int> v(found.size());
        for (size_t i = 0; i < found.size(); i++) BoxRead(found[i] + 16, &v[i], 4);
        Sleep(1500);
        for (size_t i = 0; i < found.size(); i++) {
            int n = 0;
            if (BoxRead(found[i] + 16, &n, 4) && n != v[i]) {
                int one = 1;
                BoxWrite(found[i] + 28, &one, 4);
                if (g_box != found[i]) Log("the storm script is found: the house can be hurt now");
                g_box = found[i];
                g_boxLive = true;
                wait = 3000;
                break;
            }
        }
    }
}
static void BoxStart() {
    static bool on = false;
    if (on) return;
    on = true;
    if (HANDLE h = CreateThread(0, 0, BoxSearch, 0, 0, 0)) CloseHandle(h);
}
static void CrewTalk();
// one request at a time: true when it was handed over
static bool BoxAsk(int what, double x, double y, double z, float yaw, float H, float hit, int& no) {
    if (!g_box || !g_boxLive) return false;
    int q[2], m[4], w[4];
    BoxMark(w);
    if (!BoxRead(g_box, m, 16) || memcmp(m, w, 16)) {
        g_boxLive = false;
        return false;
    }
    if (!BoxRead(g_box + 20, q, 8) || q[0] != q[1]) return false;
    const int r[7] = {what, (int)(x * 1000), (int)(y * 1000), (int)(z * 1000), (int)(yaw * 10000), (int)(H * 1000), (int)(hit * 1000)};
    if (!BoxWrite(g_box + 32, r, sizeof r)) return false;
    no = q[0] + 1;
    return BoxWrite(g_box + 20, &no, 4);
}
static bool BoxAnswer(int no, int* a, int n) {
    int q[2];
    return g_box && BoxRead(g_box + 20, q, 8) && q[1] == no && BoxRead(g_box + 80, a, n * 4);
} // a[0] is number 20
