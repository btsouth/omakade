# Backup format and implementation notes

The `.omakade-backup` format stores personal library choices, selected artwork,
and supported preferences. For export and restore steps, see the
[guide](GUIDE.md#back-up-your-library).

## Archive envelope

A ZIP archive contains `manifest.json` and referenced custom artwork. The
manifest has exactly these fields:

- `format`: `omakade-backup`
- `version`: `3` for new exports; versions `1`, `2`, and `3` are readable
- `createdAt`: ISO timestamp
- `library`: allowlisted personal-data tables, represented as arrays of records
- `settings`: allowlisted core application preferences
- `artwork`: the exact inventory of artwork archive paths

The field lists are defined by `BackupArchive::tableColumns()` and
`BackupArchive::settingNames()`. Unknown tables, fields, settings, or versions
are rejected. The reader validates into memory and does not extract files.

Artwork names are `artwork/<sha256>.<png|jpg|webp>`. The digest and image format
must match the decoded content. Every file must be referenced by an artwork
record, and every nonempty artwork reference must have a matching file.
Transparency and the selected image bytes are retained.

Limits: 16 MiB manifest, 32 MiB per image, 512 MiB total decoded contents,
4,096 artwork files, and 100,000 total personal records. Saved filters retain
the application limit of 500 entries. Images are limited to 16,384 pixels per
dimension and 64 megapixels. ZIP entries must be unencrypted and use Store or
Deflate compression. Unexpected paths and non-regular Unix file entries are
rejected. Reads fail without replacing the caller's previous payload. Writes
use a temporary archive and an atomic file replacement with owner-only access.

## Version 3 coverage

Older builds reject version 3 rather than partially importing it. Version 1 and
version 2 archives remain readable; omitted `launch_tools` v3 columns restore
with empty/default values.

### Added in version 3

- Extended `launch_tools` columns for Pro Gamescope options (`gamescope_width`,
  `gamescope_height`, `gamescope_scaler`, `gamescope_filter`,
  `gamescope_sharpness`, `gamescope_fps_limit`, `gamescope_vrr`,
  `gamescope_hdr`), per-game custom launch arguments (`custom_args_json`),
  per-game custom environment variables (`custom_env_json`), and portable
  Proton runner names (`proton_runner`).
- Sensitive environment keys (`*TOKEN*`, `*SECRET*`, `*PASSWORD*`, `*COOKIE*`,
  `*AUTH*`, `*API_KEY*`, `*CREDENTIAL*`) are stripped on export.
- New or modified custom launch overrides and dangerous environment variables
  (such as `LD_PRELOAD`, `PATH`, `WINEDLLOVERRIDES`, `PROTONPATH`) are flagged
  in the restore preview alongside manual game commands.

## Version 2 coverage

Older builds reject version 2 rather than partially importing it.

### Added in version 2

- Favorites, hidden choices, organization, collections, links, preferred installations,
  launch activity, manual games, saved filters, and owned custom artwork.
- Each game's GameMode, MangoHud overlay and Gamescope choices (`launch_tools`). The table
  is left out of a backup that has none, so such a backup still restores in older builds,
  and restoring an archive without it keeps the current choices.
- Explicit IGDB identifications and disabled automatic matching. Descriptions, ratings,
  automatic matches, and downloaded cache paths are regenerated from providers.
- Recorded play sessions with stable IDs, plus imported-playtime baselines. Active sessions
  export as closed snapshots at the last recorded heartbeat. Process IDs are not restored.
  A baseline also carries the recorded-time watermark that reconciles the emulator's own
  counter with what Omakade recorded, so a restored library keeps the totals it was backed
  up with rather than dropping back to an older figure. It is only meaningful alongside the
  sessions in the same archive, so the two always travel together.
- Source preferences, ROM folders, console layouts, cover sizes, playtime tracking, library
  sorting, and other allowlisted library preferences.

ROMs, emulator saves, save states, account credentials, account-service identifiers, and
Sunshine publishing choices are excluded. This is not emulator save-file backup/versioning.
Paths remain paths on the original machine. Restore does not relocate ROMs automatically.


### History and compatibility rules

Merge imports personal choices while retaining unrelated records. For play history it imports
only game paths with neither local sessions nor a baseline. It leaves existing history for
that path untouched, including when the archive contains additional sessions. This deliberately
avoids adding archived sessions to an imported baseline that may already include them.

Replace restores archived history and baselines together. Older archives that omit history
or identifications cannot clear those categories. Preferences introduced in version 2 remain
unchanged when absent from an older archive; older core preferences retain their original
replacement/default behavior.

Both history tables are required together. Validation rejects duplicate session IDs, open
sessions, unsupported baseline versions, inconsistent timestamps, and combined durations beyond
the exact JSON integer range. Restore runs in a database
transaction and checks the recorder's ownership lock before touching history. A running recorder
blocks restore with a retry message, and the startup screen then offers Stop Recorder and
Restore, which runs `systemctl --user stop omakade-sessiond.service` and retries. Nothing starts
the service again from that screen. Turning tracking off alone does not stop that service.

When the current database cannot be captured because SQLite cannot read it or it fails
`PRAGMA quick_check`, preparation copies `library.sqlite3` and any `-wal`, `-shm` and `-journal`
files byte for byte into the job folder as `damaged.sqlite3*` and records their SHA-256 digests
in the journal. It copies the recorder's `.journal` and `.journal.owner` the same way, since they
hold sessions the recorder could not write to the damaged database. A hot rollback journal that
a read-only check cannot roll back does not count as damage. The apply step removes the live
SQLite files and restores into a new database, leaving the recorder journal for the restore to
handle as usual; undo puts all the copies back. Both directions check the digests first and hold the recorder lock. Other capture
failures still block the restore.

The recovery archive includes history and identifications. Isolated subprocess tests interrupt
restore and undo at their checkpoints, then verify recovery, including the recorded game paths.
Pending writes that have not reached the database cannot appear in an archive. Storage failures
are reported; in-memory retries cannot survive the recorder or app exiting.

## Personal data

The archive includes favorites and hidden state, completion states, tags, console pins,
collections, explicit links, preferred installations, Omakade launch activity,
manual entries, saved filters, and custom artwork. It does not contain game
files, launcher databases, achievement caches, downloaded artwork caches,
Omakade account-service identifiers, API credentials, or automatic Sunshine publishing settings.
Manual launch arguments and custom image bytes remain part of the user's data.

Legacy cached source flags are converted to `user_game_flags`. Non-null newer
overrides take precedence over the corresponding legacy field. Conversion uses
the identities actually exposed by each source model:

| Cached table | Source | App ID | Runner |
| --- | --- | --- | --- |
| games | Steam | app_id | empty |
| lutris_games | Lutris | id | empty |
| heroic_games | GOG when gog-direct, otherwise Heroic | app_id | runner |
| faugus_games | Faugus | game_id | empty |
| retroarch_games | RetroArch | game_id | empty |
| pcsx2_games | PCSX2 | path: followed by path | serial |
| ryujinx_games | Ryujinx | game_id | flatpak_app_id |
| battlenet_games | Battle.net | game_id | runner |
| dolphin_games | Dolphin | game_id | flatpak_app_id |
| cemu_games | Cemu | game_id | empty |
| xenia_games | Xenia | game_id | empty |
| lichii_games | Lichii | game_id | empty |
| shadps4_games | shadPS4 | game_id | flatpak_app_id |
| manual_games | Manual | id | empty |

The optional `pinned` organization field is included in new archives. Earlier
archives without it remain readable: merging preserves existing pins, while
replacement and new records default to unpinned. Older application builds may
reject archives containing the new field.

All cached personal choices are included, including undiscovered or disconnected
entries. A snapshot uses a separate read-only SQLite transaction. Legacy cover
records gain empty hero/logo slots in the archive. Missing or invalid custom
artwork is handled explicitly: missing references are omitted from the archive;
invalid image bytes fail export with a repair/reset message. Missing native game files do not invalidate a structurally valid
manual entry, and reading an archive never launches one.

## Database import and settings behavior

`BackupDatabase::restore` is an internal primitive for use while no source models
are live. BackupRecovery prepares a recovery backup before calling it. The app
must hold its startup gate until the recovery operation succeeds.

Artwork is staged as validated, immutable, content-addressed files under the
owned artwork folder before database references change. Existing artwork is not
deleted. An unsuccessful database restore can leave unreferenced staged artwork,
which is safe to reuse during recovery. Database schema preparation and all
personal-record mutations occur in one SQLite transaction.

Merge imports archive values for matching identities and keeps other personal
records. Collections and memberships are added without removing unrelated
memberships. Incoming linked-group definitions take precedence for their members;
other groups retain their remaining members when at least two remain, with one
primary and a valid preference. An imported saved filter with a conflicting name
gets a deterministic `restored` suffix. Replaying the same import is idempotent.

Replacement clears covered personal tables and resets cached legacy favorite/hidden
flags before importing the archive. Version 1 omissions cannot clear the newly
covered identification and play-history categories. It leaves cached game records and game files
intact. Manual entries with missing executable paths stay available for repair.

`AppSettings::applyBackupSettings` applies the core allowlist in one file save.
Merge retains unspecified core preferences; replacement uses their defaults.
Preferences introduced in version 2 remain unchanged when absent from an older archive.
Account-service identifiers and Sunshine publishing choices remain unchanged in
both modes. Failed saves restore the prior in-memory core settings. This method
alone does not make a database-plus-settings restore atomic; the coordinator
must provide that recovery boundary.

## Process interruption recovery

`BackupRecovery::stage` saves the exact validated payload in a new private job
folder and atomically records a queued request. It leaves the live database and
settings unchanged. A second request cannot replace a pending one. Completed job
folders remain available as recovery history.

`resume` and `undo` require exclusive app ownership before source models or
services start. They serialize recovery operations with QLockFile. On first
resume, the coordinator snapshots the latest personal library state and saves
an exact private copy of the settings file. That raw copy can contain local
account settings and is never included in the portable archive. All recovery
files use owner-only access; job folders use owner-only traversal.

The journal advances to prepared only after recovery files have been written.
Database import runs before the core settings write. Any failure leaves the
journal pending, and the caller must keep the startup gate closed. A subsequent
resume replays the same idempotent import. Archive digests detect replacement of
the staged or recovery ZIP, even if the replacement is a valid backup.

Undo records its direction before changing data, replaces personal database
state from the pre-restore archive, and restores the exact original settings
bytes (or the original absence of that file). Normal resume continues an
interrupted undo. Canceling a queued request changes no library data. Once a
restore has completed, its recovery archive must be previewed as a new request;
undo cannot silently overwrite later library edits.

Tests terminate child processes with `_Exit` after preparation, after database
commit, after settings save, and after completion marking in merge and replace
modes. Separate cases interrupt both undo writes, fail a settings save, corrupt
recovery data, reject a changed incoming archive and invalid journal path,
restore an initially absent settings file, and retain previous recovery jobs.
These tests prove process interruption recovery, not sudden power-loss behavior.
The normal startup path checks recovery after acquiring SingleInstance and before
constructing source models, preferences, or account services. Pending work opens
an isolated RestoreStartup window driven by BackupStartup on a worker thread.
Success closes that temporary window and continues into the library. Failure
keeps startup gated with Retry, Undo Restore, Recovery Folder, and Close actions.
Closing while a write is active is disabled; process interruption is handled by
the journal on the next launch. Synthetic demo/render/navigation/stress libraries
skip real recovery entirely.

Six application fixtures cover successful startup, failure and retry, failure and
undo, closing with work pending, and rendered desktop/Couch recovery screens.
They use owned temporary state, do not initialize hardware controllers, and verify
that a subsequent window can enter its event loop after recovery. Keyboard and
controller-direction fixtures follow the two-column button grid. Physical
controller acceptance remains separate.

## Preview and export service

`BackupManager` runs archive reads, snapshot capture, writes, and restore staging
on a worker thread. UI state exposes busy, result messages, and a validated
preview. Preview reports imported/current/matching record counts, artwork count,
core settings values, saved-filter name conflicts, and missing manual executable,
working-directory, and configured GOG paths. Path details are capped at 100 while
the total count remains available. Every active incoming manual entry that is
new, or whose executable, arguments, or working directory differ from the current
library, is listed in full with no cap, and one whose executable is a shell or
interpreter given inline code (such as `sh -c` or `python3 -c`) is flagged, also
when a wrapper or terminal such as `gamemoderun`, `busybox` or `xterm -e` starts it. Both
restore confirmations say these commands will be able to run. Matching counts describe stable record IDs;
the merge explanation separately covers incoming linked-group precedence.

Confirmation stages the immutable in-memory payload that produced the preview.
Changing the selected external archive afterward cannot change what is restored.
Reading an invalid archive discards any earlier preview. Busy operations cannot
be confirmed or replaced. The availability flag lets the application disable
backup operations in demo and test views. The normal app enables the manager only
for its real library; dedicated editor fixtures use their own temporary database,
settings, recovery folder, and sample archive.

Export requires a local `.omakade-backup` destination and rejects application
state targets and owned artwork/recovery folders. Portable exports continue to
exclude account identifiers. Neither preview nor confirmation changes the live
database or settings; successful confirmation emits a queued signal for the UI
close/reopen flow. The startup gate applies the queued job exclusively.

## Library editor

Settings opens BackupEditor on the desktop and in Game Mode. Native file dialogs
and an editable local path support export and preview. Path-based export confirms
replacement of an existing destination. Couch path entry uses the existing
on-screen keyboard. The scrollable read-only preview names the reviewed file,
shows personal-data and preference details, and supports directional navigation
to the merge/replacement actions.

Both restore modes open a separate confirmation with Cancel initially focused.
Confirmation stages the validated data and focuses Close Omakade. Reopening the
app applies the queued restore through the exclusive startup gate. The editor
keeps the queued message visible until the app closes. No live models are
reloaded or mutated by confirmation.

Application tests export an archive, preview it, scroll with a controller,
cancel a merge, confirm replacement, and verify queued recovery plus close-button
focus. Desktop and Couch preview renders were inspected. Real-controller and
maintainer acceptance remain part of the completion plan.

## Released-database migration evidence

The released v1.6.0 core at `c91b14e40437a14849f37c188d5762c12655299e` was
built separately and used to initialize a fresh SQLite database with all source
model constructors. Its 20-table schema and user_version 9 are stored in
`tests/fixtures/released-v1.6.0/schema.sql`, with a pinned digest and reproduction
instructions. Synthetic personal data covers every source, direct GOG, a missing
Steam installation, linked identities, organization, collections, launch counts,
and the old cover-only artwork table.

The regression exports before candidate constructors touch the database, checks
that the original file is unchanged, then runs every current source model plus
manual and unified models. The personal-data snapshot remains identical. Restoring
the pre-migration archive through BackupRecovery again preserves personal data
and image bytes, retains the original custom-art file, leaves account/cache rows
local, and keeps them out of portable personal data. This validates database
migration, not game launching or hardware compatibility.

### Saved-filter state versions

Saved filters now record genre, release decade, platform, and console scope in addition to the
original ten fields. This nested state version is independent of the archive version. Readers
accept nested versions 1, 2, and 3; applying version 1 clears the newer criteria. Both library and
archive validation use SavedFilterRules. Older builds reject the unsupported nested state rather
than restoring a broader query. Automatic metadata remains regenerable and excluded from backups.

Saved filters with a library review criterion use state version 3. The `review` value is
`identification`, `artwork`, or `either`; version 1 and 2 filters still load and clear this
criterion. Filters without a review criterion continue to use version 2. Older builds cannot
apply version 3 filters or restore an archive containing them. The archive format remains 2.
