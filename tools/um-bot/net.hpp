// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Kyr4l
// The game's network protocol (UDP), as far as it is decoded (_cpr/claude-re/net/README.md): every packet starts
// with a type byte.
//   03 u32                get info        -> 05 u32(echo) u32 key, host name\0, game details
//   04 u32 key u32 cookie u32 0   login   -> 06 u32 our cookie (accepted) / 07 u32 u8 reason (rejected)
//   00 u16 seq u16 ack u32 ackbits u16 id u8 len [len] u8 n [n messages]   updates (the game's messages inside);
//                         an empty one (len 0, n 0) is a keep-alive the server accepts
//   01 u32 client id      disconnect
// Game messages inside updates: a flag byte before every 8, then u8 kind, u16 id, payload (ReadMessages). The kind is the message
// class (0x4142F0's factories): 1 player record (the server's), 5 JOIN (name\0 unit\0 u32 u8 u32): the server
// then lists the player, announces "connected" in the chat and shows its face in the lobby.
#pragma once

#include "mp_file.hpp" // the .mp compression (um-multitool)
#include "zone_exits.hpp" // the zone exits of the quest world (where a hero may leave it)

#include <cctype>
#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "game_files.hpp" // the game's and the mod's folders (the zone's map files); after winsock2.h (it includes windows.h)
#include "nav_graph.hpp"  // the zone's navigation graph (its .mob's AIGRAPH) and a path search on it

namespace net {

// um-bot.log next to the program: every log line with the wall clock time (the previous run's log is kept as um-bot.log.1), to send with a bug report.
inline std::FILE*& BotLogFile() { static std::FILE* f = nullptr; return f; }
inline void OpenBotLog(const std::string& path) {
    std::rename(path.c_str(), (path + ".1").c_str());
    BotLogFile() = std::fopen(path.c_str(), "w");
}
inline void BotLogLine(const std::string& s) {
    std::FILE* f = BotLogFile();
    if (!f) return;
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    const int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    std::fprintf(f, "%02d:%02d:%02d.%03d %s\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms, s.c_str());
    std::fflush(f);
}

struct ServerInfo {
    uint32_t key = 0;
    std::string host;           // the hosting player's name
    std::vector<uint8_t> details; // after the name (players, max ...: not all decoded)
};

class Client {
public:
    enum class State { Idle, AskingInfo, LoggingIn, Accepted, Rejected, Failed };
    State state = State::Idle;
    ServerInfo info;
    uint32_t clientId = 0;
    std::string error;
    std::vector<std::string> log;
    bool joined = false;           // the server lists our player

    // The session as the server's messages describe it (_cpr/claude-re/net/README.md: kinds 1, 2, 3, 8, 9, 11).
    struct Player { std::string name, unit; uint32_t state = 0, unitId = 0, tail = 0; uint8_t flag = 0; };
    std::map<uint16_t, Player> players;          // kind 1, by its object id
    std::map<uint16_t, std::string> quests;      // kind 11: "<quest>.mq"
    std::map<uint16_t, std::string> questStates; // kind 8: "<quest>_1" (available), "_2" (its zone is open)
    std::string chosenQuest;                     // kind 9
    // The host's own record has the flag byte 1 (clients' records 0 and a tail dword: checked with the host and two bots, 2026-10-20); a server without it: any other player.
    bool IsHost(const Player& p) const {
        for (const auto& kv : players) if (kv.second.flag == 1) return p.flag == 1;
        return p.name != name_;
    }
    bool ZoneOpen() const {                      // the chosen quest's zone can be entered: the server's quest state "<quest>_2" exists (it is removed when the host leaves the zone), or the host is in it
        for (const auto& kv : questStates) if (kv.second == chosenQuest + "_2") return true;
        if (!chosenQuest.empty()) for (const auto& kv : players) if (IsHost(kv.second) && kv.second.state == 0) return true; // the host is in it
        return false;
    }

    // The JOIN message sent once accepted (from the character's .mp): its name (with the clan tag), its unit name
    // and its u32 after the strings. The u32 1 / u8 1 are the host's own record's values (meaning not known yet).
    // The character: its name (with the clan tag), unit name, hero id (the .mp's u32) and the .mp's content (what is
    // uploaded when entering a quest). The JOIN: name\0 unit\0 u32 state, u8 0, u32 hero id.
    void SetCharacter(const std::string& name, const std::string& unit, uint32_t id, const std::vector<uint8_t>& mpRaw = {}) {
        name_ = name; unit_ = unit; heroId_ = 0; (void)id; mpRaw_ = mpRaw; // the hero id the file keeps (its last session's) is not sent in the JOIN: the server did not answer a first entry with a stale id (a 15 s stall)
        phase_ = Phase::Lobby; worldUnit = 0; heroJoined_ = false; reconnect = false; leavingAt_ = 0;
        // A new connection is a new lobby player: the loot record of a body (CWorldServer::LootUnit, keyed by the unit and the LOBBY player index) is not ours any more,
        // so the body of an earlier connection is forgotten (0.1.32 walked to it three times after a reconnect: "it did not open"). The server's stream starts anew.
        if (corpse_.id) Log("our body " + std::to_string(corpse_.id) + " belongs to the previous connection: not looted");
        corpse_ = Corpse{}; lootUntil_ = 0; partyHero_ = 0; partyHeroAt_ = -1; reentries_.clear(); freshLink_ = false;
        std::memset(win, 0, sizeof win); pos = 0;
        tx_.clear(); txOffset_ = 0; unacked_.clear(); resend_.clear(); rxChunks_.clear(); rx_.clear(); rxParsed_ = 0; rxBase_ = 0; got_.clear(); seenMessages_.clear();
        SetJoin(1, 0xFFFFFFFFu); // as the game: first without a hero, then with it
    }
    // Orders our hero (stream message 0x30, read by the server's 0x66FFF0, the same path as a click on the ground):
    // u32 n, n x u32 unit id, u32 flags (?), f32 x, y, z.
    std::string orderWhy_ = "?"; // why the next order is sent (set by the callers, logged with the order)
    std::string Where3() const { // "me (x,y) host (x,y) d" for the order log; "?" = not known (0.1.33: was printed as (0.0,0.0)); "host (x,y)~" = only the join snapshot (the arrival point, not believed)
        float mx = 0, my = 0, hx = 0, hy = 0; char b[160], me[40], ho[40];
        const bool m = Where(worldUnit, mx, my), h = Where(HostUnit(), hx, hy), hr = HostWhere(hx, hy) || !h;
        if (m) std::snprintf(me, sizeof me, "(%.1f,%.1f)", mx, my); else std::snprintf(me, sizeof me, "?");
        if (h) std::snprintf(ho, sizeof ho, "(%.1f,%.1f)%s", hx, hy, hr ? "" : "~"); else std::snprintf(ho, sizeof ho, "?");
        if (m && h) std::snprintf(b, sizeof b, "me %s host %s dHost %.1f", me, ho, std::hypot(mx - hx, my - hy)); else std::snprintf(b, sizeof b, "me %s host %s dHost ?", me, ho);
        return b;
    }
    void MoveTo(float x, float y, float z = 0, uint32_t flags = 0) {
        if (!worldUnit) return;
        { char b[80]; std::snprintf(b, sizeof b, "order: move to (%.1f,%.1f) ", x, y); Log(std::string(b) + "[" + orderWhy_ + "] " + Where3()); orderWhy_ = "?"; }
        // The server's handler (AiLogicPlayer::MoveToNow 0x5D39E0) releases the hero's leader and its kept target unless the party fights (player mode 2): the follow link
        // is gone and is sent again once this move has ended (SetLeader would cancel the move).
        if (leaderOf_) { leaderOf_ = 0; Log("the move drops the server's follow link: linked again when the move ends"); }
        leaderLostAt_ = Now(); ownMoveSeen_ = false;
        std::vector<uint8_t> m{0x30};
        Put32(m, 1); Put32(m, worldUnit); Put32(m, flags);
        for (float f : {x, y, z}) { uint32_t v; std::memcpy(&v, &f, 4); Put32(m, v); }
        StreamMessage(m);
    }
    // The players' heroes, from their 0x41 updates (decoded from live walks, 2026-10-03; the rest not decoded yet):
    // while a unit walks, its update holds "00 00 10", f32 x, f32 y (where it walks to), 2 bytes, u16 x, u16 y (the cell
    // it is in), all in half map units. Between updates it is assumed to walk on at kWalkSpeed.
    struct Pos { float x = 0, y = 0, tx = 0, ty = 0; double at = 0; float speed = 1.5f; bool real = false; }; // real: from a walk, not only the snapshot of the join (the arrival point, for every player)
    static constexpr float kWalkSpeed = 1.5f; // map units per second: the first guess for a unit (a run is about 3.9, learned per unit from its updates)
    std::map<uint32_t, Pos> unitPos;
    // A new position report: the unit's speed is learned from how far it moved since the previous report while it was walking somewhere.
    // Updates sometimes decode to impossible positions (seen: x = 9345.8 on a map 400 wide: the bot then thought the host was thousands of units away and ran off after it).
    // A report outside the map, or a jump of more than 60 units within 3 s, is dropped (three in a row are believed: a real teleport).
    std::map<uint32_t, int> badPos_;
    struct Jump { float x = 0, y = 0; int count = 0; };
    std::map<uint32_t, Jump> jumpSeen_;
    std::function<void(uint32_t, bool, size_t, int)> updateHook; // research: every 0x41 update tried (id, known unit, end offset or 0, the byte after it or -1)
    std::function<void(uint32_t, float, float, const char*)> rawPosHook; // research (research/poscheck.cpp): every decoded position before the filters below
    const char* posSrc_ = "?"; // which field the position being set came from
    // Sections 1 and 2 hold a position that is only a snapshot: it can lag the unit's walk (monsters: ~2 units) or even be a stale spawn point (a host moved by
    // research pokes kept (23,267) in every snapshot, seen 2026-10-21 against um.dll's UNITS). The walk (section 10's steps) is the position that follows
    // the unit, so a snapshot is believed only for a unit with no recent position from a walk.
    bool SnapshotWelcome(uint32_t id) const { const auto p = unitPos.find(id); return p == unitPos.end() || Now() - p->second.at > 6.0; }
    void SetPos(uint32_t id, float x, float y, float tx, float ty) {
        if (rawPosHook) rawPosHook(id, x, y, posSrc_);
        if (!(tx > 0 && tx < 1024 && ty > 0 && ty < 1024)) { tx = x; ty = y; } // a destination outside the map is no destination
        const auto prev = unitPos.find(id);
        const bool inside = x > 4 && x < 1024 && y > 4 && y < 1024; // (the garbage also lands near the corner: (0.9, 0.5) made the bot run to the origin)
        const bool jump = prev != unitPos.end() && Now() - prev->second.at < 3.0 && std::hypot(x - prev->second.x, y - prev->second.y) > 60.0f;
        if (!inside) { if (++badPos_[id] % 50 == 1) Log("ignored an impossible position of unit " + std::to_string(id) + " (from " + posSrc_ + "): (" + std::to_string(x) + "," + std::to_string(y) + ")"); return; } // never believed
        if (jump) { // a real teleport shows up as three reports that agree with each other; decoding garbage varies from report to report
            Jump& j = jumpSeen_[id];
            if (j.count > 0 && std::hypot(x - j.x, y - j.y) < 3.0f) ++j.count; else { j.x = x; j.y = y; j.count = 1; }
            if (j.count < 3) return;
        }
        jumpSeen_.erase(id);
        badPos_[id] = 0;
        Pos np{x, y, tx, ty, Now(), kWalkSpeed, std::strcmp(posSrc_, "f2") != 0};
        const auto it = unitPos.find(id);
        if (it != unitPos.end()) {
            const Pos& o = it->second;
            np.speed = o.speed;
            if (!np.real) np.real = o.real; // a snapshot does not make a walked position unreal
            const double dt = np.at - o.at;
            if (dt > 0.05 && dt < 2.0 && (o.tx != o.x || o.ty != o.y)) {
                const float observed = static_cast<float>(std::hypot(x - o.x, y - o.y) / dt);
                if (observed > 0.3f && observed < 12.0f) np.speed = 0.6f * o.speed + 0.4f * observed;
            }
        }
        unitPos[id] = np;
        // Our own walked places (from a walk report, not a snapshot): known walkable points for the unstick moves below.
        if (id == worldUnit && np.real && (ownTrail_.empty() || std::hypot(x - ownTrail_.back().first, y - ownTrail_.back().second) > 2.0f)) {
            ownTrail_.emplace_back(x, y); if (ownTrail_.size() > 60) ownTrail_.pop_front();
        }
    }
    std::deque<std::pair<float, float>> ownTrail_; int unstickTry_ = 0;
    bool Where(uint32_t id, float& x, float& y) const { // the estimated position now
        const auto it = unitPos.find(id);
        if (it == unitPos.end()) return false;
        const Pos& p = it->second;
        const float dx = p.tx - p.x, dy = p.ty - p.y, d = std::sqrt(dx * dx + dy * dy);
        // The walk is followed for at most 1.2 s past the last report (a walking unit reports about twice a second). A move the server could not carry out
        // (no path: the hero stays put and nothing more is reported) used to be followed to its destination: on the rig 2026-12-07 the bot "stood" 13 units
        // north of the ledge where it really was, and every decision after that (leash, approach, the follow) used the wrong place.
        const float walked = static_cast<float>(std::min(Now() - p.at, 1.2)) * p.speed;
        const float k = d > 0 ? std::min(1.0f, walked / d) : 1.0f;
        x = p.x + dx * k; y = p.y + dy * k;
        return true;
    }
    // The party the server sends: 0x80 (at the start and every 900-1800 ticks) and 0x83 (when the player leaves the world, with the items picked up)
    // + a length (2 bytes = size * 2, or 4 bytes = size * 2 + 1 from 15000) + the character in the .mp's unpacked format (zone name, u32, party, variables).
    // Candidates found by shape; the owner of the file validates them (mp::Parse and write back the same).
    struct PartyBlob { uint8_t op; std::vector<uint8_t> bytes; double at; };
    std::vector<PartyBlob> partyIn;              // not taken yet (takePartyIn)
    size_t partyBlobs = 0;                       // how many were received
    double partyOutAt_ = 0, worldSince_ = 0;                      // when a final party came while we were in the world and not leaving
    uint32_t partyHero_ = 0; double partyHeroAt_ = -1;            // our hero's world id from the last 0x80 party, and when it came (the entry takes it only when it came after our upload)
    double uploadAt_ = 0;                                         // when the entry's upload (08 + party + 00 identity) went out
    bool heroGuessed_ = false;                                    // worldUnit was guessed from the snapshot's ids (no party came): the camera message may correct it
    bool freshLink_ = false;                                      // the server closed our world link: the next upload opens a new one (a new CPlayerServer, its LZ window starts empty)
    void ReadParty(const std::vector<uint8_t>& m) {
        for (size_t o = 0; o + 6 < m.size(); ++o) {
            if (m[o] != 0x80 && m[o] != 0x83) continue;
            uint32_t len = 0; size_t hdr = 0;
            const uint16_t v16 = static_cast<uint16_t>(m[o + 1] | (m[o + 2] << 8));
            if (!(v16 & 1)) { len = v16 >> 1; hdr = 3; }
            else if (o + 5 < m.size()) { uint32_t v32; std::memcpy(&v32, &m[o + 1], 4); len = v32 >> 1; hdr = 5; }
            if (len < 60 || o + hdr + len > m.size()) continue;
            const uint8_t* b = &m[o + hdr];
            size_t z = 0; while (z < 40 && z < len && b[z]) ++z;           // the zone name: printable, then 0
            if (z == 0 || z >= 40 || b[z] != 0) continue;
            bool text = true; for (size_t k = 0; k < z; ++k) if (b[k] < 0x20 || b[k] > 0x7E) text = false;
            if (!text) continue;
            if (m[o] == 0x83 && phase_ == Phase::InWorld && worldUnit && leavingAt_ == 0 && Now() - worldSince_ > 8) partyOutAt_ = Now(); // the final party arrives without us leaving: the server took our hero out of the world (a death that left no health update)
            if (m[o] == 0x80) { // the party holds our hero's world id (member u0): OnMsg08_HeroUpload gives the uploaded hero the next free world id, and the identity's answer is 00 + this 0x80
                mp::Character pc; std::string perr;
                if (mp::Parse(std::vector<uint8_t>(b, b + len), pc, perr) && !pc.members.empty() && IsPlayerId(pc.members[0].u0)) { partyHero_ = pc.members[0].u0; partyHeroAt_ = Now(); }
            }
            partyIn.push_back({m[o], std::vector<uint8_t>(b, b + len), Now()});
            if (partyIn.size() > 8) partyIn.erase(partyIn.begin());
            ++partyBlobs;
            o += hdr + len - 1;
        }
    }
    void ReadUnits(const std::vector<uint8_t>& m) {
        ReadParty(m);
        for (size_t o = 0; o + 20 < m.size(); ++o) if (m[o] == 0x40) if (const size_t e = Creation(m, o)) o = e - 1; // creations first: exact
        // Experience shares (server message 0x18 = CPlayerServer::SendMsg18, sent by CWorldServer::GiveExperience 0x5911C0 on a kill in a session): u32 hero id,
        // f32 the hero's share. In a multiplayer session a kill's experience is split among ALL players' first heroes by sqrt(exp total + accumulator), whoever struck
        // the blow: a 500 exp bot next to a 74 million exp host gets 0.26 % (0.0129 of 5.0 per boar).
        for (size_t o = 0; o + 9 <= m.size(); ++o) {
            if (m[o] != 0x18) continue;
            uint32_t id; std::memcpy(&id, &m[o + 1], 4);
            if (!IsPlayerId(id)) continue;
            float v; std::memcpy(&v, &m[o + 5], 4);
            const uint8_t nx = o + 9 < m.size() ? m[o + 9] : 0x41;
            if (!(v >= 0 && v < 1e7f) || !(o + 9 >= m.size() || nx == 0x18 || nx == 0x41 || nx == 0x42 || nx == 0x43 || nx == 0x40 || nx == 0x60 || nx == 0x81 || nx == 0x0B)) continue;
            expShare_[id] += v;
            if (id == worldUnit) { expGained += v; Log("experience share +" + std::to_string(v) + " (total " + std::to_string(expGained) + ")"); }
            o += 8;
        }
        // Our hero's record (message 05, right after the snapshot): our name, then "91" + f32 x, y: the arrival point.
        if (worldUnit && !unitPos.count(worldUnit) && !m.empty() && m[0] == 0x05 && !name_.empty()) {
            const auto it = std::search(m.begin(), m.end(), name_.begin(), name_.end());
            for (size_t k = static_cast<size_t>(it - m.begin()) + name_.size(); it != m.end() && k + 9 <= m.size() && k < static_cast<size_t>(it - m.begin()) + 90; ++k) {
                if (m[k] != 0x91 || m[k + 1]) continue;
                float x, y; std::memcpy(&x, &m[k + 1], 4); std::memcpy(&y, &m[k + 5], 4);
                if (x > 0 && y > 0 && x < 2048 && y < 2048) SetPos(worldUnit, x, y, x, y);
                break;
            }
        }
        // The camera message 0x04 {f32 x, y, z, u32 unit id, u32 flag} (CPlayerServer::SendMsg04_CameraAt 0x66ED30): World::PlayerIn sends it after our 09 with the hero it has just
        // spawned, so it is where our hero stands (the bot's own position was unknown until its first walk: "me (0.0,0.0)") and which unit it is (checks the entry's choice).
        for (size_t o = 0; worldUnit && o + 21 <= m.size(); ++o) {
            if (m[o] != 0x04) continue;
            float x, y, z; uint32_t id, flag;
            std::memcpy(&x, &m[o + 1], 4); std::memcpy(&y, &m[o + 5], 4); std::memcpy(&z, &m[o + 9], 4); std::memcpy(&id, &m[o + 13], 4); std::memcpy(&flag, &m[o + 17], 4);
            if (!IsPlayerId(id) || flag > 255 || !(x > 4 && x < 1024 && y > 4 && y < 1024 && z > -300 && z < 1000)) continue;
            bool other = false; for (const auto& kv : players) if (kv.second.name != name_ && kv.second.unitId == id) other = true;
            if (other || dead_.count(id)) continue;
            if (id != worldUnit && heroGuessed_) { Log("the server's camera message names unit " + std::to_string(id) + ": that is our hero (the snapshot guess was " + std::to_string(worldUnit) + ")"); worldUnit = id; heroGuessed_ = false; SetJoin(0, id); }
            if (id != worldUnit) continue;
            const auto it = unitPos.find(id);
            if (it == unitPos.end() || !it->second.real) { posSrc_ = "cam"; SetPos(id, x, y, x, y); Log("our hero stands at (" + std::to_string(x).substr(0, 5) + "," + std::to_string(y).substr(0, 5) + "): from the server's camera message"); }
            o += 20;
        }
        // Sub-messages of other kinds (their lengths unknown) sit between them: every 0x41 / 0x42 is tried where it
        // decodes cleanly (ends at the message's end or at another known sub-message).
        for (size_t o = 0; o + 5 <= m.size(); ++o) {
            if ((m[o] == 0x42 || m[o] == 0x43) && o + 5 <= m.size() && (o + 5 == m.size() || m[o + 5] == 0x41 || m[o + 5] == 0x42 || m[o + 5] == 0x43 || m[o + 5] == 0x60)) { // 0x42 / 0x43 u32 id: the unit leaves the view / its body is gone
                uint32_t id; std::memcpy(&id, &m[o + 1], 4);
                if (id == corpse_.id && id != worldUnit) { Log("our body is gone: looted"); corpse_.id = 0; }
                if (unitPos.count(id)) { unitPos.erase(id); o += 4; }
                continue;
            }
            if (m[o] != 0x41 || o + 7 > m.size()) continue;
            uint32_t id; std::memcpy(&id, &m[o + 1], 4);
            if (!((id >= 0x100 && id < 0x01000000) || IsPlayerId(id))) continue;
            // An update is believed only when the unit is known (a creation or an earlier update came first: the values are deltas against its state, so an unknown
            // unit decodes to garbage) and when it ends where another record starts. Replays of 3 captures (research/endstats.cpp): 99.3 % of the known units' updates are
            // followed by 0x41 / 0x60 / 0x42 / 0x50 / 0x52 / 0x80 / 0x3B or the end; the rest (00, 0F, 8F, A5, 62 ...) are misreads, and one used to store a wrong state.
            const bool known = unitInfo_.count(id) || unitFields_.count({id, 0}) || unitFields_.count({id, 10}) || id == worldUnit;
            dryRun_ = true; const size_t e0 = UnitUpdate(m, o); dryRun_ = false;
            const int after = e0 && e0 < m.size() ? m[e0] : -1;
            if (updateHook) updateHook(id, known, e0, after);
            const bool plausible = e0 && (after < 0 || (after >= 0x40 && after <= 0x43) || after == 0x50 || after == 0x52 || after == 0x60 || after == 0x80 || after == 0x81 || after == 0x3B || after == 0x0B || after == 0x18 || after == 0x0E || after == 0x04);
            if (!known || !plausible) { if (e0 && known && ++updatesRejected_ % 25 == 1) Log("a unit update did not end at another record (" + std::to_string(updatesRejected_) + " so far): ignored, next byte " + std::to_string(after)); continue; }
            const size_t e = UnitUpdate(m, o);
            if (e) o = e - 1;
        }
    }
    size_t updatesRejected_ = 0; // known units' updates dropped because they did not end at another record (misreads)
    // A 0x41 unit update (game.exe: client 0x6687B0 -> unit 0x52EF90, its base 0x50EC30; reads 0x47E000): u32 id, u16
    // mask of the fields sent, then each field in order. Every value is delta coded against the unit's previous one:
    // a bit "unchanged", else for each 4-byte chunk a bit "unchanged" or the 4 bytes, then the rest raw. Bits are read
    // from bytes taken from the stream when needed (low bit first), a new byte at each field. Field 10 is the walk:
    // 3 bytes (the step count = 2nd * 256 + 3rd), 3 u16, 4 f32 (the destination x2 in the 2nd and 3rd), then the steps
    // (u16 each: bits 0-1 / 2-3 = x / y -1, 0, +1 from the last, 3 = an absolute u16 follows: cells of half a unit).
    // Returns the offset after it, 0 when it could not be read.
    // A unit's creation (stream message 0x40, client handler 0x667EC0 = WorldClient::OnUnitCreated), decoded 2026-10-19:
    //   u32 id, u32 kind (0x32 a player's hero, 0x34 a monster / NPC), u32 prototype row (the figure's DB row), u32 flags (0x8000 ..),
    //   3 x f32 complexion (the morph), CString (empty), CString figure ("unhuma"), CString texture, CString label, u16 n + n CStrings (the figure's
    //   part names), CString name (a hero's; empty for monsters), u32 (the prototype row again for monsters), then a full 0x41 body from its mask
    //   (CMapObject::UnpackNetState against empty fields): the unit's whole state, position included.
    struct UnitInfo { uint32_t kind = 0, proto = 0, flags = 0; std::string figure, texture, label, name; float morph[3] = {0, 0, 0}; };
    std::map<uint32_t, double> expShare_; // hero id -> the experience shares seen (0x18 messages)
    double expGained = 0;                 // our hero's experience shares so far
    std::map<uint32_t, UnitInfo> unitInfo_;
    std::map<uint32_t, uint32_t> unitEnemies_; // id -> bit mask of the sides it is hostile to
    std::map<uint32_t, int> unitSide_;         // id -> the .mob's player / side number
    // Is this unit hostile to our hero (its enemy mask has our side's bit)? Unknown (not created yet): false.
    bool Hostile(uint32_t id) const {
        const auto e = unitEnemies_.find(id);
        const auto me = unitSide_.find(worldUnit);
        const int mySide = me == unitSide_.end() ? 0 : me->second;
        return e != unitEnemies_.end() && (e->second >> mySide & 1);
    }
    // Returns the offset after the record, 0 when m[o..] does not decode as one (the caller then moves on).
    size_t Creation(const std::vector<uint8_t>& m, size_t o) {
        size_t p = o + 1;
        auto u32 = [&](uint32_t& v) { if (p + 4 > m.size()) return false; std::memcpy(&v, &m[p], 4); p += 4; return true; };
        auto cstr = [&](std::string& s) { s.clear(); while (p < m.size() && m[p]) { if (m[p] < 0x20 || s.size() > 200) return false; s += static_cast<char>(m[p++]); } if (p >= m.size()) return false; ++p; return true; };
        UnitInfo u; uint32_t id = 0, tail = 0; std::string skip, part;
        if (!u32(id) || !u32(u.kind) || !u32(u.proto) || !u32(u.flags)) return 0;
        const bool player = IsPlayerId(id);
        if (u.kind < 0x32 || u.kind > 0x34 || u.proto > 4096 || (!player && (id < 2 || id >= 0x01000000))) return 0;
        if (p + 12 > m.size()) return 0;
        for (float& f : u.morph) { std::memcpy(&f, &m[p], 4); p += 4; if (!(f >= -8 && f <= 8)) return 0; }
        if (!cstr(skip) || !cstr(u.figure) || !cstr(u.texture) || !cstr(u.label)) return 0;
        if (u.figure.empty() || p + 2 > m.size()) return 0;
        const int n = m[p] | m[p + 1] << 8; p += 2;
        if (n > 64) return 0;
        for (int i = 0; i < n; ++i) if (!cstr(part)) return 0;
        if (!cstr(u.name) || !u32(tail)) return 0;
        // the body: UnitUpdate wants "41 id mask ..."
        std::vector<uint8_t> b{0x41}; b.insert(b.end(), m.begin() + o + 1, m.begin() + o + 5); b.insert(b.end(), m.begin() + p, m.end());
        auto plausibleNext = [&](size_t q) { const uint8_t nx = q < m.size() ? m[q] : 0x41; return q >= m.size() || nx == 0x40 || nx == 0x41 || nx == 0x42 || nx == 0x43 || nx == 0x60 || nx == 0x81 || nx == 0x0B || nx == 0x18 || nx == 0x0E || nx == 0x04; };
        dryRun_ = true; const size_t e0 = UnitUpdate(b, 0); dryRun_ = false;
        if (!e0 || !plausibleNext(p + (e0 - 5))) {
            // The body did not decode (a stationary monster's order section, seen 2026-10-19, is shaped differently than the walking ones). Recover what is needed
            // without it: the next record's header marks the end; the tail is section 11 (hostility mask, side) when it is the last section; the position sits right
            // after the mask (section 0 unchanged, section 2's first bits, then f32 x, f32 y).
            size_t q = p + 20; bool found = false;
            auto validId = [&](size_t at) { if (at + 5 > m.size()) return false; uint32_t v; std::memcpy(&v, &m[at + 1], 4); return (v >= 2 && v < 0x01000000u) || IsPlayerId(v); };
            for (; q <= m.size() && q < p + 400; ++q) { // the first place after which another sub-message starts and before which section 11 sits as the record's tail
                if (m[q - 6] == 0 || (m[q - 6] & 0x0F) != 0x08 || m[q - 1] > 31) continue;
                const bool atEnd = q == m.size();
                const bool next = !atEnd && (((m[q] == 0x40 || m[q] == 0x41 || m[q] == 0x42 || m[q] == 0x43) && validId(q)) || m[q] == 0x60 || m[q] == 0x81);
                if (atEnd || next) { found = true; break; }
            }
            if (!found) return 0;
            if (q < p + 20 || q - p > 400) return 0;
            const int mask = m[p] | m[p + 1] << 8;
            if (!(mask & 0x800) || (mask & 0x3000) || (mask & 1) == 0 || m[q - 6] == 0 || (m[q - 6] & 0x0F) != 0x08) return 0;
            const uint8_t side = m[q - 1]; uint32_t enemies; std::memcpy(&enemies, &m[q - 5], 4);
            if (side > 31) return 0;
            unitInfo_[id] = u; unitSide_[id] = side; unitEnemies_[id] = enemies;
            if (u.flags & 0x80000u) { MarkDead(id); }
            else if (m[p + 2] == 0x01 && (mask & 4) && p + 12 < m.size()) { float x, y; std::memcpy(&x, &m[p + 4], 4); std::memcpy(&y, &m[p + 8], 4); if (x > 0 && y > 0 && x < 4096 && y < 4096) { posSrc_ = "cr"; SetPos(id, x, y, x, y); } }
            return q;
        }
        const size_t e = UnitUpdate(b, 0);
        if (!e) return 0;
        unitInfo_[id] = u;
        if (u.flags & 0x80000u) { MarkDead(id); } // flags bit 0x80000: a body (the game's own record flag)
        return p + (e - 5);
    }
    struct Field { std::vector<uint8_t> b; size_t at = 0; };
    std::map<std::pair<uint32_t, int>, Field> unitFields_;
    std::map<uint32_t, int> unitHp_, unitMana_, unitHpMax_, unitManaMax_;
    std::map<uint32_t, int> unitPace_;   // id -> pace (section 6)
    std::map<uint32_t, uint32_t> unitTarget_; // who attacks whom (field 10 mode 3)
    std::map<uint32_t, int> unitMode_;        // each unit's current order (field 10 mode: 0 none, 2 move to a point, 3 attack)
    std::map<uint32_t, int> unitAction_; // field 8's action code: 0xFE idle, 0x07 often in a fight
    double hostHurtAt_ = -99;
    std::set<uint32_t> dead_;
    bool dryRun_ = false;   // UnitUpdate decodes and reports its end without storing anything
    size_t UnitUpdate(const std::vector<uint8_t>& m, size_t o) {
        std::map<int, Field> work;               // the fields as they would become: kept only if the update reads cleanly
        std::vector<std::function<void()>> commit; // and its effects
        size_t p = o + 5;
        int bitMask = 0x80, bitByte = 0;
        bool bad = false;
        auto raw = [&](size_t n) { if (p + n > m.size()) { bad = true; return static_cast<const uint8_t*>(nullptr); } const uint8_t* r = m.data() + p; p += n; return r; };
        auto bit = [&]() { bitMask *= 2; if (bitMask > 0x80) { bitMask = 1; const uint8_t* b = raw(1); bitByte = b ? *b : 0; } return (bitByte & bitMask) != 0; };
        uint32_t id; std::memcpy(&id, m.data() + o + 1, 4);
        const uint8_t* mk = raw(2);
        if (!mk) return 0;
        const int mask = mk[0] | mk[1] << 8;
        auto delta = [&](Field& f, size_t n) -> const uint8_t* {
            if (f.b.size() < f.at + n) f.b.resize(f.at + n);
            uint8_t* v = f.b.data() + f.at;
            f.at += n;
            if (bit()) return v;
            for (size_t k = 0; k < n / 4; ++k) if (!bit()) { const uint8_t* r = raw(4); if (!r) return v; std::memcpy(v + 4 * k, r, 4); }
            if (n % 4) { const uint8_t* r = raw(n % 4); if (r) std::memcpy(v + n - n % 4, r, n % 4); }
            return v;
        };
        static const std::map<int, std::vector<size_t>> kSizes = {{0, {24}}, {1, {12}}, {2, {1, 12, 16}}, {4, {264}}, {5, {4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4}},
                                                                  {6, {4, 4, 4}}, {7, {1}}, {8, {1, 1, 4, 1}}, {11, {4, 1, 4}}, {12, {20}}, {13, {4}}};
        for (int k = 0; k <= 13 && !bad; ++k) {
            if (!(mask & (1 << k))) continue;
            if (!work.count(k)) { const auto it = unitFields_.find({id, k}); work[k] = it != unitFields_.end() ? it->second : Field{}; }
            Field& f = work[k];
            f.at = 0;
            bitMask = 0x80;
            const auto sz = kSizes.find(k);
            if (sz != kSizes.end()) {
                int elem = -1;
                for (size_t n : sz->second) {
                    ++elem;
                    const uint8_t* v = delta(f, n);
                    // field 11 (CUnit::WriteNetState chunk 0xB): u32 mask of the sides this unit is hostile to (+0x248 & +0x244), u8 side (+0x250), u32 owner id
                    // section 6 (CUnit::ReadNetState): u32 +0x264, u32 +0x268 = the unit's pace / attack mode (SetAttackMode: 0 crawl, 1 sneak, 2 walk, 3 run), u32 +0x26C
                    if (k == 6 && !bad && elem == 1) { uint32_t pc; std::memcpy(&pc, v, 4); commit.push_back([this, id, pc] { unitPace_[id] = static_cast<int>(pc); }); }
                    if (k == 11 && !bad && elem == 0) { uint32_t mask; std::memcpy(&mask, v, 4); commit.push_back([this, id, mask] { unitEnemies_[id] = mask; }); }
                    if (k == 11 && !bad && elem == 1) commit.push_back([this, id, side = v[0]] { unitSide_[id] = side; });
                    // section 0 (24 bytes), as 16-bit elements: [1] HP, [2] HP max, [3] mana, [4] mana max (the test hero: 38 / 38, 57 / 57; the host 1569 / 1569, 1255 / 1255).
                    // (Up to 0.1.2 the HP was read from [2]: the maximum, which never falls.)
                    if (k == 0 && !bad) {
                        auto s16 = [&](int o) { return static_cast<int16_t>(v[o] | v[o + 1] << 8); };
                        commit.push_back([this, id, hp = s16(2), hpMax = s16(4), mana = s16(6), manaMax = s16(8)] {
                            unitMana_[id] = mana; unitManaMax_[id] = manaMax; unitHpMax_[id] = hpMax;
                            auto h = unitHp_.find(id);
                            if (hp <= 0 && h != unitHp_.end() && h->second > 0) { MarkDead(id); }
                            if (h != unitHp_.end() && hp < h->second && id == HostUnit()) hostHurtAt_ = Now();
                            if (h != unitHp_.end() && hp < h->second && id == worldUnit) selfHurtAt_ = Now();
                            unitHp_[id] = hp;
                        });
                    }
                    if (k == 8 && n == 1 && sz->second.size() == 4 && !bad && f.at == 2) commit.push_back([this, id, a = v[0]] { // the action code: 0xFE idle, 0x07 fight, 0xFF dead (seen when the host kills a monster)
                        unitAction_[id] = a;
                        if (a == 0xFF && id < 0x01000000u) { MarkDead(id); }
                    });
                    if (k == 2 && !bad && n == 12) { float x, y; std::memcpy(&x, v, 4); std::memcpy(&y, v + 4, 4); if (x > 0 && y > 0 && x < 4096 && y < 4096) commit.push_back([this, id, x, y] { if (SnapshotWelcome(id)) { posSrc_ = "f2"; SetPos(id, x, y, x, y); } }); }
                    // section 1 (12 bytes) is not a position (decoded values 0.2 / 0.5 on units at x = 30..60, seen 2026-10-21): not used
                }
            } else if (k == 3) {
                const int n = *delta(f, 1);
                raw(static_cast<size_t>(n) * 5);
            } else if (k == 9) {
                while (const uint8_t* c = raw(1)) if (!*c) break;
            } else if (k == 10) {
                const int mode = *delta(f, 1); // 0 none, 2 move to a point, 3 attack a unit
                const int hi = *delta(f, 1), lo = *delta(f, 1);
                for (int q = 0; q < 3; ++q) { if (f.b.size() < f.at + 2) f.b.resize(f.at + 2); if (!bit()) { if (const uint8_t* r = raw(2)) std::memcpy(f.b.data() + f.at, r, 2); } f.at += 2; }
                float fl[4];
                for (float& v : fl) std::memcpy(&v, delta(f, 4), 4);
                uint32_t target; std::memcpy(&target, &fl[1], 4);
                if (mode == 3 && std::getenv("UM_BOT_DUMP10")) { char b[200]; std::snprintf(b, sizeof b, "field 10 attack: unit %u fl %g %g %g %g (fl1 bits %u)", id, fl[0], fl[1], fl[2], fl[3], target); Log(b); } // research
                commit.push_back([this, id, mode, target] { unitMode_[id] = mode; if (mode == 3) unitTarget_[id] = target; else unitTarget_.erase(id); });
                int cx = -1, cy = -1;
                for (int st = 0; st < hi * 256 + lo && !bad; ++st) {
                    const uint8_t* c = raw(2);
                    if (!c) break;
                    const int code = c[0] | c[1] << 8;
                    auto axis = [&](int bits, int& v) {
                        if (bits == 3) { if (const uint8_t* a = raw(2)) v = a[0] | a[1] << 8; }
                        else if (v >= 0) v += bits - 1;
                    };
                    axis(code & 3, cx);
                    axis((code >> 2) & 3, cy);
                    if (st == 0 && cx >= 0 && cy >= 0) { // where it is now, where it walks to (unknown when only the creation sent it)
                        const float x = (cx + 0.5f) / 2, y = (cy + 0.5f) / 2;
                        const bool dest = mode == 2 && fl[1] > 0 && fl[2] > 0; // only a move order holds a destination: in an attack the field is the target's id
                        commit.push_back([this, id, x, y, tx = dest ? fl[1] / 2 : x, ty = dest ? fl[2] / 2 : y] { posSrc_ = "f10"; SetPos(id, x, y, tx, ty); });
                    }
                }
            }
        }
        if (bad) return 0;
        if (p > m.size()) return 0;
        if (dryRun_) return p;
        for (auto& kv : work) unitFields_[{id, kv.first}] = std::move(kv.second);
        for (auto& c : commit) c();
        return p;
    }    // An order on a target object (stream message 0x31, server handler 0x670190 -> 0x5D3C30 with order 4): u32 n,
    // n x u32 unit id, u32 ?, u32 the target's id, u32 ?. On a monster: attack it (to confirm).
    void Attack(uint32_t target, uint32_t a = 0, uint32_t c = 0) {
        if (!worldUnit) return;
        Log("order: attack unit " + std::to_string(target) + " [" + orderWhy_ + "] " + Where3()); orderWhy_ = "?";
        std::vector<uint8_t> m{0x31};
        Put32(m, 1); Put32(m, worldUnit); Put32(m, a); Put32(m, target); Put32(m, c);
        StreamMessage(m);
    }
    // Cast orders (client senders CPlayerClient::SendMsg33 0x66AC70 / SendMsg32 0x66ACD0 / SendMsg33_UseWeapon 0x66AD40; server handlers 0x670820 / 0x6708D0,
    // AiLogicPlayer::CastOn / CastAt -> CUnitServer::QueueCastOn / QueueCastAt), decoded 2026-10-19:
    //   0x33  u32 spell, u32 caster unit id, u32 target object id, u8 flag (shift / queue)      cast on a target
    //   0x32  u32 spell, u32 caster unit id, f32 x, y, z, u8 flag                                cast at a point
    // The spell is the spell object's id from the party data (the .mp's spell list); a quick item (potion 5 / scroll 8 on the belt) is `slot | 0x80000000`.
    void CastOn(uint32_t spell, uint32_t target, bool queue = false) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x33};
        Put32(m, spell); Put32(m, worldUnit); Put32(m, target); m.push_back(queue ? 1 : 0);
        StreamMessage(m);
    }
    void CastAt(uint32_t spell, float x, float y, float z = 0, bool queue = false) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x32};
        Put32(m, spell); Put32(m, worldUnit);
        for (float f : {x, y, z}) { uint32_t v; std::memcpy(&v, &f, 4); Put32(m, v); }
        m.push_back(queue ? 1 : 0);
        StreamMessage(m);
    }
    void UseQuickSlot(int slot, uint32_t target) { CastOn(0x80000000u | static_cast<uint32_t>(slot), target); }
    // The hero's pace (stream message 0x35, server 0x6709D0 -> 0x555270: the unit's +0x268): u32 unit id, u8 mode
    // 0 crawl, 1 sneak, 2 walk, 3 run (um.dll's names).
    int pace = 3;
    bool matchPace = false;     // follow the host's pace (read from its section 6) instead of always running
    float leash = 25.0f;        // past this distance from the host the fight is dropped and the bot walks back
    int priority = 0;           // 0 heal the player first, 1 focus the player's target, 2 guard the player (only fights what is near the player)
    // 0x39 SetLeader (u32 unit, u32 leader): the server's own follow (Brain::TickFollow: walks when farther than FollowMaxDist, stops inside FollowMinDist)
    void SetLeader(uint32_t unit, uint32_t leader) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x39};
        Put32(m, unit); Put32(m, leader);
        StreamMessage(m);
        Log("order: set leader of unit " + std::to_string(unit) + " to " + std::to_string(leader));
    }
    // 0x3B (u32 unit, u8 v): the battle button (CUnit +0x438, net section 13). Only a hero with it on (1) defends itself and the friendly sides by the game's own logic
    // (AiLogicPlayer::Regroup); the character file keeps the player's last choice, so the bot sets it when it enters.
    void SetBattleButton(uint8_t v) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x3B};
        Put32(m, worldUnit); m.push_back(v);
        StreamMessage(m);
        Log("order: battle button " + std::to_string(v));
        battleFor_ = worldUnit;
    }
    void SetPace(int mode) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x35};
        Put32(m, worldUnit);
        m.push_back(static_cast<uint8_t>(mode));
        StreamMessage(m);
        Log("order: stance " + std::to_string(mode) + " (0 crawl, 1 sneak, 2 walk, 3 run)");
        paceSent_ = mode;
    }
    // A chat line from another player ("^1Name^7: bot stay"): commands for the bot, after "bot" or its first name.
    // stay | wait | hold: stand where it is; follow | come: follow the host again; passive | defensive | aggressive: the engagement.
    void ChatCommand(const std::string& line) {
        std::string t;
        for (size_t i = 0; i < line.size(); ++i) { if (line[i] == '^' && i + 1 < line.size() && std::isdigit(static_cast<unsigned char>(line[i + 1]))) { ++i; continue; } t += line[i]; }
        const size_t colon = t.find(": ");
        if (colon == std::string::npos) return;
        const std::string speaker = t.substr(0, colon);
        if (speaker == name_ || name_.empty()) return;
        std::string msg = t.substr(colon + 2);
        for (char& c : msg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string first = name_.substr(0, name_.find_first_of(" |"));
        for (char& c : first) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const std::string& who : {std::string("bot"), first}) {
            if (who.empty() || msg.compare(0, who.size(), who) != 0 || msg.size() <= who.size() || !(msg[who.size()] == ' ' || msg[who.size()] == ',' || msg[who.size()] == ':')) continue;
            std::string cmd = msg.substr(who.size() + 1);
            while (!cmd.empty() && (cmd.front() == ' ' || cmd.front() == ',')) cmd.erase(cmd.begin());
            while (!cmd.empty() && (cmd.back() == ' ' || cmd.back() == '.' || cmd.back() == '!')) cmd.pop_back();
            if (cmd == "stay" || cmd == "wait" || cmd == "hold") { chatStay_ = true; Log("chat command: stay"); }
            else if (cmd == "follow" || cmd == "come") { chatStay_ = false; Log("chat command: follow"); }
            else if (cmd == "passive") { chatEngagement_ = 0; Log("chat command: passive"); }
            else if (cmd == "defensive") { chatEngagement_ = 1; Log("chat command: defensive"); }
            else if (cmd == "aggressive" || cmd == "attack") { chatEngagement_ = 2; Log("chat command: aggressive"); }
            else if (cmd == "leave" || cmd == "exit" || cmd == "quit" || cmd == "go home") { Log("chat command: leave the zone"); LeaveWorld(); }
            else if (cmd == "reset") { chatStay_ = false; chatEngagement_ = -1; Log("chat command: back to the settings"); }
            else Log("chat command not understood: " + cmd);
            return;
        }
    }
    // What the bot is doing, for the window.
    std::string Doing() const {
        if (!worldUnit) return phase_ == Phase::Lobby ? "waiting in the lobby" : "entering the quest";
        if (Now() < lootUntil_) return "walking to its body to loot it";
        if (fightTarget_) return "fighting unit " + std::to_string(fightTarget_);
        return followHost && !chatStay_ ? "following the host" : "standing";
    }
    bool Alive() const { if (!worldUnit || dead_.count(worldUnit)) return false; const auto it = unitHp_.find(worldUnit); return it == unitHp_.end() || it->second > 0; }
    // Casts the Healing spell (spell items index healSpellSlot) on a target. The first order of a series only switches the hero's stance (checked live: ExecuteCombatOrder
    // drops it); so it is sent again 1.2 s later when the mana has not been spent. The cast costs ~44 mana of 57 (learned from the mana drop: spellCost_).
    void CastHealSpell(uint32_t target) {
        CastOn(static_cast<uint32_t>(healSpellSlot), target);
        spellSlot_ = healSpellSlot; spellOrderAt_ = Now(); spellTarget_ = target; spellManaAtCast_ = Mana(worldUnit); spellResends_ = 1;
    }
    void SpellSteps() {
        if (spellOrderAt_ <= 0) return;
        const int mana = Mana(worldUnit);
        if (mana >= 0 && spellManaAtCast_ - mana >= 8) { spellCost_ = std::max(spellCost_, static_cast<int>(spellManaAtCast_) - mana); spellOrderAt_ = 0; return; } // paid: the cast started
        if (spellResends_ > 0 && Now() - spellOrderAt_ > 1.2) { --spellResends_; CastOn(static_cast<uint32_t>(spellSlot_), spellTarget_); spellOrderAt_ = Now(); holdUntil_ = Now() + 2.5; }
        else if (Now() - spellOrderAt_ > 5) spellOrderAt_ = 0;
    }
    double spellOrderAt_ = 0, spellManaAtCast_ = 0; uint32_t spellTarget_ = 0; int spellResends_ = 0, spellCost_ = 0, spellSlot_ = -1;
    int Health(uint32_t id) const { const auto it = unitHp_.find(id); return it == unitHp_.end() ? -1 : it->second; }
    int Mana(uint32_t id) const { const auto it = unitMana_.find(id); return it == unitMana_.end() ? -1 : it->second; }
    bool IsHero(uint32_t id) const { for (const auto& p : players) if (p.second.unitId == id) return true; return false; }
    // The nearest unit that is not a player's hero (0: none known).
    uint32_t NearestOther(float& dist) const {
        float mx, my, bestScore = 1e9f; uint32_t best = 0; dist = 1e9f;
        if (!Where(worldUnit, mx, my)) return 0;
        for (const auto& kv : unitPos) {
            bool hero = false;
            for (const auto& p : players) if (p.second.unitId == kv.first) hero = true;
            float x, y;
            const auto ig = ignored_.find(kv.first);
            if (hero || dead_.count(kv.first) || (unitHp_.count(kv.first) && unitHp_.at(kv.first) <= 0) || (ig != ignored_.end() && ig->second > Now()) || !Where(kv.first, x, y)) continue;
            if (!(unitEnemies_.count(kv.first) && Hostile(kv.first))) continue; // only known enemies (#67): NPCs, animals and unknown units are left alone
            { float hx, hy; if (HostWhere(hx, hy) && std::hypot(x - hx, y - hy) > (priority == 2 ? 10.0f : leash)) continue; } // guard: only what is near the player; else inside the leash
            const float d = std::hypot(x - mx, y - my);
            // A hit monster calls its friends within 7 units (the game's CallForHelpRadius): a lone one is chosen before one in a pack (each neighbour counts as 5 units of distance).
            int pack = 0;
            for (const auto& o : unitPos) {
                float ox, oy;
                if (o.first == kv.first || dead_.count(o.first) || !unitEnemies_.count(o.first) || !Hostile(o.first) || !Where(o.first, ox, oy)) continue;
                if (std::hypot(ox - x, oy - y) <= 7.0f) ++pack;
            }
            const float score = d + 5.0f * static_cast<float>(pack);
            if (score < bestScore) { bestScore = score; dist = d; best = kv.first; }
        }
        return best;
    }
    static constexpr float kAttackReach = 3.0f; // how close to a unit before ordering the attack (see the fight loop)
    int engageTries_ = 0;
    int healSelfBelow = 35;     // % of its own health (the settings' Heal itself below)
    bool usePotions = true;
    int potionSlot = 0;         // the belt slot (weapon-slot index) of the healing potion
    bool leashed_ = false;
    double holdUntil_ = 0;      // no new orders before this time (a potion is being drunk)
    // The Healing spell's object id from the character's spell list (0: none / no database); the host's heal threshold in % (0: off).
    int healSpellSlot = -1; int healHostBelow = 0;   // the index in the hero's spell items of a spell container holding Healing (-1: none): the spell id of a 0x33 cast order. Verified live: CastOrderSpell and CastSpellMulti run.
    bool drinkSpell_ = false; int spellFails_ = 0, hostHealFails_ = 0, hostHealHp_ = 0; double hostHealAt_ = 0, hostHealCastAt_ = 0, hostHealPause_ = 0;
    bool potionsLeft_ = true; int potionFails_ = 0; double healAt_ = 0, drinkAt_ = 0; int drinkHp_ = 0;
    bool fightInSight = false;  // fighting at all (Engagement not Passive)
    int engagement = 1;         // 0 passive, 1 defensive (the units attacking the host or us, the host's target), 2 aggressive (also anything in sight)
    float sight = 13.0f;        // the character's sight (map units)
    float weaponRange = 0;      // the wielded weapon's range from the database (bows 10-18, crossbows 12-22; 0: a melee weapon)
    bool chatStay_ = false; int chatEngagement_ = -1; // set by the host's chat commands ("bot stay", "bot follow", "bot passive|defensive|aggressive")
    bool followHost = true;     // walk after the host's hero, staying about followDistance from it
    bool useLeader = std::getenv("UM_BOT_NOLEADER") == nullptr; // follow with the server's own SetLeader (the host's true position) instead of the bot's move orders
    float followDistance = 4.0f;
    // The host's hero: the first other player in the quest world (the host is listed first).
    // The host's position, only when it is a real one (walked / seen), never the snapshot of the join: that is the arrival point of every player, and a host that stood
    // elsewhere made the leash pull the bot back to the arrival point.
    bool HostWhere(float& x, float& y) const {
        const uint32_t h = HostUnit();
        const auto it = unitPos.find(h);
        return h && it != unitPos.end() && it->second.real && Where(h, x, y);
    }
    uint32_t HostUnit() const {
        for (const auto& kv : players) if (IsHost(kv.second) && kv.second.unitId != worldUnit && kv.second.state == 0 && kv.second.unitId) return kv.second.unitId;
        return 0;
    }
    std::string profileName;    // the player profile sent when entering (empty: the character's name)
    bool acceptSwaps = true;    // answer a player's swap request (click on our head in the lobby) with the mirrored record
    std::vector<std::vector<uint8_t>> swapReceived; // items received by finished swaps, for the owner of the character file to add (taken with TakeSwapped)
    uint32_t swapMoney = 0; // money received by finished swaps, for the owner of the character file to add (taken with TakeSwapMoney)
    uint32_t TakeSwapMoney() { const uint32_t m = swapMoney; swapMoney = 0; return m; }
    std::vector<std::vector<uint8_t>> TakeSwapped() { auto v = std::move(swapReceived); swapReceived.clear(); return v; }
    std::map<uint16_t, std::vector<uint8_t>> swapItems; // kind-16 objects: the items a partner offers (by id)
    std::map<uint16_t, std::pair<uint16_t, uint16_t>> swapRecords; // kind-15 records seen: id -> (requester slot, partner slot)
    std::vector<std::string> QuestFiles() const { std::vector<std::string> v; for (const auto& kv : quests) v.push_back(kv.second); return v; } // the session's quest list (kind 11): the loaded allod's quests
    bool holdEntry = false;      // wait before entering the quest (the shop visit comes first)
    bool leaveWithHost = true;  // leave the quest zone when the host does
    bool leaveAtExit = true;    // leave the quest zone first when the host stands in a zone exit: the host cannot leave while other players are still in it
    bool sayLeaving = false;    // say it in the chat when it does
    bool autoEnter = true;      // enter the chosen quest when its zone opens
    uint32_t worldUnit = 0;     // our hero's unit in the quest world (0: not in it)

    ~Client() { Close(); }

    // Hands a packet to the client as if the server had sent it (replaying a capture: tests, research).
    void Feed(const uint8_t* b, int n) { Handle(b, n); }

    // Starts: resolves the server, opens a UDP socket, asks for its info.
    bool Connect(const std::string& host, int port) {
        Close();
        error.clear();
        players.clear(); questStates.clear(); // a new session: the player records and the quest states of the previous connection are stale (the bot entered a closed zone, and its entry timeout cut a swap)
#ifdef _WIN32
        static bool wsa = false;
        if (!wsa) { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); wsa = true; }
#endif
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return Fail("cannot resolve " + host);
        std::memcpy(&server_, res->ai_addr, sizeof server_);
        freeaddrinfo(res);
        sock_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock_ == kBad) return Fail("cannot open a UDP socket");
#ifdef _WIN32
        u_long nb = 1;
        ioctlsocket(sock_, FIONBIO, &nb);
#else
        fcntl(sock_, F_SETFL, fcntl(sock_, F_GETFL, 0) | O_NONBLOCK);
#endif
        cookie_ = std::random_device{}();
        state = State::AskingInfo;
        Send({0x03, 0, 0, 0, 0});
        sentAt_ = Now();
        Log("asked " + host + ":" + std::to_string(port) + " for its info");
        return true;
    }

    // Every frame: reads what arrived, goes on with the handshake, retries, times out.
    void Update() {
        if (sock_ == kBad) return;
        uint8_t buf[2048];
        while (true) {
            sockaddr_in from{};
            socklen_t len = sizeof from;
            const int n = static_cast<int>(recvfrom(sock_, reinterpret_cast<char*>(buf), sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len));
            if (n <= 0) break;
            Handle(buf, n);
        }
        // In the session: an update every 20 ms (as the game): the ack bits, our stream part, the JOIN after a change.
        if (state == State::Accepted) { Enter(); EntrySteps(); WatchHost(); WatchExit(); WatchJoin(); WatchEntry(); WatchDeath(); LeaveSteps(); LootSteps(); }
        // The view point (0x40 + f32 x, y in map units), as the game's client sends its camera's about twice a second:
        // the server may send each client what is around it.
        if (state == State::Accepted && worldUnit && Now() - viewAt_ > 0.5) {
            float x, y;
            if (Where(worldUnit, x, y)) {
                std::vector<uint8_t> m{0x40};
                uint32_t u; std::memcpy(&u, &x, 4); Put32(m, u); std::memcpy(&u, &y, 4); Put32(m, u);
                StreamMessage(m);
            }
            viewAt_ = Now();
        }
        int wantPace = pace;
        if (matchPace) { // the bot starts walking (the stance a hero spawns in); the host's own pace is followed when it changes, and a crawl / sneak is not believed while the host RUNS (a standing host's stance is believed: its learned speed is stale)
            if (!paceSeen_) { pace = 2; }
            const uint32_t host = HostUnit();
            const auto hp = unitPace_.find(host);
            if (host && hp != unitPace_.end() && hp->second >= 0 && hp->second <= 3) {
                const auto sp = unitPos.find(host);
                const bool hostMoving = sp != unitPos.end() && Now() - sp->second.at < 1.5 && (sp->second.tx != sp->second.x || sp->second.ty != sp->second.y);
                const bool implausible = hp->second <= 1 && hostMoving && sp->second.speed > 2.5f;
                if (host != paceHost_) { paceHost_ = host; paceFirst_ = true; hostPaceValue_ = -1; } // another unit (the host respawned)
                const bool stale = paceFirst_ && hp->second == 0; // a new unit's field is 0 until its first stance change (a respawned host walked while the field said crawl)
                if (hp->second != hostPaceValue_) {
                    hostPaceValue_ = hp->second;
                    Log("the host's pace value is " + std::to_string(hp->second) + (stale ? " (a new unit's first value: not believed)" : implausible ? " (not believed: it moves at " + std::to_string(sp->second.speed) + " u/s)" : ""));
                    if (!stale) paceFirst_ = false;
                }
                if (!implausible && !stale) { pace = hp->second; paceSeen_ = true; }
            }
            wantPace = catchUp_ ? 3 : pace; // far behind the host (it sprints with a double click, which its pace field does not show): run until near again
        }
        if (state == State::Accepted && worldUnit && wantPace != paceSent_) SetPace(wantPace);
        if (state == State::Accepted && worldUnit && Alive() && battleFor_ != worldUnit) SetBattleButton(1); // once per hero (checked on the rig: a hero whose +0x438 was poked to 0 had it back at 1)
        SpellSteps();
        // Heal itself: drink the belt potion (quick slot potionSlot, CastOn with `slot | 0x80000000` on ourselves) when the health falls below healSelfBelow %.
        // The answer is read from our own health 2.5 s later; two drinks without a rise = no potion left (or none that heals).
        if (state == State::Accepted && worldUnit) { // the health as it changes (research: the effect of a potion over time)
            const int hpNow = Health(worldUnit);
            const int mpNow = Mana(worldUnit);
            if ((hpNow != hpLogged_ && hpNow > 0) || mpNow != mpLogged_) { if (std::getenv("UM_BOT_HPLOG")) Log("health " + std::to_string(hpNow) + " mana " + std::to_string(mpNow)); hpLogged_ = hpNow; mpLogged_ = mpNow; }
        }
        if (state == State::Accepted && worldUnit && (usePotions || healSpellSlot >= 0)) {
            const int hp = Health(worldUnit); const auto mxIt = unitHpMax_.find(worldUnit); const int mx = mxIt == unitHpMax_.end() ? 0 : mxIt->second;
            if (drinkAt_ > 0 && hp > drinkHp_) { // the answer: our health rose (checked live: the potion +6 within 0.2 s)
                Log(std::string(drinkSpell_ ? "the Healing spell" : "the potion") + " healed (" + std::to_string(drinkHp_) + " -> " + std::to_string(hp) + ")");
                if (drinkSpell_) spellFails_ = 0; else potionFails_ = 0;
                drinkAt_ = 0;
            } else if (drinkAt_ > 0 && Now() - drinkAt_ > (drinkSpell_ ? 4.5 : 1.0)) { // the potion works within 0.2 s; a spell has a cast time (~1.6 s, after the stance switch)
                if (drinkSpell_) { if (++spellFails_ >= 4) Log("the Healing spell raised nothing 4 times in a row: not casting it on itself any more"); }
                else { potionsLeft_ = false; healAt_ = 0; Log("the potion raised nothing: the belt is empty, not drinking any more"); }
                drinkAt_ = 0;
            }
            const bool canPotion = usePotions && potionsLeft_, canSpell = healSpellSlot >= 0 && spellFails_ < 4 && Mana(worldUnit) >= spellCost_;
            if (drinkAt_ == 0 && mx > 0 && hp > 0 && hp * 100 < healSelfBelow * mx && Now() - healAt_ > 4 && (canPotion || canSpell)) {
                drinkSpell_ = !canPotion;
                Log("health " + std::to_string(hp) + " / " + std::to_string(mx) + (drinkSpell_ ? ": casting Healing on itself" : ": drinking the potion in quick slot " + std::to_string(potionSlot)));
                if (drinkSpell_) CastHealSpell(worldUnit); else UseQuickSlot(potionSlot, worldUnit);
                healAt_ = Now(); drinkAt_ = Now(); drinkHp_ = hp; holdUntil_ = Now() + 2.5; // no other order meanwhile: a move / attack would cancel the queued cast
            }
        }
        // Heal the host: the belt potion (or the Healing spell) used on it when its health falls below healHostBelow % (and it is near enough); the answer is its health 3 s later.
        if (state == State::Accepted && worldUnit && (healSpellSlot >= 0 || (usePotions && potionsLeft_)) && healHostBelow > 0 && Health(worldUnit) > 0) {
            const uint32_t host = HostUnit();
            const int hp = Health(host); const auto mxIt = unitHpMax_.find(host); const int mx = mxIt == unitHpMax_.end() ? 0 : mxIt->second;
            if (hostHealAt_ > 0 && hp > hostHealHp_) { Log("healed the host (" + std::to_string(hostHealHp_) + " -> " + std::to_string(hp) + ")"); hostHealFails_ = 0; hostHealAt_ = 0; }
            else if (hostHealAt_ > 0 && Now() - hostHealAt_ > 3) { if (++hostHealFails_ >= 3) { Log("three casts on the host raised nothing: pausing 30 s"); hostHealPause_ = Now() + 30; hostHealFails_ = 0; } hostHealAt_ = 0; }
            float hx, hy, mx2, my2;
            if (hostHealAt_ == 0 && host && mx > 0 && hp > 0 && hp * 100 < healHostBelow * mx && Now() > hostHealPause_ && Now() - hostHealCastAt_ > 4 &&
                HostWhere(hx, hy) && Where(worldUnit, mx2, my2) && std::hypot(hx - mx2, hy - my2) < 15) {
                const bool bySpell = healSpellSlot >= 0;
                Log("the host's health " + std::to_string(hp) + " / " + std::to_string(mx) + (bySpell ? ": casting Healing on it" : ": using the potion in quick slot " + std::to_string(potionSlot) + " on it"));
                if (bySpell) CastHealSpell(host); else UseQuickSlot(potionSlot, host); hostHealAt_ = hostHealCastAt_ = Now(); hostHealHp_ = hp; holdUntil_ = Now() + 1.5;
            }
        }
        // Diagnostics for um-bot.log: what the SERVER thinks our hero is doing (an order the bot did not send shows here too), and a state line while fighting.
        if (state == State::Accepted && worldUnit && Now() - diagAt_ > 0.5) {
            diagAt_ = Now();
            const auto md = unitMode_.find(worldUnit); const int mode = md == unitMode_.end() ? 0 : md->second;
            float tx = 0, ty = 0;
            const auto up = unitPos.find(worldUnit);
            if (up != unitPos.end()) { tx = up->second.tx; ty = up->second.ty; }
            if (mode != diagMode_ || (mode == 2 && std::hypot(tx - diagX_, ty - diagY_) > 1.5f)) {
                diagMode_ = mode; diagX_ = tx; diagY_ = ty;
                const auto tg = unitTarget_.find(worldUnit);
                char b[160]; std::snprintf(b, sizeof b, "server order on our hero: %s%s destination (%.1f,%.1f) target %u; ", mode == 3 ? "attack" : mode == 2 ? "move" : "none", mode == 0 ? "" : "", tx, ty, tg == unitTarget_.end() ? 0u : tg->second);
                Log(std::string(b) + Where3());
            }
            bool bitten = false;
            for (const auto& kv : unitTarget_) if (kv.second == worldUnit && !dead_.count(kv.first) && !IsHero(kv.first)) bitten = true;
            if ((mode == 3 || bitten || fightTarget_) && Now() - stateLogAt_ > 3) {
                stateLogAt_ = Now();
                char b[200]; std::snprintf(b, sizeof b, "state: hp %d/%d fightTarget %u bitten %d leashed %d host hp %d; ", Health(worldUnit), unitHpMax_.count(worldUnit) ? unitHpMax_.at(worldUnit) : 0, fightTarget_, bitten ? 1 : 0, leashed_ ? 1 : 0, Health(HostUnit()));
                Log(std::string(b) + Where3());
            }
        }
        // Leash: past `leash` units from the host the fight is dropped and the bot goes back until it is near the host again: by the server's follow (the link is sent
        // again at once, below), the bot's own moves only without it (UM_BOT_NOLEADER). Not during the trip to our body (a task: LootSteps ends it when the host is hurt).
        // Far from the host the hero runs (catchUp_, with the "like the player" pace), whoever walks it.
        if (state == State::Accepted && worldUnit && Alive()) {
            float hx, hy, mx, my;
            if (HostWhere(hx, hy) && Where(worldUnit, mx, my)) {
                const float dh = std::hypot(hx - mx, hy - my);
                if (!leashed_ && dh > leash && Now() >= lootUntil_) { leashed_ = true; fightTarget_ = 0; Log("beyond the leash (" + std::to_string(static_cast<int>(dh)) + " units): back to the host"); }
                else if (leashed_ && dh < followDistance * 2 + 1) { leashed_ = false; Log("back near the host"); }
                if (dh > followDistance * 2 + 4) catchUp_ = true; else if (dh < followDistance + 2) catchUp_ = false;
            }
        }
        // Fight. The game's own logic is the base: a hero that has no order and whose "battle" button is on (unit +0x438 == 1, the default) defends itself against whoever
        // attacks it and keeps its target (AiLogicPlayer::Regroup; checked live 2026-10-21: an idle bot killed the monster that bit it without any order). So while our own
        // update says the hero is attacking (field 10 mode 3) the bot sends no order. On top of that it does what the game does not do for another player's hero: it helps
        // the host (the units attacking it, the host's target), the aggressive engagement also takes any enemy in sight, and the leash and the follow below still apply.
        bool fighting = false;
        uint32_t ownTarget = 0; bool underAttack = false;
        if (state == State::Accepted && worldUnit) {
            // Our hero's attack (field 10 mode 3): a cast shows the same way, so a hero as the target (the Healing spell on the host / on us) is no fight; a melee hero's mode
            // drops to none between swings (rig 2026-11-01: attack / none every 0.5 s), so the server's target of the last 2.5 s still counts (the bot walked off to another monster in a gap).
            const auto ot = unitTarget_.find(worldUnit);
            if (ot != unitTarget_.end() && !dead_.count(ot->second) && !IsHero(ot->second)) { ownTarget = ot->second; lastOwnTarget_ = ownTarget; lastOwnTargetAt_ = Now(); }
            else if (lastOwnTarget_ && Now() - lastOwnTargetAt_ < 2.5 && !dead_.count(lastOwnTarget_) && unitPos.count(lastOwnTarget_)) ownTarget = lastOwnTarget_;
            for (const auto& kv : unitTarget_) if (kv.second == worldUnit && !dead_.count(kv.first) && !IsHero(kv.first)) underAttack = true;
            if (ownTarget && !leashed_) { fightTarget_ = ownTarget; idleFrom_ = 0; }
            else if (idleFrom_ == 0) idleFrom_ = Now();
        }
        // Chase limit: the server keeps a hero on its attack order for as long as the target lives (a wounded monster that flees drags it away from the player). A target
        // that attacks neither the host nor us is dropped when the bot or the target is farther than the chase limit from the host: the bot walks back (the follow below).
        if (ownTarget && !leashed_) {
            const uint32_t host = HostUnit();
            const auto victim = unitTarget_.find(ownTarget);
            const bool threat = victim != unitTarget_.end() && (victim->second == host || victim->second == worldUnit);
            float tx, ty, hx, hy, mx, my;
            if (!threat && host && Where(ownTarget, tx, ty) && HostWhere(hx, hy) && Where(worldUnit, mx, my)) {
                const float limit = std::max(10.0f, followDistance * 3);
                const float dBot = std::hypot(mx - hx, my - hy), dTarget = std::hypot(tx - hx, ty - hy);
                const auto ig = ignored_.find(ownTarget);
                if ((dBot > limit || dTarget > limit) && (ig == ignored_.end() || ig->second < Now())) {
                    char b[160]; std::snprintf(b, sizeof b, "chase limit: dropping unit %u (it attacks neither the host nor us): bot %.1f, target %.1f from the host (limit %.1f)", ownTarget, dBot, dTarget, limit);
                    Log(b);
                    ignored_[ownTarget] = Now() + 15; fightTarget_ = 0; ownTarget = 0; followAt_ = 0; followX_ = -99;
                }
            }
        }
        const bool attacking = ownTarget != 0 && !leashed_;
        if (attacking) fighting = true;
        if (state == State::Accepted && !attacking && (chatEngagement_ >= 0 ? chatEngagement_ > 0 : fightInSight) && worldUnit && Alive() && Now() - fightAt_ > 1 && Now() >= holdUntil_ && Now() >= lootUntil_ && !leashed_) { // (not during the trip to our body: LootSteps ends it when something hurts us)
            fightAt_ = Now();
            float d = 0;
            uint32_t t = (chatEngagement_ >= 0 ? chatEngagement_ : engagement) >= 2 ? NearestOther(d) : 0; // aggressive: anything in sight
            if (!(t && d <= sight)) t = 0;
            { // an aggressive bot does not start on a unit far from the host (the host walks on and the bot would be dragged off: the leash would pull it back mid-fight); what attacks the host or us is chosen below
                float tx, ty, hx, hy;
                if (t && HostWhere(hx, hy) && Where(t, tx, ty) && std::hypot(tx - hx, ty - hy) > std::max(10.0f, followDistance * 3)) t = 0;
            }
            { // first the units attacking the host or us, then the host's own target
                float mx, my, best = 1e9f;
                const uint32_t host = HostUnit();
                if (Where(worldUnit, mx, my))
                    for (const auto& kv : unitTarget_) {
                        float x, y;
                        const bool onUs = kv.second == host || (kv.second == worldUnit && idleFrom_ > 0 && Now() - idleFrom_ > 2.5); // our own attackers: the game's logic answers first
                        const bool hostsTarget = kv.first == host;
                        const uint32_t u = hostsTarget ? kv.second : kv.first;
                        if (!(onUs || hostsTarget) || IsHero(u) || dead_.count(u) || !Where(u, x, y)) continue;
                        const float e = std::hypot(x - mx, y - my) + (hostsTarget ? (priority == 1 ? -5.0f : 5.0f) : 0.0f); // focus: the player's target first
                        if (e < best && e < sight * 3) { best = e; t = u; d = std::hypot(x - mx, y - my); }
                    }
            }
            { // keep the current target while it lives and stays near: switching (or moving) would cancel the attack
                float x, y, mx, my;
                if (fightTarget_ && !dead_.count(fightTarget_) && !IsHero(fightTarget_) && Where(fightTarget_, x, y) && Where(worldUnit, mx, my) &&
                    std::hypot(x - mx, y - my) <= sight * 2) { t = fightTarget_; d = std::hypot(x - mx, y - my); }
            }
            const bool sticky = t && t == fightTarget_;
            if (!sticky && !(t && d <= sight) && Now() - selfHurtAt_ < 6) { // we are hurt: the nearest unit, out of sight too
                t = NearestOther(d);
                if (d > sight * 2) t = 0;
            }
            if (!sticky && !(t && d <= sight * 2) && Now() - hostHurtAt_ < 6) { // the host is hurt: the unit nearest to it, even out of our sight
                float hx, hy, mx, my, best = 25;
                t = 0;
                if (HostWhere(hx, hy) && Where(worldUnit, mx, my))
                    for (const auto& kv : unitPos) {
                        float x, y;
                        const auto ig = ignored_.find(kv.first);
                        if (IsHero(kv.first) || dead_.count(kv.first) || (ig != ignored_.end() && ig->second > Now()) || !Where(kv.first, x, y)) continue;
                        const auto act = unitAction_.find(kv.first);
                        const float e = std::hypot(x - hx, y - hy) - (act != unitAction_.end() && act->second != 0xFE ? 5.0f : 0.0f);
                        if (e < best) { best = e; t = kv.first; d = std::hypot(x - mx, y - my); }
                    }
            }
            if (t) {
                fighting = true;
                if (t != fightTarget_) { fightTarget_ = t; targetSince_ = Now(); engageTries_ = 0; attackedAt_ = 0; Log("attacking unit " + std::to_string(t)); }
                float x, y, mx, my;
                const auto th = unitHp_.find(t);
                if (th != unitHp_.end() && th->second != targetHp_) { targetHp_ = th->second; targetSince_ = Now(); } // it is being hurt: progress
                if (Now() - targetSince_ > 25) { ignored_[t] = Now() + 30; fightTarget_ = 0; fighting = false; Log("no result on unit " + std::to_string(t) + ": leaving it for 30 s"); }
                else if (Where(t, x, y) && Where(worldUnit, mx, my)) {
                    d = std::hypot(x - mx, y - my);
                    // The server refuses an attack order on a unit our hero has not seen (WorldServer::OrderOnTarget 0x5D3C30: AiMemory::IsFriendOrKnown 0x5CB7F0
                    // must find it in the hero's known list): found 2026-10-19 by ordering from 9, 8, 7, 5 units (refused) and ~3 (accepted). So: walk up to
                    // kAttackReach, order the attack, and take "our own update says: attacking this unit" as the answer (unitTarget_, field 10 mode 3).
                    // The order goes out from where we stand (a bow needs no walk: the server brings the hero into its weapon's range, OrderReachDistance); only when it
                    // is refused (the target is not in the hero's known list yet: the seeing range is the sight times the target's visibility, often under 13) does the bot walk closer.
                    // Where to stand: the server only accepts an attack order on a target the hero has SEEN (within its sight, 13-14 units), so the order goes out from just inside the sight;
                    // an archer stays there (min(weapon range, sight) x 0.9: a bow reaches 10-18) and the server walks a melee hero in by itself. Only after a refusal does the bot step closer (never
                    // the old "run up to 3 units": that ran archers into the monsters and woke the pack).
                    const float known = std::min(sight * 0.9f, 13.0f);
                    const float stand = weaponRange > 1.5f ? std::min(weaponRange * 0.9f, known) : known;
                    const bool outOfReach = d > stand + 1.0f;
                    const bool walk = outOfReach || (engageTries_ >= 1 && d > 3.5f); // rig 2026-11-01: refused at 9-11 units every time, then accepted after one step
                    const float stopAt = outOfReach ? stand : std::max(2.5f, d - 3.0f);
                    if (Now() - attackedAt_ > (walk ? 1.2 : 1.5)) {
                        if (engageTries_ >= 8) { ignored_[t] = Now() + 30; fightTarget_ = 0; fighting = false; Log("attack on unit " + std::to_string(t) + " refused " + std::to_string(engageTries_) + " times: leaving it for 30 s"); }
                        else if (walk) { orderWhy_ = outOfReach ? "walk into sight / weapon range of target " + std::to_string(t) : "step closer to target " + std::to_string(t) + " (attack refused)"; MoveTo(x + (mx - x) * stopAt / d, y + (my - y) * stopAt / d); attackedAt_ = Now(); attackedTarget_ = 0; if (!outOfReach) ++engageTries_; }
                        else {
                            Log(std::string("attack ") + std::to_string(t) + " at " + std::to_string(d) + " (try " + std::to_string(engageTries_ + 1) + ")");
                            orderWhy_ = "fight: target " + std::to_string(t); Attack(t);
                            attackedAt_ = Now(); attackedTarget_ = t; ++engageTries_;
                        }
                    }
                }
            } else {
                fightTarget_ = 0;
            }
        }
        if (fightTarget_ && !unitPos.count(fightTarget_)) fightTarget_ = 0;
        if (fightTarget_) fighting = true;
        // Follow: the game's own (0x39 SetLeader, found 2026-10-24: works across players). The server then walks our hero after the host with the host's TRUE position (Brain::TickFollow:
        // it walks when farther than FollowMaxDist 4, stops inside FollowMinDist 2, keeps up with a sprinting host), where the bot's own idea of a standing host is only the join
        // snapshot (the arrival point, never the real place: a host that stood elsewhere when the bot entered left the bot standing, and the host after its respawn too).
        // The link is re-sent for a new host unit (respawn) or a new hero of ours; "bot stay" clears it.
        // 0.1.33: the server's follow is THE follow. TickFollow re-plans every 8 ticks with a path budget of 3 x the distance + 10 (docs/game-exe/unit-ai.md 8.3,
        // pathfinding.md 4.4: a longer way is kept partial and continued), so it does not give up at a long distance; it only stops for a dead or missing leader.
        // The bot's own 0x30 moves drop the link (MoveToNow releases the leader): up to 0.1.32 the leash and the fallback follow sent them toward the bot's (often stale)
        // idea of the host, 348 times in the log of 2026-12-02, and swung between two points of the host's trail for a minute while the host walked away. Now the own
        // moves are only the fight approach (the link comes back when the move ends) and the whole follow when UM_BOT_NOLEADER is set; when the leash pulls, the link
        // is sent again at once (it cancels a running own move). The trip to our body is left alone (LootSteps).
        const bool leaderMode = useLeader && followHost && state == State::Accepted && worldUnit && Alive();
        if (leaderMode) {
            const uint32_t host = HostUnit();
            const auto md = unitMode_.find(worldUnit); const int modeNow = md == unitMode_.end() ? 0 : md->second;
            if (modeNow == 2) ownMoveSeen_ = true;
            const bool ownMove = ownMoveSeen_ ? modeNow == 2 && Now() - leaderLostAt_ < 8 : Now() - leaderLostAt_ < 3; // our own move still runs: until its mode 2 was seen and has ended (it showed 0.1-1.6 s after the order on the rig), at most 8 s; never seen: 3 s
            const bool lootTrip = Now() < lootUntil_;
            // Unstick (rig 2026-12-07, 0.1.34): the server can keep an attack order on a unit that has died (the hero stood next to two bodies for minutes while the
            // host walked 150 units away: "server order on our hero: attack ... target 4650", 4650 a body with hp -0.44). SetLeader does not replace an order, so
            // the server's follow never started. When the server shows our hero attacking a dead / unknown unit, or the leash pulls and the hero has not moved for
            // 3 s, one own move toward the host replaces the order; the link is sent again when that move ends (as after the fight approach).
            {
                float sx, sy;
                if (Where(worldUnit, sx, sy)) {
                    if (std::hypot(sx - stillX_, sy - stillY_) > 0.5f) { stillX_ = sx; stillY_ = sy; stillSince_ = Now(); }
                    const auto st = unitTarget_.find(worldUnit);
                    const uint32_t onWhat = modeNow == 3 && st != unitTarget_.end() ? st->second : 0;
                    // Only a unit known to be dead (a target we have no position for may be a real attacker, rig: unit 1000509), and never our own body: the loot
                    // walk to it shows as an attack on it (rig 2026-12-09: the unstick cancelled the trip to the body).
                    const bool deadTarget = onWhat && onWhat != corpse_.id && !IsHero(onWhat) && (dead_.count(onWhat) || (unitHp_.count(onWhat) && unitHp_.at(onWhat) <= 0));
                    const bool stuck = leashed_ && Now() - stillSince_ > 6; // (6 s: a far hero's walk reports come every ~4 s, and Where stops 1.2 s after the last one)
                    float hx, hy;
                    if (!stuck && !deadTarget) unstickTry_ = 0;
                    if (host && !lootTrip && !chatStay_ && (deadTarget || stuck) && Now() - unstickAt_ > 4 && HostWhere(hx, hy)) {
                        unstickAt_ = Now();
                        // Where to: first toward the host; when that did not get us moving, a place we walked through before (8-20 units back on our own
                        // trail: walkable for sure), then the nearest point of the host's trail, then toward the host again. (Rig 2026-12-07: the hero stood
                        // on a rock ledge above the river after a "step closer" move; every path from there failed, the server's follow too.)
                        // 0.1.35: with the zone's navigation graph, the first and third tries step along the map's way to the host instead (a waypoint
                        // 20-30 units ahead, then a nearer one 8-15 ahead: a move straight "toward the host" from a ledge or a river bend is the path the
                        // server already failed on); the trail kind stays in between, and the blind kinds stay for a zone without a graph or a way.
                        const int kind = deadTarget ? 0 : unstickTry_++ % 3;
                        float gx = hx, gy = hy; const char* what = "toward the host";
                        std::string viaMap;
                        if (stuck && !deadTarget && kind != 1 && nav_.Loaded()) {
                            const nav::Path p = nav_.FindHeroPath(sx, sy, hx, hy);
                            if (p.ok) {
                                const nav::Point w = kind == 0 ? nav::PointAhead(p, 20.0f, 25.0f, 30.0f) : nav::PointAhead(p, 8.0f, 12.0f, 15.0f);
                                gx = w.x; gy = w.y;
                                char v[160]; std::snprintf(v, sizeof v, "along the map's way to the host (%d units, %d cells; the waypoint %.0f units from us)", static_cast<int>(p.length), p.cells, std::hypot(gx - sx, gy - sy));
                                viaMap = v; what = viaMap.c_str();
                            } else {
                                Log("unstick: the navigation graph has no way to the host (" + p.why + "): the plain moves");
                            }
                        }
                        if (!viaMap.empty()) {}
                        else if (kind == 1 && !ownTrail_.empty()) {
                            for (auto it = ownTrail_.rbegin(); it != ownTrail_.rend(); ++it) {
                                const float dd = std::hypot(it->first - sx, it->second - sy);
                                if (dd > 8.0f) { gx = it->first; gy = it->second; what = "back to a place we walked through"; if (dd < 20.0f) break; }
                            }
                        } else if (kind == 2 && !hostTrail_.empty()) {
                            float best = 1e9f;
                            for (const auto& t : hostTrail_) { const float dd = std::hypot(t.first - sx, t.second - sy); if (dd > 3.0f && dd < best) { best = dd; gx = t.first; gy = t.second; what = "to the nearest point of the host's trail"; } }
                        }
                        char b[400]; std::snprintf(b, sizeof b, "unstick: %s; one move %s (%.1f,%.1f) replaces the server's order", deadTarget ? ("the server keeps attacking unit " + std::to_string(onWhat) + ", which is dead or gone").c_str() : "beyond the leash and not moving for 6 s", what, gx, gy);
                        Log(b);
                        if (onWhat) ignored_[onWhat] = Now() + 60;
                        fightTarget_ = 0; lastOwnTarget_ = 0;
                        orderWhy_ = "unstick"; MoveTo(gx, gy);
                    }
                }
            }
            if (chatStay_) { if (leaderOf_) { SetLeader(worldUnit, worldUnit); leaderOf_ = 0; float x, y; if (Where(worldUnit, x, y)) { orderWhy_ = "stay"; MoveTo(x, y); } } }
            else if (host && !lootTrip && (leaderOf_ != host || leaderFor_ != worldUnit) && Now() - leaderAt_ > 1.5 && (!ownMove || (leashed_ && Now() - unstickAt_ > 3.0))) { // (an unstick move is not cancelled at once by the link: 3 s or until it ends)
                if (ownMove) Log("beyond the leash: the server's follow takes over (the running move is cancelled)");
                SetLeader(worldUnit, host); leaderOf_ = host; leaderFor_ = worldUnit; leaderAt_ = Now(); leaderPrevMode_ = modeNow;
            }
            // Where the host is, from the server's follow: while it walks our hero (the link sent after our last own move: SetLeader cancelled that one), the move's
            // destination is the host's place (a standing host) or where a walking one will be in a moment (TickFollow's prediction). Taken when the bot has no fresh
            // position of the host (the join snapshot of a standing player is the zone's arrival point: the host stayed "unknown" for a minute after the entry).
            {
                const auto up = unitPos.find(worldUnit);
                float hx, hy;
                if (leaderOf_ == host && host && leaderAt_ > leaderLostAt_ && Now() - leaderAt_ > 0.5 && modeNow == 2 && !lootTrip && !fightTarget_ && up != unitPos.end() &&
                    Now() - up->second.at < 1.5 && (up->second.tx != up->second.x || up->second.ty != up->second.y) && !(HostWhere(hx, hy) && (unitPos.count(host) && unitPos.at(host).real) && !(SnapshotWelcome(host) && std::hypot(hx - up->second.x, hy - up->second.y) > 35.0f))) { // 0.1.34: only while the host has no real position yet (the arrival-point snapshot): a standing host is where its last walk ended, while the follow's destination is a waypoint of a detour (rig 2026-12-08: 52 units off, the bot fought there)
                    const auto old = unitPos.find(host);
                    const bool wasReal = old != unitPos.end() && old->second.real;
                    const float tx = up->second.tx, ty = up->second.ty;
                    unitPos[host] = Pos{tx, ty, tx, ty, Now(), old != unitPos.end() ? old->second.speed : kWalkSpeed, true};
                    if (!wasReal || Now() - hostFromFollowLogAt_ > 10) { hostFromFollowLogAt_ = Now(); Log("the host's position from the server's follow: (" + std::to_string(tx).substr(0, 5) + "," + std::to_string(ty).substr(0, 5) + ")"); }
                }
            }
            // Where the host is: it walked, so its snapshot is stale. When the server's follow stops our hero (move -> none) next to it, the host is within its FollowMinDist of us.
            float mx, my;
            if (leaderOf_ == host && host && modeNow == 0 && leaderPrevMode_ == 2 && !fighting && !fightTarget_ && !(unitPos.count(host) && unitPos.at(host).real) && Where(worldUnit, mx, my)) {
                const auto old = unitPos.find(host);
                unitPos[host] = Pos{mx, my, mx, my, Now(), old != unitPos.end() ? old->second.speed : kWalkSpeed, true};
                Log("the host stands near us: its position taken as (" + std::to_string(mx).substr(0, 5) + "," + std::to_string(my).substr(0, 5) + ")");
            }
            leaderPrevMode_ = modeNow;
        } else if (!followHost || !useLeader) leaderOf_ = 0;
        if (state == State::Accepted && worldUnit && Now() - trailAt_ > 0.4) { // the host's trail
            trailAt_ = Now();
            float hx, hy;
            if (HostWhere(hx, hy)) {
                if (!hostTrail_.empty() && std::hypot(hx - hostTrail_.back().first, hy - hostTrail_.back().second) > 60.0f) hostTrail_.clear(); // it jumped (another zone, a respawn)
                if (hostTrail_.empty() || std::hypot(hx - hostTrail_.back().first, hy - hostTrail_.back().second) > 1.5f) { hostTrail_.emplace_back(hx, hy); if (hostTrail_.size() > 120) hostTrail_.pop_front(); }
            }
        }
        // The bot's own follow: only without the server's (UM_BOT_NOLEADER), and only toward a fresh position of the host from a known position of ours (never toward a
        // guess: "me (0.0,0.0)" sent the hero straight at the host's estimate, through whatever stood between).
        if (!useLeader && !fighting && (!underAttack || leashed_) && state == State::Accepted && followHost && !chatStay_ && worldUnit && Alive() && Now() - followAt_ > 0.6 && Now() >= holdUntil_ && Now() >= lootUntil_) { // walk to the host when it is away (not while something bites us: the game's logic answers; the leash still pulls back)
            followAt_ = Now();
            float hx, hy, mx, my;
            const bool hostFresh = HostPosition(hx, hy), known = Where(worldUnit, mx, my);
            if (!(hostFresh && known) && Now() - hostUnknownLogAt_ > 5) { hostUnknownLogAt_ = Now(); Log(std::string("follow: ") + (known ? "" : "our position is not known yet; ") + (hostFresh ? "" : "no fresh position of the host (unit " + std::to_string(HostUnit()) + ")") + ": no move"); }
            if (hostFresh && known) {
                const float away = std::hypot(hx - mx, hy - my);
                const auto md = unitMode_.find(worldUnit);
                const bool walking = md != unitMode_.end() && md->second == 2; // the server says our hero is on a move order
                if (away > followDistance + 1.0f) {
                    // to the point followDistance short of the host, on our side of it
                    const float k = known && away > 0 ? followDistance / away : 0.0f;
                    float tx = hx + (mx - hx) * k, ty = hy + (my - hy) * k;
                    // Retrace the host's route instead of cutting across to it (a straight line ran the bot through the monsters the host went around): the point of its trail
                    // about 6 units ahead of the trail point nearest to us, but never nearer to the host than followDistance along the trail.
                    if (known && hostTrail_.size() >= 2) {
                        size_t nearest = 0; float nd = 1e9f;
                        for (size_t i = 0; i < hostTrail_.size(); ++i) { const float dd = std::hypot(hostTrail_[i].first - mx, hostTrail_[i].second - my); if (dd < nd) { nd = dd; nearest = i; } }
                        if (nd < 25.0f) {
                            size_t stopAt = hostTrail_.size() - 1; float back = 0;                                     // followDistance behind the host along the trail
                            while (stopAt > 0 && back < followDistance) { back += std::hypot(hostTrail_[stopAt].first - hostTrail_[stopAt - 1].first, hostTrail_[stopAt].second - hostTrail_[stopAt - 1].second); --stopAt; }
                            size_t ahead = nearest; float fwd = 0;                                                       // 10 units on from the nearest point
                            while (ahead + 1 < hostTrail_.size() && fwd < 10.0f) { fwd += std::hypot(hostTrail_[ahead + 1].first - hostTrail_[ahead].first, hostTrail_[ahead + 1].second - hostTrail_[ahead].second); ++ahead; }
                            const size_t j = std::max(nearest, std::min(ahead, stopAt));
                            tx = hostTrail_[j].first; ty = hostTrail_[j].second;
                        }
                    }
                    // A new order only when the hero stands, or the wanted point moved (a host that stands still no longer leaves the bot standing halfway: the old rule sent
                    // no order until the host had moved 1 unit); the same point that was just refused (a blocked way) is not ordered again within 2 s.
                    const bool samePoint = std::hypot(tx - followX_, ty - followY_) < 2.5f;
                    if ((!walking && !(samePoint && Now() - followOrderAt_ < 2.0)) || (walking && !samePoint)) {
                        followX_ = tx; followY_ = ty; followOrderAt_ = Now();
                        orderWhy_ = "follow the host"; MoveTo(tx, ty);
                    }
                    if (std::getenv("UM_BOT_FIGHT")) Log("follow");
                }
            }
        }
        if (state == State::Accepted && Now() - sentAt_ > (std::getenv("UM_BOT_TXGAP") ? std::atof(std::getenv("UM_BOT_TXGAP")) : 0.02)) {
            uint32_t bits = 0;
            for (int i = 0; i < 32; ++i) if (got_.count(static_cast<uint16_t>(ackSeq_ - i))) bits |= 1u << i;
            std::vector<uint8_t> p{0x00};
            Put16(p, seq_++);
            Put16(p, ackSeq_);
            Put32(p, bits);
            // The reliable objects (the JOIN, our swap record, chat lines) go in the same packet; a packet longer than the game's 228 bytes is not taken by the server (the stall of the first quest entry of a big
            // character: the chunks that carried a JOIN were too long), so the chunk is cut to what is left.
            struct Out { uint8_t kind; uint16_t id; const std::vector<uint8_t>* data; int refs; };
            std::vector<Out> out;
            static const std::vector<uint8_t> none;
            if (joinSends_ > 0 && !join_.empty()) { --joinSends_; out.push_back({5, 1, &join_, 0}); }
            for (ChatOut& c : chatOut_) if (c.sends > 0) { --c.sends; out.push_back({6, c.id, &c.data, 0}); break; } // one chat line per packet (kind 6: the text)
            if (pairSends_ > 0 && !pairOut_.empty()) { --pairSends_; out.push_back({15, 1, &pairOut_, 2}); }
            else if (pairRemoveSends_ > 0) { --pairRemoveSends_; out.push_back({15, 1, &none, 0}); } // flag bit 0 = the object is removed
            size_t objBytes = 2;
            for (const Out& m : out) objBytes += 3 + m.data->size();
            const size_t room = 228 > 14 + objBytes + 8 ? 228 - 14 - objBytes : 8;
            Chunk c;
            if (!resend_.empty() && (out.empty() || resend_.front().bytes.size() <= room)) { c = std::move(resend_.front()); resend_.pop_front(); } // a lost chunk first, at its old offset
            else if (!resend_.empty()) c.offset = txOffset_; // too long next to the objects: this packet carries only the objects
            else {
                const size_t n = std::min<size_t>(std::min<size_t>(std::getenv("UM_BOT_CHUNK") ? static_cast<size_t>(std::atoi(std::getenv("UM_BOT_CHUNK"))) : 204, room), tx_.size());
                c.offset = txOffset_;
                c.bytes.assign(tx_.begin(), tx_.begin() + static_cast<long>(n));
                tx_.erase(tx_.begin(), tx_.begin() + static_cast<long>(n));
                txOffset_ = static_cast<uint16_t>(txOffset_ + n);
            }
            Put16(p, c.offset);
            p.push_back(static_cast<uint8_t>(c.bytes.size()));
            p.insert(p.end(), c.bytes.begin(), c.bytes.end());
            if (!c.bytes.empty()) unacked_[static_cast<uint16_t>(seq_ - 1)] = std::move(c);
            p.push_back(static_cast<uint8_t>(out.size()));
            if (!out.empty()) { // the bit buffer, read bit by bit in the order of the messages: each message's flag bit (1 = it has a payload), then one bit per object ref inside its payload
                // (1 = the ref is an id in the RECEIVER's namespace, e.g. a player record the server created; 0 = the sender's own object)
                unsigned bits = 0; int nb = 0;
                for (const Out& m : out) { if (!m.data->empty()) bits |= 1u << nb; ++nb; for (int r = 0; r < m.refs; ++r) bits |= 1u << nb++; }
                p.push_back(static_cast<uint8_t>(bits & 0xFF)); // (at most 8 bits are ever used here)
            }
            for (const Out& m : out) { p.push_back(m.kind); Put16(p, m.id); p.insert(p.end(), m.data->begin(), m.data->end()); }
            Send(p);
            sentAt_ = Now();
        }
        const double waited = Now() - sentAt_;
        if ((state == State::AskingInfo || state == State::LoggingIn) && waited > 3.0) {
            if (++retries_ > 3) { Fail("no answer from the server"); return; }
            if (state == State::AskingInfo) Send({0x03, 0, 0, 0, 0});
            else SendLogin();
            sentAt_ = Now();
        }
    }

    void Disconnect() {
        if (sock_ != kBad && state == State::Accepted) {
            std::vector<uint8_t> p{0x01};
            Put32(p, clientId);
            Send(p);
            Log("disconnected");
        }
        Close();
        state = State::Idle;
    }
    void SendRaw(const std::vector<uint8_t>& m) { StreamMessage(m); } // research
    void LootBody(uint32_t body) { Loot(body); }       // research: the loot order on a body
    // Says a line in the session's chat (kind 6, a new object per line; the server prints it as "Name: text"). Sent a few times, as the lobby objects are.
    void Say(const std::string& text) {
        if (text.empty()) return;
        ChatOut c{chatId_++, std::vector<uint8_t>(text.begin(), text.end()), 2};
        c.data.push_back(0);
        chatOut_.push_back(std::move(c));
        while (chatOut_.size() > 40) chatOut_.pop_front();
    }
    void SetMpRaw(const std::vector<uint8_t>& raw) { mpRaw_ = raw; } // the character's content changed (items from a swap): what the next quest entry uploads
    // Leaves the world for good (the host left, or we are asked to): the leave message 0x04 + u32 0 makes the server move what we carried into the party and answer with
    // the party (0x83: the final save, taken by the owner of the file); the connection is closed 2 s later and `reconnect` is set: the lobby is entered again with a
    // fresh handshake (a JOIN 3 after the leave message gets no snapshot: checked live 2026-10-20).
    void LeaveWorld() {
        if (state != State::Accepted || !worldUnit || leavingAt_ > 0) return;
        Log("leaving the world (the final save), then reconnecting");
        std::vector<uint8_t> leave{0x04}; Put32(leave, 0); StreamMessage(leave);
        leavingAt_ = Now();
    }
    bool reconnect = false;     // set after LeaveWorld: the owner connects again
    void LeaveSteps() {
        if (leavingAt_ > 0 && Now() - leavingAt_ > 2) { leavingAt_ = 0; Disconnect(); worldUnit = 0; reconnect = true; }
    }
    void GoToLobby() { LeaveZone(); }   // leave the quest zone, stay in the session
    // Stream message 0x06 (server OnMsg_ChangeMapByName 0x670E00): a map name and an entry dword; the hero goes to that map (research: how a real client leaves a quest).
    void ChangeMapByName(const std::string& map, uint32_t entry = 0) {
        std::vector<uint8_t> m{0x06};
        m.insert(m.end(), map.begin(), map.end()); m.push_back(0);
        Put32(m, entry);
        StreamMessage(m);
    }
    void ChangeMapById(uint32_t id) { std::vector<uint8_t> m{0x03}; Put32(m, id); StreamMessage(m); } // stream message 0x03 (OnMsg_ChangeMapById 0x670C20)

private:
#ifdef _WIN32
    static constexpr SOCKET kBad = INVALID_SOCKET;
    SOCKET sock_ = INVALID_SOCKET;
#else
    static constexpr int kBad = -1;
    int sock_ = -1;
#endif
    sockaddr_in server_{};
    uint32_t cookie_ = 0;
    double sentAt_ = 0;
    int retries_ = 0;

    static double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    uint16_t seq_ = 1, ackSeq_ = 0;
    int updates_ = 0;
    std::string name_, unit_;
    uint32_t heroId_ = 0;
    std::vector<uint8_t> mpRaw_;
    std::vector<uint8_t> join_;
    // Swap (trade) requests: the lobby's kind-15 record {18 bytes, ref requester (kind 1 + slot id), ref partner}: a player clicking another player's head creates one (checked live
    // 2026-10-20: the server forwards it to the partner with the chat line "Player X is offering you a swap"); answering with the mirrored record (requester = us, partner = them) pairs them.
    std::vector<uint8_t> pairOut_; int pairSends_ = 0, pairRemoveSends_ = 0;
    struct ChatOut { uint16_t id; std::vector<uint8_t> data; int sends; };
    std::deque<ChatOut> chatOut_; uint16_t chatId_ = 100;
    std::vector<uint16_t> peerOffer_; uint16_t peerOfferId_ = 0; uint32_t peerMoney_ = 0;
    uint16_t MySlot() const { uint16_t slot = 0; for (const auto& kv : players) if (kv.second.name == name_) slot = kv.first; return slot; } // the newest record with our name (an older ghost of the same name may exist)
    std::string worldQuest_;
    int pktDumped_ = 0;
    int hpLogged_ = -1, mpLogged_ = -1;
    double leavingAt_ = 0;
    double hostGoneAt_ = 0, joinWatchAt_ = 0; int joinRetries_ = 0;
    int joinSends_ = 0;                        // the JOIN goes 4 times after each change
    std::set<uint16_t> got_;                   // the server's packets received (the ack bits)
    // The update's stream part (_cpr/claude-re/net/README.md): out = our messages, in = the server's
    // Outgoing: tx_ holds the bytes not cut into a chunk yet (txOffset_ = the stream offset of tx_[0]); a chunk goes in
    // one update and is kept in unacked_ by that update's sequence until the server's ack bits cover it; an update
    // more than 32 behind the server's last ack without its bit was lost: its chunk is queued again (resend_), as the
    // game resends its own (the server waits for the missing offset otherwise: nothing after it is read).
    struct Chunk { uint16_t offset; std::vector<uint8_t> bytes; };
    std::vector<uint8_t> tx_; uint16_t txOffset_ = 0;
    std::map<uint16_t, Chunk> unacked_;
    std::deque<Chunk> resend_;
    // Incoming: rx_ holds the stream from rxBase_ on (the parsed prefix is dropped), rxParsed_ counts from rx_[0].
    std::map<uint16_t, std::vector<uint8_t>> rxChunks_; std::vector<uint8_t> rx_; size_t rxParsed_ = 0; uint32_t rxBase_ = 0;
    enum class Phase { Lobby, Loading, Entering, InWorld } phase_ = Phase::Lobby;
    double phaseAt_ = 0, viewAt_ = 0;
    bool heroJoined_ = false;
    int dumped_ = 0;
    double followAt_ = 0, fightAt_ = 0, attackedAt_ = 0;
    double lootUntil_ = 0;      // a trip to the body is under way until then: no leash, no follow (unless something attacks us)
    int paceSent_ = -1; int hostPaceValue_ = -1; bool paceSeen_ = false;
    uint32_t fightTarget_ = 0;
    double diagAt_ = 0, stateLogAt_ = 0; int diagMode_ = -1; float diagX_ = 0, diagY_ = 0;
    double targetSince_ = 0, idleSince_ = 0, selfHurtAt_ = -99, idleFrom_ = 0; // idleFrom_: since when our hero attacks nothing (0: it does)
    uint32_t attackedTarget_ = 0, lastOwnTarget_ = 0; double lastOwnTargetAt_ = 0;
    int targetHp_ = 0;
    std::map<uint32_t, double> ignored_; // targets left alone until then
    float stillX_ = -99, stillY_ = -99; double stillSince_ = 0, unstickAt_ = 0; // unstick: where our hero last moved, and when the last unstick move was sent
    float followX_ = -99, followY_ = -99; double followOrderAt_ = 0, hostUnknownLogAt_ = 0, hostFromFollowLogAt_ = 0, leaderAt_ = 0; uint32_t leaderOf_ = 0, leaderFor_ = 0; int leaderPrevMode_ = 0; double leaderLostAt_ = -99; bool ownMoveSeen_ = true; uint32_t battleFor_ = 0; uint32_t paceHost_ = 0; bool paceFirst_ = true; bool catchUp_ = false; // the last follow destination, when it was ordered; run to catch up with the host
    void AnswerSwap(uint16_t a, uint16_t b) { // the mirrored record (what clicking their head does): the same refs, swapped (the server pairs records whose refs are swapped)
        pairOut_.assign(13, 0); Put32(pairOut_, 1);
        const bool same = std::getenv("UM_BOT_SWAPSAME") != nullptr; // research: answer with the refs in the same order
        const uint16_t first = same ? a : b, second = same ? b : a;
        for (uint16_t slot : {first, second}) { pairOut_.push_back(1); Put16(pairOut_, slot); }
        pairSends_ = 4;
    }
    void SetJoin(uint32_t st, uint32_t hero) {
        join_.assign(name_.begin(), name_.end()); join_.push_back(0);
        join_.insert(join_.end(), unit_.begin(), unit_.end()); join_.push_back(0);
        Put32(join_, st); join_.push_back(0); Put32(join_, hero);
        joinSends_ = 4;
    }
    // A stream message: u32 4 + compressed length, u32 length, the data (literal-only compression).
    void StreamMessage(const std::vector<uint8_t>& data) {
        const std::vector<uint8_t> packed = std::getenv("UM_BOT_NOLZ") ? mp::Pack(data, 0, 0) : mp::PackLz(data, 0, 0); // real compression: a big character no longer expands to over 4 KB
        const std::vector<uint8_t> bits(packed.begin() + 17, packed.end());
        Put32(tx_, static_cast<uint32_t>(4 + bits.size())); Put32(tx_, static_cast<uint32_t>(data.size()));
        tx_.insert(tx_.end(), bits.begin(), bits.end());
    }
    // The server's compression window carries over from one stream message to the next.
    uint8_t win[1024] = {}; unsigned pos = 0;
    std::vector<uint8_t> Unpack(const std::vector<uint8_t>& d, size_t at, uint32_t size) {
        mp::BitReader b{d, at};
        std::vector<uint8_t> out;
        while (out.size() < size && !b.bad) {
            if (!b.Bits(1)) { const uint8_t c = b.Byte(); out.push_back(c); win[pos] = c; pos = (pos + 1) & 0x3FF; }
            else {
                const int len = mp::MatchLength(b), off = mp::MatchOffset(b);
                for (int i = 0; i < len && out.size() < size; ++i) { const uint8_t c = win[(pos - off - 1) & 0x3FF]; out.push_back(c); win[pos] = c; pos = (pos + 1) & 0x3FF; }
            }
        }
        return out;
    }
    // Entering the chosen quest like a real client: JOIN 3, the upload (08 + the .mp content with the quest as its
    // zone + 00 + the 136-byte identity block: version 100, the game's default name and password), then the server's
    // snapshot (our new hero id), "09" (ready: the server spawns the hero), JOIN 0 with that id.
    void Enter() {
        if (phase_ == Phase::Lobby && !heroJoined_ && joinSends_ == 0) { heroJoined_ = true; SetJoin(1, heroId_); return; }
        if (phase_ == Phase::Lobby && autoEnter && joined && !holdEntry && !ExitWaiting() && ZoneOpen() && !mpRaw_.empty()) {
            phase_ = Phase::Loading; phaseAt_ = Now(); worldSince_ = Now(); SetJoin(3, heroId_);
            if (worldQuest_ != chosenQuest) ClearWorld(); // another quest = another world
            worldQuest_ = chosenQuest;
            Log("the zone of " + chosenQuest + " is open: entering it");
        } else if (phase_ == Phase::Loading && Now() - phaseAt_ > (std::getenv("UM_BOT_ENTRYDELAY") ? std::atof(std::getenv("UM_BOT_ENTRYDELAY")) : 0.5)) {
            // A re-entry after the server closed our world link: the upload creates a new CPlayerServer (CTcpNetDriver::SyncPeers, JOIN state 3) whose compressor starts
            // with an empty window, so ours starts again too (the old link's last messages came more than a second ago).
            if (freshLink_) { std::memset(win, 0, sizeof win); pos = 0; freshLink_ = false; }
            StreamMessage(Upload()); // ONCE per world link: OnMsg00_Identity (the upload's tail) is taken only in link state 0; on a live link it returns 0 and the server drops the link
            phase_ = Phase::Entering; phaseAt_ = Now(); uploadAt_ = Now(); zoneStateAt_ = 0; entryBigAt_ = 0; entryGuess_ = 0;
            exits_.clear(); exitSince_ = 0; exitArmed_ = false; // the zone state of this entry brings them
        }
    }
    // The end of an entry, as the game's client does it (LoadZone done): 09 READY once the zone state came (server link state 4), then JOIN 0 with the hero's world id.
    // The hero: the 0x80 party's id when it came after our upload, else the snapshot guess. A zone state the bot does not recognise (no .mpr / .mob names) is waited
    // for 4 s after the first big message, then the entry goes on anyway (as before 0.1.33).
    double zoneStateAt_ = 0, entryBigAt_ = 0; uint32_t entryGuess_ = 0;
public:
    static bool ZoneStateIn(const std::vector<uint8_t>& m) { // ".mpr\0" followed within 70 bytes by ".mob\0" (any case): the zone and map names of a zone state
        auto at = [&](size_t k, const char* t) { for (int i = 0; i < 5; ++i) if (std::tolower(m[k + static_cast<size_t>(i)]) != t[i]) return false; return true; };
        for (size_t k = 0; k + 5 <= m.size(); ++k) {
            if (!at(k, ".mpr\0")) continue;
            for (size_t j = k + 5; j + 5 <= m.size() && j < k + 75; ++j) if (at(j, ".mob\0")) return true;
        }
        return false;
    }
    // The map's name in a zone state ("<zone>.mpr\0<map>.mob\0": the .mob right after the .mpr's zero), "" when none; also for a zone without exits
    // (ParseExits takes only a state that lists some).
    static std::string ZoneMapName(const std::vector<uint8_t>& m) {
        auto at = [&](size_t k, const char* t) { for (int i = 0; i < 5; ++i) if (std::tolower(m[k + static_cast<size_t>(i)]) != t[i]) return false; return true; };
        for (size_t k = 0; k + 5 <= m.size(); ++k) {
            if (!at(k, ".mpr\0")) continue;
            for (size_t j = k + 5; j + 5 <= m.size() && j < k + 75; ++j) {
                if (m[j] < 0x20 || m[j] > 0x7E) break;
                if (at(j, ".mob\0")) return std::string(reinterpret_cast<const char*>(m.data()) + k + 5, j + 4 - (k + 5));
            }
        }
        return "";
    }
private:
    void EntrySteps() {
        if (phase_ != Phase::Entering || worldUnit) return;
        const bool zoneIn = zoneStateAt_ >= uploadAt_ && zoneStateAt_ > 0;
        if (!zoneIn && !(entryBigAt_ > 0 && Now() - entryBigAt_ > 4)) return;
        bool other = false; for (const auto& kv : players) if (kv.second.name != name_ && kv.second.unitId == partyHero_) other = true;
        const bool fromParty = partyHero_ && partyHeroAt_ >= uploadAt_ && !other;
        const uint32_t mine = fromParty ? partyHero_ : entryGuess_;
        if (!mine) return;
        lastWorldUnit_ = 0; partyOutAt_ = 0; corpse_.tries = 0; corpse_.at = 0; corpse_.arrivedAt = 0; // a new hero: the body gets its tries again
        worldUnit = mine; phase_ = Phase::InWorld; heroGuessed_ = !fromParty;
        dead_.erase(mine); unitHp_.erase(mine); // a respawned hero is created as a copy of the body: its first record may still carry the body flag
        StreamMessage({0x09});
        SetJoin(0, mine); // the world unit: the host links the party portrait to it (the .mp's id dims it)
        Log("in the quest world: our hero is unit " + std::to_string(mine) + (fromParty ? " (from the party the server answered our upload with)" : " (guessed from the snapshot: no party came)") +
            (zoneIn ? "" : "; no zone state recognised, 09 sent anyway"));
        worldSince_ = Now();
    }
    // After a death the game's client enters again (capture 2026-10-04): JOIN 3, the upload (08 + the .mp + the
    // identity), "09" ready, JOIN 0 with the character's id. The new unit is already known (our kind-1 record).
    std::vector<uint8_t> Upload() const { // 08 + the .mp content (the quest as its zone) + 00 + the 136-byte identity
        std::vector<uint8_t> up{0x08};
        up.insert(up.end(), chosenQuest.begin(), chosenQuest.end()); up.push_back(0);
        const std::vector<uint8_t>& raw = mpRaw_;
        const size_t zoneEnd = static_cast<size_t>(std::find(raw.begin(), raw.end(), 0) - raw.begin()) + 1;
        up.insert(up.end(), raw.begin() + static_cast<long>(std::min(zoneEnd, raw.size())), raw.end());
        up.push_back(0);
        uint8_t block[136] = {};
        const uint32_t version = 100;
        std::memcpy(block, &version, 4);
        // The player's profile: its own name (the character's, without the clan tag), not the copied "Tango".
        const std::string profile = profileName.empty() ? name_.substr(0, name_.find(" | ")) : profileName;
        std::memcpy(block + 4, profile.data(), std::min<size_t>(profile.size(), 63));
        std::memcpy(block + 68, "Very top secret", 15); // the game's default password
        up.insert(up.end(), block, block + 136);
        return up;
    }
    // Leaves the quest zone but stays in the session (the lobby): JOIN state 1 with the character's id, as a real client does when it goes back (the notes: the
    // players must leave the zone before the host can). The next quest is entered again by Enter() when its zone is open and autoEnter is set.
    void LeaveZone() {
        if (phase_ != Phase::InWorld && phase_ != Phase::Entering) return;
        Log("leaving the quest zone (back to the lobby)");
        phase_ = Phase::Lobby; worldUnit = 0; heroJoined_ = true;
        fightTarget_ = 0; lastOwnTarget_ = 0; leashed_ = false; catchUp_ = false; leaderOf_ = leaderFor_ = 0; leaderPrevMode_ = 0; battleFor_ = 0; paceSent_ = -1; hostGoneAt_ = 0; // the world state stays: re-entering the same quest resends no creations (the host's world is the same); a new quest clears it in Enter()
        SetJoin(1, heroId_);
    }
    std::deque<std::pair<float, float>> hostTrail_; double trailAt_ = 0; // where the host walked (a point every 1.5 units): the bot retraces it instead of cutting across to the host
    void ClearWorld() {
        hostTrail_.clear();
        unitPos.clear(); unitInfo_.clear(); unitFields_.clear(); dead_.clear(); unitTarget_.clear(); unitAction_.clear();
        unitHp_.clear(); unitMana_.clear(); unitHpMax_.clear(); unitManaMax_.clear(); unitSide_.clear(); unitEnemies_.clear(); unitPace_.clear();
        nav_.Clear(); navFor_.clear(); // another quest: its zone state brings its map (a state the bot does not recognise must not leave the old map in use)
    }
    // The zone exits (from the snapshot) and the host standing in one: the host cannot leave the zone while other players are still in it, so the bot leaves first,
    // as soon as the host has stayed 2.5 s in an exit it came into from outside (an exit may cover the arrival point: the host must have been seen outside first).
    std::vector<zone::Exit> exits_;
public:
    // The zone's navigation graph (0.1.35, PENDING #174): the map the zone state names, read from the mod's maps folder, else the game's. One zone at a time
    // (an 88 x 112-cell zone is 1.5 MB); kept across the re-entries into the same map (a death, a reconnect). Only an aid: the server's follow stays the follow.
    gamefiles::Files files_; bool filesSet_ = false; nav::Graph nav_; std::string navFor_;
    void SetGameFiles(const gamefiles::Files& f) {
        if (filesSet_ && f.modDir == files_.modDir && f.gameDir == files_.gameDir) return;
        filesSet_ = true;
        files_ = f; nav_.Clear(); navFor_.clear();
        Log("game files: " + (f.Any() ? f.Describe() : std::string("no mod or game folder found (set GAME_DIR / MOD_DIR): no map features")));
    }
    void LoadZoneGraph(const std::string& mapName) {
        if (mapName.empty() || gamefiles::Lower(mapName) == navFor_) return;
        navFor_ = gamefiles::Lower(mapName); nav_.Clear();
        if (!files_.Any()) return;
        const std::string rel = mapName.find_first_of("/\\") == std::string::npos ? "maps/" + mapName : mapName; // the zone state names the file alone ("zone13-LMP.mob")
        std::vector<uint8_t> bytes; std::string where, err;
        if (!files_.Read(rel, bytes, &where)) { Log("navigation graph: " + rel + " is in neither the mod nor the game folder: no map features in this zone"); return; }
        if (!nav_.Load(std::move(bytes), err)) { Log("navigation graph: " + where + " not used: " + err); nav_.Clear(); return; }
        nav_.name = mapName; nav_.file = where;
        char b[200]; std::snprintf(b, sizeof b, ": %d x %d cells of 4 units, %d walkable for a hero (layer %d) in %d connected parts", nav_.w, nav_.h, nav_.WalkableCells(nav::kHeroLayer), nav::kHeroLayer, nav_.Components(nav::kHeroLayer));
        Log("navigation graph of " + mapName + " read from " + where + b);
    }
private:
    double exitSince_ = 0; bool exitArmed_ = false;
    double exitWait_ = 0; // we left because the host stands in an exit: the zone is not entered again until the host has left it (its quest state closes), or after 60 s
    bool ExitWaiting() {
        if (!exitWait_) return false;
        if (Now() - exitWait_ > 60) { exitWait_ = 0; Log("the host is still in the zone after 60 s: entering it again"); return false; }
        if (joined && Now() - exitWait_ > 8 && !ZoneOpen()) { exitWait_ = 0; Log("the host left the zone: waiting for the next one"); return false; } // (the first seconds: the lobby state may not be in yet)
        return true;
    }
    bool HostPosition(float& x, float& y) const {
        for (const auto& kv : players) {
            if (!IsHost(kv.second) || kv.second.name == name_ || !kv.second.unitId || kv.second.state != 0) continue;
            const auto it = unitPos.find(kv.second.unitId);
            if (it == unitPos.end() || !it->second.real) return false; // the join snapshot is the arrival point, not where the host is
            float wx, wy; Where(kv.second.unitId, wx, wy);
            const bool arrived = std::hypot(wx - it->second.tx, wy - it->second.ty) < 0.5f; // a host that stopped sends no more updates: it is where its last walk ended
            if (!arrived && Now() - it->second.at > 3) return false;
            x = wx; y = wy;
            return true;
        }
        return false;
    }
    const zone::Exit* ExitAt(float x, float y) const {
        for (const zone::Exit& e : exits_) if (e.name != "none" && zone::Contains(e, x, y)) return &e;
        return nullptr;
    }
    void WatchExit() {
        if (phase_ != Phase::InWorld || !leaveAtExit || exits_.empty() || leavingAt_ > 0 || !worldUnit) { exitSince_ = 0; return; }
        if (Now() - worldSince_ < 20) { exitSince_ = 0; return; }
        float x, y;
        if (!HostPosition(x, y)) { exitSince_ = 0; return; }
        const zone::Exit* e = ExitAt(x, y);
        if (!e) { exitArmed_ = true; exitSince_ = 0; return; }
        if (!exitArmed_) return;
        if (exitSince_ == 0) exitSince_ = Now();
        else if (Now() - exitSince_ > 2.5) {
            Log("the host stands in the exit \"" + e->name + "\": leaving the zone first (the host cannot leave while we are in it)");
            if (sayLeaving) Say("leaving the zone first, the exit is yours");
            exitArmed_ = false; exitSince_ = 0; exitWait_ = Now();
            LeaveWorld();
        }
    }
    // The host left the quest zone (no other player is in it for a while): follow it back to the lobby.
    void WatchHost() {
        if (phase_ != Phase::InWorld || !leaveWithHost) { hostGoneAt_ = 0; return; }
        bool hostIn = false;
        for (const auto& kv : players) if (IsHost(kv.second) && kv.second.unitId != worldUnit && kv.second.name != name_ && kv.second.state == 0 && kv.second.unitId) hostIn = true;
        if (hostIn) { hostGoneAt_ = 0; return; }
        if (hostGoneAt_ == 0) hostGoneAt_ = Now();
        else if (Now() - hostGoneAt_ > 3) { Log("the host left the zone: leaving it too"); LeaveWorld(); }
    }
    // Join race: the server did not list us (another client left just before, or the first packets were lost): ask again, then give up.
    // Our body: where our hero died and which unit it was (looted for what the death took: players lose their inventory and some money to the body, recoverable by looting it).
    struct Corpse { uint32_t id = 0; float x = 0, y = 0; int tries = 0; double at = 0, since = 0, arrivedAt = 0; };
    Corpse corpse_;
    void MarkDead(uint32_t id) {
        if (id == worldUnit && !corpse_.id) { float x = 0, y = 0; if (Where(id, x, y)) { corpse_.id = id; corpse_.x = x; corpse_.y = y; corpse_.tries = 0; corpse_.at = 0; corpse_.since = 0; Log("our body lies at " + std::to_string(static_cast<int>(x)) + " " + std::to_string(static_cast<int>(y))); } }
        dead_.insert(id); unitPos.erase(id);
    }
    // Loots a body: the interaction order 0x36: u32 1 unit, the unit, u32 0, u32 0x18a95 (the loot interaction), u32 -1, the body's unit id. The server walks the unit to the body and moves
    // everything into our party at once (CUnitServer::ExecuteInteraction 0x54F000 -> CWorldServer::LootUnit), then the body is removed.
    void Loot(uint32_t body) {
        if (!worldUnit) return;
        std::vector<uint8_t> m{0x36};
        const int fmt = std::getenv("UM_BOT_LOOTFMT") ? std::atoi(std::getenv("UM_BOT_LOOTFMT")) : 0; // research: the order of the four fields after the unit list
        Put32(m, 1); Put32(m, worldUnit);
        if (fmt == 1) { Put32(m, 0); Put32(m, body); Put32(m, 0xFFFFFFFFu); Put32(m, 0x18A95); }
        else if (fmt == 2) { Put32(m, 0x18A95); Put32(m, body); Put32(m, 0xFFFFFFFFu); Put32(m, 0); }
        else { Put32(m, 0); Put32(m, 0x18A95); Put32(m, 0xFFFFFFFFu); Put32(m, body); }
        StreamMessage(m);
    }
    // After the next entry: when the body is within 70 units of the host the bot goes to loot it, up to three tries 25 s apart.
    // The trip is a task (0.1.33): while it runs (lootUntil_) the leash, the follow (own moves and the server's SetLeader) and new fights leave the hero alone, because any
    // of them replaces the interaction order. It ends when the body is gone (0x42 / 0x43: "our body is gone: looted"), when the hero stood at the body for 4 s without it
    // opening, at its timeout (the way at a run, x 2, + 10 s, at most 90 s), or at once when the host is hurt or something hurts us (the game's own defence and the
    // follow take over; the trip is tried again later). It does not start while the host is in danger.
    bool HostInDanger() const { return Now() - hostHurtAt_ < 4; }
    void EndLootTrip(const std::string& why, double retryIn) {
        Log("trip to our body ended: " + why);
        lootUntil_ = holdUntil_ = 0; corpse_.arrivedAt = 0; corpse_.at = Now() - 25 + retryIn;
    }
    void LootSteps() {
        if (!corpse_.id || !worldUnit || !Alive() || phase_ != Phase::InWorld || worldUnit == corpse_.id || respawnWaitFrom_ > 0 || partyOutAt_ > 0) { lootUntil_ = 0; return; } // (not while the respawned hero is awaited)
        if (Now() < lootUntil_) { // under way
            if (HostInDanger()) { EndLootTrip("the host is hurt: back to it (again in 25 s)", 25); return; }
            if (Now() - selfHurtAt_ < 2) { EndLootTrip("hurt on the way: the game's own defence answers (again in 25 s)", 25); return; }
            float mx, my; const auto md = unitMode_.find(worldUnit);
            const bool standing = md == unitMode_.end() || md->second != 2;
            if (Where(worldUnit, mx, my) && std::hypot(mx - corpse_.x, my - corpse_.y) < 3.0f && standing) {
                if (!corpse_.arrivedAt) corpse_.arrivedAt = Now();
                else if (Now() - corpse_.arrivedAt > 4) EndLootTrip("at the body for 4 s, it did not open (try " + std::to_string(corpse_.tries) + " of 3)", 10);
            } else corpse_.arrivedAt = 0;
            return;
        }
        if (lootUntil_ > 0) EndLootTrip("timeout (try " + std::to_string(corpse_.tries) + " of 3)", 10);
        if (Now() - corpse_.at < 25) return;
        float hx, hy;
        if (!HostWhere(hx, hy) || std::hypot(hx - corpse_.x, hy - corpse_.y) > 70) return; // the body is not far from the host (it walks there by itself: the server paths the order)
        if (!corpse_.since) corpse_.since = Now();
        if (Now() - corpse_.since > 300) { Log("our body could not be looted in 5 minutes: giving up"); corpse_.id = 0; return; }
        if (HostInDanger()) { corpse_.at = Now() - 20; return; } // not while the host is hurt: look again in 5 s
        for (const auto& kv : unitPos) { // monsters at the body killed us once: wait until none is known near it (the hero would walk into them)
            if (kv.first == worldUnit || dead_.count(kv.first) || IsHero(kv.first) || !unitEnemies_.count(kv.first) || !Hostile(kv.first)) continue;
            float x, y; if (Where(kv.first, x, y) && std::hypot(x - corpse_.x, y - corpse_.y) < 20) { corpse_.at = Now() - 20; return; } // look again in 5 s
        }
        // Our own place first: a hero the server has just respawned stands at the zone's arrival point, and until its first report the bot does not know it
        // (rig 2026-12-09: "30 units away" from a stale place, really ~300: the 25 s trip timed out after a third of the way).
        float mx = 0, my = 0;
        if (!Where(worldUnit, mx, my) || !unitPos.at(worldUnit).real) { corpse_.at = Now() - 22; return; } // look again in 3 s
        const float trip = std::hypot(mx - corpse_.x, my - corpse_.y);
        // 0.1.35: the zone's navigation graph (the one the server paths on) says whether the body can be reached at all (a body in deep water or on a ledge
        // cut off from where the respawned hero stands: the trip would run into its timeout three times) and how long the way really is.
        float way = 0;
        if (nav_.Loaded()) {
            const nav::Path p = nav_.FindHeroPath(mx, my, corpse_.x, corpse_.y);
            if (!p.ok) { Log("our body is not reachable (navigation graph: " + p.why + "): not looted"); corpse_.id = 0; return; }
            way = p.length;
        }
        if (++corpse_.tries > 3) { Log("our body could not be looted: giving up"); corpse_.id = 0; return; }
        corpse_.at = Now(); corpse_.arrivedAt = 0; fightTarget_ = 0; leashed_ = false;
        // The time allowed: the way at a walking pace (3 u/s) and a margin; at most 3 minutes. Without a graph the straight distance x 1.5 (the server may path
        // around rivers and cliffs); with one its way x 1.25 (the server's tile path is not exactly the graph's).
        const float budget = way > 0 ? way / 3.0f * 1.25f + 15.0f : trip / 3.0f * 1.5f + 15.0f;
        holdUntil_ = lootUntil_ = Now() + std::min(180.0f, budget); // the server walks the hero to the body (its own pathing): nothing of ours may replace the order meanwhile
        Log("looting our body (" + std::to_string(corpse_.id) + "), " + std::to_string(static_cast<int>(trip)) + " units away" +
            (way > 0 ? ", " + std::to_string(static_cast<int>(way)) + " by the map's way" : std::string()) + " (try " + std::to_string(corpse_.tries) + " of 3, at most " +
            std::to_string(static_cast<int>(lootUntil_ - Now())) + " s)");
        Loot(corpse_.id);
    }
    // Death and respawn (0.1.33, from the server's handlers in docs/game-exe/world-client-players.md 3-4). After a death the server runs CPlayerServer::ChangeMap
    // (the zone script; 0.85 s after the death in the user's log of 2026-12-02): CPlayerServer::Respawn (money and experience penalty, the healed copy of the hero, 0x80),
    // then, in a session, World::PlayerOut (our final party 0x83), link state 3 and 0x08 {map, entry}: the server releases our world link on its next tick. The game's
    // client then enters again on the same lobby connection: JOIN 3, ONE upload (08 + the party + 00 identity) which opens a new link (CTcpNetDriver::SyncPeers),
    // the zone state, 09, JOIN 0. The upload's hero gets the next free world id, read from the 0x80 party of the answer (EntrySteps).
    // Up to 0.1.32 the bot uploaded twice ("entering once more") and sent 09 on a link that had no zone state yet: OnMsg00_Identity (link state 0 only) and OnMsg09_Ready
    // (state 4 only) return 0 otherwise, which drops the link; the hero then stood outside the player's party (yellow on the host's minimap, no control) and the next
    // entry took a body's id from the snapshot (stuck "hp -1" until the reconnect, log of 2026-12-02 lines 844-975).
    // A death the server leaves alone (no 0x83 in 6 s): the bot closes the link itself (client 0x01 -> CPlayerServer::Disconnect: PlayerOut, 0x80, state 3) and enters
    // the same way. Three re-entries within 90 s, or still dead after `deadGrace` s: leave and reconnect (a fresh connection always gave a living hero).
    double deadGrace = 45, deadAt_ = 0; bool respawnTried_ = false; uint32_t lastWorldUnit_ = 0;
    double respawnWaitFrom_ = 0, adoptedAt_ = -99; uint32_t respawnOld_ = 0, respawnSeen_ = 0; std::map<uint32_t, int> respawnHits_; // waiting for the hero the server respawned by itself (see WatchDeath)
    std::deque<double> reentries_;
    void BeginReentry(bool closeLink) {
        while (!reentries_.empty() && Now() - reentries_.front() > 90) reentries_.pop_front();
        if (reentries_.size() >= 3) { Log("three re-entries within 90 s: leaving and connecting again"); LeaveWorld(); return; }
        if (!ZoneOpen()) { Log("the quest's zone is closed: back to the lobby"); LeaveZone(); return; }
        reentries_.push_back(Now());
        if (closeLink) StreamMessage({0x01}); // the client's Disconnect on the world link (not the lobby's): the server answers 0x83 / 0x80 / 01 and releases the link
        const uint32_t old = worldUnit; lastWorldUnit_ = old;
        worldUnit = 0; phase_ = Phase::Loading; phaseAt_ = Now() + (closeLink ? 1.5 : 1.0); worldSince_ = Now(); freshLink_ = true; // the upload goes 1.5-2 s from now: the old link is gone by then
        fightTarget_ = 0; lastOwnTarget_ = 0; attackedTarget_ = 0; leashed_ = false; catchUp_ = false; leaderOf_ = leaderFor_ = 0; leaderPrevMode_ = 0; battleFor_ = 0; paceSent_ = -1;
        lootUntil_ = holdUntil_ = 0; deadAt_ = 0; heroGuessed_ = false;
        const int mode = std::getenv("UM_BOT_RESPJOIN") ? std::atoi(std::getenv("UM_BOT_RESPJOIN")) : 1; // research: which hero id the JOIN carries: 0 = none, 1 = the old hero's unit
        SetJoin(3, mode == 1 ? old : heroId_);
    }
    void WatchDeath() {
        if (phase_ != Phase::InWorld || !worldUnit || leavingAt_ > 0) { deadAt_ = 0; return; }
        const auto hp = unitHp_.find(worldUnit);
        const bool dead = dead_.count(worldUnit) || (hp != unitHp_.end() && hp->second <= 0);
        // Our final party (0x83) came while we stayed. Rig 2026-12-08 (stream dump, re-entry off): after a death the SERVER respawns the hero by itself on the same
        // link: 0B {old id, 0xFF} (113.6 s), the final party 0x83 (114.7 s), then a new world snapshot 0x43 that holds the new hero (old id + 1 000 000: 1000000019 ->
        // 1001000019, 115.4 s) and a steady stream of its updates. The bot's re-entry upload on that live link (0.1.33) made the server drop the link and the new hero
        // with it: the bot then ordered a unit that no longer existed (the user's "it does not take control of its character after the respawn"; the host's minimap
        // showed no living hero of ours). So the new hero is ADOPTED: 09 and JOIN 0 with its id, no upload. Only when no new hero of ours shows up within 4 s
        // does the old re-entry run. The body stays ours (same connection): LootSteps can recover it.
        // The adopted hero must be ours and alive: within 8 s a report must show it with health > 0. Otherwise (rig 2026-12-09: a ghost of an earlier test
        // session took the id old + 1 000 000, the bot "adopted" that one's dead copy and stood with hp -1) the normal re-entry runs.
        if (adoptedAt_ > 0 && Now() - adoptedAt_ > 1 && Now() - adoptedAt_ < 8.5) {
            const auto ah = unitHp_.find(worldUnit); const auto ap = unitPos.find(worldUnit);
            const bool bad = (ah != unitHp_.end() && ah->second <= 0) || dead_.count(worldUnit);
            const bool silent = Now() - adoptedAt_ > 8 && (ap == unitPos.end() || ap->second.at < adoptedAt_);
            if (bad || silent) {
                Log(std::string("the adopted hero ") + std::to_string(worldUnit) + (bad ? " is dead" : " never reported") + ": not ours, leaving the world and connecting again");
                adoptedAt_ = -99; if (!std::getenv("UM_BOT_NORESPAWN")) LeaveWorld();
                return;
            }
        }
        if (partyOutAt_ > 0 && respawnWaitFrom_ == 0 && Now() - adoptedAt_ < 3) { // the same respawn sends its party twice (rig 2026-12-09: 0.3 s after the adoption): not a new removal
            partyOutAt_ = 0; Log("the respawn's second party message: ignored (our hero stays unit " + std::to_string(worldUnit) + ")"); return;
        }
        if (partyOutAt_ > 0 && respawnWaitFrom_ == 0) {
            const bool alive = !dead && hp != unitHp_.end() && hp->second > 0;
            if (!alive && !dead) MarkDead(worldUnit); // no health update showed the death: the final party is the only sign
            Log(std::string("the server took our hero out of the world (its final party came, ") + (alive ? "the hero alive" : "after its death") + "): waiting for the server's respawned hero");
            respawnWaitFrom_ = Now(); respawnOld_ = worldUnit; // (respawnSeen_ may already hold the id from the snapshot that carried the party)
        }
        if (respawnWaitFrom_ > 0) {
            uint32_t fresh = respawnSeen_; // the unit whose update stream started (ReadStream): the position table can hold stray decodes in the id range
            if (fresh) {
                respawnWaitFrom_ = 0; partyOutAt_ = 0; respawnSeen_ = 0; respawnHits_.clear();
                if (!dead_.count(respawnOld_)) MarkDead(respawnOld_); // a respawn means the old hero died: its body (where it fell) is recorded for the loot trip
                worldUnit = fresh; dead_.erase(fresh); unitHp_.erase(fresh); deadAt_ = 0; respawnTried_ = false;
                fightTarget_ = 0; lastOwnTarget_ = 0; attackedTarget_ = 0; leashed_ = false; catchUp_ = false; leaderOf_ = leaderFor_ = 0; leaderPrevMode_ = 0; battleFor_ = 0; paceSent_ = -1;
                lootUntil_ = holdUntil_ = 0; ownTrail_.clear(); unstickTry_ = 0; corpse_.tries = 0; corpse_.at = 0; corpse_.arrivedAt = 0;
                // No 09 here: the server put the hero in the world itself (PlayerIn); an 09 now is out of turn and the server dropped our link without a word (rig
                // 2026-12-09: no update of the new hero came after it, while the dump run that sent nothing kept getting them). JOIN 0 is the lobby record: the host links our portrait to the hero.
                SetJoin(0, fresh); adoptedAt_ = Now();
                Log("the server respawned our hero as unit " + std::to_string(fresh) + ": taken over (JOIN 0, no 09, no new upload)");
                return;
            }
            if (Now() - respawnWaitFrom_ > 12) {
                respawnWaitFrom_ = 0; partyOutAt_ = 0;
                respawnSeen_ = 0; respawnHits_.clear(); Log("no respawned hero of ours within 12 s: leaving the world and connecting again (an upload on this live link loses the hero)");
                if (!std::getenv("UM_BOT_NORESPAWN")) LeaveWorld();
            }
            return;
        }
        if (!dead) { deadAt_ = 0; return; }
        if (deadAt_ == 0) { deadAt_ = Now(); respawnTried_ = false; Log("our hero is dead"); }
        else if (!respawnTried_ && Now() - deadAt_ > 6 && !std::getenv("UM_BOT_NORESPAWN")) { respawnTried_ = true; Log("dead for 6 s and the server keeps our world link: closing it (0x01), then entering again on this connection"); BeginReentry(true); }
        else if (Now() - deadAt_ > deadGrace) { deadAt_ = 0; Log("still dead after " + std::to_string(static_cast<int>(deadGrace)) + " s: entering the world anew"); LeaveWorld(); }
    }
    // Entering the quest took too long (a ghost of an earlier session of the same name in the host's world: the snapshot never came): log out and connect again.
    void WatchEntry() {
        if ((phase_ != Phase::Loading && phase_ != Phase::Entering) || worldUnit) return;
        if (Now() - phaseAt_ > (std::getenv("UM_BOT_ENTRYWAIT") ? std::atof(std::getenv("UM_BOT_ENTRYWAIT")) : 15.0)) { Log("entering the quest took more than 15 s: connecting again"); Disconnect(); reconnect = true; }
    }
    void WatchJoin() {
        if (joined || state != State::Accepted) { joinWatchAt_ = 0; return; }
        if (joinWatchAt_ == 0) { joinWatchAt_ = Now(); return; }
        if (Now() - joinWatchAt_ > 6) {
            joinWatchAt_ = Now();
            if (++joinRetries_ > 3) { Fail("the server never listed us (join race): reconnect"); return; }
            Log("not listed yet: sending the JOIN again (" + std::to_string(joinRetries_) + ")");
            heroJoined_ = false; SetJoin(1, 0xFFFFFFFFu);
        }
    }

    // The server's stream: its first big message is the world snapshot, holding our hero's new unit id.
    void ReadStream() {
        while (rxParsed_ + 8 <= rx_.size()) {
            uint32_t clen, ulen;
            std::memcpy(&clen, rx_.data() + rxParsed_, 4); std::memcpy(&ulen, rx_.data() + rxParsed_ + 4, 4);
            if (rxParsed_ + 4 + clen > rx_.size()) { if (std::getenv("UM_BOT_RXLOG")) std::fprintf(stderr, "wait: parsed %zu clen %u ulen %u have %zu\n", rxParsed_, clen, ulen, rx_.size()); return; }
            const std::vector<uint8_t> m = ulen ? Unpack(rx_, rxParsed_ + 8, ulen) : std::vector<uint8_t>();
            if (!m.empty()) ReadUnits(m);
            // While waiting for the hero the server respawned (WatchDeath): the new hero is the unit whose UPDATES (0x41, its id right after the opcode) start to
            // come, with an id in old + 250 000 .. old + 3 000 000 that is no other player's. Rig 2026-12-09: scanning the 0x43 snapshot for any dword in that range
            // picked stray data twice (1002253888, 1001979904) and once missed the real id; the update stream (41 53 0c aa 3b = 1001000019, dozens a second) never lies.
            // Three updates make it ours. (The final party is read from the message that starts the respawn, so partyOutAt_ counts as waiting too.)
            // The update can also come wrapped: 0x42 + 4 bytes + the 0x41 update (dump 2026-12-08: 42 20 13 00 00 41 53 0c aa 3b at the respawn); a second respawn
            // in one session was missed (rig 2026-12-09, run 20) when only the bare 0x41 counted.
            const size_t updAt = !m.empty() && m[0] == 0x41 ? 1 : (m.size() >= 10 && m[0] == 0x42 && m[5] == 0x41 ? 6 : 0);
            if ((respawnWaitFrom_ > 0 || partyOutAt_ > 0) && worldUnit && updAt && m.size() >= updAt + 4) {
                const uint32_t old = respawnWaitFrom_ > 0 ? respawnOld_ : worldUnit;
                uint32_t v; std::memcpy(&v, &m[updAt], 4);
                if (v >= old + 250000u && v <= old + 3000000u) {
                    bool other = false; for (const auto& pl : players) if (pl.second.name != name_ && pl.second.unitId == v) other = true;
                    if (!other && ++respawnHits_[v] >= 3 && (respawnSeen_ == 0 || respawnHits_[v] > respawnHits_[respawnSeen_])) respawnSeen_ = v;
                }
            }
            if (const char* dir = std::getenv("UM_BOT_DUMP"); dir && ulen) { // research: every stream message, decompressed
                char path[512]; std::snprintf(path, sizeof path, "%s/%05d-%.3f.bin", dir, dumped_++, Now());
                if (FILE* f = std::fopen(path, "wb")) { std::fwrite(m.data(), 1, m.size(), f); std::fclose(f); }
            }
            if (ulen > 64 && phase_ == Phase::Entering) {
                const std::vector<uint8_t>& snap = m;
                {   // the zone's exits (where a hero may leave it): from the zone state in this message
                    std::vector<zone::Exit> found; std::string zoneN, mapN;
                    if (zone::ParseExits(snap, found, &zoneN, &mapN)) {
                        exits_ = found; exitSince_ = 0; exitArmed_ = false;
                        std::string list;
                        for (const zone::Exit& e : exits_) if (e.name != "none") list += (list.empty() ? "" : ", ") + e.name + " (" + std::to_string(static_cast<int>(e.x0)) + "," + std::to_string(static_cast<int>(e.y0)) + ")-(" + std::to_string(static_cast<int>(e.x1)) + "," + std::to_string(static_cast<int>(e.y1)) + ")";
                        Log("zone " + zoneN + " / map " + mapN + ": " + std::to_string(exits_.size()) + " exit record(s)" + (list.empty() ? "" : ": " + list));
                    }
                }
                // The zone state itself (SendZoneState: "<zone>.mpr\0<map>.mob\0" near its start): CWorldServer::ReplicateToPlayer puts the link into state 4 with it, the only
                // state in which the server takes our 09 (OnMsg09_Ready returns 0 otherwise: the link is dropped). A big message without it (the identity's 00 + 0x80 party
                // alone: the re-entries of 2026-12-02 had no zone line) is not the snapshot.
                if (ZoneStateIn(snap)) { zoneStateAt_ = Now(); LoadZoneGraph(ZoneMapName(snap)); } // the zone's navigation graph (a few ms: once per map)
                // Our hero: the id of the 0x80 party the server answered our upload with (OnMsg08_HeroUpload gives the hero the next free world id; the .mp the bot saves
                // holds the same id). Only when no party came: the old guess from the snapshot's ids (not another player's, not a body, not the hero we had).
                uint32_t guess = 0;
                for (size_t k = 0; k + 4 <= snap.size(); ++k) {
                    uint32_t v; std::memcpy(&v, snap.data() + k, 4);
                    bool other = false;
                    for (const auto& kv : players) if (kv.second.name != name_ && kv.second.unitId == v) other = true;
                    if (IsPlayerId(v) && !other && v != lastWorldUnit_ && !dead_.count(v)) { const bool baseNew = v < 1001000000u, baseMine = guess && guess < 1001000000u; if (!guess || (baseNew && !baseMine) || (baseNew == baseMine && v > guess)) guess = v; }
                }
                if (guess) entryGuess_ = guess;
                if (!entryBigAt_) entryBigAt_ = Now();
                EntrySteps();
            }
            rxParsed_ += 4 + clen;
        }
        if (rxParsed_ > 65536) { // the parsed bytes are not needed again: drop them (rxBase_ keeps the stream offsets right)
            rx_.erase(rx_.begin(), rx_.begin() + static_cast<long>(rxParsed_));
            rxBase_ += static_cast<uint32_t>(rxParsed_);
            rxParsed_ = 0;
        }
    }
    // A player's hero id: 1 000 000 013 and up; a respawned hero gets the old id + 1 000 000 (WorldServer::Respawn), so a range, not 0x3B9ACAxx only.
    static bool IsPlayerId(uint32_t v) { return v >= 1000000000u && v < 1000000000u + 0x00800000u && (v % 1000000u) < 4096u; } // 1e9 + 13 + k * 1e6 (floats and other values inside the range are rare)
    static void Put16(std::vector<uint8_t>& p, uint16_t v) { p.push_back(static_cast<uint8_t>(v)); p.push_back(static_cast<uint8_t>(v >> 8)); }
    static void Put32(std::vector<uint8_t>& p, uint32_t v) { for (int i = 0; i < 4; ++i) p.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    static uint32_t Get32(const uint8_t* b) { uint32_t v; std::memcpy(&v, b, 4); return v; }
    void Log(const std::string& s) { BotLogLine(s); log.push_back(s); if (log.size() > 2000) log.erase(log.begin(), log.begin() + 500); }
    bool Fail(const std::string& why) { error = why; state = State::Failed; Log("failed: " + why); Close(); return false; }
    void Send(const std::vector<uint8_t>& p) {
        sendto(sock_, reinterpret_cast<const char*>(p.data()), static_cast<int>(p.size()), 0, reinterpret_cast<const sockaddr*>(&server_), sizeof server_);
    }
    void SendLogin() {
        std::vector<uint8_t> p{0x04};
        Put32(p, info.key);
        Put32(p, cookie_);
        Put32(p, 12500); // as the game sends it (its bandwidth?); 0 makes the server treat the link differently
        p.resize(33, 0);
        Send(p);
    }
    void Close() {
        if (sock_ == kBad) return;
#ifdef _WIN32
        closesocket(sock_);
#else
        close(sock_);
#endif
        sock_ = kBad;
    }
    std::set<std::string> seenMessages_; // reliable messages come again until acknowledged: each handled once

    // The reliable messages of a server update: u8 n, then per message (a flag byte before every 8, LSB first:
    // 1 = with its payload, 0 = the object removed) u8 kind, u16 id, the payload. Kinds holding object references
    // (4, 12, 13, 15, 16, 17) also use flag bits: reading stops there (the rest of the packet is not read).
    void ReadMessages(const uint8_t* b, int n) {
        if (n < 12) return;
        int o = 11;
        const int unreliable = b[o++];
        o += unreliable;
        if (o >= n) return;
        const int count = b[o++];
        uint8_t flags = 0; int bitsLeft = 0;
        // The bit buffer: a byte is read from the stream whenever a bit is needed and none is left; each message takes a flag bit (1 = a payload follows), and each object ref
        // inside a payload one more bit (so the next message's flag bit is not simply bit i).
        auto nextBit = [&]() { if (bitsLeft == 0) { flags = o < n ? b[o++] : 0; bitsLeft = 8; } const bool v = flags & 1; flags >>= 1; --bitsLeft; return v; };
        for (int i = 0; i < count && o < n; ++i) {
            const bool payload = nextBit();
            if (o + 3 > n) return;
            const int kind = b[o];
            uint16_t id;
            std::memcpy(&id, b + o + 1, 2);
            const int start = o;
            o += 3;
            auto str = [&]() { std::string v; while (o < n && b[o]) v += static_cast<char>(b[o++]); ++o; return v; };
            auto u32 = [&]() { uint32_t v = 0; if (o + 4 <= n) std::memcpy(&v, b + o, 4); o += 4; return v; };
            auto u16 = [&]() { uint16_t v = 0; if (o + 2 <= n) std::memcpy(&v, b + o, 2); o += 2; return v; };
            std::string text;
            if (!payload) { // removed
                if (kind == 1) players.erase(id);
                else if (kind == 8) questStates.erase(id);
                else if (kind == 11) quests.erase(id);
                else if (kind == 9) chosenQuest.clear();
                continue;
            }
            switch (kind) {
            case 1: {
                Player p; p.name = str(); p.unit = str(); p.state = u32(); p.flag = o < n ? b[o] : 0; o += 1; p.unitId = u32(); p.tail = u32(); players[id] = p;
                // Our own record's unit id is only the echo of OUR JOIN (LobbyServer::OnJoinUpdate copies the join's hero id into it): never a sign of a respawn. Up to 0.1.32
                // a stale echo switched worldUnit and started a second entry on the live link (JOIN 3 + upload + 09), which the server answers by dropping the link.
                if (p.name == name_ && worldUnit && p.state == 0 && IsPlayerId(p.unitId) && p.unitId != worldUnit && phase_ == Phase::InWorld && Now() - worldSince_ > 10)
                    Log("our lobby record says unit " + std::to_string(p.unitId) + " (our hero is " + std::to_string(worldUnit) + "): an old echo of our JOIN, ignored");
                break;
            }
            case 15: { // a swap record: u32 count + that many member refs (kind 16 = an offered item), u32 +0x18, u8 +0x1c (confirmed), u32 +0x20 (the partner's nonce we saw), u32 +0x24 (this record's nonce), then two refs
                if (o + 4 > n) return;
                const uint32_t members = Get32(b + o);
                if (members > 32 || o + 4 + 3 * static_cast<size_t>(members) + 13 + 6 > static_cast<size_t>(n)) { Log("swap record: " + std::to_string(members) + " member refs do not fit"); return; }
                for (uint32_t k = 0; k < members + 2; ++k) nextBit(); // the refs' bits
                std::vector<uint16_t> offered;
                for (uint32_t k = 0; k < members; ++k) { uint16_t rid; std::memcpy(&rid, b + o + 4 + 3 * k + 1, 2); offered.push_back(rid); }
                const size_t q = o + 4 + 3 * members;
                const uint32_t peerMoney = Get32(b + q); // +0x18: the money the partner offers (the exchange screen's "amount you are offered")
                const uint8_t peerConfirmed = b[q + 4]; const uint32_t peerSaw = Get32(b + q + 5), peerNonce = Get32(b + q + 9);
                uint16_t who[2] = {0, 0};
                for (int r = 0; r < 2; ++r) std::memcpy(&who[r], b + q + 13 + 3 * r + 1, 2);
                o = q + 19;
                swapRecords[id] = {who[0], who[1]};
                const uint16_t me = MySlot();
                if (me && (who[0] == me) != (who[1] == me)) { // a record naming us and one other player: their request / update
                    const uint16_t other = who[0] == me ? who[1] : who[0];
                    const bool fresh = pairOut_.empty();
                    if (fresh) Log("swap offered by player slot " + std::to_string(other) + (acceptSwaps ? ": accepting" : ""));
                    peerOffer_ = offered; peerOfferId_ = id; if (peerMoney != peerMoney_) { peerMoney_ = peerMoney; Log("the partner offers money: " + std::to_string(peerMoney)); }
                    if (acceptSwaps) {
                        if (fresh) AnswerSwap(who[0], who[1]);
                        // the handshake: once the partner's record is seen, confirm it: byte +0x1c = 1 and +0x20 = the partner's nonce; the server pairs when both sides did so crosswise
                        if (!pairOut_.empty() && (pairOut_[8] == 0 || Get32(pairOut_.data() + 9) != peerNonce)) {
                            pairOut_[8] = 1; std::memcpy(pairOut_.data() + 9, &peerNonce, 4); pairSends_ = 4;
                            Log("confirming the swap (partner nonce " + std::to_string(peerNonce) + ", it confirmed " + std::to_string(peerConfirmed) + ", saw " + std::to_string(peerSaw) + ", offering " + std::to_string(members) + " items)");
                        }
                    }
                } else Log("swap record " + std::to_string(who[0]) + " / " + std::to_string(who[1]) + " (we are slot " + std::to_string(me) + ")");
                break;
            }
            case 16: { // an offered item: u16 length + the item (u32 id -1, u32 kind, u16 a, u16 b, 4 bytes, the detail's tail): checked live 2026-10-20 with a stack of loot
                const uint16_t len = u16();
                if (o + static_cast<int>(len) > n) return;
                swapItems[id] = std::vector<uint8_t>(b + o, b + o + len); o += len;
                Log("swap item " + std::to_string(id) + ": " + std::to_string(len) + " bytes");
                break;
            }
            case 17: { // the pair the server made of two swap records: ref, ref, u8 confirmed (+0x1c), u32, u32 (checked live 2026-10-20)
                nextBit(); nextBit();
                o += 6; // the two refs (kind 15 + slot)
                const uint8_t confirmed = o < n ? b[o] : 0; o += 1; const uint32_t a = u32(), c = u32();
                Log("swap pair " + std::to_string(id) + ": confirmed " + std::to_string(confirmed) + " (" + std::to_string(a) + ", " + std::to_string(c) + ")");
                if (confirmed && !pairOut_.empty()) { // both sides agreed: the items offered to us are ours (the clients apply the swap themselves: the server only pairs them)
                    for (uint16_t rid : peerOffer_) { const auto it = swapItems.find(rid); if (it != swapItems.end()) swapReceived.push_back(it->second); }
                    swapMoney += peerMoney_;
                    Log("swap done: received " + std::to_string(swapReceived.size()) + " items and " + std::to_string(peerMoney_) + " money");
                    peerMoney_ = 0;
                    peerOffer_.clear(); pairOut_.clear(); pairSends_ = 0; pairRemoveSends_ = 4; // our record is withdrawn (removed on the server): the swap is over
                }
                break;
            }
            case 2: { u32(); text = str(); break; }           // a system line ("Quest accepted: ...")
            case 3: { // a printed pair; "<address>:<port>" + the quest: the session's quest (when kind 9 was missed)
                const std::string a = str(), q = str();
                text = a + " " + q;
                if (chosenQuest.empty() && a.find(':') != std::string::npos && a.find('.') != std::string::npos && !q.empty()) chosenQuest = q;
                break;
            }
            case 5: { str(); str(); u32(); o += 1; u32(); break; }
            case 6: case 9: text = str(); if (kind == 9) chosenQuest = text; break;
            case 7: { u32(); text = str(); break; }
            case 8: questStates[id] = str(); break;
            case 10: { str(); u32(); u32(); break; }          // a quest variable
            case 11: { u16(); u32(); quests[id] = str(); break; }
            case 4: break; // no payload
            case 14: { u32(); u32(); text = str(); break; }
            default:
                { std::string h; char x[4]; for (int k = 0; k < n; ++k) { std::snprintf(x, 4, "%02X ", b[k]); h += x; }
                  Log("server message kind " + std::to_string(kind) + ": not read (the rest skipped): " + h); }
                return;
            }
            const std::string key(reinterpret_cast<const char*>(b + start), static_cast<size_t>(std::min(o, n) - start));
            if (seenMessages_.size() > 4000) seenMessages_.clear(); // a long session: forget the old ones (a repeat is only logged twice)
            if (!seenMessages_.insert(key).second) continue;
            if (kind == 2 || kind == 3 || kind == 6) { Log("server: " + text); if (kind == 2) ChatCommand(text); }
            else if (kind == 9) Log("the host chose the quest " + text);
            else if (kind == 8 && questStates[id] == chosenQuest + "_2") Log("the zone of " + chosenQuest + " is open: the host is in it");
            else if (kind == 1) Log("player " + players[id].name + ": state " + std::to_string(players[id].state));
        }
    }

    void Handle(const uint8_t* b, int n) {
        if (const char* dir = std::getenv("UM_BOT_PKT")) { // research: every received UDP packet as a file
            char path[512]; std::snprintf(path, sizeof path, "%s/%05d.bin", dir, pktDumped_++);
            if (FILE* f = std::fopen(path, "wb")) { std::fwrite(b, 1, static_cast<size_t>(n), f); std::fclose(f); }
        }
        switch (b[0]) {
        case 0x05: // info
            if (n < 9 || state != State::AskingInfo) return;
            info.key = Get32(b + 5);
            {
                int e = 9;
                while (e < n && b[e]) ++e;
                info.host.assign(reinterpret_cast<const char*>(b + 9), static_cast<size_t>(e - 9));
                info.details.assign(b + std::min(e + 1, n), b + n);
            }
            Log("server \"" + info.host + "\" answered; logging in");
            state = State::LoggingIn;
            retries_ = 0;
            SendLogin();
            sentAt_ = Now();
            break;
        case 0x06: // accepted
            if (n < 5) return;
            clientId = Get32(b + 1);
            state = State::Accepted;
            Log("accepted (the server echoed our cookie)");
            break;
        case 0x07: // rejected
            state = State::Rejected;
            error = "rejected by the server (reason " + std::to_string(n >= 6 ? b[5] : -1) + ")";
            Log(error);
            Close();
            break;
        case 0x00: // the server's update: acknowledged in the next keep-alive (its content is not decoded yet)
            if (n >= 9) { // what the server acknowledged of ours: u16 ack, u32 bits (bit i = ack - 1 - i)
                uint16_t ack; uint32_t bits; std::memcpy(&ack, b + 3, 2); std::memcpy(&bits, b + 5, 4);
                for (auto it = unacked_.begin(); it != unacked_.end();) {
                    const uint16_t back = static_cast<uint16_t>(ack - it->first);
                    const bool acked = back == 0 || (back >= 1 && back <= 32 && (bits & (1u << (back - 1))));
                    if (acked) it = unacked_.erase(it);
                    else if (back > 32 && back < 0x8000) { // too old for the window and never acked: lost
                        if (std::getenv("UM_BOT_RXLOG")) std::fprintf(stderr, "resend chunk at %u (%zu bytes) of update %u\n", it->second.offset, it->second.bytes.size(), it->first);
                        resend_.push_back(std::move(it->second)); it = unacked_.erase(it);
                    } else ++it;
                }
            }
            if (n >= 3) {
                uint16_t sq; std::memcpy(&sq, b + 1, 2);
                if (got_.empty() || static_cast<uint16_t>(sq - ackSeq_) < 0x8000) ackSeq_ = sq;
                got_.insert(sq);
                for (auto it = got_.begin(); it != got_.end();) // keep the last 32 (the ack bits), across the wrap
                    if (static_cast<uint16_t>(ackSeq_ - *it) >= 32 && static_cast<uint16_t>(*it - ackSeq_) >= 0x8000) it = got_.erase(it); else ++it;
            }
            if (n >= 12 && b[11]) { // the server's stream part
                uint16_t at; std::memcpy(&at, b + 9, 2);
                rxChunks_.emplace(at, std::vector<uint8_t>(b + 12, b + 12 + std::min<int>(b[11], n - 12)));
                if (std::getenv("UM_BOT_RXLOG")) std::fprintf(stderr, "%.2f rx seq %u at %u len %u have %zu parsed %zu: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n", Now(), *reinterpret_cast<const uint16_t*>(b + 1), at, b[11], rx_.size(), rxParsed_, b[12], b[13], b[14], b[15], b[16], b[17], b[18], b[19], b[20], b[21], b[22]);
                // Chunks are resent and can overlap what we have: take the part past our end, drop the old ones.
                for (bool grew = true; grew;) {
                    grew = false;
                    for (auto it = rxChunks_.begin(); it != rxChunks_.end();) {
                        const uint16_t have = static_cast<uint16_t>(static_cast<uint16_t>(rxBase_ + rx_.size()) - it->first);
                        if (have < 0x8000 && have < it->second.size()) {
                            rx_.insert(rx_.end(), it->second.begin() + have, it->second.end());
                            grew = true;
                        }
                        if (have < 0x8000) it = rxChunks_.erase(it); else ++it;
                    }
                }
                ReadStream();
            }
            if (++updates_ == 1) Log("in the session: the server sends its updates (players, quests)");
            if (!joined && !name_.empty() && std::search(b, b + n, name_.begin(), name_.end()) != b + n) {
                joined = true;
                Log("joined: the server lists \"" + name_ + "\" (chat: connected, face in the lobby)");
            }
            ReadMessages(b, n);
            break;
        default:
            Log("received a packet of type " + std::to_string(b[0]) + " (" + std::to_string(n) + " bytes): not handled yet");
        }
    }
};

} // namespace net
