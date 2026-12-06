#pragma once

#include "library/CachedGameModel.h"
#include "sources/cemu/CemuScanner.h"

#include <QFutureWatcher>

class CemuGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool cemuDetected READ cemuDetected NOTIFY statusChanged)

public:
  explicit CemuGameModel(const QString& omakadeDatabasePath,
                         PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~CemuGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool cemuDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    CemuGameRecord cemu;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const CemuScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<CemuScanResult> m_scanWatcher;
};
