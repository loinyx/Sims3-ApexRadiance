// ReShade side of the ReShade comparison (tools/reshade_compare/README.md): a plain Direct3D 9 program that shows one
// picture every frame. Run it with ReShade's d3d9.dll beside it: ReShade runs the preset at Present, and after the last
// Present the back buffer (D3DSWAPEFFECT_COPY keeps it) is read and written as raw BGRA. Console output only.
//   rs_harness.exe <in.bgra> <width> <height> <out.bgra> [seconds=7]
// in/out: width*height*4 bytes, B G R A rows top to bottom (A8R8G8B8 in memory).
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#pragma comment(lib, "d3d9.lib")

static LRESULT CALLBACK Wnd(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

int main(int argc, char** argv)
{
    if (argc < 5) { std::printf("usage: rs_harness <in.bgra> <w> <h> <out.bgra> [seconds]\n"); return 2; }
    const UINT W = (UINT)std::atoi(argv[2]), H = (UINT)std::atoi(argv[3]);
    const double seconds = argc > 5 ? std::atof(argv[5]) : 7.0;
    std::vector<unsigned char> in((size_t)W * H * 4);
    FILE* f = std::fopen(argv[1], "rb");
    if (!f || std::fread(in.data(), 1, in.size(), f) != in.size()) { std::printf("cannot read %s\n", argv[1]); return 2; }
    std::fclose(f);

    WNDCLASSW wc{}; wc.lpfnWndProc = Wnd; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"rs_harness";
    RegisterClassW(&wc);
    // (far outside the desktop: the comparison runs while someone uses the PC; Present still fills the back buffer)
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"rs_harness", L"rs_harness", WS_POPUP, 30000, 30000, (int)W, (int)H, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) { std::printf("no Direct3D 9\n"); return 1; }
    D3DPRESENT_PARAMETERS pp{};
    pp.BackBufferWidth = W, pp.BackBufferHeight = H, pp.BackBufferFormat = D3DFMT_A8R8G8B8, pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_COPY, pp.hDeviceWindow = hwnd, pp.Windowed = TRUE;
    pp.EnableAutoDepthStencil = TRUE, pp.AutoDepthStencilFormat = D3DFMT_D24S8, pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* dev = nullptr;
    if (FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev))) { std::printf("CreateDevice failed\n"); return 1; }

    IDirect3DSurface9 *sys = nullptr, *src = nullptr, *bb = nullptr, *read = nullptr;
    dev->CreateOffscreenPlainSurface(W, H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr);
    dev->CreateOffscreenPlainSurface(W, H, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &src, nullptr);
    dev->CreateOffscreenPlainSurface(W, H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &read, nullptr);
    D3DLOCKED_RECT lr{};
    sys->LockRect(&lr, nullptr, 0);
    for (UINT y = 0; y < H; ++y) std::memcpy((unsigned char*)lr.pBits + (size_t)y * lr.Pitch, in.data() + (size_t)y * W * 4, (size_t)W * 4);
    sys->UnlockRect();
    dev->UpdateSurface(sys, nullptr, src, nullptr);
    dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);

    const ULONGLONG start = GetTickCount64();
    unsigned frames = 0;
    for (;;)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        dev->StretchRect(src, nullptr, bb, nullptr, D3DTEXF_NONE);
        dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
        dev->BeginScene();
        // one depth-tested draw that leaves the depth at 1.0 (far) and the colour as it is: ReShade's Generic Depth then
        // takes this depth buffer, as Looks reads 1.0 (far) where it has no depth (the same input for depth effects)
        struct V { float x, y, z, w; } tri[3] = { { -0.5f, -0.5f, 1.0f, 1.0f }, { 2.0f * W, -0.5f, 1.0f, 1.0f }, { -0.5f, 2.0f * H, 1.0f, 1.0f } };
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetFVF(D3DFVF_XYZRHW);
        for (int k = 0; k < 4; ++k) dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(V));
        dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        dev->EndScene();
        dev->Present(nullptr, nullptr, nullptr, nullptr);
        ++frames;
        if (GetTickCount64() - start > (ULONGLONG)(seconds * 1000)) break;
        Sleep(15);
    }
    // the last Present's picture: the back buffer after it (COPY), ReShade's effects on it
    if (FAILED(dev->GetRenderTargetData(bb, read))) { std::printf("GetRenderTargetData failed\n"); return 1; }
    read->LockRect(&lr, nullptr, D3DLOCK_READONLY);
    std::vector<unsigned char> out((size_t)W * H * 4);
    for (UINT y = 0; y < H; ++y) std::memcpy(out.data() + (size_t)y * W * 4, (unsigned char*)lr.pBits + (size_t)y * lr.Pitch, (size_t)W * 4);
    read->UnlockRect();
    f = std::fopen(argv[4], "wb");
    if (!f) return 1;
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    std::printf("ok %u frames\n", frames);
    read->Release(); bb->Release(); src->Release(); sys->Release(); dev->Release(); d3d->Release();
    DestroyWindow(hwnd);
    return 0;
}
