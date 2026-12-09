# The runtime's screens in the game's style

The ReXGlue runtime draws its own screens with Dear ImGui: message boxes and prompts (including the
"Title exited" box), the achievements list and unlock toast, settings, the console and the debug
overlay. Out of the box they are small green-on-black windows in a 10-pixel bitmap font. In this port
every one of them uses the game's own look, with no change to the runtime.

## What the player sees

- **Parchment** behind every window and popup: the game's own dialog sheets, 9-sliced so the torn
  edges and scrolled gold corners keep their shape at any size, with a soft shadow.
- **The main menu's bars** for every button (`Menu_backframe`, glowing `Menu_backframe_over` under
  the pointer), with cream labels as on the menu.
- **The heading flourish** (`title_ornament`) under every title bar, engraved rules for separators,
  gold frames around every icon, ink borders around fields.
- **The game's typeface**, Maiandra GD (`media\Font_EN.ttf`, the font the game registers with XUI),
  baked at the screen's real density so it is sharp at 4K.
- **Message boxes** centred, at the size of the game's menu text, with the scene dimmed behind.
- **An achievements screen** of our own for the main menu's Achievements button
  (`src/fable_achievements.cpp`): a scrolled parchment sheet, every achievement on a card with its
  icon in a gold frame and a brass padlock on the locked ones, progress and gamerscore, the B prompt.
  Mouse, touch, keyboard and pad all work (B, Escape, right-click or a click outside closes it); while
  it is open the game sees an idle pad.

## Where the art comes from

Everything is read at runtime from the player's copy, through the title's file system
(`src/fable_art.cpp`): the typeface and padlocks from `game:\media`, the rest from the menu package
`game:\media\FablePub.xzp`. The repository ships no game art. When the files cannot be read, the
screens keep the runtime's look and the Achievements button opens the runtime's list.

| Art | File |
|---|---|
| Parchment (plain, scrolled, wide) | `Overlay_Paper_Medium_Half.png`, `Overlay_Paper_Medium_Accents.png`, `Overlay_Paper_Large_Accents.png` |
| Button bars | `Menu_backframe.png`, `Menu_backframe_over.png` |
| Heading flourish, focus outline | `title_ornament.png`, `bar_focus.png` |
| Pad prompts | `A_overlay.png`, `B_Overlay.png`, `X_overlay.png`, `Y_overlay.png` |
| Padlocks | `media\Locked.png`, `media\Unlocked.png` |
| Typeface | `media\Font_EN.ttf` (Maiandra GD) |

## How it works (`src/fable_skin.cpp`)

ImGui is exported from the runtime, so the app installs two ImGui context hooks on the UI's context:

1. **NewFramePre** sets `io.DisplayFramebufferScale` to the window's real scale (window pixels over
   the 1280x720 layout). ImGui 1.92 bakes glyphs at that density; the runtime leaves it at 1.
2. **RenderPre**, after every window has drawn and before ImGui builds the draw data, runs the skin
   pass over each window's draw list.

The theme gives the window, popup, title bar, button, separator and border slots **marker colours**
nothing else uses (pure green with a small red index). The skin pass finds the runs of vertices
drawn in a marker colour (each run is one shape, its bounding box the widget's rectangle), hides
them, and puts the art in their place, **spliced at the front** of the window's draw list so it sits
under the window's own text. Icon frames are appended at the back. The splice shifts the 16-bit
indices of the existing commands (the renderer does not take vertex offsets, so ImGui keeps every
command's offset at 0).

The palette, metrics and per-overlay colours go through the runtime's own `ui::Style`
(`IUISystem::GetStyle`), so the runtime keeps applying them.

## Checking it

`scripts\run-game.ps1 -InputScript` has verbs that open each screen: `prompt`, `fableach` (our
achievements screen), `overlay@settings|console|debug|achievements` and `unlock@<id>` for the toast
(this unlocks for real, so run it with `-Extra @('--app.user_root=<scratch folder>')`).
