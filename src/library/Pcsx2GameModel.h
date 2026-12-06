#pragma once

#include "library/CachedGameModel.h"
#include "sources/pcsx2/Pcsx2Scanner.h"

#include <QFutureWatcher>

class Pcsx2GameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool pcsx2Detected READ pcsx2Detected NOTIFY statusChanged)

public:
  explicit Pcsx2GameModel(const QString& omakadeDatabasePath,
                          PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~Pcsx2GameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool pcsx2Detected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    Pcsx2GameRecord pcsx2;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const Pcsx2ScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<Pcsx2ScanResult> m_scanWatcher;
};
