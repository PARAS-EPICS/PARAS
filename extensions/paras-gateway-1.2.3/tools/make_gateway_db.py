#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
The PARAS gateway database for the TIFR LINAC: one "Gateway" record per
alias (docs/GATEWAY.md). The aliases are the PV names of the TIFRLinac
station, taken from its tifrlinac.ini, so the screen and the gateway always
agree; the gateway configuration says which board serves each resonator.

    make_gateway_db.py tifrlinac.ini tifr_gateway.conf > tifr_gateway.db
    make_gateway_db.py tifrlinac.ini tifr_gateway.conf --list        # alias -> board PV
    make_gateway_db.py tifrlinac.ini tifr_gateway.conf --sim DIR     # + DIR/<board>.db

--sim also writes a soft-record database per board with the board PVs the
gateway expects (generic names, CAV1..CAV4), to try the gateway without
hardware: run one paras-ioc per board file.

Record types come from the station's rows: value rows are ai, except the
digital inputs (LOCK, CARD: bi); output rows are bo; slider set PVs and the
pulse times are ao, slider readbacks ai; waveforms are waveform (DOUBLE).
Units, limits and state strings are not repeated here: the gateway takes
them from the board PVs.
"""
import configparser
import os
import re
import sys

# Fixed knowledge about the station's rows: which are two-state inputs
# (with their state names), which outputs are two-state, the units used in
# the simulated boards, and the record types a gateway record may be.
DIGITAL_IN = {'LOCK': ('UNLOCKED', 'LOCKED'), 'CARD': ('ABSENT', 'OK')}
OUT_STATES = {'LOOPMODE': ('PULSE', 'CW')}
UNITS = {'AMPER': '%', 'PHAER': 'deg', 'FDAMP': 'mV', 'FPWR': 'W', 'RPWR': 'W',
         'AMFOD': 'V', 'AMFOT': 'V', 'AMFTS': 'V'}
RECORD_TYPES = ('ai', 'ao', 'bi', 'bo', 'longin', 'longout', 'mbbi', 'mbbo', 'waveform')
OUTPUT_TYPES = ('ao', 'bo', 'longout', 'mbbo')


# The station's .ini, read with ConfigParser: '=' only as delimiter (PV
# patterns may contain ':'), no interpolation (they may contain '%'), and
# optionxform = str to keep the keys' upper/lower case.
def read_ini(path):
    cp = configparser.ConfigParser(delimiters=('=',), comment_prefixes=(';', '#'), inline_comment_prefixes=(';',),
                                   interpolation=None)
    cp.optionxform = str
    if not cp.read(path):
        sys.exit('cannot read %s' % path)
    return cp


def lst(v):
    return [x.strip() for x in v.split(',') if x.strip()]


# Fill a PV name pattern of the .ini with a resonator and a row name.
def name(pat, res, row=''):
    return pat.replace('{res}', res).replace('{row}', row)


# Every PV the station screen uses, by row, with its kind (value, output,
# slider, waveform): these become the gateway's aliases.
def station_rows(ini):
    """[(pattern, row, record type)] of one resonator, from tifrlinac.ini."""
    pattern = ini.get('general', 'pvPattern', fallback='{res}:LLRF:{row}')
    rowpv = dict(ini.items('rowPVs')) if ini.has_section('rowPVs') else {}
    rows = []
    for row in lst(ini.get('rows', 'values', fallback='')):
        rows.append((rowpv.get(row, pattern), row, 'bi' if row in DIGITAL_IN else 'ai'))
    for row in lst(ini.get('rows', 'outputs', fallback='')):
        rows.append((rowpv.get(row, pattern), row, 'bo'))
    for sec in sorted(s for s in ini.sections() if s.startswith('slider')):
        sp, rb = ini.get(sec, 'set', fallback=''), ini.get(sec, 'readback', fallback='')
        if sp:
            rows.append((sp, '', 'ao'))
        if sp and rb:
            rows.append((rb, '', 'ai'))
    for key in ('onTime', 'offTime'):
        pat = ini.get('pulse', key, fallback='')
        if pat:
            rows.append((pat, '', 'ao'))
    for sec in [s for s in ini.sections() if s.startswith('command_')]:
        pat = ini.get(sec, 'pv', fallback='')
        if pat and not any(name(p, 'X', r) == name(pat, 'X') for p, r, _ in rows):
            rows.append((pat, '', 'bo'))
    # One record per PV (a pattern may repeat across sections).
    seen, unique = set(), []
    for p, r, t in rows:
        key = name(p, '{res}', r)
        if key not in seen:
            seen.add(key)
            unique.append((p, r, t))
    return unique


def resonators(ini, skip):
    res = set(lst(ini.get('resonators', 'names', fallback='')))
    for p in lst(ini.get('pages', 'names', fallback='')):
        res |= set(lst(ini.get('pages', p, fallback='')))
    return sorted(r for r in res if r and not r.startswith('*') and r not in skip)


# Which board, and which cavity on it, serves resonator `res`
# (tifr_gateway.conf).
def placement(conf, res):
    """(board, cavity) of a resonator: MnRk -> module board, CAVk; or [resonators]."""
    if conf.has_option('resonators', res):
        board, _, cav = conf.get('resonators', res).partition(':')
        return board.strip(), cav.strip() or 'CAV1'
    m = re.match(r'^(M\d+)R(\d+)$', res)
    if m and conf.has_option('modules', m.group(1)):
        return conf.get('modules', m.group(1)).strip(), 'CAV' + m.group(2)
    return None


def suffix_of(alias, res):
    for prefix in (res + ':LLRF:', res + ':'):
        if alias.startswith(prefix):
            return alias[len(prefix):]
    return alias


# The heart of the generator: for each resonator and row, the alias name
# (what clients use) and the board PV behind it, with the record type.
def build(ini, conf):
    """[(alias, record type, board, board PV, extra fields)] and the problems found."""
    protocol = conf.get('upstream', 'protocol', fallback='pva').strip()
    if protocol not in ('pva', 'ca'):
        sys.exit('[upstream] protocol must be pva or ca')
    board_pattern = conf.get('upstream', 'boardPattern', fallback='{board}:{cav}:{suffix}')
    skip = set(lst(conf.get('skip', 'names', fallback='')))
    waveforms = conf.items('waveforms') if conf.has_section('waveforms') else []
    rows = station_rows(ini)
    out, problems = [], []
    for res in resonators(ini, skip):
        where = placement(conf, res)
        if where is None:
            problems.append('%s: no board (add its module to [modules] or it to [resonators] or [skip])' % res)
            continue
        board, cav = where
        for pat, row, rtype in rows:
            alias = name(pat, res, row)
            upstream = board_pattern.format(board=board, cav=cav, suffix=suffix_of(alias, res))
            out.append((alias, rtype, board, upstream, {}))
        for suffix, nelm in waveforms:
            alias = name(ini.get('general', 'pvPattern', fallback='{res}:LLRF:{row}'), res, suffix)
            upstream = board_pattern.format(board=board, cav=cav, suffix=suffix)
            out.append((alias, 'waveform', board, upstream, {'FTVL': 'DOUBLE', 'NELM': nelm.strip()}))
    if conf.has_section('aliases'):
        for alias, spec in conf.items('aliases'):
            parts = spec.split()
            if len(parts) != 2 or parts[0] not in RECORD_TYPES:
                problems.append('[aliases] %s: want "<record type> <board PV>"' % alias)
                continue
            rtype, upstream = parts
            board = upstream.split(':', 1)[0]
            extra = {'FTVL': 'DOUBLE', 'NELM': '4096'} if rtype == 'waveform' else {}
            out.append((alias, rtype, board, upstream, extra))
    names = [a for a, _, _, _, _ in out]
    dups = sorted(set(a for a in names if names.count(a) > 1))
    problems += ['alias defined twice: %s' % a for a in dups]
    ups = [u for _, _, _, u, _ in out]
    problems += ['board PV used by two aliases: %s' % u for u in sorted(set(u for u in ups if ups.count(u) > 1))]
    return protocol, out, problems


# The text of the gateway database: one DTYP "Gateway" record per alias,
# SCAN "I/O Intr" so it follows the board.
def gateway_db(protocol, entries, timeout, source):
    lines = ['# PARAS gateway database, generated by tools/gateway/make_gateway_db.py',
             '# from %s. Do not edit; change the configuration and regenerate.' % source,
             '# %d aliases (docs/GATEWAY.md)' % len(entries), '']
    for alias, rtype, _board, upstream, extra in entries:
        link = 'OUT' if rtype in OUTPUT_TYPES else 'INP'
        opt = ' timeout=%s' % timeout if rtype in OUTPUT_TYPES and timeout else ''
        lines.append('record(%s, "%s") {' % (rtype, alias))
        lines.append('    field(DTYP, "Gateway")')
        lines.append('    field(%s,  "@%s://%s%s")' % (link, protocol, upstream, opt))
        lines.append('    field(SCAN, "I/O Intr")')
        for k, v in extra.items():
            lines.append('    field(%s, "%s")' % (k, v))
        lines.append('}')
    return '\n'.join(lines) + '\n'


# A soft database per board with the board-side PVs, so the gateway can be
# tried without hardware.
def sim_db(board, entries):
    """Soft records for the board PVs the gateway expects on `board`."""
    lines = ['# Simulated board %s for the PARAS gateway (make_gateway_db.py --sim)' % board, '']
    for alias, rtype, b, upstream, extra in entries:
        if b != board:
            continue
        row = upstream.rsplit(':', 1)[-1]
        if rtype == 'bi':
            z, o = DIGITAL_IN.get(row, ('OFF', 'ON'))
            lines.append('record(bi, "%s") { field(ZNAM,"%s") field(ONAM,"%s") field(VAL,"1") field(PINI,"YES") }'
                         % (upstream, z, o))
        elif rtype == 'bo':
            z, o = OUT_STATES.get(row, ('OFF', 'ON'))
            lines.append('record(bo, "%s") { field(ZNAM,"%s") field(ONAM,"%s") field(VAL,"0") field(PINI,"YES") }'
                         % (upstream, z, o))
        elif rtype == 'ao':
            if row.startswith('PULSE'):
                lines.append('record(ao, "%s") { field(EGU,"us") field(PREC,"0") field(DRVL,"0") field(DRVH,"100000") '
                             'field(VAL,"%s") field(PINI,"YES") }' % (upstream, '100' if row.endswith('ON') else '2000'))
            else:
                lines.append('record(ao, "%s") { field(EGU,"deg") field(PREC,"2") field(DRVL,"-180") field(DRVH,"180") '
                             'field(LOPR,"-180") field(HOPR,"180") field(VAL,"0") field(PINI,"YES") }' % upstream)
        elif rtype == 'ai':
            setpoint = upstream + '_SET'
            if any(u == setpoint for _, _, _, u, _ in entries):
                lines.append('record(ai, "%s") { field(EGU,"deg") field(PREC,"2") field(INP,"%s CP") field(PINI,"YES") }'
                             % (upstream, setpoint))
            else:
                lines.append('record(ai, "%s") { field(EGU,"%s") field(PREC,"2") field(HOPR,"100") field(VAL,"0") '
                             'field(PINI,"YES") }' % (upstream, UNITS.get(row, '')))
        elif rtype == 'waveform':
            lines.append('record(waveform, "%s") { field(FTVL,"DOUBLE") field(NELM,"%s") field(PINI,"YES") }'
                         % (upstream, extra.get('NELM', '4096')))
        else:
            lines.append('record(%s, "%s") { field(PINI,"YES") }' % (rtype, upstream))
    return '\n'.join(lines) + '\n'


def main(argv):
    args = [a for a in argv if not a.startswith('--')]
    if len(args) < 2:
        sys.exit(__doc__)
    ini, conf = read_ini(args[0]), read_ini(args[1])
    protocol, entries, problems = build(ini, conf)
    for p in problems:
        sys.stderr.write('make_gateway_db: %s\n' % p)
    if problems:
        return 1
    if '--list' in argv:
        for alias, rtype, _b, upstream, _e in entries:
            print('%-28s %-9s %s://%s' % (alias, rtype, protocol, upstream))
        return 0
    timeout = conf.get('upstream', 'timeout', fallback='').strip()
    sys.stdout.write(gateway_db(protocol, entries, timeout,
                                '%s + %s' % (os.path.basename(args[0]), os.path.basename(args[1]))))
    if '--sim' in argv:
        i = argv.index('--sim')
        if i + 1 >= len(argv):
            sys.exit('--sim needs a directory')
        d = argv[i + 1]
        os.makedirs(d, exist_ok=True)
        for board in sorted(set(b for _, _, b, _, _ in entries)):
            with open(os.path.join(d, board + '.db'), 'w') as f:
                f.write(sim_db(board, entries))
        sys.stderr.write('make_gateway_db: %d aliases; board databases in %s\n' % (len(entries), d))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
