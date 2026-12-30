#!../../bin/LINUX/bpm
# Start-up of the bpm IOC:  cd iocBoot/iocbpm && ../../bin/LINUX/bpm st.cmd
< envPaths

dbLoadDatabase("$(TOP)/dbd/bpmSupport.dbd")
bpm_registerRecordDeviceDriver(pdbbase)

# Two BPMs from simulated electronics, one fed by soft records
dbLoadRecords("$(TOP)/db/bpm.db",     "P=LINAC:BPM01,RATE=10")
dbLoadRecords("$(TOP)/db/bpm.db",     "P=LINAC:BPM02,RATE=10")
dbLoadRecords("$(TOP)/db/bpmSoft.db", "P=LINAC:BPM90")
iocInit()
