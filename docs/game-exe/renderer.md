# The renderer core of game.exe: the D3D7 device, the figure pipeline and the animation system

This page describes how game.exe draws models. It covers:

- the DirectDraw / Direct3D 7 device, the two helper DLLs `3DfpFPU.dll` and `2DintMMX.dll`, the render context with its matrix
  stacks, the render states, the effects and the draw calls (section 2);
- the figures: objects and parts, the scene cache, the `.fig` mesh, how an object and a part are drawn and lit, the shadow and
  the material effects, rain and snow (section 3);
- the animation system (section 4);
- the net state and the buff visuals of `CMapObject` (section 5).

It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These modules were read:

- 0x4E3000-0x501000: the device and the render manager.
- 0x501000-0x50E000: I3DFigureImpl and the animation.
- 0x50E000-0x520000: CMapObject, CObject3D and their specifics.
- 0x59F000-0x5AD000: CFigure and CFigureManager.
- 0x453000: the CFigure constructors.
- 0x5E3000: CI3DFigure.

Pages next to this one:

- `world-client-players.md` section 8: the frame order and `CWorldClient::Render / RenderObjects`.
- `docs/shadows.md`: the vanilla shadow.
- `docs/file-formats/figure-format.md` and `adb-format.md`: the file formats.
- [terrain-lighting.md](terrain-lighting.md): terrain, textures, materials, lights, sky and fog. This page only names their entry
  points.

Function names are those of `functions.tsv`, field names those of `structs.tsv`.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual addresses
(VAs) in game.exe. Offsets are in bytes. "Stack n" means matrix stack n of the render context (section 2.3).

## How to re-implement it (short version)

1. **Everything is transformed on the CPU.**
   - The game loads `3DfpFPU.dll` (`CD3DLibrary::Load` 0x4F0B90) and takes its export `GetTLPipeline`.
   - It creates a plain `IID_IDirect3DHALDevice`. The TnL HAL is skipped (`CRenderDevice::CRenderDevice` 0x4E5E50).
   - Every triangle reaches Direct3D as a pre-transformed `VertexTL` (FVF 0x1C4: x, y, z, rhw, diffuse, specular, u, v; 32 bytes).
     It goes through `IDirect3DDevice7::DrawIndexedPrimitive` with `LIGHTING 0` and `CLIPPING 0` (`InitRenderer` 0x500B70).
   - The vertex-buffer path exists but is dead. `ReserveBatchVertices_Stub` 0x4E7820 returns 0 and `CreateVertexBuffer` 0x4E72A0 has
     no callers, so `FlushVertexBuffer` 0x4E7840 does nothing.
2. **Matrices are row-major floats used with column vectors** (`p' = M p`, translation in `m[3], m[7], m[11]`; `Mat4_Viewport`
   0x4F1370, `CullBox` 0x4F16A0).
   - Sixteen stacks live in the render context `g_0x7AF068` (CD3DLibrary +0x14 + 8n).
   - A push multiplies the new matrix on the right (`MatrixStack_Push` 0x4D9B80: `top * M`). So the matrix pushed last is applied
     first.
   - Stack 1 = viewport * W * projection (screen space). Stack 2 = W * projection (clip space, used by the culler and the clipper).
     W is the y flip of stack 7 (section 2.3).
3. **A model is a `CRenderScene` (0xB0) per (model name, complection).**
   - `CRenderManager::FindOrCreateScene` 0x4F7150 reuses the scene whose three morph coefficients are within 1e-5 (squared distance).
   - Otherwise `CreateScene` 0x4F7B10 blends the 8 `.fig` corners of every part with `lerp(lerp(lerp(c0,c1,s), lerp(c2,c3,s), d), ...,
     h)` (`BuildFigureMesh` 0x4F7F00). The result goes into shared SoA arrays (blocks of 4 vertices: 4x, 4y, 4z, 4w).
   - A buff that "enlarges" a unit only changes the coefficients (`ApplyBuffKinds` 0x50F2D0 adds 0.4). Nothing is ever scaled by a
     matrix.
4. **A part is a `CFigure` (0x220) drawn by a `CFigureClientSpecific`** (`RenderLit` 0x5A7A70).
   - The cull box is tested in clip space.
   - The lights are transformed into figure space. A light kernel writes one colour per *normal* into `+0x138`: the pipeline's
     `vt[40]` for a figure without a scene, the scene's slot 8 for a part of a scene (section 3.5).
   - The `.anm` per-vertex deltas are added.
   - `DrawMeshBatch` 0x4E9010 expands the `{vertexIdx, normalIdx, uvIdx}` components into `VertexTL`s and draws them.
   - Lighting is cached per object (flag 0x400) until a light moves. Only objects with static lighting (flag 0x200) keep the cache
     from one frame to the next (section 3.4).
   - The texture comes from the `.fig` header's `textureNumber` (the texture set). The material comes from the header word 17..25
     (`AttachPart` 0x51B050).
5. **Animation = one key per world tick.**
   - `CUnitClientSpecific::SetAnimation` 0x5352B0 hands the `.adb` entry of the replicated clip to `CAnimationSystem2::SetAnimation`
     0x50CA50. Then it calls `SetTime(worldTime + 1 - startTick)` 0x50D600.
   - `CAnimationTrack::Evaluate` 0x50ACD0 interpolates the keys at `floor(time)` with the fraction: lerp for positions, slerp for
     rotations.
   - `CAnimationNode::UpdateTransform` 0x50C230: a child's position is the parent's position plus the parent rotation applied to the
     child's `.bon` rest offset. The rest offset is blended at the complection.
   - Only the root uses the track's positions. They are scaled by the `.adb` header floats (`GetModelLerp` 0x518D30).
   - The clip ends when `time > lastFrame (+0x20)`. A looping entry (flags +0x14 & 0xC0000000 == 0x80000000) wraps. Otherwise the
     pose holds and the queued clip starts.
6. **The vanilla shadow** is a 64x64 silhouette bitmap draped on the terrain (`RenderShadow` 0x51CE60, `docs/shadows.md`).
7. **The wounds** are a second alpha-blended pass of the same mesh (`DrawIndexedTwoPassBlend` 0x4EB370).

## 1. Conventions

| Thing | Value |
|---|---|
| vertex format | `VertexTL` FVF 0x1C4 (0x20 B): float x, y, z (0..1), rhw, u32 diffuse 0xAARRGGBB, u32 specular (alpha << 24), float u, v [V] 0x4E9010 |
| line format | FVF 0xC4 (XYZRHW + DIFFUSE, 0x14 B) for `DrawPolyline2D` 0x5045D0 [V] |
| primitive | `D3DPT_TRIANGLELIST` (4) everywhere except `DrawSprite` (TRIANGLESTRIP 5) and `DrawPolyline2D` (LINESTRIP 3) [V] |
| mesh storage | SoA blocks of 4 vertices: `VertexSoABlock` {4 x, 4 y, 4 z, 4 w = 1} = 0x40 B; vertex i is block i >> 2, lane i & 3 [V] 0x4F7F00, 0x4F3C60 |
| matrix | 16 floats row-major, used as column-vector `p' = M p`, translation in [3], [7], [11]; product `Matrix4_Mul(out, a, b) = a * b` 0x4D9880; a stack push gives `top * M` [V] |
| projection | `Mat4_Perspective` 0x4F0E80: [0] = cos(fov/2), [5] = cos(fov/2) * aspect, [10] = Q = sin(fov/2) * far / (far - near), [11] = -Q * near, [14] = sin(fov/2) (so w' = sin(fov/2) * z); aspect multiplies y: with 4:3 the x axis is 0.75 of y on screen [V] |
| viewport | `Mat4_Viewport` 0x4F1370: x' = hw * x + hw, y' = -hh * y + hh, z' = z (hw, hh = half size of the device rect +0x24) [V] |
| culling | `CullBox` 0x4F16A0 on stack 2 with 6-bit outcodes (bit 0 x < -w, 1 x > w, 2 y < -w, 3 y > w, 4 z < 0, 5 z > w). Result: 0 inside, 1 partly, 2 outside [V]. The order: with record flag 1, test the 8 corners of the cube centre (+4) +- radius (+0x10) (the cube around the sphere, not a sphere test). AND of the codes != 0 -> 2; all codes 0 -> 0. Otherwise, with flag 2, test the 8 corners centre + min (+0x14) / max (+0x20) (extents relative to the centre) the same way. Still undecided, or no flag -> 1 |
| handedness | the camera's view matrix (`CCamera::BuildViewMatrix` 0x4F0EF0) and `CULLMODE = CW` (2) [V]. z is up in the world (`+0x24` of objects) |
| colours | D3DCOLOR 0xAARRGGBB. The light kernel writes one colour per normal. The specular dword carries only alpha: the edge fade (3.5) and the vertex fog (2.2a) [V] |
| time | animation time = world ticks since the clip's start tick (float; 1 frame per tick, 55 ms at normal speed) [V] 0x5352B0, 0x50D600 |
| complection | three floats (s = strength, d = dexterity, h = height) at `CObject3D +0xC4`; corner order c0 (s0,d0) c1 (s1,d0) c2 (s0,d1) c3 (s1,d1) at h = 0, c4..c7 at h = 1 [V] |
| globals | `g_0x7AF060` I3DFigureImpl (the renderer), `+8 = g_0x7AF068` CD3DLibrary (the context and the stacks), `+0x1C = g_0x7AF07C` the sun CLight, `+0x20 = g_0x7AF080` CRenderDevice; `g_0x7AEE78` the DirectDraw critical section; `g_0x7AF744` texture manager, `g_0x7AF748` light manager |

## 2. The device

### 2.1 Creation (`I3DFigureImpl::InitRenderer` 0x500B70, called once from WinMain 0x456D55) [V]

1. **The helper DLLs.** `LoadLibraries` 0x500540 does `new CD3DLibrary` (0x94).
   - It loads `<Work path>3DfpFPU.dll` and resolves `GetTLPipeline`. The result (the ITLPipeline) goes to `+0xC`.
   - The cpuid MMX bit is required ("MMX required in this version").
   - It loads `2DintMMX.dll` and resolves `GetGraphicsProcessor`. The result goes to `+0x10`: the 2D blitter used by the shadow
     rasteriser and the software cursor.
   - Any failure is `FatalError` + `_exit(-1)`.
2. **The driver.** `CDXDirectDraw::FindHw3dDriver` 0x4EE5D0 picks the first DirectDraw driver whose caps have `DDCAPS_3D`. When there
   is none: `FatalError("Can't find any driver with HW 3D.")` + `_exit(-1)`.
   - `FindHw3dDriver` always runs first. Then a `DrawingTarget` (`+0x2C`, default 0) other than -1 **replaces** its choice by that
     index of the driver list `g_0x7AEE64`. Driver 0 is the primary display driver, whether or not it has HW 3D.
   - An index that is not in the list falls back to `FindHw3dDriver`.
3. **The device.** `new CRenderDevice` (0x17C) 0x4E5E50, in short `CRenderDevice(hwnd, driver, FullScreen, w, h, bpp, 0, 1, zDepth,
   0)`. The arguments are: hwnd, the driver GUID (`+0x10` of the driver node), FullScreen (AppSettings `+0x44`), width `+0x30`,
   height `+0x34`, bpp `+0x38`, 0, 1, z depth `+0x3C`, 0. Device `+0xAC` = the CD3DLibrary.

   **The DirectDraw part** (the base `CDXDirectDraw` ctor 0x4EDD70):
   - `DirectDrawCreateEx` for the driver, `SetCooperativeLevel`, and `SetDisplayMode(w, h, bpp, refresh)` when fullscreen.
   - The ctor repeats the cpuid MMX check ("MMX required in this version" + `_exit`).
   - It loads its **own** `2DintMMX.dll` handle (`+0x48`) and `GetGraphicsProcessor()` blitter (`+0x4C`). Failures throw "Can't load
     2D graphics library" or "Loaded 2D graphics library have no ...".
   - `+0x34` = the hwnd, `+0x38` = the display-mode list.
   - `CreateSurfaces(backBuffers, with3D)` 0x4EEE30, called with 1 back buffer:
     - fullscreen: a flipping complex primary 0x2218 (CAPS | BACKBUFFERCOUNT, PRIMARYSURFACE | FLIP | COMPLEX (| 3DDEVICE)), then
       `GetAttachedSurface(BACKBUFFER)`;
     - windowed: the primary plus an OFFSCREENPLAIN | VIDEOMEMORY | 3DDEVICE back surface with the window rect `+0x24..+0x30`. It
       takes the **primary's pixel format** (`GetPixelFormat`), so the desktop bit depth decides the device depth test below. When the
       surface is not in video memory: "Back buffer is not in video memory";
     - more than 10 back buffers throws "Probably, this is a PROGRAMMERS ERROR";
     - 0 back buffers: the render surface `+0x18` wraps the primary itself (in both modes).
   - Then the YUV surface probe for the Bink video. The first of YUY2 / UYVY / UYNV / YUNV / YV12 / YVU9 that the driver can Blt goes
     to `+0x3C`, the overlay one to `+0x40`. The FOURCC probes need `DDCAPS_BLTFOURCC` (0x100) / `DDCAPS_OVERLAYFOURCC` (0x2000).
     Each probe creates a 100x100 video-memory surface of the format (OFFSCREENPLAIN 0x4000, overlay 0x4080). `+0x44` = the
     overlay-stretch caps bit (0x4000).

   **The Direct3D part** (the derived `CRenderDevice`):
   - `QueryInterface(IID_IDirect3D7)` -> `+0x50`.
   - `EnumDevices` with the callback `D3D_EnumDevicesCallback_Add` 0x4ED820. Each node is 0x10C bytes, with the D3DDEVICEDESC7 at +0x20.
   - The chosen node is **the node whose deviceGUID is `IID_IDirect3DHALDevice`** (0x745A50). A TnL HAL (0x745A10) is skipped. The
     list is walked to the end, so the **last** HAL entry wins. No HAL entry = E_FAIL, thrown as "Can't create HW IDirect3DDevice".
   - The device must render the mode's bit depth (`dwDeviceRenderBitDepth` & 0x400 / 0x200 / 0x100 for 16 / 24 / 32), else "Can't
     create HW IDirect3DDevice". The depth tested is the back buffer's (`+0x18 -> +0x1C`) when a primary exists, else the requested bpp.
   - `CreateDevice(GUID, back surface)` -> `+0x54`.
   - `+0x60 = 1`. A W-buffer choice from `dwRasterCaps & WBUFFER` is computed and then overwritten at once.
   - `EnumTextureFormats` 0x4E6EE0 (section 2.5) and `EnumZBufferFormats`.
   - `CreateZBuffer` 0x4E6C30: a DDPF_ZBUFFER format with the back buffer's bit depth, else the requested zDepth;
     DDSCAPS_ZBUFFER | VIDEOMEMORY; attached to the render target.
   - `SetRenderTarget`. The viewport = the device rect with z 0..1. Four global texture-stage state blocks are recorded (2.4).
   - The 8 stage-texture cache slots `+0x12C` are zeroed. `+0x150` (the constant diffuse of `DrawMeshBatch` flag 4) = 0xFF000000.
   - A failed `SetViewport` or state-block begin / end only calls `FatalErrorHr`. It throws only when FatalError returns 0.

   **Failures.** Every failure throws a `GameException`. `InitRenderer` catches it, calls `FatalError` and swallows it
   ([notes/renderer-init.md](notes/renderer-init.md)). The device pointer `g_0x7AF080` then stays null. The game crashes at 0x456D8D
   when `addon.dll` silences `FatalError`.
4. **The stacks and the pipeline.**
   - The stacks of `g_0x7AF068` are filled (2.3). Every stack is filled by pushes, so the depths after init are 3 (stacks 0, 1: V, W,
     P), 2 (stacks 2, 5: W, P) and 1 (6 P, 7 W, 8 V).
   - The start-up projection uses the near / far / fov of the camera `g_0x79B2A8` with a **fixed 4:3 aspect** (1.3333334).
     `SetupCamera` later uses the rect's w / h.
   - The pipeline gets `SetProjection` (vt[4]), `SetWindowSize(w, h)` (vt[1], the device rect's width / height as floats) and
     `SetFog(FogDensity 0x79BED4, FarClipDistance 0x79BE54)` (vt[5]).
5. **The render states** (2.4), in this order: ZENABLE = device `+0x60` (1), ZWRITEENABLE 1, FILLMODE 3, SHADEMODE 2;
   `IDirect3DDevice7::GetCaps` ("Can't get device description" on failure) and `IDirectDraw7::GetCaps` (for the mip bit); the
   per-stage filters; then the blend / test / cull / fog block of 2.4.
6. **The frame stats** are reset: `+0x34` frame ms 0, min 0x80000000, max / total / frames / average 0; `+0x38` last time =
   `timeGetTime()`; flag 2 of `+4`.
7. **The default sun**: a `CLight` of kind 0x2E, direction (5, 5, -8), white, range 1e6.
   - The light manager's slot 23 `(0x2E, -1)` makes it. Then `CLight::InitDirectional(colour (1, 1, 1), dir (5, 5, -8))`, radius 1e6,
     radius^2 1e12, attenuation 1e-12.
   - It is stored in `+0x1C` directly, not through `SetSunLight` 0x500800. So pipeline vt[2] is not called here.
8. `SetFogColor(0xFF323232)`. `SetFogColor` is the renderer's slot 7.
9. `new CStateBlockSet` (0x118) 0x4FCA60 compiles the 9 default effects (2.4).
   - Its ctor gets `(D3D device, DrawingTarget != 0)`. The default `DrawingTarget` 0 gives 0: multi-texture passes. A secondary
     adapter gives 1: one texture per pass (2.4).
   - The set replaces `+0x24` (refcounted).

`SetupCamera` 0x5015A0 (slot 25) repeats the stack set-up for a rect and a fov. It is called from `CWorldClient::Render` and the UI
3D widgets. P = perspective(the fov of `g_0x79B2A8` or the given one, the rect aspect, near, far), V = viewport(rect), W = the y flip of `Mat4_FlipY` (2.3).

### 2.2 The pipeline interface (3DfpFPU.dll `GetTLPipeline()`, CD3DLibrary +0xC) [V]

The slot numbers are vtable indexes.

| slot | called from | what it does |
|---|---|---|
| 1 | InitRenderer, SetupCamera | `SetWindowSize(w, h)` |
| 2 | SetSunLight 0x500800 | `SetDirectionalLight(CLight*)` (0 to clear) |
| 3 | SetAmbientColor 0x500740 | `SetAmbient(r, g, b)` floats |
| 4 | InitRenderer, SetupCamera | `SetProjection(matrix)`: the **transpose** of P (the top of stack 6), that is P in column-major order. In InitRenderer it is a plain swap of 6 pairs; nothing is taken from the viewport [V] |
| 5 | InitRenderer | `SetFog(start, end)` [V, 2.2a]: stores start, end and `255 / (end - start)` for slot 35 |
| 7 | BuildFigureMesh, LoadFig8 | `ComputeBounds(BoundsRecord*, VertexSoABlock*, blocks)`: sphere + box of a blended mesh |
| 9 | DrawMeshBatch (flag 2), TransformForDraw | `TransformClipCodes(stack-2 top, SoA, outXYZW (g_0x7AEE10), outCodes (g_0x7AEE30), blocks)`. Returns 2 = all outside one plane, 1 = some outside (clip space kept), 0 = all inside: **the vertices are then already projected to the screen** [V, 2.2a] |
| 14 | DrawMeshBatch, TransformForDraw | `Transform(stack-1 top, SoA, outXYZW, blocks)`: projective transform with the divide, no clip codes. It **always returns 0** [V, 2.2a] |
| 24 | DrawParticleQuads | `PointsToQuads`: each {x y z size} point -> 4 screen corners, square in pixels, with clip codes [V, 2.2a] |
| 29 | MorphAndProjectVertices 0x5A0CD0 | project to the light plane (shadow caster): affine, rows 0 / 1, float2 + bounding rect [V] |
| 30 | DrawProjected64 0x5A9310 | transform by a given matrix into 2D: affine, column-major, rounded to int2 [V] |
| 32 | CWeather::DrawRain / DrawSnow 0x4E4240 / 0x4E4C80 | the clip-to-screen step over the finished drop `VertexTL`s (clip-space xyzw from vt[9]) [V, 2.2a]. The snow flake offsets are added in clip space before it |
| 34 | DrawMeshBatch / Blended, DrawTrianglesTransformed (clipped) | the same clip-to-screen step on the clipped vertices, two at a time; `w == 0` -> `rhw = 1e6` [V] |
| 35 | DrawMeshBatch / Blended, DrawIndexedTriangles 0x502A20, when device +0x158 is set | the per-vertex **fog** over the finished VertexTL batch [V, 2.2a]. `CWorldClient::Render` 0x569E40 clears `+0x158` only around the sky and the floating hit numbers (the two things drawn without fog), then sets it back to 1 |
| 37 | DrawMeshBatch (clipped) | `ClipTriangles(vertices, codes, indices, outIndices, &vertCount, &indexCount)`: Sutherland-Hodgman per triangle [V, 2.2a] |
| 40 | RenderLit 0x5A7A70 | `LightVertices(SoA vertices, blocks, outColours, +0xBC, +0xC0, CLight** lights, count, ambient rgb)`: the light kernel `min(1, emissive + max(ambient, N.(-D) sun, point lights))`. um-engine `fp_light.cpp` replaces it |

### 2.2a Inside 3DfpFPU.dll [V]

The DLL has md5 a4da0fa6a7ad140ebad827a2e065ff1a. It is loaded from the game folder. The Russian and the western installs carry
the same file.

- It exports only `GetTLPipeline` 0x1000F200, which returns the static object 0x100204C0.
- The vtable 0x1001F220 has **45 slots**. The game calls 15 of them (the table above).
- Names and one-line algorithms: [data/3dfpfpu-functions.tsv](data/3dfpfpu-functions.tsv). The source is the Ghidra decompiles of
  the DLL (not published).

The object:

| offset | content |
|---|---|
| `+4` | the sun light (refcounted) |
| `+0x1C..+0x28` | the ambient rgb (the lighting floor) |
| `+0x2C / +0x30` | half the window height / width |
| `+0x34 / +0x38` | fog start / end |
| `+0x3C` | `255 / (end - start)` |
| `+0x40..+0x7C` | the projection (as passed by slot 4) |

- **Clip codes** (slots 9 and 24): `1 x < -w`, `2 x > w`, `4 y < -w`, `8 y > w`, `0x10 z < 0`, `0x20 z > w` (the D3D clip volume).
  - Slot 9 ANDs and ORs the codes of all vertices.
  - AND != 0 -> 2 (nothing visible).
  - OR != 0 -> 1 (the clip-space xyzw are left for the clipper).
  - Else slot 9 does the clip-to-screen step itself and returns 0, so `DrawMeshBatch` can draw its output directly.
- **Clip to screen** (slots 31 / 32 / 33 / 34, and inside 9 / 24): `rhw = 1 / w`, `x = (x * rhw + 1) * halfW`,
  `y = (1 - y * rhw) * halfH`, `z *= rhw`, `w := rhw`.
  - In the "safe" pair 33 / 34, `w == 0` gives `rhw` = 1e6.
  - Slots 31 / 33 work on 16-byte xyzw records, 32 / 34 on 32-byte VertexTLs.
- **Clipper** (slot 37 calls slot 36 per triangle):
  - All three codes share a bit -> the triangle is dropped. No code set -> it is kept.
  - Else Sutherland-Hodgman against each crossed plane, in the order near, far, left, right, bottom, top (codes 0x10, 0x20, 1, 2,
    4, 8; six helpers 0x10001050..0x10001A40). The result is a polygon at `+8` (count `+0x18`).
  - A cut edge gets a new vertex from slot 38 (xyzw and uv linear, diffuse / specular per byte, rounded). It is appended at the
    vertex count.
  - The polygon goes back as a fan `(0, i-1, i)`.
- **Fog** (slot 35, after the screen step):
  - The eye depth is rebuilt from the screen z: `d = P[14] / (z * P[11] - P[10])`.
  - When `d >= start`: `f = min(255, (d - start) * 255 / (end - start))`, and the specular alpha byte becomes
    `min(old, round(255 - f))`. 255 means no fog: this is D3D's vertex fog factor.
- **Particles** (slot 24): each point `{x, y, z, size}` gives 4 VertexTLs.
  - The corners are the projected centre +- `s` with `s = size * rhw * halfW` on both axes (square in pixels whatever the aspect).
  - Corner order: top-left, top-right, bottom-right, bottom-left. z / rhw are shared.
  - Colours and uv are left to the caller. Clip codes are given per corner.
- **Lighting**: six kernels, {sun only, sun + point lights} x {diffuse, specular, both}.
  - Slot 43: sun, diffuse.
  - Slot 44: sun, specular. `R = 2 (N.L) N - L`, `s = R . normalize(eye - p)`; above a threshold, `(1 - power (1 - s))` times the
    light's specular colour `+0x124..+0x12C`.
  - Slot 42: sun, both.
  - Slot 40: sun + points, diffuse. This is the one the game uses (um-engine's `fp_light.cpp`).
  - Slots 41 / 39: with points, specular / both. [I: 41 / 39 / 42 from their arguments and fields.]
  - **The game calls only slot 40, which never reads the specular colour.** The specular term that `CLight::PrecomputeMaterialTerms`
    writes (`+0x124`, from the material's specular `+0x40`) is never used. The game has no per-vertex specular highlight [V].
- **The other unused slots** are variants of the called ones for other output layouts [I: classified by their arguments, the fields
  they read and a byte comparison]. Every input is the 0x40-byte block of 4 vertices.
  - 8 / 10 / 11 / 12 / 21 / 23 = slot 9's algorithm. 11 and 23 differ from slot 9 in 24 / 36 of 2254 bytes. 12 also copies a colour
    dword to `+0x14`.
  - 15 / 16 / 17 / 20 / 22 = slot 14's algorithm. 16 differs in 16 of 1574 bytes.
  - 13 / 18 / 19 / 27 / 28 = clip space + codes, without the screen step.
  - 25 / 26 = plain matrix transforms.
  - 6 = bounds over 16-byte records.

### 2.2b Inside 2DintMMX.dll [V unless marked]

The 2D helper has md5 501aa7a4b57887915f6e34e7ef753c8b; both installs carry the same file.

- It exports only `GetGraphicsProcessor` 0x100036E0: a static object 0x10012FA0 with a **13-slot** vtable 0x10012140.
- Names: [data/2dintmmx-functions.tsv](data/2dintmmx-functions.tsv). The source is the Ghidra decompiles of the DLL (not published).
- The game holds it twice: `CD3DLibrary +0x10` / `g_0x7AF06C` (textures, shadows) and `CDXDirectDraw +0x4C` (pictures).

| slot | what it does |
|---|---|
| 1 | `SetPixelFormat(mode, a, r, g, b masks)`: mode 0 = the 16-bit opaque format, 1 = 555, 2 = 1555 (masks and shifts). Each mode also sets a "standard masks" fast-path flag and clears it on the next line. So slot 2 always takes its generic path (only a speed loss) |
| 2 | `ConvertRow32To16(dst, src, mode, count)`: ARGB -> 565 / 555 / 1555 by those masks; mode 3 = 4444 |
| 3 / 4 | palette blend per channel: `dst = ((dst * w2 + palette[i] * w1) mod 65536) >> 8` (triples {w1, w2, index}, 4 pixels per loop). The 16-bit sum wraps and nothing saturates, so it is exact when w1 + w2 <= 256. Slot 4 = the same with three byte planes, 0x4000 pixels (128 x 128) [V, read in the MMX code] |
| 5 | alpha "over": `dst = sat(src + (dst * (255 - src alpha) >> 8))` (premultiplied), 4 pixels per loop [V]. Flag 0: **pixel 0 of each group of 4 uses the alpha of pixel 1** (byte +7 instead of +3: a one-pixel alpha smear, bugs.md 25). Flag 1 (`ComposeLayers` isPNT3): each pixel uses its own alpha. A group whose first source pixel has alpha 0 and a non-zero dword is then a skip record (dst += that many bytes, src += 4): the transparent runs of PNT3 [V, read in the MMX code] |
| 6 | premultiply `rgb *= a / 256` |
| 7 | 2 x 2 box downsample (the mip chain of composed textures) |
| 8 / 9 | triangle fill into a 16-bit target, flat / textured (the unit shadow bitmap; 9 is dead: docs/shadows.md) |
| 10 | **DXT1 decoder**: 4 x 4 blocks, two 565 colours, 4-colour (thirds by `* 0x5555`) or 3-colour + transparent mode |
| 11 / 12 | 3-tap box blur, vertical / horizontal (`* 0x5556 >> 16` = / 3; shadow quality 2) |

All the pixel loops are MMX (2 or 4 pixels per step). The decompiles show them as byte shuffles. So the per-channel formulas of
slots 3 to 5 are read from the arithmetic pattern, not from a clean listing.

### 2.3 The matrix stacks (CD3DLibrary +0x14 + 8n: {buffer of 16 x 0x40, depth}) [V]

| n | offset | after InitRenderer / SetupCamera | pushed by |
|---|---|---|---|
| 0 | +0x14 | V * W * P | (copy of 1; the guard-band code of um-engine rewrites 0 / 1) |
| 1 | +0x1C | V * W * P (screen space) | `CObject3DClientSpecific::Draw` 0x51B7E0: the object matrix, then the part matrix; `CI3DFigure::Draw`; unclipped `DrawMeshBatch` reads its top |
| 2 | +0x24 | W * P (clip space) | the same model matrices; `CullBox`, clipped transforms, `DrawTrianglesTransformed` read it |
| 3 | +0x2C | empty | the object matrix when the lighting is recomputed; `RenderLit` inverts its top to move the lights into figure space |
| 5 | +0x3C | W * P | (unused by this module) |
| 6 | +0x44 | P | |
| 7 | +0x4C | W = diag(1, -1, 1) (the y flip; with EIStarter's WideScreen patch diag((4/3) / aspect, -1, 1)) | |
| 8 | +0x54 | V (viewport) | |
| 9 | +0x5C | empty | the camera view (`CWorldClient::Render` 0x569E40) |
| 10 | +0x64 | empty | the shadow light projection (`RenderShadow`) |

`MatrixStack_Push(ctx, M, n)` 0x4D9B80 stores `top * M` (at depth 0: `M`). `MatrixStack_Pop` 0x51C110 decrements the depth. With
column vectors, the top of stack 1 for a part is `V * W * P * Mobject * Mpart`: the part matrix is applied first.

**W (stack 7) and the widescreen x scale [V].**

- W comes from `Mat4_FlipY` 0x4F1330 (was Mat4_Identity). It builds diag(1, -1, 1, 1): the y flip.
- `InitRenderer` builds P with the fixed aspect 4/3 (`push 0x3FAAAAAB`). `SetupCamera` builds it with the rectangle's w / h.
- The 0.75 seen in W at 1920 x 1080 [V live: in the rig, while UI figures draw] does not come from game.exe. EIStarter's loader
  `addon.dll` (v0.12.4.1, in the EIStarter OBT-1 folder; it also loads um.dll) applies a "WideScreen" patch set at start. Its patch
  #91 rewrites the last 19 bytes of `Mat4_FlipY` (0x4F135A), so that W[0] = (4/3) / (window w / h).
- With the 4:3 P this keeps square pixels and widens the horizontal view: 0.75 x 960 = 720 = 1.333 x 540.
- `addon.log` lists every patch it installs (about 360 sites: WideScreen, camera, draw radius, fixes, Lua hooks).
- Without EIStarter, W is the plain y flip.

### 2.4 Render states and effects [V]

`InitRenderer` sets these once. The module never changes them, except where the table says so.

| state | value | note |
|---|---|---|
| ZENABLE 7 / ZWRITEENABLE 14 | TRUE / TRUE | z-write off only in the shadow / decal / HUD passes (callers) |
| FILLMODE 8 / SHADEMODE 9 | SOLID / GOURAUD | `ToggleWireframe` 0x569970 flips it |
| ALPHABLENDENABLE 27 | TRUE | SRCBLEND 19 = ONE, DESTBLEND 20 = ZERO (opaque by default); `SetAlphaBlendModes` 0x501C60 and the materials change them |
| ALPHATESTENABLE 15 / ALPHAFUNC 25 / ALPHAREF 24 | TRUE / GREATEREQUAL / 200 | the leaf / grass cut-out: texels with alpha < 200 are discarded everywhere |
| CULLMODE 22 | CW (2) | |
| SPECULARENABLE 29 / DITHERENABLE 26 / TEXTUREPERSPECTIVE 4 / ANTIALIAS 2 | AppSettings `Specular` +0x64 / `Dithering` +0x60 / `PerspectiveCorrection` +0x78 / `Antialiasing` +0x68 ? 2 : 0 | |
| FOGENABLE 28 / FOGVERTEXMODE 140 / FOGCOLOR 34 | TRUE / LINEAR / 0 | the fog factor is in the vertex (specular alpha / rhw from the pipeline); `SetFogColor` 0x501AB0 |
| EXTENTS 138, CLIPPING 136, LIGHTING 137, AMBIENT 139 | 0 | the fixed pipeline neither lights nor clips: the CPU does |
| per stage MAGFILTER 16 / MINFILTER 17 | 1 point or 2 linear by `Filtering` +0x74 (0 point, 1 / 2 linear) | MIPFILTER 18 = **2 = D3DTFP_POINT** (the nearest mip level, no trilinear) when `Mipmapping` +0x70 is set, else 1 = NONE. So the option "Trilinear" (2) draws exactly like "Bilinear" (1): a game bug. um-engine 0.15.0 `Renderer::Trilinear` fixes it (texture_filter.cpp: the tail of the trilinear branch at 0x501220 jumps to a copy of the shared block with D3DTFP_LINEAR) [V live: in the launcher rig static textures change, point / bilinear stay the same]. Mipmapping is cleared when the DirectDraw caps lack DDSCAPS_MIPMAP (0x400000). The stages are 0 .. `wMaxSimultaneousTextures` - 1. A `Filtering` value other than 0..2 leaves MIN / MAG at the D3D default [V: bytes 0x5011D4..0x5012D0] |

**The global texture-stage state blocks.** The `CRenderDevice` ctor records four of them (handles `g_0x7AEDDC`, `D8`, `D4`, `D0`)
[V] 0x4E5E50:

- COLOROP MODULATE with COLORARG1 TEXTURE, and COLORARG2 CURRENT / DIFFUSE / DIFFUSE / DIFFUSE;
- ALPHAOP SELECTARG1 (texture alpha) / MODULATE / SELECTARG1 / SELECTARG1 of DIFFUSE.

**The 9 default effects.** `CStateBlockSet` (0x118) builds them (`BuildDefaultEffect` 0x4FCE90 -> `RegisterEffect` 0x4FD2A0) as D3D
state blocks. The source is a list of `EffectPassRecord`s (0x28 bytes: stage op / args, blend enable, src / dest).

| effect | what it is |
|---|---|
| 0 and 8 | plain |
| 1 | second pass MODULATE texture x current, with blend DESTCOLOR / ZERO (a multiply pass) |
| 2 | MODULATE with arg 0x22 (texture alpha replicate), ZERO / SRCALPHA |
| 3 | ADD, ONE / ONE (additive) |
| 4 | BLENDTEXTUREALPHA, SRCALPHA / INVSRCALPHA |
| 5 | three passes: ONE / ZERO; ADD ONE / ONE; MODULATE2X DESTCOLOR / SRCCOLOR |
| 6 / 7 | BUMPENVMAP 0x16 / BUMPENVMAPLUMINANCE 0x17, then ADD |

**`RegisterEffect(records, id, onePerPass)`** 0x4FD2A0 [V, loop bytes checked]:

1. The first pass takes min(record count, the device's `wMaxSimultaneousTextures` (caps `+0xBA`)) records. With `onePerPass` it takes
   at most 1. The ctor's flag is `DrawingTarget != 0`.
2. Inside one state block, each enabled record (byte `+0`) sets on stage i: COLOROP `+4`, COLORARG1 `+8`, COLORARG2 `+0xC`,
   ALPHAOP `+0x10`, ALPHAARG1 `+0x14`, ALPHAARG2 `+0x18`. The stage after the last gets COLOROP and ALPHAOP DISABLE.
3. A record whose COLOROP or ALPHAOP value has no common bit with the caps' `dwTextureOpCaps` (`+0xB4`) ends the first pass at that
   stage. (The op **value** is ANDed with the caps mask, not `1 << (op - 1)`.) That record and the rest become extra passes.
4. Each extra pass is its own state block. It holds only SRCBLEND `+0x20` / DESTBLEND `+0x24`, and only when its blend byte `+0x1C`
   is set. It has no stage ops and no ALPHABLENDENABLE: `DrawIndexedWithMaterial` forces blending on and binds the pass's texture to
   stage 0, so stage 0 keeps the ops of the first pass.
5. A failed Begin / EndStateBlock calls `FatalErrorHr` ("Can't begin / end state block") and returns.

The effect object (0x1C bytes, vt 0x73D880):

| offset | content |
|---|---|
| `+4` | refcount |
| `+8..+0x10` | the vector of state-block handles (pass 0 first) |
| `+0x14` | the number of stages in the first pass |
| `+0x18` | id |

Ids < 9 also go to `defaultHandles +0x10C[id]`. When the slot is taken: "Can't register default effect %d Already exist". The hash
`+0xF8` keeps {a copy of the records, the effect} under the id. `GetEffectRecords` 0x4FDBC0 and `GetDefaultEffectRecords` 0x4FDD80
(`CStateBlockSet` slot 6) copy the records out of this registry: they are getters [V].

**`DrawIndexedWithMaterial`** 0x4EB550 applies a material's effect record `{handles per pass, stages per pass}` [V].

- The current material is `device +0x14C` (`SetMaterial` 0x4EB170). Without one, the call is a plain locked `DrawIndexedPrimitive`.
- The material fields: +8 byte blend enable, +0xC SRCBLEND, +0x10 DESTBLEND, +0x14 the effect (pass handles vector +8..+0xC, stages
  per pass +0x14), +0x18 the `TextureStageRecord`s. A `TextureStageRecord` is 0x14 bytes: +0 TEXCOORDINDEX, +4 texture name, +0x10
  CTexture* (looked up by name on first use, then cached).
- **One pass**:
  - Blend byte set -> ALPHABLENDENABLE 1 + the material's SRCBLEND / DESTBLEND. Blend byte 0 -> ALPHABLENDENABLE 0. These states are
    **not restored**: the next draw inherits them.
  - `ApplyStateBlock(handle 0)`.
  - Per stage: TEXCOORDINDEX, and the texture bound through `SetTextureStage` (an empty name unbinds the stage). When the
    TEXCOORDINDEX value is > 0xFFFF (a D3DTSS_TCI_* generation mode), TEXTURETRANSFORMFLAGS = COUNT2 is also set.
  - One `DrawIndexedPrimitive`.
- **Two or more passes**:
  - The three blend states are saved, then forced to ALPHABLENDENABLE 1 + the material's blend.
  - Pass 0 = handle 0 + the first `stagesPerPass` records.
  - Every further pass k = handle k + **one** record (index stagesPerPass + k - 1), bound to stage 0 only.
  - One `DrawIndexedPrimitive` per pass. The three states are restored at the end.
- Stats per draw: `+0x16C` += vertex count, `+0x170` += indexCount / 3, `+0x174` += 1.
- With pre-transformed vertices D3D7 does no texture-coordinate generation. So a TCI mode in a record would not work here [V: every
  draw is FVF 0x1C4 = XYZRHW, and texture-coordinate generation is part of the D3D7 vertex pipeline].

The only material this module sets is the object's `textureBlend` (+0xDC, the wounds overlay). The materials proper (`CMaterial`,
kinds 17..25) belong to the materials page.

### 2.5 Surfaces and formats [V]

**Texture formats.** `EnumTextureFormats` 0x4E6EE0 lists the device's texture formats and keys them in the hash `+0xBC`:

- `0x5650` R5G6B5, `0x5550` X1R5G5B5, `0x5551` A1R5G5B5, `0x4444` A4R4G4B4, `0x8888` A8R8G8B8, and the DXTn fourccs.
- `+0xD0` = the best id.
- `FindTextureFormat` 0x4E7C40 serves the texture manager.

The z-buffer format comes from the enumerated list (`FindZBufferFormat` 0x4E6BC0). `CDXDirectDrawSurface` (0x20 bytes: +0x10
IDirectDrawSurface7, +0x14.. pixel format) wraps every created surface.

**`CDDSurface::LoadPicture`** 0x4F0060 (picture, inVideoMemory) [V]:

- Only `CDXDirectDrawSurface::CreateFromPicture` 0x4EFC60 reaches it. Its users are the software-cursor frames
  (`CSoftCursorFrame::CreateFromMmp`) and the 2D UI blit surfaces (`CUIBlitSurface`), not the 3D textures.
- The picture must be 8888 (picture +0x10 == 0x8888, +4 width, +8 height, pixels at +0x4C + dword +0x48). Otherwise: FatalError.
- It creates an offscreen plain surface of the picture size in the **primary's** format, in system memory (video memory when the
  flag is set). It locks it (WAIT | WRITEONLY | NOSYSLOCK).
- It converts by the surface depth:
  - 32 bit = a row copy;
  - 16 bit = the `2DintMMX.dll` blitter: `CDXDirectDraw +0x4C` vt[1] set-up with mode 0 R5G6B5 / 1 X1R5G5B5 / 2 A1R5G5B5 / -1 other
    masks, then vt[2] per row;
  - 24 bit = FatalError "Can't load picture to 24bit surface" and a black fill.
- `PixelFormat_PackRGBA` 0x4EDC00 is not used here.
- Its "surface exists" branch compares the picture width with both the stored width and the stored height, so a non-square reload
  would fail. This branch is unreachable: `CreateFromPicture` always starts from an empty surface.

`SetGamma` 0x504A60 drives `IDirectDrawGammaControl` for the Brightness setting. `RestoreSurfaces` 0x504780 handles the lost device.

### 2.6 The frame [V]

A frame is `BeginFrame` ... `CWorldClient::Render` ... `EndFrame`:

- `BeginFrame` 0x503F40: the timing goes into `+0x34..+0x50`; `Clear` 0x501A40 = TARGET | ZBUFFER (| STENCIL) with `+0x14`;
  `BeginScene`; the stats `device +0x16C..+0x178` are reset.
- `EndFrame` 0x5040A0: `EndScene` and the debug "num verts / num trias" text.
- The `Flip` / `Blt` to the primary is in `App_RenderFrame` 0x458010, not in this module.

Every draw passes through one of these entries:

| draw entry | callers | path |
|---|---|---|
| `CRenderDevice::DrawMeshBatch` 0x4E9010 | `CFigureClientSpecific::Render / RenderLit`, `CRenderScene::DrawMesh / DrawMesh2` | section 3.5 |
| `DrawMeshBatchBlended` 0x4E9A50 | `RenderLit` with blend textures, `DrawMeshBlended / 2` | DrawMeshBatch + `DrawIndexedTwoPassBlend` 0x4EB370 (pass 2 = texture B with SRCALPHA / INVSRCALPHA) |
| `DrawTrianglesTransformed` 0x4EA4A0 | `RenderShadow` (receiver mesh), `CPrintDecal::Render`, `DrawArrow3D` | Arguments: positions as `VertexSoABlock`s, uvs (8 B per vertex), blockCount, indices, indexCount, diffuse, specular, bounds or 0, zScale. `CD3DLibrary::TransformForDraw` 0x4F2650 runs `CullBox` on the bounds (no bounds = "partly", so the clip path always runs): inside -> vt[14] on stack 1, partly -> vt[9] on stack 2 with outcodes. Then 4 x blocks `VertexTL`s get the two constant colours. The clipped path = vt[37] + vt[34], as in `DrawMeshBatch`. z *= zScale when it is not 1 (0.9999 for the shadow receiver). Then `DrawIndexedWithMaterial`. Returns 0 = drawn, 2 = culled [V] |
| `I3DFigureImpl::DrawIndexedTriangles` 0x501BB0 (slot 12) | terrain, water, particles (`DrawParticleQuads` 0x502CA0), polylines (`DrawTexturedPolyline` 0x501D90), UI quads (`DrawRect2D` 0x5041F0, `DrawSprite` 0x504860) | the caller built the `VertexTL`s itself |

All of them end in `IDirect3DDevice7::DrawIndexedPrimitive(TRIANGLELIST, 0x1C4, ...)` under the `g_0x7AEE78` lock. They count
`+0x16C` vertices, `+0x170` triangles, `+0x174` calls and `+0x178` texture changes. Textures are bound per stage through
`SetTextureStage` 0x4EB300 (cache `+0x12C[8]`; `SetTexture` is called only on a change). `SetAlphaBlendModes` 0x501C60 is the only
blend switch the effect passes use.

The renderer builds three primitives itself [V]:

**`DrawTexturedPolyline`** 0x501D90 (slot 16; points {Vec3*, n}, width, mode, uLength, v0, vSize): a screen-space ribbon.

- Mode 0: pipeline vt[13] transforms the points with stack 1's top (no clipping). Any other mode: vt[8] with outcodes into
  `g_0x7AF040` (result 2 = nothing drawn), then vt[34] finishes them.
- Each point becomes a `VertexTL` {x, y, z, rhw, diffuse 0xFFFFFFFF, specular 0xFF000000}. The first and the last point have the
  diffuse 0x00FFFFFF (alpha 0), so the ribbon fades at both ends.
- Per segment, two vertices are emitted at each end. They are displaced by `+-(width * rhw * 15 / |d|) * (d.y, -d.x)`, where d is the
  screen-space direction. (The call Ghidra names `pow` 0x6FD026 is `_hypot`, see section 7.) So the half-width is `15 * width` pixels
  at rhw 1, and it shrinks with distance.
- The pairs are shared: the start pair of a segment is emitted only when the previous segment was not emitted. The end pair uses the
  direction to the next point (`Keys20_GetDirection` mode 2), or at the last point the direction from the previous one (mode 1).
- uv: u starts at 0 and grows by `uLength / (n - 1)` per point (`uLength` 0 = a constant u of 0.875). v = v0 on one side and
  v0 + vSize on the other.
- Two triangles per segment. In the clipped mode a segment is drawn when at least one end has outcode 0.
- It is drawn by `CRenderDevice::DrawIndexedTriangles` with SRCBLEND SRCALPHA / DESTBLEND ONE (**additive**). The previous blend
  states are restored.

**`DrawParticleQuads`** 0x502CA0 (slot 17; additive flag, points {0x10-byte xyz + size, n}, records {colour, uv rect*}):

- Batches of at most 511 points.
- Pipeline vt[24], with the **transpose** of stack 2's top, builds four corners per point, with outcodes. The half size is
  size * rhw * half the viewport width: divided by w, so square in pixels [V, 3DfpFPU slot 24].
- Each corner: diffuse = the record's colour, specular 0xFF000000, uv = the corners of the rect `{u0, v0, u1, v1}` (u0 v0, u1 v0,
  u1 v1, u0 v1).
- Quads whose first corner has a negative z are dropped. The rest are **sorted by that z**, using the float bits as integers, in
  **descending** order: far quads first, back to front [V]. Both sort paths give the same order:
  - up to 128 quads: a strided bottom-up merge sort (`MergeSortPass` 0x5037D0). The width is the largest power of two below n,
    halved each pass. It keeps the left item while `left >= right` (0x503864 `cmp / jge`);
  - above 128 quads: a 4-pass byte radix sort (`RadixSortPass` 0x503710). Each item is pushed at the head of its byte's bucket list.
    The buckets are read 0..255 or 255..0 by the pass flag. The passes (shift, flag) are (0, 1), (8, 0), (16, 1), (24, 0). The head
    insertion reverses the ties in every pass, so the four passes together are a stable descending sort.
- vt[24] result 0 = indices (0 2 1, 0 3 2) per quad. Result 1 = every triangle is clipped in 2D against the render surface size by
  the game's `ClipTriangle`. Result 2 = the batch is skipped.
- vt[35] when `device +0x158` is set; then `CRenderDevice::DrawIndexedPrimitive` 0x503680.
- With the additive flag: SRCBLEND SRCALPHA / DESTBLEND ONE around the batches, restored at the end.

**`DrawArrow3D`** 0x503A40 (slot 18; pos, size, dir, right): the **selection marker** of `SelectionType` 1
(`world-client-players.md` section 8: size 0.5 at the "hp" part). It is not a debug draw.

- With s = size / 3: six vertices 0.3 above `pos`. They form a flat arrow: the shaft is `+-3 s` along dir and `2 s` along right; the
  head points are at `5 s`, `1.4 s`, `4 s` along -right.
- 6 triangles: 18 indices 0 4 3, 0 1 4, 1 5 4, 1 2 5, 2 3 5, 2 0 3. This is a triangle list, not lines.
- 2 SoA blocks, uv 0.
- Drawn by `DrawTrianglesTransformed` with diffuse 0x8000FF00 (half-transparent green), specular 0xFF000000, no bounds (so always the
  clip path), zScale 1.

## 3. The figure pipeline

### 3.1 Objects and parts (`CObject3D`, 0x170) [V]

A map object owns:

| field | content |
|---|---|
| `+0xD0` | an array of **parts** (`CFigure*`) |
| `+0x98` | an optional **animation system** |
| `+0xA4` | the **model name** |
| `+0xC4` | the **complection** (s, d, h) |
| `+0xF0` | a **render scene** (the blended meshes) |
| `+0x94` | a **render specific** (`CObject3DClientSpecific` on the client) |

**`LoadModel`** 0x516DA0 (name, optional part names):

1. `SetMorphParams` and `BindSkeleton` on the animation system (the `.mod` link table -> nodes, `CFigureManager::LoadSkeleton`
   0x5AC880).
2. The scene for the complection (`FindOrCreateScene` through the figure manager's slot 4 / 3).
3. `LoadFigures` -> `CreatePart` 0x517240 per name. Each part is a `CFigure` of kind 0x41 ('A'; 0x42 with object flag 0x1000). Its
   `+0x158 / +0x15C` (material kind, texture number) and its bounds record `+0x188` are copied from the scene entry of that name.
   Then `SetOwner`, `BindPart` (the animation node of the same name takes the part) and the specific's `AttachPart` (texture set and
   material slot).
4. Units and buildings then do `SetAnimation(0) + Update` (the rest pose).
5. `ComputeBoundsFromParts` 0x518310 fills the object box `+0x124..+0x14C` that `ClassifyCellObjects` culls with.

Static objects are **activated lazily**: `CMapObject::Activate` 0x517500 creates the pending parts (`+0xE0`) on the first `Draw`.

**`BuildFromAnimation`** 0x5179E0 is the server / loader path without meshes.

- The part records `+0x160` (`BoundsRecord`, 0x38 bytes each) are filled from the `.fig` bounds (`LoadPartBounds` 0x5AC010) and the
  node positions.
- The name prefixes set flags: `BASE` (0x400: walkable, the bridge quads), `CROWN` (0x90), `EMPTY` (0x890).
- The skeleton is released again.

**`SetMorphParams`** 0x517700 (new s, d, h):

- It takes a new scene from the cache, or a fresh blend. An unshared scene is re-blended in place (3.2).
- Every part's bounds are copied again.
- The rest offsets of the animation nodes are rebuilt (`SetNodeRestOffset` 0x5ACB80).
- The object box is recomputed.
- `ReadNetState` section 1 and `ApplyBuffKinds` reach it.

### 3.2 The render manager and the scene cache [V]

`CRenderManager` (0x38 bytes, vt 0x73D808) is the world's figure loader behind `CFigureManager`.

- It is built with "figures.res" and "menus.res" opened as `CMappedResource2` archives in `+0xC`. More archives come through
  `OpenResourceFile` 0x4F6D30.

**The menu rects.** `CFigureManager::Init` 0x5AA510 opens "menus.res" through slot 16. Then `Menus_LoadRects` 0x5ACE80 reads
`menus.reg` from it [V]. The decompile hides all of this behind "unreachable" blocks.

- There are 11 int[4] rects. Each one gives FatalError "Can't get rect for MM / EM <name>" unless it has exactly 4 values.
- They are stored with `SetRect` into `g_0x7C8048` (0x10 bytes each): MainMenu NewGame, LoadGame, ExitGame, Options, Credits,
  Multiplayer, then EscMenu SaveGame, LoadGame, Options, ResumeGame, ExitMM. `g_0x7C80A8..0x7C80E8` are the escape menu's five
  buttons (`0x62AB20`).
- A missing file gives FatalError "Can't open file "menus.reg" with the main/esc menu rects".

**The render manager's functions:**

- `GetModel` 0x4FAB00 (name) -> a `FigureModel` (0x20 bytes: the `.mod`, `.bon`, `.anm` resources and a hash of opened clip
  archives), cached in `+0x10`. It returns 0 when there is no `.mod` (a plain `.fig` figure). `CFigureManager::GetModel` 0x5AA5F0 is
  the same cache on the manager side (`+0xBC`), used by the animation code.
- `FindOrCreateScene` 0x4F7150 (name, part names, s, d, h, forceNew) -> a `CRenderScene`.
  - The multimap `+0x28` (name -> scenes) is scanned for a scene whose `+0x30..+0x38` are within 1e-5 (squared) of (s, d, h).
    Missing parts are added to that scene.
  - Else `CreateScene` 0x4F7B10 builds one (parts from the `.mod` entries or from `<name><part>.fig`, `LoadFigFile` 0x4F7D20), or
    `CreateSceneFromLink` 0x4F77C0 does (part list from the `.mod`'s own entry or from `<name>.lnk`).
  - Scenes are refcounted by their objects. Nothing in this module evicts them; the world drops them with the zone.
- `BuildFigureMesh` 0x4F7F00 (FIG8) / `BuildFigureMeshOld` 0x4F87D0 (the 6-corner format) blend one part into the scene (3.3).

**Re-morph** [V]. `GetOrCreateFigure` 0x4F75E0 is the manager's slot 6. `CObject3D::SetMorphParams` 0x517700 calls it with the
object's current scene.

- When the scene's refcount `+4` is below 3, no other object shares the scene. The scene is then **re-blended in place**:
  1. `CRenderScene::SetMorphParams` 0x4F2F90 stores the new (s, d, h).
  2. The scene's slot 3 lists its part names, then `GetModel(name)`.
  3. `LoadFigFile2` 0x4F9E50 rewrites only the vertex blocks of each part (see below).
  4. The same scene is returned.
- Otherwise (a shared scene), slot 4 = `FindOrCreateScene(name, s, d, h, 0)` gives a cached or a new scene.
- So a buff on a unique unit re-blends its own mesh. A shared complection gets a separate scene.
- [V live] A hero under Enlarge kept its scene (refcount 2), while the scene's `+0x30` went from (0.35, 0.2, 0.9) to (0.75, 0.6,
  1.3) and back.
- Who holds the references [V]:
  - a new scene starts at 0 (`CRenderScene` ctor 0x4F2C00);
  - the cache multimap node keeps 1 (`CreateScene` 0x4F7B10 / `CreateSceneFromLink`: the node copy
    `NodeAlloc32_StringCtor_4FC6E0` 0x4FC6E0 adds 1; the temporaries add and drop theirs);
  - every `CObject3D` that uses the scene keeps 1 (`RcObj_Assign` in `LoadModel` / `SetMorphParams`, and the direct `+1` in
    `LoadModel`'s link path);
  - `SetMorphParams` passes its pointer without a temporary reference.
  - So "below 3" means: only the cache and the calling object.

**`LoadFigFile2`** 0x4F9E50 (scene, archive or 0, name, s, d, h) [V]:

- It is a live path. `CRenderManager::GetOrCreateFigure` 0x4F75E0 calls it (at 0x4F7721). It calls `ReblendFigureVertices` 0x4F9FD0
  and `ReblendFigureVerticesOld` 0x4FA670 (were `BuildFigureMeshB` / `BuildFigureMeshC`), at 0x4F9F90 / 0x4F9FB3.
- It opens `<prefix><name>.fig` from the given archive. When none is given, it searches every archive of `+archives`.
- A file that starts with the bytes `FIG` (`& 0xFFFFFF == 0x474946`) goes to `ReblendFigureVertices`: the FIG8 eight-corner
  trilinear blend of `BuildFigureMesh` 0x4F7F00 (3.3). Anything else goes to `ReblendFigureVerticesOld`: the six-corner blend of
  `BuildFigureMeshOld` 0x4F87D0.
- Both only **re-blend the vertex positions** of an existing part:
  - the header is skipped (`ReblendFigureVertices`: 0x168 bytes, no signature test; `ReblendFigureVerticesOld`: the count at 0xF8);
  - the blocks are blended as in 3.3 / the old format;
  - vt[7] `ComputeBounds` writes the entry's bounds;
  - `CRenderScene::ReplaceVertices` 0x4F3800 (was `GetEntryValue`) copies min(new, existing) blocks over the part's range.
  - Normals, uvs, components, indices, texture and material kind stay as they are.

**Complection quantisation** [V]. The registry option `AutomaticQuantization` (AppSettings `+0x84`, `g_0x79BCF4`) is **0 in the
running game** [V live]. The launcher's settings do not offer it. When it is non-zero, `MobFile_Load` 0x481660 does this:

1. It groups the descriptors of kind 1 (`CObjectDesc +0x48`) by model name (`+0x54`), except types 0x32..0x34 (`+0x50`).
2. It runs `PointSet_ClusterCentroids` 0x49BEA0 with 2 levels on their complections (`+0x60..+0x68`). The points are rounded to
   1/127 cells; each level is a median split along the longest axis; the centroids are count-weighted. This gives at most 4
   centroids.
3. It snaps every complection to its nearest centroid (`Vec3s_FindNearest`).

This caps the number of distinct `CRenderScene`s per model at 4 for the map's placed objects. With the option at 0, every distinct
complection gets its own scene.

**`CRenderScene`** (0xB0 bytes, vt 0x73D790) holds:

- six shared, 32-byte aligned arrays: `+0x3C` vertices in `VertexSoABlock`s, `+0x4C` normals, `+0x5C` uvs, `+0x6C` `FigComponent`s,
  `+0x7C` morph components, `+0x8C` indices;
- a map part name -> `SceneRange` (`+0x9C`: start / count into each array);
- a map part name -> `SceneEntry` (`+0x14`: texture number, material kind, `BoundsRecord`, last screen rect).

`AddMesh` 0x4F30F0 (name, vertices, vertBlocks, normals, normalBlocks, uvs, uvCount, components, compCount, morphComps, morphCount,
indices, indexCount) appends a part [V]:

- It returns 0 when the name already has a range.
- Else each of the six arrays grows (growth = max(4, min(0x400, size / 8)) elements, the usual aligned-vector rule).
- The part's data is copied **without rebasing**: vertex / normal blocks 0x40 B, uvs 8 B, components 6 B, morph components 4 B,
  indices 2 B.
- Then the range `{vertStart, vertBlocks, normStart, normBlocks, uvStart, uvCount, compStart, compCount, morphStart, morphCount,
  idxStart, idxCount}` is stored under the name.
- The indices and components stay part-local, because `DrawMesh` passes pointers at the range starts.

`RemoveMesh` 0x4F3530 erases a part and shifts the rest. `DrawMesh` 0x4F3C60 (slot 9) draws one part through `DrawMeshBatch` with the
scene's arrays (optionally adding morph deltas into `g_0x7AEED0`). It stores the screen rect in the entry.

### 3.3 Building a mesh from a `.fig` (`BuildFigureMesh` 0x4F7F00, `CFigure::LoadFig8` 0x5A5C70) [V]

**The header** (10 dwords): signature, vertBlocks, normalBlocks, uvCount, indexCount, componentCount, morphComponentCount, 0,
**materialKind** and **textureNumber**.

- materialKind is the word 17..25: header `+0x20` -> `SceneEntry +4` and `CFigure +0x158`.
- textureNumber: header `+0x24` -> `SceneEntry +0` and `CFigure +0x15C`.

**The bounds** (3 x 96 + 32 bytes) are skipped by the mesh builder. `ReadBoundsHeader` 0x5A18E0 / `LoadPartBounds` read them instead,
with the same trilinear blend into a `BoundsRecord` (centre, radius, min, max).

**The vertex blocks.** Each block is 0x180 bytes = 3 axes x 8 corners x 4 points. It is blended like this:

```
a = lerp(c0, c1, s); b = lerp(c2, c3, s); lo = lerp(a, b, d)      // height 0
a = lerp(c4, c5, s); b = lerp(c6, c7, s); hi = lerp(a, b, d)      // height 1
v = lerp(lo, hi, h)                                                // per axis, 4 points at once
```

The result goes into `VertexSoABlock {4 x, 4 y, 4 z, 4 w = 1}`. The pipeline's `ComputeBounds` (vt[7]) fills the entry's record
from the blended vertices.

**The rest of the file** is copied as it is [V]. The file order after the vertex blocks is:

1. normals (0x40 B per block: 4 floats per point, one value per vertex, no morph);
2. uvs (8 B);
3. **indices** (2 B);
4. components (6 B): `{vertexIdx, normalIdx, uvIdx}`. The game reads [0] as the position index and [1] as the colour index (= the
   normal index). Both are equal in every sampled vanilla file;
5. the morph-component trailer (4 B).

`BuildFigureMesh` passes them to `AddMesh` in that order, and the cursor ends at the file end.

A file whose signature is not `FIG8` takes the one-corner branch of the same function: the header + 0x28 bytes of raw centre / min /
max / radius, then 0x30-byte blocks {4 x, 4 y, 4 z} copied with w = 1, without a blend. No vanilla file uses it (`figure-format.md`).

**A figure's own arrays.** A figure has the arrays `+0x1C0` vertices, `+0x1D0` normals, `+0x1E0` components, `+0x1F0` morph
components, `+0x200` indices and `+0x210` uvs. `BindRawBuffers` 0x5A6D40 points the draw pointers `+0x9C..+0xC8` at them and sizes
the colour arrays `+0x138 / +0x148` to 4 x normal blocks.

**`LoadFig8`** 0x5A5C70 (slot 20) [V]:

- It **copies only the blended vertices and the normals into the own arrays** (`+0x1C0` / `+0x1D0`).
- The uv, index, component and morph-component draw pointers `+0xAC / +0xC4 / +0xB4 / +0xBC` point **into the loaded file data**. So
  that data must stay mapped.
- The colour arrays `+0x138 / +0x148` are sized 4 x normal blocks.
- It sets flag 0x20 (loaded; a second call does nothing).
- It does not call `BindRawBuffers`. That is the path of `ReadFromStream` (was `ReadParts`) and `CI3DFigure::LoadFig8` (was
  `ParseFIG`), whose data are copied.

**`ReadBoundsHeader`** 0x5A18E0 [V]:

- FIG8: three groups of 8 corner vec3 (centre, min, max; 0x60 B each) and 8 radius floats (0x20 B). Each is blended with the same
  corner order and weights into `+0x160 / +0x16C / +0x178 / +0x184`. Then they are copied into the `BoundsRecord +0x188` with flags
  1 | 2.
- Any other signature: one raw centre, min, max, radius (0x28 B).
- The old format's bounds: centre, min, max as 6 corner vec3 each (0x48 B) and 6 radius floats, blended
  `lerp(lerp(lerp(c0, c1, s), c2, d), lerp(lerp(c3, c4, s), c5, d), h)`.

**The four figure loaders** [V]:

- Slot 19 (`CFigure::LoadFigHeader` 0x5A4CF0; for a `CI3DFigure` `CFigure::Load` 0x5A2490) tests the first three bytes for "FIG". It
  calls slot 20 (FIG8) or slot 21 (the old 6-corner format of `figure-format.md`), then sets flag 0x20.
- `CFigure` slot 20 = `LoadFig8` 0x5A5C70 and slot 21 = `LoadFigOld` 0x5A4D60. They keep the uvs / components / morph components /
  indices **in the file data**. `LoadFigOld` skips the 52-byte records, fills the specular array with 0xFF000000 and binds the same
  way.
- The `CI3DFigure` (0x43, UI) twins are slot 20 `CI3DFigure::LoadFig8` 0x5A2500 (was `ParseFIG`) and slot 21
  `CI3DFigure::LoadFigOld` 0x5A3800 (was `BuildMorphed`; it is the **6-corner** loader, not an 8-corner one). They **copy every
  array** into the own vectors `+0x1C0..+0x210` and bind them. So a UI figure does not depend on the mapped file.

**The figure kinds** (`CFigureManager::CreateByKind` 0x5AA8E0):

| kind | class | size | content |
|---|---|---|---|
| 0x41 "A" | `CFigure` | 0x1E0 | only vertices / normals: the parts of a scene-backed object |
| 0x42 "B" | `CFigure` | 0x220 | its own full mesh |
| 0x43 | `CI3DFigure` | 0x284 | UI figure with a scale matrix `+0x23C`, ambient `+0x224`, texture `+0x280` |
| 0x44 | `CSkyObject` | | |

### 3.4 Drawing an object (`CObject3DClientSpecific::Draw` 0x51B7E0, slot 19, from `CWorldClient::RenderObjects`) [V]

1. `Activate`. The object's lighting cache flag 0x400 is cleared, unless the object has flag 0x200 (static lighting).
   `CAnimationSystem2::Update` runs (4.3).
2. **The nearby lights**: every light of `g_0x7AF748` within `range (+0xE0) + 10` of the object that is not hidden. A light flagged
   0x100 (moved) invalidates the cache. The sun is not in this list: RenderLit adds `g_0x7AF07C` itself.
3. **The object matrix**: `Quat_ToMatrix4` of `+0x34` into `+0x54`, with the position `+0x1C` in column 3. It is pushed on stacks 2
   and 1 (and 3 when the object is relit). When the scale `+0xF0..+0xF8` is not 1, a scale matrix goes on top.
4. **Edge alpha** = `CTerrain::GetEdgeFadeAlpha(position)`, unless flag 0x800. So objects fade out at the map edge.
5. **The draw loop.** There are two **texture sets**:
   - `+0x20` primary: texture kinds 1, 3, 4, 6..9, 0xB, 0xD..0x10 = the body / skin;
   - `+0x24` secondary: the other kinds, for example 2 = items with their own texture.

   For each set: the renderer's `SetTexture(0, set texture)`, then `CRenderDevice::SetMaterial` (the wounds blend `+0xDC` for set 0).
   Then for each **material slot** of the set (one `CMaterial` of kind 17..25), and for each part:
   - part flag 0x10 (colours valid) is cleared unless the lighting is cached;
   - the part matrix is pushed;
   - `DrawFigureLit(part, lights, material, edge alpha, rect)` = `RenderLit`;
   - flag 0x40 (drawn) unions the part rect into `+0xC8`;
   - the matrix is popped.

   A part whose position `+0x1C` has a squared length > 1e9 is skipped (it is parked far away). Only parts flagged 0x40 with a
   non-empty rect join the union.
6. **The end.**
   - When every part had valid colours, object flag 0x400 (lit cache) is set. Otherwise 0x400 is cleared.
   - `+0xEC` = `timeGetTime()` and specific flag 8 are written only when the cache was **invalid on entry** (a real relight).
     Specific flag 8 then makes `RenderShadow` recompute.
   - The union rect goes to owner `+0x100` only when a rect pointer is passed (picking: `HitTestPoint` 0x51C130 /
     `HitTestPointParts` 0x51C160 / `HitTestRect` 0x51C1D0).
   - Object flag 0x20 = something was drawn.
   - `SetMaterial(0)`.

The callers [V]: `CMapObject` slot 22 `Draw_v22` 0x516460 passes no rect (buildings, trees, other objects). Slot 23
`DrawWithScreenRect_v23` 0x516420 clears `+0x100` and passes it (only levers and units, the pickable ones).

**Where a part lands.** `AttachPart` 0x51B050 puts a part in a set and a slot:

- by `textureNumber`: `GetOrCreateTextureSet` 0x51B2F0 -> `CWorldClient::FindTexture(kind)`;
- by `materialKind`: `GetOrCreateMaterial` 0x51B470 -> `CWorldClient::FindMaterial(kind)`. `RegisterMaterials` 0x51C970 registers
  them with the material manager.

`SetTextureNames` 0x51C250 swaps the set textures by name (the composed skins "<prefix>skin_NN.mmp", armor textures).
`ReplaceTexture` 0x51B630 swaps one texture of the same kind.

### 3.5 Drawing a part (`CFigureClientSpecific::RenderLit` 0x5A7A70 / `Render` 0x5A7640 -> `DrawMeshBatch` 0x4E9010) [V]

1. **Hidden and culled parts.** Flag 0x40 is cleared on entry (in `RenderLit` before the hidden test, in `Render` after it). A hidden
   part (figure flag 0x80) draws nothing. `CullBox(figure +0x188)` on stack 2: 2 -> nothing; 1 -> draw flag 2 (clip).
2. **Animated textures.** Texture numbers 0xD / 0xE / 0x10 are animated uv grids: 4x2 of 8, 4x4 of 16, 8x4 of 32 frames.
   `AnimateTextureFrame` 0x5A7160 sets the uv offsets `+0xCC / +0xD0` from the world time.
   - The step runs for texture kinds 0xD..0x10, with time = the integer world time `g_0x7AF61C` + the fraction `g_0x7AFCA8`.
   - Kind 0xF has no rule in `AnimateTextureFrame`, so it does not animate.
   - 0xD: frames 4..7 use v = 0.5, frames 0..3 use v = 0. 0xE / 0x10 use v = 1 - row / 4.
   - The step also ORs specific flag 0x200 into `CFigureClientSpecific +8` (from the constant `g_0x790C0C` = 0x200). The unreferenced
     wrapper `AnimateTextureFrameFlagged_5A7140` 0x5A7140 (dead code) does the same. `Init` / `Done` clear the word. No code tests the
     bit: there is no other use of 0x790C0C, no `+8` read in the class's vtable 0x73FB10 and none through `CFigure +0x94`. It is a
     write-only flag [V].
3. **Colours** (`RenderLit` 0x5A7A70) [V]:
   - Flag 0x100 -> the constants `+0xD4 / +0xD8` (UI figures, the `Render` path). A scene-less figure sizes `+0x138 / +0x148` to
     4 x normal blocks and fills them with `+0xD4 / +0xD8`. A scene part asks the scene's vt[7] `(name, +0xD4, +0xD8, colours,
     specular)`.
   - Flag 0x10 -> the cached colours.
   - Else the lights are transformed into figure space with the inverse of stack 3's top. This is the inverse of the 3x4 affine part
     (cofactors / determinant; a zero determinant leaves the inverse uninitialised).
     - A point light's **position** `+0x1C..+0x24` goes through the full inverse into `+0x28..+0x30`.
     - The sun's direction `+0xD4..+0xDC` is negated and only rotated, into `+0x108..+0x110`. Then `PrecomputeMaterialTerms(sun)`
       and pipeline **vt[2]** `SetDirectionalLight(sun)`.
     - `CLight::PrecomputeMaterialTerms` runs with the material and `g_0x79BE9C`.
     - The light kernel writes `+0x138`. A part whose owner has a scene (`figure +0x98 -> +0xF0`, that is every world-object part)
       is lit by the scene's vt[8] `(part name, lights, material, alpha, colours, specular)`. Pipeline vt[40] `LightVertices` runs
       only for scene-less figures.
     - The colour triple handed to vt[40] (the "ambient rgb" of 2.2) is the material's `+0x50..+0x58`: the emissive slot of its
       D3DMATERIAL7 block.
   - **"crown" parts** pull their colours 60 % toward the mean. The rule runs only when the registry option **`FloraSpecialLight`**
     (AppSettings `+0xB8`, `g_0x79BD28`, registry section Shadow, default 1) is non-zero and the part name equals "crown"
     case-insensitively (not a prefix). The mean r, g, b is taken over all `+0x13C` colours. Then each channel becomes
     `c + 0.6 * (mean - c)`, rounded. Alpha is kept.
   - The specular array `+0x148` is filled with the **alpha argument << 24**: the edge-fade alpha of 3.4 step 4, not an ambient
     value. This is skipped when the material byte `+8` has flag 0x10.
   - Flag 0x10 is set.
   - Draw flags: 2 when `CullBox` said 1; 1 when an out RECT is passed; 8 when the material has flag 0x10.
4. **Morph deltas.** The `.anm` morph deltas `+0x128` are added into the static SoA copy `g_0x7C2E48` (`g_0x7C2E60` for `Render`).
   Scene-less figures in `RenderLit` copy the deltas (12 B xyz per vertex, count `+0x12C`) onto a copy of the SoA vertices in
   `g_0x7C2E48`.
5. **The draw.** Scene-less figures call `DrawMeshBatch`, or `DrawMeshBatchBlended` when both blend textures are given. Scene parts
   call the scene's vt[10] `DrawMesh(name, flags, colours, specular, uOff, vOff)` or vt[12] (blended) without morph deltas, and vt[9]
   / vt[11] with `+0x128`.

   `DrawMeshBatch(device, vertices, blocks, normals, normalBlocks, diffuse, specular, uvs, uvCount, components, compCount, -, -,
   indices, indexCount, uOffset, vOffset, alpha, flags)` [V]:
   - The SoA positions are transformed into the scratch `g_0x7AEE10` (16 B per vertex: x, y, z, rhw). This is vt[14] on stack 1, or
     with flag 2 vt[9] on stack 2 plus one outcode byte per vertex into `g_0x7AEE30`. Result 2 -> return 2 (culled).
   - Flag 4 = constant colours: the **caller's** diffuse / specular arrays (4 x normalBlocks entries) are overwritten in place with
     `device +0x150` (0xFF000000) and `alpha << 24`.
   - One `VertexTL` per component (6 B `{vertexIdx, normalIdx, uvIdx}`) goes into `g_0x7AEE00`: xyzw by vertexIdx, diffuse /
     specular by the **normal index**, uv plus (uOffset, vOffset) when either is non-zero.
   - Result 0: flag 1 -> `Mesh_ComputeBounds2D_C` 0x4E8900 over all transformed positions into the screen rect `device +0x15C`;
     vt[35] when `device +0x158` is set; `DrawIndexedWithMaterial` with the caller's indices; return 1.
   - Result 1 (clipped): there is room for 10 x compCount vertices and 10 x indexCount indices. Each component gets its vertex's
     outcode. Then vt[37] `ClipTriangles(vertices, codes, indices, outIndices, &vertCount, &indexCount)`. When both counts are
     non-zero: vt[34], vt[35] (when `+0x158` is set), flag 1 -> `Mesh_ComputeBounds2D_B` 0x4E86B0, and the draw. It returns 1 even
     when the clipper removed everything.
   - `DrawMeshBatch` reads only flags 1, 2 and 4. Flag 8 (set by `RenderLit` for a material with flag 0x10) is honoured only by
     `CRenderScene::DrawMesh / DrawMesh2`, which turn `SPECULARENABLE` on around their call.
   - If vt[14] ever returned 1, the clip path would read stale outcodes. It never does: vt[14] always returns 0 (2.2a). So this path
     is unreachable, and only `CullBox`'s "inside" answer matters [V].
6. **The rect and flag 0x40.** The rect is copied to `+0x20` of the specific and to the out RECT.
   - A scene-less part in `RenderLit` gets flag 0x40 **only when an out RECT was passed** and the draw was not culled (result 2 =
     both rects emptied).
   - A scene part takes its rect from the scene entry (`+0x5C` of the entry in the map `+0x14`). Flag 0x40 is set unless culled.
   - Both paths always end in `DrawBoundsDebug` 0x5A7290 (world flag 0x4000).

**`Render`** 0x5A7640 (unlit) has no scene path [V]. Flag 0x100 = the constants; flag 0x10 = the arrays as they are; else draw flag 4
(the device's constant colours). The morph copy goes into `g_0x7C2E60`. Flag 0x40 is set whenever the draw was not culled. It also
ends in `DrawBoundsDebug`.

**The wounds.** With blend textures (`CreateWoundsTexture` 0x51C3D0 made `+0xD8` and the `textureBlend +0xDC`), the draw goes
through `DrawMeshBatchBlended` 0x4E9A50. It draws the same mesh twice; the second pass alpha-blends the wounds texture
(`DrawIndexedTwoPassBlend`) [V].

- `DrawMeshBatchBlended(texA, texB, <the DrawMeshBatch arguments>)` is a line-for-line copy of `DrawMeshBatch`: the same scratch
  buffers, flags, clip path and return values.
- Its final call is `DrawIndexedTwoPassBlend(texA, texB, ...)`.
- `RenderLit` passes the surfaces (`+0x5C`) of the two blend textures.

**UI figures.** `CI3DFigure::Draw` 0x5E6D90 is the unlit variant.

- It uses the texture `+0x280`, and the ambient `+0x224` as the renderer's ambient for the call.
- It calls `DrawFigure` (slot 14 = `Render`) with constant colours.
- `CI3DFigure +0x27C` is a **CMaterial** [V], handed to the renderer's DrawFigure (vt[14]). The UI quad figures get the widget's
  `+0xEC quadMaterial` (kind 0x16, colour 0,0,0) from `AddQuadMesh` / `UIUnitPreview::DrawItemFigure` 0x5ECA10 (was
  `UIUnitPreview::GetOrCreatePortrait`).

The three 1.0 floats at `CFigureClientSpecific +0x30..+0x38` are written only by `Init` 0x5A70E0 and read nowhere: they are dead [V].
The class methods and the raw `+0x30` accesses through `CFigure +0x94` were checked; the other `+0x30` reads in the class go through
other objects.

### 3.6 Shadows, invisibility, stun, colour push / pop [V]

**Shadow** (`RenderShadow` 0x51CE60, slot 20). `RenderObjects` calls it in its last pass, through `CMapObject` slot 24.

- It makes a 64x64 A4R4G4B4 silhouette of the parts, projected along the light. The light is the sum of the point lights of kind
  0x31 in range (weighted by colour and distance) plus the sun, clamped to >= 20 degrees.
- The silhouette is rasterised flat with the 2D MMX blitter, blurred at quality 2, and uploaded with `IDirect3DDevice7::Load` into
  `+0x7C`.
- It is draped on the terrain triangles of the light prism: `CWorldClient::BuildShadowReceiverMesh` -> `DrawTrianglesTransformed`
  with z * 0.9999 and diffuse 0x80FFFFFF.
- It is not a stencil and not a projected depth test. `docs/shadows.md` has the complete map and the um-engine replacement.
- `IsShadowEnabled` 0x51E200 / `IsShadowVisible` 0x51E300 gate it per kind (`ShadowQuality` 0x79BD0C, `UnitShadow` 0x79BD14,
  `FloraShadow` 0x79BD1C, `BuildingShadow` 0x79BD18).

When it is recomputed [V]: the light vector, the silhouette and the receiver mesh are **recomputed only** when

- the object is dynamic (owner flag 0x200 clear), or
- its lighting cache was invalidated (`(flags & 0x600) == 0x200`), or
- the specific's flag 8 is set (a fresh relight in `Draw`, or a new texture).

There is no "every ~8 frames" rule.

The light vector [V]:

1. It starts at (0, 0, 0) (`g_0x7AF230..238`, never written).
2. Every light of `g_0x7AF748` that is not flagged 0x400 / 0x80 adds to it:
   - a point light (kind 0x31) within range (`+0x100` holds the range squared, compared with d^2) adds the normalised light -> object
     vector times `(1 - +0x104 * d^2) * (0.3 r + 0.6 g + 0.1 b)` (x10 with light flag 0x800);
   - any other light (the sun) adds that luminance times its direction `+0xD4..+0xDC`.
3. The sum is normalised.
4. When `atan(|z| / horizontal) < 20 deg`, z becomes `-0.36397 * horizontal` (tan 20 deg, downward).
5. The test uses |z|. So a steep sum that points **up** (a strong light below the object) is kept [V].
   `Shadow_BuildLightProjectionMatrix` 0x4F1440 projects onto the ground plane (`x - (vx / vz) z`), so the shadow still lies on the
   ground, mirrored to the light's side [V]. It is not cast upward.

Parts with a squared position > 1e10 or flag 0x80 are left out of the silhouette.

The receivers come from `CWorldClient::BuildShadowReceiverMesh` with bridge check 0. Its "objects" argument = no part of the caster
has bounds flag 0x400 (`BASE`, walkable). So unit shadows are also laid on bridge parts.

The first step of the receiver mesh is `ShadowProjector::Build` 0x4D8000 [V]. (The full clipper is in `terrain-lighting.md` 10.3.)

- The three output arrays (vertex blocks, uvs, indices) are emptied; their capacity is kept.
- The light direction L is normalised.
- The rectangle axes are AU = (corner2 - corner3) and AV = (corner0 - corner3) of the SoA corner block. Each one has its L component
  removed and is divided by its squared length. So `(p - corner3) . AU` is the u coordinate of the parallel projection along L.
- D = L / |L.z|.
- The offsets are `-corner3 . AU / AV`.
- The cap plane distance is `-((pos - 0.33 * a * L) . L)` (a = the caster radius argument).

**Invisibility.** `SetMaterialsAlphaByHour` 0x51CC20 sets every material's alpha `+0x2C` to `0.2 + ramp(time) / 30` (a shimmer).
`SetMaterialsOpaque` 0x51CCA0 ends it.

**Stun.** `SetMaterialsStunPulse` 0x51CCD0 (was SetMaterialsEmissiveByHour) changes every material:

- `+0x40` = 0.2 + 0.5 * tri(time): a 30-unit triangle wave, 0.2..0.7;
- `+0x44 / +0x48` = 0;
- material flag 0x10 is set.

`+0x40` is the red of the D3DMATERIAL7 **specular** block. (CMaterial `+0x20` diffuse, `+0x30` ambient, `+0x40` specular, `+0x50`
emissive. `CLight::PrecomputeMaterialTerms` 0x68D280 feeds `+0x40` into the light's specular term `+0x124`.) So the stun pulse is a red
specular colour.

**It shows nothing** [V live: on a stunned hero `SetMaterialsStunPulse` was reached 6 times (breakpoint), and the red / green ratio
of the hero did not change]. The reasons:

- The only lighting kernel the game calls (pipeline slot 40, 2.2a) never reads the specular term.
- With material flag 0x10, `RenderLit` sets draw flag 8 (`DrawMesh` turns SPECULARENABLE on), but it does not refill the part's
  specular array. The array's RGB stays 0.
- Only the optional per-part colour provider of `RenderLit` (the `+0x1C / +0x20` calls) could fill it (see section 6).

`ClearMaterialsEmissive` 0x51CD60 ends the stun.

**Colour push / pop.** `SaveRestoreMaterialColors` 0x51C9F0 pushes the colour `+0x50..+0x5C` of every material on a per-material
deque and resets it to 1.0. (Earlier notes called this colour the diffuse. By the CMaterial layout above it is the emissive slot,
the same colour that `RenderLit` hands to the light kernel; see section 6.) Pop restores it. This is the death fade of `CUnitClientSpecific`.

**Scale.** `GetScale` 0x51AD20 returns `+0xF0..+0xF8`. `Draw` pushes a diagonal matrix when they are not 1. This is the only true
scaling in the module; the buffs do not use it.

### 3.7 Rain and snow (`CWeather`, `CWorldClient +0x6F4`, 0xC8) [V]

The two big functions once named "CEffectObj::UpdateParticles" are the weather renderer, not a particle system.

- `CWorldClient::Render` calls `CEffectSoundObj::Update` 0x4E5680 on `+0x6F4`.
- That function steps the fade and binds the "RainSnow" texture (`+0x1C`) on stage 0. `CWeatherSound::SetRain` 0x4E3FC0 sets the
  texture; for mode 1 it also starts `nature\rain_circle.wav`.
- Then it calls, by the current mode `+0xB4` (target `+0xB8`): 1 = **rain** `CWeather::DrawRain` 0x4E4240 (was `UpdateParticles`),
  2 = **snow** `CWeather::DrawSnow` 0x4E4C80 (was `UpdateParticles_Alt`).
- Nothing is stored between frames. Every frame the drops are made again from a hash of the grid cell and the time, so they are
  deterministic.

**Inputs:**

- `+0x20` the CWorldClient: `+0x64` integer world time, `+0x6F0` float time fraction, `+0x210` camera, position `+0x1C..+0x24`;
- wind `+0xA8 / +0xAC` (x, y units per time unit);
- fall speed `vz = +0xB0 - 0.5` (rain) / `+0xB0 - 0.1` (snow);
- density `+0xBC` (0..64);
- the 81 cell offsets `+0x94` (int[81]);
- constants: 0.5 `g_0x7AEDA8`, 40 `g_0x7AEDA0` / `g_0x7AEDA4`, 30 `g_0x7AED9C`, 0.2 `g_0x7AED98`.

**Grid:**

- `t0 = (camZ - 40) / vz`.
- For i, j in 81 x 81: `ix = round((camX - windX * t0) * 2) + off[j]`, `iy = round((camY - windY * t0) * 2) + off[i]`. These are
  half-unit cells that follow the camera, shifted up-wind.
- Phase: rain `p = (hash[(ix*ix + iy) & 31] + ix*172 + iy*13) & 0xFFFF + time + frac` (table `g_0x78DEA4`, period 200); snow
  `(hash2[..] - 0x7570*ix + 0x45B3*iy) & 0xFFFF + ...` (table `g_0x78DF24`, period 1000).
- `n = round(p / period)`. A drop exists when `(n & 63) < density`. `f = p - n * period`.

**Position:**

- `z = f * vz + 40`, `x = ix * 0.5 + f * windX + jitter(n * -59)`, `y = iy * 0.5 + f * windY + jitter(n * 67)`, with
  `jitter(k) = ((k & 0xFF) - 128) * 0.5 / 128`.
- Rain wraps z by 60 into `[max(camZ - 30, 0), camZ + 30]`.
- Then, for both kinds, `z += (((n * -127) & 0xFF) - 128) * 10 / 128`.
- Snow drops a flake outside that band. It adds a sway to x, y and z from five 128-entry cubic noise tables (`g_0x7AE398 / 0x7AC598
  / 0x7AD998 / 0x7ABB98 / 0x7ACF98`, `Poly3_Eval_B` at int(z) 0..123).
- `n & 3` picks one of four texture columns (u = column * 0.25).

**Rain streak** = one triangle per drop.

- Two base vertices 0.066 apart: offset +-0.033 along x or y, chosen by which grid offset is larger, so the streak faces the camera.
- A tip at `(x - windX / |v|, y - windY / |v|, z + 1)`.
- uv (c, 0.75), (c + 0.25, 0.75), (c + 0.125, 1.0).
- It is kept only when all three vertices have outcode 0 and the first has clip z >= 4. There is no clipping; near drops are
  dropped.

**Snow flake.** The flake centre is transformed once, and the triangle is built **in clip space**, so it shrinks with distance.

- x - 0.1 / x + 0.1 / x, y - 0.06 / y - 0.06 / y + 0.14.
- uv (c, 0.5), (c + 0.25, 0.5), (c + 0.125, 0.74).
- It is kept when the outcode is 0.

**Draw:**

1. SoA blocks in the scratch `+0x38` (0x8000 blocks reserved).
2. Pipeline vt[9] on stack 2 into `+0x28`, with the codes in `+0x4C`.
3. The kept `VertexTL`s go into `+0x70`.
4. Pipeline vt[32] over them: the clip-to-screen step. The snow offsets are applied before it [V: the snow copy loop ends at
   0x4E54E3, slot 32 is called at 0x4E55AF].
5. vt[35] when `device +0x158` is set.
6. One locked `DrawIndexedPrimitive(TRIANGLELIST, 0x1C4, ..., indices +0x84, 3 per triangle)` straight on the D3D device (no
   material, no `DrawIndexedWithMaterial`), with the same stats.

At most 81 x 81 = 6561 drops are drawn per frame.

**The colours** (the diffuse / specular dwords `+0x10 / +0x14`) [V, V live]:

- The per-frame copy loops (rain 0x4E4A48..0x4E4B02, snow 0x4E53D4..0x4E54E3) write only the xyzw and the uv.
- The colours are written once, when the buffer `+0x70` grows, by `CVertexScratch::Reserve` 0x4E3C20: diffuse 0xFFFFFFFF (opaque
  white), specular 0xFF000000, default uv.
- Live, with rain started by `CWorldServer::SetRain(1, 30)`: all drop vertices were white / 0xFF000000, and nothing wrote to them in
  4 s. Fog was off in that test.
- vt[35] (the vertex fog, when the device fog flag `+0x158` is set) lowers the specular alpha with `min(old, 255 - f)`, and nothing
  raises it again. So a drop vertex that was fogged once would stay fogged.

## 4. The animation system

### 4.1 Objects [V]

**`CAnimationSystem2`** (0x78 bytes, kind 0x300D):

| field | content |
|---|---|
| `+0x1C` | owner |
| `+0x20` | root node |
| `+0x24` | node list |
| `+0x40` | current `.adb` entry |
| `+0x44` | queue |
| `+0x60` | time (frames) |
| `+0x64` | end callback |
| `+0x68` | morph params |
| `+0x74` | dirty |

**`CAnimationNode`** (0xA0 bytes, kind 0x300C): name / parent name / model name, and:

| field | content |
|---|---|
| `+0x28` | parent |
| `+0x2C` | children |
| `+0x48` | bound part |
| `+0x4C` | current track (= the main track `+0x50`) |
| `+0x5C` | rest offset |
| `+0x68` | morph params |
| `+0x74` | world position |
| `+0x80` | world rotation |

**`CAnimationTrack`** (0x78 bytes, kind 0x300B):

| field | content |
|---|---|
| `+0x1C` | entry |
| `+0x20` | node |
| `+0x24 / +0x28` | position keys |
| `+0x2C / +0x30` | rotation keys (pointers into the mapped `.anm`, not copied) |
| `+0x34` | morph `V` |
| `+0x38` | frame pointers (`F +0x3C`) |
| `+0x48` | time |
| `+0x4C` | evaluated position |
| `+0x58` | evaluated rotation |
| `+0x68` | morph vertices |

### 4.2 Loading [V]

**`LoadSkeleton`** 0x5AC880 reads the `.mod`'s own entry (or `<model>.lnk`): a count, then (part name, parent name) pairs.

- Each pair -> `CreateNode` 0x50CC60. The parent adopts the node.
- `SetNodeRestOffset` 0x5ACB80 blends the `.bon` entry of the node name: 0x60 bytes = 8 corners (`Interpolate8` 0x50B8C0, the same
  corner order as the `.fig`), 0x48 bytes = 6 corners (`Interpolate6`).
- `SelectRootNode` 0x50D2E0 = the first node with an empty parent name.

**`SetupAnimation`** 0x5ACCF0 (system, model, entry):

1. The clip archive comes from the `.anm` (`FigureModel::GetAnimationResource` 0x5A9EF0, cached per clip name).
2. `LoadTracks` 0x50DA10 loads every node's track from the clip's entry of the node's name. `CAnimationTrack::LoadFromData` 0x50AAF0
   reads: u32 N, N quats (w, x, y, z), u32 N, N Vec3, u32 V, u32 F, F x V Vec3 deltas.
3. A node without an entry keeps its rest pose.
4. Without a `.anm` entry, the per-file fallback `LoadNodeTrack` 0x5ACA60 (`<model><node><clip>` + ext) is tried.

### 4.3 Playing [V]

- **`SetAnimation(entry)`** 0x50CA50: the tracks are loaded, `SetTime(0)`, `+0x40 = entry`. `QueueAnimation(entry)` 0x50CBA0
  appends to `+0x44`.
- **`SetTime(t)`** 0x50D600: `t` is in frames = world ticks.
  - No current entry but a queue -> the first queued entry starts at 0.
  - While `entry +0x20 (last frame) < t`: `t -= lastFrame`, the end callback runs, and the next queued entry starts.
  - With nothing queued and a **non-looping** entry (`flags +0x14 & 0xC0000000 != 0x80000000`), `t` clamps to the last frame: the
    pose holds.
  - A change of entry reloads the tracks.
- **`Update`** 0x50D450 (when dirty) runs `Evaluate(time)` 0x50ACD0 on every node's current track. With `f = floor(t)` and
  `u = frac`:
  - position = lerp(key f, key f + 1, u); the last key beyond the end; zero without keys;
  - rotation = `Quat_Slerp` 0x49ED20; identity without keys;
  - morph vertices = lerp of frames f, f + 1.

  Then `ApplyTransforms` 0x50D3E0 -> `UpdateTransform(root, offset)` 0x50C230, with `offset = GetModelLerp(owner, h) * modelOffset
  (+0xF4)`.
- **`UpdateTransform`** (node, offset):
  - **root**: `worldPos = track position * GetModelLerp(h) - offset`, `worldRot = track rotation`;
  - **child**: `worldPos = parent.worldPos + rotate(parent.worldRot, restOffset +0x5C)`, `worldRot = parent.worldRot * track
    rotation` (quaternion product, parent first);
  - the bound part gets `+0x1C = worldPos`, `+0x34 = worldRot` and `CFigure::SetMorphDeltas(track +0x68)`;
  - then it recurses over the children.

  So the track positions of non-root parts are ignored. (They are the rotated rest offsets anyway: `figure-format.md` section
  `.anm`.) A clip plays on any complection, because the rest offsets are blended, not stored.
- **`GetModelLerp(h)`** 0x518D30: for units with an `.adb`, `((hdr +0x28 - hdr +0x20) * h + hdr +0x20) / hdr +0x24`. These are the
  three header floats of the `.adb` (file offsets 0x20, 0x24, 0x28: "0.507 1.052 1.073" for Male). So the root position and the
  model offset scale with the height coefficient. (`adb-format.md` lists these floats as unknown.)
- **The hand-over**: `CUnitClientSpecific::SetAnimation(time)` 0x5352B0 (slot 14). Its input is the replicated section 8: clip index
  `CUnit +0x254`, next `+0x255`, start tick `+0x258`.
  - `CUnit::GetAnimRecord` turns the indices into `.adb` entries.
  - Then `SetAnimation(current)`, `QueueAnimation(next)`, and `SetTime(time + 1 - startTick)` when that is positive.
  - Index -2 = the weapon idle set (`ApplyWeaponAnimMask`).
  - The server decides the durations (`CUnit::AnimDurationFor`). The client only replays.
- **The alternate node tracks `+0x54 / +0x58` are never loaded** [V]. Every loader of these tracks is unreferenced code (no call, no
  jump, no pointer anywhere in the exe):
  - `CAnimationNode::SetTrackAnimation` 0x50C100 (main track `+0x50`);
  - `SetTrackAnimationB` 0x50C170 (`+0x54`);
  - `SetTrackAnimationC` 0x50C060 (`+0x58`);
  - the per-node `+0x54` loop `CAnimationSystem2::SetAnimationB_50CB30` 0x50CB30 (a `CAnimationSystem2` method Ghidra missed);
  - the track's own `SetClip(name)`, `CAnimationTrack::SetClip_50AAA0` 0x50AAA0.

  The only live callers of `LoadNodeTrack` 0x5ACA60 are `CAnimationSystem2::SetAnimation` 0x50CA50 and `SetTime` 0x50D600 (the main
  tracks). A live breakpoint agreed: no call in the multiplayer base or in zone1 [V live].

### 4.4 Old animation code (not the game path) [V]

`AnimNodeOld_*` 0x505410-0x508D30, `CAnimationSystemOld::ReadNodes` 0x508D30 and `CFigureManager::MakeAnimationNode /
LoadAnimationFile / LoadSkeletonOld` 0x5AC400-0x5AC770 read the `.ani` double-precision keys of the 3ds tool chain (`CFakeFigure`,
`Scene3ds_BuildFigures`). Nothing in the unit / object draw calls them.

**What a call can reach** [V]. Only the code that `CFakeUnit` uses, and no `CFakeUnit` is ever created:

- `CAnimationSystemOld::ctor / dtor / Reset / Detach / SetOwner`;
- `ApplyRoot` -> `AnimNodeOld_ResetToFirstKey / ApplyRecursive` (the pose from rotation key 0 of the tree that
  `Scene3ds_BuildAnimTree` built from the 3ds scene);
- `BindFigures` -> `AnimNodeOld_BindFigures`;
- `AnimNodeOld_Destroy`.

**Playing and loading are dead:**

- `CAnimationSystemOld::Advance` 0x508AE0 has no caller, so `AnimNodeOld_StepTimeRecursive` / `AdvanceTime` never run.
- `AnimNodeOld_StepFrameRecursive` 0x507160 is unreferenced.
- Every caller of `CFigureManager::LoadAnimationFile` 0x5AC590 / `MakeAnimationNode` 0x5AC400 is itself dead (`AdvanceFrame`,
  `AdvanceTime`, `ReloadAnimation`, `QueueAnimation`, `MakeRecursive`, dead_508510 / dead_508C20). So no `.ani` file is ever read.
- The exporters `AnimNode_WriteAniAstFiles` 0x44B060, `AnimNode_WriteBon` 0x44B820 and `AnimNodeOld_WriteHierarchy` 0x44B760 have no
  caller either.

**`AnimNodeOld_ReadFromData`** 0x505CB0 reads one node record of that chain [V]:

| field | content |
|---|---|
| `+0xE4` | the rest rotation quaternion (16 B raw. The decompile shows it as "two doubles rounded to int64"; that is only the FPU 8-byte copy idiom) |
| `+0xF4` | the pivot Vec3 |
| `+0x100` | u32 n + n Vec3 base morph vertices (also copied to the working array `+0xD4`) |
| `+0x40` | u32 frame count |
| `+0x44` | u32 + rotation keys (0x28: start frame, end frame, quaternion, axis Vec3, angle) |
| `+0x58` | u32 + position keys (0x20: start, end, position, delta per frame) |
| `+0x84` | u32 + morph frames (0x18 each) |

**`AnimNodeOld_AdvanceTime`** 0x507530 (dt as a double) [V]:

- The fraction `+0x38` += dt.
- On reaching 1, the frame `+0x34` advances. Each key index (`+0x98` morph, `+0x68` position, `+0x54` rotation, `+0x80`) steps past a
  key whose end frame is reached.
- At the clip end a queued clip is loaded (`CAnimationSystemOld::NextQueued`, `CFigureManager::LoadAnimationFile`).
- A looping clip (entry flags `+0x14 & 0xC0000000 == 0x80000000`) wraps the frame, resets the morph vertices to the base and adds
  again every morph frame up to the frame.
- Pose: position = key position + fraction * delta (the last key's position past the end). Rotation = key quaternion *
  `Quat_FromAxisAngle(axis, fraction * angle)`: an incremental rotation, not a slerp [I: the decompile's last block, which copies a
  key quaternion, looks like a mis-structured else for "past the last key"].

### 4.5 The 3ds import / figure export chain (editor leftover, dead in practice) [V]

The only entry is `CFakeUnit::LoadModelFromScene` 0x446C10 (a `scenes\...` 3ds scene). No CFakeUnit is ever created in the game, so
none of this runs. The steps it calls, in order:

1. `Scene3ds_CorrectMappings` 0x44B980. It opens the `.reg` atlas description ("Can't open .reg file"). It reads `Dimentions` Width
   / Height and, per material group, its `Main Texture Name` section. It remaps the group's uvs into the atlas cell ("CorrectMappings.
   Incorrect mapping"). Each group name goes through `Material_ParseName` 0x44A2A0.
2. `Scene3ds_WeldVertices` 0x44C4A0: vertices and uvs equal within 1e-5 are merged; faces and morph frames are remapped.
3. `Scene3ds_ResolveNodesAMF` 0x448A40: the node pose comes from the first position / rotation key, which must be at time 0
   ("ResolveNodesAMF. This version requires ..."). The hierarchy is linked ("Can't find top-level object in hierarchy"). The mesh
   vertices are made node-local.
4. `Scene3ds_BuildSoAVertices` 0x44E3B0: 4-wide SoA blocks, w = 1, padded with the first vertex.
5. `Scene3ds_ComputeNormals` 0x44DCF0: the per-vertex normal = the normalised sum of the adjacent face normals.
6. `Scene3ds_BuildIndexedComponents` 0x44CFF0: the unique (vertex, normal, uv) triplets = the `.fig` components.

The animation side:

- `Scene3ds_BuildAnimTree` -> `Scene3ds_FillAnimNode` 0x4492F0. The old `CAnimationNode` is 0x128 bytes: keys +0x44 (0x28: rotation
  axis / angle) and +0x58 (0x20: position), morph frames +0x88 (0x18) interpolated between the 3ds morph keys. Error text: "node %s
  have NONULL pivot".
- `AnimNode_MakeRelativeToParent` 0x44EB60: the position and the rotation are made relative to the parent, recursively.
- The exporter `AnimNode_WriteAniAstFiles` 0x44B060 -> `AnimNode_WriteAniAst` 0x44A7B0 writes `<node>.ani` / `<node>.ast` per node:
  rest rotation, position, morph vertices, frame count, the key records.

**`Material_ParseName`** (name -> texture kind, material kind) is the authoring rule behind the `.fig` header words of 3.3 [V, byte
read]:

- The name is split at '.', and only the parts **before** a dot are kept. So it needs the form `<name>.<tex>.<mat>.<rest>` (exactly
  three dots).
- Parts 2 and 3 are **lower-cased** and compared with lower-case strings. (The call Ghidra names `CString::MakeUpper` 0x700EFE is
  really MakeLower; see section 7.)

| part 2 | um | uw | tm | hm | hs | spm | sm | om | wtm | wts | sps | at1 | at2 | at3 | at4 | nn |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| texture kind | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0xA | 0xC | 0xD | 0xE | 0xF | 0x10 | 0 |

| part 3 | le | wo | me | cl | sk | st | mg | wt | cr |
|---|---|---|---|---|---|---|---|---|---|
| material kind | 0x11 | 0x12 | 0x13 | 0x14 | 0x15 | 0x16 | 0x17 | 0x18 | 0x19 |
| `materials.res` template (table 0x743BF8) | leather.mat | wood.mat | metal.mat | cloth.mat | skin.mat | stone.mat | magic.mat | none | metal.mat |

The strings are at 0x784530 down to 0x7844F4 and at 0x7844B0 down to 0x784490.

- No texture string maps to 0xB.
- The four `at1..at4` are the animated texture kinds 0xD..0x10 of 3.5. 0xF has no frame rule, so `at3` does not animate.
- Kind 0x18 (`wt`) has no template in the material manager's table. That table has 8 entries: 0x11..0x17 and 0x19, which reuses
  metal.mat [V].
- An unknown part 2 gives FatalError `ParseMaterialName.\n Unknown texture type "%s" in material "%s"` and kind 1. An unknown part 3
  gives the "Unknown material type" twin and 0x15 (skin).
- Any name without exactly three dots gives texture 1 / material 0x15.

What the kinds are used for, from the `textureNumber` of all 3564 vanilla FIG8 meshes (figure-format.md "Header fields") [V data]:

| kind | use |
|---|---|
| 1 `um` | unit and creature parts drawn with the body texture (the composed skin) |
| 2 `uw` | parts with an item's own texture (weapons, helmets, quivers, ground armour) |
| 3 `tm` | plants |
| 4 `hm` | buildings |
| 6 `spm` | wings |
| 7 `sm` | stones |
| 8 `om` | items and props |
| 0 `nn` | water (no texture set) |

- The kind only chooses the texture set of the part (`AttachPart` -> `GetOrCreateTextureSet(kind)` -> `CWorldClient::FindTexture`).
- `hs` (5), `wtm` / `wts` (9 / 0xA), `sps` (0xC) and the animated `at1..at4` are used by no vanilla mesh.
- Reading the letters as unit / weapon / tree / house / special / stone / object map is only the natural guess from the names
  themselves.

## 5. `CMapObject`: net state and buff visuals

### 5.1 The object's part of the 0x50 / 0x51 payloads (`WriteNetState` 0x50EAF0 / `ReadNetState` 0x50EC30) [V]

The `DeltaCodecSet` at `+0x1C4` holds one `NetSection` (0xA0 bytes: four CMemStreams) per section.

- `PackFullNetState` 0x50EA40 (mode 0: every field) writes.
- `PackDeltaNetState` 0x50EA70 (mode 1) writes only the fields whose value changed, section by section, from the dirty mask `+0x1DC`
  (`MarkNetDirty` 0x50E9F0).
- `UnpackNetState` 0x50EAB0 reads. It returns 0 when a section was not consumed exactly; the connection then drops the object.

The sections of a plain map object:

| section | written | read |
|---|---|---|
| 0 | the packed placement `+0x17C` (`Placement_WriteNet`: HP / max HP / mana shorts ...) | `DeltaReader::ReadUnitSmall`; a changed HP (`+0x17E`) or a full read -> vt[58] |
| 1 | the complection `+0xC4` (12 bytes) | `SetMorphParams` (the scene is rebuilt from the cache) |
| 2 | byte = flag bit 3, position `+0x1C` (12), quaternion `+0x34` (16) | flag 8, the position through the world's slot 41 (grid move), `+0x34`, slot 51 `SnapZToTerrain` |
| 3 | byte count, per buff (0x14): kind byte, level byte, duration u16 (+4), byte +0x10 | the array `+0x198` resized and filled; non-units: specific vt[13] `Show` (`UpdateBuffEffects` 0x510B80 / `UpdateBuffSounds` 0x5112A0) |

- `CUnit` adds sections 4..13 (`combat.md` section 8).
- `ApplyBuffKinds` 0x50F2D0 (slot 27) turns the buff kinds 0x1D / 0x1E / 0x25 / 0x26 into +-0.4 of the complection and marks
  section 1 dirty. `ClearBuffs` 0x50F5B0 resets them.
- The server ticks the durations in `CMapObjectServer::TickBuffs` 0x515820.

### 5.2 Buff visuals (`CMapObjectClientSpecific`, 0x58) [V]

- `UpdateBuffEffects` 0x510B80 keeps one `CEffect` per buff kind (the highest level) in `+0x28` (0x10-byte records: kind, level,
  effect, active). The effect is rescaled on a level change.
- `UpdateBuffSounds` 0x5112A0 / `BuffSound_Start` 0x5114D0 keep a looping sound per kind in `+0x3C` ("magic\\..." folders by kind).
- `Update` 0x510890 (slot 6):
  - a hero's buff below 30 ticks plays "magic\\end1.wav" once (`+0x54`);
  - stench (0x13) plays a random "magic\\Stench%i.wav" every 16 ticks;
  - kind 0x20 keeps its sound at the owner;
  - the object light `+0x50` (heroes / quest items, kind 0x31, `ObjLight_Create` 0x511830 at z + 2, `SetQuestLight` 0x511A00)
    follows the owner through `CTerrain::MoveLight`.

### 5.3 Two more `CMapObject` fields [V]

- **`+0x178` is the animation playback rate** (`animRate`).
  - `CUnitClientSpecific::AdvanceTime` 0x535B30 multiplies the animation dt by it while the unit is in move mode (`+0x25C == 2`).
  - `CUnitClientSpecific::ReplayMove` 0x535850 sets it: the distance moved this frame divided by the clip's stride (clip `+0x24`,
    scaled by the height complection). So the walk cycle matches the ground speed. (`CUnit::AnimDurationFor` when the clip has no
    stride, 1.0 otherwise.)
- **`+0x1A8` is the object's .mob name** CString (`objectName`). The prototype comes separately, from the descriptor.
  - `CreateObjectFromDesc` sets it from `CObjectDesc +0x4c` through `CMapObject_SetName` 0x50F150.
  - A non-empty name registers the object in the named hash `+0x12dd0`.
  - `Read` / `Write` serialise it.
  - `CWorldClient::SetNamedObjectState` 0x565380 matches script object names against it.

## 6. What is not known

- **The stun pulse.** The specular array of a stunned part keeps RGB 0, unless the optional per-part colour provider of `RenderLit`
  (the `+0x1C / +0x20` calls) fills it (3.6). Whether any provider does so in the running game is still to be checked live.
- **The material colour `+0x50`.** The colour push / pop and `RenderLit` treat `+0x50` as the part's base colour, but it is the
  emissive slot of the D3DMATERIAL7 block (3.5, 3.6). So the custom light kernel may use the emissive slot as a colour multiplier
  [?].
- **3DfpFPU slots 39, 41 and 42** and the other unused slots are classified only from their arguments, the fields they read and a
  byte comparison [I] (2.2a).
- **2DintMMX slots 3 to 5.** Their per-channel formulas are read from the MMX arithmetic pattern, not from a clean listing (2.2b).
- **The old animation pose.** The last block of `AnimNodeOld_AdvanceTime`, which copies a key quaternion, looks like a
  mis-structured else for "past the last key" [I] (4.4).

These questions were open in earlier versions of this page. Their answers are now in the main text:

| question | answer |
|---|---|
| pipeline slots 5 and 35, the clipping algorithm | 2.2a: `SetFog(start, end)`, the vertex fog, Sutherland-Hodgman |
| what vt[9] and vt[14] return; vt[32] vs vt[34] | 2.2a: vt[9] returns 0 only after it projected the vertices to the screen itself; vt[14] always returns 0; vt[32] / vt[34] are the same step (34 two at a time, with a `w == 0` guard) |
| who fills the colours of the weather vertices | 3.7: `CVertexScratch::Reserve`, when the buffer grows |
| `CI3DFigure +0x27C`, `CFigureClientSpecific +0x30..+0x38` | 3.5: a CMaterial; dead floats |
| `CStateBlockSet` slot 6 | 2.4: `GetEffectRecords` / `GetDefaultEffectRecords`, getters |
| `LoadFigFile2` and `ReblendFigureVertices / Old` | 3.2: a live path that re-blends only the vertex positions (the in-place re-morph) |
| which objects load the alternate node tracks `+0x54 / +0x58` (loaders 0x50AAA0, 0x50CB30) | 4.3: none; every loader is unreferenced |
| `CMapObject +0x178 / +0x1A8` | 5.3: the animation rate and the .mob name |
| who holds the references behind `GetOrCreateFigure`'s "refcount below 3" | 3.2: the scene cache (1) and each object that uses the scene (1 each) |
| the reader of `CFigureClientSpecific +8` bit 0x200 | 3.5: there is none; a write-only flag |
| the radix-sort direction of `DrawParticleQuads` | 2.6: descending, back to front, like the merge sort |
| what pipeline vt[24] does | 2.2a: square pixel quads with clip codes |

## 7. Corrections to earlier notes

**History of this page.** It was written 2026-10-28. Most sections were read again in detail ("deep read") on 2026-11-06: 1 (the
`CullBox` order), 2.1, 2.2 slot 4, 2.4 (`RegisterEffect`, `DrawIndexedWithMaterial`, the MIPFILTER bytes), 2.5, 2.6, 3.2 (re-morph),
3.3, 3.5, 3.7, 4.4 (`AnimNodeOld_ReadFromData`) and 4.5. The DLL reverse of 2.2a and 2.2b was done 2026-11-07 (the MMX loops of
2DintMMX slots 3 to 5 were read 2026-11-06). Other rounds:

- `LoadFigFile2` (3.2): deep read 2026-11-03, corrected 2026-11-06.
- `CStateBlockSet` slot 6 (2.4): the guess sweep of 2026-11-01.
- Complection quantisation (3.2): a cross-note from the script round, checked 2026-11-06; the option was seen at 0 live on
  2026-11-07.
- The `Draw` callers (3.4) and the shadow recompute rule (3.6): cross-notes from the wcp-net round, checked 2026-11-06.
- The refcount holders, the bit 0x200 of `CFigureClientSpecific +8`, the radix-sort direction, the `RenderLit` colours (3.2, 3.5,
  2.6): round ren-b, 2026-11-06. `Material_ParseName` (4.5): round ren-a.
- The 4.4 reachability: T7 ed02, 2026-11-07. The renames of 0x4F8D10 / 0x4F93E0, 0x4F2D40 ... 0x4FAAA0, 0x500480 ... 0x50434F: T7
  g07 / g08.
- Live checks of 2026-11-06: the Enlarge re-morph (3.2), the trilinear fix in the launcher rig (2.4), the 0.75 in W at 1920 x 1080
  (2.3), the stun pulse (3.6), the weather vertex colours (3.7), the dead track loaders (4.3). The W explanation (2.3) is from
  2026-11-07. The `CFigureClientSpecific +0x30` check used the whole-exe index of 2026-11-06.

| file | wrong | right |
|---|---|---|
| `findings.md` 0x4E3000 section, `functions.tsv` | "DrawMeshBatch ... appends indices (CVertexBuffer::AppendIndices) and flushes", "FlushVertexBuffer ... draw-queue accounting" | the vertex-buffer path is dead: `ReserveBatchVertices_Stub` 0x4E7820 returns 0, `CreateVertexBuffer` has no callers; every batch is an immediate `DrawIndexedPrimitive`; `FlushVertexBuffer` returns at once (um-engine's `FlushPending` is harmless but a no-op) |
| `functions.tsv` | `D3D_EnumDevicesCallback_Add` 0x4ED820 "DirectDrawEnumerateEx callback" | the `IDirect3D7::EnumDevices` callback (description, name, D3DDEVICEDESC7) |
| `functions.tsv` | `CRenderDevice::DrawIndexedWithMaterial` 0x4EB550 "bind the textures of a material" | it is the draw: `DrawIndexedWithMaterial` (state blocks per pass + `DrawIndexedPrimitive`) |
| `functions.tsv` | `CRenderDevice::DrawMeshBatchBlended` 0x4E9A50 "clipped 2D quad / sprite batch", `CRenderDevice::DrawTrianglesTransformed` 0x4EA4A0 | `DrawMeshBatchBlended` (the two-texture wounds pass of a figure) and `DrawTrianglesTransformed` (plain xyz triangles: shadow receiver, prints, arrows) |
| `functions.tsv` | `CRenderScene::GetVertexData / Ex` 0x4F3C60 / 0x4F42D0 "copy vertex data of a named entry" | they draw a part (`DrawMesh / DrawMeshBlended`) |
| `functions.tsv`, `findings.md` | "NewFigureInstance 0xB0 bytes figure instance", `FindNearestFigure` "nearest in a float key" | the 0xB0 object is a `CRenderScene`; the search is an exact match (1e-5) on the complection: the per-build mesh cache |
| `functions.tsv` | `CViewFrustum::CullBox` "transform a box ... by the current matrix stack (+0x24, depth +0x28)" | `this` is the `CD3DLibrary` render context `g_0x7AF068`; stack 2 is clip space; the record is a `BoundsRecord` {flags, centre, radius, min, max} |
| `structs.tsv` | `CMapObject +0xC4 morphScale "x / height / y scale factors"` | the three complection coefficients (s, d, h) of `CObject3D::SetMorphParams`; the field is CObject3D's; buffs change them by 0.4 and the mesh is re-blended from the 8 corners, nothing is scaled |
| `findings.md` 0x50A000 | "CObject3D +0xc4..+0xcc are NOT scale but the 3 morph parameters" (right) but "the .adb entry: +0x20/+0x24/+0x28 model lerp" | the model lerp floats are the **.adb header's** three floats (file +0x20..+0x28, read through the entry's base), not fields of the entry (whose +0x20 is the last frame) |
| `adb-format.md` | header `f32[3] ?` | the root-position / model-offset scale at height 0, the reference, at height 1 (`GetModelLerp` 0x518D30) |
| `figure-format.md` | header `unknown2` "render flags: 17..25 ... probably the render flags (blending, two-sided)" | the **material kind** looked up with `CWorldClient::FindMaterial(kind)` (`AttachPart` 0x51B050); `textureNumber` is the texture kind for `CWorldClient::FindTexture` |
| `figure-format.md` | "`.fig` header 36 bytes" | 40 bytes (10 dwords); the bounds start at 0x28 and the vertex blocks at 0x168 (checked on vanilla files) |
| [notes/renderer-init.md](notes/renderer-init.md) | "CRenderDevice ... pick the HW/SW device" | only `IID_IDirect3DHALDevice` is accepted (the TnL HAL is skipped, a software device never) |
| `shadows.md` (older section) | "`g_0x7AF230..238` sun vector" | confirmed zero (`StaticInit_SunDirFallback` 0x51A2A0): the light vector is built from the light manager and the sun object |
| `functions.tsv` | `CStateBlockSet::Record / Capture / CRenderBatch::*` | the "default effects" (9 render-state sets compiled into D3D state blocks) registered by id; see 2.4 |
| `renderer.md` 3.5 step 5 (deep read 2026-11-06) | "flag 1 -> screen rect (`Mesh_ComputeBounds2D_B`)", "flag 8 -> `SPECULARENABLE` around the call" | the unclipped path uses `Mesh_ComputeBounds2D_C` 0x4E8900 (B only after clipping); `DrawMeshBatch` never reads flag 8: `CRenderScene::DrawMesh / DrawMesh2` toggle SPECULARENABLE themselves |
| `renderer.md` 2.4 (deep read 2026-11-06) | `DrawIndexedWithMaterial`: "per pass ... the stage records bound ..., then ALPHABLENDENABLE / SRCBLEND / DESTBLEND restored" | only a multi-pass effect saves and restores the three states; a one-pass material sets ALPHABLENDENABLE from its blend byte and leaves it; passes after the first bind one stage record to stage 0 |
| `renderer.md` 2.6, `functions.tsv` / decompile header of 0x4EA4A0 | `DrawTrianglesTransformed` takes "plain xyz" positions | `VertexSoABlock`s with a block count (4 vertices per block; `DrawArrow3D` passes 2 blocks); no bounds = always the clip path |
| `renderer.md` 2.5 | `CDDSurface::LoadPicture` "converts an 8888 picture into any of them (`PixelFormat_PackRGBA`)" | it makes a primary-format offscreen surface: 32 bit row copy, 16 bit through the `2DintMMX.dll` blitter, 24 bit refused; used only for the soft-cursor frames and the 2D UI blit surfaces |
| `functions.tsv`, `flows.md`, `modules.md` | `CEffectObj::UpdateParticles / _Alt` 0x4E4240 / 0x4E4C80 "per-frame update of an effect's particles from object transform" | the `CWeather` (`CWorldClient +0x6F4`) rain and snow renderers (3.7): drops regenerated every frame from a hashed 81 x 81 grid around the camera, drawn straight with `DrawIndexedPrimitive` |
| `functions.tsv` (`RenderShadow` 0x51CE60), `docs/shadows.md` item 1 | "recomputed every frame for units, every ~8 frames for static objects (age rule)" | recomputed only when the object is dynamic (flag 0x200 clear), its lighting cache was invalidated (`(flags & 0x600) == 0x200`) or the specific's flag 8 is set (after a real relight); no frame-count rule (3.6) |
| `renderer.md` 3.4 step 6 | "the union rect -> owner `+0x100`" every draw | only when a rect pointer is passed: `CMapObject` slot 23 (levers, units); slot 22 (buildings, trees, the rest) passes none. `+0xEC` is `timeGetTime()` and is written, with specific flag 8, only after a real relight |
| `functions.tsv` (`Mesh_ComputeBounds2D_C` 0x4E8900) | "projected 32-byte vertices" | the 16-byte transformed positions {x, y, z, rhw} of `g_0x7AEE10` |
| `structs.tsv` `CWeather` | `+0x48 / +0x5C / +0x80` "MFC map", `+0x1C` "refcounted object" | MFC arrays: outcodes (data `+0x4C`), texture columns (`+0x60`), indices (`+0x84`); `+0x1C` = the RainSnow texture holder; `CRenderDevice +0x158` = the per-vertex fog switch [V, 2.2 slot 35] |
| `renderer.md` 3.5 step 3 (deep read 2026-11-06, ren-b) | "`+0x148` = ambient << 24" | the specular array is the **edge-fade alpha argument** << 24 (unless material flag 0x10); the colour triple given to vt[40] is the material's `+0x50..+0x58`; the "crown" rule needs `FloraSpecialLight` (AppSettings `+0xB8`, default 1) and an exact name match |
| `renderer.md` 3.5 step 6 | flag 0x40 after every draw | a scene-less part in `RenderLit` gets flag 0x40 only when an out RECT is passed; scene parts and `Render` set it whenever not culled |
| `renderer.md` 4.5 (ren-a), `modules.md` / `functions.tsv` (0x44A2A0) | `Material_ParseName` parts are "upper-cased" and compared with "upper-case strings" | they are **lower-cased**: `CString::MakeUpper` 0x700EFE is really `MakeLower` (it calls 0x6EC8A8 = `_mbslwr`, LCMAP_LOWERCASE 0x100) and `MakeLower` 0x700EEC is `MakeUpper`; the 25 strings are lower-case (table in 4.5). Every one of the 35 "MakeUpper" callers lower-cases |
| `renderer.md` 1 / 3.3, `figure-format.md` (`.fig` components) | components `{normalIdx, vertexIdx, uvIdx}` | `DrawMeshBatch` reads [0] as the position index and [1] as the colour (= normal) index; in the 89 sampled files both are equal, so the swap never shows |
| `renderer.md` 3.3 | `LoadFig8` copies uvs, components, morph components, indices into the own arrays and calls `BindRawBuffers` | only the blended vertices and the normals are copied; the other four draw pointers point into the loaded file data; `BindRawBuffers` is not called (the CI3DFigure loaders 0x5A2500 / 0x5A3800 do copy everything) |
| `renderer.md` 6, `functions.tsv` (0x4F9FD0 / 0x4FA670 / 0x4F3800) | `BuildFigureMeshB / C` "duplicate the two builders ... write into the scene entry"; `GetEntryValue` "the dword at entry[index]" | they re-blend only the vertex blocks of an existing part and `CRenderScene::ReplaceVertices` 0x4F3800 copies them over its range (the in-place re-morph of `GetOrCreateFigure` when the scene refcount < 3) |
| `functions.tsv` (0x5A3800) | `CI3DFigure::BuildMorphed` "vertices / normals / bones from the 8 corners" | the UI-figure loader of the **old 6-corner** format (slot 21), copying every array |
| `functions.tsv` (0x59F8F0 / 0x59F710) | `CFigure::ReadParts` "reads the part tree", `CollectParts` "builds temporary lists" | slot 17 `ReadFromStream` / slot 16 `WriteToStream`: one figure's mesh, bounds and header words through the stream's Read / Write |
| `functions.tsv` (0x59FDF0) | `AccumulateWorldBounds` "skipped for figures farther than 1e9" | skipped when the local position's squared length exceeds 1e8 |
| `renderer.md` 2.4, `functions.tsv` (0x500B70) | "MIPFILTER 18 = LINEAR when Mipmapping" | MIPFILTER = 2 = **D3DTFP_POINT** (nearest mip level) when Mipmapping, else 1 NONE; Filtering 1 and 2 are the same (byte read 0x5011D4..) |
| `renderer.md` 2.2 slot 4 | `SetProjection` gets "the projection with row 0 columns 1..3 from the viewport" | the plain transpose of P (stack 6's top); the start-up P has a fixed 4:3 aspect |
| `renderer.md` 2.1 step 4 | the default sun "is registered (`SetSunLight` 0x500800)" | `InitRenderer` stores it in `+0x1C` directly; pipeline vt[2] is not called there (RenderLit calls vt[2] per lit part) |
| `functions.tsv` (0x503A40), `flows.md` | `DrawArrow3D` "a debug arrow ... of 18 line-list indices" | the `SelectionType` 1 selection marker, 6 triangles (a triangle list) |
| `functions.tsv` (0x6FD026 / 0x6FD060) | `pow` / "pow(x, y) core" | `_hypot` / `_hypothlp` (the CRT operation code passed is 0x18 = OP_HYPOT; pow is 0x1D) |
| `functions.tsv` (0x5ACE80) | `Menus_GetNewGameRect` reads "the MainMenu / NewGame rect" | `Menus_LoadRects`: 11 main / escape menu button rects from `menus.reg` into `g_0x7C8048` |
| this page 3.6 Stun | `SetMaterialsEmissiveByHour` pulses the emissive `+0x40` | `+0x40` is the specular red of the material's D3DMATERIAL7 block (emissive is `+0x50`); the pulse is 0.2..0.7 with green / blue 0. Open: the colour push / pop and `RenderLit` treat `+0x50` as the part's base colour, so the custom light kernel may use the emissive slot as a colour multiplier |
| `functions.tsv` (0x505CB0) | `AnimNodeOld_ReadFromData` "+0xe4 / +0xec two doubles rounded to int64" | a raw 16-byte copy of the rest rotation quaternion (the FPU qword-copy idiom) |
| `structs.tsv` `EffectRecord` | `+0x8` "vector<EffectPassRecord>", `+0x14` passCount | `+0x8` = the vector of state-block handles (one per pass), `+0x14` = stages bound by the first pass |
| `figure-format.md` (older format table) | bounds "244 B" at 8, count at 0xF8 | 240 bytes (3 x 0x48 corner groups + 6 radius floats = 0xF0); 8 + 0xF0 = 0xF8 |
| this page 2.2 (slots 5, 9, 14, 35) and 6 | `SetFog(density, farClip)` [I]; vt[9] "never returns 0", vt[14] returns 0 / 1 / 2; slot 35 "almost certainly fog" | `SetFog(start, end)`; vt[9] returns 0 after projecting to the screen itself; vt[14] always 0; slot 35 is the vertex fog (DLL reverse 2026-11-07, 2.2a) |
| this page 3.6 Stun (2026-11-06) | "the stun glow is a red specular pulse" | the specular term is written but the game's lighting kernel never reads it: probably no visible pulse [I, live row]. The live check then showed no visible pulse [V live 2026-11-06: the red / green ratio of a stunned hero did not change] |
| `functions.tsv` (0x4F8D10 / 0x4F93E0) | `CViewFrustum::BuildCornerRays / Ex` "frustum corner vectors" | `LightParams_ReadMorphed6 / 8`: a light record (vector, scalar, two vectors) interpolated from 6-corner (older format) or 8-corner ('FIG', trilinear) complection samples; dead (only the dead 0x4F8CB0 calls them) [V, T7 g08] |
| `functions.tsv` (0x4F2D40 / 0x4F2E40 / 0x4F7080 / 0x4F7020 / 0x4FAAA0) | `CRenderScene::~body` / `Clear`, `CRenderManager::FindOrAdd` / `ClearNamedMap`, `CRenderScene::EstimateAllTriangles` | `CRenderScene_Base::dtor` / `CRenderScene::dtor`; `CRenderManager::FindOrCreateSceneFromLink` (slot 4: name + complection match, else `CreateSceneFromLink`; slot 3 is `FindOrCreateScene` 0x4F7150) / `ClearScenes` (slot 5); `CRenderManager::EstimateAllTriangles` (slot 2) [V, T7 g07 / g08] |
| `functions.tsv` (0x500480 / 0x5007C0 / 0x50434F) | `CPoolFlag::~body`, `RcObj_Set1C`, `I3DFigureImpl::DrawRect2D_part2` | `I3DFigure::dtor`, `I3DFigureImpl::AttachSunLight` (this row said `I3DFigureImpl::SetSunLight`, which is 0x500800; functions.tsv names 0x5007C0 `AttachSunLight`); 0x50434F is not a function (mid-instruction inside `DrawRect2D` 0x5041F0, whose body runs to 0x5045B7) [V, T7 g08] |
| this page, the short version (item 2) | stack 1 = "viewport * world * projection", stack 2 = "world * projection" | W is not a world matrix: it is the y flip of stack 7 (`Mat4_FlipY`, 2.3) |
| this page 2.1, `SetupCamera` | "identity W" | W is the y flip of `Mat4_FlipY` 0x4F1330 (2.3: the table gives W = diag(1, -1, 1) after `InitRenderer` and after `SetupCamera`) |
| this page 1, colours | the specular dword carries "edge fade, ambient alpha" | the edge-fade alpha (3.5 step 3, corrected by ren-b) and the vertex fog (2.2a); no ambient value |
| this page 3.4 step 1 | `CAnimationSystem2::Update` "(3.6)" | it is described in 4.3 |
| this page 3.2, complection quantisation | "whether the option is ever on is a [live] check" | settled: `AutomaticQuantization` was 0 in the running game (live 2026-11-07) |
| this page 3.6, colour push / pop | `SaveRestoreMaterialColors` pushes "the diffuse `+0x50..+0x5C`" | by the CMaterial layout of 3.6, `+0x50` is the emissive slot (`+0x20` is the diffuse); see section 6 |
| this page 2.6, `DrawParticleQuads` (before 2026-11-06) | the sort direction | descending, far quads first (back to front) [V, corrected 2026-11-06] |
| this page 3.6, the shadow (before 2026-11-06) | a light vector that points up casts the shadow upward | `Shadow_BuildLightProjectionMatrix` 0x4F1440 projects onto the ground plane, so the shadow lies on the ground, mirrored to the light's side [V, corrected 2026-11-06] |
| this page 3.7 (before the live check of 2026-11-06) | who writes the diffuse / specular dwords of the weather vertices | `CVertexScratch::Reserve` 0x4E3C20, once, when the buffer grows [V, corrected live 2026-11-06] |

## 8. Function index (one line each; full purposes in `functions.tsv`)

**Device** — 0x4EDD70 CDXDirectDraw ctor; 0x4EEE30 CreateSurfaces; 0x4EE5D0 FindHw3dDriver; 0x4EE760 EnumDriverModes; 0x4EEA90 CreateDriver;
0x4EEBC0 SetDisplayMode; 0x4EECF0 SetCooperativeLevel; 0x4EE330 ~CDXDirectDraw; 0x4ED610 DDraw_EnumDriversCallback_Add; 0x4ED820
D3D_EnumDevicesCallback_Add; 0x4E5E50 CRenderDevice ctor; 0x4E68A0 ~CRenderDevice; 0x4E6C30 CreateZBuffer; 0x4E6BC0 FindZBufferFormat; 0x4E6EE0
EnumTextureFormats; 0x4E7C40 FindTextureFormat; 0x4E72A0 CreateVertexBuffer (dead); 0x4E7700 CVertexBuffer ctor (dead); 0x4E7820
ReserveBatchVertices_Stub; 0x4E7840 / 0x4E7A40 FlushVertexBuffer / 2 (no-ops); 0x4E7E00 AppendBatchIndices (dead); 0x4E9010 DrawMeshBatch;
0x4E9A50 DrawMeshBatchBlended; 0x4EA4A0 DrawTrianglesTransformed; 0x4EB550 DrawIndexedWithMaterial; 0x4EB370 DrawIndexedTwoPassBlend; 0x503680
DrawIndexedPrimitive; 0x502A20 DrawIndexedTriangles (device); 0x4EB170 SetMaterial; 0x4EB1D0 SetTextureByDesc; 0x4EB300 SetTextureStage; 0x4EBAF0
SetTextureFromObject; 0x4E7FB0 / 0x4E86B0 / 0x4E8900 Mesh_ComputeBounds2D_A / B / C; 0x4EDAA0 PixelFormat_FromDDPF; 0x4EDC00 / 0x4EDC70
PixelFormat_PackRGBA / UnpackRGBA; 0x4EF7B0 CDXDirectDrawSurface ctor; 0x4EFA60 CreateDDSurface; 0x4EF690 CDDSurface ctor; 0x4F0060 LoadPicture;
0x4EFC60 CreateFromPicture; 0x4EF510 CreateClipper; 0x4EF610 Blit.

**Weather** — 0x4E5680 CEffectSoundObj::Update (the CWeather frame step); 0x4E4240 / 0x4E4C80 CWeather::DrawRain / DrawSnow (were
CEffectObj::UpdateParticles / _Alt); 0x4E3FC0 CWeatherSound::SetRain; 0x4E3C20 CVertexScratch::Reserve.

**3ds import / export (dead)** — 0x446C10 CFakeUnit::LoadModelFromScene; 0x44B980 Scene3ds_CorrectMappings; 0x44A2A0 Material_ParseName;
0x44C4A0 Scene3ds_WeldVertices; 0x448A40 Scene3ds_ResolveNodesAMF; 0x44E3B0 Scene3ds_BuildSoAVertices; 0x44DCF0 Scene3ds_ComputeNormals;
0x44CFF0 Scene3ds_BuildIndexedComponents; 0x449240 Scene3ds_BuildAnimTree; 0x4492F0 Scene3ds_FillAnimNode; 0x44EB60
AnimNode_MakeRelativeToParent; 0x44B060 / 0x44A7B0 AnimNode_WriteAniAstFiles / WriteAniAst. Shadow prism: 0x4D8000 ShadowProjector::Build.

**Context / renderer** — 0x4F0B90 CD3DLibrary::Load; 0x4F0E10 ~CD3DLibrary; 0x4D9B80 MatrixStack_Push; 0x51C110 MatrixStack_Pop; 0x4D9880
Matrix4_Mul; 0x4F0E80 Mat4_Perspective; 0x4F1370 Mat4_Viewport; 0x4F1330 Mat4_FlipY (was Mat4_Identity); 0x4F13F0 Mat4_Translation; 0x501980 Matrix4_Transpose;
0x4F16A0 CullBox; 0x4F2650 / 0x4F29F0 TransformForDraw / 2; 0x4F1440 Shadow_BuildLightProjectionMatrix; 0x500A70 I3DFigureImpl::Ctor; 0x500AC0
dtor; 0x500540 LoadLibraries; 0x500B70 InitRenderer; 0x5015A0 SetupCamera; 0x503F40 BeginFrame; 0x5040A0 EndFrame; 0x501A40 Clear; 0x501AB0
SetFogColor; 0x504A40 GetFogRGB; 0x500740 SetAmbientColor; 0x500800 SetSunLight; 0x5006E0 ReleaseSunLight; 0x501AF0 SetTexture; 0x501C60
SetAlphaBlendModes; 0x501BB0 DrawIndexedTriangles; 0x501D00 DrawFigure; 0x501D40 DrawFigureLit; 0x501D90 DrawTexturedPolyline; 0x502CA0
DrawParticleQuads; 0x503A40 DrawArrow3D; 0x5041F0 DrawRect2D; 0x5045D0 DrawPolyline2D; 0x504860 DrawSprite; 0x504A60 SetGamma; 0x504780
RestoreSurfaces; 0x5019D0 GetStackTop; 0x4FCA60 CStateBlockSet ctor; 0x4FCE90 BuildDefaultEffect; 0x4FD2A0 RegisterEffect; 0x4FD9D0
DeleteEffects; 0x4FDB00 EraseEffect; 0x4FDB50 FindEffect; 0x4FDBA0 GetDefaultEffectHandle; 0x4FDBC0 GetEffectRecords; 0x4FDD80 GetDefaultEffectRecords.

**Render manager / scene** — 0x4F68C0 CRenderManager ctor; 0x4F6D30 OpenResourceFile; 0x4FAB00 GetModel; 0x4F7B10 CreateScene; 0x4F77C0
CreateSceneFromLink; 0x4F7150 FindOrCreateScene; 0x4F75E0 GetOrCreateFigure; 0x4F7480 LoadFigure; 0x4F7D20 LoadFigFile; 0x4F7370 StlString_CtorCopy3 (was MakeFigureName);
0x4F7F00 BuildFigureMesh; 0x4F87D0 BuildFigureMeshOld; 0x4F9FD0 / 0x4FA670 ReblendFigureVertices / Old (were BuildFigureMeshB / C); 0x4F7E70 LoadAnimatedPicture; 0x4F2C00
CRenderScene ctor; 0x4F30F0 AddMesh; 0x4F3C60 DrawMesh; 0x4F3FA0 DrawMesh2; 0x4F42D0 DrawMeshBlended; 0x4F4150 DrawMeshBlended2; 0x4F3780
GetMeshRange; 0x4F3800 ReplaceVertices (was GetEntryValue); 0x4F3040 HasMesh; 0x4F3530 RemoveMesh; 0x4F45E0 RecomputeScreenRect; 0x4F4680 MorphAndProjectEntry;
0x4F4850 RasterizeEntry2D; 0x4F4B50 EstimateTriangles; 0x4F4B90 CRenderScene_EntryMap_FindOrCreate (was FindOrCreateEntry); 0x4F4CE0 CRenderScene_EntryArray_Add (was AddEntry); 0x4F3870 / 0x4F3AD0 AddQuads / Ex (UI
quads); 0x5A9A50 FigureModel ctor; 0x5A9C90 FigureModel::Destroy; 0x5A9EF0 GetAnimationResource.

**CFigure** — 0x5AABC0 ctor; 0x59F030 dtor; 0x59F210 Init; 0x59F2B0 Done; 0x5A6C70 InitMesh; 0x5A6C80 DoneMesh; 0x5A4CF0 LoadFigHeader; 0x5A5C70
LoadFig8; 0x5A4D60 LoadFigOld; 0x5A2490 CFigure::Load (slot 19 of CI3DFigure); 0x5A2500 / 0x5A3800 CI3DFigure::LoadFig8 / LoadFigOld (were ParseFIG / BuildMorphed); 0x5A18E0
ReadBoundsHeader; 0x5A1210 ReadBoundsFIG6; 0x5AAE60 / 0x5AB9A0 PartRecord_ReadBoundsFIG8 / 6; 0x5A37C0 ComputeBounds; 0x5A6D40 BindRawBuffers;
0x5A0B10 SetMorphDeltas; 0x5A0CD0 MorphAndProjectVertices; 0x5A0E80 RasterizeSilhouette2D; 0x59FDF0 AccumulateWorldBounds; 0x59F8F0 / 0x59F710 ReadFromStream / WriteToStream (were ReadParts / CollectParts); 0x5ACE80 Menus_LoadRects; 0x59F3F0
SetRotationQuat; 0x59F510 UpdateWorldTransform; 0x59F0F0 CopyFrom; 0x5A4B30 NegateQuats; 0x59F3D0 SetOwner; 0x59F390 BindClientSpecific; 0x453440
GetName; 0x5A7010 CFigureClientSpecific ctor; 0x5A70E0 Init; 0x5A7640 Render; 0x5A7A70 RenderLit; 0x5A7160 AnimateTextureFrame; 0x5A7290
DrawBoundsDebug; 0x5A9310 DrawProjected64; 0x5A8B00 / 0x5A8E60 / 0x5A8FB0 ComputeScreenRect / 2 / 3; 0x5E6C60 CI3DFigure::Init; 0x5E6D90
CI3DFigure::Draw; 0x5AA070 CFigureManager ctor; 0x5AA5F0 GetModel; 0x5AA8E0 CreateByKind; 0x5AAE00 RegisterInstant; 0x5AC2B0 CreatePart;
0x5AC2F0 AttachPart; 0x5AC010 LoadPartBounds; 0x5AC1A0 LoadStandaloneFigure; 0x5AC880 LoadSkeleton; 0x5ACA60 LoadNodeTrack; 0x5ACB80
SetNodeRestOffset; 0x5ACCF0 SetupAnimation.

**Animation** — 0x50A5D0 CAnimationTrack ctor; 0x50A810 / 0x50A8C0 Init / Done; 0x50A960 Reset; 0x50AAF0 LoadFromData; 0x50ACD0 Evaluate;
0x50AF40 CAnimationNode ctor; 0x50B370 / 0x50B510 Init / Done; 0x50B8C0 Interpolate8; 0x50BC00 Interpolate6; 0x50BF00 RemoveChild; 0x50BFA0
DetachChildren; 0x50C0D0 EnsureTrack; 0x50C100 / 0x50C170 / 0x50C060 SetTrackAnimation / B / C; 0x50C230 UpdateTransform; 0x50C5D0 LoadTrack;
0x50C5F0 CAnimationSystem2 ctor; 0x50C860 / 0x50C8E0 Init / Done; 0x50C990 ReleaseNodes; 0x50C9E0 ResetFields; 0x50CA50 SetAnimation; 0x50CBA0
QueueAnimation; 0x50CC20 FindNodeByName; 0x50CC60 CreateNode; 0x50CD70 AddNode; 0x50D0E0 BindPart; 0x50D2E0 SelectRootNode; 0x50D320
BindSkeleton; 0x50D350 UnbindPart; 0x50D3A0 UnbindAllParts; 0x50D3E0 ApplyTransforms; 0x50D450 Update; 0x50D5A0 ClearQueue; 0x50D600 SetTime;
0x50D7C0 SetMorphParams; 0x50D920 CollectNodeNames; 0x50D950 ResetTracks; 0x50DA10 LoadTracks; 0x518D30 CObject3D::GetModelLerp; 0x5187B0
CObject3D::SetAnimation; 0x518860 ResetAnimation; 0x5352B0 CUnitClientSpecific::SetAnimation (the hand-over, other module).

**CObject3D / CMapObject and specifics** — 0x515BD0 CObject3D ctor; 0x515D70 dtor; 0x515F70 InitFields; 0x516080 DoneFields; 0x516DA0
LoadModel; 0x517110 LoadFigures; 0x517240 CreatePart; 0x5164B0 AddPart; 0x5167E0 RemovePart; 0x5169A0 / 0x516A80 / 0x516920 FindPartByName /
NameStart / TypeId; 0x517700 SetMorphParams; 0x5179E0 BuildFromAnimation; 0x518100 ComputeBoundsFromFigures; 0x518310 ComputeBoundsFromParts;
0x518CA0 GetAnimDb; 0x5190C0 PickAnimDbEntryByMask; 0x519380 PickAnimDbEntryByKey; 0x517500 CMapObject::Activate; 0x50E2D0 CMapObject ctor;
0x50E770 Init; 0x50E9F0 MarkNetDirty; 0x50EA40 / 0x50EA70 PackFull / DeltaNetState; 0x50EAB0 UnpackNetState; 0x50EAF0 WriteNetState; 0x50EC30
ReadNetState; 0x50F1E0 AddBuff; 0x50F2D0 ApplyBuffKinds; 0x50F5B0 ClearBuffs; 0x50F630 HasBuffKind; 0x50F690 GetBuffValue; 0x50E440
ResetMorphParams; 0x50F7A0 / 0x50F900 Read / Write; 0x515820 CMapObjectServer::TickBuffs; 0x510450 CMapObjectClientSpecific ctor; 0x510890
Update; 0x510B80 UpdateBuffEffects; 0x5112A0 UpdateBuffSounds; 0x5114D0 BuffSound_Start; 0x511830 ObjLight_Create; 0x511A00 SetQuestLight;
0x51AB00 CObject3DClientSpecific ctor; 0x51AEC0 / 0x51AF70 Init / Done; 0x51B050 AttachPart; 0x51B160 / 0x51B210 DetachPart / ByKey; 0x51B2F0
GetOrCreateTextureSet; 0x51B470 GetOrCreateMaterial; 0x51B5B0 FindMaterial; 0x51B630 ReplaceTexture; 0x51B7E0 Draw; 0x51C130 / 0x51C160 /
0x51C1D0 HitTestPoint / Parts / Rect; 0x51C250 SetTextureNames; 0x51C3D0 CreateWoundsTexture; 0x51C920 ReleaseWoundsTexture; 0x51C970
RegisterMaterials; 0x51C9F0 SaveRestoreMaterialColors; 0x51CB30 RebuildMaterials; 0x51CC20 / 0x51CCA0 SetMaterialsAlphaByHour / Opaque;
0x51CCD0 / 0x51CD60 SetMaterialsStunPulse (was SetMaterialsEmissiveByHour) / ClearMaterialsEmissive; 0x51CE60 RenderShadow; 0x51E200 IsShadowEnabled; 0x51E280
ResetShadowBuffers; 0x51E300 IsShadowVisible; 0x51AD20 GetScale.
