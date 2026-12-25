#!../../bin/LINUX/simioc
# LEHIPA console: soft records for every PV of Apps/LEHIPA/config.
#   cd iocBoot/ioclehipa && ../../bin/LINUX/simioc st.cmd
< envPaths
dbLoadRecords("$(TOP)/db/lehipa_sim.db")
iocInit()
