# Map Editor

The third main tab of `um-multitool`. It shows an `.mpr` terrain with the objects of one or more `.mob` files, lists and describes those objects, shows the mission scripts, and checks everything. The checks include the ones `um.dll` logs when the game opens a map (`MOB_VALIDATION`), so problems are found before the game meets them.

## Files tab

- **Quests**: the quests set in **Settings → Quests**, packed `.mq` files or unpacked quests (`<name>_mq/<name>/map.txt`). There are two kinds of source:
  - **quest folders**: different quests; a later folder's quest replaces the same quest.
  - **language packs** (e.g. `Universal-Mod/lang-packs/eng/maps`, `fra/maps`, `kor/maps`): folders holding the *same* quests in different languages. Their quests come before the folders above, and the list shows how many languages each quest has. Changes that do not depend on the language are written to every pack: the areas, `map.txt`, `quest.ini`/`quest.reg`. Click a quest to open it. It loads its terrain and its zone's base map (both from its `map.txt`'s `#res` line), plus its own `<name>.mob`, which becomes the active map. The files are found in the map folders or next to the quest. Opening a quest also picks its lighting file (`lights<region>.ini`, or `lightscave<region>.ini` under a `#sky cave`) and moves the camera to the first deploy area.
- The open quest's exits are listed with their titles (`## To Ruins`). Click one to go to it. For each exit the view draws its `#deploy` rectangle (green: where the party arrives) and its `#remove` rectangle (red: the area that leaves the map), from their `x1 y1 x2 y2` lines. **Exits** in the toolbar hides them.
- **Resizing the areas**: drag a handle in the view (corners and sides resize, the centre moves; whole units, Shift for tenths), or edit the numbers in the quest panel. **Saving**: **Ctrl+S**, the orange **Save quest** button that appears in the toolbar when something is unsaved, or **Save areas** in the quest panel. It writes the areas into `map.txt` of every copy of the quest (every language pack), changing only those lines. Packed quests are rewritten with every other file kept as it was. **Revert** reloads them from disk.

- **In the map folders**: the `.mpr` and `.mob` files of the map folders set in **Settings → Maps**, for example the game's `maps` folder, then a mod's on top. A mod's file hides the game file with the same name. Click a file to load it: an `.mpr` becomes the terrain, and a `.mob` is loaded on top of the maps already loaded. **Rescan** looks for new files.
- **Terrain** and **Maps**: what is loaded. You can hide a map, move it up or remove it, or open a file outside the map folders by its path (**File...**).
- Maps are loaded in order, each on top of the ones before it, the way the game loads a quest on top of its zone.
- One map is **active** (the radio button, or **Ctrl+T**, which also shows the list while held): only its objects are listed in the Objects tab and can be selected. The others stay visible.
- **U** unloads whichever file was loaded last, terrain or map. When a quest map (`zNqM.mob`) has its `.mq` beside it, the tab offers to load the zone's base map and terrain named in its `map.txt`.
- The loaded files are reopened on the next start.

## Difficulty rating

A quest or a .mob gets one score from 0 to 10000. It only looks at the enemies and the mission script, never at what the player buys or carries (potions, gear). The scale belongs to the mod: 0 is an empty map, and 10000 is 8 of the database's strongest unit standing together in one fight (a joke unit more than 5 times stronger than the next is skipped). A new database moves every score, so a rating is stored with the files it read and is shown as **changed** (score reset) when the quest's map.txt / .mq, its base map, its own map or the database change, or the formula version does. Rewards and texts are not part of it.

The score is the sum of five factors (the Rating tab shows each as points of its maximum):

| Factor | Max | What it counts |
| --- | --- | --- |
| Enemy Power | 5000 | the aggro groups' strength (on a log scale of their total and of the strongest one, so early and late quests stay apart): units that wake each other (each unit's call-for-help radius), power = square root of (effective HP x damage per second). Effective HP counts absorption, damage per second the hit chance (the unit's To Hit against the Human Hero's Parry, the game's own formula) and the attack rate. |
| Density | 1300 | how many units an aggro group holds on average (8 = the maximum). |

From the game.exe reverse (docs/game-exe): an aggro group joins only units whose sides are friends (the map's diplomacy table: `Brain::CallForHelp` calls friends only), and a unit's damage per second and staying power use the game's own hit roll (`ComputeHitChance`: the to-hit random spread, the weapon weights) against a hero of the unit's own level, both ways.
| Stealth | 1500 | how much of the walk (deploy area, the script's objectives in order, the exit) lies inside a unit's detection: its sight times the hero's visibility, or its life sense times the hero's life signature (game.exe's vision, unit-ai.md 4.1), a guard's radius, a patrol's path. |
| Duration | 1000 | the walk's length, only counted when it has real fights. |
| Ambushes | 1200 | units the script spawns (`AddUnitToServer`) and how strong they are. |

Every unit is counted with its prototype's row of the database's Monsters sheet. A unit with **Map Stats & Gear** on (`UNIT_NEED_IMPORT`) is played by the game with the stats and the armor / weapon lists stored in the map instead (game.exe's `MobUnitStats_ApplyTo` drops the prototype's items and applies the map's; empty stored stats count as off), so the rating counts it with those stored stats. Every enemy of the quest's own map and of the zone's base map counts (the quest runs on top of its zone); the quest's goals, groups and spawns are read from its own map's script. The walk goes through the `QObj*` objectives in order; then, for quests written with conditions and quest steps (a `Script` block that waits for a lever or a unit, `IsEqual( GetLeverState( GetObject( id ) ), 1 )`, and then sets the step with `GSSetVarMax( 0, "q.<quest>.<quest>.N", 2 )`), through the objects each block waits for, in step order (the steps count as the objectives); then through the other objects the quest's own script works with (`X = GetObjectByID("id")`: levers, NPCs, bosses, group members), nearest first: that is how quests written with quest variables (`GSSetVarMax`) are followed. The walk between two points follows the zone's walkability graph (the base map's navmesh, layer 3 of the human heroes: round cliffs and water; a straight line only when the map has no graph or no way through). Limits: a quest with no objective of either kind is rated by its own units only.

- **Files tab**: the quest list gains the quest's **Allod**, **Score** and **Range** columns, a **Show** filter (All, Not Rated, Changed, Out of Range) and an **Allod** filter. **Rate**: Open Quest, Not Rated, All (one background thread, Cancel any time; the first press loads the database's Monsters sheet). **Rescan Changed** appears when a rating was reset. Ratings are kept in `um-multitool-ratings.tsv` beside the tool's settings.
- **Allods**: read from the mod's config.ini or config.reg `[MPZone]` section (the name before `=` is the allod, in the file's order; a `;` leaves a zone out; a quest's zone is the first word after `#res` in its map.txt). The tool looks for that file beside the database, the map folders and the quest folders. A new allod in the file needs nothing else. The **Allods** list shows each allod's expected range, estimated from its own rated quests (median +- max(900, 1.2 x the median absolute deviation); fewer than 4 rated quests: estimated from the allods next to it). A quest outside its allod's range shows how far (**Range** column: +N above the range, -N below it, "in" within it; within 150 points counts as in range; it is how far the estimate deviates from the allod's usual scores, not a verdict on how the quest plays). Click an allod to open **Allod Range**: Auto or Locked with your own minimum and maximum (a locked range is kept by rescans), its median and how far each quest is from the range.
- **Rating tab**: the rating of the maps open in the editor, edits included: the score and tier, the allod's range bar, the five factors, the aggro groups (click one to go there), **Hero needed** and **Rate and Save** for the open quest.
- **Hero needed**: what the strongest fight asks of the hero: the damage per second that kills the group's total effective HP in 20 seconds, and the effective HP that takes the group's damage for that long; then the same as multiples of a typical quest of the allod (the median of its rated quests, at least 3). The allod's other quests stand for what its heroes face with that allod's levels and gear; the database's Human Hero row is the base character and would not. An estimate, like the score.
- **Range**: the score is an estimate, so the tool never calls a quest too easy or too hard; it says how far the score is above or below the allod's range (+N / -N, "in" within it).
- Layers → **Aggro Groups**: the rating's aggro groups on the ground of the 3D view (units that wake each other), greener the weaker and redder the stronger, each with its unit count and its share of the anchor group's power.
- **Settings → Allods**: the mod's config.ini or config.reg (or its folder) to read `[MPZone]` from; empty: looked for beside the database, the map folders and the quest folders.
- **Command line**: `um-multitool map --rate [quest folders] [--database f] [--allods config.ini] [--detail] [--units]` prints every quest with its allod and factors.

## View

- Objects stand on the terrain, following ei_maper's rules:
  - An object's `z` is its height above the ground. Units stand on their lowest point.
  - Lights, particles and sounds use absolute positions.
  - The rotation is the stored quaternion (w, x, y, z).
  - Figures are blended by the object's complection and show only the listed body parts.
- The **Layers** dropdown in the toolbar shows or hides the terrain, water, objects, units and markers, and **Selected unit's logic** shows the selected units' paths, points and radii outside logic mode too.
- **Wireframe** alone draws the edges only; with **Textured** on, the edges are drawn over the textured scene.
- With **Lighting** on, the sun casts shadows (Layers → **Shadows**): the terrain and the figures (leaves included) shadow the terrain. The sun follows the hour of the bar under the view the way game.exe moves it (`CWorldClient::UpdateDayLight`: azimuth hour / 12 x pi, 60 degrees up at noon, never below 30 degrees, so there are shadows at every hour, dim at night); a cave lighting file (`lightscave*.ini`) uses the game's fixed indoor direction and the hour-0 colours.
- Layers → **Walkability** shows the game's own tile map: 0.5 × 0.5 unit tiles built from the terrain and the objects exactly as the game builds them (see [aigraph.md](../../../docs/file-formats/aigraph.md)), for the **Navmesh layer** chosen below it (one per AI class). Red: blocked; orange: hard ground (water, slopes, obstacles). Building it takes a moment on big zones.
- Layers → **Game navmesh (AI_GRAPH)**: the graph stored in the zone's .mob (a node per 4 x 4 units, 8 layers, one per AI class: **Navmesh layer**), as lines to the neighbours a unit can step to (green cheap, red dear) and red squares where a node can go nowhere. **Navmesh differences** builds the navmesh from the terrain and the open maps' objects the way the game does ([aigraph.md](../../../docs/file-formats/aigraph.md)) and marks the nodes where the map's own differs: orange where only the map's graph walks, blue where only the rebuilt one does, yellow where both walk with other step costs (the counts are in its tooltip; **Rebuild** after edits). Anything shown means the map's navmesh is out of date. **Navmesh**, next to the toolbar's Save button, rebuilds it on save in the open maps that have one (the zone's main map), so EI_Plugin's GraphGen is no longer needed. **Tools → Rebuild navmesh** does it at once, without an edit first (then Save).
- Layers → **Script areas**: the areas the loaded maps' scripts declare (`AddRoundToArea`, `AddRectToArea`), magenta outlines on the ground, labelled with their number and the quest objectives that use them (`QObjArea`, with the objective's title from the quest's .mq).
- Layers → **Diplomacy**: tags over units showing their diplomacy group (`UNIT player`) and how another group sees them, for maps with large diplomacy tables.
  - **Tags**: *Off*, *Selected* (the selected units) or *All* (every unit of the shown maps, plus a ring of the tag's colour on the ground under each one). Saved in um-multitool.cfg.
  - **Relations of**: the group whose relations the tags show. By default it is the selected unit's group (group 0 while nothing is selected); it can be pinned to any of the 32 groups.
  - Each tag shows the group number, its name from the table (names left at the editors' default `Player-N` are not shown), and `→ friend / neutral / enemy`: what the chosen group thinks of that unit's group. Units of the chosen group itself say *same group*. The colours are the Diplomacy tab's.
  - **Show**: hide the friends, neutrals or enemies. **Both ways** (saved): when the unit's group thinks something else of the chosen group, the tag adds it after `←`.
  - The table is the active map's, else the first loaded map that has one (a quest map has none of its own). Without any table the tags show only the group numbers.
  - The bottom-right corner of the view names the chosen group and counts the units by relation. The tags follow table edits at once.
- Texts over the view (labels, tags) never cover each other: those of selected objects are placed first, then the nearest to the camera; a text that would cover another moves up or down a little (a thin line joins it to its point), and one with no free place near is left out (a tag's ring stays). They follow the camera in the same frame as the 3D scene.
- Script tab → **Areas**: the same areas, editable: change a circle's x, y, radius or a rectangle's corners and press Enter, or **Place here** then click the map to move the area's centre there; or **Alt + drag** an area in the view. The call in the script is rewritten (one undo step; saved with the map).
- A selected magic trap shows its activation areas (orange circles with a handle at the centre) and cast points (magenta, joined to the trap), like ei_maper. They are selected like logic points (click, Shift+click, rectangle), moved with **G** (X / Y, typed values) and removed with **Delete**; **Ctrl+click** on the ground adds a cast point, **Ctrl+Shift+click** an activation area. Their radius is edited in the details.
- An open quest's exit areas (`#remove`) sparkle with the game's floating stars (`zoneexit`), as in the game.
- Clicks pick what is under the mouse by the figures' actual triangles (not boxes around them), so a unit next to a tall pillar can be clicked.
- Coloured cubes (**Markers**) show objects without a figure:
  - yellow: lights
  - magenta: particles
  - cyan: sounds
  - red: objects whose figure is missing
- Mouse: the left button selects (click; Shift+click adds or removes; a drag draws a selection rectangle, Shift+drag adds to the selection). The wheel click orbits the camera (like ei_maper) around the point under the cursor (an object, else the ground) without re-aiming the view, the right button drags the ground, and the wheel zooms. The orbit and drag buttons can be changed in **Settings → Mouse** (the 3D Viewer uses them too).
- The camera moves freely: its height changes only with the up/down keys, not with the ground. The **speed** slider in the toolbar scales the movement keys (1x by default, saved).
- The **Tools** dropdown next to Layers holds Offset..., Randomize..., Minimap..., MOB parameters..., Undo history, Simulate patrols, Clear patrol paths and Save active MOB as.... The bar under the view holds the lighting (on/off, file, hour), the active map, the ground position under the mouse (x, y, z), what is loading, and the last action's result. The panel can sit on either side of the view (**Settings → Layout**), resized by dragging the bar between them.

### Keys

All keys can be rebound in **Settings → Map Editor**. Plain keys are stored as key positions, not letters: the defaults below are US-keyboard positions, which an AZERTY keyboard shows as Z Q S D for W A S D, and A for Q. Ctrl+letter shortcuts follow the letter instead (Ctrl+Z is Ctrl+Z on AZERTY too).

| Default | What |
| --- | --- |
| W A S D | forward, back, left, right, relative to the camera |
| E / Q | up / down |
| Left Shift (hold) | faster |
| Ctrl+Tab | logic mode on/off |
| Ctrl+T | next active map (the list stays up until Ctrl is released) |
| U | unload the last loaded file |
| Ctrl+R | reset the camera (Frame all) |
| Ctrl+L | lighting on/off |
| Ctrl+S | save every unsaved change: edited maps, the quest's areas, the Quest tab's text (works while typing there) |
| Ctrl+Z / Ctrl+Y | undo / redo: moves, scales, diplomacy changes, the quest's areas (text fields have their own) |
| G | move the selection (Blender's G): it follows the mouse over the ground |
| R | rotate the selection around its centre (default: about Z, the vertical); 1 degree steps, Ctrl for any angle |
| T | scale the selection's complection (like ei_maper's scale tool) |
| X / Y / Z (while moving or scaling) | only that axis; Shift+axis: all but that axis; the same key again: free. The axis shows as a red / green / blue line |
| digits . - , (while moving, rotating or scaling) | an exact value instead of the mouse: `5` goes to each axis in use, `1,-2` gives each its own (X, Y, Z order); degrees when rotating; Backspace erases |
| click / Enter, right-click / Esc (while moving or scaling) | apply / cancel |
| Delete | delete the selection |
| Ctrl+C / Ctrl+V | copy the selection / paste it at the mouse (new free IDs; a unit's patrol points move with it) |
| Ctrl+D | duplicate the selection in place, then move it (G) |
| Ctrl+P | clear the patrol paths of the selected units |
| Ctrl+F | find objects |
| Ctrl+A | select everything in the active map (only units in logic mode); by the letter A on any layout, not the key position |

### Logic mode

**Ctrl+Tab**, or the **Logic** box. It shows the units' behaviours the way ei_maper's logic mode does (`CLogic` in its `objects/unit.cpp`). Only units can be selected in this mode. Each used behaviour of a unit (`UNIT_LOGIC`) is drawn on the ground:

- patrol: the path through its points (small yellow flags on a round base, numbered; closed when cyclic), and each point's look points (blue eyes of Horus facing the camera) with their wait
- guard: the guard radius (orange)
- sentry: the place (green)
- the radius within which the unit calls for help (purple)

Labels show the behaviour and the wait (`UNIT_LOGIC_WAIT`, 15 = 1 second). With a unit selected, its patrol flags, look eyes and guard place are points of their own: a click selects one (Shift+click adds or removes, a rectangle over them takes those inside), and the selected ones go white (flags, guard place) or yellow-rimmed (eyes). **G** moves the selected points like objects (X / Y / Z, typed values; they keep to the ground), **Delete** removes them (a patrol point takes its look points with it; a guard place stays). The left button only selects: nothing is dragged with it. **Ctrl+P** (or Tools → Clear patrol paths) removes every patrol point of the selected units, like ei_maper's "Reset logic paths". **Ctrl+click** on the ground adds a patrol point. Clicking the unit or empty ground goes back to selecting units. Each of these is one undo step. By default only the selected unit's logic shows. **Layers → "Logic: selected only"** off shows every unit of the active map.

### Lighting

**Ctrl+L**, or the **Lighting** box. It lights the map with one of the lighting files set in **Settings → Lighting**: the game's `config/lights*.ini`, which hold sun, ambient and sky colours for each hour. The colours are taken at the map's time of day (`WORLD_SET`'s time, in hours), blended between hours. As in game.exe, the ambient colour is a floor under the sun's light, not added to it (`max(ambient, sun x N.L)`), and an empty ambient entry is 0.8 x the sun; in a shadow only the ambient is left. The bar under the view picks the file and can move the hour (right-click the slider to go back to the map's time).

## Objects tab

The active map's objects in a tree, like ei_maper's list. The tree goes by kind (world objects, units, levers, torches, traps, lights, particles, sounds), then by prototype or template, with counts. The filter matches names, IDs, prototypes, figures and textures. Selecting in the view opens the tree at the object. The details show everything the map stores about it, including each unit's behaviours and the checks' findings.

Units, and other figures with animations, stand in their idle pose (the first idle clip) instead of the T-pose, and play it at the game's 15 frames a second; a unit moving in the patrol simulation plays its walk clip. **Layers → Units: idle pose / animated** turns this off. Units of the same look share their model, so they move in step. Animated units stand on the ground: the clips' height is scaled to each unit's build (its complection). `um-multitool gui --map <files> --focus <object id>` opens the editor looking at one object, selected.

Units whose texture is the game's `default0` placeholder are dressed the way the game does it, from the database set in **Settings** (`units.udb` and `items.idb` of `databaselmp.res`): the prototype's monster record gives the race's skin (orcs, humans...), the hair and the equipment. The armor and weapon lists stored in the map unit are not used: the game gives a unit its prototype's equipment (a map can keep an older unit's lists under a newer prototype's name, and the game still shows the prototype's). Helms, plates and leggings show their own meshes, shirts, pants, boots and gloves are laid over the skin as textures, weapons are held, all with their `redress.res` textures. The details say what it was dressed as ("Shown"). A unit whose prototype is not in the database keeps the stripes.

**Typing names.** The figure, texture, prototype and parent template fields, and the entries of a unit's item lists, suggest names while you type: those starting with the text first, then those containing it. Up / Down pick one, Tab (or Enter on a picked one) or a click takes it, Escape closes the list. In the item lists, the part after the dot completes from the materials (`axe.` → `axe.bronze`...). The **▼** beside a texture field opens every texture in a searchable list; hovering one previews it.

## Editing maps

Maps are edited in place: moving (G) changes the objects' positions and scaling (T) their complection. These are fixed-size fields, so only their bytes change and the rest of the `.mob` stays exactly as it was. **Offset...** (Tools) moves the selection along one axis by an exact typed value (positive or negative). **Randomize...** (Tools; ei_maper's "Randomize parameter") gives each selected object its own random value between a min and a max for one parameter: position X / Y / Z, rotation about X / Y / Z (degrees), complection X / Y / Z, or all three complections together (uniform size variation). "Set" replaces the value, "Add" adds to it (rotations then turn about the world axis, like R). One undo step per click. Moving snaps to tenths (hold Ctrl for free values); a figure's height stays relative to the ground. An edited map shows `*` in the Files tab and the toolbar shows **Save**; unloading it (**X**, **Unload**, U) asks first: **Save and unload**, **Discard changes and unload** (its changes and their undo steps go), or **Cancel**; replacing it is refused until it is saved (Ctrl+S) or undone. Undo keeps the last 300 steps. **Tools → Save active MOB as...** writes the active map to another file, which the map then is (its unsaved state and undo steps follow it).

Besides the common fields, the details edit what each kind stores (as ei_maper shows them): for figures the parent ID, "used in script" and shadow; levers' state, number of states, cycled, door, recalculate graph, and how they open (disabled, enabled, sleight of hand, key) with the key ID and sleight; traps' diplomacy group, cast interval, cast once, activation areas (x, y, radius) and cast points; torches' strength, point link and sound; lights' shadow; particles' type; sounds' second range, min and max distance, ambient, music and their files.

**Creating and deleting.** The Objects tab's **New... / Duplicate / Copy / Paste / Delete** do what the keys do. **New...** makes an object from a pattern, like ei_maper: a copy of the selected object (else the map's first world object) with the figure, texture and name picked in its window, put at the mouse or the view's centre. New objects take IDs from the map's first ID range that no loaded map uses. The copies stay in the clipboard across maps, and the clipboard is also a file in the temporary folder, so another running um-multitool can paste them.

**Details.** Every field in the details can be edited, and with **Apply edits to all selected** on, a field goes to every selected object that has it (the ID and item lists never do). For units:

- **Map Stats & Gear** (`UNIT_NEED_IMPORT`): on, the game drops the prototype's equipment and uses the unit's own Stats, armors, weapons and spells stored in the map (stats left empty count as off); off, the prototype's stats and equipment from the database (only the map's quick and quest items are added). The 3D view dresses the unit the same way.
- **Stats**: the 48 values of `UNIT_STATS` (ei_maper's `SUnitStat`): health and mana, speeds, vision, combat, armour, senses, skills. With several units selected, each keeps its other stats.
- **Body parts** (`OBJ_BODYPARTS`): the figure's parts as boxes; none ticked shows the whole figure.
- **Logic**: each `UNIT_LOGIC` record (a unit has several; the ones in use apply): in use, behaviour, guard radius and place, cyclic, help radius, wait, alarm condition and count, aggression, always active, and the patrol points with their look points (position, wait, turn speed). Rewriting a record changes only that record: unedited maps come out byte-identical.

**Find** (Ctrl+F) searches the active map by name: `*` matches any run of characters and `?` any one; without them the text just has to appear in the name. It can be case-sensitive, can also match the figure, prototype and template, and can be limited to a kind and an ID range. **Select all matching** replaces the selection; **Add to selection** adds to it.

## IDs tab: the map's kind

**Tools → MOB parameters...** (ei_maper's MOB parameters) shows the active map's kind and its `WORLD_SET`: wind direction and strength, time of day, ambient and sun light, each editable (one undo step each); a map without a `WORLD_SET` can be given one. It links to the ID ranges, the diplomacy and the script.

### Patrol simulation

**Tools → Simulate patrols** makes the units with a patrol path walk it: at their walking speed (from their stats, 15 ticks a second), on the cheapest route on the game's tile map (the Walkability layer, with the game's step costs), turning to each look point and waiting its time, then on to the next point (back to the first when the path is cyclic, else back along it). A small window pauses, speeds up (0.25x to 8x) or stops it. Hovering the menu entry lists the limits: the routes are this editor's, not the game's; units do not avoid one another, fight or react; they glide without animation. Nothing is written to the map, and editing waits until the simulation stops.

**Tools → Undo history** opens a window listing every step undo can take back (oldest first) and those redo can do again (grey); a click goes back or forward to just after that step.

**Quest MOB** switches the map between a zone's own map (`SC_OBJECT_DB_FILE`, with `WORLD_SET`) and a quest's map loaded over a zone (`PR_OBJECT_DB_FILE`), like ei_maper's "is Quest Mob?". The tab says whether the map has a `WORLD_SET`.

## Terrain editing (Tile paint, Sculpt, Water paint)

The **mode** selector in the toolbar works like Blender's: **Object mode** selects and edits objects, **Tile paint**, **Sculpt** and **Water paint** edit the loaded `.mpr`. The mode's settings sit next to the selector; **T** opens the tool shelf in the view with the mode's tools (the Terrain tab holds the same), **N** hides the sidebar; the status line at the bottom lists the mode's mouse and keys.

- **Tile paint by ground** (vanilla terrains): tick *By material*, pick a ground (grass, sand, rock... each a thumbnail) and paint: the cells under the brush take plain tiles of that ground and the cells around them get the tiles their corners then need: the transition tiles the textures hold for two grounds (corner, half, inner corner, turned as needed) and, where three grounds meet, the junction tiles the artists made for them. Where the textures have no tile for a cell's corners, two fallbacks apply, each an option of the shelf: *Bridge with a middle ground* lays a band one vertex wide of a ground that blends with both all round the brush where it meets a ground it cannot be laid against (zone 7's artists ring grass on watered rock with light stone the same way), and *Fix corners the textures lack* gives one unpainted corner of such a cell whichever ground lets the four cells around it have a tile (three grounds meeting, a concave notch the pair has no inner corner for: the artists filled those spots the same way, with a fourth ground at zone 7's notches). Only vertices next to the brush are ever moved; what is still unsolvable is left as it is and the shelf says so. *Variation* picks other tiles where several fit; Alt+click picks the ground under the mouse. What every vanilla tile is made of comes from [EI-HD-tiles](https://github.com/aspadm/EI-HD-tiles) by aspadm (non-commercial): the two-ground corner patterns were measured on the vanilla textures, the three-ground ones read off EI-HD-tiles' masks (`mapedit/tile_materials_generated.hpp`, from `_cpr/claude-re/tiles/gen_corners.py`). A custom terrain with its own textures has no such data (the panel says *No ground data*): paint by tile, or describe its tiles in a `<terrain>-materials.tsv` table (`materials/README.md`).
- **Tile paint by tile**: a left drag paints the brush's tile; the terrain's textures are shown as their 8 x 8 tiles (click one), and **Space** over the view shows them all at the mouse (a click takes one and closes them, so the mouse never leaves the map). **R**, comma / period or **Ctrl + wheel** turn the brush's tile, **Shift + R** or **Shift + wheel** turn the tile already laid under the mouse (in Tile paint and Water paint, by ground too; one undo step per turn); Space, keys 1-8, R, comma and period in the Grounds tab switch to the Tiles tab; keys 1-8 are quick tiles: each tile picked fills the next empty slot by itself (right-click a slot to keep the brush's tile there); Alt+click picks the tile under the mouse. **Blend two tiles** makes a transition tile of your own (A fading into B through an edge, corner or inner-corner mask) into a free tile of the textures, written as a loose `.mmp` in an output folder (never into an archive).
- **Sculpt**: raise, lower, smooth or flatten the ground under a round brush (radius with F, strength with Shift+F), one undo step per stroke; rebuild the navmesh after (Tools).
- **Water paint**: the water tile and liquid material ("no water" removes the water from the tile).
- The brush's tile type (grass, ground, stone, sand, road, water...), the materials (terrain or water, colour and opacity, self-illumination, wave, warp speed; add or remove) and the animated tiles are in the Terrain tab, each change one undo step.
- **Save terrain** (or Ctrl+S with the maps) writes the edited sectors and the header back into the `.mpr`, every other file inside it kept as it was; **Save terrain as...** writes it to another file.
- **Tools → New terrain...**: a new `.mpr` of 1 to 64 sectors each way, flat at a chosen height or with its heights from a picture (black = 0, white = the height), with the open terrain's textures and materials (or copies under its own name).
- Both dialogs show a small 3D preview (an isometric relief seen from the south-west) of the terrain they will make; the crop rectangle is also outlined in yellow on the terrain in the view, where it is dragged: its corners and edge handles resize it, its inside moves it, by whole sectors.
- **Tools → Crop terrain...**: a rectangle of the open terrain's sectors as a new `.mpr`, and each open map as `<map>-crop.mob` beside it with only the objects inside the rectangle, moved (their patrol and look points too) so the rectangle's corner is the origin: a lobby or base zone from a big zone. Rebuild the navmesh after.

`um-multitool gui --map <file.mpr> --mode paint|ground|sculpt|water` opens the editor in that mode.

## Diplomacy tab

The active map's diplomacy table (`DIPLOMATION`), like ei_maper's: 32 player groups, each cell the attitude of the row's group towards the column's, 0 friend (green), 1 neutral (yellow), 2 enemy (red). Click a cell for the next value, right-click for the previous one. **Both ways** (on by default) sets the opposite cell too. A group's cell with itself is not editable. Hovering a cell shows the groups' names. Changes are undoable and saved with Ctrl+S.

## Quest tab

The files of the open quest as text: `map.txt`, `quest.ini`, briefings, the quest text. A packed quest holds `quest.reg`, the game's binary registry, instead of `quest.ini`; it is shown as INI text and saved back as `.reg` (the conversion reproduces every `quest.reg` of the game and the mod byte for byte). With language packs, a picker chooses whose copy to show. **Save to every language** writes the file to all packs; it is on by default for `map.txt` and `quest.ini`/`.reg`, and off for briefings and texts. Texts keep their encoding (UTF-8, CP1251 or CP949, detected and changeable), and their line endings.

A briefing (`briefing <topic>`) gets two tabs under its text, read the way game.exe's dialog screen reads it (`DialogScreen::ParseDialogScript`, docs/game-exe/ui-screens.md 3): **Preview**, the phrases as the game shows them (golden speaker, beige text, grey with `#nolips`), with each phrase's camera shot and voice file number; **Findings**: no `#show` naming a unit of the map folders besides the hero (the game then does not open the briefing at all), a `#show` name that is neither a unit nor an NPC portrait with an index, `#camera` shots outside 1-12 or with a partial set of numbers, a `#phrase` speaker never shown, a phrase without text, `#show`'s third word (never read), unknown directives.

## Minimap

**Tools → Minimap...** exports the loaded terrain seen from straight above, like the game's `<zone>map` textures that ZoneView makes:

- a square image (256 to 2048 px), the map in its top-left corner with its longer side filling the image and y = 0 at the top, as in the game's
- rendered at 4x the size and averaged down, so textures and leaves come out smooth like ZoneView's; named after the `.mpr` file (`zone6x.mpr` -> `zone6xmap`)
- the rest of the square white
- relief lit from the top-left; objects optional, units off by default

It can be saved as `.mmp` (16-bit RGBA5551, the format of the game's own quest maps), `.dds` (uncompressed 32-bit A8R8G8B8, for texture tools or `um-multitool ddsmmp`) and `.png`, any of them.

## Checks tab

These checks work like `um.dll`'s. The script checker is the same file, `resources/universal-mod/um-dll/mob_script_check.hpp`, compiled into both programs.

- Damaged files: node lengths past the end of the file, and corrupted object entries.
- Units' weapon, armor, spell, quick item and quest item lists: truncated lists, bad entry lengths, blank entries, and names the items database does not know.
- The mission script: syntax, argument counts and types, undeclared variables, unknown commands, and item or spell names the database does not know.
- Object IDs and names used by the script, checked against the loaded maps, the quest's base map and the maps the script loads with `AddMob`.
- Object IDs that a map shares with a map loaded before it.

Checks added here:

- The same object ID used twice within one map.
- Figures and textures missing from the figure and texture sources.
- Magic trap spells the database does not know.
- Unit prototypes the database does not know, for units that import their stats (`UNIT_NEED_IMPORT`). Most units carry their own stats, and thousands of units in the shipped maps name prototypes that no database has.
- Objects outside the terrain.

Names are checked against the database set in Settings plus `database.res`, `databaselmp.res` and `databaseadb.res` in the same folder, like `um.dll`.

A finding about a command's arguments gives the arguments it takes, and when the call fits the other game's form of the command (the original's, or EI ATD's) it says so: *CastSpellUnit() takes 5 arguments but 4 were given: CastSpellUnit(string, number, number, object, object); it fits the original game's CastSpellUnit(string, number, number, object), which EI ATD changed*.

**Engine Script Checks** (Settings → General → Checks, on by default) adds what game.exe's own script engine does (docs/game-exe): commands it has no case for and so ignores (ShowBitmap, PlayFX, SetCameraPosition...), a name the script declares that begins with a word of the engine's lexer table (`SleepCount` is read as `Sleep` + `Count`), a script text that ends right after `Script` / `DeclareScript` (the compiler crashes loading the map), `QStart` without `QFinish` in the same script, `IsInSquare` / `AddRectToArea` with literal corners in the wrong order, `CreateParticleSource` with a name outside the game's 64 effects, a script's parameter used inside a `For` body, `CopyStats` / `CopyItems` with a hero name without `party::`. The DB editor's checks add game.exe bug 22: a weapon or armour with material type `none` crashes the game when a shop generates it.

**Mark Ignored Fields** (same place, on by default) greys the fields game.exe never reads, the reason in their tooltip: a unit logic's Wait, the objects' Comments, and a unit's armors, weapons and spells while Map Stats & Gear is off.

**Settings → General → Checks** turns off what a game with its own commands or database would get wrong: **Script checks** (the script's findings and the objects it names) and **Database checks** (every name checked against the database here, and the DB editor's own checks). **EI ATD script commands** (off by default) is for maps made for EI ATD: its commands, with SpellAddon's, replace the original game's in the checks, the highlighting and the script editor's completion, which then shows the ATD modder's argument names and descriptions (from the modder's `scripts.htm`: `mapedit/atd_script_functions.hpp`). ATD gives some original commands other arguments or another meaning (CastSpellUnit / CastSpellPoint take the caster last, KillUnit sets the weather), so maps for the original game get errors with it on. Another game whose commands differ can instead keep the checks and list its commands in `script_commands.txt` beside um-multitool: one `Name return parameters` line each (`CastSpellUnit v sffoo`), which adds a command or replaces the built-in one. The file is written on the first start with the whole built-in list commented out, to copy and change; the checks, the highlighting and the script editor's completion all use it after a restart.

Click a finding to go to it: the object, or the script line. The same checks run from the command line:

    um-multitool map --check zone17-lmp.mob z17q1.mob [--mpr zone17.mpr]

The exit code is 1 when errors are found. The navmesh can be built the same way, compared per layer with the first map's own, and written with `--write`:

    um-multitool map --navmesh zone17-lmp.mob z17q1.mob --mpr zone17.mpr [--write out.mob]

A whole folder at once: every map that has a navmesh, with the terrain of its name (`zone3xobr-lmp.mob` → `zone3xobr.mpr`, beside it, in the Settings' map folders or in `--terrains` folders). It lists the out-of-date ones; `--write-all` rebuilds them. Maps whose terrain has another name are reported: rebuild those with `--navmesh`.

    um-multitool map --navmesh-all Universal-Mod/maps --terrains "Evil Islands/maps" [--write-all]

## Script tab

The script of each loaded map, highlighted:

- keywords and types
- known commands (`um.dll`'s command table)
- the file's own scripts and global variables
- strings, numbers and comments

Lines with findings are tinted in the finding's colour. The line numbers are the ones the checks report and that `um-multitool mobdump` writes to the `.eis` file.

**Nodes** shows the script as a node tree, like Blender's node editor, and edits it (see below). Each script is a frame holding its entry node (its parameters) and saying which scripts call it. The frames stand in columns read left to right, like a node tree: first WorldScript (the game runs it when the map loads, and it starts the others), the scripts the game starts itself (`#OnBriefingComplete`, `#Dialog...`, objects' scripts) and the ones nothing calls, then the scripts these call, and so on. Every call to a script (an orange node) is wired to the called script's entry node, so a script that nothing calls has nothing wired in and says *called by no script* (hovering a node brightens its calls). In a frame, the statements flow down a line, `if` and `for each` nodes send their `then` / `else` / `body` branches to the chains on their right, and a command's arguments come in from the left through wires from the commands that compute them, coloured by type (number grey, string blue, object orange, group green). A number, a string or a variable is written in its socket. Nodes on lines with findings have the finding's colour as their border. Drag with any mouse button to move the view, the wheel zooms where the mouse is, **Home** or **Frame all** shows the graph's whole width, **go to...** brings a script's frame into view. Hovering a node gives the command's arguments and description and its line's findings; clicking a script call goes to that script; double-clicking opens the text editor on that line.

**Edit Nodes** (the checkbox in the Nodes toolbar) makes the nodes editable without writing any script text: **click** selects a node (Shift adds, drag on empty space draws a box, **A** selects all, **Esc** clears); **Shift + A** opens the add menu (search; `if`, set variable, comment, every command by first letter, the **Functions** (the ones with a value: a picked function follows the mouse and a click on a value row of a node puts it there), and the scripts of this map; a new command comes with defaults of its argument types and goes after the selected node, into the selected branch, or at the end of the script frame you clicked); **X** or Delete deletes; **M** mutes a node (it becomes a `// ...` comment, shown grey as *Muted*) and unmutes it; **Shift + D** duplicates; **drag a node onto another** to move it (before, after, or into a then / else / body branch); **double-click a value** to type a number, a string or a name; **right click** gives the same actions plus **Connect Function...** (a function into an argument) and **Disconnect**; **drag from a function's output dot** onto a value row of another node to move the call there (its old place gets a plain value), or **pick a wire up at a row's input dot** and let go on the empty canvas to disconnect it; **G** moves the selected nodes freely (a click places them, Esc or a right click puts them back) and **Alt + G** returns them to their laid-out place: only the picture changes, the places are kept per map file in `um-multitool-nodes.tsv` beside the settings. The map's **Ctrl+Z** undoes every node edit. The middle button (or Alt + left) pans in edit mode. Each change rewrites the script in the editor's layout (comments between statements are kept; every real map script is written back to the same tree and the same checker findings) and is one undo step, saved with Ctrl+S. The Text view shows the result. Scripts the reader cannot parse stay view only. Zoomed out, the node and frame titles keep a readable size (the rows' text goes first). Clicking a finding in the Checks tab centres its node. **Open in a window** gives it a window of its own.

**Edit** turns the view into a text editor (highlighted the same way, on a dark background); **Apply** (or Ctrl+S, which also saves) puts the text in the map as one undoable change, and **Cancel** drops it. The script is written back the way the map stores it (encrypted with the file's own key), so an unchanged script gives the same bytes. While typing:

- a list of completions follows the cursor after two letters: the script commands with their arguments and result (`IsAlive(object) -> float`), the language's words, and the names already written in the text (globals, scripts, variables)
- **Tab** or **Enter** takes the picked one (a command gets its `(`), **Up / Down** pick, **Esc** hides the list; without a list, Tab indents
- above the text, the command whose parentheses the cursor is in shows its arguments
- Esc never throws the typing away (the text box's own "revert" is off)

**Open in a window** moves the script (viewer and editor) into a window of its own beside the program's, placed and resized by the desktop (it has its own Ctrl+S); **Back to the tab**, or closing it, brings it back. **Open in external editor** writes the script (UTF-8) to a `.eis` file in the temporary folder and opens it with the system's editor for that type. Every save there comes back into the map as an undoable change (the tab shows the watched file; click it to copy the path).

## Files

| File | What |
| --- | --- |
| `mob_file.hpp` | `.mob` reader: objects, script, ID ranges, structural problems |
| `mpr_file.hpp` | `.mpr` reader (after ei_maper): header, materials, sectors, tiles, heights |
| `checks.hpp` | the map checks |
| `lighting.hpp` | `lights*.ini` reader |
| `quest_file.hpp` | quests (`.mq` / unpacked): `map.txt`, exits and areas, reading and writing their files, language packs |
| `text_codec.hpp` | UTF-8 / CP1251 / CP949 for the Quest tab |
| `map_scene.hpp` | the GL view: terrain display lists per texture, figures, markers, picking |
| `map_internal.hpp` | the editor's shared state (`App`) and the functions its files define for each other |
| `map_app.cpp` | entry points: the tab, the GL view, `um-multitool map` |
| `map_files.cpp` | Files tab: opening, saving, unloading, quests, the undo history, the checks |
| `map_sidebar.cpp` | the sidebar's Objects tab and the editing of an object's parameters |
| `map_script.cpp` | Script tab: the editor, completion, the script as nodes |
| `map_quest.cpp` | Quest tab, the navmesh job, saving changes, the unload dialog |
| `map_objects.cpp` | find, delete / copy / paste / duplicate / new, randomize, Diplomacy, IDs |
| `map_terrain.cpp` | terrain editing (tile brush, paint by ground, sculpt, water), lighting, the sidebar's tabs |
| `map_simulation.cpp` | the patrol simulation, the toolbar and the bottom bar |
| `map_transform.cpp` | the view's input: move / scale, logic points, overlays, the tool shelf |
| `map_minimap.cpp` | minimap export, new terrain from a picture, crop, merge |
