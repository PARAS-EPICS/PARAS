#!../../bin/LINUX/psu
# Start-up of the psu IOC:  cd iocBoot/iocpsu && ../../bin/LINUX/psu st.cmd
< envPaths

dbLoadDatabase("$(TOP)/dbd/psuSupport.dbd")
psu_registerRecordDeviceDriver(pdbbase)
dbLoadRecords("$(TOP)/db/psu.db", "P=psu:,DEV=dev1")
iocInit()
