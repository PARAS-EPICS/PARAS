#!../../bin/LINUX/IrqTutorial
# Interrupt-driven record tutorial. Load the kernel module first
# (make -C IrqTutorialApp/kernel && sudo insmod IrqTutorialApp/kernel/parasirq.ko),
# or run IrqTutorialApp/tools/fake_parasirq.py and set INP to "@/tmp/parasirq".
#   cd iocBoot/iocIrqTutorial && ../../bin/LINUX/IrqTutorial st.cmd
< envPaths

dbLoadDatabase("$(TOP)/dbd/IrqTutorialSupport.dbd")
IrqTutorial_registerRecordDeviceDriver(pdbbase)
dbLoadRecords("$(TOP)/db/irq_tutorial.db", "INP=/dev/parasirq")
iocInit()
