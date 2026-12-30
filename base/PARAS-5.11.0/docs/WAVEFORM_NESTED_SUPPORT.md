<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Waveform and nested-structure support (V8 increment)

This increment builds on the V7 scalar implementation.

## Implemented

- `waveform` records with `FTVL=DOUBLE`, represented as `epics:nt/NTScalarArray:1.0`.
- Initial waveform values parsed from comma-separated `VAL` values.
- `NELM` enforcement for incoming waveform PUTs.
- Generic record support for `structure` and `structureArray` records.
- Generic Soft Channel storage for complete PV values, including scalar, array, nested-structure and structure-array data.
- Partial structure PUTs merge changed fields into the existing value rather than replacing the complete value with an incomplete tree.
- Failed record writes/processes restore the previous record value and resynchronize device-private state.
- Decoder support for double arrays inside structure-array elements.

## Linux build

```sh
make clean
make OS=LINUX -j4
```

## Extended test database

Run from the project root:

```sh
./build/LINUX/PVAServerDemo Demo/PVAServerDemo/db/test_extended.db
```

The database contains `TEST:WAVEFORM`, `TEST:NESTED`, `TEST:READING`, and `TEST:ARRAY`, along with scalar regression PVs. The server startup log should report eight records loaded.

Use a PVA client on the same host/network to test:

```sh
pvxget TEST:WAVEFORM
pvxput TEST:WAVEFORM value=[10.0,20.0,30.0]
pvxget TEST:WAVEFORM

pvxget TEST:NESTED
pvxput TEST:NESTED position.x=9.5
pvxget TEST:NESTED

pvxget TEST:READING
pvxget TEST:ARRAY
```

Exact array/field argument syntax can vary by client version. Verify the client reports the new values and that fields omitted from a partial nested PUT retain their previous values. Also test a waveform PUT larger than `NELM=10`; the server should reject it.

## Scope and validation limits

- Linux clean build and eight-record startup were verified in this development environment.
- The PVValue partial-merge unit test passed.
- Full `pvxput`/`pvxget` round-trip testing was not possible in this environment because those client executables were not installed.
- FreeRTOS cross-build and runtime tests have not been performed for this increment.
- Waveform support targets `FTVL=DOUBLE` and, since PARAS 5.4.0, `FTVL=STRING` (an `NTScalarArray` of strings, pvAccess only: not served over Channel Access yet); other EPICS element types should be added separately.
