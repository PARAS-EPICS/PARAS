#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PARAS
# Start the PSU IOC for two supplies (the simulator: python3 ../sim/psu_sim.py 9101 9102).
# Change the addresses to the real supplies.
cd "$(dirname "$0")"
DB=../psuSupport/db/psu.db
exec ../psuIoc/psuIoc \
    --port PS1=127.0.0.1:9101 \
    --port PS2=127.0.0.1:9102 \
    -m "P=LINAC:PS1:,PORT=PS1" "$DB" \
    -m "P=LINAC:PS2:,PORT=PS2,IMAX=50" "$DB" \
    "$@"
