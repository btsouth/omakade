#pragma once

#include "library/CachedGameModel.h"
#include "sources/ryujinx/RyujinxScanner.h"

#include <QFutureWatcher>

class RyujinxGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool ryujinxDetected READ ryujinxDetected NOTIFY statusChanged)

public:
  explicit RyujinxGameModel(const QString& omakadeDatabasePath,
                            PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~RyujinxGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool ryujinxDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    RyujinxGameRecord ryujinx;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const RyujinxScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<RyujinxScanResult> m_scanWatcher;
};
