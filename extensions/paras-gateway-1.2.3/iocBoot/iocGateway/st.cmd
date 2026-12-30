#!../../bin/LINUX/gateway
# The PARAS gateway:  cd iocBoot/iocGateway && ../../bin/LINUX/gateway st.cmd
< envPaths

# Control-room side: Secure PVA (TLS 1.3, X.509), see the PARAS core's docs/SPVA.md.
epicsEnvSet("EPICS_PVAS_TLS_KEYCHAIN", "$(HOME)/.config/pva/1.4/server.p12")
#epicsEnvSet("EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE", "/etc/paras/gateway.pwd")

# Machine-network side: where the gateway's client finds the boards.
epicsEnvSet("EPICS_PVA_ADDR_LIST", "$(BOARD_ADDR_LIST=10.0.0.255)")
epicsEnvSet("EPICS_PVA_AUTO_ADDR_LIST", "NO")

dbLoadRecords("$(TOP)/db/tifr_gateway.db")
iocInit()
