# game.exe class hierarchy

This page is the working file of the first phase of the reverse. It lists the class families of game.exe: the root
class "CObject" and the classes built on it, the factory kinds, the managers, CUnitServer, the world, the "specific"
objects, the figures, the items, the effects and the UI widgets. It then gives the field layouts of the unit statistics,
the unit orders, the AI logic classes, the stimulus map, the unit AI memory and the AI map. The finished overview made
from it is [classes.md](classes.md). Function names follow [functions.tsv](functions.tsv), structures follow
[structs.tsv](structs.tsv), and the vtables are listed in [data/vtables.tsv](data/vtables.tsv) and
[data/vtable-parents.tsv](data/vtable-parents.tsv). The addresses are for the Russian game.exe (EIStarter OBT-1).

Conventions:

- `Class::vN` is slot N of the class's vtable, when that slot is not understood yet.
- A root base class name in quotes is a guess. The roots are abstract, so they have no class-name stub.
- The stub names (CUnit, CTree, ...) are the real names.
- Offsets are `this+off`.
- "3f" means three floats, "4f" four floats. "vt" means vtable, "ctor" constructor, "dtor" destructor.
- The terms vtable, slot and this are explained in the [glossary](STYLE.md#glossary).

## "CObject": the root of every game class

"CObject" has 13 virtual slots. More than 150 vtables (150+) derive from it. The object is 0x1c bytes.

| offset | field |
|---|---|
| +0 | vtable |
| +4 | reference count |
| +8 | flags. Bit 16 and bit 17 are per-class booleans (see slots 21 / 29 of CMapObject) |
| +0xc | id. The manager sets it. It is -1 before that |
| +0x10 | **kind**: the creation key passed to CBaseManager::RegisterInstant(kind, id). It is not the GetTypeId value, because the server and client factories map the same kind to different classes |
| +0x14 | the owning manager (CManagerBase*) |
| +0x18 | a value that CBaseManager::Read reads from the save stream |

An object attached to another one keeps its owner at +0x1c. These are the "specific" objects (CSpecificBase, vtable
0x73DC54).

| slot | name | what it does (default) |
|---|---|---|
| 0 | ~dtor(flags) | Deleting destructor. It runs the body, then calls `operator delete` when flags&1 is set |
| 1 | CopyBase(other) | Copies +8, +0x10 and +0x18 (0x402D40) |
| 2 | Init() -> bool | Per class |
| 3 | Done() | Per class |
| 4 | Release() | Lowers the reference count (--refcount). At 0 it calls manager(+0x14)->vt[24](this) (0x455980) |
| 5 | v5 | Empty default (0x402CC0) |
| 6 | v6 | Returns 0 (0x402CD0) |
| 7 | GetName() | Returns "noname" (0x402CE0) |
| 8 | GetDesc() | Returns "nodesc" (0x402CF0) |
| 9 | Read(stream) | Empty by default. The stream reads with vt[1](ptr,size). Its +8 is the version |
| 10 | Write(stream) | Empty by default. The stream writes with vt[2](ptr,size) |
| 11 | ClassName() | The class-name stub |
| 12 | GetTypeId() | Returns a small constant: CCamera 0x43, CTree 0x52, CSpell 0x4f. CMapObjectServer? 0x47 is the "specific" type that CMapObject expects. 0x39 is a specific that holds a figure |

## "CObject3D": CObject plus a transform

CCamera, CParticle, CLight, the CEffect* classes, CTree.. and CUnit.. share slots 13..17. The object is 0x54 bytes.

| offset | field |
|---|---|
| +0x1c | local position (3f) |
| +0x28 | world position (3f) |
| +0x34 | local rotation quaternion (4f) |
| +0x44 | world rotation quaternion (4f) |

| slot | name | what it does |
|---|---|---|
| 13 | CopyTransform(other) | 0x401490 |
| 14 | UpdateWorldRot(parentQuat) | 0x40CB80 |
| 15 | UpdateWorldTransform(parent) | 0x40CC30: calls slot 14, then sets the world position |
| 16 | WriteTransform(buf) | Calls buf->vt[14] (0x401510) |
| 17 | ReadTransform(buf) | Calls buf->vt[13] (0x401540) |

## "CMapObject": the objects placed in the world

The slot counts:

- 61 slots: CTree, CBuilding, CStone, CStuffObject, CTrapObject, CLeverObject, CTorchObject.
- CMagicTrapObject: 43 slots.
- CUnit: 62 slots.
- CFakeUnit: 63 slots.

The fields found so far:

| offset | field |
|---|---|
| +0xa4 | name (char*) |
| +0xc4 | offset (3f). It is reset from +0x1ac |
| +0xd0 | array: pointer at +0xd0, count +0xd4, capacity +0xd8, step +0xdc. 32-byte aligned |
| +0x100 | RECT |
| +0x128 | offset (3f), used by slot 48 |
| +0x170 | the "specific" object (CMapObjectServer / ClientSpecific, typeId 0x47). Its +0x1c is the owner back pointer, its +4 the reference count |
| +0x174 | = 5 |
| +0x178 | = 1.0f |
| +0x17c | struct (init 0x5233B0, copy 0x522C50) |
| +0x194 | init 0x50FE70 |
| +0x198 / +0x19c | array of 0x14-byte items (read 0x688550, write 0x6885A0) |
| +0x1a8 | string |
| +0x1ac | 3f |
| +0x1c0 | = -1 |
| +0x1c4 | 0x50FA30 / 0x47FB70 |

Slots 18..61 are listed in functions.tsv as `CMapObject::*`. The known ones:

- 19 SetSpecific, 20 Assign, 21 / 29 flag bits, 30 ResetOffset.
- 48 GetGroundedPos. It fills an out point and moves nothing. CUnit adds its height. [V]
- 51 SnapZ, 52 / 53 GetLocalPos, 55 calls the specific's vt[17].

The terrain height: 0x455950(this) returns the world object. Its vt[27](x,y) returns the terrain height.

## Kinds: the factory keys (obj+0x10)

The number in parentheses is the object size in bytes. A "specific" object of the last three kinds is attached to the
map object at the offset given in the last column.

| kind | CServerSpecificManager (0x4D6970) | CClientSpecificManager (0x42D700) | CMapObjectManager (0x512730) |
|---|---|---|---|
| 0x32-0x34 | | | CUnit (0x4dc bytes) |
| 0x35 | | | CTree (0x238) |
| 0x36 / 0x37 / 0x38 | | | ctors 0x5297C0 / 0x5298A0 / 0x529980 (0x238 each: CBuilding / CStone / CStuffObject, matched with the script ctor.py, not published) |
| 0x39 | | | CFakeUnit (0x580) |
| 0x3a / 0x3b / 0x3c | | | ctors 0x52BEE0 (0x23c) / 0x529DD0 (0x290) / 0x52B1F0 (0x264) |
| 0x300d / 0x3010 | | | ctors 0x50C5F0 (0x78) / 0x529A80 (0x23c) |
| 0x45 | | CFigureClientSpecific (0x3c) | |
| 0x46 | CObject3DServer (0x20) | CObject3DClientSpecific (0xfc) | attached at CMapObject +0x94 |
| 0x47 | CMapObjectServer (0x94) | CMapObjectClientSpecific (0x58) | attached at CMapObject +0x170 (the "specific") |
| 0x48 | CUnitServer (0xb20) | CUnitClientSpecific (0xdc) | attached at CUnit +0x240 |
| 0x49 | CPlayerServer (0x5128) | CPlayerClient (0x50f8) | |
| 0x4b | CTorchObjectSpecific (0x58) | CTorchObjectClientSpecific (0x64) | |

## Managers

### "CBaseManager"

"CBaseManager" has the vtable 0x73B870 and 25 slots. Its name comes from the string "CBaseManager::RegisterInstant".

| offset | field |
|---|---|
| +0x1c | id -> object map |
| +0x30 | max id |
| +0x38 / +0x3c | list head / tail |
| +0x40 | list count |
| +0x44 | free list nodes |
| +0x48 | node pool |
| +0x50 | id -> node hash |
| +0x68 | kind -> pooled objects |
| +0x80 | kind -> pool count |
| +0x98 / +0x9c | id range (0, 2000000000) |
| +0xa8 | last id |
| +0xac | the world. Slot 13 SetWorld sets it |

The slots:

- 2 Init, 3 Done, 9 Read, 10 Write.
- 13 SetWorld(world).
- 14 CreateByKind(kind). It is pure virtual in the base.
- 15 DoneObjects.
- 16-22: defaults that return 0 or do nothing. They are hooks for each manager.
- 23 RegisterInstant(kind, id). An id of -1 means a random id.
- 24 DestroyObject(obj). CObject::Release calls it.

### CObjectManager and the 26-slot managers

CObjectManager derives from CBaseManager (25 slots). It adds a prototype list at +0xb0..+0xb4 and slots 16..22:
FindProtoByName, .., ClearProtos. CMapObjectManager and CItemManager derive from it and have 26 slots.

In every manager slot 14 is CreateByKind, the factory. In the 26-slot managers slot 25 is a name getter (see
functions.tsv).

## CUnitServer

CUnitServer is the server object of kind 0x48. It has the vtable 0x73EF38, 54 slots and 0xb20 bytes. The bot and
um-engine need the orders and the AI fields described further down.

| offset | field |
|---|---|
| +0x1c | the owning CUnit |
| +0x3c | move state. Slot 16 returns it. Its +0 is the mode (2 = moving) |
| +0x1e0 | stats block (see [UnitStats](#the-unitstats-block)). Its helpers are at 0x523xxx / 0x524xxx / 0x525xxx |
| +0x1e4 | experience. Slot 24 GetLevel uses it |
| +0x8e4 | attack (short) |
| +0x980 | 0x5D5080 (the brain, see [AI logic classes](#ai-logic-classes)) |
| +0xa24 | 0x5CEED0 |
| +0xaf8 | 0x5CCBF0 |

The CUnit fields that CUnitServer uses:

| CUnit offset | field |
|---|---|
| +0x24c | player (0 = monster) |
| +0x26c | equipped weapon id |
| +0x330 | struct (net section 4) |
| +0x340 | ? |
| +0x480..+0x488, +0x48c..+0x498 | slots 37 / 36 check them |
| +0x1dc | net dirty mask (MarkNetDirty) |
| +0x1c0 | last change time |

## CWorld

CWorld has the vtable 0x73F18C and 42 slots. Two classes derive from it: CWorldClient (0x73F41C, 43 slots) and
CWorldServer (0x73F928, 42 slots). CParty (0x743000) implements the same container slots 13..26.

CWorld::CreateManagers 0x55EE40 creates the managers:

| offset | manager |
|---|---|
| +0x38 | CPlayerManager |
| +0x3c | CFigureManager |
| +0x40 | CMapObjectManager |
| +0x44 | the specific manager (CClientSpecificManager / CServerSpecificManager). It is NOT the terrain |
| +0x48 | CEffectManager |
| +0x4c | CSpellManager |
| +0x50 | CSpellConstructor? (0x683FF0) |
| +0x54 | CItemManager |
| +0x58 | CItemConstructor? (0x6A5AB0) |
| +0x5c | handle (vtable 0x73F240) |

The other fields:

| offset | field |
|---|---|
| +0x1c | time base |
| +0x20 | time scale/15 |
| +0x64 | world time. CMapObject reads world+0x68 as "now" |
| +0x170 | passability map (server; 0x5BA830 / 0x5BA9D0 / 0x5BBB20) |
| +0x180 | terrain object (client) |
| +0x280c | height map (server) |
| +0x12c64 | aggro table |
| +0x12d74 | id hash (server FindObjectById) |
| +0x12e44 | timed item list (server) |

The slots:

- 13 GetWorld(self), 14 GetEffectManager, 15 GetFigureManager, 16 GetItemConstructor?, 17 GetSpellConstructor?,
  18 GetItemManager, 19 GetMapObjectManager, 20 GetPlayerManager, 21 GetSpecificManager, 22 GetSpellManager.
- 23 Get34, 24 CreateItem(desc), 25 Get224 / 0, 26 IsServer.
- 27 GetHeight on the server, ClampToTerrain on the client.
- 28 Passability on the server, GetHeight on the client.
- 29 / 30 wrappers.
- 31 SetTime, 32 SetTimeScale.
- 33..38 client getters of +0x188..+0x19c.
- 40 FindObjectById.
- 41 / 42 spatial queries (client).

## The "specific" objects

The base is CSpecificBase (vtable 0x73DC54, 20 slots). Its +0x1c is the owner object. The server or the client
specific manager creates each one by kind.

- **CObject3DServer (0x20 bytes) / CObject3DClientSpecific (0xfc).** Kind 0x46, attached at CMapObject +0x94. The client
  object is the renderable one:
  - parts lists at +0x20 / +0x24 / +0x28, scale at +0xf0..+0xf8 (slot 18);
  - slots 13..15 attach and detach parts, slot 19 is 435 lines long, 20 Render, 21 RebuildMaterials, 22..24 hit tests;
  - FirstPart / NextPart iterators.
- **CMapObjectServer (0x94) / CMapObjectClientSpecific (0x58).** Kind 0x47, attached at CMapObject +0x170.
  - The server +0x20 is the placement (floats: +8 HP, +0xc max HP, ...; see [Placement](#placement)). CMapObject +0x17c
    holds them packed to int16: +2 HP, +4 max HP.
  - Server slots: 17 IsDead, 18 IsDestroyed, 20 TakeHit.
- **CUnitServer (0xb20) / CUnitClientSpecific (0xdc).** Kind 0x48, attached at CUnit +0x240 (see
  [CUnitServer](#cunitserver)). The base CUnitSpecific has the vtable 0x73EDBC.
- **CPlayerServer (0x5128) / CPlayerClient (0x50f8).** Kind 0x49.
  - Server +0x48 is the send stream (a `CMemStream`, `structs.tsv` sendStream). Its vt[2] writes bytes (messages 0x17, 0x0a, 0x14, 1).
  - +0x20 is the state (1 in game, 3 leaving).
  - The owner is CPlayer (13 slots, typeId 0xf). CPlayerClient slot 14 is OnUnitAdded.

## CFigure

CFigure has the vtable 0x73C1C4, 24 slots and the typeId 0x44. Three vtables share its class-name stub: 0x73C1C4 (the
full one), 0x73C224 (20 slots) and 0x73FBF0 (22 slots). CI3DFigure (0x73FC48, 24 slots, typeId 0x46) shares slots
15..23 with it.

| offset | field |
|---|---|
| +0x120 | name |
| +0x158 / +0x15c | header counts |
| +0x1c0[] / +0x1d0[] | ownVertices (`VertexSoABlock[]`, count +0x1C4) and ownNormals (count +0x1D4), as in the sizes list |

The slots: 7 GetName, 15 UpdateWorldTransform, 16 collects parts, 17 reads parts, 18 CopyFrom, 19 Load(data) (checks
the "FIG" magic), 20 ParseFIG, 21 BuildMorphed(data, s, d, h), 22 / 23 negate rotations.

The sizes [V]:

- Objects with the vtable 0x73C224 are 0x1C0 bytes (`CFigure_ConstructN` 0x476FB0).
- Objects with the vtable 0x73C1C4 are 0x220 bytes. They are the same plus six owned 32-byte-aligned mesh vectors
  {data, count, cap, grow} at +0x1C0 (vertices), +0x1D0 (normals), +0x1E0, +0x1F0, +0x200 and +0x210.
- `CFigures_ConstructN` 0x453240 builds them (first the base vtable 0x73C224, then 0x73C1C4).
- `CI3DFigure::dtor2` 0x454510 frees them (deleting dtor 0x4543A0).

## Items: the "CItem" base

The "CItem" base has the vtable 0x743DA4 and 22 slots. The classes: CItemWeapon (0x5c bytes), CItemArmor (0x8c),
CItemQuick, CItemQuest, CItemLoot, CItemSpell. CInventory shares the base. CItemManager::CreateByKind creates them
(kinds 0x3004.. ). The tables are described in [item-tables.md](item-tables.md).

| offset | field |
|---|---|
| +0x18 | proto ids. The low word is the material index into g_0x7C86D8 (0x50-byte entries). The high word is the weapon index into g_0x7C86F8 (0xb4-byte entries) |
| +0x1c | refcounted holder |
| +0x20 / +0x24 | count |
| +0x28 / +0x2c | durability current / max |
| +0x30 | regeneration |
| +0x34 | ? |
| +0x38 | weight |
| +0x3c, +0x40 | ? |
| +0x44 | object |
| +0x48 | ? |
| +0x4c..+0x58 | weapon only: ranges |

The slots: 6 Update (regeneration), 9 / 10 Read / Write (save), 13 InitFromProto, 14 Equals, 15 FillInfo, 16 GetWeight,
17..20 text getters (name, description, ...), 21 Zero3.

## Effects

The 24-slot effects are CObject3D plus slots 18..23: CEffectSound, SoundSeq, AmbientSound, ArrowFigure,
ShowVisibility, Moshka, Tornado.

| slot | name |
|---|---|
| 18 | Reset |
| 19 | GetParam (float) |
| 20 | GetPos (this+0x1c) |
| 21 | ReadNet(stream, reader) (DeltaReader) |
| 22 | WriteNet(writer) |
| 23 | Play(flag) |

CEffectPointLight, Particle, Wall, Lightning and Arrow have only the 18 slots of CObject3D.

## The UI framework

The UI vtables are unnamed and lie in 0x740000..0x742FFF. They have no class-name stubs: ClassName returns "Sorry, no
other way!" and the typeId is 0x45.

The widgets derive from CObject3D. Each has a second, 13-slot event interface at this+0x94 (IUIEvents, base vtable
0x7401D0). Each class has its own copy of it: slots 1..6 and 9..12 are empty defaults, slots 7 / 8 forward to the
class's slots 2 / 5.

The main vtables:

- **CUIWidget** (0x740F60, 25 slots; ctor 0x5FE700 with 41 callers).
  - Fields: +0x98 parent, +0x34..+0x40 colour, +0xec / +0xf0 materials (kind 0x16), +0x108[] figures (+0x10c),
    +0x118[] element callbacks (+0x11c), +0x128[] buttons (+0x12c), +0x138[] sprites and texts (+0x13c).
  - Slots: 19 SetVisible, 20 Draw(renderer), 21 UpdateHover, 22 UpdateElements, 23 UpdateHoverAndButtons.
- **CUIWindow** (0x741008, 42 slots; ctor 0x600B20 with 31 callers; base CUIWindowBase? 0x73F7F8).
  - It adds child windows at +0x148[] (+0x14c).
  - Slots 19..24 recurse into the children. Slots 25 / 26 are pure virtual. Slots 27..41 are empty event handlers.
- **The 55-slot screens** (0x74091C, 0x740A2C, 0x740D18, 0x74214C) and the 26 / 27-slot widgets. These are the real
  menus. Their strings: MainMenu, campinfo, saveload, globalmap, battle00, infoitem, option_difficulty, quit_msg,
  lmp_status_*.

## Other hierarchies

These classes do not derive from CObject.

- **Net:** NetConnection (0x73BF5C, 15 slots; first names taken from the net notes `net/README.md`, not published),
  NetServer 0x73BB70 / 0x73BBB4 (17 slots), NetClient 0x73BDEC / 0x73BE30 (17 slots).
- **Renderer:** I3DFigure? (0x73D8A0, 25 slots, abstract) and C3DFigureImpl? (0x73D93C, 26 slots: Load is 2566 lines,
  Render 3211 / 2524 lines; CI3DFigure::SetTexture at slot 11).
- **Message streams [V]:** IMsgStream (0x73C8A4, abstract; slot 0 deleting dtor, 2 Reset, 3 Clone). Its classes:
  FileMsgStream 0x73C8F8, DualFileMsgStream 0x73C92C, MsgStreamBase 0x73C9C8, PeerMsgStream 0x73C990, TcpMsgStream
  0x73CA10 (see [net-transport.md](net-transport.md) section 5). 0x47CD40 is TcpMsgStream slot 2 Reset.
- **Small 13-slot helper classes:** 0x73D128..0x73D294 (ctors 0x4BA1C0..0x4BA950), 0x73F0C4 / 0x73F0F8 (0x551AE0),
  0x73FF40 / 0x73FF8C (AI / orders, 0x5D0F60..). Most of them are the AI logic classes below.

## The UnitStats block

The UnitStats block is at CUnitServer +0x1e0 and is 0x704 bytes. Its functions are named `UnitStats_*` in
functions.tsv. Its module is 0x520000-0x529000.

| offset | field |
|---|---|
| +4 | HP (float). +0x700 is its fractional accumulator |
| +8 | ? |
| +0xc / +0x14 / +0x1c | base strength / dexterity / intelligence |
| +0x10 / +0x18 / +0x20 | current strength / dexterity / intelligence (base 25 = "0 skill") |
| +0x24 / +0x28 | ? |
| +0x2c / +0x30 | move speed |
| +0x44, +0x50 | ? |
| +0x54 | carry weight |
| +0x58 / +0x5c | crippled-limb ratios |
| +0x60 | flag |
| +0xb0.. / +0xe0.. | 7-value pairs (base / current) |
| +0x160.. | 6 modifier groups, from the armour (AddArmorModifiers) |
| +0x110 + part*0xf4 | the 6 body parts (see below) |
| +0x2f0 | scale |
| +0x6c8..+0x6ca | attribute skills (3 bytes) |
| +0x6cb / +0x6cc | weapon skills |
| +0x6ce..+0x6d0 | magic schools |
| +0x6d3[9*4] | perk levels per category (perk table g_0x7AF274, 0x44-byte entries, +0x34 = bonus %) |
| +0x6e3..+0x6ec | perk indices used by the formulas |
| +0x6f8 | flags |
| +0x6fc | stored max HP (monsters) |

The 6 BODY PARTS are the hit locations ("HL"). ApplyDamage, PickHitLocation and ApplyBodyPartPenalties use them. Each
part is 0xf4 bytes:

| part offset | field |
|---|---|
| +0 | kind |
| +4 | damage-type mask, then 3 armour tiers x 7 damage types (stride 0x12 dwords) |
| +0xe0 | state (0 none, >= 2 alive, 3 normal) |
| +0xe4 | HP |
| +0xe8 | max HP |
| +0xec | rate |

UnitStats_PackToRecord makes a packed form of 0x108 bytes. It lives at CUnit +0x330 and goes on the net (section 4).

### Placement

The placement is at CMapObjectServer +0x20:

| offset | field |
|---|---|
| +4 | tick |
| +8 | HP |
| +0xc | max HP |
| +0x10 | HP regeneration |
| +0x14 | mana |
| +0x18 | max mana |
| +0x1c | mana regeneration |
| +0x24.. | 7 pairs |

### Tables and damage types

| global | table |
|---|---|
| g_0x7AF268 | skills (0x18-byte entries). +0xc is the name. Its first letter d / i / s gives the governing attribute |
| g_0x7AF274 | perks |
| g_0x7C86F8 | weapons (0xb4-byte entries) |
| g_0x7C86D8 | materials (0x50) |
| g_0x7C8718 | items (200) |

There are 7 damage types: impaling, slashing, crushing, termical, chemical, electrical, general.

## CUnitServer orders

The orders live in the module 0x545000-0x557000. The bot and um-engine need them.

The order struct is 0x24 bytes:

| offset | field |
|---|---|
| +0 | kind |
| +4 | param (item id, hit location, skill; 0x18a95 = loot a corpse) |
| +8 | target object (refcounted) |
| +0xc..+0x14 | position |
| +0x18 | byte: exact point |
| +0x1c | extra |
| +0x20 | run flag |

The current order is at CUnitServer +0x190. The queued order is at +0x1b4. DispatchQueuedOrder moves it.

| kind | order |
|---|---|
| 0 | wait |
| 1 | move to a position (QueueOrderMoveTo) |
| 2 | direct move |
| 3 | attack a target (QueueOrderAttack). The param is the hit location 0..5, or 6 for any |
| 4 | cast at a position (QueueCastAt) |
| 5 | cast on a target (QueueCastOn) |
| 6 | interact (QueueOrderInteract*, Talk). The param: 0 use, 1 interact, 2 interact-other, 0x18a95 loot a corpse |
| 7 / 8 | script animation / cast animation (QueueScriptOrder) |
| 9 | none |
| 10 | use a consumable (QueueOrderKindA) |
| 0xb | sit / stance 4 (QueueOrderKindB) |

The states (+0x164): 0 walking, 1 moving (direct), 2 waiting, 3 attacking (animation), 4 casting (animation), 5 strike
in progress (TickAttackAnim), 6 idle / arrived.

The stances:

- +0x168 is the current stance. The owner keeps it at +0x264: 0 stand?, 1, 2 sneak (3 = sneak flag), 4 sit.
- +0x170 is the attack mode. The owner keeps it at +0x268: 1 / 2, 3 = flag.
- Net section 6 carries +0x264 / +0x268 / +0x26c.

Each tick runs these steps:

1. CUnitServer::Update calls Think. Think runs DispatchQueuedOrder, UpdateStanceFlags, ApplyPendingStance and the
   handler of the order kind (ApproachTarget / ExecuteCombatOrder / TickCombatOrder).
2. Then TickState / TickAnimation / TickAttackAnim run.
3. Then CompleteOrder runs FireAttack / CastOrderSpell / ExecuteInteraction.
4. Then TakeHit runs on the target.

The animation queues hold 12-byte entries {anim byte, sub byte, flags byte, +4 duration (-1 infinite), +8 loop flag}.
The keys for 0x5301B0(owner, key, 1) are: attack kind mask | move mode flag (0x30000 / 0x20000 / 0x10000 / 0x8000) |
action bits.

## AI logic classes

The "brain" is the struct at CUnitServer +0x980. Each tick it picks one logic object to run.

### The logic objects

The logic objects are 13-slot classes:

| slot | name |
|---|---|
| 0 | dtor |
| 1 | CopyBase (no-op) |
| 2 | Reset |
| 3 | Clone |
| 4 | Enter(brain): returns ticks |
| 5 | Update(brain) |
| 6 | Leave(brain) |
| 7 | (ret 4) |
| 8 | GetKind |
| 9 | IsStationary (bool) |
| 10 | ? |
| 11 | Read(stream) |
| 12 | Write(stream) |

The kinds (slot 8). The game calls them motivations (see Brain::Tick 0x5D53B0).

| kind | class | vtable |
|---|---|---|
| 0 | Guard | 0x73D128 |
| 1 | Patrol | 0x73FF40 |
| 2 | Sentry | 0x73D190 |
| 3 | Suspection | 0x73D1F8 |
| 4 | Aggression | 0x73D260 |
| 5 | CorpseWatcher | 0x73D294 |
| 6 | Player | 0x73F0F8 |
| 7 | Fear | 0x73FF8C |
| 8 | Tamed | 0x73F0C4 |
| 10 | Follow | 0x73D1C4 |

There are two abstract bases: 0x73D15C (stationary: kinds 0, 2, 10; its Enter returns 50) and 0x73D22C (kinds 3..8).

Brain::BuildFromLogicSlot 0x5D6630 builds the motivations from the mob file:

- The "Model" codes of a mob are 0 point, 1 guard, 2 patrol, 3 sentry, 4 player, 5 alert guard. They give: 1 Guard,
  2 Patrol, 3 Sentry, 4 Player, 5 Guard at the alarm point.
- AggrMode 0 gives Suspection + Aggression + CorpseWatcher + Fear. AggrMode 1 gives a revenge Aggression. AggrMode 2
  gives CorpseWatcher + Fear. AggrMode 3 gives CorpseWatcher + Fear(player).

Each tick the Enter (slot 4) of every motivation returns a priority (current + 100). The best one becomes the current
logic (+0x8c) and its Update (slot 5) runs.

### The brain layout

The page has two readings of the brain. Where they differ, both are given.

| offset | field |
|---|---|
| +0 | owner CUnitServer |
| +4 | order kind. First reading: 0 none, 4 cast at, 6 interact. Second reading: 0 idle, 1 moving, 2 move + actions, 3 attack, 4 cast, 5 interact, 6 follow |
| +8 | move position |
| +0x14 | action CArray |
| +0x28 | first reading: spell / param. Second reading: spell / action timer |
| +0x2c | target (refcounted) |
| +0x30 | target 2 |
| +0x34 | alarm flag |
| +0x35 | AlarmNumb |
| +0x36 | slot index |
| +0x37 | Active |
| +0x38 | CallForHelp radius |
| +0x40 | Wait |
| +0x44 / +0x48 | ranges |
| +0x4c | first reading: idle speed factor (random 0.8..1.0). Second reading: decay |
| +0x50 / +0x5c | waypoints |
| +0x68 | retry countdown |
| +0x6c | follow tick |
| +0x70 | logic ObjRefList (+0x74 head) |
| +0x8c | current logic |
| +0x90 | mob logic slots CArray (+0x94 data, +0x98 count, 0x4c each) |
| +0xa4 | AiSpellInfos (two tables +0xa8 / +0xbc, max level +0xcc) |
| +0xd0 | AiMemory (= CUnitServer +0xa50) |
| +0xe0 / +0xe4 | current point |
| +0xe8 | stay time. The second reading asks whether +0xe0 / +0xe8 are +0x38.. of the brain (see AiLogicSuspection::Enter) |
| +0x114 | player units |
| +0x148 / +0x154 | tracked lists |
| +0x164 | ignore pairs |
| +0x18c | 'enemy known' flag |

## The stimulus map (g_0x7B2798) and AiMemory (CUnitServer +0xa50)

### The stimulus map

The old notes call this global CAIMap. Its class name comes from the string "StimulusMap::Load". It is one global at
0x7B2798, 0x1003c bytes.

| offset | field |
|---|---|
| +0 | world |
| +4 | current tick |
| +8..+0x10 | eye position of the unit being processed |
| +0x14..+0x1c | view direction |
| +0x20 / +0x24 | cell |
| +0x28 | directional flag |
| +0x2c | [1024 ticks][16 channels] stimulus time buckets |
| +0x1002c | cell buffer (0x40 bytes = 16 channel list heads per 8 x 8 m cell) |
| +0x10030 | row table |
| +0x10034 | w |
| +0x10038 | h |

A stimulus is a footstep or a sound. Each one is a 0x30-byte node (free list g_0x7C53F0, pool g_0x7C43A8):

| offset | field |
|---|---|
| +0 / +4 | position |
| +8 / +0xc | position copy |
| +0x10 | tick |
| +0x14 | sight factor |
| +0x18 | smell factor |
| +0x1c | owner unit |
| +0x20 | channel |
| +0x24 / +0x28 | cell list links |
| +0x2c | bucket link |

aiinfo.res holds the inputs:

- "normal.dat" goes to g_0x7C43C4 (0x400 dwords, the perception table).
- The [Logic] and balance keys go to AiInfo g_0x7C53F8 (see AiInfo_Load 0x5CE0F0).

### AiMemory

AiMemory is 0xb8 bytes at CUnitServer +0xa50 (= brain +0xd0).

| offset | field |
|---|---|
| +0x10 / +0x14 | noticed position |
| +0x18 | attention (0..1000). It decays by +0x1c |
| +0x1c | notice kind (-1 footstep, -2 unit lost, -3 corpse / sound) |
| +0x24 | ObjRefList of units forced to be seen |
| +0x40 | seen units |
| +0x5c | seen corpses |
| +0x78 | hostile corpses |
| +0x94 | ObjTimePairs ignore list {unit, ttl} |
| +0xa8 | Records18 delayed sounds {pos, delay, alarm flag, text} |

### The perception fields of CUnitServer

| offset | field |
|---|---|
| +0x244 / +0x248 | stimulus channel masks |
| +0x294 / +0x2a4 / +0x2ac / +0x2b4 / +0x2bc / +0x2c4 / +0x2d4 / +0x2dc / +0x2e4 | sense factors (sight, sense life, hearing, smell) |
| +0x224 | view cone cos |
| +0x228 | peripheral range |
| +0x8fc / +0x900 / +0x904 | range multipliers |
| +0xa68 | alertness level |
| +0xaf8 | Records18 heard sounds |
| +0xb0c | flag |
| +0xb10 | alertness object (0x5AEA60) |

## CAIMap (g_0x7B00D0): the AI and navigation world

The class name comes from the "CAIMap::Load" strings.

The geometry: cells are 0.5 m (cell = world pos * 2 - 0.5). A nav cell is 8 x 8 cells. A sector is 32 x 32 cells.

| offset | field |
|---|---|
| +0 | batching flag |
| +1 | dirty |
| +2 | nav grid updates enabled |
| +4..+0x10 | dirty rect |
| +0x14 / +0x54 / +0x94 | step cost tables (16 x 0x400 = 1.0) |
| +0xd4 / +0xe8 | slope cost vectors (0x3ff entries, centred) |
| +0xfc | material table (0x118-byte entries: +0x104 speed, +0x114 packed cost nibbles) |
| +0x10c | bridge hash (saved cell heights) |
| +0x120 | height scale (511 / max height) |
| +0x124 | CollisionMap (see below) |
| +0x14c / +0x1a0 | cell object record arrays (0x18 bytes: x, y, zmin, zmax, type, flag) |
| +0x1f4 | obstacle byte grid (+0x1f8 rows) |
| +0x204..+0x278 | step tables |
| +0x27c | terrain StampMap |
| +0x12a4 | obstacle StampMap |
| +0x22f8 | NavGrid (see below) |
| +0x2594 / +0x2614 | local PathFinders (34 x 34 windows of 0x14-byte nodes) |
| +0x2698 | terrain grid (+0x269c rows of 9-byte cells, see below) |
| +0x26a0 | w |
| +0x26a4 | h |
| +0x26a8 | flags grid (+0x26ac rows, see below) |
| +0x26b8 | occupancy byte grid (+0x26bc rows). It holds direction codes 1..8 while a path is searched |
| +0x26c8 | StimulusMap |

The parts:

- **CollisionMap (+0x124):** +4 w and +8 h in sectors of 32 x 32 cells. +0x14 holds the sectors, 0x54 bytes each: +4
  object ObjRefList, +0x20 unit ObjRefList, +0x3c / +0x40 object volume entries {zmin, zmax, type, flag, next}.
- **StampMap (+0x27c, +0x12a4):** 1024 buckets of 4 x 4 byte stamps, in 0x24-byte nodes.
- **NavGrid (+0x22f8):** two PathSearch instances and 8 class layers of w / 8 x h / 8 nav cells. +0x120 neighbour
  costs (shorts), +0x1a0 best sub-cell nibbles, +0x220 region ids. Its local PathFinder is at +0x98.
- **Terrain grid cell (9 bytes):** a dword of passability nibbles per class; ushort +4 height; ushort +6 water depth
  (6 bits), bit 6 bridge, bit 7 water; byte +8 free radius.
- **Flags grid cell:** bits 0..4 material, 0x80 sector chain, 0x100 empty, bits 9..11 inline object type, 12..21 zmax,
  22.. zmin.

The entry points: CAIMap::Load 0x5B43C0, CAIMap::FindPath 0x5BB350, CAIMap::StampObject 0x5B6A80,
CAIMap::UpdatePassability 0x5B8FA0, CAIMap::TraceVisibility 0x5BC3E0, CollisionMap::FindUnitsNear 0x5C0BD0.

## What is not known

- The slots marked `vN` and the fields marked ? or left out.
- The names with a question mark (CMapObjectServer?, CSpellConstructor?, CItemConstructor?, CUIWindowBase?, I3DFigure?,
  C3DFigureImpl?, stand?) are guesses.
- The 55-slot screens and the other hierarchies were left to be read per module in phase 3.
- The typeIds 0x47 and 0x39 in the slot 12 row are also factory kinds in the kinds table. They were not re-checked.
- The brain has two readings that differ at +4, +0x28, +0x4c and +0xe0 / +0xe8.

## Corrections to earlier notes

This page was the phase 1 working file. The finished page was planned as classes.md.

| wrong | right |
|---|---|
| CObject +0x10 is the typeId: the value that slot 12 returns, stored at construction | +0x10 is the kind, the creation key of CBaseManager::RegisterInstant. This was marked "settled" |
| CFigure +0x1c0 / +0x1d0 are rotation tables | they are ownVertices / ownNormals (structs.tsv; corrected 2026-12-01) |
| CPlayerServer +0x48 is the connection | it is the send stream, a CMemStream (corrected 2026-12-01) |
| CWorld +0x44 is the terrain | it is the specific manager |
| 0x47CD40 is a TcpMsgStream ctor | it is TcpMsgStream slot 2 Reset |
| the message streams are "Resource readers: IResReader?" | they are IMsgStream and its classes |

History:

- The CFigure sizes and the message streams were verified in work round t7 g04.
- The AI logic classes, AiMemory, the stimulus map and CAIMap were added on 2026-10-17.
