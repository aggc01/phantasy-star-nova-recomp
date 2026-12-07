"""The size the English is drawn at with a given font.

The English layout was made with Glenth Regular at 18 px, a narrow font: at 18 px most other fonts are 15-35% wider, and
menu lines (which are not re-wrapped) would run past their boxes. A font therefore gets the largest size, at most
font-metrics.json "size" in 0.5 px steps, at which
- a sample of menu lines (every fifth line of the messages that are not dialogue) is no wider in total than Glenth's at
  18 px ("reference_width"), and
- tall letters (accented capitals, descenders, brackets) stay inside the game's 21-px glyph picture on its baseline.
Glenth itself stays at 18 px, so its output is unchanged. The UI art's fixed label sizes and the movie subtitles scale by
the same factor (scale()). Measured on 2026-12-06: Noto Sans ExtraCondensed Medium 17, Segoe UI 15, Tahoma 15.
"""

import json
import re
from functools import lru_cache
from pathlib import Path

from PIL import ImageFont

HERE = Path(__file__).resolve().parent
CELL = 21                         # the game's glyph picture height (encode_text.py draws 21-px tall pictures)
TALL = 'ÁÉÍÓÚÀÇÑÄÖ|()[]gjpqy'
STEP = 0.5
SMALLEST = 8


def metrics():
    return json.loads((HERE / 'font-metrics.json').read_text(encoding='utf-8'))


@lru_cache(maxsize=1)
def sample_lines():
    if not (HERE / 'messages.json').is_file():   # the copy in movies/ (sync_movie_fit.py) carries only the sample
        return tuple(json.loads((HERE / 'font-sample.json').read_text(encoding='utf-8')))
    messages = json.loads((HERE / 'messages.json').read_text(encoding='utf-8'))
    lines = []
    for text, context in messages.values():
        if context is None:
            for line in re.sub(r'\{[^}]*\}', '', text).split('\n'):
                if len(line) > 3 and all(ord(ch) < 0x250 for ch in line):
                    lines.append(line)
    return tuple(lines[::5])


def sample_width(font_path, size):
    font = ImageFont.truetype(str(font_path), size, layout_engine=ImageFont.Layout.BASIC)
    return sum(font.getlength(line) for line in sample_lines())


def fits_height(font_path, size, baseline):
    font = ImageFont.truetype(str(font_path), size, layout_engine=ImageFont.Layout.BASIC)
    _, top, _, bottom = font.getbbox(TALL, anchor='ls')
    return baseline + top >= 0 and baseline + bottom <= CELL


@lru_cache(maxsize=8)
def text_size(font_path):
    """the English text size for this font file (an int when it is whole)"""
    m = metrics()
    size = float(m['size'])
    limit = m['reference_width'] * 1.0005
    while size > SMALLEST and (sample_width(font_path, size) > limit or not fits_height(font_path, size, m['baseline'])):
        size -= STEP
    return int(size) if size.is_integer() else size


def scale(font_path):
    """this font's size over the size the layout was made with (1 for Glenth)"""
    return text_size(font_path) / metrics()['size']


def scaled(value, factor):
    """a fixed size (UI label, subtitle) for a font drawn `factor` times the layout's size"""
    return value if factor == 1 else max(6, int(value * factor))


if __name__ == '__main__':
    import sys
    for path in sys.argv[1:]:
        print(f'{path}: {text_size(path)} px (x{scale(path):.3f}), sample width {sample_width(path, metrics()["size"]):.0f} '
              f'at {metrics()["size"]} px, reference {metrics()["reference_width"]}')
