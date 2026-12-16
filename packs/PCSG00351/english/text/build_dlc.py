"""Build the English text of the add-ons (DLC): one translated archive per add-on, in the language overlay.

  build_dlc.py <base cpk> <update cpk> <add-on folder> <output folder> --font F

<add-on folder> holds <ID>/<ID>.cpk for each add-on (the game's addcont0). For every add-on whose messages the recipe
dlc_messages.json (beside this script) covers, <output folder>/<ID>/<ID>.cpk is the add-on's own archive with those
messages replaced by the English ones. The runtime reads it from lang/<code>/addcont0/<ID>/<ID>.cpk (runtime/core/io.c
host_path_lang). The add-on's own files are only read.

It lives in text/ so that it travels with the English text (an update of the text brings it along), and it finds
build_text.py one folder up. localize.py runs it in the development pipeline, the release's Setup after every build.
"""
import argparse
import os
import sys
from contextlib import ExitStack
from pathlib import Path
from tempfile import TemporaryDirectory

RECIPES = Path(__file__).resolve().parent
# the recipes and their modules here, build_text.py one folder up (Setup runs this in isolated mode, which adds neither)
sys.path[:0] = [str(RECIPES), str(RECIPES.parent)]

import cpk_build
import font_fit
from cpk import Cpk, read_entry
from encode_text import Encoder
from build_text import Archive, original_font_data, recipe


def build(base, patch, addons, output, font):
    fallback_font = Path(os.environ.get('WINDIR', r'C:\Windows')) / 'Fonts' / 'segoeuib.ttf'
    if not fallback_font.is_file():
        raise ValueError(f'Windows Segoe UI Bold fallback font is missing: {fallback_font}')
    messages = recipe('dlc_messages')
    with ExitStack() as stack:
        archives = {}
        for region, path in (('base', base), ('patch', patch)):
            archive = Cpk(path)
            stack.callback(archive.close)
            archives[region] = Archive(archive)
        codes, pictures, charset = original_font_data(archives)
        settings = dict(recipe('font-metrics'), size=font_fit.text_size(font),
                        reference=recipe('reference-widths')['widths'])
        encoder = Encoder(str(font), str(fallback_font), settings, codes, pictures, charset)
        done = 0
        for folder in sorted(p for p in addons.iterdir() if p.is_dir()):
            source = folder / f'{folder.name}.cpk'
            if not source.is_file():
                continue
            replacements = {}
            archive = Cpk(source)
            try:
                for entry in archive.entries:
                    name = entry['path']
                    if not (name.startswith('msg_') and name.endswith('.rmd')):
                        continue
                    text = messages.get(name[4:-4])
                    if text is None:
                        continue
                    try:
                        replacements[name] = encoder.encode(int(name[4:-4]), text[0], template=read_entry(archive, entry),
                                                            context=text[1])
                    except ValueError as exc:
                        raise ValueError(f'English text encoding failed for {folder.name}/{name}: {exc}') from exc
            finally:
                archive.close()
            if not replacements:
                continue
            target = output / folder.name / source.name
            target.parent.mkdir(parents=True, exist_ok=True)
            with TemporaryDirectory(prefix='dlc-build-', dir=target.parent) as stage:
                pending = Path(stage) / source.name
                cpk_build.build(source, pending, replacements, log=lambda *a: None)
                os.replace(pending, target)
            done += 1
            print(f'{folder.name}: {len(replacements)} English messages', flush=True)
    print(f'English add-ons: {done} archives in {output}', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('base', 'update', 'addons', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--font', type=Path, required=True)
    args = parser.parse_args()
    try:
        build(*(p.resolve() for p in (args.base, args.update, args.addons, args.output, args.font)))
    except (OSError, ValueError, KeyError, cpk_build.C.CpkError) as exc:
        parser.exit(1, f'English add-on setup failed: {exc}\n')


if __name__ == '__main__':
    main()
