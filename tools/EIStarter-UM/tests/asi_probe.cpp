// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// asi_probe.exe: stands in for game.exe in make test-wine (issue #93). Loads um-window.asi from its own folder (as addon.dll does from Engine\), which
// reads um-window.ini there and hooks this program's DirectDrawCreateEx import, then calls DirectDrawCreateEx: the plugin loads the ini's D7VK file
// and says in um-window.log whether it could. Exit code 0 when the plugin was loaded.
#include <windows.h>
#include <ddraw.h>

#include <cwchar>

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(NULL, path, MAX_PATH * 2 - 1);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return 2;
    wcscpy(slash + 1, L"um-window.asi");
    if (!LoadLibraryW(path)) return 1;
    void* dd = NULL;
    if (SUCCEEDED(DirectDrawCreateEx(NULL, &dd, IID_IDirectDraw7, NULL)) && dd) static_cast<IUnknown*>(dd)->Release();
    return 0;
}
