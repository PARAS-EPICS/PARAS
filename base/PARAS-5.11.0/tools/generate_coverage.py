#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""PARAS Linux coverage report (gcov JSON based).

Reads every .gcno under the build directory with `gcov --json-format
--stdout --branch-probabilities`, merges the results per source file and
writes:

  coverage/index.html                       summary + per-file table
  coverage/files/<path>.html                annotated source, missed lines
  coverage/PARAS_code_coverage_by_file.csv  per-file numbers
  coverage/PARAS_code_coverage_report.json  summary, files, uncovered functions
  coverage/coverage.info                    lcov tracefile (IDEs, Codecov, genhtml)
  coverage/summary.md                       Markdown summary (also appended to
                                            $GITHUB_STEP_SUMMARY when set)

MC/DC with Clang/LLVM (Clang 18+): `make OS=LINUX coverage-mcdc` builds with
-fprofile-instr-generate -fcoverage-mapping -fcoverage-mcdc, merges the
.profraw files and passes --llvm-lcov / --llvm-json here. Lines, branches and
functions then come from llvm-cov (source-level branch conditions, not gcov's
object-code edges), and MC/DC from llvm-cov's per-decision records: a
condition is covered when the tests contain an independence pair for it
(unique-cause MC/DC, as in DO-178C). Clang 18 instruments decisions of up to
6 conditions; larger decisions are reported as branches only.

MC/DC (condition coverage): build with GCC 14+ and -fcondition-coverage, then
pass --conditions (and --gcov gcov-14). gcov then reports, for every boolean
expression, which conditions were not shown to independently affect the
outcome as true and as false (masking MC/DC). The report adds a Conditions
column, per-line condition annotations and an uncovered-condition list.

Compared with the earlier per-.cpp gcov text parsing:
  * Project headers are included. Inline header code (e.g. the shared value
    alarm evaluator in RecordSupport/ValueAlarmSupport.h) was invisible.
  * Header counts are merged across all translation units, test objects
    included: at -O0 an inline function is emitted in every object that uses
    it and the linker keeps one copy, so its counts land in whichever object
    won. Test sources themselves are never reported.
  * Branches raised only by C++ exception edges ("throw" branches) are not
    counted; they are compiler-generated and made the branch figure
    meaningless.
  * The number of passing tests comes from the test log, not a constant.
  * --fail-under-* turn the report into a CI gate.
"""
import base64
import argparse
import collections
import csv
import html
import json
import os
import re
import subprocess
import sys
from pathlib import Path

# tools/modbus: the Modbus TCP device simulator, a test tool (not product code).
EXCLUDED_PREFIXES = ('tests/', 'build/', 'Demo/', 'tools/modbus/')
JUSTIFICATION_FILE = 'tests/mcdc_justified.txt'


def logo_html():
    """The PARAS logo (docs/images/paras-logo.png) at the top of every page, embedded."""
    logo = Path(__file__).resolve().parent.parent / 'docs' / 'images' / 'paras-logo.png'
    if not logo.exists():
        return ''
    return ('<p style="text-align:center"><img alt="PARAS" width="96" src="data:image/png;base64,%s"></p>'
            % base64.b64encode(logo.read_bytes()).decode('ascii'))


def load_justifications(root):
    """tests/mcdc_justified.txt: 'path:LINE  reason' or 'path:/regex/  reason'
    (decisions whose source line matches). Blank lines and # comments ignored."""
    out = []
    f = root / JUSTIFICATION_FILE
    if not f.is_file():
        return out
    for raw in f.read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        where, _, reason = line.partition('  ')
        path, _, sel = where.partition(':')
        if sel.startswith('/') and sel.endswith('/') and len(sel) > 1:
            out.append((path, re.compile(sel[1:-1]), reason.strip()))
        elif sel.isdigit():
            out.append((path, int(sel), reason.strip()))
    return out


def apply_justifications(root, data, rules):
    """Mark the uncovered conditions of justified decisions. Returns
    {path: justified condition count} and the list of applied entries."""
    justified, applied = collections.Counter(), []
    sources = {}
    for path, sel, reason in rules:
        fd = data.get(path)
        if fd is None:
            continue
        if path not in sources:
            sources[path] = (root / path).read_text(errors='replace').splitlines()
        for (line, index), cond in fd.conditions.items():
            text = sources[path][line - 1] if 0 < line <= len(sources[path]) else ''
            hit = sel == line if isinstance(sel, int) else bool(sel.search(text))
            if hit and cond[1]:
                justified[path] += len(cond[1])
                applied.append({'file': path, 'line': line, 'conditions': len(cond[1]), 'reason': reason})
                cond.append('justified')
    return justified, applied


def run_gcov(root, gcno, gcov='gcov', conditions=False):
    """Return the parsed gcov JSON documents for one .gcno."""
    cmd = [gcov, '--json-format', '--stdout', '--branch-probabilities']
    if conditions:
        cmd.append('--conditions')
    cmd += ['--object-directory', str(gcno.parent), str(gcno)]
    result = subprocess.run(cmd, cwd=root, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True, check=False)
    docs = []
    for line in result.stdout.splitlines():
        line = line.strip()
        if line.startswith('{'):
            try:
                docs.append(json.loads(line))
            except json.JSONDecodeError:
                pass
    return docs, result.returncode, result.stderr


def project_path(root, name):
    """Map a gcov file name to a project-relative path, or None to skip."""
    path = Path(name)
    if not path.is_absolute():
        path = (root / path)
    try:
        rel = path.resolve().relative_to(root).as_posix()
    except ValueError:
        return None                       # system / toolchain headers
    if rel.startswith(EXCLUDED_PREFIXES) or not (root / rel).is_file():
        return None
    return rel


class FileData:
    def __init__(self):
        self.lines = {}                   # line -> max count
        self.branches = {}                # (line, index) -> max count
        self.functions = {}               # (start, name) -> [count, end, lines]
        # (line, index) -> [outcomes, set of uncovered outcomes]. An outcome
        # is ('T', term) or ('F', term): the term was never shown to
        # independently decide the expression as true / as false.
        self.conditions = {}

    def add(self, entry):
        for line in entry.get('lines', []):
            number = line['line_number']
            self.lines[number] = max(self.lines.get(number, 0), line['count'])
            index = 0
            for branch in line.get('branches', []):
                if branch.get('throw'):
                    continue
                key = (number, index)
                self.branches[key] = max(self.branches.get(key, 0), branch['count'])
                index += 1
            for cindex, cond in enumerate(line.get('conditions', [])):
                missing = set(('T', t) for t in cond.get('not_covered_true', []))
                missing |= set(('F', t) for t in cond.get('not_covered_false', []))
                key = (number, cindex)
                current = self.conditions.get(key)
                if current is None:
                    self.conditions[key] = [cond.get('count', 0), missing]
                else:
                    # Same expression seen in another translation unit: an
                    # outcome counts as covered if any unit covered it.
                    current[0] = max(current[0], cond.get('count', 0))
                    current[1] &= missing
        for fn in entry.get('functions', []):
            key = (fn['start_line'], fn['demangled_name'])
            current = self.functions.get(key)
            count = fn['execution_count']
            if current is None:
                self.functions[key] = [count, fn['end_line']]
            else:
                current[0] = max(current[0], count)


def load_llvm(root, lcov_path, json_path):
    """Lines, branches and functions from `llvm-cov export -format=lcov`,
    MC/DC decisions from `llvm-cov export` JSON (mcdc_records)."""
    data = collections.defaultdict(FileData)
    rel = None
    fn_start = {}
    for raw in Path(lcov_path).read_text(errors='replace').splitlines():
        tag, _, val = raw.partition(':')
        if tag == 'SF':
            rel = project_path(root, val)
            fn_start = {}
        elif rel is None:
            continue
        elif tag == 'DA':
            n, c = val.split(',')[:2]
            fd = data[rel]
            fd.lines[int(n)] = max(fd.lines.get(int(n), 0), int(c))
        elif tag == 'FN':
            n, name = val.split(',', 1)
            fn_start[name] = int(n)
        elif tag == 'FNDA':
            c, name = val.split(',', 1)
            key = (fn_start.get(name, 0), name)
            cur = data[rel].functions.get(key)
            data[rel].functions[key] = [max(int(c), cur[0] if cur else 0), fn_start.get(name, 0)]
        elif tag == 'BRDA':
            n, block, branch, c = val.split(',')
            key = (int(n), int(block) * 1000 + int(branch))
            data[rel].branches[key] = max(data[rel].branches.get(key, 0), 0 if c == '-' else int(c))
    # function end lines: the last instrumented line before the next function
    for fd in data.values():
        starts = sorted(set(s for s, _ in fd.functions))
        last = max(fd.lines) if fd.lines else 0
        for key, v in fd.functions.items():
            later = [s for s in starts if s > key[0]]
            v[1] = (later[0] - 1) if later else last
    if json_path:
        doc = json.loads(Path(json_path).read_text())
        for export in doc.get('data', []):
            for f in export.get('files', []):
                r = project_path(root, f['filename'])
                if r is None:
                    continue
                for rec in f.get('mcdc_records', []):
                    # One record per decision and instantiation; the same
                    # decision (same source range) seen twice is merged.
                    line, covered = rec[0], rec[-1]   # one flag per condition
                    key = (line, rec[1] * 10000 + rec[3])
                    missing = set(('C', i + 1) for i, ok in enumerate(covered) if not ok)
                    cur = data[r].conditions.get(key)
                    if cur is None:
                        data[r].conditions[key] = [len(covered), missing]
                    else:
                        cur[1] &= missing
    return data


def parse_test_log(path):
    if not path or not Path(path).is_file():
        return None
    passed, failed = [], []
    for line in Path(path).read_text(errors='replace').splitlines():
        match = re.match(r'^(\w+): PASS\b', line)
        if match:
            passed.append(match.group(1))
        elif re.search(r'\bFAIL(ED)?\b', line) and not line.startswith('make'):
            failed.append(line.strip()[:160])
    return {'passed': sorted(set(passed)), 'failure_lines': failed}


def pct(part, total):
    return round(100.0 * part / total, 2) if total else 0.0


def file_rows(data):
    rows = []
    for path, fd in sorted(data.items()):
        lines = len(fd.lines)
        covered = sum(1 for c in fd.lines.values() if c > 0)
        branches = len(fd.branches)
        taken = sum(1 for c in fd.branches.values() if c > 0)
        functions = len(fd.functions)
        called = sum(1 for v in fd.functions.values() if v[0] > 0)
        cond_total = sum(c[0] for c in fd.conditions.values())
        cond_covered = cond_total - sum(len(c[1]) for c in fd.conditions.values())
        if lines == 0:
            continue
        rows.append({
            'file': path,
            'line_covered': covered, 'lines': lines, 'line_pct': pct(covered, lines),
            'branches_taken': taken, 'branches': branches,
            'branch_taken_pct': pct(taken, branches) if branches else None,
            'functions_called': called, 'functions': functions,
            'function_pct': pct(called, functions) if functions else None,
            'conditions_covered': cond_covered, 'conditions': cond_total,
            'condition_pct': pct(cond_covered, cond_total) if cond_total else None,
        })
    rows.sort(key=lambda r: (r['line_pct'], -r['lines']))
    return rows


def uncovered_functions(data, limit):
    out = []
    for path, fd in data.items():
        for (start, name), (count, end) in fd.functions.items():
            if count:
                continue
            size = sum(1 for n in fd.lines if start <= n <= end)
            if size:
                out.append({'file': path, 'line': start, 'function': name, 'lines': size})
    out.sort(key=lambda f: -f['lines'])
    return out[:limit]


def uncovered_conditions(data, limit):
    """Expressions with MC/DC gaps (not justified), largest gap first."""
    out = []
    for path, fd in data.items():
        for (line, index), cond in fd.conditions.items():
            total, missing = cond[0], cond[1]
            if missing and 'justified' not in cond[2:]:
                out.append({'file': path, 'line': line, 'expression': index,
                            'outcomes': total, 'uncovered': len(missing),
                            'not_true': sorted(t for k, t in missing if k == 'T'),
                            'not_false': sorted(t for k, t in missing if k == 'F'),
                            'no_pair': sorted(t for k, t in missing if k == 'C')})
    out.sort(key=lambda c: (-c['uncovered'], c['file'], c['line']))
    return out[:limit]


def condition_note(fd, line):
    """'covered/total' for a line, and a hover text naming the missing terms."""
    total = covered = 0
    parts = []
    for (number, index), cond in sorted(fd.conditions.items()):
        count, missing = cond[0], cond[1]
        if number != line:
            continue
        total += count
        covered += count - len(missing)
        if missing and 'justified' in cond[2:]:
            parts.append('expr %d: justified (%s)' % (index, JUSTIFICATION_FILE))
        elif missing:
            t = [str(x) for k, x in sorted(missing) if k == 'T']
            f = [str(x) for k, x in sorted(missing) if k == 'F']
            text = 'expr %d:' % index
            if t:
                text += ' term(s) %s never independently true' % ','.join(t)
            if f:
                text += ' term(s) %s never independently false' % ','.join(f)
            c = [str(x) for k, x in sorted(missing) if k == 'C']
            if c:
                text += ' condition(s) %s: no independence pair' % ','.join(c)
            parts.append(text)
    return total, covered, '; '.join(parts)


def write_lcov(path, data):
    with path.open('w') as stream:
        for name, fd in sorted(data.items()):
            stream.write('TN:\nSF:%s\n' % name)
            for (start, fname), (count, _end) in sorted(fd.functions.items()):
                stream.write('FN:%d,%s\n' % (start, fname))
            for (start, fname), (count, _end) in sorted(fd.functions.items()):
                stream.write('FNDA:%d,%s\n' % (count, fname))
            stream.write('FNF:%d\nFNH:%d\n' % (
                len(fd.functions), sum(1 for v in fd.functions.values() if v[0])))
            for (line, index), count in sorted(fd.branches.items()):
                stream.write('BRDA:%d,0,%d,%d\n' % (line, index, count))
            stream.write('BRF:%d\nBRH:%d\n' % (
                len(fd.branches), sum(1 for c in fd.branches.values() if c)))
            for line, count in sorted(fd.lines.items()):
                stream.write('DA:%d,%d\n' % (line, count))
            stream.write('LF:%d\nLH:%d\nend_of_record\n' % (
                len(fd.lines), sum(1 for c in fd.lines.values() if c)))


STYLE = '''body{font-family:system-ui,sans-serif;margin:2rem;max-width:1200px;color:#1b1b1b;background:#fff}
table{border-collapse:collapse;width:100%}th,td{border-bottom:1px solid #ddd;padding:.35rem .5rem;text-align:left}
th{position:sticky;top:0;background:#f3f3f3}td.n{text-align:right;font-variant-numeric:tabular-nums}
.bar{display:inline-block;height:.6rem;background:#2e7d32;vertical-align:middle}.bg{display:inline-block;width:80px;height:.6rem;background:#e57373}
.note{padding:1rem;background:#f5f5f5;border-radius:8px}a{color:#0b57d0}
pre{margin:0;font-size:12px;line-height:1.35}.src td{border:0;padding:0 .5rem;white-space:pre;font-family:ui-monospace,monospace;font-size:12px}
tr.miss td{background:#fde7e7}tr.hit td.c{color:#2e7d32}tr.miss td.c{color:#b3261e;font-weight:600}
@media (prefers-color-scheme:dark){body{color:#e6e6e6;background:#161616}th{background:#262626}.note{background:#222}
a{color:#8ab4f8}tr.miss td{background:#4a1f1f}th,td{border-color:#333}}'''


def bar(value):
    if value is None:
        return '&mdash;'
    width = int(round(0.8 * value))
    return ('<span class="bg"><span class="bar" style="width:%dpx"></span></span> %.1f%%'
            % (width, value))


def write_file_page(root, out_dir, row, fd):
    source = (root / row['file']).read_text(errors='replace').splitlines()
    branch_by_line = collections.defaultdict(lambda: [0, 0])
    for (line, _), count in fd.branches.items():
        branch_by_line[line][1] += 1
        branch_by_line[line][0] += count > 0
    body = []
    for number, text in enumerate(source, 1):
        count = fd.lines.get(number)
        cls = '' if count is None else (' class="hit"' if count else ' class="miss"')
        shown = '' if count is None else str(count)
        br = branch_by_line.get(number)
        brtext = '' if not br else '%d/%d' % (br[0], br[1])
        ctotal, ccovered, cnote = condition_note(fd, number)
        ctext = '' if not ctotal else '%d/%d' % (ccovered, ctotal)
        if cnote:
            ctext = '<span title="%s" style="color:#b3261e;font-weight:600">%s</span>' % (
                html.escape(cnote), ctext)
        body.append('<tr%s id="L%d"><td class="n">%d</td><td class="c n">%s</td><td class="n">%s</td>'
                    '<td class="n">%s</td><td>%s</td></tr>'
                    % (cls, number, number, shown, brtext, ctext, html.escape(text)))
    page = out_dir / 'files' / (row['file'].replace('/', '__') + '.html')
    page.parent.mkdir(parents=True, exist_ok=True)
    page.write_text('''<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>%s coverage</title>
<style>%s</style></head><body>%s<p><a href="../index.html">&larr; PARAS coverage</a></p>
<h1>%s</h1><p>Lines %d/%d (%.1f%%) &middot; branches %d/%d &middot; functions %d/%d%s.
Red rows were never executed. The branch column counts taken/total branch outcomes on that line.
The condition column counts MC/DC outcomes covered/total; hover a red entry to see which terms
were never shown to independently decide the expression.</p>
<table class="src"><thead><tr><th>Line</th><th>Count</th><th>Branches</th><th>Conditions</th><th>Source</th></tr></thead><tbody>%s</tbody></table></body></html>'''
                    % (html.escape(row['file']), STYLE, logo_html(), html.escape(row['file']),
                       row['line_covered'], row['lines'], row['line_pct'],
                       row['branches_taken'], row['branches'],
                       row['functions_called'], row['functions'],
                       '' if not row['conditions'] else ' &middot; conditions %d/%d' % (
                           row['conditions_covered'], row['conditions']),
                       '\n'.join(body)))
    return 'files/' + page.name


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', default='build/LINUX')
    parser.add_argument('--output-dir', default='coverage')
    parser.add_argument('--test-log', help='output of the instrumented test run')
    parser.add_argument('--fail-under-line', type=float, default=0.0)
    parser.add_argument('--fail-under-branch', type=float, default=0.0)
    parser.add_argument('--fail-under-condition', type=float, default=0.0,
                        help='minimum MC/DC condition coverage (needs --conditions)')
    parser.add_argument('--conditions', action='store_true',
                        help='request MC/DC data from gcov (GCC 14+, -fcondition-coverage)')
    parser.add_argument('--gcov', default='gcov', help='gcov binary matching the compiler')
    parser.add_argument('--llvm-lcov', help='llvm-cov export -format=lcov output (Clang build)')
    parser.add_argument('--llvm-json', help='llvm-cov export JSON with mcdc_records (Clang 18+)')
    parser.add_argument('--uncovered-functions', type=int, default=40,
                        help='how many of the largest never-called functions to list')
    args = parser.parse_args()

    root = Path.cwd().resolve()
    build = (root / args.build_dir).resolve()
    output = (root / args.output_dir).resolve()
    output.mkdir(parents=True, exist_ok=True)

    gcnos = [] if args.llvm_lcov else sorted(build.rglob('*.gcno'))
    if not gcnos and not args.llvm_lcov:
        print('No .gcno files under %s; was the build instrumented?' % build, file=sys.stderr)
        return 2

    data = load_llvm(root, args.llvm_lcov, args.llvm_json) if args.llvm_lcov \
        else collections.defaultdict(FileData)
    gcov_errors = 0
    for gcno in gcnos:
        docs, code, err = run_gcov(root, gcno, args.gcov, args.conditions)
        if code != 0 and not docs:
            gcov_errors += 1
            print('gcov failed for %s: %s' % (gcno, err.strip()[:200]), file=sys.stderr)
            continue
        for doc in docs:
            for entry in doc.get('files', []):
                rel = project_path(root, entry['file'])
                if rel is not None:
                    data[rel].add(entry)

    rules = load_justifications(root)
    justified, applied = apply_justifications(root, data, rules)
    rows = file_rows(data)
    for r in rows:
        r['conditions_justified'] = justified.get(r['file'], 0)
    line_total = sum(r['lines'] for r in rows)
    line_covered = sum(r['line_covered'] for r in rows)
    branch_total = sum(r['branches'] for r in rows)
    branch_taken = sum(r['branches_taken'] for r in rows)
    fn_total = sum(r['functions'] for r in rows)
    fn_called = sum(r['functions_called'] for r in rows)
    cond_total = sum(r['conditions'] for r in rows)
    cond_covered = sum(r['conditions_covered'] for r in rows)
    cond_justified = sum(r['conditions_justified'] for r in rows)
    if (args.conditions or args.llvm_json) and not cond_total:
        print('warning: --conditions given but gcov reported no condition data; '
              'build with GCC 14+ and -fcondition-coverage, and use the matching gcov',
              file=sys.stderr)
    tests = parse_test_log(args.test_log)
    missing = uncovered_functions(data, args.uncovered_functions)

    summary = {
        'scope': 'Linux host. Production sources and headers compiled into the '
                 'instrumented test suite; tests/, Demo/, the Modbus simulator (tools/modbus) and system headers excluded. '
                 'Exception-only branches excluded.',
        'source_files': len(rows),
        'line_total': line_total, 'line_covered': line_covered,
        'line_pct': pct(line_covered, line_total),
        'branch_outcomes': branch_total, 'branch_outcomes_taken': branch_taken,
        'branch_outcomes_taken_pct': pct(branch_taken, branch_total),
        'function_total': fn_total, 'function_called': fn_called,
        'function_pct': pct(fn_called, fn_total),
        'condition_outcomes': cond_total, 'condition_outcomes_covered': cond_covered,
        'condition_pct': pct(cond_covered, cond_total) if cond_total else None,
        'condition_outcomes_justified': cond_justified,
        'condition_pct_justified': (pct(cond_covered, cond_total - cond_justified)
                                    if cond_total and cond_total > cond_justified else None),
        'justification_file': JUSTIFICATION_FILE,
        'tests_passed': len(tests['passed']) if tests else None,
        'tests': tests['passed'] if tests else None,
        'gcov_errors': gcov_errors,
        'thresholds': {'line': args.fail_under_line, 'branch': args.fail_under_branch,
                       'condition': args.fail_under_condition},
        'toolchain': ('Clang/LLVM source-based coverage; branches are source-level branch '
                      'conditions; MC/DC: unique-cause, a condition is covered when an '
                      'independence pair was executed' if args.llvm_lcov else 'GCC/gcov'),
        'note': 'Not FreeRTOS/BZ10V2 target coverage and not external EPICS client interoperability.',
    }

    with (output / 'PARAS_code_coverage_by_file.csv').open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0].keys()))
        writer.writeheader()
        writer.writerows(rows)
    (output / 'PARAS_code_coverage_report.json').write_text(json.dumps(
        {'summary': summary, 'files': rows, 'uncovered_functions': missing,
         'uncovered_conditions': uncovered_conditions(data, 500),
         'justified_conditions': applied}, indent=2))
    write_lcov(output / 'coverage.info', data)

    links = {row['file']: write_file_page(root, output, row, data[row['file']]) for row in rows}
    table = ''.join(
        '<tr><td><a href="%s">%s</a></td><td>%s</td><td class="n">%d/%d</td><td>%s</td>'
        '<td class="n">%d/%d</td><td>%s</td><td class="n">%s</td></tr>' % (
            links[r['file']], html.escape(r['file']), bar(r['line_pct']),
            r['line_covered'], r['lines'], bar(r['branch_taken_pct']),
            r['branches_taken'], r['branches'], bar(r['condition_pct']),
            '&mdash;' if r['function_pct'] is None else '%d/%d' % (r['functions_called'], r['functions']))
        for r in rows)
    missing_rows = ''.join(
        '<tr><td><a href="%s#">%s</a>:%d</td><td>%s</td><td class="n">%d</td></tr>' % (
            links.get(f['file'], '#'), html.escape(f['file']), f['line'],
            html.escape(f['function']), f['lines']) for f in missing)
    gaps = uncovered_conditions(data, 80)
    gap_rows = ''.join(
        '<tr><td><a href="%s#L%d">%s</a>:%d</td><td class="n">%d/%d</td><td>%s</td></tr>' % (
            links.get(g['file'], '#'), g['line'], html.escape(g['file']), g['line'],
            g['outcomes'] - g['uncovered'], g['outcomes'],
            html.escape('; '.join(filter(None, [
                ('no independence pair: condition ' + ', '.join(map(str, g.get('no_pair', [])))) if g.get('no_pair') else '',
                ('never independently true: ' + ', '.join(map(str, g['not_true']))) if g['not_true'] else '',
                ('never independently false: ' + ', '.join(map(str, g['not_false']))) if g['not_false'] else '']))))
        for g in gaps)
    gap_section = ('<h2>MC/DC gaps (decisions with uncovered conditions, largest first)</h2>'
                   '<table><thead><tr><th>Location</th><th>Conditions covered</th><th>Missing</th>'
                   '</tr></thead><tbody>%s</tbody></table>' % gap_rows) if gap_rows else ''
    tests_text = ('%d passed' % summary['tests_passed']) if tests else 'not recorded (no --test-log)'
    (output / 'index.html').write_text('''<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>PARAS coverage</title>
<style>%s</style></head><body>%s<h1>PARAS Linux coverage</h1><div class="note">
<p><b>Lines:</b> %.2f%% (%d/%d) &middot; <b>Branches:</b> %.2f%% (%d/%d, exception edges excluded)
&middot; <b>Functions:</b> %.2f%% (%d/%d) &middot; <b>MC/DC conditions:</b> %s</p>
<p><b>Files:</b> %d production sources and headers &middot; <b>Tests:</b> %s</p>
<p>%s %s</p><p><b>Toolchain:</b> %s</p></div>
<h2>Files (lowest line coverage first)</h2><table><thead><tr><th>File</th><th>Lines</th><th>Covered</th>
<th>Branches</th><th>Taken</th><th>Conditions</th><th>Functions</th></tr></thead><tbody>%s</tbody></table>
<h2>Largest functions never called</h2><table><thead><tr><th>Location</th><th>Function</th>
<th>Lines</th></tr></thead><tbody>%s</tbody></table>%s</body></html>''' % (
        STYLE, logo_html(), summary['line_pct'], line_covered, line_total,
        summary['branch_outcomes_taken_pct'], branch_taken, branch_total,
        summary['function_pct'], fn_called, fn_total,
        (('%.2f%% (%d/%d)' % (summary['condition_pct'], cond_covered, cond_total)) +
         ((' &middot; <b>excluding justified:</b> %.2f%% (%d/%d; %d justified in %s)' % (
             summary['condition_pct_justified'], cond_covered, cond_total - cond_justified, cond_justified,
             JUSTIFICATION_FILE)) if cond_justified else '')) if cond_total
        else 'not measured (needs GCC 14 and MCDC=1, or Clang 18: make coverage-mcdc)',
        len(rows), tests_text,
        html.escape(summary['scope']), html.escape(summary['note']),
        html.escape(summary['toolchain']), table, missing_rows, gap_section))
    # Keep the previous report name working for existing links.
    (output / 'PARAS_code_coverage_report.html').write_text(
        '<!doctype html><meta http-equiv="refresh" content="0; url=index.html">'
        '<a href="index.html">PARAS coverage</a>')

    lowest = [r for r in rows if r['lines'] >= 10][:10]
    md = ['## PARAS Linux coverage', '',
          '| Metric | Covered | Total | % |', '|---|---:|---:|---:|',
          '| Lines | %d | %d | %.2f |' % (line_covered, line_total, summary['line_pct']),
          '| Branches (no exception edges) | %d | %d | %.2f |' % (
              branch_taken, branch_total, summary['branch_outcomes_taken_pct']),
          '| Functions | %d | %d | %.2f |' % (fn_called, fn_total, summary['function_pct']),
          ('| MC/DC condition outcomes | %d | %d | %.2f |' % (
              cond_covered, cond_total, summary['condition_pct']) +
           ('\n| MC/DC excluding justified | %d | %d | %.2f |' % (
              cond_covered, cond_total - cond_justified, summary['condition_pct_justified'])
            if cond_justified else '')) if cond_total
          else '| MC/DC condition outcomes | - | - | not measured (GCC 14, `MCDC=1`) |',
          '', 'Tests: %s. Files: %d.' % (tests_text, len(rows)), '',
          '**Lowest line coverage (files with 10+ lines)**', '',
          '| File | Lines % | Covered |', '|---|---:|---:|']
    md += ['| `%s` | %.1f | %d/%d |' % (r['file'], r['line_pct'], r['line_covered'], r['lines'])
           for r in lowest]
    failures = []
    if summary['line_pct'] < args.fail_under_line:
        failures.append('line coverage %.2f%% is below the %.2f%% minimum'
                        % (summary['line_pct'], args.fail_under_line))
    if summary['branch_outcomes_taken_pct'] < args.fail_under_branch:
        failures.append('branch coverage %.2f%% is below the %.2f%% minimum'
                        % (summary['branch_outcomes_taken_pct'], args.fail_under_branch))
    if args.fail_under_condition and (summary['condition_pct'] or 0) < args.fail_under_condition:
        failures.append('MC/DC condition coverage %s is below the %.2f%% minimum'
                        % ('not measured' if summary['condition_pct'] is None
                           else '%.2f%%' % summary['condition_pct'], args.fail_under_condition))
    if tests and tests['failure_lines']:
        failures.append('test log reports failures')
    if failures:
        md += ['', '**Coverage gate failed:** ' + '; '.join(failures)]
    text = '\n'.join(md) + '\n'
    (output / 'summary.md').write_text(text)
    step_summary = os.environ.get('GITHUB_STEP_SUMMARY')
    if step_summary:
        with open(step_summary, 'a') as stream:
            stream.write(text)

    print(json.dumps({k: v for k, v in summary.items() if k != 'tests'}, indent=2))
    for failure in failures:
        print('COVERAGE GATE FAILED: ' + failure, file=sys.stderr)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
