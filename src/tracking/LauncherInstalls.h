#pragma once

#include "tracking/ProcFs.h"
#include "tracking/ProcessMatcher.h"

#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

// Universal session-matching catalog for launchers and direct games that do not use
// emulator profiles or Steam's reaper: Heroic, direct GOG, Lutris, Faugus, Battle.net,
// Manual games, Native Ports, and Kyty.
//
// Matching is strictly unambiguous:
// - Generic roots (/, $HOME, mount roots, shared ~/.wine) are refused.
// - A Wine prefix matches only when exactly one library game claims that prefix.
// - An install folder or executable matches only when a single game claims the deepest hit.
// - Launcher clients and Wine helper processes are always skipped.
// - Login credentials in Heroic/Epic/legendary command-line arguments are never retained.
namespace LauncherInstalls {

struct Record {
  QString source;               // "Heroic", "GOG", "Lutris", "Faugus", "Battle.net", "Manual", "Ports", "Kyty"
  QString sessionKey;           // Stored in play_sessions.game_path (install path, or canonical id for Manual/Ports)
  QString title;
  QString installPath;          // Game directory (for install-folder containment checks)
  QString executablePath;       // Exact executable when known (Manual, Faugus, Ports, Kyty)
  QStringList extraExecutables; // Verified wrapper-discovered executable paths (e.g. wrapped Ports)
  QStringList launchArguments;  // Declared launch arguments (for exact script/argument matching)
  QString winePrefix;           // Optional game-specific Wine/Proton prefix
};

// Reads installed library records from the cache tables that exist in `database`.
// Missing tables or legacy schemas without wine_prefix are tolerated cleanly.
[[nodiscard]] std::optional<QVector<Record>> read(const QSqlDatabase& database);

// Resolves a cached display title for a session belonging to one of these sources.
[[nodiscard]] QString title(const QSqlDatabase& database, const QString& source,
                            const QString& sessionKey);

// True if `path` is specific enough to safely identify a single game (rejects /, $HOME,
// system directories, mount roots, and shared Wine prefix containers).
[[nodiscard]] bool isSafeMatchRoot(const QString& path);

// Canonicalizes a Wine/Proton prefix path and strips a trailing "/pfx" segment so
// "<prefix>" and "<prefix>/pfx" compare equal.
[[nodiscard]] QString normalizePrefix(const QString& prefix);

// Redacts Epic/Heroic/legendary login tokens from a process argument list before any
// logging or diagnostic output.
[[nodiscard]] QStringList redactArguments(const QStringList& arguments);

// Matches running processes against `records`, skipping any PID in `claimedPids`,
// launcher processes, and Gamescope helpers. Enforces one process -> at most one session.
[[nodiscard]] QVector<SessionMatch> matchProcesses(const QVector<ProcessSnapshot>& processes,
                                                   const QVector<Record>& records,
                                                   const QSet<qint64>& claimedPids = {});

// True for sources whose processes come from an external launcher/Wine prefix and should
// be stopped through GameStop/Guide window-tree verification rather than bare PID signals.
[[nodiscard]] bool usesExternalStopper(const QString& source);

} // namespace LauncherInstalls
