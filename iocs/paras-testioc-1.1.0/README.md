<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-testioc

A small PARAS IOC TOP for checking a build end to end, on the host, in QEMU
and on the BZ10V2 and ZCU216 boards. It is what `tools/makeApp.py -t ioc`
makes, with a few test records:

| PV | Record | |
|---|---|---|
| `TEST:HEARTBEAT` | calc | counts once a second |
| `TEST:AO` / `TEST:AI` | ao / ai | setpoint and its read-back (1 s) |
| `TEST:LONGOUT` / `TEST:LONGIN` | longout / longin | the same for an integer |

## Where it goes

In a PARAS site, under `iocs/`: it reads the site's `RELEASE.site` (written by
`./setup.sh`) for PARAS base and paras-thirdparty. Elsewhere, name them in
`configure/RELEASE.local`:

    paras-site/base/current/                   PARAS base
    paras-site/thirdparty/paras-thirdparty-<v>/
    paras-site/iocs/paras-testioc-1.1.0/

The TOP points at base; `make` here builds base for the target as well
(component preset in `configure/CONFIG_SITE`: CA + PVA + Secure PVA).

## Host

    make
    cd iocBoot/ioctestioc && ../../bin/LINUX/testioc st.cmd

Since PARAS 5.11.0 a record that was never processed shows `UDF INVALID`, as
in EPICS: `TEST:AO` and `TEST:LONGOUT` do until their first put (or give them
`PINI YES` in your copy of the .db).
    paras-pvput TEST:AO 2.5 ; paras-pvget TEST:AI ; paras-caget TEST:LONGIN

## QEMU (FreeRTOS, xlnx-zcu102)

    make OS=FREERTOS BOARD=QEMU                 # platform + base + bin/FREERTOS_ZYNQMP/testioc
    EPICS=1 HOST_PVA_UDP=15076 HOST_CA_UDP=15064 make run-qemu OS=FREERTOS BOARD=QEMU IOC=testioc
    EPICS_PVA_NAME_SERVERS=127.0.0.1:5075 pvxget TEST:AI

## Board

    make OS=FREERTOS BOARD=BZ10V2               # or BOARD=ZCU216
    # -> bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/BOOT.BIN  (copy to the SD card, FAT32)
    #    bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/notices/  (give it with the image)

## AXI DMA (BZ10V2 design_2)

`axidma.db` (PARAS `examples/hal/bz10v2-axidma`) is installed; `st.cmd` has
the lines to enable it, commented out.

PC (AXI DMA model): uncomment `halLoadBoard("$(IOCBOOT)/axidma-sim.hal")` and
the `dbLoadRecords` line, then

    make && cd iocBoot/ioctestioc && ../../bin/LINUX/testioc st.cmd
    paras-pvput BZ10:DMA:LENGTH 1024 ; paras-pvput BZ10:DMA:START 1
    paras-pvget BZ10:DMA:TRANSFERS BZ10:DMA:DATA_ERRORS BZ10:DMA:IRQ_S2MM BZ10:DMA:MBPS

Board: copy the design's bitstream (and, if its PS setup differs from the
vendor one, the FSBL built from its Vitis export) into `hw/`, then in
`configure/CONFIG_SITE`

    ZYNQMP_BIT  ?= hw/design_2_wrapper.bit
    ZYNQMP_FSBL ?= hw/fsbl.elf          # optional

uncomment `halLoadBoard("$(IOCBOOT)/axidma.hal")` and the `dbLoadRecords`
line, and `make OS=FREERTOS BOARD=BZ10V2`. The build prints the bitstream
it put into BOOT.BIN. On the UART: `dbior driver` (STATUS idle, faults 0).

## Secure PVA

Put the IOC's identity in `iocBoot/ioctestioc/id/` (`key.pem`, `cert.pem`,
`ca.pem`; key not encrypted) and, if needed, `iocBoot/ioctestioc/env`
(`EPICS_PVAS_TLS_PORT=...`). Both go into the image; `.gitignore` keeps
the identity out of version control. Keep images that carry a key private.
On a board choose the entropy source: `make OS=FREERTOS BOARD=BZ10V2 ZYNQMP_ENTROPY=trng
ZYNQMP_TRNG_BASE=0x...` (default `none`; QEMU uses `jitter-test`).

Licence: PARAS licence (`LICENSE`, `COPYRIGHT`).
