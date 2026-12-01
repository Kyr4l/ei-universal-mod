# The unit AI in game.exe (perception, AiMemory, Brain, the AiLogic motivations)

This page describes the unit AI of game.exe. It covers how a unit perceives other units (sight, hearing, sense of life),
what it remembers (`AiMemory`), how its brain (`Brain`) picks a motivation (the `AiLogic*` classes), how it chooses targets
and spells, and which orders it gives to its unit. It was written from the typed Ghidra decompiles of the Russian
`EIStarter OBT-1/Engine/game.exe`. These address ranges were read:

- 0x5C8B00-0x5CDF00: the perception module (`StimulusMap`, `AiMemory`).
- 0x5CDFB0-0x5D0A50: the spell scoring (`AiInfo`, `AiSpellInfo`, `AiSpellInfos::ChooseTarget`).
- 0x5D0A50-0x5D3760: the motivations (`AiLogic*`).
- 0x5D3760-0x5DA2B0: the party logic and `AiLogicPlayer::InitFields`.
- The callers that matter: `CUnitServer::Update` 0x552300, `AiAcknowledge` 0x5AEA40, `PlayerRelations` 0x4554B0, the `.mob`
  logic reader 0x46CBC0, and the script commands in `gs-functions.md`.

This page replaces `docs/monster-ai.md` and the AI paragraphs of `docs/game-exe/hierarchy.md`. Section 12 lists every point
where they disagree with this page.

Pages next to this one:

- Movement itself (`CAIMap::FindPath`, `CMover`) is in `docs/game-exe/pathfinding.md`.
- The combat orders that the AI gives (`CUnitServer::QueueOrder*`, `ApproachTarget`, `TakeHit`) are described on the combat
  page ([combat.md](combat.md)). This page gives only their parameters.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual addresses
(VAs) in game.exe. Offsets are in bytes. A "tick" is the server world tick (`CWorldServer +0x64`, 0x7AFFC4), about 18 per
second. Distances are in metres.

The range 0x470000-0x474000 holds no AI code: it is the 3DS scene converter. The motivation name strings are in .rdata at
0x78D354 / 0x791E4C... Only `Brain::Tick` reads them.

## Summary: how to re-implement it

1. **Every living unit runs the AI every tick.** `CUnitServer::Update` 0x552300 calls, in this order:
   - `AiMemory::ComputeDetectionFactors` (player units only: the eye / ear icons);
   - `AiAcknowledge::Tick` (voice lines);
   - **`Brain::Tick`** 0x5D53B0;
   - `PropagateAlarm`;
   - the order machine (`Think`, `TickState`).

   There is no AI thread. The brain is not scheduled once every N ticks. Only two things are throttled: the neighbour scan
   (every 8..11 ticks) and the follow logic (every 8 ticks).
2. **Perception is `AiMemory::Tick`, which runs inside `Brain::Tick`.**
   - The unit keeps a neighbour list: the units within `2 x max(sight range, sense-life range)`.
   - For every neighbour it runs a *vision* test (range product, view cone, `CAIMap::TraceVisibility`), a *peripheral* test
     and a *sense-life* test.
   - A seen unit stays seen until it is farther than 1.05 x both ranges. **Exception: an AI unit never drops a seen enemy by
     distance.** It drops it only when the enemy dies or is forgotten.
   - **Hearing** is driven by events. Footsteps, attacks, casts, loot and spell hits call `StimulusMap::HearSound`. Every
     enemy listener within `hearing x loudness` gets a *heard sound record*. The record fires 26 ticks later. It sets the
     **noticed position** with an *interest* of 900. The interest then decays by 3 per tick.
   - Smell and the footstep `StimulusMap` grid are **dead code**.
3. **Each unit has one brain** (`CUnitServer +0x980`). The brain holds a list of *motivations*: `AiLogic*` objects of
   kinds 0..10.
   - Every tick, the `Evaluate` of every motivation returns a priority: stationary logics 50, Suspection = the interest,
     Aggression 10000 when it has a target, Fear 15000 / 3000 / interest / 6, Player 10, Tamed 1e8.
   - The current motivation gets +100.
   - The best one becomes current. `End` runs on the old one and `Begin` on the new one. Then the `Update` of the current one
     runs.
   - The set of motivations comes from the unit's `.mob` logic slot (`Brain::BuildFromLogicSlot` 0x5D6630: Model + AggrMode)
     or from script commands.
4. **Targets.** `AiSpellInfos::ChooseTarget` 0x5D0030 scores every pair (spell or weapon) x (candidate) with
   `AiSpellInfo_Score` 0x5CF9A0. The score is:
   - the damage minus the target's absorption,
   - minus 25 per metre of distance for attacks (250 per metre beyond the range for support spells),
   - minus 2 x the number of hits needed to kill.

   It keeps the best pair that is reachable (`Brain::TryAttackTarget` = a path + `CanReachOrderTargetFrom`). For monsters
   the candidates are the seen enemies (`AiMemory::CollectHostiles`). For heroes they are the units that attack the party
   (`CollectAttackers` + `CollectCallers`).
5. **Outputs** are queued unit orders: `QueueOrderMoveTo(pos, 0, 0, 1e6)`, `QueueOrderDirectMove` (was `QueueOrderTurnTo`),
   `QueueOrderAttack(target, 6, 0, msg)`, `QueueCastOn(slot, target, 0)` and `QueueOrderSit` 0x555200 (sit; was
   `QueueOrderKindB`). There are two more outputs:
   - `CallForHelp`: a heard-sound record in every friend within the Help radius.
   - The **alarm** (`CWorldServer::ActivateLogicSlot`): every AI unit switches to another `.mob` logic slot.
6. **Relations** are two 32-bit masks per unit:
   - `CUnit +0x244 alarmMask`: the sides that are enemies. Its first value is the forced row of the `.mob` diplomacy. It
     grows when the unit is attacked or alarmed, and by `SetEnemy`.
   - `CUnit +0x248 attackableMask`: all sides by default. Taming clears bits.
   - `IsPlayerInMask(me, other) = bit(other.side) & both`.

   Everywhere else, "friend" means the `PlayerRelations` row bit (`g_0x7C2BC4[my side] & bit(other side)`).

## 1. Conventions

| Thing | Value |
|---|---|
| unit record | `CUnit` (+0x1c/+0x20/+0x24 position, +0x34 quaternion, +0x250 side = .mob player number, +0x24c owning CPlayer or 0 = AI, +0x240 the `CUnitServer`) |
| server part | `CUnitServer` (`CUnit +0x240`): +0x1e0 `UnitStats`, +0x164 state (0 walking 1 turning 2 standing 3 one-shot anim 4 loop anim 5 action wind-up 6 idle: combat.md 2.1), +0x190 current order / +0x1b4 queued order, **+0x980 Brain (0x190 bytes, embedded)**, +0xa50 AiMemory (= brain +0xd0), +0xb10 AiAcknowledge |
| brain pointer arithmetic | The decompiles write `brain[1].field_x` for brain +0xc4 + x and `brain[2].field_x` for brain +0x188 + x (Ghidra sized `Brain` at 0xc4) |
| "enemy" | `CUnit::IsPlayerInMask(me, other)` 0x530150 = `(1 << other.side) & me.alarmMask & me.attackableMask` [V] |
| "friend" | `g_0x7C2BC4.friends[me.side] & (1 << other.side)` (`PlayerRelations`, loaded from the .mob diplomacy). `CWorldServer +0x12c64` is a second object of the same class; the server-side combat code uses it [V] |
| interest | `AiMemory +0x18`, 0..1000. Every tick `+0x1c` (a negative value) is added to it. It is the Suspection priority |
| priority | The int that a motivation's `Evaluate` returns. The current motivation gets +100. Guard/Sentry/Follow 50, Patrol 50 / -1000, Suspection = stay (interest), Aggression 10000 / -1000, CorpseWatcher -1000, Fear 15000 / 3000 / 350 / interest/6 / -1000, Player 10, Tamed 100000000 [V] |
| random | `Isaac_NextWord(0x7A9D40)` / the table `g_0x7A9D48[DAT_0x7A9D44]`. `x % 1001 == 1` is the 1/1001 "idle sound" roll. `x % 11 == 0` is the 1/11 "random animation" roll |
| AiInfo | The global block `g_0x7C53F8` (section 3.1). The values `DAT_0x7C53FC..` of older notes are its fields |

## 2. The tick

### 2.1 `CUnitServer::Update` 0x552300 (vt slot 6, every tick for every unit the world updates) [V]

When the unit is alive (`CUnit +0x274 == 0`), these steps run:
1. The stats regenerate and are recomputed (`Placement_Regenerate`, `UnitStats_Recompute2`).
2. **Footstep**: when `(worldTick & +0x914 footstepTickMask) == 0`, `StimulusMap::EmitFootstep` 0x5C9770 runs (section 4.4).
3. `TickPassiveSpells`.
4. Player-owned units only (`+0x24c != 0`): `AiMemory::ComputeDetectionFactors` writes `CUnit +0x4c8` (replicated,
   section 4.6), and the idle-voice counter `+0x938` runs.
5. `AiAcknowledge::Tick` 0x5AEA80 (section 5.5).
6. **`Brain::Tick`** 0x5D53B0.
7. `CUnitServer::PropagateAlarm` 0x552E00 (section 5.3).
8. In states 0..2 / 6, without the flag 0x1000000 and with `+0x144 == 0`: `Think` 0x54B390 (dispatches the queued order),
   `TickState` and `TickAnimation` (combat page).

When the unit is dead: it sinks. Once, `OnUnitDied` runs, then `Brain::Reset` (AI units) or the player's vt[20]. The orders
are set to kind 9.

**Which units are updated.** `CWorldServer::TickActiveObjects` 0x58D670 calls vt[6] on every object of the *active* hash
`+0x104` (mode 1), or on all objects. Each unit has a countdown `CMapObject +0x174`. `CWorldServer::ActivateObject` 0x58D5D0
sets it to `(ptr >> 5 & 0xf) + 0x80` ticks. When it runs out, the unit is deactivated, unless one of these is set:
`CUnitServer +0x174 fighting`, `brain +0x37 alwaysActive` or `brain +0x18c enemySeen` [V]. These events activate a unit
(again):
- damage (`TakeHit`);
- its `.mob` AlwaysActive bit (`BuildFromLogicSlot`);
- `ActivateLogicSlot` (the alarm);
- a player nearby: `ActivateObjectsAround` runs around every tracked unit, with the radius sight x 2 + 20 m, in playable
  zones (world-server.md 4.3) [V].

### 2.2 `Brain::Tick` 0x5D53B0, order of operations [V]

```
1  alarm countdown: +0x34 alarmFlag && +0x40 wait > 0 -> wait--; at 0 and +0x35 alarmSlot != 0:
     CWorldServer::ActivateLogicSlot(alarmSlot, unit pos, force 0) ; AiAcknowledge::Request(8)        (section 5.4)
2  +0x4c idleSpeedFactor = (30 f + 1) / 31                                                             (towards 1.0)
3  AiMemory::Tick 0x5CB700  -> ignore pairs ttl--, heard sounds, StimulusMap::UpdateVision, interest += decay   (section 4)
4  +0x18c enemySeen = some unit of the SEEN list is IsPlayerInMask-enemy and alive
5  return while the unit is in state 5 (an action: attack / cast / use wind-up, combat.md 2.1)
6  enemySeen && !alarmFlag && alarmCondition +0x3c in {0, 2} -> alarmFlag = 1
7  MOTIVATION: best = current ? current->Evaluate(brain) + 100 : none (must be > 1);
     for every other logic: p = logic->Evaluate(brain); p > best -> best
     change -> log "Unit %i new motivation %s with power of %i"; kinds 3/4/5/7 with alarmCondition == 2 -> alarmFlag = 1;
               old->End(brain) (slot 7); new->Begin(brain) (slot 6); current = new
8  current ? current->Update(brain) (slot 5) : (target +0x2c released, order kind 0)
9  attacker +0x30 released; the friendly-corpse list (AiMemory +0x78) emptied
10 ORDER bookkeeping by brain +4:
     0 -> CUnitServer::ClearQueuedOrder
     1 (move) -> kind 0 once the unit's current / queued order is neither 1 nor 2
     2 (move + idle actions) -> Brain::TickMoveOrder 0x5D7520                                           (section 8.2)
     3 (attack) -> Brain::CheckOrderTarget 0x5D76A0
     4 (cast) -> kind 0 once no cast order (4 / 5) remains; the target goes to the ignore pairs for 15 ticks when the unit's
               CUnitServer +0x18C moveDone is set (the cast was dropped unreached)
     5 (interact) -> kind 0 once no interact order (6) remains
     6 (follow) -> Brain::TickFollow 0x5D6F90                                                           (section 8.3)
```
The `Evaluate` of *every* motivation runs every tick. Several `Evaluate`s have side effects:
- Suspection adopts the noticed position.
- CorpseWatcher pops a corpse.
- Aggression picks its target.
- Fear computes its kiting spot.

## 3. Data

### 3.1 `AiInfo` (global 0x7C53F8, 0xcc bytes; static defaults `AiInfo_StaticInit` 0x5CDFB0, overridden by `aiinfo.res` in `AiInfo_Load` 0x5CE0F0 from `main`) [V]

| off | key | default | used by |
|---|---|---|---|
| +4 | [Logic] GuardStayTime | 10 | guard idle time (x 15 ticks per turn); sentry with a 1/11 chance |
| +8 | SentryStayTime | 10 | sentry idle time |
| +0xc | FollowMinDist | 2 | `TickFollow`: stops inside this distance |
| +0x10 | FollowMaxDist | 4 | `TickFollow`: walks beyond this distance. Party cohesion: `2 x 4 + 1 = 9 m` run / `1.4 x 4 + 1 = 6.6 m` walk |
| +0x14 | GuardRadius | 10 | default guard radius (`GuardPoint_Init` 0x5D0B70 uses it when the radius is < 0) |
| +0x18 | CallForHelpRadius | 7 | goes to `brain +0x38` when the .mob Help equals CallForHelpRadiusDefault |
| +0x1c | CallForHelpRadiusDefault | 7 | the "not set" marker |
| +0x20 | FollowLimit | 15 | **no reader** |
| +0x24 | PlayerCallForHelp | 16 | `Brain::CollectCallers` radius (party help) |
| +0x28 | RangedRunDist | 4 | Fear kiting distance while Aggression is current |
| +0x2c | RangedAttackDist | 7 | Fear kiting distance otherwise |
| +0x30 | SwarmRadius | 10 | `Regroup`: attackers around the move target |
| +0x34.. | [RPG] HumanCrossAnimationSpeed 1, BackstabAdd 3, BackstabMult 0, RotateSpeedMult 100, DamageLevel1 0.5, DamageLevel1Value 0.5, DamageLevel2 0, DamageLevel2Value 0.33, DamageLevelRunLimit 0.5, Int1ExpBonus 0.2, HP_Val_1..5 25 30 50 1.1 1.61, MP_Val_1..5 same, Skill_Val_1 50, Skill_Val_2 5, Perk_Power_Base 2, Consider_Modifier 200, Consider_Log_Base 1.61, Item_Durability_Critical 0.3 (+0xa4) | | combat / stats (not AI) |
| +0x98 / +0x9c | [LMP] Lost_Money 0.1, Lost_XP 0.1; +0xa0 [Scenario] QuestsToRespawn 3 (int); +0xa8 / +0xb4 / +0xc0 [DifficultyLevels] Absorption / Attack / Defence [3] = 1 | | |

`FollowLimit` (+0x20 = 0x7C5418) has no reader: no instruction in the exe refers to that address. The AiInfo block is only
addressed through its base 0x7C53F8, by the static init and by the aiinfo.res loader in `main` [V].

`normal.dat` of `aiinfo.res` (0x400 dwords) is loaded into `g_0x7C43C4` by `StimulusMap::Load`. Nothing reads it. The only
reference to 0x7C43C4 in the whole exe is the `rep movs` of the load (0x5C94E6) [V].

### 3.2 The senses (`UnitStats`, `CUnitServer +0x1e0 + off`; units.db columns "Senses *" / "Detections *" / "Skills Peripheral") [V]

| CUnitServer | stats | column | meaning |
|---|---|---|---|
| +0x224 | +0x44 | (race table) | `viewConeCos`: cos of the half view angle; heroes -2 (see all round) |
| +0x228 | +0x48 | Skills Peripheral | peripheral vision range |
| +0x290 / +0x294 | +0xb0 / +0xb4 | Senses Sight | base / current sight range |
| +0x298 / +0x29c | +0xb8 / +0xbc | Senses Infra | night vision in % (perk 0xf adds `level x infra / 100`) |
| +0x2a0 / +0x2a4 | +0xc0 / +0xc4 | Senses SenseLife | life sense range |
| +0x2a8 / +0x2ac | +0xc8 / +0xcc | Senses Hearing | hearing range (x loudness) |
| +0x2b0 / +0x2b4 | +0xd0 / +0xd4 | Senses Smell | smell (dead feature) |
| +0x2b8 / +0x2bc | +0xd8 / +0xdc | Senses Tracking | footstep sight (dead feature) |
| +0x2c0 / +0x2c4 | +0xe0 / +0xe4 | Detections Sight | **visibility**: how far others see this unit (buffs subtract %) |
| +0x2c8 / +0x2cc | +0xe8 / +0xec | Detections Infra | no reader found |
| +0x2d0 / +0x2d4 | +0xf0 / +0xf4 | Detections SenseLife | life signature |
| +0x2d8 / +0x2dc | +0xf8 / +0xfc | Detections Hearing | **noise**: footstep / attack loudness |
| +0x2e0 / +0x2e4 | +0x100 / +0x104 | Detections Smell | scent (only the detection meter reads it) |
| +0x2e8 / +0x2ec | +0x108 / +0x10c | Detections Tracking | no reader |

`UnitStats_Recompute2` 0x524560 copies base -> current for the 12 pairs. Then it adds the buffs (kinds 0xc..0x13 of its
table):
- sight, infra and sense life as + values;
- visibility, noise and life signature as - values;
- scent as a + value.

**Multipliers computed every tick** by `CUnitServer::UpdatePerceptionFactors` 0x5536B0 (vt slot 45) [V]:

| field | value |
|---|---|
| +0x904 sightMult | `world+0x88 weatherSight (1.0; 0.9 in rain) x ((1 - night) + night x infra% / 100)`, `night = CWorld::NightFactor` (world +0x84) |
| +0x900 visibilityMult | 1; crawl (stance 0) 0.5; sneak (1) 0.75; x 1.5 while casting a spell whose proto +0x10 != 1 |
| +0x8f8 footstepMult | walking (state 0): crawl 0.4, sneak 0.2, walk 1, run (stance 3) 2; not walking 0 |
| +0x8fc hearingMult | 1; 0.5 while running |
| +0x914 footstepTickMask | from the speed vt[59]: > 1.2 -> 0 (footstep every tick), > 0.6 -> 1, > 0.3 -> 3, > 0.15 -> 7, else 0xf (every 16 ticks, also when not walking) |

### 3.3 `AiMemory` (0xb8 bytes at `CUnitServer +0xa50` = brain +0xd0) [V]

| off | field | meaning |
|---|---|---|
| +0x10 / +0x14 | noticedPos | xy of the last stimulus: lost unit, heard sound, friendly corpse |
| +0x18 | interest | 0..1000 (CUnitServer +0xa68): 1000 lost unit, 900 sound, 800 corpse; `HearSound` ignores listeners at >= 900 |
| +0x1c | decay | added to interest every tick: -1 footstep (dead), -2 lost unit, -3 sound / corpse (doubles as the stimulus kind) |
| +0x20 | refreshCountdown | neighbour scan every (rand & 3) + 8 ticks. Only `RefreshNearbyUnits` (the countdown), `Clear`, `Read` and `Write` use it [V] |
| +0x24 | neighbours (ObjRefList, head +0x28 = CUnitServer +0xa78) | every unit within `2 x max(sightMult x sight, senseLife)` (sector granularity 16 m: collision-map sectors are 32 tiles) |
| +0x40 | seen (head +0x44 = +0xa94) | units currently perceived; the only source of enemies for the AI |
| +0x5c | corpses | seen dead units |
| +0x78 | friendCorpses (count +0x84) | seen corpses of friend sides; emptied every tick; CorpseWatcher pops them |
| +0x94 | ignorePairs {ref, ttl} (data +0x98, count +0x9c) | targets ChooseTarget skips: 20 ticks when unreachable as the only option, 15 after a finished cast |
| +0xa8 | heardSounds (CArray of 0x18 `{pos, delay, alarmMask, text}`, data +0xac, count +0xb0; = CUnitServer +0xaf8) | pending reactions (section 4.4) |

### 3.4 `Brain` (0x190 bytes at `CUnitServer +0x980`) [V]

| off | field | meaning |
|---|---|---|
| +0 | owner | CUnitServer |
| +4 | orderKind | 0 none, 1 move, 2 move + idle actions, 3 attack, 4 cast, 5 interact, 6 follow |
| +8 | orderPos | the move goal |
| +0x14 | actions (CArray, data +0x18, count +0x1c) | `PatrolAction {angle, turnSpeed, duration, playAnim}` list run after a kind-2 move |
| +0x28 | actionTimer | -10000 idle, -9999 turning, else the tick the current wait ends; a cast order stores the spell slot here |
| +0x2c | target | order target (ref) |
| +0x30 | attacker | the last attacker (ref), set by `Brain::OnAttackedBy`, released every tick after the logic update |
| +0x34 / +0x35 | alarmFlag / alarmSlot | section 5.4 (.mob NumAlarm) |
| +0x36 / +0x37 | currentSlot / alwaysActive | .mob logic slot in use; AlwaysActive bit |
| +0x38 | callForHelpRadius | .mob Help (7 default); also `PropagateAlarm`'s radius (+0x9b8) |
| +0x3c | alarmCondition | .mob AlarmCondition 0 / 1 / 2 |
| +0x40 | alarmWait | `max(1, slot +0x44)` = 75 ticks for every .mob unit. 75 is the default of the slot ctor; no chunk fills it. The .mob Wait float goes to slot +0x30, which is not used [V]. In a new game's zone1, six units had alarmWait 75 and all five slots had +0x44 = 75 (their Wait was -1) [V live]. With the Wait (+0x30) of every slot set to 10.0, the alarm countdown still read 47 some ticks after the alarm, so it starts at 75 whatever the Wait is [V live] |
| +0x44 / +0x48 | nearRange / farRange | radius + 35 / + 80 (guard) or 35 / 80; 100000 after a reset. They are only written, saved and loaded (whole-exe disassembly index) [V] |
| +0x4c | idleSpeedFactor | random 0.8..1.0 on a stationary `Begin`; decays to 1 in `Brain::Tick`. Nothing else reads it (only the decay, `Write` / `Read`) [V] |
| +0x50 / +0x5c | prevWaypoint / curWaypoint | post / patrol points (-1313 none); `IsNearPath` |
| +0x68 | spotRetryCountdown | `FindRandomReachableSpot` backoff |
| +0x6c | followTick | `TickFollow` every 8 |
| +0x70 | logics (ObjRefList, head +0x74 = CUnitServer +0x9f4) | the motivations |
| +0x8c | currentLogic | |
| +0x90 | mobLogicSlots (CArray of 0x4c `MobLogicSlot`, data +0x94, count +0x98) | the 5 logic records of the `.mob` unit |
| +0xa4 | spells (`AiSpellInfos`: attack table data +0xa8 / count +0xac, support table +0xbc / +0xc0, max level +0xcc) | section 7.1 |
| +0xd0 | memory | AiMemory |
| +0x18c | enemySeen (byte, = CUnitServer +0xb0c) | a seen unit is an enemy and alive (step 4 of the tick) |

### 3.5 The motivation classes (13-slot vtables; `docs/game-exe/hierarchy.md` has the slot tables) [V]

The vtable slots are:
- 0 dtor, 1 copy, 2 Reset, 3 Clone;
- **4 Evaluate(brain) -> priority**;
- **5 Update(brain)** (runs only for the current one);
- **6 Begin(brain)** (the logic becomes current);
- **7 End(brain)** (the logic stops being current);
- 8 GetKind, 9 IsStationary, 10 OnObjectRemoved, 11 Read, 12 Write.

`Brain::Tick` calls slot 7 on the old current logic and slot 6 on the new one.

| kind | class (vtable, size) | ctor | fields | mob / script source |
|---|---|---|---|---|
| 0 | AiLogicGuard (0x73D128, 0x20) | 0x4BA1C0 | +8 point, +0x14 radius, +0x18 stayTime, +0x1c failedSpots | Model 1 / 5; Guard, UMGuard, UMGuardEx |
| 1 | AiLogicPatrol (0x73FF40, 0x20) | 0x5D0F60 | +8 points CArray (data +0xc, count +0x10), +0x1c index | Model 2; UMPatrol* |
| 2 | AiLogicSentry (0x73D190, 0x14) | 0x4BA360 | +8 point | Model 3; Sentry, UMSentry |
| 10 | AiLogicFollow (0x73D1C4, 0xc) | 0x4BA450 | +8 target | UMFollow |
| 3 | AiLogicSuspection (0x73D1F8, 0x18) | 0x4BA610 | +8 point, +0x14 stay | AggrMode 0 / 1; UMSuspection, UMStandard, UMAg |
| 4 | AiLogicAggression (0x73D260, 0x18) | 0x4BA710 / 0x4BA830(flag) | +8 target, +0xc revenge, +0x10 spell, +0x14 chosen | AggrMode 0 (normal) / 1 (revenge); UMAggression, UMRevenge |
| 5 | AiLogicCorpseWatcher (0x73D294, 8) | 0x4BA920 | none | AggrMode 0..3; UMCorpseWatcher |
| 7 | AiLogicFear (0x73FF8C, 0x2c) | 0x5D2850(flag) | +8 radius, +0xc jitter, +0x10 rememberedSpot, +0x1c kiteSpot, +0x24 kiteValid, +0x28 playerFear | AggrMode 0..3 (3 = flag 1); UMFear(flag) |
| 6 | AiLogicPlayer (0x73F0F8, 0x24) | 0x5D3760 | +8 keptTarget, +0xc leader, +0x10 moveTarget, +0x18 moveIssued, +0x1c state, +0x20 run | Model 4; UMPlayer; party heroes |
| 8 | AiLogicTamed (0x73F0C4, 0x24) | 0x5D3760 | same layout | `OnProvoked` stage 3 (taming) |

There are two base classes:
- 0x73D15C "stationary" (kinds 0, 1, 2, 10): Evaluate 50, Update = `CastSupportSpell`, Begin 0x5D0AF0
  (`AiLogicStationary::Begin`), IsStationary true.
- 0x73D22C "reactive" (kinds 3..8): Begin 0x5D0A50 (`AiLogicReactive::Begin`) = target released + order kind 0, IsStationary
  false.

`Brain::AddLogic` 0x5D5F60 replaces a logic of the same kind. It also replaces any stationary logic by a new stationary one.
So a unit has at most one post.

### 3.6 The `.mob` logic slot (`MobLogicSlot`, 0x4c bytes, 5 per unit; chunk 0xBBBB read by `MobLogicSlot_OnChunk` 0x46CBC0, copied by `Brain::SetMobLogics` 0x5D6D20) [V]

| off | chunk | field |
|---|---|---|
| +0 | 0xBBBC0003 dword | Model: 0 point (no post), 1 guard, 2 patrol, 3 sentry, 4 player, 5 guard at the alarm slot position |
| +4 | 0xBBBD0000 records | points (0x20: pos + a CArray of 0x14-byte look-at records `{pos, +0xc wait, +0x10 short, +0x12 byte}`) |
| +0x18 | 0005 vec3 | guard / sentry point |
| +0x24 | 0002 byte | cyclic (0 = a patrol walks the points back in reverse) |
| +0x28 | 000D byte | bit 3 AlwaysActive |
| +0x2c | 0004 float | guard radius |
| +0x30 | 000A float (0xBBBC000A) | Wait (the editor's value; default -1.0 from `UnitLogic::ctor` 0x45D5B0). `Brain::SetMobLogics` copies it and it is saved, but `BuildFromLogicSlot` does not read it [V] |
| +0x34 | 0006 byte | NumAlarm (alarm slot 0..4 raised by this unit; 0 = none) |
| +0x38 | 0007 byte | Use (this slot can be switched to by an alarm) |
| +0x3c | 000C float | Help (CallForHelp radius) |
| +0x40 | 000B byte | AlarmCondition: 0 enemy seen, 1 attacked, 2 enemy seen or any reactive motivation begins |
| +0x44 | (none) | the alarm wait the brain uses (`+0x40 = max(1, this)`): 75 from `UnitLogic::ctor`. No chunk writes it; only saves restore it [V] |
| +0x48 | 000E byte (the legacy bytes 0001 / 0008 / 0009 clamp it to 0 / 1 / 2) | AgressionMode: 0 standard, 1 revenge, 2 fearful, 3 player-fear |

So every alarm fires 75 ticks after it is raised, whatever the editor's Wait says [V]. In the data of the 99 campaign maps,
39,715 of the 39,765 Wait values are the default -1. The designers set only 50 of them (15 x18, 10 x11, 150 x7, 30 x7,
5 x2, 500, 60, 120, 0.5, 0.25), and the engine ignores those. The live check is in
[evidence/live-checklist.tsv](evidence/live-checklist.tsv).

`Brain::BuildFromLogicSlot` 0x5D6630 (slot, index) [V] creates the post logic from the Model:
- Model 1 -> `AiLogicGuard(point, radius, -1)`.
- Model 2 -> `AiLogicPatrol`. Every point is snapped to a tile centre. Its look-at records become actions
  `{atan2(record - point), record+0x10, record+0xc, record+0x12}`. If the patrol is not cyclic, the points are appended
  again in reverse order.
- Model 3 -> `AiLogicSentry(point)`.
- Model 4 -> `AiLogicPlayer`.
- Model 5 -> `AiLogicGuard` at the alarm slot position `g_0x7AFFF4[index]` (`CWorldServer +0x94 + 0x10 index`).

Models 0 and 4 get **no reaction logics**. The other models get reaction logics from the AggrMode:
- AggrMode 0 -> Aggression(0) + Suspection + CorpseWatcher + Fear(0).
- AggrMode 1 -> Aggression(revenge) + Suspection + CorpseWatcher + Fear(0).
- AggrMode 2 -> CorpseWatcher + Fear(0).
- AggrMode 3 -> CorpseWatcher + Fear(playerFear).

Then it copies alarmSlot / alwaysActive / wait / callForHelpRadius / alarmCondition from the slot, calls
`AiSpellInfos_Build`, and calls `CWorldServer::ActivateObject` when AlwaysActive is set.

## 4. Perception

### 4.1 Vision (`StimulusMap::SeeUnits` 0x5CA5A0, every tick from `UpdateVision` 0x5CAA00) [V]

The observer is O (a CUnit, with the server part S). Each neighbour is T (with the server part TS). The test runs for every
neighbour T, unless T is already in the seen list (or is a seen corpse):

* **Which units are tested.** An AI observer (`O.player == 0`, witness flag 0x2000000 off) tests only **enemies**
  (`IsPlayerInMask(O, T)`) and units that belong to a player. A player's unit tests everyone [V]. The witness flag is
  cleared at the start of every `SeeUnits` call, so a murder witness gets exactly one pass over all units. T's point is its
  vt[48] position. Units already in the seen list are skipped (corpses: units already in the corpse list).
* **The eye.** eye = O position + terrain height + `CUnit +0x14c x 1.8 + +0x158 + +0x130` (model height). The direction is
  -forward axis of the quaternion.
* **Distance and range.** `d` = the **2D** distance eye -> T.
  `R = TS.visibilityMult(+0x900) x S.sightMult(+0x904) x TS.visibility(+0x2c4) x S.sight(+0x294)`.
* T is **seen** when all three tests pass:
  - `d <= R`;
  - `dot(T - eye, eyeDir) >= viewConeCos x d` (3D dot; heroes have -2, so the test always passes);
  - `CAIMap::TraceVisibility(eye, T) x R > d`. The trace returns the part of the ray that terrain and object volumes do not
    block (`docs/game-exe/pathfinding.md`). So partial cover shortens the range.
* Otherwise T is seen by **peripheral** vision when `dot >= 0` (T is in the front half plane) and
  `d < S.peripheralRange(+0x228)`. There is no occlusion test.
* Otherwise T is seen by **sense life** when T is alive and `d < TS.lifeSignature(+0x2d4) x S.senseLife(+0x2a4)`. There is no
  cone and no occlusion test.
* **Result.** A dead T that passes goes to the corpse lists (`+0x5c`; also `+0x78` when T's side is a friend of O's side). A
  living T is appended to the seen list. Nothing else happens on sighting: the Brain reads the seen list.

**Losing sight** (`UpdateVision`, before `SeeUnits`). A seen living unit T is dropped ("lost from sight unit") only when all
of these are true:
- **T is not an enemy of O, or O belongs to a player**;
- it is not the case that T fights (`TS +0x174`) with its brain target == O;
- `d >= m x R` and `d >= m x senseLife range`. The margin `m` is 1.05 for AI observers and 1.0 for player-owned observers
  (both ranges) [V];
- O is not T's current Aggression target (`Brain::GetCurrentTarget(TS brain)`).

When a dropped T is an enemy, the noticed position becomes T's position with interest 1000 and decay -2 (unless the interest
is already >= 1000).

So **an AI unit never forgets a seen enemy by distance**. The seen list of a monster keeps every enemy it ever saw until one
of these happens: the enemy dies (`Forget` / the corpse lists), the memory is cleared (`ResetTarget`, death), or the unit is
removed. Only player units and non-enemies are dropped by range [V]. The distance test exists, but the enemy test comes
first. This is the original design (monsters never release aggro), not a bug. SpellAddon's `aggrmod` setting patches the
engine to add an aggro drop (modes 2 / 3 / 4, docs/SpellAddonInfo.en.md).

A seen unit that dies moves to the corpse lists ("sees corpse of unit"). A friend's corpse sets the noticed position with
interest 800 / decay -3 (unless the interest is already >= 800). Corpses in `SeeUnits`: an AI observer only *notices* corpses
that are not enemies and not player-owned (the friends the CorpseWatcher cares about). A player's unit notices every corpse.

The numbers in `docs/monster-ai.md` (sight 8.5 animals / 13 heroes, fov 50 / 75) are the units.db values seen live. The code
adds nothing to them.

### 4.2 Neighbour scan (`StimulusMap::RefreshNearbyUnits` 0x5CA1D0) [V]

Every `(rand & 3) + 8` ticks (`AiMemory +0x20`), the neighbour list is rebuilt. It takes the units from the collision-map
sectors (16 m) within `max(S.sightMult x S.sight, S.senseLife) x 2 / 32` sectors of the eye cell. That is every unit within
about twice the sight range, friend or foe, alive or dead, except O itself.

The scan also sets the unit flag 0x80000 (alarm to propagate). So `PropagateAlarm` runs again at the same rate.

The neighbour list is used by `SeeUnits`, `ComputeDetectionFactors`, `AiAcknowledge::Tick`, `PropagateAlarm`,
`WitnessMurder`, the support-spell candidates and the friendly-fire test of area spells.

### 4.3 Forced sight (`AiMemory::ForceSee` 0x5CBC80, from `Brain::OnAttackedBy`) [V]

An attacker that is not seen yet is appended to the seen list in two cases:
- its brain attacks or casts on this unit (order 3 / 4 with target == me);
- it is beyond both the sight range and the sense-life range (an attacker that could not have been seen).

A visible attacker is left to `SeeUnits`. A dead attacker goes to the corpse lists.

`CUnitServer::WitnessMurder` 0x5538D0 does the same for every friend of a murdered unit in the neighbour list of the victim /
killer. For each such friend it sets the flag 0x2000000, runs `UpdateVision`, appends the killer to the seen list ("has seen
murder and is forced to see unit") and calls `DeclareHostile(killer, witness)`.

### 4.4 Hearing: sounds are events (`StimulusMap::HearSound` 0x5C98C0) [V]

`HearSound(source S, loudness L, delay, pos)` looks at every unit U within 50 m (`CollisionMap::FindUnitsNear`). U hears
the sound when all of these are true:
- the source is an enemy of U (`IsPlayerInMask(U, S)`);
- U's interest is < 900;
- `|pos - U| < U.hearingMult(+0x8fc) x U.hearing(+0x2ac) x L`.

Then a heard-sound record `{pos, delay, 0, text}` is appended to U's AiMemory (`HeardSounds_AppendLatest`). It first drops
the older unflagged records whose delay is >= the new one, so a unit keeps only the newest sound. **There is no wall or
line-of-sight test.** The sources are:

| event | loudness | delay | where |
|---|---|---|---|
| footstep | `S.footstepMult(+0x8f8) x S.noise(+0x2dc) x material step noise (+0x110 of the CAIMap material)` at the unit position | 0x1a = 26 ticks | `StimulusMap::EmitFootstep` 0x5C9770, every `footstepTickMask` ticks (section 3.2) |
| melee / ranged attack | `S.noise x 2` | 26 | `CUnitServer::FireAttack` 0x54F450 |
| spell cast (proto +0x10 != 1) | `S.noise x 2` | 26 | `CastOrderSpell` 0x54EE10 |
| loot / interact | `S.noise x 1.5` | 26 | `ExecuteInteraction` 0x54F000 |
| spell hit | 5.0 at the hit position, delay = ftol of a spell value | | `CSpellEffect::TickFlight` 0x681BB0 |
| call for help | not a HearSound: a record `{pos, 26, 0}` written directly into every friend within the Help radius | 26 | `Brain::CallForHelp` 0x5D5990 |
| alarm | record `{?, 30, enemyMask}` | 30 | `CUnitServer::DeclareEnemies` 0x552D00 |

`AiMemory_HeardSounds_Tick` 0x5CC9D0 (was `AiMemory::TickHeardSounds`) runs every tick. Each record's delay counts down.
When the delay runs out:
- an unflagged record sets `noticedPos = record pos, interest = 900, decay = -3`, only when the interest is < 900
  ("Delayed sound: ...");
- a flagged record ORs its mask into the unit's `alarmMask` (+0x244) ("hear delayed sound").

So the reaction to a sound is the **Suspection** motivation (priority = interest, up to 900). It walks to the noticed
position (section 6.5), 26 ticks (about 1.4 s) after the sound.

`HeardSounds_AppendAlarm` 0x5CCEA0 writes an uninitialised stack position into the record. This is harmless: flagged records
never use the position. No behaviour depends on it, so it cannot be tested.

### 4.5 Smell, tracking and the stimulus grid: dead code [V]

`StimulusMap` (`CAIMap +0x26c8` = `CWorldServer +0x2838` = `g_0x7B2798`, 0x1003c bytes) keeps 8 m cells. Each cell has 16
per-side lists of 0x30-byte *stimuli*. An expiry ring of 1024 ticks removes old stimuli: `ExpireBucket` runs every world
tick, and `Read` / `Write` save them. `StimulusMap::PerceiveStimuli` 0x5CA060 and `PerceiveFootsteps` 0x5C9CD0 would let a
unit "see" (Senses Tracking) or "smell" (Senses Smell) footsteps.

**Nothing calls `StimulusMap::Add`, `PerceiveStimuli` or `PerceiveFootsteps`.** They have no caller in the call graph and no
data reference to their addresses. So the shipped exe never creates a stimulus. Only the detection meter reads
`Senses Smell`. `normal.dat` is loaded into `g_0x7C43C4` and this code does not read it.

### 4.6 The detection meter of the party panel (`AiMemory::ComputeDetectionFactors` 0x5CB850) [V]

This runs for player units only, every tick. It writes `CUnit +0x4c8 float[5]` (replicated with `MarkNetDirty(0xc)`). It
looks at every *neighbour* N that is alive and an enemy. `d` is the 3D distance. For each factor the minimum over all N is
kept, and each factor is clamped to 3.0 (3 = cannot be detected, < 1 = detected):

- `[0] sight = d / (TraceVisibility(my eye, N eye) x N.sightMult x me.visibilityMult x N.sight x me.visibility)`
- `[4] senseLife = d / (N.senseLife x me.lifeSignature)`
- `[1] smell = d / (N.smell x me.scent)`
- `[2] hearing = d / (N.hearingMult x me.footstepMult x N.hearing x me.noise)`
- `[3]` stays 3.

The meter is a *prediction* with the same formulas as the monsters' tests (without the view cone). It does not show who
really sees the hero.

## 5. Relations, threat and alarms

### 5.1 Masks [V]

* `PlayerRelations` (0x100 bytes: the `friends[32]` rows, then the `enemies[32]` forced rows). Its methods:
  - `Set(a, b, mode)` 0x4554E0 (mode 0 friend, 1 neutral, 2 enemy; script `SetDiplomacy`);
  - `GetRelation` 0x455630 (0 friend / 1 neutral / 2 enemy);
  - `GetForcedMask(a)` 0x455660 = the enemy row. It is the **first `alarmMask`** of every unit of side a
    (`CWorldServer::CreateObjectFromDesc` 0x5927C0, script `SetPlayer`).

  There are two objects of this class:
  - `g_0x7C2BC4`: `MobFile_Load` fills it from the .mob diplomacy. The AI code's "friend" test uses it.
  - `CWorldServer +0x12c64`: the combat code uses it. `Reset` (`PlayerRelations::Reset` 0x4554B0) sets
    `friends[i] = 1 << i`. It is saved with the world.
* `CUnit +0x244 alarmMask`: the enemy sides. It grows through `PlayerRelations::DeclareHostile` 0x455680 (attacker, victim).
  Unless the attacker's side is a friend of the victim's side, this calls `victim.SetAlarmMask(bit)` and sets the same bit on
  every unit of the victim's player. Callers: `TakeHit`, `OnKilledBy`, `OnProvoked`, `OnAttackedBy`, `WitnessMurder`,
  `ExecuteInteraction`, `CWorldServer::CastSpell` (hostile spell classes). `CUnit::SetAlarmMask` 0x52E940 also sets the unit
  flag 0x80000 and replicates (0xb).
* `CUnit +0x248 attackableMask`: 0xffffffff by default. `OnProvoked` stage 1 (taming) clears the tamer's side, so the unit
  stops fighting back.
* `IsPlayerInMask(me, other)` = both masks have `other.side`. Every perception and targeting filter uses it.

### 5.2 Call for help (`Brain::CallForHelp` 0x5D5990) [V]

The call looks at every unit within `brain +0x38` (the .mob Help radius, 7 by default) whose side is a **friend** of the
caller's side. Each such unit gets a heard-sound record `{pos, 26, 0, "Unit %i call for help unit %i from %fm distance"}`.
26 ticks later the friend's interest becomes 900 at `pos`, and its Suspection walks there. If it then sees the enemy, its
Aggression takes over.

Callers:
- `Brain::OnAttackedBy`: every hit or hostile spell, unless the attacker is a friendly unit.
- `AiLogicAggression::Update`: **every tick** while it has a target, with the target's position.
- `AiLogicFear::Update`: with the nearest enemy's position.

For party members, `Brain::CollectCallers` does the same job (section 6.9): it takes the units of the same player within
`PlayerCallForHelp` 16 m that attack someone.

### 5.3 Alarm propagation (`CUnitServer::PropagateAlarm` 0x552E00, `DeclareEnemies` 0x552D00) [V]

This runs when the unit's flag 0x80000 is set. `SetAlarmMask`, the neighbour scan, a death and a hostile spell set it. Then,
for every neighbour within the Help radius whose side is a friend (world `+0x12c64` row):

- The enemy bits that one side has in `alarmMask` and the other side lacks in its `+0x97c propagatedMask` are sent both
  ways with `DeclareEnemies(mask)`.
- `DeclareEnemies` sets `+0x97c |= mask`, logs "Unit %i claims that player %i are enemies", and adds a **flagged heard-sound
  record** with delay 30. This record ORs the mask into the receiver's `alarmMask` 30 ticks later.

So hostility spreads through chains of friends at about 1.7 s per hop. The Help radius limits each hop.

### 5.4 The .mob alarm slots (`CWorldServer::ActivateLogicSlot` 0x593FC0; script `InvokeAlarm`, `IsAlarm`, `AlarmTime`, `AlarmPosX/Y`) [V]

`brain +0x3c alarmCondition` decides when a unit *raises* its alarm flag:
- 0: an enemy is seen;
- 1: the unit is attacked (`Brain::OnAttackedBy`);
- 2: an enemy is seen, or one of Suspection / Aggression / CorpseWatcher / Fear becomes current.

When the flag is set, `brain +0x40 wait` counts down (75 ticks: the .mob Wait is not used, table 3.6). Then
`ActivateLogicSlot(alarmSlot +0x35, unit position, force 0)` runs, with the "ALARM ALARM ALARM" voice level 8.

The world marks slot n (`+0x8c + 0x10 n`: active byte, tick, x, y). **Every AI unit** (`player == 0`) calls
`Brain::SelectLogicSlot(n)` 0x5D5940:
- Units whose slot n has the Use flag (or n == 0) rebuild their motivations from that slot (`BuildFromLogicSlot`: new post,
  new AggrMode) and voice "to Alarm!" (level 7).
- Units with AlwaysActive are activated.

A slot that is already active is not triggered again unless forced (by the script). Slot 0 forced clears all five slots.

### 5.5 Voice reactions (`AiAcknowledge`, `CUnitServer +0xb10`, 0x5AEA40-0x5AEA80) [V]

This is not an alertness level. It is a 4-dword record `{heard, pending, current, timer}` that turns motivation changes
into voice lines.
- `AiAcknowledge::Request(level)` 0x5AEA60 raises `pending`.
- `AiAcknowledge::Tick` 0x5AEA80 runs every tick before the brain. A pending level above `heard` becomes `current` for 20
  ticks. It logs "Unit N acknowledges with ..." and calls `CWorldServer::BroadcastMsg0B(unit, sound)` for these levels: 1 / 2
  (idle sounds 0x31 / 0x32), 5 ("to Suspection", 0x2f), 6 ("to Aggression", 0x2e), 9 ("poluchi gadina", 0x30: `OnKilledBy`,
  a hero killed by an AI unit). The levels 3 / 4 "back from Suspection / Aggression", 7 "to Alarm!" and 8 "ALARM ALARM ALARM"
  only log.
- While a level is current, it is written into `heard` of every friend in the neighbour list. So a group voices a reaction
  only once.

| level | event |
|---|---|
| 1 / 2 | random idle (1/1001 per tick in the stationary / Aggression Updates) |
| 3 | Suspection End |
| 4 | Aggression End |
| 5 | Suspection Begin |
| 6 | Aggression Begin |
| 7 | alarm received |
| 8 | alarm raised |
| 9 | kill |

## 6. The motivations as state machines

Rules for all motivations:
- The priority is evaluated again every tick. A change runs `End` (old) and then `Begin` (new).
- The stationary logics share `Begin` 0x5D0AF0: target released, order kind 0, idle speed factor random 0.8..1.0,
  `fighting +0x174 = 0`. Their `Update` is `AiSpellInfos::CastSupportSpell` + the 1/1001 idle voice.
- "Idle" below means brain order kind 0.
- All position orders go through `Brain::BuildIdleActions` 0x5D5B40 + `QueueOrderMoveTo(pos, 0, 0, 1e6)` with brain kind 2
  (section 8.2).

### 6.1 Guard (kind 0, `AiLogicGuard::Update` 0x5D0BE0) [V]

Evaluate returns 50. Update, when idle:
1. waypoints = the guard point, `nearRange = r + 35`, `farRange = r + 80`;
2. `Brain::FindRandomReachableSpot(point, r)` (after 100 failures: around the unit itself);
3. look direction = `(spot - point) x |spot - point| / r / 2`;
4. `BuildIdleActions(spot, dir, stayTime, random anim 1/11)`;
5. walk there.

So a guard wanders inside its radius. At each spot it stops `stayTime x 15` ticks (randomised 25..100 %) and turns 1..4
times.

### 6.2 Patrol (kind 1, 0x5D1700) [V]

Evaluate returns 50. When the logic has no points, it returns -1000, logs "Unit %i has no patrol points, switching to
guard" and adds the unit's own position as a point. The message is only a log: nothing switches.

Update, when idle:
1. take the next point (wraps around);
2. copy its actions (look-at turns with waits) to the brain, or `BuildIdleActions(point, 0, -1 -> 40 ticks)` when it has
   none;
3. walk there; waypoints = the point, near / far 35 / 80.

Script `UMPatrolAddPointLook(x, y, delay)` appends an action `{x, y, delay, 0}` to the last point. `PatrolActions_Write`
does **not** save the angle (+0) of an action [V].

### 6.3 Sentry (kind 2, 0x5D1B70) [V]

Evaluate returns 50. Update, when idle: `BuildIdleActions(point, 0, SentryStayTime 10; GuardStayTime with a 1/11 chance that
also enables a random animation)`, then walk to the exact point; waypoints = the point. So a sentry only turns in place and
plays idle animations.

### 6.4 Follow (kind 10, `AiLogicFollow::Update` 0x5D1E10; script UMFollow) [V]

Evaluate returns 50. Update: whenever idle, it sets brain kind 6 on the target. `Brain::TickFollow` does the walking
(section 8.3). This is a permanent follower.

### 6.5 Suspection (kind 3) [V]

* `Evaluate` 0x5D1E90:
  - When the attacker `+0x30` is not a unit, or is a friendly unit: `SetNoticed(its pos, 1000, -2)`. So friendly fire and
    traps make the unit look.
  - If the noticed pos (`AiMemory +0x10`) still equals the logic's point: `stay = min(stay, interest)`. Else
    `point = noticedPos, stay = interest`.
  - It **returns stay**, which is the interest. So Suspection beats the 50 of a post only while interest > 50 (> 150 against
    the current post). It loses to Aggression and Fear.
* `Begin` 0x5D21A0: `fighting = 1`; walks to the point (face it, no wait); voice 5 "to Suspection".
* `Update` 0x5D1F80:
  - While the current move goes to the point: once within 5 m, `stay -= 5` per tick.
  - When idle: `stay -= 50` per tick while an enemy is seen; `FindRandomReachableSpot(point, 5 m)` (on failure:
    `stay -= 5`); walk there (40-tick idle turns); `stay = interest`.
* `End` 0x5D2310: `fighting = 0`, voice 3 "back from Suspection".

So a unit that heard something walks to the spot and looks around in a 5 m circle. It gives up as the interest decays
(-3 per tick from 900: about 300 ticks, about 17 s).

### 6.6 Aggression (kind 4) [V]
* `Evaluate` 0x5D2390, normal mode:
  - It needs `enemySeen`.
  - candidates = `AiMemory::CollectHostiles` (seen, enemy, alive, not ignored);
  - `AiSpellInfos::ChooseTarget(attack + support tables, candidates, own pos, filter 0, direct 0)` -> `{spell, target}`;
  - the target is kept in +8;
  - it returns **10000** when a target is found, else -1000.
* `Evaluate`, revenge mode (+0xc; .mob AggrMode 1 / UMRevenge):
  - It keeps its target. Without one, it takes the brain's attacker `+0x30` (not a friend, not itself, not ignored).
  - The target must be alive, a unit, and pass `AiMemory::IsFriendOrSeen`.
  - spell = weapon (-1); it returns 10000 / -1000.
  - So a revenge unit never attacks first.
* `Begin` 0x5D26D0: `fighting = 1`, target released, order kind 0, voice 6 "to Aggression".
* `Update` 0x5D2580:
  - 1/1001 chance of voice 2;
  - `Brain::CallForHelp(target pos)` **every tick**;
  - unless the brain already orders this `{spell, target}`: for the weapon, `Brain::OrderAttack(target)` (kind 3,
    `QueueOrderAttack(target, 6, 0, run)`); for a spell, kind 4, `+0x28 = slot`, `QueueCastOn(slot, target, 0)`.
* `End` 0x5D2710: a dead or gone target zeroes the interest and the decay; target released; `fighting = 0`; voice 4 "back
  from Aggression".

There is **no leash and no FollowLimit**. A monster keeps every seen enemy in its memory (section 4.1). It chases as long as
the path finder reaches the enemy (`TryAttackTarget`: path length `3 d + 10` = `CUnit::FollowDistance`, so any straight path
fits). It stops when the target dies or becomes unreachable. In the unreachable case the target is ignored for 20 ticks,
Aggression drops to -1000 and the post logic resumes. 20 ticks later it tries again. Nothing reads FollowLimit 15. In
practice a chase ends at an unreachable path (doors, water, cliffs) or at the scripted `ResetTarget`.

### 6.7 CorpseWatcher (kind 5, `Evaluate` 0x5D27D0) [V]

This logic is never current (-1000, no Update). Each tick it pops the first corpse of a friend side from `AiMemory +0x78`
(`SeeUnits` / `UpdateVision` filled it this tick). It calls `SetNoticed(corpse pos, 800, -3)`, so the Suspection logic then
walks to the body. The list is emptied every tick (`Brain::Tick` step 9).

### 6.8 Fear (kind 7) [V]
* `Evaluate` 0x5D2960 runs these steps in order:
  1. jitter `+0xc = (2 j + 3) / 3`.
  2. An attacker `+0x30` -> `SetNoticed(its pos, 1000, -2)` and `radius = max(radius, 1.5 x distance)`.
  3. **Kiting**, for ranged units only. A ranged unit passes `CUnitServer::IsRangedAttacker` (no weapon: natural range > 1;
     weapon kind 5 / 6), has animSpeedClass < 6, no spell in slot 0, `UnitStats_EffectLevel == 0` and `+0x238 > 0.6`. It
     looks for the nearest seen enemy within `RangedAttackDist` 7 (`RangedRunDist` 4 while Aggression is current):
     - when the unit is already moving -> **15000**;
     - else it looks for a retreat point 5 m further away from the enemy (+-3 m jitter). The point must pass three tests:
       its `FindPath(budget 3 d + 10, minDist 3 m)` cost is <= 2 x 5000 x d; the enemy can be attacked from it
       (`CanReachOrderTargetFrom`); and it is within 1 m of the path end. Such a point is stored in `+0x1c` -> **15000**.
       The "cost" is the mover's `+0x84`: the corridor cost that `SmoothPathStart` returned (0 for paths under 3 cells;
       about 2048 per metre of straight best ground). The third argument is `FindPath`'s minDist.
  4. Else, when `enemySeen` -> **3000**.
  5. Else, when the unit stands in a spell area (`CAIMap::HasObjectType3AtPos`, moving or a non-idle prototype), it
     remembers the spot -> **350**. When the remembered spot is still in an area -> 350.
  6. `playerFear`: the nearest *player-owned seen* unit within the radius -> `SetNoticed(its pos, 1000, -2)`.
  7. Then: interest > 50 and (Fear is current or the unit is within the radius of the noticed pos) -> **interest / 6**.
     Else `radius = (30 r + 10) / 31` (decays to 10) and -1000.
* `Begin` 0x5D3650: `fighting = 1`, target released, kind 0. `End` 0x5D3680: `fighting = 0`.
* `Update` 0x5D30A0 [V]:
  1. **The origin** (the point to flee from):
     - when `enemySeen`: the nearest seen enemy, and `CallForHelp` there. With no such unit, the origin stays the noticed
       position;
     - else the own position, when the unit is inside a spell area;
     - else the remembered spot, when that spot is in an area;
     - else the noticed position (AiMemory +0x10, z 0). In this case the interest and the decay are zeroed, unless
       playerFear is set with interest >= 501.
  2. **Flee** when the unit is within `radius` of the origin (3D) and neither its current nor its queued unit order is a move
     (kind 1):
     - target = the kiting spot (`+0x1c/+0x20`, with `+0x24` as its z **and** validity flag, cleared on use);
     - else `jitter = min(jitter, 2.5 r)`, and the target is the point **5 m from the unit, straight away from the origin**,
       plus a uniform `[-jitter, jitter)` offset on x and y (ISAAC);
     - `CAIMap::FindPath(unit, target, scratch mover, 3 d + 10, minDist 3)` ok -> brain kind 1 +
       `QueueOrderMoveTo(target, 0, 0, 1e6)`;
     - `jitter *= 2` after every attempt (also after a failed one).
  3. Then, when the brain order is 0: `ChooseTarget(empty candidates, filter 1, direct 1)` + `ApplyCastOrder` (support
     spells, cast from where it stands).
  4. When the order is still 0, the unit faces the origin: `BuildIdleActions(own pos, half unit vector to the origin,
     stay -1 = 40 ticks)`, target released, brain kind 2, timer -10000, `QueueOrderMoveTo(own pos)`.

So Fear is three behaviours:
- The ranged kite. Priority 15000 beats Aggression's 10000: an archer with an enemy inside 7 m steps back, then Aggression
  shoots again.
- The flight from a seen enemy at 3000. AggrMode 2 / 3 units use it, because they have no Aggression. When Aggression is
  present, 10000 wins.
- Leaving spell areas.

### 6.9 Player (kind 6) and Tamed (kind 8) [V]
Evaluate returns 10. Tamed returns 100000000, so a tamed unit keeps this logic over any reaction. This is the party-member
logic. `AiLogicPlayer::Update` 0x5D4A90 works by state:

* **State 0.** When the unit has a leader `+0xc` and is idle (or already following): brain kind 6 on the leader
  (section 8.3), unless the player's mode (`CPlayerServer +0x5120`, world-client-players.md 7) is 2 (a party fight). Nothing more happens while the
  leader's own state is 1 (it is executing a move). Otherwise **`Regroup`** 0x5D4170 runs (below). `NotifyPlayer(0x20)` is
  sent every tick while a leader exists and the battle button `CUnit +0x438 != 1`.
* **State 1** (an own move order runs): back to 0 when the brain order is done.
* **State 2.** `MoveTo` 0x5D3AE0 parks a party move here when a follower was farther than
  `FollowMaxDist x 2 + 1 = 9 m`. The move is queued once the followers are within `FollowMaxDist x 1.4 + 1 = 6.6 m`
  (`Brain::AreFollowersClose(0)`), or when the mode is 2. While walking, the move is cancelled with `NotifyPlayer(0x21)` when
  they fall behind 9 m again. On arrival -> state 0. State 2 also runs `Regroup`.

**`Regroup`** runs only when `+0x438 battleButton == 1`:
1. It keeps attacking `keptTarget +8` while `Brain::TryAttackTarget(direct)` allows it (kind 3,
   `QueueOrderAttack(target, 6, 0, msg)`). The kept target is used only while it is alive (`vt[55] == 0`) [V].
2. Else it builds the candidates:
   - `AiMemory::CollectAttackers`: the seen enemies that are attacking. In state 2 only those within `SwarmRadius` 10 of the
     move target; otherwise no limit.
   - minus those farther than `1.1 x max(their sightMult x sight (+0x904 x +0x294), their sense-life +0x2A4)`;
   - plus `Brain::CollectCallers`: the targets of same-player units that attack within `PlayerCallForHelp` 16 m.
3. `ChooseTarget(candidates, own pos, 0, 0)`, with the unit flag 0x4000000 set during the choice.
4. When there is a target: unless the mode is 2, every follower of the party chain that is not attacking or casting is
   stopped (its state 0, brain order cleared). Then, only when the pair differs from the current order: kind 3 +
   `QueueOrderAttack(target, 6, 0, msg)`. The kept target is dropped.

`msg` (the 4th argument) = -1 when the unit has a player and `CanReachOrderTarget` accepts. Else it is 0x1C: the "cannot
reach" message that the order reports if it fails [V].

The entry points of the player messages (`CPlayerServer::OnMsg_*`, `WorldServer::On*Order`) are `MoveTo`, `MoveToNow`
0x5D39E0, `AttackTarget` 0x5D3C30, `CastOn`, `CastAt`, `Interact` and `SetLeader` 0x5D3DE0 (no leader cycles). AI-owned
units may only be ordered to attack units that pass `IsFriendOrSeen`.

**Taming.** `CUnitServer::OnProvoked` 0x551AE0 has two callers: the taming spell in `CSpellEffect` 0x67F870
(`CSpellEffect::Start`), with its power, and the interaction param 2 branch of `ExecuteInteraction`. That branch is
unreachable (combat.md 3.3) [V]. Each big hit from another player's unit raises `+0x908` by one stage:
1. the tamer's side is removed from `attackableMask` (the unit stops fighting back);
2. the unit's side is changed to the tamer's;
3. `SetPlayer(tamer)` + an `AiLogicTamed` logic.

`StopFollowing` / `OnAttackedBy` undo it.

### 6.10 Script commands (`docs/game-exe/gs-functions.md`, all verified there) [V]

| script command | effect |
|---|---|
| `Guard(u, x, y, r)` | `Brain::SetupGuardLogics` (Guard + Suspection + Aggression(0) + CorpseWatcher + Fear(0)) |
| `Sentry` | the same with a sentry |
| `UMClear` / `Idle` | `ClearLogics` |
| `UMGuard[Ex]`, `UMSentry`, `UMPatrol*`, `UMFollow`, `UMSuspection`, `UMAggression`, `UMRevenge`, `UMCorpseWatcher`, `UMFear(flag)`, `UMStandard`, `UMAg(preset)` | add single logics through `Brain::AddLogic` |
| `UMPlayer` | a party-member brain |
| `ResetTarget` | `Brain::ResetLogic` (memory cleared, the current .mob slot rebuilt) |
| `MoveToPoint` / `MoveToObject` | `Brain::OrderMoveTo` |
| `RotateTo` | `Brain::OrderTurnTo` |
| `Follow` | `OrderFollow` |
| `Attack` | `OrderAttack` |
| `Cast` | `OrderCastAt` |
| `SetDiplomacy` / `SetPlayer` / `SetEnemy` | the masks |
| `InvokeAlarm` | `ActivateLogicSlot(force)` |

The `UMFear` flag is the **player-fear** byte (`+0x28`: the unit is afraid of the player-owned units it sees, .mob AggrMode
3). It does not mean "always afraid".

The UMAg presets (script 0xC8, read again in `SSCScript::Run`) and the .mob AggrMode mapping (`BuildFromLogicSlot`, section
3.6) are two separate numberings. Both are right as written [V]:

| UMAg preset | logics | same as .mob AggrMode |
|---|---|---|
| 0 | Fear(1) + Suspection + CorpseWatcher | 3 (Fear(1) only for mode 3) |
| 1 | Fear(0) + ... | |
| 2 | Aggression(revenge) + ... | 1 |
| 3 | Aggression(0) + ... | 0 |

## 7. Target selection and spells

### 7.1 The spell tables (`AiSpellInfos_Build` 0x5CEED0, rebuilt by `BuildFromLogicSlot`; `AiSpellInfo` 0x28 = `{kind, slot, range, uses, radius, effect, 7 damage shorts}`) [V]
The attack table:
- Non-heroes with a natural weapon (`+0x28c != 0x10`) get `{0 weapon, -1, GetAttackRange, GetDamage7}`.
- Every spell slot 0..7 is sorted by `Spell_GetAiCategory` 0x5CEDC0 (spell class = proto +0x18 >> 16). Categories 1 direct
  attack (0..2, 0x28, 0x29), 2 area (3..5), 3 area needing a fighting caster (6..8) and 4 buff on others (0x19, 0x1e, 0x20)
  go to the attack table.

The support table gets the categories 5 (9..0xb, 0x1a, 0x1d) and 6 (0xc..0x11, 0x1f, 0x21) buffs, and 7 heal (0x18).
Category 8 = unusable.

**Heroes get only the weapon entry.** So the AI never casts for a player's hero.

`AiSpellInfo_GetLevel` rates the entries: weapon max damage, x 1.3 for attack spells, 1 for buffs, 10 for heal. The table
maximum is at brain +0xcc (`AiSpellInfos +0x28 maxLevel`). `AiSpellInfos_Build` writes it and `Brain::Write` / `Read` save
it. Nothing else reads it [V], so it is a dead value. (Section 12, item 22 has another note on whether it is saved.)

### 7.2 The score (`AiSpellInfo_Score` 0x5CF9A0) [V]

In the table, `sum` = the positive parts of `damage - target absorption (CUnitServer +0x8e4)`, and `n` = candidates - 1.

| kind | score |
|---|---|
| 0 weapon | `10 if self + sum` |
| 1 attack spell | `10 if self + sum x 1.3 + 3 + sum x min(uses, n)` |
| 2 area | sum over every candidate within `radius` of the target, then as kind 1 with `min(uses, n + 1)` |
| 3 area in combat | -1e30 unless the caster's state != 0; `(effect / 8) x` that sum, then as kind 2 |
| 4 / 5 / 6 buffs | -1e30 when the target already has the buff kind (`CMapObject::HasBuffKind`); else `10 if self + 1 + min(uses, n)` |
| 7 heal | -1e30 when target HP > max HP (buffed) - 2; HP x 3 < max: `3 x caster mana ratio (+0xa4c)` (+ the ratio when the caster has full HP); else `10 if self + 5 + 2 min(uses, n)` |
Then, when the score is >= minScore [V], the distance and the kill count are subtracted:
- kinds 0..4: `- 25 x distance` (2D, caster to target; the range is NOT subtracted);
- kinds 5..7: `- 250 x max(0, distance - range)`;
- kinds 0..3 also: `- 2 x (target HP / sum)` (integer division; 20 when sum is 0).

So **the AI prefers the target it kills in the fewest hits**, not the nearest one. The old target keeps its score as
`minScore`, so a switch needs a strictly better score.

### 7.3 `AiSpellInfos::ChooseTarget` 0x5D0030 (`this = brain +0xa4` = the spell tables, brain, out `{spell, target}`, candidates, pos, filter, direct) [V]

0. When there is no support entry and (no candidate or no attack entry): out target = none, return.
1. **The baseline.** The current order's `{spell, target}` (`Order::GetSpellAndTarget`) is kept as the baseline when
   `AiSpellInfos::IsTargetClear` 0x5CF7F0 accepts it. For area spells it does not accept when a fighting friend of the
   neighbour list stands within 7 m of the target, or when the target is out of radius. For other kinds it always accepts.
   The baseline's score (with the matching attack or support entry, floor -1e20) is the bar to beat. **When the candidate
   list has exactly one entry and there is no support entry, the baseline is returned at once.** The code tests the
   candidate count here, not `filter`.
2. **Scoring.** When `filter == 0`: every candidate x every attack entry. Always: itself and every living, non-ignored
   **friend** of the neighbour list x every support entry (kind 6 is skipped under `filter`). The scores above the baseline
   go to a list.
3. **Checks**, from the best score down:
   - `IsTargetClear`;
   - under `filter`: either `Brain::IsNearPath(target, 30 m)` (the post / patrol segment) or `CanReachOrderTargetFrom`. So
     `CanReachOrderTargetFrom` is only asked when the target is NOT within 30 m of the post / patrol path;
   - then `Brain::TryAttackTarget(direct)` 0x5CF3C0. The attack position is the unit itself (direct / self), or the end of
     `CAIMap::FindPath(unit, target, max 3 d + 10)` with the target removed from the collision map. Then
     `CanReachOrderTargetFrom(order, position)`.

   A candidate that fails, and was the only entry for its target, goes to the ignore pairs for 20 ticks, unless it is the
   baseline target. When the list reaches the baseline pair again, the baseline is returned. The first pair that passes
   wins. When none passes -> the baseline.

The callers use these parameters:
- `AiSpellInfos::CastSupportSpell` 0x5CFE40 (the stationary `Update`s) is `ChooseTarget(empty, filter 1)`: heals and buffs
  on friends only.
- `AiLogicAggression`: filter 0, with the seen enemies.
- `Regroup`: filter 0, with the attackers.
- `Fear`: filter 1, direct 1.

## 8. Outputs: what the AI asks the unit to do

### 8.1 Entry points (all on the owner `CUnitServer`; the combat page has their insides) [V]
| call | by | parameters |
|---|---|---|
| `QueueOrderMoveTo(pos, flag, run, maxLen)` 0x554740 | every position move (brain kind 1 / 2); `TickFollow` uses `maxLen = 3 d + 10`, 10 or 20 | flag 0, run 0, 1e6 |
| `QueueOrderDirectMove(dir[3], speed)` 0x5546B0 (was `QueueOrderTurnTo`) | `TickMoveOrder` (idle action turns), script `RotateTo` | queued order kind 2 |
| `QueueOrderSit()` 0x555200 (was `QueueOrderKindB`) | `TickMoveOrder` when the action's `playAnim` byte is set | order 0xb (idle animation) |
| `QueueOrderAttack(target, 6, 0, msg)` 0x554B30 | `Brain::OrderAttack` (Aggression, ApplyCastOrder), `Regroup`, `CastSupportSpell`; `run = -1` when `CanReachOrderTarget` (player units) else 0x1c; `AttackTarget` / `OrderAttackChecked` pass 2 | hit location 6 = any |
| `QueueCastOn(slot, target, 0)` 0x554F50 / `QueueCastAt(slot, pos, run)` 0x554D00 | Aggression, ApplyCastOrder, CastSupportSpell, the player casts | brain kind 4 unless `IsQuickItemId` (true only for subtype-8 potions / scrolls, not wands; section 12, item 20) |
| `QueueOrderUseOn / Interact / Interact2 / Talk` | `Brain::OrderInteract` (player messages) | brain kind 5 |
| `ClearQueuedOrder()` 0x555180 | brain kind 0, `TickFollow` when close | |
| `MoveToWithParty(goal, group, 0, 1e6)` 0x554830 | `AiLogicPlayer::MoveTo` when followers lag | reachability report only |
| `NotifyPlayer(0x20 / 0x21)` 0x552780 | `AiLogicPlayer::Update` | player messages |
| `CWorldServer::ActivateLogicSlot(slot, pos, 0)` 0x593FC0 | `Brain::Tick` alarm | |
| `AiAcknowledge::Request(level)` 0x5AEA60 | motivations | voice |
| `CUnit::SetAlarmMask(mask)` 0x52E940 | heard alarm records | |

### 8.2 Idle actions (`Brain::BuildIdleActions` 0x5D5B40, `Brain::TickMoveOrder` 0x5D7520) [V]
`BuildIdleActions(out, pos, dir, stay, randomAnim)` makes `(rand & 3) + 1` actions `{angle, 0, duration, flag}`:
- Each direction = `dir + a random unit vector`. It is rolled again, up to 6 times, until the point 2 units away in that
  direction is visible from `pos` (`TraceVisibility == 1`, eye z + 1.4).
- `duration = stay x 15` ticks (40 when stay < 0), randomised 25..100 %.
- `randomAnim` (the 1/11 roll) applies only to non-fighting, non-human units (model name not "unhu"). It then makes a single
  action of (count x duration) with the flag set.

The brain order kind 2 carries the actions. `TickMoveOrder` runs them:
1. During the walk it returns (while the unit's order is 1 / 2).
2. `actionTimer -10000`: next action -> `QueueOrderDirectMove(cos/sin angle, turnSpeed)` (was `QueueOrderTurnTo`), timer
   -9999.
3. Then, when `playAnim` is set -> `QueueOrderSit` (was `QueueOrderKindB`); the timer = `tick + duration`.
4. Wait; then -10000 again.
5. No action left -> order kind 0.

A move that ended more than 1 m from the goal (blocked, `CUnitServer +0x18c`) drops the order.

### 8.3 Follow (`Brain::TickFollow` 0x5D6F90, brain kind 6; `AiLogicPlayer` leaders and `UMFollow`) [V]

It runs every 8 ticks (`+0x6C followTick`). After a move order toward a MOVING target, the counter is set to 6, so the next
check comes 2 ticks later [V].

**Target moving** (its order kind 1):
- The predicted position is the target's position 5 ticks ahead (vt[52] `GetPosAt`).
- When the unit is beyond `FollowMinDist` 2 of it and of its own goal: `QueueOrderMoveTo(predicted, 3 d + 10)` if the
  predicted point is more than `FollowMaxDist` 4 from the own goal.
- When near: find the first tick 6..99 ahead at which the target passes within `sqrt(1.3)` m. Then take a spot 1.365 m
  beside the target's position 40 ticks ahead (perpendicular, on the unit's side). `CAIMap::FindPath(10)`: walk there (10),
  or to the predicted position (20).

**Target standing:** walk to it (`3 d + 10`) when it is farther than `FollowMinDist` and more than `FollowMaxDist` from the
own goal. Else `ClearQueuedOrder`.

**Target dead or gone:** order kind 0.

The pathfinding page's 5.5 says the same.

### 8.4 `Brain::FindRandomReachableSpot` 0x5D7F80 [V]

1. The backoff `+0x68` is decremented on each call.
2. Take a random point in the square (up to 10 new rolls to get one inside the circle).
3. Reject it when `CAIMap::GetMaxSlopeAt > 0.3`, or when a friend-side unit (including the unit itself) stands within
   `2.5 x CUnit +0x32c` of it.
4. `CAIMap::FindPath(unit, spot, 3 d + 10)` must succeed with a cost <= 10000 d. The cost is the mover `+0x84`: the
   `SmoothPathStart` corridor cost (pathfinding.md 4.5; 0 for paths under 3 cells).
5. Else `+0x68 = min(10, d / 3)` ticks.

## 9. Saving and replication [V]

`Brain::Write` 0x5D8860 / `Read` 0x5D8310 save and load, in this order:
- kind, pos, actions, timer, target / attacker ids, alarmCondition, near / far / speed factor, waypoints;
- the logic list (kind + each logic's slot 12 / 11);
- `AiMemory::Write`: the four lists as object ids, noticed pos, interest, +0x20, ignore pairs, heard sounds, decay;
- alarm flag / slot, the 5 mob slots (`MobLogicSlot::Write` 0x45D760, was `UnitLogic::Write`), wait, active, both spell
  tables, max level, current slot.

The save versions 0x4a / 0x59 / 0x70 gate parts of the record.

`StimulusMap::Write` saves the stimulus grid (always empty) with the world.

Nothing of the brain is replicated to clients, except what the unit orders cause: `MoveRequest`, stance, `alarmMask` /
side / player via net section 0xb, the detection factors via 0xc, the battle button via 0xd.

## 10. Function index

Names as in `functions.tsv`; an older name used on earlier versions of this page is in parentheses.

- **Perception** (`StimulusMap`): Load 0x5C9310, ExpireBucket 0x5C9530, Add 0x5C9630 (dead), EmitFootstep 0x5C9770,
  RemoveByOwner 0x5C97B0, HearSound 0x5C98C0, PerceiveFootsteps 0x5C9CD0 (dead), PerceiveStimuli 0x5CA060 (dead),
  RefreshNearbyUnits 0x5CA1D0, SetEyeAndDirection 0x5CA410, SetPos 0x5CA520, SeeUnits 0x5CA5A0, UpdateVision 0x5CAA00,
  Read / Write 0x5CAE30 / 0x5CAFA0; SightMap_Build 0x5CD210 (debug effect).
- **AiMemory**: Clear 0x5CB0F0, CollectHostiles 0x5CB260, CollectAttackers 0x5CB480, FindNearestSeenEnemy 0x5CB670, Tick
  0x5CB700, IsFriendOrSeen 0x5CB7F0, ComputeDetectionFactors 0x5CB850, SetNoticed 0x5CBBE0, ForceSee 0x5CBC80, SeeCorpse
  0x5CBE90, Forget 0x5CC020, Read / Write 0x5CC1E0 / 0x5CC350, `AiMemory_HeardSounds_Tick` 0x5CC9D0 (TickHeardSounds),
  HeardSounds_AppendLatest 0x5CCD40, HeardSounds_AppendAlarm 0x5CCEA0, IgnorePairs_Set 0x5CC620.
- **AiInfo**: StaticInit 0x5CDFB0, Load 0x5CE0F0.
- **Spells**: AiSpellInfo_Read / Write 0x5CE860 / 0x5CE920, GetLevel 0x5CE9B0, Spell_GetAiCategory 0x5CEDC0,
  AiSpellInfos_Build 0x5CEED0, Brain::ApplyCastOrder 0x5CF170, Order::GetSpellAndTarget 0x5CF220,
  Brain::CanReachSpellTarget 0x5CF2F0, Brain::TryAttackTarget 0x5CF3C0, AiSpellInfos::IsTargetClear 0x5CF7F0,
  AiSpellInfo_Score 0x5CF9A0, `AiSpellInfos::CastSupportSpell` 0x5CFE40 (Brain::CastSupportSpell),
  `AiSpellInfos::ChooseTarget` 0x5D0030 (Brain::ChooseTarget).
- **Logics**:
  - base classes: `AiLogicReactive::Begin` 0x5D0A50, `AiLogicStationary::Evaluate` 0x5D0A80, `AiLogicStationary::Update`
    0x5D0A90, `AiLogicStationary::Begin` 0x5D0AF0;
  - Guard: 0x4BA1C0 ctor, `GuardPoint_Init` 0x5D0B70 (init), 0x5D0BE0 Update, 0x5D0EB0 / 0x5D0F00 Read / Write;
  - Patrol: 0x5D0F60 ctor, 0x5D12B0 AddPoint, 0x5D16B0 Evaluate, 0x5D1700 Update, 0x5D1930 / 0x5D1A40 (Read / Write);
  - Sentry: 0x4BA360 ctor, 0x5D1B70 Update;
  - Follow: 0x4BA450 ctor, 0x5D1E10 Update;
  - Suspection: 0x4BA610 ctor, 0x5D1E90 Evaluate, 0x5D1F80 Update, 0x5D21A0 Begin, 0x5D2310 End;
  - Aggression: 0x4BA710 / 0x4BA830 ctors, 0x5D2390 Evaluate, 0x5D2580 Update, 0x5D26D0 Begin, 0x5D2710 End;
  - CorpseWatcher: 0x4BA920 ctor, 0x5D27D0 Evaluate;
  - Fear: 0x5D2850 ctor, 0x5D2960 Evaluate, 0x5D30A0 Update, 0x5D3650 Begin, 0x5D3680 End, 0x5D3690 / 0x5D36F0 (Read /
    Write);
  - Player: `AiLogicPlayer::InitFields` 0x5D3760 (init), 0x5D39E0 MoveToNow, 0x5D3AE0 MoveTo, 0x5D3C30 AttackTarget,
    0x5D3D20 CastOn, 0x5D3D90 CastAt, 0x5D3DE0 SetLeader, 0x5D4170 Regroup, 0x5D4A90 Update, 0x5D4CD0 / 0x5D4DB0 (Read /
    Write);
  - Brain::CollectCallers 0x5D3F50, CollectFollowChain 0x5D4600, AreFollowersClose 0x5D4860, CanWalkBetween 0x5D37E0.
- **Brain**: ClearLogics 0x5D4DF0, Reset 0x5D4E80, Init 0x5D4F70, SetOwner 0x5D5080, IsNearPath 0x5D50E0, Tick 0x5D53B0,
  OnObjectRemoved 0x5D58D0, SelectLogicSlot 0x5D5940, CallForHelp 0x5D5990, BuildIdleActions 0x5D5B40, FindLogic 0x5D5DD0,
  GetPatrolLogic 0x5D5E30, GetPlayerLogic 0x5D5E60, GetFollowTarget 0x5D5E90, GetPlayerLogicTarget 0x5D5EE0,
  GetCurrentTarget 0x5D5F20, AddLogic 0x5D5F60, RemoveLogicKind 0x5D6140, SetupGuardLogics 0x5D6230, AddLogicGuard 0x5D6300,
  AddLogicSuspection 0x5D63B0, AddLogicAggression 0x5D63F0, AddLogicCorpseWatcher 0x5D6440, AddLogicFear 0x5D6480,
  SetupSentryLogics 0x5D64E0, AddLogicSentry 0x5D65B0, BuildFromLogicSlot 0x5D6630, SetMobLogics 0x5D6D20, TickFollow
  0x5D6F90, TickMoveOrder 0x5D7520, CheckOrderTarget 0x5D76A0, ClearOrder 0x5D7790, OrderMoveTo 0x5D7AE0, OrderTurnTo
  0x5D7B30, OrderAttack 0x5D7B50, ResetLogic 0x5D7C30, OrderAttackChecked 0x5D7C60, OrderInteract 0x5D7CE0, OrderCastAt
  0x5D7DA0, OrderFollow 0x5D7E40, OnAttackedBy 0x5D7E90, IsAttackerFriendly 0x5D7F40, FindRandomReachableSpot 0x5D7F80,
  Read / Write 0x5D8310 / 0x5D8860.
- **Outside the module**: CUnitServer::Update 0x552300, UpdatePerceptionFactors 0x5536B0, PropagateAlarm 0x552E00,
  DeclareEnemies 0x552D00, WitnessMurder 0x5538D0, OnProvoked 0x551AE0; `AiAcknowledge::Reset` 0x5AEA40,
  `AiAcknowledge::Request` 0x5AEA60, `AiAcknowledge::Tick` 0x5AEA80; PlayerRelations 0x4554B0-0x455680;
  CWorldServer::ActivateLogicSlot 0x593FC0, TickActiveObjects 0x58D670, ActivateObject 0x58D5D0; `MobLogicSlot_OnChunk`
  0x46CBC0 (UnitLogic_OnChunk); UnitStats_Recompute2 0x524560; CUnit::IsPlayerInMask 0x530150, SetAlarmMask 0x52E940,
  SetAlarmMaskForce 0x52E970, SetMask248 0x530180.

**Non-AI code in this module's address range** (0x5DA000-0x5E2000). Each one is documented on its own page:
- `Movie_StepProgress` 0x5DA400 (was `Movie_PlayIntro`): the loading-video **step** (`Movies\progres.bik`).
- `Movie_PlayProgress` 0x5DA880: the looping loading video. It is dead [V]: only the unregistered dead_5DAD50 starts it as
  a thread.
- Its thread starter `Movie_StartProgressThread_5DAD50` 0x5DAD50 (CreateEventA, AfxBeginThread(Movie_PlayProgress)) and its
  stopper `Movie_StopProgressThread_5DADA0` 0x5DADA0 (stop flag g_0x7C5560, WaitForSingleObject, CloseHandle). Nothing
  reaches either of them [V].
- The static g_0x7C551C is Movie_StepProgress's DirectDraw surface, not a unit-AI / MobLogic object [V].
  `StaticInit_MovieSurface_g7C551C` 0x5DA360 (was `StaticInit_Static4_g7C551C`) zeroes it, and the atexit
  `MovieSurface_g7C551C_atexit` 0x5DA380 releases it once.
- `Movie_PlayFile` 0x5DB3F0.
- `Cursors_Register` 0x5DAEA0 (the called-shot cursors `cursor_attack_hd/bd/lh/rh/ll/rl`).
- The console 0x5DC620-0x5E00D0 (ui-framework.md 4.7). Its `filter` command sets the log mask `g_0x7C7B68`: 1 AI, 2 EVENT,
  4 GRAPHICS, 8 RPG, 0x10 UNITACKS, 0x20 NET.
- `CFlyingHitPoints::Draw` 0x5E18E0 (combat.md 8).

## 11. What is not known

* Whether `AiSpellInfos +0x28 maxLevel` (brain +0xcc) is saved. Sections 7.1 and 9 say that `Brain::Write` / `Read` save it.
  The whole-exe disassembly index says it is only a running maximum inside `AiSpellInfos_Build` and is not saved (section
  12, item 22). Either way nothing reads it.
* Which spell value gives the delay of the spell-hit sound (section 4.4: "ftol of a spell value").
* The order 0xb of `QueueOrderSit` 0x555200: `functions.tsv` describes it as sit (kind 11, stance 4); section 8.1 describes it
  as the idle animation that `TickMoveOrder` plays when `playAnim` is set.

## 12. Corrections to earlier notes

The page was first written on 2026-10-27. `docs/monster-ai.md` dates from 2026-10-20. Later work rounds checked it again:
the T3 pass (2026-11-02; log in [evidence/t3-settled.tsv](evidence/t3-settled.tsv)), deep-reads on 2026-11-03 and 2026-11-06
(log [evidence/t5/t5-read-ai-combat.tsv](evidence/t5/t5-read-ai-combat.tsv)), the whole-exe disassembly index (2026-11-06),
live checks on 2026-11-06 and 2026-11-07 (the alarm wait, table 3.4), and the scan of the Wait values of the campaign maps
(2026-11-03). The deep-read of 2026-11-03 checked sections 2.2, 3.6 (`BuildFromLogicSlot`), 4.1 (the margin), 6.8
(`Evaluate`), 6.9 (`Regroup`), 7.1, 7.2, 7.3 and 8.3. The deep-read of 2026-11-06 checked 4.1 (the witness flag), 6.8 and
6.9 (taming).

1. `docs/monster-ai.md`: "a monster that is hit or sees an enemy calls its friends within CallForHelpRadius" -> the radius is the unit's own `.mob` Help value
   (`brain +0x38`), 7 only when the .mob left it at the default; the call happens on every hit (`OnAttackedBy`) and **every tick** while Aggression has a target.
2. `docs/monster-ai.md`: "FollowLimit 15 ... a monster chases at most 15 units; leaving it behind works" -> no reader of FollowLimit; there is no leash, and an AI
   unit never drops a seen enemy by distance (4.1, 6.6).
3. `docs/monster-ai.md`: "RangedRunDist / RangedAttackDist ... the logic of a monster that flees: keeps 4 away and shoots from 7" -> they are the kiting
   distances of `AiLogicFear::Evaluate` for ranged units: retreat when an enemy is inside 7 (4 while attacking); the shooting is Aggression.
4. `docs/monster-ai.md`: "A monster knows a unit once a factor drops below 1; the factors are ... kept at most 3, one per sense" -> `ComputeDetectionFactors` is the
   hero's detection meter (player units only, `CUnit +0x4c8`); monsters use the vision / sense-life / hearing tests of section 4 (same ranges, plus the view cone and
   occlusion for vision; hearing is event-driven with a 26-tick delay).
5. `docs/monster-ai.md`: "hearing: footsteps (StimulusMap::PerceiveFootsteps) and sounds ... a fight, a loot, a cast make noise with a radius of noise x 1.5" ->
   footsteps are `HearSound` events (loudness `footstepMult x noise x material`); attacks and casts are `x 2`, loot `x 1.5`; `PerceiveFootsteps` is dead code.
6. `docs/monster-ai.md`: "smell: a third range (+0x2b4), used by animals" -> dead (only the detection meter reads smell).
7. `docs/monster-ai.md`: "a target that cannot be reached or attacked is ignored for 20 ticks" -> only when it was the sole scored option for that target.
8. `docs/monster-ai.md` / `hierarchy.md`: "+0x18 attention (0..1000, decays by +0x1c), +0x1c notice kind" -> +0x18 is the interest, +0x1c the per-tick decay
   (-1 / -2 / -3) which also identifies the kind; "+0x24 ObjRefList forced-seen" -> the neighbour list; "+0x14c list" -> the friendly-corpse list head.
9. `hierarchy.md`: slots "6 Leave(brain), 7 (ret 4)" -> 6 = Begin (new current), 7 = End (old current); "4 Enter" runs every tick for every logic (Evaluate).
10. `hierarchy.md`: "0x4BA710 Suspection, 0x4BA610 Aggression" -> 0x4BA710 constructs Aggression (vtable 0x73D260), 0x4BA610 Suspection (0x73D1F8).
11. `hierarchy.md`: "+0xe0 / +0xe4 current point, +0xe8 stay time" -> these are `AiMemory` noticedPos / interest (brain +0xd0 + 0x10 / +0x18).
12. `hierarchy.md`: "CAIMap (class name from the StimulusMap::Load string; one global at 0x7B2798)" -> the object at 0x7B2798 is the `StimulusMap` (CAIMap +0x26c8).
13. `functions.tsv` (before this page's work list was merged into it): 0x5C9770 is `StimulusMap::EmitFootstep` (the old
    name is not recorded here); `AiSpellInfos::CastSupportSpell` 0x5CFE40 casts support spells only;
    `WorldServer::OrderMoveTo / OrderOnTarget` are `AiLogicPlayer` methods; `Alertness` is the voice reaction object; `AggroTable_Add` is `PlayerRelations::DeclareHostile`
    and `CWorldServer +0x12c64` a `PlayerRelations`; `UnitAI_OnAttackedBy` is `Brain::OnAttackedBy`; `Brain::IsTargetHostile` tests friendship (no caller).
14. `docs/game-exe/pathfinding.md` 5.5: "`AiLogicPlayer::Update` ... `IsNearLeader`" -> the function is `Brain::AreFollowersClose` (true when every follower
    of this unit is near); the distances 9 / 6.6 m are right.
15. `docs/game-exe/gs-functions.md` UMFear: "flag != 0 is the always afraid variant" -> player-fear (6.10).
16. `structs.tsv`: `CUnitServer +0x980 brain` is embedded (0x190 bytes), not a pointer; `+0x174` is used as a byte "fighting" flag by the AI; `CUnit +0x24c`
    is the owning player, `+0x248` the attackable-sides mask.

Items 17 to 21 come from the deep-read of 2026-11-06 and the T7 rounds; items 22 to 28 list the older wording of this page.

17. This page 6.8 (`AiLogicFear::Update`): "a point 5 m away from the origin with jitter" -> 5 m from the **unit**, straight away from the origin, plus
    a uniform x / y jitter; "not moving" = neither the current nor the queued unit order is a move.
18. This page 6.8 (`Evaluate`) and 8.4: "`FindPath(budget 3 d + 10, slope 3)` cost" -> the third argument is `FindPath`'s minDist (3 m), and the cost
    is the mover's `+0x84` corridor cost from `SmoothPathStart` (0 for paths of fewer than 3 cells), not the Dijkstra path cost.
19. `structs.tsv` `AiLogicFear +0x24 kiteSpotValid = 1.0` -> the kiting spot's z, doubling as the validity flag.
20. `functions.tsv` (t7 g10): `CUnitServer::IsQuickItemId` 0x54B820 "quick item of subtype 5 / 8" -> true only for subtype 8 (potions /
    scrolls): the code tests "5 or 8" and then "8" again, so a wand (subtype 5) DOES switch the brain to kind 4 (the QueueCastOn row) [V].
    `AiLogicPlayer::Reset` 0x551EC0 is the slot 2 of `AiLogicTamed` (vt 0x73F0C4: the Player dtor in place, then rebuilt as Tamed);
    its `functions.tsv` name is now `AiLogicTamed::Reset`. The Player's own slot 2 is 0x552000 (`AiLogicPlayer::Reset`, was
    `Reset2`); `UnitTaskA_Dtor` 0x5520D0 = `AiLogicPlayer::dtor`.
    `CUnitServer::InitSubobject20` 0x54EAC0 is `MoveRequest::InitCellList` (the stack MoveRequests of the AI path checks).
21. `functions.tsv` (T7 n03): `StaticInit_Static4_g7C551C` 0x5DA360 "unit-ai / MobLogic TU" -> the Movie TU: g_0x7C551C is the
    loading-video DirectDraw surface of `Movie_StepProgress` (released by the atexit 0x5DA380) [V]. Its name is now
    `StaticInit_MovieSurface_g7C551C`.
22. This page 7.1 and 9 (2026-11-03): `maxLevel` "saved by `Brain::Write` / `Read`". The whole-exe disassembly index
    (2026-11-06) says: `maxLevel` is only a running maximum inside `AiSpellInfos_Build` and is not saved. The two notes
    disagree; see section 11.
23. This page 2.2, step 10, kind 4: the target goes to the ignore pairs when `CUnitServer +0x18C moveDone` is set, not when
    `enemySeen` is set.
24. This page 3.5: earlier notes called slot 6 "Leave" and slot 7 unknown. `Brain::Tick` calls slot 7 on the old current
    logic and slot 6 on the new one.
25. This page 4.1: the old "lost from sight" notes assumed a symmetric rule. The distance test exists, but the enemy test
    gates it.
26. This page 7.2: the distance terms were corrected in the deep-read of 2026-11-03 (for kinds 0..4 the range is not
    subtracted).
27. This page 7.3: the earlier text tied the early return of the baseline to `filter`. The code tests the candidate count.
28. The work brief for this page named the range 0x470000-0x474000 as AI code. It holds no AI code: it is the 3DS scene
    converter.
