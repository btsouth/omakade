#include "library/CachedGameModel.h"

#include "library/DatabaseTuning.h"
#include "library/GameRoles.h"
#include "sources/retro/RomFolderScanner.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>

namespace GameModelUtils {

QColor accentColorFor(const QString& key, int offset) {
  const QByteArray hash = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256);
  return QColor::fromHsl((static_cast<unsigned char>(hash.at(offset)) * 359) / 255, 115,
                         offset == 0 ? 105 : 72);
}

QString localFileUrl(const QString& path) {
  return path.isEmpty() ? QString{} : QUrl::fromLocalFile(path).toString();
}

QHash<int, QByteArray> roleNamesWithLaunchTarget() {
  auto roles = GameRoles::names();
  roles.insert(GameRoles::LaunchTarget, "launchTarget");
  return roles;
}

QVariant trackedPlaytimeRole(const PlaySessionStore* sessions, const QString& key, int role,
                             qint64 fallbackSeconds, qint64 fallbackLastPlayed,
                             qint64 provenanceFallback) {
  switch (role) {
  case GameRoles::PlaytimeProvenance:
    return PlaySessionStore::provenance(sessions, key, provenanceFallback);
  case GameRoles::PlaytimeSeconds:
    return PlaySessionStore::displayedSeconds(sessions, key, fallbackSeconds);
  case GameRoles::Hours:
    return static_cast<int>(PlaySessionStore::displayedSeconds(sessions, key, fallbackSeconds) /
                            3600);
  case GameRoles::Recent:
    return PlaySessionStore::displayedLastPlayed(sessions, key, fallbackLastPlayed) > 0;
  case GameRoles::LastPlayed:
    return PlaySessionStore::displayedLastPlayed(sessions, key, fallbackLastPlayed);
  default:
    return {};
  }
}

QStringList matchingRomFolders(const QStringList& encoded, const QStringList& systemNames) {
  auto matches = [&systemNames](const QString& candidate) {
    for (const QString& name : systemNames) {
      if (candidate.compare(name, Qt::CaseInsensitive) == 0) {
        return true;
      }
    }
    return false;
  };
  QStringList folders;
  for (const RomFolder& folder : RomFolderScanner::parseEncoded(encoded)) {
    if ((matches(folder.system) || matches(QFileInfo(folder.path).fileName())) &&
        !folders.contains(folder.path)) {
      folders.append(folder.path);
    }
  }
  return folders;
}

} // namespace GameModelUtils

CachedGameModel::CachedGameModel(const QString& connectionPrefix, PlaySessionStore* playSessions,
                                 QObject* parent)
    : QAbstractListModel(parent),
      m_connectionName(
          QStringLiteral("omakade-%1-%2").arg(connectionPrefix).arg(reinterpret_cast<quintptr>(this))),
      m_playSessions(playSessions) {}

CachedGameModel::~CachedGameModel() { closeDatabase(); }

void CachedGameModel::closeDatabase() {
  if (!m_database.isValid()) {
    return;
  }
  m_database.close();
  m_database = {};
  QSqlDatabase::removeDatabase(m_connectionName);
}

QHash<int, QByteArray> CachedGameModel::roleNames() const {
  return GameModelUtils::roleNamesWithLaunchTarget();
}

void CachedGameModel::connectPlaySessions(const QList<int>& roles) {
  if (m_playSessions == nullptr) {
    return;
  }
  connect(m_playSessions, &PlaySessionStore::totalsChanged, this, [this, roles] {
    const int count = rowCount();
    if (count > 0) {
      emit dataChanged(index(0), index(count - 1), roles);
    }
  });
}

bool CachedGameModel::openDatabase(const QString& path, const QString& unavailableStatus) {
  if (path != QStringLiteral(":memory:")) {
    QDir().mkpath(QFileInfo(path).absolutePath());
  }
  m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
  m_database.setDatabaseName(path);
  if (!openTunedDatabase(m_database)) {
    setStatus(unavailableStatus, m_database.lastError().text());
    return false;
  }
  return true;
}

bool CachedGameModel::ensureColumn(const QString& table, const QString& column,
                                   const QString& definition, const QString& errorStatus) {
  QSqlQuery query(m_database);
  bool present = false;
  if (query.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) {
    while (query.next()) {
      present = present || query.value(1).toString() == column;
    }
  }
  if (present) {
    return true;
  }
  if (!query.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3").arg(table, column, definition))) {
    if (!errorStatus.isEmpty()) {
      setStatus(errorStatus, query.lastError().text());
    }
    return false;
  }
  return true;
}

bool CachedGameModel::ensureSourceStateTable(const QString& errorStatus, bool migratePaths,
                                             const QString& migrateErrorStatus) {
  QSqlQuery query(m_database);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS source_state (source TEXT PRIMARY KEY, last_scan INTEGER, "
          "last_error TEXT, paths TEXT NOT NULL DEFAULT '')"))) {
    if (!errorStatus.isEmpty()) {
      setStatus(errorStatus, query.lastError().text());
    }
    return false;
  }
  if (migratePaths) {
    return ensureColumn(QStringLiteral("source_state"), QStringLiteral("paths"),
                        QStringLiteral("TEXT NOT NULL DEFAULT ''"), migrateErrorStatus);
  }
  return true;
}

void CachedGameModel::loadSourceState(const QString& sourceKey, const QString& loadedStatus) {
  QSqlQuery query(m_database);
  query.prepare(
      QStringLiteral("SELECT last_scan, last_error, paths FROM source_state WHERE source = ?"));
  query.addBindValue(sourceKey);
  if (!query.exec() || !query.next()) {
    return;
  }
  m_lastScan = query.value(0).toLongLong();
  m_errorText = query.value(1).toString();
  m_detectedPaths = query.value(2).toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
  m_detected = !m_detectedPaths.isEmpty();
  if (m_lastScan > 0) {
    m_statusText = loadedStatus;
  }
}

bool CachedGameModel::saveSourceState(QSqlQuery& query, const QString& sourceKey,
                                      qint64 scanTimestamp, const QStringList& warnings,
                                      const QStringList& roots, bool nonNullEmptyPaths) {
  query.prepare(QStringLiteral(
      "INSERT INTO source_state(source, last_scan, last_error, paths) VALUES(?, ?, ?, ?) "
      "ON CONFLICT(source) DO UPDATE SET last_scan = excluded.last_scan, "
      "last_error = excluded.last_error, paths = excluded.paths"));
  query.addBindValue(sourceKey);
  query.addBindValue(scanTimestamp);
  query.addBindValue(warnings.join(QLatin1Char('\n')));
  query.addBindValue(nonNullEmptyPaths && roots.isEmpty() ? QStringLiteral("")
                                                          : roots.join(QLatin1Char('\n')));
  return query.exec();
}

bool CachedGameModel::toggleFlag(int row, const QString& table, const QString& idColumn,
                                 const QString& flagColumn, const QString& id, bool& flag,
                                 int role) {
  if (!m_database.isOpen()) {
    return false;
  }
  flag = !flag;
  QSqlQuery query(m_database);
  query.prepare(
      QStringLiteral("UPDATE %1 SET %2 = ? WHERE %3 = ?").arg(table, flagColumn, idColumn));
  query.addBindValue(flag);
  query.addBindValue(id);
  if (!query.exec()) {
    flag = !flag;
    setStatus(m_statusText, query.lastError().text());
    return false;
  }
  emit dataChanged(index(row), index(row), {role});
  return true;
}

bool CachedGameModel::commitScan(const QString& sourceKey, const QString& table,
                                 const QString& interruptedStatus,
                                 const QString& updateErrorStatus, bool incomplete,
                                 const QStringList& roots, const QStringList& warnings,
                                 const std::function<bool(QSqlQuery&)>& writeRows,
                                 const std::function<void()>& afterCommit,
                                 std::optional<bool> detectedOverride, bool nonNullEmptyPaths) {
  m_detected = detectedOverride.value_or(!roots.isEmpty());
  if (incomplete || (roots.isEmpty() && rowCount() > 0)) {
    setStatus(interruptedStatus, warnings.join(QLatin1Char('\n')));
    return false;
  }
  if (!m_database.transaction()) {
    setStatus(updateErrorStatus, m_database.lastError().text());
    return false;
  }
  const qint64 scanTimestamp = QDateTime::currentSecsSinceEpoch();
  QSqlQuery query(m_database);
  bool okay = query.exec(QStringLiteral("UPDATE %1 SET observed_at = 0").arg(table));
  if (okay) {
    okay = writeRows(query);
  }
  okay = okay && saveSourceState(query, sourceKey, scanTimestamp, warnings, roots,
                                 nonNullEmptyPaths);
  if (!okay || !m_database.commit()) {
    m_database.rollback();
    setStatus(updateErrorStatus, query.lastError().text());
    return false;
  }
  if (afterCommit) {
    afterCommit();
  }
  m_detectedPaths = roots;
  m_lastScan = scanTimestamp;
  return true;
}

void CachedGameModel::setStatus(const QString& status, const QString& error) {
  m_statusText = status;
  m_errorText = error;
  emit statusChanged();
}
