# The client world and the players in game.exe (CWorldClient, CPlayer, CPlayerClient, CPlayerServer: the in-game protocol)

This page describes the client world (`CWorldClient`) and the player objects of game.exe: `CPlayer`, its client connection
`CPlayerClient` and its server connection `CPlayerServer`. It lists every network message that the client and the server
exchange during a game. It also shows how the client loads a zone, creates the replicated objects, draws, lights and picks
them. It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These modules were
read:

- 0x560000-0x579000: `CWorldClient`, `CBridgeManager`, `CWeather`.
- 0x664000-0x672000: `CPlayer`, `CPlayerClient`, `CPlayerServer`, `CPlayerManager`.
- The few handlers that exist only as labels (no Ghidra function) were read with `objdump`.

Pages next to this one:

- The server world (`CWorldServer`, `ReplicateToPlayer`, `PlayerIn` / `PlayerOut`, `SendZoneState`), the game session and the
  resource files are on the server page ([world-server.md](world-server.md)). This page names them only as entry points.
- The unit side of the orders is in `combat.md` (section 3) and `unit-ai.md` (`AiLogicPlayer`).
- The delta codec, the 0x40 record and the 0x41 sections are in `docs/multiplayer-protocol.md` (sections 4 and "Unit
  creation").

The working lists of this page had 271 function rows (now in `functions.tsv`) and 147 field rows (now in `structs.tsv`).

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual addresses
(VAs) in game.exe. Offsets are in bytes. A "tick" is `CWorld +0x64`: 18 per second on the server at normal speed.

## Summary: how to re-implement it

1. **One link, two LZ streams.** [V]
   - Each direction is a sequence of *messages* `{u32 compressed, u32 raw, LZ bytes}`. The compression is the .mp LZ, with one
     window kept per direction.
   - A message is a run of *sub-messages*. A sub-message is one opcode byte and a payload. Only the handler knows the length of
     the payload.
   - Client: `CPlayerClient::Update` 0x667A30 pops a packet from the net stream and inflates it into `+0x34`.
     `DispatchPackets` 0x667970 then walks the 256-entry handler table built by `Init` 0x667230.
   - Server: `CPlayerServer::Update` 0x66D270 does the same into the global packet stream `g_0x7C83D0`, with the table of
     `Init` 0x66C9A0.
   - Outgoing bytes are appended to a send `CMemStream` (`+0x5c` on the client, `+0x48` on the server). `FlushSendStream`
     (0x667810 / 0x66D100) compresses the stream and sends it.
2. **Join.** [V]
   - The client sends `0x08` (an optional party upload) and `0x00` (its identity).
   - The server answers `0x00` {player id} and `0x80` (the party). The server state becomes 1.
   - The server's replication then sends `0x02` (zone state; the client runs `LoadZone` and answers `0x09`), `0x40` for every
     unit near the view point, `0x50` effects, `0x60` party status, `0x07` game mode, `0x71` time, `0x72` wind, `0x70` weather and
     `0x73` db.
   - `0x09` makes the server spawn the hero (`World::PlayerIn`).
   - From then on, while the client is in the world (state 2), it sends `0x40` (the view point) every frame.
3. **Every tick, the server replicates.** [V] `CWorldServer::ReplicateToPlayer` 0x58B750 compares the candidate objects with the
   player's tracked array:
   - The candidates are the non-unit objects within 100 m of the view point, the visible units, the named objects and the units
     the party sees.
   - Objects: `0x42` remove, `0x40` create, `0x41` delta. Effects: `0x52` / `0x50` / `0x51` in the same way.
   - Then `0x60` party status, the periodic `0x80` party resend (every 900..1800 ticks), and a message for each dirty bit of
     `CPlayer +0x130` that is set (`0x02`, `0x70`, `0x71`, `0x72`, `0x07`, `0x73`).
4. **Orders** are plain client sub-messages that carry lists of unit ids. [V]
   - `0x30` move, `0x3A` move in formation, `0x31` attack, `0x32` / `0x33` cast, `0x36` interact (talk / use / loot), `0x34`
     weapon, `0x35` stance, `0x39` leader, `0x3B` field 0x438.
   - The server resolves the units and skips the dead ones (flag 0x800000).
   - It calls the `AiLogicPlayer` entry (`MoveToNow` 0x5D39E0, `MoveTo`, `AttackTarget` 0x5D3C30, `CastOn` 0x5D3D20, `CastAt`,
     `Interact`, `SetLeader`) or `CUnitServer::RequestWeapon` 0x5552E0 / `RequestStance` 0x555270.
   - Feedback comes back as `0x0B` {unit, code}. For moves, `0x0E` also brings the computed path.
5. **The client world** (`CWorldClient`, the static instance `g_0x7AF5B8`). [V]
   - It owns the object list `+0xb8`, two grids of 16-unit cells, the hero list, the picking records, the bridge quads, the
     print lists, the day-light tables and the local `CPlayer` `+0x20c`. That player's `+0x20` is the `CPlayerClient`.
   - `LoadZone` 0x567AB0 reads the `0x02` payload.
   - `Update` 0x5641F0 pumps the network and ticks the visible objects.
   - `Render` 0x569E40 calls `RenderObjects` 0x56AFE0, which calls `ClassifyCellObjects` 0x56A990. That function culls the grid
     cells around the camera into draw lists and shadow lists.

## 1. Conventions

| Thing | Value |
|---|---|
| player object | `CPlayer` (0x134 bytes, kind 0x300a, typeId 0xf, vtable 0x743104, 13 slots). `CPlayerManager::CreatePlayerWithConnection` 0x66C180 makes it together with its *connection* (kind 0x49): `CPlayerClient` (0x50f8 bytes, vt 0x743180) on the client, `CPlayerServer` (0x5128 bytes, vt 0x743280) on the server [V] |
| connection slots (callbacks from CPlayer) | 2 Init, 3 Done, 6 SendClientState (client) / unused (server), 13 OnTrackedCleared, 14 OnUnitTracked (client `OnUnitAdded`), 15 Reset (the net stream was set), 16 Disconnect, 17 SendItems, 18 ClearItems, 19 RemoveItem, 20 Respawn (server), 21 ClearKnownObjects (server), 22 SendItemValue (server), 23 Update [V] |
| net stream | `CPlayer +0x1c`: an `IMsgStream` (TcpMsgStream 0x73CA10, PeerMsgStream 0x73C990, FileMsgStream 0x73C8F8 for recorded packets). Slots: 4 ready, 6 HasPacketHeader, 7 CountPackets, 8 SendBuffered, 9 PopPacket (net-notes.md) [V] |
| message framing | `MsgStream_Compress` 0x47D7F0 writes `{u32 raw length}` and the LZ bytes. `MsgStreamBase::SendBuffered` 0x47BAD0 (old name `MsgStreamBase::v8_SendBuffered`) adds the u32 frame length. `MsgStream_Decompress` 0x47D970 inflates with the receive `LzCompressor`. An empty keep-alive is `04 00 00 00 00 00 00 00` (multiplayer-protocol.md) [V] |
| strings in payloads | C strings are sent with their NUL (`SendMsgString`, `Stream_ReadCStringN` 0x4A48F0, old name `Stream_ReadCString`). An "embedded stream" is `Stream_WriteEmbeddedStream` 0x4A5250: a u16 `len*2`, or a u32 `len*2+1` (when the length is >= 0x7531), then the bytes. A "length-prefixed blob" is `MsgStream_WriteLenPrefixed` / `MsgStream_ReadLenPrefixed` 0x47DAE0: a length of 1 or 4 bytes (bit 0 = long), at most 100000 [V] |
| ids | Object ids are `CObject +0xc`. Heroes have the ids 0x3B9ACA0D.. (1 000 000 013 and up); `IsHeroId` 0x5F8B20 recognises them. A respawned hero gets the first free id >= old + 250000 [V] |
| flags used here (`CObject +8`) | 1 deleted; 2 net dirty (PackDeltaNetState before sending); 0x10 selected by the local player (`SelectObject` 0x566030; the UI iterates the units that have it); 0x20 inside the view frustum; 0x100 ghost render mode (message 0x19); 0x200 relit periodically (the lighting cache expires); 0x400 lighting cache valid (`Draw` sets it and sets render specific `+0xEC` = `timeGetTime`); 0x400000 visible to the local party (the unit list of message 0x60: the party units and what they see); 0x800000 dead (orders skip it) [V] |
| type ids (`vt[12]`) seen in the client lists | 0x50 CUnit, 0x52 CTree, 0x54 CBuilding (`GetTypeId` 0x529820) and 0x5d CLeverObject (0x52B2F0), 0x44 CFigure, 0x4f CSpell. 0x54 and 0x5d are the objects with walkable parts (`ActivateObjectBridges`); no other vtable reuses these two slots [V] |
| the game-state globals | `g_0x7C83D0` the server packet stream (+5 = ok byte), `g_0x7AFF60` CWorldServer (its +0x64 = `g_0x7AFFC4` = the tick), `g_0x7AF5B8` CWorldClient (+0x64 = `g_0x7AF61C`), `g_0x79B2A8` CCamera, `g_0x7C7D50` CInterface, `g_0x79B5D8` the lobby client, `g_0x7B0098` the party store mode (1 local store, 2 session hash, 3, 4 none) [V] |

## 2. The link

**Client side** (`CPlayerClient`) [V]:

- `SendClientState` 0x667680 is slot 6. `CWorldClient::Update` calls it every frame.
  - In state 0, when the net stream is ready: if `+0x85` (upload pending) is set, it writes `0x08` and
    `MpFile::Write(party +0x70, full)`. Then it writes `0x00` and the identity block, and sets the state to 1.
  - In state 2: it writes `0x40` and the camera focus point (x and y as two floats). The point comes from
    `CCamera::GetFocusPoint` 0x40FB20 on `g_0x7AF7C8`. It is the look-at target `+0xE0`, or the eye `+0x1C` while the camera is
    free or plays a .cam (flags `+8 & 0x60`).
  - Both cases end with `FlushSendStream`.
- `Update` 0x667A30 is slot 23. It calls `netStream vt[6]` and `vt[9](packet)`, inflates the packet into `+0x34` and calls
  `DispatchPackets`. It returns 0 on a parse error. `CWorldClient::Update` then calls
  `FatalError("CWorldClient::Segment... Disconnected")`.
- A short read clears the ok byte `+0x39` of the receive stream. So every handler that returns 0 ends the session with
  `NetFatalError` 0x664B70 ("Error during parsing update prevID %x curID %x").

**Server side** (`CPlayerServer`) [V]:

- `Update` 0x66D270 is slot 23 and runs every tick. While the state is not 3 (disconnected), it pops packets and dispatches them
  through `g_0x7C83D0`. The handlers read with `g_0x7C83D0->vt[1](buf, n)`.
- `ReplicateToPlayer` calls `FlushSendStream` at the end of the tick. `ChangeMap` and `Disconnect` call it too.

**States** [V]:

| value | client `+0x20` | server `+0x20` |
|---|---|---|
| 0 | handshake | new |
| 1 | identity sent | in game |
| 2 | in the world (after the server's `0x00`) | left the world (after the client's `0x04`) |
| 3 | leaving (after `0x04`, until `0x05`) | disconnected / refused |
| 4 | - | hero uploaded (waiting for `0x09`) |

## 3. Sequences

**Join** [V, `OnMsg00_Identity` 0x66F890, `OnMsg08_HeroUpload` 0x670F50, `OnMsg09_Ready` 0x671060, `LoadZone`]:

```
C: [08 + party (MpFile, zone := quest)]  00 {u32 100, name[64], password[64], u32 partyId}
S: version != 100 -> 11 "Wrong Client Version..." (state 3, link dead)
S: 00 {u32 player object id}  80 {party}            state 1 (party from the store / session hash / cleared)
S: (ReplicateToPlayer) 02 {zone state}  40.. 50.. 60  07 {mode, tick}  71 {hour, rate}  72 {wind}  70 {weather}  73 {db}
C: (LoadZone done) 09                                 -> server state 4 -> 1, World::PlayerIn: 04 {camera}, 40 {hero}, 60, 80 ...
C: 40 {x, y} every frame
```

**Leave / zone change** [V, `OnMsg04_Leave` 0x670CE0, `SendMsg03_ChangeZoneById` 0x66B140, `ChangeMap` 0x66F310, `OnMsg05_EnterWorld` 0x670DA0]:

1. The client sends `04 {mode}` and goes to state 3.
2. The server calls `World::PlayerOut` (which sends `83 {party}`), then sends `80 {party}` and `07 {mode, tick}`. The server state
   becomes 2.
3. The next client order that needs the world (`SendMsg03` / `SendMsg06`) first uploads `50 {party}` and sends `05`. The server
   goes to state 1 and calls `World::PlayerIn` with the spawn records `+0x74`.
4. Then the client sends `03 {exit index}` or `06 {map, entry}`. The server's `ChangeMap` sets state 3, stores the party and
   answers `08 {map name, entry}`.
5. The client's `MpCommand::SetKind4` loads the map and connects again.

The UI sends `03` when a hero stands in a zone exit rectangle (`CWorldClient::FindZoneExitAt` 0x567440).

**Respawn** [V, `CPlayerServer::Respawn` 0x66F4C0 = slot 20]. `ChangeMap` calls it when the hero is dead or missing.

- Outside a session: `09`, then `0B {hero id, 0xFF}`.
- In a session:
  1. The money is cut by `g_0x7C5490`.
  2. `0B {old id, 0xFF}` is sent.
  3. The hero is copied (`World::CopyHero`) under a free id >= old + 250000.
  4. The copy is healed (`UnitStats_HealAllParts`). Its experience is reduced by `g_0x7C5494 * (exp - prototype +0x54)`.
  5. `80 {party}` is sent, then PlayerOut / PlayerIn run.
  6. The seen list of the old unit is copied to the new one.

**Disconnect** [V]: the server's `Disconnect` 0x66D020 is slot 16; the client opcode `01` calls it too. It writes the single byte
`01` and flushes. The client's `OnMsg01_ClearNetStream` 0x667DE0 drops its net stream.

**Party saves:** every `0x80` that the client receives rewrites the character file (`Lobby_SavePartyToFile` 0x57F0F0) and rebuilds
the synced-item list (`+0x114`).

## 4. Client -> server (server table `CPlayerServer::Init` 0x66C9A0, handlers read `g_0x7C83D0`)

| op | name | payload | sender (client) | handler (server) | effect |
|---|---|---|---|---|---|
| 00 | Identity | u32 version (100), char name[64], char password[64], u32 party id | `SendClientState` 0x667680 | `OnMsg00_Identity` 0x66F890 | Only in state 0. A bad version -> `11` + text, state 3. Otherwise the party is fetched (`PartyHash_GetParty` with name / password / `+0xfc`) -> `00 {id}`, `80`, state 1 |
| 01 | Disconnect | - | (`Disconnect` on the server side writes it too) | `OnMsg01_Disconnect` 0x66FA90 | `vt[16]` Disconnect: PlayerOut, `80` in session mode, the byte `01` back, state 3 |
| 02 | RequestParty | - | `SendMsg02_RequestParty` 0x669710 (it also starts the packet recording file) | `OnMsg02_RequestParty` 0x66FAA0 | `CPlayer::ResetReplication` (dirty bits = -1) + `80` |
| 03 | ChangeZoneById | u32 zone exit index | `SendMsg03_ChangeZoneById` 0x66B140 (`Session_RequestMapChange` 0x578AC0) | `OnMsg03_ChangeZoneById` 0x670C20 | `CWorldServer::GetZoneExit` -> `ChangeMap(name, entrance)` -> `08` |
| 04 | Leave | u32 game mode | `SendMsg04_Leave` 0x66B280 (`Game_SendLeave` 0x578B00) | `OnMsg04_Leave` 0x670CE0 | Only in state 1: `+0x100` = mode, `World::PlayerOut` (-> `83`), `80`, `07`, state 2 |
| 05 | EnterWorld | - | `SendMsg05_EnterWorld` 0x66B2C0 (after a leave, with `50` before it) | `OnMsg05_EnterWorld` 0x670DA0 | Only in state 2: state 1, `World::PlayerIn(spawn records +0x74)`, dirty bit 0x10 (so `07` goes out) |
| 06 | ChangeMapByName | C string map, u32 entry | `SendMsg06_ChangeMapByName` 0x66B1B0 (`MpState::LoadMap`, `Game_SendString`) | `OnMsg06_ChangeMapByName` 0x670E00 | `ChangeMap` |
| 07 | NamedEvent | C string | Scripts and the UI, through the connection. A stand-alone sender `SendMsg07_NamedEvent_66B240` 0x66B240 (opcode + C string with its NUL) exists, but nothing reaches it [V] | `OnMsg07_NamedEvent` 0x670EB0 | `Script::NamedEventSource(world, player index, name)` |
| 08 | HeroUpload | the party (`MpFile::Read` full) | `SendClientState` when `+0x85` is set | `OnMsg08_HeroUpload` 0x670F50 | Needs exactly one hero: `NextUniqueId(+0xfc)`, the hero unit id = the next free world id, `PartyHash_SetParty`. Otherwise it returns 0 (the link dies) |
| 09 | Ready | - | `SendMsg09_Ready` 0x66B300 (end of `LoadZone`) | `OnMsg09_Ready` 0x671060 | Only in state 4: state 1; the first time, `World::PlayerIn(player, 0, 1)` |
| 10 | Pause | u8 paused | `SendMsg10_Pause` 0x66B040 (`CWorldClient::SendPause` 0x566330, the clock button of `CBattleBar2`) | `OnMsg10_Pause` 0x66FAC0 | `CWorldServer +0x6c` = paused. In a session, the host's owner posts the chat line 0xC |
| 30 | Move | u32 n, n x u32 unit ids, u32 flag, f32 x, y, z | `SendMsg30_Move` 0x66A7D0 (ground click) | `OnMsg30_Move` 0x66FFF0 | `Formation_ComputeOffsets` 0x66FD70 (centroid + unit direction; zero for one unit), then `AiLogicPlayer::MoveToNow(brain, pos, run = n > 1, flag, offset)` for each live unit |
| 31 | Attack | u32 n, n x u32 ids, u32 a, u32 target id, u32 hit location | `SendMsg31_Attack` 0x66A880 (the called-shot menu `ApplyChoice`, a click) | `OnMsg31_Attack` 0x670190 | `CWorldServer::FindObjectById(target)`, then `AiLogicPlayer::AttackTarget(brain, target, hitLocation, 1)` for each unit. Refused when the target is not in the unit's known list |
| 32 | CastAt | u32 spell slot, u32 caster id, f32 x, y, z, u8 flag (21 B) | `SendMsg32_CastAt` 0x66ACD0 / `SendMsg32_UseWeaponAt` 0x66ADD0 (slot \| 0x80000000: a weapon-slot scroll or charged item; its charge is decremented locally) | `OnMsg32_CastAt` 0x6708D0 | For a live caster (`vt[55]` dead == 0): `AiLogicPlayer::CastAt -> QueueCastAt` (combat.md 3) |
| 33 | CastOn | u32 spell slot, u32 caster id, u32 target id, u8 flag (13 B) | `SendMsg33_CastOn` 0x66AC70 / `SendMsg33_UseWeaponOn` 0x66AD40 | `OnMsg33_CastOn` 0x670820 | `AiLogicPlayer::CastOn -> QueueCastOn` |
| 34 | SelectWeapon | u32 unit id, u8 slot | `SendMsg34_SelectWeapon` 0x66AE70 (weapon buttons, keys; it also sets `CUnit +0x270` locally) | `OnMsg34_SelectWeapon` 0x670960 | `CUnitServer::RequestWeapon(slot)` |
| 35 | SetStance | u32 unit id, u8 stance | `SendMsg35_SetStance` 0x66AED0 (keys, `CUIWidget7424FC`; it also sets `CUnit +0x268` locally) | `OnMsg35_SetStance` 0x6709D0 | `CUnitServer::RequestStance(stance)` (walk / run / sneak / battle) |
| 36 | Interact | u32 n, n x u32 ids, u32 a, u32 interaction id, u32 b, u32 target id | `SendMsg36_Interact` 0x66AB80 (the selection; b = -1) and `SendMsg36_InteractOne` 0x66AA20 (one unit: talk / use / loot from `IssueCommandAt`). The full form `SendMsg36_InteractFull_66A940` 0x66A940 (it writes any b instead of -1) is never reached [V] | `OnMsg36_Interact` 0x670310 | With several units, the nearest one that can reach the target is chosen (`CanReachOrderTarget`, `CAIMap::FindPath`). Then `AiLogicPlayer::Interact(brain, target, interaction, b, a != 0)`. 0x18A95 = loot |
| 37 | - | - | - | `OnMsg37_Nop` 0x670810 | nothing |
| 38 | unused | u32 unit id, u32 value | `SendMsg38` 0x66AF90. Ghidra did not make it a function: it is registered as 1 byte (its `push ecx`), and the body is the gap block 0x66AF91 (real size 74, `ret 8` at 0x66AFD7). No call or pointer anywhere in the exe reaches it [V] | `OnMsg38_Unused` 0x670A40 | Reads both words (from the packet stream `g_0x7C83D0`), resolves the unit and does nothing. A removed feature at both ends [V] |
| 39 | SetLeader | u32 unit id, u32 leader id | `SendMsg39_SetLeader` 0x66AFE0 (`IssueCommandAt` on the selected units) | `OnMsg39_SetLeader` 0x670A90 | `AiLogicPlayer::SetLeader(brain, leader or 0)` (follow / regroup) |
| 3A | MoveFormation | as 30 | `SendMsg3A_MoveFormation` 0x66A720 (`SendOrder` with the formation option) | `OnMsg3A_MoveFormation` 0x66FBD0 | `AiLogicPlayer::MoveTo(logic 6, ...)` (the queued variant) |
| 3B | SetField438 | u32 unit id, u8 v | `SendMsg3B_SetField438` 0x66AF30 (`CUIWindow742530::OnSelect`) | `OnMsg3B_SetField438` 0x66FB70 | `CUnit::SetField438` (net section 13) |
| 40 | ViewPoint | f32 x, f32 y | `SendClientState`, every frame in state 2 | `OnMsg40_ViewPoint` 0x670B20 | `+0x38 / +0x3c` = the replication centre (100 units) |
| 50 | PartyUpload | embedded stream (`MpFile::Write(party, 0)`) | `SendMsg50_UploadParty` 0x66B080 | `OnMsg50_PartyUpload` 0x670B60 | `MpFile::Read(player party, 0)` |

An unknown opcode, a missing handler or a handler that returns 0 kills the link (`NetFatalError` "Serv wrong packet ID / packet
has no handler / error during parsing command"). [V]

## 5. Server -> client (client table `CPlayerClient::Init` 0x667230)

| op | name | payload | sender (server) | handler (client) | effect |
|---|---|---|---|---|---|
| 00 | PlayerId | u32 player object id | `OnMsg00_Identity` | `OnMsg00_PlayerId` 0x667DA0 | state = 2, `CPlayerManager::SetPlayerId` |
| 01 | ClearNetStream | - | `Disconnect` | `OnMsg01_ClearNetStream` 0x667DE0 | `CPlayer::ClearNetStream` |
| 02 | ZoneState | length-prefixed blob: u32 tick - 1, zone name, map name, u32 n + n zone exit records (0x3c: 9 x u32 with the rect at +0x14..+0x20, name, u32 entrance, u32, u8, u32, f32 rotation), u32 indoor, the unit save records (`UnitHashes_WriteSave`) | `SendMsg02_ZoneState` 0x66EBD0 (`CWorldServer::SendZoneState` 0x58C890, dirty bit 1) | `OnMsg02_ZoneState` 0x669010 | `CPlayer::ClearAll`, `CWorldClient::LoadZone` (section 8). The rest of the message is queued again, and `09` is sent |
| 03 | SpellsAndItems | length-prefixed blob | (the server save / zone path) | `OnMsg03_SpellsAndItems` 0x6690F0 | Reads the whole spell and item managers (`ReadSpellsAndItems` 0x567A60) |
| 04 | CameraAt | f32 x, y, z, u32 unit id, u32 flag (20 B) | `SendMsg04_CameraAt` 0x66ED30 (`PlayerIn`, `SendZoneState`, `SendPlayerPosition` 0x58CBB0, `EndBriefing`) | `OnMsg04_CameraAt` 0x667C20 | `CameraLookAt(xy)`, then the preset view 6 / 7 (`CCamera::LoadView`) or the "gz20g" reset, yaw 4 |
| 05 | ItemObjects | length-prefixed blob: object lists {u8 1, u32 id, u32 type, u32 +0x18, object `vt[10]` data}... u8 0; first the spells, then the items | `SendMsg05_06_Items` 0x66E7D0 (slot 17, from `CPlayer::AddItems`: loot, shop). A plain sender 0x66E7A0 (`SendMsg05_ItemObjects_66E7A0`: opcode + `MsgStream_WriteLenPrefixed(blob)`) is never reached [V] | `OnMsg05_ItemObjects` 0x6691C0 | `ReadItemObjects` 0x567950: `CBaseManager::ReadObjectsFromStream` 0x5679A0 creates the objects in the spell manager, then in the item manager |
| 06 | AddItems | u32 money, u8 flag, u32 item ids ... u32 -1 | the same function, right after `05` | `OnMsg06_AddItems` 0x669490 | Money `+0xc0`, `CPlayer::AddItems(list, flag)`, the inventory UI `FwdTopVt70(list, money delta, flag)` |
| 07 | GameMode | u32 game mode, u32 world tick | `SendMsg07_GameMode` 0x66F180 (dirty bit 0x10); also written inline in `OnMsg04_Leave` | `OnMsg07_GameMode` 0x669D50 | `+0x104 = +0x100`, `+0x100` = mode, `CInterface::CreateScreenById(mode)`, `CWorldClient +0x64` = tick. Mode 3 reloads the mouth textures. The party units are announced to the UI again |
| 08 | ChangeMap | C string map, u32 entry | `ChangeMap` 0x66F310 (writes the message inline). A stand-alone sender 0x66F1F0 (`SendMsg08_ChangeMap_66F1F0`: opcode, C string map, u32 entry) is never reached [V] | `OnMsg08_ChangeMap` 0x669EB0 | `MpCommand::SetKind4(g_0x7AFE20, name, entry)`: the client loads the map |
| 09 | TopScreenVt7C | - | `Respawn` (no session) | `OnMsg09_TopScreenVt7C` 0x669F30 | `CInterface::FwdTopVt7C(0)` (respawn screen) |
| 0A | RemoveItem | u32 item id | `SendMsg0A_RemoveItem` 0x66EA30 (slot 19) | `OnMsg0A_RemoveItem` 0x669290 | `CPlayer::RemoveItemById`, the inventory UI is refreshed |
| 0B | UnitEvent | u32 unit id, u32 code | `SendMsg0B_UnitEvent` 0x66D6E0 (20 CUnitServer callers, `BroadcastMsg0B` 0x58D340) | `OnMsg0B_UnitEvent` 0x667DF0 | `CInterface::FwdTopVt80(record, 8)`: order feedback (the codes are in combat.md 3; 0xFF = the respawned hero id) |
| 0C | ItemValues | (u32 item id, f32 value)* then u32 -1 | `SendMsg0C_ItemValues` 0x66EAC0 (the item CList: id `+0xc`, `+0x28`). Dead code: Ghidra did not make it a function, and no call or pointer anywhere in the exe reaches it. It is registered as 1 byte; the body is the gap block 0x66EAC1 (real size 120, `ret 4` at 0x66EB35) [V] | `OnMsg0C_ItemValues` 0x6696A0 | Sets item `+0x28` (durability) of each item of the item manager |
| 0D | MusicTrack | C string | `SendMsg0D_MusicTrack` 0x66EB90 (scripts). `BroadcastMsgString` cannot send 0x0D: `CPlayerServer::SendMsgString` 0x66D770 always writes the opcode 0x13 (`mov byte [esp+0x17], 0x13`) and never reads its first argument [V] | `OnMsg0D_MusicTrack` 0x669F40 | `CMusicZone::SetTrackIfBattle` |
| 0E | MovePath | u32 kind (3 = no path: nothing follows), u32 flag (0 / 1), f32 x, f32 y (the target point of the request, mover state `+0x60`), u32 unit id, f32 value (1 000 000.0 from `ReportMoveResult`, a local float in `ValidateQueuedOrder`), [embedded delta stream: `MoveState_WriteNet`, except when kind == 3]. The order was read from the sender's disassembly [V] | `SendMsg0E_MovePath` 0x66D490 (`ReportMoveResult` 0x54EB30, `ValidateQueuedOrder` 0x54E600) | `OnMsg0E_MovePath` 0x669FA0 | A move acknowledgement. It is decoded into a temporary unit and drawn only with the debug flag `g_0x79BE70` (particles 0x2039 / 0x203a) |
| 0F | CameraFromTo | f32[3] eye, f32[3] target, u8 | `SendMsg0F_CameraFromTo` 0x66EDA0 (dialog camera) | `OnMsg0F_CameraFromTo` 0x667D10 | `CCamera::LookFromTo` + flag 0x40 |
| 11 | Error text | C string | `OnMsg00_Identity` (wrong version) | none in the table (the link is dead) | - |
| 12 | WorldByte | 5 bytes: 1 uninitialised stack byte, u32 round(b) | `SendMsg12_WorldByte` 0x66D730 (`BroadcastMsg12`, script `SendEvent(a, b)` op 0x39: `a` is passed, but `SendMsg12` never writes it; disassembly of 0x66D730 / 0x66C340 / 0x4B6EB6) | `OnMsg12_WorldByte` 0x667E20 | `CWorldClient +0x7c0` = the u32 (bytes 1..4). Nothing in the exe reads `+0x7c0`, so it has no effect [V] |
| 13 | ScreenCommand | C string | `SendMsgString` 0x66D770 (`BroadcastMsgString`, script op 0x3a). The opcode is fixed to 0x13; the first argument (the script's number) is ignored. The twin that takes an opcode, 0x66D7B0 (`SendMsgOpString_66D7B0`), is never reached [V] | `OnMsg13_ScreenCommand` 0x667E60 | `CInterface::HandleScreenCommand` ("say_block", "tutorial", "briefing") |
| 14 | ItemValue | u32 item id, f32 value | `SendMsg14_ItemValue` 0x66EB40 (slot 22, `CPlayer::TrackItemId`, `ResendItemValues` 0x66F080) | `OnMsg14_ItemValue` 0x66A420 | Party item `+0x28` = value, `TrackItemId` |
| 15 | PartyExperience | f32 xp | `SendMsg15_PartyExperience` 0x66F280 (`GiveExperience` 0x5911C0, outside a session) | `OnMsg15_PartyExperience` 0x66A480 | A floating number on every party unit |
| 16 | WeaponBroken | u32 hero unit id, u32 weapon index | `SendMsg16_WeaponBroken` 0x66EA70 (`CUnit::DropBrokenItems` 0x532AC0) | `OnMsg16_WeaponBroken` 0x669400 | `HeroRecord::RemoveWeapon`, `CUnitClientSpecific vt[25] SetWeaponFigure(-1)` |
| 17 | ClearItems | - | `SendMsg17_ClearItems` 0x66EA10 (slot 18) | `OnMsg17_ClearItems` 0x669350 | `CPlayer::ClearItems`, the UI is refreshed |
| 18 | UnitExperience | u32 unit id, f32 xp | `SendMsg18_UnitExperience` 0x66F2C0 (`GiveExperience`, the session share) | `OnMsg18_UnitExperience` 0x66A5A0 | A floating number (kind 8) |
| 19 | UnitVisibility | u8 mode, u32 unit id | `CPlayerServer::SendMsg19_Dialog` 0x66F840. Only the server `DialogScreen` calls it, and only for player 0: `AddSpeaker` (1), `RemoveSpeakerByName` (2), the talk markers of `Update` (1 / 2), `StartBriefing` (0, 3), the end of `EndBriefing` (2 per speaker, then (0, 0)) [V] | `OnMsg19_UnitVisibility` 0x66A620 | Mode 0: `SelectObject` (the speaker gets the selection marker). Mode 1: the ghost flag 0x100 + render specific `vt[26](1)`. Mode 2: clear. Mode 3: `DeselectObject(all)` |
| 40 | UnitCreate | unit record + full net state (multiplayer-protocol.md "Unit creation") | `SendMsg40_UnitCreate` 0x66D7F0 | `OnMsg40_UnitCreate` 0x667EC0 | The unit is created (figure manager), `CMapObject::ReadNetState(0)`, `CWorldClient::AddObject`, the player's unit hash `+0x28` |
| 41 | UnitUpdate | u32 id + delta net state | `SendMsg41_UnitUpdate` 0x66DBA0 (the objects that changed this tick) | `OnMsg41_UnitUpdate` 0x6687B0 | `UnpackNetState(1)`. The types 0x54 (CBuilding) / 0x5d (CLeverObject) register their bridge quads again |
| 42 | UnitRemove | u32 id | `SendMsg42_UnitRemove` 0x66DAD0, `RemoveTrackedUnit` 0x66DC90 | `OnMsg42_UnitRemove` 0x668850 | `SetPlayer(0)` for party units, erase from the hash `+0x28`, `RemoveObject` |
| 43 | UnitDied | u32 id | `SendMsg43_UnitDied` 0x66D6A0 (`CWorldServer::OnUnitDied` 0x593AF0, to the players that see the unit) | `OnMsg43_UnitDied` 0x66A3B0 | `CUnitClientSpecific vt[48]` (death blood) |
| 50 | EffectCreate | u32 id, u32 type id + length-prefixed full state | `SendMsg50_EffectCreate` 0x66DDE0 | `OnMsg50_EffectCreate` 0x668940 | The effect manager's `vt[23](type, id)`, `CEffect::ReadDelta(0)` (spells.md), the hash `+0x58` |
| 51 | EffectUpdate | u32 id + delta | `SendMsg51_EffectUpdate` 0x66E020 | `OnMsg51_EffectUpdate` 0x668A30 | `CEffect::ReadDelta(1)` |
| 52 | EffectRemove | u32 id | `SendMsg52_EffectRemove` 0x66DF40 | `OnMsg52_EffectRemove` 0x668AA0 | Erase from the hash, release |
| 60 | PartyStatus | u8 paused, u32 sync marker, u32 player index, u32 n, n x u32 visible unit ids, u32 party mode, u32 m, m x u32 loot-owner unit ids | `SendMsg60_PartyStatus` 0x66E430 (every replication in states 1 / 2; the ids are `CPlayerServer +0x510c`, the visible set) | `OnMsg60_PartyStatus` 0x668C50 | `CWorldClient +0x6c` = paused. The flag 0x400000 ("visible to the party") moves to the listed units (`+0x50d8`). `+0x6e4` = party mode, `+0x50e8` = loot ids. In a playable zone only these units are drawn (section 8, RenderObjects) |
| 70 | Weather | u8, i16 (3 B) | `SendMsg70_Weather` 0x66EC10 (dirty bit 2: `CWorldServer +0xe4 / +0xe8`) | `OnMsg70_Weather` 0x669760 | `CWeatherSound::SetRain(g_0x7AFCAC, 3, 0)` |
| 71 | GameTime | f32 hour, f32 rate | `SendMsg71_GameTime` 0x66EC70 (dirty bit 4, `CWorld::GetHourAndRate`) | `OnMsg71_GameTime` 0x6697B0 | `SetTimeScale(rate)`, `SetTime(hour)`, `UpdateDayLight` |
| 72 | Wind | f32[3], u32 | `SendMsg72_Wind` 0x66ECD0 (dirty bit 8) | `OnMsg72_Wind` 0x669800 | `CWorldClient::SetWind` (terrain + weather) |
| 73 | WaterLevels | u32 count + 16-byte records `{material id, steps left, f32 level, f32 step}` | `SendMsg73_DbArray` 0x66F240 (dirty bit 0x20, `WaterLevels::Write`) | `OnMsg73_DbArray` 0x66A400 | `WaterLevels::Read` into `CWorld +0x70`: the script water levels, applied with `CTerrain::SetMaterialHeight` (terrain-lighting.md, world-server.md) [V] |
| 80 | Party | embedded stream (`CParty::Write` full) | `SendMsg80_Party` 0x66EF80 (identity, respawn, map change, disconnect, every 900..1800 ticks, scripts, `Console_Give`) | `OnMsg80_Party` 0x669A30 | `MpFile::Read(party, 1)`. The synced item list is rebuilt (the items with `+0x28 < +0x2c`). In a session the named values are kept. `ApplyObjectVariables`. The .mp file is rewritten |
| 81 | NamedValue | C string, f32 | `SendMsg81_NamedValue` 0x66EE10 / `SendMsg81_MaxValue` 0x66EE80 (`BroadcastGameTime` "gtime", scripts, mercenaries, `um.speed`) | `OnMsg81_NamedValue` 0x669850 | `StringFloatMap_Set(+0xc4)`. For "q." names also `NotifyScreenName` + `SetNamedObjectState` |
| 82 | RemoveNamedValue | C string | `SendMsg82_RemoveNamedValue` 0x66EF30 (GSDelVar) | `OnMsg82_RemoveNamedValue` 0x669960 | Remove. For "q." names -> state 0 |
| 83 | PartyFinal | embedded stream (`MpFile::Write` 0) | `SendMsg83_PartyFinal` 0x66F0C0 (`World::PlayerOut` 0x590A40) | `OnMsg83_PartyFinal` 0x669C90 | `MpFile::Read(party, 0)` |

## 6. Replication, from the client's point of view

`CWorldServer::ReplicateToPlayer` 0x58B750 (on the server page) runs every tick for every player. In this order [V]:

1. The dirty bits of `CPlayer +0x130` (see `structs.tsv`) are flushed first: `02`, `70`, `71`, `72`, `73`.
2. `PtrArray_Diff(+0x50d8, candidates)` -> `42` / `40` / `41`.
3. The effects (`+0x50e8`) -> `52` / `50` / `51`.
4. When the party resend countdown `+0x5124` runs out: `ResendParty` 0x66F450 (`StorePartyFromUnits` + `80` + `ClearPartyItems`).
5. `60` in the states 1 / 2.
6. `07` when bit 0x10 is set.
7. `FlushSendStream`.

The candidates are [V]:

- the objects within 100 units of the view point `+0x38` (in a playable zone, only the non-units);
- the visible units;
- the named objects;
- the units near every party unit (world-server.md 4.7).

`UpdateVisibleSet` 0x66E130 fills the *known* array (`+0x50f8`) and the *visible* array (`+0x510c`) from the `AiMemory` seen
lists of the party units (`+0xa90` / `+0xaac` of the unit server object). `IsUnitVisible` 0x66E110 gates the attack orders and the
`43` death message. [V]

**The `40` record on the server side** (`SendMsg40_UnitCreate`, disassembly 0x66D971..0x66DA01) [V]: the record ends with a tail.
For units only (`vt[12] == 0x50`) the tail is the display name `vt[7]()` with its NUL and `u32 CUnit +0x23c` (protoIndex). Any
other object writes "" and 0. Then come `BitStream_FlushByte` and the raw full net-state bytes of `+0x1e8`, with no length prefix.

**Creating an object from a `40` record** (`CPlayerClient::OnMsg40_UnitCreate` 0x667EC0) [V]. The wire layout is in
`docs/multiplayer-protocol.md` "Unit creation".

The record fields, in order:

1. the fixed fields and the morph;
2. the first CString: the object's **.mob name** (`CMapObject_SetName` -> `+0x1A8`; empty for unnamed monsters);
3. the model, the two texture-set names and the part list;
4. the display name and a u32.

The object comes from the world's map object manager `vt[23](kind, id)`. Then:

- Units (type 0x50): the u32 prototype index selects the 0x120 `UnitProto` record (`g_0x7AF358`). Its units-database row gives
  the six animation speeds (`+0x4B0..`) and the model height offset (`modelOffset[1]` = row `+0x104`). `CUnit::SetProtoIndex`
  is called.
- Record flag 8 -> static flag 8. The models `unmoco1` / `unmoco2` get flag 0x10000000.
- Heroes (kind 0x32) whose model is neither `unhuma` nor `unhufe` (the transformed / monster heroes): the `hr` part of the part
  list is dropped when the prototype's `+0x10` is -1. Otherwise it is renamed `hr.NN`.
- `CObject3D::LoadModel(model, parts)`. A failure rejects the message.
  - The model `unmogo` loses the parts `rh3.axeth00`, `rh3.sword00` and `sling` (or `rh3.pike00` when the prototype's weapon
    kind `+0x78` is 5).
  - The model `unmowi` gets the particle system 0x204D attached (scale 0.05).
  - Non-units get the parts flag 8 and the object flag 0x200.
- The materials are registered, and the model's own animation set is used.
- Texture names: heroes get `mo%dp` / `mo%ds`. Others get the two names of the record (the second is dropped when it is `none`).
  Units then call `vt[61]`.
- The object is registered in `CPlayer +0x28` (the id hash). `vt[34](prototype)` is called (units: `CUnit::GetProto`; others:
  the model name).
- `PackFullNetState`, then `UnpackNetState(0)` reads the length-prefixed full state.
- On success: `CWorldClient::AddObject`. A named object takes its saved named value (`World_BuildObjectVarName` + the player's
  named floats `+0xC4` -> `SetNamedState`). In a world of kind 3, a unit loads its mouth texture.

**What the client keeps** [V]:

| field | content |
|---|---|
| `CPlayer +0x28` | every replicated unit |
| `CPlayer +0x40` | the party units (`CUnit::SetPlayer` -> `TrackUnit`) |
| `CPlayer +0x58` | the effects |
| `CPlayer +0xe0` | the loose items of the last `06` batch |
| `CPlayer +0xc4` | the named values |
| `CPlayer +0x114` | the synced item ids |
| `CPlayerClient +0x50d8` | the visible unit ids of the last `60` (the party units plus every unit they see) |
| `CPlayerClient +0x50e8` | the loot-owner ids |
| `CWorldClient +0x6e4` | the party mode |

## 7. CPlayer / CPlayerClient / CPlayerServer layouts (details in `structs.tsv`)

**`CPlayer`** (0x134 bytes) [V]:

| offset | field |
|---|---|
| `+0x1c` | net stream |
| `+0x20` | connection |
| `+0x24` | player index |
| `+0x28 / +0x40 / +0x58` | IdHash of the units / the party units / the effects. An IdHash is 0x18 bytes: buckets +4, count +0x10, max id +0x14 |
| `+0x70` | CParty (0x70 bytes: heroes `+0xa0` / count `+0xa4`, items `+0xb0`, money `+0xc0`) |
| `+0xc4` | named values |
| `+0xd8` | map name |
| `+0xdc` | entry |
| `+0xe0` | item CList |
| `+0xfc` | party id |
| `+0x100 / +0x104` | game mode / previous game mode |
| `+0x108` | `GodMode` level (combat.md 4.3) |
| `+0x10c` | net log |
| `+0x110` | tick of the last gtime |
| `+0x114` | synced item CList |
| `+0x130` | dirty bits |

**`CPlayerClient`** (0x50f8 bytes) [V]:

| offset | field |
|---|---|
| `+0x20` | state |
| `+0x24` | handlers (256) |
| `+0x34` | receive CMemStream (ok byte `+0x39`) |
| `+0x5c` | send CMemStream |
| `+0x84` | lobby mode |
| `+0x85` | upload pending |
| `+0x88` | send LzCompressor (0x2828 bytes) |
| `+0x28b0` | receive LzCompressor |
| `+0x50d8` | visible unit ids (count `+0x50dc`) |
| `+0x50e8` | loot-owner ids (count `+0x50ec`) |

There is no DeltaCodec member. `+0x2898` is the bit writer inside the send codec. `OnMsg0E_MovePath` builds a DeltaCodec on its
stack. [V]

**`CPlayerServer`** (0x5128 bytes) [V]:

| offset | field |
|---|---|
| `+0x20` | state |
| `+0x24` | sync marker |
| `+0x28` | handlers |
| `+0x38` | view point |
| `+0x44` | only ever set to -1 (ctor, Init, Done, Reset, ClearLists): write-only [V by disassembly of 0x66C540-0x671280] |
| `+0x48` | send CMemStream |
| `+0x70` | in world |
| `+0x74` | spawn records CArray (0x28 bytes each). PlayerOut fills it; PlayerIn uses it after `05` |
| `+0x88 / +0x28b0` | codecs |
| `+0x50d8` | tracked units |
| `+0x50e8` | tracked effects |
| `+0x50f8` | known objects (ObjRefCArray: data +4, count +8) |
| `+0x510c` | visible units |
| `+0x5120` | party mode: 0 calm; 1 a party unit has a body-part stat `+0x4c8..+0x4d8 <= 2.0`; 2 a visible unit casts an offensive spell, or a hostile brain targets a party unit. This answers the "+0x5120 modes" open question of unit-ai.md |
| `+0x5124` | party resend countdown |

**`CPlayerManager`** (a CBaseManager) [V]: `CreateByKind` 0x66C110, `CreatePlayerWithConnection` 0x66C180 (kind 0x300a + specific
kind 0x49), `SetPlayerId` 0x66C1E0, `FindPlayerByIndex` 0x66C2B0, `BroadcastMsg12` 0x66C340, `BroadcastMsgString` 0x66C3C0. The
local client player is `CWorldClient +0x20c` (created in `Init`). `CWorldClient::GetConnection` 0x5699F0 (69 callers) returns its
`CPlayerClient`.

## 8. CWorldClient

**Instance and containers** (`g_0x7AF5B8`, 0x7e4 bytes; ctor 0x5612F0, `Init` 0x561E50, `Done` 0x563290) [V]:

| offset | content |
|---|---|
| `+0x8c` | zone exits |
| `+0xa0` | zone exit effects |
| `+0xb4` | hero list |
| `+0xb8` | object list (every object in the world) |
| `+0xbc / +0xd8` | visible CList + id hash (the objects that `Update` ticks) |
| `+0xf0` | screen rectangles of the drawn objects |
| `+0xf4` | pick records |
| `+0x108` | debug polylines |
| `+0x120` | grid A |
| `+0x150` | grid B. Both grids have 16-unit cells, `terrain size / 16` after `LoadZone`. When an object moves, `ObjGrid_MoveObject` 0x570860 is called through the slots 41 / 42 |
| `+0x180` | terrain manager |
| `+0x188` | materials |
| `+0x18c` | textures |
| `+0x190` | lights |
| `+0x19c` | particles |
| `+0x1a0` | lightning |
| `+0x1a4` | vis fog |
| `+0x1a8` | music |
| `+0x1ac` | sky |
| `+0x1b0` | moshka bird |
| `+0x1b4` | floating numbers |
| `+0x1b8 / +0x1bc / +0x1c0` | blood / foot / scorch prints |
| `+0x1cc` | sound |
| `+0x1d0` | texts |
| `+0x1d4` | CBridgeManager |
| `+0x20c` | the local player |
| `+0x210` | the camera |
| `+0x7bc` | selected object ids |

Fields without a use [V]:

- `+0x7c0` (message 0x12; -1 after the ctor) and `+0x6dc` (0 in `Init`, 0x80 in `UpdateDayLight`) are write-only. An exe-wide
  disassembly scan of `0x7c0(` / `0x6dc(` finds only these stores.
- `+0x228` (10 in the ctor) has no other access in the whole exe [V, whole-exe index].
- `vt[37] / vt[38]` return `+0x194 / +0x198`. Only the ctor writes them (0): they are null manager slots. The server versions
  return 0 too (`CWorldServer::v37_Ret0 / v38_Ret0`).

**AddObject** 0x5647E0 / **RemoveObject** 0x564BE0 [V] update:

- the object list and the grid A cell;
- the hero list (kind 0x32 + `IsHeroId`);
- the visible list, when `vt[29]` says so;
- for the types 0x54 CBuilding / 0x5d CLeverObject: the walkable part faces (the parts with flag 0x400) in the bridge manager.
  `ActivateObjectBridges` 0x5651A0 refreshes them on every `41`.

**SelectObject** 0x566030 / **DeselectObject** 0x566100 [V]:

- `SelectObject` sets flag 0x10 and calls render specific `vt[26]` (for a ghost: `vt[25]`). It appends the id to the selected
  list `+0x7bc`.
- `DeselectObject` undoes it. The argument 0 means all objects.
- Callers: `CBattleHud` (click, keys, `SelectUnitIndex`, `DeselectAll`), `UIOrderClickHandler`, `DialogScreen::OnPartyChanged` and
  message 0x19 modes 0 / 3.

`CollectObjectsNear` 0x56DAF0 walks the grid cells of a square. `FindNearestPartyUnitFor` 0x5640A0 returns the nearest live unit
of the visible list `+0x50d8` that is a friend of the given unit: its relation masks `+0x244 & +0x248` contain the given unit's
side bit `1 << +0x250`. [V]

**CreateHeroUnits** 0x566F70 [V] builds the party of the camp screens, with no server. `Game_CreateHeroUnits` calls it from
`CCampScreen::Build` / `CCampScreen2::InitHero`. For each hero record it creates a local `CUnit` (kind 0x32, id = record `+0x1C`)
from the map object manager:

1. The part list is `hd bd hp hr lh1 lh2 lh3 rh1 rh2 rh3 ll1 ll2 ll3 rl1 rl2 rl3`. `hr` becomes `hr.%.2d` with the value `+0x10` of
   the unit-database row (`+0x14` name). It is dropped when that value is -1.
2. The proto index comes from the same row. `SetProto2ByName(+0x18)`, flag 0x4000000.
3. `LoadModel(+8, parts)`. A failure ends the loop.
4. The materials, the model's animation set, `SetTextureNames("none", +0x10 unless "none")`.
5. The stats block `+0x20` (`vt[35]`), the morph `+0x724`, the weapons `+0x730` (count `+0x734`), the armour `+0x750` / `+0x754`
   (pieces of armour type 0 only when the second argument is set), the quick items `+0x740` / `+0x744`.
6. `vt[61](+0)`, `AddObject`.

**LoadZone** 0x567AB0 reads the `02` payload. Its steps, in order [V]:

1. `Lobby_FinishPendingAction`. The effects volume goes to 0, then `StopAll`. `+0x6e4` party mode = 0.
2. It reads the `+0x64` tick, the zone name and the map name.
3. It reads the zone exits (`ZoneExitArray_SetSize`; `CEffectKey::WriteAll` 0x4E5750 reads each one).
4. It reads the u32 indoor flag. The flag is stored in `+0x6e0` after the next step.
5. It reads the unit save records (`UnitHashes_ReadSave`: 0x3c-byte unit records with the equipment, 0x24-byte model records).
6. `Game_SetZone`.
7. It clears the print lists, the exit effects, grid B, every effect, `ClearAll`, `UnpinItemsAndSpells`, the unreferenced
   particle systems, and sets `+0x20c -> +0x100 = 0`.
8. The map path gets `World_MapPath()` in front, unless it is absolute (`X:`).
9. `CTerrain::Unload`. The texture caches are dropped (`vt[34]` texture manager `DeleteCachedFiles` + `DeleteAll`).
10. The world name `+0x184` comes from the map record (`MapZoneRecords_FindByName` on `g_0x79BF00`; default "gipat";
    lower-cased).
11. `CTerrain::Load(map path, world, indoor)`, or else `FatalError("Can't load terrain or map file")`.
12. Both grids are resized to terrain size / 16.
13. Terrain settings:
    - flag 1 (water waves) is cleared when `EnableWaterWaves` (AppSettings `+0xC8`) is off, and forced on indoors;
    - flag 0x10 is cleared when `EnableSelfShadowing` (`+0xCC`) is off;
    - the relight budget = the second `LightingFreq` copy (`+0xD4`, `g_0x79BD44`) / 66.
14. The sky texture (slot 0x3d): "Sky01" with sky `+0xc` = 0 indoors, "Sky00" with 1 outdoors.
15. `LoadDayLightTable("Lights[Cave]<WORLD>.ini")`. Indoors with sound: reverb `(0.3, 1.0, 3.0)`. Outdoors: sound manager
    `+0x8a8 = 0`.
16. `g_0x78FF38 = -1`, so that the first `UpdateDayLight` pushes the sun to the terrain.
17. `CreateZoneExitEffects` 0x567500: one particle 0x2038 per named exit. It is enabled when the player's value
    "<prefix><exit>" is 1.0 (`UpdateZoneExitEffectStates` 0x567680).
18. `UpdateDayLight`.
19. The music zone (`"final"` for gz20g), only with `Audio` and a music volume.
20. The remaining bytes of the message are queued again (`CPlayerClient::AppendStream`). `+0x6ec = 0`.
21. `PrebuildUnitSkinsAndModels` 0x568800 composes the heroes' skin textures ("<prefix>skin_NN.mmp" + armor / spell overlays ->
    "prot.dp" / "mo.dp" 256 and "prot.ds" / "mo.ds" 128) and assembles the figures.
22. The wind strength = `DefaultWindForce` (`+0x1E8`) when it is not 0.
23. `SendMsg09_Ready`, `Bink_Close`.

`Movie_PlayIntro` is called between the long steps, so the loading video keeps playing. A terrain failure returns the value of
`FatalError` (the process exits).

**Skin composition in detail** (`PrebuildUnitSkinsAndModels` 0x568800) [V]:

- The function walks every look record of the zone state that has a non-empty armor id list. The prototype index leads to the
  0x120 `UnitProto` record and to its units-database row. The row's `+0xE8` is the texture prefix.
- For each record it composes two layered textures with `CTextureManager::ComposeAndSaveLayers` 0x693180 (format code 0x5551)
  and registers them with `FindOrCreateByName`.
- Every layer name is `<prefix><Armor_FormatModelName(id >> 16, id & 0xFFFF)>.mmp`. The armor ids are `proto << 16 | material`.
  -1 means an empty slot.
- The look record: u16 prototype index at +0, armor id list +4 / +8 (begin / end), weapon id list +0x10 / +0x14, active weapon
  byte +0x1C, `+0x20`.

The two textures:

- **primary** (`prot%dp`, or `mo%dp` when the record's `+0x20` is not -1; 256 x 256, texture kind 1):
  1. the base skin `<prefix>skin_00.mmp` (`skin_%.2d` when the record has a skin index);
  2. the armor slots 3..6 of the list;
  3. the slots 1 and 2. When both are worn, the one whose armor row (the 200-byte table `g_0x7C8718`) has the smaller `+0xB8` is
     drawn first, so the other one covers it.
- **secondary** (`prot%ds` / `mo%ds`; 128 x 128, kind 2): the armor slot 0, then the active weapon. The record byte `+0x1C`
  indexes the weapon id list `+0x10`; the name comes from `WeaponProto_FormatModelName` (the 0xB4 table `g_0x7C86F8`) +
  material.

`ComposeAndSaveLayers` also writes the result to `textures\<name>.mmp` (the skin cache). The second loop assembles the figures
with `UnitProto::BuildModelPartNames` 0x535CB0 (section 8.1) and the render manager's `vt[3]`.

**Update** 0x5641F0 (slot 6, every frame) [V]:

1. The frame counter `+0x6ec` (at 10: the "autosave" command and the volumes).
2. `vt[6]` of the terrain, the music, the sound and the vis fog.
3. The network pumps (`+0x5c`, `+0x1c8`, `CTcpNetDriver::SyncPeers(+0x60)`).
4. The player: `PurgeSyncedItems`, then the connection's `vt[23] Update` (0 -> `FatalError` "Disconnected"), then
   `vt[6] SendClientState`.
5. When not paused (`+0x6c == 0`):
   - `+0x64 ++`;
   - `vt[6]` of every visible object (an object is dropped when it returns 0);
   - every effect and the moshka;
   - in a session the objects also get `vt[25](tick + +0x6f0)`.
6. `CParticleManager::RemoveFinished`. The expired prints are erased.
7. The print colours are relit from the lights when `EnableBloodprintsRelight` (`g_0x79BD58`) is on and the countdown `+0x1c4`
   runs out. The countdown loses the tick length `g_0x78FF34` = 55 ms per unpaused update. It is reloaded with `LightingFreq`
   (`g_0x79BD24` = AppSettings `+0xB4`, in ms).
8. The texture cache is trimmed every 32 ticks.

**Frame** `Render` 0x569E40 [V]:

1. `UpdateDayLight`.
2. The view matrix (`CCamera::BuildViewMatrix` of `g_0x79B2A8`) is pushed on the view and world stacks of `g_0x7AF068`.
3. Flag 0x1000: the sky (render states alpha test 15 = 0, z-write 14 = 0, cull 22 = none, 29 = 1; post-process off).
4. `Net_TickAll`.
5. Flag 0x100: `CTerrain::SetVisibleArea(camera xy, 100)` + `RenderOpaque`.
6. `RenderObjects`, then `Net_TickAll`.
7. Flag 0x100: `RenderWater`, then `Net_TickAll`.
8. Flag 0x400: the vis fog, the particles sorted by depth (`vt[36]` of the particle manager), the lightning, the weather (blend
   SRCALPHA / INVSRCALPHA, alpha blend on, z-write off).
9. `Net_TickAll`.
10. `RenderDebugPolylines`. The stacks are popped.
11. Flag 0x2000: `CFlyingHitPoints::Draw` with ZENABLE 0.

The network is pumped four times per frame, so a slow frame does not starve the link [V]. The render pass flags live in
`CWorld +8`. The ctor sets `0x3dc0`. 0x40 / 0x80 are the object / unit passes, 0x200 the shadows, 0x8000 the wireframe
(`ToggleWireframe` 0x569970).

**RenderObjects** 0x56AFE0 [V] does nothing without a loaded terrain. Otherwise:

The 11 global lists are reset: the draw lists and the shadow lists of this table, the relight list 0x7AF508 and the deferred
units 0x7AF5B4.

| list | units | trees (0x52) | buildings (0x54) | levers (0x5d) | others |
|---|---|---|---|---|---|
| draw | 0x7AF578 | 0x7AF568 | 0x7AF5A8 | 0x7AF588 | 0x7AF598 |
| shadow | 0x7AF528 | 0x7AF518 | 0x7AF558 | 0x7AF538 | 0x7AF548 |

The moshka flight is advanced (`tick + g_0x7AFCA8`).

Classification (`ClassifyCellObjects` 0x56A990, `now = timeGetTime()`):

1. The grid A cells of the camera position +- 100 units (clamped to the terrain), row by row. Non-units are classified. Units
   (type 0x50) are only appended to the deferred list. Heroes (kind 0x32 + `IsHeroId`) are skipped.
2. The deferred units, then the hero list `+0xb4`. Each unit gets `vt[25] UpdateClientPresence`. It is classified only when the
   world is not a playable zone (`g_0x79BE6C` and the local player's mode `+0x100 == 1`), or when the unit has flag 0x400000
   (visible to the party, message 0x60). This is **the client-side fog of war** [V live: a boar replicated 16 units away, beyond
   the hero's sight, kept flag 0x20 clear and was not drawn; with `g_0x79BE6C` poked to 0 it was classified (0x20) and drawn].
3. Classifying one object (one with a render specific `+0x94`):
   - The world matrix `+0x54` = `Quat_ToMatrix4(+0x34)`, with the position `+0x1c` in column 3. `CD3DLibrary::CullBox(+0x124)`
     tests the box under it.
   - Outside (2): flag 0x20 is cleared. When `IsShadowVisible`, the animation is advanced and the object goes to the shadow list
     of its type.
   - Inside: flag 0x20 is set. `+0x28..+0x30` = the position rotated into view axes (rows 0..2 of the view top, no translation;
     `+0x30` is the depth used by the sort). The object goes to the draw list and to the shadow list of its type.
   - Objects with flag 0x200 that were lit longer ago than `LightingFreq` (`g_0x79BD24`, ms: `now - render specific +0xEC`) also
     go to 0x7AF508. The return value is the count of those stale objects.

Relight budget: the stale list is sorted by `+0xEC`, newest first (`Unit_GreaterByStatEC`). The first `max(10, stale / 8)` lose
flag 0x400, so their next `Draw` relights them.

Drawing:

1. Flags 0xC0: the state block. The screen rects `+0xf0` are cleared. Alpha test on (state 15).
2. Flag 0x40: the four object lists are sorted by `RenderObj_Less` 0x574300 (the material key `*(render specific +0x20)`, then
   `+0xf0`, then the depth `+0x30`). They are drawn in this order:
   - others: slot 22 `Draw` (= render specific slot 19, without a rect);
   - levers: slot 23 (`Draw` into the rect `+0x100`). Then `0x56A370` (`CWorldClient_CollectFlag20Object_56A370`) appends
     `{type, id, rect}` to `+0xf0` for the objects with flag 0x20 and without 0x40;
   - a flush, then buildings and trees (slot 22).
3. Flag 0x80: the units are sorted and drawn with slot 23 + rect records. So only units and levers can be picked on screen.
4. The prints, when a list is not empty (`EnableBloodprints` `g_0x79BD50`, `EnableFootprints` `4C`, `EnableFireprints` `54`;
   `CPrintDecal::Render`).
5. Flag 0x200: the shadows.
   - The shadow lists of buildings, others, levers and trees are sorted.
   - A **translation by `-0.02 *` the camera up axis** is pushed on the stacks 2 and 1 as a depth bias. The axis is
     `Quat_GetUpAxis` of `g_0x79B2DC` = `CCamera +0x34`, the view axis that the particle depth sort also uses.
   - Then `CMapObject` slot 24 `RenderShadow` runs on the levers, others, buildings, trees and the units (unsorted).
6. Last, with `SelectionType` 1 (`g_0x79BE64` = AppSettings `+0x1F4`) and the unit pass on: a `DrawArrow3D` (size 0.5, the
   object's forward / right axes) for every live object of the selected list `+0x7bc`. The arrow is at the part whose name starts
   with "hp", else at the position. A dead object (`vt[55]`) is deselected (flags 0x110 cleared, render specific slots 25 / 26)
   and removed from the list.
7. The draw lists are emptied for the next frame.

**`BuildShadowReceiverMesh`** 0x56C750 builds the receiver geometry of one caster [V]:

1. `ShadowProjector::Build` (the global `g_0x7AF488`).
2. The terrain cells in the prism (`CTerrain::BuildShadowReceiverMesh`). This step is skipped when the bridge check is on and the
   caster's xy is on a bridge quad.
3. With the objects flag: every node of the bridge quad list (`+0x1f4` = CBridgeManager `+0x20`).
   - The owner of the quad (`vt[40]` by id) is tested with a coarse sphere (position `+0x1c`, radius
     `|bounds centre +0x128| + +0x134`) and then with a fine one (the world bounds centre, `+0x134`).
   - On a hit, every part `+0xd0` (count `+0xd4`) is put on the matrix stack `+0x84`. Its mesh is fetched by part name (`+0xf0`
     slot 6) and transformed by the device into the 16-byte vertex buffer `g_0x7AF478`. Its triangles are clipped with
     `ClipTriangleB`.
4. `ClipBuf::Finish`.

Callers:

- `CPrintDecal::Render` (bridge check 1, objects 1): a print on a bridge is laid on the bridge parts instead of the terrain.
- `CObject3DClientSpecific::RenderShadow` (no bridge check). The objects flag is on, unless one of the caster's parts has the
  bounds flag 0x400, that is, unless the caster is itself a bridge owner.

The walk is per quad. So an owner with several walkable quads has its parts clipped once per quad, which gives duplicate
receiver triangles [V live: zone1 has 6 quads; owner 299 (5 parts) has two of them. With the hero next to it, 128 calls made
768 quad visits, 256 fine sphere tests and 1280 part-mesh fetches = 5 parts x 2 quads per call].

**Picking** [V]:

- The object renderers append `{RECT, object id}` to `+0xf0`.
- `PickObjectsAt` 0x565790 / `PickObjectsAtPrecise` 0x5659D0 fill `+0xf4` (0x18-byte records). They use `ScreenRects_CollectAt`
  0x571800 / `ScreenRects_CollectAt2` 0x5718B0 with the point test of the stats `vt[22]` / `vt[24]`. The records are sorted by
  view depth, live units first (`UnitRecord_LessByDepth` 0x573A60).
- The iterators are `NextPickedObject` 0x565C30, `FirstPickedUnit` 0x565D00, `NextPickedUnit` 0x565F60 and `PickUnitAt`
  0x565E40.
- `PickTerrainPoint` 0x56C350 builds the screen ray from the inverted view-projection. It finds the terrain height (slot 29:
  terrain + bridges) by iteration and bisection.
- `PickTerrainPointRaw` 0x56BF30 (only caller `UIOrderClickHandler::OnLButtonDown`) samples the terrain only
  (`CTerrain::GetHeightAt(x, y, 0)`). Its algorithm:
  1. The view top is pushed on the stack `+0x14`.
  2. For the integer screen point, the ray is solved by Cramer's rule as `x(z) = a z + b`, `y(z) = c z + d`.
  3. `z0 = (H(ray(m)) + m) / 2`, with `m` = terrain `+0x114` / 2.
  4. Fixed-point iteration `z = H(ray(z))` until `|dz| <= 0.01` (at most 100 steps).
  5. When that does not converge: a damped iteration `z = H(ray((z + H) / 2))` (100 steps).
  6. The ray coordinates are clamped to >= 0 only. With an empty view stack, the result is `g_0x7AFDB0`.

**CBridgeManager** (`+0x1d4`, 0x38 bytes) [V]:

- It is a CList of 0x4c-byte walkable quads {owner id, centre, radius, origin, u / v axes, normal, lengths}.
- `AddBoxFaces` 0x560820 builds them for the objects of the types 0x54 / 0x5d. It takes the six faces of a part box, keeps the
  ones whose normal has z >= 0.8, and calls `AddQuad` 0x560650.
- `GetHeightAt` 0x560F00 returns the highest quad under a point, else the terrain. Also `IsOnQuad` 0x561050, `GetNormalAt`
  0x561150, `RemoveQuadsOf` 0x560E70.
- The slots 29 / 30 of the world (`HeightWithBridges` 0x5618E0 / `HeightWithBridges2` 0x561930) combine it with the terrain
  height. This is why units walk on bridges and stairs on the client.

**Day light** [V]:

`LoadDayLightTable` 0x563930 reads `config/lights[cave]<world>.ini`:

- The sections are "sunlight", "ambient" and "sky" (the string at 0x790064). The "sky" table `+0x52c` feeds the sky / fog colour.
- The keys are "hourNN" (characters 4..5 are the hour). The values are r g b / 255, alpha 1.
- Each value is filled linearly from the previous listed hour to this one, into 24 rgba entries at `+0x22c / +0x3ac / +0x52c`.
- The hours must be listed in ascending order. The fill runs only while the previous hour is below the new one. So a key out of
  order sets its own entry and leaves the gap before it unfilled.

`UpdateDayLight` 0x566360 runs in every `Render`:

1. Nothing happens when the render globals flag 1 is clear.
2. `UpdateZoneExitEffectStates`. The hour `h` = fmod of the world hour.
3. Indoor: the hour-0 entries, the light direction (0.5, 0.5, -0.7071), the fog density `g_0x79BED4`, the sky recoloured black.
4. Outdoor:
   - The fog density is `g_0x79BED4` (day) over 6..18 h and `g_0x79BED0` (night) over 22..2 h, linear in between (2..6 h,
     18..22 h). `+0x6dc = 0x80`.
   - The three tables are interpolated between the entry `floor(h)` and `(floor(h) + 1) % 24`.
   - **Elevation**: over 4..20 h it is `30 + 30 * (1 - |h - 12| / 8)` degrees (30 at 4 h and 20 h, 60 at noon). Otherwise it
     is `30 + 45 * d / 4`, with `d` the hours past 20 h or before 4 h (75 at midnight: the night light comes from high up).
   - Azimuth `h / 24 * 2 pi`. The direction `(cos az cos el, sin az cos el, -sin el)` goes into the sun light `+0xd4..+0xdc`, its
     colour into `+0x98..`.
5. It writes `+0x6cc` sun and `+0x6ac` ambient (0.8 * sun when the ambient entry of `floor(h)` is zero).
6. `+0x6bc` = a copy of the ambient colour (not the fog).
7. The fog-table colour becomes the D3D fog colour `0xFFRRGGBB` (render globals `+0x14`).
8. `CSky::Recolour(ambient copy, sun, fog colour)`.
9. When the hour has passed a whole hour since `g_0x78FF38` (reset to -1 when `h` goes back): `CTerrain::SetSunLight`. The
   function returns 1 on that hourly update.

`GetEnvironmentMask` 0x56D9F0 (stance bits, world name, day / night, indoor / outdoor, weather `+0x7a8`) selects the ambient
sounds and the music.

### 8.1 The client unit: sounds, hit effects, skins, part names (`CUnitClientSpecific`) [V]

The rest of the client unit (the net sections, the animation playback, the move replay) is in `combat.md` 8.

**`UpdateAnimSounds` 0x534B60** (called from `Update` every frame):

- The clip entry is `animSystem +0x40`, its time `+0x60`. A new entry restarts `lastAnimTime +0x2c` at 0. Nothing happens when
  the time did not move.
- The clip class is `entry +0x14 & 0x3C0000`:
  - `0x040000` (plain) and `0x200000`: the clip's sound event between the last and the current time (`GetAnimSoundName`;
    priority 1000 for 0x040000, 0 for 0x200000).
  - `0x080000` (swing / hit; skipped when the local player's mode is 3): the loop sound `+0x88` is stopped. When the time crosses
    the clip's hit frame `entry +0x40`, a camera shake at the unit, of strength `UnitProto +0x30` (the "Detonation" column, read
    as a float; 5.0, 0.25). Heroes (kind 0x32) with the miss flag `CUnit +0x256` set also play `weapons\miss.wav`. Then the clip's
    sound plays as the **voice** `+0x90`. The voice is not restarted while the previous voice is still playing or pending.
  - `0x100000` / `0x140000` (steps): up to four step frames `entry +0x30..+0x3c` (stored + 1; the value 1 ends the list). When
    the time crosses one:
    - the step sound for the terrain material under the unit (`GetStepSoundName`), unless the unit has the buff 0x10 (silence);
    - then, unless the stance `+0x264` is 0 (crawl): the camera shake as above, and a **footprint**.
  - `0x180000`: the sound becomes the loop sound `+0x88`.
  - `0x1C0000`: the loop and the voice are stopped, then the sound plays (priority 1000).
- Every sound is `Play3D(name, priority, unit position, 8, 40)`.

The footprint is made when the race (`RaceModel` = `CUnit::GetRaceModel` 0x530970, old name `CUnit::GetProto`) has a Footprint
Type `+0x10c` >= 0 and Leg Segments `+0x110` in 1..8:

- The part is `ll%d` for even step events and `rl%d` for odd ones. First Step Right `+0x11c` swaps them.
- The print is placed at the part minus half its size along the facing, and rotated to the facing.
- Its strength is `UnitProto +0xb0`, times 0.75 when sneaking (stance 1). `UnitProto +0xb0` is the unit's **Detections Sight**
  value: `UnitProto::SerializeFields` 0x52D740 writes the tag 0x18 Peripheral, 0x19 the six Senses `+0x98` and 0x1A the six
  Detections `+0xb0`, in the same order as the database spreadsheet columns
  (`... Skills Peripheral | Senses Sight .. Tracking | Detections Sight .. Tracking | ...`). The footprint code reuses this
  value [V].
- It is visible when the world is not a playable zone or the unit has flag 0x400000.
- `CWorldClient::AddFootPrint(.., (left << 16) | type, ..)`. The prints are chained 4 + rand(0..3) at a time (`+0x80` / `+0x84`).

The miss flag `CUnit +0x256` is a 0 / 1 flag, not a bit field [V]:

- `CUnit::SetAnim(anim, sub, start, flag)` 0x52EA90 stores the byte `+2` of the head entry.
- That byte is 1 only when `CUnitServer::StartAction` 0x5494D0 gets miss = 1 from `ExecuteCombatOrder` (its `ResolveHitChance`
  missed). `DispatchQueuedOrder` passes 0. Every queue builder writes 0 (`AnimQueue_AddEmpty` / `AddByte`), and the camp screens
  pass 0.
- The client tests it only for non-zero. Heroes then play `weapons\miss.wav` (`GetAnimSoundName` 0x534760 returns it for any
  non-zero flag).

**`v46_PlayHitEffect` 0x537500** is slot 46. `CUnit::ReadNetState` section 4 calls it when the HP ratio of a body part drops,
with (part 0..5, drop, packed-stats byte `+0x107`).

- Nothing happens with flag 8 or a drop <= 0.0001.
- The sound is `weapons\<set>\<material>\1.wav` (priority 1000).
  - The set comes from the u16 `CUnit +0x350`: a weapon kind below 0x10, else `UnitProto[+0x350 - 0x10] +0x7c`. The values: 0,
    1, 13 slash; 2, 3, 5, 6, 10 pierce; 4, 11 crash; 9 hands1; 12 hands4; 14 hands6; 15 hands7; 7 / 8 none.
  - The material is the race's Skin Type (`RaceModel +0x118`). For heroes, the first worn armour that covers the part gives the
    material record (the table 0x73EC78 per part: head slot 0; torso 1 then 3; arms 1, 3, 6; legs 2, 4, 5). The record is in
    `g_0x7C86D8` (0x50 bytes, index = armour id & 0xFFFF). Its name `+4` maps Crystal / Bone / Stone -> `stone`, Metal ->
    `Metal`, anything else -> `leather`.
- With the unit flag 0x80, a blood particle appears at the part (`hd bd lh2 rh2 ll2 rl2`, attach modes 1 / 7 / 3 / 4 / 5 / 6).
  - The particle depends on the Blood Type `RaceModel +0x108`: 1 / 5 0x200F, 2 / 6 0x2031, 3 / 7 0x2032, 4 / 8 0x2033.
  - The scale is `part +0x198 * 2.5`. The intensity is the drop, clamped to 0.1..1.
- For the blood types 1..4 there is also a blood print (`AddBloodPrint`) under the part.
  - It is offset randomly by up to `min(+0x144, +0x148, 1)`, in 0.02 steps.
  - Its size is `(part +0x1a8 + +0x1ac) / 2 * 0.3` by three times that. Its kind is `(type - 1) << 16 | rand(0..1)`.

**`BuildSkinTextures` 0x536670** [V] is the run-time twin of the skin composition of `PrebuildUnitSkinsAndModels` (section 8
above). It works on the replicated equipment `armorIds +0xa0` / `weaponIds +0xbc`.

- Callers: `UpdateSkinTextures` 0x536100 (slot 29) rebuilds BOTH texture sets of a hero: the primary set (mode 1) and the
  secondary set (mode 0). `UpdateSecondaryTexture` 0x536220 (slot 30) rebuilds the secondary set only.
- Mode 0: `mo%ds` / `prot%ds`, 128. The armour slot 0, then the active weapon (`CUnit +0x26c` <= 3).
- Mode 1: `mo%dp` / `prot%dp`, 256. The base skin `<prefix>skin_%.2d.mmp` (`skin_00` when the proto index `+0x18` is out of
  range), the armour slots 3..6, then the slots 1 and 2, the one with the smaller `ArmorProto_GetWearOrder` first.
- Every layer name is `<CUnit +0xa4 prefix><model name>.mmp`. `BuildEquipmentList` gives the 12-byte layer records.
  `ComposeAndSaveLayers(out, records, names, 3, 0, 0x5551)`.

**Voice queue and lip sync** [V]:

- `PlaySound` 0x537D80 (slot 51; id, kind) keeps the queue `+0x9c`. It is a sentinel list of
  `{id, kind, countdown 3, handle, talking flag = kind 0x2B}`.
- It first drops the queued entries that the new kind supersedes (`SoundMatchesKind`: 0xD over 9, 0xE over 1, 0xF / 0x10 / 0x13
  over 3, 0x11 over 5 / 6). It also drops the finished ones (`SoundEntryFinished` 0x537FD0: no channel and no pending sound for
  the handle).
- With an empty queue the sound starts at once (kinds 2 / 0x1C only when the previous voice `+0x90` is done). A talking entry
  sets the unit flag 0x800000.
- With a busy queue only the kinds 0x1D..0x1F, 0x23..0x26 and 0x2A are queued. The rest are dropped.
- `StopSounds` 0x538040 (slot 52) stops all sounds and clears the flag.
- The mouth texture `+0xcc` (`LoadMouthTexture` 0x538DB0: `%smouth_%.2d` for heroes, `%smouth` for others; kind 0x3D) holds two
  frames.
- `SetMouthOpen` / `SetMouthClosed` 0x538ED0 / 0x539010 copy one of the frames into the body texture, at the mouth rect of the
  race model, on every mip level. The rect is `UdbRaceModel +0x158 / +0x15c` (position) and `+0x160 / +0x164` (size) on a
  256-wide skin: the sheet fields FLD47..50 "Unk47..50". The copy uses `Texture_BlitRectAllMips` 0x533980 (DirectDraw Blt +
  GetAttachedSurface).

**`UnitProto::BuildModelPartNames` 0x535CB0** (`this` is the 0x120 `UnitProto` row). Its only caller is
`PrebuildUnitSkinsAndModels`, when the look record has no part list of its own.

- The part table 0x73EC24 has three rows of seven inline 4-byte names: head `hr hd`, body `bd rh1 rh2 rh3 lh1 lh2 lh3`, legs
  `hp rl1 rl2 rl3 ll1 ll2 ll3`.
- For every armour id (row `g_0x7C8718 + (id >> 16) * 200`), the armour's slot kind `+0xc` chooses the row (0 head, 1 body, 2
  legs; others are skipped). The row yields `hr.%.2d.armor%.2d` (proto `+0x10`, armour `+0x18`; skipped when the proto has no
  hair, -1) or `%s.armor%.2d` (part, armour `+0x18`).
- Then `Weapon_ListModelParts` for each weapon id.
- The second output is the 21 base parts, with `hr` -> `hr.%.2d` (dropped without hair).

**CWeather** (`+0x6f4`, 0xc8 bytes, vt 0x73F4C8) [V: the ctor stores the vtable at this + 0x6F4 = g_0x7AFCAC]: the rain / snow
particles and sounds. `CWeatherSound::SetRain` 0x4E3FC0 is called from message 0x70 and `SetWind` 0x564190 from 0x72. It is
updated with the camera position in `Render` (`CEffectSoundObj::Update`). Its own module (0x4E3000) was not read for this page.

**Camera** [V]: `+0x210` (`SetCamera` 0x565670) is the CCamera whose position bounds the terrain window and the grid window.
`CameraLookAt` 0x5662B0 (message 04) moves it to a point. The view-point message `40` carries the focus point of `g_0x7AF7C8`
(the CCamera): its target `+0xE0`, or its eye `+0x1C` while it is free or plays a .cam (`CCamera::GetFocusPoint` 0x40FB20).

## 9. Function index

**Players (0x664000):**

- `CPlayer`: `CPlayer::ctor` 0x664BF0, `dtor` 0x664E20, `Reset` 0x665380 (= `Init` 0x665010 / `Done` 0x6650E0), `ClearTracked` 0x6651A0,
  `ResetReplication` 0x6651D0, `ClearAll` 0x665200, `OwnsUnit` 0x665440, `AddItems` 0x665470, `ClearItems` 0x665550,
  `HasQuestItemById` 0x665640, `RemoveQuestItemById` 0x665780, `RemoveItemById` 0x665870, `SetConnection` 0x665950,
  `SetNetStream` 0x665990, `ClearNetStream` 0x665A10, `SetPlayerIndex` 0x665A60, `TrackUnit` 0x665A70, `UntrackUnit` 0x665B50,
  `TrackItemId` 0x665BE0, `SetParty` 0x665CC0, `DetachDeadUnits` 0x665D20, `PurgeSyncedItems` 0x665DE0.
- Helpers: `NetFatalError` 0x664B70; `HeroRecordArray` 0x664160 / 0x6641D0 (`HeroRecordArray::dtor` / `HeroRecordArray::Serialize`);
  `HeroRecord::Assign` 0x664950.
- `CPlayerClient`: ctor 0x666D10, dtor 0x666FD0, `Init` 0x667230, `Done` 0x667510, `ResetStreams` 0x667580, `Reset` 0x667600,
  `SendClientState` 0x667680, `FlushSendStream` 0x667810, `DispatchPackets` 0x667970, `Update` 0x667A30, `AppendStream` 0x667B40,
  `OnUnitAdded` 0x667BA0, the handlers `OnMsgNN_*` 0x667C20..0x66A620 (section 5), the senders `SendMsgNN_*` 0x66A720..0x66B300
  (section 4), `StopRecording` 0x669750.
- `CPlayerManager` 0x66C0F0..0x66C3C0.
- `CPlayerServer`: ctor 0x66C540, dtor 0x66C770, `Init` 0x66C9A0, `Done` 0x66CC50, `ClearLists` 0x66CE50, `EnterWorld` 0x66CED0,
  `LeaveWorld` 0x66CF00, `Reset` 0x66CF20, `Disconnect` 0x66D020, `ClearKnownObjects` 0x66D090, `FlushSendStream` 0x66D100,
  `Update` 0x66D270, the senders 0x66D490..0x66F2C0 and 0x66F840, `RemoveTrackedUnit` 0x66DC90, `IsUnitVisible` 0x66E110,
  `UpdateVisibleSet` 0x66E130, `ResendItemValues` 0x66F080, `ChangeMap` 0x66F310, `ResendParty` 0x66F450, `Respawn` 0x66F4C0, the
  handlers 0x66F890..0x671060 (section 4), `Formation_ComputeOffsets` 0x66FD70.
- `CMappedResource` 0x671280..0x6725E0: the .res mapping (layout in net-notes.md, unchanged).

**World (0x560000):**

- `CBridgeManager` 0x560650..0x561150, 0x561800 / 0x561840.
- `CWorldClient`: ctor 0x5612F0, dtor 0x561B00, `Init` 0x561E50, getters 0x561890..0x5619D0, `CreateSky` 0x562F70,
  `PinItemsAndSpells` 0x5630B0 / 0x563190, `Done` 0x563290, `InitClientResources` 0x563710, `LoadDayLightTable` 0x563930,
  `TerrainHeightClamped` 0x563F70, `GetHeight` 0x564070, `FindNearestPartyUnitFor` 0x5640A0, `SetWind` 0x564190, `Update` 0x5641F0,
  `AddObject` 0x5647E0, `RemoveObject` 0x564BE0, `ClearAll` 0x564E70, `ClearVisibleEffects` 0x565090, `ActivateObjectBridges`
  0x5651A0, `ApplyObjectVariables` 0x5652E0, `SetNamedObjectState` 0x565380, `FindTexture` / `FindMaterial` 0x5655D0 / 0x5655F0
  (0x5655F0 was listed as `CWorldClient::FindTexture`), `SetCamera` 0x565670, picking 0x5656A0..0x565F60, `SelectObject` /
  `DeselectObject` 0x566030 / 0x566100, `CameraLookAt` 0x5662B0, `SendPause` 0x566330, `SetPaused` 0x566350, `UpdateDayLight`
  0x566360, `CreateMoshkaEffect` 0x566C20, net stream attach 0x566CB0..0x566F30, `CreateHeroUnits` 0x566F70, `RemoveHeroUnits`
  0x567400, zone exits 0x567440..0x5677F0, `ReadItemObjects` 0x567950, `ReadSpellsAndItems` 0x567A60, `LoadZone` 0x567AB0,
  `PrebuildUnitSkinsAndModels` 0x568800, `ToggleWireframe` 0x569970, `GetConnection` 0x5699F0, stats flags 0x569A10..0x569B20,
  `RenderDebugPolylines` 0x569D60, `Render` 0x569E40, `ClassifyCellObjects` 0x56A990, `RenderObjects` 0x56AFE0,
  `PickTerrainPointRaw` / `PickTerrainPoint` 0x56BF30 / 0x56C350, `BuildShadowReceiverMesh` 0x56C750, `ShowFloatingNumber`
  0x56CE40, prints 0x56CE90..0x56D740, `ResetDisabledShadowBuffers` 0x56D7A0, `AddVisibleObject` 0x56D7E0, `GetEnvironmentMask`
  0x56D9F0, `CollectObjectsNear` 0x56DAF0, `ReloadMouthTextures` 0x56DE80.
- Others: `CWeather::dtor` 0x5616C0, `World_BuildObjectVarName` 0x5654F0, `Hero_BuildEquipmentEntries` 0x5683D0.
- Containers and sorts 0x56DEC0..0x578400 (`ObjGrid_*` 0x570730..0x5728D0, `ScreenRects_*` 0x5717B0 / 0x571800 / 0x5736D0,
  `UnitRecord_*` / `RenderObj_*` STL sorts).
- Glue `Game_* / World_* / Session_*` 0x578560..0x578E30 (see `functions.tsv`).

**Client unit** (section 8.1; the rest of `CUnitClientSpecific` is in combat.md 8): `UpdateAnimSounds` 0x534B60,
`UnitProto::BuildModelPartNames` 0x535CB0, `BuildSkinTextures` 0x536670, `v46_PlayHitEffect` 0x537500. The slot thunks:
`CObject3D::Draw_v22` 0x516460 (old name `CMapObject::Draw_v22`), `CObject3D::DrawWithScreenRect_v23` 0x516420 (old name
`DrawWithScreenRect_v23`), `CObject3D::RenderShadow_v24` 0x516490 (old name `RenderShadow_v24`).

**Left to the server / session page** (read only as entry points):

- `CWorld::ctor / CreateManagers / Done / dtor` 0x55EAB0..0x55F8E0 and the CWorld getters 0x55EB30..0x55EC50;
- `CWorld::CloneItem` 0x55E940, `FindUnitById` 0x55FB00, `SetTime / SetTimeScale / GetHourAndRate / IsNight / NightFactor`
  0x55FB30..0x55FC50;
- the RefHolder / RefListPair helpers 0x55F190..0x55F8E0, `ObjList_WriteStream` 0x55E8A0, the record copies
  0x55E1C0..0x55E510, `World_MapPath / World_InitWorkDir` 0x55E990 / 0x55EA10;
- `CWorldServer::ReplicateToPlayer`, `SendZoneState`, `SendPlayerPosition`, `PlayerIn / PlayerOut`, `GetZoneExit`,
  `CollectLootUnitsFor`, `StorePartyFromUnits`, `ClearPartyItems`, `BroadcastGameTime`, `GiveExperience`, `OnUnitDied`.

## 10. What is not known

- The duplicate receiver triangles of a bridge owner with several walkable quads were confirmed live (section 8). Whether the
  doubled triangles look darker on screen was not checked.
- The module of `CWeather` (0x4E3000) was not read for this page.

## 11. Corrections to earlier notes

This page was first written on 2026-10-27 from the typed Ghidra decompiles. Later work rounds re-read parts of it. When each
part was checked:

| part | checked |
|---|---|
| The open points of the first version: the senders of `0x0C`, `0x19` and `0x12` (disassembly of 0x66D730 / 0x66C340 / 0x4B6EB6); the write-only fields `CWorldClient +0x7c0` / `+0x6dc`, `+0x228` and `vt[37] / vt[38]`; the type ids 0x54 / 0x5d; the `0x73` records; message `0x38`; the `0x40` tail and the `0x0E` words; `CPlayerServer +0x44`; `CPlayer +0x108` | T3 pass 2026-11-02 (log in [evidence/t3-settled.tsv](evidence/t3-settled.tsv)) |
| The `40` record on the client (section 6), the skin composition (section 8) | deep read 2026-11-03 |
| `RenderObjects`, `BuildShadowReceiverMesh`, `PickTerrainPointRaw`, `UpdateDayLight`, the hour order of `LoadDayLightTable` (ws round) (section 8); the client unit (8.1) | deep read 2026-11-06 |
| `UnitProto +0xb0` (Detections Sight) and the miss flag `CUnit +0x256` (8.1). Both were open questions of the T5 deep read | settled 2026-11-06 |
| `CWorldClient +0x228` has no other access | whole-exe disassembly index 2026-11-06 |
| The client-side fog of war and the duplicate receiver triangles (section 8) | live 2026-11-06 |
| The camera focus point of message `0x40` (sections 2 / 8) | T7 round g02 |
| The voice queue and the lip sync (8.1) | T7 round g10 |
| `SendMsgString` and the unreached senders (sections 4 / 5) | T7 round n03 |

The corrections:

| file | wrong | right |
|---|---|---|
| this page 1 (earlier text) | the decompression at 0x4A5790 | nothing is at 0x4A5790; `MsgStream_Decompress` 0x47D970 inflates (corrected by net-transport.md 7) |
| this page 8 | `BuildShadowReceiverMesh` 0x56C750 named RenderShadowVolume | it builds the receiver geometry of one caster (terrain cells and bridge-owner parts) |
| this page 8.1, 5 (0x19) | `v46_PlayHitEffect` 0x537500 named `PlayAnimation`; the `0x19` sender listed without its class | slot 46 plays the hit effect; the `0x19` sender is `CPlayerServer`'s `SendMsg19_Dialog` |
| this page 9 (T5 open question) | `UnitProto +0xb0` footprint strength: is the column order off by one? | no: it is the Detections Sight column (`UnitProto::SerializeFields` 0x52D740; section 8.1) |
| this page 9 (T5 open question) | `CUnit +0x256` bit meanings | a 0 / 1 miss flag, not a bit field (section 8.1) |
| multiplayer-protocol.md 5 | `0x00` server -> client = "the world snapshot / tick" | `0x00` = `{u32 player object id}` (`OnMsg00_PlayerId`); the snapshot is `0x02` (zone state) and the periodic "tick" bytes are `0x60` / `0x07` / `0x81 gtime` |
| multiplayer-protocol.md 5 | `0x05` = "the players' arrival points" | `0x05` = the object lists of a loot / shop batch (`SendMsg05_06_Items`), always followed by `0x06` |
| multiplayer-protocol.md 5 | `0x04` = "u32 id, u32 tick, u8 1: an event on a unit" | `0x04` = `{f32 x, y, z, u32, u32}` camera jump (`SendMsg04_CameraAt`); the unit event is `0x0B` |
| multiplayer-protocol.md 5 | `0x42` "47 bytes, unknown", `0x43` "body gone" | `0x42` = `{u32 id}` unit removed from the view; `0x43` = `{u32 id}` unit died (death blood on the client) |
| multiplayer-protocol.md 5 | `0x0B` = "the new hero's unit id" | `0x0B` = the generic unit event / order feedback; `{id, 0xFF}` is only the respawn case |
| multiplayer-protocol.md 4 | `0x34` = `SetOwnerField270`, `0x35` = `SetAttackMode` | `0x34` -> `CUnitServer::RequestWeapon`, `0x35` -> `RequestStance` (combat.md already renamed the unit side) |
| multiplayer-protocol.md 4 | `0x10`, `0x02`, `0x03-0x07`, `0x3B`, `0x50` unknown | see section 4 |
| net-notes.md | CPlayerClient 0x5128 bytes, `+0x2898 DeltaCodec` | 0x50f8 bytes (0x5128 is the server); no DeltaCodec member |
| net-notes.md | CPlayerServer `+0x5110 / +0x5114 party unit array`, `+0x5120 danger level (1 low stats, 2 combat)` | `+0x510c` ObjRefCArray of the *visible* units (data `+0x5110`); `+0x5120` = party mode 1 hurt / 2 fighting as defined in `SendMsg60_PartyStatus` |
| net-notes.md | CPlayer `+0x118 id CList of object ids to resend` | the synced party item ids (durability message 0x14) |
| net-notes.md | server -> client `0x82 name`, `0x12`, `0x15`, `0x16`, `0x18`, `0x19` unexplained | section 5 |
| functions.tsv | `CWorldClient::SendLeaveFlag`, `Game_SendLeaveFlag`, `SendMsg10_Flag` | the pause flag (clock button) |
| functions.tsv | `WorldClient::OnTick`, `OnNewHeroId`, `CPlayer::CallSlot2WithKind9`, `CObject3D::GetPartBounds` at 0x5647E0, `CWorld::IsNight` at 0x56D9F0, `CBridgeManager::AddBoxFaces` at 0x5651A0, `CUnit::SetProto2ByName` at 0x566F70, `CPlayer::ClearAll` at 0x564E70 | mis-attributed names: see `functions.tsv` (`OnMsg00_PlayerId`, `OnMsg0B_UnitEvent`, `SendMsg09_Ready`, `CWorldClient::AddObject`, `GetEnvironmentMask`, `ActivateObjectBridges`, `CreateHeroUnits`, `CWorldClient::ClearAll`) |
| flows.md 236 | `CWorldClient::v6` "slot 6 default" | the per-frame `Update` |
| pathfinding.md 320 | "`OnMsg_UnitMoveState` stores the path" | it only decodes it into a temporary unit; nothing is kept unless the debug flag `g_0x79BE70` draws it |
| this page 1, 5, 6, 7 (until 2026-11-06) | flag 0x400000 = "party unit"; `CPlayerClient +0x50d8` = "party unit ids" | the message-0x60 list is the server's VISIBLE set (`+0x510c`: party units and what they see); flag 0x400000 = visible to the party; in a playable zone the client draws only those units (fog of war) |
| this page 1 / 8 RenderObjects | flags 0x200 / 0x400 = "animation-budget candidate / animation enabled"; "at most `max(10, visible / 8)` ... (the animation budget)"; `g_0x79BD24` "frames" | 0x200 = cacheable lighting, 0x400 = lighting cache valid (`Draw` sets it with `+0xEC` = `timeGetTime`); a **relight** budget of `max(10, stale / 8)` newest-lit stale objects; `g_0x79BD24` = AppSettings `LightingFreq` in ms |
| this page 8 RenderObjects | shadows under "a shear matrix `sun up * -0.02`"; `+0x28` "world position" | a translation by `-0.02 *` the CAMERA up axis (`g_0x79B2DC` = `CCamera +0x34`), a depth bias; `+0x28..+0x30` = the position rotated into view axes (sort depth `+0x30`) |
| this page 8, 5 (0x19), `structs.tsv` | `HideObject` / `UnhideObject`, `+0x7bc` "hidden object ids" | `SelectObject` / `DeselectObject`: flag 0x10 and the selected list `+0x7bc` (the SelectionType 1 arrows); message 0x19 mode 0 selects the speaker, mode 3 deselects all |
| this page 8 Day light | "sun elevation `30 + 45 * bell(4..20 h)`"; `+0x6bc` "fog" | 4..20 h: `30 + 30 * (1 - abs(h - 12) / 8)` (60 at noon); night up to 75 at midnight; `+0x6bc` is a copy of the ambient colour, the fog colour goes to the renderer |
| this page 8 Frame | `Net_TickAll` once per frame | four times per `Render` |
| `terrain-lighting.md` 10.3 | "the object-receiver branch (`ClipTriangleB`, list `CWorldClient +0x1F4`) is dead code"; "A print centred on a bridge quad gets no mesh" | `+0x1F4` is the CBridgeManager quad list (filled by `AddQuad`); prints (objects = 1) and unit shadows (objects unless the caster has walkable parts) are clipped onto the bridge-owner parts; a print on a bridge gets no TERRAIN mesh but does get the bridge mesh (page not owned by this round: reported) |
| `data-sound.md` 3.1 row 33 / `functions.tsv` | "`+0x118` also selects the animation set (`CUnitClientSpecific::PlayAnimation` 0x537500)" | 0x537500 is slot 46 `PlayHitEffect`; the field it reads is `RaceModel +0x118` Skin Type (hit-sound material), not `UnitProto +0x118` Weapon 1 (reported) |
| `functions.tsv` | `CUnitClientSpecific::BuildArmorModelNames` 0x535CB0; `CMapObject::PickTest_v22` / `GetScreenRect_v23` | `UnitProto::BuildModelPartNames` (`this` = the 0x120 row); slot 22 = `Draw` without a rect, slot 23 = `Draw` recording the screen rect (`functions.tsv`) |
| this page 2 / 8 (t7 g02) | message `0x40` = "the active camera position" (`CObject3D::GetActiveTransformPtr`) | `CCamera::GetFocusPoint` 0x40FB20: the camera's look-at target `+0xE0`, or the eye `+0x1C` only while the camera is free / playing a .cam [V] |
| this page 8.1, functions.tsv (t7 g10) | `BuildSkinTextures` callers `UpdateBodyTexture` / `UpdateHeadTexture`; `Stream_ReadPackedBlock` 0x533980 "bit-packed stream block"; `IsSoundLoaded` 0x537FD0; `ClearTargetCC` 0x538EA0 | `UpdateSkinTextures` (slot 29: both texture sets) / `UpdateSecondaryTexture` (slot 30); 0x533980 = `Texture_BlitRectAllMips` (the lip-sync mouth copy, all mip levels); 0x537FD0 = `SoundEntryFinished`; 0x538EA0 = `ClearMouthTexture` (+0xcc is the mouth texture) |
| functions.tsv (t7 g10) | `SpellName_Format` 0x5685E0 "spell name", `ArmorName_Format` 0x5686C0 "armor name" | both dead (no caller); 0x5685E0 formats the ARMOR model name, 0x5686C0 the WEAPON model name (prefix + `%s_%.2d.%s.%d`); renamed 2026-12-01 to `ArmorItem_FormatPrefixedModelName` and `WeaponItem_FormatPrefixedModelName` |
| this page 3, functions.tsv (T7 n03) | server `0x0D` also sent by `BroadcastMsgString`; `SendMsgString` 0x66D770 = "(opcode, C string)", sends 0x13 / 0x0D | `SendMsgString` always writes 0x13 and never reads its first argument, so `BroadcastMsgString` (script op 0x3a) only ever sends 0x13; 0x0D comes only from `SendMsg0D_MusicTrack` |
| this page 3 / 9 (T7 n03) | `SendMsg38` 0x66AF90 / `SendMsg0C_ItemValues` 0x66EAC0 sizes 1; senders of `07` / `36` full / `05` / `08` not listed | real sizes 74 / 120 (bodies = gap blocks 0x66AF91 / 0x66EAC1); unreached stand-alone senders 0x66B240 (`07`), 0x66A940 (`36` with any b), 0x66E7A0 (`05`), 0x66F1F0 (`08`), 0x66D7B0 (opcode + string) |

