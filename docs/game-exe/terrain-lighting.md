# The world's look in game.exe: terrain, textures, materials, lights, sky, fog, decals, lightning, water

This page describes how game.exe draws the world. It covers:

- the map files, the terrain sectors and their mesh (sections 2 and 3);
- the lighting, the sun and the terrain's own shadow (section 4);
- the water (section 5);
- the textures, the materials and the registries (sections 4.6 and 6);
- the sky, the fog of war, lightning and the prints (decals) (sections 7 to 10);
- the two small databases and the terrain ambient sounds (sections 11 and 11b).

It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These modules were read:

- 0x6BE000-0x6CC000: CTerrain and the terrain sector.
- 0x6CC000-0x6E0000: the prints, the bitmaps and the two small databases.
- 0x68C000-0x699000: lights, materials, textures and registries.
- 0x4D6000-0x4DA000: the clip buffer and the sky.
- 0x4E1000-0x4E3000: the fog of war.
- 0x466000-0x469000: lightning.

This page is the reference for the lighting, shadow and water replacements of um-engine, and for the map rendering of
um-multitool.

Pages next to this one:

- [notes/terrain-light.md](notes/terrain-light.md): the earlier lighting pass.
- [notes/shadow-receivers.md](notes/shadow-receivers.md): the shadow receiver mesh.

This page checked again every claim of those two notes that it repeats. Corrections to the older notes are in section 13.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual addresses
(VAs) in game.exe. Offsets are in bytes. Values are floats unless the text says otherwise.

## How to re-implement it (short version)

1. **The map is a grid of sectors of 32 x 32 units** (section 2).
   - Each sector is a height field of 33 x 33 vertices, with 16 x 16 tiles of 2 x 2 units.
   - The files are the `.mp` header and one `.sec` file per sector. They are inside the zone's `.mpr` archive.
   - A vertex is 8 packed bytes: x / y offsets of +-0.5 units in 1/252 steps, a 16-bit height (`* maxHeight / 65535`) and an
     11:11:10-bit normal.
   - A tile is a 16-bit word: `rotation << 14 | tileId`. The tile id selects a texture (`id / tilesPerTexture`) and the cell
     inside it.
   - An optional second vertex layer is the water sheet, with a material per tile (section 2.3).
   - There is no baked light anywhere.
2. **Sectors live in an MRU cache** (`CTerrain::GetSector` 0x6C8140, section 3).
   - A sector is loaded on demand.
   - Its mesh is built (`TerrainSector_BuildMesh` 0x6C1C00): vertex records of 0x54 bytes, and strips per quarter and per texture
     with 9 triplets per tile.
   - It is fully lit (`TerrainSector_Relight` 0x6C3A00) before it is returned.
   - A sector unused for 240 ticks (55 ms each) is recycled.
3. **Lighting is per vertex, on the CPU. No light ever reaches the GPU** (section 4).
   - `diffuse = max(ambient, sun N.(-D) * sunColour)`. The ambient is a floor, not an addend. Under water both are darkened by
     depth^2.
   - The result is then combined by `max` with every point light within its radius (`1 - d^2/r^2`, with a wrap term for back
     faces) and packed to D3DCOLOR.
   - `specular = night-glow lights`, with alpha = the map-edge fade.
   - The sector is drawn as pre-transformed FVF 0x1C4 vertices.
   - The terrain-on-terrain shadow is a hidden option (`EnableSelfShadowing`, retail 0). It is a binary Bresenham ray march of 95
     steps over the vertex heights (section 4.3).
4. **The sun** is one directional `CLight` (section 4.4).
   - `CWorldClient::UpdateDayLight` 0x566360 rewrites it every frame: azimuth = hour/12 pi, elevation 30..75 deg, never below the
     horizon.
   - The colours come from `config/lights<world>.ini` (24 entries).
   - The terrain reads the sun again once per game hour and every `LightingFreq/66` ticks.
5. **Water** is the second vertex layer of a sector (section 5).
   - It is drawn after the objects, with the passes `textureCount+2..`.
   - It is a flat sheet at the material's level. The script's water levels can move it.
   - A sine wave table along the wind animates it once per 55 ms tick. Every third tick, the tile's texture cell cycles.
   - The 0.8 s stripes of `docs/water.md` are the wave highlight band that the sine lookup turns on and off (section 5.4).
6. **Textures** are `.mmp` files (section 6).
   - They come from `textures.res` / `redress.res` / `menus.res`, or from loose files, or from a `.bmp` + alpha `.bmp` pair.
   - The MMP header picks a DDPIXELFORMAT that the device has.
   - DXT data is copied raw when the device supports the FourCC. Otherwise it is decoded in software.
   - The mips are uploaded to a staging surface in system memory. Then they are `IDirect3DDevice7::Load`ed into a managed texture.
   - A byte budget of 1/10 of the free video memory evicts the oldest textures.
7. **Sky, fog of war, lightning and prints** (sections 7 to 10).
   - **Sky**: a dome figure carried by the camera (z - 16). It spins slowly. It is recoloured each hour, with alpha 0 at the
     horizon ring, so it fades into the fog colour.
   - **Fog of war**: a hash of 0.5 m cells, drawn as particle quads that fade in and out.
   - **Lightning**: polylines displaced by noise, plus glow quads.
   - **Prints** (blood, footprints, scorch): terrain triangles cut by the shadow prism code (`ClipBuf`) with the light straight
     down, textured from atlases.

## 1. Conventions

| Thing | Value |
|---|---|
| world unit | the terrain vertex spacing; a sector is 32 x 32 units = 33 x 33 vertices; the AI grid of `pathfinding.md` is 0.5 of it ("tile" there = half a unit; the terrain "tile" here is 2 x 2 units = 16 x 16 per sector) [V] (`TerrainSector_Load` 0x6C13A0: `x = sx*32 + col`, `TerrainSector_BuildMesh`: record of tile (tx, ty) = vertex (2tx, 2ty)) |
| sector index | `sx = x >> 5`, local vertex `x & 31` (a coordinate that is a multiple of 32, other than 0, belongs to the previous sector as its vertex 32) [V] (`Terrain_RectToSectorRect` 0x6BF4A0, `CTerrain::GetVertex` 0x6C85A0) |
| map size | `sectorsX * 32`, `sectorsY * 32` units (floats at CTerrain +0x10C / +0x110) |
| z | up; packed as `ushort * maxHeight / 65535` (load) and `z * 65534 / maxHeight` (pack) [V] |
| texture page | one `.mmp` of `textureSize` texels holding `tilesPerRow^2` tiles of `tileSize` texels (retail: 512 texels, 64-texel tiles = 8 x 8 = 64 tiles per texture) [V] (`CTerrain::Load`); UV inset 8 texels per tile edge |
| colour | floats 0..1 in the records, packed as D3DCOLOR `A<<24 \| R<<16 \| G<<8 \| B` for the draw [V] |
| vertex format | FVF 0x1C4 = XYZRHW, DIFFUSE, SPECULAR, TEX1 (32 bytes) [V] (`TerrainSector_Draw`) |
| time | "tick" = `CWorldClient::Update` (55 ms); "frame" = a render; `CTerrain +0x218` counts ticks (`CTerrain::Tick` 0x6CB1E0) [V] |
| light direction `D` | the way the light travels (the sun's z < 0); `-D` points at the sun [V] |

## 2. The map files: `CTerrain::Load` 0x6C68B0 and `TerrainSector_Load` 0x6C13A0

### 2.1 `<zone>.mp` (inside the zone's `.mpr` archive; the terrain header) [V]

`CTerrain::Load(mapPath, worldKey, isDungeon)` does these steps:

1. It calls `Unload`.
2. It opens the archive through the reader at +0x15C (vt[1]). A failure returns 0 without a message.
3. It keeps the path without its extension (+0xFC).
4. It lists the `*.mp` entries of the archive (`CResourceBase::ListFiles` 0x674AC0). The name of the **first** entry, up to its
   first `.`, is the file stem (+0xF8). So the `.sec` and texture names come from the `.mp` inside the archive, not from the
   archive's own name.
5. It reads `<stem>.MP` (vt[5]). It stops with `FatalError "Unable to open file "` or `"Wrong file format: "` on a bad magic, a
   header < 0x26 bytes, or a size mismatch.

| off | type | field | goes to |
|---|---|---|---|
| 0x00 | u32 | magic `0xCE4AF672` | |
| 0x04 | f32 | max height | +0x114 |
| 0x08 | i32 | sectors X | +0x104 (the sector grid +0x1F8 is allocated `sectorsX` columns of `sectorsY` slots) |
| 0x0C | i32 | sectors Y | +0x108 |
| 0x10 | i32 | texture count | +0x11C |
| 0x14 | i32 | texture size (texels) | +0x118 |
| 0x18 | i32 | tile type count | (array +0x13C) |
| 0x1C | i32 | tile size (texels) | +0x120; `+0x124 = textureSize / tileSize` tiles per row, `+0x128` = its square |
| 0x20 | u16 | material count | (array +0x12C) |
| 0x22 | u16 | animated tile count | (map +0x14C) |
| 0x24 | u16 | (read into the size check as the high half of the animated count: 0 in practice) | |
| 0x26 | material[count] | 11 dwords each (0x2C) | TerrainMaterial 0x38 (below) |
| | i32[tileTypeCount] | tile id -> tile type | +0x13C, followed by 16 entries of 0xF |
| | {u16 tileId, u16 frames}[animated] | animated tiles | +0x14C: `map[tileId] = frames` (dword per tile id, 0 = static) |

The file size must be `0x26 + 4 * (11 * materials + tileTypes + animated)`. The animated count is really the u32 at 0x22: the
size check and the loop read 0x22..0x25 as one int.

"Tile type count" is the number of **tile ids**. The tile-type table gets that many entries, plus 16 of 0xF. The animated map
+0x14C is allocated with exactly `tileTypeCount` zeroed dwords. The tile ids of the animated pairs are not bounds-checked: an
id >= tileTypeCount writes past the map [V].

**TerrainMaterial** (0x38 in memory, from the 11 file dwords) [V]:

| mem | file | meaning |
|---|---|---|
| +0x00 | w0 | type: 4 = flat water (no wave offset; its vertices snap to the ground x/y), other values wave; it is also the key of the water tile map (section 2.3) |
| +0x04..+0x0C | w1..w3 | r g b (marsh 0.19 0.54 0.36, river 0.19 0.32 0.65) |
| +0x10 | w4 | alpha |
| +0x14 | | `1 / (1 - alpha)`: the under-water absorption factor |
| +0x18 | | byte `round(alpha * 255)` = the water vertex alpha |
| +0x1C..+0x24 | w5 * rgb | `min(1, w5 * r,g,b)`: the water vertex base colour ("tint") |
| +0x2C | w6 | wave amplitude; also the priority when a vertex touches tiles of several materials (the lowest wins) |
| +0x30 | w7 | unused in the code read |
| +0x34 | | accumulated water level change (`CTerrain::SetMaterialHeight` 0x6CC7F0), 0 at load |
| | w8..w10 | not read |

Then `CTerrain::LoadTextures(textureCount)` 0x6C5AA0 loads the textures:

- For `i < count`: the texture `"<stem>%3.3i"` (`CTextureManager::FindOrCreateNamed` kind 0xB, refcount++).
- For `i = count, count + 1`: the optional lightmap pages `"<stem>L%2.2i"` (+ `.mmp`), only while the reader (vt[21]) finds the
  file. +0xAE4 counts them. No retail map has them ([notes/terrain-light.md](notes/terrain-light.md) section 8).
- Every entry gets a `CMaterial` (kind 0x12: diffuse 0.3, alpha 1, ambient 0.7, specular 0.2, emissive 0, power 5). The terrain
  draw never uses it, because the terrain is lit on the CPU.
- Every entry gets `CTextureManager::LoadTexture` (section 6).

Then `Terrain_BuildTileUVs` 0x6C7940 builds the UV tables [V]:

- 4 rotations x `tilesPerTexture` tiles at +0x1C8, and 4 x `tilesPerRow` full-height strips at +0x1D8.
- A tile has 18 floats: `u[9]` then `v[9]`, for the corners, the edge midpoints and the centre.
- The UVs are inset by `8 / tileSize` of a tile (= 8 texels), rotated by quarter turns and offset by the tile's column / row.
- A page strip has v 0..1 and no row offset.

A failed `LoadTextures` unloads and returns 0 (no message). After the textures, `Load` sets:

- `+0x100 = 1`;
- the ambient world name +0xAE0: `Dungeon` when isDungeon, else `Ingos` / `Suslanger` / exactly `Gipat` for any other world key
  (case-insensitive);
- the ambient one-shot counts (table 0x7969D0 field +4): the number of consecutive files `ambient\<world>\<type>\day\<i>.wav`
  that the sound archives hold (section 11b);
- `flags +0x94 |= 0xFFFF`;
- the table of material height deltas per sector, +0xAEC: `sectorsX * sectorsY` records of 0x14. Each record is a float vector
  with one entry per material.

### 2.2 `<stem>XXXYYY.sec` (one per sector, read on demand by `GetSector`) [V]

`TerrainSector_Load(sector, reader, sx, sy, textureCount, tilesPerTexture, stem, terrain)` reads one sector file [V]:

- It opens `"%s%3.3i%3.3i.sec"` through reader vt[5]. A missing file is `FatalError "Unable to locate resource: "`.
- The header is `u32 magic 0xCF4BF774, u8 flags`. Bit 0 = the water layer -> sector +0x10. `flags & 3` -> +0x14.
- The payload size is `0x2408` (one layer) or `0x4810` (two), plus `0x200` when `flags & 3`. Any other size is
  `"Wrong format resource: "`. The test is on the whole file: exactly 0x240D or 0x4815 bytes (+ 0x200). A file under 5 bytes fails
  too.
- `TerrainSector_FreeData` runs first. +0x18 points at the payload (the header skipped).

| offset (payload) | content |
|---|---|
| 0 | 0x441 packed vertices x 8 bytes: `i8 xOff, i8 yOff, u16 z, u32 normal` (ground layer) |
| 0x2208 | the same for the water layer (when bit 0) |
| after the layers | 0x100 x u16 tile words `rotation << 14 \| tileId` (ground), then 0x100 for the water layer |
| after the tiles (+0x4810 with water) | 0x100 x u16 water material per tile, 0xFFFF = none (-> sector +0x2B4 as int, -1) |

Unpacking:

- `x = sx * 32 + col + xOff * 0.5 / 126` (+-0.5 units in 1/252 steps), `y` likewise, `z = u16 * maxHeight / 65535`.
- BuildMesh decodes the normal: `nx = ((d >> 11 & 0x7FF) - 1000) / 1000`, `ny = ((d & 0x7FF) - 1000) / 1000`,
  `nz = (d >> 22) / 1000`.
- `TerrainSector_PackVertex` 0x6C4310 is the inverse (`z * 65534 / maxHeight`, `(x - grid) * 126 / 0.5`,
  `nz * 1000 << 22 | (nx + 1) * 1000 << 11 | (ny + 1) * 1000`).
- A water vertex takes the material with the lowest +0x2C among the tiles that touch the vertex (`CTerrain +0x1E8` links,
  section 2.3).
  - Type 4: the vertex takes the x / y of the ground vertex, so the quads of the sheet coincide with the ground's.
  - Other types: the grid position.
  - No material: the grid position and z = 0.
- The sector's +0x18 keeps the mapped payload. BuildMesh reads the normals and the tiles from it.
- Flags |= 1.

### 2.3 Tiles, textures and the water material map [V]

- `tileId = word & 0x3FFF`.
- `texture = tileId / tilesPerTexture` (sector +0x24). When that is >= `textureCount`, the tile is in the page area:
  `page = ((tileId - tilesPerTexture * textureCount) >> 3) + textureCount`, cell = `(tileId - ...) & 7`.
- The cell inside a texture is `tileId % tilesPerTexture` (row-major, `tilesPerRow` per row).
- `CTerrain::GetTileUVs` 0x6C53C0 `(rotation, cell, textureIndex)` returns the page table when `textureIndex mod (textureCount + 2)`
  is a page index. The water passes are offset by `textureCount + 2`.
- The tile type (`+0x13C[tileId]`, 0..15, 0xF beyond the table) is the material class that the AI, the ambient sounds and
  prints.db use. `CTerrain::GetMaterialAt` 0x6C8D40 returns it: tile = `(x & 31) / 2, (y & 31) / 2`; the tile of the water layer
  when the water is above the ground; 8 outside the map.

`CTerrain::BuildVertexTileLinks` 0x6C7A80 runs from `CTerrain::Init`. It fills +0x1E8 with 0x441 x `{count, tile[4]}`: the tiles
(of the 16 x 16) that touch each of the 33 x 33 vertices. An even/even vertex is a corner of up to 4 tiles. An odd/even vertex is
an edge midpoint of 2 tiles. An odd/odd vertex is the centre of 1 tile. The water tile map (sector +0x2B4, 256 ints) is indexed
by the tile of a link.

## 3. The sector cache and the mesh

### 3.1 `CTerrain::GetSector(sx, sy, wantedFlags, load)` 0x6C8140 [V]

The grid +0x1F8[sx][sy] holds the node of the MFC `CList` at +0x1FC. The head +0x200 is the most recently used sector, the tail
+0x204 the oldest. The count is at +0x208.

- A hit whose stamp +0x384 is older than the frame counter +0x218 is stamped again and moved to the head.
- A miss with `load`:
  1. A new `TerrainSector` is made (0x394 bytes, `TerrainSector_ctor` 0x6BF5F0). But when the tail sector was not used for
     **0xF0 = 240 ticks**, the tail is recycled instead, and further stale tail sectors are deleted.
  2. `TerrainSector_Load`.
  3. `TerrainSector_EnsureState(wanted)` 0x6C3DD0. It builds the mesh when flag 2 is wanted and missing. It relights fully
     (`TerrainSector_Relight(sun +0x258, 0, 0, 0, 32, 32)`) when flag 4 is wanted and missing.
- The sector is returned only when `flags & wanted != 0`.
- There is no byte budget. The cache holds every sector touched in the last 240 ticks.
- Sector flags +4: 1 loaded, 2 geometry, 4 lit.
- `UnloadAllSectors` 0x6C84E0 empties the list.

`CTerrain +0x218` is the tick counter (`CTerrain::Tick` 0x6CB25B ++). It starts at 1. The ctor sets the stamp `+0x384` of a new
sector to 0, so a new sector is always "older" on its first `GetSector` lookup and gets stamped again [V]. The field
`TerrainSector +0x390` is only written (ctor, `ResetFields`) and never read: it is dead [V].

### 3.2 `TerrainSector_BuildMesh` 0x6C1C00 [V]

For each layer (the ground, then the water when +0x10 is set):

- The **vertex records** of 0x54 bytes are at +0x194. There are 0x441 per layer. The water layer starts at byte +0x16554.
- Each record gets: normal +0x2B.., alpha +0x4F = 0xFF, base colour +0x43.. = 0, material +0x25 = 0xFFFF.
- A water record gets the material of the first linked tile that has one, with its alpha byte and tint, and the base position
  +0x19.. (the vertex). It writes the **ground** record's +0x27 = water z - ground z (the depth; negative on dry land).
- zMin / zMax go to +0x154 / +0x158.

| TerrainVertex (0x54, packed) | |
|---|---|
| +0x00 float[4] | screen x, y, z, rhw (TransformVertices, every frame) |
| +0x10 byte | clip flags (0 = fully inside) |
| +0x11 D3DCOLOR | DIFFUSE: a = +0x4F, rgb = the lit colour |
| +0x15 D3DCOLOR | SPECULAR: a = map-edge fade, rgb = glow lights / wave highlight |
| +0x19 float[3] | base position (water) |
| +0x25 u16 | material (water), 0xFFFF none |
| +0x27 float | water depth over this ground vertex |
| +0x2B float[3] | normal |
| +0x37 float[3] | cached sun colour |
| +0x43 float[3] | base colour (water tint) |
| +0x4F byte | alpha |
| +0x50 ptr | light-link list head |

Then the tiles:

- rotation byte -> +0x1B4, tile id -> +0x1A4 (a dword per tile; +0x100 more for the water layer);
- the tile counts per quarter and per pass (a local 4 x 0x100 table), the animated tile count, and the material histogram +0x374
  (16 ints by tile type).

The **passes** are `2 * textureCount + 4`: the ground textures, 2 pages, then the same for the water layer.

The four **quarters** have 8 x 8 tiles = 17 x 17 vertices each. Quarter `q = (tx >> 3) + 2 * (ty >> 3)`. Each quarter owns:

- a `CArray<CByteArray>` at `+0x2C4 + q * 0x14`: one byte array per pass, with edge flags per tile: 1 top row, 2 bottom, 4 left
  column, 8 right;
- a `CArray<Vector10>` at `+0x314 + q * 0x14`: one vector per pass, with **9 triplets per tile** `{TerrainVertex*, u, 1 - v}`.
  These are the 3 x 3 vertices `(2tx + i, 2ty + j)` with the tile's UVs from `GetTileUVs`.

An animated tile (`+0x14C[tileId] != 0`) also gets an entry in +0x364 (0x18 bytes: triplets, rotation, cell, random start frame,
frame count, chance = `0x796960[tileType]`).

Then BuildMesh sets:

- the sector bounds +0x28.. (centre `sx*32+16, sy*32+16, zmid`; +-16; zMin-1 .. zMax+1) and the 4 quarter boxes
  +0x64 + q*0x38 (+-8);
- `CTerrain::RelinkLightsInSector`; flags |= 2;
- with water: the sector's water material list +0x15C and the terrain's height-delta vector for this sector
  (`+0xAEC[sector][material] = material +0x34`). Then `TerrainSector_ApplyMaterialHeightDeltas` 0x6C30E0 raises the vertices of
  each material by the pending delta and sets the delta to zero. Draw also runs it.

The four groups are the four **quarters**. The LOD is applied at draw time (3.4).

### 3.3 Per frame: visibility, LOD, transform (`CTerrain::RenderSectors` 0x6C6460) [V]

`CWorldClient::Render` sets the visible sector rows and column ranges (+0xAA4 / +0xAAC / +0xAA8 / +0xAB8) with
`CTerrain::SetVisibleArea(ground point, 100)` 0x6CA260 [V]:

- The ground point is the camera's (`CCamera::GetGroundPoint`: the forward ray at height 0).
- Every sector that overlaps the square of +-100 m around that point is visible. The columns / rows are
  `floor((p -+ 100 - 0.5) / 32)`, clamped to the map. Every row gets the same column range.

`SetVisibleQuad` 0x6C98F0 tests the grid corners against the 4 edge lines of the view's ground quadrilateral. It is **dead code**.
Its only caller is the wrapper `CTerrain::SetVisibleSegment_6CA170` 0x6CA170 (2 points + half widths -> quad), and nothing calls
that wrapper. `SetVisibleQuad` would also store its columns relative to the first visible column (a latent bug that never runs).

Render then calls:

- `CTerrain::RenderOpaque` 0x6C6230 (passes `0 .. textureCount + 1`) before the objects;
- `CTerrain::RenderWater` 0x6C6330 (passes `textureCount + 2 .. 2 * textureCount + 3`) after them.

The call sites are 0x56A06B / 0x56A112. Both functions push the terrain matrix (+0x54, identity + position) on the world and view
stacks of the context. Then they run `RenderSectors(ctx, first, last)`:

1. For every visible sector:
   - `GetSector(sx, sy, 4, 1)` (mesh + full relight if needed);
   - `CTerrain::SelectSectorLod` 0x6C66E0. It takes the squared distance of the sector centre to the camera g_0x79B2C4..:
     `< LOD1^2` (g_0x79BD2C, AppSettings `LOD1`) -> 0, `< LOD2^2` -> 1, else 2. The LOD is never below the floor +0xAA0;
   - `TerrainSector_CullFrustum` 0x6BFB20: `CViewFrustum::CullBox` of the sector box -> +0x60 0 / 1 / 2, then of the four quarter
     boxes -> +0x144[q].
2. For the visible sectors:
   - `TerrainSector_UpdateLodSeams` 0x6BFB80: +0x174 / +0x178 = 1 when the y-1 / y+1 neighbour is LOD 1 while this sector is
     LOD 0, or when the x-1 / x+1 neighbour is LOD 2 while this sector is LOD 1;
   - `TerrainSector_TransformVertices` 0x6BFC80, for each quarter that is not culled: the 17 x 17 vertices of both layers,
     stepping 2 / 4 at LOD 1 / 2. They are projected by `CD3DLibrary::TransformForDraw2` 0x4F29F0 (the 3DfpFPU pipeline: ctx +8,
     in g_0x7C88F8, out g_0x7C88E8, clip bytes g_0x7C88D4, count, quarter box). The result goes to +0x144[q]
     (1 = partially clipped). Screen x y z rhw go to record +0x00, the clip byte to +0x10.
3. For each pass, the sectors with triplets for that pass in any quarter: `ctx vt[11](0, texture[pass mod (textureCount + 2)])`
   runs once, then `TerrainSector_Draw` runs for each sector.

### 3.4 `TerrainSector_Draw(sector, ctx, terrain, pass)` 0x6BFF40 [V]

For each quarter with +0x144[q] != 2 and with triplets for the pass:

- The vertices are copied into the static buffer g_0x7C8890. Each takes 0x20 bytes: record +0x00..+0x0F, the 8 bytes of
  diffuse + specular from +0x11, then `u, 1 - v` of the triplet. The clip byte goes to g_0x7C884C.
- LOD 0 takes all 9 vertices and 8 triangles of a tile. It takes **7** triangles (0x15 indices) when the seam flag +0x174 meets a
  tile with edge flag 1 (top row), or +0x178 meets one with edge flag 2 (bottom row). So LOD 0 stitches its seams too.
- LOD 1 takes six vertices and 4 triangles (3 when the sector's seam flag +0x174 / +0x178 meets the tile's edge flag 4 / 8).
- LOD 2 takes four vertices and 2 triangles.
- The tables are 0x79699C (vertices 9 / 6 / 4) and 0x7969A8 (triangles 8 / 4 / 2 per tile). The indices go into g_0x7C887C.
- A partially clipped quarter runs `ctx vt[37]` (clip) and compacts the vertices (g_0x7C88B8 / g_0x7C88A8 -> g_0x7C8864).
- Then the draw:
  1. `ctx vt[34](vertices, n)` (perspective divide);
  2. render state 0x1D SPECULARENABLE = 1 (renderer g_0x7AF080 +0x54 vt[20]);
  3. `ctx vt[12]` = `I3DFigureImpl::DrawIndexedTriangles` 0x501BB0 (`DrawIndexedPrimitive`, TRIANGLELIST, FVF 0x1C4);
  4. SPECULARENABLE = 0.

Water sectors first apply the pending material height deltas.

The texture stage state is the terrain block g_0x7AEDDC: COLOROP MODULATE texture x diffuse, ALPHAOP SELECTARG1 texture. So the
diffuse alpha (the water material alpha) does NOT reach the blend through this block. See
[notes/shadow-receivers.md](notes/shadow-receivers.md) section 9 for the state blocks.

## 4. Lighting

This section was checked against [notes/terrain-light.md](notes/terrain-light.md). The formulas below are the ones in the code.

### 4.1 The relight pass: `TerrainSector_Relight(sector, sun, terrain, dynamicOnly, x0, y0, x1, y1)` 0x6C3A00 [V]

- The water layer is lit first (only the vertices with a material), then the ground. The ranges are inclusive.
- For each vertex: `terrain +0x24C/+0x250/+0x254` = sector / column / row (for the ray trace); then `LightVertexSun` unless
  dynamicOnly; then `LightVertexDynamic`.
- Then flags |= 4. A full relight also sets the countdown +0x388 = -1.
- A full relight happens lazily in `GetSector(.., 4, ..)` (`EnsureState`) whenever flag 4 is missing.
- A light change relights sub-rectangles with `dynamicOnly = 1` (`CTerrain::RelightRect` 0x6CAB50). Only sectors that are lit are
  relit. An unlit sector gets the change with its full relight.

### 4.2 The sun term: `TerrainSector_LightVertexSun` 0x6C36B0 -> record +0x37 [V]

```
amb = terrain.ambient(+0x224..);  base = rec.+0x43..;  I = 1
ground vertex under water (water rec.+0x25 != 0xFFFF and rec.+0x27 >= 0):
    k = (1/15) * material[+0x14] * depth^2            (g_0x7C8908 = 1/15)
    amb *= max(0, 1 - k);  I = max(0, 1 - sun.+0x24^2 * k)   (sun +0x24 = the sun object's position z: 0 in the running game, so I stays 1 [V live])
    base = max(base, water tint)
if (ground and terrain.flags & 0x10 and TraceSunRay(pos) == 0):  rec.sun = min(1, amb + base)
else:  rec.sun = max(amb, ApplyDirectional(sun, I, base, N))  per channel
```
`CLight::ApplyDirectional` 0x68D310: `t = -(D . N)`. When `t <= 0 -> out = in`. Else `out_c = min(1, in_c + t * I * colour_c)`.

The sun has no intensity, only its colour. The ambient is a floor: a surface with `N.(-D) * sun < ambient` shows the ambient.

### 4.3 The terrain's own shadow: `CTerrain::TraceSunRay(vertex)` 0x6C92C0 [V]

The trace runs only with terrain flag 0x10 (`AppSettings EnableSelfShadowing` g_0x79BD3C, retail 0). `CWorldClient::LoadZone`
clears the flag, so retail never runs the trace.

`SetSunLight` precomputes values from the unit vector `n` towards the sun. The components are clamped to `|c| >= 0.01`.

- `+0x234 = nz/nx`, `+0x23C = nz/ny`;
- `+0x244 = round(95 nx)`, `+0x248 = round(95 ny)` (g_0x7C8964 = 95).

The trace is a Bresenham walk over the ground vertices, from the cell of the lit vertex:

- `A = |+0x244|`, `B = |+0x248|`.
- Each iteration does an x step (`z += |nz/nx|`, col +- 1) when `2A - B >= err`, and / or a y step (`z += |nz/ny|`).
- Sector borders are crossed through `GetSector(.., 1, 1)` (vertex 32 = vertex 0 of the next sector). An unloaded or outside
  sector ends the ray as lit.
- The vertex is shadowed as soon as the ray's z is below the z of a walked vertex. The compare is on the float bits as unsigned,
  so heights below 0 mis-order.
- The vertex is lit after `max(A, B)` (<= 95) steps.
- A sun with `D.z >= 0` shadows everything.

Both slopes can be added in one iteration. So on diagonal suns the ray rises up to twice as fast as the geometry says: a diagonal
step of one cell should add `nz/nx` once, and the shadows come out about half as long [V, machine code: after the x step
0x6C941B.. the code falls into the y-step test at 0x6C9473; only an x step that crosses a sector skips the y test for that
iteration]. This has no effect in retail, because the flag is never set (see above).

Casters: the ground vertex heights only. Receivers: the ground vertices only. The water layer never traces.

um-engine's `SunShadows` (docs/shadows.md) replaces this trace and the caster bitmaps of
[notes/shadow-receivers.md](notes/shadow-receivers.md). The terrain still computes `rec.+0x37` and draws it. The GPU pass darkens
on top.

### 4.4 The sun and the day: `CTerrain::SetSunLight(light, ambient)` 0x6C8ED0, `CTerrain::Tick` 0x6CB1E0 [V]

`CWorldClient::UpdateDayLight` 0x566360 runs every frame. It writes the sun `CLight` (g_0x7AF07C = render globals 0x7AF060 +0x1C):

- `hour = fmod(tick * world+0x20 + world+0x1C, 24)`, `az = hour/12 * pi`.
- The elevation is `e = 60 - 3.75 |hour - 12|` deg for 4..20 h, and `30 + 45 * (4 - h)/4` / `30 + 45 * (h - 20)/4` outside that
  range. So it stays in 30..75 deg and never goes below the horizon.
- `D = (cos az cos e, sin az cos e, -sin e)` -> light +0xD4...
- The colours come from `config/lights<[cave]><world>.ini` (`[sunlight]`, `[ambient]`, `[sky]`, 24 entries, linear
  interpolation). The ambient is 0.8 x sun when its entry is 0,0,0. The colours go to light +0x98.. and `CWorldClient +0x6AC..`.
- Indoors: `D = (0.5, 0.5, -0.7071)` and the hour-0 colours.

Once per integer hour it calls `SetSunLight(sun, &+0x6AC)`. `SetSunLight` stores the ambient -> +0x224, the ray slopes and the
light -> +0x258, then starts the relight:

- When the budget +0x21C < 1 (`LightingFreq` < 66 ms), every loaded sector loses flag 4. It gets a full relight at its next draw.
- Else the lit sectors are sorted, and sector i of n gets `ScheduleRelight(round(i * (budget - 1) / n))` (0x6C3E30).
  `TickRelight` 0x6C3E50 clears flag 4 at 0. The sort is a qsort with the comparer `Compare_ByYThenX_6C8E90` 0x6C8E90. It
  compares memory 8 / 12 bytes behind the slots, so the order is arbitrary.

`CTerrain::Tick` (slot 6) runs every tick, from `CWorldClient::Update`. It does this:

- The countdown +0x220 reloads +0x21C and calls `SetSunLight` again. So a lit sector is relit about once per `LightingFreq`.
- It ticks the countdowns and the ambient sounds, does +0x218++ and advances the wave phase.
- It runs `TerrainSector_Animate` for every visible sector.

`SetRelightBudget` 0x6C9290 = `LightingFreq / 66`. `LoadZone` calls it (retail 1000 ms -> 15).

### 4.5 Point lights: `TerrainSector_LightVertexDynamic` 0x6C31C0 -> DIFFUSE +0x11, SPECULAR +0x15 [V]

```
c = rec.sun;  glow = 0
for each light L in rec.lightLinks (+0x50):
    V = L.pos - pos;  d = |V|;  atten = 1 (ground under water: max(0, 1 - material[+0x14] * depth^2 * (Vz/d)^2 / 15))
    out = ApplyPointWrap(L, atten, base, N, V/d, d):   k = 1 - d^2 * L.attenK(+0x104); k < 0 -> out = base
                                                       w = N.L <= 0 ? N.L + 1 : 1;  out_c = min(1, base_c + w * k * atten * L.colour_c)
    L.flags & 0x40 (night glow): glow = max(glow, out), sector.byte0 = 1;  else c = max(c, out)
c = max(c, glow)
DIFFUSE  = alpha(+0x4F) << 24 | round(min(1, c) * 255) rgb
SPECULAR = GetEdgeFadeAlpha(pos) << 24 | (sector.byte0 ? glow * 255 rgb : 0)
```
`CLight` (0x134 bytes; `CLight::CLight` 0x68CED0):

| off | field |
|---|---|
| +0x1C | position |
| +0x94 | kind (1 point, 3 directional) |
| +0x98 | colour |
| +0xD4 | direction |
| +0xE0 | radius (ctor `sqrt(FLT_MAX)`) |
| +0x100 | r^2 |
| +0x104 | `1/r^2` |

`LuminanceAt` 0x68D730 = `0.3R + 0.6G + 0.1B`, times `1 - d^2/r^2` inside the radius for kind 0x31.

How lights are attached to vertices:

- `CTerrain::AddLight` 0x6CA5D0 puts the light into the hash +0x25C by light id, with the sector rect of `pos +- radius`.
  `TerrainSector_LinkLight` 0x6CAC10 pushes a 16-byte node on every vertex within the 3-D radius. Then `RelightRect` runs.
- `MoveLight` 0x6CA830 moves a light: it relinks over the union rect.
- `RemoveLight` 0x6CA720 removes a light.
- A sector built later picks the existing lights up (`RelinkLightsInSector`).

Point lights are never shadowed. They are made for the hero, quest items, torches, spells, scripts and the map
([notes/terrain-light.md](notes/terrain-light.md) section 6).

`CTerrain::GetEdgeFadeAlpha(pos)` 0x6CB020 (flag 4):

- `W = BorderFogDistance` (g_0x79BD34).
- Take the negative parts of `(x - W - 1, y - W - 1, sizeX - W - x - 1, sizeY - W - y - 1)` -> `r = sqrt(sum^2)`.
- `alpha = 255 - round(255 * min(r, W) / W)`.
- The map border fades out through the specular-alpha-as-fog path of 3DfpFPU. Objects pass the same byte as their draw alpha.

### 4.6 Materials: `CMaterial` and `CMaterialManager` [V]

`CMaterial` (0x9C; `CMaterial::CMaterial` 0x68DBC0):

- name +0x1C;
- the D3DMATERIAL7 block: +0x20 diffuse rgb, +0x2C alpha, +0x30 ambient, +0x40 specular, +0x50 emissive, +0x60 power;
- for animated materials: a `std::deque` of texture frames at +0x64 (0x200-byte nodes) and the texture names +0x8C / +0x94.

`CMaterialManager::Init` 0x68E640 opens `materials.res`. It reads one template per kind from the table 0x743BF8.. (u16 name
length + name + 17 dwords) into the hash +0xBC (0x44-byte `{kind, 16 dwords}`). The defaults are 0.3 / 1.0 / 0.7 / 0.2 / 0 / 5
when the file is absent. Kind 0x17 forces three fields to 1.0. `CreateAndRegister(kind)` 0x68E970 creates a material through
vt[23] and copies the template.

`CLight::PrecomputeMaterialTerms` 0x68D280 binds a material for a figure draw, before the 3DfpFPU vertex kernel (slot 40, replaced
by um-engine `fp_light.cpp`):

- `+0x114 = intensity * material.diffuse * colour`;
- `+0x124 = intensity * material.specular * colour`;
- `+0x120 = alpha`.

The terrain never binds its materials.

## 5. Water

### 5.1 Data [V]

The water is the second vertex layer of the sector (section 2.2).

- A water vertex exists wherever the tile map +0x2B4 gives one of its tiles a material. This includes places where the ground
  rises above the water. The z-buffer cuts the sheet at the shore, so there is no border.
- The level of a vertex is the `.sec` height of the water layer. Flat (type 4) water snaps x / y to the ground vertex.
- The depth +0x27 of the ground record drives the under-water darkening of both the sun and the point lights (4.2, 4.5).

### 5.2 Levels [V]

`CTerrain::SetMaterialHeight(material, h)` 0x6CC7F0 does: `delta = h - material.+0x34`, `+0x34 += delta`, and every sector's
height-delta vector `+0xAEC[sector][material] += delta`. `TerrainSector_ApplyMaterialHeightDeltas` 0x6C30E0 raises the sector's
vertices of that material (+0x180 z and record +0x21) when the sector is next built or drawn.

The only caller is `WaterLevels::Read` 0x6D45D0. It reads the 16-byte records `{materialId, stepsLeft, level, step}` of
`CWorld +0x70`. On the server, `WaterLevels::Tick` 0x6D44E0 animates these records. The script sets them through
`WaterLevels::SetTarget` 0x6D4410. This is how the script's water levels move the sheet.

### 5.3 Animation: `TerrainSector_Animate(sector, terrain, tick)` 0x6C3E80 [V]

`CTerrain::Tick` calls it for every visible lit sector, with the terrain tick counter +0x218. So it runs **once per 55 ms tick,
not per rendered frame**. When terrain flag 1 (`EnableWaterWaves`) is set and the sector has water, it does this for every water
vertex with a material (33 x 33; `col`, `row` are local):
```
base0 = fmod(windDir.x(+0x274) * P0.x + windDir.y(+0x278) * P0.y + 2 pi, 2 pi)   (P0 = the sector's first water vertex: the
                                                                                 plane wave is continuous across sectors)
mph   = fmod(wavePhase(+0x288) * material.amplitude(+0x2C) + 2 pi, 2 pi)        (recomputed when the material changes)
angle = base0 + mph + windDir.x * col + windDir.y * row + phaseTable(+0x290)[row][col]
s = sineTable(+0x2A0)[round(angle * 256 / pi) & 0x1FF]            (512 entries, sin(i pi / 256): one cycle per 512)
specular +0x15 rgb = s >= 0 ? round(s * windStrength(+0x284) * material.amplitude * 50 * material.rgb) : 0   (alpha kept, no clamp)
amp = waveAmplitude(+0x280) * material.amplitude
type 4: x / y += s * amp only when the record's +0x27 is negative (the water record's +0x27 is never written: zeroed by `TerrainVertices_ConstructN` and only the ground record's is set, so the test never passes [V]); z unchanged
else:   z = base.z + s * amp * 0.25;  x = base.x + sin(col pi/4 + t 0.05) * amp * 3;  y = base.y + sin(row pi/4 + t 0.05) * amp * 3
```
Here `t = g_0x7AF61C + g_0x7AFCA8` (the frame time counters). Every `sin` is read from the same 512-entry table. The wave phase
is **multiplied by the material's amplitude** (w6 of the `.mp` material), so each water material has its own band speed.

- `CTerrain::Tick` advances `+0x288 += +0x28C` every tick.
- `SetWindStrength(f)` 0x6C7D70 sets `+0x284 = clamp(f)`, `+0x280 = 0.3 f`, `+0x28C = -0.15 f`. It scales the wind direction
  by `0.449 (pi/2 + asin(..))`.
- The phase table is 40 random radial bumps of amplitude pi/2, with wrapping borders (`BuildWaveTable` 0x6C57E0, built once per
  `CTerrain::Init`).

The animated tiles advance every third tick (`tick % 3 == 0`) when terrain flag 2 is set. Their entries are at +0x364 (0x18 bytes:
triplets, rotation, cell, frame, frame count, chance).

- An entry in mid-cycle (frame != 0), or with chance >= 1000, always advances. An entry at frame 0 advances when
  `ISAAC % 1000 + 1 <= chance`.
- `frame = (frame + 1) % frameCount`. The u / 1-v of its 9 triplets are rewritten with `GetTileUVs(rotation, cell + frame, 0)`. So
  the animation frames are the next cells of the same texture.
- The retail chance table 0x796960, by tile type: 1000 (continuous) for types 0..13, **5** for 14 (swamp) and **9** for 15. So
  swamp tiles rest at frame 0, and start a cycle with a chance of 0.5 % per 3 ticks.

### 5.4 The stripes of docs/water.md [V: code 5.3 + rig tests]

Two things in the water change periodically.

**The sine band.** The specular highlight is a plane wave along the wind. It travels with `+0x288 * amplitude`. It is drawn only
where `s >= 0`, so a crest band appears, moves, and vanishes every half cycle.

- The cycle is `2 pi / (|+0x28C| * material amplitude)` ticks long.
- With the retail wind strength 0.4 (`DefaultWindForce`), `|+0x28C| = 0.06`. With amplitude 1, one cycle is then 105 ticks (5.8 s
  at 55 ms). A band is visible for half of it.
- A stronger wind or a larger material amplitude makes the bands faster.
- The band is what moves diagonally.

**The tile cycle.** One cell per 3 ticks = 165 ms; a 5-frame loop = 0.8 s. It runs on ticks.

Both change only once per tick. So at a high frame rate the water steps 18 times per second.

**The 0.8 s stripes are the tile cycle**: the water texture's own animation frames (data). They are not the sine band and not
um-engine. The rig tests showed this. The stripes stayed with `EnableWaterWaves = 0` (no sine band), with every um-engine patch
off, and without D7VK, on the same 0.82 s cycle. Two of the five water states show the long diagonal dark stripes. The user had
also seen a 0.8 s pop with everything else off, which matches the tile cycle better than the sine band.

### 5.5 Draw

`CTerrain::RenderWater` draws the passes `textureCount + 2 ..`, after `RenderObjects`. The DIFFUSE alpha of the water records is
the material's alpha byte.

Before the pass, `CWorldClient::Render` turns ALPHATEST off and applies the global stage block `g_0x7AEDD0` [V]:
COLOROP MODULATE(texture, diffuse), **ALPHAOP SELECTARG1(DIFFUSE)**. So the pixel alpha IS the material alpha byte. (The opaque
terrain pass uses `g_0x7AEDDC`: the texture alpha.) These settings are made at 0x56A0E9..0x56A0FE: `ALPHATESTENABLE` 0 and the
texture-stage block `g_0x7AEDD0` (colour = texture x diffuse, alpha = the vertex diffuse alpha) [V].

Neither `RenderWater` 0x6C6330, `RenderSectors` nor `TerrainSector_Draw` sets a blend state. `TerrainSector_Draw` 0x6BFF40 sets
only `SPECULARENABLE` (on before its `DrawIndexedTriangles`, restored after it), and the stage-0 texture is bound. So
`ALPHABLENDENABLE` / `SRCBLEND` / `DESTBLEND` are inherited from `RenderObjects` [V]:

- `RenderObjects` sets ALPHABLENDENABLE 1 with SRCALPHA / INVSRCALPHA at 0x56B479 (the writes 0x56B480..0x56B49A) before drawing.
- Then its material, shadow and selection-arrow draws may change them, and nothing resets them. For example, an opaque
  single-pass material drawn later through `DrawIndexedWithMaterial` 0x4EB550 writes ALPHABLENDENABLE 0 and does not restore it.
- So the water blends with the state of the last of those draws.

In the running game the water is drawn with blending on, SRCALPHA / INVSRCALPHA, so its vertex alpha reaches the blend [V live,
D7VK rig: execute breakpoints on `SetRenderState` and `RenderWater` over ~2 s]. In every frame the last ALPHABLENDENABLE /
SRCBLEND / DESTBLEND writes before the water were the 1 / 5 / 6 of `RenderObjects` (0x56B483..0x56B49D), with no later write. The
check is listed in [evidence/live-checklist.tsv](evidence/live-checklist.tsv).

## 6. Textures: `CTexture` and `CTextureManager`

### 6.1 Objects [V]

`CTexture` (0x68 bytes, created by `CTextureManager::CreateByKind` 0x691810):

- the CObject header;
- name +0x1C;
- width / height +0x20 / +0x24 (of the loaded level 0);
- byte size +0x28;
- the MMP extra block +0x2C (`CArray<byte>`);
- DDPIXELFORMAT +0x3C (dwSize 0x20, chosen by `CRenderDevice::FindTextureFormat`);
- surface +0x5C (`CDXDirectDrawSurface*`, refcounted; +0x10 of it = `IDirectDrawSurface7`);
- +0x60 pixel map (the mmp path never sets it);
- +0x64 last-use time;
- flags +8: 8 = loaded. 0x40 / 0x80 / 0x100 / 0x200 by kind at registration (`RegisterInstant` 0x691AA0: default / 0x3E / 0x3F /
  0x40) -> DDSCAPS2 OPAQUE / HINTSTATIC / HINTDYNAMIC. 0x4000..0x20000 = the alpha bits 0 / 1 / 4 / 8 of the header, after a load.

`CTextureManager` (`CTextureManager::CTextureManager` 0x691140; global g_0x7AF744):

- the `CList` of loaded textures +0xC0 (head = oldest);
- +0xD8 bytes in use, +0xDC budget;
- +0xE0 the shared 64 x 64 shadow scratch texture;
- +0xE4 device;
- +0xE8 mip skip (AppSettings g_0x79BCDC, 0..3);
- +0xEC small-texture flag.

`Init` 0x691500 deletes the loose `textures\*.mmp` skin cache. Then it opens `textures.res`, `redress.res` and `menus.res`.
`SetDevice` 0x6913A0 sets the mip skip, +0xEC = (max texture size < 257) and the budget =
`GetAvailableVidMem(TEXTURE | LOCALVIDMEM) / 10`.

### 6.2 Load path [V]

`CTextureManager::LoadTexture(texture)` 0x6922A0 has 19 callers (terrain, prints, figures, UI). It does this:

1. When the texture is loaded (flag 8), it is done.
2. When `"<root g_0x79BC90>textures\<name>.bmp"` exists, it takes the **BMP path**:
   - The pixel format depends on the kind: 1 / 2 / 3 / 4 / 8 -> ARGB1555 id 0x5551, 6 / 0xD -> 4444, else RGB565 0x5650.
     `FatalError` when the device lacks it.
   - `CTexture::LoadBmpPair` 0x690260 -> `CTexture::LoadFromBmp` 0x68FBF0 reads the 24-bit BMP (`CBitmapDib::LoadStream`) and the
     optional 8-bit alpha BMP `"<dir>\<prefix 0x795BE4><name>.bmp"`. It packs each pixel with `PixelFormat_PackRGBA` into a 16-bit
     surface in system memory. Then `IDirect3DDevice7::Load` copies it into the texture surface.
   - The alpha file is `textures\a_<name>.bmp` (prefix `a_`). It is used only when it is 8-bit; else the texture is opaque (0xFF).
   - There is one level only: no mips, and the mip skip is ignored.
   - `Lock(.., 0x21)` / `Unlock` failures are `FatalErrorHr "Can't lock surface"` / `"Can't unlock surface"`.
   - The byte size +0x28 is **not** set. So BMP textures never count against the cache budget (6.3).
   - The fill loop runs `width` rows of `height` pixels. The two counts are swapped, so only square BMPs fill correctly.
   - The loop walks the source as packed `B G R` triplets with no 4-byte row padding. So widths that are a multiple of 4 are safe
     [I for the source layout, which depends on `CBitmapDib::LoadStream`].
3. Else it takes the **MMP path**:
   - `"<name>.mmp"` comes from the archives (manager vt[19], released with vt[20]) or from the loose file `"%stextures\%s.mmp"`.
   - `CRenderDevice::FindTextureFormat(header)` -> DDPIXELFORMAT +0x3C. The fourcc 0x8888 falls back to 0x4444 when it is not
     supported.
   - The first level is `min(mipSkip, mips - 1)`.
   - `CTexture::LoadMipChain` 0x690430 loads the levels.
   - The loose `.mmp` is read only when no archive has the name. That branch differs: there is no 0x8888 -> 4444 fallback
     (`FatalError "CTextureManager::LoadTexture. Can't ..."` instead), and the mip skip is passed unclamped. A missing file only
     traces and returns 1, with the texture still unloaded. There is no error, and the next `LoadTexture` tries again.

The BMP check comes first. So a loose `textures\<name>.bmp` under the game root overrides every archive.

`LoadMipChain(device, header, firstLevel)`:

- w / h = header >> first. More levels are skipped while the size is > 511 with +0xEC.
- levels = `mips - first` (1 when AppSettings g_0x79BCE0 mipmapping is off).
- It makes a staging surface in system memory: DDSURFACEDESC2 flags 0x1007 (+0x20000 MIPMAPCOUNT), caps
  `TEXTURE | SYSTEMMEMORY` 0x1800 / 0x401808 with mips.
- It makes the managed texture +0x5C: caps 0x11000, caps2 `D3DTEXTUREMANAGE` 0x20000 | the kind hint.
- `CTexture::UploadMip` 0x68FA10 fills the staging chain:
  - FourCC `DXT*` data is copied raw (`CopyToSurface` 0x690970, per level `GetAttachedSurface`) when the device format has
    `DDPF_FOURCC` and the same FourCC.
  - Otherwise it is decoded in software (`UnpackToSurface` 0x690D30): mode DXT1 -> 565 / 555 / 5551 = 0 / 1 / 2, DXT2 / DXT3 ->
    4444 = 3 / 4. Anything else is `"Can't find decode format."`.
  - 0x8888 sources go through `CopyToSurface32` 0x690B30 (row conversion to the 16-bit target).
  - The 16-bit formats are copied.
- Then `IDirect3DDevice7::Load(texture, 0, staging, 0, 0)` runs under the DDraw critical section. Its HRESULT goes to device +8
  and is not checked [V].
- flags |= 8; the surface gets the `SetPriority`-like vt[45](100); the header's extra block is copied to +0x2C.

`MmpHeader::GetMipOffset(level)` 0x6908E0 = `hdr[0x48] + (w * h * bpp / 8) * (4^n - 1) * 4 / (3 * 4^n)`, from the end of the 0x4C
header. `hdr[0x48]` is the "reserved" field of `mmp-format.md`. It is the size of an extra block between the header and level 0.
It is 0 in the shipped files. The texture loader copies the block but never reads it [V]. The block is the skin-cache key (6.3).

Pixel formats: `PixelFormat_ARGB1555 / 4444 / 8888` 0x693850 / 0x6938B0 / 0x693910 build the mask descriptors of `mmp-format.md`
(QU / DD / 0x8888).

### 6.3 Cache [V]

`CTextureManager::TrimCache` 0x694020 runs every 32 ticks from `CWorldClient::Update` (0x56477C). While
`bytesInUse(+0xD8) > budget(+0xDC)`, it unlinks the head of the list (the oldest texture), subtracts its size (+0x28) and deletes
the texture.

- `PurgeOlderThan` 0x692E20 deletes by the +0x64 stamp.
- The lookups are `FindByName` 0x693C60 (case-insensitive, no load), `FindOrLoad` 0x692D30 and
  `FindOrCreateNamed(kind, name)` 0x691D00.
- `ReloadAll` / `ReloadFlaggedAll` rebuild the textures after a device reset.

The composed unit skins:

- `ComposeLayers(dest, names, size)` 0x693010 blends the archive `.mmp` of each layer:
  `2DintMMX` g_0x7AF06C `vt[5](dest, pixels = hdr + 0x4C + hdr[0x48], size^2, isPNT3)`. Its fatal error is
  `"Texture %s dimentions are incorrect"`.
- `ComposeAndSaveLayers` 0x693180 writes the result as `textures\<name>.mmp`. This is the cache that `Init` deletes.

`ComposeAndSaveLayers(outName, recipe, name, altName, mips, fill, format)` [V]:

1. The recipe carries a **key** (bytes + length: the description of the layers) and the layer list.
2. When `<root g_0x7AF460>textures\<name>.mmp` exists and its MMP extra block (`hdr[0x48]` bytes after the 0x4C header) equals
   the key, the file is reused (return 1, outName = name).
3. Otherwise the same test runs on the file of `altName` (outName = altName on a hit).
4. On a miss with no layers, the stale file is deleted (return 0).
5. Else it fills a `size^2` ARGB buffer with `fill` and runs `ComposeLayers`. Then it writes a header (`MMP\0`, `size x size`,
   `mips`, the pixel format 0x5551 / 0x4444 / 0x5650 / 0x8888 / `PNT2` / `PNT3`, `+0x48` = key length), the key itself as the
   extra block, and the mip chain. `2DintMMX vt[2]` converts to 16 bits (mode 2 1555 / 3 4444 / 0 565). `vt[7]` halves the buffer
   for each further level. When the file cannot be created: `FatalError "Can't open file %s to write result"`.

Every level is written at 2 bytes per pixel, so only the 16-bit formats are valid. The callers all pass 3 mips, fill 0 and
0x5551 or 0x4444: `CUnitClientSpecific::BuildSkinTextures` 0x536670, `BuildDamageTextures` 0x5370F0 and
`CWorldClient::PrebuildUnitSkinsAndModels` 0x568800.

So the MMP extra block is the **skin-cache key**. `LoadMipChain` 0x690430 copies the `hdr[0x48]` bytes after the header to
`CTexture +0x2C`. They are only freed afterwards (`Init`, the dtor; `FreeMipTables` 0x691070 is dead code [V]). The texture side
never reads them: it only needs their size, in `GetMipOffset`. Shipped archive files have no extra block.

`CTextureManager::TakeFromReleaseCache` 0x691BF0 (`LoadTextureFromRegistry` in earlier notes) creates nothing [V]:

- It looks in the released-texture cache list `+0xC0` for a texture of that kind and name.
- On a hit, the texture is unlinked, its size `+0x28` leaves the cached-bytes counter, it gets a new id (`RegisterWithNewId`)
  and `IDirectDrawSurface7::SetPriority(100)`.
- A miss returns 0, and `FindOrLoad` 0x692D30 loads the file.

### 6.4 Registries, briefly [V]

`CFileRegistry` reads the `.reg` files (`reg-format.md`):

- `Open` 0x6945A0: `CMappedFile`, magic 0x45AB3EFB.
- `FindData(section, key, type)` 0x6946D0: hash = sum of `tolower(c)` % bucket count. The buckets are 6 bytes
  `{u16 next, u32 offset}`. There is a section table, then key tables. Names have u16 lengths and are compared
  case-insensitively. A key entry is `{u8 type, u16 len, name, value}`. Types: 0 int / 1 float / 2 string / 0x80 float[] /
  0x81 int[] / 0x82 string[].

`CIniFile` wraps `GetPrivateProfileString`:

- `GetString` 0x696030, `GetIntArray`, `GetVec3`, `WriteString` 0x696E60 ...
- 0x696B20 / 0x696C50 are really `GetWordArray` / `GetDwordArray`: arrays of variable length.
- The further list readers fill byte / word / MFC byte / MFC dword arrays and are dead [V]: `CIniFile::GetByteArray` 0x6963F0,
  `CIniFile::GetWordArrayAligned` 0x696610, `CIniFile::GetByteArrayMfc` 0x6969F0, `CIniFile::GetDwordArrayDirect` 0x696D80.

`CWinRegistry` wraps `RegOpenKeyEx / RegQueryValueEx` (`GetDWord` 0x698610, `GetBinFloat` 0x698750, `GetString` 0x6976B0, and the
Set* twins). It works under the HKCU key that the AppSettings use.

## 7. Sky: `CSky` (CWorldClient +0x1AC) and `CSkyObject` [V]

`CSky::CSky` 0x4D9680 runs from `CWorldClient::CreateSky` 0x562F70. The object is
`{+0 CSkyObject* figure, +4 0, +8 CTextureHolder kind 0x3D "sky00", +0xC rotate = 1}`.

`CSky::Render(ctx, cameraPos)` 0x4D96E0 is the first draw of `CWorldClient::Render` (0x569FB7):

1. The figure is placed at `(camera x, camera y, camera z - 16)`.
2. It is rotated about Z by `Game_GetTimeSum() / 3000` rad.
3. Its matrix +0x54 is rebuilt (`Quat_ToMatrix4` 0x4D9AA0) and pushed on the world stack of the context and with
   `MatrixStack_Push(index 1)` 0x4D9B80.
4. The texture is bound (`ctx vt[11]`).
5. `ctx vt[14] DrawFigure(figure, g_0x7AA890, g_0x7AA8A0, 0, 0xFF, 0)`.

`CSkyObject` (`ctor` 0x4D9110) is a `CFigure` with:

- SoA position / normal arrays +0x1C0 / +0x1D0, and index arrays;
- colour arrays per vertex: +0x138 (diffuse) / +0x148 (specular);
- a horizon table +0x220.

The dome mesh is the figure `nask0sky.fig` (0x562F70). `CWorldClient::LoadZone` 0x567AB0 chooses the `Sky00` / `Sky01` variant
per zone [V].

`CSkyObject::Recolour` 0x4D9360 sets the colours. `UpdateDayLight` calls it through `CSky::Recolour` 0x4D9DE0 (0x566633 indoor /
0x566B9C outdoor), with the hour's colours:

- The horizon table (`sqrt(-normal.z)` for vertices whose position z >= 1, else 0) is rebuilt when the vertex count changed.
- A horizon-ring vertex gets diffuse `(r g b, alpha 0)` and specular 0.
- Every other vertex gets diffuse `0xFF r g b` and the second colour.
- So the dome fades into the fog colour (render globals +0x14) at the horizon.

The colours [V, machine code]: `UpdateDayLight` passes (sun direction, `CWorldClient +0x6BC`, the sun colour `+0x6CC`, the hour's
fog colour).

- The diffuse rgb is `+0x6BC`.
- The second colour (`+0x148`, the specular dword) is a **sun glow**: rgb = sun colour x 150 x
  max(0, normal . sun direction)^2, alpha = the vertex's horizon factor x 255.

## 8. Fog of war: `CVisibilityFog` / `CVisFogManager` [V]

`CVisibilityFog` (0x69; `CVisFogManager::CreateByKind` 0x4E2290) is created by `CreateAndRegister` 0x4E28D0 into the manager's
list +0xB8. It has:

- a hash map +0x54 of cells, keyed by `(y << 16) | x` of the 0.5 m AI tile;
- bounds +0x1C.. / +0x30 / +0x3C.

`RebuildCells(grid {x0, y0, rows, w, h})` 0x4E1C60 marks every cell stale. Then every non-zero grid byte revives or creates its
cell (0x20-byte nodes): `{+8 short x, +0xA short y, +0xC world x = 0.5 (x + rand/2^33 - 0.25), +0x10 world y,
+0x14 z = world height (vt[30]) + 0.5, +0x18 alpha 0, +0x1C alive, +0x1D sprite = rand % 15}`.

`Tick` 0x4E1AB0 (slot 6) runs every tick:

- Alive cells ease `alpha = 1 - (1 - alpha)/2`.
- Stale cells halve it and are removed below 0.01.
- The sprite index cycles `(s + 1) % 15`.
- The fog dies (returns 0) when its refcount < 2 and no cells remain. `CVisFogManager::Tick` 0x4E2760 then unlinks it.

`Render(ctx)` 0x4E1EB0:

1. `ComputeBounds` 0x4E1770 when there are > 12000 cells and the bounds are stale.
2. `CViewFrustum::CullBox`.
3. One particle quad per cell: `{x, y, z, size 0.4}` into g_0x7ABA30, and
   `{colour 0xFFFFFF | round(alpha * 255) << 24, uv record g_0x7ABA58 + sprite * 4}` into g_0x7ABA44. They are submitted with
   `ctx vt[17] DrawParticleQuads`.

`CVisFogManager::RenderAll` 0x4E2700 binds the fog atlas texture +0xB0 first. The byte grid comes from the server's visibility
(`CEffectShowVisibility` / player sight; not read here).

## 9. Lightning: `CLightning` (0x514) [V]

`CEffectLightning` (kind 0x4D) owns a `CLightning`. Weather flashes come from `CWorldServer::UpdateEnvironment`.

**Noise tables.** `Lightning_LoadNoiseTables` 0x468A00 reads `gfx.res\lightning.dat` = 32 tables x 400 floats (0xC800 bytes) into
g_0x79CE78. These are the harmonic noise bands that `LightningNoise_BuildTable` 0x4660B0 describes: sums of sines in the bands
1..5 / 10..25 / 25..100 / 100..200 / 200..400, with amplitudes 0.1..0.001.

**Setup.** `CLightning::Setup(from, to, type, demon)` 0x4680D0 (earlier name on this page: `CLightning::Init`; `functions.tsv`
uses the name `CLightning::Init` for 0x466EA0, another function) sets [V]:

- `+0x50C type`: > 0 thin spell bolt, 0 random-branch bolt, < 0 static.
- `+0x510 amplitude`: 0.3 / 0.05; 0.05 when |dz| == 30.
- The main segment +0x5C (`LightningSegment_Init` 0x466820): origin, `dir = (to - from) / count`, side / up orthonormal and
  scaled to min(len, 15), 3 noise seed pairs (`LightningSeed_Init` 0x466190) with the scale 1.5 / 2 / 1 for type > 0 / 0 / < 0,
  seed time = (g_0x7AF61C + g_0x7AFCA8) / 4, 16-byte points.
- Width +0x100 = |type| (x1.5 if < 0, 4 if 0).
- Six branches +0x104 (0xA8 each):
  - Type 0: between copies of from / to, shifted by one shared random offset (each axis uniform in +-5 % of the length). Widths
    `2.45 + 3.5 * U[0, 0.8)` = 2.45..5.25.
  - Otherwise: from `f * from + (1 - f) * to` to `to`, with `f` = {0.2, 0.3, 0.5, 0.8, 0.9, 0.9}. So the branches start 80 / 70 /
    50 / 20 / 10 / 10 % of the way along the bolt. Widths `(0.7 + U[0, 0.8)) * |type| / 2`.
- Then `Update`, and `ComputeBounds` 0x467150 (+-1). The cull radius +0x34 is the length of the max corner of the bounds.
- The textures (kind 6): `SmtgLight` / `Lightning`, or `DemonLight` / `DemonLightning`.

**Update.** `Update` 0x4672E0 runs `UpdatePoints` 0x466CE0 on the main segment (time / 4, scale 1.5 / 1 / 2 by type). That is
`LightningSegment::EvalNoise` 0x4662C0 [V]:

- For each axis (x, y) there is a ring of three seeds. Each seed is two table indices (`ISAAC & 15`) with two weights
  (`U[-1, 1)`, normalised to unit length, times the scale).
- The seeds shift by one (a new random seed enters) per whole time step since the segment's seed time, at most 100 steps.
- `offset[i] = sum over the 3 seeds of bspline_k(t) * (w0 table[idx0][i] + w1 table[idx1][i])`, with the quadratic B-spline
  weights `t^2/2`, `t + 1/2 - t^2`, `(1 - t)^2 / 2` of the fractional step `t`.
- **Plus** a fresh random pair from tables 16..31 at weight 1 on every call. This is the flicker from frame to frame.
- -> `point i = origin + i dir + dx side + dy up`.
- The branches are anchored again at offsets along the main bolt that are animated by sines (frequencies 0x787C90), and aimed
  again. Their points are computed the same way.

**Render.** `Render(ctx)` 0x467AD0 [V]:

1. Cull box.
2. `Update` when type >= 0.
3. `ctx vt[16] DrawTexturedPolyline(points, width, .., |dir| * count * 0.6, random frame 0..3 * 0.25, 0.25)` for the main bolt
   and the 6 branches. Static bolts are drawn without the width / frame terms.
4. `RenderGlow` 0x467590 at the far end, and also at the origin for type 0:
   - 8 quads stacked **towards the camera** (g_0x79B2C4); quad i is at `pos + toCamera * size * i/8`.
   - Quad size `size * sqrt(1 - (i/8)^2)`; size = clamp(len * 0.11, 0.5, 1.2) for spell bolts.
   - Colour 0xA0FFFFFF.
   - Atlas frame `(world +0x64 tick + round(15 pos.x) + 2i) % 15`, of the 15 cells of a 4 x 4 atlas
     (u = (c & 3) / 4, v = 0.75 - (c >> 2) / 4).
   - The glow texture is bound through ctx vt[11], then `DrawParticleQuads` (ctx vt[17]).

## 10. Prints (decals) and the receiver mesh

### 10.1 `CPrintDecal` and its three kinds [V]
The base layout is 0x8C bytes. The vtables have 3 slots: Update / Read / Write.

| off | field |
|---|---|
| +4 | mesh built |
| +5 | active |
| +8 / +0xC | centre |
| +0x10 / +0x14 | half extents |
| +0x18 | growth per tick |
| +0x1C | ttl (short) |
| +0x20 | `std::string` texture name |
| +0x2C | texture |
| +0x30 / +0x34 | atlas origin |
| +0x38 / +0x3C | atlas cell size |
| +0x40 | uv rotation |
| +0x44 | rectangle angle |
| +0x48 | edge fade byte |
| +0x4C | opacity |
| +0x50 | max opacity |
| +0x54 | colour |
| +0x58 | life0 |
| +0x5C / +0x6C / +0x7C | the receiver mesh arrays (xyz SoA blocks, uv, ushort indices); counts +0x60 / +0x70 / +0x80 |

The vtables are: **0x73F754 = CBloodPrint**, **0x73F760 = CFootPrint**, **0x73F76C = CFirePrint**. The constructors set them
(0x6CF660 / 0x6CFBA0 / 0x6CFEA0). The Read / Write names in `functions.tsv` were swapped; they are now corrected (section 13).

| | CBloodPrint 0x6CF660 (0x9C) | CFootPrint 0x6CFBA0 (0x94) | CFirePrint 0x6CFEA0 (0x8C) |
|---|---|---|---|
| texture / atlas | `bloodprints`, 4 x 4 cells of 0.25 (cell bits from prints.db) | `footprints` or `footprints%d` (unit type +0x90), 16 x 8 cells (1/16 x 1/8) | `fireprints`, 2 x 2 cells of 0.5 (random cell) |
| uv rotation +0x40 | random k pi/2 | 0 | k pi/2 of the random cell |
| angle +0x44 | random, spins by +0x8C = pi/180 * 30 / ttl per tick | the unit's direction | parameter |
| growth | `(sizeMax - size0) / growTicks`, growTicks +0x90 = min(ttl/2, 45); the mesh is rebuilt every tick while growing (`CBloodPrint::Update` 0x6CFA20) | 0 | 0 |
| colour +0x54 | the light colour of the moment (world +0x6CC) | 0xFFFFFFFF | 0xFFFFFFFF |
| creator | `CWorldClient::AddBloodPrint` 0x56CE90 (gate `EnableBloodprints` g_0x79BD50), list +0x1B8 | `CWorldClient::AddFootPrint` 0x56D150 (`EnableFootprints` g_0x79BD4C), +0x1BC | `CWorldClient::AddScorchPrint` 0x56D4C0 (`EnableFireprints` g_0x79BD54), +0x1C0 |

`CPrintDecal::Update` 0x6CECD0 (footprints, scorch):

- `ttl--`; extents += growth;
- `opacity = (1 - clamp01((life0 - ttl) / life0)) * maxOpacity`;
- a ttl <= 0 lets `CWorldClient::Update` delete the print.

Every print takes `CTerrain::GetEdgeFadeAlpha` at creation.

### 10.2 `prints.db`: `CPrintsDb` 0x6D0250 (global g_0x7C89C8) [V]

`CPrintsDb::Load(dataDir)` 0x6D0630 runs once, from `main` (0x45707D):

1. It opens `<dataDir>database.res`. On failure: `FatalError "Can't open database file %s"`, naming `databases.res` (a typo).
2. It opens `prints.db` (on failure: `"Can't open terrain prints database"`).
3. Archive tags 1 / 2 / 3 are the `BloodPrints` (0x28-byte records) / `FootPrints` (0x34) / `FirePrints` (0x28) blocks of
   `database-format.md`. They go into the vectors +0 / +0x20 / +0x40, with name -> record hash maps (+0xC / +0x2C / +0x4C).

A 0x28 record is `{int, std::string terrain type name, +0x10 scale, +0x14 / +0x18 ids, +0x1C..+0x24 night variant}`
([notes/shadow-receivers.md](notes/shadow-receivers.md)). The AddTerrainPrint functions look the terrain tile type up by name
(`CTerrain::GetMaterialAt`), for the opacity, the lifetime and the fade of a print. (The old names `CDatabase` /
`CPrintManager::~body` meant this class.)

### 10.3 Drawing a print: `CPrintDecal::Render` 0x6CEDE0 and the shadow code [V]

An inactive print draws nothing.

When the mesh is not built:

1. `z0 = CBridgeManager::GetHeightAt(world +0x1D4, x, y, terrain height (world vt[27]))`.
2. The rectangle's 4 corners (half extents rotated by +0x44; SoA `x[4] y[4] z[4] w[4] = 1`) are placed at z0.
3. They go to `CWorldClient::BuildShadowReceiverMesh` 0x56C750 (earlier name: RenderShadowVolume) with
   `(light (0, 0, -1), pos (x, y, z0 + 1), radius 0, corners, the three arrays, bridgeCheck = 1, objects = 1)`. This function is:
   - `ShadowProjector::Build` 0x4D8000;
   - `CTerrain::BuildShadowReceiverMesh` 0x6CCF20, skipped when the point is on a bridge quad (`CBridgeManager::IsOnQuad`
     0x561050);
   - the bridge parts (below);
   - `ClipBuf::Finish` 0x4D89A0.
4. Every uv is rotated about (0.5, 0.5) by +0x40 and mapped into the atlas cell. Every z += 0.01.

The mesh is built once (`+4 = 1`). `CBloodPrint::Update` clears the flag while the print grows. Then the draw:

1. The colour's alpha byte = `round(opacity * 255)`.
2. `CRenderDevice::SetTextureByDesc(stage 0, +0x20)`.
3. `CRenderDevice::DrawTrianglesTransformed` 0x4EA4A0 (earlier name: DrawQuadBatchClippedB)
   `(xyz, uv, blocks, indices, count, colour, edgeFade << 24, 0, zScale 1.0)`, with z-write off and the state block g_0x7AEDD8
   (texture x diffuse, alpha texture x diffuse).

The prints are drawn after the units and before the shadows and the water. A print centred on a bridge quad gets no terrain mesh,
only the bridge parts.

**ClipBuf / ShadowProjector** (global g_0x7AF488, 0x7C bytes; [notes/shadow-receivers.md](notes/shadow-receivers.md) section 1-3,
checked again):

- `Build` makes the prism of the rectangle along the light. The u / v axes +0xC / +0x18 are the rectangle edges with their light
  component removed, divided by their squared length. `cap = -((pos - L * 0.33 a) . L)` at +0x68.
- `BuildShadowReceiverMesh` slides the rectangle up the light ray to the highest vertex of the covered box (1-cell margin, clamped
  to the map). Corners 0, 2, 3 move by `L * dz`; the fourth is `c0 + c2 - c3`. This repeats until the highest ground vertex of
  the new box no longer rises [V].
- Then `ReserveForTriangles(((nx+1)(ny+1) + 5(nx+ny+1)) * 4)` 0x4D8780.
- It feeds the two triangles of every 1-unit cell (`v00 v10 v11`, `v00 v11 v01`, `GetVertex` layer 0) through
  `ClipTriangleA` 0x4D8490 -> `ClipStage1` 0x4D7BD0 (cap, u >= 0, v >= 0) -> `ClipStage3` 0x4D71D0 / `ClipStage2` 0x4D74B0
  (1 - u, 1 - v). The clipping is `Triangle_ClipByPlane5` 0x4D6E90 (Sutherland-Hodgman on `x y z u v`) with
  `ClipVertex_Interpolate5` 0x4D7140.
- `ClipBuf::AddVertex` 0x4D6C50 stores x / y / z in SoA blocks of 4 (`x[4] y[4] z[4] pad[4]`) and `(u, v)` in the second array.
  The indices are a running counter (no sharing).
- `Finish` trims the counts and detaches the arrays.

The same functions build the unit / object shadow receivers (`CObject3DClientSpecific::RenderShadow` 0x51CE60, renderer.md).

The object-receiver branch is **live**. With `objects = 1`:

1. It walks the list of walkable bridge quads (`CWorldClient +0x1F4` = bridges +0x20).
2. It takes the owner object of each quad (world vt[40] by id).
3. When the owner's bounding sphere meets the prism (`ShadowProjector::SphereVsPrism` 0x4D7F60), it clips the owner's part
   triangles in (`ClipTriangleB` 0x4D85F0).

So prints and unit shadows lie on bridges too. There is no de-duplication per owner. A building with several walkable quads has
its parts clipped once per quad, which stacks the print / shadow geometry there. The duplicate triangles were seen in the running
game [V live] (world-client-players.md 8).

`CBitmapDib` (0x3C bytes, runtime class "CDib"; vt 0x744288) is the BMP / DIB helper of the BMP texture path and of the screenshot code:

- `LoadFile` 0x6D4D40 maps a `.bmp`.
- `LoadStream` 0x6D5910.
- `LoadMmpMipLevel` 0x6D5BF0 decodes one DXT1..5 mip of an MMP into a 16-bit 565 DIB. The DXT alpha blocks are skipped. DXT1
  3-colour blocks give black for index 3. 4444 is repacked to 555 without alpha. PNT2 becomes a 32-bit DIB with masks 0xFF /
  0xFF00 / 0xFF0000. Its errors are `AfxMessageBox "read error 1"` / `"wrong level for mipmap"`. It is **dead in this build**: its
  only caller `CBitmapDib::LoadMmpLevelFromStream` 0x6D6800 has no caller and no vtable slot.
- `FromSurface` 0x6D6D40.
- `WriteBmp` 0x6D5AC0.

## 11. The two small databases (data, not rendering) [V]

| class | file (in `database.res`) | blocks (Archive tags) | record sizes | readers |
|---|---|---|---|---|
| `CPrintsDb` 0x6D0250 (g_0x7C89C8), `Load` 0x6D0630 | `prints.db` | 1 BloodPrints, 2 FootPrints, 3 FirePrints | 0x28, 0x34, 0x28 | `CWorldClient::AddTerrainPrint` 1 / 2 / 3 |
| `CAcksDb` 0x6D7220, `Load` 0x6D7620 (once from `main` 0x45706C) | `acks.db` | 1 Answers, 2 Cryes, 3 Others | 0x1C4 (`AcksAnswer`, 0x6DC000), 0x5C, 0x38 | `CUnit::PlayAck` 0x6D8430 (was CAcksDb::PlayUnitHitSound: unit event code -> sound list, combat.md 9), `FindUnitRecord` 0x6D8A40 (the unit's prototype name + gender) |

Each block is a `std::vector` of records with a name -> record hash map (+0xC, +0x2C, +0x4C).

After loading, `CAcksDb::Load` gives every record an **ack id -> voice-line list** map at its own +0xC [V]. The lists are 0xC-byte
vectors of 0x28-byte line records `{wav path, weight, subtitle, text id}` (= `AcksUniqueType` of `database-format.md`).

Answers (0x1C4) have 35 lists at `+0x20 + k * 0xC`, where k is the column order of the spreadsheet, Select .. ShopNo:

| ack ids | lists (Answers columns) |
|---|---|
| 0x00..0x15 | +0x20..+0x11C: Select, Move, Attack, Cast, Loot, UseObj, Steal, Follow, UsePot, ChPos, NoWay, CntChPos, NoPath, CantCast, CantTele, SkiFail, NoTarget, ComplSp, DecToAtt, OutStam, ArmCrip, LegCrip |
| 0x16..0x1B | none (0) |
| 0x1C..0x1F | +0x128 Bored, +0x134 Unknown, +0x140 Overload, +0x14C Injured |
| 0x20 / 0x21 / 0x22 | +0x170 WearCrip, +0x17C AttInDef, +0x188 WaitFoll |
| 0x23 / 0x24 | +0x158 BigAtt, +0x164 ArmorCrip (`PlayAck` also plays `weapons\crash.wav`) |
| 0x27 / 0x28 / 0x2A | +0x194 Scenario, +0x1A0 StealEmp, +0x1B8 ShopNo |
| 0x29 | not in the map: `PlayAck` reads +0x1AC (the column DBEditor calls ShopYes) directly; its elements are 0x2C-byte **hit sound** records (`HitSoundTable::PickRandomMatching` 0x6D88E0: percent +0, environment flags +0x28), played only when the unit's weapon flags `& 0x3C0000` are 0x100000 / 0x140000 / 0x180000 |

- Cryes (0x5C): 0x2E..0x32 -> +0x20 Agress, +0x2C Suspect, +0x38 Kill, +0x44 Rest, +0x50 InAgress.
- Others (0x38): 0x2C Talk +0x20, 0x2D Rest +0x2C.

`CUnit::PlayAck` 0x6D8430 picks the table by the id range: < 0x2A Answers, < 0x2E Others, <= 0x32 Cryes. The ids 0x25 / 0x26 only
play `weapons\timecrash.wav`.

The many `Db*Vector_*` / `StrHashSet_*` functions around 0x6D1000-0x6E0000 are the STLport instantiations of these containers.

## 11b. Terrain ambient sounds: `CTerrain::UpdateAmbientSounds` 0x6CB390 [V]

`CTerrain::Tick` runs it every tick when terrain flag 8 is set. The table at 0x7969D0 has one 0x18-byte entry per tile type
(0..15): `{+0 type name, +4 one-shot count (filled by Load), +8 float weight, +0xC redirect type (-1 = itself), +0x10 pan limit,
+0x14 one-shot chance %}`. The retail values, read from the exe:

| tile type | name | weight | chance % | | tile type | name | weight | chance % |
|---|---|---|---|---|---|---|---|---|
| 0 | Grass | 1.0 | 6 | | 8 | "" (outside the map) | 0 | 0 |
| 1 | Ground | 1.0 | 6 | | 9 | snow | 1.0 | 6 |
| 2 | Stone | 1.0 | 6 | | 10 | Ice | 3.0 | 6 |
| 3 | sand | 1.0 | 6 | | 11 | DryGrass | 1.0 | 6 |
| 4 | rock | 1.25 | 4 | | 12 | SnowBall | 1.0 | 6 |
| 5 | field | 1.0 | 6 | | 13 | lava | 3.0 | 0 |
| 6 | water | 3.0 | 6 | | 14 | swamp | 3.0 | 7 |
| 7 | road | 3.0 | 6 | | 15 | rock | 1.25 | 4 |

Every redirect is -1. The pan limits are the floats 30.0 / 100.0 (8, 13, 14, 15, 4, 6 = 100.0). They are real floats: the bytes at
0x7969E0 are `0x41F00000` = 30.0, so the loops do pan [V].

One pass:

1. The listener `P` and the forward vector `F` come from the sound manager (g_0x7AF784 +0x250 / +0x25C). The listener sector is
   `(sx, sy) = round(P) >> 5`.
2. For each of the 3 x 3 sectors around it (`GetSector(x, y, 2, 1)`; a missing one counts as type -1):
   - centre `c = ((x + 0.5) * 32, (y + 0.5) * 32, max(ground z, water z))`, `d = c - P`;
   - the dominant type = argmax over t of `sector.histogram(+0x374)[t] * weight[t]` (added into slot `redirect[t]` when >= 0);
   - proximity `p = (2304 - min(dx^2 + dy^2, 2304)) / 2304 * 100` (48 units);
   - the record of that type gets `sumSq += p^2`, `count++`, and `vec = d` (overwritten, not summed).
3. The 16 type records are sorted by `sumSq` (qsort with `Compare_ByFloat10Desc_6CB360` 0x6CB360). The first three with
   `sumSq > 0.001` are kept. For each of them:
   - `vec += p * d` over the 9 sectors of that type. So the raw `d` of the last sector is counted once more (a harmless quirk).
   - volume = `min(100, round(sqrt(sumSq)))`.
   - pan = `acos(F.vec / |vec.xy|)` folded into 0..pi/2, times `100 / (pi/2)`, negative when `F.y * vec.x < F.x * vec.y`. Then it
     is clamped to `+-panLimit` and rounded.
4. One-shot: when `ISAAC % 100 + 1 <= chance`, it takes a random sector of the 9 with that type (`3 (r % 3) + r' % 3`, retried
   until the type matches). When the count is non-zero, it calls
   `Play3D("ambient\<world>\<type>\<daytime>\<n>.wav", priority 1, pos = P + d + (U(-16, 16), U(-16, 16), 0), ranges 32 / 48)`.
   - `<daytime>` = `Terrain_DayTimeName` 0x6CBC00: day 6..18 h, morning 2..6, evening 18..22, else night.
   - `n` comes from an ISAAC word and the count of the day folder.
5. Loops:
   - A kept type that already plays in one of the three slots (types +0xAD4[3], handles +0xAC8[3]) only gets
     `SetChannelVolume(handle, volume, pan)`.
   - A new one starts `Play2D("ambient\<world>\<type>\circle.wav", priority 1000, volume, pan, loop)`.
   - Slots whose type is no longer kept are stopped.
   - The kept types / handles are stored.

One quirk [V, machine code + shipped data]: the one-shot count comes only from the `day` folder (Load counts
`ambient\<world>\<type>\day\<i>.wav`). The other day-times have their own numbers of files. In vanilla `sfx.res`, Ingos Ice /
Snow / SnowBall have 15 day files but 3 night files, and Gipat grass has 16 / 19. So at night most Ingos one-shots name a missing
file (nothing plays), and some Gipat night files are never used [I from the shipped folders]. `water` and `lava` have no day
folder (count 0: loop only).

## 12. What is not known

All the open questions of the earlier versions are settled (see section 13). These smaller points are still open:

- Whether the stacked duplicate print / shadow triangles on bridges look darker was not checked (10.3).
- The source layout of the BMP fill loop is inferred [I]: it depends on `CBitmapDib::LoadStream` (6.2).
- The effect of the day-folder count on the night one-shots is inferred from the shipped folders [I] (11b).

## 13. Corrections to earlier notes

History of this page:

- The first version was written on 2026-10-28. It builds on [notes/terrain-light.md](notes/terrain-light.md), the lighting pass
  of 2026-10-24.
- 2026-11-03: the double slope of `TraceSunRay` was settled from the machine code (4.3). Retail never runs the trace.
- The rig bursts of 2026-10-25 settled the 0.8 s stripes of `docs/water.md`: they are the tile cycle, the water texture frames
  (5.4). An earlier text said the tile cycle runs "every 3rd frame at 60 FPS". That was wrong: it runs on ticks.
- 2026-11-06 (the T5 deep read and other rounds of that day):
  - The deep read checked `CTerrain::Load` (2.1), `TerrainSector_Animate` (5.3), the BMP path and the loose `.mmp` branch and the
    `IDirect3DDevice7::Load` HRESULT (6.2), `ComposeAndSaveLayers` (6.3), lightning (9), the receiver slide of
    `BuildShadowReceiverMesh` and `CPrintDecal::Render` (10.3), `CBitmapDib::LoadMmpMipLevel` (10.3), the acks maps (11) and the
    ambient sounds (11b).
  - The sp-ds round cross-checked the `.sec` format (2.2) and the LOD 0 seams (3.4).
  - `SetVisibleArea` replaced the dead `SetVisibleQuad` as the visibility rule (3.3). The exact edge rule of `SetVisibleQuad`
    was an open question; it no longer matters, because the function is dead code.
  - The wcp-net round found that the object-receiver branch of 10.3 is live. The duplicate triangles were confirmed live the
    same day (world-client-players.md 8).
  - The sky colours were read in the machine code: the second colour array (+0x148) is a sun glow (7). The sky dome figure
    `nask0sky.fig` was settled too.
  - The MMP extra block was found to be the skin-cache key (6.3).
  - `CTextureManager::LoadTextureFromRegistry` 0x691BF0 was renamed `TakeFromReleaseCache` (6.3).
  - The `TerrainSector +0x390` field and the initial value 1 of `CTerrain +0x218` were settled (3.1).
  - The blend of the water pass was narrowed in the code, then checked live on the D7VK rig (5.5).
  - The pan limit of the ambient loops was checked in the exe bytes. A draft of the same day said it was an int read as a float;
    that was wrong (11b).
- 2026-11-07: the sun object's `+0x24` in the under-water sun attenuation was checked live: it is 0 (4.2).
- Round T7 g14: `FreeMipTables` 0x691070 is dead code (6.3); the further `CIniFile` list readers are dead (6.4); the `CBitmapDib`
  layout and three `functions.tsv` names were corrected (table below).
- Section 3.3 said earlier that the wrapper 0x6CA170 was missing from the function database. `functions.tsv` now lists it as
  `CTerrain::SetVisibleSegment_6CA170`.

| file | wrong | right |
|---|---|---|
| `functions.tsv` (TerrainSector_ctor / dtor / FreeData / BuildMesh / RenderSectors) | "4 LOD strip groups" at +0x2CC.. | 4 **quarter** groups: `CArray<CByteArray>` at +0x2C4 + q*0x14 (edge flags per pass) and `CArray<Vector10>` at +0x314 + q*0x14 (9 triplets per tile per pass); the LOD is chosen at draw time |
| `functions.tsv` TerrainSector_BuildMesh / SetTile / Pack / GetMaterialAt | "+0x1A4 texture index" | +0x1A4 holds the 14-bit **tile id**; the texture index is derived (`id / tilesPerTexture`, pages beyond the count) |
| `functions.tsv` TerrainSector_BuildVertexTileLinks | a sector function | `CTerrain::BuildVertexTileLinks`: `this` is the terrain (called from `CTerrain::Init`), the links live at CTerrain +0x1E8 |
| `functions.tsv` CFootPrint::Write / Read 0x6CFAC0 / 0x6CFB40, CBloodPrint::Write / Read 0x6CFE10 / 0x6CFE60, CPrintDecal2::Update 0x6CFA20 | vtable 0x73F754 = footprint | 0x73F754 is **CBloodPrint** (ctor 0x6CF660), 0x73F760 CFootPrint, 0x73F76C CFirePrint: the four Read / Write names swap, 0x6CFA20 is `CBloodPrint::Update` ([notes/shadow-receivers.md](notes/shadow-receivers.md) had this right) |
| `functions.tsv` + `findings.md` CTextureManager::TrimCache | "+0xDC size, +0xD8 budget" | +0xD8 = bytes in use, +0xDC = budget (free video memory / 10) |
| `functions.tsv` CTexture::Load / FillSurface | "picks the .mmp variant" / "loads the .mmp image" | the **BMP** path: `LoadBmpPair` / `LoadFromBmp` read a 24-bit `.bmp` plus an 8-bit alpha `.bmp`; the mmp path is `CTextureManager::LoadTexture` -> `LoadMipChain` |
| `functions.tsv` CTexture::GetMipOffset | a CTexture method, "level 0 = +0x48" | `MmpHeader::GetMipOffset`: `this` is the MMP header, level 0 starts `hdr[0x48]` (the extra block size) bytes after the 0x4C header |
| `functions.tsv` CDatabase / CDatabase2 / CDatabaseTables / CPrintManager | generic database classes | `CPrintsDb` (prints.db), `CAcksDb` (acks.db), `AcksAnswer` (the 0x1C4 record) |
| `functions.tsv` CBitmapDib::LoadMipLevel | "mip level data of a BMP stream" | an **MMP** stream: DXT1..5 decoded into a 16-bit 565 DIB |
| `functions.tsv` TerrainLayer_SetHeight 0x6CC7F0 | "layer height field" | `CTerrain::SetMaterialHeight`: the water level of one material through the per-sector delta table; called only by `WaterLevels::Read` |
| `functions.tsv` CSkyObject::UpdateTransform / SkyBlend_ctor / SkyHolder_Rebuild | methods of the dome | `CSky::Render` / `CSky::CSky` / `CSky::Recolour`: `this` is the 0x10-byte holder at CWorldClient +0x1AC |
| `findings.md` (CTerrain layout) | "+0x1fc sector CList (LRU, 0xf0 frames)" | correct, but the stamp counts **ticks** (`CTerrain::Tick`), not rendered frames |
| `docs/water.md` | "the specular colour from a 512-entry sine table driven by the wind and the phase table" | right; add: the band travels with +0x288 (+0x28C = -0.15 x wind strength per tick) and is drawn only on the positive half of the sine, the x / y drift uses a separate `sin(col pi/4 + t/20)` term, flat (type 4) water never drifts |
| [notes/terrain-light.md](notes/terrain-light.md) 1.2 | "+0x2B4 water tile map; +0x2CC.. 4 LOD strip groups" | +0x2B4 = water **material** per tile (int, -1 none); quarters as above |
| [notes/terrain-light.md](notes/terrain-light.md) 1.1 | "+0x15C resource reader; +0x1C8 [4] / +0x1D8 [4] ... (0x48 bytes per tile = 9 u,v pairs)" | the 18 floats are `u[9]` then `v[9]`, not interleaved pairs |
| this page 2.1 (T5 deep read 2026-11-06) | "keeps the path and the file stem" (stem from the archive) | the stem +0xF8 is the first `*.mp` entry listed **inside** the archive; +0xFC = the path without extension; the animated map +0x14C has `tileTypeCount` entries and the file's tile ids are not bounds-checked |
| this page 3.4 (sp-ds cross note, checked) | only LOD 1 stitches its seams | LOD 0 also stitches: 7 triangles for tiles with edge flag 1 / 2 when +0x174 / +0x178 is set |
| this page 5.3 / 5.4 | "every frame", tile cycle "every 3rd frame, 0.8 s at 60 FPS", `angle = wavePhase + wind . (col, row) + phase` | `TerrainSector_Animate` runs once per 55 ms **tick** (from `CTerrain::Tick`), tiles every 3rd tick; the angle adds `fmod(wind . firstWaterVertex, 2 pi)` and `fmod(wavePhase * material amplitude, 2 pi)` (the band speed scales with the material amplitude); the tile start roll is ISAAC; chance table: swamp 5, type 15 9, others 1000 |
| this page 6.3 / 12 | "the MMP extra block is copied but never read; no file has one" | it is the **skin-cache key**: `ComposeAndSaveLayers` writes the layer recipe there and compares it to reuse `textures\<name>.mmp`; only the texture loader ignores it |
| this page 9 | branch widths 2.45..5.95; branches from `lerp(from, to, f)`; textures "6 frames each"; glow quads "along the bolt direction", frame `(tick / 2) % 15` | widths 2.45..5.25; branches start at `f * from + (1 - f) * to` (80 / 70 / 50 / 20 / 10 / 10 % along); 6 is the texture kind; the glow quads stack towards the camera; frame `(world tick + round(15 x) + 2i) % 15` |
| this page 10.3 (wcp-net cross note, checked) | "the object-receiver branch (`ClipTriangleB`, list `CWorldClient +0x1F4`) is dead code"; `RenderShadowVolume`, `DrawQuadBatchClippedB` | the branch is live: bridge quad owners' parts receive prints and shadows (no per-owner de-dup [V live 2026-11-06]); the functions are `CWorldClient::BuildShadowReceiverMesh` 0x56C750 and `CRenderDevice::DrawTrianglesTransformed` 0x4EA4A0 |
| this page 11 + `structs.tsv` AcksAnswer +0xC / +0x1AC | "sound-kind ids 0..0x18; ids 0x16..0x18 have no list"; +0x1AC `linesShopYes` | the id map covers ack ids 0..0x2A (Answers), 0x2C / 0x2D (Others), 0x2E..0x32 (Cryes), table in section 11; +0x1AC holds 0x2C-byte hit-sound records used for id 0x29 |
| `structs.tsv` CBitmapDib, `functions.tsv` CBitmapDib::LoadFile 0x6D4D40 | size 0x48, file / mapping / view at +0x3C / +0x40 / +0x44 | size 0x3C (runtime class "CDib" g_0x796CD0); the handles are +0x2C / +0x30 / +0x34, HPALETTE +0x38, CreateDIBSection HBITMAP +8 [V, T7 g14] |
| `functions.tsv` CBitmapDib 0x6D54D0 / 0x6D5480 / 0x6D4A60 | DeleteObjects / Bitmap_CreateDDB (CreateDIBitmap) / GetStaticHeader | CreatePalette (LOGPALETTE from the RGBQUADs) / Bitmap_CreateDibSection (dead) / GetRuntimeClass [V, T7 g14] |
| `functions.tsv` 0x694130, 0x694520, 0x6946B0 | StringHashSet_ClearNodes / Record_InitFields / MappedResource_ResetKeep | CTextureManager release-cache CList RemoveAll / CFileRegistry::ctor / CFileRegistry::Close [V, T7 g14] |
| `functions.tsv` CString::MakeUpper 0x700EFE / MakeLower 0x700EEC, `_strupr` 0x6EC8A8 / `_strlwr` 0x6EC81E | the names | swapped: 0x700EFE (35 callers) lower-cases (`_mbslwr`, LCMAP_LOWERCASE), 0x700EEC upper-cases (no caller) |
| `functions.tsv` 0x6CB390 purpose / this page | ambient loops "pan from the listener's forward vector" | correct; the pan is clamped to the record's float limit `+0x10` (30.0 or 100.0; checked in the exe bytes 2026-11-06: not an int read as a float, as a same-day draft said) (section 11b) |

## 14. Function index

In this table, `X::ctor` / `X::dtor` stand for the constructor / destructor (`X::X` / `X::~X` in `functions.tsv`).

| addr | name | one line |
|---|---|---|
| 0x6BE3A0 | Terrain_PlaneZAt | z of the plane through three vertices (GetHeightAt) |
| 0x6BF4A0 | Terrain_RectToSectorRect | vertex rect -> sector rect + local ranges |
| 0x6BF5F0 / 0x6BF8A0 | TerrainSector_ctor / dtor | the 0x394-byte sector |
| 0x6BFB20 | TerrainSector_CullFrustum | sector and quarter boxes vs the view frustum |
| 0x6BFB80 | TerrainSector_UpdateLodSeams | seam flags against coarser neighbours |
| 0x6BFC80 | TerrainSector_TransformVertices | 17 x 17 per quarter through the 3DfpFPU projection |
| 0x6BFF40 | TerrainSector_Draw | FVF 0x1C4 vertices + LOD / seam index patterns, DrawIndexedTriangles |
| 0x6C1390 | TerrainSector_SetLod | +0x170 |
| 0x6C13A0 | TerrainSector_Load | the `.sec` file |
| 0x6C1C00 | TerrainSector_BuildMesh | records, tiles, quarters, strips, bounds |
| 0x6C30E0 | TerrainSector_ApplyMaterialHeightDeltas | water level deltas |
| 0x6C31C0 | TerrainSector_LightVertexDynamic | point lights -> DIFFUSE / SPECULAR |
| 0x6C36B0 | TerrainSector_LightVertexSun | ambient / sun / shadow / water -> sun colour |
| 0x6C3A00 | TerrainSector_Relight | both layers, a vertex range |
| 0x6C3DD0 | TerrainSector_EnsureState | build / relight on demand |
| 0x6C3E30 / 0x6C3E50 | TerrainSector_ScheduleRelight / TickRelight | staggered relights |
| 0x6C3E80 | TerrainSector_Animate | tile cycling, water waves |
| 0x6C42A0 / 0x6C4310 | TerrainSector_Pack / PackVertex | `.sec` writer (editor leftover) |
| 0x6C4620 / 0x6C4660 | TerrainSector_SetTile / GetTile | tile id + rotation |
| 0x6C5150 / 0x6C5230 | TerrainVertex_FreeLightLinks / LightLinkNode_Free | the 16-byte light-link pool |
| 0x6C53C0 | CTerrain::GetTileUVs | the rotated UV table of a tile |
| 0x6C5430 / 0x6C54D0 / 0x6C5620 | CTerrain::Init / Done / InitFields | |
| 0x6C57E0 | CTerrain::BuildWaveTable | 33 x 33 phase bumps |
| 0x6C5AA0 / 0x6C5EA0 | CTerrain::LoadTextures / ReleaseTextures | textures + materials per pass |
| 0x6C6230 / 0x6C6330 / 0x6C6460 | CTerrain::RenderOpaque / RenderWater / RenderSectors | the passes |
| 0x6C66E0 | CTerrain::SelectSectorLod | LOD1 / LOD2 distances |
| 0x6C67E0 | CTerrain::SaveModifiedSectors | editor leftover |
| 0x6C68B0 / 0x6C7750 | CTerrain::Load / Unload | the `.mp` header |
| 0x6C7940 | Terrain_BuildTileUVs | u[9], v[9] of a tile |
| 0x6C7A80 | CTerrain::BuildVertexTileLinks | vertex -> tiles |
| 0x6C7D70 / 0x6C7EB0 | CTerrain::SetWindStrength / SetWind | wave parameters |
| 0x6C7FF0 / 0x6C80C0 | CTerrain::AllocSectorGrid / FreeSectorGrid | |
| 0x6C8140 / 0x6C84E0 | CTerrain::GetSector / UnloadAllSectors | the MRU cache |
| 0x6C85A0 / 0x6C8680 / 0x6C8930 | CTerrain::GetVertex / GetHeightAt / GetGroundAndWaterDepth | height queries |
| 0x6C8990 | CTerrain::SnapQuadsToGround | editor / object placement helper |
| 0x6C8D40 | CTerrain::GetMaterialAt | tile type under a point |
| 0x6C8ED0 / 0x6C9290 / 0x6C92C0 | CTerrain::SetSunLight / SetRelightBudget / TraceSunRay | the sun |
| 0x6C9560 | CTerrain::TraceRayToGround | ray vs the height field (picking) |
| 0x6C98F0 / 0x6CA260 | CTerrain::SetVisibleQuad / SetVisibleArea | visible sector ranges |
| 0x6CA5D0 / 0x6CA720 / 0x6CA830 / 0x6CA9C0 / 0x6CAA70 / 0x6CAB50 / 0x6CAC10 | AddLight / RemoveLight / MoveLight / RelinkLightsInSector / PrepareLightRect / RelightRect / TerrainSector_LinkLight | point lights on vertices |
| 0x6CB020 | CTerrain::GetEdgeFadeAlpha | map border fade |
| 0x6CB1E0 | CTerrain::Tick | per tick |
| 0x6CB390 / 0x6CBC00 / 0x6CBCD0 | CTerrain::UpdateAmbientSounds / Terrain_DayTimeName / StopAmbientSounds | ambient loops (section 11b) |
| 0x6CBD10 / 0x6CBE60 / 0x6CBF80 / 0x6CC2A0 / 0x6CC3E0 / 0x6CC530 | SetVertexHeight / SetSharedVertexPos / CollectSharedVertexSlots / Collect*EdgeVertices / ComputeVertexNormal | editor leftovers |
| 0x6CC7F0 | CTerrain::SetMaterialHeight | water levels |
| 0x6CC870 / 0x6CC8D0 | CTerrain::SetTileAtWorld / SetTile | editor leftovers |
| 0x6CCF20 | CTerrain::BuildShadowReceiverMesh | terrain triangles inside the shadow prism |
| 0x6CECD0 / 0x6CEDE0 / 0x6CF370 / 0x6CF4F0 / 0x6CF960 | CPrintDecal::Update / Render / Write / Read / FreeBuffers | |
| 0x6CF660 / 0x6CFA20 / 0x6CFAC0 / 0x6CFB40 | CBloodPrint::ctor / Update / Write / Read | |
| 0x6CFBA0 / 0x6CFE10 / 0x6CFE60 | CFootPrint::ctor / Write / Read | |
| 0x6CFEA0 | CFirePrint::ctor | |
| 0x6D0250 / 0x6D0630 / 0x6D00E0 | CPrintsDb::ctor / Load / dtor | prints.db |
| 0x6D4410 / 0x6D44E0 / 0x6D45D0 | WaterLevels::SetTarget / Tick / Read | script water levels |
| 0x6D4AA0 / 0x6D4D40 / 0x6D5910 / 0x6D5BF0 / 0x6D6D40 | CBitmapDib ctor / LoadFile / LoadStream / LoadMmpMipLevel / FromSurface | LoadMmpMipLevel dead (only caller 0x6D6800 has none) |
| 0x6D7220 / 0x6D7620 / 0x6D8430 / 0x6D8A40 | CAcksDb::ctor / Load / CUnit::PlayAck / FindUnitRecord | acks.db |
| 0x68CED0 / 0x68D010 / 0x68D0A0 / 0x68D280 / 0x68D310 / 0x68D5A0 / 0x68D730 | CLight ctor / InitPositional / InitDirectional / PrecomputeMaterialTerms / ApplyDirectional / ApplyPointWrap / LuminanceAt | |
| 0x68DA40 | CLightManager::CreateByKind | kinds 0x2E / 0x31 |
| 0x68DBC0 / 0x68E640 / 0x68E970 | CMaterial::ctor / CMaterialManager::Init / CreateAndRegister | materials.res templates |
| 0x68FA10 / 0x68FBF0 / 0x690260 / 0x690430 / 0x690970 / 0x690B30 / 0x690D30 | CTexture::UploadMip / LoadFromBmp / LoadBmpPair / LoadMipChain / CopyToSurface / CopyToSurface32 / UnpackToSurface | |
| 0x6908E0 | MmpHeader::GetMipOffset | |
| 0x691140 / 0x6913A0 / 0x691500 / 0x691810 / 0x691AA0 | CTextureManager ctor / SetDevice / Init / CreateByKind / RegisterInstant | |
| 0x6922A0 / 0x6926F0 / 0x6928C0 | CTextureManager::LoadTexture / LoadTextureFromDir / LoadMmpExtraBlock | |
| 0x692D30 / 0x693C60 / 0x691D00 / 0x692E20 / 0x694020 | FindOrLoad / FindByName / FindOrCreateNamed / PurgeOlderThan / TrimCache | |
| 0x693010 / 0x693180 | ComposeLayers / ComposeAndSaveLayers | unit skins |
| 0x693850 / 0x6938B0 / 0x693910 | PixelFormat_ARGB1555 / 4444 / 8888 | |
| 0x6945A0 / 0x6946D0 | CFileRegistry::Open / FindData | .reg files |
| 0x4D6C50 / 0x4D6CF0 / 0x4D6E90 / 0x4D7140 | ClipBuf::AddVertex / AddTriangle / Triangle_ClipByPlane5 / ClipVertex_Interpolate5 | |
| 0x4D71D0 / 0x4D74B0 / 0x4D7BD0 / 0x4D7F60 / 0x4D8000 / 0x4D8490 / 0x4D85F0 / 0x4D8780 / 0x4D89A0 | ShadowProjector::ClipStage3 / 2 / 1 / SphereVsPrism / Build / ClipTriangleA / B / ClipBuf::ReserveForTriangles / Finish | |
| 0x4D9110 / 0x4D9360 / 0x4D92B0 | CSkyObject::ctor / Recolour / FreeArrays | |
| 0x4D9680 / 0x4D96E0 / 0x4D9DE0 | CSky::CSky / Render / Recolour | |
| 0x4D9880 / 0x4D9AA0 / 0x4D9B80 | Matrix4_Mul / Quat_ToMatrix4 / MatrixStack_Push | |
| 0x4E1770 / 0x4E1AB0 / 0x4E1C60 / 0x4E1EB0 / 0x4E23D0 | CVisibilityFog::ComputeBounds / Tick / RebuildCells / Render / Init | |
| 0x4E2290 / 0x4E2700 / 0x4E2760 / 0x4E28D0 | CVisFogManager::CreateByKind / RenderAll / Tick / CreateAndRegister | |
| 0x4660B0 / 0x466190 / 0x466820 / 0x466CE0 / 0x4662C0 | LightningNoise_BuildTable / LightningSeed_Init / LightningSegment_Init / CLightning::UpdatePoints / LightningSegment::EvalNoise (was CLightning::EvalNoise) | |
| 0x4680D0 / 0x4672E0 / 0x467AD0 / 0x467590 / 0x467E10 / 0x467150 / 0x468A00 | CLightning::Setup (was CLightning::Init) / Update / Render / RenderGlow / InitRandom / ComputeBounds / Lightning_LoadNoiseTables | |
