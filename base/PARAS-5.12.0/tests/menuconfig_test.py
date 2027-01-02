#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""tools/menuconfig.py: the model (rules, presets round-trip through make) and
the curses interface driven through a pseudo-terminal with real keystrokes."""
import os
import pty
import select
import subprocess
import sys
import tempfile
import time

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(TOP, 'tools'))
from menuconfig import Model, ConfigError   # noqa: E402

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def model(os_name='LINUX'):
    m = Model(os.path.join(TOP, 'config/paras.config'), os.path.join(TOP, 'config/components.mk'), os_name)
    m._defaults_path = os.path.join(TOP, 'config/paras.config')
    m.load(m._defaults_path)
    return m


def make_selection(cfg):
    out = subprocess.run(['make', '-s', 'OS=LINUX', 'PARAS_CONFIG=' + cfg, 'showconfig'], cwd=TOP,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True).stdout
    return sorted(l.split()[0] + '=' + l.split()[1] for l in out.splitlines() if l.startswith('  PARAS_'))


def test_model(tmp):
    m = model()
    check(len(m.options) == 103 and len(m.sections) == 6, 'options and sections read from config/paras.config')
    check('Clients and tools' in m.sections and m.on('PARAS_CLIENT') and m.on('PARAS_CLIENT_TOOLS'),
          'Clients and tools section; client and tools on by default (Linux)')
    msg = m.set('PARAS_CLIENT', 'n')
    check(not m.on('PARAS_CLIENT_TOOLS') and 'Also deselected' in msg, 'client off: the tools go too')
    check('needs' in (m.set('PARAS_CLIENT_TOOLS', 'y') or ''), 'tools without the client are refused')
    m.set('PARAS_CLIENT', 'y')
    check(m.on('PARAS_CLIENT_TOOLS'), 'client back on: the tools return')
    check(m.by_name['PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT'].label(m) == 'mbbiDirect  "Raw Soft Channel"',
          'device labels from components.mk _RECORD and _DTYP')
    msg = m.set('PARAS_RECORD_AI', 'n')
    check(not m.on('PARAS_DEVICE_AI_SOFT') and 'Also deselected' in msg, 'record off: its device supports go, with a message')
    check('needs ai record' in m.set('PARAS_DEVICE_AI_SOFT', 'y'), 'device without its record is refused')
    m.set('PARAS_RECORD_AI', 'y')
    check(m.on('PARAS_DEVICE_AI_SOFT'), 'record back on: the device returns to its value')
    check('At least one protocol' in m.set('PARAS_PROTO_PVA', 'n'), 'the last protocol cannot be deselected')
    m.set('PARAS_PROTO_CA', 'y')
    m.set('PARAS_PROTO_PVA', 'n')
    check(not m.on('PARAS_RECORD_NDARRAY') and 'PVA only' in m.why_unavailable('PARAS_RECORD_NDARRAY'),
          'PVA off: PVA-only options unavailable')
    r = model('FREERTOS')
    check('Linux only' in (r.why_unavailable('PARAS_DEVICE_AI_MODBUS') or ''), 'Linux-only option unavailable for FREERTOS')
    check('Linux only' in (r.why_unavailable('PARAS_CLIENT_TOOLS') or '') and not r.on('PARAS_CLIENT_TOOLS'),
          'client tools: host programs, unavailable for FREERTOS')
    for preset in ('config/paras.config', 'config/pva.config', 'config/ca.config', 'config/ca_pva.config', 'config/minimal.config'):
        out = os.path.join(tmp, 'rt.config')
        subprocess.run([sys.executable, 'tools/menuconfig.py', '--start', preset, '--out', out, '--batch'], cwd=TOP,
                       stdout=subprocess.PIPE, check=True)
        check(make_selection(out) == make_selection(os.path.join(TOP, preset)), 'batch round-trip of %s (make agrees)' % preset)


def drive(keys, out, rows=32, cols=120):
    """Run the menu in a pseudo-terminal, send keys, return (exit code, screen bytes)."""
    pid, fd = pty.fork()
    if pid == 0:
        os.environ.update(TERM='xterm', ESCDELAY='25', LINES=str(rows), COLUMNS=str(cols))
        os.chdir(TOP)
        os.execvp(sys.executable, [sys.executable, 'tools/menuconfig.py', '--start', 'config/paras.config', '--out', out])
    import fcntl, struct, termios
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    screen = b''

    def drain(t):
        nonlocal screen
        end = time.time() + t
        while time.time() < end:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                try:
                    screen += os.read(fd, 65536)
                except OSError:
                    return
    drain(1.0)
    for k in keys:
        os.write(fd, k)
        drain(0.35)
    _, status = os.waitpid(pid, 0)
    drain(0.2)
    return os.WEXITSTATUS(status), screen


def test_ui(tmp):
    out = os.path.join(tmp, 'ui.config')
    # j / h: the menu's alternative keys for Down / Back. (Arrow keys arrive as the
    # terminal's terminfo sequences, e.g. ESC O B for xterm in keypad mode.)
    ENTER, DOWN, ESC = b'\r', b'j', b'h'
    keys = [ENTER,                 # open "Network protocols"
            DOWN, b' ',            # select Channel Access server
            ESC, DOWN, ENTER,      # back; open "Record support"
            b' ',                  # deselect the ai record
            b'?', b'x',            # help, then any key
            ESC, b's', b'q']       # back, save, quit
    code, screen = drive(keys, out)
    text = screen.decode('utf-8', errors='replace')
    check(code == 0, 'menu exits 0 (%d)' % code)
    check('Network protocols' in text and 'Channel Access server' in text, 'menu shows sections and options')
    check('Also deselected' in text, 'dependency message shown on screen')
    check('Required by' in text and 'PARAS_DEVICE_AI_SOFT' in text, 'help shows what requires the option')
    check('Saved' in text, 'save confirmed on screen')
    saved = open(out).read() if os.path.exists(out) else ''
    check('PARAS_PROTO_CA' in saved and 'PARAS_RECORD_AI' in saved and 'PARAS_DEVICE_AI_SOFT' in saved,
          'saved file has the changes and the dependent deselections')
    sel = make_selection(out)
    check('PARAS_PROTO_CA=y' in sel and 'PARAS_RECORD_AI=n' in sel and 'PARAS_DEVICE_AI_SOFT=n' in sel,
          'make reads the saved file as intended')
    r = subprocess.run(['make', '-s', 'OS=LINUX', 'PARAS_CONFIG=' + out, 'check-config'], cwd=TOP,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    check(r.returncode == 0 and 'valid' in r.stdout, 'make check-config accepts the saved file')
    # quit with unsaved changes: the prompt, then discard
    code, screen = drive([ENTER, DOWN, b' ', ESC, b'q', b'n\r'], os.path.join(tmp, 'discard.config'))
    check(code == 0 and b'Save changes' in screen and not os.path.exists(os.path.join(tmp, 'discard.config')),
          'quit with changes asks; n discards')


def main():
    tmp = tempfile.mkdtemp(prefix='menuconfig_')
    test_model(tmp)
    test_ui(tmp)
    if failures:
        print('MenuconfigTest: FAIL (%d)' % len(failures))
        return 1
    print('MenuconfigTest: PASS (rules, preset round-trips through make, curses menu: toggle, dependencies, help, save, quit prompt)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
