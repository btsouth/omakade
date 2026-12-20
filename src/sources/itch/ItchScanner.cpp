#include "sources/itch/ItchScanner.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

namespace {
constexpr qint64 kMaxDbBytes = 128LL * 1024 * 1024;
constexpr int kMaxGames = 2000;

bool tableExists(const QSqlDatabase& db, const QString& table) {
  QSqlQuery q(db);
  q.prepare(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?"));
  q.addBindValue(table);
  return q.exec() && q.next();
}
} // namespace

ItchScanner::Options ItchScanner::defaultOptions() {
  const QString home = QDir::homePath();
  const QString cfgHome = qEnvironmentVariable("XDG_CONFIG_HOME");
  const QString cfgDir = cfgHome.isEmpty() ? home + QStringLiteral("/.config") : cfgHome;
  return {
      .databasePaths =
          {cfgDir + QStringLiteral("/itch/db/butler.db"),
           home + QStringLiteral("/.var/app/io.itch.itch/config/itch/db/butler.db")},
      .itchExecutable = QStandardPaths::findExecutable(QStringLiteral("itch")),
      .flatpakExecutable = QStandardPaths::findExecutable(QStringLiteral("flatpak")),
      .xdgOpenExecutable = QStandardPaths::findExecutable(QStringLiteral("xdg-open")),
  };
}

LauncherScanResult ItchScanner::scan(const Options& options) {
  LauncherScanResult result;
  QSet<QString> seenIds;

  for (const QString& dbPath : options.databasePaths) {
    if (dbPath.isEmpty()) continue;
    const QFileInfo info(dbPath);
    if (!info.exists()) continue;
    if (!info.isFile() || info.isSymLink() || !info.isReadable()) {
      result.incomplete = true;
      result.warnings.append(QStringLiteral("Itch.io database could not be read: %1").arg(dbPath));
      continue;
    }
    if (info.size() > kMaxDbBytes) {
      result.warnings.append(QStringLiteral("Skipped oversized Itch.io database: %1").arg(dbPath));
      continue;
    }
    const QString canonical = QDir::cleanPath(info.canonicalFilePath());
    const bool isFlatpak = canonical.contains(QStringLiteral("/.var/app/io.itch.itch/"));
    result.roots.append(canonical);

    const QString conn = QStringLiteral("omakade-itch-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
      db.setDatabaseName(canonical);
      db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=500"));
      if (!db.open()) {
        result.incomplete = true;
        result.warnings.append(QStringLiteral("Could not open Itch.io database: %1 (%2)")
                                   .arg(canonical, db.lastError().text()));
      } else if (!tableExists(db, QStringLiteral("caves")) ||
                 !tableExists(db, QStringLiteral("games"))) {
        result.warnings.append(
            QStringLiteral("Itch.io database does not contain caves/games tables: %1").arg(canonical));
      } else {
        QHash<QString, QString> locations;
        if (tableExists(db, QStringLiteral("install_locations"))) {
          QSqlQuery locQuery(db);
          if (locQuery.exec(QStringLiteral("SELECT id, path FROM install_locations"))) {
            while (locQuery.next()) {
              locations.insert(locQuery.value(0).toString(), locQuery.value(1).toString());
            }
          }
        }
        QSqlQuery q(db);
        const QString sql = QStringLiteral(
            "SELECT c.id, c.game_id, COALESCE(g.title, ''), COALESCE(c.install_location_id, ''), "
            "COALESCE(c.install_folder_name, ''), COALESCE(c.seconds_run, 0), "
            "COALESCE(c.last_touched_at, '') "
            "FROM caves c LEFT JOIN games g ON g.id = c.game_id "
            "LIMIT %1")
                                .arg(kMaxGames);
        if (!q.exec(sql)) {
          result.incomplete = true;
          result.warnings.append(QStringLiteral("Could not query Itch.io caves: %1")
                                     .arg(q.lastError().text()));
        } else {
          while (q.next()) {
            const QString caveId = q.value(0).toString();
            const QString gameIdNum = q.value(1).toString();
            const QString title = q.value(2).toString().trimmed();
            if (gameIdNum.isEmpty() || title.isEmpty()) continue;
            const QString id = QStringLiteral("itch:%1").arg(gameIdNum);
            if (seenIds.contains(id)) continue;
            seenIds.insert(id);

            const QString locBase = locations.value(q.value(3).toString());
            const QString folderName = q.value(4).toString();
            QString installPath;
            if (!locBase.isEmpty() && !folderName.isEmpty()) {
              installPath = QDir::cleanPath(QDir(locBase).filePath(folderName));
            }
            const qint64 secondsRun = std::max<qint64>(0, q.value(5).toLongLong());
            const QDateTime touched =
                QDateTime::fromString(q.value(6).toString(), Qt::ISODateWithMs);
            const qint64 lastPlayed = touched.isValid() ? touched.toSecsSinceEpoch() : 0;

            const QString itchUrl = QStringLiteral("itch://games/%1").arg(gameIdNum);
            QString exe;
            QStringList args;
            if (isFlatpak && !options.flatpakExecutable.isEmpty()) {
              exe = options.flatpakExecutable;
              args = {QStringLiteral("run"), QStringLiteral("io.itch.itch"),
                      QStringLiteral("--prefer-launch"), itchUrl};
            } else if (!options.itchExecutable.isEmpty()) {
              exe = options.itchExecutable;
              args = {QStringLiteral("--prefer-launch"), itchUrl};
            } else if (!options.xdgOpenExecutable.isEmpty()) {
              exe = options.xdgOpenExecutable;
              args = {itchUrl};
            }

            LauncherGameRecord rec;
            rec.gameId = id;
            rec.title = title;
            rec.subtitle = isFlatpak ? QStringLiteral("Itch.io · Flatpak") : QStringLiteral("Itch.io");
            rec.path = installPath.isEmpty() ? caveId : installPath;
            rec.executable = exe;
            rec.arguments = args;
            rec.directory = installPath;
            rec.playtimeSeconds = secondsRun;
            rec.lastPlayed = lastPlayed;
            rec.flatpak = isFlatpak;
            result.games.append(std::move(rec));
          }
        }
      }
      db.close();
    }
    QSqlDatabase::removeDatabase(conn);
  }
  result.roots.removeDuplicates();
  return result;
}
