#pragma once

#include "library/CachedGameModel.h"
#include "sources/lutris/LutrisScanner.h"

#include <QFutureWatcher>

class LutrisGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool lutrisDetected READ lutrisDetected NOTIFY statusChanged)

public:
  explicit LutrisGameModel(const QString& omakadeDatabasePath, QObject* parent = nullptr);
  ~LutrisGameModel() override;

  void setPlaySessions(PlaySessionStore* playSessions);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] bool lutrisDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromDatabases(const QStringList& paths);

private:
  struct Game {
    LutrisGameRecord lutris;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const LutrisScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<LutrisScanResult> m_scanWatcher;
};
