// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// The system calls of the launcher (Windows, which includes Wine; a few stand-ins elsewhere so the program also builds and its screens can be
// looked at on Linux: starting the game needs the registry setup of Windows / Wine, so there it only reports that).
#pragma once

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#else
#include <unistd.h>
#endif

namespace launcher::platform {

namespace fs = std::filesystem;

inline fs::path ExeDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 2 - 1);
    return fs::path(buf).parent_path();
#else
    char buf[4096] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    return n > 0 ? fs::path(std::string(buf, static_cast<size_t>(n))).parent_path() : fs::current_path();
#endif
}

#ifdef _WIN32
// UTF-8 (the launcher's strings) to and from UTF-16 (Windows' W functions). Never throws: the crash message goes through it too.
inline std::wstring Wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &w[0], n);
    return w;
}
inline std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

// Whether the ANSI code page can write `w` (what the game, addon.dll and um.dll read their folders in).
inline bool FitsAnsiCodePage(const std::wstring& w) {
    const UINT cp = GetACP();
    if (w.empty() || cp == CP_UTF8) return true;
    BOOL lost = FALSE;
    const int n = WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, &lost);
    return n > 0 && !lost;
}
#endif

// A path the game can use. game.exe, addon.dll, Engine\dinput.dll and um.dll take their folders in the ANSI code page (the registry's strings, their working
// folder and program file, UM_D7VK), which lacks the letters of D:\Игры on a Western Windows: such a path becomes its short 8.3 form (issue #93). A path the
// code page can write stays as it is; so does one without a usable short form (8.3 names switched off on its drive), and `shortened` stays false then.
inline fs::path AnsiSafePath(const fs::path& p, bool* shortened = nullptr) {
    if (shortened) *shortened = false;
#ifdef _WIN32
    const std::wstring w = p.wstring();
    if (FitsAnsiCodePage(w)) return p;
    DWORD n = GetShortPathNameW(w.c_str(), nullptr, 0);
    if (n == 0) return p;
    std::wstring s(n, L'\0');
    n = GetShortPathNameW(w.c_str(), &s[0], n);
    if (n == 0 || n >= s.size()) return p;
    s.resize(n);
    if (!FitsAnsiCodePage(s)) return p;
    if (shortened) *shortened = true;
    return fs::path(s);
#else
    return p;
#endif
}

// The command line as UTF-8 (main's argv is in the ANSI code page on Windows).
inline std::vector<std::string> Arguments(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 0; i < n; ++i) out.push_back(Utf8(w[i]));
        LocalFree(w);
        return out;
    }
#endif
    for (int i = 0; i < argc; ++i) out.push_back(argv[i]);
    return out;
}

// Opens a file or a web address with the default program.
// A message the user sees when the launcher cannot even open its window (a GUI program has no console, so stderr is lost). Windows only; elsewhere stderr.
inline void ShowFatal(const std::string& text) {
#ifdef _WIN32
    MessageBoxW(nullptr, Wide(text).c_str(), L"EIStarter-UM", MB_OK | MB_ICONERROR);
#else
    std::fprintf(stderr, "%s\n", text.c_str());
#endif
}

inline void OpenWithDefault(const std::string& target) {
#ifdef _WIN32
    ShellExecuteW(nullptr, L"open", Wide(target).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::string cmd = "xdg-open '" + target + "' >/dev/null 2>&1 &";
    if (std::system(cmd.c_str())) {}
#endif
}

inline void PlayWav(const std::string& path) {
#ifdef _WIN32
    PlaySoundW(Wide(path).c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
#else
    (void)path;
#endif
}

// A folder chooser; `path` is the start folder and receives the choice. False when cancelled or unavailable.
inline bool PickFolder(std::string& path) {
#ifdef _WIN32
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // the new-style dialog needs COM
    struct Cb { static int CALLBACK Init(HWND h, UINT msg, LPARAM, LPARAM data) { if (msg == BFFM_INITIALIZED && data) SendMessageW(h, BFFM_SETSELECTIONW, TRUE, data); return 0; } };
    std::wstring start = Wide(path);
    while (start.size() > 3 && (start.back() == L'\\' || start.back() == L'/')) start.pop_back(); // the dialog wants no trailing slash
    BROWSEINFOW bi = {};
    bi.lpfn = Cb::Init;
    bi.lParam = reinterpret_cast<LPARAM>(start.c_str());
    wchar_t name[MAX_PATH] = {};
    bi.pszDisplayName = name;
    bi.lpszTitle = L"Evil Islands folder";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST id = SHBrowseForFolderW(&bi); // W: the A functions give the path in the ANSI code page, the launcher's strings are UTF-8
    if (!id) return false;
    wchar_t out[MAX_PATH] = {};
    const bool ok = SHGetPathFromIDListW(id, out) != 0;
    CoTaskMemFree(id);
    if (ok) path = Utf8(out);
    return ok;
#else
    FILE* p = popen("zenity --file-selection --directory 2>/dev/null || kdialog --getexistingdirectory 2>/dev/null", "r");
    if (!p) return false;
    char buf[4096] = {};
    const bool got = std::fgets(buf, sizeof buf, p) != nullptr;
    pclose(p);
    if (!got) return false;
    std::string s(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.empty()) return false;
    path = s;
    return true;
#endif
}

// Display adapters and the resolutions the desktop's driver offers ("1920x1080").
inline std::vector<std::string> Adapters() {
    std::vector<std::string> out;
#ifdef _WIN32
    DISPLAY_DEVICEA dd = {};
    dd.cb = sizeof dd;
    for (DWORD i = 0; EnumDisplayDevicesA(nullptr, i, &dd, 0); ++i, dd.cb = sizeof dd) {
        bool have = false;
        for (const std::string& s : out) have = have || s == dd.DeviceString;
        if (!have) out.push_back(dd.DeviceString);
    }
#endif
    return out;
}
// Only the 32-bit modes (the game's colour depth; native DirectDraw and D7VK both set the screen's own modes, so a size the screen does
// not offer fails with either: the tester's 2560x1440 imported from an old Nival key); all modes if the driver reports no 32-bit one.
inline std::vector<std::string> Resolutions() {
    std::vector<std::string> out, any;
#ifdef _WIN32
    DEVMODEA dm = {};
    dm.dmSize = sizeof dm;
    for (DWORD i = 0; EnumDisplaySettingsA(nullptr, i, &dm); ++i) {
        const std::string s = std::to_string(dm.dmPelsWidth) + "x" + std::to_string(dm.dmPelsHeight);
        auto add = [&](std::vector<std::string>& v) { for (const std::string& o : v) if (o == s) return; v.push_back(s); };
        add(any);
        if (dm.dmBitsPerPel == 32) add(out);
    }
    if (out.empty()) out = any;
#else
    out = {"800x600", "1024x768", "1280x720", "1366x768", "1600x900", "1920x1080", "2560x1440"};
#endif
    return out;
}
// The desktop's current resolution ("1920x1080"), empty when unknown.
inline std::string DesktopResolution() {
#ifdef _WIN32
    DEVMODEA dm = {};
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm)) return std::to_string(dm.dmPelsWidth) + "x" + std::to_string(dm.dmPelsHeight);
    return {};
#else
    return "1920x1080";
#endif
}
// A resolution the screen offers, for a stored one it does not: the desktop's, else the largest offered.
inline std::string SupportedResolution(const std::string& want, const std::vector<std::string>& offered) {
    for (const std::string& r : offered) if (r == want) return want;
    if (offered.empty()) return want;
    const std::string desk = DesktopResolution();
    for (const std::string& r : offered) if (r == desk) return desk;
    std::string best = offered[0]; long bestPx = 0;
    for (const std::string& r : offered) {
        const size_t x = r.find('x'); if (x == std::string::npos) continue;
        const long px = std::atol(r.c_str()) * std::atol(r.c_str() + x + 1);
        if (px > bestPx) { bestPx = px; best = r; }
    }
    return best;
}

// The game process.
struct Process {
#ifdef _WIN32
    HANDLE handle = nullptr;
    DWORD pid = 0;
#endif
    bool started = false;
};

inline bool Start(const fs::path& exe, const fs::path& workDir, Process& p, std::string& error) {
#ifdef _WIN32
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    // The game reads its program file and working folder in the ANSI code page: short 8.3 forms when the code page lacks their letters.
    std::wstring cmd = L"\"" + AnsiSafePath(exe).wstring() + L"\"";
    std::wstring dir = AnsiSafePath(workDir).wstring();
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        error = "CreateProcess failed, error " + std::to_string(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    p.handle = pi.hProcess; p.pid = pi.dwProcessId; p.started = true;
    return true;
#else
    (void)exe; (void)workDir; (void)p;
    error = "Starting the game needs Windows or Wine: run EIStarter-UM.exe there.";
    return false;
#endif
}

inline bool Running(Process& p, int& exitCode) {
#ifdef _WIN32
    if (!p.handle) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(p.handle, &code) || code == STILL_ACTIVE) return true;
    exitCode = static_cast<int>(code);
    return false;
#else
    (void)p; exitCode = 0; return false;
#endif
}

// Whether the game process has a visible window yet (it is up: the launcher can leave).
inline bool HasWindow(const Process& p) {
#ifdef _WIN32
    struct Ctx { DWORD pid; bool found; } ctx = {p.pid, false};
    struct Cb {
        static BOOL CALLBACK Each(HWND h, LPARAM l) {
            Ctx* c = reinterpret_cast<Ctx*>(l);
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid == c->pid && IsWindowVisible(h)) { c->found = true; return FALSE; }
            return TRUE;
        }
    };
    EnumWindows(Cb::Each, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
#else
    (void)p; return false;
#endif
}

// Runs a helper program (the D7VK check) and waits for it: its exit code, or -1 when it could not start or ran longer than `timeoutMs` (it is then ended).
inline int RunWait(const fs::path& exe, const std::vector<fs::path>& args, const fs::path& workDir, unsigned timeoutMs, std::string& error) {
#ifdef _WIN32
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    for (const fs::path& a : args) cmd += L" \"" + a.wstring() + L"\"";
    std::wstring dir = workDir.wstring();
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        error = "CreateProcess failed, error " + std::to_string(GetLastError());
        return -1;
    }
    CloseHandle(pi.hThread);
    int result = -1;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0) { DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code); result = static_cast<int>(code); }
    else { TerminateProcess(pi.hProcess, 1); error = "no answer within " + std::to_string(timeoutMs / 1000) + " s"; }
    CloseHandle(pi.hProcess);
    return result;
#else
    (void)exe; (void)args; (void)workDir; (void)timeoutMs;
    error = "needs Windows or Wine";
    return -1;
#endif
}

// Sets an environment variable of the launcher, which the game inherits (an empty value removes it).
inline void SetEnv(const char* name, const std::string& value) {
#ifdef _WIN32
    SetEnvironmentVariableW(Wide(name).c_str(), value.empty() ? nullptr : Wide(value).c_str());
#else
    if (value.empty()) unsetenv(name); else setenv(name, value.c_str(), 1);
#endif
}
inline std::string GetEnv(const char* name) {
#ifdef _WIN32
    const std::wstring wn = Wide(name);
    const DWORD n = GetEnvironmentVariableW(wn.c_str(), nullptr, 0);
    if (n == 0) return {};
    std::wstring v(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(wn.c_str(), &v[0], n);
    v.resize(got < n ? got : 0);
    return Utf8(v);
#else
    const char* v = std::getenv(name);
    return v ? v : std::string();
#endif
}

// Runs a mod's script (the Info window's plugin button) through the command interpreter.
inline void RunScript(const fs::path& script) {
#ifdef _WIN32
    const std::wstring params = L"/C \"" + script.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"cmd.exe", params.c_str(), script.parent_path().wstring().c_str(), SW_SHOWNORMAL);
#else
    OpenWithDefault(script.string());
#endif
}

} // namespace launcher::platform
