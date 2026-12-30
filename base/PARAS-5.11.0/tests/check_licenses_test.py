#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Tests of tools/check_licenses.py (make test-licenses): the PARAS tree
(only LicenseRef-PARAS, no downloads), --top, --thirdparty, --fix, and the
real PARAS tree passing."""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'tools', 'check_licenses.py')
checks = 0
failures = 0


def run(root, *args):
    r = subprocess.run([sys.executable, TOOL] + list(args) + [root], capture_output=True, text=True)
    return r.returncode, r.stdout


def expect(name, cond, out=''):
    global checks, failures
    checks += 1
    if not cond:
        failures += 1
        print('FAIL %s\n%s' % (name, out))


def write(d, rel, text, newline=None):
    p = os.path.join(d, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'w', newline=newline) as fh:
        fh.write(text)


def tree(files):
    d = tempfile.mkdtemp(prefix='paras-lic-')
    for rel, text in files.items():
        write(d, rel, text, newline='')
    return d


# ---- the PARAS tree ----------------------------------------------------------------
d = tree({
    'LICENSE': 'PARAS licence\n',
    'COPYRIGHT': 'Copyright\n',
    'Core/a.cpp': '// SPDX-License-Identifier: LicenseRef-PARAS\nint a;\n',
    'Core/b.h': '/* SPDX-License-Identifier: LicenseRef-PARAS */\n',
    'tools/x.py': '#!/usr/bin/env python3\n# SPDX-License-Identifier: LicenseRef-PARAS\n',
    'templates/app/Makefile': '# SPDX-License-Identifier: _LICENSE_\n',
    'build/LINUX/gen.c': 'int generated;\n',
})
rc, out = run(d)
expect('PARAS tree: complete tree passes (build output not checked)', rc == 0 and 'PASS' in out, out)

write(d, 'tools/y.py', '#!/usr/bin/env python3\nprint(1)\n')
rc, out = run(d)
expect('missing SPDX line found', rc == 1 and 'tools/y.py: no SPDX-License-Identifier' in out, out)
rc, out = run(d, '--fix')
expect('--fix fixes it', rc == 0 and 'added LicenseRef-PARAS to 1 files' in out, out)
text = open(os.path.join(d, 'tools/y.py')).read()
expect('--fix keeps the shebang first',
       text.startswith('#!/usr/bin/env python3\n# SPDX-License-Identifier: LicenseRef-PARAS\nprint(1)'), text)

write(d, 'Core/c.c', 'int c;\r\nint d;\r\n', newline='')
run(d, '--fix')
raw = open(os.path.join(d, 'Core/c.c'), 'rb').read()
expect('--fix keeps CRLF and uses /* */ in C',
       raw == b'/* SPDX-License-Identifier: LicenseRef-PARAS */\r\nint c;\r\nint d;\r\n', repr(raw))

for ident in ('MIT', 'GPL-2.0 WITH Linux-syscall-note', 'Apache-2.0'):
    write(d, 'Core/other.c', '/* SPDX-License-Identifier: %s */\n' % ident)
    rc, out = run(d)
    expect('PARAS tree refuses %s' % ident,
           rc == 1 and 'the PARAS tree holds only LicenseRef-PARAS files' in out, out)
os.remove(os.path.join(d, 'Core/other.c'))

write(d, 'scripts/fetch.sh', '# SPDX-License-Identifier: LicenseRef-PARAS\ngit clone https://github.com/someone/lib.git\n')
rc, out = run(d)
expect('PARAS tree refuses downloads', rc == 1 and 'downloads belong in paras-thirdparty' in out, out)
os.remove(os.path.join(d, 'scripts/fetch.sh'))

write(d, 'templates/app/x.cpp', '// SPDX-License-Identifier: LicenseRef-PARAS\n')
rc, out = run(d)
expect('template without _LICENSE_ found', rc == 1 and 'templates/app/x.cpp: template without' in out, out)
os.remove(os.path.join(d, 'templates/app/x.cpp'))

write(d, 'tools/qtgui/a.pro', '# SPDX-License-Identifier: LicenseRef-PARAS\nQT += core gui charts\n')
rc, out = run(d)
expect('GPL-only Qt module found', rc == 1 and 'Qt module "charts" is GPL-only' in out, out)
os.remove(os.path.join(d, 'tools/qtgui/a.pro'))

os.remove(os.path.join(d, 'COPYRIGHT'))
rc, out = run(d)
expect('missing COPYRIGHT found', rc == 1 and 'COPYRIGHT: missing' in out, out)
shutil.rmtree(d)

# ---- --top: an application TOP -----------------------------------------------------
t = tree({'LICENSE': 'PARAS licence\n', 'xApp/src/main.cpp': 'int main() {}\n',
          'bin/LINUX/x.cpp': 'build output, not checked\n'})
rc, out = run(t, '--top')
expect('--top: missing SPDX found', rc == 1 and 'xApp/src/main.cpp: no SPDX' in out and 'bin/' not in out, out)
rc, out = run(t, '--top', '--fix')
expect('--top --fix passes without notices', rc == 0, out)
write(t, 'xApp/kernel/m.c', '/* SPDX-License-Identifier: GPL-2.0 */\n')
rc, out = run(t, '--top')
expect('--top: other licence accepted without licenses/', rc == 0, out)
write(t, 'licenses/Apache-2.0.txt', 'Apache\n')
rc, out = run(t, '--top')
expect('--top with licenses/: GPL-2.0 text required', rc == 1 and 'licence text for GPL-2.0 missing' in out, out)
write(t, 'licenses/GPL-2.0.txt', 'GPL\n')
rc, out = run(t, '--top')
expect('--top with licenses/GPL-2.0.txt passes', rc == 0, out)
os.remove(os.path.join(t, 'LICENSE'))
rc, out = run(t, '--top')
expect('--top: missing LICENSE found', rc == 1 and 'LICENSE: missing' in out, out)
shutil.rmtree(t)

# ---- --thirdparty: paras-thirdparty ------------------------------------------------
p = tree({
    'THIRD_PARTY_NOTICES.md': 'FreeRTOS-Plus-TCP, licenses/MIT-FreeRTOS.txt\n',
    'licenses/MIT-FreeRTOS.txt': 'MIT\n',
    'Makefile': '# SPDX-License-Identifier: LicenseRef-PARAS\n',
    'scripts/fetch.sh': '# SPDX-License-Identifier: LicenseRef-PARAS\n'
                        'git clone https://github.com/FreeRTOS/FreeRTOS-Plus-TCP.git\n',
    'zynqmp/port/h.c': '/* SPDX-License-Identifier: MIT */\n',
    'zynqmp/vendor/b/fsbl.c': 'int vendor_code;\n',
    'src/embeddedsw/x.c': 'int downloaded;\n',
})
rc, out = run(p, '--thirdparty')
expect('--thirdparty: complete package passes (vendor and src/ not checked)', rc == 0, out)
write(p, 'zynqmp/port/k.c', '/* SPDX-License-Identifier: Apache-2.0 */\n')
rc, out = run(p, '--thirdparty')
expect('--thirdparty: licence text required', rc == 1 and 'licence text for Apache-2.0 missing' in out, out)
os.remove(os.path.join(p, 'zynqmp/port/k.c'))
write(p, 'scripts/more.sh', '# SPDX-License-Identifier: LicenseRef-PARAS\ngit clone https://github.com/someone/newlib-x\n')
rc, out = run(p, '--thirdparty')
expect('--thirdparty: unlisted download found', rc == 1 and 'github.com/someone/newlib-x, not named' in out, out)
os.remove(os.path.join(p, 'scripts/more.sh'))
write(p, 'THIRD_PARTY_NOTICES.md', 'FreeRTOS-Plus-TCP, licenses/MIT-FreeRTOS.txt, licenses/Nope.txt\n')
rc, out = run(p, '--thirdparty')
expect('--thirdparty: missing licence file found', rc == 1 and 'licenses/Nope.txt, which does not exist' in out, out)
shutil.rmtree(os.path.join(p, 'licenses'))
rc, out = run(p, '--thirdparty')
expect('--thirdparty: licenses/ required', rc == 1 and 'licenses: missing' in out, out)
shutil.rmtree(p)

# ---- the real tree -----------------------------------------------------------------
rc, out = run(os.path.join(HERE, '..'))
expect('PARAS tree passes: only LicenseRef-PARAS', rc == 0 and 'all LicenseRef-PARAS' in out, out)

print('CheckLicensesTest: %s (%d checks: PARAS tree only LicenseRef-PARAS and no downloads, --fix, '
      'templates, Qt modules, --top, --thirdparty, the PARAS tree)' % ('PASS' if failures == 0 else 'FAIL', checks))
sys.exit(1 if failures else 0)
