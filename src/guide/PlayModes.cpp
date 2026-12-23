#include "guide/PlayModes.h"
#include "tracking/EpicGames.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrlQuery>
#include <algorithm>

namespace {
using PauseSafety::PlayMode;
constexpr qint64 kDay = 86400;
// GOG's answer includes its whole page text.
constexpr qint64 kMaxResponse = 2 * 1024 * 1024;
constexpr int kMaxEntries = 5000;
// Raise this when PauseSafety reads a store's answer differently, so saved ones are asked for again.
constexpr int kRules = 2;

// Epic reports its own failures, such as a timeout, inside a successful reply. Not listing
// the game is an answer.
bool failed(const QJsonObject& reply, PlayModes::Lookup::Store store) {
  if (store != PlayModes::Lookup::Store::Epic) return false;
  const auto errors = reply.value(QLatin1String("errors")).toArray();
  return std::any_of(errors.begin(), errors.end(), [](const QJsonValue& error) {
    return error.toObject().value(QLatin1String("status")).toInt() != 404;
  });
}
} // namespace

PlayModes::PlayModes(const QString& cachePath, QNetworkAccessManager* network, QObject* parent)
    : QObject(parent),
      m_path(cachePath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
                       QStringLiteral("/omakade/play-modes.json")
                 : cachePath),
      m_network(network ? network : new QNetworkAccessManager(this)), m_cache(read()) {}

QString PlayModes::Lookup::key() const {
  switch (store) {
  case Store::Steam: return QStringLiteral("steam:") + id;
  case Store::Gog: return QStringLiteral("gog:") + id;
  case Store::Xbox: return QStringLiteral("xbox:") + id;
  case Store::Epic: return QStringLiteral("epic:") + id;
  case Store::None: break;
  }
  return {};
}

QUrl PlayModes::Lookup::url() const {
  switch (store) {
  case Store::Steam:
    return QUrl(QStringLiteral("https://store.steampowered.com/api/appdetails?appids=%1&filters=categories,genres&l=english").arg(id));
  case Store::Gog: return QUrl(QStringLiteral("https://api.gog.com/v2/games/%1?locale=en-US").arg(id));
  case Store::Xbox:
    return QUrl(QStringLiteral("https://displaycatalog.mp.microsoft.com/v7.0/products?bigIds=%1&market=US&languages=en-US").arg(id));
  case Store::Epic: return QUrl(QStringLiteral("https://store.epicgames.com/graphql"));
  case Store::None: break;
  }
  return {};
}

QByteArray PlayModes::Lookup::body() const {
  if (store != Store::Epic) return {};
  return QJsonDocument(QJsonObject{
      {"query", "query($ns:String!){Catalog{catalogOffers(namespace:$ns,locale:\"en-US\",params:{count:999})"
                "{paging{total} elements{offerType tags{name groupName}}}}}"},
      {"variables", QJsonObject{{"ns", id}}}}).toJson(QJsonDocument::Compact);
}

PlayModes::Lookup PlayModes::lookupFor(const QVariantMap& session, const QVariantMap& metadata) {
  static const QRegularExpression number(QStringLiteral("^[1-9][0-9]{0,19}$"));
  static const QRegularExpression product(QStringLiteral("^[A-Za-z0-9]{12}$"));
  const QString source = session.value(QStringLiteral("source")).toString();
  const QString runner = metadata.value(QStringLiteral("runner"), session.value(QStringLiteral("runner"))).toString();
  QString id = metadata.value(QStringLiteral("appId"), session.value(QStringLiteral("appId"))).toString();
  if (source == QLatin1String("Steam")) {
    if (id.isEmpty()) id = session.value(QStringLiteral("path")).toString();
    // Steam's own ids are 32-bit; a longer one is a shortcut the user added.
    bool valid = false;
    if (number.match(id).hasMatch() && id.toUInt(&valid) > 0 && valid) return {Lookup::Store::Steam, id};
  } else if ((source == QLatin1String("GOG") ||
              (source == QLatin1String("Heroic") && runner == QLatin1String("gog"))) &&
             number.match(id).hasMatch()) {
    return {Lookup::Store::Gog, id};
  } else if (source == QLatin1String("Xodus Nexus")) {
    const QString store = metadata.value(QStringLiteral("storeId")).toString();
    if (product.match(store).hasMatch()) return {Lookup::Store::Xbox, store.toUpper()};
  } else if (source == EpicGames::kSource ||
             (source == QLatin1String("Heroic") && runner == QLatin1String("legendary"))) {
    const QString nameSpace = metadata.value(QStringLiteral("epicNamespace")).toString();
    if (EpicGames::validId(nameSpace)) return {Lookup::Store::Epic, nameSpace};
  }
  return {};
}

QJsonObject PlayModes::read() const {
  QFile file(m_path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxResponse) return {};
  return QJsonDocument::fromJson(file.readAll()).object();
}

PlayMode PlayModes::cached(const Lookup& lookup) const {
  const QString mode = m_cache.value(lookup.key()).toObject().value(QLatin1String("mode")).toString();
  return mode == QLatin1String("single")  ? PlayMode::SinglePlayer
         : mode == QLatin1String("multi") ? PlayMode::Multiplayer
                                          : PlayMode::Unknown;
}

void PlayModes::save(const QString& key, PlayMode mode) {
  // Omakade and its background service share the file.
  const auto disk = read();
  for (auto it = disk.begin(); it != disk.end(); ++it)
    if (!m_cache.contains(it.key())) m_cache.insert(it.key(), it.value());
  if (m_cache.size() >= kMaxEntries) m_cache = {};
  m_cache.insert(key, QJsonObject{{"mode", mode == PlayMode::SinglePlayer  ? "single"
                                           : mode == PlayMode::Multiplayer ? "multi"
                                                                           : "unknown"},
                                  {"rules", kRules},
                                  {"fetched", QDateTime::currentSecsSinceEpoch()}});
  QDir().mkpath(QFileInfo(m_path).absolutePath());
  QSaveFile file(m_path);
  if (!file.open(QIODevice::WriteOnly)) return;
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  file.write(QJsonDocument(m_cache).toJson(QJsonDocument::Compact));
  file.commit();
}

void PlayModes::request(const Lookup& lookup) {
  const QString key = lookup.key();
  if (key.isEmpty() || m_pending.contains(key)) return;
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  if (m_retryAfter.value(key) > now) return;
  const auto entry = m_cache.value(key).toObject();
  const qint64 age = now - entry.value(QLatin1String("fetched")).toInteger();
  // Games gain multiplayer in updates, so even a known answer is asked for again.
  // An answer read by older rules stands until the new one arrives.
  if (entry.value(QLatin1String("rules")).toInt() == kRules && age >= 0 && age < (cached(lookup) == PlayMode::Unknown ? kDay : 7 * kDay)) return;
  m_pending.insert(key);
  QNetworkRequest request(lookup.url());
  request.setRawHeader("User-Agent", "Omakade/" OMAKADE_VERSION);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setTransferTimeout(15000);
  const QByteArray question = lookup.body();
  if (!question.isEmpty()) request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  auto* reply = question.isEmpty() ? m_network->get(request) : m_network->post(request, question);
  reply->setReadBufferSize(kMaxResponse + 1);
  connect(reply, &QNetworkReply::readyRead, this, [reply] {
    if (reply->bytesAvailable() > kMaxResponse) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, lookup, key] {
    m_pending.remove(key);
    const auto body = reply->error() == QNetworkReply::NoError &&
                              reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
                          ? reply->read(kMaxResponse + 1) : QByteArray{};
    reply->deleteLater();
    const auto answer = QJsonDocument::fromJson(body);
    if (!answer.isObject() || failed(answer.object(), lookup.store)) {
      m_retryAfter.insert(key, QDateTime::currentSecsSinceEpoch() + 600);
      return;
    }
    const auto mode = lookup.store == Lookup::Store::Steam ? PauseSafety::fromSteam(body, lookup.id)
                      : lookup.store == Lookup::Store::Gog ? PauseSafety::fromGog(body)
                      : lookup.store == Lookup::Store::Epic ? PauseSafety::fromEpic(body)
                                                           : PauseSafety::fromXbox(body, lookup.id);
    // A store that stops listing a game says nothing new about it.
    save(key, mode == PlayMode::Unknown ? cached(lookup) : mode);
    emit changed();
  });
}
