<div align="center">

<img src="docs/brand/banner.png" alt="Fable II Pub Games: Recompiled for PC" width="100%">

# Fable II Pub Games Recompiled

### Fortune's Tower, Keystone and Spinnerbox, running natively on Windows.

A static recompilation of the 2008 Xbox Live Arcade release, rebuilt as a native PC game with mouse and touch support throughout.

<br>

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<br><br>

[![Release](https://img.shields.io/github/v/release/Uplinkpro/fable2-pub-games-recomp?include_prereleases&label=release&style=for-the-badge&color=B8862B)](https://github.com/Uplinkpro/fable2-pub-games-recomp/releases)
[![Windows](https://img.shields.io/badge/Windows-x64-0078D4?style=for-the-badge&logo=windows&logoColor=white)](#install-with-recomplauncher-recommended)
[![ReXGlue](https://img.shields.io/badge/built%20with-ReXGlue-7D1116?style=for-the-badge)](https://github.com/rexglue/rexglue-sdk)
[![Mouse and touch](https://img.shields.io/badge/mouse%20%26%20touch-supported-3B1F0C?style=for-the-badge)](#controls)

<br>

[**Install with RecompLauncher**](#install-with-recomplauncher-recommended)
&nbsp;&nbsp;•&nbsp;&nbsp;
[What's new](#whats-new-in-this-port)
&nbsp;&nbsp;•&nbsp;&nbsp;
[Controls](#controls)
&nbsp;&nbsp;•&nbsp;&nbsp;
[Building](#building-from-source)
&nbsp;&nbsp;•&nbsp;&nbsp;
[Support](#support-the-project)

</div>

---

## About

Fable II Pub Games is the companion to *Fable II*: three gambling games from Albion's taverns, played for gold with a patron of your own. This project translates the game's original Xbox 360 code into a native Windows program with [ReXGlue](https://github.com/rexglue/rexglue-sdk). It runs your copy of the game directly, with no emulator in between.

> [!IMPORTANT]
> **No game files are included.** You need your own copy of Fable II Pub Games from Xbox Live Arcade. See [Your game file](#your-game-file).

## What's new in this port

Everything from the original is here. On top of that:

- **Native performance.** An x64 program that runs at a steady 60 fps and renders at 720p, 1440p or 4K, in a window or full screen.
- **Mouse and touch everywhere.** Point at any menu item, card, bet spot or on-screen button prompt to highlight it, and click or tap to choose it. Every tutorial can be finished with the mouse alone, and the Escape key opens the pause menu in a game.
- **Achievements.** The game's 12 achievements unlock with their pop-ups and are saved with your progress.
- **Your progress is kept.** Patrons, gold, debt, ratings and settings are saved between sessions.
- **Controller or keyboard.** Any XInput controller works, and a keyboard mode is built in.
- **Every new screen in the game's style.** Message boxes, the achievements screen and unlock pop-ups, and the settings and console screens use the game's own parchment, menu buttons, ornaments and typeface, read from your copy, instead of plain debug windows.

## Install with RecompLauncher (recommended)

[RecompLauncher](https://recomplauncher.com) installs, updates and starts the game for you, sets it up from your own game file, and keeps your saves backed up.

1. **Get RecompLauncher** from [recomplauncher.com](https://recomplauncher.com) and open it.
2. **Find Fable II Pub Games Recompiled** in the catalog and install it.
3. **Pick your game file** on the setup screen. The launcher checks that it's the right game (title ID `5841091D`) before going on.
4. **Press Play.**

The launcher's game page also offers:

| Setting | Choices |
|---|---|
| Window | Game's option, Fullscreen, Windowed |
| Resolution | Game's option, 720p, 1440p, 4K |
| V-Sync | Game's option, On, Off |
| Keyboard as controller | Off, On |

It also has buttons that open your **Saves** and **Logs** folders and clear the **Shader cache**. Everything the game writes stays in the game's `recompdata` folder, so moving, backing up or uninstalling it takes your saves along.

## Your game file

The game is a single Xbox Live Arcade package with no file extension:

```
DC12B022C28B787CA06C53E00E9BE78589894ED558
```

It's in your Xbox 360's content folder (or Xenia's), under `Content\<profile>\5841091D\000D0000\`. Only this release is supported: title ID `5841091D`, version 0.0.1.1. A folder you've already unpacked, holding `default.xex` and `media\`, works as well.

## Manual install

If you'd rather not use a launcher:

1. Download the latest zip from [Releases](https://github.com/Uplinkpro/fable2-pub-games-recomp/releases) and unzip it to a folder on a local drive.
2. Start the game with your game file:

   ```powershell
   fablepub.exe --title.game_root="C:\path\to\DC12B022C28B787CA06C53E00E9BE78589894ED558"
   ```

When started by hand, saves, your profile and achievements go to `%APPDATA%\fablepub\user`, and logs and settings stay next to `fablepub.exe`.

## Controls

### Controller and keyboard

Xbox controllers and other XInput pads work out of the box, and so do PlayStation 4 controllers (DualShock 4) through DirectInput. To play on the keyboard, turn on **Keyboard as controller** in RecompLauncher, or start with `--hid.mnk_mode=true`:

| Key | Button |
|---|---|
| Space | A |
| Backspace | B |
| Enter | Start |
| W A S D | Left stick |
| Shift + arrow keys | D-pad |

### Mouse and touch

The mouse and touch screen work on every screen, alongside the controller.

| Mouse | Touch | Action |
|---|---|---|
| Move over an item | | Highlights it |
| Left click an item | Tap | Chooses it: menu items, cards, Keystone bet spots, banking and pause menu rows |
| Left click a button prompt | Tap | Presses that button ("Spin", "Place Bet", "Bank", "Back", …). "Adjust Bet" raises the bet one step |
| Left click "Odds", "Payouts", "Tips" or "Stats" | Tap | Shows it until your next click |
| Right click, or hold the left button for half a second | Press and hold, then lift | Back (B) |
| Mouse wheel | Swipe up or down | Move up or down; changes the bet in Spinnerbox |
| Drag | Swipe | Move in that direction |
| Middle click | | Y |
| Side buttons (back, forward) | | LB, RB |
| Escape key | | In a game: the pause menu. On a menu: back |

To leave a table, use **Bank → Cash Out & Exit Game**, or press Escape and choose it from the pause menu. On the title screen and on the Spinnerbox machine a click anywhere continues or spins, and while a tutorial page shows a single prompt, a click anywhere answers it.

## Options

These work on the command line (RecompLauncher sets the common ones for you):

| Option | What it does |
|---|---|
| `--title.game_root=<path>` | Your game file or unpacked folder |
| `--ui.fullscreen=true\|false` | Full screen or windowed |
| `--gpu.resolution_scale_x=N --gpu.resolution_scale_y=N` | Render at N × 720p (2 = 1440p, 3 = 4K) |
| `--gpu.vsync=true\|false` | Wait for the display's refresh |
| `--hid.mnk_mode=true` | Keyboard as controller |
| `--fablepub.mouse=false` | Turn mouse and touch input off |
| `--ui.cursor_timeout=<seconds>` | Hide an idle cursor after this long (default 3) |
| `--fablepub.fable2_saves=<folder>` | Your *Fable II* heroes: the Fable 2 recomp's `saves` folder. Pub Games reads and writes those saves in place, after backing them up to `fable2-backups` in your user folder |

## Known limitations

- **No Xbox LIVE features.** Online leaderboards are gone; everything else plays offline.
- **Fable II link.** Your *Fable II* heroes from the Fable 2 recomp appear on character select and play with their own gold and debt, written back into their saves (backed up first). Merge Characters folds a Pub patron into a hero. Hero portraits, and checking the gold in the Fable 2 recomp, are still to be tested ([notes](docs/FABLE2_LINK.md)).
- **Touch.** Single-finger taps, holds and swipes work; multi-finger gestures don't yet. A touch-only player leaves a table through Bank → Cash Out & Exit Game.
- **Language.** The "Exit Game" label is in English; other languages keep the game's own text for that button.

## Building from source

You'll need Windows, the Visual Studio 2022 Build Tools, LLVM 22 or later and CMake.

```powershell
scripts\build-rexglue.cmd             # builds the ReXGlue SDK and applies patches\rexglue
scripts\build-game.cmd Release        # builds fablepub.exe
scripts\package-release.ps1           # packs a release zip (a player build: no testing hooks)
```

Put your game files in `assets\` (unpacked) to run from the build and to give the program the game's icon. The full plan, toolchain notes and reverse-engineering findings are in [PLAN.md](PLAN.md). Further documentation:

- [docs/POINT_AND_CLICK.md](docs/POINT_AND_CLICK.md): how mouse and touch input reach the game's menus and Flash screens
- [docs/LAUNCHER.md](docs/LAUNCHER.md): launcher integration and setup
- [docs/FABLE2_LINK.md](docs/FABLE2_LINK.md): the planned *Fable II* save link

## Credits

- **Lionhead Studios** and **Carbonated Games** for the original game.
- **[ReXGlue](https://github.com/rexglue/rexglue-sdk)** for the recompiler and runtime this port is built on.
- **[RecompLauncher](https://recomplauncher.com)** for installing and running recomps from your own files.
- **The [Xenia](https://xenia.jp) project**, whose research into the Xbox 360 made projects like this possible.

---

<div align="center">

<a id="support-the-project"></a>

## ☕ Support the project

If you enjoy playing the Pub Games again, you can support continued development, testing and new features.

<br>

<a href="https://buymeacoffee.com/Uplinkpro">
  <img src="docs/images/buymeacoffee-qr.png" alt="Buy Me a Coffee QR code" width="220">
</a>

<br><br>

<a href="https://buymeacoffee.com/Uplinkpro">
  <img src="https://img.shields.io/badge/Buy%20Me%20a%20Coffee-FFDD00?style=for-the-badge&logo=buymeacoffee&logoColor=000000" alt="Support Fable II Pub Games Recompiled on Buy Me a Coffee">
</a>

<br><br>

*Scan the QR code or use the button to support development through Buy Me a Coffee.*

</div>

---

## Legal

The code in this repository is under the [MIT License](LICENSE). The ReXGlue SDK keeps its own licence, which the release zip includes.


This is an unofficial fan project. It is not affiliated with or endorsed by Microsoft, Xbox Game Studios, Lionhead Studios or Carbonated Games. *Fable*, the *Fable II Pub Games* logo shown in the banner, *Xbox* and *Xbox Live Arcade* are trademarks of Microsoft Corporation. No game code, art, audio or other copyrighted game content is distributed with the program: you must own the game and provide your own copy.
