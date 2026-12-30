#!../../bin/LINUX/simioc
# SteererPanel (Apps/SteererPanel/steerer-soft.ini): an X/Y pair of Delta
# PSC232 supplies as soft records, prefixes STEERX and STEERY.
#   cd iocBoot/iocsteerer && ../../bin/LINUX/simioc st.cmd
< envPaths
dbLoadRecords("$(TOP)/db/delta_psc232_soft.db", "USER=STEERX")
dbLoadRecords("$(TOP)/db/delta_psc232_soft.db", "USER=STEERY")
iocInit()
