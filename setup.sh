#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# setup.sh: run once after unpacking, and again after moving this folder or
# adding a new version of a package. It writes:
#   RELEASE.site                     where everything is (absolute paths), read
#                                    by every TOP below
#   <TOP>/configure/RELEASE.local    "include RELEASE.site", for TOPs made before
#                                    PARAS 5.9.0 (newer TOPs find RELEASE.site themselves)
#   extensions/paras-apps-*/configure/RELEASE.local.pri   PARAS for the Qt build
# Files it did not write are never overwritten (it says what to add instead).
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
MARK='# written by paras setup.sh'
newest() { ls -d "$ROOT"/$1 2>/dev/null | sort -V | tail -1; }

PARAS="$ROOT/base/current"
[ -e "$PARAS/VERSION" ] || { echo "setup.sh: $PARAS missing (ln -sfn PARAS-<version> base/current)"; exit 1; }
THIRDPARTY=$(newest 'thirdparty/paras-thirdparty-[0-9]*')
APPS=$(newest 'extensions/paras-apps-[0-9]*')
GATEWAY=$(newest 'extensions/paras-gateway-[0-9]*')
ARCHIVER=$(newest 'extensions/paras-archiver-[0-9]*')
PSEQ=$(newest 'support/paras-sequencer-[0-9]*')
SIM=$(newest 'extensions/paras-sim-[0-9]*')

cat > "$ROOT/RELEASE.site" <<END
$MARK on $(date '+%Y-%m-%d %H:%M'); run ./setup.sh again after moving
# this folder or adding a package version. Make syntax (qmake reads it too).
# PARAS 5.9.0+ TOPs below read it by themselves; older ones through
# configure/RELEASE.local. A TOP's support modules are only what its own
# configure/RELEASE names, e.g.  SEQ = \$(PSEQ)
PARAS_SITE       = $ROOT
PARAS            = $PARAS
PARAS_THIRDPARTY = $THIRDPARTY
PARAS_APPS       = $APPS
PARAS_GATEWAY    = $GATEWAY
PARAS_ARCHIVER   = $ARCHIVER
PSEQ             = $PSEQ
PARAS_SIM        = $SIM
END
echo "RELEASE.site: PARAS $(cat "$PARAS/VERSION")"

for rel in $(find "$ROOT" -path "$ROOT/base" -prune -o -path "$ROOT/thirdparty" -prune -o \
                  -path '*/configure/RELEASE' -print | sort); do
    top=$(dirname "$(dirname "$rel")")
    grep -q PARAS_RELEASE_SITE "$rel" && continue          # PARAS 5.9.0+ TOP: finds it itself
    local_file="$top/configure/RELEASE.local"
    if [ ! -e "$local_file" ] || head -1 "$local_file" | grep -q "^$MARK"; then
        printf '%s\ninclude %s/RELEASE.site\n' "$MARK" "$ROOT" > "$local_file"
        echo "  ${top#$ROOT/}: configure/RELEASE.local -> RELEASE.site"
    else
        echo "  ${top#$ROOT/}: keeping your configure/RELEASE.local; add:  include $ROOT/RELEASE.site"
    fi
done

if [ -n "$APPS" ]; then
    pri="$APPS/configure/RELEASE.local.pri"
    if [ ! -e "$pri" ] || head -1 "$pri" | grep -q "^$MARK"; then
        printf '%s\nPARAS = %s\nPARAS_ARCHIVER = %s\n' "$MARK" "$PARAS" "$ARCHIVER" > "$pri"
        echo "  ${APPS#$ROOT/}: configure/RELEASE.local.pri -> PARAS, PARAS_ARCHIVER"
    else
        echo "  ${APPS#$ROOT/}: keeping your configure/RELEASE.local.pri"
    fi
fi
echo "Next: BUILD-COMMANDS.txt (here, and one in every package folder)"
