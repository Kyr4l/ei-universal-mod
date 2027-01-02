# Rebuilding game.exe from the reversed source (`game-src/`)

This page describes how the Russian `game.exe` is rebuilt from source code that comes out of the reverse engineering in
this folder. The target is the exe with md5 `6b6db6a470eed909b5e26018653cc07e`.

There are two stages:

- Stage A turns the exe into assembler source and data files. The rebuilt exe is identical to the original, byte for byte.
- Stage B replaces function bodies with C code lifted from the Ghidra decompile (C-like code made by Ghidra from the
  machine code).

Both stages can be repeated with the scripts in `game-src/tools/`. The rebuild sources (`game-src/`) are not published.
The function names come from [functions.tsv](functions.tsv).

## Stage A: exact source (asm and data), byte-identical

- `tools/gen_asm.py` and `tools/make_game.py` turn the original binary into source for the GNU assembler (GNU as).
- The assembler source is `game-src/asm/a*.s`: 49 files.
  - Each instruction has its own `.org` line.
  - Each branch target is a `T_xxxxxxxx` label.
  - Each function is a `f_xxxxxxxx` global label.
- The data is kept as binary blobs in `game-src/data/*.bin`: the PE header, `.rdata`, `.data`, `.rsrc` and the overlay.
- `make_game.py` assembles the source and links it. The linker script pins each part of a section to its original
  offset. Then the script re-creates the PE file.
- The result is `build/game_rebuilt.exe`. Its md5 is the same as the original's. It runs under Wine up to the Universal
  Mod main menu.

## Stage B: hybrid, lifted C replaces asm bodies

- `tools/lift.py` and `liblift.py` turn the Ghidra decompiles into C code that compiles. The decompiles (`dec2/`) are
  not published.
- The C code is in `game-src/src/m*.c`. 7,383 functions have C source.
- `tools/hybrid.py` builds the hybrid exe:
  1. It compiles the selected C functions with MinGW and the flags `-O1 -m32 -mno-sse -mfpmath=387`.
  2. It writes the asm source. Each selected function is reduced to a `jmp f_X` stub.
  3. It links everything. The C objects go into a new section `.rbld` at 0x7D8000.
  4. It writes `build/game_hybrid.exe`.

### How a function is accepted

A lifted function replaces the asm body only when it passes two tests:

1. A differential test with random input against the original asm (`tools/gen_tests.py`, `runtests.py`). The result
   falls into one of these categories: verified, weak, mismatch, crash, untestable.
2. An in-situ test. The exe with the function replaced must boot under Wine to the main menu. It must draw the signpost
   of the menu the same way as the original exe.
   - `tools/trial.sh` runs this test.
   - `tools/findbad.py` drives it. It bisects the set of replaced functions and denies the function that causes the
     failure. A denied function keeps its asm body.

### Lift bug classes found by the in-situ bisect

Each class has a fix pass that runs over `src/m*.c`.

| class | symptom | fix |
|---|---|---|
| A float expression is passed to an `undefined4` parameter | C converts the value instead of passing its bits | `fixcalls.py` wraps the call arguments in `EI_ARG()` |
| A function is typed `void`, but its asm returns `this` in eax | The callers read garbage | `fixvoid.py` makes it return `this` (507 functions) |
| A hidden register parameter: edx or ecx is not in Ghidra's prototype | The callee reads garbage | `regs.py` finds them. The callers and the callee are denied |
| One buffer is split into several local variables | gcc reorders them, and a callee writes past the end | `fixlocals.py` puts the frame locals into one packed struct at the original offsets. `fixtail.py` pads it |
| An indirect call through a register keeps ecx | `this` is lost (`VectorCtorIterator` 0x40CE30) | denied |
| Ghidra writes value casts `(int)f` / `(float)i` that are really raw dword moves | Wrong numbers | `fixcasts.py` uses a bit reinterpretation where the asm has no fild / fistp, or in statements with bit operators |
| A global is typed `undefined4` but only used as an x87 float | A float is converted as an integer | `globtypes.py` and `build.py ctype()` declare these globals float / double. `fixglobals.py` fixes the integer-style accesses |
| Imports named `_AIL_xxx_8` have no header | C assumes cdecl, so the stack is popped twice | They are declared `stdcall` in the generated `proto.h` |
| A replaced function contains an interior entry point that something references | The entry point is wiped | `interior.py` |
| The Universal Mod patches bytes inside a replaced function | `PatchVerify` fails, the mod misbehaves, loading hangs | Functions that contain patch sites are denied (`build/deny_modpatch.txt`) |

### Running it

Do not run the heavy jobs without limits.

- `tools/safe.sh <cmd>` runs a command in a systemd scope. The scope has a memory cap, a CPU quota, a low priority and
  a task limit.
- The build is capped at 2-3 workers.
- The test needs three things:
  - A hidden X server on `:97` (`Xvfb :97`).
  - A private clone of the Wine prefix. `tools/smoke.sh` creates it in `/tmp/eipfx`. Nothing is written to the game
    install.
  - A silent audio sink. It is created automatically:
    `pactl load-module module-null-sink sink_name=eitest_null`.

## Status

The current numbers are at the end of `game-src/STATUS.md` (not published). That file is updated by hand after each
bisect run.

## Corrections to earlier notes

| wrong | right |
|---|---|
| `CallN` 0x40CE30 | The function is `VectorCtorIterator` 0x40CE30 |
