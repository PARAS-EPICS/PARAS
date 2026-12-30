#!../../bin/LINUX/orbit
< envPaths

dbLoadDatabase("$(BPM)/dbd/bpmSupport.dbd")
orbit_registerRecordDeviceDriver(pdbbase)

dbLoadRecords("$(BPM)/db/bpm.db", "P=LINAC:BPM01")
dbLoadRecords("$(BPM)/db/bpm.db", "P=LINAC:BPM02")
dbLoadRecords("$(TOP)/db/orbit.db")
iocInit()
