#!/usr/bin/env python3
"""Launch a RetroArch game with no Omakade window on two machines that share a sync folder."""

import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import time
import unittest


BINARY = sys.argv.pop(1)
ROM = b"headless-sync-rom"


class HeadlessSaveSyncTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.shared = self.root / "shared"
        self.shared.mkdir()

    def machine(self, name):
        home = self.root / name
        config = home / ".config"
        saves = home / "saves"
        rom = home / "roms" / "game.sfc"
        core = home / "cores" / "snes9x_libretro.so"
        for folder in (saves, rom.parent, core.parent, config / "omakade",
                       config / "retroarch" / "playlists", home / "bin"):
            folder.mkdir(parents=True)
        (home / "run").mkdir(mode=0o700)
        rom.write_bytes(ROM)
        core.write_bytes(b"core")
        (config / "retroarch" / "retroarch.cfg").write_text(
            f'savefile_directory = "{saves}"\n'
            f'playlist_directory = "{config / "retroarch" / "playlists"}"\n'
            'savefiles_in_content_dir = "false"\n'
            'sort_savefiles_enable = "false"\n'
            'sort_savefiles_by_content_enable = "false"\n')
        (config / "retroarch" / "playlists" / "Nintendo - Super Nintendo Entertainment System.lpl"
         ).write_text(json.dumps({"version": "1.5", "items": [{
             "path": str(rom), "label": "Game", "core_path": str(core), "core_name": "Snes9x",
             "crc32": "", "db_name": "Nintendo - Super Nintendo Entertainment System.lpl"}]}))
        (config / "omakade" / "config.toml").write_text(
            "retroarch_enabled = true\nsave_sync_enabled = true\n"
            f"save_sync_folder = {json.dumps(str(self.shared))}\n")
        # Records the save the emulator would load, then exits.
        emulator = home / "bin" / "retroarch"
        emulator.write_text(f'#!/bin/sh\ncat "{saves}/game.srm" > "{home}/seen.tmp" 2>/dev/null\n'
                            f'echo $$ > "{home}/pid"\nmv "{home}/seen.tmp" "{home}/seen"\n')
        emulator.chmod(emulator.stat().st_mode | stat.S_IXUSR)
        return home

    def play(self, home):
        environment = {key: value for key, value in os.environ.items()
                       if key not in {"WAYLAND_DISPLAY", "DISPLAY", "HYPRLAND_INSTANCE_SIGNATURE"}
                       and not key.startswith("XDG_")}
        environment.update({"HOME": str(home), "XDG_RUNTIME_DIR": str(home / "run"),
                            "QT_QPA_PLATFORM": "offscreen",
                            "PATH": f"{home / 'bin'}:{os.environ['PATH']}"})
        key = hashlib.sha256(str(home / "roms" / "game.sfc").encode()).hexdigest()
        result = subprocess.run([BINARY, "--play", f"RetroArch::{key}"], env=environment,
                                capture_output=True, text=True, timeout=30, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        deadline = time.monotonic() + 10
        while not (home / "seen").exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue((home / "seen").exists(), "the emulator did not start")
        # Saves are left alone while an emulator runs, so let this one finish first.
        process = Path("/proc") / (home / "pid").read_text().strip()
        while process.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        return (home / "seen").read_bytes()

    def test_launch_without_a_window_syncs_saves_first(self):
        first = self.machine("first")
        (first / "saves" / "game.srm").write_bytes(b"PROGRESS-FROM-FIRST")
        self.assertEqual(self.play(first), b"PROGRESS-FROM-FIRST")
        self.assertTrue(list(self.shared.rglob("latest.json")), "the first save was not shared")

        second = self.machine("second")
        self.assertEqual(self.play(second), b"PROGRESS-FROM-FIRST")


if __name__ == "__main__":
    unittest.main()
