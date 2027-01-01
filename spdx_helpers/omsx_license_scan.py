#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

"""Scan git-tracked source files of openMSX for license notices and SPDX tags.

usage: omsx_license_scan.py REPO OUT.csv [--default-spdx ID]
"""
import csv, os, re, subprocess, sys, collections

repo, out = sys.argv[1], sys.argv[2]
default_spdx = "GPL-2.0-or-later"  # default for the openMSX project now that we cleared this up at the end of 2026 :-)

if '--default-spdx' in sys.argv:
    default_spdx = sys.argv[sys.argv.index('--default-spdx') + 1]

SRC_EXT = {'cc', 'hh', 'h', 'mm', 'ii', 'tcl', 'py', 'vert', 'frag', 'asm', 'z80'}
# directory-level LICENSE files (read and verified by hand, see notes)
DIR_LICENSE = {
    'src/3rdparty/imgui/': ('MIT', 'src/3rdparty/imgui/LICENSE.txt'),
    'src/3rdparty/ImGuiFileDialog/': ('MIT', 'src/3rdparty/ImGuiFileDialog/LICENSE'),
}

files = subprocess.check_output(['git', '-C', repo, 'ls-files'], text=True).splitlines()
skipped = collections.Counter()
todo = []
for f in files:
    if any(p.startswith('.') for p in f.split('/')):
        skipped['hidden path'] += 1; continue
    ext = f.rsplit('.', 1)[-1] if '.' in os.path.basename(f) else ''
    if ext not in SRC_EXT:
        skipped['ext ' + (ext or '(none)')] += 1; continue
    todo.append((f, ext))

def norm(text):
    lines = []
    for l in text.splitlines():
        l = re.sub(r'^\s*(//+|/\*+|\*+/?|#+)\s?', '', l)
        lines.append(l.strip())
    return re.sub(r'\s+', ' ', ' '.join(lines))

def lineno(text, pat, flags=re.I):
    m = re.search(pat, text, flags)
    return text.count('\n', 0, m.start()) + 1 if m else 0

def snippet(text, ln):
    l = text.splitlines()[ln - 1].strip()
    return ('L%d: %s' % (ln, l))[:110]

rows = []
for f, ext in todo:
    with open(os.path.join(repo, f), 'rb') as fh:
        text = fh.read().decode('latin-1')
    head = '\n'.join(text.splitlines()[:80] + text.splitlines()[-60:])
    n_all, n_head = norm(text), norm(head)
    r = dict(path=f, ext=ext, has_spdx='no', spdx_found='', detected_license='',
             evidence='', basis='', proposed_spdx='', needs_review='no', notes='')

    m = re.search(r'SPDX-License-Identifier:\s*(.+)', text)
    if m:
        r['has_spdx'] = 'yes'
        r['spdx_found'] = m.group(1).strip(' */')
        r['evidence'] = snippet(text, lineno(text, r'SPDX-License-Identifier'))

    det = None  # (license, rule-regex, review?, note)
    if re.search(r'ALTERNATIVE A - MIT License', text) and re.search(r'ALTERNATIVE B - Public Domain \(www\.unlicense\.org\)', text):
        det = ('MIT OR Unlicense', r'ALTERNATIVE A - MIT License', False, 'stb dual license (choose either)')
    elif re.search(r'license:\s*BSD-3-Clause', text):
        det = ('BSD-3-Clause', r'license:\s*BSD-3-Clause', False, 'MAME-style license tag; file adapted from MAME')
    elif 'covered by this license' in n_head and 'to any person or organization' in n_head:
        det = ('BSL-1.0', r'to any person or organization', False, 'text matches the Boost Software License')
    elif re.search(r'BSD 2-Clause License', text):
        det = ('BSD-2-Clause', r'BSD 2-Clause License', False, '')
    elif re.search(r'CC0 Public Domain Dedication', text):
        det = ('CC0-1.0', r'CC0 Public Domain Dedication', False, '')
    elif 'Lesser General Public License' in n_head and re.search(r'version 2\.1 of the License, or \(at your option\) any later version', n_head):
        det = ('LGPL-2.1-or-later', r'Lesser General Public', False, 'upstream notice; check if openMSX changes are relicensed')
    elif 'Library General Public License' in n_head and re.search(r'version 2 of the License, or \(at your option\) any later version', n_head):
        det = ('LGPL-2.0-or-later', r'Library General Public', False, 'derived from SDL_png (GNU Library GPL v2 or later)')
    elif 'free and unencumbered software released into the public domain' in n_head and r['spdx_found']:
        det = ('Unlicense AND ' + r['spdx_found'], r'unencumbered software', True,
               'mixed file: Unlicense header + embedded third-party code tagged ' + r['spdx_found'])
    elif re.search(r'either version 2 of the License, or \(at your option\) any later version', n_head):
        det = ('GPL-2.0-or-later', r'any later version', False, 'upstream notice; check if openMSX changes are relicensed')
    elif 'GNU General Public License version 2 (GPLv2' in n_head:
        det = ('GPL-2.0 (for inclusion in openMSX) + permissive otherwise', r'GNU General Public License version 2', True,
               'custom notice: GPLv2 for inclusion with openMSX, otherwise free use if notice kept')
    elif re.search(r'Under GPL License', text):
        det = ('GPL (version unspecified)', r'Under GPL License', True, 'code based on work by another author; GPL version not stated')
    elif re.search(r'Permission is hereby granted, free of charge, to any person obtaining a copy', n_head) or \
            re.search(r'\b(Licence|License):\s*MIT\b|^\W*MIT License', head, re.I | re.M):
        det = ('MIT', r'Permission is hereby granted|Licen[cs]e:\s*MIT|MIT License', False, '')
    elif re.search(r'public domain', n_head, re.I):
        det = ('public domain (claimed in file)', r'public domain', True,
               'SPDX has no public-domain id; needs a human decision (e.g. CC0-1.0 or LicenseRef-)')

    if det:
        r['detected_license'], pat, rev, note = det
        ln = lineno(text, pat)
        if ln and not r['evidence']:
            r['evidence'] = snippet(text, ln)
        r['basis'] = 'notice in file'
        r['notes'] = note
        if rev:
            r['needs_review'] = 'yes'; r['proposed_spdx'] = 'NEEDS-REVIEW'
        else:
            r['proposed_spdx'] = det[0]
            # files with a notice that are openMSX-modified derivatives
            if not f.startswith('src/3rdparty/') and det[0] in ('MIT', 'BSD-3-Clause', 'BSD-2-Clause', 'BSL-1.0', 'CC0-1.0', 'GPL-2.0-or-later', 'LGPL-2.0-or-later', 'LGPL-2.1-or-later'):
                r['notes'] = (r['notes'] + '; ' if r['notes'] else '') + 'openMSX-modified derivative: confirm expression covers openMSX changes'
                r['needs_review'] = 'yes'
    else:
        for d, (lic, lf) in DIR_LICENSE.items():
            if f.startswith(d):
                r['detected_license'] = lic
                r['basis'] = 'directory LICENSE file (%s)' % lf
                r['proposed_spdx'] = lic
                if 'CustomFont' in f:
                    r['needs_review'] = 'yes'
                    r['notes'] = 'generated icon-font data; license of the font itself not stated in repo'
                break
        else:
            if r['spdx_found']:
                r['detected_license'] = r['spdx_found']
                r['basis'] = 'SPDX tag in file (project default per README/maintainer)'
            else:
                r['detected_license'] = '(no notice in file)'
                r['basis'] = 'project default (README: GPL, text in doc/GPL.txt)'
            r['proposed_spdx'] = default_spdx
            if default_spdx.startswith('DECISION'):
                r['needs_review'] = 'yes'

    if r['has_spdx'] == 'yes':
        r['notes'] = (r['notes'] + '; ' if r['notes'] else '') + 'already has SPDX tag'
    rows.append(r)

for r in rows:
    r['spdx_ok'] = 'n/a' if r['has_spdx'] == 'no' else ('yes' if r['spdx_found'] == r['proposed_spdx'] else 'no')
rows.sort(key=lambda r: r['path'])
cols = ['path', 'ext', 'has_spdx', 'spdx_found', 'spdx_ok', 'detected_license', 'basis', 'evidence', 'proposed_spdx', 'needs_review', 'notes']
with open(out, 'w', newline='', encoding='utf-8') as fh:
    w = csv.DictWriter(fh, fieldnames=cols, extrasaction='ignore')
    w.writeheader(); w.writerows(rows)

print('files scanned:', len(rows), ' skipped (non-source/hidden):', sum(skipped.values()))
print('has SPDX:', sum(r['has_spdx'] == 'yes' for r in rows))
print('detected license counts:')
for k, v in collections.Counter(r['detected_license'] for r in rows).most_common():
    print('  %5d  %s' % (v, k))
print('needs_review:', sum(r['needs_review'] == 'yes' for r in rows))
print('top skipped:', skipped.most_common(8))
