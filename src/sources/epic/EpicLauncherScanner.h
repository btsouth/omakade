#pragma once

#include "sources/LauncherGame.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Games installed by Epic's own Linux launcher (the `epic-games-launcher-bin` preview).
// The launcher keeps its installs in `installations.jsonl` under its data folder: a header
// line, then one JSON record per change, the last record for an installation id winning.
// Titles come from its catalog and library caches. Read-only, like every scanner.
namespace EpicLauncherScanner {

struct Options {
  // The launcher's data folder, `$XDG_DATA_HOME/com.epicgames.eglv2`.
  QString dataRoot;
  // The launcher's program, when it is installed. It counts as detection on its own.
  QString launcherPath;
};

struct Installation {
  QString installationId;
  // Epic's app name, written as `artifactId`. Also the game's prefix folder name and its
  // `-epicapp=` value.
  QString appName;
  QString nameSpace;
  QString itemId;
  QString directory;
};

inline constexpr qint64 kMaxRegistryBytes = 16 * 1024 * 1024;
inline constexpr qint64 kMaxCacheBytes = 64 * 1024 * 1024;
inline constexpr int kMaxRegistryLines = 100000;

[[nodiscard]] Options defaultOptions();

// The finished installs in an `installations.jsonl`, in the order they were last written.
// Unfinished installs, add-ons, Fab content and preloads are left out, and so is a record
// with an invalid id. A torn last line is ignored; any other unreadable line is a warning.
[[nodiscard]] QVector<Installation> parseInstallations(const QByteArray& contents,
                                                       QStringList* warnings = nullptr);
// Item id to title, from `cache/prod/catalog-cache.json`.
[[nodiscard]] QHash<QString, QString> catalogTitles(const QByteArray& contents);
// App name to title, from an account's `library-cache.json`.
[[nodiscard]] QHash<QString, QString> libraryTitles(const QByteArray& contents);

[[nodiscard]] LauncherScanResult scan(const Options& options);

// `<namespace>:<item id>:<app name>`, the id the launcher's own links and records use.
[[nodiscard]] QString fullAppId(const Installation& installation);
// The launcher link that starts a game, from a full app id or an app name alone, or an
// empty string when any part is not a valid Epic id. The full form also works when the
// launcher is not running yet.
[[nodiscard]] QString launchUri(const QString& appId);

} // namespace EpicLauncherScanner
