#!../../bin/LINUX/_APPNAME_
# Start-up of the _APPNAME_ IOC:  cd iocBoot/ioc_APPNAME_ && ../../bin/LINUX/_APPNAME_ st.cmd
# On a board image the same file runs as /paras/st.cmd (TOP=IOCBOOT=/paras).
< envPaths

# The hardware: board.hal on the board (set by the image's env file),
# nohw.hal on a PC (the HAL sim backend runs the _APPNAME_-sim model).
# Load it before the records: it creates driver _APPNAME_0.
halLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")

dbLoadRecords("$(TOP)/db/_APPNAME_.db", "P=_APPNAME_:,DRV=_APPNAME_0,NELM=256")
iocInit()
