#!../../bin/LINUX/_APPNAME_
# Start-up of the _APPNAME_ IOC:  cd iocBoot/ioc_APPNAME_ && ../../bin/LINUX/_APPNAME_ st.cmd
< envPaths

dbLoadDatabase("$(TOP)/dbd/_APPNAME_Support.dbd")
_APPNAME__registerRecordDeviceDriver(pdbbase)
dbLoadRecords("$(TOP)/db/_APPNAME_.db", "P=_APPNAME_:,DEV=dev1")
iocInit()
