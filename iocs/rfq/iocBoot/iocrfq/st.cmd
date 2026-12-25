#!../../bin/LINUX/rfq
# Start-up of the rfq IOC:  cd iocBoot/iocrfq && ../../bin/LINUX/rfq st.cmd
< envPaths

dbLoadRecords("$(TOP)/db/rfq.db", "P=rfq:")
iocInit()
