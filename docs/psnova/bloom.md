# Bloom, and the switch that turns it off (2026-12-06)

You asked for a way to play Nova without its glow. F10 > Graphics > **Bloom** turns it off (it was on the Display page before the presets menu). The settings.ini key is
`bloom` (1 on, the default; 0 off). It is shared by every game, but the row only shows for a game whose pack names its
bloom targets (`RECOMP_BLOOM_TARGETS`), and today that is only Nova.

## How Nova draws its glow

Seen in the AMD reporter's capture (`dump/support/amd-radeon-2026-11-28/capture/frame_2793.vfc`, the Rietheia
dialogue) and in route runs from a new game to the arena. Every 3D frame does the same five scenes after the 960x544
scene target (0x1e760080):

| Scene | Target | Draws | Fragment program | Reads |
|---|---|---|---|---|
| bright pass | 240x136 (0x1e960040) | 1 full-screen quad | 0x110f40d0 | the 960x544 scene |
| down | 120x68 (0x1d7e5290) | 1 | 0x110f36a0 | the 240x136 target |
| blur | 240x136 | 4 | 0x110f4e10 | the 120x68 target |
| blur | 120x68 | 1 | 0x110f4e10 | the 240x136 target |
| composite | the 960x544 frame that is shown | 1, then the 2D UI | 0x110fbee0 | scene (unit 0) and 120x68 (unit 4); 240x136 is bound to unit 1 but the program never samples it |

None of these draws blends (`blend 0`): each writes its quad over the whole target. The composite also applies the
game's fixed tone curve (its constants are in [cutscene-colours.md](cutscene-colours.md)), so skipping it would change
every colour, not just remove the glow. No other scene in the capture or the runs draws to a 240x136 or 120x68 target.
The title screen and the loading screen have no bloom chain, so they don't change.

These are the same two targets `RECOMP_TARGET_NATIVE` keeps at 1x (they blur by being small; scaled up, the glow
turned into hard copies of outlines, 2026-11-27).

## What the switch does

`runtime/gfx/gfx_dispatch.c`: at each scene, if the target's size is one `RECOMP_BLOOM_TARGETS` names and `bloom` is 0,
every draw of that scene is blended ADD with both factors ZERO, all four channels. Each draw writes black over what it
covers, so both targets hold nothing and the composite adds nothing. Its tone curve still runs.

- Both backends (GPU and software) go through that code, as does gfxreplay.
- Nothing is skipped, freed or moved: the draws, the downloads and the composite all run as before. Only the blend
  state changes, so it costs nothing. The first frame after a change builds the new pipelines, which can cost one
  small hitch.
- A capture records the game's own draws (`gfxcap_draw` comes first), so captures don't depend on the setting.
- The setting is read at each scene, so a change shows at the next frame.
- The pack sets `RECOMP_BLOOM_TARGETS=240x136,120x68` in RUN_ENV. A headless run (`RECOMP_HEADLESS`) does not read
  the program's built-in RUN_ENV, so a scripted run has to pass it itself (a route's `[env]` table).
- Support reports carry `bloom` (`dev/psnova/release/setup_reports.py`).

## What it looks like

With bloom off, the picture is darker overall, not only around lights: Nova's bloom adds a soft copy of the bright
parts to the whole frame. On average the frame is 15 to 29 of 255 darker (character creation 14-15, the arena 16, the
Rietheia scene 28-29), and white walls and skin lose their halo. Nothing turns black or changes colour.

## Checks (2026-12-06, RTX, Windows)

- **On is unchanged.** gfxreplay of the AMD capture at 2x, GPU, `RECOMP_REPLAY_KEEP_TARGETS=1`: the program before the
  change and after it (no settings file, and `bloom = 1`) wrote byte-identical frames. With bloom on, the new code only
  adds a size check at each scene.
- **Off works.** A route from a new game to the training arena (`dev/psnova/inputs/to-arena.txt`, fixed clock,
  headless, 2x), once with `bloom = 1` and once with `bloom = 0`, shots at frames 1600 (title), 11200 (Edit Character
  menu), 13200 (the "will be saved" dialog), 17600 (Rietheia in the base), 22000 (NOW LOADING) and 22400 (the arena
  with the HUD and Fildia's message). The title is identical. Creation, the story scene and the arena lose the glow;
  the 2D UI is unchanged.
  - At 13200 the off shot lacks the "SELECT Camera Reset" hint. That hint is 2D UI drawn into the frame, not into a
    bloom target, so this is likely a timing difference between the two runs (fixed-clock runs still differ a little).
    Not proven.
- **Replay with bloom off:** `RECOMP_SETTINGS=<file with bloom = 0>` (gfxreplay now reads a settings file, see
  [../debugging.md](../debugging.md)): the Rietheia frame loses its glow, and no pixel is brighter than with bloom on.
- **Not checked:** the F10 row on screen (the code was compiled and runs, but no one has clicked it yet), AMD and
  Linux, widescreen, 60 fps. A widened screen keeps the same guest target sizes, so the size match should still hold.

## Repeating the checks

1. Build gfxreplay on Windows: `bash dev/build_replay_win.sh build/replay/gfxreplay.exe`.
2. From any folder: `RECOMP_GFX=gpu RECOMP_REPLAY_KEEP_TARGETS=1 RECOMP_RENDER_SCALE=2 RECOMP_SRGB=1
   RECOMP_GPU_DEPTH_CLIP=1 RECOMP_TARGET_NATIVE=240x136,120x68 RECOMP_BLOOM_TARGETS=240x136,120x68
   RECOMP_SETTINGS=off.ini build/replay/gfxreplay.exe <capture.vfc> off.ppm`, where off.ini holds `bloom = 0`.
   Without `RECOMP_SETTINGS` you get bloom on.
3. For live shots, use a route ([../../dev/psnova/route.py](../../dev/psnova/route.py)) with `bloom = 0` in its
   `[settings]` and `RECOMP_BLOOM_TARGETS = "240x136,120x68"` in its `[env]`.

## Bloom strength and brightness (2026-12-09)

Players liked the clearer picture with bloom off but found it too dark (issue 9). The reason is in the composite.

### What the composite does with the glow

The composite (fragment program 0x110fbee0, 9 instructions, no blending) samples only **unit 0 (the scene) and unit 4
(the final 120x68 blur)**. The 240x136 target is only a step in the chain; the composite never reads it. Its two
constants are csvConst_0 = (0, 0, 2.682, 0) and csvConst_1 = (0.286, 0.271, 0.257, 0.714), with a literal (-0.5, -0.5),
the same in gameplay and cutscenes. Run through `usse_run` with chosen inputs, it computes

    out = 1 - exp(-K * c0.z * (c1.a * scene + c1.rgb * bloom))      (K ~ 0.67, so 2.682 * K = 1.80)

(the top end, above about 0.75, comes out a little brighter than a pure exponential). Halving c1.rgb gives exactly the
half-bloom picture, c1.a = 0 leaves only the bloom term, and doubling c0.z equals doubling the scene. So **c0.z is the
exposure and c1.rgb the bloom weights** (warm: red a little stronger than blue).

The bloom is light added **before** the tone curve, over the whole frame. With it off, the curve gets less light
everywhere, and the exponential curve is steepest in the dark end, so shadows and mid-tones lose the most. The
presented 960x544 target has no sRGB mode, so the stored bytes are the curve's output.

### How much darker (6x, route shots and a replay)

| scene | bloom on | bloom off | change | darkest 5% on / off |
|---|---|---|---|---|
| base (base-walk, frame 3000) | 96.0 | 68.5 | -29% | 23.6 / 10.4 |
| mission field (canyon, frame 9600) | 41.4 | 30.2 | -27% | 10.9 / 5.0 |
| Rietheia cutscene (replay of the AMD capture) | 132.0 | 102.7 | -22% | 37.9 / 16.9 |

Average luma, 0-255. The planet map has no bloom chain and doesn't change. Frame rate is the same either way.

### The two sliders

`RECOMP_BLOOM_COMPOSITE="110fbee0/440:2:4:3"` (pack RUN_ENV) names the composite (its address and GXP size, checked
once), its exposure at uniform half 2 (c0.z) and its three bloom weights at halves 4-6 (c1.rgb). For that one draw,
`runtime/gfx/gfx_dispatch.c` scales those halves in the game's uniform buffer, issues the draw, and puts the game's
values back. Both renderers read uniforms when the draw is issued.

- **Bloom** (settings `bloom_strength`, 0..1): scales the bloom weights. 100% is the game's picture; at 0% the bloom
  targets are also left black, as the switch did. Without `bloom_strength`, the older `bloom` 0/1 gives 0% or 100%,
  so a player who turned bloom off in Beta 3 keeps it off.
- **Brightness** (settings `brightness`, 0.5..2, default 1): scales the exposure. The game's own curve brightens the
  picture: shadows and mid-tones come up, white doesn't clip, and the 2D UI and HUD (drawn after the composite) keep
  their brightness. With bloom off, about 150% matches the default picture (1.46-1.67 matched the average in the
  three scenes above). A plain gamma would also have matched the average, but it greys the blacks and squashes the
  highlights (darkest 5% 39.5 against 37.9 with bloom on, brightest 5% 201 against 215, in the cutscene), and it
  would brighten the HUD too.
- At the defaults nothing is written, so the picture is the same as before. Either slider is a value, not a pass:
  no GPU cost and no new pipelines.
- A game without `RECOMP_BLOOM_COMPOSITE` keeps the on/off switch and has no Brightness row.
