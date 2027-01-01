#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

"""Insert an SPDX-License-Identifier line into openMSX files listed in the CSV.

usage: omsx_spdx_tag.py REPO CSV [--apply]
Selects rows: needs_review=no, has_spdx=no, proposed_spdx=GPL-2.0-or-later, not under src/3rdparty/.
"""
import csv, os, sys, collections

repo, csv_path = sys.argv[1], sys.argv[2]
apply_ = '--apply' in sys.argv
TAG = 'SPDX-License-Identifier: GPL-2.0-or-later'
PREFIX = {'cc': '//', 'hh': '//', 'h': '//', 'mm': '//', 'ii': '//', 'vert': '//', 'frag': '//',
          'tcl': '#', 'py': '#', 'asm': ';', 'z80': ';'}

rows = [r for r in csv.DictReader(open(csv_path, encoding='utf-8'))
        if r['needs_review'] == 'no' and r['has_spdx'] == 'no'
        and r['proposed_spdx'] == 'GPL-2.0-or-later' and not r['path'].startswith('src/3rdparty/')]

stats = collections.Counter(); sample = []
for r in rows:
    p = os.path.join(repo, r['path'])
    b = open(p, 'rb').read()
    if b'SPDX-License-Identifier' in b:
        stats['skip: already tagged'] += 1; continue
    if not b.strip():
        stats['skip: empty'] += 1; continue
    if b.startswith(b'\xef\xbb\xbf') or b'\r\n' in b:
        stats['skip: BOM/CRLF'] += 1; continue
    line = ('%s %s\n' % (PREFIX[r['ext']], TAG)).encode()
    if b.startswith(b'#!'):
        first, _, rest = b.partition(b'\n')
        new = first + b'\n' + line + rest
        stats['shebang -> line 2'] += 1
    else:
        new = line + b
        stats['line 1'] += 1
    if len(sample) < 3 or (b.startswith(b'#!') and len(sample) < 5):
        sample.append((r['path'], new.split(b'\n')[:3]))
    if apply_:
        with open(p, 'r+b') as fh:   # r+b keeps mode/ownership
            fh.write(new); fh.truncate()
    stats['files ' + ('changed' if apply_ else 'would change')] += 1
for k, v in sorted(stats.items()): print('%-22s %d' % (k, v))
for path, head in sample: print(path, head)
