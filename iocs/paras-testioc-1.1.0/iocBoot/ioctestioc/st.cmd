#!../../bin/LINUX/testioc
# Start-up of the testioc IOC:  cd iocBoot/ioctestioc && ../../bin/LINUX/testioc st.cmd
# On a board image the same file runs as /paras/st.cmd (TOP=IOCBOOT=/paras).
< envPaths

# AXI DMA loopback (BZ10V2 Vivado design_2; README "AXI DMA"): uncomment one
# board file and the records. The design must be in BOOT.BIN (ZYNQMP_BIT in
# configure/CONFIG_SITE); a board file for PL hardware that is not there faults.
#halLoadBoard("$(IOCBOOT)/axidma.hal")          # BZ10V2 with design_2
#halLoadBoard("$(IOCBOOT)/axidma-sim.hal")      # PC: AXI DMA model
#dbLoadRecords("$(TOP)/db/axidma.db", "P=BZ10:DMA:,DRV=dma0")

dbLoadRecords("$(TOP)/db/testioc.db", "P=TEST:")
iocInit()
