> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# Shadow CASTER side of game.exe (Russian exe) - reverse notes

Area `casters`. Sources: dec2/*.c, the exact asm in `_cpr/game-src/asm/*.s` (used to settle decompiler doubts), the two helper DLLs
(`_cpr/claude-re/dll/*.dll`, disassembled with objdump; 2DintMMX's pixel kernels are hand-written MMX and have no rizin decompile).
Notation: `DAT_xxxxxxxx` = address. "UNCERTAIN" = not settled from the code. Matrices: row-major 4x4 floats, COLUMN-vector convention
(translation in elements 3, 7, 11), `Matrix4_Mul(out, a, b)` = a*b. Quaternions are stored (w, x, y, z).

## 0. Summary of what happens per caster (units, trees, buildings...)

1. `CWorldClient::RenderObjects` (0x56AFE0), after everything else is drawn, runs the **shadow pass** (world flag 0x200): for each caster in the
   shadow buckets it calls owner->vt[24] -> specific->vt[20] = `CObject3DClientSpecific::Render` (0x51CE60), here called RenderShadow.
2. RenderShadow sums the lights into ONE light direction L (sun + nearby point lights), clamps it to >= 20 deg elevation.
3. Every figure part's vertices are transformed by `Proj(L) * R_owner' * M_part` (an oblique parallel projection onto the horizontal plane
   through the owner's origin, in a frame rotated so that L's horizontal part is +x) -> only (x', y') per vertex, with a running 2D bounding box.
4. The 2D bounding box is mapped to 0..63 in x and y independently (non uniform!), the part triangles are rasterised FLAT (value 0xF000)
   into the 64x64 A4R4G4B4 shared scratch surface (system memory); quality 2 adds a 3x3 box blur; the surface is copied with
   IDirect3DDevice7::Load into the object's own managed 64x64 texture (+0x7C).
5. The rectangle's four corners (world space, at the owner's z) go with L to `CWorldClient::RenderShadowVolume` (0x56C750) which builds the
   RECEIVER mesh (terrain triangles in the prism, optionally object triangles) into the object (+0x4C vertices, +0x5C uv, +0x6C indices).
6. The receiver mesh is drawn (texture = the bitmap, diffuse 0x80ffffff, alpha-blended, z*0.9999) with `DrawQuadBatchClippedB`.
Static objects (trees, buildings...) skip 2-5 when their geometry cache is valid (section 2.4), units recompute every frame.

## 1. Settings and gates (who casts)

### 1.1 Registry settings (AppSettings g_0x79BC70, "Shadow Settings" section, read by AppSettings::ReadFromRegistry 0x45B210)
| value name | AppSettings offset | address | default | used by |
|---|---|---|---|---|
| ShadowQuality | +0x9C | DAT_0079BD0C | 0 | master: 0 off, >0 on, ==2 also the two blur passes |
| HeroShadow | +0xA0 | DAT_0079BD10 | 0 | read, NOTHING in the exe consults it |
| UnitShadow | +0xA4 | DAT_0079BD14 | 0 | typeId 0x50 (CUnit / CFakeUnit) |
| BuildingShadow | +0xA8 | DAT_0079BD18 | 0 | every other typeId (0x53 stone, 0x54 building, 0x55/0x61 traps, 0x56 stuff, 0x57 torch, 0x5D lever...) |
| FloraShadow | +0xAC | DAT_0079BD1C | 0 | typeId 0x52 (CTree) |
| OtherShadow | +0xB0 | DAT_0079BD20 | 0 | read, NOTHING consults it |
| LightingFreq | +0xB4 | DAT_0079BD24 | 1 | age (ms) after which a static caster's cached geometry (and shadow) is refreshed, section 2.4 |
| FloraSpecialLight | +0xB8 | DAT_0079BD28 | 1 | not shadow related |
The in-game options screen (0x652200 / 0x6524A0) only exposes the per-kind switches (0x79BD14/18/1C), not ShadowQuality.
The earlier doc called typeId 0x54 "foliage": 0x54 is CBuilding (HD-Lands foliage may be placed as buildings); trees (CTree, kind 0x35) are typeId 0x52.

typeIds (vtable slot 12 = +0x30): CUnit 0x50, CFakeUnit 0x50, CTree 0x52, CStone 0x53, CBuilding 0x54, CTrapObject 0x55, CStuffObject 0x56,
CTorchObject 0x57, CLeverObject 0x5D, CMagicTrapObject 0x61.

### 1.2 Gates, in order
1. `CWorldClient::Init` (0x561E50 ~line 275): world flag `+8 |= 0x200` iff ShadowQuality > 0 at world creation, else cleared. Without it the shadow pass in RenderObjects does not run at all (so raising the quality later does not enable it).
2. `ClassifyCellObjects` (0x56A990): only objects with a specific (`+0x94 != 0`); cell lists within +-100 units of the camera, the global list g_0x7AF5B4 (units), the heroes list +0xB4.
   Bucket choice by typeId: units -> draw g_0x7AF578 / shadow g_0x7AF528; 0x52 -> 0x7AF568 / 0x7AF518; 0x54 -> 0x7AF5A8 / 0x7AF558; 0x5D -> 0x7AF588 / 0x7AF538; others -> 0x7AF598 / 0x7AF548.
   - object box (owner +0x124.. via matrix pushed on stack 2) INSIDE the frustum (CullBox != 2): owner flag 0x20 set, screen pos stored at owner +0x28, object goes into the draw bucket AND the shadow bucket.
   - OUTSIDE (== 2): flag 0x20 cleared; only `IsShadowVisible(specific)` (0x51E300) decides: kind enabled and the receiver bounds (specific +0x90 cull box, centre relative to the owner, translated to the owner position for the test) not outside -> shadow bucket only, and its `CAnimationSystem2::Update` is run (so off-screen casters keep animating for the shadow).
   Note: the receiver bounds come from the previous Render; an object that never rendered has an empty box.
3. `RenderObjects` shadow pass (flag 0x200): sort the 4 non-unit shadow buckets (units are not sorted), push a small translation matrix (-0.02 * camera up axis from quaternion g_0x79B2DC) on matrix stacks 2 and 1, set states, then call `CallVirtualSlot24` for each object in the order lever(0x5D) bucket, "others", buildings(0x54), trees(0x52), units(0x50); flush vertex buffers; pop. This happens AFTER the object draw and after the terrain prints.
4. `Render` itself (0x51CE60, asm 0x51CE80-0x51CED1):
   - `DAT_0079BD0C > 0`
   - per-kind switch (table above) non-zero
   - `(owner.flags (+8) & 0x48) == 0` : bit 0x40 = object not drawn / hidden (Draw also skips on 0x40); bit 0x08 = net-synced bit (WriteNetState section 2, "flag 8 from byte +0x6D" in CUnitDesc::Spawn). Meaning of 0x08 UNCERTAIN (hidden/disabled).
   - `owner->vt[21]() == 0` (+0x54, `CObject3D::v21_FlagBit16`, returns flags bit 16): owner flag 0x10000 is set for invisibility (buff 0xF in CMapObjectClientSpecific::UpdateBuffEffects) -> invisible units cast no shadow.
5. `CWorldClient::EnsureObjectRenderData` (0x56D7A0, called from the options-apply 0x65271C): for every object of list +0xB8, if `IsShadowEnabled` is false -> `ResetRenderBuffers` (frees the texture and the receiver arrays).

### 1.3 Shadow-pass order inside one frame
`RenderObjects`: ClassifyCellObjects (all lists) -> aged list handling (0x400 flag drop, section 2.4) -> draw buckets (flags 0x40 / 0x80 of the world) -> terrain prints (+0x1B8/1BC/1C0, enabled by EnableFootprints/Bloodprints/Fireprints g_0x79BD50/4C/54; the callback is mis-named `CBridgeShadow::RenderShadow` and draws prints, not shadows) -> **shadow pass** (flag 0x200) -> hidden-unit markers.

### 1.4 How often is the shadow recomputed
At 0x51CF5A: owner flags F = `*(owner+8)`, specific flags S = `this+8`.
```
recompute = ((F & 0x600) == 0x200)  ||  ((F & 0x200) == 0)  ||  (S & 8)
```
- F & 0x200 : "static" object. Set by `CMapObject::Activate` (0x517500) for every owner whose typeId != 0x50 (and by WorldClient::OnUnitCreated for non-units); the parts are flagged 8 too. Units are NOT static.
- F & 0x400 : "draw cache valid". `CObject3DClientSpecific::Draw` (slot 19, 0x51B7E0) sets it at its end when it used the cached batch (stamping `this+0xEC = timeGetTime()` and `S |= 8` when the cache was just (re)built) and clears it for non-static objects.
- S & 8 (`this+0x8` bit 3): "texture just created / geometry cache just rebuilt" - forces a recompute; cleared at the end of the recompute.
So: units and every non-static object: full recompute EVERY frame they are in a shadow bucket. Static objects: once, then reuse the cached receiver mesh + texture (only the final DrawQuadBatch runs) until `RenderObjects` drops their 0x400: the objects of the "aged" list g_0x7AF508 (flag 0x200 and `now - specific+0xEC > LightingFreq`, default 1 ms, i.e. practically all) are sorted by +0xEC and the oldest `max(10, count/8)` per frame lose 0x400 -> Draw rebuilds its cache, sets S|=8 -> shadow recomputed. A static object is therefore refreshed about every 8 frames when >= 80 static objects are around (every ceil(N/10) frames below that). The sun moves per game hour, which this refresh follows.

## 2. `CObject3DClientSpecific::Render` 0x51CE60 (4952 bytes, thiscall, 1 stack arg, ret 4)

Signature: `bool Render(this = CObject3DClientSpecific*, ctx = I3DFigureImpl* = &DAT_007AF060)` (the decompile types it float). `ctx+8` = pointer DAT_007AF068 =
the **CD3DLibrary / "CViewFrustum" object** (0x94 bytes: 16 matrix stacks at +0x14 + 8*i {buffer, depth}, CullBox, `+0x0C` = 3DfpFPU pipeline object);
`ctx+0x0C` = the **2DintMMX graphics processor** (GetGraphicsProcessor). Always returns 1.

### 2.1 Pseudo-code with constants
```
if (!(g_0x79BD0C > 0 && kindSwitch(owner.typeId) && !(owner.flags & 0x48) && owner->vt[21]() == 0)) return 1;   // section 1.2
pipe3d = *(DAT_007AF068 + 0x0C); gfx2d = *(ctx + 0x0C);
if (this+0x7C == 0) {                                      // first time
    this+0x7C = CTextureManager::CreateFormat25(DAT_007AF744);   // managed 64x64 A4R4G4B4, FatalError "Can't create texture for shadow rendering!\n"
    sprintf(name, "SR%d", owner.id (+0xC)); texture.name(+0x1C) = name;   // decompile lost the argument; asm 0x51CF26 pushes owner+0xC
    this.flags |= 8;
}
if (!recompute) goto draw;                                 // section 1.4

// ---- light direction ----
L = (DAT_007AF230, DAT_007AF234, DAT_007AF238);            // static (0,0,0): only written by its static initialiser
for light in CLightManager (DAT_007AF748) iteration {
    if (light.flags(+8) & 0x400 || light.flags & 0x80) continue;          // 0x80 = detached from terrain, 0x400 = disabled / negative radius
    if (light.kind(+0x10) == 0x31) {                                       // point light
        d = owner.pos(+0x1C) - light.pos(+0x1C);  d2 = |d|^2;
        if (d2 >= light.r2(+0x100)) continue;
        w = (1 - light.invr2(+0x104) * d2) * (0.3*R + 0.6*G + 0.1*B);      // colour at light +0x98,+0x9C,+0xA0
        if (light.flags & 0x800) w *= 10;
        dir = (d2 == 0) ? (DAT_007AF230..238) : d / sqrt(d2);              // points AWAY from the light
        L += dir * w;
    } else {                                                               // kind 0x2E directional (the sun)
        w = 0.3R+0.6G+0.1B;  L += w * light.dir(+0xD4,+0xD8,+0xDC);        // light travel direction
    }
}
L = normalize(L) (if |L| != 0);
elev = atan2(|L.z|, hypot(L.x, L.y));
if (elev < 20 deg) { z = -hypot(L.x,L.y) * 0.36397 (=tan 20 deg); L = normalize(L.x, L.y, z); }   // min elevation 20 deg, forces downward
```
The sun is the directional light object at `I3DFigureImpl+0x1C` set per frame by `CWorldClient::UpdateDayLight` (0x566360):
direction = (cos el * cos az, cos el * sin az, -sin el), az = hour/24 * 2 pi; el (deg) = 60 - 3.75*|h-12| for 4 <= h <= 20 (60 at noon, 30 at 4h/20h), 30 + 45*(4-h)/4 for h < 4, 30 + 45*(h-20)/4 for h > 20; indoors fixed (0.5, 0.5, -0.707). Colour = 24-entry table interpolated. (The docs/shadows.md remark "fixed (-0.23, 0.30, 0.93)" is a measurement at one state, not a constant.) The default renderer sun created in InitRenderer is dir (5,5,-8), colour (1,1,1). Only kinds 0x2E and 0x31 exist in `CLightManager::CreateByKind`.
Point lights made by `ObjLight_Create` (0x511830, units / torches carrying light) get flags |= 0x580 which includes 0x400 -> they are IGNORED here; only lights made by `CEffectPointLight::Activate` (positive radius) and others without 0x400 count.

```
// ---- projection matrices (scratch matrix stack = stack #10 of DAT_007AF068: buffer +0x64, depth +0x68) ----
Proj = Camera_BuildBillboardMatrix(L)    // 0x4F1440; q = Camera_DirectionToYawPitch(L) (0x4F15C0, quaternion about -z if L.y>0 else +z, angle acos(L.x/|Lxy|), x clamped to [-1,1]);
                                         // v = q * L (= (|Lxy|, 0, Lz)); Proj = identity with [2] = -v.x/v.z, [6] = -v.y/v.z, [10] = 0   (x' = x - (vx/vz) z, y' = y, z' = 0)
push Proj
q = DirectionToYawPitch(L);  owner.rot(+0x34) = q * owner.rot;  Quat_ToMatrix4(owner.rot -> owner.matrix(+0x54));  owner matrix translation elements (+0x60,+0x70,+0x80) = owner.pos; bottom row 0,0,0,1
q = conj(q);  owner.rot = q * owner.rot  (restores the quaternion; the MATRIX at +0x54 stays the q-rotated one, UNCERTAIN consequence in 2.3)
M = copy of owner.matrix; M[3] = M[7] = M[11] = 0 (translation removed)   -> push top*M   (top = Proj * R_owner')
// ---- pass 1: transform every part ----
bounds(this+0x80,+0x84,+0x88,+0x8C) = (+FLT_MAX, +FLT_MAX, -FLT_MAX, -FLT_MAX) = (minX, minY, maxX, maxY)
n = 0; point buffer A = DAT_007AF1F8 (float2 per vertex)
for i in 0 .. owner.partCount(+0xD4):  part = owner.parts(+0xD0)[i]
    if (part.pos.len2 > 1e10 or part.flags(+8) & 0x80) continue;       // parked / hidden part
    Quat_ToMatrix4(part.rot(+0x34) -> part.matrix(+0x54)); part matrix translation = part.pos(+0x1C..+0x24); push top*partMatrix
    if (owner+0xF0 == 0) n += CFigure::SubmitMorphedVertices(part, DAT_007AF068, top, A + n*8, &this+0x80)          // 0x5A0CD0, call at 0x51D778
    else                 n += (owner+0xF0)->vt[13](name(part->vt[7]()), part+0x128, top, A + n*8, &this+0x80)     // CRenderScene::GetEntryVertices 0x4F4680, call 0x51D729
    pop one matrix
pop twice (part loop leaves the Proj*R' matrix; both removed)
// ---- scale ----
sx = 63.0 / (maxX - minX);  sy = 63.0 / (maxY - minY);  // fdivr operands at [0x73D044], asm 0x51D878 / 0x51D88D  (division by zero not guarded)
ox = -sx*minX;  oy = -sy*minY
for k in 0 .. n: B[k] = (int) round(sx * A[k].x + ox), (int) round(sy * A[k].y + oy)     // B = DAT_007AF1E0 (int2), fistp = round-to-nearest-even; asm 0x51D8E7 loop
// ---- raster ----
scratch = CTextureManager::GetOrCreateFormat25(world->vt[34]());  LockSurface(scratch, &DDSURFACEDESC2)   // flags 0x821; FatalError 'Can't lock render surface for texture "%s"\n'
desc = { int64[6] x/uv, +0x30 = (first texture of set this+0x20: if (tex.flags & 0x2000) tex+0x60 else 0), +0x34 = lpSurface (desc+0x24),
         +0x38 = 0x200, +0x3C = lPitch (desc+0x10) }
memset(surface, 0, 0x2000)                               // 0x800 dwords = 64*64*2, assumes pitch 128  (asm 0x51DA9C)
BASE = 0; n = 0
for part: (same skip test; BASE |= (part.f_0x188 >> 10) & 1  evaluated even for hidden parts)
    n += CFigure::EmitTriangles2D(part, gfx2d, B + n*8, &desc)                       // 0x5A0E80 call 0x51DBCC     (or scene vt[14] = CRenderScene::DrawEntry 0x4F4850, call 0x51DB98)
if (g_0x79BD0C == 2) { gfx2d->vt[11](surface, 64, 64);  gfx2d->vt[12](surface, 64, 64); }   // vertical then horizontal blur (0x51DC04 / 0x51DC16)
UnlockSurface(scratch)
EnterCriticalSection(&DAT_007AEE78); hr = IDirect3DDevice7::Load(dev(+0x54), dstSurf = (this+0x7C)->surfaceWrapper(+0x5C)->+0x10, 0, srcSurf = scratch..+0x10, 0, 0) [vtable +0xAC]; renderDevice(DAT_007AF080)+8 = hr; Leave
// ---- receiver rectangle (world space, at the owner's z) ----
q = (conjugated q of above) -> R = rotation matrix of q^-1 (z rotation back to world); corners are SoA in DAT_007AF208 (one 0x40-byte block, x[4] y[4] z[4] w[4]):
   c0 = pos + R*(minX, maxY, 0)   c1 = pos + R*(maxX, maxY, 0)   c2 = pos + R*(maxX, minY, 0)   c3 = pos + R*(minX, minY, 0);  z = owner.pos.z, w = 1
centre = owner.pos + owner.matrix(+0x54)(3x3) * owner.offset(+0x128,+0x12C,+0x130)     // NOTE uses the q-rotated matrix, see 2.3
CWorldClient::RenderShadowVolume(&DAT_007AF5B8, &L, &centre, owner.radius(+0x134), &DAT_007AF208, &this+0x4C, &this+0x5C, &this+0x6C, 0.0f, drawObjects = (BASE == 0))   // call 0x51E08B
if (this+0x50 == 0) this+0x90 = 0 (empty box) else { gfx3d->vt[7](&this+0x90, this+0x4C data, this+0x50 groups); this+0x94..0x9C -= owner.pos }   // receiver bounds, relative
this.flags &= ~8
// ---- draw (also for cached objects) ----
if (this+0x50 != 0) {
    diffuse = 0x80ffffff;  if (typeId == 0x50) diffuse = ((int)round(owner+0x240 (CUnitClientSpecific) +0x78 (unit alpha 0..1) * 128.0) << 24) | 0xffffff;
    I3DFigureImpl::SetTexture(&DAT_007AF060, stage 0, this+0x7C);            // IDirect3DDevice7::SetTexture
    edge = CTerrain::GetEdgeFadeAlpha(DAT_007AF738, &owner.pos);              // 0..255
    CRenderDevice::DrawQuadBatchClippedB(DAT_007AF080, vtx = this+0x4C data, uv = this+0x5C data, count = this+0x50, idx = this+0x6C, idxCount = this+0x70, diffuse, edge << 24, 0, 0.9999f)   // call 0x51E19B
}
```
Draw state (from the tracer, docs/shadows.md): FVF 0x1C4 pre-transformed, Z test on, Z write off, SRCALPHA/INVSRCALPHA, linear, WRAP, COLOROP/ALPHAOP MODULATE. Final alpha = texture alpha nibble/15 * diffuse alpha / 255, texture RGB = 0 -> black; so the darkest possible shadow is 128/255 = 50 %. `edge << 24` is passed as the second colour (vertex specular dword in the FVF 0x1C4 vertex built by DrawQuadBatchClippedB; its alpha is the fixed-function fog factor when vertex fog is on) - how it is consumed on screen is UNCERTAIN. `0.9999` multiplies the screen z of each vertex (pull towards the camera).

### 2.2 Geometry of the caster bitmap (what the 64x64 texture means)
- Frame: horizontal plane through the owner's origin; axes x' = horizontal direction of the light, y' perpendicular (z rotation by the q above). A model point P (owner space, after parts) maps to x' = X - (Lxy/Lz) Z, y' = Y with (X,Y,Z) in the aligned frame: the **shadow footprint on flat ground at the owner's z**, not a light-space silhouette. The receiver mesh then maps terrain vertices onto this plane along L (SkyMesh_Build 0x4D8000 builds the basis from corners: origin c3, +u = c2-c3 (x'), +v = c0-c3 (y'); u = (x'-minX)/(maxX-minX), v = (y'-minY)/(maxY-minY)). Pixel column = u * 63 and row = v * 63 (no flip), but u spans 0..1 over 64 texels, so there is a ~1.5 % (one texel) scale error at the far edges.
- The texture is **fitted to each object's own footprint rectangle**: the silhouette always touches all four texture edges (non uniform scale in x and y). Effective resolution = 64 px across the footprint, whatever its size. WRAP addressing is used.
- Padding vertices of the SoA 4-blocks (up to 3 per part) are transformed and enter the bounding box too (their value: whatever the .fig block holds; UNCERTAIN, probably copies/zeros).
- Owner/specific scale (`CObject3DClientSpecific::+0xF0..+0xF8`, applied by Draw as a scale matrix) is NOT applied in RenderShadow - the shadow of a scaled object uses the unscaled mesh (UNCERTAIN whether scale also lives elsewhere, e.g. in morph params).

### 2.3 Oddities worth knowing (possible bugs)
- The owner's cached matrix (+0x54) is left in the q-rotated state, and the "centre" argument of RenderShadowVolume is computed from it: `centre = pos + (R_obj-with-extra-light-yaw) * offset(+0x128..0x130)`. For an offset along the vertical axis (units) this is harmless; for horizontally off-centre objects the centre is rotated by the light yaw. UNCERTAIN effect.
- No guard against zero extent (all vertices share x' or y'): 63/0 -> inf -> NaN -> `fistp` indefinite -> the 2DintMMX fillers have NO clipping and would write far outside the 8 KB surface.
- Lights that sum to exactly zero would give NaN (never happens: the sun is always present).
- `LockSurface` failure path leaks the light iterator reference only on the error exit.
- `sprintf(name, "SR%d", id)`: the name is not unique per frame but per owner id; harmless.

### 2.4 Fields of CObject3DClientSpecific (0xFC bytes, kind 0x46, attached at CObject3D+0x94) used by the caster pass
| off | meaning |
|---|---|
| +0x00 | vtable 0x73DEFC-derived (slot 20 = RenderShadow, slot 19 = Draw) |
| +0x08 | flags; bit 3 (0x08) = shadow must be recomputed (set on texture creation and by Draw's cache rebuild, cleared at the end of the recompute); bit 0x20 tested in IsShadowVisible (UNCERTAIN whether the specific ever has it; the on-screen flag set by Classify/Draw is on the OWNER) |
| +0x1C | owner (CMapObject*) |
| +0x20 / +0x24 | primary / secondary texture set pointers; `**(this+0x20)` = first texture (flag +8 & 0x2000 only set for CTree owners (kind 0x35), then +0x60 is the source map of the masked fill) |
| +0x4C | CArray of 0x40-byte blocks = RECEIVER VERTICES, SoA 4-wide (x[4], y[4], z[4], w[4]); {+0x4C data, +0x50 block count, +0x54 capacity, +0x58 grow} |
| +0x5C | CArray of 8-byte (u,v floats) = receiver uv, 4 per block; {+0x5C data, +0x60 count, +0x64 cap, +0x68 grow} |
| +0x6C | receiver index buffer (short*, allocation pointer at -4), +0x70 index count, +0x74 capacity |
| +0x7C | the object's own shadow texture (CTexture*, kind 0x25, 64x64 A4R4G4B4, managed, refcounted) |
| +0x80 / +0x84 / +0x88 / +0x8C | light-plane bounds: minX, minY, maxX, maxY (x'/y' footprint, relative to the owner origin); reset to 0 by ResetRenderBuffers |
| +0x90..+0xC7 | cull box of the receiver mesh (14 dwords): [0]=flags (|=3), +0x94..+0x9C centre xyz (made relative to the owner), +0xA0 sphere radius, +0xA4..+0xAC half extents (+hx,+hy,+hz), +0xB0..+0xB8 (-hx,-hy,-hz) (decoded from 3DfpFPU slot 7, 0x10007B80) |
| +0xC8..+0xD4 | screen RECT of the object (Draw) |
| +0xD8 / +0xDC | wounds texture / blend (not shadow) |
| +0xE0 / +0xE4 | texture name CStrings; +0xE8 float timer; +0xEC DWORD time of the last geometry-cache rebuild (timeGetTime); +0xF0..+0xF8 scale xyz |

Owner (CMapObject) fields read: +0x08 flags (0x08/0x40 skip, 0x10000 invisible, 0x20 on screen, 0x200 static, 0x400 draw cache valid), +0x0C id, +0x10 kind (0x35 = CTree), +0x1C pos, +0x34 rot (w,x,y,z), +0x54 4x4 matrix, +0x94 specific, +0xD0/+0xD4 parts (CArray of CFigure*), +0xF0 render-scene object (CRenderScene, vt 0x73D790) or 0, +0x124..+0x14C bounds block (+0x128..+0x130 centre offset, +0x134 radius), +0x240 CUnitClientSpecific (+0x78 alpha float).
Part (CFigure) fields read: +0x08 flags (&0x80 hidden), +0x1C pos, +0x34 rot, +0x54 matrix, vt[7] GetName, +0x188 flags (0x400 = part named "BASE*" (case-insensitive 4-char prefix, set in `CObject3D::BuildFromAnimation` 0x5179E0 / 0x517240; "CROWN*" -> 0x90, "EMPTY*" -> 0x890), +0x128/+0x12C morph delta array {float xyz per vertex, count}.
Globals: DAT_007AF1F8/1FC/200/204 float2 vector {data,size,cap,grow} initial capacity 0x1000 vertices (32 KB); DAT_007AF1E0/1E4/1E8/1EC int2 vector (same); DAT_007AF208/20C/210/214 corner CArray (1 block); DAT_007AF230/234/238 start of the light sum (0,0,0); DAT_007AF748 CLightManager; DAT_007AF744 global texture manager; DAT_007AF738 terrain (CTerrain); DAT_007AF080 CRenderDevice (+0x54 IDirect3DDevice7*, +8 last HRESULT); DAT_007AF068 CD3DLibrary/frustum object; DAT_007AF060 I3DFigureImpl (ctx); DAT_007AF5B8 the CWorldClient instance; DAT_007AEE78 DirectDraw CRITICAL_SECTION; DAT_007C2E00/E18 CFigure scratch (uv ints, morphed vertices); DAT_007AEEB8 / DAT_007AEED0 same for CRenderScene.

## 3. Callees

### 3.1 `CFigure::SubmitMorphedVertices` 0x5A0CD0 (thiscall; this = part; ret 16)
`(ctx = DAT_007AF068, matrix, outFloat2, bounds[4]) -> vertexCount (= f_0xA0 * 4)`. Part vertices `+0x9C` are SoA blocks of 4 vertices, 0x40 bytes per block (x[4], y[4], z[4], pad[4]), `f_0xA0` blocks. If `+0x12C` (morph count) != 0, a morphed copy base+delta (delta array `+0x128`, 3 floats per vertex, vertices >= count copied unchanged) is built in the static buffer g_0x7C2E18 (grows by max(size/8 clamped 4..0x400) blocks); then `ctx->+0x0C (3DfpFPU pipeline)->vt[29](matrix, vertices, out, f_0xA0, bounds)`.
`3DfpFPU vt[29]` = 0x1000BD00: for each group of 4: `out.x = m0*x + m1*y + m2*z + m3`, `out.y = m4*x + m5*y + m6*z + m7` (rows 0 and 1 only, no perspective), stored as float2 (8 bytes per vertex), and bounds updated with branch-free min/max: `bounds[0]=min x, [1]=min y, [2]=max x, [3]=max y`.
### 3.2 `CFigure::EmitTriangles2D` 0x5A0E80 (this = part; `(gfx2d, vertsInt2, desc*) -> f_0xA0*4`)
UV floats `+0xAC` (`+0xB0` entries) * 255.0 rounded -> int pair buffer g_0x7C2E00. Triangle list: indices (ushort) `+0xC4`, count `+0xC8`; each index selects a 6-byte component at `+0xB4`: `[0]` = vertex index (into the screen vertex array), `[4]` = uv index. For every triangle the 8-byte pairs are copied (`fild/fistp qword`, i.e. int64 moves) into the descriptor: `desc[0]=v0.xy, [1]=uv0, [2]=v1.xy, [3]=uv1, [4]=v2.xy, [5]=uv2` (each int64 = low dword x or u, high dword y or v) and drawn with `gfx2d->vt[8](desc)` (flat) if `desc+0x30 == 0`, else `vt[9]`. No culling, no clipping here.
### 3.3 The "other implementation": object at CObject3D+0xF0
`CObject3D::LoadModel` (0x516DA0) stores there the figure instance returned by `CRenderManager::FindOrAdd / FindNearestFigure` (world->vt[23] = CRenderManager at world+0x34): a **CRenderScene** (0xB0 bytes, `NewFigureInstance` 0x4F7B10, final vtable 0x73D790). Its slots: **13 (+0x34) = `CRenderScene::GetEntryVertices` 0x4F4680** and **14 (+0x38) = `CRenderScene::DrawEntry` 0x4F4850**. The scene keeps the geometry of all parts in shared arrays and a std::map (`+0x9C`) name -> entry; the part supplies the NAME (vt[7]) and the morph deltas (`part+0x128`).
Entry (map node) fields: +0x1C first vertex block (index*0x40 + scene+0x3C = vertex base), +0x20 block count, +0x2C first uv, +0x30 uv count, +0x34 first component (6-byte records at scene+0x6C), +0x44 first index (ushort at scene+0x8C), +0x48 index count. GetEntryVertices = same morph + 3DfpFPU vt[29] call (pipeline pointer stored at scene+0xAC); DrawEntry = same uv scaling and triangle emission but ALWAYS the flat filler (`vt[8]`; the masked fill is never used on this path).
Who uses which: client units/hero units/effect figures are loaded by `LoadModel` (callers CWorldClient::CreateHeroUnits, OnUnitCreated, CEffectArrowFigure, CEffectMoshka, CI3DFigureHolder) -> scene path; `CObject3D::BuildFromAnimation` (server spawn, CLeverObject::SwitchState, ReadSaveObjects, Respawn) builds the parts via the figure manager and leaves +0xF0 == 0 -> CFigure path. Which concrete objects of the client end up on which path was not verified (UNCERTAIN).
`part flag +0x188 & 0x400` = part named "BASE..." (e.g. a building's base plate): if ANY visible-or-hidden non-parked part has it, `drawObjects` = false in the RenderShadowVolume call, i.e. the shadow volume then only produces terrain receiver triangles, not triangles of other objects (bridges/buildings).
### 3.4 Helper functions (one line each)
- `Camera_BuildBillboardMatrix` 0x4F1440: the oblique projection described in 2.1 (the name is misleading; no camera involved). `Camera_DirectionToYawPitch` 0x4F15C0 (asm checked): `r = 1/|xy|; c = clamp(x*r, -1, 1); a = acos(c); axis = (0,0,-1) if y*r > 0 else (0,0,1); Quat_FromAxisAngle2(out, axis, a)`.
- `Quat_MulAssign` 0x4018A0: `this = q * this` (asm/decompile verified; the comment "this*param" is the other order). `Quat_ToMatrix4` 0x4D9AA0: standard rotation block. `Matrix4_Mul` 0x4D9880 row-major product. `Matrix4_Identity` 0x51E1C0. `MatrixStack_Push` 0x4D9B80: pushes `param * top` (note: transposed multiplication order vs Matrix4_Mul).
- `CTexture::LockSurface` 0x690FC0: `EnterCriticalSection(DAT_007AEE78)`, zero a DDSURFACEDESC2 (0x7C bytes), `IDirectDrawSurface7::Lock(0, desc, 0x821 = WAIT|WRITEONLY|NOSYSLOCK)` on `tex+0x5C -> +0x10`, result stored at `+0x5C->+8`. `UnlockSurface` 0x691030: leave section + `Unlock` (vtable +0x80).
- `CTextureManager::CreateFormat25` 0x692010 / `GetOrCreateFormat25` 0x692140: kind-0x25 texture (vt+0x5C factory), `+0x20 = +0x24 = 0x40`, DDPIXELFORMAT looked up by id 0x4444 in the manager's format map (+0xE4): A4R4G4B4 (alpha mask 0xF000, R 0x0F00, G 0x00F0, B 0x000F, 16 bit); an MMP-like header {'MMP', 64, 64, 1 mip, id 0x4444, 16, masks/shifts/bits}. `CreateFormat25`: flags `(& ~0x1C0) | 0x200` = managed (DDSCAPS2_TEXTUREMANAGE) + dynamic hint; one per caster (only caller: Render). `GetOrCreateFormat25`: flags `(& ~0x3C0) | 0x400` = SYSTEM memory (DDSCAPS_SYSTEMMEMORY, lockable) + dynamic hint; cached in the manager at +0xE0; ONE shared scratch for all casters (sequential use). Missing 4444 format -> FatalError "Can't find texture format %d.". `CTexture::QueryPixelFormat2` 0x68F6C0 does the CreateSurface (CDXDirectDrawSurface wrapper at tex+0x5C: +4 refcount, +8 HRESULT, +0xC device, +0x10 IDirectDrawSurface7*).
- `IDirect3DDevice7::Load` (vtable +0xAC, slot 43) copies the scratch into the managed texture (uploads 8 KB) inside the DDraw critical section, every recompute.
- `CTerrain::GetEdgeFadeAlpha` 0x6CB020: only when terrain `+0x94 & 4`: with W = g_0x79BD34 and distances to the four map borders (map size terrain +0x10C/+0x110), `d = sqrt(sum of squares of the outside parts)`, result `255 - round(min(d,W)/W*255)`; else 255.
- `CLight::LuminanceAt` 0x68D730 is the same weighting as the inline code.

## 4. 2DintMMX.dll polygon filler and blurs

`GetGraphicsProcessor` (export, 0x10003... RVA 0x36E0) returns object `DAT_10012FA0` with vtable `0x10012140`. Slots (stdcall args after `this`; MMX asm, no decompile): 
0 dtor 0x10003700, 1 0x10001000, 2 0x10001220, 3 0x10001490, 4 0x100015F0, 5 0x10001780, 6 0x100019D0 (1..6 not analysed), 7 `0x10001AB0` 2x2 average downscale (dst, src, n), **8 `0x10001B50` flat triangle (desc)**, **9 `0x10001EB0` masked triangle (desc)**, 10 0x10002930 (mode 0..4 converter, not analysed), **11 `0x10003300` vertical blur (ptr, width, height)**, **12 `0x10003400` horizontal blur (ptr, width, rows)**, 16.. data.
### 4.1 Triangle descriptor (0x40 bytes, built on the stack of Render)
`+0x00 x0, +0x04 y0, +0x08 u0, +0x0C v0, +0x10 x1, +0x14 y1, +0x18 u1, +0x1C v1, +0x20 x2, +0x24 y2, +0x28 u2, +0x2C v2` (int32), `+0x30` source map pointer (0 = flat), `+0x34` destination surface pointer, `+0x38` source pitch in bytes (always 0x200 = 256 texels * 2), `+0x3C` destination pitch in bytes (the real lPitch of the lock; assumed 128).
### 4.2 Flat fill (slot 8, 0x10001B50) - pixel arithmetic
- Pixel = 16-bit A4R4G4B4. The fill **stores 0xF000** (alpha 15, RGB 0) into every covered pixel: plain overwrite, **no accumulation / no blending** (overlaps are idempotent). Destination row stride = `[desc+0x3C] >> 1` pixels.
- Vertices are rotated so T is the topmost vertex (min y); the order is always a cyclic rotation of (v0, v1, v2) (winding preserved). With B,C the other two: draws only if `(yC-yT)*(xB-xT) - (xC-xT)*(yB-yT) > 0` (pixel y down: clockwise v0->v1->v2). Degenerate / opposite-wound triangles are skipped. For a closed mesh the clockwise-in-plane triangles already cover the whole silhouette; thin open meshes are only drawn from one side.
- Edge walking is integer Bresenham-style per scan line from row yT to row max(yB,yC) INCLUSIVE; at each row the span goes from the x of edge T-C to the x of edge T-B (switching to C-B / B-C after the middle vertex), BOTH ENDS INCLUSIVE (`count = xB - xC + 1`, skipped when <= 0). So boundary pixels are always filled (no top-left rule): the silhouette is dilated by up to ~1/2 pixel. Horizontal edges are handled (dy = 0 cases set the start x to the other vertex).
- **No clipping at all** (callers guarantee 0..63 through the bounding-box scaling).
### 4.3 Masked fill (slot 9, 0x10001EB0)
Same orientation test (det > 0 on the same expression), affine interpolation of (u,v) along the edges with integer error terms and `idiv`; per pixel it reads `src[(first_uv_int) * 0x200 bytes + (second_uv_int) * 2]` - i.e. the row is the FIRST of the pair (u as stored by EmitTriangles2D = first float of the uv entry; UNCERTAIN naming) - and if **bit 15 of the source texel is set it stores 0xF000** to the destination, otherwise leaves the destination untouched. uv values are 0..255 (uv*255). Used only on the CFigure path with a texture having flag 0x2000 and a non-null `+0x60`. No function in the exe writes a non-zero `CTexture+0x60` (QueryPixelFormat2 / Init / FreePixelBuffer only zero or free it; LoadMipChain and FillSurface keep their data elsewhere), so the masked path is dead code in the shipped exe (UNCERTAIN: aliased writes cannot be excluded). Consistent with the earlier finding "no caster texture has the flag".
### 4.4 Blur kernels (only when ShadowQuality == 2; vertical first, then horizontal; both called with (surface, 0x40, 0x40))
Pixel value = `n * 0x1000`, n = alpha nibble (0..15); R,G,B stay 0.
- slot 11 vertical (0x10003300): works on 4 pixel columns at a time (MMX qword), row stride = width*2 bytes. It first shifts every word right by 8 in place (0xF000 -> 0x00F0), then for each row computes the sum of rows r-1, r, r+1 (rows 0 and h-1 only have TWO taps), `out = ((sum * 0x5556) >> 16 [signed pmulhw]) << 8 & 0xF000`. Result nibble = `floor((sum of nibbles) / 3)` (3 taps interior, 2 taps at the top/bottom border: (a+b)/3, i.e. borders are darkened to 2/3).
- slot 12 horizontal (0x10003400): per row (rows contiguous, stride = width*2): `out[i] = ((p[i-1] + p[i] + p[i+1]) * 0x5556 >> 16) & 0xF000`, first and last pixel only two taps `(p0+p1)`, `(p[w-2]+p[w-1])`; reads original values of the row (delayed store). Same nibble result `floor(sum/3)`.
- So a fully solid area stays 15 inside, but because the silhouette touches the texture border the 1-pixel border and silhouette edges fade to 10 / 11 / ... ; blur kernel overall ~3x3 box, ~1.5 px radius. Quality 1 = hard 1-px stair-stepped edges.

## 5. Data flow (per frame)
```
CWorldClient::RenderObjects 0x56AFE0
  ClassifyCellObjects 0x56A990   -> shadow buckets (0x7AF518/28/38/48/58), IsShadowVisible 0x51E300, CAnimationSystem2::Update
  [draw pass]  CObject3DClientSpecific::Draw (slot 19) -> may set owner 0x400, specific 0xEC, specific |= 8
  [shadow pass, flag 0x200] CallVirtualSlot24 0x5783B0 -> CMapObject::ForwardHolder_v24 0x516490 -> CObject3DClientSpecific::Render 0x51CE60
       light sum (CLightManager) -> Proj (0x4F1440, 0x4F15C0) -> per part: Quat_ToMatrix4, Matrix4_Mul,
       CFigure::SubmitMorphedVertices 0x5A0CD0 | CRenderScene::GetEntryVertices 0x4F4680  -> 3DfpFPU vt[29]
       -> scale 63/extent -> LockSurface -> per part CFigure::EmitTriangles2D 0x5A0E80 | CRenderScene::DrawEntry 0x4F4850 -> 2DintMMX vt[8]/vt[9]
       -> (quality 2) vt[11], vt[12] -> UnlockSurface -> IDirect3DDevice7::Load -> RenderShadowVolume 0x56C750 (receiver mesh)
       -> 3DfpFPU vt[7] receiver bounds -> SetTexture -> DrawQuadBatchClippedB 0x4EA4A0
```

## 6. What a replacement has to reproduce / may change
Must keep (visible behaviour that the user perceives as "the game"): per-kind switches (UnitShadow/BuildingShadow/FloraShadow) and ShadowQuality; light direction made of sun + positive point lights, min elevation 20 deg; invisible / hidden owners cast nothing; shadow darkness 50 % max, unit alpha fades the shadow (alpha * 128), terrain edge fade; shadow lies on terrain (and on objects unless a BASE part is present).
May change: the footprint-on-flat-ground model (a real depth-based shadow map handles height, cliffs and receivers directly), 64x64 fitted bitmap, flat fill and the hard-coded blur, per-object textures, the 8-frame refresh of static objects, the z*0.9999 hack, the unnormalised UV scale error.
If keeping the bitmap approach: the caster is fully described by (L, owner footprint plane, per-part triangles) as in section 7.

## 7. Data a replacement caster pass needs, and where it lives in game memory
Per caster object `O` (a CMapObject in the shadow buckets g_0x7AF518/28/38/48/58, or any CObject3D with `+0x94 != 0`):
- world transform: position `O+0x1C` (3 floats), rotation quaternion `O+0x34` (w,x,y,z) -> matrix as `Quat_ToMatrix4` (translation = position). (`O+0x54` holds the matrix recomputed each frame by ClassifyCellObjects; RenderShadow leaves it q-rotated afterwards.) The Draw path additionally applies the specific's scale `+0xF0..+0xF8` (not applied by the old shadow code).
- parts: `O+0xD0` (CArray of CFigure*, count `O+0xD4`); per part: local position `+0x1C`, local rotation `+0x34` (animation pose is written there by CAnimationSystem2), skip when `|pos|^2 > 1e10` or `flags(+8) & 0x80`; flag `+0x188 & 0x400` = BASE part.
- per part vertices, world-space = `M_O * M_part * (v + delta)`:
  * CFigure path (`O+0xF0 == 0`): vertices `part+0x9C` SoA blocks (x[4] at +0, y[4] at +0x10, z[4] at +0x20 of each 0x40-byte block), block count `part+0xA0`, vertex count = 4*blocks; morph delta float3 array `part+0x128`, count `part+0x12C`; triangle indices `part+0xC4` (ushort, count `part+0xC8`) -> component records `part+0xB4` (6 bytes, `[0]` = vertex index).
  * scene path (`O+0xF0 != 0`): scene = `*(O+0xF0)`; entry = std::map lookup of `part->vt[7]()` (GetName) in `scene+0x9C` (the helper `RbMap_LowerBound` 0x4F5C90); vertex blocks at `scene+0x3C + entry[+0x1C]*0x40`, `entry[+0x20]` blocks; components at `scene+0x6C + entry[+0x34]*6`; indices (ushort) at `scene+0x8C + entry[+0x44]*2`, count `entry[+0x48]`; morph delta from the PART (`part+0x128/+0x12C`).
- light: sum over the CLightManager (`DAT_007AF748`) as in 2.1, or simply the sun object at `*(DAT_007AF060 + 0x1C)` (dir +0xD4..0xDC, colour +0x98..0xA0).
- hook points inside RenderShadow (asm VAs): light loop 0x51CFB9; matrix setup 0x51D2A9 / 0x51D46A; pass-1 transform 0x51D778 (CFigure) / 0x51D729 (scene); scale 0x51D878; lock 0x51DA11; masked-source pick 0x51DA50; raster 0x51DBCC / 0x51DB98; blurs 0x51DC04 / 0x51DC16; Load 0x51DC57; RenderShadowVolume 0x51E08B; final draw 0x51E19B. The 3DfpFPU transform (`vt[29]`) receives the full matrix, so a hook there sees (Proj*R'*M_part, SoA vertices, group count) but not world-space output.
Typical sizes: scratch vertex vectors start at 0x1000 vertices (grown by max(size/8, 4..0x400)); vanilla meshes (resources/universal-mod/res-unpacked/figures_res, FIG8 headers): unit rig parts 4-172 vertices / 4-286 triangles each, `unhuma.mod` holds 353 part variants (sum 18,034 triangles of which a visible human uses roughly 20-30 parts: ~500-1,500 triangles); creature rigs (unmodg3/unmohi) ~1,700 triangles over all 43 parts; static props 50-700 triangles (stbuho200 59, jbr00 688 over 11 parts). Casters per frame: every object of the +-100 unit cells around the camera that is on screen or has a visible shadow volume: tens of units/trees, up to a few hundred static objects (cache refresh ~1/8 per frame). Receiver triangle counts per frame measured earlier in the lobby: ~1,250 (docs/shadows.md).

## 8. Found elsewhere (not followed)
- `CWorldClient::RenderShadowVolume` 0x56C750, `SkyMesh_Build` 0x4D8000 (really the receiver basis builder), `CTerrain::ClipAndAddTriangle` 0x6CCF20, `Clip_TriangleToFrustumA` 0x4D8490, `Clip_SphereVsPlanePairs`, `CBridgeManager::IsOnQuad`: receiver side.
- `CRenderDevice::DrawQuadBatchClippedB` 0x4EA4A0 (+ `CRenderScene::DrawObjectIfVisible_A` 0x4F2650, `SetMaterialTextures`): the actual draw.
- `CTerrain::SetSunLight` 0x6C8ED0, `TraceSunRay` 0x6C92C0, `TerrainSector_LightVertexSun` 0x6C36B0: terrain self shadow.
- `CWorldClient::UpdateDayLight` 0x566360: sun direction / colour per hour (above).
- `CLight::ApplyDirectional/ApplyPoint/ApplyPointWrap` 0x68D310 / 0x68D450 / 0x68D5A0, `CFigureClientSpecific::RenderLit` 0x5A7A70: vertex lighting of objects.
- Print renderer misnamed `CBridgeShadow::RenderShadow` (0x6CEDE0, used by RenderObjects for the footprint/blood/fire lists).

## 9. Corrections to docs/shadows.md
- typeId 0x54 is CBuilding (not "foliage"); trees are 0x52; the kind switch is UnitShadow (0x50) / FloraShadow (0x52) / BuildingShadow (everything else).
- Light direction starts from (0,0,0) (DAT_007AF230.. never written) - the sun comes from the CLightManager lights; the sun does follow the hour (UpdateDayLight).
- The stride 0x200 in the descriptor is the source map pitch; the destination pitch is the real lock pitch at desc+0x3C (the clear/blur assume 128).
- The textured fill (slot 9) is only reachable on the CFigure path and needs `CTexture+0x60` != 0, which nothing in the exe sets: dead code. The scene path (units etc.) can never use it.
- Flat fill draws only one winding; there is no accumulation (value 0xF000, overwrite).
- Shadow is recomputed every frame only for non-static objects; static ones are cached (section 1.4).

## 10. Open questions (and how to settle them on the rig)
1. Meaning of owner flag 0x08 (shadow gate) and whether the specific's own flag 0x20 is ever set: dump `*(owner+8)` of units/bodies/hidden objects via the DLL port.
2. Which objects use the CRenderScene path vs the CFigure path: read `*(owner+0xF0)` for a unit, a tree and a building.
3. Whether the specific's scale (+0xF0..F8) reaches the shadow (compare shadow size of a scaled monster).
4. Effect of the q-rotated owner matrix on the RenderShadowVolume centre for off-centre objects.
5. How the specific alpha `edge<<24` is consumed (vertex fog on/off in the D3D state trace at the shadow draw).
6. Values of the padding vertices in .fig SoA blocks and their influence on the bounds (dump A for a part with vertex count % 4 != 0).
7. Which of the pair (u, v) in the masked fill is the row (irrelevant while the path is dead).
8. Exact values of K at 0x10023248.. (assumed 0.5) in 3DfpFPU slot 7 and the 0x73DE60/0x73BA30/0x73DF88 constants of the 20-degree test (computed as pi/180*20 by the decompiler).
9. Texture name "SR%d" arguments and the unit-count/triangle statistics above are estimates; measure per frame with a counter around 0x51D778 / 0x51DBCC on the rig.
