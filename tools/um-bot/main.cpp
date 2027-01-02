// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// um-bot: a companion player for Evil Islands multiplayer. It is meant to join a game like a normal
// player (its own network client, no game copy) and play alongside a human: follow, heal, fight their
// targets, by the settings of this window.
//
// Skeleton: the settings and the window. The network client (the game's UDP protocol, port 8888) is not
// written yet: Connect only says so. See README.md for the plan.
#include "net.hpp" // first: winsock2.h before windows.h
#include "growth.hpp"
#include "shop.hpp"
#include "spells.hpp"

#include <GLFW/glfw3.h>

#include <chrono>
#include <cstdio>
#include <thread>
#include <deque>
#include <string>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"

#include "bot_config.hpp"
#include "i18n.hpp"           // um-multitool's translations (lang/ru.txt)
#include "icon_data.hpp"       // the window icon (the Sacred flower)
#include "mp_file.hpp"         // um-multitool's .mp reader (../um-multitool)
#include "viewer/item_db.hpp"  // item names (the database beside the character's mp folder)
#include "viewer/ui_common.hpp" // the file dialog

#include <cstdlib>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <set>
#include <fstream>
#include <iterator>

static const char* const kVersion = "0.1.35";


struct App {
    bot::Config cfg;
    bool dirty = false;               // settings changed since the last save
    std::deque<std::string> log;      // newest last
    net::Client client;
    size_t clientLogShown = 0;
    unsigned shopSeed = 1; bool shopped = false; double shopWaitFrom = 0; // the camp's shop: one stock draw per session, visited once before the quest
    bool keepConnected = false;       // the user pressed Connect: reconnect after a failure
    double retryAt = 0; int retries = 0;
    mp::Character character;          // the loaded .mp
    std::string characterError;
    std::string characterFor;         // the path it was loaded from
    bool nameDirty = false;           // the name was changed, not saved yet
    items::Database db;               // for the equipment's names (<mp folder>/../res/databaselmp.res)
    std::string dbFor;                // the database choice + character it was looked for
    std::string dbPath;               // the file it was loaded from ("" = none found)
    bool dbLoaded = false;
    gamefiles::Files files;           // the mod's and the game's folders (the zones' map files)
    std::string filesFor;             // the settings + character they were found for
    void Log(const std::string& s, bool toFile = true) {
        if (toFile) net::BotLogLine(s);
        log.push_back(s);
        while (log.size() > 200) log.pop_front();
    }
};

// A combo over an enum's labels; true when changed.
template <typename E, size_t N>
static bool EnumCombo(const char* label, E& value, const char* const (&names)[N]) {
    int i = static_cast<int>(value);
    if (!ImGui::Combo(label, &i, names, static_cast<int>(N))) return false;
    value = static_cast<E>(i);
    return true;
}

// The database (item and spell names): the chosen file, else <mp folder>/../res/databaselmp.res or database.res. Returns the file it loaded ("" if none).
static std::string LoadDb(const bot::Config& cfg, items::Database& db) {
    std::vector<std::string> tries;
    if (!cfg.database.empty()) tries.push_back(cfg.database);
    else {
        std::string dir = cfg.character;
        const size_t slash = dir.find_last_of("/\\");
        dir = slash == std::string::npos ? "." : dir.substr(0, slash);
        for (const char* rel : {"/../res/databaselmp.res", "/../res/database.res"}) tries.push_back(dir + rel);
    }
    for (const std::string& path : tries) {
        std::ifstream f(path, std::ios::binary);
        if (!f) continue;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::string err;
        if (items::LoadDatabaseRes(bytes, path.substr(path.find_last_of("/\\") == std::string::npos ? 0 : path.find_last_of("/\\") + 1), db, err)) return path;
    }
    return "";
}
static std::string Lower(std::string v) { for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return v; }
static const mp::Object* FindObject(const mp::Character& ch, uint32_t id) {
    for (const auto& list : ch.lists) for (const mp::Object& o : list) if (o.id == id) return &o;
    return nullptr;
}
// The belt slot of the healing potion (a QuickItems row whose spell starts with "healing"): the database says which potion heals; -1 when none / no database.
static int FindHealPotionSlot(const mp::Character& ch, const items::Database& db) {
    if (ch.members.empty()) return -1;
    const auto& belt = ch.members[0].lists[1];
    for (size_t i = 0; i < belt.size(); ++i) {
        const mp::Object* o = FindObject(ch, belt[i]);
        if (!o || o->kind != 0x3006) continue;
        const auto& q = db.List(items::Category::QuickItems);
        if (o->b < q.size() && Lower(q[o->b].spell).rfind("healing", 0) == 0) return static_cast<int>(i);
    }
    return -1;
}
// The index in the hero's spell items (the .mp's 4th list: spell containers) of a container holding the Healing spell: the container's block holds its spell object's id at +40,
// the spell object (the party's spell list) refers to a SpellPrototypes row whose code name is "healing". A cast order's spell id (no bit 31) is this index. -1: none.
static int FindHealSpellSlot(const mp::Character& ch, const items::Database& db) {
    if (ch.members.empty()) return -1;
    const auto& slots = ch.members[0].lists[3];
    for (size_t i = 0; i < slots.size(); ++i) {
        const mp::Object* c = FindObject(ch, slots[i]);
        if (!c || c->kind != 0x3008 || c->detail.size() < 44) continue;
        uint32_t spellId; std::memcpy(&spellId, &c->detail[40], 4);
        const mp::Object* sp = FindObject(ch, spellId);
        if (sp && sp->kind == 0x3002 && sp->b < db.spells.size() && Lower(db.spells[sp->b].code) == "healing") return static_cast<int>(i);
    }
    return -1;
}

// The range of the weapon in hand (database column Range: bows 10-18, crossbows 12-22; 0 = melee or no database).
static float WieldedRange(const mp::Character& ch, const items::Database& db) {
    if (ch.members.empty()) return 0;
    const auto& weapons = db.List(items::Category::Weapons);
    const mp::Object* o = FindObject(ch, mp::WieldedId(ch.members[0]));
    return o && o->kind == 0x3004 && o->b < weapons.size() ? weapons[o->b].n[23] : 0.0f;
}

// The spells the client casts: the Healing spell.
static void SetSpellSlots(net::Client& client, const mp::Character& ch, const items::Database& db, const bot::Config&) {
    client.healSpellSlot = FindHealSpellSlot(ch, db);
}

// The character .mp's decompressed content: what the bot uploads when entering a quest.
static std::vector<uint8_t> MpRaw(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), {}), raw;
    std::string err;
    if (!in || !mp::Unpack(file, raw, err)) raw.clear();
    return raw;
}

// What the camp's shop of the session's allod offers: which allod the quests of the session belong to (its quest list / the chosen quest), the shop number, and this session's draw of items
// and spell blueprints (one draw per session: the stock stays the same for every visit of the shop in it).
struct ShopCtx { int shopNo = 0; std::string why; std::string allod; std::vector<shop::Offer> stock; std::vector<spells::StockSpell> spellStock; std::vector<spells::StockRune> runeStock; };
static bool MakeShopCtx(const mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, unsigned seed, ShopCtx& ctx) {
    std::mt19937 rng(seed);
    std::string mapsDir;
    { std::string dir = cfg.character; const size_t slash = dir.find_last_of("/\\"); if (slash != std::string::npos) mapsDir = dir.substr(0, slash) + "/../maps"; }
    std::string allod = client.chosenQuest.empty() ? "" : shop::AllodOfQuest(client.chosenQuest, mapsDir);
    if (allod.empty() || allod == "final") { // the quest list of the session: the allod most of its quests belong to
        std::map<std::string, int> votes;
        for (const std::string& q : client.QuestFiles()) { const std::string a = shop::AllodOfQuest(q, mapsDir); if (!a.empty() && a != "final") ++votes[a]; }
        int best = 0; for (const auto& kv : votes) if (kv.second > best) { best = kv.second; allod = kv.first; }
    }
    ctx.allod = allod;
    ctx.shopNo = shop::ShopOfAllod(allod);
    if (!ctx.shopNo || ch.members.empty() || db.materials.empty()) {
        ctx.why = db.materials.empty() ? "no item database loaded (set DATABASE, or put databaselmp.res in <character folder>/../res)"
                : ch.members.empty() ? "the character has no members"
                : "the allod of the quest is unknown (chosen quest '" + client.chosenQuest + "', " + std::to_string(client.QuestFiles().size()) + " quests listed, maps folder " + mapsDir + ")";
        return false;
    }
    ctx.stock = shop::Stock(db, ctx.shopNo, rng);
    ctx.spellStock = spells::Stock(db, ctx.shopNo, rng);
    ctx.runeStock = spells::RuneStock(db, ctx.shopNo, rng);
    return true;
}

// The camp's shop before a quest: what to buy and sell for the role and the gear target, applied to the character, saved, and handed to the client for the quest entry.
// Returns what to log ("" when nothing to do).
static std::string DoShopping(mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, const ShopCtx& ctx, const std::string& path) {
    shop::Prefs pf;
    pf.role = bot::RoleKind(cfg.role); pf.tankiness = cfg.tankiness; pf.wishes = shop::ParseWishes(cfg.gearTarget);
    const shop::Plan plan = shop::MakePlan(db, ch, pf, ctx.stock);
    if (plan.buy.empty() && plan.sell.empty() && plan.repair.empty() && plan.potionAdd == 0) {
        std::string none = "shop " + std::to_string(ctx.shopNo) + " (" + ctx.allod + "): nothing to buy or sell (" + std::to_string(ctx.stock.size()) + " items in stock, money " + std::to_string(plan.money) + ")";
        for (const std::string& n : plan.notes) none += "\n  " + n;
        return none;
    }
    std::string text = "shop " + std::to_string(ctx.shopNo) + " (" + ctx.allod + "): " + shop::Apply(db, ch, plan);
    for (const std::string& n : plan.notes) text += "\n  " + n;
    if (cfg.announce) { // the useful part, in the chat: what it bought (with the price), what it sold, repairs, potions, what is left
        std::string bought; long soldFor = 0, repairFor = 0;
        for (const std::string& n : plan.notes) {
            const size_t colon = n.find(": ");
            if (colon != std::string::npos && (n.compare(0, 6, "weapon") == 0 || n.compare(0, 5, "armor") == 0 || n.compare(0, 6, "wished") == 0)) bought += (bought.empty() ? "" : ", ") + n.substr(colon + 2);
            else if (n.compare(0, 9, "sell loot") == 0) soldFor += std::atol(n.substr(n.rfind(" for ") + 5).c_str());
            else if (n.compare(0, 6, "repair") == 0) repairFor += std::atol(n.substr(n.rfind(" for ") + 5).c_str());
        }
        if (!bought.empty()) client.Say("bought: " + bought);
        if (soldFor > 0) client.Say("sold loot for " + std::to_string(soldFor));
        if (!plan.repair.empty()) client.Say("repaired " + std::to_string(plan.repair.size()) + " item(s) for " + std::to_string(repairFor));
        if (plan.potionAdd > 0) client.Say("bought " + std::to_string(plan.potionAdd) + " healing potions");
        if (!bought.empty() || soldFor > 0 || !plan.repair.empty()) client.Say("money left: " + std::to_string(plan.money));
    }
    std::string err;
    if (!path.empty() && !mp::Save(path, ch, err)) return text + "\n  not saved: " + err;
    client.SetMpRaw(mp::Serialize(ch));
    return text;
}

// The spell constructor: the Healing spell for the bot's job as a companion (blueprint from the shop, made at once like the camp's constructor does with no runes).
static std::string DoSpells(mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, const ShopCtx& ctx, const std::string& path) {
    const spells::Plan plan = spells::MakePlan(db, ch, ctx.spellStock, ctx.runeStock);
    std::string text = spells::Apply(db, ch, plan);
    for (const std::string& n : plan.notes) text += (text.empty() ? "" : "\n") + n;
    if (cfg.announce) {
        for (const spells::Buy& b : plan.buys) client.Say((plan.replaced.empty() ? "made the spell " : "made a stronger ") + db.spells[static_cast<size_t>(b.row)].name + (b.runes.empty() ? std::string() : " with " + std::to_string(b.runes.size()) + " rune(s)") + " (" + std::to_string(static_cast<long>(b.cost)) + ")");
        if (!plan.equips.empty()) client.Say("equipped a spell");
    }
    if (plan.buys.empty() && plan.equips.empty()) return text;
    std::string err;
    if (!path.empty() && !mp::Save(path, ch, err)) return text + "\n  not saved: " + err;
    client.SetMpRaw(mp::Serialize(ch));
    return text;
}

// The camp's skills window before a quest: the free experience spent on skills and abilities for the role (growth.hpp), applied to the character, saved and handed to the client.
static std::string DoGrowth(mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, const ShopCtx& ctx, const std::string& path) {
    if (ch.members.empty() || db.perks.empty()) return "";
    growth::Prefs pf;
    pf.role = bot::RoleKind(cfg.role); pf.tankiness = cfg.tankiness;
    if (cfg.shop && !ch.members.empty()) { // the skill the Healing spell needs (and the stronger one it would make), when the shop offers the blueprint
        const int heal = spells::RowOfCode(db, "healing");
        const std::vector<int> owned = spells::OwnedRows(ch);
        const mp::Member& me = ch.members[0];
        const bool haveBlueprint = heal >= 0 && std::any_of(ctx.spellStock.begin(), ctx.spellStock.end(), [&](const spells::StockSpell& s) { return s.row == heal && s.count > 0; });
        if (haveBlueprint) {
            const int school = db.spells[static_cast<size_t>(heal)].ni[19];
            const int skill = school <= 2 ? growth::kElemental : school <= 4 ? growth::kSense : growth::kAstral;
            int byte = -1;
            if (std::find(owned.begin(), owned.end(), heal) == owned.end()) byte = spells::SkillByteNeeded(db, me, heal);
            else { // owned: what its runes would need, as far as the money and the mana pool allow
                const spells::Equipped cur = spells::EquippedSpell(ch, heal);
                const spells::Upgrade up = spells::BestVersion(db, me, heal, ctx.runeStock, static_cast<float>(mp::Money(ch)) * 0.5f, true);
                float effect = 0; if (up.ok && !up.runes.empty()) std::memcpy(&effect, up.built.object.data() + 10, 4);
                if (cur.container && effect >= cur.effect * 1.25f) byte = spells::SkillByteForBuilt(db, me, up.built);
            }
            if (byte > 0) pf.minSkill[skill] = std::max(pf.minSkill[skill], byte);
        }
    }
    const growth::Plan plan = growth::MakePlan(db, ch, pf);
    if (plan.buys.empty()) return "";
    std::string text = growth::Apply(db, ch, plan);
    if (cfg.announce) { std::string said; for (const std::string& l : plan.lines) said += (said.empty() ? "" : ", ") + l; client.Say("trained (" + std::to_string(plan.cost) + " exp): " + said); }
    std::string err;
    if (!path.empty() && !mp::Save(path, ch, err)) return text + "\n  not saved: " + err;
    client.SetMpRaw(mp::Serialize(ch));
    return text;
}

// Everything the camp offers before a quest, in the order a player does it: experience first (the abilities weigh in the weapon choice), then the shop.
static std::string DoCamp(mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, unsigned seed, const std::string& path) {
    std::string text;
    ShopCtx ctx;
    const bool haveShop = MakeShopCtx(ch, db, cfg, client, seed, ctx);
    auto add = [&](const std::string& t) { if (!t.empty()) text += (text.empty() ? "" : "\n") + t; };
    if (cfg.grow) add(DoGrowth(ch, db, cfg, client, ctx, path));
    if (cfg.shop && haveShop) { add(DoSpells(ch, db, cfg, client, ctx, path)); add(DoShopping(ch, db, cfg, client, ctx, path)); }
    else if (cfg.shop) add("shop skipped: " + ctx.why);
    SetSpellSlots(client, ch, db, cfg); // a spell made now can be cast in the quest
    return text;
}

// The swap's loot sold at once (the shop only, in this session's stock).
static std::string DoSelling(mp::Character& ch, const items::Database& db, const bot::Config& cfg, net::Client& client, unsigned seed, const std::string& path) {
    ShopCtx ctx;
    return MakeShopCtx(ch, db, cfg, client, seed, ctx) ? DoShopping(ch, db, cfg, client, ctx, path) : std::string();
}

// Items received in a finished swap (the partner's item blobs: u32 id, u32 kind, u16 a, u16 b, 4 bytes, the detail's tail) added to the character's items and backpack, the
// file saved and the new content handed to the client for the next quest entry. Returns what to log.
static std::string AddSwappedItems(mp::Character& ch, const std::vector<std::vector<uint8_t>>& blobs, uint32_t money, const std::string& path, net::Client& client) {
    int added = 0; uint32_t moneyGot = 0;
    if (money) { mp::SetMoney(ch, mp::Money(ch) + money); moneyGot += money; ++added; } // the partner's offered amount
    uint32_t next = 1;
    for (const auto& list : ch.lists) for (const mp::Object& o : list) next = std::max(next, o.id + 1);
    for (const auto& blob : blobs) {
        if (blob.size() < 16) continue;
        mp::Object o;
        std::memcpy(&o.kind, &blob[4], 4); std::memcpy(&o.a, &blob[8], 2); std::memcpy(&o.b, &blob[10], 2);
        const int size = mp::DetailSize(o.kind);
        if (size < 0 || static_cast<int>(blob.size()) != size + 8) continue; // not an item shape we know
        o.id = next++;
        o.detail.resize(8); // the detail: the object's id, a, b, then the blob's tail (the blob has 4 extra bytes after b that the .mp does not)
        std::memcpy(o.detail.data(), &o.id, 4); std::memcpy(o.detail.data() + 4, &o.a, 2); std::memcpy(o.detail.data() + 6, &o.b, 2);
        o.detail.insert(o.detail.end(), blob.begin() + 16, blob.end());
        if (static_cast<int>(o.detail.size()) != size) continue;
        if (o.kind == 0x3007 && o.b == 0 && o.detail.size() >= 48) { // the loot item of row 0 is money: the amount (the count) goes into the purse, as the game's exchange adds it to the party's money
            uint32_t amount; std::memcpy(&amount, &o.detail[44], 4);
            mp::SetMoney(ch, mp::Money(ch) + amount); moneyGot += amount; ++added; continue;
        }
        ch.lists[0].push_back(o); ch.backpack.push_back(o.id); ++added;
    }
    if (!added) return "";
    std::string err;
    const std::vector<uint8_t> raw = mp::Serialize(ch);
    if (!path.empty() && !mp::Save(path, ch, err)) return "swap: " + std::to_string(added) + " items received, but the character was not saved: " + err;
    client.SetMpRaw(raw);
    return "swap: " + std::to_string(added) + " items added to the character" + (moneyGot ? ", money +" + std::to_string(moneyGot) : std::string());
}

// The party the server sent (its 0x80 / 0x83 messages): checked with the .mp reader (must parse and write back the same), then written into the
// character's file. The first save keeps the original as .bak. Returns a message for the log ("" when nothing was saved).
static std::string SaveProgress(net::Client& client, const std::string& path, mp::Character* current = nullptr) {
    std::string said; bool final = false;
    while (!client.partyIn.empty()) {
        net::Client::PartyBlob pb = std::move(client.partyIn.front());
        if (pb.op == 0x83) final = true;
        client.partyIn.erase(client.partyIn.begin());
        mp::Character fresh, base;
        std::string err;
        if (!mp::Parse(pb.bytes, fresh, err) || mp::Serialize(fresh) != pb.bytes || fresh.members.empty()) continue; // not a party
        if (!mp::Load(path, base, err)) continue;                                    // the file must still be a character we understand
        if (mp::Serialize(base) == pb.bytes) continue;                               // nothing new
        fresh.head = base.head; fresh.version = base.version;
        const std::string bak = path + ".bak";
        if (FILE* f = std::fopen(bak.c_str(), "rb")) std::fclose(f);
        else if (FILE* in = std::fopen(path.c_str(), "rb")) {
            std::vector<char> bytes; char buf[4096]; size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) bytes.insert(bytes.end(), buf, buf + n);
            std::fclose(in);
            if (FILE* out = std::fopen(bak.c_str(), "wb")) { std::fwrite(bytes.data(), 1, bytes.size(), out); std::fclose(out); }
        }
        if (mp::Save(path, fresh, err)) {
            said = std::string("saved the character's progress (") + (final ? "on leaving" : "periodic") + ", " + std::to_string(pb.bytes.size()) + " bytes) into " + path;
            if (current) *current = fresh;
            client.SetMpRaw(pb.bytes); // what the next entry uploads is what the server holds now (a death took the inventory to the body: uploading the old one would duplicate it)
        } else said = "progress not saved: " + err;
    }
    return said;
}

static void Tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

static void EnsureDb(App& app) { // (re)load the database when the choice or the character changed
    const std::string key = app.cfg.database + "|" + app.cfg.character;
    if (app.dbFor == key) return;
    app.dbFor = key;
    app.db = items::Database{};
    app.dbPath = LoadDb(app.cfg, app.db);
    app.dbLoaded = !app.dbPath.empty();
}
static void EnsureFiles(App& app) { // (re)find the mod and game folders when the settings or the character changed (the search reads the Wine prefixes: once per change)
    const std::string key = app.cfg.gameDir + "|" + app.cfg.modDir + "|" + app.cfg.character;
    if (app.filesFor == key) return;
    app.filesFor = key;
    app.files = gamefiles::Detect(app.cfg.modDir, app.cfg.gameDir, app.cfg.character);
}
static void SetHealing(App& app) { // the healing potion's belt slot (from the database), and the heal-the-host setting
    EnsureDb(app);
    if (app.dbLoaded) { const int slot = FindHealPotionSlot(app.character, app.db); if (slot >= 0) app.client.potionSlot = slot; SetSpellSlots(app.client, app.character, app.db, app.cfg); }
    app.client.healHostBelow = app.cfg.healPlayerBelow;
}
static void StartConnection(App& app) {
    SetHealing(app);
    app.shopped = false; app.shopWaitFrom = 0; app.shopSeed = std::random_device{}() | 1u;
    app.client.holdEntry = app.cfg.shop || app.cfg.grow; // the quest is entered after the camp visit
    app.client.acceptSwaps = app.cfg.acceptSwaps;
    app.client.leaveAtExit = app.cfg.leaveAtExit; app.client.sayLeaving = app.cfg.announce;
    if (!app.character.members.empty()) {
        const mp::Member& m = app.character.members[0];
        app.client.SetCharacter(m.strings[0], m.strings[4], m.u0, MpRaw(app.characterFor));
    }
    EnsureFiles(app); app.client.SetGameFiles(app.files); // the zones' navigation graphs
    app.client.Connect(app.cfg.host, app.cfg.port);
}
static void ConnectionPanel(App& app) {
    { // the language (um-multitool's table: lang/ru.txt)
        i18n::Lang cur = i18n::Current();
        ImGui::SetNextItemWidth(110);
        if (ImGui::BeginCombo("Language", i18n::NativeName(cur))) {
            for (i18n::Lang l : {i18n::Lang::English, i18n::Lang::Russian})
                if (ImGui::Selectable(i18n::NativeName(l), l == cur)) { i18n::Set(l); app.cfg.language = i18n::Code(l); app.dirty = true; }
            ImGui::EndCombo();
        }
    }
    bot::Config& c = app.cfg;
    const bool idle = app.client.state != net::Client::State::AskingInfo && app.client.state != net::Client::State::LoggingIn &&
                      app.client.state != net::Client::State::Accepted;
    ImGui::BeginDisabled(!idle);
    char host[256];
    std::snprintf(host, sizeof host, "%s", c.host.c_str());
    ImGui::SetNextItemWidth(200);
    if (ImGui::InputText("Server", host, sizeof host)) { c.host = host; app.dirty = true; }
    Tip("The address of the game hosting the session (the player's computer)");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    if (ImGui::InputInt("Port", &c.port, 0)) { c.port = c.port < 1 ? 1 : c.port > 65535 ? 65535 : c.port; app.dirty = true; }
    Tip("The game's UDP port (8888 by default)");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool active = app.client.state == net::Client::State::AskingInfo || app.client.state == net::Client::State::LoggingIn ||
                        app.client.state == net::Client::State::Accepted;
    if (!active) {
        ImGui::BeginDisabled(app.characterFor.empty() || !app.characterError.empty());
        if (ImGui::Button("Connect")) {
            app.keepConnected = true; app.retries = 0;
            StartConnection(app);
        }
        ImGui::EndDisabled();
        Tip("Joins the game: asks the server for its info, then logs in (needs a character)");
    } else if (ImGui::Button("Disconnect")) {
        app.keepConnected = false;
        if (app.client.worldUnit) app.client.LeaveWorld(); // the final save first; it disconnects 2 s later
        else app.client.Disconnect();
    }
    ImGui::SameLine();
    using S = net::Client::State;
    const S st = app.client.state;
    ImGui::TextUnformatted(st == S::Accepted ? "Logged in (the game's messages after the login are not written yet)"
                           : st == S::AskingInfo || st == S::LoggingIn ? "Connecting..."
                           : st == S::Rejected || st == S::Failed ? app.client.error.c_str() : "Not connected");
    if (st == S::Accepted || st == S::LoggingIn)
        ImGui::TextDisabled("Server: %s (key %08X), client id %u", app.client.info.host.c_str(), app.client.info.key, app.client.clientId);

    // The bot's character
    char path[1024];
    std::snprintf(path, sizeof path, "%s", c.character.c_str());
    ImGui::SetNextItemWidth(-160);
    if (ImGui::InputTextWithHint("##character", "the bot's character: a .mp file", path, sizeof path, ImGuiInputTextFlags_EnterReturnsTrue)) {
        c.character = path;
        app.dirty = true;
    }
    Tip("A multiplayer character of the game (its mp folder, e.g. Universal-Mod/mp/8.mp). A fresh character is best:\n"
        "the bot plays and saves it like a player would.");
    ImGui::SameLine();
    std::string picked;
    if (ImGui::Button("Character...") && ui::PickFile(picked)) { c.character = picked; app.dirty = true; }
    EnsureDb(app);
    { // the database: names of the items and spells (the Healing spell needs it)
        char dbp[1024];
        std::snprintf(dbp, sizeof dbp, "%s", c.database.c_str());
        ImGui::SetNextItemWidth(-160);
        if (ImGui::InputTextWithHint("##database", app.dbLoaded ? app.dbPath.c_str() : "the database: databaselmp.res (or database.res)", dbp, sizeof dbp, ImGuiInputTextFlags_EnterReturnsTrue)) { c.database = dbp; app.dirty = true; }
        Tip("The game's (or the mod's) database.res / databaselmp.res: item names, and which belt potion heals (the bot drinks that one).\n"
            "Empty: it looks in the res folder next to the mp folder.");
        ImGui::SameLine();
        std::string dbPicked;
        if (ImGui::Button("Database...") && ui::PickFile(dbPicked)) { c.database = dbPicked; app.dirty = true; }
        if (!app.dbLoaded) ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "%s", i18n::Tr("No database found: no item names, and the bot cannot tell which belt potion heals. Choose database.res or databaselmp.res."));
    }
    EnsureFiles(app);
    { // the game's and the mod's folders: the zones' map files (navigation graphs), the mod's copy first
        auto folderRow = [&](const char* id, std::string& value, const std::string& found, const char* hint, const char* tip, const char* button) {
            char buf[1024];
            std::snprintf(buf, sizeof buf, "%s", value.c_str());
            ImGui::SetNextItemWidth(-160);
            if (ImGui::InputTextWithHint(id, found.empty() ? hint : found.c_str(), buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) { value = buf; app.dirty = true; }
            Tip(tip);
            ImGui::SameLine();
            std::string picked;
            if (ImGui::Button(button) && ui::PickFolder(picked)) { value = picked; app.dirty = true; }
        };
        folderRow("##gamedir", c.gameDir, app.files.gameDir, "the game folder: not found", "The original game's folder (game.exe, maps, res): the zones' maps the mod does not change.\n"
                  "Empty: found by itself (the game's registry path; on Linux inside the Wine and Lutris prefixes). The bot reads it, never writes it.", "Game folder...");
        folderRow("##moddir", c.modDir, app.files.modDir, "the mod folder: none", "The mod's folder (its maps and res come before the game's).\n"
                  "Empty: the folder above the character's mp folder (Universal-Mod for Universal-Mod/mp/10.mp).", "Mod folder...");
        if (!app.files.Any()) ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "%s", i18n::Tr("No game or mod folder found: no zone maps (the bot then relies on the server's paths alone)."));
    }
    if (app.characterFor != c.character) { // (re)load it
        app.characterFor = c.character;
        app.nameDirty = false;
        app.characterError.clear();
        if (!c.character.empty() && !mp::Load(c.character, app.character, app.characterError)) app.Log("Character not read: " + app.characterError);
    }
    if (c.character.empty()) ImGui::TextDisabled("Choose the bot's character (.mp). A fresh one is recommended.");
    else if (!app.characterError.empty()) ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "%s", app.characterError.c_str());
    else if (!app.character.members.empty()) {
        mp::Member& m = app.character.members[0];
        // The bot's name is its character's: "<name> | <clan tag>"; both can be changed here.
        const size_t bar = m.strings[0].find('|');
        auto trim = [](std::string v) {
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(0, 1);
            return v;
        };
        std::string name = trim(bar == std::string::npos ? m.strings[0] : m.strings[0].substr(0, bar));
        const std::string tag = bar == std::string::npos ? "" : trim(m.strings[0].substr(bar + 1));
        char nb[64];
        std::snprintf(nb, sizeof nb, "%s", name.c_str());
        ImGui::BeginDisabled(!idle);
        ImGui::SetNextItemWidth(200);
        if (ImGui::InputText("Name", nb, sizeof nb) && nb[0]) { m.strings[0] = tag.empty() ? std::string(nb) : std::string(nb) + " | " + tag; app.nameDirty = true; }
        ImGui::EndDisabled();
        Tip("The bot's name in the game: its character's (saved into the .mp file)");
        ImGui::SameLine();
        char tb[32];
        std::snprintf(tb, sizeof tb, "%s", tag.c_str());
        ImGui::BeginDisabled(!idle);
        ImGui::SetNextItemWidth(100);
        if (ImGui::InputText("Clan tag", tb, sizeof tb)) {
            std::string t = trim(tb);
            m.strings[0] = t.empty() ? name : name + " | " + t;
            app.nameDirty = true;
        }
        ImGui::EndDisabled();
        Tip("Shown after the name in the game (\"Kevina | BOT\"); empty: no tag");
        if (app.nameDirty) {
            ImGui::SameLine();
            if (ImGui::Button("Save name and tag")) {
                std::string err;
                const std::string bak = c.character + ".bak";
                if (FILE* f = std::fopen(bak.c_str(), "rb")) std::fclose(f);
                else if (FILE* in = std::fopen(c.character.c_str(), "rb")) { // the first save keeps the original
                    std::vector<char> bytes;
                    char buf[4096];
                    size_t n;
                    while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) bytes.insert(bytes.end(), buf, buf + n);
                    std::fclose(in);
                    if (FILE* out = std::fopen(bak.c_str(), "wb")) { std::fwrite(bytes.data(), 1, bytes.size(), out); std::fclose(out); }
                }
                if (mp::Save(c.character, app.character, err)) { app.nameDirty = false; app.Log("Saved the name and clan tag into " + c.character); }
                else app.Log("Name and tag not saved: " + err);
            }
        }
        ImGui::TextDisabled("%s, experience %.0f, money %u, %zu items", m.strings[4].c_str(), mp::GetF(m.stats, mp::kExpTotal),
                            mp::Money(app.character), app.character.lists[0].size());
    }
}

static void BuildPanel(App& app) {
    bot::Config& c = app.cfg;
    static const char* const kRoles[] = {"Fighter", "Tank", "Archer"};
    ImGui::SetNextItemWidth(200);
    if (EnumCombo("Build", c.role, kRoles)) { app.dirty = true; c.tankiness = c.role == bot::Role::Tank ? 80 : 30; } // each build has its own default of the slider
    Tip("What the bot builds and plays:\n"
        "Fighter: a melee weapon, damage first\n"
        "Tank: a melee weapon, armour and health first\n"
        "Archer: bows and crossbows\n"
        "All of them keep a Healing spell, made stronger with runes when the money and the skill allow.");
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderInt("Damage <-> Defence", &c.tankiness, 0, 100, i18n::Tr("%d%% defence"));
    Tip("Where its skill points and gear go: 0 all damage, 100 all defence (health, armour)");
    app.dirty |= ImGui::Checkbox("Shop before quests", &c.shop);
    Tip("Before entering a quest it visits the camp's shop of the allod (Gipath, Ingos, Suslanger or Jigran: found from the quests of the session): sells loot and old gear, buys and wears\n"
        "what its role and the Damage <-> Defence slider call for, within its money and what it can carry. It needs the database (see below).");
    app.dirty |= ImGui::Checkbox("Accept swaps", &c.acceptSwaps);
    Tip("A player can click the bot's head in the lobby to offer a swap: the bot takes what is offered (loot it sells for money) and gives nothing. Off: it ignores swap requests.");
    app.dirty |= ImGui::Checkbox("Leave first at an exit", &c.leaveAtExit);
    Tip("When the host stands in a zone exit the bot leaves the zone first: the host cannot leave while other players are still in it. The host can also type \"bot leave\" in the chat.");
    app.dirty |= ImGui::Checkbox("Report in chat", &c.announce);
    Tip("Says in the game's chat what it did at the camp: what it bought and for how much, what it sold, repairs, training and spells.");
    app.dirty |= ImGui::Checkbox("Spend experience", &c.grow);
    Tip("Before entering a quest it spends its free experience in the camp like a player: skill points and abilities for the role and the Damage <-> Defence slider, at the game's\n"
        "prices (a melee build raises Melee and the wielded weapon's ability, a ranged one Archery, a mage the magic skills). It needs the database (see below).");
    char gt[512];
    std::snprintf(gt, sizeof gt, "%s", c.gearTarget.c_str());
    ImGui::SetNextItemWidth(-130);
    if (ImGui::InputTextWithHint("##geartarget", "auto: built from the role", gt, sizeof gt)) { c.gearTarget = gt; app.dirty = true; }
    ImGui::SameLine(); ImGui::TextUnformatted("Gear target");
    Tip("Gear it builds first and keeps, separated by ';': an item name, optionally with a material after ':'\n"
        "e.g.  bone long bow:dragon red bones; gipat highest plate\n"
        "While the shop does not offer it (its materials are drawn anew every session) the bot saves the money. Empty: auto, from the role.");
}

static void BehaviourPanel(App& app) {
    bot::Config& c = app.cfg;
    static const char* const kPriorities[] = {"Keep the player alive", "Focus the player's target", "Guard the player"};
    ImGui::SetNextItemWidth(220);
    app.dirty |= EnumCombo("Priority", c.priority, kPriorities);
    Tip("Keep the player alive: heals and buffs come first, it fights when the player is safe\n"
        "Focus the player's target: attacks what the player attacks, heals below the threshold\n"
        "Guard the player: attacks whatever attacks the player");
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderInt("Heal the player below", &c.healPlayerBelow, 0, 100, i18n::Tr("%d%% health"));
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderInt("Heal itself below", &c.healSelfBelow, 0, 100, i18n::Tr("%d%% health"));
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderInt("Mana kept for heals", &c.manaReserve, 0, 100, "%d%%");
    Tip("Mana it does not spend on attacks");
    app.dirty |= ImGui::Checkbox("Use potions", &c.usePotions);
    app.dirty |= ImGui::Checkbox("Save progress", &c.saveProgress);
    Tip("Writes the experience and items the server reports back into the character's .mp (the original is kept as .bak the first time)");
    static const char* const kEngagement[] = {"Passive", "Defensive", "Aggressive"};
    ImGui::SetNextItemWidth(200);
    app.dirty |= EnumCombo("Engagement", c.engagement, kEngagement);
    Tip("Passive: never starts a fight, only heals and follows\n"
        "Defensive: fights what attacks the player or itself, and the player's target\n"
        "Aggressive: attacks the enemies it sees");
}

static void MovementPanel(App& app) {
    bot::Config& c = app.cfg;
    static const char* const kPace[] = {"Like the player", "Always run", "Always walk"};
    ImGui::SetNextItemWidth(200);
    app.dirty |= EnumCombo("Pace", c.pace, kPace);
    Tip("Like the player: runs, walks, sneaks and crawls when the player does (it does not spoil a sneak)");
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderFloat("Follow distance", &c.followDistance, 1.0f, 15.0f, i18n::Tr("%.1f units"));
    Tip("How far behind the player it stays");
    ImGui::SetNextItemWidth(200);
    app.dirty |= ImGui::SliderFloat("Leash", &c.leashDistance, 10.0f, 60.0f, i18n::Tr("%.0f units"));
    Tip("Farther than this from the player, it drops what it does and comes back");
}

// The sonar: what is around the bot, bare (the players' heroes it knows the position of), a sweeping line for style.
static void Sonar(const net::Client& c, float size, float range) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float r = size * 0.5f - 2;
    const ImVec2 o(p.x + size * 0.5f, p.y + size * 0.5f);
    const ImU32 green = IM_COL32(60, 220, 90, 255), dim = IM_COL32(60, 220, 90, 70);
    dl->AddCircleFilled(o, r, IM_COL32(5, 25, 10, 255), 64);
    for (int k = 1; k <= 3; ++k) dl->AddCircle(o, r * k / 3, dim, 64);
    dl->AddLine(ImVec2(o.x - r, o.y), ImVec2(o.x + r, o.y), dim);
    dl->AddLine(ImVec2(o.x, o.y - r), ImVec2(o.x, o.y + r), dim);
    const float a = static_cast<float>(ImGui::GetTime() * 1.5);
    for (int k = 0; k < 24; ++k) { // the sweep and its fading trail
        const float b = a - k * 0.03f;
        dl->AddLine(o, ImVec2(o.x + std::cos(b) * r, o.y + std::sin(b) * r), IM_COL32(60, 220, 90, 200 - k * 8), 2);
    }
    dl->AddCircle(o, r, green, 64, 2);
    float mx, my;
    if (c.Where(c.worldUnit, mx, my)) {
        std::set<uint32_t> heroes;
        for (const auto& kv : c.players) heroes.insert(kv.second.unitId);
        for (const auto& kv : c.unitPos) { // the other units in range: small hollow dots
            float x, y;
            if (heroes.count(kv.first) || !c.Where(kv.first, x, y)) continue;
            const float dx = (x - mx) / range, dy = (y - my) / range;
            if (dx * dx + dy * dy <= 1) dl->AddCircle(ImVec2(o.x + dx * r, o.y - dy * r), 3, green, 12, 1.5f);
        }
        for (const auto& kv : c.players) {
            float x, y;
            if (kv.second.unitId == c.worldUnit || !c.Where(kv.second.unitId, x, y)) continue;
            float dx = (x - mx) / range, dy = (y - my) / range;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d > 1) { dx /= d; dy /= d; } // beyond the range: on the edge
            const ImVec2 q(o.x + dx * r, o.y - dy * r); // north up
            dl->AddCircleFilled(q, 4, green);
            dl->AddText(ImVec2(q.x + 6, q.y - 7), green, kv.second.name.c_str());
        }
    } else {
        const char* t = i18n::Tr(c.worldUnit ? "position unknown" : "not in the world");
        dl->AddText(ImVec2(o.x - ImGui::CalcTextSize(t).x * 0.5f, o.y + r * 0.4f), green, t);
    }
    dl->AddCircleFilled(o, 3, IM_COL32(230, 255, 230, 255));
    ImGui::Dummy(ImVec2(size, size));
}

static void StatusPanel(App& app) {
    const bool on = app.client.state == net::Client::State::Accepted;
    app.client.followDistance = app.cfg.followDistance;
    app.client.weaponRange = app.dbLoaded ? WieldedRange(app.character, app.db) : 0.0f;
    app.client.pace = app.cfg.pace == bot::Pace::AlwaysWalk ? 2 : 3;
    app.client.engagement = static_cast<int>(app.cfg.engagement); // Passive / Defensive / Aggressive
    app.client.healSelfBelow = app.cfg.healSelfBelow; app.client.usePotions = app.cfg.usePotions;
    SetHealing(app);
    app.client.leash = app.cfg.leashDistance; app.client.priority = static_cast<int>(app.cfg.priority); app.client.matchPace = app.cfg.pace == bot::Pace::MatchPlayer;
    app.client.fightInSight = app.client.engagement > 0;
    if (!app.character.members.empty() && mp::GetF(app.character.members[0].stats, 0xB4) > 1) app.client.sight = mp::GetF(app.character.members[0].stats, 0xB4);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float size = std::clamp(std::min(avail.x * 0.45f, avail.y - 4), 80.0f, 240.0f);
    float sight = 0; // the edge of the sonar: the character's sight
    if (!app.character.members.empty()) sight = mp::GetF(app.character.members[0].stats, 0xB4);
    Sonar(app.client, size, sight > 1 ? sight : 12.0f);
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.0f);
    if (on && app.client.worldUnit && app.client.Health(app.client.worldUnit) > 0)
        ImGui::Text("Health: %d   Mana: %d", app.client.Health(app.client.worldUnit), app.client.Mana(app.client.worldUnit));
    else ImGui::Text("Health: -   Mana: -");
    ImGui::Text("Doing: %s", on ? app.client.Doing().c_str() : "nothing (not connected)");
    if (on) { // the session, from the server's messages
        const net::Client& c = app.client;
        ImGui::Text("Quest: %s%s", c.chosenQuest.empty() ? i18n::Tr("none chosen") : c.chosenQuest.c_str(),
                    c.chosenQuest.empty() ? "" : c.ZoneOpen() ? i18n::Tr("  (its zone is open)") : i18n::Tr("  (its zone is not open yet)"));
        static const char* const kStates[] = {"in the quest", "in the lobby", "?", "loading", "connecting"};
        std::string ps;
        for (const auto& kv : c.players)
            ps += (ps.empty() ? "" : ", ") + kv.second.name + " (" + i18n::Tr(kv.second.state <= 4 ? kStates[kv.second.state] : "?") + ")";
        ImGui::TextWrapped("Players: %s", ps.empty() ? "-" : ps.c_str()); // names as the server has them
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
}

static void LogPanel(App& app) {
    ImGui::BeginChild("log", ImVec2(0, 0), false);
    for (const std::string& s : app.log) ImGui::TextWrapped("%s", s.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
}

// The bot's character, read only: what its .mp holds (health and mana are computed by the game, not stored).
static void CharacterPanel(App& app) {
    if (app.character.members.empty()) { ImGui::TextDisabled("No character loaded."); return; }
    const mp::Member& m = app.character.members[0];
    const float total = mp::GetF(m.stats, mp::kExpTotal), spent = mp::GetF(m.stats, mp::kExpSpent);
    ImGui::Text("%s", m.strings[0].c_str());
    ImGui::TextDisabled("%s", m.strings[4].c_str());
    ImGui::Text("Experience %.0f (free %.0f)   Money %u", total, total - spent, mp::Money(app.character));
    auto f = [&](int at) { return mp::GetF(m.stats, at); };
    ImGui::Text("Strength %.0f   Dexterity %.0f   Intelligence %.0f   Actions %.0f", f(0x10), f(0x18), f(0x20), f(0x30));
    Tip("As the game shows them (abilities included); health and mana are computed by the game");
    ImGui::Text("Encumbrance %.0f / %.0f   Sight %.1f", f(0x50), f(0x54), f(0xB4));
    // Skills, and the abilities it has
    std::string skills;
    int n = 0;
    const mp::SkillByte* sk = mp::Skills(n);
    for (int i = 0; i < n; ++i) {
        const int v = sk[i].offset < static_cast<int>(m.stats.size()) ? m.stats[sk[i].offset] : 0;
        if (v) skills += std::string(skills.empty() ? "" : ", ") + i18n::Tr(sk[i].name) + " " + std::to_string(v);
    }
    ImGui::TextWrapped("Skills: %s", skills.empty() ? "none" : skills.c_str());
    // The level names the game gives (its PERK texts): weapons Specialist / Expert / Master, magic schools
    // Apprentice / Expert / Master, the others Increased / X2 / X3.
    static const char* const kWeapon[] = {"", "Specialist", "Expert", "Master"};
    static const char* const kMagic[] = {"", "Apprentice", "Expert", "Master"};
    static const char* const kOther[] = {"", "Increased", "X2", "X3"};
    std::string perks;
    for (int g = 0; g < mp::kPerkGroups; ++g) {
        const int at = mp::kPerkBase + g, v = at < static_cast<int>(m.stats.size()) ? m.stats[at] : 0;
        const char* const* level = g <= 6 ? kWeapon : g <= 14 ? kMagic : kOther;
        if (v >= 1 && v <= 3) perks += std::string(perks.empty() ? "" : ", ") + i18n::Tr(mp::PerkGroupName(g)) + " (" + i18n::Tr(level[v]) + ")";
    }
    ImGui::TextWrapped("Abilities: %s", perks.empty() ? "none" : perks.c_str());
    // Equipment: the member's lists of object ids, named from the database when it was found
    auto name = [&](uint32_t id) -> std::string {
        for (const auto& list : app.character.lists)
            for (const mp::Object& o : list) {
                if (o.id != id) continue;
                if (!app.dbLoaded) return std::string(mp::KindName(o.kind)) + " " + std::to_string(o.b);
                auto row = [&](items::Category c) -> std::string {
                    const auto& v = app.db.List(c);
                    return o.b < v.size() ? v[o.b].name : "?";
                };
                auto mat = [&]() -> std::string { return o.a < app.db.materials.size() ? app.db.materials[o.a].name : "?"; };
                switch (o.kind) {
                case 0x3004: return row(items::Category::Weapons) + " (" + mat() + ")";
                case 0x3005: return row(items::Category::Armors) + " (" + mat() + ")";
                case 0x3006: case 0x3008: return row(items::Category::QuickItems);
                case 0x3007: { std::string r = row(items::Category::LootItems); return r == "material" ? r + "." + mat() : r; }
                case 0x3009: return row(items::Category::QuestItems);
                default: return std::string(mp::KindName(o.kind));
                }
            }
        return "?";
    };
    static const char* const kLists[] = {"Weapons", "Belt", "Armour", "Spells"};
    for (int l = 0; l < 4; ++l) {
        if (l == 3) { ImGui::Text("Spells: %zu", m.lists[3].size()); continue; } // spell names: SpellPrototypes, not read here
        std::string t;
        for (uint32_t id : m.lists[l]) t += std::string(t.empty() ? "" : ", ") + name(id);
        ImGui::TextWrapped("%s: %s", i18n::Tr(kLists[l]), t.empty() ? i18n::Tr("none") : t.c_str());
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Backpack: %zu items%s", app.character.backpack.size(), app.dbLoaded ? "" : " (no database found beside the mp folder: no item names)");
    ImGui::PopTextWrapPos();
}

// `um-bot --install-desktop [--remove]` (Linux): the menu entry (um-bot.desktop, with this binary's path) and the
// 256-pixel icon for the current user, so the bot shows in the application menu with its icon.
static int InstallDesktop(bool remove) {
#ifdef _WIN32
    (void)remove;
    std::fprintf(stderr, "--install-desktop is for Linux desktops; on Windows the .exe carries its icon.\n");
    return 1;
#else
    namespace fs = std::filesystem;
    std::error_code ec;
    const char* dataHome = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    if ((!dataHome || !*dataHome) && (!home || !*home)) { std::fprintf(stderr, "HOME is not set\n"); return 1; }
    const fs::path data = dataHome && *dataHome ? fs::path(dataHome) : fs::path(home) / ".local" / "share";
    const fs::path desktop = data / "applications" / "um-bot.desktop";
    const fs::path icon = data / "icons" / "hicolor" / "256x256" / "apps" / "um-bot.png";
    auto refresh = [&]() {
        const std::string cmd = "update-desktop-database -q \"" + desktop.parent_path().string() + "\" >/dev/null 2>&1;"
                                " gtk-update-icon-cache -q -t \"" + (data / "icons" / "hicolor").string() + "\" >/dev/null 2>&1;"
                                " (kbuildsycoca6 || kbuildsycoca5) >/dev/null 2>&1";
        if (std::system(cmd.c_str()) != 0) {} // other desktops notice the files by themselves
    };
    if (remove) {
        bool any = false;
        for (const fs::path& p : {desktop, icon}) if (fs::remove(p, ec)) { std::printf("Removed %s\n", p.string().c_str()); any = true; }
        if (!any) std::printf("Nothing to remove.\n");
        else refresh();
        return 0;
    }
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (ec) { std::fprintf(stderr, "cannot find this program's path\n"); return 1; }
    fs::create_directories(icon.parent_path(), ec);
    fs::create_directories(desktop.parent_path(), ec);
    const fs::path from = exe.parent_path() / "assets" / "logo-256.png";
    if (!fs::copy_file(from, icon, fs::copy_options::overwrite_existing, ec)) {
        std::fprintf(stderr, "cannot copy %s to %s: %s\n", from.string().c_str(), icon.string().c_str(), ec.message().c_str());
        return 1;
    }
    std::ofstream f(desktop, std::ios::trunc);
    if (!f) { std::fprintf(stderr, "cannot write %s\n", desktop.string().c_str()); return 1; }
    f << "[Desktop Entry]\nType=Application\nName=um-bot\nGenericName=Evil Islands companion player\n"
         "Comment=A bot that joins your Evil Islands multiplayer game and plays at your side\n"
         "Exec=\"" << exe.string() << "\"\nPath=" << exe.parent_path().string() << "\nIcon=um-bot\nTerminal=false\n"
         "Categories=Game;\nKeywords=Evil Islands;Cursed Lands;bot;multiplayer;\nStartupWMClass=um-bot\nStartupNotify=true\n";
    f.close();
    refresh();
    std::printf("Installed %s and %s\n", desktop.string().c_str(), icon.string().c_str());
    return 0;
#endif
}

static void Frame(App& app) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("um-bot", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ConnectionPanel(app);
    ImGui::Separator();
    if (ImGui::BeginTable("cols", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();
        ImGui::SeparatorText("Build");
        BuildPanel(app);
        ImGui::SeparatorText("Behaviour");
        BehaviourPanel(app);
        ImGui::SeparatorText("Movement");
        MovementPanel(app);
        ImGui::Spacing();
        ImGui::BeginDisabled(!app.dirty);
        if (ImGui::Button("Save settings")) {
            if (bot::Save(app.cfg)) { app.dirty = false; app.Log("Settings saved to " + app.cfg.path); }
            else app.Log("Cannot write " + app.cfg.path);
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText("Log");
        LogPanel(app);
        ImGui::TableNextColumn();
        ImGui::SeparatorText("Character");
        CharacterPanel(app);
        ImGui::SeparatorText("Status");
        StatusPanel(app);
        ImGui::EndTable();
    }
    ImGui::End();
}

int main(int argc, char** argv) {
    { // um-bot.log next to the program (the window's log and every order with its reason); not for --version / --help
        bool wantLog = argc == 1;
        for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "--connect-test") wantLog = true;
        if (wantLog) net::OpenBotLog(bot::ProgramDir() + "/um-bot.log");
    }
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--version") {
            std::printf("um-bot %s\nCopyright (C) 2026 Kyr4l\nLicense GPLv3+: GNU GPL version 3 or later <https://gnu.org/licenses/gpl.html>.\n"
                        "This is free software: you are free to change and redistribute it.\nThere is NO WARRANTY, to the extent permitted by law.\n", kVersion);
            return 0;
        }
        if (a == "--connect-test") { // without the window: join the configured server, print what happens, leave
            bot::Config cfg;
            bot::Load(cfg);
            net::Client client;
            mp::Character ch;
            std::string err;
            if (!cfg.character.empty() && mp::Load(cfg.character, ch, err) && !ch.members.empty())
                client.SetCharacter(ch.members[0].strings[0], ch.members[0].strings[4], ch.members[0].u0, MpRaw(cfg.character));
            else
                std::printf("no character (%s): logs in without joining\n", err.empty() ? "CHARACTER not set" : err.c_str());
            client.healSelfBelow = cfg.healSelfBelow; client.usePotions = cfg.usePotions;
            items::Database shopDb; const std::string dbf = LoadDb(cfg, shopDb); bool shopped = false; // the shop visit (before the quest) needs the database
            { items::Database& db = shopDb; // the healing potion's slot, and the Healing spell's
              if (!dbf.empty() && !ch.members.empty()) { const int ps = FindHealPotionSlot(ch, db); if (ps >= 0) client.potionSlot = ps; SetSpellSlots(client, ch, db, cfg); }
              client.healHostBelow = cfg.healPlayerBelow;
              client.weaponRange = dbf.empty() ? 0.0f : WieldedRange(ch, db);
              std::printf("database: %s, healing potion slot %d, Healing spell slot %d, weapon range %.1f\n", dbf.empty() ? "none found" : dbf.c_str(), client.potionSlot, client.healSpellSlot, client.weaponRange); }
            { const gamefiles::Files gf = gamefiles::Detect(cfg.modDir, cfg.gameDir, cfg.character); // the zones' navigation graphs
              std::printf("game files: %s\n", gf.Any() ? gf.Describe().c_str() : "none found (no map features)"); client.SetGameFiles(gf); }
            if (std::getenv("UM_BOT_NOSPELL")) client.healSpellSlot = -1; // research: potion only
            if (std::getenv("UM_BOT_NOPOTION")) client.usePotions = false; // research: spell only
            client.leash = cfg.leashDistance; client.priority = static_cast<int>(cfg.priority); client.matchPace = cfg.pace == bot::Pace::MatchPlayer;
            if (const char* hb = std::getenv("UM_BOT_HEAL")) client.healSelfBelow = std::atoi(hb); // research: heal below this % (default the setting)
            client.followHost = std::getenv("UM_BOT_FOLLOW") != nullptr;
            client.followDistance = cfg.followDistance;
            client.pace = cfg.pace == bot::Pace::AlwaysWalk ? 2 : 3; // MatchPlayer: run until the host's pace is read (client.matchPace)
            client.fightInSight = std::getenv("UM_BOT_FIGHT") != nullptr;
            client.engagement = client.fightInSight ? (std::getenv("UM_BOT_FIGHT")[0] == '1' ? 2 : std::atoi(std::getenv("UM_BOT_FIGHT"))) : 0;
            if (!ch.members.empty() && mp::GetF(ch.members[0].stats, 0xB4) > 1) client.sight = mp::GetF(ch.members[0].stats, 0xB4);
            if (const char* sg = std::getenv("UM_BOT_SIGHT")) client.sight = static_cast<float>(std::atof(sg)); // research: pretend a longer sight so it fights from farther
            client.holdEntry = (cfg.shop || cfg.grow) && !std::getenv("UM_BOT_NOSHOP");
            client.acceptSwaps = cfg.acceptSwaps;
            client.leaveAtExit = cfg.leaveAtExit; client.sayLeaving = cfg.announce;
            client.Connect(cfg.host, cfg.port);
            const auto start = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - start < std::chrono::seconds(std::getenv("UM_BOT_STAY") ? std::atoi(std::getenv("UM_BOT_STAY")) : client.ZoneOpen() && !client.worldUnit ? 30 : 8) && client.state != net::Client::State::Failed &&
                   client.state != net::Client::State::Rejected) {
                client.Update();
                if (client.holdEntry && !shopped && client.joined && (!client.chosenQuest.empty() || !client.quests.empty())) { // the shop visit
                    const unsigned seed = std::getenv("UM_BOT_SHOPSEED") ? static_cast<unsigned>(std::atoi(std::getenv("UM_BOT_SHOPSEED"))) : 1u;
                    if (!dbf.empty() && !ch.members.empty()) { const std::string said = DoCamp(ch, shopDb, cfg, client, seed, cfg.character); if (!said.empty()) std::printf("%s\n", said.c_str()); client.weaponRange = WieldedRange(ch, shopDb); }
                    shopped = true; client.holdEntry = false;
                }
                if (client.reconnect && client.state == net::Client::State::Idle) { // as the window does after leaving the world
                    client.reconnect = false;
                    if (!ch.members.empty()) client.SetCharacter(ch.members[0].strings[0], ch.members[0].strings[4], ch.members[0].u0, MpRaw(cfg.character));
                    client.Connect(cfg.host, cfg.port); std::printf("connecting again\n"); std::fflush(stdout);
                }
                if ((!client.swapReceived.empty() || client.swapMoney) && !ch.members.empty()) {
                    const std::string said = AddSwappedItems(ch, client.TakeSwapped(), client.TakeSwapMoney(), cfg.character, client); if (!said.empty()) std::printf("%s\n", said.c_str());
                    if (!said.empty() && cfg.shop && !dbf.empty()) { const std::string sold = DoSelling(ch, shopDb, cfg, client, std::getenv("UM_BOT_SHOPSEED") ? static_cast<unsigned>(std::atoi(std::getenv("UM_BOT_SHOPSEED"))) : 1u, cfg.character); if (!sold.empty()) std::printf("%s\n", sold.c_str()); }
                }
                if (cfg.saveProgress && !cfg.character.empty()) { const std::string said = SaveProgress(client, cfg.character); if (!said.empty()) std::printf("%s\n", said.c_str()); }
                static size_t printed = 0; // the log as it comes, with the time
                for (; printed < client.log.size(); ++printed)
                    std::printf("%6.1f %s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), client.log[printed].c_str());
                std::fflush(stdout);
                static int attackStep = 0; // research: UM_BOT_ATTACK=<d> (1 = 6): 12 s in, walk to d units from the nearest hostile monster; 8 s later attack it, then every 4 s again, d - 1 closer each time
                static uint32_t target = 0; static float approach = 6;
                if (const char* ev = std::getenv("UM_BOT_ATTACK"); ev && client.worldUnit) {
                    static auto worldAt = std::chrono::steady_clock::now(); static bool worldSeen = false;
                    if (!worldSeen) { worldAt = std::chrono::steady_clock::now(); worldSeen = true; }
                    const auto in = std::chrono::steady_clock::now() - worldAt; // the times count from the hero's arrival in the world
                    float mx = 0, my = 0, tx = 0, ty = 0, d = 0;
                    client.Where(client.worldUnit, mx, my);
                    if (attackStep == 0 && in > std::chrono::seconds(12)) {
                        approach = std::atof(ev) > 1 ? static_cast<float>(std::atof(ev)) : 6.0f;
                        target = client.NearestOther(d);
                        if (target && client.Where(target, tx, ty) && d > approach + 1) client.MoveTo(tx + (mx - tx) * approach / d, ty + (my - ty) * approach / d);
                        std::printf("target %X at %.1f (me at %.1f %.1f): walking to %.1f of it\n", target, d, mx, my, approach); std::fflush(stdout);
                        attackStep = 1;
                    } else if (attackStep >= 1 && attackStep <= 6 && in > std::chrono::seconds(22 + 4 * (attackStep - 1))) {
                        if (target) client.Attack(target);
                        client.Where(target, tx, ty);
                        const float dd = std::hypot(tx - mx, ty - my);
                        std::printf("attack %X try %d (me at %.1f %.1f, it at %.1f %.1f, %.1f apart)\n", target, attackStep, mx, my, tx, ty, dd); std::fflush(stdout);
                        if (target && dd > 1.5f) client.MoveTo(tx + (mx - tx) * std::max(0.5f, dd - 1.5f) / dd, ty + (my - ty) * std::max(0.5f, dd - 1.5f) / dd);
                        ++attackStep;
                    }
                }
                static bool used = false; // research: UM_BOT_USE="slot,seconds" uses a quick slot (belt) on ourselves; UM_BOT_CASTON="spell,seconds,self|host" casts a spell object id
                if (!used && client.worldUnit) {
                    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    int slot = 0, spell = 0; double at = 0; char who[16] = "self";
                    if (const char* u = std::getenv("UM_BOT_USE"); u && std::sscanf(u, "%d,%lf", &slot, &at) == 2 && t > at) { client.UseQuickSlot(slot, client.worldUnit); std::printf("use quick slot %d on ourselves\n", slot); std::fflush(stdout); used = true; }
                    if (const char* c = std::getenv("UM_BOT_CASTON"); c && std::sscanf(c, "%d,%lf,%15s", &spell, &at, who) >= 2 && t > at) {
                        const uint32_t tg = std::string(who) == "host" ? client.HostUnit() : (who[0] >= '0' && who[0] <= '9') ? static_cast<uint32_t>(std::atoi(who)) : client.worldUnit; // a number: that unit
                        static int casts = 0; static double lastCast = -1e9; // UM_BOT_CASTN=<n> (default 1) orders, 2 s apart: the first one only switches the hero's stance
                        const int total = std::getenv("UM_BOT_CASTN") ? std::atoi(std::getenv("UM_BOT_CASTN")) : 1;
                        if (t - lastCast >= 2) { client.CastOn(static_cast<uint32_t>(spell), tg); std::printf("cast %d on %s (%u) #%d\n", spell, who, tg, ++casts); std::fflush(stdout); lastCast = t; }
                        if (casts >= total) used = true;
                    }
                }
                if (const char* lw = std::getenv("UM_BOT_LEAVEWORLD"); lw && client.worldUnit && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > std::atof(lw)) client.LeaveWorld(); // research: leave the world for good (final save) at that time
                static bool leftZone = false, reentered = false; // research: UM_BOT_LEAVE="secs[,rejoin secs]": leave the zone, optionally enter it again later
                if (const char* lv = std::getenv("UM_BOT_LEAVE")) {
                    double a = 0, b = -1; std::sscanf(lv, "%lf,%lf", &a, &b);
                    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    if (!leftZone && client.worldUnit && t > a) { client.GoToLobby(); leftZone = true; client.autoEnter = false; std::printf("left the zone\n"); std::fflush(stdout); }
                    if (leftZone && !reentered && b >= 0 && t > b) { client.autoEnter = true; reentered = true; std::printf("entering again\n"); std::fflush(stdout); }
                }
                if (const char* lt = std::getenv("UM_BOT_LOOT"); lt && client.worldUnit) { // research: UM_BOT_LOOT="secs,bodyUnitId": loot that body at that time (once)
                    static bool looted = false; double a = 0; unsigned body = 0; std::sscanf(lt, "%lf,%u", &a, &body);
                    if (!looted && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > a) { client.LootBody(body); looted = true; std::printf("looting body %u\n", body); std::fflush(stdout); }
                }
                static bool rawSent = false; // research: UM_BOT_RAW="secs,hex bytes": send one stream message (e.g. "20,04000000" = the leave message 0x04 with a u32 0)
                if (const char* rw = std::getenv("UM_BOT_RAW"); rw && !rawSent && client.worldUnit) {
                    double a = 0; char hex[256] = ""; std::sscanf(rw, "%lf,%255s", &a, hex);
                    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > a) {
                        std::vector<uint8_t> m; for (size_t k = 0; hex[k] && hex[k + 1]; k += 2) m.push_back(static_cast<uint8_t>(std::strtoul(std::string(hex + k, 2).c_str(), nullptr, 16)));
                        client.SendRaw(m); rawSent = true; std::printf("sent raw stream message %s\n", hex); std::fflush(stdout);
                    }
                }
                static bool mapSent = false; // research: UM_BOT_MAP="secs,name,entry": send a ChangeMapByName at that time
                if (const char* mp_ = std::getenv("UM_BOT_MAP"); mp_ && !mapSent && client.worldUnit) {
                    double a = 0; char nm[64] = ""; unsigned en = 0; std::sscanf(mp_, "%lf,%63[^,],%u", &a, nm, &en);
                    if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > a) { client.ChangeMapByName(nm, en); mapSent = true; std::printf("sent ChangeMapByName %s %u\n", nm, en); std::fflush(stdout); }
                }
                static bool leaderSent = false; // research: UM_BOT_LEADER=<secs>: 0x39 SetLeader(our hero, the host's hero) at that time (the server's own follow)
                if (const char* ld = std::getenv("UM_BOT_LEADER"); ld && !leaderSent && client.worldUnit && client.HostUnit() &&
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > std::atof(ld)) { client.SetLeader(client.worldUnit, client.HostUnit()); leaderSent = true; }
                static int moves = 0; // research: UM_BOT_MOVE="x,y;x,y;..." once in the world, one every 8 s
                static auto movedAt = std::chrono::steady_clock::now();
                if (const char* mv = std::getenv("UM_BOT_MOVE"); mv && client.worldUnit &&
                    std::chrono::steady_clock::now() - movedAt > std::chrono::seconds(8)) {
                    const char* q = mv;
                    for (int k = 0; k < moves && q; ++k) { q = std::strchr(q, ';'); if (q) ++q; }
                    float x = 0, y = 0;
                    if (q && std::sscanf(q, "%f,%f", &x, &y) == 2) { client.MoveTo(x, y); std::printf("move to %.1f %.1f\n", x, y); std::fflush(stdout); }
                    ++moves; movedAt = std::chrono::steady_clock::now();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            std::printf("loop ended: state %d %s\n", static_cast<int>(client.state), client.error.c_str());
            if (client.state == net::Client::State::Accepted && client.worldUnit && !std::getenv("UM_BOT_NOLEAVE")) { // leave the world properly: the final save
                client.LeaveWorld();
                for (int i = 0; i < 60 && client.state == net::Client::State::Accepted; ++i) {
                    client.Update();
                    if (cfg.saveProgress && !cfg.character.empty()) { const std::string said = SaveProgress(client, cfg.character); if (!said.empty()) std::printf("%s\n", said.c_str()); }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            }
            client.Disconnect();
            for (const auto& pl : client.players) std::printf("player #%u %s state %u unit %08X flag %u tail %u\n", pl.first, pl.second.name.c_str(), pl.second.state, pl.second.unitId, pl.second.flag, pl.second.tail);
            for (const auto& q : client.questStates) std::printf("quest state %s\n", q.second.c_str());
            { float x = 0, y = 0; client.Where(client.worldUnit, x, y); std::printf("units known: %zu, me at %.1f %.1f\n", client.unitPos.size(), x, y); }
            std::printf("world unit: %u, state %d %s\n", client.worldUnit, static_cast<int>(client.state), client.error.c_str()); return client.joined ? 0 : 1;
        }
        if (a == "--install-desktop") return InstallDesktop(i + 1 < argc && std::string(argv[i + 1]) == "--remove");
        if (a == "--help" || a == "-h") {
            std::printf("um-bot %s - an Evil Islands companion player\n"
                        "Usage: um-bot [--version | --connect-test | --install-desktop [--remove]]\n"
                        "  --connect-test       join the configured server with the configured character, then leave\n"
                        "  --install-desktop    add um-bot to the Linux application menu, with its icon (--remove: undo)\n"
                        "Settings: um-bot.cfg next to the program.\n", kVersion);
            return 0;
        }
    }
    if (!glfwInit()) { std::fprintf(stderr, "cannot start GLFW\n"); return 1; }
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, "um-bot"); // the menu entry's (um-bot.desktop): its icon on Wayland
    glfwWindowHintString(GLFW_X11_CLASS_NAME, "um-bot");
    glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "um-bot");
    // The first size follows the screen (the content needs about 1000 x 740: at 900 x 560 the Movement section and the Save button fell off the bottom and long lines were cut).
    int startW = 1100, startH = 780;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
        int wx = 0, wy = 0, ww = 0, wh = 0;
        glfwGetMonitorWorkarea(monitor, &wx, &wy, &ww, &wh);
        if (ww > 0 && wh > 0) { startW = std::clamp(static_cast<int>(ww * 0.7), 1000, 1400); startH = std::clamp(static_cast<int>(wh * 0.85), 740, 980); }
    }
    GLFWwindow* window = glfwCreateWindow(startW, startH, (std::string("um-bot ") + kVersion).c_str(), nullptr, nullptr);
    if (!window) { std::fprintf(stderr, "cannot open a window\n"); glfwTerminate(); return 1; }
    glfwSetWindowSizeLimits(window, 960, 700, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) { // Wayland has no way to set one from the program
        GLFWimage icons[3] = {{64, 64, const_cast<unsigned char*>(logo::kIcon64)},
                              {48, 48, const_cast<unsigned char*>(logo::kIcon48)},
                              {32, 32, const_cast<unsigned char*>(logo::kIcon32)}};
        glfwSetWindowIcon(window, 3, icons);
    }
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    { // the built-in font has no Cyrillic: merge a system font (as um-multitool does)
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->AddFontDefault();
        for (const char* path : {"C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf",
                                 "/usr/share/fonts/truetype/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                 "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf"}) {
            if (FILE* f = std::fopen(path, "rb")) {
                std::fclose(f);
                ImFontConfig config;
                config.MergeMode = true;
                io.Fonts->AddFontFromFileTTF(path, 0.0f, &config);
                break;
            }
        }
    }
    ImGui::GetIO().IniFilename = nullptr; // no imgui.ini: the layout is fixed
    { float sx = 1, sy = 1; glfwGetWindowContentScale(window, &sx, &sy); if (sx > 1.05f) ImGui::GetIO().FontGlobalScale = std::min(sx, 2.0f); } // a scaled desktop: the text scales with it
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL2_Init();

    App app;
    bot::Load(app.cfg);
    { i18n::Lang l; if (i18n::FromCode(app.cfg.language, l)) i18n::Set(l); }
    app.Log("um-bot " + std::string(kVersion) + ": it joins the session, enters the chosen quest when the host is in it and follows the host. Fighting comes next.");

    while (!glfwWindowShouldClose(window)) {
        glfwWaitEventsTimeout(0.05);
        app.client.Update();
        // The connection dropped without the user asking (a join race, a lost server): connect again a few times.
        if (app.keepConnected && app.client.state == net::Client::State::Failed) {
            if (app.retryAt == 0) app.retryAt = glfwGetTime() + 5;
            else if (glfwGetTime() > app.retryAt) {
                app.retryAt = 0;
                if (++app.retries <= 5) { app.Log("connection lost: connecting again (" + std::to_string(app.retries) + ")"); StartConnection(app); }
                else app.keepConnected = false;
            }
        } else if (app.client.state == net::Client::State::Accepted && app.client.worldUnit) app.retries = 0;
        if (app.keepConnected && app.client.reconnect && app.client.state == net::Client::State::Idle) { // after leaving the world: back into the session
            if (app.retryAt == 0) app.retryAt = glfwGetTime() + 3;
            else if (glfwGetTime() > app.retryAt) { app.retryAt = 0; app.client.reconnect = false; app.Log("connecting again after leaving the world"); StartConnection(app); }
        }
        if ((app.cfg.shop || app.cfg.grow) && !app.shopped && app.client.state == net::Client::State::Accepted && app.client.joined && !app.character.members.empty()) { // the shop visit
            if (app.shopWaitFrom == 0) app.shopWaitFrom = glfwGetTime();
            if (app.client.chosenQuest.size() || !app.client.quests.empty()) {
                if (app.dbLoaded) { const std::string said = DoCamp(app.character, app.db, app.cfg, app.client, app.shopSeed, app.characterFor); if (!said.empty()) app.Log(said); }
                app.shopped = true; app.client.holdEntry = false;
            } else if (glfwGetTime() - app.shopWaitFrom > 8) { app.shopped = true; app.client.holdEntry = false; } // no quest list: go without
        }
        if ((!app.client.swapReceived.empty() || app.client.swapMoney) && !app.character.members.empty()) {
            const std::string said = AddSwappedItems(app.character, app.client.TakeSwapped(), app.client.TakeSwapMoney(), app.characterFor, app.client); if (!said.empty()) app.Log(said);
            if (!said.empty() && app.cfg.shop && app.dbLoaded) { const std::string sold = DoSelling(app.character, app.db, app.cfg, app.client, app.shopSeed, app.characterFor); if (!sold.empty()) app.Log(sold); } // the loot it was given is sold at once
        }
        if (app.cfg.saveProgress && !app.characterFor.empty() && !app.client.partyIn.empty()) {
            mp::Character updated;
            const std::string said = SaveProgress(app.client, app.characterFor, &updated);
            if (!said.empty()) { app.Log(said); if (!updated.members.empty()) app.character = updated; }
        } else if (!app.cfg.saveProgress) app.client.partyIn.clear();
        if (app.clientLogShown > app.client.log.size()) app.clientLogShown = 0; // the client trims its log
        for (; app.clientLogShown < app.client.log.size(); ++app.clientLogShown) app.Log(app.client.log[app.clientLogShown], false);
        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        Frame(app);
        ImGui::Render();
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    if (app.client.state == net::Client::State::Accepted && app.client.worldUnit) { // closing the window in a world: leave it properly (the final save)
        app.client.LeaveWorld();
        for (int i = 0; i < 60 && app.client.state == net::Client::State::Accepted; ++i) {
            app.client.Update();
            if (app.cfg.saveProgress && !app.characterFor.empty()) SaveProgress(app.client, app.characterFor);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    if (app.dirty) bot::Save(app.cfg); // keep what was set
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
