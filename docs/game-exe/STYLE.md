# How the game.exe pages are written

These rules keep the pages easy to read for people (many readers are not native English speakers) and for AI agents. They
apply to every page in this folder.

## Words and sentences

- Write short, complete sentences. One fact per sentence where possible. Use the present tense for what the code does.
- Use plain words. Avoid idioms, abbreviations and chains of clauses joined by semicolons or dashes.
- Explain a term the first time a page uses it, or link to the [glossary](#glossary).
- Name things the same way everywhere: a function by its name in `functions.tsv`, a structure by its name in `structs.tsv`.
- Put code names, addresses in code, file names and values in backticks when they stand alone in a sentence.

## Numbers and addresses

- An address is `0x` plus upper-case hex: `0x4F1330`. A global variable is `g_0x7AF068`.
- A field offset is `+0x4C` (from the start of the object). "`CUnit +0x4C`" means the field at offset 0x4C of a CUnit.
- A function is named with its address the first time: `Mat4_FlipY` 0x4F1330. Later mentions may use the name alone.
- Never drop an address, offset, size or value when rewriting: the check script compares them.

## Confidence tags

Each claim that is not obvious carries one tag:

| Tag | Meaning |
|---|---|
| [V] | Verified: read in the machine code or the decompile |
| [V live] | Verified in the running game |
| [I] | Inferred from several functions; likely but not read directly |
| [?] | A guess |

## Page layout

1. Title, then a short summary: what the page covers and which pages are next to it.
2. The sections, from the overview to the details. Tables for field layouts, lists for steps and cases.
3. "What is not known": the open questions.
4. "Corrections to earlier notes": old claims that turned out wrong, with the right answer. History (dates, work rounds)
   belongs here or in [findings.md](findings.md), not in the main text.

## Glossary

| Term | Meaning |
|---|---|
| vtable, slot n, vt[n] | The table of virtual-function pointers of a class; slot n is its n-th entry (from 0) |
| this | The object a method works on (passed in `ecx`) |
| thiscall, stdcall, cdecl | Calling conventions: who passes `this` and who removes the arguments |
| ret n | The function removes n bytes of arguments when it returns |
| funclet | A small block of exception-handling code (`eh-funclets.tsv`) |
| dead code | Code that nothing in the exe calls or points to (`dead-code.tsv`) |
| STLport, MFC, CRT | The C++ libraries linked into the exe (containers and strings, the Microsoft framework, the C runtime) |
| decompile | C-like code produced by Ghidra from the machine code |
| rig | The test copy of the game used for live checks |
