"""Check how a font fits the English of Phantasy Star Nova before you build with it.

    python check_font.py <font.ttf> <library title folder> [--out <folder>]

The title folder is <library>/decrypted/PCSG00351 (it holds app0/ and patch0/ with the original Japanese archives).
It runs the same steps as the real build (build_text.py, build_movies.py's subtitle fitting) without writing an archive,
and writes to --out (default: ./font-check-<font name>):
    report.txt     the size chosen for the font, every message drawn smaller to fit, every UI label that does not fit
    menus.png      the menu messages that had to shrink most, each line with a red mark where Glenth's line ends
    ui/*.png       the redrawn UI pictures with labels in this font (the ones that do not fit first)
A font fits when the report's last line says so. Nothing of the game or the installed English is changed.
"""

import argparse
import io
import json
import os
import re
import sys
from contextlib import ExitStack, redirect_stdout
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE / 'movies')]
import build_text  # noqa: E402
import font_fit  # noqa: E402
import aiftex  # noqa: E402
import apply_spec  # noqa: E402
import subtitles  # noqa: E402
from cpk import Cpk  # noqa: E402
from PIL import Image, ImageDraw, ImageFont  # noqa: E402

MENU_SAMPLES = 24
UI_SAMPLES = 12


def subtitle_fit(font):
    recipes = json.loads((HERE / 'movies' / 'english.json').read_text(encoding='utf-8'))
    factor = font_fit.scale(font)
    subtitles.SIZE = font_fit.scaled(subtitles.LAYOUT_SIZE, factor)
    cues = [(text, False) for story in recipes['stories'].values() for text in story['cues'].values() if text]
    cues += [(cue['en'], True) for cue in recipes['opening']['cues']]
    smaller, failed = [], []
    for text, keep_breaks in cues:
        try:
            _, used = subtitles.fit_english(text.replace('\\n', '\n'), 960 - 64, str(font), keep_breaks)
            if used.size < subtitles.SIZE:
                smaller.append((used.size, text))
        except ValueError:
            failed.append(text)
    import build_movies   # the boot notice's own layout code: the Japanese layout, or the centred rows as a fallback
    notice = [(text, ImageFont.truetype(str(build_movies.notice_font(font)), size).getlength(text), size, align)
              for text, size, _, align in build_movies.notice_rows(font, recipes['notice'])]
    too_wide = [(t, w) for t, w, _, align in notice if w > (960 - 40 if align == 'center' else 860 - align[1])]
    layout = (f'the Japanese layout at {notice[-1][2]} px' if notice[-1][3] != 'center' else
              'the older centred layout (the text does not fit the Japanese rows in this font)')
    return subtitles.SIZE, len(cues), smaller, failed, too_wide, layout


def menu_sheet(font, stats, path):
    reference = build_text.recipe('reference-widths')['widths']
    menus = sorted(((size, mid) for mid, (context, size) in stats['shrunk'].items() if context == 'menu'))[:MENU_SAMPLES]
    rows = []
    for size, mid in menus:
        text = stats['messages'][str(mid)][0]
        lines = re.sub(r'\{[^}]*\}', '', text).split('\n')
        widths = reference.get(str(mid), [])
        f = ImageFont.truetype(str(font), size, layout_engine=ImageFont.Layout.BASIC)
        for line, glenth in zip(lines, widths):
            im = Image.new('RGB', (760, 26), (14, 24, 44))
            d = ImageDraw.Draw(im)
            d.text((6, 19), line, font=f, fill=(255, 255, 255), anchor='ls')
            d.line((6 + glenth, 2, 6 + glenth, 24), fill=(255, 70, 60))
            d.text((560, 7), f'{mid}  {size} px', fill=(150, 170, 200))
            rows.append(im)
    if not rows:
        return 0
    sheet = Image.new('RGB', (760, 26 * len(rows)))
    for i, row in enumerate(rows):
        sheet.paste(row, (0, 26 * i))
    sheet.resize((1520, 52 * len(rows)), Image.NEAREST).save(path)
    return len(menus)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('font', type=Path)
    parser.add_argument('title', type=Path, help='<library>/decrypted/PCSG00351')
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    font = args.font.resolve()
    out = (args.out or Path.cwd() / f'font-check-{font.stem}').resolve()
    (out / 'ui').mkdir(parents=True, exist_ok=True)
    base, patch = args.title / 'app0' / 'NOVA_FileList_Vita.cpk', args.title / 'patch0' / 'NOVA_FileList_Vita_patch.cpk'
    family, style = ImageFont.truetype(str(font), 18).getname()
    size = font_fit.text_size(font)
    report = [f'Font: {family} {style} ({font.name})',
              f'Text size: {size} px (the layout was made with Glenth Regular at 18 px; x{font_fit.scale(font):.3f})', '']
    print(report[0], '-', report[1], flush=True)

    fallback = Path(os.environ.get('WINDIR', r'C:\Windows')) / 'Fonts' / 'segoeuib.ttf'
    stats, labels = {}, []
    with ExitStack() as stack:
        archives = {}
        for region, path in (('base', base), ('patch', patch)):
            archive = Cpk(path)
            stack.callback(archive.close)
            archives[region] = build_text.Archive(archive)
        print('Encoding every message as the build does...', flush=True)
        with redirect_stdout(io.StringIO()):
            build_text.build_messages(archives, font, fallback, stats)
        print('Redrawing the UI pictures...', flush=True)
        log = io.StringIO()
        textures = build_text.build_textures(archives, font, log=lambda line: log.write(line + '\n'))
    current = None
    for line in log.getvalue().splitlines():
        if not line.startswith(' '):
            current = line.split()[0]
        elif 'DOES NOT FIT' in line:
            labels.append((current, line.strip()))

    by_context = {}
    for context, used in stats['shrunk'].values():
        by_context.setdefault(context, []).append(used)
    report.append('Messages drawn smaller to fit (dialogue/radio/captions: their box; menu: no line wider than '
                  'the message\'s widest line in Glenth):')
    for context in ('dialogue', 'radio', 'caption', 'menu'):
        used = by_context.get(context, [])
        report.append(f'  {context:9} {len(used):6,}' + (f'   smallest {min(used)} px' if used else ''))
    report.append('')
    report.append(f'UI labels that do not fit their box: {len(labels)} of {log.getvalue().count(" size ")}')
    report += [f'  {name}: {line}' for name, line in labels]
    report.append('')
    sub_size, cues, smaller, failed, notice, notice_layout = subtitle_fit(font)
    report.append(f'Movie subtitles: {sub_size} px; {len(smaller)} of {cues} cues drawn smaller, {len(failed)} do not fit')
    report += [f'  does not fit: {t!r}' for t in failed]
    report.append(f'Boot notice: {notice_layout}')
    report += [f'  boot notice line too wide ({w:.0f} px): {t!r}' for t, w in notice]
    report.append('')

    shown = menu_sheet(font, stats, out / 'menus.png')
    report.append(f'menus.png: the {shown} menu messages that shrank most (red: where Glenth\'s line ends)')
    order = [n for n, _ in labels] + [n for n in textures if n not in {m for m, _ in labels}]
    for name in list(dict.fromkeys(order))[:UI_SAMPLES]:
        data = textures[name]
        width, height, fmt, _ = aiftex.info(data)
        Image.fromarray(aiftex.decode(data[apply_spec.HDR:], width, height, fmt), 'RGBA').save(out / 'ui' / f'{name}.png')
    report.append(f'ui/: {min(UI_SAMPLES, len(order))} redrawn UI pictures')
    report.append('')
    problems = len(labels) + len(failed) + len(notice)
    report.append('Result: the font fits.' if problems == 0 else
                  f'Result: {problems} place(s) do not fit (listed above). The build still works; those labels or lines '
                  'are cut or touch their edges.')
    (out / 'report.txt').write_text('\n'.join(report) + '\n', encoding='utf-8')
    print('\n'.join(report[2:]))
    print(f'\nWritten to {out}')
    return 0 if problems == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
