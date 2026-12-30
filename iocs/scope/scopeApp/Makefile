# SPDX-License-Identifier: LicenseRef-PARAS
# scopeApp: asyn's testAsynPortDriver (the scope simulator) ported to PARAS.
# The driver sources are asyn's, under ./LICENSE.asyn.
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC = scope
scope_SRCS = scopeMain.cpp testAsynPortDriver.cpp
DB = testAsynPortDriver.db

include $(TOP)/configure/RULES_APP
