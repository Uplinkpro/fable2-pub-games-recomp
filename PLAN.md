# Fable II Pub Games: static recompilation plan

Goal: a native Windows build made by recompiling the game's PowerPC code to C++ ahead of time and running it against a host runtime. Players supply their own game package; nothing from the game is ever committed or published.

## 1. What we are recompiling

Findings from `rom/DC12B022C28B787CA06C53E00E9BE78589894ED558` (inspected 2026-12-05 with `tools/stfs.py` and `tools/xex.py`):

| Item | Value |
|---|---|
| Container | Xbox 360 `LIVE` (STFS) package, female layout, Xbox Live Arcade content type `0x000D0000` |
| Title | Fable II Pub Games, title ID `5841091D`, version `0x101` |
| Executable | `default.xex` (XEX2, original name `FablePub.exe`), 5.48 MB |
| XEX format | encryption 1 (retail AES), compression 1 (basic, not LZX) |
| Image | base `0x82000000`, size `0x550000`, entry `0x82197AC8`, 64 KB pages |
| Sections | code 4.25 MB (`0x820A0000`-`0x824E0000`, about 1.1M instructions), rodata 0.81 MB, data 0.25 MB |
| XDK | 2.0.7645.0 (2008): XAPI, D3D9 (LTCG), D3DX9, XGraphics, XUI (runtime, render, HTML), XACT, X3DAudio, XAudio, XOnline, libcpmt |
| Imports | `xboxkrnl.exe` 286 records, `xam.xex` 94 records |
| Audio | XACT: `FablePub.xgs`, `MainSoundBank.xsb`, `MainWaveBank.xwb` (332 entries, all XMA, mono and stereo) |
| UI shell | XUI package `media/FablePub.xzp` |

### The game logic is ActionScript 2

The three games are Flash 8 SWFs with ActionScript 2 code (170-240 KB of AS2 bytecode each): `games/keystone`, `games/wizardstower` (likely Fortune's Tower) and `games/magedice` (likely Spinnerette). The menus (`media/GameGallery.swf`, `Character.swf`, `Inventory.swf`) are SWFs too. The settings XML files say so outright: "valid types supported in ActionScript 2.0".

So `default.xex` is mostly a **host**: an embedded Flash player (almost certainly Scaleform GFx), the XUI shell, XACT audio, and Xbox Live, profile and achievement glue. The SWFs talk to it through `fscommand`, about 25 commands in total:

`AchievementEarned, Assert, BlockInput, CancelButtonAnimations, DoneViewingStats, GameOver, LoadGameSettings, LoadItem, LoadTutorialSettings, MergeWithCharacter, NavigateBack, NewRank, PauseSound, PlaySound, PointsEarned, Print, Profile, Running, SelectCharacter, SelectVariant, TournamentBuyIn, TournamentCompleted, UnblockInput, UpdateMusicVolume, UpdatePlayerHoldings, UpdateSoundVolume`

What this means for the recomp:
- **GPU work is small.** The game only renders 2D (Scaleform plus XUI), so it uses a handful of shaders and no 3D pipeline.
- **The tricky code is the Flash VM.** Scaleform's AS2 interpreter is full of virtual calls and switch dispatch, so function boundaries and jump tables need the most care.
- **The SWFs are a test oracle.** Each `fscommand` is a clear checkpoint: if `GameOver` and `PointsEarned` arrive with the same arguments as on Xenia, gameplay is correct.

## 2. Approach

**Primary: [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).** It builds on XenonRecomp's codegen and Xenia's runtime, and ships kernel and XAM HLE, an XMA decoder, a Xenos GPU backend and an STFS extractor (`rexglue vfs dump`). Those are exactly the parts we would otherwise have to write. The catch is that it's experimental and its API changes often, so pin a commit.

**Fallback: [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) plus [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) and a runtime of our own,** following UnleashedRecomp's layout. XenonRecomp provides no kernel, GPU or audio, so this route is several times more work. Use it only if ReXGlue blocks us.

(A non-recomp route also exists: run the SWFs in Ruffle behind a small host that implements those 25 commands. It's out of scope here, but useful as a comparison when debugging.)

## 3. Toolchain

In use (set up in Phase 0, 2026-12-05):
- **LLVM 22.1.8** at `C:\Program Files\LLVM` (`winget install --id LLVM.LLVM --version 22.1.8 --exact`). ReXGlue v0.13.1 refuses Clang < 20, and its Windows CI uses this same installer, so Visual Studio 2026 is not needed.
- Visual Studio 2022 Build Tools (MSVC 14.44 STL/CRT, Windows SDK 10.0.26100, CMake 3.31, Ninja), Git, Python 3.14.
- `scripts/build-rexglue.cmd` loads `vcvars64`, puts LLVM 22 ahead of VS's bundled Clang 19, then configures and installs the SDK.
- The project lives on a network share (`\\RETRO-TOWER\Development`). Git trusts it through a `safe.directory` entry for this folder only. Builds are slow over SMB (configuring the SDK alone took about 13 minutes).

Still needed later: Xenia Canary, for side-by-side reference runs.

## 4. Phases

### Phase 0: Project skeleton
- `git init`. Add `.gitignore` entries for `rom/`, `assets/`, `out/` and all generated `ppc_*` sources. These contain the game's code and must stay private.
- Add ReXGlue as the submodule `third_party/rexglue-sdk`, pinned to tag `v0.13.1` (`0834472e`). Build and install it with `scripts\build-rexglue.cmd`; output goes to `third_party/rexglue-sdk/out/install/win-amd64`.
- **Done when:** `rexglue --help` runs from the project.

### Phase 1: Extract and load
- `rexglue vfs dump` the package into `assets/`. If it can't read this package, `tools/stfs.py` already can.
- Confirm ReXGlue loads an encrypted, basic-compressed XEX. If not, write a decrypted, decompressed copy once and point the manifest at it.
- **Done when:** the loaded image matches the security header: base `0x82000000`, size `0x550000`, 85 page descriptors.
- **Status (2026-12-06): done.** `rexglue vfs dump` extracted 194 files (byte-identical `default.xex`). ReXGlue decrypts the retail XEX directly, so no pre-decryption is needed. `rexglue init` created the project, and a first codegen pass found image `0x82000000`/`0x550000`, code `0x820A0000`+`0x4305FC`, entry `0x82197AC8` mapped to `xstart`, and 14,205 functions, in 18 s.

### Phase 2: Codegen to a clean compile
- `rexglue init --project-name fablepub --xex-path ./assets/default.xex --project-root .`
- Work on `fablepub_manifest.toml` until generation and compilation produce no unresolved targets:
  - `savegprlr_*` / `restgprlr_*` (and FPR/VMX) helper addresses, found by byte pattern.
  - `setjmp_address` / `longjmp_address` (from libcpmt).
  - `[[switch_tables]]`: start from automatic analysis, then fix by hand any tables the `mtctr`/`bctr` heuristic misses, especially in the AS2 interpreter.
  - Explicit `[entrypoint.functions]` entries for code reached only through vtables or function pointers.
  - `[[invalid_instructions]]` for padding and data in the code section.
- **Done when:** the build links and every indirect call target hit at runtime is a known function. Add a log for "call to unknown address".
- **Status (2026-12-06): done.** With the default manifest (no hand-added entries yet), `scripts\build-game.cmd Debug` compiles and links `fablepub.exe` with no errors. The only warnings are 323 harmless SIMDe "loop not vectorized" notes. Codegen left no unresolved calls, and the runtime already reports calls to unregistered functions (`kernel_hook.cpp`), so no extra logging was needed. Codegen matched 10 MMIO accesses (GPU `0x7FC8xxxx`, XMA `0x7FEA18xx`) and runtime-guards 6 more.
- **Run notes:** run with `--game_data_root=assets` (the docs' `--title.game_root` is outdated). `--log_level=debug` and `--log_file=PATH` work, but put the log on a local drive: logging to the share costs about 150 ms per line.
- **First run (handoff to Phase 3):** D3D12 starts on the RTX 4090 and the guest threads run. XInput sees the 8BitDo pad; SDL has no mapping for it, so add `gamecontrollerdb.txt` later. After about 24 s, guest thread 8 crashes in `sub_821B4E00`: it is called with `r3 = NULL` and reads `0x1A4(r3)`. The function looks like a text tokenizer (`'<'`, `'\'` constants, then a 254-case switch on state at `+0x1A4`), probably XML or XUI parsing whose source object failed to open. Call chain: thread entry `sub_821983B0`, then `sub_820A50C0`, `sub_820A3B68`, `sub_8219E050`, `sub_8219D7B8`, `sub_821A1BF0`, `sub_821A0128`, `sub_821B3020`, `sub_821B2D88`, `sub_821BAAB0`, and finally `sub_821B4E00`. Also logged: `no mount covers 'ShaderDumpxe:\CompareBackEnds'`.

### Phase 3: Boot
- Run with `--game_data_root=assets`. Work down the missing kernel and XAM exports in the order the game calls them. Expect to stub some XOnline and XAM calls.
- XBLA license: the XAM license query has to report the full version. `Configuration.xml` has `EnableFullMode="false"`, so the game checks the license at runtime.
- **Done when:** the Carbonated splash (`media/CarbonatedLogoSplash.swf`) and the XUI main menu render.
- **Status (2026-12-06): done.** Scripted A presses take the Debug build from the Xbox LIVE Productions logo through the logo scene ("Press A to continue" over a random `Splash_0N.jpg`) to the main menu, character select and the patron menu. Text, PNGs, Flash, input, profile and sign-in all work on the default D3D12 render path, and the frame loop runs at 60 fps.
  - **Crash fix:** the game's JPEG loader (`sub_821A0128`) uses libjpeg with `setjmp`/`longjmp` error handling. Without `setjmp_address = 0x821FA8F0` and `longjmp_address = 0x821FA3B0` in the manifest, `longjmp` returned into libjpeg with stale registers and `read_markers` (`sub_821B4E00`) crashed on `r31 = 0`. The JPEG path still fails on PNGs by design (the loader tries JPEG first; "Not a JPEG file" then falls back).
  - **No GPU flags needed.** A capture bug made the UI look missing for a while: the window is 3840×2160 at 300% scaling, and DPI-unaware `PrintWindow` grabs only saw the top-left 1280×720. `tools/capture-window.ps1` is now per-monitor DPI aware. (The ROV and `allow_invalid_fetch_constants` experiments from that detour are not needed.)
  - **Trial mode:** the main menu shows "Unlock Full Game" because the runtime's `license_mask` defaults to 0. Set it in Phase 4 (the user owns the full game).
  - **Input for testing:** `scripts\run-game.ps1 -InputScript '24:A,36:A,48:A'` sends pad presses through the game's own keystroke polling (`FABLEPUB_INPUT_SCRIPT`, implemented in `src/diag_hooks.cpp`). The Debug build shows "Press A" about 20 s after launch.
  - **Reference emulator:** Xenia Canary `02d2cb5` (portable, `%LOCALAPPDATA%\fablepub-recomp\tools\xenia-canary`) runs the same package with the same screen flow. Use `--log_level=3 --log_high_frequency_kernel_calls=true` for a full call log.

Functions identified so far (wrapped in `src/diag_hooks.cpp` where noted):

| Address | Role |
|---|---|
| `sub_820A1688` | main: init (`sub_820A0960`), then loop update `sub_820A1090` + render `sub_820A1358` |
| `sub_820A8D78` | `CarbonatedLogoScene` init: random splash, logo SWF |
| `sub_820BBEA8` / `sub_820BBF90` | XUI font registration / package + string table + skin URL |
| `sub_820FE950` | `XuiRegisterTypeface` ("Maiandra GD", `Font_EN.ttf`) |
| `sub_820BCE40` | load a file into memory (`FablePub.xzp` at `0x40500030`) |
| `sub_821454A0` | create a Scaleform movie from a path |
| `sub_821A0128` / `sub_8219E230` | JPEG loader / its libjpeg `error_exit` |
| `sub_821D83D0` / `sub_821B5C78` | `png_create_read_struct` (XUI libpng / game libpng) |
| `sub_82197740` / `sub_82197720` / `sub_82197710` | `XInputGetKeystroke` / `XInputGetKeystrokeEx` / `XInputGetState` |
| `sub_82196EC8`, `sub_82196ED0` | `XUserGetSigninState` wrappers |
| `sub_821FA8F0` / `sub_821FA3B0` | CRT `setjmp` / `longjmp` |
| `sub_820D6A60` | D3D wait for command-buffer space |

Debugging tools added in this phase: `tools/nvscan.py` (callee-saved register check over generated code), `tools/imgstr.py` (strings and their code references in a dumped image), `tools/xzp.py` (XUI package lister/extractor), `tools/capture-window.ps1` and `tools/contact-sheet.ps1` (screenshots), `scripts/run-game.ps1` (runs with logs under `%LOCALAPPDATA%\fablepub-recomp\logs`). `lldb` from LLVM 22 works for attaching and dumping memory or thread stacks; it needs `python311.dll`, provided by the embeddable Python in `%LOCALAPPDATA%\fablepub-recomp\tools\python311-embed`.

### Phase 4: Systems, in priority order
1. **Rendering:** Scaleform and XUI draws, render targets and resolves, and the big-endian/tiled `.dds` textures. Check against Xenia screenshots.
2. **Input:** XInput, plus keyboard and mouse mapped to pad buttons.
3. **Audio:** XACT cues through the XMA decoder (`PlaySound`, `PauseSound` and the two volume commands).
4. **Saves and profile:** XContent saves and profile settings, which hold gold, rank and unlocked items (`UpdatePlayerHoldings`, `NewRank`, `LoadItem`). Saves go in a per-user folder.
5. **Achievements:** 12 achievements (`AchievementEarned`), recorded locally and shown as a toast.
6. **Live and Fable II link:** `MergeWithCharacter`, the tournament commands and leaderboards run offline. Make them fail cleanly, as they do with no Live connection, rather than crash.

### Phase 5: Validation
- Log every `fscommand` (name and arguments) in both the recomp and Xenia. Play the same scripted sessions and diff the logs.
- Play each game's tutorial and a full game to completion. Then do a tournament buy-in, a rank up, an item unlock and a save and reload.
- Test all 12 localisations once (the CJK fonts are separate `.ttf`/`.swf` files).
- **Done when:** all three games play to completion with no divergence in the `fscommand` logs.

### Phase 6: PC polish
- Widescreen and high resolution (Scaleform scales cleanly; XUI may need its layout extended), uncapped or locked frame rate, a settings file, and a launcher that asks for the user's own package and extracts it on first run.

## 5. Risks

| Risk | Mitigation |
|---|---|
| ReXGlue is experimental and its API changes | Pin a commit, keep game fixes in our own code, and upgrade on purpose. |
| Missed jump tables or functions in the Flash VM | Log unknown indirect targets at runtime, add them to the manifest, then regenerate. |
| ReXGlue doesn't handle the retail XEX | Decrypt and decompress once (basic compression is trivial). |
| XUI rendering quirks | Compare against Xenia, which runs XUI titles. |
| Online-only paths (tournaments, Fable II transfer) | Stub them to the offline behaviour. |

## 6. Rules

- `rom/`, `assets/` and generated sources stay local and untracked. Only our manifest, patches and runtime code are ever shared.
- Work only from the user's own copy of the game.
