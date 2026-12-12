"""dlc_extract.py - decode the Japanese text of the add-on (DLC) message files into one JSON file.

  python dlc_extract.py <add-on folder holding <ID>/<ID>.cpk> <map dir (psnova-l10n/text/map)> <out.json>

Out: {message id: {"dlc": <ID>, "jp": text (build_sheet conventions), "box": [w, h], "unread": n}}
"""
import collections, glob, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'rmdtext')); sys.path.insert(0, HERE)
from rmdlib import Rmd
from build_sheet import load_maps, decode
from cpk import Cpk, read_entry

def main():
    root, mapdir, out = sys.argv[1:4]
    B, G = load_maps(mapdir)
    res = {}
    for d in sorted(glob.glob(os.path.join(root, 'D*'))):
        dlc = os.path.basename(d)
        c = Cpk(os.path.join(d, dlc + '.cpk'))
        for e in c.entries:
            if not e['path'].lower().startswith('msg_') or not e['path'].lower().endswith('.rmd'):
                continue
            raw = read_entry(c, e)
            r = Rmd(raw)
            st = collections.Counter()
            txt, _ = decode(r, B, G, st)
            res[e['path'][4:-4]] = {'dlc': dlc, 'jp': txt, 'box': [r.box[0], r.box[1]],
                                    'unread': st['picture unread'] + st['code unknown']}
    json.dump(res, open(out, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    print(len(res), 'messages;', sum(1 for v in res.values() if v['unread']), 'with unread pictures/codes')
main()
