<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Monitor events (PVA and CA)

PARAS sends monitor updates with EPICS record semantics, for both protocols.

## When a record posts

Every processing of a record (scan, forward link, or a put from any client)
is checked by `PARASIOC` (`IOC/MonitorDeadband.h`):

| Event | Raised when |
| --- | --- |
| `DBE_VALUE` | the value moved by more than MDEL since the last value event |
| `DBE_LOG` (archive) | the value moved by more than ADEL since the last log event |
| `DBE_ALARM` | STAT or SEVR changed |

MDEL and ADEL come from the database: 0 (default) means on any change, a
negative value means on every processing (`MDEL -1` for a heartbeat). bi/bo
post when their state changes, waveforms on every processing. A processing
that raises no event updates no client: a record scanned with an unchanged
value, or a put of the value a record already has, sends nothing.

The events go to `paras::MonitorFanout` (`Core/`), which hands them to every
protocol server in the image:

| Server | Sends an update when |
| --- | --- |
| PVA | the event includes `DBE_VALUE` or `DBE_ALARM` (QSRV's default) |
| CA | the event meets the client's own mask (`camonitor`: VALUE|ALARM, archivers: LOG) |

Each processing reaches each client at most once, whichever protocol made
the put.

## Change for PVA clients

Before the CA work, the PVA server sent an update after every processing and
after every PVA put, changed or not. It now follows the rules above, as an
EPICS IOC with QSRV does:

- a record scanned with an unchanged value no longer updates PVA monitors
  (set `MDEL -1` where a periodic update is wanted);
- a PVA put of an unchanged value no longer produces a monitor update;
- puts from CA clients reach PVA monitors (and PVA puts reach CA monitors).

`PVAConnection` still publishes its own puts when used on its own (the
transport tests do); `PVAServerDemo` switches that off with
`PVAConnection::setPublishOwnPuts(false)` because the IOC reports them.
`PARASIOC::setMonitorPublisher()` (every processing, no mask) remains for
compatibility; no PARAS application uses it.

## What an update carries (PVA)

An update holds the fields that changed since the channel's previous update,
plus `value`, which an event always marks (MDEL -1 posts an unchanged value),
as QSRV does; the first update after a subscription is complete. A 10 Hz
`calc` counter sends value and timeStamp, 29 bytes, where every field (228
bytes) went before 5.11.0. Clients merge the changed fields into their copy
(docs/CLIENT.md).

## Monitor queue (pvRequest `queueSize`)

Each PVA monitor has a queue in the connection's `MonitorOutbox`. Its size
is 1 unless the client's pvRequest asks for more, as pvxs and pvAccessCPP do:
`record[queueSize=N]field(value,...)`, sent as `record._options.queueSize`
(string, int or double). The server clamps it to 1..`PARAS_PVA_MONITOR_QUEUE_MAX`
(32, set at build time).

- Up to N updates wait in order; the sender task sends one per monitor in
  turn (round robin), so a busy monitor cannot starve the others.
- When the queue is full, the next update replaces the newest waiting one:
  changed bits are merged, and the fields changed in both get their
  **overrun** bit in the event (so clients can see that values were lost).
  `MonitorOutbox::overruns()` counts these merges.
- An update older than the newest one accepted only adds its changed bits.
- A queue of 1 behaves as before 4.15, now with the overrun bits set.

Memory: a waiting update is a copy of the record's value. On the BZ10V2,
budget `queueSize x value size` per subscriber of a large waveform (32 x
32 KiB = 1 MiB for one 4096-point double waveform); lower
`PARAS_PVA_MONITOR_QUEUE_MAX` on small heaps. Monitors that keep the
default of 1 hold at most one copy, as before.

PARAS clients ask for a queue with `IChannel::monitor(mask, callback,
MonitorOptions{N})`; `Data::overrun` is set on an event that carries overrun
bits. The archiver asks for 8 (`default_queue_size`, docs/ARCHIVER.md of paras-archiver).

## Records served by PVA only

Structure, structure-array and NTNDArray records (`PARAS_RECORD_STRUCTURE`,
`PARAS_RECORD_STRUCTURE_ARRAY`, `PARAS_RECORD_NDARRAY` and their device
supports) have no Channel Access form. They need `PARAS_PROTO_PVA=y`; in an
image with both protocols, CA does not serve them (a search gets no answer,
or NOT_FOUND when the client asks for a reply).

## Alarm status

A record's `alarm.message` holds the EPICS alarm condition (`HIHI`, `STATE`,
`LINK`, `UDF`, ...), which CA clients see as STAT. `alarm.status` holds the
pvAccess alarm status, mapped as QSRV does (`RecordSupport/AlarmStatus.h`):
DEVICE for READ, WRITE, HIHI, HIGH, LOLO, LOW, STATE, COS, HWLIMIT; DRIVER
for COMM, TIMEOUT, UDF; RECORD for CALC, SCAN, LINK, SOFT, BAD_SUB;
UNDEFINED otherwise.
