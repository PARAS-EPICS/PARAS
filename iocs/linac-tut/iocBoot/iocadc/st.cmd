#!../../bin/LINUX/adc
# Start-up of the adc IOC:  cd iocBoot/iocadc && ../../bin/LINUX/adc st.cmd
# On a board image the same file runs as /paras/st.cmd (TOP=IOCBOOT=/paras).
< envPaths

# The hardware: board.hal on the board (set by the image's env file),
# nohw.hal on a PC (the HAL sim backend runs the adc-sim model).
# Load it before the records: it creates driver adc0.
halLoadBoard("$(IOCBOOT)/$(BOARD=nohw.hal)")

dbLoadRecords("$(TOP)/db/adc.db", "P=adc:,DRV=adc0,NELM=256")
iocInit()
