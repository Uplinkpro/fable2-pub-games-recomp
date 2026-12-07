# Fable II Pub Games Recompiled

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A static recompilation of **Fable II Pub Games** (Xbox Live Arcade, 2008) to Windows, built with [ReXGlue](https://github.com/rexglue/rexglue-sdk). Fortune's Tower, Keystone and Spinnerbox play natively, with no emulator.

**No game files are included.** You need your own copy of the game.

## How to play

1. **Get your copy:** the Fable II Pub Games package from your Xbox 360. It is one file with no file type (`DC12B022C28B787CA06C53E00E9BE78589894ED558`), in the console's or Xenia's content folder under `5841091D\000D0000`. Only this version is supported: title ID `5841091D`, executable version 0.0.1.1.
2. **With RecompLauncher:** install the recomp, pick that file on the setup screen, and press Play.
3. **By hand:** unzip the release anywhere on a local drive and start it with your package:

   ```
   fablepub.exe --title.game_root=C:\path\to\DC12B022C28B787CA06C53E00E9BE78589894ED558
   ```

   An already unpacked folder (holding `default.xex` and `media\`) works as well.

### Where it keeps your files

- Started by hand: saves, profile and achievements in `%APPDATA%\fablepub\user`; logs and settings next to `fablepub.exe`.
- Started by RecompLauncher: everything in the game's `recompdata` folder.

The main menu's "Return to Arcade" is "Exit Game" here, and it closes the game (English text; other languages keep the game's own label). Leaderboards is removed from the main menu and the in-game pause menu: it needed Xbox LIVE and could only show an empty "not signed in" dialog. The app and its window use the game's own icon, built from your game files (`assets\FablePub.png`) when you build.

### Controls

Any XInput controller works. To play on the keyboard, start with `--hid.mnk_mode=true`: Space is A, Backspace is B, Enter is Start, WASD is the stick, and Shift with the arrow keys is the D-pad.

A mouse or a touch screen works on every screen, alongside the controller. Point at a menu item, card, bet spot or button prompt to highlight it, and click or tap it to choose it:

| Mouse | Touch | Does |
|---|---|---|
| Move over an item | | Highlights it |
| Left click an item | Tap it | Chooses it (menu items, cards, Keystone bet spots, banking and pause menu rows) |
| Left click a button prompt ("A Spin", "B Back", "Y Bank", "Adjust Bet", …) | Tap it | Presses that button ("Adjust Bet" raises the bet one step) |
| Left click "Odds", "Payouts", "Tips" or "Stats" | Tap it | Shows it until the next click (the controller holds LT or RT for these) |
| Escape key | | In a game: the pause menu (Resume, Help & Options, Cash Out & Exit Game). On a menu: back |
| Right click, or hold the left button half a second | Press and hold half a second, then lift | B (back) |
| Wheel | Swipe up or down | Move up or down (Spinnerbox: change the bet) |
| Drag | Swipe | Move in that direction |
| Middle click | | Y |
| Back / forward side buttons | | LB / RB |

A click on empty space does nothing, except on the title screen and on the Spinnerbox machine, where it is A (continue, spin), and while a tutorial page shows one prompt, where it answers that prompt. Turn it all off with `--fablepub.mouse=false`. An idle cursor hides after 3 seconds (`ui.cursor_timeout`).

## Building

See [PLAN.md](PLAN.md). In short: Visual Studio 2022 Build Tools, LLVM 22 and CMake; then `scripts\build-rexglue.cmd`, which builds the SDK and applies `patches\rexglue`, followed by `scripts\build-game.cmd Release` and, for a release zip, `scripts\package-release.ps1`.
