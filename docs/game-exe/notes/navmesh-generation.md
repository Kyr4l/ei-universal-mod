> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# Evil Islands navmesh (AI_GRAPH) generation — reverse-engineering notes
Binary: Engine/game.exe (copy: game_engine.exe here). Decompiled outputs: g_<addr>.c (scripts g_<addr>.rz,
run: ../tools/rz.sh game_engine.exe g_<addr>.rz — no `aaa` needed, `af @ addr` + `pdg` is instant).

## How EI_Plugin GraphGen works
Hook at 0x5955DD in CWorldServer::LoadMap replaces `call 0x596140` (= AIGraph load from .mob node 0x31415926
or <map>.grp; failure -> fatal "CWorldServer::LoadMap: Can't load AIGraph"). The plugin returns 1 and later calls
game functions itself: 0x5AFDA0 (AIGraph::Build) and 0x5B1380 (AIGraph::Save) -> writes node 0x31415926, renames the
original .mob to .bak. So the GAME computes the graph; we must reproduce game code.

## CAIMap (the object: ECX of the build; its passability map lives inside)
CAIMap::Load = 0x5B43C0 (reads the .mp terrain, magic 0xCE4AF672; tileDesc.reg materials: Name, CostMul(+0x104),
Speed(+0x100), StepLook/Smell/Sound; material records 0x118 bytes at +0xFC). +0x120 = 511/maxZ (height scale).
Tile grid = 2x2 per terrain vertex quad => 0.5 m tiles, 64 per sector; W/H tiles at +0x26A0/+0x26A4.
 * +0x2698 2D array (rows at +0x269C) of 9-byte tile records:
     +0 u32: 8 nibbles = per-layer passability value (layer k at bits 4k..4k+3), 0 = blocked
     +4 u16: ground height (scaled by +0x120), +6 u16: low 6 bits = water depth (0x3F = deep), bit 7 = water flag
 * +0x26A8 2D array (rows +0x26AC) of u32 per tile: bits 0-4 material index, 0x80 = several object volumes (list),
   0x100 = fixed (use material +0x114 nibbles), bits 9-11 obstacle type, 12-21 volume low Z, 22-31 volume high Z.
 * +0x26B8 2D array (rows +0x26BC) of bytes: temp per-layer values.
After load: 0x5B8620, 0x5B6070, 0x5B0C00 (graph alloc), 0x5C9310 (reads aiinfo.res / normal.dat), 0x5C06F0,
then 0x5B8FA0(0,W-1,0,H-1) = recompute passability of a tile rect (also used when objects change).

## 0x5B8FA0 recompute rect (per layer k = 0..7)
 step threshold = round(T[k] * (511/maxZ)), T @0x7912BC = {2, .4, 1, 1.6, 2.2, 1.7, 3, 6}  (metres? = unit height)
 value = 0x5B8BA0(state, k, threshold, x, y) for x,y in rect±3 -> nibble k of tile+0.
 then object lists rasterized by 0x5B89F0: list at +0x204 for layers 0-4, +0x218 for 5-6, +0x22C for 7.
 then 0x5B8710(rect); the 3-tile map border is forced to 0.
## 0x5B8BA0 tile value (state: [0]=lo z,[4]=hi z,[8]=speed (0x400 base),[0xC]=cost,[0x10],[0x14]=dbl-cost flag)
 lo = ground height (+water depth if layer 0); hi = lo + threshold; speed 0x400; cost = 1 (layer 0) or material CostMul.
 water (layers>0): depth==0x3F or depth >= limit-1 -> blocked(speed -1); depth > limit/2 -> speed 800, cost+30; else 0x370.
 object volume (type = bits 9-11): type 2 ignored; 3 -> dbl-cost flag; 4 ignored; else if volume overlaps [lo,hi]:
   f = overlap/(hi-lo); cost += round(A[type]*f) (A @0x7912A4 = {0x122,0x14,0,7,2,0}); speed *= 2^(B[type]*f*g)
   (B @0x7912B0 ints, g = float global 0x7C2F8C, runtime value).
 result: speed<0 -> 0; cost>70 -> 0; s = min(15,(speed+50)/102); cost*=2 if flag;
 row = cost<3 ? (cost>1 ? 1:0) : cost<10 ? 2 : cost>34 ? 4 : 3;  value = LUT[row*16+s], LUT @0x791164 (5x16 u32):
   row0: 0 0 1 1 1 1 4 7 11 12 14 14 15 15 15 15 / row1: ..same.. 11 12 13 13 13.. / row2: ..4 7 8 9 10.. /
   row3: ..4 5 6 6.. / row4: 0 0 1 1 1 1 2 3 3 3..
## AIGraph (object at CWorldServer+0x170; W,H in cells = tiles/8 at +0x124/+0x128)
 0x5AFDA0 Build: alloc per layer (8): A (W*H*16, init 0xFF), B (W*H bytes), C (W*H u16); then 0x5AFEC0, 0x5AFC70.
 0x5AFC70: pass1 per cell 0x5AF900 (representative tile per layer: search rings from centre for the best nibble,
   with 0x5AF7B0 check; B = x | y<<4, default 3,3); pass2 per cell 0x5AFAE0 (path search 0x5C2CF0/0x5C30E0 in window
   cell-1..cell+2 from the rep tile; for 8 neighbours (dx @0x79110C, dy @0x791130) A[k] = min(0x7FFF, dist>>7) or 0xFFFF);
   then 0x5B0F70, 0x5AED60 x2, 0x5B0050 (C array = ? region ids).
 0x5B1380 Save format: W, H, then for layer 0..7, for row 0..H-1: A row (W*16), B row (W), C row (W*2).
## Path search (pass 2 and 0x5AF7B0) = Dijkstra, window 34x34 tiles, nodes 0x14 bytes (row stride 0x2A8)
 0x5C2CF0 setup(layer, x0,y0,x1,y1, src): 0x5B9510 fills state+0x60: [0]=CAIMap+0x14 (nibble factor table, 16 ints),
   [4]= slope table centre (layer 0: CAIMap+0xEC, else +0xD8; 0x3FF entries, index = dh, centred), [8]=layer*4 (shift).
   state+0x7D = clearance limit = round((2 - R[layer])*16), R @0x79169C = {.4,.4,.4,.4,.4,.7,.7,1.5} (unit radius).
 0x5C2D40 expand: 8 neighbours, base 0x400 straight / 0x5A8 diagonal; step = 0x5C1D50(nb, base):
   blocked if nb.byte8 > limit && cur.byte8 <= nb.byte8  (byte +8 of the tile = wall proximity, from 0x5B8710?)
   f1 = nibbleTable[nibble_layer(nb)] (<0 blocked); f2 = slopeTable[h(nb) - h(cur)] (<0 blocked)
   step = ((f2*f1)>>10) * base >> 10.   (state+0x7C variant swaps cur/nb roles.)
 0x5C3090(x,y) = dist of tile in window or 0x7FFFFFFF.  A[k] = min(0x7FFF, dist(rep tile of neighbour cell)>>7).
 0x5AF7B0(layer, cx, cy, lx, ly): checks the candidate rep tile reaches the cell edges (returns 1 if ok).
 Slope tables are built in CAIMap::Load with atan(dh/scale/0.5)->deg, sin, (1+sin^2)^2... (g_5b43c0.c ~line 230).

## Still to decode
 0x5B0F70, 0x5AED60, 0x5B0050 (C array), 0x5B89F0 (object rasterizer: which objects/models -> +0x26A8 volumes),
 0x5B8710, aiinfo.res content, value of global 0x7C2F8C (read live with um.dll PEEK).
 nibble factor table CAIMap+0x14 (16 ints; filled where? 0x5B8620/0x5B6070?), exact slope-table formula,
 tile byte +8 (0x5B8710?).

# ===== COMPLETE SPEC (session 2026-10-01 late) — supersedes uncertain bits above =====
Tiles: 0.5 world units; Wt = sectorsX*64, Ht = sectorsY*64. scale = 511/maxZ. Graph cells = 8x8 tiles (4 units).
## Tile init (CAIMap::Load, verified in asm; floats, stores via float32, fistp = round-to-nearest-even)
 per terrain vertex quad (r,c) of a sector, h = u16*maxZ/65535 (h00=v[r][c], h10=v[r][c+1], h01=v[r+1][c], h11=v[r+1][c+1]):
  A=(h10+h01)*.25, B=(h00+h11)*.25; t00=h00*.5+A (tile 2r,2c), t10=h10*.5+B (2r,2c+1), t01=h01*.5+B (2r+1,2c),
  t11=h11*.5+A (2r+1,2c+1); tile.h = rint(float(t*scale)).
 water sectors (type&1): same for water verts -> w..; depth = rint((w - t)*scale) clamped 0..63 (tile+6 low 6 bits).
 material word (+0x26A8) init 0x100 | material; material = tileTypes[landTile & 0x3FFF] (&0xFF) if < texCount*64 else 15,
  per land tile (2x2 units) = 4x4 AI tiles. Water tiles (type&3): water material index (i16 per 2x2) whose .mp material
  type is 2 or 3 -> bit7 (+6) on tiles with depth != 0; then those tiles get material = tileTypes[waterTile&0x3FFF].
 tile nibbles start 0, tile byte+8 = 0 (never set for the static map).
## Materials: aiinfo.res/tileDesc.reg (game res): CostMul: GRASS2 GROUND2 STONE2 SAND2 ROCK2 FIELD2 WATER8 ROAD1 ASTRAL2
  SNOW2 ICE2 DRYGRASS2 SNOWBALLS2 Lava1 Swamp50 (index 0..14; missing -> treat as 2?).
## Objects (all non-unit objects with a figure; units = class 0x50 go elsewhere)
 parts = OBJ_BODYPARTS (empty: all figure parts). Part name prefix (case-insens.): "BASE" floor (0x400), "CROWN" type 2
  (ignored), "EMPTY" skipped; others type 0. Box = FIG morph min/max blended by complection + part offset (bone).
 Corners rotated by the object's rotation, + (pos.x, pos.y, pos.z + groundTile(pos)/scale) where ground tile =
  tile (rint(x*2-.5), (int)(y*2-.5)) height (u16)/scale.
 Faces (k=0..5) from corner chain c0=(X,y,z) c1=(x,y,z) c2=(x,Y,z) c3=(x,Y,Z) c4=(X,Y,Z) c5=(X,y,Z) c6=(X,y,z) c7=(x,y,z):
  face k: origin c[k+1], e1=c[k]-c[k+1], e2=c[k+2]-c[k+1]; normals (0,0,-1) (-1,0,0) (0,1,0) (0,0,1) (1,0,0) (0,-1,0)
  rotated. n1=rint(|e1.xy|*2*1.5)+2, n2 likewise; samples p=o+e1*(i+.5)/n1+e2*(j+.5)/n2; tile=(rint(px*2-.5), rint(py*2-.5)),
  z=clamp(rint(pz*scale),0,0x3FC). normal.z<=0 -> zlo=min (new rec: zlo=z, zhi=0, type); >0 -> zhi=max, type=min (new rec:
  zlo=INT_MAX, zhi=z). Records per OBJECT (all parts merged), BASE parts in a separate record set.
 Commit: BASE records first (zlo<zhi): tile.h=max(h,zhi), +6: depth=0, bit7=0, bit6=1; material=7 (ROAD); add a type-4
  volume (ignored). Then normal records with zlo<zhi -> volume (zlo,zhi,type). Tiles can hold several volumes.
## Per-tile value per layer k (0x5B8BA0): thr=rint(T[k]*scale), T={2,.4,1,1.6,2.2,1.7,3,6}
 no volume && depth==0: value = LUT[row(cost)*16+10] where cost = k==0 ? 1 : CostMul (CostMul>70 -> 0).
 else: lo=h (+depth if k==0), hi=lo+thr, speed=0x400, cost = k==0?1:CostMul, dbl=0.
  k>0 && depth: lim = (k==1?0:thr); depth==63 || lim-1<=depth -> speed=-1; else if lim<0x400: depth>lim/2 -> speed 800,
  cost+=30; else speed=0x370.
  each volume (type t: 2,4 ignored; 3 -> dbl=1; 0/1 if speed>=0 && zlo<=hi && lo<=zhi): f=(min(zhi,hi)-max(zlo,lo))/(hi-lo);
  cost += rint(A[t]*f) A={290,20}; speed = rint(speed * 0.6^(B[t]*f)) B={7,2}.
  speed<0 -> 0; cost>70 -> 0; s=min(15,(speed+50)/102); if dbl cost*=2;
  row = cost<3 ? (cost>1) : cost<10 ? 2 : cost>34 ? 4 : 3; value = LUT[row*16+s]
  LUT rows: r0 0 0 1 1 1 1 4 7 11 12 14 14 15 15 15 15 | r1 ..11 12 13 13 13 13 13 13 | r2 ..4 7 8 9 10 10 10 10 10 10
   | r3 0 0 1 1 1 1 4 5 6 6 6 6 6 6 6 6 | r4 0 0 1 1 1 1 2 3 3 3 3 3 3 3 3 3
 then erosion: per layer, footprint F (layers 0-4: 5-cross r1; 5-6: 13 diamond r2; 7: 29 tiles |dx|+|dy|<=3 minus the
  (±3,±?) — exact list in NAVMESH-RE tables: 0x79137C) -> value(x,y)=0 if any temp(x+dx,y+dy)==0 (temp = pre-erosion).
 then cliffs (0x5B8710, tiles 2..W-3): m = max |h(n)-h(t)| over 4-neighbours; n60 = count of dh>=0 with angle<=60deg,
  n40 = same for 40deg (slope tables); m > n60-1: tile all layers 0, and on the 4-neighbours clear layers 5,6
  (bits 20-27), on the 13-diamond clear layer 7; else m > n40-1: tile keeps layer 0 only, same neighbour clears.
 then the 3-tile map border = 0.
## Step cost tables
 factor[value] (CAIMap+0x14): -1,0x6400,0x77EC,0x8BD8,0x2FF8,0x37F0,0x3FFC,0xDFC,0xFFF,0x11FD,0x1400,0x666,0x732,0x800,
  0x400,0x4CC.  slope[dh] (dh=-511..511): a=deg(atan(|dh/scale|/0.5)); g=(1+sin^2 a); f = dh>=0 ? g*g : 1/g;
  layer0: a<=60 ? 0x400 : -1; others a<=40 ? rint(f*1024) : -1.
 step(cur->nb, base 0x400 straight / 0x5A8 diagonal) = nb usable (in window) && factor>=0 && slope>=0 ?
  ((slope[h(nb)-h(cur)]*factor[value(nb)])>>10)*base>>10 : blocked.  Exact Dijkstra.
## Graph
 B (rep tile) pass 1 per cell & layer: default 0x33; rings lo=4..0, hi=8-lo: scan ly in [lo,hi), lx in [lo,hi);
  v=value(tile); accept if v && (best<v || !found) && (ok=Check(...) || !found): found=ok, B=lx|ly<<4, best=v.
  Check: Dijkstra in window [8cx..8cx+8]x[8cy..8cy+8] from the tile: true if it reaches (x=8cx, any y) and (x=8cx+8,
  any y), or (any x, y=8cy) and (any x, y=8cy+8).
 A pass 2: Dijkstra window [8cx-8..8cx+16]^2 from rep tile; neighbour k (dx {0,-1,-1,-1,0,1,1,1}, dy {-1,-1,0,1,1,1,0,-1})
  out of map -> 0xFFFF; else d = dist(rep tile of neighbour) -> d==INF ? 0xFFFF : min(0x7FFF, d>>7).
 symmetrize: map-border directions 0xFFFF; for each pair: both = min as int16 (0xFFFF wins).
 C: per layer, components numbered from 1 in raster order (y then x), flood through edges with A>=0 (int16).
 File: W, H (cells); for layer 0..7, row 0..H-1: A row (W*16), B row (W), C row (W*2).
