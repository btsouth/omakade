#!/usr/bin/env python3
"""The guide's clip recorder and a screen recording started from Omarchy leave each other alone.

Runs omarchy-plugin/guide-files.py against a fake gpu-screen-recorder that writes its -o
file and exits on SIGINT, the way Omarchy's recorder stops it.
"""
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock
import types
from pathlib import Path

HELPER = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else None

# Bash, so the process keeps the recorder's name in its command line as the real one does.
# FAKE_ARGV0 sets that name, as Omarchy's launch by bare name would.
FAKE_RECORDER = r"""#!/bin/bash
if [ -n "$FAKE_START_LOG" ]; then printf '%s\n' "$$" >> "$FAKE_START_LOG"; fi
if [ -n "$FAKE_START_GATE" ]; then
  while [ ! -e "$FAKE_START_GATE" ]; do sleep 0.01; done
fi
sleep "${FAKE_START_DELAY:-0}"
exec -a "${FAKE_ARGV0:-$0}" python3 -c 'import os, signal, sys, time
signal.signal(signal.SIGINT, signal.SIG_IGN if os.environ.get("FAKE_IGNORE_INT") else lambda *a: sys.exit(0))
# Publish readiness only after the signal handler is installed.
if not os.environ.get("FAKE_NO_OUTPUT"):
    with open(sys.argv[sys.argv.index("-o") + 1], "w") as output:
        output.write("video")
while True: time.sleep(0.05)' "$@"
"""


class GuideRecorderTests(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.TemporaryDirectory()
        root = Path(self.root.name)
        self.bin = root / 'bin'
        self.videos = root / 'videos'
        for path in (self.bin, self.videos):
            path.mkdir()
        recorder = self.bin / 'gpu-screen-recorder'
        recorder.write_text(FAKE_RECORDER)
        recorder.chmod(0o755)
        for name in ('omarchy-notification-send', 'omarchy-shell'):
            (self.bin / name).write_text('#!/bin/sh\nexit 0\n')
            (self.bin / name).chmod(0o755)
        self.env = dict(os.environ, PATH=f'{self.bin}:{os.environ["PATH"]}', HOME=str(root),
                        XDG_STATE_HOME=str(root / 'state'), XDG_CONFIG_HOME=str(root / 'config'),
                        OMARCHY_SCREENRECORD_DIR=str(self.videos),
                        OMAKADE_GUIDE_RECORD_POLL_INTERVAL='0.02')
        self.processes = []

    def tearDown(self):
        subprocess.run(['pkill', '-KILL', '-f', str(self.bin / 'gpu-screen-recorder')], check=False)
        for process in self.processes:
            process.kill()
            process.wait()
        self.root.cleanup()

    def helper(self, *arguments):
        return subprocess.run([sys.executable, '-I', str(HELPER), *arguments], env=self.env,
                              capture_output=True, text=True, timeout=20)

    def status(self):
        return json.loads(self.helper('status').stdout)

    def omarchy_recording(self):
        # Omarchy starts its recorder by name, and finds and stops it with "^gpu-screen-recorder".
        process = subprocess.Popen(['gpu-screen-recorder', '-w', 'TEST-1', '-o', str(self.videos / 'omarchy.mp4')],
                                   env=dict(self.env, FAKE_ARGV0='gpu-screen-recorder'))
        self.processes.append(process)
        deadline = time.monotonic() + 5
        while not (self.videos / 'omarchy.mp4').exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        return process

    def omarchy_pids(self):
        found = subprocess.run(['pgrep', '-f', '^gpu-screen-recorder'], capture_output=True, text=True).stdout
        return {int(pid) for pid in found.split()}

    def module(self):
        module = types.ModuleType('guide_files')
        with mock.patch.dict(os.environ, self.env):
            exec(compile(HELPER.read_text().split("command = sys.argv[1]")[0],
                         str(HELPER), 'exec'), module.__dict__)
        module.notify = mock.Mock()
        module.refresh_indicators = mock.Mock()
        return module

    def test_concurrent_starts_launch_only_one_recorder(self):
        log = Path(self.root.name) / 'starts'
        gate = Path(self.root.name) / 'start-gate'
        self.env.update(FAKE_START_LOG=str(log), FAKE_START_GATE=str(gate))
        first = subprocess.Popen([sys.executable, '-I', str(HELPER), 'record', 'TEST-1'],
                                 env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.processes.append(first)
        deadline = time.monotonic() + 5
        while (not log.exists() or not log.read_text().splitlines()) and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertEqual(len(log.read_text().splitlines()), 1)
        # Launch the second caller while the first still holds the start lock.
        second = subprocess.Popen([sys.executable, '-I', str(HELPER), 'record', 'TEST-1'],
                                  env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.processes.append(second)
        time.sleep(0.15)
        self.assertIsNone(first.poll())
        self.assertIsNone(second.poll())
        gate.write_text('go')
        for command in (first, second):
            command.communicate(timeout=20)
            self.assertEqual(command.returncode, 0)
        self.assertEqual(len(log.read_text().splitlines()), 1)
        clip = self.status()['recording']['pid']
        self.assertEqual(self.helper('record-stop', str(clip)).returncode, 0)
        # A released lock must allow the next clip to start.
        self.assertEqual(self.helper('record', 'TEST-1').returncode, 0)
        self.assertEqual(len(log.read_text().splitlines()), 2)

    def test_state_directory_failure_does_not_launch(self):
        Path(self.env['XDG_STATE_HOME']).write_text('not a directory')
        module = self.module()
        with mock.patch.object(module.subprocess, 'Popen') as launch:
            self.assertEqual(module.record('TEST-1'), 1)
        launch.assert_not_called()
        module.notify.assert_called_once()

    def test_state_write_failure_terminates_launched_recorder(self):
        module = self.module()
        write_text = Path.write_text
        launch = subprocess.Popen

        def write(path, *args, **kwargs):
            if path == module.clip_record:
                raise OSError('state write refused')
            return write_text(path, *args, **kwargs)

        def start(*args, **kwargs):
            process = launch(*args, **kwargs, env=self.env)
            self.processes.append(process)
            return process

        with (mock.patch.dict(os.environ, self.env),
              mock.patch.object(Path, 'write_text', write),
              mock.patch.object(module.subprocess, 'Popen', start)):
            self.assertEqual(module.record('TEST-1'), 1)
        self.assertEqual(len(self.processes), 1)
        self.assertIsNotNone(self.processes[0].poll())
        self.assertIsNone(module.own_clip())
        module.notify.assert_called_once_with('Recording failed', 'The recording state could not be saved')

    def test_start_timeout_terminates_recorder(self):
        self.env['OMAKADE_GUIDE_START_TIMEOUT'] = '0.4'
        module = self.module()
        launch = subprocess.Popen

        def start(*args, **kwargs):
            process = launch(*args, **kwargs, env=dict(self.env, FAKE_NO_OUTPUT='1'))
            self.processes.append(process)
            return process

        with (mock.patch.dict(os.environ, self.env),
              mock.patch.object(module.subprocess, 'Popen', start)):
            self.assertEqual(module.record('TEST-1'), 1)
        self.assertIsNotNone(self.processes[0].poll())
        self.assertIsNone(module.own_clip())
        module.notify.assert_called_once_with('Recording failed', 'The recorder could not start')

    def test_incomplete_stop_retains_ownership(self):
        self.env.update(FAKE_IGNORE_INT='1', OMAKADE_GUIDE_STOP_TIMEOUT='0.4')
        self.assertEqual(self.helper('record', 'TEST-1').returncode, 0)
        clip = self.status()['recording']['pid']
        record = Path(self.env['XDG_STATE_HOME']) / 'omarchy/guide/recording.json'
        original = record.read_text()
        self.assertEqual(self.helper('record-stop', str(clip)).returncode, 1)
        self.assertEqual(record.read_text(), original)
        self.assertEqual(self.status()['recording']['pid'], clip)
        # A second start must still see the owned recorder.
        self.assertEqual(self.helper('record', 'TEST-1').returncode, 0)
        self.assertEqual(record.read_text(), original)

    def test_omarchy_recording_is_not_the_guides(self):
        omarchy = self.omarchy_recording()
        self.assertNotIn('recording', self.status())
        # The guide records its own clip next to it.
        self.assertEqual(self.helper('record', 'TEST-1').returncode, 0)
        clip = self.status()['recording']['pid']
        self.assertNotEqual(clip, omarchy.pid)
        # Omarchy's pattern sees only its own recorder, so its stop leaves the clip alone.
        self.assertEqual(self.omarchy_pids(), {omarchy.pid})
        # The guide stops only its clip, never Omarchy's recording.
        self.assertNotEqual(self.helper('record-stop', str(omarchy.pid)).returncode, 0)
        self.assertIsNone(omarchy.poll())
        self.assertEqual(self.helper('record-stop', str(clip)).returncode, 0)
        self.assertNotIn('recording', self.status())
        self.assertIsNone(omarchy.poll())
        clips = [path for path in self.videos.iterdir() if path.name.startswith('screenrecording-')]
        self.assertEqual(len(clips), 1)

    def replay_buffer(self, *extra):
        replays = self.videos / 'replays'
        replays.mkdir(exist_ok=True)
        process = subprocess.Popen([str(self.bin / 'gpu-screen-recorder'), '-w', 'TEST-1', '-r', '60', *extra,
                                    '-o', str(replays / 'buffer')], env=dict(self.env, FAKE_NO_OUTPUT='1'))
        self.processes.append(process)
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if any(entry.get('pid') == process.pid for entry in [self.status().get('replay', {})]):
                break
            if extra and time.monotonic() > deadline - 4:
                break
            time.sleep(0.1)
        return process

    def test_outside_replay_buffer_gets_the_save_tile(self):
        buffer = self.replay_buffer()
        self.assertEqual(self.status()['replay'], {'pid': buffer.pid, 'seconds': 60})

    def test_omakade_highlight_buffer_is_not_an_outside_buffer(self):
        # Omakade's own buffer reaches the card through Omakade as its Clip tile, so the
        # helper must not offer a second, whole-buffer save for it.
        runtime = Path(self.root.name) / 'runtime'
        self.replay_buffer('-ipc', str(runtime / 'omakade' / 'highlights-1-1.sock'))
        time.sleep(0.3)
        self.assertNotIn('replay', self.status())


if __name__ == '__main__':
    unittest.main()
