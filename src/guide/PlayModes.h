#pragma once

#include "guide/PauseSafety.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QUrl>

class QNetworkAccessManager;

// Asks the store a running game came from which modes it has, so a game nobody has matched
// yet, such as a new release, can still be known to be safe to pause. No account is needed,
// and only the store's own id for the game is sent.
class PlayModes final : public QObject {
  Q_OBJECT
public:
  // An empty path uses Omakade's cache folder.
  explicit PlayModes(const QString& cachePath = {}, QNetworkAccessManager* network = nullptr,
                     QObject* parent = nullptr);
  struct Lookup {
    enum class Store { None, Steam, Gog, Xbox, Epic } store = Store::None;
    QString id;
    QString key() const;
    QUrl url() const;
    // What is posted to the store, or empty for a plain request.
    QByteArray body() const;
  };
  static Lookup lookupFor(const QVariantMap& session, const QVariantMap& metadata);
  // The last answer, however old: a store being unreachable must not undo it.
  PauseSafety::PlayMode cached(const Lookup& lookup) const;
  // Asks unless a recent answer is cached. changed() follows a new answer.
  void request(const Lookup& lookup);
signals:
  void changed();
private:
  QJsonObject read() const;
  void save(const QString& key, PauseSafety::PlayMode mode);
  QString m_path;
  QNetworkAccessManager* m_network = nullptr;
  QJsonObject m_cache;
  QHash<QString, qint64> m_retryAfter;
  QSet<QString> m_pending;
};
