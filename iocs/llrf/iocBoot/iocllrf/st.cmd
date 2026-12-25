#!../../bin/LINUX/llrf
# Start-up of the llrf IOC:  cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd
< envPaths

dbLoadRecords("$(TOP)/db/llrf.db", "P=llrf:")
iocInit()
