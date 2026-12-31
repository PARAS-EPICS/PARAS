#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PARAS
"""Stand-in for the parasirq kernel module, for machines where you cannot
load modules (containers, CI, no kernel headers).

Creates a FIFO and writes one struct parasirq_sample per "interrupt", with the
same values the module produces. Point the record at it:

    field(INP, "@/tmp/parasirq")

    python3 IrqTutorialApp/tools/fake_parasirq.py                 # 10 Hz
    python3 IrqTutorialApp/tools/fake_parasirq.py --period-ms 20  # 50 Hz
    python3 IrqTutorialApp/tools/fake_parasirq.py --skip-every 25 # drop 1 in 25

--skip-every N skips one sequence number every N interrupts, so you can see
irq.missed count up and the MINOR "missed" alarm without loading the CPU.
The real module never skips; missed interrupts there mean the IOC fell behind.
"""
import argparse
import os
import struct
import time

# struct.Struct packs Python numbers into the C struct's bytes: '=' native
# byte order without padding, Q unsigned 64-bit, q signed 64-bit, the
# three fields of struct parasirq_sample in order.
SAMPLE = struct.Struct('=QqQ')   # seq, value, timestamp_ns (parasirq.h)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--path', default='/tmp/parasirq')
    ap.add_argument('--period-ms', type=float, default=100.0)
    ap.add_argument('--skip-every', type=int, default=0)
    ap.add_argument('--count', type=int, default=0, help='stop after N interrupts (0 = run forever)')
    args = ap.parse_args()

    if not os.path.exists(args.path):
        os.mkfifo(args.path, 0o644)
    print('fake parasirq: %s, every %g ms (waiting for the IOC to open it)'
          % (args.path, args.period_ms), flush=True)
    # Opening a FIFO for writing waits until a reader (the IOC) opens it.
    # Unbuffered, so each sample reaches the IOC at once, like an interrupt.
    with open(args.path, 'wb', buffering=0) as fifo:
        seq = 0
        sent = 0
        while args.count == 0 or sent < args.count:
            time.sleep(args.period_ms / 1000.0)
            seq += 1
            if args.skip_every and seq % args.skip_every == 0:
                seq += 1                      # this interrupt is "missed"
            phase = seq % 200
            value = phase * 10 if phase < 100 else (200 - phase) * 10
            try:
                fifo.write(SAMPLE.pack(seq, value, time.time_ns()))
            except BrokenPipeError:
                print('fake parasirq: IOC closed the device', flush=True)
                return
            sent += 1


if __name__ == '__main__':
    main()
