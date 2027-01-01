#!/usr/bin/env python3
"""Checks the median of several starts against a first frame limit.

One start can land on a moment when a shared CI machine is busy. Every start here is always run
and counted, so an app that is usually too slow still fails.
"""

import re
import statistics
import subprocess
import sys

STARTS = 5

limit = int(sys.argv[1])
seconds_per_start = float(sys.argv[2])
command = sys.argv[3:]

frames = []
for _ in range(STARTS):
    start = subprocess.run(command, capture_output=True, text=True, timeout=seconds_per_start)
    frame = re.search(r"First frame in (\d+) ms", start.stderr)
    if start.returncode != 0 or frame is None:
        sys.exit(f"{start.stderr}\nThe app stopped with {start.returncode} before its time was known")
    frames.append(int(frame[1]))

median = statistics.median(frames)
print(f"First frames in {frames} ms, median {median} ms")
if median > limit:
    print(start.stderr)
    sys.exit(f"The median first frame is over the {limit} ms limit")
