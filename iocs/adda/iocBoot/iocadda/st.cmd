#!../../bin/LINUX/adda
# Start-up of the adda IOC:  cd iocBoot/iocadda && ../../bin/LINUX/adda st.cmd
# On a board image the same file runs as /paras/st.cmd (TOP=IOCBOOT=/paras).
< envPaths

# The hardware: board.hal on the board (set by the image's env file),
# nohw.hal on a PC (the HAL sim backend runs the adda-sim model).
# Load it before the records: it creates driver adda0.
halLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")

dbLoadRecords("$(TOP)/db/adda.db", "P=adda:,DRV=adda0,NELM=256")
iocInit()
