<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS Linux coverage

    make OS=LINUX coverage          # report: coverage/index.html
    make OS=LINUX coverage COVERAGE_MIN_LINE=0 COVERAGE_MIN_BRANCH=0   # no gate

CI: `.github/workflows/paras-linux-ci.yml` (build without warnings, tests,
gated coverage, report uploaded as the `paras-linux-coverage` artifact).

## Results (Linux host, GCC 13)

| | Before | After |
|---|---:|---:|
| Files reported | 60 (.cpp only) | 89 (.cpp + project headers) |
| Lines | 62.2 % (61.6 % old tool) | 68.4 % |
| Branches, exception edges excluded | 40.1 % (28.2 % old tool) | 46.2 % |
| Functions | 81.6 % | 86.8 % |
| Tests in the run | 19 (old report said 9) | 20 |

"Before" figures are the old tree measured with the new generator; the old
tool's own numbers are in brackets. The CI artifact from the old tree showed
the same 61.64 % / 28.22 % as the local run.

Gate: `COVERAGE_MIN_LINE ?= 67`, `COVERAGE_MIN_BRANCH ?= 45` (Makefile),
about one point under the measured values; two runs gave 68.35 % and
46.20 / 46.21 %.

## Report generator (tools/generate_coverage.py)
gcov JSON based. Includes project headers, with counts merged across all
translation units (at -O0 the linker keeps one copy of each inline function,
so its counts may sit in any object, test objects included; test sources are
never reported). Excludes exception-only branches. Takes the test count from
the test log. Writes index.html, annotated per-file pages, CSV, JSON,
coverage.info (lcov), summary.md (and $GITHUB_STEP_SUMMARY). Fails on
--fail-under-line / --fail-under-branch or on failures in the test log.
The build uses -fprofile-update=atomic because the tests are multithreaded.

## New / extended tests
- tests/IocDatabaseTest.cpp: loads all of tests/db/paras_all_records.db; waveform
  puts within/over NELM and wrong type (rollback), ao/longout writes,
  timestamps, every IOC shell command and its error paths.
  IOCCommands.cpp 0 -> 95 %, WaveformRecordSupport.cpp 0 -> 91 %,
  OutputRecordSupport.cpp 12 -> 100 %.
- tests/PVAUdpDiscoveryIntegrationTest.cpp: decodes the server's real beacon
  with PVABeacon, round trip, truncated beacons, foreign beacons sent to the
  server. PVABeacon.cpp 0 -> 98 %.

## Bug fixed
PVABeacon decoded little-endian beacons (including PARAS's own) big-endian:
port 5075 came out as 54035, and flags/sequence/change count were
mislabelled. Decoder fixed to the pvAccess layout using the header byte
order; PVAUDP::buildBeacon() now encodes through PVABeacon::serialize(), so
one class does both. Only logging used the decoded values.

## Remaining gaps
- Serialization.cpp: about 540 lines of NTScalar writers (writeNTScalar,
  writeNTScalarBE, writeNTScalarStructure, writeNTScalarField, writePVField,
  writePVValue) have no callers. Removing them would raise line coverage to
  about 73 %. Not removed without agreement.
- PVValueConverter.cpp: only reachable from `ntscalar` records, which have no
  record support registered, so the IOC cannot load them.
- PVAIOCBridge.cpp: unused. PVAParser.cpp: not in the build.
- PVAConnection::sendPutGetResponse(): called at PVAConnection.cpp:2393, but
  that branch never runs although PUT_GET is tested; not yet explained.
- Not FreeRTOS/BZ10V2 target coverage.

## MC/DC with Clang/LLVM 18 (2.17.3)

    make OS=LINUX coverage-mcdc                                   # coverage-mcdc/index.html
    make OS=LINUX PARAS_CONFIG=config/ca_pva.config coverage-mcdc # all CA and PVA tests

No GCC 14 needed. Clang 18 source-based coverage (`-fprofile-instr-generate
-fcoverage-mapping -fcoverage-mcdc`); every test binary and IOC writes a
profile, merged with llvm-profdata and exported with llvm-cov.
tools/generate_coverage.py (`--llvm-lcov`, `--llvm-json`) writes the same report
as `make coverage`, with the Conditions column, per-line MC/DC figures (hover
shows conditions without an independence pair) and an "MC/DC gaps" list.
MC/DC is unique-cause: a condition is covered when the tests executed an
independence pair for it. Clang 18 instruments decisions of up to six
conditions. `COVERAGE_MIN_CONDITION` gates it (default 0).

Without compiler-rt's profile runtime (Ubuntu: libclang-rt-18-dev) the target
links tools/llvmprof/paras_profile_rt.c, which writes the raw profile (format
9) at exit; llvm-profdata validates every file it merges.
With compiler-rt's runtime installed, the target links it and references
`__llvm_profile_runtime` (`-Wl,-u,...`), without which that runtime writes no
profile. `COVERAGE_MCDC_RUNTIME=builtin` forces the built-in runtime. The run
prints how many profiles were written and stops with an explanation when there
are none.

Measured for 2.17.3 (CA + PVA configuration, 47 tests): lines 76.6 %,
branches 58.9 % (Clang source-level conditions), functions 89.7 %,
MC/DC conditions 29.3 % (550/1879). Clang and GCC line/branch figures are not
directly comparable.

Found by this run: paras-camonitor/pvmonitor aborted at exit under Clang
(callbacks captured stack variables by reference); fixed in
Client/tools/paras_client_tools.cpp.

### Justified conditions (tests/mcdc_justified.txt)

Some conditions cannot be given an independence pair by any test: start-up
registration lines that run once per process, or a limit that an earlier
check always reaches first. tests/mcdc_justified.txt lists them, one entry per
line, with the reason after two spaces:

    path:LINE      reason        the decision(s) on that line
    path:/regex/   reason        every decision whose source line matches

The report gives MC/DC both raw and excluding the justified conditions, and
marks them in the per-file pages. Keep entries narrow and review them like
code: a justification hides a gap. The Modbus simulator (tools/modbus/) is a
test tool and outside the measured scope.

### Tests written for MC/DC (2.18.1)

Error paths need peers that misbehave:

| Test | What it drives |
|---|---|
| tests/ClientPVAHostileTest.cpp | pvAccess client vs. a scripted fake server: refused, garbage, big-endian, oversized, segmented and silent connections; bad search replies; error statuses; undecodable types and values; enum look-alikes; RPC; requests pending when a connection drops |
| tests/ClientCAHostileTest.cpp | CA client vs. a scripted fake server: closed and silent connections, failed and undecodable reads, put errors, ERROR messages without NUL, server disconnects, access rights, monitor errors, extended headers |
| tests/pva_server_hostile_test.py | pvAccess server vs. a misbehaving client: ARRAY, PUT_GET, RPC, GET_FIELD error paths, lengths beyond one message, truncated frames, unknown channel IDs |
| tests/PVAWireMcdcTest.cpp, tests/ParsersMcdcTest.cpp | wire codecs; calc expressions, relaxed JSON, .db syntax |
| tests/IocSemanticsMcdcTest.cpp | scan specs, links (PP/MS/CP/CPP), alarms, calcout, mbb, groups, shell commands, DBD files |
| tests/ca_field_sweep_test.py | every CA field channel, reads in all 39 DBR types, hostile writes, look-alike field names |
| tests/ca_server_hostile_test.py | CA server vs. a misbehaving client: missing and old versions, late names, bad types and counts, arrays over EPICS_CA_MAX_ARRAY_BYTES, deprecated READ, unknown IDs, TCP searches |
| tests/ClientApiMcdcTest.cpp | client configuration from the environment, value text |
| tests/ArchiverConfigMcdcTest.cpp | archiver configuration checks, documents per store mode, file storage directories |
| (IocSemanticsMcdcTest, more) | record supports, scanners, sockets, BitSet, NTNDArray, TypeDef, value diffs and record helpers called directly, for their own guards |

Defects these found: the pvAccess server crashed on an RPC request reusing a
GET's request ID; the pvAccess server aborted on one ARRAY request with a
huge length; GET/PUT/MONITOR on an unknown channel ID closed the connection;
the pvAccess client crashed on an `enum_t` without choices; the CA client read
past an ERROR message without NUL; accepted CA connections lacked TCP_NODELAY
(about 40 ms per reply); bi/bo state alarms, `.STAT` links and `dbgf` field
names differed from EPICS.
