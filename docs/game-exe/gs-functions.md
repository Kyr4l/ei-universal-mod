# WorldScript (GS) function table and engine behaviour

This page is a reference for modders. It lists the 225 functions of the WorldScript (GS) script language as game.exe
implements them: the signature, the handler address, what the handler does and how often the shipped maps use it.

Short summary:

- Section 1 explains how a script is compiled and run: tokens, evaluation, waiting, `if` / `then`, the two script VMs
  and where variables live.
- Section 2 explains how to read the tables.
- Section 3 has the commands and functions, grouped by theme. Section 4 is the index by id and the usage counts.
- Section 5 lists what is not known, section 6 lists where the code differs from the vendor reference, section 7 lists
  corrections to earlier notes.
- Pages next to this one: [script-vm.md](script-vm.md) is the VM and compiler side (lexer, grammar, scheduler, save
  format). Where the two pages disagree, script-vm.md is right. [scripting.md](../scripting.md) is the vendor reference
  with the user-facing syntax and examples.

Source: game.exe (Russian build, md5 6b6db6a4...). The function table is `g_0x78BCA0`: 225 records of 16 bytes
{name*, id, signature*, params*}. `tools/gsfuncs.py` dumps it, and [data/script-function-table.tsv](data/script-function-table.tsv)
is the dump. The id is the switch case in one of four functions:

| Function | Address | Ids it handles |
|---|---|---|
| `SSCScript::Run` | 0x4B6760 | commands |
| `SSCCmd::EvalFloat` | 0x4B41E0 | functions returning F |
| `SSCCmd::EvalObject` | 0x4B56C0 | functions returning O |
| `SSCCmd::EvalGroup` | 0x4B5B00 | functions returning G |

Parameter letters: f float, s string, o object, g group. A leading capital in the signature is the return type (F float,
S string, O object, G group). Commands have no return type.

The page was written from the Ghidra decompiles (not published) and the disassembly of the switch tables. The handler
addresses are the real case labels read from the jump tables, so they can be opened directly in a disassembler.

The status mark in the last column (`st`) of every table uses the tags of [STYLE.md](STYLE.md#confidence-tags):

- **V** = [V], verified. The handler itself was read in the decompile. Where the decompile was doubtful (argument order,
  switch tables, FPU code), the disassembly was read too. The helpers it calls are described as their own functions.tsv
  entries and decompiles say. The small helpers were read to the bottom. The big ones (path finding, AI logic updates,
  item handling) were not read again.
- **I** = [I], inferred. The behaviour is read from the code, but the meaning of one field or helper is a reasoned guess.
  The text says which.
- **G** = [?], a guess. The code does not allow a firm statement.

Most of the work was static. Rows that carry [V live] were checked in the running game. Statements about "what the user
sees" repeat earlier live checks from `docs/game-memory.md`.

## 1. How a script runs

### 1.1 Source, tokens, commands

Script text comes from the decrypted `SS_TEXT` node of a `.mob`, from a generated quest script, or from a console line.
`Compiler_CompileText` (0x4D23A0) compiles it into the VM object it is called on, in these steps:

1. It collects the `#define name value` lines and applies them to the text, longest name first (`Compiler_ApplyDefines`).
2. `Compiler_Tokenize` (0x4CF7A0) splits the text into tokens, and `GSLexer_ClassifyToken` (0x4CF600) gives every
   token an id.
   - White space and the separators `( ) , : =` end a token.
   - A `"..."` string is kept whole.
   - Comments are `// to end of line` and `/* ... */`.
   - The id is 0x7A for a number literal and 0x7B for a string literal. Otherwise it is the id of the **longest function
     name of the table** that is a prefix of the text. So the ids 0x6D..0x77 below are the keywords and the punctuation
     of the same table.
   - Two quirks follow (details in [script-vm.md](script-vm.md)): an identifier is cut after the longest command name
     it starts with, and every number literal is a float.
3. The top level knows these forms. Types are `float`, `string`, `object` and `group`.
   - `GlobalVars ( name : type, ... )`
   - `DeclareScript Name ( a : type, ... )`
   - `Script Name ( if ( conditions ) then ( commands ) ... )` for a declared script. The shipped maps declare every
     script first.
   - `Script Name ( a : type, ... ) ( if ... )` for a script that is defined without a declaration.
   - `WorldScript ( commands )`
   - An empty `if ( )` has no condition and is always true.
4. `Compiler_ParseCommand` (0x4CFBC0) parses a command: the name, `(`, one argument per letter of the signature, `)`.
   - An argument is a literal, a variable name, or a nested call.
   - Arguments are separated by `,`. Statements, and the conditions of an `if`, are written one after the other with
     **no** separator. A `,` there is error 3 or error 9 (see section 3.1).
   - Wrong counts and wrong types are compile errors ("Not enough parameters", "Parameter of type %s expected",
     "Function returning float expected", ...). The error text is kept in GSWorld+0x1EC, the error code in +0x1F0 and
     the line in +0x1F4.

The result is a tree of **`SSCCmd`** records (0x94 bytes). Literals are stored in their slot at compile time.

| Offset | Content |
|---|---|
| `+0` | function id |
| +4 / +8 | float slots: CArray header +4, data pointer +8 |
| +0x18 / +0x1C | string slots |
| +0x2C / +0x30 | object slots, each an `ObjRef*` |
| +0x40 / +0x44 | group slots |
| `+0x54`, `+0x68` | binding lists {type, destination slot, source variable index}: one for the variables of the script itself, one for GlobalVars |
| `+0x7C` | nested calls {type, slot, SSCCmd*} |
| `+0x90` | the body program of `For` / `ForIf` |

The i-th argument of a type goes into the i-th slot of that type.

Variables are named, typed and module-qualified. Every successful compile increments the module counter (GSWorld+0x1AC),
and names get the prefix `!N!`. So the scripts and variables of two maps do not collide. A name lookup tries both the
qualified and the plain form. This is how a quest map reaches the scripts and variables of its base map.

Two internal commands are not in the table: id **0x8** (call of a user script) and id **0x78** (assignment to a
GlobalVars variable). See the first table of section 3.

### 1.2 Evaluation

`SSCScript::Run` takes one command at a time. For each command it does three things:

1. It binds the variables into the slots (`SSCCmd::SetParameters`, both binding lists).
2. It evaluates the nested calls, depth first (`SSCCmd::CalcParameters`). A float call goes to `EvalFloat`, an object
   call to `EvalObject`, a group call to `EvalGroup`. No function returns a string: "Function does not return string" is
   a FatalError.
3. It runs the case of the command id.

All of this happens again every time a waiting command is run again. So the condition of a `SleepUntil` is evaluated
again every tick.

- All numbers are float32. Truth values are 0.0 / 1.0, and any non-zero value is true. Object ids are rounded with
  `_ftol`.
- An **object** is an `ObjRef` slot that points at the game object (reference counted).
- A **group** is a CArray of such references. It is kept **sorted by pointer, without duplicates**: it is a set, and
  the iteration order is arbitrary.
- References to deleted objects (object flag 1) are released and set to null at the start of every `Run` and every
  `GSWorld::Tick` (`PurgeDeadObjects`). So a null reference is the normal "gone" value. Nearly every command silently
  does nothing for a null object.
- Temporary groups (made by `GroupAdd`, `UnitSee`, ...) live in a pool at GSWorld+0x1B0. The pool is emptied after each
  command (`ClearTempResults`), except while a `For` is active (nesting counter +0x1E8).
- All handlers act on the **server world** (`CWorldServer`, g_0x7AFF60). Scripts run on the host, also in single
  player. Changes reach the clients through the normal replication: `CMapObject::MarkNetDirty`, effect objects added
  with `CWorldServer::AddEffectObject`, or the net messages named in the rows.
- A few commands act only in the local process: `PlayCamera`, `PlayMovie`, `SetBackGroundColor` and the console
  commands.

### 1.3 Frames, waiting, `if` / `then`

There is **no call stack**. A running script is an `SSCScript` of 0xB4 bytes:

| Offset | Content |
|---|---|
| +0 | program |
| +4 | `pc` (the current command) |
| +8 | run counter |
| +0xC | sleep start (-1 when not sleeping) |
| +0x10 | pointer to the kill flag of its declaration, or 0 |
| +0x14 | variables |

`Run(script, vm)` works like this:

- It increments the run counter.
- When `pc` is already past the end, the script is finished and `Run` returns 0. This is why a script that ends in its
  first run is dropped one tick later.
- Otherwise it executes commands from `pc`. A waiting command (`Sleep`, `WaitSegment`, `SleepUntil`, `SleepUntilIdle`)
  leaves `pc` unchanged and ends the run. Any other command advances `pc`.
- It returns 1 when it stops in a wait or reaches the end.

Calling a script by name (id 0x8) does not run it. The call adds a copy of the **declaration** to the VM's *active* list
(GSWorld+0x140) and returns at once. Each tick, `GSWorld::Tick` (0x4BF000) does these steps in this order:

1. It runs every script of the running list (GSWorld+0x15C, head +0x160). A script is removed when `Run` returns 0.
2. For every active declaration, it purges the dead references and then evaluates the `if(...)` condition lists in
   order.
   - **All conditions of one pair must be non-zero** (AND, with short-circuit).
   - A true pair runs its `then(...)` body through `GSWorld::RunProgram` (0x4BC420). This makes a one-shot `SSCScript`
     with *copies* of the declaration's variables.
   - `Run` returns 1 whenever the body executed at least one command, also when the body ran to its end. So after
     **every** firing of a non-empty body, a copy with a null kill pointer is put at the head of the running list. A
     copy whose body already ended is dropped on the next tick (its `Run` returns 0 at once). A copy that stopped in a
     wait continues there.
   - The pairs are independent. There is no `else`. A true pair fires **every tick** until the instance is removed.
   - `KillScript()` sets the kill flag of the instance. The rest of that body still runs. Then the pair loop ends and
     the instance is removed.
   - A script called by a running script of step 1 is added at the head of the active list before step 2 starts, so
     its pairs are tested in the same tick. A script called from a then-body in step 2 is tested from the next tick.
3. It purges dead references in the global object and group variables.
4. It advances the sound-source respawn timers, and the point lights and particle sources that `MovePointLight` /
   `MoveParticleSource` moved (position += velocity per tick, then expiry).

This is why the generated quest scripts start every body with `KillScript()`. It is also why `KillScript` is an error
in a `WorldScript` body, in a console line and in a body that already slept: RunProgram stores the suspended copy with a
null kill pointer.

`For` / `ForIf` run their body by calling `Run` recursively on the same `SSCScript`. The program, `pc`, counter and
sleep state are swapped out and restored afterwards. The result of the inner `Run` is ignored.

### 1.4 Who starts scripts (the VMs)

`CWorldServer` (g_0x7AFF60) holds two `GSWorld` script VMs. `CWorldServer::Update` (0x58DCD0) ticks both:

| VM | Address | Used for |
|---|---|---|
| mission VM | world +0x12874 = g_0x7C27D4 | The map's mission script and everything the game compiles for quests. It is ticked once `CWorldServer+0x160` is non-zero, or when the update is forced. `World::PlayerIn` sets +0x160 = 1 when a player enters a zone, and ticks the VM 5 times at once. |
| console VM | world +0x12A6C = g_0x7C29CC | Console lines with the `@`, `#`, `$` prefixes, through `WorldScript_Execute` (it compiles and ticks at once), and small generated effects (`World_ScriptSpawnFlash`). It is ticked every update. |

These functions give script text to the mission VM:

- `CWorldServer::LoadWorldScript` (0x596350): the encoded script file. It resets the VM first.
- `MobFile_Load` (0x481660): the `SS_TEXT` of a loaded `.mob`. `App_LoadMapAndScript` does the same for the start map.
- The generated quest chain (`QFinish`, section 3.8).
- `CWorldServer::SpawnPartyHeroes` (0x58EF20): when a party is placed, it builds a
  `WorldScript( AddObject( Heroes, GetObjectByID( "id" ) ) PlayAnimation(...) )` text that fills the `Heroes` group.
- `CWorldServer::OnNamedEvent` (0x592090; called `Script::NamedEventSource` here before). A named event has three
  dot-separated fields, for example a finished briefing. The function hands out or removes the items and quest
  variables of an event table. Then it compiles
  `WorldScript( GSSetVar( player, "name", 2 ) #OnBriefingComplete( player, "name" ) )`, followed by 5 extra ticks when
  the world mode is 3. So a map can define a script called `#OnBriefingComplete` as the hook (identifiers may contain
  `#`).
- `CTrapObject::Update`: a trap that fires compiles `Worldscript( CreateParticleSource( 100, x, y, z, 1, "Mushroom"))`.

After a compile, the "running" flag of the VM (GSWorld+0x1A8) is set and the module counter is incremented. The five
extra ticks of `World::PlayerIn` let the spawn scripts of the party finish before the player is shown.

### 1.5 Where variables live

| Kind | Declared by | Storage | Lifetime / saving |
|---|---|---|---|
| global script variables | `GlobalVars (...)` | The `SSCVars` of the VM at GSWorld+0xA0: float, string, object and group tables, each with a name table. | Assigned with `name = expr` (id 0x78). Saved with the world (`GSWorld::Write`, `SSCVars::Write*`). Object and group values are stored as object ids and resolved again on load. |
| script parameters / locals | `Script Name (a : float, g : group ...)` | The declaration (`SSCScriptDecl`, 0xC0 bytes): +0x20 floats, +0x48 strings, +0x70 objects, +0x98 groups. Each table is followed 0x14 bytes later by its name array. `BindArguments` copies them into the active instance, `RunProgram` into the running script. | Per instance. They **cannot be assigned** (only GlobalVars can). The loop variable of `For` is the only thing that changes them. |
| `Heroes` | a global group of the mission script | Filled by the spawn script of `SpawnPartyHeroes`. | As a global. |
| persistent named numbers | `GSSetVar` / `GSSetVarMax` / `GSDelVar` / `GSGetVar` | Per player: a `StringFloatMap` at player +0xC4. Setting 0 deletes the entry. Sent to the client with net opcode 0x81 / 0x82. In a hosted lobby: one table for the whole session, in `LobbyServer`. | This is the **quest state** (`q.<quest>.<quest>[.<n>]`). Saved with the party / session, not with the script VM. |
| objectives | `QStart` / `QObj*` | The global table g_0x7AA608 of {command id, text, number}. | Cleared by `QStart`, used up by `QFinish`. |

Areas (`AddRoundToArea`, `AddRectToArea`) are records of the VM (GSWorld+0x198) with a number as key. Lights, particle
sources, lightnings and sound sources are effect objects. GSWorld keeps them in lists (+0x4 / +0x14 / +0x30 / +0x4C), so
that scripts can move and delete them by id.

## 2. Reading the tables

- **id**: the function id.
- **params**: the signature letters (f s o g). The return type is in the kind column.
- **handler**: the address of the case label inside `SSCScript::Run` (R), `SSCCmd::EvalFloat` (F), `EvalObject` (O) or
  `EvalGroup` (G). `Run default` is the shared no-op label 0x4B9BC5: the compiler accepts the id, but it does nothing.
  The text names the helpers that a handler calls, with their addresses.
- Type ids used below: object type 0x50 = unit, 0x5D = lever, 0x14 = (quest) item class. Flag bits are object flags
  (+8).
- All entries run on the server only (section 1.2). Only the exceptions are mentioned.


## 3. The commands by theme

### 3.1 Language keywords and internal commands

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x6D | `(` | syntax |  | compiler | Token `(`. Opens an argument list, a variable declaration list, an `if` / `then` section. No runtime code. | V |
| 0x6E | `)` | syntax |  | compiler | Token `)`. Ends a command list (Compiler_ParseCommands returns on it), an argument list or a section. | V |
| 0x71 | `,` | syntax |  | compiler | Token `,`. It separates arguments and variable declarations only. It is not accepted between statements: the statement parser looks it up as a script or variable name, which gives error 3 "Unexpected token ','". It is not accepted between the conditions of an `if` either: its table record has no signature, which gives error 9 "Function returning float expected". Write statements and conditions one after the other, as the shipped scripts do: `if ( IsAlive( a ) IsLess( b, 3 ) )`. | V |
| 0x73 | `:` | syntax |  | compiler | Token `:` in `name : type` declarations (types `float`, `string`, `object`, `group`; error 0xC "Unknown parameter type"). | V |
| 0x72 | `=` | syntax |  | compiler | Token `=` in `variable = expression`. Only GlobalVars variables may be assigned (compiled to the internal id 0x78). | V |
| 0x6F | if | syntax |  | compiler | Token `if`. It is valid only as the head of an if/then pair directly inside a `Script` body (Compiler_ParseIfThenPairs). It is not accepted inside a command list: the statement parser has no `if` / `else` and reports "Unexpected token". | I |
| 0x70 | then | syntax |  | compiler | Token `then`. It follows the `if ( conditions )` part. Its `( commands )` part is the body program. | V |
| 0x74 | WorldScript | syntax |  | Compiler_CompileText 0x4D23A0 | Top-level keyword `WorldScript ( commands )`. Only one is allowed per compile unit (error 0xE "Only one WorldScript() per file allowed"). The body becomes a generated program with a negative id (GSWorld::AddProgramNeg). GSWorld::StartScript queues it as a running script. It runs once, from the next GSWorld::Tick, and it may Sleep. It has no declaration, so KillScript is not allowed in it. | V |
| 0x75 | Script | syntax |  | Compiler_CompileText 0x4D23A0 | Top-level keyword `Script Name ( if(...) then(...) ... )`. It defines the body of a script: one or more independent if/then pairs. Error 0xB "In script %s should be at least one if section" when there is no pair. Error 0x10 "Multiple declaration of script %s" when the name already has a body. After `Script Name (` the compiler looks for an earlier DeclareScript. If it finds one, it reads the pairs directly (the shipped maps use this form and declare everything first). For an undeclared name it first reads `a : type, ...  )  (`. The script stays inactive until another command calls it by name (internal id 0x8). A call makes an active instance whose pairs are tested every tick. (The functions.tsv text for Compiler_CompileText has the ids 0x75 / 0x76 swapped.) | V |
| 0x76 | DeclareScript | syntax |  | Compiler_CompileText 0x4D23A0 | Top-level keyword `DeclareScript Name ( a : type, ... )`. It declares a script name and its parameter types without a body, so that scripts can call each other before their definitions. Error 0xF "Duplicate script" when the name exists. The later `Script Name ( if ... )` fills in the body. | V |
| 0x77 | GlobalVars | syntax |  | Compiler_CompileText 0x4D23A0 | Top-level keyword `GlobalVars ( name : type, ... )`. It declares the variables of the whole VM (stored in GSWorld+0xA0, with module-qualified names). Only these can be assigned with `=`. | V |
| 0x7A | (number literal) | internal |  | tokenizer 0x4CF600 | Internal token id of a number literal (never in the table). The value is stored directly in the float slot of its command. | V |
| 0x7B | (string literal) | internal |  | tokenizer 0x4CF600 | Internal token id of a string literal in double quotes (string slot). | V |
| 0x8 | (script call) | internal |  | Run 0x4B68F6 | Internal, not in the table: a call of a user script `Name(args)`. Float slot 0 = index of the declaration in GSWorld+0x90 (an SSCScriptDecl of 0xC0 bytes). String slot 0 = the name. The further slots are the arguments. BindArguments checks the counts (FatalError "Wrong number of script %s float / string / object / group parameters"). Run: SSCScriptDeclCList_AddHead(GSWorld+0x140, decl) copies the declaration into the active list and binds the arguments. The caller continues at once: there is no stack frame and nothing is returned. Calling a script that is already active adds a second instance. | V |
| 0x78 | (set global variable) | internal |  | Run 0x4B6B3C | Internal, not in the table: `globalVar = expression`, built by Compiler_ParseGlobalVarRef. Float slot 0 = index of the variable in the global SSCVars of GSWorld (+0xA0). Float slot 1 = type code (0 float, 1 string, 2 object, 3 group). The value is the result of the nested expression: float slot 2, string slot 0, object slot 0 or group slot 0. Strings are assigned as CString, objects with ObjRef_Assign, groups are copied with ObjRefCArray_Assign. Verified in the disassembly at 0x4B6B3C: the type is read from slot 1, the index from slot 0. | V |

### 3.2 Flow control, waiting and loops

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x79 | KillScript | command |  | Run 0x4B6932 | KillScript(): `*(SSCScript+0x10) = 1`. That pointer is the kill flag of the active script instance that the body belongs to (RunProgram sets it). GSWorld::Tick removes the instance after the pair loop. The rest of the current body still runs. When the pointer is 0, it is a FatalError "KillScript command not allowed here". This happens in a WorldScript() body, in the console, and in a body that has already slept (RunProgram clears the pointer before it stores the suspended copy). Inside a For / ForIf body it works, because the body shares the pointer. | V |
| 0x7 | Sleep | command | f | Run 0x4B68A8 | Sleep(n): waits n GSWorld ticks. A tick is a server world tick of 55 ms, about 18 per second (world-server.md 1). The 1/15 s of the vendor docs is wrong. The first visit stores the run counter in SSCScript+0xC. While `counter - start < round(n)`, the command stays current (pc does not advance). Afterwards +0xC = -1 and the script goes on. Each Run call is one tick, so the arguments are evaluated again every tick. | V |
| 0x9 | WaitSegment | command | f | Run 0x4B6874 | WaitSegment(n): waits until the script's own run counter (SSCScript+8, the number of Run calls since the script started) has reached n. This is an absolute wait ("until segment n"). Sleep, in contrast, is relative to the call. | V |
| 0xDE | SleepUntil | command | f | Run 0x4B6C58 | SleepUntil(cond): the command is executed again every tick, so its nested condition is evaluated again. It stays current while the value is 0. | V |
| 0xB9 | SleepUntilIdle | command | o | Run 0x4B6C19 | SleepUntilIdle(unit): stays current while the object is a unit whose brain order kind (CUnitServer+0x980+4) is not 0, so until its order queue is empty. A null or non-unit argument does not wait. | V |
| 0xA | WaitEndAnimation | command |  | Run default 0x4B9BC5 (no-op) | WaitEndAnimation(): no-op (default case of the Run switch). | V |
| 0x6B | For | command | Og | Run 0x4B6954 | For(var, group) ( body ): increments the nesting counter +0x1E8 of the VM. For every member of the group, from the last array index to the first, it sets the loop variable (object slot 0) and runs the body program (SSCCmd+0x90, parsed with Compiler_ParseCommands). The group is a set sorted by object pointer, so the order is arbitrary, but this direction is safe against RemoveObject. The body runs through a recursive SSCScript::Run on the same SSCScript, with pc, counter and sleep state swapped and restored afterwards. The result of the inner Run is ignored. So a Sleep / SleepUntil inside the body only ends the rest of that iteration. It does not suspend the outer script (read from the code, not tested). After the loop the variable holds the element at index 0 (the last one visited). An empty group leaves it unchanged. Compile-time limit: the body is parsed without the script's parameter table (Compiler_ParseCommands passes none, 0x4D160D). So a parameter of the enclosing `Script` used inside a For / ForIf body is error 7, or it binds a GlobalVars variable of the same name. The header `(var, group[, cond])` may use parameters. The 15 For bodies of the decrypted campaign quest scripts use only globals. | V |
| 0x6C | ForIf | command | Ogf | Run 0x4B6A0C | ForIf(var, group, cond) ( body ): like For, but the body runs only when the condition is non-zero. The condition is a nested float expression, calculated again for each member with CalcParameters. | V |
| 0x68 | Every | function -> F | Ogf | EvalFloat 0x4B4C55 | Every(var, group, cond): 1.0 when `cond` is non-zero for every member. An empty group gives 1.0. It stops at the first zero. The condition is the nested float binding of the command. It is calculated again for each member, with the loop variable set. Without such a binding, the plain float argument is returned. Every, Any and Sum leave the loop variable on the last element they visited. | V |
| 0x69 | Any | function -> F | Ogf | EvalFloat 0x4B4D4C | Any(var, group, cond): 1.0 when `cond` is non-zero for at least one member. An empty group gives 0.0. It stops at the first non-zero value. | V |
| 0x6A | Sum | function -> F | Ogf | EvalFloat 0x4B4E54 | Sum(var, group, expr): the sum of `expr` over the members. An empty group gives 0.0. Without a nested expression, the result is count * the plain float argument. | V |

### 3.3 Math and logic

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x45 | IsEqual | function -> F | ff | EvalFloat 0x4B4279 | IsEqual(a, b): 1.0 when a == b (exact float compare) else 0.0. | V |
| 0x46 | IsLess | function -> F | ff | EvalFloat 0x4B42B1 | IsLess(a, b): a < b. | V |
| 0x47 | IsGreater | function -> F | ff | EvalFloat 0x4B42E9 | IsGreater(a, b): b < a. | V |
| 0x48 | IsEqualString | function -> F | ss | EvalFloat 0x4B4321 | IsEqualString(s1, s2): strcmp == 0 (case sensitive). | V |
| 0x49 | Add | function -> F | ff | EvalFloat 0x4B435C | Add(a, b): a + b. | V |
| 0x4A | Sub | function -> F | ff | EvalFloat 0x4B437C | Sub(a, b): a - b. | V |
| 0x4B | Mul | function -> F | ff | EvalFloat 0x4B439C | Mul(a, b): a * b. | V |
| 0x4C | Div | function -> F | ff | EvalFloat 0x4B43BC | Div(a, b): a / b, no zero check (IEEE: inf / nan). | V |
| 0x4D | Not | function -> F | f | EvalFloat 0x4B43DC | Not(a): 1.0 when a == 0.0 else 0.0. | V |
| 0x5F | Random | function -> F | f | EvalFloat 0x4B481A | Random(n): a float in [0, n): the next 32-bit word of the game's ISAAC generator (g_0x7A9D40, shared with the AI) * n * 2^-32. | V |

### 3.4 Unit orders, stance and AI behaviours

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x2 | MoveToPoint | command | off | Run 0x4B71B2 | MoveToPoint(unit, x, y): only when the object is a unit with a CUnitServer. Brain::OrderMoveTo (0x5D7AE0, `Order_MoveTo`) sets brain order kind 1 and calls CUnitServer::QueueOrderMoveTo((x, y, 0), run 0, 0, z = 1e6 = "ground"). The queued order replaces the pending one. The unit walks in its current stance. Units whose AI keeps taking over (for example villagers with their own logic) can walk back. The user saw this for an AI-class-3 villager: nothing happened. | V |
| 0x4 | MoveToObject | command | oo | Run 0x4B7267 | MoveToObject(unit, target): like MoveToPoint, to the target's position at this moment (target +0x1C / +0x20). It does not follow. Both objects must be non-null. | V |
| 0x3 | RotateTo | command | off | Run 0x4B71FF | RotateTo(unit, x, y): the unit stops and turns to face (x, y) [V]. Brain::OrderTurnTo (0x5D7B30, was Order_MoveTo2) sets brain order kind 1 and calls `CUnitServer::QueueOrderDirectMove` (0x5546B0; called CUnitServer::QueueOrderTurnTo here before). That queues a unit order of kind 2 ("direct move"). Its position argument is the displacement (x - unit.x, y - unit.y, -unit.z). `DispatchQueuedOrder` handles kind 2 with `CMover::ResetAndTurnTo(tick, unit, dir, speed)` 0x5B1DE0 + SetState(1). ResetAndTurnTo takes a direction (mover reset, `SetStand`, request kind 1 = turn to dir), so the displacement is the right argument. | V |
| 0x3B | Follow | command | oo | Run 0x4B7450 | Follow(unit, target): Brain::OrderFollow sets brain order kind 6 on the target (reference counted into brain +0x2C). Brain::TickFollow keeps walking after the target as long as the order lives. A null target is stored too, and CheckOrderTarget then drops the order. | V |
| 0x3C | Attack | command | oo | Run 0x4B7489 | Attack(unit, target): Brain::OrderAttack sets brain order kind 3 and calls CUnitServer::QueueOrderAttack(target, hit location 6 = any, ...). Nothing happens when the target is null. | V |
| 0x3D | Cast | command | off | Run 0x4B74FA | Cast(unit, x, y): the unit casts the first spell of its spell list at (x, y) [V]. Brain::OrderCastAt(spell id 0, pos = (x, y, terrain height), flag 0) makes a "cast at point" order (brain kind 4) with spell id 0. `CUnitServer::QueueCastAt` 0x554D00 reads an id without bit 31 as an index into the unit's spell list (`CUnit::GetItemSpell(0)`). The usual checks apply (player units: magic skill >= spell level, mana). | V |
| 0x3E | Crawl | command | o | Run 0x4B7393 | Crawl(unit): CUnitServer::RequestStance(1) (0x555270, was SetAttackMode) = stance 1 (crouch / sneak). Stance numbers of the script commands: Lie 0, Crawl 1, Stand = Walk 2, Run 3. RequestStance stores the wish in the unit (owner) +0x268. It applies the wish if StanceAllowedHere: the passability map must allow the new posture. Mode 3 is refused when the body is too damaged (UnitStats_EffectLevel). | V |
| 0x3F | Stand | command | o | Run 0x4B73C1 | Stand(unit): same code as Walk: RequestStance(2). | V |
| 0x40 | Walk | command | o | Run 0x4B73F6 | Walk(unit): RequestStance(2). | V |
| 0x41 | Run | command | o | Run 0x4B73C8 | Run(unit): RequestStance(3). | V |
| 0xC9 | Lie | command | o | Run 0x4B7365 | Lie(unit): RequestStance(0). | V |
| 0x34 | Idle | command | o | Run 0x4B7694 | Idle(unit): Brain::ClearLogics (drops every AI behaviour, current logic reset to the idle thresholds) + Brain::ClearOrder (order kind 0, target released): the unit stands and does nothing, and nothing makes it react until a new behaviour is added. | V |
| 0xB0 | Rest | command | o | Run 0x4B7424 | Rest(unit): CUnitServer::QueueOrderSit (0x555200, was QueueOrderKindB) queues order kind 0xB (sit down / rest), unless the current order already is 0xB. DispatchQueuedOrder sends it through ApplyPendingStance: stance 4. | V |
| 0x1B | PlayAnimation | command | os | Run 0x4B7333 | PlayAnimation(unit, name): CUnitServer::QueueScriptOrder looks the owner's model name up in the animation database of the world (world vt[19]) and finds the entry called `name` (AnimDb_FindEntryByName). When it is found, the queued order becomes kind 7 (kind 8 when entry flag 0x80000000 is set), with +0x1D0 = entry +0x10 (the animation). An unknown name does nothing. The unit stops what it does while the animation plays, because queued orders replace the pending one. | V |
| 0x5 | StartAnimation | command | os | Run default 0x4B9BC5 (no-op) | StartAnimation(unit, path): no-op (default case). The compiler accepts the call. | V |
| 0x35 | KillUnit | command | o | Run 0x4B7181 | KillUnit(unit): builds a hit record with Hit_Init (0x522B40; the record is in the table below this one) and calls the object's vt[31] with no attacker. vt[31] forwards to CUnitServer::TakeHit 0x553F40. ResolveHitChance runs first. hit[8] is the to-hit slot and is overwritten with +-FLT_MAX. The weights [3..5] are non-zero, so `Hit_IsSpell` is true and the chance is FLT_MAX: the hit always lands, death kind 7. Then UnitStats_ApplyHit applies the huge damage. No attacker means no kill experience (TakeHit credits XP only when an attacker with a player is passed) and no entry in the aggro table. | V |
| 0x44 | InflictDamage | command | of | Run 0x4B8133 | InflictDamage(unit, n): **at most n HP of pure electrical damage** on body part 1. Only for units with a server specific. The handler does not use Hit_Init. It zeroes a record of 15 dwords and sets [5] = 1.0 (electrical weight only), [8] = 100.0, [9] = n, [10] = 1.0 (armor factor), [11] = 1 (location 1). Everything else is 0 (table below). Then it calls CUnitServer vt[20] = `TakeHit` directly, with no attacker (disassembly 0x4B8153..0x4B81AA). Weight [5] makes `Hit_IsSpell` true. So there is no defender roll (ResolveHitChance gives +INF, the hit always lands), death kind 7. `UnitStats_ApplyHit` then removes n minus the unit's electrical armour (scaled by difficulty, combat.md 4.4) from body part 1. The result is 0 when the electrical armour reaches n. No attacker means no XP (the vendor text says XP is granted) and no aggro entry. [V live] with the cheat console `@InflictDamage(..)` in a new game: body part 1 lost 1.46 of n = 3 on a monster, 0.60 of 5 and 17 of 20 on the hero, and 0 of 10 on an 80-HP NPC. So the loss is at most n, reduced by the target's electrical protection. The floating number carries the BACKSTAB label. Used: 21 calls in 3 campaign maps. | V |
| 0x32 | BlockUnit | command | of | Run 0x4B72E5 | BlockUnit(unit, flag): only for type 0x50 units. A non-zero flag sets object flag 0x800000, zero clears it. IsUnitBlocked reads it back. The handler does not mark the object net-dirty. | V |
| 0xC2 | HideObject | command | of | Run 0x4B9ABA | HideObject(obj, flag): works only in the scripted base scenes. For any non-null object it calls SetFlags / ClearFlags(0x10000) on the object flags (+8). The handler has no type check and no net-dirty call. The only reader of object flag 0x10000 is the filter of `CWorldServer::ReplicateToPlayer` for zone kind 3 (the scripted `bz*` base zones). There a hidden object leaves the replicated set and the client removes it (0x42). The flag is in no delta section (only in the 0x40 creation record), and no client code reads it. So in a playable zone (kind 1) the clients keep showing the object. [V live]: hiding the hero in zone1 left him on screen; hiding an NPC in the base bz1g removed it from the screen and from the client's object list. The maps agree: all 161 campaign calls are in the base scenes (basecam 54, basecam-mp 47, bz2g, bz3g, bz4g, bz7g, bz8k, bz13h..bz18h) and none is in a quest zone. So the limit never shows in the original game. | I |
| 0x8E | SetCP | command | offf | Run 0x4B8CF8 | SetCP(obj, x, y, z): moves any map object with CollisionMap::MoveUnit(obj, (x,y,z)). The z handed over is the object's own height offset above the terrain (+0x24). Units: CUnitServer::ResetOrdersAndStance clears the orders and the queued order, and MarkNetDirty(2) runs when z changed. Other objects: after the move, the units standing within 2 * +0x134 of the object are taken out of the collision map and put back one by one. A unit with no passable neighbour cell is moved to the nearest reachable cell (CAIMap::FindNearestReachableCell) and reset (ResetOrdersAndStance). The object is marked net-dirty (2). | V |
| 0xAD | SetCPFast | command | offf | Run 0x4B8EF2 | SetCPFast(obj, x, y, z): like SetCP without the neighbour handling. It sets the byte at +2 of the passability map (world +0x170, SSCScript::SwapField2) to 0, calls CollisionMap::MoveUnit, calls ResetOrdersAndStance for units, sets the byte back to 1, and always calls MarkNetDirty(2). | V |
| 0x33 | Guard | command | offf | Run 0x4B76CD | Guard(unit, x, y, radius): Brain::SetupGuardLogics clears all behaviours and the current logic. It adds AiLogicGuard(pos, radius, default stay time) + GoTo + Combat + kind 5 + AlertGuard(0), and clears the target and the order. This replaces the unit's AI completely (UMGuard only adds the guard logic). | V |
| 0x94 | Sentry | command | off | Run 0x4B7726 | Sentry(unit, x, y): Brain::SetupSentryLogics: like Guard, with AiLogicSentry(pos), which stays on the exact point. | V |
| 0xE8 | ResetTarget | command | o | Run 0x4B74CA | ResetTarget(unit): Brain::ResetLogic = AiMemory::Clear, then the logic objects are built again from the unit's .mob logic slot (Brain::BuildFromLogicSlot, 0x5D6630). The unit returns to the behaviour defined in the map. Call it before building a custom UM* list. | V |
| 0x24 | UMClear | command | o | Run 0x4B777B | UMClear(unit): Brain::ClearLogics only (the current order keeps running). | V |
| 0x25 | UMSentry | command | off | Run 0x4B77AB | UMSentry(unit, x, y): adds an AiLogicSentry (class 0x73D190, kind 2) at (x, y). Brain::AddLogic replaces any logic of the same kind. | V |
| 0x26 | UMGuard | command | offf | Run 0x4B781F | UMGuard(unit, x, y, radius): adds an AiLogicGuard (kind 0, GuardPoint_Init with stay time -1 = the aiinfo default). | V |
| 0x27 | UMGuardEx | command | offff | Run 0x4B78A4 | UMGuardEx(unit, x, y, radius, delay): as UMGuard with the stay time `delay` at the stopping points. | V |
| 0x28 | UMPatrol | command | o | Run 0x4B798C | UMPatrol(unit): adds an empty AiLogicPatrol (kind 1, 0x20 bytes, vtable 0x73FF40); points come from UMPatrolAddPoint. | V |
| 0x29 | UMPatrolClear | command | o | Run 0x4B79DB | UMPatrolClear(unit): the patrol logic's point array is emptied (SetSize 0); nothing when the unit has no patrol logic. | V |
| 0x2A | UMPatrolAddPoint | command | off | Run 0x4B7A1F | UMPatrolAddPoint(unit, x, y): AiLogicPatrol::AddPoint appends the point, moved to the centre of its 0.5 m cell ((round(2x)+0.5)*0.5), with an empty action list. Nothing happens when the unit has no patrol logic. | V |
| 0x2B | UMPatrolAddPointLook | command | offf | Run 0x4B7A77 | UMPatrolAddPointLook(unit, x, y, delay): appends an action record {x, y, delay, 0} (look-at point and stay time) to the last patrol point. Nothing happens without a patrol logic or without points. | V |
| 0x2C | UMStandard | command | o | Run 0x4B7E9A | UMStandard(unit): adds AiLogicAggression(0) + AiLogicSuspection + AiLogicCorpseWatcher. | V |
| 0x2D | UMAggression | command | o | Run 0x4B7F6B | UMAggression(unit): adds AiLogicAggression (kind 4) with flag 0. | V |
| 0x2E | UMRevenge | command | o | Run 0x4B7FBA | UMRevenge(unit): adds AiLogicAggression with flag 1 (the "revenge" aggression: attacks only after having been attacked / when provoked; hierarchy.md AggrMode 1). | V |
| 0x2F | UMSuspection | command | o | Run 0x4B8089 | UMSuspection(unit): adds AiLogicSuspection (kind 3: goes to the spot of a noticed stimulus). | V |
| 0x30 | UMCorpseWatcher | command | o | Run 0x4B80D1 | UMCorpseWatcher(unit): adds AiLogicCorpseWatcher (kind 5). | V |
| 0x31 | UMPlayer | command | o | Run 0x4B7AFA | UMPlayer(unit): Brain::ClearLogics, adds AiLogicPlayer (kind 6, 0x73F0F8), Brain::ClearOrder: the unit behaves like a party member. | V |
| 0xC7 | UMFear | command | of | Run 0x4B800B | UMFear(unit, flag): adds AiLogicFear (kind 7) built with Ctor(flag != 0); flag != 0 is the "always afraid" variant. | V |
| 0xC8 | UMAg | command | of | Run 0x4B7B6C | UMAg(unit, preset): removes the kinds 3 (Suspection), 4 (Aggression), 5 (CorpseWatcher) and 7 (Fear). Then it adds, by preset: 0 = Fear(1) + Suspection + CorpseWatcher; 1 = Fear(0) + Suspection + CorpseWatcher; 2 = Aggression(flag 1, revenge) + Fear(0) + Suspection + CorpseWatcher; 3 = Aggression(0) + Fear(0) + Suspection + CorpseWatcher. Other values add nothing, and the old logics stay removed. The vendor docs list only presets 0..2. | V |
| 0xCA | UMFollow | command | oo | Run 0x4B7934 | UMFollow(unit, target): adds an AiLogicFollow (kind 10, class 0x73D1C4) that holds the target. The unit follows for good: AiLogicFollow::Update sets order kind 6 whenever the unit is idle. | V |
| 0x42 | SetSpellAggression | command | of | Run 0x4B9916 | SetSpellAggression(unit, n): no effect. The handler only reads the dword +0x170 of the unit object (`ObjRef_GetField170` 0x4B2520) and throws it away. | V |
| 0xA4 | SetPlayerAggression | command | ff | Run default 0x4B9BC5 (no-op) | SetPlayerAggression(a, b): not in the Run switch (default case), so no effect. | V |
| 0x36 | SetPlayer | command | of | Run 0x4B70E7 | SetPlayer(unit, group): type 0x50 only. It calls CUnit::SetAlarmMaskForce(PlayerRelations::GetForcedMask(group)) and CUnit::SetSide(group). So it sets the unit's side / diplomatic group (+0x250) and replaces its hostile-group mask (+0x244) by the forced mask of that side. | V |
| 0x38 | SetEnemy | command | of | Run 0x4B713A | SetEnemy(unit, group): type 0x50 only. CUnit::SetAlarmMask(mask \| 1 << group): the diplomatic group becomes hostile to the unit, as if one of its members had attacked it. It is a plain bit OR, on this unit only. | V |
| 0x37 | SetDiplomacy | command | fff | Run 0x4B7094 | SetDiplomacy(a, b, value): PlayerRelations::Set(table g_0x7C2BC4, group a, bit b, mode, applyToUnits = 1). value > 0 gives mode 0 (ally). value == 0 gives mode 1 (neutral: both bits cleared). value < 0 gives mode 2 (enemy: forced bit). It works in one direction only: it sets the relation of a toward b. The units of the groups get their masks updated. GetDiplomacy(a, b) reads the same direction. | V |
| 0x43 | InvokeAlarm | command | fff | Run 0x4B81B2 | InvokeAlarm(n, x, y): CWorldServer::ActivateLogicSlot(slot = n, pos = (x, y, 0), force = 1). Only slots 0..4 work; other values are ignored. The slot record {active byte, tick, x, y} is stored at world +0x8C + 16 n. With force and n == 0, all five records are cleared first. Then every unit without a player (+0x24C == 0) switches to the logic record n of its .mob (Brain::SelectLogicSlot), and it is woken up when its brain is "active". So `InvokeAlarm(0, 0, 0)` does not leave "no alarm": it resets the slots and leaves slot 0 marked active at (0, 0). IsAlarm(0) is then 1. | V |

**The hit records of KillUnit and InflictDamage** [V]. The field meanings come from combat.md 4.3. KillUnit uses
`Hit_Init` 0x522B40 (read in the machine code). InflictDamage builds its own record (disassembly 0x4B8153..0x4B81AA).

| Index | Meaning | KillUnit | InflictDamage(unit, n) |
|---|---|---|---|
| [0..6] | the 7 damage-type weights | **1.0 each** | 0, except [5] = 1.0 (electrical only) |
| [7] | | 0 | 0 |
| [8] | roll (to-hit) | 3.4e36 | 100.0 |
| [9] | damage | 3.4e36 | n |
| [10] | armor factor | 1.0 | 1.0 |
| [11] | location | 6 (whole body, "any") | 1 |
| [12] | direction | 0 | 0 |
| [13] | backstab factor: only a value > 1 multiplies; a value != 1 also sets stats flag bit 0 "was backstabbed" | 0 | 0 |
| [14] | called shot | 0 | 0 |

### 3.5 Unit and object queries

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x4F | HP | function -> F | o | EvalFloat 0x4B4417 | HP(unit): current hit points = [obj+0x170]+0x28 (0.0 when the object or its specific is null). | V |
| 0x50 | MaxHP | function -> F | o | EvalFloat 0x4B444F | MaxHP(unit): [obj+0x170]+0x2C. | V |
| 0x51 | Mana | function -> F | o | EvalFloat 0x4B4487 | Mana(unit): [obj+0x170]+0x34. | V |
| 0x52 | MaxMana | function -> F | o | EvalFloat 0x4B44BF | MaxMana(unit): [obj+0x170]+0x38. | V |
| 0x53 | DistanceUnitUnit | function -> F | oo | EvalFloat 0x4B4B94 | DistanceUnitUnit(a, b): planar distance sqrt(dx^2 + dy^2) of the positions (+0x1C / +0x20), z ignored; 1e30 when either object is null. | V |
| 0x54 | DistanceUnitPoint | function -> F | off | EvalFloat 0x4B4BF8 | DistanceUnitPoint(unit, x, y): planar distance to the point; 1e30 for a null object. | V |
| 0x55 | GetX | function -> F | o | EvalFloat 0x4B44F7 | GetX(obj): object +0x1C (0.0 when null). Works on any object. | V |
| 0x56 | GetY | function -> F | o | EvalFloat 0x4B4539 | GetY(obj): object +0x20. | V |
| 0x57 | GetZ | function -> F | o | EvalFloat 0x4B4563 | GetZ(obj): ground height at (x, y) + object +0x24: CUnit::TerrainZAt for units, CWorldServer::GetHeight for other objects. | V |
| 0xBF | GetFutureX | function -> F | of | EvalFloat 0x4B469F | GetFutureX(unit, t): the X of the position that the object will have at world tick (now + round(t)). It comes from object vt[52] (GetPosAt, the move predictor that Brain::TickFollow also uses). t is in world ticks of 55 ms (`CWorldServer +0x64` + t). 0.0 for a null object. | V |
| 0xC0 | GetFutureY | function -> F | of | EvalFloat 0x4B46EC | GetFutureY(unit, t): the Y of the same predicted position. | V |
| 0x63 | IsAlive | function -> F | o | EvalFloat 0x4B48C0 | IsAlive(obj): 1.0 when [obj+0x170] vt[17] returns 0 (not dead). A null object or a null specific gives 0.0, so it is "not alive" and also "not dead". | V |
| 0x64 | IsDead | function -> F | o | EvalFloat 0x4B490B | IsDead(obj): the value of [obj+0x170] vt[17] as a float (non-zero when dead); 0.0 for null. | V |
| 0x65 | GetPlayer | function -> F | o | EvalFloat 0x4B49BF | GetPlayer(unit): the unit's side / diplomatic group (+0x250) as a float; 0.0 for non-units. (Not the owning player object, which is +0x24C.) | V |
| 0x66 | GetObjectID | function -> F | o | EvalFloat 0x4B4A8C | GetObjectID(obj): object +0x0C (the .mob id) converted to float: ids above 2^24 (character ids ~1e9) are rounded to a multiple of 64. | V |
| 0x8F | GetAIClass | function -> F | o | EvalFloat 0x4B4A04 | GetAIClass(unit): unit +0x324 (the AI class from the .mob / prototype); -1.0 for non-units. | V |
| 0x99 | IsUnitInWater | function -> F | o | EvalFloat 0x4B4752 | IsUnitInWater(obj): CAIMap::IsCellWater at the object's position: bit 7 of the terrain cell byte +6 (water flag); 0.0 for null. | V |
| 0xE3 | WasLooted | function -> F | o | EvalFloat 0x4B4663 | WasLooted(obj): bit 0x100000 of the object flags (+8) (set when the unit's loot has been taken); 1.0 for a null object. | V |
| 0xE5 | IsUnitVisible | function -> F | o | EvalFloat 0x4B52BE | IsUnitVisible(unit): 1.0 when the host player sees the object: the object pointer is in the visible-object array of player 0's connection ([player0+0x20]+0x5110, count +0x5114). 0.0 for null, or when there is no player 0. | V |
| 0xE6 | IsUnitBlocked | function -> F | o | EvalFloat 0x4B545E | IsUnitBlocked(obj): object flag bit 0x800000 (BlockUnit). | V |
| 0x61 | IsEnemy | function -> F | of | EvalFloat 0x4B4951 | IsEnemy(unit, group): for units: ((1 << group) & unit+0x244 & unit+0x248) != 0 (hostile-group mask AND the unit's second mask); 0.0 for other objects. | V |
| 0x60 | GetDiplomacy | function -> F | ff | EvalFloat 0x4B485A | GetDiplomacy(a, b): PlayerRelations::GetRelation(a, b): ally 1.0, enemy -1.0, otherwise 0.0 (directional: the attitude of group a toward group b). | V |
| 0x90 | GetLeverState | function -> F | o | EvalFloat 0x4B4A49 | GetLeverState(obj): for type 0x5D objects (levers) the state index +0x238; 0.0 otherwise. | V |

### 3.6 Object lookup and groups

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x4E | GetObject | function -> O | f | EvalObject 0x4B574E | GetObject(id): CWorldServer::FindObjectById(round(id)). The "Object with ID %d not found" report goes to `Trace_Stub_A` (0x44C470), an empty function in this build. So a missing id gives a null reference: the commands then do nothing and the queries return their defaults. The argument is a .mob id. The ids of characters are too large for a float: use GetLeader, GetUnitOfPlayer or GetObjectByID for them. | V |
| 0x85 | GetObjectByName | function -> O | s | EvalObject 0x4B5800 | GetObjectByName(name): FindObjectById(String_HashCI(name)). The id of a named .mob object is the case-insensitive hash of its name. Null when absent. | V |
| 0xAB | GetObjectByID | function -> O | s | EvalObject 0x4B5842 | GetObjectByID(text): converts the text with `atol_stdcall_wrapper` (0x6E80D8; called atoi here before), up to 10 digits, then calls FindObjectById. Scripts use it for full-size ids that do not fit in a float. | V |
| 0xB4 | GetUnitOfPlayer | function -> O | ff | EvalObject 0x4B5794 | GetUnitOfPlayer(player, n): the unit of the n-th hero record of the player's party (records of 0x784 bytes, unit id at +0x1C). Null for a bad index or a bad player. | V |
| 0xE4 | GetLeader | function -> O |  | EvalObject 0x4B589C | GetLeader(): in single player, or with no live lobby server: the unit of the first party record of player 0 (id fallback 0x3B9AF5CE). In a hosted lobby: the unit of LobbyServer::FirstReadyPlayerId (the first ready player). Each call creates a new reference. | V |
| 0x22 | AddObject | command | go | Run 0x4B6BD9 | AddObject(group, obj): ObjRefCArray_InsertSorted. A group is a set of object references sorted by pointer. The object is inserted only when it is absent (pointer compare). A null object is ignored (`if (obj != 0)` in InsertSorted). | V |
| 0x23 | RemoveObject | command | go | Run 0x4B6BF0 | RemoveObject(group, obj): releases and removes the first matching entry. Nothing happens when the object is absent. | V |
| 0x58 | GroupSize | function -> F | g | EvalFloat 0x4B47B0 | GroupSize(group): the number of references. PurgeDeadObjects drops dead objects at the start of each Run and each Tick. | V |
| 0x59 | GroupAdd | function -> G | gg | EvalGroup 0x4B5BCC | GroupAdd(g1, g2): a new temporary group, the union (ObjRefCArray_Union). The temporary groups live in the pool of the VM (+0x1B0) until the current command ends. | V |
| 0x5A | GroupSub | function -> G | gg | EvalGroup 0x4B5BE2 | GroupSub(g1, g2): difference g1 \ g2. | V |
| 0x5B | GroupCross | function -> G | gg | EvalGroup 0x4B5BF8 | GroupCross(g1, g2): intersection. | V |
| 0x5C | GroupHas | function -> F | go | EvalFloat 0x4B47D0 | GroupHas(group, obj): 1.0 when the reference occurs (linear pointer compare). | V |
| 0x5D | UnitSee | function -> G | o | EvalGroup 0x4B5C0E | UnitSee(unit): a temporary group made from the seen list of the unit's AI memory (`AiMemory +0x40`, head +0x44 = CUnitServer +0xA94). `StimulusMap::SeeUnits` / `UpdateVision` fill that list (unit-ai.md). Empty for non-units. For AI units it does not mean "visible now". A monster drops a seen enemy only when the enemy dies, when the memory is reset or when the unit is removed. The range test only drops non-enemies and the units of observers owned by a player. So `UnitSee(monster)` = every living enemy it ever noticed, plus the non-enemies in range. | V |
| 0x5E | GroupSee | function -> G | g | EvalGroup 0x4B5C61 | GroupSee(group): the union of UnitSee over all members, with the same seen-list meaning. | V |
| 0xA5 | PlayerSee | function -> G | f | EvalGroup 0x4B5CCA | PlayerSee(player): everything the player sees. This is the visible set of the player's connection ([conn]+0x50F8), the player's own party units, and for each of them the units in its AI-memory seen list. | V |
| 0x62 | GetPlayerUnits | function -> G | f | EvalGroup 0x4B5DDF | GetPlayerUnits(n): all units (type 0x50) of the object manager whose side / diplomatic group (+0x250) equals n. It is not the owner player id. | V |

### 3.7 World: loading, spawning, areas, terrain

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0xA0 | AddMob | command | s | Run 0x4B9852 | AddMob(file): CWorldServer::LoadMob loads the .mob from the MAPS folder into the running world, unless it is already loaded (list +0x128). A failed load is a FatalError "CWorldServer::LoadMap. Can't load .mob". Its objects appear at once. Its own script text is compiled only by the loader (MobFile_Load). | V |
| 0x88 | AddUnitToServer | command | sssfff | Run 0x4B8B00 | AddUnitToServer(mapName, protoName, displayName, x, y, z): CWorldServer::SpawnSingleHero(id = String_HashCI(mapName), proto = protoName, name = displayName, pos) spawns a temporary CParty with one hero (SpawnPartyHeroes). The first string is the object name. Its hash becomes the unit's id, so GetObjectByName(mapName) finds the unit later. The third argument, called "NameUnitControl" by the vendor, is the display name. | I |
| 0x89 | RemoveUnitFromServer | command | o | Run 0x4B8B7F | RemoveUnitFromServer(obj): CWorldServer::RemoveObject(id of the object). The object leaves the collision map and the object hashes, and vt[5] Done runs. Units get SetPlayer(null). Both script VMs purge their references. Every player connection stops tracking it. The spells aimed at it are dropped, and the reference count is released. Same case as 0x96. | V |
| 0x96 | RemoveObjectFromServer | command | o | Run 0x4B8B7F | RemoveObjectFromServer(obj): the same code as 0x89. | V |
| 0x8A | LeaveToZone | command | fsf | Run 0x4B8BAF | LeaveToZone(player, zone, entry): CPlayerServer::ChangeMap on the player's connection, only when the player is in game. The player is taken out of the world (World::PlayerOut) and its state becomes 3 (changing map). Player +0xD8 = zone name, +0xDC = entry number. The party is stored (single player: PartyStore) or sent again (SendMsg80_Party). Then net opcode 8 + zone name + entry number is sent and flushed. The real level change happens when the client / host loads again; the script goes on. In some modes (g_0x7C2CC4 = 1 or 3), a player whose own unit is missing or dead is handled first. | V |
| 0xC3 | AddRectToArea | command | fffff | Run 0x4B9B09 | AddRectToArea(id, x1, y1, x2, y2): appends a rectangle zone (type 1) to the area `id`. GSWorld::FindOrAddRecord194 creates the area when it is missing. IsInArea tests x1 <= x <= x2, y1 <= y <= y2, so the corners must be in order. | V |
| 0xC4 | AddRoundToArea | command | ffff | Run 0x4B9B60 | AddRoundToArea(id, x, y, r): appends a circle zone (type 0, stored as r^2) to the area. | V |
| 0xC6 | DeleteArea | command | f | Run 0x4B9BAB | DeleteArea(id): ScriptTable_RemoveById destroys every record with that id and moves the rest down. | V |
| 0xC5 | IsInArea | function -> F | fff | EvalFloat 0x4B5397 | IsInArea(id, x, y): 1.0 when the point is inside any zone of the area. A circle needs the point strictly inside (d^2 < r^2). A rectangle includes its border. It creates an empty area record when the id is new. | V |
| 0xBB | IsInSquare | function -> F | ffffff | EvalFloat 0x4B51CF | IsInSquare(x, y, x1, y1, x2, y2): 1.0 when x1 <= x <= x2 and y1 <= y <= y2. The corners must be in order. | V |
| 0xBC | UnitInSquare | function -> F | offff | EvalFloat 0x4B522D | UnitInSquare(unit, x1, y1, x2, y2): the same test on the unit's position. 0.0 for null. | V |
| 0xBD | GetZValue | function -> F | ff | EvalFloat 0x4B5332 | GetZValue(x, y): CWorldServer::GetHeight(x, y), the terrain height from the height map (0 outside the map). | V |
| 0xBE | GetBSZValue | function -> F | ff | EvalFloat 0x4B535E | GetBSZValue(x, y): **the water surface height**, or the ground height where it is dry (the ATD meaning) [V, machine code]. It calls slot 28 of the server world = `CWorldServer::GetSurfaceHeight` 0x58A390 -> `CAIMap::GetSurfaceHeight` 0x5BBB20. That function returns in ST(0) the height of the AI cell (round(2x - 0.5), round(2y - 0.5)) = (ground u16 + water depth & 0x3F) / heightScale, and 0 outside the map. The handler stores ST(0) (fstp at 0x4B5383). Never used: 0 calls in 668 `.mob` scripts (the 99 maps of the original campaign, LostInAstral, test copies). For comparison, `GetZValue` has 16 calls each in LostInAstral zones 32, 34, 35, and none in the original campaign. | V |
| 0xD1 | GetMercsNumber | function -> F | f | EvalFloat 0x4B5027 | GetMercsNumber(player): CWorldServer::CountOtherLiveHeroes: the number of living units among the hero records of the player's party, minus one. 0 for an unknown player. | V |

### 3.8 Variables and quests

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x7F | GSSetVar | command | fsf | Run 0x4B8255 | GSSetVar(player, name, value). With no live lobby server (single player / client) it calls `CPlayerServer::SendMsg81_NamedValue`. The value is stored in the player's named-value map (player +0xC4, StringFloatMap_Set; setting 0 deletes the key), and net opcode 0x81 {name, float} updates the client copy. In a hosted lobby it calls LobbyServer::SetVariable(name, value): one global table for the whole session, with versions for the clients. The player argument is ignored there, and value 0 removes the entry. These are the persistent quest variables (`q.<quest>.<quest>[.<n>]`). | V |
| 0x98 | GSSetVarMax | command | fsf | Run 0x4B8322 | GSSetVarMax(player, name, value): like GSSetVar, but it keeps the larger of the old and the new value (SendMsg81_MaxValue / LobbyServer::MaxVariable). A zero result removes the lobby entry. | V |
| 0x82 | GSDelVar | command | fs | Run 0x4B841B | GSDelVar(player, name): in a lobby, LobbyServer::RemoveVariable. Otherwise StringFloatMap_Remove on the player and net opcode 0x82 {name}. | V |
| 0x80 | GSGetVar | function -> F | fs | EvalFloat 0x4B505A | GSGetVar(player, name): in a lobby, LobbyServer::GetEntryValueByName. Otherwise StringFloatMap_Get on the player (+0xC4), case-insensitive. 0.0 when missing. | V |
| 0x9F | QuestComplete | command | fs | Run 0x4B966C | QuestComplete(player, quest). Single player: it finds the quest in the quest table (StrHashTable_LookupId3, record +0xC = reward), calls CWorldServer::GiveExperience(player, reward) and marks the party store as changed. Lobby: the experience goes to all players (player 0.0 = share), but only when the lobby's current map message equals the quest name. Lobby_QuestMapFinished 0x57FB90 -> LobbyServer::OnQuestMapFinished 0x4193F0 then replaces that message by "<name>_3". There is no journal message: that comes from the script that QFinish generates. | I |
| 0xD5 | QStart | command | s | Run 0x4B9740 | QStart(quest): TriggerTable_Reset empties the global objective table (g_0x7AA608) and stores the quest name (g_0x7AA61C). QObj* calls and QFinish must follow in the same script. | V |
| 0xD6 | QFinish | command |  | Run 0x4B975D | QFinish(): TriggerTable_GenerateScript builds a WorldScript text from the table and compiles it into the running VM (Compiler_CompileText(ctx, text, 1)), which starts it. The text is: `DeclareScript Su0..SuN()`; for each objective i, `Script Su<i>(if(<cond>)then(KillScript() Su<i+1>() GSSetVar(0,"q.Q.Q.<i+1>",2) [GSSetVar(0,"q.Q.Q.<i+2>",1)]))`; a last `Script SuN(if()then(KillScript() QuestComplete(0,"Q") GSSetVar(0,"q.Q.Q",2)))`; and `WorldScript( Su0() )`. In `q.Q.Q.<n>`, objective n is 1 = received, 2 = done. | V |
| 0xD7 | QObjArea | command | f | Run 0x4B9769 | QObjArea(areaId): appends the objective {0xD7, "", id}. Condition: `any(i, Heroes, IsInArea(id, GetX(i), GetY(i)))`. | V |
| 0xD8 | QObjSeeObject | command | s | Run 0x4B97A8 | QObjSeeObject(text): {0xD8, text}. Condition: `any(i, Heroes, IsLess(DistanceUnitUnit(i, <text>), 7))`. The string is source text that is pasted into the generated script. | V |
| 0xD9 | QObjSeeUnit | command | s | Run 0x4B97A8 | QObjSeeUnit(text): {0xD9}; condition `IsUnitVisible(<text>)`. | V |
| 0xDA | QObjKillUnit | command | s | Run 0x4B97A8 | QObjKillUnit(text): {0xDA}; condition `Not(IsAlive(<text>))`. | V |
| 0xDB | QObjKillGroup | command | s | Run 0x4B97A8 | QObjKillGroup(text): {0xDB}; condition `Not(any(i, <text>, IsAlive(i)))`. | V |
| 0xDC | QObjUse | command | sf | Run 0x4B97AC | QObjUse(text, state): {0xDC, text, state}; condition `IsEqual(GetLeverState(<text>), state)`. | V |
| 0xDD | QObjGetItem | command | f | Run 0x4B97D1 | QObjGetItem(scriptId): {0xDD, "", id}; condition `HaveItem(0, id)`. | V |

### 3.9 Parties, players, items and statistics

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x9A | CreateParty | command | fs | Run 0x4B868B | CreateParty(player, name): PartyList::AddParty(name) on the global party store (g_0x7AA5A0+0x24), when the player exists. The player argument is only checked; the store is global. | V |
| 0x9B | RemoveParty | command | fs | Run 0x4B86D7 | RemoveParty(player, name): PartyList::RemoveByName(name). | V |
| 0x9C | SetCurrentParty | command | fs | Run 0x4B8723 | SetCurrentParty(player, name): stores the name in the current-party string of the party store (+0xC). ScriptParty_Resolve resolves names that contain "::" ("Store::Hero"): the part before "::" selects the party, the rest is the hero name. The current party (g_0x7AA5D4) maps to the player's own party (+0x70). | V |
| 0x86 | AddUnitToParty | command | fss | Run 0x4B856C | AddUnitToParty(player, "Party::HeroRes", protoRes): ScriptParty_Resolve, then CParty::AddHero(modelName = HeroRes, protoName = protoRes, display name ""). It appends a hero record (0x784 bytes, id +0x1C = hash of the model name). It does nothing when the name does not resolve. | V |
| 0x87 | RemoveUnitFromParty | command | fs | Run 0x4B8604 | RemoveUnitFromParty(player, "Party::HeroRes"): CParty::RemoveHeroById(String_HashCI(HeroRes)). It does nothing when the name does not resolve. | V |
| 0x83 | AddUnitUnderControl | command | fo | Run 0x4B84F9 | AddUnitUnderControl(player, unit): CUnit::SetPlayer(unit, player). It sets +0x24C and registers the unit in the player's unit table. It does not change the unit's side / diplomacy. | V |
| 0x84 | RemoveUnitFromControl | command | fo | Run 0x4B8545 | RemoveUnitFromControl(player, unit): CUnit::SetPlayer(unit, null). The player argument is ignored. | V |
| 0xD3 | RedeployParty | command | f | Run 0x4B8C0D | RedeployParty(player): the party is placed again from the current party record. Steps: World::PlayerOut(player, list) fills a list of position records of 0x1C bytes. PartyStore StoreParty / GetParty run with the player's party. When that list and the new party both have exactly one entry, the record's id (+0) is set to the hero's unit id (hero +0x1C), so the single hero comes back at the old spot. SendMsg80_Party sends the party to the client again. The start position of the connection is marked as unset (z = -1313.0, 0xC4A42000). Then World::PlayerIn(player, list, 0) spawns the party. | I |
| 0xD2 | RecalcMercBriefings | command |  | Run 0x4B9030 | RecalcMercBriefings(): CWorldServer::UpdateMercenaryFlags. For every player and merc 1..10 it sends the named values `b.merc<i>.n1_<i>`, `n2`, `n3`, `n8`..`n11` (the `%s` of the format "b.%s.nK_%i" is the string `merc<i>`, world-server.md 4.13) and "amerc_%i" (SendMsg81_NamedValue), computed from the party, the zone and the number of other living heroes. | V |
| 0xD4 | CopyItems | command | fss | Run 0x4B8922 | CopyItems(player, "A::hero", "B::hero"): clones the equipment of hero A (CParty::FindHeroById) onto hero B (HeroRecord::CloneItems, which first releases B's own items). Both heroes must exist. The wagon and the backpacks are not touched. Both names go through ScriptParty_Resolve. A name without "::", or with an unknown party name, resolves to the default `""` party, so the command acts on that party [V, [evidence/t5-bug-checks.md](evidence/t5-bug-checks.md) 11]. The result is passed to CParty::FindHeroById without a null check. So only after a script removed the `""` party does the call read `this->heroCount` at null + 0x34: an access violation. CopyStats does the same. AddUnitToParty / RemoveUnitFromParty do check. | V |
| 0x9D | CopyStats | command | fss | Run 0x4B8A0B | CopyStats(player, "A::hero", "B::hero"): copies 0x1C1 dwords of hero record A (from +0x20 on) to B (from +0x20 on). This is the whole block of stats, skills and abilities. Then it copies A's display-name string (+0). Both heroes must exist. Name resolution and the crash case are the same as for CopyItems. | V |
| 0xCB | CopyLoot | command | fss | Run 0x4B8832 | CopyLoot(player, partyFrom, partyTo): empties the item array of the target party (CParty::RemoveItem all), clones the source's items in (CParty::AddItem keepCount, merge) and sets the target's money (+0x50) to the source's. The source is unchanged. | V |
| 0xE0 | AddLoot | command | fss | Run 0x4B876B | AddLoot(player, partyFrom, partyTo): clones the source's items into the target party (merged with existing stacks) and adds the source's money to the target's. The vendor text says "moves", but the source is not emptied. | V |
| 0xDF | FixItems | command |  | Run 0x4B9611 | FixItems(): every item in the world is fully repaired, not only the party's. It goes through every item of the item manager and copies +0x24 over +0x20: `CItem +0x20` durability := `+0x24` max durability (structs.tsv), with `CItem::ResetCurrentToMax` 0x4BA030. Charges (+0x28) are not touched. | V |
| 0x92 | GiveQuestItem | command | fs | Run 0x4B941A | GiveQuestItem(player, name): the same code as GiveItem (same switch case). CWorldServer::CreateItemByName(name) builds any kind of item from its database name: quest items by their QuestItems name, others like `material.granite`. Then CPlayer::AddItems(list) puts it in the player's wagon list (+0xE4). An unknown name does nothing. | V |
| 0xA6 | GiveItem | command | fs | Run 0x4B941A | GiveItem(player, name): the same code as GiveQuestItem. | V |
| 0x93 | EraseQuestItem | command | ff | Run 0x4B955F | EraseQuestItem(player, scriptId): CPlayer::RemoveQuestItemById (0x665780) removes the first item of kind 0x3009 in the player's list (+0xE4) whose +0x4C equals the id (the QuestItems ScriptID), and tells the client. Only the wagon list is searched; items carried by units are not touched. | V |
| 0xA7 | GiveMoney | command | ff | Run 0x4B9399 | GiveMoney(player, n): player +0xC0 += round(n). Negative values are allowed, with no lower limit. Then CPlayer::AddItems(empty list) sends the change to the client. | V |
| 0xAF | GiveUnitQuestItem | command | os | Run 0x4B94A7 | GiveUnitQuestItem(unit, name): CreateItemByName. Only when the item's type id (vt[12]) is 0x14 (quest item), CUnit::AddObject4A0 appends it to the unit's own item array (+0x4A0, count +0x4A4). Other kinds are created and silently dropped. | V |
| 0xAE | RemoveQuestItem | command | of | Run 0x4B95A4 | RemoveQuestItem(unit, scriptId): removes the first entry of the unit's +0x4A0 array whose +0x4C equals the id. | V |
| 0xB3 | GiveUnitSpell | command | os | Run 0x4B9505 | GiveUnitSpell(unit, name): CWorldServer::CreateSpellItemByName(name) (name format `spell{perk;perk}`). CUnit::AddSpellSlotItem (0x531820, was AddInventoryItem) puts the spell in the first free one of the unit's 8 spell slots (+0x460, MarkNetDirty 5). When all slots are full, nothing happens. Then the CUnitServer vt[29] refresh runs. | V |
| 0xCD | GiveSkill | command | osf | Run 0x4B903F | GiveSkill(unit, skill, n): the case-insensitive name selects what is raised by n (cut to a signed char): `science` = attribute skill 0 (UnitStats_RaiseAttrSkill); `melee` 0, `archery` 1, `backstab` 2, `elemental` 3, `sense` 4, `astral` 5, `stealth` 6, `awareness` 7 (UnitStats_RaiseSkill, bytes +0x6CB[]). Max HP and mana are computed again. Unknown names do nothing. (The docs list only the first six.) | V |
| 0xCE | GiveStrength | command | of | Run 0x4B92C1 | GiveStrength(unit, n): `UnitStats_AddStrength` 0x529090 (wrongly named BoostMaxHP before). Base strength (stats +0x0C) += n, and the maxima that depend on it (max HP, ...) are computed again. The same holds for the two rows below. The packer writes `+0x10 / +0x18 / +0x20` to the str / dex / int bytes of the packed record, and the spell cost reads the int byte. | V |
| 0xCF | GiveDexterity | command | of | Run 0x4B9309 | GiveDexterity(unit, n): `UnitStats_AddDexterity` 0x529220. Base dexterity +0x14 += n, then the values are computed again. | V |
| 0xD0 | GiveIntelligence | command | of | Run 0x4B9351 | GiveIntelligence(unit, n): `UnitStats_AddIntelligence` 0x529400. Base intelligence +0x1C += n, then the values are computed again (including the packed record byte +0xE that the spell cost factor reads). | V |
| 0x97 | GodMode | command | ff | Run 0x4B6EDA | GodMode(player, mode): sets the byte at player +0x108 = (char)mode. The documented levels 1 and 2 are both real. CUnitServer::TakeHit applies damage to the player's units only while this byte is 0, so any non-zero value blocks damage. Any non-zero value also lets them run without stamina (`CUnitServer::UpdateStance` 0x548520). A value >= 2 also makes every hit of the player's units kill (`CUnitServer::BuildHitRecord` 0x54F630 -> `Hit_Init`, damage 3.4e36). | V |
| 0x7C | HaveItem | function -> F | ff | EvalFloat 0x4B4F2C | HaveItem(player, scriptId): CPlayer::HasQuestItemById (0x665640). 1.0 when an item of kind 0x3009 (quest item) with +0x4C == id is in the player's list, or when a unit of the player carries such an item in its +0x4A0 array. 0.0 for an unknown player. | V |
| 0xE1 | GetLootItemsCount | function -> F | f | EvalFloat 0x4B45E1 | GetLootItemsCount(player): player +0xEC; 0.0 for an unknown player. | V |
| 0xE2 | GetMoney | function -> F | f | EvalFloat 0x4B4622 | GetMoney(player): player +0xC0. | V |
| 0xB1 | IsPlayerInDanger | function -> F | f | EvalFloat 0x4B4F88 | IsPlayerInDanger(player): 1.0 when the connection state [player+0x20]+0x5120 == 2 (battle). | V |
| 0xB2 | IsPlayerInSafety | function -> F | f | EvalFloat 0x4B4FD7 | IsPlayerInSafety(player): 1.0 when that state == 0 (calm). | V |

### 3.10 Levers and traps

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0x95 | ActivateTrap | command | of | Run 0x4B6F30 | ActivateTrap(trap, flag): a non-zero flag sets object flag 0x80000 (armed), zero clears it. No type check, no net-dirty call. CTrapObject::Update tests the flag every tick. While it is set, the trap fires on the units within 1.0 m. | V |
| 0xCC | EnableLever | command | of | Run 0x4B7042 | EnableLever(lever, flag): type 0x5D objects only. CTrapObject::SetDisarmed(flag != 0): non-zero clears flag 0x80000, zero sets it, then MarkNetDirty(5). CLeverObject::Use also sets the flag after a use, so it looks like "lever locked / used". The vendor meaning "1 = usable" matches. (The function name is wrong: it is applied to levers.) | I |
| 0x91 | SwitchLeverState | command | of | Run 0x4B8F8B | SwitchLeverState(lever, state): type 0x5D only. CLeverObject::SwitchState(state, duration -10). Duration -10 means the animation time from the levers database (10 when the lever is not listed). The units on the lever are lifted out of the collision map, the AI blocking cell is updated and the animation phase starts. Then the units are put back. A unit left in a blocked cell is moved to the nearest free cell. | V |
| 0x9E | SwitchLeverStateEx | command | off | Run 0x4B8FD9 | SwitchLeverStateEx(lever, state, duration): like SwitchLeverState, with the given animation duration in ticks. A value <= 0 is instant. | V |
| 0xAC | SetScience | command | offffff | Run 0x4B6F6E | SetScience(lever, scriptId, skill, hands, latchkey, crowbar, key): type 0x5D only. It stores 3 dwords at lever +0x244: {bitmask (hands 1, lockpick 2, crowbar 4, key 8), round(scriptId), round(skill)}, through CMapObject::SetPos3At244, and marks net-dirty 5. (SetPos3At244 is a wrong name: the record says how the lever can be opened.) | V |

### 3.11 Time, weather, alarms

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0xB6 | RunWorldTime | command | f | Run 0x4B98E6 | RunWorldTime(h): CWorldServer::SetTimeScale(default g_0x79BE5C), then SetTime(h). The clock runs at the default speed from hour h. | V |
| 0xB7 | FixWorldTime | command | f | Run 0x4B98BE | FixWorldTime(h): SetTimeScale(0), then SetTime(h). The clock stands still at hour h. | V |
| 0xB5 | GetWorldTime | function -> F |  | EvalFloat 0x4B519A | GetWorldTime(): fmod(tick * timeScale(world +0x20) + base(+0x1C), 24) hours. Verified in the disassembly; the decompile is garbled. | V |
| 0xAA | IsNight | function -> F |  | EvalFloat 0x4B517C | IsNight(): the night value of the world (world +0x84, a float 0..1). It is not a boolean: the user read 0.44 in the evening. | V |
| 0xB8 | SetWaterLevel | command | fff | Run 0x4B9810 | SetWaterLevel(basin, level, delay): the table at world +0x70 holds {id, steps, level, step} records. The command finds or adds the record `basin` and sets steps = max(1, round(delay)), step = (level - current) / steps. Each game tick, `WaterLevels::Tick` 0x6D44E0 (called from `CWorldServer::Update`) moves every record one step (stepsLeft--, level += step). While any record still moves, it sets dirty bit 0x20 on every player, so message 0x73 replicates the whole table. The table is also saved with the zone. | V |
| 0x1E | SetWind | command | ffff | Run 0x4B992C | SetWind(x, y, z, force): CWorldServer::SetWind (the decompile of this id still says SetLighting). It stores the wind vector and the strength (force limited to 0..1) and flags every player for a net update (flag 8 -> opcode 0x72). | V |
| 0x1F | SetBackGroundColor | command | fff | Run 0x4B99CF | SetBackGroundColor(r, g, b): sets the background colour of the render globals to 0xFF000000 \| rgb (each value / 255), in the local process only (g_0x7AF060 + 0x14). It is not replicated. | V |
| 0x1 | SetSunLight | command | fffffffff | Run default 0x4B9BC5 (no-op) | SetSunLight(...): no effect. Id 1 is outside the range of the Run switch (2..0xE8). | V |
| 0x67 | IsAlarm | function -> F | f | EvalFloat 0x4B4ABC | IsAlarm(n): the active byte of alarm slot n (world +0x8C + 16 n). n is not range checked. | V |
| 0x8B | AlarmTime | function -> F | f | EvalFloat 0x4B4AFB | AlarmTime(n): the world tick at which slot n was activated. | V |
| 0x8C | AlarmPosX | function -> F | f | EvalFloat 0x4B4B30 | AlarmPosX(n): the slot's x. | V |
| 0x8D | AlarmPosY | function -> F | f | EvalFloat 0x4B4B62 | AlarmPosY(n): the slot's y. | V |

### 3.12 Light, particle, lightning and sound effects

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0xB | CreatePointLight | command | ffffffff | Run 0x4B6C7A | CreatePointLight(id, x, y, z, radius, r, g, b): GSLights_Create. It replaces the light record with that id (the old CEffectPointLight is removed). It creates an effect of type 0x4B (position; radius +0x158, a negative radius is a dark light; colour = rgb / 255) and adds it with CWorldServer::AddEffectObject, so it is replicated like any effect. | V |
| 0xC | MovePointLight | command | ffffff | Run 0x4B6C87 | MovePointLight(id, x, y, z, steps, remove): velocity per tick = (target - position) / steps. GSWorld::Tick moves the light every tick. When the steps are used up, it deletes the light if `remove` is non-zero. | V |
| 0xD | DeletePointLight | command | f | Run 0x4B6C94 | DeletePointLight(id): takes the first record with that id, calls RemoveEffectObject and releases it. | V |
| 0xE | CreateParticleSource | command | fffffs | Run 0x4B6CA1 | CreateParticleSource(id, x, y, z, size, name): GSWorld::CreateEffect. `name` (case-insensitive) must be in the table of 64 entries at 0x78B120: AcidRay, FireArrow, FireBall, CampFire, FireBlast, LightningBlast, Fire, Smoke, VulcanSmoke, Healing, PoisonFog, Geyser, Tornado, Casting, Nuke, Mushroom, Link, BlueGas, Sphere*, ClayRing, Teleport, Modifier1..12, Antimagic, Casting*, ZoneExit, Portal, PortalStar, Cylinder1/2, FireStar, AcidStar, Sparks, VisionStar1..3, Regeneration, Silence, FeebleMind, FeetCloud1/2, CurseStars, CurseHolder, StartTrans, Transform. An unknown name does nothing. It creates a CEffectParticle of type 0x4A (+0x158 = the particle type 0x2000+k, +0x15C = size) in the effect list GSWorld+0x14 under `id`. An existing id is replaced. A negative id means an automatic id from a counter that counts down. | V |
| 0x10 | MoveParticleSource | command | ffffff | Run 0x4B6CAE | MoveParticleSource(id, x, y, z, steps, remove): like MovePointLight, for the particle source list (GSEffects_MoveTo). | V |
| 0x11 | DeleteParticleSource | command | f | Run 0x4B6CBB | DeleteParticleSource(id): removes the first node with that id from the effect list (ids are unique there). | V |
| 0x12 | AttachParticleSource | command | ff | Run 0x4B6D1D | AttachParticleSource(id, unitId): CEffect::SetField168 (= the attach-unit id of CEffectParticle) on the source `id`, with round(unitId) = the numeric id of the unit to follow. | V |
| 0xE7 | AttachParticles | command | fo | Run 0x4B6D92 | AttachParticles(id, obj): the same, with the object's id (obj +0x0C). Nothing happens when obj is null. | V |
| 0xBA | SetParticleSourceSize | command | ff | Run 0x4B6DFB | SetParticleSourceSize(id, size): CEffect::SetField15C (= the scale of CEffectParticle) of the source `id`. | V |
| 0xF | CreateLightning | command | ffffffff | Run 0x4B6E61 | CreateLightning(id, x1, y1, z1, x2, y2, z2, width): GSWorld::CreateObject4D. It makes a CEffectLightning of type 0x4D from (x1,y1,z1) to (x2,y2,z2) (CEffectLightning::SetEndpoints, width +0x164) and stores it in the pair list +0x4C under id (negative = automatic id). An existing id is not replaced: a second object is added. | V |
| 0x1A | DeleteLightning | command | f | Run 0x4B6E6E | DeleteLightning(id): removes every lightning node with that id from the pair list +0x50 (the loop does not stop at the first). | V |
| 0x16 | CreateFXSource | command | ffffffs | Run 0x4B81FE | CreateFXSource(id, x, y, z, volume, radius, wav): a looping sound at a point that lives until `DeleteFXSource`. GSWorld::CreateSoundSource 0x4BD310 (shared with 0x18) creates a CEffectSound of type 0x48 at (x,y,z) with the wav name (+0x14C), volume +0x24C and radius +0x250. It adds the sound with AddEffectObject and keeps it in the named list (GSWorld+0x34, records of 0x34 bytes) under `id`. An existing id is replaced; id < 0 means an automatic id that counts down. The record flag +0x20 = 0. Unlike CreateFX, the sound's byte +0x254 keeps the constructor value 1: this is the loop flag (section 5). GSWorld::Tick also scans this list. Records with flag 0 get a countdown (+0x30). When it drops below 1, the sound is removed and created again around the point, with the scatter / delay fields +0x24..+0x2C. This command does not set those fields for a new record (Record52_CopyCtor copies an uninitialised stack temporary). Because of the inverted test in that loop (section 5), the loop serves these records with garbage values; whether this ever shows in the game was not tested. The shipped maps use it for one-off teleport sounds and stop it with DeleteFXSource(id). | I |
| 0x17 | CreateFX | command | fffffs | Run 0x4B81F1 | CreateFX(x, y, z, volume, radius, wav): GSWorld::CreateSoundOnce 0x4BD260. The same sound object with +0x254 = 0, added with AddEffectObject and not kept. It plays the wave once at the point. | V |
| 0x18 | CreateRandomizedFXSource | command | fffffffffs | Run 0x4B81FE | CreateRandomizedFXSource(id, x, y, z, volume, radius, minDelay, maxDelay, scatter, wav): these sounds never play in the unpatched game. It is the same function as 0x16. The arguments describe a sound near one point, not a box as the vendor text says. It stores a record without a sound object under `id`, with flag +0x20 = 1, scatter +0x24, minDelay +0x28, maxDelay +0x2C (rounded) and countdown +0x30 = 0. The only code that spawns from such records is the respawn loop in GSWorld::Tick (random position x/y +- scatter, random delay in [min, max] ticks). That loop tests `flag == 0` and skips flag-1 records: the test is inverted (section 5). um-engine 0.14.3 fixes it. | I |
| 0x19 | DeleteFXSource | command | f | Run 0x4B820B | DeleteFXSource(id): removes the first node with that id from the named effect list. Its sound object is removed too. | V |
| 0x1C | PlayFX | command | ffffs | Run default 0x4B9BC5 (no-op) | PlayFX(...): not in the Run switch, so no effect. | V |

### 3.13 Camera, movies, music, console, messages, spells

| id | name | kind | params | handler | behaviour | st |
|---|---|---|---|---|---|---|
| 0xA1 | PlayCamera | command | s | Run 0x4B9A22 | PlayCamera(name): Camera_PlayCamFile 0x578820 (name, mode 0) -> CCamera::LoadCamFile. It loads the camera path (CAMERA folder) into the camera controller and, on success, sets camera flag 0x20 (IsCameraPlaying). It acts only in the process that runs the script; nothing is sent. | V |
| 0xA2 | IsCameraPlaying | function -> F |  | EvalFloat 0x4B5154 | IsCameraPlaying(): camera flags & 0x20. | V |
| 0xC1 | PlayMovie | command | s | Run 0x4B9A45 | PlayMovie(name): Movie_PlayFile("<game dir>Movies\" + name, ...) plays the Bink file on the local machine. It blocks the game thread until the movie ends or is skipped. | V |
| 0x1D | PlayMusic | command | fs | Run 0x4B9873 | PlayMusic(player, name): CPlayerServer::SendMsg0D_MusicTrack (0x66EB90, was SendMsg0D_String) sends net opcode 0x0D + the name to that player's connection. The client (`CPlayerClient::OnMsg0D_MusicTrack` 0x669F40) calls `CMusicSystem::PlayForcedTrack` 0x6B5270. Only while the music system is in zone mode (+0x38 == 1), it plays `<name>.mp3` as a forced track (mode 4, forced flag +0x50 = 1). Otherwise nothing happens. | V |
| 0x13 | SetCameraPosition | command | fff | Run default 0x4B9BC5 (no-op) | SetCameraPosition(x, y, z): no-op (default case). The docs and the user's test agree. | V |
| 0x14 | SetCameraOrientation | command | f | Run default 0x4B9BC5 (no-op) | SetCameraOrientation(a): no-op. | V |
| 0x6 | SetDirectionToObject | command | f | Run default 0x4B9BC5 (no-op) | SetDirectionToObject(n): no-op. | V |
| 0x21 | ShowBitmap | command | fs | Run default 0x4B9BC5 (no-op) | ShowBitmap(n, name): no-op. | V |
| 0xA3 | ShowCredits | command | s | Run default 0x4B9BC5 (no-op) | ShowCredits(name): no-op. | V |
| 0x7D | ConsoleFloat | command | f | Run 0x4B997A | ConsoleFloat(x): GSLexer_SetFlag4AndRun(cout g_0x7C55A8, x). It sets the stream flag +4 = 1, writes the value as a double (ostream::operator<<(double)), then endl. The `#` console prefix uses it. | V |
| 0x7E | ConsoleString | command | s | Run 0x4B99A2 | ConsoleString(s): `cout << s << endl` on the same stream (`$` prefix). | V |
| 0x39 | SendEvent | command | ff | Run 0x4B6EB6 | SendEvent(a, b): no effect. CPlayerManager::BroadcastMsg12(round(a), round(b)) sends net message 0x12 to every player's connection. It has 5 bytes: one uninitialised byte + u32 round(b). `a` is never written (disassembly of `CPlayerServer::SendMsg12_WorldByte` 0x66D730, called SendMsg12 here before). The client stores the u32 in CWorldClient +0x7c0, which nothing reads. Neither argument is a player filter. | V |
| 0x3A | SendStringEvent | command | fs | Run 0x4B6F0F | SendStringEvent(n, text): CPlayerManager::BroadcastMsgString sends, to every player's connection, the single byte 0x13 and the text, zero-terminated. The sender ignores the first argument (disassembled: SendMsgString never reads it), so the vendor "nPlayer" has no effect. The clients interpret the text ("say sNN", "tutorial", "briefing", "constr", ...). | V |
| 0xA8 | CastSpellPoint | command | sffff | Run 0x4B7569 | CastSpellPoint(spell, x1, y1, x2, y2): CSpellManager::CreateSpellByName(spell) (`spell{perk;perk}` syntax), then CWorldServer::CastSpellMulti(spell, caster = none, from (x1,y1,0), no target unit, to (x2,y2,0)). The spell object is released afterwards. The names are the spell code column (`fireball`, `stun`, `enlarge{e1;e1}`), case-sensitive. An unknown spell name **crashes the game** [V live]. The unknown code (`Enlarge`) is inserted into the code map with 0, and the cast goes on with a null prototype: an error box with garbage text, then an access violation. | V |
| 0xA9 | CastSpellUnit | command | sffo | Run 0x4B760D | CastSpellUnit(spell, x, y, unit): CastSpellMulti with the effect start (x, y, 0) and the unit as target (its position is the target point). Nothing happens for a null unit. | V |

## 4. Index by id

The table is sorted by id. The `sec` column is the section that describes the behaviour. Id ranges of the four
switches:

- `Run`: ids 0x2..0xE8.
- `EvalFloat` (F): 0x45..0xE6.
- `EvalObject` (O): 0x4E 0x85 0xAB 0xB4 0xE4.
- `EvalGroup` (G): 0x59 0x5A 0x5B 0x5D 0x5E 0x62 0xA5.

| id | name | sec | id | name | sec |
|---|---|---|---|---|---|
| 0x1 | SetSunLight | 3.11 | 0x76 | DeclareScript | 3.1 |
| 0x2 | MoveToPoint | 3.4 | 0x77 | GlobalVars | 3.1 |
| 0x3 | RotateTo | 3.4 | 0x78 | (assign) | 3.1 |
| 0x4 | MoveToObject | 3.4 | 0x79 | KillScript | 3.2 |
| 0x5 | StartAnimation | 3.4 | 0x7A | (number) | 3.1 |
| 0x6 | SetDirectionToObject | 3.13 | 0x7B | (string) | 3.1 |
| 0x7 | Sleep | 3.2 | 0x7C | HaveItem | 3.9 |
| 0x8 | (call) | 3.1 | 0x7D | ConsoleFloat | 3.13 |
| 0x9 | WaitSegment | 3.2 | 0x7E | ConsoleString | 3.13 |
| 0xA | WaitEndAnimation | 3.2 | 0x7F | GSSetVar | 3.8 |
| 0xB | CreatePointLight | 3.12 | 0x80 | GSGetVar | 3.8 |
| 0xC | MovePointLight | 3.12 | 0x82 | GSDelVar | 3.8 |
| 0xD | DeletePointLight | 3.12 | 0x83 | AddUnitUnderControl | 3.9 |
| 0xE | CreateParticleSource | 3.12 | 0x84 | RemoveUnitFromControl | 3.9 |
| 0xF | CreateLightning | 3.12 | 0x85 | GetObjectByName | 3.6 |
| 0x10 | MoveParticleSource | 3.12 | 0x86 | AddUnitToParty | 3.9 |
| 0x11 | DeleteParticleSource | 3.12 | 0x87 | RemoveUnitFromParty | 3.9 |
| 0x12 | AttachParticleSource | 3.12 | 0x88 | AddUnitToServer | 3.7 |
| 0x13 | SetCameraPosition | 3.13 | 0x89 | RemoveUnitFromServer | 3.7 |
| 0x14 | SetCameraOrientation | 3.13 | 0x8A | LeaveToZone | 3.7 |
| 0x16 | CreateFXSource | 3.12 | 0x8B | AlarmTime | 3.11 |
| 0x17 | CreateFX | 3.12 | 0x8C | AlarmPosX | 3.11 |
| 0x18 | CreateRandomizedFXSource | 3.12 | 0x8D | AlarmPosY | 3.11 |
| 0x19 | DeleteFXSource | 3.12 | 0x8E | SetCP | 3.4 |
| 0x1A | DeleteLightning | 3.12 | 0x8F | GetAIClass | 3.5 |
| 0x1B | PlayAnimation | 3.4 | 0x90 | GetLeverState | 3.5 |
| 0x1C | PlayFX | 3.12 | 0x91 | SwitchLeverState | 3.10 |
| 0x1D | PlayMusic | 3.13 | 0x92 | GiveQuestItem | 3.9 |
| 0x1E | SetWind | 3.11 | 0x93 | EraseQuestItem | 3.9 |
| 0x1F | SetBackGroundColor | 3.11 | 0x94 | Sentry | 3.4 |
| 0x21 | ShowBitmap | 3.13 | 0x95 | ActivateTrap | 3.10 |
| 0x22 | AddObject | 3.6 | 0x96 | RemoveObjectFromServer | 3.7 |
| 0x23 | RemoveObject | 3.6 | 0x97 | GodMode | 3.9 |
| 0x24 | UMClear | 3.4 | 0x98 | GSSetVarMax | 3.8 |
| 0x25 | UMSentry | 3.4 | 0x99 | IsUnitInWater | 3.5 |
| 0x26 | UMGuard | 3.4 | 0x9A | CreateParty | 3.9 |
| 0x27 | UMGuardEx | 3.4 | 0x9B | RemoveParty | 3.9 |
| 0x28 | UMPatrol | 3.4 | 0x9C | SetCurrentParty | 3.9 |
| 0x29 | UMPatrolClear | 3.4 | 0x9D | CopyStats | 3.9 |
| 0x2A | UMPatrolAddPoint | 3.4 | 0x9E | SwitchLeverStateEx | 3.10 |
| 0x2B | UMPatrolAddPointLook | 3.4 | 0x9F | QuestComplete | 3.8 |
| 0x2C | UMStandard | 3.4 | 0xA0 | AddMob | 3.7 |
| 0x2D | UMAggression | 3.4 | 0xA1 | PlayCamera | 3.13 |
| 0x2E | UMRevenge | 3.4 | 0xA2 | IsCameraPlaying | 3.13 |
| 0x2F | UMSuspection | 3.4 | 0xA3 | ShowCredits | 3.13 |
| 0x30 | UMCorpseWatcher | 3.4 | 0xA4 | SetPlayerAggression | 3.4 |
| 0x31 | UMPlayer | 3.4 | 0xA5 | PlayerSee | 3.6 |
| 0x32 | BlockUnit | 3.4 | 0xA6 | GiveItem | 3.9 |
| 0x33 | Guard | 3.4 | 0xA7 | GiveMoney | 3.9 |
| 0x34 | Idle | 3.4 | 0xA8 | CastSpellPoint | 3.13 |
| 0x35 | KillUnit | 3.4 | 0xA9 | CastSpellUnit | 3.13 |
| 0x36 | SetPlayer | 3.4 | 0xAA | IsNight | 3.11 |
| 0x37 | SetDiplomacy | 3.4 | 0xAB | GetObjectByID | 3.6 |
| 0x38 | SetEnemy | 3.4 | 0xAC | SetScience | 3.10 |
| 0x39 | SendEvent | 3.13 | 0xAD | SetCPFast | 3.4 |
| 0x3A | SendStringEvent | 3.13 | 0xAE | RemoveQuestItem | 3.9 |
| 0x3B | Follow | 3.4 | 0xAF | GiveUnitQuestItem | 3.9 |
| 0x3C | Attack | 3.4 | 0xB0 | Rest | 3.4 |
| 0x3D | Cast | 3.4 | 0xB1 | IsPlayerInDanger | 3.9 |
| 0x3E | Crawl | 3.4 | 0xB2 | IsPlayerInSafety | 3.9 |
| 0x3F | Stand | 3.4 | 0xB3 | GiveUnitSpell | 3.9 |
| 0x40 | Walk | 3.4 | 0xB4 | GetUnitOfPlayer | 3.6 |
| 0x41 | Run | 3.4 | 0xB5 | GetWorldTime | 3.11 |
| 0x42 | SetSpellAggression | 3.4 | 0xB6 | RunWorldTime | 3.11 |
| 0x43 | InvokeAlarm | 3.4 | 0xB7 | FixWorldTime | 3.11 |
| 0x44 | InflictDamage | 3.4 | 0xB8 | SetWaterLevel | 3.11 |
| 0x45 | IsEqual | 3.3 | 0xB9 | SleepUntilIdle | 3.2 |
| 0x46 | IsLess | 3.3 | 0xBA | SetParticleSourceSize | 3.12 |
| 0x47 | IsGreater | 3.3 | 0xBB | IsInSquare | 3.7 |
| 0x48 | IsEqualString | 3.3 | 0xBC | UnitInSquare | 3.7 |
| 0x49 | Add | 3.3 | 0xBD | GetZValue | 3.7 |
| 0x4A | Sub | 3.3 | 0xBE | GetBSZValue | 3.7 |
| 0x4B | Mul | 3.3 | 0xBF | GetFutureX | 3.5 |
| 0x4C | Div | 3.3 | 0xC0 | GetFutureY | 3.5 |
| 0x4D | Not | 3.3 | 0xC1 | PlayMovie | 3.13 |
| 0x4E | GetObject | 3.6 | 0xC2 | HideObject | 3.4 |
| 0x4F | HP | 3.5 | 0xC3 | AddRectToArea | 3.7 |
| 0x50 | MaxHP | 3.5 | 0xC4 | AddRoundToArea | 3.7 |
| 0x51 | Mana | 3.5 | 0xC5 | IsInArea | 3.7 |
| 0x52 | MaxMana | 3.5 | 0xC6 | DeleteArea | 3.7 |
| 0x53 | DistanceUnitUnit | 3.5 | 0xC7 | UMFear | 3.4 |
| 0x54 | DistanceUnitPoint | 3.5 | 0xC8 | UMAg | 3.4 |
| 0x55 | GetX | 3.5 | 0xC9 | Lie | 3.4 |
| 0x56 | GetY | 3.5 | 0xCA | UMFollow | 3.4 |
| 0x57 | GetZ | 3.5 | 0xCB | CopyLoot | 3.9 |
| 0x58 | GroupSize | 3.6 | 0xCC | EnableLever | 3.10 |
| 0x59 | GroupAdd | 3.6 | 0xCD | GiveSkill | 3.9 |
| 0x5A | GroupSub | 3.6 | 0xCE | GiveStrength | 3.9 |
| 0x5B | GroupCross | 3.6 | 0xCF | GiveDexterity | 3.9 |
| 0x5C | GroupHas | 3.6 | 0xD0 | GiveIntelligence | 3.9 |
| 0x5D | UnitSee | 3.6 | 0xD1 | GetMercsNumber | 3.7 |
| 0x5E | GroupSee | 3.6 | 0xD2 | RecalcMercBriefings | 3.9 |
| 0x5F | Random | 3.3 | 0xD3 | RedeployParty | 3.9 |
| 0x60 | GetDiplomacy | 3.5 | 0xD4 | CopyItems | 3.9 |
| 0x61 | IsEnemy | 3.5 | 0xD5 | QStart | 3.8 |
| 0x62 | GetPlayerUnits | 3.6 | 0xD6 | QFinish | 3.8 |
| 0x63 | IsAlive | 3.5 | 0xD7 | QObjArea | 3.8 |
| 0x64 | IsDead | 3.5 | 0xD8 | QObjSeeObject | 3.8 |
| 0x65 | GetPlayer | 3.5 | 0xD9 | QObjSeeUnit | 3.8 |
| 0x66 | GetObjectID | 3.5 | 0xDA | QObjKillUnit | 3.8 |
| 0x67 | IsAlarm | 3.11 | 0xDB | QObjKillGroup | 3.8 |
| 0x68 | Every | 3.2 | 0xDC | QObjUse | 3.8 |
| 0x69 | Any | 3.2 | 0xDD | QObjGetItem | 3.8 |
| 0x6A | Sum | 3.2 | 0xDE | SleepUntil | 3.2 |
| 0x6B | For | 3.2 | 0xDF | FixItems | 3.9 |
| 0x6C | ForIf | 3.2 | 0xE0 | AddLoot | 3.9 |
| 0x6D | `(` | 3.1 | 0xE1 | GetLootItemsCount | 3.9 |
| 0x6E | `)` | 3.1 | 0xE2 | GetMoney | 3.9 |
| 0x6F | if | 3.1 | 0xE3 | WasLooted | 3.5 |
| 0x70 | then | 3.1 | 0xE4 | GetLeader | 3.6 |
| 0x71 | `,` | 3.1 | 0xE5 | IsUnitVisible | 3.5 |
| 0x72 | `=` | 3.1 | 0xE6 | IsUnitBlocked | 3.5 |
| 0x73 | `:` | 3.1 | 0xE7 | AttachParticles | 3.12 |
| 0x74 | WorldScript | 3.1 | 0xE8 | ResetTarget | 3.4 |
| 0x75 | Script | 3.1 |  | |  |

### 4.1 Which commands the shipped maps use (`script-usage.tsv`) [V]

The `SS_TEXT` scripts of every `.mob` were decrypted (mob-format.md), and the calls `Name(` were counted in two sets:

- the original campaign: 99 maps in `Evil Islands\maps`;
- the LostInAstral mod: 130 maps.

Hard Lands is left out (a reference mod of poor quality). The generated quest scripts of the `.mq` files and console
input are not counted. For each command, `script-usage.tsv` gives the number of maps and calls in both sets.

- Most used in the campaign: `KillScript` (95 maps, 3346 calls), `GetObject` (1925), `AddObject` (1881), `GSSetVarMax`
  (1449), `GetObjectByID` (1066), `IsEqual` (760), `GSGetVar` (706), `IsLess` (606), `Sleep` (97 maps, 523).
- **58 of the exe's commands are used by no map in either set.** 71 are unused in the campaign alone. The full list is
  the rows with 0 / 0 in `script-usage.tsv`. Among the 58:
  - `GiveUnitSpell`. So no shipped map can hand out the shapechange / comprehend spells of spells.md either.
  - `CreateRandomizedFXSource`, `GetBSZValue`, `RemoveObject`, `SetEnemy`.
  - every `UM*` AI preset command (`UMAg`, `UMPatrol*`, `UMGuardEx`, `UMSuspection`, `UMCorpseWatcher`);
  - the camera commands (`PlayCamera`, `SetCameraPosition`, `SetCameraOrientation`);
  - `SetSunLight`, `SetWind`, `ShowCredits`, `GodMode`.
- **17 command names do not exist in game.exe**: `GameOver`, `GameOverMSG`, `Sin`, `Cos`, `Pow`, `StrCat`, `StrLen`,
  `StrToFloat`, `FloatToStr`, `DistancePointPoint`, `NearestUnit`, `UnitsNearPoint`, `GetArmor`, `GetObjectStringID`,
  `GetPlayerOfUnit`, `GetUnitExp`, `Standt`. Their strings are in EIStarter's `addon.dll` and in
  `Engine\EI_Plugin.asi`, which add them to the script language. A map that uses them needs those plugins. Only
  LostInAstral uses any of them: `GameOver` (35 calls) and `GameOverMSG` (1).
- Spelling: the names in game.exe are `QFinish` and `SetBackGroundColor`. The lexer matches names case-insensitively, so
  `Qfinish` works. The ATD spelling `SetBackgroudColor` (formerly in um.dll's checker table and in the multitool's map-editor
  list) is not a prefix of any name and would not compile; both tables use `SetBackGroundColor` since 2026-12-05 (#163). No
  shipped map uses either spelling.

## 5. What is not known

This section lists the open questions. It starts with one settled game bug, because other pages link to it here.

### 5.1 The sound-source respawn test is inverted (a game bug) [V]

- **Where**: the sound-source respawn loop in `GSWorld::Tick`, machine code 0x4BF156..0x4BF2D8.
- **The bug**: the loop serves the records with flag `+0x20 == 0`. Those are the `CreateFXSource` records, whose timer
  fields are uninitialised stack data. The `CreateRandomizedFXSource` records have flag 1 and are skipped. So **the
  test is inverted**. An outside reverse engineer confirmed this independently from the same disassembly.
- **What the served body does** is the randomized-source logic, which only makes sense for `CreateRandomizedFXSource`
  records:
  1. The countdown runs out.
  2. A new delay is chosen: `min + rand() % (max - min + 1)`.
  3. The old sound object is released.
  4. A new one is created at the record position, with x and y each moved by a uniform random offset in
     [-scatter, +scatter] (two ISAAC words; z unchanged), with the record's volume, radius and wave.
  5. `AddEffectObject` adds it.
- **Effect in the shipped game**: the `CreateFXSource` sounds (flag 0) are torn down and created again at garbage
  intervals and offsets, because their delay / scatter fields are uninitialised stack data. The
  `CreateRandomizedFXSource` sounds never play.
- **Fix**: one byte, `jne` -> `je` at 0x4BF161. **um-engine 0.14.3 has the fix** (byte patch
  `GSWorld::RandomizedSoundSources`, on by default).
- **Usage** (decrypted `.mob` scripts of the original campaign + LostInAstral, 229 maps): `CreateRandomizedFXSource` 0
  calls, `CreateFXSource` 187 calls in 19 maps (mostly the `bz*` base scenes, zone1 / 10 / 19 / 21), `DeleteFXSource` 81.
  So the visible part of the bug, if any, is on the `CreateFXSource` sounds. **Open:** whether their uninitialised
  timers ever come out small enough to fire is a [V live] check that was not done.

The difference between `CreateFXSource` and `CreateFX` is settled [V]. The only difference is the byte `+0x254` of the
`CEffectSound` (1 vs 0), and it is the **loop flag**:

- `CEffectSound::Play` 0x6763A0 passes it as the loop argument of `Play3D` (AIL loop count 0 = endless).
- `CEffectSound::Update` 0x6762F0 keeps the effect alive while it is set.
- So `CreateFXSource` makes a looping emitter that lives until `DeleteFXSource`. `CreateFX` plays the wave once, and the
  effect is removed when it ends.
- `+0x258` (formerly called "loop") only picks the priority (1000 when set, else 0). The script handlers never set it.

### 5.2 Open questions

- **GetBSZValue** (0xBE): it works (see its row). What "BSZ" stands for is a guess.
- **BlockUnit / ActivateTrap**: they change object flag bits (0x800000, 0x80000) without `MarkNetDirty`. Whether and
  how clients get these bits (probably through the generic flag byte in the net state) was not checked. For
  **HideObject** (0x10000, also without `MarkNetDirty`) the row in section 3.4 gives the answer: only the replication
  filter of the base zones reads it. The vendor text says that briefing zones use it.
- **EnableLever**: both `CLeverObject::Use` and `EnableLever(0)` set the flag. The exact reading ("used up" or
  "disabled") is open.
- **FixItems**: it does `+0x20 := +0x24` on every item. The names of this field pair differ: "count" in hierarchy.md,
  "condition" in the vendor text, durability / max durability in structs.tsv.
- **QuestComplete in a lobby**: the `"<name>_3"` map progression is inferred from `LobbyServer::OnQuestMapFinished`
  0x4193F0 (was OnMapUnloaded).
- **UnitSee / GroupSee**: taken to be the seen-unit list of the AI memory (`CUnitServer+0xA94`). The perception code
  maintains the list; it was not read here.
- **IsEnemy**: according to hierarchy.md, the second mask at unit `+0x248` is a stimulus-channel mask. The combined test
  is read from the code; its gameplay meaning was not.
- **SendStringEvent receivers** (clients) were not traced. Only the sender side is described. (For SendEvent the row
  describes the client side.)
- No user of the console VM (world +0x12A6C) besides the console and `World_ScriptSpawnFlash` was found. The exact
  meaning of `CWorldServer+0x160` is only known as "set by PlayerIn".

## 6. Where the code differs from the vendor reference (scripting.md)

Each point gives what the code does where the vendor reference says something else or says nothing.

- **AddLoot** does not move. The source wagon is left as it is: items are cloned, money is added. **CopyLoot** replaces
  the target (items and money), also without changing the source.
- **InflictDamage** is a hit with no attacker. The kill-experience path of `TakeHit` needs an attacker, so it grants no
  XP. It is pure electrical damage (weight [5] only). That weight also makes it count as a spell hit: it always lands,
  death kind 7. The unit loses n minus its electrical armour on body part 1 (section 3.4).
- **CreateRandomizedFXSource** takes (id, x, y, z, volume, radius, minDelay, maxDelay, scatter, wav). The arguments
  describe a respawning sound near one point, not a box. But the code that should serve it skips it (section 5).
- **SendStringEvent** ignores its first argument. **SendEvent** has no player filter. Both go to every connection
  (opcodes 0x13 / 0x12).
- **UMRevenge** is an `AiLogicAggression` with flag 1 (retaliation), not a fear logic. **UMAg** knows presets 0..3.
- There is **no `else`**, and no `if` inside command lists. `Script` bodies are lists of independent `if / then` pairs
  that fire every tick.
- **Sleep** (or any wait) inside a `For` body ends only the iteration. **KillScript** is an error after the first
  `Sleep` of a body.
- **GetPlayerUnits** and **GetPlayer** work on the unit's side (diplomatic group, +0x250), not on its owner player.
- **IsNight** returns a float (the night factor), not a boolean.
- **InvokeAlarm(0, 0, 0)** clears all slots but leaves slot 0 active.
- **FixItems** repairs every item in the world's item manager, not only the party's.
- **GiveSkill** also knows `stealth` and `awareness`.
- **GSSetVar / GSGetVar / GSSetVarMax / GSDelVar** ignore the player in a hosted lobby (one table for the session). In
  all modes a value of 0 deletes the entry.
- **GetObject** of a missing id reports nothing (the error function is empty).
- **DeleteParticleSource** removes the first node with the id. **DeleteLightning** removes every node with the id.
  **CreateLightning** with an existing id adds a second lightning.
- **GodMode**: `TakeHit` tests "non-zero" (no damage) and `BuildHitRecord` tests "> 1" (one-hit kills). So the two
  documented levels exist (combat.md 4.3).
- The functions.tsv text of `Compiler_CompileText` has the keyword ids 0x75 / 0x76 swapped. 0x75 = `Script`, 0x76 =
  `DeclareScript`; the order in this page's table is right.
- **Separators**: commas separate arguments and declarations only. Statements and the conditions of an `if` are written
  one after the other. A `,` between them is a compile error (3 / 9). In a `.mob`, this silently drops everything from
  that point on (script-vm.md 4).
- **For / ForIf** bodies cannot use the parameters of the enclosing `Script` (compile error 7). Use a `GlobalVars`
  variable instead.
- **PlayMusic** works only while the music system of that player's client is in zone mode. The client appends `.mp3` to
  the name and plays it as a forced track.
- **CopyStats / CopyItems**: a party name without `::`, or an unknown party, resolves to the default `""` party, not to
  null ([evidence/t5-bug-checks.md](evidence/t5-bug-checks.md) 11). So they act on that party. Only after a script
  removed the `""` party does `CParty::FindHeroById(this = 0)` crash. `AddUnitToParty` / `RemoveUnitFromParty` silently
  do nothing when nothing resolves.

## 7. Corrections to earlier notes

| file | wrong statement | right one |
|---|---|---|
| gs-functions.md 3.4 InflictDamage, 5, 6; scripting.md; README.md open items | "same path as KillUnit ... all seven weights are 1.0, so up to 7 x n is removed" | the handler builds its own record (no `Hit_Init`): only the electrical weight [5] = 1.0, roll 100, damage n, armor factor 1, location 1, `TakeHit` called directly; at most n HP (n minus electrical armour); counts as a spell hit (always lands, death kind 7) [V, disassembly 0x4B8153] |
| gs-functions.md 1.3 (2) | "if the body does not finish (it slept) a persistent copy is appended to the running list" | `SSCScript::Run` returns 1 also when the body ran to its end; `RunProgram` puts a copy at the HEAD of the running list after every non-empty firing; a finished copy is dropped one tick later |
| gs-functions.md 3.1 `,` | "Separates arguments, statements and variable declarations (optional after a statement)" | not accepted between statements (error 3) or conditions (error 9) |
| gs-functions.md 1.1 (4) | "the text is kept in GSWorld+0x1EC with the line in +0x1F0 and the code in +0x1F4" | code +0x1F0, line +0x1F4 (fixed in place; listed in script-vm.md 10 since 2026-11-01) |
| gs-functions.md 3.9 RedeployParty | "z = -1297.0" | -1313.0 (0xC4A42000) |
| gs-functions.md 3.5 GetFutureX | "t in ticks (1/15 s)" | world ticks of 55 ms |
| gs-functions.md 3.9 GiveUnitSpell | "CUnit::AddInventoryItem ... 8 inventory slots (+0x460)" | `CUnit::AddSpellSlotItem`: the 8 spell slots |
| gs-functions.md 3.13 PlayMusic | "the client plays STREAM\name" (unconditionally) | `CMusicSystem::PlayForcedTrack`: name + `.mp3` as a forced track, zone mode only |
| gs-functions.md 3.4 / 3.9 helper names | SetAttackMode, QueueOrderKindB, Order_MoveTo2, RemoveSpellItemById, HasSpellById, Camera_SetTargetTimed, Lobby_NotifyMapUnloaded, GS_CreateEffectObject48, CreateNamedEffect | RequestStance, QueueOrderSit, Brain::OrderTurnTo, RemoveQuestItemById, HasQuestItemById, Camera_PlayCamFile, Lobby_QuestMapFinished, GSWorld::CreateSoundOnce, GSWorld::CreateSoundSource (functions.tsv renames since 2026-11-01) |
| gs-functions.md 5 | GetBSZValue, RotateTo, Cast listed as unresolved | resolved earlier (rows of section 3 and script-vm.md 10); they were struck through in section 5, now the settled facts are in the rows |
| gs-functions.md 3 SetSpellAggression 0x42 | "calls Player_GetHeroId on the argument" | the helper 0x4B2520 returns the script object's dword +0x170 (no hero id involved); renamed `ObjRef_GetField170`; still no effect [V, T7 g06] |
| gs-functions.md intro | "Nothing here was run in the game (the work was static)" | most of the work is static, but some rows were checked live: HideObject (2026-11-06), CastSpellPoint (2026-11-06), InflictDamage (2026-11-07) |
| gs-functions.md intro (2026-11-01 note) | this page was the only description of the VM | the VM / compiler side moved to [script-vm.md](script-vm.md) on 2026-11-01 (lexer quirks, error state +0x1EC / +0x1F0 / +0x1F4, group iteration order, the ten commands with no Run case, GetBSZValue); where the pages disagree, script-vm.md is right |
| gs-functions.md intro (2026-11-06 note) | | a deep read of `SSCScript::Run` / `EvalFloat` / `Tick` and the compiler on 2026-11-06 corrected InflictDamage, the `,` separator, the `For` body parameters and the CopyStats / CopyItems fallback (rows above and below) |
| gs-functions.md 3.9 CopyItems / CopyStats, 7 | "a name without :: or an unknown party name gives null and crashes" | both resolve to the default `""` party; the crash comes only after a script removed that party (verified 2026-11-06, [evidence/t5-bug-checks.md](evidence/t5-bug-checks.md) 11, a T5 bug check) |
| gs-functions.md 3.7 GetBSZValue, 5 | "the result is stored from the FPU stack although the callee returns a pointer in EAX" ("cell pointer / NaN"; "treat it as undefined", also in script-vm.md 10) | the callee returns the water surface height in ST(0); the function works [V, machine code 2026-11-06] |
| gs-functions.md 3.4 RotateTo, Cast | what `DispatchQueuedOrder` does with the displacement; which spell id 0 resolves to | `CMover::ResetAndTurnTo`, a turn in place; the first spell of the unit's spell list (settled 2026-11-03) |
| gs-functions.md 3.4 KillUnit, 5 | the hit record of KillUnit not settled | `Hit_Init` 0x522B40 read in the machine code (settled 2026-11-03); table in section 3.4 |
| gs-functions.md 3.9 GiveStrength / GiveDexterity / GiveIntelligence | helper named BoostMaxHP; the helpers unclear | `UnitStats_AddStrength / AddDexterity / AddIntelligence` (settled 2026-11-03) |
| gs-functions.md 3.11 SetWaterLevel, 5 | how the water table advances not settled | `WaterLevels::Tick` every game tick, replicated by message 0x73 (settled 2026-11-03) |
| gs-functions.md 3.12 CreateFXSource / CreateRandomizedFXSource, 5 | "what the respawn loop does to these records is not settled"; "the meaning of +0x254 in CSoundManager::PlaySound is not resolved" | the test is inverted (settled from the machine code 2026-11-03, confirmed by an outside reverse engineer the same day; fixed in um-engine 0.14.3); +0x254 is the loop flag (settled 2026-11-06) |
| gs-functions.md 3.13 CastSpellPoint | an unknown spell name does nothing | the game crashes [V live 2026-11-06] |
| gs-functions.md 3.2 Sleep, 5 | tick rate "1/15 s" (vendor) | one `GSWorld::Tick` per `CWorldServer::Update`, 55 ms slices (world-server.md 1, script-vm.md 1) |
| gs-functions.md 3.4 HideObject, 4.1 | | the map scans of section 4.1 and the HideObject code were read on 2026-11-03, HideObject was checked live on 2026-11-06 |
| gs-functions.md helper names | CUnitServer::QueueOrderTurnTo 0x5546B0, Script::NamedEventSource 0x592090, SendMsg12 0x66D730, atoi 0x6E80D8, an unnamed empty function 0x44C470 | the functions.tsv names `CUnitServer::QueueOrderDirectMove`, `CWorldServer::OnNamedEvent`, `CPlayerServer::SendMsg12_WorldByte`, `atol_stdcall_wrapper`, `Trace_Stub_A` |
