#!/usr/bin/env python3
"""Verifies omakade-sessiond idle memory footprint, idle CPU behavior, and clean shutdown."""

import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

SESSIOND = Path(sys.argv[1])
del sys.argv[1:2]

# In an isolated container where no other Qt app shares library text pages, Private_Clean
# includes mapped Qt shared libraries (~20 MiB total USS on x86_64), while Private_Dirty
# tracks our own heap/stack allocations (~3-5 MiB). Guarding both catches heap leaks and
# accidental heavy library loading across Debug/Release and x86_64/aarch64 builds.
MAX_IDLE_PRIVATE_DIRTY_KIB = 16 * 1024
MAX_IDLE_USS_KIB = 36 * 1024
MAX_IDLE_CPU_SECONDS = 0.10


def read_smaps_rollup(pid: int) -> dict[str, int] | None:
    path = Path(f"/proc/{pid}/smaps_rollup")
    try:
        text = path.read_text()
    except OSError:
        return None
    metrics: dict[str, int] = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) >= 2 and parts[0].endswith(":"):
            try:
                metrics[parts[0][:-1]] = int(parts[1])
            except ValueError:
                pass
    return metrics


def read_cpu_seconds(pid: int) -> float:
    stat = Path(f"/proc/{pid}/stat").read_text()
    # Fields after the final ')' start at field 3 (state); utime is index 11, stime is index 12.
    after_comm = stat[stat.rfind(")") + 2:].split()
    ticks = int(after_comm[11]) + int(after_comm[12])
    return ticks / os.sysconf(os.sysconf_names["SC_CLK_TCK"])


class SessiondFootprintTests(unittest.TestCase):
    def test_idle_footprint_cpu_and_clean_shutdown(self) -> None:
        with tempfile.TemporaryDirectory(prefix="omakade-sessiond-footprint-") as scratch:
            root = Path(scratch)
            runtime = root / "runtime"
            config = root / "config"
            data = root / "data"
            state = root / "state"
            for directory in (runtime, config, data, state):
                directory.mkdir(mode=0o700)

            env = os.environ.copy()
            env["XDG_RUNTIME_DIR"] = str(runtime)
            env["XDG_CONFIG_HOME"] = str(config)
            env["XDG_DATA_HOME"] = str(data)
            env["XDG_STATE_HOME"] = str(state)
            env["HYPRLAND_INSTANCE_SIGNATURE"] = ""
            env["QT_QPA_PLATFORM"] = "offscreen"

            proc = subprocess.Popen(
                [str(SESSIOND)],
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                instance_lock = runtime / "omakade-sessiond.lock"
                db_lock = data / "omakade" / "library.sqlite3.sessiond.lock"
                deadline = time.monotonic() + 10.0
                while time.monotonic() < deadline:
                    if proc.poll() is not None:
                        out, err = proc.communicate(timeout=2)
                        self.fail(f"omakade-sessiond exited early ({proc.returncode}): {out}\n{err}")
                    if instance_lock.exists() and db_lock.exists():
                        break
                    time.sleep(0.02)
                self.assertTrue(instance_lock.exists(), "omakade-sessiond never created instance lock")
                self.assertTrue(db_lock.exists(), "omakade-sessiond never opened session database")

                # Measure idle CPU over a short window once initialized.
                cpu_before = read_cpu_seconds(proc.pid)
                time.sleep(0.25)
                self.assertIsNone(proc.poll(), "omakade-sessiond exited during idle check")
                cpu_delta = read_cpu_seconds(proc.pid) - cpu_before

                metrics = read_smaps_rollup(proc.pid)
                if metrics is not None and "Private_Dirty" in metrics:
                    dirty_kib = metrics["Private_Dirty"]
                    uss_kib = metrics.get("Private_Clean", 0) + dirty_kib
                    pss_kib = metrics.get("Pss", 0)
                    rss_kib = metrics.get("Rss", 0)
                    print(
                        f"omakade-sessiond idle baseline: dirty={dirty_kib} KiB "
                        f"USS={uss_kib} KiB PSS={pss_kib} KiB RSS={rss_kib} KiB "
                        f"idle_cpu={cpu_delta:.4f}s",
                        flush=True,
                    )
                    self.assertLessEqual(
                        dirty_kib,
                        MAX_IDLE_PRIVATE_DIRTY_KIB,
                        f"omakade-sessiond idle Private_Dirty {dirty_kib} KiB exceeded "
                        f"{MAX_IDLE_PRIVATE_DIRTY_KIB} KiB",
                    )
                    self.assertLessEqual(
                        uss_kib,
                        MAX_IDLE_USS_KIB,
                        f"omakade-sessiond idle USS {uss_kib} KiB exceeded {MAX_IDLE_USS_KIB} KiB",
                    )
                self.assertLess(
                    cpu_delta,
                    MAX_IDLE_CPU_SECONDS,
                    f"omakade-sessiond burned {cpu_delta:.3f}s CPU in 0.25s while idle",
                )

                proc.send_signal(signal.SIGTERM)
                proc.wait(timeout=5)
                # QCoreApplication exits cleanly on SIGTERM (0 or -SIGTERM depending on handler).
                self.assertIn(proc.returncode, (0, -signal.SIGTERM))
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)
                if proc.stdout:
                    proc.stdout.close()
                if proc.stderr:
                    proc.stderr.close()


if __name__ == "__main__":
    unittest.main()
