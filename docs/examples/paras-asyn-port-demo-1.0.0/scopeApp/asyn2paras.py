#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""asyn2paras.py: convert the records of an asyn .db to PARAS DTYP "Driver".

    python3 asyn2paras.py upstream.db > ported.db

    DTYP "asynInt32" / "asynFloat64" / "asynOctetRead" / "asynOctetWrite" /
         "asynFloat64ArrayIn" / "asynFloat64ArrayOut" / "asynInt32ArrayIn" ...
                                                         -> DTYP "Driver"
    INP/OUT "@asyn($(PORT),$(ADDR),$(TIMEOUT))PARAM"     -> "@$(PORT) PARAM"

Everything else is copied unchanged. A record this tool cannot convert
(asynUInt32Digital with a mask, asynRecord, a fixed address other than 0) is
kept and listed on stderr: port it by hand. Exit status 1 when one was found.
Works on Python 3.6 and later.
"""
import re
import sys

# The asyn DTYPs that map one-to-one onto PARAS "Driver" records: each
# reads or writes one parameter of the port by name, which is exactly what
# a DTYP "Driver" link does.
CONVERT = {
    "asynInt32", "asynFloat64", "asynOctetRead", "asynOctetWrite", "asynOctetCmdResponse",
    "asynInt8ArrayIn", "asynInt8ArrayOut", "asynInt16ArrayIn", "asynInt16ArrayOut",
    "asynInt32ArrayIn", "asynInt32ArrayOut", "asynFloat32ArrayIn", "asynFloat32ArrayOut",
    "asynFloat64ArrayIn", "asynFloat64ArrayOut", "asynInt64",
}
# Regular expressions for the three lines that matter: a record's header,
# its DTYP field and an "@asyn(" INP/OUT link.
RECORD = re.compile(r'^\s*record\(\s*(\w+)\s*,\s*"([^"]+)"\s*\)')
DTYP = re.compile(r'(field\(\s*DTYP\s*,\s*")([^"]*)("\s*\))')
LINK = re.compile(r'field\(\s*(?:INP|OUT)\s*,\s*"@asyn\(')


# "@asyn(PORT,ADDR,TIMEOUT)PARAM" -> port, address and parameter name.
# PARAS drivers have no addresses, so only address 0 converts.
def split_link(text):
    """'$(PORT),$(ADDR),$(TIMEOUT))PARAM' -> ([port, addr, timeout], 'PARAM', rest)
    with the macros' own parentheses counted; None when unbalanced."""
    depth, args, cur = 0, [], ""
    for i, c in enumerate(text):
        if c == "(":
            depth += 1
        elif c == ")":
            if depth == 0:
                args.append(cur.strip())
                tail = text[i + 1:]
                q = tail.find('"')
                if q < 0:
                    return None
                return args, tail[:q].strip(), tail[q:]
            depth -= 1
        elif c == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
            continue
        cur += c
    return None


# Reads the .db line by line, remembering the current record: its DTYP is
# replaced when it is one of CONVERT, its link rewritten; everything else
# is copied as it is. Records that cannot be converted are listed.
def convert(lines):
    out, problems, rec, rtype, dtyp_ok = [], [], None, None, True
    for n, line in enumerate(lines, 1):
        m = RECORD.match(line)
        if m:
            rtype, rec, dtyp_ok = m.group(1), m.group(2), True
            if rtype == "asyn":
                problems.append("%d: %s: asynRecord has no PARAS equivalent (drop it)" % (n, rec))
        d = DTYP.search(line)
        if d:
            if d.group(2) in CONVERT:
                line = DTYP.sub(r'\1Driver\3', line)
            elif d.group(2).startswith("asyn"):
                dtyp_ok = False
                problems.append("%d: %s: DTYP %s not converted" % (n, rec, d.group(2)))
        k = LINK.search(line)
        if k and dtyp_ok:
            parts = split_link(line[k.end():])
            if parts is None or not parts[1]:
                problems.append("%d: %s: cannot read the @asyn link" % (n, rec))
            else:
                args, param, rest = parts
                port, addr = args[0], args[1] if len(args) > 1 else "0"
                if addr not in ("0", "$(ADDR)", "$(ADDR=0)"):
                    problems.append("%d: %s: address %s: one PARAS driver per address, or name it in PARAM"
                                    % (n, rec, addr))
                line = line[:k.end() - len("asyn(")] + port + " " + param + rest
        out.append(line)
    return out, problems


def main():
    if len(sys.argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    with open(sys.argv[1]) as f:
        lines = f.readlines()
    out, problems = convert(lines)
    sys.stdout.write("# Converted from %s by asyn2paras.py (asyn DTYP -> DTYP \"Driver\").\n" % sys.argv[1])
    sys.stdout.writelines(out)
    for p in problems:
        sys.stderr.write("asyn2paras: line " + p + "\n")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
