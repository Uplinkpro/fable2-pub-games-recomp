# Fable II link: reading saves from the Fable 2 recomp

On the Xbox 360, Pub Games could read Fable II saves to merge a patron with a Fable II hero ("Merge Characters": name, portrait, gold), and the winnings carried into Fable II. Goal: keep that working with the PC recomp at <https://github.com/himdo/Fable-2-Recomp>.

## Status (2026-12-17): implemented, live link with backups

- **Setting:** `--fablepub.fable2_saves=<folder>`, set in RecompLauncher by the optional input "Your Fable II saves" (`recomplauncher.json`, role `other`, a folder), or by `scripts\run-game.ps1 -Fable2Saves <folder>`. Any of these folders works:
  - the Fable 2 recomp's `saves` folder (it holds `<XUID>\4D5307F1`)
  - a profile folder inside it
  - the `4D5307F1` folder
  - the Fable 2 recomp's own folder, with `saves` inside it

  A folder with no Fable II saves gets a warning in the log, and the link stays off.
- **Runtime:** `src/fable2_link.cpp` calls `IContentManager::SetTitleContentRoot(0x4D5307F1, <saves folder>)`. That's a small SDK addition, kept as `patches/rexglue/0002-title-content-root.patch` and applied by `scripts\build-rexglue.cmd`. Listing, opening and writing title `4D5307F1`'s content then use the Fable 2 recomp's folder in place: no junction, no copies, and nothing of Fable II's in Pub Games' own user folder. RecompLauncher's save backups of `{data}/user` stay Pub Games' own.
- **Backups:** before the game runs, every profile's `4D5307F1` folder is copied to `<user root>\fable2-backups\<yyyyMMdd-HHmmss>\`, and the last 10 are kept.
- **Tested** (Release, the 100% save below unpacked into a Fable 2 style folder, `B13EBABEBABEBABE\4D5307F1\00000001\Hero000\`):
  - Character select lists the hero "King" in the first Hero slot.
  - Picking King plays with the hero's holdings (`UpdatePlayerHoldings|gold:889600; debt:…`), and "Fabled Financier" unlocks on the gold.
  - A Fortune's Tower hand and Bank → Cash Out & Exit Game → Continue writes the result into the Fable II save: `Fable2PubInfo.xml` gets the new debt (226 → 241), `PointsEarned0="15"` and `LastPlayedGameName="FortunesTower"`. No other file in the save is touched.
  - The backup keeps the file as it was.
  - **Merge Characters:** pick the hero as the current character (the grid shows Lynch, Daphne, then the heroes), then Manage Characters → Merge Characters. The list holds the Pub patrons ("Merge Lynch into King"). The Confirm Merge page charges 500 gold and shows the result, and X merges. With Lynch at 500 gold, debt 7 and 15 points, King's `Fable2PubInfo.xml` went from debt 226 / points 148 to `Debt="233"` and `PointsEarned0="15"` (163 points, as the page said). His gold stayed 889,600 (Lynch's 500 in, the 500 fee out), Lynch's Pub Games save was deleted, and "Serious Stakeholder" unlocked. With a Pub patron selected, the list holds only the other Pub patrons, which is how the game works.
- **Fable II Recomp under RecompLauncher (2026-12-18):** it keeps its saves in `<install>\recompdata\saves\<XUID>\4D5307F1\...` with the same profile XUID, `B13EBABEBABEBABE`. The link accepts the install folder too. A fresh hero from it is **not** listed in Pub Games, because its save has no `Fable2PubInfo.xml`, and that is Fable II's own behaviour:
  - Fable II contains Carbonated's Pub Games library.
  - Its save routine `0x824E4780` ends by reading (`0x82EE22F0`) or writing (`0x82EE2A48`) `%sFable2PubInfo.xml`.
  - The writer returns early unless a byte at offset +868 of the pub-data object is set. Reading and writing the file clear it. It is set by `0x82EE3208` (called once, from `0x82EEC440`) and by `0x82EE1D08` (called once, from `0x8249F6E0`), most likely when the hero's pub data changes, such as after gambling at a Fable II tavern.
  - So a hero appears in Pub Games once Fable II has written that file, which fits the Fable 2 recomp's own notes: only one of their four save slots had it.

  **Tested with a real install (2026-12-18):** Fable II Recomp v1.7.0 from RecompLauncher, with a fresh hero saved in the childhood prologue. A `Fable2PubInfo.xml` in Fable II's format was added to that save by hand: UTF-16BE with a BOM, `Name="Sparrow"`, the hero's money as `GoldBalance` (0), `IsFemale` from `herosave.bin`'s `Gender`, and the other fields at their defaults.
  - Pub Games, pointed at the install folder, lists the hero "Sparrow" on character select, and the user confirmed it in their own run.
  - Fable II loads that save and saves over it without complaint, keeping the file.

  Still to try: gamble at a Fable II tavern so that Fable II writes the file itself, and check that gold moves both ways.
- **Not tested yet:**
  - whether the Fable 2 recomp itself picks up the gold and debt Pub Games writes (that needs the Fable 2 recomp)
  - hero portraits: the test save has no `CharacterImage.dds`, so King shows the game's hero silhouette
  - a Fable 2 recomp profile with a XUID other than `B13EBABEBABEBABE`: the link only finds saves under the XUID Pub Games signs in with

## Test result (2026-12-06), which supersedes the "blocks" and "runtime fix" parts below

- I used a 100% Fable II save from <https://github.com/CDAGaming/Fable2_SaveCollection> (`100_Sacrifice/Male/Hero000`, a `CON` package). It contains `Fable2PubInfo.xml`: `<FablePubCharacter Name="King" GoldBalance="889600" Debt="226" …/>`, the same format as Pub Games' own patron saves.
- Pub Games finds Fable II saves with **`XamContentAggregateCreateEnumerator`**, which it resolves by ordinal at runtime (so it is not in the import table). ReXGlue's version already includes the XEX's alternate title IDs. It then opens each save with `XamContentCreateInternal` and reads `Fable2PubInfo.xml`.
- With the save unpacked as a **real folder** at `%APPDATA%\fablepub\user\B13EBABEBABEBABE\4D5307F1\00000001\Hero000\`, character select shows the hero **"King"** (with a one-star rating) in the first Hero slot. **No runtime change is needed.**
- A directory **junction** at `…\4D5307F1` pointing elsewhere was not followed: the enumerator found only Pub Games' own save. So link with a real copy (sync around each session, see `docs/LAUNCHER.md`) or fix junction handling later.
- Unpacking: `rexglue vfs dump` stops on this save's `texturemorphs.bin` (a "male" STFS package with non-contiguous files). `tools/stfs.py` extracted it, but `texturemorphs.bin` came out 22 KB short, so non-contiguous files from male packages are not trustworthy yet. `Fable2PubInfo.xml` is contiguous and intact.

## Findings (2026-12-06)

**Where the Fable 2 recomp saves**
- It forces the ReXGlue user folder to `<folder of fable_2.exe>\saves\` (`src/core/fable_2_app.h`: `paths.user_data_root = exe_dir / "saves"`), with caches in `<exe folder>\cache\`. Its README says to back up `<build dir>\saves\`.
- Its SDK fork (`himdo/rexglue-sdk`, forked from `rexglue/rexglue-sdk`) uses the same content layout as ours, `<root>\<XUID>\<TitleID>\<ContentType>\<package>\` plus `<root>\<XUID>\<TitleID>\Headers\<ContentType>\<package>.header`, and the same default profile XUID `B13EBABEBABEBABE`.
- So a Fable II saved game is at `<fable_2 exe folder>\saves\B13EBABEBABEBABE\4D5307F1\00000001\<save>\`. `4D5307F1` is Fable II's title ID and `00000001` is the content type for saved games.

**How Pub Games is allowed to read them**
- `default.xex` lists alternate title IDs, which is the console's permission for cross-title content. The first is `4D5307F1` (Fable II), followed by `58410923`–`58410926` and `4D530868`–`4D530870`.
- The game enumerates saves with `XamContentCreateEnumerator` and opens packages through the XAM message interface (`XMsgStartIORequest`/`XMsgInProcessCall`, the XDK's `XContentCreate`).
- The relevant code and strings are the Merge and Transfer scenes (`SelectTransferScene.xur`, `TransferScene.xur`, `btnMerge`), `MergeWithCharacter` (`sub_820B94C0`, plus the fscommand handler `sub_821400B8`, which ends in `pubGame.MergeSuccess`), `CharacterImage0`–`11`, `HeroImageM`/`F`, `_root.Gold`, `SaveGoldAndDebt`, and a `<Fable2PubGames …>` XML block built in `sub_820BEBE0`.

**What blocks it in ReXGlue today (both our SDK and the Fable 2 fork)**
- `XamContentCreateEnumerator` lists only the running title's content. Only `XamContentAggregateCreateEnumerator` adds the alternate title IDs, and this game does not use it.
- When a package is opened from enumeration data that has no title ID, the path resolves to the running title. A Fable II save found in another title's folder would therefore not open.
- There is one user folder per app. Pub Games' saves are in `%APPDATA%\fablepub\user` and Fable II's are next to `fable_2.exe`, so neither sees the other's saves even with the enumerator fixed.

## Feasible: yes. Design

1. **Fable II saves folder (the "menu").** Add a setting `fablepub.fable2_saves` holding the path to the Fable 2 recomp's `saves` folder. Set it in three ways:
   - a small "Fable II link" overlay in the runtime UI: folder picker, the heroes it found, status;
   - the config file;
   - `scripts\play.ps1 -Fable2Saves <path>`.

   The overlay validates the folder by looking for `<XUID>\4D5307F1\00000001\`.
2. **Make the saves visible.** Choose between:
   - **(a) Link only Fable II's title folder** (recommended first): create a directory junction `%APPDATA%\fablepub\user\B13EBABEBABEBABE\4D5307F1` → `<fable2 saves>\B13EBABEBABEBABE\4D5307F1`. Pub Games then reads (and, if it does so on a console, writes) the real Fable II saves in place. Nothing else is shared, there's no copy, and nothing goes stale.
   - **(b) Use one shared user folder for both games**, like a console hard drive: point Pub Games' `app.user_root` at `<fable2 saves>` and move our shader cache elsewhere. This also lets Fable II see Pub Games' saves for the gold transfer back, if the Fable 2 recomp enumerates across titles.
3. **Runtime fix** (a patch to our pinned ReXGlue, offered upstream):
   - `XamContentCreateEnumerator` also lists the XEX's alternate title IDs, as the aggregate enumerator already does;
   - opening content without a title ID looks in the running title first, then in the alternate titles.

   This is roughly 50–100 lines in `src/xam/xam_content.cpp` and `content_manager.cpp`. Keep it as `patches/rexglue/*.patch`, applied by `scripts/build-rexglue.cmd`, until it is upstream.
4. **Verify with a real save.** With the diagnostic hooks plus content/file logging:
   - check which files Pub Games reads from the Fable II package (hero name, gold, portrait);
   - check whether it writes anything back;
   - check that "Merge Characters" lists the hero and that a merge succeeds;
   - then check, in the Fable 2 recomp, that the gold carries over.
5. **Safety.** Before the first merge or transfer, back up the Fable II save folder automatically (a timestamped copy next to it). The Fable 2 recomp notes past save corruption from a different user-folder setup, so be careful.

## Open questions

- Which files inside a Fable II save Pub Games reads, and whether it writes to them. This needs a real save from the Fable 2 recomp.
- The direction back into Fable II, gold from Pub Games: does Fable II read Pub Games content (it would need `5841091D` among its own alternate title IDs, plus cross-title enumeration in the Fable 2 recomp's SDK)? Only design (b) helps here, and it may need a matching fix on the Fable 2 recomp's side.
- Whether the Fable 2 recomp ever uses a profile XUID other than the default. If it does, the link maps its XUID folder to ours.
