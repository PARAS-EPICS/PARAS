# ZCU216 + CLK104: LLRF clock driver (`llrf-clock`)

| file | |
|---|---|
| `board.hal` | the ZCU216 with a stock CLK104 (PS I2C1, AXI GPIO SDO mux at 0x80080000) |
| `board-sim.hal` | the same on a PC: sim model of the CLK104 and the RF tiles |
| `db/llrf-clock.db` | records, macros `P` (e.g. `CAV1:LLRF:`) and `DRV` (`llrf`) |

## On a PC

```
make OS=LINUX -j8 paras-ioc client-tools
cd examples/hal/zcu216-llrf-clock
../../../build/LINUX/paras-ioc -b board-sim.hal -m "P=CAV1:LLRF:,DRV=llrf" db/llrf-clock.db
```

The IOC programs the bench plan from the on-board 10 MHz and goes to READY.
In another terminal:

```
B=../../../build/LINUX
$B/paras-pvget CAV1:LLRF:STATE CAV1:LLRF:STATUS CAV1:LLRF:PLAN_NAME
$B/paras-pvget CAV1:LLRF:LMK_LOCK CAV1:LLRF:LMX_ADC_LOCK CAV1:LLRF:LMX_DAC_LOCK
```

To lock to an RF reference, start with `sim.clkin1_mhz = 325` in
`board-sim.hal`, then:

```
$B/paras-pvput CAV1:LLRF:CLK_SOURCE 1     # EXT_REF_CLEAN
$B/paras-pvput CAV1:LLRF:CLK_PLAN 2       # 0 bench, 1 rf150, 2 rf325, 3 rf650
$B/paras-pvput CAV1:LLRF:CLK_APPLY 1
$B/paras-pvget CAV1:LLRF:STATE CAV1:LLRF:ADC_FS CAV1:LLRF:DAC_FS CAV1:LLRF:SYSREF
```

A plan that does not match the reference ends in FAULT, with STATUS naming
the PLL that did not lock. Plan changes are accepted only with `MODE` OFF.

## On the board

Load the bitstream before the IOC starts (the read-back mux is in the
fabric). Board file `board.hal`; the RF tiles are not driven yet
(`rfdc = none`: clocks only). Things to confirm on the first run:

- `mux.shift`: which GPIO bits select the SDO mux input (bench: bits 0..1).
- `lmk.readback`: set `no` if the LMK lock never reads back; the driver then
  infers it from the LMX locks and shows `LMK_LOCK_INFERRED`.
- `external_clkin`: the LMK CLKin that the RF SMA reaches.

Plans come from `Driver/llrf_plans.h`; regenerate with `tools/llrf-plan`.
