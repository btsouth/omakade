#pragma once

#include "library/CachedGameModel.h"
#include "sources/xodus/XodusScanner.h"

#include <QFutureWatcher>
#include <QHash>
#include <QNetworkAccessManager>
#include <QQueue>
#include <QSet>

class AppSettings;
class QNetworkReply;

class XodusGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool xodusDetected READ xodusDetected NOTIFY statusChanged)

public:
  // Play time comes from the sessions Omakade records, under each game's install folder.
  explicit XodusGameModel(const QString& omakadeDatabasePath, AppSettings* settings = nullptr,
                          PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~XodusGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool xodusDetected() const { return m_detected; }
  [[nodiscard]] static QString artworkCacheRoot();

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  // Takes the achievement count XodusAchievementsService cached under key.
  void reloadAchievementSummary(const QString& key);
  void refreshFromRoots(const QStringList& roots, const QString& artworkCache = {});
  // Tests turn artwork requests off so a scan never reaches the network.
  void setArtworkDownloadsEnabled(bool enabled) { m_downloadArtwork = enabled; }

private:
  struct Game {
    XodusGameRecord xodus;
    // From the store catalog: a portrait poster for the cover and a wide hero.
    QString posterPath;
    QString heroPath;
    bool favorite = false;
    bool hidden = false;
    int achievementsUnlocked = 0;
    int achievementsTotal = 0;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const XodusScanResult& result);
  struct ArtRequest {
    QString gameId;
    QUrl url;
    bool hero = false;
  };
  void requestMissingArtwork();
  void requestCatalog(const QStringList& storeIds);
  void queueArtwork(const QString& gameId, const QUrl& url, bool hero);
  void startNextArtworkDownloads();
  void downloadArtwork(const ArtRequest& request);
  void applyArtwork(const QString& gameId, const QString& path, bool hero);
  void pruneArtworkCache();
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  AppSettings* m_settings = nullptr;
  QVector<Game> m_games;
  QFutureWatcher<XodusScanResult> m_scanWatcher;
  QNetworkAccessManager m_network;
  QQueue<ArtRequest> m_artQueue;
  QHash<QNetworkReply*, QByteArray> m_artBuffers;
  QSet<QString> m_pendingArt;
  QSet<QString> m_failedArt;
  QSet<QString> m_catalogAsked;
  int m_activeArtDownloads = 0;
  bool m_downloadArtwork = true;
};
