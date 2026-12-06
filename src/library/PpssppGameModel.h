#pragma once

#include "library/CachedGameModel.h"
#include "sources/ppsspp/PpssppScanner.h"

#include <QFutureWatcher>

class PpssppGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool ppssppDetected READ ppssppDetected NOTIFY statusChanged)

public:
  explicit PpssppGameModel(const QString& omakadeDatabasePath,
                           PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~PpssppGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool ppssppDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void setConfiguredRomFolders(const QStringList& encoded);
  void refreshFromRoots(const QStringList& roots, const QStringList& userRoots = {});

  [[nodiscard]] static QStringList pspFolders(const QStringList& encoded);

private:
  struct Game {
    PspGameRecord psp;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const PspScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<PspScanResult> m_scanWatcher;
  QStringList m_configuredFolders;
};
