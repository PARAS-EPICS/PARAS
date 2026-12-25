#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Check the licence information of PARAS, of a TOP of PARAS applications,
or of paras-thirdparty.

    tools/check_licenses.py [--fix] [ROOT]              the PARAS tree (make check-licenses)
    tools/check_licenses.py --top [--fix] TOP           a TOP of applications
                                                        (make check-licenses there)
    tools/check_licenses.py --thirdparty [--fix] DIR    paras-thirdparty (make check there)

The PARAS tree (default ROOT: the tree this script is in) holds only
PARAS-licensed files; third-party code is in paras-thirdparty
(docs/THIRD_PARTY.md). Checked:
  1. LICENSE and COPYRIGHT exist.
  2. Every source file (C/C++, Python, shell, make, qmake, CMake, JS, QML)
     has the line "SPDX-License-Identifier: LicenseRef-PARAS" near the top;
     any other licence is refused (such a file belongs in paras-thirdparty or
     in an application TOP). --fix adds the line where it is missing.
  3. App templates (templates/) carry the placeholder _LICENSE_, which
     makeApp.py replaces with the App's licence.
  4. No script, makefile or CMake file downloads code from github.com:
     downloads are paras-thirdparty's (its `make fetch`).
  5. Qt projects (.pro, .pri) use only Qt modules available under the LGPL
     (no GPL-only modules such as Qt Charts); run it on paras-apps too.

--top (paras-gateway, paras-archiver, paras-tutorials, or a TOP made by
makeApp.py): LICENSE and an SPDX line in every source file are required;
other licences are allowed. When the TOP has licenses/, each identifier other
than LicenseRef-PARAS needs its text there; a THIRD_PARTY_NOTICES.md, when
present, must name every repository the TOP downloads.

--thirdparty: THIRD_PARTY_NOTICES.md and licenses/ are required; every file
named licenses/<x>.txt in the notices exists; every source file except the
vendor boot files (zynqmp/vendor/) and the downloads (src/) has an SPDX line
whose licence text is in licenses/; every downloaded repository is named in
the notices.

Exit status 0 when everything is in order, 1 otherwise (one line per problem).
"""
import os
import re
import subprocess
import sys

SOURCE_EXT = ('.c', '.cc', '.cpp', '.h', '.hpp', '.py', '.sh', '.mk', '.pro',
              '.pri', '.js', '.qml', '.cmake')
SOURCE_NAMES = ('Makefile', 'CMakeLists.txt', 'GNUmakefile')
SKIP_DIRS = ('.git', 'third_party', '__pycache__', 'node_modules')   # anywhere
TOP_OUTPUT = ('build', 'lib', 'bin', 'include', 'cfg', 'dbd', 'db', 'coverage',
              'coverage-mcdc', 'runs', 'dist', 'paras-thirdparty')  # build output at the top
THIRDPARTY_EXEMPT = ('zynqmp/vendor/', 'src/')                       # in paras-thirdparty
OWN_ID = 'LicenseRef-PARAS'
# SPDX identifier -> file in licenses/ with its text (a prefix when it ends in '-')
LICENSE_TEXTS = {
    'MIT': 'MIT-',
    'Apache-2.0': 'Apache-2.0.txt',
    'GPL-2.0': 'GPL-2.0.txt',
    'GPL-2.0-only': 'GPL-2.0.txt',
    'GPL-2.0-or-later': 'GPL-2.0.txt',
    'GPL-3.0': 'GPL-3.0.txt',
    'LGPL-3.0': 'LGPL-3.0.txt',
    'BSD-3-Clause': 'BSD-3-Clause-',
}
QT_GPL_ONLY = {'charts', 'datavisualization', 'virtualkeyboard', 'graphs',
               'quick3dphysics', 'httpserver', 'lottie', 'coap', 'mqtt',
               'opcua', 'quick3d', 'shadertools'}
SPDX_RE = re.compile(r'SPDX-License-Identifier:\s*([^\s*/]+(?:\s+(?:OR|AND|WITH)\s+[^\s*/]+)*)')
REPO_RE = re.compile(r'github\.com/([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+?)(?:\.git)?(?=[\s"\'/)#]|$)')


def tracked_files(root):
    """Files under version control, or all files when ROOT is a tarball."""
    if os.path.isdir(os.path.join(root, '.git')):
        out = subprocess.run(['git', '-C', root, 'ls-files'], capture_output=True,
                             text=True, check=True).stdout
        return [f for f in out.splitlines() if f and os.path.isfile(os.path.join(root, f))]
    files = []
    for d, dirs, names in os.walk(root):
        rel = os.path.relpath(d, root)
        dirs[:] = [x for x in dirs if x not in SKIP_DIRS and not x.startswith('build-')
                   and not (rel == '.' and (x in TOP_OUTPUT or x.startswith('PARAS-')))]
        for n in names:
            files.append(os.path.normpath(os.path.join(rel, n)).replace(os.sep, '/'))
    return files


def is_source(path):
    base = os.path.basename(path)
    return base in SOURCE_NAMES or base.endswith(SOURCE_EXT)


def comment_line(path, ident):
    if path.endswith(('.c', '.h')):
        return '/* SPDX-License-Identifier: %s */\n' % ident
    if path.endswith(('.cc', '.cpp', '.hpp', '.js', '.qml')):
        return '// SPDX-License-Identifier: %s\n' % ident
    return '# SPDX-License-Identifier: %s\n' % ident


def add_header(full, rel):
    with open(full, 'rb') as f:
        data = f.read()
    nl = b'\r\n' if b'\r\n' in data else b'\n'
    lines = data.split(nl)
    at = 0
    if lines and lines[0].startswith(b'#!'):
        at = 1
    if len(lines) > at and re.match(rb'#.*coding[:=]', lines[at]):
        at += 1
    lines.insert(at, comment_line(rel, OWN_ID).rstrip('\n').encode())
    with open(full, 'wb') as f:
        f.write(nl.join(lines))


def has_text(ident, lic_files):
    text = LICENSE_TEXTS.get(ident)
    if text is None:
        return None
    return any(f == text or (text.endswith('-') and f.startswith(text)) for f in lic_files)


def main(argv):
    fix = '--fix' in argv
    mode = 'top' if '--top' in argv else 'thirdparty' if '--thirdparty' in argv else 'core'
    args = [a for a in argv if not a.startswith('--')]
    root = os.path.abspath(args[0] if args else os.path.join(os.path.dirname(__file__), '..'))
    problems = []
    fixed = 0

    required = {'core': ('LICENSE', 'COPYRIGHT'), 'top': ('LICENSE',),
                'thirdparty': ('THIRD_PARTY_NOTICES.md', 'licenses')}[mode]
    for f in required:
        if not os.path.exists(os.path.join(root, f)):
            problems.append('%s: missing' % f)
    notices_path = os.path.join(root, 'THIRD_PARTY_NOTICES.md')
    notices = open(notices_path, encoding='utf-8').read() if os.path.isfile(notices_path) else ''
    lic_dir = os.path.join(root, 'licenses')
    lic_files = sorted(os.listdir(lic_dir)) if os.path.isdir(lic_dir) else []
    if mode != 'core':
        for ref in sorted(set(re.findall(r'licenses/([A-Za-z0-9_.+-]+\.txt)', notices))):
            if ref not in lic_files:
                problems.append('THIRD_PARTY_NOTICES.md: names licenses/%s, which does not exist' % ref)

    def exempt(rel):
        return mode == 'thirdparty' and rel.startswith(THIRDPARTY_EXEMPT)

    files = [f.replace(os.sep, '/') for f in tracked_files(root)]
    sources = [f for f in files if is_source(f) and not exempt(f)]

    # SPDX lines
    ids = set()
    for rel in sources:
        full = os.path.join(root, rel)
        try:
            head = ''.join(open(full, encoding='utf-8', errors='replace').readlines()[:15])
        except OSError:
            continue
        m = SPDX_RE.search(head)
        if mode == 'core' and rel.startswith('templates/'):
            if not m or m.group(1) != '_LICENSE_':
                problems.append('%s: template without "SPDX-License-Identifier: _LICENSE_"' % rel)
            continue
        if not m:
            if fix:
                add_header(full, rel)
                fixed += 1
            else:
                problems.append('%s: no SPDX-License-Identifier line (tools/check_licenses.py --fix adds %s)'
                                % (rel, OWN_ID))
            continue
        expr = re.sub(r'\s+WITH\s+\S+', '', m.group(1))   # exceptions (Linux-syscall-note ...)
        for ident in re.split(r'\s+(?:OR|AND)\s+', expr):
            ids.add((ident, rel))

    for ident, rel in sorted(ids):
        if ident == OWN_ID:
            continue
        if mode == 'core':
            problems.append('%s: licence %s - the PARAS tree holds only %s files; move it to '
                            'paras-thirdparty or an application TOP (docs/THIRD_PARTY.md)' % (rel, ident, OWN_ID))
            continue
        if mode == 'top' and not lic_files:
            continue
        ok = has_text(ident, lic_files)
        if ok is None:
            problems.append('%s: SPDX identifier %s has no entry in tools/check_licenses.py' % (rel, ident))
        elif not ok:
            problems.append('%s: licence text for %s missing in licenses/ (%s)' % (rel, ident, LICENSE_TEXTS[ident]))

    # downloads
    for rel in files:
        base = os.path.basename(rel)
        if exempt(rel) or not (base.endswith(('.sh', '.mk', '.cmake')) or base in SOURCE_NAMES):
            continue
        try:
            text = open(os.path.join(root, rel), encoding='utf-8', errors='replace').read()
        except OSError:
            continue
        for org, repo in REPO_RE.findall(text):
            if org.startswith('xpack-dev-tools'):
                continue  # toolchain / QEMU download hints: tools, not code in PARAS
            if mode == 'core':
                problems.append('%s: downloads github.com/%s/%s - downloads belong in paras-thirdparty (make fetch)'
                                % (rel, org, repo))
            elif not notices:
                if mode == 'top':
                    problems.append('%s: downloads github.com/%s/%s: add THIRD_PARTY_NOTICES.md naming it'
                                    % (rel, org, repo))
            elif repo.lower() not in notices.lower():
                problems.append('%s: downloads github.com/%s/%s, not named in THIRD_PARTY_NOTICES.md' % (rel, org, repo))

    # Qt modules
    for rel in files:
        if not rel.endswith(('.pro', '.pri')):
            continue
        text = open(os.path.join(root, rel), encoding='utf-8', errors='replace').read()
        for line in re.findall(r'^\s*QT\s*\+?=\s*(.*)$', text, re.M):
            for mod in line.split():
                if mod.lower() in QT_GPL_ONLY:
                    problems.append('%s: Qt module "%s" is GPL-only for open-source Qt' % (rel, mod))

    if fixed:
        print('check_licenses: added %s to %d files' % (OWN_ID, fixed))
    for p in problems:
        print('check_licenses: ' + p)
    if problems:
        print('check_licenses: FAIL (%d problems)' % len(problems))
        return 1
    others = sorted(set(i for i, _ in ids) - {OWN_ID})
    print('check_licenses: PASS (%s: %d source files, %s%s)' % (
        mode, len(sources), 'all %s' % OWN_ID if not others else 'licences ' + ', '.join([OWN_ID] + others),
        '; licence texts: %s' % ', '.join(lic_files) if lic_files else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
