<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Database links

PARAS records link to each other as EPICS records do. A link field holds
`REC[.FIELD] [PP|NPP] [CP|CPP] [MS|MSS|MSI|NMS]` (field VAL and NPP NMS by default),
a constant (`"5"`, `"0x30"`) or nothing.

## Link fields by record type

| Records | Input links (read before processing) | Output / processing links (after) |
| --- | --- | --- |
| calc, calcout | INPA..INPL -> A..L | calcout: OUT <- OVAL (per OOPT, after ODLY) |
| fanout | SELL -> SELN | LNK0..LNKF processed (SELM All / Specified / Mask) |
| dfanout | DOL -> VAL (OMSL closed_loop), SELL -> SELN | OUTA..OUTP <- VAL |
| seq | DOL0..DOLF -> DO0..DOF, SELL -> SELN | LNK0..LNKF <- DOn, each after DLYn seconds |
| ai, longin, bi, mbbi, mbbiDirect, stringin | INP -> VAL (RVAL with Raw Soft Channel) | |
| ao, longout, bo, mbbo, mbboDirect, stringout | DOL -> VAL (OMSL closed_loop) | OUT <- VAL (RVAL with Raw Soft Channel) |
| any record | | FLNK processed |

## Options

| Option | Effect |
| --- | --- |
| `PP` | input: process the target first if it is Passive; output: write and process it if Passive |
| `NPP` (default) | read or write without processing |
| `CP` | process this record whenever the source posts a value or alarm change |
| `CPP` | as CP, only if this record is Passive |
| `MS` | the record takes the source's alarm severity (LINK alarm), evaluated again at every processing: it goes down or clears with the source's |
| `MSI` | as MS, but only when the source's severity is INVALID |
| `MSS` | the source's severity together with its status and message (e.g. `HIHI`/MAJOR), not LINK |
| `NMS` (default) | no severity propagation |

A link to `.PROC` processes the target. A link to a record that is not in
this IOC is reported at start-up and stays unconnected; reading it raises
an INVALID LINK alarm.

## Processing and locking

1. Input links: PP targets are processed, then each source is read under
   its own lock.
2. The record is processed under its own lock with those values.
3. Output links are written (each target under its own lock; PP targets
   are processed), fanout links processed, then FLNK.

Records are never locked two at a time, so linked records are updated one
after the other, not atomically together as EPICS lock sets do. A record
already processed in the current chain is not processed again (as EPICS
PACT), which breaks link loops.

CP processing, and seq and calcout outputs with a delay, run on the IOC
worker task (`PARASLinks`), started with the scanner.

## calc expressions

CALC and OCAL use the EPICS syntax (`IOC/CalcEngine.h`): A..L and VAL,
`+ - * / % ^ **`, `< <= > >= = == != #`, `&& || !`, `& | XOR ~ << >> >>>`,
`?:`, assignment `A:=...` and `;`, and ABS SQR SQRT EXP LN LOG LOGE LOG10
CEIL FLOOR NINT SIN COS TAN ASIN ACOS ATAN ATAN2 SINH COSH TANH FMOD MIN MAX
ISNAN ISINF FINITE, PI D2R R2D RNDM. An invalid CALC stops the record at
load time.
