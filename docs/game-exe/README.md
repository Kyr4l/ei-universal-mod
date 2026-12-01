# game.exe (Russian build, EIStarter OBT-1): the reverse engineering map

This folder documents `game.exe`, the program of the game Evil Islands, Russian build. This page is the entry point. It
says what each file in the folder holds and how to find an answer. Then it gives the engine in one page, a table of which
page answers which question, the map of `.text` address ranges, and short summaries of the bugs, the dead code, the known
gaps and the coverage. It is written for people and for AI agents that are given this folder.

## The target

- File: `EIStarter OBT-1/Engine/game.exe`, md5 6b6db6a470eed909b5e26018653cc07e.
- Compiler: MSVC 6.0. STLport is statically linked. The exe has no RTTI (no class-name records).
- `.text` is 0x401000-0x73B000. The CRT / STLport tail starts at 0x6E0000.
- Only this exe is covered. The western build is not.

## How the map was made

- The tool was Ghidra 12 with Decompiler Parameter ID. The decompiles were typed with the struct fields as they were found.
- The working database is private (`_cpr/claude-re/full/`: `functions.tsv`, `structs.tsv` and the per-round
  `batch-*.tsv`). The tables in this folder are exported from it.
- [functions.tsv](functions.tsv) lists 16151 functions. Every one was read from its own code and carries a name: the status
  is `named` on every row. The older counts are in [History](#history).
- [structs.tsv](structs.tsv) holds 4528 typed field rows over 445 classes.
- 15 subsystem pages (2026-10-25 to 2026-11-01) read one subsystem each from the decompiles. The network transport and lobby
  page (net-transport.md: transport, lobby, ChunkFile, LZ, delta codec) completed the set on 2026-11-01.
- Every page tags its claims: **[V]** read in the decompile, **[I]** inferred from several functions, **[?]** a guess.
  Every page ends with "What is not known" and "Corrections to earlier notes".

**The one rule:** when two pages disagree, the newer page wins. The newer page lists the correction in its corrections
section. The oldest notes (findings.md, hierarchy.md, classes.md, net-notes.md, item-tables.md) are working notes. They are
kept for their layouts. Wherever they overlap with a subsystem page, the subsystem page is right.

## How to use this folder (people and AI agents)

Every file and folder, one line each:

### Pages

- `*.md`: one page per subsystem (listed in [Which page for what](#which-page-for-what)), plus the older working notes
  (see [Files](#files)).
- [STYLE.md](STYLE.md): the writing rules, the confidence tags and the glossary.

### Tables

All tables are tab-separated, with one header row.

| file | what it holds |
|---|---|
| [functions.tsv](functions.tsv) | every function: addr, size, name, status, purpose |
| [structs.tsv](structs.tsv) | the typed struct fields: class, parent, size, off, type, name, note |
| [layouts.tsv](layouts.tsv) | the raw field harvest of 2026-10-18; superseded by structs.tsv |
| [modules.tsv](modules.tsv) / [modules.md](modules.md) | generated: the address ranges of the [module map](#module-map) and their largest functions |
| [dead-code.tsv](dead-code.tsv) | the functions that can never run (see [Dead code](#dead-code-dead-codetsv)) |
| [eh-funclets.tsv](eh-funclets.tsv) | the exception-handling blocks (see [below](#exception-handling-code-eh-funcletstsv)) |
| [not-functions.tsv](not-functions.tsv) | the bytes of `.text` that are not functions (see [below](#bytes-in-text-that-are-not-functions-not-functionstsv)) |
| [script-usage.tsv](script-usage.tsv) | how often the shipped maps use each script command (gs-functions.md 4.1) |
| [flows.md](flows.md) | old call trees from Ghidra, generated |

### xref/

The cross-reference index of the whole exe, built by `tools/xindex.py`.

| file | columns | what it holds |
|---|---|---|
| [xref/refs.tsv](xref/refs.tsv) | target, func, insn, kind, text | every code reference; kind is call / jmp / imm / mem / fall |
| [xref/fields.tsv](xref/fields.tsv) | disp, func, insn, access, size, base, text | every `[reg + disp]` access; access is r / w / rw / lea |
| [xref/data-refs.tsv](xref/data-refs.tsv) | target, at, section | pointers into `.text` from `.rdata` / `.data`, and switch tables (section `.text-table`) |

### data/

- [data/vtables.tsv](data/vtables.tsv): every vtable (vtable, class, slots, methods range, slot list).
- [data/vtable-parents.tsv](data/vtable-parents.tsv): the parent of each vtable.
- [data/script-function-table.tsv](data/script-function-table.tsv): the 225 script functions of the table g_0x78BCA0.
- [data/3dfpfpu-functions.tsv](data/3dfpfpu-functions.tsv) / [data/2dintmmx-functions.tsv](data/2dintmmx-functions.tsv):
  the functions of the two helper DLLs.

### notes/

Raw analysis notes that the pages cite: [renderer-init](notes/renderer-init.md),
[net-transport-notes](notes/net-transport-notes.md), [shadow-casters](notes/shadow-casters.md),
[shadow-receivers](notes/shadow-receivers.md), [terrain-light](notes/terrain-light.md),
[navmesh-generation](notes/navmesh-generation.md).

### evidence/

The verification logs: [live-checklist.tsv](evidence/live-checklist.tsv) (live checks),
[claim-checks.tsv](evidence/claim-checks.tsv) (machine-code checks of [I] claims), [t3-settled.tsv](evidence/t3-settled.tsv),
[t5-bug-checks.md](evidence/t5-bug-checks.md), and `t5/` (the read logs per area).

### tools/

Python 3 scripts. The ones that disassemble need capstone. The exe is not in the repository: set `GAME_EXE` to
your copy (md5 6b6db6a470eed909b5e26018653cc07e).

| script | what it does |
|---|---|
| [tools/xq.py](tools/xq.py) | questions on the index. `name`, `info`, `callers`, `callees`, `refs`, `field`, `find` work without the exe; `dword` and `raw` need it |
| [tools/disasm.py](tools/disasm.py) | disassembles code from the exe |
| [tools/coverage.py](tools/coverage.py) | checks that every byte of `.text` is accounted for (needs the exe) |
| [tools/xindex.py](tools/xindex.py) | builds `xref/` |
| [tools/deadcode.py](tools/deadcode.py) | computes dead-code.tsv; `why <addr>` shows what keeps a function live |
| [tools/gsfuncs.py](tools/gsfuncs.py) | dumps the script function table |
| [tools/factcheck.py](tools/factcheck.py) | keeps rewrites honest: lists every address, number and code name that a new page version lost |
| [tools/exe.py](tools/exe.py) | shared helpers |

### Typical questions

Run the commands from this folder (`docs/game-exe`).

| question | command |
|---|---|
| Who calls X? | `python3 tools/xq.py callers X` |
| Who writes field +0x4C of CUnit? | `python3 tools/xq.py field 4C w CUnit` |
| What does 0x4F1330 do? | `python3 tools/xq.py info 4F1330` |
| Is X ever run? | `python3 tools/deadcode.py why X` |
| Which page explains a subsystem? | [Which page for what](#which-page-for-what), then the [module map](#module-map) for an address |

### Not published

These are not in this folder: the exe itself, the Ghidra projects and the decompiles, the C rebuild sources
([rebuild.md](rebuild.md)), the game data and saves. Paths such as `_cpr/...`, `batch-*.tsv`, `tools/name.py`, `tools/sync_funcs.py`,
`tools/trivcls.py`, `tools/autostl.py`, `tools/layouts.py`, `tools/flows.py`, `tools/merge_structs.py`,
`tools/export_docs.py`, `tools/modules_doc.py`, `dead_closure.py` and `ehmap.py` are the private work files and scripts that produced
the tables. They are not published. `export_docs.py` and `modules_doc.py` write functions.tsv and modules.md.

## The engine in one page

Each part names the pages that explain it in detail, with their section numbers.

### Shell and frame loop (ui-framework.md 2, world-server.md 2.1)

`main` 0x456440 is WinMain. It does these steps:

1. It registers the window class `EIGAME`.
2. It creates one borderless `WS_POPUP` window of the configured resolution.
3. It reads the settings from `HKCU\Software\Nival Interactive\EvilIslands` into `AppSettings` g_0x79BC70. Every key is
   listed in ui-framework.md 2.5.
4. It creates the D3D7 device and runs a PeekMessage loop.

One frame runs, in this order:

1. `Net_TickAll` 0x4122D0.
2. `CWorldServer::Tick` 0x58DFF0, once per 55 ms (`g_0x78FF34` = 0x37; 0x1B at double speed; at most 5 ticks per frame).
3. `CWorldClient::Tick` 0x5641F0, on its own time accumulator.
4. `Session_ProcessRequest` 0x57C700, only when a zone change, load or menu request is waiting.
5. `CInterface::ProcessPendingScreens` 0x5F57C0.
6. `App_RenderFrame` 0x458010.

Input comes as Win32 messages (`App_HandleInputMessage` 0x457970). DirectInput gives only the mouse movement of the
drag-look. The cursor is drawn in software (`CSoftCursor`).

### Client and server in one process (world-server.md, world-client-players.md)

- Two world objects derive from `CWorld` (0x84 bytes: nine managers, the clock, the wind, the water levels).
  `CWorldServer` g_0x7AFF60 simulates. `CWorldClient` g_0x7AF5B8 renders.
- In single player the two talk through an in-memory `FileMsgStream` (`CWorldClient::AttachFileStream` 0x566CE0). The
  server treats it like a TCP peer.
- Each player is a `CPlayer` (0x134) plus a connection object: `CPlayerServer` (0x5128) on the server, `CPlayerClient`
  (0x50F8) on the client.
- Each server tick, `ReplicateToPlayer` 0x58B750 sends to the client:
  - the non-unit objects within 100 m of the player's view point, and the units the party can sense (msg 0x40 create,
    0x41 delta, 0x42 remove);
  - the effects (0x50 / 0x51 / 0x52);
  - the world state (0x70 rain, 0x71 time, 0x72 wind, 0x73 water levels).
- Orders go the other way as plain sub-messages (0x30 move, 0x31 attack, 0x32 / 0x33 cast, 0x36 interact).
- The protocol is two LZ streams of sub-messages: 25 client -> server opcodes and 41 server -> client opcodes. The lobby
  and the UDP / TCP transport under them are in net-transport.md.

### Object model (hierarchy.md, classes.md, renderer.md 3.1)

The class chain, with sizes and the main fields:

- `CObject` (0x1C): vtable, refcount +4, flags +8, id +0xC, typeId +0x10, manager +0x14.
- -> `CObject3D` (0x170): position +0x1C, quaternion +0x34, parts +0xD0, complection +0xC4, render scene +0xF0.
- -> `CMapObject`: buffs +0x194, the net sections, a "specific" object at +0x170.
- -> `CUnit` (0x4DC), `CTree`, `CBuilding`, `CStone`, `CStuffObject`, `CTrapObject`, `CMagicTrapObject`,
  `CLeverObject`, `CTorchObject`. A `CUnit` has its `CUnitServer` (0xB20) at +0x240 on the server, and a
  `CUnitClientSpecific` on the client.

Objects live in managers. `CBaseManager` (vtable 0x73B870, 25 slots) holds an id map and pools.
`CWorld::CreateManagers` 0x55EE40 creates the managers.

Objects come from `.mob` descriptors. `MobFile_Load` 0x481660 builds `CObjectDesc` / `CUnitDesc` / lever / trap / light /
sound / particle records. `CWorldServer::CreateObjectFromDesc` 0x5927C0 turns the kind of a record (+0x48) into an object.

The server keeps six id hashes: all (+0x12D70), dynamic, static, named, effects, and active (+0x104). In a playable zone
only the active set ticks (world-server.md 4.3).

### How a zone loads (world-server.md 4.5, world-client-players.md 8)

`Game_EnterZone` 0x57C460 calls `Session_EnterZoneFromParty` 0x57A060.

- **First visit:** `CWorldServer::LoadZone` 0x595480 runs. It loads the `.mpr` with `CAIMap::Load` 0x5B43C0, the AIGRAPH of
  the `.mob`, the objects with `LoadMapObjects` 0x596030, and compiles the zone script into the zone VM.
- **Return visit:** `LoadSave` 0x596E70 reads `saves\current\<zone>.sav`. Then the server simulates up to 1000 ticks of the
  campaign time that passed.
- **Client side:** the client receives msg 0x02 and runs `CWorldClient::LoadZone` 0x567AB0 (`CTerrain::Load` 0x6C68B0,
  the day-light tables, the composed hero skins). It answers 0x09. Then `PlayerIn` 0x590700 spawns the party heroes.
- **Leaving** writes `<zone>.sav`. A save slot is a copy of `saves\current\` plus `scenario.sav` and `mission.sav`
  (`MpFile` container: head word, version 0x74, LZ).

### How a frame renders (renderer.md, terrain-lighting.md, world-client-players.md 8)

The call chain: `App_RenderFrame` -> `BeginFrame` 0x503F40 -> `CInterface::Render3D` 0x5F5220 -> the Draw of the top
screen -> `CWorldClient::Render` 0x569E40. That function draws, in order:

1. the sky;
2. `CTerrain::RenderOpaque` 0x6C6230;
3. `RenderObjects` 0x56AFE0. `ClassifyCellObjects` 0x56A990 culls the 16-unit grid cells around the camera into a draw
   list and a shadow list, both sorted by material;
4. `RenderWater` 0x6C6330;
5. the fog of war, the particles, the lightning.

Then come `EndFrame`, `Draw2D` (the GDI blit surfaces), the cursor and the flip.

- All transforms run on the CPU. `3DfpFPU.dll` (`InitRenderer` 0x500B70) gives already transformed `VertexTL` vertices
  (FVF 0x1C4) to `DrawIndexedPrimitive`. The vertex-buffer path is dead.
- A model is one `CRenderScene` per (model, complection), blended from the eight `.fig` corners (`FindOrCreateScene`
  0x4F7150). A part is drawn by `CFigureClientSpecific::RenderLit` 0x5A7A70 with the light kernel of the pipeline (slot 40).
- The terrain is made of 32 x 32 unit sectors in an MRU cache (`CTerrain::GetSector` 0x6C8140). It is lit per vertex on the
  CPU (`TerrainSector_Relight` 0x6C3A00). `CWorldClient::UpdateDayLight` 0x566360 sets the sun again every frame.
- Animation uses one key per world tick (`CAnimationSystem2::SetTime` 0x50D600).
- The vanilla shadow is a 64 x 64 silhouette laid on the terrain (`RenderShadow` 0x51CE60).

### How a unit acts (combat.md, unit-ai.md, pathfinding.md)

`CUnitServer::Update` 0x552300 runs once per tick for every active unit. It does, in order:

1. regeneration;
2. the senses: `AiMemory::Tick` inside `Brain::Tick` 0x5D53B0 (vision cone + `TraceVisibility`; hearing is event-driven
   with a 26-tick delay);
3. the `Evaluate` of every motivation. The priorities: Guard / Patrol / Sentry 50, Suspection = interest, Aggression 10000,
   Fear 15000 / 3000, Player 10, Tamed 1e8;
4. the `Update` of the winning motivation;
5. the order machine.

**Orders** are a two-slot queue (queued +0x1B4 -> current +0x190, `DispatchQueuedOrder` 0x54A900) over seven states. A
combat order:

1. plans the swing (`PlanActionApproach` 0x54CA40);
2. rolls the hit when the swing starts (`ComputeHitChance` 0x555BD0 on the defender);
3. applies the hit at the action end tick `+0xE0` (`TakeHit` 0x553F40 -> `UnitStats_ApplyHit` 0x5254B0: seven damage types,
   per body part, armor tiers). The HP of the unit is derived from its parts.

**Movement:** `CAIMap::FindPath` 0x5BB350 is a Dijkstra search on 0.5 m tiles in a 32 x 32 window. Long trips use the `.mob`
AIGRAPH. Units are stamped into byte grids; the search does not look them up. The result is a `MoveRequest`. It is turned
into a Hermite `MoveCurve` that both sides evaluate each tick (`TickMovement` 0x547890 on the server, `ReplayMove` 0x535850
on the client).

**Stats** are `UnitStats` (0x704, at `CUnitServer +0x1E0`). They are packed into `CUnit +0x330` for the client.

### Spells, items, scripts (spells.md, items.md, script-vm.md, gs-functions.md)

**Spells.** A spell is a `spells.sdb` prototype row plus up to eight runes (`CSpellContainer::Finalize` 0x68BF60). The cast
path: order 4 / 5 -> `CastOrderSpell` 0x54EE10 -> `CWorldServer::CastSpellMulti` 0x58E850 -> one `CSpellEffect` (0xA8)
state machine per target.

- Damage goes through the ordinary hit record.
- Buffs are 0x14-byte records on `CMapObject +0x198`. `CMapObjectServer::TickBuffs` 0x515820 counts them down.
- The visuals are `CEffect*` objects. The server owns them and the client draws them.

**Items.** An item is a `CItem` (0x4C; id = proto row << 16 | material id). It is built once from an `items.idb` row and a
material row (`CItemConstructor::ApplyProto` 0x6A5D60). Heroes keep their items in a `HeroRecord` (0x784) inside `CParty`
(the `.mp` file).

**Scripts.** `CWorldServer` holds two `GSWorld` VMs: +0x12874 runs the zone script and is saved; +0x12A6C runs the console
and the one-shot texts.

- `Compiler_CompileText` 0x4D23A0 compiles WorldScript text into `SSCCmd` trees.
- `GSWorld::Tick` 0x4BF000 schedules them.
- `SSCScript::Run` 0x4B6760 is the switch over the 225-entry function table g_0x78BCA0.
- Scripts run on the server only.

### The UI (ui-framework.md, ui-screens.md)

- `CInterface` g_0x7C7D50 owns a stack of `CUIWindow` screens.
- The server picks the screen with msg 0x07 (`CreateScreenById` 0x5F5BA0): 1 battle HUD, 2 main menu, 3 dialog, 4 world
  map, 5 camp, 7 free camera, 8 credits, 9 exchange.
- Every widget is a `CObject3D` (`CUIWidget` 0x148). Its quads sit at depth z inside the scene. The layout uses a virtual
  800 x 600 space.
- Text is drawn with GDI on `CUIBlitSurface`s. They are blitted after the 3D pass.
- Events reach the `IUIEvents` sub-object at +0x94: the handlers first, then the children by rectangle.
- The camera `CCamera` g_0x79B2A8 is a target / yaw / pitch / distance model. It is eased each tick.
- The console (scancode 0x29) runs `@expr` lines through the console VM.

### Data files (data-sound.md, items.md, spells.md, terrain-lighting.md, docs/file-formats/)

- `database.res` holds the tagged archives: `items.idb`, `spells.sdb`, `perks.pdb`, `units.udb`, `Levers.ldb`,
  `prints.db`, `acks.db`, `quests.qdb`. They are read by `Archive_ReadTagged` 0x409070. A record is
  `[tag][len*2 | wide bit][bytes]`. Fields are found by tag. No field is mandatory.
- `.res` archives are read through `CMappedResource` (world-server.md 5):
  - `figures.res`: `.fig` meshes, `.bon` / `.lnk` skeletons, `.anm` clips, `.adb` clip tables;
  - `textures.res`: `.mmp`;
  - the zone `.mpr`: a `.mp` header + one `.sec` per sector;
  - the `.mob` (ChunkFile nodes), `aiinfo.res`, `sounds*.res`.
- Saves and party files share `MpFile` / `CParty::Write` 0x661C10.
- Particles: one `CParticle` (0x1F0) per effect, with a table of constants per type (`CParticle::Init` 0x485540).
- Sound is Miles with 15 channels (`CSoundManager` g_0x7AF784). An mp3 music thread is directed by `CMusicSystem` from
  `music.reg`.
- The layouts of the files are in docs/file-formats/ (adb, aigraph, database, figure, mmp, mob, mp, reg, res, sav, umtexts).

### The network (world-client-players.md, net-transport.md)

- The in-game protocol (opcodes, payloads, handlers, the join / leave / respawn sequences) is in world-client-players.md 3-6.
- The transport, the lobby, ChunkFile, LZ and the delta codec are in the network transport and lobby page
  (net-transport.md). The raw layouts of net-notes.md are behind it.

## Which page for what

Find your question in the left column. The page and section that answer it are on the right. When a row names two pages,
the sections are given in the same order.

| Question | Page | Section |
|---|---|---|
| Startup order, command line switches, what `main` creates | ui-framework.md | 2.1 |
| Every registry settings key and its `AppSettings` offset | ui-framework.md | 2.5 |
| The frame loop, the 55 ms accumulators, the client speed factor | world-server.md; ui-framework.md | 2.1; 2.3 |
| Zone kinds, server modes, `map.txt` zone records | world-server.md; ui-framework.md | 2.3; 2.6 |
| What a zone load does, step by step (server) | world-server.md | 4.5 |
| What a zone load does (client: terrain, skins, day light) | world-client-players.md | 8 |
| Which objects tick (the active set, sleeping units) | world-server.md | 4.3 |
| `.mob` descriptor kinds -> objects | world-server.md; data-sound.md | 4.4; 6 |
| `.mob` chunk ids and fields (OBJECT, UNIT, UNIT_LOGIC, LIGHT, SOUND ...) | data-sound.md | 6.1-6.3 |
| The save file chunks (`mission.sav`, `<zone>.sav`) | world-server.md | 4.8 |
| Save slots, `saves\current`, `scenario.sav`, `info.sav`, `shot.sav` | world-server.md; ui-screens.md | 2.5; 7 |
| What the script VM saves (chunk 12) | script-vm.md | 8 |
| Replication: what a client is told and when | world-server.md; world-client-players.md | 4.7; 6 |
| The in-game opcodes (client -> server, server -> client) | world-client-players.md | 4, 5 |
| Join, leave, zone change, respawn, disconnect sequences | world-client-players.md | 3 |
| `CPlayer` / `CPlayerClient` / `CPlayerServer` layouts | world-client-players.md | 7 |
| Lobby, transport, ChunkFile, LZ, delta codec | net-transport.md; net-notes.md | 3 transport (packet types, handshake, reliability, 220-byte budget), 4 lobby catalogue, 5 primitives, 7 corrections |
| The stat scramble (anti-tamper) | world-server.md | 4.9 |
| `.res` archive readers, `CMappedResource`, `CObjectManager` | world-server.md | 5 |
| The server unit tick, order of operations | combat.md; unit-ai.md | 2; 2.1 |
| Order kinds, the two-slot queue, the entry points | combat.md | 3.1 |
| The hit chance formula and the called-shot penalties | combat.md | 4.2 |
| Damage per body part, armor tiers, crippling, death | combat.md | 4.4 |
| Max HP, level, action speed, attack period, regeneration | combat.md | 5 |
| Attack animation selection and clip keys | combat.md | 4.5 |
| Arrows and ranged hits | combat.md; spells.md | 4.4; 7.2 |
| What the client computes for a unit (replicated sections) | combat.md | 8 |
| How the AI picks a target (the score) | unit-ai.md | 7 |
| The motivations as state machines and their priorities | unit-ai.md | 3.5, 6 |
| Vision, peripheral sight, sense life, hearing | unit-ai.md | 4 |
| Relations masks, call for help, alarm propagation, alarm slots | unit-ai.md | 5 |
| The `.mob` logic slot fields (Model, AggrMode, Help, Wait ...) | unit-ai.md; data-sound.md | 3.6; 6.2 |
| Party follow, regroup, the battle button | unit-ai.md; pathfinding.md | 6.9, 8.3; 5.5 |
| Passability nibbles, slope tables, object volumes | pathfinding.md | 3.1-3.2 |
| Unit stamps and unit-vs-unit collision | pathfinding.md | 3.3 |
| The tile and nav-level path search | pathfinding.md | 4 |
| `MoveRequest` wire format, `MoveCurve`, speeds | pathfinding.md | 5.1-5.3 |
| Blocking, waiting, re-pathing, follow chains | pathfinding.md | 5.4 |
| `spells.sdb` prototype fields and the rune formulas | spells.md | 2, 3.1 |
| The cast path (checks, animation, target selection) | spells.md; combat.md | 4; 7 |
| The spell kind table and what each spell does | spells.md | 2.2, 5.2 |
| The buff kind table (record, readers, visuals) | spells.md | 6 |
| The `CEffect*` object classes and their replication | spells.md | 7 |
| `items.idb` fields by tag | items.md | 2 |
| The item price / weight / durability formulas (`ApplyProto`) | items.md | 3 |
| `HeroRecord`, `CParty`, the `.mp` file | items.md | 5 |
| Equipment slots, durability wear, loot | items.md; combat.md | 6; 6 |
| The shop stock generator | items.md | 7 |
| Camp prices, constructor rules, tabs | ui-screens.md | 4 |
| The script grammar as parsed, lexer quirks, compile errors | script-vm.md | 2-4 |
| Script scheduling (`if/then` pairs, waits, `For`) | script-vm.md | 6 |
| The 225 script functions, parameters, handlers | gs-functions.md | 3, 4 |
| Where the code differs from the vendor scripting reference | gs-functions.md | 6 |
| The console: commands, cheat mode, `@expr` | ui-framework.md; script-vm.md | 4.7; 7 |
| `keyboard.ini` actions and key names | ui-framework.md; ui-screens.md | 3.1; 10 |
| The camera model, controllers, `.cam` files | ui-framework.md | 3.5-3.6 |
| Screen ids, the screen stack, draw order | ui-framework.md; ui-screens.md | 4; 2 |
| Widget vtable slots, event dispatch, quad builders | ui-framework.md | 5 |
| How a HUD click becomes an order message | ui-screens.md | 12 |
| The dialog screen and briefing scripts | ui-screens.md | 3 |
| The options table (globals per option) | ui-screens.md | 10 |
| The D3D7 device, render states, state blocks | renderer.md | 2 |
| The figure morph blend (`.fig` corners -> mesh) | renderer.md | 3.3 |
| Drawing an object and a part (lights, textures, materials) | renderer.md | 3.4-3.5 |
| Animation loading and playback (`.bon`, `.anm`, `.adb`) | renderer.md | 4 |
| Shadows (vanilla silhouette, terrain self-shadow, receiver mesh) | renderer.md; terrain-lighting.md | 3.6; 4.3, 10.3 |
| The `.mp` header and `.sec` sector layout | terrain-lighting.md | 2 |
| Terrain lighting formulas (sun, ambient, point lights, water) | terrain-lighting.md | 4 |
| Water levels, waves, the stripes | terrain-lighting.md | 5 |
| Textures (`.mmp` load path, formats, cache budget) | terrain-lighting.md | 6 |
| Sky, fog of war, lightning, prints | terrain-lighting.md | 7-10 |
| The tagged database archive format | data-sound.md | 2 |
| `units.udb` fields (Monsters, RaceModels, HitLocations, NPC) | data-sound.md | 3 |
| `quests.qdb` and `quest.reg` | data-sound.md; ui-screens.md | 4; 9 |
| Particle types and the particle loop | data-sound.md | 7 |
| Sound channels, attenuation, the sample cache | data-sound.md | 8.2 |
| Music tracks and the director | data-sound.md | 8.3 |

## Module map

The linker kept the code of each source file in one piece. So `.text` splits into ranges that each have one theme.
[modules.tsv](modules.tsv) lists them (generated). [modules.md](modules.md) lists the largest functions of each range.

- "group" is a short theme label.
- "page" is where the range is read.
- "named only" means: the functions carry names and one-line purposes in functions.tsv, but no page reads the range as a
  whole.

| range | what | group | page |
|---|---|---|---|
| 0x401000-0x402000 | math: vec3/quat helpers (CObject3D transform) | leaf | named only |
| 0x402000-0x405000 | CObject root + CBaseManager (id map, pools, RegisterInstant) | core | hierarchy.md, classes.md |
| 0x405000-0x40C000 | STLport containers / node allocator (no strings) | leaf | CRT / STLport (stlport.md) |
| 0x40C000-0x411000 | CCamera (+ camera .cam files) | client | ui-framework.md 3.6 |
| 0x411000-0x414000 | CCamera helpers, STLport deque, Net_TickAll, ServerInfo / JoinMessage / ChatMessage / NamedEventMessage, LobbyServer::ctor | net | ui-framework.md 3.6; net-transport.md |
| 0x414000-0x41A000 | net message classes (NetMessage subclasses), LobbyServer map list, variables, file transfers, player events | net | net-transport.md |
| 0x41A000-0x42D000 | net lobby: LobbyServer / LobbyClient (players, chat, maps, variables, file transfers, pairing/party records), ChunkFile fields | net | net-transport.md |
| 0x42D000-0x42E000 | CClientSpecificManager; ChunkFile (tag+length chunk reader-writer over CFile), vector<byte>, polygon clipping | core | net-transport.md (ChunkFile); rest named only |
| 0x42E000-0x433000 | GameBuffer; Vertex32_Lerp, OBB tests, Mat3_Solve, LZ compressor, BigNum_ModExp + RIPEMD-128 key hash, NetPeer::ctor | leaf | net-transport.md (LZ, NetPeer); rest named only |
| 0x433000-0x444000 | net transport: NetConnection / NetServer / NetClient | net | net-transport.md |
| 0x444000-0x446000 | debug text (Courier New), std::map<string, string>, CStringFinder, NetServerRecord vector helpers | client | read (t7 2026-11-06), findings.md |
| 0x446000-0x447000 | CFakeUnit (+ shared CUnit slot getters) | units | read (t7 2026-11-06), combat.md |
| 0x447000-0x453000 | 3ds model import / figure export (editor leftover): Scene3ds_*, WeldVertices, AnimNode_Write .ani / .ast / .bon | figures | named only (editor leftover) |
| 0x453000-0x455000 | CFigure base in-place constructors, CFakeFigure dtor, hash / CList / aligned vector helpers | figures | renderer.md 3.3 |
| 0x455000-0x456000 | CObject helpers (GetWorld, SetManager), PlayerRelations, disk / capture | core | unit-ai.md 5.1 (PlayerRelations) |
| 0x456000-0x461000 | application: main window, settings sections, DX7 check, sysmsg.txt, map.txt | app | ui-framework.md 2 |
| 0x461000-0x463000 | CHoover (loot collector) + CInventory + keyboard.ini | client | items.md 6; ui-framework.md 3.1 |
| 0x463000-0x466000 | Levers.ldb loader | data | data-sound.md 5 |
| 0x466000-0x469000 | CLightning (lightning.dat) | effects | terrain-lighting.md 9 |
| 0x469000-0x470000 | .mob object descriptors (CObjectDesc / CUnitDesc / CLightDesc / CSoundDesc / CParticleDesc / torch / lever / trap) + 3DS figure builder | app | data-sound.md 6; world-server.md 4.4 |
| 0x470000-0x474000 | AI state names + DirectX error text | misc | named only |
| 0x474000-0x47E000 | MFC CArray/CMap instantiations, IStream/CMemStream/CFileStream, MsgStream family, CTcpNetDriver, Huffman coder, unit prototype apply | net | net-transport.md; net-notes.md |
| 0x47E000-0x481000 | net delta codec: DeltaWriter/DeltaReader, DeltaCodecSet, GameException, FatalError | net | net-transport.md; net-notes.md |
| 0x481000-0x484000 | mission/zone file loader (MobFile) + std::map instantiations | renderer | world-server.md 4.4; data-sound.md 6 |
| 0x484000-0x499000 | particle effects (CParticle) | effects | data-sound.md 7 |
| 0x499000-0x4B7000 | script API (GS* functions) + colour/percentage parsers | script | gs-functions.md 3; script-vm.md 7 |
| 0x4B7000-0x4BB000 | script API (cont.) | script | gs-functions.md 3; script-vm.md 7 |
| 0x4BB000-0x4D6000 | WorldScript compiler (lexer, #define, GSWorld) + spell name table | script | script-vm.md 2-6 |
| 0x4D6000-0x4D7000 | CServerSpecificManager + CTorchObjectSpecific; ClipBuf / ShadowProjector | core | terrain-lighting.md 10.3 |
| 0x4D7000-0x4DA000 | CSkyObject / CSky | client | terrain-lighting.md 7 |
| 0x4DA000-0x4DB000 | GameBuffer (stream) | leaf | named only |
| 0x4DB000-0x4E1000 | CSysInfo + CTextManager | app | named only |
| 0x4E1000-0x4E3000 | CVisibilityFog / CVisFogManager | client | terrain-lighting.md 8 |
| 0x4E3000-0x501000 | renderer: D3D7 device, state blocks, vertex buffers (dead), MMX | renderer | renderer.md 2 |
| 0x501000-0x50A000 | renderer: I3DFigureImpl (frame, draw entries) + old animation code | renderer | renderer.md 2, 4.4 |
| 0x50A000-0x50E000 | CAnimationTrack / CAnimationNode / CAnimationSystem2 | figures | renderer.md 4 |
| 0x50E000-0x51A000 | CMapObject (net state, buffs, specifics) + CMapObjectClientSpecific + CMapObjectServer + CObject3D (parts, LoadModel) + unit prototype lookup | objects | renderer.md 3.1, 5; spells.md 6 |
| 0x51A000-0x520000 | CObject3DClientSpecific (texture sets, materials, skins, wounds, shadows, invisibility) + CObject3DServer + perks.pdb | objects | renderer.md 3.4-3.6; combat.md 5 |
| 0x520000-0x529000 | unit stats & damage model (UnitStats, damage types, hit locations) | units | combat.md 4-5 |
| 0x529000-0x52E000 | CTree / CBuilding / CStone / CStuffObject / CTrapObject / CMagicTrapObject / CLeverObject / CTorchObject + udb record serializers | objects | world-server.md 4.4; pathfinding.md 3.4; data-sound.md 3 |
| 0x52E000-0x533000 | CUnit (+ CFakeUnit overrides) | units | combat.md; items.md 6 |
| 0x533000-0x53A000 | CUnitClientSpecific | units | combat.md 8 |
| 0x53A000-0x545000 | units database (units.udb) | data | data-sound.md 3 |
| 0x545000-0x557000 | CUnitServer (update, combat, orders) | units | combat.md 2-4 |
| 0x557000-0x55E000 | CUnitServer helpers (no strings) | units | combat.md 2-4 |
| 0x55E000-0x565000 | CWorld base (managers, time of day) + CWorldClient start (grids, CBridgeManager, sky, day-light tables, CWeather) | world | world-server.md 3; world-client-players.md 8 |
| 0x565000-0x579000 | CWorldClient: LoadZone, Render / RenderObjects, picking, prints, zone exits, hero units, net attach | world | world-client-players.md 8 |
| 0x579000-0x57A000 | game session helpers: stat scramble, MpFile, MainMenu entry | ui | world-server.md 2.5, 4.9 |
| 0x57A000-0x58A000 | game session: saves, zone entry, lobby glue, databases, scenario / mission.sav | app | world-server.md 2 |
| 0x58A000-0x595000 | CWorldServer: object creation, hashes, replication, weather / time, spells, hero spawning, loot, experience | world | world-server.md 4 |
| 0x595000-0x59F000 | CWorldServer::LoadZone / NewZone / LoadMapObjects / LoadSave / WriteSave / UnloadZone + container instantiations | world | world-server.md 4.5, 4.8 |
| 0x59F000-0x5AD000 | CFigure (.fig mesh, morph deltas, bounds) + CFigureClientSpecific (Render / RenderLit) + CFigureManager (figures.res, skeletons, clips) | figures | renderer.md 3-4 |
| 0x5AD000-0x5C6000 | CAIMap: grids, collision map, path finders, nav grid, stamps; AiAcknowledge | ai | pathfinding.md 3-4; unit-ai.md 5.5 |
| 0x5C6000-0x5C8000 | MoveRequest / CMover / MoveCurve | units | pathfinding.md 5 |
| 0x5C8000-0x5D3000 | unit AI: perception (StimulusMap, AiMemory), AiInfo, spell scoring | ai | unit-ai.md 3-4, 7 |
| 0x5D3000-0x5E2000 | unit AI: the motivations (AiLogic*), Brain | ai | unit-ai.md 6, 8 |
| 0x5E2000-0x5E3000 | IUIEvents defaults + CUIMessageLog | ui | ui-framework.md 4.6 |
| 0x5E3000-0x5E7000 | console (CUIConsole), software cursor (CSoftCursor), ScreenFade, CI3DFigure | renderer | ui-framework.md 3.3, 4.7; renderer.md 3.5 |
| 0x5E7000-0x5EE000 | UI: camera controllers, UIQuadMesh, unit previews / portraits, camp frame widgets | ui | ui-framework.md 3.5, 5.5, 5.8 |
| 0x5EE000-0x5FD000 | UI: CInterface screen manager, item / spell / perk info panels, STL leaves | ui | ui-framework.md 4, 5.9 |
| 0x5FD000-0x602000 | UI: CUIWidget / CUIWindow (arrays, dispatch, draw), CUIBlitSurface, UIButton | ui | ui-framework.md 5 |
| 0x602000-0x60E000 | UI: dialog screen (speakers, topics, briefing), lobby status bar | ui | ui-screens.md 3 |
| 0x60E000-0x645000 | UI: camp, party screen, lobby, exchange, esc menu, credits, world map, main menu, boxes, battle HUD | ui | ui-screens.md 4-8, 12 |
| 0x645000-0x65F000 | UI: HUD strips, quest log, options, save / load, tutorial, generic controls, DirectInput mouse, RichEdit | ui | ui-screens.md 7, 9-13 |
| 0x65F000-0x664000 | CParty (HeroRecord 0x784, party items, variables), PartyStore (*.mp), credits scroller | world | items.md 5 |
| 0x664000-0x674000 | CPlayer / CPlayerClient / CPlayerServer: in-game protocol, party sync, tracked objects, CPlayerManager, CMappedResource | net | world-client-players.md 2-7; world-server.md 5 |
| 0x674000-0x676000 | resources: CResourceBase / CMappedFile + CObjectManager | data | world-server.md 5 |
| 0x676000-0x683000 | CEffect* (sounds, lights, particles, arrows, walls, lightning, tornado, moshka) | effects | spells.md 7 |
| 0x683000-0x68C000 | CSpell / CSpellContainer / CSpellConstructor / CSpellManager, spells.sdb | spells | spells.md 2-3 |
| 0x68C000-0x68F000 | CLight / CLightManager / CMaterial / CMaterialManager | renderer | terrain-lighting.md 4.5-4.6 |
| 0x68F000-0x69F000 | CTexture / CTextureManager (.mmp), CFileRegistry, CIniFile, CWinRegistry, ShopStock (0x699000), STL leaves | renderer | terrain-lighting.md 6; items.md 7 |
| 0x69F000-0x6AE000 | CItem* + CItemConstructor + CItemManager + items.idb | items | items.md 2-4 |
| 0x6AE000-0x6B4000 | quests database (quests.qdb, quest.reg) | data | data-sound.md 4 |
| 0x6B4000-0x6C3000 | CMusicSystem / CSoundManager / mp3 (Miles) | sound | data-sound.md 8 |
| 0x6C3000-0x6CC000 | CTerrain: .mp / .sec, sector cache, lighting, water, textures, render passes, lights | world | terrain-lighting.md 2-5 |
| 0x6CC000-0x6E0000 | terrain prints (decals), CBitmapDib, prints.db / acks.db, WaterLevels | renderer | terrain-lighting.md 10-11 |
| 0x6E0000-0x73B000 | MSVC runtime, MFC 6 pieces, STLport | crt | CRT / STLport (library names where recognisable) |

## Files

### Generated tables

They are exported from `_cpr/claude-re/full/`, the private working database of the reverse.

- [functions.tsv](functions.tsv): every function (addr, size, name, status, one-line purpose), 16151 rows, all `named`.
  `tools/export_docs.py` writes it from the full table. In the private work, `tools/name.py` updates that table and
  `tools/sync_funcs.py` keeps it in step with Ghidra.
  - Generic names such as `GetField_8_xxxxxx`, `InitFields4_xxxxxx`, `SmartPtr_CallSlot4_X` or `HeapArray_Free_X` come
    from a shape classifier (`tools/trivcls.py`, `tools/autostl.py`). The number or letter at the end only keeps the name
    unique.
- [structs.tsv](structs.tsv): the typed struct fields (class, parent, size, off, type, name, note), 4528 rows over 445
  classes. It is a copy of the full table. The rows were merged by hand from the per-round `batch-*-structs.tsv` with
  `tools/merge_structs.py`.
- [layouts.tsv](layouts.tsv): the raw field harvest of 2026-10-18 (class, offset, C types seen, method count, example
  methods). `tools/layouts.py` made it from the decompiles. It is frozen since 2026-10-27: do not run it again on the typed
  decompiles. structs.tsv supersedes it.
- [modules.tsv](modules.tsv) / [modules.md](modules.md): the address ranges of the module map with their function counts
  (`tools/export_docs.py`), and per module the largest functions with their purposes (`tools/modules_doc.py`).
- [flows.md](flows.md): pruned call trees from the key entry points (main loop, session, zone load, render, unit tick,
  orders, network receive, script tick, save / load), two levels deep (`tools/flows.py`).
- [gs-functions.md](gs-functions.md) section 4 and [data/script-function-table.tsv](data/script-function-table.tsv): the
  225-entry script function table, dumped from the exe by `tools/gsfuncs.py`.

### Hand-written pages

- The 14 subsystem pages listed in [Which page for what](#which-page-for-what), plus net-transport.md.
- [findings.md](findings.md): the log of the reverse in time order, with the first layouts.
- [hierarchy.md](hierarchy.md) / [classes.md](classes.md): the root classes, the vtable slot tables, the kinds and typeIds.
- [net-notes.md](net-notes.md): the stream, codec, lobby and party layouts.
- [stlport.md](stlport.md): the STLport container layouts, to recognise them in memory.
- [item-tables.md](item-tables.md): what an item id outside the tables does.
- [rebuild.md](rebuild.md): rebuilding the exe from the lifted source (the byte-identical asm stage and the hybrid C stage).
- [bugs.md](bugs.md): the bug list (see [Bugs](#bugs-bugsmd)).

### Conventions

These hold on all pages. The [glossary](STYLE.md#glossary) explains the terms.

- **Tags:** **[V]** read directly in the decompile, **[I]** inferred from several functions, **[?]** a guess or not
  resolved. gs-functions.md uses the letters V / I / G in a column instead.
- **Addresses** are virtual addresses in game.exe. The image base is 0x400000. `.data` VA 0x783000 = file offset 0x383000.
  `g_0x...` is a global variable at that address. `vt 0x...` is a vtable. "slot N" / `vt[N]` is the virtual function at
  offset N*4 of the vtable.
- **Offsets** are `this+off` in bytes, in hexadecimal. Struct sizes are in bytes.
- **Tick:** one server world tick, `CWorldServer +0x64` = g_0x7AFFC4. It lasts 55 ms at normal speed (g_0x78FF34 = 0x37;
  0x1B at double speed), about 18 per second. The client tick is `CWorldClient +0x64` = g_0x7AF61C. One `GSWorld::Tick` =
  one server tick.
- **Game time:** the game hour is 900 ticks (49.5 s) at the default rate 60. "gtime" is the campaign clock in game hours.
- **Distances** are in metres. One metre = one world unit = the spacing of the terrain vertices. The AI grid tile is 0.5 m.
  A terrain sector is 32 x 32 units. The path and mover code works in tile units (metres x 2).
- **UI space:** the UI is laid out in a virtual 800 x 600 space. `UiScale::ScaleRect` 0x5F7CA0 maps it to the screen.
- **Colours:** in UI text they are GDI `COLORREF` BGR; in the renderer they are D3DCOLOR 0xAARRGGBB.
- **Page ends:** every page ends with "What is not known", "Corrections to earlier notes" and a function index. The batch
  rows behind a page are in the private files `_cpr/claude-re/full/batch-<page>.tsv` and `batch-<page>-structs.tsv`.

## Bugs (`bugs.md`)

[bugs.md](bugs.md) lists the 23 bug candidates of the 2026-11-06 deep read. Each one was verified a second time in the
machine code. The result: 17 confirmed (most are cosmetic or cannot be reached), 4 refuted, 2 design. Later entries
(#24 onward) come from the live checks and the T7 reading round.

The ones that matter in the shipped game:

- #8: the multiplayer decompressor trusts the length in the packet (remote crash).
- #13: a long chat line can corrupt the heap (needs a modified client).
- #14: a dialog voice line played a second time is silent.
- #15: ambient one-shot sounds only pan to one side.
- #19: most Ingos night one-shot sounds name files that do not exist.
- #21: a Universal Mod save with a new weapon / armour blueprint crashes the vanilla game when the item is shown.

## Dead code (`dead-code.tsv`)

[dead-code.tsv](dead-code.tsv) lists 2504 functions (337927 bytes, about 330 KB) that can never run:

- 1444 in the game code below 0x6E0000 (291958 bytes);
- 1060 in the libraries (45969 bytes).

`tools/deadcode.py` computes the list from the published tables alone. A function is live when a root reaches it through
code references. The rules:

- The roots are the entry point 0x6EC2F9, the exception funclets, and every function whose start a data table holds
  (pointers in `.rdata` / `.data`).
- A vtable is not a root by itself. Its slots are live only through code that uses the vtable.
- The cases of a switch are reached through the switch table, from the function that uses the table.
- `python3 tools/deadcode.py why <addr>` shows the chain of references that keeps a function live.

Examples of big dead pieces (from the older list, see [History](#history)):

- the second 3ds entry point `Scene3ds_BuildFigures` and 9 `Chunk3ds_*` readers. The rest of the 3ds importer can be reached
  only through `CFakeUnit`, object kind 0x39. No shipped map places that kind and no code creates it, so it is unused in
  practice (world-server.md 4.4);
- the ini settings reader / writer (`AppSettings::ReadFromIni / WriteToIni`). The game uses the registry;
- `GSWorld::Decompile` and one `Decompiler_*` writer;
- the AI stimulus entry points (`PerceiveFootsteps`, `PerceiveStimuli`);
- the oriented-box intersection tests;
- 17 `CTerrain` ray / quad helpers;
- the RIPEMD-128 / big-number code.

A re-implementation can skip the dead functions.

## Known gaps

This is the state on 2026-11-06. Two things came before it:

- an offline pass that closed the "What is not known" lists of the pages;
- live sessions that settled every row of [evidence/live-checklist.tsv](evidence/live-checklist.tsv). The results are
  tagged `[V live ...]` on the pages.

What is left is either **untestable** (no code path reaches it in the shipped game) or a field that no code reads.

The last 55 `[I]` (inferred) claims were checked again against the machine code the same evening. The check used a
disassembly index of the whole exe (`tools/xindex.py` + `xq.py`). The log is [evidence/claim-checks.tsv](evidence/claim-checks.tsv).

- 51 were real claims (4 more only quote old claims). 35 were confirmed and 16 corrected.
- Among the corrections: `GetBSZValue` works and returns the water surface height; the body-part Weight / Vitality columns;
  merchant 5 = Rick; the icon caches of the camp; the spell id sequence that is always 0; the loop bit of sound sequences;
  and a new 2DintMMX alpha bug (bugs.md 25).
- The only `[I]` tags left quote old claims in the corrections tables.

### Per page

- world-server.md: nothing open (settled 2026-11-06: the `LoadSave` stuck-unit fix-up, the previous-state records, `Quest +0x10`,
  the loot owner check, the mercenary dialogs, why `bz7g` is kept, the `.mp` flag byte).
- world-client-players.md: nothing open (`CUnit +0x256` is a 0 / 1 miss flag, `UnitProto +0xB0` is Detections Sight; live: a
  bridge owner with several walkable quads is clipped once per quad, the fog of war, HideObject only in the base scenes).
- combat.md / unit-ai.md: nothing open (live: the online kill XP split, the green damage numbers on monsters, the alarm countdown
  of 75 whatever the slot Wait).
- pathfinding.md: nothing open (live: the `FindUnitsNear` corner miss for radii 16..32 m).
- spells.md: the buff `+0x10` flag byte is never read; shapechange and comprehend have no server script; the campfire that never
  ends is design (bugs.md #16).
- items.md: nothing open (`CloneItem` settled).
- renderer.md: nothing open offline (settled 2026-11-06: rain / snow vertex colours are never written, the figure flag 0x200 is
  write-only, particles are sorted back to front, the alternate animation tracks can never load, the scene refcount holders, the
  texture kinds; live: the stun pulse is invisible, the re-morph is in place, the rain vertices are white from `CVertexScratch::Reserve`).
- terrain-lighting.md: nothing open. Live: the 0.8 s water stripes are the tile cycle; the water pass draws with SRCALPHA /
  INVSRCALPHA blending. Settled 2026-11-06: the visible terrain is a +-100 m square around the ground point of the camera
  (`SetVisibleArea`; `SetVisibleQuad` is dead); the second colour of the sky is a sun glow; the released-texture cache.
- ui-framework.md: nothing open (the info panels' `Format` arguments, the font sizes, the cursor compose operands and square
  cursor frames settled 2026-11-06); `CamCtlClassic` / `CamCtlSimple` are dead.
- ui-screens.md: nothing open offline (settled 2026-11-06: NPC portraits are quest item icons, shops re-roll after each
  `QuestComplete`, `Exchange(a, b, c)` = partner offer / our offer / our party, the hero creation limits, the master request id,
  one exit per talk zone, the battle HUD branches, the minimap squares = quest lights, the addrbook id; live: a sold prototype
  joins the merchant's allowed list, combat music waits for the calm track).
- net-transport.md: the delta codec bases are settled (A = creation state, B = last sent state); the master server's reply is
  untestable (no master exists).
- script-vm.md / gs-functions.md: nothing open.
  - No `CArchive` is ever made, so every MFC `Serialize` path is dead.
  - No `CWinApp` is made either. So its virtuals (InitInstance 0x70D79A, Run 0x707A13, ExitInstance 0x70DBEB, ...) and the
    profile / registry helpers 0x70B43A..0x70E010 are dead. Only CWinApp::DoMessageBox runs: AfxMessageBox calls it with
    this = NULL [V, T7 lib05].
  - `CreateFXSource` loops and `CreateFX` plays once.
  - Randomized sound sources never play without the um-engine patch.
- data-sound.md: RaceModels `+0x158..` (Unk47..50) have no reader. The 60 particle emit / step callbacks are named but not
  described one by one. Settled 2026-11-06: the sound descriptor fields, `Quest +0x10`.

### Global

- Every function has a settled name: functions.tsv has 16151 rows, all `named`.
- Five small code blocks were missing from the database at first (Ghidra missed them). They are described on their pages,
  and they now have rows in functions.tsv:
  - 0x41F270: the confirmed-exchange handler of the lobby (ui-screens.md 6);
  - 0x50AAA0 / 0x50CB30: animation track loaders that cannot be reached (renderer.md 6);
  - 0x5A7140: an unreferenced figure flag wrapper;
  - 0x6CA170: the unreferenced `SetVisibleQuad` wrapper.
- The CRT, MFC 6 and STLport region 0x6E0000-0x73B000 and the STLport leaf module 0x405000-0x40C000 carry library names
  where they were recognised.
- Editor leftovers are named but not read as code paths:
  - the 3ds import / figure export 0x447000-0x453000, and `Scene3ds_BuildFigures` 0x46F1F0;
  - the old `.ani` animation loaders 0x505410-0x508D30;
  - the terrain editing and `.sec` writer functions in 0x6C3000;
  - the script decompiler `GSWorld::Decompile` 0x4D53C0 and the five one-list `Compiler_*` entry points;
  - the dead vertex-buffer path of the renderer;
  - `CamCtlClassic` / `CamCtlSimple`, `OnMsg38_Unused`, and the ten script ids with no `Run` case.

## Exception-handling code (eh-funclets.tsv)

The C++ exception code that the compiler made is listed apart, in [eh-funclets.tsv](eh-funclets.tsv). It has 16002 rows,
185 KB in all. It was generated from the exe's own tables by the private script `ehmap.py` (2026-11-06). The rows are of
three kinds:

- 2,963 handler stubs: `mov eax, FuncInfo; jmp __CxxFrameHandler` (FuncInfo magic 0x19930520);
- 12,657 unwind funclets. Each one destroys one local or member when an exception leaves its owner function between two
  states, for example "lea ecx, [ebp-0x3c]; jmp CString::~CString";
- 382 catch handlers.

Every row names its owner function (the function whose prologue registers the stub), the unwind state and the code. These
blocks are not in `functions.tsv`. The sizes were fixed on 2026-11-07: a conditional funclet includes its own forward
branches, and a catch block ends at its rethrow.

## Bytes in .text that are not functions (not-functions.tsv)

[not-functions.tsv](not-functions.tsv) has 428 rows (addr, size, old name, what it is, batch). They are blocks that earlier
passes registered as functions, but that the T7 reading round (2026-11-07) showed are not function starts:

- switch jump tables and index tables;
- alignment padding;
- addresses inside another instruction;
- bytes that cannot be reached after a call that never returns.

They were moved out of `functions.tsv` so that every byte stays accounted for. The last pass (rows `gap-final`) added the
tables and data that sat between functions.

No entry overlaps a function row. When a later size fix made a function cover an entry, the entry was dropped. When an entry
ran into the next function, it was cut to the bytes outside functions (its note says "trimmed").

## Coverage

**Complete.** Every function of `functions.tsv` was read from its own code. Every byte of `.text` belongs to one of:

- a function row in `functions.tsv`;
- an exception-handling block in `eh-funclets.tsv`;
- a block in `not-functions.tsv`;
- alignment padding (int3 / nop / filler instructions).

The check is `tools/coverage.py` (it needs the exe). It reports 0 uncovered bytes and 0 overlapping rows in `.text`
0x401000..0x73A670 (3380848 bytes).

Ten rows are tagged "[nested: ...]". They are CRT `__finally` blocks that lie inside free / _heap_alloc / realloc / _msize /
_expand / calloc.

The last open item, the UI y flip in matrix stack 7, is found: it is the game's own `Mat4_FlipY` plus the EIStarter
WideScreen patch (renderer.md 2.3).

Coverage (16151 functions): named 16151.

## History

Older states of the counts and checks on this page. The current numbers are in the sections above.

- **Function count.** functions.tsv first had 13797 rows: 13731 named and 66 still tagged `guess`. A later note said that
  every one of the 13,881 functions in the database had a settled name (no `guess` left since 2026-11-06). Now there are
  16151 rows, all `named`.
- **Struct fields.** structs.tsv first had about 3400 fields typed by hand: 3386 rows over 307 classes. Now: 4528 rows over
  445 classes.
- **Coverage round.** The coverage was completed on 2026-11-07 in the T7 round: every function got depth `read`. At that time
  1,696 functions were tagged as dead code in their purpose.
- **Old coverage check.** The first check was `gaps.py` + `gapleft.py`. It skipped the pieces where the disassembler stopped
  on data, and that hid 4 jump tables. `tools/coverage.py` replaces it.
- **Old dead-code list.** The first dead-code.tsv had 842 functions (182 KB): 552 / 152 KB in the game code below
  0x6E0000 and 290 / 30 KB in the libraries. It came from `_cpr/claude-re/full/tools/dead_closure.py` (2026-11-03), from the
  call graph of Ghidra. A function counted as dead when no absolute pointer to it existed anywhere in the file and every
  call to it came from other dead code. A call site outside a known function kept its target alive, so that list erred on
  the safe side. `tools/deadcode.py` replaces it.
- **Missing code blocks.** The five code blocks 0x41F270, 0x50AAA0, 0x50CB30, 0x5A7140 and 0x6CA170 had no function entry
  in the database at first. They have rows now.
