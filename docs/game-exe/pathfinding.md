# Movement and pathfinding in game.exe (CAIMap, path finders, CMover, MoveCurve)

This page describes how units find paths and move in game.exe. It covers the AI grids of the server (`CAIMap`), the two
path finders (tile level and nav level), the movement state (`MoveRequest`, `CMover`, `MoveCurve`), the per-tick movement
of the server and what the client receives. It was written from the typed Ghidra decompiles of the Russian
`EIStarter OBT-1/Engine/game.exe`. These address ranges were read:

- 0x5AD000-0x5C8000: the pathfinding module.
- The callers in CUnit 0x52E000, CUnitServer 0x545000, the AI 0x5C8000-0x5D8000 and the net handlers 0x66xxxx.

Pages next to this one:

- `docs/pathfinding.md` is an older overview. This page goes deeper and corrects it in four places (see "Corrections to
  earlier notes" at the end).
- The navmesh that is *stored* in a zone's `.mob` is described in `docs/file-formats/aigraph.md`.
- How the navmesh is *generated* is in [notes/navmesh-generation.md](notes/navmesh-generation.md). This page checked it
  again where the two overlap.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual
addresses (VAs) in game.exe. Offsets are in bytes. Two terms are used on the whole page:

- "tile" is one 0.5 m cell of the AI grid.
- "nav cell" is 8 x 8 tiles = 4 m.

## Summary: how to re-implement it

1. **Grids.** They exist on the server only. `CAIMap` is embedded in `CWorldServer` at +0x170 (global 0x7B00D0). Each
   0.5 m tile has:
   - a 9-byte terrain cell `{u32 passability (8 nibbles, one per unit class), u16 height, u16 water-depth/flags, u8
     "standing-unit" level}`;
   - a u32 flags cell (material and object volumes);
   - a u8 "moving-unit" level;
   - a scratch u8.

   Passability comes from height steps, slope, water depth, material cost and object volumes. It is then *eroded* by the
   class's footprint (1 / 2 / 3 tiles) (0x5B8FA0). Objects and spells change it at run time through a dirty rectangle.
2. **Units are stamped, not looked up.** Every unit writes a 16 x 16 byte "distance-to-edge" stamp of its radius into one
   of two byte grids: standing units into the terrain cell's byte +8, walking units into the obstacle grid. The stamp
   value is `level = (r + 2 - d/2) * 16`. A unit of radius r fits where the level is <= `(2 - r) * 16`. That is the whole
   unit-vs-unit collision.
3. **The search is Dijkstra without a heuristic, at two levels.**
   - Tile level: an 8-neighbour Dijkstra in a **32 x 32 window** (34 x 34 nodes with a closed border). The step cost is
     `((slope(dh) * cost[nibble]) >> 10) * (1024 | 1448) >> 10`. Short trips (< 25 tiles) search from both ends.
   - Nav level (the AIGRAPH from the `.mob`): a Dijkstra from both ends over 4 m cells, with 8 layers (classes) and 8
     stored neighbour costs.
   - A long path: nav path -> each nav cell's representative tile becomes a waypoint -> a sliding 32 x 32 window runs from
     waypoint to waypoint. The back-links are written into a global direction grid, and the cell list is read back from it.
4. **The result is a list of tile cells.** It is delivered in chunks of at most 32 (`MoveRequest` kind 2, replicated).
   Each cell carries a speed factor (512 = 1.0, from the material nibble and the slope). The cell list is not smoothed,
   except by a turn-penalised re-plan of the first cells (0x5C46C0).
5. **Movement is a pure function of time.** The cell list becomes runs -> segments (position, unit direction, speed, cell)
   -> one Hermite cubic per segment, with the distance as the parameter (0x5C67D0, 0x5C6FC0). The position at world tick t
   is `Evaluate(t - startTick)`. The server does not integrate. Each tick it evaluates the curve, tests the segment's cell
   against the stamps and moves the unit. Clients receive only the `MoveRequest` (start position, heading, start tick,
   cells and speed factors) and rebuild the same curve.
6. **Blocked?** The level at which the blocker was found decides:
   - a standing blocker (terrain level) -> re-path, with the walking neighbours stamped as static;
   - a walking blocker (obstacle level) -> wait. If we are faster -> re-path.

   Deadlocks in follow chains are broken explicitly.

## 1. Conventions

| Thing | Value |
|---|---|
| world position | floats `CUnit +0x1C/+0x20/+0x24` = x, y, z in metres |
| tile index | `round(pos * 2 - 0.5)` in x and y [V] (`CAIMap::IsUnitCellPassable` 0x5BA6E0 and others). Tile (i, j) covers metres [i/2, i/2 + 0.5) |
| path / mover coordinates | metres * 2 (floats, "tile units"). Cell centre = (i + 0.5, j + 0.5). The conversion back is `* 0.5` (TickMovement) [V] |
| map size | `width = sectors * 64`, `height likewise`, at `CAIMap +0x26A0 / +0x26A4`. A map sector = 32 m = 64 tiles. The **collision-map** sectors are smaller: `Resize(w >> 5, h >> 5)`, 32 tiles = 16 m [V] |
| world tick | `CWorldServer +0x64` (`DAT_007AFFC4`), 55 ms at normal speed (docs/game-memory.md). All movement times are ticks (ints, evaluated as floats) |
| direction codes | 1 N (y-1), 2 NW, 3 W, 4 SW, 5 S (y+1), 6 SE, 7 E, 8 NE (x+1,y-1) [V] (`Cell_Neighbour` 0x5C5CC0, `PathFinder::ExtractPath`, table 0x791988). The code stored in a node is the way **back** to its parent. In an AIGRAPH file the same eight directions are 0..7 (code - 1) |
| facing | `heading = atan2(dir.y, dir.x)` of the facing vector. The game takes `dir = -QuatForwardAxis(CUnit +0x34)` [V] |
| unit class | `CUnit +0x324` (0..7): which nibble of the passability dword and which AIGRAPH layer the unit uses |
| radius | `CUnit +0x32C` (collision radius). `+0x328` = radius + 0.05 |

## 2. The call chain, from a click to the curve

The names below are the `functions.tsv` names. Older names used by earlier versions of this page are listed in
"Corrections to earlier notes".

```
client UI click                                   (client sends the "move to" message: the unit ids, the target point, a flag)
 CPlayerServer::OnMsg3A_MoveFormation 0x66FBD0    reads ids, target, flag; Formation_ComputeOffsets 0x66FD70
  (CPlayerServer::OnMsg30_Move 0x66FFF0 -> AiLogicPlayer::MoveToNow 0x5D39E0   the same for the other message;
   Brain::OrderMoveTo 0x5D7AE0 (script) calls QueueOrderMoveTo directly)
  AiLogicPlayer::MoveTo 0x5D3AE0   (per unit)     target += offset if Brain::CanWalkBetween 0x5D37E0 says the offset point is reachable
   a follower of this unit is farther than FollowMaxDist*2+1 = 9 m (Brain::AreFollowersClose 0x5D4860) and the player is not in mode 2
                      -> CUnitServer::MoveToWithParty 0x554830  (only a reachability check and a report; the destination is parked in the
                         brain, state 2, and AiLogicPlayer::Update 0x5D4A90 queues the real order once the followers are within
                         FollowMaxDist*1.4+1 = 6.6 m)
   else               -> CUnitServer::QueueOrderMoveTo 0x554740   queuedOrder (+0x1B4) = kind 1, pos, z = max path length (1e6 !)
 CUnitServer::Think / TickState -> DispatchQueuedOrder 0x54A900, case 1:
   stands up if sitting; arrival pre-test |unit - orderPos|^2 < 0.02 -> order done;
   CollectPartyFollowers 0x5468D0; CUnit+0x43C = IsCellWater(unit); CUnitServer::BeginMoveTo 0x548700
    CMover::Reset; CAIMap::FindPath 0x5BB350  (unit, goal, &moveState = CUnitServer +0x3C, maxLen, 0)   <- THE PATH
     FindFreeCellNear 0x5BAC10 -> short: PathFinder x2 + MeetLocalSearches 0x5B9690 | long: FindLongPath 0x5B9C90
     SmoothPathStart 0x5C46C0 (corridor re-plan) -> DeliverPathChunk 0x5BB190 (first <= 32 cells -> MoveRequest kind 2)
    CUnit::RebuildMoveCurve 0x52E9D0 -> MoveCurve::Build 0x5C67D0 (MoveCurve at CUnit +0x27C), MarkNetDirty(10) = replicate
    state = 0 (walking), move anim set
 every tick: CUnitServer::TickState 0x5499F0 -> TickMovement 0x547890
    MoveCurve::Predict 0x5C7430 -> MoveCurve::EvalPath 0x5C6FC0 -> position, direction, speed, cell
    CanUnitMoveTo / FindOverlappingUnit / CollisionMap::MoveUnit / SetYawFromDir
    path end -> ContinueMove 0x5BB900 -> DeliverPathChunk (next chunk) -> RebuildMoveCurve ... or arrival: Reset + SetRect(stand), state 6
```

Walk, run, sneak and crawl are **not** part of the order [V]:

- The speed comes from the unit's *stance* (CUnit +0x264: 0 crawl, 1 sneak, 2 walk, 3 run, 4 sit). Separate stance
  messages set it. `CUnit::GetSpeeds` 0x52F920 reads the stance's speed byte.
- `UpdateStance` 0x548520 (when it applies a stance or sneak change) and `CUnitServer::RecomputeStats` 0x553500 (when the
  stats change) set `CUnitServer +0x146`.
- `TickState` (state 0) then calls `BeginMoveTo` again with the stored goal (`+0x9C`) and the max length (`+0xA4`).
- So **a stance or speed change re-plans the whole path**, because the class, the speed and the cost tables change.

The `z` of the order position is **not a height** [V]:

- `QueueOrderMoveTo(pos, flag, run, z)` stores `z` at `queuedOrder +0x14`.
- `DispatchQueuedOrder` passes `orderPos[2]` as the second argument of `BeginMoveTo(goal, speed)`. That parameter is the
  `maxLength` of `CAIMap::FindPath`.
- All order callers use 1e6. `Brain::CanWalkBetween` uses 2 x distance. `FindRandomReachableSpot` uses 3 x distance + 10.
- It is stored in the mover at +0x68 (CUnitServer +0xA4).
- docs/game-memory.md calls it "z = 1000000 = ground".

Order kinds that move (CUnitServer +0x190, queued +0x1B4):

- 1: walk to a point.
- **2: turn in place to face a direction.** `CUnitServer::QueueOrderDirectMove` 0x5546B0 stores the direction vector as
  pos and the turn speed at `+0x1D0`. `DispatchQueuedOrder` case 2 calls `CMover::ResetAndTurnTo` (old name `CMover::ResetWithTarget`) = request kind 1.
- 3..6: attack, cast, interact -> `ExecuteCombatOrder`, `ApproachTarget` 0x54D140 (chase, see 5.5).
- 7 / 8 / 10 / 11: animations, consumables, sit.

## 3. CAIMap: the data

`CAIMap` (ctor 0x5B3C30, dtor 0x5B5E10) is a member of the server world (`CWorldServer +0x170`). Only the server has
grids, and **a client does no pathfinding**. The client code only evaluates `MoveCurve`s. [V] The proof:

- `CAIMap::Ctor` is called only by `CWorldServer::ctor`.
- `CAIMap::Load` 0x5B43C0 has exactly one caller, `CWorldServer::NewZone` 0x595C70.
- Every caller of `CAIMap::FindPath` is server code.

Pointers like `terrainGridRows` are row tables (`rows[y] -> first cell of row y`). Each grid object is
`{+0 data, +4 rows, +8 width, +0xC height}`.

| Grid | Where | Cell | Written by | Read by |
|---|---|---|---|---|
| **terrain** | obj +0x2698, rows +0x269C | 9 bytes (below) | `Load` (height, water, material), `UpdatePassability` 0x5B8FA0 (nibbles), `SetBridgeCells` (height, bit 6), `TerrainStampApplier::Set` / `::Max` 0x5B39D0/0x5B3A70 (byte +8) | everything: `PathFinder::StepCost` 0x5C1D50, `CanUnitStandAt` 0x5B80F0, `RatePathCellSpeeds`, `IsCellWater` and more |
| **flags** | obj +0x26A8, rows +0x26AC | u32: bits 0-4 material index; bits 5-6 object flag; bit 7 (0x80) "chain in the sector"; bit 8 (0x100) empty; inline volume: bits 9-11 type, 12-21 zmax, 22-31 zmin; chained: bits 9-28 entry index | `Load` (material, 0x100 init), `AddCellObject` 0x5B61B0 / `RemoveCellObject` 0x5B6380 | `GetCellStepCost` 0x5B8BA0, `GetMaterialAt`, `HasObjectType3At` 0x5BBD10 |
| **occupancy / scratch** | obj +0x26B8, rows +0x26BC | u8 | `UpdatePassability` (per-class cost nibble before erosion), `PathFinder::WriteOccupancy` 0x5C2A30 (direction codes 1..8 during a long search), `FindFreeCellNear` (reachability marks 1/2) | `ExtractOccupancyPath` 0x5B9A20, `ClearPassabilityClass` 0x5B89F0 (skips cells != 0) |
| **obstacle (walking units)** | obj +0x1F4, rows +0x1F8 | u8 level | `ObstacleStampApplier::Set` / `::Max` 0x5B3B20/0x5B3B90 (StampMap at +0x12A4) | `CanUnitStandAt`/`CanUnitMoveTo` (level 2), `CAIMap::PromoteWalkersToStanding` 0x5B7EF0 |
| **cell-object records** | +0x14C (floors/obstacles) and +0x1A0 (bridges); 24-byte records, 16 hash heads at +0x15C / +0x1B0 | `{x, y, zmin, zmax, type u8 @+0x10, flag u8 @+0x11, border u8 @+0x12, next @+0x14}` | `StampObject` 0x5B6A80, `CSpellEffect::UpdateVolumes` 0x67EFC0 (through `CellObjectRecords::CollectCircle` 0x5B2760 / `CellObjectRecords::CollectHalfCircle` 0x5B2A00, type 3) | `AddCellObjects` 0x5B65B0, `SetBridgeCells` 0x5B6740 |
| **sector entry chains** | `CollisionMap +0x14` sectors (below) at CAIMap +0x138, 0x54 bytes each | entries of 8 bytes `{u16 zmax, u16 zmin, u8 type, u8 flag, i16 next}` in the sector's CArray (+0x44), free chain +0x3C | `NavSector::AllocObjectEntry` 0x5BFE70 / `UnlinkObjectEntry` 0x5BFFD0 | `GetCellStepCost` |
| **bridge hash** | +0x10C (ScriptRefCacheHash, buckets) | key `x << 16 | y` -> saved original `{height, flags}` of a cell turned into a bridge | `SetBridgeCells`, `CAIMap::RestoreBridgeCell` 0x5B30B0 | `GetWalkHeightAt` 0x5BBA10, `CAIMap::BridgeHashFind` 0x5B3160 |
| **NavGrid (AIGRAPH)** | +0x22F8, size 0x29C | see section 4.2 | `NavGrid_Read` 0x5B1180 from the `.mob` (and `NavGrid_Build` 0x5AFC70 on dynamic changes) | `NavGrid::FindPath` 0x5B0D90, `DominantRegion`, `IsCellInRegion` |
| **StimulusMap** | +0x26C8 | | hearing / vision (module 0x5C8000) | not movement |

### 3.0 `CAIMap::Load(name)` 0x5B43C0: how the grids are filled [V]

The AI reads the renderer's terrain files again on its own. These are the `.mp` header and one `.sec` file per sector
inside the zone's `.mpr` (byte layout in terrain-lighting.md 2.1 / 2.2). The steps:

1. **`.mp` header.**
   - It checks the magic `0xCE4AF672` and the size `0x26 + 4 x (11 x materials + tileTypes + animated)`. Errors: "Unable
     to open file", "Wrong file format" -> `FatalError`.
   - `heightScale (+0x120) = 511 / maxHeight`.
   - The water materials (11 dwords each) and the `tileId -> tile type` table are kept for step 4.
2. **Slope tables.** 0x3FF entries each, index `dh + 511`, dh in height steps.
   - `a = atan(|dh / heightScale| / 0.5 m)` in degrees, `s = (1 + sin^2 a)`.
   - Walkers: `dh >= 0` -> `round(s^2 x 1024)`, `dh < 0` -> `round(1024 / s)`, -1 above 40 deg.
   - Class 0: 0x400, -1 above 60 deg.
3. **Materials.** `aiinfo.res` (work dir) -> `tileDesc.reg`.
   - 16 records of 0x118 bytes. Defaults: name "", Speed -1, CostMul 1, the three step floats 1.0.
   - Every section is a material. Its **index is the section name read as a number**.
   - Keys: a name string -> +0, `CostMul` (int, default -1) +0x104, `Speed` (int, -1) +0x100, `StepLook` / `StepSmell` /
     `StepSound` (ints / 100, default 100) +0x108 / +0x10C / +0x110.
   - Errors: "Can't open aiReg", "Can't open file tileDesc.reg", "Unable to read file aiinfo.res".
4. **Per sector** `"%s%03i%03i.sec"`.
   - It checks the magic `0xCF4BF774` and the size 0x240D, or 0x4815 with a water layer, + 0x200 when `flags & 3`.
     Errors: "Unable to locate resource", "Wrong format resource".
   - Each 1 m vertex cell gives 2 x 2 tiles.
   - **Height** of a tile = `0.5 x its nearest corner + 0.25 x the two corners adjacent to that corner`. The far corner
     does not count. Vertex `z = u16 x maxHeight / 65535`. Stored as `round(h x heightScale)`.
   - **Water depth** (water layer only) = the same blend of the water vertices minus the tile's ground height,
     `round(x heightScale)`, clamped 0..0x3F, into bits 0-5.
   - **Material** (flags bits 0-4, per 2 m texture tile = 4 x 4 AI tiles) = the tile type of `tileId & 0x3FFF`. It is 15
     when `tileId >= textureCount x 64`.
   - **Water bit** 0x80 is set when the tile's water material is set (not 0xFFFF), its type (dword 0) is **2 or 3**, and
     the depth is non-zero. Otherwise it is cleared. Such tiles then take the material of the **water layer's** tile word
     instead of the ground's.
5. **Finish.**
   - `loaded = 1`, `navGridOn = 0`, `PackMaterialCosts`, `InitCostTables`.
   - The obstacle grid (w x h bytes) is zeroed.
   - `PathFinder::Init` forward (0) and backward (1), `NavGrid::Init`, `StimulusMap::Load(w / 2, h / 2 metres)`,
     `CollisionMap::Resize(w, h)`.
   - Then `UpdatePassability` over the whole map (or the dirty rectangle while batching).
   - It returns 1. It returns 0 when the resource does not open. The `FatalError` paths return its value.

### 3.1 The terrain cell (9 bytes) [V]

| byte | meaning |
|---|---|
| +0 u32 | 8 nibbles. Nibble k (bits 4k..4k+3) = passability of unit class k: **0 blocked, 1..15 usable** (15 best). 7..15 are "walkable" (cost factor < 12000). 1..6 are swamp-like (factor 12000..36000). `IsUnitPositionWalkable` 0x5BA5A0 accepts only a step cost 1..11999 |
| +4 u16 | ground height in steps of `maxZ/511`. `CAIMap +0x120 = 511/maxZ` is the scale. `GetTerrainHeight` 0x5B77F0 divides by it. Bridge cells hold the bridge top (`SetBridgeCells`) |
| +6 u16 | bits 0-5 water depth (0x3F = very deep). **Bit 6 (0x40): the cell is a bridge / platform** (the original data is saved in the bridge hash). Bit 7 (0x80): water. The high byte (+7) is unused [V]: `TerrainGrid_Alloc` 0x5BD030 masks the word with 0xFF00 on fresh `operator new` memory (so it stays uninitialised). Every writer keeps it (`& 0xFFC0` in 0x5B30B0, `& 0xFF40` / `& 0xFF3F` in 0x5B6740). No 16-bit read of the cell tests bits 8-15 (all readers mask 0x3F / 0x40 / 0x80) |
| +8 u8 | **standing-unit level** (see 3.3). 0 on a freshly loaded map |

The border is closed. `UpdatePassability` forces the 3 outermost rows and columns to nibble 0, so units cannot leave the
map. The 34 x 34 window of `PathFinder::Init` is closed on its edge.

### 3.2 How the nibbles are computed (`UpdatePassability` 0x5B8FA0, `GetCellStepCost` 0x5B8BA0, `MarkSteepCells` 0x5B8710) [V]

It is called for a rectangle (+3 margin) after the load and after every object change. The scratch step costs are
computed over the rectangle + 3 (clamped to the map). The nibbles are written and eroded only inside the rectangle
itself, so the erosion sees the margin. [V]

For each of the 8 classes k:

1. **Step cost per tile.** `GetCellStepCost(k, thr = round(T[k] * heightScale), x, y)` writes into the scratch grid.
   - `T = {2.0, 0.4, 1.0, 1.6, 2.2, 1.7, 3.0, 6.0}` (table 0x7912BC, metres of head-room / step).
   - Empty dry tiles use the material's pre-packed nibble (`PackMaterialCosts` 0x5B8620, record +0x114).
   - Otherwise: `lo` = ground (+ water depth for class 0), `hi = lo + thr`. The speed starts at 0x400. The cost starts at
     1 (class 0) or at the material `CostMul` (record +0x104: GRASS 2 ... WATER 8, Swamp 50).
   - Class > 0 in water: deep water (0x3F) or depth >= limit-1 blocks (limit = 0 for class 1, thr otherwise). Depth >
     limit/2 -> speed 800 and cost +30. Otherwise speed 0x370.
   - Each object volume of type 0 or 1 that overlaps [lo, hi] adds `cost += round(A[type] * f)` (A = {290, 20}) and
     applies `speed *= 0.6^(B[type] * f)` (B = {7, 2}; ln 0.6 is stored at 0x7C2F8C). Here f = overlap / (hi - lo).
   - Types 2 and 4 are ignored.
   - **Type 3 doubles the cost.** These are spell zones from `UpdateVolumes`: Fire wall, lightning, circles.
     `HasObjectType3At` reads them too; the fear AI uses it for "standing in a bad spot".
   - `speed < 0` or `cost > 70` -> 0.
   - `s = min(15, (speed + 50) / 102)`; `row = cost<3 ? (cost>1) : cost<10 ? 2 : cost>34 ? 4 : 3`;
     nibble = `LUT[row*16 + s]` (table 0x791164, 5 x 16).
   - Row 0: `0 0 1 1 1 1 4 7 11 12 14 14 15 15 15 15`. Row 1: the same up to 11 12 13 13 .... Row 2: `.. 4 7 8 9 10 ..`.
     Row 3: `.. 4 5 6 6 ..`. Row 4: `.. 2 3 3 3 ..`.
2. **Copy and erode.** The value is copied into nibble k of the terrain dword. Then the nibble is **eroded**: for every
   footprint offset in the class's list, the nibble is cleared in the shifted rectangle where the scratch value is 0
   (`ClearPassabilityClass` 0x5B89F0). The lists:
   - classes 0..4: `+0x204` = 5-tile cross (table 0x7912DC);
   - classes 5..6: `+0x218` = 13-tile diamond r2 (0x79130C);
   - class 7: `+0x22C` = 29-tile diamond r3 (0x79137C).

   So the clearance from static obstacles for the class is baked into the nibbles (0.5 / 1.0 / 1.5 m).
3. **Steep cells.** `MarkSteepCells` clears cells whose largest height difference to the neighbours exceeds the limit of
   the slope tables. Above 60 deg all classes are cleared. Above 40 deg only class 0 is kept. The neighbours' classes 5-7
   are cleared by the lists `+0x240 / +0x254 / +0x268`.
4. **Nav grid.** This step runs only when `CAIMap +0x02` (`navGridOn`) is set.
   - The units in the area are taken out of the collision map.
   - `NavGrid_Build` rebuilds the nav cells of the rectangle (+1 cell margin).
   - The units are put back.
   - The units come from `FindUnitsNear(centre of the margin rectangle, 0.5 x sqrt((w + 1)^2 + (h + 1)^2))`, with w, h the
     size of that rectangle in metres. So the 16 m sector rounding of `FindUnitsNear` applies (section 3.5).
   - `navGridOn` is `CWorldServer +0x172`. It is set after a zone or save is loaded. It is cleared during loading and for
     the duration of `ApproachTarget` / `ValidateQueuedOrder`.
   - The loading pair is `CWorldServer::EndAIMapBatch` 0x595A90 / `CWorldServer::BeginAIMapBatch`
     0x595A70 (old names `CWorldServer::BeginPaint/EndPaint`). Neither has any reference in the exe: they are dead editor
     code [V].

The class that a unit uses (`CUnitServer::ComputeMoveClasses` 0x552FB0) [V]:

- Size `S = CUnit::GetSize`, speed `s = proto[+0x120] * field14C`.
- S <= 0.85: class 1 if s < 0.6, 2 if < 1.2, 3 if < 1.9, else 4.
- S <= 1.5: class 5 (s <= 1.7) or 6.
- S > 1.5: class 7.
- Stored at `+0x248` (walk / run), `+0x24C` (crawl, uses 0.2 s) and `+0x24E` (sneak, 0.6 s). `UpdateMoveParams` 0x530570
  copies the right one into `CUnit +0x324` by stance.
- Class 0 = flying / floating units (server `+0x240 == 2`, `+0x33F == 2`). They use the "class 0" slope table and treat
  water as ground.

### 3.3 The unit footprint stamps and the two levels [V]

**Who stamps.** `CollisionMap::AddObjectAndStamp` 0x5C0DF0, `CollisionMap::RemoveObjectAndUnstamp` 0x5C1010 and
`CollisionMap::MoveObjectAndRestamp` 0x5C11D0 call `CAIMap::StampObject` 0x5B6A80. The collision map:

- It sits at CAIMap +0x124 (global 0x7B01F4).
- Its sectors are 32 x 32 tiles, 0x54 bytes each, with a unit list at sector +0x20 and an object list at +4.
- The unit's tile is cached in `CUnit +0x1B8/+0x1BC`, with flag 0x8000 in `CUnit +8`.
- `CWorldServer::RemoveObject` 0x5935C0 calls `CollisionMap::RemoveObjectAndUnstamp` (at 0x59364D) for units. So units
  removed from the world are taken out of it [V].

**The unit stamp.** For a unit (type id 0x50), `StampObject` takes `FootprintStamp_GetCached(radius)` 0x5B8350 and
applies it at `tile - 8` with `StampMap::AddStamp` 0x5B36B0 / `RemoveOwner` 0x5B3890.

- The cache is keyed by the radius rounded to 0.1.
- `FootprintStamp::Ctor` 0x5B3440 builds 16 x 16 bytes. Value `max(0, round((r + 2 - dist/2) * 16))`, with `dist` in
  tiles from the centre tile (8, 8).
- A `StampMap` keeps 4 x 4 blocks in 1024 buckets keyed `(by + bx*17) & 0x3FF`.
- Adding merges with **max** (applier vt[1]).
- Removing deletes the owner's blocks and **re-sets** the cell block to the max of the remaining owners (vt[0]).

**Which grid.** `CUnit::Get278` selects the grid. `+0x278` means "walking". `TickMovement` sets it when state == 0, and
`StopMove` clears it.

- Walking units use the `StampMap` at **+0x12A4 -> obstacle grid**.
- Standing units use the `StampMap` at **+0x27C -> terrain byte +8**.
- A unit with `+0x274` set is not stamped at all. `+0x274` is the dead flag: `CUnitServer::SetDead` 0x546720 writes it,
  and vt[55] `CUnit::Get274` 0x446880 returns it. So corpses never block [V].

**Fit test.** `CAIMap::CanUnitStandAt` 0x5B80F0:

- `R = max(0, round((2 - radius) * 16))`.
- The unit fits when `terrain.b8 <= R` (else it is blocked at *level 1*) and `obstacle <= R` (else at *level 2*).
- The stamps are exactly `(r_other + 2 - d)*16`, so the test is `d >= r_other + r_self`: a circle test quantised to
  tiles.
- `CanUnitMoveTo` 0x5B81B0 also accepts a cell that is no tighter than the unit's current cell. So a unit already inside
  a stamp can leave.

**What the planner sees.**

- **The path finders read only the terrain byte (standing units), never the obstacle grid.** Walking units are invisible
  to the planner.
- During planning the unit itself is removed from the map (`FindPath` does `RemoveUnit` ... `AddUnit`).
- `CUnitServer::CollectPartyFollowers` 0x5468D0 also removes the player's followers and the moving party members near the
  target, so a group does not block itself.
- `PathFinder::SaveFreeRadius` 0x5C33F0 / `WriteFreeRadius` 0x5C3530 clear the byte +8 of the window for nav-level work
  and restore it afterwards. So nav connectivity ignores units.

**Static objects do not use stamps.** `StampObject` turns them into volumes (`cell-object records`):

- The box faces of each body part (`OBJ_BODYPARTS`) are sampled and merged per tile. Part flags: bits 3-5 type, 6-9
  flag, 0x400 bridge, 0x800 skip.
- `CellObjectRecords::AddTopSample` 0x5B2D10 keeps the highest top sample. `CellObjectRecords::AddBottomSample` 0x5B2E10
  keeps the lowest bottom or side sample.
- `BASE` parts are floors: the tile height is raised, the material becomes ROAD, and bit 6 is set through
  `SetBridgeCells`. `CROWN` parts are ignored. The exact rules are in aigraph.md "Objects".

`StampObject(obj, remove)` step by step [V]:

1. Both record sets are emptied.
2. The part names come from the object's prototype list (`specific +0x80`) when its count `+0x88` is non-zero, else from
   the object's own list (`+0x110`). A name missing from the model is a `FatalError` ("Bodypart %s for object %s not
   found").
3. Per part (a 0x38-byte record at `obj +0x160`: flags +0, two offsets +4 and +0x2C added to the box, box min +0x14 /
   max +0x20):
   - The 8 box corners are moved by the offsets, rotated by the object's matrix (from its quaternion) and placed at
     `obj pos + (0, 0, ground z)`. The ground is the bridge hash height when the object's tile is a bridge.
   - The corners are ordered so that each consecutive triple spans one face (6 faces).
   - A face with edges `u`, `v` is sampled on a grid of `round(3 |u_xy|) + 2` x `round(3 |v_xy|) + 2` points at the cell
     centres. `|.|` is in metres, so this is ~3 samples per metre = 1.5 per tile, plus 2.
   - Each sample's z is quantised to `round(z * heightScale)`, clamped 0..0x3FC.
   - Faces whose rotated normal points up give top samples. All others (bottom and sides) give bottom samples.
   - Samples on the face's outer rows / columns set the border byte (+0x12) of the tile record.
4. `SetBridgeCells` runs when a bridge part exists. Then `AddCellObjects(floors, remove)`.
5. The union of both record bounds + 3 goes to `UpdatePassability` (or to the dirty rectangle while batching).
6. The nav grid is rebuilt for it only when `navGridOn` and the object's vt[43] agree. `navGridOn` is restored after.
7. Units return at once (1) after the stamp. Objects return the result of `AddCellObjects`.

The part records come from `CObject3D::BuildFromAnimation(model)` 0x5179E0 [V]:

- One 0x38-byte record per skeleton node.
- The box comes from `CFigureManager::LoadPartBounds`, morphed by the object's three morph parameters.
- `+0x2C..+0x34` = the node's world position in the bind pose. Flag 4.
- The name prefix sets the AI flags:
  - **`BASE` -> 0x400** (floor / bridge);
  - **`CROWN` -> 0x90** (type bits 3-5 = 2, which the step cost ignores: tree crowns never block);
  - **`EMPTY` -> 0x890** (the same + 0x800 = skipped by `StampObject`).
- The object box (`+0x128` centre, `+0x138` / `+0x144` min / max, `+0x134` radius) is the union of the part boxes.
  Humanoid units (kind 0x32) are the exception: they get a fixed +-0.5 m box in x / y.

### 3.4 Dynamic changes

`StampObject` -> `AddCellObjects` -> `UpdatePassability(bounds + 3)` runs at once. When `CAIMap +1` ("batching") is set,
the bounds are merged into the dirty rectangle `CAIMap +4..+0x10 {x0, x1, y0, y1}` instead. During the world load,
`CAIMap::BeginBatch` `0x5B8B30` starts batching and `CAIMap::EndBatch` `0x5B8B80` flushes.

Producers:

- `CObjectDesc::Spawn`.
- `CLeverObject::SwitchState` 0x52B7A0 (gates, bridges). Byte `+0x261` of the lever says whether the nav grid is rebuilt.
- `CSpellEffect::UpdateVolumes` 0x67EFC0: spell types 6 / 7 give half circles, 8 / 0x27 give circles -> type-3 volumes.
- `CWorldServer::LoadZone / LoadSave`.

### 3.5 Finding nearby units (`CollisionMap::FindUnitsNear` 0x5C0BD0) [V live]

- Cell = `round(pos x 2 - 0.5)`. Sector = cell >> 5 (16 world units).
- The offset table (`CellOffsets_Build` 0x5BF8F0) holds the 21 x 21 sector offsets, sorted by the float gap
  `sqrt(g(dx)^2 + g(dy)^2)` with g(d) = |d| - 1 (0 for d = 0).
- The search takes the table up to and including the **first distinct gap value >= radius / 32** (`BitTree_Lookup`).
- Example: radius 30 -> 0.9375 -> gaps 0 and 1.0. That is the 3 x 3 block plus the four sectors two steps away in a
  straight line. The diagonal ones (gap 1.41) are not taken, although they start 23 units away.
- Live check, by `CALL` with P = (80.5, 112.5), r = 30: a unit 20.5 away at (dx -2, dy 0) was returned. A unit 24.7 away
  at (dx -2, dy -2) was missed.
- So units in the diagonal corner sectors can be missed for radii whose lookup stops before their gap (for example
  16..32 units).
- `RefreshNearbyUnits` multiplies its radius by 2 first.

## 4. The path finders

### 4.1 `PathFinder` (tile level; 0x5C1D50-0x5C35F0; objects at CAIMap +0x2594 forward and +0x2614 backward, also one inside the NavGrid at +0x98)

It is plain **Dijkstra without a heuristic** [V].

Object layout (0x80):

| off | field |
|---|---|
| +0 | active |
| +1 | saved-radius flag |
| +4 | node grid (34 x 34 x 0x14) |
| +8 | rows |
| +0x14 | byte map for `SaveFreeRadius` |
| +0x24 | CAIMap |
| +0x2C | row pointers into the terrain (34) |
| +0x3C | closed list |
| +0x40..+0x4C | **4 open lists**. A node goes to list `x & 3`. Each list is sorted by cost. `PickNext` 0x5C2F50 takes the smallest head |
| +0x50 | current node |
| +0x54/+0x58 | window origin |
| +0x5C | current cost |
| +0x60 | `StepQuery` {cost table, centred slope table, class*4, ...} |
| +0x78 | class |
| **+0x7C** | **direction flag** (0 forward, 1 backward) |
| +0x7D | stamp radius R |

Node (0x14): `{i32 cost (0x7FFFFFFF = unreached), next, prev, i16 x, i16 y, u8 passable(0 = window border), u8 reached, u8 backDir}`.

**Start.** `BeginForUnit` 0x5C2420 / `BeginForClass` 0x5C24F0 / `Begin` 0x5C2B10 set up a search:

- The query (`InitStepQueryForUnit` 0x5B9580): cost table `+0x14` (walk), or `+0x54` when `CUnit +0x43C != 0`. Slope
  table `+0xD8` (classes 1-7) or `+0xEC` (class 0).
- The window (`SetWindow` 0x5C22A0): both points must be within 31 tiles. Origin = midpoint - 16, never beyond
  `min corner - 1`.
- The start node gets cost 0, and `active = 1`.

**Expand.** `Expand` 0x5C2D40 closes the current node and relaxes the 8 neighbours. Diagonals use 0x5A8 (1.414),
straight steps 0x400. `StepCost` 0x5C1D50 [V]:

1. `-1` if the node is a window border.
2. Flag 0 (forward) uses the **target** cell's nibble and the slope `h(target) - h(cur)`. Flag 1 (backward) uses the
   **current** cell's nibble and the slope `h(cur) - h(target)`.
3. `-1` if `nibble cost < 0` or `slope < 0`.
4. `-1` if `target.b8 > R` and `cur.b8 <= target.b8`: too tight, unless we are leaving something tighter.
5. Else `((slope * cost[nibble]) >> 10) * mult >> 10`.

**Diagonals do not check the two orthogonal neighbours.** So corner cutting is possible. The erosion compensates.

**Cost tables** (CAIMap `InitCostTables` 0x5B6070, 0x400 = 1.0):

- `+0x14` by nibble 0..15 = `-1, 0x6400, 0x77EC, 0x8BD8, 0x2FF8, 0x37F0, 0x3FFC, 0x0DFC, 0x0FFF, 0x11FD, 0x1400, 0x666, 0x732, 0x800, 0x400, 0x4CC`.
  Note that 14 is the cheapest, 15 costs 1.2 and 11 costs 1.6.
- `+0x54` = `-1, 0x400 x 15` (uniform). It is used when `CUnit +0x43C != 0`: a unit standing in water, and every chase
  from `ApproachTarget`.
- `+0x94` = **speed** factors, not costs: `-1, 0x200, 0x266, 0x2CC, 0x266, 0x2CC, 0x333, 0x2CC, 0x333, 0x399, 0x400, 0x333, 0x399, 0x400, 0x400, 0x4CC`.
  `RatePathCellSpeeds` uses it.

**Slope tables** (built by `Load`):

- Indexed by the height difference `dh` in height steps (-511..511).
- `a = atan(|dh / heightScale| / 0.5)` in degrees, `g = (1 + sin^2 a)^2`.
- Walkers (classes 1-7): `dh >= 0` -> `g` x 1024, `dh < 0` -> `1/sqrt(g)` x 1024, blocked (-1) above 40 deg.
- Class 0: always 0x400, blocked above 60 deg.
- So uphill costs up to 2.0x at 40 deg, and downhill goes down to 0.71x.

**`ShiftWindow(x0, y0, x1, y1, reopen)` 0x5C25D0** [V]:

1. `SetWindow` for the new pair. It fails unless both points are within 31 tiles.
2. The 34 terrain row pointers are re-based. It fails when the origin moved by >= 31 tiles in x or y.
3. The nodes of the overlap keep their cost, reached flag and back direction (copied from a snapshot of the old grid).
   The newly exposed nodes get cost INF, not reached, back direction 0. All list links are dropped.
4. The lists are rebuilt:
   - `reopen == 0`: the reached nodes go to the closed list. Every unreached node with a finite cost is queued again.
   - `reopen == 1`: `m` = the cheapest cost among the copied nodes that sat on the outer interior ring of the old window
     (rows / columns 1 and 32: the nodes whose expansion the closed border had cut). Nodes cheaper than `m` stay closed.
     Every other finite node is re-opened.
5. Current = the cheapest head of the 4 open lists.

`FindLongPath` passes 0 after a waypoint was reached. It passes 1 after a substitute waypoint and for the final run to the
goal.

**Other functions:**

- `WriteOccupancy` writes the back direction of the reached nodes into the global direction grid (only where it is still
  0).
- `RunUntil` 0x5C31A0, `RunToEnd` 0x5C30E0, `GetCost` 0x5C3090, `Reset` 0x5C35F0.
- `ExtractPath` 0x5C3200: list order start -> end, built by pushing at the front while following the back-links.

### 4.2 `NavGrid` / `NavSearch` (nav level; CAIMap +0x22F8, size 0x29C)

The nav grid is the AIGRAPH of the zone. Per layer (= unit class) and per 4 m cell it holds three values:

- `A`: 8 x i16 costs to the neighbours (`min(0x7FFF, tileDijkstra>>7)`, 0xFFFF blocked). `NavGrid_ClearBorders` 0x5B0F70
  makes them symmetric.
- `B`: the representative tile `x | y << 4`. `NavGrid_BuildCellOffsets` 0x5AF900 picks it: best nibble, rings 8/6/4/2
  wide, checked by `NavGrid_CheckBlockPassage` 0x5AF7B0.
- `C`: the region id (connected components, `NavGrid_BuildRegions` 0x5B0050).

Planes: A rows at `+0x120 + k*0x10`, B at `+0x1A0 + k*0x10`, C at `+0x220 + k*0x10`. Each is a 0x10-byte grid object
that starts 4 bytes earlier. `+0x124/+0x128` = width / height in cells. `+0x118` = progress callback.

It is **read from the `.mob`** at zone load (`NavGrid_Read` 0x5B1180 inside `CWorldServer::NewZone`,
`CWorldServer +0x2468`). It is rebuilt only for changed rectangles (`NavGrid_Build` 0x5AFC70,
`NavGrid_ComputeCellCosts` 0x5AFAE0).

**`NavSearch`** (old name `PathSearch`; 0x4C bytes, forward at NavGrid +0, backward at +0x4C):

- Functions: `NavSearch::Init` 0x5AED60, `NavSearch::Relax` 0x5AEEC0, `NavSearch::ExpandCurrent` 0x5AF0C0, and the open
  lists `NavSearch::OpenInsert` / `NavSearch::PickNext` 0x5AEE30/0x5AEFF0. There are **8 lists, chosen by `x & 7`**.
- It is again Dijkstra without a heuristic, over nodes of 0x18 bytes `{cost, next, prev, i16 x, i16 y, int backDir, u8 closed}`.
- The neighbour cost is `A[cell*8 + dir - 1]`.

**`NavGrid::FindPath` 0x5B0D90** [V]:

1. The cost plane is `NavGrid +0x11C + class*0x10`.
2. The **mover's blocked nav cells** (`CMover +0x70` list) get cost -1 for the duration.
3. Both searches are *seeded* by `NavSearch::SeedFrom` 0x5B0AF0 -> `NavGrid::CollectReachableCells` 0x5B0370. That is a
   tile-level `PathFinder` run from the exact start / goal tile over the 3 x 3 nav cells around it, with the stamps
   cleared. It gives each reachable neighbour cell its real distance (`>> 7`).
4. `NavGrid::MeetSearches` 0x5AF5F0 alternates `ExpandCurrent` on both searches until the current node of one is closed
   by the other.
5. It extracts both halves (the backward one reversed) and removes duplicates.

The result is the first meeting. It is not proven optimal.

`NavGrid::DominantRegion` 0x5B0600 returns the region id that is most common among the reachable cells of a tile.
With `NavGrid::IsCellInRegion` 0x5B07C0 it answers "can a unit at A reach tile B" in about O(1).

### 4.3 `CAIMap::FindPath` 0x5BB350 (14 callers) [V]

`FindPath(unit, goal*, mover, maxLength, minDist)`. `mover` is the unit's `CMover` (CUnitServer +0x3C). The steps [V]:

1. **Check and store the goal.** Reject if `goal.x^2 + goal.y^2 > 1e8` (metres). Store the requested goal **x, y and z**
   in the mover (`+0x60..+0x68`). Section 5.2 calls the z slot "max length", because every order puts the length into
   the goal's z, and the re-plans read it back as such.
2. **Snap the goal.** `CollisionMap::RemoveUnit(self)`. Then `FindFreeCellNear(unit, goal, checkRegion = 0, minDist)`
   0x5BAC10. It works in tile units and converts the goal in place:
   - With `checkRegion == 0`, the exact goal is kept for a non-unit, or for a unit that can stand on the goal tile
     (`CanUnitStandAt` and its class nibble != 0).
   - Otherwise it searches candidates. `v` = the unit->goal tile vector, normalised so that its larger component is +-1.
     Its +-45 deg rotations are `r1 = 0.707 (vx - vy)`, `r2 = 0.707 (vx + vy)`. All four are rescaled when a rotated
     component exceeds 1.
   - For `d` from `max(0, round(2 minDist) - 1)` up to the Chebyshev unit-goal distance, the candidates are
     `goalTile - round(d * w)`, with `w` in the order `v, (r1, r2), (r2, -r1), (vy, -vx), (-vy, vx), (-r2, r1), (-r1, -r2), -v`.
     That is: first the tile **back toward the unit**, then rotated by +45, -45, -90, +90, +135, -135, and last the tile
     beyond the goal. Only `d = 0` gives the goal tile itself (at distance 0).
   - A candidate must pass the stand test above. With `checkRegion` it must also pass the region test. The unit tile's
     `NavGrid::DominantRegion` is taken first. The occupancy grid of the unit-goal bounding box (+1) is cleared and used
     as a cache (1 = in region, 2 = not, else `NavGrid::IsCellInRegion`).
   - The accepted tile `c` gives the snapped goal: `c + 0.01` on an axis where `c >= goalTile`, `c + 0.99` where
     `c < goalTile`. That is 0.01 tile inside the candidate's edge that faces the goal. `d = 0` keeps the exact goal.
   - No candidate -> `FindPath` fails (the unit is put back).

   The result is stored as the snapped goal (`+0x58/+0x5C`). A snapped goal within `sqrt(0.001)` tile of the unit's
   exact position is a **failure**: no path, and the `+0x6D` flag is not set.
3. **Short paths.**
   - Same tile as the unit -> a one-cell path. The cell's speed factor (+0xC) = 0x200. This happens only if the unit can
     stand there and its nibble != 0 (non-units always). No smoothing.
   - Octile distance `|dx - dy| + (min * 0x5A8 >> 10) < 25` tiles (the pending list is cleared) and both
     `PathFinder::BeginForUnit` succeed -> `MeetLocalSearches` 0x5B9690. It searches forward from the unit and backward
     from the goal, and alternates `Expand` until the current node of one is reached by the other. Then it extracts,
     reverses, joins and removes duplicates.
4. **Long paths** (otherwise, or when the short search misses).
   - `FindFreeCellNear(original goal, checkRegion = 1)` again. Failure -> fail.
   - The snapped tile equals the unit's tile -> a one-cell path as in step 3.
   - Else `FindLongPath` 0x5B9C90 with `allowRetry = (mover.+0x6E || mover.+0x6F)` (AI units, or the first request after
     a reset) and `maxLen = round(maxLength * 2 - 0.5)` tiles.
5. **Finish.**
   - `CAIMap::SmoothPathStart` 0x5C46C0 (see 4.5). It gets the facing code
     `((6 - round(atan2(-fwd.y, -fwd.x) * 4/pi)) mod 8) + 1` and the "straightness" `2 |snapped.x - round(snapped.x)|`.
     The code computes the straightness twice from the **x** coordinate and takes the minimum. This is a copy-paste
     slip: y never counts.
   - Its result (the corridor cost) goes to mover `+0x84`.
   - `CAIMap::DeliverPathChunk` 0x5BB190. `CollisionMap::AddUnit(self)`.
   - On failure mover `+0x6D = 1`. Then `+0x6F = 0`.

### 4.4 `FindLongPath` 0x5B9C90 [V]

The steps [V]:

1. `NavGrid::FindPath(class, start tile, goal tile, blocked cells)`. If it fails -> fail.
2. If `navCells * 8 > maxLength` (in tiles) -> fail.
3. Clear the direction grid around the nav path (`ClearOccupancyAround`).
4. Turn every nav cell into its representative tile (B nibbles) and append the goal tile. These are the waypoints.
5. Walk the chain with **one** `PathFinder`: `BeginForUnit(start, wp1)`, `RunUntil(wp1)`, `WriteOccupancy`, then
   `ShiftWindow(prev wp, next wp)` for each further waypoint. Waypoints equal to the current position are skipped.
   After each successful leg: `WriteOccupancy`.
6. If `RunUntil` does not reach a waypoint, the offset table is scanned around the waypoint for the **nearest tile the
   search already reached** (finite cost). The offset table is `GetCellOffsetsForRadius(1e20)`: all 21 x 21 offsets
   sorted by distance (`CellOffsets_Build` 0x5BF8F0). That tile becomes the substitute position, and the chain continues
   from it. If there is none, the failure handling below applies.
7. When the last waypoint (the goal) has not been reached: `WriteOccupancy`, `ShiftWindow(current, goal, reopen 1)`,
   `RunToEnd`. The goal must then have a finite cost.
8. At the end the start tile's direction byte is zeroed. The tile path is read back into the mover's pending list with
   `ExtractOccupancyPath` 0x5B9A20, which follows the direction grid from the goal to the 0 start cell. A path that does
   not begin at the start tile is a failure.

On a failed leg, the **octile distance from the start to the last reached waypoint** decides:

- <= 15 tiles and `allowRetry`: a nav cell is appended to the mover's blocked list (`+0x70..`), and the whole function
  recurses. So a corridor blocked by units is routed around. There is no depth limit. Each level blocks one more cell.
  - The cell is the one linked from the failing waypoint's record (`+0x10`), that is the nav cell **before** the
    waypoint's own cell. The first waypoint links its own cell.
- <= 15 without `allowRetry`: failure.
- Farther: the path to the last reached waypoint is kept. The mover's snapped goal becomes that tile's centre, and
  `+0x6D = 1` ("partial, continue later").

The nav search ignores units. The tile windows see the standing ones. The blocked list is not cleared here; only the
mover reset clears it.

### 4.5 Start smoothing, chunking, speeds

**`CAIMap::SmoothPathStart` 0x5C46C0** runs for paths of >= 3 cells. The name undersells it: it is a **corridor re-plan
of the whole path** [V for the loop structure, I for the table meaning].

- The state is 9 `{cost, back-link}` slots: the positions of the 3 x 3 window around the current path cell.
- `this` is the CAIMap's scratch object (`exitScratch`), not the map.

The steps:

1. **Start.** Each of the 8 neighbours of the start cell costs the step (passability x slope from `walkCostTable`,
   x 1.414 on diagonals) plus a turn penalty from the unit's facing `lastDir`.
   - The penalty is `(|dir - lastDir| folded to 0..4) - 1`, min 0, x `walkCostTable +0x10` x 60 [V].
   - The step query's `+0x10` is the constant 10.0 (`InitStepQueryForUnit`). So the penalty is **600 per 45 deg beyond
     the first**: 90 deg 600, 135 deg 1200, reversing 1800. For comparison, a straight step on the best ground costs 1024.
   - A start neighbour is blocked unless its stamp byte is `<= R` or below the start cell's, its nibble cost is >= 0 and
     the slope factor is > 0.
   - The ninth slot (the start cell itself) starts at cost 0 with no back-link.
2. **Along the path.** For every following path cell (the whole list, head to tail), `NavGraph::RelaxPortal` moves the 9
   slots to the next window through the table entry `g_0x7C3058[inDir][outDir]`.
   - The positions shared by the two windows copy their cost.
   - The entry and exit edges are relaxed with `PathFinder::RelaxNeighbour` (real terrain cost).
3. **At the goal.** The 8 approach slots get `(1 - straightness) * 2048` on the diagonals, and the cheapest wins.
4. **Rewrite.** When it beats the previous total, the path list is rebuilt from the goal backwards along the back-links
   (`Cell_Neighbour` per stored direction, `AddHead`).
5. **Repeat.** The whole pass repeats until the cost stops improving. The first pass always rewrites the path when any
   approach slot is finite. The returned cost is stored at mover `+0x84`.

Net effect: the path may shift by one cell sideways anywhere along its length. This cuts corners, follows the facing and
avoids a diagonal arrival.

The portal tables `g_0x7C3058` [V]: 0x3C bytes per entry, 9 x 9 entries. `NavPortalTables_Build` 0x5C42B0 builds them
once at static init from constants, through `NavPortalSet_BuildForDirection` / `NavPortalPair_Build`. They hold no game
state. Entry `[inDir][outDir]` says how the 9 window slots of one path cell connect to those of the next (shared cells,
entry and exit edges). `CAIMap::SmoothPathStart` is the only reader of g_0x7C3058.

**`CAIMap::DeliverPathChunk` 0x5BB190:**

1. `MoveRequest::Clear`, `SetRect(unit pos, facing, tick - 1)`.
2. It moves **up to 32 cells** (`0x20`) from the pending list (`CMover +0x3C`) into the request's list (`+0x20`).
3. All delivered -> `flags[0] (+0x6C) = 1`, and the request target is the exact snapped goal.
   Otherwise `flags[0] = 0`. The last cell is pushed back to the front of the pending list (so the next chunk starts
   there), and the request target is that cell's centre.
4. Then `CAIMap::RatePathCellSpeeds` 0x5BA400 fills each cell node:
   - `+0xC` = speed factor `= (table94[nibble(next)] << 9) / slope(h(next) - h(cur))` (512 = 1.0; 0x200 if the slope is
     blocked);
   - `+0xE` = bit0 water (`terrain +6 bit 7`), bit1 "very costly" (step cost > 12000).

The cell flags `PathCells +0xE` are transmitted but unused [V]. `RatePathCellSpeeds` writes them,
`MoveRequest::WriteNet` sends them (bits 4-5) and `ReadNet` stores them. No other code in the exe reads them. In the
request record they become `+6`, which only `ReadNet` writes.

**`ContinueMove` 0x5BB900** is called when a chunk has run out:

- `+0x6D` set and nothing pending -> `FindPath` again from the unit to the stored goal (`+0x60`, length 1e6).
- Else `DeliverPathChunk` (the next chunk).
- It returns "more path was expected". 0 -> the unit stops.

## 5. Movement state

The movement state is three objects. Older function names called all three "CMover/Mover", and the old struct merged
them. The names in `functions.tsv` and `structs.tsv` separate them:

| Object | Where | Size | What |
|---|---|---|---|
| **MoveRequest** | CUnitServer +0x3C (server), CUnitClientSpecific +0x38 (client), base of CMover | 0x3C | the *replicated order*: what the unit does from `startTick` on |
| **CMover** (server move state) | CUnitServer +0x3C = MoveRequest + 0x4C more | 0x88 | the output state of the path finder: pending cells, goal, flags, blocked nav cells |
| **MoveCurve** (old name "Mover") | CUnit +0x27C (both sides) | 0xA4 | the timed curve built from a MoveRequest. It is evaluated every tick / frame |

### 5.1 `MoveRequest` (0x3C) [V]

| off | field |
|---|---|
| +0x00 | kind: 0 stand, 1 turn in place, 2 follow the cell path, 3 track a unit (turn to face it), 4 timed turn |
| +0x04 / +0x08 | start position x, y in tile units (metres * 2) |
| +0x0C | start heading (rad) |
| +0x10 | start tick |
| +0x14 / +0x18 / +0x1C | kind 1: target angle (f32), turn speed (f32, 0 = unit default); kind 2: goal x, y (f32, tile units; the chunk end); kind 3: target unit id, end-of-track tick(s) (`+0x18`, `+0x1C` are ticks); kind 4: angle, speed, time |
| +0x20..+0x38 | cell list (vtable 0x73EDB0): head +0x24, tail +0x28, count +0x2C, free +0x30, plex +0x34, block size +0x38 (0x80); node 0x10 `{next, prev, i16 x, i16 y, i16 speedFactor, i16 flags}` |

The functions:

- `MoveRequest::SetStand` 0x5C7B00 = kind 0: stand at pos with heading and tick. It returns whether anything changed.
- `SetTurnTo` 0x5C7C00 (`MoveRequest::SetTurnTo`) = kind 1.
- `MoveRequest::SetPathTarget` `0x5C7C70` = kind 2 target.
- `MoveRequest::SetTrackUnit` `0x5C7C20` = kind 3 (old name `ResetWithTarget2`). `StartAttackAnim2` uses it to face a
  target.
- `SetTurnToTimed` 0x5C7C40 (`MoveRequest::SetTurnToTimed`) = kind 4.
- `MoveRequest::Clear` 0x5C7D50.
- `MoveRequest::ClearTargetIf(id)` 0x5C7C90: kind 3 with that id -> -1. It is called before every curve rebuild with the
  unit's own id.
- `MoveRequest::ShiftTimes` 0x5C7CB0 adds a delta to the start tick and, for kind 3, to the two end ticks.

`ShiftTimes` freezes a unit's motion in time while its animation is paused [V]:

- `CUnitServer::TickAnimation` 0x546F30 shifts the mover by +1 every tick while `CUnitServer +0x20 paused` is set. It
  also sets `CUnit +0x260 animPaused`.
- The client's `CUnitClientSpecific::Update` 0x5341A0 does the same +1 per tick while `animPaused == 1`.
- `CUnit::ReadNetState` 0x52EF90 applies -1 to a move request received while paused. The server already shifted it in
  that tick, and the client update adds its own +1.

**Wire format.** `MoveRequest::WriteNet` 0x5C7DB0 / `MoveRequest::ReadNet` 0x5C7FC0, net section 10 of the unit
(`CUnit::WriteNetState` 0x52EC70 / `ReadNetState` 0x52EF90). The fields in order:

1. u8 kind, u8 count high, u8 count low.
2. Vec2 (+4), quantised (`Q64`: 16 bit each, step 1/60.2).
3. The heading as 16 bits, range -pi..pi.
4. +0x10, +0x14, +0x18, +0x1C as raw dwords.
5. Per cell one u16: `bits 0-1 = x code (0: x-1, 1: same, 2: x+1, 3: explicit i16 follows), bits 2-3 = y code the same,
   bits 4-5 = flags & 3, bits 6-15 = speedFactor clamped to 0x3FF`, plus the explicit shorts.

`Vec2Q64` is absolute [V]. It maps `(v + 32) * 60.234375` to a u16, so it covers v in [-32, 1056) in steps of 1/60.23
(`65535 / 60.234375 = 1088`). The +32 is a shift, not a +-32 range. The request position is in tile units (metres * 2),
so it covers -16..528 m. That is the same as the x / y range of `Pos3D`, `(v + 16) * 120.46875`.

The stream is delta-coded against the previous state (DeltaCodec). The delta codec bases are the previous state of the
field (net-transport.md 5.6).

A section-10 read does `ReadUnitOrder`, `ClearTargetIf(own id)`, `GetSpeeds` -> `CUnit +0x2B8/+0x2BC`,
`MoveCurve::Build` and `MarkNetDirty(10)` again (relay). Message 0x0E (5.4) also carries a path.

### 5.2 `CMover` (server, 0x88) [V]

The fields after the MoveRequest base:

| off | field |
|---|---|
| +0x3C | pending cell list (vtable, head +0x40, tail +0x44, count +0x48, free +0x4C, plex +0x50, block +0x54) |
| **+0x58/+0x5C** | **snapped goal** (tile units, f32) |
| **+0x60/+0x64** | **requested goal x, y (metres)** |
| **+0x68** | **max path length** (the order's z) |
| **+0x6C** | flag **"whole path delivered"** |
| **+0x6D** | flag **"partial / no path: re-plan from the stored goal when the chunk ends"** |
| **+0x6E** | flag **"AI unit" (no player)** |
| **+0x6F** | flag **"first request after reset"** |
| +0x70 | blocked nav-cell list (CArray of `{x, y}` pairs: vtable +0x70, data +0x74, count +0x78, cap +0x7C) |
| +0x84 | the corridor cost returned by the last `SmoothPathStart` (written by `FindPath`) |

In CUnitServer terms: goal `+0x9C`, length `+0xA4`, delivered `+0xA8`, partial `+0xA9`, AI `+0xAA`.

The functions:

- `CMover::Reset` 0x5B23A0, `ResetForUnit` 0x5B2190 (`CMover::ResetForUnit`).
- `CMover::ResetAndTurnTo` / `CMover::ResetAndTrackUnit` / `CMover::ResetAndTurnToTimed` 0x5B1DE0 / 0x5B1F10 / 0x5B2050
  (old names `ResetWithTarget*`): a reset + a request of kind 1 / 3 / 4.
- `CMover::ExportFullPath` 0x5B22C0: the request + all cells including the pending ones, with the speed factors forced to
  0x200. It is used for the report message.
- `ReadState/WriteState` (save games).

### 5.3 `MoveCurve` (0xA4 at CUnit +0x27C) [V from `Build` / `EvalPath` / `Predict`]

Layout:

| off | field |
|---|---|
| +0 | vtable |
| +4/+8/+0xC/+0x10 | segment array (0x1C-byte `{x, y, dirx, diry, speed, cellx, celly}`, count, cap, grow) |
| +0x14 | vtable |
| +0x18/+0x1C.. | point array (0xC-byte `{x, y, runLength}`) |
| +0x28 | vtable |
| +0x2C/+0x30.. | cell speed array (f32) |
| **+0x3C** | **base speed** (= `CUnit +0x2B8`, `GetSpeeds` a) |
| **+0x40** | **turn rate** (= `CUnit +0x2BC`, `GetSpeeds` b = run-speed stat * `AiInfo.RotateSpeedMult`; see below) |
| +0x44 | current turn speed |
| +0x48 | start heading |
| +0x4C | turn delta |
| +0x50..+0x74 | the cached segment (start xy, start dir, end xy, end dir, length, speed) |
| +0x78 | X cubic (4 f32) |
| +0x88 | Y cubic |
| +0x98 / +0x9C | segment start / end time |
| +0xA0 | cached segment index (`CUnit +0x31C`, -1 = none) |

`RotateSpeedMult` is +0x40 of the AiInfo block at 0x7C53F8 (global 0x7C5438) [V]:

- `AiInfo_Load` reads `config\ai.reg` of the work dir (`main`, string 0x784898), not aiinfo.res. Its [RPG] section may
  override the value.
- The shipped Universal-Mod/config/ai.reg (and the XP-Mates one) has no [RPG] RotateSpeedMult key. So the static default
  **100** applies. The file was parsed with the reg-format.md reader. It holds DifficultyLevels, LMP, AddonPerk, Addon and
  RPG Perk Power Base 1.95.
- With 100, a turn of pi takes a small fraction of a tick. So turning is effectively instantaneous.

**`MoveCurve::Build` 0x5C67D0(request)**, by request kind:

- **Kind 0 / 3:** nothing.
- **Kind 1:** turn delta = wrapped (`atan2(sin a, cos a)` - heading) into [-pi, pi]. Turn speed = the request's `+0x18`,
  or `+0x40` when that is 0.
- **Kind 4:** the same delta, but always the unit's `+0x40` turn rate. The request's speed is ignored here [V].
- **Kind 2 (and any kind above 4):** the path. The steps:
  1. **Points.** The start position comes first. For each cell, the run counter of the last point is incremented and the
     cell's speed factor is appended. `D` = the direction of the step to the next cell, through table 0x791988 [V]:
     - A **diagonal** step always appends the corner it cuts (`D` 2 NW -> `(x, y)`, 4 SW -> `(x, y + 1)`, 6 SE ->
       `(x + 1, y + 1)`, 8 NE -> `(x + 1, y)`, in cell coordinates).
     - A **straight** step appends the midpoint of the edge it leaves through (1 N `(x + 0.5, y)`, 5 S `(x + 0.5, y + 1)`,
       7 E `(x + 1, y + 0.5)`, 3 W `(x, y + 0.5)`). It does so only when its direction differs by >= 90 deg (2 codes)
       from the previous step or from the next one. Otherwise the run continues.
     - The request goal (`+0x14/+0x18`) is the last point.
     - So straight runs become one segment group, and diagonal stretches pass exactly through the tile corners.
  2. **Segments.** `BuildSegments` 0x5C66C0 / `AddSegmentsBetween` 0x5C6370 put `count` segments between consecutive
     points, at the fractions `(i + 0.5 + off0) / (count + off0 - off1)` (`off0 = -0.5` at the path start, `off1 = +0.5`
     at its end). All have the run's unit direction and `speed = cellSpeed[i] * baseSpeed / 512`. A one-run path is just
     two end points.
  3. **Speed limit.** `LimitSegmentSpeeds` 0x5C6290 caps a segment's speed so that traversing it takes at least
     `turnAngle / turnRate`.
  4. **Cells.** `CopySegmentCells` 0x5C6750 copies the x / y of the request cells into the segments.
- **Initial turn:** if the first segment's direction is within cos > 0.9 (~26 deg) of the heading, the first direction
  is replaced by the heading and there is no turn. Otherwise a turn in place by the wrapped angle comes before the path.

**`MoveCurve::EvalPath` 0x5C6FC0** (t = ticks since `startTick`):

- Before the turn ends: heading only (`turning = 1`).
- Otherwise it finds the segment (cached). `MoveCurve::HermiteInit` 0x5C73B0 builds the cubic
  `p(s) = p0 + d0 s + a2 s^2 + a3 s^3` with `p(len) = p1`, `p'(len) = d1`. This is a Hermite curve in **distance**:
  `s = (t - t0) * segmentSpeed`, with `t0` accumulating `len / speed`.
- Position = `(Poly3_Eval(X), Poly3_Eval(Y))`. Direction = the derivative.
- It returns the *next* segment's cell as "the cell being entered".
- Past the last segment: the end point, speed 0, cell = the last segment's.

**`MoveCurve::Predict` 0x5C7430** switches on the request kind and clamps `t` to `startTick` [V]:

- Defaults: position = the request start, direction z 0, speed 0.1, both cells -1, turning 0.
- **Kind 0:** direction = the start heading.
- **Kinds 1 / 4:** turn time `T = |turnDelta / turnRate|` ticks. After `T` the heading is `start + delta`. Before it,
  the heading is `start + sign(delta) x (t - startTick) x turnRate`. Kind 1 reports `turning = 1` throughout (also after
  the turn). Kind 4 reports it only while turning.
- **Kind 2:** `EvalPath`.
- **Kind 3 (track a unit):**
  - The target is looked up by id (world vt[40]). If it is gone, kind 3 acts as kind 0.
  - Aim point = the target's predicted position at the request's `+0x18` tick (vt[52]) while `t <= +0x18`, its live
    position (vt[53]) afterwards, in tile units.
  - Until the `+0x1C` tick the heading moves linearly from the start heading to that bearing:
    `start + wrapped(bearing - start) x (t - startTick) / (+0x1C - startTick)`.
  - After that it is the bearing itself (a normalised vector; a zero vector leaves (0, 0)).
- The position never changes for kinds 0 / 1 / 3 / 4.

**Speed units:** tile units per tick [V]. Walk 0.208 = 3.8 tile units per second at 55 ms ticks. No code defines metres.
So an m/s figure is a convention, not a fact of the game (see "Corrections to earlier notes").

### 5.4 Per-tick server update `CUnitServer::TickMovement` 0x547890 (states 0 walking / 1 turning) [V unless marked]

1. **Evaluate.** `Predict(curve, world, request, tick)` -> `pos`, `dir`, `speed`, `cell`, `turning`, `ended`.
2. **Collision test.** If `cell.x >= 0`: `RemoveUnit(self)`, `CanUnitMoveTo(cell)`. If blocked, `FindOverlappingUnit`
   0x5B7BB0 looks for the blocker: units within 10 m, alive, closer than the sum of the radii, and whose footprint stamp
   covers our cell. Then `AddUnit(self)`.

   The decision for a found blocker B (`level` = 1 terrain / 2 obstacle, from `CanUnitMoveTo`):
   - B is a unit of the same player that follows us (`Brain::GetFollowTarget(B) == self`), and we issued an order < 2
     ticks ago (`+0x93C`) -> **wait**.
   - We already have B as our chain link (`+0x1D8` set, `+0x1DC == B`) -> **wait**.
   - Both units chase the same target (same side, both orders in 3..5, same `orderTarget`, same move class, B not
     dying, target farther than sqrt(60) m^2) -> **follow-chain**. We walk B's chain (`+0x1D8` flag, `+0x1DC` object).
     If it leads back to us, the chain is cut and we **re-path** (neighbours stamped static). Else we record B as our
     chain link and **wait**.
   - Anything else: keep the `level` (1 = blocked by a standing unit -> re-path, 2 = blocked by a walking unit -> wait).
     The exception: when we are faster than B (`vt[59]` speed) and `level == 2`, we **re-path** (`level = 1`, walking
     neighbours stamped as static).

   No blocker found (the stamps overlap, but no unit is within the sum of the radii) -> move anyway.
3. **Spell zone check.** Re-path when all of these hold [V]:
   - `state == 0`;
   - the unit stands on a type-3 tile (`HasObjectType3AtPos`, for example in a spell zone);
   - it is not fighting (`+0x174`);
   - the move started (`mover +0x4C startTick`) before the last object-volume change. `CAIMap +0x2694` holds the world
     tick that `PlaceObjectVolumes` was given for the spell volumes of `CSpellEffect::UpdateVolumes` 0x67EFC0.

   So a wall, acid fog or campfire placed after the route was planned makes the walkers inside it re-plan.
4. **Moved.** `CollisionMap::MoveUnit` (restamp), yaw from `dir`, `CUnit +0x278 = (state == 0)`. When that flag changes,
   the unit is re-registered and `MarkNetDirty(7)` is called.
5. **Re-path** (level 1):
   - Clear the pending cells.
   - `CAIMap::PromoteWalkersToStanding` 0x5B7EF0 copies the obstacle grid 15 x 15 around us into the terrain level for
     the walking neighbours.
   - `CAIMap::FindPath(self, goal +0x9C, moveState, maxLen +0xA4)`.
   - The promoted walkers are removed again afterwards.
   - Failure -> `StopMove`, state 6 (`+0x145 = (partial flag == 1)`). Success -> `CUnit::RebuildMoveCurve` (new curve,
     replicated).
6. **Wait** (level 2) [V]:
   - The pause flag `+0x20` is set (`+0x21` for move type 2).
   - The unit is re-registered as standing (`+0x278 = 0`, `MarkNetDirty(7)`).
   - The next `TickAnimation` 0x546F30 sees the flag. It calls `MoveRequest::ShiftTimes(+1)` (start tick and the kind-3
     end ticks) and adds 1 to the animation start ticks and to `CUnit +0x258`.
   - So time stands still for the unit, and the curve does **not** run ahead.
   - `TickState` clears the flag at the start of the next tick.
7. **End of chunk** (`ended`: the curve finished its chunk):
   - `flags[0]` set -> arrived: `CMover::Reset`, `SetRect(stand at current pos)`, `RebuildMoveCurve`, `SetSide(0)`,
     state 6 (idle).
   - Else `ContinueMove`. Refused -> the same stop. OK -> `RebuildMoveCurve` (next chunk).

**Order completion.** A move order (kind 1 / 2) is finished when `TickMovement` has put the unit into **state 6** (idle).
`CUnitServer::Think` 0x54B390 then clears the order. It is called from `Update` 0x552300, and from `TickState` before the
state switch. When `+0x145` (blocked / partial path) is set, it sends the player message 0xE ("cannot reach").

**Arrival conditions:**

- The whole path was delivered and the curve ended.
- The pre-test of `DispatchQueuedOrder`: the unit is already within 0.14 m of the goal.
- Afterwards `CUnitServer::ReportMoveResult` 0x54EB30 compares the final goal with the request.
  `|snapped goal - requested|^2 < 0.01 * |unit - requested|^2` is "reached" -> player message 1. Else 0xE (blocked).
- `CPlayerServer::SendMsg0E_MovePath` 0x66D490 sends the complete path (`ExportPath`) to the commanding client.
  `CPlayerClient::OnMsg0E_MovePath` 0x669FA0 stores it into the client unit's request. With the debug flag `0x79BE70` it
  also rebuilds the curve and spawns the path effects 0x2039 / 0x203A [? exact purpose].

### 5.5 Chase, follow, group

**Group move.**

- The click carries the selected units.
- `Formation_ComputeOffsets` 0x66FD70 gives each unit the unit vector from the group's centroid to itself (1 m). It is
  added to the target when `Brain::CanWalkBetween` finds a path to it.
- `FindFreeCellNear` then shifts colliding targets.
- `run`/"group" = count > 1.

**Party cohesion** (`AiLogicPlayer`, brain kind 6) [V from the two functions]:

- A hero's move order is held back while any unit that follows it is farther than 9 m
  (`Brain::AreFollowersClose(run = 1)`, `FollowMaxDist * 2 + 1`).
- `AiLogicPlayer::Update` 0x5D4A90 (state 2) queues the order when the followers are within 6.6 m
  (`AreFollowersClose(0)`, factor 1.4).
- It cancels the order again with player message 0x21 when the followers fall behind during the walk
  (`AreFollowersClose(1)` false).
- Followers (`AiLogicPlayer::Regroup` 0x5D4170, `Brain::TickFollow`) simply walk to the leader or its predicted position.
- The mode-2 exception: `CPlayerServer +0x5120 == 2` skips the check. Its meaning is unknown.

**Chase / attack approach.** `CUnitServer::ApproachTarget` 0x54D140 runs every tick of combat orders [V]. It uses the
uniform-cost table (`CUnit +0x43C = 1`).

*Unit target* (`+0x1A8 orderExact == 0`):

1. When the target is still, in reach (`OrderReachDistance`) and `CanCastAt` accepts: just stand (state 2, idle anims).
2. Otherwise a moving target is predicted (`vt[52]` position at tick) at `nextAttackTick + 16`. If we would close the
   remaining `distance - reach` at half our speed (`vt[59]`) before then: wait standing.
3. Else, when idle / standing or within 16 ticks of `approachRepathTick`:
   - The chased object is the **chain partner** (`+0x1DC`) while it still attacks the same target with an order 3..5
     and is not in state 5. Otherwise the link is dropped.
   - Closing speed = our speed + the target's speed along its forward axis towards us (min 0.1).
   - Interception time = `round((distance - reach) / closing)`, clamped to 2..64 ticks. P = the predicted point at that
     tick.
   - While walking (state 0) and P lies within `(distance + 1) x 0.1` of the current goal: only the path budget is
     refreshed (`maxLength = FollowDistance + 5`).
   - Else, with the chased object lifted off the collision map: `BeginMoveTo(P x 0.999 + own x 0.001, FollowDistance + 5)`.
     Failure -> `+0x145 pathBlocked`.
   - If the path's goal ends farther than `reach` from P, the unit gives up for now: mover reset, stand facing forward,
     state 6, hit effect dropped, `pathBlocked`.
   - `approachRepathTick` = the interception tick.

*Point target* (`orderExact`):

1. Walk to `orderPos` with `BeginMoveTo(pos, 1e6)`. It re-paths unless it already walks to a goal within 0.3 m.
2. Arrival within 0.3 m -> done.
3. Else the order is still kept when `CanReachTarget` and, with the unit placed at the path goal,
   `IsOrderTargetReachable` agree.
4. Otherwise: message 0xB (attack) / 0xE (others), the order is cleared, `moveDone`.

**Follow.** `Brain::TickFollow` 0x5D6F90 runs every 8 ticks.

- Moving target -> its predicted position 5 ticks ahead. Beyond `FollowMinDist`(2) the unit walks to it. Near it, the
  unit finds a spot 1.365 m beside the target's predicted path.
- Standing target -> the unit moves when it is farther than `FollowMaxDist`(4).

**Flee / flank / random spot.** `AiLogicFear`, `Brain::FindRandomReachableSpot` 0x5D7F80 (path length <= 3 x distance +
10, slope <= 0.3) and `Brain::TryAttackTarget` 0x5CF3C0 all call `FindPath` to test feasibility, with the unit moved in the
collision map.

## 6. Server vs client

| | server (`CWorldServer`, CUnitServer) | client (`CWorldClient`, CUnitClientSpecific) |
|---|---|---|
| AI map / grids / stamps | yes (CAIMap +0x170) | no [V] |
| path search | yes (`FindPath`) | none |
| MoveRequest | authoritative, rebuilt per chunk / re-path; `MarkNetDirty(10)` | received (section 10) |
| MoveCurve | built by `RebuildMoveCurve` | built by `ReadNetState` / `OnMsg_UnitMoveState`. `CUnitClientSpecific::ReplayMove` 0x535850 evaluates it every frame with the fractional time, z from the terrain, yaw smoothed `exp(-0.3 dt)`, animation speed = ground speed |
| position | `MoveUnit` each tick after the collision test | interpolated, no collision test |
| replicated | request (start, heading, tick, cells + factors), `+0x278` walking flag (section 7), stance (section 6) | |

Bridge heights for rendering on the client [V]: the client world's slots 29 / 30 (`CWorldClient::HeightWithBridges`
0x5618E0 / `CWorldClient::HeightWithBridges2` 0x561930). They use `CBridgeManager::GetHeightAt` 0x560F00: the highest
walkable quad under the point, else the terrain (world-client-players.md 8).

## 7. Function index (addresses)

The names are those of `functions.tsv`. Old names are in parentheses.

| Group | Functions |
|---|---|
| CAIMap data | Ctor 0x5B3C30, Load 0x5B43C0, Dtor 0x5B5E10, InitCostTables 0x5B6070, InitStepTables 0x5B4150, PackMaterialCosts 0x5B8620, AddCellObject 0x5B61B0, RemoveCellObject 0x5B6380, SetBridgeCells 0x5B6740, StampObject 0x5B6A80, PlaceObjectVolumes 0x5B7820, RemoveObjectVolumes 0x5B78F0, CObject3D::BuildFromAnimation 0x5179E0 (part flags), UpdatePassability 0x5B8FA0, GetCellStepCost 0x5B8BA0, MarkSteepCells 0x5B8710, ClearPassabilityClass 0x5B89F0 |
| CAIMap queries | CanUnitStandAt 0x5B80F0, CanUnitMoveTo 0x5B81B0, CanUnitBeAt 0x5B7A40, FindOverlappingUnit 0x5B7BB0, IsUnitPositionWalkable 0x5BA5A0, IsUnitCellPassable 0x5BA6E0, IsCellPassableClass 0x5BA790, HasPassableNeighbour 0x5BA830, IsCellWater 0x5BBC70, HasObjectType3At(Pos) 0x5BBD10 / 0x5BBDB0, GetMaxSlopeAt 0x5BC2A0, TraceVisibility 0x5BC3E0 |
| Stamps | StampMap Ctor 0x5B4110, AddStamp 0x5B36B0, RemoveOwner 0x5B3890, appliers TerrainStampApplier 0x5B39D0 / 0x5B3A70 (terrain) and ObstacleStampApplier 0x5B3B20 / 0x5B3B90 (obstacle), FootprintStamp Ctor 0x5B3440, GetCached 0x5B8350, CAIMap::PromoteWalkersToStanding 0x5B7EF0 (StampUnitFootprint) |
| Collision map | Ctor 0x5C02E0, Resize 0x5C06F0, AddObjectAndStamp 0x5C0DF0 (AddUnit), RemoveObjectAndUnstamp 0x5C1010 (RemoveUnit), MoveObjectAndRestamp 0x5C11D0 (MoveUnit), FindUnitsNear 0x5C0BD0 |
| Path | FindPath 0x5BB350, FindLongPath 0x5B9C90, MeetLocalSearches 0x5B9690, DeliverPathChunk 0x5BB190 (StepAlongPath), ContinueMove 0x5BB900, RatePathCellSpeeds 0x5BA400 (RateFootprintPath), FindFreeCellNear 0x5BAC10, FindNearestReachableCell 0x5BA9D0, SmoothPathStart 0x5C46C0 |
| Path finders | PathFinder 0x5C1D50-0x5C35F0; NavGrid / NavSearch (PathSearch) 0x5AED60-0x5B1380 (Build 0x5AFC70, FindPath 0x5B0D90, Read 0x5B1180, Write 0x5B1380) |
| Movement | MoveRequest 0x5C7B00-0x5C7D50, wire 0x5C7DB0 / 0x5C7FC0, CMover 0x5B1DE0-0x5B2570, MoveCurve 0x5C6270-0x5C79B0 |
| Server | BeginMoveTo 0x548700, TickMovement 0x547890, DispatchQueuedOrder 0x54A900, ApproachTarget 0x54D140, MoveToWithParty 0x554830, QueueOrderMoveTo 0x554740, ReportMoveResult 0x54EB30 (OnMoveFinished), UpdateStance 0x548520 |
| Unit | CUnit::RebuildMoveCurve 0x52E9D0 (CUnit::ResetMover), GetSpeeds 0x52F920, UpdateMoveParams 0x530570, CUnitServer::ComputeMoveClasses 0x552FB0 (ComputeAnimSpeedClasses) |
| Client | ReplayMove 0x535850 (CUnitClientSpecific::ReplayMove), ReadNetState 0x52EF90 |

## 8. What is not known

- What mode 2 of the player means. `CPlayerServer +0x5120 == 2` skips the party cohesion check (5.5).
- The exact purpose of the path that `CPlayerServer::SendMsg0E_MovePath` sends to the client, and of the debug path
  effects 0x2039 / 0x203A (5.4) [?].
- How the editors used `BeginAIMapBatch` / `EndAIMapBatch` (old names `BeginPaint / EndPaint`). They have no reference
  in the exe, so this is [untestable].
- Whether the nav search finds the best path. `NavGrid::MeetSearches` stops at the first meeting, which is not proven
  optimal (4.2).
- The meaning of the portal table entries in `SmoothPathStart` is inferred, not read [I] (4.5).

## 9. Corrections to earlier notes

### 9.1 History of this page

- The page was first written 2026-10-25. `docs/pathfinding.md` is the overview of 2026-10-20.
- The T3 pass (2026-11-02, log in [evidence/t3-settled.tsv](evidence/t3-settled.tsv)) and the later checks below
  settled several open questions.
  The answers are now in the main text: `Vec2Q64` (5.1), `RotateSpeedMult` (5.3), `NavPortalTables` (4.5), the dead flag
  `CUnit +0x274` (3.3), the bridge heights for rendering (6), `PathCells +0xE` (4.5), the wait (5.4 step 6) and
  `FindUnitsNear` (3.5).
- `ApproachTarget` (5.5) and the spell zone re-path (5.4 step 3) were read in full on 2026-11-03.
- The deep-read round of 2026-11-06 (log [evidence/t5/t5-read-ai-combat.tsv](evidence/t5/t5-read-ai-combat.tsv)) read
  in full: `CAIMap::Load` (3.0), the `UpdatePassability` margin (3.2), `StampObject` and
  `CObject3D::BuildFromAnimation` (3.3), `ShiftWindow` (4.1), `FindPath` (4.3), `FindLongPath` (4.4), the turn penalty of
  `SmoothPathStart` (4.5), `MoveCurve::Build` and `MoveCurve::Predict` (5.3). Items 6-12 below come from it.
- The unused high byte (+7) of the terrain cell (3.1) and the unused `PathCells +0xE` (4.5) come from a whole-exe
  disassembly index of 2026-11-06.
- The `FindUnitsNear` rule (3.5) was corrected by a live check on 2026-11-06 [V live].
- The removal of units from the collision map by `CWorldServer::RemoveObject` (3.3) was found on 2026-11-06.

### 9.2 Wrong claims and the right answers

1. `docs/pathfinding.md`: "`+0x6D` no path / partial" is right. But the mover's `+0x68` is the **max path length**
   (order z), not a speed. And the mover is three objects (section 5).
2. `DispatchQueuedOrder` kind 2 is **turn in place**, not "direct move". `QueueOrderMoveTo2` queues a turn.
3. `docs/game-memory.md`: order `z = 1000000` = max path length. The "x 10 = m/s" for `+0x2B8` is approximate (the speed
   unit is tiles per tick). No code defines metres, so "x 10 = m/s" and the "~1.9 m/s" that this page gave before
   2026-11-06 are conventions, not facts of the game.
4. The old `structs.tsv` `CMover` (size 0xA4) merged the server move state (0x88) with the curve (0xA4). `structs.tsv`
   now separates them (`MoveRequest` 0x3C, `CMover` 0x88, `MoveCurve` 0xA4).
5. Moving units are invisible to the planner. Only standing units (and the units' own removal) matter. This explains why
   units "walk through" each other until they collide and wait.
6. This page 4.3 (`FindFreeCellNear`): "searches along the 8 rotated directions ... the tile centre nudged 0.49 toward
   the goal" is wrong. The candidates are `goalTile - round(d x w)` (first back toward the unit, then +-45, +-90,
   +-135, 180 deg). The result sits 0.01 tile inside the candidate's edge that faces the goal tile (`c + 0.01` /
   `c + 0.99`).
7. This page 4.3: "one-cell path (flag 0x200)" is wrong. 0x200 is the cell's speed factor (1.0). A snapped goal on the
   unit's exact position is a failure. The mover's `+0x60..+0x68` hold the goal's x, y **and z** (`+0x68` is "the max
   length" only because orders store it in the z).
8. This page 4.4: "If a waypoint is not reached the 21 x 21 neighbours are tried" is wrong. The nearest **already
   reached** tile around it is taken as a substitute waypoint. The 15-tile retry test is the octile distance start ->
   last reached waypoint. The blocked nav cell is the one before the failing waypoint's cell.
9. This page 4.1: "`ShiftWindow` ... border-crossing nodes are re-opened; `keepReached` decides whether already-closed
   nodes stay closed" is wrong. Flag 0 keeps every closed node closed and re-queues the open ones. Flag 1 re-opens every
   node at least as costly as the cheapest node of the old window's edge ring. The shift fails when the origin moves
   >= 31 tiles.
10. This page 3.3: object faces "sampled ~3 per tile" is wrong. There are `round(3 x edge length in metres) + 2` samples
    per edge (~1.5 per tile).
11. This page 5.3: "a corner point is inserted when the direction changes by >= 90 deg" is wrong. Every diagonal step
    adds the corner it cuts. Straight steps add their exit-edge midpoint only next to a >= 90 deg change. Kind 4 turns
    ignore the request's speed.
12. This page, the call chain and the function index: `ChooseExitDirection 0x5C46C0` is `SmoothPathStart` (one function,
    the corridor re-plan). The mover's `+0x84` "int" is its returned cost. That cost is what `AiLogicFear::Evaluate` and
    `FindRandomReachableSpot` compare with `10000 x d` (unit-ai.md 6.8 / 8.4).
13. This page 5.4 step 6: an earlier text was corrected. A wait does shift the request start tick: `TickAnimation` ->
    `ShiftTimes(+1)` every paused tick [V].
14. Function names on this page that differ from `functions.tsv` now use the `functions.tsv` name. The old names:
    - `CPlayerServer::OnMsg3A_MoveFormation` 0x66FBD0 (`CPlayerServer::OnMsg_MoveTo`),
      `CPlayerServer::OnMsg30_Move` 0x66FFF0 (`WorldServer::OnMoveOrder`), `AiLogicPlayer::MoveToNow` 0x5D39E0
      (`WorldServer::OrderMoveTo`), `Brain::OrderMoveTo` 0x5D7AE0 (`script/Order_MoveTo`).
    - `Brain::AreFollowersClose` 0x5D4860 (`Brain::IsNearLeader`, also `IsNearLeader(0)` / `IsNearLeader(1)`).
    - `CUnit::RebuildMoveCurve` 0x52E9D0 (`CUnit::ResetMover`, `ResetMover`), `MoveCurve::Build` 0x5C67D0
      (`CMover::BuildPath`, `BuildPath`), `MoveCurve::EvalPath` 0x5C6FC0 (`CMover::Evaluate`), `MoveCurve::Predict` 0x5C7430
      (`Mover::Predict`).
    - `CUnitServer::RecomputeStats` 0x553500 (`CUnitServer::v22_RecomputeStats`).
    - `CAIMap::DeliverPathChunk` 0x5BB190 (`StepAlongPath`), `CAIMap::RatePathCellSpeeds` 0x5BA400
      (`RateFootprintPath`), `CUnitServer::ReportMoveResult` 0x54EB30 (`OnMoveFinished`),
      `CUnitServer::ComputeMoveClasses` 0x552FB0 (`ComputeAnimSpeedClasses`), `CAIMap::PromoteWalkersToStanding`
      0x5B7EF0 (`StampUnitFootprint`).
    - `CWorldServer::EndAIMapBatch` 0x595A90 / `CWorldServer::BeginAIMapBatch` 0x595A70
      (`CWorldServer::BeginPaint/EndPaint`).
    - `NavSearch` (`PathSearch`): `NavSearch::OpenInsert` / `NavSearch::PickNext` 0x5AEE30/0x5AEFF0
      (`TimerQueue_Insert/FindNext`), `NavSearch::SeedFrom` 0x5B0AF0 (`SeedFrom`).
    - `NavGrid::FindPath` 0x5B0D90 (`NavGrid_FindPath`), `NavGrid::CollectReachableCells` 0x5B0370
      (`NavGrid_CollectReachableCells`), `NavGrid::MeetSearches` 0x5AF5F0 (`NavGrid_MeetSearches`),
      `NavGrid_CheckBlockPassage` 0x5AF7B0 (`CheckBlockPassage`), `NavGrid_ComputeCellCosts` 0x5AFAE0
      (`ComputeCellCosts`).
    - `CellObjectRecords::CollectCircle` 0x5B2760 (`CollectCircleCells`), `CellObjectRecords::CollectHalfCircle`
      0x5B2A00 (`CollectHalfCircleCells`).
    - `CMover::ResetAndTurnTo` / `ResetAndTrackUnit` / `ResetAndTurnToTimed` 0x5B1DE0 / 0x5B1F10 / 0x5B2050
      (`ResetWithTarget*`).
    - `MoveRequest::SetTrackUnit` 0x5C7C20 (`ResetWithTarget2`), `MoveRequest::WriteNet` 0x5C7DB0
      (`MoveState_WriteNet`).
    - `CWorldClient::HeightWithBridges` 0x5618E0 / `CWorldClient::HeightWithBridges2` 0x561930 (`HeightWithBridges`).
