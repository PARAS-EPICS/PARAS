#!../../bin/LINUX/DmaTutorial
# DMA tutorial. With the kernel module loaded (make -C DmaTutorialApp/kernel &&
# sudo insmod DmaTutorialApp/kernel/parasdma.ko) use INP=/dev/parasdma; without
# it, INP=sim (or sim:20 for 50 frames/s).
#   cd iocBoot/iocDmaTutorial && ../../bin/LINUX/DmaTutorial st.cmd
< envPaths

dbLoadDatabase("$(TOP)/dbd/DmaTutorialSupport.dbd")
DmaTutorial_registerRecordDeviceDriver(pdbbase)
dbLoadRecords("$(TOP)/db/dma_tutorial.db", "INP=/dev/parasdma")
iocInit()
