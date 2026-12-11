# Mouse and touch: point-and-click plan

Goal: click or tap the thing you want on every screen, with hover highlighting, while the controller keeps working exactly as before. All of it lives in host code (`src/`); the game's files stay untouched.

## 1. How the game takes input today

Research done on 2026-12-06 (decompiled ActionScript in `%LOCALAPPDATA%\fablepub-recomp\as2`, never committed; generated code; the XUI package).

There are two separate UI technologies, and they take input differently.

**XUI scenes (the menus): 30 scenes in `FablePub.xzp`.**
- Input is keystrokes only. `sub_82135BA8` and `sub_820BC068` call `XInputGetKeystroke` and pass each keystroke to `sub_820E8F58` (`XuiProcessInput`). XUI moves the focus and fires its button handlers itself.
- These control types are used:

  | Control | Scenes |
  |---|---|
  | `XuiNavButton` vertical menus | 10 (main menu, patron menu, Help & Options, Pause, How to Play) |
  | `XuiButton` / `XuiBackButton` prompts and dialog buttons | 25 |
  | `XuiList` | 2 (game list, leaderboards) |
  | `XuiCommonList` | 1 (Controls) |
  | `XuiSlider` | 1 (Settings) |

- Scenes are authored at 1280×720. The layout is in the XUR v5 files (`XUIB` with `STRN`/`VECT`/`QUAT`/`DATA` sections).

**Flash movies (Scaleform GFx, ActionScript 2).** These are the three games, the card grids for character select and the tables (`Character.swf`, `GameGallery.swf`), and all in-game overlays (bank, payouts, standings, tips, pause menus).
- The host polls the pad in `sub_82134E40`. Each frame, `sub_8213F2E8` pushes it into the movie with `Invoke("pubGame.SetPadValue", 8 args)` through `sub_820A7980`. START calls `pubGame.ActivateShimPause`.
- The ActionScript reads only `GamePad` getters (`BtnAPressed`, `DPadLeft`, `LeftThumbUp`…). The movies contain **no mouse handlers**. However, the Scaleform runtime in the executable has full Flash mouse support compiled in (`onPress`/`onRelease`/`onRollOver`, `Mouse`, `hitTest`, `_xmouse`).
- The movies already have functions that select things directly. These are what a click should call:

  | Movie | Selection functions |
  |---|---|
  | Keystone | `Keystone.JumpToNewLocation(id, fade, group)` moves the bet cursor to a spot (then A bets) |
  | Card grids (character select, table variants) | `CardMenu.SelectCard(...)`, `CardActivated()`, `NavigateBack()` |
  | Fortune's Tower | `WizardsTower.SetAllButtons`/`SetButtonText`/`PressButtonAnimation` (the on-screen Deal / Take Offer / Push On / Cash Out buttons) |
  | Spinnerbox | `MageDice.ShowButtons`, `UpdateBetAmount` |
  | Overlays | `OverlayManager.BankingMenu`/`SelectBankingOption`, the `Shim*Menu` family |

**Host side.** ReXGlue's `IUISystem::AddEventListener` delivers every mouse button, motion and wheel event, plus `TouchEvent` (down, move, up and cancel, with pointer IDs), to title code. Scripted pad and keystroke injection already exists (`src/diag_hooks.cpp`) and is reusable for clicks that become button presses.

## 2. Design

```
window events (mouse / wheel / touch)
        │  IUISystem::AddEventListener (UI thread)
        ▼
 Pointer service ── window px → guest 1280×720 (letterbox aware), gestures, queue to the guest thread
        │
        ▼
 Router ── which UI owns the frame: active XUI scene, active Flash movie, overlay
        │
   ┌────┴──────────────┐
   ▼                   ▼
 XUI adapter        Flash adapter
 hit-test elements  hit-test clips through GFx Invoke(...hitTest)
 focus + A press    call the movie's own select functions, or pulse pad buttons
```

**Pointer service** (`src/pointer.cpp`):
- Registers an `IUIEventListener` and converts window coordinates to the 1280×720 guest space, taking letterboxing and resolution scale into account.
- Keeps hover, button and wheel state, and hands events to the guest thread through a lock-free queue. The game reads input on its own thread, so nothing is applied from the UI thread.
- Hides the cursor after a few seconds of controller input and shows it again on mouse movement.

**Global shortcuts** work on every screen, including ones not yet mapped:
- right click = B
- wheel = D-pad up/down
- middle click = Y
- side buttons = LB/RB
- a left click on title and "Press A" screens = A

**Flash adapter:**
- Learns which movie is active by hooking the per-screen update `sub_8213FC00` (it holds the movie pointer at `+44`).
- For each screen there is a table of clip paths from the decompiled code (bet spots, cards, prompt buttons, overlay rows). Hit-testing invokes `MovieClip.hitTest(x, y, true)` on those paths through the same GFx `Invoke` the host already uses.
- **Hover** calls the select function (`JumpToNewLocation`, `SelectCard`, overlay row select). **Click** then pulses A through the existing pad injection, so the game's own logic, sounds and animations run unchanged. Clicking an on-screen prompt pulses that prompt's button.
- *Fallback if `Invoke` cannot reach `hitTest`:* inject a small ActionScript layer that adds `Mouse.addListener` and `onRelease` handlers. The modified `.swf` would be served from an override folder, leaving the originals alone. The host would then feed Scaleform native mouse events through the movie's `HandleEvent` (its vtable slot found from the known `Invoke` slot `+68`).

**XUI adapter:**
- Learns the current scene by hooking the scene navigation functions that reference each `*.xur` name (for example the `MainMenuScene.xur` references at `0x820A9008` and `0x820B58F4`).
- Hit-tests by walking the live element tree with XUI's own API: get first child / next sibling, bounds, full transform, is-shown. On a hit it sets focus on the element (`XuiElementSetFocus`) and sends an A keystroke through the existing injection, so XUI fires the normal handlers.
  - **Hover** = focus, as on PC menus. The **wheel** scrolls lists with up/down keystrokes, a **click on a list row** sets the current selection and then presses A, and **dragging on the slider** sends left/right.
- The XUI API is statically linked without names. A spike identifies the needed functions from anchors already known: `XuiElementGetChildById` `0x820EA640`, `XuiProcessInput` `0x820E8F58`, `XuiRegisterTypeface` `0x820FE950` and the string-table loader `0x820EB828`, plus the game's own calls into XUI (the Carbonated framework around `0x82135000`–`0x8213B000`).
- *Fallback:* parse the XUR v5 files offline for element rectangles and navigation order, then reach the clicked control with arrow keystrokes from the current focus.

**Touch:**
- Milestone 1 uses SDL's mouse emulation: a tap is a left click and a swipe a left drag. The SDK's SDL driver drops finger events today (`src/ui/sdl3/sdl3_ui_driver.cpp` has no `SDL_EVENT_FINGER_*` case), so multi-finger gestures need an SDK patch that delivers them as `TouchEvent`. Then SDL's mouse emulation for touch is turned off to avoid double events.
- Tap = click; swipe = D-pad steps (on lists, scroll); long press = B, like Windows' press-and-hold right click (changed from Y: B is needed far more often, and touch has no right button); two-finger tap = START (pause), once finger events arrive. Y and the other buttons: tap their on-screen prompts (milestones 3 and 4).
- Touch targets get a small hit-slop, because the art was designed for a pad.

**Settings:** `fablepub.mouse` (on by default, milestone 1) and `fablepub.touch` (on by default), plus `fablepub.hover_selects` (on) for players who prefer click-only. The title layer also defaults `ui.cursor_timeout` to 3 seconds.

## 3. Screen inventory

| Screen | Technology | Point-and-click behaviour |
|---|---|---|
| Logo / title ("Press A") | XUI | click anywhere = A |
| Main menu, patron menu, Help & Options, Pause, How to Play selection | XUI `XuiNavButton` | hover focuses, click selects |
| Message boxes (1/2/3 buttons), Upsell, Bank, Transfer | XUI `XuiButton` | click the button; right click = B |
| Game list, Leaderboards | XUI `XuiList` | hover/click rows, wheel scrolls |
| Settings | XUI `XuiSlider` | drag the slider, click to set |
| Controls | XUI `XuiCommonList` | wheel / drag scroll |
| Character select, table variant grid | Flash `CardMenu` | hover = `SelectCard`, click = `CardActivated`, right click = `NavigateBack` |
| Fortune's Tower table | Flash | click Deal / Take Offer / Push On / Cash Out; wheel or +/- for the bet |
| Keystone table | Flash | hover arch numbers and inside bets (`JumpToNewLocation`), click = bet, right click = undo, wheel or LB/RB = bet size |
| Spinnerbox | Flash | click Spin, wheel or +/- for the bet, click Payouts / Bank / Stats |
| Overlays (bank, payouts, standings, tips, pause shim menus, tutorial pages) | Flash `OverlayManager` | click rows and Continue/Back prompts |

## 4. Milestones

1. **Pointer service and global shortcuts.** Usable mouse and touch on every screen through button mapping. Small (hours).
2. **Flash bridge spike.** Hover and click the Spinnerbox prompts through `Invoke` + `hitTest`, which settles `Invoke` versus the `.swf`-override fallback. About a day.
3. **Flash screens.** Spinnerbox, Fortune's Tower, Keystone, the card grids and the overlays. Several days, mostly the per-screen clip tables.
4. **XUI spike, then all XUI scenes.** Identify the element API, then add generic hit-testing and focus, lists, slider and dialogs. 2–4 days.
5. **Touch gestures and cursor behaviour.** Plus the settings. About a day.
6. **Validation.** Extend `FABLEPUB_INPUT_SCRIPT` with `move:x,y`, `click:x,y` and `wheel:n` so every screen has a scripted mouse session with captures, and rerun the controller sessions to make sure nothing regressed.

Estimates are rough and assume the spikes in milestones 2 and 4 go the primary way.

### Milestone 1 status (2026-12-06): done

- **Virtual pad** (`src/virtual_pad.{h,cpp}`, always built). It owns the game's three input hooks, which used to be diagnostics only: `XInputGetState` (`sub_82197710`), `XInputGetKeystroke` (`sub_82197740`) and `XInputGetKeystrokeEx` (`sub_82197720`). Virtual buttons are ORed into user 0's pad state, and keystrokes (with repeat) are synthesized from their changes, as the runtime's `KeystrokeSynth` does for a real pad. Presses play on independent lanes (one per mouse button, one for wheel and drag steps, one for scripts).
- **What the game polls.** The keystroke paths are polled once per frame on every screen. `XInputGetState` is polled only on the Flash screens (by `sub_820A1090` for the active user and by `sub_8213FC00`/`sub_8213FE00` for the screen), and not at all on XUI-only menus. The game ignores `dwPacketNumber` and finds presses from `wButtons` changes. So a press stays down until each path the game is currently polling has seen it: at least 70 ms when the Flash screens poll the pad (their movies sample on their own, slower frames), and two frames on keystroke-only menus. That keeps a menu press from still being held when the next screen starts reading the pad. This fixed the old "both paths react twice" problem of scripted input.
- **Pointer layer** (`src/pointer_input.{h,cpp}`): an `IUIEventListener` registered at title launch. It maps window pixels to the 1280×720 layout with the presenter's own fit (`ComputePresentRect`, honouring `gpu.present_letterbox`). Global shortcuts: click or tap = A (on release), long press = B, drag or swipe = one D-pad step per 96 layout pixels, wheel = D-pad up/down (tilt = left/right), right = B, middle = Y, back/forward = LB/RB. The click that focuses the window is skipped, and nothing reaches the game while a runtime overlay holds input (`IsExclusiveInputActive`).
- **Test tooling.** `FABLEPUB_INPUT_SCRIPT` (`scripts\run-game.ps1 -InputScript`) also takes pointer actions in layout coordinates (`click@640x360`, `hold@…`, `rclick`, `mclick`, `x1click`, `x2click`, `wheel@-1`, `drag@100x360>900x360`), played through the pointer layer. `-Mouse` posts real window messages instead (`tools\post-mouse.ps1`), which tests the SDL → listener → mapping path without moving the cursor.
- **Checked** (Debug, scripted and posted-message sessions with captures): click past "Press A"; wheel and click through the main menu, Leaderboards' sign-in dialog, right click to cancel; patron menu → Last Played Game → Spinnerbox; click to spin (gold 100 → 99); drag steps; long press backs out of the patron menu; plain scripted `A`/`DOWN` (both paths) move exactly one step. A posted click at the centre of the 3840×2160 window maps to layout (640, 360).
- **Not checked yet:** a real touch screen and a real mouse by hand.

### Milestones 2–4 status (2026-12-06): done, with the gaps listed below

Hover highlights and clicks choose on every screen type. The pointer layer now hands hovers and clicks to the guest thread (`pnc::Hover`/`pnc::Click`), and `src/point_and_click.cpp` applies them right before the game's XUI input pump (`sub_820BC068`, hooked). A scene with menu items of its own is driven by XUI; one with only button prompts (the card grids, the games) by its Flash movie (`src/flash_pointer.cpp`).

**XUI internals** (`src/xui_tree.{h,cpp}`, read-only, from the generated code):
- Handles: the low 16 bits index the table at `0x82507E48` (block pointers, 512 entries of 12 bytes per block, count at +544); an entry holds the generation, a valid bit and the object record. Records, one per class layer, chain through +4: +0 the layer's handle, +12 the object (its +0 is the object handle), +24 the class handle, +32 the class data (`sub_820F85C8`, `sub_820F8080`, `sub_820F7648`).
- Element data: id +4, width/height +12/+16, first/last child +24/+28, next/previous sibling +32/+36, parent +40, position +48, scale +60, pivot +88, flags +240 (0x1 shown, 0x4 disabled). API functions next to `XuiElementGetChildById` (`0x820EA640`): GetFirstChild `0x820EA2B8`, GetPosition `0x820EA4C0`, GetId `0x820EA5E8`.
- Class handles live in globals filled by XuiRegisterClass (`0x820F7238`): Element `0x825121C4`, Control `0x825121D0`, Scene `0x825121D8`, Button `0x825121DC`, NavButton `0x825121E0`, BackButton `0x825121E4`, Checkbox `0x825121E8`, ListItem `0x82512204`, List `0x82512210`, Image `0x82512230`, Text `0x825121BC`, Label `0x825121C0`.
- Focus: per user at `0x82513A30 + 4·user`, else the shared slot `0x82512260` (XuiProcessInput `sub_820E8F58`). Menus use one or the other, so focus is set through the slot in use with XUI's own `sub_820E8B18(handle, user, 0)` (it falls back to children that can take focus).
- Scenes are 1400×900 at (200, 200) in an 1800×1300 canvas that the game shows at 0.72, centred: layout = 0.72·p + (−8, −108).
- Targets: shown, enabled Buttons/Checkboxes/ListItems/Edits in the focused element's scene. A button whose visual is `Button_A_Overlay`, `Button_B_Overlay`, … is an on-screen prompt and presses its pad button; `XuiButtonOffscreen` input catchers are skipped. Hit areas are the control plus its shown pictures (for prompts: icon and text).

**Flash internals** (`src/flash_movie.{h,cpp}`):
- GFx 2.x `GFxMovieView` through its vtable (`GFxMovieRoot`, `0x82051C30`): SetVariable +44, GetVariable +48, Invoke(path, result, format, …) +68, Invoke(path, result, args, count) +72; slot 0 is the deleting destructor (`sub_82427320`, hooked to forget dead movies). GFxValue is 16 bytes: type at +0 (2 boolean, 3 number, 4 string), value at +8. Calls run on the guest thread with scratch space carved below the guest stack pointer, and every register is restored afterwards.
- Movies are remembered when `sub_821454A0` creates them (menus) and when the game screen's update (`sub_8213FE00`) shows its movie at +44 (the games). The pointer drives the newest live movie other than the menu background and the logo.
- The movies share XUI's 1800×1300 stage and view transform, so a layout point maps straight to the stage coordinates Flash's own `hitTest(x, y, true)` takes.

**Flash adapters** (`src/flash_pointer.cpp`):
- *Card grids* (CardMenu: table variants, patrons, inventory, concept art): `hitTest` on `_root.CardMovie<n>` finds the card (offset by `CardSetData<set>.StartingCardIndex` inside a card set); the selection is walked there with the menu's own `_root.cardMenu.Left/Right/Up/Down`, planned with CardMenu's wrap rules, so animations and sounds are the D-pad's. A click selects, then presses A once the selection has arrived. The gallery's tutorial question (`_root.TutorialChoice`) takes clicks on its two prompts.
- *Game prompts*: Spinnerbox and Keystone show legends `_root.button1..5` whose icon picks its button by frame label (`"a"`, `"b"`, `"x"`, `"y"`, `"lt"`, `"rt"`); AS2 has no `_currentlabel`, so the frames are learned once per movie by stepping one icon through the labels and back within a single call. Fortune's Tower uses `_root.<A|B|X|Y|LT|RT|LS>button` and `…ButtonText`; the icon says whether a prompt is up (labels keep hit-testing when emptied), and the stick prompt ("Adjust Bet") steps the bet up like pushing the stick. Its tutorial hides those prompts (`SetButtonText` returns early) and shows its own panel, `_root.foregroundclip.Tutorial.TClip` with `A|B|LS|LT` prompts; the game waits for the panel's prompt and takes no other input, so while it shows one prompt any click answers it, and the last step's two (End Tutorial, Tips) need a hit. Keystone's notice prompt (`_root.notice.button1`, "Inside Bets") too. Games are told apart by class constants (`legendFadeTime` 0.25 in MageDice, 250 in Keystone; `YButtonText` in WizardsTower).
- *Prompt rows* (legends, overlay prompts): a prompt's hit area includes its label's fixed-width text box, which reaches under the next prompt's icon (Keystone's "Place Bet" hit "Odds", Spinnerbox's "Spin" hit "Adjust Bet"). So a click picks the nearest row of icons (Spinnerbox has two), and each prompt owns the strip from its icon's left edge to the next icon's, shown or not; icon positions come from the `_x`/`_y`/scale chain down from `_root`.
- *Trigger prompts* (LT/RT: odds, payouts, tips, stats): the games show those overlays only while the trigger is held, so a click holds the trigger (`vpad::Lane::kPointerLatch`) until the next click, which only lets it go.
- *Escape*: Start in a game (its pause menu, the only way out besides Bank → Cash Out & Exit Game), B on the menus.
- *Keystone bet spots*: the highlight clips `_root.overs.<name>over` are the hit areas (ids 0–15 arch, 16–45 inside; only the current group). Hover calls `pubGame.JumpToNewLocation(id, false)` and resets the bet-repeat flags as `Keystone.Bet` does; a click bets on the spot (A), moving there first when needed.
- *Spinnerbox*: a click that hits no prompt spins (A).
- *Overlay menus* (OverlayManager, all games: banking, pause, cash-out, merge, settings, tutorials…): `_root.overlays.overlay_*` with rows `line<N>`, highlight `select<N>` and prompts `button1..3`. The menus only redraw their highlight when their own navigation moves, so hover steps there with real D-pad presses (pad state only, one per 140 ms); a click on a row moves there and then presses A. An open overlay takes every click.

**Checked** (Debug and Release, scripted pointer sessions with captures): main menu, patron menu and Select Game hover and click; Leaderboards' dialog; the "B Back" prompt; a click on empty space does nothing; the variant grid (hover cards 6 and 9, click card 2 flips its info, a locked card stays locked); Spinnerbox (click the Spin and Bank prompts, banking rows by hover, Cancel prompt); Keystone (hover arch stones 12 and 6, click to bet on 6 and on 15: gold 100 → 95 → 90); Fortune's Tower (click Deal, then Bank); the Cow and Corset (Spinnerbox) tutorial's first steps and the whole Fortune's Tower tutorial by clicks alone (Release, 2026-12-06: Adjust Bet to 15, two hands, Take Offer, End Tutorial back to the gallery); every Keystone legend (Place Bet, Odds held, Bank, Stats held), Bank → Cash Out & Exit Game, Escape → pause menu and back; Spinnerbox Adjust Bet, wheel, then Spin by label and by icon (2026-12-07).

### Closing the gaps (2026-12-09/10)

- **Bet buttons** (`flash_pointer.cpp` publishes `BetButtons`, `fable_skin.cpp` draws them): a slim board in the bet panel's own style beside Fortune's Tower's `BetInfo`, Spinnerbox's `betStats` and Keystone's `spaceStats`, shown while the pointer is in use and the game takes bets (Fortune's Tower: its stick legend or the tutorial's bet step; Spinnerbox: its "Adjust Bet" legend; Keystone: a spot is chosen). The chevrons step the bet as the stick or D-pad does (Keystone: A and B on the chosen spot). The panels' plates are read from the SWFs: the clips' bounds include drop shadows and sparkles. Hidden while an XUI menu sits over the table (`SetMenuOver`).
- **Overlay names**: OverlayManager attaches its alerts by instance name, `overlay_quitgame` ("Are you certain?"), `overlay_needchips` and `overlay_star`, which come first in the list since they open over the menus. Lines of text in a dialog (`line<N>` without `select<N>` highlights) are not rows.
- **Sliders**: Pay Debt (`TransferScreen.swf`: `_root.overlay_banksub`, value `_root.cardMenu.bankSliderDelta`), the tables' bank (`pubGame.overlayManager.bankSliderDelta`) and their Flash settings: a press on the bar sets the value there and a drag follows (`pointer_input` hands the press to `pnc::Slide` instead of D-pad steps), and the wheel nudges it. XUI sliders (`XuiSlider` visuals: the Settings volumes) are walked to the pointer with their own left and right steps, one each time the knob has moved, so the scene applies each change as it does for a pad.
- **Pay Debt** prompts press B and A (a click there used to be A, so Cancel paid). Clicks elsewhere on it do nothing.
- **Stats card** (`StatsCardOpen`: Character.swf's `triggerToggle` on the show or bank screen): the dimmed menu under it takes no hover or click, any click puts it away (B, or letting go of the held trigger; a second click within 0.7 s waits), and the menu's own Back prompt is drawn lit over the dimmed one (`LitPrompt`: its picture, and its label from `xui::ControlText`, the game font at 32 scene units).
- **XUI prompts** answer on their label too: XUI draws it with a text presenter (`text_*`), sized here from the label's length so neighbouring prompts don't overlap.
- **Carousels**: a list that shows one item across a wide strip (Controls' game list) steps left or right by which half is clicked.
- **Change Character**: hover selects the card under the pointer directly (`MoveSelection`), so cards never flip on the way.
- **Test runs** (`scripts\run-game.ps1`) play on a fresh copy of `%APPDATA%\fablepub\user` each run (`-KeepTestSave` keeps the copy, `-RealSave` uses the real saves): sitting at a table borrows chips, and a run that is cut off leaves them as debt.

**Checked** (Release, scripted pointer sessions with captures): bet buttons in all three games (Spinnerbox 1 → 4 → 3; Keystone up to the arch's limit of 10; Fortune's Tower's tutorial bet step); Pay Debt (slider click and drag, wheel, Cancel without saving); Get Chips slider and Confirm (chips 100 → 309); the Settings volumes (Sounds 5 → 1 by click, Music 5 → 10 by drag); Controls' game list; View Stats and the held Stats prompt; Reset Patron's Cancel; Keystone's "Are you certain?" Cancel; the inventory, concept art and merge cards; Keystone's inside bets (hover Pair, Run, Trips; bet on Pair, then raise it).

**Gaps:**
- Flash prompts have no hover highlight (the game has none for them either).
- Touch: single-finger taps, holds and swipes through SDL's mouse emulation; multi-finger gestures still need the SDK patch. A real touch screen and a real mouse by hand are still to be tried.

## 5. Risks

- **GFx `Invoke` may not reach built-in methods by path** (`_root.x.hitTest`). Milestone 2 checks this first; the override fallback is ready.
- **The XUI API has no names.** If identification takes too long, use the offline XUR layouts and keystroke navigation.
- **Coordinates:** letterboxing, `gpu.present_letterbox`, resolution scale, and Keystone's `AdjustForScreenSize` all need to map correctly; check them per screen with captures.
- **Threading:** pointer events arrive on the UI thread, but the game must act on them on its own thread at a frame boundary. Do that through the queue, never by calling into guest code from the UI thread.
- **Controller and mouse together:** the last-used device wins the highlight; never fight the pad's focus while the mouse is still.
