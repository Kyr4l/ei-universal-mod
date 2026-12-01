# game.exe bug list

This page lists 36 bugs and bug candidates of the Russian game.exe. One of them (#25) is in its DLL 2DintMMX.dll. For each
bug the page gives the verdict, whether the shipped game can reach it, the effect and, where known, a fix. The bug
numbers are fixed: other pages refer to them. Pages next to this one: [spells.md](spells.md),
[world-server.md](world-server.md), [gs-functions.md](gs-functions.md), [items.md](items.md) and
[item-tables.md](item-tables.md).

## How the bugs were found

- #1..#23 come from the deep read of the 302 big functions on 2026-11-06 (round T5). Each candidate was verified a
  second time against the machine code and the shipped data. The raw check notes are in
  [evidence/t5-bug-checks.md](evidence/t5-bug-checks.md).
- #24 was found during the live checks of 2026-11-07.
- #25 was found in the [I] sweep of 2026-11-06.
- #26..#36 come from the T7 rounds of 2026-11-06 and 2026-11-07 (batches g04..g14, ed01 / ed02, n01..n05). Their
  private round notes are merged into this page.
- An earlier bug is already settled: the sound-source respawn test ([gs-functions.md](gs-functions.md) section 5).
  um-engine fixes it with `GSWorld::RandomizedSoundSources`.

How the checks were made:

- The exe was read offline. The sources were the Ghidra decompiles (`dec2/`) and the machine code of a copy of the exe
  (`navmesh/game_engine.exe`), disassembled with capstone. Both are in the private work folder `_cpr/claude-re/` and are
  not published. "Decompile line N" means line N of the Ghidra decompile of that function.
- The data checks used the game data in `drive_c/Evil Islands/res` and `maps` (the data the Russian exe loads) and
  `Universal-Mod/res`. Universal-Mod (UM) ships its own items.idb and spells.sdb in databaselmp.res. It ships no
  quests.qdb and no ambient sounds. The game data is not published.

## Terms

- **Verdict.** CONFIRMED: the code does what the bug says. REFUTED: it does not. UNSURE: the question is still open. A
  verdict can add "dead code" (nothing runs the code), "design" (the code works as its authors meant) or "moot" (the bug
  cannot change the outcome).
- **Reachable.** Whether the shipped game, with its own data, can run into the bug.
- **Effect.** What happens when the bug runs: none, cosmetic, gameplay, crash or security (another player or a crafted
  file can crash the game or corrupt its memory).
- A CONFIRMED or REFUTED verdict comes from reading the machine code, the decompile and the data ([V]). It is not a test
  in the running game ([V live]) unless the bug says so.
- **SpellAddon.** No SpellAddon setting ([docs/SpellAddonInfo.en.md](../SpellAddonInfo.en.md)) covers any of the 23
  bugs #1..#23. SpellAddon only widens #17 (`possessioncharmlink`, `newspells`).

## Overview

| # | verdict | reachable in the shipped game | effect | one line |
|---|---|---|---|---|
| 1 | CONFIRMED, dead code | no (the client never sends 1 or 2) | none | The tame arm cannot run. Steal and tame are cut features. |
| 2 | CONFIRMED | yes, every smoothed path | cosmetic | The straightness uses 2·frac(x) twice. y is ignored. |
| 3 | CONFIRMED, moot | no (only a bad hero proto) | crash either way | The caller dereferences the null proto first (0x66225D). |
| 4 | REFUTED | - | none | The owner check is in ExecuteCombatOrder (0x54D9E9). A side question on respawned hero ids is open. |
| 5 | CONFIRMED, design | no effect | none | Every name in a vanilla remove list is a quest item. |
| 6 | CONFIRMED | no (no duplicate NID in 210 .mob files) | gameplay (broken mob only) | The later descriptor overwrites the earlier one, which leaks. |
| 7 | REFUTED (correct omission) | - | none | ResetUnitEffects is a limb-HP refill for a zone being left. |
| 8 | CONFIRMED | yes, every multiplayer packet and the server list | security (remote crash) | The LZ raw length and the input end are not checked. The output side is safe. |
| 9 | CONFIRMED | yes, shadows and prints on multi-part bridges | cosmetic | The owner geometry is emitted once per walkable quad. |
| 10 | CONFIRMED | rare (a light below the caster) | cosmetic | An upward light sum is kept. The shadow most likely vanishes. |
| 11 | partly REFUTED | no | none (a crash only if the "" party was removed) | A missing "::" or an unknown party resolves to the default party, not to null. |
| 12 | CONFIRMED | no (malformed script only) | crash | Script / DeclareScript at the end of the file (EOF) dereference a null cursor. |
| 13 | CONFIRMED (condition: one message > 12 lines) | modified multiplayer client only | security (heap corruption) | The trim erases the list sentinel. |
| 14 | CONFIRMED | yes, a repeated dialog voice line | cosmetic (sound) | A cache hit on a decoded mp3 skips AIL_set_sample_file. |
| 15 | CONFIRMED | yes, every ambient one-shot | cosmetic (sound) | Pan 0..100 covers only the centre to one side. |
| 16 | CONFIRMED, design | yes (map fires) | none | The burn area of fire objects is permanent. |
| 17 | CONFIRMED | no (only the SpellAddon unlock or scripts) | none (a stuck cast record) | A charm failure jumps past phase = 3. |
| 18 | REFUTED | - | none | The limit is a real float (30.0 / 100.0). |
| 19 | CONFIRMED | yes, Ingos night, Gipat morning and night | cosmetic (sound) | The count comes from the day folder. 80 % of the Ingos night one-shots are silent. |
| 20 | CONFIRMED | no (loose .bmp textures only) | crash / garbled texture | Rows = width, row length = height. byteSize is not set. |
| 21 | CONFIRMED | no (mod data, or a UM save without UM) | crash | A null weapon / armour row is read at +0xC. |
| 22 | CONFIRMED | no (no weapon / armour with M.Type none) | crash | FinishItem returns null, then `+4 += 1`. |
| 23 | CONFIRMED, dead code | no (no caller) | none | Its own +0xFC record against the parent's. |
| 24 | CONFIRMED (data mismatch, 2026-11-07) | yes, with the western speech.res | sound | The Russian exe's briefing voice path `t\` / `s\briefing\...` is not in the western speech.res, so briefings are silent. |

#25..#36 came later. This table sums them up from their sections.

| # | verdict | effect | one line |
|---|---|---|---|
| 25 | CONFIRMED | cosmetic (a one-pixel alpha smear) | In AlphaOver, pixel 0 of each group of four reads the alpha of pixel 1. |
| 26 | CONFIRMED | Cyrillic names and passwords are refused at random | `movsx` before the CRT printable test. |
| 27 | CONFIRMED | minor visual | The last fade step wraps the alpha back to opaque. |
| 28 | CONFIRMED | cosmetic | The casting bias record index is off by one. |
| 29 | CONFIRMED, exotic | crash at start-up | `rand() % (count - 1)` with exactly one file. |
| 30 | CONFIRMED | a single-target trap hits the last unit, not the nearest | The distance limit is never lowered. |
| 31 | from the code | minor | A unit in two overlapping trap areas gets the spell twice. |
| 32 | from the code | low impact | An uninitialised attach offset; the primary skin texture is not null-checked. |
| 33 | from the code | crash or heap corruption | The save list sort uses a non-strict comparator. |
| 34 | from the code | crash | An unknown material name in a save is kept as a null material. |
| 35 | from the code, dead code | none | Editor leftovers (3ds import, old .ani system). |
| 36 | from the code, dead code | none | Unreferenced code found by the gap batches. |

## 1. CUnitServer::ExecuteInteraction 0x54F000: the tame branch cannot run

**Status:** CONFIRMED, dead code. Effect: none. This is a cut feature rather than a bug.

**Where in the code**

- The outer test in the machine code: `0x54F0BC mov eax,[esi+0x194]` (orderParam), `0x54F0C4 cmp eax,1 / je 0x54F0D1`,
  `0x54F0C9 cmp eax,ebx(0) / jne 0x54F431` (exit). Only the params 0 and 1 enter the block. So the later `== 2` arm
  (CUnitServer::OnProvoked, player message 0x16) can never run.
- On the server side, orders with param 2 do exist. Brain::OrderInteract 0x5D7CE0 mode 2 calls
  CUnitServer::QueueOrderInteract2 0x555480, which queues order kind 6 with param 2. The only caller chain is
  CPlayerServer::OnMsg36_Interact 0x670310 -> AiLogicPlayer::Interact 0x5D3CF0. Such an order walks to the target. Then
  ExecuteInteraction does nothing: no message, no aggro.
- On the client side, the shipped game never sends 1 or 2. CHudAbilityList::SetUnit 0x63F800 has the three rows
  compiled: `0x63F91F` skill0009 id 0 = science, `0x63F90A` skill0008 id 1 = steal, `0x63F8F5` skill0010 id 2 = tame.
  But the loop bound is 1 (`0x63FAC3 inc edi / 0x63FAC4 cmp edi,1 / jb 0x63F8C7`), so only the science row is built.
- The command-mode setter that would store another interaction id (code at 0x637FC0, writes +0x184) has no call and no
  pointer anywhere in the exe.

**Reach**

- Only a modified client can reach the branch, by sending msg 0x36 with interaction 2. (Interaction 1 from such a client
  does run the steal code.)
- Stealing and taming are cut features of the shipped game.

## 2. CAIMap::FindPath 0x5BB350: the straightness uses x twice

**Status:** CONFIRMED. Reachable on every path of 3 or more cells, that is all unit movement. Effect: cosmetic (only the
path shape). It is a copy-paste slip in the source, not design.

**Where in the code**

- `0x5BB807..0x5BB821` computes a = |goal.x - round(goal.x)| from `[esi+0x58]`.
- `0x5BB824..0x5BB841` computes b with the same expression, again from `[esi+0x58]` (the mover's goal x).
- `[esi+0x5C]` (goal y, stored at 0x5BB6xx as `pfVar2[0x17]`) is never read here.
- `0x5BB844..0x5BB86E` picks min(2a, 2b), which is 2a. It is pushed at `0x5BB8B4` as the last argument (straightness) of
  CAIMap::SmoothPathStart 0x5C46C0.

**Effect**

- The intended value was almost certainly min(2|dx|, 2|dy|): how far the snapped goal is from the cell grid.
- With y ignored, SmoothPathStart computes its diagonal-arrival penalty `(1 - straightness) * 2048` from the x fraction
  only. So the last turn of a smoothed path can differ from what the author meant.
- Nothing fails and no unit gets stuck. The path stays valid. Only its final bend changes.

## 3. Hero_InitStatsFromProto 0x513DA0: proto +8 is read before the null check

**Status:** CONFIRMED, but the check is moot: the only caller already dereferences the same null pointer first. Effect: a
crash in both cases (an access violation instead of the intended FatalError text). Not reachable with vanilla data.

**Where in the code**

- Units_FindProtoByName 0x5144D0 returns 0 for an unknown name (StringHash_FindOrInsert inserts an empty entry).
- `0x513DB2 call 0x5144D0`, `0x513DC3 mov esi,eax`, `0x513DD1 mov edi,[esi+8]` (reads the row index). The null test comes
  only later, at `0x513E0A test esi,esi` (-> FatalError "Can't find prototype (%s) for new HERO").
- The single caller CParty::InitHeroFromProto 0x6621F0 (`0x66227E call 0x513DA0`) does its own `0x662251 call 0x5144D0`.
  It reads `0x66225D mov eax,[esi+8]` with no check. So a bad name faults at 0x66225D before Hero_InitStatsFromProto runs.
- InitHeroFromProto's only caller is CParty::AddHero 0x6628D0. AddHero is called from PartyList::ResetToDefault, the
  mission script op 0x86 in SSCScript::Run, Console_Join, CWorldServer::OnMercenaryEvent, SpawnSingleHero and the camp
  screen.

**Reach and fix**

- Reachable only with a mod, mission script or save that names a hero prototype that is not in the units data. Vanilla:
  no.
- The value of a fix: a clean error message for modders, nothing more.

## 4. CWorldServer::LootUnit 0x5942D0: "the loot record is given to any looter"

**Status:** REFUTED as a bug. It is true that LootUnit itself does not compare the lobby index. But the owner check is
done earlier, when the loot order runs. Effect in normal play: none. A side question on respawned heroes is UNSURE (see
the end of this section).

**How loot records are made**

- Only CWorldServer::CopyHero 0x5947E0 makes records. It is called from CPlayerServer::Respawn 0x66F4C0 (`0x66F5AC`) in a
  session. The dead hero keeps its old id.
- The record holds: the old hero id; the lobby index of LobbyServer::FindPlayerById(old hero id) +0x30 (or -1); the lost
  money; the player's inventory +0xE0.
- LoadSave restores saved records.

**Where in the code**

- LootUnit's record loop matches only `record[+8] == unit id` (the unit id), which is right. It never reads the lobby
  index at +0xC.
- But every pick-up first goes through CUnitServer::ExecuteCombatOrder 0x54D960: `0x54D9D2 cmp [edi],6 /
  0x54D9D7 cmp [edi+4],0x18A95` -> `0x54D9E9 call CUnitServer::IsAggroTarget 0x54C760` -> `0x54D9F0 jne 0x54DBFD` (the
  order is dropped, 0x545F40).
- For a body flagged 0x20000000, IsAggroTarget returns !CWorldServer::HasLootRecordFor 0x5949D0(body id, looter id).
  HasLootRecordFor requires that the record's lobby index is the looter's lobby index or -1.
- So when another player orders a loot of your body, the order is dropped before ExecuteInteraction or LootUnit runs.
- CollectLootUnitsFor 0x594A30 (msg 0x60) uses the same rule to show each player only his own bodies.

**Paths that skip the check**

- Console_LootAll 0x5DF5B0 -> LootAllDeadUnits 0x593D60, the host's cheat console. The host collects every record,
  including the dropped inventories of other players. This is by design of a cheat.
- The steal branch of ExecuteInteraction (`0x54F36B`). The shipped client does not send it (see #1).

**Side question (UNSURE): respawned hero ids**

- The lobby lookup uses the hero unit id (LobbyServer player +0x2C).
- Respawn gives the hero a new id (old + 250000; decompile of 0x66F4C0, lines 61-80).
- Only LobbyServer::OnJoinUpdate 0x41AD80 rewrites the lobby +0x2C.
- If the client does not send its join again with the new id, a second death files the record with lobby index -1. Then
  anyone may loot it, and the owner's own lookup also falls back to -1.
- Live test: on the two-instance rig, die twice with items. Check whether the other player can loot the second body.

## 5. CWorldServer::OnNamedEvent 0x592090: the briefing "remove items" list only takes quest items

**Status:** CONFIRMED in the code, but no effect with the game's data: every name in every vanilla "remove items" list is
a quest item. Design (the list is a quest-item list), not a bug.

**Where in the code**

- Single player only (Lobby_IsAlive == 0).
- For each name of the briefing record +0x20: CItemManager::CreateItemByName, refcount +1. When the `vt[0x30]` type ==
  0x14: CPlayer::RemoveQuestItemById(player, item +0x4C). Then release (vt+0x10). Any other type does nothing.

**Data check**

- quests.qdb from `drive_c/Evil Islands/res/database.res` (the data the Russian exe loads). It was parsed offline: a
  tagged archive, briefing block = tag 2, field 5.
- 32 briefings have a remove list: s3, m4, z1, gogo1, z2, z11, s8_2, s12, z13_1, z14, z15, z17, z17_2, v19_1, s24, s25_3,
  z39, Sh41, Yc45, Yc47_2, Yc50, G53, D55_3, Gl64, jf67, Sn69_1, R72, pdm2, pdm4, pds0, v3, s12_5.
- Every one of the 41 names (White Wolf Hide, Awl, Knife, SackofGold, Map00, BrokenToy, Ogrekey1/2, ...) is in the
  quest-item block (block 5) of items.idb.

**Reach**

- Only a mod that lists a weapon, armour or potion name there would see "nothing removed".
- The created item is released again, so nothing leaks.

## 6. MobFile_ParseChunks 0x481F00: a duplicate NID replaces the earlier descriptor and leaks it

**Status:** CONFIRMED in the code. Not reachable with vanilla or Universal-Mod data. Effect with a broken .mob: the
earlier object is silently missing, and a small amount of memory leaks. This is a gameplay effect for that map. No crash.

**Where in the code**

- The hash insert walks the bucket: `0x482183 cmp [eax+4],ecx / je 0x4821AC`. On a hit it jumps straight to
  `0x4821B5 mov [eax+4],esi` (node value = the new descriptor). The old value is not released.
- The old descriptor is then never created (CreateObjectFromDesc runs once per hash entry) and never freed.
- The hash is local to one MobFile_Load 0x481660 call (`HashMap_Ctor_4833B0` on its frame). So only duplicates inside ONE
  file count.

**Data check**

- Every .mob was parsed offline. NID = 0xB002 for objects, units, levers, traps and torches; 0xDD02 for particles; 0xAA05
  for lights; 0xCC02 for sounds.
- The files: 99 game maps in `drive_c/Evil Islands/maps` (52670 descriptors) and the 111 .mob files under the repo
  `resources/` (57468 descriptors).
- No file has a duplicate NID. No descriptor lacks a NID.

**Reach and fix**

- Only a hand-edited or tool-merged mob could hit it.
- It is worth a warning in a mob editor (um-multitool), not an exe patch.

## 7. Session_SaveToSlot 0x57B3B0: mission.sav is written without ResetUnitEffects

**Status:** REFUTED as a bug. The fact is right, but the omission is correct. Design. Effect: none.

**Where in the code**

- CWorldServer::ResetUnitEffects 0x5956E0 has a single caller: `0x57A8E4` in Session_SaveZoneToCurrent 0x57A780.
- The slot save writes mission.sav through its own inline CWorldServer::WriteSave call (`0x57BAF1`).
  Session_WriteMissionSave 0x579FB0 (`0x57A00F`) does not call ResetUnitEffects either.

**What ResetUnitEffects really does**

The old label "temporary spell effects dropped" is wrong.

- For every living unit of the dynamic hash +0x12DA0, it calls UnitStats_FillParts 0x525AF0. That function walks the 6
  body parts of UnitStats +0x110 (0xF4 bytes each). When the state +0xE0 > 1, it sets hp +0xE4 = max +0xE8. Crippled
  parts are left alone.
- Then it calls CUnitServer slot 19 RecomputeFromPlacement 0x5533B0 with refreshMax 0.
- So it heals the limbs of the units of a zone the party is leaving. They are rested when the party comes back. Spell
  lists are untouched.

**Why the omission is right**

- Doing this in a slot save would change the LIVE world that the player keeps playing: every monster's wounds would be
  healed at each save.
- It would also make the reloaded game differ from the saved moment. Saving the wounds as they are is the right
  behaviour.
- Doc fix wanted: see [Corrections to earlier notes](#corrections-to-earlier-notes).

## 8. LzDecompress 0x430960 and its callers: the raw length is trusted, the input has no bound

**Status:** CONFIRMED. Reachable in every multiplayer game (each packet a peer sends) and from the master-server list.
Effect: security (a remote crash or denial of service). No out-of-bounds WRITE was found. Not a design choice.

**Where in the code**

- The raw length is the first u32 of the input (`iVar5 = *(int*)ptr`; the decompile line is
  "iVar5 = *(int *)local_24.ptr"). It is taken as is.
- NetCursor::ctor 0x4DA490 then grows the output GameBuffer for that many bytes (vt[1]). A value like 0x7FFFFFF0 asks for
  a ~2 GB allocation. When the allocation fails: an MFC memory exception, a crash. A negative value just produces
  nothing.
- The input pointer (`pbVar7`, every `*pbVar7++` refill and the inline LzBitReader loops) is never compared with the end
  of the input view. MsgStream_Decompress 0x47D970 builds the view with its end at +0x18 + size, but LzDecompress never
  reads that end.
- The loop runs until `iVar5` bytes are produced. So a truncated or hostile frame keeps reading heap memory past the
  packet. The result is garbage output, or an access violation when the read reaches an unmapped page.
- The output side is safe. Each match length is clamped to the remaining count (`if (iVar5 <= iVar6) iVar6 = iVar5`),
  and the output was reserved for exactly iVar5 bytes. Window reads and writes are masked `& 0x3FF`.

**Callers, and who controls the bytes**

- CPlayerServer::Update 0x66D270 (`MsgStream_Decompress` at decompile line 56): every packet from every connected client,
  on the host.
- CPlayerClient::Update 0x667A30: every packet from the host, on each client.
- LobbyClient::OnServerInfoPacket 0x41D600: the master-server game list. The u32 checked there
  (`0x41D6DC cmp eax,edx / je`) is the TCP frame length, not the LZ raw length. So it does not bound LzDecompress.
- MpFile::ReadContainer 0x579830: local .sav / mp files above version 0x64 (the checksum is tested first). Only a crafted
  file can reach it.

**Fix**

- Pass the input end and a raw-length cap into LzDecompress. The sender never compresses more than its send stream, a few
  KB.

## 9. CWorldClient::BuildShadowReceiverMesh 0x56C750: bridge owners are clipped once per quad

**Status:** CONFIRMED in the code. Reachable whenever a unit shadow or a footprint decal touches a bridge or platform
object (types 0x54 / 0x5D) with more than one walkable part. Effect: cosmetic (an over-dark shadow or print on those
objects, and wasted clipping work). UNSURE how visible it is. That depends on the blend state of the shadow pass: a
multiplicative or alpha blend shows the doubling.

**Where in the code**

- The loop: `0x56C87B mov eax,[esi+0x1F4]` (bridges.quadHead) ... `0x56C892 mov ecx,[eax]` (next) /
  `0x56C894 mov eax,[eax+8]` (quad owner id) / `0x56C8A3 call [edx+0xA0]` (find object by id).
- The loop has no "same owner as before" test. Every quad runs SphereVsPrism again and clips ALL parts of its owner
  (`puVar11[0x34]` part array, ShadowProjector::ClipTriangleB) into the same output.
- The quads come from CWorldClient::ActivateObjectBridges 0x5651A0 -> CBridgeManager::AddBoxFaces 0x560820. It makes one
  AddQuad per box face of each part flagged 0x400, and rejects faces with normal z < 0.8. So there is about one quad per
  walkable part.
- An object with N walkable parts gets its whole geometry emitted N times.
- Callers: CMapObjectClientSpecific::RenderShadow (`0x51E08B`; withObjects = 1 when its local [ebp-0x18] is 0; onBridge
  0) and CPrintDecal::Render (`0x6CF07E`; onBridge 1, withObjects 1, pushed at 0x6CEFFA / 0x6CF003).

**Live check**

- Stand a unit on a multi-plank bridge (Gipat / Ingos bridges) with um-engine shadows off. Compare the shadow darkness on
  the bridge with the darkness on the terrain.

## 10. CMapObjectClientSpecific::RenderShadow 0x51CE60: the 20 deg clamp tests abs(z)

**Status:** CONFIRMED: an upward light sum passes through unclamped. Reachable only when nearby point lights BELOW the
caster outweigh the sun (at night, a unit standing above a fire or torch light, for example on a ledge or a bridge).
Effect: cosmetic. That unit's shadow most likely disappears for those frames (UNSURE of the exact picture without a live
look).

**Where in the code**

- The light sum: point lights (kind 0x31) add `normalize(object - light) * weight`. So a light below the object adds +z.
  The sun adds its travel direction (z < 0).
- The elevation test: `0x51D220..0x51D235` copies z and does `and eax,0x7FFFFFFF` (abs). Then `0x51D23E fpatan(|z|,
  horiz)` and `0x51D254 fcompp` against 20 deg.
- Only below 20 deg is z rewritten (`0x51D260 fmul [0x73DF80]` = `-0.36397 * horiz`, always downward).
- So a sum with z > 0 and more than 20 deg of elevation keeps its upward z.

**What the sign changes**

- Shadow_BuildLightProjectionMatrix 0x4F1440 uses vx/vz and vy/vz (the sign does not matter). ShadowProjector::Build
  0x4D8000 uses L / |L.z| for the projection. So the silhouette is the same.
- But the prism cap `-((pos - L * 0.33 a) . L)` depends on the sign. With L pointing up, the kept half-space is ABOVE the
  caster. The terrain under the unit is clipped out and no shadow is drawn. A bridge part above the unit could receive it
  instead.

**Fix**

- The intent was clearly "at least 20 deg below the horizon": the rewrite always gives a downward z.
- Fix: test the signed z (`z > -tan20 * horiz` -> rewrite).
- Live check: at night, a hero on a slope or bridge right above a campfire light. Watch the blob shadow.

## 11. SSCScript::Run CopyStats 0x4B8A0B / CopyItems 0x4B8922: ScriptParty_Resolve is not checked

**Status:** partly REFUTED. The missing null check is real: AddUnitToParty and RemoveUnitFromParty check, these two do
not. But the two cases named in the claim do not produce null. Effect: none with vanilla scripts. A crash only after a
script removed the default party.

**Where in the code**

- CParty::FindHeroById 0x6621B0 starts with `mov edx,[ecx+0x34]`. So a null party is an access violation at 0x34.
- ScriptParty_Resolve 0x4BAEC0 returns null only in two cases. The first is a null player object, which is already
  excluded (both cases test FindPlayerById first). The second is when PartyList::FindByName 0x4A5E10 returns 0.
- A name without "::": the store name stays "". It is compared with the current store name g_0x7AA5D4. When they are
  equal (the normal case), the result is the player's own party +0x70. Otherwise the result is FindByName("").
- An unknown store name: FindByName falls back to the entry named g_0x79B298 (the shared "" literal).
  `0x4A5E71 mov eax,ebx` returns that default. PartyList::ResetToDefault 0x4A5BD0 always creates that ""-named party (at
  single and multiplayer session start).
- So the result is 0 only when the store has no ""-named entry. That happens after a script `RemoveParty(player, "")` (op
  0x9B -> PartyList::RemoveByName, `0x4B8719`), or with a save whose store lacks it.

**Vanilla use**

The plain-text scripts in `drive_c/Evil Islands/maps`:

- bz13h: `CopyStats(0, "HeroAlone::Hero", "Hero")` and back.
- bz7g: `CopyStats` / `CopyItems(0,"Hero","JunParty::JunBoy")`.
- zone15: `CopyStats(0,"HeroAlone::Hero","Hero")`.
- All of them resolve. HeroAlone and JunParty are made by CreateParty.

**The real pitfall**

- For modders the danger is the opposite: a misspelt party silently resolves to the default party. The script then
  copies onto or from the wrong hero, or FindHeroById fails and nothing happens.
- SpellAddon's `copystatscut` only changes what CopyStats copies, not this path.
- Doc fix wanted: see [Corrections to earlier notes](#corrections-to-earlier-notes).

## 12. Compiler_CompileText 0x4D23A0: Script or DeclareScript as the last token

**Status:** CONFIRMED. Reachable only with a malformed script text: a mod's .mob script or world script that ends right
after the keyword. Effect: a crash (an access violation at address 0 while the map loads) instead of the compiler error
"Unexpected end of file".

**Where in the code**

- When the top-level loop classifies a keyword, it has already moved the cursor `[esp+0x18]` (local_158) to the next
  token node.
- WorldScript (0x74) tests the cursor: `0x4D291E cmp [esp+0x18],ebx / jne`, else error 1 "Unexpected end of file"
  (`0x4D2928 push 0x78D740`). The 0x77 keyword path does the same.
- Script (0x75): `0x4D2B77 call GSTokenCList_GetNext 0x4D6580` with no test. GetNext does a `mov` of `*cursor`: a null
  dereference.
- DeclareScript (0x76): the inline code `0x4D2A88 mov eax,[esp+0x18]` / `0x4D2A8C mov ecx,[eax]` (eax = 0) causes an
  access violation.
- Other truncations (for example `Script name` and then the end of the file) go through Compiler_ExpectToken, which
  reports errors normally. This was not checked again here.

**Reach**

- Vanilla scripts compile, so the shipped game sees no effect. It is a robustness bug that only modders meet.

## 13. CUIMessageLog::AddMessage 0x5E2A30: the trim loop can erase the list sentinel

**Status:** CONFIRMED, with a corrected condition: the sentinel is hit whenever ONE message wraps into more than 12
lines, whatever the number of existing lines. Not reachable from the stock client, because chat input is capped.
Reachable by a modified multiplayer client. Effect: a crash or memory corruption (security, remote, in the lobby or the
in-game chat). Not design.

The sentinel is the dummy node of the line list. It lives at +0x148 inside the CUIMessageLog.

**Where in the code**

- The loop at the top counts the existing lines (local_80).
- The trim: `0x5E2E8A lea eax,[edx+edi-0xC]` (new + old - 12). The loop `0x5E2E92..0x5E2EBA` always erases the current
  head `[ebp+0x148]` (`0x5E2EA1 mov edx,[edx]`) with UIMessageLines_Erase 0x5E3AD0.
- Erasing old + new - 12 nodes from a list of old nodes passes the end as soon as new > 12. The head is then the sentinel
  itself (+0x148 inside the CUIMessageLog).
- UIMessageLines_Erase then unlinks the sentinel, runs UIMessageLine::Destroy on the widget's own fields and pushes the
  sentinel into the node free list g_0x79B22C. A later node allocation then hands out memory inside the UI object.

**Inputs**

- The only caller is CInterface::AddChatLine 0x5F82F0. Its only caller is LobbyClient::OnChatLine 0x41E5D0 (replicated
  IdStringMessage chat lines and system lines).
- CUIMessageLog::OnChar 0x5E3550 caps local typing (200 chars and 0x30C px = one line). The system lmp_* lines are short.
  So the stock game stays at 1-2 lines per message.
- A client that sends a long chat string (more than ~12 x 780 px of text, roughly 1300+ characters) makes the game of
  every other player corrupt its heap. This assumes that the lobby server relays the string uncut. Its chat relay was not
  read again here.

**Fix**

- Clamp the erase count to the existing count, and drop the excess new lines (keep the last 12).

## 14. CSoundManager::LoadSample 0x6B89F0: a cache hit on a decoded mp3 leaves the sample empty

**Status:** CONFIRMED and reachable in the shipped game. Decoded mp3s ARE put in the cache. So when the same briefing or
dialog voice line plays again while its entry is still cached, the result is silence. Effect: cosmetic (sound), a
missing voice line. Not design.

**Where in the code**

- The hit path: `0x6B8A67 call StrHashMap_Find 0x6BC0C0`, `0x6B8A7F je 0x6B8C3E` (miss), then
  `0x6B8A85 mov ecx,[esp+0xA8]` (decompressMp3) / `0x6B8A8E jne 0x6B9043`. This goes straight to the epilogue, which sets
  the name, loaded = 1 and a new id. There is no AIL_set_sample_file, no LRU move and no refcount ++. The duration +0x2C
  is not set.
- The miss path with decompressMp3: AIL_decompress_ASI. Then the else branch appends a cache node at the TAIL (refcount
  1) and the map entry (decompile "else { ... SampleCacheList_NewNode(.., cacheTail, 0) ... _AIL_set_sample_file_12 }").
  So the next request of the same name is a hit.
- The eviction loop is skipped for mp3 loads. Mp3 nodes are evicted by a later WAV miss once they are 60 s old and
  unreferenced, or when the 8 MB budget is exceeded.

**Who passes decompressMp3 = 1**

- Only CSoundManager::Play2D 0x6B8250 forwards its 8th argument (`0x6B84DB mov eax,[ebp+0x24]` ->
  `0x6B84E7 call LoadSample`).
- Play3D (`0x6B8832 push 0`) and Update (`0x6B9D5A push 0`) pass 0.
- The one Play2D caller that passes 1 is DialogScreen::ParseDialogScript 0x604C50 (`0x60521D push 1 / push 1`: decode,
  category voice), for `%s\briefing\%s\%d.mp3`.
- Play2D calls AIL_init_sample on the channel before LoadSample (decompile line 126). So the hit leaves an empty HSAMPLE,
  and AIL_start_sample plays nothing.
- UNSURE side effect: with no data there is no end-of-sample callback. So that channel may stay "loaded" until a sound
  with a higher priority steals it.

**Reach**

- Hear a briefing or NPC dialog line. Then trigger the same line again within about a minute (ask about the same topic
  again, or reopen the dialog). The second time is silent.
- Live test: talk to a quest giver twice in a row and listen.

## 15. CSoundManager::Update 0x6B9B10, ambient one-shots: pan = rand % 101

**Status:** CONFIRMED. Reachable on every map with ambient one-shot lists (step 4 of Update, the random ambient sounds).
Effect: cosmetic. Those sounds are never on the left half of the stereo field. With the default stereo they are on the
right half. They are mirrored when panSign = 0. Not design.

**Where in the code**

- `0x6BA09F mov edi,0x65 / 0x6BA0A6 div edi`: the remainder 0..100 is pushed as the pan argument (`0x6BA0BA push edx`) of
  Play2D (`0x6BA0D1`).
- The volume is `rand % 0x33 + 0x32` = 50..100 (`0x6BA0B5..0x6BA0C5`).
- Play2D's pan scale (decompile line 175) is `(pan + 100) * 127 / 200` over -100..100. Before it, `pan = -pan` when
  CSoundManager +panSign == 0. So 0..100 maps to 63..127, which is the centre to full right.
- Every other Play2D user passes -100..100. The CSoundManager channel code in Update step 1 also clamps to 0..127 around
  the centre.

**Fix**

- The intended value was surely `rand % 201 - 100`.

## 16. CSpellEffect::TickActive 0x682650, campfire 0x27: the countdown counts up and never ends

**Status:** CONFIRMED as code, judged DESIGN (not a bug). Reachable on every map with a fire or torch object. Effect:
none beyond the intended permanent burn area.

**Where in the code**

- `case 0x27`: `countdown = old + 1`. Every 4th tick (`(old & 3) == 0`) it runs BuildHitRecord + ApplyHitTo on the live
  units within the radius. No path leads to `phase = 3`.

**Why it is design**

- Spell index 0x27 is "Campfire" (row 39 of the SpellPrototypes block in spells.sdb, offline parse). No item, scroll or
  wand in items.idb carries it.
- Its user is the map fire object: CTorchDesc (TORCH chunk 0xBBBF0000, kind 6) -> CTorchDesc::Spawn 0x46B310 ->
  CreateObjectFromDesc (a fire object with a light and the campfire spell).
- Those fires are permanent scenery. So the design needs a burn area that lasts for the life of the zone (and blocks the
  passability map through UpdateVolumes 0x67EFC0).

**Reach**

- Only a script or mod that casts Campfire as a normal timed spell would get a fire that never goes out.
- The tick counter overflows after 2^31 ticks (years). That is harmless.

## 17. CSpellEffect::Start 0x67F870, charm 0x24: a failed check leaves phase 0

**Status:** CONFIRMED. Not reachable in vanilla. Reachable with SpellAddon `possessioncharmlink=1` (which unlocks charm)
or with a script-cast charm that has no caster. Effect: none visible. A dead cast record runs Start again on every server
tick for the rest of the zone: a tiny CPU and memory leak. Not design: other kinds jump to the phase-3 line on failure.

**Where in the code**

- `case 0x24`: when the target's vt[0x30] != 0x50 (not a unit), or the caster is null, or the caster is not a unit, the
  code does `goto LAB_00681458` (UpdateVolumes and return).
- That label is AFTER the `switchD_..._caseD_16: phase = 3` line. So the phase stays 0.
- The normal paths do end. Success: start sound, `break`, phase 3. Resisted: NotifyPlayer 0x1A, phase 3.
- CSpellEffect::Update 0x67E6D0 calls Start for phase 0 on every tick. So the same checks run again forever, because
  nothing ever sets a caster afterwards. The cast stays in the world cast list +0x12E2C and in the zone save.

**Reach**

- Vanilla: charm is in no shop or monster list, and CastSpellMulti refuses it ([spells.md](spells.md)).
- SpellAddon `possessioncharmlink=1` and its `newspells` "Ensorcell" (charm, ID 42) make it castable.
- With a normal caster and a unit target, the bad branch still needs the caster to be gone before the next tick (the
  caster removed on the cast tick), or a non-unit target.

**Fix**

- Point the failure jump at `phase = 3`.

## 18. CTerrain::UpdateAmbientSounds 0x6CB390 (0x6CB804): "the loop pan limit is an int read as a float"

**Status:** REFUTED. The limit is stored as a float and read as a float. The loops are panned normally (limited to +-30
or +-100). Effect: none.

**Where in the code**

- `0x6CB801 mov eax,[ecx*8+0x7969E0]` / `0x6CB808 mov [ebp-0xC],eax` / `0x6CB80B fld dword [ebp-0xC]` / `fchs`. Then the
  pan value `[ebp-0x2C]` is clamped to [-limit, +limit] (`0x6CB81D..0x6CB835`).
- The table 0x7969D0 has 16 records of 0x18 bytes: name, ?, weight float +8, redirect +0xC, limit +0x10, one-shot chance
  +0x14.
- In the exe image, +0x10 holds the dwords 0x41F00000 (= 30.0f) or 0x42C80000 (= 100.0f). These are real floats.
- A raw-byte search for the addresses 0x7969D0 / 0x7969D4 / 0x7969DC / 0x7969E0 finds only reads (the 0x6C7300 count
  loop, 0x6CB57B, 0x6CB804, 0x6CB811, 0x6CBB4D). Nothing rewrites +0x10.
- Doc fix wanted: see [Corrections to earlier notes](#corrections-to-earlier-notes).

## 19. Terrain ambient one-shots: the file count comes from the `day` folder only

**Status:** CONFIRMED with the game's sfx.res. Reachable on Gipat grass, field and dry-grass maps in the morning and at
night, and on Ingos ice and snow maps at night. Effect: cosmetic (sound). Some random ambient one-shots are silent (a
missing file), and some night files never play.

**Where in the code**

- The count, in CTerrain::Load 0x6C68B0: for each table record with redirect < 0, `0x6C730D mov [esi],0`. Then the loop
  `0x6C7313..0x6C734E` does sprintf("ambient\%s\%s\day\%i.wav", world, type, count + 1) (`0x6C731A inc edx`, format
  0x796BD0). It calls CSoundManager 0x6B8960 (does the file exist in a sound archive?). When it does: count++.
- Only `day` is counted, from 1 up to the first gap.
- The use, in UpdateAmbientSounds: `0x6CB97F call Terrain_DayTimeName 0x6CBC00` (day 6-18 h, morning 2-6, evening 18-22,
  else night). Then `0x6CB98C div [ebp-0x2C]` (the day count), `0x6CB994 inc edx`, sprintf("ambient\%s\%s\%s\%i.wav") at
  `0x6CB9B3`, and Play3D.

**Data**

The sfx.res of `drive_c/Evil Islands/res` has 558 ambient files. The mod ships none.

- Ingos Ice, Snow, Snowball: day 1-15, night only 1-3. So 12 of 15 night picks name a missing file (80 % of the night
  one-shots are silent).
- Gipat GRASS, FIELD, DRYGRASS: day 1-16. Morning has 1-11, 13, 14, so the picks 12, 15, 16 are missing (3 of 16). Night
  has 1, 3-20, so pick 2 is missing and 17-20 are never used.
- Every other world / type / time folder matches its day folder.

**Fix**

- A missing file just fails in LoadSample (Play3D returns -1). No crash.
- Fix options: count each daytime folder separately (exe), or fill the gaps with copies in a mod's sfx. That is a
  data-only fix, and the user's DDS / resource rules apply.

## 20. CTexture::LoadFromBmp 0x68FBF0: the width / height loop counts are swapped; byteSize is never set

**Status:** CONFIRMED, both parts. Reachable only with a loose `<root>\textures\<name>.bmp` file:
CTextureManager::LoadTexture 0x6922A0 prefers it over the .mmp in the archives. The game's `textures` folder is empty, so
vanilla never takes this path. Effect for a modder's non-square BMP: a garbled texture. When width > height, also a write
past the end of the staging surface (a crash or memory corruption). Not design.

**Where in the code**

- The size: `0x68FD2D call Bitmap_GetSize`, `0x68FD32 mov ebx,[eax]` (width), `0x68FD3D mov esi,[eax+4]` (height). They
  are saved as `[esp+0x28]` = width and `[esp+0x2C]` = height (`0x68FD45 / 0x68FD49`, 3 pushes earlier).
- The surfaces are created right: dwHeight = esi (`0x68FDB1`), dwWidth = ebx (`0x68FDD4`), this->width +0x20 = ebx
  (`0x68FDDE`), height +0x24 = esi (`0x68FDAC`).
- The fill loop: the OUTER count is `[esp+0x28]` = width (`0x690010 / 0x69003C`). Each outer step adds the pitch
  (`0x6900C5 add ecx,edx`, edx = the locked pitch), which is one ROW. The INNER count is `[esp+0x2C]` = height
  (`0x690040 / 0x69004A`) pixels of 2 bytes.
- So it writes `width` rows of `height` pixels into a surface of `height` rows of `width` pixels.
- Square textures are unaffected (all EI textures are powers of two, mostly square). W > H overruns the locked memory by
  (W - H) rows.
- Also, the source is read as one continuous B G R stream (`[esi+edi]`, esi += 3 per pixel). This ignores the 4-byte BMP
  row padding. So widths where `W*3` is not a multiple of 4 shear as well.
- byteSize +0x28 is never written in 0x68FBF0..0x690260 (no `[ebp+0x28]` store). CTextureManager sums it into bytesInUse
  for the purge budget. So BMP textures count as 0 bytes in the budget (or whatever the slot held).

**Reach**

- It matters only if the multitool or a mod ever relies on loose BMP textures. Universal-Mod uses .mmp / DDS, so it does
  not.

## 21. CItemLoot::GetIconName 0x6A4B90: a blueprint with an out-of-range weapon or armour row

**Status:** CONFIRMED. Not reachable with vanilla data. Reachable with modded data or old saves. Effect: a crash (a read
of address 0xC whenever the item's icon is drawn: inventory, shop, trade, camp). Not design.

**Where in the code**

- Category 2, table 0: `refIndex < (end - begin) / 0xB4` ? row : 0, then `switch (*(row + 0xC))` (decompile lines
  79-89). Table 1 is the same with stride 200 (lines 122-132). There is no null test in between.
- GetPrice 0x6A5470 returns 0 for a bad row. GetInitIconName 0x6A5030 has the same bounded lookup as GetIconName. It was
  not checked again.

**Where refIndex +0x54 comes from**

- CItemLoot::InitFromProto 0x6A4AB0 (proto +0x74). The generic rows "instruction weapon" and "instruction armor" in
  items.idb have -3 there.
- The item-name constructor ("instruction weapon.<name>"): an unknown name gives -1 ([items.md](items.md) 4.x).
- CCampScreen::DeconstructItem (a valid row).
- The shop generation (valid rows).
- CItemLoot::Read 0x6A5630 (saves, party files, the network).

**When bad rows appear**

- Vanilla: no quest give list (quests.qdb), map script or shop makes a blueprint with a bad row. No "instruction ..."
  name appears in any shipped script or briefing.
- Bad rows appear in three cases:
  - A mod script or briefing gives "instruction weapon" with a wrong or missing second part.
  - A save or .mp party made with a bigger weapons / armours database is loaded with a smaller one. Rows are stored as
    indexes. So any Universal-Mod database change that removes or reorders rows can turn old blueprints into crash
    items.
  - A hostile multiplayer peer sends one.
- A concrete case: Universal-Mod's items.idb (in `Universal-Mod/res/databaselmp.res`) has 69 weapon rows against 37 in
  vanilla (armours 193 vs 192). Take a UM save that holds a blueprint for weapon row >= 37. Loaded without the mod, it
  crashes as soon as the item is shown.

**Fix**

- A guard (return "" for a null row) in GetIconName would make it harmless. The same guard is needed in GetInitIconName
  if it has the same gap.

## 22. ShopStock::GenerateItems 0x69AE20: a weapon or armour proto with material type "none"

**Status:** CONFIRMED in the code. Not reachable with vanilla, Universal-Mod or LostInAstral data. Effect with such data:
a crash when a shop restocks. Not design.

**Where in the code**

- The material type test: `_mbsicmp(proto +0x10, "none")` (0x6E8767, MBCS case-insensitive; it was named `_stricoll`)
  (decompile line 133).
- When equal: `CItemConstructor::SetMaterial(0)` (LAB_0069b283). Then `param_3 = CItemConstructor::FinishItem` (line 277)
  and at once `*(param_3 + 4) += 1` (line 279), with no null test.
- FinishItem 0x6A5CF0 releases the item and returns 0 for a weapon or armour without a material. So that line writes to
  address 4.

**Data check**

Offline, field 3 = M.Type of every record:

- Vanilla items.idb (database.res and databaselmp.res): weapons Stone / Metal / Crystal / Bone; armours Leather / Fur /
  Cloth / Hide / Metal / Crystal.
- Universal-Mod databaselmp.res items.idb: the same type names (69 weapons, 193 armours).
- Only the quick items use "None" (16 potions / sensor / spell container). Quick items need no material, so FinishItem
  succeeds for them.

**Reach**

- A modder who adds a weapon or armour row with M.Type `none` to a shop list (S_Weapons / S_Armors) gets a crash at the
  shop's next generation.
- It is worth a check in the multitool's database editor.

## 23. Node3ds_StepFrame 0x49F890: its own +0xFC record on the key frame, the parent's on other frames

**Status:** CONFIRMED in the code, but the whole path is dead code. Effect: none.

**Where in the code**

- The key-frame branch runs when a new rotation key starts at this frame (decompile
  "if ((iVar13 < count - 1) && (key.frame <= frame))"). It rotates the axis by the quaternion
  `*(this + 0xFC) + frame * 0x28 + 0x18..0x24` (code at 0x49FA3B per functions.tsv).
- The other branch uses `*(param_1 + 0xFC) + ...` (the parent node, 0x49FB7C).
- Both use the same formula (`q v q*` expanded with Vec3_Cross / Vec3_Scale2), but on different nodes. The first branch
  almost certainly has a typo: it should use the parent.

**Reach**

- The only caller is AnimNodes_ComposeWorldTransforms 0x448720 (`0x44875A`). That function's only call site is itself
  (`0x44899A`, inside its own 673 bytes: a recursion over the child nodes).
- A raw-byte search finds no pointer to 0x448720 or 0x49F890 anywhere in the image (no vtable or table use). So this 3DS
  keyframe stepping never runs in the shipped game.
- Nothing to fix. It matters only if someone revives the 3DS animation code.

## 24. Briefing voices: the Russian exe's path does not match the western speech archive

**Status:** CONFIRMED from the machine code and the archive tables. Found during the live checks, 2026-11-07. Effect: no
briefing or NPC dialog voice when the Russian game.exe runs on the western game data. That is the setup of these
installs: `Engine\game.exe` + `C:\Evil Islands\res\speech.res`. Universal Mod ships no speech.

**Where in the code**

- `DialogScreen::ParseDialogScript` 0x604C50 builds the voice name at 0x6051F1..0x60520B:
  `CString::Format("%s\briefing\%s\%d.mp3", table_0x793378[rand & 1], this +0x184 topic, voice number)`. The table holds
  "t" and "s".
- The western exe's string is `briefing\%s\%d.mp3`.

**Data**

- speech.res (1487 entries) holds only `briefing\<topic>\<n>.mp3`. sfx.res has no briefing voices.
- `CMappedResource` lookups (`FindEntry` 0x674850) compare the whole name case-insensitively. So `t\briefing\..` and
  `s\briefing\..` are never found, and `Play2D` gets no sample.

**Fix options**

- A Russian speech.res with `t\` and `s\` folders.
- Or a one-place patch: point the `push 0x79346C` at 0x605205 at `"%.0sbriefing\%s\%d.mp3"`. The `%.0s` swallows the t / s
  argument. The Russian exe then uses the western layout.

## 25. 2DintMMX AlphaOver: the first pixel of every group of four takes its neighbour's alpha

**Status:** CONFIRMED from the MMX machine code of 2DintMMX.dll (the same file in both installs). Found in the [I] sweep,
2026-11-06. Effect: a one-pixel alpha smear on composed textures. It shows only where the alpha changes from one pixel to
the next.

**Where in the code**

- `Blitter::AlphaOver` 0x10001780 (vtable slot 5, `dst = sat(src + (dst * (255 - a) >> 8))`) handles 4 pixels per loop.
- In the flag-0 variant (0x100017AF..0x10001887), the pixels 1, 2 and 3 read their alpha from the source bytes +7, +0xB
  and +0xF. But pixel 0 also reads +7 (the alpha of pixel 1) instead of +3.
- The flag-1 (PNT3) variant reads +3 correctly.
- The caller is the game's layer composer (`ComposeLayers` 0x693010, flag = isPNT3), when it composes texture layers that
  are not PNT3.

**Fix**

- One byte in the DLL: the displacement of `mov al, byte ptr [ecx + 7]` at 0x100017B4 (the first one), from 7 to 3.

## 26. Multiplayer name / password check: Cyrillic letters pass or fail at random

**Status:** CONFIRMED in the machine code (T7 g04, 2026-11-06). Not tested live. Not in SpellAddonInfo.

**Where in the code**

- `IsValidNameString` 0x47ADA0 checks the client's name and password (max 63). `CPlayerServer::OnMsg00_Identity`
  0x66F890 uses it.
- It passes each byte through `movsx eax, al` (0x47ADB4) to the CRT printable test 0x6E944C (`_pctype[c]`).
- The bytes 0x80..0xFF become negative. They read the 256 bytes in front of the static "C" ctype table
  (0x797CE2..0x797DE0: the CRT message table and float constants).
- So 75 of the 128 high bytes pass and 53 fail, with no pattern. For example 'Б' C1, 'В' C2, 'е' E5, 'в' E2, 'у' F3 pass;
  'А' C0, 'а' E0, 'и' E8, 'о' EE, 'р' F0, 'с' F1, 'т' F2, 'я' FF fail.

**Effect**

- A failed check drops the identity message. So a Cyrillic name or password is silently refused, depending on its
  letters.

**Fix**

- `movzx` instead of `movsx` at 0x47ADB4. All high bytes then fail cleanly in the "C" locale.
- Or accept 0xC0..0xFF on purpose.

## 27. Change-hero / explosion smoke: the last fade step wraps the alpha back to opaque

**Status:** CONFIRMED in the machine code (T7 g04, 2026-11-06). Not tested live. Effect: a minor visual.

**Where in the code**

- `ParticleStep_200EChangeHero` 0x488DB0 fades in by +0x40 per step, clamped to 0xFF.
- Then it fades out by -0x40 for the last four steps (life 4..1, 0x488DFF): 0xFF -> 0xBF -> 0x7F -> 0x3F -> 0xFF. The
  step 0x3F - 0x40 wraps in the alpha byte.
- So the smoke puffs of the particle types 0x200E (change hero) and 0x2052 (explosion) flash fully opaque on their final
  frame instead of vanishing.

**Fix**

- Clamp the fade-in to 0x100, or stop subtracting once alpha < 0x40.

## 28. Casting particle bias: an off-by-one record index

**Status:** CONFIRMED in the machine code (T7 g05, 2026-11-06). Effect: cosmetic.

**Where in the code**

- `ParticleEmit_2027Casting` 0x4918E0 picks the bias record of point k as `(k - 1) % count` (0x491EAA `lea eax, [edx-1]`
  ... 0x491EB8 `idiv [ebx+0xEC]`).
- So point 0 uses record `-1 % count`, which is the header record. Its +0x20 is never written. The last record is never
  used.
- Effect: one ring point of the casting effects (types 0x2027 / 0x202B..) gets a zero bias.

## 29. Random seed from files: a divide by zero with exactly one file

**Status:** CONFIRMED in the machine code (T7 g05, 2026-11-06). Exotic.

**Where in the code**

- `Isaac_SeedFromFiles` 0x49F660 seeds the ISAAC generator with 1 KB of a randomly chosen file. The file comes from a
  directory walk on C:.
- The index is `rand() % (count - 1)` (0x49F6E5 `dec ecx`, then `idiv ecx`). A walk that counts exactly one file divides
  by zero: a crash at start-up.
- A walk with no readable file loops forever.

**Reach**

- Only a nearly empty C: drive (a minimal Wine prefix) can hit it.

## 30. Magic traps with a single target hit the LAST unit in range, not the nearest

**Status:** CONFIRMED in the machine code (T7 g09, 2026-11-07). Not tested live.

**Where in the code**

- `CMagicTrapObject::CastAtTargets` 0x52A4B0, single-target mode (`+0x28c` set).
- The loop over the collected units (0x52A59E..0x52A5DD) computes the squared distance to the trap point. It compares the
  distance with the constant 1e30 at 0x73E73C (`fcomp` 0x52A5C6).
- When the distance is smaller, the loop keeps that unit (`mov ebp, edx` 0x52A5D9). But it never lowers the limit. So
  every unit passes, and the unit kept is the last of the list.

**Effect**

- A trap meant to strike the closest unit strikes whichever unit happens to be last in its collected list.

**Fix**

- After keeping the unit, store its distance as the new limit.

## 31. Magic traps: a unit standing in two overlapping areas is cast at twice

**Status:** from the code (T7 g09, 2026-11-07). Effect: minor.

- `MagicTrap_CollectUnitsInAreas` 0x52A920 appends the units of every trap area with no duplicate check.
- In reload mode (`CastAtTargets` casts at everything inside), a unit inside two overlapping areas of one trap gets the
  spell twice.

## 32. Unit attach point and skin textures: two unchecked paths

**Status:** from the code (T7 g10, 2026-11-07). Effect: low impact.

- `CUnit::GetAttachPoint2` 0x532860 returns the unit position plus an uninitialised stack vector on a server world and for
  a humanoid (kind 0x32) whose figure has no `rh3` part.
- Only effect code calls it. So on the client it shows only with modded figures: an effect is placed at a garbage offset.
- `CUnitClientSpecific::UpdateSkinTextures` 0x536100 null-checks the secondary texture but not the primary one.

## 33. Save / Load window: the save list sort uses a non-strict comparator

**Status:** from the code; the comparator and the partition were checked in the machine code (T7 g13, 2026-11-07). Not
reproduced at run time. Not covered by SpellAddon.

**Where in the code**

- `CSaveLoadWin::ScanSaves` 0x655D40 sorts the save slots (+0x164, 0x44-byte records) newest first. It uses an STLport
  `std::sort` (0x657DF0 .. 0x658C90).
- The comparator is `!(a.time < b.time)`, that is `a.time >= b.time` (Int_LessThan 0x658020 with the result inverted).
- The unguarded loops of STLport need a strict ordering. Here they do not get one:
  - Partition_SaveSlot 0x658030 advances `first` while `first.time >= pivot.time` (0x658065..0x658074). It moves `last`
    back while `pivot.time >= last.time` (0x658076..0x65808C). With equal times either scan can run past the end of the
    vector.
  - UnguardedLinearInsert_SaveSlot 0x6586E0 moves a record up while `val.time >= prev.time` (0x658710..0x658717). A
    record whose time equals the newest time walks past the start of the vector.

**When it happens**

- Both loops run only with more than 16 save folders.
- Equal times come from two saves written in the same second. They also come from "Error Save" slots and version-1
  info.sav files: ScanSaves never writes their time field, so they all carry the same stack value.
- Effect: opening the Save / Load window reads and swaps records outside the vector. The result is a crash or heap
  corruption.

**Fix**

- A strict comparator (`b.time < a.time`).

## 34. Merchant stock from a save: an unknown material name is kept as a null material

**Status:** from the code; the machine code was checked (T7 g14, 2026-11-07). Not reproduced at run time. Not covered by
SpellAddon.

**Where in the code**

- `ShopStock::Read` 0x69B5B0 reads the merchant's allowed lists by name. `CGSPlayer::Serialize` saves them (tag 5).
- The armour, weapon, quick, spell and perk loops skip a name whose lookup returns 0 (for example 0x69B650 / 0x69B7B4).
- The material loop does not. It calls the material map `operator[]` 0x69D290 (map 0x7C86D8) at 0x69B888. It appends the
  record {material, min, max, stock} to +0x2C at 0x69B8B9 with no test.
- `ShopStock::GenerateItems` 0x69AE20 then reads `*(record.material + 4)` without a null check, and crashes.

**Reach**

- Only when a save names a material that the current items database no longer has: an old save loaded after a mod
  renamed or removed a material. Vanilla data never hits it.

**Fix**

- Skip the record when the lookup returns 0, as the other five lists do.

**Latent, no effect found**

- The hand-written item proto copy helpers skip some fields:
  - weapon 0x6A8FB0 / 0x6AB9C0: +0x84 / +0x88;
  - armour 0x6A9370 / 0x6ABE20: +0xB4..+0xC7;
  - quick 0x6ABF60: +0x6C / +0x74 / +0x78 and the spell name;
  - quest 0x6AAE40 / 0x6AC240: the zones vector.
- The loaders copy only default-constructed protos and then fill each record in place. So nothing shows in the game.

## 35. Editor leftovers (3ds import, old .ani system): defects in code that the game never runs

**Status:** from the code (T7 ed01 / ed02, 2026-11-07). Relevant only to a re-implementation. None of this runs in the
shipped game: the old .ani loading, playing and exporting is dead, and the 3ds import is reached only through CFakeUnit,
which is never created.

- `Nodes3ds_LinkHierarchy` 0x449030 writes the root transforms into record -1 when no root exists.
- `Scene3ds_FillAnimNode` 0x4492F0 never writes the delta of the last position key.
- `Scene3ds_WeldVertices` 0x44C4A0 assumes that mesh i belongs to node i, while `ResolveNodesAMF` pairs them by name.
- `AnimNodeOld_AdvanceFrame` 0x506FD0 tests the frame after the wrap. So its queued-clip branch can never run.
- `AnimNodeOld_StepFrameRecursive` 0x507160 adds two morph frames per step.
- `RemoveChild` / `DetachChildByName` 0x508610 / 0x508670 drop the result of the recursive call. So a hit deeper than one
  level returns 0.

## 36. Defects in unreferenced code found by the gap batches

**Status:** from the code (T7 n01..n05, 2026-11-07). None of this runs in the shipped game: nothing calls, jumps to or
points at these functions. The list is here so that nobody wires the code back in as it is.

| address and function | defect |
|---|---|
| 0x403D30 `CBaseManager::RegisterWithId_403D30` | An id already in use overwrites the idMap +0x1C entry. But the new object is not added to the list +0x34 / nodeMap +0x50 (the jump at 0x403D6B skips it). |
| 0x4B5650 `SSCCmd::EvalString_4B5650` | Always ends in `FatalError("Function does not return string at SSCCmd::CalcFunction")`. |
| 0x509410 `CAnimationSystemOld::DetachNodeByName_509410` | Writes 0 to address 0 (0x5094A6) when the node is not a direct child of the root. |
| 0x5353F0 `CUnitClientSpecific::ActiveWeaponKindMask_5353F0` | A weapon index past the table reads address 0xC (0x535452). |
| 0x50CF40 `CAnimationSystem2::RemoveNode_50CF40` | The parent is dereferenced without a null check (0x50CF5A). |
| 0x532650 / 0x5326B0 / 0x532710 / 0x532770 `CUnit::ProtoModelFolder` / `ProtoClassValueA..C` | `cmp eax, 0xe; jbe` allows index 14 in 14-entry tables. |
| 0x4F2B40 `D3D_FvfVertexSize_4F2B40` | Bit tests instead of compares: some blend-weight and texture-set counts give wrong sizes. |
| 0x4EAFD0 `CRenderDevice::ReadDepthPixel_4EAFD0` | Always reads a full dword. So 16- and 24-bit depth buffers mix neighbour bytes. |
| 0x4EFF30 `CDDSurface::LoadMmpFile_4EFF30` | A failed LoadPicture returns without fclose. |
| 0x5B35F0 `StampMap::AllocNode_5B35F0`, 0x5C8FC0 `Stimulus_Alloc_5C8FC0` | The new list element is overwritten with an uninitialised stack local. |
| 0x62C050 `CCreditsScreen::Close_62C050` | Passes the debug fill value 0xCCCCCCCC to `CInterface::RequestPopScreen`. |

## What is not known

- #4: whether a second death after a respawn files the loot record with lobby index -1. The live test is in #4.
- #9: how visible the doubled shadow is. That depends on the blend state of the shadow pass.
- #10: the exact picture when the shadow is lost. It was not looked at live.
- #12: other truncations go through Compiler_ExpectToken. They were not checked again.
- #13: whether the lobby server relays a long chat string uncut. Its chat relay was not read again.
- #14: whether the channel stays "loaded" when no end-of-sample callback comes.
- #21: whether GetInitIconName 0x6A5030 has the same gap as GetIconName.

## Corrections to earlier notes

Other pages still need these fixes. This page does not edit them, because other agents own those pages.

| file | wrong | right |
|---|---|---|
| functions.tsv, [world-server.md](world-server.md) 4.8 | ResetUnitEffects drops "temporary spell effects" | "limb HP refill + recompute" (#7) |
| [gs-functions.md](gs-functions.md), the CopyItems / CopyStats rows and section 7 | "missing :: or unknown party crashes" | It does not crash: both resolve to the default party. A crash comes only after the "" party was removed (#11) |
| functions.tsv, the terrain page | the loop pan limit is "always 0" | The note should be removed: the limit is a real float, 30.0 or 100.0 (#18) |
| earlier name (#22) | 0x6E8767 named `_stricoll` | `_mbsicmp` (MBCS case-insensitive) |
