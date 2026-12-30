# seqApp for the console demo:  cd sims/iocBoot/iocrunmanager && $PSEQ/bin/LINUX/seqApp seqapp.cmd
# (PSEQ = your paras-sequencer TOP, 0.3.0 or later)
epicsEnvSet("SEQ", "RM:")
seqLoad("$(PSEQ)/seq/linac-op.json", "SEQ=$(SEQ),MPS=MPS:,RF=RF:,BEAM=BEAM:,NCAV=3")
seqLoad("$(PSEQ)/seq/cav.json", "SEQ=$(SEQ),R=SB:")
seqLoad("$(PSEQ)/seq/cav.json", "SEQ=$(SEQ),R=M1R1:")
seqLoad("$(PSEQ)/seq/cav.json", "SEQ=$(SEQ),R=M1R2:")
# Run control: RM:RUN:*, RM:QUEUE:*; runs LINAC-<date>-NN; sequences from seq/
seqRunSetup("$(SEQ)", "LINAC", "$(PSEQ)/seq")
iocInit()
seqShow
