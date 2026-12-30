#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""
PARAS menuconfig: edit the build configuration in a terminal menu.

    make menuconfig                      # edit .config (start: .config, else the defaults)
    make menuconfig PRESET=config/ca.config
    make defconfig [PRESET=...]          # write .config without the menu (--batch)

The menu is built from the existing sources of truth, nothing is listed twice:
  config/paras.config      options, defaults, sections (# ---- Name ----), help (comments)
  config/components.mk     <OPTION>_REQUIRES, _RECORD, _DTYP, _SOURCES,
                           PARAS_PVA_ONLY_OPTIONS, PARAS_LINUX_ONLY_OPTIONS
Rules: an option is available only when everything it requires is selected;
PVA-only options need PARAS_PROTO_PVA; Linux-only options need OS=LINUX; at
least one protocol stays selected. The saved file lists the options that
differ from the defaults (like the preset files); `make check-config`
validates it with the Makefile's own rules afterwards.

Keys: Up/Down (j/k) move, Enter/Right open, Esc/Left back, Space toggle
(y / n set), ? help, / search, s save, d defaults, q quit.
"""
import argparse
import os
import re
import shutil
import sys

SECTION = re.compile(r'^#\s*-{3,}\s*(.+?)\s*-{3,}\s*$')
OPTION = re.compile(r'^(PARAS_[A-Z0-9_]+)\s*(\?=|:=|=)\s*(\S*)\s*(?:#.*)?$')
DEF = re.compile(r'^(PARAS_[A-Z0-9_]+?)_(SOURCES|REQUIRES|RECORD|DTYP)\s*(:=|\+=)\s*(.*)$')
PROTOCOLS = ('PARAS_PROTO_PVA', 'PARAS_PROTO_CA')


class ConfigError(ValueError):
    pass


class Option:
    def __init__(self, name, default, section, help_lines):
        self.name = name
        self.default = default
        self.section = section
        self.help = help_lines
        self.requires = []
        self.sources = []
        self.record = None
        self.dtyp = None
        self.pva_only = False
        self.linux_only = False

    def label(self, model):
        if self.record and self.dtyp:
            return '%s  "%s"' % (self.record, self.dtyp)
        if self.name.startswith('PARAS_RECORD_'):
            return '%s record' % model.record_type(self.name)
        words = self.name.replace('PARAS_PROTO_', '').replace('PARAS_', '').replace('_', ' ')
        return {'PVA': 'pvAccess server', 'CA': 'Channel Access server',
                'SPVA': 'Secure PVA (TLS)'}.get(words, words.capitalize())


def logical_lines(path):
    """Lines of a makefile with backslash continuations joined."""
    out, cur = [], ''
    for raw in open(path):
        line = raw.rstrip('\n')
        if line.endswith('\\'):
            cur += line[:-1] + ' '
            continue
        out.append(cur + line)
        cur = ''
    if cur:
        out.append(cur)
    return out


class Model:
    def __init__(self, defaults, components, os_name='LINUX'):
        self.os = os_name
        self.options = []
        self.by_name = {}
        self.sections = []
        self._read_defaults(defaults)
        self._read_components(components)
        self.value = dict((o.name, o.default) for o in self.options)
        self.saved = dict(self.value)
        self.message = ''

    # ---- reading ---------------------------------------------------------------
    def _read_defaults(self, path):
        section, pending = 'General', []
        for line in open(path):
            line = line.rstrip('\n')
            m = SECTION.match(line)
            if m:
                section, pending = m.group(1), []
                if section not in self.sections:
                    self.sections.append(section)
                continue
            if line.startswith('#'):
                text = line[1:].strip()
                if not set(text) <= set('=-') or not text:
                    pending.append(text)
                continue
            m = OPTION.match(line.strip())
            if m:
                name, _, val = m.groups()
                if val not in ('y', 'n'):
                    raise ConfigError('%s: default %r must be y or n' % (name, val))
                if section not in self.sections:
                    self.sections.append(section)
                o = Option(name, val, section, [t for t in pending if t])
                self.options.append(o)
                self.by_name[name] = o
                pending = []
            elif not line.strip():
                pending = []
        if not self.options:
            raise ConfigError('no options in %s' % path)

    def _read_components(self, path):
        lists = {}
        for line in logical_lines(path):
            m = DEF.match(line.strip())
            if m and m.group(1) in self.by_name:
                o, kind, op, val = self.by_name[m.group(1)], m.group(2), m.group(3), m.group(4).strip()
                if kind == 'REQUIRES':
                    o.requires = (o.requires if op == '+=' else []) + val.split()
                elif kind == 'SOURCES':
                    o.sources = (o.sources if op == '+=' else []) + val.split()
                elif kind == 'RECORD':
                    o.record = val
                elif kind == 'DTYP':
                    o.dtyp = val
                continue
            m = re.match(r'^(PARAS_(?:PVA|LINUX|HOST|HAL)_ONLY_OPTIONS|PARAS_TCP_CLIENT_OPTIONS)\s*:=\s*(.*)$', line.strip())
            if m:
                lists[m.group(1)] = m.group(2).split()
        for n in lists.get('PARAS_PVA_ONLY_OPTIONS', []):
            if n in self.by_name:
                self.by_name[n].pva_only = True
        for n in lists.get('PARAS_HAL_ONLY_OPTIONS', []):
            if n in self.by_name:
                self.by_name[n].hal_only = True
        tcp = lists.get('PARAS_TCP_CLIENT_OPTIONS', [])
        for n in lists.get('PARAS_LINUX_ONLY_OPTIONS', []) + lists.get('PARAS_HOST_ONLY_OPTIONS', []) + tcp:
            if n in self.by_name:
                self.by_name[n].linux_only = True
        for o in self.options:
            for r in o.requires:
                if r not in self.by_name:
                    raise ConfigError('%s requires unknown option %s' % (o.name, r))

    def record_type(self, record_option):
        for o in self.options:
            if record_option in o.requires and o.record:
                return o.record
        return record_option.replace('PARAS_RECORD_', '').lower()

    def load(self, path):
        """Values from a configuration file (preset or .config) over the defaults."""
        self.value = dict((o.name, o.default) for o in self.options)
        if path and os.path.exists(path) and os.path.abspath(path) != os.path.abspath(self.defaults_path()):
            for line in open(path):
                m = OPTION.match(line.strip())
                if m and m.group(1) in self.by_name:
                    if m.group(3) not in ('y', 'n'):
                        raise ConfigError('%s: %s must be y or n' % (path, m.group(1)))
                    self.value[m.group(1)] = m.group(3)
        self.saved = self.effective_values()

    def defaults_path(self):
        return getattr(self, '_defaults_path', '')

    # ---- rules -------------------------------------------------------------------
    def why_unavailable(self, name):
        """None when the option can be selected, else the reason."""
        o = self.by_name[name]
        if o.linux_only and self.os != 'LINUX':       # first: no other choice can lift it
            return 'Linux only (OS=%s)' % self.os
        if getattr(o, 'hal_only', False) and self.os not in ('LINUX', 'FREERTOS'):
            return 'needs a HAL backend: Linux (sim) or FreeRTOS ZynqMP (OS=%s)' % self.os
        missing = [r for r in o.requires if not self.on(r)]
        if missing:
            return 'needs ' + ', '.join(self.by_name[r].label(self) for r in missing)
        if o.pva_only and not self.on('PARAS_PROTO_PVA'):
            return 'PVA only (needs the pvAccess server)'
        return None

    def on(self, name, _seen=None):
        """Effective value: selected and every requirement met."""
        if self.value.get(name) != 'y':
            return False
        o = self.by_name[name]
        seen = _seen or set()
        if name in seen:
            return True
        seen.add(name)
        if any(not self.on(r, seen) for r in o.requires):
            return False
        if o.pva_only and not self.on('PARAS_PROTO_PVA', seen):
            return False
        if o.linux_only and self.os != 'LINUX':
            return False
        if getattr(o, 'hal_only', False) and self.os not in ('LINUX', 'FREERTOS'):
            return False
        return True

    def required_by(self, name):
        out = [o.name for o in self.options if name in o.requires]
        if name == 'PARAS_PROTO_PVA':
            out += [o.name for o in self.options if o.pva_only]
        return out

    def set(self, name, val):
        """Set an option; returns a message (empty when done as asked)."""
        if val == 'y':
            why = self.why_unavailable(name)
            if why:
                return '%s: %s' % (self.by_name[name].label(self), why)
        if val == 'n' and name in PROTOCOLS:
            other = [p for p in PROTOCOLS if p != name][0]
            if not self.on(other):
                return 'At least one protocol must stay selected'
        before = self.effective_values()
        self.value[name] = val
        after = self.effective_values()
        lost = [n for n in self.by_name if before[n] == 'y' and after[n] == 'n' and n != name]
        if lost:
            return 'Also deselected (requirement): %s' % ', '.join(self.by_name[n].label(self) for n in lost[:4]) + \
                   (' ...' if len(lost) > 4 else '')
        return ''

    def toggle(self, name):
        return self.set(name, 'n' if self.on(name) else 'y')

    def effective_values(self):
        return dict((o.name, 'y' if self.on(o.name) else 'n') for o in self.options)

    def modified(self):
        return self.effective_values() != self.saved

    def problems(self):
        if not any(self.on(p) for p in PROTOCOLS):
            return ['no protocol selected']
        return []

    # ---- writing -------------------------------------------------------------------
    def text(self, start_from):
        eff = self.effective_values()
        changed = [o for o in self.options if eff[o.name] != o.default]
        out = ['# PARAS build configuration, written by tools/menuconfig.py (make menuconfig).',
               '# Started from: %s. Lists only the options that differ from' % start_from,
               '# config/paras.config; every other option keeps its default.',
               '# Builds use this file when it exists; PARAS_CONFIG=<file> overrides it.', '']
        section = None
        width = max([len(o.name) for o in changed] + [10])
        for o in changed:
            if o.section != section:
                section = o.section
                out.append('# ---- %s' % section)
            out.append('%-*s ?= %s' % (width, o.name, eff[o.name]))
        if not changed:
            out.append('# (all defaults)')
        return '\n'.join(out) + '\n'

    def save(self, path, start_from):
        probs = self.problems()
        if probs:
            raise ConfigError('; '.join(probs))
        if os.path.exists(path):
            shutil.copyfile(path, path + '.old')
        tmp = path + '.tmp'
        with open(tmp, 'w') as f:
            f.write(self.text(start_from))
        os.replace(tmp, path)
        self.saved = self.effective_values()


# =============================================================================
# curses interface
# =============================================================================

def run_ui(model, out_path, start_from):
    import curses

    def ui(scr):
        curses.curs_set(0)
        has_colour = curses.has_colors()
        if has_colour:
            curses.start_color()
            curses.use_default_colors()
            curses.init_pair(1, curses.COLOR_WHITE, curses.COLOR_BLUE)    # title / selection
            curses.init_pair(2, curses.COLOR_YELLOW, -1)                    # unavailable
            curses.init_pair(3, curses.COLOR_GREEN, -1)                     # messages
        attr_title = curses.color_pair(1) | curses.A_BOLD if has_colour else curses.A_REVERSE
        attr_sel = curses.color_pair(1) if has_colour else curses.A_REVERSE
        attr_dim = curses.color_pair(2) if has_colour else curses.A_DIM
        attr_msg = curses.color_pair(3) | curses.A_BOLD if has_colour else curses.A_BOLD

        stack = [('menu', None, 0, 0)]       # (kind, section or query, cursor, top)
        message = 'Space toggles, Enter opens, ? help, / search, s save, q quit'

        def items_of(entry):
            kind, key = entry[0], entry[1]
            if kind == 'menu':
                return [('section', s) for s in model.sections]
            if kind == 'section':
                return [('option', o.name) for o in model.options if o.section == key]
            q = key.lower()
            return [('option', o.name) for o in model.options
                    if q in o.name.lower() or q in o.label(model).lower() or q in ' '.join(o.help).lower()]

        def line_of(item, width):
            kind, key = item
            if kind == 'section':
                opts = [o for o in model.options if o.section == key]
                n_on = sum(1 for o in opts if model.on(o.name))
                return '    %s  (%d of %d)  --->' % (key, n_on, len(opts)), 0
            o = model.by_name[key]
            why = model.why_unavailable(key)
            mark = '[*]' if model.on(key) else '[ ]'
            if why and not model.on(key):
                mark = '-?-'
            text = '%s %s' % (mark, o.label(model))
            right = o.name
            if why:
                right = '(%s)  %s' % (why, o.name)
            pad = max(1, width - 4 - len(text) - len(right))
            return '  ' + text + ' ' * pad + right, (attr_dim if why else 0)

        def prompt(text):
            h, w = scr.getmaxyx()
            curses.echo()
            curses.curs_set(1)
            scr.move(h - 2, 0)
            scr.clrtoeol()
            scr.addstr(h - 2, 0, text[:w - 1], attr_msg)
            try:
                s = scr.getstr(h - 2, min(len(text), w - 2), max(1, w - len(text) - 2)).decode(errors='replace')
            finally:
                curses.noecho()
                curses.curs_set(0)
            return s

        def show_help(name):
            o = model.by_name[name]
            lines = ['%s  (%s)' % (o.label(model), o.name), '']
            lines += o.help or ['(no description)']
            lines += ['', 'Default: %s    Now: %s' % (o.default, 'y' if model.on(name) else 'n')]
            if o.requires:
                lines.append('Requires: ' + ', '.join(o.requires))
            rb = model.required_by(name)
            if rb:
                lines.append('Required by: ' + ', '.join(rb))
            if o.pva_only:
                lines.append('PVA only: served over pvAccess, needs PARAS_PROTO_PVA.')
            if o.linux_only:
                lines.append('Linux only: needs OS=LINUX.')
            if o.sources:
                lines.append('Sources: ' + ' '.join(o.sources))
            why = model.why_unavailable(name)
            if why:
                lines.append('Not available now: ' + why)
            lines += ['', '(any key)']
            scr.clear()
            h, w = scr.getmaxyx()
            scr.addstr(0, 0, ' Help '.ljust(w - 1)[:w - 1], attr_title)
            row = 2
            for text in lines:
                while text and row < h - 1:
                    scr.addstr(row, 2, text[:w - 4])
                    text = text[w - 4:]
                    row += 1
                if not text:
                    row += 0
                if row >= h - 1:
                    break
                if text == '':
                    pass
            scr.refresh()
            scr.getch()

        while True:
            entry = stack[-1]
            items = items_of(entry)
            kind, key, cur, top = entry
            cur = max(0, min(cur, len(items) - 1)) if items else 0
            h, w = scr.getmaxyx()
            body = max(1, h - 5)
            if cur < top:
                top = cur
            if cur >= top + body:
                top = cur - body + 1
            stack[-1] = (kind, key, cur, top)
            scr.erase()
            title = ' PARAS %s configuration  OS=%s%s ' % (
                open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'VERSION')).read().strip()
                if os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'VERSION')) else '',
                model.os, '  [modified]' if model.modified() else '')
            scr.addstr(0, 0, title.ljust(w - 1)[:w - 1], attr_title)
            where = {'menu': 'Main menu', 'section': key or '', 'search': 'Search: %s' % key}[kind]
            scr.addstr(1, 1, ('%s   ->  %s' % (where, out_path))[:w - 2], curses.A_BOLD)
            for i in range(top, min(len(items), top + body)):
                text, attr = line_of(items[i], w)
                scr.addstr(2 + i - top, 0, text[:w - 1].ljust(w - 1), attr_sel if i == cur else attr)
            if not items:
                scr.addstr(3, 4, '(nothing found)', attr_dim)
            scr.addstr(h - 2, 0, message[:w - 1], attr_msg)
            keys = 'Space toggle  Enter open  Esc back  ? help  / search  s save  d defaults  q quit'
            scr.addstr(h - 1, 0, keys[:w - 1], curses.A_DIM)
            scr.refresh()
            ch = scr.getch()
            message = ''
            if ch in (curses.KEY_UP, ord('k')):
                stack[-1] = (kind, key, max(0, cur - 1), top)
            elif ch in (curses.KEY_DOWN, ord('j')):
                stack[-1] = (kind, key, min(len(items) - 1, cur + 1), top)
            elif ch == curses.KEY_PPAGE:
                stack[-1] = (kind, key, max(0, cur - body), top)
            elif ch == curses.KEY_NPAGE:
                stack[-1] = (kind, key, min(len(items) - 1, cur + body), top)
            elif ch in (curses.KEY_ENTER, 10, 13, curses.KEY_RIGHT, ord('l')) and items:
                ik, iv = items[cur]
                if ik == 'section':
                    stack.append(('section', iv, 0, 0))
                elif ch in (curses.KEY_ENTER, 10, 13):
                    message = model.toggle(iv) or ''
            elif ch in (27, curses.KEY_LEFT, ord('h'), curses.KEY_BACKSPACE, 127):
                if len(stack) > 1:
                    stack.pop()
                elif ch == 27:
                    ch = ord('q')
            if ch in (ord(' '), ord('y'), ord('n')) and items and items[cur][0] == 'option':
                name = items[cur][1]
                message = (model.toggle(name) if ch == ord(' ') else model.set(name, chr(ch))) or ''
            elif ch == ord('?') and items and items[cur][0] == 'option':
                show_help(items[cur][1])
            elif ch == ord('/'):
                q = prompt('Search (name, label or help): ').strip()
                if q:
                    stack.append(('search', q, 0, 0))
            elif ch == ord('d'):
                if prompt('Reset every option to its default? (y/n) ').strip().lower().startswith('y'):
                    model.value = dict((o.name, o.default) for o in model.options)
                    message = 'Defaults loaded (not saved yet)'
            elif ch == ord('s'):
                try:
                    model.save(out_path, start_from)
                    message = 'Saved %s' % out_path
                except ConfigError as e:
                    message = 'Not saved: %s' % e
            elif ch == ord('q'):
                if model.modified():
                    a = prompt('Save changes to %s? (y = save, n = discard, other = stay) ' % out_path).strip().lower()
                    if a.startswith('y'):
                        try:
                            model.save(out_path, start_from)
                            return 'saved'
                        except ConfigError as e:
                            message = 'Not saved: %s' % e
                            continue
                    if a.startswith('n'):
                        return 'discarded'
                    continue
                return 'unchanged'

    return curses.wrapper(ui)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--defaults', default='config/paras.config')
    ap.add_argument('--components', default='config/components.mk')
    ap.add_argument('--start', default=None, help='configuration to start from (preset or .config)')
    ap.add_argument('--out', default='.config')
    ap.add_argument('--os', default='LINUX')
    ap.add_argument('--batch', action='store_true', help='write --out from --start without the menu')
    ap.add_argument('--set', action='append', default=[], metavar='NAME=y|n', help='batch: change an option')
    a = ap.parse_args()
    try:
        model = Model(a.defaults, a.components, a.os)
        model._defaults_path = a.defaults
        start = a.start or a.defaults
        model.load(start)
        if a.batch:
            for item in a.set:
                name, _, val = item.partition('=')
                if name not in model.by_name or val not in ('y', 'n'):
                    raise ConfigError('--set %s: unknown option or value' % item)
                msg = model.set(name, val)
                if msg:
                    print('menuconfig: %s' % msg)
            model.save(a.out, start)
            n = sum(1 for v in model.effective_values().values() if v == 'y')
            print('menuconfig: wrote %s from %s (%d of %d options selected)' % (a.out, start, n, len(model.options)))
            return 0
        if not sys.stdin.isatty() or not sys.stdout.isatty():
            print('menuconfig: needs a terminal (use `make defconfig` for a non-interactive configuration)')
            return 2
        result = run_ui(model, a.out, start)
        print('menuconfig: %s (%s)' % (result, a.out))
        return 0
    except ConfigError as e:
        print('menuconfig: error: %s' % e, file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
