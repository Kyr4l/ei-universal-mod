# The UI framework, input, camera and the application shell in game.exe

This page describes how game.exe runs its window and its user interface. It covers:

- the application shell: `main`, the window procedure, the frame loop, the settings, `map.txt` and the text manager (section 2);
- input: the key bindings, the mouse, the software cursor, the camera controllers and the camera `CCamera` (section 3);
- the screen manager `CInterface`: the screen stack, the draw order, the message log and the console (section 4);
- the widget framework: widgets, windows, events, quads, text surfaces, buttons, 3D previews and the item info panels
  (section 5).

It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`. These ranges were read:

- 0x456000-0x461000: the application.
- 0x461000-0x463000: the key bindings.
- 0x40C000-0x411000: `CCamera`.
- 0x5E2000-0x602000: the message log, the console, the cursor, the camera controllers, `CInterface` and the widgets.

The screens themselves (0x602000-0x65F000: dialog, camp, main menu, save / load, lobby, options, tutorial, battle HUD, scroll
bars, edit controls) are described in [ui-screens.md](ui-screens.md). This page names them only where the framework calls them.
Every function of this page is a row of `functions.tsv`, every structure field a row of `structs.tsv`.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). **[?]** also marks a question that is
not resolved. Addresses are virtual addresses (VAs) in game.exe. Offsets are in bytes. "UI units" are the units of the virtual
800x600 space that every screen is laid out in.

## How to re-implement it (short version)

1. **One window, one loop.** `main` 0x456440 registers the window class `EIGAME`. It creates a `WS_POPUP | WS_VISIBLE` window
   of the configured resolution at (0, 0). The window has no border, also in windowed mode. Then `main` runs a PeekMessage
   loop. When no message is waiting, it runs one *frame*: the net tick, the fixed 55 ms server and client ticks (with the
   accumulators `g_0x79BC64` / `g_0x79BC68`), the camera, the pending screen changes, then render and present. Every message
   goes to `App_HandleInputMessage` 0x457970, which passes it to `CInterface`.
2. **Settings live in the registry.** `AppSettings::ReadFromRegistry` 0x45B210 reads them from
   `HKCU\Software\Nival Interactive\EvilIslands` into the 0x26C-byte global `g_0x79BC70`. They are written back at exit. An ini
   reader and writer exist, but nothing calls them.
3. **Input comes from Win32 messages**, not from DirectInput. A key arrives as `WM_KEYDOWN`. Its *scancode*
   (`lParam >> 16 & 0x1FF`) is looked up in the scancode -> action table `g_0x79BF70[0x200]`, which is filled from
   `keyboard.ini`. The mouse position comes from the messages or from `GetCursorPos`. DirectInput gives only the *relative*
   mouse motion for the drag-look (`DInputMouse::GetState` 0x65ECB0, `g_0x7C7C60/64`).
4. **The cursor is drawn in software** (`CSoftCursor` 0x5E4E00-0x5E67B0, global `g_0x7C7BD8`). It has 25 `.mmp` frame strips
   and a 125 ms animation step. `App_RenderFrame` composes it into the back buffer with an AND mask. With
   `FPSIndependentCursor`, a thread also repaints it on the *front* buffer every 41 ms.
5. **The UI is 3D geometry inside the scene.** Every window is a `CObject3D` (`CUIWidget`, 0x148 bytes). It owns `CI3DFigure`
   quads, placed at a depth z by `x -> (x / 400 - 1) * tan(fov/2) * z` (`CObject3D::SetScreenPos2D` 0x5E6FA0, fov = pi/3.5). It
   also owns GDI text surfaces (`CUIBlitSurface`, blitted after the 3D pass), hit regions (`UIButton`) and animated figures.
   Screens are `CUIWindow`s (child windows plus event handlers). They sit on a stack owned by `CInterface` (`g_0x7C7D50`).
6. **Events.** `CInterface` sends every mouse or key event to the capture handler (`+0xC`), or else to the top screen's
   `IUIEvents` sub-object at `this + 0x94` (13 slots). `CUIWindow::Dispatch_*` (0x601110..) offers the event first to the event
   handlers (camera controllers, click handlers). Then it offers it to every enabled child whose rect contains the point. It
   stops at the first one that sets its `handled` byte (`+0x9C`).
7. **The camera** (`CCamera` 0x40C8B0, global `g_0x79B2A8`) is a model with a target, a yaw quaternion, a pitch and a
   distance. `CCamera::Update` 0x40FB30 eases it every tick (dt in 55 ms ticks). The controllers only set velocities and
   inputs. `.cam` files hold 0x24-byte keyframes `{time, pos, quat}`, played by `PlayCamFile` 0x40EFB0.

## 1. Conventions

| Thing | Value |
|---|---|
| UI space | 800 x 600 virtual pixels; `UiScale::ScaleRect` 0x5F7CA0 `x * screenW / 800`, `y * screenH / 600` (integer); `UnscalePoint` 0x5F7E00 the inverse; screen size = `CInterface +0 / +4` (primary surface description, `Init` 0x5F4990) [V] |
| UI -> 3D | `CObject3D::SetScreenPos2D(x, y, z)` 0x5E6FA0: `pos = ((x/400 - 1) * k * z, (y/400 - 0.75) * k * z, z)`, with `k = 0.48157462 = tan(pi/7)` = tan(fov/2). A quad built by `UIQuadMesh::InitRect` gets the uniform scale `z * k * scale / 400`, so `scale` UI units = one vertex unit. 800 UI units span the whole view at any depth [V]. y grows downwards on screen [V live: the camp's item figures at UI y ~ 490 are drawn at the bottom]. The 3DfpFPU screen step maps +y upwards, so the flip is in the view or projection of the UI pass: it is W of matrix stack 7, `Mat4_FlipY` 0x4F1330 = diag(1, -1, 1) [V] (renderer.md 2.3; with EIStarter's WideScreen patch W[0] = (4/3) / aspect) |
| depths used | 7.8 / 7.9 / 8.0 for the camp frame layers (`UIFrameWidget::BuildFrameMesh` 0x5F2A90), 10 for most quads. A smaller z is in front [V] |
| texture uv | Pixel coordinates of a 256 px texture: `u = px / 256`, `v = 1 - py / 256`. Then every uv is shifted by `+1/512, -1/512` (= +0.5 texel on both pixel coordinates). This is texel-centre sampling, not an inset towards the centre. Every builder does it (5.5) [V] |
| colours | Text uses GDI `COLORREF` BGR (`0xA7D7E4` = light yellow, `0xFFFFFF` white, `0x00FF00` green). In a message log line, `'^N'` is a colour escape: N bit0 blue, bit1 green, bit2 red (`^7` white, `^4` red, `^2` green, `^1` blue, `^6` yellow) (`CUIMessageLog::AddMessage` 0x5E2A30) [V] |
| fonts | `CInterface +0x70 / +0x74 / +0x78` = Times New Roman at `size * 0x68 / 0x70 / 0x90`. The size comes from a 75 pt probe, so the fonts scale with the screen width (4.1). `MeasureText` 0x5F8340 returns UI units. The console uses Courier New 9 pt [V] |
| time | `timeGetTime()` ms everywhere in the UI; game ticks `g_0x78FF34` ms (55 normal, 27 at x2); `CCamera::Update` dt = ms * 0.0181818 = ticks [V] |
| widget rects | `CUIWidget +0xD8` int[4] in UI units; `PointInside` 0x5FFD30 unscales the screen point first [V] |
| key events | `OnKeyDown(vk, repeat, flags)`: `flags & 0x1FF` = scancode (bit 8 extended), `flags & 0x4000` = autorepeat [V] |

## 2. The application shell (0x456000-0x461000)

### 2.1 `main` (WinMain, 0x456440): the start-up steps in order [V]

1. `res\sysmsg.txt` is read and split at `\n`. With no file, or with fewer than 3 lines, the three English defaults are used
   (the prompts "DirectX 7 missing", "low disk space" and "insert CD 2").
2. `App_ProbeDirectX` 0x45E310 returns a level code: 0x100 (IDirectDraw2) .. 0x700 (IDirectDraw7), 0x800 (D3D8 present). Below
   0x700, `main` shows `MessageBox(line 1, "CRITICAL ERROR", MB_ICONEXCLAMATION)` and returns 0xDEAD.
3. `FactoryMap_Register` 0x458570 registers the save-object factories: 1 = `CGSPlayer_New` 0x457850, 2 = `NamedParty_New`
   0x457740.
4. The command line is split at spaces. `g_0x79BA1C` defaults to `.\camera.cam`; the three other path globals are emptied.
   - `-moviepath_<dir>` (a prefix match) clears flag 0x20 of `g_0x7AF5C0` and stores dir + `\` in `g_0x79BA0C`.
   - While flag 0x10 of `g_0x7AF5C0` is clear: `-nocam` (case-insensitive) clears flag 8, and a token that **contains** `.cam`
     goes to `g_0x79BA1C`.
   - Otherwise, a token that contains `.scr` goes to `g_0x79BA18`, `.mob` to `g_0x79BA14`, and `.mpr` to `g_0x79BA10`.
   - `-benchmark_<n>` sets `NumberOfFrames` (+0xF0, `g_0x79BD60`) = n and `CreateOutputInfo` (+0xEC, `g_0x79BD5C`) = 1.
   - `-devicetarget_<n>` sets `DrawingTarget` (+0x2C).
   - These three settings are written **before** `ReadFromRegistry`. That function uses the field only as the default, so an
     existing registry value overrides them. The value always exists after the first run, because `WriteToRegistry` stores
     all values [V; V live: started with `-devicetarget_1` while the registry held DrawingTarget 0, `g_0x79BC9C` was 0].
5. `LoadString` 0x65 gives the title "Evil Islands" (`g_0x79BB24`), 0x66 the class "EIGAME" (`g_0x79BA24`). `RegisterClassEx`
   uses the style `CS_DBLCLKS`, icon 0x69, **no cursor, no background brush**, and the window procedure `App_WndProc` 0x457D40.
   `FindWindow(class, title)` looks for a running instance. If there is one, it is brought to the front (restored when it is
   iconic, and only when it is not already the foreground thread), and this instance calls `_exit(-1)`.
6. `g_0x7AF450 = "Software\Nival Interactive\EvilIslands"`. Then, in order: `World_InitWorkDir` 0x55EA10 (the work dir = the
   current dir + `\`); `AiInfo_Load config\ai.reg`; `AppSettings::ReadFromRegistry`; `_set_new_handler(0x455A30)`
   (`App_OutOfMemoryHandler`); `CWorldClient::Init` / `CWorldServer::Init`; `CCamera::InitFromSettings` 0x40D0A0 (the
   settings, `NearClipDistance`, `FarClipDistance`, fov pi/3.5); `CWorldClient::SetCamera(g_0x79B2A8)`.
7. The disk checks:
   - The free space on the drive of `g_0x7AF460` is read (`GetDiskFreeSpaceExA` when kernel32 exports it, else
     `GetDiskFreeSpaceA`). Below 300 MB (314572800), `main` shows `MessageBox(line 2, "Warning", MB_OKCANCEL)`. Cancel returns
     0xDEAD.
   - When `g_0x7AF460 != g_0x7AF458`, the volume label of the drive of `g_0x7AF458` must equal `CD2_Label` (+0x21C, "EICD2").
     `MessageBox(line 3)` repeats until it does. Cancel returns 0xDEAD.
   - The folders `%ssaves\`, `%smp\` and `%stextures\` are created.
8. The window:
   - The `DInputMouse` object (0x20 bytes, reference counted) is stored in `g_0x79BA08`.
   - **`CreateWindowExA(0, "EIGAME", title, WS_POPUP | WS_VISIBLE (0x84000000), 0, 0, VideoResolution w, h)`** creates the
     window `g_0x79BC28`. On failure `main` returns 0. `ShowWindow(nCmdShow)`, `UpdateWindow` and `SetCursor(0)` follow.
   - The camera eye `g_0x79B2C4` starts at (`CameraDefaultXDeploy`, `CameraDefaultYDeploy`, `CameraDefaultHeight`).
   - The window has no frame in either mode. "Fullscreen" only decides whether the DirectDraw device takes exclusive mode
     (`CDXDirectDraw +0x20 & 1`). So a borderless launcher only needs `FullScreen = 0` and a resolution equal to the desktop.
     um.dll BORDERLESS subclasses this window (`um-dll/um_window.cpp`).
9. The renderer `vt[2](hwnd, settings)` opens the device (`g_0x7AF080`, DirectDraw / D3D7). `IDirectDraw7::GetAvailableVidMem`
   (vt +0x5C) gives the free bytes, and three flags are set:
   - `g_0x784754`: the texture memory (caps 0x1000) is <= 8 MB;
   - `g_0x784753`: the video memory (0x4000) minus the texture memory, when larger, is <= 8 MB. This flag makes the transition
     screenshots 400x300;
   - `g_0x784755`: the non-local memory (AGP, 0x20004000) is <= 8 MB.

   `g_0x784756 = DrawingTarget != 0`. Then `SetGamma(brightness, contrast, gamma)`.
10. Audio, movies and databases:
    - Audio starts only when `Audio` (+0x50) != 0: `CSoundManager::Open(hwnd, 1, -1, 44100, 16)`; the music path
      `CSoundManager::MusicSetPath` 0x6BAE20 (`CMusicSystem::SetTrackPath`) with `(<g_0x7AF460>stream\,
      <g_0x7AF45C>streamsn.reg)`; the listener resources `sfx.res` + `<g_0x7AF458>res\speech.res`;
      `SetMasterVolume(AudioSFX +0x58)`, `SetEffectsVolume(AudioSpeech +0x5C)`, `SetMusicVolume(AudioStreaming +0x54)`;
      Reverse_Stereo -> the sound manager +0x8A4.
    - `Movies_PlayIniList("Start")` 0x458270 reads `config\movie.ini` (the section key `movies`, comma separated) and plays
      each `Movies\<name>` with `Movie_PlayFile` 0x5DB3F0. `Progres.bik` plays through `Movie_PlayIntro` + `Bink_Close`.
    - The databases are loaded from the resources path: perks, quests, units, spells, items (`database.res`), levers, acks,
      prints.
11. Input, cursor, screens and map:
    - `DInputMouse::Create(hwnd, hInstance)`; `CWorldClient::InitClientResources`.
    - `Cursors_Register` 0x5DAEA0. Its kind is 2 when `FPSIndependentCursor` is set, else 1. The "small" argument
      (`sm_cursor_*`) is **always 0**, here and in the re-register of `App_WndProc`, so the 16 px set is never used. The last
      argument, `DrawingTarget == 0`, is handed to every `AddFrame`.
    - **`CInterface::Init(g_0x7C7D50, device)`**.
    - `MapInfo_LoadBoth` 0x45EA00 loads `map.txt` and `map_LMP.txt` into `g_0x79BF00`.
    - `App_LoadMapAndScript` 0x456140 handles the `-mpr/-mob/-scr` arguments. Without a `.mob`, the game starts in the menu
      flow through `Session_ProcessRequest` 0x57C700 (`Game_SessionTick`).
    - `SetGamma` again.
12. The message loop runs (2.3). On `WM_QUIT` the shutdown follows, in order: `CTextureManager::DeleteCachedFiles`
    (`textures\*.mmp`); `CInterface::Destroy` 0x5F4F90 (writes `config\tutorial.ini`, `KeyBindings_Save`);
    `CSoftCursor::Stop`; the mouse is released; `SetGamma(0, 0, 0)`; the renderer `vt[3]`; `AppSettings::WriteToRegistry`
    0x45C560; `CWorldClient::SetCamera(0)`; `CWorldServer::Done`; `CWorldClient::Done`; the old new-handler is restored.
    `main` returns `wParam`.

### 2.2 `App_WndProc` (0x457D40) [V]

| Message | Action |
|---|---|
| `WM_PAINT` | `BeginPaint` / `EndPaint`, only when `GetUpdateRect` asks for it. GDI paints nothing |
| `WM_DESTROY` | `PostQuitMessage` when quitting is allowed (`g_0x784751`, `App_SetQuitAllowed` 0x455F10) |
| `WM_ACTIVATE` | Minimized: `g_0x79BC5D = 1` (the activation changed), `g_0x79BC5C = 0`. `WA_INACTIVE`: the game becomes inactive; `CSoftCursor::SetMode(0)`; `CDXDirectDraw::RestoreDisplayMode` when exclusive; `DInputMouse::Acquire(0)`; `CSoundManager::PauseAll` 0x6B7320 (`CSoundManager::PauseAllSamples`); **`ShowWindow(SW_MINIMIZE)`**, also in windowed mode (this is why um.dll swallows the message). `WA_ACTIVE`: `g_0x79BC5C = 1`; `SW_RESTORE`; `Acquire(1)`; `I3DFigureImpl::RestoreSurfaces` + `Cursors_StopAndRegister` when exclusive; `SetMode(1)`; `ResumeAllSamples`; `CInterface::ResetInputState` |
| `WM_SETCURSOR` | `SetCursor(0)`: the system cursor is never shown |
| `WM_SYSCOMMAND` | `SC_SCREENSAVE` (0xF140) and `SC_MONITORPOWER` (0xF170) return 0 (blocked). Task list, minimize and close log "switch task" |
| `QueryCancelAutoPlay` | Returns 1 (no autoplay for the CD) |

### 2.3 The message loop and one frame (`main` 0x456440, lines after the gamma call) [V]

```
loop:
  while PeekMessage(no remove) finds nothing:
    activation changed (g_0x79BC5D)? inactive: render-globals flag &= ~1, InvalidateRect(NULL); active: (device flag 2:
        IDirectDraw7::RestoreAllSurfaces (vt +0x64) under g_0x7AEE78, HRESULT -> device[2]) flag |= 1, SetCursor(0)
    dt = timeGetTime() - g_0x79B9F8 (ms since the last frame; first frame: 0)
    render-globals inactive  -> World_SetStatScramble(0); frameRendered = 0           (messages then go to App_WndProc only;
                                                     nothing sleeps here, so the minimized game spins this loop [V: no Sleep or wait in the loop])
    else:
      World_SetStatScramble(1)
      CWorldClient::NetObjectIdle -> Lobby_IsAlive ? Lobby_Create : LobbySession_ReleaseActive2
      dt > 0x80000000 (timer wrap) -> 0
      Net_TickAll 0x4122D0                                             (1st call: um-engine mp_speed hooks it)
      dt = min(dt, 5 * g_0x78FF34);  movie capture (g_0x79BC54): dt = 1000 / MovieCapturingFPS
      serverAccum g_0x79BC64 += dt;  not CWorldClient::IsInWorld -> speed g_0x784758 = 1.0
      clientAccum g_0x79BC68 = ftol(clientAccum + dt * g_0x784758) [I: the multiply]; > 0x4000000 -> 0
      repeat:                                                          (server and client ticks interleave)
        serverAccum >= tick: CWorldServer::Tick (0 -> skip to the render), serverAccum -= tick, Net_TickAll
        while clientAccum >= tick and (CWorldClient::PumpNetHasPacketHeader or not IsInWorld):
            CWorldClient::Update (0 -> skip to the render), clientAccum -= tick, CCamera::Update(tick / 55), Net_TickAll
                                                                       (2nd call: mp_ghost hook 0x4573AE)
      until no server tick ran                                         (in a world the client ticks only on a received packet)
      Session_ProcessRequest(g_0x7AFE20) 0x57C700 (handles one pending SessionRequest: zone change, save, menu flow; world-server.md 1)
      g_0x7AFCA8 = clientAccum / tick (the render interpolation fraction) unless paused (g_0x7AF624)
      client speed balance: lag = CWorldClient::PumpNetCountPackets - fraction; speed = lag < 0 ? 2^(0.1 lag) : lag < 1 ? 1 :
            0.9 + 0.1 sqrt(lag); g_0x784758 = clamp(speed, 0.1, 10); 'Client speed ... balance' log when g_0x79BC60
      CCamera::Update once per whole tick of dt (while dt > tick), then once with the remainder (um-engine camera_smooth
            redirects these 3 call sites); together with the per-client-tick call the camera eases about twice per tick of
            real time while a world runs [V live: 229 calls in 10 s of a world = ~18 tick calls + one per frame a second]
      not paused: recording flag 0x10 -> CCamera::RecordKeyframe; playback flag 0x20 -> CCamera::PlayCamFile(tick g_0x7AF61C + fraction)
      frameRendered = 1
      CInterface::ProcessPendingScreens 0x5F57C0      (pops / replaces screens requested during the frame, ticks the top screen)
      App_RenderFrame(g_0x784752 present, 1) 0x458010  (BeginFrame, Render3D, EndFrame, Draw2D, cursor, flip, screenshot capture)
  GetMessage -> 0 = WM_QUIT -> shutdown (2.1 step 12)
  TranslateMessage; frameRendered ? App_HandleInputMessage : App_WndProc
```

The screens are processed and the frame is rendered only on the active branch [V]. An inactive window renders nothing.

`App_RenderFrame` 0x458010 runs only when the window is active (`g_0x79BC5C`) and a screen is open (`g_0x784750`; else it
calls `Sleep(50)`). Its steps:

1. `I3DFigureImpl::BeginFrame`.
2. `CInterface::Render3D` 0x5F5220: the frozen background blit, the top screen's `vt[20] Draw` (the world plus the screen's
   quads), `ScreenFade::Draw`.
3. `EndFrame`.
4. `CInterface::Draw2D` 0x5F5320: the blit surfaces, hover and tooltips, the message bar, the transition capture, the FPS bar,
   the console.
5. `CSoftCursor::Lock / Draw / Unlock`.
6. `CDDSurface::Blit`: the flip ("Can't flip render surface").
7. Movie capture writes `%sshot%.4d.bmp` of the back buffer.

### 2.4 `App_HandleInputMessage` (0x457970) [V]

`CInterface::FlushCloseRequest` runs before and after each message. The messages go to `CInterface` like this:

- `WM_MOUSEMOVE` -> `CInterface::OnMouseMove(keys, x, y)`.
- `0x201/0x202` left down / up, `0x203` left double click, `0x204/0x205` right down / up, `0x206` right double click.
- `WM_MOUSEWHEEL` (delta = HIWORD) and the private message `0xCC54` (a wheel event with delta 0) -> `OnMouseWheel`.
- `WM_KEYDOWN / WM_SYSKEYDOWN` -> `OnKeyDown(vk, repeat, flags)`. The exception is Alt+F4 (`vk 0x73` with bit 29): it calls
  `PostQuitMessage` when quitting is allowed.
- `WM_KEYUP / WM_SYSKEYUP` -> `OnKeyUp`. Alt+Tab re-sends `WM_ACTIVATE`.
- `WM_CHAR` -> `OnChar`.
- Everything else goes to `App_WndProc`.

Mouse coordinates are the client pixels of the message. The screens unscale them to 800x600.

### 2.5 Settings - `AppSettings` (`g_0x79BC70`, 0x26C bytes; every field in `structs.tsv`) [V]

`ReadFromRegistry` 0x45B210 reads the settings from **one subkey per section** of `HKCU\Software\Nival Interactive\EvilIslands`.
The subkey names are the section names of the ctor: `Path Settings`, `General Settings`, `Shadow Settings`, `Terrain Settings`,
`Statistics Output Settings`, `Camera Settings`, `Game Specific Settings`, `Network Settings`. `CWinRegistry::GetDWord`
0x698610 opens `<key>\<section>` for each value. It falls back to the default when the subkey or the value is missing, or when
the value is not 4 bytes. The values are strings, DWORDs or 4-byte binary floats. The default of each value is the current
field, which holds the ctor 0x458870 default. `WriteToRegistry` 0x45C560 writes every value back at exit, so every value
exists after the first run.

Which section holds which value [V]:

- Path: the three paths.
- General: video, audio, `Brightness..Gamma`, `Reverse_Stereo`.
- Shadow: the five `*Shadow`, `LightingFreq` (+0xB4, 10000), `FloraSpecialLight`.
- Terrain: `LOD1` (+0xBC, 40) and `LOD2` (+0xC0, 75), which are the fog start and end (short value names);
  `BorderFogDistance` (32); water waves; dynamic lights; self shadowing; a **second** `LightingFreq` (+0xD4, 1000);
  `ShadowingFreq` (6000); the four `*prints`.
- Statistics: `CreateOutputInfo`, `NumberOfFrames` (-1).
- Camera: every `Camera*` value plus `NearClipDistance` / `FarClipDistance`.
- Game: the rest, from `DefaultWindForce` on.
- Network: `Master_Server_Name`.

Conversions:

- `VideoResolution` "WxH" is split at the first `x` with `atol`. It is written back as `%dx%d`.
- `CameraFlipX/YAxis` is stored as a DWORD bool: non-zero gives the field -1.0, else +1.0.
- `Hero_Light_*` / `Quest_Light_*` R / G / B are DWORDs 0..255 (field = value / 255). The radii are DWORD ints.
- `Difficulty_Level` is copied into +0x250 and +0x254. Only +0x254 is written back.
- `Joystick` is read with the default 0 and always written as 0.

Unused code: `ReadFromIni` 0x459100 / `WriteToIni` 0x45A380 read the same keys from ini sections (`Path Settings`, `General
Settings`, `Terrain Settings`, `Statistics Output Settings`, `Camera Settings`, `Game Specific Settings`, `Shadow Settings`,
`Network Settings`), but **nothing calls them**. `SetDefaults` 0x458DA0 is an older default set (640x480, master server
`a3master.nival.com`). It is not used either.

| Group | Keys (offset in AppSettings) |
|---|---|
| paths | `Work path` +0x20, `Resources path` +0x24, `CD-ROM Path` +0x28, `CD1_Label`..`CD3_Label` +0x218.. (EICD1..3), `DefaultMapName` +0x258, `DefaultStreamingSound` +0x25C, `Master_Server_Name` +0x268 |
| video | `DrawingTarget` +0x2C (0 = hardware), `VideoResolution` "WxH" -> +0x30/+0x34 (800x600), `VideoColorDepthInBits` +0x38 (16), `VideoZBufferDepthInBits` +0x3C, `VideoRefreshRate` +0x40, `FullScreen` +0x44 (1), `Video` +0x4C, `Dithering` +0x60, `Specular` +0x64, `Antialiasing` +0x68, `TextureQuality` +0x6C, `Mipmapping` +0x70, `Filtering` +0x74, `PerspectiveCorrection` +0x78, `ShowParticles` +0x7C, `AutomaticQuantization` +0x84, `MovieCapturingFPS` +0x88 (15), `Brightness` +0x8C, `Contrast` +0x90, `Gamma` +0x94 (floats) |
| audio | `Audio` +0x50, `AudioStreaming` +0x54 (music), `AudioSFX` +0x58 (master), `AudioSpeech` +0x5C (volumes 100), `Reverse_Stereo` +0x98 |
| shadows / lighting | `ShadowQuality` +0x9C, `HeroShadow` +0xA0, `UnitShadow`, `BuildingShadow`, `FloraShadow`, `OtherShadow` +0xB0, `LightingFreq` +0xB4 (10000), `FloraSpecialLight` +0xB8, `EnableSelfShadowing` +0xCC, `EnableDynamicLights` +0xD0, `ShadowingFreq` +0xD8, `ObjectsLightingCoeff` +0x22C, `Hero_Light_R/G/B/Radius` +0x230.., `Quest_Light_*` +0x240.. |
| terrain / effects | `LOD1` +0xBC (40) / `LOD2` +0xC0 (75) fog start / end, `BorderFogDistance` +0xC4 (32), `LightingFreq` (Terrain) +0xD4 (1000), `ShadowingFreq` +0xD8 (6000), `FogNightStartDistance` +0x260 (50), `FogDayStartDistance` +0x264 (90), `EnableWaterWaves` +0xC8, `EnableFootprints` +0xDC, `EnableBloodprints` +0xE0, `EnableFireprints` +0xE4, `EnableBloodprintsRelight` +0xE8, `DefaultWindForce` +0x1E8 (0.4), `DefaultTimeScale` +0x1EC (60) |
| camera | `CameraFlipXAxis` +0xF4, `CameraFlipYAxis` +0xF8, `CameraMinHeight` +0xFC (4), `CameraMaxHeight` +0x100 (100), `CameraDefaultHeight` +0x104 (30), `CameraDefaultXDeploy / YDeploy` +0x108 / +0x10C, `CameraMin/Max/MinLimit/MaxLimit/DefaultDistanceToCarrier` +0x110..+0x120 (4 / 100 / 3 / 80 / 30: soft min / soft max / hard min / hard max / default; the hard max 80 is below the soft max 100, so the zoom stops at 80), `CameraBriefing{Min,Max,MinLimit,MaxLimit}DistanceToCarrier` +0x124..+0x130 (4 / 100 / 3 / 80), `CameraBriefingMin/MaxPitch` +0x134 / +0x138 (30 / 60 deg), `CameraBorderScrollArea` +0x13C (5 px), `CameraFrameSelectionSensetiveArea` +0x140 (20), `CameraTerrainSensetiveArea` +0x144 (10), `CameraDefault{Scroll,Rotate,Pitch,Zoom}{Speed,PowerMouse,PowerKeyboard}` +0x148..+0x174 (1 / 1 / 0.5), `CameraShortcut_%d_{AxisX,AxisY,AxisZ,Angle,Distance,Pitch}` x4 +0x178 (0x18 each), `CameraDefaultMinPitch / MaxPitch` +0x1D8 / +0x1DC (20 / 80 deg), `NearClipDistance` +0x1E0 (2), `FarClipDistance` +0x1E4 (100) |
| game | `Joystick` +0x48 (0), `FPSIndependentCursor` +0x80 (1 = cursor thread), `UseSWCursors` +0x1F0, `SelectionType` +0x1F4, `CornerSize` +0x1F8, `DrawVisibleOnly` +0x1FC, `DrawPath` +0x200, `DrawFlyingHP` +0x204, `ShowTutorial` +0x208 (`g_0x79BE78`), `Autosave` +0x20C, `ToolTip_Time` +0x210 (0.5 s, `g_0x79BE80`), `SwitchFilters` +0x214, `Font_CharSet` +0x224 ("english"), `Keyboard_Layout` +0x228 (0x409; `CInterface::Init` activates that HKL), `Difficulty_Level` +0x254, `CreateOutputInfo` +0xEC, `NumberOfFrames` +0xF0 |

### 2.6 `map.txt` (`MapInfo_Load` 0x45EA20) [V]

`MapInfo_LoadBoth` 0x45EA00 loads `<resources>\map.txt` and then `map_LMP.txt` into `g_0x79BF00`. The second file
**appends** to the first. Each file is walked with `CTextManager::SeekSection(0)` (every `#` line) and `ReadLines(1)` (one line
split into words). The result is a `MapInfo`: allod records of 0x2C bytes at `+4`, zone records of 0x5C bytes at `+0x18`, both
grown like an MFC `CArray`. `MapInfo_Load` returns 0 when the file cannot be opened.

Every `#allod` / `#zone` / `#exit` line appends **one** record. The word after it is a name, not a count [V]:

| Line | Effect |
|---|---|
| `#allod <name>` (>= 2 words) | A new allod record: +0 = name; the first words of the next 5 lines -> +4 .. +0x14; +0x18 = a `CDWordArray` of zone indices |
| `#zone <name> <allod> <kind>` (>= 4 words) | A new zone: +0 name, +4 allod name. The zone index is appended to the first allod whose name matches (case-insensitive). Kind `game` 0 / `edge` 1 / `brief` 2 (+0x28; other words leave it 0). Defaults: weather +0x2C = 1, +0x30 = 0, restrict +0x34 = 0, cage +0x44 = 0. The exit cursor is reset |
| `#res` | Next line `<mpr> <mob>` -> +0xC / +8 |
| `#camera` / `#figure` | Next line, word 1 -> +0x1C / +0x10 |
| `#maps` | Next line: two ints -> +0x20 / +0x24 (`8 6` for zone1). The line after it: `<map picture> <quest picture>` -> +0x18 / +0x14 |
| `#weather` | Next line: `none` 0, `snow` 2, `tornado` 3, anything else 1 (+0x2C) |
| `#sky` | Next line `cave` -> +0x30 = 1, else 0 |
| `#cage` | +0x44 = 1 |
| `#restrict` | Next line, 3 numbers (atof) -> floats +0x38 / +0x3C / +0x40; the byte +0x34 = 1 |
| `#exit` | A new 0x3C exit record in +0x4C (count +0x50) with +0x30 / +0x34 / +0x38 = 0. Next line `<target zone> <n>` -> +0x28, +0x2C = n - 1 |
| `#deploy` (needs an exit) | Next line, 4 numbers -> +0x14..+0x20 **and** +4..+0x10, +0x24 = 0. A 5th number -> +0x24 = deg * pi / 180 |
| `#remove` | The same, but into +0x14..+0x20 / +0x24 only. So it overrides the leave rectangle of `#deploy` when it comes later |
| `#passtime` | Next line, a number -> exit +0 |
| `#view` | Next line, a number (missing -> "0") -> exit +0x30 in radians |
| `#deployangle` | Exit +0x34 = 1; next line, a number (missing -> "0") -> +0x38 in radians |

Zone sub-keys before any `#zone` are ignored. Exit sub-keys before any `#exit` of the current zone are ignored. `#position`
and `#quest` are not read here (`QuestFiles_Scan` re-reads the file for `#quest`). The world-map screen (0x740B08) and the quest
log draw from these records. The full rows are in `structs.tsv`: MapZoneRecord / ZoneRecord (the same record). The game side of
the exit record is `ZoneExit` in `structs.tsv`.

### 2.7 `CTextManager` text scanning and `CSysInfo` (0x4DD000-0x4E0000) [V]

`CTextManager` (`g_0x7AF788`, also `CWorldClient +0x1D0`) reads text files out of its archive list `+0x1C`. `OpenText`
0x4DEFC0 sets the cursor `+0x20` = the buffer `+0x24`, and the size `+0x28`. `SeekSection(name)` 0x4DF030 moves the cursor. It
returns 1 when the section is found, and 0 at the end of the text. It works in three ways:

- `name == 0` (the next section; used by `MapInfo_Load`): it reads words. A word whose first character is `#` (`0x78DCFC`) and
  whose first two characters are not `##` (`0x78DCF8`) is a section start. Any other word skips the rest of its line.
- A one-word name: it reads words until one equals the name exactly (case-sensitive). After a mismatch, the rest of the line is
  skipped. Then every following line whose first word starts with `##` (`0x78DCF8`, a comment marker) is skipped too [V: the
  shipped map.txt uses `##` comment lines].
- A multi-word name (split at spaces): it reads whole lines (`ReadLines(.., 0)`). A line matches when it has at least as many
  words, and each word of the name equals the line's word **lower-cased** (0x700EFE, `CString::MakeLower`). So callers pass
  lower-case names, and the file side is case-insensitive. Lines that do not match are skipped the same way.

The two token strings are `#` (`0x78DCFC`) and `##` (`0x78DCF8`) [V, bytes read in the exe]. DBCS lead bytes are honoured
(`GetMbChar`, `_mbsinc`).

The readers [V]:

- Every entry of texts.res is its own text (`OpenText("quest 12")`). `GetString(key)` opens the entry `"string " + key` (for
  example `string action_accel`). It falls back to the key itself.
- `PeekWord` 0x4DF770 returns the next word **without moving the cursor**.
- `SkipLine` moves past the next LF.
- `SkipLineAndComments` 0x4DF510 skips the rest of the line and the `##` lines that follow.
- `ReadLineValue(out, advance)` returns the rest of the line, up to LF / CR.
- `ReadLines(out, advance)` 0x4DFCB0 returns **one** line split into words (at spaces / TABs).
- `ReadUntilHash(out, advance)` returns everything up to the next `#`, line breaks included.
- With `advance != 0`, the first two then skip the line and the `##` lines after it, and `ReadUntilHash` leaves the cursor on
  the `#`. With 0, the cursor stays.
- The methods of the archive list `+0x1C` are `TextArchiveList::Add / Remove / Clear / OpenFile / ListFiles`
  (0x4DE930..0x4DEC40).

`CSysInfo::CollectInfo` 0x4DDF28 (called by `CSysInfo::Init`, vt 0x73D644 slot 2):

1. `GetOsInfo`, `GetSystemInfo` (+0x50), `GetMemoryStatus` (+0x30), `DetectCpuFeatures`; flag `+8 |= 8`.
2. The platform `+0x84`: 0 -> "Windows 3.11/Win32s" (flag 0x20); 1 -> "Windows 95" (flag 0x40), or "Windows 98" (flag 0x80)
   when the low word of the build `+0x80` is >= 1998; 2 -> "Windows NT" (flag 0x100); else "UNKNOWN OS" / "UNKNOWN VERSION"
   (flags 0x1E0 cleared).
3. The name `+0x24`, the version `+0x28` ("%d.%d.%d"), `+0x2C`, the computer name `+0x1C`, the user name `+0x20`.
4. It builds a report string ("OS ... build ...", "Total / Available physical / virtual memory") and **destroys it unused**.
   The log output was compiled out. It returns 1.

## 3. Input

### 3.1 `keyboard.ini` (`KeyBindings_Load` 0x462C10, `Save` 0x462DF0, `FindKeyByAction` 0x462F70) [V]

The file is `<saves root>\config\keyboard.ini`, with one `<keyname> <actionname>` per line.

- 88 key records `g_0x7857B0` (0x48 bytes each: scancode, static name, `GetKeyNameText` display text): `1`..`0`, `-`, `+`,
  `TAB`, `Q`..`]`, `A`..`'`, `\`, `Z`..`/`, `KP_STAR`, `SPACE`, `CAPSLOCK`, `F1`..`F12`, `PAUSE`, `KP_*`, `HOME`, `UP`, `PGUP`,
  `LEFT`, `RIGHT`, `END`, `DOWN`, `PGDN`, `INS`, `DEL`.
- The table `g_0x79BF70[0x200]` maps a scancode (bit 8 = extended) to an action code. A key becomes an action in the handler
  that reads `g_0x79BF70[flags & 0x1FF]`: `CamCtlFree::OnKeyDown` 0x5EADD0, `CInterface::OnKeyDown` (for 0x3B), the battle
  HUD, the camp screens.
- 60 actions `g_0x787070` (0x10 bytes each: code, name, options group, order):

| Codes | Actions (group) |
|---|---|
| 1..4 | `pause`, `decel`, `accel`, `obj` (game) |
| 5..0x10 | `camera_up`, `camera_down`, `camera_left`, `camera_right`, `camera_zoom_in`, `camera_zoom_out`, `camera_track`, `camera_norm`, `camera1`..`camera4` (camera) |
| 0x11..0x16 | `cs_head`, `cs_body`, `cs_rleg`, `cs_lleg`, `cs_rhand`, `cs_lhand` (called shots) |
| 0x17..0x1D | `crawl`, `sneak`, `walk`, `run`, `swarm`, `follow`, `use_science` (movement) |
| 0x1E..0x25 | `spell1`..`spell8` (spells) |
| 0x26..0x2D | `weapon1`..`weapon4`, `item1`..`item4` (weapons / items) |
| 0x2E..0x34 | `w_info1`..`w_info4`, `w_text1`, `w_text2`, `w_minimap` (windows) |
| 0x35, 0x36 | `quicksave`, `quickload` (game) |
| 0x37..0x3A | `select1`..`select3`, `select_all` (selection) |
| 0x3B | `tutorial_script` (shows the top screen's tutorial page: `CInterface::OnKeyDown`) |

The groups of the options screen: 3 game, 4 selection, 5 movement, 6 camera, 7 weapons / items, 8 spells, 9 called shots,
0xA windows. `CTooltipControl` appends "(key)" from `FindKeyByAction`.

### 3.2 Mouse [V]

- Position: the client coordinates of the `WM_MOUSE*` messages (and `GetCursorPos` in `CSoftCursor::UpdateState`). The HUD
  stores the last position in `g_0x7C7C50 / 54`. It is copied to `CInterface +0x68 / +0x6C` once per frame for the hover
  tests.
- Relative motion: the DirectInput mouse (`DInputMouse`, 0x20 bytes, `IDirectInputDevice7` `GUID_SysMouse`, cooperative level
  `NONEXCLUSIVE | FOREGROUND`). `GetState` 0x65ECB0 fills `+0x10 dx`, `+0x14 dy`, `+0x18 wheel`, `+0x1C buttons`. The motion
  is added up into `g_0x7C7C60 / 64`. Only `CamCtlFree::OnMouseMove` uses it, during the right-button drag-look. The cursor is
  frozen with `CSoftCursor::SetSoftwareMode(1)` and put back with `SetCursorPos` on release.
- The buttons are never read from DirectInput.
- The mouse is acquired and unacquired with the window activation.

### 3.3 The software cursor `CSoftCursor` (`g_0x7C7BD8`, 0xB8 bytes) [V]

`Init` 0x5E60B0 (device, kind, mouse, small):

- The cursor size `g_0x7C7C90 / 94` = 32 (16 for the small set). The screen size comes from the primary surface.
- Two scratch surfaces: 32x32 (`+0x60`) and 64x64 (`+0x64`). An event `+0x1C`.
- `kind` 1: the cursor is composed only in `App_RenderFrame`.
- `kind` 2 (`FPSIndependentCursor`): in addition, `ThreadProc` 0x5E5690 runs every 41 ms while the window is active. It restores
  the saved background on the **front** buffer (`device +0x14`) and draws the cursor there, so the cursor moves between
  frames.

`ThreadProc` in detail [V]:

1. Once at start, when `+0x91` is initialised (under the cursor critical section `+0xA0`): `UpdateState`; the primary-surface
   pixels under `dstRect +0x30` are saved into the 32x32 scratch `+0x60`; `lastRect +0x20 = dstRect`.
2. Then, until the stop flag `+0x9C` is set, it loops:
   - It sleeps for the rest of 41 ms (0x29).
   - It skips the turn while the active bit of the render globals is clear.
   - It calls `UpdateState`. It goes on only when `mode +0xC != 0` and `UpdateState` reports a change.
   - When the old and new rects are **disjoint**: `IDirectDraw7::WaitForVerticalBlank(BLOCKBEGIN)`; the old background `+0x60`
     -> screen at `lastRect`; screen at `dstRect` -> `+0x60`; `ComposeFrame` into the 64x64 scratch `+0x64`; `+0x64` -> screen
     at `dstRect`.
   - When they **overlap**: screen at the union rect -> `+0x64`; the old background `+0x60` -> `+0x64` at the old offset;
     `+0x64` at the new offset -> `+0x60` (the new background); `ComposeFrame` at the new offset; wait for the vertical blank;
     `+0x64` -> screen at the union. This is one blit, so there is no flicker.
   - Then `lastRect = dstRect`.
3. Every Blt is `DDBLT_WAIT | DDBLT_ASYNC` (0x1000200), under the DirectDraw critical section `g_0x7AEE78`. A Blt is skipped
   when source and destination are the same surface.
4. On exit it signals the event `+0x1C`. `Stop` waits for it.

`ComposeFrame(frame, dstRect, srcRect)` 0x5E5C40:

- It locks the frame's strip surface at `srcRect`, the 64x64 scratch at `dstRect` and the 32x32 scratch at (0, 0, w, h)
  (`IDirectDrawSurface7::Lock`; "Can't lock surface." / "Can't unlock surface." are fatal).
- It writes `background & mask | cursor pixel` for each pixel, for 16 and 32 bpp surfaces only. Any other depth composes
  nothing.
- The operands [V, machine code 0x5E5E9F..0x5E5EC6 / 0x5E5F8B..0x5E5FAE]: `scratch64 +0x64` at `dstRect` (written) =
  `scratch32 +0x60` from (0, 0) (the saved background) AND the frame's in-memory mask `andMask +0x1C` OR the frame's strip
  surface pixel at `srcRect` (the cursor). The mask is indexed like the strip: `(srcRect.top * stripWidth + srcRect.left)`
  pixels in.

The frames [V, machine code]:

- `Cursors_Register` 0x5DAEA0 adds 25 `cursor_*.mmp` (or `sm_cursor_*`) strips with `AddFrame` 0x5E63F0, which calls
  `CSoftCursorFrame::CreateFromMmp` 0x5E4EB0 (a 0x20-byte frame).
- The `.mmp` becomes a surface (`CDXDirectDrawSurface::CreateFromPicture`). `GetSurfaceDesc` gives the strip size.
- The frames are **square**: frameHeight `+8` = the strip height, frameCount `+0xC` = width / height, frameWidth `+4` = width /
  count.
- The hot spot `+0x14 / +0x18` = the cursor size (`g_0x7C7C90 / 94`) x hx / hy / 32.
- The AND mask `+0x1C` (bpp x w x h / 8 bytes) is made from the colour key black. A pixel that is 0 (16 bpp) or has RGB 0
  (32 bpp) gives an all-ones mask: it is transparent and the background shows. Any other pixel gives 0: the cursor pixel is
  ORed onto a cleared background.
- `SetFrame(i)` 0x5E5200 indices: 0 default, 1 attack, 2 spell, 3 wait, 4 use, 5..12 scroll u / ur / r / dr / d / dl / l / ul,
  13 cancel, 14 talk, 15 move, 16..21 attack_hd / bd / lh / rh / ll / rl, 22 camera, 23 spellcancel, 24 steal.

The other methods:

- `UpdateState` 0x5E52E0: the animation column advances every 125 ms. The position comes from `GetCursorPos` (or
  `+0x80/+0x84` in software mode) and is clamped to the screen. `dstRect +0x30` = the position minus the hot spot, clipped;
  `srcRect +0x40` matches it.
- `Draw` 0x5E54A0 (called from `App_RenderFrame`): it `Blt`s the back-buffer pixels under the cursor into the scratch, calls
  `ComposeFrame` 0x5E5C40 (`scratch = scratch & mask | frame`, 16 / 32 bpp), and `Blt`s the result back. With kind 2 it only
  restores the background on the front buffer. um.dll `um_ddraw.cpp` replaces the read-back with a colour-keyed quad (the
  read-back stalls the GPU on D7VK).
- `SetMode(0)` hides the cursor (window inactive, movies). The Bink player calls `RestoreBackground` 0x5E6630 around its frames.

### 3.4 Modifiers and routing in `CInterface` [V]

`OnKeyDown` 0x5F78C0 handles a key in this order:

1. Scancode `0x29` (`` ` ``) toggles the console (`CUIConsole::SetVisible`).
2. The modifiers (not on autorepeat): `0x2A / 0x36` -> `+0x7D shift`, `0x1D / 0x11D` -> `+0x7C ctrl`, `0x38 / 0x138` ->
   `+0x7E alt`.
3. `0x46` (Scroll Lock) takes a screenshot `shot%.4d.bmp` of the primary surface (counter `g_0x7C7E24`).
4. The key goes to `CUIConsole::OnKeyDown` when the console is visible; to the message log's slot 9 in the lobby chat input
   mode; else to slot 9 of the top screen's sub-object.
5. Afterwards, when the screen did not handle the key (`+0x9C`) and the key's action is 0x3B: `ShowTutorialForTopScreen(1)`.

`OnKeyUp` 0x5F7BE0 clears the modifiers by *virtual key* (0x10 / 0x11 / 0x12). `OnChar` 0x5F7B40 skips scancode 0x29.

Mouse: `OnLButtonDown` 0x5F76A0 .. `OnMouseWheel` 0x5F7880 forward slots 2..8 / 12 to the **capture handler `+0xC`**, or else to
the top screen's sub-object. The capture handler is an `IUIEvents*` set by a screen that wants every event. It is cleared on
every push and pop. `+0x7F` = a double click is pending (set by slot 7, cleared by the next left down / up). `+0x80` = the right
button is held.

`ResetInputState` 0x5F8C50 clears the modifiers and sends `Deactivate` (slot 1) to the top screen. It runs on window
activation and on screen switches.

### 3.5 The camera controllers (`IUIEvents` handlers added with `CUIWindow::AddEventHandler`) [V]

The settings globals used below are AppSettings fields:

- scroll power: mouse `g_0x79BDBC`, keyboard `g_0x79BDC0`; scroll speed `g_0x79BDB8`;
- rotate `g_0x79BDC8` / `C` / `C4`; pitch `g_0x79BDD4` / `D8` / `D0`; zoom `g_0x79BDE0` / `E4` / `DC`;
- flip X / Y `g_0x79BD64` / `68`; border scroll area `g_0x79BDAC`.

| Controller | Created by | Keys | Mouse |
|---|---|---|---|
| `CamCtlFree` 0x5EACB0 (vt 0x740208, 0x2C): the in-game camera | Battle HUD `Build`, world view (id 7) `OnOpen`, `CDemoScreen::OnOpen`, `DialogScreen::OnOpen` | keyboard.ini actions: `camera_up/down` = forward axis `+0x20`, `camera_left/right` = side axis `+0x24`, `zoom_in/out` = zoom `+0x28`, `camera1..4` -> `CCamera::LoadView(0..3)` (`SaveView` with Ctrl / Alt). Without Ctrl / Alt: scroll velocity `(side, -forward) * kbdScrollPower * scrollSpeed`, zoom input `zoom * kbdZoomPower * zoomSpeed`. With Ctrl / Alt: rotate `side * kbdRotatePower * rotateSpeed`, pitch `forward * kbdPitchPower * 50`, zoom | Not dragging: edge scrolling when `g_0x79BDAC > 0`. A cursor within the margin gives the direction mask 1 left, 0x10 right, 0x100 up, 0x1000 down -> scroll velocity +-1 per axis, plus the keyboard axes; cursor frames 11 l / 7 r / 5 u / 9 d / 12 ul / 6 ur / 10 dr / 8 dl. Right button held (`OnRButtonDown` 0x5EAD00 freezes the cursor): the DirectInput delta gives rotate `dx / 400 * 10 * mouseRotatePower * speed * flipX` and pitch `dy / 300 * 500 * mousePitchPower * speed * flipY` (pitch only when `|dy| > |dx|` or already pitching); with Ctrl / Alt it scrolls `(dx / 400, dy / 300) * mouseScrollPower * speed`; cursor frame 22 (camera). Wheel -> `CCamera::OnWheelZoom` 0x4107A0. `Deactivate` stops everything (`CCamera::StopMotion`) |
| `CamCtlClassic` 0x5EA810 (vt 0x74019C, 0x24) | Nothing references vt 0x74019C in the decompiles: dead code of an older scheme [V] | Virtual keys: arrows = forward / side axes, PgUp / PgDn = zoom axis. Ctrl: scroll + zoom; else rotate / zoom / pitch | Right drag in UI units `(x / 400 - 1, y / 300 - 1)`: Ctrl -> rotate / pitch with the flips, else scroll |
| `CamCtlSimple` 0x5EB600 (vt 0x740244, 0x14) | Nothing references vt 0x740244 either: dead code [V] | Arrows = rotate / pitch axes, PgUp / PgDn = zoom input directly. Ctrl: rotate `axis * kbdRotatePower * speed`, pitch `* 30`; else scroll `(rotate, pitch) * kbdScrollPower * speed` | None |
| `UIOrderClickHandler` 0x5EB8C0 (vt 0x740278, 0x20) | World view screen (id 7) | Ctrl -> cursor 1 (attack). Space -> `Game_SetServerPaused` toggle | Left click on a unit: the unit is added to the id array `+0x10` (and hidden). On terrain: `PickTerrainPoint2` + `CPlayerClient::SendMsg30_Move` 0x66A7D0 (`CPlayerClient::SendMsg30_IdList`) (move). Ctrl + unit: `SendMsg31_Attack` 0x66A880 (`SendMsg31_IdList`) `(ids, unit, 6)` (attack). A right click clears. A debug order tool, not the battle HUD |
| `UIKeyHandler741154` (12 bytes) | World view / dialog `OnOpen` | Empty slots 9 / 11 (a placeholder) | |

### 3.6 `CCamera` (`g_0x79B2A8`, 0x308 bytes, vt_CCamera; fields in `structs.tsv`) [V]

The model:

- the target `+0xE0` (x, y, and z = the terrain height + the height offset `+0xEC`);
- the yaw quaternion `+0xF4` (about z);
- the pitch `+0x104`, in **radians**. The limits in the settings are degrees; every clamp converts them with `pi / 180`;
- the distance `+0xF0`.

`UpdateFromTarget` 0x40F8B0 derives the view quaternion `+0x34 = yaw * rot_x(-(90 + pitch))` and the position
`+0x1C = target - up(view) * distance`. Then `AvoidObstacles` 0x40E4C0 lifts the camera above the terrain box
(`Terrain_SampleHeightBox` 0x40D9B0, +-2 m) and above the objects within 16 m. The camera stays at least `CameraMinHeight` and
at most `CameraMaxHeight` above the ground.

`Update(dt)` 0x40FB30 (dt in ticks) does these steps in order [V]:

1. The sound listener (`CSoundManager::SetListener`, up axis from `+0x34`) is placed at the target, or at the eye when a flag of
   `0x60` is set. When a world is loaded (`g_0x7AF738`), the target z is re-sampled as `GetHeight + heightOffset`. With a flag
   of `0x60` (recording / playback), `Update` then returns.
2. The carrier `+0x11C` (`FindById` in `g_0x7AF5F8`).
   - With flag 8: the eye = the unit's `+0x1C`, with z `+= unit +0x130 + unit +0x14C`. The camera looks along the unit's
     **backward** horizontal axis (`-forward`, z = 0, normalised; `RotateTowardDirection_B`, `LevelRoll`). Then `Update`
     returns; nothing below runs.
   - Else the target x / y move **20 % of the gap per call** (not scaled by dt). They are clamped to
     `[0, mapW - 1] x [0, mapH - 1]` (`g_0x7AF738 +0x10C / +0x110`).
3. Scroll: `delta = (+0xA4 - +0x98) * +0xB0` (0.1333). When `|delta| < 0.001`, the velocity snaps to the target. Else
   `+0x98 += delta * dt`, and it snaps when `|v|^2` crosses `|target|^2`. Pitch, yaw and zoom use the same overshoot rule.
   - A non-zero velocity moves the target by `v.xy * dt * ((dist - softMin) / (1.125 (softMax - softMin)) + 0.2)`. v.z is
     unused. Flag 0x200 selects the briefing distances.
   - The move clamps the target to the map, sets the carrier to -1 and clears flag 8.
   - With the leash flag `0x100`, the target is then pulled back onto the circle of radius `+0x118` around `+0x10C`
     (`SetLeash` 0x411360, used by dialogs). The leash is applied only on a scroll step.
4. Height: `Terrain_SampleHeightBox(target, box = CameraTerrainSensetiveArea g_0x79BDB4: 0.5 / 1 / 1 times)`. The target z moves
   **10 % per call** towards (the box height, or the carrier's z when there is a carrier) `+ heightOffset`.
5. The pitch / yaw / zoom speeds `+0xC0 / +0xB4 / +0xCC` ease towards the inputs `+0xC4 / +0xB8 / +0xD0` (`SetPitchInput`
   0x40F3C0, `SetRotateInput` 0x40F360, `SetZoomInput` 0x40F420; for scrolling `SetScrollVelocity` 0x40F230), by
   `+0xC8 / +0xBC / +0xD4` (0.333) per dt. Then:
   - `pitch += speed * dt`, clamped to `CameraDefaultMin/MaxPitch` (AppSettings +0x1D8 / +0x1DC) or to the briefing pair
     (+0x134 / +0x138);
   - `yawRot *= quat(z axis, speed * dt)`;
   - `dist += speed * dt`.
6. The distance limits run on every call, also without zoom input. They use the AppSettings fields: normal soft
   `+0x110 / +0x114` and hard `+0x118 / +0x11C`; briefing `+0x124 / +0x128` and `+0x12C / +0x130`.
   - `d < hardMin` -> `hardMin`; `d < softMin` -> `d += (softMin - d) * 1.1 dt / (softMin - hardMin)`.
   - `d > hardMax` -> `hardMax`; `d > softMax` -> `d -= (d - softMax) * 1.1 dt / (hardMax - softMax)`.
   - With the shipped defaults (2.5) the "MaxLimit" is below the "Max", so the hard max decides.
7. `UpdateFromTarget` (eye, view quaternion, obstacle lift). Then the shake list `+0x108`. `AddShake` 0x4113A0 adds a shake when
   the camera is within 20 m of the source; it lasts `strength * 30` ticks. Each node adds
   `eye.z += sum(amp * exp(-freq * t) * cos(pi/2 * 0.26667 * t))` (`g_0x79B2A4` = pi/2: a period of 15 ticks = 0.83 s). `t += dt`
   after the term. The node is dropped once `t >= duration`.

The 20 % follow step and the 10 % height step are per call. `Update` is called a variable number of times per frame: once per
client tick, plus once per whole tick of the frame time and once with the remainder. So the follow lag depends on the frame
rate [V: the three `CCamera::Update` calls in `main`].

The memory-scanned addresses in `game-memory.md` are these fields: `0x79B2C4 = +0x1C`, `0x79B2DC = +0x34`, `0x79B388 = +0xE0`,
`0x79B39C / 0x79B3A8 = +0xF4 / +0x100` (the z and w of the yaw quaternion = sin / cos of the half angle).

Other entry points:

- `InitFromSettings` 0x40D0A0.
- `FollowUnitId` 0x40D420 (-1 stops; used by um-engine um_rig).
- `SetTarget` 0x40F5C0 (the terrain height is re-sampled over `CameraTerrainSensetiveArea`).
- `SetYaw` 0x4109E0.
- `LookFromTo` 0x411060 (script camera: flag 0x40 free; `SetDirection` 0x4110D0 from a direction vector). `SetFreeFlag`
  0x410E50.
- `SaveView / LoadView` 0x410860 / 0x4108D0: 8 presets `+0x120`. The first 4 are persisted as `CameraShortcut_*`.
  `ApplyPreset` 0x411470.
- `Read / Write` 0x410AB0 / 0x410C10 (save games). On load the carrier is forced to 4 = the hero.
- `GetNearFarFov` 0x40D380 (`+0x2E0..+0x2E8`, the projection).
- `GetGroundPoint` 0x40E810 (called by `CWorldClient::Render`): the camera's forward ray hits height 0 at `t = -z / dirZ`,
  when |dirZ| > 1e-5 and t > 0. Else it returns the camera position.

`.cam` files (`<resources>\camera\<name>`):

- `LoadCamFile` 0x40ECD0 reads `size / 0x24` keyframes `{float time, float pos[3], float quat[4]}` into `+0x2F0`. With
  `cutIndex > 1` it cuts the file at the first gap > 500 time units (the demo cuts).
- `PlayCamFile(time)` 0x40EFB0 searches the segment from `+0x304`, lerps the position and slerps the quaternion. It clears flag
  0x20 after the last key.
- `StartRecording` 0x40E910 renames `camera\camera.cam` to `camera%.4d.cam` and opens a new one (flag 0x10). `main` calls
  `RecordKeyframe` 0x40EB60 every frame.
- `SampleSmoothHeight` 0x40DB50 (a bicubic B-spline terrain height, `+0x208..+0x2DC`) is dead code.

## 4. The screen manager `CInterface` (`g_0x7C7D50`, 0xB0 bytes; 49 fields in `structs.tsv`)

### 4.1 Lifetime [V]

`Init` 0x5F4990 (device) does these steps:

1. The device goes to `+8`. The screen size `+0 / +4` = the width / height of the primary surface (device `+0x18` ->
   `+0x14 / +0x18`, only when a primary surface exists).
2. Fonts [V, machine code 0x5F4A7F..0x5F4B7F]:
   - A 75 pt Times New Roman probe: `CreatePointFont(750)`, then `GetObject` -> `|lfHeight| * 0.01`.
   - Then three Times New Roman fonts `+0x70 / +0x74 / +0x78`. Their point sizes (in tenths of a point, for
     `CreatePointFont`) are `ftol(screenWidth * k * 0.00125 / probe)`, with k = 0x68 / 0x70 / 0x90 (104 / 112 / 144). The probe
     is the 75 pt font's `|lfHeight| / 100` = DPI / 96. In short: `screenWidth * 104 / 112 / 144 / 800 / (DPI / 96)` tenths of a
     point.
   - At 800 px wide and 96 DPI this gives 10.4 / 11.2 / 14.4 pt; at 1024 px, 13.3 / 14.3 / 18.4 pt. The probe cancels the DPI,
     so the fonts scale with the screen width only.
   - "CInterface3D::Create. Cannot create font." is fatal. `Init` has no `CString::Format` call.
3. Keyboard layout: every installed HKL (`GetKeyboardLayoutList`, at most 16) is activated in turn, and its
   `GetKeyboardLayoutName` is parsed as hex. The first one whose low word equals `Keyboard_Layout` (`g_0x79BE98`, for example
   0x419 Russian) wins; else the 0x409 one; else the layout that was active at start. The winner stays activated.
4. `KeyBindings_Load`.
5. The parts: the console `+0x14` (`CUIConsole`, 0x7C, `g_0x7C7D64`); `DebugText::Init(g_0x79B930)`; the message log `+0x1C`
   (`CUIMessageLog`, 0x158); the fade `+0x18` (`ScreenFade`, 0x14).
6. Cleared: the capture handler, the screenshots, the transition, close-all and the pending screen. `+0x30 = 1` (drawing
   enabled). Zeroed: the save-state bytes `+0x89..+0x94`, the modifiers `+0x7C..+0x80`, the autosave flag `+0x81`.
7. `<saves root>\config\tutorial.ini`: each line is split at spaces, and `<screen> <page>` goes into the
   `std::map<CString, int>` `+0x98` (`atol`).
8. `+0xA8 = 0`, FPS bar `+0x20 = 0`, `+0x28 = timeGetTime()`, `+0x2C = 0` frames, the disconnect flag `+0x88 = 0`.

`Destroy` 0x5F4F90 pops every screen, writes the tutorial pages and saves the key bindings.

`ReadSaveState` 0x5F8420 / `WriteSaveState` 0x5F85C0 keep these fields in the save file: `+0x89..+0x94`, the queued tutorial
name `+0xA4` and page `+0xA8`, and `+0xAC` (the third dot-part of the last `OnNamedValue` name with value 1.0). The save
versions 0x47 / 0x56 / 0x5D / 0x5F gate the fields. `ResetSaveState` 0x5F51F0 zeroes them for a new game.

### 4.2 Screen ids - `CreateScreenById` 0x5F5BA0 (called by `CPlayerClient::OnMsg07_GameMode`: the **server** picks the screen) [V]

| id | Class (vtable / sub-object vtable, size) | Role |
|---|---|---|
| 0 | - | nothing |
| 1 | `CUIScreen740764` (0x740764 / 0x740730, 0x230) | battle HUD (selection array, orders; `CamCtlFree` + order input in `Build`) |
| 2 | `CMainMenu` (0x740688 / 0x740654, 0x17C) | main menu |
| 3 | `DialogScreen` (0x7405AC / 0x740578, 0x2A4) | dialogue (speakers, topics, `DialogCamera`) |
| 4 | `CUIScreen740B3C` (0x740B3C / 0x740B08, 0x294) | menu background host: save / load slots (3 string-pair arrays +0x18C / +0x1A0 / +0x1B4), world map |
| 5 | `CCampScreen` (0x74091C / 0x7408E8, 0x260; `CCampScreen(this, 0)`) | camp (tabs weapons / skills / spells / items / constructors) |
| 7 | `CUIScreen740840` (0x740840 / 0x74080C, 0x168) | world view: free camera + `UIOrderClickHandler` (debug / spectator) |
| 8 | `CCreditsScreen` (0x740C3C / 0x740C08, 0x1FC; resource "Crdt") | credits (Bink) |
| 9 | `CUIScreen740D18` (0x740D18 / 0x740CE4, 0x1B8) | item exchange / trade |
| other | taken as a `CUIWindow*` | |

Each screen is constructed with `CInterface` as the argument and handed to `ReplaceScreens`. Other screens are pushed on top,
not created by id: `CMessageBox` 0x634650, `CTutorialScreen` (0x740E28, 0x194), `CEscMenu`, options, save / load, lobby,
`CDemoScreen` (0x73F7F8, `SetPendingScreen` 0x5F5B60). See [ui-screens.md](ui-screens.md).

### 4.3 Stack operations [V]

`ReplaceScreens(screen)` 0x5F71C0:

1. Drops the transition surfaces, pops every screen, calls `ResetInputState`.
2. Pushes the one screen ("Cannot activate NULL interface screen").
3. Sets the UI render states: alpha blend on, alpha test on with ref 0x80, src `SRCALPHA`, dest `INVSRCALPHA`.
4. `g_0x784750 = 1` (rendering allowed), `vt[25] OnOpen`, `App_PumpMessages`, capture handler = 0, cursor frame 0.

`PushScreen(screen, fade, keepWorld)` 0x5F7350 (34 callers):

1. Cursor frame 3 (wait).
2. `fade && !keepWorld`: transition 3 and one `App_RenderFrame(0, 1)`, which parks the current screenshot.
3. The first screen pushed over the world saves the server pause state in `+0x60` and pauses the server (not in a lobby).
4. `fade && keepWorld`: transition 1 (a greyed frozen background).
5. The previous top screen gets the sub-object's `Deactivate` and `vt[19] Activate(0)`. Its blit surfaces are suspended to the
   heap.
6. The push, the render states, `OnOpen`.

`RequestPopScreen(code)` 0x5F74E0 (42 callers) only sets `+0x4C = 1` and `+0x48 = code`. The pop happens in
`ProcessPendingScreens`:

1. `Deactivate`, `vt[26] OnClose`, delete.
2. Transition 4 restores the parked screenshot.
3. When only the last screen is left, the server is un-paused (`Game_SetServerPaused(+0x60)`).
4. The new top screen gets `Activate(1)` and `vt[27] OnChildClosed(code)`. The code 0x990001 means "disconnect confirmed": it
   leads to close-all and the lobby release.

`ProcessPendingScreens` 0x5F57C0 runs once per frame. It also does this:

- The autosave request `+0x81`: it calls the top screen's `vt[35] TryAutosave` until that returns 1.
- Close-all `+0x44`. `FlushCloseRequest` 0x5F5AB0 also runs it, before and after every input message. It sets
  `g_0x784750 = 0`, so nothing is rendered until the next push.
- The pending screen `+0x40` -> `ReplaceScreens`.
- The cursor copy `+0x68 / +0x6C`.
- The disconnect flag `+0x88` in a lobby -> `CMessageBox("disconnect", "disconnect_msg", 0x990000)`. Else the top screen's
  `vt[24] Tick` and the message log's `Tick`.

Other functions: `CloseAllScreens` 0x5F74F0, `GetTopScreen` 0x5F7590, `SetPendingScreen` 0x5F5B60.

### 4.4 Draw order per frame [V]

1. `Render3D` 0x5F5220 (inside `BeginFrame / EndFrame`):
   - The transition states 2 / 3 / 4 first blit the frozen screenshot `+0x54` (`CUIBlitSurface::BlitToBack`).
   - The top screen's `vt[20] Draw(renderGlobals)`. A screen's `Draw` typically renders the world (`CWorldClient::Render`);
     then `CUIWindow::Draw` draws its quads and children.
   - `ScreenFade::Draw` 0x5E69C0: the letterbox bars `+0x10` and the fade-to-black value `+4` (the `fadeout <ms>` console
     command / `StartFade` 0x5E6B90).
2. `Draw2D` 0x5F5320 (after `EndFrame`):
   - the `DebugText` lines;
   - the top screen's `vt[22] BlitSurfaces`, then `vt[23] UpdateHoverAndButtons` (tooltips);
   - the message bar `+0x64`;
   - transitions 1 / 3 grab the back buffer into a new 800x600 `CUIBlitSurface` `+0x54` (400x300 when `g_0x784753`) and a
     256x192 copy `+0x5C`, and grey them (`ToGrayscale` 0x5FE440);
   - in a lobby with one screen, the lines of the message log;
   - `DebugText::Tick`;
   - the FPS bar `+0x20` (every 400 ms, `ShowFpsBar` 0x5F5700);
   - the console's `Blit`.
3. `CSoftCursor::Draw`, then the flip.

Only the top screen draws. The screens below it are frozen as the screenshot, and their surfaces are parked (`Activate(0)`).

### 4.5 How scripts and the server drive the UI [V]

| Entry | From | Does |
|---|---|---|
| `HandleScreenCommand(line)` 0x5F8070 | `CPlayerClient::OnMsg13_ScreenCommand` 0x667E60 (server message 0x13 = script `BroadcastMsgString`) | The first word is lower-cased. `say` / `say_block <id> [textkey]` -> the top screen's `vt[32] OnSay(id, String_HashCI(key))`. `tutorial <name>` -> pushed on the queue `+0x84` (`ShowQueuedTutorial` 0x5F8A80 shows it when the HUD is idle). `briefing ...` -> `vt[34] OnBriefing`. `autosave` -> `+0x81`. `endofgame` -> `vt[31]` |
| `CreateScreenById` | `OnMsg07_GameMode` | The game mode is the screen |
| `OnNamedValue(name, value)` 0x5F7FC0 | `OnMsg81_NamedValue` / `OnMsg82` | The top screen's `vt[33]`. When value == 1.0 it remembers the third dot-part in `+0xAC` |
| `OnItemsChanged` 0x5F7F30, `OnUnitAdded29 / 30` 0x5F7F60 / 80, `OnEndOfGame` 0x5F7FA0, `OnSay` 0x5F82A0, `OnLobbyListChanged` 0x5F82D0, `OnLobbyRef` 0x5F8310, `OnSaveToSlot` 0x5F86D0 (the bottom screen's `vt[40]`) | `CPlayerClient`, `LobbyClient`, `Session_SaveToSlot` | Forward to the top screen's slots 28..40 (`OnSaveToSlot`: to the bottom screen) |
| `ShowTutorialForTopScreen(force)` 0x5F86F0 | The screens' `Build` / `OnOpen`, key 0x3B | `vt[41] GetTutorialName` -> the page map `+0x98` (`config\tutorial.ini` `<screen> <page>`; -1 = never shown). It pushes `CTutorialScreen(flag 0, name, page)` with a fade when forced, or when `ShowTutorial` is on and the page is -1 |
| `ShowMessageBar(text)` 0x5F75B0 | Loading / saving | Synchronous: an 800x40 green centred text at y = 280, rendered once |
| `AddChatLine(text, colour)` 0x5F82F0 | `LobbyClient::OnChatLine` 0x41E5D0 (`LobbyClient::OnAddressLine`). um-engine mp_ghost hooks this call at 0x41E656 | `CUIMessageLog::AddMessage`. The colour is ignored there: use `^N` codes |
| `EnableChatInput` 0x5F7C60 / `ClearChatLines` 0x5F7C80 | Enter in the battle / camp / dialog / trade screens | The lobby chat line |
| `ConsoleAddText` 0x5F7EB0 | `LogStream::sync` (every game log line) | `CUIConsole::AddText` |

### 4.6 The message log `CUIMessageLog` (`CInterface +0x1C`, vt 0x7400DC / 0x7400A8, `CUIWidget` + 0x10) [V]

`AddMessage(text, colour)` 0x5E2A30 [V]:

- **The colour argument is never read.** Every line starts white (0xFFFFFF). Only `'^N'` escapes change the colour.
- Word wrap (DBCS aware, `_mbsinc`). The text is walked while two copies are kept: a plain word / line, and a coded word / line
  (with the codes). A space closes the word.
- Before a character is added: when `MeasureText(line + word + ch, font 1) > 0x30C` (780 UI units), the line is pushed. If
  `word + ch` alone is still wider, the word is pushed too (a hard break inside long words).
- `'^'` + `'0'..'7'` goes only into the coded text.
- `'^'` + any other character **appends** the fixed string `"7"` (`0x787BE8`, the first entry of a "7", "6", ... "0" table) to
  the coded word, and drops that character. So an unknown code becomes `^7`. The call is the append `CString::operator+=`
  0x700D4C, the only CString-from-text operator that this function calls.
- Then the oldest lines are erased until `old + new <= 12`.
- For each new line, a 0x18-byte node `{next, prev, +8, text +0xC (plain), time +0x10, surface +0x14}` is appended, with a
  `CUIBlitSurface(0, 0, MeasureText(text) + 3, 0x11, flags 5 = colour-keyed + visible)`.
- The coded line is drawn in segments split at `'^'`. Each segment is drawn at `x = MeasureText(previous plain segments)` in the
  rect `(x, 0)-(0x30F, 0x11)`, font 1.

`BlitSurfaces` 0x5E29E0 places the lines at `(10, 10 + 16 i)`. `Tick` 0x5E2990 drops lines older than 20 s.

The chat input line (surface `(10, 573)-(790, 590)`, text `+0x150`, caret `+0x154`, mode `+0x14C`): `OnKeyDown` 0x5E3230 (Enter
sends a lobby chat message through `LobbyClient`, Esc cancels), `OnChar` 0x5E3550 (200 characters at most), `RedrawInput`
0x5E3700.

### 4.7 The console `CUIConsole` (`g_0x7C7D64`, 0x7C bytes; `Console_ExecuteLine` 0x5DC620) [V]

The look and the keys:

- Scancode 0x29 toggles it. The default rect is `(0, 0, 800, 150)`. `SetRect` 0x5E3E90 clamps it to >= 76 x 69 px, and
  `visibleLines = (h - 24) / 15 - 1`.
- Courier New 9 pt. The history band is `0x282828`. The output lines are grey `0xB4B4B4`, drawn bottom-up (`RenderHistory`
  0x5E4800). The input band is 31 px high and starts with `'> '` (`RedrawInput` 0x5E4A10).
- It keeps 30 typed commands (Up / Down) and 0x100 output lines (`history <n>`).
- PgUp / PgDn scroll. Ctrl+Home / End. Shift+arrows select. The field `+0x2C` is the selection anchor.

Enter echoes the line and runs `Console_ExecuteLine`:

- `@expr` -> `WorldScript(expr)`, `#expr` -> `ConsoleFloat`, `$expr` -> `ConsoleString`. These need cheat mode
  (`g_0x7C7B64`) and never work in a lobby.
- The words are lower-cased.
- The word XOR 0x66 is compared with `g_0x740028` ("thingamabob"). A match enables cheat mode ("Activated!").

The 21 command handlers 0x5DD920..0x5E0A10 are Ghidra functions, named `Console_*` in `functions.tsv`. Their bodies match the
argument syntax below.

| Table | Commands -> handler |
|---|---|
| always (`g_0x7C7B28`) | `console [left/right/lefttop/lt/righttop/rt/top/bottom/center/fullscreen]` -> `Console_Console` 0x5DDBE0 -> `CInterface::ConsoleSetRect` 0x5F7ED0; `lastfps` (`Console_LastFps` 0x5DEEE0); `exec` / `execute <file>` -> `Console_Execute` 0x5DEF50 (the `CStdioFile` lines are fed in again); `kick` (`Console_Kick` 0x5E0590) / `ban` (`Console_Ban` 0x5E06E0): the top screen's slot 38 with 1 / 2; `rate <bytes/s>` (`Console_Rate` 0x5E0990) / `localrate` (`Console_LocalRate` 0x5E0A10) / `net time\|server\|client 0/1` (`Console_Net` 0x5DF9B0) -> the lobby server / client; `quit` / `exit` -> `App_PostQuit` 0x455F20 |
| cheat mode (`g_0x7C7B38`) | `help` (`Console_Help` 0x5DF5E0); `debuginfo [pos]` (`Console_DebugInfo` 0x5DD920) -> `DebugText_SetRect` 0x5F7F10; `history [n]` (`Console_History` 0x5DDF80) -> `ConsoleSetMaxLines` 0x5F7EF0; `filter <none/ai/event/graphics/rpg/net/unitacks/all> [on/off]` (`Console_LogMask` 0x5DDFE0, the log subsystem mask); `show world_data\|render_info\|managers` (`Console_Show` 0x5DE460); `listvar [Nplayer] [file]` -> `Console_ListVar` 0x5DEA00; `loadvar` (`Console_LoadVar` 0x5DEC90); `give [Nplayer] money\|exp <n>` -> `Console_Give` 0x5DF0F0 (global map only); `fadeout <ms>` -> `Console_Fadeout` 0x5DF8E0 -> `ScreenFade::StartFade`; `join` (`Console_Join` 0x5DF3A0); `server` (`Console_Host` 0x5DF490); `memusage` (`Console_MemUsage_Nop` 0x5DF5A0, empty in this build); `lootall` (`Console_LootAll` 0x5DF5B0); `disconnect` (`Console_Disconnect` 0x5DFC10); `generateacks` -> `CAcksDb::DumpScenack` 0x5DFDA0 (writes every acks.db `#say` text of the Answers / Cryes / Others tables to `<saves>scenack.txt`) [V]; `days [ddmmyyyy] [DDMMYYYY]` (`Console_Days` 0x5E00D0, a date easter egg); `partyresend` (`Console_PartyResend` 0x5E0570); `fps` (`Console_FpsBar` 0x5E0830) -> `CInterface::ShowFpsBar` |

## 5. The widget framework (0x5FC000-0x602000)

### 5.1 `CUIWidget` (0x148 bytes, vt 0x740F60, ctor 0x5FE700) and `CUIWindow` (0x164, vt 0x741008, ctor 0x600B20) [V]

A `CUIWidget` is a `CObject3D` (position `+0x1C`, quaternions `+0x34 / +0x44`, colour from `g_0x7C7E58`, the default widget
colour) with these fields:

| Offset | Field |
|---|---|
| `+0x94` | the vtable of the `IUIEvents` sub-object. Events are delivered to `this + 0x94` |
| `+0x98` | `CInterface` |
| `+0x9C` | the handled byte |
| `+0xD8` | the rect (UI units) |
| `+0xE8` | enabled |
| `+0xEC` / `+0xF0` | the black / white `CMaterial` (kind 0x16). Every quad uses `+0xEC` |
| `+0xF8` | `CArray` `{data, count, cap, grow}` of textures. `AddTextureByName` 0x5FEF20 uses `CTextureManager::FindOrCreateNamed`; `AddRenderTargetTexture` 0x5FF0B0 is for the unit previews. textures[0] is bound to every new quad |
| `+0x108` | `CArray` of quad figures. `AddQuadMesh(name)` 0x5FF3C0 (260 callers) adds a stand-alone `.fig` from `CFigureManager`, with material `+0x27C` = widget `+0xEC` and texture `+0x280` |
| `+0x118` | `CArray` of blit surfaces (`AddBlitSurface` 0x5FFA90) |
| `+0x128` | `CArray` of buttons (`AddButton` 0x5FF830, 0x34 bytes each) |
| `+0x138` | `CArray` of figure holders (`AddFigureHolder` 0x5FFD80) |

`CUIWindow` adds two fields:

- `+0x148`: the child windows (`AddChildWindow` 0x600D30). An enabled child is drawn, ticked and activated with its parent.
- `+0x158`: the `std::vector<IUIEvents*>` of event handlers (`AddEventHandler` 0x600CC0). The window owns them.

`SetEnabled(on, activate)` 0x6002A0. `Activate(on)` 0x6002C0 suspends or restores the blit surfaces.

Static initialisers [V]: 0x5EA7C0 / 0x5EBF60.. / 0x5F4660 / 0x5FC1A0 / 0x5FC5B0 fill math-header constants of each translation
unit: `g_0x7C7CF8` / `g_0x7C7D28` / `g_0x7C7E00` / `g_0x7C7E28` / `g_0x7C7E50` = 1.0f, `g_0x7C7D20` = 2 pi, `g_0x7C7D24` = pi/2.
Nothing reads them.

### 5.2 Vtable slot conventions [V]

`CUIWidget` primary vtable (25 slots):

- 0 deleting dtor; 1..17 `CObject3D`;
- **18 Build** (empty; used by `UIFrameWidget::BuildFrameMesh`);
- **19 Activate(on)**;
- **20 Draw(renderGlobals)** (the 3D pass: quads + figure holders);
- **21 UpdateHover** (the tooltip states from the cursor);
- **22 BlitSurfaces** (the 2D pass);
- **23 UpdateHoverAndButtons** (hover + tooltip blits);
- **24 Tick** (the per-frame logic).

`CUIWindow` (42 slots) passes 19..24 on to the enabled children, and adds:

- **25 OnOpen** (pure; called by Push / Replace); **26 OnClose** (pure; called before delete);
- 27 `OnChildClosed(code)`, 28 `OnItemsChanged(a, b, c)`, 29 / 30 `OnUnitAdded`, 31 `OnEndOfGame`, 32 `OnSay(id, hash, 0)`,
  33 `OnNamedValue(name, value)`, 34 `OnBriefing`, 35 `TryAutosave -> bool`, 36 `OnLobbyListChanged`, 37 `OnLobbyRef`;
- 38 / 39 screen-specific setters (`SetField22C` / `SetField2A0`), 40 `OnSaveToSlot`, 41 `GetTutorialName -> char*`.
- The defaults are 0x5795A0..0x579680 (empty / 0).

The 55-slot screens (0x74091C, 0x740A2C, 0x740D18, 0x74214C) add 42..54: 45 `GetHelpRect`, 50 `GetHeroIdAt`, 53 returns 0.0,
the rest are empty defaults (0x5F6370..).

The `IUIEvents` sub-object (13 slots, base 0x7401D0; defaults 0x5E2800..0x5E28B0, 0x5EA800 / 0x5EA840):

- 0 deleting dtor thunk (`this - 0x94`);
- **1 Deactivate**;
- **2 OnLButtonDown(keys, x, y)**, 3 OnLButtonUp, 4 OnMouseMove, 5 OnRButtonDown, 6 OnRButtonUp;
- 7 OnLButtonDblClk (the default calls 2), 8 OnRButtonDblClk (the default calls 5);
- **9 OnKeyDown(vk, repeat, flags)**, 10 OnChar, 11 OnKeyUp;
- 12 OnMouseWheel(keys, delta, x, y) -> int.

### 5.3 Event dispatch (`CUIWindow::Dispatch_*`, sub-object slots 1..12, 0x601110..0x601A60) [V]

1. `this->handled (+0x9C) = 0`.
2. For every handler of `+0x158`: its handled byte (`+8`) is cleared and the slot is called. The loop stops when a handler sets
   its byte.
3. Then the sub-object slot of every **enabled** child window is called. For mouse events, only the children whose rect
   contains the point (`PointInside` 0x5FFD30, with the point unscaled to UI units). For key events, all of them. The first child
   that reports "handled" ends the loop, and the flag goes up to the parent.
4. `Deactivate` (slot 1) goes to every handler and every child.

A screen's own `OnLButtonDown` usually calls the dispatch first. Then it tests its buttons with `ButtonAtPoint(x, y)` 0x5FFCC0
(`UIButton::HitTest` 0x5FC8F0: a rect or a polygon in UI units; the origin `+0x28/+0x2C` is subtracted for scrolled lists) and
plays `UI_PlaySound` 0x5F7E60 (`buttons\*.wav`).

### 5.4 The draw path [V]

- The 3D pass (`CUIWindow::Draw` 0x600EF0) runs only when `CInterface +0x30` is set. The render target is the renderer's
  current one.
  - `CI3DFigure::Draw` 0x5E6D90 for every quad of `+0x108`: material `+0x27C`, texture `+0x280`, constant diffuse
    `0xFF000000`, the scale matrix `+0x23C` on top of the model matrix.
  - `CI3DFigureHolder::RenderAnimated` 0x5FC2F0 for `+0x138` (animated with `timeGetTime / 67`).
  - Then the enabled children.
  - `CUIWindow::Update` 0x600F70 wraps the hover pass with alpha-ref 1.
- The 2D pass: `CUIWidget::BlitSurfaces` 0x5FECC0 calls `CUIBlitSurface::Blt` 0x5FDA80 for every visible surface
  (`DDBLT_WAIT`, or `DDBLT_KEYSRCOVERRIDE` with `+0x34` when flag 1 is set), clipped to the screen.
- Text:
  - `CUIBlitSurface::DrawText(text, rect UI units or empty, DT flags, colour BGR, shadow, font 0..2)` 0x5FDE20 (253 callers):
    GDI `DrawText` on the surface's DC, with a transparent background. A black shadow is drawn first at (1, 1).
  - `DrawWrappedText(text, rect, maxLines, flags, colour, lineHeight, shadow)` 0x5FDFA0: word wrap by
    `CInterface::MeasureText`. It returns the height.
  - `DrawFrameRect` 0x5FDCB0, `FillColor` 0x5FE370 / `FillBackground` 0x5FE2F0, `GetPixel` 0x5FD240 (region picking on the
    world map).
  - `GetDC / ReleaseDC` 0x5FDC00 / 0x5FDC60, under the DirectDraw critical section ("Can't get surface's DC.").

### 5.5 `UIQuadMesh` - the quad builders (a `CI3DFigure`; own vertices `+0x1C0` SoA blocks of 4, normals `+0x1D0`, `{vertex, 0, uv}` triplets `+0x1E0`, indices `+0x200`, uvs `+0x210`, scale `+0x23C`) [V]

The mesh format is the same for all builders [V]:

- The vertices are SoA blocks of 0x40 bytes `{x[4], y[4], z[4] = 0, w[4] = 1}`, in UI units / `scale` (y down).
- The normal block `+0x1D0` is one block `{0, 0, 1, 1}`.
- The **index list `+0x200` indexes the 6-byte triplets `+0x1E0`** `{vertex index, 0, uv index}`, not the vertices. So one
  vertex can carry several uvs.
- The uvs `+0x210` are `(u / 256, 1 - v / 256)` from texel coordinates.
- The colour arrays `+0x138 / +0x148` are sized 4.
- Position: the centre builders use `SetScreenPos2D` of the rect centre, the others of their origin. The uniform scale is
  `+0x23C / +0x250 / +0x264 = z * k * scale / 400`.

| Builder | Arguments | Geometry |
|---|---|---|
| `InitRect` 0x5E70E0 (202 callers) | z, scale, x, y, x2, y2, u0, v0, u1, v1 (ints) | 4 vertices `(-hw, -hh), (-hw, hh), (hw, -hh), (hw, hh)` with `hw = (x2 - x) / 2 / scale`. uvs `(u0, v0), (u0, v1), (u1, v0), (u1, v1)`. Triplets `(i, 0, i)`, indices `0 1 2 1 3 2`. `u1 < u0` mirrors (both are shifted by -1) |
| `InitGrid` 0x5E7680 | + cols, rows | `(cols + 1)(rows + 1)` vertices, row-major from the **top-left** corner (the position is that corner). Cell `(c, r)` = the triplets `(v, uv0), (v + cols + 1, uv1), (v + 1, uv2), (v + cols + 2, uv3)` with the same 4 uvs (tiled). Indices `4k + {0 1 2 1 3 2}` |
| `InitBorderStrips` 0x5E7D60 | z, scale, l, t, r, b, border (float), u0, v0, u1, v1 | **8** vertices: block 0 = outer TL, inner TL, outer TR, inner TR; block 1 = outer BR, inner BR, outer BL, inner BL (inner = inset by `border`). 16 triplets = 4 trapezoid strips **top, right, bottom, left** (strip s uses the vertices `2s .. 2s + 3`; the last wraps to 0 / 1). Each strip has the whole uv rect: v runs from the outer edge (v0) to the inner edge (v1), u along the strip. The corners are mitred |
| `InitBorderRing` 0x5E8450 | same | 8 vertices (0..3 outer TL, BL, TR, BR; 4..7 inner, same order). 8 uvs: outer = the uv rect; inner = inset by `border * (u1 - u0) / (r - l)` and `border * (v1 - v0) / (b - t)` texels, so the texture's own border lands on the frame border. 8 triangles `0 4 2, 4 6 2, 2 6 3, 6 7 3, 3 7 1, 7 5 1, 1 5 0, 5 4 0` |
| `InitDisc` 0x5E8C60 | z, scale, cx, cy, radius, n, uc, vc, ur (ints) | n vertices `radius / scale * (cos, sin)(2 pi i / n)` (no centre vertex). The uvs are a **circle** `(uc + ur cos, vc + ur sin)` in texels, not a uv rect. Fan `(0, i + 1, i)` for i = 1 .. n - 2 |
| `InitRing` 0x5E91F0 | z, scale, cx, cy, radius, n, thickness, u0, v0, u1, v1 | 2n vertices (outer / inner at angle i), n quads: triplets `(2i, uv0), (2i + 1, uv1), (2i + 2, uv2), (2i + 3, uv3)` (the last wraps), indices `4i + {0 1 2 1 3 2}`. v runs from outer to inner, u along the angle |
| `InitTriangle` 0x5E99D0 (`InitQuadUV`) | z, scale, x0, y0, x1, y1, x2, y2, u0, v0, u1, v1, u2, v2 | **One triangle** (indices `0 1 2` only). Corner 0 is the origin (the position). Corners 1 and 2 give the two edge vectors `(xi - x0, yi - y0) / scale`, stored at the mesh +0x1C0. The uv table (+0x210) gets `u / 256, 1 - v / 256` for corners 0..2 in the same order. The 4th vertex and its uv are (0, 0): padding of the SoA block, not derived. Callers draw pointer arrows (`CHudClockStrip::Build` 0x648520 (`CUIWindow_648520::Build`): `(0, 0), (17, 11), (17, -11)`) and the quest-log marker (`CQuestLogWin::Rebuild`) |
| helpers | `SetUniformScale` 0x5E7060, `SetScaleY` 0x5E7090, `BindOwnArrays` 0x5EA150, `CloneQuadMesh` 0x5FF460 | |

Every builder ends the same way:

- **Every** uv gets the shift `u += 1/512`, `v -= 1/512` (= +0.5 texel on both pixel coordinates). This is texel-centre
  sampling, not an inset towards the centre.
- `BindOwnArrays` copies the own arrays to the draw pointers `+0x9C..+0xC8` and sizes the colour arrays.

### 5.6 `CUIBlitSurface` (0x38 bytes, vt 0x740F28) [V]

The constructors: `CUIBlitSurface(ui, l, t, r, b, flags, scale)` 0x5FCC00 (49 callers), `_rect` 0x5FCDD0, `_texture(name)`
0x5FCF80 (picture backgrounds). The fields:

- `+0x10`: a **system-memory** `CDXDirectDrawSurface` of the rect's pixel size. It is cleared with `DDBLT_COLORFILL` to the
  colour `+0x34`.
- `+0x24`: the rect in screen pixels (scaled from UI units).
- `+0xC`: flags. 1 colour-keyed, 2 no source rect, 4 visible.

`SuspendOrRestore` 0x5FD7A0 copies the pixels to a heap backup `+0x1C` and releases the DirectDraw surface (counters
`g_0x7C7E74` = bytes stored, `g_0x7C7E78` = surfaces). Every screen below the top one keeps its surfaces like that.

Other methods: `SetVisible` 0x5FD760, `MoveTo` 0x5FE400, `SetRect` 0x5FD3A0, `StretchTo(w, h)` 0x5FD440, `BlitToBack`
0x5FD3D0, `ToGrayscale` 0x5FE440.

### 5.7 Buttons and tooltips [V]

`UIButton` (0x34 bytes):

- The hit area is a rect, `SetRect(l, t, r, b)` 0x5FC9E0 (157 callers), or a polygon (`AddPoint` 0x5FCA70; enabled from 3
  points). `Clear` 0x5FCA40.
- The origin is `+0x28 / +0x2C`.
- The tooltip `+0x30` is a `CTooltipControl` (0x184 bytes). `SetTooltipById(key)` 0x5FC730 (95 callers) reads `tip %d` from the
  text manager. `SetTooltipText` 0x5FC690. The state `+0x180`: 0 idle, 1 hover begun, 3 left.

`CUIWidget::UpdateHover` 0x5FEBF0 feeds the cursor (`CInterface +0x68 / +0x6C`) to the tooltip of every button each frame. The
tooltip shows after `ToolTip_Time`. `IsTooltipActive` 0x5FC660.

### 5.8 Figures, unit previews and portraits [V]

`CI3DFigureHolder` (4 bytes = one `CObject3D*`):

- `Load(model, textures)` 0x5FC1F0 creates a world object of kind 0x33 with the flag `0x4000000` (UI object) at (0, 0, 3). It
  loads the model, the materials and the animation.
- `SetAnimationByName` 0x5FC3D0 / `ByIndex` 0x5FC3B0.
- `ShowPart` 0x5FC4C0 / `ShowAllParts` 0x5FC4F0 use the flag 0x80 on the parts: show clears it, hide sets it.
- `SetScreenPos2D` 0x5FC450; `RenderAnimated` 0x5FC2F0 (the camp and lobby heroes).

`LoadPictureTo256Target` 0x5EC020 decodes a `.mmp` into a 256x256 A1R5G5B5 render target. `CUIWidget::BlitPictureIntoTexture`
0x5FFFB0 writes a picture into a region of an existing texture (slot art, speaker portraits).

The three "UIUnitPreview" functions draw straight into the frame, not into a render-target texture [V]:

**`UIUnitPreview::Render(renderGlobals, unit, yaw, x, sixRects)` 0x5EC300.** Callers: `CCampScreen::Draw` tab 0 (the hero at
x = 400 with `sixRects`) and `CCampScreen2::Draw` (x = 555 or 400). Steps:

1. It flushes the vertex buffers.
2. `IDirect3DDevice7::Clear` of the **depth** (plus the stencil when the device has one) over the whole target. Then again over
   the preview rect(s): UI `(200, 100)-(600, 500)` when `x <= 400`, else `(410, 100)-(700, 500)`, or the six rects of the tables
   0x7402F8 / 0x740310 / 0x740328 / 0x740340. So the unit draws over the UI quads.
3. It saves the unit's position and quaternion, sets the unit flag 0x800, and animates it with `vt[25](timeGetTime / 1024 * 15)`.
4. It places the unit at the view-space point `((x / 400 - 1) * k * 6, 1.0113, 6)` (depth 6, feet at UI y = 440), with
   `quat(y axis, yaw) * quat(x axis, pi/2)`. When `x > 400` it adds a further `quat(-z, 0.15 * pi/2)` turn.
5. During `vt[22] Draw`: the material colour scale (`+0x94` -> `+0xF0..+0xF8`) is 1.2, and texture stage 0 `MIPFILTER` = none.
   Then everything is restored.

**`UIUnitPreview::DrawItemFigure` 0x5ECA10 (`GetOrCreatePortrait`)** draws the **3D item icon** of an inventory or camp slot.
Callers: `UIInventoryWin::Draw`, `CCampBar(2)::Draw`, `CCampQuickBar::Draw`, `CCampTrade/Repair/SpellConstr/ItemConstrWin::Draw`.

- The slot descriptor is `{item, x, y, z, size, kind}`.
- The item's `vt[20]` model name -> the figure cache `std::map<name, {figure, time}>`. On a miss: `GetDefaultQuad` 0x5EBFB0 +
  `TrimPortraitCache`.
- The item's `vt[19]` texture name -> the texture cache (`LoadPictureTo256Target` + `TrimFaceCache`).
- The figure is placed at `SetScreenPos2D(x, y, z)` with the scale `size * k * z * 0.0009375`. The material is the widget's
  `+0xEC`.
- On the first draw, a 0x18-byte spin state is attached to the item at `+0x1C` (vt 0x7403F8 `ItemLink`): `+8` speed, `+0xC`
  angle, `+0x14` a random glow phase in [0, 2 pi). (`ItemLink::Clone` 0x5ED710 writes the reference count before its null
  check, a harmless quirk of the original.)
- `kind == 9` (greyed): ambient 0.5, no spin, fitted to the slot by the figure bounds.
- Else ambient 1.0. An item with a spell at `+0x44` (weapon 0x3004 / armour 0x3005) gets a pulsing specular colour from the
  8-entry school table 0x740358 (render state `SPECULARENABLE` 0x1D is on while it is drawn).
- The hovered item (`== screen field`) spins up by `8 * dt` (at most 5 rad/s). dt = `Time_GetSeconds`, the render globals'
  `vt[6]` ms * 0.001 [I: the frame time]. The other items spin back to rest (`speed = (2 pi - angle) * 4` until < 0.1).
- Orientation: runes 0x3008 and 0x3007 cat 2 sub 3 / 4 = `quat(z, pi)` (no spin); weapons
  `quat(x, pi) * quat((1, 1, 0), angle)`; 0x3007 cat 2 sub 0..2 = `quat(x, pi)`; others `quat(x, pi) * quat(y, angle)`.
- A backdrop is drawn first: `InitRect` 70x70 at `z * 1.3` (uv 157..227 of texture 2).
- Runes with modifiers draw up to 8 small 35x35 icons around the figure, clockwise from the top, at `d = scaleX * 550 / z`
  (texture 1, an 8x8 atlas: `u = ((m - 1) & 7) / 8`, `v = -((m - 1) >> 3) / 8`).
- Finally, when `kind != 9` and the screen's `vt[43](item, kind)` returns 0, an untextured 70x70 overlay with the colour
  `0x82804040` (half-transparent dark red) at `z * 1.25` (`z * 0.8` for runes / scrolls) marks the item.

**`UIUnitPreview::DrawFaceFigure` 0x5ED7B0 (`PickFaceFigure`)** draws a hero's **face figure** (caller `CCampFaceBar::Draw`
0x629AF0, `CCampBar2::DrawFace`):

- The prototype name gives the `UnitsDb` entry. Its model name (`+0xE8`) selects the sex part when it is **equal** to `unhuma` /
  `unhufe`.
- The figure `infa%sme%dface` and the texture `face%s%02d` come through the same two caches.
- Ambient 1.0, orientation `quat(-x, (y - 300) * 0.001) * quat(x, pi)` (a slight tilt by the screen row).
- The same 70x70 backdrop, then the face.

### 5.9 The item / spell / perk info panels (`UIItemInfoWin`, 0x5EE440-0x5F2A00) [V]

`Create(x, y)` 0x5EE440 makes a 200x300 colour-keyed surface, 45 `infoitem_%d` labels (`+0x1C8`) and 25 `infoskill_%d` labels
(`+0x1DC`). The item shown is the only entry of the display `CParty` at `+0x150` (`SetItem` 0x5EE6C0).

`Refresh` 0x5EE760 picks the panel by the item kind (`+0x10`), the loot category (`+0x4C`) and the subtype (`+0x50`):

- 0x3007 cat 1 -> `DrawMaterialInfo` 0x5EFD90 (record `g_0x7C86D8[+0x54]`, `mattype_<NAME>` text, price / weight, resist lists
  over `+0x2C[7]`).
- cat 2 sub 0 / 1 / 2 -> `DrawWeaponArmorInfo` 0x5F0370 (`WeaponProto g_0x7C86F8` 0xB4 / `ArmorProto g_0x7C8718` 200 /
  `g_0x7C8738` 0x8C). Weapons: the `damage_%d` typed damage `%s %d-%d %s` from `+0x98[7]`. Armour: the resist lists from
  `+0x70[7] * +0x6C * 10`.
- sub 3 -> `DrawSpellInfo` 0x5F0B90 (`SpellProto g_0x7C8510[+0x54]`: `school_%d`, mana / range / area / duration).
- sub 4 -> `DrawPerkInfo` 0x5F1130 (`g_0x7C8530[+0x54]`).
- 0x3006 sub 8 -> `DrawItemOrSpellInfo` 0x5EF300.
- 0x3008, or Ctrl on a spell -> `DrawSpellItemInfo` 0x5EF5D0 (the `spell <code>` text section, the rune `modifier` lines).
- Else the generic panel (name, `matshort`, count, price, weight, durability for 0x3004 / 0x3005, the `loot_item` text).

Layout: `DrawWrappedText` draws the name in white at `(15, 10)-(185, 25)` (17 px lines). Then come 15 px lines in `0xA7D7E4`.
`FormatResistLists` 0x5F13A0 turns 7 floats into `{value, "dmg_%d" above, "dmg_%d" below}`. `DrawPerkDetail(record)` 0x5F1590
is the 26-case detail text of the skills window. Ctrl toggles the spell view (`UIInventoryWin::OnKeyDown / OnKeyUp` 0x5EE640 /
0x5EE680 -> `Refresh`).

The lines of each panel [V]. "Label n" = `infoitem_n` (the array `+0x1CC`, entry = offset / 4) or `infoskill_n` (`+0x1E0`).
The `CString::Format` arguments are lost in the decompiles; they were read from the machine code at every call site [V]:

| panel | lines (label: value) |
|---|---|
| generic (`Refresh` 0x5EE760, item `CItem`) | 37 Type: the kind text; 1 Material: `matshort` text x proto `+0x4C` Components; **0 Weight: item `+0x34`** (not the price); 2 Energy: item `+0x2C` manaMax (the spell's `+0x50` when enchanted); 14 Complexity: `+0x40` slots used / total; 3 Durability: `+0x20` / `+0x24`; weapons: 15 Damage: `+0x50` - `+0x50 + +0x54` + the `damage_%d` type; 20 Actions: proto `+0x6C`; 38 Attack change / 39 Defense change: the proto values via `ItemId_GetProto`; 10 Range: `+0x58` (ranged kinds) |
| `DrawWeaponArmorInfo` 0x5F0370 (prototype) | 37 Type; mattype text x proto `+0x4C`; 0 Weight: `+0x38`; 2 Energy: `+0x40`; 14 Complexity: `+0x44`; 3 Durability: `+0x48`; 15 Damage: `+0x90 * 10` - `(+0x90 + +0x94) * 10`; 20 Actions: `+0x6C`; 38 Attack change: `+0x84`; 39 Defense change: `+0x88`; 10 Range: `+0x8C` |
| `DrawMaterialInfo` 0x5EFD90 (material record) | 37 Type; 0 Weight: `+0x14`; 2 Energy: `+0x18` Mana; 14 Complexity: `+0x1C` Slots; 3 Durability: `+0x20`; 15 Damage: `+0x28` as `%.1f` (a factor) |
| `DrawSpellInfo` 0x5F0B90 (spell prototype) and `DrawSpellItemInfo` 0x5EF5D0 (a spell with its runes) | 37 Type; 7 Stamina: `+0x18` mana; 14 Complexity: `+0x44`; `school_%d` of `+0x10`; 8 Effect: `+0x2C` or label 28 "Constant"; 9 Speed: `+0x20` or label 21 "Immediately"; 10 Range: `+0x24` + label 26 "m"; 11 Area: label 22 "Target" when the flag `+0x3C & 0x10000000` is set, else `%.1f` + "m" (the prototype shows `+0x28`, the rune-built spell `pi * r * r` of its radius `+0x28`); 12 Duration: "Immediately" or `ticks / 15` as `%.1f` + label 27 "s"; 13 Targets: `+0x34` |
| `DrawPerkInfo` 0x5F1130 | 37 Type; 7 Stamina: `+0x10`; 14 Complexity: `+0x18` |
| `DrawPerkDetail` 0x5F1590 kind 0 (attributes) | strength: s0 Health: `StrengthRatio` %, s1 Encumbrance: `CarryWeight`; dexterity: s2 Stamina: `DexterityRatio` %, s3 Actions: `MoveSpeed`; intelligence: s4 Experience: `pow(1.04, int - 25) * 100` % (the decompile shows it as `atan2`), s24 Stamina points: `ManaCostFactor` % |
| `DrawPerkDetail` kinds 1 / 2 (skills) | kind 1: s5 Skill: `GetByteStat6CB(id)`, then id 0 / 1: s6 Attack: `SkillValue(id)`, id 2: s7 Damage: `PerkBonusA * 100` %; kind 2: s5 Skill: `GetByteStat6C8(id)`, id 0: s9 Use/Steal: `AttrSkill(0)` |
| `DrawPerkDetail` kind 3 (a perk family, value v = the level's perk `+0x34`; byte table 0x5F28F4 -> 11 handlers) | families 0..6: s10 Attack bonus: v; 7..14: s11 Knowledge: v; 15: s12 Night vision: (v + 100) / 2 %; 16: s14 Health: v + 100 %; 17: s15 Stamina: v + 100 %; 18: s16 Regeneration v + 100 %; 19: s17 Restoration v + 100 %; 20: s3 Actions: v + 100 %; 21: s1 Encumbrance: v + 100 %; 22: s22 Backstab multiplier v + 300 %; 23..25: s23 Additional points: v; then s18 Cost (experience): `Perk_ComputeCost` (0x7FFFFFFF when negative) |


- `Refresh` order of tests: 0x3007 cat 1 -> material; 0x3007 cat 2 sub 0..2 -> weapon / armour; 0x3007 cat 2 sub 3 -> spell
  scroll; sub 4 -> perk; 0x3006 with proto subtype 8 -> `DrawItemOrSpellInfo`; **Ctrl (`CInterface +0x7C`) held and the item has
  a spell `+0x44`** (an enchanted item), or kind 0x3008 -> `DrawSpellItemInfo`; else the generic panel. Generic panel: the
  material record `g_0x7C86D8 + (objectId & 0xFFFF) * 0x50`, its name with spaces -> `_` and lower-cased gives the
  `matshort <NAME>` text ("Unknown" default); name (2 wrapped lines, white 0xFFFFFF, 17 px), `%s %s` line, then: 0x3006 whose proto
  `+0x10` is not `none` and every kind other than 0x3006 / 0x3007 / 0x3009 -> `%s %s x %d` material + count; all but 0x3009 ->
  `%s %d` **weight** (`+0x34`, label 0; the panel shows no price); weapons / armour / 0x3006 subtype 5 -> `%s %d` energy (the item's
  spell `+0x50` when enchanted) and `%s %d/%d` complexity; weapons / armour -> durability `%s %d/%d` (0 when `<= 0`); weapons -> the first non-zero of the 7 damage proportions
  names the type (`damage_%d`), `%s %d-%d %s`, then three `%s %d` lines (labels 38 / 39; ranged kinds 5 / 6 of
  `CItemWeapon::GetDamageKind` print a different value on the last); armour -> `FormatResistLists(item +0x4C[7])`: label 25 +
  list 1, label 24 + list 2 when not empty; 0x3007 -> description + `loot_item` text (7 lines), others the description (4
  lines) and, for enchanted weapons / armour / 0x3006 sub 5, the spell's `spell <name>` title (`%s %s`) and label 6.
- `DrawMaterialInfo` 0x5EFD90: record by item `+0x54`; `%s %s`, label 17 + `mattype_<record +4 upper>` text, four `%s %d` and
  one `%s %.1f` lines, label 4 + resist list 1, label 24 + list 2, description (4 lines).
- `DrawWeaponArmorInfo` 0x5F0370: proto table by item `+0x50` (0 weapon `g_0x7C86F8` 0xB4, 1 armour `g_0x7C8718` 200, 2
  `g_0x7C8738` 0x8C) and index `+0x54`; `%s %s` (`mattype_` of proto `+0x10`), `%s %s x %d`, `%s %d` lines (fewer for sub 2);
  weapons: damage type from proto `+0x98[7]`, `%s %d-%d %s`, two `%s %d`, a third for proto kind `+0xC` 5 / 6; armour: resist
  floats `proto +0x70[i] * proto +0x6C * 10`.
- `DrawSpellInfo` 0x5F0B90 (scroll) and `DrawSpellItemInfo` 0x5EF5D0 (rune / Ctrl view) share the layout: name, `%s %s`, two
  `%s %d`, label 18 + `school_%d`, mana `%s %d` (or `%s %s` when proto byte `+0x7B` is 0), range `%s %d` when speed >= 1 else
  `%s %s`, `%s %d%s`, area `%s %.1f%s` (or `%s %s` when spell flag 0x10000000), duration `%s %.1f%s` when >= 2 else `%s %s`, `%s
  %d`, description (4 lines). The rune view adds label 19 and the modifier names (perk table `g_0x7C8530`, 0x24 records, index
  `perk code - 1`; name = the third value line of the `modifier <name>` text section, "?" default) joined by `, ` (trailing
  separator trimmed) in 3 wrapped 16 px lines. From the machine code [V]: per modifier the line gets `" "` appended (0x700D4C),
  the name defaults to `"?"` (0x700AF9 assigns), is read as the third line of `modifier <code>`, and `name + ","` is appended; after the
  loop the trailing `","` is trimmed and `"."` appended ("<label 19> Fire, Ice.").
- `DrawPerkDetail(record {kind, id, slot, ?, unit, name})` 0x5F1590: kinds 0..3 title from the `perk <name>` section, 4..7
  from `<name>` / `<name>_desc` texts. Kind 0 = attribute (id 0 strength: `UnitStats_StrengthRatio` `%s %d%%` + `CarryWeight`;
  1 dexterity: `DexterityRatio` + `MoveSpeed`; 2: the experience value `pow(1.04, int - 25) * 100` (an `atan2` in the decompile, see the table) + `ManaCostFactor` `%s %d%%`), kind 1 = skill
  (`UnitStats_GetByteStat6CB`, `SkillValue` / `PerkBonusA`), kind 2 = `GetByteStat6C8` + `AttrSkill`, then 13 lines of
  description. Kind 3 = perk family: the name with a trailing `0` trimmed and the level suffix appended finds the perk in
  `PerksDb` (`g_0x7AF268`, 0x44-byte records); `family = index / 3` (the 26 cases) and the three levels `3 family .. 3 family +
  2` are listed: level name, label 21 (right-aligned "owned" mark) for levels below the owned count (`record +4`), the family's
  value line (`"     %s %d"` for families 0..14 and 23..25, `"     %s %d%%"` for 15..22: 5-space indented) and a `Perk_ComputeCost` line (`"     %s %d"`, rect widened by 15);
  then 6 description lines. Kind 4 = equipment-slot resists: label 25 and the 7 damage types summed over 3 values of the unit's
  slot record `unit +0x11C + slot * 0xF4` (stride 0x48).

## 6. What is not known

Nothing in the framework is open in the sense of an unread function. These points are still not settled:

- Two values are inferred, not read directly: the multiply `dt * g_0x784758` in the client accumulator of the frame loop (2.3),
  and that the dt of the item spin is the frame time (5.8) [I].
- `CamCtlClassic` and `CamCtlSimple` cannot be tested in the game. They have no creator, and their vtables are referenced only by
  their own methods [V], so they are dead code and the game uses only `CamCtlFree`. No path reaches them (3.5).

## 7. Corrections to earlier notes

This page was written on 2026-10-31 from the decompiles. It corrects the earlier notes in `findings.md` (the sections
0x5E2000 .. 0x602000), `flows.md`, `game-memory.md` ("Camera", "Console") and `game-exe-analysis.md` (console). Its function and
structure rows were first kept in batch files and are now merged into `functions.tsv` / `structs.tsv`.

- This page (2026-10-31): "the y flip of the UI pass is not located". It was found on 2026-11-07: matrix stack 7 holds
  `Mat4_FlipY` 0x4F1330 (renderer.md 2.3).
- `findings.md` 0x5FD000: "`+0xB4/+0xB8` enabled elements, `+0xC4..+0xC8` child windows, `+0xEC` layer, `+0xF8` element array
  (figures from the device)" - wrong: `+0xA0..+0xD4` are zero in the ctor, `+0xEC / +0xF0 / +0xF4` are materials, `+0xF8` is the
  **texture** array, `+0x148` the child windows, `+0x158` the handler vector; there is no layer field. "`DispatchSlotN` forward to
  children first, then to elements whose rect contains the point" - it is **handlers first, then children by rect**.
- `findings.md` slot guesses "18 Build?, 24 Update, 25 Build/OnOpen, 27 OnCommand": 18 is a build hook only `UIFrameWidget`
  uses, 24 is `Tick`, 25 `OnOpen`, 27 `OnChildClosed(result code)`; script commands go through `HandleScreenCommand` -> slots
  32 / 34 / 31, not 27.
- `findings.md` 0x5EE000: "`UIHitRegion`" = `UIButton` (the 0x34-byte record at `+0x128[]`); "`CUIBlitSurface` = widget
  background" = any GDI text / picture surface.
- `flows.md`: `DDraw_ProbeDevice` is `App_ProbeDirectX` 0x45E310 (the DX level, not a device probe); `CSoftCursor::Reset`
  0x5E6260 is `Start` (it starts the cursor thread); `CInterface::Render3D` 0x5F5220 is `Render3D`; `CCamera::ClampPitch`
  0x40D710 is `LevelRoll` (it removes roll; the pitch clamp is in `Update`); `CCamera::SaveKeyframe` = `RecordKeyframe`,
  `UpdateFlyPath` = `PlayCamFile`; `CSoftCursor::AddFrame` has one caller family (`Cursors_Register`), not 49.
- `game-memory.md` console: `+0x2C` is the selection anchor, not the input length; `+0x04` is the surface pointer (set while
  open) - consistent. Camera: the four scanned addresses are `CCamera` fields (3.6).
- `game-exe-analysis.md` console: `GodMode`, `KillUnit`, `Teleport`, `KillScript`, `give items / quests` are **script** functions
  reachable through `@expr`, not console commands (the command tables are listed in 4.7); the console key is scancode 0x29.
- `functions.tsv` names fixed here: `CCamera::GetPositionXYZ` -> `GetNearFarFov`; `CCamera::FreeLists` -> a deque dtor;
  `TextureDecode1 / 2` -> picture-to-surface loaders; `UIQuadMesh::InitN / InitStrip / InitFrame8 / InitFrame16` ->
  `InitDisc / InitRing / InitBorderRing / InitBorderStrips`; `Array84_GetAt / Array36_GetAt` -> `SpellProtoTable_GetAt /
  PerkProtoTable_GetAt`; `UIHandler7403F8` -> `ItemLink`; `MapData / Record2C / 5C / 3C` -> `MapInfo / MapAllodRecord /
  MapZoneRecord / MapExitRecord`; `StringFloatMap_*` -> `NamedFloatMap_*`.

Deep-read round 2026-11-06 (30 functions; wrong -> right):

| File / place | Wrong | Right |
|---|---|---|
| this page 3.6, `structs.tsv` was right | `CCamera +0x104` pitch "(degrees)" | radians; only the settings limits are degrees (`pi / 180` per clamp) |
| this page 3.6 | distance spring "`1.1 * dt` of the excess" | `excess * 1.1 * dt / (hard - soft gap)`; with the defaults the hard max 80 < soft max 100, so the zoom stops at 80 |
| this page 2.5, `structs.tsv` AppSettings +0x0 note | values flat under `HKCU\...\EvilIslands`, "the registry uses the value names only" | one subkey per section (`Camera Settings` ...); fog start / end are the values `LOD1` / `LOD2` |
| this page 2.1 step 4 | `-benchmark_` / `-devicetarget_` set their settings | they are written before `ReadFromRegistry`, which overrides them whenever the value exists (live 2026-11-07: started with `-devicetarget_1`, registry DrawingTarget 0 -> `g_0x79BC9C` = 0) (always after the first run) |
| this page 2.1 step 9 / 11 | "software device -> 16 px cursors", "small set when `g_0x784756`" | `Cursors_Register` always gets small = 0 (`main` and `App_WndProc`): the `sm_cursor_*` set is never used |
| this page 2.3 | reactivation "re-query the primary surface" | `IDirectDraw7::RestoreAllSurfaces`; server and client ticks interleave, the in-world client ticks only on a received packet |
| this page 2.6 | `#allod <n>` / `#zone <n>` / `#exit <n>` counts, kind words brief / camp / base, `#maps` 2 names -> +0x20 / +0x24 | one record per line with a name; kinds game / edge / brief; `#maps` = 2 ints then 2 picture names |
| this page 4.6 | `AddMessage(text, colour)` colours the line; node `{text, colour codes, time, surface}` | the colour argument is unused (lines start white; only `^N`); the list entry keeps the plain text only |
| this page 1 (texture uv) | uv "inset by 1/512 towards the centre" | the same `+1/512, -1/512` shift on every uv (+0.5 texel, texel-centre sampling) |
| this page 5.5 | `InitBorderStrips` 16 vertices; `InitDisc` with a uv rect; `InitQuadUV` "one quad" | 8 vertices (16 triplets), strips top / right / bottom / left; `InitDisc` takes a uv circle (`uc, vc, ur`); `InitQuadUV` is one triangle (rename `InitTriangle`) |
| this page 5.8 | `UIUnitPreview::Render` draws into a render-target texture for the inventory / trade; `GetOrCreatePortrait` = unit portraits; `PickFaceFigure` only picks a name "by prototype" | `Render` draws the camp hero straight into the frame after a depth clear; `GetOrCreatePortrait` draws the 3D item icon of a slot (rename `DrawItemFigure`); `PickFaceFigure` draws the face figure, the sex test is equality on the model name (rename `DrawFaceFigure`) |
| decompiles | one name `CString::operator_LPCSTR` | two functions: 0x700AF9 assigns, 0x700D4C appends (rename `operator_plus_assign_LPCSTR`) |
| this page (case folding) | "upper-cased" for the names folded by 0x700EFE | lower-cased: 0x700EFE (misnamed `CString::MakeUpper` until 2026-11-06) calls `_mbslwr` (LCMAP_LOWERCASE); the real MakeUpper 0x700EEC has no caller |
| this page 2.7 / `functions.tsv` (T7 g07) | `ReadWord` reads the next word; `SkipToSectionEnd` skips to the section terminator; `ReadLines` reads lines until a terminator; `ReadUntilHash` skips whitespace | `PeekWord` never moves the cursor; `SkipLineAndComments` skips one line plus the `##` lines; `ReadLines` reads one line into words, arg 2 = advance flag; `ReadUntilHash` copies everything up to `#` |
| `functions.tsv` (T7 g07) | `CTextManager::ClearArchives / FindInArchives`, `TextArchiveList::Add` on the manager | methods of the archive list `+0x1C`: `TextArchiveList::Clear / OpenFile`; `CloseAllArchives` 0x4DEDE0 and `HasFile` 0x4DECE0 are dead |

Questions that this page listed as open and that are now settled (the facts are in the main text):

| Old open question | Settled | Where now |
|---|---|---|
| `InitQuadUV` argument order | [V] deep-read 2026-11-06: `(z, scale, x0, y0, x1, y1, x2, y2, u0, v0, u1, v1, u2, v2)`; the index list is only `0 1 2`, so it is **one triangle**, not a quad (functions.tsv now `UIQuadMesh::InitTriangle`) | 5.5 |
| `InitBorderStrips` strips 3 / 4 | [V] deep-read 2026-11-06: both vertex blocks decoded, 8 vertices, strips top / right / bottom / left | 5.5 |
| The console handler bodies 0x5DD920..0x5E0A10 "were not decompiled as functions (undefined code); the names come from the strings they use" | [V] 2026-11-03: the 21 handlers are Ghidra functions, named `Console_*` in functions.tsv | 4.7 |
| `GetGroundPoint` / `ShowPart` / `ItemLink::Clone` fall-throughs | [V] 2026-11-03: the typed re-exports have proper returns; `ShowPart` 0x5FC4C0 and `ItemLink::Clone` 0x5ED710 match their machine code exactly | 3.6, 5.8 |
| The static initialiser globals | [V] generic sweep 2026-11-01: per-TU math-header constants, unreferenced | 5.1 |
| MapZoneRecord fields / allod +0x18 | [V] from `MapInfo_Load` 0x45EA20 and a real `map.txt`. The ints at +0x20 / +0x24 are NOT strings: the old rows were wrong. The allod record's "CObject" at +0x18 is a **CDWordArray of zone indices** | 2.6 |
| `CSoftCursorFrame::CreateFromMmp` | [V] from the machine code (2026-11-06): square frames, the AND mask from colour key black. The old "0x7C-px frames" was the `DDSURFACEDESC2` size 0x7C | 3.3 |
| Short strings below the strings-dump threshold (2026-11-06) | Settled the same day by a byte read of the exe: `0x787BE8` = "7", `0x78DCFC` = "#", `0x78DCF8` = "##" | 2.7, 4.6 |
| The `CString::Format` arguments of the `UIItemInfoWin` panels (2026-11-06) | [V] from the machine code at every call site, 2026-11-06 | 5.9 |
| The font sizes of `CInterface::Init` | [V] machine code 0x5F4A7F..0x5F4B7F, 2026-11-06 | 4.1 |
| `CSoftCursor::ComposeFrame` operands (2026-11-06) | [V] machine code 0x5E5E9F..0x5E5EC6 / 0x5E5F8B..0x5E5FAE, 2026-11-06 | 3.3 |

Other history: sections 2.6, 2.7, 3.3 (`ThreadProc`), 3.6 (`Update`), 4.1, 4.6, 5.5, 5.8 and 5.9 come from the deep-read round
of 2026-11-06. The readers of 2.7 come from the T7 g07 round. The `-devicetarget_` registry override of 2.1 and the call count
of 2.3 were checked live on 2026-11-07. In 2.7, `PeekWord` was named `ReadWord` and `SkipLineAndComments` was named
`SkipToSectionEnd` before that round, and 0x700EFE was misnamed MakeUpper until 2026-11-06. In 5.5 the builders
`InitBorderStrips`, `InitBorderRing`, `InitDisc` and `InitRing` were named InitFrame16, InitFrame8, InitN and InitStrip.

Names this page used earlier, with the `functions.tsv` name at the same function:

| Old name on this page | `functions.tsv` name |
|---|---|
| `UIQuadMesh::InitQuadUV` 0x5E99D0 | `UIQuadMesh::InitTriangle` |
| `UIUnitPreview::GetOrCreatePortrait` 0x5ECA10 | `UIUnitPreview::DrawItemFigure` |
| `UIUnitPreview::PickFaceFigure` 0x5ED7B0 | `UIUnitPreview::DrawFaceFigure` |
| `DInput_Create` 0x65EAD0 | `DInputMouse::Create` |
| `UnscalePoint` 0x5F7E30 | `UiScale::UnscalePoint2` |
| `Game_SessionTick` | `Session_ProcessRequest` 0x57C700 |
| `CMusicSystem::SetTrackPath` | `CSoundManager::MusicSetPath` 0x6BAE20 |
| `CSoundManager::PauseAllSamples` | `CSoundManager::PauseAll` 0x6B7320 |
| `LobbyClient::OnAddressLine` | `LobbyClient::OnChatLine` 0x41E5D0 |
| `CPlayerClient::SendMsg30_IdList` / `SendMsg31_IdList` | `CPlayerClient::SendMsg30_Move` 0x66A7D0 / `CPlayerClient::SendMsg31_Attack` 0x66A880 |
| `CUIWindow_648520::Build` | `CHudClockStrip::Build` 0x648520 |
| `CCampBar2::DrawFace` | `CCampFaceBar::Draw` 0x629AF0 |

## 8. Function index (the full purposes are in `functions.tsv`)

Application: `main` 0x456440 WinMain; `App_MessageBox` 0x4560D0; `App_LoadMapAndScript` 0x456140; `App_SetQuitAllowed` 0x455F10;
`App_PostQuit` 0x455F20; `App_HandleInputMessage` 0x457970; `App_WndProc` 0x457D40; `App_RenderFrame` 0x458010; `App_PumpMessages`
0x458220; `Movies_PlayIniList` 0x458270; `FactoryMap_Register` 0x458570; `NamedParty_New` 0x457740; `CGSPlayer_New` 0x457850;
`AppSettings::AppSettings` 0x458870 / `SetDefaults` 0x458DA0 / `ReadFromIni` 0x459100 / `WriteToIni` 0x45A380 / `ReadFromRegistry`
0x45B210 / `WriteToRegistry` 0x45C560 / `~AppSettings` 0x458730; `App_ProbeDirectX` 0x45E310; `MapInfo_Load` 0x45EA20 /
`LoadBoth` 0x45EA00 / `dtor` 0x45E6F0; `NamedFloatMap_Get / Set / Remove / Read` 0x460AF0 / 0x460BC0 / 0x460DB0 / 0x460FE0;
`IsHeroId` 0x4613A0; `Net_TickAll` 0x4122D0; `GSWorld::GetLastError` 0x456360; `App_OutOfMemoryHandler` 0x455A30.

Text / system info (2.7): `CTextManager::OpenText` 0x4DEFC0, `CloseText` 0x4DF020, `SeekSection` 0x4DF030, `SkipLineAndComments`
0x4DF510, `SkipLine` 0x4DF6E0, `PeekWord` 0x4DF770, `ReadLineValue` 0x4DF8D0, `ReadLines` 0x4DFCB0; `CSysInfo::Init` 0x4DDF05,
`CollectInfo` 0x4DDF28.

Key bindings: `KeyBindings_Load` 0x462C10, `Save` 0x462DF0, `FindKeyByAction` 0x462F70; `DInputMouse::Create` 0x65EAD0
(`DInput_Create`), `DInputMouse::Acquire` 0x65EC70, `GetState` 0x65ECB0.

Camera: `StaticInit_CCamera` 0x40C880; `CCamera::CCamera` 0x40C8B0; `dtorBody` 0x40CE60; `Init` 0x40D190; `Done` 0x40D1D0;
`InitFromSettings` 0x40D0A0; `GetNearFarFov` 0x40D380; `FollowObject` 0x40D3B0; `FollowUnitId` 0x40D420; `TurnTowardsCarrier`
0x40D470; `LevelRoll` 0x40D710; `Terrain_SampleHeightBox` 0x40D9B0; `SampleSmoothHeight` 0x40DB50; `CubicBSpline_SetCoeffs`
0x40E3D0; `Poly3_Eval` 0x40E440; `CubicBSpline_Eval3` 0x40E460; `AvoidObstacles` 0x40E4C0; `GetGroundPoint` 0x40E810;
`StartRecording` 0x40E910; `StopRecording` 0x40ECB0; `RecordKeyframe` 0x40EB60; `LoadCamFile` 0x40ECD0; `PlayCamFile` 0x40EFB0;
`SeekCamFileStart` 0x40F1B0; `SetScrollVelocity` 0x40F230; `SetRotateInput` 0x40F360; `SetPitchInput` 0x40F3C0; `SetZoomInput`
0x40F420; `StopMotion` 0x40F430; `SetTarget` 0x40F5C0; `MoveTarget3` 0x40F640; `MoveTarget` 0x40F7B0; `UpdateFromTarget` 0x40F8B0;
`Update` 0x40FB30; `OnWheelZoom` 0x4107A0; `SaveView` 0x410860; `LoadView` 0x4108D0; `SetYaw` 0x4109E0; `Read` 0x410AB0; `Write`
0x410C10; `LoadPresetsFromSettings` 0x410D10; `StorePresetsToSettings` 0x410D70; `SetFreeFlag` 0x410E50; `LookFromTo` 0x411060;
`SetDirection` 0x4110D0; `SetLeash` 0x411360; `AddShake` 0x4113A0; `ApplyPreset` 0x411470.

Message log / console / fade / cursor: `IUIEvents::*_Nop` 0x5E2800..0x5E28B0, 0x5EA800, 0x5EA840; `CUIMessageLog::CUIMessageLog`
0x5E26F0, `~body` 0x5E28E0, `Tick` 0x5E2990, `BlitSurfaces` 0x5E29E0, `AddMessage` 0x5E2A30, `OnKeyDown` 0x5E3230, `OnChar`
0x5E3550, `SetInputMode` 0x5E36C0, `RedrawInput` 0x5E3700; `CUIConsole::CUIConsole` 0x5E3CE0, `~body` 0x5E3DF0, `SetRect` 0x5E3E90,
`SetMaxLines` 0x5E3F90, `Blit` 0x5E3FC0, `SetVisible` 0x5E3FD0, `AddText` 0x5E4090, `OnKeyDown` 0x5E4180, `OnChar` 0x5E44A0, `OnKeyUp`
0x5E47E0, `RenderHistory` 0x5E4800, `RedrawInput` 0x5E4A10; `Console_ExecuteLine` 0x5DC620, `Console_Execute` 0x5DEF50, `ListVar`
0x5DEA00, `Give` 0x5DF0F0, `Fadeout` 0x5DF8E0, the other command handlers `Console_*` 0x5DD920..0x5E0A10 (4.7),
`CAcksDb::DumpScenack` 0x5DFDA0; `StaticInit_CSoftCursor` 0x5E4DD0; `CSoftCursor::Destroy` 0x5E4E00, `CSoftCursorFrame::
CreateFromMmp` 0x5E4EB0, `Destroy` 0x5E5160, `CSoftCursor::CSoftCursor` 0x5E51C0, `SetFrame` 0x5E5200, `SetMode` 0x5E5270,
`AccumulateMouseDelta` 0x5E52B0, `UpdateState` 0x5E52E0, `Draw` 0x5E54A0, `DDrawSurface_Blt` 0x5E5640, `ThreadProc` 0x5E5690,
`ComposeFrame` 0x5E5C40, `Init` 0x5E60B0, `Start` 0x5E6260, `Stop` 0x5E62E0, `AddFrame` 0x5E63F0, `Lock` 0x5E65F0, `Unlock` 0x5E6610,
`RestoreBackground` 0x5E6630, `SetPos` 0x5E6750, `SetSoftwareMode` 0x5E67B0, `FrameArray_SetSize` 0x5E6810; `Cursors_Register`
0x5DAEA0, `Cursors_StopAndRegister` 0x5DAE70; `ScreenFade::ScreenFade` 0x5E6990, `Draw` 0x5E69C0, `StartFade` 0x5E6B90.

Quads / controllers / previews: `CObject3D::SetScreenPos2D` 0x5E6FA0, `GetScreenPos2D` 0x5E7010; `UIQuadMesh::SetUniformScale`
0x5E7060, `SetScaleY` 0x5E7090, `GetScaleX` 0x5E70B0, `InitRect` 0x5E70E0, `InitGrid` 0x5E7680, `InitBorderStrips` 0x5E7D60,
`InitBorderRing` 0x5E8450, `InitDisc` 0x5E8C60, `InitRing` 0x5E91F0, `InitTriangle` 0x5E99D0 (`InitQuadUV`), `ResetVertices`
0x5E9F30, `BindOwnArrays`
0x5EA150; `SoABlockArray_SetSize` 0x5EA210, `UvArray_SetSize` 0x5EA380, `IndexArray_SetSize` 0x5EA4C0, `VertexUvMapArray_SetSize`
0x5EA600; `CamCtlClassic::*` 0x5EA810..0x5EABD0; `CamCtlFree::*` 0x5EACB0..0x5EB580; `CamCtlSimple::*` 0x5EB600..0x5EB790;
`UIKeyHandler741154` 0x5EB8A0 / 0x5EB8B0; `UIOrderClickHandler::*` 0x5EB8C0..0x5EBBC0; `IdArray::*` 0x5EBBE0..0x5EBDB0;
`UIUnitPreview::GetDefaultQuad` 0x5EBFB0, `LoadPictureTo256Target` 0x5EC020, `Render` 0x5EC300, `DrawItemFigure` 0x5ECA10 (`GetOrCreatePortrait`),
`DrawFaceFigure` 0x5ED7B0 (`PickFaceFigure`), `TrimPortraitCache` 0x5F2F20, `TrimFaceCache` 0x5F2F90; `PortraitCache_FindOrInsert` 0x5F3000,
`FaceCache_FindOrInsert` 0x5F3170; `CampScreen::CreateFrameWidget` 0x5EDD80; `UIFrameWidget::BuildFrameMesh` 0x5F2A90; `UIBar::
Layout` 0x5F2E00; `UICampHelp::Draw` 0x5F2910; `CRect::CRect` 0x5EC9F0.

Item info: `Item_IsUsable` 0x5EE130; `Party_TransferItem` 0x5EE1B0; `Party_MoveAllItems` 0x5EE2C0; `ItemLink::Clone` 0x5ED710;
`UIItemSlot::OnDropThunk` 0x5EE310; `UIInventoryWin::~body` 0x5EE380, `Draw` 0x5EE5C0, `OnKeyDown` 0x5EE640, `OnKeyUp` 0x5EE680,
`SetItem` 0x5EE6C0, `GetSelectedItem` 0x5EE720; `UIItemInfoWin::Create` 0x5EE440, `Refresh` 0x5EE760, `DrawItemOrSpellInfo`
0x5EF300, `DrawSpellItemInfo` 0x5EF5D0, `DrawMaterialInfo` 0x5EFD90, `DrawWeaponArmorInfo` 0x5F0370, `DrawSpellInfo` 0x5F0B90,
`DrawPerkInfo` 0x5F1130, `FormatResistLists` 0x5F13A0, `DrawPerkDetail` 0x5F1590; `SpellProtoTable_GetAt` 0x5F2EA0,
`PerkProtoTable_GetAt` 0x5F2EE0.

CInterface: `StaticInit_CInterface` 0x5F4680; `CInterface::CInterface` 0x5F46A0, `~CInterface` 0x5F4790, `Init` 0x5F4990, `Destroy`
0x5F4F90, `ResetSaveState` 0x5F51F0, `Render3D` 0x5F5220, `Draw2D` 0x5F5320, `ShowFpsBar` 0x5F5700, `ProcessPendingScreens` 0x5F57C0,
`FlushCloseRequest` 0x5F5AB0, `SetPendingScreen` 0x5F5B60, `CreateScreenById` 0x5F5BA0, `ReplaceScreens` 0x5F71C0, `PushScreen`
0x5F7350, `RequestPopScreen` 0x5F74E0, `CloseAllScreens` 0x5F74F0, `GetTopScreen` 0x5F7590, `ShowMessageBar` 0x5F75B0, `OnLButtonDown`
0x5F76A0, `OnLButtonUp` 0x5F76E0, `OnMouseMove` 0x5F7740, `OnRButtonDown` 0x5F7780, `OnRButtonUp` 0x5F77C0, `OnLButtonDblClk`
0x5F7800, `OnRButtonDblClk` 0x5F7840, `OnMouseWheel` 0x5F7880, `OnKeyDown` 0x5F78C0, `OnChar` 0x5F7B40, `OnKeyUp` 0x5F7BE0,
`EnableChatInput` 0x5F7C60, `ClearChatLines` 0x5F7C80, `UiScale::ScaleRect` 0x5F7CA0, `ScalePoint` 0x5F7D20, `UnscaleRect` 0x5F7DA0,
`UnscalePoint` 0x5F7E00, `UnscalePoint2` 0x5F7E30, `UI_PlaySound` 0x5F7E60, `UI_StopSound` 0x5F7E90, `ConsoleAddText` 0x5F7EB0, `ConsoleSetRect`
0x5F7ED0, `ConsoleSetMaxLines` 0x5F7EF0, `DebugText_SetRect` 0x5F7F10, `OnItemsChanged` 0x5F7F30, `OnUnitAdded29 / 30` 0x5F7F60 /
0x5F7F80, `OnEndOfGame` 0x5F7FA0, `OnNamedValue` 0x5F7FC0, `HandleScreenCommand` 0x5F8070, `OnSay` 0x5F82A0, `OnLobbyListChanged`
0x5F82D0, `AddChatLine` 0x5F82F0, `OnLobbyRef` 0x5F8310, `MeasureText` 0x5F8340, `ReadSaveState` 0x5F8420, `WriteSaveState`
0x5F85C0, `OnSaveToSlot` 0x5F86D0, `ShowTutorialForTopScreen` 0x5F86F0, `ShowQueuedTutorial` 0x5F8A80, `ResetInputState` 0x5F8C50;
`Lobby_FormatSystemLine` 0x5F8C90; screen ctors / dtors 0x5F5F30..0x5F7010 and the sub-object thunks 0x5FC0B0..0x5FC140.

Widgets: `CI3DFigureHolder::*` 0x5FC1C0..0x5FC4F0; `UIButton::Destroy` 0x5FC600, `IsTooltipActive` 0x5FC660, `SetTooltipText`
0x5FC690, `CreateTooltip` 0x5FC6B0, `SetTooltipById` 0x5FC730, `OnMouseMove` 0x5FC880, `HitTest` 0x5FC8F0, `SetRect` 0x5FC9E0,
`Clear` 0x5FCA40, `AddPoint` 0x5FCA70; `CUIBlitSurface::*` 0x5FCC00..0x5FE440 (ctor x3, `~body` 0x5FD120, `GetPixel` 0x5FD240,
`SetRect` 0x5FD3A0, `BlitToBack` 0x5FD3D0, `StretchTo` 0x5FD440, `SetVisible` 0x5FD760, `SuspendOrRestore` 0x5FD7A0, `Blt` 0x5FDA80,
`GetDC` 0x5FDC00, `ReleaseDC` 0x5FDC60, `DrawFrameRect` 0x5FDCB0, `DrawText` 0x5FDE20, `DrawWrappedText` 0x5FDFA0, `FillBackground`
0x5FE2F0, `FillColor` 0x5FE370, `MoveTo` 0x5FE400, `ToGrayscale` 0x5FE440); `CUIWidget::CUIWidget` 0x5FE700, `~body` 0x5FE930,
`Draw` 0x5FEB90, `UpdateHover` 0x5FEBF0, `BlitSurfaces` 0x5FECC0, `UpdateHoverAndButtons` 0x5FED00, `AddTexture` 0x5FEDD0,
`AddTextureByName` 0x5FEF20, `AddRenderTargetTexture` 0x5FF0B0, `RemoveTexture[At]` 0x5FF110 / 0x5FF180, `ClearTextures` 0x5FF1E0,
`AddQuadMesh` 0x5FF3C0, `CloneQuadMesh` 0x5FF460, `RemoveQuadMesh[At]` 0x5FF700 / 0x5FF770, `ClearQuadMeshes` 0x5FF7D0, `AddButton`
0x5FF830, `RemoveButtonAt` 0x5FF9C0, `ClearButtons` 0x5FFA20, `AddBlitSurface` 0x5FFA90, `RemoveBlitSurfaceAt` 0x5FFBF0,
`ClearBlitSurfaces` 0x5FFC50, `ButtonAtPoint` 0x5FFCC0, `PointInside` 0x5FFD30, `AddFigureHolder` 0x5FFD80, `ClearFigureHolders`
0x5FFF40, `BlitPictureIntoTexture` 0x5FFFB0, `SetEnabled` 0x6002A0, `Activate` 0x6002C0, `Time_GetSeconds` 0x600270; `CUIWindow::
CUIWindow` 0x600B20, `~body` 0x600BA0, `AddEventHandler` 0x600CC0, `DeleteEventHandlers` 0x600D00, `AddChildWindow` 0x600D30,
`DeleteChildWindows` 0x600E90, `Draw` 0x600EF0, `Update` 0x600F70, `BlitSurfaces` 0x601040, `UpdateHoverAndButtons` 0x601090, `Tick`
0x6010E0, `Dispatch_OnLButtonDown` 0x601110, `_OnLButtonUp` 0x6011F0, `_OnMouseMove` 0x6012D0, `_OnRButtonDown` 0x6013B0,
`_OnRButtonUp` 0x601490, `_OnLButtonDblClk` 0x601570, `_OnRButtonDblClk` 0x601650, `_OnMouseWheel` 0x601730, `_OnKeyDown` 0x601820,
`_OnChar` 0x6018E0, `_OnKeyUp` 0x6019A0, `_Deactivate` 0x601A60, `Activate` 0x601AC0; slot defaults 0x579550..0x579680;
`CDemoScreen::*` 0x5794B0.. (`CDemoScreen::Create`), 0x601ED0..0x602190.
