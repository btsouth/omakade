# In-game guide

Press the controller Home button or Super + Ctrl + G over a known running game.
A panel opens at the right edge of the screen, with your theme's colors, type
and spacing. Resume starts the game again. B or Escape backs out of a
confirmation first, then resumes. With no game, Home does what Start does in
Omakade: it starts or leaves fullscreen Game Mode on the current display.
Super + Ctrl + G keeps the existing Game Mode behavior.

The panel shows the game's art, session and total time, the clock and any
controller battery UPower reports. Below that: Resume, optional [Ask](ASK.md)
("What now?"), Screenshot (indexed for that game's Media gallery in Game
Details) and Record clip, Achievements (for games with cached Steam,
RetroAchievements, or Xbox achievements, reporting exact total and unlocked
counts even above 300 entries), read-only Notes (shown only when you have saved
a personal note for that game, and never sent to Ask or Discord), System quick
controls (Power profile, Night light, and per-output Brightness), sound volume
and output, the performance readings that are available, and Quit, which asks
before it acts.
Clip N s appears while [highlights](HIGHLIGHTS.md) are recording the game, and
Save last N seconds while an outside replay buffer runs. Unknown readings stay
absent.

## Omarchy bar status widget

The `omakade.guide` plugin also ships an opt-in bar widget (`BarWidget.qml`).
Turn it on in **Settings > Controls > Omarchy bar widget** to add Omakade to
`~/.config/omarchy/shell.json`. When idle, it shows a compact gamepad icon without
spawning background processes. While a game is running or a clip is recording, it
expands to show the active game or recording status. Clicking it opens a native
Omarchy popup menu with **Now Playing** controls (Open Guide, Save Clip), quick
launch for your recent installed games, **Game Mode**, and **Open Omakade**.
Turning the toggle off removes the entry cleanly.

In Game Mode the panel adds **Desktop**, which parks the session as Home did
before the guide: the game is hidden and muted and keeps running. Home on the
desktop brings you back to the game, paused, with the guide open. Holding Home
for half a second goes to the desktop and back without the guide; after that
kind of park, Home returns to the library as before. A game you start from the
desktop while Game Mode is parked gets the guide.

When Omakade starts RetroArch, Home opens only the guide: RetroArch's controller
profiles bind Home to its menu, so that run uses a copy of the profiles without
it. RetroArch's menu moves to L3 + R3 (both sticks clicked), unless you set a
menu combo yourself, and the guide shows the combo. A menu key or button you
chose yourself is kept. Your `retroarch.cfg` is put back as it was after
RetroArch exits.

To keep Home exactly as it was before the guide, set **Home button in games**
to **Game Mode** in Omakade's settings.

## Setup

The package includes `omakade.guide`. Omakade enables it on Omarchy when no game
is running. If login starts with a game already running, setup waits until the
next no-game snapshot. `omarchy plugin disable omakade.guide` turns it off and restores the
existing Game Mode controls. Enable it again with `omarchy plugin enable
omakade.guide`. Other desktops keep Game Mode.

The resident backend runs in `omakade-sessiond`; Home does not load the library
GUI.

## Pause and input

Pausing freezes the game, which would drop an online game's connection. So the
guide looks at what the game is, and at the game's own connections each time it opens:

- **Single-player games pause,** unless they are connected to someone right now. The
  game is in an emulator, or IGDB or its store lists it as single-player and nothing
  else. Steam, Epic, GOG and Xbox games are looked up in their own store, with no
  account needed. Emulator netplay keeps running. Web requests, and anything that
  stays inside your computer, do not count as being connected.
- **Multiplayer games keep running.** Any sign of multiplayer wins, local co-op
  included, because stores leave online play off games that gained it later.
- **Games nothing is known about pause only with no outside connection at all,** not
  even a web request. Most Lutris, Bottles, itch.io, native and manually added games
  are here unless IGDB is connected in Settings > Connections. A Steam game keeps
  running until its store has answered once, because Steam itself can carry a match.

A game that keeps running shows **Not paused** on the card.

To choose for one game, open **System** in the guide and change **Pause while open**.
Omakade remembers it. A game you turned it on for still keeps running while it is
connected online; the row then says **Off · may be online**, and turning it on there
pauses the game this once. A game that reaches its server only through web requests
cannot be told apart from one that is just checking for news, and neither can a
multiplayer mod that plays through Steam. Turn pausing off for a game like that if its
store calls it single-player. With a VPN such as Tailscale, a voice call or a video
stream running, a game you turned pausing on for may keep running, because the guide
cannot tell whose traffic it sees. A motion-control server for an emulator can do the
same.

Desktop resumes the game before Game Mode hides it, so it runs,
muted, while you are on the desktop, as a Game Mode park always has.

The guide pins verified process identities with pidfds. Its guard stops only the
processes it owns and resumes them on Resume, normal exit, or backend death.
After the panel closes, each pad stays grabbed until its buttons and sticks are
back at rest, so the press that closed it never reaches the game. A pad that
cannot be grabbed produces a notification; available readers keep working.

One controller gesture moves one row. Hats, sticks and buttons share a report;
physical and virtual mirrors are grouped. B, Home and Start require release
before firing again. Keyboard arrows, Enter, Escape and Y use the same actions.
Quit asks first, then sends SIGTERM to the pinned tree. A surviving game offers
Force quit after five seconds.

## Capture, sound and scale

Screenshot and Record clip hide both the card and scrim and wait for a submitted
guide-free frame and at least 80 ms. Screenshot then captures the game's output;
Record clip closes the guide and records the game with its own recorder. A screen
recording you start from Omarchy is separate: the guide does not show it as its
clip or stop it.
Screenshot success is reported only after a file exists. Volume and sound output
use Omarchy's output selection and PipeWire.

Game Mode's fullscreen layout sends top-level `scale: 1.7`, matching Omakade's fullscreen
reading scale. The running library window supplies its current mode; without a library
window the resident service reads `couch_mode_enabled` from `config.toml` at
startup. Desktop mode sends 1. The card scales its Omarchy sizes and gaps and
shrinks to fit the output. There is no separate guide scale setting.

Frame readings come only from an existing source associated with the game:
MangoHud's explicitly configured `output_folder` CSV for that executable, created
during the process's lifetime, or a gamescope ancestor's `--stats-path` regular
file. Only bounded file samples are read. Files older than five seconds, invalid
values, FIFOs and unavailable sources are omitted. MangoHud provides FPS and
frame time in milliseconds; gamescope's stats file provides FPS alone. The guide
does not start logging or infer frame time from FPS. CPU/GPU readings are read
by the plugin from available drivers.

Formats: [MangoHud logging](https://github.com/flightlessmango/MangoHud/blob/master/src/logging.cpp)
and [gamescope stats](https://github.com/ValveSoftware/gamescope/blob/master/src/steamcompmgr.cpp).
