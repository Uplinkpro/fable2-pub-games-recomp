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
- Uses `TouchEvent` directly, with SDL's mouse emulation for touch turned off to avoid double events.
- Tap = click; drag on lists = scroll; two-finger tap = B; long press = Y, for screens whose prompts use Y (Bank).
- Touch targets get a small hit-slop, because the art was designed for a pad.

**Settings:** `fablepub.mouse` (on by default) and `fablepub.touch` (on by default), plus `fablepub.hover_selects` (on) for players who prefer click-only.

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

## 5. Risks

- **GFx `Invoke` may not reach built-in methods by path** (`_root.x.hitTest`). Milestone 2 checks this first; the override fallback is ready.
- **The XUI API has no names.** If identification takes too long, use the offline XUR layouts and keystroke navigation.
- **Coordinates:** letterboxing, `gpu.present_letterbox`, resolution scale, and Keystone's `AdjustForScreenSize` all need to map correctly; check them per screen with captures.
- **Threading:** pointer events arrive on the UI thread, but the game must act on them on its own thread at a frame boundary. Do that through the queue, never by calling into guest code from the UI thread.
- **Controller and mouse together:** the last-used device wins the highlight; never fight the pad's focus while the mouse is still.
