#!../../bin/LINUX/llrf
# Start-up of the llrf IOC.
#   PC:    cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd      (sim board)
#   board: the image runs /paras/st.cmd with IOCBOOT=/paras       (BOARD=llrf.hal)
< envPaths

# The board file: devices, and the driver they create (llrf0).
# Default: the sim board on the PC; the image's env file sets BOARD=llrf.hal.
halLoadBoard("$(IOCBOOT)/$(BOARD=llrf-sim.hal)")

dbLoadRecords("$(TOP)/db/$(DB=llrf.db)", "P=LLRF:,R=CAV1:,DRV=llrf0")
iocInit()
