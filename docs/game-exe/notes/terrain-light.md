> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# AREA terrain-light: how bright / dark a terrain vertex, an object or a unit is (game.exe, Russian build)

Everything below was read from `_cpr/claude-re/dec2/*.c`, `full/*`, `dll/dec/3dfpfpu` (+ rizin on `3dfpfpu.dll` for the functions the
earlier pass did not decompile), `objdump -d` of game.exe where the decompile lost an operand, and the retail data
(`config/lights*.ini`, `user.reg`). Nothing was run. "UNCERTAIN" = not settled from the static code, with the live-rig test in section 12.

Conventions: `+0x..` = byte offset; floats unless said; `rec` = a 0x54-byte terrain vertex record; `D` = the sun's light direction
(the way the light TRAVELS, z negative = downwards), `-D` = towards the sun; `N` = vertex normal (z up).
World units: terrain vertices are on an integer grid, 1 unit = 1 vertex step, a sector is 32 x 32 units (33 x 33 vertices).

---------------------------------------------------------------------------------------------------------------------------------

## 0. Summary (read this first)

1. **Terrain brightness is computed on the CPU, per vertex, and drawn pre-lit.** There is no baked light in the map files (`.sec`
   holds only packed position + packed normal per vertex and the tile words). A vertex record gets
   `diffuse = max( sunPart , every nearby point light )` and `specular = night-glow lights (flag 0x40)`; the sector is drawn as
   pre-transformed vertices (FVF 0x1C4: XYZRHW | DIFFUSE | SPECULAR | TEX1) with SPECULARENABLE on.
2. `sunPart = max(ambient, min(1, base + max(0, -D.N) * sunColour))` (`base` = 0 on land, the water tint under/in water) -- or
   `min(1, ambient + base)` when the optional terrain sun shadow (`TraceSunRay`) says the vertex is shadowed. Point lights are added
   with `min(1, base + w * att * colour)` (w = 1 for N.L >= 0, 1 + N.L below, att = 1 - d^2 / r^2) and combined by MAX, not by sum.
3. **Terrain sun shadow is a hidden option** (registry `Terrain Settings\EnableSelfShadowing`, retail = 0): a binary ray march along
   the sun direction over the vertex heights (Bresenham, up to 95 steps). Hard, vertex-resolution, terrain-on-terrain only; no object
   enters it. (As decompiled the ray also rises too fast on oblique directions, see 3.3.)
4. **Units / objects are lit per vertex in 3DfpFPU.dll** (`TLPipeline` vtable slot 40, 0x1000D910): `colour = min(1, emissive +
   max(ambient, sunDiffuse*N.(-D), point lights...))`; MAX again, no sum, no occlusion of any kind.
5. **Day / night**: a 24-entry colour table per world (`config/lights<[cave]><world>.ini`, sections `[sunlight]`, `[ambient]`, `[sky]`),
   linearly interpolated by the game hour; the sun direction is analytic (azimuth = hour/24 * 2 pi, elevation 30..75 deg, NEVER below
   the horizon, the night only changes the colours). Every frame it is written into ONE CLight (kind 0x2e, the "sun",
   `DAT_007af07c` = render-globals +0x1C); the terrain re-reads it hourly (and every `LightingFreq` ms if that is set).
6. The "lightmap pages L00/L01" of CTerrain are two optional extra tile-texture pages (`<map>L00.mmp`, `<map>L01.mmp`), not a baked
   light; no retail archive contains them (section 8).
7. Two settings are stored but never read: `EnableDynamicLights` and `ShadowingFreq` (no code reference to their globals).

---------------------------------------------------------------------------------------------------------------------------------

## 1. Data structures

### 1.1 CTerrain (g_0x7AF738, one per world; constructed by CWorldClient) -- the fields this area touches
| off | meaning |
|---|---|
| +0x94 | flags: 1 water waves (LoadZone clears it when `EnableWaterWaves`=0), 2 animated tiles, 4 map-border fade (GetEdgeFadeAlpha), 8 ambient sounds, **0x10 terrain sun shadows**. `Load` does `|= 0xFFFF`; `LoadZone` then clears 0x10 when `EnableSelfShadowing` (g_0x79BD3C) = 0 |
| +0xD8/+0xDC/+0xE0 | texture array (count+2 entries: textures 0..count-1, then the two lightmap pages), size, capacity |
| +0xE8/+0xEC/+0xF0 | CMaterial array of the same size (D3D-style material: +0x20 rgba "diffuse" 0.3, +0x30 "ambient" 0.7, +0x40 "specular" 0.2, +0x50 emissive 0, +0x60 power 5) |
| +0xF8 / +0xFC | map stem / path |
| +0x100 | loaded flag (1) |
| +0x104/+0x108 | sectors X / Y; +0x10C / +0x110 map size in world units (floats; used by GetEdgeFadeAlpha) |
| +0x114 | max height; +0x118 texture size; +0x11C texture count; +0x120 tile size; +0x124 tiles per texture row; +0x128 its square |
| +0x12C | terrain materials, 0x38 bytes each (see 1.4); +0x13C tile types; +0x14C animated tile map |
| +0x15C | resource reader; +0x1C8 [4] / +0x1D8 [4] rotated UV tables for ground textures / lightmap pages (0x48 bytes per tile = 9 u,v pairs) |
| +0x1F8 | sector pointer grid [sectorsX][sectorsY] -> nodes of the loaded-sector CList +0x1FC (head +0x200, tail +0x204, count +0x208, free +0x20C); LRU, a sector unused for 0xF0 frames is recycled |
| +0x218 | frame counter (incremented in CTerrain::v6 each tick) |
| +0x21C | relight budget N = `LightingFreq(ms) / 66` (SetRelightBudget): number of ticks over which a sun update spreads the relight of the lit sectors; 0 = no staggering |
| +0x220 | countdown for the periodic SetSunLight (starts at max(budget, ...); CTerrain::v6 decrements, at 0 reloads +0x21C and calls SetSunLight) |
| +0x224..+0x230 | **ambient colour** r, g, b, (a) as floats 0..1 (copied from CWorldClient +0x6AC by SetSunLight) |
| +0x234 | dz/dx of the sun ray (towards the sun, signed, normalised direction) |
| +0x238 | dx/dz; +0x23C dz/dy; +0x240 dy/dz (the two reciprocals are not used by TraceSunRay) |
| +0x244 / +0x248 | integer step counts of the ray along x / y = round(95.0 * nx), round(95.0 * ny) (nx, ny = normalised -D) |
| +0x24C / +0x250 / +0x254 | scratch for TraceSunRay: current sector pointer / column / row of the vertex being lit (written by TerrainSector_Relight) |
| +0x258 | the sun CLight* (kept by SetSunLight) |
| +0x25C | hash of attached lights: bucket vector begin +0x260 / end +0x264, count +0x26C, max id +0x270; node (0x30-byte pool) = {next, light id, light*, sx0, sy0, sx1, sy1, vx0, vy0, vx1, vy1} |
| +0x274..+0x28C | wind (not light) |
| +0xAA4.. | visible sector rows / column ranges (set per frame) |

### 1.2 Sector (0x394 bytes, `TerrainSector_ctor` 0x6BF5F0)
| off | meaning |
|---|---|
| +0x00 (byte) | "a flag-0x40 (night-glow) light contributed in the current relight pass"; cleared at the start of TerrainSector_Relight |
| +0x04 | state flags: 1 loaded, 2 geometry built (BuildMesh), **4 lit** (the vertex colours are valid) |
| +0x08/+0x0C | sector x / y; +0x10 has a water layer; +0x14 second flag from the .sec header; +0x1C terrain back pointer; +0x20 texture count; +0x24 tiles per texture squared |
| +0x60 | frustum result (0 inside, 1 partial, 2 culled); +0x144[4] per quarter; +0x170 LOD (0..2), +0x174/+0x178 LOD seam flags |
| +0x154/+0x158 | min / max z |
| +0x180 | vertex positions, 3 floats each (12 bytes), 33 x 33 per layer, layer 1 (water) starts at +0x441 entries; row stride 0x18C |
| +0x194 | **vertex records**, 0x54 bytes each, same indexing (33 x 33 per layer, 0x441 per layer, row stride 0xAD4); layer 1 = records 0x441..0x881 (+0x16554 bytes) |
| +0x1A4 | tile ids (16 x 16, +256 more with water), +0x1B4 rotations |
| +0x1E8 (terrain) | vertex -> tile links |
| +0x2B4 | water tile map; +0x2CC.. 4 LOD strip groups (per texture: 9 {record*, uv*, v'} triplets per tile) |
| +0x384 | last-use frame; **+0x388 relight countdown** (-1 = none); +0x38C modified |

### 1.3 Vertex record (0x54 bytes, packed, unaligned floats). Layer 0 = ground, layer 1 = water surface
| off | type | meaning |
|---|---|---|
| +0x00..+0x0F | 4 float | screen x, y, z, rhw (written by TerrainSector_TransformVertices each frame) |
| +0x10 | byte | clip flags (written by TransformVertices) |
| +0x11 | D3DCOLOR | **DIFFUSE** (A R G B): rgb = max(sun part, lights), a = +0x4F |
| +0x15 | D3DCOLOR | **SPECULAR**: rgb = night-glow lights (flag 0x40) x 255, a = edge-fade alpha (later min'ed with the distance fog by the DLL) |
| +0x19..+0x21 | 3 float | world position copy (water layer only, written by BuildMesh) |
| +0x25 | ushort | material index of the tile (water layer only); 0xFFFF = none -> the vertex is not lit at all in the water pass |
| +0x27 | float | **water depth** = water z - ground z (ground layer records only; >= 0 under water) |
| +0x2B/+0x2F/+0x33 | 3 float | normal nx, ny, nz. From the packed dword d: `nx = (((d >> 11) & 0x7FF) - 1000) * 0.001`, `ny = ((d & 0x7FF) - 1000) * 0.001`, `nz = (d >> 22) * 0.001` |
| +0x37/+0x3B/+0x3F | 3 float | **cached sun colour** (ambient / sun / shadow result, section 3); input to the dynamic-light pass |
| +0x43/+0x47/+0x4B | 3 float | **base colour**: 0 on ground; water layer = tint of the water material (terrain material +0x1C..+0x24) |
| +0x4F | byte | alpha: 0xFF on ground; water layer = material alpha byte (terrain material +0x18) |
| +0x50 | ptr | head of the light-link list (nodes {next, prev, chunk, light*}, 16 bytes, pooled in 1000-node chunks g_0x7C8840 / g_0x7C8844) |

### 1.4 Terrain material (0x38 bytes at CTerrain +0x12C; 0x2C in the .mp)
+0x00..+0x0C copy of file words 0..3 (type, r, g, b); +0x10 alpha; **+0x14 = 1 / (1 - alpha)** (used as the water absorption factor);
+0x18 byte alpha 0..255; **+0x1C/+0x20/+0x24 = min(1, file[5] * r|g|b)** (the tint that becomes the water layer's base colour);
+0x2C/+0x30 file words 6, 7; +0x34 height-delta slot.

### 1.5 CLight (0x134 bytes, vtable vt_CLight; ctor `Pairs_Ctor_68CED0`, kinds made by CLightManager::CreateByKind 0x68DA40: 0x2E and 0x31)
| off | meaning |
|---|---|
| +0x04 refcount, +0x08 flags, +0x0C id, +0x10 kind (0x2E directional, 0x31 point) | CObject header |
| +0x1C/+0x20/+0x24 | position (point lights; also used as scratch for the sun, see UNCERTAIN in 3.1) |
| +0x28/+0x2C/+0x30 | scratch: position in the lit object's MODEL space (written by CFigureClientSpecific::RenderLit before the DLL kernel runs) |
| +0x34.. | orientation quaternion (identity at ctor) |
| +0x94 | 1 positional, 3 directional |
| +0x98/+0x9C/+0xA0 | **colour r, g, b** |
| +0xC8.. | position copy (InitPositional) |
| +0xD4/+0xD8/+0xDC | **direction D** (InitDirectional; the sun's is rewritten every frame) |
| +0xE0 | radius (ctor: sqrt(FLT_MAX) ~ 1.8e19; point lights set the real radius); +0xE4 = 1.0 |
| +0x100 | radius^2; +0x104 = **1 / radius^2** (the attenuation constant k) |
| +0x108/+0x10C/+0x110 | for the sun only: -D in the lit object's model space (RenderLit) |
| +0x114/+0x118/+0x11C | material-premultiplied DIFFUSE term = intensity * mat.+0x20/+0x24/+0x28 * colour (PrecomputeMaterialTerms) |
| +0x120 | raw copy of material +0x2C (alpha) |
| +0x124/+0x128/+0x12C | material-premultiplied "specular" term = intensity * mat.+0x40/+0x44/+0x48 * colour; +0x130 = 1.0 |

Light flags (+0x08): 0x08 initialised; **0x40** feeds the terrain's SPECULAR (night glow) channel (spell lights 0x840, quest-item light);
**0x80** detached / not attached to the terrain (skipped by every consumer); **0x100** moving (clears the per-object lighting cache
flag 0x400 in CObject3DClientSpecific::Draw); **0x200** holder inactive; **0x400** ignored by the unit-shadow direction sum (ObjLight_Create
sets 0x580 = 0x400|0x100|0x80 initially; CEffectPointLight sets it for a negative radius); **0x800** weight x10 in the unit-shadow direction sum.

---------------------------------------------------------------------------------------------------------------------------------

## 2. Per-function reference: terrain sun shadow and relight scheduling

### 2.1 `CTerrain::SetSunLight` 0x6C8ED0  -- `void __thiscall (CTerrain* this, CLight* sunLight, float colour[4])`
- Copies `colour[0..3]` (the ambient) into this+0x224..0x230.
- Direction toward the sun: `(x, y, z) = -(sun.+0xD4, +0xD8, +0xDC)`. Each component with |c| < 0.01 is replaced by `copysign(0.01, c)` (so no component is ever 0). Normalise: `s = 1/sqrt(x^2+y^2+z^2)`; (nx, ny, nz) = s*(x,y,z).
- Stores `+0x234 = nz/nx`, `+0x23C = nz/ny`, `+0x238 = nx/nz`, `+0x240 = ny/nz`; `+0x244 = (int)round(g_0x7C8964 * nx)`, `+0x248 = (int)round(g_0x7C8964 * ny)` (**g_0x7C8964 = 95.0**, static init `SetGlobal_007C8964_6C5410`); `+0x258 = sunLight`.
- Relight scheduling:
  - budget `+0x21C < 1` (the stock default when the registry `LightingFreq` < 66): every loaded sector just loses flag 4 (lit); each is relit completely, lazily, the next time something asks `GetSector(.., 4, ..)` (RenderSectors does, so all visible sectors relight in the very next frame).
  - budget >= 1: the loaded sectors that currently have flag 4 are collected into the static vector `g_0x7C8938` (count `g_0x7C893C`) and `qsort`ed with `0x6C8E90`, then entry i (0-based, n entries) gets the delay `round(i * (budget-1) / n)` ticks (`TerrainSector_ScheduleRelight`); delay 0 clears flag 4 at once. So a sun update spreads over `budget` ticks.
  - **The comparator 0x6C8E90 reads `+0xC` then `+0x8` of its two arguments directly.** qsort passes pointers to the array ELEMENTS (which hold sector pointers), so it compares memory 8/12 bytes behind the slots, not the sectors: the resulting order is effectively arbitrary. (The older note "nearest first" and my first reading "row-major" are both wrong.) UNCERTAIN only in the sense of the exact order; it does not matter for correctness.
- Callers: `CWorldClient::UpdateDayLight` 0x566680 (indoor) / 0x566BE7 (outdoor), once per game hour; `CTerrain::v6` 0x6CB216 every `+0x21C` ticks (with the stored ambient and the LIVE sun direction) when the budget is > 0.
- The sort vector uses `AlignedAlloc32_6CE120` / `PtrArray_SetSize_006CE890`; it is a function-static std::vector-like (guard `g_0x7C8948`).

### 2.2 `CTerrain::SetRelightBudget` 0x6C9290 -- `(this, int n)`
`+0x21C = n; if n < 0: +0x220 = -1; if +0x220 < n: +0x220 = n`. Called once from `CWorldClient::LoadZone` (0x567FFD) with `g_0x79BD44 / 66` = terrain `LightingFreq` (ms) / 66 ms-per-tick. Retail registry: 1000 -> 15 ticks (~1 s).

### 2.3 `CTerrain::TraceSunRay` 0x6C92C0 -- `uint __thiscall (CTerrain* this, float vertexPos[3])` -> 1 = the sun reaches the vertex, 0 = shadowed
Inputs: the vertex's own position (only z, `vertexPos[2]`, is read), the start cell (sector `+0x24C`, column `+0x250`, row `+0x254`), the ray data of 2.1.
```
A = |+0x244| (x step count), B = |+0x248| (y step count)          // number of x / y steps in total
sx = sign(+0x244), sy = sign(+0x248)                              // 0 counts as + unless the float slope has its sign bit set
slopeX = sx * (+0x234),  slopeY = sy * (+0x23C)                   // = |nz/n_axis| >= 0 when nz > 0
if slopeX < 0 or slopeY < 0:  return  (sun.+0xDC & 0x80000000)    // nz < 0 means the sun is BELOW the horizon: sun.dir.z > 0 -> sign bit 0 -> returns 0 = shadowed
z = vertexPos.z; err = 0; count = 0; cell = &sector.vertex[row*33 + col]
loop:
    if max(A,B) <= count: return 1                                 // reached the end: lit
    if (uint)z < (uint)cell.z: return 0                            // ray below the terrain: shadowed (float bits compared as unsigned!)
    if 2A - B >= err:                                              // Bresenham x step
        z += slopeX; col += sx; err += 2B
        if col == -1: col = 31, sector.x -= 1 ; else if col == 33: col = 1, sector.x += 1; else cell += sx*12  -> (no sector change)
        (on a sector change: GetSector(sx, sy, 1, 1); NULL -> return 1 (lit) ; cell = new sector vertex; count++; continue loop)   // NO y step in this iteration
    if A <= err or A <= B:                                         // y step (in the same iteration after an x step)
        z += slopeY; row += sy; err -= 2A
        row == -1 -> 31 / sector.y-1 ; row == 33 -> 1 / sector.y+1 ; else cell += sy * 0x18C
        (sector change as above: count++, continue)
    count++
```
- A sector holds vertices 0..32 in each axis; vertex 32 of a sector is vertex 0 of the next, hence the -1 -> 31 and 33 -> 1 wrap.
- Shadow test is on the VERTEX heights (layer 0), nothing else: no objects, no water.
- Sector not loaded / outside the map: the ray ends and the vertex counts as lit.
- **Behaviour as decompiled, UNCERTAIN until the rig confirms:** (a) an iteration can do an x step and a y step and BOTH add their slope, so for rays with both nx and ny non-zero the height rises by about `2 * k * nz / max(|nx|,|ny|)` over k iterations instead of `k * nz / max(...)`: the effective elevation is about twice the tangent of the real one, and shadows are about half as long as the geometry says. Pure x or y rays are exact. (b) `|n|` is clamped to >= 0.01 so a nearly axis-parallel sun can give one y step with a slope of up to 100*nz (the ray then leaps over everything). (c) the unsigned float compare mis-orders heights below 0.
- Range of the walk: at most `max(A,B) <= 95 * max(|nx|,|ny|)` iterations = 95 vertex units at most.
- Cost: O(95) per shadowed-test vertex, only for ground-layer vertices of a sector being (re)lit with the flag on.

### 2.4 `TerrainSector_LightVertexSun` 0x6C36B0 -- `(sector this, CLight* sun, float* pos, rec*, CTerrain*, int isWaterLayer)`
Writes `rec.+0x37..0x3F` (the cached sun colour). Algorithm (all colours float 0..1):
```
shadowTest = (isWaterLayer == 0) && (terrain.flags & 0x10)
amb  = terrain.+0x224..0x22C ;  base = rec.+0x43..0x4B ;  I = 1.0
if (sector.hasWater(+0x10) && !isWaterLayer):
    w = rec + 1089*0x54                      // the water-layer record of the same grid point (record +0x16554)
    if (w.material(+0x25) != 0xFFFF and rec.depth(+0x27) >= 0):               // sign bit of the depth clear
        k  = g_0x7C8908 * terrainMaterial[w.material].+0x14 * depth^2          // g_0x7C8908 = 0x3D888889 = 1/15
        amb = amb * max(0, 1 - k)
        I   = max(0, 1 - sun.+0x24 * sun.+0x24 * k)                           // UNCERTAIN: +0x24 is the sun object's position z, normally 0 -> I = 1
        base = per-channel max(w.base(+0x43..), rec.base)                      // = the water tint
if (shadowTest and TraceSunRay(terrain, pos) == 0):
    rec.sun = min(1, amb + base)                                               // shadowed: ambient + tint only
else:
    lit = ApplyDirectional(sun, I, base, rec.normal)                           // = min(1, base + max(0, -D.N) * I * sun.colour); if -D.N <= 0 -> = base
    rec.sun = max(amb, lit)                                                    // per channel
```
- `CLight::ApplyDirectional` 0x68D310: `t = -(D.N)`; if `t <= 0` out = in; else `out_c = min(1, in_c + t * I * sunColour_c)`. Only the upper clamp exists. Alpha component is not touched.
- The sun's own `intensity` input is only ever `I` above (1.0 on land): **the sun has no brightness knob besides its colour table.**
- The shadowed branch does not add the sun at all; the lit branch does not add the ambient to the sun (it takes the MAX), which is why the shadow edge is hard.

### 2.5 `TerrainSector_LightVertexDynamic` 0x6C31C0 -- `(sector this, float* pos, rec*, CTerrain*, int isWaterLayer)`
Writes DIFFUSE `rec.+0x11` and SPECULAR `rec.+0x15`.
```
c   = rec.+0x37..0x3F ;  glow = (0,0,0)
for each node in rec.+0x50 list (light L):
    v   = L.pos(+0x1C..) - pos ; d = |v| ; Lhat = v/d
    atten = 1
    if (!isWaterLayer and sector.hasWater and waterRec.material != 0xFFFF and rec.depth >= 0):
        atten = max(0, 1 - terrainMaterial[w.material].+0x14 * depth^2 * Lhat.z^2 * (1/15))        // light shining through the water column
    out = ApplyPointWrap(L, atten, in = (rec.base, 1), N = rec.normal, Lhat, d)
          // CLight::ApplyPointWrap 0x68D5A0:
          //   k = 1 - d*d*L.+0x104 ;  if k < 0: out = in
          //   t = N.Lhat ;  w = (t <= 0) ? t + 1 : 1.0                      // "wrap": full strength for any N.L >= 0, linear to 0 at N.L = -1
          //   out_c = min(1, in_c + w * k * atten * L.colour_c)
    if (L.flags & 0x40): glow = per-channel max(glow, out); sector.byte0 = 1
    else               : c    = per-channel max(c, out)
c = per-channel max(c, glow)
diffuse  = (rec.alpha(+0x4F) << 24) | round(min(1,c.r)*255) << 16 | round(min(1,c.g)*255) << 8 | round(min(1,c.b)*255)
edge     = CTerrain::GetEdgeFadeAlpha(terrain, pos)
if sector.byte0:  specular = (edge << 24) | (_ftol(glow.r*255) << 16) | (_ftol(glow.g*255) << 8) | _ftol(glow.b*255)
else:             specular = edge << 24
```
- The non-wrap `CLight::ApplyPoint` 0x68D450 (plain N.L) has NO callers (dead code).
- Point lights are never shadowed by anything (no occlusion test), and are attached only to vertices that were inside the light's radius when linked.
- `GetEdgeFadeAlpha` here receives the vertex position; the sector flag byte makes the glow RGB appear only after the first flag-0x40 light of the pass (all earlier vertices of the same pass have RGB 0 anyway).

### 2.6 `TerrainSector_Relight` 0x6C3A00 -- `(sector this, CLight* sun, CTerrain*, int dynamicOnly, x0, y0, x1, y1)`
- `byte0 = 0`; `_controlfp(0x300, 0x300)` (x87 precision control raised; restored at the end).
- `terrain.+0x24C = this`.
- If the sector has water: for rows `y0..y1`, columns `x0..x1` of layer 1 (records `(y+33) * 0xAD4 + x*0x54`, positions `(y+33)*0x18C + x*12`): skip vertices with `+0x25 == 0xFFFF`; `terrain.+0x254 = y; +0x250 = x`; if `!dynamicOnly` call LightVertexSun(isWater = 1) (never shadow-traced); then LightVertexDynamic(isWater = 1).
- Then the same for layer 0 (isWater = 0, the shadow trace may run). All ranges are inclusive.
- `flags |= 4` (lit). If `!dynamicOnly`: `+0x388 = -1`.
- Full relight (dynamicOnly = 0, range 0..32 x 0..32): `TerrainSector_EnsureState` 0x6C3DD0 (flag 4 wanted and not set), called from `GetSector` with `wanted >= 4`.

### 2.7 Scheduling helpers
- `TerrainSector_ScheduleRelight` 0x6C3E30 `(sector, delay)`: `+0x388 = delay` unless an earlier (smaller, non-negative) countdown already exists.
- `TerrainSector_TickRelight` 0x6C3E50 `(sector)`: if `+0x388 >= 0`: decrement; when it reaches <= 0: `+0x388 = -1` and clear flag 4. Called from `CTerrain::v6` for every loaded lit sector each tick.
- `CTerrain::v6` 0x6CB1E0 (per tick): periodic SetSunLight (countdown +0x220), TickRelight for all lit sectors, ambient sounds, `+0x218++`, wave phase, `TerrainSector_Animate` for visible sectors.

### 2.8 Dynamic point lights on the terrain
- `CTerrain::AddLight` 0x6CA5D0 `(light)`: refcount++; `PrepareLightRect` -> rect `{sx0, sy0, sx1, sy1, vx0, vy0, vx1, vy1}` of the light's bounding square `pos.xy +- radius(+0xE0)` (via `Terrain_LightRectToSectors` 0x6BF580 = `__ftol` x4 then `Terrain_RectToSectorRect` 0x6BF4A0: clamps to the map, vertex index = coordinate & 31, sector = coordinate >> 5, a 0 start on a non-first sector becomes 32 of the previous one); record `{light, rect}` stored in the hash +0x25C under the light id (+0x0C); `TerrainSector_LinkLight` on every sector of the rect that has geometry (`GetSector(.., 2, 0)`); then `RelightRect`.
- `CTerrain::RemoveLight` 0x6CA720: removes the record, `LinkLight(forceRemove)` over the stored rect, `RelightRect`, then `light->vt[4]()` (release).
- `CTerrain::MoveLight` 0x6CA830 `(light, delta)`: rect of the light extended in the direction of `delta` (`PrepareLightRect` with the delta: the positive-delta side of the max edge / the negative one of the min edge grows by delta); relinks every vertex of that union rect against the NEW position (`pos + delta`), relights it, recomputes the stored rect for the new position and restores the light's position (the caller applies the move afterwards). UNCERTAIN in the order of the two PrepareLightRect results (the output pointer is a stack argument the decompiler hid); intent clear.
- `CTerrain::RelinkLightsInSector` 0x6CA9C0 `(sector)`: called from BuildMesh; for every hash record whose sector rect contains the sector: LinkLight (so a sector built later picks up existing lights).
- `CTerrain::RelightRect` 0x6CAB50 `(rect)`: for every sector of the rect that is LIT (`GetSector(.., 4, 0)` - sectors without flag 4 are skipped, they will be fully relit later): `TerrainSector_Relight(sector, sun, terrain, dynamicOnly = 1, subrange)`; the first / last sector use the rect's vx/vy, the inner ones 0..32.
- `TerrainSector_LinkLight` 0x6CAC10 `(sector, light, pos*, rect*, forceRemove)`: for each vertex in the rect's sub-range for this sector (33-wide rows, record stride 0x54, position stride 12): search the vertex's list for `light`; if `forceRemove` or `|vertex - pos|^2 >= radius^2` -> unlink the node if present and return it to the pool; else if absent -> push a new node at the head (pool: chunks of 1000 x 16 bytes = 0x3E90, header `{freeCount, prevChunk, nextChunk, freeHead}`; free chunks `g_0x7C8840`, full chunks `g_0x7C8844`; an empty chunk is `operator delete`d). The test is 3D distance including height.
- `TerrainVertex_FreeLightLinks` 0x6C5150 `(rec)` / `LightLinkNode_Free` 0x6C5230 `(node)`: node return to the pool (same bookkeeping); the record array dtor 0x6C4690 calls the former for every record.
- Light creators (all call AddLight / MoveLight / RemoveLight): `ObjLight_Create` 0x511830 / `ObjLight_AddToTerrain` 0x511950 / `ObjLight_RemoveFromTerrain` 0x5119B0 (hero and quest-item lights, section 6), `CTorchObjectClientSpecific::SetLight` 0x52D410 + `v13_Start` 0x52D580 + `Stop` 0x52D610 (torches), `CEffectPointLight` 0x677D30.. (script / spell / map lights, section 6).

### 2.9 `CTerrain::GetEdgeFadeAlpha` 0x6CB020 -- `(this, float pos[2..]) -> byte`
If terrain flag 4: `W = g_0x79BD34` (= AppSettings `BorderFogDistance`, 2.0 default, 16.0 in the retail registry); `a = pos.x - W - 1`, `b = pos.y - W - 1`, `c = (sizeX - W - pos.x) - 1`, `d = (sizeY - W - pos.y) - 1`. If any is negative: keep only the negative parts (positive -> 0), `r = sqrt(a^2 + b^2 + c^2 + d^2)` (Euclidean over the corner too), `alpha = 255 - round(255 * min(r, W) / W)`. Else 255. Used for the terrain SPECULAR alpha and for every object (`CObject3DClientSpecific::Draw` passes it as the "alpha" of the lit draw unless the object's flag 0x800 is set) -> the map border fades out through the specular-alpha-as-fog path of the DLL.

---------------------------------------------------------------------------------------------------------------------------------

## 3. Details and consequences of the terrain sun maths

3.1 **UNCERTAIN: `I = 1 - sun.+0x24^2 * k`.** The code reads the sun object's +0x24 (CObject3D position z), not its direction z (+0xDC). The sun is never positioned (InitDirectional only sets the orientation), so this is probably 0 and the sun is NOT attenuated under water; only the ambient is. Rig: read `*(float*)(sun+0x24)`.

3.2 **Ambient is an absolute floor, not a multiplier**: land vertex = `max(ambient, sunTerm)`. At the gipat table midday ambient is (129,135,125)/255 = (0.51, 0.53, 0.49), the sun is white: a surface with `-D.N` = 0.5 already equals the ambient floor, steeper-than-60-degree surfaces are the only ones that get brighter.

3.3 The terrain relight cost per sector: 33*33 vertices x (LightVertexSun incl. up to 95 ray steps + LightVertexDynamic) x 2 layers when water. With the retail budget (15 ticks) **every lit sector is relit about once per second** (CTerrain::v6 calls SetSunLight every `+0x21C` ticks; there is no "nothing changed" test).

3.4 TraceSunRay start height is the vertex's own height; a vertex does not shadow itself because the first compare is `z < cell.z` with equal values.

3.5 Indoor ("cave") worlds: the sun direction is fixed to (0.5, 0.5, -0.7071) (see 5.3) and the ground trace uses it like any other.

---------------------------------------------------------------------------------------------------------------------------------

## 4. How the terrain colours reach the screen

`CTerrain::RenderOpaque` 0x6C6230 (passes 0..count+1) and `RenderWater` 0x6C6330 (passes count+2..2*count+3) push the terrain matrix on the context's world / view stacks and call `CTerrain::RenderSectors` 0x6C6460 `(ctx, firstPass, lastPass)`:
1. for every visible sector (rows +0xAA4.. with column ranges): `GetSector(sx, sy, 4, 1)` -- **this is where a sector with flag 4 clear is fully relit** (EnsureState -> TerrainSector_Relight) and where a not yet built sector gets its mesh -- then `SelectSectorLod` (centre distance to the camera: `< g_0x79BD2C` LOD 0, `< g_0x79BD30` LOD 1, else LOD 2; AppSettings `LOD1` / `LOD2`, default 33 / 66, retail registry 90 / 130) and `TerrainSector_CullFrustum`;
2. `TerrainSector_UpdateLodSeams` + `TerrainSector_TransformVertices` 0x6BFC80 (17 x 17 vertices per visible quarter -> CD3DLibrary pipeline `ProjectVertices`; result x, y, z, rhw + clip byte written back into the records);
3. per texture pass: `ctx->vt[11](0, texture[pass % (count+2)])`, then `TerrainSector_Draw` 0x6BFF40.

`TerrainSector_Draw` builds, per quarter, a 32-byte vertex array: `[x y z rhw] = record +0x00..0x0F`, `[diffuse, specular] = record +0x11..0x18` (8 bytes in one copy), `[u v]` = the strip triplet's uv. Indices per LOD (9 vertices / 8 triangles per tile at LOD 0, 6/4 at LOD 1, 4/2 at LOD 2, 7-triangle seam variants). For clipped quarters `pipeline vt[37]` clips and the vertices are compacted. Then `pipeline vt[34](vertices, n)` (perspective divide / viewport), `SetRenderState(0x1D = SPECULARENABLE, 1)`, `ctx->vt[12]` = `I3DFigureImpl::DrawIndexedTriangles` 0x501BB0 (which first calls `pipeline vt[35]` when the device's +0x158 "fog" flag is set, then `DrawIndexedPrimitive(TRIANGLELIST, FVF 0x1C4)`), `SPECULARENABLE 0`.

- **FVF 0x1C4 = D3DFVF_XYZRHW | DIFFUSE | SPECULAR | TEX1**: the diffuse colour (with its alpha: water material alpha for the water pass) modulates the texture; the specular RGB is added (night glow); the specular ALPHA is the vertex fog factor (`vt[35]` `0x1000C850`: `depth = k1 / (z*k2 - k3)`; if `depth >= near`: `f = min(255, (depth-near) * invRange255)`; `specAlpha = min(specAlpha, 255 - f)`), combined with the map-edge alpha.
- Fog range: `pipeline vt[5]` (`0x1000F150`): near, far, `+0x3C = c/(far-near)`; set from `UpdateDayLight` (section 5) and InitRenderer.
- Nothing about terrain brightness is done on the GPU: the D3D device never sees a light.

---------------------------------------------------------------------------------------------------------------------------------

## 5. Day / night

### 5.1 Time
- Server `CWorld`: `+0x1C` = time offset, `+0x20` = hours per tick = `(1 / f) / 15` for a time-scale `f` (`CWorld::SetTimeScale` 0x55FB50; `f == 0` -> 0, `f < 0` -> `g_0x79BE5C` = AppSettings `DefaultTimeScale`, 60 in the retail registry); `CWorld::SetTime(t)` 0x55FB30: `+0x1C = t - clock`.
- Hour (client and server): `hour = fmod(tick * +0x20 + +0x1C, 24.0)` with `tick = world +0x64` (the `fld [0x73D108]` = 24.0 and `call 0x6E95AA` = `_CIfmod` in `UpdateDayLight`; Ghidra misnames 0x6E95AA `_CIlog_like`).
- Client time sync: opcode 0x71 (server `ReplicateToPlayer` flag 4 -> `CPlayerServer::SendMsg71(hour, rate)`); the client handler (code at 0x6697B0, NOT a Ghidra function) reads `{float hour, float rate}`, calls `CWorld::SetTimeScale(rate)`, `CWorld::SetTime(hour)` and `CWorldClient::UpdateDayLight`. `CWorldServer::BroadcastGameTime` 0x58D280 additionally sends the named value "gtime".
- **`CWorldServer::SetLighting` 0x58EE20 is MISNAMED**: it is the script command `SetWind` (id 0x1E, 4 floats) / the `.mob` header chunk: it stores a wind vec3 + strength in CWorld +0x24..+0x30 and flags every player with 8; opcode 0x72 (handler code at 0x669800, 0x564190 `CWorldClient::SetWind`) calls `CTerrain::SetWind(dir, strength)` 0x6C7EB0. It has nothing to do with light. (Script `SetBackGroundColor(r,g,b)`, id 0x1F, sets the renderer clear colour through `ColorObj_SetRGB` on the render globals.)

### 5.2 The table file: `LoadDayLightTable` 0x563930 `(this = CWorldClient, const char* worldName)`
Path: `<DAT_007AF460 game root>` + `"config\"` + `"Lights"` + (`"Cave"` when indoor) + `<world name, e.g. "gipat">` + `".ini"`  (retail files: `config/lightsgipat.ini`, `lightsingos.ini`, `lightssuslanger.ini`, `lightscavegipat.ini`, `lightscaveingos.ini`, `lightscavesuslanger.ini`). INI sections and the tables they fill (24 entries x 4 floats = 0x180 bytes each):
| section | table | meaning |
|---|---|---|
| `[sunlight]` | CWorldClient +0x22C + h*0x10 | sun colour (also the colour of the light object) |
| `[ambient]` | +0x3AC + h*0x10 | ambient colour |
| `[sky]` | +0x52C + h*0x10 | sky / fog colour |
Keys `timeNN = r, g, b` (0..255, bytes); the hour is `atoi(key + 4, 2 chars)`; value = byte * 0.003921569; 4th component = 1.0. Between two listed hours the loader fills the intermediate hours by linear interpolation (the retail files list all 24). Example (gipat): sunlight 63,93,157 (00h) -> 255,140,104 (04h) -> 255,248,207 (06h) -> 255,255,255 (07h..17h) -> 255,248,207 (18h) -> 255,123,82 (20h) -> 92,122,165 (22h); ambient 54,83,147 (night) .. 129,135,125 (06h..18h); sky 0,0,118 (night) .. 46,181,217 (day).

### 5.3 `CWorldClient::UpdateDayLight` 0x566360 -- `uint __fastcall (CWorldClient* this)` (called every frame from `CWorldClient::Render` 0x569E58, from `LoadZone`, and from the 0x71 handler); returns 1 when the terrain was re-lit
- Early out (returns 1) when the render globals' `+4 & 1` (renderer active) is clear.
- `hour` as in 5.1. State kept: `g_0x78FF38` (last hour-integer at which the terrain was refreshed, -1 at LoadZone and when the clock wraps).
- **Fog / view range** (outdoor): `near = lerp` of `g_0x79BED0` (night, AppSettings `FogNightStartDistance`, default 50) and `g_0x79BED4` (day, `FogDayStartDistance`, default 90): night for `h >= 22` or `h <= 2`; day for `6 <= h <= 18`; `h in (2,6)`: `near = night + (day - night) * (h-2)/4`; `h in (18,22)`: `near = day - (day - night) * (h-18)/4`. `renderGlobals.+8->+0xC (pipeline) vt[5](near, g_0x79BE54 = AppSettings FarClipDistance, default 100)`. (Indoor: `near = g_0x79BED4` always.)
- **Sun direction (outdoor)**:
  - elevation `e(h)` in degrees: `h < 4`: `30 + 45*(4-h)/4`; `4 <= h <= 20`: `x = |h-12|/16`, `e = (2 - 2x)*30 = 60 - 3.75*|h-12|`; `h > 20`: `30 + 45*(h-20)/4`. (75 deg at 00h, 30 at 04h, 60 at 12h, 30 at 20h, 75 at 24h.)
  - azimuth `az = (h*0.0416667 + h*0.0416667) * pi = h/12 * pi`.
  - **D = (cos az * cos e, sin az * cos e, -sin e)** (unit, written to the sun light +0xD4/+0xD8/+0xDC). The sun is therefore ALWAYS above the horizon (30..75 deg); at night only the colour tables are dark. `-D` points at the sun.
  Sample (D): 00h (0.259, 0, -0.966); 06h (0, 0.793, -0.609); 12h (-0.5, 0, -0.866); 18h (0, -0.793, -0.609); 22h (0.527, -0.304, -0.793).
  - Indoor (`this+0x6E0 == 1`): D = (0.5, 0.5, -0.70710677) constant, and the colours are the hour-0 entries; fog near = daytime value.
- **Colours** (outdoor): `i = (int)hour`, `f = frac(hour)`, `j = (i+1) % 24`; `sun = lerp(tab[+0x22C + i*0x10], tab[... j], f)` -> `this +0x6CC/+0x6D0/+0x6D4`; ambient `= lerp(tab[+0x3AC ..])` -> `this +0x6AC/+0x6B0/+0x6B4`, **or `sun * 0.8` when the ambient table entry at hour i is (0,0,0)**; ambient is copied to `+0x6BC..+0x6C8` (for the sky); fog / sky `= lerp(tab[+0x52C ..])`.
- **Applied to the engine**: `CFogParams::SetObjectAndParams(render globals, sunLight, ambR, ambG, ambB)` 0x500800 with `sunLight = renderGlobals.+0x1C` after writing `sun.+0x98/+0x9C/+0xA0 = sun colour` and `sun.+0xD4/+0xD8/+0xDC = D` (so the ONE sun CLight is updated every frame); it re-registers the sun with the DLL pipeline (`pipeline vt[2]` = `TLPipeline::SetSunLight` 0x10001F20 = refcounted pointer stored at pipeline +4) and calls `I3DFigureImpl::SetAmbientColor` (vt slot 7, `CFogParams::SetColor` 0x500740): stores the D3DCOLOR `0xFF<<24 | R<<16 | G<<8 | B` (ambient * 255 rounded) at render globals +0x18 and forwards the three floats to `pipeline vt[3]` (`0x1000F1A0`: pipeline +0x1C/+0x20/+0x24 = ambient floor, +0x28 = 0). **The fog colour** (sky table * 255 as 0xFFRRGGBB) is stored at render globals +0x14 and sent through slot 0 (`I3DFigureImpl::SetFogColor`, `SetRenderState(0x22 FOGCOLOR)`). `SkyHolder_Rebuild` 0x4D9DE0 (+0x1AC) receives sun / ambient / sky colours and the hour.
- **Terrain refresh**: once the integer hour changed (`hour - g_0x78FF38 >= 1`): `g_0x78FF38 = ceil(hour)` and `CTerrain::SetSunLight(terrain, sun, &this->+0x6AC)` -> return 1. (`LoadZone` sets `g_0x78FF38 = -1.0` first, so the first call after a load always refreshes.)
- Also: `Terrain_DayTimeName` 0x6CBC00 -> "day" (6..18 h), "morning" (2..6), "evening" (18..22), else "night" for the ambient sound names; `CWorld::IsNight` 0x55FC10 (false for [6, 22)); `CWorld::NightFactor` 0x55FC50 (0 by day, 1 before 8 h, (h-20)/4 after 20 h; used by `CWorldServer::UpdateEnvironment`).

### 5.4 What the cycle exposes for a replacement (per frame)
| item | where |
|---|---|
| game hour (float 0..24) | `fmod(tick * world+0x20 + world+0x1C, 24)`, tick = `CWorldClient +0x64`; or recompute from the 0x71 message |
| **sun direction D** (travel direction; unit) | sun light `+0xD4/+0xD8/+0xDC`; sun = `*(CLight**)(0x7AF060 + 0x1C)` = `g_0x7AF07C`; elevation 30..75 deg, never below the horizon |
| sun colour | sun light `+0x98/+0x9C/+0xA0`; also `CWorldClient +0x6CC/+0x6D0/+0x6D4` |
| ambient colour | `CWorldClient +0x6AC/+0x6B0/+0x6B4` (also `+0x6BC..`); terrain `+0x224..`; render globals `+0x18` (D3DCOLOR); pipeline `+0x1C/+0x20/+0x24` (floats) |
| sky / fog colour | render globals `+0x14` (D3DCOLOR 0xFFRRGGBB); table value before rounding is not kept |
| fog near / far | near from the 5.3 blend, far = `g_0x79BE54`; pipeline `+0x34 near, +0x38 far, +0x3C scale` |
| tables | `CWorldClient +0x22C / +0x3AC / +0x52C` (24 x rgba floats) |
| indoor flag | `CWorldClient +0x6E0 == 1` |
| objects' lighting intensity | `g_0x79BE9C` = AppSettings `ObjectsLightingCoeff` (retail 2.0) |
No shadow-specific "darkness" or "night shadow strength" exists; the shadow darkness of units / objects is a property of the shadow blend, not of the day cycle.

---------------------------------------------------------------------------------------------------------------------------------

## 6. Point lights: creators, manager, descriptors

- **CLightManager** (`DAT_007AF748`, ctor 0x68D850, vtable vt_CLightManager, a `CBaseManager`): `CreateByKind` 0x68DA40 slot 14 makes a 0x134-byte `CLight` for kind 0x2E or 0x31, anything else is a no-op; `vt[23]` = `RegisterInstant` (CBaseManager::RegisterInstant then `flags &= ~0x80`); the creators call `(*DAT_007af748)->vt[0x5c/4](kind, -1)`. `CObject3DClientSpecific::Draw` iterates the whole manager (`ManagerIter`) to find the lights near an object. The manager also owns a light-id list at `+0xD4` (sentinel `g_0x79B228`) that `CMapObjectClientSpecific::v19` appends to.
- **CLight methods** (all with `this` = CLight): `InitPositional` 0x68D010 `(colour3*, pos3*)`: `+0x94 = 1`, colour, `+0xC8` and `+0x1C` = pos, flags |= 8. `InitDirectional` 0x68D0A0 `(colour3*, dir3*)`: `+0x94 = 3`, colour, `+0xD4` = dir, orients along it (`CObject3D::LookAtPlanar`), flags |= 8; called only by `I3DFigureImpl::InitRenderer` (the sun). `PrecomputeMaterialTerms` 0x68D280 `(material*, intensity)`: see 1.5, only called by `CFigureClientSpecific::RenderLit`. `ApplyDirectional` 0x68D310 (terrain sun, section 2.4), `ApplyPoint` 0x68D450 (dead), `ApplyPointWrap` 0x68D5A0 (terrain points, 2.5). `LuminanceAt` 0x68D730 `(pos*)`: for kind != 0x31 `0.3 R + 0.6 G + 0.1 B` of the colour; for kind 0x31: `(1 - d^2 * k) * lum` when `d^2 < radius^2` (+0x100) else 0 (used for the print tint and mirrored inline in the unit-shadow code).
- **The sun** (created in `InitRenderer` 0x500B70): kind 0x2E, colour (1,1,1), D = (5, 5, -8), `+0xE0 = 1,000,000`, `+0x100 = 1e12`, `+0x104 = 1e-12`; stored in render globals `+0x1C` (`RcObj_Set1C`); ambient initialised to `0xFF323232`. From the first frame `UpdateDayLight` rewrites colour and direction.
- **Hero light**: `CUnitClientSpecific::v18_SpecificOffset` 0x534140 -> `ObjLight_Create(unit +0x170 holder, colour = &g_0x79BEA0 (Hero Light R/G/B /255), radius = g_0x79BEAC (Hero Light Radius), flag 0)`: AppSettings `Hero Light R/G/B/Radius` (retail registry 216 / 216 / 116, radius 5). **Quest-item light**: `CMapObjectClientSpecific::v19` 0x511A00 (arg 1 creates / enables, 2 removes): colour `g_0x79BEB0..` (Quest Light R/G/B: 120 / 72 / 120, radius 5) with flag 1 -> light flag 0x40 (night glow). `ObjLight_Create` 0x511830 `(holder, colour*, radius, flag)`: removes the old light, makes a kind-0x31 light via the manager, `InitPositional(colour, ownerPos)`, `pos.z = owner.z + 2.0`, radius, `flags |= 0x580` (`| 0x40` with the flag), `ObjLight_AddToTerrain`.
- **Torch objects**: `CTorchObjectClientSpecific::SetLight` 0x52D410 `(offset, b, colour, radius)`: light at owner pos + offset, `InitPositional`, radius, `CTerrain::AddLight`; `v13_Start` 0x52D580 clears flag 0x80 and AddLights it; `Stop` 0x52D610 sets 0x80 and removes. Colour / radius from `CTorchDesc` (`+0x8C` intensity, `+0x90` offset).
- **Effect lights** (`CEffectPointLight` kind 0x4B, 0x677D30..): `+0x14C` colour, `+0x158` radius (negative = flag 0x400 on the light), `+0x15C` the CLight, `+0x160` extra light flags. `Activate(0)` creates the CLight (kind 0x31), `InitPositional(colour, pos)`, radius = |+0x158|, flags |= +0x160, `AddLight`, moving effects get flag 0x100; later `Activate(!= 0)` updates the colour and, on a radius change, Remove/Add, else `MoveLight(delta)`. `v6` (per tick) integrates the velocity and `MoveLight`s; every 16th tick (`g_0x7AFFC4 & 0xF == 0`) it does a full Remove + Add to resync. Delta-coded over the network (`ReadDelta` 0x678520 / `WriteDelta`).
  - script: `GSLights_Create` 0x4BD6A0 `(id, x, y, z, r, g, b, radius)` makes a 0x4B effect, colour = bytes / 255, flags 0 (no 0x40 / 0x800); `GSLights_MoveTo` 0x4BD820 sets the velocity `(target - pos) / steps`; `GSLights_Remove` 0x4BD920.
  - map: `CLightDesc` (kind 2, vtable 0x73C788, `.mob` chunks 0xAA02 radius +0x64 (default 10.0), AA03 name +0x3C, AA04 pos +0x20, AA05 id, AA06 byte +0x60, AA07 colour +0x54 (default 1,1,1), AA08 +0x40); `Spawn` 0x46DD70 creates the effect via `CWorldServer::CreateObjectFromDesc` ("light" / "efcu0"), then colour / radius / position are copied into the effect; flags 0 (static light).
  - spells: `CSpellEffect::CreatePointLight` 0x67F7C0 (13 callers in OnStart / OnHit) makes a 0x4B effect with flags 0x840 (night glow + x10 weight in the unit-shadow direction) and a velocity; colour and radius come from the spell record (`CSpell +0x64/+0x68/+0x6C` colour, `+0x70` radius via 0x68BA20; UNCERTAIN labels, read from the call sites).
  - `CLightning::RenderGlow` 0x467590 creates no light (particle quads only).
- **Settings**: `Terrain Settings\EnableDynamicLights` (g_0x79BD40) is read and stored but nothing reads the global: inert (UNCERTAIN: an access through the settings object pointer cannot be excluded, none was found). Lights always work.

---------------------------------------------------------------------------------------------------------------------------------

## 7. Units and objects: the lit draw

Chain per frame: `CObject3DClientSpecific::Draw` 0x51B7E0 -> `I3DFigureImpl::DrawFigureLit` 0x501D40 (vt 0x73D93C slot 13) -> `CFigureClientSpecific::RenderLit` 0x5A7A70 -> `TLPipeline` kernel (3DfpFPU.dll) -> `CRenderDevice::DrawMeshBatch` 0x4E9010 (or `DrawQuadBatchClipped` 0x4E9A50 with the blend textures).

1. **Light gathering** (`Draw`): all lights of the CLightManager except the sun (`light != ctx+0x1C`) whose centre is within `radius(+0xE0) + 10` of the object centre (`+0x1C..+0x24`) and which are not detached (flag 0x80) -> dword list. A light with flag 0x100 clears the object's cached flag 0x400. `edgeAlpha = GetEdgeFadeAlpha(terrain, objectPos)` unless object flag 0x800.
2. **Cache**: a part's flag 0x10 (`RenderLit` sets it after lighting) means "colours are up to date": `Draw` clears it for every part unless the object flag 0x400 is set (set when all parts report 0x10 and no light is moving, with `+0xEC = timeGetTime`); `ClassifyCellObjects` 0x56A990 only re-submits such objects after `g_0x79BD24` ms (AppSettings `Shadow Settings\LightingFreq`, retail 10000). So a static unit in static light recomputes its vertex lighting only when a light moves or at that period.
3. `RenderLit` (when part flags 0x100 / 0x10 are clear): takes the inverse of the top of the context's world matrix stack, writes every light's model-space position into `light +0x28..+0x30`, calls `PrecomputeMaterialTerms(light, material, intensity = g_0x79BE9C)` for each light, and for the sun writes `-D` in model space into `sun +0x108/+0x10C/+0x110`, then `PrecomputeMaterialTerms(sun, ...)` and `pipeline vt[2](sun)`. Then, if the figure has no "lighter" (`animation system +0xF0 == 0`): **`pipeline vt[40]( positions=fig+0x9C, normals=fig+0xA4, outColours=fig+0x138, indexPairs=fig+0xBC, count=fig+0xC0, lights, nLights, &material.emissive )`** with `material.emissive` = material `+0x50/+0x54/+0x58`. Figures with a lighter object delegate to its virtual (name, lights, params, ambient, colour arrays) - UNCERTAIN, not decompiled here. "crown" parts (named, flora special light g_0x79BD28 = AppSettings `FloraSpecialLight`) get every colour pulled 60 % towards the average colour of the part. Unless the material flag 0x10: the second colours (SPECULAR array fig+0x148) are filled with `edgeAlpha << 24`.
4. **The kernel `TLPipeline` slot 40 (dll 0x1000D910)**, inputs in structure-of-arrays blocks of 4 (`x[4], y[4], z[4], pad[4]` = 0x40 bytes; element i at `block(i>>2) + (i&3)*4`), `idx[v] = {ushort posIndex, ushort normalIndex}`:
```
amb = pipeline.+0x1C..0x24 (set by SetAmbientColor)           // floor
for v in 0 .. count-1:
    N = normals[idx[v].n] ;  P = positions[idx[v].p]
    d   = sun.+0x108*N.x + sun.+0x10C*N.y + sun.+0x110*N.z       // = N . (-D) in model space
    c   = max(amb, d * sun.diffuse(+0x114..0x11C))                // per channel; d may be negative -> the floor wins
    for each light j in lights (never the sun):
        V = L_j.+0x28.. - P ;  d2 = |V|^2 ;  att = 1 - L_j.+0x104 * d2
        if att >= 0:  c = max(c, ((N . V/|V|) * att) * L_j.diffuse(+0x114..0x11C))      // per channel
    out[v] = ARGB( round(sun.+0x120 * 255),  round(min(1, c.r + emissive.r) * 255), ... g, b )
```
   `sun.diffuse = intensity * material.diffuse(+0x20..) * sun.colour`, `L.diffuse` likewise with the light's colour. **MAX, not sum** (like the terrain), the ambient is a floor, the emissive is added at the end, no shadowing, no distance falloff for the sun, the point-light falloff `1 - d^2/r^2` is in MODEL space (a scaled unit sees a scaled radius: UNCERTAIN). `|V| = 0` divides by zero. Alpha = material alpha.
   Related kernels in the same vtable (not called from RenderLit's non-lighter path; they are the specular variants): slot 41 `0x1000DEF0` (specular only, takes a viewer position and a power), slot 42 `0x1000E4F0` (diffuse + specular, writes both arrays), slots 43 / 44 `0x1000EB00` / `0x1000EDF0` (siblings; not read). Which is used when AppSettings `Specular` is on is not visible (UNCERTAIN); the vtable is filled at DLL init and slot 40 may be replaced there.
5. The pipeline object: `GetTLPipeline` (export 0x1000F200) returns `&DAT_100204C0`, a C++ object with vtable `0x1001F220`; `CD3DLibrary::Load` 0x4F0B90 (called from `I3DFigureImpl::LoadLibraries` 0x500540) stores it at CD3DLibrary +0x0C and the HMODULE at +0x10; the render device keeps the CD3DLibrary at `device +0xAC`. Slots used by this area: 1 viewport scale, 2 SetSunLight, 3 SetAmbient, 4 SetMatrix, 5 SetFogRange, 34 project, 35 fog-to-specular-alpha, 37 clip, 40 light.
6. Static objects (buildings, props, flora) take the same path (they are CObject3DClientSpecific too); there is no pre-baked vertex light on any object.

---------------------------------------------------------------------------------------------------------------------------------

## 8. The "lightmap pages L00 / L01"
- `CTerrain::LoadTextures` 0x6C5AA0 `(count)` builds `count + 2` entries: for `i < count`, the texture name `"%s%3.3i"` (stem + number) and, for `i = count, count+1`, `"%sL%2.2i"` + `".mmp"` = `<map>L00.mmp`, `<map>L01.mmp`. For the two page entries it first asks the reader (`vt[21]`) whether the file exists: **if it does not, the arrays are trimmed back to `count` entries and the function returns 1 (success)**. +0xAE4 counts the pages that exist (`field_0x28 + 0x1C` of the terrain; the increment is in the loop).
- A tile id (the 14-bit tile word of the `.sec`) selects its texture as `id / (tilesPerTexture^2)`; if that is `>= textureCount` (sector +0x20) the tile is in the page area: `page = ((id - count*sq) >> 3) + count` (8 tiles per page). `CTerrain::GetTileUVs` 0x6C53C0 returns the ground-texture UV table `+0x1C8[rotation]` or, when `textureIndex mod (count+2)` is one of the two pages, the lightmap table `+0x1D8[rotation]`; `Terrain_BuildTileUVs` 0x6C7940 with `isLightmap = 1` makes every page tile a FULL-HEIGHT vertical strip of width `1/tilesPerRow` (v from 0 to 1, no row offset).
- The pages are drawn like any other pass (`RenderOpaque` draws passes `0 .. count+1`), lit by the same per-vertex colours.
- **No retail archive has them**: `res/textures.res` (1786 entries) of the western install contains no name matching `L\d\d` (scan of all `.res` / `.mpr` of the test install also ran, see the open questions). So in the stock game the pages are an unused feature: they are neither a baked light nor a shadow source; objects (houses etc.) have no shadow on the terrain except the dynamic unit-shadow textures (other areas).
- Terrain flag/UV data used only by them: tables `+0x1D8`. A replacement can ignore them.

---------------------------------------------------------------------------------------------------------------------------------

## 9. Settings (stored in `AppSettings` at g_0x79BC70; registry `HKCU\...\terrain settings` etc. via `AppSettings::ReadFromRegistry` 0x45B210 (caller `main` 0x456931), or `ReadFromIni` 0x459100; writers 0x45A380 / 0x45C560; defaults `SetDefaults` 0x458DA0)
| key (section) | AppSettings off / global | default | retail registry | used by |
|---|---|---|---|---|
| `LOD1`, `LOD2` (Terrain) | +0xBC / +0xC0 = 0x79BD2C / 0x79BD30 | 33.0, 66.0 | 90, 130 | SelectSectorLod |
| `BorderFogDistance` (Terrain) | +0xC4 = 0x79BD34 | 2.0 | 16.0 | GetEdgeFadeAlpha (also set by menus: `SetGlobal_0079BD34_578D70`) |
| `EnableWaterWaves` | +0xC8 = 0x79BD38 | 1 | 1 | LoadZone: clears terrain flag 1 when 0 |
| **`EnableSelfShadowing`** | +0xCC = 0x79BD3C | 1 | **0** | LoadZone: clears terrain flag 0x10 when 0 -> no TraceSunRay |
| `EnableDynamicLights` | +0xD0 = 0x79BD40 | 1 | 1 | **nothing** |
| `LightingFreq` (Terrain) | +0xD4 = 0x79BD44 | 1 | 1000 | LoadZone -> SetRelightBudget(value / 66) |
| `ShadowingFreq` | +0xD8 = 0x79BD48 | 1 | 1000 / 60000 | **nothing** |
| `EnableFootprints` / `Bloodprints` / `Fireprints` | +0xDC / +0xE0 / +0xE4 = 0x79BD4C / 50 / 54 | 1 | 1 | AddTerrainPrint 2 / 1 / 3 |
| `EnableBloodprintsRelight` | +0xE8 = 0x79BD58 | 0 | 0 | CWorldClient::v6: re-tint the prints |
| `LightingFreq` (Shadow) | +0xB4 = 0x79BD24 | 0 | 10000 | object light cache period (ClassifyCellObjects), print tint period |
| `FloraSpecialLight` (Shadow) | +0xB8 = 0x79BD28 | 1 | 0 | RenderLit crown-part flattening |
| `ObjectsLightingCoeff` (Game Specific) | +0x22C = 0x79BE9C | 0 | 2.0 | intensity of every PrecomputeMaterialTerms |
| `Hero Light R/G/B/Radius` | +0x230.. = 0x79BEA0..AC | (1.0, 0.9255, 0.6667, 0.7843 etc. in SetDefaults) | 216,216,116 / 5 | hero light |
| `Quest Light R/G/B/Radius` | +0x240.. = 0x79BEB0..BC | | 120,72,120 / 5 | quest-item light |
| `FogNightStartDistance` / `FogDayStartDistance` | +0x260 / +0x264 = 0x79BED0 / 0x79BED4 | 50 / 90 | 50 / 90 | UpdateDayLight |
| `FarClipDistance` | +0x1E4 = 0x79BE54 | 100 | 100 | fog far |
| `DefaultWindForce` / `DefaultTimeScale` | +0x1E8 / +0x1EC = 0x79BE58 / 0x79BE5C | 0.4 / 6 | 0.4 / 60 | wind strength / CWorld time scale |
(The order and offsets were checked against the defaults in `SetDefaults` and against the retail registry values; the shadow keys `ShadowQuality` +0x9C ... `OtherShadow` +0xB0 belong to the shadow areas.)

---------------------------------------------------------------------------------------------------------------------------------

## 10. Data flow per frame / per tick
```
CWorldClient::Render (every frame)
  -> UpdateDayLight: hour; sun CLight colour/direction; ambient; fog; sky; once per game hour: CTerrain::SetSunLight
  -> terrain: RenderOpaque / RenderWater -> RenderSectors
       GetSector(.., 4, 1): sector without flag 4 -> TerrainSector_Relight(full)  [LightVertexSun (+TraceSunRay) + LightVertexDynamic, layer 1 then 0]
       TransformVertices (pipeline ProjectVertices) -> TerrainSector_Draw (diffuse +0x11, specular +0x15, FVF 0x1C4)
  -> objects: CObject3DClientSpecific::Draw: light list -> RenderLit -> DLL light kernel -> DrawMeshBatch
CWorldClient::v6 / CTerrain::v6 (every tick)
  -> relight countdowns (TickRelight), periodic SetSunLight (every LightingFreq/66 ticks), moving lights (MoveLight), print tint
light events (any tick): CTerrain::AddLight / MoveLight / RemoveLight -> LinkLight + RelightRect(dynamicOnly) on lit sectors
network: opcode 0x71 {hour, rate} -> SetTimeScale + SetTime + UpdateDayLight; opcode 0x72 = wind
```

---------------------------------------------------------------------------------------------------------------------------------

## 11. What the stock game does (statement requested) and what a replacement must reproduce / may change

### 11.1 Stock behaviour by pair
- **terrain on terrain**: only when `EnableSelfShadowing` = 1 (retail registry 0, the code default 1): binary sun-shadow per vertex (ray march on vertex heights), baked into the vertex colour at relight time; hard edges at vertex resolution; refreshed hourly (and every LightingFreq if set). No soft edge, no bias control.
- **object on terrain**: nothing in the vertex lighting. Only the projected shadow textures of the shadow code (other areas). Static objects and houses do not enter TraceSunRay.
- **terrain on object**: nothing. Objects are lit from the sun by `N.(-D)` with an ambient floor and never test the terrain (a unit in a gorge is lit like one on the hill-top).
- **object on object**: nothing in the lighting (the receiver-mesh shadows of the shadow code aside).
- **unit on anything**: nothing in the lighting; only the shadow-texture system. The point lights a unit carries (hero light, torches...) light terrain and objects but cast no shadows.
- **point lights**: never shadowed by anything.

### 11.2 To reproduce
1. The sun path of 5.3 (direction, colours, ambient `0.8*sun` fallback) and the tables, so that the mod's lighting matches the stock look: terrain `max(ambient, N.(-D)*sun)`, objects `emissive + max(ambient, ...)`, point lights `1 - d^2/r^2` and the MAX blend.
2. The specular-alpha-as-fog contract (diffuse alpha = material alpha, specular alpha = min(edge fade, fog)).
3. Hero / quest / torch / spell / script / map lights and their flags (0x40 glow, 0x100 moving, 0x400, 0x800, 0x80).
4. If the terrain shadow is replaced: it must produce the same `rec.+0x37` contract (a colour per vertex), or the draw path must be replaced as a whole.

### 11.3 May change
- The ray march (fix the double-slope behaviour, soften, use real depth / shadow maps), the relight cadence (1 Hz full relight is wasteful), the sector relight order, the water attenuation, the per-vertex binary shadow resolution.
- Everything in the unit kernel except its inputs (sun, ambient floor, lights): a pixel-shader path can compute the same terms per pixel and add real shadows.

---------------------------------------------------------------------------------------------------------------------------------

## 12. Open questions (and how to settle them on the live rig)
1. Sun object `+0x24`: read `*(float*)(sunPtr + 0x24)` (sunPtr = `*(DWORD*)0x7AF07C`). Settles 3.1.
2. Does the sun CLight's `+0xD4..` really change with the hour in the rig? (shadows.md observed a fixed (-0.23, 0.30, 0.93) for the UNIT shadow at every hour; the code says the unit-shadow direction sums the LIVE sun direction weighted by luminance, so the observation needs an explanation: the time scale was 0 / the hour fixed, or a nearby light dominated.) Read `+0xD4..+0xDC` at two hours.
3. TraceSunRay double slope (2.3): compare the game's shadowed-vertex map (`rec.+0x37` vs ambient, flag 0x10 forced on) with a reference ray caster for a 45-degree-azimuth sun on a plateau. If the shadow is about half the geometric length, the decompile is right.
4. qsort comparator 0x6C8E90 (2.1): break on it and look at what `esp+4/+8` point at (sector** or sector*).
5. `MoveLight`'s two PrepareLightRect output targets (2.8).
6. Which TLPipeline light kernel runs for lit figures (slot 40 only, or 41 / 42 when `Specular` is on): breakpoint 0x1000D910 / 0x1000DEF0 / 0x1000E4F0 in the rig, or read pipeline vtable slots 40..42 at runtime.
7. The "lighter" branch of RenderLit (figures with an animation-system `+0xF0` object): not decompiled in this pass.
8. Lightmap pages: confirm no map of the mod / HD Lands ships `<map>L00.mmp` (resource scan of all archives in the repo was started; none found in `textures.res`).
9. Per-vertex spell light colours and radii: dump the spell records `+0x64..+0x70`.
10. `EnableDynamicLights` / `ShadowingFreq`: write a different value into `0x79BD40` / `0x79BD48` and see whether anything changes (hardware access-breakpoint on the globals).
11. The effective use of the 4th component of the ambient (`+0x230`, `+0x6B8`, `+0x6C8`): copied around, never read in this area.

## 13. Found elsewhere (not followed)
- Unit-shadow light direction composition (sun + lights, 20-degree floor): `CObject3DClientSpecific::Render` 0x51CE60 (lines ~100-270); `g_0x7AF230..238` are three zero floats (static init `0x51A2A0`), only the "light exactly on the object" fallback.
- Shadow receiver mesh `CWorldClient::RenderShadowVolume` 0x56C750, `CTerrain::ClipAndAddTriangle` 0x6CCF20.
- Terrain prints (footprints / blood / fire): `AddTerrainPrint` 0x56CE90, `AddTerrainPrint2` 0x56D150, `AddTerrainPrint3` 0x56D4C0; their tint is refreshed in `CWorldClient::v6` 0x5641F0: grey = max(sun luminance, every light's `LuminanceAt` at the print) as 0xFFGGGGGG every `g_0x79BD24` ms when `EnableBloodprintsRelight`.
- Sky: `SkyHolder_Rebuild` 0x4D9DE0 (sun / ambient / sky colours, hour).
- Weather lightning flashes: `CWorldServer::UpdateEnvironment` 0x58CCD0 (effect kind 0x65).
- `CWorld::NightFactor` consumers (AI).
