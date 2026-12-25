#!../../bin/LINUX/timing
# Start-up of the timing IOC:  cd iocBoot/ioctiming && ../../bin/LINUX/timing st.cmd
< envPaths

dbLoadRecords("$(TOP)/db/timing.db", "P=timing:")
iocInit()
