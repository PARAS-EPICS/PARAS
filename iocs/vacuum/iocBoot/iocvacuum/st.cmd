#!../../bin/LINUX/vacuum
# Start-up of the vacuum IOC:  cd iocBoot/iocvacuum && ../../bin/LINUX/vacuum st.cmd
< envPaths

dbLoadRecords("$(TOP)/db/vacuum.db", "P=vacuum:")
iocInit()
