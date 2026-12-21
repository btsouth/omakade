#!/usr/bin/env python3
"""Readings and capture actions for the guide card. No Omakade dependency.

  status                 CPU/GPU load and temperature, running recorder processes
  screenshot OUTPUT      save OUTPUT's current frame where Omasnap saves screenshots
  record OUTPUT          record a clip of OUTPUT with the guide's own recorder
  record-stop PID        stop the clip `record` started
  replay-save PID        save the replay buffer of gpu-screen-recorder PID

Capture actions report through Omarchy notifications, and only after the file exists.
"""
import configparser
import datetime
import fcntl
from contextlib import contextmanager
import json
import math
import os
import re
import shutil
import signal
import sqlite3
import subprocess
import sys
import time
import urllib.parse
from pathlib import Path

home = Path.home()
config = Path(os.environ.get('XDG_CONFIG_HOME', home / '.config'))
state = Path(os.environ.get('XDG_STATE_HOME', home / '.local/state')) / 'omarchy/guide'
recorder = 'gpu-screen-recorder'


def _env_timeout(name, default):
    raw = os.environ.get(name)
    if not raw:
        return default
    try:
        value = float(raw)
    except ValueError:
        return default
    return value if math.isfinite(value) and 0 < value <= default else default


RECORD_START_TIMEOUT = _env_timeout('OMAKADE_GUIDE_START_TIMEOUT', 5)
RECORD_STOP_TIMEOUT = _env_timeout('OMAKADE_GUIDE_STOP_TIMEOUT', 5)
RECORD_POLL_INTERVAL = _env_timeout('OMAKADE_GUIDE_RECORD_POLL_INTERVAL', 0.1)
REPLAY_SAVE_TIMEOUT = 8
REPLAY_POLL_INTERVAL = 0.2
REPLAY_SETTLE_INTERVAL = 0.3


def xdg(name, default):
    try:
        content = (config / 'user-dirs.dirs').read_text()
        match = re.search(r'^XDG_' + name + r'_DIR="([^"]*)"', content, re.M)
        if match:
            return match[1].replace('$HOME', str(home))
    except OSError:
        pass
    return str(home / default)


def notify(headline, description='', image=''):
    command = ['omarchy-notification-send']
    if image:
        command += ['--image', image]
    command += [headline] + ([description] if description else [])
    try:
        subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=5)
    except (OSError, subprocess.SubprocessError):
        pass


def refresh_indicators():
    try:
        subprocess.run(['omarchy-shell', '-q', 'omarchy.indicators', 'refresh'],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3)
    except (OSError, subprocess.SubprocessError):
        pass


def read(path):
    try:
        return Path(path).read_text()
    except OSError:
        return None


def number(path, divisor=1):
    text = read(path)
    try:
        return round(int(text) / divisor) if text is not None else None
    except ValueError:
        return None


# ------------------------------------------------------------------ readings

_cpu_temp_sensor = None
_cpu_temp_retry_at = 0.0
_drm_gpu_sensor = None
_drm_gpu_retry_at = 0.0
_boot_time = ...
_last_cpu_ticks = None
SENSOR_RETRY_INTERVAL = 10.0


def cpu_ticks():
    ticks = list(map(int, Path('/proc/stat').read_text().splitlines()[0].split()[1:]))
    return ticks[3] + ticks[4], sum(ticks[:8])


def cpu_load(persist=True):
    # Load since the previous poll; a fresh open takes its own short sample.
    global _last_cpu_ticks
    sample = state / 'cpu.json'
    idle, total = cpu_ticks()
    previous = _last_cpu_ticks
    if previous is None:
        try:
            if time.time() - sample.stat().st_mtime < 5:
                previous = tuple(json.loads(sample.read_text()))
        except (OSError, ValueError, TypeError):
            pass
    if not previous or total <= previous[1]:
        previous = (idle, total)
        time.sleep(0.15)
        idle, total = cpu_ticks()
    _last_cpu_ticks = (idle, total)
    if persist:
        try:
            state.mkdir(parents=True, exist_ok=True)
            sample.write_text(json.dumps([idle, total]))
        except OSError:
            pass
    if total <= previous[1]:
        return None
    return round(100 * max(0, min(1, 1 - (idle - previous[0]) / (total - previous[1]))))


def cpu_temperature():
    global _cpu_temp_sensor, _cpu_temp_retry_at
    if _cpu_temp_sensor is not None:
        value = number(_cpu_temp_sensor, 1000)
        if value is not None:
            return value
        _cpu_temp_sensor = None
    now = time.monotonic()
    if now < _cpu_temp_retry_at:
        return None
    for sensor in Path('/sys/class/hwmon').glob('hwmon*'):
        if (read(sensor / 'name') or '').strip() in ('coretemp', 'k10temp', 'zenpower'):
            candidate = sensor / 'temp1_input'
            value = number(candidate, 1000)
            if value is not None:
                _cpu_temp_sensor = candidate
                return value
    _cpu_temp_retry_at = now + SENSOR_RETRY_INTERVAL
    return None


def gpu_readings():
    # Only driver-provided counters; a missing sensor stays absent.
    global _drm_gpu_sensor, _drm_gpu_retry_at
    if _drm_gpu_sensor is not None:
        busy_path, temp_path = _drm_gpu_sensor
        busy = number(busy_path)
        if busy is not None:
            return busy, (number(temp_path, 1000) if temp_path is not None else None)
        _drm_gpu_sensor = None
    now = time.monotonic()
    if now >= _drm_gpu_retry_at:
        for device in sorted(Path('/sys/class/drm').glob('card[0-9]*/device')):
            busy_path = device / 'gpu_busy_percent'
            busy = number(busy_path)
            if busy is None:
                continue
            temp_path = None
            temp = None
            for hwmon in (device / 'hwmon').glob('hwmon*'):
                candidate = hwmon / 'temp1_input'
                temp = number(candidate, 1000)
                if temp is not None:
                    temp_path = candidate
                    break
            _drm_gpu_sensor = (busy_path, temp_path)
            return busy, temp
        _drm_gpu_retry_at = now + SENSOR_RETRY_INTERVAL
    return nvidia_readings()


def nvidia_readings():
    # NVIDIA's driver has no busy counter in sysfs; nvidia-smi reports both.
    tool = shutil.which('nvidia-smi')
    if not tool:
        return None, None
    try:
        text = subprocess.run([tool, '--query-gpu=utilization.gpu,temperature.gpu',
                               '--format=csv,noheader,nounits'],
                              capture_output=True, text=True, timeout=2).stdout
    except (OSError, subprocess.SubprocessError):
        return None, None
    values = []
    for field in (text.splitlines() or [''])[0].split(','):
        try:
            values.append(round(float(field)))
        except ValueError:
            values.append(None)
    return tuple((values + [None, None])[:2])


def recorders():
    global _boot_time
    if _boot_time is ...:
        _boot_time = None
        for line in (read('/proc/stat') or '').splitlines():
            if line.startswith('btime '):
                _boot_time = int(line.split()[1])
                break
    boot = _boot_time
    ticks = os.sysconf('SC_CLK_TCK')
    found = []
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():
            continue
        try:
            args = (entry / 'cmdline').read_bytes().split(b'\0')
        except OSError:
            continue
        if not args or os.path.basename(args[0].decode(errors='replace')) != recorder:
            continue
        args = [a.decode(errors='replace') for a in args if a]
        stat = read(entry / 'stat') or ''
        fields = stat[stat.rfind(')') + 2:].split()
        started = boot + int(fields[19]) / ticks if boot is not None and len(fields) > 19 else None
        option = lambda name: args[args.index(name) + 1] if name in args[:-1] else None
        found.append(dict(pid=int(entry.name), started=started, replay=option('-r'), output=option('-o'),
                          ipc=option('-ipc')))
    return found


def process_start(pid):
    stat = read('/proc/%d/stat' % pid) or ''
    fields = stat[stat.rfind(')') + 2:].split()
    return int(fields[19]) if len(fields) > 19 else None


# The guide's clip, by process identity. A recording someone started elsewhere, such as
# Omarchy's screen recorder, is never shown as the guide's and never stopped by it.
clip_record = state / 'recording.json'


@contextmanager
def clip_lock():
    state.mkdir(parents=True, exist_ok=True)
    # Keep the lock inode: unlinking it would let waiters lock different files.
    with (state / 'recording.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def own_clip():
    try:
        with clip_lock():
            return locked_clip()
    except OSError:
        return None


def locked_clip():
    try:
        clip = json.loads(clip_record.read_text())
        pid = int(clip['pid'])
    except (OSError, ValueError, KeyError, TypeError):
        return None
    if own_recorder(pid) and process_start(pid) == clip.get('start'):
        return clip
    clip_record.unlink(missing_ok=True)
    return None


def status(persist_cpu=True):
    busy, gpu_temperature = gpu_readings()
    result = dict(cpu=cpu_load(persist=persist_cpu), cpuTemp=cpu_temperature(), gpu=busy, gpuTemp=gpu_temperature,
                  recording=None, replay=None)
    clip = own_clip()
    for process in recorders():
        # Omakade's own highlight buffer reaches the card through Omakade, as its Clip tile.
        if process['ipc'] and '/omakade/highlights-' in process['ipc']:
            continue
        if process['replay']:
            try:
                seconds = int(process['replay'])
            except ValueError:
                seconds = None
            result['replay'] = dict(pid=process['pid'], seconds=seconds)
        elif clip and process['pid'] == clip['pid']:
            result['recording'] = dict(pid=process['pid'], started=process['started'])
    return {key: value for key, value in result.items() if value is not None}


# ------------------------------------------------------------------ capture

def screenshot_path():
    settings = configparser.ConfigParser(interpolation=None)
    settings.read(config / 'omasnap/omasnap.conf')
    shots = Path(os.environ.get('OMASNAP_SCREENSHOT_DIR') or os.environ.get('OMARCHY_SCREENSHOT_DIR')
                 or settings.get('output', 'directory', fallback='').strip()
                 or str(Path(xdg('PICTURES', 'Pictures')) / 'Screenshots')).expanduser()
    shots.mkdir(parents=True, exist_ok=True)
    now = datetime.datetime.now()
    name = settings.get('output', 'filename', fallback='screenshot-{date}_{time}-{app}')
    for joined in ('-{app}', '_{app}', ' {app}', '{app}-', '{app}_', '{app} ', '{app}'):
        name = name.replace(joined, '')
    name = name.replace('{date}', now.strftime('%Y-%m-%d')).replace('{time}', now.strftime('%H-%M-%S')).replace('/', '-').lstrip('. -_').strip()
    if name.lower().endswith('.png'):
        name = name[:-4]
    name = name or now.strftime('screenshot-%Y-%m-%d_%H-%M-%S')
    path = shots / (name + '.png')
    suffix = 2
    while path.exists():
        path = shots / (name + '-' + str(suffix) + '.png')
        suffix += 1
    return path


def screenshot(output):
    path = screenshot_path()
    command = ['grim'] + (['-o', output] if output else []) + [str(path)]
    try:
        subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=10, check=True)
    except (OSError, subprocess.SubprocessError):
        pass
    if path.is_file() and path.stat().st_size:
        notify('Screenshot saved', path.name, str(path))
        print(path)
        return 0
    path.unlink(missing_ok=True)
    notify('Screenshot failed', 'The game frame could not be captured')
    return 1


def videos():
    path = Path(os.environ.get('OMARCHY_SCREENRECORD_DIR') or xdg('VIDEOS', 'Videos')).expanduser()
    path.mkdir(parents=True, exist_ok=True)
    return path


def record(output):
    try:
        with clip_lock():
            return start_clip(output)
    except OSError:
        notify('Recording failed', 'The recording state could not be saved')
        return 1


def terminate_recorder(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def start_clip(output):
    if locked_clip():
        return 0
    path = videos() / ('screenrecording-' + datetime.datetime.now().strftime('%Y-%m-%d_%H-%M-%S-%f') + '.mp4')
    # By full path: Omarchy finds its own recording with `pgrep -f "^gpu-screen-recorder"`,
    # and stops it with the same pattern, so a clip started this way is never taken for it.
    command = [shutil.which(recorder) or recorder, '-w', output, '-k', 'auto', '-f', '60', '-fm', 'cfr', '-fallback-cpu-encoding', 'yes',
               '-a', 'default_output', '-ac', 'aac', '-o', str(path)]
    try:
        process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    except OSError:
        notify('Recording failed', 'Install gpu-screen-recorder to record clips')
        return 1
    deadline = time.monotonic() + RECORD_START_TIMEOUT
    while process.poll() is None and not path.exists() and time.monotonic() < deadline:
        time.sleep(RECORD_POLL_INTERVAL)
    if process.poll() is not None or not path.exists():
        terminate_recorder(process)
        notify('Recording failed', 'The recorder could not start')
        return 1
    try:
        clip_record.write_text(json.dumps(dict(pid=process.pid, start=process_start(process.pid), path=str(path))))
    except OSError:
        terminate_recorder(process)
        notify('Recording failed', 'The recording state could not be saved')
        return 1
    refresh_indicators()
    return 0


def own_recorder(pid):
    args = (read('/proc/%d/cmdline' % pid) or '').split('\0')
    return args if args and os.path.basename(args[0]) == recorder else None


def record_stop(pid):
    with clip_lock():
        return stop_clip(pid)


def stop_clip(pid):
    clip = locked_clip()
    args = own_recorder(pid) if clip and clip['pid'] == pid else None
    if not args:
        return 1
    path = Path(args[args.index('-o') + 1]) if '-o' in args[:-1] else None
    os.kill(pid, signal.SIGINT)
    deadline = time.monotonic() + RECORD_STOP_TIMEOUT
    while own_recorder(pid) and process_start(pid) == clip['start'] and time.monotonic() < deadline:
        time.sleep(RECORD_POLL_INTERVAL)
    if own_recorder(pid) and process_start(pid) == clip['start']:
        notify('Recording still stopping', 'Try stopping the clip again')
        return 1
    clip_record.unlink(missing_ok=True)
    refresh_indicators()
    if path and path.is_file() and path.stat().st_size:
        notify('Screen recording saved', path.name)
        return 0
    notify('Recording failed', 'No video was saved')
    return 1


def replay_save(pid):
    args = own_recorder(pid)
    if not args or '-r' not in args:
        return 1
    folder = Path(args[args.index('-o') + 1]) if '-o' in args[:-1] else videos()
    before = {f: f.stat().st_mtime for f in folder.glob('*') if f.is_file()} if folder.is_dir() else {}
    os.kill(pid, signal.SIGUSR1)
    deadline = time.monotonic() + REPLAY_SAVE_TIMEOUT
    while time.monotonic() < deadline:
        time.sleep(REPLAY_POLL_INTERVAL)
        for f in folder.glob('*') if folder.is_dir() else []:
            try:
                fresh = f.is_file() and f.stat().st_size and f.stat().st_mtime != before.get(f)
            except OSError:
                fresh = False
            if fresh and f.suffix.lower() in ('.mp4', '.mkv', '.webm', '.flv'):
                time.sleep(REPLAY_SETTLE_INTERVAL)
                notify('Replay saved', f.name)
                return 0
    notify('Replay could not be saved', 'The replay buffer did not write a file')
    return 1


def _ws_tokens(ws):
    if not isinstance(ws, dict):
        return set()
    tokens = set()
    wid = ws.get('id')
    if wid is not None and wid != 0:
        try:
            tokens.add(('id', int(wid)))
        except (TypeError, ValueError):
            pass
    for field in ('name', 'address'):
        val = ws.get(field)
        if isinstance(val, str) and val.strip():
            tokens.add(('name', val.strip()))
    return tokens


def verified_game_geometry_from_state(output, window_addr, expected_win_pid, win, monitors, clients):
    # Pure verification helper (also unit-tested directly against multi-monitor fixtures):
    # verify exact address, owning PID, mapped/not hidden, monitor match, active workspace match,
    # complete containment within that monitor's logical bounds (accounting for scale & 90/270-degree
    # rotation), and zero visible covering windows intersecting the rect.
    if not output or not window_addr or expected_win_pid <= 0:
        return None
    if not isinstance(win, dict) or not isinstance(monitors, list) or not isinstance(clients, list):
        return None
    mon_match = None
    for m in monitors:
        if isinstance(m, dict) and m.get('name') == output:
            mon_match = m
            break
    if not mon_match:
        return None
    addr_lower = str(window_addr).lower()
    # Always resolve the target window from the latest clients list so a game that closed, hid,
    # moved, resized, or was replaced after activewindow was queried can never be captured.
    target = None
    for c in clients:
        if isinstance(c, dict) and str(c.get('address', '')).lower() == addr_lower:
            target = c
            break
    if target is None:
        return None
    active_addr = str(win.get('address', '')).lower()
    if active_addr and active_addr != addr_lower and win.get('monitor') == mon_match.get('id'):
        # Another window is focused on the game's own monitor: fail closed.
        return None
    if active_addr == addr_lower:
        # Reject inconsistent snapshots where the game moved, resized, hid, or changed fullscreen
        # state between the activewindow query and the clients query.
        if (win.get('at') != target.get('at') or win.get('size') != target.get('size')
                or int(win.get('fullscreen', 0) or 0) != int(target.get('fullscreen', 0) or 0)
                or win.get('monitor') != target.get('monitor')):
            return None
    try:
        if int(target.get('pid', 0)) != expected_win_pid:
            return None
    except (TypeError, ValueError):
        return None
    if not target.get('mapped', False) or target.get('hidden', False):
        return None
    if mon_match.get('id') != target.get('monitor'):
        return None
    win_ws_tokens = _ws_tokens(target.get('workspace'))
    mon_active_tokens = _ws_tokens(mon_match.get('activeWorkspace'))
    if not mon_active_tokens or not (win_ws_tokens & mon_active_tokens):
        return None
    at = target.get('at')
    size = target.get('size')
    if not (isinstance(at, list) and len(at) == 2 and isinstance(size, list) and len(size) == 2
            and int(size[0]) > 0 and int(size[1]) > 0):
        return None
    gx, gy, gw, gh = int(at[0]), int(at[1]), int(size[0]), int(size[1])

    # Require the entire game rectangle to lie within the verified monitor's logical bounds so
    # a floating window straddling two displays can never leak pixels from an adjacent monitor.
    try:
        mx = int(mon_match.get('x', 0))
        my = int(mon_match.get('y', 0))
        raw_w = int(mon_match.get('width', 0))
        raw_h = int(mon_match.get('height', 0))
        scale = float(mon_match.get('scale', 1) or 1)
        transform = int(mon_match.get('transform', 0) or 0)
    except (TypeError, ValueError):
        return None
    if raw_w <= 0 or raw_h <= 0 or scale <= 0:
        return None
    if transform in (1, 3, 5, 7):
        raw_w, raw_h = raw_h, raw_w
    mw = math.ceil(raw_w / scale)
    mh = math.ceil(raw_h / scale)
    if gx < mx or gy < my or gx + gw > mx + mw or gy + gh > my + mh:
        return None

    active_ws_tokens = set(win_ws_tokens)
    special_ws_tokens = set()
    for m in monitors:
        if not isinstance(m, dict):
            continue
        active_ws_tokens |= _ws_tokens(m.get('activeWorkspace'))
        sws_tokens = _ws_tokens(m.get('specialWorkspace'))
        active_ws_tokens |= sws_tokens
        special_ws_tokens |= sws_tokens

    try:
        is_fullscreen = int(target.get('fullscreen', 0) or 0) in (1, 2)
    except (TypeError, ValueError):
        is_fullscreen = False

    # Refuse capture if another mapped, non-hidden window on any visible workspace could cover
    # the game. When the game is fullscreen/maximized on its workspace, non-floating, non-pinned
    # windows on that same workspace sit strictly underneath it (e.g. Omakade or Steam behind the
    # game), while floating, pinned, cross-monitor, or visible special-workspace windows still block.
    for other in clients:
        if not isinstance(other, dict):
            continue
        if str(other.get('address', '')).lower() == addr_lower:
            continue
        if not other.get('mapped', False) or other.get('hidden', False):
            continue
        other_ws_tokens = _ws_tokens(other.get('workspace'))
        if not (other_ws_tokens & active_ws_tokens):
            continue
        same_ws = bool(win_ws_tokens and (other_ws_tokens & win_ws_tokens))
        on_special = bool(other_ws_tokens & special_ws_tokens)
        try:
            other_fullscreen = int(other.get('fullscreen', 0) or 0) != 0
        except (TypeError, ValueError):
            other_fullscreen = bool(other.get('fullscreen'))
        if (is_fullscreen and same_ws and not on_special and not other.get('floating', False)
                and not other.get('pinned', False) and not other_fullscreen):
            continue
        oat = other.get('at')
        osize = other.get('size')
        if not (isinstance(oat, list) and len(oat) == 2 and isinstance(osize, list) and len(osize) == 2):
            continue
        ox, oy, ow, oh = int(oat[0]), int(oat[1]), int(osize[0]), int(osize[1])
        if ow > 0 and oh > 0 and gx < ox + ow and gx + gw > ox and gy < oy + oh and gy + gh > oy:
            return None
    return f'{gx},{gy} {gw}x{gh}'


def verified_game_geometry(output, window_addr, expected_win_pid):
    if not output or not window_addr or expected_win_pid <= 0:
        return None
    try:
        aw = subprocess.run(['hyprctl', 'activewindow', '-j'], capture_output=True, text=True, timeout=2)
        mons = subprocess.run(['hyprctl', 'monitors', '-j'], capture_output=True, text=True, timeout=2)
        cl = subprocess.run(['hyprctl', 'clients', '-j'], capture_output=True, text=True, timeout=2)
        if aw.returncode != 0 or mons.returncode != 0 or cl.returncode != 0:
            return None
        win = json.loads(aw.stdout)
        monitors = json.loads(mons.stdout)
        clients = json.loads(cl.stdout)
    except (OSError, ValueError, subprocess.SubprocessError):
        return None
    return verified_game_geometry_from_state(output, window_addr, expected_win_pid, win, monitors, clients)


def ask_capture_scale(geometry, requested_scale=1.0, max_dim=1600):
    factor = float(requested_scale)
    try:
        dims = geometry.split(' ', 1)[1].split('x', 1)
        longest = max(int(dims[0]), int(dims[1]))
        if longest > max_dim:
            factor = min(factor, float(max_dim) / longest)
    except (IndexError, ValueError):
        pass
    return factor


def ask_shot(output, scale, folder, window_addr='', window_pid=''):
    # Strictly require a verified active game window on the claimed output; never fall back
    # to capturing an arbitrary monitor or all displays.
    try:
        factor = float(scale)
        pid_val = int(window_pid)
    except ValueError:
        return 1
    if not output or not 0 < factor <= 4 or not folder or not window_addr or pid_val <= 0:
        return 1
    geometry = verified_game_geometry(output, window_addr, pid_val)
    if not geometry:
        return 1
    factor = ask_capture_scale(geometry, factor, 1600)
    target = Path(folder)
    if target.is_symlink():
        return 1
    try:
        target.mkdir(mode=0o700, parents=True, exist_ok=True)
        os.chmod(target, 0o700)
    except OSError:
        return 1
    if target.is_symlink() or not target.is_dir():
        return 1
    path = target / ('ask-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '.jpg')
    command = ['grim', '-t', 'jpeg', '-q', '80', '-s', format(factor, '.4f'), '-g', geometry, str(path)]
    try:
        subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=10, check=True)
    except (OSError, subprocess.SubprocessError):
        pass
    if path.is_file() and not path.is_symlink() and path.stat().st_size:
        # Revalidate immediately after grim finishes and discard the capture if the game disappeared,
        # moved, resized, or became covered during the capture window.
        if verified_game_geometry(output, window_addr, pid_val) != geometry:
            path.unlink(missing_ok=True)
            return 1
        try:
            os.chmod(path, 0o600)
        except OSError:
            path.unlink(missing_ok=True)
            return 1
        print(path)
        return 0
    path.unlink(missing_ok=True)
    return 1


def ask_drop(path_str, folder):
    if not path_str or not folder:
        return 1
    try:
        root = Path(folder).resolve(strict=True)
        target = Path(path_str)
        if target.is_symlink():
            return 1
        resolved = target.resolve(strict=True)
        if resolved.parent != root or not resolved.is_file():
            return 1
        resolved.unlink(missing_ok=True)
        return 0
    except OSError:
        return 1


def system_status(output):
    info = dict(
        powerAvailable=False,
        powerProfile='',
        powerProfiles=[],
        holdActive=False,
        nightLightAvailable=False,
        nightLightEnabled=False,
        nightLightTemp=4000,
        brightnessAvailable=False,
        brightness=-1,
    )
    if shutil.which('powerprofilesctl'):
        try:
            cur = subprocess.run(['powerprofilesctl', 'get'], capture_output=True, text=True, timeout=1)
            if cur.returncode == 0 and cur.stdout.strip():
                info['powerAvailable'] = True
                info['powerProfile'] = cur.stdout.strip()
            listed = subprocess.run(['powerprofilesctl', 'list'], capture_output=True, text=True, timeout=1)
            if listed.returncode == 0:
                found = []
                for line in listed.stdout.splitlines():
                    stripped = line.lstrip(' *').strip()
                    if stripped.endswith(':'):
                        name = stripped[:-1].strip()
                        if name in ('power-saver', 'balanced', 'performance') and name not in found:
                            found.append(name)
                # Keep logical order power-saver -> balanced -> performance.
                info['powerProfiles'] = [p for p in ('power-saver', 'balanced', 'performance') if p in found]
            holds = subprocess.run(['powerprofilesctl', 'list-holds'], capture_output=True, text=True, timeout=1)
            if holds.returncode == 0 and 'omakade' in holds.stdout.lower():
                info['holdActive'] = True
        except (OSError, subprocess.SubprocessError):
            pass
    if shutil.which('omarchy-toggle-nightlight') and shutil.which('hyprctl'):
        try:
            nl = subprocess.run(['omarchy-toggle-nightlight', '--status'], capture_output=True, text=True, timeout=1)
            if nl.returncode == 0:
                parsed = json.loads(nl.stdout.strip() or '{}')
                if 'enabled' in parsed:
                    info['nightLightAvailable'] = True
                    info['nightLightEnabled'] = bool(parsed.get('enabled'))
                    temp = parsed.get('temperature')
                    if isinstance(temp, (int, float)) and 1000 <= int(temp) <= 20000:
                        info['nightLightTemp'] = int(temp)
        except (OSError, subprocess.SubprocessError, ValueError):
            pass
    if output and shutil.which('omarchy-brightness-display'):
        try:
            br = subprocess.run(['omarchy-brightness-display', '--no-osd', '--monitor', output],
                                capture_output=True, text=True, timeout=1)
            if br.returncode == 0:
                text = br.stdout.strip().rstrip('%')
                if text.isdigit():
                    info['brightnessAvailable'] = True
                    info['brightness'] = int(text)
        except (OSError, subprocess.SubprocessError):
            pass
    return info


def system_power(profile):
    if profile not in ('power-saver', 'balanced', 'performance'):
        return 1
    if not shutil.which('powerprofilesctl'):
        return 1
    try:
        r = subprocess.run(['powerprofilesctl', 'set', profile], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=2)
        return r.returncode
    except (OSError, subprocess.SubprocessError):
        return 1


def system_nightlight(target):
    if target not in ('on', 'off') or not shutil.which('hyprctl'):
        return 1
    args = ['hyprctl', 'hyprsunset', 'identity'] if target == 'off' else ['hyprctl', 'hyprsunset', 'temperature', '4000']
    try:
        r = subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=2)
        if shutil.which('omarchy-shell'):
            subprocess.run(['omarchy-shell', '-q', 'nightlight', 'refresh'], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=1)
        return r.returncode
    except (OSError, subprocess.SubprocessError):
        return 1


def system_brightness(output, value):
    if not output or not shutil.which('omarchy-brightness-display'):
        return 1
    try:
        pct = int(value)
    except ValueError:
        return 1
    if not 10 <= pct <= 100:
        return 1
    try:
        r = subprocess.run(['omarchy-brightness-display', '--no-osd', '--monitor', output, f'{pct}%'],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=2)
        return r.returncode
    except (OSError, subprocess.SubprocessError):
        return 1


def _clean_text(value, limit=80):
    text = re.sub(r'[\x00-\x1f\x7f]+', ' ', str(value or '')).strip()
    text = re.sub(r'\s+', ' ', text)
    return text[:limit]


def _make_play_key(source, runner, app_id):
    s = str(source or '').strip()
    r = str(runner or '').strip()
    a = str(app_id or '').strip()
    if not s or not a or ':' in s or ':' in r:
        return ''
    key = f'{s}:{r}:{a}'
    if any(ord(ch) < 0x20 or ord(ch) == 0x7f for ch in key):
        return ''
    return key


_SOURCE_SETTING_KEYS = {
    'steam_enabled': 'Steam',
    'lutris_enabled': 'Lutris',
    'heroic_enabled': 'Heroic',
    'gog_enabled': 'GOG',
    'faugus_enabled': 'Faugus',
    'retroarch_enabled': 'RetroArch',
    'pcsx2_enabled': 'PCSX2',
    'rpcs3_enabled': 'RPCS3',
    'ppsspp_enabled': 'PPSSPP',
    'ryujinx_enabled': 'Ryujinx',
    'shadps4_enabled': 'shadPS4',
    'cemu_enabled': 'Cemu',
    'melonds_enabled': 'melonDS',
    'xenia_enabled': 'Xenia',
    'lichii_enabled': 'Lichii',
    'kyty_enabled': 'Kyty',
    'native_ports_enabled': 'Ports',
    'game_vibes_enabled': 'Game Vibes',
    'minecraft_enabled': 'Minecraft',
    'geforcenow_enabled': 'GeForce NOW',
    'xboxcloud_enabled': 'Xbox Cloud Gaming',
    'bottles_enabled': 'Bottles',
    'itch_enabled': 'Itch.io',
    'scummvm_enabled': 'ScummVM',
    'dolphin_enabled': 'Dolphin',
    'battlenet_enabled': 'Battle.net',
    'xodus_enabled': 'Xodus Nexus',
    'epic_enabled': 'Epic Games',
}

_STANDALONE_SESSION_ALIASES = {
    'retroarch': (
        'mgba', 'sameboy', 'bsnes', 'snes9x', 'nestopia', 'fceux', 'mednafen',
        'mupen64plus', 'blastem', 'gens', 'flycast', 'duckstation', 'azahar', 'xemu',
    ),
    'ryujinx': ('eden',),
}


def _read_omakade_config_text():
    cfg_root = Path(os.environ.get('XDG_CONFIG_HOME', home / '.config'))
    cfg = cfg_root / 'omakade' / 'config.toml'
    try:
        st = cfg.lstat()
        if cfg.is_symlink() or not cfg.is_file() or st.st_uid != os.getuid() or st.st_size > 256 * 1024:
            return ''
        return cfg.read_text(errors='ignore')
    except OSError:
        return ''


def _highlights_enabled():
    text = _read_omakade_config_text()
    return bool(re.search(r'(?m)^\s*highlights\s*=\s*true\s*$', text))


def _disabled_sources():
    text = _read_omakade_config_text()
    if not text:
        return set()
    disabled = set()
    for match in re.finditer(r'(?m)^\s*([a-z0-9_]+)\s*=\s*(true|false)\s*$', text):
        key, val = match.group(1), match.group(2)
        src = _SOURCE_SETTING_KEYS.get(key)
        if not src:
            continue
        if val == 'false':
            disabled.add(src)
        else:
            disabled.discard(src)
    return disabled


def _safe_nonneg_int(val, default=-1):
    if val is None or isinstance(val, bool):
        return default
    if isinstance(val, int):
        return val if val >= 0 else default
    try:
        num = float(val)
    except (ValueError, TypeError, OverflowError):
        return default
    if not math.isfinite(num) or num < 0:
        return default
    try:
        return int(num)
    except (ValueError, OverflowError):
        return default


def bar_status():
    result = dict(running=False, title='', source='', elapsedSeconds=0, recording=False, highlightsAvailable=False)
    runtime = os.environ.get('XDG_RUNTIME_DIR')
    if runtime:
        snap = Path(runtime) / 'omakade' / 'live-sessions.json'
        try:
            st = snap.lstat()
            if not snap.is_symlink() and snap.is_file() and st.st_uid == os.getuid() and st.st_size <= 512 * 1024:
                data = json.loads(snap.read_text())
                if isinstance(data, dict):
                    dpid = _safe_nonneg_int(data.get('daemonPid'), 0)
                    dstart = _safe_nonneg_int(data.get('daemonProcStart'), -1)
                    if dpid > 0 and dstart >= 0 and process_start(dpid) == dstart:
                        sessions = data.get('sessions')
                        if isinstance(sessions, list):
                            first = next((item for item in sessions if isinstance(item, dict)), None)
                            if first is not None:
                                result['running'] = True
                                raw_path = first.get('path')
                                fallback_name = Path(str(raw_path)).name if raw_path else ''
                                result['title'] = _clean_text(first.get('name') or fallback_name or 'Playing')
                                result['source'] = _clean_text(first.get('source') or '', 40)
                                result['elapsedSeconds'] = _safe_epoch(first.get('elapsedSeconds'))
        except (OSError, ValueError, TypeError, OverflowError):
            pass
    try:
        if own_clip():
            result['recording'] = True
            if not result['running']:
                result['running'] = True
                result['title'] = 'Recording'
    except OSError:
        pass
    if result['running'] and _highlights_enabled():
        result['highlightsAvailable'] = True
    return result


def _safe_epoch(val):
    if val is None or isinstance(val, bool):
        return 0
    if isinstance(val, int):
        return val if val > 0 else 0
    try:
        num = float(val)
    except (ValueError, TypeError, OverflowError):
        return 0
    if not math.isfinite(num) or num <= 0:
        return 0
    try:
        return int(num)
    except (ValueError, OverflowError):
        return 0


def bar_recent_games(db_path=None, limit=5):
    if db_path is None:
        data_root = Path(os.environ.get('XDG_DATA_HOME', home / '.local/share'))
        db_path = data_root / 'omakade' / 'library.sqlite3'
    else:
        db_path = Path(db_path)
    try:
        st = db_path.lstat()
        if db_path.is_symlink() or not db_path.is_file() or st.st_uid != os.getuid():
            return [], 'RECENT GAMES'
    except OSError:
        return [], 'RECENT GAMES'

    uri = 'file:' + urllib.parse.quote(str(db_path)) + '?mode=ro'
    try:
        con = sqlite3.connect(uri, uri=True, timeout=0.25)
    except sqlite3.Error:
        return [], 'RECENT GAMES'

    try:
        cur = con.cursor()
        tables = {row[0] for row in cur.execute("SELECT name FROM sqlite_master WHERE type='table'")}

        def cols(table):
            if table not in tables:
                return set()
            return {row[1] for row in cur.execute(f'PRAGMA table_info("{table}")')}

        activity = {}
        if 'launch_activity' in tables:
            for src, run, aid, ts in cur.execute(
                'SELECT source, runner, app_id, last_launched FROM launch_activity'
            ):
                activity[(str(src or ''), str(run or ''), str(aid or ''))] = _safe_epoch(ts)

        user_flags = {}
        if 'user_game_flags' in tables:
            for src, run, aid, fav_ov, hid_ov in cur.execute(
                'SELECT source, runner, app_id, favorite, hidden FROM user_game_flags'
            ):
                user_flags[(str(src or ''), str(run or ''), str(aid or ''))] = (fav_ov, hid_ov)

        play_sessions = {}
        if 'play_sessions' in tables:
            ps_cols = cols('play_sessions')
            src_col = 'source' if 'source' in ps_cols else "''"
            if 'game_path' in ps_cols and 'started_at' in ps_cols:
                end_expr = 'CASE WHEN ended_at > 0 THEN ended_at ELSE started_at END' if 'ended_at' in ps_cols else 'started_at'
                for psrc, gpath, ts in cur.execute(
                    f'SELECT {src_col}, game_path, MAX({end_expr}) FROM play_sessions GROUP BY {src_col}, game_path'
                ):
                    if not gpath:
                        continue
                    tval = _safe_epoch(ts)
                    psrc_low = str(psrc or '').strip().lower()
                    k = (psrc_low, str(gpath))
                    if tval > play_sessions.get(k, 0):
                        play_sessions[k] = tval

        candidates = []
        seen = set()
        disabled = _disabled_sources()

        def add(source, runner, app_id, title, last_played, favorite=0, subtitle='', hidden=0, session_keys=()):
            s_clean = str(source or '').strip()
            if s_clean in disabled:
                return
            r_clean = str(runner or '').strip()
            a_clean = str(app_id or '').strip()
            play_key = _make_play_key(s_clean, r_clean, a_clean)
            clean_title = _clean_text(title)
            if not play_key or not clean_title:
                return
            flag_key = (s_clean, r_clean, a_clean)
            eff_fav = 1 if favorite else 0
            eff_hid = 1 if hidden else 0
            if flag_key in user_flags:
                fav_ov, hid_ov = user_flags[flag_key]
                if fav_ov is not None:
                    eff_fav = 1 if fav_ov else 0
                if hid_ov is not None:
                    eff_hid = 1 if hid_ov else 0
            if eff_hid:
                return
            dedupe = (s_clean.lower(), r_clean, a_clean)
            if dedupe in seen:
                return
            seen.add(dedupe)
            ts = max(_safe_epoch(last_played), activity.get(flag_key, 0))
            s_low = s_clean.lower()
            match_sources = (s_low, '') + _STANDALONE_SESSION_ALIASES.get(s_low, ())
            for sk in (a_clean,) + tuple(session_keys):
                if not sk:
                    continue
                sk_str = str(sk)
                for ms in match_sources:
                    ts = max(ts, play_sessions.get((ms, sk_str), 0))
            candidates.append(dict(
                title=clean_title,
                source=_clean_text(s_clean, 40),
                subtitle=_clean_text(subtitle or s_clean, 40),
                playKey=play_key,
                lastPlayed=ts,
                favorite=eff_fav,
            ))

        if 'games' in tables and 'installations' in tables:
            icols = cols('installations')
            lp_col = 'i.last_played' if 'last_played' in icols else '0'
            lib_col = 'i.library_path' if 'library_path' in icols else "''"
            dir_col = 'i.install_dir' if 'install_dir' in icols else "''"
            for aid, title, fav, hid, lp, lib_path, inst_dir in cur.execute(
                f'SELECT g.app_id, g.title, g.favorite, g.hidden, {lp_col}, {lib_col}, {dir_col} '
                'FROM games g JOIN installations i USING(app_id)'
            ):
                steam_path = ''
                if lib_path and inst_dir:
                    steam_path = str(Path(str(lib_path)) / 'steamapps' / 'common' / str(inst_dir))
                add('Steam', '', aid, title, lp, fav, 'Steam', hid, (steam_path,))

        if 'heroic_games' in tables:
            hcols = cols('heroic_games')
            inst_clause = ' AND installed = 1' if 'installed' in hcols else ''
            lp_col = 'last_played' if 'last_played' in hcols else '0'
            dir_col = 'directory' if 'directory' in hcols else "''"
            for aid, runner, name, lp, directory, fav, hid in cur.execute(
                f'SELECT app_id, runner, name, {lp_col}, {dir_col}, favorite, hidden FROM heroic_games '
                f'WHERE observed_at > 0{inst_clause}'
            ):
                src = 'GOG' if runner == 'gog-direct' else 'Heroic'
                add(src, runner or '', aid, name, lp, fav, src, hid, (directory,))

        if 'retroarch_games' in tables:
            rcols = cols('retroarch_games')
            cp_col = 'content_path' if 'content_path' in rcols else "''"
            for gid, name, sys_name, lp, cp, fav, hid in cur.execute(
                f'SELECT game_id, name, system, last_played, {cp_col}, favorite, hidden FROM retroarch_games '
                'WHERE observed_at > 0'
            ):
                add('RetroArch', '', gid, name, lp, fav, sys_name or 'RetroArch', hid, (cp,))

        if 'lutris_games' in tables:
            lcols = cols('lutris_games')
            lp_col = 'last_played' if 'last_played' in lcols else '0'
            dir_col = 'directory' if 'directory' in lcols else "''"
            pfx_col = 'wine_prefix' if 'wine_prefix' in lcols else "''"
            lutris_rows = list(cur.execute(
                f'SELECT id, name, {lp_col}, {dir_col}, {pfx_col}, favorite, hidden FROM lutris_games '
                'WHERE observed_at > 0'
            ))
            pfx_counts = {}
            for _, _, _, _, pfx, _, _ in lutris_rows:
                if pfx:
                    pfx_counts[str(pfx)] = pfx_counts.get(str(pfx), 0) + 1
            for lid, name, lp, directory, pfx, fav, hid in lutris_rows:
                keys = [directory] if directory else []
                if pfx and pfx_counts.get(str(pfx), 0) == 1:
                    keys.append(pfx)
                # LutrisGameModel exposes an empty Runner role; PlayRequest matches runner == "".
                add('Lutris', '', lid, name, lp, fav, 'Lutris', hid, tuple(keys))

        if 'xodus_games' in tables:
            xcols = cols('xodus_games')
            ip_col = 'install_path' if 'install_path' in xcols else "''"
            for gid, name, ip, fav, hid in cur.execute(
                f'SELECT game_id, name, {ip_col}, favorite, hidden FROM xodus_games WHERE observed_at > 0'
            ):
                add('Xodus Nexus', '', gid, name, 0, fav, 'Xodus Nexus', hid, (ip,))

        if 'battlenet_games' in tables:
            bcols = cols('battlenet_games')
            lp_col = 'last_played' if 'last_played' in bcols else '0'
            run_col = 'runner' if 'runner' in bcols else "''"
            ip_col = 'install_path' if 'install_path' in bcols else "''"
            for gid, runner, name, lp, ip, fav, hid in cur.execute(
                f'SELECT game_id, {run_col}, name, {lp_col}, {ip_col}, favorite, hidden FROM battlenet_games '
                'WHERE observed_at > 0'
            ):
                add('Battle.net', runner or '', gid, name, lp, fav, 'Battle.net', hid, (ip,))

        if 'manual_games' in tables:
            mcols = cols('manual_games')
            active_clause = ' WHERE active = 1' if 'active' in mcols else ''
            fav_col = 'favorite' if 'favorite' in mcols else '0'
            hid_col = 'hidden' if 'hidden' in mcols else '0'
            for mid, raw_entry, fav, hid in cur.execute(
                f'SELECT id, entry, {fav_col}, {hid_col} FROM manual_games{active_clause}'
            ):
                try:
                    entry = json.loads(raw_entry or '{}')
                except ValueError:
                    continue
                if not isinstance(entry, dict):
                    continue
                add('Manual', '', mid, entry.get('title', ''), 0, fav, 'Manual', hid, (entry.get('executable', ''),))

        if 'pcsx2_games' in tables:
            pcols = cols('pcsx2_games')
            lp_col = 'last_played' if 'last_played' in pcols else '0'
            ser_col = 'serial' if 'serial' in pcols else "''"
            for path_val, serial, name, lp, fav, hid in cur.execute(
                f'SELECT path, {ser_col}, name, {lp_col}, favorite, hidden FROM pcsx2_games '
                'WHERE observed_at > 0'
            ):
                if not path_val:
                    continue
                add('PCSX2', serial or '', f'path:{path_val}', name, lp, fav, 'PS2', hid, (path_val,))

        if 'rpcs3_games' in tables:
            rcols = cols('rpcs3_games')
            inst_clause = ' AND installed = 1' if 'installed' in rcols else ''
            tid_col = 'title_id' if 'title_id' in rcols else "''"
            p_col = 'path' if 'path' in rcols else "''"
            for gid, tid, p_val, name, fav, hid in cur.execute(
                f'SELECT game_id, {tid_col}, {p_col}, name, favorite, hidden FROM rpcs3_games '
                f'WHERE observed_at > 0{inst_clause}'
            ):
                add('RPCS3', '', tid or gid, name, 0, fav, 'PS3', hid, (gid, p_val))

        flatpak_runner_emulators = (
            ('dolphin_games', 'Dolphin'),
            ('ryujinx_games', 'Ryujinx'),
            ('shadps4_games', 'shadPS4'),
            ('melonds_games', 'melonDS'),
        )
        for table, source in flatpak_runner_emulators:
            if table not in tables:
                continue
            tcols = cols(table)
            lp_col = 'last_played' if 'last_played' in tcols else '0'
            fp_col = 'flatpak_app_id' if 'flatpak_app_id' in tcols else "''"
            p_col = 'path' if 'path' in tcols else "''"
            sys_col = 'platform' if 'platform' in tcols else ("'Switch'" if source == 'Ryujinx' else "''")
            for gid, fp_id, p_val, name, sys_name, lp, fav, hid in cur.execute(
                f'SELECT game_id, {fp_col}, {p_col}, name, {sys_col}, {lp_col}, favorite, hidden FROM "{table}" '
                'WHERE observed_at > 0'
            ):
                add(source, fp_id or '', gid, name, lp, fav, sys_name or source, hid, (p_val,))

        standalone = (
            ('ppsspp_games', 'PPSSPP'),
            ('cemu_games', 'Cemu'),
            ('xenia_games', 'Xenia'),
            ('lichii_games', 'Lichii'),
            ('faugus_games', 'Faugus'),
        )
        for table, source in standalone:
            if table not in tables:
                continue
            tcols = cols(table)
            lp_col = 'last_played' if 'last_played' in tcols else '0'
            sys_col = 'system' if 'system' in tcols else "''"
            p_col = 'executable_path' if 'executable_path' in tcols else ('path' if 'path' in tcols else "''")
            pfx_col = 'wine_prefix' if 'wine_prefix' in tcols else "''"
            s_rows = list(cur.execute(
                f'SELECT game_id, {p_col}, {pfx_col}, name, {sys_col}, {lp_col}, favorite, hidden FROM "{table}" '
                'WHERE observed_at > 0'
            ))
            pfx_counts = {}
            for _, _, pfx, _, _, _, _, _ in s_rows:
                if pfx:
                    pfx_counts[str(pfx)] = pfx_counts.get(str(pfx), 0) + 1
            for gid, p_val, pfx, name, sys_name, lp, fav, hid in s_rows:
                keys = [p_val] if p_val else []
                if pfx and pfx_counts.get(str(pfx), 0) == 1:
                    keys.append(pfx)
                add(source, '', gid, name, lp, fav, sys_name or source, hid, tuple(keys))

        launcher_tables = (
            ('epic_games', 'Epic Games'),
            ('minecraft_games', 'Minecraft'),
            ('geforcenow_games', 'GeForce NOW'),
            ('xboxcloud_games', 'Xbox Cloud Gaming'),
            ('bottles_games', 'Bottles'),
            ('itch_games', 'Itch.io'),
            ('scummvm_games', 'ScummVM'),
            ('game_vibes_games', 'Game Vibes'),
            ('native_port_games', 'Ports'),
            ('kyty_games', 'Kyty'),
        )
        for table, source in launcher_tables:
            if table not in tables:
                continue
            for gid, raw_rec, fav, hid in cur.execute(
                f'SELECT game_id, record, favorite, hidden FROM "{table}" WHERE observed_at > 0'
            ):
                try:
                    rec = json.loads(raw_rec or '{}')
                except ValueError:
                    continue
                if not isinstance(rec, dict):
                    continue
                rec_lp = _safe_epoch(rec.get('lastPlayed') or rec.get('last_played'))
                add(source, '', gid, rec.get('title', ''), rec_lp, fav, source, hid,
                    (rec.get('path', ''), rec.get('directory', '')))

        played = [c for c in candidates if c['lastPlayed'] > 0]
        if played:
            played.sort(key=lambda c: (-c['lastPlayed'], c['title'].lower()))
            chosen = played[:max(1, int(limit))]
            label = 'RECENT GAMES'
        else:
            candidates.sort(key=lambda c: (-c['favorite'], c['title'].lower()))
            chosen = candidates[:max(1, int(limit))]
            label = 'QUICK LAUNCH'
        return [
            dict(title=c['title'], source=c['source'], subtitle=c['subtitle'], playKey=c['playKey'])
            for c in chosen
        ], label
    except sqlite3.Error:
        return [], 'RECENT GAMES'
    finally:
        con.close()


def bar_menu(db_path=None, limit=5):
    info = bar_status()
    games, label = bar_recent_games(db_path=db_path, limit=limit)
    info['recentGames'] = games
    info['recentLabel'] = label
    return info


def watch_status(interval):
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    signal.signal(signal.SIGINT, lambda *_: sys.exit(0))
    step = max(0.2, interval)
    try:
        while True:
            print(json.dumps(status(persist_cpu=False), separators=(',', ':')), flush=True)
            time.sleep(step)
    except (BrokenPipeError, KeyboardInterrupt, SystemExit):
        try:
            devnull = os.open(os.devnull, os.O_WRONLY)
            os.dup2(devnull, sys.stdout.fileno())
            os.close(devnull)
        except OSError:
            pass
        return 0


if __name__ == '__main__':
    command = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if command == 'screenshot':
        sys.exit(screenshot(sys.argv[2] if len(sys.argv) > 2 else ''))
    elif command == 'record':
        sys.exit(record(sys.argv[2]))
    elif command == 'record-stop':
        sys.exit(record_stop(int(sys.argv[2])))
    elif command == 'replay-save':
        sys.exit(replay_save(int(sys.argv[2])))
    elif command == 'ask-shot':
        sys.exit(ask_shot(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], sys.argv[6])
                 if len(sys.argv) > 6 else 1)
    elif command == 'ask-drop':
        sys.exit(ask_drop(sys.argv[2], sys.argv[3]) if len(sys.argv) > 3 else 1)
    elif command == 'system-status':
        print(json.dumps(system_status(sys.argv[2] if len(sys.argv) > 2 else '')))
        sys.exit(0)
    elif command == 'system-power':
        sys.exit(system_power(sys.argv[2]) if len(sys.argv) > 2 else 1)
    elif command == 'system-nightlight':
        sys.exit(system_nightlight(sys.argv[2]) if len(sys.argv) > 2 else 1)
    elif command == 'system-brightness':
        sys.exit(system_brightness(sys.argv[2], sys.argv[3]) if len(sys.argv) > 3 else 1)
    elif command == 'bar-status':
        print(json.dumps(bar_status()))
        sys.exit(0)
    elif command == 'bar-menu':
        print(json.dumps(bar_menu(), separators=(',', ':')))
        sys.exit(0)
    elif command == 'watch':
        interval = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
        sys.exit(watch_status(interval))
    else:
        print(json.dumps(status()))
