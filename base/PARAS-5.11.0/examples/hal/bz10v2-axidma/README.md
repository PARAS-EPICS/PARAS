# AXI DMA loopback on the BZ10V2

The Vivado design_2 of the BZ10V2 (xczu7ev): `axi_dma_0` in simple mode with
its MM2S stream looped back through `axis_data_fifo_0` (1024 x 32 bit) into
S2MM; `mm2s_introut`/`s2mm_introut` on `pl_ps_irq0[0..1]` (GIC 121/122).
The driver is `axidma-loopback` (docs/HAL.md, section 5).

| file | |
|---|---|
| `board.hal` | the board: AXI-Lite at 0x80000000, interrupts 121/122 |
| `board-sim.hal` | the same device on the HAL sim backend (a PC) |
| `db/axidma.db` | records for every driver parameter; macros `P` (prefix), `DRV` (driver) |

PC:
```sh
paras-ioc -b board-sim.hal -m "P=BZ10:DMA:,DRV=dma0" db/axidma.db
paras-pvput BZ10:DMA:START 1
paras-pvget BZ10:DMA:TRANSFERS BZ10:DMA:DATA_ERRORS BZ10:DMA:STATUS
```

Board, from an App TOP (e.g. paras-testioc; docs/APPS.md "Board targets"):

```sh
cp db/axidma.db         <TOP>/testiocApp/Db/        # and DB += axidma.db in testiocApp/Makefile
cp board.hal            <TOP>/iocBoot/ioctestioc/
cp design_2_wrapper.bit <TOP>/hw/                   # from the Vivado/Vitis export of design_2
# configure/CONFIG_SITE:  ZYNQMP_BIT ?= hw/design_2_wrapper.bit
#                         ZYNQMP_FSBL ?= hw/fsbl.elf   (if design_2's PS setup differs from the vendor FSBL)
# iocBoot/ioctestioc/st.cmd, before iocInit():
#   halLoadBoard("$(IOCBOOT)/board.hal")
#   dbLoadRecords("$(TOP)/db/axidma.db", "P=BZ10:DMA:,DRV=dma0")
make TARGET=FREERTOS_ZYNQMP_BZ10V2     # -> bin/FREERTOS_ZYNQMP_BZ10V2/testioc.boot/BOOT.BIN
```
The same `st.cmd` runs on a PC with `board-sim.hal` copied as `board.hal`.

BOOT.BIN loads design_2_wrapper.bit before the IOC starts. Then:
`dbior driver` -> STATUS idle, faults 0; START -> IRQ_MM2S = IRQ_S2MM = 1,
DATA_ERRORS = 0; CONTINUOUS 1 with PERIOD_MS 0 for throughput.

Try the error paths on a PC with `sim.fault = corrupt`, `stall`, `decerr`
or `noirq` in board-sim.hal.
