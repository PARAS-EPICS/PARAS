#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Doxygen API documentation (HTML) of PARAS base or of any PARAS TOP.

usage: tools/api_docs.py [TOP] [--out DIR] [--doxyfile FILE] [--name NAME]
  TOP             the folder to document (default: this PARAS base)
  --out DIR       output folder (default: TOP/build/docs/api); the pages are
                  DIR/html/index.html, the warnings DIR/doxygen-warnings.log
  --doxyfile F    only write the Doxyfile to F (no doxygen run)
  --name NAME     project name shown on the pages (default: from the folder)

`make docs-api` runs this in PARAS base and in every TOP (configure/RULES_TOP).
Needs doxygen 1.9 or later; with graphviz (dot) the pages also get class and
collaboration diagrams:  sudo apt install doxygen graphviz
The comment style the pages are built from: docs/COMMENTING.md.
"""
import os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = os.path.dirname(HERE)

# Macros that choose code paths: every protocol and feature on, and every OS
# port (OSAL_IS_*), so the pages show all of the code, not one build of it.
PREDEFINED = [
    '__linux__=1', '__cplusplus=201103L',
    'PARAS_PROTO_PVA=1', 'PARAS_PROTO_CA=1', 'PARAS_PROTO_SPVA=1', 'PARAS_SPVA_STATUS=1',
    'PARAS_TLS_BACKEND_MBEDTLS=1', 'PARAS_SHELL=1', 'PARAS_SCANNER=1', 'PARAS_DRIVER=1',
    'PARAS_RECORD_NDARRAY=1', 'OSAL_IS_LINUX=1', 'OSAL_IS_FREERTOS=1', 'OSAL_IS_RTEMS=1',
    'OSAL_IS_UCOS3=1', 'OSAL_IS_ZEPHYR=1',
]

EXCLUDE_PATTERNS = [
    '*/build/*', '*/.git/*', '*/dist/*', '*/bin/*', '*/lib/*', '*/O.*/*',
    '*/thirdparty/*', '*/qtstub/*', '*/mongostub/*', '*/halstub/*',
    '*/moc_*', '*/ui_*', '*/qrc_*', '*/patches/*', '*/reports/*',
]


def version_of(top):
    for f in ('VERSION', 'configure/VERSION'):
        p = os.path.join(top, f)
        if os.path.isfile(p):
            txt = open(p).read()
            m = re.search(r'(\d+\.\d+\.\d+)', txt)
            if m:
                return m.group(1)
    m = re.search(r'-(\d+\.\d+\.\d+)$', os.path.basename(os.path.abspath(top)))
    return m.group(1) if m else ''


def project_name(top):
    name = os.path.basename(os.path.abspath(top))
    name = re.sub(r'-\d+\.\d+\.\d+$', '', name)
    return 'PARAS' if name.startswith('PARAS') else name


def brief_of(top):
    readme = os.path.join(top, 'README.md')
    if not os.path.isfile(readme):
        return ''
    for line in open(readme, encoding='utf-8', errors='replace'):
        s = line.strip()
        if s and not s.startswith(('#', '<', '[', '!', '|', '`', '-', '>')):
            s = re.sub(r'[`*_\[\]]', '', s)
            return s[:120].replace('"', "'")
    return ''


def doxyfile(top, out, name):
    have_dot = shutil.which('dot') is not None
    main = 'README.md' if os.path.isfile(os.path.join(top, 'README.md')) else ''
    tags = [
        ('PROJECT_NAME', '"%s"' % name),
        ('PROJECT_NUMBER', version_of(top)),
        ('PROJECT_BRIEF', '"%s"' % brief_of(top)),
        ('OUTPUT_DIRECTORY', out),
        ('CREATE_SUBDIRS', 'NO'),
        ('FULL_PATH_NAMES', 'YES'),
        ('STRIP_FROM_PATH', top),
        ('JAVADOC_AUTOBRIEF', 'NO'),
        ('MULTILINE_CPP_IS_BRIEF', 'NO'),
        ('MARKDOWN_SUPPORT', 'YES'),
        ('AUTOLINK_SUPPORT', 'YES'),
        ('BUILTIN_STL_SUPPORT', 'YES'),
        ('EXTRACT_ALL', 'YES'),
        ('EXTRACT_PRIVATE', 'YES'),
        ('EXTRACT_STATIC', 'YES'),
        ('EXTRACT_LOCAL_CLASSES', 'YES'),
        ('EXTRACT_ANON_NSPACES', 'YES'),
        ('CASE_SENSE_NAMES', 'YES'),
        ('SORT_MEMBER_DOCS', 'NO'),
        ('QUIET', 'YES'),
        ('WARNINGS', 'YES'),
        ('WARN_IF_UNDOCUMENTED', 'NO'),
        ('WARN_IF_DOC_ERROR', 'YES'),
        ('WARN_NO_PARAMDOC', 'NO'),
        ('WARN_LOGFILE', os.path.join(out, 'doxygen-warnings.log')),
        ('INPUT', top),
        ('INPUT_ENCODING', 'UTF-8'),
        ('FILE_PATTERNS', '*.h *.hpp *.c *.cc *.cpp *.md'),
        ('RECURSIVE', 'YES'),
        ('EXCLUDE_PATTERNS', ' '.join(EXCLUDE_PATTERNS)),
        ('EXCLUDE_SYMLINKS', 'YES'),
        ('USE_MDFILE_AS_MAINPAGE', main),
        ('SOURCE_BROWSER', 'YES'),
        ('INLINE_SOURCES', 'NO'),
        ('STRIP_CODE_COMMENTS', 'NO'),
        ('REFERENCED_BY_RELATION', 'YES'),
        ('REFERENCES_RELATION', 'YES'),
        ('ALPHABETICAL_INDEX', 'YES'),
        ('GENERATE_HTML', 'YES'),
        ('HTML_OUTPUT', 'html'),
        ('GENERATE_TREEVIEW', 'YES'),
        ('SEARCHENGINE', 'YES'),
        ('GENERATE_LATEX', 'NO'),
        ('ENABLE_PREPROCESSING', 'YES'),
        ('MACRO_EXPANSION', 'NO'),
        ('SEARCH_INCLUDES', 'YES'),
        ('PREDEFINED', ' '.join(PREDEFINED)),
        ('HAVE_DOT', 'YES' if have_dot else 'NO'),
        ('CLASS_GRAPH', 'YES'),
        ('COLLABORATION_GRAPH', 'YES'),
        ('INCLUDE_GRAPH', 'NO'),
        ('INCLUDED_BY_GRAPH', 'NO'),
        ('CALL_GRAPH', 'NO'),
        ('CALLER_GRAPH', 'NO'),
        ('DOT_IMAGE_FORMAT', 'svg'),
        ('INTERACTIVE_SVG', 'YES'),
        ('DOT_MULTI_TARGETS', 'YES'),
    ]
    lines = ['# Doxyfile of %s %s: written by tools/api_docs.py of PARAS' % (name, version_of(top)),
             '# (make docs-api). Comment style: docs/COMMENTING.md of PARAS base.']
    for k, v in tags:
        lines.append('%-24s = %s' % (k, v))
    return '\n'.join(lines) + '\n'


def main():
    args = sys.argv[1:]
    opts = {}
    pos = []
    i = 0
    while i < len(args):
        if args[i] in ('--out', '--doxyfile', '--name') and i + 1 < len(args):
            opts[args[i]] = args[i + 1]
            i += 2
        elif args[i] in ('-h', '--help'):
            print(__doc__)
            return 0
        else:
            pos.append(args[i])
            i += 1
    top = os.path.abspath(pos[0] if pos else BASE)
    out = os.path.abspath(opts.get('--out', os.path.join(top, 'build', 'docs', 'api')))
    name = opts.get('--name', project_name(top))
    text = doxyfile(top, out, name)
    if '--doxyfile' in opts:
        with open(opts['--doxyfile'], 'w') as f:
            f.write(text.replace(top, '.').replace(out, './build/docs/api'))
        print('wrote ' + opts['--doxyfile'])
        return 0
    doxygen = shutil.which('doxygen')
    if not doxygen:
        print('docs-api: doxygen is not installed (sudo apt install doxygen graphviz)')
        return 2
    os.makedirs(out, exist_ok=True)
    cfg = os.path.join(out, 'Doxyfile')
    with open(cfg, 'w') as f:
        f.write(text)
    r = subprocess.run([doxygen, cfg])
    if r.returncode:
        return r.returncode
    log = os.path.join(out, 'doxygen-warnings.log')
    n = sum(1 for _ in open(log)) if os.path.isfile(log) else 0
    print(' %s %s: %s' % (name, version_of(top), os.path.join(out, 'html', 'index.html')))
    print(' doxygen warnings: %d (%s)' % (n, log))
    return 0


if __name__ == '__main__':
    sys.exit(main())
