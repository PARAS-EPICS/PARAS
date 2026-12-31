#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
# Check the running scope IOC: PARAS=<base> python3 check_scope.py (Python 3.6+).
import subprocess, time, sys
import os; B=os.environ.get('PARAS','/opt/paras')+'/bin/LINUX/'; P='testAPD:scope1:'
ok=True
# run: a program's output as text. put/get: paras-pvput / paras-pvget on a
# PV of the scope (prefix P). paras-pvget prints "NAME TIME TIME VALUE",
# so get(n)[3] is the value; for a waveform [3] is the count and the
# points follow.
def run(*a): return subprocess.run(list(a),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,universal_newlines=True).stdout
def put(n,v): run(B+'paras-pvput',P+n,str(v))
def get(n): return run(B+'paras-pvget',P+n).split()
def num(n): return float(get(n)[3])
def check(name,cond,detail):
    global ok; ok&=cond; print(('PASS ' if cond else 'FAIL ')+name+': '+detail)
def wave():
    w=get('Waveform_RBV'); return [float(x) for x in w[4:4+int(w[3])]]
# 1. waveform: 10 ms across 10 div at 1 kHz = 10 cycles; centre 5 div
w=wave()
up=sum(1 for a,b in zip(w,w[1:]) if a<5<=b)
check('waveform shape',len(w)==1000 and 9<=up<=11,'%d points, %d rising crossings of the centre line (10 cycles expected)'%(len(w),up))
check('scaling',3.5<max(w)<8 and 2<min(w)<6.5 and abs(max(w)-7.1)<0.3,'max %.2f min %.2f div (1 V at 0.5 V/div => 5+-2)'%(max(w),min(w)))
# 2. update rate from timestamps of mean value via monitor
p=subprocess.Popen([B+'paras-pvmonitor',P+'MeanValue_RBV'],stdout=subprocess.PIPE,universal_newlines=True)
time.sleep(3); p.terminate(); n=len([l for l in p.stdout.read().splitlines() if 'MeanValue' in l])
check('update rate 0.1 s',22<=n<=33,'%d updates in 3 s'%n)
# 3. clamp
put('UpdateTime',0.001); time.sleep(0.5)
check('UpdateTime clamp',abs(num('UpdateTime_RBV')-0.02)<1e-9,'0.001 written, read back %g'%num('UpdateTime_RBV'))
put('UpdateTime',0.1)
# 4. noise
put('NoiseAmplitude',1.0); time.sleep(0.6)
mx=num('MaxValue_RBV'); check('noise 1.0',1.3<mx<=1.5,'max %.3f (1 V + up to 0.5)'%mx)
put('NoiseAmplitude',0.0); time.sleep(0.6)
mx=num('MaxValue_RBV'); check('noise 0',abs(mx-1.0)<0.01,'max %.4f'%mx)
# 5. offset and trigger delay move the trace
put('VoltOffset',1.0); time.sleep(0.6); w=wave()
check('VoltOffset 1 V',abs(sum(w)/len(w)-7.0)<0.05,'mean %.3f div (5 + 1 V/0.5)'%(sum(w)/len(w)))
put('VoltOffset',0); put('TriggerDelay',0.00025); time.sleep(0.6); w=wave()
check('TriggerDelay 0.25 ms',abs(w[0]-7.0)<0.05,'first point %.3f div (sin 90 deg = +1 V)'%w[0])
put('TriggerDelay',0)
# 6. stop
put('Run',0); time.sleep(0.5); t1=get('MeanValue_RBV')[2]; time.sleep(1); t2=get('MeanValue_RBV')[2]
check('Run 0 stops',t1==t2,'timestamp stays %s'%t2)
put('Run',1); time.sleep(0.5); t3=get('MeanValue_RBV')[2]
check('Run 1 restarts',t3!=t2,'timestamp now %s'%t3)
# 7. read-only rejected
r=run(B+'paras-pvput',P+'MaxPoints_RBV','5')
check('readback not writable','5' not in get('MaxPoints_RBV')[3],'MaxPoints_RBV = %s'%get('MaxPoints_RBV')[3])
print('ALL PASS' if ok else 'SOME FAIL'); sys.exit(0 if ok else 1)
