# The item tables and what happens to an id outside them (game.exe)

This page covers the weapon and material tables of game.exe. It explains how an item id points into them and why an id
can be too high for the table that is loaded. It then sorts every function that reads the tables by what it does with
such an id: replaced by um-engine, patched inline, safe, count-only, or not guarded. The item objects themselves are
described in [items.md](items.md).

## Item ids and the two tables

- An item id is `prototype index << 16 | material index`. The high word is the prototype (weapon) index. The low word is
  the material index.
- The weapon table is one array of 0xB4-byte records. Its begin is at 0x7C86F8 and its end at 0x7C86FC.
- The material table is an array of 0x50-byte records. Its begin is at 0x7C86D8 and its end at 0x7C86DC.
- Every lookup compares the index with the record count. When the index is too high, the lookup does not stop. It
  carries on with a NULL record.

## Why an id can be outside the table

- `Game_SessionTick` swaps the tables between two database files:
  - database.res, for the campaign and the main menu: 37 weapons.
  - databaseLMP.res, for multiplayer: the mod's table with 64 weapons.
- The character views of the menu stay alive during the swap. They are never destroyed.
- So a character that holds a mod row (index 37 and up) is looked up in the short table.

## The functions that read the tables

52 functions reference the tables. They were found from the data references in the Ghidra function export
(`ghidra_funcs.json`) and read in the Ghidra decompile (made with `tools/gh.sh dec`). The export and that script are not
published. The functions fall into five groups.

Some names on this page are older than the names in `functions.tsv`. Where the address shows the match, both names are
given.

### 1. Replaced by um-engine

um-engine replaces these functions with its own code in
[`item_proto.cpp`](../../resources/universal-mod/um-engine/item_proto.cpp). Its keys are in um-engine.cfg. The host test
is [tests/item_proto_test.cpp](../../resources/universal-mod/um-engine/tests/item_proto_test.cpp). The um-engine
replacements keep the old names as hook names.

| Address | Hook name (old name) | Name in `functions.tsv` | What it does |
|---|---|---|---|
| 0x6A2B80 | `ItemId_GetProtoType` | `ItemId_GetWeaponType` | |
| 0x6A2A50 | `ItemId_GetPrice` | `ItemId_GetDamageMin` | Computes the damage minimum: `D.Min * material Damage`. Not a price. |
| 0x6A2AE0 | `ItemId_GetPrice2` | `ItemId_GetDamageMax` | Computes the damage maximum: `(D.Min + D.Max) * material Damage`. Not a price. |
| 0x6A2BD0 | `ItemId_GetWeight` | `ItemId_GetWeight` | |
| 0x6A2C60 | `CItemWeapon::GetSkill` | `CItemWeapon::GetMainDamageType` | Returns the index of the first nonzero damage proportion. |
| 0x6A07F0 | `CItemWeapon::GetDamageKind` | `CItemWeapon::GetDamageKind` | |
| 0x526860 | `Weapon_SkillGroupByte` | `Weapon_SkillGroupByte` | The weapon tooltip. |

`Weapon_SkillGroupByte` 0x526860 reads the kind from the record before it tests the record. A rig check with the live
call command `CALL 0x526860 cc=std 0x2D0000` crashes the game without the um-engine key. With the key it answers 0
[V live].

### 2. Patched inline

The compiler inlined the lookup into these functions, so there is no separate function to replace. um-engine patches the
inlined code instead (patch name `ItemTable::InlineLookups`).

- `CUnitClientSpecific::ApplyWeaponAnimMask`: the site 0x5354FB (`mov ecx, [ecx+0xC]` becomes three nops).
- `Hero_BuildEquipmentEntries` 0x5683D0: the site 0x5685A8, the weapon-table lookup. Only the out-of-range path reaches it
  (after `xor eax, eax` at 0x5685A6; the valid path returns at 0x5685A1), so the nops leave the stored field at 0.
  The armour lookups at 0x56849C and 0x568529 are not patched: their code is shared with the valid path, and an earlier
  patch there broke them.

### 3. Safe in the game's own code

These functions test the record before they use it.

- `CUnitClientSpecific::BuildEquipmentList`.
- `CUnitClientSpecific::GetAttackParams`. It is safe because `UnitRecord_SkillValue` tests its record.
- `CItemWeapon::GetProtoEntry`, `GetNameText` and `GetDescText`.
- `CItem::GetProtoFloats98`.
- `Weapon_FormatModelName`, `Weapon_GetBaseModelName` and `Weapon_GetAttachBones`.
- `ItemId_GetProto` and `GetProto2`.

### 4. Count or iterate the tables only

These functions take no index from an item. They only count the records or walk through them.

- `Databases_LoadAll` and `Reload`.
- `ItemsDb_ListWeaponNames` and `ListMaterialNames`.
- `CItemConstructor::AddWeaponInstructions`, `LoadState` and `ApplyProto`.
- `CItemManager::CreateItemByName`.
- `CGSPlayer::InitAllowedLists`.
- `CCampTradeWin::Draw`.
- `CCampItemConstr::RefreshComponents`.

### 5. Not guarded, reached only on inventory, shop and tooltip screens

These functions run on an item that the player opened. They are not reached while the menu's character views are
alive. After an out-of-range index they carry the NULL record on. No null test follows in the decompile. It is not
proven that each of them crashes.

- `CItemWeapon::GetText20` 0x6A27E0 (`CItemWeapon::GetInitIconName` in `functions.tsv`). It has no caller because it is a
  virtual slot.
- `CItemLoot::GetIconName` 0x6A4B90 and `GetInitIconName` 0x6A5030.
- `CCampScreen::CanDropItem` and `OnBuyOrRepair`.
- `CCampItemConstr::CreateItem` and `OnOpen`.
- `UIItemInfoWin::Refresh`.
- `CItemManager::CreateItem`.

If one of them shows up in a crash dump, the fix is the same as for groups 1 and 2: a replaced function or a patched
inline lookup.

`WeaponItem_FormatPrefixedModelName` 0x5686C0 (was `ArmorName_Format`) does not belong to this group. It is dead code: nothing calls it. It formats the WEAPON model
name, not an armour name [V].

## How to find out-of-range ids

um.log names every out-of-range id that the replaced functions meet, up to the first 8. These lines start with
"um-engine:".

## What is not known

- Whether each function of group 5 really crashes with an out-of-range index. The decompile shows no null test, but a
  crash was not proven for each one.

## Corrections to earlier notes

This page comes from an audit of 2026-10-23. Many function names in groups 3 to 5 are from that audit and older than
`functions.tsv` (for example `Weapon_GetAttachBones` has no row of that name now); search `functions.tsv` by address
or with `tools/xq.py find`.

| file | wrong | right |
|---|---|---|
| this page (2026-12-01) | the inline patch sites of `Hero_BuildEquipmentEntries` were 0x56849C / 0x568529 | the patch is at 0x5685A8 (the weapon lookup); the two armour sites are not patched (um_engine.cpp `kBytePatches`) |
| this page (t7 g10) | `ArmorName_Format` listed among the unguarded reachable lookups | 0x5686C0 has no caller, pointer or raw reference (dead); it guards both indices and formats the weapon model name |
| this page (naming note 2026-10-27, [items.md](items.md)) | the names `ItemId_GetPrice` / `GetPrice2` / `GetSkill` (prices, a skill) | `ItemId_GetPrice` / `GetPrice2` compute the damage min / max (`D.Min * material Damage`, `(D.Min + D.Max) * material Damage`), not prices. `GetSkill` returns the first nonzero damage-proportion index. The um-engine replacements keep the old hook names |
