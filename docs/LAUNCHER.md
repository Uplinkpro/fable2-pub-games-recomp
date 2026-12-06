# Launcher: set up and run the recomp from your own game package

Goal: a player points the launcher at their own copy of Fable II Pub Games, and it checks the copy, unpacks it to the right place, sets everything up and starts the game. The launcher never contains, downloads or shares game files. It ships only fingerprints (hashes) of the supported version.

## 1. What it accepts

The supported version, recorded from the user's package on 2026-12-06:

| Item | Value |
|---|---|
| Package | Xbox 360 `LIVE` (STFS) package, XBLA content type `0x000D0000` |
| Title | Fable II Pub Games, title ID `5841091D`, version `0x101`, media ID `6EC93174` |
| Package file | 95,944,704 bytes, SHA-256 `74D5330EC396AF147C23E363F9F3A6EF3752B90427E211A5652F5669E96C3C8F` (named `DC12B022C28B787CA06C53E00E9BE78589894ED558` on the console) |
| `default.xex` | 5,480,448 bytes, SHA-256 `F6EE0942256F1F908F745812CD4E6317C8BCE6A8BAF5E30640631BF54BC33A57` |
| Unpacked | 194 files, 94,910,300 bytes |

**What `default.xex` must be.** The recompiled code was generated from this exact executable, so the launcher accepts a package only if its `default.xex` matches this hash. The package hash is only a fast first check. A console-resigned copy of the same version fails it but still passes on the `default.xex` hash.

**Ways the player can supply it:**
- the package file under any name, picked or dropped onto the window;
- a Xenia content folder (`content\…\5841091D\000D0000\<package>`), found by searching the chosen folder;
- an already-unpacked folder that contains `default.xex` and `media\`.

The launcher identifies a package by its header (magic, title ID, content type), not by its file name.

**What it refuses, with a clear reason:**
- **title updates** (content type `0x000B0000`) and other versions: they would need their own recompilation;
- other games;
- damaged packages: the STFS hash tables fail, or the file is truncated.

## 2. Setup steps

1. **Identify** the package header and show the title, version and size.
2. **Verify** the STFS block hashes as it reads, then hash `default.xex`.
3. **Pick a location** on a local drive. The default is `%LOCALAPPDATA%\FablePub\game` on Windows, or next to the program when that is local and writable. Warn on network drives: running from the `\\RETRO-TOWER` share booted 10–15× slower in testing.
4. **Check free space** (about 100 MB), then **unpack**.
5. **Check the result** against a shipped manifest of the 194 file names, sizes and SHA-256 hashes (hashes only, no content).
6. **Write the config**, `fablepub.toml` next to the executable, with `title.game_root`. Saves stay in `%APPDATA%\fablepub\user`, as in the current build.
7. **Optional: set up the Fable II link** (section 4).
8. **Launch.**

**Repair** re-runs steps 2 and 5 on an existing install and offers to unpack again. **Remove game files** deletes the unpacked copy but keeps saves.

## 3. What the launcher does besides setup

- **Play**: starts `fablepub.exe` with the configured game folder. When the launcher handles the Fable II link, it syncs before the game starts and after it exits.
- **Settings**: window or fullscreen, resolution scale, controller / keyboard / mouse and touch options (`docs/POINT_AND_CLICK.md`), audio. These are written to the same config the game reads.
- **Saves**: open the save folder, make a backup (a zip with a timestamp), restore a backup.
- **Report a problem**: collect the latest logs and the config into a zip, without saves or game files.
- **Updates**, once the project publishes releases: check, download the new program files and keep saves, settings and game files, as the Fable 2 recomp's launcher does.

The game itself checks its setup at startup: when the game folder is missing or `default.xex` does not match, it shows a message pointing to the launcher instead of failing later.

## 4. Fable II link (see `docs/FABLE2_LINK.md`)

**Tested on 2026-12-06:** with a Fable II save placed as a real folder at `<user>\B13EBABEBABEBABE\4D5307F1\00000001\Hero000\`, Pub Games lists it (through `XamContentAggregateCreateEnumerator`), mounts it and shows the hero "King" in character select. A directory junction at that path was not followed by the runtime.

**Recommended: sync around each session.**
- The launcher knows where the Fable 2 recomp is (a folder picker that looks for `fable_2.exe` and `saves\`). Before **Play**, it copies the Fable II saves (`saves\<XUID>\4D5307F1\`) into Pub Games' user folder.
- After the game exits, it copies back any Fable II save Pub Games changed: `Fable2PubInfo.xml`, gold and debt.
- Each copy-back first backs up the Fable II save. If the Fable II side changed in the meantime, it asks instead of overwriting.

This needs no runtime change and works with both games closed or open one at a time.

**Later options:** fix junction or symlink handling in the runtime and link instead of copying, or point Pub Games straight at the Fable 2 recomp's save folder.

**Also useful:** import a hero from a real console save (a `CON` package such as `Hero000`). This needs the "male" STFS layout, which both `rexglue vfs dump` and `tools/stfs.py` currently mishandle for non-contiguous files.

## 5. How to build it

**Decided (2026-12-06): SDL3 + Dear ImGui in C++, as a ReXGlue app with no game.**

The SDK's `rex::app::App` has a running phase where "window, input, audio, UI and overlays work, with no title". `IUISystem::AddDialog` and `AddOverlays` draw our own ImGui windows. The SDK's prompts include native file and folder pickers with type filters (`include/rex/ui/dialog.h`). So `FablePubLauncher` is an `App` subclass in this CMake project, linked to the installed SDK (`rex::app`, `rex::sdk`), with the same window, renderer and styling as the game's overlays and no extra runtime to ship. SDL3 and ImGui are not exported as separate CMake targets; they come through the SDK's UI layer, and that is the only way the launcher uses them.

The setup logic sits in a C++ library that the launcher and a command-line tool share:
- **`fablepub-setup`** (command line): `identify`, `verify`, `install`, `repair`, `link-fable2`, `sync-in`, `sync-out`, `backup`. It is scriptable, testable and usable from our own scripts. It replaces `rexglue vfs dump` and `tools/stfs.py` for players: a C++ STFS reader with hash-table checks, covering both the female layout (packages) and the male layout (console saves).
- **`FablePubLauncher`** (GUI): a single window with a first-run wizard and the Play, Settings and Saves pages, built as above. It is cross-platform wherever ReXGlue is.

(Considered and set aside: an Avalonia (.NET) launcher calling `fablepub-setup`. It would need a .NET runtime and a second toolchain.)

**Licensing note:** the `rexglue` command-line tool is GPL-2.0-or-later, so the launcher should not ship it. Write our own STFS reader instead (about 300 lines).

## 6. Milestones

1. **`fablepub-setup identify/verify/install`.** Test with the user's package, a renamed copy, a truncated copy and a wrong title.
2. **Startup check in `fablepub.exe` and config writing.** `scripts\play.ps1` then becomes a thin wrapper.
3. **GUI launcher:** first-run wizard, Play, Repair, Remove.
4. **Fable II link:** folder picker, sync in and out with backups, conflict prompt. Then test merge and gold transfer end to end with the test hero.
5. **Settings, save backups, problem reports.**
6. **Packaging:** one folder or zip with the game, the launcher and licenses; update checks once releases exist.

## 7. Open questions

- Are there other versions of this package (regional or later builds) that people own? Each needs its own recompiled build or a clear "not supported" message.
- Should importing heroes from console saves (`CON` packages) be in the first version, or later?
- Install location preferences: next to the program (portable) or per-user (`%LOCALAPPDATA%`)?
