# SPDX-License-Identifier: LicenseRef-PARAS
# DmaTutorialApp: DMA frames with an interrupt, into a CAM (ndarray) record.
#
#   make     lib/<OS>/libDmaTutorialSupport.a (DTYP "Kernel DMA"),
#            dbd/DmaTutorialSupport.dbd, db/dma_tutorial*.db, bin/<OS>/DmaTutorial
#
# The Linux kernel module is in kernel/ (GPL-2.0, built with the kernel's
# own build system: make -C kernel). The IOC itself is PARAS-licensed.
TOP = ..
include $(TOP)/configure/CONFIG

LIBRARY = DmaTutorialSupport
DmaTutorialSupport_SRCS = DmaSource.cpp DevDmaKernel.cpp DmaTutorialModule.cpp

DBD = DmaTutorialSupport.dbd
DB  = dma_tutorial.db dma_tutorial_8bit.db

PROD_IOC = DmaTutorial
DmaTutorial_SRCS = DmaTutorialMain.cpp
DmaTutorial_LIBS = DmaTutorialSupport paras-server paras-client paras-core

include $(TOP)/configure/RULES_APP
