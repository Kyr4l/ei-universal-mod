// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// Writes what the loader chain reads (HKCU\Software\Gipat.Ru\EI_Starter, see docs/EIStarter-UM.md) from the launcher's config file, so nobody has to
// run "Init Starter Registry.bat" or add the `path` value by hand:
//   EI_Starter\path            the launcher's folder (Engine\dinput.dll looks for addon.dll there)
//   EI_Starter\settings        AddonPath (the chosen mod's folder) and the addon.dll options
//   EI_Starter\EvilIslands     the game's settings (the clone of Nival's key that addon.dll points game.exe at): only what the launcher changed,
//                              because the game writes them back at its exit; Pull / Push copy them to and from EIStarter-UM-reg.cfg
#pragma once

#include <filesystem>
#include <string>

#include "config.hpp"
#include "mods.hpp"
#include "platform.hpp"

namespace launcher {

// A path the way Windows writes it (backslashes, the registry's strings).
inline std::string WinPath(std::string p) {
#ifdef _WIN32
    for (char& c : p) if (c == '/') c = '\\';
#endif
    return p;
}
inline std::string WithSlash(std::string p) {
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    if (!p.empty() && p.back() != '\\' && p.back() != '/') p += sep;
    return p;
}

// Whether `dir` looks like an Evil Islands installation (the original game's files).
inline bool LooksLikeGameFolder(const std::string& dir) {
    std::error_code ec;
    const fs::path d(dir);
    if (dir.empty() || !fs::is_directory(d, ec)) return false;
    auto has = [&](const char* name) {
        for (const fs::directory_entry& e : fs::directory_iterator(d, ec)) if (LowerAscii(e.path().filename().string()) == name) return true;
        return false;
    };
    return has("game.exe") && has("res");
}

// Whether the program runs under Wine (it has to ask Wine to use Engine\\dinput.dll, see SyncRegistry).
inline bool RunningUnderWine() {
#ifdef _WIN32
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
#else
    return false;
#endif
}

// Makes the path settings usable: GOG's installer writes a relative CD-ROM Path (".\\"), which the game resolves against Engine\\ and then asks for a disc;
// a missing path becomes the game folder (the original starter's convention: CD = game folder, resources = <game folder>\\res\\). A path that exists
// (the CD drive of the CD edition, D:\\) is kept. Returns true when something changed.
inline bool NormalizePaths(GameSettings& g) {
    std::error_code ec;
    const std::string work = g.GetString("Path Settings", "Work Path");
    if (!LooksLikeGameFolder(work)) return false;
    auto usable = [&](const std::string& p) { return p.size() >= 2 && (p[1] == ':' || p[0] == '/') && fs::is_directory(fs::path(p), ec); };
    bool changed = false;
    if (!usable(g.GetString("Path Settings", "CD-ROM Path"))) { g.SetString("Path Settings", "CD-ROM Path", WithSlash(work)); changed = true; }
    if (!usable(g.GetString("Path Settings", "Resources Path"))) { g.SetString("Path Settings", "Resources Path", WithSlash(WithSlash(work) + "res")); changed = true; }
    // The game builds its file names by appending to these paths ("<CD-ROM Path>3DfpFPU.dll", "<..>textures\\"): one without its closing backslash (typed by hand in
    // Options, or imported from another starter) makes "D:\Evil Islands3DfpFPU.dll", the game cannot load its 3D library and crashes on its missing renderer.
    for (const char* key : {"CD-ROM Path", "Resources Path", "Work Path"}) {
        const std::string v = g.GetString("Path Settings", key);
        if (!v.empty() && v != WithSlash(v)) { g.SetString("Path Settings", key, WithSlash(v)); changed = true; }
    }
    return changed;
}

// The folders of Path Settings in a form the game can read (platform::AnsiSafePath: the short 8.3 form of a folder whose letters the ANSI code page lacks).
// Returns true when something changed.
inline bool AnsiSafeGamePaths(GameSettings& g, void (*log)(const std::string&) = nullptr) {
    bool changed = false;
    for (const char* key : {"Work Path", "CD-ROM Path", "Resources Path"}) {
        const std::string v = g.GetString("Path Settings", key);
        if (v.empty()) continue;
        bool shortened = false;
        const fs::path safe = platform::AnsiSafePath(U8Path(v), &shortened);
        if (!shortened) continue;
        const std::string s = WithSlash(safe.string());
        g.SetString("Path Settings", key, s); changed = true;
        if (log) log(std::string("Path Settings\\") + key + " = " + s + " (the short form of " + v + ": the ANSI code page cannot write it)");
    }
    return changed;
}

struct SyncResult { bool ok = true; std::string error; };

// Writes the game settings the launcher changed since it read the clone (Options, path repairs, values a fresh installation has); a missing
// clone is made from Nival's key and gets every value. Returns how many values were written.
inline size_t CommitGameSettings(LauncherConfig& cfg, void (*log)(const std::string&) = nullptr) {
    if (!winreg::KeyExists(kCloneKey)) {
        if (winreg::KeyExists(kNivalKey)) winreg::CopyTree(kNivalKey, kCloneKey);
        cfg.gameBase = GameSettings();
    }
    const GameSettings changed = cfg.game.ChangedFrom(cfg.gameBase);
    changed.ApplyToRegistry(kCloneKey, log);
    cfg.gameBase = cfg.game;
    return changed.Items().size();
}

// After the game exits: what it saved (its own Options menu) replaces the values in memory; changes the launcher has not written yet stay on top.
inline bool RefreshGameSettings(LauncherConfig& cfg) {
    GameSettings fresh;
    if (!fresh.ImportRegistry(kCloneKey)) return false;
    const GameSettings pending = cfg.game.ChangedFrom(cfg.gameBase);
    cfg.game = fresh; cfg.game.Overlay(pending);
    cfg.gameBase = fresh;
    return true;
}

// Pull: the game settings of the registry (with the launcher's unwritten changes written first) into the backup file. Returns the count, -1 on failure.
inline int PullGameSettings(LauncherConfig& cfg, const std::string& file) {
    CommitGameSettings(cfg);
    GameSettings reg;
    if (!reg.ImportRegistry(kCloneKey) || !reg.SaveFile(file)) return -1;
    return static_cast<int>(reg.Items().size());
}
// Push: the backup file's values into the registry; the settings in memory become the registry's. Returns the count, -1 when the file is missing or empty.
inline int PushGameSettings(LauncherConfig& cfg, const std::string& file) {
    GameSettings f;
    if (!f.LoadFile(file)) return -1;
    if (!winreg::KeyExists(kCloneKey) && winreg::KeyExists(kNivalKey)) winreg::CopyTree(kNivalKey, kCloneKey);
    f.ApplyToRegistry(kCloneKey);
    GameSettings reg; reg.ImportRegistry(kCloneKey);
    cfg.game = reg; cfg.game.FillDefaults();
    cfg.gameBase = reg;
    return static_cast<int>(f.Items().size());
}

inline SyncResult SyncRegistry(LauncherConfig& cfg, const fs::path& launcherDir, const std::string& modFolder, void (*log)(const std::string&) = nullptr) {
    SyncResult r;
    // Engine\\dinput.dll and addon.dll read these in the ANSI code page: the short 8.3 forms when it lacks their letters (D:\\Игры on a Western Windows).
    bool shortDir = false, shortMod = false;
    const std::string dir = WinPath(platform::AnsiSafePath(launcherDir, &shortDir).string());
    const std::string addonPath = WinPath(platform::AnsiSafePath(launcherDir / "mods" / U8Path(modFolder), &shortMod).string());
    if (!winreg::Set(kStarterKey, "path", winreg::Value::String(dir))) { r.ok = false; r.error = "cannot write the registry (HKCU\\" + std::string(kStarterKey) + ")"; return r; }

    // The addon options: AddonPath always, the others only when set (a missing value keeps the game's behaviour).
    winreg::Set(kAddonKey, "AddonPath", winreg::Value::String(addonPath));
    if (log) log(std::string("HKCU\\") + kStarterKey + "\\path = " + dir + "; AddonPath = " + addonPath + (shortDir || shortMod ? " (short 8.3 forms: the ANSI code page cannot write the long ones)" : ""));
    const AddonOptions& a = cfg.addon;
    auto dword = [&](const char* name, int v, bool write) {
        if (!write) return;
        winreg::Set(kAddonKey, name, winreg::Value::Dword(static_cast<uint32_t>(v)));
        if (log) log(std::string("HKCU\\") + kAddonKey + "\\" + name + " = dword:" + std::to_string(v));
    };
    dword("LandscapeDrawRadius", a.landscapeDrawRadius, a.landscapeDrawRadius > 0);
    dword("ObjectsDrawRadius", a.objectsDrawRadius, a.objectsDrawRadius > 0);
    dword("PauseOnMinimize", a.pauseOnMinimize, true);
    dword("MP Speed-control", a.mpSpeedControl, true);
    dword("MQ client", a.mqClient, true);
    dword("MP console", a.mpConsole, true);
    dword("LogLevel", a.logLevel, true);
    dword("ConsoleLogLevel", a.consoleLogLevel, true);
    dword("Xoptions Active", 1, true);   // what EIStarter's Options dialog always wrote
    dword("ModesFiltration", 0, true);

    // Wine uses its own dinput / ddraw unless told otherwise: Engine\\dinput.dll is the loader that brings addon.dll in (EIStarter needed this set by hand,
    // in winecfg or WINEDLLOVERRIDES). A Windows system has no use for the key.
    if (RunningUnderWine()) {
        std::error_code ec;
        winreg::Set("Software\\Wine\\DllOverrides", "dinput", winreg::Value::String("native,builtin"));
        if (fs::exists(launcherDir / "Engine" / "ddraw.dll", ec)) winreg::Set("Software\\Wine\\DllOverrides", "ddraw", winreg::Value::String("native,builtin"));
    }

    // The game's own settings: what the launcher changed (the clone is created from Nival's key when it does not exist yet).
    AnsiSafeGamePaths(cfg.game, log);
    const size_t n = CommitGameSettings(cfg, log);
    if (log) log("HKCU\\" + std::string(kCloneKey) + ": " + std::to_string(n) + " values written");
    return r;
}

} // namespace launcher
