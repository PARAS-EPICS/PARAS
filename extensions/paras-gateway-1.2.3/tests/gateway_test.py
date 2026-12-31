#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
PARAS gateway end to end (docs/GATEWAY.md): the TIFR LINAC gateway database
generated from tifrlinac.ini + tools/gateway/tifr_gateway.conf, eight
simulated boards (soft records from make_gateway_db.py --sim, each served by
the gateway program as a plain IOC) and the gateway with SPVA.

    make test        (GatewayApp: TOP, BIN and PARAS from the build; PARAS = the core in
                      configure/RELEASE, for its client tools and test helpers)

Covered:
  Generator   673 aliases (29 resonators x 23 + 6 PHS), one database per board,
              errors for an unplaced resonator and a duplicate alias
  Aliases     every alias connects; board names are not served by the gateway
  Metadata    units, drive limits and state strings come from the board PV
  Reads       board-side changes reach the alias (value, enum state, waveform)
  Writes      a put to an alias reaches the board and completes after it; the
              board's drive limits hold; a put while the board is down fails
              and the alias keeps its value
  Alarms      the board's alarm passes through (HIHI MAJOR) and clears;
              INVALID/COMM while a board is down, only for that board's
              aliases; cleared when it is back
  Fan-out     two monitors of one alias over the gateway both get each update
  SPVA        the aliases over TLS 1.3 with an x509 client: GET and PUT reach
              the board; the identity is in the gateway's audit log
Ports: PARAS_GATEWAY_PORT_BASE (default 21500, below the ephemeral port range).
"""
import json
import os
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.environ.get('TOP') or os.path.dirname(HERE)
PARAS = os.environ.get('PARAS') or os.path.join(os.path.dirname(TOP), 'PARAS')
sys.path.insert(0, os.path.join(TOP, 'tools'))
sys.path.insert(0, os.path.join(PARAS, 'tools'))                 # pva_client
sys.path.insert(0, os.path.join(PARAS, 'tests', 'spva'))         # make_test_pki
import make_gateway_db as gen  # noqa: E402
import make_test_pki  # noqa: E402
import pva_client as pv  # noqa: E402

BIN = os.environ.get('BIN') or os.path.join(TOP, 'bin', 'LINUX')
IOC = os.path.join(BIN, 'gateway')                  # the gateway; also runs the simulated boards
PVGET = os.path.join(PARAS, 'bin', 'LINUX', 'paras-pvget')
PVPUT = os.path.join(PARAS, 'bin', 'LINUX', 'paras-pvput')
# The station's tifrlinac.ini lives in paras-apps; look for it next to
# this package in a PARAS site.
def _apps_ini():
    # paras-apps next to this TOP (../paras-apps or the newest ../paras-apps-<v>),
    # as configure/CONFIG_SITE finds it; the core's tools/ParasQt before 5.7.0.
    import glob
    parent = os.path.dirname(TOP)
    cands = [os.path.join(parent, 'paras-apps')] + sorted(glob.glob(os.path.join(parent, 'paras-apps-*')), reverse=True)
    for c in cands:
        f = os.path.join(c, 'Apps', 'TIFRLinac', 'tifrlinac.ini')
        if os.path.isfile(f):
            return f
    return os.path.join(PARAS, 'tools', 'ParasQt', 'Apps', 'TIFRLinac', 'tifrlinac.ini')


INI = os.environ.get('TIFRLINAC_INI') or os.environ.get('PARAS_APPS') and \
    os.path.join(os.environ['PARAS_APPS'], 'Apps', 'TIFRLinac', 'tifrlinac.ini') or _apps_ini()
CONF = os.path.join(TOP, 'tools', 'tifr_gateway.conf')
# Every IOC in the test (the gateway, each simulated board) gets its own
# ports, counted up from BASE.
BASE = int(os.environ.get('PARAS_GATEWAY_PORT_BASE', '21500'))
WORK = tempfile.mkdtemp(prefix='paras-gateway-')
failures, checks = [], [0]


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


# ---- Processes ----------------------------------------------------------------------
class Ioc:
    def __init__(self, tag, db, pva_port, ca_port, env=None):
        self.tag, self.db, self.log = tag, db, os.path.join(WORK, tag + '.log')
        self.env = dict(os.environ)
        self.env.update({'EPICS_PVA_SERVER_PORT': str(pva_port), 'EPICS_PVA_BROADCAST_PORT': str(pva_port + 1),
                         'EPICS_CA_SERVER_PORT': str(ca_port), 'EPICS_CAS_BEACON_PORT': str(ca_port + 1)})
        self.env.update(env or {})
        self.p = None
        self.start()

    def start(self):
        self.f = open(self.log, 'a')
        self.p = subprocess.Popen([IOC, '--no-shell', self.db], stdin=subprocess.DEVNULL, stdout=self.f,
                                  stderr=subprocess.STDOUT, env=self.env, cwd=WORK)

    def stop(self):
        if self.p and self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(5)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.f.close()

    def text(self):
        with open(self.log) as f:
            return f.read()


def board_port(k):
    return BASE + 10 * (k + 1) + 5


GW_PVA, GW_CA, GW_TLS = BASE + 5, BASE + 3, BASE + 7


# Run a PARAS client tool against one IOC only (its address), so the test
# knows whether a value came from the gateway or from a board.
def tool(args, addr, wait='3'):
    env = dict(os.environ, EPICS_PVA_ADDR_LIST=addr, EPICS_PVA_AUTO_ADDR_LIST='NO')
    r = subprocess.run(args[:1] + ['-w', wait] + args[1:] if 'pvget' in args[0] else args, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True, timeout=30)
    return r.returncode, r.stdout


def gw_get(name):
    """The alias as JSON (value, alarm, display, ...), or None."""
    rc, out = tool([PVGET, '-j', name], '127.0.0.1:%d' % (GW_PVA + 1))
    try:
        return json.loads(out.split(None, 1)[1])
    except (IndexError, ValueError):
        return None


def board_get(k, name):
    rc, out = tool([PVGET, '-j', name], '127.0.0.1:%d' % (board_port(k) + 1))
    try:
        return json.loads(out.split(None, 1)[1])
    except (IndexError, ValueError):
        return None


def gw_put(name, value):
    rc, out = tool([PVPUT, name, str(value)], '127.0.0.1:%d' % (GW_PVA + 1))
    return rc == 0


def board_put(k, name, value):
    rc, out = tool([PVPUT, name, str(value)], '127.0.0.1:%d' % (board_port(k) + 1))
    return rc == 0


def wait_for(fn, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.1)
    return fn()


def value_of(d):
    if d is None:
        return None
    v = d.get('value')
    return v.get('index') if isinstance(v, dict) else v


# ---- TLS client (as tests/spva_test.py) --------------------------------------------------
# Secure PVA: a client with its own certificate, to check the gateway also
# serves its aliases over TLS.
def tls_client(pki_dir, port):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.load_verify_locations(os.path.join(pki_dir, 'root.pem'))
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(os.path.join(pki_dir, 'client.crt'), os.path.join(pki_dir, 'client.key'))
    raw = socket.create_connection(('127.0.0.1', port), timeout=5)
    c = pv.PVAClient.__new__(pv.PVAClient)
    c.s = ctx.wrap_socket(raw, server_hostname=None)
    c.buf, c.pending, c.next_id = b'', [], 0x100
    c.expect(0x01)
    c.send(0x01, struct.pack('<IHH', 16384, 0x7fff, 0) + pv.pstr('x509') + b'\xff')
    p = c.expect(0x09)
    return c, p[0] == 0xFF


# ---- Checks --------------------------------------------------------------------------
def generator_checks(ini, conf):
    _protocol, entries, problems = gen.build(ini, conf)
    check(not problems, 'generator: no problems (%s)' % problems)
    check(len(entries) == 673, 'generator: 673 aliases (got %d)' % len(entries))
    boards = sorted(set(e[2] for e in entries))
    check(boards == ['BZ10-0%d' % i for i in range(1, 9)], 'generator: boards BZ10-01..08 (%s)' % boards)
    m4r3 = [e for e in entries if e[0] == 'M4R3:LLRF:LPHS_SET']
    check(m4r3 and m4r3[0][1] == 'ao' and m4r3[0][3] == 'BZ10-04:CAV3:LPHS_SET',
          'generator: M4R3 LPHS_SET -> ao BZ10-04:CAV3:LPHS_SET')
    bad = gen.read_ini(CONF)
    bad.remove_option('modules', 'M5')
    _p, _e, problems = gen.build(ini, bad)
    check(any('M5R1' in p for p in problems), 'generator: a resonator without a board is reported')
    bad = gen.read_ini(CONF)
    bad.set('aliases', 'M1R1:LLRF:AMPER', 'ai BZ10-08:X')
    _p, _e, problems = gen.build(ini, bad)
    check(any('defined twice' in p for p in problems), 'generator: a duplicate alias is reported')
    return entries


# A wrong INP must stop the gateway at start-up with a clear message.
def bad_link_checks():
    """A link error stops the IOC at initialization, naming the record."""
    cases = (('ai', 'BAD:NONAME', 'INP', '@', 'no upstream PV name'),
             ('ao', 'BAD:TIMEOUT', 'OUT', '@pva://X:Y timeout=abc', 'timeout= needs seconds'),
             ('ai', 'BAD:PROTO', 'INP', '@http://X:Y', 'protocol must be pva:// or ca://'),
             ('ai', 'BAD:OPTION', 'INP', '@pva://X:Y colour=red', "unknown option 'colour=red'"))
    for rtype, rec, link, text, error in cases:
        db = os.path.join(WORK, rec.replace(':', '_') + '.db')
        with open(db, 'w') as f:
            f.write('record(%s, "%s") { field(DTYP,"Gateway") field(%s,"%s") field(SCAN,"I/O Intr") }\n'
                    % (rtype, rec, link, text))
        ioc = Ioc(rec.replace(':', '_'), db, BASE + 95, BASE + 93)
        try:
            ioc.p.wait(5)
        except subprocess.TimeoutExpired:
            pass
        ioc.stop()
        log = ioc.text()
        check('Gateway %s' % rec in log and error in log and 'initialization failed' in log,
              'bad link %s: "%s", IOC stops' % (rec, error))


def main():
    for exe in (IOC, PVGET, PVPUT):
        if not os.path.exists(exe):
            sys.exit('missing %s (build this TOP, and the PARAS core with PARAS_PROTO_SPVA)' % exe)
    ini, conf = gen.read_ini(INI), gen.read_ini(CONF)
    entries = generator_checks(ini, conf)
    bad_link_checks()

    # Databases: the gateway's, one per board, plus one alias with value alarms.
    boards = sorted(set(e[2] for e in entries))
    for b in boards:
        with open(os.path.join(WORK, b + '.db'), 'w') as f:
            f.write(gen.sim_db(b, entries))
            if b == 'BZ10-08':
                f.write('record(ai, "BZ10-08:TEST:ALARM") { field(HIHI,"50") field(HHSV,"MAJOR") field(VAL,"1") field(PINI,"YES") }\n')
    conf.set('aliases', 'TEST:LLRF:ALARM', 'ai BZ10-08:TEST:ALARM')
    protocol, entries, _ = gen.build(ini, conf)
    with open(os.path.join(WORK, 'gateway.db'), 'w') as f:
        f.write(gen.gateway_db(protocol, entries, '3', 'test'))
    pki_dir = os.path.join(WORK, 'pki')
    make_test_pki.main(pki_dir)

    procs = []
    try:
        for k, b in enumerate(boards):
            procs.append(Ioc(b, os.path.join(WORK, b + '.db'), board_port(k), BASE + 10 * (k + 1) + 3))
        time.sleep(1.0)
        addr = ' '.join('127.0.0.1:%d' % (board_port(k) + 1) for k in range(len(boards)))
        gw = Ioc('gateway', os.path.join(WORK, 'gateway.db'), GW_PVA, GW_CA,
                 {'EPICS_PVA_ADDR_LIST': addr, 'EPICS_PVA_AUTO_ADDR_LIST': 'NO',
                  'EPICS_PVAS_TLS_KEYCHAIN': os.path.join(pki_dir, 'server.p12'),
                  'EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE': os.path.join(pki_dir, 'server.pwd'),
                  'EPICS_PVAS_TLS_PORT': str(GW_TLS)})
        procs.append(gw)

        # Every alias connects (one paras-pvget for all of them).
        names = [e[0] for e in entries]
        def all_connected():
            rc, out = tool([PVGET] + names, '127.0.0.1:%d' % (GW_PVA + 1), wait='5')
            return 'not connected' not in out and 'UDF' not in out and out.count('\n') >= len(names)
        check(wait_for(all_connected, 20), 'all %d aliases connect' % len(names))
        rc, out = tool([PVGET, 'BZ10-01:CAV1:AMPER'], '127.0.0.1:%d' % (GW_PVA + 1), wait='1')
        check('not connected' in out, 'board PV names are not served by the gateway')

        # Metadata from the board.
        d = gw_get('M1R1:LLRF:LPHS_SET')
        check(d and d['display']['units'] == 'deg' and d['control']['limitHigh'] == 180
              and d['control']['limitLow'] == -180, 'LPHS_SET: units and drive limits from the board')
        d = gw_get('M2R3:LLRF:LOCK')
        check(d and d['value']['choices'] == ['UNLOCKED', 'LOCKED'], 'LOCK: state strings from the board')
        d = gw_get('M7R4:LLRF:LOOPMODE')
        check(d and d['value']['choices'] == ['PULSE', 'CW'], 'LOOPMODE: state strings from the board')

        # Writes: alias -> board, completed after the board.
        check(gw_put('M1R2:LLRF:LPHS_SET', 42.5), 'put LPHS_SET via the gateway')
        check(value_of(board_get(0, 'BZ10-01:CAV2:LPHS_SET')) == 42.5, 'board CAV2 LPHS_SET = 42.5')
        check(wait_for(lambda: value_of(gw_get('M1R2:LLRF:LPHS')) == 42.5), 'readback LPHS follows (board CP link)')
        check(gw_put('M3R1:LLRF:LOOP', 1), 'put LOOP ON via the gateway')
        check(value_of(board_get(2, 'BZ10-03:CAV1:LOOP')) == 1, 'board loop ON')
        check(gw_put('M1R1:LLRF:LPHS_SET', 500), 'put beyond the drive limit')
        check(value_of(board_get(0, 'BZ10-01:CAV1:LPHS_SET')) == 180, 'board drive limit holds (180)')
        check(gw_put('PHS:LLRF:REF1_SET', 12), 'put to a PHS alias')
        check(value_of(board_get(7, 'BZ10-08:PHS:REF1_SET')) == 12, 'board PHS REF1_SET = 12')

        # Reads: board-side changes reach the aliases.
        check(board_put(2, 'BZ10-03:CAV1:LOOP', 0), 'board switches its loop off')
        check(wait_for(lambda: value_of(gw_get('M3R1:LLRF:LOOP')) == 0), 'alias LOOP follows the board (OFF)')
        check(board_put(5, 'BZ10-06:CAV4:AMPER', 77.5), 'board AMPER = 77.5')
        check(wait_for(lambda: value_of(gw_get('M6R4:LLRF:AMPER')) == 77.5), 'alias AMPER follows')
        check(board_put(0, 'BZ10-01:CAV3:WF:PICKUP', '[1.5,2.5,3.5]'), 'board waveform written')
        check(wait_for(lambda: value_of(gw_get('M1R3:LLRF:WF:PICKUP')) == [1.5, 2.5, 3.5]), 'alias waveform follows')

        # Alarm pass-through and clearing.
        check(board_put(7, 'BZ10-08:TEST:ALARM', 75), 'board value above HIHI')
        d = wait_for(lambda: (lambda x: x if x and x['alarm']['severity'] == 2 else None)(gw_get('TEST:LLRF:ALARM')))
        check(d and d['alarm']['message'].startswith('HIHI'), 'alias shows the board alarm MAJOR/HIHI')
        check(board_put(7, 'BZ10-08:TEST:ALARM', 10), 'board value back in range')
        check(wait_for(lambda: (lambda x: x and x['alarm']['severity'] == 0)(gw_get('TEST:LLRF:ALARM'))),
              'alias alarm cleared')

        # Fan-out: two monitors of one alias.
        c1, c2 = pv.PVAClient(port=GW_PVA), pv.PVAClient(port=GW_PVA)
        h1, h2 = c1.monitor(c1.channel('M5R2:LLRF:FPWR')), c2.monitor(c2.channel('M5R2:LLRF:FPWR'))
        c1.next_update(h1), c2.next_update(h2)            # the initial values
        board_put(4, 'BZ10-05:CAV2:FPWR', 321)
        v1, v2 = c1.next_update(h1), c2.next_update(h2)
        check(v1 == 321 and v2 == 321, 'two monitors of one alias both updated (%s, %s)' % (v1, v2))
        c1.close(), c2.close()

        # A board goes down: only its aliases alarm; puts fail; it comes back.
        procs[1].stop()
        d = wait_for(lambda: (lambda x: x if x and x['alarm']['severity'] == 3 else None)(gw_get('M2R1:LLRF:AMPER')), 8)
        check(d and d['alarm']['message'].startswith('COMM'), 'board 2 down: its aliases INVALID/COMM')
        d = gw_get('M1R1:LLRF:AMPER')
        check(d and d['alarm']['severity'] == 0, 'board 2 down: board 1 aliases unaffected')
        before = value_of(gw_get('M2R1:LLRF:LPHS_SET'))
        check(not gw_put('M2R1:LLRF:LPHS_SET', 33), 'put while the board is down fails')
        check(value_of(gw_get('M2R1:LLRF:LPHS_SET')) == before, 'the alias keeps its value after the failed put')
        check('put refused' in gw.text(), 'failed put logged')
        procs[1].start()
        check(wait_for(lambda: (lambda x: x and x['alarm']['severity'] == 0)(gw_get('M2R1:LLRF:AMPER')), 15),
              'board 2 back: alarm cleared')
        check(gw_put('M2R1:LLRF:LPHS_SET', 33) and value_of(board_get(1, 'BZ10-02:CAV1:LPHS_SET')) == 33,
              'board 2 back: puts reach it again')

        # The aliases over Secure PVA.
        c, ok = tls_client(pki_dir, GW_TLS)
        check(ok, 'TLS client validated (x509)')
        sid = c.channel('M4R2:LLRF:LPHS_SET')
        check(c.put_double(sid, -45.0), 'PUT over TLS')
        check(value_of(board_get(3, 'BZ10-04:CAV2:LPHS_SET')) == -45.0, 'PUT over TLS reached the board')
        check(abs(c.get(sid, 'value')['value'] + 45.0) < 1e-9, 'GET over TLS')
        c.close()
        check('client authenticated: x509 CN=' in gw.text(), 'TLS identity in the gateway log')
    finally:
        for p in procs:
            p.stop()

    if failures:
        print('GatewayTest: FAIL (%d of %d checks); logs in %s' % (len(failures), checks[0], WORK))
        return 1
    print('GatewayTest: PASS (%d checks: generator, %d aliases on 8 boards, metadata, reads, writes, '
          'drive limits, alarms, board loss and return, fan-out, SPVA)' % (checks[0], len(entries)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
