# Omakade privacy

Omakade is local-first. It has no analytics, advertising, telemetry, account
system, or required online service.

## Local data

Omakade reads Steam library manifests, artwork caches, playtime, recent-play
state, and achievement caches. It also reads installed-game manifests and
cached artwork from Lutris and Heroic, Heroic's sideloaded game list and play
timestamps, configured playlists, thumbnails, and runtime logs from RetroArch,
Battle.net Agent product databases plus last-played stamps inside Wine,
Proton, and Bottles prefixes, and the game list in Xodus Nexus's
`launcher-state.json` (titles, install folders and saved covers; never its sign-in
tokens), and from Epic's Linux launcher its `installations.jsonl` and the titles in its
catalog and library caches and the box art already in its image cache (never its
sign-in data). While `omakade-sessiond` runs, live game detection
reads only the `-epicapp=` value from a running Epic game's command line; the login code
the launcher passes beside it is never stored or logged. It also reads configured emulator paths and game metadata from PCSX2,
Ryujinx, Lichii, Cemu, shadPS4, and Dolphin. From Lichii that is the game folders and
recent files in `qt-config.ini`, its play time counters and its launch history. Switch
title/icon extraction reads installed Ryujinx, Lichii, yuzu or `~/.switch` keys locally;
those keys and game files are not uploaded. It never writes
into source launcher directories during discovery or backup creation. A
user-confirmed emulator save restore can replace, create, or remove files only
within the save locations shown by Omakade.

Omakade retains:

- Library, source records, favorites, hidden state, and achievements in
  `$XDG_DATA_HOME/omakade/library.sqlite3`
- User-created links, preferred installations, machine-local launch setups, and
  separate identity/artwork repair recovery points in the same database
- Library repair queue position and filters beside the settings file in `config.toml.review.ini`
- Artwork retained for repair undo under `$XDG_DATA_HOME/omakade/artwork/review-undo/`
- Optional RomM server URL and local mount path in settings, and its cached catalog
  in `$XDG_DATA_HOME/omakade/romm-catalog.sqlite3`
- Manual game titles, executable paths, arguments, working directories, and
  saved filter queries in the same database
- Completion states, tags, collections, collection memberships, game-identification
  choices, provider IDs, ratings, and popularity scores in the same database
- Owned Steam App IDs, titles, and account playtime after an explicit library
  sync in the same database
- Play sessions recorded by `omakade-sessiond` in the same database: game
  paths, start and end times, and accumulated seconds. Live game detection in
  `omakade-sessiond` reads the local process table, including the Steam app id on
  the command line Steam starts a game with, and, on Hyprland, game window titles
  and focus, publishing active games in memory and to an owner-only runtime file
  (`$XDG_RUNTIME_DIR/omakade/live-sessions.json`) so the in-game guide, Now
  Playing, and Highlights continue to work even when playtime history recording
  is turned off. History stays local unless you choose to export it. Optional
  Discord presence is described below.
- Steam ID, RetroAchievements username, the signed-in Epic account's ID and display
  name, public IGDB client ID, cache limit, and
  reduced-motion preference, console-view overrides, and cover sizes in
  `$XDG_CONFIG_HOME/omakade/config.toml`
- What emulators, manual games, native ports and GOG games that Omakade starts print
  while they run, one log per game in `$XDG_STATE_HOME/omakade/launch-logs/`, readable
  only by you. Above 2 MiB a log is cut to its newest part while Omakade follows the
  game, at the game's next launch and when Omakade starts. A game that keeps running after
  Omakade is closed, or something a game leaves running after it exits, can keep writing
  to the log until then. No log is kept for a launch Auto-close closes Omakade after, or
  for a game `omakade --play` starts while Omakade is closed.
- Downloaded covers and achievement icons in `$XDG_CACHE_HOME/omakade/`
- SteamGridDB portraits in `$XDG_DATA_HOME/omakade/portrait-covers/`
- Copies of covers, heroes, and logos selected by the user in
  `$XDG_DATA_HOME/omakade/artwork/`
- Configured GOG folders and desktop/Couch Mode preferences in the settings file
- Private restore jobs and recovery copies in
  `$XDG_DATA_HOME/omakade/restore-recovery/`
- Versioned emulator save copies, manifests, and interrupted-restore journals in
  `$XDG_DATA_HOME/omakade/save-backups/`

The `omakade` data, config, state and cache folders are owner-only (0700), and the
databases and `config.toml` are owner-only files (0600), so other accounts on the
computer cannot read them.

The Steam ID is an account identifier, not a credential. A Steam Web API key
is stored only through the desktop Secret Service under
`io.github.tsouth89.Omakade.Steam`. Older preview keys stored as
`io.github.omakade.Steam` remain readable. The key is never written to Omakade's config, database,
logs, or process arguments.

A RetroAchievements Web API key is stored only through the desktop Secret
Service under `io.github.tsouth89.Omakade.RetroAchievements`. It is never
written to Omakade's config, database, logs, or process arguments.

An Epic sign-in is stored only through Secret Service under
`io.github.tsouth89.Omakade.Epic`: the refresh token, when it expires, and the account
ID. The access token is kept in memory only. Neither is written to Omakade's config,
database, logs, or process arguments. See [Epic achievements](#epic-achievements).

Optional IGDB game insights require a Twitch developer client ID and client
secret supplied by the user. The public client ID is stored in Omakade's config.
The client secret is stored through Secret Service as
`io.github.tsouth89.Omakade.IGDB` and is never written to config, the database,
logs, or process arguments. Omakade sends these credentials to Twitch only to
obtain an app access token, then sends the token and client ID to IGDB.

A SteamGridDB API key is stored through Secret Service under
`io.github.tsouth89.Omakade.SteamGridDB`. It is never written to config,
the database, logs, or process arguments.

Local playtime recording defaults on for new configurations and writes only to
your owner-only local database (`0600`). Existing saved choices are preserved.
Disabling recording writes zero new rows or journal entries while keeping stored
history locally and keeping live in-game guide and Now Playing detection active.

## Statistics and Discord presence

Stats uses the existing local library and recorded history. Year in Review saves a PNG
under the pictures folder's `Omakade` directory. It does not upload the image. A card can
contain game titles, playtime and achievement information; sharing it is your choice.

Discord Rich Presence is disabled by default. When enabled and configured with an
application ID, the recorder sends the game title, emulator/source, session start time,
and the number of running games to the local Discord-compatible client over IPC. The
protocol also includes the recorder process ID. Discord can publish that activity through
its service according to your Discord settings. Game paths, ROMs, saves and API credentials
are not part of the presence payload. Disabling presence clears the activity when the
client is reachable.

Stop Games reads process identities and the Wine-prefix and Flatpak identifiers needed
to explain a stop scope. Other environment values are not retained or logged. Stop
results can include local paths and process IDs. These checks do not upload process data.

## Highlights

Highlights are off by default. When they are on, `omakade-sessiond` runs
gpu-screen-recorder while a game runs. It keeps the last couple of minutes of that game's
display and the computer's sound in memory, and writes nothing until a clip is saved. A clip
records whatever was on that display, including anything shown over the game or anything you
switched to on it while the game kept running. Achievement clips are only saved while the game
is in view.

Saved clips are video files in your Videos folder under `Omakade/`. The library database
keeps which game each clip belongs to, when it was saved, its length, and the achievement
it was saved for, in the `highlight_clips` table. Screenshots taken through the in-game
guide stay in Omasnap's configured screenshot folder with Omasnap's naming, and are
indexed by game in the local `game_screenshots` table so Game Details can list clips and
screenshots together. Stills for the game page are cached in
`$XDG_CACHE_HOME/omakade/clip-thumbnails/`. With Steam achievement clips on, Omakade reads
the running game's Steam stats files in Steam's `appcache/stats` folder. Moving media to
the trash is restricted to verified regular files inside Omakade's and Omasnap's approved
media folders. Clips, screenshots, and their records are not uploaded and are not part of
Omakade backups.

## Personal game notes

Personal notes are stored locally in the owner-only library database (`game_notes` table)
and included in Omakade v3 backups. When a game has a note, the in-game guide can show a
read-only **Notes** view. Personal notes are never sent to Ask AI agents, Discord Rich
Presence, or any external service.

## Cross-machine save sync

Cross-machine save sync is off by default. When enabled and pointed at a local or mounted
sync folder (such as Syncthing, NAS, or a local cloud-sync directory), Omakade writes
immutable SHA-256 verified snapshots and manifests only to that folder, with machine-local
sync state in `$XDG_STATE_HOME/omakade/save-sync-state.json` (0600). Omakade has no sync
servers and makes no network requests for save sync. Optional Ludusavi actions invoke the
local `ludusavi` binary on PATH only when explicitly triggered by the user.

## Ask

Ask is off by default. When turned on in Settings, **What now?** in the in-game guide sends
your default Omarchy AI agent (Claude Code or Codex) the game's title, platform when known,
recent unlocked achievements (never locked achievements), playtime, and one resized JPEG
screenshot (up to 1600 px) cropped to the verified active game window's rectangle. Personal
game notes and raw window titles are never sent to Ask. Inside the **Ask** view, you can
also type text-only follow-up questions (which send the last 6 conversation turns as untrusted
context without capturing a new screenshot unless you explicitly choose **New shot**), use
**Look it up** on Claude Code, or explicitly click **Save to Notes** to append an answer to
that game's local personal note in `game_notes`. Before and immediately after screenshot
capture, Omakade verifies the game window's address, owning PID, mapped/visible state, display
membership, full containment within that display's logical bounds, and absence of covering
mapped windows on any visible workspace (excluding the guide overlay, neighboring windows,
and other displays; brief Wayland compositor layer surfaces such as desktop notifications
can still appear if visible over that rectangle at capture time). Ask refuses to capture and
deletes the image if the game window closes, hides, moves, resizes, straddles another display,
or is covered by another window. Omakade invokes the CLI agent you installed under your own
account, so the question and screenshot are transmitted to that agent's provider under your
account and terms. Omakade does not contact AI services directly and does not store AI
credentials.

The agent runs in an isolated empty directory with a strict environment allowlist (stripping
SSH, DBus, GPG, Wayland, Hyprland sockets, and arbitrary agent config overrides), passes
prompts over stdin rather than command-line arguments, and checks for a supported CLI version
before invoking it. Local file, shell, and MCP tools are disabled, and Omakade checks the
agent's stream against a strict allowlist and fails closed if any unexpected tool or MCP
server is reported. With Claude Code only, **Look it up** allows web search and page fetching
for a follow-up answer. Screenshots are stored exclusively in owner-only, non-symlink
`$XDG_RUNTIME_DIR/omakade/ask/shots` (never `/tmp`) and deleted automatically when the answer
finishes (for Codex immediately; for Claude immediately after **Look it up** or after a
5-minute TTL), as well as on failure, timeout, policy violation, game switch, game exit, or
startup. Completed Ask Q&A exchanges are stored locally in a rolling per-game log (newest 20
entries per game in the `ask_history` table of the owner-only library database) so you
can see recent exchanges when returning to a game. Clicking **Clear** deletes that game's
saved rows, turning **Ask** off in Settings deletes all saved Ask history, and Replace
backup restores clear `ask_history`. Ask history is excluded from portable backups unless
you explicitly click **Save to Notes**.

## Omarchy bar widget

The opt-in Omarchy shell bar widget is off by default. While idle, it displays a compact
gamepad icon without spawning background processes. When a game or clip recording
is active, it reads local runtime state files (`live-sessions.json` and the recorder state
file) to show the active game or recording pill. Clicking the widget opens a menu that reads
local library metadata (`library.sqlite3`, read-only) on demand to list recent installed
games for quick launch.

## Optional RomM library

RomM is disabled by default. Connecting stores a Client API Token in Secret Service
under `io.github.tsouth89.Omakade.RomM`, scoped by server. The token is not written
to config, the database, logs, or process arguments. Enabled refreshes send
authenticated read-only catalog requests to the configured server. Game files are
read from the configured local mount; Omakade does not download games or upload saves.
The RomM token is not sent to artwork providers.

The token travels as an `Authorization` header, so over plain `http` anyone on the
network path can read it. RomM settings show which transport the server address uses.
Plain HTTP is accepted without asking only for loopback, private network (RFC 1918,
IPv6 unique local, link-local and 100.64.0.0/10) and local names such as `localhost`,
single-label names and `.local`, `.lan`, `.home.arpa` or `.internal`. For any other
`http` server Omakade asks before sending the token. That confirmation covers that one
address, is kept in `config.toml` as `romm_http_approved`, and is cleared when the
address changes.

Failed refreshes retain the last successful local catalog. Disconnect disables
requests while retaining the catalog and token. Forget Token also removes the
server credential. Machine-local launch setups and credentials are excluded from
personal-library exports.

## Emulator save protection

When save protection is enabled, Omakade reads mapped emulator save files immediately
before launch and stores local versions under
`$XDG_DATA_HOME/omakade/save-backups/`. These copies are not uploaded or included in
personal-library exports. Disabling save protection stops new copies but retains
existing versions for restore.

Restore runs only after user confirmation. It first protects the current save set,
then may replace, create, or remove files within the displayed save locations so the
selected version is reproduced exactly. A persistent journal and recovery copies
protect interrupted restores. Shared-storage restores are identified explicitly
because they can affect other games or emulator profiles. Emulators should be closed
before restore or recovery.

## Backup and restore

Export creates a local archive at the path you choose. It includes personal
library choices, manual launch details, saved filters, custom artwork, and
supported preferences. It excludes API credentials, Omakade account-service
identifiers, game files, launcher databases, and downloaded caches. Paths and
manual arguments can contain personal information; an export is not encrypted.
Omakade does not upload it.

Restore keeps the incoming archive and a pre-restore recovery archive locally.
It also keeps an exact copy of the local settings file for interrupted-restore
recovery, so the private recovery folder can contain local account identifiers
that portable exports omit. Recovery files have owner-only access. Completed
recovery jobs are retained; they are not automatically deleted after success.
Restoring does not reconnect accounts or launch imported entries.

## Network requests

Omakade's own requests are listed here. Optional Ask requests are sent by your configured AI
agent as described under [Ask](#ask).

When a Steam game is detected, the in-game guide may download missing wide hero artwork and logos from the same Steam CDN (`shared.steamstatic.com`), using only the Steam App ID.

When a Steam, Epic, GOG or Xodus Nexus game is running, the in-game guide asks that game's
own store which modes it has, so it never pauses a multiplayer game:
`store.steampowered.com`, `store.epicgames.com`, `api.gog.com` or
`displaycatalog.mp.microsoft.com`. It sends only the store's ID for the game, without an
account or cookies. It never sends a title or a path, and asks nothing about games from
other launchers or ones you added yourself. It asks at most once a week per game (once a day
while the store has no answer, and no sooner than ten minutes after a request that failed).
The answers are kept in `$XDG_CACHE_HOME/omakade/play-modes.json`.
To see whether a game is connected online before pausing it, the guide reads that game's
open connections and this computer's total count of UDP packets. They are not stored,
logged or sent anywhere.

Omakade may request missing covers and achievement icons from Steam's public
HTTPS artwork hosts, missing Battle.net covers and banners from Lutris's
public game-art URLs, Xodus Nexus game posters and banners from Microsoft's public
store catalog (`displaycatalog.mp.microsoft.com`, sending only the games' store IDs)
and its image host (`store-images.s-microsoft.com`), and missing RetroArch box art from Libretro's public
thumbnail CDN (`thumbnails.libretro.com`). Missing Dolphin covers may be requested
from GameTDB (`art.gametdb.com`) using the disc's game ID. Libretro requests send a
playlist name and game label in the URL. They do not upload ROMs or hashes.
Responses are size-limited, accepted only if they decode as an image, and
the artwork cache is bounded by the configured limit.

Steam Web API requests occur only after the user stores a key. Omakade refreshes
stale achievement data when Steam game details open or when the user selects
Refresh Steam. It requests player achievements, the game's achievement schema,
and global rarity from Valve's documented HTTPS endpoints. Failed requests do
not remove cached data.

Owned-library requests occur only when the user selects Sync Owned Steam
Library. Omakade requests the public game list and playtime for the configured
Steam ID, then caches it locally. A failed or private-profile response does not
replace the previous cache. Steam remains responsible for installation.

IGDB requests occur only after the user supplies their own Twitch developer
credentials. Omakade maps a Steam App ID to an IGDB game, then requests IGDB's
external critic aggregate and game-length estimates. Responses are cached in
the local library database for offline use and refreshed after 30 days.

Once IGDB or SteamGridDB is connected, Omakade identifies the library in the
background: shortly after launch, when games are added, and when the view
changes, it looks up every game without a fresh answer. Opening a game's
details looks up that game. Selecting Update Ratings & Portraits in Settings or
searching in game details does the same on request. These lookups send game
titles and platform IDs to IGDB, or Steam App IDs when available. Turning off
Identify Library Automatically in Settings > Connections stops the background
pass, including one under way, so the library is looked up only when the user
selects Update Ratings & Portraits or opens or searches in a game's details. A
lookup the user asked for keeps running when the switch is turned off.
Library ratings use IGDB's combined `total_rating` field. Popularity uses its
IGDB-visit metric. Manual identification choices stay in the local database.

SteamGridDB requests occur only after the user supplies an API key. They are
part of the same background pass and the same requests on demand, and they also
run when the user picks a portrait. Requests send game titles or
provider game IDs, never ROM files, installation paths, or ROM hashes.
Portraits are downloaded from SteamGridDB's HTTPS image hosts, decoded, and
cached locally. The configured artwork limit bounds the portrait cache and
achievement cache separately. Removing a connection keeps cached artwork;
Settings can clear downloaded portraits without deleting chosen custom covers.

RetroAchievements requests occur only after the user supplies a username and
Web API key. Omakade downloads supported game hashes and matches ROM hashes
locally. It sends the matched game identifier and configured username to
RetroAchievements to retrieve progress. Responses are cached in the local
library database for offline use.

## Xbox achievements

Xbox achievements for Xodus Nexus games come from Nexus itself. Omakade asks
for them when you open an Xodus game's page, or switch a page to its Xodus
installation, and no cached list exists or it is more than 15 minutes old.
Selecting Refresh Xbox on the page asks again at once. Demo mode never asks.

Omakade reads the game's Xbox title ID from `MicrosoftGame.config` in its
install folder; a game without one is skipped. It then runs Nexus's own backend
helper as `xodus-cli achievements <title ID> --json`. It runs only the helper
that Nexus's `xodus-backends/current.json` points to inside its releases
folder, and only if your user owns it and no other user can write to it. If
Nexus has no backend, Omakade runs nothing and asks you to open Nexus and sign
in.

Omakade does not sign in to Microsoft, read Nexus's sign-in tokens, or unlock
anything. The helper uses the Microsoft account Nexus is already signed in to,
and Nexus makes the request to Xbox services. The title ID is the only thing
Omakade passes to it. A helper that runs longer than 35 seconds or prints more
than 4 MB is stopped and its output ignored.

The reply lists each achievement's name, description, state (unlocked, in
progress or locked), unlock time, progress, whether it is secret, and an image
URL. Omakade keeps these in the `achievements` and `achievement_summary` tables
of `$XDG_DATA_HOME/omakade/library.sqlite3`, under the key `xodus:<game id>`.
The game page, its library card and the in-game guide read that cache; the
guide does not run the helper.

Achievement images are downloaded over HTTPS only from
`images-eds-ssl.xboxlive.com` and `images-eds.xboxlive.com`; image URLs for any
other host are dropped. The request asks the image service for a 480x270 JPEG
and carries no account information. Downloads are limited to 2 MB and 10
seconds, do not follow redirects, and are kept only if they decode as an image.
Wide art is cropped to a square icon. Images are stored under
`$XDG_CACHE_HOME/omakade/achievements/xodus:<game id>/`, and the artwork cache
limit bounds them with the other achievement images. Achievement caches are
not included in personal-library backups.

To stop these requests, turn off Xodus Nexus in Settings → Sources, which hides
its games. Clear Achievement Art in Settings → Backup & storage deletes the
downloaded images. Turning the source off keeps the cached achievement list in
the library database.

## Epic achievements

Epic achievements are off until you sign in to Epic in Settings → Connections → Epic
Games Achievements. Omakade uses the same unofficial endpoints as Legendary and Heroic,
which Epic does not document for outside use. It never reads the Epic launcher's own
sign-in under `~/.local/share/com.epicgames.eglv2`, and never unlocks or changes anything
in your Epic account.

Open Epic Sign-In opens Epic's login page in your browser
(`www.epicgames.com/id/login`). You sign in on Epic's website; Omakade never sees your
password. Epic then shows a page with an authorization code. You copy the page, and Sign
In With Copied Page reads it from the clipboard once, when you select it, and clears the
clipboard afterwards; you can paste the page into the field instead. Omakade
sends that code once to Epic's account service
(`account-public-service-prod03.ol.epicgames.com`) with the public client ID of Epic's
own launcher, the one Legendary and Heroic use, and receives an access token, a refresh
token and your account ID and display name. The account ID and display name go in
`config.toml`; the tokens are kept as described above. When the access token has expired,
Omakade sends the refresh token to the same service for a new pair and stores the new
refresh token.

Omakade asks for achievements when you open the page of a game from the Epic Games
launcher, or switch a page to that installation, and no cached list exists or it is more
than 15 minutes old. Selecting Refresh Epic on the page asks again at once. Demo mode
never asks. It reads the game's namespace from the Epic source's own cache in the library
database and makes two HTTPS requests to Epic's launcher store GraphQL endpoint
(`launcher.store.epicgames.com/graphql`): one with the namespace and your locale for the
game's achievement list, which carries no account information, and one with the namespace
and your account ID, carrying the access token, for your unlocks and progress. Replies are
limited to 4 MB and 20 seconds and do not follow redirects.

Omakade keeps each achievement's name, description, image URL, unlock time, progress,
whether it is hidden and the share of players who have it in the `achievements` and
`achievement_summary` tables of `$XDG_DATA_HOME/omakade/library.sqlite3`, under the key
`epic:<app name>`. The game page, its library card, Stats and the in-game guide read that
cache; the guide makes no requests. A failed refresh keeps the cached list.

Achievement images are downloaded over HTTPS only from `shared-static-prod.epicgames.com`;
image URLs for any other host are dropped. Image requests carry no account information,
are limited to 2 MB and 10 seconds, do not follow redirects, and are kept only if they
decode as an image. They are stored under `$XDG_CACHE_HOME/omakade/achievements/` with the
other achievement images and bounded by the artwork cache limit. Achievement caches,
the Epic account ID and the sign-in are not included in personal-library backups.

Sign Out of Epic asks Epic's account service to end the session when Omakade holds a
current access token, then deletes the stored sign-in from Secret Service, the account ID
and display name from `config.toml`, and every cached Epic achievement. If Epic stops
accepting the stored sign-in, Omakade does the same and asks you to sign in again.

## Removal

The settings panel can clear downloaded achievement art and remove Steam,
RetroAchievements, Epic, IGDB, SteamGridDB, or RomM credentials from Secret Service. Removing Omakade does not remove its XDG
data by default, so users can preserve settings across reinstallations.
Resetting a custom artwork slot removes its unused Omakade copy and restores
the source-provided artwork. It does not change the original selected image.

## Console keys

To show the icon and name stored inside a Switch dump, Omakade reads the
`prod.keys` and `title.keys` files that Ryujinx, Lichii or yuzu already keeps in
its own folder, or that sit in `~/.switch`. The keys are used in memory to decrypt only the
small control section of each dump. They are never copied, written to
Omakade's config or database, logged, or sent anywhere. Without those files
Switch artwork falls back to files next to the dump and to Ryujinx's own
covers folder.

## Cover downloads

When a card becomes visible and no local artwork exists, Omakade may fetch a
cover from the Libretro thumbnail server (RetroArch systems) or from GameTDB
(GameCube and Wii, the same source Dolphin uses). Only the game's name or disc
id is sent. Downloads are cached under `~/.cache/omakade/covers` and a system
setting for the artwork cache size limits them. Games without a match are
remembered for a week so they are not requested on every launch.

## Optional ProtonDB badges

Badges are disabled by default. Enabling them in Settings → Connections sends
Steam store App IDs when game details are opened to `www.protondb.com` over HTTPS. No
Steam account ID, game title, installation path, credentials or ROM data is sent.
Requests use ProtonDB's public report-summary endpoint; no account is required.
Responses are size-limited and cached under Omakade's cache directory for seven
days (one day for missing reports). Older ratings remain available offline.
Disabling badges stops pending requests and hides badges while retaining the
cache. Cache files and this machine's connection opt-in are not exported in
personal-library backups. ProtonDB community reports are attributed in the UI;
ProtonDB publishes its report database under ODbL with DbCL for individual contents:
https://github.com/bdefore/protondb-data.
