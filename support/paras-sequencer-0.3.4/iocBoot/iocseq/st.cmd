#!../../bin/LINUX/seqApp
# seqApp start-up (README.md): one seqLoad per machine, before iocInit.
#   cd iocBoot/iocseq && ../../bin/LINUX/seqApp st.cmd
epicsEnvSet("TOP", "../..")
epicsEnvSet("SEQ", "RM:")

# Secure PVA. As a server, for the consoles that command the machines:
#epicsEnvSet("EPICS_PVAS_TLS_KEYCHAIN", "/etc/paras/seqapp.p12")
# As a client, to the subsystem IOCs (the same identity, or its own):
#epicsEnvSet("EPICS_PVA_TLS_KEYCHAIN", "/etc/paras/seqapp.p12")
# Where the subsystem IOCs answer searches (else the broadcast address):
#epicsEnvSet("EPICS_PVA_ADDR_LIST", "192.168.1.255")

# The operational machine: status RM:OP:
seqLoad("$(TOP)/seq/linac-op.json", "SEQ=$(SEQ),MPS=MPS:,RF=RF:,BEAM=BEAM:,NCAV=3")

# One cavity machine per resonator, in beam order: status RM:CAV:<R>.
seqLoad("$(TOP)/seq/cav.json", "SEQ=$(SEQ),R=SB:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=$(SEQ),R=M1R1:")
seqLoad("$(TOP)/seq/cav.json", "SEQ=$(SEQ),R=M1R2:")

# Run control: RM:RUN:*, RM:QUEUE:*; runs LINAC-<date>-NN; sequences from seq/
seqRunSetup("$(SEQ)", "LINAC", "$(TOP)/seq")

iocInit()
seqShow
