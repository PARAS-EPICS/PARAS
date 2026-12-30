# bpm: a custom record type and device support for PARAS

A four-button beam position monitor as a new record type, `bpm`, with two
device supports:

| DTYP           | Source                                              |
|----------------|-----------------------------------------------------|
| `Soft Channel` | A, B, C, D written by other records' output links   |
| `BPM Sim`      | simulated BPM electronics with their own clock (I/O Intr) |

    bpmApp/src/BpmRecordSupport.*   record type: PV structure + processing
    bpmApp/src/DevBpmSoft.*         device support "Soft Channel"
    bpmApp/src/DevBpmSim.*          device support "BPM Sim"
    bpmApp/src/bpmModule.cpp        registers all three
    bpmApp/src/bpmSupport.dbd       device(bpm, CONSTANT, ..., "DTYP")
    bpmApp/Db/bpm.db, bpmSoft.db    one BPM each (macro P)
    iocBoot/iocbpm/st.cmd           two simulated BPMs and one soft BPM
    test/bpm-test.sh                22 checks over PVA and CA

Build and run (Linux):

    make
    cd iocBoot/iocbpm && ../../bin/LINUX/bpm st.cmd
    sh test/bpm-test.sh          # in another terminal, PARAS tools on PATH

See the guide "Custom record and device support: a BPM example".
