#pragma once

#include "library/CachedGameModel.h"
#include "sources/LauncherGame.h"

#include <QFutureWatcher>

#include <functional>

// Games a source starts with a command it found: Kyty games and installed native ports. The
// last scan is cached, so the library shows them before the next scan finishes.
class LauncherGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool detected READ detected NOTIFY statusChanged)
  Q_PROPERTY(int count READ count NOTIFY statusChanged)

public:
  struct Definition {
    // The library source name, such as "Kyty".
    QString source;
    // A short key for the cache table and source state, such as "kyty".
    QString key;
    QString description;
    std::function<LauncherScanResult()> scan;
  };

  LauncherGameModel(Definition definition, const QString& omakadeDatabasePath,
                    PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~LauncherGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool detected() const { return m_detected; }
  [[nodiscard]] int count() const { return static_cast<int>(m_games.size()); }
  [[nodiscard]] const QString& source() const { return m_definition.source; }
  // The game ids of the current library, such as the installed port ids.
  [[nodiscard]] QStringList gameIds() const;

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void applyScan(const LauncherScanResult& result);
  // The launch target a game carries, for a source that starts its games its own way rather
  // than with the command the scan found.
  void setLaunchTarget(std::function<QString(const LauncherGameRecord&)> target) {
    m_launchTarget = std::move(target);
  }

  // Achievement counts a service caches in `achievement_summary` under `source`, at the key
  // `key` gives each game, shown on the game's card.
  void setAchievementSummaries(QString source, std::function<QString(const LauncherGameRecord&)> key);
  // Reads the count cached under key again, or every count when key is empty.
  void reloadAchievementSummary(const QString& key = {});

  // The launch target a game carries, in the manual game format GameLauncher validates.
  [[nodiscard]] static QString launchTarget(const LauncherGameRecord& game);

private:
  struct Game {
    LauncherGameRecord record;
    bool favorite = false;
    bool hidden = false;
    int achievementsUnlocked = 0;
    int achievementsTotal = 0;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  [[nodiscard]] QHash<QString, QPair<int, int>> achievementSummaries(const QString& key) const;
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;
  [[nodiscard]] QString table() const { return m_definition.key + QStringLiteral("_games"); }

  Definition m_definition;
  std::function<QString(const LauncherGameRecord&)> m_launchTarget;
  QString m_achievementSource;
  std::function<QString(const LauncherGameRecord&)> m_achievementKey;
  QVector<Game> m_games;
  QFutureWatcher<LauncherScanResult> m_scanWatcher;
};
