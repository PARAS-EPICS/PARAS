# SPDX-License-Identifier: LicenseRef-PARAS
"""Tests of tools/pseq-draw: checks, warnings, errors and output formats."""
import json
import os
import shutil
import subprocess
import sys
import tempfile

TOP = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", ".."))
TOOL = os.path.join(TOP, "tools", "pseq-draw")
EXAMPLE = os.path.join(TOP, "seq", "cav-turn-on.json")
checks = failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("FAIL %s\n     %s" % (what, detail))


def run(*args, env=None):
    # stdout/stderr PIPE and universal_newlines: Python 3.6 (CentOS 8) has no capture_output/text
    r = subprocess.run([sys.executable, TOOL] + list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       universal_newlines=True, env=env)
    return r.returncode, r.stdout + r.stderr


tmp = tempfile.mkdtemp()
try:
    rc, out = run(EXAMPLE, "P=LLRF:CAV1:,NAME=cav1", "--check")
    check(rc == 0 and "4 states: ok" in out, "example checks", out)

    dot = os.path.join(tmp, "m.dot")
    rc, out = run(EXAMPLE, "P=LLRF:CAV1:,NAME=cav1", "-o", dot)
    text = open(dot).read() if os.path.exists(dot) else ""
    check(rc == 0 and "digraph" in text, "DOT written", out)
    check('__start -> "idle"' in text, "start state marked")
    check('label="2. amp > 0.9*0.2 held 2 s"' in text, "transition labelled in order")
    check("style=dashed" in text and "__any" in text, "machine-wide fault paths dashed")
    check("peripheries=2" in text, "start has a double border")

    if shutil.which("dot"):
        svg = os.path.join(tmp, "m.svg")
        rc, out = run(EXAMPLE, "P=LLRF:CAV1:,NAME=cav1", "-o", svg)
        check(rc == 0 and open(svg).read().lstrip().startswith("<?xml"), "SVG written", out)

    def write(d):
        path = os.path.join(tmp, "d.json")
        with open(path, "w") as f:
            json.dump(d, f)
        return path

    base = {"machine": "m", "start": "a", "on_disconnect": "a",
            "pvs": {"x": {"pv": "X", "monitor": True}, "y": "Y"},
            "states": {"a": {"when": [{"guard": "x>1", "to": "b"}]}, "b": {}, "island": {}}}
    rc, out = run(write(base), "--check")
    check(rc == 0 and "island cannot be reached" in out, "unreachable state warned", out)
    check("state b has no transitions" in out, "dead end noted", out)

    def refused(change, expect):
        d = json.loads(json.dumps(base))
        change(d)
        rc, out = run(write(d), "--check")
        check(rc == 1 and expect in out, "refused: " + expect, out)

    refused(lambda d: d["states"]["a"]["when"][0].update(to="z"), "state 'z', which does not exist")
    refused(lambda d: d["states"]["a"]["when"][0].update(guard="y>1"), "is not monitored")
    refused(lambda d: d["states"]["a"]["when"][0].update(guard="q>1"), "unknown name 'q'")
    refused(lambda d: d.update(start="nowhere"), "state 'nowhere'")
    refused(lambda d: d.pop("machine"), '"machine" is missing')
    refused(lambda d: d["states"]["b"].update(entry=[{"put": "w", "value": 1}]), "'w' is not in")
    refused(lambda d: d.update(machine="$(NOPE)"), "macro $(NOPE) is not defined")

    rc, out = run(write(base), "BAD", "--check")
    check(rc == 1 and "is not NAME=value" in out, "bad macro list", out)
    with open(os.path.join(tmp, "j.json"), "w") as f:
        f.write("{ not json")
    rc, out = run(os.path.join(tmp, "j.json"), "--check")
    check(rc == 1 and "not valid JSON" in out, "bad JSON", out)
    rc, out = run()
    check(rc == 2, "usage")
    env = dict(os.environ, SEQ="SEQ:RF:")
    d = json.loads(json.dumps(base))
    d["machine"] = "$(SEQ)m"
    rc, out = run(write(d), "--check", env=env)
    check(rc == 0 and "machine SEQ:RF:m" in out, "SEQ from the environment", out)
finally:
    shutil.rmtree(tmp)

print("test_pseq_draw: %s (%d checks)" % ("FAIL" if failures else "PASS", checks))
sys.exit(1 if failures else 0)
