![PARAS](paras-logo.png)

# scopeApp: an asyn driver ported to PARAS

This App is **asyn's own example driver, `testAsynPortDriver`** (the digital
oscilloscope simulator by Mark Rivers, shipped in
[epics-modules/asyn](https://github.com/epics-modules/asyn), taken at commit
`26a1388`), ported to `paras::Driver`. The records come from asyn's
`testAsynPortDriver.db`, converted by `asyn2paras.py`.

The simulator computes a 1 kHz, 1 V sine wave with noise, 1000 points per
sweep, and publishes the waveform with its min, max and mean. You can set
time/div, volts/div, offset, trigger delay, noise, update time, and run/stop.

## Files

| File | What it is |
|---|---|
| `src/testAsynPortDriver.cpp/.h` | the driver, ported (asyn licence, marked as modified) |
| `src/scopeMain.cpp` | the IOC's `main` (PARAS) |
| `Db/testAsynPortDriver.db` | asyn's records after `asyn2paras.py`, plus one hand edit |
| `asyn2paras.py` | converts the records of any asyn `.db` to `DTYP "Driver"` |
| `../iocBoot/iocscope/st.cmd` | the same configure and dbLoadRecords lines as asyn's st.cmd |
| `LICENSE.asyn` | asyn's licence, which the ported files stay under |

## Build and run (Linux)

```
cd ~/work/linac-tut            # your TOP; configure/RELEASE names PARAS
make
cd iocBoot/iocscope && ../../bin/LINUX/scope st.cmd
```

From another terminal:

```
P=testAPD:scope1:
paras-pvput ${P}TimePerDivSelect "1 msec"
paras-pvput ${P}VoltsPerDivSelect "0.5 V"
paras-pvput ${P}UpdateTime 0.1
paras-pvput ${P}Run 1
paras-pvget ${P}MinValue_RBV ${P}MaxValue_RBV ${P}MeanValue_RBV
paras-pvmonitor ${P}Waveform_RBV          # 1000 points, 10 times a second
paras-pvput ${P}NoiseAmplitude 1.0        # max goes to ~1.5 V
paras-pvput ${P}Run 0
```

Any PVA client works the same way, for example `pvget` from EPICS 7, or a
ParasQt widget on `Waveform_RBV`. The records are also served over Channel
Access when the PARAS base is built with CA.

## What changed in the driver

The simulation loop and every parameter name (`SCOPE_RUN`,
`SCOPE_WAVEFORM`, ...) are unchanged. The rest maps line for line:

| asyn | PARAS |
|---|---|
| `class testAsynPortDriver : public asynPortDriver` | `: public paras::Driver` |
| `createParam("SCOPE_RUN", asynParamInt32, &P_Run)` | `P_Run = addParam("SCOPE_RUN", Int32, true)` (true: records may write it) |
| `setDoubleParam` / `getIntegerParam` | `setFloat64` / `getInt32` |
| `callParamCallbacks()` | `publish()` |
| `doCallbacksFloat64Array(pData_, n, P_Waveform, 0)` | `setFloat64Array(P_Waveform, pData_); publish()` |
| `readFloat64Array()` | not needed: the array is a parameter |
| `writeInt32(asynUser*, value)` returning `asynStatus` | `writeInt32(index, value, error)` returning `bool`; call the base class to keep the value |
| `epicsThreadCreate(...)` in the constructor | `start()`: `pva::osal::createTask(...)`, after every record exists |
| `epicsEventWaitWithTimeout(eventId_, t)` | `hal::Event::wait(ms)` |
| `lock()` / `unlock()` around the loop | not needed: each set/get/publish locks inside |
| `asynPrint(..., ASYN_TRACE_WARNING, ...)` | `printf`, or `return false` with an error (the record gets a WRITE alarm with that text) |
| `iocshRegister(testAsynPortDriverConfigure)` | `ioc.addStartupCommand("testAsynPortDriverConfigure", ...)` |
| `epicsExportRegistrar` + `.dbd` | `scope::registerDriver(ioc)` in `main` |

## What changed in the records

`asyn2paras.py` makes two edits per record and copies everything else:

```
field(DTYP, "asynFloat64")                                field(DTYP, "Driver")
field(INP,  "@asyn($(PORT),$(ADDR),$(TIMEOUT))SCOPE_...") field(INP,  "@$(PORT) SCOPE_...")
```

It converted all 24 records. It lists on stderr anything it can't convert
(asynRecord, `asynUInt32Digital` masks, an address other than 0) and exits 1
when there is one.

**One hand edit:** asyn's `VoltsPerDivSelect` mbbo/mbbi start with a
placeholder state, `"Garbage"`. The driver replaces it at run time with
`readEnum` and rewrites it again when the gain changes (`doCallbacksEnum`).
PARAS drivers can't write a record's menu, so the PARAS `.db` has a fixed
menu from 0.01 V to 10 V. The values are still in mV, so the driver code
that reads them is unchanged. The vertical gain still sets
`SCOPE_VERT_GAIN`, but it no longer relabels that menu.

## Not ported

- `asynRecord.db` (generic asyn port access) and `asynSetTraceIOMask`
  (asyn tracing): asyn-specific, with no PARAS equivalent. A rejected write
  shows its reason in the record's alarm message instead.
- Multi-address ports (`maxAddr > 1`, `$(ADDR)` other than 0). This driver
  has one address. For more, create one PARAS driver per address, or put
  the address in the parameter name.

## Checked

Built with PARAS 5.6.0 on Linux with no warnings, and run against the IOC (it still builds unchanged with PARAS 5.11.0):

- the waveform has 1000 points and 10 cycles across 10 divisions at 1 ms/div;
  1 V at 0.5 V/div gives 5 ± 2 divisions;
- updates arrive every 0.1 s (30 in 3 s);
- writing `UpdateTime` 0.001 is clamped to 0.02, as in asyn;
- noise 1.0 gives a max of ~1.47 V; noise 0 gives exactly 1.000 V;
- an offset of 1 V moves the mean to 7.000 divisions; a trigger delay of
  0.25 ms starts the trace at the peak;
- `Run 0` stops the updates and `Run 1` restarts them;
- the read-only `MaxPoints` can't be written.

## Licence

- The driver and the `.db` are asyn's, under the asynDriver Software License
  Agreement (`LICENSE.asyn`): Copyright (c) 2002 University of Chicago, The
  Regents of the University of California, and BESSY; Copyright (c) 2004
  Danfysik and Cosylab. Each file says what was changed, as the licence
  requires.
- `scopeMain.cpp`, `asyn2paras.py` and this README are PARAS-licensed.
- Ship `LICENSE.asyn` with any copy of this App, source or binary.
