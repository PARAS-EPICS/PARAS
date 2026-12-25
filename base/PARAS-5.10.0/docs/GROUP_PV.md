<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Group PVs

A group PV is one pvAccess structure assembled from several records, defined
as EPICS 7 QSRV defines it: `info(Q:group, {...})` in each member record.
Each member stays a normal record, with its own alarms, MDEL/ADEL, limits,
conversions, device support and its own CA and PVA channel; the group only
presents their values together. Example: `tests/db/group_llrf.db`.

```
record(ai, "LLRF:CAV1:RPWR") {
    field(EGU,  "kW")
    field(HIHI, "5")
    field(HHSV, "MAJOR")
    info(Q:group, {
        "LLRF:CAV1": {
            "+id": "llrf:cavity",
            "+atomic": true,
            "measurement.RPWR": {"+channel": "VAL", "+type": "scalar", "+trigger": "*"}
        }
    })
}
```

## Options

| Option | Where | Meaning |
| --- | --- | --- |
| `+id` | group | structure type ID of the group |
| `+atomic` | group | `true` (default): a group update reads its members with all their records locked together, one consistent snapshot |
| `+channel` | field | the member's field; only `VAL` is supported |
| `+type` | field | `plain`: the value only; `scalar` (default): the record's whole structure (value, alarm, timeStamp, display, control, valueAlarm); `meta`: alarm and timeStamp only |
| `+trigger` | field | which group fields this member's events post: `"*"` all, or a comma list of field paths; none: the member's events refresh its field but post no group update |
| `+putorder` | field | the field is writable through the group; puts are applied in ascending order |

Keys containing `:` (group names such as `LLRF:CAV1`) must be quoted; other
keys and word values may be unquoted, as QSRV's relaxed JSON allows.

## Behaviour

- **Monitors:** every event of a member (value or alarm, after its own
  MDEL/ADEL) refreshes its field in the group. A member with `+trigger` also
  refreshes the fields it names and posts one group update to PVA monitors.
  For one hardware readout, put `+trigger: "*"` on the record processed last
  (e.g. the end of the I/O Intr / FLNK chain).
- **Get:** the group's current fields, as of their members' last events.
- **Put:** a PVA put to the group writes each member with `+putorder` whose
  field differs from the group's current value, through the normal put path
  (DRVH/DRVL, processing, links, events), in `+putorder` order. Writing a
  field with exactly its current value does nothing.
- **CA:** the group is a structure and has no Channel Access form; CA clients
  use the member records.
- **Locking:** an atomic update holds its members' locks together, taken in
  sorted name order (`PVDatabase::withRecords`); nothing else in PARAS holds
  two record locks, so this cannot deadlock.

## Not supported (QSRV has them)

`+channel` other than VAL, `+type` `any` and `proc`, JSON group definition
files (`dbGroup`), and puts of an unchanged value (see above).
