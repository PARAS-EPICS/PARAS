<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS record-support and device-support separation

PARAS resolves the two layers independently:

- `record(type)` selects a `RecordSupport` implementation.
- `(record(type), field(DTYP, ...))` selects a `DeviceSupport` implementation.

The second key is intentional. In EPICS-style configuration, the same `DTYP` label (such as `Soft Channel`) can refer to a different device-support entry point for each record type. Device support therefore must not be resolved by `DTYP` alone.

## Current registrations

| Record type | Record support | Device support for `Soft Channel` |
|---|---|---|
| `ai` | `AiRecordSupport` | `DevAiSoft` |
| `ao` | `ScalarRecordSupport("ao")` | `DevSoftScalar` instance for AO |
| `longin` | `ScalarRecordSupport("longin")` | `DevSoftScalar` instance for LONGIN |
| `longout` | `ScalarRecordSupport("longout")` | `DevSoftScalar` instance for LONGOUT |
| `waveform` | `ScalarRecordSupport("waveform")` | `DevSoftScalar` instance for waveform |
| `structure` | `GenericRecordSupport("structure")` | `DevSoftScalar` instance for structure |
| `structureArray` | `GenericRecordSupport("structureArray")` | `DevSoftScalar` instance for structure array |

The generic soft implementation is deliberately reused as a class, but each record-type registration has a separate instance and private-data lifecycle. Record support calls the abstract `DeviceSupport` interface and does not depend on the concrete implementation.

## Adding a device-support implementation

1. Implement a class derived from `DeviceSupport`.
2. Register an instance with `DeviceSupportRegistry::registerSupport(recordType, deviceType, &instance)`.
3. Configure that record's `DTYP` to match `deviceType`.
4. Keep device-specific state in `createPrivateData()` / `destroyPrivateData()` and implement `initRecord()`, `read()` and `write()` as appropriate.

The FreeRTOS TCP source list and the PVA serialization path are unchanged by this refactor.
