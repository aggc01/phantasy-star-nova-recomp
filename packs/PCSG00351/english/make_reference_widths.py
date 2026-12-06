"""Record how wide every line of the menu-type English messages is in Glenth Regular at 18 px: text/reference-widths.json.

The messages that are not dialogue, radio or captions are not re-wrapped, and the widths of their boxes are not known.
The layout was checked in the game with Glenth Regular, so another font draws a message smaller until none of its lines
is wider than Glenth's (encode_text.py _fit_reference). This file holds Glenth's widths, so a player never needs Glenth.

Run it again with your Glenth copy whenever text/messages.json changes:
    python make_reference_widths.py <NOVA_FileList_Vita.cpk> <NOVA_FileList_Vita_patch.cpk> --font glenthregular.ttf
"""

import argparse
import hashlib
import json
import os
import sys
from contextlib import ExitStack
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_text  # noqa: E402
from cpk import Cpk  # noqa: E402
from encode_text import Encoder  # noqa: E402

OUT = build_text.RECIPES / 'reference-widths.json'
GLENTH_SHA256 = 'eb9bf6e6c482e82307a6b505c58a3e70499c137dfddb98c7a53fc404d3745e0f'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('base', type=Path)
    parser.add_argument('update', type=Path)
    parser.add_argument('--font', type=Path, required=True, help='Glenth Regular 1.004 (glenthregular.ttf)')
    args = parser.parse_args()
    digest = hashlib.sha256(args.font.read_bytes()).hexdigest()
    if digest != GLENTH_SHA256:
        parser.exit(1, f'{args.font} is not the Glenth Regular 1.004 file the layout was checked with\n')
    fallback = Path(os.environ.get('WINDIR', r'C:\Windows')) / 'Fonts' / 'segoeuib.ttf'
    with ExitStack() as stack:
        archives = {}
        for region, path in (('base', args.base), ('patch', args.update)):
            archive = Cpk(path)
            stack.callback(archive.close)
            archives[region] = build_text.Archive(archive)
        codes, pictures, charset = build_text.original_font_data(archives)
    settings = build_text.recipe('font-metrics')
    encoder = Encoder(str(args.font), str(fallback), settings, codes, pictures, charset)
    widths = {}
    for message_id, (text, context) in build_text.recipe('messages').items():
        if context is not None:
            continue
        lines = [[]]
        for item in encoder.parse(text):
            if item[0] == 'nl':
                lines.append([])
            else:
                lines[-1].append(item)
        widths[message_id] = [encoder.english_width(line) for line in lines]
    data = {'font': 'Glenth Regular 1.004', 'sha256': digest, 'size': settings['size'], 'widths': widths}
    OUT.write_text(json.dumps(data, separators=(',', ':')) + '\n', encoding='utf-8')
    print(f'wrote {OUT}: {len(widths):,} messages')


if __name__ == '__main__':
    main()
