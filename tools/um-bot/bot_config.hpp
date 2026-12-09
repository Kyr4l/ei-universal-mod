// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// um-bot's settings: how the bot builds and plays, and where it connects. Saved as key=value lines in
// um-bot.cfg next to the program.
#pragma once

#include <cstdio>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace bot {

enum class Role { Fighter, Tank, Archer };   // the builds: a melee fighter (damage), a melee tank (defence), an archer
inline int RoleKind(Role r) { return r == Role::Archer ? 1 : 0; } // what the planners use: 0 melee, 1 ranged
enum class Priority { HealPlayer, FocusPlayerTarget, GuardPlayer };
enum class Engagement { Passive, Defensive, Aggressive };
enum class Pace { MatchPlayer, AlwaysRun, AlwaysWalk };

struct Config {
    // Connection
    std::string host = "127.0.0.1";
    int port = 8888;
    std::string name = "Companion";
    std::string language = "en";  // the window's language: en, ru
    std::string character;       // the bot's character: a .mp file of the game's (or a mod's) mp folder
    std::string database;        // databaselmp.res / database.res (item and spell names; the Healing spell): empty = look beside the mp folder
    std::string gameDir;         // the original game's folder (with maps and res): empty = found (the registry's Work Path, the usual folders; on Linux inside the Wine / Lutris prefixes)
    std::string modDir;          // the mod's folder (its maps and res come first): empty = the parent of the character's mp folder
    bool saveProgress = true;    // write the party the server sends (experience, items) back into the character's .mp
    // Build
    Role role = Role::Archer;
    int tankiness = 30;          // 0 all damage .. 100 all defence (where skill points and gear go)
    std::string gearTarget;      // the gear the bot builds in priority ("bone long bow:dragon red bones; gipat highest plate"), empty = auto (from the role and the slider)
    bool shop = true;            // buy, sell and equip at the camp's shop before a quest
    bool acceptSwaps = true;     // answer a player's swap request (click on its head in the lobby): the bot takes what is offered and gives nothing
    bool announce = true;        // say in the chat what it does at the camp (bought, sold, trained, spells)
    bool leaveAtExit = true;     // leave the quest zone first when the host stands in a zone exit (the host cannot leave while players are still in it)
    bool grow = true;            // spend the free experience (skills, abilities) in the camp before a quest
    // Behaviour
    Priority priority = Priority::HealPlayer;
    int healPlayerBelow = 50;    // % of the player's health
    int healSelfBelow = 35;      // % of its own health
    int manaReserve = 20;        // % of mana kept for heals
    bool usePotions = true;
    Engagement engagement = Engagement::Defensive;
    // Movement
    float followDistance = 4.0f; // world units behind the player
    float leashDistance = 25.0f; // past this, drop the fight and come back
    Pace pace = Pace::MatchPlayer; // MatchPlayer: run, walk, sneak and crawl like the player

    std::string path;            // the file it was read from / is written to
};

// The folder of the running program (where um-bot.cfg lives).
inline std::string ProgramDir() {
    char buf[4096] = {};
#ifdef _WIN32
    const DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf - 1);
    std::string p(buf, n);
    const size_t slash = p.find_last_of("\\/");
#else
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    std::string p(buf, n > 0 ? static_cast<size_t>(n) : 0);
    const size_t slash = p.find_last_of('/');
#endif
    return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

inline void Load(Config& c) {
    if (c.path.empty()) c.path = ProgramDir() + "/um-bot.cfg";
    std::ifstream in(c.path);
    std::string line;
    auto clampi = [](int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#') continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        const int i = std::atoi(v.c_str());
        if (k == "HOST") c.host = v;
        else if (k == "PORT") c.port = clampi(i, 1, 65535);
        else if (k == "NAME") c.name = v;
        else if (k == "CHARACTER") c.character = v;
        else if (k == "DATABASE") c.database = v;
        else if (k == "GAME_DIR") c.gameDir = v;
        else if (k == "MOD_DIR") c.modDir = v;
        else if (k == "SAVE_PROGRESS") c.saveProgress = i != 0;
        else if (k == "LANGUAGE") c.language = v;
        else if (k == "ROLE") c.role = i == 1 ? Role::Archer : Role::Fighter; // the old setting: 0 melee, 1 ranged, (2 mage, 3 hybrid are gone)
        else if (k == "BUILD") c.role = static_cast<Role>(clampi(i, 0, 2));
        else if (k == "GEAR_TARGET") c.gearTarget = v;
        else if (k == "SHOP") c.shop = i != 0;
        else if (k == "GROW") c.grow = i != 0;
        else if (k == "ANNOUNCE") c.announce = i != 0;
        else if (k == "LEAVE_AT_EXIT") c.leaveAtExit = i != 0;
        else if (k == "SWAPS") c.acceptSwaps = i != 0;
        else if (k == "TANKINESS") c.tankiness = clampi(i, 0, 100);
        else if (k == "PRIORITY") c.priority = static_cast<Priority>(clampi(i, 0, 2));
        else if (k == "HEAL_PLAYER_BELOW") c.healPlayerBelow = clampi(i, 0, 100);
        else if (k == "HEAL_SELF_BELOW") c.healSelfBelow = clampi(i, 0, 100);
        else if (k == "MANA_RESERVE") c.manaReserve = clampi(i, 0, 100);
        else if (k == "USE_POTIONS") c.usePotions = i != 0;
        else if (k == "ENGAGEMENT") c.engagement = static_cast<Engagement>(clampi(i, 0, 2));
        else if (k == "FOLLOW_DISTANCE") c.followDistance = static_cast<float>(std::atof(v.c_str()));
        else if (k == "LEASH_DISTANCE") c.leashDistance = static_cast<float>(std::atof(v.c_str()));
        else if (k == "PACE") c.pace = static_cast<Pace>(clampi(i, 0, 2));
    }
}

inline bool Save(const Config& c) {
    std::ofstream o(c.path, std::ios::trunc);
    if (!o) return false;
    o << "# um-bot settings\n"
      << "HOST=" << c.host << "\nPORT=" << c.port << "\nNAME=" << c.name << "\nCHARACTER=" << c.character << "\nDATABASE=" << c.database << "\nGAME_DIR=" << c.gameDir << "\nMOD_DIR=" << c.modDir << "\nSAVE_PROGRESS=" << (c.saveProgress ? 1 : 0) << "\nLANGUAGE=" << c.language << "\n"
      << "BUILD=" << static_cast<int>(c.role) << "\nTANKINESS=" << c.tankiness << "\nGEAR_TARGET=" << c.gearTarget << "\nSHOP=" << (c.shop ? 1 : 0) << "\nGROW=" << (c.grow ? 1 : 0) << "\nSWAPS=" << (c.acceptSwaps ? 1 : 0) << "\nANNOUNCE=" << (c.announce ? 1 : 0) << "\nLEAVE_AT_EXIT=" << (c.leaveAtExit ? 1 : 0) << "\n"
      << "PRIORITY=" << static_cast<int>(c.priority) << "\nHEAL_PLAYER_BELOW=" << c.healPlayerBelow
      << "\nHEAL_SELF_BELOW=" << c.healSelfBelow << "\nMANA_RESERVE=" << c.manaReserve << "\nUSE_POTIONS=" << (c.usePotions ? 1 : 0) << "\n"
      << "ENGAGEMENT=" << static_cast<int>(c.engagement) << "\n"
      << "FOLLOW_DISTANCE=" << c.followDistance << "\nLEASH_DISTANCE=" << c.leashDistance << "\nPACE=" << static_cast<int>(c.pace) << "\n";
    return static_cast<bool>(o);
}

} // namespace bot
