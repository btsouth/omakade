#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

// Background, strictly bounded disk-usage measurement for installed games.
// Uses exact Steam appmanifest SizeOnDisk when present, single stat() for ROMs/binaries,
// and a depth-, count-, and time-bounded lstat walk with symlink-loop and hardlink guards
// for launcher directories. Returns -1 (unknown) instead of stalling or guessing.
class DiskUsageScanner final : public QObject {
  Q_OBJECT
  Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
  struct Request {
    QString key;
    QString source;
    QString appId;
    QString installPath;
    QString launchTarget;
  };

  struct Limits {
    int maxDepth = 12;
    int maxFilesPerGame = 50000;
    qint64 perGameBudgetMs = 800;
    qint64 totalPassBudgetMs = 6000;
  };

  struct Measurement {
    qint64 bytes = -1;
    bool timedOut = false;
    bool refused = false;
    qint64 stampMsec = 0;
  };

  explicit DiskUsageScanner(QObject* parent = nullptr);
  ~DiskUsageScanner() override;

  static bool isSafeMeasureRoot(const QString& path);
  static qint64 steamSizeOnDisk(const QString& appId, const QString& installPath);
  static Measurement measureEntry(const Request& request);
  static Measurement measureEntry(const Request& request, const Limits& limits);
  static QString formatSize(qint64 bytes);
  static QString folderTargetFor(const QString& path);

  [[nodiscard]] int revision() const { return m_revision; }
  [[nodiscard]] qint64 bytesFor(const QString& key) const;
  [[nodiscard]] bool hasMeasurement(const QString& key) const;
  [[nodiscard]] bool scanning() const { return m_running; }

  void request(const QVector<Request>& requests);
  void invalidate();
  void invalidateKey(const QString& key);
  void invalidateUnderPath(const QString& path);

  Q_INVOKABLE bool openInstallFolder(const QString& path) const;
  Q_INVOKABLE QString format(qint64 bytes) const { return formatSize(bytes); }

signals:
  void sizesUpdated(const QStringList& keys);
  void changed();

private:
  struct CacheEntry {
    qint64 bytes = -1;
    qint64 stampMsec = 0;
    QString path;
  };
  struct BatchResult {
    quint64 generation = 0;
    QVector<QPair<QString, CacheEntry>> entries;
    QVector<Request> remaining;
  };

  void startNextBatch();

  QHash<QString, CacheEntry> m_cache;
  QHash<QString, Request> m_pending;
  QFutureWatcher<BatchResult> m_watcher;
  quint64 m_generation = 0;
  int m_revision = 0;
  bool m_running = false;
};
