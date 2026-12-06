#pragma once

#include "library/CachedGameModel.h"
#include "sources/rpcs3/Rpcs3Scanner.h"

#include <QFutureWatcher>

class Rpcs3GameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool rpcs3Detected READ rpcs3Detected NOTIFY statusChanged)

public:
  explicit Rpcs3GameModel(const QString& omakadeDatabasePath,
                          PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~Rpcs3GameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool rpcs3Detected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void setConfiguredRomFolders(const QStringList& encoded);
  void refreshFromRoots(const QStringList& roots, const QStringList& userRoots = {});

  [[nodiscard]] static QStringList ps3Folders(const QStringList& encoded);

private:
  struct Game {
    Rpcs3GameRecord rpcs3;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const Rpcs3ScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<Rpcs3ScanResult> m_scanWatcher;
  QStringList m_configuredFolders;
};
