# The world (server side) and the game session in game.exe (CWorld, CWorldServer, Session_*, MpFile, resources)

This page describes the server half of the game world in game.exe. The server world simulates the game: zones, objects,
ticks, saves and what each player is sent. It covers:

- the session: the frame loop, session requests, zone changes, save slots, the lobby glue and the databases (section 2);
- the `CWorld` base class that the server and the client world share (section 3);
- `CWorldServer`: its fields, the object containers, the activation model, how objects are created, zone loading, weather,
  replication, the zone save, the stat scramble and several game rules (hero spawn, casts, experience, mercenaries,
  briefings, loot) (section 4);
- the resource file readers (section 5).

It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These ranges were read:

- 0x55E000-0x560200: the `CWorld` base.
- 0x579000-0x58A000: the session driver and the save / load code.
- 0x58A000-0x598000: `CWorldServer`, plus its container instantiations up to 0x59F000.
- 0x674000-0x676000: the resource readers.
- 0x456440: the per-frame loop of `main`.

Pages next to this one:

- [world-client-players.md](world-client-players.md): the client world (`CWorldClient` 0x5612F0-0x579000, `CBridgeManager`,
  `CWeather`, the sky and the day-light tables) and the players (`CPlayer` / `CPlayerServer` / `CPlayerClient`
  0x664000-0x674000). This page names them only where the server calls them (the message names of `CPlayerServer::SendMsgXX`).
- [script-vm.md](script-vm.md): the two script VMs of the world.
- [pathfinding.md](pathfinding.md): `CAIMap` at `+0x170`.
- [net-transport.md](net-transport.md): the network streams.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). **[?]** also marks a question that is
not resolved. Addresses are virtual addresses (VAs) in game.exe. An offset `+off` is counted from `this`. A "tick" is one game
tick (55 ms at normal speed). A name that starts with `g_` is a global variable.

## How to re-implement it (short version)

1. **Two world objects in one process.** `CWorldServer g_0x7AFF60` simulates the game. `CWorldClient g_0x7AF5B8` draws it. In
   single player the two talk through the same in-memory connection as in a network game: `CWorldClient::PlayRecordedStream`
   0x566CE0 gives the local client a `FileMsgStream` connection, and the server treats it like a TCP peer. Both classes derive
   from `CWorld` (0x84 bytes: the nine managers, the clock, the wind, the water levels). [V]
2. **Fixed-step ticks, separate from frames.** `main` adds up real milliseconds (at most 5 ticks per frame). It runs
   `CWorldServer::Tick` 0x58DFF0 once per `g_0x78FF34` ms (55; 27 at x2 speed). Then it runs `CWorldClient::Update` 0x5641F0 on
   its own counter, then `Session_ProcessRequest` 0x57C700 (only pending session requests), then the UI and the drawing. `Tick`
   replicates in every time step. The game clock (`CWorldServer +0x64`, `g_0x7AFFC4`) and the simulation
   (`CWorldServer::Update` 0x58DCD0) advance only while `+0x6c paused == 0`. [V]
3. **One flat object world.** Every object is in the id hash `+0x12d70` (`FindObjectById`). The objects that tick, are saved and
   are replicated are in `+0x12da0` (dynamic). The static scenery, moved out by `SeparateStaticObjects` 0x5951A0, is in
   `+0x12d88`. Named objects are in `+0x12dd0`, effects in `+0x12de8`. In a playable zone (`+0x12d64 zoneKind == 1`, the global
   `g_0x7C2CC4`) only the "active set" `+0x104` ticks. `ActivateObjectsAround` wakes units: every tick, around the player's
   units, with a radius based on sight. A unit falls asleep when its countdown `+0x174` (128..143 ticks) runs out and its brain
   is idle. In the menu, the camp and the scripted zones every dynamic object ticks. [V]
4. **Objects come from descriptors.** The `.mob` parser (`MobFile_Load` 0x481660) builds `CObjectDesc`, `CUnitDesc`, lever and
   trap descriptors. `CreateObjectFromDesc` 0x5927C0 turns the descriptor `kind +0x48` into a manager creation (`type +0x50` =
   the 0x3xxx key) and adds the object to the hashes. The kinds are 1 object, 2 light, 3 sound / particle, 4 effect, 5 unit,
   6 campfire, 7 trap, 8 lever, 9 active object. The same function spawns the party's heroes: `SpawnPartyHeroes` builds a
   `CUnitDesc` for each `HeroRecord`. [V]
5. **A zone change is unload, load, spawn.** `Game_EnterZone` 0x57C460 calls `Session_EnterZoneFromParty` 0x57A060.
   - First visit: `LoadZone(mpr, mob)` (the CAIMap from the `.mpr`, the objects from the `.mob`, the clock at 4:00).
   - Return visit: `saves\current\<zone>.sav` is read by `CWorldServer::LoadSave` 0x596E70. Then the zone is **simulated for
     100 ticks per game hour away** (at most 1000) around the entrance, before the player appears.
   - The heroes enter through `CWorldServer::PlayerIn` 0x590700 when the client reports that it is ready (msg 0x09).
   - They leave through `PlayerOut` 0x590A40. Their items and stats are written back to the `HeroRecord`s. The units stay in
     the zone without an owner, or are removed when dead.
   - Leaving writes `<zone>.sav` (`Session_SaveZoneToCurrent` 0x57A780). [V]
6. **A save slot is a copy of a folder.** `saves\current\` holds one `<zone>.sav` for each visited zone. The party variable
   `zs.<zone>` is 1 for a visited zone, and `zt.<zone>` is the gtime of the last visit. `Session_SaveToSlot` 0x57B3B0 copies the
   files of the current allod (plus bz7g) into `saves\<name>\`. It writes `scenario.sav` (party store, UI, camera) and
   `mission.sav` (the live zone, `WriteSave` 0x597BD0). `Session_LoadSaveSlot` 0x57ABA0 does the reverse. All compressed files
   use the `MpFile` container (0x579830 / 0x579B80: head word, version 0x74, checksum, LZ). [V]
7. **Replication is based on the view point and the senses.** In each tick, for each player, `ReplicateToPlayer` 0x58B750
   sends what the player does not know yet:
   - in a playable zone: the non-unit dynamic objects within 100 m of the player's view point (`CPlayerServer +0x38`, from the
     client's msg 0x40), the player's visible units, the named objects, and the units within twice the sight / life-sense
     range (+5) of each party unit;
   - in other zones: the objects by distance only;
   - objects go as msg 0x40 (creation), 0x41 (figure update) and 0x42 (untrack);
   - the effects within their radius go as 0x50 (full), 0x51 (delta) and 0x52 (remove);
   - the world state goes by flags on `CPlayer +0x130`: 0x02 zone state blob, 0x70 rain, 0x71 time, 0x72 wind, 0x73 water
     levels. [V]
8. **Stats are XOR-scrambled only while the window is inactive** (`World_SetStatScramble` 0x5790E0, key `g_0x7AFECC`, flag
   `g_0x79026C`). A tool inside the process reads plain values while the game has the focus. [V]

## 1. Conventions

| Thing | Value |
|---|---|
| the server world | `CWorldServer g_0x7AFF60` (vtable 0x73F928, 42 slots); the client world is `CWorldClient g_0x7AF5B8` (vtable 0x73F41C) |
| game tick | `CWorldServer +0x64` = `g_0x7AFFC4` (client copy `g_0x7AF61C`); +1 in each `Update`; 55 ms (`g_0x78FF34` = 0x37; 0x1B at x2 speed, set by the UI: 0x63A560 `CBattleHud::OnKeyDown`, 0x648D70 and others) [V] |
| frame tick | `CWorldServer +0x68` = `g_0x7AFFC8`: +1 in each `Tick`, also while paused; `CEffect::lastChangeTick` uses it [V] |
| paused | `CWorldServer +0x6c` = `g_0x7AFFCC` (byte; `SetPaused` 0x5942C0, `Game_SetServerPaused` 0x578D10); the client's `+0x6c` = `g_0x7AF624` (the Space-key pause) [V] |
| hour of day | `fmod(tick * +0x20 + +0x1c, 24)` [V]. The x87 code is `fild +0x64; fmul +0x20; fadd +0x1c; fld 24.0; call _CIfmod`. `Game_GetDayHour` 0x5786E0 does this on the globals `g_0x7AFFC4 / 0x7AFF80 / 0x7AFF7C` = `g_0x7AFF60 +0x64 / +0x20 / +0x1c`. `SetTime(h)` stores `h - fmod(tick * +0x20, 24)`. `+0x20 = 1 / (15 * rate)`; rate = 60 in every save, so a game hour is 900 ticks (49.5 s) and a day is 19.8 min [V] |
| gtime | the campaign clock in game hours. It is a party variable (the `CPlayer +0xc4` table). `BroadcastGameTime` 0x58D280 advances it by `(tick - CPlayer +0x110) * +0x20` [V] |
| positions | metres, x / y / z floats as everywhere; the replication radius of 100 m is the test `dx^2 + dy^2 < 10000` [V] |
| zone kind | `g_0x7C2CC4` (see 2.3); the server mode is `CWorldServer +0x138` = `g_0x7B0098` (see 2.3) |
| id hash | `{3 bytes, buckets begin / end / cap, count}` = 0x14 bytes; nodes `{next, id, obj}` (STLport hashtable, `IdHash_*` 0x59Bxxx); the `*MaxId` fields keep the largest id ever inserted [V] |

## 2. The session

### 2.1 The frame loop (`main` 0x456440, lines 485-700) [V]

```
PeekMessage loop (messages -> App_WndProc / App_HandleInputMessage)
  dt = timeGetTime delta;  window inactive (render globals +0x10 bit 0 clear): World_SetStatScramble(0), no ticking, render only
  active: World_SetStatScramble(1); lobby bookkeeping (Lobby_Create / LobbySession_ReleaseActive2 when CWorldClient::NetObjectIdle)
          Net_TickAll; dt = min(dt, 5 * tickMs); (debug fixed step g_0x79BC54: dt = 1000 / g_0x79BCF8)
          g_0x79BC64 (server accumulator) += dt; g_0x79BC68 (client accumulator) from the client lag estimate
          loop:
            while server accumulator >= tickMs: CWorldServer::Tick (0 -> stop), accumulator -= tickMs, Net_TickAll
            if client accumulator >= tickMs and (CWorldClient::TickNetAndQuery6 or not connection state 2):
                 CWorldClient::Tick (0 -> stop), accumulator -= tickMs, CCamera::Update(tickMs / 55), Net_TickAll; repeat
          Session_ProcessRequest(g_0x7AFE20)
          client speed factor g_0x784758 (0.1 .. 10) from the lag estimate (CWorldClient::TickNetAndQuery7)
          CCamera::Update per remaining tickMs (+ keyframe / fly-path when not paused)
  CInterface::ProcessPendingScreens; App_RenderFrame
```

`CWorldServer::Tick` 0x58DFF0 (slot 6) does these steps in order [V]:

1. For each player: the player is dropped when its net stream `+0x1c` is null, when the stream's `vt[4]()` is false, or when
   `CPlayerServer vt[23]()` returns 0. The drop is `CPlayer::ClearNetStream`; the stream is released through `vt[1]`; the log
   says "Disconnecting player N". Otherwise, for every party unit (`CPlayer +0x40` hash):
   `ActivateObjectsAround(unit pos +0x1c, max(sight +0x904 * +0x294, life-sense +0x2a4) * 2 + 20 m)`. The fields are those of
   the unit's `CUnitServer +0x240`. The radius uses the larger of the two ranges: the code is a branch-free select
   `(a < b) ? b : a`, built from `fcomp` + `sar` at 0x58E0A5..0x58E0D0.
2. The local holder `+0x5c` (`vt[5]()` + `AcceptPlayers`). The TCP driver `+0x60`: `CTcpNetDriver::SyncPeers(g_0x79B5DC)` only
   while the lobby server is alive, then `AcceptPlayers`.
3. When not paused: `CPlayer::PurgeSyncedItems` for each player, and `Update(0)`.
4. `CPlayerServer::UpdateVisibleSet` for each player. Then the zone VM's "Heroes" group (groups `+0x1298c`, names `+0x129a0`,
   count `+0x129a8`) is joined with the visible array `+0x510c` of every observer (`CPlayerServer +0x24 < 0`). The join
   accumulates, and every observer gets the whole union: all heroes plus what any observer sees.
5. `ReplicateToPlayer` for each player. A result of 0 drops the player in the same way.

Then `+0x68` goes up by 1, and the function returns 1.

`CWorldServer::Update(force)` 0x58DCD0 is the game tick [V]. In order:

- `+0x64` goes up by 1.
- When `(tick & 63) == 3`: `UpdateEnvironment` 0x58CCD0.
- The effects of `+0x12de8` whose `vt[6] Update` returns 0 are released.
- `StimulusMap::ExpireBucket(+0x2838, tick)`.
- `WaterLevels::Tick(+0x70)`: while a level still moves, flag 0x20 is set on every player.
- `CSpellEffect::Update` over the cast list `+0x12e2c`; finished casts are freed.
- `GSWorld::Tick(+0x12874)` (the zone VM) when `+0x160` is set (the world script runs) or when `force` is set.
- `GSWorld::Tick(+0x12a6c)` (the console VM) always.
- `TickActiveObjects` 0x58D670 (see 4.3).

### 2.2 Session requests (`SessionRequest g_0x7AFE20`, `Session_ProcessRequest` 0x57C700) [V]

`Session_ProcessRequest` is **not** a per-frame tick. It returns at once when the request kind `+0` is 0. The UI and the lobby
fill the request, and the next frame handles it. The setters are `SessionRequest::SetLoadSave` 0x5816D0 (kind 2),
`SetEnterZone` 0x581700 (kind 4), `SetLeaveToLobby` 0x581730 (kind 5), `SetHostZone` 0x581760 (kind 6) and `Clear` 0x5816C0.
`RequestMpMapChange` 0x57EE10 builds kind 5 or 6 from the lobby state.

| kind | what happens (after the common prologue) |
|---|---|
| prologue | Server mode 1, zone kind 1 / 3, request kind 4 (zone change): the party store's party is fetched, `Session_SaveZoneToCurrent(party)` writes the zone before leaving (and sets `zs.` / `zt.`), and the party is stored back. Mode 2, zone kind 1, request kind 4: the same save into a **fresh empty `CParty`**: the file is written, and the two variables are thrown away (`Session_HostMpZone` only checks the file). Then `CInterface::CloseAllScreens`, `CWorldServer::UnloadZone`, and the database swap: `g_0x7AFDEC` is "database.res" or "databaseLMP.res" by `Lobby_IsAlive`; `Databases_LoadAll` 0x57CB50 runs and the balance index `g_0x79BEC0` / `C4` is swapped |
| 1 | main menu: `g_0x7C7D94 = 1`, `Game_EnterZone("MainMenu", 2)` |
| 2 | load a save slot `+4`: `CWorldClient::PlayRecordedStream(g_0x7AFFBC)`, connection `+0x85 = 0`, `SetMode(1)`, `CWorldClient::Update` + `CWorldServer::Tick` twice, `Session_LoadSaveSlot`; `+0x78` set -> `CPlayerClient::SendMsg02_RequestParty`, `g_0x7B007C = 1` |
| 3 | new game: `Console_ExecuteLine`, `Session_ResetPlayers_Single(g_0x7AA5A0)`, clear `saves\current`, `Game_EnterZone(party store zone, 0)` |
| 4 | enter the zone `+4` (`Game_EnterZone(name, 0)`) |
| 5 | leave: `CPlayer::SetParty(local player, +8)`, `UnloadZone`, `CWorldClient::ConnectToLobbyHost`; only when that fails: no lobby -> `Game_EnterZone("MainMenu", 2)`, else `Lobby_ResetMpGameState`; connection `+0x85 = 1` |
| 6 | host a multiplayer zone: `Session_HostMpZone(+4)`, `SetParty(+8)`, `PlayRecordedStream`, `+0x85 = 1` |
| end | kind `+0 = 0`, `Net_TickAll` [V] |

### 2.3 Zone kinds, server modes, zone records [V]

`Game_EnterZone(name, kind)` 0x57C460 works like this:

1. The name "endofgame" gives kind 8. Otherwise the function looks up the zone record (`ZoneRecord`, 0x5c bytes, in the MapInfo
   `g_0x79BF00`; `MapInfo_Load` 0x45EA20 loads it from `map.txt` + `map_LMP.txt`). An unknown zone is a FatalError "Zone %s
   not found".
2. Kind 0 is replaced by a kind derived from the record's `+0x28`: 0 -> 1 (playable zone), 1 -> 4 (camp / map screen),
   2 -> 3 (scripted zone).
3. `SetTimeScale(g_0x79BE5C)`.
4. Kind 2: `LoadZone("ZoneMainMenuNew.mpr", "ZoneMainMenuNew.mob", 0)` with the real wall clock as the hour; server mode 4.
   Kind 8: mode 1. Other kinds: `Session_EnterZoneFromParty(party store party)`, `SetTime("gtime")`,
   `SetWeatherMode(record +0x2c)`, `SetCaveFlag(record +0x30)` (`CWorldServer::SetCaveFlag` 0x58CC70); mode 1.
5. `g_0x7C2CC4 = kind`, `SetMode(mode)`, `CWorldClient::PlayRecordedStream(g_0x7AFFBC)`.

The record kind comes from the type word of the `#zone` line (`MapInfo_Load` 0x45EA20): "game" 0, "edge" 1, "brief" 2 [V].
Which zones are which, in the game's map.txt / map-lmp.txt (game data, not published) [V]:

- the 20 "brief" zones are record kind 2, zone kind 3: bz1g..bz7g, bz8k..bz11k, bz13h..bz18h and bz1mpg..bz4mpg (the villages
  and bases);
- the 43 "edge" zones are record kind 1, zone kind 4: `gz1g_bz1g` and so on, the travel screens between zones;
- the 21 "game" zones (`gz*`) are zone kind 1.

The saves agree: the save header word at +124 is 3 in `bz*` / `cz*` zones and 1 in `gz*` zones (sav-format.md, and 4.8 chunk 4).

The copy of map.txt in `extra-assets/unmade-maps/res/texts_res/` (87 zones) shows the same pattern [I]:

- the 16 `brief` zones are the allod bases `bz1g..bz7g` (Gipat), `bz8k..bz11k` (Ingos) and `bz13h..bz18h` (Suslanger), for
  example `#res basegipat basecam`: the scripted base scenes (zone kind 3);
- the 23 `game` zones (`gz1g`, ... with `#maps`) are the playable quest zones (kind 1);
- the 48 `edge` zones (`gz1g_bz1g`, ...: no `#res`, only `#position` and `#exit` records) are the world-map links between
  them (kind 4).

| global | values |
|---|---|
| zone kind `g_0x7C2CC4` = `CWorldServer +0x12d64` | 1 playable zone, 2 main menu, 3 scripted zone (record kind 2), 4 camp / map screen (record kind 1), 7 editor map (`App_LoadMapAndScript` 0x456140), 8 endofgame. It is written through the global after the zone is loaded, and zeroed by `UnloadZone`. The decompiles show the field (`f_0x12D64`) only being read |
| server mode `CWorldServer +0x138` (`SetMode` 0x58DC90, once per zone) | 1 single-player zone, 2 hosted multiplayer zone (`Session_HostMpZone`), 4 main-menu zone; 3 is never set. Modes 2 / 3 also call `CWorld::ResetNetDriver` 0x55F410 (old name `CWorld::ResetRefListPair`) |
| `ZoneRecord` | `+0` name, `+4` allod (gipat / ingos / suslanger: the loading video), `+8` mob base, `+0xc` mpr base (empty = no world), `+0x28` kind, `+0x2c` weather (0 none, 1 rain or any other word, 2 snow, 3 tornado), `+0x30` cave flag (`#sky cave`; `#restrict` fills the `+0x34` byte and the floats `+0x38..+0x40`) [V], `+0x44` cage byte, `+0x48` CArray of `ZoneExit` (0x3c: `+4` rect, `+0x28` target zone, `+0x2c` entrance, `+0x30` view angle, `+0x34` has angle, `+0x38` angle) |

### 2.4 Zone transition and the saves\current folder [V]

```
Game_EnterZone(zone, 0)
  Session_EnterZoneFromParty(party)            0x57A060
    zone record of party +0x68 (none -> return 0)
    "movie" == 1 and zone == "bz3g": play Movies\dcity.bik, remove "movie"; "movie" == 1 elsewhere: kept for later; else removed
    record mpr base +0xc empty: only SetZoneExits
    mpr = <+0xc>.mpr; zone "gz6g": "zone6_2.mpr" when "z.gz6g.frozen" != 0 else "zone6.mpr" (also the LoadSave mpr override)
    first visit  ("zs.<zone>" == 0): CWorldServer::LoadZone(mpr, <+8>.mob, zone); SetTime(4.0)
    return visit: saves\current\<zone>.sav -> MpFile::ReadContainer -> CWorldServer::LoadSave(stream, mpr override)   ("Save file %s is corrupt")
                  entrance +0x6c in 0 .. exit count - 1: n = min(1000, (gtime - "zt.<zone>") * 100) ticks (none when n < 1) of
                                         ActivateObjectsAround(exit rect centre, 70) + CWorldServer::Update(force)    <- the zone lives on while away
    record kind 2: LoadWorldScript("<mob>.mob")  else GSWorld::ResetAndRestart(g_0x7C27D4)
    SetZoneExits(record +0x48)
  SetTime("gtime"); SetWeatherMode; SetCaveFlag; SetMode(1); PlayRecordedStream
client: msg 0x09 READY -> CPlayerServer::OnMsg09_Ready 0x671060 (EnterWorldOnce) -> CWorldServer::PlayerIn(player, 0, runScript = 1)
leaving (request 4 with mode 1): Session_SaveZoneToCurrent 0x57A780: CCamera::SaveView (7 in zone kind 1, 6 in kind 3),
         ResetUnitEffects, WriteSave -> saves\current\<zone>.sav (MpFile head 0x102; "Can't write to %s"); "zs.<zone>" = 1; "zt.<zone>" = gtime
```

The catch-up multiplier is in the disassembly at 0x57A4FE: `fld gtime; fsub zt; fmul 100.0; _ftol; cmp 1000` [V]. One game
hour away is 100 ticks, which is 5.5 s of simulated time. A zone left for 10 game hours or more gets the full 1000 ticks
(55 s). A live check agrees [V live]: zone1 was left at tick ~7860 with `zt.gz1g` = 14.5944. The party came back at `gtime`
18.0911, and the zone was reloaded at tick ~8210, which is +350.

`PlayerIn` 0x590700 does this:

1. `GivePartyItemsToPlayer`: the backpack items become loose `CPlayer +0xe4` items. In single player `FilterQuestItems` filters
   the quest items.
2. In zone kinds 1 / 3 (not in the camp or the menu), the hero spawn. The arrival point is the centre of the zone exit
   `CParty +0x6c`. The view angle comes from the exit record, or is the direction to the map centre. `SpawnPartyHeroes`
   0x58EF20 (4.10) builds a `CUnitDesc` for each `HeroRecord`, places them at `pos + i * 1.2` along the direction, re-creates
   the items from the four record arrays (each with a `PartyItemLink +0x1c` back to the record item), takes the stats from the
   record, and compiles a `WorldScript(... AddObject(Heroes, ...))` text into `+0x12874`.
3. `SendMsg04_Position`, `+0x110 = tick`, `+0x160 = 1`, and five calls of `GSWorld::Tick`.

`PlayerOut` 0x590A40 does this:

1. `BroadcastGameTime(0)`.
2. `MoveTrackedItemsToParty` + `SendMsg83_Party` (not in the camp, kind 4).
3. In kinds 1 / 3: dead records are dropped, and `DetachHeroes` 0x58FD90 refills the records from the units. A living unit gets
   `CUnit::SetPlayer(0)`; a dead one goes through `RemoveObject`.

The client learns about the heroes through the ordinary 0x40 creation records: the server's `ReplicateToPlayer` always
includes the player's own units. The camp / menu side is `CWorldClient::CreateHeroUnits` 0x566F70 (see
[world-client-players.md](world-client-players.md)).

### 2.5 Save slots [V]

| step | `Session_SaveToSlot` 0x57B3B0 (server mode 1 only) | `Session_LoadSaveSlot` 0x57ABA0 (not in modes 2 / 3) |
|---|---|---|
| folder | Busy cursor. `saves\<name>\` is created and emptied. In zone kind 4 (camp) the local player's (`FindPlayerById(0)`) `CParty` is first stored into the party store | Busy cursor, `Console_ExecuteLine`. `saves\current\` is emptied. `scenario.sav` is read (a failure gives `Game_EnterZone("MainMenu", 2)`): `ObjPartyRecord_Read` -> party store `g_0x7AA5A0`; then, for version > 0x46, `CInterface::ReadSaveState` + the embedded UI stream `g_0x7AFDF8` (version `g_0x7AFE00`); for version > 0x51, the camera |
| zones | Every zone record with `"zs.<zone>"` set **and** (zone `bz7g`, or the same allod `ZoneRecord +4` as the party's current zone): `saves\current\<zone>.sav` is copied to the slot. Otherwise (another allod, or the copy failed) `"zs.<zone>" = 0` in the stored party | the same filter and copy, from the slot into `saves\current\` |
| campaign | `scenario.sav` = the party store (`ObjPartyRecord_Write`), `CInterface::WriteSaveState`, the embedded UI stream (`CInterface::OnSaveToSlot` fills `g_0x7AFDF8`) and `CCamera::Write`, in one `MpFile` (head 0xDEAD, read in the code at 0x57B974) | - |
| zone | Record kind 0 / 2: `mission.sav` = `WriteSave` inline (head 0x102 at 0x57BB05), **without** `ResetUnitEffects`; the log says "Saved <name>" | Record kind not 0 / 2: `Game_EnterZone(zone, 0)` (camp). Otherwise `Session_ReadMissionSave` + `SetZoneExits`; the log says "Loaded <name>" (no `mission.sav` -> return 0) |

Why `bz7g` is kept [V, from the vanilla `.mob` scripts and map.txt]:

- It is "Rick-Briefing" (Rick's cave on Gipat), the campaign's hub between the allods.
- It is the only zone that the story comes back to from another allod. `bz11k` (Ingos) and `gz19h` (Suslanger, the Portal,
  files `zone19`) both run `LeaveToZone(0, "bz7g", 0)`.
- `bz7g` sends the party on to `gz11k` (Ingos), to `bz13h` (Suslanger, the Hadagan hero alone) and to `gz20g` (the last Gipat
  zone). It also holds the young-hero scene (`JunParty`).
- Its state must survive the allod changes, so it is exempt from the filter.

Consequences [V]:

- A slot keeps only the zone files of the current allod (and of `bz7g`). The zones of an allod left behind are forgotten at the
  next save or load: their `zs.` flag is cleared, so a later visit is a first visit.
- A slot's `mission.sav` keeps the units exactly as they are.
- A `<zone>.sav` written on a zone change first goes through `ResetUnitEffects`. It **refills the limb HP** of every living
  unit (`UnitStats_FillParts` 0x525AF0: body parts with state > 1 get HP = max; crippled parts stay crippled). It also
  recomputes the unit's stats (`CUnitServer` slot 19, refreshMax 0). So the units of a zone you leave are rested when you come
  back. It does not touch spells ([evidence/t5-bug-checks.md](evidence/t5-bug-checks.md) 7).

`Session_ReadMissionSave` 0x579E60 calls `MpFile::ReadContainer`, then `CCamera::Read` for version < 0x52, the UI stream for
version < 0x47, then `CWorldServer::LoadSave(stream, 0)`. The version written is `g_0x790260` (0x74). The reader takes the
compressed path when the version is above `g_0x790264`, and checks the checksum only above 0x6b.

The `MpFile` container (mp-format.md) [V]:

- `MpFile::WriteContainer` 0x579B80 takes ecx = the output IStream, edx = the head word 0x102, and on the stack the u32
  version `g_0x790260` (0x74) and the CMemStream* body; it ends with `ret 8`.
- `MpFile::ReadContainer` 0x579830 takes ecx = the output CMemStream, edx = the expected head word 0x102, and on the stack the
  u32 newest version `g_0x790260` 0x74, the u32 oldest version `g_0x790268` 0x42 and the source stream; it ends with
  `ret 0xc`. The call sites are 0x57A01D..0x57A028 and 0x579EC2..0x579EDD.
- The compressed form starts above version `g_0x790264` (0x64).
- `WriteContainer` compresses the body, then **decompresses its own result** and compares it with the body (the size, then
  `repe cmpsb`; machine code 0x579C29..0x579D81). Equal: it writes flag byte 1 + the compressed data. Different: flag byte 0 +
  the raw body.
- `ReadContainer` tests the flag (0x579908): non-zero -> `LzDecompress`, 0 -> a raw copy.

### 2.6 Multiplayer glue (lobby) [V]

The lobby objects are `LobbyClient g_0x79B5D8` and `LobbyServer g_0x79B5DC`. An object is alive when its `+4` bit 31 is clear;
`Lobby_IsAlive` 0x57F440 tests the client. `Lobby_StartServerOrClient` 0x57E740 (the lobby screen) creates them.

`Session_SetMapName` 0x57ED60 is called from `LobbyServer::SetMap` / `UnloadMap` / `OnNamedEvent`. It stores the map at
`SessionRequest +0x7c`. When this process is the host, it calls `Session_HostMpZone` 0x57BDF0 at once [V]:

1. Only for zone record kind 0. `UnloadZone`.
2. If `saves\current\<zone>.sav` exists: `LoadSave(stream, 0)`. A corrupt file returns 0 with no fallback, and the saved clock
   is kept. Otherwise `LoadZone` + `SetTime(4.0)`.
3. The zone exits are a copy of the record's exits, with **every target zone replaced by "MPGame1"**.
4. `SetWeatherMode(record +0x2c)`, `SetCaveFlag(record +0x30)`, zone kind 1, `SetMode(2)`, `g_0x79BE6C = 1`.
5. Only with a live `LobbyServer`: the current quest line (`LobbyServer +0x25a0 questHostLine`, a `StringPairMessage`
   {gethostname `ip:8000`, zone}) is announced with `PostSystemChatToNonHosts(8, zone)`, and `LoadMob("<zone>.mob")` adds the
   quest's own objects over the base map. The record name is the quest (for example z3xq1).

`SessionRequest::RequestMpMapChange` 0x57EE10 (from `Session_RequestMapChange` 0x578AC0, the dialog screens) works in two
phases:

- First call: the party comes from the host player (`StorePartyFromUnits` + `ClearPartyItems`) or from `g_0x7C82B0`. The kind
  is 5 (client; the map from `LobbyClient +0x25ec`) or 6 (host; the map from `+0x7c`). `+0x80 = 1`.
- Second call: `SendMsg06_String(skirmish map)`, `PostSystemChatToNonHosts(9, ..)`.

`AcceptPlayers` 0x58DAF0 turns accepted joins into a `CPlayer` + `CPlayerServer` (`CPlayerManager::CreateServerPlayer`,
`+0x130 = -1`, start position `+0x164`, log "Accepted player N"). The `Campaign_*` / `Briefing_*` / `Lobby_*` functions
(0x57F560-0x580900) keep their names. They scan the mission files (`*.mq`), set named floats (`constr.current`, `b.smith.*`)
and build the briefing text keys.

`Campaign_AdvanceMission` 0x5800C0 [V] runs on the multiplayer client when a lobby variable message 10 arrives
(net-transport.md). It **rebuilds the player's named floats from the lobby's campaign state**:

1. It does nothing without a live `LobbyClient`.
2. It unloads the text archives queued in `g_0x7AFDD0`. It clears the player's named float map `CPlayer +0xC4` but keeps
   `constr.current`.
3. With a current map (`+0x25F4`) it queues that map's file transfer.
4. By the starting allod `+0x261C` (0..3) it sets the first built camp building (`b.smith.constr_1`, `b.Shopper.constr_3`,
   `b.kuzn.constr_4`, `b.golem.constr_5`) and the intro name `intro_1..4`. The briefing keys `<intro>q` / `<intro>k`
   (`Briefing_MakeKey`) are raised to at least 1.
5. Every briefing of the list `+0x25F8` goes through `Briefing_SetNamedFloat`. Every lobby variable of `+0x25FC` named
   `q.<x>.<y>` triggers `QuestFiles_Scan(x)`.
6. The variables `+0x25FC` are records {name +0xC, value +0x18, serial +0x1C}. In a playable world (`CWorldClient` kind 1)
   they are replayed in serial order. The journal counters `g_0x7AFED0` (highest serial seen) and `g_0x7AFED4` (next to show)
   pick the new ones. These are sorted by serial (std::sort: `Sort_IntroLoopRecursive` 0x589160 + `Sort_FinalInsertionSort`
   0x589240, key `+0x1C`) [V] and shown through `CampScreen_ShowNamedState`. Then every variable up to the shown serial is
   written into the named floats. In other worlds they are all written at once, and the counter goes back to 0.
7. `Lobby_SetMpGameFlags` (`z.MPGame1`) ends it.

### 2.7 Databases and the balance index [V]

`Databases_LoadAll` 0x57CB50 loads the units, perks, spells and items from the database path (`g_0x79BC94`, file
`g_0x7AFDEC`). `Session_ProcessRequest` reloads them when the file name changes between `database.res` (single player) and
`databaseLMP.res` (lobby alive). It also swaps `g_0x79BEC0` with its saved copy `g_0x79BEC4`. `g_0x79BEC0` is the balance index
into the stat tables `g_0x7C54A0`; it is forced to 0 in lobby games. `Databases_Reload` 0x57DEE0 is the explicit variant.

Both paths first destroy the tables [V]: `UnitsDb_Reset` 0x57CBE0 (an in-place dtor + an empty ctor), `PerksDb_Reset`
0x57CD60, `SpellsDb_Reset` 0x57CE80, `ItemsDb_Reset` 0x57D340 / the table dtors. So `UnitsDb::Load` 0x53A200 always starts from
empty name maps (data-sound.md 3) [V].

`QuestsDb::ParseQuestReg` 0x6AE8E0 reads each map's `quest.reg` (called from `QuestFiles_Scan`) [V, disassembly
0x6AEA09..0x6AEA6E]:

- `[quest]`: `name` -> `Quest +0` std::string, `exp` -> `+0xc` **float**, `money` -> `+0x14` float, `zone index` -> `+0x18`,
  `order` -> `+0x1c`. `+0x10` (qdb tag 2) stays 0. `questplaces` "{x;y}" entries (braces trimmed, split on ';', exactly two
  parts) -> `+0x20` float pairs.
- The quest is appended only when its name is not in the map `+0xc` yet. The whole map is rebuilt after the push, because the
  vector may move.
- `[briefing receive]` / `[briefing reject]` / `[briefing complete]`: `name`, `exp` `+0xc` and `money` `+0x10` (floats), then
  the lists `give items` `+0x14`, `remove items` `+0x20`, `give quests` `+0x2c`, `complete quests` `+0x38`, `available zones`
  `+0x44`, `complete zones` `+0x50`. Empty entries are skipped.
- A receive briefing is added when its name is new. Reject and complete briefings go through `BriefingTable_AddUnique`
  0x6B0600.

The quest log reads exp `+0xc` and money `+0x14` as floats (`CQuestLogWin::FillObjectives` 0x64DC60). `OnNamedEvent` applies
the briefings (4.14).

## 3. CWorld (0x84 bytes, vtable 0x73F18C)

| off | field | notes |
|---|---|---|
| +0x1c / +0x20 | timeBase / timeScale | `SetTime` 0x55FB30 (slot 31), `SetTimeScale` 0x55FB50 (slot 32: `1 / (15 f)`, 0 = stopped, f < 0 = default `g_0x79BE5C`), `GetHourAndRate` 0x55FBD0, `IsNight` 0x55FC10 (outside 6..22), `NightFactor` 0x55FC50 (1 before 8 h, `(h - 20) / 4` after 20 h) |
| +0x24 / +0x30 | windDir / windStrength | `SetWindFields` 0x55FCB0; server `SetWind` 0x58EE20 clamps 0..1 and flags 8 |
| +0x34 | manager34 | slot 23; client only (`CWorldClient::InitClientResources`) |
| +0x38 .. +0x58 | the managers | created in this order by `CreateManagers` 0x55EE40 (`SetWorld(this)` each): `+0x38` CPlayerManager (0xb0), `+0x40` CMapObjectManager (0xbc), `+0x3c` CFigureManager (0xd0), `+0x48` CEffectManager (0xb0), `+0x50` CSpellConstructor (0x24), `+0x4c` CSpellManager (0xd4), `+0x58` CItemConstructor (0x34), `+0x54` CItemManager (0xbc); slots 20 / 19 / 15 / 14 / 17 / 22 / 16 / 18 return them; `Done` 0x55F8E0 releases them in reverse |
| +0x5c | refHolder | a `RefHolder` (vt 0x73F240, 12 bytes), built empty (`+8` ref = 0) when the world is initialized (`CWorld::Init` / `CreateManagers`). It is a dead placeholder of a removed net driver [V]: nothing sets its reference after creation. The client (`CWorldClient::PumpNet`) and the server tick call its slot 5 ("pump") every frame (`PumpNet` / `Tick`), but slot 5 is a bare `ret`. The server's `AcceptPlayers(this, +0x5c)` calls slot 6 `MoveRefToList` on it, which moves a null reference |
| +0x60 | refListPair | `RefListPair` (vt 0x73F3A8, two lists), created by `CWorld::ResetNetDriver` 0x55F410 in modes 2 / 3 and by `ConnectToLobbyHost`; released by `UnloadZone`. It holds the game streams of the remote peers, the live `CTcpNetDriver` (`CTcpNetDriver::SyncPeers`, net-transport.md 4.9) [V] |
| +0x64 / +0x68 / +0x6c | tick / frameTick / paused | see 1. |
| +0x70 | waterLevels | MFC CArray (vt 0x73F234, `WaterLevels::Serialize` 0x560200) of 16-byte `{id, stepsLeft, level, step}` records. The script `SetWaterLevel` 0x593FA0 calls `WaterLevels::SetTarget` 0x6D4410; `WaterLevels::Tick` 0x6D44E0 runs in `Update`. Replicated by msg 0x73, and saved |

Slots that both worlds share:

- 13 GetWorld;
- 24 `CloneItem` 0x55E940 (`CItemManager::CreateItem(kind, proto, sub, -1)` + `vt[15] CloneInto`). The server override
  0x594CE0 (`CWorldServer::CloneItem`) also copies the mana and puts regenerating items in the list `+0x12e44`;
- 26 IsServer, 27 GetHeight, 28 terrain cell, 31 / 32 time, 40 FindObjectById.

`FindUnitById` 0x55FB00 keeps only type 0x50.

Id spaces:

- The managers assign the object ids (`CBaseManager::RegisterWithNewId`). The `.mob` NID (`CObjectDesc +0x18`) is kept; -1
  means "allocate one".
- Effects get their ids from the effect manager.
- `CObject +0x18 objectId` (prototype << 16 | sequence, for spells and items) is written in the save's id table.

Paths: `World_MapPath` 0x55E990 = `g_0x7AF460 + "maps\"`. `World_MapFilePath` 0x595BA0 lets absolute names pass unchanged.
`World_InitWorkDir` 0x55EA10 = `g_0x7AF454`.

## 4. CWorldServer (0x12e7c bytes, vtable 0x73F928)

### 4.1 Layout (own fields; the CWorld part is above, CAIMap at +0x170 is pathfinding.md) [V]

| off | field | notes |
|---|---|---|
| +0x84 / +0x88 | nightFactor / weatherSight | set by `UpdateEnvironment`; `+0x88` is 0.9 while it rains |
| +0x8c | alarmSlots[5] | `{byte active, int tick, float x, float y}`; `ActivateLogicSlot` 0x593FC0 (script InvokeAlarm) |
| +0xdc / +0xe0 | weatherMode / caveFlag | from the zone record. `+0x30` of the record is the map.txt `#sky cave` flag, not `#restrict` (`MapInfo_Load` 0x45EA20; `#restrict` fills the ZoneRecord +0x34 byte and the floats +0x38..+0x40). Saved; `+0xe0` is also in the zone state blob |
| +0xe4 / +0xe8 | rainKind / rainStrength | `SetRain` 0x58EE00 (script); msg 0x70 (byte, short) |
| +0xec .. +0xfc | zone exits | CArray of `ZoneExit` (0x3c) from `SetZoneExits` 0x5915E0; `GetZoneExit` 0x58E4C0. Sent in the zone state blob (by `CEffectKey::Write` 0x4E58A0, which is really `ZoneExit::Write`) |
| +0x100 / +0x172 | aiMapReady / navGridOn | 0 while loading (`BeginAIMapBatch` 0x595A70 / `EndAIMapBatch` 0x595A90) |
| +0x104 .. +0x118 | activeObjects hash, activeMaxId | see 4.3 |
| +0x11c | sendPositionOnJoin | when set, `SendZoneState` sends `SendMsg04_Position` |
| +0x11d / +0x11e | createUnits / createObjects | set by `NewZone`. A map re-entered from a save loads only the static objects (`+0x11d = 0`). A zone change inside the same `.mob` loads only the units (`+0x11e = 0`) |
| +0x120 | progressZoneName | the zone record name (used for the loading video, the quest item filter and the save) |
| +0x124 .. +0x12c | mobNames | the extra `.mob` files (`LoadMob` 0x595AB0); saved (version >= 0x60) |
| +0x138 | mode | see 2.3 |
| +0x13c | lastThunderTick | |
| +0x140 | hoover | `CHoover` (the loot collector) |
| +0x144 | smessRegistry | `CFileRegistry` over `SMessBase.reg` |
| +0x15c / +0x160 | mapLoaded / worldScriptRunning | |
| +0x164 | startPosition | copied into joining players |
| +0x170 | aiMap | `CAIMap` (0x12704; CollisionMap `+0x294`, NavGrid `+0x2468`, terrain rows `+0x280c`, StimulusMap `+0x2838`) |
| +0x12874 / +0x12a6c | worldScript / systemScript | Two `GSWorld` VMs (0x1f8 bytes each) [V]. `+0x12874` is the zone VM: it is saved, and `Update` ticks it only while the flag tested at 0x58DF93 is set. `SpawnPartyHeroes`, `OnNamedEvent`, `CTrapObject::Update`, `MobFile_Load` and `LoadWorldScript` compile into it (script-vm.md 1 and 7). `+0x12a6c` is the console VM: every `Update` ticks it (0x58DFAA), and `WorldScript_Execute` 0x5785D0 (the console) ticks it once more. Only the console and `World_ScriptSpawnFlash` (which only compiles into it) use `+0x12A6C` |
| +0x12c64 | relations | `PlayerRelations` (0x100) |
| +0x12d64 | zoneKind | = `g_0x7C2CC4` (2.3). It selects the branch for the tick set, the replication set, the random weather, the hero spawn and the camp behaviour |
| +0x12d68 / +0x12d6c | mapName (.mob) / terrainName (.mpr) | |
| +0x12d70 .. +0x12dfc | the six id hashes | all (+MaxId `+0x12d84`), static (`+0x12d9c`), dynamic (`+0x12db4`), dynamic non-units (`+0x12dcc`), named (`+0x12de4`), effects (count `+0x12df8`, max `+0x12dfc`) |
| +0x12e00 | staticObjectStream | a `CMemStream` of 0x40-byte records, filled by `SeparateStaticObjects`. `CWorldClient::LoadZone` reads it through `Game_GetGlobal7C2D60` 0x578750 (= `&g_0x7AFF60 +0x12e00`, the absolute address 0x7C2D60) and appends it to the local player's packet stream (`CPlayerClient::AppendStream`). So the static objects reach the client without crossing the network [V]. A remote client's own process builds the same stream with its own `CWorldServer::NewZone` [V]: `CWorldClient::LoadZone` -> `Game_SetZone` -> `CWorldServer::SetZone` -> `LoadZone` -> `NewZone` -> `SeparateStaticObjects` fills `+0x12E00`, and the immediate `UnloadZone` leaves it in place |
| +0x12e28 .. +0x12e40 | cast list | `CSpellEffect` refs (vt 0x73F9D0) |
| +0x12e44 .. +0x12e5c | item update list | regenerating items (`AddItemToUpdateList` 0x594F30) |
| +0x12e60 .. +0x12e78 | loot records | `LootRecord` (0x20: unit id, lobby index, money, item RefArray) nodes; `LootUnit` 0x5942D0, `HasLootRecordFor` 0x5949D0 |

Lifecycle:

- `CWorldServer::ctor` 0x589ED0. The static initializer 0x589BE0 (`StaticInit_CWorldServer`) builds `g_0x7AFF60`.
- `Init` 0x58AE10: the managers, the registry, `CServerSpecificManager` at `+0x44`, `CHoover`, the wind (1, 0, 0) / 0.4,
  `+0x11d = +0x11e = 1`.
- `Reset` 0x58B600, `ClearObjects` 0x58B250, `Done` 0x58B020, `dtor` 0x58AAD0.

### 4.2 Object containers and ids [V]

| hash | who is in it | written by | read by |
|---|---|---|---|
| `+0x12d70` all | every created object | `CreateObjectFromDesc`, `ReadSaveObjects` | `FindObjectById` (slot 40), `RemoveObject`, `UpdateEnvironment` (vt[57] on each), `ActivateLogicSlot`, `LootAllDeadUnits` |
| `+0x12da0` dynamic | the same minus the static scenery | the same; `SeparateStaticObjects` removes | `TickActiveObjects` (zone kinds 2 / 3 / 4), `ReplicateToPlayer`, `WriteObjectIds` / `WriteObjectNames`, `RemoveAllObjects`, `ResetUnitEffects`, `WriteUnitHashes` |
| `+0x12db8` dynamic non-units | dynamic objects whose type is not 0x50 | the same | `ReplicateToPlayer` (zone kind 1 with `g_0x79BE6C`) |
| `+0x12d88` static | objects not dynamic (`vt[29]() == 0`) after `LoadMapObjects` of a base map | `SeparateStaticObjects` | `RemoveObject` only. They are never ticked, saved or re-sent; the client gets them from the same `.mob` (the `+0x12e00` stream, 4.1) |
| `+0x12dd0` named | objects with a non-empty name `+0x1a8` | creation | `ReplicateToPlayer` (zone kind 1), scripts through `GetObjectByName` |
| `+0x104` active | kinds 6 / 7 / 8 / 9 at creation, units activated by `ActivateObject` 0x58D5D0 (`TakeHit` too) / `ActivateObjectsAround` 0x58D3D0 / `ActivateLogicSlot`, non-units and busy-brain units from a save | | `TickActiveObjects` in zone kind 1 (the playable zones) |
| `+0x12de8` effects | `CEffect*` (lights, sounds, particles, lightning ..) | `AddEffectObject` 0x58E520 (18 callers), `CreateObjectFromDesc` kinds 2 / 3 / 4, `LoadSave` | `Update` (drop when `vt[6]` returns 0), `ReplicateToPlayer`, `RemoveEffectObject` 0x58E5D0 (80 callers), `ClearEffects` 0x58B150 |

`RemoveObject(id)` 0x5935C0 (12 callers) is the only way an object is removed [V]. The steps:

1. The object is looked up in `+0x12d70`. If it is not there, nothing happens.
2. Type not 0x61: `CollisionMap::RemoveObjectAndUnstamp`.
3. It is erased from the active hash `+0x104`, from `+0x12d70`, from the named hash, and either from the static hash `+0x12d88`
   or (when not static) from the dynamic `+0x12da0` and dynamic non-unit `+0x12db8` hashes.
4. `vt[5] Done`. The object is held once more (refcount + 1). A unit gets `CUnit::SetPlayer(0)`. Flag bit 0 is set.
5. `GSWorld::PurgeDeadObjects` on both VMs. `vt[56](obj)` on every object still in `+0x12d70`.
6. Every cast of `+0x12e28` whose `CSpellEffect::OnObjectRemoved` returns 0 is unlinked.
7. `CPlayerServer::RemoveTrackedUnit` for each player.
8. Two releases. The net effect: the hash's reference is dropped.

`RemoveAllObjects` 0x596C60 walks `+0x12da0`; `RemoveAllUnits` 0x5939E0 walks `+0x12d70`.

### 4.3 The activation model [V]

`TickActiveObjects` 0x58D670 works like this in a playable zone (`+0x12d64 == 1`):

- It walks the active hash `+0x104` and calls `vt[6] Update` on each object.
- A unit decrements its countdown `+0x174`. Every activation sets the countdown to `(ptr >> 5 & 15) + 128` = 128..143 ticks.
- At 0 the unit leaves the hash: it falls asleep. The exception is a busy brain (`CUnitServer +0x174` / `+0x9b7` / `+0xb0c`
  set): then the countdown starts again.

Who activates objects:

- `CreateObjectFromDesc`, for kinds 6 / 7 / 8 / 9 (fires, traps, levers, active objects). They never sleep, because they are
  not units.
- `ReadSaveObjects`, for non-units and for units whose brain flag `+0x9b7` is set.
- `ActivateObject` 0x58D5D0, called by `CUnitServer::TakeHit` and by the AI: a unit that is hit or given an order wakes up.
- `ActivateObjectsAround` 0x58D3D0: in every `Tick`, around every party unit of every player, with a radius of
  `max(sight +0x904 * +0x294, life-sense +0x2a4) * 2 + 20` m; and 70 m around the entrance during the zone catch-up (2.4).
- `ActivateLogicSlot` 0x593FC0 (the script `InvokeAlarm`): the units without a player whose brain selects the slot.

A sleeping unit does not run `CUnitServer::Update` at all: no AI, no regeneration, no movement. A sleeping object keeps its
last replicated state.

In the menu (2), the scripted zones (3) and the camp (4) every object of `+0x12da0` ticks.

Two steps run in both branches: the sweep of removed objects (flag bit 0 -> `RemoveObject`) and the item update list
(`+0x12e48`, `vt[6]` = `RegenMana`).

What this means for a bot: a unit far from every hero is frozen until a hero's sight circle (x2 + 20 m) reaches its 16 m sector.

### 4.4 From descriptors to objects (`CreateObjectFromDesc` 0x5927C0, 10 callers) [V]

Descriptors are the parsed `.mob` nodes. `MobFile_ParseChunks` 0x481F00 maps each chunk to a class, a size and a ctor
[V, disassembly 0x481FA8..0x482113]:

| chunk | descriptor | bytes | ctor | kind +0x48 |
|---|---|---|---|---|
| 0xB000 | the object section; the sub-chunks below | | | |
| 0xB001 | `CObjectDesc` (plain objects; kind 9 is only built in code by `SpawnConsumableUnit`) | 0x8c | 0x46A5C0 | 1 |
| 0xAA01 | light (`CEffectDesc` vt 0x73C788) | 0x68 | 0x46D960 | 2 |
| 0xCC01 | sound (`CEffectDesc` vt 0x73C7B8) | 0x88 | 0x46DE70 | 3 |
| 0xDD01 | particle (`CEffectDesc` vt 0x73C758) | 0x5c | 0x46D520 | 4 |
| 0xBBBF0000 | torch / campfire (`CTorchDesc`) | 0xa0 | 0x46B210 | 6 |
| 0xBBAB0000 | magic trap (`CMagicTrapDesc` vt 0x73C650) | 0xd0 | 0x46B4A0 | 7 |
| 0xBBAC0000 | lever (`CLeverDesc` vt 0x73C6B0) | 0xa4 | 0x46BD40 | 8 |
| 0xBBBB0000 | unit (`CUnitDesc`) | 0x324 | 0x46C010 | 5 |
| 0xDDDDDDD1 | diplomacy: 0x1000-byte 32 x 32 int matrix + a CStringArray of side names | | | |
| 0xACCEECCA / 0xACCEECCB | the zone script, plain / scrambled (LCG `k = k * 0x343FD + 0x269EC3`, byte `k >> 16`, `ChunkFile::ReadBytesToString` 0x42C650) | | | |
| 0xABD0 | wind: vec3 direction (default 0, 1, 0), strength -> `SetWind(dir, min(strength, AppSettings DefaultWindForce g_0x79BE58))`, hour (default 14) -> `SetTime`, two more floats (0.2 / 0.6) read and unused | | | |
| 0xC000 / 0xD000 | markers: the parse returns 1 / 0 after them (default 1); `MobFile_Load` applies the diplomacy matrix only on 1 | | | |

Each descriptor reads its own sub-chunks (`ForEachChunk`). It is stored in a hash keyed by its NID `+0x18`. A second descriptor
with the same NID silently replaces the first; the first is leaked and never created.

`MobFile_Load` 0x481660 is called by `LoadMapObjects(mob, noScript)`. Its steps [V]:

1. Parse. On result 1: `PlayerRelations::Set(g_0x7C2BC4, a, b, m[a][b], applyToUnits = 1)` for all 32 x 32 pairs.
2. Only with the registry option `AutomaticQuantization` (`g_0x79BCF4` = AppSettings `+0x84`, default 0, read nowhere else):
   the complection (`+0x60` morph) of every kind-1 object (types other than 0x32..0x34) is grouped by the model name `+0x54`
   and snapped to the nearest of at most two centroids (`PointSet_ClusterCentroids(points, out, 2)`, `Vec3s_FindNearest`).
   This gives fewer distinct morphed meshes. The option is **0 in the running game** [V live], so this step never runs.
3. For each descriptor, in hash order:
   - kind 7: `+0x8c` = the trap's hostile mask (bit b set when `m[side +0x6e][b] == 2`), and `+0x94..+0x9c` = the position;
   - `CreateObjectFromDesc`;
   - kind 5 with a created object `+0x1c`: `Brain::SetMobLogics(unit brain, +0x90 logic slots, 5)`, except for the
     descriptor with NID 2 and model `unmoco2`;
   - the descriptor is released;
   - `Movie_PlayIntro` (the progress display) every `n / 5 + 1` descriptors.
4. Last, unless `noScript` is set, the script text is compiled into the zone VM `g_0x7C27D4` (= `+0x12874`).

`CObjectDesc` (0x8c bytes; ctor 0x46A5C0, chunk reader `CObjectDesc::OnChunk` 0x46AB20):

- `+0x18` id (the NID; -1 = allocate), `+0x1c` object, `+0x20` pos, `+0x2c` quaternion;
- `+0x3c` name: chunk 0xB004 OBJNAME, the editor name (for example "Human Kania Hunter F7-1000324");
- `+0x48` kind;
- `+0x4c` object name: chunk 0xB016, the object's script name. `CreateObjectFromDesc` gives it to the object as its name (the
  named hash `+0x12dd0`). It is empty in 56527 of the 56805 objects of the 200 shipped .mob files; examples of set names are
  "q1r.5" and "z0jq1.1" [V];
- `+0x50` type (the 0x3xxx creation key), `+0x54` model, `+0x58` prototype;
- `+0x5c`: chunk 0xB012. It is -1 in 7843 objects, another object's NID in 4959, and any number otherwise. It is only copied
  and written back, never used at run time [V for the data, I for the use];
- `+0x60` morph x3, `+0x6c` flag 0x20000, `+0x6d` dynamic, `+0x6e` side, `+0x70` / `+0x74` / `+0x78` specific strings.

`CUnitDesc` (0x324 bytes): `+0x90` five 0x4c-byte logic slots, `+0x20c` prototype, `+0x210` UnitProto (0xac), `+0x2bc` five
item name lists. The lists come from the chunks 0xBBBB0005 quest items +0x2bc, 06 quick items +0x2d0, 07 spells +0x2e4,
08 weapons +0x2f8, 09 armors +0x30c (structs.tsv) [V].

| kind | creates | registered in |
|---|---|---|
| 1 object, 5 unit, 8 lever, 9 | map object manager `vt[23](type, id)`; needs `+0x11d` (units) / `+0x11e` (objects). Then the names, the model, `vt[34](proto)`, `PackFullNetState`. Units: `SetPlayer(0)`, `SetSide`, a forced alarm mask from `PlayerRelations`, `Unit_ApplyPrototype`, `Unit_GiveProtoEquipment`, the quick items, `MobUnitStats_ApplyTo`, the six animation speeds from the units database (`+0x4b0`). Lever: `CLeverObject::SetParams(+0x8c)`. Then morph, position, rotation; `+0x6d == 0` -> flag 8 (static); `BuildFromAnimation(model)`; units `ResetOrdersAndStance` | all, dynamic, non-units (not 0x50), CollisionMap; kinds 8 / 9 also active; named when the .mob name (`CObjectDesc +0x4c`, copied to `+0x1a8`) is not empty; flag 0x20000 when `+0x6c` is set or the object has a name [V] |
| 2 light | effect manager type 0x4b (pos, `+0x14c`.. colour, `+0x158`) | effects |
| 3 sound / particle | type 0x48 (wave name `+0x58`; "Adding sound without wave name") or type 0x49 when `+0x84` | effects |
| 4 | type 0x4a | effects |
| 6 fire / campfire | like 1 plus a "campfire" spell cast (`CastSpellMulti`) at `+0x90` when the normal is upright, light emitter `vt[16..18]`, flags 2 / 4 | all, dynamic, non-units, active, CollisionMap |
| 7 magic trap | like 1 (static flag 8) + `CMagicTrapObject::SetParams(+0x8c)` | all, dynamic, non-units, active |

Object kind 0x39 is `CFakeUnit` (0x580 bytes, a `CUnit` with an old-style animation system at `+0x4E0`). Its model comes from a
3ds scene file through `CFakeUnit::LoadModelFromScene` 0x446C10 (path under `scenes\`; messages "Can't open file" and "Scene %s
have more then one top ..."), with one client figure per scene part. It is the only user of the 3ds importer (`Scene3ds_*`).
No shipped map places one [V, data]: the object type chunks (0xB003) of the 99 campaign maps and the 130 LostInAstral maps hold
only 0x32 (4857), 0x33 (5599), 0x34 (4715) units, 0x35 (93300), 0x36 (27613), 0x37 (2867), 0x3A (565), 0x3B (15) and 0x3C
(2025). No code asks the factory for kind 0x39 either. So `CFakeUnit` and the 3ds importer never run in the shipped game.

`CreateObjectFromDesc` also spawns the heroes (`SpawnPartyHeroes` 0x58EF20, `SpawnSingleHero` 0x5910A0) and the console unit
(`CWorldServer::SpawnConsumableUnit` 0x58ECE0: proto `st.tr.130`, model `unhuma`, type 0x3010). `CObjectDesc::Spawn` 0x46AFB0 and
`CUnitDesc::Spawn` 0x46C4D0 (the editor / script path) call it when `+0x1c` is 0.

### 4.5 Loading a zone, step by step [V]

```
CWorldServer::LoadZone(mpr, mob, zone)        0x595480      (called by Game_EnterZone, Session_EnterZoneFromParty / HostMpZone, SetZone, App_LoadMapAndScript)
  +0xe0 = 0; World_SelectProgressVideo(zone) 0x595080 (progres[1-4].bik by allod); Movie_PlayIntro (the loading screen)
  both files must exist (cwd or maps\) else 0
  World_LoadAIGraphStream(mpr, mob, stream) 0x596140: the AIGRAPH chunk (0x31415926) of the .mob, else "<mpr>.grp"   ("Can't load AIGrid")
  mob names cleared; DirtyRect::Flush; +0x100 = 0; +0x172 = 0; alarm slots cleared
  NewZone(mpr, mob, stream, fromSave = 0)     0x595C70
    mpr != +0x12d6c: CAIMap::Dtor + CAIMap::Load(maps\mpr) (terrain grid, materials, water, heights; pathfinding.md) ; +0x12d6c = mpr, +0x12d68 = ""
    stream non-empty: NavGrid_Read(+0x2468)   (the AIGRAPH)
    mob != +0x12d68: both GSWorld::Reset, PlayerRelations::Reset, RemoveAllObjects, cast list + effects cleared, +0x11e = 0 (objects come next), +0x11d = !fromSave
    mob == +0x12d68: ClearObjects, +0x11e = 1, +0x11d = !fromSave
    every CPlayer +0x130 = -1; +0x15c = 1; rain cleared (+flag 2)
    +0x11e or +0x11d: +0x12d68 = mob; LoadMapObjects(mob, +0x11d == 0) 0x596030   -> MobFile_Load 0x481660 -> CreateObjectFromDesc each, the .mob script compiled into +0x12874, diplomacy g_0x7C2BC4
                      not +0x11d: GSWorld::Reset(+0x12874) + PlayerRelations::Reset (the save brings them)
                      +0x11e: SeparateStaticObjects 0x5951A0
    fromSave: RemoveAllObjects + effects cleared (ReadSaveObjects re-creates the dynamic ones)
    +0x11d = +0x11e = 1
  +0x100 = 1; Flush; +0x172 = 1; +0x120 = zone; +0x160 = 0
```

`World_SelectProgressVideo` picks progres1.bik for the zones `g_0x78B0EC` = "gz1g" and `g_0x7905CC` = "bz7g" [V].

`UnloadZone` 0x5957E0 runs at every session change. It detaches and removes the players, sets `+0x15c = 0`, clears the loot
records and the mob names, sets `+0x172 = 0`, and resets both VMs, the relations, `RemoveAllObjects`, the casts and the effects.
Then `ReleaseRef60`, `+0x138 = 0`, `+0x12d64 = 0`.

`SetZone` 0x595B50 (script `Game_SetZone` 0x578730) is `LoadZone` followed at once by `UnloadZone` (only a check / warm-up).

`LoadWorldScript` 0x596350 reads the script section of a `.mob` into `+0x12874`, for zone records of kind 2. The section is
0xACCEECCB (scrambled -> `CString_Unscramble`) or 0xACCEECCA (plain).

### 4.6 Weather, time and the environment [V]

`UpdateEnvironment` 0x58CCD0 runs every 64 ticks and from `SetTime`. It does this:

- `+0x84 = NightFactor`.
- The random weather, only in a playable zone (`+0x12d64 == 1`):
  - mode `+0xdc` 1 / 2: every 10 ticks (`g_0x7C2DFC`) a 1/101 chance to start rain (`+0xe4 = 1 / 2`, strength 20 / 40,
    flag 2) and a 1/31 chance to stop it;
  - mode 3 (tornado): a `CEffectMoshka` lightning (effect kind 0x65) from a random grass / earth tile
    (`CAIMap::GetMaterialIndex` 1 / 3, not water) to a point 30..70 m away, when the height step along the path is below 1 m.
- Rain kind 1: a thunder flash every 20 ticks (`World_ScriptSpawnFlash` 0x578E30, `+0x13c`).
- `+0x88` = 0.9 while it rains.
- `vt[57]()` on every object.
- `BroadcastGameTime` in zone kinds 1 / 3.

Scripts call `SetRain` 0x58EE00 / `SetWind` directly. `SetTime` 0x58EEA0 / `SetTimeScale` 0x58EEE0 wrap the CWorld versions
and set flag 4 (msg 0x71). The client draws with the day-light tables, from the hour it receives
(`CWorldClient::LoadDayLightTable`, world-client-players.md).

### 4.7 Replication [V]

Join [V]: `AcceptPlayers` creates the player with `+0x130 = -1`. The first `ReplicateToPlayer` then does this and nothing else
in that tick:

1. `SendZoneState` 0x58C890 sends the msg 0x02 blob `{u32 tick - 1, mpr name\0, mob name\0, u32, ZoneExit records (count
   +0xf4), u32 +0xe0, the unit equipment hashes}`. The hashes come from `CUnit::BuildEquipmentTables` per unit and
   `UnitHashes_WriteSave`: one record per distinct look, with the unit ids that share it. A look is the prototype + the
   complection (3 x 10 bits) + the 7 worn and 4 weapon-slot item ids + the active weapon slot, or the texture names for
   non-humanoids.
2. `CPlayerServer::SetState4` (player state 4 = waiting for the client's 0x09).
3. `ResendItemValues` 0x66F080 (message 0x14 for every synced party item id of `CPlayer +0x114`).
4. `FlushSendStream`, and return.

The per-tick part runs only when `CPlayerServer +0x20 state == 1` and the map is loaded. Then, in each tick:

| flag / set | message | content |
|---|---|---|
| `+0x130 & 2` | 0x70 | rain kind byte, strength short |
| `& 4` | 0x71 | hour, rate (`GetHourAndRate`) |
| `& 8` | 0x72 | wind vec3 + strength |
| `& 0x20` | 0x73 | the water level records (`WaterLevels::Write` 0x6D4570, old name `Vec16Array_Write`) |
| `& 0x10` | 0x07 | two dwords (`CPlayerServer::SendMsg07_GameMode` 0x66F180, old name `SendMsg07`) |
| objects | 0x42 / 0x40 / 0x41 | `PtrArray_Diff(+0x50d8 known, wanted)`: untrack ids / creation records (`SendMsg40_Units`: id, kind, objectId, type == 0x50, position `+0xc4`, name `+0x1a8`, model, prototype, then the delta-coded state) / figure updates |
| effects | 0x52 / 0x50 / 0x51 | effects of `+0x12de8` whose `vt[19]` radius squared covers the view point: remove / full state (`+0xf8` stream) / delta (`+0x120` stream) |
| states 1 / 2 | 0x60 | `SendMsg60_PartyStatus` (low health / in combat) |

The wanted object set (the static array `g_0x7AFF48`) depends on the zone kind [V]:

- 1 (playable zone), the normal case. `g_0x79BE6C` is set by `Game_EnterZone` for every playable zone and by
  `Session_HostMpZone`, and it is never cleared. The set is:
  - the dynamic **non-unit** objects `+0x12db8` (type != 0x3b) within 100 m (squared distance < 10000) of the player's view
    point (`CPlayerServer +0x38 / +0x3c`; the client's 0x40 view-point message, `PlayerIn` and `SendMsg04_Position` update it);
  - the player's `visibleUnits` (`CPlayerServer +0x510C`);
  - every named object `+0x12dd0`;
  - for every unit of the player's `CPlayer +0x40 partyUnits`: the units within
    `max(sight +0x294 x sightMult +0x904, life-sense range +0x2A4) x 2 + 5` of it (`CollisionMap::FindUnitsNear`; the fields
    are those of the unit's `CUnitServer`).

  So units are replicated by what the party can sense, not by their distance to the camera.
- 1 without `g_0x79BE6C` (only before any `Game_EnterZone`): every dynamic object `+0x12da0` (type != 0x3b) within 100 m, or a
  unit owned by the player (`CUnit +0x24C == player`). None of the extras.
- 3 (scripted zone): every dynamic object except type 0x3b and flag 0x10000.
- 2 / 4 (menu, camp): the dynamic objects within 100 m.

Effects: every `+0x12de8` effect whose `vt[19]` radius r gives `distance^2 < r^2` to the view point (compared with the known set
`+0x50E8`).

In the playable zone, with a lobby alive and `partyMode == 0`, the party is sent again when the countdown `+0x5124` reaches 0
(`ResendParty`).

The tail runs even when the early checks fail:

1. `SendMsg60_PartyStatus` for player states 1 / 2, when a map is loaded.
2. In state 3: return 1 without flushing.
3. `SendMsg07_GameMode` when dirty bit 0x10 is set and the state is not 0 / 4.
4. `FlushSendStream`. A failed send returns 0, and the caller drops the player.

Other server -> client traffic:

- `BroadcastMsg0B` 0x58D340 (to the players that track an object);
- `SendMsg81_NamedValue` (named floats: `gtime`, the mercenary flags of `UpdateMercenaryFlags` 0x591800 / `OnMercenaryEvent`
  0x591DE0, `World_SetConstrCurrent` 0x578560);
- `SendMsg80 / 83_Party` (the party blob).

The inside of the senders is on [world-client-players.md](world-client-players.md).

### 4.8 The save body (`WriteSave` 0x597BD0 / `LoadSave` 0x596E70; mission.sav and `<zone>.sav`) [V]

All strings end with a NUL byte. Lists end with -1 unless noted. The container is `MpFile` (head 0x102, 2.5). The version
checks refer to the container version (`g_0x790260` = 0x74 in the shipped exe).

| # | content | notes |
|---|---|---|
| 1 | mob name, mpr name, zone name | `+0x12d68`, `+0x12d6c`, `+0x120` (also described in sav-format.md). The names are relative to `maps\`. `LoadSave(stream, mprOverride)` replaces the mpr name when one is given (gz6g frozen), and starts the loading video of the zone |
| 2 | wind 12 B, strength, nightFactor, 5 alarm slots x 16 B | = 100 bytes (the "128-byte header" of sav-format.md starts here) |
| 3 | tick, rainKind, rainStrength, hour, rate | `+0x64`, `+0xe4`, `+0xe8`. Read side: for version < 0x4c the rate is an int converted to the float (`fild`, 0x597164) |
| 4 | `+0x13c` lastThunderTick (version > 0x73), `+0x12d64` zone kind | = the two words at +120 / +124 of sav-format.md. +124 is 3 in `bz*` / `cz*` zones and 1 in `gz*` zones (the scripted / playable zone kind) [V] (disassembly 0x597DA5..0x597DCA). The reader stores them straight into `+0x13c` / `+0x12d64` (0x59714A / 0x59716E) |
| 5 | AIGRAPH patch | the `World_LoadAIGraphStream` of the files, patched against the live `NavGrid_Write` (`Stream_WritePatch` 0x4A4DA0: the long run of 0x00FF u16 values in sav-format.md) |
| 6 | object id table | `{id +0xc, kind +0x10, objectId +0x18}` for each dynamic object `+0x12da0`, then -1. `WriteSave` writes it inline, with the same loop as `WriteObjectIds` 0x5965F0 (which has no caller). `LoadSave` creates each object through the map object manager `vt[23]` and restores `+0x18` |
| 7 | effect, spell, item manager headers | `vt[10] Write` of `+0x48`, `+0x4c`, `+0x54` |
| 8 | objects | `WriteObjectNames` 0x596730: `{id, prototype / model name, the object's Write (vt[10]), u32 dirty mask}`, -1; read by `ReadSaveObjects` 0x596900 (names from version 0x59) |
| 9 | manager objects | `CBaseManager::WriteObjects` x3 (effects, spells, items): `{id (+ byte when id == -0x521), vt[10]}`, 0 |
| 10 | effect ids | the `+0x12de8` ids, -1 (`LoadSave` re-adds them with `MarkDirty`) |
| 11 | spell casts | `{1, CSpellEffect::Write}`*, 0 |
| 12 | StimulusMap, GSWorld (+0x12874), PlayerRelations | `StimulusMap::Write` 0x5CAFA0, `GSWorld::Write` 0x4C0F90, `PlayerRelations::Write` 0x4557F0 |
| 13 | weatherMode, caveFlag, water levels | `+0xdc`, `+0xe0`, count + 16-byte records (version > 0x4d) |
| 14 | item update ids | -1 |
| 15 | per player (manager order) | `CPlayer +0xfc` partyId; the party (`CParty::Write(+0x70, stream, 1)` 0x661C10 = the `.mp` body); dword `+0x100` (zoneKindCopy); the loose item ids of the CList `+0xe0` (looked up in the world's item manager), -1; byte `+0x108` godMode; the synced item ids of the CList `+0x114` (count `+0x120` + ids; read only for version > 0x54). Read side: version < 0x49 has one extra byte, < 0x46 an `ObjRefCArray` that is read and dropped; `+0x110 = tick`; then `SendMsg80_Party` + `CPlayerServer::SetInWorld(1)` |
| 16 | paused byte | `+0x6c` |
| 17 | item -> record links | `{item id, PartyItemLink id}` pairs, -1 (version > 0x54) |
| 18 | mob names | count + names (version >= 0x60) |
| 19 | loot records | count + `{unit id, lobby index, money, item count + ids}` (version > 0x6d; `LootRecord::ReadItems` 0x589CA0) |

Before reading, `LoadSave` does this:

- It zeroes `+0x138 mode` and `+0x160`. When a player manager exists, it sets both to 1 and calls `CPlayer::ClearAll` on every
  player (then every player's `+0x130 = -1`).
- `CAIMap::BeginBatch`, `+0x100 = +0x172 = 0`.

The map is rebuilt by `NewZone(mpr, mob, AIGRAPH stream, fromSave = 1)` ("CWorldServer::LoadSave() Can't load map" ->
FatalError). `Movie_PlayIntro` pumps the loading video between the blocks.

After reading, it does this:

1. It sets the zone name, applies `vt[32]` / `vt[31]` (rate, hour), `+0x100 = 1`, `CAIMap::EndBatch`, `+0x172 = 1`.
2. It frees stuck units [V, machine code 0x597825..0x5979CE]. It walks the object hash `+0x12d70` and keeps, in a local array,
   the ids of the units (`vt[12]` type 0x50) whose cell has no passable neighbour (`CAIMap::HasPassableNeighbour`). Then for
   each id:
   - a unit found by `FindUnitById` with an id above 100,000,000 (the player characters, ids ~1e9) is taken out of the
     collision map, moved to `CAIMap::FindNearestReachableCell`, put back (`AddObjectAndStamp`) and reset
     (`CUnitServer::ResetOrdersAndStance`);
   - any other id (a `.mob` unit) goes to `CWorldServer::RemoveObject`. So a map unit saved on a closed-in cell is deleted on
     load.
3. It calls `CBaseManager::ReleaseUnreferenced` (0x4048F0: Release on every object whose refcount is 0) on the four managers
   [V].

`Session_EnterZoneFromParty` runs the catch-up afterwards (2.4).

`WriteSave` starts with `BroadcastGameTime` in zone kinds 1 / 3 and `ReleaseUnreferenced` on the managers.

The limb-HP refill `ResetUnitEffects` 0x5956E0 runs only in `Session_SaveZoneToCurrent` (zone change). It does not run in
`WriteSave` itself, and not in `Session_SaveToSlot` (2.5).

The zone kind **is** saved (chunk 4) and restored into `+0x12d64`. `Game_EnterZone` writes the same value again through
`g_0x7C2CC4` after the load.

### 4.9 The stat scramble (`World_SetStatScramble` 0x5790E0, `World_XorStats` 0x5791C0) [V]

`main` calls it with 1 while the window is active and with 0 when it is not. It acts only when `g_0x79026C` changes.

On 1 -> 0 (the window loses the focus) a fresh key is drawn from the ISAAC pool `g_0x7A9D40` into `g_0x7AFECC`. The key is
XORed over:

- `CPlayer +0xc0` (money) and the dwords `+0x20..+0x724` of every hero record, for the players of the client player manager
  `g_0x7AF5F0`;
- the same for the server manager `g_0x7AFF98`, plus the `UnitStats +0x1e0..+0x8e4` (`CUnitServer`) of every tracked unit;
- `g_0x7C8300`;
- the party store records `g_0x7C82E0` (count `g_0x7C82E4`).

On 0 -> 1 the same key is applied again, which undoes it. So the live stats are plain while the game has the focus, and
scrambled with a random key while it does not (a measure against memory editors such as ArtMoney). An external tool must XOR
with `g_0x7AFECC` whenever `g_0x79026C == 0`. um.dll runs inside the process and sees plain values while the game has the focus.

### 4.10 Spawning the party's heroes (`SpawnPartyHeroes` 0x58EF20) [V]

Arguments: `(CPlayer* or 0, HeroRecord* CArray, arrival pos, arrival quaternion x / y / z / w, previous-state CArray or 0)`.
`PlayerIn` passes the exit centre and angle. The previous states are the 0x28-byte records that `DetachHeroes` left on a zone
change: `{unit id +0, pos[3] +4 (CUnit +0x1c), quat[4] +0x10 (CUnit +0x34), stanceWanted +0x20 (CUnit +0x268), weaponSlot +0x24
(CUnit +0x26c)}`. `DetachHeroes` writes them at 0x58FE55..0x58FEAF, one for each hero found in the zone, before the record is
refilled [V].

One script text is built: `WorldScript(` + one `AddObject( Heroes, GetObjectByID( "<id>" ) )` per hero + `)`. For each record
`i`:

1. A `CUnitDesc` is filled: kind 5, proto `+0x14`, model = record `+8` (the race figure mask, "unhuma"), morph = `+0x724`,
   dynamic, side 0, specific strings `+0xc` / `+0x10`, desc dwords `+0x90 = 4`, `+0xb8 = 0`, `+0xc8 = 1` (logic slot 0; step 3
   rebuilds the brain anyway).
   - For prototype type 0x32 (humanoids, `Units_GetProtoTypeByName`) the part list is the 16 body parts
     `hd bd hp hr lh1 lh2 lh3 rh1 rh2 rh3 ll1 ll2 ll3 rl1 rl2 rl3`. `hr` is replaced by `hr.%.2d` of the prototype's hair
     index (`UnitProto +0x10`; 1 when the prototype is missing; the part is dropped when the index is -1).
   - NID = the record id `+0x1c`. An existing object with that id is removed first (`RemoveObject`).
2. Position: when a previous state has the same id, its position and rotation are kept. Otherwise the rotation is the arrival
   quaternion, `a = 2 acos(..)` is its angle (negated when `w / |v| < 0`), and
   `pos = arrival + i * 1.2 * (cos(a + pi), sin(a + pi), 0)`. So the heroes stand in a line 1.2 m apart, behind the arrival
   point.
3. `CreateObjectFromDesc`. Then on the unit: `Brain::ClearLogics`, a new `AiLogicPlayer` (0x24), `Brain::ClearOrder`; out of
   the collision map, `CAIMap::FindNearestReachableCell(unit, arrival pos)`, back in; `CUnit::SetPlayer(player)`; `vt[61]`
   (display name `+0`); `SetField438(+0x780 battle button)`; `ResetServerSpecificSlots`; `vt[35]` (stats `+0x20`);
   `DropAllItems`.
4. Items. Each one is cloned through the world's `vt[24] CloneItem`, with a `PartyItemLink` (`+8` = the record item's id) at
   clone `+0x1c`:
   - weapons `+0x730` -> `AddWeaponSlotItem`;
   - senses: `vt[25](0)`;
   - armour `+0x750` -> `EquipArmor`;
   - belt `+0x740` -> `AddQuickSlotItem`, with the count `+0x48` copied and **`+0x28 = +0x2c`** (the clone's charge is refilled
     to its maximum);
   - spells `+0x760` -> `AddSpellSlotItem`.

   Then `vt[37]()`, `vt[33](0)`, `SetProto2ByName(+0x18)`.
5. Stance and weapon:
   - zone kind 1 (and not the intro below): `stanceWanted = +0x770`;
   - with a previous state: its stance. It is set at once with `SetStanceBoth` when the cell is passable for class 1; otherwise
     it is only the wanted stance;
   - `ResetOrdersAndStance`;
   - zone kinds 1 / 3: `weaponWanted = +0x774`;
   - with a previous state and zone kind != 3: its weapon.

After the loop, in zone kind 1, every hero whose record has a follow target `+0x77c > 0` gets `AiLogicPlayer::SetLeader(that
unit)`.

**The intro.** The conditions: the terrain name starts with "zone1" (case-insensitive), the arrival point is within
`sqrt(300)` = 17.3 m of (54, 138) (z counted from 0), and the server mode is not 2. Then the script also gets
`PlayAnimation(GetObjectByName( "hero" ),"uspecial25")` (the new-game wake-up), and the record stance is not applied.

The text is compiled into the zone VM `+0x12874` only when a player was given.

### 4.11 The multi-target cast (`CastSpellMulti` 0x58E850, 12 callers) [V, disassembly 0x58E874..0x58E954]

Arguments: `(CSpell*, caster or 0, caster pos, target object or 0, target point, quiet)`. The spell side is spells.md 4.3.

1. Nothing at all happens in three cases:
   - the spell is null;
   - there is a caster and the zone kind `+0x12d64` is not 1 (the camp, the menu and the scripted zones only take casts
     without a caster: scripts, traps);
   - the spell kind (`CSpell +0x18 >> 16`) is 0x15 possession, 0x1B link or 0x24 charm. These three are refused for every
     caller, with or without a caster. This is the shipped engine's lock on the three spells; SpellAddon's
     `possessioncharmlink=1` lifts it (docs/SpellAddonInfo.en.md).
2. When `flags +0x3c & 0xffff == 0` (no target filter) and `targets +0x38 < 2`: one `CastSpell(spell, caster, pos, target,
   point, quiet)`.
3. Otherwise:
   - The caster's `CPlayerServer` is looked up (`caster +0x24c -> +0x20`; 0 for monsters).
   - A point-target spell (`0x20000000`) without `ic` (`0x20000`) is first cast once on the given target / point (count - 1).
   - The candidates are `CollisionMap::FindUnitsNear(centre, range +0x34)`. The centre is the caster's position (or the given
     position when there is no caster).
   - A given unit target (type 0x50) is moved to the head of the list.
4. While the count is above 0:
   - Dead units (`vt[55]() != 0`) are dropped from the list.
   - The given target is taken at once when it is still there; otherwise the unit nearest to the target point. When none is
     left, the loop stops. The picked unit leaves the list.
   - With a caster, the unit must be known to it. For a player caster: in its visible array `+0x510c`. For a monster: in its
     `CUnitServer +0xa94` list, or else bit `caster side +0x250` is set in the relation row of the candidate's side
     (`PlayerRelations +0x12c64`). Without a caster there is no test.
   - Then `CUnitServer::ComputeCastTarget` and `CSpell::IsValidTarget` must pass, and `CastSpell` runs on the unit
     (count - 1).
   - A refused candidate costs nothing: the next nearest one is tried.

### 4.12 Experience (`GiveExperience` 0x5911C0) [V]

Arguments: `(CPlayer* or 0, xp)`. xp 0 does nothing. Callers: `CUnitServer::TakeHit` (kills, combat.md 4), the script
`QuestComplete`, the lobby player events.

- **A player is given.** The live (`vt[55]() == 0`) units of kind 0x32 (humanoids) in the player's party-unit hash
  `CPlayer +0x40` share the xp equally: `share = xp / n`. Each one gets `CUnitServer::UpdateStatsFromPlacement(share)` on the
  live unit and `UnitStats_AddExperienceScaled(share)` on the `HeroRecord` with the same id (`CParty` records `+0xa0`, count
  `+0xa4`). Then `SendMsg15_PartyExperience(share)` is sent once. Dead heroes and non-humanoid party members get nothing.
- **No player** (the online credit). Only players that have a connection `+0x20` and exactly one hero (`+0xa4 == 1`) whose unit
  is alive take part. The hero's weight is `w = sqrt(UnitStats +0x700 accumulator + +4 experience)`;
  `total = max(sum w, 0.01)`; the share is `xp * w / total`. The shares add up to xp, and a more experienced hero gets more.
  The live unit and the record are updated as above. Every connected player receives
  `SendMsg18_UnitExperience(share, unit id)` for every hero.

### 4.13 Mercenary briefing flags (`UpdateMercenaryFlags` 0x591800, script `RecalcMercBriefings`) [V]

For every player and every mercenary `i = 1..10`, the function computes the briefing switches that the camp dialogs test. It
sends them with `SendMsg81_NamedValue`. The names are formatted in the disassembly 0x5918D5..0x5919B8, where `%s` is the string
`merc<i>`: `b.merc<i>.n1_<i>`, `n2`, `n3`, `n8`, `n9`, `n10`, `n11` (all `b.merc<i>.nK_<i>`) and `amerc_<i>`.

Inputs:

- the player's named floats (`CPlayer +0xc4`);
- whether a party record has the id `String_HashCI("merc<i>")`. The record id is the hash of the hero's key name, so a
  mercenary's `HeroRecord +4` is "merc<i>";
- `others` = the player's live heroes - 1;
- `home` = the current zone `+0x120` equals merc i's base (table `g_0x7907AC`: 1 bz1g, 2 bz1g, 3 bz2g, 4 bz6g, 5 bz8k, 6 bz8k,
  7 bz14h, 8 bz14h, 9 bz9k, 10 bz14h).

| state | sent |
|---|---|
| always first | n11 = 0 |
| in the party, n10 == 0 | n8 = n1 = n3 = n9 = 0, n2 = home |
| in the party, n10 != 0 | n8 = n1 = n2 = n3 = n9 = 0 |
| not in the party, n10 != 0 | n8 = n1 = n2 = n3 = n9 = n10 = 0 and amerc = 0 (n10 is a one-shot reset) |
| not in the party, amerc != 0, n8 == 1 | n1 = n2 = n3 = n9 = n10 = 0 |
| not in the party, amerc != 0, others < 2 | amerc == 1: n1 = 1, else n3 = 1; the other of n1 / n3, n8, n2, n9 = 0 |
| not in the party, amerc != 0, others >= 2 | n9 = 1 (party full: 3 live heroes), n1 = n3 = n8 = n2 = 0 |
| not in the party, amerc == 0, n8 != 1 | n11 = 1 |

Each switch enables the camp dialog of the same name: the text section `briefing nK_<i>` of texts.res [V, data]. The English
titles for merc 1, Rowdy, are:

- n1 "Take Rowdy on": the first hire;
- n2 "Leave Rowdy in the village": he is in the party, and the party is at his base;
- n3 "Take Rowdy back": a hire after he was left behind (amerc != 1);
- n8 "Meeting the soldier": the first meeting, his introduction;
- n9: the refusal when the party already has three heroes;
- n10 "Say goodbye to Rowdy": the hero leaves alone; it also clears amerc;
- n11 "Sorry, but I am busy now!": not available yet (amerc == 0).

### 4.14 Briefing completion (`OnNamedEvent` 0x592090) [V]

Arguments: `(player index, "a.b.c")`. Called from `DialogScreen::EndBriefing` and `CPlayerServer::OnMsg_NamedEvent` (the
client finished a briefing / dialog line). With a lobby alive it only calls `Lobby_SendNamedEvent(b)`, when the name has three
dot-separated parts. Otherwise:

1. A name with three parts gives the `Briefing` record of `b` (`StringHash_GetOrInsert(g_0x7C87D4)`, data-sound.md 4.2). An
   unknown name gives no record.
2. For the player with that index: first `OnMercenaryEvent(player, name)` 0x591DE0. Then, with a record:
   - `GiveExperience(player, exp +0xc)` when the value is not zero (4.12: split among the live humanoid heroes);
   - `CParty +0x50 money += money +0x10`;
   - the item names of `+0x14` are created (`CItemManager::CreateItemByName`) and given in one `CPlayer::AddItems`;
   - the names of `+0x20` are created; **only when the item is a quest item (type 0x14)**
     `CPlayer::RemoveQuestItemById(player, item +0x4c)` runs; then the item is released. Other item kinds in a "remove" list
     remove nothing;
   - the names of `+0x2c` and `+0x44` -> `SendMsg81_MaxValue(name, 1)` (raised to at least 1; a 2 stays 2);
   - the names of `+0x38` and `+0x50` -> `SendMsg81_NamedValue(name, 2)`.
3. Always (player found or not): the text
   `WorldScript( GSSetVar( <index>,"<a.b.c>",2 ) #OnBriefingComplete( <index>, "<a.b.c>" ) )` is compiled into the zone VM
   `+0x12874`. In zone kind 3 (bases) the VM is then ticked five times at once.

### 4.15 Looting a body (`LootUnit` 0x5942D0) [V]

`(unit, CPlayer*) -> bool`. items.md 6 has the drop rolls.

- No player, or a unit that still has a player (`CUnit +0x24c`) and is alive: return 0.
- Unit flag `+8 & 0x20000000` clear: `CHoover::CollectUnitLoot(world, unit, items, ..., money)` (0 -> return 0). With a lobby
  alive, the quest items (type 0x14) of the haul go to player index 0 (the host) through their own `AddItems`. The looter gets
  `+0xc0 money += money` and `AddItems(rest)`. The function returns 1 when an item or money changed hands.
- Flag set (the body was looted for someone else): the first loot record `+0x12e60` with the unit id `+0xc` is handed over
  whole (money + items) to whoever loots now, and freed; return 1. No record: return 0.

`LootUnit` itself does not compare the record's lobby index. The owner check is done earlier [V]: every pick-up order passes
`CUnitServer::ExecuteCombatOrder` -> `IsAggroTarget` -> `HasLootRecordFor` (lobby index == the looter's, or -1). So another
player's order on the body is dropped (bugs.md #4, refuted).

## 5. Resource files (CResourceBase / CResourceFile / CMappedResource / CMappedFile / CObjectManager) [V]

The `.res` layout is in res-format.md: a 16-byte header `{magic 0x019CE23C, entry count, table offset, names length}`,
0x16-byte entries and a names block.

Three readers share the base part (vt 0x743324, 0x24 bytes: the header at `+4..+0x10`, `+0x14` entries, `+0x18` names,
`+0x1c / +0x20` the acceleration table). Its functions:

- `FindEntry` 0x674850 hashes `sum(tolower(c)) % entryCount`, then walks the `+0` chain and compares the length and the name
  (case-insensitive);
- `ListFiles` 0x674AC0 (wildcards);
- `CreateAccelTable` 0x674910 (a fixed index -> entry table; "Index out of range / No entry");
- `Reset` 0x674810.

The readers:

- `CResourceFile` (vt 0x743320, 0x34 bytes; its functions are still named `CResourceBase::Ctor / Close / OpenFile / CloseFile /
  Read / Seek`). A Win32 `mmio` reader. `OpenFile(name, out size)` 0x6744C0 prefers a **loose file of that name on disk**
  (mmioOpen into `+0x30`). Otherwise it seeks the archive handle `+0x24` to the entry. `Read` / `Seek` are relative to the
  entry. The sound system uses it (`CSoundManager::Init`, `CMusicSystem::StartStream`, `Mp3Stream_ReadCallback`).
- `CMappedResource` (vt 0x7432E0, 0x58 bytes; 0x671280..0x672190, net module):
  - `Open(path, writable)` reads the header and the tables with CRT file I/O (`+0x24` handle);
  - `Attach(data)` works on a memory image (`+0x28` base);
  - `OpenFile(name, out size)` returns a cached buffer (name hash `+0x44`, pointer hash `+0x30`, refcount `+0x14` of the
    entry), read from the file or pointing into the image;
  - `CloseFile(buffer)` drops the refcount, and writes the buffer back when `+0x2c` (writable) is set;
  - `FreeEntries` 0x672040;
  - slot order: 0 dtor, 1 Open, 2 Attach, 3 Release, 4 nop, 5 OpenFile, 6 CloseFile, 7 FreeEntries [V, vtable dump].

  `CMappedResource2` (vt 0x743300, 0x6c bytes) adds a `CMappedFile` at `+0x58`, and a `FindEntry` 0x6725E0 that returns
  `view + offset` (no copy). It is the memory-mapped variant, used for `database.res`, the registries and `aiinfo.res`.
- `CMappedFile` (0x10 bytes: file, mapping, view, size): `Open` 0x675770 (`FILE_FLAG_NO_BUFFERING` when the sector size divides
  the page size; "Too large" over 2 GB), `Close` 0x6756D0, `Flush` 0x675A50 (sets the write time).
- `CObjectManager` (vt 0x743338, 0xbc bytes) is the base of CMapObjectManager, CItemManager, CTextureManager and
  CMaterialManager. It keeps a vector of opened archives at `+0xb0..+0xb8` (`{std::string name, CMappedResource*}`). Its slots
  [V, vtable 0x743338 dump]:
  - 16 `OpenProtoResource(name)` 0x675050: appends and opens a new archive (returns 1 when it is already open);
  - 17 `CloseProtoResource` 0x675200;
  - 18 `ClearProtos` 0x675340;
  - 19 `OpenFile(name, out size)` 0x675440: the first archive that has the file. `CFigureManager` loads `.fig` / `.ani` /
    `.lnk` through it;
  - 20 `CloseFile(buffer)` 0x675490;
  - 21 `HasFile(name)` 0x6754E0;
  - 22 `FreeCachedFiles` 0x675530.

## 6. What is not known

Nothing on this page is open.

## 7. Corrections to earlier notes

History of this page:

- It was first written 2026-10-27.
- 2026-11-01: script-vm.md showed which code compiles into which VM. The `+0x12A6C` row of 4.1 was fixed to match (see the
  table below).
- 2026-11-02, the T3 pass (log in [evidence/t3-settled.tsv](evidence/t3-settled.tsv)) settled these questions. The facts are
  now in the main text:
  - the zone record kinds come from the `#zone` type word; the zone counts of the game's map.txt / map-lmp.txt (2.3);
  - the hour formula `fmod(tick * timeScale + timeBase, 24)` (section 1); the save dwords at +120 / +124 are `+0x13c`
    lastThunderTick and the zone kind `+0x12d64` (4.8 chunk 4);
  - `+0x12e00 staticObjectStream` is read by the client through the absolute address 0x7C2D60, and a remote client builds the
    same stream in its own process (4.1). This explains "the client loads them from the same `.mob`" of section 4;
  - `CWorld +0x5c` is a dead `RefHolder` placeholder; `+0x60` is the `RefListPair` of the game streams (section 3);
  - the `CObjectDesc` fields `+0x3c`, `+0x4c`, `+0x5c`, the `CUnitDesc` item lists (4.4) and `ZoneRecord +0x30` = the
    `#sky cave` flag (2.3);
  - the zones that get progres1.bik (4.5);
  - the `MpFile` call conventions (2.5).
- 2026-11-03: deep read of the `CreateObjectFromDesc` registrations (4.4), the join and the wanted object set of replication
  (4.7) and `Campaign_AdvanceMission` (2.6). The `CFakeUnit` map data was counted (4.4).
- 2026-11-06, the T5 deep read: the last open items were settled. They are the `LoadSave` stuck-unit fix-up (4.8), the
  previous-state records (4.10), `Quest +0x10` (data-sound.md 4.1: never read, 0 in all shipped quests), the loot owner check
  (4.15, bugs.md #4), the mercenary dialogs (4.13) and why `bz7g` is kept (2.5). The same round read the end of the session
  request (2.2), the `Tick` radius select (2.1), `Session_HostMpZone` (2.6), the database resets and `ParseQuestReg` (2.7),
  `RemoveObject` (4.2), the chunk table (4.4), `SpawnPartyHeroes` (4.10), `CastSpellMulti` (4.11), `GiveExperience` (4.12),
  `UpdateMercenaryFlags` (4.13), `OnNamedEvent` (4.14) and `LootUnit` (4.15). A live check confirmed the zone catch-up (2.4).
  The limb-HP note of 2.5 was corrected ([evidence/t5-bug-checks.md](evidence/t5-bug-checks.md) 7).
- 2026-11-06: the "same as previous image" shortcut of `MpFile::WriteContainer` was a misreading (machine code
  0x579C29..0x579D81). The function checks its own compression instead (2.5).
- 2026-11-07: a live check showed that `AutomaticQuantization` is 0 in the running game (4.4).
- Round T7: the database reset functions and `ReleaseUnreferenced` were renamed (table below).

| file | wrong | right |
|---|---|---|
| flows.md "Session driver" | `Game_SessionTick` is the per-frame session driver | it only handles a pending `SessionRequest` (kind != 0) once per frame; the per-frame work is in `main` + `CWorldServer::Tick` / `CWorldClient::Tick` (2.1) |
| functions.tsv 0x589ED0 | `GSWorld_Ctor` "construct the full game world object" | it is `CWorldServer::ctor` (vtable `vt_CWorldServer`, `CWorldServer::Reset`); `GSWorld` is the script VM embedded at +0x12874 / +0x12a6c |
| functions.tsv 0x58DCD0 | "day change (0x6D44E0 on +0x70) -> flag 0x20" | `WaterLevels::Tick`: flag 0x20 (msg 0x73) while a water level animates |
| functions.tsv 0x58D670, 0x58B750, 0x58CCD0 .. | "+0x12d64 = the game / net mode (1 / 3 / 4)" | +0x12d64 is the zone kind `g_0x7C2CC4` (1 playable zone, 3 scripted zone, 4 camp): the branches are live, not multiplayer leftovers (2.3, 4.3) |
| game-memory.md "Game speed and time" | +18.4 ticks/s vs "15 ticks a second measured with spell durations: another clock" | one clock: `CWorldServer +0x64` at 55 ms; the game hour is 900 ticks (rate 60), the day 19.8 min; 0x7AF624 is `CWorldClient +0x6c paused`, 0x7AFFC4 the server tick |
| game-memory.md "The current map" | 0x7C2CC8 / 0x7C2CCC are "game strings rewritten in place" | they are `CWorldServer +0x12d68` (the .mob name) and `+0x12d6c` (the .mpr name) of the global world `g_0x7AFF60`; 0x7C2CC4 just before them is the zone kind (`+0x12d64`); 0x7AFE90 is `SessionRequest +0x70` = the request party's zone name (`CParty +0x68`) |
| sav-format.md "The 128-byte header" | +100 "a game time (when the zone was last left?)", +104 "0 or 2", +108 "0 or 40" | +100 = `CWorldServer +0x64` tick, +104 rain kind, +108 rain strength, +112 hour, +116 rate; the "variable part starting with 0x00FF" = the AIGRAPH patch stream (4.8) |
| sav-format.md | "the party's units" are re-created from mission.sav | yes, and `scenario.sav`'s copy is only re-applied when the zone record kind is 1 (camp); confirmed by `Session_LoadSaveSlot` |
| structs.tsv CWorldServer +0x2838 stimulusMap | a separate field | it lies inside the embedded `CAIMap +0x170` (+0x26c8); drop it when the +0x170 row is merged |
| multiplayer-protocol.md 0x02 (server -> client) "unknown" | | the zone state blob (4.7); 0x70 / 0x71 / 0x72 / 0x73 = rain / time / wind / water levels |
| items.md / spells.md "CWorldServer::CloneItem" | | unchanged; note that the regenerating clone goes to `+0x12e44` whose entries tick in `TickActiveObjects` |
| world-server.md 2.4 / summary (T5 deep read 2026-11-06) | visited flag `z.<zone>`, last visit `<prefix><zone>`; catch-up `clamp(gtime - last, 0, 1000)` ticks | the variables are `zs.<zone>` (= 1) and `zt.<zone>` (= gtime); catch-up `min(1000, (gtime - zt) * 100)` ticks: 100 ticks per game hour away (x87 `fmul 100.0` at 0x57A506) |
| world-server.md 2.1 / 4.3 | activation radius `min(sight x mult, life-sense) * 2 + 20` | `max(...)`: the branch-free select at 0x58E0A5..0x58E0D0 keeps the larger value (as the replication radius already said) |
| world-server.md 2.5 | `scenario.sav` = UI stream, camera, party store; every visited zone file is copied | order = party store, `CInterface` save state, embedded UI stream, camera (writer and reader agree); only zones of the current allod (and `bz7g`) are copied, the others lose their `zs.` flag |
| world-server.md 4.8 | `ResetUnitEffects` runs before every save; "the zone kind itself is not saved" | `ResetUnitEffects` is called only by `Session_SaveZoneToCurrent` (a slot's `mission.sav` keeps the units as they are; the function refills limb HP, it does not drop spell effects); the zone kind is written and read back into `+0x12d64` (0x59716E) |
| world-server.md 4.8 row 15 | per player: `+0xfc`, party, tracked items, byte `+0x108`, (`+0x120`), list `+0x118` | `+0xfc`, party, dword `+0x100`, loose item ids of the CList `+0xe0`, byte `+0x108` godMode, the synced id list `+0x114` (count `+0x120` + ids) |
| world-server.md 4.4 | 0xAA01 = objects (0x68) | 0xAA01 = light descriptors (0x68, kind 2); objects are 0xB001 (`CObjectDesc` 0x8c); 0xCC01 sound 0x88, 0xDD01 particle 0x5c, 0xBBBF0000 torch 0xa0 |
| world-server.md 2.3 / 2.6, functions.tsv 0x57BDF0 | `SetRestrictFlag(record +0x30)` | `SetCaveFlag` 0x58CC70 (`#sky cave`); `Session_HostMpZone` also renames every exit target to "MPGame1" and loads the quest `.mob` only with a live lobby server |
| spells.md 4.3 | possession 0x15 / link 0x1B / charm 0x24 "need zone kind 1 or no caster"; "an explicit unit target gets the first cast" | `CastSpellMulti` refuses those three kinds for every caller, and the zone-kind-1-or-no-caster rule applies to every spell (disassembly 0x58E874..0x58E8B2); the extra first cast is for point-target spells without `ic`, at the point; the given unit is only put first in the nearest-first list (4.11) |
| data-sound.md 4.1 (Quest) | exp `+0xc` int, money `+0x10`, zone index `+0x14`, order `+0x18` | `ParseQuestReg` stores exp `+0xc` and money `+0x14` as floats, zone index `+0x18`, order `+0x1c`; `+0x10` (tag 2) stays 0; the quest log reads `+0xc` / `+0x14` as floats (2.7) |
| data-sound.md 4.2 (Briefing) | exp / money int; available zones set `z.<zone>` = 2; remove items "released from the party" | exp / money floats; `+0x2c` and `+0x44` names are raised to 1 (`SendMsg81_MaxValue`), `+0x38` / `+0x50` set to 2; the remove list removes only quest items (type 0x14) (4.14) |
| gs-functions.md 0xD2, modules.md 0x591800 | merc flags `b.<zone>.nK_%i` | `b.merc<i>.nK_<i>`: the `%s` is the string `merc<i>` (4.13) |
| items.md 5 / structs.tsv HeroRecord +8 | `+8` class ("Hero") | `+8` = the race model's Mask Name (figure stem "unhuma"; `InitHeroFromProto` copies `UdbRaceModel +0xe8`), used as the hero unit's model by `SpawnPartyHeroes`; `+4` is the hero key name hashed into the id (mercenaries: "merc<i>", 4.13) |
| structs.tsv UnitProto +0x108 / +0x114 | bloodKind / hitEffectFlag | the end-of-storage words of the spells (`+0x100`) and wears (`+0x10c`) vectors; blood / cast type are `UdbRaceModel +0x108 / +0x114` |
| world-client-players.md day light | a third section "(sky / fog)" | the section is named "sky"; keys `hourNN` must be ascending, each interpolated from the previous key, hours after the last key keep old values |
| world-client-players.md Update | "print colours re-lit from the lights" | only the blood prints are relit (grey of the max luminance: the sun at the camera ground point, then every non-sun light whose radius covers the print) |
| functions.tsv 0x57CD60 / 0x57CE80 / 0x57D340 | `Session_DtorMembers`, `DbGroup2_Dtor`, `DbGroup3_Dtor` (session / "database group" dtors) | `PerksDb_Reset` (g_0x7AF268), `SpellsDb_Reset` (g_0x7C8510), `ItemsDb_Reset` (g_0x7C86D8): in-place dtor + empty ctor before each Load (T7 g11) |
| functions.tsv 0x589240 / world-server.md 2.6 | `Sort_IntroLoop` | `Sort_FinalInsertionSort` (std::sort's final pass; the partition loop is `Sort_IntroLoopRecursive` 0x589160) |
| functions.tsv RefPairList clear / remove / dtor (0x571F10, 0x598EF0, 0x598F40, 0x599C70, 0x599CC0, 0x599D60, 0x59A050, 0x59C810) | "releases both refs of every node" | one ref per cell (MFC DestructElements with count 1; the classes serialize one 4-byte pointer per cell) |
| functions.tsv 0x59AAA0 UnitHash44c_Clear | "0x30-byte nodes back to the pool g_0x79B238" | cells go to g_0x79B230 (the 0x19..0x20-byte class) |
| functions.tsv 0x578C40 | `World_ApplyVariableTable` "applies a table" | `World_CollectVariablesByPrefix`: reads the named variables starting with a prefix into an out map (StringFloatMap_CollectPrefix) |
| functions.tsv 0x4048F0 | `CBaseManager::ReleaseAllObjects` "release every object" | `ReleaseUnreferenced`: only the objects whose refcount +4 is 0 get refcount 1 + vt[4] Release (4.8; t7 2026-11-06) |
| world-server.md 4.1 `+0x12A6C` row | `SpawnPartyHeroes` / `OnNamedEvent` use the console VM `+0x12A6C` | they compile into the zone VM `+0x12874`, like `CTrapObject::Update`, `MobFile_Load` and `LoadWorldScript`; only the console (`WorldScript_Execute`) and `World_ScriptSpawnFlash` use `+0x12A6C` (script-vm.md 1, 7 and its corrections) |
| world-server.md 3 `+0x5c` row | the local "loopback" net holder; `AcceptPlayers(this, +0x5c)` takes the local player's stream from it [I, 2026-11-03] | a dead placeholder: its reference is never set after creation, slot 5 is a bare `ret`, and `AcceptPlayers` moves a null reference (T3) |
| world-server.md 2.3 | `+0x12d64` read as a dead "net mode" (the decompiles show `f_0x12D64` only being read); `SetCaveFlag` once called SetRestrictFlag | it is the zone kind, written through the global `g_0x7C2CC4` (2.3) |
| world-server.md 2.4 | `CWorldClient::CreateHeroUnits` 0x5699C0 | 0x566F70 (functions.tsv, world-client-players.md, items.md); 0x5699C0 lies inside no function of functions.tsv (between `CWorldClient::ToggleWireframe` 0x569970 and 0x5699E0) |
| world-server.md 2.4, 4.7 (names) | `CPlayerServer::EnterWorldOnce` 0x671060, `Vec16Array_Write` 0x6D4570, `SendMsg07` 0x66F180 | the functions.tsv names: `CPlayerServer::OnMsg09_Ready`, `WaterLevels::Write`, `CPlayerServer::SendMsg07_GameMode` |

## 8. Function index (addresses)

Session: `Session_ProcessRequest` 0x57C700, `Game_EnterZone` 0x57C460, `Session_EnterZoneFromParty` 0x57A060,
`Session_SaveZoneToCurrent` 0x57A780, `Session_LoadSaveSlot` 0x57ABA0, `Session_SaveToSlot` 0x57B3B0 (wrapper 0x581610),
`Session_ReadMissionSave` 0x579E60, `Session_WriteMissionSave` 0x579FB0, `Session_HostMpZone` 0x57BDF0, `Session_SetMapName`
0x57ED60, `SessionRequest::RequestMpMapChange` 0x57EE10, `Session_RequestMapChange` 0x578AC0, `SessionRequest::ctor` 0x578460,
`SetLoadSave` 0x5816D0, `SetEnterZone` 0x581700, `SetLeaveToLobby` 0x581730, `SetHostZone` 0x581760, `Clear` 0x5816C0,
`Session_StartNewGame` 0x57BD10, `Session_LeaveGameToMenu` 0x579420, `Session_PlayRecordedStream` 0x5793E0,
`MpFile::ReadContainer` 0x579830, `MpFile::WriteContainer` 0x579B80, `Dir_CreateAndClear` 0x57AAB0, `Databases_LoadAll` 0x57CB50,
`Databases_Reload` 0x57DEE0, `Lobby_StartServerOrClient` 0x57E740, `Lobby_ResetMpGameState` 0x57F280, `Lobby_IsAlive` 0x57F440,
`Campaign_AdvanceMission` 0x5800C0, `World_SetStatScramble` 0x5790E0, `World_XorStats` 0x5791C0, `Game_SetServerPaused` 0x578D10.

CWorld: `ctor` 0x55EAB0, `CreateManagers` 0x55EE40, `Done` 0x55F8E0, `dtor` 0x55EC80, `SetTime` 0x55FB30, `SetTimeScale`
0x55FB50, `GetHourAndRate` 0x55FBD0, `IsNight` 0x55FC10, `NightFactor` 0x55FC50, `SetWindFields` 0x55FCB0, `CloneItem` 0x55E940,
`FindUnitById` 0x55FB00, `CWorld::ResetNetDriver` 0x55F410, `ReleaseRef60` 0x55F890, `World_MapPath` 0x55E990, `World_MapFilePath`
0x595BA0, `WaterLevels::Serialize` 0x560200, `WaterLevels::SetTarget` 0x6D4410, `WaterLevels::Tick` 0x6D44E0.

CWorldServer: `ctor` 0x589ED0, `Init` 0x58AE10, `Done` 0x58B020, `Reset` 0x58B600, `ClearObjects` 0x58B250, `ClearEffects`
0x58B150, `dtor` 0x58AAD0, `Tick` 0x58DFF0, `Update` 0x58DCD0, `TickActiveObjects` 0x58D670, `ActivateObject` 0x58D5D0,
`ActivateObjectsAround` 0x58D3D0, `ActivateLogicSlot` 0x593FC0, `AcceptPlayers` 0x58DAF0, `SetMode` 0x58DC90, `SetPaused`
0x5942C0, `ReplicateToPlayer` 0x58B750, `SendZoneState` 0x58C890, `SendPlayerPosition` 0x58CBB0, `WriteUnitHashes` 0x58C4F0,
`FlagAllPlayers` 0x58B6D0, `BroadcastGameTime` 0x58D280, `BroadcastMsg0B` 0x58D340, `UpdateEnvironment` 0x58CCD0,
`SetWeatherMode` 0x58CC80, `CWorldServer::SetCaveFlag` 0x58CC70, `SetRain` 0x58EE00, `SetWind` 0x58EE20, `SetTime` 0x58EEA0,
`SetTimeScale` 0x58EEE0, `GetHeight` 0x594220, `GetSurfaceHeight` 0x58A390, `FindObjectById` 0x593AA0, `FindPlayerById` 0x594180,
`CreateObjectFromDesc` 0x5927C0, `RemoveObject` 0x5935C0, `RemoveAllObjects` 0x596C60, `RemoveAllUnits` 0x5939E0,
`AddEffectObject` 0x58E520, `RemoveEffectObject` 0x58E5D0, `CastSpell` 0x58E670, `CastSpellMulti` 0x58E850, `LoadZone` 0x595480,
`NewZone` 0x595C70, `LoadMapObjects` 0x596030, `World_LoadAIGraphStream` 0x596140, `SeparateStaticObjects` 0x5951A0, `LoadMob`
0x595AB0, `SetZone` 0x595B50, `LoadWorldScript` 0x596350, `UnloadZone` 0x5957E0, `BeginAIMapBatch` 0x595A70, `EndAIMapBatch`
0x595A90, `World_SelectProgressVideo` 0x595080, `SetZoneExits` 0x5915E0, `GetZoneExit` 0x58E4C0, `WriteSave` 0x597BD0,
`LoadSave` 0x596E70, `WriteObjectIds` 0x5965F0, `WriteObjectNames` 0x596730, `ReadSaveObjects` 0x596900, `ResetUnitEffects`
0x5956E0, `LootRecord::ReadItems` 0x589CA0, `PlayerIn` 0x590700, `PlayerOut` 0x590A40, `SpawnPartyHeroes` 0x58EF20,
`SpawnSingleHero` 0x5910A0, `DetachHeroes` 0x58FD90, `GivePartyItemsToPlayer` 0x590460, `GiveItemsToPlayer` 0x58FBF0,
`MoveTrackedItemsToParty` 0x590160, `FilterQuestItems` 0x5901E0, `StorePartyFromUnits` 0x590C70, `ClearPartyItems` 0x591070,
`GiveExperience` 0x5911C0, `CountOtherLiveHeroes` 0x591740, `UpdateMercenaryFlags` 0x591800, `OnMercenaryEvent` 0x591DE0,
`OnNamedEvent` 0x592090, `LootUnit` 0x5942D0, `LootAllDeadUnits` 0x593D60, `HasLootRecordFor` 0x5949D0, `CollectLootUnitsFor`
0x594A30, `CheckUnitsPlacement` 0x593B80, `OnUnitDied` 0x593AF0, `CloneItem` 0x594CE0, `AddItemToUpdateList` 0x594F30,
`CreateItemByName` 0x594AB0, `CreateSpellItemByName` 0x594BC0, `Unit_ConsumeItemCharge` 0x595020, `CWorldServer::SpawnConsumableUnit` 0x58ECE0,
`CopyHero` 0x5947E0, `SetWaterLevel` 0x593FA0.

Databases and records read with this page (their main text is data-sound.md / items.md / world-client-players.md):
`UnitsDb::Load` 0x53A200, `UnitsDb::CountSoundVariants` 0x53A8E0, the units-database STL helpers 0x53F530 / 0x53FCC0 / 0x541960 /
0x542830 / 0x542FC0, `QuestsDb::ParseQuestReg` 0x6AE8E0, `HeroRecord::Read` 0x65F9B0, `CWorldClient::Init` 0x561E50 / `Done`
0x563290 / `Update` 0x5641F0 / `LoadDayLightTable` 0x563930, `CBridgeManager::AddBoxFaces` 0x560820.

Descriptors and the mob loader: `MobFile_Load` 0x481660, `MobFile_ParseChunks` 0x481F00, `CObjectDesc::ctor` 0x46A5C0 / `OnChunk`
0x46AB20 / `Spawn` 0x46AFB0, `CUnitDesc::ctor` 0x46C010 / `OnChunk` 0x46D080 / `Spawn` 0x46C4D0, `CMagicTrapDesc::ctor` 0x46B4A0,
`CLeverDesc::ctor` 0x46BD40, `CTorchDesc` 0x46B210.

Resources: `CResourceBase::InitBase` 0x674790, `Reset` 0x674810, `FindEntry` 0x674850, `AccelIndex` 0x6748F0, `CreateAccelTable`
0x674910, `FreeAccelTable` 0x674A90, `ListFiles` 0x674AC0, `WildcardMatch` 0x674CE0; `CResourceFile` (named CResourceBase::)
`Ctor` 0x674280, `dtor` 0x6742C0, `Close` 0x674430, `OpenFile` 0x6744C0, `CloseFile` 0x674670, `Read` 0x6746B0, `Seek` 0x6746F0;
`CMappedResource::ctor` 0x671280, `Open` 0x671730, `Attach` 0x671A40, `Release` 0x671AC0, `OpenFile` 0x671B40, `CloseFile`
0x671E00, `FreeEntries` 0x672040, `CMappedResource2::ctor` 0x6721D0, `FindEntry` 0x6725E0; `CMappedFile::Open` 0x675770, `Close`
0x6756D0, `Flush` 0x675A50; `CObjectManager::CObjectManager` 0x674D90, `dtor` 0x674DF0, `OpenProtoResource` 0x675050,
`CloseProtoResource` 0x675200, `ClearProtos` 0x675340, `OpenFile` 0x675440, `CloseFile` 0x675490, `HasFile` 0x6754E0,
`FreeCachedFiles` 0x675530, `CFigureManager::Done` 0x674F40.
