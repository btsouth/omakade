#pragma once

#include "library/CachedGameModel.h"
#include "sources/dolphin/DolphinScanner.h"

#include <QFutureWatcher>
#include <QHash>
#include <QNetworkAccessManager>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include <functional>

class DolphinGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool dolphinDetected READ dolphinDetected NOTIFY statusChanged)

public:
  explicit DolphinGameModel(const QString& omakadeDatabasePath,
                            PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~DolphinGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool dolphinDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  Q_INVOKABLE void requestCover(const QString& appId);
  void refreshFromRoots(const QStringList& roots, const QStringList& folders = {});
  [[nodiscard]] static QString gameTdbCoverUrl(const QString& discId);
  [[nodiscard]] static QString coverCachePath(const QString& discId);
  // Downloads one cover into cachePath. The body is capped while it arrives and must decode as a
  // cover-sized PNG before anything is written. done(true) once the file is saved; done is not
  // called if context goes away first.
  static constexpr qint64 kMaximumCoverBytes = 8 * 1024 * 1024;
  static void fetchCover(QNetworkAccessManager* network, const QUrl& url, const QString& cachePath,
                         QObject* context, std::function<void(bool saved)> done);

private:
  struct Game {
    DolphinGameRecord dolphin;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const DolphinScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;
  void applyCover(const QString& gameId, const QString& path);
  // Cover paths are written to the database in one batch shortly after they arrive.
  void flushCoverWrites();

  QVector<Game> m_games;
  QHash<QString, QString> m_pendingCoverWrites;
  QTimer m_coverWriteTimer;
  QNetworkAccessManager m_network;
  QSet<QString> m_pendingCovers;
  QSet<QString> m_failedCovers;
  QFutureWatcher<DolphinScanResult> m_scanWatcher;
};
