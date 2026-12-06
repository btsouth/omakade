#pragma once

#include "library/CachedGameModel.h"
#include "sources/melonds/MelondsScanner.h"

#include <QFutureWatcher>

class MelondsGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool melondsDetected READ melondsDetected NOTIFY statusChanged)

public:
  explicit MelondsGameModel(const QString& omakadeDatabasePath,
                            PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~MelondsGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool melondsDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void setConfiguredRomFolders(const QStringList& encoded);
  void refreshFromFolders(const QStringList& folders);

  [[nodiscard]] static QStringList dsFolders(const QStringList& encoded);

private:
  struct Game {
    MelondsGameRecord melonds;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const MelondsScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<MelondsScanResult> m_scanWatcher;
  QStringList m_configuredFolders;
};
