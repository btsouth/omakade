#pragma once

#include "library/CachedGameModel.h"
#include "sources/faugus/FaugusScanner.h"

#include <QFutureWatcher>

class FaugusGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool faugusDetected READ faugusDetected NOTIFY statusChanged)

public:
  explicit FaugusGameModel(const QString& omakadeDatabasePath, QObject* parent = nullptr);
  ~FaugusGameModel() override;

  void setPlaySessions(PlaySessionStore* playSessions);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] bool faugusDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    FaugusGameRecord faugus;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const FaugusScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<FaugusScanResult> m_scanWatcher;
};
