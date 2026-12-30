"""Keep the movie builder's copies of the text builder's files in step with them.

build_movies.py sizes the subtitles with font_fit.py, which lives in text/. An update ships the movies alone (build_movies.py
and movies/, unpacked under NovaData\\Updates with no text/ beside it), and the first such update failed with
"No module named 'font_fit'" (2026-12-07). So movies/ carries its own copy: font_fit.py and font-metrics.json as they are,
and font-sample.json, the menu lines font_fit.py measures (taken from text/messages.json, which is too big to copy).
helpers.py (several processes) is another.

  python sync_movie_fit.py           write the copies
  python sync_movie_fit.py --check   exit 1 if a copy is missing or out of date (publish_update_feed.py runs this)
"""

import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
TEXT, MOVIES = HERE / 'text', HERE / 'movies'


def wanted():
    sys.path.insert(0, str(TEXT))
    import font_fit
    sample = json.dumps(list(font_fit.sample_lines()), ensure_ascii=False, indent=0) + '\n'
    return {'font_fit.py': (TEXT / 'font_fit.py').read_bytes(),
            'helpers.py': (TEXT / 'helpers.py').read_bytes(),
            'font-metrics.json': (TEXT / 'font-metrics.json').read_bytes(),
            'font-sample.json': sample.encode('utf-8')}


def main():
    check = '--check' in sys.argv[1:]
    stale = [name for name, data in wanted().items()
             if not (MOVIES / name).is_file() or (MOVIES / name).read_bytes() != data]
    if check:
        for name in stale:
            print(f'movies/{name} is missing or differs from text/: run sync_movie_fit.py')
        sys.exit(1 if stale else 0)
    for name, data in wanted().items():
        (MOVIES / name).write_bytes(data)
    print('wrote ' + ', '.join(f'movies/{name}' for name in wanted()) if stale else 'already in step')


if __name__ == '__main__':
    main()
