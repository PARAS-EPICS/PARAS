# SPDX-License-Identifier: LicenseRef-PARAS
# softApp: simioc, the records-only soft IOC, and the databases of the
# simulators that need no device simulation. tifrlinac_sim.db and
# lehipa_sim.db are generated from the GUIs' own configuration in ../../Apps,
# so they always match it.
TOP = ..
include $(TOP)/configure/CONFIG

PROD_IOC = simioc
simioc_SRCS = simiocMain.cpp

DB = tifrlinac_sim.db lehipa_sim.db llrf_controller_soft.db \
     delta_psc232_soft.db sys9100_soft.db runmanager_board.db runmanager_machine.db

include $(TOP)/configure/RULES_APP

APPS_TOP := $(abspath $(TOP)/..)
Db/tifrlinac_sim.db: $(APPS_TOP)/Apps/TIFRLinac/tifrlinac.ini tifrlinac_sim_db.py
	@python3 tifrlinac_sim_db.py $< > $@.tmp && mv $@.tmp $@ && echo " $@ from Apps/TIFRLinac/tifrlinac.ini"
# (file names with spaces in Apps/LEHIPA/config: find, not wildcard)
LEHIPA_CHANGED := $(shell [ -f Db/lehipa_sim.db ] && find "$(APPS_TOP)/Apps/LEHIPA/config" -type f -newer Db/lehipa_sim.db | head -1 || echo missing)
Db/lehipa_sim.db: lehipa_sim_db.py $(if $(LEHIPA_CHANGED),sims-force)
	@python3 lehipa_sim_db.py $(APPS_TOP)/Apps/LEHIPA/config > $@.tmp && mv $@.tmp $@ && echo " $@ from Apps/LEHIPA/config"
.PHONY: sims-force
sims-force:
