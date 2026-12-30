#!../../bin/LINUX/simioc
# MultiKeyDemo (docs/ParasQt.md section 5): two SYS-9100 supplies with the
# record names of sys9100.db, prefixes STEERX and STEERY. Load this or
# iocsteerer, not both (same prefixes).
#   cd iocBoot/iocsys9100 && ../../bin/LINUX/simioc st.cmd
< envPaths
dbLoadRecords("$(TOP)/db/sys9100_soft.db", "USER=STEERX")
dbLoadRecords("$(TOP)/db/sys9100_soft.db", "USER=STEERY")
iocInit()
