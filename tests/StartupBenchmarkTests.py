#!/usr/bin/env python3
"""The startup benchmarks fail a slow or broken app, and not one slow start.

Arguments: <omakade-uitest>
"""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

UITEST = sys.argv.pop(1)
BENCHMARK = Path(__file__).with_name("StartupBenchmark.py")

# Reports the next of the given times at each start, then does what the code after them says.
APP = """
import sys, time
from pathlib import Path
starts = Path(sys.argv[1])
count = len(starts.read_text()) if starts.exists() else 0
starts.write_text("." * (count + 1))
print("First frame in", sys.argv[2].split(",")[count], "ms", file=sys.stderr, flush=True)
"""


def run(command):
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          timeout=30)


class StartupBenchmark(unittest.TestCase):
    def benchmark(self, times, then="", seconds=10):
        with tempfile.TemporaryDirectory() as folder:
            starts = Path(folder, "starts")
            result = run([sys.executable, BENCHMARK, "500", str(seconds),
                          sys.executable, "-c", APP + then, starts, times])
            return result, len(starts.read_text())

    def test_slow_moments_pass(self):
        result, starts = self.benchmark("300,1164,310,900,305")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("median 310 ms", result.stdout)
        self.assertEqual(starts, 5)

    def test_usually_slow_fails(self):
        result, starts = self.benchmark("300,600,610,620,305")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("median first frame is over the 500 ms limit", result.stdout)
        self.assertEqual(starts, 5)

    def test_every_start_shows_its_output(self):
        result, _ = self.benchmark("300,300,300,300,300", 'print("Main.qml:1: TypeError: no")')
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(result.stdout.count("TypeError"), 5)

    def test_a_failed_start_fails_at_once(self):
        result, starts = self.benchmark("300,300,300,300,300", "sys.exit(3)")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("exit code 3", result.stdout)
        self.assertEqual(starts, 1)

    def test_a_hung_start_fails(self):
        result, starts = self.benchmark("300,300,300,300,300", "time.sleep(20)", seconds=1)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("more than 1 seconds", result.stdout)
        self.assertEqual(starts, 1)

    def test_the_real_app_can_fail(self):
        app = [UITEST, "--couch", "--stress-test", "--benchmark"]
        result = run([sys.executable, BENCHMARK, "1", "10", *app])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("median first frame is over the 1 ms limit", result.stdout)
        # The app's own limit, for timing one start by hand.
        result = run([*app, "--benchmark-max-ms=1"])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("First frame exceeded benchmark limit of 1 ms", result.stdout)


if __name__ == "__main__":
    unittest.main()
