#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
The PARAS command-line tools (paras-caget ... paras-pvcall) against a PARAS
CA+PVA server: output and exit codes for numbers, enums by name and index,
strings, a group PV, RPC, info, a missing PV, and both monitors.

    python3 tests/client_tools_test.py <build dir> <CAPVAServerDemo> <support.dbd>
"""
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CA_PORT, PVA_TCP, PVA_UDP = 18864, 18875, 18876
failures = []


def check(cond, what, detail=''):
    if not cond:
        failures.append(what)
        print('FAIL %s%s' % (what, (': ' + detail.strip()[-300:]) if detail else ''))


def main():
    build, server, dbd = sys.argv[1:4]
    env = dict(os.environ, EPICS_CA_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
               EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_PVA_ADDR_LIST='127.0.0.1', EPICS_PVA_AUTO_ADDR_LIST='NO',
               EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    scratch = tempfile.mkdtemp(prefix='paras-tools-')
    db = os.path.join(scratch, 'tools.db')
    with open(db, 'w') as f:
        for name in ('ca_e2e.db', 'group_llrf.db'):
            f.write(open(os.path.join(HERE, 'db', name)).read() + '\n')
        # Alarm limits in order and reversed, for cainfo/pvinfo.
        f.write('record(ai, "TL:LIM") { field(LOLO, "1") field(LOW, "2") field(HIGH, "8") field(HIHI, "9") '
                'field(LLSV, "MAJOR") field(HHSV, "MAJOR") }\n')
        f.write('record(ai, "TL:INV") { field(LOLO, "9") field(HIHI, "1") field(LLSV, "MAJOR") field(HHSV, "MAJOR") }\n')
    senv = dict(os.environ, EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
                EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_PVA_SERVER_PORT=str(PVA_TCP),
                EPICS_PVA_BROADCAST_PORT=str(PVA_UDP))
    srv = subprocess.Popen([server, db, dbd], env=senv, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                           stderr=subprocess.STDOUT)
    time.sleep(1.5)

    def run(*args, timeout=15):
        r = subprocess.run([os.path.join(build, args[0])] + list(args[1:]), env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, timeout=timeout)
        return r.returncode, r.stdout

    try:
        rc, out = run('paras-caput', 'XP:AO', '12.5')
        check(rc == 0 and re.search(r'New : XP:AO\s+12\.5', out), 'caput number', out)
        rc, out = run('paras-caget', 'XP:AO')
        check(rc == 0 and re.search(r'^XP:AO\s+12\.5$', out, re.M), 'caget number', out)
        rc, out = run('paras-caget', '-a', 'XP:AO')
        check(rc == 0 and re.search(r'XP:AO\s+\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} 12\.5', out), 'caget -a time stamp', out)
        rc, out = run('paras-caput', 'MBB:MBBO', 'High')
        check(rc == 0 and re.search(r'New : MBB:MBBO\s+High', out), 'caput enum by name', out)
        rc, out = run('paras-caput', '-t', 'MBB:MBBO', '1')
        check(rc == 0 and out.strip() == 'Low', 'caput enum by index, terse', out)
        rc, out = run('paras-caput', 'CA:SO', 'hello tools')
        check(rc == 0 and 'New : CA:SO' in out and 'hello tools' in out, 'caput string', out)
        rc, out = run('paras-cainfo', 'MBB:MBBO')
        check(rc == 0 and 'DBF_ENUM' in out and re.search(r'State\s+2:\s+High', out), 'cainfo enum states', out)

        rc, out = run('paras-pvput', 'XP:AO', '7.25')
        check(rc == 0 and re.search(r'Old : XP:AO\s+12\.5', out) and re.search(r'New : XP:AO\s+7\.25', out), 'pvput number', out)
        # Arrays as words, comma separated or [..]; caget-style element count.
        for form in (['[1,2,3,4]'], ['[5, 6, 7]'], ['1,2'], ['9', '8', '7']):
            rc, out = run('paras-pvput', '-t', 'CA:WF', *form)
            want = {'[1,2,3,4]': '4 1 2 3 4', '[5, 6, 7]': '3 5 6 7', '1,2': '2 1 2'}.get(form[0], '3 9 8 7')
            check(rc == 0 and out.strip() == want, 'pvput array ' + ' '.join(form), out)
        rc, out = run('paras-caput', '-t', 'CA:WF', '[4]')
        check(rc == 0 and out.strip() == '1 4', 'caput one-element array keeps its count', out)
        # Text that is not the PV's type is refused, nothing written (exit 2).
        rc, out = run('paras-pvput', 'XP:AO', 'abc')
        check(rc == 2 and 'not written' in out, 'pvput refuses a non-number', out)
        # More elements than NELM (8): refused, the waveform unchanged; IOC fine.
        nine = '[' + ','.join(str(i) for i in range(9)) + ']'
        rc, out = run('paras-caput', 'CA:WF', nine)
        check(rc == 2 and 'not written: 9 elements, the channel holds 8' in out, 'caput refuses > NELM', out)
        rc, out = run('paras-pvput', 'CA:WF', nine)
        check(rc != 0 and 'refused' in out, 'pvput > NELM refused by the server', out)
        rc, out = run('paras-caget', '-t', 'CA:WF')
        check(rc == 0 and out.strip() == '1 4', 'waveform unchanged after the refused writes', out)
        rc, out = run('paras-caput', 'CA:WF', '[1,x]')
        check(rc == 2 and 'not written' in out, 'caput refuses a bad array element', out)
        rc, out = run('paras-pvput', 'MBB:MBBO', 'Sideways')
        check(rc == 2 and 'not a state' in out, 'pvput refuses an unknown state', out)
        rc, out = run('paras-pvget', '-t', 'XP:AO')
        check(rc == 0 and out.strip() == '7.25', 'value unchanged after refused puts', out)
        rc, out = run('paras-pvget', '-t', 'XP:AO')
        check(rc == 0 and out.strip() == '7.25', 'pvget terse', out)
        rc, out = run('paras-pvget', 'MBB:MBBO')
        check(rc == 0 and re.search(r'MBB:MBBO\s+\S+ \S+ Low', out), 'pvget enum with time', out)
        rc, out = run('paras-pvget', '-j', 'XP:AO')
        check(rc == 0 and '"value":7.25' in out.replace(' ', ''), 'pvget -j JSON', out)
        rc, out = run('paras-pvget', 'LLRF:CAV1')
        check(rc == 0 and out.startswith('LLRF:CAV1 {') and '"measurement"' in out, 'pvget group PV as JSON', out)
        rc, out = run('paras-pvinfo', 'XP:AO')
        check(rc == 0 and 'epics:nt/NTScalar:1.0' in out and 'double value' in out and 'alarm_t alarm' in out,
              'pvinfo type tree', out)
        rc, out = run('paras-pvcall', 'PARAS:DEMO:ADD', 'a=2', 'b=3.5')
        check(rc == 0 and out.strip() == '5.5', 'pvcall', out)
        rc, out = run('paras-pvcall', 'PARAS:DEMO:ADD', 'a=2', 'b=three')
        check(rc == 1 and '***' in out, 'pvcall error reported', out)
        rc, out = run('paras-client', 'pvget', '-t', 'XP:AO')
        check(rc == 0 and out.strip() == '7.25', 'paras-client TOOL form', out)

        rc, out = run('paras-caget', '-w', '0.5', 'NO:SUCH:PV')
        check(rc == 1 and 'not connected' in out, 'missing PV: exit 1', out)
        rc, out = run('paras-pvget')
        check(rc == 2 and 'usage' in out, 'no arguments: usage, exit 2', out)

        # Options and the multi-call forms.
        rc, out = run('paras-client')
        check(rc == 2 and 'usage' in out, 'paras-client without a tool: usage, exit 2', out)
        rc, out = run('paras-client', '-h')
        check(rc == 0 and 'usage' in out, 'paras-client -h: usage, exit 0', out)
        rc, out = run('paras-client', 'nosuchtool', 'XP:AO')
        check(rc == 2, 'paras-client with an unknown tool: exit 2', out)
        rc, out = run('paras-client', 'paras-caget', '-t', 'XP:AO')
        check(rc == 0 and out.strip() == '7.25', 'paras-client paras-TOOL form', out)
        for opt in ('-h', '--help'):
            rc, out = run('paras-caget', opt)
            check(rc == 0 and 'usage' in out, 'caget %s' % opt, out)
        for opt in ('-V', '--version'):
            rc, out = run('paras-pvget', opt)
            check(rc == 0 and out.startswith('PARAS '), 'pvget %s prints the version' % opt, out)
        rc, out = run('paras-caget', '-q', 'XP:AO')
        check(rc == 2 and 'unknown option' in out, 'unknown option refused', out)
        rc, out = run('paras-caput', '-t', 'XP:AO', '-3')
        check(rc == 0 and out.strip() == '-3', 'caput of a negative number (not an option)', out)
        rc, out = run('paras-caput', '-t', 'XP:AO', '.5')
        check(rc == 0 and out.strip() == '0.5', 'caput of .5', out)
        rc, out = run('paras-caget', '-w', '-1', '-t', 'XP:AO')
        check(rc == 0 and out.strip() == '0.5', 'caget -w with a bad timeout keeps the default', out)
        rc, out = run('paras-caget', '-w')
        check(rc == 2, 'caget -w without a value: usage', out)
        # Output forms: CA JSON, time stamps, several PVs, strings and enums.
        rc, out = run('paras-caget', '-j', 'XP:AO')
        check(rc == 0 and '0.5' in out, 'caget -j', out)
        rc, out = run('paras-caget', '-a', 'XP:AO', 'MBB:MBBO', 'CA:SO', 'CA:WF')
        check(rc == 0 and len([l for l in out.splitlines() if l.strip()]) == 4, 'caget -a of four PVs', out)
        rc, out = run('paras-pvget', '-a', 'XP:AO')
        check(rc == 0 and 'XP:AO' in out, 'pvget -a', out)
        rc, out = run('paras-cainfo', 'CA:ALARM')
        check(rc == 0 and 'CA:ALARM' in out, 'cainfo of a record with alarm limits', out)
        rc, out = run('paras-cainfo', 'CA:WF')
        check(rc == 0 and 'CA:WF' in out, 'cainfo of an array', out)
        rc, out = run('paras-pvinfo', 'CA:SO')
        check(rc == 0 and 'string' in out, 'pvinfo of a string', out)
        rc, out = run('paras-pvget', '-w', '0.5', 'NO:SUCH:PV', 'XP:AO')
        check(rc == 1 and 'XP:AO' in out, 'pvget of a missing and a present PV: exit 1, the present one shown', out)
        # pvcall argument forms.
        rc, out = run('paras-pvcall', 'PARAS:DEMO:ADD', 'a2')
        check(rc != 0, 'pvcall argument without =', out)
        rc, out = run('paras-pvcall', 'PARAS:DEMO:ADD', '=2')
        check(rc != 0, 'pvcall argument without a name', out)
        rc, out = run('paras-pvcall', '-j', 'PARAS:DEMO:ADD', 'a=1', 'b=2')
        check(rc == 0 and '3' in out, 'pvcall -j', out)
        rc, out = run('paras-pvcall', '-w', '0.5', 'NO:SUCH:SERVICE', 'a=1')
        check(rc != 0, 'pvcall of a missing service', out)
        rc, out = run('paras-pvcall', 'XP:AO', 'a=1')
        check(rc != 0, 'pvcall of a record that is not a service', out)
        # Puts of enums by number text, strings with spaces, arrays to scalars.
        rc, out = run('paras-pvput', '-t', 'MBB:MBBO', '2')
        check(rc == 0 and out.strip() == 'High', 'pvput enum by index', out)
        rc, out = run('paras-caput', '-t', 'MBB:MBBO', '7')
        check(rc != 0 or out.strip() != '', 'caput enum index without a state', out)
        rc, out = run('paras-pvput', '-t', 'CA:SO', 'two', 'words')
        check(rc == 0 or rc == 2, 'pvput of two words to a string', out)
        rc, out = run('paras-caput', '-w', '0.5', 'NO:SUCH:PV', '1')
        check(rc == 1, 'caput to a missing PV: exit 1', out)

        for tool in ('paras-cainfo', 'paras-pvinfo'):
            rc, out = run(tool, 'TL:LIM')
            check(rc == 0 and 'Alarm limits' in out and 'LOLO 1' in out, '%s shows ordered alarm limits' % tool, out)
            rc, out = run(tool, 'TL:INV')
            check(rc == 0 and 'Alarm limits' not in out, '%s leaves out reversed alarm limits' % tool, out)
        rc, out = run('paras-client', '--help')
        check(rc == 0 and 'usage' in out, 'paras-client --help', out)
        rc, out = run('paras-client', 'caget', '-t', 'XP:AO')
        check(rc == 0, 'paras-client caget (no paras- prefix, not starting with p)', out)
        rc, out = run('paras-caput', '-t', 'CA:SO', '')
        check(rc == 0 or rc == 2, 'caput of an empty string', out)
        # An unbounded monitor (no -c) ends on SIGINT.
        import signal
        mon = subprocess.Popen([os.path.join(build, 'paras-pvmonitor'), 'XP:AO'], env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        time.sleep(1.0)
        mon.send_signal(signal.SIGINT)
        try:
            out, _ = mon.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            mon.kill()
            out, _ = mon.communicate()
        check(mon.returncode == 0 and 'XP:AO' in out, 'pvmonitor without -c ends on SIGINT', out)

        for tool, value in (('paras-camonitor', '3.5'), ('paras-pvmonitor', '4.5')):
            mon = subprocess.Popen([os.path.join(build, tool), '-c', '2', 'XP:AO'], env=env,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            time.sleep(0.8)
            run('paras-caput', '-t', 'XP:AO', value)
            try:
                out, _ = mon.communicate(timeout=10)
            except subprocess.TimeoutExpired:
                mon.kill()
                out, _ = mon.communicate()
            lines = [l for l in out.splitlines() if l.startswith('XP:AO')]
            check(mon.returncode == 0 and len(lines) == 2 and lines[-1].endswith(' ' + value)
                  and 'disconnected' not in out, '%s: initial value and one update, clean exit' % tool, out)
    finally:
        srv.stdin.close()
        srv.terminate()
        try:
            srv.wait(timeout=10)
        except subprocess.TimeoutExpired:
            srv.kill()
        os.unlink(db)
        os.rmdir(scratch)

    if failures:
        print('ClientToolsTest: FAIL (%d)' % len(failures))
        return 1
    print('ClientToolsTest: PASS (caget/caput/cainfo, pvget/pvput/pvinfo, pvcall, enums by name and index, '
          'array forms, bad input refused, '
          'strings, group PV, JSON, missing PV, both monitors)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
