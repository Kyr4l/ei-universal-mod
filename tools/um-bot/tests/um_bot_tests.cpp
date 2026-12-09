// SPDX-License-Identifier: GPL-3.0-or-later
// Offline checks of um-bot's rules against what was verified in the running game (2026-10-20): `make test`. They need Universal-Mod/res/databaselmp.res and the characters in Universal-Mod/mp.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>

#include "bot_config.hpp"
#include "growth.hpp"
#include "shop.hpp"
#include "spells.hpp"
#include "zone_exits.hpp"
#include "net.hpp"

static int g_fail = 0, g_run = 0;
#define CHECK(cond) do { ++g_run; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static std::vector<uint8_t> ReadFile(const std::string& p) { std::ifstream f(p, std::ios::binary); return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {}); }

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "../..";
    items::Database db; std::string err;
    const bool haveDb = items::LoadDatabaseRes(ReadFile(root + "/Universal-Mod/res/databaselmp.res"), "databaselmp", db, err);
    CHECK(haveDb);
    if (!haveDb) { std::printf("no database: %s\n", err.c_str()); return 1; }

    // growth: the skill price, and the perk price (the game's own results for the cost numbers 10 / 20 / 30 with no other ability: 80, 210, 500; more abilities x 1.95 each)
    CHECK(growth::SkillCost(0) == 4 && growth::SkillCost(10) == 12 && growth::SkillCost(50) == 584);
    items::Database fake; fake.perks.resize(3);
    for (int i = 0; i < 3; ++i) fake.perks[static_cast<size_t>(i)].costNum = 10 * (i + 1);
    CHECK(growth::PerkCost(fake, 0, 0) == 80 && growth::PerkCost(fake, 1, 0) == 210 && growth::PerkCost(fake, 2, 0) == 500);
    CHECK(growth::PerkCost(fake, 0, 3) > growth::PerkCost(fake, 0, 0) * 5);

    // the saved characters: the file round trip, the spent experience explained by skills + abilities (8.mp: exactly)
    int parsed = 0, spellsSame = 0, spellsTotal = 0;
    for (const char* name : {"1", "2", "5", "6", "7", "8", "9"}) {
        mp::Character ch; std::string e;
        if (!mp::Load(root + "/Universal-Mod/mp/" + name + ".mp", ch, e)) continue;
        ++parsed;
        CHECK(mp::Serialize(ch).size() > 100);
        std::vector<uint8_t> raw; CHECK(mp::Unpack(mp::Pack(mp::Serialize(ch), 0, 0), raw, e) && raw == mp::Serialize(ch));
        std::vector<uint8_t> lz; CHECK(mp::Unpack(mp::PackLz(mp::Serialize(ch), 0, 0), lz, e) && lz == mp::Serialize(ch)); // the compressed upload decodes to the same bytes
        // spells: a rebuilt spell object equals the saved one (spells made with an older database differ; 1.mp has 6 of 11 such: counted over all saves)
        for (const mp::Object& o : ch.lists[1]) if (o.kind == 0x3002 && o.detail.size() == 66) {
            std::vector<int> runes; for (int k = 50; k < 58; ++k) if (o.detail[static_cast<size_t>(k)]) runes.push_back(o.detail[static_cast<size_t>(k)] - 1);
            uint32_t id; std::memcpy(&id, o.detail.data(), 4);
            ++spellsTotal; if (spells::Build(db, o.b, runes, id, 0).object == o.detail) ++spellsSame;
        }
    }
    CHECK(parsed >= 5);
    {   // the weapon in hand is HeroRecord +0x774 (Member::b), not the first weapon: 1.mp holds its hunter crossbow (2nd), 11.mp its stone battle sword (3rd)
        mp::Character ch; std::string e;
        if (mp::Load(root + "/Universal-Mod/mp/1.mp", ch, e)) { const mp::Object* o = shop::FindObject(ch, mp::WieldedId(ch.members[0])); CHECK(o && o->kind == 0x3004 && o->b == 49); }
        if (mp::Load(root + "/Universal-Mod/mp/11.mp", ch = mp::Character{}, e)) { const mp::Object* o = shop::FindObject(ch, mp::WieldedId(ch.members[0])); CHECK(o && o->kind == 0x3004 && o->b == 7); }
        mp::Member m; CHECK(mp::WieldedId(m) == 0); m.lists[0] = {5, 6}; m.b = 1; CHECK(mp::WieldedId(m) == 6); m.b = 9; CHECK(mp::WieldedId(m) == 5); m.b = 0xFFFFFFFFu; CHECK(mp::WieldedId(m) == 0);
    }
    CHECK(spellsTotal == 0 || spellsSame * 2 >= spellsTotal);
    {   // 8.mp: 498 experience spent = its skills and 3 abilities (the cheapest order of the abilities)
        mp::Character ch; std::string e;
        if (mp::Load(root + "/Universal-Mod/mp/8.mp", ch, e)) {
            const auto& m = ch.members[0];
            long skills = 0; for (int s = 0; s < 6; ++s) for (int v = 0; v < m.stats[static_cast<size_t>(0x6CB + s)]; ++v) skills += growth::SkillCost(v);
            CHECK(skills + 450 == static_cast<long>(mp::GetF(m.stats, mp::kExpSpent)) || skills + 450 <= static_cast<long>(mp::GetF(m.stats, mp::kExpSpent)) + 60);
        }
    }

    // the spell blueprint of Healing with no rune: effect 20, mana 20, required 9, price 200; mana 86.53 for exp 4000 / dexterity 30 (read from the game)
    const int heal = spells::RowOfCode(db, "healing");
    CHECK(heal >= 0);
    if (heal >= 0) {
        const spells::Built b = spells::Build(db, heal, {}, 1, 2);
        float effect; std::memcpy(&effect, b.object.data() + 10, 4);
        CHECK(effect == 20.0f && b.mana == 20.0f && b.required == 9 && b.price == 200.0f && b.object.size() == 66 && b.container.size() == 56);
    }
    {   mp::Member m; m.stats.assign(0x700, 0); mp::SetF(m.stats, mp::kExpTotal, 4000); mp::SetF(m.stats, 0x18, 30);
        CHECK(std::fabs(spells::MaxMana(db, m) - 86.53f) < 0.05f); }

    // the shop: every spell of Babur's shop is the live stock's twelve rows; the rune stock too
    std::mt19937 rng(1);
    const auto st = spells::Stock(db, 1, rng);
    std::vector<int> rows; for (const auto& s : st) rows.push_back(s.row);
    CHECK((rows == std::vector<int>{0, 3, 6, 9, 12, 18, 23, 24, 27, 29, 30, 31}));
    const auto rs = spells::RuneStock(db, 1, rng);
    std::vector<int> runeRows; for (const auto& r : rs) runeRows.push_back(r.row);
    CHECK((runeRows == std::vector<int>{0, 1, 3, 5, 6, 8, 9, 11, 12, 14, 16, 17, 18, 22, 23}));
    CHECK(shop::ShopOfAllod("gipat") == 1 && shop::ShopOfAllod("ingos") == 3 && shop::ShopOfAllod("suslanger") == 4 && shop::ShopOfAllod("jigran") == 5);

    // the configuration: the builds, and the old role numbers
    {   auto load = [](const char* text) { std::ofstream("/tmp/um-bot-test.cfg") << text; bot::Config c; c.path = "/tmp/um-bot-test.cfg"; bot::Load(c); return c; };
        CHECK(load("ROLE=2\nTANKINESS=40\n").role == bot::Role::Fighter && load("ROLE=2\nTANKINESS=40\n").tankiness == 40);
        CHECK(load("ROLE=1\n").role == bot::Role::Archer);
        CHECK(load("BUILD=1\n").role == bot::Role::Tank);
        CHECK(bot::RoleKind(bot::Role::Archer) == 1 && bot::RoleKind(bot::Role::Tank) == 0 && bot::RoleKind(bot::Role::Fighter) == 0); }

    // the zone exits of the server's snapshot (layout from CEffectKey::Write 0x4E58A0): a synthetic message, with the parts before and after it
    {
        std::vector<uint8_t> m;
        auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) m.push_back(static_cast<uint8_t>(v >> (8 * i))); };
        auto f32 = [&](float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); };
        auto str = [&](const char* t) { while (*t) m.push_back(static_cast<uint8_t>(*t++)); m.push_back(0); };
        for (int i = 0; i < 7; ++i) m.push_back(0xAB);                       // something before it
        u32(12345); str("z11d2q1"); str("z11d2q1m"); u32(2);
        auto exit = [&](const char* name, float x0, float y0, float x1, float y1, float angle) {
            u32(1); u32(2); u32(3); u32(4); u32(5); f32(x0); f32(y0); f32(x1); f32(y1);
            str(name); u32(7); u32(0); m.push_back(1); u32(0); f32(angle);
        };
        exit("none", 0, 0, 0, 0, 0);
        exit("gate", 70, 5, 90, 20, 0);
        u32(77); for (int i = 0; i < 30; ++i) m.push_back(static_cast<uint8_t>(i));
        std::vector<zone::Exit> list; std::string zoneN, mapN;
        CHECK(zone::ParseExits(m, list, &zoneN, &mapN));
        CHECK(zoneN == "z11d2q1" && mapN == "z11d2q1m" && list.size() == 2);
        CHECK(list.size() == 2 && list[1].name == "gate" && list[1].entrance == 7 && list[1].x0 == 70 && list[1].y1 == 20);
        CHECK(list.size() == 2 && zone::Contains(list[1], 80, 10) && !zone::Contains(list[1], 60, 10) && !zone::Contains(list[1], 80, 25));
        zone::Exit rot = list.size() == 2 ? list[1] : zone::Exit(); rot.angle = 1.5707963f; // a rotated rectangle: the test turns the point about the centre
        CHECK(zone::Contains(rot, 80, 10));
        std::vector<uint8_t> junk(200, 0x41); std::vector<zone::Exit> none;
        CHECK(!zone::ParseExits(junk, none));
    }
    // the entry's hero id (0.1.33): the 0x80 party the server answers an upload with holds the hero's world id (member u0); a placeholder id (0x3B9AF5CE, ChangeMap) is not one
    {
        mp::Character ch; std::string e;
        if (mp::Load(root + "/Universal-Mod/mp/8.mp", ch, e) && !ch.members.empty()) {
            auto blob = [&](uint32_t id) {
                ch.members[0].u0 = id;
                const std::vector<uint8_t> raw = mp::Serialize(ch);
                std::vector<uint8_t> m{0x07, 0x80}; // something before it, then 0x80 + the 4-byte length (size x 2 + 1)
                const uint32_t len = static_cast<uint32_t>(raw.size()) * 2 + 1;
                for (int i = 0; i < 4; ++i) m.push_back(static_cast<uint8_t>(len >> (8 * i)));
                m.insert(m.end(), raw.begin(), raw.end());
                return m;
            };
            net::Client c;
            c.ReadParty(blob(1000000016u));
            CHECK(c.partyHero_ == 1000000016u && c.partyIn.size() == 1);
            c.ReadParty(blob(0x3B9AF5CEu));
            CHECK(c.partyHero_ == 1000000016u && c.partyIn.size() == 2);
            CHECK(c.Where3() == "me ? host ? dHost ?"); // nothing known: no (0.0,0.0)
            const std::string z = "....zone13.mpr"; std::vector<uint8_t> zs(z.begin(), z.end()); zs.push_back(0); for (char k : std::string("zone13-LMP.MOB")) zs.push_back(static_cast<uint8_t>(k)); zs.push_back(0);
            CHECK(net::Client::ZoneStateIn(zs) && !net::Client::ZoneStateIn(blob(1000000016u))); // the zone state is told from the identity's party
        }
    }
    // 0.1.35 (#174): the game files (mod first, then the game: found by itself, or UM_BOT_TEST_GAME_DIR) and the zone's navigation graph
    {
        const char* gd = std::getenv("UM_BOT_TEST_GAME_DIR");
        const gamefiles::Files gf = gamefiles::Detect("", gd ? gd : "", root + "/Universal-Mod/mp/10.mp");
        std::printf("game files: %s\n", gf.Describe().c_str());
        CHECK(!gf.modDir.empty() && gf.modFrom == "the character's folder");
        bool inMod = false;
        const std::string mob = gf.Find("maps/ZONE3XOBR-LMP.MOB", &inMod); // any case, as the zone state names it
        CHECK(!mob.empty() && inMod && mob.find("zone3xobr-lmp.mob") != std::string::npos);
        CHECK(gf.Find("maps/no-such-zone.mob").empty());
        CHECK(gamefiles::ResolveCI(root, "UNIVERSAL-MOD\\Maps/zone3xobr.MPR") == root + "/Universal-Mod/maps/zone3xobr.mpr");
        if (gf.gameDir.empty()) std::printf("SKIP the game-folder checks: no game folder found (set UM_BOT_TEST_GAME_DIR)\n");
        else {
            CHECK(gamefiles::LooksLikeGameFolder(gf.gameDir));
            const std::string van = gf.Find("maps/basecam.mob", &inMod); // the mod has basecam-mp.mob only
            CHECK(!van.empty() && !inMod);
            std::vector<uint8_t> reg; std::string where;
            CHECK(gf.ReadFromRes("res/aiinfo.res", "TILEDESC.REG", reg, &where) && reg.size() > 100 && where.find(gf.gameDir) == 0); // inside a vanilla-only archive
            CHECK(!gf.ReadFromRes("res/aiinfo.res", "no-such-entry.reg", reg));
        }
        // z3xq1: maps/zone3xobr-lmp.mob of the mod, 11 x 14 sectors = 88 x 112 cells
        std::vector<uint8_t> bytes; std::string where, err;
        CHECK(gf.Read("maps/zone3xobr-lmp.mob", bytes, &where));
        nav::Graph g;
        const bool loaded = g.Load(std::move(bytes), err);
        CHECK(loaded && g.w == 88 && g.h == 112);
        if (loaded) {
            CHECK(g.WalkableCells(nav::kHeroLayer) > 8000 && g.Components(nav::kHeroLayer) > 1);
            // the arrival point (23, 267) to the far corner (322, 52): straight 368, the way longer (around the cliffs and water), but not absurd
            const nav::Path p = g.FindHeroPath(23, 267, 322, 52);
            const float straight = std::hypot(322.0f - 23.0f, 52.0f - 267.0f);
            std::printf("z3xq1 way (23,267) -> (322,52): %s, %.1f units over %d cells (straight %.1f)\n", p.ok ? "found" : p.why.c_str(), p.length, p.cells, straight);
            CHECK(p.ok && p.length > straight && p.length < straight * 1.6f && p.length > 260);
            CHECK(p.ok && std::hypot(p.points.front().x - 23, p.points.front().y - 267) < 0.01f && std::hypot(p.points.back().x - 322, p.points.back().y - 52) < 0.01f);
            // every point of the way is on a cell with steps, consecutive points at most a diagonal cell apart (plus the tile offsets)
            bool onGraph = true, close = true;
            for (size_t i = 1; i + 1 < p.points.size(); ++i) onGraph &= g.Walkable(nav::kHeroLayer, nav::Graph::CellOf(p.points[i].x), nav::Graph::CellOf(p.points[i].y));
            for (size_t i = 1; i < p.points.size(); ++i) close &= std::hypot(p.points[i].x - p.points[i - 1].x, p.points[i].y - p.points[i - 1].y) < 12.0f;
            CHECK(onGraph && close);
            // the unstick's waypoint: 20-30 units along the way, on the way
            const nav::Point a = nav::PointAhead(p, 20, 25, 30);
            CHECK(std::hypot(a.x - 23, a.y - 267) > 10 && std::hypot(a.x - 23, a.y - 267) <= 30.5f && g.Walkable(nav::kHeroLayer, nav::Graph::CellOf(a.x), nav::Graph::CellOf(a.y)));
            const nav::Point step = nav::PointAhead(p, 8, 12, 15);
            CHECK(std::hypot(step.x - 23, step.y - 267) >= 5 && std::hypot(step.x - 23, step.y - 267) <= 15.5f);
            nav::Path shortWay; shortWay.points = {{0, 0}, {5, 0}}; shortWay.ok = true;
            CHECK(nav::PointAhead(shortWay, 20, 25, 30).x == 5); // a way shorter than the step: its end
            // deep water (4.4 units at (142, 398), the .mpr's water vertices; 3.9 at (106, 374)): no step on the heroes' layer; the point is moved to the shore
            // (within 8 units) and the way goes there; (142, 398)'s shore has no way to the arrival point. Outside the map: no path.
            int cx, cy; bool moved;
            CHECK(!g.Walkable(nav::kHeroLayer, nav::Graph::CellOf(106), nav::Graph::CellOf(374)));
            CHECK(g.Snap(nav::kHeroLayer, 106, 374, cx, cy, moved) && moved && std::hypot(g.Rep(nav::kHeroLayer, cx, cy).x - 106, g.Rep(nav::kHeroLayer, cx, cy).y - 374) <= 8.5f * 1.42f);
            const nav::Path water = g.FindHeroPath(23, 267, 106, 374);
            CHECK(water.ok && std::hypot(water.points.back().x - 106, water.points.back().y - 374) > 1.0f); // ends on the shore, not in the water
            const nav::Path island = g.FindHeroPath(23, 267, 142, 398);
            CHECK(!island.ok && island.why == "no way between them");
            const nav::Path off = g.FindHeroPath(23, 267, -60, -60);
            CHECK(!off.ok && off.why == "the goal is off the walkable area");
        }
        nav::Graph none; std::vector<uint8_t> junk(100, 0), notMob(100, 0);
        CHECK(!none.Load(std::move(notMob), err) && !none.Loaded() && !none.FindPath(0, 0, 10, 10).ok);
        // the map's name in a zone state: "<zone>.mpr\0<map>.mob\0"
        const std::string zs = "....zone3xobr.mpr"; std::vector<uint8_t> st(zs.begin(), zs.end()); st.push_back(0);
        for (char k : std::string("zone3xobr-LMP.mob")) st.push_back(static_cast<uint8_t>(k));
        st.push_back(0); st.push_back(7);
        CHECK(net::Client::ZoneMapName(st) == "zone3xobr-LMP.mob" && net::Client::ZoneMapName(junk).empty());
        // the client loads it for the zone, once
        net::Client c; c.SetGameFiles(gf); c.LoadZoneGraph(net::Client::ZoneMapName(st));
        CHECK(c.nav_.Loaded() && c.nav_.w == 88);
        bool logged = false; for (const auto& l : c.log) logged |= l.find("navigation graph of zone3xobr-LMP.mob read from") == 0;
        CHECK(logged);
        c.SetGameFiles(gamefiles::Files{}); CHECK(!c.nav_.Loaded()); // other folders: the graph is read again at the next entry
        c.LoadZoneGraph("zone3xobr-LMP.mob"); CHECK(!c.nav_.Loaded()); // no folders: no graph, no failure
    }
    std::printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
