<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Generic structure records

A `structure` record is a pvData structure defined field by field in the
database (PVA only). Each field has a path, a type and an initial value:

```
record(structure, "LLRF:CAV1:STATE") {
    field(DTYP, "Soft Channel")
    field(measurement.FPWR, double, 0)
    field(status.LOCK,      bool,   false)
    field(names,            string[], "\"a,b\", c")
    field(p[0].x,           double, 1)
    field(p[1].x,           double, 2)
}
```

## Field paths

    path    = segment { "." segment }
    segment = name [ "[" digits "]" ]
    name    = (letter | "_") { letter | digit | "_" }

An indexed segment (`p[0]`) makes a structure array; the last segment has
no index (use a `double[]` or `string[]` field for a value array).

The paths must describe one consistent schema, else the record does not
load:

- a name is either a leaf or a structure (`position` and `position.x`
  conflict);
- a structure is either a structure array or a plain structure (`p[0].x`
  and `p.y` conflict);
- in a structure array, a leaf has the same type in every element
  (`p[0].x` double and `p[1].x` int32 conflict); elements may have
  different leaves.

## Types and values

| Type | Value |
| --- | --- |
| `double` | a number (decimal, exponent, or 0x hex) |
| `int32`, `int64` | an integer in range (decimal or 0x hex) |
| `bool` | 1/0, true/false, yes/no, on/off (any case) |
| `string` | any text |
| `double[]` | comma-separated numbers; empty text = empty array |
| `string[]` | comma-separated items; an item in double quotes may contain commas and `\"` |

A value that does not match its type fails the record's load, with the
record, field and text in the error. The IOC fields `DTYP`, `SCAN`, `INP`,
`OUT`, `FLNK`, `EVNT`, `TSE` and `PINI`, written without a type, configure
the record and are not part of the structure.

`structureArray` is a fixed test schema (`positions[]` x y z, `status`); it
ignores typed fields (with a warning). For your own schema use `structure`.
