#!/usr/bin/env python3
"""Checks the median of several starts against a first frame limit.

One start can land on a moment when a shared CI machine is busy. Every start here is always run
and counted, so an app that is usually too slow still fails.

Arguments: <limit in ms> <seconds allowed for each start> <command>...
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
    try:
        start = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=seconds_per_start)
    except subprocess.TimeoutExpired as late:
        print((late.stdout or b"").decode(errors="replace"))
        sys.exit(f"A start took more than {seconds_per_start:g} seconds")
    # All of it, because CTest looks for QML errors in what a passing test prints.
    output = start.stdout.decode(errors="replace")
    print(output, flush=True)
    if start.returncode != 0:
        sys.exit(f"A start failed with exit code {start.returncode}")
    frame = re.search(r"First frame in (\d+) ms", output)
    if frame is None:
        sys.exit("A start did not report its first frame")
    frames.append(int(frame[1]))

median = statistics.median(frames)
print(f"First frames in {frames} ms, median {median} ms", flush=True)
if median > limit:
    sys.exit(f"The median first frame is over the {limit} ms limit")
