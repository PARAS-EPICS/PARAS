# SPDX-License-Identifier: GPL-2.0
# Out-of-tree build of the parasdma tutorial DMA module.
#   make            build parasdma.ko for the running kernel
#   make KDIR=...   build against another kernel tree (e.g. for the board)
#   make clean
ifneq ($(KERNELRELEASE),)
obj-m := parasdma.o
else
KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
endif
