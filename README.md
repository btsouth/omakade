# Omakade

[![CI](https://github.com/btsouth/omakade/actions/workflows/ci.yml/badge.svg)](https://github.com/btsouth/omakade/actions/workflows/ci.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-8cd3cb.svg)](COPYRIGHT)

**Your games, beautifully together.**

Every game on your Linux machine in one library that follows your Omarchy theme.
Steam, Epic Games, Heroic, Lutris, Faugus, Battle.net, GOG, Game Pass (through Xodus Nexus),
Minecraft and Prism Launcher, GeForce NOW, Xbox Cloud Gaming, Bottles, Itch.io, ScummVM,
Game Vibes, and 15 console emulators, played with a keyboard, mouse or controller.

[![Omakade library](docs/assets/library-preview.webp)](https://btsouth.github.io/omakade/assets/omakade-demo.mp4)

[Watch the demo](https://btsouth.github.io/omakade/assets/omakade-demo.mp4) ·
[Homepage](https://btsouth.github.io/omakade/) · [Guide](docs/GUIDE.md) ·
[Troubleshooting](docs/TROUBLESHOOTING.md) · [Support](SUPPORT.md)

## Features

- **One library** for installed games, plus your owned Steam and Heroic libraries, with
  background install disk usage, Sort by Size, and Open Install Folder
- **All your PC and cloud launchers:** Steam, Epic Games, Heroic (Epic, GOG, Amazon),
  Lutris, Faugus, Battle.net, GOG, Xodus Nexus (Game Pass), Minecraft and Prism Launcher,
  NVIDIA GeForce NOW, Xbox Cloud Gaming, Bottles, Itch.io, and ScummVM
- **Consoles:** RetroArch, PCSX2, RPCS3, PPSSPP, Ryujinx, Lichii, Cemu, melonDS, shadPS4,
  Dolphin, Xenia, Kyty, mGBA, DuckStation, Azahar/Citra, and xemu, with ROMs in
  `~/Games/roms` and [native PC ports](docs/NATIVE-PORTS.md) found for you
- **[Game Vibes](docs/GUIDE.md#game-vibes):** Omarchy's own browser games and the ones you
  make in `~/Games/vibes`
- **[Launch tools](docs/GUIDE.md#gamemode-mangohud-and-gamescope):** GameMode, the MangoHud
  overlay, and Pro Gamescope (render resolution, FSR/NIS/Integer scaling, sharpness,
  framerate limit, VRR, and HDR), plus per-game custom launch arguments, environment
  overrides, and Proton runner selection
- **[Game Mode](docs/GAME-MODE.md):** a controller-first fullscreen mode for the couch or
  handheld on any display and sound output, with Omarchy Power Profile holds (AC by
  default), Night Light pause, Hyprland compositor effects suppression, and crash-safe
  desktop restore when you leave
- **[In-game guide](docs/GAME-GUIDE.md):** live FPS/CPU/GPU telemetry, pause/resume,
  Achievements (with exact counts above 300), read-only Personal Notes, Omarchy System
  quick controls (Power profile, Night light, Brightness), optional opt-in
  **[Ask](docs/ASK.md)** ("What now?" spoiler-free AI helper with fail-closed sandboxing),
  an opt-in Omarchy bar status widget, and **[Highlights](docs/HIGHLIGHTS.md)** that save
  the last 30 seconds or clip Steam achievements as they unlock
- **Media gallery & Stats:** unified Clips and Screenshots gallery on every game page,
  universal playtime tracking across launchers, session history, and Year in Review
- **Organize:** favorites, collections, tags, personal notes, saved filters, and custom
  artwork
- **Details:** Steam and Xbox achievements, plus optional RetroAchievements, IGDB,
  SteamGridDB and ProtonDB
- **Safe saves & sync:** emulator save backups, crash-safe 3-way SHA-256 cross-machine
  save sync (for Syncthing, NAS, or shared folders) with surviving post-exit sync in
  `omakade-sessiond`, optional Ludusavi PC save actions, Backup v3 export/restore, and
  Sunshine/Moonlight export

![In-game guide over a running game with Ask AI, Highlights, Achievements, Notes, System controls, and live performance stats](docs/assets/game-guide.webp)

![Game details, playtime, and achievements](docs/assets/game-details.webp)

Works offline with no account. Games launch through their own launcher or emulator,
which keeps your downloads, updates and cloud saves. Omakade is a community project,
not an official Omarchy app.

## Install

On Omarchy, install it from the Omarchy Package Repository (OPR) and it updates
with your system:

```bash
sudo pacman -S omarchy/omakade
```

OPR can be a release or two behind. To get new releases as soon as they ship, add
my [signed package repository](https://github.com/btsouth/pkgs) (x86_64 and ARM64,
Omarchy or Arch) and install from it:

```bash
curl -fsSL https://pkgs.btso.dev/install.sh | bash
sudo pacman -S btsouth/omakade
```

On Omarchy, normal system updates prefer OPR's copy. To take a newer release early, run
`omarchy update` and then `sudo pacman -S btsouth/omakade`.

Or install a release package directly:

```bash
curl -fLO https://github.com/btsouth/omakade/releases/download/v1.20.1/omakade-1.20.1-1-x86_64.pkg.tar.zst
sudo pacman -U ./omakade-1.20.1-1-x86_64.pkg.tar.zst
```

For ARM64, replace `x86_64` with `aarch64`. To check a package was built by this
repository's release workflow, run
`gh attestation verify <package> -R btsouth/omakade` with the
[GitHub CLI](https://cli.github.com/). Every package is also on the
[releases page](https://github.com/btsouth/omakade/releases/latest) with its
`SHA256SUMS`. Upgrading keeps your library and settings.

Omakade is also in [OmaStore](https://github.com/KitsuneForgering/OmaStore), which
installs it into your home directory along with its services.

## Getting started

Open Omakade from the app launcher or run `omakade`. Installed games show up on their
own. `omakade --demo` opens a sample library.

| Key or button | Action |
| --- | --- |
| `Ctrl+F` | Search |
| F11 or controller Start | Game Mode on this display |
| `Super+Ctrl+G` | Game Mode on your gaming display, or the in-game guide over a game |
| Controller Home | The in-game guide over a game |
| `Ctrl+D` | Settings |

Set up `Super+Ctrl+G`, the Home button and your gaming display in **Settings → Controls**.

## Docs

[Guide](docs/GUIDE.md) · [Game Mode](docs/GAME-MODE.md) ·
[In-game guide](docs/GAME-GUIDE.md) · [Ask](docs/ASK.md) · [Highlights](docs/HIGHLIGHTS.md) ·
[Save protection](docs/SAVE-SETS.md) · [Native ports](docs/NATIVE-PORTS.md) ·
[Compatibility](docs/COMPATIBILITY.md) · [Troubleshooting](docs/TROUBLESHOOTING.md) ·
[Changelog](CHANGELOG.md)

Your library lives in `~/.local/share/omakade/` and settings in
`~/.config/omakade/config.toml`. Passwords and API keys stay in Secret Service.
See [Privacy](PRIVACY.md) and [Security](SECURITY.md).

## Build

[Contributing](CONTRIBUTING.md) has the build and test commands, and
[Architecture](docs/ARCHITECTURE.md) maps the source tree.

## Also by me

[Omaroll](https://github.com/btsouth/omaroll), a photo and video viewer and library
for Omarchy that follows your theme.
