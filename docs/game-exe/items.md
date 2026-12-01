# Items, inventory and the party in game.exe (CItem*, ItemsDb, CItemConstructor, CParty, HeroRecord, the shops)

This page describes the items of game.exe. It covers the item objects (`CItem` and its subclasses), the item database
items.idb (`ItemsDb`), how an item is built (`CItemConstructor`), the items of a unit, the party and its hero records
(`CParty`, `HeroRecord`), saving, the network messages and the shops. It was written from the typed Ghidra decompiles of
the Russian `EIStarter OBT-1/Engine/game.exe`. These address ranges were read:

- 0x69F000-0x6AE000: the item classes and items.idb.
- 0x699000-0x69B000: the shop stock generator.
- 0x65F000-0x664000: CParty, HeroRecord and PartyStore.
- 0x461000-0x463000: CInventory and the loot collector.
- The callers in CUnit / CUnitServer (0x52E000-0x55E000), CWorldServer (0x58E000-0x598000), CPlayer* (0x664000-0x674000)
  and the camp screen (0x60E000-0x625000).

Pages next to this one:

- Spells and effects have their own page ([spells.md](spells.md)). This page names only the item side of wands, scrolls
  and enchantments, and the entry points into the spell code.
- How combat uses items (damage rolls, armour tiers, durability wear) is in [combat.md](combat.md) sections 5-6.
- What happens to an item id that is outside the tables: [item-tables.md](item-tables.md).

The working lists of this page had 218 function rows (now in `functions.tsv`) and 203 field rows (now in `structs.tsv`).

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual
addresses (VAs). Offsets are in bytes. "Slot N" is virtual slot N (offset N*4) of the object's vtable.

## Summary: how to re-implement it

1. **An item is a small CObject.** `CItem` is 0x4c bytes, plus some fields for each kind.
   - `+0x10` is the kind: 0x3004 weapon, 0x3005 armor, 0x3006 quick item, 0x3007 loot / material / blueprint, 0x3008 spell
     container, 0x3009 quest item.
   - `+0x18` is the id: `protoRow << 16 | materialId`.
   - Eight floats at `+0x20..+0x3C`: durability cur/max, mana cur/max, mana regen 0.001, weight, price, size.
   - The int slots at `+0x40`, the embedded `CSpell` at `+0x44`, the stack count / charges at `+0x48`.
   - Every stat is computed once, when the item is built. It comes from a prototype row of items.idb and a material row
     (section 3). After that only durability, mana and count change.
2. **items.idb.** `ItemsDb` (0xc0 bytes, at `g_0x7C86D8`, loaded by `ItemsDb::Load` 0x6A67A0) is six STL vectors of
   fixed-size records, each with a name map. The record sizes: Materials 0x50, Weapons 0xb4, Armors 200, QuickItems 0x8c,
   QuestItems 0x7c, LootItems 0x78. The field tags of the records are the spreadsheet FieldIDs of
   [database-format.md](../file-formats/database-format.md). Section 2 maps every tag to its offset.
3. **Building an item.** This is the job of `CItemConstructor`. There is one per world and one per party. The steps are
   `BeginCreateItem(kind)`, `SetProto`, `SetMaterial`, `SetSpell` and `FinishItem`. `FinishItem` calls `ApplyProto`
   0x6A5D60. It computes a copy of the prototype adjusted by the material and calls the item's `InitFromProto`.
   - `CItemManager::CreateItemByName` 0x6AC970 parses `"name.material[count or spell]"`.
   - `CreateItem` 0x6AD000 takes (kind, proto row, material row).
   - Every clone of an item goes through `CWorld::CloneItem` (slot 24). It is CreateItem plus `CloneInto` (slot 15).
4. **Where items live.**
   - A unit holds raw pointers in four slot arrays: `CUnit +0x440[4]` weapons, `+0x450[4]` belt / quick items, `+0x460[8]`
     spell containers, `+0x480[7]` armor by type. `+0x4a0[]` holds extra quest items.
   - The lasting copy of a hero is the `HeroRecord` (0x784 bytes) in the player's `CParty` (`CPlayer +0x70`). It has the
     same four arrays at `+0x730 / +0x740 / +0x750 / +0x760`, plus the stats block.
   - The loose inventory of the party is `CParty +0x40[]`. The money is at `+0x50`.
   - `StorePartyFromUnits` 0x590C70 copies unit -> record. Each unit item gets a `PartyItemLink` at `+0x1c` that points to
     its twin in the record. `CreateHeroUnits` 0x566F70 and `SpawnPartyHeroes` copy record -> unit.
   - On the client a hero unit answers `GetWeaponSlotItem` and the other slot getters straight from the record.
   - Equipping is done by `CUnit::EquipArmor`, `AddWeaponSlotItem`, `AddQuickSlotItem` and `AddSpellSlotItem` (the slot
     pointers plus net section 5). The weapon in hand is the slot index `CUnit +0x26c` (`CUnitServer::SelectWeapon`, slot
     25).
5. **Saving.**
   - `CParty::Write` 0x661C10 writes the `.mp` body: the zone, the headers and detail blocks of the item and spell objects,
     the backpack ids, the hero records, the variables, and the money XORed with a random value (money ^ random).
   - `CItem::Write` 0x6A0360 writes the 48-byte detail block that every kind shares (section 5).
   - The campaign save embeds the same stream (`CParty::ArchiveMp`).
   - Over the network the server sends new items as opcode 5 (object blob) plus opcode 6 (money + ids)
     (`CPlayerServer::SendMsg05_06_Items`). It sends the whole party as opcode 0x80 / 0x83 / 0x50.
6. **Shops** (`CGSPlayer`). The stock is generated, not stored. `GenerateItemShop` 0x4A6DF0 does this
   (`ShopStock::GenerateItems` 0x69AE20 does the items):
   - It draws 40..50 weapons, armors and quick items from the protos whose "Shop N" bit is set.
   - For each one it picks a material of the right type whose stock is not used up. The pick is weighted by price.
   - It embeds a random spell in about half of the weapons and armours.
   - It never generates wands, only their blueprints.
   - It adds 1..3 blueprints per proto and 20..50 materials.

   Prices in the camp are `CItem::GetPrice` x the mode coefficient ([game-memory.md](../game-memory.md)) [V live].
   Deconstruction is `CCampScreen::DeconstructItem` 0x6129C0. Construction is `CCampScreen::RefreshItemComponents`
   0x612600.

## 1. Conventions

| Thing | Value |
|---|---|
| item object | `CItem` (vtable 0x743DA4, 22 slots, 0x4c bytes). Its subclasses: `CItemWeapon` 0x5c, `CItemArmor` 0x8c, `CItemQuick` 0x50, `CItemQuest` 0x50, `CItemLoot` 0x58, `CItemSpell` 0x50. `CInventory` (0x64, typeId 0x17) is an unused sibling class. It hosts the base Read / Write [V] |
| kind / typeId | `+0x10` is the kind, 0x3004..0x3009. It is the object kind that the manager creates (`CItemManager::CreateByKind` 0x6AC810). Slot 12 returns the typeId: 0x11 weapon, 0x12 armor, 0x13 quick, 0x14 quest, 0x15 loot, 0x16 spell container [V] |
| item id | `+0x18` = `protoRow << 16 \| materialId & 0xffff`. The low word is the "ID" column of Materials. Every table lookup indexes the vector with it, so the ID must equal the row [V: `ApplyProto`] |
| tables | Materials: begin `g_0x7C86D8`, end `0x7C86DC`, stride 0x50. Weapons: `0x7C86F8/FC`, 0xb4. Armors: `0x7C8718/1C`, 200. Quick: `0x7C8738/3C`, 0x8c. Quest: `0x7C8758/5C`, 0x7c. Loot: `0x7C8778/7C`, 0x78. Every reader tests `row < (end-begin)/stride`. When the test fails, the reader carries on with a NULL record ([item-tables.md](item-tables.md)) [V] |
| spell tables | `g_0x7C8510`: spell protos (stride 0x84, name map 0x7C851C). `0x7C8530`: perks / spell modifiers (stride 0x24, map 0x7C853C). The three S_* filter tables: `0x7C8550` S_Spells, `0x7C855C` S_Armors, `0x7C8568` S_Weapons (records of 0x34 bytes, `+0x30` is a mask per player) [V: the blocks 3 / 4 / 5 of spells.sdb go through the loader 0x684550 into these vectors; the users are AddSpellContainers and GenerateItems] |
| weapon types | proto `+0xc`: 0 sword, 1 axe, 2 dagger, 3 spear, 4 hammer/club, 5 bow, 6 crossbow. The model prefixes are sw ax dg sp hm bw cb [V: `GetModelName`] |
| armor types / slots | proto `+0xc` is the equipment slot: 0 helmet (hl), 1 plate (pl), 2 legs (lg), 3 shield (sh), 4 pants (pt), 5 boots (bt), 6 gloves (gl). Types 0..2 are tier 2. Types 3..6 are tier 1 (`CItemArmor::GetArmorTier` 0x6A31A0) [V] |
| quick item subtypes | QuickItems "ItemID" `+0x6c`. 2: consumable (order 10). 5: charged magic item. It uses its mana. These are the vanilla `wand 1..6` (Type `wand`, with a material). 8: spell container. It uses charges (`+0x48`). These are the vanilla potions (Type `scroll`) and the `spell container` row [V: `CanAffordSpell`, `QuickItemUsability`, `GenerateItems`; data: vanilla database.xlsx QuickItems] |
| loot categories | LootItems "TypeID" `+0x6c`. 1: material (`+0x54` is the material row). 2: instruction / blueprint. `+0x50` is the table (0 weapon, 1 armor, 2 quick, 3 spell, 4 perk). `+0x54` is the row [V] |
| damage types | index 0..6 = impaling, slashing, crushing, thermal, chemical, electrical, general. All lists of 7 floats use this order |
| refcounts | Items: an int at `+4`, released with slot 4. `PartyItemLink` and the proto refs: 16 bits at `+4` (`RefCounted16_Release` 0x69FD50) |
| random | CRT `rand()` for the shop counts and picks. ISAAC words (`g_0x7A9D48[g_0x7A9D44]`) for percentages and damage rolls |

## 2. Item data: items.idb and the prototype records

`ItemsDb::Load` 0x6A67A0 [V]:

- It opens `items.idb` through a `CMappedResource` and reads it into a `CMemStream`. The file comes from database.res, or
  from databaseLMP.res in multiplayer. (`Game_SessionTick` swaps the whole `ItemsDb` object, see
  [item-tables.md](item-tables.md).)
- Each block is one tagged archive:

  | tag | table | vector | name map |
  |---|---|---|---|
  | 1 | Materials | `+0` | `+0xc` |
  | 2 | Weapons | `+0x20` | `+0x2c` |
  | 3 | Armors | `+0x40` | `+0x4c` |
  | 4 | QuickItems | `+0x60` | `+0x6c` |
  | 5 | QuestItems | `+0x80` | `+0x8c` |
  | 6 | LootItems | `+0xa0` | `+0xac` |

- Each map is `std::string name -> record*`. It is filled from the material name (`+0`) or the proto name (`+4`). When a
  name is there twice, the last record wins.
- Tags 4..6 are read through `ItemsDb::LoadQuickTable`, `LoadQuestTable` and `LoadLootTable`.
- The errors are `FatalError "Can't open database file"` and `"Can't open items database"`.

The record vtables have one slot, `GetItemKind`. It returns a constant (the functions are at 0x6A6430..70):

| record vtable | `GetItemKind` returns |
|---|---|
| 0x744068 weapons | 0x3004 |
| 0x744064 armors | 0x3005 |
| 0x74405C quick | 0x3006 |
| 0x744058 quest | 0x3009 |
| 0x744054 loot | 0x3007 |

**Materials** (`ItemMaterial`, 0x50, `ItemMaterial::SerializeFields` 0x69F620) [V]:

| off | tag | column | use |
|---|---|---|---|
| +0 | 0 | Name | `material.<name>` |
| +4 | 1 | Type | must equal the prototype's M.Type (shop, camp constructor) |
| +8 | 2 | Code | |
| +0xc | 3 | ID | the low word of every item id made with this material |
| +0x10 | 4 | Price | price += Components x this |
| +0x14 | 5 | Weight | weight factor |
| +0x18 | 6 | Mana | mana += this |
| +0x1c | 7 | Slots | slots (complexity) += this |
| +0x20 | 8 | Durability | durability factor |
| +0x24 | 9 | Skill | only serialized and copied (`ItemMaterial::SerializeFields` 0x69F620, `CopyCtor` 0x6A9E40). No gameplay code reads it, by type or by table offset [V] |
| +0x28 | 10 | Damage | damage factor (weapons) |
| +0x2c | 11 | Absorption[7] | armor factor per damage type |
| +0x48 | 12 | Unk12 | ORed into the armor flags `+0x8c` / `+0xb0` |
| +0x4c | 13 | Shop 1..5 | bit (player index - 1): the shop sells it |

**Prototype base** (`ItemProtoBase`, 0x6c, 0x69F700; the five item tables share it) [V]:

| off | tag | column | notes |
|---|---|---|---|
| +4 | 0 | Name | the key of `CreateItemByName` |
| +8 | 1 | Type | `wand` -> the shop generator skips the proto (`GenerateItems`); vanilla quick items: `wand`, `scroll` (potions), `dangersensor` |
| +0xc | 2 | TypeID | weapon kind / armor slot (table above) |
| +0x10 | 3 | M.Type | material Type accepted; `none` (case-insensitive) = no material (`GenerateItems`) |
| +0x14..+0x1c | 4..6 | Unk4, TTI, TTI2 | +0x18 (TTI) is the two-digit **model number** of the figure parts. Weapon parts are `rh3.sword%.2d` and the like (section 4). Armour parts are `<part>.armor%.2d` (`UnitProto::BuildModelPartNames` 0x535CB0) [V]. +0x14 and +0x1c are not read here |
| +0x20 | - | CStringArray | runtime only. Slot 18 of the item returns `[0]` |
| +0x34 | 7 | Price | |
| +0x38 | 8 | Weight | |
| +0x3c | 9 | Size | |
| +0x40 | 10 | Mana | |
| +0x44 | 11 | Slots | complexity (int) |
| +0x48 | 12 | Durability | |
| +0x4c | 13 | Components | materials consumed by construction / returned by deconstruction |
| +0x50 | - | CStringArray | runtime only |
| +0x64 | 14 | Shop 1..5 | shop bits |
| +0x68 | 15 | Dec. | byte, deconstructable (`Item_IsUsable`) |

Nothing fills the two runtime CStringArrays at `+0x20` and `+0x50` [V]. The only typed accesses are the proto
constructors (0x6A63B0, `CItemConstructor::ApplyProto` 0x6A5D60), the copy (0x6A8F20 `CStringArray::Copy`) and the destructors. No
code calls `Add` or `SetAtGrow` on either array. So item slot 18 (`GetProtoText0`) gives "" for armor, because it checks
the count. For weapons it gives element 0 of an empty array, because `CItemWeapon::GetProtoText0` 0x6A0F70 does not check.
The arrays are a leftover of an unused feature.

The fields of each table follow the base. The Ghidra decompiles index them as `this[1].field_xx`, because the structs
are declared too short [V]:

| record | off | tag | column |
|---|---|---|---|
| WeaponProto 0xb4 | +0x6c | 0x15 | Actions (attack frames: period = this x 15 / action speed) |
| | +0x70 float[2] | 0x16 | Unk22 |
| | +0x78 byte[3] | 0x1b | Unk27 |
| | +0x7b byte[8] | 0x1c | Unk28: +0x7b melee skill bonus, +0x7c archery, +0x7d.. attribute bonuses (combat.md) |
| | +0x84 / +0x88 | 0x1d / 0x1e | Attack / Defence modifier (client AttackParams[6] / [7]) |
| | +0x8c | 0x17 | Range -> `CItemWeapon +0x58` (not scaled; 0 for many melee rows) |
| | +0x90 / +0x94 | 0x18 / 0x19 | D.Min / D.Max; **the code uses D.Max as the spread** (max = min + D.Max) |
| | +0x98 float[7] | 0x1a | damage proportions |
| ArmorProto 200 | +0x6c | 0x15[0] | M. Absorb. (factor of the main values) |
| | +0x70 float[7] | 0x15[1..7] | main values -> `CItemArmor +0x4c` |
| | +0x8c | 0x15[8] | flags (Unk21-8), ORed with material +0x48 |
| | +0x90 | 0x16[0] | A. Absorb. |
| | +0x94 float[7] | 0x16[1..7] | additional values -> `CItemArmor +0x68` |
| | +0xb0 | 0x16[8] | flags (Unk22-8) |
| | +0xb4 byte | 0x17 | Apply Wounds |
| | +0xb8 | 0x18 | Wear Order (`ArmorProto_GetWearOrder` 0x6A3200) |
| | +0xbc byte[3], +0xbf byte[8] | 0x19, 0x1a | Unk25 / Unk26 |
| QuickProto 0x8c | +0x6c | 0x15 | ItemID = subtype (2 / 5 / 8) |
| | +0x70 | 0x16 | GD Level -> `CItemQuick +0x4c` (icon variant) |
| | +0x74 | 0x17 | Damage |
| | +0x78 | 0x18 | Unk24 |
| | +0x7c CString | 0x19 | Spell: created and embedded for subtype 8 protos (spell containers) |
| | +0x80 byte[3], +0x83 byte[8] | 0x1a, 0x1b | science / stealing modifiers (never written by DBEditor), Unk27 |
| QuestProto 0x7c | +0x6c | 0x15 | ScriptID -> `CItemQuest +0x4c` |
| | +0x70 vector<CString> | 0x16 | Zones (`FilterQuestItems` keeps the item only in a listed zone) |
| LootProto 0x78 | +0x6c / +0x70 / +0x74 | 0x15 / 0x16 / 0x17 | category / referenced table / row |

The name lookups [I: from the hash helpers that each one calls, and the fill order in `ItemsDb::Load`]:

- `StrHashTable_LookupId` 0x4AB720: the weapon map.
- `LookupId2` 0x4AB820: the armor map.
- `0x613820`: the quick map (`g_0x7C8744`).
- `ItemsDb_FindLootProtoByName` 0x6AD580: the loot map.
- `0x69D380`: the quest map.
- `0x69D290`: the material map.

The helpers on the item side that index by id:

- `ItemId_GetProto` 0x6A2D40.
- `CItem::GetProtoRecord` 0x6A0110: any kind, chosen by `+0x10`.
- `CItem::GetProtoSubtype` 0x6A4230: proto `+0x6c` of any kind.
- `CItemArmor::GetArmorType` 0x6A39E0: it reads the **armor** table, whatever the item is.

## 3. Building an item: CItemConstructor and the formulas

`CItemConstructor` has the vtable 0x744020, the typeId 0x1c and a size of 0x34 bytes. One sits at `CWorld +0x58` and one
at `CParty +0x20`. Its fields [V]:

| off | field |
|---|---|
| +8 | bit 3 is set while an item is built |
| +0x1c | manager |
| +0x20 | material |
| +0x24 | proto |
| +0x28 | the item |
| +0x2c | spell to embed |
| +0x30 | count |

Every creator follows these steps:

1. `SetManager(mgr)`.
2. `BeginCreateItem(kind, id)` 0x6A5C50. It calls `mgr->vt[23] CreateObject(kind, id)` and sets count = 1.
3. `SetProto`, `SetMaterial`, `SetSpell`.
4. `FinishItem` 0x6A5CF0. It calls `ApplyProto`. On failure it releases the item and returns 0.
5. `SetManager(0)`.

`ApplyProto` 0x6A5D60 [V] fails for a weapon or armor without a material. Otherwise it builds a temporary record T of the
proto's size. P is the proto and M the material:

| T field | with a material | without |
|---|---|---|
| Price +0x34 | `P.Price + P.Components * M.Price` | P.Price |
| Weight +0x38 | `P.Weight * M.Weight` | |
| Size +0x3c | P.Size | |
| Mana +0x40 | `P.Mana + M.Mana` | |
| Slots +0x44 | `P.Slots + M.Slots` (int) | |
| Durability +0x48 | `P.Durability * M.Durability` | |
| Components +0x4c | P.Components | |
| weapon Range +0x8c | P.Range | |
| weapon D.Min / D.Max +0x90 / +0x94 | `P * M.Damage` (both) | |
| armor flags +0x8c / +0xb0 | `P \| M.flags(+0x48)` | |
| armor main[k] +0x70 | `P.main[k] * M.Absorb[k] * P.MAbsorb(+0x6c)` | |
| armor add[k] +0x94 | `P.add[k] * M.Absorb[k] * P.AAbsorb(+0x90)` | |
| quick +0x70, quest +0x6c, loot +0x6c/+0x70 | copied; loot category 1 with a material: `+0x74 = M.ID` | |

After the table:

- `ApplyProto` calls `item->vt[13] InitFromProto(T)`.
- A quick proto with ItemID 8 (spell container) gets the spell named in P `+0x7c` (`CSpellManager::CreateSpellByName`).
  The spell is attached **without** a price (`SetSpellNoPrice` 0x6A0520).
- Any other item gets the constructor's `+0x2c` spell through `CItem::SetSpell` 0x6A04D0. This adds the spell's price:
  `+0x38 += spell +0x48`.
- Then `item +0x18 = row << 16 | M.ID` (the low word is 0 without a material) and `+0x48 = count`.

`CItem::InitFromProto` 0x6A0490 sets these fields:

- `+0x20 = +0x24 = T.Durability`, `+0x28 = +0x2c = T.Mana`, `+0x30 = 0.001`.
- `+0x34 = T.Weight`, `+0x38 = T.Price`, `+0x3c = T.Size`, `+0x40 = T.Slots`.
- The weapon also sets `+0x58 = Range`, `+0x50 = D.Min` and `+0x54 = D.Max` (the spread).
- The armor copies the two sets of 7 floats.
- Quick and spell: `+0x4c = GD Level`. Quest: `+0x4c = ScriptID`. Loot: `+0x4c..+0x54`.

This was checked on `Universal-Mod/mp/1.mp`, decoded offline. A weapon with row 42 and material 16 has durability 71400,
mana 66, weight 6, price 2616, size 900 and slots 18. These are exactly the products above. The battle axe with an
attached spell has the price 6404500. That is the base price plus the spell price (the addition in `SetSpell`).

`CItemManager::CreateItemByName` 0x6AC970 [V] parses `"name.material[x]"`:

1. The text from the first `[` is split off and trimmed of `[`, `]` and blanks. This is `x`.
2. The rest is right-trimmed, split on `.` and **lower-cased**. The helper 0x700EFE is named `CString::MakeUpper`, but it
   calls `_mbslwr` (`LCMAP_LOWERCASE` 0x100). See "Corrections to earlier notes".
3. When the first part is `spell container`, `x` names a spell (`CreateSpellByName`). An unknown spell gives no item, and
   0 is returned. Otherwise the item is `CreateItem(0x3008, row of "spell container", 0, -1)` plus `CItem::SetSpell` (the
   price is added).
4. Any other first part is looked up in the weapon, armor, quick, loot and quest maps, in that order. When no map has it:
   `FatalError "Can't find prototype for item "%s"."`.
5. The world's constructor runs `BeginCreateItem(proto->GetItemKind(), -1)`, `SetProto` and `SetMaterial`. The material
   is the lookup of the second part in the material map. It is 0 when the part is absent or unknown.
6. A non-empty `x` is the **count** (`atol`, into constructor `+0x30`) when the proto is the loot row named `material`.
   Otherwise `x` is a **spell name** to embed. An unknown spell name silently gives no spell.
7. When `FinishItem` fails (a weapon or armour without a valid material): `FatalError "Can't create item "%s". Check
   shape and material names"`.
8. For a category-2 loot item (a blueprint), the second part names what the blueprint makes. Its row goes to `+0x54`. The
   table `+0x50` selects the map: 0 weapon, 1 armor, 2 quick, 3 spell proto (`g_0x7C851C`), 4 perk (`g_0x7C853C`). An
   unknown name gives -1. The lookups work like `operator[]`, so an unknown name also inserts an empty map entry.

`CItemManager::CreateItem` 0x6AD000 (kind, proto row, material row, id) picks the record by kind. It uses the quick table
for 0x3008 too. It uses the material for weapons and armors only. `CreateSpellContainer` 0x6AD1E0 is
`CreateItem(0x3008, row of "spell container", 0, -1)` plus `SetSpell`.

**Cloning** [V, machine code 0x594CE0]. `CWorldServer::CloneItem` makes the clone with
`CItemManager::CreateItem(kind +0x10, id +0x18 split in high / low word, -1)` and the source's `vt[15] CloneInto`. Then
it sets the clone's current mana `+0x28` to the source's. When the source's `manaMax +0x2C` is above that mana, the clone
is appended once to the regenerating list `+0x12E44`. `CWorldServer::TickActiveObjects` 0x58D670 ticks that list
([world-server.md](world-server.md) 4.3).

**Shortcuts on the client.** The HUD does not use the constructor. These functions work from the packed id
(`CUnitClientSpecific::GetAttackParams` 0x538960):

- `ItemId_GetDamageMin` 0x6A2A50 = `D.Min * M.Damage`.
- `ItemId_GetDamageMax` 0x6A2AE0 = `(D.Min + D.Max) * M.Damage`.
- `ItemId_GetWeight` 0x6A2BD0 = `Weight * M.Weight`.
- `ItemId_GetWeaponType` 0x6A2B80.
- `CItemWeapon::GetMainDamageType` 0x6A2C60: the first nonzero proportion.

The server reads the item fields instead (`CItemWeapon::RollDamage` 0x6A2DE0 = `+0x50 + ISAAC * +0x54`).

**Deconstruction and construction (camp mode 5)** [V]:

- `CCampScreen::DeconstructItem` 0x6129C0 clones the single item of the component party (`+0x1c0`) and removes it. It
  adds to the party:
  - an "Instruction Weapon / Armor / Quick Item" loot item with `+0x54 = item +0x18 >> 16`;
  - `Components` x `material.<name of material (+0x18 & 0xffff)>`;
  - when the item had a spell, a "spell container" with a copy of the spell.
- `CCampScreen::RefreshItemComponents` 0x612600 scans the component party for one blueprint (category 2, table 0/1/2 ->
  kind 0x3004/5/6, proto by `+0x54`), N materials of one material and an optional spell container. It builds the item
  only when `N == proto Components` and `material Type == proto M.Type` (the test ignores case).
- The fees are in [game-memory.md](../game-memory.md).

## 4. The item classes

The vtable has 22 slots. The CObject slots 0..12 are as in [hierarchy.md](hierarchy.md): 0 dtor, 2 Init, 3 Done,
4 Release, 9 Read, 10 Write, 11 ClassName, 12 GetTypeId [V].

| slot | CItem | overrides |
|---|---|---|
| 6 | `RegenMana` 0x6A0070: `+0x28 += +0x30 * +0x2c`, clamped (regen <= 0 -> full). Returns 1 when the value changed | all kinds share it |
| 9 / 10 | `Read` 0x6A0270 / `Write` 0x6A0360: the 48-byte block (section 5) | weapon + 4 floats, armor + 14 floats, quick / spell / quest + `+0x4c`, loot + 3 ints |
| 13 | `InitFromProto` 0x6A0490 | per kind (section 3) |
| 14 | `Equals` 0x69FE90: compares the kind, the id, `+0x20..+0x40` (not the count) and the spell | + the kind fields |
| 15 | `CloneInto(dst, spellMgr)` 0x69FFC0: the kinds must be the same. Copies `+0x18` and `+0x20..+0x40`. Sets `dst +0x44 = CSpell::FillFromId(spell)` (a clone of the spell) and `dst +0x48 = 1` | + the kind fields |
| 16 | `GetPrice` 0x4622F0: `+0x38` | `CItemLoot::GetPrice` 0x6A5470: the price of the record it refers to (material `+0x10`, proto `+0x34`, spell proto `+0xc`, perk `+8`) |
| 17 | `GetModelName` "" | weapon 0x6A0840 / armor 0x6A3240: `"%s_%.2d.%s.%d"` (type prefix, row, material ...) |
| 18 | `GetProtoText0` "" | weapon / armor: proto CStringArray `+0x20[0]` |
| 19 | `GetIconName` "" | weapon / armor: `"unhuma" + model name`; quick `"qitem%04d[.%s]"`; quest `"quitem%04d"`; loot `"material%04d"` / `"%s_%.2d.%d"` / `"qitem%04d"` / `"prototype%04d"` / `"modifier.."` / `"litem%04d"`; spell `"spell%04d"` |
| 20 | `GetInitIconName` "" | `"initwe%s%dweapon"`, `"initar%s%darmor"`, `"initqi%ditem"`, `"initqu%ditem"`, `"initlim%ditem"`, spell `"initqi1item"` |
| 21 | `GetStackInfo` zeros | quest: `{8, script id, 0}` |

The model name `"%s_%.2d.%s.%d"` (`WeaponProto_FormatModelName` 0x6A0BF0, `Armor_FormatModelName` 0x6A3480) is made of
[V]:

- the model plus the type prefix (`unhufe` + `ax`);
- the proto variant (`01`);
- the material code (`co`);
- the texture index (`0`).

A real file is `redress.res/unhufeax_01.co.0.mmp`.

`CItem` layout (0x4c) [V]:

| off | field | notes |
|---|---|---|
| +4 / +8 / +0xc / +0x14 | refcount, flags, object id, manager | CObject |
| +0x10 | kind | 0x3004.. |
| +0x18 | packedId | `row << 16 \| material ID` |
| +0x1c | partyLink | `PartyItemLink` (0xc bytes: vt 0x73FA88, 16-bit refcount, `+8` the item id in the party record). Set on unit items that came from a hero record. 0 otherwise |
| +0x20 / +0x24 | durability / max | worn by `Placement_Damage`. `< 1` means broken (`DropBrokenItems` 0x532AC0; `SelectWeapon` refuses such a weapon) |
| +0x28 / +0x2c | mana / max | the charge of magic items and of embedded spells (`CanAffordSpell`: `+0x28 >= spell cost +0x40`). `ConsumeItemCharge` 0x552C60 subtracts from it. It also puts the item on the server's update list `+0x12e44`, so `RegenMana` refills it |
| +0x30 | manaRegen | 0.001 of max per update |
| +0x34 | weight | summed by `CUnit::GetCarriedWeight` 0x5307B0 (UnitStats `+0x50`) and by `HeroRecord::TotalWeight` |
| +0x38 | price | |
| +0x3c | size | |
| +0x40 | slots | the complexity cap of the embedded spell (the card's "Complexity: used/max") |
| +0x44 | spell | `CSpell*`: the enchantment, the wand spell or the contained spell. `CUnit::GetItemSpell` reads it for the spell slots |
| +0x48 | count | the stack (party inventory, materials, blueprints) or the charges (wands / scrolls). `Unit_ConsumeItemCharge` 0x595020 decrements it, and also the count of the party twin |

The fields of each kind:

| class | fields |
|---|---|
| `CItemWeapon` | `+0x4c` ? (saved, never set by InitFromProto), `+0x50` damage min, `+0x54` spread, `+0x58` range |
| `CItemArmor` | `+0x4c[7]` main, `+0x68[7]` additional, `+0x84/+0x88` 0 |
| `CItemQuick` / `CItemSpell` | `+0x4c` GD level |
| `CItemQuest` | `+0x4c` script id |
| `CItemLoot` | `+0x4c` category, `+0x50` table, `+0x54` row |

`CItemWeapon +0x4c` is saved and compared, but nothing writes it after the ctor. The ctor sets -1. In 1.mp files written
by older code it is 0 [V]. It is a dead field.

`CInventory` (typeId 0x17) has no creator, and its hash set is never filled. It is a dead class in this build [V]: no
code does `new` with its vtable. This cannot be tested in the game.

**Weapon figure parts** [V]. A hand weapon is not a separate model. It is a set of parts of the unit's own figure. The
parts are named by the weapon type (proto `+0xc`) and by the proto's model number `NN = %.2d` of `+0x18`:

| type | parts |
|---|---|
| 0 sword / 1 axe / 2 dagger / 3 spear / 4 club | `rh3.swordNN` / `rh3.axeNN` / `rh3.daggerNN` / `rh3.pikeNN` / `rh3.clubNN` |
| 5 bow | `lh3.bwpartbNN`, `bwpartaNN`, `bwtetivaaNN`, `bwtetivabNN`, `quiver`, `arrows`, `rh3.arrow00` |
| 6 crossbow | `rh3.crbowNNmain`, `crbowNNpart01`, `crbowNNpart02`, `crbowNNtetiva01`, `crbowNNtetiva02`, `quiver`, `arrows` |

Two functions hold copies of the same list:

- `WeaponProto_GetFigurePartNames` 0x6A0FF0 takes a proto row and fills a CStringArray. `CUnitClientSpecific::SetWeaponFigure`
  0x535590 uses it. So does `SetWeaponPartsVisible` 0x537CB0, which toggles the part flag 0x80 on these names.
- `WeaponId_ListFigurePartNames` 0x6A1780 takes the packed id (`>> 16`) and fills a `std::vector<std::string>`.
  `UnitProto::BuildModelPartNames` 0x535CB0 uses it to add the weapon parts to the unit's skin / part list.

Both return nothing for a row out of range or a type > 6.

`CItemLoot::GetIconName` 0x6A4B90 (slot 19) [V]:

- Category 1: `material%04d`.
- Category 2 (blueprint), by the table `+0x50`:
  - 0: `%s_%.2d.%d` with the weapon type prefix (`sw ax dg sp hm bw cb`) of weapon row `+0x54`;
  - 1: the same with the armour slot prefix (`hl pl lg sh pt bt gl`);
  - 2: `qitem%04d`; 3: `prototype%04d`; 4: `modifier%04d`;
  - other tables: "".
- Any other category: `litem%04d`. The function also looks up the item's own proto by kind, but does not use it.

A blueprint whose weapon or armour row is out of range reads the type at address 0xC. The game crashes.
[item-tables.md](item-tables.md) lists it as unguarded.

## 5. Persistence: the detail block, the hero record, the party file

### The detail block of an item

`CItem::Write` 0x6A0360 writes after the 4-byte object id (the manager writes that id): `+0x18, +0x20, +0x24, +0x28,
+0x2c, +0x30, +0x34, +0x38, +0x3c, spell id (+0x44 -> +0xc, or -1), +0x48, +0x40`. That is 48 bytes. So the block holds
[V, checked on 1.mp]:

| block offset | content |
|---|---|
| +4 | id/material |
| +8 / +12 | durability / max |
| +16 / +20 | mana / max |
| +24 | 0.001 |
| +28 | weight |
| +32 | price |
| +36 | size |
| +40 | spell id |
| **+44** | **count** |
| +48 | slots |

Then each kind adds its own fields:

- Weapon: +52 `+0x4c`, +56 min, +60 spread, +64 range (68 bytes).
- Armor: 14 floats (108 bytes).
- Quick, spell container and quest: one int (56 bytes).
- Loot: category, table, row (64 bytes). The "row it makes" of a blueprint is at +60.

`CItem::Read` resolves the spell id with `CBaseManager::FindById` on the world's spell manager. So the spells must be read
first.

### HeroRecord

`HeroRecord` is 0x784 bytes [V: ctor 0x65F5F0, `Read` 0x65F9B0, `Write` 0x65FDE0]:

| off | field |
|---|---|
| +0 | CString: display name |
| +4 | CString: the hero's **key name** (the first argument of `AddHero`; mercenaries are `merc<i>`) |
| +8 | CString: the **Mask Name** of the race model, the figure stem (`unhuma` / `unhufe` ..; RaceModel `+0xe8`). `InitHeroFromProto` writes it. `SpawnPartyHeroes` uses it as the unit's model |
| +0xc | CString |
| +0x10 | CString: skin |
| +0x14 | CString: proto name |
| +0x18 | CString: copy |
| +0x1c | id = `String_HashCI(key name +4)` (-1 when the name is empty). The value is in 1e9..2e9: it is the hero unit id (`IsHeroId`) |
| +0x20 | UnitStats, 0x704 bytes |
| +0x724 | complection[3] |
| +0x730 | weapons |
| +0x740 | quick items |
| +0x750 | armor |
| +0x760 | spell containers |
| +0x770 | stance (2) |
| +0x774 | weapon slot in hand |
| +0x778 | byte |
| +0x77c | follow target id (-1) |
| +0x780 | battle button (1) |

The four item lists `+0x730..+0x760` are aligned pointer arrays {data, count, max, grow}.

The file order is the ctor order:

1. 5 strings (+0, +8, +0xc, +0x10, +0x14).
2. The id.
3. 0x704 bytes of raw stats.
4. 12 bytes.
5. 4 x (count + object ids).
6. The string +4.
7. The tail, gated by version: `+0x770`, `+0x774`, the byte, `+0x77c`, `+0x780` and the string `+0x18`, for stream
   versions > 0x50 / 0x5a / 0x60 / 0x6a.

`HeroRecord::Add*` (0x6608D0 weapons, 0x660AB0 quick, 0x660C90 armor, 0x660E70 spells) clone the item before they store
it. They use `CItem::Clone` 0x69FF70 (the item manager's `vt[23]` plus `CloneInto`).

### CParty and the .mp file

`CParty` is 0x70 bytes, typeId 9 [V]. Its vtable 0x743000 has the CWorld container slots 13..26: 16 item constructor
`+0x20`, 17 spell constructor `+0x28`, 18 item manager `+0x1c`, 22 spell manager `+0x24`, 24 `CloneItem` (shared with
CWorldClient).

| off | field |
|---|---|
| +0x2c | hero CArray (`+0x30` records, `+0x34` count) |
| +0x40 | items (`+0x44` count) |
| +0x50 | money |
| +0x54 | variables (string -> float) |
| +0x68 | zone name |
| +0x6c | u32 |

The methods:

- `Init` 0x6614F0 creates the four managers.
- `Clear` 0x661700 empties everything.
- `AddItem` 0x661DB0 (item, keepCount, merge). The count is `item +0x48` or 1. The item merges into an `Equals` match, or
  it is cloned (`vt[24]`).
- `RemoveItem` 0x661F30 (item, all) decrements the stack or releases the item.

`CParty::Read` 0x6618C0 and `Write` 0x661C10 handle the `.mp` body of [mp-format.md](../file-formats/mp-format.md). The
order is:

1. The zone string and a u32.
2. The headers of the item manager and the spell manager (`{id, kind, u16 material, u16 row}`).
3. Their detail blocks (`CBaseManager::ReadObjects`). Each list ends with 0xFFFFFADF 00.
4. The backpack count and the ids.
5. The member count and one `HeroRecord` per member.
6. The variables, when asked for.
7. The money as `a ^ b`. b is random on every write. The XOR is used only for stream versions > 0x6b.

The files:

- `PartySlot::SaveToFile` 0x662AC0 writes the party through `temp.mp` and `MoveFileA`.
- `CParty::LoadMp` 0x662DD0 reads a file.
- `PartyStore::LoadAll` 0x662FB0 lists `dir\*.mp`. It keeps the parties with 1 hero as 0x74-byte slots (`CParty` + file
  name).
- The campaign save embeds the same stream (`CParty::ArchiveMp` 0x6617F0). `CParty::Assign` and `CopyCtor` make deep
  copies through it.

### Hero creation

`CParty::AddHero` 0x6628D0 (key name, proto, display name) calls `InitHeroFromProto` 0x6621F0. That function:

- sets `+8` to the Mask Name of the race model;
- takes the stats from the proto;
- calls `Units_GetProtoEquipment` 0x5143E0: armor list `+0x10c` -> `+0x750`, weapon `+0x118` / `+0x11c` -> `+0x730`,
  spells `+0x100` -> `+0x760`.

`ApplyHeroKit` 0x6625B0 replaces the weapons and spells from the NPC record of units.udb. That record is `HeroKit` (0x60
bytes): `+0x30` weapons, `+0x3c` quick items, `+0x48` spells, `+0x54` experience, `+0x58` money.

### Unit <-> record

- `CWorldServer::StorePartyFromUnits` 0x590C70 copies the unit into the record. Weapon slots go to `+0x730`, armor to
  `+0x750`, quick items (count kept) to `+0x740`, spell slots to `+0x760`. Each unit item gets a `PartyItemLink`. The
  stats are copied out.
- `CWorldClient::CreateHeroUnits` 0x566F70 copies the record into the unit. `+0x730` goes through `AddWeaponSlotItem`
  plus `SelectWeapon(0)`, `+0x750` through `EquipArmor`, `+0x740` through `AddQuickSlotItem`. The spell slots are not
  copied: a client hero reads them from the record.
- `CWorldServer::DetachHeroes` 0x58FD90 stores `+0x770 / +0x774 / +0x780` from the unit.
- **On the client**, `CUnit::GetWeaponSlotItem` 0x5318B0, `GetQuickSlotItem` 0x531920, `GetSpellSlotItem` 0x5319A0 and
  `GetItemSpell` 0x531A10 return the arrays of the party record when the unit's specific typeId is 0x3d (client hero).
  There the record is the source of truth [V].
- On the server, `CWorldServer::SpawnPartyHeroes` 0x58EF20 clones every belt (quick) item of the record before
  `AddQuickSlotItem`. The clone's charge is refilled (`clone +0x28 = +0x2c`). So wands and other belt items charged with
  mana come back full on every zone entry [V].
- `CWorldServer::GiveExperience` 0x5911C0 adds a hero's share to the matching `HeroRecord` stats (`+0x20`, by unit id),
  and also to the live unit.
- The money of a briefing goes to `CParty +0x50`.

### Network

- `CPlayerServer::SendMsg05_06_Items` 0x66E7D0 (slot 17, called from `CPlayer::AddItems` 0x665470) sends opcode 5 with a
  blob: first the spells, then the items (`ObjList_WriteStream`). Then it sends opcode 6 with the money (u32), a byte and
  the item ids, ending with -1.
- `CPlayerClient::OnMsg06_AddItems` 0x669490 resolves the ids in the client item manager `g_0x7AF60C`.
  `CWorldClient::ReadSpellsAndItems` 0x567A60 fills that manager from opcode 5.
- Opcodes 0x80 / 0x83 (server) and 0x50 (client) carry a whole party through `CParty::Write`.
- Units replicate their slot ids in net section 5 (`CUnit::WriteNetState`, [combat.md](combat.md) 8).
  `CUnitClientSpecific::SetEquipment` and `SetWeapons` rebuild the figures from the ids.

## 6. Inventory and equipment on the unit

The item fields of `CUnit`:

| off | field |
|---|---|
| +0x26c | the weapon slot in hand (`+0x270`: the wanted slot) |
| +0x440[4] | weapon slots |
| +0x450[4] | quick slots |
| +0x460[8] | spell slots |
| +0x480[7] | armor, indexed by `GetArmorType` |
| +0x4a0[] | extra items (`+0x4a4` count): quest items given to the unit. `PopRandomQuickItem` 0x531400 pops them first |

The methods:

- `AddWeaponSlotItem` 0x531070, `AddQuickSlotItem` 0x531180 and `AddSpellSlotItem` 0x531820 take the first free slot.
  They return 1 when the item is already there and -1 when the slots are full.
- `ClearWeaponSlot` and `ClearQuickSlot` release one slot.
- `EquipArmor` 0x530730 works only with durability >= 1. It replaces `+0x480[type]` and tells the specific object
  (`vt[26]` Equip). On the client this sets the figure and the textures. On the server it is the
  `UnitStats_AddArmorModifiers` preview. It also marks net section 5.
- `UnequipArmor` 0x530840 (`vt[27]`, net sections 5 + 4).
- `DropAllItems` 0x5315B0 clears everything.
- `CUnitServer::SelectWeapon` 0x553610 (slot 25) accepts a slot whose item has durability. It sets `+0x26c = +0x270`. For
  player units it rebuilds the AI spell infos. It calls `CUnitServer::RebuildEquipmentLists` 0x5528F0: only the weapon in
  hand stays attached, and the passive spell list `+0x920` is rebuilt from the items whose spell has the flag 0x20000.
  The client asks for a weapon through `CPlayerServer::OnMsg_UnitByte` -> `RequestWeapon` 0x5552E0. That sets `+0x270`,
  and `TickState` switches.

Other rules [V]:

- The carried weight is the sum of `+0x34` over the 23 slots (`GetCarriedWeight`). UnitStats caps it by
  `str * 12 * (1 + lift)`.
- There are no two-handed or shield rules in this code. The only exclusive rule is one armor per type.
- The quick slots are also the belt. `CUnit::QuickItemUsability` 0x52F8B0 returns 3 for an item that is not a magic quick
  item (subtype 5 / 8), 1 for subtype 5 without mana >= spell cost, and 0 when the item is usable.
- For the spell slots, `SpellUsability` 0x52F820 returns 3 when empty, 4 when silenced, and 1 when mana
  `+0x182 < cost * 25/int`.

**Durability wear** [V]:

- Armor wears through `Unit_DamageArmorSlots` 0x525720. This is for heroes only. It damages the items that cover the hit
  location at the tier (tables 0x73E09C / 0x73E0A0 / 0x73E0A4), with `Placement_Damage` and the messages 0x23 damaged /
  0x25 broken.
- Weapons wear by the damage absorbed ([combat.md](combat.md) 6).
- `DropBrokenItems` 0x532AC0 moves the hero's items with durability `< 1` into the player's loose list
  (`CPlayer::AddItems`). It shifts the weapon slots down and selects again (-1).
- Repair costs the camp mode 8 price (`GetItemPrice`) and sets `+0x20 = +0x24`.

**Loot** [V]. `CWorldServer::LootUnit` 0x5942D0 (unit, player) works on a corpse. For the host,
`LootAllDeadUnits` 0x593D60 does it. `CHoover::CollectUnitLoot` 0x461CB0 does the work:

1. It creates the drop list of the prototype (`UnitProto +0xe8` names, `CreateItemByName`). The new items go into both
   output lists. The 5th argument is not used.
2. It rolls the money twice: for (`+0xd0`, `+0xd4`) and for (`+0xe0`, `+0xe4`). Each amount is
   `amount = min < max ? ISAAC-based value in min..max : round(min)`. Each amount is added when the CRT roll
   `(rand() * 100 / 0x7FFF) % 100 + 1 <=` its chance (`+0xc8` / `+0xd8`, floats). The sum is clamped to >= 0.
3. It takes the quick slots and the `+0x4a0` extras of every unit. For hero ids it takes the armor and weapon slots too.
4. It sets the flag 0x100000.

Then, in a lobby game, the host player gets the quest items (typeId 0x14) first. `player +0xc0 += money` and
`CPlayer::AddItems(player, items, 0)` follow. A unit that already has the flag 0x20000000 gives its stored loot record
instead (`+0x12e64` list: unit id, lobby index, money, item ids).

The pick-up order itself goes `QueueOrderInteract*` ([combat.md](combat.md) 3) -> `ExecuteInteraction` 0x54F000 ->
`CPlayerServer::OnMsg36_Interact` 0x670310. Items never lie on the ground as objects. They go straight to
`CPlayer +0xe4`. At zone changes, `GivePartyItemsToPlayer` 0x590460 and `MoveTrackedItemsToParty` 0x590160 move them
between that list and the party backpack.

**The camp** [V]:

- `CCampScreen::PutOnItem` 0x60FCA0 moves a party item into the hero record and calls `CParty::RemoveItem` on it. The
  limits: weapons max 4, quick max 4, spells max 8. Armor replaces the armor of the same type and calls `EquipArmor` on
  the live unit.
- `UnequipItem` 0x60FE40 does the reverse. `CParty::AddItem(.., 0, 1)` merges stacks.
- `CanDropItem` 0x6100E0 is the acceptance rule of each mode:
  - mode 0: weapons, armor, quick items; broken ones not from the party;
  - modes 2 / 3: spell items and blueprints;
  - mode 4 (trade): no quest items and no spells;
  - mode 5 (constructor): one blueprint or usable item, materials of one kind.
- `ApplyWeaponSlots` 0x60F9E0 and `CCampScreen2::StoreWeaponSlots` write `+0x730` back into the unit.
- The shop stock is in section 7.

## 7. The shops (CGSPlayer, ShopStock)

### The merchant and its stock

Each `CGSPlayer` is a merchant [V]. There are five in single player (indices 1..5) and four in multiplayer (1 / 3 / 4 /
5). The nine price factors are at `+0x10..+0x30` ([ui-screens.md](ui-screens.md) "The merchants' price factors").

- It owns two parties used as stock: `+0x3c` the item shop, `+0xac` the spell shop.
- It owns two `ShopStock` objects (0xb8 bytes) at `+0x11c` and `+0x1d4`. `ShopStock +0` is the stock party (`+0x3c` or
  `+0xac`). The ctor is 0x4A66C0.
- `ShopStock +8` holds the armour protos. `ItemsDb_ListArmorNames` feeds it, and it goes to `GenerateArmors`. `+0x14`
  holds the weapon protos, fed by the weapon list. The adders are `ShopStock::AddArmorProto` 0x699080 and
  `AddWeaponProto` 0x6990E0 [V].

`InitAllowedLists` 0x4A7080 fills the two stocks from the databases:

- the weapon, armor and quick protos whose Shop bits `+0x64` have the bit `(player index + 8 - 1)`;
- the materials (bits `+0x4c`), with the range 20..50;
- the spell protos (mask `+0x80`) and the perks (mask `+0x20`), into both stocks.

`SetShopLimits` 0x4A6DC0 stores two float[8]: complexity caps per school.

`GenerateItemShop` 0x4A6DF0 regenerates the item stock (when `+0xc` is set):

- `RollMaterialStock`: stock = rand(min..max) per material.
- `GenerateWeapons`, `GenerateArmors` and `GenerateQuickItems`: 40..50 each.
- 1..3 blueprints per allowed proto (`AddWeaponInstructions` and the like).
- `AddMaterials`: 20..50.

`GenerateSpellShop` 0x4A6F60 makes 40..50 spell containers (`AddSpellContainers`), 1..3 spell blueprints ("prototype")
and 20..50 runes.

### Saving the allowed lists

The allowed lists travel with the merchant (`CGSPlayer::Serialize` 0x4A6C40, tag 5, after the two stock parties).
`ShopStock::Write` 0x69BAC0 and `ShopStock::Read` 0x69B5B0 store each list as a count plus names:

| off | list |
|---|---|
| +8 | armour protos |
| +0x14 | weapon protos |
| +0x20 | quick protos |
| +0x2c | materials (name + min, max, stock dwords) |
| +0x38 | spell protos |
| +0x44 | perks |

When reading [V]:

- The item and material names are lower-cased (0x700EFE) before the map lookups. The spell and perk names are not
  lower-cased.
- In the armour, weapon, quick, spell and perk lists, unknown names are dropped silently and duplicates are skipped.
- The materials are different. Their record is pushed with no null test and no duplicate test. So an unknown material
  name leaves a record with a null material, and `GenerateItems` dereferences it (bug candidate).
- The two CParty calls at the start (vt[22] GetSpellManager, vt[18] GetItemManager) discard their results.

### ShopStock::GenerateItems

`ShopStock::GenerateItems` 0x69AE20 takes (proto vector, min, max, out, kind). The kind is 0 weapons, 1 armours or 2
quick items. The callers are `GenerateWeapons` 0x69B570, `GenerateArmors` 0x69B550 and `GenerateQuickItems` 0x69B590 [V].

1. **Spell filters.** `SelectSpellFilters` with S_Weapons (kind 0; also kind 3, which is never passed) or S_Armors (kind
   1). None for quick items.
2. **How many.** `n = min + (rand() * (max - min + 1) / 0x7FFF) % (max - min + 1)`. n = max when min >= max.
3. **Which protos.** When n < the number of protos, the stock's own proto vector is shuffled **in place**
   (`random_shuffle`), and the first n are taken. Otherwise all are taken.
4. **No wands.** Protos whose **Type is `wand`** are skipped after the pick. They still use up one of the n. So wands are
   never generated; only their blueprints are sold.
5. **The material**, when the proto's M.Type is not `none` (the test ignores case):
   - The candidates are the stock entries (0x10 bytes: `{material*, type name, ?, stock}`) whose type equals M.Type and
     whose stock >= proto Components, in stock order.
   - The first candidate that passes a price test wins. Let p be the material price and P the proto price, with
     `a = P/7` and `b = P/5`. The chance is `c = ftol(|(p - a) / (a - b)| * 100)` when `2a - b <= p <= b`, and 10
     otherwise. A candidate passes when `(rand() * 100 / 0x7FFF) % 100 + 1 < c`. So the real chance is `c - 1` %.
   - When no candidate passes, the candidates are shuffled and the first one is taken.
   - When there is no candidate at all, the function calls `Cancel` and makes no item.
   - The winner's stock -= Components.
   - M.Type `none` means no material.
6. **A spell**, for weapons and armours only (kinds 0 / 1 / 3). With the probability 50/101 (`ISAAC % 101 < 50`):
   `GetSlotsAndMana` 0x6A6480, then `GenerateSpells(limits = item slots for all 8 schools, 0)`. One spell is drawn
   (`ISAAC % count`). It is embedded only if its mana cost `+0x40 <= item mana`. There is no retry. The other generated
   spells are released.
7. **The item** is built (`FinishItem`). Its refcount goes up by one (refcount++), and it is appended to the out list.
8. **Stack count.** A quick item of subtype 8 (the potions) gets a **stack count** `20 + (rand() * 30 / 0x7FFF) % 30` =
   20..49.

A weapon or armour proto with M.Type `none` would make `FinishItem` fail. The next line (`item +4 += 1`) would then
dereference 0. No vanilla row does that [V, data].

### ShopStock::GenerateSpells

`GenerateSpells(out, float limits[8], skipPercent)` 0x69A780 [V] walks the selected S_* filter records. The filter has a
hash at `+0x50`. A record holds: `+0` the spell name, `+0xc` the names of the mandatory runes, `+0x18` the optional ones,
`+0x24` the repeat rune.

It works on each record with `ISAAC % 101 >= skipPercent`. skipPercent is 0 from `GenerateItems` and 50 from
`AddSpellContainers`. For such a record:

1. It finds the spell proto by name.
2. The complexity starts at proto `+0x44`. The limit is `round(limits[proto school +0x14])`.
3. Every mandatory rune is added without a limit test: complexity += perk `+0x18`, and a running cost += perk `+0x10`.
4. If the complexity now exceeds the limit (or there are 9+ runes), **no spell** is made for this record.
5. Otherwise each optional rune with `ISAAC % 101 > 49` (50/101) is added when it still fits, while there are fewer than
   8 runes.
6. Then the repeat rune is added while it fits and there are fewer than 8 runes. A rune of the letter `m` (perk `+4`)
   also adds `perk +0x14 * proto +0x18` to the cost. It stops the repeats once the cost is <= proto `+0x18`.
7. `CSpellManager::CreateSpellWithPerks(proto, runes)` makes the spell, and it goes to the out list. The spell side is in
   [spells.md](spells.md).

### 7.1 Item texts: `CTextManager::GetItemTexts` 0x4E0150 [V]

`CTextManager::GetItemTexts` takes `(item, out name, out description, out category)`. It first empties the three outs.
Then:

1. It builds a key and opens the texts.res **entry** of that name in the loaded text archives
   (`TextArchiveList::OpenFile` 0x4DEBC0). Each text is its own entry.
2. The first line of the entry is the **name**. The rest, up to `#`, is the **description**.
3. The **category** is the text of a fixed key (`GetString`).

In a key, every proto or material name has its spaces replaced by `_` and is **lower-cased** by the code. (0x700EFE, the
misnamed `CString::MakeUpper`, is really `MakeLower`. See "Corrections to earlier notes".) The spell and modifier names
(0x3007 blueprints 3 / 4, and 0x3008) are used as stored, with no `_` and no lower-case folding. The lookup ignores case,
because the shipped texts are written `WEAPON Axe Adamantium`, `QITEM Large_Potion_1`, `ARMOR ...`. texts.res has 172
WEAPON, 548 armor, 41 QITEM, 200 INSTR, 105 LITEM, 33 MATERIAL, 24 MODIFIER, 71 QUESTITEM and 31 SPELL entries.

The key depends on the item kind (`+0x10`). For 0x3007, `+0x4C` picks loot / material / blueprint (0 / 1 / 2), and `+0x50`
picks the target of a blueprint (0 weapon .. 4 modifier):

| kind | section key | category key |
|---|---|---|
| 0x3004 weapon | `weapon <PROTO> <MATERIAL>` | `item_weapon` |
| 0x3005 armor | `armor <PROTO> <MATERIAL>` | `item_armor_upper` (armor type 0..2) / `item_armor_lower` (3..) |
| 0x3006 quick, proto spell field "none" | `qitem <PROTO>` | `item_potion` |
| 0x3006 other quick (wands, scrolls) | `qitem <PROTO> <MATERIAL>`, then ": <spell name>" from `spell <SPELL>` is appended to the name (`Unknown` without a spell) | `item_wand` |
| loot | `litem <NAME>` | `item_loot` |
| material | `material <MATERIAL>` | `item_material` |
| blueprint ("instr"), by its target | weapon / armor / quick: `instr <PROTO>`; spell: `spell <SPELL>`; modifier: `modifier <NAME>` | `item_weapon_shape`, `item_armor_shape_upper / lower`, `item_wand_shape`, `item_prototype`, `item_modifier` |
| 0x3008 spell (needs the spell `+0x44`) | `spell <SPELL>` | `item_spell` |
| 0x3009 quest | `questitem <NAME>` | `item_quest` |

A missing entry leaves the name and the description empty. There is no fallback text. The category is filled for every
kind in the table.

## 8. Function index

Some names in this table are older than the names in `functions.tsv`. Where they differ, the name in `functions.tsv` is
given first and the old name follows as "was".

| addr | name | one line |
|---|---|---|
| 0x461CB0 | CHoover::CollectUnitLoot | drops + money of a corpse into lists, flags it looted |
| 0x4622F0 | CItem::GetPrice | slot 16: +0x38 |
| 0x4A6DF0 / 0x4A6F60 | CGSPlayer::GenerateItemShop / GenerateSpellShop | regenerate the two shop parties |
| 0x4A7080 | CGSPlayer::InitAllowedLists | protos / materials / spells / perks with the player's shop bit |
| 0x5318B0 / 0x531920 / 0x5319A0 | CUnit::GetWeaponSlotItem / GetQuickSlotItem / GetSpellSlotItem | slot getters (client heroes: the party record) |
| 0x531070 / 0x531180 / 0x531820 | CUnit::AddWeaponSlotItem / AddQuickSlotItem / AddSpellSlotItem | first free slot |
| 0x530730 / 0x530840 | CUnit::EquipArmor / UnequipArmor | +0x480[type], specific vt[26] / vt[27] |
| 0x5307B0 | CUnit::GetCarriedWeight | sum of +0x34 over the 23 slots |
| 0x532AC0 | CUnit::DropBrokenItems | durability < 1 -> the player's loose list |
| 0x553610 / 0x5528F0 | CUnitServer::SelectWeapon / RebuildEquipmentLists (was DropOtherWeapons) | weapon in hand = slot index |
| 0x552C60 / 0x595020 | CUnitServer::ConsumeItemCharge / Unit_ConsumeItemCharge | mana / count down, party twin updated |
| 0x55E940 / 0x594CE0 | CWorld::CloneItem / CWorldServer::CloneItem | slot 24: CreateItem + CloneInto |
| 0x566F70 | CWorldClient::CreateHeroUnits | hero record -> unit slots |
| 0x590C70 | CWorldServer::StorePartyFromUnits | unit slots -> hero record (+ PartyItemLink) |
| 0x5942D0 / 0x58FBF0 / 0x590460 | CWorldServer::LootUnit / GiveItemsToPlayer / GivePartyItemsToPlayer | loot and hand-over |
| 0x5EE0B0 / 0x5EE110 / 0x5EE0D0 / 0x5EE130 | Item_IsSpellContainer / IsLootCat1 / IsLootCat2Sub0to2 / IsUsable | item predicates of the camp |
| 0x60FAB0 | CCampScreen::GetItemPrice | price x mode coefficient (game-memory.md) |
| 0x60FCA0 / 0x60FE40 | CCampScreen::PutOnItem / UnequipItem | party <-> hero record |
| 0x6100E0 | CCampScreen::CanDropItem | per-mode acceptance |
| 0x6129C0 / 0x612600 | CCampScreen::DeconstructItem / RefreshItemComponents (was CCampItemConstr::Deconstruct / TryConstruct) | blueprint + materials <-> item |
| 0x65F5F0 / 0x65F9B0 / 0x65FDE0 | HeroRecord::ctor / Read / Write | the 0x784 record and its file form |
| 0x6608D0 / 0x660AB0 / 0x660C90 / 0x660E70 | HeroRecord::AddWeapon / AddQuickItem / AddArmor / AddSpellItem | clone into +0x730 / +0x740 / +0x750 / +0x760 |
| 0x661050 / 0x6614F0 / 0x661700 | CParty::ctor / Init / Clear | layout, managers, reset |
| 0x661DB0 / 0x661F30 | CParty::AddItem / RemoveItem | backpack stacks |
| 0x6618C0 / 0x661C10 | CParty::Read / Write | the .mp body |
| 0x6621F0 / 0x6625B0 / 0x6628D0 | CParty::InitHeroFromProto / ApplyHeroKit / AddHero | hero creation |
| 0x662AC0 / 0x662DD0 / 0x662FB0 | PartySlot::SaveToFile / CParty::LoadMp / PartyStore::LoadAll | the mp folder |
| 0x665470 | CPlayer::AddItems | loose list +0xe4 + SendItems |
| 0x66E7D0 / 0x669490 | CPlayerServer::SendMsg05_06_Items / CPlayerClient::OnMsg06_AddItems (was CPlayerServer::SendItems / CPlayerClient::OnMsg_AddItems) | opcodes 5 + 6 |
| 0x69A480 / 0x69A780 / 0x69AE20 | ShopStock::SelectSpellFilters / GenerateSpells / GenerateItems | the stock generator |
| 0x69B5B0 / 0x69BAC0 | ShopStock::Read / Write | the allowed lists in `CGSPlayer::Serialize` (were CItemConstructor::LoadState / DwordVector_Serialize_69BAC0) |
| 0x69F620 / 0x69F700 / 0x69F800 / 0x69F8C0 / 0x69F940 / 0x69F9C0 / 0x69FA90 | ItemMaterial / ItemProtoBase / WeaponProto / ArmorProto / QuickProto / QuestProto / LootProto ::SerializeFields | items.idb tags |
| 0x69FCA0 / 0x69FE90 / 0x69FF70 / 0x69FFC0 | CItem::ctor / Equals / Clone / CloneInto | base object |
| 0x6A0070 / 0x6A0270 / 0x6A0360 / 0x6A0490 | CItem::RegenMana / Read / Write / InitFromProto | base slots 6 / 9 / 10 / 13 |
| 0x6A04D0 / 0x6A0520 | CItem::SetSpell / SetSpellNoPrice | embedded spell |
| 0x6A0110 / 0x6A4230 / 0x6A39E0 / 0x6A31A0 | CItem::GetProtoRecord / GetProtoSubtype / CItemArmor::GetArmorType / GetArmorTier | proto lookups by id |
| 0x6A0660 / 0x6A3070 / 0x6A3BE0 / 0x6A44D0 / 0x6A4AB0 | CItemWeapon / CItemArmor / CItemQuick / CItemQuest / CItemLoot ::InitFromProto | kind fields |
| 0x6A2A50 / 0x6A2AE0 / 0x6A2BD0 / 0x6A2B80 / 0x6A2C60 / 0x6A2DE0 | ItemId_GetDamageMin / GetDamageMax / GetWeight / GetWeaponType / CItemWeapon::GetMainDamageType / RollDamage | id-based readers |
| 0x6A0840 / 0x6A3240 / 0x6A2750 / 0x6A3720 / 0x6A3CD0 / 0x6A45C0 / 0x6A4B90 / 0x6A5820 | GetModelName / GetIconName of each kind | UI names |
| 0x6A5470 | CItemLoot::GetPrice | the referenced record's price |
| 0x6A0FF0 / 0x6A1780 | WeaponProto_GetFigurePartNames / WeaponId_ListFigurePartNames | the unit-figure weapon parts (were Weapon_GetAttachBones / Weapon_ListModelParts) |
| 0x6A5AB0 / 0x6A5C50 / 0x6A5CF0 / 0x6A5D60 / 0x6A6480 | CItemConstructor ctor / BeginCreateItem / FinishItem / ApplyProto / GetSlotsAndMana | the builder |
| 0x6A67A0 | ItemsDb::Load | items.idb |
| 0x6AC810 / 0x6AC970 / 0x6AD000 / 0x6AD1E0 | CItemManager::CreateByKind / CreateItemByName / CreateItem / CreateSpellContainer | item creation entry points |

## 9. What is not known

- `ItemMaterial +0x24` Skill and the proto bytes `+0x78`, `+0x7d..`, `+0xbc..` and `+0x83..`: no code that reads them
  was found.

## 10. Corrections to earlier notes

This page was first written on 2026-10-27 from the typed Ghidra decompiles. Later work rounds re-read parts of it. When
each part was checked:

| part | checked |
|---|---|
| `ItemsDb::Load` (section 2), `CreateItemByName` (section 3), the weapon figure parts and `CItemLoot::GetIconName` (section 4), `ShopStock::Read`, `GenerateItems` and `GenerateSpells` (section 7) | deep read 2026-11-06 |
| `ItemMaterial +0x24` Skill has no gameplay reader (section 2) | 2026-11-03 |
| the runtime CStringArrays `+0x20 / +0x50` are never filled (section 2) | 2026-11-03; every caller of the CStringArray fill methods checked 2026-11-06 |
| `CTextManager::GetItemTexts` (section 7.1) | deep read 2026-11-03; corrected in round T7 g07 |
| `SpawnPartyHeroes` refills the belt items (section 5) | cross note from the world-server notes ("ws"), checked 2026-11-06 |
| the money roll of `CollectUnitLoot` (section 6) | cross note from the UI framework notes ("ui-fw"), checked 2026-11-06 |
| the materials of `ShopStock::Read` (bug candidate) and the discarded CParty calls (section 7) | round T7 g14, 2026-11-07 |
| `ShopStock +8 / +0x14` (section 7) | guess sweep 2026-11-01 |
| `CWorldServer::CloneItem` (section 3, Cloning) | 2026-11-06 |

The old claims that turned out wrong:

1. `structs.tsv` `CItem`: `+0x20/+0x24` are durability cur / max. `+0x28/+0x2c` are mana (energy) cur / max. `+0x30` is
   the mana regen, `+0x34` weight, `+0x38` price, `+0x3c` size, `+0x40` slots, `+0x44` spell, `+0x48` count. `+0x1c` is
   the party link, not a prototype ref. `CItem::Update` regenerates mana, not durability. `CItem::GetFloat38` (slot 16)
   returns the price, not the weight. `SetSubItem44` moves the spell's price, not a weight.
2. `structs.tsv` `WeaponProto +0x50 damageMin / +0x54 damageSpread`: those are `CItemWeapon` fields. The proto's `+0x50`
   is a runtime CStringArray. The proto damage is `+0x90 / +0x94`. The same correction applies to
   [hierarchy.md](hierarchy.md) "+0x20/+0x24 count, +0x28/+0x2c durability".
3. [item-tables.md](item-tables.md) and um-engine `item_proto.cpp`: `ItemId_GetDamageMin` 0x6A2A50 and
   `ItemId_GetDamageMax` 0x6A2AE0 compute the damage min / max (`D.Min * material Damage`,
   `(D.Min + D.Max) * material Damage`), not prices. `CItemWeapon::GetSkill` 0x6A2C60 is the index of the first nonzero
   damage proportion. (The replacement code is still right. Only the names are wrong.)
4. [mp-format.md](../file-formats/mp-format.md): the quantity of a loot item is the u32 at **+44** of its block. This is
   true for every kind: it is `CItem +0x48`. **+48** is the slots / complexity max. The lists of a member are weapons, belt
   (quick items), worn armour and spells (confirmed: `+0x730 / +0x740 / +0x750 / +0x760`). The game-side names in
   functions.tsv were swapped:
   - `HeroRecord::AddInventoryItem` (+0x730) is `AddWeapon`;
   - `AddWeapon` (+0x740) is `AddQuickItem`;
   - `AddQuickItem` (+0x760) is `AddSpellItem`;
   - `CUnit::GetWeaponSlotItem` 0x531920 reads the **quick** slots, and `CUnit::GetWeaponSlotItem` 0x5318B0 the weapon
     slots;
   - `CUnit +0x460` are the spell containers.
5. `functions.tsv` `CItemArmor::GetArmorTier` 0x6A31A0: types 0..2 (helmet, plate, legs) are tier **2**, and 3..6 are
   tier 1. The old purpose had it reversed. [combat.md](combat.md) 6 "at its tier" is not affected.
6. [game-memory.md](../game-memory.md), camp section: "Deconstruction = CCampItemConstr::CreateItem 0x6129C0" is right in
   effect. The function is the deconstruction (`Deconstruct`). The construction is
   `CCampScreen::RefreshItemComponents` 0x612600 (`TryConstruct`). Confirmed: the blueprint's `+0x54` is the item's
   prototype row, and the materials come one per proto Components.
7. [findings.md](findings.md) 0x699xxx "CItemConstructor (lists ... BuildResultItem)": that class is the shop stock
   generator (`ShopStock`, CGSPlayer +0x11c / +0x1d4), not the `CItemConstructor` of 0x6A5AB0.
   `CGSPlayer::CollectUnitsIntoParty` (0x4A6DF0 / 0x4A6F60) generate the item / spell shop stock.
   `CItemRegistry::AddUnique_*` are its list builders (names fixed).
8. [combat.md](combat.md) 6: "Durability: items are placements too (+0x20 durability, +0x24 max, +0x48 count)" holds.
   "charge +0x28" is the item's mana. `CItemQuick::GetSubtype` works for every kind (`CItem::GetProtoSubtype`).
9. This page, sections 2 and 7 (T5 deep read 2026-11-06, `ShopStock::GenerateItems` 0x69AE20): the shop skips protos
   whose Type is **`wand`** (not ""). "No material" is M.Type **`none`** (not ""). The 20..49 count is the stack of a
   subtype-8 quick item (the potions), not wand charges. Embedded spells are only for weapons / armours, with one draw and
   no retry. The price test passes with `c - 1` %.
10. This page, section 1 (quick subtypes): "8 wand / scroll / spell container" is wrong. 5 = the wands (Type `wand`,
    charged with mana). 8 = the potions (Type `scroll`) and the `spell container` row (charged by count).
11. This page, sections 3 / 7.1, and `functions.tsv` (corrected 2026-11-06): `CreateItemByName`, `GetItemTextKeys` and
    `ShopStock::Read` **lower-case** their names. `CString::MakeUpper` 0x700EFE is really MakeLower: its `_mbslwr`
    0x6EC8A8 passes LCMAP_LOWERCASE. 0x700EEC is the real MakeUpper (no caller). `_strupr` / `_strlwr` 0x6EC8A8 /
    0x6EC81E are swapped too.
12. This page, section 5 (ws cross note, checked): `HeroRecord +4` is the hero's key name (hashed into `+0x1c`). `+8` is
    the Mask Name of the race model (the figure stem). It is not a model name and not a "Hero" class name, as earlier
    read.
13. `functions.tsv` `CItemConstructor::LoadState` 0x69B5B0 = `ShopStock::Read`, and `DwordVector_Serialize_69BAC0`
    0x69BAC0 = `ShopStock::Write` (the merchant's allowed lists, `CGSPlayer::Serialize` tag 5).
14. `functions.tsv` `Weapon_GetAttachBones` 0x6A0FF0 / `Weapon_ListModelParts` 0x6A1780: these are not bones. They are
    the names of the weapon parts of the unit figure, numbered by proto `+0x18` (section 4). They are renamed
    `WeaponProto_GetFigurePartNames` / `WeaponId_ListFigurePartNames`. An earlier note said `Weapon_GetAttachBones` was
    not re-read; it was read on 2026-11-06.
15. This page, section 7, `GenerateSpells`: the mandatory runes ignore the school limit. A spell whose mandatory runes
    exceed the limit is not generated at all. (Earlier: "while the summed complexity stays under the limit".)
16. This page, section 1: `CItem +0x40` (slots) is an **int**, not a float. `ApplyProto` 0x6A604C adds proto `+0x44` and
    material `+0x1C` as integers, and `InitFromProto` copies the dword (scr-a round, machine-checked 2026-11-06).
17. `structs.tsv` `ShopStock +0` "world: the CWorld the stock builds items in": it is the stock **party** (`CParty`
    `+0x3c` for the item stock, `+0xac` for the spell stock). `ShopStock::ctor` 0x4A66C0 sets it (was
    `GSPlayerLayer::ctor`; the class was named "GSPlayerLayer" earlier), and so does its inlined copy in
    `CGSPlayer::ctor`. The vt[16] / [18] / [22] calls are CParty slots [V, T7 g06 2026-11-07].
18. This page, section 7.1 (T7 g07): the table lacked kind 0x3008 (`spell <SPELL>` / `item_spell`). "A missing section
    leaves name and description untouched" is wrong: they are emptied first. `CTextManager::GetItemTextKeys` / `FindInArchives` are
    `GetItemTexts` / `TextArchiveList::OpenFile`. They work on whole texts.res entries, not sections. (The old name
    `GetItemTextKeys` implied keys; the outs are the texts.)
19. This page, section 7 (`ShopStock::Read` 0x69B5B0): "unknown names are dropped and duplicates skipped" holds for the
    armour, weapon, quick, spell and perk lists only. Materials are appended unchecked (a null material for an unknown
    name). Only the item and material names are lower-cased [V, T7 g14 2026-11-07].
20. This page, the old open questions that are now settled:
    - The runtime `CStringArray +0x20 / +0x50`: nothing fills them (section 2).
    - `ShopStock +8 / +0x14`: armour protos and weapon protos (section 7). The S_* table assignment stands.
    - The arguments of the model name (section 4).
    - `CWorldServer::CloneItem`'s `desc[10] / desc[11]`: the clone is made as in section 3, "Cloning" [V, machine code
      0x594CE0].
    - UnitProto +0x50 [V] ([data-sound.md](data-sound.md) 3): `+0x50` is the Base Level (FLD41), not a natural skill.
