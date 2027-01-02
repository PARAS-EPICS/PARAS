#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Check the PARAS commenting rules (docs/COMMENTING.md) on C and C++ files.

usage: tools/check_comments.py [--strict] [--list] [PATH...]
  PATH      files or folders (default: the current folder); build/, lib/,
            include/ and thirdparty/ folders are skipped. The headers of the
            PARAS base this tool belongs to are always read (not checked), so
            overrides of its documented classes count as documented.
  --list    print every finding (default: a count per rule and per folder)
  --strict  exit 1 when anything is missing (CI uses this)

Rules checked:
  R1  every file starts with a Doxygen file block: /** @file NAME @brief ... */
  R2  every class, struct, union and enum has a Doxygen comment just above it
  R3  every function definition (body in the file) has a Doxygen comment just
      above it (/** ... */ or /// lines), or its declaration in a header has
      one (Doxygen joins the two), or it overrides a documented function of
      a base class (Doxygen copies that documentation). Comments inside function bodies stay plain
      // comments and are not checked.
"""
import os, re, sys

SKIP_DIRS = {'build', 'lib', 'include', 'thirdparty', '.git', 'bin', 'O.linux-x86_64'}
EXTS = ('.c', '.cpp', '.cc', '.h', '.hpp')
DECL_HEAD = re.compile(
    r'^\s*(?:template\s*<.*>\s*)?(?:typedef\s+)?(?:(?:class|struct|union)\b|enum\b)[^()=]*$', re.S)


class Scope:
    """Brace scopes of one file: which '{' opens a type, a namespace or a body."""

    def __init__(self):
        self.in_block = False
        self.raw = None
        self.stack = []              # 'ns', 'type', 'body'
        self.pending = ''
        self.start = None            # line where the pending statement began
        self.pp = []
        self.found = []              # (kind, line, text)
        self.names = []              # class name per open scope ('' if none)
        self.decls = []              # (class, function, line) declarations

    def decl_level(self):
        return all(k != 'body' for k in self.stack)

    def kind(self):
        p = self.pending
        p = re.sub(r'__attribute__\s*\(\(.*?\)\)', ' ', p, flags=re.S)
        p = re.sub(r'\balignas\s*\(.*?\)', ' ', p, flags=re.S)
        p = re.sub(r'\bPARAS_\w+\s*\(.*?\)', ' ', p, flags=re.S)
        if re.search(r'\bnamespace\b[^()=;]*$', p) and '(' not in p:
            return 'ns'
        if re.search(r'\bextern\s*"C"\s*$', p):
            return 'ns'
        if '=' in p and not re.search(r'\boperator\s*[=!<>+\-*/]*=', p):
            return 'init'
        if DECL_HEAD.match(p):
            return 'type'
        return 'body'

    def add(self, ch, ln):
        if not ch.isspace() and self.start is None:
            self.start = ln
        self.pending += ch

    def reset(self):
        self.pending = ''
        self.start = None

    def feed(self, code, ln, cont):
        if self.raw is not None:
            end = code.find(')' + self.raw + '"')
            if end < 0:
                return False
            code = code[end + len(self.raw) + 2:]
            self.raw = None
        s = code.strip()
        if not self.in_block and (cont or s.startswith('#')):
            d = re.match(r'#\s*(\w+)', s)
            d = d.group(1) if d and not cont else ''
            if d in ('if', 'ifdef', 'ifndef'):
                self.pp.append([list(self.stack), None])
            elif d in ('else', 'elif') and self.pp:
                if self.pp[-1][1] is None:
                    self.pp[-1][1] = list(self.stack)
                self.stack = list(self.pp[-1][0])
            elif d == 'endif' and self.pp:
                top = self.pp.pop()
                if top[1] is not None:
                    self.stack = top[1]
            return code.rstrip().endswith('\\')
        i, n = 0, len(code)
        while i < n:
            c = code[i]
            if self.in_block:
                j = code.find('*/', i)
                if j < 0:
                    return False
                self.in_block = False
                i = j + 2
                continue
            if code.startswith('//', i):
                break
            if code.startswith('/*', i):
                self.in_block = True
                i += 2
                continue
            m = re.match(r'(?:u8|u|U|L)?R"([^(\s]*)\(', code[i:])
            if m:
                end = code.find(')' + m.group(1) + '"', i + m.end())
                self.add('"', ln)
                if end < 0:
                    self.raw = m.group(1)
                    return False
                i = end + len(m.group(1)) + 2
                continue
            if c in '"\'':
                j = i + 1
                while j < n and code[j] != c:
                    j += 2 if code[j] == '\\' else 1
                lit = code[i:j + 1]
                for ch in (' "C" ' if lit == '"C"' else ' "" '):
                    self.add(ch, ln)
                i = j + 1
                continue
            if c == '{':
                k = self.kind()
                if self.decl_level() and self.start is not None:
                    text = ' '.join(self.pending.split())[:100]
                    cls = next((x for x in reversed(self.names[:len(self.stack)]) if x), '')
                    if k == 'type':
                        self.found.append(('R2', self.start, text, cls))
                    elif k == 'body' and '(' in self.pending:
                        self.found.append(('R3', self.start, text, cls))
                nm = ''
                if k == 'type':
                    mm = re.search(r'\b(?:class|struct|union)\s+(?:\w+\s+)*?(\w+)\s*(?:final\s*)?(?::[^{]*)?$',
                                   self.pending.strip())
                    nm = mm.group(1) if mm else ''
                    bm = re.search(r'\b' + re.escape(nm) + r'\s*(?:final\s*)?:(?!:)(.*)$', self.pending.strip(), re.S) if nm else None
                    if bm:
                        bases = re.findall(r'(?:public|protected|private|virtual|\s|,|^)+([\w:]+)\s*(?:<[^{]*?>)?', bm.group(1))
                        BASES.setdefault(nm, set()).update(b.split('::')[-1] for b in bases if b)
                self.stack.append('body' if k in ('body', 'init') else k)
                del self.names[len(self.stack) - 1:]
                self.names += [''] * (len(self.stack) - 1 - len(self.names)) + [nm]
                self.reset()
            elif c == '}':
                if self.stack:
                    self.stack.pop()
                del self.names[len(self.stack):]
                self.reset()
            elif c == ';':
                if self.decl_level() and self.start is not None and '(' in self.pending:
                    mm = re.search(r'(~?\w+|operator\s*\S+?)\s*\(', self.pending)
                    if mm:
                        cls = next((x for x in reversed(self.names[:len(self.stack)]) if x), '')
                        self.decls.append((cls, mm.group(1), self.start))
                self.reset()
            else:
                self.add(c, ln)
                if c == ':' and re.search(r'(?:^|[;\s])(?:public|private|protected|signals|slots|Q_SLOTS|Q_SIGNALS)\s*:$',
                                         self.pending) and not self.pending.endswith('::'):
                    self.reset()           # an access specifier, not part of a declaration
            i += 1
        return False


def documented(lines, at):
    """Is there a Doxygen comment just above line index `at`?"""
    k = at - 1
    while k >= 0 and re.match(r'\s*(template\s*<.*>\s*)?$', lines[k]) and lines[k].strip():
        k -= 1                                  # a lone template<...> line
    if k < 0:
        return False
    s = lines[k].strip()
    if s.startswith(('///', '//!')):
        return True
    if s.endswith('*/'):
        while k >= 0 and '/*' not in lines[k]:
            k -= 1
        return k >= 0 and re.search(r'/\*[*!](?!\*)', lines[k]) is not None
    return False


DOCUMENTED = set()      # (class, function) documented at a declaration
BASES = {}              # class -> its base classes (for overrides: Doxygen copies
                        # the base class's documentation to an override)


def scan(path):
    txt = open(path, encoding='utf-8', errors='replace').read()
    lines = txt.split('\n')
    sc = Scope()
    cont = False
    for ln, l in enumerate(lines):
        cont = sc.feed(l.rstrip('\r'), ln, cont)
    for cls, fn, ln in sc.decls:
        end = ln
        while end < len(lines) and ';' not in lines[end]:
            end += 1
        trailing = end < len(lines) and '///<' in lines[end]
        if documented(lines, ln) or trailing:
            DOCUMENTED.add((cls, fn))
    for rule, ln, text, cls in sc.found:
        if rule == 'R3' and documented(lines, ln):
            dn = definition_name(text)
            if dn:
                DOCUMENTED.add((dn[0] or cls, dn[1]))
    return txt, lines, sc


def inherited(cls, fn, seen=None):
    """Is `fn` documented in class `cls` or in one of its base classes?"""
    seen = seen or set()
    if cls in seen:
        return False
    seen.add(cls)
    if (cls, fn) in DOCUMENTED:
        return True
    return any(inherited(b, fn, seen) for b in BASES.get(cls, ()))


def definition_name(text):
    m = re.search(r'(?:(\w+)\s*::\s*)?(~?\w+|operator\s*[^\s(]+)\s*\(', text)
    if not m:
        return None
    return (m.group(1) or '', m.group(2))


def check_file(path, pre):
    txt, lines, sc = pre
    lines = txt.split('\n')
    out = []
    head = '\n'.join(lines[:400])
    m = re.search(r'/\*\*(?:(?!\*/).)*@file\b(?:(?!\*/).)*\*/', head, re.S)
    if not m or '@brief' not in m.group(0):
        out.append(('R1', 1, 'no /** @file ... @brief ... */ block at the top'))
    for rule, ln, text, cls in sc.found:
        dn = definition_name(text) if rule == 'R3' else None
        if dn and (dn in DOCUMENTED or inherited(dn[0] or cls, dn[1])):
            continue
        if not documented(lines, ln):
            out.append((rule, ln + 1, text))
    return out


def files(paths):
    for p in paths:
        if os.path.isfile(p):
            if p.endswith(EXTS):
                yield p
            continue
        for root, dirs, names in os.walk(p):
            dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS and not d.startswith(('.', 'O.')))
            for n in sorted(names):
                if n.endswith(EXTS) and not n.startswith(('moc_', 'ui_', 'qrc_')):
                    yield os.path.join(root, n)


def main():
    args = sys.argv[1:]
    strict = '--strict' in args
    listing = '--list' in args
    paths = [a for a in args if not a.startswith('--')] or ['.']
    per_rule, per_dir, total, nfiles = {}, {}, 0, 0
    # PARAS base itself is always read (not reported), so a TOP's overrides of
    # base classes (DeviceSupport, Driver, ...) count as documented.
    base = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    wanted = set(os.path.abspath(f) for f in files(paths))
    for f in files([base]):
        if os.path.abspath(f) not in wanted and f.endswith(('.h', '.hpp')):
            scan(f)
    pre = [(f, scan(f)) for f in files(paths)]
    for f, p in pre:
        nfiles += 1
        for rule, ln, text in check_file(f, p):
            total += 1
            per_rule[rule] = per_rule.get(rule, 0) + 1
            d = os.path.dirname(f) or '.'
            per_dir[d] = per_dir.get(d, 0) + 1
            if listing:
                print('%s:%d: %s %s' % (f, ln, rule, text))
    if not listing:
        for d in sorted(per_dir):
            print('%5d  %s' % (per_dir[d], d))
    print('%d files, %d missing (R1 file block %d, R2 types %d, R3 functions %d)' % (
        nfiles, total, per_rule.get('R1', 0), per_rule.get('R2', 0), per_rule.get('R3', 0)))
    return 1 if strict and total else 0


if __name__ == '__main__':
    sys.exit(main())
