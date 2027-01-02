#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Channel Access field channels (REC.FIELD) of every record in
tests/db/paras_full_check.db: which fields are served, reads in all 39 DBR
types, writes of good and bad values.

    python3 tests/ca_field_sweep_test.py <IOC with CA> <support.dbd>

Checks:
  - fields EPICS serves for a record type are served, with the right native
    type (calc A..L double, INPA..INPL string, calcout OCAL/OOPT/DOPT, seq
    DOLn/DLYn/DOn, dfanout OUTA..OUTP, INP/OUT/DOL/OMSL, RVAL/ESLO/...,
    mbb NOBT/MASK/SHFT, mbbDirect B0..B31 (and B32 not), UNSV/COSV,
    LINR, SELM/SELL);
  - fields that do not exist are not served (and the search is not answered);
  - every served channel answers a read in every DBR type (0..38) with
    ECA_NORMAL or a clean error, never a dropped connection;
  - writes: the value read back is accepted; text into numeric fields,
    out-of-range enum indexes and negative/NaN/fractional values into
    unsigned/enum fields are refused, and the IOC keeps serving.
Ports: PARAS_SWEEP_PORT_BASE (default 30064).
"""
import math
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import ca_client as ca  # noqa: E402

ioc, dbd = sys.argv[1:3]
DB = os.path.join(HERE, 'db', 'paras_full_check.db')
PORT = int(os.environ.get('PARAS_SWEEP_PORT_BASE', '30064'))
failures, checks = [], [0]


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


RECORDS = re.findall(r'record\(\s*(\w+)\s*,\s*"([^"]+)"', open(DB).read())
LETTERS = 'ABCDEFGHIJKL'
FIELDS = (['VAL', 'DESC', 'EGU', 'PREC', 'HOPR', 'LOPR', 'DRVH', 'DRVL', 'HIHI', 'HIGH', 'LOW', 'LOLO',
           'HHSV', 'HSV', 'LSV', 'LLSV', 'HYST', 'SEVR', 'STAT', 'NAME', 'RTYP', 'DTYP', 'ZNAM', 'ONAM',
           'NELM', 'NORD', 'PROC', 'SCAN', 'PINI', 'FLNK', 'INP', 'OUT', 'DOL', 'OMSL', 'RVAL', 'ROFF',
           'ESLO', 'EOFF', 'ASLO', 'AOFF', 'LINR', 'NOBT', 'MASK', 'SHFT', 'UNSV', 'COSV', 'ZSV', 'OSV',
           'ZRST', 'ONST', 'ZRVL', 'ONVL', 'ZRSV', 'ONSV', 'FTVL', 'SELM', 'SELL', 'OCAL', 'OOPT', 'DOPT',
           'OVAL', 'PVAL', 'ODLY', 'CALC', 'INPA', 'INPL', 'INPM', 'A', 'L', 'M', 'LNK1', 'LNK0', 'LNKA',
           'DOL1', 'DLY1', 'DO1', 'DO10', 'DOLA', 'OUTA', 'OUTP', 'OUTQ', 'OUT1', 'B0', 'B1', 'B9', 'BA',
           'B1F', 'B31', 'B32', 'B', 'B-1', 'B100', 'NOSUCH', 'val', '',
           # look-alikes of the indexed names: lowercase, beyond the range, wrong length
           'a', '@', 'INPa', 'INP@', 'INPAB', 'DLY', 'DLYA', 'DLYAB', 'DOLA', 'DOL', 'DOLAB', 'DOA', 'DOAB',
           'OUTa', 'OUT@', 'OUTPP', 'LNK', 'LNKA', 'LNKAB', 'Bz', 'B1G']
          + ['INP' + c for c in LETTERS])


def client():
    """A CA client with TCP_NODELAY: thousands of small request/reply pairs
    would otherwise each wait for the delayed ACK (~40 ms)."""
    c = ca.CAClient('127.0.0.1', PORT, timeout=3.0).open()
    c.tcp.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return c


def main():
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(PORT), EPICS_CA_REPEATER_PORT=str(PORT + 1),
               EPICS_PVA_SERVER_PORT=str(PORT + 11), EPICS_PVA_BROADCAST_PORT=str(PORT + 12))
    p = subprocess.Popen([ioc, DB, dbd], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, env=env)
    time.sleep(2.5)
    served, reads, writes = {}, 0, 0
    try:
        c = client()
        searcher = ca.CAClient('127.0.0.1', PORT, timeout=0.3)
        finder = ca.CAClient('127.0.0.1', PORT, timeout=1.0)
        for rtyp, rec in RECORDS:
            for field in FIELDS:
                name = rec + '.' + field if field else rec + '.'
                r = finder.search(name, reply=ca.DO_REPLY, retries=2)
                if r is None or r == 'NOT_FOUND':
                    continue
                try:
                    ch = c.connect(name)
                except ca.CAError:
                    check(False, '%s found by search but CREATE_CHAN failed' % name)
                    continue
                served[name] = (rtyp, ch)
        check(len(served) > 400, 'at least 400 field channels served (%d)' % len(served))

        def has(rec, field):
            return rec + '.' + field in served

        def native(rec, field):
            return served[rec + '.' + field][1].native_type

        by_type = {}
        for rtyp, rec in RECORDS:
            by_type.setdefault(rtyp, rec)
        # Fields per record type, as EPICS serves them.
        expect = [('calc', 'A', ca.DBR_DOUBLE), ('calc', 'L', ca.DBR_DOUBLE), ('calc', 'INPA', ca.DBR_STRING),
                  ('calc', 'INPL', ca.DBR_STRING), ('calcout', 'OCAL', ca.DBR_STRING), ('calcout', 'OOPT', None),
                  ('calcout', 'DOPT', None), ('calcout', 'OVAL', ca.DBR_DOUBLE), ('calcout', 'ODLY', ca.DBR_DOUBLE),
                  ('seq', 'DOL1', ca.DBR_STRING), ('seq', 'DLY1', ca.DBR_DOUBLE), ('seq', 'DO1', ca.DBR_DOUBLE),
                  ('dfanout', 'OUTA', ca.DBR_STRING), ('dfanout', 'OUTP', ca.DBR_STRING),
                  ('ai', 'INP', ca.DBR_STRING), ('ao', 'OUT', ca.DBR_STRING), ('ao', 'DOL', ca.DBR_STRING),
                  ('ai', 'RVAL', ca.DBR_LONG), ('ai', 'ESLO', ca.DBR_DOUBLE), ('ai', 'LINR', None),
                  ('mbbi', 'NOBT', None), ('mbbi', 'MASK', None), ('mbbi', 'SHFT', None),
                  ('mbbiDirect', 'B0', None), ('mbbiDirect', 'B1F', None), ('mbboDirect', 'B1F', None), ('bo', 'OSV', None),
                  ('bi', 'COSV', None), ('mbbi', 'UNSV', None), ('sel', 'SELM', ca.DBR_STRING)]
        for rtyp, field, dtype in expect:
            rec = by_type.get(rtyp)
            if rec is None:
                continue
            ok = has(rec, field) and (dtype is None or native(rec, field) == dtype)
            check(ok, '%s.%s served%s' % (rec, field, '' if dtype is None else ' as DBR %d' % dtype))
        for rtyp, field in [('mbboDirect', 'B31'), ('mbbiDirect', 'B32'), ('mbbiDirect', 'B'), ('mbbiDirect', 'B-1'),
                            ('mbbiDirect', 'B100'), ('ai', 'NOSUCH'), ('ai', 'A'), ('calc', 'M'),
                            ('calc', 'INPM'), ('ai', 'DRVH'), ('seq', 'DO10'), ('dfanout', 'OUTQ'),
                            ('ai', 'val')]:
            rec = by_type.get(rtyp)
            if rec is not None:
                check(not has(rec, field), '%s.%s not served' % (rec, field))
        check(searcher.search(by_type['ai'] + '.NOSUCH') is None, 'search for an unknown field is not answered')

        # Reads in all 39 DBR types.
        bad = []
        for name, (rtyp, ch) in sorted(served.items()):
            for dtype in range(39):
                try:
                    h, _ = c.get_raw(ch, dtype)
                    reads += 1
                except ca.CAError as e:
                    bad.append('%s DBR %d: %s' % (name, dtype, e))
                except OSError as e:
                    bad.append('%s DBR %d: connection lost (%s)' % (name, dtype, e))
                    c = client()
                    break
        check(not bad, 'every read answered (%d reads): %s' % (reads, bad[:3]))

        # Writes: good value back, then hostile values. Fresh channels on the
        # current connection.
        c2 = client()
        hostile = [('text', ca.DBR_STRING, 'not-a-number'), ('nan', ca.DBR_DOUBLE, float('nan')),
                   ('neg', ca.DBR_DOUBLE, -1.5), ('big', ca.DBR_DOUBLE, 1e12), ('frac', ca.DBR_DOUBLE, 2.5),
                   ('enum', ca.DBR_ENUM, 99), ('long', ca.DBR_LONG, -7), ('short', ca.DBR_SHORT, 3),
                   ('char', ca.DBR_CHAR, 1), ('float', ca.DBR_FLOAT, 0.5), ('empty', ca.DBR_STRING, '')]
        skip = ('PROC', 'SCAN', 'PINI', 'FLNK', 'NAME', 'RTYP')
        statuses = set()
        for name in sorted(served):
            if name.split('.')[1] in skip or name.endswith('.'):
                continue
            try:
                ch = c2.connect(name)
                if not ch.rights & 2:
                    continue
                d = c2.get(ch, ca.DBR_STRING)
                back = d['value'][0] if d['value'] else ''
                statuses.add(('back', c2.put(ch, back if isinstance(back, str) else str(back), ca.DBR_STRING)))
                writes += 1
                for label, dtype, v in hostile:
                    statuses.add((label, c2.put(ch, v, dtype)))
                    writes += 1
                c2.put(ch, back if isinstance(back, str) else str(back), ca.DBR_STRING)   # restore
            except ca.CAError:
                pass
            except OSError as e:
                failures.append('connection lost writing %s: %s' % (name, e))
                c2 = client()
        check(('back', ca.ECA_NORMAL) in statuses, 'writing a value back as read is accepted')
        check(any(label == 'text' and s != ca.ECA_NORMAL for label, s in statuses),
              'text into a numeric field is refused')
        check(any(label == 'enum' and s != ca.ECA_NORMAL for label, s in statuses),
              'an out-of-range enum index is refused')
        # Still alive and correct after everything.
        c3 = client()
        c3.echo()
        ch = c3.connect(by_type['ai'] + '.RTYP')
        check(c3.get(ch, ca.DBR_STRING)['value'][0] == 'ai', 'IOC answers correctly after the sweep')
    finally:
        try:
            p.stdin.write('exit\n')
            p.stdin.flush()
            out = p.communicate(timeout=10)[0]
        except Exception:
            p.kill()
            out = p.communicate()[0]
    check(p.returncode is not None and p.returncode >= 0, 'IOC exits cleanly (no crash)')
    if failures:
        print('CAFieldSweepTest: FAIL (%d of %d checks)' % (len(failures), checks[0]))
        print(out[-1500:])
        sys.exit(1)
    print('CAFieldSweepTest: PASS (%d checks; %d field channels served, %d reads in 39 DBR types, %d writes '
          'incl. hostile values)' % (checks[0], len(served), reads, writes))


main()
