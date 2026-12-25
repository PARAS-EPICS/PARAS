# support/

Modules IOCs build on (as EPICS `support/`): `paras-sequencer-0.3.4`, and your own
driver / record-support TOPs, e.g.

    python3 ../base/current/tools/makeApp.py -t driver llrf llrfSupport     # driver App + test
    python3 ../base/current/tools/makeApp.py -t app adc adcSupport          # record/device support App

An IOC uses a module by naming it in its own configure/RELEASE:

    LLRF_SUPPORT = $(PARAS_SITE)/support/llrfSupport
    SEQ          = $(PSEQ)

Build a module (for every target its IOCs use) before the IOCs.
