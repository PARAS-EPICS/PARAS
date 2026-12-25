#!../../bin/LINUX/pulser
# Start-up of the pulser IOC (the ported asyn driver).
< envPaths

pulserConfigure("PULSER1", 10)
dbLoadRecords("$(TOP)/db/pulser.db", "P=TIM:PG1:,PORT=PULSER1")
iocInit()
