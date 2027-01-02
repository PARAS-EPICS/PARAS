#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# tools/api-docs.sh — Doxygen API documentation of every package of the site.
#
#   tools/api-docs.sh [OUT]     (default OUT: build/api-docs)
#
# Each package's pages go to OUT/<package>/html (PARAS base, extensions,
# support modules, IOCs, examples, tutorials), with OUT/index.html linking them
# all. Uses PARAS base's tools/api_docs.py, so every package gets the same
# settings. Needs doxygen (and graphviz for the diagrams):
#   sudo apt install doxygen graphviz
# The comment style: base/current/docs/COMMENTING.md.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=$(realpath -m "${1:-build/api-docs}")
TOOL=base/current/tools/api_docs.py
command -v doxygen >/dev/null || { echo "doxygen is not installed (sudo apt install doxygen graphviz)"; exit 2; }
mkdir -p "$OUT"

pkgs=(base/current)
for d in extensions/*/ support/*/ iocs/*/ docs/examples/*/ docs/*-[0-9]*/; do
    d=${d%/}
    # a package has sources: *.c, *.cpp or *.h somewhere below it
    [ -n "$(find "$d" -name build -prune -o \( -name '*.cpp' -o -name '*.c' -o -name '*.h' \) -print -quit)" ] && pkgs+=("$d")
done

rows=""
for d in "${pkgs[@]}"; do
    real=$(realpath "$d")
    name=$(basename "$real")
    echo "=== $d"
    if python3 "$TOOL" "$d" --out "$OUT/$name"; then
        brief=$(sed -n 's/^PROJECT_BRIEF *= *"\(.*\)"$/\1/p' "$OUT/$name/Doxyfile")
        warn=$(wc -l < "$OUT/$name/doxygen-warnings.log" 2>/dev/null || echo 0)
        rows+="<tr><td><a href=\"$name/html/index.html\">$name</a></td><td>${d%%/*}</td><td>$brief</td><td>$warn</td></tr>"$'\n'
    else
        rows+="<tr><td>$name</td><td>${d%%/*}</td><td>doxygen failed</td><td></td></tr>"$'\n'
    fi
done

cat > "$OUT/index.html" <<EOF
<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>PARAS site: API documentation</title>
<style>
body{font-family:system-ui,sans-serif;max-width:60rem;margin:2rem auto;padding:0 1rem;color:#222}
table{border-collapse:collapse;width:100%}th,td{text-align:left;padding:.35rem .6rem;border-bottom:1px solid #ddd}
th{background:#f3f3f3}td:last-child,th:last-child{text-align:right}
</style></head><body>
<h1>PARAS site: API documentation</h1>
<p>Doxygen pages of every package ($(date -u +%Y-%m-%d), $(git describe --always --dirty 2>/dev/null || echo "not a git tree")).
Comment style: <code>base/current/docs/COMMENTING.md</code>.</p>
<table><tr><th>Package</th><th>Where</th><th>What</th><th>Doxygen warnings</th></tr>
$rows</table></body></html>
EOF
echo " $OUT/index.html"
