#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
makeApp.py: start a TOP of PARAS applications, or add an application to one
(as EPICS makeBaseApp.pl). docs/APPS.md.

    makeApp.py -t ioc NAME [TOP]     NAMEApp/ (IOC program, src, Db) and iocBoot/iocNAME/st.cmd
    makeApp.py -t app NAME [TOP]     NAMEApp/ with its own support library and the IOC that uses it:
                                     src/ device support (DTYP "NAME"), a simulated device class,
                                     the module registration and NAMESupport.dbd; Db/NAME.db;
                                     make installs lib/<OS>/libNAMESupport.a, dbd/, db/, bin/<OS>/NAME;
                                     and iocBoot/iocNAME/st.cmd
    makeApp.py -t driver NAME [TOP]  NAMEApp/ with a hardware driver (paras::Driver, DTYP "Driver"):
                                     src/ the driver (registers, interrupt, acquisition task) and
                                     its HAL sim model; test/ its test (make test); Db/NAME.db;
                                     iocBoot/iocNAME/ st.cmd, board.hal (the board), nohw.hal
                                     (a PC: the sim model), env (the image uses board.hal)
    makeApp.py -t top [TOP]          only the TOP skeleton (Makefile, configure/, VERSION)
    makeApp.py --update-rules [TOP]  an existing TOP: configure/CONFIG, RULES_APP, RULES_TOP
                                     of this PARAS version (RELEASE, CONFIG_SITE, Apps kept)

configure/RELEASE names PARAS base and paras-thirdparty; `make` in the TOP
builds PARAS base for the target (TARGET=LINUX, or a board such as
FREERTOS_ZYNQMP_BZ10V2), then the Apps, and for a board the IOC image and
BOOT.BIN.

TOP defaults to the current folder; a new TOP gets configure/RELEASE pointing
at this PARAS core (or at -c CORE). Existing files are never overwritten.
"""
import argparse
import shutil
import os
import re
import sys

CORE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATES = os.path.join(CORE, 'templates')
# Names a driver cannot have: its code is in namespace NAME.
RESERVED_NAMES = {'paras', 'pva', 'hal', 'sim', 'std', 'reg', 'osal', 'main', 'Driver'}


def copy_tree(src, dst, subst, created):
    for root, _dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        for f in files:
            s = os.path.join(root, f)
            out_rel = os.path.normpath(os.path.join(rel, f))
            for k, v in subst.items():
                out_rel = out_rel.replace(k, v)
            if out_rel == 'gitignore':
                out_rel = '.gitignore'
            d = os.path.join(dst, out_rel)
            if os.path.exists(d):
                continue
            os.makedirs(os.path.dirname(d), exist_ok=True)
            with open(s) as fi:
                text = fi.read()
            for k, v in subst.items():
                text = text.replace(k, v)
            with open(d, 'w') as fo:
                fo.write(text)
            if text.startswith('#!'):
                os.chmod(d, 0o755)
            created.append(out_rel)


RULE_FILES = ('CONFIG', 'RULES_APP', 'RULES_TOP')


def update_rules(top):
    """Bring an existing TOP's build rules to this PARAS version."""
    conf = os.path.join(top, 'configure')
    if not os.path.isfile(os.path.join(conf, 'RELEASE')):
        print('%s: not a PARAS TOP (no configure/RELEASE)' % top)
        return 1
    changed = 0
    for f in RULE_FILES:
        dst = os.path.join(conf, f)
        lic = 'LicenseRef-PARAS'
        if os.path.isfile(dst):
            m = re.search(r'SPDX-License-Identifier:\s*(\S+)', open(dst).read())
            if m:
                lic = m.group(1)
        text = open(os.path.join(TEMPLATES, 'top', 'configure', f)).read().replace('_LICENSE_', lic)
        old = open(dst).read() if os.path.isfile(dst) else None
        if old == text:
            print('  up to date', 'configure/' + f)
            continue
        if old is not None:
            shutil.copyfile(dst, dst + '.old')
        with open(dst, 'w') as fo:
            fo.write(text)
        changed += 1
        print('  updated   ', 'configure/' + f + (' (old: %s.old)' % f if old is not None else ''))
    print('TOP %s: build rules of PARAS %s%s' % (top, open(os.path.join(CORE, 'VERSION')).read().strip(),
          '' if changed else ' (nothing changed)'))
    return 0


def build_commands(top, name, kind):
    """BUILD-COMMANDS.txt of a new TOP: how to build, run, test and update it."""
    ver = open(os.path.join(CORE, 'VERSION')).read().strip()
    t = os.path.basename(top)
    out = ['%s: build commands' % t,
           '(written by makeApp.py of PARAS %s; keep it up to date when the TOP changes)' % ver,
           '',
           'PARAS and paras-thirdparty: the nearest RELEASE.site above this TOP (a',
           'site set up with setup.sh), else configure/RELEASE. Site-only overrides:',
           'configure/RELEASE.local (not in version control).',
           '',
           'Host (Linux)',
           '  cd %s' % t,
           '  make                                   # = make OS=LINUX; PARAS base first if needed']
    if name:
        out += ['  cd iocBoot/ioc%s && ../../bin/LINUX/%s st.cmd' % (name, name)]
    out += ['  make test                              # App tests (host)',
            '',
            'Boards (FreeRTOS on ZynqMP; needs PARAS_THIRDPARTY)',
            '  make OS=FREERTOS BOARD=BZ10V2          # BZ10V2' + (': bin/FREERTOS_ZYNQMP_BZ10V2/%s.boot/BOOT.BIN -> SD card' % name if name else ''),
            '  make OS=FREERTOS BOARD=ZCU216          # ZCU216',
            '  make OS=FREERTOS BOARD=QEMU' + (' && make run-qemu OS=FREERTOS BOARD=QEMU IOC=%s' % name if name else ''),
            '  (TARGETS in configure/CONFIG_SITE: what plain make builds, e.g. LINUX FREERTOS_ZYNQMP_BZ10V2)',
            '',
            'Another Linux host',
            '  make dist                              # dist/<TOP>-<version>-LINUX, static',
            '',
            'After updating PARAS',
            '  python3 $(PARAS)/tools/makeApp.py --update-rules .    # with the new PARAS path',
            '  make clean && make',
            '']
    if kind == 'driver':
        out += ['Driver', '  edit %sApp/src/%sDriver.h, %sDriver.cpp and iocBoot/ioc%s/board.hal; make test runs %sDriverTest'
                % (name, name, name, name, name), '']
    return '\n'.join(out)


def main(argv):
    p = argparse.ArgumentParser(description='Create a PARAS TOP or application (docs/APPS.md).')
    p.add_argument('-t', '--type', choices=('ioc', 'app', 'driver', 'top'), default='ioc')
    p.add_argument('-c', '--core', default=CORE, help='PARAS core for configure/RELEASE (default: this one)')
    p.add_argument('--thirdparty', default=None,
                   help='paras-thirdparty for configure/RELEASE (default: paras-thirdparty or the newest '
                        'paras-thirdparty-<version> next to the core, if there is one; board targets need it)')
    p.add_argument('-l', '--license', default='LicenseRef-PARAS',
                   help='SPDX licence of the new files (default LicenseRef-PARAS: the PARAS licence, '
                        'whose LICENSE and COPYRIGHT are copied into a new TOP)')
    p.add_argument('--update-rules', action='store_true',
                   help='existing TOP: replace configure/CONFIG, RULES_APP and RULES_TOP with this PARAS '
                        'version\'s (RELEASE, CONFIG_SITE and the Apps are kept; old files saved as *.old)')
    p.add_argument('name', nargs='?')
    p.add_argument('top', nargs='?', default='.')
    a = p.parse_args(argv)
    if a.update_rules:
        return update_rules(os.path.abspath(a.name or a.top))
    if a.type == 'top' and a.name and a.top == '.':
        a.top, a.name = a.name, None
    if a.type in ('ioc', 'app', 'driver') and not a.name:
        p.error('%s needs a NAME' % ('a driver' if a.type == 'driver' else 'an IOC'))
    if a.name and not re.match(r'^[A-Za-z][A-Za-z0-9_]*$', a.name):
        p.error('NAME: letters, digits and _ (a C identifier), e.g. gateway, llrf')
    if a.type == 'driver' and a.name in RESERVED_NAMES:
        p.error('NAME %s: taken by PARAS or C++ (the driver lives in namespace NAME); pick another' % a.name)
    top = os.path.abspath(a.top)
    created = []
    if not re.match(r'^[A-Za-z0-9.+-]+$', a.license):
        p.error('--license: an SPDX identifier, e.g. LicenseRef-PARAS, MIT, Apache-2.0')
    thirdparty = a.thirdparty
    if thirdparty is None:
        parent = os.path.dirname(os.path.abspath(a.core))
        found = sorted(d for d in os.listdir(parent)
                       if d == 'paras-thirdparty' or d.startswith('paras-thirdparty-'))
        if 'paras-thirdparty' in found:
            thirdparty = os.path.join(parent, 'paras-thirdparty')
        elif found:
            thirdparty = os.path.join(parent, found[-1])
        else:
            thirdparty = ''
    copy_tree(os.path.join(TEMPLATES, 'top'), top,
              {'@PARAS_CORE_PATH@': os.path.abspath(a.core),
               '@PARAS_THIRDPARTY_PATH@': os.path.abspath(thirdparty) if thirdparty else '',
               '_LICENSE_': a.license}, created)
    if a.license == 'LicenseRef-PARAS':
        for f in ('LICENSE', 'COPYRIGHT'):
            src, dst = os.path.join(a.core, f), os.path.join(top, f)
            if os.path.isfile(src) and not os.path.exists(dst):
                shutil.copyfile(src, dst)
                created.append(f)
    if a.type in ('ioc', 'app', 'driver'):
        copy_tree(os.path.join(TEMPLATES, a.type), top, {'_APPNAME_': a.name, '_LICENSE_': a.license}, created)
    cmds = os.path.join(top, 'BUILD-COMMANDS.txt')
    if not os.path.exists(cmds):
        with open(cmds, 'w') as f:
            f.write(build_commands(top, a.name if a.type in ('ioc', 'app', 'driver') else None, a.type))
        created.append('BUILD-COMMANDS.txt')
    for c in created:
        print('  created', c)
    if not created:
        print('  nothing to do (all files exist)')
    site = next((os.path.join(d, 'RELEASE.site') for d in
                 [os.path.dirname(top), os.path.dirname(os.path.dirname(top)),
                  os.path.dirname(os.path.dirname(os.path.dirname(top)))]
                 if os.path.isfile(os.path.join(d, 'RELEASE.site'))), None)
    print('TOP %s -> PARAS core %s' % (top, 'from ' + site if site else
                                       open(os.path.join(top, 'configure', 'RELEASE')).read()
                                       .split('PARAS = ')[1].split('\n')[0]))
    if a.type == 'driver':
        print('driver %s: adapt %sApp/src/%sDriver.h (register map) and %sDriver.cpp; '
              'board.hal: your address and interrupt; make test runs %sDriverTest'
              % (a.name, a.name, a.name, a.name, a.name))
    if a.type in ('ioc', 'app', 'driver'):
        print('build: make -C %s ; run: cd %s/iocBoot/ioc%s && ../../bin/LINUX/%s st.cmd'
              % (top, top, a.name, a.name))
        print('board: make -C %s OS=FREERTOS BOARD=BZ10V2 (or BOARD=ZCU216, BOARD=QEMU; '
              'needs PARAS_THIRDPARTY in configure/RELEASE)' % top)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
