"""Build the English movie archive from your own copy of the game: the burned-in Japanese subtitles are removed from the
story movies and English subtitles drawn in their place."""

import argparse
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import cv2
import numpy as np

HERE = Path(__file__).resolve().parent
RECIPES = HERE / 'movies'
# (the repository's pipeline/cri; the Windows release passes its own on PYTHONPATH, and installed at a drive's top, as
# C:\Phantasy Star Nova Recomp, this folder has no third parent: an IndexError ended Setup's movie step, 2026-12-04)
sys.path[:0] = [str(RECIPES), str(HERE / 'text')] + ([str(HERE.parents[2] / 'pipeline/cri')] if len(HERE.parents) > 2 else [])

import cleaner
import cpk
import helpers   # (movies/'s own copy, as font_fit)
import repack
import subtitles

try:
    import font_fit   # movies/'s own copy (sync_movie_fit.py): an update ships movies/ without text/ beside it
except Exception as error:   # (see font_scale)
    font_fit, FONT_FIT_ERROR = None, error


def rough_scale(font, sample='The quick brown fox jumps over the lazy dog. WHAT? 0123456789, Ark Gate: Lv.20 (Quest)'):
    """font_fit.scale() estimated from one line: Glenth Regular draws it 610 px wide at 18 px (within 2% of font_fit for
    Segoe UI, Tahoma, Arial and Times; a little large for Noto Sans ExtraCondensed, whose limit is its tall letters)"""
    from PIL import ImageFont
    width = ImageFont.truetype(str(font), 18, layout_engine=ImageFont.Layout.BASIC).getlength(sample)
    return min(1.0, int(18 * 610.0 / width * 2) / 2 / 18) if width else 1.0


def font_scale(font):
    """the subtitle size factor for this font. The failsafe: a missing or broken font_fit (an update ended in
    "No module named 'font_fit'", 2026-12-07) falls back to rough_scale rather than ending the movie step"""
    try:
        if font_fit is None:
            raise FONT_FIT_ERROR
        return font_fit.scale(font)
    except Exception as error:
        print(f'warning: font_fit unavailable ({error!r}); sizing the subtitles from a rough estimate', flush=True)
        return rough_scale(font)


def scaled(value, factor):
    """font_fit.scaled, kept here so the failsafe needs nothing from font_fit"""
    return value if factor == 1 else max(6, int(value * factor))

def file_hash(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def encode(ffmpeg, source, destination, frames, transform, crf=19):
    video = cv2.VideoCapture(str(source))
    try:
        fps = video.get(cv2.CAP_PROP_FPS)
        width = int(video.get(cv2.CAP_PROP_FRAME_WIDTH))
        height = int(video.get(cv2.CAP_PROP_FRAME_HEIGHT))
        if not video.isOpened() or (width, height) != (960, 544) or not 29.9 < fps < 30:
            raise ValueError(f'{source.name}: expected 960 x 544 video at 29.97 FPS')
        command = [
            str(ffmpeg), '-hide_banner', '-loglevel', 'error', '-y',
            '-f', 'rawvideo', '-pix_fmt', 'bgr24', '-s', f'{width}x{height}',
            # (the exact NTSC rate and the originals' 30000 time scale: a decimal rate here gave the track an odd
            # 964257 scale, which the PC plays but the Vita's own player might not)
            '-r', '30000/1001', '-i', '-', '-i', str(source),
            '-map', '0:v', '-map', '1:a', '-c:v', 'libx264', '-preset', 'medium',
            '-crf', str(crf), '-pix_fmt', 'yuv420p', '-profile:v', 'high', '-level', '4.0',
            '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-color_range', 'tv',
            '-video_track_timescale', '30000', '-c:a', 'copy', '-metadata:s:v', 'language=eng',
            '-movflags', '+faststart', str(destination),
        ]
        with subprocess.Popen(command, stdin=subprocess.PIPE) as encoder:
            count = 0
            try:
                while True:
                    ok, frame = video.read()
                    if not ok:
                        break
                    transform(count, frame)
                    encoder.stdin.write(frame.tobytes())
                    count += 1
                encoder.stdin.close()
                if encoder.wait():
                    raise RuntimeError(f'{source.name}: FFmpeg failed to encode the video')
            except BaseException:
                if encoder.poll() is None:
                    encoder.kill()
                raise
        if count != frames:
            raise ValueError(f'{source.name}: decoded {count} frames, expected {frames}')
    finally:
        video.release()


def movie_size(path):
    cap = cv2.VideoCapture(str(path))
    try:
        return (
            int(cap.get(cv2.CAP_PROP_FRAME_WIDTH)),
            int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT)),
            int(cap.get(cv2.CAP_PROP_FRAME_COUNT)),
        )
    finally:
        cap.release()


class Cleaned:
    """filler.fill for one frame after another, the coming frames' made ahead by a few threads: it takes longer than reading and
    encoding them, and most of it is work OpenCV and NumPy do beside each other"""

    def __init__(self, filler, frames, threads=2):
        self.filler, self.frames, self.ahead, self.made = filler, frames, 4 * threads, {}
        self.pool = ThreadPoolExecutor(threads)

    def __enter__(self):
        return self

    def __exit__(self, *_error):
        self.pool.shutdown(cancel_futures=True)

    def apply(self, index, frame):
        for k in range(index, min(self.frames, index + self.ahead)):
            if k not in self.made:
                self.made[k] = self.pool.submit(self.filler.fill, k)
        band = self.made.pop(index).result() if index in self.made else None
        if band is not None:
            frame[self.filler.m0:self.filler.m1] = band


def build_story(ffmpeg, font, source, output, recipe):
    top, bottom = recipe['top'], recipe['bottom']
    signal = np.unpackbits(
        np.frombuffer(bytes.fromhex(recipe['presence_bits']), dtype=np.uint8),
        count=recipe['frames'],
    ).astype(bool)
    analysis = cleaner.analyse(source, top, bottom, recipe['threshold'], signal)
    if len(analysis['lines']) != recipe['expected_lines']:
        raise ValueError(f'{source.name}: the Japanese subtitle detector returned {len(analysis["lines"])} '
                         f'lines, expected {recipe["expected_lines"]}')
    lines = list(subtitles.story_spans(recipe['cues'], analysis['lines'], 960))
    captions = subtitles.Captions(lines, font, 960, 544, (top + bottom) / 2, False)
    print(f'{source.name}: applying {len(captions.layers)} English subtitle cues', flush=True)
    with Cleaned(cleaner.Filler(analysis, top, bottom), recipe['frames']) as cleaned:

        def replace_line(index, frame):
            cleaned.apply(index, frame)
            captions.apply(index, frame)

        encode(ffmpeg, source, output, recipe['frames'], replace_line)


def build_opening(ffmpeg, font, source, output, recipe):
    video = cv2.VideoCapture(str(source))
    fps = video.get(cv2.CAP_PROP_FPS)
    video.release()
    captions = subtitles.Captions(
        subtitles.authored_spans(recipe['cues'], fps, recipe['frames'], 960),
        font, 960, 544, (recipe['top'] + recipe['bottom']) / 2, True,
    )
    print(f'{source.name}: applying {len(captions.layers)} English subtitle cues', flush=True)
    encode(ffmpeg, source, output, recipe['frames'], captions.apply)


def wrap_words(font, size, text, width):
    """greedy word wrap of text to lines no wider than width pixels at this font size"""
    from PIL import ImageFont
    face = ImageFont.truetype(str(font), size, layout_engine=ImageFont.Layout.BASIC)
    lines, line = [], ''
    for word in text.split():
        trial = f'{line} {word}' if line else word
        if line and face.getlength(trial) > width:
            lines.append(line)
            line = word
        else:
            line = trial
    return lines + ([line] if line else [])


# The boot notice is drawn in a normal-width font when the text font is the shipped narrow one: its four rows have room,
# and a wide face reads like the Japanese original's block of text. A font you choose yourself is used as it is.
NOTICE_FONT = 'NotoSans-Medium.ttf'
NARROW_DEFAULT = 'NotoSans-ExtraCondensedMedium.ttf'


def notice_font(font):
    """the font the boot notice is drawn in (see NOTICE_FONT): the one beside the default font. (An update ships this file and
    movies/ without the fonts, and up to 0.3.8 would have drawn the notice in the narrow one)"""
    beside = Path(font).with_name(NOTICE_FONT)
    return beside if Path(font).name == NARROW_DEFAULT and beside.is_file() else Path(font)


def balance_words(font, size, text, width, count):
    """text split into exactly count lines, each no wider than width, as even as possible (the lines before the last as
    close to the full width as they can be, the last one not too short), or None when it does not fit"""
    from itertools import combinations
    from PIL import ImageFont
    face = ImageFont.truetype(str(font), size, layout_engine=ImageFont.Layout.BASIC)
    words, best = text.split(), None
    if count == 1 or len(words) < count:
        return [text] if count == 1 and face.getlength(text) <= width else None
    for cuts in combinations(range(1, len(words)), count - 1):
        bounds = (0, *cuts, len(words))
        lines = [' '.join(words[a:b]) for a, b in zip(bounds, bounds[1:])]
        widths = [face.getlength(line) for line in lines]
        if max(widths) > width:
            continue
        cost = sum((width - w) ** 2 for w in widths[:-1]) + 0.3 * (width - widths[-1]) ** 2
        if best is None or cost < best[0]:
            best = (cost, lines)
    return best and best[1]


def notice_rows(font, recipe):
    """the notice's lines as (text, size, center, align): the recipe's "layout" (the Japanese original's: heading
    centred, the body at its margins over its four rows, each paragraph split evenly into the rows it is given, every
    line but a paragraph's last justified to both margins, the size stepped down until every paragraph fits) or, from
    an older recipe or for a font too wide to fit even at min_size (no words are ever dropped), its fixed centred
    "rows". align: 'center', ('left', x) or ('justify', left, right). font: the text font; the notice is drawn in
    notice_font(font)"""
    font = notice_font(font)
    layout = recipe.get('layout')
    body = layout and layout['body']
    if layout:
        width, size = body['right'] - body['left'], body['size']
        while size >= body['min_size']:
            wrapped = [balance_words(font, size, para['text'], width, para['lines'])
                       or wrap_words(font, size, para['text'], width) for para in body['paragraphs']]
            if all(len(lines) <= para['lines'] for lines, para in zip(wrapped, body['paragraphs'])):
                break
            size -= 1
        else:
            layout = None
    if not layout:
        factor = font_scale(font)   # the notice's sizes were chosen for Glenth (font_fit.py)
        return [(row['text'], scaled(row['size'], factor), row['center'], 'center') for row in recipe['rows']]
    heading = layout['heading']
    rows = [(heading['text'], size, heading['center'], 'center')]
    centers = iter(body['centers'])
    for lines, para in zip(wrapped, body['paragraphs']):
        slots = [next(centers) for _ in range(para['lines'])]
        for i, (line, center) in enumerate(zip(lines, slots)):
            last = i == len(lines) - 1
            align = ('left', body['left']) if last or ' ' not in line else ('justify', body['left'], body['right'])
            rows.append((line, size, center, align))
    return rows


def build_notice(ffmpeg, font, source, output, recipe):
    """the notice drawn into one picture (every word of a line on one baseline, the justified lines word by word),
    laid over black with the original's fades and its sound"""
    from PIL import Image, ImageDraw, ImageFont
    face_path = str(notice_font(font))
    picture = Image.new('RGBA', (960, 544), (0, 0, 0, 0))
    draw = ImageDraw.Draw(picture)
    for line, size, center, align in notice_rows(font, recipe):
        face = ImageFont.truetype(face_path, size)
        ascent, descent = face.getmetrics()
        baseline = round(center + (ascent - descent) / 2)
        if align == 'center':
            draw.text(((960 - face.getlength(line)) / 2, baseline), line, font=face, fill='white', anchor='ls')
        elif align[0] == 'left':
            draw.text((align[1], baseline), line, font=face, fill='white', anchor='ls')
        else:   # justified: each word placed, the spare width shared out between the words
            words = line.split()
            gap = (align[2] - align[1] - sum(face.getlength(word) for word in words)) / (len(words) - 1)
            x = align[1]
            for word in words:
                draw.text((x, baseline), word, font=face, fill='white', anchor='ls')
                x += face.getlength(word) + gap
    picture.save(source.parent / 'notice.png')
    filters = ['[1:v]format=rgba[t]', '[0:v][t]overlay=0:0']
    frames = recipe['frames']
    filters.extend(['fade=t=in:s=0:n=30', f'fade=t=out:s={frames - 30}:n=30', 'format=yuv420p'])
    duration = frames * 1001 / 30000
    subprocess.run([
        str(ffmpeg), '-hide_banner', '-loglevel', 'error', '-y',
        '-f', 'lavfi', '-i', f'color=c=black:s=960x544:r=30000/1001:d={duration:.4f}',
        '-i', 'notice.png', '-i', str(source),
        '-filter_complex', ';'.join(filters[:1]) + ';' + ','.join(filters[1:]) + '[v]',
        '-map', '[v]', '-map', '2:a?', '-c:v', 'libx264', '-profile:v', 'high', '-level', '3.1',
        '-refs', '3', '-preset', 'slow', '-crf', '16', '-colorspace', 'bt709',
        '-color_primaries', 'bt709', '-color_trc', 'bt709', '-color_range', 'tv',
        '-c:a', 'copy', '-metadata:s:v', 'language=eng', '-metadata:s:a', 'language=eng',
        '-movflags', '+faststart', str(output),
    ], cwd=source.parent, check=True)


# A fan translation re-encodes the story movies with its English burned in under the Japanese line, in rows FAN_TOP to
# FAN_BOTTOM (measured on all eight: its letters reach rows 500 to 532, their outline a few rows further).
FAN_TOP, FAN_BOTTOM = 499, 538


def frame_count(path):
    video = cv2.VideoCapture(str(path))
    try:
        return int(video.get(cv2.CAP_PROP_FRAME_COUNT))
    finally:
        video.release()


def build_fan_story(ffmpeg, font, source, output, recipe):
    """a fan translation's story movie, in two passes: the Japanese line is erased as in an original copy (the recipe's
    band and timing), then the fan's English line under it, with its own timing found in its own rows; then the English
    subtitles are drawn with the timings recorded from the original (recipe['spans'], dev/psnova/make_movie_spans.py)"""
    frames = frame_count(source)
    original = np.unpackbits(np.frombuffer(bytes.fromhex(recipe['presence_bits']), dtype=np.uint8),
                             count=recipe['frames']).astype(bool)
    # the fan re-encode starts on the original's first frame (checked against the originals for all eight movies: it only
    # gains or loses a frame at the end), so the recorded timings apply as they are
    signal = np.zeros(frames, bool)
    count = min(frames, len(original))
    signal[:count] = original[:count]
    top, bottom = recipe['top'], recipe['bottom']
    print(f'{source.name}: fan re-encode, {frames} frames; erasing the Japanese line', flush=True)
    analysis = cleaner.analyse(source, top, bottom, recipe['threshold'], signal)
    first = source.with_name('clean-japanese.mp4')
    with Cleaned(cleaner.Filler(analysis, top, bottom), frames) as cleaned:
        encode(ffmpeg, source, first, frames, cleaned.apply, crf=8)   # (near-lossless: read again by the second pass)
    del cleaned, analysis
    print(f'{source.name}: erasing the fan translation\'s English line', flush=True)
    # (its letters are outlined in black: found by the white strokes or the outline, and masked wider than the Japanese;
    # no background cut: the fan's lines follow each other so closely that their letters would pass for background)
    analysis = cleaner.analyse(first, FAN_TOP, FAN_BOTTOM, recipe['threshold'], np.zeros(frames, bool),
                               detect=cleaner.outlined, bgcut=False)
    # each frame's own letters are masked as they are: the persistence vote and the tall-structure rule suit the Japanese
    # line, but here they drop letters beside dark scenery
    analysis['K30'] = analysis['TH'] > cleaner.TH_MASK
    analysis['present'] |= (analysis['TH'] > cleaner.TH_DET).sum(axis=(1, 2)) > recipe['threshold']
    filler = cleaner.Filler(analysis, FAN_TOP, FAN_BOTTOM, grow=np.ones((13, 13), np.uint8), near=np.ones((9, 9), np.uint8))
    spans = [({'en': recipe['cues'].get(str(i), '')}, min(a, frames - 1), min(b, frames - 1), x0, x1)
             for i, (a, b, x0, x1) in enumerate(recipe['spans'])]
    captions = subtitles.Captions(spans, font, 960, 544, (top + bottom) / 2, False)
    print(f'{source.name}: applying {len(captions.layers)} English subtitle cues', flush=True)
    with Cleaned(filler, frames) as cleaned:

        def remove_fan_and_caption(index, frame):
            cleaned.apply(index, frame)
            captions.apply(index, frame)

        encode(ffmpeg, first, output, frames, remove_fan_and_caption)


def build_clip(base, work, cache, font, ffmpeg, fan, size, name, recipe, build):
    """one movie, made in cache/ unless an earlier run left it there whole (its receipt says so). Returns its name"""
    subtitles.SIZE = size
    cv2.setNumThreads(2)
    archive = cpk.Cpk(base)
    try:
        entry = next((entry for entry in archive.entries if entry['path'] == name), None)
        if entry is None:
            raise ValueError(f'{base.name}: missing {name}')
        body = cpk.read_entry(archive, entry)
    finally:
        archive.close()
    if hashlib.sha256(body).hexdigest() != recipe['sha256']:
        if not fan:
            raise ValueError(f'{base.name}: {name} does not match the supported Japanese original')
        if build is build_story:
            build = build_fan_story
        elif build is not build_notice:
            raise ValueError(f'{base.name}: {name} is neither the original nor a known fan-translated movie')
    destination = cache / name
    receipt = destination.with_suffix('.sha256')
    if destination.is_file() and receipt.is_file() and receipt.read_text() == file_hash(destination):
        print(f'{name}: using verified output from the previous setup run', flush=True)
        return name
    with tempfile.TemporaryDirectory(prefix='clip-', dir=work) as scratch:
        stage = Path(scratch)
        original = stage / name
        original.write_bytes(body)
        del body
        frames = frame_count(original) if build is build_fan_story else recipe['frames']
        generated = stage / 'output.mp4'
        build(ffmpeg, font, original, generated, recipe)
        if movie_size(generated) != (960, 544, frames):
            raise ValueError(f'{name}: encoded frame count or size does not match the source')
        digest = file_hash(generated)
        os.replace(generated, destination)
        receipt.write_text(digest, encoding='ascii')
    return name


def replace_movies(base, out, work, font, ffmpeg, fan=False):
    """fan: the archive is a fan translation's. Each clip that is still the original is built as usual; a story movie the
    fan re-encoded is cleaned of both subtitle lines (build_fan_story); the warning notice, which a fan translation turns
    into its credits, is drawn from the recipe as always (only its sound comes from the clip)"""
    recipes = json.loads((RECIPES / 'english.json').read_text(encoding='utf-8'))
    key_files = [Path(__file__), font, notice_font(font), ffmpeg, *sorted(RECIPES.glob('*.py')), RECIPES / 'english.json',
                 *(path for path in (RECIPES / n for n in ('font_fit.py', 'font-metrics.json', 'font-sample.json'))
                   if path.is_file())]   # (the font's size; missing ones only under the failsafe above)
    subtitles.SIZE = scaled(subtitles.LAYOUT_SIZE, font_scale(font))
    key = ''.join(file_hash(path) for path in key_files) + (' fan' if fan else '')
    key = hashlib.sha256(key.encode('ascii')).hexdigest()
    work.mkdir(parents=True, exist_ok=True)
    cache = work / key
    cache.mkdir(exist_ok=True)
    clips = [(f'{name}.mp4', recipe, build_story) for name, recipe in recipes['stories'].items()]
    clips += [('OpeningDemo.mp4', recipes['opening'], build_opening),
              ('Attention.mp4', recipes['notice'], build_notice)]

    common = (base, work, cache, font, ffmpeg, fan, subtitles.SIZE)

    def say(done, name):
        print(f'English movies ({done}/{len(clips)}) {name}', flush=True)

    jobs = helpers.count(2.2, threads_each=4)
    if jobs > 1:
        print(f'{jobs} movies at once', flush=True)
        try:
            with ProcessPoolExecutor(jobs, initializer=helpers.start) as pool:
                # (the longest first, so that no long one is left alone at the end)
                made = [pool.submit(build_clip, *common, *clip) for clip in sorted(clips, key=lambda clip: -clip[1]['frames'])]
                try:
                    for done, clip in enumerate(as_completed(made), 1):
                        say(done, clip.result())
                except BaseException:
                    pool.shutdown(wait=False, cancel_futures=True)
                    raise
        except helpers.LOST as error:
            print(f'The processes that helped are gone ({error!r}); going on with one', flush=True)
            jobs = 1
    if jobs == 1:   # (what is made already is only checked)
        for done, clip in enumerate(clips, 1):
            say(done, build_clip(*common, *clip))
    replacements = {name: cache / name for name, _recipe, _build in clips}
    with tempfile.TemporaryDirectory(prefix='movie-cpk-', dir=out.parent) as scratch:
        stage = Path(scratch) / out.name
        repack.replace(base, stage, replacements)
        os.replace(stage, out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--font', type=Path, required=True)
    parser.add_argument('--ffmpeg', type=Path, required=True)
    parser.add_argument('--work', type=Path, help='local cache for interrupted builds')
    parser.add_argument('--fan', action='store_true',
                        help='a fan-translated archive: erase its dual subtitles and draw the English ones')
    args = parser.parse_args()
    base, output = args.source.resolve(), args.output.resolve()
    if base == output:
        parser.error('the source and output archives must be different files')
    for label, path in [('source movie archive', base), ('English font', args.font), ('FFmpeg', args.ffmpeg)]:
        if not path.is_file():
            parser.error(f'missing {label}: {path}')
    output.parent.mkdir(parents=True, exist_ok=True)
    font, ffmpeg = args.font.resolve(), args.ffmpeg.resolve()
    if args.work:
        replace_movies(base, output, args.work.resolve(), font, ffmpeg, args.fan)
    else:
        with tempfile.TemporaryDirectory(prefix='nova-movies-', dir=output.parent) as scratch:
            replace_movies(base, output, Path(scratch), font, ffmpeg, args.fan)


if __name__ == '__main__':
    main()
