# Unit combat and the server unit tick in game.exe (CUnitServer, UnitStats, CUnit, CUnitClientSpecific)

This page describes combat in game.exe: the server tick of a unit, the orders, the attack, hit chances, damage, the unit
stats, experience, the save record of a unit and what the client shows. It was written from the typed Ghidra decompiles of
the Russian `EIStarter OBT-1/Engine/game.exe`. These address ranges were read:

- 0x520000-0x529000: the stats and the damage.
- 0x52E000-0x53A000: `CUnit` and `CUnitClientSpecific`.
- 0x545000-0x55E000: `CUnitServer`.
- The callers in 0x664000-0x674000 (the player messages), 0x5136D0 (the stats from the prototype) and 0x67BE20 (the arrow
  effect).

Pages next to this one:

- Movement itself is in [pathfinding.md](pathfinding.md).
- The unit AI (`Brain`, AiLogic*, 0x5C8000-0x5E2000) has its own page ([unit-ai.md](unit-ai.md)). This page names only its
  entry points into `CUnitServer`.
- Spells are in [spells.md](spells.md). Items are in [items.md](items.md).

The working lists of this page had 212 function rows (now in `functions.tsv`) and 217 field rows (now in `structs.tsv`).

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual
addresses (VAs). Offsets are in bytes. A "tick" is the server world tick `CWorldServer +0x64`. It is 55 ms at normal
speed, so 18 ticks per second (see pathfinding.md).

## Summary: how to re-implement it

1. **One tick per unit** (`CUnitServer::Update` 0x552300). Each tick the unit does these steps:
   - It regenerates every 15 ticks.
   - It refreshes the spatial grid and ticks the passive item spells.
   - It runs the AI (threat factors, alertness, `Brain::Tick`) and the alarm propagation.
   - If the unit is in a "thinking" state (0 walking, 1 turning, 2 standing, 6 idle) and is not frozen, three steps run:
     `Think` (dispatch the queued order, stance changes, one step of the combat order), `TickState` (the step of the state
     itself: movement, action timing, animation end) and `TickAnimation` (advance the animation queue and replicate the
     clip).
   - Dead units only sink.
2. **Orders are a queue with two slots.** A caller writes the *queued* order (`+0x1B4`, 0x24 bytes, kinds 0..11).
   `DispatchQueuedOrder` 0x54A900 moves it into the *current* order (`+0x190`) and starts the matching state. A combat order
   (3 attack, 4/5 cast, 6 interact) runs at every Think through `TickCombatOrder` -> `ExecuteCombatOrder`:
   - Out of reach: the unit chases the target (`ApproachTarget`).
   - In reach: the unit plans the action (`PlanActionApproach`: the animation, the exact start, strike and end ticks, the
     facing) and enters **state 5** (`StartAction`).
3. **The hit is decided when the swing starts, not when it lands.** `ExecuteCombatOrder` builds the hit record
   (`BuildHitRecord` 0x54F630: damage roll, type factors, backstab, called shot). Then it asks the *target* to roll it
   (`ResolveHitChance` 0x553DF0 -> `ComputeHitChance` 0x555BD0). The chance is: skill + a random band - a distance term + a
   weight ratio, compared with the defence of the target. At the end tick of the action, `CompleteOrder` calls `FireAttack`:
   - Melee applies `target->vt[31]` (= `CUnitServer::TakeHit` 0x553F40) at once.
   - Bows and crossbows launch a `CEffectArrowFigure`. It carries the hit that is already resolved and applies it on arrival.
4. **Damage is per body part.** `UnitStats_ApplyHit` 0x5254B0 subtracts the placement armor (7 damage types, scaled by the
   difficulty). The armor tiers of the part absorb more. The rest hits the HP of the part (`UnitStats_ApplyDamage`
   0x525070). A part is crippled (one blow >= the part max, of a crippling type) or dies (HP <= 0).
   - **The unit HP is derived**: `HP = maxHP - sum over parts of (max-hp)/max * rate * maxHP`
     (`UnitStats_ApplyBodyPartPenalties` 0x5259B0).
   - Death = the placement HP < 1 (`specific vt[17]`). `OnDamaged` 0x553AC0 handles it.
5. **Stats** live in `UnitStats` (0x704 bytes at `CUnitServer +0x1E0`). Base attributes + perks give the current values.
   - `maxHP = str/25 * 30 * 1.1^L`, with `L = log(exp/50)/log(1.61)`.
   - Action speed = `max(1, (1+quickness%) * armFactor * (dex*0.2+10))`.
   - Attack period = weapon frames * 15 / action speed.
   - Everything the client shows comes from the packed 0x108-byte copy at `CUnit +0x330` (net section 4).
6. **The client plays; it does not decide.** It receives the clip index and start tick (net section 8), the stance and
   weapon (6), the packed stats (4) and the move request (10). It computes the animation playback, the sounds, the blood,
   the wound textures and a HUD estimate of the hit chance (`CUnit::HitChanceVs`).

## 1. Conventions

| Thing | Value |
|---|---|
| unit object | `CUnit` (0x4DC bytes, kinds 0x32..0x34; 0x32 = humanoid with the full animation set). The server-side object `CUnitServer` (0xB20) is at `CUnit +0x240`; its owner is at `CUnitServer +0x1C`. The client-side object `CUnitClientSpecific` (0xDC) is at +0x240 |
| placement | `CMapObjectServer +0x20` (reached as `unit->specific(+0x170) + 0x20`): `+4 regen tick, +8 HP, +0xC max HP, +0x10 HP regen, +0x14 mana, +0x18 max, +0x1C mana regen, +0x20.. 7 armor pairs {base, current}` [V] |
| stats | `UnitStats` at `CUnitServer +0x1E0` (so `CUnitServer +0x250 = stats +0x70`, and so on). The packed form is at `CUnit +0x330` (`UnitStats_PackToRecord` 0x522CE0) |
| time | ticks (ints). Animation durations in ticks = clip frames * the `CUnit::AnimDurationFor` factor. Attack period = `weaponProto +0x6C * 15 / actionSpeed` [V] |
| distances | metres. Reach = own radius `CUnit +0x32C` + target radius + weapon range `CItemWeapon +0x58` (natural: `stats +0x70`) [V] |
| damage types | index 0..6 = impaling, slashing, crushing, thermal ("termical"), chemical, electrical, general (log strings in `UnitStats_ApplyDamage`) [V] |
| hit locations | 0 head, 1 torso, 2/3 arms (log "LHand"/"RHand"), 4/5 legs, 6 = any / whole body [V] (`TakeHit` log table, `PickHitLocation` pairs) |
| weapon kinds (`CItemWeapon::GetDamageKind` 0x6A07F0 = weapon proto +0xC) | 0 sword, 1 axe, 2 dagger, 3 spear, 4 bludgeon, 5 bow, 6 crossbow [V]. Without a weapon the natural attack kind of the unit (`UnitStats +0xAC`, proto +0x78) is used. Any value >= 7 gives mask 0 (the unarmed set, 0x5474B0). The unit data holds 3, 5, 8 (the human heroes) and 16 (bats, mages) [V, databaselmp]. The attack kind mask `1 << kind` selects the animation set |
| random | ISAAC words `g_0x7A9D48[g_0x7A9D44]` (`rand % n`). The hero damage and accuracy use CRT `rand()` |
| difficulty | `g_0x79BEC0` indexes two float tables. 0x7C54A0[] scales the armor of non-player targets. 0x7C54AC[] scales the natural attack skill of monsters. Both are 1.0 at static init [V] |
| stats constants (`AiInfo_StaticInit` 0x5CDFB0) | 0x7C5454/68 = 25, 0x7C5458/6C = 30, 0x7C545C/70 = 50, 0x7C5460/74 = 1.1, 0x7C5464/78 = 1.61, 0x7C5488 = 200, 0x7C548C = 1.61, 0x7C543C/40/4C = 0.5, 0x7C5448 = 0.33, 0x7C549C = 0.3, 0x7C5438 = 100 (turn mult), 0x7C5430 = 3.0 (backstab base) [V]. They are fields of the AiInfo block 0x7C53F8 (0x7C5454 = +0x5C HP_Val_1 ... +0x6C HP_Val_5, 0x7C5468.. = MP_Val_1..5, Skill_Val, Perk_Power_Base, Consider_*). aiinfo.res [RPG] overrides them at load (`AiInfo_Load` 0x5CE0F0, unit-ai.md 3.1) [V] |

## 2. The server unit tick

`CUnitServer::Update` 0x552300 is slot 6. The world calls it for every unit [V]:

```
alive (CUnit +0x274 == 0):
  Placement_Regenerate 0x523740 (every 15 ticks)  -> changed: UnitStats_Recompute2 0x524560, net sections 0 and 4
  (worldTick & +0x914) == 0 -> UnitGrid_Insert(0x7B2798, pos)  (+0x918 cell; the mask comes from the unit's speed, UpdatePerceptionFactors, was UpdateSpeedFactors)
  TickPassiveSpells 0x552B90
  player unit: AiMemory::ComputeThreatFactors(+0xA50) -> net 12; +0x938 idle counter: > 500 and rand%1001 == 0 -> player message 0x29, counter = 400
  Alertness::Tick(+0xB10); Brain::Tick(+0x980)        <- the AI (other document); it writes the queued order
  flags &= ~0x8000; PropagateAlarm 0x552E00
  state in {0,1,2,6} and !(flags & 0x1000000 frozen) and +0x144 == 0:  Think 0x54B390; TickState 0x5499F0; TickAnimation 0x546F30
  else: state 5 and queued order kind 1 -> CancelAction(force); TickState; TickAnimation
dead: z -= (+0x8F4 += 0.01) per tick until 0 (net 2); once (+0x18D): CWorldServer::OnUnitDied 0x593AF0, player notified, SetPlayer(0),
      Brain::Reset, both orders cleared; TickAnimation
```

`Think` 0x54B390 runs these steps in order:

1. `DispatchQueuedOrder`. When it returns 1, it started something, and Think is done.
2. `UpdateStanceFlags` 0x54A620.
3. `ApplyPendingStance` 0x54A150. When a stance transition animation is running, Think is done.
4. By the kind of the current order:
   - 1 or 2 in state 6: the order is finished. `+0x18C = 1`. Player message 0xE is sent when `+0x145` (blocked) is set and
     there is no follow target. The queue gets kind 0 (stand).
   - 3..6: `TickCombatOrder` 0x54DD70.
   - 7: the queue gets kind 0.
5. `DispatchQueuedOrder` again.

`TickState` 0x5499F0:

- State 5 and `!TargetInRange` 0x549D40: `CancelAction(0)`.
- Frozen: `+0x20 = 1`.
- `+0x144` (a hit reaction interrupted the animation): the saved queue `+0x148/+0x15C` is restored.
- Then the step of the state (table below).
- At the end `+0x160 = -1`.

`TickAnimation` 0x546F30:

- Paused (`+0x20`): the clip, the move request ids and all timers (`+0x38, +0x15C, +0xDC, +0xE0, CUnit +0x258`) are shifted by
  one tick. Time stands still for the unit.
- `+0x21` (frozen animation): only the timers are shifted.
- Otherwise `AdvanceAnimQueue` 0x546B40 pops the finished entries. `CUnit::SetAnim` 0x52EA90 replicates the head of the
  queue (`+0x254` clip, `+0x255` next, `+0x256` flags, `+0x258` start tick, section 8). Looping entries (+8 == 1) keep the
  start tick moving.

### 2.1 States (`CUnitServer +0x164`) [V]

| state | meaning | entered by | TickState does |
|---|---|---|---|
| 0 | walking a path | `BeginMoveTo` 0x548700 | weapon switch (`+0x270 != +0x26C` -> vt[25] `SelectWeapon`); `+0x146` -> re-plan; `TickMovement` 0x547890 |
| 1 | turning in place | `StartTurnTo` 0x548960, order kind 2 | `TickMovement` |
| 2 | standing (waiting: order 0, or waiting for the target to come into reach) | `DispatchQueuedOrder` kind 0/11, `ApproachTarget` | weapon switch; pending hit reaction `+0x160` -> `RestartIdleAnim` 0x547100 |
| 3 | one-shot animation (stance transition, script animation, death, action recovery) | `PlayOneShotAnim` 0x548DE0 (was "StartAttacking") | queue empty -> state 6, callback `+0x978`, Think |
| 4 | looping script animation (order kind 8) | `PlayLoopAnim` 0x548FA0 (was "StartCasting") | like 2 |
| 5 | action wind-up (attack / cast / use item) | `StartAction` 0x5494D0 (was "StartAttackAnim2") | `TickAction` 0x549160 |
| 6 | idle, no order | `Stop` 0x555840, `CancelAction`, arrival | nothing (Think dispatches the next order) |

`SetState` 0x547090: state 5 sets the timeout `+0x180 = now + 10`. Every other state calls `CUnit::UpdateMoveParams`
0x530570 and drops the hit effect `+0x17C`. Older names of the states were wrong (see the corrections at the end).

### 2.2 Stance, combat mode, running

`CUnit +0x264` is the applied stance (0 crawl, 1 sneak, 2 walk, 3 run, 4 sit). `CUnit +0x268` is the wanted stance. The
server keeps two byte blocks [V]:

- Current: `+0x168` the stance (3 is folded to 2), `+0x16D running`, `+0x16C combat mode` (weapon drawn).
- Wanted: `+0x170/+0x175/+0x174`, the same three values.

`UpdateStanceFlags` 0x54A620 derives the wanted values at every Think:

- Combat mode wanted = 1 for an attack order (kind 3). Otherwise it is 0 for player units. Monsters keep it.
- Run wanted (`+0x175 bit 1`) when the run byte of the order (`+0x1B0`) is set and the unit stands.

`ApplyPendingStance` 0x54A150 applies the wanted block [V]:

1. When stance and combat mode both match, there is nothing to do. It returns 0.
2. Otherwise the unit is lifted off the collision map, and the passability of the old cell is noted.
3. The wanted block is applied (stance, combat mode, running, the `+0x16E` word). `CUnit +0x264 = 3` when the running bit is
   set, else the stance. `UpdateMoveParams` sets the new move class.
4. A **stance** change is tested on the passability map. The new class must find the cell of the unit passable. When the
   old class already stood on an impassable cell, one passable neighbour is enough (`HasPassableNeighbour`).
5. Refused: everything is restored and wanted := current (`stancePending` is cleared unless the stance is 2). `CUnit +0x268`
   is derived again. Message 0xD goes to the owner. It returns 0.
6. Accepted (net section 6):
   - A walking unit whose stance changed stops (mover reset, stand facing forward, side 0, state 6).
   - A walking unit with only a combat-mode or run change skips the clip.
   - For any order other than an attack (kind 3), `BuildTransitionAnim` 0x5516D0 builds the clips from the old block to
     the new one. When it yields clips, the unit stops and `PlayOneShotAnim` plays them (state 3). So **an attack order
     changes stance instantly**.
   - When the queue is empty (kind 9), the current order is copied back into it (kind, param, target, pos, exact, extra,
     run). It is dispatched again later.
   - It returns 1 for every applied change, not only while a clip runs. Think then ends its step.

`UpdateStance` 0x548520 (called from `BeginMoveTo`) turns running on when it is wanted and the unit stands on walkable
ground and is not crippled or overloaded. `UnitStats_EffectLevel` 0x5241C0 tests this: 1 = leg ratio < 0.5, 2 = carried >
carry max (messages 0x14/0x15). It writes `+0x264 = 3` and sets `+0x146` (the path is planned again).

A player's stance message goes `CPlayerServer::OnMsg35_SetStance` 0x6709D0 -> `RequestStance` 0x555270 (was
"SetAttackMode"). It checks `StanceAllowedHere` 0x54A5A0. Run is refused when `EffectLevel(1) != 0`. Message 9 is sent on
success.

Speeds per stance: `CUnit::GetSpeeds` 0x52F920 (pathfinding.md 5.3). `CUnitServer::UpdatePerceptionFactors` 0x5536B0
(slot 45) derives the AI factors:

- noise `+0x8F8`: crawl 0.4, sneak 0.2, walk 1, run x2; 0 when standing.
- visibility `+0x900`: 0.5 crawl, 0.75 sneak, x1.5 while casting a spell that is not silent.
- night visibility `+0x904 = world+0x88 * ((1-night) + night * nightSight%)`.
- the grid refresh mask `+0x914`, by speed.

## 3. Orders

### 3.1 The order record (0x24 bytes, current `+0x190`, queued `+0x1B4`) [V]

| off | field | use |
|---|---|---|
| +0 | kind | 0 stand, 1 move to, 2 turn to, 3 attack, 4 cast at point, 5 cast on object, 6 interact, 7 script animation, 8 looping script animation, 9 none, 10 use quick item, 11 sit |
| +4 | param | 1: group flag (`CollectPartyFollowers`). 3: hit location 0..5, 6 any. 4/5: spell item id (bit 31 set = a quick item in a weapon slot, `id & 0x7FFFFFFF`). 6: 0 use an item with the science skill, 1 steal, 2 tame (does nothing, 3.3), 0x18A95 loot a corpse (QueueOrderTalk, dead target only). 10: slot |
| +8 | target | refcounted object |
| +0xC | pos[3] | 1: goal, z = max path length. 2: direction. 4: cast point |
| +0x18 | exact | locked to a position: reach 0.2 (`OrderReachDistance`), 1e10 in `PlanActionApproach`, no path validation |
| +0x1C | extra | 1: 1 = report the move result (message 1 / 0xE). 2: turn speed. 7/8: clip index |
| +0x20 | run | stand up and run: forces wanted stance 2 when crawling, sneaking or sitting, and sets the run flag |

Entry points. All of them write the queued slot. For player units they then call `ValidateQueuedOrder` 0x54E600. It also
sends the path preview `CPlayerServer::SendMsg0E_MoveState` and the failure message 0xB/0xE.

| function | caller | queued |
|---|---|---|
| `QueueOrderMoveTo` 0x554740 / `CUnitServer::QueueOrderDirectMove` 0x5546B0 | AI, `AiLogicPlayer::MoveToNow` 0x5D39E0 (click), script `Order_MoveTo` | 1 / 2 (pathfinding.md) |
| `QueueOrderAttack` 0x554B30 (target, location, run, msg) | `AiLogicPlayer::AttackTarget` 0x5D3C30 <- `CPlayerServer::OnMsg31_Attack` 0x670190 (the player's click: unit ids, target id, location); `Brain::OrderAttack` 0x5D7B50 / `OrderAttackChecked` 0x5D7C60, `AiSpellInfos::CastSupportSpell` 0x5CFE40, `AiLogicPlayer::Regroup` 0x5D4170 | 3. A dead body part -> 6. Melee without a bow on a unit flying 1.5 or higher (`proto +0x24 + z`) -> message 0xC and refused |
| `QueueCastAt` 0x554D00 / `QueueCastOn` 0x554F50 (spell id, pos / target, run) | `CPlayerServer::OnMsg32_CastAt` 0x6708D0 / `CPlayerServer::OnMsg33_CastOn` 0x670820 -> `AiLogicPlayer::CastAt/CastOn` 0x5D3D90/0x5D3D20; `Brain::OrderCastAt` 0x5D7DA0, `Brain::ApplyCastOrder` 0x5CF170, `AiLogicAggression::Update` | 4 / 5. Quick items of subtype 8 (scrolls) are cast at once. Player units need `MagicSkill(school) >= spell +0x50` (message 0x13) and no flag 0x10000000 (silenced). Validated with message 3 when affordable |
| `QueueOrderInteract` 0x5553B0 / `Interact2` 0x555480 / `UseOn` 0x555570 / `Talk` 0x555630 | `Brain::OrderInteract` 0x5D7CE0 | 6 with param 1 / 2 / 0 (+0x1C = param) / 0x18A95 |
| `QueueScriptOrder` 0x555700 (clip name) | `SSCScript::Run`, dialog scenes | 7 (8 when the clip entry's +0x14 bit 31 = loop), +0x1C = clip index |
| `QueueOrderSit` 0x555200 (was KindB) | script, `Brain::TickMoveOrder` | 11 |
| `QueueOrderUseQuickItem` 0x5557E0 (was KindA) | (no caller found) | 10 |
| `ClearQueuedOrder` 0x555180 | everywhere an order ends | 0 (stand) unless a script animation is queued |
| `RequestWeapon` 0x5552E0 (was SetOwnerField270) | `CPlayerServer::OnMsg34_SelectWeapon` 0x670960 | `CUnit +0x270`. TickState switches through vt[25] `SelectWeapon` 0x553610. It needs durability `+0x20` > 0. `CUnitServer::RebuildEquipmentLists` 0x5528F0 unlinks the other weapon items |

`DispatchQueuedOrder` 0x54A900 [V]:

- Queued kind **9 is the "empty" marker**: it returns 0. Any unknown kind also returns 0.
- Sitting (stance 4) and not kind 11: wanted stance 2. If that starts the stand-up animation, it returns 1 (the order stays
  queued).
- Every kind then moves the queued order into the current one and clears the queue. When the run byte is set, the stance is
  not walking and the order is not a reachable combat order, it sets wanted stance 2. `+0x93C lastOrderTick = tick`.

Then by kind:

- **0** stand: unless the unit already stands (state 2): `RebuildMoveAnims` with the idle set, `StopMove`, state 2. When
  the queue was empty, the start tick of the idle set = now - rand % 51, so idle units are out of phase.
- **1** move:
  - `ApplyPendingStance` first.
  - Arrival pre-test `|d|^2 < 0.02` (3D): clear the order and dispatch the next.
  - `CollectPartyFollowers` lifts the party followers off the collision map, so the path of the leader ignores them. They
    are stamped back after.
  - `+0x43C = IsCellWater`, then `BeginMoveTo(pos, z)`.
  - With `+0x1AC` set: `ReportMoveResult` when moving or not yet arrived (2D >= 0.001).
  - A refused move sets `moveDone` and dispatches the next.
- **2** turn toward a point: `CMover::ResetAndTurnTo(tick, unit, pos, +0x1AC)`, `RebuildMoveCurve`, the move anim set,
  state 1.
- **3..6**: `+0x145 = 0`, `ExecuteCombatOrder`.
- **7**: one clip (`AnimFrames(+0x1AC anim id)`) through `PlayOneShotAnim`.
- **8**: through `PlayLoopAnim`.
- **10**: `BuildActionAnimQueue(kind 6)` into the action record and `StartAction(1, 0)`.
- **11** sit: a unit that does not sit gets wanted stance 4. Refused: message 0x1B to the owner, and the order is dropped
  (return 0). A unit that already sits idles like kind 0.

`ValidateQueuedOrder(order, msg)` 0x54E600 [V] runs after every queued order of a player unit. It also sends the path
preview:

- Units without a player accept everything except interact (kind 6).
- `FindInteractPoint` fails: preview `SendMsg0E_MovePath(kind 3, failed 1, eta 1e6)`, refused.
- A unit without a player: accepted.
- The target is already reachable now (`CanReachTarget` and `IsOrderTargetReachable`): preview (kind 3, ok). `msg` is sent
  as a unit event when `msg < 0x2A` or `== 0x30`. Accepted.
- Otherwise the preview kind is 2 for attacks and for spells whose proto `+0x10 == 0`, else 1.
  - An order that is not exact computes a scratch path `CAIMap::FindPath(unit, target position, budget 1e6)`. The costs are
    uniform (`+0x43C = 1` for the call), and the target is lifted off the collision map. On failure the path is reset to
    the cell of the unit. The path is exported into the preview. The order is accepted when `CanReachTarget` holds and,
    with the unit placed at the path end, `IsOrderTargetReachable` holds. Then the ETA = `PredictInterceptTime`.
  - An exact-position order tests the same from the half extents of the request, without a path.
- The preview goes out with `(kind, failed, eta)`. A refusal sends message 0xB (attack) / 0xE (others) instead of `msg`.
  The return value is the acceptance.

### 3.2 Combat orders per Think

`TickCombatOrder` 0x54DD70 first checks the order:

- Player units must "know" a unit target (`AiMemory::IsFriendOrKnown` / `CPlayerServer::IsIdKnown`). Else message 0x12.
- Spells are blocked by flag 0x10000000.
- A dead target (vt[55] != 0) or `+0x145`: message 0xB (attack) / 0xE, the order is cleared and `CancelAction(0)` runs. Talk
  and use on bodies are allowed.

Otherwise it calls `ExecuteCombatOrder` 0x54D960 [V]:

0. An attack (kind 3) before the next-attack tick `+0x184` goes straight to `ApproachTarget` (no planning).
1. Weapon switch (`CUnit +0x270 != +0x26C` -> vt[25]). Then `PlanActionApproach(order, +0xC4)` 0x54CA40. When it fails (not
   in reach at any tick of the turn window), `ApproachTarget` 0x54D140 chases the target (pathfinding.md 5.5), and the
   function returns. Looting (kind 6, param 0x18A95) a body that is still an aggro target (`IsAggroTarget`): the order is
   dropped.
2. Stance: spells of humanoids while crawling -> wanted 1. Any other order -> wanted 2. While `ApplyPendingStance` runs:
   `+0x18E = 1`, return.
3. **A flying target is out of reach.** The order is a melee attack (not with a ranged weapon) or an interaction. The target
   is a living unit of move class 0 (`+0x324`) whose `UnitProto +0x24 altitude + local z >= 1.5`. Then message 0xC, and the
   order is dropped.
4. Attack period: an attack whose start tick `+0xDC` would be before `+0x184` (next-attack tick) chases instead. Otherwise
   `+0x184 = max(+0x184, now + AttackAnimDuration)`, with `AttackAnimDuration` 0x54B9C0 =
   `round(weaponProto +0x6C * 15 / actionSpeed +0x210)` ticks.
5. Spells: `CanAffordSpell` 0x54BF80. Mana: `placement +0x34 >= cost +0x40 * 25/int`. Quick items of subtype 5: charge
   `+0x28 >= cost`. Else messages 0xF / 0x11.
6. Kind 3 on a unit:
   - `backstab = CUnit::IsBehindTarget` 0x530A60 (player units with a melee weapon; target facing . direction < -0.5). The
     backstab is cancelled when the target is in combat mode or the attacker uses a bow.
   - `BuildHitRecord(+0x108, backstab, +0xF0 location, +0xF4 called shot)`.
   - The target's `ResolveHitChance(hit, us)` decides hit or miss now.
   - `miss` sets the miss flag of the clip (byte +2 of the entries: the client plays the miss sound).
7. `StartAction(keepFacing = target is not already attacking us, miss)` 0x5494D0: state 5, timeout `+0x180 = now + 10`. The
   mover turns the unit toward the target id `+0xE4` (`CMover::ResetWithTarget2`) or the point `+0xFC`.
   `CUnit::ResetMover`, `+0x278 = 0` (net 7).

### 3.3 The action record (`CUnitServer +0xC4 .. +0x104`) and the strike

`PlanActionApproach` 0x54CA40 builds the action record [V]:

| field | meaning |
|---|---|
| `+0xC4..+0xDB` | the action clips as an AnimQueue. `+0xD8` is the start-tick field of that queue, copied from the clip builder |
| **`+0xDC`** | **the tick the action starts** (in reach and facing). It is not the strike |
| `+0xE0` | end tick = start + duration D. The hit is applied at the end (section 4) |
| `+0xE4` | face target id (-1 for points and for point-cast spells) |
| `+0xE8` | reach^2 (default 1e38) |
| `+0xEC` | spell flag (1 for kinds 4 / 5) |
| `+0xF0` | hit location |
| `+0xF4` | called shot (order location != 6) |
| `+0xF8` | damage kind (8 none; spell 0x28 -> 1, 0x29 -> 0, else proto +0x14) |
| `+0xFC` | direction |

The duration D:

- Attacks: from `ChooseAttackAnim`.
- Spells: the duration that `BuildSpellAnimQueue` returns for the cast time `round(castActions x 15 / actionSpeed)`
  (`CSpell +0x4C`). D is not the cast time itself (section 7).
- Others: from `BuildActionAnimQueue`.
- D is at least 1.

An exact-position order (`+0x18`) out of reach fails at once. Otherwise it tries the ticks `t = 0 .. round(pi / turnRate) +
3`. A tick is good when all of these hold:

- The predicted position of the target `vt[52](now + D + t + lead)` is within reach. For moving targets the reach is
  `(reach + 0.5)^2`, or `(0.5 * targetSpeed * (window/2 + D) + reach + 0.5)^2` when the target approaches.
- **lead** = the flight time of a point-cast spell (flag 0x20000000) with a projectile speed (`+0x30`). So casts at a moving
  unit aim ahead.
- The bearing is within 0.01 rad of our facing (else wait the turn time), unless the target is ourselves.
- `CanCastAt` 0x54C2F0 holds at `now + t + D` (spells: line of sight, max cast range of monsters).

The search stops early once the target moves away beyond the loose reach.

Reach = `OrderReachDistance` 0x54C070:

- Attacks on a unit: own radius + target radius + max(weapon range / natural range, 0.6 (0.2 between party members)).
- Spells: the range of the spell `+0x34` (10 without a spell).
- Talk: own radius + 0.3 * target radius.

`TickAction` 0x549160 (state 5):

- At `+0xDC` the clips of the record become the current animation. When `+0xEC` and `proto +0x114` are set, a `CEffect` of
  kind 0x4A is attached (`+0x17C`). Its id is 0x2027..0x202E by `+0xF8`, 0x200B by default.
- Until `+0xE0`, `Mover::Predict` keeps the unit facing the target.
- At `+0xE0`: `CompleteOrder(+0xF0)` 0x549EC0, the record is reset, state 5 -> 3 (the recovery plays out), the mover is
  settled.

`CompleteOrder` by order kind:

- 3: `FireAttack(target, +0x108)`. The order stays unless the part is dead (then location 6). The next swing is planned at
  the next Think.
- 4/5: `CastOrderSpell` 0x54EE10.
- 6: `ExecuteInteraction` 0x54F000.
- 10: consume the quick item.
- 4..6/10 clear the order.

`ExecuteInteraction(target)` 0x54F000 [V] runs for order kind 6 at the end tick of the action:

- Param **0x18A95** (loot) on a unit (type id 0x50): `CWorldServer::LootUnit(target, own player)` when the looter has a
  player. Then **the body is removed from the world** (`RemoveObject`, also for an AI looter), and a sound
  `HearSound(noise x 1.5, delay 26)` is made. A target that is not a unit: nothing.
- Params **0 and 1**: own skill `s = UnitStats_AttrSkillWithWeapons(stats, 0)`. The skill of the target is the same value
  (0 for a target that is not a unit). The log says "is using skill science / stealing his_skill = .. target_skill = ..".
  - Param 1 (steal) **fails when `s <= target skill`**: `DeclareHostile(us, target, 10)` and return.
  - Param 0 (use / science, `QueueOrderUseOn`): the record is `{1, 0, 0}`, or the vt[21] triple of the item whose id is
    the order's `+0x1AC`. Its third value `+= round(s)`. The record is handed to `target->vt[41](record, us)`. Refused:
    player message 0x11 (SciFail).
  - Param 1 success: only for a unit target without a player. `CUnit::PopRandomQuickItem` -> `CPlayer::AddItems` to our
    player ("Item has been stolen from"). No quick item: `LootUnit` (living target). Nothing to take: message 0x22
    (StealEmp). A target with a player is silently ignored.
- Param **2** (`QueueOrderInteract2`, the tame clip 0x4C40000): the branch exists (`OnProvoked(us, s)`, message 0x16 when
  refused). But the outer test only admits params 0 and 1, so **it is unreachable**. An interaction of param 2 plays its
  clip and does nothing. Taming happens only through the spell path (`CSpellEffect::Start` 0x67F870 -> `OnProvoked`,
  unit-ai.md 6.9).

`CancelAction` 0x549690 (was FinishDying):

- Before the action start tick `+0xDC`: state 6.
- After it: the recovery is spliced, state 3.
- Callers: `TickState` (target out of reach: `TargetInRange` tests `|target - us|^2 < +0xE8` at the end tick),
  `TickCombatOrder` (order failed) and `Update` (a move order arrived while acting).

## 4. The attack

### 4.1 Attack parameters (`vt[50]`: `CUnitServer::GetAttackParams` 0x555A00, client mirror `CUnitClientSpecific::GetAttackParams` 0x538960) [V]

| index | value | heroes with a weapon in slot `+0x26C` | everyone else |
|---|---|---|---|
| [0] | damage kind | weapon proto +0xC | natural `stats +0xAC` |
| [1] | skill class | `CItemWeapon::GetSkill` | first nonzero index of `proto +0x50[7]` |
| [2] | weight | `CItem +0x34` | `stats +0x80` |
| [3] / [4] | damage min / max | `+0x50` / `+0x50 + +0x54` | `stats +0x84` / `+0x84 + +0x88` |
| [5] | accuracy spread | `stats +0x78` | same |
| [6] | attack skill | `UnitStats_WeaponSkill(kind)` 0x526C70 | `stats +0x74` (natural attack) |
| [7] | defence (parry) | `UnitStats_WeaponSkill` second form; **0 for bows/crossbows** | `stats +0x7C` |

`[3]`, `[4]` and the damage roll are scaled by the strengthen/weaken buffs: `(1 + 0.003*buff 0x1D) / (1 + 0.003*buff 0x1E)`
(`UnitStats_ApplyRangeBuffs` 0x523D30).

`UnitStats_WeaponSkill(stats, kind, unit)` 0x526C70:

- Melee kinds 0..4: `perkBonus(group = kind) + meleeByte +0x6CB` + (heroes) `weaponProto +0x7B` + `attribute - 25`. The
  governing attribute comes from the first letter of entry 0 of the skills table: 'd' dexterity, 'i' intelligence, 's'
  strength.
- Kinds 5/6: `archeryByte +0x6CC + proto +0x7C + perk group 5/6 + attribute - 25`.
- Kind 8 (unarmed): melee byte + proto +0x7B + `SkillValue(0)`.
- Kind 11: the same without the perk.
- Kinds 7/9/10: 0.
- Monsters: only the byte (+ perk).
- The perk groups 0..6 = sword, axe, dagger, spear, bludgeon, bow, crossbow.

### 4.2 Hit chance [V]

`ComputeHitChance` 0x555BD0 (on the defender, A = attacker params, D = own):

```
roll   = A[5] > 0 ? 2 * rand(0..round(A[5])) - (A[5] + 1) : 0          # uniform in [-A5-1, A5-1], step 2
chance = roll + A[6] - dist(attacker, me) / (10 * attackerRadius vt[60]) + (backstab ? 0 : A[2] / (D[2] * 20))
chance = max(0, chance)
```
`ResolveHitChance` 0x553DF0:

- A defender in combat mode (`+0x174` byte 0) first cancels the backstab (`hit[13] = 1`).
- Called shot (`hit[14]`): head -25, locations 2..5 -10 (torso 0), clamped.
- `defence = D[7]`. It is **0 against a backstab** (`hit[13] > 1`).
- `hit[8] = +INF` when `chance >= defence`, else `-INF`.

The client HUD percentage (`CUnit::HitChanceVs` 0x530CD0) is the same chance without the random term, with `-2*dist/10`
for ranged weapons. It is mapped over a band of +-5 around the defence: `(chance + 5 - defence) * 10 %`, 100 above, 0
below.

### 4.3 The hit record (15 dwords, `CUnitServer +0x108`, `BuildHitRecord` 0x54F630) [V]

| idx (off) | heroes with a weapon | others | meaning |
|---|---|---|---|
| 0..6 (+0) | weapon proto +0x98.. 7 factors | `stats +0x90` 7 factors (udb +0x50) | damage type distribution; a spell hit puts its element weights into [3..5] (1.0 = spell: `Hit_IsSpell` 0x522B80, no defender roll, death kind 7; the direction code is +0x30: spells.md) |
| 7 (+0x1C) | `CItemWeapon +0x4C` | 0 | not read by the damage code |
| 8 (+0x20) | random | `stats +0x74 * difficulty 0x7C54AC[]` | the roll; overwritten with +-INF by `ResolveHitChance`; a finite value = unresolved (spells are rolled in `TakeHit`) |
| 9 (+0x24) | `proto +0x50 + rand * +0x54` (`CItemWeapon::RollDamage` 0x6A2DE0) | `stats +0x84 + rand(0..+0x88)` | **damage**, then * strengthen/weaken |
| 10 (+0x28) | 1.0 | 1.0 | armor factor (multiplies the armor subtracted) |
| 11 (+0x2C) | hit location | | 0..5, 6 = whole body |
| 12 (+0x30) | 0 | | direction code handed to `OnDamaged` |
| 13 (+0x34) | 1.0, backstab: `3.0 + backstab perk %` (`UnitStats_PerkBonusB` 0x525D60, group 22) | 1.0 | > 1: no defence and the damage multiplier ("backstab with power" in the log) |
| 14 (+0x38) | called shot byte | | |

Player `+0x108 > 1` (a cheat level) replaces the record with `Hit_Init` 0x522B40 (all factors 1, damage 3.4e36). Every
hit of the units of that player kills [V]. The byte is set by the script command `GodMode(player, mode)` (0x97,
gs-functions.md) [V]:

- 0: normal.
- 1: the units of the player take no damage (`TakeHit`) and may run without stamina (`UpdateStance` 0x548520).
- >= 2: the same, plus one-hit kills.

### 4.4 Damage application (`TakeHit` 0x553F40 -> `UnitStats_ApplyHit` 0x5254B0 -> `UnitStats_ApplyDamage` 0x525070) [V]

`CUnitServer::TakeHit(hit, attackerUnit, attackerObject)` is slot 20. `FireAttack`, the arrow and the spell effects reach it
through `CMapObject` slot 31. It does these steps [V]:

1. The "already dead" test (vt[55]) is taken **before** the hit. So a corpse is not activated or logged, and `OnDamaged`
   and the experience only run for a unit that was alive when the hit arrived.
2. Unresolved hits are rolled here. Living targets are activated and logged ("Unit N was attacked by M skill .. damage ..
   destHL Head/..").
3. **Player units take no damage while the `+0x108` (god mode) of their player is set, or when the attacker belongs to
   another player** (no PvP) [V]. Such a hit skips everything (no aggression record either) and returns 0.
4. `hit[8]` must reach own `[7]` (0 against a backstab).
5. `+0x8D8 |= 0x10`, net 4, `TriggerArmorSpells(1)` (the on-hit item spells).
6. `UnitStats_ApplyHit` with the equipped weapon of the attacker:

```
for each type i:  eff_i = max(0, dmg * f_i - hit[10] * placementArmor_i (+0x24 + 8i) * diff)   # diff = 0x7C54A0[difficulty] for monsters, 1 for player units
                  absorbed (dmg*f_i - eff_i) wears the attacker's weapon: Placement_Damage(weapon, msgBroken 0x24, msgLow 0x26; armor uses 0x23 / 0x25)
                  f_i := eff_i / dmg
total <= 0 -> absorbed, nothing happens.  location != 6 -> ApplyDamage(part)   location 6 -> split over the live parts by rate/maxHP
ApplyDamage(part = +0x110 + loc*0xF4):   state < 2 -> nothing
  per type: d = f_i * dmg; the armor tiers (heroes 2..0, others tier 0 only) with state > 1 absorb hit[10] * tier_i each (armor items worn:
            Unit_DamageArmorSlots 0x525720 -> messages 0x23/0x25), the rest * hit[13] only when hit[13] > 1.0: part.hp -= d
            d >= part.max and type bit in part.crippleMask (+4), or hp < -5*max  -> state 1 crippled, hp = -5*max, message 0x1E (arm) / 0x1F (leg)
            else hp <= 0 -> state 2 ("HL is dead")
  hit[13] != 1 -> statFlags |= 1;   placement.hp = ApplyBodyPartPenalties(placement.maxHP)
```
`UnitStats_ApplyBodyPartPenalties(stats, v)` 0x5259B0 = `v - sum over parts with state > 0 of (hp < 0 ? v*rate : (max-hp)/max * rate * v)`
(`rate` = part +0xF0). The unit HP is always this function of the max HP. `CUnit::DropBrokenItems` 0x532AC0 unequips
items with durability < 1.

**After the damage passed** (`ApplyHit != 0`):

- `CUnit +0x350 = death kind`:
  - 7 without an attacker unit, or for a spell hit.
  - A humanoid attacker (kind 0x32): the damage kind of its equipped weapon, else its natural kind `CUnitServer +0x28C`.
  - **Any other attacker (monsters 0x33 / 0x34 and objects): its `+0x18` value + 0x10.**
- `Recompute2`, net 0/4.
- `OnDamaged(attacker, hit[12])` 0x553AC0 (was "OnKilledBy").

`OnDamaged`, **still alive** (`specific vt[17] == 0`, HP >= 1):

- `TriggerArmorSpells(0)`, `PlayerRelations::DeclareHostile` 0x455680, `Brain::OnAttackedBy` 0x5D7E90 (was
  `UnitAI_OnAttackedBy`).
- Alarm flag 0x80000 -> `PropagateAlarm`.
- `+0x160 = HitDirectionFlag` 0x5518F0 (front 0xC00000 / back 0x1000000 / sides 0x800000, 0x400000). The hit reaction
  `BuildHitDeathAnimQueue(dir, 0)` plays at the next TickState through `RestartIdleAnim`. It interrupts the current clip
  and freezes the timers (`+0x21`).

`OnDamaged`, **dead**:

- Attacker alertness 9, or player message 0x30.
- `WitnessMurder` 0x5538D0 on both lists of known units.
- `ClearBuffs`.
- `SetDead(1)` 0x546720 (`CUnit +0x274`, grid re-registration, net 7).
- The death clip (`BuildHitDeathAnimQueue(dir, 1)`: class 0x1C0000, variants per stance) through `PlayOneShotAnim`
  (state 3).
- The stimuli are removed. Party members call `AiMemory::SeeCorpse`. Multiplayer flag 0x20000000.

**Experience**, back in `TakeHit`. A kill gives `CWorldServer::GiveExperience(player, proto +0x54)` 0x5911C0 when all of
these hold: the victim had no player at entry, the hit killed it, and the attacker **object** belongs to a player. The
attacker object is the third argument: the shooter for arrows, the caster object for spells.

- **Online** (`Lobby_IsAlive`: a lobby client exists): the kill is credited as `GiveExperience(0, exp)`. The first hero of
  every player gets a share weighted by `sqrt` of its experience, whoever made the kill [V live: a hosted session with
  um-bot, 4 boar kills by the host and by the bot. 5.0 per boar was split 4.9871 / 0.0129 = sqrt(74.7 million) :
  sqrt(500). A control run with two heroes of 500 experience gave 2.5 / 2.5. See docs/multiplayer-protocol.md "Experience
  in a multiplayer session"].
- Offline (single player, or LAN without the lobby): the player of the killer gets it, split among its living heroes.

**A miss or an absorbed hit** returns 0 and only records aggression (`PlayerRelations::DeclareHostile`, was
`AggroTable_Add`; then `Brain::OnAttackedBy`, was `UnitAI_OnAttackedBy`). It declares hostility only for a unit attacker
(type id 0x50), with weight 10. `Brain::OnAttackedBy` runs also for a null attacker.

**The corpse**: `Update` sinks it 0.01 m/tick^2. The client plays the "mo_dw" wound textures and effect 0x2043.

`FireAttack` 0x54F450 also triggers the embedded spell of the weapon (`TriggerWeaponSpell` 0x54F850: `item +0x44`, flag
bit 16, cost <= charge `+0x28`). It makes noise (`StimulusMap::HearSound`, radius `stats +0xFC * 2`, kind 0x1A) unless
the hit is a backstab.

**Ranged**: a `CEffectArrowFigure` (kind 0x5B) gets the attach point of the owner, `+0x150` target id, `+0x15C` shooter
and the 15-dword hit at `+0x160`. `CEffectArrowFigure::Update` 0x67BE20 moves it along `ComputeFlightVector`. When
`+0x14C` (arrived) is set on the server, it calls `target->vt[31](hit, shooter, shooter)`. **An arrow always reaches its
target, and the hit or miss was already rolled at the shot** [V]. There is no projectile collision with other units in
this code.

### 4.5 Attack animation selection

`ChooseAttackAnim` 0x54F970 [V]:

- A target that is not a unit: middle strike, location 1.
- The body part: order param 6 = random from {0 x2, 1 x6, 2..5 x3 each} (20 slots, ISAAC). Params out of range -> 1. Both
  then go through `UnitStats_PickHitLocation` 0x525B20: the wanted part if it works, else its pair (0<->1, 2<->3, 4<->5),
  else a random living part, else the torso. **A called shot (param 0..5) is used as given, without that redirection.**
- The strike height is random, in 1 cm steps, inside the overlap of two bands:
  - The band of the target part, above its terrain z: head 0.8..1.0 of the target height `CUnit +0x14C * 2`, parts 1..3
    0.4..0.8, legs 0..0.4.
  - The own band of the attacker: z .. z + height.
- The height flag:
  - 0x1000000 high when the target band is above the attacker, 0x3000000 low when it is below, else by the chosen
    height.
  - Then, for targets farther than 5 m, by the slope: `dz / distance` > 1.732 high, < -1.732 low (steeper than 60
    degrees), else 0x2000000 middle.
  - | 0x800000.
- Non-humanoids (kind != 0x32): low (0x3800000) when closer than `reach - 0.15`, middle at the edge. Here reach = target
  radius + (`stats +0x64` + 1) x own radius.

`BuildActionAnimQueue` 0x550100 [V]:

- Attacks: clip key = `attackKindMask | flags | 0x90000` (mask = `1 << weapon damage kind`, or of the natural attack kind
  < 7). A missing clip falls back to `mask | 0x2890000`, then to record 0 (with the debug string "...ArtIsTs MuSt d...").
- Interactions (kind 6), by order param:
  - 0 -> 0x5440000, 1 -> 0x5040000, 2 -> 0x4C40000 (each with a stance transition unless crawling).
  - **0x18A95 = loot / search a body**: standing 0xC000000 (0xD000000 with a bow or crossbow), other stances 0xD400000
    (0x5800000 with a bow / crossbow), plus the weapon bit | 0x40000 (| 0x40020 without a weapon).
  - Any other param -> `param | 0x40000`.
- Stance transitions are queued around the clip.
- Duration = frames * `CUnit::AnimDurationFor` 0x5327D0. The factors are per unit: `+0x4B0` attack, `+0x4B4` cast, `+0x4B8`
  hit, `+0x4BC` death, `+0x4C0` transition, `+0x4C4` special.

Clip keys (`CUnit::FindAnimRecord` 0x5301B0):

- Bits 0..6: weapon kind.
- 0x8000 sit / 0x10000 walk / 0x20000 sneak / 0x30000 crawl (`MoveModeAnimFlag` 0x5500A0).
- Class bits 0x3C0000: 0x80000 attack, 0xC0000 cast, 0x1C0000 death, 0x200000 hit, 0x240000 transition, 0x40000 special.
- The direction and height bits above those.

## 5. Stats (`UnitStats`, 0x704 bytes at `CUnitServer +0x1E0`)

The stats come from `Unit_InitStatsFromProto` 0x5136D0 (placement, stats, proto name). Its sources are the record of the
units database (`UnitProto`, 0x120 bytes, `g_0x7AF358`) and its "udb" entry (0x168 bytes, `g_0x7AF398`, index
`proto +8`). Heroes also take values from the party record (attributes, skill bytes, experience, perk names). The full field list
is in `structs.tsv`. The fields that matter are in the table below.

`Unit_InitStatsFromProto(placement, stats, name)` [V]:

- No prototype of that name: `Object_InitDefaultStats`.
- Placement: HP = max HP = `proto +0x48`, HP regen `udb +8`, mana = max = `proto +0x4C`, mana regen `udb +0xC`. The 7 armor
  pairs `{base, current} = udb +0x6C[i] x proto +0x58` (an armor scale per prototype). `stats +0x6FC` = max HP.
- Monsters: str = HP / 3, dex = MP / 3, int = 25.
- Heroes (a hero record of that name exists): str / dex / int from the record `+0xC / +0x10 / +0x14`. The skill bytes
  `+0x6C8..+0x6CA` and `+0x6CB..+0x6D2` come from record `+0x18..+0x22`.
- Monsters get every skill byte `round(proto +0x88)`. Then `+0x6C8 / +0x6C9 = round(proto +0x8C)`, `+0x6CA = round(proto
  +0x90)`, and `+0x6CE..+0x6D0` = the magic school skills Elemental / Senses / Astral, `ftol(proto +0xF4 / +0xF8 / +0xFC)`
  (FLD30; machine code 0x51396E..0x51399B). [V live: a fresh zone1 monster of proto 237 {35, 0, 35} holds
  0 0 35 35 35 35 0 0 0 35 35; its +0xF4.. = 0.]
- Senses and detections bases: `+0xB0 + 8i = proto +0x98 + 4i`, `+0xE0 + 8i = proto +0xB0 + 4i`.
- `+0x44 = cos(udb +0x18 / 2)`, `+0x48 = proto +0x94`, `+0x4C = cos 90 deg = 0`, `+0x60` move type `udb +0x14`, `+0x64 udb
  +0x44`, u16 `+0x68 = udb +0x48`, u16 `+0x6C = +0x6E = udb +0x4C`.
- Body parts from `udb +0x8C`. Each part has 4 dwords: kind index into the part-kind table `g_0x7AF3B8` (0x44-byte
  entries), fraction, rate, -. **Fraction 0 = the part does not exist** (state 0). Else: part kind = table `+4`, cripple
  mask = table `+0x40`, fraction `+0xEC`, rate `+0xF0`, the tier states cleared, state 3.
- `+0x2C` starts at 15 (monsters) / dex / 2 (heroes). The first recompute replaces it with `dex x 0.2 + 10`.
- `expSpent +8 = 0`. Heroes then get the experience of the record (`UnitStats_AddExperienceScaled`) and learn the perks of
  the record by name. Then `expSpent = experience` (the starting experience counts as spent).

`Hero_InitStatsFromProto(stats, name)` 0x513DA0 (a new hero, no placement) is the same body for the stats only:

- It writes **both** halves of every pair (attributes, speed `+0x24/+0x28`, action speed `+0x2C/+0x30`, senses,
  detections).
- Then `UnitStats_Recompute(1.0)`, `UnitStats_FillParts`, `Recompute(1.0)`.
- A missing hero record only traces (the monster formulas are used).
- A missing prototype is meant to give `FatalError` "Can't find prototype .. for new HERO". But the code reads `proto +8`
  before that null test, so an access violation comes first. This is harmless in practice: every hero name exists.

| off | field | source / formula |
|---|---|---|
| +4 | experience | hero record +8; +0x700 = fractional accumulator (skill costs, timed gain) — **not an HP fraction** |
| +8 | expSpent | |
| +0xC/+0x10, +0x14/+0x18, +0x1C/+0x20 | str, dex, int base / current | monsters: `proto +0x48 (HP)/3`, `proto +0x4C (MP)/3`, 25; current = base + perk groups 23/24/25 |
| +0x24, +0x28 | base speed, speed | `proto +0x60`; `speed = base * legFactor` -> `CUnit +0x344` |
| +0x2C, +0x30 | action speed base, action speed | `dex*0.2 + 10` (15 for monsters); `max(1, (1+quickness%) * armFactor * base + buff 0x21 - buff 0x22)`; **attack period = weapon frames * 15 / this** |
| +0x34..+0x40 | stance speed multipliers | udb +0x1C.. -> `CUnit +0x340..+0x343` |
| +0x44 | cos(view angle / 2) | udb +0x18; **-2.0 for player units** (360 deg vision) |
| +0x50 / +0x54 | carried weight / carry max | sum of item `+0x34`; `str * 12 * (1 + lift%)` (1e6 for monsters) |
| +0x58 / +0x5C | leg / arm factor | 1, 0.5 (ratio <= 0.5), 0.33 (ratio <= 0) by the worst leg / arm part; legs only when move type +0x60 == 1 |
| +0x70..+0x88 | natural attack: range, attack, spread, defence, weight, damage min, damage spread | proto +0x64..+0x74, +0x80, +0x84 |
| +0x90[7], +0xAC | natural damage factors, natural attack kind | udb +0x50, proto +0x78 |
| +0xB0.. | 6 perception pairs {base, current} | proto +0x98..: sight (`CUnitServer +0x290/+0x294`), night sight (+0xBC *= 1 + night vision perk %), hearing?, ...; buffs 12/13/14 |
| +0xE0.. | 6 detection pairs (visibility, infra, life signature, noise, scent, tracking) | proto +0xB0..; buffs 15/16/17 subtract from the detectability, 19 adds; +0xFC = noise radius; the protections go into the placement armor +0x3C/+0x44/+0x4C (spells.md) |
| +0x110 | 6 body parts x 0xF4 | kind (+0: 2 arm, 3 leg), cripple mask (+4), 3 armor tiers (+8, 0x48 each: 7 values at +4, state at +0x3C), state +0xE0 (3 ok, 2 dead, 1 crippled), hp +0xE4, max +0xE8 = `maxHP / torsoFraction(+0x2F0) * fraction(+0xEC)`, rate +0xF0 |
| +0x6C8[3] | attribute skills (science, stealing, ?) | `UnitStats_AttrSkill` 0x525E10: `dex - 25 + byte` (int for 2) |
| +0x6CB[8] | melee, archery, ?, magic schools 0..2 / 3..4 / 5..7, ?, ? | `UnitStats_MagicSkill` 0x527EB0 = `int - 25 + school byte + perk` |
| +0x6D3[36] | perk levels per group | 26 groups x 3 levels; perk table entry `g_0x7AF274[group*3 - 1 + level] +0x34` = bonus % |
| +0x6F8 | stat flags | bit 0 backstabbed, 1 head hit, 3 HP > 0 |
| +0x6FC | stored max HP | monsters (proto +0x48) |

More fields [V]:

- `UnitStats +0x48` (Skills Peripheral, proto +0x94) **is read**. `StimulusMap::SeeUnits` 0x5CA5A0 uses it as the range of
  peripheral vision (observer `CUnitServer +0x228` = stats +0x48).
- `UnitStats +0x8C` (Tuning Actions, proto +0x5C) is written but never read. A disassembly index of the whole exe finds no
  read of it.

### 5.1 Derived values [V]

- `MaxHP` 0x523E80 = `(str/25) * 30 * 1.1^L * (1 + health perk %)`.
- `MaxMana` 0x523F50 = the same with dex and the mana perk.
- `L = log(exp/50)/log(1.61)`. [V: the disassembly at 0x5248DA pushes `g_0x7C5460` (1.1), then `L`, and calls 0x6E81A0.
  That is `CRT__CIpow`, the MSVC `_CIpow` x87 helper (pow(ST1, ST0)).]
- The five numbers are the AiInfo `HP_Val` / `MP_Val` rows: 25, 30, 50, 1.1, 1.61 at `g_0x7C5454..` / `g_0x7C5468..`. The
  defaults come from `AiInfo_StaticInit` 0x5CDFB0. aiinfo.res can override them [V].
- `GetLevel` 0x556760 = `round(log(exp/200)/log(1.61))`.
- Max HP is then multiplied by the strengthen/weaken ratio `(1+0.005 b1)/(1+0.005 b2)` and **floored at 1.0** in every
  refresh (`Recompute2`, `RefreshMaxHP` 0x5243D0, `GainExperience` 0x5239B0). The branchless select `(~m & 1.0) | (x &
  m)` with `m = (1.0 < x)` is `max(1.0, x)`. So max HP never drops below 1 [V].
- Mana cost of a spell = `spell +0x40 * 25 / int` (`UnitStats_ManaCostFactor` 0x523CD0).

**Experience gain**: `UnitStats_GainExperience` 0x5239B0 has one caller chain: `CWorldServer::GiveExperience` 0x5911C0 ->
`CUnitServer::UpdateStatsFromPlacement` 0x553380. Its float argument is the share of experience. Experience `+= xp *
1.04^(int - 25)` (`stats +0x20`, constants 0x73E128 / 0x73E124). It goes through the accumulator +0x700, which only holds
negative values. Then max HP and max mana are derived again [V].

**Regeneration** (`Placement_Regenerate` 0x523740, every 15 ticks):

- Mana `+= (1 + spirit%) * manaRegen * maxMana`, only when the unit has no order.
- HP: `rate = (1 + vitality%) * hpRegen * buff 0x1F`. `UnitStats_SpendEffectBudget` 0x525800 heals the parts (shared by
  part rate; a part works again at hp >= 0.001). Then the HP is derived again.
- `Heal` 0x5543B0 (slot 21) = the same with an amount.

Skills are raised through `UnitStats_RaiseSkill` 0x528AB0 (the cost goes into the experience accumulator and `+8`). Perks
are learned through `UnitStats_LearnPerk` 0x526450. See docs/game-memory.md for the costs (verified live).

### 5.2 The unit save record (`CUnitServer::Write` 0x5561C0 / `Read` 0x555D10, slots 10 / 9; `stream +8` = save version) [V]

In order (sizes in bytes when not 4): paused `+0x20` (1), frozenAnim `+0x21` (1), the current AnimQueue `+0x24` + its start tick `+0x38`;
`CMover::ReadState +0x3C`; the action record `+0xC4` (AnimQueue), `+0xD8`, end tick `+0xE0`, face target `+0xE4`, hit location `+0xF0`,
reach^2 `+0xE8`, spell flag `+0xEC` (1), called shot `+0xF4` (1), damage kind `+0xF8`, [version > 0x47: direction `+0xFC` (12)]; `+0x144..+0x147`
(4 bytes: idle anim saved, pathBlocked, replan, standAnimApplied); the saved AnimQueue `+0x148` + start tick `+0x15C`; pending hit reaction
`+0x160`; state `+0x164`; stance block `+0x168` (8: stance, combatMode, running); wanted block `+0x170` (8: wanted, fighting, stancePending);
next attack tick `+0x184`, `+0x188`, `+0x178`; the current order `+0x190` (kind, param, target as an object id, pos 12, extra `+0x1AC`, run `+0x1B0`
(1), [> 0x47: exact `+0x1A8` (1)]); the queued order `+0x1B4` (kind, param, target id, pos 12, `+0x1D0`, `+0x1D4` (1), [> 0x47: `+0x1CC` (1)]);
`UnitStats_ReadSave +0x1E0` (version < 0x50: max HP from the placement); the perception multipliers `+0x8F8..+0x904`; taming `+0x908..+0x910`;
`+0x914`; `+0x97C`; `Brain::Read +0x980`; `AiAcknowledge +0xB10`; `+0x18C` (1), `+0x18D` (1), corpse sink `+0x8F4`; hit effect `+0x17C` (object
id, -1 none); the passive spell list `+0x91C` (count + {id, countdown}); chain link `+0x1D8` (1) + `+0x1DC` (object id); then version-gated:
> 0x43 action timeout `+0x180`, > 0x47 a dummy dword (Write stores 2), > 0x49 `+0x18E` (1), > 0x4B attack skill `+0x8E4` + effective armor
(0x10), > 0x53 idle voice counter `+0x938`, > 0x68 pending hit `+0x108` (0x3C), > 0x72 `lastOrderTick +0x93C`.

**Game bug**: `Read` fetches that last field through slot +8 (write) of the stream, on a local copy, instead of slot +4
(read). So `lastOrderTick` is never restored from a save.

The `CUnit` part around it [V]: `CUnit::Write` 0x5321C0 / `CUnit::Read` 0x531A80. They are slots 10 / 9 of both the CUnit
and the CFakeUnit vtables (the CFakeUnit entries are the inherited CUnit methods). The fields, in order:

- `CMapObject::Write`, then the Write of the specific (the `CUnitServer` record above, on the server).
- The player name (string), `alarmMask`, the id of the owner player (`CPlayer +0x24`, -1 none), side (4).
- Clip `+0x254` (1), next clip `+0x255` (1), clip start tick, animLoop, animPaused, stance, wanted stance, weapon id,
  wanted weapon, dead, walking.
- `MoveCurve::Write`, fly height, anim speed class, `moveRadius2`, the weapon id again.
- The object ids (-1 = empty) of the 4 weapon, 4 quick, 8 spell and 7 armor slots.
- The 5 detection factors, `attackableMask`, the quick-item count and ids, the radius `+0x32C`.
- [save version >= 0x49] the battle button, [>= 0x4D] the units-db name of the unit and [>= 0x6A] its prototype name.
  Older saves take the prototype from the same name.

`Read` clears flag 0x800000. It resolves the owner player only on a world whose kind is 8
(`CWorldServer::FindPlayerById`; else none) and tracks it again. It refcounts every item it finds by id.

## 6. Items in combat

Item slots of a unit: `CUnit +0x440[4]` weapon slots, `+0x450[4]` quick slots, `+0x460[8]` inventory (spells: item
`+0x44`), `+0x480[7]` armor (slot = `CItem::GetType`). The weapon in hand is the id `+0x26C` (`+0x270` = the requested
one).

**Armor**: `UnitStats_RebuildFromArmor` 0x523300 (slot 27) clears the tiers. `UnitStats_AddArmorModifiers` 0x5230C0 adds
the 7 values of each equipped armor into the parts it covers (table 0x73E048[type*3 + k]) [V]:

- The first covered part gets `+0x4C`.
- The second and third parts get the second set `+0x68` (ArmorProto `addValues`, mask `+0x88`).
- The values go into the tier of the armor (`CItem::GetSlotClass`). The tier state is set to 3, and the cripple mask is set.

`ApplyDamage` reads the tier values of every part. So the second set is the armor of the extra parts (for example the arms
of a mail shirt) [V].

**Durability**: items are placements too (`+0x20` durability, `+0x24` max, `+0x48` count). Weapons wear by the damage
that armor absorbed. Armor wears by the damage it absorbs. Below 1 -> `DropBrokenItems`.

**Ammunition**: there is none in this code. Bows need no arrows. The client only shows "rh3.arrow00"
(`UpdateArrowVisibility` 0x538C20).

**Quick items** (`CItemQuick` typeId 0x13):

- Subtype 2: consumables. Their order kind 10 is dead code: `QueueOrderUseQuickItem` 0x5557E0 and `UseConsumable`
  0x54ED10 have no reference at all in the exe (no call, no pointer). So the whole consumable path is dead, with
  `SpawnConsumableUnit` 0x58ECE0 (was SpawnDebugUnit), which only `CompleteOrder` kind 10 reaches [V].
- Subtype 5: charged magic items (charge `+0x28` >= spell cost).
- Subtype 8: scrolls (cast at once by `QueueCastAt/On`, `Unit_ConsumeItemCharge` 0x595020).

**Passive item spells**: `TickPassiveSpells` 0x552B90 casts the affordable embedded spells of the `+0x920` list on the
unit itself, on a countdown (`spell +0x20 - 3`, min 8). Those of kind 0x18 are cast only while the unit is hurt.

**Armor spells**: `TriggerArmorSpells` 0x54F8E0 runs on a hit (kind != 0x18) and on death (kind 0x18).

**`CItemWeapon +0x4C`** (hit[7]) is written but never used by the combat code [V]. Only its Equals / CloneInto / Write
read it, and `CItem::GetScriptId` 0x4BA040 when a weapon sits in the quest-item list `+0x4A0` of a unit. No shipped map
does that: all 34 listed items are quest items.

## 7. Spells cast by units (entry points only)

The path of a cast: `QueueCastAt/On` -> order 4/5 -> `PlanActionApproach` -> `StartAction` -> `CompleteOrder` ->
`CastOrderSpell`.

`PlanActionApproach` uses `BuildSpellAnimQueue` 0x550620 with the cast time `spell +0x4C * 15 / actionSpeed`. A hold entry
pads a short clip [V].

The clip key:

- Humanoids (kind 0x32): `mask | 0xC0000`, with `mask = 1 << weapon damage kind` (natural kind < 7, else 0).
  - Sneaking (stance 1): `mask | 0x28E0000`.
  - Otherwise: `| 0x10000` in combat mode, and randomly (ISAAC bit 0) `| 0x2800000` (middle) or `| 0x1800000` (high).
- Every other unit uses `0x2890000` (its middle attack clip).
- No clip: duration 0 (then 1).

The duration D. `A` = the duration of the clip (frames `+0x20` x `AnimDurationFor`). `H` = the duration up to its action
frame (`+0x40`). `C` = the cast time.

- `A >= C`: the clip alone, **D = A**. The cast time is ignored; a long clip sets the pace.
- `A < C`: **D = H + (C - A)**. The queue is `clip for H`, a looping hold `0xFF` for `C - A`, then `0xFF` for `A - H`.
  Units with move type `stats +0x60 == 2` play the hold first, then the whole clip. So the spell is released `A - H` ticks
  before the queue ends.

`CastOrderSpell` 0x54EE10:

- Mana `placement +0x34 -= cost * 25/int` (player units), or the charge of the quick item.
- `CWorldServer::CastSpellMulti` 0x58E850 (spell, caster, caster pos, target, target pos).
- Noise, unless `spellProto +0x10 == 1` (silent).

Range and line of sight: `OrderReachDistance` (spell `+0x34`), `CanCastAt` 0x54C2F0 -> `ComputeCastTarget` 0x54BBC0
(`CAIMap::TraceVisibility`).

Interrupts: a hit reaction does not cancel state 5 (`RestartIdleAnim` only runs in states 2/4). The cast is lost in these
cases:

- The target leaves `+0xE8` (`CancelAction`).
- A move replaces the order (`Update`).
- The unit dies.

Feeblemind (cannot cast) = unit flag 0x10000000 (`CUnitServer::UpdateFeeblemind` 0x553220, was `v49_UpdateFeeblemind`:
buff kind 0x20). Silence is buff 0x10; for the noise radius see spells.md.

`CastFromSlot` 0x54ED60 serves the client messages 0x32/0x33 (use an item in a weapon slot).

Spell damage comes back through `CSpellEffect` -> `TakeHit` with a spell hit record (element weights in [3..5], see
spells.md).

## 8. Client side (`CUnitClientSpecific`, 0xDC bytes)

`CUnit::WriteNetState` 0x52EC70 replicates the unit in sections:

| section | content |
|---|---|
| 4 | the packed stats `+0x330` |
| 5 | the 4 weapon + 7 armor item ids |
| 6 | stance, wanted stance, weapon id |
| 7 | walking / dead / anim loop / pause bits |
| 8 | clip `+0x254`, next `+0x255`, start tick `+0x258`, flags `+0x256` |
| 9 | name |
| 10 | the move request |
| 11 | masks / side / player |
| 12 | threat factors `+0x4C8` |
| 13 | `+0x438` |

The client computes these itself:

- Animation playback: `SetAnimation` 0x5352B0 calls `CAnimationSystem2::SetAnimation / QueueAnimation` for the two clip
  indices, seeking to `time + 1 - startTick`. -2 = the idle set that depends on the weapon (`ApplyWeaponAnimMask`
  0x535480).
- Movement replay (`ReplayMove` 0x535850).
- Sounds: `UpdateAnimSounds` 0x534B60 from the events of the clip; the miss flag picks the miss sound. Footsteps:
  `GetStepSoundName` 0x534590. Voices: the `+0x9C` queue.
- Hit effects: `CUnitClientSpecific::SpawnBlood` 0x5373D0 (was `v48_SpawnBlood`; blood prints by `proto +0x108`),
  `CUnitClientSpecific::DeathEffect` 0x537C00 (was `v47_DeathEffect`). Wound textures: `GetBodyPartDamageLevels` 0x536EA0
  from the packed parts: 0 >= 75 %, 1 >= 33 %, 2 below, 3 dead.
- The HUD numbers: `CUnit +0x17E/+0x180/+0x182` (HP / max / mana shorts), `GetDamage7` 0x54BA30 (the displayed damage),
  the `HitChanceVs` estimate, `GetLevel` 0x539160 from `+0x334`.
- Weapon figure attachment: `CUnitClientSpecific::SetWeaponFigure` 0x535590 (was `v25_SetWeaponFigure`),
  `CUnitClientSpecific::Equip` / `CUnitClientSpecific::Unequip` 0x5381B0/0x5385A0.

Nothing on the client rolls or deals damage.

`CUnit::ReadNetState(mode)` 0x52EF90 (mode 0 full, 1 delta) [V] is the reader of those sections on the client. The order is
0-3 (`CMapObject::ReadNetState`), 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, then 3 again (`specific` vt[13] Show(full)).

- **Section 4**: the six part ratios (`short +0x18 / u16 +0x1A` of each 0x1C packed part) and the HP ratio (`+0x17E /
  +0x180`) are kept before the packed stats are read. Then:
  - In delta mode on a living unit, every part whose ratio moved by more than 0.0001 calls the client
    `CUnitClientSpecific::v46_PlayHitEffect(part, delta, packed +0x107 flags)` (vt[46]; was `PlayAnimation`).
  - Any change calls `ApplyWoundTextures` (vt[31]). In full mode it is always called.
  - An HP ratio that dropped, or flag 0x10 of `packed +0x107`, calls the vt[16] hit effect of the placement with the HP
    lost and the bits 1 / 2 / 4 of +0x107. Bit 4 calls the death effect (vt[47]).
- **Section 5**: `DropAllItems`, then 4 weapon and 7 armor ids. They are applied at the end (vt[32] armor, vt[33] weapons).
- **Section 6**: stance `+0x264`, wanted `+0x268`, weapon id (changed -> vt[25] SetWeaponFigure), `+0x270 = +0x26C`.
- **Section 7 is one byte**: bits 0-2 `animLoop +0x25C`, bits 3-5 `animPaused +0x260` (both are sign-extended 3-bit
  fields), bit 6 `dead +0x274`, bit 7 `walking +0x278`. The last two read back as -1 / 0, not 1 / 0.
- **Section 8**: clip `+0x254`, next `+0x255`, start tick `+0x258` (minus 1 while `animLoop == 1`), flags `+0x256`. Then
  vt[14] SetAnimation(world tick).
- **Section 10**: the move request (pathfinding.md 5.1; `ShiftTimes(-1)` while `animPaused == 1`), speeds, the curve is
  rebuilt, vt[41] replay.
- **Section 11**: `alarmMask`, side (byte), the id of the owner player. -1 = none -> untracked. An id equal to the player
  of the local connection, or any id when the `+0x84` flag of the connection is set -> that player, tracked, hero light
  vt[18].
- **Section 12**: the five detection factors. **Section 13**: the battle button `+0x438`.
- The return value is 1 only when every section of variable size ended exactly where its delta base said (stream check
  `g_0x7A9794` vt[5] == vt[4]).

**Buff visuals**: `CMapObjectClientSpecific::UpdateBuffEffects(silent)` 0x510B80 [V; client only].

1. The buff list of the owner (`+0x198`, 0x14-byte records `{u8 kind, u8 level, ..}`) is reduced to one entry per kind,
   with the highest level, for the kinds 9..0xE, 0x10, 0x13, 0x19, 0x1A, 0x1D..0x22. Other kinds keep every entry.
2. Every effect record (`+0x28`, 0x10 bytes `{kind, level, particle, alive}`) that still matches kind and level survives.
   A matching kind with a new level is rescaled (`level / 16`).
3. A new kind gets:
   - 0xF invisibility -> unit flag 0x10000.
   - 0x19 stun -> flag 0x40000.
   - 0x11 -> one-shot particle 0x2018 at `+level/16`.
   - 0x1D / 0x1E (strengthen / weaken) -> one-shot 0x201B at `+-level/16` (none when `silent`).
   - 0x1C, 0x25, 0x26 -> nothing.
   - The rest: a looping particle attached to the unit (9 0x2017, 0xA 0x2016, 0xB 0x2015, 0xC 0x2044, 0xD 0x2045, 0xE
     0x2046, 0x10 0x204C, 0x13 0x2013, 0x1A 0x201A, 0x1F 0x2048, 0x20 0x2049, 0x21 0x204B, 0x22 0x204A; unknown kinds are
     traced and get 0x2013). It is scaled `level / 16`. When `silent`, it is pre-run 30 steps.
4. Records whose buff vanished:
   - The invisibility / stun flags are cleared once no other record of that kind remains (and the materials are made
     opaque / non-emissive).
   - 0x11 / 0x1D / 0x1E play the reverse one-shot (living units only).
   - The particle is stopped and released.

**Floating damage numbers**: `CFlyingHitPoints::Draw(renderer)` 0x5E18E0 [V; client only, pure display].

- Entries are `{unit id +8, value, flags +0x10, timeGetTime ms +0x14}`. Entries older than **3000 ms** are dropped.
- Nothing is drawn unless the option `g_0x79BE74` is on.
- Each entry of age `t` (0..3000 ms) is drawn when its unit exists with flags 0x20 set, 0x40 clear and 0x400000 set.
- The anchor is the screen box of a head part, found by name prefix (three names are tried; a part with flag 0x40 uses
  its own box), or else the box of the unit. x = its centre. y = half its top plus a value derived from `t` (the number
  rises).
- Flag bit 31: a single 32 x 10 marker quad, and the entry is deleted after that frame.
- Otherwise the value is formatted as text. Each digit is an 8 x 12 quad from a digit texture with 4 columns (u = `(c -
  '0') & 3) x 0.125`, v = `1 - ((c - '0') >> 2) x 0.15625`). There is one 64 x 10 label strip per flag 1, 2 and 8 (three
  different rows of the texture).
- Colour: `0x40FFFF` with flag 8, else `0x40FF40` or `0xFF4040` by a unit field (the owning player). Monsters are
  **green** [V live: a script hit on a boar showed a green "0"]. Player units are **red** [V live: a script hit on the
  hero showed a red "17" with the BACKSTAB label strip]. Alpha comes from the age.
- Boxes off the screen are skipped. "CFlyingHitPoints::Draw. SetTexture failed" is fatal.

`CFakeUnit` (kind 0x39, a `CUnit` with the old animation system at `+0x4E0`) is never created in the shipped game
(world-server.md). Its `LoadModelFromScene` 0x446C10 [V, in short]:

- It opens a 3DS scene (`AfxMessageBox` "Can't open file %s") and converts it.
- It requires exactly one top-level object (`FatalError` "Scene %s have more then one top-level object").
- It derives an `Ini\..` name for files under `scenes\`.
- It resolves the AMF nodes (`FatalError` "Model File Name: %s").
- Welds, normals, indexed components, bounds. It builds the texture sets and materials.
- It adds every figure as a part, binds the old animation system and parks the unit at (0, 0, 2000).
- It shares `CUnit::Read / Write` (5.2).

## 9. Unit event codes

The server sends a unit event code with `SendMsg0B`. On the client, `CBattleHud::OnUnitEvent` 0x6366F0 ->
`CUnit::PlayAck` 0x6D8430 (was `CAcksDb::PlayUnitHitSound`) plays the acks.db sound list of the code. `CAcksDb::Load`
0x6D7620 builds the map from code to list. The list names are the acks.db folders (parsed from
Universal-Mod/res/database.res) [V].

| code | list / meaning |
|---|---|
| 0 | Selected |
| 1 | Move |
| 2 | Attack |
| 3 | Cast |
| 4 | Loot |
| 5 | UseObj |
| 6 | Steal |
| 7 | Follow |
| 8 | UsePot |
| 9 | ChPos (stance ok) |
| 0xA | BigAtt |
| 0xB | NoWayAtt (cannot attack) |
| 0xC | field 33 "Unknown" (no sounds in acks.db; sent for melee on a target >= 1.5 m up) |
| 0xD | CntChPos |
| 0xE | NoPath |
| 0xF | CantCast |
| 0x10 | CantTele |
| 0x11 | SciFail |
| 0x12 | NoTarget |
| 0x13 | ComplSp (spell too complex) |
| 0x14 | Overload |
| 0x15 | Injured (cannot run) |
| 0x16..0x1B | no sound (0x1B cannot sit) |
| 0x1C | DecToAtt |
| 0x1D | OutStam (out of stamina, `TickMovement`) |
| 0x1E | ArmCrip |
| 0x1F | LegCrip |
| 0x20 | AttInDef (`AiLogicPlayer`: has a leader while the battle button is off) |
| 0x21 | WaitFoll |
| 0x22 | StealEmp |
| 0x23 | ArmorCri (+ weapons\crash.wav) |
| 0x24 | WeapCrip (+ crash.wav) |
| 0x25 / 0x26 | only weapons\timecrash.wav (wear low) |
| 0x27 | ShopYes |
| 0x28 | ShopNo |
| 0x29 | Bored (idle) |
| 0xFF | respawn |

More rules:

- Heroes below some unit counter play 0x27 for the codes 0..10 and 0x28 for 0xB..0x13 / 0x1D (the generic yes / no).
- The Answers map also keys 0x2A -> Scenario. But `PlayAck` sends 0x2A..0x2D to the Cryes block and 0x2E..0x32 to the
  Others block (`AiAcknowledge` broadcasts). `OnUnitEvent` handles 0x2A / 0x2B itself (the "say" line from the Scenario
  record).
- 0x30 also greys the portrait (killed). 0xB..0x15 shake it.

## 10. Function index

Short names are the last part of the `functions.tsv` name. Where an older name differs, it is in parentheses.

- **Tick**: Update 0x552300, Think 0x54B390, TickState 0x5499F0, TickAnimation 0x546F30, SetState 0x547090,
  AdvanceAnimQueue 0x546B40, SetAnimQueue 0x546C40, PlayCurrentAnim 0x546C10, RestartIdleAnim 0x547100,
  CurrentAnimIsHitReaction 0x546EE0, PlayOneShotAnim 0x548DE0, PlayLoopAnim 0x548FA0, UpdatePerceptionFactors 0x5536B0
  (was UpdateSpeedFactors), ComputeMoveClasses 0x552FB0, TickPassiveSpells 0x552B90, PropagateAlarm 0x552E00,
  DeclareEnemies 0x552D00.
- **Orders**: DispatchQueuedOrder 0x54A900, ActivateQueuedOrder 0x54A6E0, ValidateQueuedOrder 0x54E600, QueueOrderAttack
  0x554B30, QueueCastAt 0x554D00, QueueCastOn 0x554F50, QueueOrderInteract / QueueOrderInteract2 / QueueOrderUseOn /
  QueueOrderTalk 0x5553B0/0x555480/0x555570/0x555630 (was QueueOrderInteract*), QueueScriptOrder 0x555700, QueueOrderSit
  0x555200, QueueOrderUseQuickItem 0x5557E0, ClearQueuedOrder 0x555180, Stop 0x555840, ResetOrdersAndStance 0x554450,
  ForgetObject 0x552670, Order_Clear/Init/Assign 0x545F40/0x545F70/0x54B320, RequestStance 0x555270, SetWantedStance
  0x546830, RequestWeapon 0x5552E0, SelectWeapon 0x553610, UpdateStanceFlags 0x54A620, ApplyPendingStance 0x54A150,
  UpdateStance 0x548520, StanceAllowedHere 0x54A5A0.
- **Player side**: CPlayerServer::OnMsg31_Attack 0x670190 (was OnAttackOrder) -> AiLogicPlayer::AttackTarget 0x5D3C30
  (was OrderOnTarget), CPlayerServer::OnMsg32_CastAt / OnMsg33_CastOn 0x6708D0/0x670820 (was OnMsg_CastAt/On),
  OnMsg35_SetStance 0x6709D0 (was OnMsg_AttackMode), OnMsg34_SelectWeapon 0x670960 (was OnMsg_UnitByte),
  OnMsg3A_MoveFormation 0x66FBD0 (was OnMsg_MoveTo).
- **Combat**: TickCombatOrder 0x54DD70, ExecuteCombatOrder 0x54D960, PlanActionApproach 0x54CA40, ApproachTarget 0x54D140,
  OrderReachDistance 0x54C070, CanReachTarget 0x54C800, CanReachOrderTarget 0x54C8B0, IsOrderTargetReachable 0x54C6B0,
  CanCastAt 0x54C2F0, StartAction 0x5494D0, TickAction 0x549160, CancelAction 0x549690, CompleteOrder 0x549EC0,
  TargetInRange 0x549D40, AttackAnimDuration 0x54B9C0, ChooseAttackAnim 0x54F970, BuildActionAnimQueue 0x550100,
  BuildSpellAnimQueue 0x550620, BuildHitDeathAnimQueue 0x550A80, HitDirectionFlag 0x5518F0, BuildHitRecordFor 0x54F580,
  BuildHitRecord 0x54F630, Hit_Init 0x522B40, GetAttackParams 0x555A00 / 0x538960, ComputeHitChance 0x555BD0,
  ResolveHitChance 0x553DF0, HitChanceVs 0x530CD0, EstimateHitChanceVs 0x530BF0, IsBehindTarget 0x530A60, FireAttack
  0x54F450, TakeHit 0x553F40, OnDamaged 0x553AC0, Heal 0x5543B0, OnProvoked 0x551AE0, WitnessMurder 0x5538D0,
  TriggerWeaponSpell 0x54F850, TriggerArmorSpells 0x54F8E0, CastOrderSpell 0x54EE10, CanAffordSpell 0x54BF80,
  CanCastSpell 0x54B950, ExecuteInteraction 0x54F000, arrow Update 0x67BE20, GiveExperience 0x5911C0,
  PlayerRelations::DeclareHostile 0x455680 (was AggroTable_Add).
- **Stats**: Unit_InitStatsFromProto 0x5136D0, UnitStats_Init 0x5233E0, Recompute2 0x524560, Recompute 0x524CD0,
  RefreshMaxHP 0x5243D0, RefreshPlacementMaxima 0x5288B0, MaxHP 0x523E80, MaxMana 0x523F50, CarryWeight 0x524280,
  MoveSpeed 0x524320, LegFactor 0x524060, ArmFactor 0x524110, EffectLevel 0x5241C0, Placement_Regenerate 0x523740,
  SpendEffectBudget 0x525800, UnitStats_Heal 0x525900, ApplyHit 0x5254B0, ApplyDamage 0x525070, ApplyBodyPartPenalties
  0x5259B0, PickHitLocation 0x525B20, Unit_DamageArmorSlots 0x525720, Placement_Damage 0x5253E0, Placement_ApplyHit
  0x524FE0, ScaleParts 0x525A00, RescaleParts 0x525A70, HealAllParts 0x523C80, AddArmorModifiers 0x5230C0,
  RebuildFromArmor 0x523300, ComputeEffective7 0x523020, ComputeAttack 0x553450, PackToRecord 0x522CE0, PackPart
  0x522BC0, WeaponSkill 0x526C70, SkillValue 0x527050, AttrSkill 0x525E10, AttrSkillWithWeapons 0x525E90, MagicSkill
  0x527EB0, PerkBonus 0x5282D0, LearnPerk 0x526450, RaiseSkill 0x528AB0, Perk_ComputeCost 0x528050, GetLevel 0x556760,
  ManaCostFactor 0x523CD0, ApplyRangeBuffs 0x523D30, AddExperience 0x523920.
- **CUnit**: GetSpeeds 0x52F920, UpdateMoveParams 0x530570, UpdatePackedStats 0x532A20, SetAnim 0x52EA90, AnimDurationFor
  0x5327D0, FindAnimRecord 0x5301B0, SpellUsability 0x52F820, QuickItemUsability 0x52F8B0, EquipArmor 0x530730,
  DropBrokenItems 0x532AC0, GetCarriedWeight 0x5307B0, WriteNetState 0x52EC70, ReadNetState 0x52EF90, Read / Write
  0x531A80 / 0x5321C0 (save), Hero_InitStatsFromProto 0x513DA0.
- **Client**: Update 0x5341A0, SetAnimation 0x5352B0, ApplyWeaponAnimMask 0x535480, v46_PlayHitEffect 0x537500 (was
  PlayAnimation), UpdateAnimSounds 0x534B60, GetBodyPartDamageLevels 0x536EA0, SpawnBlood 0x5373D0 (was v48_SpawnBlood),
  DeathEffect 0x537C00 (was v47_DeathEffect), ApplyWoundTextures 0x537360 (was v31_ApplyWoundTextures),
  UpdateArrowVisibility 0x538C20, GetLevel 0x539160, ReplayMove 0x535850, UpdateBuffEffects 0x510B80,
  CFlyingHitPoints::Draw 0x5E18E0.

## 11. What is not known

- The entries marked "?" in the `UnitStats` table (section 5): the third attribute skill of `+0x6C8[3]`, three of the skill
  bytes of `+0x6CB[8]`, and the perception pair "hearing?" of `+0xB0..`.
- The save record (section 5.2) lists `+0x178`, `+0x188` and `+0x97C` without a meaning.
- The "unit counter" below which heroes play the generic yes / no acks (section 9).

## 12. Corrections to earlier notes

This page was first written on 2026-10-27 from the typed Ghidra decompiles. Later work rounds re-read parts of it. When
each part was checked:

| part | checked |
|---|---|
| The unknowns of the first version: `UnitStats +0x48`, the write-only fields, the max HP floor, the pow, `GodMode`, the unit event codes, `UnitStats_GainExperience`, the second armor set, order kind 10 | T3 pass 2026-11-02 (log in [evidence/t3-settled.tsv](evidence/t3-settled.tsv)) |
| The stats constants (section 1), `DispatchQueuedOrder` and `ValidateQueuedOrder` (3.1), step 0 of `ExecuteCombatOrder` (3.2), `PlanActionApproach` (3.3), `ChooseAttackAnim` and `BuildActionAnimQueue` (4.5), the unit save record (5.2) | deep read 2026-11-03 |
| `ApplyPendingStance` (2.2), `ExecuteInteraction` (3.3), the details of `TakeHit` (4.4), `Unit_InitStatsFromProto` (5), the `CUnit` save part (5.2), `BuildSpellAnimQueue` (7), `ReadNetState`, `UpdateBuffEffects`, `CFlyingHitPoints::Draw` and `CFakeUnit` `LoadModelFromScene` (8) | deep read 2026-11-06 (log [evidence/t5/t5-read-ai-combat.tsv](evidence/t5/t5-read-ai-combat.tsv)) |
| The readers of `UnitStats +0x8C` and `CItemWeapon +0x4C` | whole-exe disassembly index 2026-11-06 |
| Online kill experience (4.4) | live 2026-10-19 (hosted session + um-bot) |
| The floating number colours (8) | live: green 2026-11-06, red 2026-11-07 |
| The magic school skills of monsters (5) | live 2026-11-07 |

The corrections:

1. `docs/game-exe/flows.md` "Server unit tick": Think and TickState run for the states {0,1,2,6}, not "0..2 / 8". The old
   names map like this: `CUnitServer::CancelAction` 0x549690 is `CancelAction` (aborts the current attack or cast; was
   FinishDying). `CUnitServer::PlayOneShotAnim` 0x548DE0 is `PlayOneShotAnim`. `StartCasting` is `PlayLoopAnim`.
   `TickAttackAnim` is `TickAction`. `StartAttackAnim2` is `StartAction`. `CUnitServer::OnDamaged` 0x553AC0 is `OnDamaged`
   (it runs on every hit that does damage).
2. `structs.tsv` `CUnitServer +0x164`: "3 attacking 4 casting 5 strike" -> 3 one-shot animation, 4 looping animation, 5
   action wind-up.
3. `structs.tsv`:
   - `UnitStats +0x700 hpFraction` -> experience accumulator.
   - `+0x2C moveSpeedBase` / `+0x30 actionPoints` -> action speed base / action speed (the divisor of the attack period).
   - `+0x58/+0x5C crippleRatio` -> leg / arm factor.
   - `+0x2F0 scale` -> torso HP fraction.
   - `CUnit +0x34F` / `CUnitServer +0x28C bodyClass` -> natural attack kind.
   - `CItemWeapon +0x4C..+0x58 range*` -> +0x50 damage min, +0x54 damage spread, +0x58 attack range.
4. `docs/game-memory.md` "Stance, weapons and orders":
   - `+0x1A4 = 1000000.0 while attacking` is the pos z of the order = max path length (pathfinding.md already says so).
   - Order type 5 is "cast on a unit" (4 = cast at a point). 0 is "stand" (every finished order queues it).
   - "sub_54A900 moves the pending order" is right.
   - `UnitStats_AccumulateHP` (0x523920) in `flows.md` / functions.tsv accumulates experience, not HP. `functions.tsv` now
     names it `UnitStats_AddExperience`.
5. `docs/game-memory.md` "Code writing HP": sub_525070 applies damage to a body part. The unit HP written by sub_524560 /
   sub_5243D0 / sub_523740 is always the derived `maxHP - part penalties`. So writing the HP directly is undone at the next
   recompute (edit the parts instead).
6. `CUnitServer::SetAttackMode` (0x555270 / 0x546830; `functions.tsv` now `RequestStance` / `SetWantedStance`) set the
   *stance* (`CUnit +0x268`), not an attack mode. The combat mode is the byte pair `+0x16C/+0x174`.
7. `AttackParams_NaturalSkills` 0x52E0D0 writes the natural attack and defence skills into the attack-params array, not
   unit ids.
8. This page, 3.3: the spell action duration "D = `round(castActions x 15 / actionSpeed)`" -> D is what
   `BuildSpellAnimQueue` returns for that cast time: the clip length when the clip is longer, else the time to the action
   frame of the clip plus the padding (section 7).
9. This page 3.1 and `functions.tsv` (`ExecuteInteraction`: "talk (0x18A95): world dialog start", params "0 use, 1/2
   science / stealing") -> 0x18A95 loots and **removes** the body, 0 = use an item with the science skill, 1 = steal, 2 =
   tame, and the tame branch is unreachable (3.3).
10. This page 2.2: "`ApplyPendingStance` returns 1 while the transition runs" -> it returns 1 for every applied change.
    Attack orders change stance without the transition clip. (The old text also said: wanted != current -> the stance is
    tested, walking units stop, the transition clip plays in state 3 and the order is pushed back to the queue.)
11. This page 4.4: the death kind "natural kind of a unit" -> only humanoid attackers (kind 0x32) give their weapon /
    natural kind. Monsters and objects give `+0x18 + 0x10`. An older line said "7 = no attacker / effect, else the weapon
    kind, natural kind of a unit, `typeId + 0x10` of an object". Kill experience online goes to the first hero of every
    player (`Lobby_IsAlive`), not to the player of the killer.
12. `functions.tsv`: `CFakeUnit::Read` 0x531A80 / `CFakeUnit::Write` 0x5321C0 are `CUnit::Read / Write` (slots 9 / 10 of
    both vtables).
13. `structs.tsv` `UnitStats +0x4C` "cos 45" (functions.tsv purpose of 0x5136D0) -> `cos 90 deg` = 0.
14. This page 3.1: the attack entry point said "melee on a unit of size >= 1.5". It is the flying height (`UnitProto +0x24`
    altitude + local z), not the size (3.2).
15. This page 3.3: `+0xDC` is the tick the action starts, not the strike.
16. This page 5: the max HP "cap" is a floor, `max(1.0, x)`. The "fraction" reading was wrong.
17. 0x6E81A0 in `MaxHP` / `MaxMana` is `_CIpow` (`CRT__CIpow` in `functions.tsv`), not atan2. So the formula is
    `1.1^(log(exp/50)/log(1.61))`.
18. 0x5239B0 is `UnitStats_GainExperience` (was `TickExperienceAndMaxima`). Its float is the experience share, not dt.
19. Function names on this page that `functions.tsv` now names differently (the old name in parentheses in the text):
    `CUnitServer::UpdatePerceptionFactors` 0x5536B0 (UpdateSpeedFactors), `Brain::OnAttackedBy` 0x5D7E90
    (UnitAI_OnAttackedBy), `PlayerRelations::DeclareHostile` 0x455680 (AggroTable_Add), `CSpellEffect::Start` 0x67F870
    (CSpellEffect), `CUnitServer::UpdateFeeblemind` 0x553220 (v49_UpdateFeeblemind), the client methods 0x5373D0,
    0x537C00, 0x535590, 0x537360 (without the vNN_ prefix) and 0x537500 `v46_PlayHitEffect` (PlayAnimation), and the
    player message handlers in section 10.
