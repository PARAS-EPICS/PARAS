# SPDX-License-Identifier: LicenseRef-PARAS
# llrfsimApp: soft IOC with four simulated LLRF boards behind the site's own
# records, to test LlrfControl.
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC = llrfsim
llrfsim_SRCS = llrfsimMain.cpp llrfSimDriver.cpp
DB = llrf_lehipa_pv.db llrf_lehipa_float.db llrfSimExtras.db

include $(TOP)/configure/RULES_APP
