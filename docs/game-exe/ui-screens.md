# The game screens and the generic controls in game.exe (0x602000-0x65F000)

This page describes the game screens of game.exe and the generic controls they use. It covers:

- the dialog ("talk") screen with its briefings (section 3);
- the camp: trade, repair, equipment, skills and the spell and item constructors (section 4);
- the multiplayer party screen, lobby and item exchange (section 5);
- the main menu, the in-game menu, the message boxes, the credits and the intro (section 6);
- save / load (section 7), the world map (section 8), the quest log (section 9), the options (section 10) and the tutorial
  (section 11);
- the battle HUD with its strips and the minimap (section 12);
- the scroll bars, text list, list box, edit, tooltip and rich-edit controls (section 13).

It was written from the typed Ghidra decompiles of the Russian `EIStarter OBT-1/Engine/game.exe`, range 0x602000-0x65F000. Data
tables were read out of the exe file (`.data` at VA 0x783000 = file offset 0x383000).

The screen manager (`CInterface`), the widget base (`CUIWindow`, `UIQuadMesh`, `CUIBlitSurface`, `UIButtonAnim`), the item info
panels, the console, the cursor and the cameras are on the framework page [ui-framework.md](ui-framework.md) (0x5E2000-0x602000).
This page uses the names of those functions as `functions.tsv` gives them. The function rows of this page are in `functions.tsv`,
the structure fields in `structs.tsv`.

Tags: **[V]**, **[V live]**, **[I]** and **[?]** as in [STYLE.md](STYLE.md#confidence-tags). Addresses are virtual addresses (VAs)
in game.exe. Offsets are in bytes from the start of the object. The "sub-object" is the `IUIEvents` object embedded at `+0x94` of
every window. Its handlers see `this - 0x94`.

## How to re-implement it (short version)

1. **Every screen is a `CUIWindow`** (0x164 bytes of base). It has two vtables [V]:
   - the window vtable: slot 20 Draw, 22 UpdateElements, 24 Update, 25 Build (called by `CInterface::PushScreen`), 26 OnClose,
     27 OnCommand (gets the result code of a closed child), 41 GetTutorialKey. The screens add slots 28..54.
   - the event vtable at `+0x94`: 1 Deactivate, 2 LButtonDown, 3 LButtonUp, 4 MouseMove, 5 RButtonDown, 6 RButtonUp,
     7 LButtonDblClk, 9 KeyDown(vk, char, scancode), 10 Char, 11 KeyUp, 12 Wheel.

   This was checked on every class of this page. The convention of the framework page holds without exception [V].
2. **Widgets are arrays on the window:**
   - `+0xF8`: surface figures (textures).
   - `+0x108`: quads (`UIQuadMesh::InitRect / InitFrame16 / InitQuadUV`, all in 800x600 units). On a quad, `+0x220` = visible,
     `+0xCC` = alpha, `+0xD4` = colour, `+0x224..+0x22C` = scale.
   - `+0x118`: GDI blit surfaces (`GetDC / FillBackground / DrawText / ReleaseDC`).
   - `+0x128`: buttons (`UIHitRegion::SetRect`, the tooltip is a text index).
   - `+0x138`: animated figure holders.
   - `+0x148`: owned child controls.

   A handler finds the clicked button with `CUIWindow::ButtonAtPoint` and switches on its index. So the button index tables of
   this page are the UI "API" for a bot.
3. **Modal boxes are pushed windows** (`CMessageBox`, 0x180 bytes). A box closes with `resultBase | 1` (OK) or `resultBase | 2`
   (Cancel). The parent receives that code in slot 27. Every "yes" flow on this page is such a code (0x10001, 0x20001 ...).
4. **How the screens act on the game:**
   - The HUD sends orders as `CPlayerClient::SendMsgNN_*` calls ([world-client-players.md](world-client-players.md)).
   - The camp edits the `CParty` / `HeroRecord` directly. It sends nothing until the player leaves (`Game_SendEnterWorld`).
   - The dialog talks to the server with `Order_MoveTo`, `SendMsg19` (talk markers) and `SendMsg0F_Move` (camera cuts).
   - A save is `Game_SaveToSlot_Wrap(folder)` plus two small files.
5. **Text comes from `CTextManager`** (`GetString(key)`, `OpenText("quest <id>")`, `SeekSection("#screen")`, `ReadLineValue`,
   `ReadUntilHash`). Positions come from `map.txt`. The options are the globals listed in section 10.

> Slot names: this page says 24 Update, 25 Build, 27 OnCommand and 9 KeyDown(vk, char, scancode). The authoritative names are those
> of ui-framework.md 5.2: 18 Build hook, 24 Tick, 25 OnOpen, 27 OnChildClosed(code), 9 OnKeyDown(vk, repeat, flags). The slot
> numbers agree. Only the names differ.

## 1. Conventions

| Thing | Value |
|---|---|
| screen coordinates | 800x600 virtual units everywhere. `UiScale::ScalePoint / UnscalePoint` convert them to pixels [V] |
| colours in DrawText | COLORREF, BGR order: 0xA7D7E4 = the beige body text, 0x31B3FF = the golden title / highlight, 0x82F5FF = tutorial yellow, 0xFF = red [V] |
| fonts | 0 small, 1 normal (the default of every control), 2 large (the holders at `CInterface +0x70`) [V] |
| click sounds | `UI_PlayClickSound("buttons\\<group>\\<name>.wav")`: messbox\ok / cancel, save\select / delete, camp\put_on / put_off / buy / slot / mode / scroll / move / change / hero / perk, objectives\select / enter, tutorial\ok / next, globalmap\transit / move / zone / wind, battle\click / on_off / weapon / nomagic / sling / clock, menu\ok / stone / shift [V] |
| closing a screen | `CInterface::RequestPopScreen(code)` (0x5F74E0). Code 0 = a plain pop. Any other code goes to slot 27 of the parent [V] |
| tutorial key | Slot 41 (GetTutorialKey) returns the key (camp_*, global_map, quest_mission, options ...). Every Build ends with `CInterface::ShowTutorialForTopScreen` 0x5F86F0. It pushes the CTutorialScreen for that key when the page was not shown yet (tutorial map at `CInterface +0x98`) [V] |
| command ids | 0x10001 / 0x20001 / 0x30001 ... = message box bases 0x10000.. + 1 (OK). 0x100001 = the save / load window was cancelled, 0x100002 = it saved, 0x110001 = the options were closed, 0x1000001 = lobby back [V] |
| tooltip ids | `UIButton::SetTooltipById` 0x5FC730 formats the id as the text key `tip %d` (decimal). It reads the text with `CTextManager::OpenText` + `ReadUntilHash` and stores a new `CTooltipControl` in button +0x30 (id 0 = empty tooltip). So 0x4E84.. = `tip 20100`.., 0x7594.. = `tip 30100`.., 0x9CA4.. = `tip 40100`.., 0xEAC4.. = `tip 60100`.., 0x111D4.. = `tip 70100`.., 0x138E4.. = `tip 80100`... [V] |

## 2. Screens, ids, sizes

`CInterface::CreateScreenById` 0x5F5BA0 builds these screens. The game-mode message (`CPlayerClient::OnMsg07_GameMode`) calls
it [V]:

| id | class | vtable / sub | size | notes |
|---|---|---|---|---|
| 1 | CBattleHud | 0x740764 / 0x740730 | 0x230 | the zone HUD (section 12) |
| 2 | CMainMenu | 0x740688 / 0x740654 | 0x17C | section 6 |
| 3 | DialogScreen | 0x7405AC / 0x740578 | 0x2A4 | zone "talk" mode (section 3) |
| 4 | CWorldMapScreen | 0x740B3C / 0x740B08 | 0x294 | section 8 |
| 5 | CCampScreen | 0x74091C / 0x7408E8 | 0x260 | section 4 |
| 7 | CFreeCameraScreen | 0x740840 / 0x74080C | 0x168 | observer / editor camera, no HUD (Build 0x62A830) |
| 8 | CCreditsScreen | 0x740C3C / 0x740C08 | 0x1FC | a `CUIVideoWindow` subclass, "Titles" ini (section 6) |
| 9 | CExchangeScreen | 0x740D18 / 0x740CE4 | 0x1B8 | lobby item exchange (section 5) |

These windows are pushed by other screens: CEscMenu 0x7412A4 / 0x741270 (0x168), CSaveLoadWin 0x741388 / 0x741354 (0x194), COptionsScreen 0x741FAC /
0x741F78 (0x418), CQuestLogWin 0x7411BC / 0x741188 (0x1F0), CTutorialScreen 0x740E28 / 0x740DF4 (0x194), CMessageBox 0x742348 /
0x742314 (0x180), CDifficultyBox 0x74225C / 0x742228 (0x184), CConnectProgressWin 0x741DD8 / 0x741DA4, CCampScreen2 0x74214C /
0x742118 (0x220), CLobbyScreen 0x741CD0 / 0x741C9C (0x260), CIntroScreen 0x73F7F8 / 0x73F7C4, CLobbyStatusBar 0x741478 / 0x741444
(0x170, a child of the dialog screen).

## 3. The dialog screen (DialogScreen, screen id 3)

This is the in-zone "talk" mode. The player walks, clicks NPCs, picks topics and watches briefings. The fields are in
`structs.tsv`.

### Build

| Build 0x6024B0 [V] | |
|---|---|
| art | figure "saveload". The text panel is a quad (200,430)-(600,570) (colour 0x80000000) with border strips (195,425)-(605,575). The topic panel is a quad (155,416)-(645,580) (0xA0000000) with a border (150,411)-(650,585) |
| surfaces | [0] text (200,0x1AE)-(600,0x23A), [1] topic list (0,0)-(0xFA,0x1E) |
| controls | `+0x260` CScrollBar (0x248,0x1B8)-(0x252,0x230); `+0x25C` CTextListWin (0xA5,0x1AA)-(0x27B,0x23A), line 10 |
| state | `+0x16C` mode = 0, `+0x168` = 1, `+0x164` = 0. `+0x164` is **never written again** (see Update). The camera distance g_0x79BD34 is saved in `+0x268` and set to 4.0. `CMusicSystem::PlayBriefing(zone record +4, or "gipat" when the zone has no record)`. `+0x27D` = zone record +0x44 (a single-speaker zone). `+0x27E` = 1 only on a fresh build: the UI stream g_0x7AFDF8 is empty and the client mode (connection `+0x1C +0x104`) is not 5. On a load the stream is emptied and `+0x27E` stays 0. `+0x280` = a CLobbyStatusBar when Lobby_IsAlive (then window slot 36(1)). `+0x284` = the ids of the client player's units that pass `IsHeroId` (1e9 <= id < 2e9) |
| camera | When the zone record byte `+0x34` is set: `CCamera::SetLeash(point +0x38 / +0x3C, radius +0x40)`. Camera flag 0x40 of g_0x79B2B0 is cleared, 0x200 is set, `FollowUnitId(-1)` |
| children | a 0xC-byte camera link (vt 0x741154) and a `CamCtlFree` camera controller |

The mode at `+0x16C` [V]: 0 world, 1 topic list, 2 walking into place, 3 briefing text running, 4 line finished.

### Input

| Event | What happens (address) |
|---|---|
| L click, mode 0 (`DialogScreen::OnLButtonDown` 0x6030F0) | A unit under the cursor whose server brain is idle (`+0x190` 0 / 0xB and `+0x1B4` == 9): click1.wav and `BuildAnswerList` 0x608B60. The topics are every `b.<unit>.<topic>` variable == 1, with "goodbye" appended. There are 5 row buttons (0xD2,0x1B8+0x18 i)-(0x23A,..). Mode 1. Otherwise a terrain point: `Order_MoveTo(player brain, pt, run=0)`, unless `+0x27D` is set |
| double click, mode 0 (`DialogScreen::OnLButtonDblClk` 0x603360) | The same, but the player runs to a terrain point (`Order_MoveTo(.., 1)`) |
| L click, mode 1 | row i + page `+0x264` -> `+0x184` = topic, then `SelectAnswer(0,1)` 0x6064E0 |
| L click, mode 3 / 4 | mode 3: `ParseDialogScript(0)` (the next phrase). Mode 4: `EndBriefing` 0x608450 |
| keys (`DialogScreen::OnKeyDown` 0x6034A0) [V] | While the lobby modal flag `+0x2A0` is set, only Esc does something: it clears the flag. **Esc:** mode 0 pushes CEscMenu, mode 3 skips the rest (as Enter), mode 4 ends (`EndBriefing`), mode 2 calls `SelectAnswer(1,0)` (stop walking, start at once), mode 1 -> mode 0. **Space:** mode 3 next phrase (`ParseDialogScript(0)`), mode 4 end, mode 2 `SelectAnswer(1,0)`. **Enter** (single player): mode 3 = click1.wav and `ParseDialogScript(1)`, repeated while the mode stays 3, so the whole remaining text and the rewards appear at once. Mode 4 end. In a lobby, Enter opens the chat and Backspace clears it. **keyboard.ini actions in mode 0:** action 4 (obj) pushes CQuestLogWin `SetCaption(current map, 0, 0, allowTravel 1)`. It uses the first variable `q.<zone>.<x>` (3 parts) == 1.0 whose zone record has the name of the current zone (any zone in a lobby). Action 0xB: the camera follows the player unit. 0x35: QuickSave("saveq"). 0x36: SaveGame_BeginLoad("saveq") |
| mouse move (`DialogScreen::OnMouseMove` 0x603D00) [V] | Lobby modal flag set: cursor 0xD, and the event goes to the box. Mode 1: the hovered row (button 0..4 + page `+0x264`, below the topic count) -> `+0x188`, then DrawTopicList. Mode 3: cursor 0xE. Mode 4: cursor 0. Mode 0 with no mouse button held: a living unit (vt+0xDC == 0, not the own lobby unit) whose server brain is idle (`+0x190` 0 / 0xB and `+0x1B4` == 9) gets `LoadSpeakersFor(id)` (its topics). The cursor becomes 0xE only when it has topics. Its name is always drawn in beige at (x-0x7D, y-0x14) (cached map `+0x1D8`: id -> vt+0x1C name). Otherwise, a zone exit under the terrain point gives cursor 0xF when `z.<target of exit +0x164>` != 1. The code computes the index of the hovered exit and **ignores** it: the test always uses exit `+0x164` = 0 |
| OnCommand 0x606F40 | 0x10001 (leave zone: yes) = `Session_RequestMapChange(+0x164)`. 0x20001 = push CSaveLoadWin in save mode. 0x90001 / 0x100001 = leave the game (`CInterface +0x44` = 1, `LobbySession_ReleaseActive(2)`) |

### SelectAnswer

`SelectAnswer(isBriefing, savePoses)` 0x6064E0 [V]:

1. `+0x27C` = isBriefing. When there is no player unit `+0x1A4`: mode 0.
2. "goodbye": mode 0.
3. A topic whose first 6 characters are "constr" (case-insensitive: `_mbsicmp` 0x6E8767 of `CString::Left(6)`) is a merchant. The
   merchant id = `atol(topic.Mid(7))`, so "constr_5" gives 5 (`CString::Mid(nFirst)` 0x6FD9B4). When `g_0x7AA5D8` has that
   merchant: `World_SetConstrCurrent(id)` and `Game_SendLeave(5)` (enter the camp). Mode 0 either way. The lower-casing
   `CString::MakeLower` 0x700EFE belongs to `DialogScreen::GetTopicLabel` 0x6078C0, not to this function.
4. Any other topic opens the text `briefing <topic>`. When it is missing: mode 0.
5. **Every** `#show` line of the text is scanned. The first live unit named there (`Game_FindUnitById(hash of the name)`) that is
   not the player's unit becomes the second speaker `+0x1A8`. Any later, different one becomes the third speaker `+0x1AC` (the last
   one wins). **With no second speaker, the mode goes to 0 and nothing happens.** So a briefing needs at least one live non-player
   unit in its `#show` lines. NPC portraits do not count.
6. Geometry. d = second speaker proto `+0x28` (radius) + 2.5 m.
   - In a normal zone the player walks to the point at distance d from the second speaker, along the second speaker's forward axis
     (`+0x1BC`). The player faces the second speaker (`+0x1B0` = the second speaker's position).
   - In a single-speaker zone (`+0x27D`) the roles swap. The second speaker walks to distance d along the player's forward axis and
     faces the player.
   - The spot of the third speaker `+0x1C8` is the midpoint of the pair, moved sideways by half the pair distance (the midpoint
     plus the half-vector rotated 90 deg). The third speaker faces the midpoint.
   - Unit vectors (z = 0): `+0x1D4` = `+0x1BC - +0x1B0`, `+0x1E0` = the reverse, `+0x1EC` = midpoint - `+0x1C8`.
7. With savePoses, the position and the reversed forward axis of the third speaker (and, in a single-speaker zone, of the second
   speaker) are kept in `+0x210` / `+0x228`. A walk node of those units that is still pending is dropped. When the byte `+0x28` of
   that node is 0, its target is taken as the pose to restore.
8. `DialogScene::PlaceUnit` 0x6089D0 (unit, pos, dir, waitFlag 1, teleport = isBriefing, run 0) adds a 0x30-byte node to `+0x240`
   (state 1) and calls `Order_MoveTo`, or makes an instant move.
9. Mode = 2 (walk; Update starts the briefing). With isBriefing, `StartBriefing` 0x608210 runs at once instead.

The topic-row click calls `SelectAnswer(0, 1)`. Esc / Space while walking call `SelectAnswer(1, 0)`.

### ParseDialogScript: the briefing script

`ParseDialogScript(skipToEnd)` 0x604C50 [V, read with the machine code] continues the open `briefing <topic>` text **up to and
including the next `#phrase`**. It reads one phrase per call. The caller calls it again when the phrase is over. The directives
are case-insensitive. They apply to the phrase that follows them, and their values are reset on every call.

- `#nolips`: this phrase has no lip movement, and its text is grey.
- `#show <name> [index] [weapon]`: `DialogScreen::AddSpeaker(name, index - 1)` 0x605DE0 (-1 without an index). AddSpeaker **never
  reads** its third argument, so `weapon` changes nothing (the line only makes a second, identical call).
  - A live unit (found by the hash of the name) is appended to the speaker vector `+0x294`. An earlier entry of the same unit is
    removed first. `SendMsg19(1, unit id)` is sent. `CUnit::SetVisibleToAll(0)` is called when it is the player's unit. The
    speaker's CUnitServer (unit `+0x240`) gets `animDoneCallback +0x978` = 0x6023F0 [V]. That callback is
    `DialogScreen_OnSpeakerAnimDone_6023F0` (named `DialogScreen_OnSpeakerAnimDone` before), fastcall (CUnitServer). It finds the
    unit by its id `+0xc`. For every 12-byte speaker record of the `+0x294` vector of the top screen that holds the unit, it calls
    `StartSpeakerAnimation(unit, 0, 0)`. So the speaker returns to its idle animation when a one-shot animation ends.
  - Any other name is an **NPC portrait**. It needs an index >= 0 (without one the line is ignored). An older portrait of that name
    is removed. The name ('_' -> ' ', lower-cased) is looked up in `g_0x7C8764` = `ItemsDb +0x8C`, the **quest items' name map**
    [V]. `ItemsDb::Load` fills it through its own members, which is why no other code names the global. Unknown names give
    nothing. The number found is the quest prototype's model number `+0x18` (TTI). So an NPC portrait is the icon of the quest item
    of that name: the 64x64 picture "quitem%04d" (the same file as the item's inventory icon). It is blitted into a 256x256 target
    on the quad "initqu%ditem", at slot (index mod 7) of the tables 0x74111C (x) / 0x741138 (y), depth 12, turned by pi. An index
    < 7 adds a dark backdrop (centre +-60) and a border (+-65). An index > 7 tints the quad 0x82FFFFFF.
- `#hide <name> [x]`: `RemoveSpeakerByName(name, skipToEnd, 1 when a second argument exists)` 0x6062C0.
- `#animation <n>`: the speaker plays model entry n (server unit `Stop`, done callback 0x6023F0, `QueueScriptOrder`). Without it
  (n < 1) the speaker plays the talk animation `StartSpeakerAnimation(unit, 1, 0)`.
- `#camera <shot> [yaw-deg distance height]`:
  - With all three numbers: `FocusOn(unit, yaw * pi / 180, distance, height)` 0x607BB0. The unit is the player (shot 2), the
    second speaker (3) or the third speaker (4). Any other shot uses the midpoint of the pair (unit 0).
  - With fewer arguments: `DialogCamera::SetShot(shot)` 0x607EC0. Shots 1..12: 1 both from 3 x d at 1.5 m, 2 player close-up
    -30 deg 4 m, 3 second speaker +30, 4 third speaker, 5 both 2.7 d 15 deg h 3, 6 / 7 +-45 deg 3.5 m, 8 third 15 deg, 9 both 2.4 d
    -15 deg, 10..12 with the others sunk to -100 by `World_SetUnitHeight`.
  - No `#camera` (shot < 1): shot 1 for the first phrase of the briefing. Otherwise 2 when the speaker is the player, 4 for the
    third speaker, 3 for anybody else.
- `#phrase <name> [voice]`:
  - The label is the name of the unit with that id (vt+0x1C). When that name is empty, it is the `pers` label of `+0x26C` keyed by
    the unit `+0xC`. When no unit has the id, it is the raw name.
  - The text is the following lines up to the next `#` (`ReadUntilHash`). It is appended to `+0x248` as
    `"\aC<FF B3 31>" <label> ":\n" "\aC<E4 D7 A7> " <text> "\n"` (golden label, beige text). `#nolips` uses grey
    `\aC<A8 A8 A8>`.
  - Voice: only when not skipping and `voice` > 0. `Play2D("<r>\briefing\<topic>\<voice>.mp3", .., decompressMp3 1)` -> `+0x250`.
    **r is "t" or "s", picked at random per phrase** (`(rand() * 2 / 32767) & 1` into the table 0x793378).
  - The timer `+0x24C` = text length * 0.05 s (+ 1 s on the first phrase). Update moves on when the voice ends or, without a
    voice, when the timer runs out.
  - The voice files [V, machine code 0x6051F1..0x60520B + the archives]: the Russian exe asks for `"%s\briefing\%s\%d.mp3"` with
    `t` / `s` (table 0x793378) at random, the topic `+0x184` and the voice number. The western exe asks for
    `briefing\%s\%d.mp3`. The `speech.res` that both installs here load (`C:\Evil Islands\res`, 1487 entries) only has
    `briefing\<topic>\<n>.mp3` (no `t\` / `s\`), and archive lookups compare the whole name. So **with the western speech
    archive the Russian exe finds no briefing voice**. It expects a Russian `speech.res` with two voice sets `t\` / `s\`. See
    bugs.md #24.

After the phrase:

- The speaker heights are reset and the camera is set (see above).
- Every speaker record whose name equals the phrase name gets the animation and the mouth flag (`+0x240 +mouthAnimActive` = not
  #nolips) and becomes `+0x254`. Every other speaker goes idle with a closed mouth.
- When no further `#phrase` follows (`SeekSection("#phrase")` from here), the briefing is over. The mode becomes 4, and the
  **reward lines** of the briefing record `g_0x7C87D4[topic]` are added in white (`"\aC<FF FF FF> %s %d\n"` / `" %s %s\n"`).
  This is the record that `CWorldServer::OnNamedEvent` pays out at the end. The lines are:
  - exp `+0xC` > 0: "brief_get_exp" (truncated);
  - money `+0x10` > 0: "brief_get_money";
  - one "brief_get_item" line per item name of `+0x14..+0x18` (`CreateItemByName` and the item description);
  - one "brief_lost_item" line per name of `+0x20..+0x24`. **In a lobby, when the topic starts with "z",** also one line per
    quest item (typeId 0x14) of player 0, because the host hands all quest items in;
  - "brief_get_quest" and the title (the first line of "quest <c>") for every 3-part `a.b.c` name of `+0x2C..+0x30`;
  - "brief_complete_quest", the same for `+0x38..+0x3C`;
  - the text "brief_get_specials_<n>" when the count `+0x68` = n > 0.

`skipToEnd` (Enter / Esc in mode 3, called in a loop) skips the voice and the list refreshes. At the end it puts the whole text in
the list (`SetText`, scrolled to the bottom), closes every mouth, sets every speaker idle and removes the NPC portraits.

### EndBriefing

`DialogScreen::EndBriefing` 0x608450 ends the briefing [V]:

1. It stops the voice, calls `Music_FadeIn` and removes the NPC portraits.
2. Per speaker: `SendMsg19(2, id)`, mouth closed, `SetVisibleToAll(1)`, height 0, done callback cleared, server unit `Stop`. Then
   the speaker vector is emptied.
3. The third speaker (and, in a single-speaker zone, the second) walks back to its saved pose (`PlaceUnit`, no wait flag, no
   teleport). The player is not moved back.
4. The `b.` variables of the host table (in a lobby, the client table) are scanned. **Only the first** 3-part `b.<x>.<topic>`
   whose third part equals the topic (any value) fires `CWorldServer::OnNamedEvent(player 0, name)`. In a lobby it fires
   `Lobby_SendNamedEvent` instead. Otherwise the event pays the rewards of the briefing record (see world-server.md). Two
   variables that name the same topic still fire once.
5. Mode 0, `SendMsg19(0, 0)`, and the camera goes back: `SendMsg0F_CameraFromTo(+0x204, +0x1F8, +0x204)`. After an automatic
   briefing (`+0x18C`) it is `SendMsg04_CameraAt(player position)` instead, camera flag 0x40 is cleared and `+0x18C` = 0.

### Update

`DialogScreen::Update` 0x604130 [V] does these steps:

1. **Walk nodes.** Every walk node of `+0x240` adds up time in `+0x2C`. State 1 (walking) becomes 2 when the unit is within 0.1 m
   (xy) of the target. The unit then gets `Brain::OrderTurnTo(dir)`. State 2 becomes 0 when the forward axis matches the
   direction (squared difference < 0.01). After 30 s the unit is moved there (`CollisionMap::MoveObjectAndRestamp`, yaw from the
   direction, `ResetOrdersAndStance`) and the node ends. Ended nodes are freed.
2. **Modes 0 and 1.** Mode 1 shows the topic surfaces and the scroll bar (`GetChanged` -> `+0x264`, then DrawTopicList) and then
   does the work of mode 0. In modes 0 / 1:
   - The `b.` variables equal to 1.0 with 3 parts, whose third part does not start with "constr" and whose second part is the
     hash of one of the hero ids `+0x284`, give the "has a topic" set.
   - Every hero of `+0x284` that exists in the client world gets `SendMsg19(1, id)` when it is in the set, else
     `SendMsg19(2, id)`.
   - Then, when `+0x168` is set and the client party has heroes: if the target of exit `+0x164` is not "none" and
     `z.<target>` != 1.0, and `Game_CollectHeroesInZoneExit(the party's first hero record, +0x164)` says that every living hero
     stands in that exit, then g_0x784750 = 0 and `Session_RequestMapChange(+0x164)`.
   - Because `+0x164` is only ever set to 0 (in `DialogScreen::Build` 0x6024B0), **talk mode leaves a zone only through exit #0**
     [V: there is no other write in 0x6024B0..0x609D00]. In the game data this is always the right exit [V data]: every "brief"
     (talk) zone has exactly one `#exit` (map.txt: bz1g..bz7g, bz8k..bz11k, bz13h..bz18h; map-lmp.txt: bz1mpg..bz4mpg). A mod that
     gives a talk zone a second exit would find it unreachable from the dialog screen.
3. **Mode 2** stays until no walk node with the wait flag `+0x28` is still running. Then mode 3 and `StartBriefing`.
4. **Mode 3** shows the text list. Without a voice the timer counts down and, below 0, calls `ParseDialogScript(0)`. With a voice
   the next phrase starts when its channel is gone (`FindChannelById` and `HasPendingSound` both 0).
5. **Mode 4** only closes the speaking unit's mouth in the same way. The briefing waits for a click, Space, Enter or Esc
   (`EndBriefing`).

`OnPartyChanged` 0x602C90 starts a briefing by itself on zone entry when a `b.%s` key with 3 parts is 1.0 (`+0x18C` = 1).
`ShowGameOver` 0x608C70 = gameover.wav and CMessageBox("game_over", base 0x20000).

### CLobbyStatusBar

**CLobbyStatusBar** 0x608D20 (0x170 bytes, multiplayer only) is a strip (0x1D0,0)-(800,0xA0) with:

- one portrait button per lobby player. `AddPortraitSlot` 0x608F90 blits a quadrant of the face "infa%s%s%dface" into a 256x256
  figure. The button is (0x2E8-n*0x38, 0)-(800-n*0x38, 0x50);
- a status text per player (`+0x24` of the record: lmp_status_zone / base / camp / connect, "we offer" / "they offer").

A click (`CLobbyStatusBar::OnLButtonDown` 0x6097E0) sends `LobbyClient::SendNamedEvent(4 or 5)`. This is an exchange request (or it
releases the current one).

## 4. The camp (CCampScreen, screen id 5)

The player enters the camp with `Game_SendLeave(5)`. The variable `constr.current` names the merchant `CGSPlayer`
(`g_0x7AA5D8`).

### Build and close

`Build` 0x60C870 [V] does this:

1. It pauses the server with `Game_SetServerPaused(1)`.
2. The merchant id is trunc(`constr.current`). An id > 0 without a merchant record leaves at once (`Game_SendEnterWorld`). An id
   <= 0 gives no merchant: no stocks, and both shop flags are 0 unless a variable turns one on.
3. It reads the merchant flags: `+0xC / +0xD` = item / spell constructor. Then the variables i.on/offitemconstr,
   i.on/offspellconstr and i.noconstr are tested == 1.0 in this order: i.noconstr, i.offspellconstr, i.onspellconstr,
   i.offitemconstr, i.onitemconstr. So **"on" wins over "off"**.
4. It reads the 9 price coefficients (`+0x21C` = CGSPlayer +0x10..+0x30) and the two stock parties (`+0x1B4` items = +0x3C,
   `+0x1C8` spells = +0xAC).
5. The panes of a shop (stock bar, trade window, constructor window, and for items the repair window) are created only when that
   shop flag is on.
6. It creates the camp hero units (`+0x1A0`). Every party hero record (0x784 bytes, client party `+0x30` / `+0x34`) gets its id
   `+0x1C` raised by 100,000,000 while the units are made, so the camp copies never collide with the zone units. The records whose
   prototype type is 0x32 go to `Game_CreateHeroUnits(list, 1)`. Each new unit gets an idle animation with a random phase (model
   entry 0x21, phase from the ISAAC pool mod 0x33), `UpdatePackedStats` from the record `+0x20`, and the armor modifiers of
   `+0x750` applied again. Then the ids are lowered again.
7. `SelectNextHero`.
8. The mode titles `+0x240`: "mode_weapons", "mode_spells" (the skills tab), "mode_spelltrade", "mode_spellconstr",
   "mode_itemtrade", "mode_itemconstr", "mode_itemrepair", and a literal for leave.
9. The first tab is 4 (item trade) when there is an item shop, else 2 (spell trade) when there is a spell shop, else 0. It calls
   `OnButton(tab)` and `EnterMode`.
10. Music: `CMusicSystem::PlayConstructor(zone record +4, or "gipat")`.
11. On a first visit (`CGSPlayer +0x38` set) it computes, per magic school 0..7, the party's minimum and maximum
    `UnitStats_MagicSkill`. Then `CGSPlayer::SetShopLimits(min[8], max[8])`, `GenerateSpellShop`, `GenerateItemShop`, and it
    clears `+0x38`.

The flag `+0x38` is set on a new merchant (`CGSPlayer::ctor` 0x4A6580). `ObjPartyRecord::MarkChildrenChanged` 0x4A88E0 sets it
again for every merchant. The script command `QuestComplete` calls that function [V]. The vector it walks, `g_0x7AA5A0 +0x38`,
is the list of `CGSPlayer` merchants that `GSPlayers_CreateDefaults` builds. `Session_ResetPlayers_Single / Multi` 0x4A88A0 /
0x4A88C0 call it with `this + 0x38`. So after every `QuestComplete` (single player) the shops are rolled again (`items.md` 6) on
the next camp visit.

`FillConstructorStock` 0x612CF0 (slot 39) has **no caller** [V]: no direct call, and no virtual `+0x9C` call on a camp screen was
found. It is a leftover developer stock. It clears both stocks and fills them with everything:

- per weapon proto an "Instruction Weapon" (`+0x54` = row, count 10), plus one finished weapon per material whose name equals the
  proto's M.Type `+0x10`;
- the same for armor protos whose name does not contain "prototype";
- an "Instruction Quick Item" (x10) per quick proto whose name contains "wand";
- "Material.<name>" x20 per material;
- one "Rune" x10 per perk and one "Prototype" x10 per spell.

`OnClose` 0x60E6B0 unpauses the server, removes the camp units, and releases the previews and the 8 basket parties. Esc = leave
(`CCampScreen::OnKeyDown` 0x60F600). In a lobby, Backspace clears the chat and Enter opens it.

### Tabs

`OnButton(tab)` 0x60E9E0 [V] disables every pane and resets the party bar filter to 9 (all). Then it enables, per tab:

| tab | panes |
|---|---|
| 0 | unit info `+0x1D8` + hero slots `+0x1E4` |
| 1 | unit info + quick bar `+0x1E8` + skills `+0x1F4` |
| 2 | help `+0x1DC` ("camphelp" text) + spell trade + spell stock bar, party bar filter 1 |
| 3 | spell constructor + spell stock bar |
| 4 | item trade + item stock bar, party bar filter 5 |
| 5 | item constructor + item stock bar |
| 6 | repair + item stock bar |

Tabs 2 / 3 need the spell shop `+0x195`. Tabs 4 / 5 / 6 need the item shop `+0x196`. Tabs 3 / 5 also need `+0x254` (i.noconstr)
== 0. A disabled tab applies the current tab again. So **i.noconstr removes only the two constructor tabs. Trade and repair
stay.**

On a change: slot.wav, `+0x190` = tab, `CUnitInfoWin::SetMode(tab)`, and the title `+0x240[tab]` on surface [1] (0,10)-(200,0x1E).
The tab icons are scaled 0.5, except the active one (1.0). The hero arrows are hidden in tab 0 when there is no item shop or when
i.noconstr is set.

Tab 7 = **leave**:

1. `CCampSkillsWin::SelectNextAvailable(0, 1)`. Skill edits that were not committed are discarded.
2. The buy baskets go back to the stocks, and the sell / repair baskets to the party (`Party_MoveAllItems`).
3. The component lists are emptied item by item (`Party_TransferItem`). An item that carries the stock link (`+0x1C` link with
   flag `+0x10`) returns to the stock. The others return to the party.
4. transit.wav.
5. `Game_SendEnterWorld`: the camp party is uploaded and the zone spawns again. When the camp was opened from the multiplayer hero
   editor (`+0x194`, set by the inline ctor in `CCampScreen2::OnLButtonDown`), it calls `RequestPopScreen(0)` instead.

| Buttons (Build) [V] | rect / meaning |
|---|---|
| 0 / 1 | prev / next hero arrows (0xC,0x1C2)-(0x34,0x1EA) / (0x94..0xBC). A press sets `+0x25C` = 1 / 2. It repeats every 0.5 s while held (`CCampScreen::Update` 0x60F6B0). Hidden in tab 0 without the item shop or with i.noconstr (OnButton) |
| 2 / 3 | confirm (300,0x1D6)-(0x14A,500) / cancel (0x1D6,0x1D6)-(500,500) -> `OnBuyOrRepair` 0x611220 / `OnCancel` 0x611760, when `+0x210 / +0x211` allow |
| 4..11 | 8 tabs, tab = button - 4: 0 weapons (tip 0x4E84), 1 skills, 2 spell trade, 3 spell constr, 4 item trade, 5 item constr, 6 repair, 7 leave. Disabled tabs fall back (`OnButton` 0x60E9E0). The tabs are a **2 x 4 grid of 40 x 30 px** cells: columns x 620 / 660 / 700 / 740, rows y 430..460 and 460..490. Top row: weapons, item trade, item constr, repair. Bottom row: skills, spell trade, spell constr, leave. Tips: `tip 20100` weapons, 20101 skills, 20102 item trade, 20103 item constr, 20104 repair, 20105 spell trade, 20106 spell constr, 20107 leave. A tip is set only for the tabs the merchant offers (the constructors also need no i.noconstr). The icon quads 2..9 sit in the same cells and are hidden for missing shops. The leave icon is drawn at half size |
| sub-windows (ItemAtPoint slot 25, kinds) | [V] All derive directly from `CUIWidget` (0x148-byte base, vt slots 0..24), not from `CUIWindow`. Their dtor bodies (0x60E280..0x60E6A0, 0x6157F0) end in, or jump straight to, `CUIWidget::~body` 0x5FE930. So slot 25 is their own first slot. Kinds: party bar `+0x1E0` kind 1, spell stock bar `+0x1EC` kind 2, item stock bar `+0x1F0` kind 3, hero bar `+0x1E4` (`CCampBar`: weapons kind 2, belt kind 3, doll armor kinds 4..10; "kind 0" = hero slot in OnDropItem), spell slots `+0x1E8` (`CCampQuickBar`, kind 1), trade baskets kinds 0x11 / 0x1C, repair 0x19, spell components 0x13, item components 0xD |

### Drawing and item moves

**Drawing** [V]: `CCampScreen::Draw` 0x60F050 recomputes the hovered item `+0x168` and calls **`EnterMode` every frame**. So the
totals and the confirm state always follow the baskets. Then it draws the windows. In tab 0 only, it draws the selected hero
(`UIUnitPreview::Render(hero unit, +0x258, x = 400, sixRects = 1)`). The hero is drawn straight into the frame after a depth clear,
with no render target. Every item figure of the bars and panes goes through `UIUnitPreview::DrawItemFigure` 0x5ECA10. It asks the
screen's slot 43 `CanDropItem(item, kind)`. A refused item gets a translucent dark-red overlay (0x82804040). So **the red-tinted
icons of the camp are exactly the drop rules below** for the current tab.

Fields `+0x168..+0x18F` of CCampScreen [V]:

- `+0x168` is the hovered item. `Draw` 0x60F050 recomputes it from the hit tests of the hero slots, the quick bar and the party
  bar.
- `+0x170` / `+0x180` are two STL containers of 0x28-byte nodes (limit 50 at `+0x17C` / `+0x18C`; the ctor's variant byte at
  `+0x178` / `+0x188`). They are the timed name caches of the 3D item icons and of the faces. `UIUnitPreview::DrawItemFigure` /
  `DrawFaceFigure` fill them. `TrimPortraitCache` / `TrimFaceCache` drop the oldest entries. `CampScreen::CreateFrameWidget` sets
  the limits `+0x17C` / `+0x18C` to 30 and then 20 (structs.tsv).

**Item moves** [V]: a click on an item of a bar reaches `CCampScreen::OnDropItem` 0x610AD0 (slot 42) with the bar kind.
`CanDropItem` 0x6100E0 (slot 43) decides per tab (rules below). The move is `Party_TransferItem(item, from, to, flags)`. In tab 0 it
is `PutOnItem` 0x60FCA0 / `UnequipItem` 0x60FE40 instead (`HeroRecord::AddWeapon / AddArmor + CUnit::EquipArmor / AddQuickItem /
AddSpellItem`). A hero has 4 weapons, 4 quick items, 8 spells and one armor per type. The first weapon becomes the slot in hand
`+0x774`. Then `CUnitInfoWin::Redraw`. Shift (`CInterface +0x7D`) moves a whole material stack. Every move calls
`CCampBar2::RebuildList` on the bars concerned.

`OnDropItem(item, kind)` 0x610AD0 [V]: a refusal of `CanDropItem` plays messbox\cancel.wav. Otherwise, by kind:

- 0 (hero slot): `UnequipItem`.
- 1 (party bar): `EquipItem` 0x610920. Per tab: 0 / 1 put on, 2 / 4 -> the sell basket, 3 / 5 -> the components, 6 -> the repair
  basket.
- 2 (spell stock): tab 2 -> the buy basket `+0x1CC`; tab 3 -> the components, with the stock link.
- 3 (item stock): tab 4 -> the buy basket `+0x1B8`; tab 5 -> the components. With shift, a material stack moves unit by unit while
  `CanDropItem(item, 3)` allows it.

These moves play put_on.wav. The other kinds take an item back (put_off.wav):

- 4 / 5: an item of a spell / item basket returns to the stock (buy basket) or to the party (sell basket).
- 6 (spell components): a rune returns alone (to the stock if it carries the stock link, else to the party). Anything else
  (blueprint or container) **empties the whole list**.
- 7 (item components): a material returns (with shift: every material), and then any spell container in the list goes back too.
  A container returns alone. A blueprint or usable item empties the list.
- 8: repair basket -> party.

**Basket capacity** (`Party_TransferItem` 0x5EE1B0 (item, dst, src, count, shiftFlag, keepLink)): when count n > 0 and the
destination already holds >= n entries, the item goes in only when it stacks with one of the first n entries (item vt+0x38).
Otherwise nothing moves. The trade baskets take 8 different entries (count 8). The repair basket takes 16 (0x10). Components and
stocks have no limit (count 0). keepLink marks the item with a 0x18-byte `ItemLink` (`+0x1C`, flag `+0x10` = 1), which means "came
from the stock".

### Prices

**The merchants' price factors** [V]:

- The 9 coefficients live in each merchant record (`CGSPlayer +0x10..+0x30`). `CGSPlayer::Serialize` saves them with the campaign
  (tag 4). No script command and no other code writes them.
- `GSPlayers_CreateDefaults` 0x4A7630 sets them on a new game: buy 1.0, sell 0.5, construct 0.2 (charged per component),
  deconstruct 0.1 (charged on the item). The same four exist for spells [0..3] and items [4..7]. Repair is 0.2 [8].
- Single player (`Session_ResetPlayers_Single`) creates merchants 1..5 and gives **merchant 5 all nine factors 0**. Everything at
  that merchant costs 0 and sells for 0. In the campaign merchant 5 is **Rick** [V, map scan]: `b.Rick.constr_5`, opened only by
  the zone19 / bz7g scripts before the last zone. `b.golem.constr_5` is a multiplayer start building (world-server.md 2.6).
- Multiplayer (`Session_ResetPlayers_Multi`) creates merchants 1, 3, 4, 5, all with the standard factors.
- Both shops (+0xC items, +0xD spells) start enabled for every merchant. The campaign turns them on and off later (the
  `i.on/offitemconstr`, `i.on/offspellconstr` variables).
- A real save file (not published; the five records after tag 4) confirms this. Merchants 1..4 hold 1.0 0.5 0.2 0.1 1.0 0.5 0.2
  0.1 0.2. Merchant 5 holds nine zeros. In that save merchant 1 has only the item shop and merchant 2 only the spell shop.
- A mod can change the factors only by editing these records in the campaign save (`scenario.sav`) or by patching the defaults.

**Prices** (`GetItemPrice` 0x60FAB0, slot 54, kind 0..8 = coefficient index) [V, machine code]:

- base = item vt+0x40 `GetPrice` (one unit). wear = 1 - durability `+0x20` / max `+0x24`.
- Kind 8 (repair, any item kind) = 0 when wear == 0 or coef[8] == 0, else max(1, trunc(base * coef[8] * wear)).
- Other kinds: weapon / armor (0x3004 / 0x3005) = trunc(base * coef[k] - base * coef[8] * wear). So worn gear is worth less by
  exactly its repair cost. Anything else = trunc(base * coef[k]).
- All conversions are `_ftol`, a truncation toward zero (not rounding).

### EnterMode, confirm and cancel

`EnterMode` 0x611930 [V] recomputes `+0x20C` (total), `+0x210` (confirm allowed), `+0x211` (cancel allowed) and `+0x212`
(deconstruct). It draws on surface [0]:

- "<camp_current_money> %d" (the party money) at (0,10)-(200,0x1E). In tab 1 it is "camp_current_exp" and the free experience.
- the title key at (0,0x1E)-(200,0x32);
- the total "%+d" (or "0") at (0,0x32)-(200,0x46).

The confirm / cancel quads 0 / 1 are scaled 0.5 when they are not allowed. Per tab:

- 0 (item shop, no i.noconstr): "camp_repair_all" = the sum of kind 8 over the selected hero's weapons `+0x730` and worn armor
  `+0x750`. Confirm when > 0.
- 1: confirm = cancel = `CCampSkillsWin::GetPerkFlag` (something was edited). total = `GetPointsLeft`, title "camp_level_up". The
  money test is skipped.
- 2 / 4 (a basket is not empty; confirm and cancel allowed): "camp_spell_trade" / "camp_item_trade". total = sum(kind 0 / 4 price *
  count `+0x48`) over the buy basket - sum(kind 1 / 5 price * count) over the sell basket. A negative total means the party earns
  money.
- 3 / 5 (the components are not empty; cancel allowed):
  - Every component costs kind 2 / 6 (the **construction** fee). A component that carries the stock link (taken from the
    merchant's stock, so bought now) also costs the full buy price kind 0 / 4. Counts are not multiplied.
  - A spell container / usable item in the list switches to deconstruction. total = kind 3 / 7 of that item (the
    **deconstruction** fee), + kind 0 / 4 when it comes from the stock. `+0x212` = 1, confirm allowed, title
    "camp_spell_deconstr" / "camp_item_deconstr".
  - A blueprint calls `RefreshSpellComponents` 0x612290 / `RefreshItemComponents` 0x612600. Their result is the confirm flag. They
    build the preview `+0x218` / `+0x214` (title "camp_spell_constr" / "camp_item_constr" when they succeed). total = 0 when
    confirm is not allowed.
  - With neither, the "camphelp" text is shown.
- 6 (the repair basket is not empty): "camp_item_repair" = sum(kind 8 * count).

Then, in all tabs but 1, confirm is refused when the total is more than the party money `+0x50`.

**Confirm** (`OnBuyOrRepair` 0x611220, buy.wav) [V], per tab:

- 0 (repair all; only with the item shop and no i.noconstr): durability `+0x20` = max `+0x24` on the selected hero's weapons
  `+0x730` and worn armor `+0x750`. The belt and the backpack are not repaired.
- 1: commits the level-up (`CCampSkillsWin::SelectNextAvailable(1,0)`) and **returns without touching the money**.
- 2 (spell trade): every sold item is restored to full durability. Its prototype is **added to the merchant's allowed lists**
  (spell `ShopStock` `CGSPlayer +0x1D4`): a container -> `AddSpellProto` of its spell, a blueprint -> `AddSpellProto(row +0x54)`, a
  rune -> `AddPerkProto`. Then the sell basket -> spell stock and the buy basket -> party (`Party_MoveAllItems`).
- 4 (item trade): the same with the item `ShopStock` `+0x11C`. A usable weapon / armor / quick item -> `AddWeapon / AddArmor /
  AddQuickProto` by proto row `+0x18 >> 16`. An instruction goes by its `+0x50` table and `+0x54` row. Plain loot (kind 0x3007
  category 0, for example trophies) is **deleted** instead of going into the stock. So a sold prototype can appear in that
  merchant's next generated stock (`ShopStock::Generate*`, items.md; for when the stock is generated again, see Build above).
  [V live]: in a new single-player game, an iron dagger (the "dagger" proto, listed only by merchant 3) was sold to merchant 1 in
  tab 4. That merchant's weapon vector `+0x11C +0x14` went from 8 protos (stone / bone weapons only) to 9, with "dagger" appended
  last. The dagger went into the stock (shown at its buy price 2600; deal value +1300 = sell factor 0.5).
- 3: `DeconstructSpell` 0x612500 when `+0x212` is set (container -> a "Prototype" + one "Rune" per perk). Otherwise the preview
  `+0x218` replaces the components.
- 5: `DeconstructItem` 0x6129C0 when `+0x212` is set (item -> "Instruction Weapon/Armor/Quick Item" with `+0x54` = proto row, one
  "material.<name>" per proto Components, and a "spell container" with its spell). Otherwise the preview `+0x214` replaces the
  components.
- 6: the repair basket is restored to full durability and returned to the party.
- Finally (all tabs but 1): party money `+0x50` -= `+0x20C`. Negative totals are income.

**Cancel** returns the baskets / components to where they came from.

### Drop rules

**Drop rules per tab** (`CanDropItem` 0x6100E0, slot 43 (item, source kind)) [V; the x87 parts read from the machine code]. Source
kinds: 1 party bar, 2 spell stock bar, 3 item stock bar, 6 / 7 the spell / item component lists. Taking an item back is always
allowed from 6 / 7.

- tab 0 (equipment): only weapons 0x3004, armor 0x3005 and quick items 0x3006. A weapon / armor with round(durability `+0x20`) < 1
  is refused when it comes from the party bar (broken gear cannot be put on).
- tab 1 (skills): from the party bar only spell containers, and only when the selected hero (slot 51 -> record, stats `+0x20`) can
  cast the spell: round(`UnitStats_MagicSkill(stats, SpellProto +0x14 school)`) >= spell `+0x50` reqSkill **and** trunc(spell mana
  `+0x40`) <= trunc(`UnitStats_MaxMana` / `UnitStats_ManaCostFactor`). Other sources: always.
- tab 2 (spell trade): spell containers, spell blueprints (`Item_IsLootCat2Sub3`) and runes (`Sub4`).
- tab 4 (item trade): anything but kind 0x3009, spell containers, blueprints and runes.
- tab 6 (repair): weapons / armor with durability `+0x20` < max `+0x24`.

**Constructor rules** (tabs 3 / 5, sources 1 and 2, or 1 and 3) [V]. `GetMagicTotals` 0x610020 (slot 45) gives, per school, the
party **maximum** over all heroes of round(MagicSkill(school)) = maxSkill and of trunc(MaxMana / ManaCostFactor) = maxMana. The
second value was read in the machine code (`call UnitStats_MaxMana`, `fstps`, `call UnitStats_ManaCostFactor`, `fdivrs`, `_ftol`):
`trunc(MaxMana / ManaCostFactor)` = max mana x intelligence / 25, a QUOTIENT.

- Spell:
  - A container goes only into an empty component list `+0x1D4` (= deconstruct).
  - A blueprint goes only into an empty list, when trunc(SpellProto `+0x18` mana) <= maxMana and SpellProto `+0x44` complex <=
    maxSkill (the school of the blueprint).
  - A rune (PerkProto row `+0x54`) goes in only when all of these hold: a blueprint is in; no container is in; there are fewer than
    8 runes; the blueprint allows the rune type (`+0x78[PerkProto +0xC]`, checked only for types 0..4 r / t / a / e / d); and,
    counting the new rune, blueprint complex + sum(PerkProto `+0x18` complex) <= maxSkill **and** trunc(blueprint mana +
    sum(PerkProto `+0x10` mana)) <= maxMana.
  - So the limits are the skill and mana budget of the best hero, not of the selected hero.
- Item:
  - A blueprint (`Sub0to2`) or a usable item goes only into an empty list `+0x1C0`.
  - A material goes in only when no usable item is in and a blueprint is. The first material's name (MaterialProto `+4`) must
    equal the material type of the blueprint proto (`+0x10`, `_mbsicmp` 0x6E8767, case-insensitive). Later materials must be the
    same material row. The number of material entries already in must be < proto Components `+0x4C`. The blueprint proto is row
    `+0x54` in the weapon / armor / quick table chosen by blueprint `+0x50` = 0 / 1 / 2.
  - A spell container goes in only when all of these hold: the preview `+0x214` exists; the container holds a spell; the preview
    is a quick item (0x3006) or the spell has the perk ic / it (`CSpell::HasItemPerk`); spell reqSkill `+0x50` <= preview slots
    `+0x40` (an int field); spell mana `+0x40` <= preview max mana `+0x2C`; and no container is in yet.
  - `RefreshItemComponents` then drives `CItemConstructor` (`BeginCreateItem(kind, -1) / SetProto / SetMaterial / SetSpell /
    FinishItem`, `items.md`).

### The bars and panes

**`CCampBar2`** 0x620380 [V] (vt 0x74197C). `Build(top)` makes a 100-px strip at y 500 (arg 0, depth 4) or at y 0 (arg 1, depth 8):

- scroll arrow buttons 0 (0x1E..0x32) / 1 (0x2EE..0x302), with auto-repeat;
- 6 category icons: 2..4 (left column x 0..30) and 5..7 (right column x 0x302..800), three 30-px rows each. `SetTab` 0x620960. The
  scroll position is kept per tab in `+0x15C..+0x170`. The bar starts on tab 5;
- the row area 8 (0x32..0x2EE) with drag scrolling;
- 8 cell frames of 100 px from x 50 (the right end piece covers the last one);
- the classifier by mode `+0x194`: 0 `Item_GetCampCategory` 0x6218F0, 1 `Item_GetSpellContainerGroup` 0x6219A0 (spell school 0..2,
  rune 3 / 4, other 5), 2 `Item_GetSlotGroup` 0x621A80;
- the filter `+0x1B0`, 9 = all. `switch_filters` g_0x79BE84 jumps to the category of the moved item.

**`CCampBar`** 0x622000 [V] (`CCampBar::Build`) is the hero row of 8 buttons of 100 px (y 0..100; window rect (0,0)-(800,100), or
(800,500) with the doll):

- buttons 0..3 = the weapon slots `+0x730` (hit kind 2);
- buttons 4..7 = the **belt** (quick items `+0x740`), drawn right to left: belt slot i = button 7 - i (hit kind 3);
- in the camp (`Build(1)`) also the "camp1..4" paper-doll picture (200..600 x 100..500) and 7 more buttons 8..14 = the worn armor
  by armor type (100x100 around the table 0x741EC4 / 0x741EE0): 0 helmet (250,150), 1 plate (250,300), 2 legs (250,450), 3 shield
  (550,150), 4 pants (550,350), 5 boots (550,450), 6 gloves (550,250); hit kind 4..10.

`CCampBar::Draw` 0x622420 draws marker quad 0 on the weapon in hand (`+0x774`, x = 100 slot + 50) and quad 1 on the selected belt
slot `+0x154` (x = 750 - 100 i). It draws the 3D item figures (`UIUnitPreview::DrawItemFigure`) of the weapons, the belt and the
armor at its doll position. Before that it clears the depth (Clear flags 2, or 6 with stencil) of the seven 70-px doll boxes.
After that the whole depth is cleared again. A right click on a weapon slot sets the slot in hand `+0x774` and plays change.wav
(`CCampBar::OnRButtonDown` 0x622960). **`CCampQuickBar`** 0x622A80 (`CCampQuickBar::Build`) = the 8 **spell** slots (`+0x760`, hit
kind 1, marker `+0x154`).

**`CUnitInfoWin`** 0x622DB0 [V] (`CUnitInfoWin::Build`) is the hero stats pane (0,100)-(200,400). It has buttons 0 / 1
(0..0x1E / 0xAA..200 x 0x7D..0x91), one blit surface, arrow / frame quads, and the texts "infounit_3 / _4 / _9 / _14 / _17",
"lmp_points_left", "lmp_pers_tall", "magic_skills" (the `+0x15C` array).

`SetMode(mode)` 0x6233C0 (`+0x158` = the camp tab, or the CCampScreen2 mode) creates the tooltip row buttons again from index 2
(15-px rows from (20,0xA5)):

- mode 0: 4 + 3 + 1 + 1 rows with gaps;
- mode 10: 4 label rows (0x14..0x8C) + 4 "-" buttons (0x8C..0xA0) + 4 "+" buttons (0xA0..0xB4) + one row (0x14,0xD2)-(0xB4,0xE1);
- other modes: 8 rows.

`CUnitInfoWin::Redraw` 0x623880 draws the name at (0,0x1B)-(200,0x2B) and then, per mode:

- mode 10 (a new multiplayer hero): Strength / Dexterity / Intelligence = trunc of the base stats (`+0xC / +0x14 / +0x1C` floats).
  "lmp_points_left" = trunc(75 - (str + dex + int)). "lmp_pers_tall" = `+0x170` (0..100). A "-" is grey (0x828282) when the stat
  <= 15. A "+" is grey when the stat >= 35 or no point is left. The height "-" / "+" are grey at < 1 / > 99. So the creation rule
  is **each stat 15..35, sum 75**. The clicks enforce it too, not only the grey colour [V]: in mode 10,
  `CUnitInfoWin::OnLButtonDown` 0x624790 does nothing on a "-" row when the stat is <= 15, on a "+" row when the stat is >= 35 or
  the three stats already sum to 75, and on the height "-" below 1. Each change writes the stat twice (base and current).
  `OnConfirm` checks the sum.
- mode 0 (equipment tab): "infoitem_25", the armor of 4 body parts (`DrawBodyPartArmor`), and the weapon in hand (`+0x774`; none ->
  blank) with its name, two value lines, "damage_%d" (type < 7) and the "%d-%d" damage. Then Encumbrance =
  trunc(`HeroRecord::TotalWeight`) / trunc(carry capacity). The overload text is red (0xFF) when the weight is more than the
  capacity. One more text line follows.
- other modes: Strength, Dexterity, Intelligence, Health (`UnitStats_MaxHP`), Mana (`MaxMana`), Actions, Experience, Encumbrance
  (CCampScreen2 mode 11 takes the weight from slot 53 `GetCarryWeight`), with the same overload warning. In tab 1 (skills edit)
  the edited rows blink (0.25 s; from an earlier reading).

**`CCampSkillsWin`** 0x624F10 [V] (`CCampSkillsWin::Build`) is the skills / perks pane of tab 1. It has one blit surface with
origin (200,100). The titles are "skills" (0,10), "perks" (0,0xCD) and "perks_av" (200,10), in surface coordinates. Buttons:

| button | row |
|---|---|
| 0 / 1 | learned-list scroll (0x168..0x17C x 0x140 / 0x1E0) |
| 2 / 3 | available-list scroll (0x230..0x244 x 0x7D / 0x1E0) |
| 4 / 5 | Melee / Archery rows (0xD7..0x181 from y 0x87, 15-px rows) |
| 6 | **an empty rect (0,0,0,0): the Backstab row** |
| 7..9 | Elemental / Sense / Astral rows |
| 10 | Science (y 0xA5, the third line) |
| 11..33 | the 23 available-perk rows (0x19F..0x249 x 0x87..0x1E0) |
| 34..43 | the 10 learned-perk rows (0xD7..0x181 x 0x14A..0x1E0) |

So the camp shows Melee, Archery, Science, a blank line, Elemental, Sense, Astral. **Backstab (stats `+0x6CD`) is never shown and
cannot be raised in the camp.** Per party hero, a 0x3C-byte edit record (the `+0x190` vector, `SaveStatsBytes`) keeps the stat
bytes and the spent experience for Cancel.

`RefreshPerks` 0x625880:

- `UnitStats_Recompute(stats, 0)`, owner slot 47.
- The skill rows are the names Melee, Archery, Backstab, Elemental, Sense, Astral (table 0x793BD4) with level = byte
  `stats +0x6CB + i`, then Science = byte `+0x6C8`. The title is the first line of "perk <name>" (or the name).
- The raise cost is `Skill_RaiseCost` 0x527FF0 = trunc(50 * 1.61^((v+1)/5) - 50 * 1.61^(v/5)). The constants g_0x7C547C = 50 and
  g_0x7C5480 = 5 are set at start. The base 1.61 is at 0x73E140.
- Learned perks: for each of the 36 bytes `stats +0x6D3..+0x6F6` with level L >= 1, the record (3 g + L - 1) of the perk table
  g_0x7AF274 (0x44 bytes). Its code `+4`, stripped of a trailing "123", gives the "perk <code>" text. The label is "%s (%s%d)", with
  "perk_level" when L >= 2. The next cost is `Perk_ComputeCost(stats, record 3 g + L)` when L < 3, else 0 (maxed).
- Available perks: every first-level record (step 3) that `UnitStats_CanLearnPerk(stats, g_0x7AF268, record)` accepts, with the
  cost `Perk_ComputeCost`.
- Free experience `+0x18C` = trunc(stats `+0x700` + experience `+4` - spent `+8`).

`RebuildRows` 0x6261A0 draws the three lists. A cost (`FormatNumberKM` 0x626090) is beige when it is <= the free experience, and
grey (0x828282) when not. Skills at level >= 100 show no cost. Each row that looks affordable gets a "+" quad (350..390 or
550..590). It shows 10 learned rows from the scroll position `+0x158` and 23 available rows from `+0x154`.

**`CCampTradeWin`** 0x6270A0 (`CCampTradeWin::Build`; trade1..4) [V]: `Draw` 0x627390 clears the depth in (200,100)-(600,500). It
draws the buy basket as a 4-column grid of 100-px cells from (250,150), and the sell basket from (250,350). Each has two rows, which
is the 8-entry basket limit. It draws a stack count "%d" when `+0x48` > 1 and, unless `+0x160` is set, the unit price from the
owner's slot 54 `GetItemPrice`.

**`CCampRepairWin`** 0x6279E0 (`CCampRepairWin::Build`; repair1..4, 16 slots).

**`CCampSpellConstrWin`** 0x6280C0 (constrspell1..4): `Draw` 0x6284A0 shows a container to deconstruct at (250,300), the blueprint
at (350,300), and the runes in 2 columns x 4 rows from (450,150) (8 cells = the rune limit). With a blueprint it shows two lines
"%s %d (%d)":

- complexity (blueprint `+0x44` + runes `+0x18`) with the best party skill from `GetMagicTotals`;
- mana = trunc(max(blueprint mana, blueprint mana + runes `+0x10`)) with the best mana budget. This is the same max as
  `CSpell +0x40`. Note that `CanDropItem` tests the plain sum.

A pulsing marker (cos 5 t) shows the free rune cells, or the container / blueprint cells when they are empty. Without a blueprint
it shows the two help lines `+0x15C`.

**`CCampItemConstrWin`** 0x628CC0 (`CCampItemConstrWin::Build`; constritem1..4): `Draw` 0x628F80 shows a usable item to
deconstruct at (250,300), the proto figure of the blueprint at (350,250), the spell container at (350,350), and the materials in
2 x 4 cells from (450,150). The pulsing marker marks the material cells still needed (count < i <= proto Components `+0x4C`). Once
the materials are complete it marks the container cell (350,350). It marks the item / blueprint cells (250,300) / (350,250) when
they are empty. It marks nothing while a container is in.

## 5. Party screen, lobby, exchange (multiplayer)

### CCampScreen2: the multiplayer party and hero editor

**CCampScreen2** 0x613EA0 (`CCampScreen2::Build`) is pushed by the main menu button 5. It has three modes, set by `Layout`
0x615D30: 9 slot list, 10 new-hero edit, 11 equip and start. Build does this:

- `Databases_Reload`.
- `PartyStore::LoadAll(g_0x7C82A0, "mp\")` fills the slot list `g_0x7C82A4` with 0x74-byte `PartySlot` records (CParty + name).
- The face lists are the hero prototypes of the 0x60-byte table `g_0x7AF378`, split by the race model mask (`+0xE8`): "unhuma"
  (`+0x1C8`) / "unhufe" (`+0x1D4`). A prototype whose record byte `+0x5C` is set also gets a voice row
  "<lmp_male_voice / lmp_female_voice> <n>" (`+0x1F8 / +0x204`). Both lists are sorted.
- Two `CEditWin` of 10 characters: the slot name (0x22E,0x6E)-(0x2B7,0x7E) and the hero name (0,0x7F)-(200,0x8F).

`Layout` moves the first buttons per mode (tooltips 0x9CA4.. in mode 9, 0x9D6C.. in mode 10, 0x9E34.. in mode 11). It creates the
row buttons again from 9 (mode 9: 10 slot rows (0x6E..0x172 x 0xFA + 0x18 r)).

Buttons [V]:

| mode | button | action |
|---|---|---|
| 9 | 0 | back ("reserved_04" message bar, `LobbySession_ReleaseActiveAndReset`, pop) |
| 9 | 1 | start (`OnStart` 0x6183B0 -> the "lmp_no_pers" box, or `PartyStore::SaveAll` + push CLobbyScreen) |
| 9 | 2 / 3 | hero arrows (held: `+0x1E4` = 1 / 2, camp\move.wav) |
| 9 | 5 | new (slot 52 with the current face, empty name, mode 10) |
| 9 | 6 | rename (`ShowSlotDetails`: the slot name edit). Enter stores "<label before '|'> | <new text>" (or the label alone when the text is empty) into the party name and calls `PartySlot::SaveToFile`. Esc cancels |
| 9 | 7 | delete ("lmp_deletepers" box -> 0x10001 `DeleteSlot`) |
| 9 | 8 | redress (pushes a CCampScreen with `+0x194` = 1, so its leave button only pops) |
| 9 | 9..0x12 | slot rows (save\select.wav, `SelectSlot`) |
| 10 | 0 | cancel (mode 9) |
| 10 | 1 | `OnConfirm` 0x6186F0 (needs str + dex + int = 75 and a name) |
| 10 | 2 / 3 | face arrows |
| 10 | 4 | reset the hero: slot 52 again, the six stat floats `+0x2C..+0x40` (str / dex / int, base and current) = 25.0, complection `+0x72C` = 0.7, empty name |
| 10 | 9..0x13 | voice rows (record `+0x18` = the voice prototype; `LoadSlotSounds` plays a sample) |
| 11 | 0 | back to mode 10 (skill edits discarded, the name put back into the edit) |
| 11 | 1 | `StartGame` 0x617A50: removes the spells the hero cannot cast, copies the voice set, `PartySlot::SaveToFile` |
| 11 | 4 | undo (skill edits discarded; the first weapon / quick item / spell selected again in the bars) |

Keys (`OnKeyDown` 0x618A10): Enter = start / confirm / StartGame, by mode. Esc = button 0 of the mode. Up / Down / PgUp / PgDn
(10 rows; 11 for voices) move the slot or voice selection.

`Draw` 0x6159E0 renders the preview hero `+0x1A0` with `UIUnitPreview::Render` at x = 555 (400 in mode 10). The face bars draw
their faces with `UIUnitPreview::DrawFaceFigure` 0x5ED7B0. It compares the race mask `+0xE8` exactly with "unhuma" / "unhufe" ->
"infa%sme%dface", else "face%s%02d".

Slots [V]: 42 `SetEquipped`, 43 `GetSpellCost`, 47 `CommitUnit`, 51 `GetHeroRecords`, 52 `RebuildHeroSlots`, 53
`HeroRecord::GetCarryWeight`.

### CLobbyScreen: the server list

**CLobbyScreen** 0x61B2C0 (`CLobbyScreen::Build`) [V] reads `config\addrbook.ini` (`Archive_Open`, `NetServerRecords_Serialize`)
into `NetClient::SetServerList`, and calls `LobbyServer_Create`. Buttons:

- 0 join (`JoinSelected` 0x61CCE0). Row 0 = host, with `Lobby_StartServerOrClient(name, players, allod, password, showFull)`. A
  password row -> box 0x50000 -> `Lobby_BeginConnectFromAddress`. A wrong protocol -> "lmp_wrong_protocol".
- 1 back (`AddrBook_Save` 0x61D1C0 writes the ini; close 0x1000001).
- 2 direct connect (box 0x30000 / 0x40000: `NetAddress::FromString` + `NetClient::OnServerFound`).
- 3 delete server, 4 show-full toggle, 5 password box, 6..9 column sort, 10..13 allod tabs, 14.. rows (0x34-byte server records).

`Update` 0x61C430 polls `NetClient::TickDiscovery` every 0.5 s. On a failed connect it shows lmp_server_full /
lmp_you_are_banned / lmp_wrong_password / lmp_cannot_connect. `CConnectProgressWin` 0x61E2F0 (a CMessageBox with a TcpStream and a
progress quad) closes when `LobbyClient::OnServerInfoPacket` is done.

More Build details [V]:

- The player name edit `+0x194` (letters / digits, 10 characters, disabled) shows the name of the client party's first hero. The
  name is cut before '|' (the slot tag of CCampScreen2), cut to at most 10 characters and trimmed.
- The host's player count is the `CHScrollBar` `+0x190` (0x1C2,0xC4)-(0x28A,0xCE) with range 5 (= 1..6 players, `+0x198` = 6).
- A dword of the loaded address book is replaced by `GetTickCount() ^ ISAAC` when it is 0, before `NetClient::SetServerList`.
  It is this install's **master-server request id** (`NetClient +0x25B8`) [V]:
  - The client sends it as its 4-byte master request (`CLobbyScreen::StartConnect`).
  - `JoinSelected` passes it to `Lobby_StartServerOrClient`, which stores it as `LobbyServer +0x25FC masterRequestId`. A host puts
    it in the server record that it sends to the master (0x41AA10, `LobbyServer::SendMasterHeartbeat`). The host accepts the
    master's type-0xFF reply (its public address) only with the same id (`LobbyServer::OnMasterPacket` 0x41ACA0).
  - The id is made once and kept in addrbook.ini. The file is written only when a game is hosted [V live]. `CLobbyScreen::Build`
    replaces a 0 **only when the file exists**. With no file nothing is generated, and the first hosted game writes id 0. The next
    run finds that 0 and generates the id (rig: 0x7FA1371D, also in `LobbyServer +0x25FC`). The next hosting saves it. After that
    the id is stable (identical bytes after a hosted session, checked live).
- 22 texts "lmp_connection_%d" and 4 "lmp_allod_name_%d".

`LayoutLobby` 0x61D780 draws the table from `+0x188` (rows of 0x18 px):

- Row 0 = "host a game". The other rows show the name, the players "%d/%d", the allod (or "?" when record `+0x24` == 4) and the
  ping right-aligned. The colour comes from record `+0x2C`: 1 gold 0x31B3FF, 2 0x31E3EE, else beige.
- The selected row (marker quad at x 239) fills the detail panel. Row 0 shows the host settings (players "%s %d", the 4 allods, two
  option texts). A server shows its name, the players "%s %d / %d", the allod, the wrapped description, the address
  (`NetAddress::ToStringDefault`) and the ping.
- The sort arrows follow `+0x258`. The separators are drawn with `CDC::LineTo`.

### CExchangeScreen: the item exchange

**CExchangeScreen** 0x62C250 (`CExchangeScreen::Build`, screen id 9) [V; the protocol is in net-transport.md 4.7]:

- figure "campinfo";
- buttons 0 accept (0xC,0x1C2)-(0x34,0x1EA), 1 retract (0x94..0xBC), 2 leave (0x2E4,0x1CC)-(0x30C,0x1EA) (tips 0xA028 / 0xA029 /
  0xA02B);
- quads 0 / 1 = the accept / retract art, 2 = a hidden frame, 3 = the leave art (scale 0.5);
- `+0x190` = a fresh scratch `CParty`. `+0x198` = our own offer = `LobbyClient +0x2620` (cleared). `+0x194` = the remote offer =
  `LobbyClient +0x2690`;
- children: `UIItemInfoWin` `+0x164` (600,100); the party inventory `CCampBar2` `+0x19C` (mode 0, kind 1); a `CCampFaceBar`
  `+0x1A0`; a `CCampTradeWin` `+0x1A4` (kind 5) whose top grid (250,150) shows the **remote** offer and whose bottom grid
  (250,350) shows **ours**; the money `CEditWin` `+0x1A8` (0,0x15E)-(200,0x16E) (mask 1 = **digits only**, 9 characters, text
  0xFFFFFF, caret 0x31B3FF); and 4 text surfaces.

`Draw` 0x62C9C0:

- "xch_current_money" "%s %d" (the party money) and "xch_accept"; "xch_money_offer".
- When the partner record exists and is live (bit 31 of `+4` clear): "xch_money_remote" with its money "%d", and
  "xch_remote_header" with "xch_remote_ok" (partner `+0x1C` confirmed) or "xch_remote_cancel".
- Once we have confirmed, the accept art shrinks to 0.5 and the retract art grows to 1.0 (the reverse before).
- The hovered item of the party bar or of an offer grid goes to the info window.

`Update` 0x62C930: while the pair record `LobbyClient +0x2618` lives, a changed money edit sets our offer `+0x50` = atol(text), and
`FillParty` uploads it again. When the pair vanishes, our offer goes back to the party, then `Game_SendEnterWorld`.

Click (`CExchangeScreen::OnLButtonDown` 0x62CF70):

- **accept** only when our record is live and not yet confirmed and **the money we offer <= our party money** (`+0x198 +0x50` <=
  party `+0x50`; the partner's money is not checked here). Then buy.wav and `ConfirmPair`. cancel.wav is played after it in every
  case.
- retract only when we have confirmed (`RetractExchange`).
- leave = transit.wav and `ReleaseExchangeRecord`.

Item click (`CExchangeScreen::OnItemClick` 0x62D100, slot 42). Every drop is allowed by slot 43 (`CExchangeScreen::CanDropItem_Ret1`
0x62D200). Kind 1 moves the item from the party to our offer (basket limit 8 entries, `Party_TransferItem` count 8). Kind 5 takes
one item of our offer back. Both upload the offer again (`FillParty`).

`Exchange(a, b, c)` 0x62D210 is slot 37. It is reached through `CInterface::OnLobbyRef` 0x5F8310 from the confirmed-pair update
handler `LobbyClient::OnExchangePairUpdated` 0x41F270. It calls `CParty::ReleaseItems` on the client party and moves every item of
c and then of a into it. The party money = a.money - b.money + c.money. Then `Game_SendEnterWorld` [V].

Which party is which [V, machine code]:

- When we confirm, `LobbyClient::ConfirmPair` 0x41E0A0 (from `OnLButtonDown`, argument `Game_GetClientParty()`) stores a node in
  the list `+0x2614`: `+0x10` = our offer `+0x2620`, `+0x80` = the partner's offer `+0x2690`, `+0xF0` = a copy of our party.
- The confirmed-pair handler 0x41F270 (a `LobbyClient` method) finds that node by the two ids of the pair and calls
  `OnLobbyRef(node +0x80, node +0x10, node +0xF0)`.
- So **a = the partner's offer, b = our offer, c = our party**. We keep our party's items and receive the items the partner
  offered. The money becomes ours - what we offered + what the partner offered.

## 6. Main menu, esc menu, boxes, credits, intro

| Screen | Build / buttons [V] |
|---|---|
| CMainMenu 0x6326B0 (`CMainMenu::OnOpen`, id 2) | `Databases_Reload`. The version text (`CMainMenu::DrawVersion` 0x6335E0, "version_name" + build). 6 buttons from the rect table g_0x7C80A8 (`CMainMenu::OnLButtonDown` 0x632D70; every button plays menu\ok.wav except quit): **0 new game** -> CDifficultyBox (base 0x20000). 0x20001 = `Databases_Reload`, Movies\Intro.bik and the new-game start (`SessionRequest::Clear` 0x5816C0). **1 load** -> CSaveLoadWin(load, no slide). **2 quit** -> Movies\Exit.bik + `App_PostQuit`. **3 options** (`+0x3F5` = 0, no slide). **4 credits**: `Game_StopAllSounds`, the menu's text surfaces are cleared, and CCreditsScreen "Titles" is pushed without the fade. **5 multiplayer** -> the "reserved_04" message bar, `Game_SetServerPaused(1)`, CCampScreen2 (0x220). Camera "MainMenu.cam". Hovering animates the menu figure (stone.wav, `CMainMenu::OnMouseMove` 0x633400). Esc = the quit box (0x10001 = quit) |
| CEscMenu 0x62AB20 (`CEscMenu::Build`) | Figure "escMenu00" / "escMenu00labels" at (400,700), depth 4.8, tilted by g_0x7C7FB0. 5 buttons (g_0x7C80A8): 0 save -> CSaveLoadWin(save, slide) (not in a lobby), 1 load, 2 continue (close), 3 quit -> box "quit" (0x10001 = `LobbySession_ReleaseActive2`), 4 options -> COptionsScreen(slide). Hover plays stone.wav and switches the figure animation 2..6 (`CEscMenu::OnMouseMove` 0x62AD10). 0x100001 / 0x110001 from a child also close the menu (`CEscMenu::OnCommand` 0x62ACC0) |
| CDifficultyBox 0x6337B0 | [V] A CMessageBox (0x184; ctor args: title "option_difficulty", empty text, base 0x20000, flags 3). Its own Build lays out: the title; the first paragraph of the text "tip option_difficulty" (`OpenText` + `ReadUntilHash`, right-trimmed); the two choices "difficulty_easy" / "difficulty_hard", centred one under the other (rows of 0x18 px, buttons 2 / 3 over them, marker quads 0 / 1); the panel 200..600, vertically centred on the 0x226-px text block; OK (0x107..0x151) / Cancel (0x1CF..0x219) buttons 0 / 1 (tips 0xC3B4 / 0xC3B5). The choice `+0x180` starts at **0 = hard** (the hard row is marked). Button 2 = easy (1), 3 = hard (0). OK (`CDifficultyBox::OnLButtonDown` 0x633DD0) writes **g_0x79BEC0 = choice (1 easy, 0 hard**, the same order as the options list "difficulty_hard" / "difficulty_easy"), plays ok.wav and closes with 0x20001. Cancel closes with 0x20002. Enter / Esc do the same (0x633EC0) |
| CMessageBox 0x634650 | Arguments (ui, titleKey, textKey, base, flags, align). Flags: 1 OK, 2 Cancel, 4 edit, 0x10 align. `Build` 0x634790 [V]: blit surface (200,0x32)-(600,500). The text font is 2, or 1 for the fatal box (base -0x10000). The block (title + text or edit + 0x3C) is centred vertically in 0x226 px. The title is golden 0x31B3FF and centred. The text is beige 0xA7D7E4 with `align | 0x10`. Flag 4 replaces the text line by a `CEditWin` (0xD7,y)-(0x249,y + line height) with **mask 0xF (any character), 50 characters** and the text font. The edit starts with the caller's char buffer `+0x17C`. A dark panel (200..600) and a border. Buttons: with flags 1 and 2, OK (0x107,y+0x1A)-(0x151,y+0x4A) + Cancel (0x1CF..0x219). With 1 alone, OK (0x16B..0x1B5). With 2 alone, an empty button 0 + Cancel at (0x16B..0x1B5), so Cancel stays index 1. OK (`CMessageBox::OnLButtonDown` 0x634D20, or Enter): base -0x10000 plays Exit.bik and quits. Flag 4 copies (strcpy) the edit text into the caller's buffer. The two lobby callers pass `CLobbyScreen +0x1A0`, a 0x9C-byte char buffer, so 50 characters fit. The box closes with base \| (button + 1). Esc = Cancel |
| CCreditsScreen 0x62B7D0 (`CCreditsScreen::Build`, id 8) | [V] The name `+0x1D4` is "Crdt" (screen id 8, the end of the campaign, `+0x1F4` = 0) or "Titles" (main menu button 4, `+0x1F4` = 1). **Build:** at the end of the game only, `CSoundManager::StopAll` and the music stops. `Movies_PlayIniList("<name>fin")` (the movie.ini section played before). **Font smoothing is saved in `+0x16C` and switched off** (SPI 0x4A / 0x4B = SPI_GET / SETFONTSMOOTHING; `OnClose` 0x62BD00 restores it). The archive `<root>outro.res` (`CMappedResource` `+0x170`) entry "credits.scr" is parsed line by line (space separated): "[#scroll] <seconds or speed> <rtf entry> [title]" -> 0x18-byte nodes of the list `+0x1C8` (`+8` scroll flag, `+0xC` float, `+0x10` title, `+0x14` rtf entry). Vanilla holds one line, "#scroll 25 outro.rtf". A `CRichEditSurface` (10,0x96)-(0x316,0x1C2) `+0x164` and a title surface (10,0x6E)-(0x316,0x8C) `+0x168`, both hidden. From the main menu: `Game_SetServerPaused(0)`. The render globals `+0x14` are saved in `+0x1F8` and zeroed. The background video is `Movies\<name>.bik` (`CBinkVideo` `+0x1D8`, no sound). **`Draw` 0x62BD80:** when the timer `+0x1CC` has passed and the scroller is idle, the next node is streamed in (`StreamInFromResource`). A plain node is a still page, shown for `+0xC` seconds. A `#scroll` node scrolls up from the bottom at the speed `+0xC` (`CRichEditSurface::Start(speed, 1)`), with its title drawn above (font 2, 0xFEFEFE). After the last node and the end of the Bink: `Movies_PlayIniList("<name>fout")`, then either a pop (main menu) or `LobbySession_ReleaseActive2` (back to the main menu after the campaign). A click / Esc / Space skips in the same way |
| CIntroScreen 0x602050.. | Plays Movies\<name>.bik or the autoplay.apl camera flights (clip list `+0x1A3`, .cam files, "Can't find camera file %s"). Esc ends. Space = the next clip |

## 7. Save / load (CSaveLoadWin 0x741388, 0x194 bytes)

The callers construct the window inline: CEscMenu (`CEscMenu::OnLButtonDown` 0x62AE90), CMainMenu (0x632D70), and the command
0x20001 of DialogScreen / CBattleHud. `+0x178` = save mode, `+0x179` = slide in (in game). The files are
`<saves root>\saves\<folder>\info.sav` and `shot.sav`. `Game_SaveToSlot_Wrap(folder)` (not on this page) writes the game state
itself [V].

| Build 0x653DD0 [V] | |
|---|---|
| buttons | 0 load / save (0xA3,0x20E)-(0xED,0x23E) (tips 0xEAC5 / 0xEAC4), 1 cancel (0x233..0x27D, 0xEAC7), 2 delete (0x16B..0x1B5, 0xEAC6), 3..18 = 16 slot rows (0x6C..0x172 x 0x6C + 0x18 r) |
| quads | 0 / 1 / 2 button art, 3 the screenshot (410,100)-(700,320), 4 cursor; frames list / shot / details |
| controls | `+0x180` CScrollBar (0x6C,0x6C)-(0x180,0x1EC); figure "escMenu00" parts load + loadlabel / save + savelabel |
| list | `ScanSaves` 0x655D40 [V, read with the machine code]: every `saves\save*` directory -> a 0x44-byte `SaveSlotRecord` (label, folder, CTime, gtime, zone title, map; `+0x40` error = no info.sav, "Error Save"), sorted newest first. The version gates read the stream's own version field (0x656063 / 0x656089: `cmp [stream + 8], 1 / 2`; time when > 1, label when > 2). The folder number is a separate local (0x656128). An empty label gets `MakeLabel`. Save mode inserts a new slot 0 "save<n+1>" with the live screenshot (the `CInterface +0x5C` thumbnail). n = the largest `atol(folder.Mid(4))` of the folders with names longer than 4 characters (a separate variable, not the info.sav version). The new slot holds "gtime", the client map, that map's zone record `+4` as the title, and a `MakeLabel` label. The scroll range = slots - 16 when there are more than 16 |
| layout [V] | quads 0 / 1 / 2 = the button art (163..237 / 563..637 / 363..437 x 526..574). 3 = the screenshot (410,100)-(700,320) with UVs (0,256)-(256,64) (192 rows, flipped). 4 = the row cursor (`RefreshSaveList` moves it to (239, 0x78 + 0x18 r)). Frames: list (95,95)-(395,505), shot (405,95)-(705,325), details (405,335)-(705,505). Figure "escMenu00" parts "load" + "loadlabel" or "save" + "savelabel" at (400,700), depth 4.8. Load mode selects slot 0 (or -1 when there are no saves). Save mode selects slot 0 and copies its label into the edit string. The tutorial is shown only when the window does not slide in |

**`info.sav`** [V] = `Stream_WriteHeader(0x111, version 3)` (magic 0x111), float gtime, string zone title, string map name, u32
time_t (v >= 2), string label (v >= 3). It is written by `SaveSlotRecord::Serialize` 0x6539C0. `ScanSaves` reads it with the
version gates.

**`shot.sav`** = 0x18000 bytes = 256 x 192 pixels of 16 bits. `QuickSave` 0x6570E0 makes it with
`CUIBlitSurface::StretchTo(256,192)`. `DoSave` 0x655550 uses the live figure `+0x184`. `UpdateSaveScreenshot` 0x656E10 reads it back
into the scratch figure ("Can't lock surface." is fatal).

| Action | Flow [V] |
|---|---|
| select | A row click / Up / Down / PgUp / PgDn (16) -> `+0x170`. The label is copied into the edit string `+0x188`. The list and the shot are refreshed (`ClampSelection` 0x655430) |
| type a name (save mode) | `OnChar` 0x655050: a normal slot (not saveq / savea / saveb; `IsSpecialSlot` 0x657820) starts editing (`+0x18C`, the text is cleared). The name is < 60 characters and < 0xB2 px wide (font 1). Backspace / Delete / Home / End / Left / Right are in `OnKeyDown` 0x6548A0 |
| confirm | Button 0 / Enter / double click -> `OnConfirm` 0x655290. Save: slot 0 -> `DoSave`; another slot -> box "overwrite" (0x20001 -> `DoSave`). Load -> `OnLoad` 0x655A10: `ShowMessageBar("notify_loading")`, `Game_StopAllSounds`, `SessionRequest::SetLoadSave(g_0x7AFE20, folder, 0)` 0x5816D0 (kind 2). The session loop does the load |
| DoSave 0x655550 | Free space check (`Disk_GetFreeBytes` vs `SavesCurrent_ScanSize`; else box "no_disc_space" 0x30001 -> close 0x100002). `ShowMessageBar("notify_saving")`, `Game_SaveToSlot_Wrap(folder)`, cursor frame 3. Record label = `+0x188` (slot 0 not edited = empty -> MakeLabel), time = now. Then info.sav, shot.sav, and close with 0x100002. Details [V]: the free-space test is skipped when `Disk_GetFreeBytes` returns 0. A refusal only pushes the box (base 0x30000, OK) and returns. The game state goes to the folder of the **selected** slot. But the info.sav written is always **record 0**: the new-slot record that ScanSaves filled with the current gtime / zone title / map. Its label becomes the edited name, else the old label of the overwritten slot, else (slot 0 not edited) empty. So overwriting keeps the old name and stores the details of the current game. shot.sav = the live figure `+0x184`, locked under g_0x7AEE78 (0x18000 bytes). A lock failure closes with 0x100002 without the shot |
| delete | Button 2 -> delete.wav + box "delete" (0x10001 -> `DeleteSelectedSave` 0x655B20: `saves\<folder>\*.*` DeleteFileA + RemoveDirectoryA, then a new scan). Refused for the new slot |
| cancel | Esc / button 1 -> close 0x100001 |

**Quick and auto saves** [V]: `CSaveLoadWin::QuickSave(folder, renderFrame)` 0x6570E0 is static (ecx = the folder name).

- "saveq" comes from the quicksave key (action 0x35; HUD, dialog and world map).
- "savea" comes from `CBattleHud::OnZoneEnter` 0x6360F0 when the option autosave g_0x79BE7C is on.
- "saveb" comes from `CWorldMapScreen::Build`.
- The labels are "save_quick" / "save_auto_enter" / "save_auto_exit" / the zone title (`SaveSlotRecord::MakeLabel` 0x653A50). The
  zone title is the first line of "zone <map>", or "save_camp".
- `SaveGame_BeginLoad(folder)` 0x6575B0 is the quickload key: `_access` the directory, "notify_loading",
  `SessionRequest::SetLoadSave`. Not in lobby games.

`QuickSave` in detail [V]:

1. It does nothing in a lobby.
2. It **silently skips the save** when the disk has less free space than the saves need (no box).
3. Otherwise it renders a frame first when asked, copies the 800x600 back buffer and shows the busy cursor.
4. g_0x7C7DB0 (`CInterface +0x60`) = `Game_IsServerPaused()`, "notify_saving", `Game_SaveToSlot_Wrap(folder)`.
5. Then info.sav: header 0x111 v3, "gtime", zone record `+4` of the client map as the title, the map name, now, and an **empty
   label**. So the list shows the `MakeLabel` text.
6. shot.sav = the frame `StretchTo(256, 192)` (0x18000 bytes).

`OnKeyDown` 0x6548A0 [V]:

- Enter = `OnConfirm`. Esc = cancel.wav + close 0x100001. PgUp / PgDn -+16, Up / Down -+1 (save\select.wav, `ClampSelection`).
- The other keys work only in save mode. On a normal slot that is not edited yet, Backspace / Delete start editing with an
  **empty** name, and Home / End / Left / Right start editing with the slot's label. Backspace removes the character before the
  caret, Delete the one at the caret. Home / End / Left / Right move the caret. Then `RefreshSaveList`.

`RefreshSaveList` 0x6567A0 draws 16 rows from the scroll position:

- the label at (0xC,0xB)-(0xBE,0x20) + 0x18 r. While editing, the selected row shows the edit text, with a golden caret line unless
  the slot is saveq / savea / saveb;
- the time "%d/%m, %H:%M" (not for the new slot);
- for a valid selected slot: the allod name, the zone title, "save_day" "%s  %d,  %d:%02d" and the folder name.

## 8. The world map (CWorldMapScreen 0x740B3C, screen id 4)

### Build

`Build` 0x62D350 [V]:

1. The current zone (`MapZoneRecords_FindByName(g_0x79BF00, client map)`) -> its allod record (`MapAllodRecords_FindByName`) ->
   the textures "Map<allod>", "Sys<allod>", "MapG<allod>", "saveload", and a 256x256 render target.
2. The allod title (the first line of "allod <id>", `+0x17C`) and the `map.txt` position of the current zone `+0x180`.
   `MapTxt_LoadZonePosition` 0x630E00 reads section `#zone <id>`, then `#position` "x y z" ints. `MapTxt_LoadQuestPosition`
   0x630CC0 reads section `#quest <id>`, first line "x y z".
3. The map lies in 3D: quaternion `+0x1EC` = 144 deg (2.513 rad) about x, centre (400,280), scale 10. Every point is projected as
   rot(p) + ((cx * 0.0025 - 1) * 0.4816 * s, (cy * 0.0025 - 0.75) * 0.4816 * s, s). Quads 0 / 1 = the current-zone marker (a copy
   at 0.8 scale at z + 2). Quad 2 = the map.
4. Three entry tables:
   - **zone entries** (0x10 bytes, `+0x190`, count `+0x164`): **every** zone of the allod's list whose record `+0x28` kind is 0
     ("game") and whose record `+0x10` string is not empty. `+0` = trunc(`z.<zone>`) (0 = unknown: it cannot be hovered or
     clicked), `+4` = linked row or -1, `+8` = name, `+0xC` = title (the first line of "zone <id>"). One quad each. The value of
     `z.` is stored, not used as a filter.
   - **quest markers** (0x18 bytes, `+0x1B8`, count `+0x168`): per zone entry, every variable of `q.<zone>` equal to 1.0 with 3
     dot parts (`Game_CollectNamedFloats` 0x578B70 = `StringFloatMap_CollectPrefix`). `+0` = zone entry index, `+4` = the
     `#quest <id>` position, `+0x10` = quest id, `+0x14` = quest title. A quad at 0.3 scale.
   - **zone rows** (0x18 bytes, `+0x1A4`, count `+0x16C`): per zone entry, every exit (record `+0x4C` data, `+0x50` count, 0x3C
     each) whose target zone is of kind 2 ("brief"), has a non-empty `+0x10` and has `z.<target>` == 2.0. `+0` = entry index, `+4`
     = the `#zone` position, `+0x10` = name, `+0x14` = title. A quad at 0.3 scale and a button (index 3 + row) at its projected
     rectangle. When the state of the source entry is 2, its `+4` links to the row.
5. Three cloud-layer quads (700..100 x 0..600, colours 0xA08200C8 / 0xF0B400FF / 0x4BFFFFFF, heights -0.5 / 0.7 / 2). The render
   globals `+0x14` = 0xFF3C005A.
6. The picking surface `+0x210` (built 400x300, rect 800x600) and a hidden hover panel (400,0x14)-(0x30C,300).
7. The time panel (20,20)-(170,70), font 2, 0xA7D7E4. Line 1 = the allod title. Line 2 = "save_day" "%s  %d,  %d:%02d" from
   "gtime", in game hours: m = trunc(gtime * 60) (fmul 60.0 at 0x62E750), day = m / 1440, hour = (m mod 1440) / 60, minute = m
   mod 60.
8. The camp button art (hidden when `i.nocamp` == 1, `+0x27C`) and the two rotate arrows.
9. The ambient light of the selected entry `+0x280`: ingos (0.371, 0.508, 0.625), suslanger (0.391, 0.195, 0.086), else (0, 1, 0).
   `+0x278` = 1 on gipat.
10. `Game_SetRain(0, 0)` (rain off), the music stops, `FlameNoise` 256 `+0x214`, the 18 colour stages (`ApplyFadeColor`), the
    wind.wav loop `+0x290`.
11. **Autosave "saveb"** (`QuickSave`) runs only when all of these hold: the screen is built live (not restored from the UI
    stream g_0x7AFDF8 on a load); the client mode (connection `+0x1C +0x104`) is not 5, so the player is not coming back from the
    camp [V: only `OnMsg07_GameMode` writes it, and it echoes the mode of the last `0x04` leave; `Game_SendLeave(5)` is only the
    camp]; and the option autosave g_0x79BE7C is on.
12. The tutorial.

`Redraw` 0x630670 renders the picking surface. Zone entry i is drawn flat in grey 0x18 + 0x10 i, so bits 4..7 of a pixel, minus 1,
give the entry. So **at most 15 zone entries per allod can be picked**: the 16th colour wraps to an invalid id [V].

### Input

Input [V]:

- Buttons 0 / 1 rotate while held (`+0x174` = -1 / +1, move.wav). `Update` 0x62F050 turns the map by pi/4 rad per second (fmod
  2 pi).
- A right drag rotates by dx / 300 rad (`OnMouseMove` 0x630010, which also prints "x:y" to a debug stream).
- Button 2 camp = transit.wav + `World_SetConstrCurrent(0)` + `Game_SendLeave(5)`, unless `i.nocamp` == 1.
- `OnMouseMove`: the hovered zone row button, or the picked zone entry (on gipat redirected to its linked row) ->
  `SelectEntry` 0x630860, and zone.wav when the name changes. The panel shows the title and, for a zone entry, the titles of its
  quest markers (one 20-px line each; the frame grows to fit). An entry with state 0 shows nothing.
- `OnLButtonDown` 0x62F950 (globalmap ok.wav):
  - A picked zone entry with state != 0 that is not linked (any allod but gipat, or no row): `LoadZonePoints(current zone)` for
    that zone name (`+0x1D8`), then push **CQuestLogWin** `SetCaption(name, +0x1E0 travel-time map, globalMapMode 1, allowTravel
    0)`. The player picks the entrance there, and its OK travels (section 9).
  - A linked entry (gipat) or a zone row button (3..): `LoadZonePoints`. Only when a path exists (`+0x1DC`):
    `World_AddGameTime(time of entrance 0 in the map)` + `Game_SendString(zone name, 0)` (the travel order, entrance 0).
    `IsZoneAllowed_Ret1` 0x6316A0 always allows.
- Esc = CEscMenu. 0x35 / 0x36 = quick save / load. The tutorial key is "global_map" / "global_map_nocamp"
  (`CWorldMapScreen::GetTutorialKey` 0x62EE70).

### Travel path search

`LoadZonePoints` 0x6312C0 (zone record) is a depth-first search over the zone exits, starting from the current zone:

- An exit whose target is the destination sets `+0x1DC` = 1. It stores the travel time, keyed by the entrance index of the exit
  (`+0x2C`). The time is -1 when the destination is a direct neighbour, else the sum of the exit `+0` times of the hops before the
  last one. The smaller value is kept.
- A target that is already on the path stack `+0x1C8` is skipped.
- The search passes **through** a zone of kind 0 only when `z.<zone>` == 2, through kind 1 ("edge") when `z.` != 1, and through
  kind 2 ("brief") when `z.` != 0. The destination itself may be passed once (flag `+0x1DD`).
- `World_AddGameTime` ignores negative deltas [I: its purpose says delta >= 0]. So a direct neighbour costs no time.

## 9. The quest log / travel window (CQuestLogWin 0x7411BC, 0x1F0 bytes)

### Three uses

One window has three uses. `SetCaption` 0x64BE40 (name, travelTimes, globalMapMode, allowTravel) picks the use [V]:

- the in-zone quest log: keyboard action 4 "obj" from the HUD / dialog. This is mission mode. Travel is allowed only when
  `q.<zone>.<x>` names the zone.
- the "pass time / travel" dialog of the clock strip (`CHudClockStrip::OpenTimeDialog` 0x648F10).
- the world-map quest view: global-map mode, with the travel-time map `+0x178`.

### Build

Build 0x64BE80 [V]:

- the scroll bar `+0x1BC` (quests, step 3) and a CTextListWin (0x3C,0xBE)-(0x180,0x1FE) for the objectives;
- art "saveload" + "cross";
- quads: 0 OK art (163..237 global / 363..437 mission), 1 cancel art (global only), 2 cursor, 3 map picture, 14 / 15 prev / next map
  arrows, 16..20 quest state markers;
- buttons: 0 OK (0xA3..0xED global / 0x16B..0x1B5), 1 cancel (0x233..0x27D), 2 / 3 prev / next map (0x19E..0x1BB / 0x2CD..0x2EA x
  0x180..0x194), 4..8 quest rows (0x3C..0x168 x 0x1E + 0x18 i), 9.. exit arrows;
- it saves render state 0x18 in `+0x1EC` and sets it to 1, and loads "obj_0..2" into `+0x1D8`;
- the panels: quest list (50,20)-(390,160), objectives (50,180)-(390,520), map (410,20)-(750,360), zone text (410,380)-(750,520),
  button strip (285,541)-(515,579);
- tips: OK `tip 80102` (mission) / `tip 80100` (global map); cancel `tip 80101` only in global-map mode (its art is hidden in
  mission mode); quest rows `tip 80111`.

Without the 4th SetCaption flag (`+0x17C`, called allowTravel) the window shows the caption map only (`ShowMap(caption)`). With the
flag, the **map list** `+0x164` is every zone that has an **open quest**:

- each 3-part variable `q.<zone>.<quest>` == 1.0 whose zone record exists and lies in the allod of the caption zone (record `+4`
  equal; any allod in a lobby). Each zone is listed once. The prefix read is "q.".
- When none matches, the zone of the quest named in `CInterface +0xAC` (the last quest message) is used. When there is still none,
  the window closes.
- The map shown first is that last-message zone (else entry 0). The prev / next arrows (tips 80200 / 80201) appear when there is
  more than one map.

So the obj key of the dialog screen browses every zone of the allod with an open quest. The obj key of the HUD (flag 0) shows only
the current zone.

### ShowMap

`ShowMap` 0x64CC10 [V]:

1. It drops the per-map textures / quads / buttons beyond the fixed 2 / 0x15 / 9. When the zone record is missing, the window
   closes.
2. The map picture is the figure of zone record `+0x14` on quad 3, centred at (580,190), **300 px for the larger side**. The
   half-sizes are 150 * w / max and 150 * h / max of the sector counts `+0x20 / +0x24`. The UVs are cropped to match.
3. Every zone exit of the record (`+0x4C`, 0x3C bytes: rect `+4..+0x10`, target `+0x28`) becomes a 0x1C-byte entry `+0x188`.
   Exits with the target "none" are skipped, but the exit index keeps counting them. The entry:
   - `+4` = exit index; `+0xC / +0x10` = rect centre; `+8` = time;
   - enabled `+0` = (with travel times `+0x178`) a time is stored for that exit index; else `z.<target>` != 1.0;
   - screen position `+0x14 / +0x18` = 580 + (cx - W/2) * 300 / max(W, H), 190 - (cy - H/2) * 300 / max (W, H = sectors * 32 m);
   - an arrow quad (UV 240..254) that points to the nearer map edge. When |dx| <= |dy|: up = no turn, down = turned pi. Else
     +-pi/2 by g_0x7C8170;
   - a button 10 px outwards (tip `tip 80110`).
4. **Only with travel times**, the exit with the smallest time is selected in advance (`SelectExit` 0x64E990, 1.2x scale).
   Otherwise nothing is selected. In global-map mode with no reachable exit, the OK art and tooltip are removed.
5. Quests = every 3-part `q.<map>.<id>` != 0, sorted by id. The selected quest is the id equal to `g_0x7C8178` (the last viewed,
   global) without the map-list flag, or the id equal to `CInterface +0xAC` with it. `g_0x7C8178` = the selection (cleared when the
   map has no quest). The scroll range = count - 5.
6. The "zone <map>" title (golden, (0,5)-(0x154,0x19)) and description (beige, (10,0x19)-(0x14A,0x8C)) go on surface [1].

`DrawQuestList` 0x64D9B0 shows 5 rows. The title is the first line of "quest <id>". The marker quad is coloured by `q.<map>.<id>`
(2 done, 3 failed).

### FillObjectives

`FillObjectives` 0x64DC60 [V] runs only when the selection changed:

1. `g_0x7C8178` = id.
2. From the text "quest <id>": the description after the title (`SkipToSectionEnd` + `ReadUntilHash`), as
   `"\aC<E4 D7 A7>" <description> "\n "`.
3. From the quest record `g_0x7C87B4[id]`, in white `"\aC<FF FF FF> "`: the lines "obj_cost_exp %d" (exp `+0xC` > 0, trunc) and
   "obj_cost_money %d" (money **`+0x14`** > 0).
4. Then the sections of the same text up to the next `#quest`. Every `#subobj <n>` whose `q.<map>.<id>.<n>` (trunc) != 0 adds:
   its first line in golden, " ", a state (value 2: green `\aC<74 DC 01>` "obj_completed"; 3: red `\aC<FF 60 48>` "obj_failed";
   other values: nothing), "\n \n", its text in beige, and "\n \n".
5. `CTextListWin::SetText`.
6. The quest markers of the `map.txt` section `#quest <id>` (first line = "x y x y ..." ints, `LoadQuestMarkers` 0x64EA80; in a
   lobby: the quest record `+0x20..+0x24`). They become 20 x 20 quads (texture 1) and buttons (tip `tip 80112`), at the same map
   projection.

### Input

Input [V]:

- OK (button 0 / Enter; `CQuestLogWin::OnLButtonDown` 0x64E330 / `OnKeyDown` 0x64E5A0): in global-map mode with an exit selected,
  `World_AddGameTime(hours)` + `Game_SendString(map, exitIndex)` = travel. Otherwise the window closes.
- Esc closes. The obj key closes in mission mode.
- Up / Down / PgUp / PgDn move the quest selection (select.wav, `ClampSelection` 0x64E8B0).
- `Update` 0x64E760 pulses the markers (cos 5 t) and makes the arrows blink.
- `OnClose` 0x64D970 restores render state 0x18.
- The tutorial keys are "quest_mission" / "quest_global_map" (`CQuestLogWin::GetTutorialKey` 0x64D990).

## 10. Options (COptionsScreen 0x741FAC, 0x418 bytes)

### Build

`Build` 0x6503C0 [V]:

- buttons: 0 OK (0xD5,0x20E)-(0x11F,0x23E), tip 0x111D4; 1 cancel (0x201..0x24B), 0x111D5; 2..12 = the 11 group tabs (100..250 x
  0x9C + 0x18 i; tooltip "tip option_group_<name>", label "option_group_<name>"); 13..26 = 14 value rows (0xFA..0x208 x 0x9C + 0x18
  r);
- surface [0] (100,100)-(700,500); figure "escMenu00" parts options / optionslabel.
- More details [V]: the tab buttons lie at (100, 0x9C + 0x18 i)-(0xFA, ..), with icon quads (110..240). The tab tooltip is the text
  "tip option_group_<name>" (read with `ReadUntilHash`; it is not a tip id). The OK / Cancel tips are `tip 70100` / `tip 70101`.
  Frame (95,95)-(705,505). Figure "escMenu00" at (400,700), depth 4.8. The tutorial is shown only when the screen does not slide
  in.

`BuildOptionsList` 0x651940 creates one 0x14-byte record per option. The table is `g_0x787430`, 26 x 0x18 (index, name, kind, max,
tab, row):

- kind 0 = a `CHScrollBar` (0x212, 0xA3 + 0x18 row)-(0x2A8, +10) with max = the table max;
- kind 1 = a `CListBoxWin` (0x212,0xA0 + 0x18 row)-(0x2B2,0xB0) with "option_off" / "option_on" (difficulty: "difficulty_hard" /
  "difficulty_easy");
- the labels are "option_<name>".

`BuildKeyList` 0x651600 creates one 0x18-byte record per keyboard action. The table is `g_0x787080`, 59 x 0x10 (action code, name,
tab, row; `KeyActionRow`). Each record shows the keys bound to the action in the working table `+0x164`, joined as "A | B". The
working table is a copy of `g_0x79BF70` (scancode -> action). The key names come from `g_0x7857B0`, 88 x 0x48 (scancode, name;
`KeyNameRow`).

`SetTab` 0x651D70 fills the 14 row slots `+0x384 / +0x388` for the tab.

| Group (tab) | Options (index: name, kind, max, global) and key actions [V] |
|---|---|
| 0 video | 7 shadow_units sw g_0x79BD14, 8 shadow_buildings sw g_0x79BD18, 9 shadow_flora sw g_0x79BD1C, 10 marks sw g_0x79BD50, 11 footprints sw g_0x79BD4C, 12 select_type sw g_0x79BE64, 13 show_path sw g_0x79BE70, 17 show_flying_hp sw g_0x79BE74, 14 brightness 100 g_0x79BCFC, 15 contrast 100 g_0x79BD00, 16 gamma 100 g_0x79BD04 (value * 0.02 - 1, applied live through the render globals vt+0x58) |
| 1 sound | 0 volume_sfx 100 g_0x79BCC8 (`CSoundManager::SetMasterVolume` live), 1 volume_stream 100 g_0x79BCC4 (SetMusicVolume), 2 volume_voice 100 g_0x79BCCC (SetEffectsVolume), 24 reverse_stereo sw g_0x79BD08 (`CSoundManager +0x8A4` live) |
| 2 sens | 3 power_kbd 100 g_0x79BDC0 (* 0.02, copied to g_0x79BDCC / D8 / E4), 4 power_mouse 100 g_0x79BDBC (* 0.02, -> C8 / D4 / E0), 5 scroll_border 10 g_0x79BDAC, 6 rubber_select 10 g_0x79BDB0 (* 10 px), 20 tooltip_time 20 g_0x79BE80 (* 0.25 s), 22 camera_reverse_x sw g_0x79BD64 (+-1.0), 23 camera_reverse_y sw g_0x79BD68 |
| 3 game | 25 difficulty (easy / hard) g_0x79BEC0 (+ g_0x79BEC4; not in a lobby), 19 autosave sw g_0x79BE7C, 21 switch_filters sw g_0x79BE84; keys pause 1, decel 2, accel 3, obj 4, quicksave 0x35, quickload 0x36 |
| 4 select | keys select1..3 0x37..0x39, select_all 0x3A |
| 5 actions | keys follow 0x1C, use_science 0x1D, swarm 0x1B, run 0x1A, walk 0x19, sneak 0x18, crawl 0x17 |
| 6 camera | keys camera_track 0xB, camera_up / down / left / right 5..8, zoom_in / out 9 / 0xA, camera_norm 0xC, camera1..4 0xD..0x10 |
| 7 items | keys weapon1..4 0x26..0x29, item1..4 0x2A..0x2D |
| 8 spells | keys spell1..8 0x1E..0x25 |
| 9 cshots | keys cs_head / body / rleg / lleg / rhand / lhand 0x11..0x16 |
| 10 windows | 18 show_tutorial sw g_0x79BE78; keys w_text1 / 2 0x32 / 0x33, w_info1..4 0x2E..0x31, w_minimap 0x34, tutorial_script 0x3B |

("sw" = an on / off switch.)

Key names (`g_0x7857B0`) [V]: "1".."0" (0x02..0x0B), "-" "+" TAB, Q..P [ ] A..L ; ' \ Z..M , . /, KP_STAR, SPACE, CAPSLOCK,
F1..F12, PAUSE, KP_HOME .. KP_DEL, extended KP_SLASH 0x135, KP_NUMLOCK 0x145, HOME UP PGUP LEFT RIGHT END DOWN PGDN INS DEL
0x147..0x153.

### Flows

Flows [V]:

- `Update` 0x650A30 reads a slider or list change (`GetChanged`) into the record value and previews it live (volumes, gamma,
  stereo). Shadow options set `+0x410`.
- A double click or Enter on a key row sets `+0x3F4` (the row turns red). The next `OnKeyDown` 0x650E40 looks the scancode up in
  the key table and refuses unknown keys. If the key belongs to another action, it pushes the box "key_already_mapped" (0x10001 ->
  `ApplyPendingKey` 0x652000 moves it). Otherwise it binds the key at once (the action loses its other keys).
- OK (button 0 / `ApplyToGlobals` 0x6524A0) writes `+0x164` back to `g_0x79BF70` and the values to the globals. It calls
  `EnsureObjectRenderData` when the shadows changed, and closes with 0x110001.
- Cancel (button 1 / Esc) restores the previewed volumes / gamma from the globals and closes with 0x110001.
- The settings are saved at shutdown, not here [V]. `CInterface::Destroy` -> `KeyBindings_Save` 0x462DF0 writes
  `config\keyboard.ini`. The option values are not in an ini. They are the `AppSettings` fields `g_0x79BC70`.
  `AppSettings::ReadFromRegistry` 0x45B210 reads them at start. `AppSettings::WriteToRegistry` 0x45C560 (127 `CWinRegistry` set
  calls) writes them back once, at the exit of `main`, under `HKCU\Software\Nival Interactive\EvilIslands` (ui-framework.md 2).
  `AppSettings::WriteToIni` has no caller.
- Up / Down move between filled rows. Left / Right nudge the slider. PgUp / PgDn change the tab.

`OnKeyDown` 0x650E40 in detail [V; the key switch was checked in the jump tables 0x651308 / 0x65132C]:

- While it waits for a key:
  - Esc stops waiting.
  - A scancode (& 0x1FF) that is missing from the key-name table plays cancel.wav and **keeps waiting**.
  - A known scancode ends the wait and plays ok.wav. When the working table `+0x164` maps this scancode to the action of some
    other key-action row, it pushes CMessageBox "key_already_mapped" (base 0x10000, OK + Cancel, the text
    "key_already_mapped_msg" formatted). Otherwise it calls `ApplyPendingKey` at once.
- Outside the wait only these keys do something:
  - Enter: a key row starts the wait; a list row moves its `CListBoxWin` to the next value (ok.wav).
  - Esc: restores the previewed volumes and gamma from the globals, cancel.wav, close 0x110001.
  - PgUp / PgDn, Left / Right, and Up / Down (save\select.wav).
  - Every other key is ignored.

`COptionsScreen::GetTutorialKey` 0x650900 returns "options" only while the screen waits for a key. As coded, this is probably a
bug of the original [?].

## 11. Tutorial (CTutorialScreen 0x740E28, 0x194 bytes)

### How a tutorial opens

CInterface has two functions that construct this window [V]:

- `ShowTutorialForTopScreen` 0x5F86F0 shows the screen's own tutorial. The key is slot 41 of the top screen. `+0x164` = 0. The
  page comes from the tutorial map `CInterface +0x98` of `config\tutorial.ini`.
- `ShowQueuedTutorial` 0x5F8A80 shows the queued script command `tutorial <name>` or the F1 key tutorial_script. It shows the
  window only when the option show_tutorial g_0x79BE78 is on, or when forced. `+0x164` = 1, the page is `CInterface +0xA8`.

`Build` 0x658E10 reads the text "tutorial <key>". The first line is the title. The first line of every `#screen` is a page title.
The titles are replaced by the "tutor <title>" texts. `BuildPage` 0x659420 lays out page `+0x184`:

- `#position x y right [lines]` sets the panel (default (200,50)-(600,560));
- `#rectangle l t r b` adds a pulsing red frame over the screen area that the page explains (quads list `+0x188`);
- `#text <icon>` + the next line (a text key) adds a paragraph with a 64x64 picture "tutorial_<icon>" (decoded 4 per row into the
  scratch texture), drawn with `DrawWrappedText` (0xBBF9FF).

Buttons 0 prev / 1 OK / 2 next (50 px, bottom row, tips 0x7594..0x7596). The footer shows the titles of the neighbour pages and
"show_tutorial_key <F1 name>". Enter = next page, or close on the last page. Esc or the tutorial_script key = close. Closing stores
the page (`CInterface_TutorialMap_Find` 0x65A770 (named `TutorialMapFind` here before), or `CInterface +0xA8`). Render state 0x18 is
forced to 1 while the window is up (`CTutorialScreen::Draw` 0x65A6D0).

### The page format (for modders)

`BuildPage` 0x659420 [V]: page n (`+0x184`, from 0) is the (n+1)-th `#screen` section of the text "tutorial <key>". A missing text
or section closes the window. The section ends at the next `#screen`. Inside it:

- `#position x y right [lines]`: the third number is the **right edge**, not a width. It is raised to x + 300 when the panel is
  narrower. bottom = y + lines * 16 + 110, at most y + 600. Without `lines` (or without `#position`, default (200,50)-(600,560)),
  the body is laid out twice and the panel height is fitted to the text (bottom = y + text height + 110).
- `#rectangle l t r b` (four numbers): a 5-px translucent red (0x82FF0000) frame over that screen area.
- `#text [icon]` followed by one line, a text key: a paragraph. Its text is the first paragraph of the text **"tutor <key>"**
  (`ReadUntilHash`, right-trimmed), drawn in 0xBBF9FF with 16-px lines. With an icon (at most 16 per page), the picture
  "tutorial_<icon>" (64x64) is blitted into texture [1] at the cell ((i / 4) * 64, (i mod 4) * 64). It is shown at (x + 47, y + 95
  + paragraph top). The text is indented to 90 px (15 without an icon), and the paragraph is at least 80 px tall.

Layout:

- a dark panel (0xFF211B11; 0xFF282313 for a queued tutorial) and a border;
- the title surface (x, y)-(right, y + 55) with the page title (font 2, 0x82F5FF) and "%s (%d/%d)" (tutorial title, page + 1,
  page count);
- the body surface (x, y + 55)-(right, bottom - 55);
- buttons 0 prev / 1 OK (`tip 30100`) / 2 next, 50 px wide, on the row bottom - 30..bottom - 10, at x + s, x + 3 s + 50 and
  x + 5 s + 100, with s = (width - 150) / 6. The prev art is hidden on the first page, the next art on the last;
- the footer (x, bottom - 55)-(right, bottom): the previous page title (prev tip `tip 30101`), "show_tutorial_key" + the key bound
  to action 0x3B, and the next page title (next tip `tip 30102`).

## 12. The battle HUD (CBattleHud 0x740764 / 0x740730, screen id 1)

### Build

`Build` 0x635250 [V]:

1. The controlled-unit id list `+0x1DC` starts with **only the hero**: the id `+0x1C` of the first unit of the client party.
   `+0x200` ("first zone enter") = 1. `UpdateUnitList` adds the other units later.
2. On a load the list comes from the UI stream `g_0x7AFDF8` instead: count + ids, 4 more bytes, the pause byte
   (`Game_SetServerPaused`). When the stream version g_0x7AFE00 > 0x46, the stream also holds the **combat-log text**, which is put
   back into the message panel `+0x164`. When the version > 0x61, it holds the pending zone exit `+0x188`. Then the stream is
   emptied.
3. Two 256x256 render targets and the figure "battle00".
4. The widgets:
   - `+0x194` CHudWeaponBar;
   - `+0x198` CHudQuickBar (4 belt items + up to 4 quest items);
   - `+0x19C` CHudSpellList; `+0x1A0` CHudAbilityList;
   - `+0x1A4` CHudMainPanel (portraits + minimap frame); `+0x1A8` CHudUnitInfoPanel;
   - `+0x1AC` CHudMinimap. `CHudMinimap::Build` 0x641F20 builds it (the function runs on this vt 0x742660 object);
   - `+0x1B0` CHudClockStrip; `+0x1B4` CHudStanceStrip;
   - `+0x1B8` CTextListWin, the combat log (0xBE,0x19)-(0x262,0x59);
   - `+0x1BC` CHudMessagePanel (`FlushCombatMessages`);
   - a `CamCtlFree` camera handler.
5. The personality labels come from every text "pers *" (the first line, keyed by a hash of 5 characters, std::map `+0x1F0`).
6. Command mode `+0x17C` = 0, slot `+0x180` = -1, the selection `+0x168` is emptied, and the called-shot flags are cleared.
7. `Game_SetRain(0, 0)` (rain off), `Game_SetFlag94_8`, bit 0x40 of g_0x79B2B0 cleared. In a lobby, slot 36 is called.

### Update and the HUD slots

`Update` 0x638280 [V] does these steps:

1. When exactly one unit is selected and its vt+0xDC answers non-zero [? a unit the player does not command], the weapon / quick /
   spell / ability bars are emptied. The unit info panel shows that unit (`+0x14C` unit, proto `+0x20` / `+0x24`, `UnitLabel`).
2. **Only in a lobby game** the unit list is built again from the lobby player records (`LobbyClient +0x25D8`):
   - Records with `+0x24` == 0 whose unit `+0x2C` exists give list A. The other records give their `+0x30` in list B. Both lists
     are sorted.
   - When either list differs from `+0x204 / +0x214` (`UnitIdLists_Equals` 0x6381E0), `+0x16C` is built again. The own player's
     unit (record == `LobbyClient +0x25F0 +0xC`) comes first and is selected (`HideObject`). The others follow. Then
     `BuildUnitPortraits`, the camera follows the own unit (`CCamera::FollowUnitId`, `+0x210`), and `RefreshPanels`.
   - In single player, `OnUnitAdded` / `OnUnitRemoved` / `UpdateUnitList` maintain `+0x16C`.
3. The children tick. `ShowQueuedTutorial(0)`.
4. The pending exit `+0x18C`: the hero records of the client party (`+0x30`, 0x784 bytes each, count `+0x34`) ->
   `Game_CollectHeroesInZoneExit(heroes, +0x188)` -> the box "leave_zone" / "leave_zone_msg" (0x10000, OK + Cancel; 0x10001 ->
   `Session_RequestMapChange(+0x188)`). The flag is cleared.
5. During a rubber-band drag, the controlled units that are not selected and lie inside the rectangle get the hover flag 0x100
   (`CollectPickedObjects`). The others lose it.
6. The quest sound `+0x1FC`: 1 quest.wav, 2 subcomplete.wav, 3 complete.wav. Then it is set to 0.

Slots 28..35 and 40:

- `OnLootMessage` 0x636150: items / money into the message panel.
- `OnUnitAdded` 0x6361B0, `OnUnitRemoved` 0x6364E0.
- `ShowGameOver` 0x6365E0: "game_over" / "end_of_game", base 0x90000 -> leave.
- `OnUnitEvent` 0x6366F0: unit voices, "say" lines into the log.
- `ShowQuestMessage` 0x6369D0 (name, value) [V], described below.
- `OnZoneEnter` 0x6360F0: autosave "savea".
- 40 `UpdateUnitList`.

`ShowQuestMessage` 0x6369D0 (name, value) [V]:

- A quest variable `q.<zone>.<quest>` (3 dot parts) prints "\aC<EE E3 31>" (yellow), then "combat_complete_quest" (value 2) /
  "combat_failed_quest" (3) / "combat_get_quest" (other values), " ", and the quest title (the first line of "quest <id>").
- A sub-objective `q.<zone>.<quest>.<n>` (4 parts) is shown only when its quest `q.<zone>.<quest>` != 0 (always in a lobby). It is
  golden "\aC<FF B3 31>", with "combat_complete_subobj" / "combat_failed_subobj" / "combat_get_subobj" and the text of the
  `#subobj <n>` section.
- Each line ends with "\aC<E4 D7 A7>\n" (back to beige) and goes into the message panel (`CTextListWin::Refresh`, unless the
  panel is on its other tab).
- The clock strip `+0x158` = 1, so its quest-log button pulses [V]. `CHudClockStrip::Update` sets the colour at 0x648CA7 to the
  clock pulse `0.7 + 0.3 cos` while the flag is set. `OpenTimeDialog` clears it.
- The sound `+0x1FC` = max(itself, trunc(value)). A failure counts as 1, and a completed quest is forced to >= 3. So **a failed
  quest plays quest.wav (the "new quest" sound)**, a completed sub-objective plays subcomplete.wav, and a completed quest plays
  complete.wav (in Update).

### Selection

**Selection** [V]:

- `SelectUnitIndex` 0x6379E0. Shift toggles. `CWorldClient::HideObject` = CUnit flag 0x10 = selected, net message 0x19. The host
  party records `+0x778` mirror it.
- `DeselectAll` 0x637C60.
- A rubber band (`+0x1C1`, rect `+0x1CC`), released in `OnLButtonUp` 0x638B30 -> `CollectVisibleRecordObjects`.
- The keys select1..3 / select_all.
- Portrait clicks (`CHudMainPanel::OnLButtonUp` 0x641E20).

`RefreshPanels` 0x637DC0 feeds the first selected unit to the four bars.

### How a click becomes an order

`IssueCommandAt` 0x638EF0 (window, target object or 0, x, y) is called by `OnLButtonUp` with `PickUnitAt` [V]:

1. No selected unit: nothing.
2. Alt (`CInterface +0x7E`): `SendMoveOrder(point, formation 0, shift)`.
3. A held called-shot key: `SendAttackOrder(target)` or `SendMoveOrder(point, 1)`.
4. Then, unless ctrl is held, by the command mode `+0x17C`:

   | mode | order |
   |---|---|
   | 0 / 1 | `CastOnTarget` 0x637500 (`SendMsg33_CastOn(slot, unit, target)` per selected caster; usability -> portrait flash) |
   | 2 | `CastAtPoint` 0x637750 (`SendMsg32_CastAt`) |
   | 3 / 4 | the belt item variants (`SendMsg33_UseWeaponOn / SendMsg32_UseWeaponAt`) |
   | 5 | `SendMsg36_InteractOne(first unit, object, 0, +0x184)` (use / science) |
   | 6 | the same for objects with vt+0xA8 (loot) |
   | 7 | `SendMsg39_SetLeader(unit, target)` + `OnUnitEvent(unit, 7)` (follow) |
   | 8 | InteractOne with -1 |

5. Default (no mode):
   - a controlled unit: `SelectUnitIndex`;
   - a usable object: `SendMsg36_InteractOne(.., 0, -1)`;
   - terrain: `SendMoveOrder` 0x636F10 (`SendMsg30_Move(ids, shift, pos)` or `SendMsg3A_MoveFormation`; a zone exit under the point
     sets `+0x188 / +0x18C`), and the console prints "Terrain Coords x y z";
   - a **dead** unit (object vt+0xDC = `CUnit +0x274`, the dead flag): `SendInteractOrder` 0x6373A0 (`SendMsg36_Interact(ids, 0,
     id, target)`), that is, loot the corpse. The decompile of 0x638EF0 lost most branches. This split is confirmed by the machine
     code at 0x63915A..0x6391DA [V];
   - a living unit: when `CUnit::IsPlayerInMask(first unit, target)` says hostile, `SendAttackOrder` 0x637190
     (`SendMsg31_Attack(ids, shift, target, hit location 0..5 or 6 any)`; warning event 10 when the target is > 5 levels above).
     Otherwise a move to its position.

More rules:

- The cast modes take the target only while it is alive. Otherwise they take the terrain point. A (0,0) point does nothing.
- Mode 3 refuses a belt item of proto subtype 8 (scroll) on anyone but the user [V, 0x63952E..0x639545].
- Modes 5 / 6 / 8 flash the portrait of the first selected unit (random phase from the ISAAC generator).
- Every order resets `+0x17C / +0x180 / +0x184` and the slot highlights.

`SetCursorTarget` 0x639EF0 (object, x, y) [V: the switch is garbled in the decompile; the frame numbers and conditions were read in
the machine code 0x639F12..0x63A518]:

- A living object with flag 0x400000 under the cursor becomes the hover unit of the unit info panel (`+0x150`, proto `+0x20 /
  +0x24`, label). Otherwise the hover unit is cleared.
- Nothing selected: no change.
- Then the cursor frame per mode:
  - 0 -> 1 (attack) on a hostile living unit (`IsPlayerInMask`); 4 on a corpse or a usable object (one unit selected); 0xF over a
    zone exit whose `z.<target>` != 1 (with alt held: the same exit test).
  - 1 / 2 (spell) -> 2 when `CUnit::SpellUsability(slot, point)` allows, else 0x17.
  - 3 / 4 (belt item) -> 2 when `QuickItemUsability` allows (a scroll only on the user), else 0x17.
  - 5 / 6 (use / loot) -> 4 when the object is usable (vt+0x98; loot also vt+0xA8), else 0xD.
  - 7 (follow) -> 0xF on a living unit, else 0xD.
  - 8 -> 0x18, unless the object is one of the controlled units (0xD).

### Keys

**Keys** (`OnKeyDown` 0x63A560, keyboard.ini actions) [V]:

| action | effect |
|---|---|
| Esc | First cancels a pending command mode (mode / slot / interaction reset, highlights cleared). Only without one it pushes CEscMenu |
| 1 pause | clock.wav, `Game_SendPause(!paused)` (named `Game_SendLeaveFlag` before) = message 0x10 |
| 2 decel | normal speed (tick g_0x78FF34 = 0x37 ms) |
| 3 accel | fast (0x1B ms, single player) |
| 4 obj | stops the blink of the clock strip (`+0x158` = 0) and opens `CQuestLogWin::SetCaption(current map, 0, 0, 0)` (mission mode, **no travel** from the HUD key) |
| 0xB camera_track | carrier = the first selected unit / -1 |
| 0xC camera_norm | `CCamera::SetYaw(0)` + minimap `+0x1B0` = 0.5 |
| 0x11..0x16 | called shots, held (`+0x18D..`) |
| 0x17..0x1A | crawl / sneak / walk / run (`SendMsg35_SetStance 0..3` per selected unit) |
| 0x1B swarm | the battle button |
| 0x1C follow / 0x1D use_science | `SelectAbilityRow` 0x63FB50 -> mode 7 / 5 |
| 0x1E..0x25 spell1-8 | `UseSpellSlot` 0x63EF60: self / party-target spells are cast at once, others enter mode 1 / 2 through `SelectSpellSlot` 0x63EC90. nomagic.wav when the spell cannot be used |
| 0x26..0x29 weapon1-4 | `CHudWeaponBar::SetSlotSelected` + `SendMsg34_SelectWeapon` |
| 0x2A..0x2D item1-4 | `UseBeltSlot` 0x63E020 / `SelectBeltSlot` 0x63DD70: mode 3 / 4 |
| 0x2E..0x31 w_info1-4 | unit info tabs |
| 0x32 / 0x33 w_text1-2 | message panel tabs |
| 0x34 w_minimap | sling toggle |
| 0x35 / 0x36 | quicksave / quickload |
| 0x37..0x39 select1-3, 0x3A select_all | selection |
| 0x3B tutorial_script | `ShowQueuedTutorial(1)` |
| lobby | Enter opens the chat, Backspace clears it |

Details [V]:

- While `+0x22C` (the modal portrait exchange) is set, every key is swallowed and the flag is cleared.
- Auto-repeated keys (flag bit 0x4000) are ignored.
- **decel and accel both work only while the game is not paused and not in a lobby** (clock strip `+0x154` = 0 / 1, mirrored to
  `CInterface +0x94`).
- **spell1-8 and item1-4 without ctrl / alt call `SelectSpellSlot` / `SelectBeltSlot` (targeting mode). With ctrl or alt they
  call `UseSpellSlot` / `UseBeltSlot`.**
- weapon1-4 work only when the slot exists and is not the current one (weapon.wav; `SendMsg34_SelectWeapon(unit, i)` when the bar
  has a unit).
- w_info1-4 open the unit info panel on that tab, or close it when the tab is already shown (sling.wav). w_text1-2 do the same for
  the message panel.
- w_minimap slides the minimap (`+0x1A8` direction negated, `+0x198` = 1).
- select1-3 = `SelectUnitIndex(0..2)` (on_off.wav). With ctrl or alt the camera follows that unit.
- select_all (single player only) selects every controlled unit (`HideObject`), tilts every portrait, fires slot 32 for the hero
  and calls `RefreshPanels`.

### The strips

**The strips** [V]:

| Widget | Buttons and effects |
|---|---|
| CHudWeaponBar 0x63BAB0 | 4 slots at ((i*5+10)*8, 0x1EF)-((i*5+15)*8, 600). Release = `SetSlotSelected` + weapon.wav + `SendMsg34_SelectWeapon(unit, slot)`. Follows `CUnit +0x270` in Update |
| CHudQuickBar 0x63C800 | 8 slot buttons. `SetUnit` 0x63D2B0 [V] fills them so: first the unit's **4 belt items** (`CUnit::GetQuickSlotItem(0..3)`, figures at (695 - 50 i, 575), scale 0.55, tooltip `SlotTooltipText` 0x63CEE0 "<name> %d/%d (%d)" charges, with the item1-4 key 0x2A + i appended). Then, **only for a unit the player owns** (`CPlayer::OwnsUnit`), up to the first 4 **quest items** (kind 0x3009) of the player's item list (player `+0xE8`), at (695 - 50 (i - 4), 525), scale 0.85, tooltip from `GetItemTextKeys`. Slot records of 0xC bytes `+0x15C` (+0 1 belt / 0 quest item, +4 item id, +8 item). Quad index per slot `+0x16C..`. Release = `UseBeltSlot`, right / shift = `SelectBeltSlot`. Highlight = alpha 0.65 / 0.55 (`CHudQuickBar::SetSlotHighlight` 0x63CD20) |
| CHudSpellList 0x63E2A0 | Spell rows x 0x2F8..800 from y 0x1D6 (0x28 each). `SetUnit` 0x63E820 [V]: one row per filled spell slot `CUnit::GetSpellSlotItem(0..7)` (`CHudSpellList::Build` with the item's figure names). The row tooltip = the item text (`GetItemTextKeys`) + " \n" + lines built from the 13 labels "infoitem_7 / 18 / 8..13 / 21 / 22 / 26..28" (loaded by the ctor) with the container's `CSpell` (`+0x44`): a number "%s %d", the school "school_%d" text, a number or a text by proto byte `+0x7B`, the speed as a number when >= 1 else a text, "%s %d%s", a "%.1f%s" value unless flag 0x10000000, the duration "%.1f%s" when `buff.duration` >= 2, and a last "%s %d". The pairs [V, machine code; labels in `texts.res` `string infoitem_N`: 7 Stamina, 18 School, 8 Effect, 9 Speed, 10 Range, 11 Area, 12 Duration, 13 Targets, 21 Immediately, 22 Target, 26 m, 27 s, 28 Constant; ui-framework.md 5.9]: the array `+0x15C` holds the labels in that order. With the `CSpell` instance: Stamina `+0x40`; School `school_%d` of proto `+0x10`; Effect `+0x24` or "Constant" (proto byte `+0x7B`); Speed `+0x30` when >= 1, else "Immediately"; Range `+0x34` + "m"; Area "Target" (flag 0x10000000) or `pi * r * r` of `+0x28` + "m"; Duration "Immediately" or ticks / 15 + "s"; Targets `+0x38`. The spell1-8 key (action 0x1E + i) is appended. Release = `UseSpellSlot`, right = `SelectSpellSlot` |
| CHudAbilityList 0x63F300 | Rows: 0 follow ("skill0009"), 1 Science ("skill0011") -> `SelectAbilityRow` |
| CHudMainPanel 0x63FE70 | The portrait strip (0x78-byte records `+0x158`). A click = the portrait unit as the click target (lobby: `SendNamedEvent("%d")`). [V] **`BuildUnitPortraits` 0x6407E0** (selected flag): one portrait per controlled unit (`+0x16C` of the HUD). Face picture "infa<m/f><me/fa/th><n>face" (m = model "unhuma", f = "unhufe"; **th when the unit's build `+0xC8` < 0.2, fa when > 0.8, else me**; n = proto `+0xC`) or "face%s%02d". Selected units get a tilted portrait (rotation about -x by g_0x7C8144 / 7). Record `+0` = HP (`+0x17E`), `+0x40` face name, `+0x50` "infa<sex>", `+0x54` "<n>face", `+0x58` build, `+0x74` -1. Tooltip = `UnitLabel`, with the select1-3 key (actions 0x37..0x39) for the first three (none in a lobby). In a lobby every player record without a live unit in the zone gets a **grey portrait without bars** (the face of its hero prototype, tooltip = player name, `+0x74` = record `+0x30`). **`BuildPortraitSlot` 0x640060** (picture, alt name, selected, absent): faces are blitted 4 per 256x256 render target (128-px quadrants). Single player slots are 56 px wide, centred on x 400 ((x, 510)-(x + 56, 600)). Lobby slots are 40 px (+16 for the selected one). Face quad 510..580, HP bar 587..592 and mana bar 592..597 (hidden for absent players), frame, selection overlay, button (x, 0x1FE)-(x + w, 600). At most 6 slots (index mod 6). **`Update` 0x641080** (slot 24), per portrait: HP bar = `+0x17E / +0x180`, mana bar = `+0x182 / +0x184` (UV fill 9 + 64 * ratio of 256). **An HP drop** (below record `+0`) starts a red flash (the alpha fades over 1 s) and face variant 2 for 2 s (variant 1 lasts 4 s). Otherwise variant 3 while `+0x184` == 0 or `+0x182 / +0x184` < 0.25, else 0 (`BuildFaceArt` 0x640670 on a change). The shorts `+0x17E..+0x184` are HP, max HP, **mana, max mana** [V live: the hero read 30 / 39 / 50 / 50], so the tired face follows the mana. The red flash and the hurt face on an HP drop were seen on the portrait at the same time. A build change swaps the me / fa / th face. Random idle moves: chance dt / 3 per frame while not paused, a random tilt of up to pi/12 about y and x, eased with a cosine at speed 1..2. Nod (1) / shake (2) animations of 0.63 s. The tilt eases to the selected / unselected pose at 2 dt. Quad 0 is a marker 60 px above the portrait of the unit whose id == g_0x79B3C4 |
| CHudMinimap 0x645060.. | Buttons: 0 sling toggle (scroll direction), 1 / 2 map click -> `CCamera::SetCarrierId(-1)` + `SetTarget(world point)` (`CHudMinimap::OnLButtonDown` 0x645060), 5 reset yaw. Wheel = zoom `+0xD8`. [V] **`Build` 0x641F20** (`CHudMinimap::Build`; details in its `functions.tsv` row): window (0x267,0)-(800,0xA5). Map size = zone record `+0x20 / +0x24` sectors x 32 m. Texture = zone record `+0x18` ("battle00" without a record). `+0x168` = 2 / size. Zoom `+0x16C` = min(1, size * 0.05). 7 buttons: 0 (0x30C,0)-(800,0x1E) with the w_minimap key, 1 the 16-point disc, 2 (0x26C,0)-(0x30C,0xA0), 3 / 4 / 5 the three right-edge buttons (0x30C,100..0x82 / 0x82..0xA0 / 0x46..100), 6 the whole window. Disc (700,80) r 64, ring r 66, frame. **`Init` 0x642E80**: the centre `+0x14C / +0x150` = the camera point (g_0x79B388 / 38C). The map turns with the camera (angle = atan2 of the camera's up axis). The 16-point disc UVs = centre + offset / zoom / (2 / size), clipped against the map edges (x, y >= 0 and <= size: Sutherland-Hodgman). **`DrawMinimapUnits` 0x643DC0**: markers in disc units (offset * 2 / size * zoom). **Units** of the client's visible list (connection `+0x50D8`, count `+0x50DC`), not dead, within r^2 <= 0.56: an arrow along the unit's facing (tip 0.07, wings 0.04). Colour 0 for the player's controlled units; 2 when the player's bit (player `+0x24`) is set in both unit masks `+0x244` and `+0x248` (hostile); else 1. The unit with id 0xA2C2A is forced to 2 on zone gz20g (0x6440F7). The hostile test was read in the machine code at 0x644139 [V]. **Quest lights** are colour-3 squares of 0.06 [V code + live]: `DrawMinimapUnits` walks the list `g_0x7AF748 +0xD4` of the light manager g_0x7AF748 (renderer.md) and puts a square at the position `+0x1C / +0x20` of each listed light. That list is not the manager's object list but the **quest-light list**: `CMapObjectClientSpecific::SetQuestLight(1)` 0x511A00 appends the id of the object's light (0x511A9F), and `SetQuestLight(2)` takes it out. So the squares mark the objects that carry a quest light (quest items) and nothing else. The sun (`+0x1C` = (0, 0, 0), live) and the ordinary lights are never in the list. Live in zone1 the list is empty and there are no squares. **Zone exits** whose target is not "none" are colour-1 squares at `GetZoneExitCenter`. Placement of both kinds of squares [V, 0x644465..0x6444E0]: inside the zoomed disc (r^2 <= 0.6) at the zoomed position; else on the rim, at the unzoomed position, only when that position has r^2 >= 0.68 and abs(x), abs(y) <= 0.97; otherwise hidden. In a lobby also the other players (connection `+0x50EC`) |
| CHudUnitInfoPanel 0x6456E0 | A sliding panel (0.3 s). Buttons: 0 slide toggle (sling.wav), 1..4 tabs (w_info keys). It shows the figure with damaged parts, bars, the body parts "skull/torso/arm/leg" (`CHudUnitInfoPanel::DrawParts` 0x647B70), the stats "move_%d", "dmg_%d", "consider_more%d / less%d" (`CHudUnitInfoPanel::DrawStats` 0x647040: d = level of the shown unit - level of the first selected unit, clamped to +-25; d >= 0 -> `consider_more<d>`, d < 0 -> `consider_less<|d|>`; 51 texts, for example more0 "Equal", more25 "Invincible", less25 "Feeble" [V, machine code + texts]), and the spell info (0x646B90). [V] **`Build(tab, shown)` 0x6456E0**: panel (0,0)-(0xB9,0xE1); slide distance `+0x174` = 0xB4; offset `+0x170` = 0xB4 when shown, else 0; state `+0x178` = shown; direction `+0x17C` = +1 / -1. Buttons: 0 slide (0,0)-(20,30), tip `tip 10100`; 1..4 the tabs (0,100 + 30 i)-(20,130 + 30 i), tips 10101..10104, with the w_info1-4 keys (0x2E..0x31); 5 the whole panel. Quads: 0 the figure holder, 1 the tab strip, 2 the arrow, 3..6 the tab icons (1.0 for the current tab `+0x180`, 0.5 for the others), 7 border (-5,-5)-(185,225), 8 a ruler grid (20,0)-(25,220), 9 a "more" marker (164,204)-(180,220), 10..13 two bars + frames (40..140 x 190..195 / 205..210), 14..25 six bar + frame pairs at the table 0x742434 (x 50 50 95 5 95 5) / 0x74244C (y 35 105 70 70 140 140) + (25..75 x 15..20) (the body-part bars), 26..31 six 24-px icon cells (28, 38 + 30 k). Blit surface (20,0)-(180,220). Texts "infounit_0..17" `+0x19C`, hl_skull / hl_torso / hl_leg / hl_arm `+0x1B0`. Icon cache `+0x184..+0x198` = -1. **`Draw` 0x6462A0** (slot 20): the shown unit is the hover unit `+0x150` (label `+0x168`), or else the selected one `+0x14C` (`+0x164`), only while the panel is out (`+0x178` < 1). Except on tab 2, the unit's own model is drawn into the panel viewport: after a depth clear; the unit is moved to x = ((100 - offset) * 0.0025 - 1) * 0.4816 * 9, z 9, turned by the HUD tilt, scaled by 1 / the panel height factor; parts white on tab 0, grey 0xFF808080 on the others; flag 0x100 on the parts and 0x800 on the unit while drawing; pose and scale are restored afterwards. The label is wrapped in (5,5)-(155,20), font 2, beige. Tab 0 = `DrawBar` + the ruler scaled 15 / (proto size `+0x15C` or `+0x160` x unit scale, `CObject3D::GetModelLerp` vt 0x518D30). Tab 1 = `DrawParts` + `DrawBar`. Tab 2 = `DrawStats`. Tab 3 = `DrawSpellInfo`. **`DrawSpellInfo` 0x646B90**: the unit's **active effects** (`CUnit +0x198` records of 0x14 bytes, count `+0x19C`; at most 6 are shown, more than 6 shows quad 9). Per effect two 15-px lines from (40,35)-(155,50): the title (the first line of "spell <name>"; name = spell proto `g_0x7C8510[record byte +0]` `+4`) and "%d" = record `+4` / 15 [V]. `+4` is the remaining duration of the buff in ticks (counted down by `CMapObjectServer::TickBuffs`, spells.md). 15 ticks are the game's "second" (spell durations use the same / 15). One tick is 55 ms (world-server.md), so a shown second lasts 0.825 s at normal speed. The icon "spell%04d" (proto `+0x60`) is cached in one of six 64x64 cells of texture [1] ((0,128) (0,192) (64,0) (64,64) (64,128) (64,192)) and shown on icon quad 26 + i |
| CHudClockStrip 0x648520 | (0x2D0,0x208)-(800,600). Buttons: 0 pause (clock.wav, `Game_SendPause(!paused)`, named `Game_SendLeaveFlag` before), 1 normal (g_0x78FF34 = 0x37), 2 fast (0x1B, single player), 3 the time dialog (CQuestLogWin). In a lobby: no speed buttons. **`Update` 0x6488E0** [V, read with the machine code]: it copies the speed mode `+0x154` to `CInterface +0x94`. Game hour h = fmod(client tick g_0x7AF61C x hours per tick (CWorld `+0x20`) + CWorld `+0x1C`, 24). This is not the "gtime" variable. The dial (quad 0) turns about z by (h + 15) x pi / 12 (one turn per day). Pulse f = 0.7 + 0.3 cos(g_0x7C8140 x phase), with the phase `+0x14C` cycling 0..1 per second. The speed pointer (quad 1) sits at (800 + 73 cos a, 600 - 73 sin a), with a = 165 deg paused (blinking: shown in the second half of each second, dial scaled 1.4 - f), 135 deg normal, 105 deg fast. The four gear teeth (quads 2..5) at radius 30 turn with `+0x150` (+0.5 rad / s normal, +1 rad / s fast, still when paused; wraps at pi/6). The quest-log button (quad 6) pulses with f while `+0x158` (new quest message) is set, else scale 1 |
| CHudStanceStrip 0x649190 | (0,0x208)-(0x50,600). Button 0 = the battle button (`OnSelect` 0x649810): if every selected unit has `CUnit +0x438` == 1 -> 0, else 1; `SendMsg3B_SetField438(unit, v)`. This is the "battle mode" / Regroup of `unit-ai.md`. Buttons 1..4 crawl / sneak / walk / run = `SendMsg35_SetStance`. The marker follows `CUnit +0x268` |
| CHudMessagePanel 0x649AF0 | (0xB4,0)-(0x26C,100). Buttons: 0 slide, 1 / 2 tabs (w_text keys). The combat log text `+0x164` (`AddCombatMessage` "combat_picked_up" / "combat_crippled", `AddMoneyMessage` "format_money", `FlushCombatMessages` 0x64A7A0), shown through `CTextListWin::Refresh` |

## 13. The generic controls (0x65AEA0-0x65EF80)

Sizes [V]: `CTooltipControl` is 0x184 bytes (`operator new(0x184)` in `UIButton::SetTooltipById`). `CEditWin` is 0x17C bytes
(`operator new(0x17c)` in `CCampScreen2::Build`, `CLobbyScreen::Build`, `CExchangeScreen::Build`).

| Control | Construction and behaviour [V] |
|---|---|
| CScrollBar 0x65AEA0 (vt 0x742C18 / 0x742BE4, 0x18C) | Arguments (ui, l, t, r, b, depth, max, step). Art "Scrollbar", quads track / thumb / up / down, buttons 0 up, 1 down, 2 track. `SetValue(max)` 0x65AFE0 sets the range (0 hides the bar). `SetPosition(v)` slot 25 (`CVScrollBar::SetPosition` 0x65B0C0) clamps and moves the thumb. `GetChanged(&v)` 0x65B090 returns 1 once. Thumb drag: 0x65B240 / 0x65B1A0. Held arrows repeat step * 16 / s. The wheel adds step per notch into the accumulator `+0x188` (0x65B360, 0x65B430) |
| CHScrollBar 0x65BC30 (0x742CBC / 0x742C88) | The horizontal twin (quads rotated 90 deg, 0x65B8B0). Used for the options sliders |
| CTextListWin 0x65CC00 (0x742E9C / 0x742E68, 0x1C8, a CScrollBar) | Arguments (ui, text, l, t, r, b, depth). `ScrollText_ParseEscape` 0x65D970 splits the text into tokens: `\n` paragraph, `\aF<d>` font, `\aC<rgb bytes>` colour; any other `\a` is fatal ("ScrollText::Incorrect special symbol"). The tokens become word nodes (width by MeasureText) and format nodes (`FormatLines` 0x65D4B0). The text is wrapped to width - 14 (`Relayout` 0x65DAA0; scroll range = total height - view) and drawn line by line, with full justification of the inner lines (`Redraw` 0x65D150). `SetText` 0x65CFE0 starts again at 0. `Refresh` 0x65CF30 appends and keeps the view anchored |
| CListBoxWin 0x65BCD0 (0x742D5C / 0x742D28, 0x174) | Arguments (ui, l, t, r, b, first string). A one-line switch: `AddString` 0x65BE70. A click moves on with `SetSelection(sel + 1)` 0x65BEE0 (wraps). `GetChanged` 0x65BEB0 |
| CEditWin 0x65C010 (0x742DF4 / 0x742DC0) | Arguments (ui, l, t, r, b). `Init` 0x65C1A0: char mask (1 digits (`CRT_isdigit` 0x6E9379), 2 other letters / digits (isalnum) / space, 4 other, 8 . :), centred, font, max chars, text colour, caret colour; defaults 0xF / 0 / 1 / 50 / 0xFFFFFF / 0xFF. `OnChar` 0x65C930 inserts at the caret when the class is allowed, ctrl is not held, the length < max and the text fits the rect (MeasureText). `OnKeyDown` 0x65C610: Backspace / Delete / Home / End / Left / Right. The first key on a fresh box clears it (`BeginEdit` 0x65C5C0). `SetText` 0x65C290, `SetActive` 0x65C2D0. The owner polls the dirty flag `+0x17A` |
| CTooltipControl 0x65E320 (0x742F64 / 0x742F30) | Arguments (ui, owner, text, normalLines, actionCode). The lines are split at `\n`. `OnMouseMove` 0x65E580 is the state machine: armed -> after tooltip_time g_0x79BE80 seconds a surface is created at the cursor (+ hot spot g_0x7C8258) and kept inside 800x600; " (<key>)" of the bound action is appended to line 0. It fades out over `+0x17C`. `Redraw` 0x65E880: fill 0x1C2B, frame 0x31B3FF, lines in 0xA7D7E4, then 0x31B3FF from `+0x164` |
| CRichEditSurface 0x65ED30 (0x742FD8, 0x58, a CUIBlitSurface2) | A hidden Win32 "RichEdit20A" (Riched20.dll) used as a text formatter. `StreamInFile` 0x65EE70 / `StreamInBuffer` 0x65EF80 / `StreamInFromResource` 0x65EF30 send EM_STREAMIN (0x449, SF_RTF). Its own methods render it as the credits scroller [V]: `RichEditScroller::FormatRange` 0x65F020 (named `FormatRange` here before); `Draw` (vt slot 0, 0x65F170: offset +0x44 += (now - last +0x3C) x speed +0x48, truncated); `Start(speed, fromBottom)` 0x65F1C0. `CreateRichEdit` 0x65EE20 is a dead copy of the ctor code |
| DInputMouse 0x65EAD0 | DirectInput 7 mouse. `Create` (GUID_SysMouse, c_dfDIMouse, NONEXCLUSIVE | FOREGROUND, fatal messages), `Acquire` 0x65EC70, `GetState` 0x65ECB0 (dx, dy, wheel, buttons at `+0x10`), `Release` 0x65EC30. CSoftCursor (framework) polls it |

## 14. What is not known

- `CBattleHud::Update` 0x638280, step 1: what a non-zero answer of the unit's vt+0xDC means there [? a unit the player does not
  command] (section 12).
- `World_AddGameTime` and negative deltas: that it ignores them is [I], from its purpose ("delta >= 0"), so a direct neighbour on
  the world map is assumed to cost no time (section 8).
- `COptionsScreen::GetTutorialKey` 0x650900 returns "options" only while the screen waits for a key. As coded this is probably a
  bug of the original [?] (section 10).
- Talk mode leaves a zone only through exit #0 (`DialogScreen +0x164` = 0). The vanilla talk zones have one exit each, so it is
  not known whether this is a bug or a design limit (section 3).

## 15. Corrections to earlier notes

This page was written on 2026-10-31 from the decompiles. Most sections were read again in depth on 2026-11-06 (some parts with the
machine code), and a few points were checked live on 2026-11-06 and 2026-11-07. Its function and structure rows were first kept
in batch files. They are now merged into `functions.tsv` and `structs.tsv`. A real save file (not published) was used for the
merchant records.

### History moved out of the main text

- Section 3, Build: the old row had the topic rect garbled (fixed 2026-11-06).
- Section 3: `CMusicSystem::PlayBriefing` was named `CMusicZone::PlayBattle`. `DialogScreen::EndBriefing` 0x608450 was named
  `StartDialogLine`. `CString::MakeLower` 0x700EFE was named `MakeUpper`. 0x6FD9B4 was named `CString::Left`; it is
  `CString::Mid(nFirst)`. The callback 0x6023F0 was called `DialogScreen_OnSpeakerAnimDone`; `functions.tsv` names it
  `DialogScreen_OnSpeakerAnimDone_6023F0`.
- Section 3: the NPC portrait table `g_0x7C8764` (who fills it) was an open question until 2026-11-06.
- Section 3, briefing voices: settled 2026-11-07 (machine code + archives).
- Section 3, talk mode and zone exits ("one exit per talk zone, or a latent bug?"): the data were checked on 2026-11-06.
- Section 4: the pause call was named `Game_SetWorldServerField6C`; it is `Game_SetServerPaused`. `UIUnitPreview::DrawItemFigure`
  0x5ECA10 was named `GetOrCreatePortrait`.
- Section 4: the shop re-roll was [I] until 2026-11-06 (the vector that `MarkChildrenChanged` walks).
- Section 4: "does the click handler refuse the same values as the grey colour (new multiplayer hero)?" was open until
  2026-11-06.
- Section 4: the tab row said "one row of 20-px tabs" before the read of 2026-11-06.
- Section 4: the price factors were read on 2026-11-03, the prices again in the machine code on 2026-11-06, the merchant 5 /
  Rick map scan on 2026-11-06, the dagger sale live on 2026-11-06.
- Section 4: the `GetMagicTotals` second output was first inferred as a "product"; the machine code shows a quotient.
- Section 4: CCampScreen `+0x168..+0x18F` was open until 2026-11-03; the caches at `+0x170` / `+0x180` were corrected on
  2026-11-06. The full CCampScreen2 layout (+0x164..+0x21C, 33 fields; earlier open: +0x1A0..+0x220) is in structs.tsv (struct
  completion 2026-11-02).
- Section 4: the sub-window base classes were read in round T7 (g13).
- Section 5: the addrbook.ini dword was "probably the client id" [I]. It was settled on 2026-11-06 (live), and its stability was
  checked live on 2026-11-07.
- Section 5: `CExchangeScreen::Exchange` 0x62D210 (a, b, c): the old [I] guess had a and c swapped. Settled from the machine code
  on 2026-11-06.
- Section 5: this page said that the confirmed-pair handler at 0x41F270 "has no function entry in the database". `functions.tsv`
  now has it as `LobbyClient::OnExchangePairUpdated`.
- Section 7: `Stream_WriteHeader` was named `Stream_WriteHeader4`. The `ScanSaves` version gates were settled from the machine
  code.
- Section 8: the old note said "visited zones `z.` == 1". That was wrong: the value is stored, not used as a filter.
- Section 9: the old note said that the map list comes from the `z.` variables. That was wrong: the prefix read is "q.". The old
  note also said that "the nearest exit" is selected in advance.
- Section 10: where the option globals are saved was an open question (settled [V]).
- Section 11: `CInterface_TutorialMap_Find` 0x65A770 was called `TutorialMapFind` on this page.
- Section 12: the old note said that the UI stream holds the "zone name"; it is the combat-log text. The old note had the
  lobby / single-player rule of the unit list the other way round. `CHudMinimap::Build` 0x641F20 was named
  `CHudMainPanel::Build`. The pause sender was named `Game_SendLeaveFlag`; `functions.tsv` names it `Game_SendPause`.
- Section 12: the lost branches of the decompiles of `IssueCommandAt` 0x638EF0, `SetCursorTarget` 0x639EF0 and
  `DrawMinimapUnits` 0x643DC0 were read in the machine code on 2026-11-06.
- Section 12: portrait face variant 3 was "[? which pair this is: live row]" (`CUnit +0x182 / +0x184`). It was settled live on
  2026-11-07: the pair is mana / max mana.
- Section 12: the minimap colour-3 squares were first described as the lights of the light manager. On 2026-11-06 (code + live,
  corrected the same day) they turned out to be the quest-light list `g_0x7AF748 +0xD4`.
- Section 12: the labels of the HUD spell tooltip were settled on 2026-11-06. The "consider" texts were read on 2026-11-03. The
  active-effect line (record `+4` = ticks that `TickBuffs` counts down, 15 per shown second) was settled on 2026-11-06.
- Section 13: `CRT_isdigit` 0x6E9379 was named `_isalpha_like`. `RichEditScroller::FormatRange` 0x65F020 was called `FormatRange`
  on this page; the table below says that it is a `CRichEditSurface` method, but `functions.tsv` keeps the class name
  `RichEditScroller` for it.
- The tooltip id mapping and the sizes of `CTooltipControl` (0x184) and `CEditWin` (0x17C) were confirmed [V].
- Section 16: the name `Game_CollectNamedFloats` 0x578B70 (before: `Game_GetNamedFloat2`) comes from round T7 (g11).

### Wrong claims in other files and in older versions of this page

| File | Wrong | Right |
|---|---|---|
| findings.md (0x60E000 section) | "CSaveScreen (vt 0x740B3C)" | vt 0x740B3C is `CWorldMapScreen` (Build 0x62D350 reads map.txt, "Map<allod>" figures); the save / load window is vt 0x741388 (0x6070A0..0x657820) |
| findings.md / functions.tsv (0x606F40) | DialogScreen::OnCommand 0x20001 "opens the 0x194-byte quest / topic window vt 0x741388" | 0x741388 is `CSaveLoadWin` pushed in save mode; the quest log is vt 0x7411BC (0x1F0 bytes) |
| functions.tsv 0x603B90 | "DialogScreen::DtorBody" | it is `CQuestLogWin::DtorBody` (frees +0x1CC / +0x188 / +0x184 / +0x170 / +0x164; called by the vt 0x7411BC deleting dtor 0x603B70) |
| functions.tsv 0x654430 | "COptionsScreen::OnClose" | vt 0x741388 slot 26 = `CSaveLoadWin::OnClose` (releases the screenshot figure +0x184) |
| functions.tsv 0x65BEB0 | "CHScrollBar::GetChanged" | reads +0x15C / +0x160 of a `CListBoxWin` = `CListBoxWin::GetChanged` |
| functions.tsv 0x65EE70 / 0x65EF80 | "EM_FORMATRANGE (0x449)" | 0x449 is EM_STREAMIN (SF_RTF): the functions load text into the rich edit (`StreamInFile` / `StreamInBuffer`) |
| functions.tsv 0x65EF30 | "DInput_EnumDevices" | `CRichEditSurface::StreamInFromResource`: locks a resource (vt+0x14 / +0x18) and streams it in; the only caller is `CCreditsScreen::Draw` |
| functions.tsv 0x65EA50 / 0x65EA80 | "CTutorialWin::Draw / UpdateElements" | vt 0x742F64 slots 20 / 22 = `CTooltipControl::Draw / UpdateElements` (draw only in states >= 2) |
| functions.tsv 0x610020 | "sum mana / magic skill values" | the party **maximum** of the magic skill and of the mana (`GetMagicTotals`) |
| functions.tsv 0x612290 / 0x612500 / 0x612600 / 0x6129C0 | classes CCampSpellConstr / CCampItemConstr | `this` is the `CCampScreen` (+0x1C0 / +0x1D4 / +0x214 / +0x218); renamed `CCampScreen::RefreshSpellComponents / DeconstructSpell / RefreshItemComponents / DeconstructItem` |
| functions.tsv (CEscMenu::OnLButtonDown row) | "COptionsScreen (0x418, +0x3F4 = 1 in-game)" | the in-game flag is +0x3F5 (slide-in); +0x3F4 is the waiting-for-key flag and is zeroed by Build |
| findings.md (0x645000 section) | "CRichEditSurface (Riched20, EM_FORMATRANGE)" | EM_STREAMIN here; the EM_FORMATRANGE / EM_SETTARGETDEVICE calls are `RichEditScroller::FormatRange` 0x65F020 |
| ui-screens.md 4 (constructor rules) | a rune needs "sum(complexity +0x18) within the mana maximum"; a blueprint only when "its school fits GetMagicTotals" | complexity (blueprint +0x44 + runes +0x18) is checked against the party's best magic skill of the school, and mana (blueprint +0x18 + runes +0x10, the float sum the decompile drops) against the best mana budget; the blueprint itself must pass both (`CanDropItem` 0x6100E0, 2026-11-06) |
| ui-screens.md 4 (item moves) | tab 1 accepts a spell container when the hero has the magic skill | it also needs trunc(spell mana) <= trunc(MaxMana / ManaCostFactor) of the selected hero (machine code 0x6101B4..0x6101DD) |
| structs.tsv CItem +0x40 | `float slots` | an **int**: ApplyProto adds proto `+0x44` + material `+0x1C` as integers (0x6A604C) and `InitFromProto` copies the dword raw; `CanDropItem` compares it as unsigned int with the spell's reqSkill |
| ui-screens.md 4 (leave) | `OnButton(7)` ends with `Session_LeaveGame` | it calls `Game_SendEnterWorld` 0x578B20 (renamed from Session_LeaveGame), or only pops the screen when `+0x194` (opened from CCampScreen2); it also discards uncommitted skill edits and empties the component lists |
| ui-screens.md 4 (tabs) | "disabled tabs fall back" (implied all need the constructor) | spell trade needs only the spell shop, item trade / repair only the item shop; i.noconstr disables tabs 3 / 5 only |
| ui-screens.md 4 (confirm) | tab 0 "repairs the hero's weapons / inventory"; sold items registered in "`CItemRegistry` +0x1D4 ... AddUnique_*"; "empty 0x3007 containers deleted" | tab 0 repairs the weapons `+0x730` and the worn armor `+0x750` only; the registries are `ShopStock` +0x1D4 (spells) / +0x11C (items), `AddSpellProto / AddPerkProto / AddWeaponProto / AddArmorProto / AddQuickProto` (the merchant's allowed prototype lists); the deleted items are plain loot (0x3007, category 0); sold items are restored to full durability; tab 1 does not change the money |
| ui-screens.md 4 (price factors) | "deconstruct 0.2, construct 0.1" for coefficients [2] / [3] (and [6] / [7]); the functions.tsv row of GetItemPrice and structs.tsv `priceCoef` "2 spell deconstruct, 3 spell construct" | `EnterMode` charges kind 2 / 6 on every component when constructing and kind 3 / 7 on the item when deconstructing: [2] / [6] = construction fee 0.2, [3] / [7] = deconstruction fee 0.1 |
| ui-screens.md 4 (prices) | `GetItemPrice` uses round(..) | every conversion is `_ftol` (0x6E853C) = truncation toward zero (machine code 0x60FAB0..0x60FB9B) |
| ui-screens.md 4 (EnterMode) | trade totals = kind 0 - kind 1; constructor = kind 2 per component | trade prices are multiplied by the stack count `+0x48`; constructor components taken from the merchant's stock also cost their buy price (kind 0 / 4); constructor counts are not multiplied |
| ui-screens.md 4 (camp Build) | "a merchant without stock gets `FillConstructorStock` 0x612CF0" | nothing calls it (slot 39 of vt 0x74091C, no `vt+0x9C` call anywhere): an unused developer "everything" stock; real stocks come from `GenerateSpellShop / GenerateItemShop` on the first visit |
| ui-screens.md 5 (CCampScreen2) | mode 10 "2..4 random hero"; mode 11 "4 = reset equipment" (functions.tsv row: "then StartGame") | mode 10: 2 / 3 are the face arrows, 4 rebuilds the hero from the current face with str / dex / int 25 (not random); mode 11: 4 discards the skill edits and re-selects the first weapon / quick item / spell, no StartGame |
| structs.tsv UnitStats +0xC..+0x20 | `int` strengthBase .. intelligence | **floats**: `UnitStats_ManaCostFactor` 0x523CD0 does `fdiv dword [ecx+0x20]`, CCampScreen2 writes 25.0f (0x41C80000) into all six |
| functions.tsv 0x6FDAE9 | `CString::Mid_first` "substring from an index to the end" | MFC `CString::Left(n)`: AllocCopy(dest, n, 0, 0), whole string when n >= length |
| ui-screens.md 4 (bars) / functions.tsv 0x622000 / 0x622860 / 0x622A30 / 0x622BC0 | `CCampBar` "8 slot buttons: 0..3 weapons, 4..7 armor"; `CCampQuickBar` "8 quick / spell slots"; `SelectArmorSlotOf` = index in "the armor array +0x740"; `CCampBar2` "0x40-px items" | `CCampBar` buttons 4..7 are the **belt** (quick items `+0x740`, button 7 - i); the armor is on 7 extra paper-doll buttons 8..14 (camp only) by armor type; `CCampQuickBar` holds the 8 **spell** containers `+0x760`; 0x622A30 (`CCampBar::SelectBeltSlotOf`) selects a belt slot, 0x622BC0 (`CCampQuickBar::SelectSpellSlotOf`) a spell slot; `CCampBar2` cells are 100 px |
| ui-screens.md 4 (CCampSkillsWin) | "10 skill rows, 11 available-perk rows, learned perks" | 6 skill rows (Backstab's button has an empty rect and its line is replaced by Science), 23 available-perk rows, 10 learned-perk rows (`Build` 0x624F10, `RebuildRows` 0x6261A0) |
| functions.tsv 0x527FF0 | `Rand_Float` "returns an int from two random calls" | `Skill_RaiseCost` (fastcall ecx = from level, edx = to level) = trunc(50 * 1.61^(to/5) - 50 * 1.61^(from/5)); 0x6E81A0 is `CRT__CIpow` (`_CIpow`), not random |
| ui-screens.md 4 (panes) | `CCampTradeWin` "two 4x5 grids" | two 4-column grids of two rows (8 cells each, the basket limit of `Party_TransferItem`) at (250,150) and (250,350) (`Draw` 0x627390) |
| ui-screens.md 4 / 5 (cross-notes from the ui-fw round, checked in the decompile) | nothing said how the hero preview and the item icons are drawn | `CCampScreen::Draw` 0x60F050 calls `EnterMode` every frame and `UIUnitPreview::Render(hero, +0x258, 400, 1)` in tab 0; `CCampScreen2::Draw` 0x6159E0 renders at x 555 / 400; `UIUnitPreview::DrawItemFigure` 0x5ECA10 tints an icon dark red (0x82804040) when the screen's slot 43 (`CanDropItem`) refuses it; `DrawFaceFigure` 0x5ED7B0 compares the race mask exactly with unhuma / unhufe |
| items.md (camp calls) | "CCampItemConstr::Deconstruct / TryConstruct" | same functions, now `CCampScreen::DeconstructItem` 0x6129C0 / `RefreshItemComponents` 0x612600 (behaviour as described there) |
| ui-screens.md 6 / functions.tsv 0x62B7D0 / 0x62BD00 (credits) | "screensaver disabled (SPI 0x4A / 0x4B)" | SPI 0x4A / 0x4B are SPI_GETFONTSMOOTHING / SPI_SETFONTSMOOTHING: font smoothing is saved in `+0x16C`, switched off and restored on close (deep read 2026-11-06) |
| ui-screens.md 5 / structs.tsv CExchangeScreen +0x1A4 | accept "when the remote money <= ours"; `Exchange` ends with `Session_LeaveGame`; +0x1A4 "second CCampBar2" | accept needs **our** offered money (`+0x198 +0x50`) <= our party money; `Update` / `Exchange` end with `Game_SendEnterWorld`; +0x1A4 is a `CCampTradeWin` (remote offer on top, ours below) |
| ui-screens.md 13 / structs.tsv CEditWin +0x158 | char mask "1 letters, 2 digits / space" | the first test of `OnChar` 0x65C930 is `CRT_isdigit` 0x6E9379 (was named _isalpha_like): **1 = digits**, 2 = other letters / digits (isalnum) / space; the exchange money edit (mask 1) is digits only |
| ui-screens.md 6 / structs.tsv CMessageBox +0x178 | the flag-4 edit "15 chars" | `Init(mask 0xF, ..., 50 chars)`: 0xF is the character mask (any character), the limit is 50 characters (`Build` 0x634790) |
| ui-screens.md 8 / structs.tsv CWorldMapScreen +0x164 / +0x190 | "visited zones (`z.<zone>` == 1)", entry "+0 figure" | every kind-0 zone of the allod with a non-empty record `+0x10` gets an entry whose `+0` is trunc(`z.<zone>`) (0 = not hoverable / clickable); outside gipat a click opens the quest window (no direct travel); travel needs a path found by `LoadZonePoints` |
| ui-screens.md 12 (Build) | the UI stream holds the "zone name" (v > 0x46); the HUD starts with the party's hero ids | it holds the combat-log text (restored into the message panel); a live start puts only the hero in the id list |
| ui-screens.md 12 (Update) / functions.tsv 0x638280 | "outside a lobby game the controlled units come from the client player's unit list" | the list rebuild from the lobby player records runs **only in a lobby game**; single player keeps the list through `OnUnitAdded` / `OnUnitRemoved` / `UpdateUnitList` |
| ui-screens.md 12 (strips) / structs.tsv CBattleHud +0x198 | `CHudQuickBar` "8 belt slots" | 4 belt quick items + up to 4 quest items (kind 0x3009) of the player for an owned unit (`SetUnit` 0x63D2B0) |
| functions.tsv 0x641F20 | `CHudMainPanel::Build` | runs on the `CHudMinimap` object (+0x1AC, vt 0x742660) from `CBattleHud::Build`: renamed `CHudMinimap::Build` |
| ui-screens.md 12 (orders) | "another unit = SendInteractOrder and, when hostile, SendAttackOrder" | object vt+0xDC is `CUnit +0x274` dead (slot 55): a corpse gets `SendInteractOrder` (loot), a living hostile unit `SendAttackOrder`, other living units a move [I: branches lost in the decompile; later confirmed in the machine code 0x63915A..0x6391DA] |
| ui-screens.md 3 (Build) / functions.tsv 0x6024B0 / structs.tsv DialogScreen +0x27E | topic panel "(155..416 x 580..645)"; music `CMusicZone::PlayBattle`; +0x27E "0 in player mode 5 or when the UI stream is empty" | topic panel (155,416)-(645,580); `CMusicSystem::PlayBriefing`; +0x27E = 1 only on a fresh build (empty stream) with client mode != 5 (deep read 2026-11-06) |
| ui-screens.md 3 (ParseDialogScript) / structs.tsv DialogScreen +0x250 | voice "<root>\briefing\<name>\<n>.mp3" via `PlaySound3D`; `#show <unit> [idx] [weapon]` as if the word mattered | `Play2D("<t or s, random>\briefing\<topic>\<n>.mp3")`; one `#phrase` per call, directives apply to the next phrase; `[weapon]` of `#show` has no effect (AddSpeaker never reads its third argument, machine code) |
| ui-screens.md 3 (end of a briefing) / functions.tsv 0x608450 | `StartDialogLine`: "every `b.<x>.<topic>` variable equal to the topic fires" the script event | renamed `EndBriefing`; only the **first** 3-part `b.<x>.<topic>` whose third part equals the topic fires `CWorldServer::OnNamedEvent` (the loop exits after it) |
| ui-screens.md 3 (SelectAnswer) | the constr test lower-cases the topic (`MakeLower`) | SelectAnswer compares `Left(6)` with `_mbsicmp` 0x6E8767 (case-insensitive; was named `_stricoll`, T7 lib02); the merchant id is `atol(topic.Mid(7))`; `MakeLower` 0x700EFE belongs to `DialogScreen::GetTopicLabel` 0x6078C0 |
| functions.tsv 0x6FD9B4 | `CString::Left` "via Mid(0, count)" | `CString::Mid(nFirst)` = Mid(nFirst, length - nFirst): the tail from index nFirst (machine code: `sub eax, [ebp+0xc]`) |
| ui-screens.md 9 (quest log map list) / functions.tsv 0x64BE80 | with allowTravel the map list is "every zone of the `z.` variables" | every zone with an open quest: 3-part `q.<zone>.<quest>` == 1.0 in the caption zone's allod (prefix "q.", 0x783D7C) |
| ui-screens.md 9 (ShowMap) | "the nearest exit is pre-selected"; the map "150 px for the larger zone size" | only with travel times, the exit with the smallest time; otherwise none; the larger side spans 300 px (150 is the half size) |
| ui-screens.md 12 (CHudClockStrip) / functions.tsv 0x6488E0 | clock hands "from gtime" | hour = fmod(client tick g_0x7AF61C x CWorld +0x20 + CWorld +0x1C, 24.0) (machine code 0x6488FA..0x648912) |
| functions.tsv 0x646B90 | `DrawSpellInfo` "spell <id> icon + name / description lines" | the unit's active effects `CUnit +0x198` (up to 6): title + remaining time (+4 / 15) + "spell%04d" icon |
| ui-screens.md 11 (tutorial) | `#position x y w [lines]` | `#position x y right [lines]`: the third number is the right edge |
| ui-screens.md 4 (camp tabs) | "8 tabs across x 0x26C..0x30C (20 px each)" | a 2 x 4 grid of 40 x 30 px cells (x 620..780, y 430..490) |
| ui-screens.md 13 (CRichEditSurface) / functions.tsv 0x65F170 / 0x65F1C0 | a separate `RichEditScroller` class renders the rich edit | `Draw` is slot 0 of the `CRichEditSurface` vtable 0x742FD8 (the dtor 0x65EDE0 stores the same vt): `FormatRange` / `Draw` / `Start` are `CRichEditSurface` methods |
| ui-screens.md 3 (`#show`, T7 n03) | brain `+0x978` = callback 0x6023F0 | the speaker's CUnitServer (unit `+0x240`) `animDoneCallback +0x978` = 0x6023F0 `DialogScreen_OnSpeakerAnimDone_6023F0`: back to the idle speaker animation when a one-shot ends |
| ui-screens.md 12 (minimap) | colour-3 squares = the lights of the light manager | the quest-light list `g_0x7AF748 +0xD4` (`SetQuestLight`), only objects that carry a quest light |
| ui-screens.md 4 (`GetMagicTotals`) | the second output is a product | trunc(MaxMana / ManaCostFactor), a quotient (machine code 0x610020) |
| ui-screens.md 5 (exchange) | the confirmed-pair handler 0x41F270 has no function entry; [I] a = our party, c = the partner's offer | `LobbyClient::OnExchangePairUpdated` 0x41F270; a = the partner's offer, b = our offer, c = our party |

## 16. Function index (one line each; the `functions.tsv` rows carry the detail)

| Address | Name | What |
|---|---|---|
| 0x6024B0 | DialogScreen::Build | zone talk mode: text / topic panels, camera, lobby bar |
| 0x6030F0 / 0x603360 | DialogScreen::OnLButtonDown / DblClk | click a unit -> topics, terrain -> Order_MoveTo (run on double click) |
| 0x6034A0 | DialogScreen::OnKeyDown | Esc / Space / Enter per mode, obj / quicksave / quickload keys |
| 0x604130 | DialogScreen::Update | talk markers (SendMsg19), zone exit, walking, phrase timing |
| 0x604C50 | DialogScreen::ParseDialogScript | #nolips #show #hide #animation #camera #phrase, rewards, camera shots |
| 0x6064E0 | DialogScreen::SelectAnswer | topic -> briefing / constr -> camp / goodbye |
| 0x607BB0 / 0x607EC0 | DialogCamera::FocusOn / SetShot | camera cuts = SendMsg0F_Move; shots 1..12 |
| 0x608210 / 0x608450 | DialogScreen::StartBriefing / EndBriefing | begin / end of a briefing (EndBriefing was named StartDialogLine; one script event at the end) |
| 0x608D20..0x609900 | CLobbyStatusBar | multiplayer portrait strip over the dialog |
| 0x60C870 / 0x60E6B0 | CCampScreen::Build / OnClose | merchant, stocks, baskets, camp units; teardown |
| 0x60E9E0 | CCampScreen::OnButton | tab switch, leave |
| 0x60F470 / 0x60F600 | CCampScreen::OnLButtonDown / OnKeyDown | confirm / cancel / hero arrows / tabs; Esc |
| 0x60FAB0 | CCampScreen::GetItemPrice | price by coefficient kind 0..8 |
| 0x60FCA0 / 0x60FE40 | CCampScreen::PutOnItem / UnequipItem | hero equipment edits |
| 0x610020 | CCampScreen::GetMagicTotals | party max magic skill / mana |
| 0x6100E0 | CCampScreen::CanDropItem | drop rules per tab |
| 0x610920 / 0x610AD0 | CCampScreen::EquipItem / OnDropItem | item moves between party, stock, baskets, components |
| 0x611220 / 0x611760 / 0x611930 | CCampScreen::OnBuyOrRepair / OnCancel / EnterMode | confirm, cancel, totals |
| 0x612290 / 0x612500 | CCampScreen::RefreshSpellComponents / DeconstructSpell | spell constructor |
| 0x612600 / 0x6129C0 | CCampScreen::RefreshItemComponents / DeconstructItem | item constructor |
| 0x612CF0 | CCampScreen::FillConstructorStock | unused developer stock (no caller) |
| 0x613EA0..0x619150 | CCampScreen2 | multiplayer party / hero creation |
| 0x61B2C0..0x61D780 | CLobbyScreen | server list, addrbook.ini, host / join |
| 0x620380..0x621F30 | CCampBar2 | item strip with category tabs |
| 0x622000..0x622D40 | CCampBar / CCampQuickBar | weapons + belt row and armor doll / the 8 spell slots |
| 0x622DB0..0x624CB0 | CUnitInfoWin | hero stats pane |
| 0x624F10..0x626FA0 | CCampSkillsWin | skills / perks editor |
| 0x6270A0..0x6298B0 | CCampTradeWin / RepairWin / SpellConstrWin / ItemConstrWin | tab panes |
| 0x62A830 | CFreeCameraScreen::Build | observer camera screen |
| 0x62AB20..0x62B300 | CEscMenu | in-game menu |
| 0x62B7D0..0x62C010 | CCreditsScreen | Bink + rich-edit scroller |
| 0x62C250..0x62D210 | CExchangeScreen | lobby item exchange |
| 0x62D350..0x6312C0 | CWorldMapScreen | global map, travel, map.txt readers |
| 0x6326B0..0x6335E0 | CMainMenu | main menu |
| 0x6337B0..0x633EC0 | CDifficultyBox | new-game difficulty |
| 0x634650..0x634E60 | CMessageBox | generic box |
| 0x635250..0x63B920 | CBattleHud | HUD, selection, orders, keys |
| 0x63BAB0..0x64AB20 | CHud* widgets | weapon / quick / spell / ability / portraits / minimap / unit info / clock / stance / messages |
| 0x641F20 / 0x642E80 / 0x643DC0 | CHudMinimap::Build / Init / DrawMinimapUnits | minimap window, disc geometry, unit / light / exit markers (0x641F20 was CHudMainPanel::Build) |
| 0x6312C0 | CWorldMapScreen::LoadZonePoints | travel path search over the zone exits (z. passability per zone kind) |
| 0x63B5D0 / 0x64BE40 | CQuestLogWin ctor / SetCaption | |
| 0x64BE80 / 0x64CC10 | CQuestLogWin::Build / ShowMap | window + one zone |
| 0x64D9B0 / 0x64DC60 / 0x64EA80 | CQuestLogWin::DrawQuestList / FillObjectives / LoadQuestMarkers | quests |
| 0x64E330 / 0x64E5A0 / 0x64E760 | CQuestLogWin::OnLButtonDown / OnKeyDown / Update | travel OK, selection, blink |
| 0x6503C0 | COptionsScreen::Build | |
| 0x650A30 / 0x650C20 / 0x650E40 | COptionsScreen::Update / OnLButtonDown / OnKeyDown | live preview, OK / cancel, key capture |
| 0x651600 / 0x651940 / 0x651D70 | COptionsScreen::BuildKeyList / BuildOptionsList / SetTab | |
| 0x652000 / 0x652200 / 0x6524A0 | COptionsScreen::ApplyPendingKey / LoadFromGlobals / ApplyToGlobals | |
| 0x6539C0 / 0x653A50 | SaveSlotRecord::Serialize / MakeLabel | info.sav |
| 0x653DD0 | CSaveLoadWin::Build | |
| 0x654660 / 0x6548A0 / 0x655050 | CSaveLoadWin::OnLButtonDown / OnKeyDown / OnChar | |
| 0x655290 / 0x655550 / 0x655A10 / 0x655B20 | CSaveLoadWin::OnConfirm / DoSave / OnLoad / DeleteSelectedSave | |
| 0x655D40 / 0x6567A0 / 0x656E10 | CSaveLoadWin::ScanSaves / RefreshSaveList / UpdateSaveScreenshot | |
| 0x6570E0 / 0x6575B0 | CSaveLoadWin::QuickSave / SaveGame_BeginLoad | saveq / savea / saveb |
| 0x658E10 / 0x659420 | CTutorialScreen::Build / BuildPage | tutorial pages |
| 0x659190 / 0x6592C0 | CTutorialScreen::OnLButtonDown / OnKeyDown | |
| 0x65AEA0..0x65BC90 | CScrollBar / CVScrollBar / CHScrollBar | |
| 0x65BCD0..0x65C000 | CListBoxWin | |
| 0x65C010..0x65C930 | CEditWin | |
| 0x65CC00..0x65DAA0 | CTextListWin + ScrollText_ParseEscape | |
| 0x65E320..0x65EA80 | CTooltipControl | |
| 0x65EAD0..0x65ECB0 | DInputMouse | |
| 0x65ED30..0x65EF80 | CRichEditSurface | |
| 0x578B70 | Game_CollectNamedFloats (named `Game_GetNamedFloat2`, "a lookup", before) | `StringFloatMap_CollectPrefix` 0x460EE0 of the named floats of the connection: every variable that starts with the prefix, for example `q.<zone>` |
| 0x5786A0 | Game_SetRain (named `Game_ForwardToWorldServer` before) | `CWorldServer::SetRain(kind, strength)`; the screens call it with (0, 0) = rain off |
