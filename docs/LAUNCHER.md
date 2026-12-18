# Launcher: RecompLauncher integration

Players install and run the game through [RecompLauncher](https://recomplauncher.com). It sets the game up from the player's own Xbox 360 package, starts it with the right folders and settings, and backs up saves. The project ships no game files, and no launcher of its own: the earlier plan for a separate `FablePubLauncher` and `fablepub-setup` tool was dropped once RecompLauncher covered the same ground.

Everything RecompLauncher needs is in [`recomplauncher.json`](../recomplauncher.json) at the root of the repo.

## 1. Status (2026-12-18)

- **Release:** v0.1.0 is published on GitHub (`FablePubRecomp-v0.1.0-Windows-x64.zip`), built with `scripts\package-release.ps1` from the player build (`scripts\build-game.cmd Release player`, no testing hooks).
- **Listing:** submitted through recomplauncher.com/submit; waiting on their review. The submission doesn't show on the developer hub yet, so check it there or resend it.
- **Tested:** RecompLauncher 0.95 Beta 2 reads the manifest, runs Easy Setup and starts the game. Checking a release with its "Add a build" feature needs a newer RecompLauncher than 0.95 Beta 2.

## 2. What the manifest sets up

**Inputs**
- `game` (required): the Xbox Live Arcade package, a file with no extension, from the console's or Xenia's content folder under `5841091D\000D0000`. RecompLauncher checks the title ID `5841091D` before accepting it.
- `fable2saves` (optional, a folder): the Fable II saves for the Fable II link (section 4).

**Start:** `fablepub.exe` with `--title.game_root`, `--app.user_root`, `--app.cache_root`, `--app.log_root`, `--app.config_file` under RecompLauncher's data folder for the game, and `--fablepub.fable2_saves`.

**Settings:** window or fullscreen, resolution (720p, 1440p, 4K), V-Sync, and keyboard as controller (`--hid.mnk_mode`). Each has a "Game's option" choice that passes nothing.

**Saves and folders:** `{data}/user` is the save folder RecompLauncher backs up. The game page has buttons to open saves and logs and to clear the shader cache.

## 3. The supported package

The recompiled code was generated from one exact `default.xex`, so only this version runs:

| Item | Value |
|---|---|
| Package | Xbox 360 `LIVE` (STFS) package, XBLA content type `0x000D0000` |
| Title | Fable II Pub Games, title ID `5841091D`, version `0x101`, media ID `6EC93174` |
| Package file | 95,944,704 bytes, SHA-256 `74D5330EC396AF147C23E363F9F3A6EF3752B90427E211A5652F5669E96C3C8F` |
| `default.xex` | 5,480,448 bytes, SHA-256 `F6EE0942256F1F908F745812CD4E6317C8BCE6A8BAF5E30640631BF54BC33A57` |
| Unpacked | 194 files, 94,910,300 bytes |

A console-resigned copy of the same version has a different package hash but the same `default.xex`. Title updates (content type `0x000B0000`) and other versions would need their own recompilation.

## 4. Fable II link

See [`FABLE2_LINK.md`](FABLE2_LINK.md). In short: the player picks Fable II Recomp's install folder or its `saves` folder as "Your Fable II saves". Pub Games then reads and writes those saves in place (no copying), lists Fable II heroes in character select, and backs up a Fable II save before writing to it. Both layouts are found: `<install>\saves` and RecompLauncher's `<install>\recompdata\saves`.

## 5. Without RecompLauncher

The README's manual install still works: unzip the release and start `fablepub.exe` with `--title.game_root` pointing at the package file. For development, `scripts\run-game.ps1` does the same from the build tree.

## 6. Open

- RecompLauncher's review of the submission, and a developer account on recomplauncher.com/dev.
- Checking the v0.1.0 zip with "Add a build" once a RecompLauncher version with that feature is out.
- Other versions of the package (regional or later builds), if any turn up: each needs its own build or a clear "not supported" message.
- Importing heroes from real console saves (`CON` packages) is not planned for now.
