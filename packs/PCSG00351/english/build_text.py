"""Build the English text and UI archive from your own copy of the game's CPK archives."""

import argparse
import hashlib
import json
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor
from contextlib import ExitStack
from pathlib import Path
from tempfile import TemporaryDirectory

RECIPES = Path(__file__).resolve().with_name('text')
sys.path.insert(0, str(RECIPES))

import apply_spec
import cpk_build
import font_fit
import helpers
import rmdwrite
from center_dialogue_names import patch as center_dialogue_names
from cpk import Cpk, read_entry
from encode_text import Encoder
from rmdlib import Rmd


class Archive:
    def __init__(self, archive):
        self.archive = archive
        self.entries = {entry['path'].casefold(): entry for entry in archive.entries}

    def read(self, name):
        try:
            entry = self.entries[name.casefold()]
        except KeyError as exc:
            raise ValueError(f'{name} is missing from {self.archive.f.name}') from exc
        return read_entry(self.archive, entry)

    def has(self, name):
        return name.casefold() in self.entries


def recipe(name):
    return json.loads((RECIPES / f'{name}.json').read_text(encoding='utf-8'))


def original_font_data(archives):
    for size, (archive, name) in recipe('atlases').items():
        raw = archives[archive].read(name)
        rmd = Rmd(raw)
        dimensions = tuple(map(int, size.split('x')))
        if dimensions != (rmd.W, rmd.H):
            raise ValueError(f'Unexpected atlas dimensions in {name}')
        rmdwrite._templates[dimensions] = raw[rmd.hs:rmd.hs + 0x1e0]

    pictures = {}
    for character, (archive, name, index) in recipe('glyphs').items():
        rmd = Rmd(archives[archive].read(name))
        width, glyph_class = rmd.recs[index][:2]
        pictures[character] = (rmd.glyph(index), width, glyph_class)

    base, patch = (archives[key] for key in ('base', 'patch'))
    charset = (patch if patch.has('BasicCharSet.rmd') else base).read('BasicCharSet.rmd')
    return recipe('codes'), pictures, charset


def message_encoder(archives, font, fallback_font):
    codes, pictures, charset = original_font_data(archives)
    # the font's own size: Glenth Regular at 18 px is what the layout was made with (font_fit.py); menu-type messages are
    # also kept no wider than Glenth's lines (reference-widths.json, encode_text.py _fit_reference)
    settings = dict(recipe('font-metrics'), size=font_fit.text_size(font), reference=recipe('reference-widths')['widths'])
    return Encoder(str(font), str(fallback_font), settings, codes, pictures, charset)


def encode_messages(archives, encoder, messages):
    """({file: data}, {message: (context, size)} of those drawn smaller to fit)"""
    replacements = {}
    encoder.shrunk.clear()
    base, patch = (archives[key] for key in ('base', 'patch'))
    for message_id, (text, context) in messages.items():
        name = f'msg_{message_id}.rmd'
        template = patch.read(name) if patch.has(name) else base.read(name) if base.has(name) else None
        try:
            replacements[name] = encoder.encode(int(message_id), text, template=template, context=context)
        except ValueError as exc:
            raise ValueError(f'English text encoding failed for {name}: {exc}') from exc
    return replacements, dict(encoder.shrunk)


def build_messages(archives, font, fallback_font, stats=None, pool=None):
    size, messages, replacements, drawn_smaller = font_fit.text_size(font), recipe('messages'), {}, {}
    print(f'English text: {font.name} at {size} px', flush=True)
    ids, some = list(messages), 250
    pieces = ({i: messages[i] for i in ids[k:k + some]} for k in range(0, len(ids), some))
    if pool:
        results = pool.map(helper_messages, pieces)
    else:
        encoder = message_encoder(archives, font, fallback_font)
        results = (encode_messages(archives, encoder, piece) for piece in pieces)
    for done, smaller in results:
        replacements.update(done)
        drawn_smaller.update(smaller)
        if len(replacements) % 2000 == 0:
            print(f'Encoded {len(replacements):,} of {len(messages):,} English messages', flush=True)
    shrunk = {}
    for context, _size in drawn_smaller.values():
        shrunk[context] = shrunk.get(context, 0) + 1
    print(f'Encoded {len(replacements):,} English messages'
          + (f'; drawn smaller to fit: {", ".join(f"{n:,} {c}" for c, n in sorted(shrunk.items()))}' if shrunk else ''),
          flush=True)
    if stats is not None:
        stats.update(size=size, shrunk=drawn_smaller, messages=messages)
    return replacements


def build_name_tables(patch):
    """the names the game reads from its tables, not from messages: the story's characters and every crew member of the
    Cold Sleep Counter (issue 41: they kept their Japanese names, so a password's member looked like a random one)"""
    names = recipe('names')
    replacements = {}
    for filename, prefix, column in (('uireferenceparameter.csv', 'StringFix_Name', 4),
                                     ('NpcBaseParameter.csv', 'key', 26)):
        text = patch.read(filename).decode('cp932')
        newline = '\r\n' if '\r\n' in text else '\n'
        rows = []
        for line in text.split(newline):
            fields = line.split(',')
            if len(fields) > column and fields[0].startswith(prefix):
                fields[column] = names.get(fields[column], fields[column])
            rows.append(','.join(fields))
        replacements[filename] = newline.join(rows).encode('cp932')
    return replacements


def scale_label(label, font, factor):
    """a UI label's fixed size, chosen for Glenth, scaled like the text for another font, then stepped down while the
    text is wider or taller than its box (a font's line height relative to its size differs: Noto Sans ExtraCondensed
    came out 1-2 px too tall for 46 boxes)"""
    for key in ('size', 'size_en'):
        if label.get(key) is not None:
            label[key] = font_fit.scaled(label[key], factor)
    size, text = apply_spec.opt(label, 'size', 'en'), apply_spec.opt(label, 'en', 'en')
    if size is None or not text:
        return
    x0, y0, x1, y1 = (int(v) for v in apply_spec.opt(label, 'box', 'en'))
    outline = apply_spec.opt(label, 'outline', 'en')
    stroke = int(apply_spec.opt(label, 'outline_px', 'en', 1)) if outline else 0
    gap, pad = int(apply_spec.opt(label, 'line_gap', 'en', 0)), int(apply_spec.opt(label, 'pad', 'en', 1))
    size = int(size)
    while size > 6:
        width, height, _ = apply_spec._measure(text.split('\n'), apply_spec.font_for(str(font), size), stroke, gap)
        if width <= x1 - x0 - 2 * pad and height <= y1 - y0:
            break
        size -= 1
    label['size_en' if 'size_en' in label else 'size'] = size


def draw_texture(archives, name, spec, font, log):
    factor = font_fit.scale(font)   # the labels' fixed sizes were chosen for Glenth (1: unchanged)
    if factor != 1:
        for label in spec.get('labels', []):
            scale_label(label, font, factor)
    raw = archives[spec['archive']].read(name)
    if hashlib.sha256(raw).hexdigest() != spec['sha256']:
        raise ValueError(f'{name} differs from the original {spec["archive"]} archive used by this English patch')
    return apply_spec.apply(spec, raw, str(font), log=log)


def build_textures(archives, font, allow_missing=False, log=print, pool=None):
    specs = {}
    for name, spec in recipe('textures').items():
        if allow_missing and not archives[spec['archive']].has(name):
            print(f'{name} is missing from this copy (a fan translation dropped it): its English lettering is skipped',
                  flush=True)
            continue
        specs[name] = spec
    replacements = {}
    if pool:
        for name, (data, said) in zip(specs, pool.map(helper_texture, specs, specs.values())):
            replacements[name] = data
            for line in said:
                log(line)
    else:
        for name, spec in specs.items():
            replacements[name] = draw_texture(archives, name, spec, font, log)
    print(f'Redrew {len(replacements)} English UI textures', flush=True)
    return replacements


# ---- several processes: no message and no picture depends on another one. Each helper opens the archives itself

HELPER = {}


def open_archives(base, patch, stack):
    archives = {}
    for region, path in (('base', base), ('patch', patch)):
        archive = Cpk(path)
        stack.callback(archive.close)
        archives[region] = Archive(archive)
    return archives


def helper_start(base, patch, font, fallback_font):
    helpers.start()
    HELPER.update(archives=open_archives(base, patch, ExitStack()), font=font, fallback=fallback_font)


def helper_messages(messages):
    if 'encoder' not in HELPER:
        HELPER['encoder'] = message_encoder(HELPER['archives'], HELPER['font'], HELPER['fallback'])
    return encode_messages(HELPER['archives'], HELPER['encoder'], messages)


def helper_texture(name, spec):
    said = []
    return draw_texture(HELPER['archives'], name, spec, HELPER['font'], said.append), said


def build(base, patch, output, font, allow_missing=False):
    if not font.is_file():
        raise ValueError(f'English font file is missing: {font}')
    fallback_font = Path(os.environ.get('WINDIR', r'C:\Windows')) / 'Fonts' / 'segoeuib.ttf'
    if not fallback_font.is_file():
        raise ValueError(f'Windows Segoe UI Bold fallback font is missing: {fallback_font}')
    if output in (base, patch) or (output.exists() and
                                   any(output.samefile(source) for source in (base, patch))):
        raise ValueError('The English overlay destination would replace an original game archive')

    with ExitStack() as stack:
        archives = open_archives(base, patch, stack)

        def make(pool=None):
            made = build_messages(archives, font, fallback_font, pool=pool)
            made.update(build_name_tables(archives['patch']))
            made.update(build_textures(archives, font, allow_missing, pool=pool))
            return made

        jobs = helpers.count(0.7)
        if jobs > 1:
            print(f'{jobs} processes', flush=True)
            try:
                with ProcessPoolExecutor(jobs, initializer=helper_start, initargs=(base, patch, font, fallback_font)) as pool:
                    replacements = make(pool)
            except helpers.LOST as error:
                print(f'The processes that helped are gone ({error!r}); going on with one', flush=True)
                replacements = make()
        else:
            replacements = make()
        replacements['ui_field.crbpj'] = center_dialogue_names(archives['patch'].read('ui_field.crbpj'))

    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix='text-build-', dir=output.parent) as stage:
        pending = Path(stage) / output.name
        cpk_build.build(patch, pending, replacements)
        os.replace(pending, output)


def main():
    helpers.utf8_output()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path, help='original NOVA_FileList_Vita.cpk from the base game')
    parser.add_argument('update', type=Path, help='original NOVA_FileList_Vita_patch.cpk from the 1.05 update')
    parser.add_argument('output', type=Path, help='destination for the English patch CPK')
    parser.add_argument('--font', type=Path, required=True, help='English font file (TrueType or OpenType)')
    parser.add_argument('--allow-missing-textures', action='store_true',
                        help='an update archive restored from a fan translation: skip UI textures it no longer has')
    args = parser.parse_args()
    try:
        build(*(path.resolve() for path in (args.base, args.update, args.output, args.font)), args.allow_missing_textures)
    except (OSError, ValueError, KeyError, cpk_build.C.CpkError) as exc:
        parser.exit(1, f'English localization setup failed: {exc}\n')


if __name__ == '__main__':
    main()
