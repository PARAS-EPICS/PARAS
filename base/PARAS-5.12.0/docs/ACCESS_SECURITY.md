<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Access security

Since PARAS 5.12.0 an IOC can decide which clients may read and write
which records, with EPICS's access security configuration file (`.acf`).
The same file works in an EPICS IOC. The rules apply to Channel Access and
pvAccess clients alike.

## Quick start

`st.cmd`:

```
dbLoadRecords("db/magnets.db")
asSetSubstitutions("CONSOLE=opi1")
asSetFilename("magnets.acf")
iocInit
```

`magnets.acf`:

```
UAG(ops)     { alice, bob }
HAG(console) { $(CONSOLE), opi2 }

ASG(DEFAULT) {
    RULE(1, READ)                       # everyone reads every field
}
ASG(MAGNETS) {
    RULE(1, READ)
    RULE(0, WRITE) { UAG(ops) HAG(console) }   # ops write VAL from a console
}
```

`magnets.db`:

```
record(ao, "LI:MAG1:I") { field(ASG, "MAGNETS") ... }
```

From C++ (`Framework/ParasIoc.h`): `ioc.setAccessSecurityFile("magnets.acf",
"CONSOLE=opi1")` before `ioc.start()`, or `setAccessSecurityText()` on an
image without a file system.

## The rules

- **Group of a record.** The record's `ASG` field names its group. An empty
  `ASG`, or a name that the file does not define, means `DEFAULT`. A file
  without `ASG(DEFAULT)` gets an empty one, so records in it are not
  accessible at all.
- **Access.** `NONE` < `READ` < `WRITE` < `RPC`. A client gets the highest
  access of the rules of the group that apply to it; if no rule applies, it
  gets no access.
- **A rule applies** when all three of these hold:
  - its level is at least the field's level;
  - the client's user is in one of its `UAG`s (or it lists none);
  - the client's host is in one of its `HAG`s (or it lists none).
- **Field levels.** `VAL` is level 0 and every other field is level 1.
  `RULE(0, WRITE)` therefore allows writing `VAL` only, and `RULE(1, WRITE)`
  allows writing every field. In EPICS each field has its level in the
  record type's `.dbd`: VAL and a few operating fields are level 0 there.
- **Names.** User names must match exactly. Host names match in any case.
- **Macros.** `$(NAME)` in the file is replaced with the values given to
  `asSetSubstitutions("NAME=value,...")`.
- **No file.** Without `asSetFilename` access security is off and every
  client may read and write, as in an EPICS IOC without an `.acf`.
- **Errors.** A file that does not parse, or a rule that names an undefined
  `UAG` or `HAG`, stops `iocInit`, as in EPICS. The error gives the line.

## Who the client is

| Protocol | User | Host |
|---|---|---|
| Channel Access | `CLIENT_NAME` sent by the client (libca: the login name) | `HOST_NAME` sent by the client |
| pvAccess, method `ca` | the `user` the client sends | the `host` it sends, else its IP address |
| pvAccess, `anonymous` | none: no `UAG` matches | the client's IP address |
| Secure PVA, `x509` | the certificate's CN | the client's IP address |

These names are advisory for CA and for pvAccess `ca`: the client says who
it is. Only Secure PVA (`x509`) proves it. Keep rules that matter behind
HAGs of trusted consoles, or behind the gateway over Secure PVA.

## What is refused

- **Channel Access.** The channel's `ACCESS_RIGHTS` show read and write
  as allowed (clients show it, e.g. `cainfo`). A put without write access
  gets `ECA_NOWTACCESS`; a read or a subscription without read access gets
  `ECA_NORDACCESS`. A `REC.FIELD` channel is checked at that field's level.
- **pvAccess.** The record is checked at the level of its value (`VAL`,
  level 0). Without read access, GET, MONITOR and array reads get an error
  status (`Get not permitted (access security)`). Without write access, PUT,
  PUT_GET and array writes get `Put not permitted (access security)`. RPC
  services are not records and are not checked.
- **Group PVs.** A client gets the lowest access of the group's member
  records.
- **Aliases** use their record's group.
- Search replies are not filtered: clients still find the names they may
  not read, as in EPICS.

## Not implemented yet

- `INPA`..`INPL` and `CALC`. These are accepted with a warning, but a rule
  with `CALC` never applies, which is what EPICS does while the inputs are
  not connected.
- `TRAPWRITE`: accepted with a warning; puts are not logged.
- The Secure PVA rule conditions `METHOD`, `AUTHORITY` and `PROTOCOL`: a
  rule that uses them never applies.
- Reloading the file while the IOC runs (`asInit` after `iocInit`).
- The shell commands `asprules`, `ascar` and `asprobe`.
- Changing the access of channels that are already open. A CA client's
  rights are fixed when it creates the channel, and CA names are fixed with
  the first channel.

## Tests

- `make test-access-security`:
  - `tests/AccessSecurityTest.cpp`: the grammar and its errors, rule
    matching, DEFAULT, and the IOC's access by `ASG`, alias and group PV.
  - `tests/access_security_test.py`: `paras-ioc` with an `st.cmd`. It
    checks CA rights per user, host, level, alias and DEFAULT, a refused CA
    put, pvAccess GET and PUT for `ca` and anonymous clients, and that a bad
    file stops iocInit.
