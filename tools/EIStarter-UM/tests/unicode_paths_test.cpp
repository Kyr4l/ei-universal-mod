// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// make test-wine: the launcher's files in a folder with letters outside the ANSI code page (issue #93: D:\Игры\EIStarter-UM had no mods, no cfg, no log).
// A Windows program, run under Wine (or Windows) with a scratch WINEPREFIX: it writes the registry of the prefix it runs in.
// Usage: unicode_paths_test.exe <starter folder> [asi_probe.exe um-window.asi d7vk.dll] (the starter folder with mods\ and lang\, as for make test)
#include <cstdio>
#include <fstream>

#include "../config.hpp"
#include "../mods.hpp"
#include "../platform.hpp"
#include "../regsync.hpp"

using namespace launcher;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)

// Whether `p` names the same folder as `want` and the ANSI code page can write it (what the game reads).
static bool GameReadable(std::string p, const fs::path& want) {
    std::error_code ec;
    while (p.size() > 3 && p.back() == '\\') p.pop_back(); // the game folders end with one; fs::equivalent cannot stat such a name under MinGW
    return platform::FitsAnsiCodePage(U8Path(p).wstring()) && fs::equivalent(U8Path(p), want, ec);
}

int main() {
    const std::vector<std::string> args = platform::Arguments(0, nullptr);
    const fs::path starter = U8Path(args.size() > 1 ? args[1] : ".");
    std::error_code ec;
    const fs::path root = fs::temp_directory_path() / U8Path("\xD0\x98\xD0\xB3\xD1\x80\xD1\x8B-\xE0\xB9\x80\xE0\xB8\x81\xE0\xB8\xA1"); // Игры-เกม: Cyrillic and Thai, no ANSI code page has both
    const fs::path dir = root / "EIStarter-UM";
    fs::remove_all(root, ec);
    fs::create_directories(dir / "mods", ec);
    std::printf("ANSI code page %u, folder %s\n", GetACP(), dir.u8string().c_str());
    CHECK(!platform::FitsAnsiCodePage(dir.wstring()));

    // The mods and the translations, copied from the starter folder.
    const size_t want = ScanMods(starter, false).size();
    fs::copy(starter / "mods", dir / "mods", fs::copy_options::recursive, ec); CHECK(!ec);
    fs::copy(starter / "lang", dir / "lang", fs::copy_options::recursive, ec); CHECK(!ec);
    const auto mods = ScanMods(dir, false);
    std::printf("%zu mods (%zu in the starter folder)\n", mods.size(), want);
    CHECK(want > 0 && mods.size() == want);
    IniFile fr; CHECK(fr.Load((dir / "lang/fr/lang.ini").string()));
    CHECK(fr.Get("Options", "cbFullscreen") == "Plein \xC3\xA9" "cran");

    // EIStarter-UM.cfg: written, read back.
    LauncherConfig c = LoadConfig(dir);
    c.mod = mods.empty() ? std::string() : mods[0].folder;
    c.addon.landscapeDrawRadius = 250;
    const fs::path game = root / "Evil Islands";
    fs::create_directories(game / "res", ec);
    std::ofstream(game / "game.exe") << "MZ";
    c.game.SetString("Path Settings", "Work Path", WithSlash(game.string()));
    c.game.SetString("Path Settings", "CD-ROM Path", WithSlash(game.string()));
    c.game.SetString("Path Settings", "Resources Path", WithSlash((game / "res").string()));
    CHECK(SaveConfig(dir, c));
    CHECK(fs::is_regular_file(dir / "EIStarter-UM.cfg", ec));
    const LauncherConfig back = LoadConfig(dir);
    CHECK(!back.firstRun && back.mod == c.mod && back.addon.landscapeDrawRadius == 250);
    CHECK(LooksLikeGameFolder(c.game.GetString("Path Settings", "Work Path")));

    // A mod's cfg edited in place.
    { std::ofstream(dir / "mods" / "um.cfg") << "BORDERLESS=false\r\n"; }
    CHECK(SetCfgLine((dir / "mods" / "um.cfg").string(), "BORDERLESS", "true"));
    CHECK(SetCfgLineAfter((dir / "mods" / "um.cfg").string(), "BORDERLESS_SCALE", "true", "BORDERLESS"));
    CHECK(GetCfgLine((dir / "mods" / "um.cfg").string(), "BORDERLESS_SCALE") == "true");

    // What the game reads: short 8.3 forms in the registry and for the game folders.
    bool shortened = false;
    const fs::path safe = platform::AnsiSafePath(dir, &shortened);
    std::printf("short form %s\n", safe.u8string().c_str());
    CHECK(shortened && GameReadable(safe.string(), dir));
    CHECK(platform::AnsiSafePath(fs::path("C:\\windows"), &shortened) == fs::path("C:\\windows") && !shortened); // a path the code page writes stays
    const fs::path cyrillic = fs::temp_directory_path() / U8Path("\xD0\x98\xD0\xB3\xD1\x80\xD1\x8B"); // Игры: kept where the code page has Cyrillic (Russian 1251, Chinese 936), short elsewhere
    fs::create_directories(cyrillic, ec);
    const fs::path cyrillicSafe = platform::AnsiSafePath(cyrillic, &shortened);
    const bool cyrillicFits = platform::FitsAnsiCodePage(cyrillic.wstring());
    CHECK(GetACP() != 1251 || cyrillicFits); CHECK(GetACP() != 1252 || !cyrillicFits);
    CHECK(cyrillicFits ? cyrillicSafe == cyrillic && !shortened : shortened && GameReadable(cyrillicSafe.string(), cyrillic));
    CHECK(SyncRegistry(c, dir, c.mod).ok);
    std::string p;
    CHECK(winreg::GetString(kStarterKey, "path", p) && GameReadable(p, dir));
    CHECK(winreg::GetString(kAddonKey, "AddonPath", p) && GameReadable(p, dir / "mods" / U8Path(c.mod)));
    for (const char* key : {"Work Path", "CD-ROM Path"}) CHECK(GameReadable(c.game.GetString("Path Settings", key), game));
    CHECK(GameReadable(c.game.GetString("Path Settings", "Resources Path"), game / "res"));
    CHECK(c.game.GetString("Path Settings", "Work Path").back() == '\\');
    std::printf("Work Path %s\n", c.game.GetString("Path Settings", "Work Path").c_str());

    // The environment (UM_D7VK and the user's DXVK_CONFIG pass through it).
    platform::SetEnv("UM_TEST", dir.u8string());
    CHECK(platform::GetEnv("UM_TEST") == dir.u8string());
    platform::SetEnv("UM_TEST", "");
    CHECK(platform::GetEnv("UM_TEST").empty());

    // um-window.asi in that folder (a mod without um.dll): asi_probe.exe stands in for game.exe, the ini names d7vk.dll by its long UTF-8 path.
    if (args.size() > 4) {
        const fs::path engine = dir / "Engine";
        fs::create_directories(engine, ec);
        fs::copy_file(U8Path(args[2]), engine / "asi_probe.exe", fs::copy_options::overwrite_existing, ec); CHECK(!ec);
        fs::copy_file(U8Path(args[3]), engine / "um-window.asi", fs::copy_options::overwrite_existing, ec); CHECK(!ec);
        fs::copy_file(U8Path(args[4]), engine / "d7vk.dll", fs::copy_options::overwrite_existing, ec); CHECK(!ec);
        IniFile ini;
        ini.SetInt("Window", "Borderless", 1); ini.SetInt("Window", "Scale", 0);
        ini.Set("Renderer", "D7VK", (engine / "d7vk.dll").string());
        CHECK(ini.Save((engine / "um-window.ini").string()));
        std::string error;
        const int code = platform::RunWait(engine / "asi_probe.exe", {}, engine, 60000, error);
        const std::string log = ReadTextFile((engine / "um-window.log").string());
        std::printf("asi_probe exit %d%s; um-window.log:\n%s", code, error.empty() ? "" : (" (" + error + ")").c_str(), log.c_str());
        CHECK(code == 0);
        CHECK(log.find("borderless window on") != std::string::npos);                          // the ini was read
        CHECK(log.find("renderer: DirectDraw comes from " + (engine / "d7vk.dll").string()) != std::string::npos); // D7VK loaded from there
        CHECK(log.find("could not be loaded") == std::string::npos);
    }

    fs::remove_all(root, ec); fs::remove_all(cyrillic, ec);
    std::printf(g_fail ? "%d failed\n" : "unicode paths: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
