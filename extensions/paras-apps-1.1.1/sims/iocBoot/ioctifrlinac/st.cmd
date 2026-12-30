#!../../bin/LINUX/simioc
# TIFRLinac: soft records for every PV of Apps/TIFRLinac/tifrlinac.ini.
#   cd iocBoot/ioctifrlinac && ../../bin/LINUX/simioc st.cmd
#   ../../../bin/TIFRLinac --config ../../../Apps/TIFRLinac/tifrlinac.ini
< envPaths
dbLoadRecords("$(TOP)/db/tifrlinac_sim.db")
iocInit()
