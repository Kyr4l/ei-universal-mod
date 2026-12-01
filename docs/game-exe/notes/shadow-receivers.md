> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# Shadow receivers and draw (area `receivers`) - reverse notes

Sources: `dec2/*.c`, plus direct disassembly of game.exe (Russian OBT-1 Engine exe, `objdump -d -M intel`) wherever the decompile was unclear. Everything marked UNCERTAIN is a guess.
Corrections of earlier notes are in section 12.

## 0. Summary

* The "receiver mesh" is a list of triangles (3 vertices each, never shared) cut out of the terrain triangles that lie inside a semi-infinite parallelepiped ("prism") whose cross section is the shadow bitmap's rectangle projected along the light. Each emitted vertex carries (x, y, z, u, v); u, v are the shadow bitmap's texture coordinates, 0..1 over the 64x64 texture. The mesh is NOT a depth test: any terrain triangle in the prism is shadowed, wherever the light is blocked or not.
* The class at 0x4D7F50..0x4D89A0 is not a sky mesh. It is the projector + clipping output buffer ("ClipBuf", one global instance g_0x7AF488). All "SkyMesh_*" names are wrong.
* The object-receiver branch of RenderShadowVolume (buildings, bridges) iterates the CList CWorldClient+0x1F4 which nothing ever fills in this exe: dead code. Only terrain is a receiver of unit / tree / building shadows.
* Prints (blood, footprints, scorch) reuse RenderShadowVolume with the light straight down; `CBridgeShadow::RenderShadow` 0x6CEDE0 is really the print decal's Render. CBridgeManager is a walkable-surface list and has no shadow role other than a gate in RenderShadowVolume (decals only).
* Frame order: sky, terrain opaque, objects (buckets), units, prints, SHADOWS (last of RenderObjects, before water, particles, effects).

## 1. ClipBuf / projector object (global g_0x7AF488, "this" of 0x4D7F50..0x4D89A0)

Layout (offsets from this, all floats unless noted):

| off | meaning |
|---|---|
| +0x00 | ptr to array descriptor A: xyz positions (SoA, see below). Descriptor = {data*, count, cap, grow} (4 dwords); data aligned 32, original pointer at data[-1] |
| +0x04 | ptr to array descriptor B: uv, 8 bytes per vertex {u, v} |
| +0x08 | ptr to array descriptor C: indices, ushort |
| +0x0C..+0x14 | U axis vector `AU = Eu' / |Eu'|^2` (Eu' = edge corner3->corner2 with its light component removed); u = P.AU + off_u |
| +0x18..+0x20 | V axis vector `AV = Ev' / |Ev'|^2` (edge corner3->corner0); v = P.AV + off_v |
| +0x24..+0x2C | L, the normalised light direction (copy of +0x48) |
| +0x30..+0x38 | O = corner3 (u = v = 0 point) |
| +0x3C..+0x44 | D = L / |L.z|  (step per unit height; D.z = sign(L.z)) |
| +0x48..+0x50 | L as passed (normalised in place by Build) |
| +0x54..+0x5C | caster position (centre of the caster's bounding sphere) |
| +0x60 | off_u = -O.AU |
| +0x64 | off_v = -O.AV |
| +0x68 | cap offset = -(L . (pos - L*0.33*a)) so cap(P) = L.P + [0x68] = L.(P-pos) + 0.33*a |
| +0x6C | |AU| |
| +0x70 | |AV| |
| +0x74 | vertex count (ClipBuf::AddVertex) |
| +0x78 | index count |

Array formats:
* xyz array A: blocks of 16 floats = 64 bytes per 4 vertices: `x[4], y[4], z[4], pad[4]`; vertex n is at block n>>2, lane n&3: x at float index (n>>2)*16 + (n&3), y +4 floats, z +8 floats. AlignedAlloc32_452E70(k) allocates k blocks. (The old note "16-byte vertices x,y,z,w" is wrong.)
* uv array B: {u, v} per vertex (8 bytes).
* index array C: ushort, triangle list; a vertex index is the running vertex counter, so max 65535 vertices per mesh and every triangle owns 3 fresh vertices.
* `ClipBuf::ReserveForTriangles` 0x4D8780(k): n = 3k; sets uv count = vcount + n, xyz blocks = vcount + n/4 + 1, indices = icount + n (these are "count" fields, not just capacity). Terrain call: k = ((nx+1)*(ny+1) + 5*(nx+ny+1))*4 with nx = xmax-xmin, ny = ymax-ymin cells; object call: k = 6 * indexCount. So 12 triangles-worth of vertices per cell are reserved. The uv array's count stays at the reserved value afterwards (harmless); the caster reads only the xyz block count and the index count.
* `ClipBuf::Finish` 0x4D89A0: xyz count := ceil(vcount/4) blocks, index count := icount, unused lanes (vcount .. 4*blocks-1) filled with the values of vertex 0; then this[0..2] := 0 (the arrays belong to the caster; the ClipBuf keeps no reference).

## 2. ShadowProjector::Build 0x004D8000

Signature (thiscall, ret 0x1C): `Build(this, A*, B*, C*, M**, L*, pos*, a)`:
* A, B, C = the three array descriptors to fill (the caster's own arrays: unit +0x4C, +0x5C, +0x6C).
* M** = pointer to pointer to 16 floats, SoA corners: `x[0..3]`, `y[4..7]`, `z[8..11]`, `w[12..15]=1`. Corner i = (M[i], M[4+i], M[8+i]). Only corners 0, 2, 3 are read. (decompile reads M[0],M[2],M[3],M[4],M[6],M[7],M[8],M[10],M[11].)
* L* = light direction (3 floats), pos* = caster position (centre of bounding sphere), a = bounding radius.

Algorithm:
```
this.dir(+0x48) = L ; this.pos(+0x54) = pos ; set array pointers; vcount = icount = 0
reset arrays A,B,C to size 0 (allocate when null)
P0=corner0, P2=corner2, O=corner3
L = L/|L|
Eu = P2-O ; Eu -= L*(Eu.L)  ;  AU = Eu/|Eu|^2          (+0x0C)
Ev = P0-O ; Ev -= L*(Ev.L)  ;  AV = Ev/|Ev|^2          (+0x18)
D = L/|L.z|                                              (+0x3C)
O -> +0x30 ; off_u = -O.AU (+0x60) ; off_v = -O.AV (+0x64)
|AU| -> +0x6C ; |AV| -> +0x70 ; L -> +0x24
cap = -( (pos - L*(a*0.33)) . L )                        (+0x68)
```
Meaning: u(P) = (P-O).Eu'/|Eu'|^2, v(P) = (P-O).Ev'/|Ev'|^2. Because Eu', Ev' are perpendicular to L, u and v do not change when P moves along L: (u,v) of a point is the (u,v) of its PARALLEL PROJECTION ALONG L onto the plane of the rectangle. The prism is {0<=u<=1, 0<=v<=1, cap >= 0}: open on the far (downstream) side, closed on the upstream side by the cap plane at 0.33*a upstream of the sphere centre.
Constants: 0.33 (float 0x3EA8F5C3 at 0x73D5A4).
For the caster Render the rectangle is horizontal (all four corners have z = the unit's own z, +0x24 of the owner; NOT the sphere centre) and the u axis is perpendicular to the light azimuth, so Eu' = Eu exactly and Ev' = Ev minus its L component. For the decals the rectangle is horizontal and L = (0,0,-1).

## 3. Clip functions

* `Clip_SphereVsPlanePairs` 0x4D7F60 (this, centre*, r): `d = P.AV + off_v; rr = r*|AV|; if (d - rr <= 1.0 && d + rr >= 0.0)` then same for U; true when both slabs are overlapped. Constants 1.0 (0x73B84C) and 0.0 (0x73B858). Cap plane not tested. (Pair 1 uses AV/+0x64/+0x70, pair 2 AU/+0x60/+0x6C.)
* `ClipTriangleA` 0x4D8490 (thiscall, v0*, v1*, v2* each float[3], ret 0xC) / `ClipTriangleB` 0x4D85F0 (same, different static scratch): build three 5-float vertices (x, y, z, u = P.AU + off_u, v = P.AV + off_v) in a static buffer (A: g_0x7AA6D0, B: g_0x7AA690, 15 floats) and call Stage1.
* `Triangle_ClipByPlane5` 0x4D6E90 (fastcall: p0*, extraTri*, d0, d1, d2): d_i = signed distance, inside = sign bit clear (d >= +0). case mask = d0>=0 | d1>=0 <<1 | d2>=0 <<2: 0 -> 0 triangles, 7 -> unchanged (1), single inside -> one clipped triangle, two inside -> two triangles (second into extraTri). Intersections via `ClipVertex_Interpolate5` 0x4D7140: `out = (tb*a - ta*b) / (tb - ta)` on all 5 floats (so u,v stay exact).
* Plane order (Stage1 -> Stage2/3): cap `L.P + [0x68]` >= 0, then u >= 0, v >= 0, 1-u >= 0, 1-v >= 0. Stage1 = cap, u>=0, v>=0 (then Stage3 for the first results; the second u-split triangle goes to Stage2 = v>=0, 1-u, 1-v); Stage3 = 1-u>=0 (`1.0 - v[3]`, v[8], v[0xD]) then 1-v>=0, emit each result with 3x AddVertex + 3 indices. A triangle can become up to ~2^5 pieces in theory, in practice <= 7.
* Emit: `ClipBuf::AddVertex` 0x4D6C50 stores x,y,z into the SoA array A at index vcount, (u,v) into B, returns the index; `AddTriangle` 0x4D6CF0. `ClipBuf::AddTriangleClipFar` 0x4D6D60 (clip by 1-v only) has no caller.
* Net result: the mesh is the exact intersection of each source triangle with the prism (with a cap). Vertex u,v are exact and linear, so the draw needs no per-pixel projection; the mesh is textured with the 64x64 bitmap by ordinary texture coordinates. The shadow bitmap spans u,v in [0,1] = the full 64 texels, while the silhouette is scaled to 63 texels (63/extent): a half-texel/64-over-63 mismatch (UNCERTAIN effect, small).

## 4. CWorldClient::RenderShadowVolume 0x0056C750 (thiscall, ret 0x24)

`RenderShadowVolume(this = &g_0x7AF5B8 (CWorldClient), L*, pos*, a, M**, A*, B*, C*, bridgeCheck (low byte), drawObjects (low byte))`:
Callers: CObject3DClientSpecific::Render 0x51E08B (units / trees / buildings; arrays = owner object +0x4C / +0x5C / +0x6C), CPrintDecal::Render 0x6CF07E (decals; arrays = decal +0x5C / +0x6C / +0x7C).
Statics: g_0x7AF488 ClipBuf, g_0x7AF478/47C/480/484 = scratch AoS vertex buffer (ptr, size, cap, grow) used by the object branch.

```
Build(ClipBuf, A,B,C, M, L, pos, a)
if bridgeCheck and CBridgeManager::IsOnQuad(this+0x1D4, pos.x, pos.y): skip the terrain
else CTerrain::BuildShadowReceiverMesh(this+0x180, ClipBuf, M)          # section 5
if drawObjects: for each node of the CList this+0x1F4 (id at node+8): obj = vt[40](id) (FindObjectById)
      [object branch, DEAD, see section 6]
ClipBuf::Finish
```
Parameters: `Render` passes L = unit's light dir (section 7), pos = world position of the owner + rotated centre offset (owner +0x128..0x130), a = owner +0x134 (bounding radius), bridgeCheck = 0, drawObjects = 1 unless some part of the owner has flag bit 0x400 (+0x188 of the part), M = DAT_007af208. The decal passes L = (0,0,-1), pos = (x, y, z_surface+1.0), a = 0.0, bridgeCheck = 1, drawObjects = 1.
Flag 0x400 in the part's +0x188: set in CObject3D::CreatePart when the part name starts with "BASE" (`_strnicmp(name, "BASE", 4)`); parts "CROWN*" get 0x90, "EMPTY*" get 0x90|0x800. On types 0x54 (CBuilding) and 0x5D (CLeverObject) the BASE part's bounding box is registered as walkable (CBridgeManager::AddBoxFaces) in CWorldClient::AddObject / ActivateObjectBridges. So drawObjects = "the caster is not itself a bridge deck".

## 5. CTerrain::BuildShadowReceiverMesh = ClipAndAddTriangle 0x006CCF20 (thiscall, ret 8): `(this = terrain, ClipBuf*, M**)`

Terrain data: `GetVertex(x, y, layer)` 0x6C85A0 returns a pointer to a 12-byte vertex {worldX, worldY, height} (floats) or 0: sector (x>>5, y>>5) (a coordinate that is a multiple of 32 other than 0 belongs to the previous sector, local index 32), `GetSector(sx, sy, 1, 1)` (loads / lights it), vertex = `*(sector+0x180) + (lx + ly*0x21 + (layer ? 0x441 : 0)) * 0xC`; layer 1 only when `sector+0x10`. Bounds: `0 <= x <= terrain+0x10C`, `0 <= y <= terrain+0x110` (floats). Vertex x,y are the world positions (= the grid index plus a small per-vertex offset stored in the .sec; UNCERTAIN: PackVertex stores byte offsets of a 0.5-unit scale); cell size 1.0.

Algorithm (verified on the disassembly):
```
P0 = corner0, P2 = corner2, P3 = corner3   (from M**; corner1 = P2 + P0 - P3)
D = ClipBuf+0x3C ; zmax = zprev = P3.z ; xmin=ymin=INT_MAX, xmax=ymax=0   (cumulative)
loop:
    dz = zprev - zmax            # <= 0 after the first pass
    P0,P2,P3 += D * dz           # slide the rectangle UP the light ray to the plane z = zmax
    corners x: min/max over {P0, P1, P2, P3}; same for y
    xmin = min(xmin, round(minX - 1.0)/1.0); xmax = max(xmax, round(maxX + 1.0));  y likewise
    xmin,ymin = max(0, .); xmax = min(xmax, trunc(terrain+0x10C - 1.0)); ymax = min(ymax, trunc(terrain+0x110 - 1.0))
    zprev = zmax
    for y in ymin..ymax, x in xmin..xmax (inclusive): zmax = max(zmax, GetVertex(x,y,0).z)
until zmax == zprev                       # the highest vertex of the covered box stopped growing
ReserveForTriangles(((nx+1)*(ny+1) + 5*(nx+ny+1))*4)
for y in ymin..ymax-1: for x in xmin..xmax-1:
    v00=(x,y) v01=(x,y+1) v10=(x+1,y) v11=(x+1,y+1)
    ClipTriangleA(v00, v10, v11); ClipTriangleA(v00, v11, v01)
```
Constants: 1.0 (0x73B84C) margin, 1.0 (0x7441D0) cell size divisor, rounding is the x87 default (round to nearest even, `fistp`).
Consequences (UNCERTAIN where marked):
* The box is the footprint of the rectangle at the caster foot height z0 and at heights up to the highest vertex in the box; terrain LOWER than z0 down the light direction is outside the box (its footprint is displaced further along L) so the shadow of a caster standing at a cliff edge is cut at the box border. The cap plane and the 1-cell margin also limit it.
* All cells in the box are clipped regardless of visibility or LOD; the fixed 2-triangle split (v00,v10,v11 / v00,v11,v01) can differ from the terrain's own triangulation / LOD strips, so the shadow mesh does not exactly coincide with the drawn terrain on slopes (hence the depth bias, section 9).
* No test whether terrain between caster and receiver blocks the light (matches docs/shadows.md).
* The water layer (layer 1) is never a receiver.

## 6. Objects as receivers (dead code) and the CList +0x1F4

Object loop (kept for the record): for each id in the list: `obj = FindObjectById(id)`; coarse test `SphereVsPrism(obj.pos(+0x1C), |obj+0x128..0x130| + obj+0x134)`; fine test with the sphere centre = obj.pos + R*(obj+0x128..0x130) (R = obj rotation matrix built by Quat_ToMatrix4(obj+0x34 -> obj+0x54), translation into elements 3,7,11 of the 4x4 at +0x54, row-major, w row 0,0,0,1); radius obj+0x134. If it overlaps: push obj matrix on the matrix stack g_0x7AF068 stack index 0xE (ptr +0x84, depth +0x88; Matrix4_Mul parent*child), then for each part (obj+0xD0 array, count obj+0xD4) with obj+0xF0 non-null: push the part matrix, `provider = obj+0xF0; provider->vt[6](partName, &srcVerts, &faceVerts(6-byte records, first ushort = vertex index), &tri(ushort indices, 3 per triangle), &nBlocks, &nIndices)`, allocate g_0x7AF478 AoS buffer (16 bytes per vertex, 4*nBlocks vertices) and transform the part's SoA vertices with the TRANSPOSED 4x4 via the 3DfpFPU kernel `vt[26]` (0x68; slot 26 of the table at 0x1001F220 in 3DfpFPU.dll = 0x1000A800: reads 16 floats of matrix, SoA 4-wide x/y/z input, writes AoS x,y,z,w 16 bytes per vertex; count is in 4-vertex blocks), `ReserveForTriangles(6*nIndices)`, `ClipTriangleB` for each triangle, pop (`MatrixStack_Pop` 0x51C110 on index 1 per part and index 0xE at the end). The objects branch has NO bridge gate.
Who fills the list: every access to `CWorldClient+0x1F0..0x208` (list object: +0x1F0 vtable, +0x1F4 head, +0x1F8 tail, +0x1FC count, +0x200 free list, +0x204 plex, node = {next, prev, id}) in the whole exe: ctor 0x5612F0 (CArray_Ctor_73F548 grow 10), Done 0x563290 (List_Clear2), RemoveObject 0x564BE0, ClearAll 0x564E70, ActivateObjectBridges 0x5651A0 (all removals), RenderShadowVolume (read). A scan of the whole .text for `[reg+0x1F0/0x1F4/0x1F8]` and for the absolute addresses 0x7AF7A8..7AF7B0 finds no insert. => the list is always empty and the branch never runs (UNCERTAIN only if something writes it through a computed pointer; check on the rig by reading the dword at 0x7AF7AC, expected 0). In effect: shadows are never cast onto buildings, bridges, or other units.

## 7. How the caster calls it (receiver-relevant parts of CObject3DClientSpecific::Render 0x51CE60, other agents document the rest)

* Per kind gates: `g_0x79BD0C > 0` and kind 0x50 (CUnit) -> g_0x79BD14, kind 0x52 (CTree) -> g_0x79BD1C, every other kind -> g_0x79BD18.
* Light dir L: DAT_007af230..238 (sun) plus, for each object in the object manager of type 0x31 within range, the direction (unit - light) * intensity; normalised; if its elevation `atan2(|z|, hypot(x,y))` is below 20 degrees (`pi/180*20`), z := hypot * -0.36397 (tan 20 degrees) and renormalised (0x73... constants). Sign convention: L is the direction the light TRAVELS (z < 0): the cap plane requires it, the 20 degree clamp writes a negative z, and the earlier um-engine hook (commit 1a2ad41cc, UmShadowBegin) negated `dir` to get the sun vector (-0.23, 0.30, 0.93), i.e. the passed dir is about (0.23, -0.30, -0.93) (rig). So the sun globals g_0x7AF230..238 are the travel direction too.
* Billboard shear matrix `Camera_BuildBillboardMatrix` 0x4F1440: identity with m[2] = -Lx/Lz, m[6] = -Ly/Lz, m[10] = 0 = parallel projection along L onto z = 0; `Camera_DirectionToYawPitch` 0x4F15C0: rotation about z by the light azimuth. The silhouette (all part triangles) is projected with these into a 2D frame, bounds {minX +0x80, maxX +0x88, minY +0x84, maxY +0x8C} (owner CObject3DClientSpecific), scaled to 0..63 (63/extent).
* The 4 rectangle corners written into DAT_007af208 (SoA, 16 floats): corner0 = (minX, maxY), corner1 = (maxX, maxY), corner2 = (maxX, minY), corner3 = (minX, minY) in the rotated frame, mapped back to world x,y with the 2x2 of the yaw rotation, all at z = owner z (+0x24). So Build's U axis = +X of the bitmap, V axis = +Y of the bitmap, i.e. texture (u,v) = bitmap (x/64, y/64).
* Rebuild cache: the arrays (+0x4C xyz, +0x5C uv, +0x6C idx) and the 64x64 texture (+0x7C) are rebuilt only when `(ownerFlags & 0x600) == 0x200 || !(ownerFlags & 0x200) || (this+8 & 8)`; with both 0x200 and 0x400 set the previous mesh and bitmap are redrawn (CObject3DClientSpecific::Draw sets / clears 0x400 and stores timeGetTime() in +0xEC; ClassifyCellObjects puts objects with flag 0x200 whose age > g_0x79BD24 (ms, "LightingFreq" of Shadow Settings, rig value 10000) into the aged list and RenderObjects clears flag 0x400 of the oldest max(10, count/8)). UNCERTAIN in detail: caster agent area.
* Draw call at the end of Render: `I3DFigureImpl::SetTexture(&g_0x7AF060, 0, this+0x7C)`, `edge = CTerrain::GetEdgeFadeAlpha(terrain, owner pos)`, `DrawQuadBatchClippedB(dev, xyz*, uv*, xyzBlocks (this+0x50), idx*, idxCount (this+0x70), color7, edge << 24, 0, 0.9999f)` with color7 = 0x80FFFFFF, for kind 0x50 `(round(stats(+0x240 of the owner)+0x78 * 128) << 24) | 0xFFFFFF`.

## 8. The draw: DrawQuadBatchClippedB 0x004EA4A0 (thiscall, ret 0x24) and friends

`(this = CRenderDevice, xyz* (SoA blocks), uv*, nBlocks, idx*, nIdx, diffuse (param_7), specular (param_8), mask* (NULL), zScale (float))`:
1. n = 4*nBlocks vertices. Scratch: g_0x7AEE10 (screen verts 16 B: x,y,z,rhw), g_0x7AEE30 (1 byte clip code per vertex), g_0x7AEE00 (final FVF vertices, 32 B), g_0x7AEDE0 (indices), g_0x7AEE20 (clip codes copy).
2. `CRenderScene::DrawObjectIfVisible_A` 0x4F2650 (scene = device+0xAC): with mask NULL it takes the "partially visible" branch: kernel vt[9] (0x24 -> 3DfpFPU 0x10005AE0) with the combined matrix of stack idx 2 (+0x24/+0x28) transforms / projects all vertices and writes clip codes; returns 0 = all inside, 1 = needs clipping, 2 = fully outside (then the call returns 2 and nothing is drawn). (If a mask box were given and the cull result were 0, vt[14] (0x38) with stack idx 1 is used; the shadow calls do not.)
3. Result 0: build 32-byte FVF 0x1C4 vertices (XYZRHW | DIFFUSE | SPECULAR | TEX1): bytes 0..15 = screen {x,y,z,rhw}, +0x10 = diffuse, +0x14 = specular, +0x18..0x1F = (u,v) (the decompile's ROUND(...) are fild/fistp qword = 8-byte copies, not conversions). Result 1: kernel vt[0x25] (0x94 = clip, 0x1000C970) with the clip codes, vertices / indices regenerated (counts returned), then vt[0x22] (0x88 = finishing the vertices).
4. If zScale != 1.0: `z' = z * zScale` for every output vertex (offset +8, stride 0x20). Shadows use 0.9999 (pull toward the camera), decals use 1.0.
5. `CRenderDevice::SetMaterialTextures(dev, 4 (TRIANGLELIST), 0x1C4, verts, nVerts, idx, nIdx, 0)` 0x4EB550: with no current material (device+0x14C == 0) it only calls `IDirect3DDevice7::DrawIndexedPrimitive` (vtable +0x68) under g_0x7AEE78's critical section and updates the stats (+0x16C vertices, +0x170 triangles, +0x174 draw calls). So the shadow draw relies completely on the states set by its caller.

Alpha: final alpha = texture alpha (top 4 bits of the 16-bit bitmap pixels, 0xF000 = 15/15) x diffuse alpha (0x80 -> max 50 %, units: stats*0.5). Colour = texture RGB (bitmap RGB bits are 0) x diffuse RGB (white) = black. The specular alpha is the map-edge fade (255 -> 0 near the border within `BorderFogDistance` = g_0x79BD34; formula in GetEdgeFadeAlpha 0x6CB020: d = sqrt of the squared positive overshoots of the four border distances, alpha = 255 - 255*min(d, BFD)/BFD, only when terrain flag +0x94 & 4). In FVF 1C4 the specular alpha is the fog factor: UNCERTAIN whether fog is enabled in that pass (it is the same value stored in the terrain's per-vertex specular).

## 9. Render state setup of the shadow pass (CWorldClient::RenderObjects 0x56AFE0)

D3D7 `IDirect3DDevice7` calls through `device+0x54` (vtable +0x50 SetRenderState, +0x94 SetTextureStageState, +0x9C ApplyStateBlock): state block handles are created in CRenderDevice ctor 0x4E5E50 from SetTextureStageState records (stage 0): 
* g_0x7AEDDC (terrain): COLORARG1 TEXTURE, COLOROP MODULATE, COLORARG2 CURRENT, ALPHAARG1 TEXTURE, ALPHAOP SELECTARG1, ALPHAARG2 CURRENT
* g_0x7AEDD8 (effects / shadows / prints): COLORARG1 TEXTURE, COLOROP MODULATE, COLORARG2 DIFFUSE, ALPHAARG1 TEXTURE, ALPHAOP MODULATE, ALPHAARG2 DIFFUSE
* g_0x7AEDD4: as DD8 but ALPHAOP SELECTARG1, ALPHAARG2 CURRENT; g_0x7AEDD0 (default objects): COLORARG2 DIFFUSE, ALPHAARG1 DIFFUSE, ALPHAOP SELECTARG1 (alpha = diffuse).

Per frame (CWorldClient::Render 0x569E40): UpdateDayLight; push camera view matrix on view stack (+0x5C/+0x60) and stacks 2 and 1; sky (flag 0x1000); terrain `RenderOpaque` with block DDC (flag 0x100); **RenderObjects**; terrain `RenderWater` with block DD0; effects / particles / fog (flag 0x400, block DD8 + SRCBLEND/DESTBLEND 5/6 etc.); RenderHashObjects; hit points (flag 0x2000).
Inside RenderObjects (world flags +8: 0x40 objects, 0x80 units, 0x200 shadows):
1. ClassifyCellObjects for the grid cells within 100 units of the camera (+0x124 grid, 16-unit cells), the global list g_0x7AF5B4 and the heroes list +0xB4. Each map object with render specific (+0x94): CullBox the bounds: outside (2) -> only the SHADOW bucket (when `IsShadowVisible`: shadows on for the kind and owner flag 0x20 or the bounds +0x90 translated to the owner not outside), and its animation system is updated; inside -> flag 0x20, screen pos, DRAW bucket + SHADOW bucket. Buckets: draw units g_0x7AF578, 0x52 g_0x7AF568, 0x54 g_0x7AF5A8, 0x5D g_0x7AF588, others g_0x7AF598; shadow units g_0x7AF528, 0x52 g_0x7AF518, 0x54 g_0x7AF558, 0x5D g_0x7AF538, others g_0x7AF548.
2. Objects (flag 0x40): ApplyStateBlock DD8 (!), alpha blend on (SRCBLEND=5 SRCALPHA, DESTBLEND=6 INVSRCALPHA, ALPHABLENDENABLE=1, ALPHATESTENABLE=1), bucket draws through thunks 0x5783C0 (obj vt[22] -> specific vt[19] Draw), 0x5783A0 (vt[23], Draw with screen rect), screen-rect collector 0x56A370.
3. Units (flag 0x80): same.
4. Prints: if any of the lists +0x1B8 / +0x1BC / +0x1C0 is non-empty: ApplyStateBlock DD8, ALPHATESTENABLE(0xF)=0, ZWRITEENABLE(0xE)=0; blood list +0x1B8 drawn when g_0x79BD50, footprints +0x1BC when g_0x79BD4C, scorch +0x1C0 when g_0x79BD54, each node through `0x6CEDE0`; then (0xE... restored later).
5. **Shadows (flag 0x200)**: buckets 0x54 (g_0x7AF558), others (g_0x7AF548), 0x5D (g_0x7AF538), 0x52 (g_0x7AF518) are sorted (RenderObj_IntroSortLoop, comparator not read); the unit bucket g_0x7AF528 is not sorted. A translation matrix `T = -0.02 * Quat_GetUpAxis(camera quat g_0x79B2DC)` (constant -0.02 at 0x73F750) is pushed on matrix stacks 2 and 1 (so it is applied to the shadow vertices in the projection). ApplyStateBlock DD8, ALPHATESTENABLE=0, ZWRITEENABLE=0. Draw order: 0x5D, others, 0x54, 0x52, units (thunk 0x5783B0 = obj vt[24] -> specific vt[20] = Render, which builds / redraws the shadow). Flush, ZWRITEENABLE=1, pop both stacks. ZENABLE stays on (never changed in this pass). Blend state (ALPHABLENDENABLE / SRC / DEST) is NOT set in this block: it is inherited from the object / unit passes (set to 1 / 5 / 6 at the start of step 2; the tracer saw blend SRCALPHA/INVSRCALPHA, z test on, z write off, alpha test off) - UNCERTAIN whether a draw in between can switch it off (SetMaterialTextures sets ALPHABLENDENABLE per material).
6. Hidden units markers etc. (not shadows). Buckets are then cleared.
Order for a frame as far as shadows matter: sky -> terrain -> objects -> units -> prints -> shadows -> water -> effects/particles -> hit points. Shadows are therefore BELOW water and particles (drawn before them) and are never occluded by later opaque geometry because the Z buffer already holds terrain + objects + units: the units' own triangles are in the Z buffer, so the shadow quad on the terrain is correctly hidden behind a unit but also FRONT objects hide it.
Z-fight avoidance between the shadow mesh and the terrain it was cut from: output z *= 0.9999, plus the camera-up -0.02 translation (UNCERTAIN effect: a translation along the camera up axis does not change view depth directly; it moves the mesh slightly down the screen), plus `ZWRITE` off. Decals instead lift the mesh z by +0.01 (section 10) and use zScale 1.0.

## 10. Prints / decals (CPrintDecal family)

Object ("print record", node in the world lists; vtables 0x73F754 (blood: CPrintDecal2::Update), 0x73F760 (footprint), 0x73F76C (scorch); 3 slots: Update / Read / Write; the earlier names CBloodPrint/CFootPrint vtables were swapped; constructors set them as follows: CBloodPrint 0x6CF660 -> 0x73F754, CFootPrint 0x6CFBA0 -> 0x73F760, CFirePrint 0x6CFEA0 -> 0x73F76C):

| off | field |
|---|---|
| +4 | byte: mesh built |
| +5 | byte: active (render only when non-zero) |
| +8,+0xC | x, y centre |
| +0x10,+0x14 | half extents a, b |
| +0x18 | growth per Update |
| +0x1C | short ttl |
| +0x20 | std::string texture name ("bloodprints", "footprints" / "footprints%d", "fireprints") |
| +0x2C | texture ref |
| +0x30,+0x34 | atlas origin (u0, v0); +0x38,+0x3C atlas cell size (blood 0.25, footprint 1/16 x 1/8, scorch 0.5) |
| +0x40 | uv rotation (blood / scorch: random k*pi/2; footprint 0) |
| +0x44 | rectangle rotation angle (footprint: direction; blood: random 0..DAT_007C8998/1000... then += +0x8C per tick; scorch: param) |
| +0x48 | byte edge fade (GetEdgeFadeAlpha at creation) |
| +0x4C | float opacity = (1 - clamp01((life0 - ttl)/life0)) * +0x50 |
| +0x50 | max opacity; +0x54 colour (blood: from the current light colour g_0x6CC.. ; others 0xFFFFFFFF); +0x58 life0 |
| +0x5C | xyz array descriptor (ptr, count +0x60, cap +0x64, grow +0x68); +0x6C uv array (count +0x70); +0x7C index array (count +0x80) |
| +0x8C | blood: spin per tick; footprint: extra dword; +0x90 blood: grow ticks min(ttl/2, 0x2D); footprint: unit-type id; +0x94 / +0x98 |

`Render` 0x6CEDE0 (fastcall, this in ecx): if +5 == 0 return 1. If +4 == 0 (mesh not built): z0 = `CBridgeManager::GetHeightAt(&g_0x7AF78C, (x, y, terrainHeight(x,y)) with terrainHeight = world vt[27](x,y)` (highest of terrain and bridge surface); corners in SoA at z0: with c = cos(+0x44), s = sin(+0x44), a = +0x10, b = +0x14: corner0 = (a c + b s + x, -b c + a s + y), corner1 = (-a c + b s + x, -b c - a s + y), corner2 = (-a c - b s + x, b c - a s + y), corner3 = (a c - b s + x, b c + a s + y); `RenderShadowVolume(world, L = (0,0,-1), pos = (x, y, z0 + 1.0), a = 0.0, M, +0x5C, +0x6C, +0x7C, bridgeCheck = 1 (the float 1.4013e-45 passed has low byte 1), drawObjects = 1)`; then every vertex uv is rotated about (0.5, 0.5) by +0x40 and mapped `uv' = rot*(uv - 0.5)+0.5 ... * (+0x38,+0x3C) + (+0x30,+0x34)` into the atlas cell, and every z += 0.01 (the 4 z lanes of each block); +4 = 1. Because of bridgeCheck a print whose centre lies on a bridge quad gets no terrain triangles (and no object receivers: list empty) => it is not drawn on bridges (UNCERTAIN whether intended). Growing prints (blood vtable 0x73F754): Update clears +4 while the grow counter +0x90 >= 0 so the mesh is rebuilt every tick.
Then: `alpha byte = round(+0x4C * 255)` into +0x57 of the colour (+0x54), `CRenderDevice::SetTextureByDesc(dev, 0, desc at +0x20)` 0x4EB1D0 (texture object +0xC, else by name via CTextureManager::FindByName, else clears the stage), `DrawQuadBatchClippedB(dev, +0x5C ptr, +0x6C ptr, count +0x60, +0x7C ptr, count +0x80, colour +0x54, (+0x48 << 24), NULL, 1.0f)`.
List ownership: `CWorldClient` +0x1B8 blood (0xA4-byte nodes), +0x1BC footprints (0x9C-byte), +0x1C0 scorch (0x94-byte); `AddTerrainPrint` 0x56CE90 (blood, gate g_0x79BD50, prints.db g_0x7C89C8 0x28-byte entries by terrain material `CTerrain::GetMaterialAt`, scale +0x10, ids +0x14/+0x18, night variant +0x1C..+0x24 when world +0x7A8; colour from world +0x6CC..+0x6D4 light), `AddTerrainPrint2` 0x56D150 (footprints, gate g_0x79BD4C, reuses the id of a non-fading print in range, db g_0x7C89E8 0x34-byte entries when id == -1), `AddTerrainPrint3` 0x56D4C0 (scorch, gate g_0x79BD54, db g_0x7C8A08), `MarkPrintsWithinRadius` 0x56D740 (sets byte +0xD of footprints within radius*scale: fade trigger). CWorldClient::v6 0x5641F0 updates the three lists (vt[0] returning 0 deletes) and, when EnableBloodprintsRelight (g_0x79BD58) is on, every g_0x79BD24 ms recolours the blood prints by the local light.
Shared with the shadow: RenderShadowVolume + ClipBuf + DrawQuadBatchClippedB. Differences: light straight down, horizontal rectangle at the surface height, one-time build, uv remap, z+0.01 instead of the 0.9999 / camera lift, bridge gate, no bitmap (static atlas texture, state block DD8).

## 11. CBridgeManager (CWorldClient+0x1D4; global g_0x7AF78C = world+0x1D4)

* Walkable quads list: `+0x20` head, `+0x24` tail, `+0x28` count, `+0x2C` free list, `+0x30` plex; node 0x54 bytes = {next, prev, record 0x4C}: +8 owner object id, +0xC/+0x10 circle centre x,y (+0x14 z), +0x18 circle radius, +0x1C origin (3), +0x28 u axis (3, unit), +0x34 v axis (3), +0x40 normal (3), +0x4C u length, +0x50 v length. Created by `AddBoxFaces` 0x560820 (rotates the 8 box corners of a part by the quaternion, translates, 6 faces) -> `AddQuad` 0x560650 (rejects faces with normal.z < 0.8, i.e. only upward faces). `RemoveQuadsOf(id)` 0x560E70.
* `IsOnQuad(x, y)` 0x561050: any quad with distance(x,y to circle centre) <= radius and quad coordinates in [-0.1, len+0.1]. `GetHeightAt(pos, baseHeight)` 0x560F00: same test with margin 0.5 and returns the maximum surface height (>= baseHeight). `GetNormalAt` 0x561150.
* Only shadow-related uses: IsOnQuad in RenderShadowVolume (decals), GetHeightAt in the decal Render. It is not a shadow of bridges, nor a shadow on bridges.

## 12. Settings / gates

The game's settings object `AppSettings` is a global at 0x79BC70; the shadow globals are its fields (address = 0x79BC70 + offset):
| global | offset | registry / ini name (key) | use |
|---|---|---|---|
| 0x79BD0C | +0x9C | ShadowQuality (Shadow Settings) | 0 = no shadows at all; >0 = on; ==2 enables the two 3-tap blurs. Read by Render, IsShadowVisible, IsShadowEnabled, CWorldClient::Init (0x562479: sets / clears world flag 0x200). Not in the options screen. |
| 0x79BD10 | +0xA0 | HeroShadow | never read (UNCERTAIN: dead) |
| 0x79BD14 | +0xA4 | UnitShadow | kind 0x50; options widget `shadow_units` |
| 0x79BD18 | +0xA8 | BuildingShadow | all other kinds; widget `shadow_buildings` |
| 0x79BD1C | +0xAC | FloraShadow | kind 0x52 (CTree); widget `shadow_flora` |
| 0x79BD20 | +0xB0 | OtherShadow | never read |
| 0x79BD24 | +0xB4 | LightingFreq (Shadow Settings, ms) | age threshold of the cached shadow refresh (ClassifyCellObjects 0x56AE2F), reload of the blood relight countdown (v6) |
| 0x79BD28 | +0xB8 | FloraSpecialLight | "crown" part colours |
| 0x79BD2C / 0x79BD30 | +0xBC / +0xC0 | LOD1 / LOD2 (Terrain Settings, floats) | sector LOD distances |
| 0x79BD34 | +0xC4 | BorderFogDistance (float) | edge fade |
| 0x79BD38 | +0xC8 | EnableWaterWaves | terrain flag 1 (LoadZone) |
| 0x79BD3C | +0xCC | EnableSelfShadowing | terrain flag 0x10 (LoadZone 0x567FCC) = per-vertex sun shadow trace |
| 0x79BD40 | +0xD0 | EnableDynamicLights | never read |
| 0x79BD44 | +0xD4 | LightingFreq (Terrain Settings) | `SetRelightBudget(value / 0x42)` |
| 0x79BD48 | +0xD8 | ShadowingFreq | never read (docs/shadows.md said it is the relight rate: wrong) |
| 0x79BD4C | +0xDC | EnableFootprints | AddTerrainPrint2, list +0x1BC draw; widget `footprints` |
| 0x79BD50 | +0xE0 | EnableBloodprints | AddTerrainPrint, list +0x1B8; widget `marks` |
| 0x79BD54 | +0xE4 | EnableFireprints | AddTerrainPrint3, list +0x1C0 (no widget) |
| 0x79BD58 | +0xE8 | EnableBloodprintsRelight | v6 |
Defaults (AppSettings::SetDefaults 0x458DA0): all shadow kinds and ShadowQuality 0, LightingFreq 1, FloraSpecialLight 1, terrain enables 1. Registry: HKCU `Software\Nival Interactive\EvilIslands\Shadow Settings` and `...\Terrain Settings` (read 0x45B210, written 0x45C560; ini equivalents 0x459100 / 0x45A380). Rig sample (user.reg of /tmp/eipfx): ShadowQuality 2, HeroShadow 1, UnitShadow 1, Building 0, Flora 0, Other 0, FloraSpecialLight 0, LightingFreq 0x2710; Terrain: BorderFogDistance 16.0, LOD1 90.0, LOD2 130.0, EnableSelfShadowing 0, LightingFreq 0x3E8, ShadowingFreq 0xEA60, prints 1/1/1, EnableBloodprintsRelight 0.
Options screen (`0x652200` LoadFromGlobals / `0x6524A0` ApplyToGlobals, mis-named CKeyConfigScreen::LoadBindings / ApplyBindings; widget table at 0x7874D8, 0x14-byte records): shadow_units (entry value at +0x90), shadow_buildings (+0xA4), shadow_flora (+0xB8), marks (+0xCC -> g_0x79BD50), footprints (+0xE0 -> g_0x79BD4C). Apply calls `CWorldClient::EnsureObjectRenderData` 0x56D7A0.
Other gates: world flag +8 & 0x200 (shadow pass; set from ShadowQuality at Init, also debug toggles), `CObject3DClientSpecific::IsShadowEnabled` 0x51E200 / `IsShadowVisible` 0x51E300, owner flags 0x40 / 0x48 (object flag 8 and 0x40 skip), vt[0x54] (owner "no shadow" virtual) in Render, unit stats +0x78.

## 13. Data flow per frame (shadow related)

```
CWorldClient::Render
  RenderObjects
    ClassifyCellObjects  -> shadow buckets (IsShadowVisible)
    objects / units / prints (CPrintDecal::Render -> RenderShadowVolume once per decal; DrawQuadBatchClippedB)
    shadow pass: for each caster: obj vt[24] -> CObject3DClientSpecific::Render
        (rebuild when not cached) silhouette -> 64x64 bitmap -> Load into texture +0x7C
        RenderShadowVolume(L, pos, r, corners) -> ClipBuf::Build -> CTerrain::BuildShadowReceiverMesh -> ClipTriangleA x2 per cell -> Stage1..3 -> AddVertex/AddTriangle -> Finish
        SetTexture(0, +0x7C); DrawQuadBatchClippedB(... 0.9999)
```

## 14. What a replacement has to reproduce / may change

Reproduce: terrain-only receivers (or better: all), texture mapping of the caster bitmap by (u,v) = parallel projection along L onto the bitmap rectangle, black colour with alpha = bitmap alpha x 0.5 (units: x stats factor), max 15/15 alpha steps, edge fade near the map border, drawing after objects / units and before water / particles, z-write off, blend SRCALPHA/INVSRCALPHA, no shadow on water, per-kind gates and ShadowQuality semantics (>0 on, 2 = blurred), per-kind 0x50 / 0x52 / other mapping, decals as separate system.
May change: the 64x64 bitmap (resolution, true depth-map shadows), the prism enumeration (the cell box misses terrain below the caster's feet), the per-cell fixed triangulation (use the terrain's own LOD triangles), the always-empty object-receiver list (units / buildings could receive), the cap rule (0.33*radius), the 20 degree minimum elevation, the per-frame mesh rebuild vs. the cached refresh logic, the depth bias scheme.

## 15. Open questions (settle on the live rig)

1. (settled, see section 7) L is the travel direction, z < 0; docs/shadows.md quotes the vector toward the sun. A rig log of `*(float*)L` at 0x56C750 would confirm.
2. Confirm the list +0x1F4 stays empty (dword at 0x7AF7AC).
3. Blend state at the start of the shadow pass (read device state via the d3d tracer when a unit is drawn right before the shadow).
4. Whether the specular-alpha edge fade really fades shadows at map edges (fog enable state in that pass).
5. Class and vtable of the CObject3D+0xF0 "figure model" provider (world +0x34 manager) - only needed for the dead object branch.
6. Exact comparator of RenderObj_IntroSortLoop for the shadow buckets (draw order of equal-kind casters).
7. Behaviour at cliff edges (shadow cut because the cell box is built from the foot-height rectangle): verify with a unit on a ledge.

## 16. Found elsewhere

* CObject3DClientSpecific::Draw 0x51B7E0 sets / clears owner flag 0x400 and +0xEC timestamp (shadow cache validity) - caster agent.
* CTerrain::SetSunLight 0x6C8ED0 / TraceSunRay 0x6C92C0 / TerrainSector_LightVertexSun 0x6C36B0 (terrain self shadow, already in docs/shadows.md).
* CWorldClient::v6 0x5641F0: blood print relight by CLight::LuminanceAt (point-light shading of decals).
* CLight (type 0x31 objects) accumulation in Render lines 110-160 feeds L.
* TerrainSector_LightVertexDynamic 0x6C31C0 (dynamic point-light vertex lighting).
* CTerrain::SelectSectorLod 0x6C66E0 (LOD1 / LOD2 from the same AppSettings block).
* CRenderDevice state blocks DDC / DD8 / DD4 / DD0 (ctor 0x4E5E50).
