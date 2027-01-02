// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// um-window.asi: the BORDERLESS feature of um.dll (um_window.cpp) as a plugin of its own, for mods that do not use um.dll. addon.dll loads
// the *.asi files of Engine\. EIStarter-UM writes Engine\um-window.ini ([Window] Borderless=1, Scale=1) when "Borderless window" is chosen in its Options,
// and [Renderer] D7VK=<path> when its renderer choice is D7VK for such a mod. When um.dll is loaded it does the same jobs (um.cfg BORDERLESS,
// the launcher's renderer through the environment), so this one stays out of the way.
// Paths: the launcher's folder may have letters the ANSI code page lacks (issue #93), so the plugin's own folder, its log, its ini (UTF-8, read here,
// not by GetPrivateProfileStringA) and the D7VK file are all handled as UTF-16.
#ifndef UM_WINDOW_STANDALONE
#define UM_WINDOW_STANDALONE
#endif
#include "um_window_standalone.hpp"

#include <algorithm>

static wchar_t g_dir[MAX_PATH * 2]; // the plugin's folder, with its closing backslash

static void PluginLog(const char* level, const char* text) {
    wchar_t path[MAX_PATH * 2 + 16];
    _snwprintf(path, sizeof path / sizeof path[0] - 1, L"%lsum-window.log", g_dir);
    path[sizeof path / sizeof path[0] - 1] = L'\0';
    if (FILE* f = _wfopen(path, L"a")) { // the text is UTF-8 (the D7VK path as the launcher wrote it)
        SYSTEMTIME t; GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] [%s] %s\n", t.wHour, t.wMinute, t.wSecond, level, text);
        fclose(f);
    }
}

void LogLine(const char* level, const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    PluginLog(level, text);
}

// The import patch (um_hooks.cpp's): replaces `functionName` in the import tables of `module` and returns the original.
bool PatchImportedFunction(HMODULE module, const char* functionName, ULONG_PTR replacement, ULONG_PTR* original) {
    if (!module || !functionName || !replacement || !original) return false;
    BYTE* base = reinterpret_cast<BYTE*>(module);
    IMAGE_DOS_HEADER* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0) return false;
    bool patched = false;
    for (IMAGE_IMPORT_DESCRIPTOR* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name != 0; ++imp) {
        IMAGE_THUNK_DATA* addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
        IMAGE_THUNK_DATA* names = imp->OriginalFirstThunk ? reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk) : addresses;
        for (; names->u1.AddressOfData != 0; ++names, ++addresses) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (strcmp(reinterpret_cast<const char*>(name->Name), functionName) != 0) continue;
            DWORD old = 0;
            if (!VirtualProtect(&addresses->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old)) continue;
            if (!patched) *original = static_cast<ULONG_PTR>(addresses->u1.Function);
            addresses->u1.Function = replacement;
            VirtualProtect(&addresses->u1.Function, sizeof(ULONG_PTR), old, &old);
            patched = true;
        }
    }
    return patched;
}

// The renderer EIStarter-UM chose for a mod without um.dll ([Renderer] D7VK=<path of d7vk.dll> in um-window.ini; empty = the game's own DirectDraw):
// the game's DirectDraw calls go to that file, loaded at the first call (not inside DllMain). If it cannot be loaded or cannot create its
// DirectDraw (no Vulkan), the call goes to the game's own ddraw.dll. For a mod with um.dll the launcher leaves the key empty: um.dll loads D7VK.
typedef HRESULT (WINAPI *DirectDrawCreateFn)(GUID*, void**, IUnknown*);
typedef HRESULT (WINAPI *DirectDrawCreateExFn2)(GUID*, void**, REFIID, IUnknown*);
static char g_d7vkPath[MAX_PATH * 3];     // UTF-8, for the log
static wchar_t g_d7vkPathW[MAX_PATH * 2]; // what is loaded
static DirectDrawCreateFn g_gameCreate, g_d7vkCreate;
static DirectDrawCreateExFn2 g_gameCreateEx, g_d7vkCreateEx;

static bool LoadD7vk() {
    static int state = 0; // 0 not tried, 1 loaded, 2 failed
    if (state) return state == 1;
    state = 2;
    HMODULE module = LoadLibraryExW(g_d7vkPathW, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) { LogLine("ERROR", "renderer: %s could not be loaded (error %lu); the game's own DirectDraw is used", g_d7vkPath, GetLastError()); return false; }
    FARPROC create = GetProcAddress(module, "DirectDrawCreate"), createEx = GetProcAddress(module, "DirectDrawCreateEx");
    if (!create || !createEx) { LogLine("ERROR", "renderer: %s lacks DirectDrawCreate / DirectDrawCreateEx; the game's own DirectDraw is used", g_d7vkPath); return false; }
    g_d7vkCreate = reinterpret_cast<DirectDrawCreateFn>(reinterpret_cast<void*>(create));
    g_d7vkCreateEx = reinterpret_cast<DirectDrawCreateExFn2>(reinterpret_cast<void*>(createEx));
    LogLine("INFO", "renderer: DirectDraw comes from %s", g_d7vkPath);
    state = 1;
    return true;
}

static HRESULT WINAPI RendererDirectDrawCreate(GUID* guid, void** directDraw, IUnknown* outer) {
    if (LoadD7vk()) {
        const HRESULT r = g_d7vkCreate(guid, directDraw, outer);
        if (SUCCEEDED(r)) return r;
        LogLine("ERROR", "renderer: D7VK's DirectDrawCreate failed (0x%08lX); the game's own DirectDraw is used", static_cast<unsigned long>(r));
    }
    return g_gameCreate(guid, directDraw, outer);
}

static HRESULT WINAPI RendererDirectDrawCreateEx(GUID* guid, void** directDraw, REFIID iid, IUnknown* outer) {
    if (LoadD7vk()) {
        const HRESULT r = g_d7vkCreateEx(guid, directDraw, iid, outer);
        if (SUCCEEDED(r)) return r;
        LogLine("ERROR", "renderer: D7VK's DirectDrawCreateEx failed (0x%08lX); the game's own DirectDraw is used", static_cast<unsigned long>(r));
    }
    return g_gameCreateEx(guid, directDraw, iid, outer);
}

// um-window.ini as the launcher writes it (UTF-8, `[Section]` and `Key=value` lines): the value of `key` in `section` into `out`, "" when it is not there.
static void IniValue(const char* text, const char* section, const char* key, char* out, size_t size) {
    out[0] = '\0';
    bool inSection = false;
    for (const char* line = text; *line; ) {
        const char* end = line + strcspn(line, "\r\n");
        const char* b = line;
        while (b < end && (*b == ' ' || *b == '\t')) ++b;
        if (b < end && *b == '[') {
            const char* close = static_cast<const char*>(memchr(b, ']', static_cast<size_t>(end - b)));
            inSection = close && static_cast<size_t>(close - b - 1) == strlen(section) && _strnicmp(b + 1, section, strlen(section)) == 0;
        } else if (inSection && b < end && *b != ';' && *b != '#') {
            const char* eq = static_cast<const char*>(memchr(b, '=', static_cast<size_t>(end - b)));
            const char* k = eq;
            while (k > b && (k[-1] == ' ' || k[-1] == '\t')) --k;
            if (eq && static_cast<size_t>(k - b) == strlen(key) && _strnicmp(b, key, strlen(key)) == 0) {
                const char* v = eq + 1;
                while (v < end && (*v == ' ' || *v == '\t')) ++v;
                const char* e = end;
                while (e > v && (e[-1] == ' ' || e[-1] == '\t')) --e;
                const size_t n = (std::min)(static_cast<size_t>(e - v), size - 1);
                memcpy(out, v, n); out[n] = '\0';
                return;
            }
        }
        line = end;
        while (*line == '\r' || *line == '\n') ++line;
    }
}

// The whole ini file as text ("" when it is missing).
static char* ReadIni(const wchar_t* path) {
    FILE* f = _wfopen(path, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
    char* text = static_cast<char*>(calloc(static_cast<size_t>(n > 0 ? n : 0) + 1, 1));
    if (text && n > 0 && fread(text, 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) text[0] = '\0';
    fclose(f);
    if (text && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        memmove(text, text + 3, strlen(text + 3) + 1); // a UTF-8 BOM
    return text;
}

static void InstallRenderer(const char* ini) {
    IniValue(ini, "Renderer", "D7VK", g_d7vkPath, sizeof g_d7vkPath);
    if (!g_d7vkPath[0]) return;
    // UTF-8 as the launcher writes it; a value typed in the ANSI code page by hand is not valid UTF-8 and is read in that code page.
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, g_d7vkPath, -1, g_d7vkPathW, sizeof g_d7vkPathW / sizeof g_d7vkPathW[0]))
        MultiByteToWideChar(CP_ACP, 0, g_d7vkPath, -1, g_d7vkPathW, sizeof g_d7vkPathW / sizeof g_d7vkPathW[0]);
    HMODULE process = GetModuleHandleA(NULL);
    ULONG_PTR create = 0, createEx = 0;
    const bool a = PatchImportedFunction(process, "DirectDrawCreate", reinterpret_cast<ULONG_PTR>(RendererDirectDrawCreate), &create);
    const bool b = PatchImportedFunction(process, "DirectDrawCreateEx", reinterpret_cast<ULONG_PTR>(RendererDirectDrawCreateEx), &createEx);
    g_gameCreate = reinterpret_cast<DirectDrawCreateFn>(create);
    g_gameCreateEx = reinterpret_cast<DirectDrawCreateExFn2>(createEx);
    if (a || b) PluginLog("INFO", "um-window.asi: the game's DirectDraw calls go to D7VK"); // game.exe imports only one of the two
    else PluginLog("WARN", "um-window.asi: could not hook DirectDrawCreate / DirectDrawCreateEx: the game's own DirectDraw is used");
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(instance);
    const DWORD n = GetModuleFileNameW(instance, g_dir, sizeof g_dir / sizeof g_dir[0] - 1);
    g_dir[n < sizeof g_dir / sizeof g_dir[0] ? n : 0] = L'\0';
    wchar_t* slash = wcsrchr(g_dir, L'\\');
    if (slash) slash[1] = L'\0'; else g_dir[0] = L'\0';
    if (GetModuleHandleA("um.dll")) return TRUE; // um.dll's BORDERLESS and DDRAW_DLL do it
    wchar_t iniPath[MAX_PATH * 2 + 16];
    _snwprintf(iniPath, sizeof iniPath / sizeof iniPath[0] - 1, L"%lsum-window.ini", g_dir);
    iniPath[sizeof iniPath / sizeof iniPath[0] - 1] = L'\0';
    char* ini = ReadIni(iniPath);
    if (!ini) return TRUE;
    char value[16];
    InstallRenderer(ini); // before the window hooks: the scale hook then wraps this one
    IniValue(ini, "Window", "Borderless", value, sizeof value);
    if (atoi(value) == 0) { free(ini); return TRUE; }
    g_enableBorderless = true;
    IniValue(ini, "Window", "Scale", value, sizeof value);
    g_enableScale = atoi(value) != 0; // the monitor-sized, letterboxed window (um_window.cpp)
    free(ini);
    InstallWindowHooks();
    PluginLog("INFO", "um-window.asi loaded: borderless window on");
    return TRUE;
}
