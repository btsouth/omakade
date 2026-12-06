#pragma once

#include "library/CachedGameModel.h"
#include "sources/shadps4/Shadps4Scanner.h"

#include <QFutureWatcher>

class Shadps4GameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool shadps4Detected READ shadps4Detected NOTIFY statusChanged)

public:
  explicit Shadps4GameModel(const QString& omakadeDatabasePath,
                            PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~Shadps4GameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool shadps4Detected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    Shadps4GameRecord shadps4;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const Shadps4ScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<Shadps4ScanResult> m_scanWatcher;
};
