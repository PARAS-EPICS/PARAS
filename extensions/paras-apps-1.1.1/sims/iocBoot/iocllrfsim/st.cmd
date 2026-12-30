#!../../bin/LINUX/llrfsim
# Soft IOC: four simulated LLRF boards behind the site records
# (llrf_lehipa_pv.db, llrf_lehipa_float.db), for the LlrfControl GUI.
#   cd iocBoot/iocllrfsim && ../../bin/LINUX/llrfsim st.cmd
# Prefixes P,R as in LlrfControl's config/llrfcontrol.ini [cavities]:
# 2:BUNCHER: is from the CSS screen; the other three are placeholders.
< envPaths

# llrfSimConfigure(port, forward power kW at amplitude 1.0,
#                  output rotator setting that closes the loop (deg), loaded Q)
llrfSimConfigure("RFQ",   15000, -40, 6000)
llrfSimConfigure("SB",      800, -75, 17000)
llrfSimConfigure("DTL12", 12000,  20, 22000)
llrfSimConfigure("DTL34", 12000, 110, 22000)

dbLoadRecords("$(TOP)/db/llrf_lehipa_pv.db",    "P=1:,R=RFQ:,PORT=RFQ,ADDR=1,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrf_lehipa_float.db", "P=1:,R=RFQ:,PORT=RFQ,ADDR=1,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrfSimExtras.db",     "P=1:,R=RFQ:,PORT=RFQ")
dbLoadRecords("$(TOP)/db/llrf_lehipa_pv.db",    "P=2:,R=BUNCHER:,PORT=SB,ADDR=2,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrf_lehipa_float.db", "P=2:,R=BUNCHER:,PORT=SB,ADDR=2,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrfSimExtras.db",     "P=2:,R=BUNCHER:,PORT=SB")
dbLoadRecords("$(TOP)/db/llrf_lehipa_pv.db",    "P=3:,R=DTL12:,PORT=DTL12,ADDR=3,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrf_lehipa_float.db", "P=3:,R=DTL12:,PORT=DTL12,ADDR=3,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrfSimExtras.db",     "P=3:,R=DTL12:,PORT=DTL12")
dbLoadRecords("$(TOP)/db/llrf_lehipa_pv.db",    "P=4:,R=DTL34:,PORT=DTL34,ADDR=4,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrf_lehipa_float.db", "P=4:,R=DTL34:,PORT=DTL34,ADDR=4,TIMEOUT=1")
dbLoadRecords("$(TOP)/db/llrfSimExtras.db",     "P=4:,R=DTL34:,PORT=DTL34")
iocInit()
