#!../../bin/LINUX/simioc
# RFControlOperator: one LLRF controller, prefix LLRF:CAV01:.
#   cd iocBoot/iocrfcontrol && ../../bin/LINUX/simioc st.cmd
< envPaths
dbLoadRecords("$(TOP)/db/llrf_controller_soft.db")
iocInit()
