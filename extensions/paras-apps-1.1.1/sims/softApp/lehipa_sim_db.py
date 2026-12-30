#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
Write lehipa_sim.db: soft records for every PV the LEHIPA console uses
(table pages, meters, sliders, LTS tab, vacuum graph), with the values and
state texts of the operator-console screenshot, so the GUI can be tried on a
PARAS (or EPICS) IOC without the hardware.

    python3 lehipa_sim_db.py [config-dir] > lehipa_sim.db

Readbacks follow their setpoints (INP ... CP); vacuum gauges wander a little.
"""
import configparser, os, re, sys

cfg = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', 'config')

def ini(path):
    cp = configparser.ConfigParser(interpolation=None, strict=False, comment_prefixes=('#', ';'))
    cp.optionxform = str
    cp.read(path)
    return cp

def unq(v):
    v = v.strip()
    return v[1:-1] if len(v) >= 2 and v[0] == v[-1] == '"' else v

def csv_rows(path):
    rows, started, count = [], False, None
    for line in open(path):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if line.startswith('%'):
            started = True
            continue
        if started and count is None:
            count = int(line.split(',')[0])
            continue
        if started and len(rows) < count:
            rows.append([f.strip() for f in line.split(',')])
    return rows

recs = {}          # name -> (type, fields)

def add(name, rtype, **f):
    if not name or name in recs:
        return
    recs[name] = (rtype, f)

# ---- values and state texts from the screenshot --------------------------------
AO = {  # setpoints: value, EGU, LOPR, HOPR
    'SIM1:Sol1_Current_AO': (67.0, 'A', 0, 200), 'SIM1:Sol2_Current_AO': (103.37, 'A', 0, 200),
    'SIM1:MSX1_Current_AO': (0.27, 'A', -1, 1), 'SIM1:MSY1_Current_AO': (0.003, 'A', -1, 1),
    'SIM1:MSX2_Current_AO': (0.001, 'A', -1, 1), 'SIM1:MSY2_Current_AO': (0.0, 'A', -1, 1),
    'SIM1:BMAG_Current_AO': (142.49, 'A', 0, 300),
    'ecr_coil1-set': (203.866, 'A', 0, 400), 'ecr_coil2-set': (357.704, 'A', 0, 500),
    'PMOD:HV_SET': (0.0, 'kV', 0, 10),
    'ECR:HV_6kv_Set_Value_APPLIED': (5.2, 'kV', 0, 6), 'ECR:HV_60kv_Set_Value_APPLIED': (50.0, 'kV', 0, 60),
    'ECR_MAGNETRON:MTron_Power_Level_Process_Val_AO': (450.0, 'W', 0, 1000),
    'ECR_MAGNETRON:MTron_Power_Level_Sig_AO': (4.5, 'V', 0, 10),
}
FOLLOW = {  # readback -> setpoint it follows
    'SIM1:Sol1_Current': 'SIM1:Sol1_Current_AO', 'SIM1:Sol2_Current': 'SIM1:Sol2_Current_AO',
    'SIM1:MSX1_Current': 'SIM1:MSX1_Current_AO', 'SIM1:MSY1_Current': 'SIM1:MSY1_Current_AO',
    'SIM1:MSX2_Current': 'SIM1:MSX2_Current_AO', 'SIM1:BMAG_Current': 'SIM1:BMAG_Current_AO',
    'ecr_coil1-i': 'ecr_coil1-set', 'ecr_coil2-i': 'ecr_coil2-set', 'PMOD:HV_RB': 'PMOD:HV_SET',
    'ECR:HV_6kv_Set_Value_RB': 'ECR:HV_6kv_Set_Value_APPLIED',
    'ECR:HV_60kv_Set_Value_RB': 'ECR:HV_60kv_Set_Value_APPLIED',
}
AI = {  # fixed readbacks: value, EGU
    'SIM1:MSY2_Current': (-9.5e-05, 'A'), 'SIM1:Sol1_Temp': (28.4, 'C'), 'SIM1:Sol2_Temp': (29.1, 'C'),
    'COOL:Water_Flow': (12.5, 'lpm'), 'COOL:RFL_Temp': (26.3, 'C'),
    'SIM1:AI0': (6.7, 'V'), 'SIM1:AI1': (10.3, 'V'), 'SIM1:AI2': (0.27, 'V'), 'SIM1:AI3': (0.003, 'V'),
    'SIM1:AI4': (0.001, 'V'), 'SIM1:AI5': (0.0, 'V'), 'SIM1:AI6': (14.2, 'V'),
}
VACUUM = {'VACUUM:LEBT_Vacuum_torr': 2.4e-6, 'VACUUM:RFQ_Vacuum_torr': 8.1e-7,
          'VACUUM:Coupler_Vacuum_torr': 1.6e-6, 'ECR_MAGNETRON:ECR_Vacuum_mbar': 3.2e-5}
BIN = {  # binary PVs: ZNAM, ONAM, VAL
    'SIM1:BO0B': ('PS OFF', 'PS ON', 1), 'SIM1:BO1B': ('PS OFF', 'PS ON', 1),
    'SIM1:BO2B': ('Off', 'On', 1), 'SIM1:BO3B': ('Off', 'On', 1),
    'SIM1:BO4B': ('Off', 'On', 1), 'SIM1:BO5B': ('Off', 'On', 1),
    'FC:Gain_0': ('zero', 'one', 0), 'FC:Gain_1': ('zero', 'one', 0),
    'FC:FC1_Gain': ('zero', 'one', 1), 'FC:FC1_InOut': ('OUT', 'IN', 0),
    'FC:FC2_Gain': ('zero', 'one', 1), 'FC:FC2_InOut': ('OUT', 'IN', 0),
    'FC:FC3_Gain': ('zero', 'one', 0),
    'LTS:LTS_On_Off': ('Off', 'On', 1), 'LTS:LTS_On_Off_RB': ('LTS Off', 'LTS On', 1),
    'LTS:LTS_Reset': ('Normal', 'Reset', 1),
    'PMOD:HV_Status': ('HV Off', 'HV On', 0), 'PMOD:HV_On_Off': ('HV Off', 'HV On', 0),
    'PMOD:Local_Remote': ('Local', 'Remote', 0),
}
LTS = {  # LTS readbacks: value, EGU (the _SET setpoints are made from these)
    'LTS:Rep_Rate_Time': (1.0, 'Sec'), 'LTS:HVPS_Frequency': (50.0, 'Hz'),
    'LTS:Ch1_On_Time_SB_Val_msec': (0.005, 'ms'),
    'LTS:Ch2_On_Time_SB_Val_msec': (0.05, 'ms'), 'LTS:Ch2_Delay_SB_Val_msec': (3.45, 'ms'),
    'LTS:Ch3_On_Time_SB_Val_msec': (1.0, 'ms'), 'LTS:Ch3_Delay_SB_Val_msec': (2.5, 'ms'),
    'LTS:Ch4_On_Time_SB_Val_msec': (2.0, 'ms'), 'LTS:Ch4_Delay_SB_Val_msec': (1.2, 'ms'),
}

def setpoint(pv):
    v, egu, lo, hi = AO.get(pv, (0.0, '', 0, 100))
    add(pv, 'ao', VAL=v, EGU=egu, PREC=3, LOPR=lo, HOPR=hi, DRVL=lo, DRVH=hi, PINI='YES')

def readback(pv):
    if pv in FOLLOW:
        sp = FOLLOW[pv]
        setpoint(sp)
        _, egu, lo, hi = AO.get(sp, (0, '', 0, 100))
        add(pv, 'ai', INP='%s CP' % sp, EGU=egu, PREC=3, LOPR=lo, HOPR=hi)
    elif pv in VACUUM:
        base = VACUUM[pv]
        unit = 'mbar' if pv.endswith('mbar') else 'Torr'
        add(pv, 'calc', SCAN='1 second', CALC='%g*(1+0.2*(RNDM-0.5))' % base, EGU=unit, PREC=2,
            LOPR=1e-8, HOPR=1e-2)
    elif pv in LTS:
        v, egu = LTS[pv]
        add(pv + '_SET', 'ao', VAL=v, EGU=egu, PREC=3, PINI='YES', DRVL=0, DRVH=10000)
        add(pv, 'ai', INP='%s_SET CP' % pv, EGU=egu, PREC=3)
    else:
        v, egu = AI.get(pv, (0.0, ''))
        add(pv, 'ai', VAL=v, EGU=egu, PREC=3, PINI='YES')

def binary(pv, out):
    z, o, v = BIN.get(pv, ('Off', 'On', 0))
    add(pv, 'bo' if out else 'bi', ZNAM=z, ONAM=o, VAL=v, PINI='YES')

# ---- table pages -------------------------------------------------------------------
tdb = ini(os.path.join(cfg, 'Database', 'TableDataBase.ini'))
key = re.compile(r'TABLE_(\d+)_ROW_(\d+)_COL_(\d+)$')
for k, v in tdb.items('General'):
    m = key.match(k)
    if not m:
        continue
    col, pv = int(m.group(3)), unq(v)
    if col == 0 or not pv:
        continue
    if col in (1, 2):
        if pv in LTS: readback(pv)
        else: setpoint(pv)
    elif col in (3, 4, 5): readback(pv)
    elif col in (6, 7, 8): binary(pv, False)
    elif col in (9, 10, 11): binary(pv, True)

# ---- meters, sliders, LTS tab, vacuum graph -------------------------------------------
for r in csv_rows(os.path.join(cfg, 'Ai Channel Settings.csv')):
    readback(r[1]); readback(r[2])
for r in csv_rows(os.path.join(cfg, 'Ao Channel Settings.csv')):
    readback(r[1]) if r[1] in FOLLOW or r[1] in AI or r[1] in VACUUM else setpoint(r[1])
    setpoint(r[2])
st = ini(os.path.join(cfg, 'Settings.ini'))
for k, v in st.items('General'):
    if re.match(r'LTS_ROW_\d+_COL_\d+_RB$', k) and v.strip():
        readback(unq(v))
vac = ini(os.path.join(cfg, 'Database', 'VacuumSettings.ini'))
for s in vac.sections():
    if s.startswith('Gauge_') and vac.get(s, 'Pv', fallback='').strip():
        readback(vac.get(s, 'Pv').strip())

def fmt(val):
    return ('%g' % val) if isinstance(val, float) else str(val)

print('# LEHIPA console simulation database: %d records (lehipa_sim_db.py)' % len(recs))
for name, (rtype, f) in recs.items():
    body = ' '.join('field(%s,"%s")' % (k, fmt(v)) for k, v in f.items())
    print('record(%s, "%s") { %s }' % (rtype, name, body))
