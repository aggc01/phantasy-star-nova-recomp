# PSN_REPATCH: the fan rePatch's PCSG00351 folder (the one that holds its NOVA_FileList_Vita_patch.cpk)
import os, sys
PSNOVA = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
ROOT = os.path.abspath(os.path.join(PSNOVA, '..', '..'))
sys.path.insert(0, PSNOVA)
import cpk

TSV = os.path.join(PSNOVA, 'inventory', 'compare-patch105-vs-repatch.tsv')
JP = os.path.join(ROOT, 'dump', 'decrypted', 'PCSG00351', 'patch0', 'NOVA_FileList_Vita_patch.cpk')
if not os.environ.get('PSN_REPATCH'):
    sys.exit("extract_pairs.py: set PSN_REPATCH to the fan rePatch's PCSG00351 folder")
EN = os.path.join(os.environ['PSN_REPATCH'], 'NOVA_FileList_Vita_patch.cpk')
OUT = os.path.join(ROOT, 'dump', 'psnova-l10n', 'scratch', 'rmd-samples')   # (git-ignored)

rows = []
with open(TSV, encoding='utf-8') as f:
    next(f)
    for line in f:
        c = line.rstrip('\n').split('\t')
        if c[0].startswith('msg_') and c[0].endswith('.rmd') and c[1] == 'changed':
            rows.append((c[0], int(c[5])))  # extract size in English (repatch)
rows.sort(key=lambda r: r[1])
print('changed msg files:', len(rows))
print('smallest:', rows[:3])
print('largest:', rows[-3:])
# 3 short, then 10 spread over the rest
pick = [rows[i] for i in (0, 1, 2)]
rest = rows[3:]
step = max(1, len(rest) // 10)
pick += [rest[i * step] for i in range(10)]
names = []
for n, _ in pick:
    if n not in names:
        names.append(n)
print('picked', len(names), names)

jp = cpk.Cpk(JP)
en = cpk.Cpk(EN)
jmap = {e['path']: e for e in jp.entries}
emap = {e['path']: e for e in en.entries}
os.makedirs(os.path.join(OUT, 'ja'), exist_ok=True)
os.makedirs(os.path.join(OUT, 'en'), exist_ok=True)
for n in names:
    if n not in jmap or n not in emap:
        print('missing', n, n in jmap, n in emap)
        continue
    with open(os.path.join(OUT, 'ja', n), 'wb') as fo:
        fo.write(cpk.read_entry(jp, jmap[n]))
    with open(os.path.join(OUT, 'en', n), 'wb') as fo:
        fo.write(cpk.read_entry(en, emap[n]))
    print('wrote', n, len(cpk.read_entry(jp, jmap[n])), len(cpk.read_entry(en, emap[n])))
jp.close()
en.close()
