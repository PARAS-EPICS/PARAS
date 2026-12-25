#!../../bin/LINUX/simioc
# RunManager demo machine: three simulated cavities (SB, M1R1, M1R2) and the
# machine records. The sequences run in paras-sequencer's seqApp beside it,
# on its own ports (Apps/RunManager/README.md):
#   1. EPICS_PVA_SERVER_PORT=5075 EPICS_PVA_BROADCAST_PORT=5076 ../../bin/LINUX/simioc st.cmd
#   2. EPICS_PVA_SERVER_PORT=5095 EPICS_PVA_BROADCAST_PORT=5096 EPICS_PVA_ADDR_LIST=127.0.0.1:5076 \
#      EPICS_PVA_AUTO_ADDR_LIST=NO PSEQ=<paras-sequencer> $PSEQ/bin/LINUX/seqApp seqapp.cmd
#   3. EPICS_PVA_ADDR_LIST=127.0.0.1:5096 EPICS_PVA_AUTO_ADDR_LIST=NO \
#      ../../../bin/RunManager --config ../../../Apps/RunManager/runmanager-demo.ini
< envPaths
dbLoadRecords("$(TOP)/db/runmanager_board.db", "R=SB:")
dbLoadRecords("$(TOP)/db/runmanager_board.db", "R=M1R1:")
dbLoadRecords("$(TOP)/db/runmanager_board.db", "R=M1R2:")
dbLoadRecords("$(TOP)/db/runmanager_machine.db")
iocInit()
