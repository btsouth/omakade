#pragma once

#include "tracking/PlaySessionStore.h"

#include <QAbstractListModel>
#include <QColor>
#include <QSqlDatabase>
#include <QStringList>

#include <functional>
#include <optional>

class QSqlQuery;

namespace GameModelUtils {
[[nodiscard]] QColor accentColorFor(const QString& key, int offset);
[[nodiscard]] QString localFileUrl(const QString& path);
[[nodiscard]] QHash<int, QByteArray> roleNamesWithLaunchTarget();
[[nodiscard]] QVariant trackedPlaytimeRole(const PlaySessionStore* sessions, const QString& key,
                                           int role, qint64 fallbackSeconds = 0,
                                           qint64 fallbackLastPlayed = 0,
                                           qint64 provenanceFallback = -1);
[[nodiscard]] QStringList matchingRomFolders(const QStringList& encoded,
                                             const QStringList& systemNames);
} // namespace GameModelUtils

// Common SQLite cache, source_state persistence, status reporting, flag toggling, and playtime
// refresh wiring shared by the per-source library models.
class CachedGameModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(bool scanning READ scanning NOTIFY statusChanged)
  Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
  Q_PROPERTY(QString errorText READ errorText NOTIFY statusChanged)
  Q_PROPERTY(QStringList detectedPaths READ detectedPaths NOTIFY statusChanged)
  Q_PROPERTY(qint64 lastScan READ lastScan NOTIFY statusChanged)

public:
  ~CachedGameModel() override;

  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] bool scanning() const { return m_scanning; }
  [[nodiscard]] QString statusText() const { return m_statusText; }
  [[nodiscard]] QString errorText() const { return m_errorText; }
  [[nodiscard]] QStringList detectedPaths() const { return m_detectedPaths; }
  [[nodiscard]] qint64 lastScan() const { return m_lastScan; }

signals:
  void statusChanged();

protected:
  explicit CachedGameModel(const QString& connectionPrefix,
                           PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);

  void closeDatabase();
  void connectPlaySessions(const QList<int>& roles);
  bool openDatabase(const QString& path, const QString& unavailableStatus);
  bool ensureColumn(const QString& table, const QString& column, const QString& definition,
                    const QString& errorStatus = {});
  bool ensureSourceStateTable(const QString& errorStatus = {}, bool migratePaths = false,
                              const QString& migrateErrorStatus = {});
  void loadSourceState(const QString& sourceKey, const QString& loadedStatus);
  bool saveSourceState(QSqlQuery& query, const QString& sourceKey, qint64 scanTimestamp,
                       const QStringList& warnings, const QStringList& roots,
                       bool nonNullEmptyPaths = true);
  bool toggleFlag(int row, const QString& table, const QString& idColumn,
                  const QString& flagColumn, const QString& id, bool& flag, int role);
  bool commitScan(const QString& sourceKey, const QString& table, const QString& interruptedStatus,
                  const QString& updateErrorStatus, bool incomplete, const QStringList& roots,
                  const QStringList& warnings, const std::function<bool(QSqlQuery&)>& writeRows,
                  const std::function<void()>& afterCommit,
                  std::optional<bool> detectedOverride = std::nullopt,
                  bool nonNullEmptyPaths = true);
  void setStatus(const QString& status, const QString& error = {});

  QSqlDatabase m_database;
  QString m_connectionName;
  PlaySessionStore* m_playSessions = nullptr;
  bool m_scanning = false;
  bool m_detected = false;
  QString m_statusText;
  QString m_errorText;
  QStringList m_detectedPaths;
  qint64 m_lastScan = 0;
};
