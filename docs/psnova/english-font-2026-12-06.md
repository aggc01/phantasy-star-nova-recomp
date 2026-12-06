# The English font and the UI filter, 2026-12-06

Players asked not to need Glenth Regular (a paid font that cannot be shipped) and asked for a font closer to other
PlayStation games. This note records the comparison, the decision (Noto Sans ExtraCondensed Medium, shipped), how a
font now gets its size, and the "nearest neighbour" UI filter test.

## Why another font did not simply drop in

Glenth Regular is a narrow serif. At the builder's 18 px every other font tested was wider over the same menu text:
Segoe UI and Tahoma 1.18 times, Selawik 1.18, M PLUS 1p 1.29, Noto Sans 1.30, Noto Sans ExtraCondensed Medium 0.99 (but
too tall at 18 px: its accented capitals start 1-2 px above the 21-px glyph picture). Two parts of the English depend on
the size:

- **Menu text** (about 15,000 messages without a dialogue context) is not re-wrapped: a wider font runs past its box.
  Dialogue, radio and captions are re-wrapped and shrunk by the encoder, so they fit with every font tested.
- **UI art labels** (`text/textures.json`, 878 drawn labels) almost all carry a fixed `size` chosen for Glenth. At those
  sizes 280-460 labels overflowed their boxes with any other font.

Movie subtitles shrink themselves when a line is too wide, so they fit with every font.

## How a font gets its size (`packs/PCSG00351/english/text/font_fit.py`)

The largest size, at most 18 px in 0.5 px steps, at which
- every fifth menu line (no dialogue context, tags removed, Latin only) is no wider in total than Glenth's at 18 px
  (`font-metrics.json` `reference_width`: 875,524 px), and
- `ÁÉÍÓÚÀÇÑÄÖ|()[]gjpqy` stays inside the 21-px glyph picture on baseline 16.

Results: Glenth 18 (unchanged), Noto Sans ExtraCondensed Medium 17, Segoe UI 15, Tahoma 15, Segoe UI Bold 14.

Menu-type messages (the ones not re-wrapped) get one more step, since their boxes' widths are unknown but Glenth's
layout was checked in the game: `text/reference-widths.json` holds the width of every line of those 14,889 messages in
Glenth at 18 px (written by `make_reference_widths.py`, which needs Glenth and must be run again when
`messages.json` changes; players never need Glenth). A message whose line comes out wider than that message's widest
Glenth line, give or take 3 px or 8%, is drawn smaller in 0.5 px steps (`encode_text.py` `_fit_reference`). Comparing line
by line instead shrank whole messages for short lines such as "skill." or "Ah...", whose box is set by a longer line
(Noto 73 messages, Segoe UI 2,264); against the widest line it is Noto 17 (smallest 14.5 px, all short labels such as
"Ice III") and Segoe UI 43 (smallest 13 px).

The same factor (size / 18) scales the UI labels' fixed sizes (`build_text.scale_label`, which also steps a label down
until it fits its box), the story and opening subtitles (`subtitles.LAYOUT_SIZE` 28) and the boot notice's rows. With a
factor of 1 nothing is touched: a Glenth build from this code is byte-identical to one from the code before it (same
SHA-256 of the 806,490,088-byte English archive).

## The comparison

Measured with the builders' own code on every message, label and cue, plus in-game screenshots of the Character
Creation screens at 2x (`dev/psnova/routes/creation-cast.toml`, a test executable and scratch language folders; the
installed English was not touched). Five fonts were compared against Glenth:

| Font | Size | Licence | Menu lines more than 6 px and 6% wider than Glenth | UI labels outside their box |
| --- | --- | --- | --- | --- |
| Glenth Regular | 18 | paid, never shipped | 0 | 14 |
| **Noto Sans ExtraCondensed Medium** | 17 (16.5 in the comparison) | SIL OFL 1.1, shipped | 69 | 0 (27 before the step-down) |
| Segoe UI | 15 | Windows font, read from the player's PC | 88 | 4 |
| Selawik | 15 | SIL OFL 1.1 | 122 | 19 |
| Tahoma | 15 | Windows font, read from the player's PC | 411 | 6 |
| M PLUS 1p | 13.5 | SIL OFL 1.1 | 1,504 | 6 |

"Wider than Glenth" is a risk count, not proof of overflow: the menu boxes' widths are not known. Every font fitted the
screens that were photographed. Glenth's own 14 are mostly 1-2 px of height.

Not tested further: Dotum is not installed on Windows 10/11 by default (it comes with the optional Korean Supplemental
Fonts, and it was not on the test PC), and cannot be shipped. Wine's Tahoma replacement (LGPL 2.1+), M PLUS 2, Noto Sans
and Noto Sans JP at normal width were measured only at 18 px and the matched size, then dropped for the five above.

**Decision (2026-12-06): Noto Sans ExtraCondensed Medium is the default.** It is closest to Glenth's narrow shape,
the most legible in the screenshots, has the fewest wide menu lines, keeps full letter height and can ship. Its file is
the hinted TrueType build 2.015 from the Noto project's repository
(`notofonts/notofonts.github.io`, `fonts/NotoSans/hinted/ttf/NotoSans-ExtraCondensedMedium.ttf`), with `OFL.txt`.

## Checking a font before building (`packs/PCSG00351/english/check_font.py`)

`python check_font.py <font> <library>/decrypted/PCSG00351 [--out folder]` runs the build's own steps without writing an
archive (about 5 minutes) and writes `report.txt` (the size chosen, how many messages were drawn smaller and the smallest
size, every UI label that does not fit, subtitle and boot-notice fit), `menus.png` (the menu messages that shrank most,
each line with a red mark where Glenth's line ends) and `ui/*.png` (redrawn UI pictures). Its last line says whether the
font fits; it exits 1 if anything does not. Results on 2026-12-06:

| Font | Text | Subtitles | Menu messages drawn smaller | UI labels outside their box | Result |
| --- | --- | --- | --- | --- | --- |
| Noto Sans ExtraCondensed Medium | 17 px | 26 px | 17 (smallest 14.5 px) | 0 of 878 | fits |
| Segoe UI | 15 px | 23 px | 43 (smallest 13 px) | 0 of 878 | fits |

## What players see

- **Setup:** the Font field is optional. Empty means the bundled Noto font; **Use Segoe UI** fills in
  `C:\Windows\Fonts\segoeui.ttf`; Browse takes any `.ttf` or `.otf`. A `glenthregular.ttf` already copied into
  `localization\fonts` for an earlier release stays the default, so an update does not change that player's font.
  Setup no longer refuses a font whose family is not Glenth.
- **`vitarecomp localize`** uses the same default and accepts any font with `--font`.
- Changing the font rebuilds the English text (about 4 minutes) and the movies. It is a Setup choice, not an in-game
  setting.
- The published Beta 2 download still asks for Glenth; the change reaches players with the next release.

## The "nearest neighbour" UI filter

**Where the blur comes from:** the game's own sampling. Its UI textures and the 21-px glyph strips are made for
960 × 544 and drawn 2-4 times larger with linear filtering, so the picture is already soft in the GPU's presented frame
(as `hud-sharpness-2026-11-22.md` found). The window's final blit (`runtime/ui/window.c`) and FXAA and sharpening
(`runtime/gfx/post.c`) add little.

**The test:** a setting `ui_filter = smooth | sharp` (`RECOMP_UI_FILTER`) in `runtime/gfx/gfx_gpu.c`, read at each
present like `hud_layout`. `sharp` magnifies, point-sampled, the decoded textures of 2D draws (every vertex w = 1) into
the displayed buffer, only at render scale 2 and up; 3D draws and textures the game rendered itself keep linear
filtering. It was compared at 2x and 4x on the Select Class screen.

**Result:** letter edges become hard and the text reads crisper from a distance, but curves show steps: it is the
960 × 544 glyph enlarged, a pixel-art look rather than smoother text. Worth an option for people who like that look, not
a default. The real fix for soft text is a 2x or 4x glyph atlas (`encode_text.py` `english_atlas_scale`, present and set
to 1), which the earlier replay test showed sharpening the lettering. The setting is in the code (default `smooth`);
nothing in Setup or the in-game menu offers it yet. An in-game row would sit on the Display page next to `hud_layout`
and take effect at once.

## Commits and what is not done

- `d306a29` the font work (Noto shipped, `font_fit.py`, menu clamp, `check_font.py`, Setup and localize, docs);
  `816be9d` the `ui_filter` setting. Branch `claude/wonderful-bardeen-d92105`, not pushed.
- Not run: a full Setup install from start to finish with the new font, and a movie build with Noto (subtitle and
  notice fit were measured with the builder's own fitting code, not encoded). Menus were seen in the game on the
  Character Creation screens only; dialogue boxes were not reached in a game run.
- The published Beta 2 download still asks for Glenth. The next release (number 4) must ship
  `localization\fonts\NotoSans-ExtraCondensedMedium.ttf` and `OFL.txt`, and never `glenthregular.ttf`.
- `make_reference_widths.py` must be run again, with Glenth, whenever `text/messages.json` changes; messages whose line
  count no longer matches the recorded widths are not clamped.
