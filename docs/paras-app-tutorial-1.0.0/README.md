<p align="center"><img src="docs/paras-logo.png" alt="PARAS" width="120"></p>

# paras-app-tutorial

The TOP of the PARAS App development tutorial (the document and the four
videos): one IOC TOP, `linac-tut`, with an App for each part.

| App | IOC | Part | What it shows |
|---|---|---|---|
| `psuApp` | `psu` | 1 | device support for ai/ao/bi/bo (DTYP "psu"); the record type `avgin` (record support) |
| `adcApp` | `adc` | 2 | a `paras::Driver` with registers, an interrupt, a task, a sim model and its test |
| `llrfApp` | `llrf` | 2 | the LLRF pulse acquisition: FPGA core + AXI DMA, two interrupts, DSP |
| `instrApp` | `instr` | 3 | a magnet supply over a StreamDevice `.proto` file, a vacuum PLC over Modbus TCP |
| `pulserApp` | `pulser` | 4 | an EPICS asynPortDriver ported to `paras::Driver`, with `pulserConfigure` in st.cmd |

The ParasQt panel of part 4 is in paras-apps: `extensions/paras-apps-<v>/Apps/LlrfPanel`
(in PARAS itself as `tools/ParasQt/Apps/LlrfPanel` up to 5.6.x).

## Build

Needs PARAS 5.6.0 or later. In a PARAS site, after `./setup.sh` (it points
`configure/RELEASE.local` at `RELEASE.site`), it builds as it is:

```
cd ~/paras/paras-site/docs/paras-app-tutorial-1.0.0
make && make test           # adcDriverTest: PASS (38 checks), LlrfDspTest: PASS
```

With an installed PARAS instead: `echo "PARAS = /opt/paras/<version>" > configure/RELEASE.local`.

## Run

Each IOC: `cd iocBoot/ioc<name> && ../../bin/LINUX/<name> st.cmd`. The
instr IOC needs the two simulators from the PARAS source tree:

```
make -C ~/paras/paras-site/base/current OS=LINUX danfysik-sim modbus-server
~/paras/paras-site/base/current/build/LINUX/paras-danfysik-sim --port 4001 &
~/paras/paras-site/base/current/build/LINUX/paras-modbus-server --port 5020 \
    --set IR:0=2.4e-7:FLOAT32:CDAB --set HR:40=0 --ramp IR:10:500
```

The commands and outputs of each part are in the tutorial document.
