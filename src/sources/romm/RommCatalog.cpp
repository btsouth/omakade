#include "sources/romm/RommCatalog.h"
#include "tracking/PrivateStorage.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrlQuery>
#include <QUuid>

#include <utility>

namespace {
constexpr qsizetype maxPageBytes = 16 * 1024 * 1024;
// Each page stays memory-bounded, but a legitimate full catalog can exceed the old
// 64 MiB total. Keep the refresh cap generous while still rejecting runaway downloads.
constexpr qsizetype maxRefreshBytes = 128 * 1024 * 1024;
bool sameOrigin(const QUrl& a, const QUrl& b) {
  return a.scheme() == b.scheme() && a.host() == b.host() &&
         a.port(a.scheme() == "https" ? 443 : 80) == b.port(b.scheme() == "https" ? 443 : 80) &&
         b.userInfo().isEmpty() && !b.hasFragment();
}
QUrl pageUrl(QUrl server, int offset) {
  server.setPath(server.path() + "/api/roms");
  QUrlQuery query;
  query.addQueryItem("limit", "100");
  query.addQueryItem("offset", QString::number(offset));
  query.addQueryItem("order_by", "id");
  query.addQueryItem("order_dir", "asc");
  // RomM repeats the full result-set indexes and filter facets on every page by default.
  // This client never reads them and they dominate large-library responses, so ask for the
  // plain items envelope. with_files is already false, requested explicitly for stability.
  query.addQueryItem("with_char_index", "false");
  query.addQueryItem("with_filter_values", "false");
  query.addQueryItem("with_rom_id_index", "false");
  query.addQueryItem("with_files", "false");
  server.setQuery(query);
  return server;
}
bool localHost(QString host) {
  host = host.toLower();
  // A trailing dot marks an absolute DNS name, so "com." is never a local search-domain name.
  const bool absolute = host.endsWith('.');
  if (absolute)
    host.chop(1);
  QHostAddress address;
  if (address.setAddress(host))
    return address.isLoopback() || address.isPrivateUse() || address.isLinkLocal() ||
           address.isInSubnet(QHostAddress("100.64.0.0"), 10);
  if (host.isEmpty())
    return false;
  if (!host.contains('.'))
    return !absolute || host == "localhost";
  for (const auto* suffix : {".localhost", ".local", ".lan", ".home.arpa", ".internal"})
    if (host.endsWith(QLatin1String(suffix)))
      return true;
  return host == "localhost";
}
} // namespace

RommCatalog::Transport RommCatalog::transport(const QUrl& server) {
  const auto url = serverUrl(server);
  if (url.isEmpty())
    return Transport::Invalid;
  if (url.scheme() == "https")
    return Transport::Https;
  return localHost(url.host()) ? Transport::LocalHttp : Transport::PublicHttp;
}
QUrl RommCatalog::serverUrl(const QUrl& input) {
  if (!input.isValid() || (input.scheme() != "https" && input.scheme() != "http") ||
      input.host().isEmpty() || !input.userInfo().isEmpty() || input.hasQuery() ||
      input.hasFragment())
    return {};
  QUrl url = input.adjusted(QUrl::NormalizePathSegments | QUrl::StripTrailingSlash);
  if (url.path() == "/")
    url.setPath({});
  return url;
}
bool RommCatalog::validToken(const QByteArray& token) {
  static const QRegularExpression pattern("^rmm_[a-fA-F0-9]{64}$");
  return token.size() == 68 && pattern.match(QString::fromLatin1(token)).hasMatch();
}
QString RommCatalog::cacheKey(const QUrl& server, const QString& root) {
  return QString::fromLatin1(QCryptographicHash::hash(server.toEncoded() + '\n' + root.toUtf8(),
                                                      QCryptographicHash::Sha256)
                                 .toHex());
}
RommCatalog::RommCatalog(const QString& path, QObject* parent, QNetworkAccessManager* network)
    : QObject(parent), m_connection("romm-" + QUuid::createUuid().toString()),
      m_network(network ? network : new QNetworkAccessManager(this)) {
  m_database = QSqlDatabase::addDatabase("QSQLITE", m_connection);
  m_database.setDatabaseName(path);
  m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1000");
  if (m_database.open()) {
    PrivateStorage::restrictDatabase(path);
    QSqlQuery query(m_database);
    m_valid = query.exec("CREATE TABLE IF NOT EXISTS romm_catalog (scope TEXT NOT NULL, "
                         "id TEXT NOT NULL, record BLOB NOT NULL, PRIMARY KEY(scope,id))");
  }
  m_timeout.setSingleShot(true);
  m_timeout.setInterval(120000);
  connect(&m_timeout, &QTimer::timeout, this,
          [this] { complete("RomM refresh timed out. Previous catalog kept."); });
}
RommCatalog::~RommCatalog() {
  if (m_reply) {
    disconnect(m_reply, nullptr, this, nullptr);
    m_reply->abort();
    m_reply->deleteLater();
  }
  m_database.close();
  m_database = {};
  QSqlDatabase::removeDatabase(m_connection);
}
bool RommCatalog::refresh(const QUrl& server, const QString& root, const QByteArray& token,
                          bool allowPublicHttp) {
  if (m_busy)
    return false;
  m_server = serverUrl(server);
  if (transport(m_server) == Transport::PublicHttp && !allowPublicHttp) {
    emit finished(false, "RomM uses plain HTTP outside the local network. Confirm it in "
                         "Settings before the token is sent.");
    return false;
  }
  m_root = QFileInfo(root).canonicalFilePath();
  if (!m_valid || m_server.isEmpty() || !QFileInfo(m_root).isDir() || !validToken(token)) {
    emit finished(false,
                  "Check the RomM server, mounted library, token, and local catalog storage.");
    return false;
  }
  m_token = token;
  m_games.clear();
  m_ids.clear();
  m_bytes = 0;
  m_offset = 0;
  m_pages = 0;
  m_total = -1;
  m_redirects = 0;
  m_busy = true;
  m_timeout.start();
  request(pageUrl(m_server, 0));
  return true;
}
void RommCatalog::cancel() {
  if (m_busy)
    complete("RomM refresh canceled. Previous catalog kept.");
}
void RommCatalog::complete(const QString& error) {
  if (!m_busy)
    return;
  m_busy = false;
  m_timeout.stop();
  if (m_reply) {
    auto* reply = m_reply.data();
    m_reply = nullptr;
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
  }
  m_token.clear();
  m_body.clear();
  m_games.clear();
  m_ids.clear();
  emit finished(error.isEmpty(), error.isEmpty() ? "RomM catalog refreshed." : error);
}
void RommCatalog::request(const QUrl& url) {
  m_body.clear();
  QNetworkRequest httpRequest(url);
  httpRequest.setRawHeader("Authorization", "Bearer " + m_token);
  httpRequest.setRawHeader("Accept", "application/json");
  httpRequest.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                           QNetworkRequest::ManualRedirectPolicy);
  httpRequest.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  httpRequest.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  httpRequest.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
  httpRequest.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                           QNetworkRequest::AlwaysNetwork);
  httpRequest.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
  httpRequest.setTransferTimeout(15000);
  auto* reply = m_network->get(httpRequest);
  m_reply = reply;
  reply->setReadBufferSize(maxPageBytes + 1);
  const auto read = [this, reply] {
    if (!m_busy || m_reply != reply)
      return;
    const auto bytes = reply->read(maxPageBytes + 1 - m_body.size());
    m_body += bytes;
    m_bytes += bytes.size();
    if (m_body.size() > maxPageBytes || m_bytes > maxRefreshBytes)
      complete("RomM response exceeded the size limit. Previous catalog kept.");
  };
  connect(reply, &QIODevice::readyRead, this, read);
  connect(reply, &QNetworkReply::finished, this, [this, reply, read] {
    if (!m_busy || m_reply != reply)
      return;
    read();
    if (!m_busy || m_reply != reply)
      return;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (status >= 300 && status < 400 && !redirect.isEmpty()) {
      const auto target = reply->url().resolved(redirect);
      if (!target.isValid() || !sameOrigin(m_server, target) || ++m_redirects > 3) {
        complete("RomM returned an unsafe or repeated redirect. Previous catalog kept.");
        return;
      }
      disconnect(reply, nullptr, this, nullptr);
      reply->deleteLater();
      m_reply = nullptr;
      request(target);
      return;
    }
    if (status != 200 || reply->error() != QNetworkReply::NoError) {
      complete(status == 401 || status == 403 ? "RomM authentication failed. Check the token and "
                                                "roms.read scope. Previous catalog kept."
                                              : "RomM request failed. Previous catalog kept.");
      return;
    }
    const auto object = QJsonDocument::fromJson(m_body).object();
    const auto items = object.value("items").toArray();
    const auto page = RommScanner::parsePage(m_body, m_root);
    const auto total = object.value("total");
    if (!page.complete || !object.value("offset").isDouble() ||
        object.value("offset").toInt(-1) != m_offset || ++m_pages > 1000 ||
        (total.isDouble() && m_total >= 0 && total.toInt() != m_total) ||
        (page.hasMore && page.nextOffset <= m_offset)) {
      complete("RomM returned an incomplete or changing catalog. Previous catalog kept.");
      return;
    }
    if (total.isDouble())
      m_total = total.toInt();
    for (const auto& item : items) {
      const auto idValue = item.toObject().value("id");
      const auto id = idValue.toInteger(-1);
      if (id <= 0 || !idValue.isDouble() || idValue.toDouble() != double(id) ||
          m_ids.contains(id) || m_ids.size() >= 100000) {
        complete("RomM returned duplicate or invalid entries. Previous catalog kept.");
        return;
      }
      m_ids.insert(id);
    }
    m_games += page.games;
    disconnect(reply, nullptr, this, nullptr);
    reply->deleteLater();
    m_reply = nullptr;
    if (page.hasMore) {
      m_offset = page.nextOffset;
      m_redirects = 0;
      request(pageUrl(m_server, m_offset));
    } else if (m_total >= 0 && m_ids.size() != m_total) {
      complete("RomM returned an incomplete catalog. Previous catalog kept.");
    } else {
      complete(save() ? QString{} : "Could not save the RomM catalog. Previous catalog kept.");
    }
  });
}

bool RommCatalog::save() {
  if (QFileInfo(m_root).canonicalFilePath() != m_root || !QFileInfo(m_root).isDir() ||
      !m_database.transaction())
    return false;
  auto rollback = qScopeGuard([this] { m_database.rollback(); });
  const auto scope = cacheKey(m_server, m_root);
  QSet<QString> removed;
  {
    QSqlQuery existing(m_database);
    existing.setForwardOnly(true);
    if (!existing.prepare("SELECT id FROM romm_catalog WHERE scope=?"))
      return false;
    existing.addBindValue(scope);
    if (!existing.exec())
      return false;
    while (existing.next())
      removed.insert(existing.value(0).toString());
    if (existing.lastError().isValid())
      return false;
  }

  QSqlQuery insert(m_database);
  QSqlQuery update(m_database);
  QSqlQuery erase(m_database);
  if (!insert.prepare("INSERT INTO romm_catalog(scope,id,record) VALUES(:scope,:id,:record)") ||
      !update.prepare("UPDATE romm_catalog SET record=:record "
                      "WHERE scope=:scope AND id=:id AND record<>:record") ||
      !erase.prepare("DELETE FROM romm_catalog WHERE scope=? AND id=?"))
    return false;

  insert.bindValue(":scope", scope);
  update.bindValue(":scope", scope);
  for (const auto& game : m_games) {
    const QJsonObject record{{"appId", game.appId},
                             {"title", game.title},
                             {"description", game.description},
                             {"contentPath", game.contentPath},
                             {"system", game.system},
                             {"platform", game.platform},
                             {"coverReference", game.coverReference}};
    auto& query = removed.remove(game.appId) ? update : insert;
    query.bindValue(":id", game.appId);
    query.bindValue(":record", QJsonDocument(record).toJson(QJsonDocument::Compact));
    if (!query.exec())
      return false;
  }
  erase.bindValue(0, scope);
  for (const auto& id : std::as_const(removed)) {
    erase.bindValue(1, id);
    if (!erase.exec())
      return false;
  }
  if (!m_database.commit())
    return false;
  rollback.dismiss();
  return true;
}
QVector<RommGameRecord> RommCatalog::cached(const QUrl& server, const QString& root) const {
  QVector<RommGameRecord> result;
  const QString canonicalRoot = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
  const auto normalized = serverUrl(server);
  if (!m_valid || normalized.isEmpty() || canonicalRoot.isEmpty())
    return result;
  QSqlQuery query(m_database);
  query.prepare(
      "SELECT record FROM romm_catalog WHERE scope=? ORDER BY CAST(id AS INTEGER) LIMIT 100000");
  query.addBindValue(cacheKey(normalized, canonicalRoot));
  if (!query.exec())
    return result;
  while (query.next()) {
    const auto record = QJsonDocument::fromJson(query.value(0).toByteArray()).object();
    const QFileInfo file(record.value("contentPath").toString());
    if (!file.isAbsolute() || !QDir::cleanPath(file.absoluteFilePath()).startsWith(canonicalRoot + '/'))
      continue;
    result.append({record.value("appId").toString(), record.value("title").toString(),
                   record.value("description").toString(), file.absoluteFilePath(),
                   record.value("system").toString(), record.value("platform").toString(),
                   record.value("coverReference").toString()});
  }
  return result;
}
