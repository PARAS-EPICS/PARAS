#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
makeApp.py end to end (make test-makeapp): every application type is
generated into a new TOP, built for LINUX against this PARAS tree, and run.

  -t ioc      builds; the IOC serves its records over PVA
  -t app      builds; its device support answers
  -t driver   builds; its driver test passes (make test); the IOC on the sim
              model acquires over PVA: RUN, GAIN, COUNT, IRQS, WAVE, STATUS
  modules     a library TOP named in another TOP's configure/RELEASE (5.6.0):
              found by name in <prod>_LIBS, its include/ (INC) and db/dbd
              (envPaths), clear errors when unbuilt or misspelt, the IOC runs,
              make dist packs the module; makeApp --update-rules
  checks      bad and reserved names are refused, existing files are kept

Needs the LINUX libraries of this tree (make OS=LINUX libs client-tools).
"""
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

CORE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAKEAPP = os.path.join(CORE, 'tools', 'makeApp.py')
TOOLS = os.path.join(CORE, 'bin', 'LINUX')

failures = []
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        failures.append(what)
        print('FAIL', what)


def run(cmd, cwd=None, env=None, timeout=600):
    # A TOP's own make, not a sub-make of the one running this test: from
    # `make OS=LINUX test`, MAKEFLAGS and the exported OS=LINUX would reach it.
    outer = ('MAKEFLAGS', 'MFLAGS', 'MAKELEVEL', 'MAKEOVERRIDES', 'OS', 'TARGET')
    base = {k: v for k, v in os.environ.items() if k not in outer}
    if env is not None:                       # the caller's additions on the clean environment
        base.update({k: v for k, v in env.items() if k not in outer and os.environ.get(k) != v})
    env = base
    p = subprocess.run(cmd, cwd=cwd, env=env, timeout=timeout, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, universal_newlines=True)
    return p.returncode, p.stdout


def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
    s.close()
    return port


def make_top(work, kind, name):
    top = os.path.join(work, kind + 'top')
    rc, out = run([sys.executable, MAKEAPP, '-t', kind, name, top])
    check(rc == 0, '%s: makeApp.py exit %d\n%s' % (kind, rc, out))
    with open(os.path.join(top, 'configure', 'CONFIG_SITE'), 'a') as f:
        f.write('\nPARAS_BASE_BUILD = NO\n')          # link this tree's libraries, never rebuild them
    return top, out


def build(top, kind):
    rc, out = run(['make', '-j2'], cwd=top)
    check(rc == 0, '%s: make exit %d\n%s' % (kind, rc, out[-3000:]))
    warnings = [l for l in out.splitlines() if re.search(r'\.(cpp|h|c):\d+(:\d+)?: warning:', l)]
    check(not warnings, '%s: no compiler warnings\n%s' % (kind, '\n'.join(warnings)))
    return rc == 0


class Ioc(object):
    """The TOP's IOC on private ports, with the PARAS client tools."""

    def __init__(self, top, name, extra_env=None):
        self.env = dict(os.environ)
        self.pva, self.bcast, self.ca = free_port(), free_port(), free_port()
        self.env.update({'EPICS_PVA_SERVER_PORT': str(self.pva), 'EPICS_PVA_BROADCAST_PORT': str(self.bcast),
                         'EPICS_CA_SERVER_PORT': str(self.ca), 'EPICS_CA_REPEATER_PORT': str(free_port()),
                         'EPICS_PVA_ADDR_LIST': '127.0.0.1', 'EPICS_PVA_AUTO_ADDR_LIST': 'NO',
                         'EPICS_PVAS_TLS_KEYCHAIN': '', 'EPICS_PVA_TLS_KEYCHAIN': ''})
        self.env.update(extra_env or {})
        boot = os.path.join(top, 'iocBoot', 'ioc' + name)
        self.log = open(os.path.join(top, 'ioc.log'), 'w')
        self.proc = subprocess.Popen([os.path.join(top, 'bin', 'LINUX', name), 'st.cmd'], cwd=boot, env=self.env,
                                     stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT)

    def get(self, pv, timeout=10):
        end = time.time() + timeout
        out = ''
        while time.time() < end:
            rc, out = run([os.path.join(TOOLS, 'paras-pvget'), pv], env=self.env, timeout=15)
            if rc == 0 and pv in out:
                return out.strip().split(None, 3)[-1] if len(out.split()) >= 4 else ''
            time.sleep(0.3)
        return None

    def put(self, pv, value):
        rc, out = run([os.path.join(TOOLS, 'paras-pvput'), pv, str(value)], env=self.env, timeout=15)
        return rc == 0

    def stop(self):
        try:
            self.proc.stdin.write(b'exit\n')
            self.proc.stdin.flush()
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()
            self.proc.wait()
        self.log.close()


def test_ioc(work):
    top, _ = make_top(work, 'ioc', 'plain')
    if not build(top, 'ioc'):
        return
    check(os.path.isfile(os.path.join(top, 'bin', 'LINUX', 'plain')), 'ioc: bin/LINUX/plain')


def test_app(work):
    top, _ = make_top(work, 'app', 'psu')
    if not build(top, 'app'):
        return
    check(os.path.isfile(os.path.join(top, 'lib', 'LINUX', 'libpsuSupport.a')), 'app: libpsuSupport.a')
    ioc = Ioc(top, 'psu')
    try:
        check(ioc.put('psu:CURR:SP', 12.5), 'app: put CURR:SP')
        v = ioc.get('psu:CURR')
        check(v is not None, 'app: get CURR')
    finally:
        ioc.stop()


def test_site(work):
    """A TOP below a RELEASE.site (5.9.0) takes PARAS from it, even when makeApp
    or the environment name another PARAS; its variables are no support modules."""
    site = os.path.join(work, 'site')
    os.makedirs(os.path.join(site, 'iocs'))
    with open(os.path.join(site, 'RELEASE.site'), 'w') as f:
        f.write('PARAS = %s\nPSEQ = %s\n' % (CORE, CORE))       # PSEQ names a folder with configure/? no: CORE has none
    top = os.path.join(site, 'iocs', 'rfq')
    rc, out = run([sys.executable, MAKEAPP, '-c', os.path.join(work, 'no-such-paras'), '-t', 'ioc', 'rfq', top])
    check(rc == 0 and 'from ' + os.path.join(site, 'RELEASE.site') in out, 'site: makeApp names the RELEASE.site\n' + out)
    check(os.path.isfile(os.path.join(top, 'BUILD-COMMANDS.txt')), 'site: BUILD-COMMANDS.txt written')
    with open(os.path.join(top, 'configure', 'CONFIG_SITE'), 'a') as f:
        f.write('\nPARAS_BASE_BUILD = NO\n')
    pm = os.path.join(work, 'print-paras.mk')
    with open(pm, 'w') as f:
        f.write('paras-print:\n\t@echo "PARAS=$(PARAS) MODULES=$(PARAS_MODULES)"\n')
    env = dict(os.environ, PARAS='/env/paras')
    rc, out = run(['make', '-s', '--no-print-directory', '-f', 'Makefile', '-f', pm, 'paras-print'], cwd=top, env=env)
    check(('PARAS=%s ' % CORE) in out and 'MODULES=' in out and out.strip().endswith('MODULES='),
          'site: PARAS from RELEASE.site over makeApp\'s and the environment\'s, no modules (got: %s)' % out.strip())
    build(top, 'site ioc')
    check(os.path.isfile(os.path.join(top, 'bin', 'LINUX', 'rfq')), 'site: bin/LINUX/rfq')


def test_gitignore(work):
    """The TOP's .gitignore (5.9.1) hides build output at the TOP root only:
    a test's db/ folder lower down stays in version control."""
    if not shutil.which('git'):
        return
    work = os.path.join(work, 'gitignore')
    os.makedirs(work)
    top, _ = make_top(work, 'ioc', 'gi')
    for rel in ('gi' + 'App/test/db/sim.db', 'db/gi.db', 'bin/LINUX/gi', 'include/gi.h', 'configure/RELEASE.local'):
        os.makedirs(os.path.dirname(os.path.join(top, rel)), exist_ok=True)
        open(os.path.join(top, rel), 'w').close()
    run(['git', 'init', '-q'], cwd=top)
    rc, out = run(['git', 'status', '--porcelain', '--untracked-files=all'], cwd=top)
    check('giApp/test/db/sim.db' in out, 'gitignore: a test db/ below the root is kept\n' + out)
    for hidden in ('db/gi.db', 'bin/LINUX/gi', 'include/gi.h', 'configure/RELEASE.local'):
        check(' ' + hidden not in out, 'gitignore: %s is ignored' % hidden)


def test_own_paras_lib(work):
    """A TOP's own library whose name starts with paras- (as paras-sequencer's
    paras-seq) links from the TOP's lib/, not from PARAS (5.8.0)."""
    work = os.path.join(work, 'ownlib')
    os.makedirs(work)
    top, _ = make_top(work, 'app', 'psu')
    mk = os.path.join(top, 'psuApp', 'Makefile')
    with open(mk) as f:
        text = f.read()
    text = text.replace('LIBRARY = psuSupport', 'LIBRARY = paras-psu').replace('psuSupport_SRCS', 'paras-psu_SRCS')
    text = text.replace('psu_LIBS = psuSupport ', 'psu_LIBS = paras-psu ')
    with open(mk, 'w') as f:
        f.write(text)
    if not build(top, 'own paras-psu library'):
        return
    check(os.path.isfile(os.path.join(top, 'lib', 'LINUX', 'libparas-psu.a')), 'own library libparas-psu.a built')
    check(os.path.isfile(os.path.join(top, 'bin', 'LINUX', 'psu')), 'psu linked with the TOP\'s libparas-psu.a')


def test_driver(work):
    top, out = make_top(work, 'driver', 'adc')
    for f in ('adcApp/src/adcDriver.h', 'adcApp/src/adcDriver.cpp', 'adcApp/src/adcSim.cpp',
              'adcApp/src/adcMain.cpp', 'adcApp/test/adcDriverTest.cpp', 'adcApp/Db/adc.db',
              'iocBoot/iocadc/st.cmd', 'iocBoot/iocadc/board.hal', 'iocBoot/iocadc/nohw.hal',
              'iocBoot/iocadc/env'):
        check(os.path.isfile(os.path.join(top, f)), 'driver: created ' + f)
    with open(os.path.join(top, 'adcApp', 'src', 'adcDriver.cpp')) as f:
        text = f.read()
    check('_APPNAME_' not in text and '_LICENSE_' not in text, 'driver: placeholders replaced')
    check(text.startswith('// SPDX-License-Identifier: LicenseRef-PARAS'), 'driver: licence line')
    if not build(top, 'driver'):
        return
    rc, out = run(['make', 'test'], cwd=top)
    check(rc == 0 and 'adcDriverTest: PASS' in out, 'driver: make test\n' + out[-2000:])

    rc, out = run([sys.executable, os.path.join(CORE, 'tools', 'check_licenses.py'), '--top', top])
    check(rc == 0, 'driver: check-licenses on the new TOP\n' + out[-1500:])

    ioc = Ioc(top, 'adc')
    try:
        check(ioc.get('adc:STATUS') == 'idle', 'driver IOC: STATUS idle')
        check(ioc.get('adc:MODE') == 'interrupt', 'driver IOC: MODE interrupt (nohw.hal has irq)')
        check(ioc.get('adc:ID') == '65536', 'driver IOC: ID from the sim model')
        check(ioc.put('adc:GAIN', 3), 'driver IOC: put GAIN 3')
        check(ioc.put('adc:RUN', 1), 'driver IOC: put RUN 1')
        time.sleep(1.5)
        count = ioc.get('adc:COUNT')
        check(count is not None and int(count) >= 5, 'driver IOC: COUNT grows (%s)' % count)
        irqs = ioc.get('adc:IRQS')
        check(irqs is not None and int(irqs) >= 5, 'driver IOC: IRQS grows (%s)' % irqs)
        wave = ioc.get('adc:WAVE') or ''
        nums = [float(x) for x in re.findall(r'-?\d+(?:\.\d+)?', wave)]
        check(len(nums) >= 2 and nums[0] == 256, 'driver IOC: WAVE 256 points')
        check(len(nums) > 2 and 2500 < max(nums[1:]) < 3500, 'driver IOC: WAVE amplitude follows GAIN 3')
        check(ioc.put('adc:RUN', 0), 'driver IOC: put RUN 0')
        time.sleep(0.3)
        check(ioc.get('adc:STATUS') == 'idle', 'driver IOC: STATUS idle after RUN 0')
    finally:
        ioc.stop()

    test_combined(top)

    # Existing files are kept: a second run creates nothing.
    rc, out = run([sys.executable, MAKEAPP, '-t', 'driver', 'adc', top])
    check(rc == 0 and 'nothing to do' in out, 'driver: second run keeps every file')


def test_combined(top):
    """One IOC with a built-in driver (AXI DMA, examples/hal) and the new adc
    driver of the adcApp beside it: <prod>_LIBS names a library of another App."""
    rc, out = run([sys.executable, MAKEAPP, '-t', 'ioc', 'site', top])
    check(rc == 0, 'combined: makeApp -t ioc site')
    # A second new driver whose App sorts after siteApp: the TOP builds every
    # App's libraries before any program (5.2.0).
    rc, out = run([sys.executable, MAKEAPP, '-t', 'driver', 'zdac', top])
    check(rc == 0, 'combined: makeApp -t driver zdac')
    example = os.path.join(CORE, 'examples', 'hal', 'bz10v2-axidma')
    app = os.path.join(top, 'siteApp')
    boot = os.path.join(top, 'iocBoot', 'iocsite')
    shutil.copy(os.path.join(example, 'db', 'axidma.db'), os.path.join(app, 'Db'))
    with open(os.path.join(boot, 'nohw.hal'), 'w') as f:
        for src in (os.path.join(example, 'board-sim.hal'), os.path.join(top, 'iocBoot', 'iocadc', 'nohw.hal')):
            with open(src) as g:
                f.write(g.read() + '\n')
        with open(os.path.join(top, 'iocBoot', 'ioczdac', 'nohw.hal')) as g:
            f.write(g.read().replace('0xA0010000', '0xA0020000').replace('irq           = 123',
                                                                         'irq           = 124') + '\n')
    with open(os.path.join(app, 'Makefile')) as f:
        mk = f.read()
    mk = mk.replace('DB = site.db', 'DB = site.db axidma.db')
    mk = mk.replace('site_SRCS = siteMain.cpp', 'site_SRCS = siteMain.cpp\nUSR_CPPFLAGS += -I$(TOP)/adcApp/src\n'
                    'USR_CPPFLAGS += -I$(TOP)/zdacApp/src\n'
                    'site_LIBS = adcSupport zdacSupport paras-server paras-client paras-core')
    with open(os.path.join(app, 'Makefile'), 'w') as f:
        f.write(mk)
    main = os.path.join(app, 'src', 'siteMain.cpp')
    with open(main) as f:
        src = f.read()
    src = src.replace('#include "ParasIoc.h"', '#include "ParasIoc.h"\n#include "adcDriver.h"\n#include "zdacDriver.h"')
    src = re.sub(r'return true;', 'return adc::registerDriver() && zdac::registerDriver();', src, count=1)
    with open(main, 'w') as f:
        f.write(src)
    with open(os.path.join(boot, 'st.cmd'), 'w') as f:
        f.write('< envPaths\nhalLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")\n'
                'dbLoadRecords("$(TOP)/db/axidma.db", "P=S:DMA:,DRV=dma0")\n'
                'dbLoadRecords("$(TOP)/db/adc.db", "P=S:ADC:,DRV=adc0,NELM=256")\n'
                'dbLoadRecords("$(TOP)/db/zdac.db", "P=S:DAC:,DRV=zdac0,NELM=256")\n'
                'dbLoadRecords("$(TOP)/db/site.db", "P=S:")\niocInit()\n')
    if not build(top, 'combined'):
        return
    ioc = Ioc(top, 'site')
    try:
        check(ioc.put('S:DMA:START', 1), 'combined: built-in driver START')
        check(ioc.put('S:ADC:RUN', 1), 'combined: new driver RUN')
        check(ioc.put('S:DAC:RUN', 1), 'combined: second new driver RUN')
        time.sleep(1.2)
        transfers = ioc.get('S:DMA:TRANSFERS')
        check(transfers is not None and int(transfers) >= 1, 'combined: AXI DMA transfer (%s)' % transfers)
        check(ioc.get('S:DMA:DATA_ERRORS') == '0', 'combined: AXI DMA no data errors')
        count = ioc.get('S:ADC:COUNT')
        check(count is not None and int(count) >= 5, 'combined: adc blocks (%s)' % count)
        count = ioc.get('S:DAC:COUNT')
        check(count is not None and int(count) >= 5, 'combined: zdac blocks (%s)' % count)
        check(ioc.get('S:HEARTBEAT') is not None, 'combined: own records')
    finally:
        ioc.stop()


def test_modules(work):
    """A support module: TOP 'amptop' builds libampSupport and installs a
    header (INC); TOP 'usertop' names it in configure/RELEASE and links it by
    name, as an EPICS TOP uses a support module."""
    lib_top = os.path.join(work, 'amptop')
    rc, out = run([sys.executable, MAKEAPP, '-t', 'app', 'amp', lib_top])
    check(rc == 0, 'modules: makeApp -t app amp')
    with open(os.path.join(lib_top, 'configure', 'CONFIG_SITE'), 'a') as f:
        f.write('\nPARAS_BASE_BUILD = NO\n')
    mk = os.path.join(lib_top, 'ampApp', 'Makefile')
    with open(mk) as f:
        text = f.read()
    with open(mk, 'w') as f:
        f.write(text.replace('DBD = ampSupport.dbd', 'INC = ampDevice.h\nDBD = ampSupport.dbd'))
    top = os.path.join(work, 'usertop')
    rc, out = run([sys.executable, MAKEAPP, '-t', 'ioc', 'user', top])
    check(rc == 0, 'modules: makeApp -t ioc user')
    with open(os.path.join(top, 'configure', 'CONFIG_SITE'), 'a') as f:
        f.write('\nPARAS_BASE_BUILD = NO\n')
    with open(os.path.join(top, 'configure', 'RELEASE.local'), 'w') as f:
        f.write('AMP = %s\n' % lib_top)
    app = os.path.join(top, 'userApp')
    with open(os.path.join(app, 'Makefile')) as f:
        text = f.read()
    with open(os.path.join(app, 'Makefile'), 'w') as f:
        f.write(text.replace('user_SRCS = userMain.cpp', 'user_SRCS = userMain.cpp\n'
                             'user_LIBS = ampSupport paras-server paras-client paras-core'))
    main = os.path.join(app, 'src', 'userMain.cpp')
    with open(main) as f:
        src = f.read()
    src = src.replace('#include "ParasIoc.h"', '#include "ParasIoc.h"\n#include "ParasModule.h"\n'
                      '#include "ampDevice.h"   // AMP/include (INC)\n\nPARAS_USE_MODULE(amp);')
    src = re.sub(r'return true;', 'return ioc.addModule(PARAS_MODULE_REF(amp));', src, count=1)
    src = src.replace('(void)ioc;\n', '')
    with open(main, 'w') as f:
        f.write(src)
    with open(os.path.join(top, 'iocBoot', 'iocuser', 'st.cmd'), 'w') as f:
        f.write('< envPaths\ndbLoadDatabase("$(AMP)/dbd/ampSupport.dbd")\n'
                'dbLoadRecords("$(AMP)/db/amp.db", "P=U:AMP:,DEV=amp1")\n'
                'dbLoadRecords("$(TOP)/db/user.db", "P=U:")\niocInit()\n')
    # The module is not built yet: the TOP says so before compiling anything.
    rc, out = run(['make'], cwd=top)
    check(rc != 0 and 'AMP = ' in out and 'is not built for LINUX' in out, 'modules: unbuilt module refused\n' + out[-800:])
    if not build(lib_top, 'modules (library TOP)'):
        return
    check(os.path.isfile(os.path.join(lib_top, 'include', 'ampDevice.h')), 'modules: INC installed to include/')
    # A misspelt library names the modules searched.
    with open(os.path.join(app, 'Makefile')) as f:
        text = f.read()
    with open(os.path.join(app, 'Makefile'), 'w') as f:
        f.write(text.replace('ampSupport paras', 'ampSuport paras'))
    rc, out = run(['make'], cwd=top)
    check(rc != 0 and 'libampSuport.a: not built by an App of this TOP' in out and '(searched: AMP)' in out,
          'modules: unknown library names the modules searched\n' + out[-800:])
    with open(os.path.join(app, 'Makefile'), 'w') as f:
        f.write(text)
    if not build(top, 'modules (user TOP)'):
        return
    with open(os.path.join(top, 'iocBoot', 'iocuser', 'envPaths')) as f:
        check('epicsEnvSet("AMP","%s")' % lib_top in f.read(), 'modules: envPaths sets AMP')
    ioc = Ioc(top, 'user')
    try:
        check(ioc.put('U:AMP:CURR:SP', 12.5), 'modules: put to the module\'s record')
        v, end = None, time.time() + 10           # CURR is read every second
        while time.time() < end:
            rc, out = run([os.path.join(TOOLS, 'paras-pvget'), 'U:AMP:CURR'], env=ioc.env, timeout=15)
            v = out.split()[-1] if rc == 0 and out.split() else None
            try:
                if v is not None and abs(float(v) - 12.5) < 0.5:
                    break
            except ValueError:
                pass
            time.sleep(0.5)
        ok = False
        try:
            ok = v is not None and abs(float(v) - 12.5) < 0.5
        except ValueError:
            pass
        check(ok, 'modules: the module\'s device answers (%s)' % v)
    finally:
        ioc.stop()
    rc, out = run(['make', 'dist'], cwd=top)
    check(rc == 0, 'modules: make dist\n' + out[-1500:])
    dist = os.path.join(top, 'dist', 'usertop-0.1.0-LINUX')
    for f in ('modules/AMP/db/amp.db', 'modules/AMP/dbd/ampSupport.dbd', 'notices/AMP/LICENSE', 'bin/LINUX/user'):
        check(os.path.isfile(os.path.join(dist, f)), 'modules: dist has ' + f)
    with open(os.path.join(dist, 'iocBoot', 'iocuser', 'envPaths')) as f:
        check('epicsEnvSet("AMP","../../modules/AMP")' in f.read(), 'modules: dist envPaths sets AMP in the archive')
    # --update-rules on a TOP with an old rule file keeps its licence line.
    rules = os.path.join(lib_top, 'configure', 'RULES_APP')
    with open(rules, 'w') as f:
        f.write('# SPDX-License-Identifier: MIT\n# old rules\n')
    rc, out = run([sys.executable, MAKEAPP, '--update-rules', lib_top])
    with open(rules) as f:
        new = f.read()
    check(rc == 0 and 'updated    configure/RULES_APP' in out and new.startswith('# SPDX-License-Identifier: MIT')
          and 'PARAS_MODULE_DIRS' in new and os.path.isfile(rules + '.old'), 'modules: makeApp --update-rules\n' + out)


def test_names(work):
    for name in ('paras', 'std', 'hal'):
        rc, out = run([sys.executable, MAKEAPP, '-t', 'driver', name, os.path.join(work, 'bad')])
        check(rc != 0 and 'pick another' in out, 'reserved driver name %s refused' % name)
    rc, out = run([sys.executable, MAKEAPP, '-t', 'driver', '9adc', os.path.join(work, 'bad')])
    check(rc != 0, 'name starting with a digit refused')
    rc, out = run([sys.executable, MAKEAPP, '-t', 'driver', os.path.join(work, 'bad')])
    check(rc != 0, 'driver without NAME refused')
    check(not os.path.exists(os.path.join(work, 'bad', 'parasApp')), 'nothing written for a refused name')


def test_boards(work):
    """make OS=FREERTOS BOARD=<board> (5.8.0) picks the same target as TARGET=<folder name>."""
    work = os.path.join(work, 'boards')
    os.makedirs(work)
    top, _ = make_top(work, 'ioc', 'boards')
    tp = os.path.join(work, 'paras-thirdparty')
    os.makedirs(os.path.join(tp, 'zynqmp', 'bsp', 'bz10v2'), exist_ok=True)
    os.makedirs(os.path.join(tp, 'zynqmp', 'build-bz10v2'), exist_ok=True)
    with open(os.path.join(tp, 'zynqmp', 'build-bz10v2', 'paras-platform.mk'), 'w') as f:
        f.write('ZYNQMP_BOARD := bz10v2\n')      # a stand-in: the platform is never compiled here
    pm = os.path.join(work, 'print-target.mk')
    with open(pm, 'w') as f:
        f.write('paras-print-target:\n\t@echo "TARGET=$(TARGET) TARGETS=$(TARGETS)"\n')
    with open(os.path.join(top, 'configure', 'CONFIG_SITE'), 'a') as f:
        f.write('TARGETS = LINUX FREERTOS_ZYNQMP_BZ10V2\n')

    def target(*args, env=None):
        rc, out = run(['make', '-s', '--no-print-directory', '-f', 'Makefile', '-f', pm,
                       'PARAS_THIRDPARTY=' + tp] + list(args) + ['paras-print-target'], cwd=top, env=env)
        line = [l for l in out.splitlines() if l.startswith('TARGET=')]
        return rc, (line[0] if line else out.strip().splitlines()[-1] if out.strip() else '')

    for args, want in ((('OS=FREERTOS', 'BOARD=BZ10V2'), 'TARGET=FREERTOS_ZYNQMP_BZ10V2 TARGETS=FREERTOS_ZYNQMP_BZ10V2'),
                       (('OS=FREERTOS', 'BOARD=bz10v2'), 'TARGET=FREERTOS_ZYNQMP_BZ10V2 TARGETS=FREERTOS_ZYNQMP_BZ10V2'),
                       (('BOARD=ZCU216',), 'TARGET=FREERTOS_ZYNQMP_ZCU216 TARGETS=FREERTOS_ZYNQMP_ZCU216'),
                       (('OS=FREERTOS', 'BOARD=QEMU'), 'TARGET=FREERTOS_ZYNQMP TARGETS=FREERTOS_ZYNQMP'),
                       (('TARGET=FREERTOS_ZYNQMP_BZ10V2',), 'TARGET=FREERTOS_ZYNQMP_BZ10V2'),
                       (('OS=LINUX',), 'TARGET=LINUX TARGETS=LINUX'),
                       ((), 'TARGET=LINUX TARGETS=LINUX FREERTOS_ZYNQMP_BZ10V2')):
        rc, got = target(*args)
        check(rc == 0 and got.startswith(want), 'make %s -> %s (got: %s)' % (' '.join(args), want, got))
    rc, got = target('OS=FREERTOS', 'BOARD=zc216')
    check(rc != 0 and 'unknown board' in got, 'BOARD=zc216 refused (got: %s)' % got)
    rc, got = target('OS=LINUX', 'BOARD=BZ10V2')
    check(rc != 0 and 'OS=FREERTOS BOARD=BZ10V2' in got, 'OS=LINUX BOARD=BZ10V2 refused (got: %s)' % got)
    env = dict(os.environ, BOARD='bz10v2')
    rc, got = target('OS=LINUX', env=env)
    check(rc == 0 and got.startswith('TARGET=LINUX'), 'BOARD in the environment ignored (got: %s)' % got)
    # PARAS base for a board gets BOARD= cleared and the platform spelled out
    rc, out = run(['make', '-n', 'OS=FREERTOS', 'BOARD=BZ10V2', 'PARAS_THIRDPARTY=' + tp,
                   'PARAS_BASE_BUILD=YES', 'paras-base'], cwd=top)
    check('FREERTOS_PORT=ZYNQMP' in out and 'build-bz10v2' in out, 'paras-base for BOARD=BZ10V2 names the bz10v2 platform')


def main():
    if not os.path.isdir(os.path.join(CORE, 'lib', 'LINUX')) or not os.path.isfile(os.path.join(TOOLS, 'paras-pvget')):
        print('makeapp_test: build first: make OS=LINUX libs client-tools')
        return 1
    work = tempfile.mkdtemp(prefix='makeapp-')
    try:
        test_names(work)
        test_boards(work)
        test_ioc(work)
        test_app(work)
        test_own_paras_lib(work)
        test_site(work)
        test_gitignore(work)
        test_driver(work)
        test_modules(work)
    finally:
        if failures:
            print('makeapp_test: work folder kept: ' + work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    print('makeapp_test: %s (%d checks%s)' % ('PASS' if not failures else 'FAIL', checks,
                                             '' if not failures else ', %d failed' % len(failures)))
    return 0 if not failures else 1


if __name__ == '__main__':
    sys.exit(main())
