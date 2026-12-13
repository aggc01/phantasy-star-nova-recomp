# English font

## Noto Sans ExtraCondensed Medium (the default)

The English text, UI lettering and movie subtitles are drawn with **Noto Sans ExtraCondensed Medium**
(`NotoSans-ExtraCondensedMedium.ttf`, the hinted TrueType build) by the Noto Project Authors, from the Noto project's
own repository: <https://github.com/notofonts/notofonts.github.io> (`fonts/NotoSans/hinted/ttf/`). It is licensed under
the SIL Open Font License 1.1, in [OFL.txt](OFL.txt), which allows it to be shared with this project and its releases.

## Noto Sans Medium (the boot notice)

The warning notice at every start (`Attention.mp4`) is drawn with **Noto Sans Medium** (`NotoSans-Medium.ttf`, the
normal-width hinted TrueType build) from the same repository and folder, under the same SIL Open Font License 1.1
([OFL.txt](OFL.txt)). Its four rows have room for a normal-width face, which reads like the Japanese original. If you
choose your own font, the notice uses yours.

## Another font

Any TrueType or OpenType font works: pass it with `--font` (`vitarecomp localize PCSG00351 --font <file>`), or pick it
in the Windows release's Setup. Each font gets its own size (`text/font_fit.py`): the largest size, at most 18 px, at
which its menu text is no wider than the layout's and its tall letters fit the game's 21-px glyph pictures. The UI art's
label sizes and the subtitles scale with it, and any menu message with a line wider than the same line in Glenth is drawn
smaller (`text/reference-widths.json`). Segoe UI and Tahoma come out at 15 px. To see how a font fits before you build
with it, run `python check_font.py <font> <library>/decrypted/PCSG00351`: it writes a report and preview pictures. Fonts that come with Windows can be
used on your own PC, but are never added to this repository or to a release.

## Glenth Regular

The English layout was first made with **Glenth Regular 1.004** (`glenthregular.ttf`) by OWPictures, a paid font that
cannot be shared ([Glenth by OWPictures](https://elements.envato.com/glenth-classic-display-serif-font-9ZK6SWW)). If you
have your own licensed copy, copy `glenthregular.ttf` into this folder: it is then used instead of Noto, at 18 px. Git
ignores it here, so it is never committed. A different Glenth build works too; if it is not the file the layout was
checked with (SHA-256 `eb9bf6e6c482e82307a6b505c58a3e70499c137dfddb98c7a53fc404d3745e0f`), the build says so and
continues.

The font is only read while the English text, UI art and subtitles are built on your PC. What it draws stays in your
`dump` folder.
