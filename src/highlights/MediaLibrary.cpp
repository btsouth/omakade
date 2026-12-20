#include "highlights/MediaLibrary.h"

#include "highlights/HighlightSettings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <QStandardPaths>

#include <algorithm>

namespace MediaLibrary {
namespace {

QString expandTilde(QString path, const QString& home) {
  if (path == QStringLiteral("~")) return home;
  if (path.startsWith(QStringLiteral("~/"))) return home + path.mid(1);
  return path;
}

QString readOmasnapDirectory(const QString& configRoot, const QString& home) {
  const QString confPath = configRoot + QStringLiteral("/omasnap/omasnap.conf");
  const QFileInfo info(confPath);
  if (!info.isFile() || info.size() <= 0 || info.size() > 256 * 1024) return {};
  QFile file(confPath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  bool inOutput = false;
  for (const QString& rawLine : QString::fromUtf8(file.read(256 * 1024)).split(QLatin1Char('\n'))) {
    const QString line = rawLine.trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';'))) {
      continue;
    }
    if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
      inOutput = line.mid(1, line.size() - 2).trimmed().compare(QStringLiteral("output"),
                                                                Qt::CaseInsensitive) == 0;
      continue;
    }
    if (!inOutput) continue;
    const int eq = line.indexOf(QLatin1Char('='));
    if (eq <= 0) continue;
    if (line.left(eq).trimmed().compare(QStringLiteral("directory"), Qt::CaseInsensitive) == 0) {
      QString val = line.mid(eq + 1).trimmed();
      if (val.size() >= 2 &&
          ((val.startsWith(QLatin1Char('"')) && val.endsWith(QLatin1Char('"'))) ||
           (val.startsWith(QLatin1Char('\'')) && val.endsWith(QLatin1Char('\''))))) {
        val = val.mid(1, val.size() - 2);
      }
      if (!val.isEmpty()) return expandTilde(val, home);
    }
  }
  return {};
}

bool allowedImageExtension(const QString& suffix) {
  static const QSet<QString> kImageExts{QStringLiteral("png"), QStringLiteral("jpg"),
                                        QStringLiteral("jpeg"), QStringLiteral("webp")};
  return kImageExts.contains(suffix.toLower());
}

bool allowedMediaExtension(const QString& suffix) {
  static const QSet<QString> kVideoExts{QStringLiteral("mp4"), QStringLiteral("mkv"),
                                        QStringLiteral("webm")};
  return allowedImageExtension(suffix) || kVideoExts.contains(suffix.toLower());
}

Screenshot readRow(const QSqlQuery& query) {
  Screenshot shot;
  shot.id = query.value(0).toLongLong();
  shot.path = query.value(1).toString();
  shot.source = query.value(2).toString();
  shot.gameKey = query.value(3).toString();
  shot.title = query.value(4).toString();
  shot.createdAt = query.value(5).toLongLong();
  return shot;
}

bool insideRoot(const QString& canonicalFile, const QString& root) {
  if (root.isEmpty()) return false;
  const QFileInfo rootInfo(root);
  const QString canonicalRoot = rootInfo.exists() ? rootInfo.canonicalFilePath()
                                                  : QDir::cleanPath(root);
  if (canonicalRoot.isEmpty() || canonicalRoot == QStringLiteral("/")) return false;
  const QString prefix = canonicalRoot.endsWith(QLatin1Char('/'))
                             ? canonicalRoot
                             : canonicalRoot + QLatin1Char('/');
  return canonicalFile.startsWith(prefix);
}

} // namespace

bool ensureSchema(QSqlDatabase& database) {
  QSqlQuery query(database);
  return query.exec(QStringLiteral(
             "CREATE TABLE IF NOT EXISTS game_screenshots ("
             "id INTEGER PRIMARY KEY, "
             "path TEXT NOT NULL UNIQUE, "
             "source TEXT NOT NULL DEFAULT '', "
             "game_key TEXT NOT NULL, "
             "title TEXT NOT NULL DEFAULT '', "
             "created_at INTEGER NOT NULL)")) &&
         query.exec(QStringLiteral(
             "CREATE INDEX IF NOT EXISTS game_screenshots_game "
             "ON game_screenshots(source, game_key)"));
}

QString defaultScreenshotsRoot(const QString& configRoot, const QString& homeDir) {
  const QString home = homeDir.isEmpty() ? QDir::homePath() : homeDir;
  const QString cfg = configRoot.isEmpty()
                          ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                          : configRoot;
  if (homeDir.isEmpty() && configRoot.isEmpty()) {
    const QString omasnapEnv = qEnvironmentVariable("OMASNAP_SCREENSHOT_DIR").trimmed();
    if (!omasnapEnv.isEmpty()) return QDir::cleanPath(expandTilde(omasnapEnv, home));
    const QString omarchyEnv = qEnvironmentVariable("OMARCHY_SCREENSHOT_DIR").trimmed();
    if (!omarchyEnv.isEmpty()) return QDir::cleanPath(expandTilde(omarchyEnv, home));
  }
  const QString configured = readOmasnapDirectory(cfg, home);
  if (!configured.isEmpty()) return QDir::cleanPath(configured);
  QString pictures = homeDir.isEmpty()
                         ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
                         : QString();
  if (pictures.isEmpty()) pictures = home + QStringLiteral("/Pictures");
  return QDir::cleanPath(pictures + QStringLiteral("/Screenshots"));
}

QStringList approvedMediaRoots(const QString& clipRoot, const QString& screenshotRoot) {
  QStringList raw;
  if (!clipRoot.isEmpty()) {
    raw.append(clipRoot);
  } else {
    raw.append(HighlightSettings::folder());
  }
  if (!screenshotRoot.isEmpty()) {
    raw.append(screenshotRoot);
  } else {
    raw.append(defaultScreenshotsRoot());
  }
  QStringList out;
  for (const QString& candidate : raw) {
    if (candidate.isEmpty()) continue;
    const QFileInfo info(candidate);
    const QString resolved = info.exists() ? info.canonicalFilePath() : QDir::cleanPath(candidate);
    if (!resolved.isEmpty() && resolved != QStringLiteral("/") && !out.contains(resolved)) {
      out.append(resolved);
    }
  }
  return out;
}

bool isOwnedMediaPath(const QString& path, const QStringList& approvedRoots) {
  if (path.isEmpty() || path.contains(QChar::Null)) return false;
  const QFileInfo info(path);
  // Reject symlinked final file components, while allowing symlinked media roots
  // (e.g. ~/Pictures -> /data/Pictures) as long as the canonical file lives inside
  // an approved canonical root.
  if (!info.isAbsolute() || !info.exists() || !info.isFile() || info.isSymLink()) return false;
  if (!allowedMediaExtension(info.suffix())) return false;
  const QString canonical = info.canonicalFilePath();
  if (canonical.isEmpty()) return false;
  for (const QString& root : approvedRoots) {
    if (insideRoot(canonical, root)) return true;
  }
  return false;
}

Screenshot recordScreenshot(QSqlDatabase& database, const QString& path, const QString& source,
                            const QString& gameKey, const QString& title, qint64 createdAt,
                            const QStringList& approvedRoots) {
  Screenshot none;
  if (!database.isOpen() || gameKey.isEmpty()) return none;
  const QStringList roots =
      approvedRoots.isEmpty() ? QStringList{defaultScreenshotsRoot()} : approvedRoots;
  const QFileInfo info(path);
  if (!allowedImageExtension(info.suffix()) || !isOwnedMediaPath(path, roots)) return none;
  if (!ensureSchema(database)) return none;

  const QString canonical = info.canonicalFilePath();
  const qint64 stamp = createdAt > 0 ? createdAt : QDateTime::currentSecsSinceEpoch();
  const auto text = [](const QString& value) { return value.isNull() ? QStringLiteral("") : value; };

  QSqlQuery query(database);
  query.prepare(QStringLiteral(
      "INSERT OR IGNORE INTO game_screenshots (path, source, game_key, title, created_at) "
      "VALUES (?, ?, ?, ?, ?)"));
  query.addBindValue(canonical);
  query.addBindValue(text(source));
  query.addBindValue(text(gameKey));
  query.addBindValue(text(title));
  query.addBindValue(stamp);
  if (!query.exec()) return none;

  QSqlQuery fetch(database);
  fetch.prepare(QStringLiteral(
      "SELECT id, path, source, game_key, title, created_at FROM game_screenshots WHERE path = ?"));
  fetch.addBindValue(canonical);
  if (!fetch.exec() || !fetch.next()) return none;
  return readRow(fetch);
}

QVector<Screenshot> screenshotsForGames(QSqlDatabase& database,
                                        const QList<QPair<QString, QString>>& sourceKeys) {
  QVector<Screenshot> shots;
  if (!database.isOpen()) return shots;
  QSqlQuery check(database);
  if (!check.exec(QStringLiteral(
          "SELECT 1 FROM sqlite_master WHERE type='table' AND name='game_screenshots'")) ||
      !check.next()) {
    return shots;
  }
  QSet<qint64> seen;
  for (const auto& [source, key] : sourceKeys) {
    if (key.isEmpty()) continue;
    QSqlQuery query(database);
    if (key.startsWith(QLatin1Char('/'))) {
      query.prepare(QStringLiteral(
          "SELECT id, path, source, game_key, title, created_at FROM game_screenshots "
          "WHERE game_key = ?"));
      query.addBindValue(key);
    } else {
      query.prepare(QStringLiteral(
          "SELECT id, path, source, game_key, title, created_at FROM game_screenshots "
          "WHERE game_key = ? AND source = ?"));
      query.addBindValue(key);
      query.addBindValue(source);
    }
    if (!query.exec()) continue;
    while (query.next()) {
      const Screenshot shot = readRow(query);
      const QFileInfo info(shot.path);
      if (seen.contains(shot.id) || !info.isFile() || info.isSymLink()) continue;
      seen.insert(shot.id);
      shots.append(shot);
    }
  }
  std::sort(shots.begin(), shots.end(), [](const Screenshot& a, const Screenshot& b) {
    return a.createdAt != b.createdAt ? a.createdAt > b.createdAt : a.id > b.id;
  });
  return shots;
}

Screenshot screenshotById(QSqlDatabase& database, qint64 id) {
  if (!database.isOpen() || id <= 0) return {};
  QSqlQuery query(database);
  query.prepare(QStringLiteral(
      "SELECT id, path, source, game_key, title, created_at FROM game_screenshots WHERE id = ?"));
  query.addBindValue(id);
  if (!query.exec() || !query.next()) return {};
  return readRow(query);
}

bool forgetScreenshot(QSqlDatabase& database, qint64 id) {
  if (!database.isOpen() || id <= 0) return false;
  QSqlQuery query(database);
  query.prepare(QStringLiteral("DELETE FROM game_screenshots WHERE id = ?"));
  query.addBindValue(id);
  return query.exec() && query.numRowsAffected() > 0;
}

bool trashOwnedMedia(const QString& path, const QStringList& approvedRoots, QString* error) {
  const auto fail = [&](const QString& message) {
    if (error) *error = message;
    return false;
  };
  if (!isOwnedMediaPath(path, approvedRoots)) {
    return fail(QStringLiteral("Refused to remove a file outside Omakade's media folders."));
  }
  if (!QFile::moveToTrash(path)) {
    return fail(QStringLiteral("Could not move the media file to the trash."));
  }
  return true;
}

} // namespace MediaLibrary
