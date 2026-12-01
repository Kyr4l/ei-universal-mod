# Spells, buffs and effects in game.exe (CSpell, CSpellConstructor, CSpellManager, CSpellEffect, the buff record, CEffect*)

This page describes the spell system of game.exe. It covers the spell database spells.sdb, the spell object (`CSpell`), how
a spell is built from a prototype and runes (`CSpellConstructor`, `CSpellContainer`, `CSpellManager`), how a spell is cast,
the per-cast state (`CSpellEffect`), the buffs and the effect objects (`CEffect*`) that the client draws. It was written from
the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These address ranges were read:

- 0x676000-0x683000: the CEffect* classes.
- 0x683000-0x68C000: the spell database, the constructor, the manager and CSpell.
- The callers: `CSpellEffect` 0x67E510-0x683A00, `CWorldServer::CastSpell` 0x58E670 and `CWorldServer::CastSpellMulti`
  0x58E850, the buff code of `CMapObject` 0x50F1E0-0x50F730 and `CMapObjectServer::TickBuffs` 0x515820, the cast side of
  `CUnitServer` 0x54B950-0x54EE10, and the stat readers 0x523740-0x524560.

Pages next to this one:

- The unit tick, the orders and the damage are in [combat.md](combat.md).
- The items that carry spells are in [items.md](items.md).

The working lists of this page had 217 function rows (now in `functions.tsv`) and 187 field rows (now in `structs.tsv`).
Two formulas were checked against the machine code with objdump: the `d` / `t` rune arithmetic and the buff level. The
rest is read from the decompiles.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual
addresses (VAs). Offsets are in bytes. Two terms are used on the whole page:

- "tick" is the server world tick `CWorldServer +0x64`. There are 18 ticks per second.
- "proto index" is the row number in the `SpellPrototypes` table of `spells.sdb`.

## Summary: how to re-implement it

1. **A spell is a prototype row plus runes.**
   - `spells.sdb` (loaded by `SpellsDb::Load` 0x684550) holds three kinds of tables:
     - the `SpellPrototypes` rows (`SpellProto`, 0x84 bytes). The row index is the spell *kind*.
     - the `SpellModifiers` rows (`PerkProto`, 0x24 bytes). These are the runes: `r0..r2 t1 t2 a0..a2 e0..e2 d0..d2 m1 m2
       ff fe fh fg fo fl it ic ...`.
     - three shop tables.
   - `CSpellConstructor` (world +0x50) takes a blueprint and up to 8 runes. `CSpellContainer::Finalize` 0x68BF60 computes
     the result:
     - `range += v * protoRange`
     - `power += v * protoEffect`
     - `area += v * protoArea` (radius = sqrt(area/pi))
     - `duration += trunc(v * protoDuration)`
     - `targets += trunc(v * protoTargets)`
     - `mana += v * protoMana`
     - and the filter bits.
   - Every rune also adds its own mana, price and skill requirement.
   - The result is a `CSpell` (0x5C bytes). Its id = `kind << 16 | sequence`.
2. **Casting is an order** (combat.md 3).
   - Order 4 casts at a point and order 5 at a unit. The order carries the inventory slot or the quick-item id.
   - The unit needs `MagicSkill(school) >= spell +0x50`, mana `>= cost * 25 / int`, and no feeblemind flag.
   - The cast time is `spell +0x4C * 15 / actionSpeed` ticks.
   - At the end, `CastOrderSpell` 0x54EE10 pays the mana and calls `CWorldServer::CastSpellMulti` 0x58E850.
   - `CastSpellMulti` picks the targets: the explicit unit first, then the nearest live units within the range. They must be
     visible, in line of sight when the proto asks for it, and pass the filters. It makes one `CSpellEffect` (0xA8) per
     target with `CastSpell` 0x58E670.
3. **`CSpellEffect` is a small state machine, one per cast.** `CWorldServer::Update` ticks it (list +0x12E2C). Its phases:
   - phase 0 `Start` 0x67F870: a `switch` on the kind. It creates the visual effect objects and applies the instant results.
   - phase 1 `TickFlight` 0x681BB0: arrows and the fireball, until they arrive.
   - phase 2 `TickActive` 0x682650: walls, fog and campfire hit every 4 ticks. The timed spells end here.
   - phase 3: removed.
4. **Damage goes through the normal combat path.**
   - `BuildHitRecord` 0x683950 fills a hit of 15 dwords: the element factor (thermal / chemical / electrical = 1), damage =
     the spell power, roll = FLT_MAX (not resolved yet), location 6 (whole body).
   - Continuous spells scale the damage and the armor factor by `4 / duration` and hit every 4 ticks. So the power is the
     total.
   - `target->vt[31]` = `CUnitServer::TakeHit` rolls the hit and applies it exactly like a weapon hit.
5. **Buffs are 0x14-byte records on `CMapObject +0x198`**: `{kind = proto index, level, duration ticks, power, radius}`.
   - `Start` copies the spell's block (`CSpell +0x1C`) and sets
     `level = trunc(16 * (pow(clamp(power/protoPower, 1, 8), 0.33) - 0.2))`. Then it calls `AddBuff` (slot 45).
   - `CMapObjectServer::TickBuffs` 0x515820 counts the durations down and removes the expired records.
   - Nothing prevents stacking. The readers take the largest power of each kind.
   - The readers:
     - `UnitStats_Recompute2` 0x524560: protections, senses, HP and mana maxima, action speed.
     - `UnitStats_ApplyRangeBuffs` 0x523D30: damage x `(1+0.003*str)/(1+0.003*weak)`.
     - `Placement_Regenerate`: the regeneration rate.
     - slot 49: the feeblemind flag.
     - slot 46: the stun / teleport freeze.
     - `ApplyBuffKinds`: the scale for enlarge / shrink / strengthen / weaken.
6. **The server owns the effect objects and the client draws them.**
   - `CWorldServer::AddEffectObject` 0x58E520 puts a `CEffect*` into the hash +0x12DE8.
   - `ReplicateToPlayer` sends it as message 0x50 (full state, slot 22) and later as 0x51 (delta).
   - The client (`CPlayerClient::OnMsg50_EffectCreate` 0x668940) creates the same class through
     `CEffectManager::CreateByKind` 0x67E170. Its `ReadDelta` (slot 21) -> `Activate` (slot 23) builds the particle
     system, light, sound or figure.
   - Slot 6 `Update` of each object runs on both sides. When it returns 0, the object is removed.

## 1. Conventions

| Thing | Value |
|---|---|
| spell kind | the proto index (row of `SpellPrototypes`, 0..0x29 in vanilla): `CSpell +0x18 >> 16`. It is also the **buff kind byte** and the switch key of the three `CSpellEffect` scripts [V] |
| spell id | `kind << 16 \| sequence`. In practice the sequence is always 0: `CSpellContainer::Finalize` sets `proto index << 16`, and `CreateSpellById` 0x688EC0 is only reached with -1 (its prototype-init and registry branches never run) [V] |
| spell object | `CSpell` 0x5C (kind 0x3002, vt 0x743A94, typeId 0x4F). Its data block `+0x1C..+0x2F` is exactly a buff record [V] |
| container | `CSpellContainer` 0x90 (kind 0x3003): blueprint `+0x1C`, rune list `+0x20`, result `CSpell` at `+0x30` [V] |
| spell item | `CItemSpell` (kind 0x3008, 0x50): the `CSpell` at `+0x44`, its id at `+0x4C`. Weapons, armor and quick items (subtype 5 charged, 8 scroll) also carry their embedded spell at `+0x44` ([items.md](items.md)) [V] |
| managers | `CWorld +0x4C` `CSpellManager` (world `vt[22]()`), `+0x50` `CSpellConstructor` (world `vt[17]()`), `+0x48` `CEffectManager` (world `vt[14]()`) [V] |
| database globals | `g_0x7C8510/14` spell proto vector (0x84 stride), `g_0x7C851C` code map, `g_0x7C8530/34` perk vector (0x24), `g_0x7C853C` perk code map. Together they are the `SpellsDb` object (0x64) [V] |
| schools | `proto +0x14`: 0 fire, 1 lightning, 2 acid (elemental, skill byte `UnitStats +0x6CE`); 3 illusion, 4 divination (sense, `+0x6CF`); 5 enchantments, 6 healing, 7 domination (astral, `+0x6D0`). `MagicSkill = int - 25 + byte + perk bonus` (`UnitStats_MagicSkill` 0x527EB0) [V] |
| target kinds | `proto +0x30`: 'u' (117) unit -> flag 0x10000000, 't' (116) point -> 0x20000000, 's' (115) neither (shapechange) [V] |
| mana cost | `spell +0x40 * 25 / intelligence` (`UnitStats_ManaCostFactor` 0x523CD0). Player units pay it from `placement +0x34`. Charged items pay `charge +0x28 -= cost` [V] |
| cast time | `spell +0x4C (proto Actions) * 15 / actionSpeed` ticks (`BuildSpellAnimQueue` 0x550620) [V] |
| damage element | `CSpell::GetElementIndex` 0x68B700: kinds 0/3/6/0x28 -> 3 thermal, 1/4/7/0x29 -> 5 electrical, 2/5/8 -> 4 chemical [V] |
| particle types | `0x2000 + k` (CParticleManager), e.g. 0x2000 fireball, 0x2002 blast, 0x2006 heal, 0x2007 acid fog, 0x2010 fire wall, 0x2019 teleport [V] |
| sounds | `magic\<Spell>\start.wav`, `circle.wav` (loop), `end.wav`, `Firework\%i.wav` 1..5; volume 10, radius 50 [V] |

## 2. The spell database (`spells.sdb`)

`SpellsDb::Load` 0x684550 works in these steps [V]:

1. It opens `<res dir><res name>` (`CMappedResource`). On failure: FatalError "Can't open database file '%s'".
2. It opens the member `spells.sdb`. On failure: FatalError "Can't open spells database".
3. It copies the member into a CMemStream and makes **three** archive passes over the same stream:
   - pass 1, tag 1: the `SpellPrototypes` rows;
   - pass 2, tag 2: `SpellModifiers`;
   - pass 3, tags 3/4/5: `S_Spells`, `S_Armors`, `S_Weapons`. These are the shop sets (`SpellSetRecord` 0x34: prototype
     code, required runes, optional runes, power rune, shop bits).

Both proto vectors get a code -> row map. The map is **keyed by the code column, not the name**. So `CreateSpellByName`
takes `fireball{e1;r1}`, and `GiveUnitSpell` / `CastSpellPoint` in scripts use codes. The map is filled row by row with
find-or-insert + assign. So a **duplicate code maps to its last row**. The spell kind of `Finalize` is the row index found
through that map, so it is then the last row's index too.

The field tags are the `FLD` numbers of the xlsx dump (`resources/universal-mod/xlsx-dump/databaselmp.md`).

### 2.1 `SpellProto` (0x84) [V] (`SpellProto::SerializeFields` 0x683B80)

| off | field | column | used by |
|---|---|---|---|
| +0 / +4 / +8 | name / code / subtype name (CStrings) | Name / Code / SubType | code map, `SpellsDb_ListSpellNames` |
| +0xC | price (float) | Price | `CSpell +0x48` |
| +0x10 | type 0 elemental 1 sense 2 astral | Type | type 1 casts silently (`CastOrderSpell`) |
| +0x14 | school 0..7 | SubTypeCode | `CanCastSpell` skill check |
| +0x18 | mana | Mana | `CSpell +0x40`, final `max(proto, computed)` |
| +0x1C | slots | Slots | `CSpell +0x44` base |
| +0x20 | speed (m/s) | Speed | fireball flight (`CSpell +0x30`); -1 = instant |
| +0x24 | range | Range | `CSpell +0x34` |
| +0x28 | area | Area | `CSpell +0x28` radius after `a` runes; `AreaFactor` |
| +0x2C | effect | Effect | `CSpell +0x24` power; `PowerFactor` |
| +0x30 | target char | Target | unit / point flag |
| +0x34 | targets | Targets | `CSpell +0x38` (`CastSpellMulti` count) |
| +0x38 | duration (ticks) | Duration | `CSpell +0x20` buff / wall life |
| +0x3C | actions | Actions | cast time `CSpell +0x4C` |
| +0x40 | req.trace | Req.Trace | 1 = line of sight (`ComputeCastTarget`) |
| +0x44 | complex | Complex | required magic skill `CSpell +0x50` |
| +0x48 / +0x54 | vector<dword> | Build-in Mods / Special Mods | only serialized and copied. +0x54 also feeds the camp spell-constructor preview (`CCampScreen::RefreshSpellComponents` 0x612290). +0x48 has no gameplay reader [V] |
| +0x60 | TTI | TTI | not read by the spell code (no gameplay reader) [V] |
| +0x64..+0x6C, +0x70, +0x74 | light rgb, light radius, fadeout | L:Red.. Fadeout Time | the point lights of the effects; drift = radius / max(fadeout, 1) |
| +0x78 | 5 bytes r/t/a/e/d | Range/Targets/Area/Effect/Dur. Mod | which rune kinds the blueprint accepts |
| +0x80 | shop bits | Shop 1..5 | shops |

The only typed readers of `+0x48`, `+0x54` and `+0x60` are `SpellProto::SerializeFields` 0x683B80, `CopyCtor` 0x686BF0,
`operator_assign` 0x6875D0 and the dtor. The one exception is the camp preview above, which reads `+0x54`. So these
fields are table data for the editors [V].

### 2.2 The vanilla prototype table (indices = kinds = buff kinds) [V] (dump rows 0..0x29; the mod appends more)

| idx | code (name) | school | target | engine behaviour (section 5 / 6) |
|---|---|---|---|---|
| 0 | arrow (Fire Arrow) | fire | u | `CEffectArrow` 0x2011 -> thermal hit on arrival |
| 1 | lightning (Lightning Arc) | lightning | u | instant electrical hit, `CEffectLightning` |
| 2 | acid_ray | acid | u | arrow 0x2012 -> chemical hit |
| 3 | fireball | fire | t | particle 0x2000 flies at `speed`, thermal area hit |
| 4 | inv_lit (Invoke Lightning) | lightning | t | bolt from 30 m above the point, instant electrical area hit (radius) |
| 5 | acid_column | acid | t | particle 0x200C, chemical area hit 15 ticks after the start |
| 6 | firewall | fire | t | `CEffectWall` 0x2010, thermal beam hit every 4 ticks for `duration`, blocks the passability map |
| 7 | litnwall (Smtg Lightning) | lightning | t | lightning wall, electrical beam hit every 4 ticks |
| 8 | acid_fog | acid | t | particle 0x2007, chemical area hit every 4 ticks |
| 9 / 10 / 11 | prot_fire / prot_electro / prot_acid | fire / lightning / acid | u | buff: placement armor +0x3C / +0x4C / +0x44 += power (thermal / electrical / chemical) |
| 12 / 13 / 14 | eagle_sight / infravision / detect_life | divination | u | buff: senses `stats +0xB4 / +0xBC / +0xC4` += power |
| 15 / 16 / 17 | invisibility / silence / lichdom | illusion | u | buff: `stats +0xE4 / +0xFC / +0xF4` -= power (visibility / noise radius / third detectability). 15 sets the client flag 0x10000 |
| 0x12 | fireworks | illusion | t | particle 0x2009 + sound sequence. Every tick it activates the objects around and calls `AiMemory::SetNoticed` for the units in the radius (a lure) |
| 0x13 | stench | illusion | u | buff: `stats +0x104` += power. Hostile |
| 0x14 | clairvoyence | divination | t | particle 0x2018. The units in the radius enter the caster player's known list |
| 0x15 | possession | divination | u | the target and its neighbours join the caster's known list, target flag 0x2000000. **Never cast in vanilla**: `CastSpellMulti` refuses 0x15 / 0x1B / 0x24 for every caller (SpellAddon `possessioncharmlink=1` lifts this) |
| 0x16 | shapechange | illusion | s | no script: phase 3 at once (nothing happens) |
| 0x17 | vision_fog | divination | u | `CEffectShowVisibility(caster, target)`: the caster sees the target's sight map while the target lives |
| 0x18 | healing | healing | u | `CUnitServer::Heal(power)` (slot 21), particle 0x2006 |
| 0x19 | stun | domination | u | buff 0x19: slot 46 freeze (unit flag 0x1000000) while the buff is present |
| 0x1A | antimagic | enchantments | u | buff: its power is max-ed into all three protections (+0x3C / +0x44 / +0x4C) [V]. The AI counts it as offensive |
| 0x1B | link | enchantments | u | `CEffectWall` 0x2014 between caster and target. Refused (msg 0x18) when either unit is walking or the target is dead. Ends when either unit walks, dies or is removed (msg 0x19). Visual only (no hit, no buff). Never cast in vanilla (see 0x15) |
| 0x1C | teleport | enchantments | t | 30 ticks (2 s) after the cast the caster is moved to the point (`CanUnitBeAt` / `MoveObjectAndRestamp`). Then buff 0x1C freezes it for `duration` ticks. Msg 0x10 when the point is blocked |
| 0x1D / 0x1E | strength / weak | enchantments | u | buff: damage and ranges x `(1+0.003 s)/(1+0.003 w)`, max HP/mana x `(1+0.005 s)/(1+0.005 w)`, scale +-0.4 |
| 0x1F | regeneration | healing | u | buff: HP regeneration rate x power |
| 0x20 | feeblemind | domination | u | buff: unit flag 0x10000000 (cannot cast) |
| 0x21 / 0x22 | speed / slow | enchantments | u | buff: action speed `+ power` / `- power` |
| 0x23 | comprehend | domination | u | no script |
| 0x24 | charm | domination | u | `CUnitServer::OnProvoked(caster, caster's intelligence + power)` until the target's player matches. Msg 0x1A when resisted. Never cast in vanilla (see 0x15) |
| 0x25 / 0x26 | enlarge / shrink | enchantments | u | buff: morph scale +-0.4 (`ApplyBuffKinds`) |
| 0x27 | campfire | fire | t | a thermal "hit" every 4 ticks on the live units in the radius (the hit record of kind 0x27). Blocks the map. **Never ends**: its phase-2 countdown counts up, so the fire stays for the life of the zone [V]. It also survives a save / load, because the cast list is written into the zone save [V: `WriteSave` writes the cast list +0x12E28 and `LoadSave` reads it back] |
| 0x28 / 0x29 | rick_magic / curse_magic | fire / lightning | u | the arrow (0x204E) / lightning (style 1) variants used by scripts |

Notes on some kinds:

- **Campfire 0x27 never ends by design** ([bugs.md](bugs.md) #16) [V]. `TickActive` 0x682650 has
  `case 0x27: this->countdown = uVar7 + 1`. It is the only phase-2 script that counts up, so the fire hits every 4 ticks
  for the life of the zone. Its only user is the map fire object: `CTorchDesc::Spawn` 0x46B310 -> the fire with the
  campfire spell. That fire must burn for the life of the zone. No item casts it.
- **Shapechange (0x16) and comprehend (0x23)** have no server script and no literal `GetBuffValue` reader [V]. Only
  kinds 0x1D / 0x1E are read through `GetBuffValue`. Nobody gets these two spells [V, data]:
  - both have prototype rows (SpellPrototypes), but no shop set (S_Spells) and no Monsters row lists them;
  - no shipped map script hands one out (`GiveUnitSpell` has 0 calls in the campaign and LostInAstral,
    [gs-functions.md](gs-functions.md) 4.1).
  - A cast would do nothing (phase 3 at once).
- Charm, possession and link are not sold either.
- The particle types 0x2039..0x203B with the "ShapeChange" texture are NOT the shapechange spell. 0x2039 / 0x203A draw
  the move-path preview of message 0x0E, and only with the debug flag `g_0x79BE70`
  (`CPlayerClient::OnMsg0E_MovePath` 0x669FA0).

### 2.3 `PerkProto` (runes, 0x24) [V] (`PerkProto::SerializeFields` 0x683AF0)

The fields: `+0 name, +4 code, +8 price, +0xC type (0 r 1 t 2 a 3 e 4 d 5 m 6 filter 7 item), +0x10 mana, +0x14 value v,
+0x18 complex, +0x1C allod, +0x20 shop bits`.

The vanilla values: `r0 0.5, r1 1, r2 2; t1 1, t2 2; a0 0.5, a1 1, a2 2; e0 0.5, e1 1, e2 2; d0 0.5, d1 1, d2 2;
m1 -20 mana, m2 -40; ff/fe/fh/fg/fo/fl filters; it / ic item runes`. The mod adds `ee1..ee5 (0.1..10) and c1..c5 colours`.

## 3. CSpell, the constructor and the manager

### 3.1 `CSpell` (0x5C, kind 0x3002) [V]

| off | field | from the proto (`InitFromProto` 0x68B430) | changed by runes (`Finalize` 0x68BF60) |
|---|---|---|---|
| +0x18 | id | `kind << 16` | sequence from the registry |
| +0x1C / +0x1D | buff kind byte / level | kind, 0x10 | - (the level is recomputed at cast time) |
| +0x20 | duration | Duration | `d`: `+= trunc(v * protoDuration)`, clamped >= 0 (checked with objdump: `fild [proto+0x38]; fmul [perk+0x14]; call ftol`) |
| +0x24 | power | Effect | `e`: `+= v * protoEffect`, clamped >= 0 |
| +0x28 | radius | Area | `a`: area `+= v * protoArea`, clamped >= 0. After all runes, `radius = sqrt(area / pi)` when > 0. Until then the field holds the area. The proto's Area column is an area, not a radius |
| +0x30 | speed | Speed | - |
| +0x34 | range | Range | `r`: `+= v * protoRange`, clamped >= 0 |
| +0x38 | targets | Targets | `t`: `+= trunc(v * protoTargets)` (verified; not clamped) |
| +0x3C | flags | 'u' 0x10000000 / 't' 0x20000000 | `ff` 1, `fe` 2, `fh` 4, `fg` 8, `fo` 0x10, `fl` 0x20, `it` 0x10000, `ic` 0x20000 |
| +0x40 | mana | Mana | `m`: `+= v * protoMana`, clamped >= 0. Then every rune (`m` included) adds `+= perk mana`, not clamped. The final value is `= max(protoMana, mana)`. So no rune set makes a spell cheaper than its prototype |
| +0x44 | slots | Slots | `+1` per rune |
| +0x48 | price | Price | `+= perk price` per rune |
| +0x4C | cast actions | Actions | - |
| +0x50 | required skill | Complex | `+= perk complex` per rune |
| +0x54 | perks[8] | 0 | perk index + 1 per rune, sorted ascending as **signed** bytes, 0-terminated. Only the first 8 are kept |

`Finalize` 0x68BF60 works in these steps [V]:

1. It re-runs the proto copy: speed, range, target flag, targets, mana, slots, price, actions, level 0x10, kind, power,
   area, duration, complex, and id = kind << 16. The kind is the row found by `SpellProto_FindByCode(proto code)`, or 0xFF.
2. It walks the rune list in order and switches on the first letter of the code: `a d e r t m`, `f` + second letter,
   `i` + `c`/`t`.
3. Any other letter (the mod's `c1..c5` colours) changes no value. The rune still pays its slot, complex, mana and price.

Runes whose code starts with `e` are power runes (the mod's `ee1..ee5` too). A rune whose code is not in the perk map
stores index -1, that is a 0 byte. This byte ends the perk list early.

Other `CSpell` methods:

- `CSpell::GetProto` 0x68BA20 = `g_0x7C8510[id >> 16]`.
- `IsValidTarget` 0x68B4C0 applies the filter bits. Any filter needs a unit target.
  - `ff` needs a non-enemy (player masks `+0x244/+0x248/+0x250`).
  - `fe` needs an enemy.
  - `fh/fg/fo/fl` need a model name `unhuma|unhufe / unmogo / unorma|unorfe / unmoli`.
- `IsHostileSpell` 0x68B770 (0..8, 0x11, 0x13, 0x19, 0x1E, 0x20, 0x22, 0x24, 0x26) and `HasItemPerk` 0x68B7C0 (`ic` /
  `it`) classify spells for the AI and the items.
- The save format (`Write` 0x68B920): buff block (1,1,4,4,4), `+0x30..+0x4C`, perks (8), `+0x8`, `+0x50`. These are the
  66 bytes of [game-memory.md](../game-memory.md).

### 3.2 The constructor [V]

`CSpellConstructor` is 0x24 bytes: `+0x1C` the manager, `+0x20` the `CSpellContainer`. Three callers build spells with it:
`CreateSpellByName` 0x689030 (scripts, items, traps), `CreateSpellWithPerks` 0x689310 (the random spells of the item
constructor) and the camp spell constructor UI. They all do these steps:

1. `SetManager`.
2. `BeginConstructSpell(proto)` 0x6841E0: a new container from `CSpellManager::CreateContainer` 0x688EB0, `+0x1C = proto`.
3. `AddRune(perk)` 0x6842A0 for each rune. It is refused unless `IsPerkKindAllowed` 0x68BEC0 passes: the first letter
   r/t/a/e/d must have its byte in `proto +0x78..`. Other letters always pass. `Finalize` runs after each rune.
4. `EndConstructSpell` 0x684250 (`Finalize`).
5. `CSpell::FillFromId` 0x68B410 registers a copy. `CSpellManager::CreateSpellById(id)` 0x688EC0 allocates a `CSpell`.
   For a non-zero low id it looks the container up in the registry: the `+0xBC` hash is keyed by `id & 0xFFFF0000` and
   leads to a sub-table keyed by `id & 0xFFFF` ("Can't find spell sequence to create child").

Sequence numbers [V]:

- `CSpellManager` never generates a sequence number. A copy keeps the id of its source.
- The manager tracks `+0xD0` (the largest high id, `maxHighId`) and, per sub-table, `+0x14` (the largest low id). Only
  `CreateSpellById` 0x688EC0 writes them. The ctor, Done and ClearRegistry reset them. Nothing reads them.
- A copy made by `CSpell::FillFromId` 0x68B410 carries the id of its source and is filled from the registered container.
- The low 16 bits are always 0. `CSpellContainer::Finalize` sets the id of the embedded spell to `proto index << 16`, and
  `FillInfo` copies it. The only caller of `CreateSpellById` (`FillFromId`, at 0x68B414) passes -1. With -1 the function
  returns a blank spell at 0x688ED9, so its prototype-init and registry branches never run.

### 3.3 Where spells live

- **Inventory slots** `CUnit +0x460[8]` hold `CItemSpell` items. `CUnit::GetItemSpell(i)` 0x531A10 returns `item +0x44`.
  The param of the cast order is the slot index. `CUnit::SpellUsability` 0x52F820 gives the HUD state: 3 none,
  4 feebleminded, 1 no mana, 0 ok.
- **Quick items** (`CItemQuick` 0x13):
  - subtype 5 = charged wand (charge `+0x28`, a cost per cast);
  - subtype 8 = scroll. It is cast at once by `QueueCastAt/On` 0x554D00/0x554F50 with `Unit_ConsumeItemCharge` 0x595020.
  - The id of a quick item in the order has bit 31 set.
- **Embedded in weapons and armor** (`item +0x44`, flag bit 16):
  - `TriggerWeaponSpell` 0x54F850 casts on the target after every attack.
  - `TriggerArmorSpells` 0x54F8E0 casts on self when hit (all spells but healing) and on death (healing only).
  - The `ic` (continuous) spells of equipped items are listed in `CUnitServer +0x920` (rebuilt by 0x5528F0).
    `TickPassiveSpells` 0x552B90 casts them on self every `duration - 3` ticks (min 8) while the unit can pay. Healing is
    cast only while the unit is hurt.
- **Traps and scripts.** `CMagicTrapObject` (+0x23C spell from `CreateSpellByName`) casts at the units that enter its
  areas. The script functions `CastSpellPoint` / `CastSpellUnit` / `GiveUnitSpell` ([gs-functions.md](gs-functions.md)
  3.13) use `CreateSpellByName` + `CastSpellMulti` with no caster.

## 4. Casting (server)

### 4.1 Checks before the cast [V]

| check | where | rule |
|---|---|---|
| skill | `CanCastSpell` 0x54B950 (from `QueueCastAt/On`, player units only) | `UnitStats_MagicSkill(proto +0x14) >= spell +0x50`, else message 0x13. Unit flag 0x10000000 (feeblemind) refuses every spell |
| mana / charge | `CanAffordSpell` 0x54BF80 (`ValidateQueuedOrder` -> message 3) | `placement +0x34 >= cost * 25/int`. Wands: `charge +0x28 >= cost` |
| range | `OrderReachDistance` (combat.md 3.4) | `spell +0x34` (10 without a spell). Monsters refuse targets beyond `sight * 1.05` (`CanCastAt` 0x54C2F0) |
| line of sight | `ComputeCastTarget` 0x54BBC0 | only when `proto +0x40` (Req.Trace) is set: `CAIMap::TraceVisibility(casterEye, targetPoint + height) >= 0.1` |
| stance | `UpdateStanceFlags` | humanoids cast from crawl -> stance 1 (combat.md 3.2) |

### 4.2 The cast [V]

`PlanActionApproach` builds the casting clip with `BuildSpellAnimQueue` 0x550620:

- the key is `attack kind mask | 0xC0000`, or `| 0xD0000` in combat mode;
- stance 1 uses `| 0x28E0000`; a random side bit is added;
- non-humanoids use 0x2890000.

When the clip is shorter than the cast time, it is padded with a hold entry (clip 0xFF).

At the end of the action (`CompleteOrder`), `CastOrderSpell` 0x54EE10 does this:

1. It takes the spell object and the target point (the display position of the target, or the order position).
2. It pays the mana (`placement +0x34 -= cost * 25/int`, clamped to `0..max`, net 0) or the charge.
3. It calls `CWorldServer::CastSpellMulti(spell, owner, ownerPos, target, point, quiet 0)`.
4. It makes a noise stimulus of radius `stats +0xFC * 2` (kind 0x1A), unless the proto type is 1 (sense school).

A cast is lost when the target leaves the reach (state 5 `CancelAction`), when the order is replaced, or when the unit
dies. A hit reaction does not interrupt it (combat.md 7).

### 4.3 Target selection (`CastSpellMulti` 0x58E850) [V]

- Every spell needs zone kind `world +0x12D64 == 1` (a playable zone) **or** no caster (scripts, traps).
- Possession 0x15, link 0x1B and charm 0x24 are refused for **every** caller. `CastSpell` 0x58E670 has no other caller,
  so these three never run in vanilla. SpellAddon `possessioncharmlink=1` lifts the lock
  ([SpellAddonInfo.en.md](../SpellAddonInfo.en.md)).
- With no filter bits and `targets < 2`: one `CastSpell` on the given target or point.
- Otherwise:
  1. A **point** spell (flag 0x20000000) that is not `ic` gets one cast on the explicit point first (count - 1).
  2. `CollisionMap::FindUnitsNear(casterPos (the point when there is no caster), range +0x34)` collects the candidates.
  3. An explicit unit target is moved to the head of the candidates and is taken first.
  4. The others are taken nearest-first to the target point. Dead ones (`vt[55]`) are dropped.
  5. Each unit must be visible to the caster. For a player this is the known list `player +0x510C`. For monsters it is
     the neighbour list `+0xA94`, else the side mask `+0x12C64`. There is no check without a caster.
  6. Each unit must pass `ComputeCastTarget` and `IsValidTarget`.
  7. One `CastSpell` per unit, until the count is used.

  So a `t2` fireball explodes on the explicit point and on up to two more units.

`CastSpell` 0x58E670:

1. Point-target spells (`0x20000000`) drop the unit. The z of the point = the terrain height.
2. `new CSpellEffect` (0xA8), `Init(world, spell, target, pos, caster, point, quiet)`, then `Update()` once (= `Start`).
3. When the cast is still alive, it is linked into the cast list of the world (`+0x12E28/+0x12E2C/+0x12E30`,
   refcounted). `CWorldServer::Update` ticks it every world tick.

Casting a hostile non-damage kind (0x13, 0x19, 0x1E, 0x20, 0x22, 0x26) on a unit counts as an attack at once:
`UnitAI_OnAttackedBy`, `AggroTable_Add(caster, target, 10)`, alarm flag 0x80000 on both. The damage kinds cause aggro
later, through `TakeHit`.

### 4.4 What the client gets

The client never sees `CSpellEffect`. It receives:

- the effect objects (section 7);
- the buff list (`CMapObject` net section 3: a count, then per buff `{kind, level, 2 bytes, flag +0x10}`);
- the placement (section 0: mana);
- the packed stats.

The HUD spell icons and the camp constructor read the `CSpell` copies in the party items.
`UIItemInfoWin::DrawSpellItemInfo` 0x5EF5D0 formats `spell <id>` texts from `CSpell::GetProto`.

## 5. `CSpellEffect` (0xA8, the per-cast state) [V]

| off | field | | off | field |
|---|---|---|---|---|
| +0x8 | world | | +0x34 | copy of the `CSpell` (`+0x4C` id, `+0x50` buff block, `+0x54` duration, `+0x58` power, `+0x5C` radius, `+0x64` speed, `+0x68` range, `+0x6C` targets, `+0x70` flags) |
| +0xC | flags: bit 0 = continuous hit applied | | +0x90 / +0x94 / +0x98 | main / sound / light `CEffect*` refs |
| +0x10 | position | | +0x9C | volumes placed |
| +0x1C / +0x20 | target / caster refs | | +0xA0 | countdown |
| +0x24 | target point | | +0xA4 | quiet (1 = passive item cast) |
| +0x30 | phase 0 Start, 1 TickFlight, 2 TickActive, 3 done | | | |

Common helpers:

- `PowerFactor` 0x67EAA0 `= pow(clamp(power / protoEffect, 1, 8), 0.33) - 0.2`. It is 1.0 when the proto effect is 0,
  0.8 for an unmodified spell, and ~1.24 for `e2`.
- `AreaFactor` 0x67EB60 is the same formula applied to `pi r^2 / protoArea`.
- The two factors scale the particle sizes, the light radii, the lightning widths and the buff level.
- `Create*` 0x67F170-0x67F7C0 make the effect objects (section 7) and pass them to `CWorldServer::AddEffectObject`.
- `UpdateVolumes` 0x67EFC0 stamps `CAIMap::PlaceObjectVolumes`, so units path around the spell. Walls stamp a half
  circle of radius 0.5 along the wall. Acid fog and campfire stamp a circle of the spell radius. The volumes are removed at
  the end.

### 5.1 The hit record of a spell (`BuildHitRecord` 0x683950) [V]

```
hit[0..6] = 0, hit[element] = 1.0 (3 thermal: fire kinds, 4 chemical: acid, 5 electrical: lightning)
hit[8]  = FLT_MAX   (unresolved: CUnitServer::TakeHit rolls it against the defence)
hit[9]  = power (+0x58)         hit[10] = 1.0 armor factor      hit[11] = 6 whole body     hit[13] = 1.0
hit[12] = 1 for the continuous kinds 5 / 6 / 7 / 8 / 0x27 (OnDamaged direction code), else 0
duration > 1 (continuous): hit[9] *= 4 / duration, hit[10] *= 4 / duration   # applied every 4 ticks -> power in total, armor scaled alike
```
The functions that apply the hit:

- `ApplyHitTo` 0x6835B0: `IsValidTarget`, then `target->vt[31](hit, caster, caster)`. With flag bit 0 the attacker
  argument is 0. So a wall does not trigger aggro again every 4 ticks.
- `ApplyHitArea` 0x683600: every hittable unit within `+0x5C` of `+0x10`. A unit is not hittable when
  `CUnit_IsDeadOrDying` 0x681B80 is true: `+0x324 != 0` or proto `+0x24 < 0.5`.
- `ApplyHitBeam` 0x683730: the units within 0.5 m of the wall line.

Nothing else is special. `TakeHit` (combat.md 4.4) applies the element to the placement armor (where the protection
buffs live) and to the body parts.

### 5.2 The scripts (`Start` 0x67F870 / `TickFlight` 0x681BB0 / `TickActive` 0x682650) [V]

Conventions of the three switches:

- `PF` = `PowerFactor`.
- "light" = `CreatePointLight` with the proto colour `+0x64..+0x6C` and radius `+0x70`.
- "rising" = light velocity `(0, 0, protoRadius / max(1, protoFadeout +0x74))` per tick.
- Sounds are volume 10, radius 50, unless the table says otherwise.
- `CreateParticleEffect(keep, type, pos, scale, intensity, velocity, attachUnit)`.
- Heights: `ground` = world slot 27 (the terrain height of the AI map). `surface` = world slot 28
  (`CWorldServer::GetSurfaceHeight` 0x58A390): the ground + the water depth of the AI cell.
- Every countdown is tested **before** its decrement (`old = c--; if (old < 0) ...`). So "countdown n" lasts n + 1
  ticks.
- `Start` always ends with `UpdateVolumes(kind, place)`. Phase 3 removes the volumes and the three effect objects.

| kind | Start (phase 0) | flight (1) | active (2) |
|---|---|---|---|
| 0, 0x28, 2 arrows | Needs a unit target (typeId 0x50), else done. `CreateArrow`: the arrow starts at the attach point of the caster (types 0x2011 / 0x204E / 0x2012, intensity `PF` (`0.4 * PF` for acid), circle sound `Firearrow` (also for 0x28) / `Acidray`, light colour + radius). Start sound. Countdown 150 | The position follows the `CEffectArrow`. On `arrived` (+0x14C): the hit, and all three objects are removed. Then at the target (xy, z = ground + unit height): hit particle 0x2041 (fire, 0x28) / 0x2042 (acid) attached to the unit, scale `0.7 * PF`. `end.wav`. Light radius x1.5, rising x1.5. Countdown 0x23. An arrow that has not arrived after 150 ticks ends without a hit | countdown, done |
| 1, 0x29 lightning | `CreateLightningToUnit` (width `5 * PF`, style 1 for 0x29), start sound, light at the target. **The hit is applied at once** (unit targets only). Countdown 7 | - | At countdown 0 the bolt and the sound are removed and the light rises. Done when the countdown passes -0x50 (~88 ticks of fading light) |
| 3 fireball | Velocity = the xy direction to the point x `speed / 15` per tick (speed `+0x64`, 5 when <= 0). Particle 0x2000 (keep, scale `0.3 * PF`) at the caster. `+0x17C` = caster id. Target z = surface + 1. Countdown `round(distXY / speed * 15) - 2`, so the blast falls on tick `round(distXY / speed * 15)`. When `distXY >= 1.25 * speed`: a `Fireball\circle.wav` loop that moves with it, else `start.wav`. A light moves with it | Countdown. At old < 0: pos = point, `ApplyHitArea`, the objects are removed, blast 0x2002 (scale `min(PF, AreaFactor)`, then intensity `PF` / radius), `end.wav`, light x1.5 rising x1.5, `StimulusMap::HearSound(caster, 5.0)` (unit casters only), countdown 0x23 | countdown, done |
| 4 invoke lightning | Point z = surface - 3, pos = point. A bolt from 30 m above the point down to it (width `-7 * PF`). Particle 0x2030 (scale = radius, intensity `PF`). `InvokeLight\start.wav` volume 1000 radius 1000. A rising light at point + 5. **Instant `ApplyHitTo` on every live unit within the radius**. Countdown 7 | - | Every tick the current bolt is removed, so it lives one tick. At countdown 5 a second bolt (width -7, not scaled). Done after old < 0 |
| 5 acid column | Particle 0x200C (scale 1) at the point, start sound, rising light, countdown 30 | - | When the countdown reaches 15: `ApplyHitTo` every live unit within the radius. Done at old < 0 (31 ticks) |
| 6 fire wall | Particle wall 0x2010 (keep, scale and intensity `PF`) at the point. Direction = the xy perpendicular of (point - caster). Length = radius (half the wall). Light at ground + 1 with radius `radius + proto radius`. `Firewall\circle.wav` loop. Countdown = duration. Volumes | - | While countdown >= 0 and `countdown & 3 == 0`: `ApplyHitBeam(direction)` and flag bit 0. At -1: `end.wav` where the loop was; the volumes, the loop and the wall are removed; the light rises. Done after -0x50 |
| 7 lightning wall | The same two wall ends (surface + 1), joined by a `CEffectLightning` (width 0). Light (radius + proto radius). `Lightwall\circle.wav`. Countdown = duration | - | Like 6, with the beam = bolt end - bolt start. At -1 the light rises and the volumes, the loop and the bolt are removed. **No** `end.wav` |
| 8 acid fog | Point z = ground + 1. Particle 0x2007 (keep, scale = radius, intensity `PF`). `poison\circle.wav`. Light (radius + proto radius). Countdown = duration. Volumes | - | Every 4 ticks: `ApplyHitTo` every live unit within the radius. At -1: `end.wav` at the point, the light rises, the objects are removed. Done after -0x50 |
| 9..0x11, 0x13, 0x19, 0x1A, 0x1D..0x22, 0x25, 0x26 buffs | With a target: the buff block `+0x50` is copied, `level = trunc(16 * PF)` (objdump: `fsub 0.2; fmul 16.0; call ftol`), buff `+0x10` = quiet, then `target->vt[45] AddBuff(buff)`. **Done at once** | - | - |
| 0x12 fireworks | Point z = ground + 1. Particle 0x2009 (keep, scale `PF`), light, `Firework\%i.wav` (5 files). Countdown = duration | - | Each tick, while the decremented countdown >= 0: `World_ActivateObjectsAround(radius + 5)`, and `AiMemory::SetNoticed(pos)` (the brain memory at `CUnitServer +0xA50`) for every unit within the radius (a lure). At -1: `end.wav`, the particle and the loop are removed, the light rises. Done at -0x51 |
| 0x14 clairvoyance | Pos = point (ground + 1). Particle 0x2018 (scale = radius) at the point, light (radius = spell radius), start sound at the point. Countdown = duration | - | With a player-owned unit caster: the units within the radius are inserted into the known objects of the caster's player (`player +0x20 + 0x50F8`). With any unit caster: `World_ActivateObjectsAround(radius + 5)`. When the decremented countdown hits 10: the end particle 0x2018 (scale `-radius`) and `end.wav`. Done below 0, or when the caster is gone |
| 0x15 possession | Start sound at the target. Countdown = duration | - | With a unit caster that has a player, and a unit target: the target and its neighbour lists (`+0xA90 / +0xAAC`) join the known list of the caster's player. `target +0x8 \|= 0x2000000`. Player `+0x24 = target id`. Objects are activated within `2 * max(sightMult +0x904 x sight, life sense stats +0xC4) + 20` |
| 0x17 vision fog | `CEffectShowVisibility(caster id, target id)` (both are needed), start sound at the target. Countdown = duration | - | Runs while the target exists and is not dead (`vt[55]`) |
| 0x18 healing | Unit target only: `target->CUnitServer vt[21] Heal(power)` (0x5543B0: `UnitStats` heal, recompute, net 0/4). Particle 0x2006 attached (scale `PF`). Unless the cast is quiet and the HP are full (`+0x17E == +0x180`): start sound, and a fading light (negative radius) that rises at the target point. Countdown 30 | - | countdown, done |
| 0x1B link | Needs two different units. Neither may be walking (`vt[54]` = `CUnit +0x278`). The target must not be dead (`vt[55]` = `+0x274`). Else message 0x18 to the caster. Particle wall 0x2014 (scale 1) at the caster, direction = target - caster. `Link\circle.wav`. Countdown = duration | - | A unit is gone, walking or dead -> `end.wav` + message 0x19, done. At the end of the duration: `end.wav` only |
| 0x1C teleport | Particles 0x2019 at the caster (keep, scale 1) and at the point (scale -1, z = ground - 0.2). Start sound and light at the point. Countdown = `max(1, duration) + 30` | - | While the caster lives, at countdown == `max(1, duration)` (30 ticks after the cast): the point takes the caster's z. `CAIMap::CanUnitBeAt(caster, point)` -> `CollisionMap::MoveObjectAndRestamp`. The caster's particle and sound are removed. The caster gets buff 0x1C (frozen for `duration` ticks). `ResetOrdersAndStance`. The light rises. Blocked -> message 0x10 |
| 0x24 charm | Needs two units. Else the phase stays 0 and `Start` re-runs every tick (a leak, reachable only with SpellAddon's unlock). `CUnitServer::OnProvoked(target, caster, caster's intelligence (`CUnitServer +0x200` = `UnitStats +0x20`) + power)` is repeated until the target's player == the caster's player. Each call raises the tame stage ([unit-ai.md](unit-ai.md) 6.9). A refusal -> message 0x1A. Else the charm start sound. Done | - | - |
| 0x27 campfire | Pos = point (ground + 1), countdown = duration, volumes | - | The countdown is **incremented**. Every 4 ticks: `ApplyHitTo` every live unit in the radius (the hit record of kind 0x27: thermal, direction 1). This goes on forever |
| 0x16, 0x23 and unknown | phase 3 at once | | |

## 6. Buffs

### 6.1 The record and the list [V]

`Buff` (0x14 bytes):

| off | field |
|---|---|
| +0 | kind (proto index) |
| +1 | level (client scale) |
| +4 | duration in ticks |
| +8 | power (`CSpell +0x24`) |
| +0xC | radius |
| +0x10 | flag byte = the quiet flag of the cast (`CSpellEffect +0xA4`: 1 for a passive item cast). `Start` writes it. It is 0 for the teleport freeze. It is replicated, but nothing reads it [V] |

`CMapObject +0x194` is a CArray of buffs: `+0x198` data, `+0x19C` count, `+0x1A0` capacity. `CMapObject::Read/Write`
saves it (`Buff_Read/Write` 0x688550/0x6885A0), and net section 3 replicates it.

- `AddBuff` 0x50F1E0 is slot 45. It takes **one** argument `(buff)` (machine code `ret 4`). It does this:
  1. It appends the record. There is no duplicate check. Net section 3 is marked dirty.
  2. `scale = kind in {0x1D, 0x1E, 0x25, 0x26}`. The value is kept in the stack slot of the argument.
  3. `vt[33](scale)` (CUnit: specific slot 19 `RecomputeFromPlacement`).
  4. For stun 0x19 / teleport 0x1C: `vt[46](1)`. This sets flag 0x1000000 (frozen): the unit's `Update` skips
     Think/TickState.
  5. `vt[28]` = `CUnitServer::UpdateFeeblemind` 0x553220 (was `CUnitServer::v49_UpdateFeeblemind`). It sets flag 0x10000000 when a
     0x20 buff exists and the natural attack kind is not 0x10.
  6. `vt[27] ApplyBuffKinds`, only when `scale` is set (the four morph kinds).
- `CMapObjectServer::TickBuffs` 0x515820 is slot 6 and runs every server tick. It does `--duration`. It removes the
  expired records (memmove) and marks section 3 dirty. Then it calls `vt[33]`, `vt[28]`, and `vt[46](0)` when no stun /
  teleport buff is left.
- Dying clears every buff (`ClearBuffs` 0x50F5B0, called from `OnDamaged` and `CMapObjectServer::TakeHit`).
- The readers: `HasBuffKind` 0x50F630 (is there any record of the kind) and `GetBuffValue` 0x50F690 (the largest
  `+8 power` of the kind, 0 when there is none). So for the stat effects, stacking means "the strongest one counts".
  `ApplyBuffKinds` scales by presence only.

### 6.2 What each buff kind does (server) [V]

| kind | reader | effect |
|---|---|---|
| 9 prot_fire, 0x1A antimagic | `UnitStats_Recompute2` 0x524560 | `placement +0x3C` (thermal armor current) `+= max(power 9, power 0x1A)` |
| 10 prot_electro | same | `+0x4C` (electrical) `+= max(power 10, power 0x1A)` |
| 11 prot_acid | same | `+0x44` (chemical) `+= max(power 11, power 0x1A)` |
| 12 / 13 / 14 eagle sight / infravision / detect life | same | `stats +0xB4 / +0xBC / +0xC4` (sight / night sight / third sense) `+= power` |
| 15 / 16 / 17 invisibility / silence / lichdom | same | `stats +0xE4` visibility `-= power x 0.01` (a percentage), `+0xFC` noise radius / `+0xF4` life signature `-= power`, each clamped at 0 [V]. 15 also sets the client flag 0x10000 (`UpdateBuffEffects`) |
| 0x13 stench | same | `stats +0x104 += power` |
| 0x19 stun / 0x1C teleport | `AddBuff` / `TickBuffs` | unit flag 0x1000000 (frozen) while present; client flag 0x40000 for stun |
| 0x1D strengthen / 0x1E weaken | `UnitStats_ApplyRangeBuffs` 0x523D30, `Unit_BuffHPRatio` 0x523DB0, `Unit_BuffSpeedRatio003` 0x5285D0, `ApplyBuffKinds` | damage rolls and ranges x `(1 + 0.003 s) / (1 + 0.003 w)` (capped at 1 for the fraction forms), max HP / max mana x `(1 + 0.005 s) / (1 + 0.005 w)`, morph scale `+-0.4` |
| 0x1F regeneration | `Placement_Regenerate` 0x523740 | HP regeneration rate `*= power` (when > 0) |
| 0x20 feeblemind | slot 49 | flag 0x10000000: no casting (`CanCastAt`, `QueueCastAt`, `SpellUsability` 4) |
| 0x21 speed / 0x22 slow | `UnitStats_Recompute2` | action speed `+= power 0x21 - power 0x22` (`max(1, ...)`), i.e. attack period and cast time |
| 0x25 enlarge / 0x26 shrink | `ApplyBuffKinds` 0x50F2D0 | morph scale `+0xC4/+0xC8/+0xCC += 0.4 * (has 0x25 - has 0x26)` (height skipped for the 0x1D/0x1E pair on humanoids), net section 1 |
| any | `AiSpellInfo_Score` 0x5CF9A0 | the AI never re-casts a buff the target already has (`HasBuffKind`) |

### 6.3 Client visuals [V] (`CMapObjectClientSpecific`)

`UpdateBuffEffects` 0x510B80 reduces the buffs to one record per kind (the highest level). For each kind it attaches a
particle system to the object, scaled by `level / 16`:

- 9 -> 0x2017, 10 -> 0x2016, 0xB -> 0x2015, 0xC -> 0x2044, 0xD -> 0x2045, 0xE -> 0x2046, 0x10 -> 0x204C, 0x13 -> 0x2013,
  0x1A -> 0x201A, 0x1F -> 0x2048, 0x20 -> 0x2049, 0x21 -> 0x204B, 0x22 -> 0x204A.
- 0xF invisibility sets the owner flag 0x10000 (drawn translucent). 0x19 stun sets the flag 0x40000.
- 0x11 / 0x1D / 0x1E play a one-shot scale effect 0x2018 / 0x201B.
- When a kind vanishes, its effect stops and its flags are undone.

`UpdateBuffSounds` 0x5112A0 / `BuffSound_Start` 0x5114D0 play `magic\<Folder>\start.wav` for each new kind and `end.wav`
when it vanishes. 0x20 feeblemind loops `circle.wav`. The folders: 9 Fireshield, 10 Lightsheild, 0xB PoisonShield,
0xC Eaglesight, 0xD Infravision, 0xE Detectlife, 0xF Invisibility, 0x10 Silence, 0x11 Lichdom, 0x19 Stun, 0x1A Antimagic,
0x1D Strengthen, 0x1E Weaken, 0x1F Regeneration, 0x20 FeebleMind, 0x21 Speed, 0x22 Slow, 0x25 Enlarge, 0x26 Shrink.

## 7. Effect objects (`CEffect*`)

### 7.1 Base and lifetime [V]

The layout of `CEffect`:

| off | field |
|---|---|
| +0x4 / +0x8 / +0xC / +0x10 | `CObject`: refcount, flags, id, typeId = kind |
| +0x1C, +0x28, +0x34, +0x44 | the `CObject3D` transform (+0x1C pos) |
| +0x94 | startTick |
| +0x98 | velocity |
| +0xA4 | moving |
| +0xA8 | DeltaCodec: four CMemStreams. +0xF8 is the full net state, +0x120 the delta |
| +0x148 | lastChangeTick |

`SetVelocity` 0x675D50 / `MarkDirty` 0x675CA0 set flag bit 1 and the tick.

On the server:

- `AddEffectObject` 0x58E520 sets `+0x94 = tick` and puts the object into the hash `+0x12DE8`.
- `CWorldServer::Update` calls slot 6 of every effect and removes those that return 0.
- `RemoveEffectObject` 0x58E5D0 removes an object by id.
- The `Remove*` functions of a CSpellEffect drop the server object.

Replication (`ReplicateToPlayer` 0x58B750):

1. The first time, a dirty object goes as message 0x50 `{id, typeId, full state}`. The state is written by
   `WriteNetStateB` 0x675B70 = slot 22, into +0xF8.
2. Later it goes as message 0x51 (the delta, +0x120).
3. On the client, `CPlayerClient::OnMsg50_EffectCreate` 0x668940 creates the class (`CEffectManager::CreateByKind`).
4. `CEffect::ReadDelta` 0x675BA0 -> slot 21 reads the fields (`update` = 0 the first time) -> slot 23 `Activate(update)`
   builds or updates the client resource.
5. The client removes its copy when the server tells it to (`CWorldClient::RemoveObject`).

The vtable has 24 or 25 slots ([hierarchy.md](hierarchy.md)):

| slot | entry |
|---|---|
| 0 | dtor |
| 2 | `InitNetStream` |
| 3 | Done (= Reset) |
| 6 | `Update` (0 = remove) |
| 9/10 | Read/Write (save) |
| 11/12 | ClassName/TypeId |
| 13..17 | the CObject3D transform |
| 18 | `Reset` |
| 19 | `GetPercent` (volume / 100) |
| 20 | `GetPos` |
| 21 | `ReadDelta(update, stream)` |
| 22 | `WriteDelta` |
| 23 | `Activate(update)` |
| 24 | `UpdateAttached` (arrows) |

The particle, light, wall, lightning and arrow classes have the same slots in their own vtables: 0x7435D0, 0x74356C,
0x743630, 0x743690, 0x7436F0. In them, slot 18 is `ResetState`, 21 `ReadDelta` and 23 `Activate`. The wall inherits the
`Activate` of the particle. These vtables have 24 slots. The arrow has 25 (`Reactivate`) [V, vtable dumps]. The arrow has
one 25-slot vtable at 0x7436F0, with ReadDelta 0x67B690 in slot 21 and Activate 0x67B4E0 in slot 23. This is the same
25 slots as the projectile base [V].

### 7.2 The classes (`CEffectManager::CreateByKind` 0x67E170) [V]

| kind | class (size) | fields | server `Update` | client `Activate` |
|---|---|---|---|---|
| 0x48 | `CEffectSound` (0x264) | +0x14C wav name[256], +0x24C volume, +0x250 radius, +0x254 one-shot, +0x258 loop, +0x25C handle | moves with the velocity; removed when the one-shot flag is clear | `CSoundManager::Play3D` 0x6B8600 (loop 1000), `SetChannelPosition` |
| 0x49 | `CEffectAmbientSound` (0x174) | +0x14C names, +0x160 volume, +0x170 handle | - | `PlayToSlots` / `SetChannelParams` (script ambient sounds) |
| 0x4A | `CEffectParticle` (0x180) | +0x158 type, +0x15C scale, +0x160 intensity, +0x164 radius, +0x168 attach unit, +0x16C target point, +0x178 CParticle, +0x17C source unit | flies toward +0x16C at \|velocity\| per tick (z follows the terrain); one-shot types end 60 ticks after the start (0x2019: 120) | `CParticleManager::CreateParticleSystem(type)`, scale / intensity, attach to the unit, pre-run `tick - start` steps (max 30; not for the one-shot types), 0x2002 / 0x2030 add a scorch print, 0x2030 shakes the camera |
| 0x4B | `CEffectPointLight` (0x164) | +0x14C colour, +0x158 radius (< 0 = fading 0x400), +0x15C CLight, +0x160 flags 0x840 | moves; re-adds the light every 16 frames | `CLight` kind 0x31, `CTerrain::AddLight` / `MoveLight` |
| 0x4D | `CEffectLightning` (0x178) | +0x14C from, +0x158 to, +0x164 width, +0x168 CLightning, +0x16C/+0x170 unit ids, +0x174 style | endpoints follow the units | `CLightning::Init(from, to, width, style)`; `InitRandom` every tick (new bolt shape) |
| 0x4E | `CEffectArrow` (0x6C0) | projectile base (+0x14C arrived, +0x150 target, +0x154 from attach point) + embedded particle +0x158 / light +0x2D8 / sound +0x43C, +0x6A0 sound, +0x6A4 colour, +0x6B0 radius, +0x6B4 particle type, +0x6B8 intensity, +0x6BC caster | `ComputeFlightVector` 0x67AAB0: toward the target centre (pos + +0x130 + height/2) at 0.667 m/tick, z >= terrain + 1; `arrived` when closer than a step; returns 0 when arrived | the three sub-effects are activated at the arrow position (`Reactivate` slot 24 moves them every tick) |
| 0x5A | `CEffectWall` (0x18C) | `CEffectParticle` + +0x180 direction (half extent) | as the particle | `ReadDelta` passes the direction to the system (+0x130); the fire wall adds a scorch print |
| 0x5B | `CEffectArrowFigure` (0x19C) | projectile base + +0x158 figure, +0x15C shooter, +0x160 the resolved `Hit` (15 dwords) | as the arrow at 1.333 m/tick; **on arrival `target->vt[31](hit, shooter, shooter)`**, then removed | figure object kind 0x38, model `efar1` / anim `arrow01`, aligned to the velocity (`UpdateAttached` 0x67BEF0) |
| 0x5E | `CEffectShowVisibility` (0x170) | +0x14C viewer, +0x150 watched unit, +0x154 CVisibilityFog, +0x160 cell grid | `SightMap_Build(watched, viewer, grid)` every tick, dirty; removed when a unit is gone | `CVisFogManager::CreateAndRegister`, `RebuildCells` from the grid |
| 0x63 | `CEffectSoundSeq` (0x174) | +0x14C folder, +0x150 file list, +0x164 volume, +0x168 radius, +0x170 slot handle | moves | `PlayOnSlot` sequences (the `circle.wav` loops, `Firework\1..5.wav`) |
| 0x64 | `CEffectMoshka` (0x16C) | the hero's fly (model `unmobi`): not a spell, client only (`SetNamedObjectState` 2.0); +0x14C bird, +0x154 unit id, +0x158 last time, +0x15C timer (float), +0x160 angle, +0x164 radius, +0x168 state | | `CreateBird` / `UpdateFlight` 0x67CEF0 (below) |
| 0x65 | `CEffectTornado` (0x15C) | weather (`UpdateEnvironment` mode 3): particle 0x200A, sound, +0x154 age | after 20 ticks every 8 ticks: every unit within 5 m takes a hit of 100 damage (location 6) | particle + `nature\tornado\circle.wav` |

The ranged attack of combat.md (`FireAttack` 0x54F450) uses kind 0x5B. The hit is resolved when the shot starts and is
carried in the object. The client only animates the figure.

**The sound sequences** (`CEffectSoundSeq::Activate`) [V, machine code]:

- `Activate` hands a next-index callback to `StartStreamSlot` 0x6BA2D0. The stream slot asks for the next file index each
  time the current file ends. A loop flag passes 1000, else 0.
- The file list is the names of the record. The folder name comes first when `+0x14C` is not empty.
- Without a folder:
  - count 1 -> `0x40000000`. This is index 0 with bit 30 = the **loop** flag. `StreamSlot_PlayNext` (at 0x6BA16D) masks
    the bit off and passes it as the `loop` argument of `Play3D`. So a one-file sequence loops.
  - counts 2..5 -> a uniform random index (`r & 1`, `r % 3`, `r & 3`, `r % 5`). `r` comes from the shared 256-entry random
    table `g_0x7A9D40`.
- With a folder: the first call (previous index 0) plays entry 0 (the folder item). Later calls pick `1 + random` among
  the named files. With count 1 the callback returns `0x40000001`: the single file, looped.
- Counts above 5 fall back to the count-1 callback.

**The fly** (`CEffectMoshka::UpdateFlight(time)` 0x67CEF0) [V]. It runs every rendered frame, called from the draw-list
build of the client world (`CWorldClient::RenderObjects` 0x56AFE0). `time` = client tick + frame fraction.

- Each frame: `dt = clamp(time - last, 0, 5)` ticks, `timer -= dt`. The unit is looked up by id each frame. When the unit
  is gone, nothing happens.
- State 0 (approach, timer 200 from `CreateBird`): the goal is the unit + 1.5 m to the side of the bird's approach
  direction, z + 3.2.
  - Within 5 m (xy) -> state 1, timer 100, radius 30, angle = `atan2 - time * 0.2 - 1.5`.
  - Timer out -> a visible point around the unit (`Effect_FindVisiblePointAround`), state 2, timer 150.
- State 1 (circling): the goal is the unit + 1.5 m at angle `time * 0.2 + angle`, z + 3.2.
  - Timer out -> a probe 50 m away (angle + `g_0x7C8430`) at the bird's z + radius.
  - `TraceVisibility(bird, probe) > 0.5` -> state 2 toward the probe, timer 150. Else `radius += 0.5`, and it tries again
    in the next frame.
- State 2 (leaving): when the timer runs out or the bird sits exactly on the goal, slot 18 (Reset) ends it.
- Movement:
  - goal z >= floor height + 0.5. The floor height is client world slot 28, then `CBridgeManager::GetHeightAt`.
  - step length `(sqrt(sqrt(distance to the unit)) * 0.03 + 0.3) * dt`. So it flies faster far from the hero.
  - `ObjGrid_MoveObject`, `AlignToDirection(step)`, animation clock `+= dt`.

### 7.3 `CSpellEffect` -> effect objects

| function | object kind |
|---|---|
| `CreateArrow` 0x67F170 | 0x4E |
| `CreateParticleEffect` 0x67F260 | 0x4A, or 0x5A for the types 0x2010 / 0x2014 |
| `CreateLightningToUnit` 0x67F410 / `CreateLightning` 0x67F500 | 0x4D |
| `CreateSoundEffect` 0x67F580 | 0x48, volume 10 radius 50 |
| `CreateSoundSeq` 0x67F660 | 0x63 |
| `CreatePointLight` 0x67F7C0 | 0x4B, colour / radius from the proto `+0x64 / +0x70` |

The main object is kept at `+0x90`, the sound at `+0x94`, the light at `+0x98`. `RemoveEffectObjects` 0x67ED60 drops all
three. The end effects of the walls do not remove the light. They give it a drift velocity (`LightDriftVector` 0x67EC40)
and let it fade (negative radius -> flag 0x400).

## 8. Client side summary

The client computes nothing about spells. It does only this:

- It shows the spell icons and the usability from the item copies (`SpellUsability`).
- It sends the cast request: `CPlayerServer::OnMsg32_CastAt` 0x6708D0 / `CPlayerServer::OnMsg33_CastOn` 0x670820 (was
  `CPlayerServer::OnMsg_CastAt/On`) -> `AiLogicPlayer::CastAt/On` -> `QueueCastAt/On`.
- It plays the cast clip it receives (combat.md 8).
- It draws the effect objects (7.1) and the buff visuals (6.3).
- It reads the mana from section 0 (`CUnit +0x182`).

The hit effects of damage spells are the particles that the server creates (0x2041 / 0x2042 / 0x2002), not the melee
blood prints.

## 9. Function index

Database: SpellsDb::Load 0x684550, dtor 0x684390, PerkMap_FindOrInsert 0x684B20, SpellProto::SerializeFields 0x683B80, PerkProto::SerializeFields
0x683AF0, SpellSetRecord::SerializeFields 0x683D40, SpellProto_FindByCode 0x68C820, PerkProto_FindByCode 0x68C920, SpellProto_FindCodeByName 0x6893F0,
PerkProto_FindByName 0x6894B0, SpellsDb_ListSpellNames 0x689570, ListPerkNames 0x689610.
CSpell: ctor 0x68B1F0, Init 0x68B320, InitFromProto 0x68B430, FillInfo 0x68B370, FillFromId 0x68B410, IsValidTarget 0x68B4C0, GetElementIndex 0x68B700,
IsHostileSpell 0x68B770, HasItemPerk 0x68B7C0, Read 0x68B860, Write 0x68B920, GetProto 0x68BA20, GetPerkCount 0x68BA60.
Container / constructor / manager: CSpellContainer ctor 0x68BA80, Init 0x68BD80, AddRune 0x68BE30, RemoveRune 0x68BE80, IsPerkKindAllowed 0x68BEC0,
Finalize 0x68BF60; CSpellConstructor ctor 0x683FF0, SetManager 0x6841A0, BeginConstructSpell 0x6841E0, EndConstructSpell 0x684250, AddRune 0x6842A0;
CSpellManager ctor 0x688840, Done 0x688B40, CreateByKind 0x688CD0, ClearRegistry 0x688D70, CreateContainer 0x688EB0, CreateSpellById 0x688EC0,
CreateSpellByName 0x689030, CreateSpellWithPerks 0x689310, SpellRegistry_ctor 0x688660 / Destroy 0x6886F0.
Casting: QueueCastAt 0x554D00, QueueCastOn 0x554F50, CanCastSpell 0x54B950, CanAffordSpell 0x54BF80, CanCastAt 0x54C2F0, ComputeCastTarget 0x54BBC0,
PrepareCastParams 0x54BCB0, BuildSpellAnimQueue 0x550620, CastOrderSpell 0x54EE10, TickPassiveSpells 0x552B90, RebuildEquipmentLists 0x5528F0,
TriggerWeaponSpell 0x54F850, TriggerArmorSpells 0x54F8E0, OrderIsOffensiveSpell 0x54B580, MagicSkill 0x527EB0, ManaCostFactor 0x523CD0,
CWorldServer::CastSpellMulti 0x58E850, CastSpell 0x58E670, Update 0x58DCD0, RemoveObject 0x5935C0, CreateSpellItemByName 0x594BC0,
CItemManager::CreateSpellContainer 0x6AD1E0, CMagicTrapObject::CastAtTargets 0x52A4B0, Spell_GetAiCategory 0x5CEDC0, AiSpellInfos_Build 0x5CEED0.
CSpellEffect: ctor 0x67E510, dtor 0x67E5D0, Init 0x67ECB0, Update 0x67E6D0, Start 0x67F870, TickFlight 0x681BB0, TickActive 0x682650, BuildHitRecord 0x683950,
ApplyHitTo 0x6835B0, ApplyHitArea 0x683600, ApplyHitBeam 0x683730, PowerFactor 0x67EAA0, AreaFactor 0x67EB60, LightDriftVector 0x67EC40, UpdateVolumes 0x67EFC0,
Create* 0x67F170 / 0x67F260 / 0x67F410 / 0x67F500 / 0x67F580 / 0x67F660 / 0x67F7C0, RemoveEffectObjects 0x67ED60, OnObjectRemoved 0x67EF00,
NotifyCasterPlayer 0x67EF90, Read 0x67E7D0, Write 0x67E960, CUnit_IsDeadOrDying 0x681B80.
Buffs: Buff_Read 0x688550, Buff_Write 0x6885A0, Buff_Clear 0x688510, Buff_TickDuration 0x688530, CMapObject::AddBuff 0x50F1E0, ApplyBuffKinds 0x50F2D0,
ClearBuffs 0x50F5B0, HasBuffKind 0x50F630, GetBuffValue 0x50F690, CMapObjectServer::TickBuffs 0x515820, UpdateFeeblemind 0x553220 (was v49_UpdateFeeblemind),
UnitStats_Recompute2 0x524560, ApplyRangeBuffs 0x523D30, Unit_BuffHPRatio 0x523DB0, Placement_Regenerate 0x523740, SpellUsability 0x52F820,
UpdateBuffEffects 0x510B80, UpdateBuffSounds 0x5112A0, BuffSound_Start 0x5114D0.
Effects: CEffectManager::CreateByKind 0x67E170, CEffect::ResetState 0x675BE0, SetVelocity 0x675D50, MarkDirty 0x675CA0, ReadDelta 0x675BA0, WriteNetStateB 0x675B70,
AddEffectObject 0x58E520, RemoveEffectObject 0x58E5D0, ReplicateToPlayer 0x58B750, CPlayerServer::SendMsg50_EffectCreate 0x66DDE0 (SendMsg50_Objects), CPlayerServer::SendMsg51_EffectUpdate 0x66E020 (SendMsg51_Objects),
CPlayerClient::OnMsg50_EffectCreate 0x668940 (OnMsg_WorldObject);
CEffectSound 0x675DD0 (Reset 0x676200, Update 0x6762F0, Play 0x6763A0, ReadNet 0x676430), CEffectSoundSeq 0x676760 (Activate 0x676C00, Update 0x677250),
CEffectAmbientSound 0x677510 (Activate 0x677950), CEffectPointLight 0x677D30 (ResetState 0x6780C0 (Reset), Update 0x6781B0, Activate 0x6782D0, ReadDelta 0x678520),
CEffectParticle 0x6787B0 (ResetState 0x678A90 (Reset), GetPos 0x678BA0, Activate 0x678CF0, ReadDelta 0x678D30, CreateParticleSystem 0x678EC0, Update 0x6795C0,
SetTargetPos 0x679310, SetIntensityRadius 0x6792E0), CEffectWall 0x6797E0 (SetDirection 0x679C30, ReadDelta 0x679C70), CEffectLightning 0x679FC0
(Activate 0x67A370, ReadDelta 0x67A490, SetEndpoints 0x67A6B0, SetUnits 0x67A890, SetStyle 0x67A8C0, Update 0x67A8F0), CEffectArrow 0x67AE30
(ComputeFlightVector 0x67AAB0, Update 0x67AC90, SetTarget 0x67AC70, Reactivate 0x67B450, Activate 0x67B4E0, ReadDelta 0x67B690), CEffectArrowFigure 0x67BB90
(Reset 0x67BAA0, Update 0x67BE20, UpdateAttached 0x67BEF0, Activate 0x67BF20, ReadNet 0x67C080), CEffectShowVisibility 0x67C340 (SetUnits 0x67C640,
Activate 0x67C660, Update 0x67C840, ReadNet 0x67C6B0), CEffectMoshka 0x67C950 (UpdateFlight 0x67CEF0, CreateBird 0x67D420, SetFlight 0x67DA50),
CEffectTornado 0x67D670 (Update 0x67DBD0, Activate 0x67DF10), Effect_FindVisiblePointAround 0x67CD90.

## 10. What is not known

- No open question is left on this page about how the spell code works.
- One bug candidate is open. It is not in [SpellAddonInfo.en.md](../SpellAddonInfo.en.md). Charm 0x24 (`Start`
  0x67F870): a non-unit target or a missing caster jumps past `phase = 3`. So `Start` re-runs every tick and the cast
  record never dies. This cannot happen in vanilla, because `CastSpellMulti` refuses charm. It can happen with
  SpellAddon's unlock and a script charm without a caster.

## 11. Corrections to earlier notes

This page was first written on 2026-10-27 from the typed Ghidra decompiles. Later work rounds re-read parts of it. When
each part was checked:

| part | checked |
|---|---|
| `Start`, `TickFlight`, `TickActive` (section 5.2), `Finalize` (section 3.1), `SpellsDb::Load` (section 2), `UpdateFlight` (section 7.2), plus the cross note from the world-server notes ("ws") | deep read 2026-11-06 |
| the zone / caster rule and the refused kinds of `CastSpellMulti` (section 4.3) | re-read 2026-11-06 |
| the low 16 bits of the spell id are always 0 (sections 1 and 3.2) | corrected 2026-11-06 |
| the buff `+0x10` flag byte (section 6.1) | 2026-11-06 |
| `AddBuff` has one argument (section 6.1) | 2026-11-06, machine code |
| the effect vtables (section 7.1) | vtable dumps 2026-11-06 |
| the `CEffectSoundSeq::Activate` callbacks (section 7.2) | 2026-11-03 from the machine code; the loop flag corrected 2026-11-06 |
| buffs 15 / 16 / 17 (section 6.2) | deep read 2026-11-03 |
| shapechange and comprehend are not given out (section 2.2) | data check 2026-11-03 |
| campfire 0x27 never ends (section 2.2) | bug candidate of the 2026-11-06 deep read, then settled as design ([bugs.md](bugs.md) #16) |

The old claims that turned out wrong:

1. [combat.md](combat.md) 7 and `CUnitServer::v49_UpdateSilenced`: buff kind 0x20 is **feeblemind** (proto 32), not
   silence. Silence is buff 0x10 (proto 16), and it reduces the noise radius. The flag 0x10000000 means "cannot cast".
   The same holds for `CUnit::SpellUsability` state 4.
2. `combat.md` 4.3 / `structs.tsv` `Hit +0xC spellDir`: hit[3..5] of a spell are the **element weights** (thermal /
   chemical / electrical = 1.0), not a direction. The direction code of a spell is hit[12] (1 for walls / fog / column /
   campfire). `Hit_HasDirection` really means "has an elemental factor" (the caller treats it as a spell hit).
   `combat.md` "damage spells ... death kind 7": this was not seen in the spell code.
3. `combat.md` 5 "buffs 15/16/17 subtract from the resistance pairs, 19 adds": the pairs `+0xE0..` are the
   detectability values (visibility / noise / smell). The resistances are the placement armor pairs: +0x3C / +0x44 / +0x4C
   get the protections.
4. Old `functions.tsv` names:
   - `CSpellEffect::GetRangeFactor`: `+0x58` is the power (effect), so the function is the power factor.
   - `IsDamageSpell` is the hostile-spell list (it includes weaken, slow, charm ...).
   - `Buff_TickDuration` 0x688530 is the buff duration tick.
   - `SpellCaster_*` are `CSpellEffect` members.
   - `CUnitServer::RebuildEquipmentLists` 0x5528F0 also rebuilds the passive spell list.
5. [game-memory.md](../game-memory.md) "Spells": the constructor description is confirmed. Additions: the script / item
   syntax uses the **code** column (`fireball{e1;r1}`). The `d` and `t` runes truncate `v * protoValue`. The final mana
   value is `max(proto, computed)`. `+0x4C` ("field 14") is the cast time in action frames. "A container carried in the
   items but not worn is not castable" is the inventory slot rule.
6. `structs.tsv` `CMapObject +0x198`: the record is `{kind byte = proto index, level byte, duration, power, radius}`.
   `CUnitServer +0x920` holds nodes `{next, prev, item ref, countdown, keep}` of the `ic` items.
7. [hierarchy.md](hierarchy.md) "24-slot effects": `CEffectArrowFigure` and the projectile base have 25 (slot 24
   `UpdateAttached`). `CEffectMoshka` and `CEffectTornado` are not spell effects (hero fly, weather).
8. This page, 4.3 / 2.2: "possession / link / charm need game mode 1 or no caster" is wrong. `CastSpellMulti` refuses
   those three for every caller, and the "zone kind 1 or no caster" rule applies to **every** spell. `CastSpell` has no
   other caller, so their scripts never run in vanilla. Also "an explicit unit target gets the first cast (skipped for
   `ic`)" is wrong: the explicit **point** of a point spell gets the first cast (skipped for `ic`). An explicit unit is
   only put first among the unit candidates.
9. This page, 2.2 / 5.2 charm: "`OnProvoked(caster, power + target +0x200)`" is wrong. The value is the **caster's**
   `CUnitServer +0x200` = its intelligence (`UnitStats +0x20`) + power.
10. This page, 2.2 teleport: "after `max(1, duration)` ticks the caster is moved" is wrong. It moves 30 ticks after the
    cast and is then frozen for `duration` ticks. `CollisionMap::MoveUnit` is `MoveObjectAndRestamp`.
11. This page, 2.2 / 5.2 campfire: "for `duration`" is wrong. The campfire never ends (`TickActive` increments its
    countdown).
12. This page, 6.1 / 5.2 and the old open-questions list: `AddBuff(buff, applyScale)` / `AddBuff(buff, quiet)` is wrong. There is one argument
    (machine code `ret 4`). The "applyScale" byte is a local (is the kind one of the four morph kinds), stored in the
    stack slot of the argument. Ghidra showed it as `unaff_retaddr`. `ApplyBuffKinds` runs for the four morph kinds only.
    The quiet flag travels as buff `+0x10`.
13. This page, 5.2 link: "both must be idle units (`vt[54]` / `vt[55]` clear)" is wrong. `vt[54]` = walking
    (`CUnit +0x278`), `vt[55]` = dead (`+0x274`). The walking test applies to both units. The dead test applies to the
    target only at the start, and to both units later. Message 0x19 comes only when the link breaks, not at the normal
    end. Lightning wall (7): there is no `end.wav` (only the fire wall and the fog play one).
14. This page, 5.2: `AiMemory::UpdateLastSeen` (fireworks) is now named `AiMemory::SetNoticed`. The radius of possession
    uses `max(sightMult x sight, stats +0xC4)`, not the sight alone. The first bolt of invoke lightning lives one tick
    (every `TickActive` tick removes the main effect). The second bolt has a fixed width -7.
15. Old `functions.tsv` names `CAIMap::GetCell` 0x5BBB20 / `CWorldServer::GetTerrainCell` 0x58A390 (world slot 28,
    "Passability"), now `CAIMap::GetSurfaceHeight` / `CWorldServer::GetSurfaceHeight`. They return a **float height** =
    (cell u16 `+4` + water depth `+6 & 0x3F`) / `CAIMap +0x120` (0 outside the map). That is the water surface or the
    ground height, not a cell pointer (machine code 0x5BBB9C..0x5BBBCC: `fild; fdiv [ecx+0x120]`). Slot 27 is the ground
    height alone.
16. The spell id: the low 16 bits are always 0 (section 3.2). The sequence is never generated.
17. `CEffectSoundSeq::Activate`: the earlier "modes" are the next-index callbacks of section 7.2. In the count-1 case,
    bit 30 of `0x40000000` is the loop flag, so a one-file sequence loops.
18. The `CEffectArrow` vtable: [data/vtables.tsv](data/vtables.tsv) had split it into 18 slots + a 7-slot "vtable" at
    0x743738 (= 0x7436F0 + 18 x 4). That part holds ReadDelta 0x67B690 (slot 21) and Activate 0x67B4E0 (slot 23). An
    older note on this page said 18 slots. It is one 25-slot vtable (section 7.1).
19. The buff `+0x10` flag byte: `Start` writes the quiet flag there (section 6.1). Nothing reads it. 0x5ED710, once
    suspected as a reader, is an unrelated `ItemLink::Clone`.
20. Function names on this page that differ from `functions.tsv` now use the `functions.tsv` name, with the old name in
    parentheses: `CUnitServer::UpdateFeeblemind` 0x553220 (`v49_UpdateFeeblemind`), `CPlayerServer::OnMsg32_CastAt`
    0x6708D0 / `OnMsg33_CastOn` 0x670820 (`OnMsg_CastAt/On`), `CPlayerServer::SendMsg50_EffectCreate` 0x66DDE0
    (`SendMsg50_Objects`), `CPlayerServer::SendMsg51_EffectUpdate` 0x66E020 (`SendMsg51_Objects`),
    `CPlayerClient::OnMsg50_EffectCreate` 0x668940 (`OnMsg_WorldObject`), `CEffectPointLight::ResetState` 0x6780C0 and
    `CEffectParticle::ResetState` 0x678A90 (`Reset`).
