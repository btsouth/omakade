#pragma once

#include "library/CachedGameModel.h"
#include "sources/xenia/XeniaScanner.h"

#include <QFutureWatcher>

class XeniaGameModel final : public CachedGameModel {
  Q_OBJECT
  Q_PROPERTY(bool xeniaDetected READ xeniaDetected NOTIFY statusChanged)

public:
  explicit XeniaGameModel(const QString& omakadeDatabasePath,
                          PlaySessionStore* playSessions = nullptr, QObject* parent = nullptr);
  ~XeniaGameModel() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] bool xeniaDetected() const { return m_detected; }

  Q_INVOKABLE void toggleFavorite(int row);
  Q_INVOKABLE void toggleHidden(int row);
  Q_INVOKABLE void refresh();
  void refreshFromRoots(const QStringList& roots);

private:
  struct Game {
    XeniaGameRecord xenia;
    bool favorite = false;
    bool hidden = false;
    QColor accentStart;
    QColor accentEnd;
  };

  bool ensureSchema();
  void loadDatabase();
  void applyScan(const XeniaScanResult& result);
  [[nodiscard]] QVariant valueForRole(const Game& game, int role) const;

  QVector<Game> m_games;
  QFutureWatcher<XeniaScanResult> m_scanWatcher;
};
