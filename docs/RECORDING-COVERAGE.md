# Recording coverage

Profiles recognize emulator processes and game paths in command-line arguments, and
on Hyprland also match an emulator's window title against titles Omakade already
knows. Steam games are recognized by the reaper process Steam starts each one under,
Xodus Nexus games by their Wine prefix, and Epic Games launcher games by their prefix and
the app name on their command line. A listed profile is not evidence that every
launcher, wrapper, or internal game change works. Recording does not inject code, control emulators, or detect pauses.

| Area | Automated evidence | Remaining acceptance |
| --- | --- | --- |
| Ryujinx and Eden | Direct ROM arguments, paths with spaces, missing-path rejection | Exact candidate launch, return, and short-session accounting |
| melonDS | Direct NDS/SRL/DSI/IDS argument, scanner identity, cache-to-unified-library filtering, a native melonDS 1.1 launch of the MIT-licensed DS-Craft beta 1.7.1 homebrew ROM that closed as one 129-second session over a 130-second wall span, and a Flatpak run that closed one 14-second session | A game change made inside melonDS's own file picker |
| RPCS3 | Direct ISO/ELF argument, installed and external PARAM.SFO discovery, category rejection, AUR `AppRun.wrapped` process matching, cache-to-unified-library filtering, argv tests, and a native RPCS3 0.0.42 run of the GPL-2.0 iPSX3 homebrew under supplied firmware 4.93 that closed as one 79-second attributed session | The Flatpak route, whose isolated profile lacks firmware and previously hit a distribution font lookup failure |
| PPSSPP | PARAM.SFO parsing from PBP/ISO, `DISC_ID` identity, homebrew ELF fallback, Recent/PinnedPaths discovery, one-positional argv, cache-to-unified-library filtering, a native PPSSPP 1.20.4 launch of the MIT-licensed 2048PSP homebrew that closed as one 59-second session over a 60-second wall span, and a real `God of War: Ghost of Sparta` run that closed as one 79-second attributed session | Flatpak host-path launch and compressed CSO/CHD PARAM.SFO parsing |
| Other shipped profiles | Shared matcher and profile parsing | Real launch arguments for RetroArch, Dolphin, Cemu, shadPS4 and other listed binaries |
| Steam | The reaper's `SteamLaunch AppId=` options, setup runs (`Install=1`) and arguments after `--` refused, the app id resolved to the install folder the Steam source reports so Stats and play history link the session to its game, non-Steam shortcuts and games with no install folder left unrecorded, an emulator under the reaper recorded once by its own profile including before it appears and after it exits, a failed install read told apart from no games, the Steam source switch, the session named by its Steam title, pause on unfocus following the reaper's process tree, and restart recovery with a real process shaped like the reaper | A real Steam launch of a native game and of a Proton game on a supported host, including pause on unfocus |
| Window-title attribution | Cache reading, exact and whole-name matching, ambiguity and short-name refusal, decorated titles, malformed compositor answers, and a live Hyprland run that recorded and closed a session for a process naming no game path | The same run against a real emulator and a real ROM on each supported compositor |
| Dolphin attribution record | Reading a heartbeat the running emulator rewrites, refusing a record that has not advanced, following a game change inside one process, refusing an unknown disc id and an ambiguous pair, and a stopped heartbeat keeping the game already confirmed | A real Dolphin session that loads a second game from Dolphin's own file picker, on a native and on a Flatpak install |
| PCSX2 log attribution | Bounded append tracking of `emulog.txt`, per-boot Serial parsing, disc changes, truncation, unknown-serial withdrawal and stale-log retention, plus a real `Black (USA)` run under PCSX2 2.9.34 that closed as one 75-second attributed session | A real PCSX2 session that changes discs inside its own UI, with file logging enabled |
| Observed intervals | Database rows and session provenance, pause/resume spans, summation against billed seconds, durable journal fields, and deletion cleanup; Stats places hours, weekdays, days and period totals by the playing intervals, with paused spans credited nowhere, across midnight and the new year, and falls back to the even spread when the intervals no longer add up to the session's total | Suspend-gap validation on real hardware: a suspend inside one playing interval is still spread evenly and labelled as an estimate |
| Pause on unfocus | Focus parsing, the never-treat-unknown-as-unfocused rule, billing and pausing across polls with a controlled clock, and a live Hyprland run where an unfocused game billed 0s against a control's 40s | The same run with a game that loses and regains focus mid-session |
| Session accounting | Monotonic duration, game changes in supplied snapshots, restart recovery, baseline overlap, write failure | Compare displayed time with a real short session |
| Durable recovery | Bounded journal framing, owner-bound unresolved identity, first-read outage recovery, replace isolation, replay after restart and commit without acknowledgment, dead/changed/same-process reconciliation, retryable final close, deletion before replay, replacement sync-failure probes, capacity, corruption and unavailable storage | A real crash during a refused write on a supported host |
| Recorder ownership | Private daemon start, duplicate rejection, termination and restart | Installed service behavior on supported hosts |
| Imported totals | Source parser and baseline fixtures | Updated emulator formats and unusual library layouts |
| Epic Games launcher | The game's own prefix under the launcher's data folder plus its `-epicapp=` value, the runner script, `steam.exe`, Wine helpers, another launcher's prefix and unknown apps refused, the oldest program standing for the game, the session recorded against the install folder and named by the library's title, and a login code in the game's arguments kept out of logs, the database, the journal and the stop plan | A long session and a game that restarts itself through its own launcher |
| Heroic, GOG, Lutris, Faugus, Battle.net, Manual, Ports, Kyty | Unique per-game Wine prefix and deepest unique install-folder matching, shared-prefix (`~/.wine`, Battle.net) and unsafe-root (`$HOME`, `/`) refusal, launcher and Wine helper exclusion, one-process-one-session precedence behind Steam/Epic/emulators, Heroic/Epic auth-flag redaction, and `appId` Stats linking for Manual/Ports/Kyty | Real launches on each external launcher and proton runner |
| Discord Rich Presence | Frame encoding, handshake and command payloads, socket search including sandboxed clients, and a real round trip over a live socket covering the handshake, a command, connection reuse and clearing | A real Discord or Vesktop client showing the presence for a real game |

New configurations default to local playtime recording on. Existing explicit
choices persist; legacy configurations without the key also keep recording on.
Turning recording off stops all writes to `play_sessions` and the session journal
while keeping stored history locally and keeping live game detection active for
the in-game guide, Now Playing, and Highlights. Daemon status is checked against
the owner of this library's recorder lock and the live process executable. It
reports a running process, not a guarantee that a particular game is recognized.

A write the database refuses is recorded in a bounded journal beside the database and
replayed after a recorder restart under the session's stable identity, so an exit during a
storage failure delays a session rather than losing it. Replay is idempotent. A journal at
capacity refuses new records and reports it; a corrupt journal is set aside once and
replaced. Unknown ownership is preserved and reported until it can be resolved or is provably
invalid; Replace restore invalidates prior work. Replacement synchronizes temporary content,
rename and parent-directory persistence and reports any failed step. A full or read-only
filesystem can still defeat the database and the journal together, so zero loss is not
promised when no durable destination accepts a write.

Stats places play in time from the intervals the recorder keeps for each session: the
hour, weekday and day charts credit only the spans the game was playing, so time paused
on unfocus lands nowhere. Sessions recorded before intervals were kept have only a start,
an end and a total, so their play is spread evenly over that span. When that span is
longer than the play, or a playing interval holds more wall time than play (a suspend),
the split is an estimate, and Stats says how many sessions it covers. A session that
crosses the new year is divided between the two years the same way.

A Steam session runs from about ten seconds after Steam's reaper starts to the moment it
exits, so time on a game's own launcher or menu counts. The wait lets an emulator Steam
starts, which arrives only after the launch wrapper and the runtime container, show in the
reaper's tree before anything is recorded. The session is recorded against
the game's install folder, `steamapps/common/<folder>` in its Steam library, which is how
the Steam source names the game too, and Now Playing, the guide and Discord name it by its
Steam title. A launch is recorded only when Omakade's Steam source is on and lists the
game as installed: a non-Steam shortcut, or a game Omakade has not scanned yet, is not
recorded. A failed read of the install list keeps the last good one, so a busy database
does not split a session. When the reaper runs an emulator from the profiles, such as
RetroArch from Steam, the emulator's own recording owns that play and Steam does not
record it again, including while the reaper cleans up after the emulator exits.
Steam's own total stays the game's library total: recorded Steam sessions add dated
play to Stats and play history, and never raise or lower Steam's figure. Pause on
unfocus checks every window of the reaper's process tree, since the reaper itself
owns none. Heroic, GOG, Lutris, Faugus, Battle.net, Kyty, native ports, and manual
games are recognized by unique per-game Wine prefix or deepest unique install directory
(refusing shared prefixes like `~/.wine` or shared Battle.net roots) with one-process-one-session
precedence behind Steam, Epic, and emulator profiles. Game Vibes games show in the
in-game guide while Omakade follows their window, and get no play time and no Now Playing row.

An Epic Games launcher game is recognized by its Wine prefix,
`~/.local/share/com.epicgames.eglv2/compat/compatdata/<app>/pfx`, together with the
`-epicapp=<app>` argument the launcher passes, and recorded against the install folder
Omakade's Epic Games source lists. The game runs outside the process Omakade starts, so
with recording off it gets no Now Playing entry or guide session. Its command line also
carries a login code; the recorder reads only the app name and keeps nothing else.

Paused emulator time counts while its process remains matched. Imported and
recorded totals are reconciled per game: recorded time never lowers a total, and
play recorded since the emulator's counter was last seen is added, because that
counter cannot already include it. A session the emulator later writes into its
own counter is not counted twice. Deleting a game's history takes the removed time off
the watermark, so a cleared game still shows later play rather than staying stuck at its
imported figure. A counter is not observed while a session for that
game is still open, since the emulator writes its counter on exit and the recorder
closes the session a few seconds later: observing in that window would credit the
session's not-yet-flushed time twice. Discord Rich Presence is off by default, publishes
the game name, source, start time and running-game count through the local Discord client.
It needs an application id in the config key
`discord_client_id` or the `OMAKADE_DISCORD_CLIENT_ID` environment variable, which
wins. A Discord that is not running is not an error and never disturbs recording.
Loading games internally without a
recognizable command-line path is covered on Hyprland when the emulator's window
title names the game and Omakade already knows that title, and stays uncovered
otherwise. Dolphin additionally records the game it is running while it runs: its
playtime file is rewritten every thirty seconds, keyed by disc id, through a
temporary file and a rename. That is the only record among the supported emulators
regenerated by the running game itself, so a Dolphin game loaded from Dolphin's own
file picker is attributed from it when the command line names nothing. The record is
read for a live Dolphin process only: a total that has not advanced since the process
was first seen attributes nothing, a disc id the library does not know is refused
rather than guessed at, two games advancing between two polls is refused for that
poll and resolved by the next one, and a record that stopped advancing keeps the game
it last confirmed instead of ending the session. Paused emulator time counts while its
process remains matched, so a game left on Dolphin's own menu keeps billing, which is
existing behavior rather than a property of the record. No other supported emulator
writes a comparable record, so PPSSPP, melonDS, RetroArch, Cemu, shadPS4, Ryujinx,
Eden, Lichii and Xenia keep the command-line and window-title paths. Three limits of the
record path are known and unexercised: a game is attributed from the emulator's first
write, so a picker session shorter than that write and with no resolving title is not
recorded at all; only one record is watched, so two Dolphin trees running at the same
time share one source of evidence; and after a recorder restart a picker-attributed
row is closed at its last heartbeat and a second row opens when the record advances
again, because the recorded process identity of such a row is the one a title match
carries. ARM64 hardware acceptance remains separate from cross-architecture
build and package checks.
