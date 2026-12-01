> Raw working note, published as written (2026-12-01). The pages of docs/game-exe are the reviewed, current text; where they differ, the pages win. Paths in this note may point at private work files.

# Renderer init and the tester's crash at 0x456D8D (2026-10-23, read from dec2/ + game.dis; nothing run)

Crash: game.exe 0x456D8D `mov eax,[eax+0xC]` with eax = [0x7AF080] = 0 (access violation, read 0xC), exit code -1073741819, no message box.
Seen on a Windows 11 25H2 / RTX 5070 Ti PC with the stock-through-launcher and the UM runs, native ddraw and D7VK alike (the stock game started directly works).

## The chain (main = WinMain 0x456440, no SEH frame of its own)
- 0x456D55: `GetRenderGlobalsAddr()` (0x500960) = &g_0x7AF060 (the "I3DFigureImpl" object, vtable 0x73D93C, ctor 0x500A70 = static init). Its slot 2 (+8) = InitRenderer 0x500B70 (hwnd, &AppSettings 0x79BC70); the return value is ignored.
- g_0x7AF080 = object +0x20 = the CRenderDevice (0x17C bytes, new in InitRenderer, ctor 0x4E5E50). 0x456D8D reads [+0xC] of it (the D3D device wrapper) right after the call, so InitRenderer returned without a device.
- InitRenderer 0x500B70: LoadLibraries 0x500540 (CD3DLibrary::Load 0x4F0B90 loads "<param+0x20 string>3DfpFPU.dll", then "2DintMMX.dll"; failures: GameException "Can't load 3D transform library" (thrown), FatalError+_exit(-1) for "MMX required", "CVisualizator::Create: Can't load 2D...", "Loaded 2D..."), CDXDirectDraw::CreateForDriver 0x4EE5D0 (null -> FatalError "Can't find any driver with HW 3D." + explicit _exit(-1); inside: FatalErrorHr "Can't create IDirectDraw object"), DDrawDriverList_Get(settings+0x2C = DrawingTarget), new CRenderDevice(hwnd, ddraw+0x10, settings +0x44/+0x30/+0x34/+0x38/+0x3C), matrices, caps, render states, `this->f_0x4 |= 2`.
- CRenderDevice ctor (2530 B) failures: GameException::ctor_hr (0x480300) "<text> (0x%.8X) <DDrawErrorString>" / GameException::ctor (0x480250), FatalErrorHr "Can't set viewport", "Can't begin/end state block" ...

## Error plumbing that hides the cause
- FatalError 0x480080 (192 callers): message box (call 0x4560D0 at 0x4800A7), fatal callback g_0x7A9BA0, g_0x7A9B9C++ and exit(-1) (jl at 0x4800C9, call 0x6E8DA7). addon.dll's patch "DisableExitOnCrashReport" NOPs 0x4800A7 (5 B) and 0x4800C9 (9 B) (+ 0x564330): FatalError then neither shows a message nor exits, and the callers go on with half-built state. FatalErrorHr 0x4800E0 is NOT patched (still shows the box and exits).
- Explicit `_exit(-1)` after FatalError in LoadLibraries / InitRenderer still exits, so those paths give exit code -1, not an access violation.
- A thrown GameException has no handler in main; an uncaught C++ exception would not stop at 0x456D8D with an access violation. So InitRenderer returned normally with f_0x20 == 0 (or never ran): the exact cause is not visible in the static code.

## SOLVED (same day, from the exception tables): why a failed D3D init ends as the null read
- InitRenderer (FuncInfo 0x75B6A0) has a try block around the device creation with ONE catch (GameException, handler 0x501576): it calls `FatalError(exception->message)` (call at 0x50157D, message = the pointer at exception +4), deletes the exception and RETURNS NORMALLY (the resume address 0x501563 is after the try). The CRenderDevice ctor (FuncInfo 0x759918) catches GameException (handler 0x4E6832) and a second type (0x4E6852), calls FatalError with the text (calls at 0x4E6839 / 0x4E6859) and rethrows.
- Every DirectDraw / D3D7 failure in the ctor is a thrown GameException: "Can't create D3D object (hr)" (QueryInterface IID_IDirect3D7 0x745A80 on the DirectDraw object), device description, z-buffer, viewport, state blocks ... So on any such failure InitRenderer jumps to the catch, `RcObj_Assign4(&this->f_0x20, device)` never runs (f_0x20 stays 0) and the function returns.
- In the stock game FatalError shows the message box with the text and exits (-1): the user sees the reason. With addon.dll's DisableExitOnCrashReport (NOPs the message-box call 0x4800A7 and the exit 0x4800C9) FatalError is silent and returns, main goes on and reads [g_0x7AF080 + 0xC] at 0x456D8D: the access violation the tester got. The HRESULT text of the real failure is lost.
- So the tester's crash = the D3D7 device could not be created (display mode / driver; the stock game also refuses 2560x1440x32 for them), and the error message is hidden by the addon.
- Fix idea (needs the user's go): um-engine redirects the single call site 0x50157D (InitRenderer's catch) to a function that logs the message + HRESULT text to um-engine.log, shows a MessageBox ("The game could not start its 3D renderer: <text>") and exits cleanly. The ctor's two call sites (0x4E6839 / 0x4E6859) could log too. Nothing else changes for working setups.

## Older notes (before the exception tables were read)

- Which condition leaves f_0x20 null. Candidates: RcObj_Assign4 with a null result of the ctor; an exception handled inside CDXDirectDraw / CRenderDevice code; a FatalError (silent under addon.dll) inside a callee that is not followed by _exit.
- Best next step is a diagnostic run on the tester's PC: um.dll hooks FatalError (0x480080) and GameException::ctor / ctor_hr (0x480250 / 0x480300) and logs their text + HRESULT, and logs the g_0x7AF080 value after InitRenderer. That prints the hidden error message.
