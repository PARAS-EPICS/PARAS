#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# tools/ci.sh — the checks CI runs (.github/workflows/ci.yml), runnable by hand
# from the site folder:
#   tools/ci.sh build        setup.sh, then every package as BUILD-COMMANDS.txt says,
#                            with the package tests (Linux host)
#   tools/ci.sh core-tests   PARAS base: make OS=LINUX test (long)
#   tools/ci.sh dist [TAG]   paras-site-<TAG>.tar.gz of the tracked files
# QMAKE=qmake-qt5 for CentOS; JOBS=<n> (default: nproc).
set -euo pipefail
cd "$(dirname "$0")/.."
SITE=$PWD
JOBS=${JOBS:-$(nproc)}
QMAKE=${QMAKE:-$(command -v qmake-qt5 || command -v qmake || echo qmake)}

# The newest folder matching $1, or "" (no match is not an error under pipefail).
newest() { { ls -d $1 2>/dev/null || true; } | sort -V | tail -1; }
step() { echo; echo "=== $1"; }

build() {
    step "setup.sh";            ./setup.sh
    step "PARAS base";          make -C base/current OS=LINUX PARAS_CONFIG=config/ca_pva.config -j"$JOBS"
    PSEQ=$(newest 'support/paras-sequencer-[0-9]*')
    step "$PSEQ";               make -C "$PSEQ" -j"$JOBS" && make -C "$PSEQ" test
    # Every other support module (support/<name> with configure/RELEASE),
    # before the IOC TOPs that link it (iocs/orbit-ioc uses support/bpm).
    for t in support/*/; do
        t=${t%/}
        [ "$t" = "$PSEQ" ] || [ ! -f "$t/configure/RELEASE" ] && continue
        step "$t";              make -C "$t" -j"$JOBS"
    done
    TESTIOC=$(newest 'iocs/paras-testioc-[0-9]*')
    step "$TESTIOC";            make -C "$TESTIOC" -j"$JOBS" && make -C "$TESTIOC" test
    for t in iocs/*/; do
        t=${t%/}
        [ "$t" = "$TESTIOC" ] || [ ! -f "$t/configure/RELEASE" ] && continue
        step "$t";              make -C "$t" -j"$JOBS"
    done
    GW=$(newest 'extensions/paras-gateway-[0-9]*')
    step "$GW";                 make -C "$GW" -j"$JOBS"
    AR=$(newest 'extensions/paras-archiver-[0-9]*')
    step "$AR";                 make -C "$AR" -j"$JOBS"
    APPS=$(newest 'extensions/paras-apps-[0-9]*')
    step "$APPS (qmake: $QMAKE)"
    (cd "$APPS" && mkdir -p build && cd build && "$QMAKE" ../paras-apps.pro && make -j"$JOBS")
    ls "$APPS/bin"
    step "$APPS stub checks"
    for c in "$APPS"/Tests/check_*.sh; do sh "$c"; done
    step "$APPS/sims";          make -C "$APPS/sims" -j"$JOBS"
    step "$APPS: every LlrfControl PV exists with its type (sims/iocBoot/iocllrfsim)"
    # The IOC shell reads a FIFO kept open on fd 3: it neither exits at EOF nor
    # spins, and "exit" written to it stops the IOC.
    fifo=$(mktemp -u /tmp/ci-llrfsim-XXXX) && mkfifo "$fifo" && exec 3<> "$fifo"
    pushd "$APPS/sims/iocBoot/iocllrfsim" > /dev/null
    ../../bin/LINUX/llrfsim st.cmd < "$fifo" > "$SITE/llrfsim.log" 2>&1 &
    sim=$!
    popd > /dev/null
    sleep 5
    rc=0
    EPICS_PVA_ADDR_LIST=127.0.0.1 EPICS_PVA_AUTO_ADDR_LIST=NO PARAS=$SITE/base/current \
        timeout 300 python3 "$APPS/Tests/check_llrfcontrol_pvs.py" || rc=$?
    # The IOC waits for its shell on SIGTERM: end it with the shell's exit.
    echo exit >&3
    for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 "$sim" 2>/dev/null || break; sleep 1; done
    kill -9 "$sim" 2>/dev/null || true
    wait "$sim" 2>/dev/null || true
    exec 3>&-; rm -f "$fifo"
    [ $rc = 0 ] || { tail -20 "$SITE/llrfsim.log"; exit $rc; }
    step "$APPS: RunManager PVs through a run (with $PSEQ)"
    python3 "$APPS/Tests/check_runmanager_pvs.py" "$SITE/base/current" "$SITE/$PSEQ"
    SIM=$(newest 'extensions/paras-sim-[0-9]*')
    if [ -n "$SIM" ]; then              # paras-sim is not in the repository (.gitignore)
        step "$SIM (Model Runner, RFQ AI)";  make -C "$SIM" test
    fi
    TUT=$(newest 'docs/paras-tutorials-[0-9]*')
    step "$TUT";                make -C "$TUT" -j"$JOBS" && make -C "$TUT" test
    echo; echo "ci.sh build: all packages built and tested"
}

core_tests() {
    step "PARAS base tests"
    make -C base/current OS=LINUX -j"$JOBS"
    make -C base/current OS=LINUX test
}

dist() {
    local tag=${1:-$(date +%Y.%m.%d)}
    git archive --prefix=paras/ -o "paras-site-$tag.tar.gz" HEAD
    ls -l "paras-site-$tag.tar.gz"
}

case "${1:-}" in
    build) build ;;
    core-tests) core_tests ;;
    dist) shift; dist "$@" ;;
    *) sed -n '3,9p' "$0"; exit 2 ;;
esac
