# SPDX-License-Identifier: LicenseRef-PARAS
# GatewayApp: the PARAS gateway IOC (README.md).
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC = gateway
gateway_SRCS = gatewayMain.cpp gatewayModule.cpp DevGateway.cpp

# The TIFR LINAC aliases, generated from the TIFRLinac station's own INI
# (paras-apps: PARAS_APPS in configure/CONFIG_SITE; PARAS 5.6.4 and earlier:
# the core's tools/ParasQt) and this project's configuration.
TIFRLINAC_INI ?= $(firstword $(wildcard $(PARAS_APPS)/Apps/TIFRLinac/tifrlinac.ini \
                     $(PARAS)/tools/ParasQt/Apps/TIFRLinac/tifrlinac.ini) \
                     $(PARAS_APPS)/Apps/TIFRLinac/tifrlinac.ini)
GATEWAY_CONF  ?= $(TOP)/tools/tifr_gateway.conf
DB = tifr_gateway.db
$(TIFRLINAC_INI):
	@echo "tifrlinac.ini not found: set PARAS_APPS (configure/CONFIG_SITE) to paras-apps, or TIFRLINAC_INI" >&2; exit 1
Db/tifr_gateway.db: $(TIFRLINAC_INI) $(GATEWAY_CONF) $(TOP)/tools/make_gateway_db.py
	@mkdir -p Db
	python3 $(TOP)/tools/make_gateway_db.py $(TIFRLINAC_INI) $(GATEWAY_CONF) > $@.tmp && mv $@.tmp $@

TESTS = $(TOP)/tests/gateway_test.py

include $(TOP)/configure/RULES_APP
