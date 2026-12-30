#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
The pvAccess server (PVA/PVAConnection.cpp) against a misbehaving client:
requests a correct client does not send, so that the server's error paths run
(MC/DC). One IOC (CAPVAServerDemo on tests/db/ca_e2e.db); after every group the
IOC must still answer a normal GET.

    python3 tests/pva_server_hostile_test.py <CAPVAServerDemo> <support.dbd>

Covered:
  - ARRAY: INIT on an array, a scalar field, a missing record/channel, a
    reused request ID; GET with offsets/strides/counts in and out of range,
    malformed (stride 0, truncated); GET_LENGTH; SET_LENGTH (good, beyond the
    longest array: crashed the IOC before 2.18.1); PUT (good, strided, beyond
    the longest array: crashed the IOC before 2.18.1, truncated data);
    requests before INIT; destroy.
  - PUT_GET: INIT, put-and-get, get-only, malformed data, before INIT,
    unknown channel, reused request ID, destroy.
  - RPC: the "server" channel (channels, info, unknown op), a record without
    RPC, before INIT, malformed arguments, unknown channel.
  - GET_FIELD: whole type, a sub-field, a missing sub-field, unknown channel.
  - Truncated frames for every request command, unknown channel IDs.
Ports: PARAS_HOSTILE_PORT_BASE (default 32064).
"""
import os
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import pva_client as pv  # noqa: E402

ioc, dbd = sys.argv[1:3]
BASE = int(os.environ.get('PARAS_HOSTILE_PORT_BASE', '32064'))
PVA_TCP = BASE + 11
failures, checks = [], [0]

ARRAY, PUT_GET, RPC, GET_FIELD = 0x0E, 0x0C, 0x14, 0x11
INIT, DESTROY, GET_SUB, LEN_SUB, SETLEN_SUB = 0x08, 0x10, 0x40, 0x04, 0x80


def check(cond, what):
    checks[0] += 1
    if not cond:
        failures.append(what)
        print('FAIL:', what)


def ok_at(p, i):
    """True for a status OK (0xFF), OK with a message (0) or a warning (1)."""
    return p[i] in (0xFF, 0, 1)


def ok_of(p):
    """Status of a reply (request ID, subcommand, status)."""
    return ok_at(p, 5)


def message(p):
    if p[5] == 0xFF:
        return ''
    return pv.rstr(p, 6)[0]


def d64(*values):
    return b''.join(struct.pack('<d', v) for v in values)


def reply(c, cmd, ioid, timeout=3.0):
    try:
        return c.expect(cmd, ioid, deadline=time.time() + timeout)
    except Exception as e:  # noqa: BLE001
        return None


def alive(c, sid, what):
    try:
        v = c.get(sid, 'value')
        check(v is not None, 'IOC still serves a GET after %s' % what)
    except Exception as e:  # noqa: BLE001
        check(False, 'IOC still serves a GET after %s (%s)' % (what, e))


def array_tests(c, wf, ao):
    io = 0x9000
    # INIT on the waveform's value; reuse of the same ID is refused.
    c.req(ARRAY, wf, io, INIT, pv.pvreq('value'))
    p = reply(c, ARRAY, io)
    check(p is not None and ok_of(p), 'ARRAY INIT on a waveform')
    c.req(ARRAY, wf, io, INIT, pv.pvreq('value'))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p) and 'in use' in message(p), 'ARRAY INIT with a request ID in use')
    # PUT 4 elements, strided PUT, then GETs.
    c.req(ARRAY, wf, io, 0x00, pv.size(0) + pv.size(1) + pv.size(4) + d64(1, 2, 3, 4))
    p = reply(c, ARRAY, io)
    check(p is not None and ok_of(p), 'ARRAY PUT of 4 elements')
    c.req(ARRAY, wf, io, 0x00, pv.size(4) + pv.size(2) + pv.size(2) + d64(5, 7))
    p = reply(c, ARRAY, io)
    check(p is not None and ok_of(p), 'ARRAY PUT with stride 2')
    c.req(ARRAY, wf, io, 0x00, pv.size(0) + pv.size(1) + pv.size(0))
    p = reply(c, ARRAY, io)
    check(p is not None and ok_of(p), 'ARRAY PUT of nothing')
    for label, args, expect in [('all', (0, 0, 1), None), ('offset 1 count 2', (1, 2, 1), 2),
                                ('stride 2', (0, 0, 2), None), ('offset beyond the end', (1000, 0, 1), 0),
                                ('count beyond the end', (0, 1000, 1), None)]:
        c.req(ARRAY, wf, io, GET_SUB, b''.join(pv.size(a) for a in args))
        p = reply(c, ARRAY, io)
        good = p is not None and ok_of(p)
        if good and expect is not None:
            n, _ = pv.rsize(p, 6)
            good = n == expect
        check(good, 'ARRAY GET %s' % label)
    c.req(ARRAY, wf, io, GET_SUB, pv.size(0) + pv.size(0) + pv.size(0))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY GET with stride 0 refused')
    c.req(ARRAY, wf, io, GET_SUB, pv.size(0))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY GET truncated refused')
    c.req(ARRAY, wf, io, LEN_SUB)
    p = reply(c, ARRAY, io)
    check(p is not None and ok_of(p), 'ARRAY GET_LENGTH')
    c.req(ARRAY, wf, io, SETLEN_SUB, pv.size(3))
    p = reply(c, ARRAY, io)
    check(p is not None, 'ARRAY SET_LENGTH 3 answered')
    c.req(ARRAY, wf, io, SETLEN_SUB, b'')
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY SET_LENGTH truncated refused')
    # Lengths beyond what one message can carry: refused, the IOC survives.
    c.req(ARRAY, wf, io, SETLEN_SUB, pv.size(2000000000))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY SET_LENGTH of 2e9 refused (no allocation)')
    c.req(ARRAY, wf, io, 0x00, pv.size(2000000000) + pv.size(1) + pv.size(1) + d64(1))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY PUT at offset 2e9 refused')
    c.req(ARRAY, wf, io, 0x00, pv.size(0) + pv.size(2000000000) + pv.size(2) + d64(1, 2))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY PUT with stride 2e9 refused')
    c.req(ARRAY, wf, io, 0x00, pv.size(0) + pv.size(0) + pv.size(1) + d64(1))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY PUT with stride 0 refused')
    c.req(ARRAY, wf, io, 0x00, pv.size(0) + pv.size(1) + pv.size(3) + d64(1))
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p), 'ARRAY PUT with missing data refused')
    # Destroy, then requests before INIT.
    c.req(ARRAY, wf, io, LEN_SUB | DESTROY)
    reply(c, ARRAY, io)
    c.req(ARRAY, wf, io, LEN_SUB)
    p = reply(c, ARRAY, io)
    check(p is not None and not ok_of(p) and 'not initialized' in message(p), 'ARRAY after destroy refused')
    # Not an array; unknown channel; INIT with no pvRequest.
    c.req(ARRAY, ao, io + 1, INIT, pv.pvreq('value'))
    p = reply(c, ARRAY, io + 1)
    check(p is not None and not ok_of(p) and 'not an array' in message(p), 'ARRAY INIT on a scalar refused')
    c.req(ARRAY, ao, io + 2, INIT, pv.pvreq('nosuchfield'))
    p = reply(c, ARRAY, io + 2)
    check(p is not None and not ok_of(p), 'ARRAY INIT on a missing field refused')
    c.req(ARRAY, wf, io + 3, INIT, b'')
    p = reply(c, ARRAY, io + 3)
    check(p is not None and ok_of(p), 'ARRAY INIT without a pvRequest: value')
    c.req(ARRAY, 0xDEAD, io + 4, INIT, pv.pvreq('value'))
    p = reply(c, ARRAY, io + 4)
    check(p is not None and not ok_of(p), 'ARRAY INIT on an unknown channel refused')
    c.req(ARRAY, 0xDEAD, io + 4, LEN_SUB)
    p = reply(c, ARRAY, io + 4)
    check(p is not None and not ok_of(p), 'ARRAY on an unknown channel refused')
    alive(c, wf, 'ARRAY')


def putget_tests(c, ao, wf):
    io = 0xA000
    c.req(PUT_GET, ao, io, 0x00, pv.size(1) + bytes([2]) + d64(1))
    p = reply(c, PUT_GET, io)
    check(p is not None and not ok_of(p) and 'not initialized' in message(p), 'PUT_GET before INIT refused')
    c.req(PUT_GET, ao, io, INIT, pv.pvreq())
    p = reply(c, PUT_GET, io)
    check(p is not None and ok_of(p), 'PUT_GET INIT')
    c.req(PUT_GET, ao, io, INIT, pv.pvreq())
    p = reply(c, PUT_GET, io)
    check(p is not None and not ok_of(p), 'PUT_GET INIT with a request ID in use refused')
    c.req(PUT_GET, ao, io, 0x00, pv.size(1) + bytes([2]) + d64(4.5))
    p = reply(c, PUT_GET, io)
    check(p is not None and ok_of(p), 'PUT_GET put and get')
    c.req(PUT_GET, ao, io, GET_SUB)
    p = reply(c, PUT_GET, io)
    check(p is not None and ok_of(p), 'PUT_GET get only')
    c.req(PUT_GET, ao, io, 0x00, pv.size(1) + bytes([2]) + b'\x01')
    p = reply(c, PUT_GET, io)
    check(p is not None and not ok_of(p), 'PUT_GET malformed data refused')
    c.req(PUT_GET, ao, io, 0x00, pv.size(200))
    p = reply(c, PUT_GET, io)
    check(p is not None and not ok_of(p), 'PUT_GET truncated bitset refused')
    c.req(PUT_GET, ao, io, GET_SUB | DESTROY)
    reply(c, PUT_GET, io)
    c.req(PUT_GET, ao, io, GET_SUB)
    p = reply(c, PUT_GET, io)
    check(p is not None and not ok_of(p), 'PUT_GET after destroy refused')
    c.req(PUT_GET, 0xDEAD, io + 1, INIT, pv.pvreq())
    p = reply(c, PUT_GET, io + 1)
    check(p is not None and not ok_of(p), 'PUT_GET INIT on an unknown channel refused')
    c.req(PUT_GET, 0xDEAD, io + 1, 0x00)
    p = reply(c, PUT_GET, io + 1)
    check(p is not None and not ok_of(p), 'PUT_GET on an unknown channel refused')
    alive(c, ao, 'PUT_GET')


def nturi(**query):
    """An NTURI-like argument structure with string query fields."""
    body = b'\x80' + pv.pstr('epics:nt/NTURI:1.0') + pv.size(1) + pv.pstr('query')
    body += b'\x80' + pv.pstr('') + pv.size(len(query))
    for k in query:
        body += pv.pstr(k) + b'\x60'
    data = b''.join(pv.pstr(v) for v in query.values())
    return body + data


def rpc_tests(c, ao):
    srv = c.channel('server')
    io = 0xB000
    c.req(RPC, srv, io, 0x00, nturi(op='channels'))
    p = reply(c, RPC, io)
    check(p is not None and not ok_of(p), 'RPC before INIT refused')
    c.req(RPC, srv, io, INIT, pv.pvreq())
    p = reply(c, RPC, io)
    check(p is not None and ok_of(p), 'RPC INIT on the server channel')
    c.req(RPC, srv, io, INIT, pv.pvreq())
    p = reply(c, RPC, io)
    check(p is not None and not ok_of(p), 'RPC INIT with a request ID in use refused')
    for label, args, good in [('channels', nturi(op='channels'), True), ('info', nturi(op='info'), True),
                              ('no op', nturi(), True), ('unknown op', nturi(op='bogus'), False),
                              ('malformed arguments', b'\x80\x05ab', False),
                              ('no arguments', b'', False)]:
        c.req(RPC, srv, io, 0x00, args)
        p = reply(c, RPC, io)
        check(p is not None and ok_of(p) == good, 'RPC server %s %s' % (label, 'answered' if good else 'refused'))
    c.req(RPC, srv, io, 0x00 | DESTROY, nturi(op='info'))
    reply(c, RPC, io)
    c.req(RPC, ao, io + 1, INIT, pv.pvreq())
    p = reply(c, RPC, io + 1)
    check(p is not None and not ok_of(p) and 'RPC' in message(p), 'RPC INIT on a record refused')
    c.req(RPC, 0xDEAD, io + 2, INIT, pv.pvreq())
    p = reply(c, RPC, io + 2)
    check(p is not None and not ok_of(p), 'RPC INIT on an unknown channel refused')
    c.req(RPC, 0xDEAD, io + 2, 0x00, nturi())
    p = reply(c, RPC, io + 2)
    check(p is not None and not ok_of(p), 'RPC on an unknown channel refused')
    alive(c, ao, 'RPC')


def getfield_tests(c, ao):
    io = 0xC000
    for label, sid, sub, good in [('whole type', ao, '', True), ('sub-field', ao, 'value', True),
                                  ('nested sub-field', ao, 'alarm.severity', True),
                                  ('missing sub-field', ao, 'nosuch', False), ('unknown channel', 0xDEAD, '', False)]:
        c.send(GET_FIELD, struct.pack('<II', sid, io) + pv.pstr(sub))
        p = reply(c, GET_FIELD, io)
        check(p is not None and ok_at(p, 4) == good, 'GET_FIELD %s %s' % (label, 'answered' if good else 'refused'))
        io += 1
    c.send(GET_FIELD, struct.pack('<II', ao, io))           # no sub-field string
    p = reply(c, GET_FIELD, io)
    check(p is not None, 'GET_FIELD without a sub-field answered')
    alive(c, ao, 'GET_FIELD')


def cut_tests(ao_name, wf_name):
    """Frames cut exactly at each field: after the channel ID, after the
    request ID (no subcommand), inside ARRAY arguments; ARRAY on a request ID
    that belongs to a GET; MONITOR INIT shorter than its header. Each costs
    at most that connection; the IOC keeps serving."""
    cases = [(GET_FIELD, struct.pack('<I', 1)),
             (RPC, struct.pack('<II', 1, 2)), (PUT_GET, struct.pack('<II', 1, 2)), (ARRAY, struct.pack('<II', 1, 2)),
             (0x0D, struct.pack('<II', 1, 2))]
    for cmd, body in cases:
        c = pv.PVAClient('127.0.0.1', PVA_TCP)
        c.channel(ao_name)
        c.send(cmd, body)
        time.sleep(0.05)
        c.close()
    c = pv.PVAClient('127.0.0.1', PVA_TCP)
    wf = c.channel(wf_name)
    io = 0xE000
    c.req(ARRAY, wf, io, INIT, pv.pvreq('value'))
    check(reply(c, ARRAY, io) is not None, 'ARRAY INIT for the cut tests')
    for label, sub, args in [('GET without count', GET_SUB, pv.size(0)),
                             ('GET without stride', GET_SUB, pv.size(0) + pv.size(1)),
                             ('PUT without stride', 0x00, pv.size(0)),
                             ('PUT without count', 0x00, pv.size(0) + pv.size(1))]:
        c.req(ARRAY, wf, io, sub, args)
        p = reply(c, ARRAY, io)
        check(p is not None and not ok_of(p), 'ARRAY %s refused' % label)
    # A GET's request ID used for ARRAY: not an ARRAY request.
    c.req(0x0A, wf, io + 1, INIT, pv.pvreq())
    reply(c, 0x0A, io + 1)
    c.req(ARRAY, wf, io + 1, LEN_SUB)
    p = reply(c, ARRAY, io + 1)
    check(p is not None and not ok_of(p), 'ARRAY on a GET request ID refused')
    # PUT_GET and RPC executed on a request ID that is another kind.
    c.req(PUT_GET, wf, io + 1, GET_SUB)
    p = reply(c, PUT_GET, io + 1)
    check(p is not None, 'PUT_GET on a GET request ID answered (the request table is shared)')
    # RPC on a GET request ID of a record: refused (crashed the IOC before 2.18.1).
    c.req(RPC, wf, io + 1, 0x00, nturi())
    p = reply(c, RPC, io + 1)
    check(p is not None and not ok_of(p) and 'does not support RPC' in message(p),
          'RPC on a GET request ID of a record refused')
    alive(c, wf, 'cut frames')
    c.close()


def truncated_tests(ao_name):
    """Each request command with a frame too short to hold its header: the
    server drops the frame or the connection, and keeps serving others."""
    for cmd in (0x07, 0x08, 0x0A, 0x0B, ARRAY, PUT_GET, 0x0D, 0x0F, GET_FIELD, RPC, 0x15, 0x02):
        for n in (0, 3, 8):
            c = pv.PVAClient('127.0.0.1', PVA_TCP)
            c.send(cmd, b'\x01' * n)
            time.sleep(0.02)
            c.close()
    c = pv.PVAClient('127.0.0.1', PVA_TCP)
    # Unknown channel IDs: refused with an error status, the connection kept
    # (GET, PUT and MONITOR closed it before 2.18.1); DESTROY_REQUEST ignored.
    for cmd in (0x0A, 0x0B, 0x0D):
        c.req(cmd, 0xBEEF, 0xD000 + cmd, INIT, pv.pvreq())
        p = reply(c, cmd, 0xD000 + cmd)
        check(p is not None and not ok_of(p), 'command 0x%02X on an unknown channel refused' % cmd)
    c.req(0x0D, 0xBEEF, 0xD0FF, 0x44)
    c.send(0x0F, struct.pack('<II', 0xBEEF, 0xD00F))
    c.send(0x08, struct.pack('<II', 0xBEEF, 0xD008))
    time.sleep(0.2)
    sid = c.channel(ao_name)
    alive(c, sid, 'truncated frames and unknown channels')
    c.close()


def main():
    env = dict(os.environ, EPICS_CA_SERVER_PORT=str(BASE), EPICS_CA_REPEATER_PORT=str(BASE + 1),
               EPICS_PVA_SERVER_PORT=str(PVA_TCP), EPICS_PVA_BROADCAST_PORT=str(BASE + 12),
               EPICS_PVAS_BROADCAST_PORT=str(BASE + 13), EPICS_PVAS_BEACON_ADDR_LIST='127.0.0.1')
    p = subprocess.Popen([ioc, os.path.join(HERE, 'db', 'ca_e2e.db'), dbd], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    time.sleep(2.0)
    try:
        c = pv.PVAClient('127.0.0.1', PVA_TCP)
        wf, ao = c.channel('CA:WF'), c.channel('XP:AO')
        array_tests(c, wf, ao)
        putget_tests(c, ao, wf)
        rpc_tests(c, ao)
        getfield_tests(c, ao)
        c.close()
        cut_tests('XP:AO', 'CA:WF')
        truncated_tests('XP:AO')
        check(p.poll() is None, 'IOC still running')
    finally:
        try:
            p.stdin.write('exit\n')
            p.stdin.flush()
            out = p.communicate(timeout=10)[0]
        except Exception:  # noqa: BLE001
            p.kill()
            out = p.communicate()[0]
    check(p.returncode is not None and p.returncode >= 0, 'IOC exits cleanly (no crash)')
    if failures:
        print('PVAServerHostileTest: FAIL (%d of %d checks)' % (len(failures), checks[0]))
        print(out[-2000:])
        sys.exit(1)
    print('PVAServerHostileTest: PASS (%d checks: ARRAY, PUT_GET, RPC and GET_FIELD error paths, lengths beyond '
          'one message, truncated frames, unknown channels; the IOC keeps serving)' % checks[0])


main()
