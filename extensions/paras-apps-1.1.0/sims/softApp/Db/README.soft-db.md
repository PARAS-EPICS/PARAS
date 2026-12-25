# PARAS Soft IOC databases

These databases replace the protocol/stream device support with EPICS soft-channel records so the ParasQt MultiKey widget and PV connectivity can be exercised without hardware.

## Files

- `delta_psc232_soft.db` — soft replacement for the useful command, readback, voltage and status PVs from the supplied Delta PSC232 `test.db`.
- `sys9100_soft.db` — soft replacement retaining the principal record names from the supplied SYS-9100 `sys9100.db`.
- Started by `sims/iocBoot/iocsteerer` (PSC232) and `sims/iocBoot/iocsys9100` (SYS-9100), two axes each (STEERX, STEERY).

## Load two independent axes

From an EPICS IOC shell, after loading the appropriate database support:

```sh
dbLoadDatabase("...")
dbLoadRecords("delta_psc232_soft.db", "USER=STEERX")
dbLoadRecords("delta_psc232_soft.db", "USER=STEERY")
```

Or for SYS-9100 naming:

```sh
dbLoadRecords("sys9100_soft.db", "USER=STEERX")
dbLoadRecords("sys9100_soft.db", "USER=STEERY")
```

Use one database family at a time with the same USER prefixes; do not load both families with identical prefixes because they intentionally share some record names.

## ParasMultiKeyWidget PV configuration

For Delta-style soft IOC:
- X command: `STEERX:SetI_con`
- X readback: `STEERX:i_rd_Set`
- Y command: `STEERY:SetI_con`
- Y readback: `STEERY:i_rd_Set`

For SYS-9100-style soft IOC:
- X command: `STEERX:I_CSET`
- X readback: `STEERX:I_RD`
- Y command: `STEERY:I_CSET`
- Y readback: `STEERY:I_RD`

The soft Delta `SetI_con` command is deliberately expressed directly in Amperes. This differs from the supplied hardware `test.db`, where `SetI_con` has `ASLO=6553.6`, `EGU=BIT`, and an `RVAL`/hardware conversion path. Do not copy the soft IOC scaling assumptions into the hardware IOC.

The SYS-9100 soft `I_CSET` is in Amperes, consistent with the supplied database's engineering-unit command path. The simulated `I_RD` follows `I_CSET`; it is not a physical measurement.

## Example IOC shell commands

If the database files are in the IOC's current directory:

```iocsh
dbLoadRecords("delta_psc232_soft.db", "USER=STEERX")
dbLoadRecords("delta_psc232_soft.db", "USER=STEERY")
iocInit()
```

## Scope and cautions

- No `DTYP="stream"` records or `@*.proto` references are used.
- This is a software simulation only. It does not simulate magnet dynamics, power-supply ramping, interlocks, or real measured current.
- The `ai` readback records are linked to command PVs for a convenient widget test. They are not independent hardware readbacks.
- The current command range is 0–10 A for demonstration. Change it to match the intended test range if needed.
- Test PV connectivity, monitor updates, key focus protection, jogging, limits, stop behavior and disconnect handling before connecting the widget to hardware.
