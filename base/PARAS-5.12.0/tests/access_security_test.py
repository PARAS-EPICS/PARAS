#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Access security end to end (make test-access-security): paras-ioc with an
st.cmd that calls asSetFilename/asSetSubstitutions, then Channel Access and
pvAccess clients with different users and hosts.

  CA   the ACCESS_RIGHTS a channel gets, a put refused with ECA_NOWTACCESS,
       no read access for a locked record
  PVA  GET and PUT refused with "not permitted" for the wrong user, allowed
       for the right one ("ca" authentication: user and host)
  A file that does not parse stops iocInit.

usage: access_security_test.py build/LINUX/paras-ioc
"""
import os
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import ca_client            # noqa: E402
import pva_client           # noqa: E402

CA_PORT, PVA_PORT = 15364, 15375
failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL: ' + what)


ACF = """
UAG(ops) { alice }
HAG(console) { $(CONSOLE) }
ASG(DEFAULT) { RULE(1, READ) }
ASG(MAGNETS) {
    RULE(1, READ)
    RULE(0, WRITE) { UAG(ops) HAG(console) }
}
ASG(LOCKED) { RULE(1, NONE) }
"""

DB = """
record(ao, "AS:MAG")    { field(ASG, "MAGNETS") field(VAL, "1") field(PINI, "YES") alias("AS:MAG_ALIAS") }
record(ao, "AS:OPEN")   { field(VAL, "2") field(PINI, "YES") }
record(ao, "AS:LOCKED") { field(ASG, "LOCKED") field(VAL, "3") field(PINI, "YES") }
"""


def env():
    return dict(os.environ,
                EPICS_CA_SERVER_PORT=str(CA_PORT), EPICS_CA_REPEATER_PORT=str(CA_PORT + 1),
                EPICS_CAS_BEACON_ADDR_LIST='127.0.0.1', EPICS_CA_AUTO_ADDR_LIST='NO',
                EPICS_PVA_SERVER_PORT=str(PVA_PORT), EPICS_PVA_BROADCAST_PORT=str(PVA_PORT + 1),
                EPICS_PVA_ADDR_LIST='127.0.0.1:%d' % (PVA_PORT + 1), EPICS_PVA_AUTO_ADDR_LIST='NO')


def start_ioc(ioc, work, acf_text):
    with open(os.path.join(work, 'rules.acf'), 'w') as f:
        f.write(acf_text)
    with open(os.path.join(work, 'as.db'), 'w') as f:
        f.write(DB)
    st = os.path.join(work, 'st.cmd')
    with open(st, 'w') as f:
        f.write('dbLoadRecords("%s/as.db")\n' % work)
        f.write('asSetSubstitutions("CONSOLE=opi1")\n')
        f.write('asSetFilename("%s/rules.acf")\n' % work)
        f.write('iocInit\n')
    log = open(os.path.join(work, 'ioc.log'), 'w')
    return subprocess.Popen([ioc, '--no-shell', st], env=env(), stdout=log, stderr=subprocess.STDOUT)


def wait_ca():
    for _ in range(100):
        try:
            c = ca_client.CAClient(port=CA_PORT).open(host_name='opi1', user_name='alice')
            try:
                c.connect('AS:OPEN')
            finally:
                c.close()
            return True
        except (OSError, ca_client.CAError):
            time.sleep(0.1)
    return False


def ca_rights(user, host, name):
    c = ca_client.CAClient(port=CA_PORT).open(host_name=host, user_name=user)
    try:
        ch = c.connect(name)
        return ch, c
    except Exception:
        c.close()
        raise


def pva_request(cli, cmd, sid, body):
    """INIT of a GET (0x0A) or PUT (0x0B); returns True or the error text."""
    ioid = cli._id()
    cli.req(cmd, sid, ioid, 0x08, body)
    p = cli.expect(cmd, ioid)
    ok, _ = pva_client.status(p, 5)
    return ok


def main():
    ioc = sys.argv[1]
    work = tempfile.mkdtemp(prefix='paras-as-')
    proc = start_ioc(ioc, work, ACF)
    try:
        check(wait_ca(), 'IOC with access security started')
        # ---- Channel Access: rights per user and host -------------------
        ch, c = ca_rights('alice', 'opi1', 'AS:MAG')
        check(ch.rights == 3, 'CA alice@opi1 AS:MAG: read+write (got %s)' % ch.rights)
        c.close()
        ch, c = ca_rights('alice', 'OPI1', 'AS:MAG')
        check(ch.rights == 3, 'CA host names compare in any case (got %s)' % ch.rights)
        c.close()
        ch, c = ca_rights('alice', 'laptop', 'AS:MAG')
        check(ch.rights == 1, 'CA alice@laptop AS:MAG: read only (got %s)' % ch.rights)
        status = c.put(ch, [5.0])
        check(status == 376, 'CA put without write access: ECA_NOWTACCESS (got %s)' % status)
        c.close()
        ch, c = ca_rights('alice', 'opi1', 'AS:MAG.HOPR')
        check(ch.rights == 1, 'CA AS:MAG.HOPR is level 1: read only (got %s)' % ch.rights)
        c.close()
        ch, c = ca_rights('alice', 'opi1', 'AS:MAG_ALIAS')
        check(ch.rights == 3, 'CA alias: the record\'s ASG (got %s)' % ch.rights)
        c.close()
        ch, c = ca_rights('bob', 'opi1', 'AS:OPEN')
        check(ch.rights == 1, 'CA DEFAULT: read only (got %s)' % ch.rights)
        c.close()
        ch, c = ca_rights('alice', 'opi1', 'AS:LOCKED')
        check(ch.rights == 0, 'CA LOCKED: no access (got %s)' % ch.rights)
        try:
            c.get(ch)
            check(False, 'CA read without read access refused')
        except Exception:
            pass
        c.close()
        # ---- pvAccess: "ca" authentication and anonymous --------------------
        cli = pva_client.PVAClient(port=PVA_PORT, user='alice', client_host='opi1')
        sid = cli.channel('AS:MAG')
        check(pva_request(cli, 0x0B, sid, pva_client.pvreq('value')) is True, 'PVA alice@opi1 may put AS:MAG')
        check(cli.put_double(sid, 7.5) is True, 'PVA put by alice@opi1 done')
        check(abs(cli.get(sid)['value'] - 7.5) < 1e-9, 'PVA value written')
        cli.close()
        cli = pva_client.PVAClient(port=PVA_PORT)      # anonymous: no user
        sid = cli.channel('AS:MAG')
        r = pva_request(cli, 0x0B, sid, pva_client.pvreq('value'))
        check(r is not True and 'not permitted' in str(r), 'PVA anonymous put refused (%s)' % r)
        check(pva_request(cli, 0x0A, sid, pva_client.pvreq()) is True, 'PVA anonymous get allowed (READ)')
        sid = cli.channel('AS:LOCKED')
        r = pva_request(cli, 0x0A, sid, pva_client.pvreq())
        check(r is not True and 'not permitted' in str(r), 'PVA get of a LOCKED record refused (%s)' % r)
        cli.close()
    finally:
        proc.terminate()
        proc.wait()
    # ---- A bad file stops iocInit -------------------------------------------
    proc = start_ioc(ioc, work, 'ASG(X) { RULE(0, MAYBE) }\n')
    try:
        rc = proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        rc = None
    log = open(os.path.join(work, 'ioc.log')).read()
    check(rc not in (0, None) and 'MAYBE' in log, 'a bad .acf stops iocInit (rc %s)' % rc)
    if failures:
        print('access_security_test: FAIL (%d)' % failures)
        print(open(os.path.join(work, 'ioc.log')).read()[-2000:])
        return 1
    print('access_security_test: PASS (CA rights per user/host/level/alias/DEFAULT/NONE, CA put refused, '
          'PVA "ca" and anonymous GET/PUT, a bad .acf stops iocInit)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
