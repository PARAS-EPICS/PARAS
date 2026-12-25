# SPDX-License-Identifier: LicenseRef-PARAS
# IrqTutorialApp: the interrupt-driven record tutorial.
#
#   make     lib/<OS>/libIrqTutorialSupport.a (record type irqin, DTYP "Kernel IRQ"),
#            dbd/IrqTutorialSupport.dbd, db/irq_tutorial.db, bin/<OS>/IrqTutorial
#
# The Linux kernel module is in kernel/ (GPL-2.0, built with the kernel's
# own build system: make -C kernel). The IOC itself is PARAS-licensed.
TOP = ..
include $(TOP)/configure/CONFIG

LIBRARY = IrqTutorialSupport
IrqTutorialSupport_SRCS = IrqInRecordSupport.cpp DevIrqKernel.cpp IrqTutorialModule.cpp

DBD = IrqTutorialSupport.dbd
DB  = irq_tutorial.db

PROD_IOC = IrqTutorial
IrqTutorial_SRCS = IrqTutorialMain.cpp
IrqTutorial_LIBS = IrqTutorialSupport paras-server paras-client paras-core

# make test: both tutorials end to end, without kernel modules
TESTS = $(TOP)/tests/tutorials_test.py

include $(TOP)/configure/RULES_APP
