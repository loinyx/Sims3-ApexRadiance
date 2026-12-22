#pragma once
// A Windows file dialog over the game: owned by the game's window, on top and in front, the game's window enabled again
// (unowned, it opened behind a borderless game). Advise it, then Show(Overlay::Window()); one per dialog, on its thread's stack.
#include "overlay.h"
#include <shobjidl.h>

struct GameFileDialogEvents final : IFileDialogEvents {
    bool shown = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IFileDialogEvents)) return *out = this, S_OK;
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; } // (on the thread's stack for the whole Show)
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog* dialog) override { // (the first one: the dialog's window exists)
        if (shown) return S_OK;
        HWND wnd = nullptr;
        IOleWindow* ole = nullptr;
        if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&ole)))) ole->GetWindow(&wnd), ole->Release();
        if (!wnd) return S_OK;
        shown = true;
        if (const HWND game = Overlay::Window()) EnableWindow(game, TRUE);
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(wnd);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE*) override { return E_NOTIMPL; }
};
