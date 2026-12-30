# support/

Modules IOCs build on (as EPICS `support/`): `paras-sequencer-<version>`, the
`bpm` example (a record type of its own with two device supports, used by
`iocs/orbit-ioc`), and your own driver / record-support TOPs, e.g.

    python3 ../base/current/tools/makeApp.py -t driver llrf llrfSupport     # driver App + test
    python3 ../base/current/tools/makeApp.py -t app adc adcSupport          # record/device support App

An IOC uses a module by naming it in its own configure/RELEASE (in version
control, so CI has it too; RELEASE.local is for site overrides only):

    LLRF_SUPPORT = $(PARAS_SITE)/support/llrfSupport
    SEQ          = $(PSEQ)
    BPM          = $(TOP)/../../support/bpm

Build a module (for every target its IOCs use) before the IOCs; `tools/ci.sh`
builds every TOP here before `iocs/`.
