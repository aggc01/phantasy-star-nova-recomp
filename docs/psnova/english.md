# The English localization

The English localization covers menus, dialogue, names, UI art and movie subtitles, with some lines still in
Japanese. It lives in [`packs/PCSG00351/english/`](../../packs/PCSG00351/english/localize.py) as recipes: the English text,
instructions for redrawing each UI image, and subtitle timings, each tied to the SHA-256 of the original file it
applies to. No game file is in the repository. On your PC, Setup (or, in a source build, `vitarecomp localize PCSG00351`):

1. checks that your game and update archives are the unmodified Japanese originals;
2. writes the English messages and redrawn UI images into a copy of the update's archive;
3. removes the Japanese subtitles burned into the story movies, frame by frame, and draws English subtitles in their
   place;
4. puts both archives in the game's `lang\en` folder and makes English the starting language.

## Whose translation it is

Most of the English text is the fan translation by [Arks-Layer](https://arks-layer.com). Of its 17,097 English
messages, 16,978 (99.3%) are used here word for word, and about a hundred were corrected or completed. This project added:

- 7,305 messages that Arks-Layer's patch left untranslated;
- the UI art, redrawn in English;
- the movie subtitles, translated again with Arks-Layer's as a reference;
- the add-ons (DLC).

Thank you to everyone at Arks-Layer who worked on it.

## Switching the language

Your original archives stay untouched. **F10 → Game → Language** switches between English and the original Japanese;
the change applies the next time you start the game. A later run only rebuilds what changed.

## Adding a translation made by others

**Languages** in Setup adds a translation you downloaded yourself, such as [Arks-Layer's English
patch](https://arks-layer.com/nova.php), beside the English and the Japanese. Choose the ZIP, folder or `.cpk` file as its
makers packed it. Setup:

1. recognises the game archives in it by their contents, not their file names. Nearly all the files of the game's own
   archive must be there, so a patch for another game, or a damaged one, is refused;
2. keeps it in `NovaData\Languages`, puts it into the installed game as a language of its own (`lang\<code>`), and does so
   again after every update, repair or return to an earlier version;
3. lists it under the name you give it in **F10 → Game → Language**.

A file that an English translation does not have comes from this project's English. In another language it stays
Japanese. This project includes no such translation and changes nothing in the one you add; its makers' own terms
apply to it.

## Copies that already carry a fan translation

If your copy already has a fan translation in its files (such as Arks-Layer's patch, often found merged into a
"v1.05 English" copy), the build first puts the original Japanese files back, then builds this English on them:

- the update's archive is rebuilt from the untouched base game. Most of the English you then see is still Arks-Layer's
  translation, as above;
- the story movies, which the fan translation re-encoded with its English under the Japanese line, have both lines
  erased before the English subtitles are drawn;
- the opening warning screen, which the fan translation turns into its credits, is drawn again in English.

A fan copy no longer holds everything the original had. One UI texture is gone, so some screens can show noise.
Eight lines that this English leaves untranslated show the base game's older Japanese wording. The story movies
start from the fan's lower-quality re-encode. The build says so when it runs. For the full result, use an unmodified
Japanese copy.

## The font

The English is drawn with Noto Sans ExtraCondensed Medium (SIL Open Font License), which comes with the release and
the repository ([attribution](../../packs/PCSG00351/english/fonts/ATTRIBUTION.md)). You can pick another in Setup
(**Text font**: Segoe UI, or any `.ttf` or `.otf`): each font gets its own size, and a line that would be wider than the
original layout is drawn smaller so it fits. The font is part of the build, so a new font means running Setup again.
