#pragma once

#include "library/CachedGameModel.h"
#include "sources/lichii/LichiiScanner.h"

#include <QFutureWatcher>

class LichiiGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool lichiiDetected READ lichiiDetected NOTIFY statusChanged)

public:
  explicit LichiiGameModel(const QString& omakadeDatabasePath,
                           PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~LichiiGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool lichiiDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromInstalls(const QVector<LichiiInstall>& installs);

private:
  struct Game {
    LichiiGameRecord lichii;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const LichiiScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<LichiiScanResult> m_scanWatcher;
};
