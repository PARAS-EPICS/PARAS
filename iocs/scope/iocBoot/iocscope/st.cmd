#!../../bin/LINUX/scope
# Start-up of asyn's testAsynPortDriver, ported to PARAS. Compare with
# asyn's iocBoot/ioctestAsynPortDriver/st.cmd: same configure line, same records.
< envPaths

testAsynPortDriverConfigure("testAPD", 1000)

dbLoadRecords("$(TOP)/db/testAsynPortDriver.db","P=testAPD:,R=scope1:,PORT=testAPD,ADDR=0,TIMEOUT=1,NPOINTS=1000")
# asynRecord.db and asynSetTraceIOMask: no PARAS equivalent (see scopeApp/README.md)
iocInit()
