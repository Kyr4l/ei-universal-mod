# game.exe classes (draft)

> **Older draft. The source of truth is [functions.tsv](functions.tsv) and [data/vtables.tsv](data/vtables.tsv).**
> The class tree is in [hierarchy.md](hierarchy.md). Where this page and those files disagree, those files are right.

This page is an early overview of the main class families of game.exe. It was made from [hierarchy.md](hierarchy.md).
It covers the root class "CObject", "CObject3D", "CMapObject", the factory kinds, the managers, CUnitServer, CWorld,
the "specific" objects, CFigure, the items, the effects, the UI framework and a few classes outside the CObject tree.
The addresses are for the Russian game.exe (EIStarter OBT-1). The terms vtable, slot and this are explained in the
[glossary](STYLE.md#glossary). "vt" means vtable, "ctor" constructor and "dtor" destructor.

Conventions:

- `Class::vN` is slot N of the class's vtable, when that slot is not understood yet.
- A root base class name in quotes is a guess. The roots are abstract, so they have no class-name stub.
- The stub names (CUnit, CTree, ...) are the real names.
- Offsets are `this+off`.

## "CObject": the root of every game class

"CObject" has 13 virtual slots. More than 150 vtables (150+) derive from it. Its size is 0x1c.

| offset | field |
|---|---|
| +0 | vtable |
| +4 | refcount |
| +8 | flags. Bit 16 and bit 17 are per-class booleans (see the slots 21 / 29 of CMapObject) |
| +0xc | id. The manager sets it. It is -1 before that |
| +0x10 | **kind**: the creation key passed to CBaseManager::RegisterInstant(kind, id). It is not the GetTypeId value: the server and client factories map the same kind to different classes |
| +0x14 | the owning manager (CManagerBase*) |
| +0x18 | ?. CBaseManager::Read reads it from the save stream |

An object that is attached to another object keeps its owner at +0x1c. These are the "specific" objects (CSpecificBase,
vtable 0x73DC54).

| slot | name | what it does (default) |
|---|---|---|
| 0 | ~dtor(flags) | Deleting destructor: runs the body, then `operator delete` if flags&1 |
| 1 | CopyBase(other) | Copies +8, +0x10, +0x18 (0x402D40) |
| 2 | Init() -> bool | per class |
| 3 | Done() | per class |
| 4 | Release() | --refcount. At 0 it calls `manager(+0x14)->vt[24](this)` (0x455980) |
| 5 | v5 | Empty default (0x402CC0) |
| 6 | v6 | Returns 0 (0x402CD0) |
| 7 | GetName() | Returns "noname" (0x402CE0) |
| 8 | GetDesc() | Returns "nodesc" (0x402CF0) |
| 9 | Read(stream) | Empty by default. The stream reads with `vt[1](ptr,size)`. Stream +8 is the version |
| 10 | Write(stream) | Empty by default. The stream writes with `vt[2](ptr,size)` |
| 11 | ClassName() | The class-name stub |
| 12 | GetTypeId() | A small constant: CCamera 0x43, CTree 0x52, CSpell 0x4f. CMapObjectServer? 0x47 is the "specific" type that CMapObject expects. 0x39 is a specific that holds a figure |

## "CObject3D": CObject plus a transform

CCamera, CParticle, CLight, the CEffect* classes, CTree.. and CUnit.. share the slots 13..17 of "CObject3D".

| offset | field |
|---|---|
| +0x1c | local pos (3 floats) |
| +0x28 | world pos (3 floats) |
| +0x34 | local rotation quaternion (4 floats) |
| +0x44 | world rotation quaternion (4 floats) |

The size is 0x54.

| slot | name | what it does |
|---|---|---|
| 13 | CopyTransform(other) | 0x401490 |
| 14 | UpdateWorldRot(parentQuat) | 0x40CB80 |
| 15 | UpdateWorldTransform(parent) | 0x40CC30: slot 14, then the world pos |
| 16 | WriteTransform(buf) | buf->vt[14] (0x401510) |
| 17 | ReadTransform(buf) | buf->vt[13] (0x401540) |

## "CMapObject": the objects placed in the world

| class | vtable slots |
|---|---|
| CTree, CBuilding, CStone, CStuffObject, CTrapObject, CLeverObject, CTorchObject | 61 |
| CMagicTrapObject | 43 |
| CUnit | 62 |
| CFakeUnit | 63 |

The fields known so far:

| offset | field |
|---|---|
| +0xa4 | name (char*) |
| +0xc4 | offset (3 floats). It is reset from +0x1ac |
| +0xd0 | array: ptr, count +0xd4, cap +0xd8, step +0xdc. 32-byte aligned |
| +0x100 | RECT |
| +0x128 | offset (3 floats, slot 48) |
| +0x170 | the "specific" object: CMapObjectServer / ClientSpecific, typeId 0x47. Its +0x1c is the back pointer to the owner. Its +4 is the refcount |
| +0x174 | 5 |
| +0x178 | 1.0f |
| +0x17c | struct (0x5233B0 init / 0x522C50 copy) |
| +0x194 | (0x50FE70 init) |
| +0x198 / +0x19c | array of 0x14-byte items (0x688550 read, 0x6885A0 write) |
| +0x1a8 | string |
| +0x1ac | 3 floats |
| +0x1c0 | -1 |
| +0x1c4 | (0x50FA30 / 0x47FB70) |

The slots 18..61 are in functions.tsv (CMapObject::*). The known ones:

| slot | name |
|---|---|
| 19 | SetSpecific |
| 20 | Assign |
| 21 / 29 | flag bits |
| 30 | ResetOffset |
| 48 | GetGroundedPos. It fills an out point and moves nothing. CUnit adds its height [V] |
| 51 | SnapZ |
| 52 / 53 | GetLocalPos |
| 55 | calls vt[17] of the specific object |

0x455950(this) returns the world object. Its `vt[27](x,y)` is the terrain height.

## Kinds: the factory keys (obj+0x10)

A manager creates an object from its kind. The same kind gives a different class on the server and on the client.

| kind | CServerSpecificManager (0x4D6970) | CClientSpecificManager (0x42D700) | CMapObjectManager (0x512730) |
|---|---|---|---|
| 0x32-0x34 | | | CUnit (0x4dc bytes) |
| 0x35 | | | CTree (0x238) |
| 0x36 / 0x37 / 0x38 | | | ctors 0x5297C0 / 0x5298A0 / 0x529980 (0x238 each: CBuilding / CStone / CStuffObject, found with the script ctor.py, not published) |
| 0x39 | | | CFakeUnit (0x580) |
| 0x3a / 0x3b / 0x3c | | | ctors 0x52BEE0 (0x23c) / 0x529DD0 (0x290) / 0x52B1F0 (0x264) |
| 0x300d / 0x3010 | | | ctors 0x50C5F0 (0x78) / 0x529A80 (0x23c) |
| 0x45 | | CFigureClientSpecific (0x3c) | |
| 0x46 | CObject3DServer (0x20) | CObject3DClientSpecific (0xfc) | attached at CMapObject +0x94 |
| 0x47 | CMapObjectServer (0x94) | CMapObjectClientSpecific (0x58) | attached at CMapObject +0x170 (the "specific") |
| 0x48 | CUnitServer (0xb20) | CUnitClientSpecific (0xdc) | attached at CUnit +0x240 |
| 0x49 | CPlayerServer (0x5128) | CPlayerClient (0x50f8) | |
| 0x4b | CTorchObjectSpecific (0x58) | CTorchObjectClientSpecific (0x64) | |

The sizes are in bytes. For the kinds 0x46, 0x47 and 0x48 the last column gives the place where the object is
attached, not a class made by CMapObjectManager.

## Managers: "CBaseManager"

"CBaseManager" has the vtable 0x73B870 with 25 slots. Its name comes from the string "CBaseManager::RegisterInstant".

| offset | field |
|---|---|
| +0x1c | map: id -> object |
| +0x30 | max id |
| +0x38 / +0x3c | list head / tail. +0x40 count, +0x44 free nodes, +0x48 pool |
| +0x50 | hash: id -> node |
| +0x68 | kind -> pooled objects |
| +0x80 | kind -> pool count |
| +0x98 / +0x9c | id range (0, 2000000000) |
| +0xa0 / +0xa4 | counter / period of the sweep 0x404320 (period 300 after Init) |
| +0xa8 | last id |
| +0xac | the world (set by slot 13 SetWorld) |

| slot | name |
|---|---|
| 2 | Init |
| 3 | Done |
| 9 | Read |
| 10 | Write |
| 13 | SetWorld(world) |
| 14 | CreateByKind(kind): the factory. Pure virtual in the base |
| 15 | DoneObjects |
| 16-22 | Defaults that return 0 / nothing (hooks for each manager) |
| 23 | RegisterInstant(kind, id or -1 = random) |
| 24 | DestroyObject(obj). CObject::Release calls it |

Dead code of CBaseManager [V]:

- The sweep 0x404320 has no reference. On every 300th call it runs FreeTypeGroups, then PoolObject on every registered
  object with refcount 0.
- RegisterWithId 0x403D30.
- ChangeId 0x403E10.
- PopPooled 0x404260. RegisterInstant inlines this pool pop.
- SetIdRange 0x404600. It recomputes maxId +0x30 within [min, max].

### CObjectManager and the 26-slot managers

- CBaseManager (25 slots) -> CObjectManager. CObjectManager adds a prototype list at +0xb0..+0xb4 and the slots 16..22
  (FindProtoByName, .., ClearProtos).
- CMapObjectManager and CItemManager have 26 slots.
- In every manager slot 14 is CreateByKind (the factory).
- In the 26-slot managers slot 25 is a name getter (see functions.tsv).

## CUnitServer

CUnitServer is the server class of kind 0x48. It has the vtable 0x73EF38 with 54 slots and is 0xb20 bytes. Its +0x1c is
the owning CUnit.

| offset | field |
|---|---|
| +0x3c | move state. Slot 16 returns it. Its +0 is the mode (2 = moving) |
| +0x1e0 | stats block (helpers at 0x523xxx / 0x524xxx / 0x525xxx) |
| +0x1e4 | experience. Slot 24 GetLevel uses it |
| +0x8e4 | attack (short) |
| +0x980 | (0x5D5080) |
| +0xa24 | (0x5CEED0) |
| +0xaf8 | (0x5CCBF0) |

The CUnit fields that CUnitServer uses:

| offset | field |
|---|---|
| +0x1c0 | last change time |
| +0x1dc | net dirty mask (MarkNetDirty) |
| +0x24c | player (0 = monster) |
| +0x26c | equipped weapon id |
| +0x330 | struct (net section 4) |
| +0x340 | |
| +0x480..+0x488 / +0x48c..+0x498 | the slots 37 / 36 check them |

## CWorld

| class | vtable | slots |
|---|---|---|
| CWorld | 0x73F18C | 42 |
| CWorldClient | 0x73F41C | 43 |
| CWorldServer | 0x73F928 | 42 |

CWorldClient and CWorldServer derive from CWorld. CParty (0x743000) implements the same container slots 13..26.

CWorld::CreateManagers 0x55EE40 creates the managers:

| offset | manager |
|---|---|
| +0x38 | CPlayerManager |
| +0x3c | CFigureManager |
| +0x40 | CMapObjectManager |
| +0x44 | the specific manager: CClientSpecificManager / CServerSpecificManager. It is not the terrain |
| +0x48 | CEffectManager |
| +0x4c | CSpellManager |
| +0x50 | CSpellConstructor? (0x683FF0) |
| +0x54 | CItemManager |
| +0x58 | CItemConstructor? (0x6A5AB0) |
| +0x5c | handle (vtable 0x73F240) |

Other fields:

| offset | field |
|---|---|
| +0x1c | time base |
| +0x20 | time scale / 15 |
| +0x64 | world time. CMapObject reads world+0x68 as "now" |
| +0x170 | passability map (server; 0x5BA830 / 0x5BA9D0 / 0x5BBB20) |
| +0x180 | terrain object (client) |
| +0x280c | height map (server) |
| +0x12c64 | aggro table |
| +0x12d74 | id hash (server FindObjectById) |
| +0x12e44 | timed item list (server) |

| slot | name |
|---|---|
| 13 | GetWorld(self) |
| 14 | GetEffectManager |
| 15 | GetFigureManager |
| 16 | GetItemConstructor? |
| 17 | GetSpellConstructor? |
| 18 | GetItemManager |
| 19 | GetMapObjectManager |
| 20 | GetPlayerManager |
| 21 | GetSpecificManager |
| 22 | GetSpellManager |
| 23 | Get34 |
| 24 | CreateItem(desc) |
| 25 | Get224 / 0 |
| 26 | IsServer |
| 27 | GetHeight (server) / ClampToTerrain (client) |
| 28 | Passability (server) / GetHeight (client) |
| 29 / 30 | wrappers |
| 31 | SetTime |
| 32 | SetTimeScale |
| 33..38 | client getters +0x188..+0x19c |
| 40 | FindObjectById |
| 41 / 42 | spatial queries (client) |

## The "specific" objects

A "specific" object is attached to another object, its owner. The server and the client attach different classes. The
base is CSpecificBase (vtable 0x73DC54, 20 slots). The +0x1c of a specific object is its owner object. The server or client specific manager creates
it by kind.

- CObject3DServer (0x20 bytes) / CObject3DClientSpecific (0xfc): kind 0x46, at CMapObject +0x94.
  - The client object is the renderable part.
  - Parts lists at +0x20 / +0x24 / +0x28. Scale at +0xf0..+0xf8 (slot 18).
  - Slots: 13..15 attach / detach parts, 19 (435 lines), 20 Render, 21 RebuildMaterials, 22..24 hit tests.
  - FirstPart / NextPart are the iterators.
- CMapObjectServer (0x94) / CMapObjectClientSpecific (0x58): kind 0x47, at CMapObject +0x170.
  - Server +0x20 is the placement. It holds floats: +8 HP, +0xc max HP, ...
  - These values are packed to int16 at CMapObject +0x17c: +2 HP, +4 max HP.
  - Server slots: 17 IsDead, 18 IsDestroyed, 20 TakeHit.
- CUnitServer (0xb20) / CUnitClientSpecific (0xdc): kind 0x48, at CUnit +0x240 (see [CUnitServer](#cunitserver)). The
  CUnitSpecific base has the vtable 0x73EDBC.
- CPlayerServer (0x5128) / CPlayerClient (0x50f8): kind 0x49.
  - Server +0x48 is the send stream (a `CMemStream`, `structs.tsv` sendStream). Its vt[2] writes bytes: messages 0x17, 0x0a, 0x14, 1.
  - +0x20 is the state (1 in game, 3 leaving).
  - CPlayer (13 slots, typeId 0xf) is the owner.
  - CPlayerClient slot 14 is OnUnitAdded.

## CFigure

CFigure has the vtable 0x73C1C4 with 24 slots and typeId 0x44. Three vtables share its class-name stub:

| vtable | slots |
|---|---|
| 0x73C1C4 | 24 (full) |
| 0x73C224 | 20 |
| 0x73FBF0 | 22 |

CI3DFigure (vtable 0x73FC48, 24 slots, typeId 0x46) shares the slots 15..23.

| offset | field |
|---|---|
| +0x120 | name |
| +0x158 / +0x15c | header counts |
| +0x1c0[] / +0x1d0[] | ownVertices (`VertexSoABlock[]`, count +0x1C4) and ownNormals (count +0x1D4), see the size list below and `structs.tsv` |

| slot | name |
|---|---|
| 7 | GetName |
| 15 | UpdateWorldTransform |
| 16 | collect parts |
| 17 | read parts |
| 18 | CopyFrom |
| 19 | Load(data) ("FIG" magic) |
| 20 | ParseFIG |
| 21 | BuildMorphed(data, s, d, h) |
| 22 / 23 | negate rotations |

Object sizes [V]:

- An object with the vtable 0x73C224 is 0x1C0 bytes (`CFigure_ConstructN` 0x476FB0).
- An object with the vtable 0x73C1C4 is 0x220 bytes. It is the same object plus six owned mesh vectors {data, count,
  cap, grow}, aligned to 32 bytes:

  | offset | vector |
  |---|---|
  | +0x1C0 | vertices |
  | +0x1D0 | normals |
  | +0x1E0 | |
  | +0x1F0 | |
  | +0x200 | |
  | +0x210 | |

- `CFigures_ConstructN` 0x453240 builds these objects. It sets the base vtable 0x73C224 first, then 0x73C1C4.
- `CI3DFigure::dtor2` 0x454510 frees them. The deleting dtor is 0x4543A0.

## Items: the "CItem" base

The "CItem" base has the vtable 0x743DA4 with 22 slots. CInventory shares the base.

| class | size |
|---|---|
| CItemWeapon | 0x5c bytes |
| CItemArmor | 0x8c bytes |
| CItemQuick, CItemQuest, CItemLoot, CItemSpell | |

| offset | field |
|---|---|
| +0x18 | proto ids. The low word is the material index into g_0x7C86D8 (0x50-byte entries). The high word is the weapon index into g_0x7C86F8 (0xb4-byte entries). See [item-tables.md](item-tables.md) |
| +0x1c | refcounted holder |
| +0x20 / +0x24 | count |
| +0x28 / +0x2c | durability current / max |
| +0x30 | regen |
| +0x34 | |
| +0x38 | weight |
| +0x3c | |
| +0x40 | |
| +0x44 | object |
| +0x48 | |
| +0x4c..+0x58 | ranges (weapon only) |

| slot | name |
|---|---|
| 6 | Update (regen) |
| 9 / 10 | Read / Write (save) |
| 13 | InitFromProto |
| 14 | Equals |
| 15 | FillInfo |
| 16 | GetWeight |
| 17..20 | text getters (name, description, ...) |
| 21 | Zero3 |

CItemManager::CreateByKind creates the items (kinds 0x3004.. ).

## Effects

The effects derive from CObject3D.

- The 24-slot effects add the slots 18..23. These are CEffectSound, SoundSeq, AmbientSound, ArrowFigure,
  ShowVisibility, Moshka and Tornado.
- CEffectPointLight / Particle / Wall / Lightning / Arrow have only the 18 CObject3D slots.

| slot | name |
|---|---|
| 18 | Reset |
| 19 | GetParam (float) |
| 20 | GetPos (this+0x1c) |
| 21 | ReadNet(stream, reader) (DeltaReader) |
| 22 | WriteNet(writer) |
| 23 | Play(flag) |

## The UI framework

The UI classes have unnamed vtables in 0x740000..0x742FFF. They have no class-name stubs: ClassName returns "Sorry, no
other way!". Their typeId is 0x45. [ui-framework.md](ui-framework.md) and [ui-screens.md](ui-screens.md) describe them
in detail.

The widgets derive from CObject3D. Each one has a second, 13-slot event interface at this+0x94 (IUIEvents, base vtable
0x7401D0). Each class has its own copy of it:

- The slots 1..6 and 9..12 are empty defaults.
- The slots 7 / 8 forward to the class's own slots 2 / 5.

The primary vtables:

- CUIWidget: vtable 0x740F60, 25 slots. The ctor 0x5FE700 has 41 callers.

  | offset | field |
  |---|---|
  | +0x34..+0x40 | colour |
  | +0x98 | parent |
  | +0xec / +0xf0 | materials (kind 0x16) |
  | +0x108[] (+0x10c) | figures |
  | +0x118[] (+0x11c) | element callbacks |
  | +0x128[] (+0x12c) | buttons |
  | +0x138[] (+0x13c) | sprites / texts |

  Slots: 19 SetVisible, 20 Draw(renderer), 21 UpdateHover, 22 UpdateElements, 23 UpdateHoverAndButtons.
- CUIWindow: vtable 0x741008, 42 slots. The ctor 0x600B20 has 31 callers. The base is CUIWindowBase? 0x73F7F8.
  - It adds the child windows at +0x148[] (+0x14c).
  - The slots 19..24 recurse into the children. 25 / 26 are pure virtual. 27..41 are empty event handlers.
- The 55-slot screens (0x74091C, 0x740A2C, 0x740D18, 0x74214C) and the 26 / 27-slot widgets are the actual menus.
  Their strings include `MainMenu`, `campinfo`, `saveload`, `globalmap`, `battle00`, `infoitem`, `option_difficulty`, `quit_msg` and
  `lmp_status_*`.

## Other hierarchies

These classes do not derive from CObject.

- Net:
  - NetConnection: vtable 0x73BF5C, 15 slots. Its first names came from a net README that is not published.
  - NetServer 0x73BB70 / 0x73BBB4 (17 slots).
  - NetClient 0x73BDEC / 0x73BE30 (17 slots).
- Renderer:
  - I3DFigure?: vtable 0x73D8A0, 25 slots, abstract.
  - C3DFigureImpl?: vtable 0x73D93C, 26 slots. Load has 2566 lines. Render has 3211 / 2524 lines. CI3DFigure::SetTexture
    is at slot 11.
- Message streams [V]: see [net-transport.md](net-transport.md) section 5.
  - IMsgStream: vtable 0x73C8A4, abstract. Slot 0 is the deleting dtor, 2 is Reset, 3 is Clone.
  - FileMsgStream 0x73C8F8, DualFileMsgStream 0x73C92C, MsgStreamBase 0x73C9C8, PeerMsgStream 0x73C990, TcpMsgStream
    0x73CA10.
  - 0x47CD40 is TcpMsgStream slot 2 Reset.
- Small 13-slot helper classes:
  - 0x73D128..0x73D294 (ctors 0x4BA1C0..0x4BA950).
  - 0x73F0C4 / 0x73F0F8 (0x551AE0).
  - 0x73FF40 / 0x73FF8C (AI / orders, 0x5D0F60..).

## What is not known

- The meaning of the slots marked `vN` and of the fields marked ? or left empty in the tables.
- The names with a question mark (CMapObjectServer?, CSpellConstructor?, CItemConstructor?, CUIWindowBase?, I3DFigure?,
  C3DFigureImpl?) are guesses.
- The typeIds 0x47 (slot 12 GetTypeId row) and 0x39 (CMapObject +0x170) look like factory kinds of the kinds table, not
  typeIds: not re-checked.

## Corrections to earlier notes

This page was made on 2026-10-17 from the working file `hierarchy.md` (published as [hierarchy.md](hierarchy.md)), as a
first-phase draft of the full reverse.

| wrong | right |
|---|---|
| CObject +0x10 is the typeId: the value that slot 12 returns, stored at construction | +0x10 is the **kind**, the creation key of CBaseManager::RegisterInstant. It is not the GetTypeId value |
| CFigure +0x1c0 / +0x1d0 are rotation tables | they are ownVertices / ownNormals (structs.tsv; corrected 2026-12-01) |
| CPlayerServer +0x48 is the connection | it is the send stream, a CMemStream (structs.tsv; corrected 2026-12-01) |
| 0x47CD40 is a TcpMsgStream ctor | it is TcpMsgStream slot 2 Reset |
| the message streams were "Resource readers: IResReader?" | they are IMsgStream and its subclasses |
