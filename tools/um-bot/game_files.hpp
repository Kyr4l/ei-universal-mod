// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// The game's files as the game itself sees them: the mod's copy first, then the original game's (the mod folder overrides
// the game folder file by file, as addon.dll's AddonPath does: docs/EIStarter-UM.md). Read only: nothing is ever written here.
//
// - modDir: MOD_DIR, else the parent of the character's folder (the bot's .mp lives in <mod>/mp: Universal-Mod/mp/10.mp).
// - gameDir: GAME_DIR, else found: the game's own registry value "Work Path" (HKCU\Software\Nival Interactive\EvilIslands\Path
//   Settings, or EIStarter's clone under Software\Gipat.ru\EI_Starter\EvilIslands: game_defaults.hpp of EIStarter-UM has the
//   key, regsync.hpp reads it), then the usual install folders (C:\Evil Islands, Program Files, GOG Games: EIStarter-UM's own
//   guesses). On Linux the same inside the Wine prefixes: $WINEPREFIX, every Lutris game's `prefix:`, ~/.wine (the prefix's
//   user.reg holds the same registry value, with C: = <prefix>/drive_c).
// A game folder is one with game.exe, maps and res. Names are matched without case (the game runs on Windows: the files of
// a zone are named zone13-LMP.mob in the zone state and zone13-lmp.mob on disk).
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace gamefiles {

namespace fs = std::filesystem;

inline std::string Lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

// `base` / `rel` with every part of `rel` matched without case ('/' or '\\' between the parts); "" when a part is missing.
inline std::string ResolveCI(const std::string& base, const std::string& rel) {
    std::error_code ec;
    if (base.empty() || !fs::is_directory(base, ec)) return "";
    fs::path cur = base;
    size_t i = 0;
    while (i <= rel.size()) {
        size_t j = rel.find_first_of("/\\", i);
        if (j == std::string::npos) j = rel.size();
        const std::string part = rel.substr(i, j - i);
        i = j + 1;
        if (part.empty() || part == ".") continue;
        if (fs::exists(cur / part, ec)) { cur /= part; continue; }
        const std::string want = Lower(part);
        bool found = false;
        for (fs::directory_iterator it(cur, ec), end; !ec && it != end; it.increment(ec)) {
            if (Lower(it->path().filename().string()) == want) { cur = it->path(); found = true; break; }
        }
        if (!found) return "";
    }
    return cur.string();
}

inline bool LooksLikeGameFolder(const std::string& dir) {
    std::error_code ec;
    const std::string exe = ResolveCI(dir, "game.exe"), maps = ResolveCI(dir, "maps"), res = ResolveCI(dir, "res");
    return !exe.empty() && fs::is_regular_file(exe, ec) && !maps.empty() && fs::is_directory(maps, ec) && !res.empty() && fs::is_directory(res, ec);
}

// One entry of a .res archive (docs/file-formats/res-format.md, the layout viewer/res_archive.hpp decodes) read from the
// file without loading the archive: the header, the 22-byte records, the names, then the one payload. (res::ParseArchive
// copies every payload: textures.res would cost hundreds of MB for one small file.)
inline bool ReadResEntry(const std::string& archive, const std::string& entry, std::vector<uint8_t>& out, size_t maxBytes = 64u << 20) {
    std::ifstream f(archive, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const uint64_t size = static_cast<uint64_t>(f.tellg());
    uint32_t h[4] = {};
    f.seekg(0);
    if (size < 16 || !f.read(reinterpret_cast<char*>(h), 16) || h[0] != 0x019CE23Cu) return false;
    const uint64_t count = h[1], table = h[2], namesLen = h[3];
    if (count > 1000000 || table + count * 22 > size || namesLen > size) return false;
    std::vector<uint8_t> recs(static_cast<size_t>(count * 22)), names(static_cast<size_t>(namesLen));
    f.seekg(static_cast<std::streamoff>(table));
    if (!f.read(reinterpret_cast<char*>(recs.data()), static_cast<std::streamsize>(recs.size()))) return false;
    f.seekg(static_cast<std::streamoff>(size - namesLen));
    if (!f.read(reinterpret_cast<char*>(names.data()), static_cast<std::streamsize>(names.size()))) return false;
    const std::string want = Lower(entry);
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t* r = recs.data() + i * 22;
        uint32_t len, off, nameOff; uint16_t nameLen;
        std::memcpy(&len, r + 4, 4); std::memcpy(&off, r + 8, 4); std::memcpy(&nameLen, r + 16, 2); std::memcpy(&nameOff, r + 18, 4);
        if (!nameLen || static_cast<uint64_t>(nameOff) + nameLen > namesLen) continue;
        if (Lower(std::string(reinterpret_cast<const char*>(names.data()) + nameOff, nameLen)) != want) continue;
        if (static_cast<uint64_t>(off) + len > size || len > maxBytes) return false;
        out.resize(len);
        f.seekg(off);
        return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(len)));
    }
    return false;
}

struct Files {
    std::string modDir, gameDir;   // "" = not known
    std::string modFrom, gameFrom; // how each was found (for the log)
    std::vector<std::string> otherGames; // further game folders found and not taken (GAME_DIR picks one of them)

    bool Any() const { return !modDir.empty() || !gameDir.empty(); }
    // The file `rel` (e.g. "maps/zone3xobr-lmp.mob"): the mod's copy, else the game's; "" when neither has it.
    std::string Find(const std::string& rel, bool* inMod = nullptr) const {
        std::error_code ec;
        for (int k = 0; k < 2; ++k) {
            const std::string& base = k == 0 ? modDir : gameDir;
            const std::string p = ResolveCI(base, rel);
            if (!p.empty() && fs::is_regular_file(p, ec)) { if (inMod) *inMod = k == 0; return p; }
        }
        return "";
    }
    bool Read(const std::string& rel, std::vector<uint8_t>& out, std::string* where = nullptr, size_t maxBytes = 64u << 20) const {
        const std::string p = Find(rel);
        if (p.empty()) return false;
        std::error_code ec;
        const auto n = fs::file_size(p, ec);
        if (ec || n > maxBytes) return false;
        std::ifstream f(p, std::ios::binary);
        out.resize(static_cast<size_t>(n));
        if (!f || !f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(n))) return false;
        if (where) *where = p;
        return true;
    }
    // An entry of an archive (e.g. "res/aiinfo.res", "tileDesc.reg"): the mod's archive first when it holds the entry, else the game's.
    bool ReadFromRes(const std::string& resRel, const std::string& entry, std::vector<uint8_t>& out, std::string* where = nullptr) const {
        std::error_code ec;
        for (int k = 0; k < 2; ++k) {
            const std::string p = ResolveCI(k == 0 ? modDir : gameDir, resRel);
            if (!p.empty() && fs::is_regular_file(p, ec) && ReadResEntry(p, entry, out)) { if (where) *where = p + ":" + entry; return true; }
        }
        return false;
    }
    std::string Describe() const {
        return "mod folder: " + (modDir.empty() ? std::string("none") : modDir + " (" + modFrom + ")") +
               "; game folder: " + (gameDir.empty() ? std::string("none") : gameDir + " (" + gameFrom + ")") +
               (otherGames.empty() ? std::string() : "; also found (GAME_DIR to use one): " + Join(otherGames));
    }
    static std::string Join(const std::vector<std::string>& v) { std::string s; for (const auto& x : v) s += (s.empty() ? "" : ", ") + x; return s; }
};

// ---- finding the game folder ----------------------------------------------------------------------------------------------

namespace detail {
const char* const kRegKeys[] = {"Software\\Nival Interactive\\EvilIslands\\Path Settings", "Software\\Gipat.ru\\EI_Starter\\EvilIslands\\Path Settings"};
const char* const kGuesses[] = {"Evil Islands", "Program Files (x86)/Evil Islands", "Program Files/Evil Islands", "GOG Games/Evil Islands"};

inline std::string Trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0; while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

#ifndef _WIN32
// "C:\\Evil Islands\\" inside a Wine prefix: <prefix>/dosdevices/c: (a link to drive_c), or <prefix>/drive_c for C:.
inline std::string WinePath(const std::string& prefix, const std::string& win) {
    if (win.size() < 2 || win[1] != ':') return "";
    std::string rest = win.substr(2);
    for (char& c : rest) if (c == '\\') c = '/';
    while (!rest.empty() && rest.back() == '/') rest.pop_back();
    const char drive = static_cast<char>(std::tolower(static_cast<unsigned char>(win[0])));
    std::error_code ec;
    std::string root = prefix + "/dosdevices/" + std::string(1, drive) + ":";
    if (!fs::is_directory(root, ec)) root = drive == 'c' ? prefix + "/drive_c" : "";
    if (root.empty()) return "";
    return rest.empty() ? root : ResolveCI(root, rest);
}

// "Work Path" of the game's key in the prefix's user.reg (Wine's text dump of HKCU: [Software\\Nival Interactive\\...] then
// "Name"="value" lines, backslashes doubled).
inline std::string RegWorkPath(const std::string& prefix, std::string& key) {
    std::ifstream f(prefix + "/user.reg");
    if (!f) return "";
    std::string line, section;
    std::string found[2];
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] == '[') { const size_t e = line.find(']'); section = Lower(line.substr(1, e == std::string::npos ? 0 : e - 1)); continue; }
        if (Lower(line).rfind("\"work path\"=\"", 0) != 0) continue;
        for (int k = 0; k < 2; ++k) {
            std::string want;
            for (const char* p = detail::kRegKeys[k]; *p; ++p) { want += *p; if (*p == '\\') want += '\\'; }
            if (section != Lower(want)) continue;
            std::string v = line.substr(13);
            if (!v.empty() && v.back() == '"') v.pop_back();
            std::string un;
            for (size_t i = 0; i < v.size(); ++i) { if (v[i] == '\\' && i + 1 < v.size()) ++i; un += v[i]; }
            found[k] = un;
        }
    }
    for (int k = 0; k < 2; ++k) if (!found[k].empty()) { key = kRegKeys[k]; return found[k]; }
    return "";
}

// The prefixes of the Lutris games (`prefix:` in their configs, the files in name order; installer script lines with $GAMEDIR
// are skipped).
inline void LutrisPrefixes(std::vector<std::string>& out) {
    const char* home = std::getenv("HOME");
    if (!home) return;
    std::error_code ec;
    for (const std::string& dir : {std::string(home) + "/.config/lutris/games", std::string(home) + "/.local/share/lutris/games"}) {
        std::vector<fs::path> ymls;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == ".yml") ymls.push_back(it->path());
        std::sort(ymls.begin(), ymls.end());
        for (const fs::path& y : ymls) {
            std::ifstream f(y);
            std::string line;
            while (std::getline(f, line)) {
                line = Trim(line);
                if (line.rfind("prefix:", 0) != 0) continue;
                std::string v = Trim(line.substr(7));
                if (v.size() >= 2 && (v[0] == '\'' || v[0] == '"')) v = v.substr(1, v.size() - 2);
                while (v.size() > 1 && v.back() == '/') v.pop_back();
                if (!v.empty() && v[0] == '/' && v.find('$') == std::string::npos && std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
            }
        }
    }
}

// The game folder of one Wine prefix: its registry's Work Path, the usual install folders, else any folder of drive_c one or
// two levels down (GOG's "GOG Games\Evil Islands", a renamed copy).
inline std::string PrefixGameDir(const std::string& pf, std::string& how) {
    std::string key;
    const std::string reg = WinePath(pf, RegWorkPath(pf, key));
    if (!reg.empty() && LooksLikeGameFolder(reg)) { how = "registry " + key; return reg; }
    std::error_code ec;
    const std::string drive = pf + "/drive_c";
    if (!fs::is_directory(drive, ec)) return "";
    for (const char* g : kGuesses) {
        const std::string p = ResolveCI(drive, g);
        if (!p.empty() && LooksLikeGameFolder(p)) { how = "the usual install folder"; return p; }
    }
    std::vector<fs::path> dirs;
    for (fs::directory_iterator a(drive, ec), end; !ec && a != end; a.increment(ec)) {
        std::error_code e2;
        const std::string n = Lower(a->path().filename().string());
        if (!a->is_directory(e2) || n == "windows" || n == "users" || n == "programdata") continue;
        dirs.push_back(a->path());
        for (fs::directory_iterator b(a->path(), e2), end2; !e2 && b != end2; b.increment(e2)) { std::error_code e3; if (b->is_directory(e3)) dirs.push_back(b->path()); }
    }
    std::sort(dirs.begin(), dirs.end());
    for (const fs::path& d : dirs) if (LooksLikeGameFolder(d.string())) { how = "found in drive_c"; return d.string(); }
    return "";
}
#else
inline std::string RegWorkPath(std::string& key) {
    for (const char* k : kRegKeys) {
        char buf[1024] = {}; DWORD n = sizeof buf - 1;
        if (RegGetValueA(HKEY_CURRENT_USER, k, "Work Path", RRF_RT_REG_SZ, nullptr, buf, &n) == ERROR_SUCCESS && buf[0]) { key = k; return buf; }
    }
    return "";
}
#endif
} // namespace detail

inline std::string StripSlash(std::string s) { while (s.size() > 3 && (s.back() == '/' || s.back() == '\\')) s.pop_back(); return s; }

// The game folder: `configured` when set (taken as it is, even when it does not look like one: the user chose it), else found.
// `others`: further game folders found (Linux: other prefixes), for the log.
inline std::string FindGameDir(const std::string& configured, std::string& from, std::vector<std::string>* others = nullptr) {
    if (!configured.empty()) { from = "GAME_DIR"; return StripSlash(configured); }
#ifdef _WIN32
    (void)others;
    std::string key;
    const std::string reg = StripSlash(detail::RegWorkPath(key));
    if (!reg.empty() && LooksLikeGameFolder(reg)) { from = "registry HKCU\\" + key; return reg; }
    for (const char* g : detail::kGuesses) {
        std::string p = std::string("C:\\") + g;
        for (char& c : p) if (c == '/') c = '\\';
        if (LooksLikeGameFolder(p)) { from = "the usual install folder"; return p; }
    }
#else
    // Every prefix may hold a game (this PC: the original in one Lutris prefix, "Evil Islands LiA" (Lost in Astral) in another).
    // The one in a folder named "Evil Islands" (the CD and GOG installers' name) is the original; else the first found.
    std::vector<std::string> prefixes;
    if (const char* wp = std::getenv("WINEPREFIX")) prefixes.push_back(StripSlash(wp));
    const size_t lutrisFrom = prefixes.size();
    detail::LutrisPrefixes(prefixes);
    const size_t lutrisTo = prefixes.size();
    if (const char* home = std::getenv("HOME")) prefixes.push_back(std::string(home) + "/.wine");
    std::vector<std::pair<std::string, std::string>> found; // folder, how
    for (size_t i = 0; i < prefixes.size(); ++i) {
        std::string how;
        std::string dir = detail::PrefixGameDir(prefixes[i], how);
        if (dir.empty()) continue;
        std::error_code ec;
        const fs::path canon = fs::weakly_canonical(dir, ec); // dosdevices/c: -> drive_c
        if (!ec) dir = canon.string();
        bool dup = false; for (const auto& f : found) dup |= f.first == dir;
        if (dup) continue;
        found.push_back({dir, std::string(i < lutrisFrom ? "$WINEPREFIX " : i < lutrisTo ? "Lutris prefix " : "Wine prefix ") + prefixes[i] + ", " + how});
    }
    size_t pick = 0;
    for (size_t i = 0; i < found.size(); ++i) if (Lower(fs::path(found[i].first).filename().string()) == "evil islands") { pick = i; break; }
    if (pick < found.size()) {
        from = found[pick].second;
        if (others) for (size_t i = 0; i < found.size(); ++i) if (i != pick) others->push_back(found[i].first);
        return found[pick].first;
    }
#endif
    from.clear();
    return "";
}

// The mod folder: `configured` when set, else the parent of the character's folder when it holds maps or res.
inline std::string FindModDir(const std::string& configured, const std::string& character, std::string& from) {
    if (!configured.empty()) { from = "MOD_DIR"; return StripSlash(configured); }
    from.clear();
    if (character.empty()) return "";
    const fs::path mp = fs::path(character).parent_path();
    if (mp.empty() || !mp.has_parent_path()) return "";
    const std::string dir = mp.parent_path().string();
    if (ResolveCI(dir, "maps").empty() && ResolveCI(dir, "res").empty()) return "";
    from = "the character's folder";
    return dir;
}

inline Files Detect(const std::string& modDirCfg, const std::string& gameDirCfg, const std::string& character) {
    Files f;
    f.modDir = FindModDir(modDirCfg, character, f.modFrom);
    f.gameDir = FindGameDir(gameDirCfg, f.gameFrom, &f.otherGames);
    std::error_code ec;
    if (!f.modDir.empty() && !f.gameDir.empty() && fs::equivalent(f.modDir, f.gameDir, ec)) { f.modDir.clear(); f.modFrom.clear(); } // the character lives in the game's own mp folder
    return f;
}

} // namespace gamefiles
