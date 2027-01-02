<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Testing the CA server on an RTOS

`CAServerDemo` (CA only) and `CAPVAServerDemo` (CA and PVA) have start-up
code for Linux, FreeRTOS, uC/OS-III and RTEMS, following `PVAServerDemo`.
Test CA alone first, in three stages; each one isolates a new layer. Then
repeat with `config/ca_pva.config` and `CAPVAServerDemo`, checking with
both `caget`/`camonitor` and `pvget`/`pvmonitor`.

If a client connects slowly or times out, run `catrace 1` in the IOC shell
before connecting: the IOC logs each step (search, TCP accept, version,
host and user names, channel creation) with a millisecond time stamp.
`casr 1` shows the connected clients and their channels.

| Stage | Target | New layer under test | Broadcast search and beacons |
| --- | --- | --- | --- |
| 0 | uC/OS-III POSIX simulator | uC/OS-III kernel and tasks (host sockets, no NAT) | yes, on the host |
| 1 | FreeRTOS POSIX simulator (libslirp) | FreeRTOS kernel, FreeRTOS+TCP, PARAS FreeRTOS OSAL | no (slirp NAT) |
| 2 | RTEMS 7 in QEMU (ZCU102 model, TAP) | RTEMS + libbsd, aarch64 | yes |
| 3 | BZ10V2, FreeRTOS (Vitis) | board network, memory, real clock | yes |

At every stage the IOC loads `tests/db/ca_e2e.db`, and the same automated test
runs against it from the host:

```sh
python3 tests/ca_e2e_test.py --target <IOC-IP>[:5064] [--beacons]
```

It checks search, the EPICS-golden `DBR_CTRL` values, field channels, puts,
monitors (scan and forward-link updates through the fan-out), MDEL/ADEL,
error paths and 10 concurrent clients. The IOC must be freshly started: the
checks expect the database's initial values. `--beacons` also waits for a
beacon on UDP 5065 (stages 2 and 3).

Then check by hand with EPICS 7 tools, as on Linux:

```sh
caget -d DBR_CTRL_DOUBLE LIM:AI LIM:AO LIM:AI_NOLIMITS
caget -d DBR_CTRL_LONG LIM:LI LIM:LO
camonitor CA:SCANNED              # MDEL -1: a line every 0.1 s
camonitor CA:SCAN_CONST           # one line, then silence
caput CA:BO Open ; caput -a CA:WF 3 1.5 2.5 3.5 ; caput LIM:AI 95
```

## Stage 0: uC/OS-III POSIX simulator

The quickest RTOS check: the uC/OS-III kernel schedules the IOC, but sockets
are the host's (no NAT), so host clients connect on localhost.

```sh
make OS=UCOS3 UCOS_ROOT=/path/to/uCOS-III-Simulator \
     PARAS_CONFIG=config/ca.config BUILD_DIR=build/UCOS3-ca
./build/UCOS3-ca/CAServerDemo tests/db/ca_e2e.db build/UCOS3-ca/parasSupport.dbd
python3 tests/ca_e2e_test.py --target 127.0.0.1:5064
```

**Before the first run**, set `OS_CFG_APP_HOOKS_EN` to `1u` in the
simulator's `os_cfg.h` and rebuild. Otherwise the uC/OS-III idle task spins
at 100 % of a CPU, and with real-time thread priority (started with `sudo`
or an rtprio limit) it slows the whole PC down and makes client connects
time out. Run the simulator as a normal user. Raising `OS_CFG_TICK_RATE_HZ`
to 1000 in `os_cfg_app.h` makes socket waits 1 ms instead of 10 ms.

Stop any other CA server on the host first (port 5064). The simulator polls
sockets once per tick (10 ms at 100 Hz), so a connect takes a few ticks; if
`caput` reports a connect timeout, run `catrace 1` and send the trace.

## Stage 1: FreeRTOS POSIX simulator

```sh
make OS=FREERTOS PARAS_CONFIG=config/ca.config
./build/FREERTOS/CAServerDemo tests/db/ca_e2e.db build/FREERTOS/parasSupport.dbd
```

The simulator sits behind libslirp's NAT: the host reaches it only through
port forwards. Add, next to the ones used for PVA (TCP 5075, UDP 5076), the
CA forwards **TCP 5064 and UDP 5064** to the guest (10.0.2.15). Clients then
search the forwarded port directly, since broadcasts do not cross the NAT:

```sh
export EPICS_CA_AUTO_ADDR_LIST=NO EPICS_CA_ADDR_LIST=127.0.0.1
python3 tests/ca_e2e_test.py --target 127.0.0.1:5064
```

The search reply carries "use the sender's address" (0xFFFFFFFF), so the
client connects to the forwarded TCP port. Beacons do not reach the host
through slirp; clients do not need them (they only speed up reconnection).

## Stage 2: RTEMS 7 in QEMU

Follow `docs/PARAS_RTEMS_Guide(1).md` (toolchain, libbsd, TAP network), with
the CA configuration and the test database in the image:

```sh
make OS=RTEMS PARAS_CONFIG=config/ca.config RTEMS_ROOTFS_DB=tests/db/ca_e2e.db
# start QEMU exactly as for PVAServerDemo, with build/RTEMS/CAServerDemo
python3 tests/ca_e2e_test.py --target <guest IP> --beacons
```

`rtems_init.c` is shared with PVAServerDemo: it brings up libbsd, unpacks the
database and DBD to `/paras`, and calls `CAServerDemo`'s `main()`. The shell's
`exit` stops the scanner and the CA server and ends RTEMS, as for PVA.
The TAP is a real layer-2 network, so broadcast searches (no
`EPICS_CA_ADDR_LIST` needed if the host's interface is on the TAP subnet) and
beacons work as on hardware.

## Stage 3: BZ10V2 (FreeRTOS, Vitis)

**Configuration header and DBD** for the CA image, generated on any host:

```sh
make OS=LINUX PARAS_CONFIG=config/ca.config BUILD_DIR=build/bz10 \
     build/bz10/generated/paras_config.h build/bz10/parasSupport.dbd
```

**Sources**: the list for the selected configuration comes from

```sh
make -s OS=LINUX PARAS_CONFIG=config/ca.config print-ca-sources
```

with `OSAL/Linux/*` replaced by `OSAL/FreeRTOS/*` (including
`FreeRTOSNetworkSupport.c`, or the board's own network start-up). Use
`Demo/CAServerDemo/main.cpp` instead of `Demo/PVAServerDemo/*`.

**Defines**:

| Define | Value | Why |
| --- | --- | --- |
| `OSAL_TARGET_OS` | `OSAL_OS_FREERTOS` | FreeRTOS start-up and OSAL |
| `PARAS_FREERTOS_UDP_BIND_ADDRESS` | `"0.0.0.0"` | The OSAL's default, `10.0.2.15`, is the simulator's slirp address. On the board the UDP sockets must bind to any address to receive broadcast searches (this applies to PVA as well). |
| `PARAS_CA_MAX_CIRCUITS` | e.g. `8` | concurrent CA clients |
| `PARAS_CA_TASK_STACK_BYTES` | `16384` to start | stack of each CA task (see below) |
| `PARAS_CA_MAX_ARRAY_BYTES` | e.g. `16384` | largest payload; size FreeRTOS+TCP windows for it |
| `PARAS_CA_BEACON_ADDRESS` | e.g. `"192.168.1.255"` | the board subnet's broadcast address |

**Memory**: each client circuit has two tasks of `PARAS_CA_TASK_STACK_BYTES`;
the server has three more (UDP, beacon, accept). With the defaults above,
8 clients take 2 × 8 × 16 KB + 3 × 16 KB = 304 KB of FreeRTOS heap for stacks,
plus message buffers. Once the board runs the stage-3 tests, read each CA
task's `uxTaskGetStackHighWaterMark()` and reduce the stack accordingly.
FreeRTOS+TCP needs one TCP socket per client, plus the listening socket and
the UDP socket: check its socket and network-buffer limits against
`PARAS_CA_MAX_CIRCUITS`.

**Time**: set the IOC clock in `paras_time_init()` (SNTP, RTC or the FPGA
time stamp, see `docs/TIMESTAMP.md`); without it CA clients see records with
time 0 (`<undefined>` in camonitor) until the clock is set.

## FreeRTOS behaviour to validate on the target

These cannot be checked in the Linux build and are the first things to look
at if a stage-1 or stage-3 test fails:

1. **Closing a client.** When a client disconnects, its receive task returns
   from `FreeRTOS_recv()`. When the server closes a client instead (send
   failure), it calls `FreeRTOS_shutdown()`; whether that wakes a task
   blocked in `FreeRTOS_recv()` depends on the FreeRTOS+TCP version (marked
   *TARGET VALIDATION* in `OSALSocketFreeRTOS.cpp`). The server frees a
   circuit only after its receive task has ended, so a receive that does not
   wake cannot hang the server; it keeps the circuit until the peer's TCP
   gives up. The 10-client test, which closes half its clients abruptly,
   exercises this.
2. **No stop on FreeRTOS.** The FreeRTOS OSAL's `accept()` and UDP receive
   block forever, so `CAServer::stop()` only logs a warning there and the
   server runs for the IOC's lifetime, as the PVA server does. Linux, RTEMS
   and uC/OS-III stop cleanly.
3. **Closed circuits are freed** every 0.5 s by the beacon task, not only on
   the next connection (on FreeRTOS `accept()` blocks until one arrives).
