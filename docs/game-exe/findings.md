# Findings log of the full game.exe reverse (chronological working notes)

This page is a historical log. It records, day by day, how the reverse of game.exe went: the first class layouts and the
naming work. Read it as history, not as the current text.

- The subsystem pages (for example [ui-framework.md](ui-framework.md), [world-server.md](world-server.md),
  [spells.md](spells.md)) are the current text. Where they differ from this log, they are right.
- A name in this log may be older than the name in [functions.tsv](functions.tsv). The name in functions.tsv wins.
- The log names private work files and tools: `_cpr/claude-re/...`, `full/...`, `tools/*.py` of the work folder (such as
  `rootslots.py`, `trivcls.py`, `layouts.py`; not the published [tools/](tools/) folder), `dec2/` (the exported decompile), `gh.sh` (the Ghidra driver) and `rizin` (a
  disassembler). They are not published. The names stay because they are part of the history. Two of these files are
  published under other names: `full/layouts.tsv` is [layouts.tsv](layouts.tsv), and `full/notes-net.md` is
  [net-notes.md](net-notes.md).

This page is the copy of the log part of `_cpr/claude-re/full/PROGRESS.md` (the Log part and the later sections), made
on 2026-10-18. Offsets are `this+off`: the offset of a field from the start of the object. Many names in functions.tsv
come from these notes. Treat each detail as what was found at the time of writing. The terms vtable, slot, ctor
(constructor), dtor (destructor) and the confidence tags are explained in [STYLE.md](STYLE.md#glossary). "vt" means
vtable, and "todo" counts the functions not yet read.

## Log

- 2026-10-16: The tools and tables were made. Nothing was read yet. There were 99 seed names, taken from the docs
  (`names_seed.tsv`).
- 2026-10-17: Setup of Ghidra and the first sync.
  - Ghidra 12.1.4 was installed: `tools/ghidra`, `tools/venv` with PyGhidra, and the driver `tools/gh.sh`.
  - game.exe was imported. It is verified as the Russian build (`ReleaseRussian\Game.pdb`). It was analysed with
    "Decompiler Parameter ID" (3 min + 2 min).
  - The rizin function set was merged in. `gh.sh define` created 2424 slot targets and rizin functions.
  - 893 names and 85 vtables were pushed into Ghidra.
  - `dec2/` was exported: 13719 functions, 606k lines, in 30 s. `ghidra_funcs.json` was written.
  - functions.tsv was synced. It gained 1162 functions that only Ghidra had found.
  - The seed name "ConsolePrint" for 0x406B70 was wrong. The function is STLport's `__node_alloc::_S_chunk_alloc`. The
    name was fixed in `names_seed.tsv` and functions.tsv, and [stlport.md](stlport.md) was written.
  - Still nothing was read for the phases 1-3.
- 2026-10-17 (phase 3): Units, movement and AI.
  - These modules were read (about 1450 functions named): 0x520000 (unit stats), 0x545000 (CUnitServer), 0x557000
    (STLport helpers), 0x52E000 (CUnit) and 0x533000 (CUnitClientSpecific).
  - These modules were read next (about 2000 functions named in total): 0x5C6000 (Mover), 0x5C8000 (StimulusMap
    perception), 0x5D3000 (motivations / brain, console, Bink) and 0x5AD000 (CAIMap: grids, collision map, path
    finders, nav grid).
  - NEXT: net (0x433000, 0x474000, 0x47E000, 0x414000-0x42D000, 0x664000), then the world.
- 2026-10-17 (later): Phase 1a (the class slot tables) started.
  - The slot tables of the root class, CObject3D, CMapObject and CUnit were made, and [hierarchy.md](hierarchy.md) was
    written.
  - CBaseManager: the factories RegisterInstant / CreateByKind are the kinds table.
  - CUnitServer was read: Update, TakeHit, the orders at +0x190/+0x1b4, and the stats at +0x1e0.
  - `rootslots.py` named 343 dtor / Init / Done / Read / Write / GetTypeId slots in bulk.
  - The slots of CUnitClientSpecific, CWorld, CWorldClient and CWorldServer were read. About 650 functions were named at
    this point.
  - Then the players, the specific objects, CFigure, the items, the effects and the managers' factories were done
    (about 820 functions named). The map-object subclass overrides, listed as NEXT, were done too.
  - Phase 1(b) started. `full/tools/unnamed.py` lists the vtables without a name. The big family is the UI framework
    (0x740000-0x742FFF). It has primary vtables of 25, 26, 27, 42 or 55 slots, each with a 13-slot interface. The screens
    were named from their strings: MainMenu, campinfo, saveload, globalmap, battle00, infoitem.
  - NEXT: the UI base slot tables (0x740F60 widget with 25 slots, 0x741008 window with 42, 0x74091C screen with 55).
    Then the other vtables without a name: net (0x73BB70..), animation (0x73D8A0/0x73D93C), and 0x73F7F8 (42 slots, 3D).
    Then phase 2 (modules).
- 2026-10-17 (net, phase 3): The network modules were read. Every module has todo 0.
  - 0x433000: the NetConnection, NetPeer and NetMessage classes.
  - 0x474000: MFC CArray/CMap, IStream / CMemStream / CFileStream, the MsgStream family, CTcpNetDriver, Huffman.
  - 0x47E000: the delta codec.
  - 0x42D000: ChunkFile.
  - 0x42E000: GameBuffer, OBB, LZ, the BigNum/RIPEMD key hash.
  - 0x411000, 0x414000 and 0x41A000: LobbyServer / LobbyClient and the lobby message classes.
  - 0x664000: CPlayer / CPlayerClient / CPlayerServer (the in-game opcodes), CMappedResource.
  - 0x65F000: CParty / HeroRecord / PartyStore.
  - The class layouts went to `full/notes-net.md`, now [net-notes.md](net-notes.md) (planned as a write-up for
    docs/game-exe/net.md later). About 3640 functions were named, 5680 were still todo.
  - NEXT: the world: 0x55E000 CWorld, 0x58A000 CWorldServer, 0x595000 LoadMap / NewZone, 0x565000 map loading, 0x6C3000
    CTerrain. Then objects / figures (0x50E000, 0x51A000, 0x529000, 0x59F000, 0x50A000, 0x447000), script (0x499000,
    0x4BB000), data, items / spells / effects, app, renderer / UI / sound.
- 2026-10-17 (world): The world modules were read. Every module has todo 0.
  - 0x55E000 (CWorld / CWorldClient): object lists, grids, CBridgeManager, sky, day-light tables, CWeather.
  - 0x58A000 (CWorldServer): CreateObjectFromDesc, ReplicateToPlayer, weather / time, spells, hero spawning,
    mercenaries, loot, XP.
  - 0x595000: LoadZone / NewZone / LoadSave / WriteSave and container instantiations.
  - CPlayer +0x70 IS a CParty. Its fields: hero records +0xa0, items +0xb0, money +0xc0, variables +0xc4, map +0xd8.
  - The HeroRecord arrays: +0x730 inventory, +0x740 weapons, +0x750 armor, +0x760 quick slots.
  - NEXT: 0x565000 (map loading .mp / .mpr, sky, lights), 0x6C3000 (CTerrain). Then objects / figures (0x50E000,
    0x51A000, 0x529000, 0x59F000, 0x50A000, 0x447000), script, data, items / spells / effects, app, renderer / UI /
    sound.

## 2026-10-17 (later) — map loading + CTerrain

- 0x565000 done (298 functions). It holds:
  - CWorldClient::LoadZone / Render / RenderObjects / ClassifyCellObjects / RenderShadowVolume / UpdateDayLight.
  - Picking (`ScreenRects_*`).
  - The terrain prints (prints.db): 3 lists at +0x1b8/+0x1bc/+0x1c0.
  - The zone exit effects, CreateHeroUnits, PrebuildUnitSkinsAndModels and WorldScript_Execute.
- 0x6C3000 done (77 functions): the CTerrain layout.

  | offset | field |
  |---|---|
  | +0x94 | flags: 1 waves, 2 animated tiles, 4 edge fade, 8 ambient, 0x10 sun shadows |
  | +0xd8 | textures |
  | +0xe8 | materials: the count, plus 2 lightmap pages "L00/L01" |
  | +0xf8 | stem |
  | +0x104/+0x108 | sectors |
  | +0x114 | max height |
  | +0x11c | texture count |
  | +0x12c | materials (0x38 bytes each) |
  | +0x13c | tile types |
  | +0x15c | reader |
  | +0x1c8/+0x1d8 | UV tables |
  | +0x1f8 | sector grid |
  | +0x1fc | sector CList (LRU, 0xf0 frames) |
  | +0x224 | ambient colour |
  | +0x234.. | sun slopes |
  | +0x258 | sun light |
  | +0x25c | light hash |
  | +0x274 | wind |
  | +0x290 | wave table |
  | +0xaa4.. | visible rows/cols |
  | +0xac8 | ambient sounds |
  | +0xae0 | ambient world name |
  | +0xaec | material height deltas |

  A terrain sector is 0x394 bytes:

  | offset | field |
  |---|---|
  | +4 | flags: 1 loaded, 2 geometry, 4 lit |
  | +8/+0xc | coords |
  | +0x10 | has a water layer |
  | +0x160 | material list |
  | +0x180 | vertices (0xc bytes each, 0x441 per layer) |
  | +0x194 | vertex records (0x54 bytes each: +0x11 colour, +0x15 specular/fade, +0x25 material, +0x2b normal, +0x37 sun colour, +0x50 light links) |
  | +0x1a4 | tile textures |
  | +0x1b4 | rotations |
  | +0x1e8 | vertex->tile links |
  | +0x2cc.. | 4 LOD strip groups |
  | +0x364 | animated tiles |
  | +0x374 | material histogram |
  | +0x384 | last-use frame |
  | +0x388 | relight countdown |
  | +0x38c | modified |

- NEXT: the sector class module. It may be 0x6BE000 (check modules.tsv): 0x6BF5F0 ctor, 0x6C13A0 load .sec, 0x6C1C00 mesh
  build, 0x6BFF40 draw. Then 0x6CC000 (prints + bitmaps), objects / figures (0x50E000, 0x51A000, 0x529000, 0x59F000,
  0x50A000, 0x447000), script, data, items / spells / effects, app, renderer / UI / sound.
- The terrain sector functions (0x6BD000–0x6C3000, 35 functions) were named: TerrainSector_ctor / Load / BuildMesh /
  CullFrustum / TransformVertices / Draw / dtor, and STL pool helpers.
  - Load reads the .sec format: the magic 0xCF4BF774, a flags byte, packed 8-byte vertices, and tile words
    (rotation<<14 | texture).
  - Draw draws the LOD 0/1/2 strips, the seams, and does the clipping.
  - The first part of the 0x6B4000 module (sound) was still pending.
- 0x50E000 done (125 functions).
  - CMapObject: the net state, and the buffs (+0x198, records of 0x14 bytes).
  - CMapObjectClientSpecific: buff effects (+0x28), sounds (+0x3c), light (+0x50).
  - The CObject3D layout: +0x94 render specific, +0x98 animation system, +0xa0 .adb database (entries of 0x58 bytes
    from +0x2c, flags at +0x14), +0xa4 model name, +0xac effect CList, +0xc4 scale, +0xd0/+0xe0 parts, +0xf0 figure
    (part bounds map at +0x14), +0x110 part names, +0x124 flags, +0x128 centre, +0x134 radius, +0x138 min, +0x144 max,
    +0x160 part records (0x38 bytes each). (The 0x50A000 entry below shows that +0xc4 is not the scale.)
  - The hashes of the unit prototypes: Units_FindProtoByName / Units_FindHeroRecordByName / Units_FindDbEntryByName
    (g_0x7AF358 with entries of 0x120 bytes, g_0x7AF398 with entries of 0x168 bytes).
- NEXT: 0x51A000 (CObject3DClientSpecific / CObject3DServer), 0x529000 (CTree..CTorchObject), 0x50A000
  (CAnimationSystem), 0x59F000 (CFigure / CFigureManager), 0x447000, 0x453000. Then script, data, items / spells /
  effects, app, renderer / UI / sound.
- 0x51A000 done (60 functions): the CObject3DClientSpecific texture sets, materials, skins and wounds, and perks.pdb.
  NEXT 0x529000.
- 0x529000 done (56 functions): the map object classes, magic traps, levers, torches, and the record serializers of
  units.udb (UnitProto 0x120 bytes, UnitDbEntry 0x168, HeroRecord 0x60). NEXT 0x50A000 (animation), 0x59F000 (CFigure).
- 0x50A000 done (52 functions): the animation system.
  - KEY FINDING: CObject3D +0xc4..+0xcc is NOT the scale. These are the 3 morph parameters (the body build). They go to
    CAnimationSystem2::SetMorphParams and to the figure manager vt[6].
  - CObject3D +0xf4..+0xfc is the model offset. Unit_ApplyPrototype sets it to (0, -udb +0x104, 0).
  - The .adb entry: +0x14 flags (looping when flags & 0xc0000000 == 0x80000000), +0x20 duration, +0x20/+0x24/+0x28
    model lerp.
  - NEXT 0x59F000 (CFigure / CFigureManager): 0x5AA5F0 model record, 0x5ACA60 track load, 0x5ACB80 node build,
    0x5ACCF0 animation setup, 0x5AC010 / 0x5AC2B0 part creation.
- 0x59F000 done (48 functions): CFigure / CFigureClientSpecific / CFigureManager (see modules.tsv). NEXT 0x447000 (3ds
  import), 0x453000 (CFigure base / CFakeFigure), 0x501000 (I3DFigure renderer), then script (0x499000, 0x4BB000).
- 0x447000 + 0x453000 done (121 functions): the 3ds importer / exporter toolchain. CFakeFigure is the 3ds mesh record
  (0x18c bytes). The old CAnimationNode is 0x128 bytes (via 0x506710). NEXT 0x501000 (the I3DFigure renderer
  and the old animation nodes 0x505410..0x508D30), then the script modules.

## 2026-10-17 module 0x501000-0x50A000 (I3DFigureImpl + old animation) — 79 named

- The vtable 0x73D93C was renamed I3DFigureImpl. It implements the 3D scene interface. (CI3DFigure at 0x5AACC0 is the UI
  widget, a different class.) Its slots: 0 SetFogColor, 3 Done, 4 BeginFrame, 5 EndFrame, 8 Clear, 10
  SetAlphaBlendModes, 11 SetTexture, 12 DrawIndexedTriangles, 13/14 DrawFigureLit/DrawFigure, 16 DrawTexturedPolyline,
  17 DrawParticleQuads, 18 DrawArrow3D, 19 DrawRect2D, 20 DrawPolyline2D, 21 DrawSprite, 22 SetGamma, 24
  RestoreSurfaces, 25 SetupCamera.
- AnimNodeOld is 0x128 bytes. Its fields: +0 system, +4 name, +8 parent name, +0x1c parent, +0x20 children, +0x30 bound
  CFigure, +0x34 frame, +0x38 fraction (double), +0x40 frame count, +0x44 rotation keys (0x28 bytes each), +0x58
  position keys (0x20 each), +0x84 morph frames (0x18 each), +0x9c/+0xac local rot/pos, +0xb8/+0xc8 world rot/pos,
  +0xd4 morph vertices, +0x100 base vertices, +0x110 pivot (the FIG bounds times the morph params u,v,w at +0x11c).
- CAnimationSystemOld is 0x50 bytes: +4 node list, +0x14 root, +0x18 time, +0x3c queue, +0x4c countdown.

NEXT, the script modules: 0x499000 (the `GS*` API), then 0x4BB000 (the WorldScript compiler), then data,
items/spells/effects, app, renderer/UI/sound.

## 2026-10-18 module 0x499000-0x4B7000 (script runtime) — 420 named (7 batches)

- SSC means a compiled script.
  - SSCScript: +0 script (commands of 0x94 bytes each), +4 pc, +8 counter, +0x14 SSCVars.
  - SSCScript::Run 0x4B6760 is the switch over the GS statements. It has 200 cases (ids 2..0xe8).
  - SSCCmd: +0 function id, +8 number slots, +0x1c string slots, +0x30 object slots, +0x44 group slots, +0x54/+0x68
    bindings (records of 0xc bytes: type, dst, src), +0x80 nested commands.
  - EvalFloat 0x4B41E0 handles the ids 0x45..0xe6.
  - EvalObject 0x4B56C0 handles 0x4e GetObject, 0x85 GetObjectByName, 0xb4, 0xe4 GetLeader.
  - EvalGroup 0x4B5B00 handles 0x59 union, 0x5a diff, 0x5b intersect, 0x5d, 0x5e, 0x62, 0xa5.
- SSCVars holds four tables, each with a names table:
  - numbers: CArray at +0 (data at +4), names at +0x14;
  - strings at +0x28, names at +0x3c;
  - object refs at +0x50, names at +0x64;
  - groups at +0x78 (records of 0x14 bytes, each a CArray of refs), names at +0x8c.
- DONE 2026-10-18 ([gs-functions.md](gs-functions.md)): the GS function ids (the switch cases) were mapped to names,
  from the function table and the um-multitool node view.
- CGSPlayer (vt 0x73D0C4, 0x28c bytes):
  - +8 player index 1..5, +0xc/+0xd flags, +0x10 floats, +0x3c and +0xac CParty.
  - +0x11c / +0x1d4 ShopStock (once called "GSPlayerLayer"). It holds the allowed units / items / spells / perks per
    player bit. Its +0 is the shop CParty.
- PartyList (ObjPartyRecord +0x24, once called "PartyStore") is a vector of NamedParty. A NamedParty is 0x7c bytes: vt
  0x73C360, CParty at +8, variables hash at +0x5c, +0x70 CString, +0x78 name.
- The `Archive_*` helpers (0x4092B0..0x40A5A0) were named from their usage.
- Also in this range:
  - the ISAAC random number generator (Isaac_Init/Generate), seeded from random files on `C:\`
  - a 3DS chunk reader (`Chunk3ds_*`: trimesh, materials, keyframer)
  - the OctaveNoise / FlameNoise textures, PointSet_ClusterCentroids
  - the STLport instantiations Deque16 / HashTable / StrHashTable

NEXT 0x4BB000 (the WorldScript compiler, 310 todo), then data, items/spells/effects, app, renderer/UI/sound.

## 2026-10-18 module 0x4BB000-0x4D6000 (WorldScript compiler + GSWorld) — 310 named (5 batches)

- GSWorld (g_0x7C27D4, vt 0x73D394):

  | offset | field |
  |---|---|
  | +4 | lights CArray (records of 0x20 bytes: obj, id, time, moving, steps, velocity) |
  | +0x14 | effects CList (nodes of 0x24 bytes) |
  | +0x30 | named effects CList (nodes of 0x3c bytes: obj, id, name, pos, respawn timers) |
  | +0x4c | pair list (0x4d objects) |
  | +0x68/+0x6c | auto ids |
  | +0x70 | program list (positive ids; the next id is at +0x7c) |
  | +0x8c | declarations CArray (SSCScriptDecl, 0xc0 bytes each) |
  | +0xa0 | global SSCVars |
  | +0x140 | declaration CList |
  | +0x15c | CList of the running SSCScript |
  | +0x178 | generated program list (negative ids = WorldScript) |
  | +0x194 | records |
  | +0x1a8 | running flag |
  | +0x1ac | module id |
  | +0x1b0 | temp group pool |
  | +0x1cc | temp ref list |
  | +0x1e8 | nesting |
  | +0x1ec / +0x1f0 / +0x1f4 | error text / line / code |

- SSCScriptDecl (0xc0 bytes): +0 kill flag, +4 name, +8 signature (the letters "gosf"), +0xc if-then pairs (condition
  program, body program), +0x20 params as SSCVars tables.
- SSCProgram is {a CArray of SSCCmd (0x94 bytes each), id at +0x14}.
- SSCScript (0xb4 bytes) is {program, pc, counter, -1, decl, SSCVars at +0x14}.
- The compiler is the GSWorld itself. The chain is Compiler_CompileText -> Tokenize -> ParseIfThenPairs / ParseCommands
  / ParseConditions / ParseCommand.
  - The parser uses the function table g_0x78BCA0. Its records are {name, id, signature}. The signature is 'F'/'S'/'O'/'G'
    plus the parameter letters.
  - GSLexer_ClassifyToken classifies the tokens.
  - The `Decompiler_*` functions rebuild the source (GSWorld::Decompile).
- DONE 2026-10-18 ([gs-functions.md](gs-functions.md), [data/script-function-table.tsv](data/script-function-table.tsv)):
  the function table g_0x78BCA0 (names <-> ids) was dumped. It decodes the switch cases of SSCScript::Run / EvalFloat /
  EvalObject / EvalGroup.

NEXT the data modules, then items/spells/effects, app, renderer/UI/sound.
- 0x53A000 done (117 functions, 2026-10-18).
  - UnitsDb is 0x80 bytes. It holds four record vectors, each followed by a name map:

    | offset | field |
    |---|---|
    | +0 | vector<UnitProto 0x120> |
    | +0xc | name map |
    | +0x20 | vector<HeroRecord 0x60> |
    | +0x2c | name map |
    | +0x40 | vector<UnitDbEntry 0x168> |
    | +0x4c | name map |
    | +0x60 | `vector<Record44>` |
    | +0x6c | name map |

    A name map is {+0 bytes, +4 buckets vector, +0x10 count}. Its nodes are 0x18 bytes: {next, string, value}.
  - UnitsDb::Load reads units.udb through a CMappedResource into a CMemStream and a tagged archive. The tags are 1
    Record44, 2 UnitDbEntry, 3 UnitProto, 4 HeroRecord. Then it resolves two links:
    - UnitProto +8 = the UnitDbEntry index (found by the name at +4);
    - UnitDbEntry `+0x8c+k*0x10` (k<6) = a Record44 index (found by the name at `+0x88+k*0x10`).
  - UnitsDb::CountSoundVariants(dir) counts the files `dir/*.wav` per sound name (names at +0x138, counts at +0x144).
  - Archive_ctor (0x53A7B0): two CMemStream-like objects at +0/+0x28, tag CList +0x50, tag-name hash +0x5c, list +0x70,
    +0x58 loading flag.
  - The rest: the STLport vector/hash_map instantiations for the four record types (CopyCtor / operator= / dtor /
    CopyRange / UninitCopy / InsertN / InsertRealloc / Resize / Serialize), vectorCString_Destroy (250 callers) and
    vectorInt_Assign.
- 0x6AE000 done (65 functions, 2026-10-18).
  - QuestsDb is 0x40 bytes: +0 vector<Quest 0x38>, +0xc name map, +0x20 vector<Briefing 0x6c>, +0x2c name map.
  - Quest (0x38 bytes): +0 std::string name, +0xc exp, +0x10 money, +0x14 zone index, +0x18 order, +0x1c, +0x20
    `vector<float>` quest places, +0x2c std::string.
  - Briefing (0x6c bytes): +0 name, +0xc exp, +0x10 money, +0x14 give_items, +0x20 remove_items, +0x2c give_quests,
    +0x38 complete_quests, +0x44 available_zones, +0x50 complete_zones, +0x5c string, +0x68 int.
  - QuestsDb::Load reads quests.qdb (tag 1 quests, tag 2 briefings) from database(s).res.
  - QuestsDb_ParseIni builds a QuestsDb from an ini file ([quest], [briefing_receive/reject/complete]).
  - TODO: Quest::SerializeFields 0x6AD7D0 and Briefing::SerializeFields 0x6AD900 are in the 0x69F000 items module.
- 0x463000 + 0x466000 done (63 functions, 2026-10-18).
  - LeversDb is 0x20 bytes: a vector<LeverRecord 0x2c> and a name map. LeverRecord: +0 name, +4 16 bytes,
    +0x14/+0x18/+0x1c ints, +0x20/+0x24/+0x28 CStrings.
  - LeversDb::Load reads Levers.ldb (tag 1). Archive_dtor is 0x4645A0.
  - CLightning (0x514 bytes):

    | offset | field |
    |---|---|
    | +0x1c/+0x20 | textures (SmtgLight/Lightning or DemonLight/DemonLightning) |
    | +0x28 / +0x34 / +0x38 / +0x44 | centre / radius / min / max |
    | +0x5c | main LightningSegment |
    | +0x104 | 6 branch segments |
    | +0x4f4 | 6 branch fractions |
    | +0x50c | type |
    | +0x510 | amplitude |

  - LightningSegment (0xa8 bytes): +0 origin, +0xc side, +0x18 up, +0x24 dir, +0x30 & +0x60 seed triples, +0x90 time,
    +0x94 CArray16 points, +0xa4 width.
  - Noise: Lightning_LoadNoiseTables reads gfx.res\lightning.dat into g_0x79CE78 (32 x 400 floats).
    LightningNoise_BuildTable generates the same kind of table (harmonic bands).
  - Render draws each segment with DrawTexturedPolyline, then the RenderGlow particle quads (4x4 atlas, 15 frames).
- 0x674000 done (29 functions, 2026-10-18).
  - CResourceBase (vt 0x743320/0x743324): +8 bucket count, +0x14 entry table, +0x18 name data, +0x1c/+0x20
    acceleration table, +0x24 archive HMMIO, +0x28 current entry offset, +0x2c size, +0x30 loose-file HMMIO. An entry
    of the table is 0x16 bytes: next, size, offset, name length at +0x10, name offset at +0x12. OpenFile prefers a
    loose file on disk.
  - CMappedFile: {+0 file, +4 mapping, +8 view, +0xc size}.
  - CEffect (vt 0x73BA38): +0x1c position, +0x98 velocity (flag at +0xa4), +0xa8 DeltaCodec (4 CMemStreams), +0x148
    last tick.
  - CEffectSound (0x264 bytes): +0x25c sound handle.
  - The vtable 0x743338 is CObjectManager (records of 0x10 bytes at +0xb0).
- 0x69F000 done (154 functions, 2026-10-18).
  - ItemsDb is 0xc0 bytes (global g_0x7C86D8). It holds six record vectors. Each is followed by a name map (at
    +0xc/+0x2c/+0x4c/+0x6c/+0x8c/+0xac):

    | offset | vector |
    |---|---|
    | +0 | vector<ItemMaterial 0x50> |
    | +0x20 | vector<WeaponProto 0xb4> |
    | +0x40 | vector<ArmorProto 200> |
    | +0x60 | vector<QuickProto 0x8c> |
    | +0x80 | vector<QuestProto 0x7c> |
    | +0xa0 | vector<LootProto 0x78> |

  - ItemMaterial (0x50 bytes): +0 name, +4/+8 CStrings, +0xc..+0x28 ints (+0x14 weight factor, +0x28 price factor),
    +0x2c 7 dwords.
  - ItemProtoBase (0x6c bytes, vt 0x744060): +4 name, +8 CString, +0xc type, +0x10 model CString, +0x14..+0x1c, +0x20
    CStringArray, +0x34..+0x4c stats (+0x38 weight, +0x40 durability, +0x48), +0x50 CStringArray, +0x64, +0x68 byte.
    The type values:
    - weapon: 0 sw, 1 ax, 2 dg, 3 sp, 4 hm, 5 bw, 6 cb;
    - armor: 0 hl, 1 pl, 2 lg, 3 sh, 4 pt, 5 bt, 6 gl.
  - WeaponProto (vt 0x744068): +0x6c, +0x70 8 bytes, +0x78 3 bytes, +0x7b 8 bytes, +0x84/+0x88, +0x8c, +0x90/+0x94
    price, +0x98 7 dwords.
  - ArmorProto (vt 0x744064): +0x6c 9 dwords, +0x90 9 dwords, +0xb4 byte, +0xbc 3 bytes, +0xbf 8 bytes.
  - QuickProto (vt 0x74405C): +0x6c kind (8 = spell container; the spell name is then at +0x7c), +0x70, +0x7c CString,
    +0x80 3 bytes, +0x83 8 bytes.
  - QuestProto (vt 0x744058): +0x6c, +0x70 `vector<CString>`.
  - LootProto (vt 0x744054): +0x6c kind, +0x70, +0x74.
  - The item type ids (proto vt slot 0x30):

    | id | item | class | kind | size |
    |---|---|---|---|---|
    | 0x11 | weapon | CItemWeapon | 0x3004 | 0x5c |
    | 0x12 | armor | CItemArmor | 0x3005 | 0x8c |
    | 0x13 | quick | CItemQuick | 0x3006 | 0x50 |
    | 0x14 | quest | CItemQuest | 0x3009 | 0x50 |
    | 0x15 | loot | CItemLoot | 0x3007 | 0x58 |
    | 0x16 | spell container | CItemSpell | 0x3008 | 0x50 |

    CItemLoot: +0x4c kind, +0x50 ref table (0 weapon, 1 armor, 2 quick, 3 spell, 4 perk), +0x54 index.
  - CItem: +0x18 id (= proto index << 16 | material index), +0x1c proto ref, +0x20..+0x3c stats (-1 by default),
    +0x38 weight, +0x44 sub-item (spell), +0x48 count.
  - Item names have the form "proto.material[count]" (CItemManager::CreateItemByName). Model names have the form
    "%s_%.2d.%s.%d" (Weapon_/Armor_FormatModelName). Attach bones are names such as "rh3.sword".
  - The spell table is g_0x7C8510 (records of 0x84 bytes, map g_0x7C851C). The perk table is g_0x7C8530 (records of
    0x24 bytes, map g_0x7C853C).
- 0x683000 done (115 functions, 2026-10-18).
  - SpellsDb is 0x64 bytes (global g_0x7C8510): +0 vector<SpellProto 0x84>, +0xc name map, +0x20 vector<PerkProto
    0x24>, +0x2c name map, +0x40/+0x4c/+0x58 three vector<0x34 record>. The file spells.sdb has the tags 1..5.
  - SpellProto (0x84 bytes): +0 name, +4/+8 CStrings, +0xc, +0x18 mana, +0x1c, +0x20, +0x24 range, +0x28 area, +0x2c,
    +0x30 kind ('u'/'t'), +0x34 duration, +0x38, +0x3c, +0x44, +0x48/+0x54 dword vectors, +0x60..+0x74, +0x78 5 bytes
    (the allowed rune kinds r/t/a/e/d), +0x80.
  - PerkProto (0x24 bytes): +0 name, +4 2-char code, +8, +0xc, +0x10, +0x14 value, +0x18, +0x1c CString, +0x20.
  - The 0x34 record: {string, 2 string lists, string, int}.
  - The perk (rune) table is g_0x7C8530.
  - CSpell (0x5c bytes, vt 0x743A94): +0x18 id (= proto << 16 | variant), +0x1c proto index, +0x20..+0x50 stats (+0x28
    area, +0x34 range, +0x38 duration, +0x3c flags including the target race bits, +0x40 mana, +0x44 perk count), +0x54
    8 perk indices.
  - CSpellContainer (0x90 bytes, vt 0x743AC8): +0x1c proto, +0x20 rune CList, +0x24 index string, +0x30 embedded
    CSpell. CSpellContainer::Finalize applies the runes by their code: a area, d duration, e, f? target flags, ic/it, m
    mana, r range, t.
  - CSpellManager (vt_CSpellManager, base CObjectManager vt 0x743338): the registry at +0xbc is hash(id hi) -> hash(id
    lo) -> CSpell. It has CreateSpellByName("spell{perk;perk}"), CreateSpellWithPerks and CreateSpellById.
  - SpellCaster_ApplyArea / ApplyBeam call the unit vt slot 0x7c with SpellEffect_FillParams.
- 0x676000 done (91 functions, 2026-10-18).
  - The CEffect slots: 18 ResetState, 20 GetPos, 21 ReadDelta(arg, bitstream), 22 WriteDelta(section), 23
    Activate(arg) (arg 0 = the first creation), 24 Reactivate.
  - The effect kinds: 0x31 CLight, 0x48 CEffectSound, 0x4a CEffectParticle, 0x4b CEffectPointLight, 0x4d
    CEffectLightning, 0x4e CEffectArrow, 0x5a CEffectWall, 0x63 CEffectSoundSeq.
  - The vtable 0x743754 is the CEffectArrow base (projectile). The vtable 0x7434AC is an intermediate CEffect base.
  - CEffectParticle: +0x158 particle type (0x20xx), +0x15c scale, +0x160/+0x164 params, +0x168 attach unit, +0x178
    particle system (manager g_0x7AF754).
  - CEffectPointLight: +0x14c colour, +0x158 radius (negative = dark), +0x15c CLight, +0x160 flags.
  - CEffectLightning: +0x14c from, +0x158 to, +0x164 width, +0x168 CLightning, +0x16c/+0x170 unit ids, +0x174 demon.
  - CEffectArrow (0x6c0 bytes): the sub-effects particle +0x158, light +0x2d8 and sound +0x43c; +0x150 target id,
    +0x6a0 model name, +0x6bc caster id.
  - CSpellEffect (vt 0x74399C, 0xa8 bytes): +8 world, +0x10 pos, +0x1c/+0x20 refs, +0x24 dir, +0x30 phase, +0x34
    embedded CSpell (+0x4c type id, +0x58 range, +0x5c area radius), +0x90/+0x94/+0x98 effect objects. Update calls
    OnStart, OnHit or OnEnd by the phase.
  - The spell type ids: 0 Firearrow, 1 Lightning, 2 Acidray, 3 Fireball, 4 InvokeLight, 5 Acidcolumn, 6 Firewall, 7
    Lightwall, 8 Poison, 0x12 Firework, 0x14 Clairvoyence, 0x15 Possession, 0x17 VisionFog, 0x18 Healing, 0x1b Link,
    0x1c Teleport, 0x24 Charm, 0x28/0x29 variants of 0/1.
- 0x484000 done (68 functions, 2026-10-18).
  - CParticle (vt 0x73CFD0, about 0x1f0 bytes):

    | offset | field |
    |---|---|
    | +8 | flags: 1 active, 4, 8 finished, 0x10 use the carrier offset |
    | +0x10 | type 0x20xx |
    | +0x14 | manager |
    | +0x1c | pos |
    | +0x34 | quaternion |
    | +0x94 | carrier CObject3D |
    | +0x98 | world pos |
    | +0xa4 | offset |
    | +0xd0 | count |
    | +0xdc/+0xe0 | counts |
    | +0xe4 | interval |
    | +0xec | life |
    | +0xf0..+0x104 | spread |
    | +0x10c | size |
    | +0x118/+0x11c | (no meaning noted) |
    | +0x130 | direction |
    | +0x13c | attach mode: 0 attach point, 1.. the body00/01/02 parts |
    | +0x154 / +0x158 / +0x15c / +0x160 | record array (0x38 each) / count / cap / grow |
    | +0x164..+0x178 | bounds |
    | +0x17c | texture name |
    | +0x1b8..+0x1c8 | CList of the live particles |
    | +0x1e0 | emit callback |
    | +0x1ec | ref |

  - A particle record is 0x64 bytes (25 floats): +0 pos, +0xc size, +0x10 prev pos, +0x1c prev size, +0x20 velocity,
    +0x2c, +0x38 velocity2, +0x44 variant, +0x4c counter, +0x50 life, +0x54 phase, +0x58 colour, +0x5c prev colour.
  - CParticleManager: pool CList +0xb4 (AllocParticle / ReleaseParticle), id HashSet +0xcc, +0xe0 max id, +0xe4
    weather enabled. SortByDepth -> CParticle::Render (DrawParticleQuads).
  - Each particle type has its own `ParticleEmit_*` / `ParticleStep_*` / `ParticleTick_*` callbacks (Healing, Modifier, Link,
    Weather, Rain, Explosion ...).
- 0x469000 done (75 functions, 2026-10-18). The module is the hierarchy of the .mob object descriptors (ChunkFile).
  - CDescBase (vt 0x73C5C4): +0x18 id, +0x1c spawned object, +0x20 pos, +0x2c quaternion, +0x3c name, +0x40 comment,
    +0x44, +0x48 kind. Its subclasses:

    | class | vt | kind | fields | chunks |
    |---|---|---|---|---|
    | CObjectDesc | 0x73C5F0 | 1 | +0x4c model, +0x50, +0x54/+0x58 strings, +0x5c, +0x60 scale, +0x6c..+0x6e bytes, +0x70/+0x74, +0x78 part names | 0xB002..0xB016 |
    | CTorchDesc | 0x73C620 | 6 | +0x8c intensity, +0x90 offset, +0x9c sound | 0xBBBF |
    | CLeverDesc | 0x73C650 | 7 | | 0xBBAB/0xBBAC |
    | CTrapDesc | 0x73C6B0 | 8 | | 0xBBAC |
    | CUnitDesc | 0x73C6E0 | 5 | +0x90 5 x 0x4c unit-logic records, +0x20c, +0x210 0xac bytes, +0x2bc.. 5 string lists | 0xBBBB |

    A unit-logic record holds records of 0x20 bytes and 0x14 guard points (chunks 0xBBBC/0xBBBD/0xBBBE).
  - CEffectDesc is the base of the effect descriptors (0x73C728). Its MoveBy clamps the position to the terrain. Its
    subclasses: CParticleDesc (0x73C758, kind 4, chunks 0xDDxx), CLightDesc (0x73C788, kind 2, 0xAAxx), CSoundDesc
    (0x73C7B8, kind 3, 0xCCxx).
  - Spawn (slot 7) creates the runtime object through CWorldServer::CreateObjectFromDesc. The effect descriptors use the
    spawn names "light/efcu0", "sound/efcu2", "particles/efcu3".
  - Also in this module: Diplomacy_ctor (a 32x32 matrix and "Player-%i") and Scene3ds_BuildFigures (a 10 KB converter
    from 3DS to CFigure).
- 0x4DB000 done (64 functions, 2026-10-18).
  - BufferedFile (vt 0x73F8A4/0x73F8C8): +4 window base, +8 pos, +0xc end, +0x10 valid end, +0x14 window file offset,
    +0x18 flags (1 dirty, 8 error), +0x1c `FILE*`. Slots: 3 Read, 4 Write, 6 Seek, 7/8 raw read/write.
  - The `String_Split*` helpers.
  - CSysInfo (vt 0x73D644): +8 flags (0x20 Win32s, 0x40 Win95, 0x80 Win98, 8 no-MMX..), +0x24 OS name, +0x28 version
    "%d.%d.%d", +0x30 MEMORYSTATUS, +0x50 SYSTEM_INFO, +0x80 build, +0x84 platform. The CPUID result is in g_0x7CAED0.
  - CTextManager (base CBaseManager): +0x1c list of text archives {next, prev, name std::string, `CResourceBase*`},
    +0x20/+0x24 cursor/buffer, +0x28 size.
    - The read chain: OpenText(name) -> SeekSection(key) -> ReadWord / ReadLineValue / ReadUntilHash / ReadLines.
    - GetString(key) reads the "string" table (123 callers).
    - GetItemTextKeys builds the item name and description keys for each item class.
- 0x456000 done (70 functions, 2026-10-18).
  - App_WndProc 0x457D40 / App_HandleInputMessage 0x457970. The UI manager is g_0x7C7D50. The main window is
    g_0x79BC28.
  - App_RenderFrame 0x458010: present, and the "%sshot%.4d.bmp" movie capture.
  - App_LoadMapAndScript 0x456140.
  - AppSettings: ctor 0x458870, defaults 0x458DA0, ReadFromIni 0x459100 / WriteToIni 0x45A380 / ReadFromRegistry
    0x45B210 / WriteToRegistry 0x45C560. The keys:
    - Work path, Resources path, CD-ROM Path, DrawingTarget;
    - VideoResolution / ColorDepthInBits / ZBufferDepthInBits / RefreshRate, FullScreen, Joystick;
    - Audio / AudioSFX / AudioSpeech / AudioStreaming;
    - `Camera*` (Default/Briefing distances, pitch, rotate/scroll/zoom power/speed);
    - shadow / fog / Antialiasing / Brightness / Autosave.
  - Unit logic: UnitLogic is 0x4c bytes. It has a records CArray at +4 (0x20 bytes each), and each record has a CArray
    of 0x14 guard points. Read 0x45D610 / Write 0x45D760.
  - MapInfo_Load 0x45EA20 parses the text sections of the map description into record arrays (0x2c, 0x3c, 0x5c). The
    sections: _allod, brief, _cage, _camera, _deploy, _deployangle, _exit, _figure, _maps, _passtime, _remove,
    _restrict, tornado, _view, _weather, _zone.
  - StringFloatMap (`hash*5`, case-insensitive) 0x460AF0..0x460FE0.
- 0x40C000 done (48 functions, 2026-10-18).
  - CCamera (vt_CCamera; base CObject3D with vt 0x73BA38):

    | offset | field |
    |---|---|
    | +8 | flags: 8 snap to carrier, 0x10 recording .cam, 0x20 fly path, 0x40 bound to an object, 0x200 limits set 2 |
    | +0x1c | pos |
    | +0x34 | orientation quaternion |
    | +0x94 | bound object |
    | +0xa4 | scroll velocity |
    | +0xb4/+0xb8 | rotate input |
    | +0xc0/+0xc4 | pitch input |
    | +0xe0/+0xe4/+0xe8 | target |
    | +0xec | target height offset |
    | +0xf0 | distance |
    | +0xf4 | yaw quaternion |
    | +0x104 | pitch |
    | +0x11c | carrier unit id |
    | `+0x120 + i*0x18` | view presets (distance, quaternion, angle; Load/SaveView) |
    | +0x2d8/+0x2dc | smooth-height cache |
    | +0x2ec | .cam path |
    | +0x2f0 | keyframes (0x24 bytes each: time, pos, quat); count +0x2f4, cur +0x304, offset +0x300 |

  - Update 0x40FB30, UpdateFromTarget 0x40F8B0, AvoidObstacles 0x40E4C0, FlyPath 0x40EFB0.
  - Helpers: CubicBSpline_SetCoeffs/Eval3, Quat_GetUp/Right/ForwardAxis, Terrain_SampleHeightBox, `StlString_*`.
- 0x444000 done (41 functions, 2026-10-18): the DebugText overlay.
  - The key/value table is an std::map<std::string, std::string> (vt 0x73BFA4/0x73BFAC). Its header node is 0x28 bytes.
    The node pool is g_0x79B234. [V t7]
  - The `StringMap_*` functions: SetValue / RemoveByName / Find (0x445620, once called "LowerBound") / LowerBound
    (0x4456E0) / InsertUnique / Erase / Destroy (0x444690, the dtor of the global map). [V t7]
  - The font holder +0x18 is a CFont (vt 0x73BFB4). 0x444B10 / 0x444B30 were once wrongly named StdException.
  - The DebugText object: +0x10 owner UI, +0x14 overlay window (0x38 bytes), +0x18 font (CreateFont "Courier New",
    height 0x5a), +0x1c/+0x2c rect, +0x3c shown, +0x40 last refresh tick. Tick redraws it every 500 ms.
  - Also: the vector helpers of NetServerRecord (0x2c bytes: 16 bytes + a GameBuffer), and CString_ReplaceAll /
    CStringFinder.
- 0x461000 done (26 functions, 2026-10-18).
  - CHoover::CollectUnitLoot 0x461CB0 loots a corpse. It uses the prototype drop names (+0xe8), the money ranges
    +0xd0/+0xd4 (chance +0xc8) and +0xe0/+0xe4 (chance +0xd8). It strips the equipment and the backpack (+0x4a0). The
    flag 0x100000 means looted.
  - CInventory (a CItem subclass, vt_CInventory): ctor/dtor.
  - KeyBindings_Load/Save of config\keyboard.ini: the key table g_0x79BF70[0x200], the action records g_0x7857B8 (0x48
    bytes each), the key names g_0x787070.
  - StringIntMap (`hash*5`, nodes of 0x10 bytes).
- 0x4D7000-0x4E1000, the rest, done (46 functions, 2026-10-18).
  - CSkyObject (vt_CSkyObject): a CFigure-style object with aligned vertex/index arrays (+0x1c0..+0x220). RebuildMesh
    rebuilds the dome. UpdateTransform places it at the camera and spins it.
  - Triangle-vs-frustum clipping: Clip_PolygonStage1..3, static polygon buffers g_0x7AA690..g_0x7AA850.
  - Matrix4_Mul / Quat_ToMatrix4 / MatrixStack_Push.
  - GameBuffer (vt 0x73D624): +4 buffer, +8 cursor, +0xc read end, +0x10 valid end, +0x14, +0x18 flags. Functions:
    Read/Grow/WriteLength/ReadLength/Assign/CopyCtor.
  - CString_Scramble/Unscramble: XOR with a key from a rand-style LCG (0x343FD/0x269EC3).
- 0x4E1000 + 0x455000 done (42 functions, 2026-10-18).
  - CVisibilityFog (vt_CVisibilityFog): the cells are in a hash map at +0x54, bounds +0x30/+0x3c, cell count +0x64.
    RebuildCells builds the cells from a byte grid with the key (y<<16 | x). Render uses static CArrays.
  - CVisFogManager: list +0xb8, texture +0xb0.
  - PlayerRelations: `this` is two mask arrays of 32 dwords, at +0 and +0x80. Functions: Get/Set/Read/Write. Set can
    also update the alarm mask of every unit.
  - NOTE: 0x455B50 / 0x455BA0 look like a protection or penalty routine. A random 1% trigger resets AppSettings and
    randomises object flags. They are flagged with '?'.
  - Disk_GetFreeBytes 0x455A90.

## 0x401000-0x403000 read 2026-10-18

This range holds:

- the CObject3D transform: the quaternion at +0x34..0x40, ReadTransform/WriteTransform/CopyTransform;
- quaternion helpers: MulAssign, RotateAxisAngle, SetYawFromDir, and AlignToDirection variants (flagged ?);
- inline reads of GameBuffer;
- three radix sorts (u8 / u16 / u32 LSD, 0x402310 / 0x402500 / 0x402780). They use global scratch buffers that grow.
  They have no caller: they are dead code. [V t7]
- the stubs of the CObject root vtable, and CBaseManager (ctor/dtor/DestroyBody).

More modules read the same day:

- 0x446000 (CFakeUnit) and 0x470000 read: CFakeUnit::LoadModelFromScene turns a 3ds scene into a model through
  Scene3ds_ConvertToModel 0x471B10.
- 0x4D6000 read: ClipBuf (a SoA vertex buffer and a triangle clipper), StringPairList, the SSCCmd/SSCScriptDecl
  arrays, the CTorchObjectSpecific dtor.
- 0x402000 read: CBaseManager (id map +0x1c, node map +0x50, object list +0x38, the id range of RegisterWithNewId at
  +0x98/+0x9c, the marker 0xFFFFFADF of ReadObjects/WriteObjects), ManagerIter, STLport pool helpers.

## 0x405000-0x40C000 read 2026-10-18 (STLport leaf module)

All the template instantiations got generic names with the address as a suffix: `HashU32_Find_*`, `HashTable_Resize_*`,
`NodeAlloc16_*`, `DwordVector_*`, `PoolFree*`. The `HashTable_Resize_*` functions at 0x405EB0 / 0x406300 / 0x40AA80 are
`_M_initialize_buckets`. They are now named `HashTable_InitBuckets_*`.

The real content:

- A pool allocator by size class. PoolAlloc 0x405950. PoolAlloc_Refill 0x4060E0 is `__node_alloc::_S_refill` [V]. The
  free lists are g_0x79B224[(size-1)>>3]. The chunk is g_0x79B268/26C/264. The node pools are g_0x79B228 (0x10 bytes)
  and g_0x79B22C (0x18 bytes).
- NextPrime 0x40AE00 (table 0x73B914, 28 primes).
- The tagged-chunk Archive. Archive_ReadTagged/WriteTagged use a tag byte and a varint length. An even value is
  `len*2`. An odd value is a 4-byte `len*2|1`. Also FindNthTag, SkipToTag, SerializeStrTag, WriteTagStream.
- CList12 (an MFC-style CList of dwords, vt 0x73B8D4), AtomicRefPtr_Release, StlString_EraseRange.

## 0x579000 + 0x5E2000 read 2026-10-18

- 0x579000:
  - World_SetStatScramble 0x5790E0 is an anti-tamper routine. It XOR-scrambles the live stats with a key from the ISAAC
    pool g_0x7A9D40. It covers: object +0xC0, the party hero records (0x784 bytes, the dwords +0x20..+0x1C1), the
    specific block of the units (+0x1E0..+0x8E4), and g_0x7C8300. Its flag is g_0x79026C.
  - The save path: Game_WriteSaveFile? 0x579FB0 -> MpFile::Writer? 0x579B80. The writer uses LzCompress and a rolling
    checksum `h=(h^v)*((h^v)&0xFC|3)`.
  - Game_ReadSaveFile 0x579E60 uses MpFile::Reader. It checks the versions 0x52/0x47.
  - Game_EnterMainMenu? 0x579420.
- 0x5E2000: CUIMessageLog? (vt 0x7400DC) shows timed message lines: 20 s lifetime, word wrap width 0x30F, line height
  0x11, '^' colour codes.
- 0x481000 read: MobFile_Load? 0x481660 / MobFile_ParseChunks? 0x481F00. The tags: ACCEECCA/B strings, ABD0 lights,
  B000 descriptor list, DDDDDDD1 relations matrix. The rest of the module is RB-tree instantiations of
  std::map<string-range,list>.
- 0x68C000 read:
  - CLight: kind at +0x94 (1 positional, 3 directional), colour +0x98.
  - The vertex lighting ApplyDirectional/ApplyPoint/ApplyPointWrap. The attenuation is `1-d2*k`, with k at +0x104.
  - LuminanceAt (0.3/0.6/0.1). CLightManager.
  - CMaterial (vt_CMaterial): name +0x1C, texture names +0x8C/+0x94, anim deque +0x64.
  - CMaterialManager: hash +0xBC, records of 0x44 bytes.
- 0x5E3000 read:
  - The CUIMessageLog chat input (secondary vt 0x7400A8 at +0x94).
  - CUIConsole: a debug console with a command table, a history vector at +0x58 and the input at +0x24.
  - CSoftCursor: a thread for the animated software cursor. 125 ms per frame, 41 ms loop, .mmp frames, DirectDraw
    blits under g_0x7AEE78.
  - FadeTimer/ScreenFade, CObject3D::SetScreenPos2D (from the 800x600 UI to 3D).
- 0x5E7000 read:
  - UI input handler classes: CamCtlClassic vt 0x74019C, CamCtlFree 0x740208, CamCtlSimple 0x740244, UIHandler740278
    (clicks and orders).
  - UIQuadMesh: vertex array +0x1D0 (0x40 bytes each), triangle indices +0x1E0, InitRect/InitGrid/InitFrame16/8.
  - The unit preview/portrait cache (+0x170).
  - The CampScreen widgets modifiers2/campslots.

## 0x5EE000-0x5FD000 read 2026-10-18 (UI screen manager)

- CInterface:
  - Fields: screen stack +0x34..+0x38 (of `CUIWindow*`), capture handler +0xC, console +0x14, message log +0x1C, pending
    +0x44/+0x4C/+0x50, modifier flags +0x7C ctrl / +0x7D shift / +0x7E alt, +0x7F/+0x80 mouse.
  - Functions: Init 0x5F4990, Destroy 0x5F4F90, Draw 0x5F5320, PushScreen 0x5F7350, ReplaceScreens 0x5F71C0,
    CreateScreenById 0x5F5BA0, OnKeyDown 0x5F78C0, OnChar 0x5F7B40, ProcessPendingScreens? 0x5F57C0,
    HandleScreenCommand 0x5F8070 (say_block / tutorial / briefing).
  - UiScale (800x600 <-> screen) 0x5F7CA0..0x5F7E30.
  - The mouse and key events go to the capture handler, or else to the +0x94 sub-object of the top screen.
- CUIBlitSurface (vt 0x740F28) is the DirectDraw surface of a widget background. Also UIHitRegion and string-pair
  arrays (vt 0x740BFC/BF0/BE4).
- The UIItemInfoWin tooltip panels: Refresh 0x5EE760 calls DrawMaterialInfo / DrawWeaponArmorInfo / DrawSpellInfo? /
  DrawSpellItemInfo? / DrawPerkDetail?.
- `tools/autostl.py` was added. It classifies pure STL/MFC template leaves by the shape of their decompile (pool
  free/alloc, list clear, RB-tree helpers, identity-quaternion inits). The use: run
  `python3 full/tools/autostl.py <lo> <hi> | python3 full/tools/name.py` before reading a module by hand.

## 0x5FD000-0x602000 read 2026-10-18 (widget framework)

> Superseded on 2026-10-31 by [ui-framework.md](ui-framework.md) / [ui-screens.md](ui-screens.md). The corrections:
>
> - The widget layout below is wrong. +0xF8 is the texture array, +0x148 the children, +0x158 the handlers. There is no
>   layer field.
> - The events go to the handlers first, then to the children by their rect.
> - The slots 18 / 24 / 25 / 27 are the build hook / Tick / OnOpen / OnChildClosed.
> - The vtable 0x740B3C is CWorldMapScreen (not CSaveScreen). The save/load window is vt 0x741388. The quest log is vt
>   0x7411BC.
> - The controls derive from CUIWidget (0x148), not from CUIWindow.

The old notes:

- CUIWindow (vt 0x740F60, sub-object vt 0x740F2C at +0x94):

  | offset | field |
  |---|---|
  | +0xB4/+0xB8 | enabled elements (each with a sub-object +0x94, an enable flag +0xE8 and a handled flag +0x9C) |
  | +0xC4..+0xC8 | child windows |
  | +0xD8 | window rect |
  | +0xEC | layer |
  | +0xF8/+0xFC | element array (figures from the device 0x691D00) |
  | +0x108/+0x10C | UIQuadMesh array (AddQuadMesh has 260 callers) |
  | +0x118/+0x11C | CUIBlitSurface array |
  | +0x128/+0x12C | buttons (UIButtonAnim, 0x34 bytes) |
  | +0x138/+0x13C | CI3DFigureHolder array |
  | +0x148/+0x14C | owned objects |
  | +0x158 | child vector |

- Events: the DispatchSlotN functions forward the vt slots 1..12 to the children first, then to the elements whose
  rect contains the point.
- CUIBlitSurface (vt 0x740F28): rect +0x24..+0x30 (scaled from 800x600), surface +0x10, flags +0xC, backup buffer
  +0x1C, background colour +0x34. Functions: GetDC/ReleaseDC, DrawText, DrawWrappedText, FillBackground,
  StoreBackupBuffer, StretchTo.
- 0x602000 read:
  - DialogScreen (vt 0x7405AC / sub 0x740578). The speakers list +0x278 is parsed from the dialog text by
    ParseDialogScript, with #nolips/#show/#hide. Also AddSpeaker/RemoveSpeaker, topics, and
    DialogCamera::FocusOn/SetShot.
  - The status-lamp screen vt 0x741478 (lmp_status_zone/base/camp, unit portrait buttons).
  - The sort helpers of Record12 (int, CString, byte) and the vector helpers of RefPtr16.

## 0x60E000-0x645000 read 2026-10-18 (camp / menus / battle HUD, 441 functions)

The screens. Each is a CUIWindow subclass with a vtable and a sub-object vtable at +0x94. The slots: 1 Deactivate,
2..8 mouse events, 9/10/11 key down/char/up, 12 wheel, 18 Build?, 20 Draw, 24 Update, 25 Build/OnOpen, 26 OnClose, 27
OnCommand. (The "Superseded" note in the 0x5FD000 section above corrects the slots 18 / 24 / 25 / 27 and the vtable
0x740B3C.)

- CCampScreen (vt 0x74091C): the tabs weapons/skills/spell_trade/spell_constr/item_trade/item_constr;
  UnequipItem/PutOnItem/EnterMode/OnBuyOrRepair.
- CCampScreen2 (vt 0x74214C): party, hero creation, slots.
- CCampBar/CCampBar2: the item bar and the tabs.
- CCampSkillsWin: stats/perks, RefreshPerks.
- CCampTradeWin / CCampRepairWin / CCampSpellConstrWin / CCampItemConstr.
- CMainMenu (vt 0x740688 / 0x740654).
- CSaveScreen (vt 0x740B3C).
- CWorldMapScreen (0x740B08, the positions from map.txt).
- CUIScreen740764, the battle HUD: selection array +0x16C, SendOrder, Update.
- CUIScreen740730, the battle input: IssueCommandAt, OnKeyDown.
- DialogScreen is separate (0x602000).
- CMessageBox (0x634650), CEscMenu (0x741270), CCreditsScreen (0x740C3C).
- The lobby (0x741CD0, with the address book config\addrbook.ini).

The STL helper families got generic names (Record52, Record24, Record12, CString sorts).

## 0x645000-0x65F000 read 2026-10-18 (battle HUD strips + generic controls, 258 functions)

The controls:

- CScrollBar/CVScrollBar/CHScrollBar: ctor 0x65AEA0, vt 0x742C18 / 0x742CBC. Fields: +0x148 max, +0x150 value, +0x180
  changed flag. GetChanged 0x65B090.
- CTextListWin (vt 0x742E9C): text lines with scroll text escapes (0x65D970).
- CListBoxWin (0x742D5C).
- CEditWin (0x742DF4): OnKeyDown/OnChar.
- CTooltipControl (0x65E320): shown after a delay.
- CRichEditSurface: Riched20, EM_FORMATRANGE.
- DInput_Create / DInputMouse: mouse acquire/GetState, used by CSoftCursor.

The screens:

- CSaveLoadWin (vt 0x741354/0x741388): slot records of 0x44 bytes, the special slots saveq/savea/saveb, the
  "overwrite"/"delete" confirmations.
- COptionsScreen (0x741F78/0x741FAC): the key bindings list, with the keys separated by " | ".
- CTutorialScreen (0x740E28): the config tutorial pages.
- CQuestLogWin: "#quest" in map.txt.
- CBattleBar (0x74262C and others): the speed buttons through g_0x78FF34 (0x1B pause, 0x37 normal); the sounds
  buttons\battle\sling.wav, click.wav, clock.wav.

## 0x68F000-0x6B4000 read 2026-10-18 (textures + registries + item constructor)

- CTexture (vt_CTexture): the mip chain is packed at +0x48 (GetMipOffset), surface +0x5C, pixel buffer +0x60, flag +8
  bit 8 = loaded. Functions: Load / LoadMipChain / FillSurface / UploadMip / CopyToSurface(32) / UnpackToSurface.
- CTextureManager (vt_CTextureManager): texture list +0xC0, +0xD8 bytes in use, +0xDC budget, device +0xE4. The budget
  is the free video memory / 10 (corrected 2026-10-28). Functions: LoadTexture 0x6922A0, FindByName, TrimCache (LRU),
  ComposeLayers, DeleteCachedFiles (`textures\*.mmp`), PixelFormat_ARGB1555/4444/8888.
- CFileRegistry: a binary key/value file with the magic 0x45AB3EFB. FindData 0x6946D0 knows the types 0 int, 1 float,
  2 string, 0x80 float array, 0x81 int array, 0x82 string array.
- CIniFile: wrappers of GetPrivateProfileString (GetString/WriteString/GetStringList/GetIntArray/GetVec3...).
- CWinRegistry: Get/Set of DWord/BinFloat/String through an HKEY.
- CItemConstructor (0x699xxx-0x69Axxx): its lists are built from the manager tables g_0x7C8660..0x7C8684 ("instruction
  weapon/armor/quick item", "prototype", "rune", "material", "spell container", "scroll", "wand"). BuildResultItem
  0x69AE20.

## 0x6B4000-0x6C3000 read 2026-10-18 (sound, Miles Sound System)

CSoundManager (vt_CSoundManager, global g_0x7AF784):

| offset | field |
|---|---|
| +0x24C | 17 channel entries of 0x54 bytes: sample handle +0xC, state +0x20/+0x30, owner id +0x50, 3D pos +0x3C/+0x40, range +0x4C |
| +0x250/254/258 | listener pos |
| +0x25C | listener orientation |
| +0x26C | music/voice slots (0x38 bytes each) |
| +0x5F0 | 8 slots of 0x4C bytes |
| +0x870 | hash table of the sound records by name (FindSoundRecord) |
| +0x888 | hash table by id |
| +0x898 | init flag |
| +0x100 | CMusicSystem: volume +0x144/+0x148, fade +0x150/+0x154, critical sections +0x188/+0x1B0/+0x22C, threads ThreadProc/SequenceThreadProc |

- SoundVolume holds a percent, a raw value 0..127, and a fade.
- The API: Open/Init, PlaySound 0x6B8600 (name/id -> channel id), PlaySound3D, StopSound 0x6B94A0, StopAll, Update,
  SetListener, Set{Master,Effects,Music}Volume.
- CMusicSystem::PlayTrack/SetMode/StartStream. The loop points Markers1/Markers2 come from the file registry.
- CMusicZone Play{Battle,Camp}.
- The Mp3 streams are read through CResourceBase (Mp3Stream_ReadCallback).

## 0x6CC000-0x6E0000 read 2026-10-18 (decals, bitmaps, database.res)

- Decals ("prints.db"):
  - CPrintDecal is the base. Its Update fades the alpha. The ttl is a short at +0x1C. Read/Write go through streams (vt
    0x73F76C/778).
  - CFootPrint (vt 0x73F754, texture "footprints%d"), CBloodPrint (0x73F760, "bloodprints"), CFirePrint
    ("fireprints").
- CBitmapDib (vt 0x744288): header +0x10, pixels +0xC, mapping +0x2C..0x34. Functions: LoadFile (CreateFileMapping),
  LoadStream/LoadStreamMip/LoadMipLevel, WriteBmp, FromSurface, `Draw*`/CreateDDB.
- database.res / databases.res: CDatabase::LoadResource 0x6D0630 and CDatabase2::LoadResource 0x6D7620 read the
  archive tags into table sets built on hash tables (CDatabaseTables 0x6DC000 / ~0x6DC390, records of
  0x28/0x34/0x38/0x5C/0x1C4 bytes). The item-constructor / editor style data uses them.

## 0x4E3000-0x501000 renderer (read 2026-10-18)

The D3D7 renderer is fully named:

- CDXDirectDraw (ctor, vt 0x73D768): loads 2DintMMX.dll; CreateDriver/EnumDisplayDriver.
- CDXDirectDrawSurface/CDDSurface.
- CRenderDevice (vt 0x73D760): ctor 0x4E5E50, EnumTextureFormats, CreateVertexBuffer, DrawMeshBatch /
  `DrawQuadBatchClipped*`.
- CVertexBuffer (vt 0x73D764).
- CStateBlockSet (vt 0x73D840): ctor 0x4FCA60, Record 0x4FD2A0.
- CRenderScene (vt 0x73D790/0x73D7CC): AddMesh, `GetVertexData*`.
- CRenderManager (vt 0x73D808/0x73D824): the figure loading (.mod/.bon/.anm/.fig/.lnk), `BuildFigureMesh*`,
  NewFigureInstance (0xB0 bytes), OpenResourceFile.
- CD3DLibrary::Load (loads 3DfpFPU.dll).
- I3DFigureImpl::InitRenderer 0x500B70 / LoadLibraries 0x500540 (vt 0x73D93C).
- `CViewFrustum::BuildCornerRays*`, `CEffectObj::UpdateParticles*`.

## 2026-10-18: PHASE 3 COMPLETE (all non-CRT functions have a name/status)

The last modules read:

- 0x57A000, the game session: Game_LoadMapAndPlay 0x57A060, Game_SaveCurrent 0x57A780, Game_LoadSavedGame 0x57ABA0,
  Game_SaveToSlot 0x57B3B0, Game_LoadZoneMob 0x57BDF0, Game_EnterZone 0x57C460, Game_SessionTick 0x57C700,
  Databases_Reload 0x57DEE0, `Lobby_*` 0x57E740/0x57F390/0x57EA50 (the singletons g_LobbyClient 0x79B5D8 and
  g_LobbyServer 0x79B5DC), `Campaign_*` 0x5800C0/0x57F560/0x57F850, `Briefing_*`, the sort helpers 0x589160..0x589B00,
  and many STLport hash-set/list instances.
- The leftovers of 0x645000: CSaveLoadWin (ScanSaves/DoSave/QuickSave/RefreshSaveList), CQuestLogWin,
  CTutorialWin::Rebuild.

The status counts in functions.tsv: named 8654, trivial 2589, crt 1636, guess 348, mfc? 207, auto-slot 112, seed 91,
auto 82, inside 66, todo 0.

NEXT (phases 3c, 4 and 5):

1. Sync all the names into Ghidra (`gh.sh names`, then export `dec2` for the whole exe), so that dec2 shows the final
   names.
2. Review the 348 `guess`, 91 `seed` and 112 `auto-slot` rows. Re-read them with the final names, then upgrade or fix
   them.
3. Run the classifier pass over the trivial functions (2589), if it is not done.
4. Structures: `fields.py` per class -> docs/game-exe/classes.md.
5. A map in docs/game-exe/README.md (main loop, frame, map load, unit action), and a copy of functions.tsv in
   docs/game-exe/.
6. Dump the GS function table g_0x78BCA0 to annotate the cases of SSCScript::Run/Eval.

The entries after this point:

- 2026-10-18: The GS function table was dumped into [data/script-function-table.tsv](data/script-function-table.tsv)
  and docs/game-exe/[gs-functions.md](gs-functions.md). Its ids are the switch cases of SSCScript::Run. Still to do:
  annotate the bodies of the Run switch for each id.
- 2026-10-18 (later): The trivial pass is done. `trivcls.py` named about 2000 tiny functions by their shape, about 640
  were read by hand, and 66 are EH funclets. No non-CRT function is left without a name. Ghidra was synced again.
  NEXT: review the guess/seed rows, the CRT naming, the class layouts (phase 4), the module docs.
- 2026-10-18 (late): ALL 13786 functions are named.
  - This includes the 2850 trivial ones (`trivcls.py` and by hand).
  - It also includes the whole CRT/MFC/STLport region 0x6E0000-0x73B000: the MSVC6 CRT, MFC 6
    (CString/CWnd/CFile/CArchive/CPlex/CTime), and the classic Microsoft iostream library (LIBCI `ios` / `streambuf` /
    `ostream`, 0x6FC0B0..0x6FD013). These iostreams are not the STLport ones. [V, T7 lib03]
  - The names were cleaned for Ghidra (no spaces, no parentheses). Ghidra was synced. docs/game-exe was refreshed with
    `tools/export_docs.py`.
  - NEXT: the phase 4 class layouts, review the guess/seed rows, the docs for each module.
- 2026-10-18: `full/layouts.tsv` (8532 field rows, 1254 class names) was made by `layouts.py`. It was copied to
  docs/game-exe/[layouts.tsv](layouts.tsv).
